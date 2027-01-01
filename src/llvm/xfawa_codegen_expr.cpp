// split from xfawa_llvm_codegen.cpp (part of LLVMCodegen)
#include "xfawa_llvm_codegen.h"
#include "xfawa_error.h"
#include <cctype>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <sstream>
#include <llvm/ADT/APInt.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Target/TargetOptions.h>
#include <llvm/TargetParser/Host.h>
#include <llvm/TargetParser/Triple.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Analysis/LoopInfo.h>
#include <llvm/Analysis/ScalarEvolution.h>
#include <llvm/Analysis/TargetLibraryInfo.h>
#include <llvm/Analysis/TargetTransformInfo.h>
#include <llvm/IR/Dominators.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/Transforms/Utils.h>
#include <llvm/Transforms/Utils/Mem2Reg.h>
#include <llvm/Transforms/Scalar.h>
#include <llvm/Transforms/Scalar/GVN.h>
#include <llvm/Transforms/Scalar/ADCE.h>
#include <llvm/Transforms/Scalar/DCE.h>
#include <llvm/Transforms/Scalar/EarlyCSE.h>
#include <llvm/Transforms/Scalar/SCCP.h>
#include <llvm/Transforms/Scalar/SimplifyCFG.h>
#include <llvm/Transforms/Utils/LoopSimplify.h>
#include <llvm/Passes/PassBuilder.h>

// LLD is only used on Windows for COFF linking. On Linux, we use system cc.
#if defined(_WIN32) || defined(_WIN64)
#include <lld/Common/Driver.h>
LLD_HAS_DRIVER(coff)
#endif

#include "xfawa_llvm_codegen_internal.h"

namespace xfawa {

llvm::Value* LLVMCodegen::codegen(ConversionExpression* expr) {
    llvm::Value* v = codegen(expr->value.get());
    if (!v) return nullptr;
    llvm::Type* targetTy = getLLVMType(expr->targetType);
    
    // ---- string(x): format any value as text (same formatting as print) ----
    if (expr->targetType == VarType::STRING) {
        if (v->getType()->isPointerTy()) {
            return v;  // strings pass through unchanged
        }
        llvm::Function* mallocFunc = getOrDeclareFunction("malloc",
            llvm::FunctionType::get(builder.getPtrTy(), {builder.getInt64Ty()}, false));
        llvm::Function* snprintfFunc = getOrDeclareFunction("snprintf",
            llvm::FunctionType::get(builder.getInt32Ty(), {builder.getPtrTy(), builder.getInt64Ty(), builder.getPtrTy()}, true));
        llvm::Value* outBuf = builder.CreateCall(mallocFunc, {builder.getInt64(256)}, "conv.str.buf");
        if (v->getType()->isIntegerTy(1)) {
            llvm::Value* isTrue = builder.CreateICmpEQ(v, builder.getInt1(1), "conv.bool.test");
            llvm::Value* sel = builder.CreateSelect(isTrue,
                builder.CreateGlobalStringPtr("true", "conv.str.true"),
                builder.CreateGlobalStringPtr("false", "conv.str.false"), "conv.bool.str");
            builder.CreateCall(snprintfFunc, {outBuf, builder.getInt64(256), builder.CreateGlobalStringPtr("%s", "conv.fmt.s"), sel});
        } else if (v->getType()->isIntegerTy()) {
            llvm::Value* wide = builder.CreateSExt(v, builder.getInt64Ty(), "conv.sext");
            builder.CreateCall(snprintfFunc, {outBuf, builder.getInt64(256), builder.CreateGlobalStringPtr("%lld", "conv.fmtlld"), wide});
        } else if (v->getType()->isFloatingPointTy()) {
            llvm::Value* d = v;
            if (v->getType()->isFloatTy()) d = builder.CreateFPExt(v, builder.getDoubleTy(), "conv.fext");
            builder.CreateCall(snprintfFunc, {outBuf, builder.getInt64(256), builder.CreateGlobalStringPtr("%f", "conv.fmtf"), d});
        } else {
            return v;
        }
        return outBuf;
    }
    
    // ---- bool(x): numbers are non-zero tests; strings accept true/false/1/0 ----
    if (expr->targetType == VarType::BOOL) {
        if (v->getType()->isIntegerTy(1)) return v;
        if (v->getType()->isFloatingPointTy()) {
            llvm::Value* zero = llvm::ConstantFP::get(v->getType(), 0.0);
            return builder.CreateFCmpONE(v, zero, "conv.bool.nz");
        }
        if (v->getType()->isPointerTy()) {
            return emitTypedStringParse(v, VarType::BOOL, "conv", "conversion");
        }
        return builder.CreateICmpNE(v, createConstInt(context, llvm::cast<llvm::IntegerType>(v->getType()), 0), "conv.bool.nz");
    }
    
    // ---- numeric targets ----
    switch (expr->targetType) {
        case VarType::INT:
        case VarType::LONG: {
            llvm::Type* rawTy = builder.getInt64Ty();
            llvm::Value* raw = v;
            if (v->getType()->isIntegerTy(1)) {
                raw = builder.CreateZExt(v, rawTy, "conv.boolzext");
            } else if (v->getType()->isIntegerTy(64)) {
                raw = v;
            } else if (v->getType()->isIntegerTy()) {
                raw = builder.CreateSExt(v, rawTy, "conv.sext");
            } else if (v->getType()->isFloatingPointTy()) {
                // float/double -> integer truncates toward zero
                raw = builder.CreateFPToSI(v, rawTy, "conv.fptosi");
            } else if (v->getType()->isPointerTy()) {
                return emitTypedStringParse(v, expr->targetType, "conv", "conversion");
            }
            if (expr->targetType == VarType::LONG) {
                return raw;
            }
            // long -> int: in-range [-2147483648, 2147483647] converts; beyond aborts.
            llvm::Function* fprintfFunc = getOrDeclareFunction("fprintf",
                llvm::FunctionType::get(builder.getInt32Ty(), {builder.getPtrTy(), builder.getPtrTy()}, true));
            llvm::Function* abortFunc = getOrDeclareFunction("abort",
                llvm::FunctionType::get(llvm::Type::getVoidTy(context), {}, false));
            abortFunc->setDoesNotReturn();
            llvm::Function* iobFunc = getOrDeclareFunction("__acrt_iob_func",
                llvm::FunctionType::get(builder.getPtrTy(), {builder.getInt32Ty()}, false));
            llvm::Function* currentFunc = builder.GetInsertBlock()->getParent();
            llvm::BasicBlock* okBB = llvm::BasicBlock::Create(context, "conv.int.ok", currentFunc);
            llvm::BasicBlock* ofBB = llvm::BasicBlock::Create(context, "conv.int.overflow", currentFunc);
            llvm::Value* leMax = builder.CreateICmpSLE(raw, builder.getInt64(2147483647), "conv.le.max");
            llvm::Value* geMin = builder.CreateICmpSGE(raw, builder.getInt64(-2147483648LL), "conv.ge.min");
            builder.CreateCondBr(builder.CreateAnd(leMax, geMin, "conv.inrange"), okBB, ofBB);
            builder.SetInsertPoint(ofBB);
            llvm::Value* stderrV = builder.CreateCall(iobFunc, {builder.getInt32(2)}, "stderr_val");
            builder.CreateCall(fprintfFunc, {stderrV, builder.CreateGlobalStringPtr("[conversion error] %lld overflows int\n", "conv.of.fmt"), raw});
            builder.CreateCall(abortFunc, {});
            builder.CreateUnreachable();
            builder.SetInsertPoint(okBB);
            return builder.CreateTrunc(raw, builder.getInt32Ty(), "conv.int.trunc");
        }
        case VarType::FLOAT:
        case VarType::DOUBLE: {
            if (v->getType()->isIntegerTy(1)) {
                v = builder.CreateZExt(v, builder.getInt32Ty(), "conv.boolzext");
            }
            if (v->getType()->isPointerTy()) {
                return emitTypedStringParse(v, expr->targetType, "conv", "conversion");
            }
            return coerceValue(v, targetTy);
        }
        default:
            break;
    }
    return coerceValue(v, targetTy);
}

llvm::Value* LLVMCodegen::codegen(NumberLiteral* expr) {
    constexpr int64_t INT32_MAX_VAL = 2147483647LL;
    constexpr int64_t INT32_MIN_VAL = -2147483648LL;
    
    if (expr->value > INT32_MAX_VAL || expr->value < INT32_MIN_VAL) {
        return createConstInt(context, llvm::Type::getInt64Ty(context), expr->value);
    }
    return createConstInt(context, llvm::Type::getInt32Ty(context), expr->value);
}

llvm::Value* LLVMCodegen::codegen(FloatLiteral* expr) {
    llvm::APFloat apFloat((float)expr->value);
    return llvm::ConstantFP::get(builder.getFloatTy(), apFloat);
}

llvm::Value* LLVMCodegen::codegen(BooleanLiteral* expr) {
    return createConstInt(context, llvm::Type::getInt1Ty(context), expr->value ? 1 : 0);
}

llvm::Value* LLVMCodegen::codegen(StringLiteral* expr) {
    return builder.CreateGlobalString(expr->value, "str");
}

llvm::Value* LLVMCodegen::codegen(VariableExpression* expr) {
    auto it = locals.find(expr->name);
    if (it != locals.end()) {
        llvm::AllocaInst* alloca = it->second;
        return builder.CreateLoad(alloca->getAllocatedType(), alloca, expr->name.c_str());
    }
    
    auto globalIt = windowInputGlobals.find(expr->name);
    if (globalIt != windowInputGlobals.end()) {
        return builder.CreateLoad(globalIt->second->getValueType(), globalIt->second, expr->name.c_str());
    }
    
    addError("Undefined variable: " + expr->name);
    return nullptr;
}

llvm::Value* LLVMCodegen::codegen(UnaryOp* expr) {
    llvm::Value* operandVal = codegen(expr->expr.get());
    if (!operandVal) return nullptr;
    
    switch (expr->op) {
        case UnaryOpType::NEGATE:
            if (operandVal->getType()->isFloatingPointTy()) {
                return builder.CreateFNeg(operandVal, "negtmp");
            }
            return builder.CreateNeg(operandVal, "negtmp");
        case UnaryOpType::NOT:
            if (operandVal->getType()->isFloatingPointTy()) {
                llvm::Value* zero = llvm::ConstantFP::get(operandVal->getType(), 0.0);
                llvm::Value* isZero = builder.CreateFCmpOEQ(operandVal, zero, "notcmp");
                return builder.CreateXor(isZero, builder.getTrue(), "nottmp");
            }
            return builder.CreateNot(operandVal, "nottmp");
        default:
            return nullptr;
    }
}

llvm::Value* LLVMCodegen::codegen(BinaryOp* expr) {
    llvm::Value* leftVal = codegen(expr->left.get());
    if (!leftVal) return nullptr;
    
    llvm::Value* rightVal = codegen(expr->right.get());
    if (!rightVal) return nullptr;
    
    llvm::Type* leftType = leftVal->getType();
    llvm::Type* rightType = rightVal->getType();
    
    bool isFloatOp = leftType->isFloatingPointTy() || rightType->isFloatingPointTy();
    bool isLongOp = leftType->isIntegerTy(64) || rightType->isIntegerTy(64);
    bool isPtrOp = leftType->isPointerTy() && rightType->isPointerTy();
    
    bool leftIsPtr = leftType->isPointerTy();
    bool rightIsPtr = rightType->isPointerTy();
    bool leftIsNum = leftType->isIntegerTy() || leftType->isFloatingPointTy();
    bool rightIsNum = rightType->isIntegerTy() || rightType->isFloatingPointTy();
    
    if (expr->op == BinaryOpType::ADD && ((leftIsPtr && rightIsNum) || (leftIsNum && rightIsPtr))) {
        auto convertNumToStr = [this](llvm::Value* numVal, llvm::Type* numType) -> llvm::Value* {
            llvm::Function* mallocFunc = module->getFunction("malloc");
            if (!mallocFunc) {
                llvm::FunctionType* mallocType = llvm::FunctionType::get(
                    builder.getInt8Ty()->getPointerTo(),
                    {builder.getInt64Ty()},
                    false);
                mallocFunc = llvm::Function::Create(mallocType, llvm::Function::ExternalLinkage, 0, "malloc", module);
            }
            
            llvm::Value* buffer = builder.CreateCall(mallocFunc, {builder.getInt64(64)}, "num_str_buf");
            
            llvm::Function* sprintfFunc = module->getFunction("sprintf");
            if (!sprintfFunc) {
                llvm::FunctionType* sprintfType = llvm::FunctionType::get(
                    builder.getInt32Ty(),
                    {builder.getInt8Ty()->getPointerTo(), builder.getInt8Ty()->getPointerTo()},
                    true);
                sprintfFunc = llvm::Function::Create(sprintfType, llvm::Function::ExternalLinkage, 0, "sprintf", module);
            }
            
            llvm::Value* formatStr = nullptr;
            llvm::Value* valToPrint = numVal;
            if (numType->isDoubleTy()) {
                formatStr = builder.CreateGlobalStringPtr("%g", "double_fmt");
            } else if (numType->isFloatTy()) {
                formatStr = builder.CreateGlobalStringPtr("%g", "float_fmt");
                valToPrint = builder.CreateFPExt(numVal, builder.getDoubleTy(), "float_to_double");
            } else if (numType->isIntegerTy(64)) {
                formatStr = builder.CreateGlobalStringPtr("%lld", "long_fmt");
            } else {
                formatStr = builder.CreateGlobalStringPtr("%d", "int_fmt");
            }
            
            builder.CreateCall(sprintfFunc, {buffer, formatStr, valToPrint}, "sprintf_num");
            return buffer;
        };
        
        if (leftIsPtr && rightIsNum) {
            rightVal = convertNumToStr(rightVal, rightType);
        } else {
            leftVal = convertNumToStr(leftVal, leftType);
        }
        
        llvm::Function* strlenFunc = module->getFunction("strlen");
        if (!strlenFunc) {
            llvm::FunctionType* strlenType = llvm::FunctionType::get(builder.getInt64Ty(), {builder.getPtrTy()}, false);
            strlenFunc = llvm::Function::Create(strlenType, llvm::Function::ExternalLinkage, 0, "strlen", module);
        }
        
        llvm::Value* leftLen = builder.CreateCall(strlenFunc, {leftVal}, "left.len");
        llvm::Value* rightLen = builder.CreateCall(strlenFunc, {rightVal}, "right.len");
        
        llvm::Value* totalLen = builder.CreateAdd(leftLen, rightLen, "total.len");
        llvm::Value* totalLenPlus1 = builder.CreateAdd(totalLen, createConstInt(context, builder.getInt64Ty(), 1), "total.len.plus1");
        
        llvm::Function* mallocFunc = module->getFunction("malloc");
        llvm::Value* resultPtr = builder.CreateCall(mallocFunc, {totalLenPlus1}, "concat.alloc");
        
        llvm::Function* strcpyFunc = module->getFunction("strcpy");
        if (!strcpyFunc) {
            llvm::FunctionType* strcpyType = llvm::FunctionType::get(builder.getPtrTy(), {builder.getPtrTy(), builder.getPtrTy()}, false);
            strcpyFunc = llvm::Function::Create(strcpyType, llvm::Function::ExternalLinkage, 0, "strcpy", module);
        }
        builder.CreateCall(strcpyFunc, {resultPtr, leftVal}, "strcpy.left");
        
        llvm::Function* strcatFunc = module->getFunction("strcat");
        if (!strcatFunc) {
            llvm::FunctionType* strcatType = llvm::FunctionType::get(builder.getPtrTy(), {builder.getPtrTy(), builder.getPtrTy()}, false);
            strcatFunc = llvm::Function::Create(strcatType, llvm::Function::ExternalLinkage, 0, "strcat", module);
        }
        builder.CreateCall(strcatFunc, {resultPtr, rightVal}, "strcat.right");
        
        return resultPtr;
    }
    
    if (isPtrOp && expr->op == BinaryOpType::ADD) {
        llvm::Function* strlenFunc = module->getFunction("strlen");
        if (!strlenFunc) {
            llvm::FunctionType* strlenType = llvm::FunctionType::get(builder.getInt64Ty(), {builder.getPtrTy()}, false);
            strlenFunc = llvm::Function::Create(strlenType, llvm::Function::ExternalLinkage, 0, "strlen", module);
        }
        
        llvm::Value* leftLen = builder.CreateCall(strlenFunc, {leftVal}, "left.len");
        llvm::Value* rightLen = builder.CreateCall(strlenFunc, {rightVal}, "right.len");
        
        llvm::Value* totalLen = builder.CreateAdd(leftLen, rightLen, "total.len");
        llvm::Value* totalLenPlus1 = builder.CreateAdd(totalLen, createConstInt(context, builder.getInt64Ty(), 1), "total.len.plus1");
        
        llvm::Function* mallocFunc = module->getFunction("malloc");
        llvm::Value* resultPtr = builder.CreateCall(mallocFunc, {totalLenPlus1}, "concat.alloc");
        
        llvm::Function* strcpyFunc = module->getFunction("strcpy");
        if (!strcpyFunc) {
            llvm::FunctionType* strcpyType = llvm::FunctionType::get(builder.getPtrTy(), {builder.getPtrTy(), builder.getPtrTy()}, false);
            strcpyFunc = llvm::Function::Create(strcpyType, llvm::Function::ExternalLinkage, 0, "strcpy", module);
        }
        builder.CreateCall(strcpyFunc, {resultPtr, leftVal}, "strcpy.left");
        
        llvm::Function* strcatFunc = module->getFunction("strcat");
        if (!strcatFunc) {
            llvm::FunctionType* strcatType = llvm::FunctionType::get(builder.getPtrTy(), {builder.getPtrTy(), builder.getPtrTy()}, false);
            strcatFunc = llvm::Function::Create(strcatType, llvm::Function::ExternalLinkage, 0, "strcat", module);
        }
        builder.CreateCall(strcatFunc, {resultPtr, rightVal}, "strcat.right");
        
        return resultPtr;
    }
    
    if (leftType->isIntegerTy(1)) {
        llvm::Type* targetType = rightType->isIntegerTy(64) ? llvm::Type::getInt64Ty(context) : llvm::Type::getInt32Ty(context);
        leftVal = builder.CreateZExt(leftVal, targetType, "boolto");
    }
    if (rightType->isIntegerTy(1)) {
        llvm::Type* targetType = leftType->isIntegerTy(64) ? llvm::Type::getInt64Ty(context) : llvm::Type::getInt32Ty(context);
        rightVal = builder.CreateZExt(rightVal, targetType, "boolto");
    }
    
    // Ensure integer types match for operations
    leftType = leftVal->getType();
    rightType = rightVal->getType();
    
    // String equality compares contents (strcmp), not pointers.
    if (isPtrOp && (expr->op == BinaryOpType::EQUAL || expr->op == BinaryOpType::NOT_EQUAL)) {
        llvm::Function* strcmpFunc = getOrDeclareFunction("strcmp",
            llvm::FunctionType::get(builder.getInt32Ty(), {builder.getPtrTy(), builder.getPtrTy()}, false));
        llvm::Value* cmp = builder.CreateCall(strcmpFunc, {leftVal, rightVal}, "str.cmp");
        if (expr->op == BinaryOpType::EQUAL) {
            return builder.CreateICmpEQ(cmp, builder.getInt32(0), "streq");
        }
        return builder.CreateICmpNE(cmp, builder.getInt32(0), "strne");
    }
    
    // FFI pointer comparison: ptr == null, ptr != null, ptr == ptr.
    // When one side is a pointer and the other is an integer (typically 0 = null),
    // coerce the integer side to a pointer so icmp works correctly.
    if ((leftType->isPointerTy() && rightType->isIntegerTy()) ||
        (leftType->isIntegerTy() && rightType->isPointerTy())) {
        if (expr->op == BinaryOpType::EQUAL || expr->op == BinaryOpType::NOT_EQUAL) {
            llvm::Type* ptrTy = leftType->isPointerTy() ? leftType : rightType;
            leftVal = coerceValue(leftVal, ptrTy);
            rightVal = coerceValue(rightVal, ptrTy);
            if (expr->op == BinaryOpType::EQUAL) {
                return builder.CreateICmpEQ(leftVal, rightVal, "ptreq");
            }
            return builder.CreateICmpNE(leftVal, rightVal, "ptrne");
        }
    }
    
    if (leftType->isIntegerTy() && rightType->isIntegerTy()) {
        // If types don't match, convert to the larger type
        if (leftType->getIntegerBitWidth() > rightType->getIntegerBitWidth()) {
            rightVal = builder.CreateSExt(rightVal, leftType, "intext");
        } else if (rightType->getIntegerBitWidth() > leftType->getIntegerBitWidth()) {
            leftVal = builder.CreateSExt(leftVal, rightType, "intext");
        }
    }
    
    if (isFloatOp) {
        bool useDouble = leftType->isDoubleTy() || rightType->isDoubleTy();
        llvm::Type* targetFloatType = useDouble ? builder.getDoubleTy() : builder.getFloatTy();
        leftVal = coerceValue(leftVal, targetFloatType);
        rightVal = coerceValue(rightVal, targetFloatType);
        
        switch (expr->op) {
            case BinaryOpType::ADD:
                return builder.CreateFAdd(leftVal, rightVal, "addtmp");
            case BinaryOpType::SUB:
                return builder.CreateFSub(leftVal, rightVal, "subtmp");
            case BinaryOpType::MUL:
                return builder.CreateFMul(leftVal, rightVal, "multmp");
            case BinaryOpType::DIV:
                return builder.CreateFDiv(leftVal, rightVal, "divtmp");
            case BinaryOpType::MOD:
                return builder.CreateFRem(leftVal, rightVal, "modtmp");
            case BinaryOpType::EQUAL:
                return builder.CreateFCmpOEQ(leftVal, rightVal, "eqtmp");
            case BinaryOpType::NOT_EQUAL:
                return builder.CreateFCmpONE(leftVal, rightVal, "netmp");
            case BinaryOpType::LESS:
                return builder.CreateFCmpOLT(leftVal, rightVal, "lttmp");
            case BinaryOpType::LESS_EQUAL:
                return builder.CreateFCmpOLE(leftVal, rightVal, "letmp");
            case BinaryOpType::GREATER:
                return builder.CreateFCmpOGT(leftVal, rightVal, "gttmp");
            case BinaryOpType::GREATER_EQUAL:
                return builder.CreateFCmpOGE(leftVal, rightVal, "getmp");
            case BinaryOpType::AND:
                return builder.CreateAnd(leftVal, rightVal, "andtmp");
            case BinaryOpType::OR:
                return builder.CreateOr(leftVal, rightVal, "ortmp");
            default:
                return nullptr;
        }
    }
    
    switch (expr->op) {
        case BinaryOpType::ADD:
            return builder.CreateAdd(leftVal, rightVal, "addtmp");
        case BinaryOpType::SUB:
            return builder.CreateSub(leftVal, rightVal, "subtmp");
        case BinaryOpType::MUL:
            return builder.CreateMul(leftVal, rightVal, "multmp");
        case BinaryOpType::DIV:
            return builder.CreateSDiv(leftVal, rightVal, "divtmp");
        case BinaryOpType::MOD:
            return builder.CreateSRem(leftVal, rightVal, "modtmp");
        case BinaryOpType::EQUAL:
            return builder.CreateICmpEQ(leftVal, rightVal, "eqtmp");
        case BinaryOpType::NOT_EQUAL:
            return builder.CreateICmpNE(leftVal, rightVal, "netmp");
        case BinaryOpType::LESS:
            return builder.CreateICmpSLT(leftVal, rightVal, "lttmp");
        case BinaryOpType::LESS_EQUAL:
            return builder.CreateICmpSLE(leftVal, rightVal, "letmp");
        case BinaryOpType::GREATER:
            return builder.CreateICmpSGT(leftVal, rightVal, "gttmp");
        case BinaryOpType::GREATER_EQUAL:
            return builder.CreateICmpSGE(leftVal, rightVal, "getmp");
        case BinaryOpType::AND:
            return builder.CreateAnd(leftVal, rightVal, "andtmp");
        case BinaryOpType::OR:
            return builder.CreateOr(leftVal, rightVal, "ortmp");
        default:
            return nullptr;
    }
}

llvm::Value* LLVMCodegen::codegen(CallExpression* expr) {
    // =====================================================================
    // FFI memory / cstring / fnptr builtins.
    //
    // Four syntactic forms reach this point (see parser.cpp):
    //   * `mem.alloc(...)` etc.   → CallExpression{ns="mem",   name="alloc"}  (dotted call)
    //   * `cstr.string(...)` etc. → CallExpression{ns="cstr",  name="string"} (dotted call)
    //   * `int.load(...)` etc.    → CallExpression{ns="",      name="int.load"} (type-keyword dotted call)
    //   * `fnptr(fn_name)`        → CallExpression{ns="",      name="fnptr"}
    //
    // All are lowered inline to LLVM IR (loads/stores, calls into libc) and
    // need no #ffi declaration. Byte offsets match the docs: *(T*)(p + off).
    // =====================================================================
    {
        const std::string& n = expr->name;
        const std::string& ns = expr->ns;

        // ---- fnptr(fn_name): function reference → callable pointer ----
        if (ns.empty() && n == "fnptr") {
            if (expr->args.size() != 1) {
                addError("fnptr() takes exactly one argument: the function name");
                return nullptr;
            }
            std::string targetName;
            if (auto* var = dynamic_cast<VariableExpression*>(expr->args[0].get())) {
                targetName = var->name;
            } else if (auto* lit = dynamic_cast<StringLiteral*>(expr->args[0].get())) {
                targetName = lit->value;
            } else {
                addError("fnptr() argument must be a function name");
                return nullptr;
            }
            llvm::Function* fn = module->getFunction(targetName);
            if (!fn) {
                // Block-scoped functions are emitted as "block:name" — accept a
                // unique colon-suffix match (same rule as the general call path).
                for (auto& f : module->getFunctionList()) {
                    std::string fname = f.getName().str();
                    size_t colonPos = fname.rfind(':');
                    if (colonPos != std::string::npos && fname.substr(colonPos + 1) == targetName) {
                        fn = &f;
                        break;
                    }
                }
            }
            if (!fn) {
                addError("fnptr: unknown function '" + targetName + "'");
                return nullptr;
            }
            // The function pointer value (opaque ptr). Passing it to a C
            // function declared with an `fnptr` parameter is a no-op coercion.
            return fn;
        }

        // ---- mem.*: alloc / free / set / copy ----
        if (ns == "mem") {
            if (n == "alloc") {
                if (expr->args.size() != 1) {
                    addError("mem.alloc(size) takes 1 argument");
                    return nullptr;
                }
                llvm::Value* size = codegen(expr->args[0].get());
                if (!size) return nullptr;
                if (size->getType()->isPointerTy()) {
                    addError("mem.alloc(size): size must be an integer");
                    return nullptr;
                }
                llvm::Function* mallocFn = getOrDeclareFunction("malloc",
                    llvm::FunctionType::get(builder.getPtrTy(), {builder.getInt64Ty()}, false));
                return builder.CreateCall(mallocFn, {coerceValue(size, builder.getInt64Ty())}, "mem.alloc");
            }
            if (n == "free") {
                if (expr->args.size() != 1) {
                    addError("mem.free(p) takes 1 argument");
                    return nullptr;
                }
                llvm::Value* p = codegen(expr->args[0].get());
                if (!p) return nullptr;
                llvm::Function* freeFn = getOrDeclareFunction("free",
                    llvm::FunctionType::get(llvm::Type::getVoidTy(context), {builder.getPtrTy()}, false));
                // void calls cannot carry a name in LLVM IR.
                return builder.CreateCall(freeFn, {coerceValue(p, builder.getPtrTy())});
            }
            if (n == "set") {
                // mem.set(p, val, size) → memset(p, (int)val, (size_t)size)
                if (expr->args.size() != 3) {
                    addError("mem.set(p, val, size) takes 3 arguments");
                    return nullptr;
                }
                llvm::Value* p = codegen(expr->args[0].get());
                if (!p) return nullptr;
                llvm::Value* val = codegen(expr->args[1].get());
                if (!val) return nullptr;
                llvm::Value* size = codegen(expr->args[2].get());
                if (!size) return nullptr;
                llvm::Function* memsetFn = getOrDeclareFunction("memset",
                    llvm::FunctionType::get(builder.getPtrTy(),
                        {builder.getPtrTy(), builder.getInt32Ty(), builder.getInt64Ty()}, false));
                return builder.CreateCall(memsetFn,
                    {coerceValue(p, builder.getPtrTy()),
                     coerceValue(val, builder.getInt32Ty()),
                     coerceValue(size, builder.getInt64Ty())}, "mem.set");
            }
            if (n == "copy") {
                // mem.copy(dst, src, n) → memcpy(dst, src, (size_t)n)
                if (expr->args.size() != 3) {
                    addError("mem.copy(dst, src, n) takes 3 arguments");
                    return nullptr;
                }
                llvm::Value* dst = codegen(expr->args[0].get());
                if (!dst) return nullptr;
                llvm::Value* src = codegen(expr->args[1].get());
                if (!src) return nullptr;
                llvm::Value* len = codegen(expr->args[2].get());
                if (!len) return nullptr;
                llvm::Function* memcpyFn = getOrDeclareFunction("memcpy",
                    llvm::FunctionType::get(builder.getPtrTy(),
                        {builder.getPtrTy(), builder.getPtrTy(), builder.getInt64Ty()}, false));
                return builder.CreateCall(memcpyFn,
                    {coerceValue(dst, builder.getPtrTy()),
                     coerceValue(src, builder.getPtrTy()),
                     coerceValue(len, builder.getInt64Ty())}, "mem.copy");
            }
            addError("Unknown mem builtin: mem." + n);
            return nullptr;
        }

        // ---- cstr.*: string / length ----
        if (ns == "cstr") {
            if (n == "string") {
                // cstr.string(p): adopt a NUL-terminated C string as a xfawa
                // string. The result is a xfawa-owned heap copy:
                //   len = strlen(p); buf = malloc(len + 1); memcpy(buf, p, len + 1)
                // (Built from strlen/malloc/memcpy — all provided by the
                // freestanding xruntime — so no strdup symbol is needed and
                // the builtin links identically on Windows and Linux.)
                if (expr->args.size() != 1) {
                    addError("cstr.string(p) takes 1 argument");
                    return nullptr;
                }
                llvm::Value* p = codegen(expr->args[0].get());
                if (!p) return nullptr;
                p = coerceValue(p, builder.getPtrTy());
                llvm::Function* strlenFn = getOrDeclareFunction("strlen",
                    llvm::FunctionType::get(builder.getInt64Ty(), {builder.getPtrTy()}, false));
                llvm::Function* mallocFn = getOrDeclareFunction("malloc",
                    llvm::FunctionType::get(builder.getPtrTy(), {builder.getInt64Ty()}, false));
                llvm::Function* memcpyFn = getOrDeclareFunction("memcpy",
                    llvm::FunctionType::get(builder.getPtrTy(),
                        {builder.getPtrTy(), builder.getPtrTy(), builder.getInt64Ty()}, false));
                llvm::Value* len = builder.CreateCall(strlenFn, {p}, "cstr.string.len");
                llvm::Value* buf = builder.CreateCall(mallocFn,
                    {builder.CreateAdd(len, builder.getInt64(1), "cstr.string.size")}, "cstr.string.buf");
                builder.CreateCall(memcpyFn,
                    {buf, p, builder.CreateAdd(len, builder.getInt64(1), "cstr.string.bytes")}, "cstr.string.copy");
                return buf;
            }
            if (n == "length") {
                // cstr.length(p) → strlen(p), truncated to xfawa's int.
                if (expr->args.size() != 1) {
                    addError("cstr.length(p) takes 1 argument");
                    return nullptr;
                }
                llvm::Value* p = codegen(expr->args[0].get());
                if (!p) return nullptr;
                llvm::Function* strlenFn = getOrDeclareFunction("strlen",
                    llvm::FunctionType::get(builder.getInt64Ty(), {builder.getPtrTy()}, false));
                llvm::Value* len = builder.CreateCall(strlenFn, {coerceValue(p, builder.getPtrTy())}, "cstr.length");
                return builder.CreateTrunc(len, builder.getInt32Ty(), "cstr.length.i32");
            }
            addError("Unknown cstr builtin: cstr." + n);
            return nullptr;
        }

        // ---- typed loads/stores: int.load / long.load / float.load / double.load / *.store ----
        if (ns.empty() && n.size() > 6 &&
            (n.compare(n.size() - 5, 5, ".load") == 0 || n.compare(n.size() - 6, 6, ".store") == 0)) {
            std::string typeName = n.substr(0, n.find('.'));
            bool isStore = (n.compare(n.size() - 6, 6, ".store") == 0);
            llvm::Type* elemTy = nullptr;
            if (typeName == "int")         elemTy = builder.getInt32Ty();
            else if (typeName == "long")   elemTy = builder.getInt64Ty();
            else if (typeName == "float")  elemTy = builder.getFloatTy();
            else if (typeName == "double") elemTy = builder.getDoubleTy();
            if (!elemTy) {
                addError("Unknown typed memory builtin: " + n + " (supported: int/long/float/double)");
                return nullptr;
            }
            size_t wantArgs = isStore ? 3 : 2;
            if (expr->args.size() != wantArgs) {
                addError(n + " takes " + (isStore ? "3" : "2") +
                         " arguments (ptr, byteOffset" + (isStore ? ", value" : "") + ")");
                return nullptr;
            }
            llvm::Value* p = codegen(expr->args[0].get());
            if (!p) return nullptr;
            llvm::Value* off = codegen(expr->args[1].get());
            if (!off) return nullptr;
            if (!p->getType()->isPointerTy()) {
                addError(n + ": first argument must be a pointer");
                return nullptr;
            }
            llvm::Value* off64 = coerceValue(off, builder.getInt64Ty());
            if (off64->getType()->isPointerTy()) {
                addError(n + ": offset must be an integer");
                return nullptr;
            }
            // Byte-wise GEP: the offset is in bytes per the docs.
            llvm::Value* addr = builder.CreateGEP(builder.getInt8Ty(),
                coerceValue(p, builder.getPtrTy()), off64, n + ".addr");
            if (!isStore) {
                return builder.CreateLoad(elemTy, addr, n);
            }
            llvm::Value* v = codegen(expr->args[2].get());
            if (!v) return nullptr;
            builder.CreateStore(coerceValue(v, elemTy), addr);
            return v;  // store evaluates to the stored value
        }
    }

    if (expr->name == "rnd") {
        usesRandomBuiltin = true;
        if (expr->args.size() == 1) {
            llvm::Value* arrVal = codegen(expr->args[0].get());
            if (!arrVal) return nullptr;
            
            int64_t knownArrayLen = 0;
            if (auto* varExpr = dynamic_cast<VariableExpression*>(expr->args[0].get())) {
                auto lenIt = arrayLengths.find(varExpr->name);
                if (lenIt != arrayLengths.end()) {
                    knownArrayLen = lenIt->second;
                }
            }
            
            llvm::Function* randFunc = module->getFunction("rand");
            llvm::Value* randVal = builder.CreateCall(randFunc, {}, "rand.val");
            
            llvm::Value* arrLen;
            if (knownArrayLen > 0) {
                arrLen = createConstInt(context, builder.getInt32Ty(), knownArrayLen);
            } else {
                addError("rnd(array): array length must be known at compile time");
                return nullptr;
            }
            
            llvm::Value* modVal = builder.CreateSRem(randVal, arrLen, "rand.idx");
            llvm::Value* idxExt = builder.CreateSExt(modVal, builder.getInt64Ty(), "idx.ext");
            llvm::Value* elemPtr = builder.CreateGEP(builder.getInt32Ty(), arrVal, idxExt, "rnd.elem.ptr");
            return builder.CreateLoad(builder.getInt32Ty(), elemPtr, "rnd.elem");
        }
        else if (expr->args.size() == 2) {
            llvm::Value* minVal = codegen(expr->args[0].get());
            if (!minVal) return nullptr;
            
            llvm::Value* maxVal = codegen(expr->args[1].get());
            if (!maxVal) return nullptr;
            
            llvm::Function* randFunc = module->getFunction("rand");
            llvm::Value* randVal = builder.CreateCall(randFunc, {}, "rand.val");
            
            // Normalize all operands to i64 so the arithmetic is type-safe
            // (literal args codegen to i32, variable/param args to i32/i64).
            llvm::Type* i64Ty = builder.getInt64Ty();
            llvm::Value* minWide = builder.CreateSExtOrTrunc(minVal, i64Ty, "rnd.min.wide");
            llvm::Value* maxWide = builder.CreateSExtOrTrunc(maxVal, i64Ty, "rnd.max.wide");
            llvm::Value* randWide = builder.CreateZExt(randVal, i64Ty, "rnd.rand.wide");
            
            llvm::Value* range = builder.CreateSub(maxWide, minWide, "range.sub");
            range = builder.CreateAdd(range, builder.getInt64(1), "range.size");
            llvm::Value* modVal = builder.CreateSRem(randWide, range, "rand.mod");
            return builder.CreateAdd(modVal, minWide, "rnd.result");
        }
        else {
            addError("rnd() requires 1 (array) or 2 (min, max) arguments");
            return nullptr;
        }
    }
    
    if (expr->name == "input") {
        // Optional prompt: input("text") prints it before reading.
        if (!expr->args.empty()) {
            llvm::Value* promptVal = codegen(expr->args[0].get());
            if (!promptVal) return nullptr;
            if (!promptVal->getType()->isPointerTy()) {
                addError("input() prompt must be a string");
                return nullptr;
            }
            llvm::Function* printfFunc = module->getFunction("printf");
            if (!printfFunc) {
                llvm::FunctionType* printfType = llvm::FunctionType::get(
                    builder.getInt32Ty(), {builder.getPtrTy()}, true);
                printfFunc = llvm::Function::Create(printfType, llvm::Function::ExternalLinkage, 0, "printf", module);
            }
            builder.CreateCall(printfFunc, {builder.CreateGlobalStringPtr("%s", "input.prompt.fmt"), promptVal});
        }
        
        llvm::Function* fgetsFunc = module->getFunction("fgets");
        if (!fgetsFunc) {
            llvm::FunctionType* fgetsType = llvm::FunctionType::get(
                builder.getInt8Ty()->getPointerTo(),
                {builder.getInt8Ty()->getPointerTo(), builder.getInt32Ty(), builder.getInt8Ty()->getPointerTo()},
                false);
            fgetsFunc = llvm::Function::Create(fgetsType, llvm::Function::ExternalLinkage, 0, "fgets", module);
        }
        
        llvm::Function* stdinFunc = module->getFunction("__acrt_iob_func");
        if (!stdinFunc) {
            llvm::FunctionType* stdinType = llvm::FunctionType::get(
                builder.getInt8Ty()->getPointerTo(),
                {builder.getInt32Ty()},
                false);
            stdinFunc = llvm::Function::Create(stdinType, llvm::Function::ExternalLinkage, 0, "__acrt_iob_func", module);
        }
        
        llvm::Function* mallocFunc = module->getFunction("malloc");
        if (!mallocFunc) {
            llvm::FunctionType* mallocType = llvm::FunctionType::get(
                builder.getInt8Ty()->getPointerTo(),
                {builder.getInt64Ty()},
                false);
            mallocFunc = llvm::Function::Create(mallocType, llvm::Function::ExternalLinkage, 0, "malloc", module);
        }
        
        llvm::Value* bufferSize = builder.getInt64(1024);
        llvm::Value* buffer = builder.CreateCall(mallocFunc, {bufferSize}, "input_buffer");
        
        llvm::Value* stdinValue = builder.CreateCall(stdinFunc, {builder.getInt32(0)}, "stdin_val");
        builder.CreateCall(fgetsFunc, {buffer, builder.getInt32(1023), stdinValue}, "fgets_call");
        
        llvm::Function* strlenFunc = module->getFunction("strlen");
        if (!strlenFunc) {
            llvm::FunctionType* strlenType = llvm::FunctionType::get(
                builder.getInt64Ty(),
                {builder.getInt8Ty()->getPointerTo()},
                false);
            strlenFunc = llvm::Function::Create(strlenType, llvm::Function::ExternalLinkage, 0, "strlen", module);
        }
        
        llvm::Value* len = builder.CreateCall(strlenFunc, {buffer}, "input_len");
        llvm::Value* lenNotZero = builder.CreateICmpNE(len, builder.getInt64(0), "len_not_zero");
        
        llvm::Function* currentFunc = builder.GetInsertBlock()->getParent();
        llvm::BasicBlock* checkNewlineBB = llvm::BasicBlock::Create(context, "check_newline", currentFunc);
        llvm::BasicBlock* trimBB = llvm::BasicBlock::Create(context, "trim_newline", currentFunc);
        llvm::BasicBlock* noTrimBB = llvm::BasicBlock::Create(context, "no_trim_newline", currentFunc);
        llvm::BasicBlock* doneBB = llvm::BasicBlock::Create(context, "input_done", currentFunc);
        
        builder.CreateCondBr(lenNotZero, checkNewlineBB, noTrimBB);
        
        builder.SetInsertPoint(checkNewlineBB);
        llvm::Value* lastIdx = builder.CreateSub(len, builder.getInt64(1), "last_idx");
        llvm::Value* lastCharPtr = builder.CreateGEP(builder.getInt8Ty(), buffer, lastIdx, "last_char_ptr");
        llvm::Value* lastChar = builder.CreateLoad(builder.getInt8Ty(), lastCharPtr, "last_char");
        llvm::Value* isNewline = builder.CreateICmpEQ(lastChar, builder.getInt8('\n'), "is_newline");
        builder.CreateCondBr(isNewline, trimBB, noTrimBB);
        
        builder.SetInsertPoint(trimBB);
        builder.CreateStore(builder.getInt8('\0'), lastCharPtr);
        builder.CreateBr(doneBB);
        
        builder.SetInsertPoint(noTrimBB);
        builder.CreateBr(doneBB);
        
        builder.SetInsertPoint(doneBB);

        return buffer;
    }

    // len(x): string length (strlen) or array element count (runtime for
    // array parameters, compile-time constant otherwise).
    if (expr->name == "len" && expr->args.size() == 1) {
        if (auto* strLit = dynamic_cast<StringLiteral*>(expr->args[0].get())) {
            return createConstInt(context, builder.getInt32Ty(), (int64_t)strLit->value.size());
        }
        if (auto* varExpr = dynamic_cast<VariableExpression*>(expr->args[0].get())) {
            VarType t = VarType::UNKNOWN;
            auto typeIt = localTypes.find(varExpr->name);
            if (typeIt != localTypes.end()) t = typeIt->second;
            
            if (t == VarType::STRING) {
                llvm::Value* sv = codegen(expr->args[0].get());
                if (!sv) return nullptr;
                llvm::Function* strlenFunc = getOrDeclareFunction("strlen",
                    llvm::FunctionType::get(builder.getInt64Ty(), {builder.getPtrTy()}, false));
                llvm::Value* l = builder.CreateCall(strlenFunc, {sv}, "len.str");
                return builder.CreateTrunc(l, builder.getInt32Ty(), "len.str.i32");
            }
            if (t == VarType::ARRAY_INT || t == VarType::ARRAY_LONG || t == VarType::ARRAY_FLOAT ||
                t == VarType::ARRAY_DOUBLE || t == VarType::ARRAY_BOOL || t == VarType::ARRAY_STRING) {
                auto lenSlotIt = arrayLenAllocas.find(varExpr->name);
                auto lenConstIt = arrayLengths.find(varExpr->name);
                if (lenSlotIt != arrayLenAllocas.end() && lenConstIt == arrayLengths.end()) {
                    llvm::Value* l = builder.CreateLoad(builder.getInt64Ty(), lenSlotIt->second, "len.arr.runtime");
                    return builder.CreateTrunc(l, builder.getInt32Ty(), "len.arr.i32");
                }
                if (lenConstIt != arrayLengths.end()) {
                    return createConstInt(context, builder.getInt32Ty(), lenConstIt->second);
                }
                addError("len(): length of '" + varExpr->name + "' is not known");
                return nullptr;
            }
            addError("len() expects a string or an array (got '" + varExpr->name + "' of type " + varTypeToString(t) + ")");
            return nullptr;
        }
        addError("len() expects a string or an array");
        return nullptr;
    }

    // ---- math builtins: sqrt/pow/floor/ceil/round/sin/cos/tan/abs/min/max ----
    {
        auto isMathFn = [&](const std::string& n) {
            return n == "sqrt" || n == "pow" || n == "floor" || n == "ceil" ||
                   n == "round" || n == "sin" || n == "cos" || n == "tan" ||
                   n == "abs" || n == "min" || n == "max" || n == "fabs";
        };
        if (isMathFn(expr->name)) {
            auto asDouble = [&](llvm::Value* v) {
                return coerceValue(v, builder.getDoubleTy());
            };
            auto math1 = [&](const char* libmName, bool intAbs) -> llvm::Value* {
                if (expr->args.size() != 1) {
                    addError(expr->name + "() takes exactly 1 argument");
                    return nullptr;
                }
                llvm::Value* v = codegen(expr->args[0].get());
                if (!v) return nullptr;
                if (intAbs && v->getType()->isIntegerTy() && !v->getType()->isIntegerTy(1)) {
                    // Inlined |x|: (x < 0) ? -x : x — avoids CRT symbol issues.
                    llvm::Value* zero = createConstInt(context, llvm::cast<llvm::IntegerType>(v->getType()), 0);
                    llvm::Value* isNeg = builder.CreateICmpSLT(v, zero, "abs.neg");
                    llvm::Value* neg = builder.CreateNeg(v, "abs.inv");
                    return builder.CreateSelect(isNeg, neg, v, "abs.val");
                }
                llvm::Value* d = asDouble(v);
                if (intAbs) {
                    libmName = "fabs";  // floating-point arguments always take fabs
                }
                llvm::Function* fn = getOrDeclareFunction(libmName,
                    llvm::FunctionType::get(builder.getDoubleTy(), {builder.getDoubleTy()}, false));
                return builder.CreateCall(fn, {d}, "math.d");
            };
            if (expr->name == "sqrt") return math1("sqrt", false);
            if (expr->name == "fabs") return math1("fabs", false);
            if (expr->name == "floor") return math1("floor", false);
            if (expr->name == "ceil") return math1("ceil", false);
            if (expr->name == "round") return math1("round", false);
            if (expr->name == "sin") return math1("sin", false);
            if (expr->name == "cos") return math1("cos", false);
            if (expr->name == "tan") return math1("tan", false);
            if (expr->name == "abs") {
                // int argument → integer abs; float/double → fabs.
                if (!expr->args.empty() && dynamic_cast<FloatLiteral*>(expr->args[0].get())) {
                    return math1("fabs", false);
                }
                return math1("abs", true);
            }
            
            if (expr->name == "pow") {
                if (expr->args.size() != 2) {
                    addError("pow() takes exactly 2 arguments");
                    return nullptr;
                }
                llvm::Value* b = asDouble(codegen(expr->args[0].get()));
                llvm::Value* e = asDouble(codegen(expr->args[1].get()));
                if (!b || !e) return nullptr;
                llvm::Function* fn = getOrDeclareFunction("pow",
                    llvm::FunctionType::get(builder.getDoubleTy(), {builder.getDoubleTy(), builder.getDoubleTy()}, false));
                return builder.CreateCall(fn, {b, e}, "math.pow");
            }
            
            if (expr->name == "min" || expr->name == "max") {
                if (expr->args.size() != 2) {
                    addError(expr->name + "() takes exactly 2 arguments");
                    return nullptr;
                }
                llvm::Value* a = codegen(expr->args[0].get());
                llvm::Value* b = codegen(expr->args[1].get());
                if (!a || !b) return nullptr;
                bool useDouble = a->getType()->isFloatingPointTy() || b->getType()->isFloatingPointTy();
                if (useDouble) {
                    a = asDouble(a);
                    b = asDouble(b);
                } else {
                    // Widen both integers to a common width.
                    if (a->getType() != b->getType()) {
                        if (a->getType()->getIntegerBitWidth() > b->getType()->getIntegerBitWidth()) {
                            b = coerceValue(b, a->getType());
                        } else {
                            a = coerceValue(a, b->getType());
                        }
                    }
                }
                llvm::Value* cond = useDouble
                    ? (expr->name == "min" ? builder.CreateFCmpOLT(a, b, "min.c") : builder.CreateFCmpOGT(a, b, "max.c"))
                    : (expr->name == "min" ? builder.CreateICmpSLT(a, b, "min.c") : builder.CreateICmpSGT(a, b, "max.c"));
                return builder.CreateSelect(cond, a, b, expr->name + ".v");
            }
        }
        
        if (expr->name == "PI" && expr->args.empty()) {
            return llvm::ConstantFP::get(builder.getDoubleTy(), llvm::APFloat(3.141592653589793));
        }
    }

    // === api.txt input/camera special call expressions ===
    // Mouse properties: __mouse_x, __mouse_y, __mouse_dx, __mouse_dy, __mouse_left, __mouse_right, __mouse_middle, __mouse_wheel
    if (expr->name == "__mouse_x") {
        llvm::Function* f = module->getFunction("xr_get_mouse_x");
        return builder.CreateCall(f, {}, "mouse.x");
    }
    if (expr->name == "__mouse_y") {
        llvm::Function* f = module->getFunction("xr_get_mouse_y");
        return builder.CreateCall(f, {}, "mouse.y");
    }
    if (expr->name == "__mouse_dx") {
        llvm::Function* f = module->getFunction("xr_get_mouse_dx");
        return builder.CreateCall(f, {}, "mouse.dx");
    }
    if (expr->name == "__mouse_dy") {
        llvm::Function* f = module->getFunction("xr_get_mouse_dy");
        return builder.CreateCall(f, {}, "mouse.dy");
    }
    if (expr->name == "__mouse_left") {
        llvm::Function* f = module->getFunction("xr_get_mouse_button");
        return builder.CreateCall(f, {builder.getInt32(0)}, "mouse.left");
    }
    if (expr->name == "__mouse_right") {
        llvm::Function* f = module->getFunction("xr_get_mouse_button");
        return builder.CreateCall(f, {builder.getInt32(1)}, "mouse.right");
    }
    if (expr->name == "__mouse_middle") {
        llvm::Function* f = module->getFunction("xr_get_mouse_button");
        return builder.CreateCall(f, {builder.getInt32(2)}, "mouse.middle");
    }
    if (expr->name == "__mouse_wheel") {
        llvm::Function* f = module->getFunction("xr_get_mouse_wheel");
        return builder.CreateCall(f, {}, "mouse.wheel");
    }

    // Keyboard keys: __keyboard_w/a/s/d/space/shift/ctrl → VK codes
    // VK_W=0x57, VK_A=0x41, VK_S=0x53, VK_D=0x44, VK_SPACE=0x20, VK_SHIFT=0x10, VK_CONTROL=0x11
    if (expr->name.rfind("__keyboard_", 0) == 0) {
        std::string keyName = expr->name.substr(11);  // after "__keyboard_"
        int vkCode = 0;
        if (keyName == "w") vkCode = 0x57;
        else if (keyName == "a") vkCode = 0x41;
        else if (keyName == "s") vkCode = 0x53;
        else if (keyName == "d") vkCode = 0x44;
        else if (keyName == "space") vkCode = 0x20;
        else if (keyName == "shift") vkCode = 0x10;
        else if (keyName == "ctrl") vkCode = 0x11;
        else {
            addError("Unknown keyboard key: " + keyName);
            return nullptr;
        }
        llvm::Function* f = module->getFunction("xr_get_key");
        return builder.CreateCall(f, {builder.getInt32(vkCode)}, ("keyboard." + keyName).c_str());
    }

    // Camera move: __camera_move_forward/backward/left/right/up/down(distance)
    if (expr->name.rfind("__camera_move_", 0) == 0) {
        std::string dirName = expr->name.substr(14);  // after "__camera_move_"
        int dir = 0;
        if (dirName == "forward") dir = 0;
        else if (dirName == "backward") dir = 1;
        else if (dirName == "left") dir = 2;
        else if (dirName == "right") dir = 3;
        else if (dirName == "up") dir = 4;
        else if (dirName == "down") dir = 5;
        else {
            addError("Unknown camera move direction: " + dirName);
            return nullptr;
        }
        llvm::Value* distVal = nullptr;
        if (!expr->args.empty()) {
            distVal = codegen(expr->args[0].get());
            if (!distVal) return nullptr;
            // Convert to float if needed
            if (distVal->getType() == builder.getInt32Ty()) {
                distVal = builder.CreateSIToFP(distVal, builder.getFloatTy(), "dist.f");
            }
        } else {
            distVal = llvm::ConstantFP::get(builder.getFloatTy(), 0.1f);
        }
        llvm::Function* f = module->getFunction("xr_camera_move");
        return builder.CreateCall(f, {builder.getInt32(dir), distVal});
    }

    // Camera look: __camera_look(deltaYaw, deltaPitch)
    if (expr->name == "__camera_look") {
        llvm::Value* dyaw = nullptr, *dpitch = nullptr;
        if (expr->args.size() >= 1) {
            dyaw = codegen(expr->args[0].get());
            if (dyaw && dyaw->getType() == builder.getInt32Ty()) {
                dyaw = builder.CreateSIToFP(dyaw, builder.getFloatTy(), "yaw.f");
            }
        }
        if (expr->args.size() >= 2) {
            dpitch = codegen(expr->args[1].get());
            if (dpitch && dpitch->getType() == builder.getInt32Ty()) {
                dpitch = builder.CreateSIToFP(dpitch, builder.getFloatTy(), "pitch.f");
            }
        }
        if (!dyaw) dyaw = llvm::ConstantFP::get(builder.getFloatTy(), 0.0f);
        if (!dpitch) dpitch = llvm::ConstantFP::get(builder.getFloatTy(), 0.0f);
        llvm::Function* f = module->getFunction("xr_camera_look");
        return builder.CreateCall(f, {dyaw, dpitch});
    }

    // 1. Evaluate the arguments first (values and static types).
    std::vector<llvm::Value*> argVals;
    std::vector<VarType> argTypes;
    for (auto& arg : expr->args) {
        VarType argType = VarType::UNKNOWN;
        if (auto* strLit = dynamic_cast<StringLiteral*>(arg.get())) {
            argType = VarType::STRING;
        } else if (auto* numLit = dynamic_cast<NumberLiteral*>(arg.get())) {
            constexpr int64_t INT32_MAX_VAL = 2147483647LL;
            if (numLit->value > INT32_MAX_VAL || numLit->value < -INT32_MAX_VAL - 1) {
                argType = VarType::LONG;
            } else {
                argType = VarType::INT;
            }
        } else if (dynamic_cast<FloatLiteral*>(arg.get())) {
            argType = VarType::FLOAT;
        } else if (auto* varExpr = dynamic_cast<VariableExpression*>(arg.get())) {
            auto typeIt = localTypes.find(varExpr->name);
            if (typeIt != localTypes.end()) {
                argType = typeIt->second;
            }
        }
        argTypes.push_back(argType);
        
        llvm::Value* argVal = codegen(arg.get());
        if (!argVal) return nullptr;
        argVals.push_back(argVal);
    }
    
    // 2. Resolve the callee - monomorphized instances first.
    std::string funcName = expr->ns.empty() ? expr->name : (expr->ns + ":" + expr->name);
    auto bareFn = [](const std::string& s) { size_t p = s.rfind(':'); return p == std::string::npos ? s : s.substr(p + 1); };
    llvm::Function* callee = nullptr;
    for (auto rit = activeAutoInstances.rbegin(); rit != activeAutoInstances.rend(); ++rit) {
        if (bareFn(std::get<0>(*rit)) == bareFn(funcName)) {
            callee = module->getFunction(std::get<1>(*rit));
            break;
        }
    }
    if (!callee) {
        for (auto it = monomorphized.begin(); it != monomorphized.end(); ++it) {
            if (bareFn(it->first) != bareFn(funcName)) continue;
            for (auto& inst : it->second) {
                bool ok = inst.second.size() == argTypes.size();
                for (size_t ti = 0; ok && ti < argTypes.size(); ti++) {
                    if (argTypes[ti] != VarType::UNKNOWN && inst.second[ti] != argTypes[ti]) ok = false;
                }
                if (ok) { callee = module->getFunction(inst.first); break; }
            }
            if (callee) break;
        }
    }
    if (!callee) {
        callee = module->getFunction(funcName);
    }
    
    // If function not found and no namespace specified, try to find by name only
    if (!callee && expr->ns.empty()) {
        callee = module->getFunction(expr->name);
        
        // If still not found, search for functions with matching name
        if (!callee) {
            for (auto it = module->begin(); it != module->end(); ++it) {
                std::string fname = it->getName().str();
                size_t colonPos = fname.find(':');
                if (colonPos != std::string::npos) {
                    std::string pureName = fname.substr(colonPos + 1);
                    if (pureName == expr->name) {
                        callee = &(*it);
                        break;
                    }
                }
            }
        }
    }
    
    if (!callee) {
        // Provide suggestions for similar function names
        std::vector<std::string> candidates;
        for (auto it = module->begin(); it != module->end(); ++it) {
            candidates.push_back(it->getName().str());
        }
        
        std::vector<std::string> suggestions = findSuggestions(funcName, candidates, 3, 3);
        
        std::string errorMsg = "Unknown function: " + funcName;
        if (!suggestions.empty()) {
            errorMsg += "\n  Did you mean:\n";
            for (size_t i = 0; i < suggestions.size(); i++) {
                errorMsg += "    " + std::to_string(i + 1) + ". " + suggestions[i] + "\n";
            }
        }
        
        addError(errorMsg);
        return nullptr;
    }
    
    // 3. Coerce arguments to the signature; array parameters get a hidden
    //    runtime-length slot right after the pointer.
    std::vector<llvm::Value*> args;
    llvm::FunctionType* calleeFnType = callee->getFunctionType();
    std::string calleeMetaKey = callee->getName().str();
    {
        size_t dollarPos = calleeMetaKey.find("$m");
        if (dollarPos != std::string::npos) calleeMetaKey = calleeMetaKey.substr(0, dollarPos);
    }
    auto callMetaIt = functionParamMeta.find(calleeMetaKey);
    if (callMetaIt == functionParamMeta.end()) {
        auto bareMeta = [](const std::string& s) {
            size_t p = s.rfind(':');
            return p == std::string::npos ? s : s.substr(p + 1);
        };
        std::string bareName = bareMeta(callee->getName().str());
        for (auto it = functionParamMeta.begin(); it != functionParamMeta.end(); ++it) {
            if (bareMeta(it->first) == bareName) {
                callMetaIt = it;
                break;
            }
        }
    }
    
    size_t paramSlot = 0;
    for (size_t userArgIdx = 0; userArgIdx < expr->args.size(); userArgIdx++) {
        bool paramIsArray = false;
        int64_t paramFixedLen = 0;
        if (callMetaIt != functionParamMeta.end() && paramSlot < callMetaIt->second.size()) {
            paramIsArray = callMetaIt->second[paramSlot].isArray;
            paramFixedLen = callMetaIt->second[paramSlot].fixedLen;
        }
        
        if (paramSlot < calleeFnType->getNumParams()) {
            argVals[userArgIdx] = coerceValue(argVals[userArgIdx], calleeFnType->getParamType(paramSlot));
        }
        args.push_back(argVals[userArgIdx]);
        paramSlot++;
        
        if (paramIsArray) {
            int64_t knownLen = 0;
            bool known = false;
            if (auto* ve = dynamic_cast<VariableExpression*>(expr->args[userArgIdx].get())) {
                auto lenIt = arrayLengths.find(ve->name);
                if (lenIt != arrayLengths.end()) {
                    knownLen = lenIt->second;
                    known = true;
                }
            }
            if (paramFixedLen > 0) {
                knownLen = paramFixedLen;
                known = true;
            }
            if (!known) {
                addWarning("Array argument length unknown at call site; using 0");
            }
            args.push_back(createConstInt(context, builder.getInt64Ty(), knownLen));
            paramSlot++;
        }
    }
    
    callArgTypes[funcName] = argTypes;
    
    llvm::CallInst* callInst = builder.CreateCall(callee->getFunctionType(), callee, args);
    
    // The concrete symbol wins first (monomorphized instances carry their own
    // return types); the bare AST name is the fallback for plain functions.
    VarType callRetType = getFunctionReturnType(callee->getName().str());
    if (callRetType == VarType::UNKNOWN) {
        callRetType = getFunctionReturnType(funcName);
    }
    if (callRetType != VarType::UNKNOWN) {
        if (callRetType == VarType::DOUBLE) {
            return builder.CreateBitCast(callInst, builder.getDoubleTy(), "double.ret");
        } else if (callRetType == VarType::FLOAT) {
            llvm::Value* bits = callInst;
            bits = builder.CreateBitCast(bits, builder.getDoubleTy(), "float.ret.bits");
            return builder.CreateFPTrunc(bits, builder.getFloatTy(), "float.ret");
        } else if (callRetType == VarType::BOOL) {
            return builder.CreateTrunc(callInst, builder.getInt1Ty(), "bool.ret");
        } else if (callRetType == VarType::STRING) {
            // Convert int64 back to pointer for string return
            return builder.CreateIntToPtr(callInst, builder.getPtrTy(), "string.ret.ptr");
        } else if (callRetType == VarType::INT) {
            return builder.CreateTrunc(callInst, builder.getInt32Ty(), "int.ret");
        }
    }
    
    return callInst;
}

llvm::Value* LLVMCodegen::codegen(ArrayRangeExpression* expr) {
    if (expr->isSlice && expr->array) {
        llvm::Value* arrVal = codegen(expr->array.get());
        if (!arrVal) return nullptr;
        
        llvm::Value* startVal = codegen(expr->start.get());
        if (!startVal) return nullptr;
        
        llvm::Value* endVal = codegen(expr->end.get());
        if (!endVal) return nullptr;
        
        int64_t knownArrayLen = 0;
        if (auto* varExpr = dynamic_cast<VariableExpression*>(expr->array.get())) {
            auto lenIt = arrayLengths.find(varExpr->name);
            if (lenIt != arrayLengths.end()) {
                knownArrayLen = lenIt->second;
            }
        }
        
        llvm::Value* sliceSize = builder.CreateSub(endVal, startVal, "slice.size");
        sliceSize = builder.CreateAdd(sliceSize, createConstInt(context, builder.getInt32Ty(), 1), "slice.size.adj");
        
        llvm::Value* sliceSizeExt = builder.CreateSExt(sliceSize, builder.getInt64Ty(), "slice.size.ext");
        llvm::Value* allocSize = builder.CreateMul(sliceSizeExt, createConstInt(context, builder.getInt64Ty(), 4), "alloc.size");
        
        llvm::Function* mallocFunc = module->getFunction("malloc");
        if (!mallocFunc) {
            llvm::FunctionType* mallocType = llvm::FunctionType::get(llvm::PointerType::get(context, 0), {builder.getInt64Ty()}, false);
            mallocFunc = llvm::Function::Create(mallocType, llvm::Function::ExternalLinkage, 0, "malloc", module);
        }
        llvm::Value* rawPtr = builder.CreateCall(mallocFunc, {allocSize}, "slice.alloc");
        llvm::Value* slicePtr = rawPtr;
        
        llvm::Function* func = builder.GetInsertBlock()->getParent();
        llvm::BasicBlock* condBB = llvm::BasicBlock::Create(context, "slice.cond", func);
        llvm::BasicBlock* bodyBB = llvm::BasicBlock::Create(context, "slice.body", func);
        llvm::BasicBlock* endBB = llvm::BasicBlock::Create(context, "slice.end", func);
        
        llvm::AllocaInst* iAlloca = builder.CreateAlloca(builder.getInt32Ty(), nullptr, "slice.i");
        builder.CreateStore(createConstInt(context, builder.getInt32Ty(), 0), iAlloca);
        
        builder.CreateBr(condBB);
        
        builder.SetInsertPoint(condBB);
        llvm::Value* iVal = builder.CreateLoad(builder.getInt32Ty(), iAlloca, "slice.i.val");
        llvm::Value* cond = builder.CreateICmpSLT(iVal, sliceSize, "slice.cond");
        builder.CreateCondBr(cond, bodyBB, endBB);
        
        builder.SetInsertPoint(bodyBB);
        llvm::Value* srcIdx = builder.CreateAdd(startVal, iVal, "src.idx");
        llvm::Value* srcIdxExt = builder.CreateSExt(srcIdx, builder.getInt64Ty(), "src.idx.ext");
        llvm::Value* srcElemPtr = builder.CreateGEP(builder.getInt32Ty(), arrVal, srcIdxExt, "src.elem.ptr");
        llvm::Value* elem = builder.CreateLoad(builder.getInt32Ty(), srcElemPtr, "elem");
        
        llvm::Value* dstElemPtr = builder.CreateGEP(builder.getInt32Ty(), slicePtr, builder.CreateSExt(iVal, builder.getInt64Ty()), "dst.elem.ptr");
        builder.CreateStore(elem, dstElemPtr);
        
        llvm::Value* nextI = builder.CreateAdd(iVal, createConstInt(context, builder.getInt32Ty(), 1), "next.i");
        builder.CreateStore(nextI, iAlloca);
        builder.CreateBr(condBB);
        
        builder.SetInsertPoint(endBB);
        
        return slicePtr;
    }
    
    llvm::Value* startVal = codegen(expr->start.get());
    if (!startVal) return nullptr;
    
    llvm::Value* endVal = codegen(expr->end.get());
    if (!endVal) return nullptr;
    
    llvm::Function* func = builder.GetInsertBlock()->getParent();
    llvm::BasicBlock* entryBB = builder.GetInsertBlock();
    
    llvm::BasicBlock* randBB = llvm::BasicBlock::Create(context, "rand.block", func);
    llvm::BasicBlock* mergeBB = llvm::BasicBlock::Create(context, "rand.merge", func);
    
    llvm::Value* isRandom = builder.CreateICmpEQ(
        builder.CreateGlobalString(expr->accessType, "access.type"),
        builder.CreateGlobalString("rnd", "rnd.str")
    );
    
    builder.CreateCondBr(isRandom, randBB, mergeBB);
    
    builder.SetInsertPoint(randBB);
    usesRandomBuiltin = true;
    llvm::Function* randFunc = module->getFunction("rand");
    if (!randFunc) {
        llvm::FunctionType* randType = llvm::FunctionType::get(builder.getInt32Ty(), false);
        randFunc = llvm::Function::Create(randType, llvm::Function::ExternalLinkage, 0, "rand", module);
    }
    
    llvm::Value* randVal = builder.CreateCall(randFunc);
    llvm::Value* range = builder.CreateSub(endVal, startVal);
    range = builder.CreateAdd(range, createConstInt(context, builder.getInt32Ty(), 1));
    llvm::Value* modVal = builder.CreateSRem(randVal, range);
    llvm::Value* result = builder.CreateAdd(modVal, startVal);
    builder.CreateBr(mergeBB);
    
    builder.SetInsertPoint(mergeBB);
    llvm::PHINode* phi = builder.CreatePHI(builder.getInt32Ty(), 2, "range.result");
    phi->addIncoming(result, randBB);
    phi->addIncoming(startVal, entryBB);
    
    return phi;
}

llvm::Value* LLVMCodegen::codegen(ArrayLiteral* expr) {
    // The surrounding declaration can request a specific element type. Without
    // a hint we keep the historical behaviour (int / long / string arrays).
    VarType hint = arrayLiteralHint;
    llvm::Type* hintElemType = nullptr;
    size_t hintElemSize = 0;
    switch (hint) {
        case VarType::INT:
        case VarType::ARRAY_INT:
            hintElemType = builder.getInt32Ty();
            hintElemSize = 4;
            break;
        case VarType::LONG:
        case VarType::ARRAY_LONG:
            hintElemType = builder.getInt64Ty();
            hintElemSize = 8;
            break;
        case VarType::FLOAT:
        case VarType::ARRAY_FLOAT:
            hintElemType = builder.getFloatTy();
            hintElemSize = 4;
            break;
        case VarType::DOUBLE:
        case VarType::ARRAY_DOUBLE:
            hintElemType = builder.getDoubleTy();
            hintElemSize = 8;
            break;
        case VarType::BOOL:
        case VarType::ARRAY_BOOL:
            hintElemType = builder.getInt1Ty();
            hintElemSize = 1;
            break;
        default:
            break;
    }

    if (expr->isRange) {
        llvm::Value* startVal = codegen(expr->rangeStart.get());
        if (!startVal) return nullptr;
        
        llvm::Value* endVal = codegen(expr->rangeEnd.get());
        if (!endVal) return nullptr;
        
        if (auto* startInt = llvm::dyn_cast<llvm::ConstantInt>(startVal)) {
            if (auto* endInt = llvm::dyn_cast<llvm::ConstantInt>(endVal)) {
                int64_t start = startInt->getSExtValue();
                int64_t end = endInt->getSExtValue();
                int64_t size = end - start + 1;
                
                if (size > 0 && size < 10000) {
                    llvm::Type* elemType = hintElemType ? hintElemType : builder.getInt32Ty();
                    size_t elemSize = hintElemSize ? hintElemSize : 4;
                    llvm::Function* mallocFunc = module->getFunction("malloc");
                    llvm::Value* allocSize = createConstInt(context, builder.getInt64Ty(), size * (int64_t)elemSize);
                    llvm::Value* arrPtr = builder.CreateCall(mallocFunc, {allocSize}, "arr.alloc");
                    
                    for (int64_t i = 0; i < size; i++) {
                        llvm::Value* idx = createConstInt(context, builder.getInt64Ty(), i);
                        llvm::Value* elemPtr = builder.CreateGEP(elemType, arrPtr, idx, "elem.ptr");
                        llvm::Value* val = createConstInt(context, builder.getInt64Ty(), start + i);
                        val = coerceValue(val, elemType);
                        builder.CreateStore(val, elemPtr);
                    }
                    
                    return arrPtr;
                }
            }
        }
        
        addError("Range array must have constant integer bounds");
        return nullptr;
    }
    
    size_t size = expr->elements.size();
    if (size == 0) {
        return llvm::ConstantPointerNull::get(builder.getPtrTy());
    }
    
    bool isStringArray = false;
    bool isLongArray = false;
    bool isFloatArray = false;
    size_t elemSize = 4;
    
    if (!expr->elements.empty()) {
        if (auto* strLit = dynamic_cast<StringLiteral*>(expr->elements[0].get())) {
            isStringArray = true;
            elemSize = 8;
            (void)strLit;
        } else if (dynamic_cast<FloatLiteral*>(expr->elements[0].get())) {
            isFloatArray = true;
            elemSize = 4;
        } else if (auto* numLit = dynamic_cast<NumberLiteral*>(expr->elements[0].get())) {
            constexpr int64_t INT32_MAX_VAL = 2147483647LL;
            if (numLit->value > INT32_MAX_VAL || numLit->value < -INT32_MAX_VAL - 1) {
                isLongArray = true;
                elemSize = 8;
            }
        }
    }
    
    llvm::Function* mallocFunc = module->getFunction("malloc");
    if (!isStringArray && hintElemType) {
        elemSize = hintElemSize;
    }
    llvm::Value* allocSize = createConstInt(context, builder.getInt64Ty(), size * elemSize);
    llvm::Value* arrPtr = builder.CreateCall(mallocFunc, {allocSize}, "arr.alloc");
    
    llvm::Type* elemType = builder.getInt32Ty();
    if (isStringArray) {
        elemType = static_cast<llvm::Type*>(builder.getInt8Ty()->getPointerTo());
    } else if (isLongArray) {
        elemType = static_cast<llvm::Type*>(builder.getInt64Ty());
    } else if (isFloatArray) {
        elemType = static_cast<llvm::Type*>(builder.getFloatTy());
    }
    if (!isStringArray && hintElemType) {
        elemType = hintElemType;
    }
    
    for (size_t i = 0; i < size; i++) {
        llvm::Value* elemVal = codegen(expr->elements[i].get());
        if (!elemVal) return nullptr;
        
        if (!isStringArray) {
            if (elemVal->getType()->isIntegerTy(1)) {
                elemVal = builder.CreateZExtOrTrunc(elemVal, isLongArray ? builder.getInt64Ty() : builder.getInt32Ty(), "boolext");
            }
            elemVal = coerceValue(elemVal, elemType);
        }
        
        llvm::Value* idx = createConstInt(context, builder.getInt64Ty(), i);
        llvm::Value* elemPtr = builder.CreateGEP(elemType, arrPtr, idx, "elem.ptr");
        builder.CreateStore(elemVal, elemPtr);
    }
    
    return arrPtr;
}

llvm::Value* LLVMCodegen::codegen(ArrayIndexExpression* expr) {
    llvm::Value* arrVal = codegen(expr->array.get());
    if (!arrVal) return nullptr;
    
    llvm::Value* idxVal = codegen(expr->index.get());
    if (!idxVal) return nullptr;
    
    // Float/double indexes are truncated toward zero.
    if (idxVal->getType()->isFloatingPointTy()) {
        idxVal = builder.CreateFPToSI(idxVal, builder.getInt64Ty(), "idx.fptosi");
    }
    if (idxVal->getType()->isIntegerTy(1)) {
        idxVal = builder.CreateZExt(idxVal, builder.getInt32Ty(), "idx.boolext");
    }
    
    int64_t knownArrayLen = 0;
    VarType arrType = VarType::UNKNOWN;
    if (auto* varExpr = dynamic_cast<VariableExpression*>(expr->array.get())) {
        auto lenIt = arrayLengths.find(varExpr->name);
        if (lenIt != arrayLengths.end()) {
            knownArrayLen = lenIt->second;
        }
        auto typeIt = localTypes.find(varExpr->name);
        if (typeIt != localTypes.end()) {
            arrType = typeIt->second;
        }
    }
    
    llvm::Value* finalIdx = idxVal;
    
    if (auto* constIdx = llvm::dyn_cast<llvm::ConstantInt>(idxVal)) {
        int64_t idx = constIdx->getSExtValue();
        if (idx < 0 && knownArrayLen > 0) {
            int64_t adjustedIdx = knownArrayLen + idx;
            finalIdx = createConstInt(context, builder.getInt64Ty(), adjustedIdx);
        } else if (idx < 0) {
            addWarning("Negative array index without known array length");
        }
    } else {
        if (knownArrayLen > 0) {
            llvm::Type* idxType = idxVal->getType();
            if (!idxType->isIntegerTy()) {
                idxType = builder.getInt64Ty();
            }
            auto* idxIntType = llvm::cast<llvm::IntegerType>(idxType);
            llvm::Value* negCheck = builder.CreateICmpSLT(idxVal, createConstInt(context, idxIntType, 0), "neg.check");
            llvm::Value* adjustedIdx = builder.CreateAdd(
                createConstInt(context, idxIntType, knownArrayLen),
                idxVal,
                "adj.idx"
            );
            finalIdx = builder.CreateSelect(negCheck, adjustedIdx, idxVal, "final.idx");
        }
    }
    
    llvm::Value* idxExt = finalIdx;
    if (finalIdx->getType()->isIntegerTy(32)) {
        idxExt = builder.CreateSExt(finalIdx, builder.getInt64Ty(), "idx.ext");
    }
    
    llvm::Type* elemType = getArrayElementType(arrType);
    llvm::Value* elemPtr = builder.CreateGEP(elemType, arrVal, idxExt, "arr.elem.ptr");
    return builder.CreateLoad(elemType, elemPtr, "arr.elem");
}

llvm::Value* LLVMCodegen::codegen(UpdateExpression* expr) {
    if (!expr->target) return nullptr;
    
    llvm::Value* elemPtr = nullptr;   // set for arr[i] targets
    llvm::Value* oldVal = nullptr;
    
    if (auto* varExpr = dynamic_cast<VariableExpression*>(expr->target.get())) {
        auto it = locals.find(varExpr->name);
        if (it == locals.end()) {
            addError("Variable '" + varExpr->name + "' used before declaration");
            return nullptr;
        }
        llvm::Type* allocaTy = it->second->getAllocatedType();
        if (!allocaTy->isIntegerTy() && !allocaTy->isFloatingPointTy()) {
            addError("'++' / '--' needs a numeric variable");
            return nullptr;
        }
        oldVal = builder.CreateLoad(allocaTy, it->second, "upd.old");
        llvm::Value* newVal = nullptr;
        if (allocaTy->isFloatingPointTy()) {
            newVal = builder.CreateFAdd(oldVal, llvm::ConstantFP::get(allocaTy, expr->increment ? 1.0 : -1.0), "upd.new");
        } else {
            newVal = builder.CreateAdd(oldVal, createConstInt(context, llvm::cast<llvm::IntegerType>(allocaTy), expr->increment ? 1 : -1), "upd.new");
        }
        builder.CreateStore(newVal, it->second);
        return expr->postfix ? oldVal : newVal;
    }
    
    if (auto* arrIdx = dynamic_cast<ArrayIndexExpression*>(expr->target.get())) {
        // Reuse the read path to get the element pointer.
        if (auto* varExpr = dynamic_cast<VariableExpression*>(arrIdx->array.get())) {
            auto it = locals.find(varExpr->name);
            if (it == locals.end()) {
                addError("Variable '" + varExpr->name + "' used before declaration");
                return nullptr;
            }
            auto typeIt = localTypes.find(varExpr->name);
            VarType arrType = typeIt != localTypes.end() ? typeIt->second : VarType::UNKNOWN;
            bool isArrayType = arrType == VarType::ARRAY_INT || arrType == VarType::ARRAY_LONG ||
                               arrType == VarType::ARRAY_FLOAT || arrType == VarType::ARRAY_DOUBLE ||
                               arrType == VarType::ARRAY_BOOL || arrType == VarType::ARRAY_STRING;
            if (!isArrayType) {
                addError("'++' / '--' needs a numeric array element");
                return nullptr;
            }
            llvm::Value* arrPtr = builder.CreateLoad(llvm::PointerType::get(context, 0), it->second, "arr.ptr.load");
            
            llvm::Value* idxVal = codegen(arrIdx->index.get());
            if (!idxVal) return nullptr;
            if (idxVal->getType()->isFloatingPointTy()) {
                idxVal = builder.CreateFPToSI(idxVal, builder.getInt64Ty(), "idx.fptosi");
            }
            if (idxVal->getType()->isIntegerTy(1)) {
                idxVal = builder.CreateZExt(idxVal, builder.getInt32Ty(), "idx.boolext");
            }
            int64_t knownArrayLen = 0;
            auto lenIt = arrayLengths.find(varExpr->name);
            if (lenIt != arrayLengths.end()) knownArrayLen = lenIt->second;
            
            llvm::Value* finalIdx = idxVal;
            if (auto* constIdx = llvm::dyn_cast<llvm::ConstantInt>(idxVal)) {
                int64_t idx = constIdx->getSExtValue();
                if (idx < 0 && knownArrayLen > 0) {
                    finalIdx = createConstInt(context, builder.getInt64Ty(), knownArrayLen + idx);
                }
            } else if (knownArrayLen > 0) {
                auto* idxIntType = llvm::cast<llvm::IntegerType>(idxVal->getType());
                llvm::Value* negCheck = builder.CreateICmpSLT(idxVal, createConstInt(context, idxIntType, 0), "neg.check");
                llvm::Value* adjusted = builder.CreateAdd(createConstInt(context, idxIntType, knownArrayLen), idxVal, "adj.idx");
                finalIdx = builder.CreateSelect(negCheck, adjusted, idxVal, "final.idx");
            }
            llvm::Value* idxExt = finalIdx;
            if (finalIdx->getType()->isIntegerTy(32)) {
                idxExt = builder.CreateSExt(finalIdx, builder.getInt64Ty(), "idx.ext");
            }
            
            llvm::Type* elemType = getArrayElementType(arrType);
            if (!elemType->isIntegerTy() && !elemType->isFloatingPointTy()) {
                addError("'++' / '--' needs a numeric array element");
                return nullptr;
            }
            elemPtr = builder.CreateGEP(elemType, arrPtr, idxExt, "upd.elem.ptr");
            oldVal = builder.CreateLoad(elemType, elemPtr, "upd.old");
            llvm::Value* newVal = nullptr;
            if (elemType->isFloatingPointTy()) {
                newVal = builder.CreateFAdd(oldVal, llvm::ConstantFP::get(elemType, expr->increment ? 1.0 : -1.0), "upd.new");
            } else {
                newVal = builder.CreateAdd(oldVal, createConstInt(context, llvm::cast<llvm::IntegerType>(elemType), expr->increment ? 1 : -1), "upd.new");
            }
            builder.CreateStore(newVal, elemPtr);
            return expr->postfix ? oldVal : newVal;
        }
        addError("'++' / '--' needs a variable or an array element");
        return nullptr;
    }
    
    addError("'++' / '--' needs a variable or an array element");
    return nullptr;
}

VarType LLVMCodegen::getExpressionType(Expression* expr) {
    if (auto* strLit = dynamic_cast<StringLiteral*>(expr)) {
        return VarType::STRING;
    } else if (auto* numLit = dynamic_cast<NumberLiteral*>(expr)) {
        constexpr int64_t INT32_MAX_VAL = 2147483647LL;
        if (numLit->value > INT32_MAX_VAL || numLit->value < -INT32_MAX_VAL - 1) {
            return VarType::LONG;
        }
        return VarType::INT;
    } else if (auto* floatLit = dynamic_cast<FloatLiteral*>(expr)) {
        return VarType::FLOAT;
    } else if (auto* boolLit = dynamic_cast<BooleanLiteral*>(expr)) {
        return VarType::BOOL;
    } else if (auto* varExpr = dynamic_cast<VariableExpression*>(expr)) {
        auto typeIt = localTypes.find(varExpr->name);
        if (typeIt != localTypes.end()) {
            return typeIt->second;
        }
    } else if (auto* unary = dynamic_cast<UnaryOp*>(expr)) {
        return getExpressionType(unary->expr.get());
    } else if (auto* arrIdx = dynamic_cast<ArrayIndexExpression*>(expr)) {
        VarType arrType = getExpressionType(arrIdx->array.get());
        switch (arrType) {
            case VarType::ARRAY_INT: return VarType::INT;
            case VarType::ARRAY_LONG: return VarType::LONG;
            case VarType::ARRAY_FLOAT: return VarType::FLOAT;
            case VarType::ARRAY_DOUBLE: return VarType::DOUBLE;
            case VarType::ARRAY_BOOL: return VarType::BOOL;
            case VarType::ARRAY_STRING: return VarType::STRING;
            default: return VarType::UNKNOWN;
        }
    } else if (auto* callExpr = dynamic_cast<CallExpression*>(expr)) {
        std::string funcName = callExpr->ns.empty() ? callExpr->name : (callExpr->ns + ":" + callExpr->name);
        return getFunctionReturnType(funcName);
    } else if (auto* binOp = dynamic_cast<BinaryOp*>(expr)) {
        VarType leftType = getExpressionType(binOp->left.get());
        VarType rightType = getExpressionType(binOp->right.get());
        if (leftType == VarType::STRING || rightType == VarType::STRING) {
            return VarType::STRING;
        }
        if (leftType == VarType::DOUBLE || rightType == VarType::DOUBLE) {
            return VarType::DOUBLE;
        }
        if (leftType == VarType::FLOAT || rightType == VarType::FLOAT) {
            return VarType::FLOAT;
        }
        if (leftType == VarType::LONG || rightType == VarType::LONG) {
            return VarType::LONG;
        }
        return VarType::INT;
    }
    return VarType::UNKNOWN;
}


} // namespace xfawa

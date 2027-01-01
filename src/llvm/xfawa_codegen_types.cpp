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

llvm::Type* LLVMCodegen::getLLVMType(VarType type) {
    switch (type) {
        case VarType::INT:
            return builder.getInt32Ty();
        case VarType::LONG:
            return builder.getInt64Ty();
        case VarType::FLOAT:
            return builder.getFloatTy();
        case VarType::DOUBLE:
            return builder.getDoubleTy();
        case VarType::BOOL:
            return builder.getInt1Ty();
        case VarType::STRING:
            return llvm::PointerType::get(context, 0);
        case VarType::PTR:
            return llvm::PointerType::get(context, 0);
        case VarType::FNPTR:
            return llvm::PointerType::get(context, 0);
        case VarType::ARRAY_INT:
            return llvm::PointerType::get(context, 0);
        case VarType::ARRAY_LONG:
            return llvm::PointerType::get(context, 0);
        case VarType::ARRAY_FLOAT:
            return llvm::PointerType::get(context, 0);
        case VarType::ARRAY_DOUBLE:
            return llvm::PointerType::get(context, 0);
        case VarType::ARRAY_BOOL:
            return llvm::PointerType::get(context, 0);
        case VarType::ARRAY_STRING:
            return llvm::PointerType::get(context, 0);
        default:
            return builder.getInt32Ty();
    }
}

llvm::Function* LLVMCodegen::getOrDeclareFunction(const std::string& name, llvm::FunctionType* ty) {
    llvm::Function* fn = module->getFunction(name);
    if (!fn) {
        fn = llvm::Function::Create(ty, llvm::Function::ExternalLinkage, 0, name, module);
    }
    return fn;
}

llvm::Value* LLVMCodegen::emitTypedStringParse(llvm::Value* buffer, VarType type,
                                               const std::string& tag, const std::string& errPrefix) {
    // Only numeric and bool targets are parsed; strings are returned as-is.
    switch (type) {
        case VarType::INT:
        case VarType::LONG:
        case VarType::FLOAT:
        case VarType::DOUBLE:
        case VarType::BOOL:
            break;
        default:
            return buffer;
    }
    
    auto declareFn = [&](const char* name, llvm::FunctionType* ty) {
        return getOrDeclareFunction(name, ty);
    };
    llvm::Function* strtollFunc = declareFn("strtoll", llvm::FunctionType::get(
        builder.getInt64Ty(),
        {builder.getInt8Ty()->getPointerTo(), builder.getInt8Ty()->getPointerTo()->getPointerTo(), builder.getInt32Ty()}, false));
    llvm::Function* strtodFunc = declareFn("strtod", llvm::FunctionType::get(
        builder.getDoubleTy(),
        {builder.getInt8Ty()->getPointerTo(), builder.getInt8Ty()->getPointerTo()->getPointerTo()}, false));
    llvm::Function* strcmpFunc = declareFn("strcmp", llvm::FunctionType::get(
        builder.getInt32Ty(), {builder.getInt8Ty()->getPointerTo(), builder.getInt8Ty()->getPointerTo()}, false));
    llvm::Function* strlenFunc = declareFn("strlen", llvm::FunctionType::get(
        builder.getInt64Ty(), {builder.getInt8Ty()->getPointerTo()}, false));
    llvm::Function* fprintfFunc = declareFn("fprintf", llvm::FunctionType::get(
        builder.getInt32Ty(), {builder.getPtrTy(), builder.getPtrTy()}, true));
    llvm::Function* exitFunc = declareFn("exit", llvm::FunctionType::get(llvm::Type::getVoidTy(context), {builder.getInt32Ty()}, false));
    llvm::Function* abortFunc = declareFn("abort", llvm::FunctionType::get(llvm::Type::getVoidTy(context), {}, false));
    llvm::Function* errnoFunc = declareFn("_errno", llvm::FunctionType::get(builder.getPtrTy(), {}, false));
    exitFunc->setDoesNotReturn();
    abortFunc->setDoesNotReturn();
    
    llvm::Function* currentFunc = builder.GetInsertBlock()->getParent();
    
    llvm::Type* slotType = builder.getPtrTy();
    switch (type) {
        case VarType::INT: slotType = builder.getInt32Ty(); break;
        case VarType::LONG: slotType = builder.getInt64Ty(); break;
        case VarType::FLOAT: slotType = builder.getFloatTy(); break;
        case VarType::DOUBLE: slotType = builder.getDoubleTy(); break;
        case VarType::BOOL: slotType = builder.getInt1Ty(); break;
        default: slotType = builder.getPtrTy(); break;
    }
    llvm::Value* resultSlot = nullptr;
    {
        llvm::IRBuilderBase::InsertPoint ipSave = builder.saveIP();
        llvm::BasicBlock* entryBB2 = &currentFunc->getEntryBlock();
        if (entryBB2->empty()) builder.SetInsertPoint(entryBB2);
        else builder.SetInsertPoint(entryBB2, entryBB2->getFirstInsertionPt());
        resultSlot = builder.CreateAlloca(slotType, nullptr, tag + ".result.slot");
        builder.restoreIP(ipSave);
    }
    
    llvm::BasicBlock* resultBB = llvm::BasicBlock::Create(context, tag + ".result", currentFunc);
    
    auto stderrVal = [&]() {
        llvm::Function* iobFunc = getOrDeclareFunction("__acrt_iob_func",
            llvm::FunctionType::get(builder.getPtrTy(), {builder.getInt32Ty()}, false));
        return builder.CreateCall(iobFunc, {builder.getInt32(2)}, "stderr_val");
    };
    auto emitFail = [&](const char* what) {
        std::string fmt = std::string("[") + errPrefix + " error] '%s' is not a valid " + what + "\n";
        builder.CreateCall(fprintfFunc, {stderrVal(), builder.CreateGlobalStringPtr(fmt, tag + ".err.fmt"), buffer});
        builder.CreateCall(exitFunc, {builder.getInt32(1)});
        builder.CreateUnreachable();
    };
    auto emitOverflow = [&](const char* what) {
        std::string fmt = std::string("[") + errPrefix + " error] '%s' overflows " + what + "\n";
        builder.CreateCall(fprintfFunc, {stderrVal(), builder.CreateGlobalStringPtr(fmt, tag + ".of.fmt"), buffer});
        builder.CreateCall(abortFunc, {});
        builder.CreateUnreachable();
    };
    auto emitTrailingCheck = [&](llvm::Value* endPtrVal, llvm::BasicBlock* okBB, llvm::BasicBlock* failBB) {
        llvm::BasicBlock* startBB = llvm::BasicBlock::Create(context, tag + ".trail", currentFunc);
        llvm::BasicBlock* loopBB = llvm::BasicBlock::Create(context, tag + ".trail.loop", currentFunc);
        llvm::BasicBlock* advBB = llvm::BasicBlock::Create(context, tag + ".trail.adv", currentFunc);
        builder.CreateCondBr(builder.CreateICmpEQ(endPtrVal, buffer, "trail.empty"), failBB, startBB);
        builder.SetInsertPoint(startBB);
        builder.CreateBr(loopBB);
        builder.SetInsertPoint(loopBB);
        llvm::PHINode* p = builder.CreatePHI(builder.getPtrTy(), 2, "trail.p");
        p->addIncoming(endPtrVal, startBB);
        llvm::Value* c = builder.CreateLoad(builder.getInt8Ty(), p, "trail.c");
        llvm::Value* isNul = builder.CreateICmpEQ(c, builder.getInt8('\0'), "trail.nul");
        llvm::Value* isSpace = builder.CreateICmpEQ(c, builder.getInt8(' '), "trail.space");
        llvm::Value* isTab = builder.CreateICmpEQ(c, builder.getInt8('\t'), "trail.tab");
        llvm::Value* isBlank = builder.CreateOr(isSpace, isTab, "trail.blank");
        builder.CreateCondBr(isNul, okBB, advBB);
        builder.SetInsertPoint(advBB);
        llvm::Value* nextP = builder.CreateGEP(builder.getInt8Ty(), p, builder.getInt64(1), "trail.next");
        p->addIncoming(nextP, advBB);
        builder.CreateCondBr(isBlank, loopBB, failBB);
    };
    
    if (type == VarType::INT) {
        llvm::Value* endSlot = builder.CreateAlloca(builder.getPtrTy(), nullptr, tag + ".endptr");
        // Win64 `long` is 32-bit, so strtol cannot report 64-bit saturation;
        // strtoll + the value-range check below is exact.
        llvm::Value* rawVal = builder.CreateCall(strtollFunc, {buffer, endSlot, builder.getInt32(10)}, "strtoll_call");
        llvm::BasicBlock* rangeBB = llvm::BasicBlock::Create(context, tag + ".range", currentFunc);
        llvm::BasicBlock* okBB = llvm::BasicBlock::Create(context, tag + ".ok", currentFunc);
        llvm::BasicBlock* ofBB = llvm::BasicBlock::Create(context, tag + ".overflow", currentFunc);
        llvm::BasicBlock* failBB = llvm::BasicBlock::Create(context, tag + ".fail", currentFunc);
        emitTrailingCheck(builder.CreateLoad(builder.getPtrTy(), endSlot, "endptr.load"), rangeBB, failBB);
        builder.SetInsertPoint(rangeBB);
        llvm::Value* leMax = builder.CreateICmpSLE(rawVal, builder.getInt64(2147483647), "int.le.max");
        llvm::Value* geMin = builder.CreateICmpSGE(rawVal, builder.getInt64(-2147483648LL), "int.ge.min");
        builder.CreateCondBr(builder.CreateAnd(leMax, geMin, "int.inrange"), okBB, ofBB);
        builder.SetInsertPoint(ofBB);
        emitOverflow("int");
        builder.SetInsertPoint(failBB);
        emitFail("int");
        builder.SetInsertPoint(okBB);
        builder.CreateStore(builder.CreateTrunc(rawVal, builder.getInt32Ty(), "int_trunc"), resultSlot);
        builder.CreateBr(resultBB);
    }
    else if (type == VarType::LONG) {
        llvm::Value* endSlot = builder.CreateAlloca(builder.getPtrTy(), nullptr, tag + ".endptr");
        builder.CreateStore(builder.getInt32(0), builder.CreateCall(errnoFunc, {}, "errno.ptr"), "errno.clear");
        llvm::Value* rawVal = builder.CreateCall(strtollFunc, {buffer, endSlot, builder.getInt32(10)}, "strtoll_call");
        llvm::BasicBlock* errBB = llvm::BasicBlock::Create(context, tag + ".errcheck", currentFunc);
        llvm::BasicBlock* okBB = llvm::BasicBlock::Create(context, tag + ".ok", currentFunc);
        llvm::BasicBlock* ofBB = llvm::BasicBlock::Create(context, tag + ".overflow", currentFunc);
        llvm::BasicBlock* failBB = llvm::BasicBlock::Create(context, tag + ".fail", currentFunc);
        emitTrailingCheck(builder.CreateLoad(builder.getPtrTy(), endSlot, "endptr.load"), errBB, failBB);
        builder.SetInsertPoint(errBB);
        llvm::Value* e = builder.CreateLoad(builder.getInt32Ty(), builder.CreateCall(errnoFunc, {}, "errno.ptr2"), "errno.val");
        // ERANGE == 34
        builder.CreateCondBr(builder.CreateICmpEQ(e, builder.getInt32(34), "errno.erange"), ofBB, okBB);
        builder.SetInsertPoint(ofBB);
        emitOverflow("long");
        builder.SetInsertPoint(failBB);
        emitFail("long");
        builder.SetInsertPoint(okBB);
        builder.CreateStore(rawVal, resultSlot);
        builder.CreateBr(resultBB);
    }
    else if (type == VarType::FLOAT || type == VarType::DOUBLE) {
        const char* what = type == VarType::FLOAT ? "float" : "double";
        llvm::Value* endSlot = builder.CreateAlloca(builder.getPtrTy(), nullptr, tag + ".endptr");
        builder.CreateStore(builder.getInt32(0), builder.CreateCall(errnoFunc, {}, "errno.ptr"), "errno.clear");
        llvm::Value* dVal = builder.CreateCall(strtodFunc, {buffer, endSlot}, "strtod_call");
        llvm::BasicBlock* errBB = llvm::BasicBlock::Create(context, tag + ".errcheck", currentFunc);
        llvm::BasicBlock* okBB = llvm::BasicBlock::Create(context, tag + ".ok", currentFunc);
        llvm::BasicBlock* ofBB = llvm::BasicBlock::Create(context, tag + ".overflow", currentFunc);
        llvm::BasicBlock* failBB = llvm::BasicBlock::Create(context, tag + ".fail", currentFunc);
        emitTrailingCheck(builder.CreateLoad(builder.getPtrTy(), endSlot, "endptr.load"), errBB, failBB);
        builder.SetInsertPoint(errBB);
        llvm::Value* e = builder.CreateLoad(builder.getInt32Ty(), builder.CreateCall(errnoFunc, {}, "errno.ptr2"), "errno.val");
        builder.CreateCondBr(builder.CreateICmpEQ(e, builder.getInt32(34), "errno.erange"), ofBB, okBB);
        builder.SetInsertPoint(ofBB);
        emitOverflow(what);
        builder.SetInsertPoint(failBB);
        emitFail(what);
        builder.SetInsertPoint(okBB);
        if (type == VarType::FLOAT) {
            builder.CreateStore(builder.CreateFPTrunc(dVal, builder.getFloatTy(), "double_to_float"), resultSlot);
        } else {
            builder.CreateStore(dVal, resultSlot);
        }
        builder.CreateBr(resultBB);
    }
    else if (type == VarType::BOOL) {
        // Skip leading blanks, trim trailing blanks, then exact-match.
        llvm::BasicBlock* leadLoopBB = llvm::BasicBlock::Create(context, tag + ".lead.loop", currentFunc);
        llvm::BasicBlock* leadBlankBB = llvm::BasicBlock::Create(context, tag + ".lead.blank", currentFunc);
        llvm::BasicBlock* leadAdvBB = llvm::BasicBlock::Create(context, tag + ".lead.adv", currentFunc);
        llvm::BasicBlock* afterLeadBB = llvm::BasicBlock::Create(context, tag + ".afterlead", currentFunc);
        llvm::BasicBlock* trimLoopBB = llvm::BasicBlock::Create(context, tag + ".trim.loop", currentFunc);
        llvm::BasicBlock* trimCheckBB = llvm::BasicBlock::Create(context, tag + ".trim.check", currentFunc);
        llvm::BasicBlock* trimCutBB = llvm::BasicBlock::Create(context, tag + ".trim.cut", currentFunc);
        llvm::BasicBlock* cmpChainBB = llvm::BasicBlock::Create(context, tag + ".cmp", currentFunc);
        llvm::BasicBlock* trueBB = llvm::BasicBlock::Create(context, tag + ".true", currentFunc);
        llvm::BasicBlock* falseBB = llvm::BasicBlock::Create(context, tag + ".false", currentFunc);
        llvm::BasicBlock* failBB = llvm::BasicBlock::Create(context, tag + ".fail", currentFunc);
        llvm::BasicBlock* cFalseBB = llvm::BasicBlock::Create(context, tag + ".cmpfalse", currentFunc);
        llvm::BasicBlock* cOneBB = llvm::BasicBlock::Create(context, tag + ".cmp1", currentFunc);
        llvm::BasicBlock* cZeroBB = llvm::BasicBlock::Create(context, tag + ".cmp0", currentFunc);
        llvm::BasicBlock* entry = builder.GetInsertBlock();
        builder.CreateBr(leadLoopBB);
        builder.SetInsertPoint(leadLoopBB);
        llvm::PHINode* lp = builder.CreatePHI(builder.getPtrTy(), 2, "lead.p");
        lp->addIncoming(buffer, entry);
        llvm::Value* lc = builder.CreateLoad(builder.getInt8Ty(), lp, "lead.c");
        llvm::Value* lIsNul = builder.CreateICmpEQ(lc, builder.getInt8('\0'), "lead.nul");
        llvm::Value* lIsSpace = builder.CreateICmpEQ(lc, builder.getInt8(' '), "lead.space");
        llvm::Value* lIsTab = builder.CreateICmpEQ(lc, builder.getInt8('\t'), "lead.tab");
        llvm::Value* lIsBlank = builder.CreateOr(lIsSpace, lIsTab, "lead.blank");
        builder.CreateCondBr(lIsNul, afterLeadBB, leadBlankBB);
        builder.SetInsertPoint(leadBlankBB);
        builder.CreateCondBr(lIsBlank, leadAdvBB, afterLeadBB);
        builder.SetInsertPoint(leadAdvBB);
        llvm::Value* lNext = builder.CreateGEP(builder.getInt8Ty(), lp, builder.getInt64(1), "lead.next");
        lp->addIncoming(lNext, leadAdvBB);
        builder.CreateBr(leadLoopBB);
        builder.SetInsertPoint(afterLeadBB);
        llvm::Value* baseLen = builder.CreateCall(strlenFunc, {lp}, "base.len");
        builder.CreateBr(trimLoopBB);
        builder.SetInsertPoint(trimLoopBB);
        llvm::PHINode* idx = builder.CreatePHI(builder.getInt64Ty(), 2, "trim.idx");
        idx->addIncoming(baseLen, afterLeadBB);
        llvm::Value* hasChar = builder.CreateICmpUGT(idx, builder.getInt64(0), "trim.has");
        builder.CreateCondBr(hasChar, trimCheckBB, cmpChainBB);
        builder.SetInsertPoint(trimCheckBB);
        llvm::Value* lastPtr = builder.CreateGEP(builder.getInt8Ty(), lp, builder.CreateSub(idx, builder.getInt64(1), "trim.lastidx"), "trim.lastptr");
        llvm::Value* tc = builder.CreateLoad(builder.getInt8Ty(), lastPtr, "trim.c");
        llvm::Value* tIsSpace = builder.CreateICmpEQ(tc, builder.getInt8(' '), "trim.space");
        llvm::Value* tIsTab = builder.CreateICmpEQ(tc, builder.getInt8('\t'), "trim.tab");
        llvm::Value* tIsBlank = builder.CreateOr(tIsSpace, tIsTab, "trim.blank");
        builder.CreateCondBr(tIsBlank, trimCutBB, cmpChainBB);
        builder.SetInsertPoint(trimCutBB);
        builder.CreateStore(builder.getInt8('\0'), lastPtr);
        llvm::Value* nextIdx = builder.CreateSub(idx, builder.getInt64(1), "trim.nextidx");
        idx->addIncoming(nextIdx, trimCutBB);
        builder.CreateBr(trimLoopBB);
        builder.SetInsertPoint(cmpChainBB);
        llvm::Value* c1 = builder.CreateCall(strcmpFunc, {lp, builder.CreateGlobalStringPtr("true", tag + ".s.true")}, "cmp.true");
        builder.CreateCondBr(builder.CreateICmpEQ(c1, builder.getInt32(0), "is.true"), trueBB, cFalseBB);
        builder.SetInsertPoint(cFalseBB);
        llvm::Value* c2 = builder.CreateCall(strcmpFunc, {lp, builder.CreateGlobalStringPtr("false", tag + ".s.false")}, "cmp.false");
        builder.CreateCondBr(builder.CreateICmpEQ(c2, builder.getInt32(0), "is.false"), falseBB, cOneBB);
        builder.SetInsertPoint(cOneBB);
        llvm::Value* c3 = builder.CreateCall(strcmpFunc, {lp, builder.CreateGlobalStringPtr("1", tag + ".s.1")}, "cmp.1");
        builder.CreateCondBr(builder.CreateICmpEQ(c3, builder.getInt32(0), "is.1"), trueBB, cZeroBB);
        builder.SetInsertPoint(cZeroBB);
        llvm::Value* c4 = builder.CreateCall(strcmpFunc, {lp, builder.CreateGlobalStringPtr("0", tag + ".s.0")}, "cmp.0");
        builder.CreateCondBr(builder.CreateICmpEQ(c4, builder.getInt32(0), "is.0"), falseBB, failBB);
        builder.SetInsertPoint(trueBB);
        builder.CreateStore(builder.getTrue(), resultSlot);
        builder.CreateBr(resultBB);
        builder.SetInsertPoint(falseBB);
        builder.CreateStore(builder.getFalse(), resultSlot);
        builder.CreateBr(resultBB);
        builder.SetInsertPoint(failBB);
        emitFail("bool (true/false/1/0)");
    }
    
    builder.SetInsertPoint(resultBB);
    return builder.CreateLoad(slotType, resultSlot, "result.load");
}

VarType LLVMCodegen::effectiveParamType(VarType declared, bool isArray) {
    if (!isArray) return declared;
    switch (declared) {
        case VarType::INT: return VarType::ARRAY_INT;
        case VarType::LONG: return VarType::ARRAY_LONG;
        case VarType::FLOAT: return VarType::ARRAY_FLOAT;
        case VarType::DOUBLE: return VarType::ARRAY_DOUBLE;
        case VarType::BOOL: return VarType::ARRAY_BOOL;
        case VarType::STRING: return VarType::ARRAY_STRING;
        default: return declared;
    }
}

llvm::Type* LLVMCodegen::getArrayElementType(VarType type) {
    switch (type) {
        case VarType::ARRAY_INT:
            return builder.getInt32Ty();
        case VarType::ARRAY_LONG:
            return builder.getInt64Ty();
        case VarType::ARRAY_FLOAT:
            return builder.getFloatTy();
        case VarType::ARRAY_DOUBLE:
            return builder.getDoubleTy();
        case VarType::ARRAY_BOOL:
            return builder.getInt1Ty();
        case VarType::ARRAY_STRING:
            return builder.getInt8Ty()->getPointerTo();
        default:
            return builder.getInt32Ty();
    }
}

VarType LLVMCodegen::getFunctionReturnType(const std::string& name) {
    auto exact = funcReturnTypes.find(name);
    if (exact != funcReturnTypes.end()) {
        return exact->second;
    }
    // Call sites often omit the block namespace ("scale" vs "test:scale").
    auto bare = [](const std::string& s) {
        size_t pos = s.rfind(':');
        return pos == std::string::npos ? s : s.substr(pos + 1);
    };
    std::string bareName = bare(name);
    for (const auto& entry : funcReturnTypes) {
        if (bare(entry.first) == bareName) {
            return entry.second;
        }
    }
    return VarType::UNKNOWN;
}

const std::vector<VarType>* LLVMCodegen::findCallArgTypes(const std::string& name) {
    auto exact = callArgTypes.find(name);
    if (exact != callArgTypes.end()) {
        return &exact->second;
    }
    auto bare = [](const std::string& s) {
        size_t pos = s.rfind(':');
        return pos == std::string::npos ? s : s.substr(pos + 1);
    };
    std::string bareName = bare(name);
    for (const auto& entry : callArgTypes) {
        if (bare(entry.first) == bareName) {
            return &entry.second;
        }
    }
    return nullptr;
}

llvm::Value* LLVMCodegen::coerceValue(llvm::Value* value, llvm::Type* targetType) {
    if (!value || !targetType) return value;
    llvm::Type* srcType = value->getType();
    if (srcType == targetType) return value;

    // Everything -> bool
    if (targetType->isIntegerTy(1)) {
        if (srcType->isFloatingPointTy()) {
            llvm::Value* zero = llvm::ConstantFP::get(srcType, 0.0);
            return builder.CreateFCmpONE(value, zero, "fptobool");
        }
        if (srcType->isIntegerTy()) {
            llvm::Value* zero = createConstInt(context, llvm::cast<llvm::IntegerType>(srcType), 0);
            return builder.CreateICmpNE(value, zero, "inttobool");
        }
        if (srcType->isPointerTy()) {
            return builder.CreateICmpNE(value, llvm::ConstantPointerNull::get(llvm::cast<llvm::PointerType>(srcType)), "ptrtobool");
        }
    }

    if (targetType->isFloatingPointTy()) {
        if (srcType->isIntegerTy()) {
            return builder.CreateSIToFP(value, targetType, "inttofp");
        }
        if (srcType->isFloatingPointTy()) {
            if (srcType->getPrimitiveSizeInBits() < targetType->getPrimitiveSizeInBits()) {
                return builder.CreateFPExt(value, targetType, "fpext");
            }
            return builder.CreateFPTrunc(value, targetType, "fptrunc");
        }
        if (srcType->isPointerTy()) {
            llvm::Value* asInt = builder.CreatePtrToInt(value, builder.getInt64Ty(), "ptrtoint");
            return builder.CreateSIToFP(asInt, targetType, "inttofp");
        }
    }

    if (targetType->isIntegerTy()) {
        if (srcType->isFloatingPointTy()) {
            return builder.CreateFPToSI(value, targetType, "fptosi");
        }
        if (srcType->isPointerTy()) {
            return builder.CreatePtrToInt(value, targetType, "ptrtoint");
        }
        if (srcType->isIntegerTy()) {
            unsigned srcBits = srcType->getIntegerBitWidth();
            unsigned dstBits = targetType->getIntegerBitWidth();
            if (srcBits < dstBits) {
                // Booleans are truth values: zero-extend so true becomes 1, not -1.
                if (srcBits == 1) {
                    return builder.CreateZExt(value, targetType, "boolzext");
                }
                return builder.CreateSExt(value, targetType, "intext");
            }
            return builder.CreateTrunc(value, targetType, "inttrunc");
        }
    }

    if (targetType->isPointerTy()) {
        if (srcType->isIntegerTy()) {
            return builder.CreateIntToPtr(value, targetType, "inttoptr");
        }
        if (srcType->isPointerTy()) {
            return builder.CreateBitCast(value, targetType, "bitcast");
        }
    }

    return value;
}

VarType LLVMCodegen::inferParamTypeFromBody(Statement* stmt, const std::string& paramName) {
    if (auto* blockStmt = dynamic_cast<BlockStatement*>(stmt)) {
        for (auto& s : blockStmt->statements) {
            VarType type = inferParamTypeFromBody(s.get(), paramName);
            if (type != VarType::UNKNOWN) {
                return type;
            }
        }
    } else if (auto* returnStmt = dynamic_cast<ReturnStatement*>(stmt)) {
        return inferParamTypeFromExpr(returnStmt->value.get(), paramName);
    } else if (auto* assignStmt = dynamic_cast<AssignmentStatement*>(stmt)) {
        return inferParamTypeFromExpr(assignStmt->value.get(), paramName);
    } else if (auto* printStmt = dynamic_cast<PrintStatement*>(stmt)) {
        return inferParamTypeFromExpr(printStmt->expr.get(), paramName);
    } else if (auto* ifStmt = dynamic_cast<IfStatement*>(stmt)) {
        VarType type = inferParamTypeFromBody(ifStmt->thenBranch.get(), paramName);
        if (type != VarType::UNKNOWN) return type;
        if (ifStmt->elseBranch) {
            type = inferParamTypeFromBody(ifStmt->elseBranch.get(), paramName);
            if (type != VarType::UNKNOWN) return type;
        }
        for (auto& elseIf : ifStmt->elseIfBranches) {
            type = inferParamTypeFromBody(elseIf.second.get(), paramName);
            if (type != VarType::UNKNOWN) return type;
        }
    } else if (auto* whileStmt = dynamic_cast<WhileStatement*>(stmt)) {
        return inferParamTypeFromBody(whileStmt->body.get(), paramName);
    } else if (auto* forInStmt = dynamic_cast<ForInStatement*>(stmt)) {
        return inferParamTypeFromBody(forInStmt->body.get(), paramName);
    }
    
    return VarType::UNKNOWN;
}

VarType LLVMCodegen::inferParamTypeFromExpr(Expression* expr, const std::string& paramName) {
    if (auto* varExpr = dynamic_cast<VariableExpression*>(expr)) {
        if (varExpr->name == paramName) {
            // Parameter is used directly - need more context to determine type
            return VarType::UNKNOWN;
        }
    } else if (auto* binOp = dynamic_cast<BinaryOp*>(expr)) {
        // Check if this is a string concatenation operation
        if (binOp->op == BinaryOpType::ADD) {
            auto* leftVar = dynamic_cast<VariableExpression*>(binOp->left.get());
            auto* rightVar = dynamic_cast<VariableExpression*>(binOp->right.get());
            
            // If both operands are parameters, check if they're used in string context
            if ((leftVar && leftVar->name == paramName) || (rightVar && rightVar->name == paramName)) {
                // Check if the other operand is a string literal
                auto* leftStr = dynamic_cast<StringLiteral*>(binOp->left.get());
                auto* rightStr = dynamic_cast<StringLiteral*>(binOp->right.get());
                
                if (leftStr || rightStr) {
                    // One operand is a string literal, so this is string concatenation
                    return VarType::STRING;
                }
                
                // Note: when both operands are plain variables (e.g. `a + b`),
                // we cannot assume string concatenation. Treating them as STRING
                // would make the parameter a pointer, causing an integer `a + b`
                // to be emitted as strcat/strlen on garbage addresses and crash.
                // Integer addition is the common case; fall through and leave the
                // parameter type UNKNOWN so the call site determines the actual type.
            }
        }
        
        // Recursively check sub-expressions
        VarType leftType = inferParamTypeFromExpr(binOp->left.get(), paramName);
        if (leftType != VarType::UNKNOWN) return leftType;
        
        VarType rightType = inferParamTypeFromExpr(binOp->right.get(), paramName);
        if (rightType != VarType::UNKNOWN) return rightType;
    } else if (auto* callExpr = dynamic_cast<CallExpression*>(expr)) {
        for (auto& arg : callExpr->args) {
            VarType type = inferParamTypeFromExpr(arg.get(), paramName);
            if (type != VarType::UNKNOWN) return type;
        }
    }
    
    return VarType::UNKNOWN;
}

VarType LLVMCodegen::inferExprTypeWithDecls(Expression* expr, const std::map<std::string, VarType>& decls) {
    if (!expr) return VarType::UNKNOWN;
    if (dynamic_cast<StringLiteral*>(expr)) return VarType::STRING;
    if (auto* numLit = dynamic_cast<NumberLiteral*>(expr)) {
        constexpr int64_t INT32_MAX_VAL = 2147483647LL;
        if (numLit->value > INT32_MAX_VAL || numLit->value < -INT32_MAX_VAL - 1) {
            return VarType::LONG;
        }
        return VarType::INT;
    }
    if (dynamic_cast<FloatLiteral*>(expr)) return VarType::FLOAT;
    if (dynamic_cast<BooleanLiteral*>(expr)) return VarType::BOOL;
    if (auto* varExpr = dynamic_cast<VariableExpression*>(expr)) {
        auto it = decls.find(varExpr->name);
        if (it != decls.end()) return it->second;
        return VarType::UNKNOWN;
    }
    if (auto* unary = dynamic_cast<UnaryOp*>(expr)) {
        return inferExprTypeWithDecls(unary->expr.get(), decls);
    }
    if (auto* arrIdx = dynamic_cast<ArrayIndexExpression*>(expr)) {
        VarType arrType = inferExprTypeWithDecls(arrIdx->array.get(), decls);
        switch (arrType) {
            case VarType::ARRAY_INT: return VarType::INT;
            case VarType::ARRAY_LONG: return VarType::LONG;
            case VarType::ARRAY_FLOAT: return VarType::FLOAT;
            case VarType::ARRAY_DOUBLE: return VarType::DOUBLE;
            case VarType::ARRAY_BOOL: return VarType::BOOL;
            case VarType::ARRAY_STRING: return VarType::STRING;
            default: return VarType::UNKNOWN;
        }
    }
    if (auto* callExpr = dynamic_cast<CallExpression*>(expr)) {
        std::string funcName = callExpr->ns.empty() ? callExpr->name : (callExpr->ns + ":" + callExpr->name);
        return getFunctionReturnType(funcName);
    }
    if (auto* binOp = dynamic_cast<BinaryOp*>(expr)) {
        VarType leftType = inferExprTypeWithDecls(binOp->left.get(), decls);
        VarType rightType = inferExprTypeWithDecls(binOp->right.get(), decls);
        if (leftType == VarType::STRING || rightType == VarType::STRING) return VarType::STRING;
        if (leftType == VarType::DOUBLE || rightType == VarType::DOUBLE) return VarType::DOUBLE;
        if (leftType == VarType::FLOAT || rightType == VarType::FLOAT) return VarType::FLOAT;
        if (leftType == VarType::LONG || rightType == VarType::LONG) return VarType::LONG;
        if (leftType == VarType::INT || rightType == VarType::INT) return VarType::INT;
        return VarType::UNKNOWN;
    }
    return VarType::UNKNOWN;
}

void LLVMCodegen::collectDeclaredTypes(Statement* stmt, std::map<std::string, VarType>& decls) {
    if (!stmt) return;
    if (auto* blockStmt = dynamic_cast<BlockStatement*>(stmt)) {
        for (auto& s : blockStmt->statements) {
            collectDeclaredTypes(s.get(), decls);
        }
    } else if (auto* assignStmt = dynamic_cast<AssignmentStatement*>(stmt)) {
        VarType type = assignStmt->declaredType;
        if (!assignStmt->hasExplicitType) {
            type = inferExprTypeWithDecls(assignStmt->value.get(), decls);
        } else if (auto* arrLit = dynamic_cast<ArrayLiteral*>(assignStmt->value.get())) {
            type = VarType::UNKNOWN;
            if (assignStmt->declaredType == VarType::INT) type = VarType::ARRAY_INT;
            else if (assignStmt->declaredType == VarType::LONG) type = VarType::ARRAY_LONG;
            else if (assignStmt->declaredType == VarType::FLOAT) type = VarType::ARRAY_FLOAT;
            else if (assignStmt->declaredType == VarType::DOUBLE) type = VarType::ARRAY_DOUBLE;
            else if (assignStmt->declaredType == VarType::BOOL) type = VarType::ARRAY_BOOL;
            else if (assignStmt->declaredType == VarType::STRING) type = VarType::ARRAY_STRING;
            else if (!arrLit->elements.empty()) {
                if (dynamic_cast<StringLiteral*>(arrLit->elements[0].get())) type = VarType::ARRAY_STRING;
                else if (dynamic_cast<FloatLiteral*>(arrLit->elements[0].get())) type = VarType::ARRAY_FLOAT;
                else if (dynamic_cast<BooleanLiteral*>(arrLit->elements[0].get())) type = VarType::ARRAY_BOOL;
                else type = VarType::ARRAY_INT;
            }
        }
        if (type != VarType::UNKNOWN) {
            if (assignStmt->hasExplicitType || decls.find(assignStmt->name) == decls.end()) {
                decls[assignStmt->name] = type;
            }
        }
    } else if (auto* ifStmt = dynamic_cast<IfStatement*>(stmt)) {
        collectDeclaredTypes(ifStmt->thenBranch.get(), decls);
        if (ifStmt->elseBranch) collectDeclaredTypes(ifStmt->elseBranch.get(), decls);
        for (auto& elseIf : ifStmt->elseIfBranches) {
            collectDeclaredTypes(elseIf.second.get(), decls);
        }
    } else if (auto* whileStmt = dynamic_cast<WhileStatement*>(stmt)) {
        collectDeclaredTypes(whileStmt->body.get(), decls);
    } else if (auto* forInStmt = dynamic_cast<ForInStatement*>(stmt)) {
        decls[forInStmt->varName] = VarType::INT;
        collectDeclaredTypes(forInStmt->body.get(), decls);
    }
}

void LLVMCodegen::collectCallArgTypesWithDecls(Expression* expr, const std::map<std::string, VarType>& decls) {
    if (auto* callExpr = dynamic_cast<CallExpression*>(expr)) {
        std::string calleeName = callExpr->ns.empty() ? callExpr->name : (callExpr->ns + ":" + callExpr->name);
        std::vector<VarType>& slots = callArgTypes[calleeName];
        if (slots.size() < callExpr->args.size()) {
            slots.resize(callExpr->args.size(), VarType::UNKNOWN);
        }
        
        // Monomorphization bookkeeping: for functions with `auto` parameters,
        // record each observed concrete argument-type combination.
        std::vector<ParamABI>* calleeMeta = nullptr;
        auto metaExact = functionParamMeta.find(calleeName);
        if (metaExact != functionParamMeta.end()) {
            calleeMeta = &metaExact->second;
        } else {
            auto bare = [](const std::string& s) {
                size_t pos = s.rfind(':');
                return pos == std::string::npos ? s : s.substr(pos + 1);
            };
            std::string bareName = bare(calleeName);
            for (auto it = functionParamMeta.begin(); it != functionParamMeta.end(); ++it) {
                if (bare(it->first) == bareName) {
                    calleeMeta = &it->second;
                    break;
                }
            }
        }
        if (calleeMeta) {
            bool hasAuto = false;
            for (auto& m : *calleeMeta) {
                if (m.isAuto) { hasAuto = true; break; }
            }
            if (hasAuto) {
                std::vector<VarType> combo(calleeMeta->size(), VarType::UNKNOWN);
                for (size_t i = 0; i < calleeMeta->size() && i < callExpr->args.size(); i++) {
                    if ((*calleeMeta)[i].isAuto) {
                        combo[i] = inferExprTypeWithDecls(callExpr->args[i].get(), decls);
                    } else {
                        combo[i] = (*calleeMeta)[i].declared;
                    }
                }
                auto& combos = autoCombinations[calleeName];
                bool seen = false;
                for (auto& existing : combos) {
                    if (existing == combo) { seen = true; break; }
                }
                if (!seen) combos.push_back(combo);
            }
        }
        
        for (size_t i = 0; i < callExpr->args.size(); i++) {
            VarType t = inferExprTypeWithDecls(callExpr->args[i].get(), decls);
            if (t != VarType::UNKNOWN && slots[i] == VarType::UNKNOWN) {
                slots[i] = t;
            }
        }
        for (auto& arg : callExpr->args) {
            collectCallArgTypesWithDecls(arg.get(), decls);
        }
    } else if (auto* binOp = dynamic_cast<BinaryOp*>(expr)) {
        collectCallArgTypesWithDecls(binOp->left.get(), decls);
        collectCallArgTypesWithDecls(binOp->right.get(), decls);
    } else if (auto* unaryOp = dynamic_cast<UnaryOp*>(expr)) {
        collectCallArgTypesWithDecls(unaryOp->expr.get(), decls);
    } else if (auto* conv = dynamic_cast<ConversionExpression*>(expr)) {
        collectCallArgTypesWithDecls(conv->value.get(), decls);
    } else if (auto* arrLit = dynamic_cast<ArrayLiteral*>(expr)) {
        for (auto& elem : arrLit->elements) {
            collectCallArgTypesWithDecls(elem.get(), decls);
        }
    } else if (auto* arrIdx = dynamic_cast<ArrayIndexExpression*>(expr)) {
        collectCallArgTypesWithDecls(arrIdx->array.get(), decls);
        collectCallArgTypesWithDecls(arrIdx->index.get(), decls);
    }
}

void LLVMCodegen::collectCallArgTypesWithDecls(Statement* stmt, const std::map<std::string, VarType>& decls) {
    if (auto* blockStmt = dynamic_cast<BlockStatement*>(stmt)) {
        for (auto& s : blockStmt->statements) {
            collectCallArgTypesWithDecls(s.get(), decls);
        }
    } else if (auto* exprStmt = dynamic_cast<ExpressionStatement*>(stmt)) {
        collectCallArgTypesWithDecls(exprStmt->expr.get(), decls);
    } else if (auto* assignStmt = dynamic_cast<AssignmentStatement*>(stmt)) {
        collectCallArgTypesWithDecls(assignStmt->value.get(), decls);
    } else if (auto* printStmt = dynamic_cast<PrintStatement*>(stmt)) {
        collectCallArgTypesWithDecls(printStmt->expr.get(), decls);
    } else if (auto* returnStmt = dynamic_cast<ReturnStatement*>(stmt)) {
        collectCallArgTypesWithDecls(returnStmt->value.get(), decls);
    } else if (auto* ifStmt = dynamic_cast<IfStatement*>(stmt)) {
        collectCallArgTypesWithDecls(ifStmt->condition.get(), decls);
        collectCallArgTypesWithDecls(ifStmt->thenBranch.get(), decls);
        if (ifStmt->elseBranch) collectCallArgTypesWithDecls(ifStmt->elseBranch.get(), decls);
        for (auto& elseIf : ifStmt->elseIfBranches) {
            collectCallArgTypesWithDecls(elseIf.first.get(), decls);
            collectCallArgTypesWithDecls(elseIf.second.get(), decls);
        }
    } else if (auto* whileStmt = dynamic_cast<WhileStatement*>(stmt)) {
        collectCallArgTypesWithDecls(whileStmt->condition.get(), decls);
        collectCallArgTypesWithDecls(whileStmt->body.get(), decls);
    } else if (auto* forInStmt = dynamic_cast<ForInStatement*>(stmt)) {
        collectCallArgTypesWithDecls(forInStmt->iterable.get(), decls);
        collectCallArgTypesWithDecls(forInStmt->body.get(), decls);
    }
}

int LLVMCodegen::evalIntExpr(Expression* expr, int defaultValue) {
    if (!expr) return defaultValue;
    if (auto* num = dynamic_cast<NumberLiteral*>(expr)) {
        return static_cast<int>(num->value);
    }
    if (auto* flt = dynamic_cast<FloatLiteral*>(expr)) {
        return static_cast<int>(flt->value);
    }
    if (auto* un = dynamic_cast<UnaryOp*>(expr)) {
        if (un->op == UnaryOpType::NEGATE) {
            return -evalIntExpr(un->expr.get(), defaultValue);
        }
    }
    return defaultValue;
}

// Helper: evaluate a ColorLiteral expression as 0xRRGGBB unsigned int

float LLVMCodegen::evalFloatExpr(Expression* expr, float defaultValue) {
    if (!expr) return defaultValue;
    if (auto* num = dynamic_cast<NumberLiteral*>(expr)) {
        return static_cast<float>(num->value);
    }
    if (auto* flt = dynamic_cast<FloatLiteral*>(expr)) {
        return static_cast<float>(flt->value);
    }
    if (auto* un = dynamic_cast<UnaryOp*>(expr)) {
        if (un->op == UnaryOpType::NEGATE) {
            return -evalFloatExpr(un->expr.get(), defaultValue);
        }
    }
    return defaultValue;
}

// Render a single Xraphics object:
// - x3d.* objects: invoke Canvas3D SDF ray marching engine via xr_draw_canvas3d
//   Each preset maps to its own scene type (box=2, sphere=3, plane=4, cylinder=5,
//   capsule=6, cone=7, torus=8, mesh=9). Color is passed through to the renderer.
// - x2d.* objects: render as 2D primitives via xr_draw_rect / xr_draw_text


} // namespace xfawa

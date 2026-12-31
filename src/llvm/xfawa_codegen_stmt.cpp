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

llvm::Value* LLVMCodegen::codegen(ExpressionStatement* stmt) {
    return codegen(stmt->expr.get());
}

llvm::Value* LLVMCodegen::codegen(AssignmentStatement* stmt) {
    int64_t arrayLen = 0;
    if (auto* arrLit = dynamic_cast<ArrayLiteral*>(stmt->value.get())) {
        if (arrLit->isRange) {
            if (auto* startInt = dynamic_cast<NumberLiteral*>(arrLit->rangeStart.get())) {
                if (auto* endInt = dynamic_cast<NumberLiteral*>(arrLit->rangeEnd.get())) {
                    arrayLen = endInt->value - startInt->value + 1;
                }
            }
        } else {
            arrayLen = arrLit->elements.size();
        }
    } else if (auto* arrSlice = dynamic_cast<ArrayRangeExpression*>(stmt->value.get())) {
        if (arrSlice->isSlice) {
            if (auto* startInt = dynamic_cast<NumberLiteral*>(arrSlice->start.get())) {
                if (auto* endInt = dynamic_cast<NumberLiteral*>(arrSlice->end.get())) {
                    arrayLen = endInt->value - startInt->value + 1;
                }
            }
        }
    }
    
    llvm::Value* value = nullptr;
    
    // Range literals ([a...b]) generate numeric elements; a string element type
    // cannot be produced from an integer range.
    if (stmt->hasExplicitType && stmt->declaredType == VarType::STRING) {
        if (auto* arrLit = dynamic_cast<ArrayLiteral*>(stmt->value.get()); arrLit && arrLit->isRange) {
            addError("Range arrays ('[a...b]') only support int, long, float, double or bool element types");
            return nullptr;
        }
    }
    
    if (auto* callExpr = dynamic_cast<CallExpression*>(stmt->value.get())) {
        if (callExpr->name == "input" && stmt->hasExplicitType) {
            // Optional prompt: input("text") prints it before reading.
            if (!callExpr->args.empty()) {
                llvm::Value* promptVal = codegen(callExpr->args[0].get());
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
            
            llvm::Value* bufferSize = builder.getInt64(256);
            llvm::Value* buffer = builder.CreateCall(mallocFunc, {bufferSize}, "input_buffer");
            
            llvm::Value* stdinValue = builder.CreateCall(stdinFunc, {builder.getInt32(0)}, "stdin_val");
            
            llvm::Function* strlenFunc = module->getFunction("strlen");
            if (!strlenFunc) {
                llvm::FunctionType* strlenType = llvm::FunctionType::get(
                    builder.getInt64Ty(),
                    {builder.getInt8Ty()->getPointerTo()},
                    false);
                strlenFunc = llvm::Function::Create(strlenType, llvm::Function::ExternalLinkage, 0, "strlen", module);
            }
            
            llvm::Function* currentFunc = builder.GetInsertBlock()->getParent();
            llvm::BasicBlock* readLoopBB = llvm::BasicBlock::Create(context, "read_loop", currentFunc);
            llvm::BasicBlock* checkBB = llvm::BasicBlock::Create(context, "check_input", currentFunc);
            llvm::BasicBlock* doneInputBB = llvm::BasicBlock::Create(context, "done_input", currentFunc);
            llvm::BasicBlock* eofBB = llvm::BasicBlock::Create(context, "eof_handler", currentFunc);
            
            builder.CreateBr(readLoopBB);
            
            builder.SetInsertPoint(readLoopBB);
            llvm::Value* fgetsResult = builder.CreateCall(fgetsFunc, {buffer, builder.getInt32(255), stdinValue}, "fgets_call");
            llvm::Value* fgetsOk = builder.CreateICmpNE(fgetsResult, llvm::ConstantPointerNull::get(llvm::PointerType::get(context, 0)), "fgets_ok");
            builder.CreateCondBr(fgetsOk, checkBB, eofBB);
            
            builder.SetInsertPoint(checkBB);
            llvm::Value* len = builder.CreateCall(strlenFunc, {buffer}, "input_len");
            llvm::Value* lenIsZero = builder.CreateICmpEQ(len, builder.getInt64(0), "len_is_zero");
            llvm::Value* firstChar = builder.CreateLoad(builder.getInt8Ty(), buffer, "first_char");
            llvm::Value* isNewline = builder.CreateICmpEQ(firstChar, builder.getInt8('\n'), "is_newline_char");
            llvm::Value* isEmpty = builder.CreateOr(lenIsZero, isNewline, "is_empty");
            builder.CreateCondBr(isEmpty, readLoopBB, doneInputBB);
            
            builder.SetInsertPoint(eofBB);
            builder.CreateStore(builder.getInt8('\0'), buffer);
            builder.CreateBr(doneInputBB);
            
            builder.SetInsertPoint(doneInputBB);
            
            llvm::Value* len2 = builder.CreateCall(strlenFunc, {buffer}, "input_len2");
            llvm::Value* len2NotZero = builder.CreateICmpNE(len2, builder.getInt64(0), "len2_not_zero");
            
            llvm::BasicBlock* trimNewlineBB2 = llvm::BasicBlock::Create(context, "trim_newline2", currentFunc);
            llvm::BasicBlock* checkCRBB = llvm::BasicBlock::Create(context, "check_cr", currentFunc);
            llvm::BasicBlock* trimCRBB = llvm::BasicBlock::Create(context, "trim_cr", currentFunc);
            llvm::BasicBlock* doneTrimBB = llvm::BasicBlock::Create(context, "done_trim", currentFunc);
            
            builder.CreateCondBr(len2NotZero, trimNewlineBB2, doneTrimBB);
            
            builder.SetInsertPoint(trimNewlineBB2);
            llvm::Value* lastIdx2 = builder.CreateSub(len2, builder.getInt64(1), "last_idx2");
            llvm::Value* lastCharPtr2 = builder.CreateGEP(builder.getInt8Ty(), buffer, lastIdx2, "last_char_ptr2");
            llvm::Value* lastChar2 = builder.CreateLoad(builder.getInt8Ty(), lastCharPtr2, "last_char2");
            llvm::Value* isNewline2 = builder.CreateICmpEQ(lastChar2, builder.getInt8('\n'), "is_newline2");
            builder.CreateCondBr(isNewline2, checkCRBB, doneTrimBB);
            
            builder.SetInsertPoint(checkCRBB);
            builder.CreateStore(builder.getInt8('\0'), lastCharPtr2);
            llvm::Value* len3 = builder.CreateCall(strlenFunc, {buffer}, "input_len3");
            llvm::Value* len3NotZero = builder.CreateICmpNE(len3, builder.getInt64(0), "len3_not_zero");
            builder.CreateCondBr(len3NotZero, trimCRBB, doneTrimBB);
            
            builder.SetInsertPoint(trimCRBB);
            llvm::Value* lastIdx3 = builder.CreateSub(len3, builder.getInt64(1), "last_idx3");
            llvm::Value* lastCharPtr3 = builder.CreateGEP(builder.getInt8Ty(), buffer, lastIdx3, "last_char_ptr3");
            llvm::Value* lastChar3 = builder.CreateLoad(builder.getInt8Ty(), lastCharPtr3, "last_char3");
            llvm::Value* isCR = builder.CreateICmpEQ(lastChar3, builder.getInt8('\r'), "is_cr");
            llvm::BasicBlock* doTrimCRBB = llvm::BasicBlock::Create(context, "do_trim_cr", currentFunc);
            builder.CreateCondBr(isCR, doTrimCRBB, doneTrimBB);
            
            builder.SetInsertPoint(doTrimCRBB);
            builder.CreateStore(builder.getInt8('\0'), lastCharPtr3);
            builder.CreateBr(doneTrimBB);
            
            builder.SetInsertPoint(doneTrimBB);
            
            
            // Parse the trimmed line as the declared type (string stays raw).
            value = emitTypedStringParse(buffer, stmt->declaredType, "input", "input");
        }
    }
    
    VarType savedArrayHint = arrayLiteralHint;
    if (stmt->hasExplicitType && dynamic_cast<ArrayLiteral*>(stmt->value.get())) {
        arrayLiteralHint = stmt->declaredType;
    }
    if (!value) {
        value = codegen(stmt->value.get());
    }
    arrayLiteralHint = savedArrayHint;
    if (!value) return nullptr;
    
    llvm::AllocaInst* alloca = nullptr;
    auto it = locals.find(stmt->name);
    
    if (stmt->isReassignment) {
        if (it == locals.end()) {
            addError("Variable '" + stmt->name + "' used before declaration");
            return nullptr;
        }
        alloca = it->second;
    } else {
        if (it == locals.end()) {
            llvm::Function* func = builder.GetInsertBlock()->getParent();
            llvm::IRBuilderBase::InsertPoint ip = builder.saveIP();
            
            llvm::BasicBlock* entryBB = &func->getEntryBlock();
            if (entryBB->empty()) {
                builder.SetInsertPoint(entryBB);
            } else {
                builder.SetInsertPoint(entryBB, entryBB->getFirstInsertionPt());
            }
            
            llvm::Type* valueType = value->getType();
            VarType actualType = stmt->declaredType;
            
            if (stmt->hasExplicitType && stmt->declaredType != VarType::UNKNOWN) {
                if (valueType->isPointerTy() || dynamic_cast<ArrayRangeExpression*>(stmt->value.get())) {
                    if (stmt->declaredType == VarType::INT) {
                        actualType = VarType::ARRAY_INT;
                    } else if (stmt->declaredType == VarType::LONG) {
                        actualType = VarType::ARRAY_LONG;
                    } else if (stmt->declaredType == VarType::FLOAT) {
                        actualType = VarType::ARRAY_FLOAT;
                    } else if (stmt->declaredType == VarType::DOUBLE) {
                        actualType = VarType::ARRAY_DOUBLE;
                    } else if (stmt->declaredType == VarType::BOOL) {
                        actualType = VarType::ARRAY_BOOL;
                    } else if (stmt->declaredType == VarType::STRING) {
                        actualType = VarType::ARRAY_STRING;
                    }
                }
                valueType = getLLVMType(actualType);
                localTypes[stmt->name] = actualType;
            } else {
                // Untyped (`auto`) declaration: infer from the initializer.
                if (auto* convExpr = dynamic_cast<ConversionExpression*>(stmt->value.get())) {
                    // auto follows the conversion's target type.
                    valueType = getLLVMType(convExpr->targetType);
                    localTypes[stmt->name] = convExpr->targetType;
                } else if (valueType->isIntegerTy(1)) {
                    valueType = builder.getInt1Ty();
                    localTypes[stmt->name] = VarType::BOOL;
                } else if (valueType->isFloatTy()) {
                    localTypes[stmt->name] = VarType::FLOAT;
                } else if (valueType->isDoubleTy()) {
                    localTypes[stmt->name] = VarType::DOUBLE;
                } else if (valueType->isIntegerTy(64)) {
                    localTypes[stmt->name] = VarType::LONG;
                } else if (valueType->isPointerTy() || dynamic_cast<ArrayRangeExpression*>(stmt->value.get())) {
                    valueType = llvm::PointerType::get(context, 0);
                    if (dynamic_cast<StringLiteral*>(stmt->value.get())) {
                        localTypes[stmt->name] = VarType::STRING;
                    } else if (auto* arrLit = dynamic_cast<ArrayLiteral*>(stmt->value.get())) {
                        if (!arrLit->elements.empty()) {
                            if (dynamic_cast<StringLiteral*>(arrLit->elements[0].get())) {
                                localTypes[stmt->name] = VarType::ARRAY_STRING;
                            } else if (dynamic_cast<FloatLiteral*>(arrLit->elements[0].get())) {
                                localTypes[stmt->name] = VarType::ARRAY_FLOAT;
                            } else if (auto* numLit = dynamic_cast<NumberLiteral*>(arrLit->elements[0].get())) {
                                constexpr int64_t INT32_MAX_VAL = 2147483647LL;
                                if (numLit->value > INT32_MAX_VAL || numLit->value < -INT32_MAX_VAL - 1) {
                                    localTypes[stmt->name] = VarType::ARRAY_LONG;
                                } else {
                                    localTypes[stmt->name] = VarType::ARRAY_INT;
                                }
                            } else {
                                localTypes[stmt->name] = VarType::ARRAY_INT;
                            }
                        } else {
                            localTypes[stmt->name] = VarType::ARRAY_INT;
                        }
                    } else if (auto* callExpr = dynamic_cast<CallExpression*>(stmt->value.get()); callExpr && callExpr->name == "input") {
                        // `auto s = input()` reads a line of text.
                        localTypes[stmt->name] = VarType::STRING;
                    } else {
                        localTypes[stmt->name] = VarType::ARRAY_INT;
                    }
                } else {
                    localTypes[stmt->name] = VarType::INT;
                }
            }
            
            alloca = builder.CreateAlloca(valueType, nullptr, stmt->name.c_str());
            builder.restoreIP(ip);
            
            locals[stmt->name] = alloca;
        } else {
            alloca = it->second;
        }
    }
    
    if (arrayLen > 0) {
        arrayLengths[stmt->name] = arrayLen;
    }
    
    llvm::Value* storeVal = value;
    llvm::Type* allocaType = alloca->getAllocatedType();
    storeVal = coerceValue(storeVal, allocaType);
    
    builder.CreateStore(storeVal, alloca);
    return value;
}

llvm::Value* LLVMCodegen::codegen(PrintStatement* stmt) {
    VarType exprType = VarType::UNKNOWN;
    if (auto* strLit = dynamic_cast<StringLiteral*>(stmt->expr.get())) {
        exprType = VarType::STRING;
    } else if (auto* numLit = dynamic_cast<NumberLiteral*>(stmt->expr.get())) {
        constexpr int64_t INT32_MAX_VAL = 2147483647LL;
        if (numLit->value > INT32_MAX_VAL || numLit->value < -INT32_MAX_VAL - 1) {
            exprType = VarType::LONG;
        } else {
            exprType = VarType::INT;
        }
    } else if (auto* floatLit = dynamic_cast<FloatLiteral*>(stmt->expr.get())) {
        exprType = VarType::FLOAT;
    } else if (auto* boolLit = dynamic_cast<BooleanLiteral*>(stmt->expr.get())) {
        exprType = VarType::BOOL;
    } else if (auto* varExpr = dynamic_cast<VariableExpression*>(stmt->expr.get())) {
        auto typeIt = localTypes.find(varExpr->name);
        if (typeIt != localTypes.end()) {
            exprType = typeIt->second;
        } else {
            auto globalTypeIt = windowInputTypes.find(varExpr->name);
            if (globalTypeIt != windowInputTypes.end()) {
                exprType = globalTypeIt->second;
            }
        }
    } else if (auto* callExpr = dynamic_cast<CallExpression*>(stmt->expr.get())) {
        std::string funcName = callExpr->ns.empty() ? callExpr->name : (callExpr->ns + ":" + callExpr->name);
        exprType = getFunctionReturnType(funcName);
        if (exprType == VarType::UNKNOWN && callExpr->name == "input") {
            exprType = VarType::STRING;
        }
    } else if (auto* arrIdx = dynamic_cast<ArrayIndexExpression*>(stmt->expr.get())) {
        if (auto* varExpr = dynamic_cast<VariableExpression*>(arrIdx->array.get())) {
            auto typeIt = localTypes.find(varExpr->name);
            if (typeIt != localTypes.end()) {
                VarType arrType = typeIt->second;
                if (arrType == VarType::ARRAY_STRING) {
                    exprType = VarType::STRING;
                } else if (arrType == VarType::ARRAY_INT) {
                    exprType = VarType::INT;
                } else if (arrType == VarType::ARRAY_LONG) {
                    exprType = VarType::LONG;
                } else if (arrType == VarType::ARRAY_FLOAT) {
                    exprType = VarType::FLOAT;
                } else if (arrType == VarType::ARRAY_DOUBLE) {
                    exprType = VarType::DOUBLE;
                } else if (arrType == VarType::ARRAY_BOOL) {
                    exprType = VarType::BOOL;
                }
            }
        }
    } else if (auto* convExpr = dynamic_cast<ConversionExpression*>(stmt->expr.get())) {
        exprType = convExpr->targetType;
    } else if (auto* binOp = dynamic_cast<BinaryOp*>(stmt->expr.get())) {
        if (binOp->op == BinaryOpType::ADD) {
            exprType = VarType::STRING;
        }
    }
    
    llvm::Value* arg = codegen(stmt->expr.get());
    if (!arg) return nullptr;

    if (hasWindowStatements) {
        llvm::Function* messageBoxWFunc = module->getFunction("MessageBoxW");
        llvm::Function* multiByteToWideCharFunc = module->getFunction("MultiByteToWideChar");
        llvm::Function* snprintfFunc = module->getFunction("snprintf");
        llvm::Function* appendBoxFunc = module->getFunction("xr_append_box");
        llvm::Value* titlePtr = builder.CreateGlobalStringPtr("xfawa print", "print_msgbox_title");
        llvm::Value* nullPtr = llvm::Constant::getNullValue(builder.getInt8Ty()->getPointerTo());
        llvm::Value* textPtr = nullptr;

        if (arg->getType()->isPointerTy() && exprType == VarType::STRING) {
            textPtr = builder.CreateBitCast(arg, builder.getInt8Ty()->getPointerTo(), "window_print_text_ptr");
        } else {
            llvm::AllocaInst* buffer = builder.CreateAlloca(builder.getInt8Ty(), builder.getInt32(256), "print_buffer");
            llvm::Value* bufferPtr = builder.CreateBitCast(buffer, builder.getInt8Ty()->getPointerTo(), "print_buffer_ptr");
            llvm::Value* formatPtr;
            llvm::Value* printArg = arg;

            if (arg->getType()->isDoubleTy()) {
                formatPtr = builder.CreateGlobalStringPtr("%f", "print_format_double");
            } else if (arg->getType()->isFloatTy()) {
                formatPtr = builder.CreateGlobalStringPtr("%f", "print_format_float");
                printArg = builder.CreateFPExt(arg, builder.getDoubleTy(), "print_float_ext");
            } else if (arg->getType()->isIntegerTy(1)) {
                formatPtr = builder.CreateGlobalStringPtr("%d", "print_format_bool");
                printArg = builder.CreateZExtOrTrunc(arg, builder.getInt32Ty(), "print_bool_ext");
            } else if (arg->getType()->isIntegerTy(64)) {
                formatPtr = builder.CreateGlobalStringPtr("%lld", "print_format_long");
            } else if (arg->getType()->isPointerTy()) {
                if (exprType == VarType::LONG || exprType == VarType::UNKNOWN) {
                    formatPtr = builder.CreateGlobalStringPtr("%lld", "print_format_long");
                    printArg = builder.CreatePtrToInt(arg, builder.getInt64Ty(), "ptrtolong");
                } else if (exprType == VarType::INT) {
                    formatPtr = builder.CreateGlobalStringPtr("%d", "print_format_int");
                    printArg = builder.CreatePtrToInt(arg, builder.getInt32Ty(), "ptrtoint");
                } else if (exprType == VarType::BOOL) {
                    formatPtr = builder.CreateGlobalStringPtr("%d", "print_format_bool");
                    printArg = builder.CreatePtrToInt(arg, builder.getInt32Ty(), "ptrtobool");
                } else if (exprType == VarType::FLOAT) {
                    formatPtr = builder.CreateGlobalStringPtr("%f", "print_format_float");
                    printArg = builder.CreatePtrToInt(arg, builder.getInt64Ty(), "ptrtofloat");
                    printArg = builder.CreateSIToFP(printArg, builder.getDoubleTy(), "inttofp");
                } else {
                    formatPtr = builder.CreateGlobalStringPtr("%s", "print_format_str");
                    printArg = arg;
                }
            } else {
                formatPtr = builder.CreateGlobalStringPtr("%d", "print_format_int");
                if (!arg->getType()->isIntegerTy(32)) {
                    printArg = builder.CreateSExtOrTrunc(arg, builder.getInt32Ty(), "print_int_cast");
                }
            }

            builder.CreateCall(snprintfFunc, {bufferPtr, builder.getInt64(256), formatPtr, printArg}, "snprintfcall");
            textPtr = bufferPtr;
        }

        if (!stmt->outputTarget.empty() && activeWindowId >= 0 && appendBoxFunc) {
            llvm::Value* boxIdPtr = builder.CreateGlobalStringPtr(
                stmt->outputTarget,
                "xr_window_box_id_" + std::to_string(activeWindowId) + "_" + std::to_string(stmt->location.line) + "_" + std::to_string(stmt->location.column));
            llvm::Value* appendResult = builder.CreateCall(appendBoxFunc, {boxIdPtr, textPtr}, "append_box_result");
            llvm::Value* appended = builder.CreateICmpNE(appendResult, builder.getInt32(0), "append_box_ok");

            llvm::BasicBlock* appendOkBB = llvm::BasicBlock::Create(context, "append_box_ok", builder.GetInsertBlock()->getParent());
            llvm::BasicBlock* appendFallbackBB = llvm::BasicBlock::Create(context, "append_box_fallback", builder.GetInsertBlock()->getParent());
            llvm::BasicBlock* appendContinueBB = llvm::BasicBlock::Create(context, "append_box_continue", builder.GetInsertBlock()->getParent());

            builder.CreateCondBr(appended, appendOkBB, appendFallbackBB);

            builder.SetInsertPoint(appendOkBB);
            builder.CreateBr(appendContinueBB);

            builder.SetInsertPoint(appendFallbackBB);
            
            // Convert UTF-8 to wide char for MessageBoxW
            if (messageBoxWFunc && multiByteToWideCharFunc) {
                llvm::AllocaInst* wbuffer = builder.CreateAlloca(builder.getInt16Ty(), builder.getInt32(256), "wprint_buffer");
                llvm::Value* wbufferPtr = builder.CreateBitCast(wbuffer, builder.getInt16Ty()->getPointerTo(), "wprint_buffer_ptr");
                llvm::Value* wtitleBuffer = builder.CreateAlloca(builder.getInt16Ty(), builder.getInt32(256), "wtitle_buffer");
                llvm::Value* wtitlePtr = builder.CreateBitCast(wtitleBuffer, builder.getInt16Ty()->getPointerTo(), "wtitle_buffer_ptr");
                
                // Convert text to wide char: MultiByteToWideChar(CP_UTF8, 0, textPtr, -1, wbuffer, 256)
                builder.CreateCall(multiByteToWideCharFunc, {builder.getInt32(65001), builder.getInt32(0), textPtr, builder.getInt32(-1), wbufferPtr, builder.getInt32(256)}, "text_to_wide");
                // Convert title to wide char
                builder.CreateCall(multiByteToWideCharFunc, {builder.getInt32(65001), builder.getInt32(0), titlePtr, builder.getInt32(-1), wtitlePtr, builder.getInt32(256)}, "title_to_wide");
                // Call MessageBoxW
                builder.CreateCall(messageBoxWFunc, {nullPtr, wbufferPtr, wtitlePtr, builder.getInt32(0)}, "msgboxwcall");
            } else {
                // Fallback to MessageBoxA if wide char functions not available
                llvm::Function* messageBoxAFunc = module->getFunction("MessageBoxA");
                if (messageBoxAFunc) {
                    builder.CreateCall(messageBoxAFunc, {nullPtr, textPtr, titlePtr, builder.getInt32(0)}, "msgboxacall");
                }
            }
            builder.CreateBr(appendContinueBB);

            builder.SetInsertPoint(appendContinueBB);
            return builder.getInt32(1);
        }

        // Convert UTF-8 to wide char for MessageBoxW
        if (messageBoxWFunc && multiByteToWideCharFunc) {
            llvm::AllocaInst* wbuffer = builder.CreateAlloca(builder.getInt16Ty(), builder.getInt32(256), "wprint_buffer");
            llvm::Value* wbufferPtr = builder.CreateBitCast(wbuffer, builder.getInt16Ty()->getPointerTo(), "wprint_buffer_ptr");
            llvm::AllocaInst* wtitleBuffer = builder.CreateAlloca(builder.getInt16Ty(), builder.getInt32(256), "wtitle_buffer");
            llvm::Value* wtitlePtr = builder.CreateBitCast(wtitleBuffer, builder.getInt16Ty()->getPointerTo(), "wtitle_buffer_ptr");
            
            // Convert text to wide char: MultiByteToWideChar(CP_UTF8, 0, textPtr, -1, wbuffer, 256)
            builder.CreateCall(multiByteToWideCharFunc, {builder.getInt32(65001), builder.getInt32(0), textPtr, builder.getInt32(-1), wbufferPtr, builder.getInt32(256)}, "text_to_wide");
            // Convert title to wide char
            builder.CreateCall(multiByteToWideCharFunc, {builder.getInt32(65001), builder.getInt32(0), titlePtr, builder.getInt32(-1), wtitlePtr, builder.getInt32(256)}, "title_to_wide");
            // Call MessageBoxW
            return builder.CreateCall(messageBoxWFunc, {nullPtr, wbufferPtr, wtitlePtr, builder.getInt32(0)}, "msgboxwcall");
        } else {
            // Fallback to MessageBoxA if wide char functions not available
            llvm::Function* messageBoxAFunc = module->getFunction("MessageBoxA");
            if (messageBoxAFunc) {
                return builder.CreateCall(messageBoxAFunc, {nullPtr, textPtr, titlePtr, builder.getInt32(0)}, "msgboxacall");
            }
        }
        return builder.getInt32(0);
    }

    llvm::Function* printfFunc = module->getFunction("printf");
    if (printfFunc) {
        llvm::Value* formatPtr;
        llvm::Value* printArg = arg;
        
        if (arg->getType()->isDoubleTy()) {
            formatPtr = builder.CreateGlobalStringPtr("%f\n", "format");
        } else if (arg->getType()->isFloatTy()) {
            formatPtr = builder.CreateGlobalStringPtr("%f\n", "format");
            printArg = builder.CreateFPExt(arg, builder.getDoubleTy(), "float.ext");
        } else if (arg->getType()->isIntegerTy(1)) {
            formatPtr = builder.CreateGlobalStringPtr("%d\n", "format");
            printArg = builder.CreateZExtOrTrunc(arg, builder.getInt32Ty(), "bool.ext");
        } else if (arg->getType()->isIntegerTy(64)) {
            formatPtr = builder.CreateGlobalStringPtr("%lld\n", "format");
        } else if (arg->getType()->isIntegerTy()) {
            formatPtr = builder.CreateGlobalStringPtr("%d\n", "format");
        } else if (arg->getType()->isPointerTy()) {
            if (exprType == VarType::LONG || exprType == VarType::UNKNOWN) {
                formatPtr = builder.CreateGlobalStringPtr("%lld\n", "format");
                printArg = builder.CreatePtrToInt(arg, builder.getInt64Ty(), "ptrtolong");
            } else if (exprType == VarType::INT) {
                formatPtr = builder.CreateGlobalStringPtr("%d\n", "format");
                printArg = builder.CreatePtrToInt(arg, builder.getInt32Ty(), "ptrtoint");
            } else if (exprType == VarType::BOOL) {
                formatPtr = builder.CreateGlobalStringPtr("%d\n", "format");
                printArg = builder.CreatePtrToInt(arg, builder.getInt32Ty(), "ptrtobool");
            } else if (exprType == VarType::FLOAT) {
                formatPtr = builder.CreateGlobalStringPtr("%f\n", "format");
                printArg = builder.CreatePtrToInt(arg, builder.getInt64Ty(), "ptrtofloat");
                printArg = builder.CreateSIToFP(printArg, builder.getDoubleTy(), "inttofp");
            } else {
                formatPtr = builder.CreateGlobalStringPtr("%s\n", "format");
            }
        } else {
            formatPtr = builder.CreateGlobalStringPtr("%d\n", "format");
        }
        
        builder.CreateCall(printfFunc->getFunctionType(), printfFunc, {formatPtr, printArg}, "printfcall");
        
        llvm::Function* fflushFunc = module->getFunction("fflush");
        if (!fflushFunc) {
            llvm::FunctionType* fflushType = llvm::FunctionType::get(
                builder.getInt32Ty(),
                {builder.getInt8Ty()->getPointerTo()},
                false);
            fflushFunc = llvm::Function::Create(fflushType, llvm::Function::ExternalLinkage, 0, "fflush", module);
        }
        llvm::Value* stdoutPtr = builder.CreateCall(module->getFunction("__acrt_iob_func"), {builder.getInt32(1)}, "stdout");
        builder.CreateCall(fflushFunc, {stdoutPtr}, "fflush_stdout");
        
        return nullptr;
    }
    
    return arg;
}

llvm::Value* LLVMCodegen::codegen(ReturnStatement* stmt) {
    llvm::Value* value = codegen(stmt->value.get());
    if (!value) return nullptr;
    
    // An annotated return type coerces the value first (e.g. `-> int` on
    // `return 1.5` truncates to 1 before it hits the i64 carrier).
    if (!returnTypeStack.empty() && returnTypeStack.back() != VarType::UNKNOWN) {
        value = coerceValue(value, getLLVMType(returnTypeStack.back()));
    }
    
    llvm::Type* retType = llvm::Type::getInt64Ty(context);
    
    if (value->getType()->isIntegerTy(1)) {
        value = builder.CreateZExt(value, retType, "retbool");
    } else if (value->getType()->isIntegerTy(32)) {
        value = builder.CreateSExt(value, retType, "retint");
    } else if (value->getType()->isIntegerTy(64)) {
        // Already int64, no conversion needed
    } else if (value->getType()->isFloatTy()) {
        value = builder.CreateFPExt(value, builder.getDoubleTy(), "float.ext");
        value = builder.CreateBitCast(value, retType, "float.bits");
    } else if (value->getType()->isDoubleTy()) {
        value = builder.CreateBitCast(value, retType, "double.bits");
    } else if (value->getType()->isPointerTy()) {
        // Convert pointer to int64 for return
        value = builder.CreatePtrToInt(value, retType, "ptr_to_int64");
    }
    
    builder.CreateRet(value);
    return value;
}

llvm::Value* LLVMCodegen::codegen(BreakStatement* stmt) {
    if (loopEndBB) {
        builder.CreateBr(loopEndBB);
    }
    return nullptr;
}

llvm::Value* LLVMCodegen::codegen(ContinueStatement* stmt) {
    if (loopContinueBB) {
        builder.CreateBr(loopContinueBB);
    } else if (loopCallbackActive) {
        // Inside a loop {} callback: skip the rest of this frame.
        builder.CreateRetVoid();
    } else {
        addWarning("continue outside a loop has no effect");
    }
    return nullptr;
}

llvm::Value* LLVMCodegen::codegen(CompoundAssignment* stmt) {
    if (!stmt->target) return nullptr;
    
    llvm::Value* result = nullptr;
    
    if (auto* varExpr = dynamic_cast<VariableExpression*>(stmt->target.get())) {
        auto it = locals.find(varExpr->name);
        if (it == locals.end()) {
            addError("Variable '" + varExpr->name + "' used before declaration");
            return nullptr;
        }
        llvm::Type* allocaTy = it->second->getAllocatedType();
        if (!allocaTy->isIntegerTy() && !allocaTy->isFloatingPointTy()) {
            addError("Compound assignment needs a numeric variable");
            return nullptr;
        }
        llvm::Value* cur = builder.CreateLoad(allocaTy, it->second, "cmpd.cur");
        llvm::Value* rhs = codegen(stmt->value.get());
        if (!rhs) return nullptr;
        rhs = coerceValue(rhs, allocaTy);
        
        switch (stmt->op) {
            case BinaryOpType::ADD: result = builder.CreateAdd(cur, rhs, "cmpd.add"); break;
            case BinaryOpType::SUB: result = builder.CreateSub(cur, rhs, "cmpd.sub"); break;
            case BinaryOpType::MUL: result = builder.CreateMul(cur, rhs, "cmpd.mul"); break;
            case BinaryOpType::DIV: result = allocaTy->isFloatingPointTy()
                ? builder.CreateFDiv(cur, rhs, "cmpd.div")
                : builder.CreateSDiv(cur, rhs, "cmpd.div"); break;
            default:
                addError("Unsupported compound assignment operator");
                return nullptr;
        }
        if (result->getType() != allocaTy) {
            result = coerceValue(result, allocaTy);
        }
        builder.CreateStore(result, it->second);
        return result;
    }
    
    if (auto* arrIdx = dynamic_cast<ArrayIndexExpression*>(stmt->target.get())) {
        if (auto* varExpr = dynamic_cast<VariableExpression*>(arrIdx->array.get())) {
            auto it = locals.find(varExpr->name);
            if (it == locals.end()) {
                addError("Variable '" + varExpr->name + "' used before declaration");
                return nullptr;
            }
            auto typeIt = localTypes.find(varExpr->name);
            VarType arrType = typeIt != localTypes.end() ? typeIt->second : VarType::UNKNOWN;
            
            // Element pointer via the read path.
            llvm::Value* arrObj = codegen(arrIdx->array.get());
            if (!arrObj) return nullptr;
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
            llvm::Value* elemPtr = builder.CreateGEP(elemType, arrObj, idxExt, "cmpd.elem.ptr");
            
            llvm::Value* cur = builder.CreateLoad(elemType, elemPtr, "cmpd.cur");
            llvm::Value* rhs = codegen(stmt->value.get());
            if (!rhs) return nullptr;
            rhs = coerceValue(rhs, elemType);
            
            switch (stmt->op) {
                case BinaryOpType::ADD: result = builder.CreateAdd(cur, rhs, "cmpd.add"); break;
                case BinaryOpType::SUB: result = builder.CreateSub(cur, rhs, "cmpd.sub"); break;
                case BinaryOpType::MUL: result = builder.CreateMul(cur, rhs, "cmpd.mul"); break;
                case BinaryOpType::DIV: result = elemType->isFloatingPointTy()
                    ? builder.CreateFDiv(cur, rhs, "cmpd.div")
                    : builder.CreateSDiv(cur, rhs, "cmpd.div"); break;
                default:
                    addError("Unsupported compound assignment operator");
                    return nullptr;
            }
            if (result->getType() != elemType) {
                result = coerceValue(result, elemType);
            }
            builder.CreateStore(result, elemPtr);
            return result;
        }
        addError("Compound assignment target must be a variable or an array element");
        return nullptr;
    }
    
    addError("Compound assignment target must be a variable or an array element");
    return nullptr;
}

llvm::Value* LLVMCodegen::codegen(ForStatement* stmt) {
    llvm::Function* func = builder.GetInsertBlock()->getParent();
    
    // init (declaration or assignment) runs once, in the current scope.
    if (stmt->init) {
        codegen(stmt->init.get());
        if (!errors.empty()) return nullptr;
    }
    
    llvm::BasicBlock* HeaderBB = llvm::BasicBlock::Create(context, "for.cond", func);
    llvm::BasicBlock* BodyBB = llvm::BasicBlock::Create(context, "for.body", func);
    llvm::BasicBlock* StepBB = llvm::BasicBlock::Create(context, "for.step", func);
    llvm::BasicBlock* ExitBB = llvm::BasicBlock::Create(context, "for.exit", func);
    
    builder.CreateBr(HeaderBB);
    
    builder.SetInsertPoint(HeaderBB);
    if (stmt->cond) {
        llvm::Value* CondVal = codegen(stmt->cond.get());
        if (!CondVal) return nullptr;
        CondVal = coerceValue(CondVal, builder.getInt1Ty());
        if (!CondVal->getType()->isIntegerTy(1)) {
            addError("Condition must be a numeric or boolean value");
            return nullptr;
        }
        builder.CreateCondBr(CondVal, BodyBB, ExitBB);
    } else {
        builder.CreateBr(BodyBB);
    }
    
    llvm::BasicBlock* PrevLoopEndBB = loopEndBB;
    llvm::BasicBlock* PrevLoopContinueBB = loopContinueBB;
    loopEndBB = ExitBB;
    loopContinueBB = StepBB;
    
    builder.SetInsertPoint(BodyBB);
    codegen(stmt->body.get());
    if (!builder.GetInsertBlock()->getTerminator()) {
        builder.CreateBr(StepBB);
    }
    
    builder.SetInsertPoint(StepBB);
    if (stmt->step) {
        codegen(stmt->step.get());
    }
    builder.CreateBr(HeaderBB);
    
    loopEndBB = PrevLoopEndBB;
    loopContinueBB = PrevLoopContinueBB;
    
    builder.SetInsertPoint(ExitBB);
    
    return nullptr;
}

llvm::Value* LLVMCodegen::codegen(ArrayElementAssignment* stmt) {
    auto it = locals.find(stmt->arrayName);
    if (it == locals.end()) {
        addError("Variable '" + stmt->arrayName + "' used before declaration");
        return nullptr;
    }
    auto typeIt = localTypes.find(stmt->arrayName);
    VarType arrType = typeIt != localTypes.end() ? typeIt->second : VarType::UNKNOWN;
    bool isArrayType = arrType == VarType::ARRAY_INT || arrType == VarType::ARRAY_LONG ||
                       arrType == VarType::ARRAY_FLOAT || arrType == VarType::ARRAY_DOUBLE ||
                       arrType == VarType::ARRAY_BOOL || arrType == VarType::ARRAY_STRING;
    if (!isArrayType) {
        addError("Variable '" + stmt->arrayName + "' is not an array; only array elements can be assigned with 'arr[i] = value'");
        return nullptr;
    }
    
    // Arrays live in an alloca holding the malloc'd pointer.
    llvm::Value* arrPtr = builder.CreateLoad(llvm::PointerType::get(context, 0), it->second, "arr.ptr.load");
    
    // ---- index, normalized exactly like reads (float trunc, negative wrap) ----
    llvm::Value* idxVal = codegen(stmt->index.get());
    if (!idxVal) return nullptr;
    if (idxVal->getType()->isFloatingPointTy()) {
        idxVal = builder.CreateFPToSI(idxVal, builder.getInt64Ty(), "idx.fptosi");
    }
    if (idxVal->getType()->isIntegerTy(1)) {
        idxVal = builder.CreateZExt(idxVal, builder.getInt32Ty(), "idx.boolext");
    }
    
    int64_t knownArrayLen = 0;
    auto lenIt = arrayLengths.find(stmt->arrayName);
    if (lenIt != arrayLengths.end()) {
        knownArrayLen = lenIt->second;
    }
    
    llvm::Value* finalIdx = idxVal;
    if (auto* constIdx = llvm::dyn_cast<llvm::ConstantInt>(idxVal)) {
        int64_t idx = constIdx->getSExtValue();
        if (idx < 0 && knownArrayLen > 0) {
            finalIdx = createConstInt(context, builder.getInt64Ty(), knownArrayLen + idx);
        } else if (idx < 0) {
            addWarning("Negative array index without known array length");
        }
    } else if (knownArrayLen > 0) {
        llvm::Type* idxType = idxVal->getType();
        if (!idxType->isIntegerTy()) idxType = builder.getInt64Ty();
        auto* idxIntType = llvm::cast<llvm::IntegerType>(idxType);
        llvm::Value* negCheck = builder.CreateICmpSLT(idxVal, createConstInt(context, idxIntType, 0), "neg.check");
        llvm::Value* adjustedIdx = builder.CreateAdd(
            createConstInt(context, idxIntType, knownArrayLen), idxVal, "adj.idx");
        finalIdx = builder.CreateSelect(negCheck, adjustedIdx, idxVal, "final.idx");
    }
    
    llvm::Value* idxExt = finalIdx;
    if (finalIdx->getType()->isIntegerTy(32)) {
        idxExt = builder.CreateSExt(finalIdx, builder.getInt64Ty(), "idx.ext");
    }
    
    llvm::Type* elemType = getArrayElementType(arrType);
    llvm::Value* elemPtr = builder.CreateGEP(elemType, arrPtr, idxExt, "arr.elem.ptr");
    
    llvm::Value* storeVal = codegen(stmt->value.get());
    if (!storeVal) return nullptr;
    storeVal = coerceValue(storeVal, elemType);
    builder.CreateStore(storeVal, elemPtr);
    return storeVal;
}

llvm::Value* LLVMCodegen::codegen(IfStatement* stmt) {
    llvm::Function* func = builder.GetInsertBlock()->getParent();
    
    llvm::Value* CondVal = codegen(stmt->condition.get());
    if (!CondVal) return nullptr;
    
    CondVal = coerceValue(CondVal, builder.getInt1Ty());
    if (!CondVal->getType()->isIntegerTy(1)) {
        addError("Condition must be a numeric or boolean value");
        return nullptr;
    }
    
    llvm::BasicBlock* ThenBB = llvm::BasicBlock::Create(context, "then", func);
    llvm::BasicBlock* MergeBB = llvm::BasicBlock::Create(context, "ifcont", func);
    
    llvm::BasicBlock* NextBB = nullptr;
    if (stmt->elseIfBranches.empty() && !stmt->elseBranch) {
        NextBB = MergeBB;
    } else if (!stmt->elseIfBranches.empty()) {
        NextBB = llvm::BasicBlock::Create(context, "elseif.0", func);
    } else {
        NextBB = llvm::BasicBlock::Create(context, "else", func);
    }
    
    builder.CreateCondBr(CondVal, ThenBB, NextBB);
    
    builder.SetInsertPoint(ThenBB);
    codegen(stmt->thenBranch.get());
    
    if (!builder.GetInsertBlock()->getTerminator()) {
        builder.CreateBr(MergeBB);
    }
    
    builder.SetInsertPoint(NextBB);
    
    for (size_t i = 0; i < stmt->elseIfBranches.size(); i++) {
        auto& elseIfBranch = stmt->elseIfBranches[i];
        
        llvm::Value* elseIfCondVal = codegen(elseIfBranch.first.get());
        if (!elseIfCondVal) return nullptr;
        
        elseIfCondVal = coerceValue(elseIfCondVal, builder.getInt1Ty());
        if (!elseIfCondVal->getType()->isIntegerTy(1)) {
            addError("Condition must be a numeric or boolean value");
            return nullptr;
        }
        
        llvm::BasicBlock* ElseIfThenBB = llvm::BasicBlock::Create(context, ("elseif.then." + std::to_string(i)).c_str(), func);
        
        if (i == stmt->elseIfBranches.size() - 1) {
            if (stmt->elseBranch) {
                NextBB = llvm::BasicBlock::Create(context, "else", func);
            } else {
                NextBB = MergeBB;
            }
        } else {
            NextBB = llvm::BasicBlock::Create(context, ("elseif." + std::to_string(i + 1)).c_str(), func);
        }
        
        builder.CreateCondBr(elseIfCondVal, ElseIfThenBB, NextBB);
        
        builder.SetInsertPoint(ElseIfThenBB);
        codegen(elseIfBranch.second.get());
        
        if (!builder.GetInsertBlock()->getTerminator()) {
            builder.CreateBr(MergeBB);
        }
        
        builder.SetInsertPoint(NextBB);
    }
    
    if (stmt->elseBranch) {
        codegen(stmt->elseBranch.get());
    }
    
    if (!builder.GetInsertBlock()->getTerminator()) {
        if (builder.GetInsertBlock() != MergeBB) {
            builder.CreateBr(MergeBB);
        }
    }
    
    if (MergeBB->empty() && !MergeBB->getTerminator()) {
        builder.SetInsertPoint(MergeBB);
    } else if (!MergeBB->getTerminator()) {
        builder.SetInsertPoint(MergeBB);
    }
    
    return nullptr;
}

llvm::Value* LLVMCodegen::codegen(WhileStatement* stmt) {
    llvm::Function* func = builder.GetInsertBlock()->getParent();
    
    llvm::BasicBlock* HeaderBB = llvm::BasicBlock::Create(context, "whileheader", func);
    llvm::BasicBlock* BodyBB = llvm::BasicBlock::Create(context, "whilebody");
    llvm::BasicBlock* ExitBB = llvm::BasicBlock::Create(context, "whileexit", func);
    
    builder.CreateBr(HeaderBB);
    builder.SetInsertPoint(HeaderBB);
    
    llvm::Value* CondVal = codegen(stmt->condition.get());
    if (!CondVal) return nullptr;
    
    CondVal = coerceValue(CondVal, builder.getInt1Ty());
    if (!CondVal->getType()->isIntegerTy(1)) {
        addError("Condition must be a numeric or boolean value");
        return nullptr;
    }
    
    if (auto* constBool = llvm::dyn_cast<llvm::ConstantInt>(CondVal)) {
        if (constBool->isOne()) {
            builder.CreateBr(BodyBB);
            func->insert(func->end(), BodyBB);
            builder.SetInsertPoint(BodyBB);
            
            llvm::BasicBlock* PrevLoopEndBB = loopEndBB;
            llvm::BasicBlock* PrevLoopContinueBB = loopContinueBB;
            loopEndBB = ExitBB;
            loopContinueBB = BodyBB;
            
            codegen(stmt->body.get());
            
            if (!builder.GetInsertBlock()->getTerminator()) {
                builder.CreateBr(BodyBB);
            }
            
            loopEndBB = PrevLoopEndBB;
            loopContinueBB = PrevLoopContinueBB;
            builder.SetInsertPoint(ExitBB);
            return nullptr;
        } else if (constBool->isZero()) {
            builder.CreateBr(ExitBB);
            builder.SetInsertPoint(ExitBB);
            return nullptr;
        }
    }
    
    llvm::BasicBlock* PrevLoopEndBB = loopEndBB;
    llvm::BasicBlock* PrevLoopContinueBB = loopContinueBB;
    loopEndBB = ExitBB;
    loopContinueBB = HeaderBB;
    
    builder.CreateCondBr(CondVal, BodyBB, ExitBB);
    
    func->insert(func->end(), BodyBB);
    builder.SetInsertPoint(BodyBB);
    
    codegen(stmt->body.get());
    
    if (!builder.GetInsertBlock()->getTerminator()) {
        builder.CreateBr(HeaderBB);
    }
    
    loopEndBB = PrevLoopEndBB;
    loopContinueBB = PrevLoopContinueBB;
    
    builder.SetInsertPoint(ExitBB);

    return nullptr;
}

bool LLVMCodegen::codegen(LoopStatement* stmt) {
    // Generate the loop body as a separate callback function, then register it.
    // The runtime calls this callback every frame via WM_TIMER.
    static int loopCounter = 0;
    int loopId = loopCounter++;
    std::string loopFuncName = "__loop_body_" + std::to_string(loopId);

    // Save current insertion point
    llvm::BasicBlock* currentBlock = builder.GetInsertBlock();

    // Create the loop callback function: void()
    llvm::FunctionType* loopFnType = llvm::FunctionType::get(builder.getVoidTy(), {}, false);
    llvm::Function* loopFn = llvm::Function::Create(
        loopFnType, llvm::Function::InternalLinkage, loopFuncName, module);
    llvm::BasicBlock* loopEntryBB = llvm::BasicBlock::Create(context, "entry", loopFn);
    builder.SetInsertPoint(loopEntryBB);

    // Inside a loop {} callback, `continue` means "skip the rest of this frame".
    llvm::BasicBlock* PrevLoopContinueBB = loopContinueBB;
    bool PrevCallbackActive = loopCallbackActive;
    loopContinueBB = nullptr;
    loopCallbackActive = true;

    // Codegen the loop body statements
    for (auto& s : stmt->body) {
        codegen(s.get());
    }

    loopContinueBB = PrevLoopContinueBB;
    loopCallbackActive = PrevCallbackActive;

    // Add return void if no terminator
    if (!builder.GetInsertBlock()->getTerminator()) {
        builder.CreateRetVoid();
    }

    // Restore original insertion point
    builder.SetInsertPoint(currentBlock);

    // Register the callback: xr_set_loop_callback(loopFn)
    llvm::Function* setLoopFunc = module->getFunction("xr_set_loop_callback");
    if (setLoopFunc) {
        // Cast function pointer to i8* (void*)
        llvm::Type* ptrTy = builder.getInt8Ty()->getPointerTo();
        llvm::Value* fnPtr = builder.CreateBitCast(loopFn, ptrTy, "loop_fn_ptr");
        builder.CreateCall(setLoopFunc, {fnPtr});
    }

    return true;
}

llvm::Value* LLVMCodegen::codegen(ForInStatement* stmt) {
    llvm::Function* func = builder.GetInsertBlock()->getParent();
    
    int64_t arrayLen = 0;
    bool isRange = false;
    int64_t rangeStart = 0;
    
    if (auto* arrLit = dynamic_cast<ArrayLiteral*>(stmt->iterable.get())) {
        if (arrLit->isRange) {
            isRange = true;
            if (auto* startInt = dynamic_cast<NumberLiteral*>(arrLit->rangeStart.get())) {
                rangeStart = startInt->value;
                if (auto* endInt = dynamic_cast<NumberLiteral*>(arrLit->rangeEnd.get())) {
                    arrayLen = endInt->value - startInt->value + 1;
                }
            }
        } else {
            arrayLen = arrLit->elements.size();
        }
    } else if (auto* varExpr = dynamic_cast<VariableExpression*>(stmt->iterable.get())) {
        auto lenIt = arrayLengths.find(varExpr->name);
        if (lenIt != arrayLengths.end()) {
            arrayLen = lenIt->second;
        }
    }
    
    llvm::Value* iterable = codegen(stmt->iterable.get());
    if (!iterable) return nullptr;
    
    // Element type of the iterable, used for the GEP/load and loop variable.
    VarType iterElemVarType = VarType::INT;
    if (auto* varExpr = dynamic_cast<VariableExpression*>(stmt->iterable.get())) {
        auto typeIt = localTypes.find(varExpr->name);
        if (typeIt != localTypes.end()) {
            VarType varType = typeIt->second;
            switch (varType) {
                case VarType::ARRAY_LONG: iterElemVarType = VarType::LONG; break;
                case VarType::ARRAY_FLOAT: iterElemVarType = VarType::FLOAT; break;
                case VarType::ARRAY_DOUBLE: iterElemVarType = VarType::DOUBLE; break;
                case VarType::ARRAY_BOOL: iterElemVarType = VarType::BOOL; break;
                case VarType::ARRAY_STRING: iterElemVarType = VarType::STRING; break;
                default: iterElemVarType = VarType::INT; break;
            }
            if (varType == VarType::ARRAY_INT || varType == VarType::ARRAY_LONG || 
                varType == VarType::ARRAY_FLOAT || varType == VarType::ARRAY_DOUBLE ||
                varType == VarType::ARRAY_BOOL || 
                varType == VarType::ARRAY_STRING) {
                if (!iterable->getType()->isPointerTy()) {
                    auto it = locals.find(varExpr->name);
                    if (it != locals.end()) {
                        llvm::AllocaInst* alloca = it->second;
                        iterable = builder.CreateLoad(llvm::PointerType::get(context, 0), alloca, "arr.ptr.load");
                    }
                }
            }
        }
    }
    llvm::Type* iterElemLLVM = getLLVMType(iterElemVarType);
    
    llvm::AllocaInst* idxAlloca = nullptr;
    llvm::AllocaInst* varAlloca = nullptr;
    llvm::AllocaInst* lenAlloca = nullptr;
    
    {
        llvm::IRBuilderBase::InsertPoint ip = builder.saveIP();
        llvm::BasicBlock* entryBB = &func->getEntryBlock();
        if (entryBB->empty()) {
            builder.SetInsertPoint(entryBB);
        } else {
            builder.SetInsertPoint(entryBB, entryBB->getFirstInsertionPt());
        }
        
        idxAlloca = builder.CreateAlloca(builder.getInt64Ty(), nullptr, "for.idx");
        varAlloca = builder.CreateAlloca(iterElemLLVM, nullptr, stmt->varName.c_str());
        lenAlloca = builder.CreateAlloca(builder.getInt64Ty(), nullptr, "for.len");
        
        builder.restoreIP(ip);
    }
    
    builder.CreateStore(createConstInt(context, builder.getInt64Ty(), 0), idxAlloca);
    // Runtime length for array parameters (hidden len argument); compile-time
    // constant otherwise.
    if (auto* iterVar = dynamic_cast<VariableExpression*>(stmt->iterable.get())) {
        auto lenSlotIt = arrayLenAllocas.find(iterVar->name);
        if (lenSlotIt != arrayLenAllocas.end() && arrayLengths.find(iterVar->name) == arrayLengths.end()) {
            llvm::Value* runtimeLen = builder.CreateLoad(builder.getInt64Ty(), lenSlotIt->second, "for.runtime.len");
            builder.CreateStore(runtimeLen, lenAlloca);
        } else {
            builder.CreateStore(createConstInt(context, builder.getInt64Ty(), arrayLen), lenAlloca);
        }
    } else {
        builder.CreateStore(createConstInt(context, builder.getInt64Ty(), arrayLen), lenAlloca);
    }
    
    llvm::BasicBlock* CondBB = llvm::BasicBlock::Create(context, "for.cond", func);
    llvm::BasicBlock* BodyBB = llvm::BasicBlock::Create(context, "for.body", func);
    llvm::BasicBlock* ContinueBB = llvm::BasicBlock::Create(context, "for.continue", func);
    llvm::BasicBlock* ExitBB = llvm::BasicBlock::Create(context, "for.exit", func);
    
    builder.CreateBr(CondBB);
    
    builder.SetInsertPoint(CondBB);
    llvm::Value* curIdx = builder.CreateLoad(builder.getInt64Ty(), idxAlloca, "cur.idx");
    llvm::Value* arrLen = builder.CreateLoad(builder.getInt64Ty(), lenAlloca, "arr.len");
    llvm::Value* cond = builder.CreateICmpSLT(curIdx, arrLen, "for.cmp");
    
    llvm::BasicBlock* PrevLoopEndBB = loopEndBB;
    llvm::BasicBlock* PrevLoopContinueBB = loopContinueBB;
    loopEndBB = ExitBB;
    loopContinueBB = ContinueBB;
    
    builder.CreateCondBr(cond, BodyBB, ExitBB);
    
    builder.SetInsertPoint(BodyBB);
    
    llvm::Value* curIdxInBody = builder.CreateLoad(builder.getInt64Ty(), idxAlloca, "cur.idx.body");
    llvm::Value* elemPtr = builder.CreateGEP(iterElemLLVM, iterable, curIdxInBody, "elem.ptr");
    llvm::Value* elemVal = builder.CreateLoad(iterElemLLVM, elemPtr, "elem.val");
    builder.CreateStore(elemVal, varAlloca);
    
    locals[stmt->varName] = varAlloca;
    localTypes[stmt->varName] = iterElemVarType;
    
    codegen(stmt->body.get());
    
    // Fall through to the increment block (continue jumps here too).
    if (!builder.GetInsertBlock()->getTerminator()) {
        builder.CreateBr(ContinueBB);
    }
    
    builder.SetInsertPoint(ContinueBB);
    llvm::Value* curIdxForInc = builder.CreateLoad(builder.getInt64Ty(), idxAlloca, "cur.idx.inc");
    llvm::Value* nextIdx = builder.CreateAdd(curIdxForInc, createConstInt(context, builder.getInt64Ty(), 1), "next.idx");
    builder.CreateStore(nextIdx, idxAlloca);
    builder.CreateBr(CondBB);
    
    loopEndBB = PrevLoopEndBB;
    loopContinueBB = PrevLoopContinueBB;
    
    builder.SetInsertPoint(ExitBB);
    
    locals.erase(stmt->varName);
    localTypes.erase(stmt->varName);
    
    return nullptr;
}

llvm::Value* LLVMCodegen::codegen(Expression* expr) {
    if (auto* e = dynamic_cast<NumberLiteral*>(expr)) return codegen(e);
    if (auto* e = dynamic_cast<FloatLiteral*>(expr)) return codegen(e);
    if (auto* e = dynamic_cast<BooleanLiteral*>(expr)) return codegen(e);
    if (auto* e = dynamic_cast<StringLiteral*>(expr)) return codegen(e);
    if (auto* e = dynamic_cast<VariableExpression*>(expr)) return codegen(e);
    if (auto* e = dynamic_cast<UnaryOp*>(expr)) return codegen(e);
    if (auto* e = dynamic_cast<BinaryOp*>(expr)) return codegen(e);
    if (auto* e = dynamic_cast<CallExpression*>(expr)) return codegen(e);
    if (auto* e = dynamic_cast<ConversionExpression*>(expr)) return codegen(e);
    if (auto* e = dynamic_cast<UpdateExpression*>(expr)) return codegen(e);
    if (auto* e = dynamic_cast<ArrayRangeExpression*>(expr)) return codegen(e);
    if (auto* e = dynamic_cast<ArrayLiteral*>(expr)) return codegen(e);
    if (auto* e = dynamic_cast<ArrayIndexExpression*>(expr)) return codegen(e);
    return nullptr;
}


} // namespace xfawa

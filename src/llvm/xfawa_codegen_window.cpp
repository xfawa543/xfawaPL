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

llvm::GlobalVariable* LLVMCodegen::getWindowCountGlobal() {
    if (llvm::GlobalVariable* existing = module->getNamedGlobal("__xfawa_active_window_count")) {
        return existing;
    }

    return new llvm::GlobalVariable(
        *module,
        builder.getInt32Ty(),
        false,
        llvm::GlobalValue::InternalLinkage,
        builder.getInt32(0),
        "__xfawa_active_window_count");
}

llvm::GlobalVariable* LLVMCodegen::getWindowHandleGlobal(int windowId) {
    std::string globalName = "__xfawa_window_handle_" + std::to_string(windowId);
    if (llvm::GlobalVariable* existing = module->getNamedGlobal(globalName)) {
        return existing;
    }

    llvm::Type* ptrTy = builder.getInt8Ty()->getPointerTo();
    return new llvm::GlobalVariable(
        *module,
        ptrTy,
        false,
        llvm::GlobalValue::InternalLinkage,
        llvm::ConstantPointerNull::get(llvm::cast<llvm::PointerType>(ptrTy)),
        globalName);
}

llvm::Function* LLVMCodegen::createButtonHandler(ButtonStatement* buttonStmt, int windowId, int buttonId, int printWindowId) {
    llvm::FunctionType* handlerTy = llvm::FunctionType::get(builder.getVoidTy(), false);
    llvm::Function* handler = llvm::Function::Create(
        handlerTy,
        llvm::Function::LinkageTypes::InternalLinkage,
        "__xfawa_button_handler_" + std::to_string(windowId) + "_" + std::to_string(buttonId),
        module);

    llvm::BasicBlock* entryBB = llvm::BasicBlock::Create(context, "entry", handler);

    auto savedLocals = locals;
    auto savedLocalTypes = localTypes;
    auto savedArrayLengths = arrayLengths;
    auto savedLoopEndBB = loopEndBB;
    int savedActiveWindowId = activeWindowId;
    llvm::IRBuilderBase::InsertPoint savedInsertPoint = builder.saveIP();

    locals.clear();
    localTypes.clear();
    arrayLengths.clear();
    loopEndBB = nullptr;
    activeWindowId = printWindowId;
    builder.SetInsertPoint(entryBB);

    for (auto& stmt : buttonStmt->body) {
        if (!codegen(stmt.get())) {
            break;
        }
        if (builder.GetInsertBlock()->getTerminator()) {
            break;
        }
    }

    if (!builder.GetInsertBlock()->getTerminator()) {
        builder.CreateRetVoid();
    }

    builder.restoreIP(savedInsertPoint);
    locals = std::move(savedLocals);
    localTypes = std::move(savedLocalTypes);
    arrayLengths = std::move(savedArrayLengths);
    loopEndBB = savedLoopEndBB;
    activeWindowId = savedActiveWindowId;

    return handler;
}

llvm::Function* LLVMCodegen::createWindowProc(WindowStatement* windowDecl, int windowId, const std::vector<llvm::Function*>& buttonHandlers) {
    llvm::Type* ptrTy = builder.getInt8Ty()->getPointerTo();
    llvm::Type* i32Ty = builder.getInt32Ty();
    llvm::Type* i64Ty = builder.getInt64Ty();

    llvm::FunctionType* wndProcTy = llvm::FunctionType::get(i64Ty, {ptrTy, i32Ty, i64Ty, i64Ty}, false);
    llvm::Function* wndProc = llvm::Function::Create(
        wndProcTy,
        llvm::Function::LinkageTypes::ExternalLinkage,
        "__xfawa_window_proc_" + std::to_string(windowId),
        module);
    wndProc->setCallingConv(llvm::CallingConv::Win64);
    wndProc->addFnAttr(llvm::Attribute::NoInline);

    llvm::BasicBlock* entryBB = llvm::BasicBlock::Create(context, "entry", wndProc);
    llvm::BasicBlock* paintBB = llvm::BasicBlock::Create(context, "paint", wndProc);
    llvm::BasicBlock* commandBB = llvm::BasicBlock::Create(context, "command", wndProc);
    llvm::BasicBlock* destroyBB = llvm::BasicBlock::Create(context, "destroy", wndProc);
    llvm::BasicBlock* defaultBB = llvm::BasicBlock::Create(context, "default", wndProc);

    builder.SetInsertPoint(entryBB);

    auto argIt = wndProc->arg_begin();
    llvm::Value* hwnd = argIt++;
    hwnd->setName("hwnd");
    llvm::Value* msg = argIt++;
    msg->setName("msg");
    llvm::Value* wparam = argIt++;
    wparam->setName("wparam");
    llvm::Value* lparam = argIt++;
    lparam->setName("lparam");

    llvm::Value* isPaint = builder.CreateICmpEQ(msg, builder.getInt32(15), "is_paint");
    llvm::Value* isCommand = builder.CreateICmpEQ(msg, builder.getInt32(273), "is_command");
    llvm::Value* isDestroy = builder.CreateICmpEQ(msg, builder.getInt32(2), "is_destroy");
    llvm::BasicBlock* destroyOrDefaultBB = llvm::BasicBlock::Create(context, "destroy_or_default", wndProc);
    builder.CreateCondBr(isPaint, paintBB, destroyOrDefaultBB);

    builder.SetInsertPoint(destroyOrDefaultBB);
    llvm::BasicBlock* commandOrDefaultBB = llvm::BasicBlock::Create(context, "command_or_default", wndProc);
    builder.CreateCondBr(isCommand, commandBB, commandOrDefaultBB);

    builder.SetInsertPoint(commandOrDefaultBB);
    builder.CreateCondBr(isDestroy, destroyBB, defaultBB);

    builder.SetInsertPoint(paintBB);
    llvm::Function* defWindowProcFunc = module->getFunction("DefWindowProcA");
    builder.CreateRet(builder.CreateCall(defWindowProcFunc, {hwnd, msg, wparam, lparam}, "paint_defproc"));

    builder.SetInsertPoint(commandBB);
    if (buttonHandlers.empty()) {
        builder.CreateRet(builder.getInt64(0));
    } else {
        llvm::Value* commandWord = builder.CreateTrunc(wparam, i32Ty, "command_word");
        llvm::Value* commandId = builder.CreateAnd(commandWord, builder.getInt32(0xFFFF), "command_id");

        llvm::BasicBlock* nextCheckBB = nullptr;
        for (size_t i = 0; i < buttonHandlers.size(); ++i) {
            llvm::BasicBlock* handlerBB = llvm::BasicBlock::Create(context, "button_handler_" + std::to_string(i), wndProc);
            nextCheckBB = llvm::BasicBlock::Create(context, "button_next_" + std::to_string(i), wndProc);
            llvm::Value* matches = builder.CreateICmpEQ(commandId, builder.getInt32(1000 + static_cast<int>(i)), "button_match_" + std::to_string(i));
            builder.CreateCondBr(matches, handlerBB, nextCheckBB);

            builder.SetInsertPoint(handlerBB);
            builder.CreateCall(buttonHandlers[i], {});
            builder.CreateRet(builder.getInt64(0));

            builder.SetInsertPoint(nextCheckBB);
        }

        builder.CreateRet(builder.getInt64(0));
    }

    builder.SetInsertPoint(destroyBB);
    llvm::GlobalVariable* windowCount = getWindowCountGlobal();
    llvm::Value* currentCount = builder.CreateLoad(builder.getInt32Ty(), windowCount, "window_count");
    llvm::Value* nextCount = builder.CreateSub(currentCount, builder.getInt32(1), "window_count_next");
    builder.CreateStore(nextCount, windowCount);

    llvm::BasicBlock* quitBB = llvm::BasicBlock::Create(context, "quit", wndProc);
    llvm::BasicBlock* noQuitBB = llvm::BasicBlock::Create(context, "no_quit", wndProc);
    llvm::Value* shouldQuit = builder.CreateICmpSLE(nextCount, builder.getInt32(0), "should_quit");
    builder.CreateCondBr(shouldQuit, quitBB, noQuitBB);

    builder.SetInsertPoint(quitBB);
    llvm::Function* postQuitMessageFunc = module->getFunction("PostQuitMessage");
    builder.CreateCall(postQuitMessageFunc, {builder.getInt32(0)});
    builder.CreateRet(builder.getInt64(0));

    builder.SetInsertPoint(noQuitBB);
    builder.CreateRet(builder.getInt64(0));

    builder.SetInsertPoint(defaultBB);
    builder.CreateRet(builder.CreateCall(defWindowProcFunc, {hwnd, msg, wparam, lparam}, "defproc"));

    return wndProc;
}

llvm::Function* LLVMCodegen::createWindowRuntime(WindowStatement* windowDecl, int windowId, llvm::Function* wndProc) {
    llvm::Type* ptrTy = builder.getInt8Ty()->getPointerTo();
    llvm::Type* i32Ty = builder.getInt32Ty();

    llvm::FunctionType* runtimeTy = llvm::FunctionType::get(builder.getVoidTy(), false);
    llvm::Function* mainFunc = llvm::Function::Create(
        runtimeTy,
        llvm::Function::LinkageTypes::InternalLinkage,
        "__xfawa_window_runtime_" + std::to_string(windowId),
        module);

    llvm::BasicBlock* entryBB = llvm::BasicBlock::Create(context, "entry", mainFunc);

    builder.SetInsertPoint(entryBB);

    llvm::StructType* wndClassTy = llvm::StructType::create(
        context,
        {i32Ty, ptrTy, i32Ty, i32Ty, ptrTy, ptrTy, ptrTy, ptrTy, ptrTy, ptrTy},
        "xfawa.wndclassa");

    llvm::AllocaInst* wndClass = builder.CreateAlloca(wndClassTy, nullptr, "wndclass");
    builder.CreateStore(llvm::Constant::getNullValue(wndClassTy), wndClass);

    llvm::Value* className = builder.CreateGlobalStringPtr("XfawaWindowClass" + std::to_string(windowId), "window_class_name_" + std::to_string(windowId));
    llvm::Value* title = builder.CreateGlobalStringPtr(windowDecl->title, "window_title_" + std::to_string(windowId));

    llvm::Function* getModuleHandleFunc = module->getFunction("GetModuleHandleA");
    llvm::Function* freeConsoleFunc = module->getFunction("FreeConsole");
    llvm::Function* loadCursorFunc = module->getFunction("LoadCursorA");
    llvm::Function* registerClassFunc = module->getFunction("RegisterClassA");
    llvm::Function* createWindowFunc = module->getFunction("CreateWindowExA");
    llvm::Function* createWindowWFunc = module->getFunction("CreateWindowExW");
    llvm::Function* multiByteToWideCharFunc = module->getFunction("MultiByteToWideChar");
    llvm::Function* createSolidBrushFunc = module->getFunction("CreateSolidBrush");
    llvm::Function* messageBoxFunc = module->getFunction("MessageBoxA");
    llvm::Function* showWindowFunc = module->getFunction("ShowWindow");
    llvm::Function* updateWindowFunc = module->getFunction("UpdateWindow");
    llvm::Value* nullPtr = llvm::Constant::getNullValue(ptrTy);
    if (windowId == 0) {
        builder.CreateCall(freeConsoleFunc, {});
    }
    llvm::Value* hInstance = builder.CreateCall(getModuleHandleFunc, {nullPtr}, "hinstance");
    llvm::Value* arrowCursorId = llvm::ConstantExpr::getIntToPtr(builder.getInt64(32512), llvm::cast<llvm::PointerType>(ptrTy));
    llvm::Value* cursor = builder.CreateCall(loadCursorFunc, {nullPtr, arrowCursorId}, "cursor");
    llvm::Value* backgroundBrush = builder.CreateCall(createSolidBrushFunc, {builder.getInt32(resolveWindowColor(windowDecl->color))}, "background_brush");

    builder.CreateStore(builder.getInt32(3), builder.CreateStructGEP(wndClassTy, wndClass, 0));
    builder.CreateStore(builder.CreateBitCast(wndProc, ptrTy), builder.CreateStructGEP(wndClassTy, wndClass, 1));
    builder.CreateStore(builder.getInt32(0), builder.CreateStructGEP(wndClassTy, wndClass, 2));
    builder.CreateStore(builder.getInt32(0), builder.CreateStructGEP(wndClassTy, wndClass, 3));
    builder.CreateStore(hInstance, builder.CreateStructGEP(wndClassTy, wndClass, 4));
    builder.CreateStore(nullPtr, builder.CreateStructGEP(wndClassTy, wndClass, 5));
    builder.CreateStore(cursor, builder.CreateStructGEP(wndClassTy, wndClass, 6));
    builder.CreateStore(backgroundBrush, builder.CreateStructGEP(wndClassTy, wndClass, 7));
    builder.CreateStore(nullPtr, builder.CreateStructGEP(wndClassTy, wndClass, 8));
    builder.CreateStore(className, builder.CreateStructGEP(wndClassTy, wndClass, 9));

    llvm::Value* registerResult = builder.CreateCall(registerClassFunc, {wndClass}, "register_result");

    // Convert UTF-8 title to wide char for CreateWindowExW
    llvm::Value* wtitlePtr = nullptr;
    llvm::Value* wclassNamePtr = nullptr;
    if (createWindowWFunc && multiByteToWideCharFunc) {
        // Convert title (UTF-8) to wide char
        llvm::AllocaInst* wtitleBuffer = builder.CreateAlloca(builder.getInt16Ty(), builder.getInt32(256), "wtitle_buffer");
        wtitlePtr = builder.CreateBitCast(wtitleBuffer, builder.getInt16Ty()->getPointerTo(), "wtitle_buffer_ptr");
        builder.CreateCall(multiByteToWideCharFunc, {builder.getInt32(65001), builder.getInt32(0), title, builder.getInt32(-1), wtitlePtr, builder.getInt32(256)}, "title_to_wide");
        
        // className is ASCII, convert to wide char using MultiByteToWideChar
        llvm::AllocaInst* wclassNameBuffer = builder.CreateAlloca(builder.getInt16Ty(), builder.getInt32(256), "wclassname_buffer");
        wclassNamePtr = builder.CreateBitCast(wclassNameBuffer, builder.getInt16Ty()->getPointerTo(), "wclassname_buffer_ptr");
        builder.CreateCall(multiByteToWideCharFunc, {builder.getInt32(65001), builder.getInt32(0), className, builder.getInt32(-1), wclassNamePtr, builder.getInt32(256)}, "classname_to_wide");
    }

    llvm::Value* hwnd = nullptr;
    if (createWindowWFunc && wtitlePtr && wclassNamePtr) {
        hwnd = builder.CreateCall(
            createWindowWFunc,
            {builder.getInt32(0), wclassNamePtr, wtitlePtr, builder.getInt32(0x10CF0000),
             builder.getInt32(-2147483648), builder.getInt32(-2147483648),
             builder.getInt32(windowDecl->width), builder.getInt32(windowDecl->height),
             nullPtr, nullPtr, hInstance, nullPtr},
            "hwnd");
    } else {
        hwnd = builder.CreateCall(
            createWindowFunc,
            {builder.getInt32(0), className, title, builder.getInt32(0x10CF0000),
             builder.getInt32(-2147483648), builder.getInt32(-2147483648),
             builder.getInt32(windowDecl->width), builder.getInt32(windowDecl->height),
             nullPtr, nullPtr, hInstance, nullPtr},
            "hwnd");
    }

    llvm::BasicBlock* creationOkBB = llvm::BasicBlock::Create(context, "window_create_ok", mainFunc);
    llvm::BasicBlock* creationFailBB = llvm::BasicBlock::Create(context, "window_create_fail", mainFunc);
    llvm::Value* registerOk = builder.CreateICmpNE(registerResult, builder.getInt16(0), "register_ok");
    llvm::Value* hwndOk = builder.CreateICmpNE(hwnd, nullPtr, "hwnd_ok");
    llvm::Value* windowReady = builder.CreateAnd(registerOk, hwndOk, "window_ready");
    builder.CreateCondBr(windowReady, creationOkBB, creationFailBB);

    builder.SetInsertPoint(creationFailBB);
    llvm::Value* errorTitle = builder.CreateGlobalStringPtr("xfawa window error", "window_error_title_" + std::to_string(windowId));
    llvm::Value* errorText = builder.CreateGlobalStringPtr("Failed to create xfawa window", "window_error_text_" + std::to_string(windowId));
    builder.CreateCall(messageBoxFunc, {nullPtr, errorText, errorTitle, builder.getInt32(0x10)});
    builder.CreateRetVoid();

    builder.SetInsertPoint(creationOkBB);
    builder.CreateCall(showWindowFunc, {hwnd, builder.getInt32(1)});
    builder.CreateCall(updateWindowFunc, {hwnd});

    for (size_t i = 0; i < windowDecl->buttons.size(); ++i) {
        const auto& button = windowDecl->buttons[i];
        llvm::Value* buttonClass = builder.CreateGlobalStringPtr("BUTTON", "button_class_name_" + std::to_string(windowId) + "_" + std::to_string(i));
        llvm::Value* buttonText = builder.CreateGlobalStringPtr(button->text, "button_text_" + std::to_string(windowId) + "_" + std::to_string(i));
        llvm::Value* buttonIdPtr = llvm::ConstantExpr::getIntToPtr(builder.getInt64(1000 + static_cast<int>(i)), llvm::cast<llvm::PointerType>(ptrTy));
        
        // Convert button text to wide char for CreateWindowExW
        if (createWindowWFunc && multiByteToWideCharFunc) {
            // Convert button text (UTF-8) to wide char
            llvm::AllocaInst* wbuttonTextBuffer = builder.CreateAlloca(builder.getInt16Ty(), builder.getInt32(256), "wbutton_text_buffer_" + std::to_string(i));
            llvm::Value* wbuttonTextPtr = builder.CreateBitCast(wbuttonTextBuffer, builder.getInt16Ty()->getPointerTo(), "wbutton_text_ptr_" + std::to_string(i));
            builder.CreateCall(multiByteToWideCharFunc, {builder.getInt32(65001), builder.getInt32(0), buttonText, builder.getInt32(-1), wbuttonTextPtr, builder.getInt32(256)}, "button_text_to_wide_" + std::to_string(i));
            
            // buttonClass is ASCII "BUTTON", convert to wide char
            llvm::AllocaInst* wbuttonClassBuffer = builder.CreateAlloca(builder.getInt16Ty(), builder.getInt32(256), "wbutton_class_buffer_" + std::to_string(i));
            llvm::Value* wbuttonClassPtr = builder.CreateBitCast(wbuttonClassBuffer, builder.getInt16Ty()->getPointerTo(), "wbutton_class_ptr_" + std::to_string(i));
            builder.CreateCall(multiByteToWideCharFunc, {builder.getInt32(65001), builder.getInt32(0), buttonClass, builder.getInt32(-1), wbuttonClassPtr, builder.getInt32(256)}, "button_class_to_wide_" + std::to_string(i));
            
            builder.CreateCall(
                createWindowWFunc,
                {builder.getInt32(0), wbuttonClassPtr, wbuttonTextPtr, builder.getInt32(0x50000000),
                 builder.getInt32(button->x), builder.getInt32(button->y),
                 builder.getInt32(button->width), builder.getInt32(button->height),
                 hwnd, buttonIdPtr, hInstance, nullPtr});
        } else {
            builder.CreateCall(
                createWindowFunc,
                {builder.getInt32(0), buttonClass, buttonText, builder.getInt32(0x50000000),
                 builder.getInt32(button->x), builder.getInt32(button->y),
                 builder.getInt32(button->width), builder.getInt32(button->height),
                 hwnd, buttonIdPtr, hInstance, nullPtr});
        }
    }

    for (size_t i = 0; i < windowDecl->texts.size(); ++i) {
        const auto& textItem = windowDecl->texts[i];
        llvm::Value* textClass = builder.CreateGlobalStringPtr("STATIC", "text_class_name_" + std::to_string(windowId) + "_" + std::to_string(i));
        llvm::Value* textValue = builder.CreateGlobalStringPtr(textItem->text, "text_value_" + std::to_string(windowId) + "_" + std::to_string(i));
        
        // Convert text to wide char for CreateWindowExW
        if (createWindowWFunc && multiByteToWideCharFunc) {
            // Convert text value (UTF-8) to wide char
            llvm::AllocaInst* wtextValueBuffer = builder.CreateAlloca(builder.getInt16Ty(), builder.getInt32(256), "wtext_value_buffer_" + std::to_string(i));
            llvm::Value* wtextValuePtr = builder.CreateBitCast(wtextValueBuffer, builder.getInt16Ty()->getPointerTo(), "wtext_value_ptr_" + std::to_string(i));
            builder.CreateCall(multiByteToWideCharFunc, {builder.getInt32(65001), builder.getInt32(0), textValue, builder.getInt32(-1), wtextValuePtr, builder.getInt32(256)}, "text_value_to_wide_" + std::to_string(i));
            
            // textClass is ASCII "STATIC", convert to wide char
            llvm::AllocaInst* wtextClassBuffer = builder.CreateAlloca(builder.getInt16Ty(), builder.getInt32(256), "wtext_class_buffer_" + std::to_string(i));
            llvm::Value* wtextClassPtr = builder.CreateBitCast(wtextClassBuffer, builder.getInt16Ty()->getPointerTo(), "wtext_class_ptr_" + std::to_string(i));
            builder.CreateCall(multiByteToWideCharFunc, {builder.getInt32(65001), builder.getInt32(0), textClass, builder.getInt32(-1), wtextClassPtr, builder.getInt32(256)}, "text_class_to_wide_" + std::to_string(i));
            
            builder.CreateCall(
                createWindowWFunc,
                {builder.getInt32(0), wtextClassPtr, wtextValuePtr, builder.getInt32(0x50000000),
                 builder.getInt32(textItem->x), builder.getInt32(textItem->y),
                 builder.getInt32(textItem->width), builder.getInt32(textItem->height),
                 hwnd, nullPtr, hInstance, nullPtr});
        } else {
            builder.CreateCall(
                createWindowFunc,
                {builder.getInt32(0), textClass, textValue, builder.getInt32(0x50000000),
                 builder.getInt32(textItem->x), builder.getInt32(textItem->y),
                 builder.getInt32(textItem->width), builder.getInt32(textItem->height),
                 hwnd, nullPtr, hInstance, nullPtr});
        }
    }

    llvm::GlobalVariable* windowCount = getWindowCountGlobal();
    llvm::Value* currentCount = builder.CreateLoad(i32Ty, windowCount, "window_count");
    llvm::Value* nextCount = builder.CreateAdd(currentCount, builder.getInt32(1), "window_count_next");
    builder.CreateStore(nextCount, windowCount);
    builder.CreateRetVoid();

    return mainFunc;
}

llvm::Value* LLVMCodegen::codegen(WindowStatement* windowStmt) {
    if (!windowStmt) return nullptr;

    hasWindowStatements = true;
    int windowId = generatedWindowCount++;
    llvm::Type* ptrTy = builder.getInt8Ty()->getPointerTo();
    llvm::Function* createWindowFunc = module->getFunction("xr_create_window");
    llvm::Function* showWindowFunc = module->getFunction("xr_show_window");
    llvm::Function* loadStyleFunc = module->getFunction("xr_load_style");
    llvm::Function* pollEventsFunc = module->getFunction("xr_poll_events");
    llvm::Function* shouldCloseFunc = module->getFunction("xr_should_close");
    llvm::Function* beginFrameFunc = module->getFunction("xr_begin_frame");
    llvm::Function* endFrameFunc = module->getFunction("xr_end_frame");
    llvm::Function* drawButtonFunc = module->getFunction("xr_draw_button");
    llvm::Function* drawBoxFunc = module->getFunction("xr_draw_box");
    llvm::Function* drawTextFunc = module->getFunction("xr_draw_text");
    llvm::Function* drawRectFunc = module->getFunction("xr_draw_rect");
    llvm::Function* setClearColorFunc = module->getFunction("xr_set_clear_color");
    llvm::Function* currentFunction = builder.GetInsertBlock()->getParent();
    llvm::BasicBlock* loopCondBB = llvm::BasicBlock::Create(context, "xr_loop_cond_" + std::to_string(windowId), currentFunction);
    llvm::BasicBlock* loopBodyBB = llvm::BasicBlock::Create(context, "xr_loop_body_" + std::to_string(windowId), currentFunction);
    llvm::BasicBlock* loopEndBB = llvm::BasicBlock::Create(context, "xr_loop_end_" + std::to_string(windowId), currentFunction);

    for (const auto& input : windowStmt->inputs) {
        if (!input->varName.empty()) {
            std::string globalName = "__xfawa_input_" + input->varName;
            llvm::GlobalVariable* inputGlobal = new llvm::GlobalVariable(
                *module,
                llvm::PointerType::get(context, 0),
                false,
                llvm::GlobalValue::InternalLinkage,
                llvm::ConstantPointerNull::get(llvm::PointerType::get(context, 0)),
                globalName);
            windowInputGlobals[input->varName] = inputGlobal;
            windowInputTypes[input->varName] = VarType::STRING;
        }
    }

    std::vector<llvm::Function*> buttonHandlers;
    buttonHandlers.reserve(windowStmt->buttons.size());
    for (size_t i = 0; i < windowStmt->buttons.size(); ++i) {
        buttonHandlers.push_back(createButtonHandler(windowStmt->buttons[i].get(), windowId, 1000 + static_cast<int>(i), windowId));
    }

    llvm::Value* titlePtr = builder.CreateGlobalStringPtr(windowStmt->title, "xr_window_title_" + std::to_string(windowId));
    // Apply the xfawac.xfconf `xraphics_log` setting to the Xraphics runtime
    // before the window is created (controls [Backend]/[OpenCL] messages, the
    // per-frame profiler report, and debug log files).
    llvm::Function* setXrLogFunc = module->getFunction("xr_set_xraphics_log");
    if (setXrLogFunc) {
        builder.CreateCall(setXrLogFunc, {builder.getInt32(xraphicsLogEnabled ? 1 : 0)});
    }
    builder.CreateCall(createWindowFunc, {builder.getInt32(windowStmt->width), builder.getInt32(windowStmt->height), titlePtr});
    builder.CreateCall(setClearColorFunc, {builder.getInt32(resolveWindowColor(windowStmt->color))});

    if (!windowStmt->style.empty()) {
        llvm::Value* stylePtr = builder.CreateGlobalStringPtr(windowStmt->style, "xr_window_style_" + std::to_string(windowId));
        builder.CreateCall(loadStyleFunc, {stylePtr});
    }

    builder.CreateCall(showWindowFunc, {});

    // Emit camera creation (x3d.camera) once before the message loop.
    // If emitted inside the per-frame loop body, xr_camera_create would reset
    // the camera to its startup values every frame, discarding camera.move/look
    // deltas applied by the loop {} callback (camera "snaps back" bug).
    {
        int camIndex = 0;
        for (size_t ci = 0; ci < windowStmt->classes.size(); ++ci) {
            const auto& cls = windowStmt->classes[ci];
            for (size_t oi = 0; oi < cls->objects.size(); ++oi) {
                auto* obj = cls->objects[oi].get();
                if (obj->library == "x3d" && obj->preset == "camera") {
                    codegenXraphicsObject(obj, windowId, camIndex, true);
                }
                camIndex++;
            }
        }
    }

    // Register per-frame loop callbacks (api.txt loop {} blocks) once before the message loop
    for (size_t i = 0; i < windowStmt->loops.size(); ++i) {
        codegen(windowStmt->loops[i].get());
    }

    builder.CreateBr(loopCondBB);

    builder.SetInsertPoint(loopCondBB);
    llvm::Value* shouldClose = builder.CreateCall(shouldCloseFunc, {}, "xr_should_close");
    llvm::Value* continueLoop = builder.CreateICmpEQ(shouldClose, builder.getInt32(0), "xr_continue_loop");
    builder.CreateCondBr(continueLoop, loopBodyBB, loopEndBB);

    builder.SetInsertPoint(loopBodyBB);
    builder.CreateCall(pollEventsFunc, {});
    builder.CreateCall(beginFrameFunc, {});

    for (size_t i = 0; i < windowStmt->texts.size(); ++i) {
        const auto& textItem = windowStmt->texts[i];
        llvm::Value* textPtr = builder.CreateGlobalStringPtr(
            textItem->text,
            "xr_window_text_" + std::to_string(windowId) + "_" + std::to_string(i));
        builder.CreateCall(
            drawTextFunc,
            {
                builder.getInt32(textItem->x),
                builder.getInt32(textItem->y),
                textPtr,
                builder.getInt32(0x00000000)
            });
    }

    for (size_t i = 0; i < windowStmt->boxes.size(); ++i) {
        const auto& box = windowStmt->boxes[i];
        llvm::Value* boxIdPtr = builder.CreateGlobalStringPtr(
            box->id,
            "xr_window_box_id_" + std::to_string(windowId) + "_" + std::to_string(i));
        llvm::Value* boxTextPtr = builder.CreateGlobalStringPtr(
            box->text,
            "xr_window_box_text_" + std::to_string(windowId) + "_" + std::to_string(i));
        builder.CreateCall(
            drawBoxFunc,
            {
                builder.getInt32(box->x),
                builder.getInt32(box->y),
                builder.getInt32(box->width),
                builder.getInt32(box->height),
                boxIdPtr,
                boxTextPtr
            });
    }

    for (size_t i = 0; i < windowStmt->buttons.size(); ++i) {
        const auto& button = windowStmt->buttons[i];
        llvm::Value* buttonText = builder.CreateGlobalStringPtr(
            button->text,
            "xr_window_button_" + std::to_string(windowId) + "_" + std::to_string(i));
        llvm::Value* handlerPtr = builder.CreateBitCast(buttonHandlers[i], ptrTy);
        builder.CreateCall(
            drawButtonFunc,
            {
                builder.getInt32(button->x),
                builder.getInt32(button->y),
                builder.getInt32(button->width),
                builder.getInt32(button->height),
                buttonText,
                handlerPtr
            });
    }

    llvm::Function* drawInputFunc = module->getFunction("xr_draw_input");
    for (size_t i = 0; i < windowStmt->inputs.size(); ++i) {
        const auto& input = windowStmt->inputs[i];
        llvm::Value* inputIdPtr = builder.CreateGlobalStringPtr(
            input->id,
            "xr_window_input_id_" + std::to_string(windowId) + "_" + std::to_string(i));
        llvm::Value* inputVarPtr = builder.CreateGlobalStringPtr(
            input->varName,
            "xr_window_input_var_" + std::to_string(windowId) + "_" + std::to_string(i));
        llvm::Value* inputTextPtr = builder.CreateCall(
            drawInputFunc,
            {
                builder.getInt32(input->x),
                builder.getInt32(input->y),
                builder.getInt32(input->width),
                builder.getInt32(input->height),
                inputIdPtr,
                inputVarPtr
            });
        if (!input->varName.empty()) {
            auto globalIt = windowInputGlobals.find(input->varName);
            if (globalIt != windowInputGlobals.end()) {
                builder.CreateStore(inputTextPtr, globalIt->second);
            }
            llvm::AllocaInst* inputStorage = builder.CreateAlloca(
                llvm::PointerType::get(context, 0),
                nullptr,
                "input_storage_" + input->varName);
            builder.CreateStore(inputTextPtr, inputStorage);
            locals[input->varName] = inputStorage;
            localTypes[input->varName] = VarType::STRING;
        }
    }

    // Generate class block rendering (Xraphics objects: x3d.* / x2d.*)
    // x3d objects use Canvas3D engine for real 3D; x2d objects use 2D primitives
    {
        int objIndex = 0;
        for (size_t ci = 0; ci < windowStmt->classes.size(); ++ci) {
            const auto& cls = windowStmt->classes[ci];
            for (size_t oi = 0; oi < cls->objects.size(); ++oi) {
                codegenXraphicsObject(cls->objects[oi].get(), windowId, objIndex, false);
                objIndex++;
            }
        }
    }

    builder.CreateCall(endFrameFunc, {});
    builder.CreateBr(loopCondBB);

    builder.SetInsertPoint(loopEndBB);
    
    for (const auto& input : windowStmt->inputs) {
        if (!input->varName.empty()) {
            windowInputGlobals.erase(input->varName);
            windowInputTypes.erase(input->varName);
        }
    }
    
    return builder.getInt32(0);
}

llvm::Value* LLVMCodegen::codegen(ButtonStatement* stmt) {
    addError("button blocks can only appear inside window blocks");
    return nullptr;
}

llvm::Value* LLVMCodegen::codegen(TextStatement* stmt) {
    addError("text blocks can only appear inside window blocks");
    return nullptr;
}

llvm::Value* LLVMCodegen::codegen(BoxStatement* stmt) {
    addError("box blocks can only appear inside window blocks");
    return nullptr;
}

llvm::Value* LLVMCodegen::codegen(InputStatement* stmt) {
    addError("input blocks can only appear inside window blocks");
    return nullptr;
}

// Helper: evaluate an Expression as an integer (for position/size/radius/height params)

void LLVMCodegen::codegenXraphicsObject(XraphicsObjectStatement* obj, int windowId, int index, bool emitCamera) {
    if (!obj) return;

    // Parse params with defaults
    int posX = 10 + (index % 8) * 70;
    int posY = 10 + (index / 8) * 70;
    int width = 50;
    int height = 50;
    unsigned int color = 0xAAAAAA;  // default gray
    int radius = 0;

    for (const auto& param : obj->params) {
        if (param.name == "position" && param.value) {
            if (auto* tuple = dynamic_cast<TupleExpression*>(param.value.get())) {
                if (tuple->elements.size() >= 2) {
                    posX = evalIntExpr(tuple->elements[0].get(), posX);
                    posY = evalIntExpr(tuple->elements[1].get(), posY);
                }
            }
        } else if (param.name == "size" && param.value) {
            if (auto* tuple = dynamic_cast<TupleExpression*>(param.value.get())) {
                if (tuple->elements.size() >= 2) {
                    width = evalIntExpr(tuple->elements[0].get(), width);
                    height = evalIntExpr(tuple->elements[1].get(), height);
                }
            }
        } else if (param.name == "color" && param.value) {
            color = evalColorExpr(param.value.get(), color);
        } else if (param.name == "radius" && param.value) {
            radius = evalIntExpr(param.value.get(), 0);
        }
    }

        // 3D objects (x3d.*): render using multi-object scene engine
        if (obj->library == "x3d") {
            // Special handling for camera preset: creates the active camera (api.txt)
            // Emitted once before the message loop (emitCamera=true); skipped in the
            // per-frame loop body so per-frame camera deltas are not reset.
            if (obj->preset == "camera") {
                if (!emitCamera) {
                    return;  // already created during window setup
                }
                float camX = 0.0f, camY = 1.6f, camZ = 5.0f;
                float camYaw = 0.0f, camPitch = 0.0f, camFov = 75.0f;
                for (const auto& param : obj->params) {
                    if (param.name == "position" && param.value) {
                        if (auto* tuple = dynamic_cast<TupleExpression*>(param.value.get())) {
                            if (tuple->elements.size() >= 3) {
                                camX = evalFloatExpr(tuple->elements[0].get(), camX);
                                camY = evalFloatExpr(tuple->elements[1].get(), camY);
                                camZ = evalFloatExpr(tuple->elements[2].get(), camZ);
                            }
                        }
                    } else if (param.name == "yaw" && param.value) {
                        camYaw = evalFloatExpr(param.value.get(), camYaw);
                    } else if (param.name == "pitch" && param.value) {
                        camPitch = evalFloatExpr(param.value.get(), camPitch);
                    } else if (param.name == "fov" && param.value) {
                        camFov = evalFloatExpr(param.value.get(), camFov);
                    }
                }
                llvm::Function* camCreateFunc = module->getFunction("xr_camera_create");
                if (camCreateFunc) {
                    builder.CreateCall(camCreateFunc, {
                        llvm::ConstantFP::get(builder.getFloatTy(), camX),
                        llvm::ConstantFP::get(builder.getFloatTy(), camY),
                        llvm::ConstantFP::get(builder.getFloatTy(), camZ),
                        llvm::ConstantFP::get(builder.getFloatTy(), camYaw),
                        llvm::ConstantFP::get(builder.getFloatTy(), camPitch),
                        llvm::ConstantFP::get(builder.getFloatTy(), camFov)
                    });
                }
                return;  // camera is not a renderable object
            }

            // Parse 3D world position as floats
            float worldX = 0.0f, worldY = 0.0f, worldZ = 0.0f;
            float sizeX = 1.0f, sizeY = 1.0f, sizeZ = 1.0f;
            for (const auto& param : obj->params) {
                if (param.name == "position" && param.value) {
                    if (auto* tuple = dynamic_cast<TupleExpression*>(param.value.get())) {
                        if (tuple->elements.size() >= 3) {
                            worldX = evalFloatExpr(tuple->elements[0].get(), 0.0f);
                            worldY = evalFloatExpr(tuple->elements[1].get(), 0.0f);
                            worldZ = evalFloatExpr(tuple->elements[2].get(), 0.0f);
                        } else if (tuple->elements.size() >= 2) {
                            worldX = evalFloatExpr(tuple->elements[0].get(), 0.0f);
                            worldY = evalFloatExpr(tuple->elements[1].get(), 0.0f);
                        }
                    }
                } else if (param.name == "size" && param.value) {
                    if (auto* tuple = dynamic_cast<TupleExpression*>(param.value.get())) {
                        if (tuple->elements.size() >= 3) {
                            sizeX = evalFloatExpr(tuple->elements[0].get(), 1.0f);
                            sizeY = evalFloatExpr(tuple->elements[1].get(), 1.0f);
                            sizeZ = evalFloatExpr(tuple->elements[2].get(), 1.0f);
                        } else if (tuple->elements.size() >= 2) {
                            sizeX = evalFloatExpr(tuple->elements[0].get(), 1.0f);
                            sizeY = evalFloatExpr(tuple->elements[1].get(), 1.0f);
                            sizeZ = 1.0f;
                        }
                    }
                } else if (param.name == "color" && param.value) {
                    color = evalColorExpr(param.value.get(), color);
                }
            }

            // Map preset to scene type
            int sceneType = 3;
            if (obj->preset == "box") sceneType = 2;
            else if (obj->preset == "sphere") sceneType = 3;
            else if (obj->preset == "plane") sceneType = 4;
            else if (obj->preset == "cylinder") sceneType = 5;
            else if (obj->preset == "capsule") sceneType = 6;
            else if (obj->preset == "cone") sceneType = 7;
            else if (obj->preset == "torus") sceneType = 8;
            else if (obj->preset == "mesh") sceneType = 9;

            float rotationDegrees = 0.0f;
            for (const auto& param : obj->params) {
                if (param.name == "rotation" && param.value) {
                    rotationDegrees = evalFloatExpr(param.value.get(), 0.0f);
                }
            }
            float rotationRadians = rotationDegrees * 3.14159265f / 180.0f;

            // Call xr_add_scene_object(sceneType, px, py, pz, sx, sy, sz, color, rotation)
            llvm::Function* addSceneObjFunc = module->getFunction("xr_add_scene_object");
            if (addSceneObjFunc) {
                builder.CreateCall(addSceneObjFunc, {
                    builder.getInt32(sceneType),
                    llvm::ConstantFP::get(builder.getFloatTy(), worldX),
                    llvm::ConstantFP::get(builder.getFloatTy(), worldY),
                    llvm::ConstantFP::get(builder.getFloatTy(), worldZ),
                    llvm::ConstantFP::get(builder.getFloatTy(), sizeX),
                    llvm::ConstantFP::get(builder.getFloatTy(), sizeY),
                    llvm::ConstantFP::get(builder.getFloatTy(), sizeZ),
                    builder.getInt32(color),
                    llvm::ConstantFP::get(builder.getFloatTy(), rotationRadians)
                });
            }
            return;
        }

    // x2d special cases
    if (obj->library == "x2d") {
        if (obj->preset == "line") {
            height = 2;  // thin line
        } else if (obj->preset == "circle" || obj->preset == "ellipse") {
            if (radius > 0) {
                width = radius * 2;
                height = radius * 2;
            }
        } else if (obj->preset == "text") {
            // Render text label using the object name
            llvm::Function* drawTextFunc = module->getFunction("xr_draw_text");
            if (drawTextFunc) {
                std::string textContent = obj->objectName;
                llvm::Value* textPtr = builder.CreateGlobalStringPtr(
                    textContent,
                    "xr_xraphics_text_" + std::to_string(windowId) + "_" + std::to_string(index));
                builder.CreateCall(drawTextFunc, {
                    builder.getInt32(posX),
                    builder.getInt32(posY),
                    textPtr,
                    builder.getInt32(color)
                });
                return;
            }
        }
    }

    // Default: render as a colored rectangle
    llvm::Function* drawRectFunc = module->getFunction("xr_draw_rect");
    if (drawRectFunc) {
        builder.CreateCall(drawRectFunc, {
            builder.getInt32(posX),
            builder.getInt32(posY),
            builder.getInt32(width),
            builder.getInt32(height),
            builder.getInt32(color)
        });
    }

    // Also render a text label showing the preset name for debugging
    llvm::Function* drawTextFunc = module->getFunction("xr_draw_text");
    if (drawTextFunc) {
        std::string label = obj->library + "." + obj->preset;
        llvm::Value* labelPtr = builder.CreateGlobalStringPtr(
            label,
            "xr_xraphics_label_" + std::to_string(windowId) + "_" + std::to_string(index));
        builder.CreateCall(drawTextFunc, {
            builder.getInt32(posX),
            builder.getInt32(posY + height + 2),
            labelPtr,
            builder.getInt32(0x000000)  // black label
        });
    }
}


} // namespace xfawa

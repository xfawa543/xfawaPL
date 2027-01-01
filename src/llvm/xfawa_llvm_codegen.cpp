#include "xfawa_llvm_codegen.h"
#include "xfawa_error.h"
#include <cctype>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <sstream>
#include "../os/os.h"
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
#include <llvm/IR/Intrinsics.h>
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
#if defined(_WIN32)
#include <lld/Common/Driver.h>
LLD_HAS_DRIVER(coff)
#elif defined(__linux__)
#include <lld/Common/Driver.h>
LLD_HAS_DRIVER(elf)
#endif

#include "xfawa_llvm_codegen_internal.h"
namespace xfawa {


namespace {

// Helper to check if the target is Windows
static bool isWindowsTarget(llvm::Module* module) {
    if (!module) return false;
    llvm::Triple triple(module->getTargetTriple());
    return triple.isOSWindows();
}

llvm::CodeGenOptLevel toCodeGenOptLevel(xfawa::OptimizationLevel level) {
    switch (level) {
        case xfawa::OptimizationLevel::O0:
            return llvm::CodeGenOptLevel::None;
        case xfawa::OptimizationLevel::O1:
            return llvm::CodeGenOptLevel::Less;
        case xfawa::OptimizationLevel::O2:
            return llvm::CodeGenOptLevel::Default;
        case xfawa::OptimizationLevel::O3:
            return llvm::CodeGenOptLevel::Aggressive;
    }

    return llvm::CodeGenOptLevel::Default;
}

std::unique_ptr<llvm::TargetMachine> createTargetMachine(llvm::Module& module, xfawa::OptimizationLevel optLevel, std::vector<std::string>& errors) {
    llvm::Triple triple = module.getTargetTriple();
    if (triple.str().empty()) {
        triple = llvm::Triple(llvm::sys::getDefaultTargetTriple());
        module.setTargetTriple(triple);
    }

    std::string err;
    const llvm::Target* target = llvm::TargetRegistry::lookupTarget(triple, err);
    if (!target) {
        errors.push_back("Unable to find target for triple '" + triple.str() + "': " + err);
        return nullptr;
    }

    llvm::TargetOptions options;
    std::optional<llvm::Reloc::Model> relocModel = llvm::Reloc::PIC_;
    auto targetMachine = std::unique_ptr<llvm::TargetMachine>(
        target->createTargetMachine(triple, "generic", "", options, relocModel, std::nullopt, toCodeGenOptLevel(optLevel)));

    if (!targetMachine) {
        errors.push_back("Unable to create LLVM target machine for triple '" + triple.str() + "'");
        return nullptr;
    }

    module.setDataLayout(targetMachine->createDataLayout());
    return targetMachine;
}

bool emitMachineCode(llvm::Module& module, llvm::TargetMachine& targetMachine,
                     const std::string& path, llvm::CodeGenFileType fileType,
                     std::vector<std::string>& errors) {
    std::error_code ec;
    llvm::raw_fd_ostream dest(path, ec, llvm::sys::fs::OF_None);
    if (ec) {
        errors.push_back("Unable to open output file '" + path + "': " + ec.message());
        return false;
    }

    llvm::legacy::PassManager passManager;
    if (targetMachine.addPassesToEmitFile(passManager, dest, nullptr, fileType)) {
        errors.push_back("LLVM target cannot emit requested file type for '" + path + "'");
        return false;
    }

    passManager.run(module);
    dest.flush();
    return true;
}

std::optional<std::filesystem::path> findLatestVersionDir(const std::filesystem::path& root) {
    if (!std::filesystem::exists(root) || !std::filesystem::is_directory(root)) {
        return std::nullopt;
    }

    std::optional<std::filesystem::path> best;
    for (const auto& entry : std::filesystem::directory_iterator(root)) {
        if (!entry.is_directory()) {
            continue;
        }

        if (!best || entry.path().filename().string() > best->filename().string()) {
            best = entry.path();
        }
    }

    return best;
}

} // namespace

LLVMCodegen::LLVMCodegen(llvm::LLVMContext& ctx, llvm::Module* mod) 
    : context(ctx), module(mod), builder(ctx), hasMainFunction(false), hasWindowStatements(false), usesRandomBuiltin(false), loopEndBB(nullptr), loopContinueBB(nullptr), loopCallbackActive(false), optLevel(OptimizationLevel::O2), generatedWindowCount(0), activeWindowId(-1), xraphicsLogEnabled(false) {
    initBuiltins();
}

namespace {
// Resolve a file that ships next to the compiler executable: first under
// internal/, then flat beside the executable.
std::optional<std::filesystem::path> compilerAdjacentFile(const std::string& fileName) {
    std::filesystem::path exeDir(os::exeDir());
    if (exeDir.empty()) {
        return std::nullopt;
    }
    std::filesystem::path internalCandidate = exeDir / "internal" / fileName;
    if (std::filesystem::exists(internalCandidate)) {
        return internalCandidate;
    }
    std::filesystem::path flatCandidate = exeDir / fileName;
    if (std::filesystem::exists(flatCandidate)) {
        return flatCandidate;
    }
    return std::nullopt;
}
} // namespace

// Route B (own runtime): all CRT-facing symbols (printf family, malloc,
// strtod, math, time, exit, ...) come from the bundled freestanding
// xruntime.lib, so the compiler only needs to emit the CRT-less entry
// thunk. xraw_entry calls main() and then flushes stdio (buffered output
// survives when stdout is redirected to a file and the process never
// calls exit()).
void LLVMCodegen::emitCrtThunks() {
#if defined(_WIN32)
    llvm::PointerType* ptrTy = llvm::PointerType::get(context, 0);
    llvm::Value* nullPtrVal = llvm::ConstantPointerNull::get(ptrTy);

    // CRT-less entry: main() then flush stdio (buffered output survives when
    // stdout is redirected to a file and the process never calls exit()).
    // (Windows only: on Linux the crt provides the entry and calls main.)
    if (llvm::Function* mainFn = module->getFunction("main")) {
        if (!mainFn->isDeclaration() && !module->getFunction("xraw_entry")) {
            llvm::Function* entryFn = llvm::Function::Create(
                llvm::FunctionType::get(mainFn->getReturnType(), {}, false),
                llvm::Function::LinkageTypes::ExternalLinkage, "xraw_entry", module);
            llvm::BasicBlock* entryBB = llvm::BasicBlock::Create(context, "entry", entryFn);
            builder.SetInsertPoint(entryBB);
            llvm::Value* result = builder.CreateCall(mainFn, {}, "main.call");
            if (llvm::Function* fflushFn = module->getFunction("fflush")) {
                builder.CreateCall(fflushFn, {nullPtrVal}, "flush.exit");
            }
            builder.CreateRet(result);
        }
    }
#endif
}

LLVMCodegen::LLVMCodegen(llvm::LLVMContext& ctx, llvm::Module* mod, OptimizationLevel opt)
    : context(ctx), module(mod), builder(ctx), hasMainFunction(false), hasWindowStatements(false), usesRandomBuiltin(false), loopEndBB(nullptr), loopContinueBB(nullptr), loopCallbackActive(false), optLevel(opt), generatedWindowCount(0), activeWindowId(-1), xraphicsLogEnabled(false) {
    initBuiltins();
}

void LLVMCodegen::initBuiltins() {
    auto declareFunction = [this](const std::string& name, llvm::FunctionType* type) -> llvm::Function* {
        if (llvm::Function* existing = module->getFunction(name)) {
            return existing;
        }
        return llvm::Function::Create(type, llvm::Function::LinkageTypes::ExternalLinkage, 0, name, module);
    };

    llvm::Type* ptrTy = llvm::PointerType::get(context, 0);

    llvm::FunctionType* printfType = llvm::FunctionType::get(builder.getInt32Ty(), {ptrTy}, true);
    llvm::Function* printfFunc = declareFunction("printf", printfType);
    printfFunc->setCallingConv(llvm::CallingConv::C);
    printfFunc->addFnAttr(llvm::Attribute::NoUnwind);
    declareFunction("snprintf", llvm::FunctionType::get(builder.getInt32Ty(), {ptrTy, builder.getInt64Ty(), ptrTy}, true));
    declareFunction("setvbuf", llvm::FunctionType::get(builder.getInt32Ty(), {ptrTy, ptrTy, builder.getInt32Ty(), builder.getInt64Ty()}, false));
    declareFunction("fflush", llvm::FunctionType::get(builder.getInt32Ty(), {ptrTy}, false));
    declareFunction("__acrt_iob_func", llvm::FunctionType::get(ptrTy, {builder.getInt32Ty()}, false));

    llvm::FunctionType* mallocType = llvm::FunctionType::get(ptrTy, {builder.getInt64Ty()}, false);
    declareFunction("malloc", mallocType);
    
    declareFunction("strtod", llvm::FunctionType::get(builder.getDoubleTy(), {ptrTy, ptrTy->getPointerTo()}, false));
    declareFunction("strtof", llvm::FunctionType::get(builder.getFloatTy(), {ptrTy, ptrTy->getPointerTo()}, false));
    declareFunction("strtol", llvm::FunctionType::get(builder.getInt64Ty(), {ptrTy, ptrTy->getPointerTo(), builder.getInt32Ty()}, false));
    declareFunction("strtoll", llvm::FunctionType::get(builder.getInt64Ty(), {ptrTy, ptrTy->getPointerTo(), builder.getInt32Ty()}, false));

    llvm::FunctionType* randType = llvm::FunctionType::get(builder.getInt32Ty(), false);
    declareFunction("rand", randType);

    llvm::FunctionType* srandType = llvm::FunctionType::get(builder.getVoidTy(), {builder.getInt32Ty()}, false);
    declareFunction("srand", srandType);

    llvm::FunctionType* timeType = llvm::FunctionType::get(builder.getInt64Ty(), {llvm::PointerType::get(context, 0)}, false);
    declareFunction("time", timeType);

    llvm::FunctionType* clockType = llvm::FunctionType::get(builder.getInt64Ty(), false);
    declareFunction("clock", clockType);

    // Windows-specific functions - only declare if target is Windows
    if (isWindowsTarget(module)) {
        declareFunction("GetModuleHandleA", llvm::FunctionType::get(ptrTy, {ptrTy}, false));
        declareFunction("FreeConsole", llvm::FunctionType::get(builder.getInt32Ty(), false));
        declareFunction("SetConsoleOutputCP", llvm::FunctionType::get(builder.getInt32Ty(), {builder.getInt32Ty()}, false));
        declareFunction("SetConsoleCP", llvm::FunctionType::get(builder.getInt32Ty(), {builder.getInt32Ty()}, false));
        declareFunction("LoadCursorA", llvm::FunctionType::get(ptrTy, {ptrTy, ptrTy}, false));
        declareFunction("RegisterClassA", llvm::FunctionType::get(builder.getInt16Ty(), {ptrTy}, false));
        declareFunction("CreateWindowExA", llvm::FunctionType::get(
            ptrTy,
            {builder.getInt32Ty(), ptrTy, ptrTy, builder.getInt32Ty(), builder.getInt32Ty(),
             builder.getInt32Ty(), builder.getInt32Ty(), builder.getInt32Ty(), ptrTy, ptrTy, ptrTy, ptrTy},
            false));
        declareFunction("CreateWindowExW", llvm::FunctionType::get(
            ptrTy,
            {builder.getInt32Ty(), ptrTy, ptrTy, builder.getInt32Ty(), builder.getInt32Ty(),
             builder.getInt32Ty(), builder.getInt32Ty(), builder.getInt32Ty(), ptrTy, ptrTy, ptrTy, ptrTy},
            false));
        declareFunction("MessageBoxA", llvm::FunctionType::get(builder.getInt32Ty(), {ptrTy, ptrTy, ptrTy, builder.getInt32Ty()}, false));
    declareFunction("MessageBoxW", llvm::FunctionType::get(builder.getInt32Ty(), {ptrTy, ptrTy, ptrTy, builder.getInt32Ty()}, false));
    declareFunction("MultiByteToWideChar", llvm::FunctionType::get(builder.getInt32Ty(), {builder.getInt32Ty(), builder.getInt32Ty(), ptrTy, builder.getInt32Ty(), ptrTy, builder.getInt32Ty()}, false));
    declareFunction("ShowWindow", llvm::FunctionType::get(builder.getInt32Ty(), {ptrTy, builder.getInt32Ty()}, false));
    declareFunction("UpdateWindow", llvm::FunctionType::get(builder.getInt32Ty(), {ptrTy}, false));
    declareFunction("GetMessageA", llvm::FunctionType::get(builder.getInt32Ty(), {ptrTy, ptrTy, builder.getInt32Ty(), builder.getInt32Ty()}, false));
    declareFunction("TranslateMessage", llvm::FunctionType::get(builder.getInt32Ty(), {ptrTy}, false));
    declareFunction("DispatchMessageA", llvm::FunctionType::get(builder.getInt64Ty(), {ptrTy}, false));
    declareFunction("DefWindowProcA", llvm::FunctionType::get(builder.getInt64Ty(), {ptrTy, builder.getInt32Ty(), builder.getInt64Ty(), builder.getInt64Ty()}, false));
    declareFunction("PostQuitMessage", llvm::FunctionType::get(builder.getVoidTy(), {builder.getInt32Ty()}, false));
    declareFunction("BeginPaint", llvm::FunctionType::get(ptrTy, {ptrTy, ptrTy}, false));
    declareFunction("EndPaint", llvm::FunctionType::get(builder.getInt32Ty(), {ptrTy, ptrTy}, false));
    declareFunction("CreateSolidBrush", llvm::FunctionType::get(ptrTy, {builder.getInt32Ty()}, false));
    declareFunction("FillRect", llvm::FunctionType::get(builder.getInt32Ty(), {ptrTy, ptrTy, ptrTy}, false));
    declareFunction("DeleteObject", llvm::FunctionType::get(builder.getInt32Ty(), {ptrTy}, false));
    declareFunction("xfawa_window_begin", llvm::FunctionType::get(
        ptrTy,
        {builder.getInt32Ty(), builder.getInt32Ty(), ptrTy, builder.getInt32Ty()},
        false));
    declareFunction("xfawa_window_add_button", llvm::FunctionType::get(
        builder.getInt32Ty(),
        {ptrTy, builder.getInt32Ty(), builder.getInt32Ty(), builder.getInt32Ty(), builder.getInt32Ty(), ptrTy, ptrTy},
        false));
    declareFunction("xfawa_window_add_text", llvm::FunctionType::get(
        builder.getInt32Ty(),
        {ptrTy, builder.getInt32Ty(), builder.getInt32Ty(), builder.getInt32Ty(), builder.getInt32Ty(), ptrTy},
        false));
    declareFunction("xfawa_window_add_box", llvm::FunctionType::get(
        builder.getInt32Ty(),
        {ptrTy, builder.getInt32Ty(), builder.getInt32Ty(), builder.getInt32Ty(), builder.getInt32Ty(), ptrTy, ptrTy},
        false));
    declareFunction("xfawa_window_append_box", llvm::FunctionType::get(
        builder.getInt32Ty(),
        {ptrTy, ptrTy, ptrTy},
        false));
    declareFunction("xfawa_window_show", llvm::FunctionType::get(builder.getInt32Ty(), {ptrTy}, false));
    declareFunction("xfawa_windows_run", llvm::FunctionType::get(builder.getInt32Ty(), false));
    declareFunction("xr_create_window", llvm::FunctionType::get(builder.getInt32Ty(), {builder.getInt32Ty(), builder.getInt32Ty(), ptrTy}, false));
    declareFunction("xr_show_window", llvm::FunctionType::get(builder.getInt32Ty(), false));
    declareFunction("xr_poll_events", llvm::FunctionType::get(builder.getInt32Ty(), false));
    declareFunction("xr_should_close", llvm::FunctionType::get(builder.getInt32Ty(), false));
    declareFunction("xr_begin_frame", llvm::FunctionType::get(builder.getInt32Ty(), false));
    declareFunction("xr_end_frame", llvm::FunctionType::get(builder.getInt32Ty(), false));
    declareFunction("xr_draw_rect", llvm::FunctionType::get(builder.getInt32Ty(), {builder.getInt32Ty(), builder.getInt32Ty(), builder.getInt32Ty(), builder.getInt32Ty(), builder.getInt32Ty()}, false));
    declareFunction("xr_draw_text", llvm::FunctionType::get(builder.getInt32Ty(), {builder.getInt32Ty(), builder.getInt32Ty(), ptrTy, builder.getInt32Ty()}, false));
    declareFunction("xr_draw_button", llvm::FunctionType::get(builder.getInt32Ty(), {builder.getInt32Ty(), builder.getInt32Ty(), builder.getInt32Ty(), builder.getInt32Ty(), ptrTy, ptrTy}, false));
    declareFunction("xr_draw_box", llvm::FunctionType::get(builder.getInt32Ty(), {builder.getInt32Ty(), builder.getInt32Ty(), builder.getInt32Ty(), builder.getInt32Ty(), ptrTy, ptrTy}, false));
    declareFunction("xr_draw_input", llvm::FunctionType::get(ptrTy, {builder.getInt32Ty(), builder.getInt32Ty(), builder.getInt32Ty(), builder.getInt32Ty(), ptrTy, ptrTy}, false));
    declareFunction("xr_append_box", llvm::FunctionType::get(builder.getInt32Ty(), {ptrTy, ptrTy}, false));
    declareFunction("xr_load_style", llvm::FunctionType::get(builder.getInt32Ty(), {ptrTy}, false));
    declareFunction("xr_set_clear_color", llvm::FunctionType::get(builder.getInt32Ty(), {builder.getInt32Ty()}, false));
    declareFunction("xr_set_xraphics_log", llvm::FunctionType::get(builder.getVoidTy(), {builder.getInt32Ty()}, false));
    declareFunction("xr_draw_canvas3d", llvm::FunctionType::get(builder.getInt32Ty(), {builder.getInt32Ty(), builder.getInt32Ty(), builder.getInt32Ty(), builder.getInt32Ty(), builder.getInt32Ty(), builder.getFloatTy(), builder.getInt32Ty(), builder.getFloatTy()}, false));
    declareFunction("xr_add_scene_object", llvm::FunctionType::get(builder.getInt32Ty(), {builder.getInt32Ty(), builder.getFloatTy(), builder.getFloatTy(), builder.getFloatTy(), builder.getFloatTy(), builder.getFloatTy(), builder.getFloatTy(), builder.getInt32Ty(), builder.getFloatTy()}, false));
    declareFunction("xr_clear_scene_objects", llvm::FunctionType::get(builder.getInt32Ty(), {}, false));

    // Input & Camera API (api.txt)
    declareFunction("xr_get_key", llvm::FunctionType::get(builder.getInt32Ty(), {builder.getInt32Ty()}, false));
    declareFunction("xr_get_mouse_x", llvm::FunctionType::get(builder.getInt32Ty(), {}, false));
    declareFunction("xr_get_mouse_y", llvm::FunctionType::get(builder.getInt32Ty(), {}, false));
    declareFunction("xr_get_mouse_dx", llvm::FunctionType::get(builder.getInt32Ty(), {}, false));
    declareFunction("xr_get_mouse_dy", llvm::FunctionType::get(builder.getInt32Ty(), {}, false));
    declareFunction("xr_get_mouse_button", llvm::FunctionType::get(builder.getInt32Ty(), {builder.getInt32Ty()}, false));
    declareFunction("xr_get_mouse_wheel", llvm::FunctionType::get(builder.getInt32Ty(), {}, false));
    declareFunction("xr_camera_create", llvm::FunctionType::get(builder.getVoidTy(), {builder.getFloatTy(), builder.getFloatTy(), builder.getFloatTy(), builder.getFloatTy(), builder.getFloatTy(), builder.getFloatTy()}, false));
    declareFunction("xr_camera_move", llvm::FunctionType::get(builder.getVoidTy(), {builder.getInt32Ty(), builder.getFloatTy()}, false));
    declareFunction("xr_camera_look", llvm::FunctionType::get(builder.getVoidTy(), {builder.getFloatTy(), builder.getFloatTy()}, false));
    declareFunction("xr_camera_get_yaw", llvm::FunctionType::get(builder.getFloatTy(), {}, false));
    declareFunction("xr_camera_get_pitch", llvm::FunctionType::get(builder.getFloatTy(), {}, false));
    declareFunction("xr_camera_get_fov", llvm::FunctionType::get(builder.getFloatTy(), {}, false));
    declareFunction("xr_camera_get_pos_x", llvm::FunctionType::get(builder.getFloatTy(), {}, false));
    declareFunction("xr_camera_get_pos_y", llvm::FunctionType::get(builder.getFloatTy(), {}, false));
    declareFunction("xr_camera_get_pos_z", llvm::FunctionType::get(builder.getFloatTy(), {}, false));
    declareFunction("xr_set_loop_callback", llvm::FunctionType::get(builder.getVoidTy(), {ptrTy}, false));
    } // end if (isWindowsTarget(module))
}










void LLVMCodegen::initializeTargets() {
    // Initialize X86 target
    LLVMInitializeX86TargetInfo();
    LLVMInitializeX86Target();
    LLVMInitializeX86TargetMC();
    LLVMInitializeX86AsmPrinter();
    LLVMInitializeX86AsmParser();
    
    // Initialize native target
    llvm::InitializeNativeTarget();
    llvm::InitializeNativeTargetAsmPrinter();
    llvm::InitializeNativeTargetAsmParser();
}






















llvm::Value* LLVMCodegen::codegen(BlockStatement* stmt) {
    for (auto& s : stmt->statements) {
        size_t errorsBefore = errors.size();
        codegen(s.get());
        // Many statements legitimately return nullptr (if/while/break...), so
        // detect failure by the diagnostics emitted instead of the return value.
        if (errors.size() > errorsBefore) {
            return nullptr;
        }
    }
    return nullptr;
}








void LLVMCodegen::collectCallArgTypes(Expression* expr) {
    if (auto* callExpr = dynamic_cast<CallExpression*>(expr)) {
        std::string funcName = callExpr->ns.empty() ? callExpr->name : (callExpr->ns + ":" + callExpr->name);
        std::vector<VarType> argTypes;
        for (auto& arg : callExpr->args) {
            argTypes.push_back(getExpressionType(arg.get()));
            collectCallArgTypes(arg.get());
        }
        callArgTypes[funcName] = argTypes;
    } else if (auto* binOp = dynamic_cast<BinaryOp*>(expr)) {
        collectCallArgTypes(binOp->left.get());
        collectCallArgTypes(binOp->right.get());
    } else if (auto* unaryOp = dynamic_cast<UnaryOp*>(expr)) {
        collectCallArgTypes(unaryOp->expr.get());
    } else if (auto* arrLit = dynamic_cast<ArrayLiteral*>(expr)) {
        for (auto& elem : arrLit->elements) {
            collectCallArgTypes(elem.get());
        }
    } else if (auto* arrIdx = dynamic_cast<ArrayIndexExpression*>(expr)) {
        collectCallArgTypes(arrIdx->array.get());
        collectCallArgTypes(arrIdx->index.get());
    } else if (auto* arrRange = dynamic_cast<ArrayRangeExpression*>(expr)) {
        if (arrRange->array) {
            collectCallArgTypes(arrRange->array.get());
        }
        collectCallArgTypes(arrRange->start.get());
        collectCallArgTypes(arrRange->end.get());
    }
}

void LLVMCodegen::collectCallArgTypes(Statement* stmt) {
    if (auto* exprStmt = dynamic_cast<ExpressionStatement*>(stmt)) {
        collectCallArgTypes(exprStmt->expr.get());
    } else if (auto* assignStmt = dynamic_cast<AssignmentStatement*>(stmt)) {
        collectCallArgTypes(assignStmt->value.get());
    } else if (auto* printStmt = dynamic_cast<PrintStatement*>(stmt)) {
        collectCallArgTypes(printStmt->expr.get());
    } else if (auto* returnStmt = dynamic_cast<ReturnStatement*>(stmt)) {
        collectCallArgTypes(returnStmt->value.get());
    } else if (auto* blockStmt = dynamic_cast<BlockStatement*>(stmt)) {
        for (auto& s : blockStmt->statements) {
            collectCallArgTypes(s.get());
        }
    } else if (auto* ifStmt = dynamic_cast<IfStatement*>(stmt)) {
        collectCallArgTypes(ifStmt->condition.get());
        collectCallArgTypes(ifStmt->thenBranch.get());
        if (ifStmt->elseBranch) {
            collectCallArgTypes(ifStmt->elseBranch.get());
        }
        for (auto& elseIf : ifStmt->elseIfBranches) {
            collectCallArgTypes(elseIf.first.get());
            collectCallArgTypes(elseIf.second.get());
        }
    } else if (auto* whileStmt = dynamic_cast<WhileStatement*>(stmt)) {
        collectCallArgTypes(whileStmt->condition.get());
        collectCallArgTypes(whileStmt->body.get());
    } else if (auto* forInStmt = dynamic_cast<ForInStatement*>(stmt)) {
        collectCallArgTypes(forInStmt->iterable.get());
        collectCallArgTypes(forInStmt->body.get());
    }
}





void LLVMCodegen::collectCallArgTypes(Program* program) {
    // Pass 0: parameter metadata for every function (needed by the pass that
    // records monomorphization combinations).
    for (auto& mod : program->modules) {
        for (auto& func : mod->functions) {
            bool isMain = (func->name == "main");
            std::string funcName = isMain ? func->name : (func->ns.empty() ? func->name : (func->ns + ":" + func->name));
            
            std::vector<ParamABI> meta;
            for (auto& p : func->params) {
                ParamABI m;
                m.declared = p->declaredType;
                m.isArray = p->isArray;
                m.isAuto = p->isAuto;
                m.fixedLen = p->fixedLen;
                meta.push_back(m);
            }
            functionParamMeta[funcName] = meta;
        }
    }
    
    // First pass: collect call argument types from function calls
    for (auto& mod : program->modules) {
        for (auto& func : mod->functions) {
            bool isMain = (func->name == "main");
            std::string funcName = isMain ? func->name : (func->ns.empty() ? func->name : (func->ns + ":" + func->name));
            
            if (func->body) {
                collectCallArgTypes(func->body.get());
            }
        }
    }
    
    // Second pass: infer return types and parameter types. Local declarations
    // are collected first so `return local` yields the declared type instead of
    // UNKNOWN (which made float/double returns print their raw bit pattern).
    for (auto& mod : program->modules) {
        for (auto& func : mod->functions) {
            bool isMain = (func->name == "main");
            std::string funcName = isMain ? func->name : (func->ns.empty() ? func->name : (func->ns + ":" + func->name));
            
            if (!func->body) continue;
            
            bool hasAutoParams = false;
            for (auto& p : func->params) {
                if (p->isAuto) { hasAutoParams = true; break; }
            }
            
            std::map<std::string, VarType> decls;
            auto argTypesForDecls = callArgTypes.find(funcName);
            for (size_t i = 0; i < func->params.size(); i++) {
                auto& p = func->params[i];
                if (p->isAuto) {
                    // auto parameter: the call site decides (existing mechanism).
                    if (argTypesForDecls != callArgTypes.end() && i < argTypesForDecls->second.size() &&
                        argTypesForDecls->second[i] != VarType::UNKNOWN) {
                        decls[p->name] = argTypesForDecls->second[i];
                    }
                } else if (p->isArray) {
                    decls[p->name] = p->declaredType == VarType::INT ? VarType::ARRAY_INT :
                                     p->declaredType == VarType::LONG ? VarType::ARRAY_LONG :
                                     p->declaredType == VarType::FLOAT ? VarType::ARRAY_FLOAT :
                                     p->declaredType == VarType::DOUBLE ? VarType::ARRAY_DOUBLE :
                                     p->declaredType == VarType::BOOL ? VarType::ARRAY_BOOL :
                                     VarType::ARRAY_STRING;
                } else if (p->declaredType != VarType::UNKNOWN) {
                    decls[p->name] = p->declaredType;
                }
            }
            collectDeclaredTypes(func->body.get(), decls);
            
            // Re-type variable call arguments now that declarations are known.
            collectCallArgTypesWithDecls(func->body.get(), decls);
            
            if (func->declaredReturnType != VarType::UNKNOWN) {
                // Annotated return type pins the ABI.
                funcReturnTypes[funcName] = func->declaredReturnType;
            } else if (!hasAutoParams) {
                // `auto` functions are keyed per monomorphized instance instead.
                if (auto* blockStmt = dynamic_cast<BlockStatement*>(func->body.get())) {
                    for (auto& stmt : blockStmt->statements) {
                        if (auto* returnStmt = dynamic_cast<ReturnStatement*>(stmt.get())) {
                            funcReturnTypes[funcName] = inferExprTypeWithDecls(returnStmt->value.get(), decls);
                            break;
                        }
                    }
                }
            }
            
            if (!isMain) {
                // Body-based inference only matters for `auto` parameters now;
                // annotated parameters carry their own type.
                std::vector<VarType> inferredParamTypes;
                for (size_t i = 0; i < func->params.size(); i++) {
                    VarType inferredType = VarType::UNKNOWN;
                    if (func->params[i]->isAuto) {
                        inferredType = inferParamTypeFromBody(func->body.get(), func->params[i]->name);
                    }
                    inferredParamTypes.push_back(inferredType);
                }
                
                // Update callArgTypes with inferred types if they are more specific
                auto existingTypesIt = callArgTypes.find(funcName);
                if (existingTypesIt != callArgTypes.end()) {
                    for (size_t i = 0; i < inferredParamTypes.size() && i < existingTypesIt->second.size(); i++) {
                        // If inferred type is STRING and existing type is UNKNOWN or INT, use STRING
                        if (inferredParamTypes[i] == VarType::STRING && 
                            (existingTypesIt->second[i] == VarType::UNKNOWN || existingTypesIt->second[i] == VarType::INT)) {
                            existingTypesIt->second[i] = VarType::STRING;
                        }
                    }
                } else {
                    // No existing types, use inferred types
                    callArgTypes[funcName] = inferredParamTypes;
                }
            }
        }
    }
}

bool LLVMCodegen::codegenProgram(Program* program) {
    collectCallArgTypes(program);
    
    // ---- FFI declarations ----
    // For each #ffi block, generate LLVM IR `declare` for every C function.
    // These are ExternalLinkage declarations — the linker resolves the
    // symbols at link time. No function bodies are generated here.
    for (auto& ffi : program->ffiBlocks) {
        for (auto& decl : ffi.declarations) {
            // Map xfawa types to LLVM types.
            std::vector<llvm::Type*> paramTypes;
            for (auto& param : decl.params) {
                llvm::Type* t;
                switch (param.type) {
                    case VarType::INT:    t = builder.getInt32Ty(); break;
                    case VarType::LONG:   t = builder.getInt64Ty(); break;
                    case VarType::FLOAT:  t = builder.getFloatTy(); break;
                    case VarType::DOUBLE: t = builder.getDoubleTy(); break;
                    case VarType::BOOL:   t = builder.getInt32Ty(); break;
                    case VarType::STRING: t = builder.getPtrTy(); break;
                    case VarType::PTR:    t = builder.getPtrTy(); break;
                    case VarType::FNPTR:  t = builder.getPtrTy(); break;
                    default:              t = builder.getPtrTy(); break;
                }
                paramTypes.push_back(t);
            }
            
            // Return type.
            llvm::Type* retType;
            switch (decl.returnType) {
                case VarType::INT:    retType = builder.getInt32Ty(); break;
                case VarType::LONG:   retType = builder.getInt64Ty(); break;
                case VarType::FLOAT:  retType = builder.getFloatTy(); break;
                case VarType::DOUBLE: retType = builder.getDoubleTy(); break;
                case VarType::BOOL:   retType = builder.getInt32Ty(); break;
                case VarType::STRING: retType = builder.getPtrTy(); break;
                case VarType::PTR:    retType = builder.getPtrTy(); break;
                case VarType::FNPTR:  retType = builder.getPtrTy(); break;
                default:              retType = builder.getVoidTy(); break; // UNKNOWN = void
            }
            
            llvm::FunctionType* fnType = llvm::FunctionType::get(
                retType, paramTypes, decl.isVariadic);
            llvm::Function::Create(fnType, llvm::Function::ExternalLinkage,
                                   decl.name, module);
        }
    }
    
    for (auto& imp : program->imports) {
        if (!codegen(imp.get())) {
            return false;
        }
    }
    
    for (auto& mod : program->modules) {
        for (auto& func : mod->functions) {
            std::vector<llvm::Type*> paramTypes;
            
            bool isMain = (func->name == "main");
            
            // Alpha17: Generate function name with block prefix
            std::string funcName;
            if (isMain) {
                funcName = func->name;
            } else if (!func->ns.empty()) {
                // Old syntax: pub:function
                funcName = func->ns + ":" + func->name;
            } else if (!func->blockName.empty()) {
                // Alpha17 syntax: block.function
                funcName = func->blockName + ":" + func->name;
            } else {
                funcName = func->name;
            }
            
            bool hasAuto = false;
            for (auto& p : func->params) {
                if (p->isAuto) { hasAuto = true; break; }
            }
            
            if (hasAuto && !isMain) {
                // ---- Monomorphization: one instance per observed combination ----
                auto bare = [](const std::string& s) {
                    size_t pos = s.rfind(':');
                    return pos == std::string::npos ? s : s.substr(pos + 1);
                };
                std::vector<std::vector<VarType>> combos;
                std::string bareFuncName = bare(funcName);
                for (auto& entry : autoCombinations) {
                    if (bare(entry.first) == bareFuncName) { combos = entry.second; break; }
                }
                if (combos.empty()) {
                    combos.push_back(std::vector<VarType>(func->params.size(), VarType::UNKNOWN));
                }
                
                int monoIdx = 0;
                for (auto& combo : combos) {
                    std::vector<llvm::Type*> instParamTypes;
                    for (size_t i = 0; i < func->params.size(); i++) {
                        auto& p = func->params[i];
                        VarType paramType = VarType::UNKNOWN;
                        if (p->isAuto) {
                            paramType = i < combo.size() ? combo[i] : VarType::UNKNOWN;
                        } else {
                            paramType = effectiveParamType(p->declaredType, p->isArray);
                        }
                        if (paramType == VarType::UNKNOWN) {
                            instParamTypes.push_back(builder.getInt64Ty());
                        } else {
                            instParamTypes.push_back(getLLVMType(paramType));
                        }
                        if (p->isArray) {
                            instParamTypes.push_back(builder.getInt64Ty());
                        }
                    }
                    
                    std::string symbol = funcName + "$m" + std::to_string(monoIdx);
                    llvm::FunctionType* funcType = llvm::FunctionType::get(llvm::Type::getInt64Ty(context), instParamTypes, false);
                    llvm::Function::Create(funcType, llvm::Function::LinkageTypes::ExternalLinkage, 0, symbol, module);
                    
                    // Return type per instance: annotated wins, else inferred
                    // from `return` with the combo-typed parameters in scope.
                    std::map<std::string, VarType> decls;
                    for (size_t i = 0; i < func->params.size(); i++) {
                        auto& p = func->params[i];
                        VarType t = p->isAuto ? (i < combo.size() ? combo[i] : VarType::UNKNOWN)
                                              : effectiveParamType(p->declaredType, p->isArray);
                        decls[p->name] = t;
                    }
                    collectDeclaredTypes(func->body.get(), decls);
                    if (func->declaredReturnType != VarType::UNKNOWN) {
                        funcReturnTypes[symbol] = func->declaredReturnType;
                    } else if (auto* blockStmt = dynamic_cast<BlockStatement*>(func->body.get())) {
                        for (auto& stmt : blockStmt->statements) {
                            if (auto* returnStmt = dynamic_cast<ReturnStatement*>(stmt.get())) {
                                funcReturnTypes[symbol] = inferExprTypeWithDecls(returnStmt->value.get(), decls);
                                break;
                            }
                        }
                    }
                    
                    monomorphized[funcName].push_back({symbol, combo});
                    monoIdx++;
                }
                continue;
            }
            
            auto argTypesIt = findCallArgTypes(funcName);
            for (size_t i = 0; i < func->params.size(); i++) {
                VarType paramType = VarType::UNKNOWN;
                auto& p = func->params[i];
                if (!p->isAuto && p->declaredType != VarType::UNKNOWN) {
                    // Annotated parameter: the signature is pinned by the annotation.
                    paramType = effectiveParamType(p->declaredType, p->isArray);
                } else if (argTypesIt && i < argTypesIt->size()) {
                    paramType = (*argTypesIt)[i];
                }
                
                // Use appropriate LLVM type based on parameter type
                // Default to int64 for unknown types (can handle most cases)
                if (paramType == VarType::UNKNOWN) {
                    paramTypes.push_back(builder.getInt64Ty());
                } else {
                    paramTypes.push_back(getLLVMType(paramType));
                }
                
                // Array parameters carry a hidden runtime length (B-ABI).
                if (p->isArray) {
                    paramTypes.push_back(builder.getInt64Ty());
                }
            }
            
            llvm::FunctionType* funcType = llvm::FunctionType::get(llvm::Type::getInt64Ty(context), paramTypes, false);
            
            llvm::Function* llvmFunc = llvm::Function::Create(funcType, llvm::Function::LinkageTypes::ExternalLinkage, 0, funcName, module);
            
            if (isMain) {
                hasMainFunction = true;
            }
        }
    }

    for (auto& mod : program->modules) {
        if (!codegen(mod.get())) {
            return false;
        }
    }

    if (!hasMainFunction) {
        addError("No entry point found. Define main().");
        return false;
    }
    
    if (!errors.empty()) {
        return false;
    }
    
    return true;
}

bool LLVMCodegen::codegen(Module* mod) {
    for (auto& func : mod->functions) {
        if (!codegen(func.get())) {
            return false;
        }
    }
    return true;
}

bool LLVMCodegen::codegen(Function* func) {
    auto savedLocals = locals;
    auto savedLocalTypes = localTypes;
    auto savedArrayLengths = arrayLengths;
    auto savedArrayLenAllocas = arrayLenAllocas;
    llvm::BasicBlock* savedInsertBlock = builder.GetInsertBlock();
    llvm::Function* savedInsertFunction = savedInsertBlock ? savedInsertBlock->getParent() : nullptr;
    
    bool isMain = (func->name == "main");
    
    // Alpha17: Generate function name with block prefix
    std::string funcName;
    if (isMain) {
        funcName = func->name;
    } else if (!func->ns.empty()) {
        // Old syntax: pub:function
        funcName = func->ns + ":" + func->name;
    } else if (!func->blockName.empty()) {
        // Alpha17 syntax: block.function
        funcName = func->blockName + ":" + func->name;
    } else {
        funcName = func->name;
    }
    
    bool hasAuto = false;
    for (auto& p : func->params) {
        if (p->isAuto) { hasAuto = true; break; }
    }
    
    if (hasAuto && !isMain) {
        // Monomorphized: one body per observed combination.
        for (auto& inst : monomorphized[funcName]) {
            if (!codegenFunctionBody(func, inst.first, inst.second)) {
                locals = savedLocals;
                localTypes = savedLocalTypes;
                arrayLengths = savedArrayLengths;
                arrayLenAllocas = savedArrayLenAllocas;
                if (savedInsertBlock && savedInsertFunction) {
                    builder.SetInsertPoint(savedInsertBlock);
                }
                return false;
            }
        }
    } else {
        if (!codegenFunctionBody(func, funcName, {})) {
            locals = savedLocals;
            localTypes = savedLocalTypes;
            arrayLengths = savedArrayLengths;
            arrayLenAllocas = savedArrayLenAllocas;
            if (savedInsertBlock && savedInsertFunction) {
                builder.SetInsertPoint(savedInsertBlock);
            }
            return false;
        }
    }
    
    locals = savedLocals;
    localTypes = savedLocalTypes;
    arrayLengths = savedArrayLengths;
    arrayLenAllocas = savedArrayLenAllocas;
    
    if (savedInsertBlock && savedInsertFunction) {
        builder.SetInsertPoint(savedInsertBlock);
    }
    
    return true;
}

// Generates the body of one function instance (non-monomorphized, or one
// concrete specialization of an `auto`-parameter function).
bool LLVMCodegen::codegenFunctionBody(Function* func, const std::string& funcName, const std::vector<VarType>& autoCombo) {
    auto savedLocals = locals;
    auto savedLocalTypes = localTypes;
    auto savedArrayLengths = arrayLengths;
    auto savedArrayLenAllocas = arrayLenAllocas;
    llvm::BasicBlock* savedInsertBlock = builder.GetInsertBlock();
    llvm::Function* savedInsertFunction = savedInsertBlock ? savedInsertBlock->getParent() : nullptr;
    
    locals.clear();
    localTypes.clear();
    arrayLenAllocas.clear();
    
    bool isMain = (func->name == "main");
    
    llvm::Function* llvmFunc = module->getFunction(funcName);
    if (!llvmFunc) {
        std::vector<llvm::Type*> paramTypes;
        auto argTypesIt = findCallArgTypes(funcName);
        
        for (size_t i = 0; i < func->params.size(); i++) {
            VarType paramType = VarType::UNKNOWN;
            auto& p = func->params[i];
            if (!p->isAuto && p->declaredType != VarType::UNKNOWN) {
                paramType = p->declaredType;
            } else if (argTypesIt && i < argTypesIt->size()) {
                paramType = (*argTypesIt)[i];
            }
            
            // Use appropriate LLVM type based on parameter type
            // Default to int64 for unknown types (can handle most cases)
            if (paramType == VarType::UNKNOWN) {
                paramTypes.push_back(builder.getInt64Ty());
            } else {
                paramTypes.push_back(getLLVMType(paramType));
            }
        }
        
        llvm::FunctionType* funcType = llvm::FunctionType::get(llvm::Type::getInt64Ty(context), paramTypes, false);
        
        llvmFunc = llvm::Function::Create(funcType, llvm::Function::LinkageTypes::ExternalLinkage, 0, funcName, module);
        
        if (isMain) {
            hasMainFunction = true;
        }
    }
    
    if (llvmFunc->empty()) {
        llvm::BasicBlock* entryBB = llvm::BasicBlock::Create(context, "entry", llvmFunc);
        builder.SetInsertPoint(entryBB);
        
        // Note: setvbuf removed due to Windows compatibility issues
        // Output will still work correctly with default buffering
        
        // Set console to UTF-8 mode for Chinese support (Windows only)
        if (isMain && isWindowsTarget(module)) {
            llvm::Function* setConsoleOutputCPFunc = module->getFunction("SetConsoleOutputCP");
            llvm::Function* setConsoleCPFunc = module->getFunction("SetConsoleCP");
            if (setConsoleOutputCPFunc) {
                builder.CreateCall(setConsoleOutputCPFunc, {builder.getInt32(65001)}, "set_console_output_utf8");
            }
            if (setConsoleCPFunc) {
                builder.CreateCall(setConsoleCPFunc, {builder.getInt32(65001)}, "set_console_utf8");
            }
        }
        
        if (isMain && usesRandomBuiltin) {
            llvm::Function* timeFunc = module->getFunction("time");
            llvm::Value* nullPtr = llvm::ConstantPointerNull::get(builder.getInt64Ty()->getPointerTo());
            llvm::Value* timeVal = builder.CreateCall(timeFunc, {nullPtr}, "time.val");
            llvm::Value* timeCast = builder.CreateTrunc(timeVal, builder.getInt32Ty(), "time.cast");
            
            llvm::Function* clockFunc = module->getFunction("clock");
            llvm::Value* clockVal = builder.CreateCall(clockFunc, {}, "clock.val");
            llvm::Value* clockCast = builder.CreateTrunc(clockVal, builder.getInt32Ty(), "clock.cast");
            
            llvm::Value* seed = builder.CreateXor(timeCast, clockCast, "seed");
            
            llvm::Function* srandFunc = module->getFunction("srand");
            builder.CreateCall(srandFunc, {seed});
        }
        
        size_t i = 0;
        auto argTypesIt = findCallArgTypes(funcName);
        llvm::Function::arg_iterator argIt = llvmFunc->arg_begin();
        for (size_t pi = 0; pi < func->params.size() && argIt != llvmFunc->arg_end(); pi++, ++i) {
            auto& pdecl = func->params[pi];
            llvm::Argument& arg = *argIt;
            std::string paramName = pdecl->name;
            
            VarType paramType = VarType::UNKNOWN;
            if (!pdecl->isAuto && pdecl->declaredType != VarType::UNKNOWN) {
                // Annotated parameter: its declared type wins.
                paramType = effectiveParamType(pdecl->declaredType, pdecl->isArray);
                if (pdecl->isArray && pdecl->fixedLen > 0) {
                    arrayLengths[paramName] = pdecl->fixedLen;
                }
            } else if (pdecl->isAuto) {
                paramType = pi < autoCombo.size() ? autoCombo[pi] : VarType::UNKNOWN;
            } else if (argTypesIt && pi < argTypesIt->size()) {
                paramType = (*argTypesIt)[pi];
            }
            if (paramType == VarType::UNKNOWN) {
                llvm::Type* t = arg.getType();
                if (t->isDoubleTy()) paramType = VarType::DOUBLE;
                else if (t->isFloatTy()) paramType = VarType::FLOAT;
                else if (t->isIntegerTy(1)) paramType = VarType::BOOL;
                else if (t->isIntegerTy(32)) paramType = VarType::INT;
                else if (t->isIntegerTy(64)) paramType = VarType::LONG;
                else if (t->isPointerTy()) paramType = VarType::STRING;
            }
            
            // Create alloca with appropriate type
            llvm::Type* allocaType = arg.getType();
            llvm::AllocaInst* alloca = builder.CreateAlloca(allocaType, nullptr, paramName.c_str());
            builder.CreateStore(&arg, alloca);
            locals[paramName] = alloca;
            
            localTypes[paramName] = paramType;
            
            // Hidden runtime length for array parameters.
            if (pdecl->isArray) {
                ++argIt;
                if (argIt != llvmFunc->arg_end()) {
                    llvm::Argument& lenArg = *argIt;
                    llvm::AllocaInst* lenAlloca = builder.CreateAlloca(builder.getInt64Ty(), nullptr, (paramName + ".len").c_str());
                    builder.CreateStore(&lenArg, lenAlloca);
                    arrayLenAllocas[paramName] = lenAlloca;
                }
            }
            
            ++argIt;
        }
        
        returnTypeStack.push_back(func->declaredReturnType);
        if (func->body) {
            codegen(func->body.get());
        }
        returnTypeStack.pop_back();

        if (builder.GetInsertBlock() && !builder.GetInsertBlock()->getTerminator()) {
            builder.CreateRet(createConstInt(context, llvm::Type::getInt64Ty(context), 0));
        }

        if (!errors.empty()) {
            // Abort the whole compilation when any statement failed; leftover
            // diagnostics are printed by the driver.
            locals = savedLocals;
            localTypes = savedLocalTypes;
            arrayLengths = savedArrayLengths;
            arrayLenAllocas = savedArrayLenAllocas;
            if (savedInsertBlock && savedInsertFunction) {
                builder.SetInsertPoint(savedInsertBlock);
            }
            return false;
        }
    }
    
    locals = savedLocals;
    localTypes = savedLocalTypes;
    arrayLengths = savedArrayLengths;
    
    if (savedInsertBlock && savedInsertFunction) {
        builder.SetInsertPoint(savedInsertBlock);
    }
    
    return true;
}

bool LLVMCodegen::codegen(Statement* stmt) {
    if (dynamic_cast<AssignmentStatement*>(stmt)) return codegen(dynamic_cast<AssignmentStatement*>(stmt)) != nullptr;
    if (dynamic_cast<ExpressionStatement*>(stmt)) return codegen(dynamic_cast<ExpressionStatement*>(stmt)) != nullptr;
    if (dynamic_cast<PrintStatement*>(stmt)) return codegen(dynamic_cast<PrintStatement*>(stmt)) != nullptr;
    if (dynamic_cast<ReturnStatement*>(stmt)) return codegen(dynamic_cast<ReturnStatement*>(stmt)) != nullptr;
    if (dynamic_cast<BreakStatement*>(stmt)) return codegen(dynamic_cast<BreakStatement*>(stmt)) != nullptr;
    if (dynamic_cast<ContinueStatement*>(stmt)) return codegen(dynamic_cast<ContinueStatement*>(stmt)) != nullptr;
    if (dynamic_cast<ArrayElementAssignment*>(stmt)) return codegen(dynamic_cast<ArrayElementAssignment*>(stmt)) != nullptr;
    if (dynamic_cast<CompoundAssignment*>(stmt)) return codegen(dynamic_cast<CompoundAssignment*>(stmt)) != nullptr;
    if (dynamic_cast<ForStatement*>(stmt)) return codegen(dynamic_cast<ForStatement*>(stmt)) != nullptr;
    if (dynamic_cast<BlockStatement*>(stmt)) return codegen(dynamic_cast<BlockStatement*>(stmt)) != nullptr;
    if (dynamic_cast<IfStatement*>(stmt)) return codegen(dynamic_cast<IfStatement*>(stmt)) != nullptr;
    if (dynamic_cast<WhileStatement*>(stmt)) return codegen(dynamic_cast<WhileStatement*>(stmt)) != nullptr;
    if (dynamic_cast<ForInStatement*>(stmt)) return codegen(dynamic_cast<ForInStatement*>(stmt)) != nullptr;
    if (dynamic_cast<LoopStatement*>(stmt)) return codegen(dynamic_cast<LoopStatement*>(stmt));
    if (dynamic_cast<WindowStatement*>(stmt)) return codegen(dynamic_cast<WindowStatement*>(stmt)) != nullptr;
    if (dynamic_cast<ButtonStatement*>(stmt)) return codegen(dynamic_cast<ButtonStatement*>(stmt)) != nullptr;
    if (dynamic_cast<TextStatement*>(stmt)) return codegen(dynamic_cast<TextStatement*>(stmt)) != nullptr;
    if (dynamic_cast<BoxStatement*>(stmt)) return codegen(dynamic_cast<BoxStatement*>(stmt)) != nullptr;
    if (dynamic_cast<InputStatement*>(stmt)) return codegen(dynamic_cast<InputStatement*>(stmt)) != nullptr;
    // Class and Xraphics object declarations are parsed but do not generate code yet
    if (dynamic_cast<ClassDeclarationStatement*>(stmt)) return true;
    if (dynamic_cast<XraphicsObjectStatement*>(stmt)) return true;
    if (dynamic_cast<ImportStatement*>(stmt)) return codegen(dynamic_cast<ImportStatement*>(stmt));
    if (auto* funcDecl = dynamic_cast<FunctionDeclarationStatement*>(stmt)) {
        if (funcDecl->func) {
            return codegen(funcDecl->func.get());
        }
        return true;
    }
    return false;
}

bool LLVMCodegen::codegen(ImportStatement* stmt) {
    return true;
}

uint32_t LLVMCodegen::resolveWindowColor(const std::string& colorName) const {
    std::string normalized;
    normalized.reserve(colorName.size());
    for (char ch : colorName) {
        normalized.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }

    if (normalized == "red") return 0x000000FF;
    if (normalized == "green") return 0x0000FF00;
    if (normalized == "blue") return 0x00FF0000;
    if (normalized == "black") return 0x00000000;
    if (normalized == "white") return 0x00FFFFFF;
    if (normalized == "yellow") return 0x0000FFFF;
    if (normalized == "cyan") return 0x00FFFF00;
    if (normalized == "magenta") return 0x00FF00FF;
    if (normalized == "gray" || normalized == "grey") return 0x00808080;
    return 0x00FFFFFF;
}










unsigned int LLVMCodegen::evalColorExpr(Expression* expr, unsigned int defaultValue) {
    if (!expr) return defaultValue;
    if (auto* color = dynamic_cast<ColorLiteral*>(expr)) {
        const std::string& hex = color->value;
        if (hex.size() == 6) {
            unsigned int r = 0, g = 0, b = 0;
            if (std::sscanf(hex.c_str(), "%02x%02x%02x", &r, &g, &b) == 3) {
                return (r << 16) | (g << 8) | b;
            }
        } else if (hex.size() == 3) {
            // Expand #RGB to #RRGGBB
            std::string expanded;
            expanded += hex[0]; expanded += hex[0];
            expanded += hex[1]; expanded += hex[1];
            expanded += hex[2]; expanded += hex[2];
            unsigned int r = 0, g = 0, b = 0;
            if (std::sscanf(expanded.c_str(), "%02x%02x%02x", &r, &g, &b) == 3) {
                return (r << 16) | (g << 8) | b;
            }
        }
    }
    return defaultValue;
}

// Helper: evaluate an expression as a float (for rotation angles, etc.)


bool LLVMCodegen::emitObjectFile(const std::string& filename) {
    return emitObjectFile(filename, false, false, "", "");
}

bool LLVMCodegen::emitObjectFile(const std::string& filename, bool keepLL, bool emitAsm, 
                                  const std::string& llOutputPath, const std::string& asmOutputPath) {
    emitCrtThunks();
    runOptimizations();
    
    if (module->getTargetTriple().empty()) {
        module->setTargetTriple(llvm::Triple(llvm::sys::getDefaultTargetTriple()));
    }
    
    std::string baseFile = filename;
    if (baseFile.length() > 2 && baseFile.substr(baseFile.length() - 2) == ".o") {
        baseFile = baseFile.substr(0, baseFile.length() - 2);
    }
    
    std::string llFile = llOutputPath.empty() ? (baseFile + ".ll") : llOutputPath;
    std::string objFile = filename;
    std::string asmFile = asmOutputPath.empty() ? (baseFile + ".asm") : asmOutputPath;

    std::error_code EC;
    llvm::raw_fd_ostream llOut(llFile, EC);
    if (EC) {
        addError("Could not open file: " + EC.message());
        return false;
    }
    module->print(llOut, nullptr);
    llOut.close();

    auto targetMachine = createTargetMachine(*module, optLevel, errors);
    if (!targetMachine) {
        if (!keepLL) {
            std::remove(llFile.c_str());
        }
        return false;
    }

    if (emitAsm) {
        if (!emitMachineCode(*module, *targetMachine, asmFile, llvm::CodeGenFileType::AssemblyFile, errors)) {
            addError("ASM file generation failed");
            return false;
        }

        if (!emitMachineCode(*module, *targetMachine, objFile, llvm::CodeGenFileType::ObjectFile, errors)) {
            addError("Object file generation from ASM failed");
            return false;
        }
        
        if (!keepLL) {
            std::remove(llFile.c_str());
        }
        
        return true;
    }

    if (!emitMachineCode(*module, *targetMachine, objFile, llvm::CodeGenFileType::ObjectFile, errors)) {
        addError("Object file generation failed");
        return false;
    }
    
    if (!keepLL) {
        std::remove(llFile.c_str());
    }
    
    return true;
}

bool LLVMCodegen::linkExecutable(const std::string& objFile, const std::string& outFile) {
#if defined(_WIN32)
    std::vector<std::string> argStorage;
    argStorage.reserve(24);
    argStorage.push_back("lld-link");
    argStorage.push_back("/nologo");
    argStorage.push_back("/machine:x64");
    argStorage.push_back(hasWindowStatements ? "/subsystem:windows" : "/subsystem:console");
    // Both console and windowed programs are CRT-less (see emitCrtThunks):
    // the entry thunk calls main() and flushes stdio, replacing the CRT
    // startup entirely (rendercore lives in xraphics.dll with its own CRT).
    argStorage.push_back("/entry:xraw_entry");
    argStorage.push_back("/out:" + outFile);
    argStorage.push_back(objFile);

    // Route B (own runtime): all CRT-facing symbols come from the bundled
    // freestanding xruntime.lib; generated programs depend on kernel32 only
    // (plus the window/system DLLs for windowed programs).
    if (auto rtLib = compilerAdjacentFile("xruntime.lib")) {
        argStorage.push_back(rtLib->string());
    } else {
        addError("xfawa runtime component missing. Please reinstall xfawa.");
        return false;
    }

    if (hasWindowStatements) {
        // rendercore lives in xraphics.dll; link its bundled import library.
        if (auto dllLib = compilerAdjacentFile("xraphics.lib")) {
            argStorage.push_back(dllLib->string());
        } else {
            addError("Xraphics component missing. Please reinstall xfawa.");
            return false;
        }
    }
    // Zig-style self-contained linking: prefer the import libraries bundled with
    // the compiler (internal/importlibs/, generated by tools/make_importlibs.ps1
    // from the export tables of the target system DLLs) so linking a generated
    // program does not require a Windows SDK installation. Fall back to SDK
    // resolution when the bundle is absent (e.g. a bare source checkout).
    static const char* const kSystemImportLibs[] = {"kernel32", "user32", "gdi32", "advapi32", "opengl32"};
    for (const char* systemLib : kSystemImportLibs) {
        if (auto bundledLib = compilerAdjacentFile(std::string("importlibs/") + systemLib + ".lib")) {
            argStorage.push_back(bundledLib->string());
        } else {
            argStorage.push_back(std::string("/defaultlib:") + systemLib);
        }
    }

    std::vector<const char*> args;
    args.reserve(argStorage.size());
    for (const auto& arg : argStorage) {
        args.push_back(arg.c_str());
    }

    std::string lldStdout;
    std::string lldStderr;
    llvm::raw_string_ostream stdoutStream(lldStdout);
    llvm::raw_string_ostream stderrStream(lldStderr);
    bool success = lld::coff::link(args, stdoutStream, stderrStream, false, false);
    stdoutStream.flush();
    stderrStream.flush();

    if (!success) {
        if (!lldStderr.empty()) {
            addError("LLD linking failed: " + lldStderr);
        } else if (!lldStdout.empty()) {
            addError("LLD linking failed: " + lldStdout);
        } else {
            addError("LLD linking failed with an unknown error");
        }
        return false;
    }

    // Ship the rendercore DLL next to the produced program so the loader finds
    // it in the executable's own directory.
    if (hasWindowStatements) {
        if (auto dllPath = compilerAdjacentFile("xraphics.dll")) {
            std::error_code copyEc;
            std::filesystem::path targetDir = std::filesystem::path(outFile).parent_path();
            std::filesystem::path target = targetDir.empty()
                ? std::filesystem::path("xraphics.dll")
                : targetDir / "xraphics.dll";
            std::filesystem::copy_file(*dllPath, target,
                std::filesystem::copy_options::overwrite_existing, copyEc);
            if (copyEc) {
                addWarning("Could not copy xraphics.dll next to the output: " + copyEc.message());
            }
        }
    }

    return true;
#else
    // Linux: in-process ELF linking via lld::elf::link() — same philosophy as
    // the Windows lld::coff::link() path. Zero external linker dependency.
    //
    // The system crt (crt1.o, libc) resolves the ELF entry from main;
    // the freestanding xruntime supplies printf/malloc/math/etc.
    // Windowed programs additionally link libxgraphics.so (dynamic).
    std::filesystem::path exeDir(os::exeDir());
    if (exeDir.empty()) {
        addError("xfawa runtime component missing. Please reinstall xfawa.");
        return false;
    }
    std::filesystem::path rtLib = exeDir / "internal" / "xruntime.a";
    if (!std::filesystem::exists(rtLib)) {
        addError("xfawa runtime component missing. Please reinstall xfawa.");
        return false;
    }

    // Build lld command-line arguments (same format as lld -flavor elf).
    std::vector<std::string> argStorage;
    argStorage.push_back("lld");         // argv[0] (ignored by lld elf driver)
    argStorage.push_back(objFile);
    argStorage.push_back(rtLib.string());

    // System library search paths. A raw in-process lld::elf::link() call has
    // no gcc-style driver in front of it, so the multiarch directories that
    // `cc` would add automatically must be listed explicitly — without them
    // -lc / -lm cannot be resolved (libc.so is a linker script that pulls
    // libc.so.6 from /lib/x86_64-linux-gnu and libc_nonshared.a from
    // /usr/lib/x86_64-linux-gnu).
    argStorage.push_back("-L/usr/lib/x86_64-linux-gnu");
    argStorage.push_back("-L/lib/x86_64-linux-gnu");
    argStorage.push_back("-L/usr/lib");

    // System libraries needed for ELF linking.
    argStorage.push_back("-lc");
    argStorage.push_back("-lm");
    argStorage.push_back("-dynamic-linker");
    argStorage.push_back("/lib64/ld-linux-x86-64.so.2");
    argStorage.push_back("/usr/lib/x86_64-linux-gnu/crt1.o");
    argStorage.push_back("/usr/lib/x86_64-linux-gnu/crti.o");
    argStorage.push_back("/usr/lib/x86_64-linux-gnu/crtn.o");

    // FFI --link libraries.
    for (const auto& lib : linkLibraries) {
        argStorage.push_back("-l" + lib);
    }

    // Window programs: link libxgraphics.so (dynamic).
    if (hasWindowStatements) {
        std::filesystem::path xgLib = exeDir / "internal" / "libxgraphics.so";
        if (std::filesystem::exists(xgLib)) {
            argStorage.push_back((exeDir / "internal" / "libxgraphics.so").string());
        } else {
            argStorage.push_back("-lxgraphics");
        }
        // Copy libxgraphics.so next to the output (like the .dll path on Windows).
        std::filesystem::path xgSrc = exeDir / "internal" / "libxgraphics.so";
        if (std::filesystem::exists(xgSrc)) {
            std::filesystem::path targetDir = std::filesystem::path(outFile).parent_path();
            std::filesystem::path target = targetDir.empty()
                ? std::filesystem::path("libxgraphics.so")
                : targetDir / "libxgraphics.so";
            std::error_code copyEc;
            std::filesystem::copy_file(xgSrc, target,
                std::filesystem::copy_options::overwrite_existing, copyEc);
            if (copyEc) {
                addWarning("Could not copy libxgraphics.so next to the output: " + copyEc.message());
            }
        }
    }

    // Output file.
    argStorage.push_back("-o");
    argStorage.push_back(outFile);

    // Convert to C-compatible argv for lld.
    std::vector<const char*> args;
    args.reserve(argStorage.size());
    for (const auto& arg : argStorage) {
        args.push_back(arg.c_str());
    }

    // In-process ELF linking via lld.
    std::string lldStdout;
    std::string lldStderr;
    llvm::raw_string_ostream stdoutStream(lldStdout);
    llvm::raw_string_ostream stderrStream(lldStderr);
    bool success = lld::elf::link(args, stdoutStream, stderrStream, false, false);
    stdoutStream.flush();
    stderrStream.flush();

    if (!success) {
        if (!lldStderr.empty()) {
            addError("lld ELF linking failed: " + lldStderr);
        } else if (!lldStdout.empty()) {
            addError("lld ELF linking failed: " + lldStdout);
        } else {
            addError("lld ELF linking failed with an unknown error");
        }
        return false;
    }

    return true;
#endif
}

bool LLVMCodegen::verifyModule() {
    std::string out;
    llvm::raw_string_ostream oss(out);
    if (llvm::verifyModule(*module, &oss)) {
        addError(oss.str());
        return false;
    }
    return true;
}

void LLVMCodegen::runOptimizations() {
    switch (optLevel) {
        case OptimizationLevel::O0:
            runO0Optimizations();
            break;
        case OptimizationLevel::O1:
            runO1Optimizations();
            break;
        case OptimizationLevel::O2:
            runO2Optimizations();
            break;
        case OptimizationLevel::O3:
            runO3Optimizations();
            break;
    }
}

void LLVMCodegen::runO0Optimizations() {
}

void LLVMCodegen::runO1Optimizations() {
    llvm::PassBuilder passBuilder;
    llvm::LoopAnalysisManager loopAnalysisManager;
    llvm::FunctionAnalysisManager functionAnalysisManager;
    llvm::CGSCCAnalysisManager cgsccAnalysisManager;
    llvm::ModuleAnalysisManager moduleAnalysisManager;
    
    passBuilder.registerModuleAnalyses(moduleAnalysisManager);
    passBuilder.registerCGSCCAnalyses(cgsccAnalysisManager);
    passBuilder.registerFunctionAnalyses(functionAnalysisManager);
    passBuilder.registerLoopAnalyses(loopAnalysisManager);
    passBuilder.crossRegisterProxies(loopAnalysisManager, functionAnalysisManager, cgsccAnalysisManager, moduleAnalysisManager);
    
    llvm::OptimizationLevel level = llvm::OptimizationLevel::O1;
    llvm::ModulePassManager modulePassManager = passBuilder.buildPerModuleDefaultPipeline(level);
    modulePassManager.run(*module, moduleAnalysisManager);
}

void LLVMCodegen::runO2Optimizations() {
    llvm::PassBuilder passBuilder;
    llvm::LoopAnalysisManager loopAnalysisManager;
    llvm::FunctionAnalysisManager functionAnalysisManager;
    llvm::CGSCCAnalysisManager cgsccAnalysisManager;
    llvm::ModuleAnalysisManager moduleAnalysisManager;
    
    passBuilder.registerModuleAnalyses(moduleAnalysisManager);
    passBuilder.registerCGSCCAnalyses(cgsccAnalysisManager);
    passBuilder.registerFunctionAnalyses(functionAnalysisManager);
    passBuilder.registerLoopAnalyses(loopAnalysisManager);
    passBuilder.crossRegisterProxies(loopAnalysisManager, functionAnalysisManager, cgsccAnalysisManager, moduleAnalysisManager);
    
    llvm::OptimizationLevel level = llvm::OptimizationLevel::O2;
    llvm::ModulePassManager modulePassManager = passBuilder.buildPerModuleDefaultPipeline(level);
    modulePassManager.run(*module, moduleAnalysisManager);
}

void LLVMCodegen::runO3Optimizations() {
    llvm::PassBuilder passBuilder;
    llvm::LoopAnalysisManager loopAnalysisManager;
    llvm::FunctionAnalysisManager functionAnalysisManager;
    llvm::CGSCCAnalysisManager cgsccAnalysisManager;
    llvm::ModuleAnalysisManager moduleAnalysisManager;
    
    passBuilder.registerModuleAnalyses(moduleAnalysisManager);
    passBuilder.registerCGSCCAnalyses(cgsccAnalysisManager);
    passBuilder.registerFunctionAnalyses(functionAnalysisManager);
    passBuilder.registerLoopAnalyses(loopAnalysisManager);
    passBuilder.crossRegisterProxies(loopAnalysisManager, functionAnalysisManager, cgsccAnalysisManager, moduleAnalysisManager);
    
    llvm::OptimizationLevel level = llvm::OptimizationLevel::O3;
    llvm::ModulePassManager modulePassManager = passBuilder.buildPerModuleDefaultPipeline(level);
    modulePassManager.run(*module, moduleAnalysisManager);
}

}

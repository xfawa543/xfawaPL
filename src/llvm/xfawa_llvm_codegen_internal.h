#ifndef XFAWA_LLVM_CODEGEN_INTERNAL_H
#define XFAWA_LLVM_CODEGEN_INTERNAL_H

// Shared by the split LLVMCodegen implementation files
// (xfawa_llvm_codegen.cpp, xfawa_codegen_expr.cpp, xfawa_codegen_stmt.cpp,
// xfawa_codegen_window.cpp, xfawa_codegen_types.cpp).

#include "xfawa_llvm_codegen.h"

namespace xfawa {

inline llvm::ConstantInt* createConstInt(llvm::LLVMContext& ctx, llvm::IntegerType* ty, int64_t value) {
    return static_cast<llvm::ConstantInt*>(llvm::ConstantInt::get(ty, llvm::APInt(ty->getBitWidth(), value, true)));
}

}

#endif

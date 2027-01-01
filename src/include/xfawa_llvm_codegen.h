#ifndef XFAWA_LLVM_CODEGEN_H
#define XFAWA_LLVM_CODEGEN_H

#include "xfawa_ast.h"
#include "xfawa_config.h"
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Object/ObjectFile.h>
#include <llvm/Object/ELFObjectFile.h>
#include <map>
#include <tuple>
#include <optional>
#include <filesystem>
#include <vector>
#include <string>

namespace xfawa {

class LLVMCodegen {
private:
    llvm::LLVMContext& context;
    llvm::Module* module;
    llvm::IRBuilder<> builder;
    std::map<std::string, llvm::AllocaInst*> locals;
    std::map<std::string, VarType> localTypes;
    std::map<std::string, int64_t> arrayLengths;
    std::map<std::string, std::vector<VarType>> callArgTypes;
    std::map<std::string, VarType> funcReturnTypes;
    // B-ABI: per-parameter metadata keyed by function name.
    struct ParamABI {
        VarType declared = VarType::UNKNOWN;
        bool isArray = false;
        bool isAuto = false;
        int64_t fixedLen = 0;
    };
    std::map<std::string, std::vector<ParamABI>> functionParamMeta;
    // Monomorphization (B3): for each function with `auto` parameters, the
    // observed concrete argument-type combinations. Keyed by the AST name.
    std::map<std::string, std::vector<std::vector<VarType>>> autoCombinations;
    // Generated instances keyed by AST function name: {symbol, combo}.
    std::map<std::string, std::vector<std::pair<std::string, std::vector<VarType>>>> monomorphized;
    // While generating a monomorphized instance: its bare AST name, mangled
    // symbol and combo (self-recursive calls resolve to this instance).
    std::vector<std::tuple<std::string, std::string, std::vector<VarType>>> activeAutoInstances;
    // Inside the current function: array parameter name → alloca holding its
    // runtime length (the hidden i64 argument).
    std::map<std::string, llvm::AllocaInst*> arrayLenAllocas;
    // Element type requested by the surrounding declaration, used while
    // building a float/double/int array literal or range.
    VarType arrayLiteralHint = VarType::UNKNOWN;
    std::map<std::string, llvm::GlobalVariable*> windowInputGlobals;
    std::map<std::string, VarType> windowInputTypes;
    std::vector<std::string> errors;
    std::vector<std::string> warnings;
    bool hasMainFunction;
    bool hasWindowStatements;
    bool usesRandomBuiltin;
    llvm::BasicBlock* loopEndBB;
    llvm::BasicBlock* loopContinueBB;
    bool loopCallbackActive;
    // Declared (or inferred) return type of the function being generated;
    // used to coerce `return expr` to the annotated type.
    std::vector<VarType> returnTypeStack;
    OptimizationLevel optLevel;
    int generatedWindowCount;
    int activeWindowId;
    bool xraphicsLogEnabled;
    std::vector<std::string> linkLibraries;
    
public:
    LLVMCodegen(llvm::LLVMContext& ctx, llvm::Module* mod);
    LLVMCodegen(llvm::LLVMContext& ctx, llvm::Module* mod, OptimizationLevel opt);

    void setXraphicsLogEnabled(bool enabled) { xraphicsLogEnabled = enabled; }
    
    // FFI: extra system libraries to link (--link <name>).
    // These are appended to the link command as -l<name>.
    void setLinkLibraries(const std::vector<std::string>& libs) { linkLibraries = libs; }
    
    static void initializeTargets();
    
    bool codegenProgram(Program* program);
    
    bool emitObjectFile(const std::string& filename);
    bool emitObjectFile(const std::string& filename, bool keepLL, bool emitAsm, 
                        const std::string& llOutputPath, const std::string& asmOutputPath);
    bool linkExecutable(const std::string& objFile, const std::string& outFile);
    bool verifyModule();
    
    const std::vector<std::string>& getErrors() const { return errors; }
    const std::vector<std::string>& getWarnings() const { return warnings; }
    bool hasWarnings() const { return !warnings.empty(); }
    
private:
    void initBuiltins();
    // Route A (self-contained console CRT): fills in IR bodies for the stdio
    // entry points that ucrtbase.dll does not export as such (printf etc.) and
    // the CRT-less entry thunk. Console builds only; windowed builds keep the
    // static CRT.
    void emitCrtThunks();
    void addError(const std::string& message) { errors.push_back(message); }
    void addWarning(const std::string& message) { warnings.push_back(message); }
    
    void runOptimizations();
    void runO0Optimizations();
    void runO1Optimizations();
    void runO2Optimizations();
    void runO3Optimizations();
    
    llvm::Type* getLLVMType(VarType type);
    llvm::Type* getArrayElementType(VarType type);
    // `int` + isArray → ARRAY_INT etc. (used for typed array parameters).
    VarType effectiveParamType(VarType declared, bool isArray);
    // Look up a function's inferred return type; accepts the bare name even
    // when the function lives inside a block namespace.
    VarType getFunctionReturnType(const std::string& name);
    const std::vector<VarType>* findCallArgTypes(const std::string& name);
    // Static type inference over the AST, used before code generation to
    // recover return types of functions that return a local variable.
    VarType inferExprTypeWithDecls(Expression* expr, const std::map<std::string, VarType>& decls);
    void collectDeclaredTypes(Statement* stmt, std::map<std::string, VarType>& decls);
    // Second-chance call argument typing: runs after local declarations are
    // known, so variable arguments no longer fall back to UNKNOWN (which made
    // signatures default to i64 and truncated double arguments).
    void collectCallArgTypesWithDecls(Statement* stmt, const std::map<std::string, VarType>& decls);
    void collectCallArgTypesWithDecls(Expression* expr, const std::map<std::string, VarType>& decls);
    // Module-level function lookup/creation (idempotent).
    llvm::Function* getOrDeclareFunction(const std::string& name, llvm::FunctionType* ty);
    // Parse a trimmed line of text as `type` (INT/LONG/FLOAT/DOUBLE/BOOL).
    // Invalid input prints [input error] and exits; range overflow aborts.
    // For STRING/UNKNOWN this returns the buffer untouched.
    llvm::Value* emitTypedStringParse(llvm::Value* buffer, VarType type,
                                      const std::string& tag, const std::string& errPrefix);
    // int(x) / long(x) / float(x) / double(x) / bool(x) / string(x)
    llvm::Value* codegen(ConversionExpression* expr);
    llvm::Value* codegen(ContinueStatement* stmt);
    llvm::Value* codegen(ArrayElementAssignment* stmt);
    llvm::Value* codegen(UpdateExpression* expr);
    llvm::Value* codegen(CompoundAssignment* stmt);
    llvm::Value* codegen(ForStatement* stmt);
    // Body generation for one function instance (non-monomorphized, or one
    // concrete specialization of an `auto`-parameter function).
    bool codegenFunctionBody(Function* func, const std::string& funcName, const std::vector<VarType>& autoCombo);
    // Convert a value to the requested LLVM type (int/float/double/bool/pointer).
    llvm::Value* coerceValue(llvm::Value* value, llvm::Type* targetType);
    
    void collectCallArgTypes(Program* program);
    void collectCallArgTypes(Statement* stmt);
    void collectCallArgTypes(Expression* expr);
    VarType getExpressionType(Expression* expr);
    
    VarType inferParamTypeFromBody(Statement* stmt, const std::string& paramName);
    VarType inferParamTypeFromExpr(Expression* expr, const std::string& paramName);
    
    llvm::Value* codegen(Expression* expr);
    bool codegen(Statement* stmt);
    bool codegen(Module* mod);
    bool codegen(Function* func);
    bool codegen(ImportStatement* stmt);
    llvm::Function* createWindowProc(WindowStatement* windowStmt, int windowId, const std::vector<llvm::Function*>& buttonHandlers);
    llvm::Function* createWindowRuntime(WindowStatement* windowStmt, int windowId, llvm::Function* wndProc);
    llvm::Function* createButtonHandler(ButtonStatement* buttonStmt, int windowId, int buttonId, int printWindowId);
    llvm::GlobalVariable* getWindowCountGlobal();
    llvm::GlobalVariable* getWindowHandleGlobal(int windowId);
    uint32_t resolveWindowColor(const std::string& colorName) const;
    
    llvm::Value* codegen(NumberLiteral* expr);
    llvm::Value* codegen(FloatLiteral* expr);
    llvm::Value* codegen(BooleanLiteral* expr);
    llvm::Value* codegen(StringLiteral* expr);
    llvm::Value* codegen(VariableExpression* expr);
    llvm::Value* codegen(UnaryOp* expr);
    llvm::Value* codegen(BinaryOp* expr);
    llvm::Value* codegen(CallExpression* expr);
    llvm::Value* codegen(ArrayRangeExpression* expr);
    llvm::Value* codegen(ArrayLiteral* expr);
    llvm::Value* codegen(ArrayIndexExpression* expr);
    llvm::Value* codegen(ExpressionStatement* stmt);
    llvm::Value* codegen(AssignmentStatement* stmt);
    llvm::Value* codegen(PrintStatement* stmt);
    llvm::Value* codegen(ReturnStatement* stmt);
    llvm::Value* codegen(BreakStatement* stmt);
    llvm::Value* codegen(BlockStatement* stmt);
    llvm::Value* codegen(IfStatement* stmt);
    llvm::Value* codegen(WhileStatement* stmt);
    llvm::Value* codegen(ForInStatement* stmt);
    bool codegen(LoopStatement* stmt);
    llvm::Value* codegen(WindowStatement* stmt);
    llvm::Value* codegen(ButtonStatement* stmt);
    llvm::Value* codegen(TextStatement* stmt);
    llvm::Value* codegen(BoxStatement* stmt);
    llvm::Value* codegen(InputStatement* stmt);

private:
    // Xraphics object rendering helpers (for class blocks inside window)
    // Returns int value from a NumberLiteral/FloatLiteral expression, or defaultValue on failure
    static int evalIntExpr(Expression* expr, int defaultValue = 0);
    // Returns unsigned int color value (0xRRGGBB) from a ColorLiteral expression, or defaultValue on failure
    static unsigned int evalColorExpr(Expression* expr, unsigned int defaultValue = 0xFFFFFF);
    // Returns float value from a NumberLiteral/FloatLiteral expression, or defaultValue on failure
    static float evalFloatExpr(Expression* expr, float defaultValue = 0.0f);
    // Render a single Xraphics object (x3d.* / x2d.*) as a 2D projection
    void codegenXraphicsObject(XraphicsObjectStatement* obj, int windowId, int index, bool emitCamera);
};

}

#endif

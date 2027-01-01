#ifndef XFAWA_TYPES_H
#define XFAWA_TYPES_H

#include <string>
#include <vector>
#include <memory>
#include <variant>
#include <cstdint>
#include <optional>

namespace xfawa {

enum class NodeType {
    NONE,
    
    EXPRESSION,
    NUMBER_LITERAL,
    FLOAT_LITERAL,
    STRING_LITERAL,
    BOOLEAN_LITERAL,
    VARIABLE_EXPRESSION,
    BINARY_OP,
    UNARY_OP,
    CALL_EXPRESSION,
    CONVERSION_EXPRESSION,
    UPDATE_EXPRESSION,
    ARRAY_RANGE_EXPRESSION,
    ARRAY_LITERAL,
    ARRAY_INDEX_EXPRESSION,
    
    STATEMENT,
    PRINT_STATEMENT,
    EXPRESSION_STATEMENT,
    ASSIGNMENT_STATEMENT,
    BREAK_STATEMENT,
    CONTINUE_STATEMENT,
    ARRAY_ELEMENT_ASSIGNMENT,
    COMPOUND_ASSIGNMENT,
    FOR_STATEMENT,
    RETURN_STATEMENT,
    BLOCK_STATEMENT,
    WHILE_STATEMENT,
    IF_STATEMENT,
    IMPORT_STATEMENT,
    FUNCTION_DECLARATION,
    FOR_IN_STATEMENT,
    TYPED_ASSIGNMENT_STATEMENT,
    WINDOW_STATEMENT,
    BUTTON_STATEMENT,
    TEXT_STATEMENT,
    BOX_STATEMENT,
    INPUT_STATEMENT,
    XRAPHICS_OBJECT_STATEMENT,
    CLASS_DECLARATION_STATEMENT,
    LOOP_STATEMENT,

    DECLARATION,
    VARIABLE_DECLARATION,

    FUNCTION,
    MODULE,
    PROGRAM,
    FFI_BLOCK,
    FFI_DECLARATION
};

enum class VarType {
    UNKNOWN,
    INT,
    LONG,
    FLOAT,
    DOUBLE,
    BOOL,
    STRING,
    ARRAY_INT,
    ARRAY_LONG,
    ARRAY_FLOAT,
    ARRAY_DOUBLE,
    ARRAY_BOOL,
    ARRAY_STRING,
    PTR,       // opaque pointer (void* in C; passed to/from FFI functions)
    FNPTR      // function pointer (C callback; created via fnptr(fn_name))
};

std::string varTypeToString(VarType type);

std::string nodeTypeToString(NodeType type);

struct SourceLocation {
    int line;
    int column;
    int length;
    
    SourceLocation(int l = 1, int c = 1, int len = 0) : line(l), column(c), length(len) {}
    
    std::string toString() const {
        return "line " + std::to_string(line) + ", column " + std::to_string(column);
    }
    
    bool operator==(const SourceLocation& other) const {
        return line == other.line && column == other.column;
    }
    
    bool operator<(const SourceLocation& other) const {
        if (line != other.line) return line < other.line;
        return column < other.column;
    }
};

class ASTNode {
public:
    NodeType nodeType;
    SourceLocation location;
    
    ASTNode(NodeType nt = NodeType::NONE, const SourceLocation& loc = SourceLocation()) 
        : nodeType(nt), location(loc) {}
    virtual ~ASTNode() = default;
    virtual std::string toString() const = 0;
    
    NodeType getNodeType() const { return nodeType; }
    bool isExpression() const { 
        return nodeType >= NodeType::EXPRESSION && nodeType <= NodeType::ARRAY_RANGE_EXPRESSION; 
    }
    bool isStatement() const { 
        return nodeType >= NodeType::STATEMENT && nodeType <= NodeType::CLASS_DECLARATION_STATEMENT; 
    }
};

class Expression : public ASTNode {
public:
    Expression(NodeType nt = NodeType::EXPRESSION, const SourceLocation& loc = SourceLocation()) 
        : ASTNode(nt, loc) {}
    virtual ~Expression() = default;
};

class Statement : public ASTNode {
public:
    Statement(NodeType nt = NodeType::STATEMENT, const SourceLocation& loc = SourceLocation()) 
        : ASTNode(nt, loc) {}
    virtual ~Statement() = default;
};

enum class TokenType {
    END_OF_FILE,
    
    IDENTIFIER,
    NUMBER_LITERAL,
    LONG_LITERAL,
    STRING_LITERAL,
    FLOAT_LITERAL,
    COLOR_LITERAL,
    
    KEYWORD_FN,
    KEYWORD_IF,
    KEYWORD_ELSE,
    KEYWORD_WHILE,
    KEYWORD_BREAK,
    KEYWORD_CONTINUE,
    KEYWORD_RETURN,
    KEYWORD_TRUE,
    KEYWORD_FALSE,
    KEYWORD_PRINT,
    KEYWORD_IMPORT,
    KEYWORD_PERCENT_IMPORT,
    KEYWORD_INT,
    KEYWORD_LONG,
    KEYWORD_FLOAT,
    KEYWORD_DOUBLE,
    KEYWORD_AUTO,
    KEYWORD_BOOL,
    KEYWORD_STRING,
    KEYWORD_FOR,
    KEYWORD_WINDOW,
    KEYWORD_INPUT,
    KEYWORD_AND,
    KEYWORD_OR,
    KEYWORD_CLASS,
    KEYWORD_LOOP,
    KEYWORD_FFI,
    KEYWORD_PTR,
    KEYWORD_FNPTR,
    KEYWORD_NULL,
    PUNCTUATOR_ELLIPSIS,

    PUNCTUATOR_LPAREN,
    PUNCTUATOR_RPAREN,
    PUNCTUATOR_LBRACE,
    PUNCTUATOR_RBRACE,
    PUNCTUATOR_LBRACKET,
    PUNCTUATOR_RBRACKET,
    PUNCTUATOR_SEMICOLON,
    PUNCTUATOR_COMMA,
    
    PUNCTUATOR_PLUS,
    PUNCTUATOR_MINUS,
    PUNCTUATOR_STAR,
    PUNCTUATOR_SLASH,
    PUNCTUATOR_PERCENT,
    
    PUNCTUATOR_EQUAL,
    PUNCTUATOR_EQUAL_EQUAL,
    PUNCTUATOR_EXCLAIM,
    PUNCTUATOR_EXCLAIM_EQUAL,
    PUNCTUATOR_LESS,
    PUNCTUATOR_LESS_EQUAL,
    PUNCTUATOR_GREATER,
    PUNCTUATOR_GREATER_EQUAL,
    
    PUNCTUATOR_AND,
    PUNCTUATOR_OR,
    
    PUNCTUATOR_HASH,
    PUNCTUATOR_DOLLAR,
    PUNCTUATOR_COLON,
    PUNCTUATOR_DOT,
    PUNCTUATOR_DOT_DOT_DOT,
    PUNCTUATOR_ARROW,
    PUNCTUATOR_INCREMENT,
    PUNCTUATOR_DECREMENT,
    PUNCTUATOR_PLUS_ASSIGN,
    PUNCTUATOR_MINUS_ASSIGN,
    PUNCTUATOR_STAR_ASSIGN,
    PUNCTUATOR_SLASH_ASSIGN,
    
    COMMENT,
    WHITESPACE
};

struct Token {
    TokenType type;
    std::string text;
    SourceLocation location;
    
    Token(TokenType t = TokenType::END_OF_FILE, const std::string& txt = "", 
          const SourceLocation& loc = SourceLocation()) 
        : type(t), text(txt), location(loc) {}
    
    bool is(TokenType t) const { return type == t; }
    
    bool isOneOf(TokenType t1, TokenType t2) const { return type == t1 || type == t2; }
    
    template<typename... Args>
    bool isOneOf(TokenType t1, TokenType t2, Args... args) const {
        return type == t1 || isOneOf(t2, args...);
    }
    
    std::string toString() const;
};

enum class BinaryOpType {
    ADD,
    SUB,
    MUL,
    DIV,
    MOD,
    EQUAL,
    NOT_EQUAL,
    LESS,
    LESS_EQUAL,
    GREATER,
    GREATER_EQUAL,
    AND,
    OR,
    NONE
};

enum class UnaryOpType {
    NEGATE,
    NOT,
    NONE
};

enum class ImportType {
    MOD,
    FILE,
    XFW
};

struct ImportStatement : public Statement {
    std::string name;
    std::string path;
    ImportType type;
    
    ImportStatement(const std::string& n, const std::string& p, ImportType t, const SourceLocation& loc)
        : Statement(NodeType::IMPORT_STATEMENT, loc), name(n), path(p), type(t) {}
    
    std::string toString() const override {
        std::string typeStr;
        if (type == ImportType::MOD) typeStr = "mod";
        else if (type == ImportType::XFW) typeStr = "xfw";
        else typeStr = "file";
        return "%import \"" + name + "\" (" + typeStr + ")";
    }
};

// ---- FFI (Foreign Function Interface) ----

// One parameter in an FFI function declaration.
// name: the parameter name (documentation only, C ABI is positional).
// type: the VarType of the parameter (PTR, INT, etc.).
struct FFIParam {
    std::string name;
    VarType type;
    FFIParam(const std::string& n, VarType t) : name(n), type(t) {}
};

// One C function declaration inside a #ffi block.
// This is a *declaration*, not a definition: it tells the compiler
// "this function exists in a C library, here is its signature".
// The compiler generates an LLVM IR `declare` for it; the linker resolves
// the symbol at link time.
struct FFIDeclaration {
    std::string name;          // C function name (e.g. "fopen")
    std::vector<FFIParam> params; // parameters in order
    VarType returnType;        // return type (PTR, INT, VOID→use BOOL for now)
    bool isVariadic;           // true when the last parameter is "..."
    SourceLocation location;

    FFIDeclaration(const std::string& n, const SourceLocation& loc)
        : name(n), returnType(VarType::UNKNOWN), isVariadic(false), location(loc) {}
};

// A #ffi block: groups C function declarations under a library name.
// The library name is documentation (tells the user which .so/.dll to link);
// it does NOT automatically link — use --link for that.
// Example:
//   #ffi libc {
//       fn fopen(path: string, mode: string) -> ptr
//   }
struct FFIBlock {
    std::string libraryName;    // e.g. "libc", "libm", "user32"
    std::vector<FFIDeclaration> declarations;
    SourceLocation location;

    FFIBlock(const std::string& name, const SourceLocation& loc)
        : libraryName(name), location(loc) {}
};

}

#endif

#ifndef XFAWA_XFW_H
#define XFAWA_XFW_H

#include "xfawa_error.h"
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <memory>
#include <filesystem>

namespace xfawa {

// xfw library file information
struct XfwMetaInfo {
    std::string author;
    std::string version;
    std::string description;
    std::string license;
    std::string libraryName;  // Library name
    int line;
    bool hasMeta;
    
    XfwMetaInfo() : line(0), hasMeta(false) {}
    
    void setAuthor(const std::string& a) { author = a; hasMeta = true; }
    void setVersion(const std::string& v) { version = v; hasMeta = true; }
    void setDescription(const std::string& d) { description = d; hasMeta = true; }
    void setLicense(const std::string& l) { license = l; hasMeta = true; }
    void setLibraryName(const std::string& n) { libraryName = n; hasMeta = true; }
};

// xfw exported function (inherits from xfmod's open function mechanism)
struct XfwExportedFunction {
    std::string ns;           // Namespace (empty for internal functions)
    std::string name;         // Function name
    std::vector<std::string> params;  // Parameter list
    std::string body;         // Function body
    std::string signature;    // Function signature (for type checking)
    int line;
    std::string libraryName;  // Library name
    bool isInternal;          // Is internal function (no namespace)
    bool hasWindowCode;       // Contains window-related code (helper only)

    XfwExportedFunction() : line(0), isInternal(false), hasWindowCode(false) {}
};

// xfw exported class (model collection, per Xraphics spec)
// Classes can only be defined at top level in .xfw files.
// In .xf files, class declarations must be inside `window` blocks.
struct XfwExportedClass {
    std::string name;          // Class name
    std::string body;          // Raw class body (preserved source text)
    std::string libraryName;   // Library name
    int line;

    XfwExportedClass() : line(0) {}
};

// xfw library block
struct XfwBlock {
    std::string name;
    std::vector<XfwExportedFunction> exportedFunctions;
    std::unordered_set<std::string> internalFunctionNames;
    std::string code;  // Complete code content
    
    XfwBlock(const std::string& n) : name(n) {}
};

enum class XfwTokenType {
    END_OF_FILE,
    
    IDENTIFIER,
    STRING_LITERAL,
    NUMBER_LITERAL,
    
    KEYWORD_FN,
    KEYWORD_IF,
    KEYWORD_ELSE,
    KEYWORD_WHILE,
    KEYWORD_BREAK,
    KEYWORD_RETURN,
    KEYWORD_TRUE,
    KEYWORD_FALSE,
    KEYWORD_PRINT,
    KEYWORD_IMPORT,
    
    PUNCTUATOR_LPAREN,
    PUNCTUATOR_RPAREN,
    PUNCTUATOR_LBRACE,
    PUNCTUATOR_RBRACE,
    PUNCTUATOR_LBRACKET,
    PUNCTUATOR_RBRACKET,
    PUNCTUATOR_SEMICOLON,
    PUNCTUATOR_COMMA,
    PUNCTUATOR_COLON,
    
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
    PUNCTUATOR_LESS_LESS,
    PUNCTUATOR_GREATER_GREATER,
    
    PUNCTUATOR_AND,
    PUNCTUATOR_OR,
    
    PUNCTUATOR_HASH,
    PUNCTUATOR_DOLLAR,
    PUNCTUATOR_AT,
    
    PUNCTUATOR_ARROW,
    PUNCTUATOR_FAT_ARROW,
    PUNCTUATOR_DOT_DOT_DOT,
    
    KEYWORD_NAME,
    KEYWORD_SYNTAX,
    KEYWORD_LOGIC,
    KEYWORD_ACTION,
    
    COMMENT,
    WHITESPACE
};

struct XfwToken {
    XfwTokenType type;
    std::string text;
    int line;
    int column;
    
    XfwToken(XfwTokenType t = XfwTokenType::END_OF_FILE, const std::string& txt = "", 
              int l = 1, int c = 1) 
        : type(t), text(txt), line(l), column(c) {}
    
    bool is(XfwTokenType t) const { return type == t; }
    
    bool isOneOf(XfwTokenType t1, XfwTokenType t2) const { return type == t1 || type == t2; }
    
    template<typename... Args>
    bool isOneOf(XfwTokenType t1, XfwTokenType t2, Args... args) const {
        return type == t1 || isOneOf(t2, args...);
    }
    
    std::string toString() const;
};

// xfw lexer: tokenizes .xfw library files (namespace xfawa)
class XfwLexer {
private:
    std::string source;
    size_t current_pos;
    int line;
    int column;
    std::vector<XfwToken> tokens;
    std::vector<std::string> errors;
    
    static const std::vector<std::pair<std::string, XfwTokenType>> keywords;
    static const std::vector<std::pair<std::string, XfwTokenType>> punctuators;
    
public:
    explicit XfwLexer(const std::string& source);
    
    std::vector<XfwToken> tokenize();
    
    bool hasErrors() const { return !errors.empty(); }
    const std::vector<std::string>& getErrors() const { return errors; }
    
private:
    bool isAtEnd();
    char peek(int offset = 0);
    char advance();
    void skipWhiteSpace();
    void skipComment();
    void addToken(XfwTokenType type, const std::string& text = "");
    void addError(const std::string& message);
    void lexIdentifier();
    void lexNumber();
    void lexString();
    void lexPunctuator();
    
    static bool isAlpha(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    }
    
    static bool isDigit(char c) {
        return c >= '0' && c <= '9';
    }
    
    static bool isAlphaNumeric(char c) {
        return isAlpha(c) || isDigit(c);
    }
};

// xfw parser
class XfwParser {
private:
    std::vector<XfwToken> tokens;
    size_t current;
    std::vector<std::string> errors;
    std::vector<XfwBlock> blocks;
    XfwMetaInfo metaInfo;
    
public:
    explicit XfwParser(const std::vector<XfwToken>& toks);
    
    bool parse();
    const std::vector<XfwBlock>& getBlocks() const { return blocks; }
    const XfwMetaInfo& getMetaInfo() const { return metaInfo; }
    
    bool hasErrors() const { return !errors.empty(); }
    const std::vector<std::string>& getErrors() const { return errors; }
    
private:
    const XfwToken& peek() const;
    const XfwToken& peek(int offset) const;
    XfwToken consume();
    bool consume(XfwTokenType type);
    bool isAtEnd() const;
    void advance();
    void addError(const std::string& message);
    
    bool parseBlock();
    bool parseMetaBlock();
    bool parseBlockContent(XfwBlock& block);
    bool parseFunction(XfwBlock& block);
    bool parseExportedFunction(XfwExportedFunction& func);
    
    std::string extractBlockContent();
};

// xfw library system
class XfwSystem {
private:
    std::vector<XfwBlock> loadedBlocks;
    std::vector<XfwExportedFunction> allExportedFunctions;
    std::vector<XfwExportedClass> allExportedClasses;
    std::unordered_set<std::string> allInternalFunctionNames;
    std::vector<std::string> errors;
    std::unordered_map<std::string, XfwExportedFunction> functionRegistry;  // Function registry
    std::unordered_map<std::string, XfwExportedClass> classRegistry;        // Class registry
    std::unordered_set<std::string> loadedLibraryNames;  // Loaded library names
    XfwMetaInfo globalMeta;

public:
    XfwSystem() {}

    // Load xfw library file
    bool loadLibrary(const std::string& libraryName);
    bool loadLibraryFromFile(const std::string& filePath);
    bool loadLibraryFromContent(const std::string& content);

    // Get exported functions
    const XfwExportedFunction* getFunction(const std::string& ns, const std::string& name) const;
    const XfwExportedFunction* getFunction(const std::string& fullName) const;

    // Check if function exists
    bool hasFunction(const std::string& ns, const std::string& name) const;
    bool hasFunction(const std::string& fullName) const;

    // Check if function has window code (helper only)
    bool hasWindowCode(const std::string& ns, const std::string& name) const;
    bool hasWindowCode(const std::string& fullName) const;

    // Get all exported functions
    const std::vector<XfwExportedFunction>& getExportedFunctions() const { return allExportedFunctions; }

    // Class support (xfw can export classes; .xf can only define classes inside window blocks)
    const XfwExportedClass* getClass(const std::string& name) const;
    bool hasClass(const std::string& name) const;
    const std::vector<XfwExportedClass>& getExportedClasses() const { return allExportedClasses; }

    // Get meta information
    const XfwMetaInfo& getMetaInfo() const { return globalMeta; }
    bool hasMetaInfo() const { return globalMeta.hasMeta; }

    // Error handling
    bool hasErrors() const { return !errors.empty(); }
    const std::vector<std::string>& getErrors() const { return errors; }

    // Clear
    void clear();

    // Check if loaded
    bool isLoaded(const std::string& libraryName) const;

private:
    void registerFunctions();
    void registerClasses();
    bool validateFunction(const XfwExportedFunction& func);
    std::string resolveLibraryPath(const std::string& libraryName);
};

}

#endif

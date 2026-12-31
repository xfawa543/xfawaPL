#include "xfawa_xfw.h"
#include <fstream>
#include <sstream>
#include <regex>

namespace xfawa {

const std::vector<std::pair<std::string, XfwTokenType>> XfwLexer::keywords = {
    {"fn", XfwTokenType::KEYWORD_FN},
    {"if", XfwTokenType::KEYWORD_IF},
    {"else", XfwTokenType::KEYWORD_ELSE},
    {"while", XfwTokenType::KEYWORD_WHILE},
    {"break", XfwTokenType::KEYWORD_BREAK},
    {"return", XfwTokenType::KEYWORD_RETURN},
    {"true", XfwTokenType::KEYWORD_TRUE},
    {"false", XfwTokenType::KEYWORD_FALSE},
    {"print", XfwTokenType::KEYWORD_PRINT},
    {"import", XfwTokenType::KEYWORD_IMPORT},
    {"name", XfwTokenType::KEYWORD_NAME},
    {"syntax", XfwTokenType::KEYWORD_SYNTAX},
    {"logic", XfwTokenType::KEYWORD_LOGIC},
    {"action", XfwTokenType::KEYWORD_ACTION}
};

const std::vector<std::pair<std::string, XfwTokenType>> XfwLexer::punctuators = {
    {"(", XfwTokenType::PUNCTUATOR_LPAREN},
    {")", XfwTokenType::PUNCTUATOR_RPAREN},
    {"{", XfwTokenType::PUNCTUATOR_LBRACE},
    {"}", XfwTokenType::PUNCTUATOR_RBRACE},
    {"[", XfwTokenType::PUNCTUATOR_LBRACKET},
    {"]", XfwTokenType::PUNCTUATOR_RBRACKET},
    {";", XfwTokenType::PUNCTUATOR_SEMICOLON},
    {",", XfwTokenType::PUNCTUATOR_COMMA},
    {":", XfwTokenType::PUNCTUATOR_COLON},
    {"+", XfwTokenType::PUNCTUATOR_PLUS},
    {"-", XfwTokenType::PUNCTUATOR_MINUS},
    {"*", XfwTokenType::PUNCTUATOR_STAR},
    {"/", XfwTokenType::PUNCTUATOR_SLASH},
    {"%", XfwTokenType::PUNCTUATOR_PERCENT},
    {"=", XfwTokenType::PUNCTUATOR_EQUAL},
    {"==", XfwTokenType::PUNCTUATOR_EQUAL_EQUAL},
    {"!", XfwTokenType::PUNCTUATOR_EXCLAIM},
    {"!=", XfwTokenType::PUNCTUATOR_EXCLAIM_EQUAL},
    {"<", XfwTokenType::PUNCTUATOR_LESS},
    {"<=", XfwTokenType::PUNCTUATOR_LESS_EQUAL},
    {">", XfwTokenType::PUNCTUATOR_GREATER},
    {">=", XfwTokenType::PUNCTUATOR_GREATER_EQUAL},
    {"<<", XfwTokenType::PUNCTUATOR_LESS_LESS},
    {">>", XfwTokenType::PUNCTUATOR_GREATER_GREATER},
    {"&&", XfwTokenType::PUNCTUATOR_AND},
    {"||", XfwTokenType::PUNCTUATOR_OR},
    {"#", XfwTokenType::PUNCTUATOR_HASH},
    {"$", XfwTokenType::PUNCTUATOR_DOLLAR},
    {"@", XfwTokenType::PUNCTUATOR_AT},
    {"=>", XfwTokenType::PUNCTUATOR_ARROW},
    {"->", XfwTokenType::PUNCTUATOR_FAT_ARROW},
    {"...", XfwTokenType::PUNCTUATOR_DOT_DOT_DOT}
};

std::string XfwToken::toString() const {
    std::string typeStr;
    switch (type) {
        case XfwTokenType::END_OF_FILE: typeStr = "EOF"; break;
        case XfwTokenType::IDENTIFIER: typeStr = "identifier"; break;
        case XfwTokenType::NUMBER_LITERAL: typeStr = "number"; break;
        case XfwTokenType::STRING_LITERAL: typeStr = "string"; break;
        case XfwTokenType::KEYWORD_FN: typeStr = "fn"; break;
        case XfwTokenType::KEYWORD_IF: typeStr = "if"; break;
        case XfwTokenType::KEYWORD_ELSE: typeStr = "else"; break;
        case XfwTokenType::KEYWORD_WHILE: typeStr = "while"; break;
        case XfwTokenType::KEYWORD_BREAK: typeStr = "break"; break;
        case XfwTokenType::KEYWORD_RETURN: typeStr = "return"; break;
        case XfwTokenType::KEYWORD_TRUE: typeStr = "true"; break;
        case XfwTokenType::KEYWORD_FALSE: typeStr = "false"; break;
        case XfwTokenType::KEYWORD_PRINT: typeStr = "print"; break;
        case XfwTokenType::KEYWORD_IMPORT: typeStr = "import"; break;
        case XfwTokenType::KEYWORD_NAME: typeStr = "name"; break;
        case XfwTokenType::KEYWORD_SYNTAX: typeStr = "syntax"; break;
        case XfwTokenType::KEYWORD_LOGIC: typeStr = "logic"; break;
        case XfwTokenType::KEYWORD_ACTION: typeStr = "action"; break;
        case XfwTokenType::PUNCTUATOR_LPAREN: typeStr = "("; break;
        case XfwTokenType::PUNCTUATOR_RPAREN: typeStr = ")"; break;
        case XfwTokenType::PUNCTUATOR_LBRACE: typeStr = "{"; break;
        case XfwTokenType::PUNCTUATOR_RBRACE: typeStr = "}"; break;
        case XfwTokenType::PUNCTUATOR_LBRACKET: typeStr = "["; break;
        case XfwTokenType::PUNCTUATOR_RBRACKET: typeStr = "]"; break;
        case XfwTokenType::PUNCTUATOR_SEMICOLON: typeStr = ";"; break;
        case XfwTokenType::PUNCTUATOR_COMMA: typeStr = ","; break;
        case XfwTokenType::PUNCTUATOR_COLON: typeStr = ":"; break;
        case XfwTokenType::PUNCTUATOR_PLUS: typeStr = "+"; break;
        case XfwTokenType::PUNCTUATOR_MINUS: typeStr = "-"; break;
        case XfwTokenType::PUNCTUATOR_STAR: typeStr = "*"; break;
        case XfwTokenType::PUNCTUATOR_SLASH: typeStr = "/"; break;
        case XfwTokenType::PUNCTUATOR_PERCENT: typeStr = "%"; break;
        case XfwTokenType::PUNCTUATOR_EQUAL: typeStr = "="; break;
        case XfwTokenType::PUNCTUATOR_EQUAL_EQUAL: typeStr = "=="; break;
        case XfwTokenType::PUNCTUATOR_EXCLAIM: typeStr = "!"; break;
        case XfwTokenType::PUNCTUATOR_EXCLAIM_EQUAL: typeStr = "!="; break;
        case XfwTokenType::PUNCTUATOR_LESS: typeStr = "<"; break;
        case XfwTokenType::PUNCTUATOR_LESS_EQUAL: typeStr = "<="; break;
        case XfwTokenType::PUNCTUATOR_GREATER: typeStr = ">"; break;
        case XfwTokenType::PUNCTUATOR_GREATER_EQUAL: typeStr = ">="; break;
        case XfwTokenType::PUNCTUATOR_LESS_LESS: typeStr = "<<"; break;
        case XfwTokenType::PUNCTUATOR_GREATER_GREATER: typeStr = ">>"; break;
        case XfwTokenType::PUNCTUATOR_AND: typeStr = "&&"; break;
        case XfwTokenType::PUNCTUATOR_OR: typeStr = "||"; break;
        case XfwTokenType::PUNCTUATOR_HASH: typeStr = "#"; break;
        case XfwTokenType::PUNCTUATOR_DOLLAR: typeStr = "$"; break;
        case XfwTokenType::PUNCTUATOR_AT: typeStr = "@"; break;
        case XfwTokenType::PUNCTUATOR_ARROW: typeStr = "=>"; break;
        case XfwTokenType::PUNCTUATOR_FAT_ARROW: typeStr = "->"; break;
        case XfwTokenType::PUNCTUATOR_DOT_DOT_DOT: typeStr = "..."; break;
        default: typeStr = "unknown"; break;
    }
    return typeStr + " '" + text + "' (" + std::to_string(line) + ":" + std::to_string(column) + ")";
}

XfwLexer::XfwLexer(const std::string& source) 
    : source(source), current_pos(0), line(1), column(1) {}

bool XfwLexer::isAtEnd() {
    return current_pos >= source.length();
}

char XfwLexer::peek(int offset) {
    size_t pos = current_pos + offset;
    if (pos >= source.length()) return '\0';
    return source[pos];
}

char XfwLexer::advance() {
    char c = source[current_pos];
    current_pos++;
    column++;
    if (c == '\n') {
        line++;
        column = 1;
    }
    return c;
}

void XfwLexer::skipWhiteSpace() {
    while (!isAtEnd()) {
        char c = peek();
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') {
            advance();
        } else if (c == '\\' && peek(1) == '\n') {
            advance();
            advance();
        } else {
            return;
        }
    }
}

void XfwLexer::skipComment() {
    if (peek() == '/' && peek(1) == '/') {
        while (!isAtEnd() && peek() != '\n') {
            advance();
        }
    } else if (peek() == '/' && peek(1) == '*') {
        advance();
        advance();
        while (!isAtEnd()) {
            if (peek() == '*' && peek(1) == '/') {
                advance();
                advance();
                break;
            } else {
                advance();
            }
        }
    }
}

void XfwLexer::addToken(XfwTokenType type, const std::string& text) {
    tokens.push_back(XfwToken(type, text, line, column));
}

void XfwLexer::addError(const std::string& message) {
    errors.push_back(message + " at line " + std::to_string(line) + ", column " + std::to_string(column));
}

void XfwLexer::lexIdentifier() {
    std::string text;
    while (!isAtEnd() && (isAlphaNumeric(peek()) || peek() == '_')) {
        text += advance();
    }
    
    auto it = std::find_if(keywords.begin(), keywords.end(), 
        [&text](const std::pair<std::string, XfwTokenType>& pair) { 
            return pair.first == text; 
        });
    
    if (it != keywords.end()) {
        addToken(it->second, text);
    } else {
        addToken(XfwTokenType::IDENTIFIER, text);
    }
}

void XfwLexer::lexNumber() {
    std::string text;
    while (!isAtEnd() && std::isdigit(peek())) {
        text += advance();
    }
    if (peek() == '.' && std::isdigit(peek(1))) {
        text += advance();
        while (!isAtEnd() && std::isdigit(peek())) {
            text += advance();
        }
        if (peek() == '.' && std::isdigit(peek(1))) {
            text += advance();
            while (!isAtEnd() && std::isdigit(peek())) {
                text += advance();
            }
        }
    }
    addToken(XfwTokenType::NUMBER_LITERAL, text);
}

void XfwLexer::lexString() {
    std::string text;
    advance();
    while (!isAtEnd() && peek() != '"') {
        if (peek() == '\\') {
            text += advance();
            if (!isAtEnd()) {
                text += advance();
            }
        } else {
            text += advance();
        }
    }
    if (!isAtEnd()) {
        advance();
    }
    addToken(XfwTokenType::STRING_LITERAL, text);
}

void XfwLexer::lexPunctuator() {
    std::string text;
    
    for (int len = 3; len >= 1; len--) {
        text.clear();
        for (int i = 0; i < len && !isAtEnd(); i++) {
            text += peek(i);
        }
        
        auto it = std::find_if(punctuators.begin(), punctuators.end(), 
            [&text](const std::pair<std::string, XfwTokenType>& pair) { 
                return pair.first == text; 
            });
        
        if (it != punctuators.end()) {
            for (int i = 0; i < len; i++) {
                advance();
            }
            addToken(it->second, text);
            return;
        }
    }
    
    addError("Unexpected punctuator: " + std::string(1, peek()));
    advance();
}

std::vector<XfwToken> XfwLexer::tokenize() {
    tokens.clear();
    errors.clear();
    current_pos = 0;
    line = 1;
    column = 1;
    
    while (!isAtEnd()) {
        skipWhiteSpace();
        if (isAtEnd()) break;
        
        char c = peek();
        
        if (c == '/' && (peek(1) == '/' || peek(1) == '*')) {
            skipComment();
            continue;
        }
        
        if (isAlpha(c)) {
            lexIdentifier();
        } else if (isDigit(c)) {
            lexNumber();
        } else if (c == '"') {
            lexString();
        } else {
            lexPunctuator();
        }
    }
    
    tokens.push_back(XfwToken(XfwTokenType::END_OF_FILE, "", line, column));
    
    return tokens;
}

// XfwParser implementation
XfwParser::XfwParser(const std::vector<XfwToken>& toks) 
    : tokens(toks), current(0) {
}

bool XfwParser::parse() {
    // Basic implementation - just return true for now
    return true;
}

const XfwToken& XfwParser::peek() const {
    static XfwToken dummy;
    if (current >= tokens.size()) return dummy;
    return tokens[current];
}

const XfwToken& XfwParser::peek(int offset) const {
    static XfwToken dummy;
    if (current + offset >= tokens.size()) return dummy;
    return tokens[current + offset];
}

XfwToken XfwParser::consume() {
    return tokens[current++];
}

bool XfwParser::consume(XfwTokenType type) {
    if (peek().type == type) {
        advance();
        return true;
    }
    return false;
}

bool XfwParser::isAtEnd() const {
    return current >= tokens.size();
}

void XfwParser::advance() {
    if (!isAtEnd()) current++;
}

void XfwParser::addError(const std::string& message) {
    errors.push_back(message);
}

bool XfwParser::parseBlock() {
    return true;
}

bool XfwParser::parseMetaBlock() {
    return true;
}

bool XfwParser::parseBlockContent(XfwBlock& block) {
    return true;
}

bool XfwParser::parseFunction(XfwBlock& block) {
    return true;
}

bool XfwParser::parseExportedFunction(XfwExportedFunction& func) {
    return true;
}

std::string XfwParser::extractBlockContent() {
    return "";
}

// XfwSystem implementation
bool XfwSystem::loadLibrary(const std::string& libraryName) {
    std::string filePath = resolveLibraryPath(libraryName);
    return loadLibraryFromFile(filePath);
}

bool XfwSystem::loadLibraryFromFile(const std::string& filePath) {
    std::ifstream file(filePath);
    if (!file.is_open()) {
        errors.push_back("Cannot open xfw library file: " + filePath);
        return false;
    }
    
    std::stringstream buffer;
    buffer << file.rdbuf();
    std::string content = buffer.str();
    file.close();
    
    return loadLibraryFromContent(content);
}

bool XfwSystem::loadLibraryFromContent(const std::string& content) {
    // Parse xfw library content
    XfwLexer lexer(content);
    std::vector<XfwToken> tokens = lexer.tokenize();
    
    // Extract library name from #[meta] block
    std::regex libNameRegex("library:\\s*([\\w_]+)");
    std::smatch match;
    if (std::regex_search(content, match, libNameRegex)) {
        globalMeta.setLibraryName(match[1].str());
    }
    
    // Parse exported functions with namespace:fn pattern
    std::regex funcRegex("fn\\s+([\\w_]+):([\\w_]+)\\s*\\(([^)]*)\\)\\s*\\{");
    std::sregex_iterator it(content.begin(), content.end(), funcRegex);
    std::sregex_iterator end;
    
    while (it != end) {
        XfwExportedFunction func;
        func.ns = (*it)[1].str();
        func.name = (*it)[2].str();
        func.libraryName = globalMeta.libraryName;
        func.isInternal = false;  // Has namespace, not internal
        
        // Parse parameters: "int x" / "double[] ds" / "auto v" — types are
        // mandatory since the old untyped form was removed (B-ABI).
        std::string params = (*it)[3].str();
        if (!params.empty()) {
            std::regex paramRegex(R"(\s*(?:(int|long|float|double|bool|string|auto)\s+)?([A-Za-z_]\w*)\s*)");
            std::sregex_iterator pit(params.begin(), params.end(), paramRegex);
            std::sregex_iterator pend;
            bool sawAny = false;
            while (pit != pend) {
                sawAny = true;
                std::string typeName = (*pit)[1].str();
                std::string paramName = (*pit)[2].str();
                if (typeName.empty()) {
                    errors.push_back("xfw library '" + func.libraryName + "': parameter '" + paramName +
                                     "' of function '" + func.name + "' must declare a type (e.g. 'int " + paramName + "')");
                } else {
                    func.params.push_back(typeName + " " + paramName);
                }
                ++pit;
            }
            if (!sawAny) {
                // Only whitespace/commas — treat as zero-parameter function.
            }
        }
        
        // Extract function body to check for window code
        size_t funcStart = (*it).position() + (*it).length();
        size_t braceCount = 1;
        size_t funcEnd = funcStart;
        while (funcEnd < content.size() && braceCount > 0) {
            if (content[funcEnd] == '{') braceCount++;
            else if (content[funcEnd] == '}') braceCount--;
            funcEnd++;
        }
        func.body = content.substr(funcStart, funcEnd - funcStart - 1);
        
        // Check for window-related code
        std::regex windowRegex("window\\s*\\{|button\\s*\\{|text\\s*\\{|box\\s*\\{|input\\s*\\{");
        func.hasWindowCode = std::regex_search(func.body, windowRegex);
        
        // Register function
        if (validateFunction(func)) {
            allExportedFunctions.push_back(func);
        }
        
        ++it;
    }
    
    // Parse internal functions (without namespace)
    std::regex internalFuncRegex("fn\\s+([\\w_]+)\\s*\\(([^)]*)\\)\\s*\\{");
    std::sregex_iterator iit(content.begin(), content.end(), internalFuncRegex);
    
    while (iit != end) {
        std::string funcName = (*iit)[1].str();
        
        // Skip if this function has a namespace (already processed)
        std::string potentialNsFunc = "fn\\s+[\\w_]+:" + funcName + "\\s*\\(";
        if (std::regex_search(content, std::regex(potentialNsFunc))) {
            ++iit;
            continue;
        }
        
        XfwExportedFunction func;
        func.ns = "";  // No namespace
        func.name = funcName;
        func.libraryName = globalMeta.libraryName;
        func.isInternal = true;  // Internal function
        
        // Parse parameters
        std::string params = (*iit)[2].str();
        if (!params.empty()) {
            std::regex paramRegex("([\\w_]+)");
            std::sregex_iterator pit(params.begin(), params.end(), paramRegex);
            std::sregex_iterator pend;
            while (pit != pend) {
                func.params.push_back((*pit)[1].str());
                ++pit;
            }
        }
        
        // Extract function body to check for window code
        size_t funcStart = (*iit).position() + (*iit).length();
        size_t braceCount = 1;
        size_t funcEnd = funcStart;
        while (funcEnd < content.size() && braceCount > 0) {
            if (content[funcEnd] == '{') braceCount++;
            else if (content[funcEnd] == '}') braceCount--;
            funcEnd++;
        }
        func.body = content.substr(funcStart, funcEnd - funcStart - 1);
        
        // Check for window-related code
        std::regex windowRegex("window\\s*\\{|button\\s*\\{|text\\s*\\{|box\\s*\\{|input\\s*\\{");
        func.hasWindowCode = std::regex_search(func.body, windowRegex);
        
        // Register function
        if (validateFunction(func)) {
            allExportedFunctions.push_back(func);
        }
        
        ++iit;
    }
    
    // Register all functions
    registerFunctions();

    // Parse exported class declarations (xfw can define top-level classes)
    // Pattern: class ClassName { ... } - extract class name and full body
    std::regex classRegex("class\\s+([\\w_]+)\\s*\\{");
    std::sregex_iterator cit(content.begin(), content.end(), classRegex);

    while (cit != end) {
        XfwExportedClass cls;
        cls.name = (*cit)[1].str();
        cls.libraryName = globalMeta.libraryName;
        cls.line = 0;

        // Extract class body by counting braces
        size_t classStart = (*cit).position() + (*cit).length();
        size_t braceCount = 1;
        size_t classEnd = classStart;
        while (classEnd < content.size() && braceCount > 0) {
            if (content[classEnd] == '{') braceCount++;
            else if (content[classEnd] == '}') braceCount--;
            classEnd++;
        }
        cls.body = content.substr(classStart, classEnd - classStart - 1);

        allExportedClasses.push_back(cls);
        ++cit;
    }

    registerClasses();

    // Success if we have at least one function or class
    return !(allExportedFunctions.empty() && allExportedClasses.empty());
}

const XfwExportedClass* XfwSystem::getClass(const std::string& name) const {
    auto it = classRegistry.find(name);
    if (it != classRegistry.end()) {
        return &(it->second);
    }
    return nullptr;
}

bool XfwSystem::hasClass(const std::string& name) const {
    return classRegistry.find(name) != classRegistry.end();
}

void XfwSystem::registerClasses() {
    for (const auto& cls : allExportedClasses) {
        classRegistry[cls.name] = cls;
        if (!cls.libraryName.empty()) {
            std::string libClsName = cls.libraryName + "." + cls.name;
            classRegistry[libClsName] = cls;
        }
    }
}

const XfwExportedFunction* XfwSystem::getFunction(const std::string& ns, const std::string& name) const {
    std::string fullName = ns + ":" + name;
    return getFunction(fullName);
}

const XfwExportedFunction* XfwSystem::getFunction(const std::string& fullName) const {
    auto it = functionRegistry.find(fullName);
    if (it != functionRegistry.end()) {
        return &(it->second);
    }
    return nullptr;
}

bool XfwSystem::hasFunction(const std::string& ns, const std::string& name) const {
    return getFunction(ns, name) != nullptr;
}

bool XfwSystem::hasFunction(const std::string& fullName) const {
    return getFunction(fullName) != nullptr;
}

bool XfwSystem::hasWindowCode(const std::string& ns, const std::string& name) const {
    const XfwExportedFunction* func = getFunction(ns, name);
    return func ? func->hasWindowCode : false;
}

bool XfwSystem::hasWindowCode(const std::string& fullName) const {
    const XfwExportedFunction* func = getFunction(fullName);
    return func ? func->hasWindowCode : false;
}

void XfwSystem::clear() {
    loadedBlocks.clear();
    allExportedFunctions.clear();
    allExportedClasses.clear();
    allInternalFunctionNames.clear();
    errors.clear();
    functionRegistry.clear();
    classRegistry.clear();
    loadedLibraryNames.clear();
    globalMeta = XfwMetaInfo();
}

bool XfwSystem::isLoaded(const std::string& libraryName) const {
    return loadedLibraryNames.find(libraryName) != loadedLibraryNames.end();
}

void XfwSystem::registerFunctions() {
    for (const auto& func : allExportedFunctions) {
        // Register with namespace if available
        if (!func.ns.empty()) {
            std::string fullName = func.ns + ":" + func.name;
            functionRegistry[fullName] = func;
        }
        
        // Also register by name only (for internal functions and convenience)
        functionRegistry[func.name] = func;
        
        // Register by library.function format
        if (!func.libraryName.empty()) {
            std::string libFuncName = func.libraryName + "." + func.name;
            functionRegistry[libFuncName] = func;
        }
    }
}

bool XfwSystem::validateFunction(const XfwExportedFunction& func) {
    if (func.name.empty()) {
        errors.push_back("Function name cannot be empty");
        return false;
    }
    return true;
}

std::string XfwSystem::resolveLibraryPath(const std::string& libraryName) {
    // Try current directory first
    if (std::filesystem::exists(libraryName)) {
        return libraryName;
    }
    
    // Try libs directory
    std::string libsPath = "libs/" + libraryName;
    if (std::filesystem::exists(libsPath)) {
        return libsPath;
    }
    
    // Return as-is if not found
    return libraryName;
}

}

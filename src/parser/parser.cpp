#include "xfawa_parser.h"
#include <sstream>
#include <algorithm>

namespace xfawa {

namespace {

// `+=` / `-=` / `*=` / `/=` → the matching binary op; false otherwise.
bool compoundOpToken(TokenType type, BinaryOpType& out) {
    switch (type) {
        case TokenType::PUNCTUATOR_PLUS_ASSIGN: out = BinaryOpType::ADD; return true;
        case TokenType::PUNCTUATOR_MINUS_ASSIGN: out = BinaryOpType::SUB; return true;
        case TokenType::PUNCTUATOR_STAR_ASSIGN: out = BinaryOpType::MUL; return true;
        case TokenType::PUNCTUATOR_SLASH_ASSIGN: out = BinaryOpType::DIV; return true;
        default: return false;
    }
}

bool isKeywordLikeNameToken(TokenType type) {
    switch (type) {
        case TokenType::IDENTIFIER:
        case TokenType::KEYWORD_FN:
        case TokenType::KEYWORD_IF:
        case TokenType::KEYWORD_ELSE:
        case TokenType::KEYWORD_WHILE:
        case TokenType::KEYWORD_BREAK:
        case TokenType::KEYWORD_RETURN:
        case TokenType::KEYWORD_TRUE:
        case TokenType::KEYWORD_FALSE:
        case TokenType::KEYWORD_PRINT:
        case TokenType::KEYWORD_IMPORT:
        case TokenType::KEYWORD_PERCENT_IMPORT:
        case TokenType::KEYWORD_INT:
        case TokenType::KEYWORD_LONG:
        case TokenType::KEYWORD_FLOAT:
        case TokenType::KEYWORD_DOUBLE:
        case TokenType::KEYWORD_AUTO:
        case TokenType::KEYWORD_BOOL:
        case TokenType::KEYWORD_STRING:
        case TokenType::KEYWORD_FOR:
        case TokenType::KEYWORD_WINDOW:
            return true;
        default:
            return false;
    }
}

}

Parser::Parser(const std::vector<Token>& toks) : tokens(toks), current(0) {}

const Token& Parser::peek() const {
    if (current < tokens.size()) {
        return tokens[current];
    }
    return tokens.back();
}

const Token& Parser::peek(int offset) const {
    size_t pos = current + offset;
    if (pos < tokens.size()) {
        return tokens[pos];
    }
    return tokens.back();
}

Token Parser::consume() {
    if (current < tokens.size()) {
        return tokens[current++];
    }
    return tokens.back();
}

bool Parser::consume(TokenType type) {
    if (peek().is(type)) {
        current++;
        return true;
    }
    return false;
}

bool Parser::isAtEnd() const {
    return peek().is(TokenType::END_OF_FILE);
}

void Parser::advance() {
    if (current < tokens.size()) {
        current++;
    }
}

void Parser::addError(const std::string& message) {
    errors.push_back(message + " at line " + std::to_string(peek().location.line));
}

void Parser::addWarning(const std::string& message) {
    warnings.push_back(message + " at line " + std::to_string(peek().location.line));
}

bool Parser::isVariableDeclared(const std::string& name) const {
    return declaredVariables.find(name) != declaredVariables.end();
}

void Parser::declareVariable(const std::string& name) {
    declaredVariables.insert(name);
}

std::unique_ptr<Program> Parser::parseProgram() {
    auto program = std::make_unique<Program>();
    
    while (!isAtEnd() && !peek().is(TokenType::END_OF_FILE)) {
        if (peek().is(TokenType::KEYWORD_IMPORT) || peek().is(TokenType::KEYWORD_PERCENT_IMPORT)) {
            auto imp = parseImportStatement();
            if (imp) {
                program->addImport(std::move(imp));
            } else {
                break;
            }
        } else if (peek().is(TokenType::PUNCTUATOR_HASH)) {
            // Check if this is "#ffi ..." or a module "#name {...}".
            // We need to peek ahead: if the token after '#' is KEYWORD_FFI,
            // it's an FFI block; otherwise it's a module.
            if (current + 1 < tokens.size() && tokens[current + 1].is(TokenType::KEYWORD_FFI)) {
                advance(); // consume '#'
                FFIBlock block = parseFFIBlock();
                program->addFFIBlock(std::move(block));
            } else {
                auto mod = parseModule();
                if (mod) {
                    program->addModule(std::move(mod));
                } else {
                    break;
                }
            }
        } else if (peek().is(TokenType::COLOR_LITERAL)) {
            auto mod = parseModule();
            if (mod) {
                program->addModule(std::move(mod));
            } else {
                break;
            }
        } else {
            addError("Expected import, ffi block, or module definition");
            break;
        }
    }
    
    return program;
}

// Parse a type name in an FFI declaration context.
// Accepts: int, long, float, double, bool, string, ptr, fnptr
// Also accepts arrays (int[], float[], etc.) — these map to PTR when used
// in FFI parameter position (array decay).
VarType Parser::parseFFIType() {
    Token tok = peek();
    advance();
    
    switch (tok.type) {
        case TokenType::KEYWORD_INT:    return VarType::INT;
        case TokenType::KEYWORD_LONG:   return VarType::LONG;
        case TokenType::KEYWORD_FLOAT:  return VarType::FLOAT;
        case TokenType::KEYWORD_DOUBLE: return VarType::DOUBLE;
        case TokenType::KEYWORD_BOOL:   return VarType::BOOL;
        case TokenType::KEYWORD_STRING: return VarType::STRING;
        case TokenType::KEYWORD_PTR:    return VarType::PTR;
        case TokenType::KEYWORD_FNPTR:  return VarType::FNPTR;
        default:
            addError("Unknown FFI type: '" + tok.text + "' at " + tok.location.toString());
            return VarType::UNKNOWN;
    }
}

// Parse an FFI block: `ffi <library_name> { fn <name>(<params>) -> <ret> ... }`
// Called after the '#' has been consumed and we're looking at KEYWORD_FFI.
// Grammar:
//   ffi_block ::= "ffi" IDENTIFIER "{" ffi_decl* "}"
//   ffi_decl  ::= "fn" IDENTIFIER "(" params? ")" ["->" type]
//   params    ::= param ("," param)* ["," "..."]
//              | "..."
//   param     ::= IDENTIFIER ":" type
FFIBlock Parser::parseFFIBlock() {
    SourceLocation loc = peek().location;
    
    // We should be at KEYWORD_FFI (the '#' was already consumed by the caller).
    if (!consume(TokenType::KEYWORD_FFI)) {
        addError("Expected 'ffi' keyword");
        return FFIBlock("error", loc);
    }
    
    // Parse the library name (e.g. "libc", "user32").
    if (!peek().is(TokenType::IDENTIFIER)) {
        addError("Expected library name after 'ffi'");
        return FFIBlock("error", loc);
    }
    std::string libName = peek().text;
    advance();
    
    FFIBlock block(libName, loc);
    
    // Parse '{ ... }' containing function declarations.
    if (!consume(TokenType::PUNCTUATOR_LBRACE)) {
        addError("Expected '{' after ffi library name");
        return block;
    }
    
    while (!peek().is(TokenType::PUNCTUATOR_RBRACE) && !isAtEnd()) {
        if (!peek().is(TokenType::KEYWORD_FN)) {
            addError("Expected 'fn' inside ffi block, got '" + peek().text + "'");
            break;
        }
        advance(); // consume 'fn'
        
        // Parse function name.
        if (!peek().is(TokenType::IDENTIFIER)) {
            addError("Expected function name inside ffi block");
            break;
        }
        std::string fnName = peek().text;
        advance();
        
        FFIDeclaration decl(fnName, loc);
        
        // Parse '('
        if (!consume(TokenType::PUNCTUATOR_LPAREN)) {
            addError("Expected '(' after ffi function name '" + fnName + "'");
            break;
        }
        
        // Parse parameters (or just '...' for variadic-only).
        if (!peek().is(TokenType::PUNCTUATOR_RPAREN)) {
            while (true) {
                if (peek().is(TokenType::PUNCTUATOR_DOT_DOT_DOT)) {
                    // C variadic: '...' at the end.
                    advance();
                    decl.isVariadic = true;
                    break;
                }
                
                // Parse parameter: name ':' type
                if (!peek().is(TokenType::IDENTIFIER)) {
                    addError("Expected parameter name in ffi function '" + fnName + "'");
                    break;
                }
                std::string paramName = peek().text;
                advance();
                
                if (!consume(TokenType::PUNCTUATOR_COLON)) {
                    addError("Expected ':' after ffi parameter name '" + paramName + "'");
                    break;
                }
                
                VarType paramType = parseFFIType();
                decl.params.push_back(FFIParam(paramName, paramType));
                
                if (peek().is(TokenType::PUNCTUATOR_COMMA)) {
                    advance();
                    continue;
                }
                break;
            }
        }
        
        // Parse ')'
        if (!consume(TokenType::PUNCTUATOR_RPAREN)) {
            addError("Expected ')' after ffi function parameters");
            break;
        }
        
        // Parse optional return type: '-> type' or '-> void'
        if (peek().is(TokenType::PUNCTUATOR_ARROW)) {
            advance();
            if (peek().is(TokenType::IDENTIFIER) && peek().text == "void") {
                advance();  // consume 'void' — without this the token stays
                            // and the decl loop misfires on it.
                decl.returnType = VarType::UNKNOWN; // UNKNOWN = void in this context
            } else {
                decl.returnType = parseFFIType();
            }
        }
        // No '->' means the function returns nothing (void).
        if (decl.returnType == VarType::UNKNOWN && !peek().is(TokenType::PUNCTUATOR_ARROW)) {
            decl.returnType = VarType::UNKNOWN; // Already UNKNOWN, which means void here
        }
        
        block.declarations.push_back(std::move(decl));
    }
    
    // Parse '}'
    consume(TokenType::PUNCTUATOR_RBRACE);
    
    return block;
}

std::unique_ptr<Module> Parser::parseModule() {
    SourceLocation loc = peek().location;
    
    std::string name;
    if (peek().is(TokenType::COLOR_LITERAL)) {
        // '#' + hex was merged into a color token by the lexer
        // (module names that are exactly 3 or 6 hex digits, e.g. '#fac').
        name = peek().text;
        advance();
    } else {
        if (!consume(TokenType::PUNCTUATOR_HASH)) {
            return nullptr;
        }
        if (!isKeywordLikeNameToken(peek().type)) {
            addError("Expected module name after '#'");
            return nullptr;
        }
        advance();
        name = peek(-1).text;
    }
    
    if (!consume(TokenType::PUNCTUATOR_LBRACE)) {
        addError("Expected '{' after module name");
        return nullptr;
    }
    
    std::vector<std::unique_ptr<Function>> functions;
    std::vector<std::unique_ptr<ImportStatement>> imports;
    // Note: class declarations are NOT allowed at module level in .xf files.
    // They can only be defined inside `window` blocks (per yfsj spec).
    // Only .xfw library files can define class declarations at top level.
    while (!isAtEnd() && !peek().is(TokenType::PUNCTUATOR_RBRACE)) {
        // Support import statements inside module
        if (peek().is(TokenType::KEYWORD_IMPORT) || peek().is(TokenType::KEYWORD_PERCENT_IMPORT)) {
            auto imp = parseImportStatement();
            if (imp) {
                imports.push_back(std::move(imp));
            } else {
                addError("Failed to parse import in module '" + name + "'");
                return nullptr;
            }
        } else if (peek().is(TokenType::KEYWORD_CLASS)) {
            // class declarations are not allowed at module level in .xf files
            addError("class declarations must be inside 'window' blocks in .xf files (only .xfw libraries allow top-level class)");
            return nullptr;
        } else {
            auto func = parseFunction();
            if (func) {
                // Alpha17: Set block name for the function
                if (func->ns.empty()) {
                    func->blockName = name;
                }
                functions.push_back(std::move(func));
            } else {
                addError("Failed to parse function in module '" + name + "' at token: " + peek().toString());
                return nullptr;
            }
        }
    }

    if (!consume(TokenType::PUNCTUATOR_RBRACE)) {
        addError("Expected '}' to close module");
        return nullptr;
    }

    auto module = std::make_unique<Module>(name, std::move(functions), loc);
    module->imports = std::move(imports);
    return module;
}

std::unique_ptr<WindowStatement> Parser::parseWindowStatement() {
    SourceLocation loc = peek().location;

    if (!consume(TokenType::KEYWORD_WINDOW)) {
        return nullptr;
    }

    if (!consume(TokenType::PUNCTUATOR_LBRACE)) {
        addError("Expected '{' after 'window'");
        return nullptr;
    }

    auto windowDecl = std::make_unique<WindowStatement>(loc);

    while (!isAtEnd() && !peek().is(TokenType::PUNCTUATOR_RBRACE)) {
        if (peek().is(TokenType::IDENTIFIER) && peek().text == "button" && peek(1).is(TokenType::PUNCTUATOR_LBRACE)) {
            auto button = parseButtonStatement();
            if (!button) {
                return nullptr;
            }
            windowDecl->buttons.push_back(std::move(button));
            continue;
        }
        if (peek().is(TokenType::IDENTIFIER) && peek().text == "text" && peek(1).is(TokenType::PUNCTUATOR_LBRACE)) {
            auto textItem = parseTextStatement();
            if (!textItem) {
                return nullptr;
            }
            windowDecl->texts.push_back(std::move(textItem));
            continue;
        }
        if (peek().is(TokenType::IDENTIFIER) && peek().text == "box" && peek(1).is(TokenType::PUNCTUATOR_LBRACE)) {
            auto boxItem = parseBoxStatement();
            if (!boxItem) {
                return nullptr;
            }
            windowDecl->boxes.push_back(std::move(boxItem));
            continue;
        }
        if (peek().is(TokenType::KEYWORD_INPUT) && peek(1).is(TokenType::PUNCTUATOR_LBRACE)) {
            auto inputItem = parseInputStatement();
            if (!inputItem) {
                return nullptr;
            }
            windowDecl->inputs.push_back(std::move(inputItem));
            continue;
        }
        if (peek().is(TokenType::KEYWORD_CLASS)) {
            auto classDecl = parseClassDeclarationStatement();
            if (!classDecl) {
                return nullptr;
            }
            windowDecl->classes.push_back(std::move(classDecl));
            continue;
        }
        if (peek().is(TokenType::KEYWORD_LOOP)) {
            auto loopStmt = parseLoopStatement();
            if (!loopStmt) {
                return nullptr;
            }
            windowDecl->loops.push_back(std::move(loopStmt));
            continue;
        }

        if (!consume(TokenType::IDENTIFIER)) {
            addError("Expected window property name, button block, text block, box block, input block, or class declaration");
            return nullptr;
        }

        std::string propertyName = peek(-1).text;
        if (!consume(TokenType::PUNCTUATOR_COLON)) {
            addError("Expected ':' after window property '" + propertyName + "'");
            return nullptr;
        }

        if (propertyName == "width") {
            if (!consume(TokenType::NUMBER_LITERAL)) {
                addError("Expected integer literal for window width");
                return nullptr;
            }
            windowDecl->width = std::stoi(peek(-1).text);
        } else if (propertyName == "height" || propertyName == "high") {
            if (!consume(TokenType::NUMBER_LITERAL)) {
                addError("Expected integer literal for window height");
                return nullptr;
            }
            windowDecl->height = std::stoi(peek(-1).text);
        } else if (propertyName == "title") {
            if (consume(TokenType::STRING_LITERAL)) {
                windowDecl->title = peek(-1).text;
            } else if (consume(TokenType::IDENTIFIER)) {
                windowDecl->title = peek(-1).text;
            } else {
                addError("Expected string or identifier for window title");
                return nullptr;
            }
        } else if (propertyName == "color") {
            if (consume(TokenType::IDENTIFIER) || consume(TokenType::STRING_LITERAL)) {
                windowDecl->color = peek(-1).text;
            } else {
                addError("Expected color name for window color");
                return nullptr;
            }
        } else if (propertyName == "style") {
            if (consume(TokenType::STRING_LITERAL) || consume(TokenType::IDENTIFIER)) {
                windowDecl->style = peek(-1).text;
            } else {
                addError("Expected string or identifier for window style");
                return nullptr;
            }
        } else {
            addError("Unknown window property: " + propertyName);
            return nullptr;
        }
    }

    if (!consume(TokenType::PUNCTUATOR_RBRACE)) {
        addError("Expected '}' to close window block");
        return nullptr;
    }

    if (windowDecl->width <= 0 || windowDecl->height <= 0) {
        addError("Window width and height must be greater than zero");
        return nullptr;
    }

    return windowDecl;
}

std::unique_ptr<ButtonStatement> Parser::parseButtonStatement() {
    SourceLocation loc = peek().location;

    if (!consume(TokenType::IDENTIFIER) || peek(-1).text != "button") {
        return nullptr;
    }

    if (!consume(TokenType::PUNCTUATOR_LBRACE)) {
        addError("Expected '{' after 'button'");
        return nullptr;
    }

    auto button = std::make_unique<ButtonStatement>(loc);

    while (!isAtEnd() && !peek().is(TokenType::PUNCTUATOR_RBRACE)) {
        if (peek().is(TokenType::IDENTIFIER) && peek(1).is(TokenType::PUNCTUATOR_COLON)) {
            advance();
            std::string propertyName = peek(-1).text;
            consume(TokenType::PUNCTUATOR_COLON);

            if (propertyName == "x") {
                if (!consume(TokenType::NUMBER_LITERAL)) {
                    addError("Expected integer literal for button x");
                    return nullptr;
                }
                button->x = std::stoi(peek(-1).text);
            } else if (propertyName == "y") {
                if (!consume(TokenType::NUMBER_LITERAL)) {
                    addError("Expected integer literal for button y");
                    return nullptr;
                }
                button->y = std::stoi(peek(-1).text);
            } else if (propertyName == "width") {
                if (!consume(TokenType::NUMBER_LITERAL)) {
                    addError("Expected integer literal for button width");
                    return nullptr;
                }
                button->width = std::stoi(peek(-1).text);
            } else if (propertyName == "height" || propertyName == "high") {
                if (!consume(TokenType::NUMBER_LITERAL)) {
                    addError("Expected integer literal for button height");
                    return nullptr;
                }
                button->height = std::stoi(peek(-1).text);
            } else if (propertyName == "text" || propertyName == "title") {
                if (consume(TokenType::STRING_LITERAL) || consume(TokenType::IDENTIFIER)) {
                    button->text = peek(-1).text;
                } else {
                    addError("Expected string or identifier for button text");
                    return nullptr;
                }
            } else {
                addError("Unknown button property: " + propertyName);
                return nullptr;
            }
            continue;
        }

        auto stmt = parseStatement();
        if (!stmt) {
            addError("Expected button property or statement");
            return nullptr;
        }
        button->body.push_back(std::move(stmt));
    }

    if (!consume(TokenType::PUNCTUATOR_RBRACE)) {
        addError("Expected '}' to close button block");
        return nullptr;
    }

    if (button->width <= 0 || button->height <= 0) {
        addError("Button width and height must be greater than zero");
        return nullptr;
    }

    return button;
}

std::unique_ptr<TextStatement> Parser::parseTextStatement() {
    SourceLocation loc = peek().location;

    if (!consume(TokenType::IDENTIFIER) || peek(-1).text != "text") {
        return nullptr;
    }

    if (!consume(TokenType::PUNCTUATOR_LBRACE)) {
        addError("Expected '{' after 'text'");
        return nullptr;
    }

    auto textItem = std::make_unique<TextStatement>(loc);

    while (!isAtEnd() && !peek().is(TokenType::PUNCTUATOR_RBRACE)) {
        if (!consume(TokenType::IDENTIFIER)) {
            addError("Expected text property name");
            return nullptr;
        }

        std::string propertyName = peek(-1).text;
        if (!consume(TokenType::PUNCTUATOR_COLON)) {
            addError("Expected ':' after text property '" + propertyName + "'");
            return nullptr;
        }

        if (propertyName == "x") {
            if (!consume(TokenType::NUMBER_LITERAL)) {
                addError("Expected integer literal for text x");
                return nullptr;
            }
            textItem->x = std::stoi(peek(-1).text);
        } else if (propertyName == "y") {
            if (!consume(TokenType::NUMBER_LITERAL)) {
                addError("Expected integer literal for text y");
                return nullptr;
            }
            textItem->y = std::stoi(peek(-1).text);
        } else if (propertyName == "width") {
            if (!consume(TokenType::NUMBER_LITERAL)) {
                addError("Expected integer literal for text width");
                return nullptr;
            }
            textItem->width = std::stoi(peek(-1).text);
        } else if (propertyName == "height" || propertyName == "high") {
            if (!consume(TokenType::NUMBER_LITERAL)) {
                addError("Expected integer literal for text height");
                return nullptr;
            }
            textItem->height = std::stoi(peek(-1).text);
        } else if (propertyName == "text" || propertyName == "title") {
            if (consume(TokenType::STRING_LITERAL) || consume(TokenType::IDENTIFIER)) {
                textItem->text = peek(-1).text;
            } else {
                addError("Expected string or identifier for text content");
                return nullptr;
            }
        } else {
            addError("Unknown text property: " + propertyName);
            return nullptr;
        }
    }

    if (!consume(TokenType::PUNCTUATOR_RBRACE)) {
        addError("Expected '}' to close text block");
        return nullptr;
    }

    if (textItem->width <= 0 || textItem->height <= 0) {
        addError("Text width and height must be greater than zero");
        return nullptr;
    }

    return textItem;
}

std::unique_ptr<BoxStatement> Parser::parseBoxStatement() {
    SourceLocation loc = peek().location;

    if (!consume(TokenType::IDENTIFIER) || peek(-1).text != "box") {
        return nullptr;
    }

    if (!consume(TokenType::PUNCTUATOR_LBRACE)) {
        addError("Expected '{' after 'box'");
        return nullptr;
    }

    auto boxItem = std::make_unique<BoxStatement>(loc);

    while (!isAtEnd() && !peek().is(TokenType::PUNCTUATOR_RBRACE)) {
        if (!consume(TokenType::IDENTIFIER)) {
            addError("Expected box property name");
            return nullptr;
        }

        std::string propertyName = peek(-1).text;
        if (!consume(TokenType::PUNCTUATOR_COLON)) {
            addError("Expected ':' after box property '" + propertyName + "'");
            return nullptr;
        }

        if (propertyName == "id") {
            if (consume(TokenType::IDENTIFIER) || consume(TokenType::STRING_LITERAL)) {
                boxItem->id = peek(-1).text;
            } else {
                addError("Expected identifier or string for box id");
                return nullptr;
            }
        } else if (propertyName == "x") {
            if (!consume(TokenType::NUMBER_LITERAL)) {
                addError("Expected integer literal for box x");
                return nullptr;
            }
            boxItem->x = std::stoi(peek(-1).text);
        } else if (propertyName == "y") {
            if (!consume(TokenType::NUMBER_LITERAL)) {
                addError("Expected integer literal for box y");
                return nullptr;
            }
            boxItem->y = std::stoi(peek(-1).text);
        } else if (propertyName == "width") {
            if (!consume(TokenType::NUMBER_LITERAL)) {
                addError("Expected integer literal for box width");
                return nullptr;
            }
            boxItem->width = std::stoi(peek(-1).text);
        } else if (propertyName == "height" || propertyName == "high") {
            if (!consume(TokenType::NUMBER_LITERAL)) {
                addError("Expected integer literal for box height");
                return nullptr;
            }
            boxItem->height = std::stoi(peek(-1).text);
        } else if (propertyName == "text" || propertyName == "title") {
            if (consume(TokenType::STRING_LITERAL) || consume(TokenType::IDENTIFIER)) {
                boxItem->text = peek(-1).text;
            } else {
                addError("Expected string or identifier for box text");
                return nullptr;
            }
        } else {
            addError("Unknown box property: " + propertyName);
            return nullptr;
        }
    }

    if (!consume(TokenType::PUNCTUATOR_RBRACE)) {
        addError("Expected '}' to close box block");
        return nullptr;
    }

    if (boxItem->width <= 0 || boxItem->height <= 0) {
        addError("Box width and height must be greater than zero");
        return nullptr;
    }

    return boxItem;
}

std::unique_ptr<InputStatement> Parser::parseInputStatement() {
    SourceLocation loc = peek().location;

    if (!consume(TokenType::KEYWORD_INPUT)) {
        return nullptr;
    }

    if (!consume(TokenType::PUNCTUATOR_LBRACE)) {
        addError("Expected '{' after 'input'");
        return nullptr;
    }

    auto inputItem = std::make_unique<InputStatement>(loc);

    while (!isAtEnd() && !peek().is(TokenType::PUNCTUATOR_RBRACE)) {
        if (!consume(TokenType::IDENTIFIER)) {
            addError("Expected input property name");
            return nullptr;
        }

        std::string propertyName = peek(-1).text;
        if (!consume(TokenType::PUNCTUATOR_COLON)) {
            addError("Expected ':' after input property '" + propertyName + "'");
            return nullptr;
        }

        if (propertyName == "id") {
            if (consume(TokenType::IDENTIFIER) || consume(TokenType::STRING_LITERAL)) {
                inputItem->id = peek(-1).text;
            } else {
                addError("Expected identifier or string for input id");
                return nullptr;
            }
        } else if (propertyName == "x") {
            if (!consume(TokenType::NUMBER_LITERAL)) {
                addError("Expected integer literal for input x");
                return nullptr;
            }
            inputItem->x = std::stoi(peek(-1).text);
        } else if (propertyName == "y") {
            if (!consume(TokenType::NUMBER_LITERAL)) {
                addError("Expected integer literal for input y");
                return nullptr;
            }
            inputItem->y = std::stoi(peek(-1).text);
        } else if (propertyName == "width") {
            if (!consume(TokenType::NUMBER_LITERAL)) {
                addError("Expected integer literal for input width");
                return nullptr;
            }
            inputItem->width = std::stoi(peek(-1).text);
        } else if (propertyName == "height" || propertyName == "high") {
            if (!consume(TokenType::NUMBER_LITERAL)) {
                addError("Expected integer literal for input height");
                return nullptr;
            }
            inputItem->height = std::stoi(peek(-1).text);
        } else if (propertyName == "var") {
            if (consume(TokenType::IDENTIFIER)) {
                inputItem->varName = peek(-1).text;
            } else {
                addError("Expected identifier for input var");
                return nullptr;
            }
        } else {
            addError("Unknown input property: " + propertyName);
            return nullptr;
        }
    }

    if (!consume(TokenType::PUNCTUATOR_RBRACE)) {
        addError("Expected '}' to close input block");
        return nullptr;
    }

    if (inputItem->width <= 0 || inputItem->height <= 0) {
        addError("Input width and height must be greater than zero");
        return nullptr;
    }

    return inputItem;
}

std::unique_ptr<XraphicsObjectStatement> Parser::parseXraphicsObjectStatement() {
    SourceLocation loc = peek().location;

    // Parse: objectName = library.preset(params...)
    if (!consume(TokenType::IDENTIFIER)) {
        addError("Expected object name");
        return nullptr;
    }
    std::string objectName = peek(-1).text;

    if (!consume(TokenType::PUNCTUATOR_EQUAL)) {
        addError("Expected '=' after Xraphics object name");
        return nullptr;
    }

    if (!consume(TokenType::IDENTIFIER)) {
        addError("Expected x3d or x2d library name");
        return nullptr;
    }
    std::string library = peek(-1).text;
    if (library != "x3d" && library != "x2d") {
        addError("Expected 'x3d' or 'x2d', got '" + library + "'");
        return nullptr;
    }

    if (!consume(TokenType::PUNCTUATOR_DOT)) {
        addError("Expected '.' after library name");
        return nullptr;
    }

    if (!consume(TokenType::IDENTIFIER)) {
        addError("Expected preset name (e.g. box, sphere, rect)");
        return nullptr;
    }
    std::string preset = peek(-1).text;

    if (!consume(TokenType::PUNCTUATOR_LPAREN)) {
        addError("Expected '(' after preset name");
        return nullptr;
    }

    auto obj = std::make_unique<XraphicsObjectStatement>(loc);
    obj->objectName = objectName;
    obj->library = library;
    obj->preset = preset;

    // Parse parameters until ')'. Parameters are separated by whitespace (newlines).
    // Each parameter is: name = value
    while (!isAtEnd() && !peek().is(TokenType::PUNCTUATOR_RPAREN)) {
        if (!consume(TokenType::IDENTIFIER)) {
            addError("Expected parameter name in Xraphics object definition");
            return nullptr;
        }
        std::string paramName = peek(-1).text;

        if (!consume(TokenType::PUNCTUATOR_EQUAL)) {
            addError("Expected '=' after parameter name '" + paramName + "'");
            return nullptr;
        }

        std::unique_ptr<Expression> value;

        // Parse value: tuple, color, number, float, string, or identifier
        if (peek().is(TokenType::PUNCTUATOR_LPAREN)) {
            // Tuple: (x, y, z) or (x, y)
            advance();  // consume '('
            std::vector<std::unique_ptr<Expression>> elements;
            while (!isAtEnd() && !peek().is(TokenType::PUNCTUATOR_RPAREN)) {
                auto elem = parseExpression();
                if (!elem) {
                    addError("Expected expression in tuple");
                    return nullptr;
                }
                elements.push_back(std::move(elem));
                if (peek().is(TokenType::PUNCTUATOR_COMMA)) {
                    advance();  // consume ','
                }
            }
            if (!consume(TokenType::PUNCTUATOR_RPAREN)) {
                addError("Expected ')' to close tuple");
                return nullptr;
            }
            value = std::make_unique<TupleExpression>(std::move(elements), loc);
        } else if (peek().is(TokenType::COLOR_LITERAL)) {
            value = std::make_unique<ColorLiteral>(peek().text, peek().location);
            advance();
        } else if (peek().is(TokenType::STRING_LITERAL)) {
            value = std::make_unique<StringLiteral>(peek().text, peek().location);
            advance();
        } else if (peek().is(TokenType::NUMBER_LITERAL)) {
            value = std::make_unique<NumberLiteral>(std::stoll(peek().text), peek().location);
            advance();
        } else if (peek().is(TokenType::FLOAT_LITERAL)) {
            value = std::make_unique<FloatLiteral>(std::stod(peek().text), peek().location);
            advance();
        } else if (peek().is(TokenType::IDENTIFIER)) {
            value = std::make_unique<VariableExpression>(peek().text, peek().location);
            advance();
        } else if (peek().is(TokenType::PUNCTUATOR_MINUS)) {
            // Negative numeric literal: parse as unary minus expression
            value = parseExpression();
        } else {
            addError("Expected value for parameter '" + paramName + "', got: " + peek().toString());
            return nullptr;
        }

        obj->params.push_back(XraphicsParam(paramName, std::move(value)));
    }

    if (!consume(TokenType::PUNCTUATOR_RPAREN)) {
        addError("Expected ')' to close Xraphics object definition");
        return nullptr;
    }

    return obj;
}

std::unique_ptr<ClassDeclarationStatement> Parser::parseClassDeclarationStatement() {
    SourceLocation loc = peek().location;

    if (!consume(TokenType::KEYWORD_CLASS)) {
        return nullptr;
    }

    if (!consume(TokenType::IDENTIFIER)) {
        addError("Expected class name after 'class'");
        return nullptr;
    }
    std::string className = peek(-1).text;

    if (!consume(TokenType::PUNCTUATOR_LBRACE)) {
        addError("Expected '{' after class name");
        return nullptr;
    }

    auto classDecl = std::make_unique<ClassDeclarationStatement>(loc);
    classDecl->className = className;

    // Parse class body: a collection of Xraphics object definitions
    while (!isAtEnd() && !peek().is(TokenType::PUNCTUATOR_RBRACE)) {
        // Each member is: objectName = x3d.preset(...) or x2d.preset(...)
        if (!peek().is(TokenType::IDENTIFIER) ||
            !peek(1).is(TokenType::PUNCTUATOR_EQUAL) ||
            !peek(2).is(TokenType::IDENTIFIER) ||
            (peek(2).text != "x3d" && peek(2).text != "x2d")) {
            addError("Expected Xraphics object definition in class body, got: " + peek().toString());
            // Skip to next recognizable token
            advance();
            continue;
        }

        auto obj = parseXraphicsObjectStatement();
        if (!obj) {
            return nullptr;
        }
        classDecl->objects.push_back(std::move(obj));
    }

    if (!consume(TokenType::PUNCTUATOR_RBRACE)) {
        addError("Expected '}' to close class definition");
        return nullptr;
    }

    return classDecl;
}

std::unique_ptr<Function> Parser::parseFunction() {
    SourceLocation loc = peek().location;
    
    if (!consume(TokenType::KEYWORD_FN)) {
        return nullptr;
    }
    
    std::string ns;
    std::string name;
    
    if (!consume(TokenType::IDENTIFIER)) {
        addError("Expected function name after 'fn'");
        return nullptr;
    }
    
    name = peek(-1).text;
    
    if (consume(TokenType::PUNCTUATOR_COLON)) {
        ns = name;
        if (!consume(TokenType::IDENTIFIER)) {
            addError("Expected function name after namespace ':'");
            return nullptr;
        }
        name = peek(-1).text;
    }
    
    if (!consume(TokenType::PUNCTUATOR_LPAREN)) {
        addError("Expected '(' after function name");
        return nullptr;
    }
    
    std::vector<std::unique_ptr<VariableDeclaration>> params;
    
    if (!peek().is(TokenType::PUNCTUATOR_RPAREN)) {
        while (true) {
            // Parameter types are mandatory (B-ABI): `int x`, `double[] ds`,
            // `int[3] a`, or `auto x`. The old untyped `fn f(x)` is removed.
            auto typeTokenToVarType = [](TokenType t) -> VarType {
                switch (t) {
                    case TokenType::KEYWORD_INT: return VarType::INT;
                    case TokenType::KEYWORD_LONG: return VarType::LONG;
                    case TokenType::KEYWORD_FLOAT: return VarType::FLOAT;
                    case TokenType::KEYWORD_DOUBLE: return VarType::DOUBLE;
                    case TokenType::KEYWORD_BOOL: return VarType::BOOL;
                    case TokenType::KEYWORD_STRING: return VarType::STRING;
                    // Pointers are legal parameter types — required for
                    // C-callback signatures like qsort comparators:
                    //   fn compare_ints(ptr a, ptr b) -> int { ... }
                    case TokenType::KEYWORD_PTR: return VarType::PTR;
                    case TokenType::KEYWORD_FNPTR: return VarType::FNPTR;
                    default: return VarType::UNKNOWN;
                }
            };
            VarType paramType = typeTokenToVarType(peek().type);
            bool isAutoParam = peek().is(TokenType::KEYWORD_AUTO);
            if (paramType == VarType::UNKNOWN && !isAutoParam) {
                addError("Parameter must declare a type (the old untyped form was removed): use e.g. 'int " + peek().text + "', 'double[] " + peek().text + "' or 'auto " + peek().text + "'");
                return nullptr;
            }
            advance();  // type keyword / auto
            
            bool isArrayParam = false;
            int64_t fixedLen = 0;
            if (consume(TokenType::PUNCTUATOR_LBRACKET)) {
                isArrayParam = true;
                if (paramType == VarType::UNKNOWN) {
                    addError("'auto' parameters cannot be arrays; declare a concrete element type like 'int[]'");
                    return nullptr;
                }
                if (!peek().is(TokenType::PUNCTUATOR_RBRACKET)) {
                    if (!consume(TokenType::NUMBER_LITERAL)) {
                        addError("Expected array length or ']' in parameter type");
                        return nullptr;
                    }
                    fixedLen = peek(-1).text.empty() ? 0 : std::stoll(peek(-1).text);
                }
                if (!consume(TokenType::PUNCTUATOR_RBRACKET)) {
                    addError("Expected ']' after array parameter type");
                    return nullptr;
                }
            }
            
            if (!consume(TokenType::IDENTIFIER)) {
                addError("Expected parameter name after type");
                return nullptr;
            }
            std::string param_name = peek(-1).text;
            
            auto decl = std::make_unique<VariableDeclaration>(param_name, paramType, loc);
            decl->isArray = isArrayParam;
            decl->isAuto = isAutoParam;
            decl->fixedLen = fixedLen;
            params.push_back(std::move(decl));
            
            if (consume(TokenType::PUNCTUATOR_COMMA)) {
                continue;
            }
            break;
        }
    }
    
    if (!consume(TokenType::PUNCTUATOR_RPAREN)) {
        addError("Expected ')' after function parameters");
        return nullptr;
    }
    
    // Optional return type: fn f(...) -> double
    VarType declaredReturnType = VarType::UNKNOWN;
    if (consume(TokenType::PUNCTUATOR_ARROW)) {
        auto retTokenToVarType = [](TokenType t) -> VarType {
            switch (t) {
                case TokenType::KEYWORD_INT: return VarType::INT;
                case TokenType::KEYWORD_LONG: return VarType::LONG;
                case TokenType::KEYWORD_FLOAT: return VarType::FLOAT;
                case TokenType::KEYWORD_DOUBLE: return VarType::DOUBLE;
                case TokenType::KEYWORD_BOOL: return VarType::BOOL;
                case TokenType::KEYWORD_STRING: return VarType::STRING;
                default: return VarType::UNKNOWN;
            }
        };
        if (peek().is(TokenType::KEYWORD_AUTO)) {
            // `-> auto`: the return type follows the call-site arguments
            // (each monomorphized instance infers its own).
            declaredReturnType = VarType::UNKNOWN;
            advance();
        } else {
            declaredReturnType = retTokenToVarType(peek().type);
            if (declaredReturnType == VarType::UNKNOWN) {
                addError("Expected a type after '->' (e.g. '-> int', '-> double', '-> auto')");
                return nullptr;
            }
            advance();
        }
    }
    
    // Parameters count as declared names inside the function body.
    for (auto& param : params) {
        declareVariable(param->name);
    }
    
    auto body = parseBlockStatement();
    if (!body) {
        return nullptr;
    }
    
    if (ns.empty()) {
        auto fn = std::make_unique<Function>(name, std::move(params), std::move(body), loc);
        fn->declaredReturnType = declaredReturnType;
        return fn;
    } else {
        auto fn = std::make_unique<Function>(name, ns, std::move(params), std::move(body), loc);
        fn->declaredReturnType = declaredReturnType;
        return fn;
    }
}

std::unique_ptr<Statement> Parser::parseStatement() {
    if (isAtEnd()) return nullptr;
    
    if (peek().is(TokenType::KEYWORD_IMPORT) || peek().is(TokenType::KEYWORD_PERCENT_IMPORT)) {
        return parseImportStatement();
    } else if (peek().is(TokenType::KEYWORD_PRINT)) {
        return parsePrintStatement();
    } else if (peek().is(TokenType::KEYWORD_WHILE)) {
        return parseWhileStatement();
    } else if (peek().is(TokenType::KEYWORD_IF)) {
        return parseIfStatement();
    } else if (peek().is(TokenType::KEYWORD_BREAK)) {
        return parseBreakStatement();
    } else if (peek().is(TokenType::KEYWORD_CONTINUE)) {
        return parseContinueStatement();
    } else if (peek().is(TokenType::KEYWORD_RETURN)) {
        return parseReturnStatement();
    } else if (peek().is(TokenType::KEYWORD_FOR)) {
        if (peek(1).is(TokenType::PUNCTUATOR_LPAREN)) {
            return parseForStatement();
        }
        return parseForInStatement();
    } else if (peek().is(TokenType::KEYWORD_LOOP)) {
        return parseLoopStatement();
    } else if (peek().is(TokenType::KEYWORD_WINDOW)) {
        return parseWindowStatement();
    } else if (peek().is(TokenType::KEYWORD_CLASS)) {
        // class declarations are only allowed inside window blocks (in .xf files)
        // or at top level (in .xfw files, handled by XfwSystem regex extraction)
        addError("class declarations must be inside 'window' blocks in .xf files");
        return nullptr;
    } else if (peek().is(TokenType::KEYWORD_FN)) {
        SourceLocation loc = peek().location;
        auto func = parseFunction();
        if (!func) return nullptr;
        return std::make_unique<FunctionDeclarationStatement>(std::move(func), loc);
    } else if (peek().is(TokenType::KEYWORD_INT)) {
        // int.load(...) / int.store(...) — typed memory builtins start with a
        // type keyword followed by '.', which is an expression statement, not
        // a variable declaration.
        if (peek(1).is(TokenType::PUNCTUATOR_DOT)) {
            auto expr = parseExpression();
            if (!expr) return nullptr;
            return std::make_unique<ExpressionStatement>(std::move(expr), peek().location);
        }
        advance();
        return parseTypedAssignmentStatement(VarType::INT);
    } else if (peek().is(TokenType::KEYWORD_LONG)) {
        if (peek(1).is(TokenType::PUNCTUATOR_DOT)) {
            auto expr = parseExpression();
            if (!expr) return nullptr;
            return std::make_unique<ExpressionStatement>(std::move(expr), peek().location);
        }
        advance();
        return parseTypedAssignmentStatement(VarType::LONG);
    } else if (peek().is(TokenType::KEYWORD_FLOAT)) {
        if (peek(1).is(TokenType::PUNCTUATOR_DOT)) {
            auto expr = parseExpression();
            if (!expr) return nullptr;
            return std::make_unique<ExpressionStatement>(std::move(expr), peek().location);
        }
        advance();
        return parseTypedAssignmentStatement(VarType::FLOAT);
    } else if (peek().is(TokenType::KEYWORD_DOUBLE)) {
        if (peek(1).is(TokenType::PUNCTUATOR_DOT)) {
            auto expr = parseExpression();
            if (!expr) return nullptr;
            return std::make_unique<ExpressionStatement>(std::move(expr), peek().location);
        }
        advance();
        return parseTypedAssignmentStatement(VarType::DOUBLE);
    } else if (peek().is(TokenType::KEYWORD_AUTO)) {
        advance();
        return parseTypedAssignmentStatement(VarType::UNKNOWN);
    } else if (peek().is(TokenType::KEYWORD_BOOL)) {
        advance();
        return parseTypedAssignmentStatement(VarType::BOOL);
    } else if (peek().is(TokenType::KEYWORD_STRING)) {
        advance();
        return parseTypedAssignmentStatement(VarType::STRING);
    } else if (peek().is(TokenType::KEYWORD_PTR)) {
        advance();
        return parseTypedAssignmentStatement(VarType::PTR);
    } else if (peek().is(TokenType::PUNCTUATOR_LBRACE)) {
        return parseBlockStatement();
    } else if (peek().is(TokenType::IDENTIFIER)) {
        // Check for function call patterns:
        // 1. identifier(  - direct function call
        // 2. identifier:  - namespace:function() syntax
        // 3. identifier.  - block.function() syntax
        if (peek(1).is(TokenType::PUNCTUATOR_LPAREN) ||
            peek(1).is(TokenType::PUNCTUATOR_COLON) ||
            peek(1).is(TokenType::PUNCTUATOR_DOT)) {
            auto expr = parseExpression();
            if (!expr) return nullptr;
            return std::make_unique<ExpressionStatement>(std::move(expr), peek().location);
        }
        // Note: Xraphics object definitions (name = x3d.box(...)) are only allowed
        // inside class blocks (parseClassDeclarationStatement), not in regular statements.
        // Class blocks themselves are only allowed inside window blocks.
        return parseAssignmentStatement();
    } else {
        addError("Unexpected token: " + peek().toString());
        advance();
        return nullptr;
    }
}

std::unique_ptr<PrintStatement> Parser::parsePrintStatement() {
    SourceLocation loc = peek().location;
    
    if (!consume(TokenType::KEYWORD_PRINT)) {
        return nullptr;
    }
    
    if (!consume(TokenType::PUNCTUATOR_LPAREN)) {
        addError("Expected '(' after 'print'");
        return nullptr;
    }
    
    auto expr = parseExpression();
    if (!expr) {
        return nullptr;
    }

    auto printStmt = std::make_unique<PrintStatement>(std::move(expr), loc);

    if (consume(TokenType::PUNCTUATOR_COMMA)) {
        if (consume(TokenType::IDENTIFIER)) {
            printStmt->outputTarget = peek(-1).text;
        } else {
            addError("Expected output box identifier after ',' in print statement");
            return nullptr;
        }
    }
    
    if (!consume(TokenType::PUNCTUATOR_RPAREN)) {
        addError("Expected ')' after print argument");
        return nullptr;
    }
    
    return printStmt;
}

std::unique_ptr<ContinueStatement> Parser::parseContinueStatement() {
    if (!consume(TokenType::KEYWORD_CONTINUE)) {
        return nullptr;
    }
    return std::make_unique<ContinueStatement>(peek(-1).location);
}

std::unique_ptr<Statement> Parser::parseAssignmentStatement() {
    SourceLocation loc = peek().location;
    
    if (!consume(TokenType::IDENTIFIER)) {
        return nullptr;
    }
    
    std::string name = peek(-1).text;
    
    // arr[i] ... — element assignment, compound assignment, or update.
    if (peek().is(TokenType::PUNCTUATOR_LBRACKET)) {
        advance();
        auto index = parseExpression();
        if (!index) return nullptr;
        if (!consume(TokenType::PUNCTUATOR_RBRACKET)) {
            addError("Expected ']' after array index");
            return nullptr;
        }
        
        auto indexExpr = std::make_unique<VariableExpression>(name, loc);
        auto elemTarget = std::make_unique<ArrayIndexExpression>(std::move(indexExpr), std::move(index), loc);
        
        if (peek().is(TokenType::PUNCTUATOR_INCREMENT) || peek().is(TokenType::PUNCTUATOR_DECREMENT)) {
            bool inc = peek().is(TokenType::PUNCTUATOR_INCREMENT);
            advance();
            declareVariable(name);
            auto update = std::make_unique<UpdateExpression>(std::move(elemTarget), inc, true, loc);
            return std::make_unique<ExpressionStatement>(std::move(update), loc);
        }
        
        BinaryOpType compOp;
        if (compoundOpToken(peek().type, compOp)) {
            advance();
            auto value = parseExpression();
            if (!value) return nullptr;
            declareVariable(name);
            return std::make_unique<CompoundAssignment>(std::move(elemTarget), compOp, std::move(value), loc);
        }
        
        if (!consume(TokenType::PUNCTUATOR_EQUAL)) {
            addError("Expected '=' after array index");
            return nullptr;
        }
        auto value = parseExpression();
        if (!value) return nullptr;
        declareVariable(name);
        return std::make_unique<ArrayElementAssignment>(name, std::move(index), std::move(value), loc);
    }
    
    // x++ / x-- / x += n / x -= n / x *= n / x /= n
    if (peek().is(TokenType::PUNCTUATOR_INCREMENT) || peek().is(TokenType::PUNCTUATOR_DECREMENT)) {
        bool inc = peek().is(TokenType::PUNCTUATOR_INCREMENT);
        advance();
        declareVariable(name);
        auto target = std::make_unique<VariableExpression>(name, loc);
        auto update = std::make_unique<UpdateExpression>(std::move(target), inc, true, loc);
        return std::make_unique<ExpressionStatement>(std::move(update), loc);
    }
    
    BinaryOpType compOp;
    if (compoundOpToken(peek().type, compOp)) {
        advance();
        auto value = parseExpression();
        if (!value) return nullptr;
        declareVariable(name);
        auto target = std::make_unique<VariableExpression>(name, loc);
        return std::make_unique<CompoundAssignment>(std::move(target), compOp, std::move(value), loc);
    }
    
    if (!consume(TokenType::PUNCTUATOR_EQUAL)) {
        addError("Expected '=' after variable name");
        return nullptr;
    }
    
    auto expr = parseExpression();
    if (!expr) {
        return nullptr;
    }
    
    bool alreadyDeclared = isVariableDeclared(name);
    if (!alreadyDeclared) {
        // Untyped declarations are no longer allowed: every variable must be
        // declared with an explicit type or with `auto`.
        addError("Variable '" + name + "' is used without a type declaration. Declare it first, e.g. 'auto " + name + " = ...' or 'int " + name + " = ...'");
        declareVariable(name);
    }
    
    auto stmt = std::make_unique<AssignmentStatement>(name, std::move(expr), loc);
    stmt->isReassignment = alreadyDeclared;
    return stmt;
}

std::unique_ptr<AssignmentStatement> Parser::parseTypedAssignmentStatement(VarType type) {
    SourceLocation loc = peek().location;
    
    if (!consume(TokenType::IDENTIFIER)) {
        addError("Expected variable name after type");
        return nullptr;
    }
    
    std::string name = peek(-1).text;
    
    if (!consume(TokenType::PUNCTUATOR_EQUAL)) {
        addError("Expected '=' after variable name");
        return nullptr;
    }
    
    auto expr = parseExpression();
    if (!expr) {
        return nullptr;
    }
    
    declareVariable(name);
    
    auto stmt = std::make_unique<AssignmentStatement>(name, std::move(expr), type, loc);
    
    // When the initializer is an explicit conversion, the conversion type must
    // match the declared type (`int n = int(input())`). `auto` follows it.
    if (auto* conv = dynamic_cast<ConversionExpression*>(stmt->value.get())) {
        if (type != VarType::UNKNOWN && conv->targetType != type) {
            addError("Conversion type '" + varTypeToString(conv->targetType) + "' must match the declared type '" +
                     varTypeToString(type) + "' for variable '" + name + "'");
        }
    }
    
    return stmt;
}

std::unique_ptr<BreakStatement> Parser::parseBreakStatement() {
    SourceLocation loc = peek().location;
    
    if (!consume(TokenType::KEYWORD_BREAK)) {
        return nullptr;
    }
    
    return std::make_unique<BreakStatement>(loc);
}

std::unique_ptr<ReturnStatement> Parser::parseReturnStatement() {
    SourceLocation loc = peek().location;
    
    if (!consume(TokenType::KEYWORD_RETURN)) {
        return nullptr;
    }
    
    auto expr = parseExpression();
    if (!expr) {
        return nullptr;
    }
    
    return std::make_unique<ReturnStatement>(std::move(expr), loc);
}

std::unique_ptr<BlockStatement> Parser::parseBlockStatement() {
    SourceLocation loc = peek().location;
    
    if (!consume(TokenType::PUNCTUATOR_LBRACE)) {
        return nullptr;
    }
    
    std::vector<std::unique_ptr<Statement>> statements;
    
    while (!isAtEnd() && !peek().is(TokenType::PUNCTUATOR_RBRACE)) {
        auto stmt = parseStatement();
        if (stmt) {
            statements.push_back(std::move(stmt));
        } else {
            return nullptr;
        }
    }
    
    if (!consume(TokenType::PUNCTUATOR_RBRACE)) {
        addError("Expected '}' to close block");
        return nullptr;
    }
    
    return std::make_unique<BlockStatement>(std::move(statements), loc);
}

std::unique_ptr<WhileStatement> Parser::parseWhileStatement() {
    SourceLocation loc = peek().location;
    
    if (!consume(TokenType::KEYWORD_WHILE)) {
        return nullptr;
    }
    
    if (!consume(TokenType::PUNCTUATOR_LPAREN)) {
        addError("Expected '(' after 'while'");
        return nullptr;
    }
    
    auto cond = parseExpression();
    if (!cond) {
        return nullptr;
    }
    
    if (!consume(TokenType::PUNCTUATOR_RPAREN)) {
        addError("Expected ')' after while condition");
        return nullptr;
    }
    
    auto body = parseStatement();
    if (!body) {
        return nullptr;
    }
    
    return std::make_unique<WhileStatement>(std::move(cond), std::move(body), loc);
}

std::unique_ptr<LoopStatement> Parser::parseLoopStatement() {
    SourceLocation loc = peek().location;

    if (!consume(TokenType::KEYWORD_LOOP)) {
        return nullptr;
    }

    if (!consume(TokenType::PUNCTUATOR_LBRACE)) {
        addError("Expected '{' after 'loop'");
        return nullptr;
    }

    auto loopStmt = std::make_unique<LoopStatement>(loc);
    while (!isAtEnd() && !peek().is(TokenType::PUNCTUATOR_RBRACE)) {
        auto stmt = parseStatement();
        if (stmt) {
            loopStmt->body.push_back(std::move(stmt));
        } else {
            // Skip to recover
            advance();
        }
    }

    if (!consume(TokenType::PUNCTUATOR_RBRACE)) {
        addError("Expected '}' to close 'loop' block");
        return nullptr;
    }

    return loopStmt;
}

// C-style for: for (init; cond; step) body — any section may be empty.
std::unique_ptr<ForStatement> Parser::parseForStatement() {
    SourceLocation loc = peek().location;
    
    if (!consume(TokenType::KEYWORD_FOR)) {
        return nullptr;
    }
    
    if (!consume(TokenType::PUNCTUATOR_LPAREN)) {
        addError("Expected '(' after 'for'");
        return nullptr;
    }
    
    // ---- init: empty / declaration / assignment ----
    std::unique_ptr<Statement> init = nullptr;
    if (!consume(TokenType::PUNCTUATOR_SEMICOLON)) {
        auto initTypeTokenToVarType = [](TokenType t) -> VarType {
            switch (t) {
                case TokenType::KEYWORD_INT: return VarType::INT;
                case TokenType::KEYWORD_LONG: return VarType::LONG;
                case TokenType::KEYWORD_FLOAT: return VarType::FLOAT;
                case TokenType::KEYWORD_DOUBLE: return VarType::DOUBLE;
                case TokenType::KEYWORD_BOOL: return VarType::BOOL;
                case TokenType::KEYWORD_STRING: return VarType::STRING;
                default: return VarType::UNKNOWN;
            }
        };
        if (peek().type >= TokenType::KEYWORD_INT && peek().type <= TokenType::KEYWORD_STRING &&
            peek().type != TokenType::KEYWORD_AUTO) {
            advance();  // consume the type keyword
            init = parseTypedAssignmentStatement(initTypeTokenToVarType(peek(-1).type));
        } else if (peek().is(TokenType::KEYWORD_AUTO)) {
            advance();
            init = parseTypedAssignmentStatement(VarType::UNKNOWN);
        } else {
            init = parseAssignmentStatement();
        }
        if (!init) return nullptr;
        if (!consume(TokenType::PUNCTUATOR_SEMICOLON)) {
            addError("Expected ';' after for-init");
            return nullptr;
        }
    }
    
    // ---- condition: empty (= true) or expression ----
    std::unique_ptr<Expression> cond = nullptr;
    if (!peek().is(TokenType::PUNCTUATOR_SEMICOLON)) {
        cond = parseExpression();
        if (!cond) return nullptr;
    }
    if (!consume(TokenType::PUNCTUATOR_SEMICOLON)) {
        addError("Expected ';' after for-condition");
        return nullptr;
    }
    
    // ---- step: empty / assignment / compound / update / expression ----
    std::unique_ptr<Statement> step = nullptr;
    if (!peek().is(TokenType::PUNCTUATOR_RPAREN)) {
        if (peek().is(TokenType::IDENTIFIER)) {
            step = parseAssignmentStatement();
        } else {
            auto expr = parseExpression();
            if (!expr) return nullptr;
            step = std::make_unique<ExpressionStatement>(std::move(expr), peek().location);
        }
        if (!step) return nullptr;
    }
    
    if (!consume(TokenType::PUNCTUATOR_RPAREN)) {
        addError("Expected ')' after for-clauses");
        return nullptr;
    }
    
    auto body = parseStatement();
    if (!body) return nullptr;
    
    return std::make_unique<ForStatement>(std::move(init), std::move(cond), std::move(step), std::move(body), loc);
}

std::unique_ptr<ForInStatement> Parser::parseForInStatement() {
    SourceLocation loc = peek().location;
    
    if (!consume(TokenType::KEYWORD_FOR)) {
        return nullptr;
    }
    
    if (!consume(TokenType::IDENTIFIER)) {
        addError("Expected variable name after 'for'");
        return nullptr;
    }
    
    std::string varName = peek(-1).text;
    
    if (!consume(TokenType::IDENTIFIER) || peek(-1).text != "in") {
        addError("Expected 'in' after loop variable");
        return nullptr;
    }
    
    declareVariable(varName);
    
    auto iterable = parseExpression();
    if (!iterable) {
        return nullptr;
    }
    
    auto body = parseStatement();
    if (!body) {
        return nullptr;
    }
    
    return std::make_unique<ForInStatement>(varName, std::move(iterable), std::move(body), loc);
}

std::unique_ptr<IfStatement> Parser::parseIfStatement() {
    SourceLocation loc = peek().location;
    
    if (!consume(TokenType::KEYWORD_IF)) {
        return nullptr;
    }
    
    auto cond = parseExpression();
    if (!cond) {
        return nullptr;
    }
    
    auto thenBranch = parseStatement();
    if (!thenBranch) {
        return nullptr;
    }
    
    std::vector<std::pair<std::unique_ptr<Expression>, std::unique_ptr<Statement>>> elseIfBranches;
    while (true) {
        size_t savedPos = current;
        if (consume(TokenType::KEYWORD_ELSE) && consume(TokenType::KEYWORD_IF)) {
            auto elseIfCond = parseExpression();
            if (!elseIfCond) {
                return nullptr;
            }
            auto elseIfThen = parseStatement();
            if (!elseIfThen) {
                return nullptr;
            }
            elseIfBranches.push_back({std::move(elseIfCond), std::move(elseIfThen)});
        } else {
            current = savedPos;
            break;
        }
    }
    
    std::unique_ptr<Statement> elseBranch = nullptr;
    if (consume(TokenType::KEYWORD_ELSE)) {
        elseBranch = parseStatement();
    }
    
    auto ifStmt = std::make_unique<IfStatement>(std::move(cond), std::move(thenBranch), std::move(elseBranch), loc);
    ifStmt->elseIfBranches = std::move(elseIfBranches);
    
    return ifStmt;
}

std::unique_ptr<Expression> Parser::parseExpression() {
    return parseLogicalOr();
}

std::unique_ptr<Expression> Parser::parseLogicalOr() {
    auto left = parseLogicalAnd();
    
    while (!isAtEnd() && (peek().is(TokenType::PUNCTUATOR_OR) || peek().is(TokenType::KEYWORD_OR))) {
        BinaryOpType op = BinaryOpType::OR;
        advance();
        auto right = parseLogicalAnd();
        left = std::make_unique<BinaryOp>(op, std::move(left), std::move(right), peek().location);
    }
    
    return left;
}

std::unique_ptr<Expression> Parser::parseLogicalAnd() {
    auto left = parseEquality();
    
    while (!isAtEnd() && (peek().is(TokenType::PUNCTUATOR_AND) || peek().is(TokenType::KEYWORD_AND))) {
        BinaryOpType op = BinaryOpType::AND;
        advance();
        auto right = parseEquality();
        left = std::make_unique<BinaryOp>(op, std::move(left), std::move(right), peek().location);
    }
    
    return left;
}

std::unique_ptr<Expression> Parser::parseEquality() {
    auto left = parseRelational();
    
    while (!isAtEnd()) {
        BinaryOpType op;
        if (consume(TokenType::PUNCTUATOR_EQUAL_EQUAL)) {
            op = BinaryOpType::EQUAL;
        } else if (consume(TokenType::PUNCTUATOR_EXCLAIM_EQUAL)) {
            op = BinaryOpType::NOT_EQUAL;
        } else {
            break;
        }
        auto right = parseRelational();
        left = std::make_unique<BinaryOp>(op, std::move(left), std::move(right), peek().location);
    }
    
    return left;
}

std::unique_ptr<Expression> Parser::parseRelational() {
    auto left = parseAdditive();
    
    while (!isAtEnd()) {
        BinaryOpType op;
        if (consume(TokenType::PUNCTUATOR_LESS_EQUAL)) {
            op = BinaryOpType::LESS_EQUAL;
        } else if (consume(TokenType::PUNCTUATOR_GREATER_EQUAL)) {
            op = BinaryOpType::GREATER_EQUAL;
        } else if (consume(TokenType::PUNCTUATOR_LESS)) {
            op = BinaryOpType::LESS;
        } else if (consume(TokenType::PUNCTUATOR_GREATER)) {
            op = BinaryOpType::GREATER;
        } else {
            break;
        }
        auto right = parseAdditive();
        left = std::make_unique<BinaryOp>(op, std::move(left), std::move(right), peek().location);
    }
    
    return left;
}

std::unique_ptr<Expression> Parser::parseAdditive() {
    auto left = parseMultiplicative();
    
    while (!isAtEnd()) {
        BinaryOpType op;
        if (consume(TokenType::PUNCTUATOR_PLUS)) {
            op = BinaryOpType::ADD;
        } else if (consume(TokenType::PUNCTUATOR_MINUS)) {
            op = BinaryOpType::SUB;
        } else {
            break;
        }
        auto right = parseMultiplicative();
        left = std::make_unique<BinaryOp>(op, std::move(left), std::move(right), peek().location);
    }
    
    return left;
}

std::unique_ptr<Expression> Parser::parseMultiplicative() {
    auto left = parseUnary();
    
    while (!isAtEnd()) {
        BinaryOpType op;
        if (consume(TokenType::PUNCTUATOR_STAR)) {
            op = BinaryOpType::MUL;
        } else if (consume(TokenType::PUNCTUATOR_SLASH)) {
            op = BinaryOpType::DIV;
        } else if (consume(TokenType::PUNCTUATOR_PERCENT)) {
            op = BinaryOpType::MOD;
        } else {
            break;
        }
        auto right = parseUnary();
        left = std::make_unique<BinaryOp>(op, std::move(left), std::move(right), peek().location);
    }
    
    return left;
}

std::unique_ptr<Expression> Parser::parseUnary() {
    // Prefix ++x / --x: value = the new value.
    if (peek().is(TokenType::PUNCTUATOR_INCREMENT) || peek().is(TokenType::PUNCTUATOR_DECREMENT)) {
        bool inc = peek().is(TokenType::PUNCTUATOR_INCREMENT);
        advance();
        auto target = parseUnary();
        if (!target) return nullptr;
        if (!dynamic_cast<VariableExpression*>(target.get()) &&
            !dynamic_cast<ArrayIndexExpression*>(target.get())) {
            addError(std::string(inc ? "++" : "--") + " needs a variable or an array element");
            return nullptr;
        }
        return std::make_unique<UpdateExpression>(std::move(target), inc, false, peek().location);
    }
    
    if (consume(TokenType::PUNCTUATOR_MINUS)) {
        auto expr = parseUnary();
        return std::make_unique<UnaryOp>(UnaryOpType::NEGATE, std::move(expr), peek().location);
    }
    
    if (consume(TokenType::PUNCTUATOR_EXCLAIM)) {
        auto expr = parseUnary();
        return std::make_unique<UnaryOp>(UnaryOpType::NOT, std::move(expr), peek().location);
    }
    
    return parsePrimary();
}

std::unique_ptr<Expression> Parser::parsePrimary() {
    // Type conversion calls: int(x), long(x), float(x), double(x), bool(x),
    // string(x) — and typed reads: int.input(), long.input(), ...
    auto typeTokenToVarType = [](TokenType t) -> VarType {
        switch (t) {
            case TokenType::KEYWORD_INT: return VarType::INT;
            case TokenType::KEYWORD_LONG: return VarType::LONG;
            case TokenType::KEYWORD_FLOAT: return VarType::FLOAT;
            case TokenType::KEYWORD_DOUBLE: return VarType::DOUBLE;
            case TokenType::KEYWORD_BOOL: return VarType::BOOL;
            case TokenType::KEYWORD_STRING: return VarType::STRING;
            default: return VarType::UNKNOWN;
        }
    };
    if (peek().type >= TokenType::KEYWORD_INT && peek().type <= TokenType::KEYWORD_STRING) {
        VarType targetType = typeTokenToVarType(peek().type);
        if (targetType != VarType::UNKNOWN) {
            if (peek(1).is(TokenType::PUNCTUATOR_LPAREN)) {
                advance();  // type keyword
                advance();  // (
                auto inner = parseExpression();
                if (!inner) return nullptr;
                if (!consume(TokenType::PUNCTUATOR_RPAREN)) {
                    addError("Expected ')' after conversion argument");
                    return nullptr;
                }
                return std::make_unique<ConversionExpression>(targetType, std::move(inner), peek(-1).location);
            }
            if (peek(1).is(TokenType::PUNCTUATOR_DOT) &&
                peek(2).is(TokenType::KEYWORD_INPUT) &&
                peek(3).is(TokenType::PUNCTUATOR_LPAREN)) {
                advance();  // type keyword
                advance();  // .
                advance();  // input
                advance();  // (
                std::vector<std::unique_ptr<Expression>> inputArgs;
                if (!peek().is(TokenType::PUNCTUATOR_RPAREN)) {
                    auto prompt = parseExpression();
                    if (!prompt) return nullptr;
                    inputArgs.push_back(std::move(prompt));
                }
                if (!consume(TokenType::PUNCTUATOR_RPAREN)) {
                    addError("Expected ')' after input arguments");
                    return nullptr;
                }
                auto inputCall = std::make_unique<CallExpression>("input", std::move(inputArgs), peek(-1).location);
                return std::make_unique<ConversionExpression>(targetType, std::move(inputCall), peek(-1).location);
            }
            // Typed memory builtins: int.load(p, byteOffset), int.store(p, byteOffset, v),
            // and the long/float/double variants. These arrive in codegen as a
            // CallExpression named "int.load" etc. (no namespace), which lowers
            // them to plain load/store IR — no #ffi declaration needed.
            if (peek(1).is(TokenType::PUNCTUATOR_DOT) &&
                peek(2).is(TokenType::IDENTIFIER) &&
                (peek(2).text == "load" || peek(2).text == "store") &&
                peek(3).is(TokenType::PUNCTUATOR_LPAREN)) {
                std::string typeName = peek().text;   // "int" | "long" | "float" | "double" | ...
                std::string opName = peek(2).text;    // "load" | "store"
                advance();  // type keyword
                advance();  // '.'
                advance();  // load / store
                advance();  // '('
                std::vector<std::unique_ptr<Expression>> memArgs;
                if (!peek().is(TokenType::PUNCTUATOR_RPAREN)) {
                    while (true) {
                        auto arg = parseExpression();
                        if (!arg) return nullptr;
                        memArgs.push_back(std::move(arg));
                        if (consume(TokenType::PUNCTUATOR_COMMA)) continue;
                        break;
                    }
                }
                if (!consume(TokenType::PUNCTUATOR_RPAREN)) {
                    addError("Expected ')' after " + typeName + "." + opName + " arguments");
                    return nullptr;
                }
                return std::make_unique<CallExpression>(typeName + "." + opName, std::move(memArgs), peek(-1).location);
            }
        }
    }
    
    if (consume(TokenType::NUMBER_LITERAL)) {
        int64_t value = std::stoll(peek(-1).text);
        return std::make_unique<NumberLiteral>(value, peek(-1).location);
    }
    
    if (consume(TokenType::LONG_LITERAL)) {
        int64_t value = std::stoll(peek(-1).text);
        return std::make_unique<NumberLiteral>(value, peek(-1).location);
    }
    
    if (consume(TokenType::FLOAT_LITERAL)) {
        double value = std::stod(peek(-1).text);
        return std::make_unique<FloatLiteral>(value, peek(-1).location);
    }
    
    if (consume(TokenType::KEYWORD_TRUE)) {
        return std::make_unique<BooleanLiteral>(true, peek(-1).location);
    }
    
    if (consume(TokenType::KEYWORD_FALSE)) {
        return std::make_unique<BooleanLiteral>(false, peek(-1).location);
    }
    
    // null → a null pointer literal (used in FFI context: `if p != null`)
    if (consume(TokenType::KEYWORD_NULL)) {
        // Represent as a NumberLiteral with value 0 — the codegen layer
        // will produce ConstantPointerNull when the target type is PTR.
        // For simplicity, we use a NumberLiteral(0) which coerces to
        // null pointer when assigned to a ptr variable or compared.
        return std::make_unique<NumberLiteral>(0, peek(-1).location);
    }
    
    if (consume(TokenType::STRING_LITERAL)) {
        std::string value = peek(-1).text;
        return std::make_unique<StringLiteral>(value, peek(-1).location);
    }
    
    if (peek().is(TokenType::PUNCTUATOR_LBRACKET)) {
        return parseArrayLiteral();
    }
    
    if (consume(TokenType::KEYWORD_INPUT)) {
        SourceLocation loc = peek(-1).location;
        
        if (!consume(TokenType::PUNCTUATOR_LPAREN)) {
            addError("Expected '(' after 'input'");
            return nullptr;
        }
        
        std::vector<std::unique_ptr<Expression>> args;
        if (!peek().is(TokenType::PUNCTUATOR_RPAREN)) {
            auto prompt = parseExpression();
            if (!prompt) return nullptr;
            args.push_back(std::move(prompt));
        }
        
        if (!consume(TokenType::PUNCTUATOR_RPAREN)) {
            addError("Expected ')' after 'input('");
            return nullptr;
        }
        
        return std::make_unique<CallExpression>("input", std::move(args), loc);
    }

    // fnptr(fn_name) — take the address of a user-defined or FFI-declared
    // function, producing a callable pointer that can be passed to C
    // (e.g. qsort(data, n, size, fnptr(compare))). 'fnptr' is a lexer keyword,
    // so it must be handled here and not in the identifier branch. The
    // codegen layer resolves the name against the module's functions.
    if (consume(TokenType::KEYWORD_FNPTR)) {
        SourceLocation loc = peek(-1).location;
        if (!consume(TokenType::PUNCTUATOR_LPAREN)) {
            addError("Expected '(' after 'fnptr'");
            return nullptr;
        }
        std::string targetName;
        if (consume(TokenType::IDENTIFIER)) {
            targetName = peek(-1).text;
        } else if (consume(TokenType::STRING_LITERAL)) {
            targetName = peek(-1).text;
        } else {
            addError("fnptr() expects a function name");
            return nullptr;
        }
        if (!consume(TokenType::PUNCTUATOR_RPAREN)) {
            addError("Expected ')' after fnptr argument");
            return nullptr;
        }
        std::vector<std::unique_ptr<Expression>> args;
        args.push_back(std::make_unique<StringLiteral>(targetName, loc));
        return std::make_unique<CallExpression>("fnptr", std::move(args), loc);
    }
    
    if (consume(TokenType::PUNCTUATOR_LPAREN)) {
        auto expr = parseExpression();
        if (!consume(TokenType::PUNCTUATOR_RPAREN)) {
            addError("Expected ')' after expression");
            return nullptr;
        }
        return expr;
    }
    
    if (consume(TokenType::IDENTIFIER)) {
        std::string name = peek(-1).text;
        SourceLocation loc = peek(-1).location;

        std::string blockName;

        // 支持 block.function() 语法（使用点号）
        if (consume(TokenType::PUNCTUATOR_DOT)) {
            blockName = name;
            // The member name may itself be a keyword-like token — notably
            // `cstr.string(...)`, where `string` lexes as KEYWORD_STRING.
            if (!consume(TokenType::IDENTIFIER) && !consume(TokenType::KEYWORD_STRING)) {
                addError("Expected function name after block name '.'");
                return nullptr;
            }
            name = peek(-1).text;

            // Handle api.txt input/camera member access patterns
            // mouse.x, mouse.y, mouse.dx, mouse.dy, mouse.left, mouse.right, mouse.middle, mouse.wheel
            // keyboard.w/a/s/d/space/shift/ctrl
            if (blockName == "mouse" || blockName == "keyboard") {
                // These are property accesses (no parens), generate special CallExpression
                std::string specialName = "__" + blockName + "_" + name;
                std::vector<std::unique_ptr<Expression>> noArgs;
                auto result = std::make_unique<CallExpression>(specialName, std::move(noArgs), loc);
                return parsePostfix(std::move(result));
            }

            // camera.move.forward(d), camera.move.backward(d), etc.
            // camera.look(yaw=..., pitch=...)
            if (blockName == "camera" && name == "move") {
                if (consume(TokenType::PUNCTUATOR_DOT)) {
                    if (!consume(TokenType::IDENTIFIER)) {
                        addError("Expected direction after 'camera.move.'");
                        return nullptr;
                    }
                    std::string dir = peek(-1).text;
                    if (!consume(TokenType::PUNCTUATOR_LPAREN)) {
                        addError("Expected '(' after camera.move." + dir);
                        return nullptr;
                    }
                    auto arg = parseExpression();
                    if (!consume(TokenType::PUNCTUATOR_RPAREN)) {
                        addError("Expected ')' after camera.move." + dir + " argument");
                        return nullptr;
                    }
                    std::vector<std::unique_ptr<Expression>> args;
                    if (arg) args.push_back(std::move(arg));
                    std::string specialName = "__camera_move_" + dir;
                    auto result = std::make_unique<CallExpression>(specialName, std::move(args), loc);
                    return parsePostfix(std::move(result));
                }
            }

            // camera.look(yaw=..., pitch=...) — parse two arguments
            if (blockName == "camera" && name == "look") {
                if (!consume(TokenType::PUNCTUATOR_LPAREN)) {
                    addError("Expected '(' after camera.look");
                    return nullptr;
                }
                // Parse named args: yaw=expr, pitch=expr (order may vary)
                std::unique_ptr<Expression> yawArg, pitchArg;
                while (!isAtEnd() && !peek().is(TokenType::PUNCTUATOR_RPAREN)) {
                    if (peek().is(TokenType::IDENTIFIER) && peek(1).is(TokenType::PUNCTUATOR_EQUAL)) {
                        std::string argName = peek().text;
                        advance();  // consume identifier
                        advance();  // consume '='
                        auto val = parseExpression();
                        if (argName == "yaw") yawArg = std::move(val);
                        else if (argName == "pitch") pitchArg = std::move(val);
                    } else {
                        // positional arg fallback
                        auto val = parseExpression();
                        if (!yawArg) yawArg = std::move(val);
                        else if (!pitchArg) pitchArg = std::move(val);
                    }
                    if (peek().is(TokenType::PUNCTUATOR_COMMA)) advance();
                }
                if (!consume(TokenType::PUNCTUATOR_RPAREN)) {
                    addError("Expected ')' after camera.look arguments");
                    return nullptr;
                }
                std::vector<std::unique_ptr<Expression>> args;
                if (yawArg) args.push_back(std::move(yawArg));
                else args.push_back(std::make_unique<NumberLiteral>(0, loc));
                if (pitchArg) args.push_back(std::move(pitchArg));
                else args.push_back(std::make_unique<NumberLiteral>(0, loc));
                auto result = std::make_unique<CallExpression>("__camera_look", std::move(args), loc);
                return parsePostfix(std::move(result));
            }
        }
        // 兼容旧的 ns:name() 语法（使用冒号）
        else if (consume(TokenType::PUNCTUATOR_COLON)) {
            blockName = name;
            if (!consume(TokenType::IDENTIFIER)) {
                addError("Expected function name after namespace ':'");
                return nullptr;
            }
            name = peek(-1).text;
        }
        
        if (consume(TokenType::PUNCTUATOR_LPAREN)) {
            std::vector<std::unique_ptr<Expression>> args;
            
            if (!peek().is(TokenType::PUNCTUATOR_RPAREN)) {
                while (true) {
                    auto arg = parseExpression();
                    if (arg) {
                        args.push_back(std::move(arg));
                    } else {
                        return nullptr;
                    }
                    
                    if (consume(TokenType::PUNCTUATOR_COMMA)) {
                        continue;
                    }
                    break;
                }
            }
            
            if (!consume(TokenType::PUNCTUATOR_RPAREN)) {
                addError("Expected ')' after function arguments");
                return nullptr;
            }
            
            std::unique_ptr<Expression> result;
            if (blockName.empty()) {
                result = std::make_unique<CallExpression>(name, std::move(args), loc);
            } else {
                result = std::make_unique<CallExpression>(name, blockName, std::move(args), loc);
            }
            return parsePostfix(std::move(result));
        }
        
        if (consume(TokenType::PUNCTUATOR_LBRACKET)) {
            auto startExpr = parseExpression();
            if (!startExpr) {
                addError("Expected expression for array range start");
                return nullptr;
            }
            
            if (!consume(TokenType::PUNCTUATOR_DOT_DOT_DOT)) {
                if (!consume(TokenType::PUNCTUATOR_RBRACKET)) {
                    addError("Expected ']' after array index");
                    return nullptr;
                }
                auto varExpr = std::make_unique<VariableExpression>(name, loc);
                return std::make_unique<ArrayIndexExpression>(std::move(varExpr), std::move(startExpr), loc);
            }
            
            auto endExpr = parseExpression();
            if (!endExpr) {
                addError("Expected expression for array range end");
                return nullptr;
            }
            
            if (!consume(TokenType::PUNCTUATOR_RBRACKET)) {
                addError("Expected ']' after array range");
                return nullptr;
            }
            
            auto varExprForRange = std::make_unique<VariableExpression>(name, loc);
            return std::make_unique<ArrayRangeExpression>(std::move(varExprForRange), std::move(startExpr), std::move(endExpr), loc);
        }
        
        auto varExpr = std::make_unique<VariableExpression>(name, loc);
        return parsePostfix(std::move(varExpr));
    }
    
    addError("Expected expression, got: " + peek().toString());
    return nullptr;
}

std::unique_ptr<Expression> Parser::parseArrayLiteral() {
    SourceLocation loc = peek().location;
    
    if (!consume(TokenType::PUNCTUATOR_LBRACKET)) {
        return nullptr;
    }
    
    if (peek().is(TokenType::PUNCTUATOR_RBRACKET)) {
        advance();
        return std::make_unique<ArrayLiteral>(std::vector<std::unique_ptr<Expression>>(), loc);
    }
    
    auto firstExpr = parseExpression();
    if (!firstExpr) {
        return nullptr;
    }
    
    if (consume(TokenType::PUNCTUATOR_DOT_DOT_DOT)) {
        auto endExpr = parseExpression();
        if (!endExpr) {
            addError("Expected expression after '...' in range");
            return nullptr;
        }
        
        if (!consume(TokenType::PUNCTUATOR_RBRACKET)) {
            addError("Expected ']' after range");
            return nullptr;
        }
        
        return std::make_unique<ArrayLiteral>(std::move(firstExpr), std::move(endExpr), loc);
    }
    
    std::vector<std::unique_ptr<Expression>> elements;
    elements.push_back(std::move(firstExpr));
    
    while (consume(TokenType::PUNCTUATOR_COMMA)) {
        auto elem = parseExpression();
        if (!elem) {
            return nullptr;
        }
        elements.push_back(std::move(elem));
    }
    
    if (!consume(TokenType::PUNCTUATOR_RBRACKET)) {
        addError("Expected ']' after array elements");
        return nullptr;
    }
    
    return std::make_unique<ArrayLiteral>(std::move(elements), loc);
}

std::unique_ptr<Expression> Parser::parsePostfix(std::unique_ptr<Expression> expr) {
    while (peek().is(TokenType::PUNCTUATOR_LBRACKET)) {
        advance();
        auto indexExpr = parseExpression();
        if (!indexExpr) {
            return nullptr;
        }
        
        if (consume(TokenType::PUNCTUATOR_DOT_DOT_DOT)) {
            auto endExpr = parseExpression();
            if (!endExpr) {
                addError("Expected expression after '...' in array slice");
                return nullptr;
            }
            
            if (!consume(TokenType::PUNCTUATOR_RBRACKET)) {
                addError("Expected ']' after array slice");
                return nullptr;
            }
            
            expr = std::make_unique<ArrayRangeExpression>(std::move(expr), std::move(indexExpr), std::move(endExpr), expr->location);
            continue;
        }
        
        if (!consume(TokenType::PUNCTUATOR_RBRACKET)) {
            addError("Expected ']' after array index");
            return nullptr;
        }
        
        expr = std::make_unique<ArrayIndexExpression>(std::move(expr), std::move(indexExpr), expr->location);
    }
    
    // Suffix x++ / x--: value = the old value.
    if (peek().is(TokenType::PUNCTUATOR_INCREMENT) || peek().is(TokenType::PUNCTUATOR_DECREMENT)) {
        bool inc = peek().is(TokenType::PUNCTUATOR_INCREMENT);
        advance();
        if (!dynamic_cast<VariableExpression*>(expr.get()) &&
            !dynamic_cast<ArrayIndexExpression*>(expr.get())) {
            addError(std::string(inc ? "++" : "--") + " needs a variable or an array element");
            return nullptr;
        }
        expr = std::make_unique<UpdateExpression>(std::move(expr), inc, true, peek().location);
    }
    
    return expr;
}

std::unique_ptr<ImportStatement> Parser::parseImportStatement() {
    SourceLocation loc = peek().location;
    
    if (!consume(TokenType::KEYWORD_IMPORT) && !consume(TokenType::KEYWORD_PERCENT_IMPORT)) {
        return nullptr;
    }
    
    if (!consume(TokenType::STRING_LITERAL)) {
        addError("Expected string literal after 'import'");
        return nullptr;
    }
    
    std::string name = peek(-1).text;
    
    std::string path;
    ImportType type = ImportType::MOD;
    
    size_t lastDot = name.find_last_of('.');
    if (lastDot != std::string::npos && lastDot < name.length() - 1) {
        std::string ext = name.substr(lastDot);
        if (ext == ".xfmod") {
            type = ImportType::MOD;
            path = "mods/" + name;
        } else if (ext == ".xfw") {
            type = ImportType::XFW;
            path = "libs/" + name;
        } else {
            type = ImportType::FILE;
            path = name;
        }
    } else {
        path = "mods/" + name + ".xfmod";
    }
    
    // The mods system was removed in 1.0.0-a.18-rc2; mod imports are no longer
    // accepted in any form.
    if (type == ImportType::MOD) {
        addError("The mods system has been removed; '%import \"" + name + "\"' is no longer supported. Only .xfw library imports remain");
        return nullptr;
    }
    
    return std::make_unique<ImportStatement>(name, path, type, loc);
}

std::string Parser::statementTypeToString(Statement* stmt) {
    if (dynamic_cast<PrintStatement*>(stmt)) return "print";
    if (dynamic_cast<AssignmentStatement*>(stmt)) return "assignment";
    if (dynamic_cast<WhileStatement*>(stmt)) return "while";
    if (dynamic_cast<IfStatement*>(stmt)) return "if";
    if (dynamic_cast<BreakStatement*>(stmt)) return "break";
    if (dynamic_cast<ReturnStatement*>(stmt)) return "return";
    if (dynamic_cast<BlockStatement*>(stmt)) return "block";
    if (dynamic_cast<ImportStatement*>(stmt)) return "import";
    return "unknown";
}

}

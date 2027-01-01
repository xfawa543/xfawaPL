#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <cstring>
#include <cstdio>
#include <regex>
#include <filesystem>

#include "os/os.h"
#include "xfawa_types.h"
#include "xfawa_ast.h"
#include "xfawa_lexer.h"
#include "xfawa_parser.h"
#include "xfawa_llvm_codegen.h"
#include "xfawa_config.h"
#include "xfawa_error.h"
#include "xfawa_ast_transform.h"
#include "xfawa_semantic_analyzer.h"
#include "xfawa_xfw.h"
#include "xfawa_transpiler.h"

static int g_debug = 0;
static bool g_keep_temp = false;
static bool g_emit_llvm = false;
static bool g_emit_asm = false;
static bool g_use_config = true;
static xfawa::OptimizationLevel g_opt_level = xfawa::OptimizationLevel::O2;
static bool g_opt_level_set = false;
static bool g_transpile_c = false;
static bool g_transpile_cpp = false;

namespace xfawa {
    int g_debug_global = 0;
}

const char* COMPILER_VERSION = "1.0.0-a.18";

static xfawa::LogLanguage g_log_language = xfawa::LogLanguage::EN;

static const char* utf8(const char8_t* text) {
    return reinterpret_cast<const char*>(text);
}

xfawa::ErrorSystem* xfawa::ErrorReporter::instance = nullptr;

std::string readFile(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) {
        if (g_log_language == xfawa::LogLanguage::ZH) {
            std::cerr << utf8(u8"\u9519\u8bef\uff1a\u65e0\u6cd5\u6253\u5f00\u6587\u4ef6 ") << path << std::endl;
        } else {
            std::cerr << "Error: Could not open file " << path << std::endl;
        }
        return "";
    }
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

bool ensureDirectoryExists(const std::string& dirPath) {
    return os::ensureDirectory(dirPath);
}

void printUsage(const char* programName) {
    if (g_log_language == xfawa::LogLanguage::ZH) {
        printf("%s%s%s", utf8(u8"\u7528\u6cd5\uff1a"), programName, utf8(u8" [\u9009\u9879] <\u8f93\u5165\u6587\u4ef6>\n"));
        printf("%s", utf8(u8"\u9009\u9879\uff1a\n"));
        printf("%s", utf8(u8"  -o, --output <file>    \u6307\u5b9a\u8f93\u51fa\u6587\u4ef6\u540d\n"));
        printf("%s", utf8(u8"  -d, --debug            \u542f\u7528\u8c03\u8bd5\u8f93\u51fa\n"));
        printf("%s", utf8(u8"  -k, --keep             \u4fdd\u7559\u4e34\u65f6\u6587\u4ef6\n"));
        printf("%s", utf8(u8"  --emit-llvm            \u8f93\u51fa LLVM IR (.ll \u6587\u4ef6)\n"));
        printf("%s", utf8(u8"  --emit-asm             \u8f93\u51fa\u6c47\u7f16\u6587\u4ef6 (.asm \u6587\u4ef6)\n"));
        printf("%s", utf8(u8"  --transpile-c          \u8f6c\u8bd1\u4e3a C \u4ee3\u7801 (\u5b9e\u9a8c\u6027)\n"));
        printf("%s", utf8(u8"  --transpile-cpp        \u8f6c\u8bd1\u4e3a C++ \u4ee3\u7801 (\u5b9e\u9a8c\u6027)\n"));
        printf("%s", utf8(u8"  -O0                    \u5173\u95ed\u4f18\u5316\uff08\u7528\u4e8e\u8c03\u8bd5\uff09\n"));
        printf("%s", utf8(u8"  -O1                    \u542f\u7528\u57fa\u7840\u4f18\u5316\n"));
        printf("%s", utf8(u8"  -O2                    \u542f\u7528\u6807\u51c6\u4f18\u5316\uff08\u9ed8\u8ba4\uff09\n"));
        printf("%s", utf8(u8"  -O3                    \u542f\u7528\u6fc0\u8fdb\u4f18\u5316\n"));
        printf("%s", utf8(u8"  -c, --config <file>    \u6307\u5b9a\u914d\u7f6e\u6587\u4ef6\n"));
        printf("%s", utf8(u8"  -n, --no-config        \u4e0d\u4f7f\u7528\u914d\u7f6e\u6587\u4ef6\n"));
        printf("%s", utf8(u8"  -v, --version          \u663e\u793a\u7f16\u8bd1\u5668\u7248\u672c\n"));
        printf("%s", utf8(u8"  -h, --help             \u663e\u793a\u5e2e\u52a9\u4fe1\u606f\n"));
    } else {
        printf("Usage: %s [options] <input_file>\n", programName);
        printf("Options:\n");
        printf("  -o, --output <file>    Specify output file name\n");
        printf("  -d, --debug            Enable debug output\n");
        printf("  -k, --keep             Keep temporary files\n");
        printf("  --emit-llvm            Emit LLVM IR (.ll file)\n");
        printf("  --emit-asm             Emit assembly (.asm file)\n");
        printf("  --transpile-c          Transpile to C code (experimental)\n");
        printf("  --transpile-cpp        Transpile to C++ code (experimental)\n");
        printf("  -O0                    Disable optimization (for debugging)\n");
        printf("  -O1                    Enable basic optimization\n");
        printf("  -O2                    Enable standard optimization (default)\n");
        printf("  -O3                    Enable aggressive optimization\n");
        printf("  -c, --config <file>    Specify config file\n");
        printf("  -n, --no-config        Don't use config file\n");
        printf("  -v, --version          Show compiler version\n");
        printf("  -h, --help             Show this help message\n");
    }
    printf("\n");
}

/* Query the render-core DLL dynamically: -v must work even when the DLL is
 * absent, so the version comes from LoadLibrary/GetProcAddress through the
 * os layer -- never from an import-table link. */
static void printXraphicsVersionLine(bool zh) {
    std::string exe = os::exePath();
    std::filesystem::path dll = exe.empty()
        ? std::filesystem::path("xraphics.dll")
        : std::filesystem::path(exe).parent_path() / "internal" / "xraphics.dll";
    void* lib = os::loadLibrary(dll.string());
    std::string ver;
    if (lib) {
        typedef const char* (*XraphicsVersionFn)(void);
        XraphicsVersionFn fn = (XraphicsVersionFn)os::librarySymbol(lib, "xraphics_version");
        if (fn) ver = fn(); /* copy before FreeLibrary: the string lives in the DLL */
    }
    if (zh) {
        if (!ver.empty()) printf("%sxraphics.dll %s\n", utf8(u8"\u6e32\u67d3\u6838\u5fc3\uff1a"), ver.c_str());
        else printf("%s\n", utf8(u8"\u6e32\u67d3\u6838\u5fc3\uff1axraphics.dll \u672a\u627e\u5230"));
    } else {
        if (!ver.empty()) printf("Render core: xraphics.dll %s\n", ver.c_str());
        else printf("Render core: xraphics.dll not found\n");
    }
    if (lib) os::freeLibrary(lib);
}

void printVersion() {
    if (g_log_language == xfawa::LogLanguage::ZH) {
        printf("%s\n", utf8(u8"xfawaPL \u7f16\u8bd1\u5668"));
        printf("%s%s\n", utf8(u8"\u7248\u672c\uff1a"), COMPILER_VERSION);
        printf("%s\n", utf8(u8"\u540e\u7aef\uff1aLLVM 21.1.8"));
        printXraphicsVersionLine(true);
    } else {
        printf("xfawaPL Compiler\n");
        printf("Version: %s\n", COMPILER_VERSION);
        printf("Backend: LLVM 21.1.8\n");
        printXraphicsVersionLine(false);
    }
}

void printConfig(const xfawa::CompilerConfig& config) {
    if (config.log_language == xfawa::LogLanguage::ZH) {
        std::cout << utf8(u8"\u5f53\u524d\u914d\u7f6e\uff1a") << std::endl;
        std::cout << utf8(u8"  \u8c03\u8bd5\u4fe1\u606f\uff1a") << (config.debug_info ? utf8(u8"\u662f") : utf8(u8"\u5426")) << std::endl;
        std::cout << utf8(u8"  \u8b66\u544a\uff1a") << (config.warnings ? utf8(u8"\u662f") : utf8(u8"\u5426")) << std::endl;
        std::cout << utf8(u8"  \u663e\u793a\u8b66\u544a\u7c7b\u578b\uff1a") << (config.show_warning_types ? utf8(u8"\u662f") : utf8(u8"\u5426")) << std::endl;
        std::cout << utf8(u8"  Xraphics \u65e5\u5fd7\uff1a") << (config.xraphics_log ? utf8(u8"\u662f") : utf8(u8"\u5426")) << std::endl;
        std::cout << utf8(u8"  \u8f93\u51fa LLVM IR\uff1a") << (config.emit_ll ? utf8(u8"\u662f") : utf8(u8"\u5426")) << std::endl;
        std::cout << utf8(u8"  \u8f93\u51fa\u6c47\u7f16\uff1a") << (config.emit_asm ? utf8(u8"\u662f") : utf8(u8"\u5426")) << std::endl;
        std::cout << utf8(u8"  \u4f18\u5316\u7b49\u7ea7\uff1a") << "O" << static_cast<int>(config.opt_level) << std::endl;
        std::cout << utf8(u8"  \u65e5\u5fd7\u8bed\u8a00\uff1a") << utf8(u8"\u4e2d\u6587") << std::endl;
        std::cout << utf8(u8"  \u8f93\u51fa\u76ee\u5f55\uff1a") << config.output_dir << std::endl;
        std::cout << utf8(u8"  \u4e2d\u95f4\u6587\u4ef6\u76ee\u5f55\uff1a") << config.intermediate_dir << std::endl;
    } else {
        std::cout << "Configuration:" << std::endl;
        std::cout << "  Debug info: " << (config.debug_info ? "yes" : "no") << std::endl;
        std::cout << "  Warnings: " << (config.warnings ? "yes" : "no") << std::endl;
        std::cout << "  Show warning types: " << (config.show_warning_types ? "yes" : "no") << std::endl;
        std::cout << "  Xraphics log: " << (config.xraphics_log ? "yes" : "no") << std::endl;
        std::cout << "  Emit LLVM IR: " << (config.emit_ll ? "yes" : "no") << std::endl;
        std::cout << "  Emit ASM: " << (config.emit_asm ? "yes" : "no") << std::endl;
        std::cout << "  Optimization level: O" << static_cast<int>(config.opt_level) << std::endl;
        std::cout << "  Log language: " << "English" << std::endl;
        std::cout << "  Output directory: " << config.output_dir << std::endl;
        std::cout << "  Intermediate directory: " << config.intermediate_dir << std::endl;
    }
}

// Extract xfw library imports
std::vector<std::string> extractXfwImports(const std::string& source) {
    std::vector<std::string> libs;
    std::regex importRegex("%import\\s+\"([^\"]+\\.xfw)\"");
    
    std::sregex_iterator it(source.begin(), source.end(), importRegex);
    std::sregex_iterator end;
    
    while (it != end) {
        std::string libName = (*it)[1].str();
        libs.push_back(libName);
        ++it;
    }
    
    return libs;
}

// Process xfw library imports
bool processXfw(xfawa::XfwSystem& xfwSystem, const std::string& source) {
    std::vector<std::string> xfwImports = extractXfwImports(source);
    
    if (xfwImports.empty()) {
        return true;
    }
    
    if (g_debug) {
        std::cout << "[debug] Found " << xfwImports.size() << " xfw library import(s)" << std::endl;
        for (const auto& lib : xfwImports) {
            std::cout << "[debug]   - " << lib << std::endl;
        }
    }
    
    for (const auto& libName : xfwImports) {
        if (!xfwSystem.loadLibrary(libName)) {
            xfawa::ErrorReporter::get().addModError(0, 0, "Failed to load xfw library: " + libName);
            for (const auto& err : xfwSystem.getErrors()) {
                xfawa::ErrorReporter::get().addModError(0, 0, err);
            }
            return false;
        }
        
        if (g_debug) {
            std::cout << "[debug] Loaded xfw library: " << libName << std::endl;
            std::cout << "[debug]   Exported functions: " << xfwSystem.getExportedFunctions().size() << std::endl;
            std::cout << "[debug]   Exported classes: " << xfwSystem.getExportedClasses().size() << std::endl;
        }
    }
    
    return true;
}

// Inject xfw library functions into source code
std::string injectXfwFunctions(const xfawa::XfwSystem& xfwSystem, const std::string& source) {
    if (xfwSystem.getExportedFunctions().empty()) {
        return source;
    }
    
    std::string xfwFuncsCode;
    xfwFuncsCode += "\n#_xfw_funcs {\n";
    
    // Inject all functions (both with namespace and internal)
    for (const auto& func : xfwSystem.getExportedFunctions()) {
        std::string funcCode;
        
        if (!func.ns.empty()) {
            // Function with namespace
            funcCode = "    fn " + func.ns + ":" + func.name + "(";
        } else {
            // Internal function (no namespace)
            funcCode = "    fn " + func.name + "(";
        }
        
        // Add parameters
        for (size_t i = 0; i < func.params.size(); i++) {
            funcCode += func.params[i];
            if (i < func.params.size() - 1) {
                funcCode += ", ";
            }
        }
        
        funcCode += ") { " + func.body + " }\n";
        xfwFuncsCode += funcCode;
        
        if (g_debug) {
            if (!func.ns.empty()) {
                std::cout << "[debug] Injecting xfw function: " << func.ns << ":" << func.name << std::endl;
            } else {
                std::cout << "[debug] Injecting xfw internal function: " << func.name << std::endl;
            }
            if (func.hasWindowCode) {
                std::cout << "[debug]   (contains window helper code)" << std::endl;
            }
        }
    }
    
    xfwFuncsCode += "}\n";
    
    return xfwFuncsCode + source;
}

int main(int argc, char** argv) {
    os::consoleUtf8(); /* the compiler's own Chinese output wants a UTF-8 console */
    xfawa::ErrorReporter::initialize();

    std::string inputFile;
    std::string outputFile = "";
    std::string configFile;
    std::vector<std::string> linkLibraries;  // --link <name> libraries
    
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--link") == 0) {
            if (i + 1 < argc) {
                linkLibraries.push_back(argv[i + 1]);
                i++;
            }
        } else if (strcmp(argv[i], "-o") == 0 || strcmp(argv[i], "--output") == 0) {
            if (i + 1 < argc) {
                outputFile = argv[i + 1];
                i++;
            }
        } else if (strcmp(argv[i], "-d") == 0 || strcmp(argv[i], "--debug") == 0) {
            g_debug = 1;
            xfawa::g_debug_global = 1;
        } else if (strcmp(argv[i], "-k") == 0 || strcmp(argv[i], "--keep") == 0) {
            g_keep_temp = true;
        } else if (strcmp(argv[i], "--emit-llvm") == 0 || strcmp(argv[i], "--emit-ll") == 0) {
            g_emit_llvm = true;
        } else if (strcmp(argv[i], "--emit-asm") == 0) {
            g_emit_asm = true;
        } else if (strcmp(argv[i], "-O0") == 0) {
            g_opt_level = xfawa::OptimizationLevel::O0;
            g_opt_level_set = true;
        } else if (strcmp(argv[i], "-O1") == 0) {
            g_opt_level = xfawa::OptimizationLevel::O1;
            g_opt_level_set = true;
        } else if (strcmp(argv[i], "-O2") == 0) {
            g_opt_level = xfawa::OptimizationLevel::O2;
            g_opt_level_set = true;
        } else if (strcmp(argv[i], "-O3") == 0) {
            g_opt_level = xfawa::OptimizationLevel::O3;
            g_opt_level_set = true;
        } else if (strcmp(argv[i], "--transpile-c") == 0) {
            g_transpile_c = true;
        } else if (strcmp(argv[i], "--transpile-cpp") == 0) {
            g_transpile_cpp = true;
        } else if (strcmp(argv[i], "-c") == 0 || strcmp(argv[i], "--config") == 0) {
            if (i + 1 < argc) {
                configFile = argv[i + 1];
                i++;
            }
        } else if (strcmp(argv[i], "-n") == 0 || strcmp(argv[i], "--no-config") == 0) {
            g_use_config = false;
        } else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--version") == 0) {
            printVersion();
            xfawa::ErrorReporter::cleanup();
            return 0;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            printUsage(argv[0]);
            xfawa::ErrorReporter::cleanup();
            return 0;
        } else if (argv[i][0] != '-') {
            inputFile = argv[i];
        }
    }
    
    if (inputFile.empty()) {
        if (g_log_language == xfawa::LogLanguage::ZH) {
            xfawa::ErrorReporter::get().addSyntaxError(0, 0, utf8(u8"\u672a\u6307\u5b9a\u8f93\u5165\u6587\u4ef6"));
        } else {
            xfawa::ErrorReporter::get().addSyntaxError(0, 0, "No input file specified");
        }
        printUsage(argv[0]);
        xfawa::ErrorReporter::cleanup();
        return 1;
    }
    
    xfawa::ErrorReporter::get().setCurrentFile(inputFile);
    
    xfawa::CompilerConfig config;
    if (g_use_config) {
        if (!configFile.empty()) {
            config = xfawa::ConfigLoader::loadFromFile(configFile);
        } else {
            config = xfawa::ConfigLoader::load(inputFile);
        }
        
        if (config.debug_info) {
            g_debug = 1;
            xfawa::g_debug_global = 1;
        }
        if (config.emit_ll) {
            g_emit_llvm = true;
        }
        if (config.emit_asm) {
            g_emit_asm = true;
        }
        g_log_language = config.log_language;
        
        if (g_opt_level_set) {
            config.opt_level = g_opt_level;
        }
        
        xfawa::ErrorReporter::get().setShowWarningTypes(config.show_warning_types);
        xfawa::ErrorReporter::get().setWarningsEnabled(config.warnings);
    } else {
        config.opt_level = g_opt_level;
    }
    
    if (g_debug) {
        printConfig(config);
    }
    
    ensureDirectoryExists(config.output_dir);
    ensureDirectoryExists(config.intermediate_dir);
    
    std::string source = readFile(inputFile);
    
    if (source.empty()) {
        if (g_log_language == xfawa::LogLanguage::ZH) {
            xfawa::ErrorReporter::get().addSyntaxError(0, 0, utf8(u8"输入文件为空或无法读取"));
        } else {
            xfawa::ErrorReporter::get().addSyntaxError(0, 0, "Input file is empty or could not be read");
        }
        xfawa::ErrorReporter::get().printDiagnostics();
        xfawa::ErrorReporter::cleanup();
        return 1;
    }
    
    // The mods system was removed in 1.0.0-a.18-rc2; the source is used as-is.
    // (%import "name.xfmod" is rejected by the parser with a clear message.)
    std::string processedSource = source;
    
    // Process xfw library imports
    xfawa::XfwSystem xfwSystem;
    if (!processXfw(xfwSystem, processedSource)) {
        xfawa::ErrorReporter::get().printDiagnostics();
        xfawa::ErrorReporter::cleanup();
        return 1;
    }
    
    // Inject xfw functions into source code
    processedSource = injectXfwFunctions(xfwSystem, processedSource);
    
    xfawa::Lexer lexer(processedSource);
    std::vector<xfawa::Token> tokens = lexer.tokenize();
    
    if (lexer.hasErrors()) {
        for (const auto& error : lexer.getErrors()) {
            xfawa::ErrorReporter::get().addSyntaxError(0, 0, error);
        }
        xfawa::ErrorReporter::get().printDiagnostics();
        xfawa::ErrorReporter::cleanup();
        return 1;
    }
    
    if (g_debug) {
        std::cout << "[debug] Tokens:" << std::endl;
        for (const auto& token : tokens) {
            std::cout << "  " << token.toString() << std::endl;
        }
    }
    
    xfawa::Parser parser(tokens);
    std::unique_ptr<xfawa::Program> program = parser.parseProgram();
    
    if (g_debug) {
        std::cout << "[debug] Parser errors: " << parser.getErrors().size() << std::endl;
        for (const auto& error : parser.getErrors()) {
            std::cout << "[debug]   - " << error << std::endl;
        }
    }
    
    if (parser.hasErrors()) {
        for (const auto& error : parser.getErrors()) {
            xfawa::ErrorReporter::get().addSyntaxError(0, 0, error);
        }
        xfawa::ErrorReporter::get().printDiagnostics();
        xfawa::ErrorReporter::cleanup();
        return 1;
    }
    
    if (parser.hasWarnings()) {
        for (const auto& warning : parser.getWarnings()) {
            xfawa::ErrorReporter::get().addSyntaxWarning(0, 0, warning);
        }
    }
    
    if (!program) {
        xfawa::ErrorReporter::get().addSyntaxError(0, 0, "Failed to parse program");
        xfawa::ErrorReporter::get().printDiagnostics();
        xfawa::ErrorReporter::cleanup();
        return 1;
    }
    
    if (g_debug) {
        std::cout << "[debug] AST:" << std::endl;
        std::cout << program->toString() << std::endl;
    }
    
    // 转译器模式
    if (g_transpile_c || g_transpile_cpp) {
        xfawa::TargetLanguage targetLang = g_transpile_c ? xfawa::TargetLanguage::C : xfawa::TargetLanguage::CPP;
        xfawa::Transpiler transpiler(targetLang);
        
        std::string transpiledCode = transpiler.transpile(program.get());
        
        // 确定输出文件名
        std::string transpileOutputFile;
        if (!outputFile.empty()) {
            transpileOutputFile = outputFile;
        } else {
            // 根据目标语言生成默认文件名
            std::filesystem::path inputPath(inputFile);
            std::string baseName = inputPath.stem().string();
            if (g_transpile_c) {
                transpileOutputFile = baseName + ".c";
            } else {
                transpileOutputFile = baseName + ".cpp";
            }
        }
        
        // 写入转译后的代码
        std::ofstream outFile(transpileOutputFile);
        if (!outFile.is_open()) {
            if (g_log_language == xfawa::LogLanguage::ZH) {
                xfawa::ErrorReporter::get().addSyntaxError(0, 0, utf8(u8"\u65e0\u6cd5\u5199\u5165\u8f6c\u8bd1\u8f93\u51fa\u6587\u4ef6"));
            } else {
                xfawa::ErrorReporter::get().addSyntaxError(0, 0, "Failed to write transpiled output file");
            }
            xfawa::ErrorReporter::get().printDiagnostics();
            xfawa::ErrorReporter::cleanup();
            return 1;
        }
        
        outFile << transpiledCode;
        outFile.close();
        
        if (g_log_language == xfawa::LogLanguage::ZH) {
            std::cout << utf8(u8"\u8f6c\u8bd1\u6210\u529f\uff0c\u8f93\u51fa\u6587\u4ef6: ") << transpileOutputFile << std::endl;
        } else {
            std::cout << "Transpilation successful, output file: " << transpileOutputFile << std::endl;
        }
        
        if (g_debug) {
            std::cout << "[debug] Transpiled code:" << std::endl;
            std::cout << transpiledCode << std::endl;
        }
        
        xfawa::ErrorReporter::cleanup();
        return 0;
    }
    
    xfawa::ASTTransformer transformer;
    transformer.setErrorSystem(&xfawa::ErrorReporter::get());
    
    if (!transformer.transform(program.get())) {
        xfawa::ErrorReporter::get().printDiagnostics();
        xfawa::ErrorReporter::cleanup();
        return 1;
    }
    
    xfawa::SemanticAnalyzer semanticAnalyzer;
    semanticAnalyzer.setXfwSystem(&xfwSystem);
    if (!semanticAnalyzer.analyze(program.get())) {
        for (const auto& error : semanticAnalyzer.getErrors()) {
            xfawa::ErrorReporter::get().addSyntaxError(0, 0, error);
        }
        xfawa::ErrorReporter::get().printDiagnostics();
        xfawa::ErrorReporter::cleanup();
        return 1;
    }
    
    if (semanticAnalyzer.hasWarnings()) {
        for (const auto& warning : semanticAnalyzer.getWarnings()) {
            xfawa::ErrorReporter::get().addSyntaxWarning(0, 0, warning);
        }
    }
    
    xfawa::LLVMCodegen::initializeTargets();
    
    llvm::LLVMContext context;
    std::unique_ptr<llvm::Module> module = std::make_unique<llvm::Module>("xfawa_module", context);
    
    xfawa::LLVMCodegen codegen(context, module.get(), config.opt_level);
    codegen.setLinkLibraries(linkLibraries);
    codegen.setXraphicsLogEnabled(config.xraphics_log);
    
    if (!codegen.codegenProgram(program.get())) {
        for (const auto& error : codegen.getErrors()) {
            xfawa::ErrorReporter::get().addSyntaxError(0, 0, error);
        }
        xfawa::ErrorReporter::get().printDiagnostics();
        xfawa::ErrorReporter::cleanup();
        return 1;
    }
    
    if (!codegen.verifyModule()) {
        for (const auto& error : codegen.getErrors()) {
            xfawa::ErrorReporter::get().addSyntaxError(0, 0, error);
        }
        xfawa::ErrorReporter::get().printDiagnostics();
        xfawa::ErrorReporter::cleanup();
        return 1;
    }
    
    if (codegen.hasWarnings()) {
        for (const auto& warning : codegen.getWarnings()) {
            xfawa::ErrorReporter::get().addSyntaxWarning(0, 0, warning);
        }
    }
    
    if (g_debug) {
        module->print(llvm::outs(), nullptr);
    }
    
    std::string inputBaseName = inputFile.substr(inputFile.find_last_of("/\\") + 1);
    if (inputBaseName.find('.') != std::string::npos) {
        inputBaseName = inputBaseName.substr(0, inputBaseName.find_last_of('.'));
    }
    
    if (outputFile.empty()) {
        outputFile = config.output_dir + "/" + inputBaseName + ".exe";
    }

    std::string outputBaseName = outputFile.substr(outputFile.find_last_of("/\\") + 1);
    if (outputBaseName.find('.') != std::string::npos) {
        outputBaseName = outputBaseName.substr(0, outputBaseName.find_last_of('.'));
    }

    std::string objFile = std::filesystem::path(config.intermediate_dir)
        .append(outputBaseName + ".o").string();
    
    std::string llFile = outputBaseName + ".exe.ll";
    std::string asmFile = outputBaseName + ".exe.asm";
    
    if (!codegen.emitObjectFile(objFile, g_emit_llvm, g_emit_asm, llFile, asmFile)) {
        for (const auto& error : codegen.getErrors()) {
            xfawa::ErrorReporter::get().addSyntaxError(0, 0, error);
        }
        xfawa::ErrorReporter::get().printDiagnostics();
        xfawa::ErrorReporter::cleanup();
        return 1;
    }
    
    if (!codegen.linkExecutable(objFile, outputFile)) {
        for (const auto& error : codegen.getErrors()) {
            xfawa::ErrorReporter::get().addSyntaxError(0, 0, error);
        }
        xfawa::ErrorReporter::get().printDiagnostics();
        xfawa::ErrorReporter::cleanup();
        return 1;
    }
    
    if (!g_keep_temp) {
        std::remove(objFile.c_str());
    }
    
    if (xfawa::ErrorReporter::get().hasWarnings()) {
        xfawa::ErrorReporter::get().printDiagnostics();
    }
    
    if (g_log_language == xfawa::LogLanguage::ZH) {
        std::cout << utf8(u8"\u7f16\u8bd1\u6210\u529f\uff1a") << outputFile << std::endl;
    } else {
        std::cout << "Compilation successful: " << outputFile << std::endl;
    }
    
    xfawa::ErrorReporter::cleanup();
    return 0;
}

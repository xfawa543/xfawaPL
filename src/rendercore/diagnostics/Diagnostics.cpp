// Diagnostics.cpp — Xraphics unified diagnostic system implementation

#include "Diagnostics.h"
#include <cstdio>
#include <cstring>
#include <chrono>
#include <sstream>
#include <algorithm>

namespace xraphics {
namespace diagnostics {

// --- DiagnosticConfig Implementation ---

DiagnosticConfig DiagnosticConfig::FromEnvironment() {
    DiagnosticConfig config;
    
    // Parse XFAWA_XRAPHICS_LOG environment variable
    const char* logEnv = std::getenv("XFAWA_XRAPHICS_LOG");
    if (logEnv) {
        std::string logMode(logEnv);
        std::transform(logMode.begin(), logMode.end(), logMode.begin(), ::tolower);
        
        if (logMode == "off") {
            config.mode = DiagnosticMode::OFF;
            config.minLevel = LogLevel::ERROR;
        } else if (logMode == "error") {
            config.mode = DiagnosticMode::ERROR;
            config.minLevel = LogLevel::ERROR;
        } else if (logMode == "normal") {
            config.mode = DiagnosticMode::NORMAL;
            config.minLevel = LogLevel::INFO;
        } else if (logMode == "debug") {
            config.mode = DiagnosticMode::DEBUG;
            config.minLevel = LogLevel::DEBUG;
        } else if (logMode == "trace") {
            config.mode = DiagnosticMode::TRACE;
            config.minLevel = LogLevel::TRACE;
        }
    }
    
    // Parse XFAWA_XRAPHICS_LOG_DIR environment variable
    const char* logDirEnv = std::getenv("XFAWA_XRAPHICS_LOG_DIR");
    if (logDirEnv) {
        config.logDirectory = logDirEnv;
    }
    
    // Parse XFAWA_XRAPHICS_VERIFY environment variable
    const char* verifyEnv = std::getenv("XFAWA_XRAPHICS_VERIFY");
    if (verifyEnv && atoi(verifyEnv) != 0) {
        config.enableValidation = true;
    }
    
    // Parse XFAWA_XRAPHICS_REPORT environment variable
    const char* reportEnv = std::getenv("XFAWA_XRAPHICS_REPORT");
    if (reportEnv && atoi(reportEnv) != 0) {
        config.generateReportOnError = true;
        config.generateReportOnCrash = true;
    }
    
    // Set defaults based on mode
    if (config.mode == DiagnosticMode::OFF) {
        config.enableConsole = false;
        config.enableFile = false;
        config.enableRingBuffer = false;
    } else if (config.mode == DiagnosticMode::ERROR) {
        config.enableConsole = true;
        config.enableFile = true;
        config.enableRingBuffer = true;
    }
    
    // Disable performance stats in TRACE mode to reduce overhead
    if (config.mode == DiagnosticMode::TRACE) {
        config.enablePerformanceStats = false;
    }
    
    // Enable source locations in DEBUG and TRACE modes
    if (config.mode == DiagnosticMode::DEBUG || config.mode == DiagnosticMode::TRACE) {
        config.includeSourceLocations = true;
    }
    
    return config;
}

// --- Diagnostics Implementation ---

Diagnostics::Diagnostics()
    : initialized_(false)
    , ringBuffer_(512)
    , errorRingBuffer_(128)
    , platform_(nullptr)
    , startTimeMs_(0)
    , logFile_(nullptr) {
}

Diagnostics::~Diagnostics() {
    Shutdown();
}

Diagnostics& Diagnostics::GetInstance() {
    static Diagnostics instance;
    return instance;
}

bool Diagnostics::Initialize() {
    if (initialized_) {
        return true;
    }
    
    // Load configuration from environment
    config_ = DiagnosticConfig::FromEnvironment();
    
    // Initialize platform adapter
    platform_ = DiagnosticPlatformGlobal::CreatePlatformAdapter();
    if (!platform_) {
        return false;
    }
    
    if (!platform_->Initialize()) {
        return false;
    }
    
    // Record start time
    startTimeMs_ = platform_->GetTimestampMs();
    
    // Install crash handlers if enabled
    if (config_.generateReportOnCrash) {
        InstallCrashHandlers();
    }
    
    // Open log file if file output is enabled
    if (config_.enableFile) {
        EnsureLogFileOpen();
    }
    
    initialized_ = true;
    
    // Log initialization
    LogSystemInfo("Diagnostic system initialized");
    LogEngineInfo("Xraphics version: 1.3pre");
    
    return true;
}

void Diagnostics::Shutdown() {
    if (!initialized_) {
        return;
    }
    
    // Close log file
    CloseLogFile();
    
    // Uninstall crash handlers
    UninstallCrashHandlers();
    
    // Shutdown platform adapter
    if (platform_) {
        platform_->Shutdown();
    }
    
    initialized_ = false;
}

void Diagnostics::Log(LogLevel level, LogCategory category, const std::string& message) {
    if (!initialized_ || !config_.ShouldLog(level) || !config_.IsCategoryEnabled(category)) {
        return;
    }
    
    DiagnosticEvent event;
    event.timestamp = platform_ ? platform_->GetTimestampMs() - startTimeMs_ : 0;
    event.level = level;
    event.category = category;
    event.errorCode = 0;
    event.frameNumber = 0;
    event.message = message;
    
    LogEvent(event);
}

void Diagnostics::LogWithError(LogLevel level, LogCategory category, int errorCode,
                              const std::string& message) {
    if (!initialized_ || !config_.ShouldLog(level) || !config_.IsCategoryEnabled(category)) {
        return;
    }
    
    DiagnosticEvent event;
    event.timestamp = platform_ ? platform_->GetTimestampMs() - startTimeMs_ : 0;
    event.level = level;
    event.category = category;
    event.errorCode = errorCode;
    event.frameNumber = 0;
    event.message = message;
    
    LogEvent(event);
}

void Diagnostics::LogWithFrame(LogLevel level, LogCategory category, uint64_t frameNumber,
                              const std::string& message) {
    if (!initialized_ || !config_.ShouldLog(level) || !config_.IsCategoryEnabled(category)) {
        return;
    }
    
    DiagnosticEvent event;
    event.timestamp = platform_ ? platform_->GetTimestampMs() - startTimeMs_ : 0;
    event.level = level;
    event.category = category;
    event.errorCode = 0;
    event.frameNumber = frameNumber;
    event.message = message;
    
    LogEvent(event);
}

void Diagnostics::LogWithBackend(LogLevel level, LogCategory category, const std::string& backend,
                                const std::string& message) {
    if (!initialized_ || !config_.ShouldLog(level) || !config_.IsCategoryEnabled(category)) {
        return;
    }
    
    DiagnosticEvent event;
    event.timestamp = platform_ ? platform_->GetTimestampMs() - startTimeMs_ : 0;
    event.level = level;
    event.category = category;
    event.errorCode = 0;
    event.frameNumber = 0;
    event.backend = backend;
    event.message = message;
    
    LogEvent(event);
}

void Diagnostics::LogWithDetails(LogLevel level, LogCategory category,
                                const std::string& message, const std::string& details) {
    if (!initialized_ || !config_.ShouldLog(level) || !config_.IsCategoryEnabled(category)) {
        return;
    }
    
    DiagnosticEvent event;
    event.timestamp = platform_ ? platform_->GetTimestampMs() - startTimeMs_ : 0;
    event.level = level;
    event.category = category;
    event.errorCode = 0;
    event.frameNumber = 0;
    event.message = message;
    event.details = details;
    
    LogEvent(event);
}

void Diagnostics::LogEvent(const DiagnosticEvent& event) {
    // Add to ring buffer
    if (config_.enableRingBuffer) {
        ringBuffer_.Push(event);
        
        // Add to error ring buffer if it's an error or higher
        if (static_cast<uint8_t>(event.level) >= static_cast<uint8_t>(LogLevel::ERROR)) {
            errorRingBuffer_.PushError(event);
        }
    }
    
    // Update counters
    if (event.level == LogLevel::WARNING) {
        counters_.Increment(CounterType::WARNING_COUNT);
    } else if (event.level == LogLevel::ERROR) {
        counters_.Increment(CounterType::ERROR_COUNT);
    } else if (event.level == LogLevel::FATAL) {
        counters_.Increment(CounterType::FATAL_COUNT);
    }
    
    // Write to outputs
    LogInternal(event);
}

void Diagnostics::LogInternal(const DiagnosticEvent& event) {
    if (config_.enableConsole) {
        WriteToConsole(event);
    }
    
    if (config_.enableFile) {
        WriteToFile(event);
    }
}

void Diagnostics::WriteToConsole(const DiagnosticEvent& event) {
    // Format: [timestamp] [LEVEL][CATEGORY] message
    std::string output = "[" + std::to_string(event.timestamp) + "ms] ";
    output += "[" + std::string(LogLevelToString(event.level)) + "]";
    output += "[" + std::string(LogCategoryToString(event.category)) + "] ";
    output += event.message;
    
    if (!event.backend.empty()) {
        output += " (backend: " + event.backend + ")";
    }
    
    if (event.errorCode != 0) {
        output += " [error: " + std::to_string(event.errorCode) + "]";
    }
    
    std::fprintf(stderr, "%s\n", output.c_str());
}

void Diagnostics::WriteToFile(const DiagnosticEvent& event) {
    if (!EnsureLogFileOpen()) {
        return;
    }
    
    std::string line = FormatEvent(event);
    std::fprintf(static_cast(FILE*>(logFile_), "%s\n", line.c_str());
    std::fflush(static_cast(FILE*>(logFile_));
}

bool Diagnostics::EnsureLogFileOpen() {
    if (logFile_) {
        return true;
    }
    
    std::string logPath = GetLogFilePath();
    if (logPath.empty()) {
        return false;
    }
    
    // Ensure log directory exists
    if (platform_) {
        std::string logDir = config_.logDirectory.empty() ? 
            platform_->GetWorkingDirectory() : config_.logDirectory;
        
        if (!platform_->DirectoryExists(logDir)) {
            if (!platform_->CreateDirectory(logDir)) {
                return false;
            }
        }
        
        logPath = logDir + "/" + GetLogFilePath();
    }
    
    // Open log file
    const char* mode = config_.appendToFile ? "a" : "w";
    FILE* file = std::fopen(logPath.c_str(), mode);
    if (!file) {
        return false;
    }
    
    logFile_ = file;
    return true;
}

void Diagnostics::CloseLogFile() {
    if (logFile_) {
        std::fclose(static_cast(FILE*>(logFile_));
        logFile_ = nullptr;
    }
}

std::string Diagnostics::GetLogFilePath() const {
    // Generate timestamp-based filename
    auto now = std::chrono::system_clock::now();
    auto time_t = std::chrono::system_clock::to_time_t(now);
    auto tm = *std::localtime(&time_t);
    
    char filename[128];
    std::snprintf(filename, sizeof(filename), "xraphics_%04d-%02d-%02d_%02d%02d%02d.log",
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                  tm.tm_hour, tm.tm_min, tm.tm_sec);
    
    return std::string(filename);
}

std::string Diagnostics::GetReportFilePath() const {
    auto now = std::chrono::system_clock::now();
    auto time_t = std::chrono::system_clock::to_time_t(now);
    auto tm = *std::localtime(&time_t);
    
    char filename[128];
    std::snprintf(filename, sizeof(filename), "xraphics_report_%04d-%02d-%02d_%02d%02d%02d.txt",
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                  tm.tm_hour, tm.tm_min, tm.tm_sec);
    
    return std::string(filename);
}

// Convenience logging methods
void Diagnostics::LogSystemInfo(const std::string& message) {
    Log(LogLevel::INFO, LogCategory::SYSTEM, message);
}

void Diagnostics::LogEngineInfo(const std::string& message) {
    Log(LogLevel::INFO, LogCategory::ENGINE, message);
}

void Diagnostics::LogPlatformInfo(const std::string& message) {
    Log(LogLevel::INFO, LogCategory::PLATFORM, message);
}

void Diagnostics::LogBackendInfo(const std::string& backend, const std::string& message) {
    LogWithBackend(LogLevel::INFO, LogCategory::BACKEND, backend, message);
}

void Diagnostics::LogBackendError(const std::string& backend, int errorCode, const std::string& message) {
    DiagnosticEvent event;
    event.timestamp = platform_ ? platform_->GetTimestampMs() - startTimeMs_ : 0;
    event.level = LogLevel::ERROR;
    event.category = LogCategory::BACKEND;
    event.errorCode = errorCode;
    event.backend = backend;
    event.message = message;
    LogEvent(event);
}

void Diagnostics::LogDeviceInfo(const std::string& message) {
    Log(LogLevel::INFO, LogCategory::DEVICE, message);
}

void Diagnostics::LogDeviceError(int errorCode, const std::string& message) {
    LogWithError(LogLevel::ERROR, LogCategory::DEVICE, errorCode, message);
}

void Diagnostics::LogResourceCreate(const std::string& resourceType, const std::string& resourceId) {
    std::string message = "Created " + resourceType + ": " + resourceId;
    Log(LogLevel::DEBUG, LogCategory::RESOURCE, message);
}

void Diagnostics::LogResourceUpload(const std::string& resourceType, const std::string& resourceId) {
    std::string message = "Uploaded " + resourceType + ": " + resourceId;
    Log(LogLevel::DEBUG, LogCategory::RESOURCE, message);
}

void Diagnostics::LogResourceError(const std::string& resourceType, int errorCode, const std::string& message) {
    DiagnosticEvent event;
    event.timestamp = platform_ ? platform_->GetTimestampMs() - startTimeMs_ : 0;
    event.level = LogLevel::ERROR;
    event.category = LogCategory::RESOURCE;
    event.errorCode = errorCode;
    event.message = resourceType + ": " + message;
    LogEvent(event);
}

void Diagnostics::LogShaderCompile(const std::string& shaderType, const std::string& shaderId) {
    std::string message = "Compiled " + shaderType + " shader: " + shaderId;
    Log(LogLevel::DEBUG, LogCategory::SHADER, message);
}

void Diagnostics::LogShaderError(const std::string& shaderType, int errorCode, const std::string& message) {
    DiagnosticEvent event;
    event.timestamp = platform_ ? platform_->GetTimestampMs() - startTimeMs_ : 0;
    event.level = LogLevel::ERROR;
    event.category = LogCategory::SHADER;
    event.errorCode = errorCode;
    event.message = shaderType + " shader: " + message;
    LogEvent(event);
}

void Diagnostics::LogRenderStageBegin(uint64_t frameNumber, RenderStage stage) {
    std::string message = std::string("Stage begin: ") + RenderStageToString(stage);
    LogWithFrame(LogLevel::DEBUG, LogCategory::RENDER, frameNumber, message);
}

void Diagnostics::LogRenderStageEnd(uint64_t frameNumber, RenderStage stage) {
    std::string message = std::string("Stage end: ") + RenderStageToString(stage);
    LogWithFrame(LogLevel::DEBUG, LogCategory::RENDER, frameNumber, message);
}

void Diagnostics::LogRenderStageError(uint64_t frameNumber, RenderStage stage, int errorCode,
                                     const std::string& message) {
    DiagnosticEvent event;
    event.timestamp = platform_ ? platform_->GetTimestampMs() - startTimeMs_ : 0;
    event.level = LogLevel::ERROR;
    event.category = LogCategory::RENDER;
    event.errorCode = errorCode;
    event.frameNumber = frameNumber;
    event.message = std::string("Stage error: ") + RenderStageToString(stage) + ": " + message;
    LogEvent(event);
}

void Diagnostics::LogPerformance(const std::string& metric, double value) {
    std::string message = metric + ": " + std::to_string(value) + "ms";
    Log(LogLevel::DEBUG, LogCategory::PERFORMANCE, message);
}

void Diagnostics::LogPerformanceSummary(const std::string& summary) {
    Log(LogLevel::INFO, LogCategory::PERFORMANCE, summary);
}

void Diagnostics::LogWarning(const std::string& message) {
    Log(LogLevel::WARNING, LogCategory::WARNING, message);
}

void Diagnostics::LogError(int errorCode, const std::string& message) {
    LogWithError(LogLevel::ERROR, LogCategory::ERROR, errorCode, message);
}

void Diagnostics::LogFatal(int errorCode, const std::string& message) {
    LogWithError(LogLevel::FATAL, LogCategory::CRASH, errorCode, message);
}

// Report generation
std::string Diagnostics::GenerateReport() {
    std::ostringstream oss;
    
    oss << "========================================\n";
    oss << "Xraphics Diagnostic Report\n";
    oss << "========================================\n\n";
    
    // Engine info
    oss << "[ENGINE]\n";
    oss << "Xraphics Version: 1.3pre\n";
    oss << "Build Mode: Release\n\n";
    
    // System info
    if (platform_) {
        SystemInfo sysInfo = platform_->GetSystemInfo();
        oss << "[SYSTEM]\n";
        oss << "Operating System: " << sysInfo.osName << "\n";
        oss << "OS Version: " << sysInfo.osVersion << "\n";
        oss << "Architecture: " << sysInfo.architecture << "\n";
        oss << "CPU: " << (sysInfo.cpuModel.empty() ? "Unavailable" : sysInfo.cpuModel) << "\n";
        oss << "Logical Processors: " << sysInfo.logicalProcessors << "\n";
        oss << "Process Bitness: " << sysInfo.processBitness << "\n";
        oss << "Memory: " << (sysInfo.memoryInfo.empty() ? "Unavailable" : sysInfo.memoryInfo) << "\n\n";
    }
    
    // Counters
    oss << "[COUNTERS]\n";
    oss << counters_.ToFormattedString() << "\n\n";
    
    // Error summary
    oss << "[ERROR SUMMARY]\n";
    oss << counters_.GetErrorSummary() << "\n\n";
    
    // Recent errors
    oss << "[RECENT ERRORS]\n";
    std::vector<DiagnosticEvent> recentErrors;
    errorRingBuffer_.GetAllErrors(recentErrors);
    if (recentErrors.empty()) {
        oss << "None\n";
    } else {
        for (const auto& event : recentErrors) {
            oss << FormatEvent(event) << "\n";
        }
    }
    oss << "\n";
    
    // Recent events
    oss << "[RECENT EVENTS]\n";
    std::vector<DiagnosticEvent> recentEvents;
    ringBuffer_.GetRecentEvents(recentEvents, 50);
    if (recentEvents.empty()) {
        oss << "None\n";
    } else {
        for (const auto& event : recentEvents) {
            oss << FormatEvent(event) << "\n";
        }
    }
    
    return oss.str();
}

bool Diagnostics::SaveReport(const std::string& filePath) {
    std::string report = GenerateReport();
    
    FILE* file = std::fopen(filePath.c_str(), "w");
    if (!file) {
        return false;
    }
    
    std::fprintf(file, "%s", report.c_str());
    std::fclose(file);
    
    return true;
}

bool Diagnostics::GenerateErrorReport() {
    std::string reportPath = GetReportFilePath();
    return SaveReport(reportPath);
}

bool Diagnostics::GenerateCrashReport() {
    std::string reportPath = GetReportFilePath();
    return SaveReport(reportPath);
}

// Ring buffer access
size_t Diagnostics::GetRecentEvents(std::vector<DiagnosticEvent>& out, size_t maxCount) {
    return ringBuffer_.GetRecentEvents(out, maxCount);
}

size_t Diagnostics::GetRecentErrors(std::vector<DiagnosticEvent>& out, size_t maxCount) {
    return errorRingBuffer_.GetAllErrors(out);
}

size_t Diagnostics::GetEventsByCategory(std::vector<DiagnosticEvent>& out, LogCategory category,
                                       size_t maxCount) {
    return ringBuffer_.GetEventsByCategory(out, category, maxCount);
}

void Diagnostics::ReloadConfig() {
    config_ = DiagnosticConfig::FromEnvironment();
}

bool Diagnostics::InstallCrashHandlers() {
    if (!platform_) {
        return false;
    }
    return platform_->InstallCrashHandlers();
}

void Diagnostics::UninstallCrashHandlers() {
    if (platform_) {
        platform_->UninstallCrashHandlers();
    }
}

CrashInfo Diagnostics::GetCrashInfo() {
    if (platform_) {
        return platform_->GetCrashInfo();
    }
    return CrashInfo();
}

std::string Diagnostics::SanitizePath(const std::string& path) {
    if (platform_ && config_.sanitizePaths) {
        return platform_->SanitizePath(path);
    }
    return path;
}

std::string Diagnostics::FormatEvent(const DiagnosticEvent& event) {
    std::ostringstream oss;
    
    oss << "[" << event.timestamp << "ms] ";
    oss << "[" << LogLevelToString(event.level) << "]";
    oss << "[" << LogCategoryToString(event.category) << "] ";
    
    if (event.frameNumber > 0) {
        oss << "[Frame " << event.frameNumber << "] ";
    }
    
    if (!event.backend.empty()) {
        oss << "[" << event.backend << "] ";
    }
    
    oss << event.message;
    
    if (event.errorCode != 0) {
        oss << " [error: " << event.errorCode << "]";
    }
    
    if (!event.details.empty()) {
        oss << " {" << event.details << "}";
    }
    
    return oss.str();
}

std::string Diagnostics::FormatEvents(const std::vector<DiagnosticEvent>& events) {
    std::ostringstream oss;
    for (const auto& event : events) {
        oss << FormatEvent(event) << "\n";
    }
    return oss.str();
}

} // namespace diagnostics
} // namespace xraphics
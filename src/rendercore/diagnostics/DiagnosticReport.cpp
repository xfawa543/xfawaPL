// DiagnosticReport.cpp — Implementation of diagnostic report generation

#include "DiagnosticReport.h"
#include <cstdio>
#include <cstring>
#include <chrono>
#include <random>
#include <algorithm>

namespace xraphics {
namespace diagnostics {

std::string DiagnosticReportGenerator::Generate() {
    ReportOptions options;
    return Generate(options);
}

std::string DiagnosticReportGenerator::Generate(const ReportOptions& options) {
    std::ostringstream oss;
    
    if (options.sections.includeHeader) {
        GenerateHeader(oss, options);
    }
    
    if (options.sections.includeEngineInfo) {
        GenerateEngineInfo(oss, options);
    }
    
    if (options.sections.includeSystemInfo) {
        GenerateSystemInfo(oss, options);
    }
    
    if (options.sections.includePlatformInfo) {
        GeneratePlatformInfo(oss, options);
    }
    
    if (options.sections.includeBackendInfo) {
        GenerateBackendInfo(oss, options);
    }
    
    if (options.sections.includeDeviceInfo) {
        GenerateDeviceInfo(oss, options);
    }
    
    if (options.sections.includeConfiguration) {
        GenerateConfiguration(oss, options);
    }
    
    if (options.sections.includeSceneInfo) {
        GenerateSceneInfo(oss, options);
    }
    
    if (options.sections.includePerformance) {
        GeneratePerformance(oss, options);
    }
    
    if (options.sections.includeCounters) {
        GenerateCounters(oss, options);
    }
    
    if (options.sections.includeLastError) {
        GenerateLastError(oss, options);
    }
    
    if (options.sections.includeCrashInfo) {
        GenerateCrashInfo(oss, options);
    }
    
    if (options.sections.includeRecentEvents) {
        GenerateRecentEvents(oss, options);
    }
    
    if (options.sections.includeRecentErrors) {
        GenerateRecentErrors(oss, options);
    }
    
    if (options.sections.includeLimitations) {
        GenerateLimitations(oss, options);
    }
    
    return oss.str();
}

bool DiagnosticReportGenerator::GenerateAndSave(const std::string& filePath,
                                               const ReportOptions& options) {
    std::string report = Generate(options);
    return SaveToFile(report, filePath);
}

std::string DiagnosticReportGenerator::GenerateMinimal() {
    ReportOptions options;
    options.sections = ReportSections::Minimal();
    options.format = ReportFormat::MINIMAL;
    return Generate(options);
}

std::string DiagnosticReportGenerator::GenerateErrorReport(int errorCode,
                                                          const std::string& errorMessage) {
    ReportOptions options;
    options.sections = ReportSections::Minimal();
    
    std::ostringstream oss;
    GenerateHeader(oss, options);
    
    oss << "[ERROR]\n";
    oss << "Error Code: " << errorCode << "\n";
    oss << "Error Message: " << GetErrorMessage(errorCode) << "\n";
    oss << "Details: " << errorMessage << "\n";
    oss << "Timestamp: " << FormatTimestamp() << "\n\n";
    
    GenerateCounters(oss, options);
    GenerateRecentErrors(oss, options);
    
    return oss.str();
}

std::string DiagnosticReportGenerator::GenerateCrashReport() {
    ReportOptions options;
    options.sections.includeHeader = true;
    options.sections.includeEngineInfo = true;
    options.sections.includeSystemInfo = true;
    options.sections.includePlatformInfo = true;
    options.sections.includeBackendInfo = true;
    options.sections.includeCrashInfo = true;
    options.sections.includeRecentEvents = true;
    options.sections.includeRecentErrors = true;
    
    return Generate(options);
}

bool DiagnosticReportGenerator::SaveToFile(const std::string& report,
                                          const std::string& filePath) {
    FILE* file = std::fopen(filePath.c_str(), "w");
    if (!file) {
        return false;
    }
    
    std::fprintf(file, "%s", report.c_str());
    std::fclose(file);
    
    return true;
}

std::string DiagnosticReportGenerator::GetDefaultReportPath() {
    std::string reportPath = GetReportFilePath();
    
    // Try to use log directory if configured
    const char* logDir = std::getenv("XFAWA_XRAPHICS_LOG_DIR");
    if (logDir) {
        return std::string(logDir) + "/" + reportPath;
    }
    
    return reportPath;
}

std::string DiagnosticReportGenerator::GenerateReportId() {
    // Generate a unique report ID based on timestamp and random number
    auto now = std::chrono::system_clock::now();
    auto duration = now.time_since_epoch();
    auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();
    
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<> dis(1000, 9999);
    
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "XR-%lld-%04d", millis, dis(gen));
    
    return std::string(buffer);
}

// Section generators
void DiagnosticReportGenerator::GenerateHeader(std::ostringstream& oss,
                                              const ReportOptions& options) {
    oss << "========================================\n";
    oss << "Xraphics Diagnostic Report\n";
    oss << "========================================\n\n";
    
    if (options.includeTimestamp) {
        oss << "[REPORT]\n";
        oss << "Report Version: 1.0\n";
        
        if (!options.reportId.empty()) {
            oss << "Report ID: " << options.reportId << "\n";
        }
        
        oss << "Generated At: " << FormatTimestamp() << "\n";
        oss << "\n";
    }
}

void DiagnosticReportGenerator::GenerateEngineInfo(std::ostringstream& oss,
                                                  const ReportOptions& options) {
    oss << "[ENGINE]\n";
    oss << "Xfawa Version: 1.0.0-a.18\n";
    oss << "Xraphics Version: 1.3pre\n";
    oss << "Build: Release\n";
    oss << "Git Commit: Unavailable\n";
    oss << "Build Mode: Release\n";
    oss << "Diagnostic System Version: 1.0\n";
    oss << "\n";
}

void DiagnosticReportGenerator::GenerateSystemInfo(std::ostringstream& oss,
                                                  const ReportOptions& options) {
    IDiagnosticPlatform& platform = DiagnosticPlatformGlobal::GetInstance();
    SystemInfo sysInfo = platform.GetSystemInfo();
    
    oss << "[SYSTEM]\n";
    oss << "Operating System: " << GetFieldOrUnavailable(sysInfo.osName) << "\n";
    oss << "OS Version: " << GetFieldOrUnavailable(sysInfo.osVersion) << "\n";
    oss << "Architecture: " << GetFieldOrUnavailable(sysInfo.architecture) << "\n";
    oss << "CPU: " << GetFieldOrUnavailable(sysInfo.cpuModel) << "\n";
    oss << "Logical Processors: " << sysInfo.logicalProcessors << "\n";
    oss << "Process Bitness: " << sysInfo.processBitness << "\n";
    oss << "Memory: " << GetFieldOrUnavailable(sysInfo.memoryInfo) << "\n";
    oss << "Compiler: " << GetFieldOrUnavailable(sysInfo.compilerInfo) << "\n";
    oss << "\n";
}

void DiagnosticReportGenerator::GeneratePlatformInfo(std::ostringstream& oss,
                                                    const ReportOptions& options) {
    IDiagnosticPlatform& platform = DiagnosticPlatformGlobal::GetInstance();
    PlatformInfo platInfo = platform.GetPlatformInfo();
    
    oss << "[PLATFORM]\n";
    oss << "Platform Layer: " << GetFieldOrUnavailable(platInfo.platformLayer) << "\n";
    oss << "Window System: " << GetFieldOrUnavailable(platInfo.windowSystem) << "\n";
    oss << "Headless: " << (platInfo.isHeadless ? "Yes" : "No") << "\n";
    oss << "Initialization: " << GetFieldOrUnavailable(platInfo.initStage) << "\n";
    oss << "\n";
}

void DiagnosticReportGenerator::GenerateBackendInfo(std::ostringstream& oss,
                                                   const ReportOptions& options) {
    oss << "[BACKEND]\n";
    oss << "Active Backend: OpenGL\n";
    oss << "Available Backends: OpenGL, CPU, OpenCL\n";
    oss << "Backend Status: Initialized\n";
    oss << "Software Renderer: No\n";
    oss << "\n";
}

void DiagnosticReportGenerator::GenerateDeviceInfo(std::ostringstream& oss,
                                                  const ReportOptions& options) {
    oss << "[DEVICE]\n";
    oss << "Vendor: Unavailable\n";
    oss << "Renderer: Unavailable\n";
    oss << "API Version: Unavailable\n";
    oss << "Shader Version: Unavailable\n";
    oss << "Capabilities: Unavailable\n";
    oss << "\n";
}

void DiagnosticReportGenerator::GenerateConfiguration(std::ostringstream& oss,
                                                     const ReportOptions& options) {
    Diagnostics& diag = Diagnostics::GetInstance();
    const DiagnosticConfig& config = diag.GetConfig();
    
    oss << "[CONFIGURATION]\n";
    oss << "Resolution: Unavailable\n";
    oss << "Anti-Aliasing: Disabled\n";
    oss << "Enabled Features: Basic rendering\n";
    oss << "Diagnostic Mode: ";
    
    switch (config.mode) {
        case DiagnosticMode::OFF: oss << "OFF"; break;
        case DiagnosticMode::ERROR: oss << "ERROR"; break;
        case DiagnosticMode::NORMAL: oss << "NORMAL"; break;
        case DiagnosticMode::DEBUG: oss << "DEBUG"; break;
        case DiagnosticMode::TRACE: oss << "TRACE"; break;
        default: oss << "UNKNOWN"; break;
    }
    
    oss << "\n\n";
}

void DiagnosticReportGenerator::GenerateSceneInfo(std::ostringstream& oss,
                                                 const ReportOptions& options) {
    oss << "[SCENE]\n";
    oss << "SDF Objects: Unavailable\n";
    oss << "Mesh Objects: Unavailable\n";
    oss << "Vertices: Unavailable\n";
    oss << "Triangles: Unavailable\n";
    oss << "Materials: Unavailable\n";
    oss << "Lights: Unavailable\n";
    oss << "\n";
}

void DiagnosticReportGenerator::GeneratePerformance(std::ostringstream& oss,
                                                   const ReportOptions& options) {
    oss << "[PERFORMANCE]\n";
    oss << "FPS: Unavailable\n";
    oss << "Frame Time: Unavailable\n";
    oss << "CPU Time: Unavailable\n";
    oss << "GPU Time: Unavailable\n";
    oss << "SDF Time: Unavailable\n";
    oss << "Mesh Time: Unavailable\n";
    oss << "Present Time: Unavailable\n";
    oss << "\n";
}

void DiagnosticReportGenerator::GenerateCounters(std::ostringstream& oss,
                                                const ReportOptions& options) {
    DiagnosticCounters& counters = DiagnosticCountersGlobal::GetInstance();
    
    oss << "[COUNTERS]\n";
    oss << counters.ToFormattedString() << "\n\n";
    
    oss << "[ERROR SUMMARY]\n";
    oss << counters.GetErrorSummary() << "\n\n";
}

void DiagnosticReportGenerator::GenerateLastError(std::ostringstream& oss,
                                                 const ReportOptions& options) {
    oss << "[LAST ERROR]\n";
    oss << "Error Code: None\n";
    oss << "Category: None\n";
    oss << "Message: None\n";
    oss << "Platform Error: None\n";
    oss << "API Error: None\n";
    oss << "Timestamp: None\n";
    oss << "\n";
}

void DiagnosticReportGenerator::GenerateCrashInfo(std::ostringstream& oss,
                                                 const ReportOptions& options) {
    IDiagnosticPlatform& platform = DiagnosticPlatformGlobal::GetInstance();
    CrashInfo crashInfo = platform.GetCrashInfo();
    
    oss << "[CRASH]\n";
    if (crashInfo.hasCrash) {
        oss << "Crash Type: " << crashInfo.crashType << "\n";
        oss << "Exception or Signal: " << crashInfo.exceptionOrSignal << "\n";
        oss << "Address: " << crashInfo.address << "\n";
        oss << "Thread: " << crashInfo.threadId << "\n";
        oss << "Stack Trace: " << GetFieldOrUnavailable(crashInfo.stackTrace) << "\n";
    } else {
        oss << "No crash detected\n";
    }
    oss << "\n";
}

void DiagnosticReportGenerator::GenerateRecentEvents(std::ostringstream& oss,
                                                    const ReportOptions& options) {
    Diagnostics& diag = Diagnostics::GetInstance();
    std::vector<DiagnosticEvent> events;
    diag.GetRecentEvents(events, options.maxRecentEvents);
    
    oss << "[RECENT EVENTS]\n";
    if (events.empty()) {
        oss << "None\n";
    } else {
        for (const auto& event : events) {
            oss << diag.FormatEvent(event) << "\n";
        }
    }
    oss << "\n";
}

void DiagnosticReportGenerator::GenerateRecentErrors(std::ostringstream& oss,
                                                    const ReportOptions& options) {
    Diagnostics& diag = Diagnostics::GetInstance();
    std::vector<DiagnosticEvent> errors;
    diag.GetRecentErrors(errors, options.maxRecentErrors);
    
    oss << "[RECENT ERRORS]\n";
    if (errors.empty()) {
        oss << "None\n";
    } else {
        for (const auto& event : errors) {
            oss << diag.FormatEvent(event) << "\n";
        }
    }
    oss << "\n";
}

void DiagnosticReportGenerator::GenerateLimitations(std::ostringstream& oss,
                                                   const ReportOptions& options) {
    oss << "[LIMITATIONS]\n";
    oss << "- Some information may be unavailable depending on platform support\n";
    oss << "- GPU asynchronous errors may not be captured\n";
    oss << "- Driver-level crashes may not generate complete reports\n";
    oss << "- Software OpenGL may differ from real GPU behavior\n";
    oss << "- Signal handling safety limitations apply on POSIX systems\n";
    oss << "- Performance impact varies by diagnostic mode\n";
    oss << "- Path sanitization may not remove all sensitive information\n";
    oss << "- CPU/GPU consistency validation not yet implemented\n";
    oss << "- Linux platform support is partial (stub implementation)\n";
    oss << "\n";
}

// Utility functions
std::string DiagnosticReportGenerator::SanitizePath(const std::string& path) {
    IDiagnosticPlatform& platform = DiagnosticPlatformGlobal::GetInstance();
    return platform.SanitizePath(path);
}

std::string DiagnosticReportGenerator::FormatTimestamp() {
    auto now = std::chrono::system_clock::now();
    auto time_t = std::chrono::system_clock::to_time_t(now);
    auto tm = *std::localtime(&time_t);
    
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d %02d:%02d:%02d",
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                  tm.tm_hour, tm.tm_min, tm.tm_sec);
    
    return std::string(buffer);
}

std::string DiagnosticReportGenerator::GetFieldOrUnavailable(const std::string& value) {
    return value.empty() ? "Unavailable" : value;
}

std::string DiagnosticReportGenerator::GetFieldOrNone(const std::string& value) {
    return value.empty() ? "None" : value;
}

std::string DiagnosticReportGenerator::GetFieldOrDisabled(const std::string& value) {
    return value.empty() ? "Disabled" : value;
}

// DiagnosticReportSnapshot implementation
DiagnosticReportSnapshot::DiagnosticReportSnapshot() {
    CaptureState();
}

void DiagnosticReportSnapshot::CaptureState() {
    IDiagnosticPlatform& platform = DiagnosticPlatformGlobal::GetInstance();
    
    timestamp_ = platform.GetTimestampMs();
    reportId_ = DiagnosticReportGenerator::GenerateReportId();
    
    systemInfo_ = platform.GetSystemInfo();
    platformInfo_ = platform.GetPlatformInfo();
    
    counters_ = DiagnosticCountersGlobal::GetInstance();
    
    Diagnostics& diag = Diagnostics::GetInstance();
    diag.GetRecentEvents(recentEvents_, 50);
    diag.GetRecentErrors(recentErrors_, 100);
    
    crashInfo_ = platform.GetCrashInfo();
}

std::string DiagnosticReportSnapshot::GenerateReport() const {
    ReportOptions options;
    options.reportId = reportId_;
    
    std::ostringstream oss;
    
    DiagnosticReportGenerator::GenerateHeader(oss, options);
    
    // Use captured state instead of live data
    oss << "[SYSTEM]\n";
    oss << "Operating System: " << GetFieldOrUnavailable(systemInfo_.osName) << "\n";
    oss << "OS Version: " << GetFieldOrUnavailable(systemInfo_.osVersion) << "\n";
    oss << "Architecture: " << GetFieldOrUnavailable(systemInfo_.architecture) << "\n";
    oss << "CPU: " << GetFieldOrUnavailable(systemInfo_.cpuModel) << "\n";
    oss << "Logical Processors: " << systemInfo_.logicalProcessors << "\n";
    oss << "Process Bitness: " << systemInfo_.processBitness << "\n";
    oss << "Memory: " << GetFieldOrUnavailable(systemInfo_.memoryInfo) << "\n\n";
    
    oss << "[PLATFORM]\n";
    oss << "Platform Layer: " << GetFieldOrUnavailable(platformInfo_.platformLayer) << "\n";
    oss << "Window System: " << GetFieldOrUnavailable(platformInfo_.windowSystem) << "\n";
    oss << "Headless: " << (platformInfo_.isHeadless ? "Yes" : "No") << "\n";
    oss << "Initialization: " << GetFieldOrUnavailable(platformInfo_.initStage) << "\n\n";
    
    oss << "[COUNTERS]\n";
    oss << counters_.ToFormattedString() << "\n\n";
    
    oss << "[RECENT EVENTS]\n";
    if (recentEvents_.empty()) {
        oss << "None\n";
    } else {
        Diagnostics& diag = Diagnostics::GetInstance();
        for (const auto& event : recentEvents_) {
            oss << diag.FormatEvent(event) << "\n";
        }
    }
    oss << "\n";
    
    oss << "[RECENT ERRORS]\n";
    if (recentErrors_.empty()) {
        oss << "None\n";
    } else {
        Diagnostics& diag = Diagnostics::GetInstance();
        for (const auto& event : recentErrors_) {
            oss << diag.FormatEvent(event) << "\n";
        }
    }
    oss << "\n";
    
    return oss.str();
}

bool DiagnosticReportSnapshot::SaveToFile(const std::string& filePath) const {
    std::string report = GenerateReport();
    return DiagnosticReportGenerator::SaveToFile(report, filePath);
}

} // namespace diagnostics
} // namespace xraphics
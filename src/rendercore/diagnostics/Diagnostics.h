#pragma once
// Diagnostics.h — Xraphics unified diagnostic system
// Main interface for logging, reporting, and crash handling.

#include <string>
#include <vector>
#include <functional>
#include "DiagnosticEvent.h"
#include "DiagnosticConfig.h"
#include "DiagnosticErrorCodes.h"
#include "DiagnosticRingBuffer.h"
#include "DiagnosticCounters.h"
#include "DiagnosticPlatform.h"

namespace xraphics {
namespace diagnostics {

// Main diagnostic system class
class Diagnostics {
public:
    // Get the singleton instance
    static Diagnostics& GetInstance();
    
    // Initialize the diagnostic system
    bool Initialize();
    
    // Shutdown the diagnostic system
    void Shutdown();
    
    // Check if the system is initialized
    bool IsInitialized() const { return initialized_; }
    
    // --- Logging Interface ---
    
    // Log a diagnostic event
    void Log(LogLevel level, LogCategory category, const std::string& message);
    
    // Log an event with error code
    void LogWithError(LogLevel level, LogCategory category, int errorCode, 
                     const std::string& message);
    
    // Log an event with frame number
    void LogWithFrame(LogLevel level, LogCategory category, uint64_t frameNumber,
                     const std::string& message);
    
    // Log an event with backend name
    void LogWithBackend(LogLevel level, LogCategory category, const std::string& backend,
                       const std::string& message);
    
    // Log an event with details (JSON or structured data)
    void LogWithDetails(LogLevel level, LogCategory category, 
                       const std::string& message, const std::string& details);
    
    // Log a complete event
    void LogEvent(const DiagnosticEvent& event);
    
    // --- Convenience Logging Macros ---
    
    // System information
    void LogSystemInfo(const std::string& message);
    void LogEngineInfo(const std::string& message);
    void LogPlatformInfo(const std::string& message);
    
    // Backend information
    void LogBackendInfo(const std::string& backend, const std::string& message);
    void LogBackendError(const std::string& backend, int errorCode, const std::string& message);
    
    // Device information
    void LogDeviceInfo(const std::string& message);
    void LogDeviceError(int errorCode, const std::string& message);
    
    // Resource lifecycle
    void LogResourceCreate(const std::string& resourceType, const std::string& resourceId);
    void LogResourceUpload(const std::string& resourceType, const std::string& resourceId);
    void LogResourceError(const std::string& resourceType, int errorCode, const std::string& message);
    
    // Shader information
    void LogShaderCompile(const std::string& shaderType, const std::string& shaderId);
    void LogShaderError(const std::string& shaderType, int errorCode, const std::string& message);
    
    // Render stages
    void LogRenderStageBegin(uint64_t frameNumber, RenderStage stage);
    void LogRenderStageEnd(uint64_t frameNumber, RenderStage stage);
    void LogRenderStageError(uint64_t frameNumber, RenderStage stage, int errorCode,
                            const std::string& message);
    
    // Performance
    void LogPerformance(const std::string& metric, double value);
    void LogPerformanceSummary(const std::string& summary);
    
    // Errors and warnings
    void LogWarning(const std::string& message);
    void LogError(int errorCode, const std::string& message);
    void LogFatal(int errorCode, const std::string& message);
    
    // --- Report Generation ---
    
    // Generate a diagnostic report
    std::string GenerateReport();
    
    // Save report to file
    bool SaveReport(const std::string& filePath);
    
    // Generate and save report on error
    bool GenerateErrorReport();
    
    // Generate and save report on crash
    bool GenerateCrashReport();
    
    // --- Ring Buffer Access ---
    
    // Get recent events
    size_t GetRecentEvents(std::vector<DiagnosticEvent>& out, size_t maxCount);
    
    // Get recent error events
    size_t GetRecentErrors(std::vector<DiagnosticEvent>& out, size_t maxCount);
    
    // Get events by category
    size_t GetEventsByCategory(std::vector<DiagnosticEvent>& out, LogCategory category,
                              size_t maxCount);
    
    // --- Counters ---
    
    // Get counters instance
    DiagnosticCounters& GetCounters() { return counters_; }
    
    // Get counter value
    int64_t GetCounter(CounterType type) { return counters_.Get(type); }
    
    // Increment counter
    void IncrementCounter(CounterType type) { counters_.Increment(type); }
    
    // --- Configuration ---
    
    // Get current configuration
    const DiagnosticConfig& GetConfig() const { return config_; }
    
    // Reload configuration from environment
    void ReloadConfig();
    
    // --- Crash Handling ---
    
    // Install crash handlers
    bool InstallCrashHandlers();
    
    // Uninstall crash handlers
    void UninstallCrashHandlers();
    
    // Get crash information (if available)
    CrashInfo GetCrashInfo();
    
    // --- Utility ---
    
    // Sanitize a path (remove user-specific information)
    std::string SanitizePath(const std::string& path);
    
    // Format an event as a string
    std::string FormatEvent(const DiagnosticEvent& event);
    
    // Format events as a multi-line string
    std::string FormatEvents(const std::vector<DiagnosticEvent>& events);

private:
    Diagnostics();
    ~Diagnostics();
    
    // Prevent copying
    Diagnostics(const Diagnostics&) = delete;
    Diagnostics& operator=(const Diagnostics&) = delete;
    
    // Internal logging implementation
    void LogInternal(const DiagnosticEvent& event);
    
    // Write event to console
    void WriteToConsole(const DiagnosticEvent& event);
    
    // Write event to file
    void WriteToFile(const DiagnosticEvent& event);
    
    // Ensure log file is open
    bool EnsureLogFileOpen();
    
    // Close log file
    void CloseLogFile();
    
    // Get log file path
    std::string GetLogFilePath() const;
    
    // Get report file path
    std::string GetReportFilePath() const;
    
    // Private members
    bool initialized_;
    DiagnosticConfig config_;
    DiagnosticRingBuffer ringBuffer_;
    DiagnosticErrorRingBuffer errorRingBuffer_;
    DiagnosticCounters counters_;
    IDiagnosticPlatform* platform_;
    uint64_t startTimeMs_;
    
    // Log file handle
    void* logFile_;  // FILE* on most platforms, stored as void* to avoid platform headers
    
    // Crash info (if captured)
    CrashInfo crashInfo_;
};

// --- Convenience Macros ---

// Basic logging
#define XR_DIAG_LOG(level, category, message) \
    xraphics::diagnostics::Diagnostics::GetInstance().Log(level, category, message)

#define XR_DIAG_LOG_ERROR(code, category, message) \
    xraphics::diagnostics::Diagnostics::GetInstance().LogWithError(LogLevel::ERROR, category, code, message)

#define XR_DIAG_LOG_WARNING(category, message) \
    xraphics::diagnostics::Diagnostics::GetInstance().Log(LogLevel::WARNING, category, message)

// Convenience logging for common categories
#define XR_DIAG_SYSTEM(message) \
    XR_DIAG_LOG(xraphics::diagnostics::LogLevel::INFO, xraphics::diagnostics::LogCategory::SYSTEM, message)

#define XR_DIAG_BACKEND(backend, message) \
    xraphics::diagnostics::Diagnostics::GetInstance().LogBackendInfo(backend, message)

#define XR_DIAG_BACKEND_ERROR(backend, code, message) \
    xraphics::diagnostics::Diagnostics::GetInstance().LogBackendError(backend, code, message)

#define XR_DIAG_DEVICE(message) \
    XR_DIAG_LOG(xraphics::diagnostics::LogLevel::INFO, xraphics::diagnostics::LogCategory::DEVICE, message)

#define XR_DIAG_RESOURCE_CREATE(type, id) \
    xraphics::diagnostics::Diagnostics::GetInstance().LogResourceCreate(type, id)

#define XR_DIAG_RESOURCE_ERROR(type, code, message) \
    xraphics::diagnostics::Diagnostics::GetInstance().LogResourceError(type, code, message)

#define XR_DIAG_SHADER_ERROR(type, code, message) \
    xraphics::diagnostics::Diagnostics::GetInstance().LogShaderError(type, code, message)

#define XR_DIAG_STAGE_BEGIN(frame, stage) \
    xraphics::diagnostics::Diagnostics::GetInstance().LogRenderStageBegin(frame, stage)

#define XR_DIAG_STAGE_END(frame, stage) \
    xraphics::diagnostics::Diagnostics::GetInstance().LogRenderStageEnd(frame, stage)

#define XR_DIAG_STAGE_ERROR(frame, stage, code, message) \
    xraphics::diagnostics::Diagnostics::GetInstance().LogRenderStageError(frame, stage, code, message)

#define XR_DIAG_WARNING(message) \
    xraphics::diagnostics::Diagnostics::GetInstance().LogWarning(message)

#define XR_DIAG_ERROR(code, message) \
    xraphics::diagnostics::Diagnostics::GetInstance().LogError(code, message)

#define XR_DIAG_FATAL(code, message) \
    xraphics::diagnostics::Diagnostics::GetInstance().LogFatal(code, message)

// Counter macros
#define XR_DIAG_INC(type) XR_DIAG_INC_COUNTER(type)
#define XR_DIAG_DEC(type) XR_DIAG_DEC_COUNTER(type)
#define XR_DIAG_GET(type) XR_DIAG_GET_COUNTER(type)

} // namespace diagnostics
} // namespace xraphics
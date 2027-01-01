#pragma once
// CrashHandler.h — Xraphics crash protection system
// Provides crash detection, handling, and reporting for Windows and Linux.

#include "DiagnosticReport.h"
#include "DiagnosticPlatform.h"
#include <string>
#include <vector>
#include <functional>

namespace xraphics {
namespace diagnostics {

// Crash type enumeration
enum class CrashType : uint8_t {
    NONE = 0,              // No crash
    EXCEPTION = 1,         // C++ exception
    SIGNAL = 2,            // POSIX signal
    ACCESS_VIOLATION = 3,  // Memory access violation
    STACK_OVERFLOW = 4,    // Stack overflow
    ILLEGAL_INSTRUCTION = 5, // Illegal instruction
    FLOAT_EXCEPTION = 6,   // Floating point exception
    UNKNOWN = 7            // Unknown crash type
};

// Convert crash type to string
inline const char* CrashTypeToString(CrashType type) {
    switch (type) {
        case CrashType::NONE: return "None";
        case CrashType::EXCEPTION: return "Exception";
        case CrashType::SIGNAL: return "Signal";
        case CrashType::ACCESS_VIOLATION: return "Access Violation";
        case CrashType::STACK_OVERFLOW: return "Stack Overflow";
        case CrashType::ILLEGAL_INSTRUCTION: return "Illegal Instruction";
        case CrashType::FLOAT_EXCEPTION: return "Floating Point Exception";
        case CrashType::UNKNOWN: return "Unknown";
        default: return "Unknown";
    }
}

// Crash information structure
struct CrashDetails {
    bool hasCrash;
    CrashType crashType;
    std::string crashDescription;
    int exceptionCode;        // Windows exception code or POSIX signal number
    std::string exceptionName; // Human-readable exception/signal name
    uintptr_t faultAddress;   // Fault address (if available)
    int threadId;             // Thread ID where crash occurred
    std::string threadName;   // Thread name (if available)
    std::string stackTrace;   // Stack trace (if available)
    std::string additionalInfo; // Additional information
    uint64_t timestamp;       // Crash timestamp
    
    CrashDetails() 
        : hasCrash(false), crashType(CrashType::NONE), exceptionCode(0),
          faultAddress(0), threadId(0), timestamp(0) {}
};

// Crash handler callback type
using CrashCallback = std::function<void(const CrashDetails&)>;

// Crash handler configuration
struct CrashHandlerConfig {
    bool enableExceptionHandling = true;    // Handle C++ exceptions
    bool enableSignalHandling = true;       // Handle POSIX signals (Linux)
    bool enableWindowsExceptionFilter = true; // Handle Windows exceptions
    bool generateCrashReport = true;        // Generate report on crash
    bool generateMiniDump = false;          // Generate mini dump (Windows only)
    bool captureStackTrace = true;          // Capture stack trace
    size_t maxStackTraceFrames = 64;        // Maximum stack trace frames
    std::string reportDirectory;            // Report directory
    std::string miniDumpDirectory;          // Mini dump directory (Windows)
    
    // Safety settings
    bool asyncSignalSafe = true;            // Use async-signal-safe functions in signal handlers
    bool preserveRecentLogs = true;         // Preserve recent logs before crash
    size_t preservedLogEvents = 100;        // Number of log events to preserve
};

// Main crash handler class
class CrashHandler {
public:
    // Get the singleton instance
    static CrashHandler& GetInstance();
    
    // Initialize the crash handler
    bool Initialize(const CrashHandlerConfig& config = CrashHandlerConfig());
    
    // Shutdown the crash handler
    void Shutdown();
    
    // Check if the crash handler is initialized
    bool IsInitialized() const { return initialized_; }
    
    // Install crash handlers
    bool InstallHandlers();
    
    // Uninstall crash handlers
    void UninstallHandlers();
    
    // Register a crash callback
    void RegisterCrashCallback(CrashCallback callback);
    
    // Unregister all crash callbacks
    void UnregisterCrashCallbacks();
    
    // Get crash details (if a crash was captured)
    CrashDetails GetCrashDetails() const { return crashDetails_; }
    
    // Check if a crash was detected
    bool HasCrash() const { return crashDetails_.hasCrash; }
    
    // Generate and save crash report
    bool GenerateCrashReport(const std::string& filePath = "");
    
    // Manually trigger a crash report (for testing)
    bool TriggerCrashReport(CrashType type, int code, const std::string& description);
    
    // Preserve recent logs before crash
    void PreserveRecentLogs();
    
    // Get preserved logs
    std::vector<DiagnosticEvent> GetPreservedLogs() const { return preservedLogs_; }
    
    // Set minimum log level to preserve
    void SetPreserveLogLevel(LogLevel minLevel) { preserveLogLevel_ = minLevel; }

private:
    CrashHandler();
    ~CrashHandler();
    
    // Prevent copying
    CrashHandler(const CrashHandler&) = delete;
    CrashHandler& operator=(const CrashHandler&) = delete;
    
    // Platform-specific handler installation
    bool InstallWindowsHandlers();
    bool InstallLinuxHandlers();
    
    // Platform-specific handler uninstallation
    void UninstallWindowsHandlers();
    void UninstallLinuxHandlers();
    
    // Windows exception handler
    static LONG WINAPI WindowsExceptionHandler(EXCEPTION_POINTERS* exceptionInfo);
    
    // Linux signal handler
    static void LinuxSignalHandler(int signal, siginfo_t* info, void* context);
    
    // Capture stack trace
    std::string CaptureStackTrace(int maxFrames);
    
    // Get exception name from code
    std::string GetExceptionName(int code) const;
    
    // Get signal name from number
    std::string GetSignalName(int signal) const;
    
    // Invoke crash callbacks
    void InvokeCrashCallbacks();
    
    // Save crash report
    bool SaveCrashReport(const std::string& filePath);
    
    // Private members
    bool initialized_;
    CrashHandlerConfig config_;
    CrashDetails crashDetails_;
    std::vector<CrashCallback> callbacks_;
    std::vector<DiagnosticEvent> preservedLogs_;
    LogLevel preserveLogLevel_;
    
    // Platform-specific handles
    void* originalExceptionHandler_;  // Windows: LPTOP_LEVEL_EXCEPTION_FILTER
    // Linux signal handlers are stored in platform-specific implementation
};

// RAII helper for automatic crash handler installation
class ScopedCrashHandler {
public:
    ScopedCrashHandler() {
        CrashHandler::GetInstance().InstallHandlers();
        installed_ = true;
    }
    
    ~ScopedCrashHandler() {
        if (installed_) {
            CrashHandler::GetInstance().UninstallHandlers();
        }
    }
    
    // Prevent copying
    ScopedCrashHandler(const ScopedCrashHandler&) = delete;
    ScopedCrashHandler& operator=(const ScopedCrashHandler&) = delete;

private:
    bool installed_ = false;
};

// Convenience functions
namespace CrashProtection {
    // Initialize crash protection
    inline bool Initialize(const CrashHandlerConfig& config = CrashHandlerConfig()) {
        return CrashHandler::GetInstance().Initialize(config);
    }
    
    // Install crash handlers
    inline bool Install() {
        return CrashHandler::GetInstance().InstallHandlers();
    }
    
    // Uninstall crash handlers
    inline void Uninstall() {
        CrashHandler::GetInstance().UninstallHandlers();
    }
    
    // Register crash callback
    inline void OnCrash(CrashCallback callback) {
        CrashHandler::GetInstance().RegisterCrashCallback(callback);
    }
    
    // Generate crash report manually
    inline bool GenerateReport(const std::string& filePath = "") {
        return CrashHandler::GetInstance().GenerateCrashReport(filePath);
    }
    
    // Check if crash handler is active
    inline bool IsActive() {
        return CrashHandler::GetInstance().IsInitialized();
    }
    
    // Get crash details
    inline CrashDetails GetDetails() {
        return CrashHandler::GetInstance().GetCrashDetails();
    }
}

} // namespace diagnostics
} // namespace xraphics
// CrashHandler.cpp — Implementation of crash protection system

#include "CrashHandler.h"
#include "Diagnostics.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <sstream>
#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#include <excpt.h>
#include <DbgHelp.h>
#pragma comment(lib, "dbghelp.lib")
#else
#include <signal.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/syscall.h>
#include <cstring>
#endif

namespace xraphics {
namespace diagnostics {

CrashHandler::CrashHandler()
    : initialized_(false)
    , preserveLogLevel_(LogLevel::WARNING)
    , originalExceptionHandler_(nullptr) {
}

CrashHandler::~CrashHandler() {
    Shutdown();
}

CrashHandler& CrashHandler::GetInstance() {
    static CrashHandler instance;
    return instance;
}

bool CrashHandler::Initialize(const CrashHandlerConfig& config) {
    if (initialized_) {
        return true;
    }
    
    config_ = config;
    
    // Set default report directory if not specified
    if (config_.reportDirectory.empty()) {
        const char* logDir = std::getenv("XFAWA_XRAPHICS_LOG_DIR");
        if (logDir) {
            config_.reportDirectory = logDir;
        } else {
            config_.reportDirectory = ".";
        }
    }
    
    // Preserve recent logs if enabled
    if (config_.preserveRecentLogs) {
        PreserveRecentLogs();
    }
    
    initialized_ = true;
    
    // Log initialization
    Diagnostics::GetInstance().LogSystemInfo("Crash handler initialized");
    
    return true;
}

void CrashHandler::Shutdown() {
    if (!initialized_) {
        return;
    }
    
    UninstallHandlers();
    UnregisterCrashCallbacks();
    
    initialized_ = false;
}

bool CrashHandler::InstallHandlers() {
    if (!initialized_) {
        if (!Initialize()) {
            return false;
        }
    }
    
#ifdef _WIN32
    return InstallWindowsHandlers();
#else
    return InstallLinuxHandlers();
#endif
}

void CrashHandler::UninstallHandlers() {
#ifdef _WIN32
    UninstallWindowsHandlers();
#else
    UninstallLinuxHandlers();
#endif
}

bool CrashHandler::InstallWindowsHandlers() {
    if (!config_.enableWindowsExceptionFilter) {
        return true;
    }
    
    // Install Windows exception filter
    originalExceptionHandler_ = SetUnhandledExceptionFilter(WindowsExceptionHandler);
    
    return true;
}

bool CrashHandler::InstallLinuxHandlers() {
    if (!config_.enableSignalHandling) {
        return true;
    }
    
    // Install signal handlers for common fatal signals
    struct sigaction sa;
    struct sigaction oldsa;
    
    // Clear the signal set
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO | SA_RESETHAND;
    sa.sa_sigaction = LinuxSignalHandler;
    
    // Install handlers for fatal signals
    if (sigaction(SIGSEGV, &sa, &oldsa) == 0) {
        // SIGSEGV - Segmentation fault
    }
    
    if (sigaction(SIGBUS, &sa, &oldsa) == 0) {
        // SIGBUS - Bus error
    }
    
    if (sigaction(SIGFPE, &sa, &oldsa) == 0) {
        // SIGFPE - Floating point exception
    }
    
    if (sigaction(SIGILL, &sa, &oldsa) == 0) {
        // SIGILL - Illegal instruction
    }
    
    if (sigaction(SIGABRT, &sa, &oldsa) == 0) {
        // SIGABRT - Abort
    }
    
    return true;
}

void CrashHandler::UninstallWindowsHandlers() {
    if (originalExceptionHandler_) {
        SetUnhandledExceptionFilter(static_cast<LPTOP_LEVEL_EXCEPTION_FILTER>(originalExceptionHandler_));
        originalExceptionHandler_ = nullptr;
    }
}

void CrashHandler::UninstallLinuxHandlers() {
    // Restore default signal handlers
    signal(SIGSEGV, SIG_DFL);
    signal(SIGBUS, SIG_DFL);
    signal(SIGFPE, SIG_DFL);
    signal(SIGILL, SIG_DFL);
    signal(SIGABRT, SIG_DFL);
}

LONG WINAPI CrashHandler::WindowsExceptionHandler(EXCEPTION_POINTERS* exceptionInfo) {
    CrashHandler& handler = CrashHandler::GetInstance();
    
    if (!handler.initialized_) {
        return EXCEPTION_EXECUTE_HANDLER;
    }
    
    // Capture crash details
    CrashDetails details;
    details.hasCrash = true;
    details.crashType = CrashType::EXCEPTION;
    details.exceptionCode = exceptionInfo->ExceptionRecord->ExceptionCode;
    details.faultAddress = reinterpret_cast<uintptr_t>(exceptionInfo->ExceptionRecord->ExceptionAddress);
    details.threadId = GetCurrentThreadId();
    details.timestamp = DiagnosticPlatformGlobal::GetInstance().GetTimestampMs();
    
    // Get exception name
    details.exceptionName = handler.GetExceptionName(details.exceptionCode);
    details.crashDescription = "Windows exception: " + details.exceptionName;
    
    // Capture stack trace if enabled
    if (handler.config_.captureStackTrace) {
        details.stackTrace = handler.CaptureStackTrace(handler.config_.maxStackTraceFrames);
    }
    
    // Store crash details
    handler.crashDetails_ = details;
    
    // Log the crash
    Diagnostics::GetInstance().LogFatal(details.exceptionCode, details.crashDescription);
    
    // Invoke callbacks
    handler.InvokeCrashCallbacks();
    
    // Generate crash report if enabled
    if (handler.config_.generateCrashReport) {
        handler.GenerateCrashReport();
    }
    
    return EXCEPTION_EXECUTE_HANDLER;
}

void CrashHandler::LinuxSignalHandler(int signal, siginfo_t* info, void* context) {
    CrashHandler& handler = CrashHandler::GetInstance();
    
    if (!handler.initialized_) {
        // Restore default handler and re-raise
        signal(signal, SIG_DFL);
        raise(signal);
        return;
    }
    
    // Capture crash details (async-signal-safe)
    CrashDetails details;
    details.hasCrash = true;
    details.crashType = CrashType::SIGNAL;
    details.exceptionCode = signal;
    details.threadId = static_cast<int>(syscall(SYS_gettid));
    details.timestamp = 0; // Cannot call non-async-signal-safe functions
    
    // Get signal name
    details.exceptionName = handler.GetSignalName(signal);
    details.crashDescription = "POSIX signal: " + details.exceptionName;
    
    // Get fault address if available
    if (info && info->si_addr) {
        details.faultAddress = reinterpret_cast<uintptr_t>(info->si_addr);
    }
    
    // Store crash details
    handler.crashDetails_ = details;
    
    // Note: Cannot call complex functions in signal handler
    // The crash report will be generated after the signal handler returns
    
    // Restore default handler and re-raise
    signal(signal, SIG_DFL);
    raise(signal);
}

std::string CrashHandler::CaptureStackTrace(int maxFrames) {
    std::ostringstream oss;
    
    // Simple stack trace implementation
    // Note: Full stack trace implementation would require platform-specific code
    // and possibly external libraries like Boost.Stacktrace
    
    oss << "Stack trace not available (platform-specific implementation required)\n";
    oss << "Maximum frames requested: " << maxFrames << "\n";
    
    return oss.str();
}

std::string CrashHandler::GetExceptionName(int code) const {
#ifdef _WIN32
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION: return "Access Violation";
        case EXCEPTION_DATATYPE_MISALIGNMENT: return "Data Type Misalignment";
        case EXCEPTION_BREAKPOINT: return "Breakpoint";
        case EXCEPTION_SINGLE_STEP: return "Single Step";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "Array Bounds Exceeded";
        case EXCEPTION_FLT_DENORMAL_OPERAND: return "Float Denormal Operand";
        case EXCEPTION_FLT_DIVIDE_BY_ZERO: return "Float Divide by Zero";
        case EXCEPTION_FLT_INEXACT_RESULT: return "Float Inexact Result";
        case EXCEPTION_FLT_INVALID_OPERATION: return "Float Invalid Operation";
        case EXCEPTION_FLT_OVERFLOW: return "Float Overflow";
        case EXCEPTION_FLT_STACK_CHECK: return "Float Stack Check";
        case EXCEPTION_FLT_UNDERFLOW: return "Float Underflow";
        case EXCEPTION_INT_DIVIDE_BY_ZERO: return "Integer Divide by Zero";
        case EXCEPTION_INT_OVERFLOW: return "Integer Overflow";
        case EXCEPTION_PRIV_INSTRUCTION: return "Privileged Instruction";
        case EXCEPTION_IN_PAGE_ERROR: return "In Page Error";
        case EXCEPTION_ILLEGAL_INSTRUCTION: return "Illegal Instruction";
        case EXCEPTION_NONCONTINUABLE_EXCEPTION: return "Noncontinuable Exception";
        case EXCEPTION_STACK_OVERFLOW: return "Stack Overflow";
        case EXCEPTION_INVALID_DISPOSITION: return "Invalid Disposition";
        case EXCEPTION_GUARD_PAGE: return "Guard Page";
        case EXCEPTION_INVALID_HANDLE: return "Invalid Handle";
        default: {
            char buffer[32];
            snprintf(buffer, sizeof(buffer), "Unknown (0x%08X)", code);
            return std::string(buffer);
        }
    }
#else
    return "Unknown exception code: " + std::to_string(code);
#endif
}

std::string CrashHandler::GetSignalName(int signal) const {
    switch (signal) {
        case SIGSEGV: return "SIGSEGV (Segmentation Fault)";
        case SIGBUS: return "SIGBUS (Bus Error)";
        case SIGFPE: return "SIGFPE (Floating Point Exception)";
        case SIGILL: return "SIGILL (Illegal Instruction)";
        case SIGABRT: return "SIGABRT (Abort)";
        case SIGTERM: return "SIGTERM (Termination)";
        case SIGINT: return "SIGINT (Interrupt)";
        default: {
            char buffer[32];
            snprintf(buffer, sizeof(buffer), "Signal %d", signal);
            return std::string(buffer);
        }
    }
}

void CrashHandler::RegisterCrashCallback(CrashCallback callback) {
    callbacks_.push_back(callback);
}

void CrashHandler::UnregisterCrashCallbacks() {
    callbacks_.clear();
}

void CrashHandler::InvokeCrashCallbacks() {
    for (const auto& callback : callbacks_) {
        try {
            callback(crashDetails_);
        } catch (...) {
            // Ignore exceptions in callbacks
        }
    }
}

bool CrashHandler::GenerateCrashReport(const std::string& filePath) {
    if (!crashDetails_.hasCrash) {
        return false;
    }
    
    // Generate crash report
    std::string report = DiagnosticReportGenerator::GenerateCrashReport();
    
    // Add crash details to report
    std::ostringstream oss;
    oss << report;
    oss << "\n[CRASH DETAILS]\n";
    oss << "Crash Type: " << CrashTypeToString(crashDetails_.crashType) << "\n";
    oss << "Exception/Signal: " << crashDetails_.exceptionName << "\n";
    oss << "Exception Code: " << crashDetails_.exceptionCode << "\n";
    oss << "Fault Address: 0x" << std::hex << crashDetails_.faultAddress << std::dec << "\n";
    oss << "Thread ID: " << crashDetails_.threadId << "\n";
    oss << "Description: " << crashDetails_.crashDescription << "\n";
    
    if (!crashDetails_.stackTrace.empty()) {
        oss << "\nStack Trace:\n" << crashDetails_.stackTrace;
    }
    
    report = oss.str();
    
    // Determine file path
    std::string reportPath = filePath;
    if (reportPath.empty()) {
        reportPath = config_.reportDirectory + "/crash_report.txt";
    }
    
    // Save report
    return DiagnosticReportGenerator::SaveToFile(report, reportPath);
}

bool CrashHandler::SaveCrashReport(const std::string& filePath) {
    return GenerateCrashReport(filePath);
}

bool CrashHandler::TriggerCrashReport(CrashType type, int code, const std::string& description) {
    // Manually trigger a crash report (for testing)
    crashDetails_.hasCrash = true;
    crashDetails_.crashType = type;
    crashDetails_.exceptionCode = code;
    crashDetails_.crashDescription = description;
    crashDetails_.exceptionName = GetExceptionName(code);
    crashDetails_.threadId = 0;
    crashDetails_.timestamp = DiagnosticPlatformGlobal::GetInstance().GetTimestampMs();
    
    return GenerateCrashReport();
}

void CrashHandler::PreserveRecentLogs() {
    if (!config_.preserveRecentLogs) {
        return;
    }
    
    Diagnostics& diag = Diagnostics::GetInstance();
    std::vector<DiagnosticEvent> events;
    diag.GetRecentEvents(events, config_.preservedLogEvents);
    
    // Filter by log level
    preservedLogs_.clear();
    for (const auto& event : events) {
        if (static_cast<uint8_t>(event.level) >= static_cast<uint8_t>(preserveLogLevel_)) {
            preservedLogs_.push_back(event);
        }
    }
    
    Diagnostics::GetInstance().LogSystemInfo(
        "Preserved " + std::to_string(preservedLogs_.size()) + " recent log events"
    );
}

// ScopedCrashHandler implementation is inline in header

} // namespace diagnostics
} // namespace xraphics
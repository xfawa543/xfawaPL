#pragma once
// DiagnosticPlatform.h — Platform abstraction layer for diagnostics
// Provides platform-independent interface for system information and crash handling.

#include <string>
#include <cstdint>

namespace xraphics {
namespace diagnostics {

// System information structure
struct SystemInfo {
    std::string osName;              // Operating system name
    std::string osVersion;           // OS version
    std::string architecture;        // CPU architecture (x86_64, arm64, etc.)
    std::string cpuModel;            // CPU model (if available)
    int logicalProcessors;           // Number of logical processors
    int processBitness;              // 32 or 64
    std::string memoryInfo;          // Available memory info (if available)
    std::string compilerInfo;        // Compiler information
    std::string buildMode;           // Debug or Release
    
    SystemInfo() : logicalProcessors(0), processBitness(0) {}
};

// Platform information structure
struct PlatformInfo {
    std::string platformLayer;       // Platform adaptation layer name
    std::string windowSystem;        // Window system (Win32, X11, Wayland, etc.)
    bool isHeadless;                 // Running in headless mode
    std::string initStage;           // Current initialization stage
    std::string lastError;           // Last platform API error
    
    PlatformInfo() : isHeadless(false) {}
};

// Crash information structure
struct CrashInfo {
    bool hasCrash;                   // Whether a crash was detected
    std::string crashType;           // Type of crash (exception, signal, etc.)
    std::string exceptionOrSignal;   // Exception code or signal number
    std::string address;             // Fault address (if available)
    int threadId;                    // Thread ID where crash occurred
    std::string stackTrace;          // Stack trace (if available)
    std::string additionalInfo;      // Additional crash information
    
    CrashInfo() : hasCrash(false), threadId(0) {}
};

// Platform adapter interface
class IDiagnosticPlatform {
public:
    virtual ~IDiagnosticPlatform() = default;
    
    // Initialize the platform adapter
    virtual bool Initialize() = 0;
    
    // Shutdown the platform adapter
    virtual void Shutdown() = 0;
    
    // Get system information
    virtual SystemInfo GetSystemInfo() = 0;
    
    // Get platform information
    virtual PlatformInfo GetPlatformInfo() = 0;
    
    // Get current timestamp in milliseconds since process start
    virtual uint64_t GetTimestampMs() = 0;
    
    // Get current thread ID
    virtual int GetCurrentThreadId() = 0;
    
    // Install crash handlers (if supported)
    virtual bool InstallCrashHandlers() = 0;
    
    // Uninstall crash handlers
    virtual void UninstallCrashHandlers() = 0;
    
    // Get crash information (if a crash was captured)
    virtual CrashInfo GetCrashInfo() = 0;
    
    // Sanitize a file path (remove user-specific information)
    virtual std::string SanitizePath(const std::string& path) = 0;
    
    // Get the current working directory
    virtual std::string GetWorkingDirectory() = 0;
    
    // Check if a directory exists
    virtual bool DirectoryExists(const std::string& path) = 0;
    
    // Create a directory (including parent directories)
    virtual bool CreateDirectory(const std::string& path) = 0;
    
    // Get user's home directory
    virtual std::string GetHomeDirectory() = 0;
};

// Global platform adapter instance
class DiagnosticPlatformGlobal {
public:
    static IDiagnosticPlatform* CreatePlatformAdapter();
    
    static IDiagnosticPlatform& GetInstance() {
        static IDiagnosticPlatform* instance = CreatePlatformAdapter();
        return *instance;
    }
};

} // namespace diagnostics
} // namespace xraphics
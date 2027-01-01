// DiagnosticPlatformWindows.cpp — Windows platform adapter for diagnostics

#include "../DiagnosticPlatform.h"
#include <windows.h>
#include <psapi.h>
#include <string>
#include <vector>
#include <cstring>

#pragma comment(lib, "psapi.lib")

namespace xraphics {
namespace diagnostics {

class DiagnosticPlatformWindows : public IDiagnosticPlatform {
public:
    DiagnosticPlatformWindows() 
        : startTime_(0), freq_(0), crashInfo_() {
    }
    
    ~DiagnosticPlatformWindows() override {
        Shutdown();
    }
    
    bool Initialize() override {
        // Query performance counter frequency
        LARGE_INTEGER freq;
        if (!QueryPerformanceFrequency(&freq)) {
            return false;
        }
        freq_ = freq.QuadPart;
        
        // Record start time
        LARGE_INTEGER start;
        QueryPerformanceCounter(&start);
        startTime_ = start.QuadPart;
        
        return true;
    }
    
    void Shutdown() override {
        UninstallCrashHandlers();
    }
    
    SystemInfo GetSystemInfo() override {
        SystemInfo info;
        
        // OS information
        info.osName = "Windows";
        
        OSVERSIONINFOEX versionInfo = { sizeof(OSVERSIONINFOEX) };
        if (GetVersionEx(reinterpret_cast<LPOSVERSIONINFO>(&versionInfo))) {
            char version[64];
            snprintf(version, sizeof(version), "%d.%d (Build %d)",
                    versionInfo.dwMajorVersion, versionInfo.dwMinorVersion,
                    versionInfo.dwBuildNumber);
            info.osVersion = version;
        } else {
            info.osVersion = "Unavailable";
        }
        
        // Architecture
        SYSTEM_INFO sysInfo;
        GetSystemInfo(&sysInfo);
        
        switch (sysInfo.wProcessorArchitecture) {
            case PROCESSOR_ARCHITECTURE_AMD64:
                info.architecture = "x86_64";
                break;
            case PROCESSOR_ARCHITECTURE_INTEL:
                info.architecture = "x86";
                break;
            case PROCESSOR_ARCHITECTURE_ARM64:
                info.architecture = "arm64";
                break;
            default:
                info.architecture = "Unknown";
                break;
        }
        
        // CPU model
        char cpuInfo[256] = {0};
        __cpuidex(reinterpret_cast<int*>(cpuInfo), 0x80000000, 0);
        if (cpuInfo[0] >= 0x80000004) {
            char brand[48];
            __cpuid(reinterpret_cast<int*>(brand), 0x80000004);
            info.cpuModel = std::string(brand).substr(0, strnlen(brand, 48));
        } else {
            info.cpuModel = "Unavailable";
        }
        
        // Logical processors
        info.logicalProcessors = sysInfo.dwNumberOfProcessors;
        
        // Process bitness
        #ifdef _WIN64
            info.processBitness = 64;
        #else
            info.processBitness = 32;
        #endif
        
        // Memory info
        MEMORYSTATUSEX memStatus = { sizeof(MEMORYSTATUSEX) };
        if (GlobalMemoryStatusEx(&memStatus)) {
            char memInfo[128];
            snprintf(memInfo, sizeof(memInfo), "%llu MB available / %llu MB total",
                    memStatus.ullAvailPhys / (1024 * 1024),
                    memStatus.ullTotalPhys / (1024 * 1024));
            info.memoryInfo = memInfo;
        } else {
            info.memoryInfo = "Unavailable";
        }
        
        // Compiler info
        #ifdef _MSC_VER
            snprintf(info.compilerInfo, sizeof(info.compilerInfo),
                    "MSVC %d.%d", _MSC_VER / 100, _MSC_VER % 100);
        #else
            info.compilerInfo = "Unknown";
        #endif
        
        // Build mode
        #ifdef NDEBUG
            info.buildMode = "Release";
        #else
            info.buildMode = "Debug";
        #endif
        
        return info;
    }
    
    PlatformInfo GetPlatformInfo() override {
        PlatformInfo info;
        
        info.platformLayer = "Win32";
        info.windowSystem = "Win32";
        info.isHeadless = false;
        info.initStage = "Initialized";
        info.lastError = "";
        
        return info;
    }
    
    uint64_t GetTimestampMs() override {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        return static_cast<uint64_t>((now.QuadPart - startTime_) * 1000 / freq_);
    }
    
    int GetCurrentThreadId() override {
        return ::GetCurrentThreadId();
    }
    
    bool InstallCrashHandlers() override {
        // Install Windows exception filter
        // Note: This is a basic implementation. Full crash reporting would require
        // SetUnhandledExceptionFilter and potentially MiniDumpWriteDump.
        
        originalExceptionHandler_ = SetUnhandledExceptionFilter(CrashHandler);
        return true;
    }
    
    void UninstallCrashHandlers() override {
        if (originalExceptionHandler_) {
            SetUnhandledExceptionFilter(originalExceptionHandler_);
            originalExceptionHandler_ = nullptr;
        }
    }
    
    CrashInfo GetCrashInfo() override {
        return crashInfo_;
    }
    
    std::string SanitizePath(const std::string& path) override {
        // Replace user directory with placeholder
        char userName[MAX_PATH];
        if (GetUserNameA(userName, &userName)) {
            std::string userDir = "C:\\Users\\" + std::string(userName);
            std::string result = path;
            size_t pos = 0;
            while ((pos = result.find(userDir, pos)) != std::string::npos) {
                result.replace(pos, userDir.length(), "<USER_DIR>");
                pos += 10; // Length of "<USER_DIR>"
            }
            return result;
        }
        return path;
    }
    
    std::string GetWorkingDirectory() override {
        char buffer[MAX_PATH];
        if (GetCurrentDirectoryA(MAX_PATH, buffer)) {
            return std::string(buffer);
        }
        return "";
    }
    
    bool DirectoryExists(const std::string& path) override {
        DWORD attr = GetFileAttributesA(path.c_str());
        return (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY));
    }
    
    bool CreateDirectory(const std::string& path) override {
        // Create directory including parent directories
        std::string current;
        size_t pos = 0;
        
        while (pos < path.length()) {
            size_t nextPos = path.find('\\', pos);
            if (nextPos == std::string::npos) {
                nextPos = path.length();
            }
            
            current += path.substr(pos, nextPos - pos);
            
            if (!current.empty() && !DirectoryExists(current)) {
                if (!CreateDirectoryA(current.c_str(), nullptr)) {
                    return false;
                }
            }
            
            pos = nextPos + 1;
            if (pos < path.length()) {
                current += "\\";
            }
        }
        
        return true;
    }
    
    std::string GetHomeDirectory() override {
        char buffer[MAX_PATH];
        if (GetEnvironmentVariableA("USERPROFILE", buffer, MAX_PATH)) {
            return std::string(buffer);
        }
        return "";
    }

private:
    uint64_t startTime_;
    int64_t freq_;
    CrashInfo crashInfo_;
    LPTOP_LEVEL_EXCEPTION_FILTER originalExceptionHandler_;
    
    static LONG WINAPI CrashHandler(EXCEPTION_POINTERS* exceptionInfo) {
        // Basic crash information capture
        // Note: This is async-signal-safe minimal implementation
        
        CrashInfo info;
        info.hasCrash = true;
        info.crashType = "Exception";
        info.exceptionOrSignal = std::to_string(exceptionInfo->ExceptionRecord->ExceptionCode);
        info.threadId = GetCurrentThreadId();
        info.address = std::to_string(reinterpret_cast<uintptr_t>(exceptionInfo->ExceptionRecord->ExceptionAddress));
        
        // Store crash info (would need to be accessed by the diagnostic system)
        // For now, just return EXCEPTION_EXECUTE_HANDLER
        
        return EXCEPTION_EXECUTE_HANDLER;
    }
};

IDiagnosticPlatform* DiagnosticPlatformGlobal::CreatePlatformAdapter() {
    return new DiagnosticPlatformWindows();
}

} // namespace diagnostics
} // namespace xraphics
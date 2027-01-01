#pragma once
// DiagnosticIntegration.h — Integration layer between existing xraphics code
// and the new unified diagnostic system.
// This header provides compatibility functions to bridge old and new systems.

#include "Diagnostics.h"
#include "DiagnosticCounters.h"

namespace xraphics {
namespace diagnostics {

// Compatibility layer for existing diagnostic counters
// Maps old counter names to new CounterType enum
class DiagnosticIntegration {
public:
    // Initialize the integration layer
    static void Initialize();
    
    // Sync counters from old system to new system
    static void SyncCountersFromLegacy(long long paintCount,
                                      long long meshFrameCount,
                                      long long activeTrueCount,
                                      long long activeFalseCount,
                                      long long renderMeshesCount,
                                      long long renderMeshesOk,
                                      long long presentCount,
                                      long long swapOk,
                                      long long swapFail);
    
    // Log backend initialization
    static void LogBackendInit(const std::string& backendName, bool success, 
                               const std::string& errorMessage = "");
    
    // Log OpenGL device information
    static void LogOpenGLDevice(const std::string& vendor,
                                const std::string& renderer,
                                const std::string& version,
                                const std::string& glslVersion);
    
    // Log shader compilation
    static void LogShaderCompilation(const std::string& shaderType,
                                     const std::string& shaderId,
                                     bool success,
                                     const std::string& errorMessage = "");
    
    // Log resource operations
    static void LogResourceOperation(const std::string& operation,
                                    const std::string& resourceType,
                                    const std::string& resourceId,
                                    bool success,
                                    const std::string& errorMessage = "");
    
    // Log render stage with timing
    static void LogRenderStageWithTiming(uint64_t frameNumber,
                                        RenderStage stage,
                                        bool success,
                                        double elapsedMs,
                                        const std::string& errorMessage = "");
    
    // Log performance metrics
    static void LogPerformanceMetrics(const std::string& backend,
                                     double fps,
                                     double frameTimeMs,
                                     double cpuTimeMs,
                                     double gpuTimeMs);
    
    // Log system information from legacy system
    static void LogSystemInfoFromLegacy(const std::string& osInfo,
                                       const std::string& cpuInfo,
                                       int processorCount,
                                       const std::string& memoryInfo);
    
    // Bridge function: convert old diag_launch report to new format
    static std::string ConvertLegacyReport(const std::string& legacyReport);
};

// Convenience functions for common integration tasks
inline void LogXraphicsVersion() {
    Diagnostics::GetInstance().LogEngineInfo("Xraphics version: 1.3pre");
}

inline void LogCompilerVersion(const std::string& version) {
    Diagnostics::GetInstance().LogEngineInfo("Compiler version: " + version);
}

inline void LogBackendSelection(const std::string& selectedBackend,
                                const std::vector<std::string>& availableBackends) {
    std::string message = "Selected backend: " + selectedBackend;
    message += " (Available: ";
    for (size_t i = 0; i < availableBackends.size(); ++i) {
        if (i > 0) message += ", ";
        message += availableBackends[i];
    }
    message += ")";
    
    Diagnostics::GetInstance().LogBackendInfo("System", message);
}

inline void LogContextCreation(bool success, const std::string& errorMessage = "") {
    if (success) {
        Diagnostics::GetInstance().LogPlatformInfo("Graphics context created successfully");
    } else {
        Diagnostics::GetInstance().LogPlatformError(XR_CONTEXT_CREATE_FAILED, 
                                                   "Graphics context creation failed: " + errorMessage);
    }
}

} // namespace diagnostics
} // namespace xraphics
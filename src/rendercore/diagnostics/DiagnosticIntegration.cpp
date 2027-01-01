// DiagnosticIntegration.cpp — Implementation of integration layer

#include "DiagnosticIntegration.h"
#include <sstream>

namespace xraphics {
namespace diagnostics {

void DiagnosticIntegration::Initialize() {
    Diagnostics& diag = Diagnostics::GetInstance();
    if (!diag.IsInitialized()) {
        diag.Initialize();
    }
}

void DiagnosticIntegration::SyncCountersFromLegacy(long long paintCount,
                                                   long long meshFrameCount,
                                                   long long activeTrueCount,
                                                   long long activeFalseCount,
                                                   long long renderMeshesCount,
                                                   long long renderMeshesOk,
                                                   long long presentCount,
                                                   long long swapOk,
                                                   long long swapFail) {
    DiagnosticCounters& counters = DiagnosticCountersGlobal::GetInstance();
    
    counters.Set(CounterType::PAINT_COUNT, paintCount);
    counters.Set(CounterType::MESH_FRAME_COUNT, meshFrameCount);
    counters.Set(CounterType::ACTIVE_TRUE_COUNT, activeTrueCount);
    counters.Set(CounterType::ACTIVE_FALSE_COUNT, activeFalseCount);
    counters.Set(CounterType::RENDER_MESHES_COUNT, renderMeshesCount);
    counters.Set(CounterType::RENDER_MESHES_OK, renderMeshesOk);
    counters.Set(CounterType::PRESENT_COUNT, presentCount);
    counters.Set(CounterType::SWAP_OK, swapOk);
    counters.Set(CounterType::SWAP_FAIL, swapFail);
}

void DiagnosticIntegration::LogBackendInit(const std::string& backendName, bool success,
                                          const std::string& errorMessage) {
    Diagnostics& diag = Diagnostics::GetInstance();
    
    if (success) {
        diag.LogBackendInfo(backendName, "Backend initialized successfully");
        DiagnosticCountersGlobal::GetInstance().Increment(CounterType::BACKEND_INIT_SUCCESS);
    } else {
        diag.LogBackendError(backendName, XR_BACKEND_INIT_FAILED, 
                           "Backend initialization failed: " + errorMessage);
        DiagnosticCountersGlobal::GetInstance().Increment(CounterType::BACKEND_INIT_FAIL);
    }
}

void DiagnosticIntegration::LogOpenGLDevice(const std::string& vendor,
                                           const std::string& renderer,
                                           const std::string& version,
                                           const std::string& glslVersion) {
    Diagnostics& diag = Diagnostics::GetInstance();
    
    std::ostringstream oss;
    oss << "OpenGL Device Information:\n";
    oss << "  Vendor: " << vendor << "\n";
    oss << "  Renderer: " << renderer << "\n";
    oss << "  Version: " << version << "\n";
    oss << "  GLSL Version: " << glslVersion;
    
    diag.LogDeviceInfo(oss.str());
}

void DiagnosticIntegration::LogShaderCompilation(const std::string& shaderType,
                                                const std::string& shaderId,
                                                bool success,
                                                const std::string& errorMessage) {
    Diagnostics& diag = Diagnostics::GetInstance();
    DiagnosticCounters& counters = DiagnosticCountersGlobal::GetInstance();
    
    if (success) {
        diag.LogShaderCompile(shaderType, shaderId);
        if (shaderType == "vertex") {
            counters.Increment(CounterType::SHADER_COMPILE_SUCCESS);
        }
    } else {
        diag.LogShaderError(shaderType, XR_SHADER_COMPILE_FAILED, errorMessage);
        if (shaderType == "vertex") {
            counters.Increment(CounterType::SHADER_COMPILE_FAIL);
        }
    }
}

void DiagnosticIntegration::LogResourceOperation(const std::string& operation,
                                                const std::string& resourceType,
                                                const std::string& resourceId,
                                                bool success,
                                                const std::string& errorMessage) {
    Diagnostics& diag = Diagnostics::GetInstance();
    DiagnosticCounters& counters = DiagnosticCountersGlobal::GetInstance();
    
    std::string message = operation + " " + resourceType + ": " + resourceId;
    
    if (success) {
        diag.Log(LogLevel::DEBUG, LogCategory::RESOURCE, message);
        
        if (operation == "Create") {
            counters.Increment(CounterType::RESOURCE_CREATE_SUCCESS);
        } else if (operation == "Upload") {
            counters.Increment(CounterType::RESOURCE_UPLOAD_SUCCESS);
        } else if (operation == "Destroy") {
            counters.Increment(CounterType::RESOURCE_DESTROY_SUCCESS);
        }
    } else {
        diag.LogResourceError(resourceType, XR_RESOURCE_CREATE_FAILED, 
                            operation + " failed: " + errorMessage);
        
        if (operation == "Create") {
            counters.Increment(CounterType::RESOURCE_CREATE_FAIL);
        } else if (operation == "Upload") {
            counters.Increment(CounterType::RESOURCE_UPLOAD_FAIL);
        } else if (operation == "Destroy") {
            counters.Increment(CounterType::RESOURCE_DESTROY_FAIL);
        }
    }
}

void DiagnosticIntegration::LogRenderStageWithTiming(uint64_t frameNumber,
                                                    RenderStage stage,
                                                    bool success,
                                                    double elapsedMs,
                                                    const std::string& errorMessage) {
    Diagnostics& diag = Diagnostics::GetInstance();
    
    if (success) {
        std::string message = std::string("Stage completed: ") + RenderStageToString(stage) +
                            " (" + std::to_string(elapsedMs) + "ms)";
        diag.LogWithFrame(LogLevel::DEBUG, LogCategory::RENDER, frameNumber, message);
        
        // Update stage-specific counters
        if (stage == RenderStage::SDF_RENDER) {
            DiagnosticCountersGlobal::GetInstance().Increment(CounterType::SDF_RENDER_SUCCESS);
        } else if (stage == RenderStage::MESH_RENDER) {
            DiagnosticCountersGlobal::GetInstance().Increment(CounterType::MESH_RENDER_SUCCESS);
        }
    } else {
        std::string message = std::string("Stage failed: ") + RenderStageToString(stage) +
                            ": " + errorMessage;
        diag.LogWithFrame(LogLevel::ERROR, LogCategory::RENDER, frameNumber, message);
        
        // Update stage-specific counters
        if (stage == RenderStage::SDF_RENDER) {
            DiagnosticCountersGlobal::GetInstance().Increment(CounterType::SDF_RENDER_FAIL);
        } else if (stage == RenderStage::MESH_RENDER) {
            DiagnosticCountersGlobal::GetInstance().Increment(CounterType::MESH_RENDER_FAIL);
        }
    }
}

void DiagnosticIntegration::LogPerformanceMetrics(const std::string& backend,
                                                 double fps,
                                                 double frameTimeMs,
                                                 double cpuTimeMs,
                                                 double gpuTimeMs) {
    Diagnostics& diag = Diagnostics::GetInstance();
    
    std::ostringstream oss;
    oss << "Performance metrics [" << backend << "]:\n";
    oss << "  FPS: " << fps << "\n";
    oss << "  Frame time: " << frameTimeMs << "ms\n";
    oss << "  CPU time: " << cpuTimeMs << "ms\n";
    oss << "  GPU time: " << gpuTimeMs << "ms";
    
    diag.LogPerformanceSummary(oss.str());
}

void DiagnosticIntegration::LogSystemInfoFromLegacy(const std::string& osInfo,
                                                   const std::string& cpuInfo,
                                                   int processorCount,
                                                   const std::string& memoryInfo) {
    Diagnostics& diag = Diagnostics::GetInstance();
    
    std::ostringstream oss;
    oss << "System Information:\n";
    oss << "  OS: " << osInfo << "\n";
    oss << "  CPU: " << cpuInfo << "\n";
    oss << "  Processors: " << processorCount << "\n";
    oss << "  Memory: " << memoryInfo;
    
    diag.LogSystemInfo(oss.str());
}

std::string DiagnosticIntegration::ConvertLegacyReport(const std::string& legacyReport) {
    // Convert legacy diag_launch report format to new diagnostic report format
    std::ostringstream oss;
    
    oss << "========================================\n";
    oss << "Xraphics Diagnostic Report (Legacy Format)\n";
    oss << "========================================\n\n";
    
    oss << "[LEGACY REPORT]\n";
    oss << legacyReport;
    oss << "\n\n";
    
    oss << "[COUNTERS]\n";
    oss << DiagnosticCountersGlobal::GetInstance().ToFormattedString();
    oss << "\n\n";
    
    oss << "[ERROR SUMMARY]\n";
    oss << DiagnosticCountersGlobal::GetInstance().GetErrorSummary();
    
    return oss.str();
}

} // namespace diagnostics
} // namespace xraphics
// DiagnosticIntegrationExample.cpp — Example of integrating diagnostics into xraphics
// This file demonstrates how to hook the diagnostic system into existing code.

#include "DiagnosticIntegration.h"
#include "Diagnostics.h"
#include <cstdio>

using namespace xraphics::diagnostics;

// Example: Hooking into backend initialization
void ExampleBackendInitialization() {
    printf("\n=== Example: Backend Initialization ===\n");
    
    // Initialize diagnostic system
    DiagnosticIntegration::Initialize();
    
    // Log backend selection
    std::vector<std::string> availableBackends = {"OpenGL", "CPU", "OpenCL"};
    LogBackendSelection("OpenGL", availableBackends);
    
    // Simulate backend initialization
    bool initSuccess = true;
    DiagnosticIntegration::LogBackendInit("OpenGL", initSuccess);
    
    // Log context creation
    bool contextCreated = true;
    LogContextCreation(contextCreated);
    
    // Log OpenGL device information
    DiagnosticIntegration::LogOpenGLDevice(
        "NVIDIA Corporation",
        "NVIDIA GeForce RTX 3080/PCIe/SSE2",
        "4.6.0 NVIDIA 472.12",
        "4.60 NVIDIA"
    );
    
    printf("Backend initialization example completed\n");
}

// Example: Hooking into shader compilation
void ExampleShaderCompilation() {
    printf("\n=== Example: Shader Compilation ===\n");
    
    // Simulate vertex shader compilation
    DiagnosticIntegration::LogShaderCompilation("vertex", "mesh_shader.vert", true);
    
    // Simulate fragment shader compilation (with error)
    DiagnosticIntegration::LogShaderCompilation(
        "fragment",
        "mesh_shader.frag",
        false,
        "ERROR: 0:15: '' : syntax error: unexpected token"
    );
    
    printf("Shader compilation example completed\n");
}

// Example: Hooking into resource management
void ExampleResourceManagement() {
    printf("\n=== Example: Resource Management ===\n");
    
    // Simulate texture creation and upload
    DiagnosticIntegration::LogResourceOperation("Create", "Texture", "texture_001", true);
    DiagnosticIntegration::LogResourceOperation("Upload", "Texture", "texture_001", true);
    
    // Simulate VBO creation and upload
    DiagnosticIntegration::LogResourceOperation("Create", "VBO", "vbo_mesh_001", true);
    DiagnosticIntegration::LogResourceOperation("Upload", "VBO", "vbo_mesh_001", true);
    
    // Simulate resource creation failure
    DiagnosticIntegration::LogResourceOperation(
        "Create",
        "Texture",
        "texture_002",
        false,
        "Out of memory"
    );
    
    printf("Resource management example completed\n");
}

// Example: Hooking into render stages
void ExampleRenderStages() {
    printf("\n=== Example: Render Stages ===\n");
    
    uint64_t frameNumber = 12345;
    
    // Simulate a complete render frame
    DiagnosticIntegration::LogRenderStageWithTiming(
        frameNumber, RenderStage::BEGIN_FRAME, true, 0.1
    );
    
    DiagnosticIntegration::LogRenderStageWithTiming(
        frameNumber, RenderStage::SCENE_UPDATE, true, 2.5
    );
    
    DiagnosticIntegration::LogRenderStageWithTiming(
        frameNumber, RenderStage::RESOURCE_UPDATE, true, 1.2
    );
    
    DiagnosticIntegration::LogRenderStageWithTiming(
        frameNumber, RenderStage::SDF_RENDER, true, 15.3
    );
    
    DiagnosticIntegration::LogRenderStageWithTiming(
        frameNumber, RenderStage::MESH_RENDER, true, 8.7
    );
    
    DiagnosticIntegration::LogRenderStageWithTiming(
        frameNumber, RenderStage::LIGHTING, true, 3.4
    );
    
    DiagnosticIntegration::LogRenderStageWithTiming(
        frameNumber, RenderStage::POST_PROCESS, true, 5.6
    );
    
    DiagnosticIntegration::LogRenderStageWithTiming(
        frameNumber, RenderStage::ANTI_ALIASING, true, 4.2
    );
    
    DiagnosticIntegration::LogRenderStageWithTiming(
        frameNumber, RenderStage::PRESENT, true, 2.1
    );
    
    DiagnosticIntegration::LogRenderStageWithTiming(
        frameNumber, RenderStage::END_FRAME, true, 0.3
    );
    
    printf("Render stages example completed\n");
}

// Example: Hooking into performance monitoring
void ExamplePerformanceMonitoring() {
    printf("\n=== Example: Performance Monitoring ===\n");
    
    // Log performance metrics
    DiagnosticIntegration::LogPerformanceMetrics(
        "OpenGL",
        60.0,      // FPS
        16.67,     // Frame time (ms)
        12.5,      // CPU time (ms)
        8.3        // GPU time (ms)
    );
    
    printf("Performance monitoring example completed\n");
}

// Example: Hooking into error handling
void ExampleErrorHandling() {
    printf("\n=== Example: Error Handling ===\n");
    
    Diagnostics& diag = Diagnostics::GetInstance();
    
    // Log various errors
    diag.LogWarning("Deprecated feature used: old_texture_api()");
    
    diag.LogError(XR_RESOURCE_UPLOAD_FAILED, 
                 "Failed to upload texture 'texture_003': out of memory");
    
    diag.LogError(XR_SHADER_COMPILE_FAILED,
                 "Shader compilation failed: syntax error at line 42");
    
    diag.LogFatal(XR_BACKEND_INIT_FAILED,
                 "Critical: Failed to initialize OpenGL backend");
    
    printf("Error handling example completed\n");
}

// Example: Using counters
void ExampleCounters() {
    printf("\n=== Example: Counters ===\n");
    
    DiagnosticCounters& counters = DiagnosticCountersGlobal::GetInstance();
    
    // Simulate some operations
    for (int i = 0; i < 100; ++i) {
        counters.Increment(CounterType::PAINT_COUNT);
        counters.Increment(CounterType::MESH_FRAME_COUNT);
        
        if (i % 10 == 0) {
            counters.Increment(CounterType::RENDER_MESHES_OK);
        }
    }
    
    counters.Increment(CounterType::PRESENT_COUNT);
    counters.Increment(CounterType::SWAP_OK);
    
    // Get counter values
    printf("Paint count: %lld\n", counters.Get(CounterType::PAINT_COUNT));
    printf("Mesh frame count: %lld\n", counters.Get(CounterType::MESH_FRAME_COUNT));
    printf("Render meshes OK: %lld\n", counters.Get(CounterType::RENDER_MESHES_OK));
    printf("Present count: %lld\n", counters.Get(CounterType::PRESENT_COUNT));
    
    // Get formatted string
    printf("\nAll counters:\n%s\n", counters.ToFormattedString().c_str());
    
    printf("Counters example completed\n");
}

// Example: Generating a report
void ExampleReportGeneration() {
    printf("\n=== Example: Report Generation ===\n");
    
    Diagnostics& diag = Diagnostics::GetInstance();
    
    // Generate a report
    std::string report = diag.GenerateReport();
    
    printf("Generated report (%zu bytes)\n", report.length());
    printf("\n--- Report Preview ---\n");
    printf("%s\n", report.substr(0, 500).c_str());
    printf("--- End Preview ---\n");
    
    // Save report to file
    if (diag.SaveReport("example_diagnostic_report.txt")) {
        printf("\nReport saved to example_diagnostic_report.txt\n");
    } else {
        printf("\nFailed to save report\n");
    }
    
    printf("Report generation example completed\n");
}

int main(int argc, char* argv[]) {
    printf("========================================\n");
    printf("Xraphics Diagnostic Integration Examples\n");
    printf("========================================\n");
    
    // Initialize diagnostic system
    if (!Diagnostics::GetInstance().Initialize()) {
        printf("Failed to initialize diagnostic system\n");
        return 1;
    }
    
    printf("Diagnostic system initialized\n");
    
    // Run all examples
    ExampleBackendInitialization();
    ExampleShaderCompilation();
    ExampleResourceManagement();
    ExampleRenderStages();
    ExamplePerformanceMonitoring();
    ExampleErrorHandling();
    ExampleCounters();
    ExampleReportGeneration();
    
    // Shutdown
    Diagnostics::GetInstance().Shutdown();
    
    printf("\n========================================\n");
    printf("All integration examples completed\n");
    printf("========================================\n");
    
    return 0;
}
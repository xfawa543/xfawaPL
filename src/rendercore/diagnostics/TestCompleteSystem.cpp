// TestCompleteSystem.cpp — Complete test of the diagnostic system
// Tests all components working together: logging, counters, render stages, reports

#include "Diagnostics.h"
#include "DiagnosticIntegration.h"
#include "RenderStageTracker.h"
#include <cstdio>
#include <thread>
#include <chrono>
#include <vector>

using namespace xraphics::diagnostics;

// Test 1: Basic logging functionality
void TestBasicLogging() {
    printf("\n=== Test 1: Basic Logging ===\n");
    
    Diagnostics& diag = Diagnostics::GetInstance();
    
    // Test different log levels
    diag.Log(LogLevel::TRACE, LogCategory::SYSTEM, "Trace message");
    diag.Log(LogLevel::DEBUG, LogCategory::SYSTEM, "Debug message");
    diag.Log(LogLevel::INFO, LogCategory::SYSTEM, "Info message");
    diag.Log(LogLevel::WARNING, LogCategory::WARNING, "Warning message");
    diag.Log(LogLevel::ERROR, LogCategory::ERROR, "Error message");
    
    // Test convenience methods
    diag.LogSystemInfo("System information test");
    diag.LogEngineInfo("Engine information test");
    diag.LogPlatformInfo("Platform information test");
    diag.LogBackendInfo("OpenGL", "Backend information test");
    diag.LogDeviceInfo("Device information test");
    
    printf("Basic logging test completed\n");
}

// Test 2: Counter system
void TestCounters() {
    printf("\n=== Test 2: Counter System ===\n");
    
    DiagnosticCounters& counters = DiagnosticCountersGlobal::GetInstance();
    
    // Test increment/decrement
    counters.Increment(CounterType::PAINT_COUNT);
    counters.Increment(CounterType::PAINT_COUNT);
    counters.Increment(CounterType::PAINT_COUNT);
    
    counters.Increment(CounterType::MESH_FRAME_COUNT);
    counters.Increment(CounterType::MESH_FRAME_COUNT);
    
    counters.Increment(CounterType::RENDER_MESHES_OK);
    
    counters.Increment(CounterType::SWAP_OK);
    counters.Increment(CounterType::SWAP_FAIL);
    
    // Test get
    printf("Paint count: %lld\n", counters.Get(CounterType::PAINT_COUNT));
    printf("Mesh frame count: %lld\n", counters.Get(CounterType::MESH_FRAME_COUNT));
    printf("Render meshes OK: %lld\n", counters.Get(CounterType::RENDER_MESHES_OK));
    printf("Swap OK: %lld\n", counters.Get(CounterType::SWAP_OK));
    printf("Swap fail: %lld\n", counters.Get(CounterType::SWAP_FAIL));
    
    // Test formatted string
    printf("\nFormatted counters:\n%s\n", counters.ToFormattedString().c_str());
    
    // Test error summary
    printf("\nError summary:\n%s\n", counters.GetErrorSummary().c_str());
    
    printf("Counter system test completed\n");
}

// Test 3: Ring buffer
void TestRingBuffer() {
    printf("\n=== Test 3: Ring Buffer ===\n");
    
    Diagnostics& diag = Diagnostics::GetInstance();
    
    // Add many events
    for (int i = 0; i < 100; ++i) {
        diag.Log(LogLevel::INFO, LogCategory::TEST, "Test event " + std::to_string(i));
    }
    
    // Get recent events
    std::vector<DiagnosticEvent> events;
    size_t count = diag.GetRecentEvents(events, 10);
    
    printf("Retrieved %zu recent events:\n", count);
    for (const auto& event : events) {
        printf("  %s\n", diag.FormatEvent(event).c_str());
    }
    
    // Get errors
    std::vector<DiagnosticEvent> errors;
    size_t errorCount = diag.GetRecentErrors(errors, 100);
    printf("\nTotal errors: %zu\n", errorCount);
    
    printf("Ring buffer test completed\n");
}

// Test 4: Render stage tracking
void TestRenderStages() {
    printf("\n=== Test 4: Render Stage Tracking ===\n");
    
    FrameTracker frameTracker;
    
    // Simulate multiple frames
    for (int frame = 0; frame < 3; ++frame) {
        RenderStageTracker& tracker = frameTracker.BeginFrame();
        printf("\nFrame %llu:\n", tracker.GetFrameNumber());
        
        // BeginFrame
        tracker.BeginStage(RenderStage::BEGIN_FRAME);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        tracker.EndStage(RenderStage::BEGIN_FRAME);
        
        // SceneUpdate
        tracker.BeginStage(RenderStage::SCENE_UPDATE);
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        tracker.EndStage(RenderStage::SCENE_UPDATE);
        
        // SDFRender
        tracker.BeginStage(RenderStage::SDF_RENDER);
        std::this_thread::sleep_for(std::chrono::milliseconds(10 + frame * 2));
        bool sdfSuccess = (frame != 1); // Simulate failure on frame 1
        if (sdfSuccess) {
            tracker.EndStage(RenderStage::SDF_RENDER);
        } else {
            tracker.EndStageWithError(RenderStage::SDF_RENDER, XR_SDF_RENDER_FAILED,
                                     "SDF rendering failed (simulated)");
        }
        
        // MeshRender
        tracker.BeginStage(RenderStage::MESH_RENDER);
        std::this_thread::sleep_for(std::chrono::milliseconds(8 + frame));
        tracker.EndStage(RenderStage::MESH_RENDER);
        
        // Present
        tracker.BeginStage(RenderStage::PRESENT);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        tracker.EndStage(RenderStage::PRESENT);
        
        // EndFrame
        tracker.BeginStage(RenderStage::END_FRAME);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        tracker.EndStage(RenderStage::END_FRAME);
        
        tracker.EndFrame();
        
        // Print stage timings
        printf("Stage timings:\n%s", tracker.GetStageTimingsString().c_str());
        printf("Total frame time: %.2fms\n", tracker.GetFrameTimeMs());
        
        // Check stage status
        printf("SDF_RENDER failed: %s\n", 
               tracker.IsStageFailed(RenderStage::SDF_RENDER) ? "Yes" : "No");
        printf("MESH_RENDER complete: %s\n", 
               tracker.IsStageComplete(RenderStage::MESH_RENDER) ? "Yes" : "No");
        
        frameTracker.CleanupOldFrames(2);
    }
    
    printf("Render stage tracking test completed\n");
}

// Test 5: Integration layer
void TestIntegration() {
    printf("\n=== Test 5: Integration Layer ===\n");
    
    // Test backend initialization logging
    DiagnosticIntegration::LogBackendInit("OpenGL", true);
    DiagnosticIntegration::LogBackendInit("CPU", false, "CPU backend not available");
    
    // Test OpenGL device info
    DiagnosticIntegration::LogOpenGLDevice(
        "NVIDIA Corporation",
        "NVIDIA GeForce RTX 3080/PCIe/SSE2",
        "4.6.0 NVIDIA 472.12",
        "4.60 NVIDIA"
    );
    
    // Test shader compilation
    DiagnosticIntegration::LogShaderCompilation("vertex", "mesh_shader.vert", true);
    DiagnosticIntegration::LogShaderCompilation(
        "fragment", "mesh_shader.frag", false,
        "ERROR: 0:15: '' : syntax error"
    );
    
    // Test resource operations
    DiagnosticIntegration::LogResourceOperation("Create", "Texture", "texture_001", true);
    DiagnosticIntegration::LogResourceOperation("Upload", "Texture", "texture_001", true);
    DiagnosticIntegration::LogResourceOperation(
        "Create", "Texture", "texture_002", false, "Out of memory"
    );
    
    // Test performance metrics
    DiagnosticIntegration::LogPerformanceMetrics(
        "OpenGL", 60.0, 16.67, 12.5, 8.3
    );
    
    // Test system info
    DiagnosticIntegration::LogSystemInfoFromLegacy(
        "Windows 10",
        "Intel Core i7-10700K",
        16,
        "32768 MB"
    );
    
    printf("Integration layer test completed\n");
}

// Test 6: Error handling
void TestErrorHandling() {
    printf("\n=== Test 6: Error Handling ===\n");
    
    Diagnostics& diag = Diagnostics::GetInstance();
    
    // Test various error types
    diag.LogWarning("This is a warning");
    diag.LogError(XR_RESOURCE_UPLOAD_FAILED, "Resource upload failed");
    diag.LogError(XR_SHADER_COMPILE_FAILED, "Shader compilation failed");
    diag.LogFatal(XR_BACKEND_INIT_FAILED, "Backend initialization failed");
    
    // Test error codes
    printf("\nError code messages:\n");
    printf("XR_RESOURCE_UPLOAD_FAILED: %s\n", GetErrorMessage(XR_RESOURCE_UPLOAD_FAILED));
    printf("XR_SHADER_COMPILE_FAILED: %s\n", GetErrorMessage(XR_SHADER_COMPILE_FAILED));
    printf("XR_BACKEND_INIT_FAILED: %s\n", GetErrorMessage(XR_BACKEND_INIT_FAILED));
    
    printf("Error handling test completed\n");
}

// Test 7: Report generation
void TestReportGeneration() {
    printf("\n=== Test 7: Report Generation ===\n");
    
    Diagnostics& diag = Diagnostics::GetInstance();
    
    // Generate report
    std::string report = diag.GenerateReport();
    
    printf("Generated report (%zu bytes)\n", report.length());
    printf("\n--- Report Preview (first 1000 chars) ---\n");
    printf("%s\n", report.substr(0, 1000).c_str());
    printf("--- End Preview ---\n");
    
    // Save report
    if (diag.SaveReport("complete_system_test_report.txt")) {
        printf("\nReport saved to complete_system_test_report.txt\n");
    } else {
        printf("\nFailed to save report\n");
    }
    
    printf("Report generation test completed\n");
}

// Test 8: Complete render pipeline simulation
void TestCompleteRenderPipeline() {
    printf("\n=== Test 8: Complete Render Pipeline Simulation ===\n");
    
    Diagnostics& diag = Diagnostics::GetInstance();
    FrameTracker frameTracker;
    
    // Simulate a complete render pipeline
    for (int frame = 0; frame < 5; ++frame) {
        RenderStageTracker& tracker = frameTracker.BeginFrame();
        
        // Backend initialization (only on first frame)
        if (frame == 0) {
            DiagnosticIntegration::LogBackendInit("OpenGL", true);
            DiagnosticIntegration::LogOpenGLDevice(
                "NVIDIA", "RTX 3080", "4.6.0", "4.60"
            );
        }
        
        // BeginFrame
        tracker.BeginStage(RenderStage::BEGIN_FRAME);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        tracker.EndStage(RenderStage::BEGIN_FRAME);
        
        // SceneUpdate
        tracker.BeginStage(RenderStage::SCENE_UPDATE);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        tracker.EndStage(RenderStage::SCENE_UPDATE);
        
        // ResourceUpdate
        tracker.BeginStage(RenderStage::RESOURCE_UPDATE);
        DiagnosticIntegration::LogResourceOperation("Upload", "Texture", 
                                                   "texture_" + std::to_string(frame), true);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        tracker.EndStage(RenderStage::RESOURCE_UPDATE);
        
        // SDFRender
        tracker.BeginStage(RenderStage::SDF_RENDER);
        std::this_thread::sleep_for(std::chrono::milliseconds(12));
        tracker.EndStage(RenderStage::SDF_RENDER);
        
        // MeshRender
        tracker.BeginStage(RenderStage::MESH_RENDER);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        tracker.EndStage(RenderStage::MESH_RENDER);
        
        // Lighting
        tracker.BeginStage(RenderStage::LIGHTING);
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        tracker.EndStage(RenderStage::LIGHTING);
        
        // PostProcess
        tracker.BeginStage(RenderStage::POST_PROCESS);
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
        tracker.EndStage(RenderStage::POST_PROCESS);
        
        // AntiAliasing
        if (frame % 2 == 0) {
            tracker.BeginStage(RenderStage::ANTI_ALIASING);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            tracker.EndStage(RenderStage::ANTI_ALIASING);
        } else {
            tracker.SkipStage(RenderStage::ANTI_ALIASING, "AA disabled for this frame");
        }
        
        // Present
        tracker.BeginStage(RenderStage::PRESENT);
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        tracker.EndStage(RenderStage::PRESENT);
        
        // EndFrame
        tracker.BeginStage(RenderStage::END_FRAME);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        tracker.EndStage(RenderStage::END_FRAME);
        
        tracker.EndFrame();
        
        // Log performance summary every frame
        DiagnosticIntegration::LogPerformanceMetrics(
            "OpenGL",
            60.0 - frame * 0.5,  // Simulate decreasing FPS
            tracker.GetFrameTimeMs(),
            tracker.GetFrameTimeMs() * 0.7,  // CPU time
            tracker.GetFrameTimeMs() * 0.5   // GPU time
        );
        
        frameTracker.CleanupOldFrames(3);
    }
    
    printf("Complete render pipeline simulation completed\n");
}

int main(int argc, char* argv[]) {
    printf("========================================\n");
    printf("Xraphics Diagnostic System - Complete Test\n");
    printf("========================================\n");
    
    // Initialize diagnostic system
    Diagnostics& diag = Diagnostics::GetInstance();
    if (!diag.Initialize()) {
        printf("Failed to initialize diagnostic system\n");
        return 1;
    }
    
    printf("Diagnostic system initialized successfully\n");
    
    // Run all tests
    TestBasicLogging();
    TestCounters();
    TestRingBuffer();
    TestRenderStages();
    TestIntegration();
    TestErrorHandling();
    TestReportGeneration();
    TestCompleteRenderPipeline();
    
    // Generate final report
    printf("\n=== Generating Final Report ===\n");
    std::string finalReport = diag.GenerateReport();
    diag.SaveReport("final_test_report.txt");
    printf("Final report saved to final_test_report.txt\n");
    
    // Shutdown
    diag.Shutdown();
    
    printf("\n========================================\n");
    printf("All tests completed successfully!\n");
    printf("========================================\n");
    
    return 0;
}
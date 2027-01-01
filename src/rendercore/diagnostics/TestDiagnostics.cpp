// TestDiagnostics.cpp — Test program for the diagnostic system
// Demonstrates basic usage of the unified diagnostic system

#include "Diagnostics.h"
#include <cstdio>
#include <cstdlib>

using namespace xraphics::diagnostics;

void TestBasicLogging() {
    printf("\n=== Testing Basic Logging ===\n");
    
    Diagnostics& diag = Diagnostics::GetInstance();
    
    // Log system information
    diag.LogSystemInfo("Starting diagnostic test");
    
    // Log engine information
    diag.LogEngineInfo("Xraphics version: 1.3pre");
    diag.LogEngineInfo("Build mode: Release");
    
    // Log platform information
    diag.LogPlatformInfo("Platform: Windows");
    
    // Log backend information
    diag.LogBackendInfo("OpenGL", "Backend initialized successfully");
    diag.LogBackendInfo("OpenGL", "Shader compilation completed");
    
    // Log device information
    diag.LogDeviceInfo("GPU: NVIDIA GeForce RTX 3080");
    diag.LogDeviceInfo("OpenGL Version: 4.6.0");
    
    // Log resource lifecycle
    diag.LogResourceCreate("Texture", "texture_001");
    diag.LogResourceUpload("Texture", "texture_001");
    
    // Log warnings and errors
    diag.LogWarning("This is a warning message");
    diag.LogError(XR_RESOURCE_UPLOAD_FAILED, "Failed to upload texture");
    
    printf("Basic logging test completed\n");
}

void TestRenderStages() {
    printf("\n=== Testing Render Stage Logging ===\n");
    
    Diagnostics& diag = Diagnostics::GetInstance();
    
    uint64_t frameNumber = 1;
    
    // Simulate a render frame
    diag.LogRenderStageBegin(frameNumber, RenderStage::BEGIN_FRAME);
    diag.LogRenderStageBegin(frameNumber, RenderStage::SCENE_UPDATE);
    diag.LogRenderStageEnd(frameNumber, RenderStage::SCENE_UPDATE);
    
    diag.LogRenderStageBegin(frameNumber, RenderStage::SDF_RENDER);
    diag.LogRenderStageEnd(frameNumber, RenderStage::SDF_RENDER);
    
    diag.LogRenderStageBegin(frameNumber, RenderStage::MESH_RENDER);
    diag.LogRenderStageEnd(frameNumber, RenderStage::MESH_RENDER);
    
    diag.LogRenderStageBegin(frameNumber, RenderStage::PRESENT);
    diag.LogRenderStageEnd(frameNumber, RenderStage::PRESENT);
    
    diag.LogRenderStageBegin(frameNumber, RenderStage::END_FRAME);
    diag.LogRenderStageEnd(frameNumber, RenderStage::END_FRAME);
    
    printf("Render stage logging test completed\n");
}

void TestCounters() {
    printf("\n=== Testing Counters ===\n");
    
    Diagnostics& diag = Diagnostics::GetInstance();
    DiagnosticCounters& counters = diag.GetCounters();
    
    // Increment some counters
    counters.Increment(CounterType::PAINT_COUNT);
    counters.Increment(CounterType::PAINT_COUNT);
    counters.Increment(CounterType::PAINT_COUNT);
    
    counters.Increment(CounterType::MESH_FRAME_COUNT);
    counters.Increment(CounterType::MESH_FRAME_COUNT);
    
    counters.Increment(CounterType::RENDER_MESHES_OK);
    counters.Increment(CounterType::RENDER_MESHES_OK);
    
    counters.Increment(CounterType::SWAP_OK);
    
    // Get counter values
    printf("Paint count: %lld\n", counters.Get(CounterType::PAINT_COUNT));
    printf("Mesh frame count: %lld\n", counters.Get(CounterType::MESH_FRAME_COUNT));
    printf("Render meshes OK: %lld\n", counters.Get(CounterType::RENDER_MESHES_OK));
    printf("Swap OK: %lld\n", counters.Get(CounterType::SWAP_OK));
    
    // Get formatted string
    printf("Counters: %s\n", counters.ToFormattedString().c_str());
    
    printf("Counter test completed\n");
}

void TestRingBuffer() {
    printf("\n=== Testing Ring Buffer ===\n");
    
    Diagnostics& diag = Diagnostics::GetInstance();
    
    // Log some events
    for (int i = 0; i < 10; ++i) {
        diag.Log(LogLevel::INFO, LogCategory::TEST, "Test event " + std::to_string(i));
    }
    
    // Get recent events
    std::vector<DiagnosticEvent> events;
    size_t count = diag.GetRecentEvents(events, 5);
    
    printf("Retrieved %zu recent events:\n", count);
    for (const auto& event : events) {
        printf("  %s\n", diag.FormatEvent(event).c_str());
    }
    
    printf("Ring buffer test completed\n");
}

void TestReportGeneration() {
    printf("\n=== Testing Report Generation ===\n");
    
    Diagnostics& diag = Diagnostics::GetInstance();
    
    // Generate a report
    std::string report = diag.GenerateReport();
    
    printf("Generated report (%zu bytes):\n", report.length());
    printf("---\n");
    printf("%s\n", report.c_str());
    printf("---\n");
    
    // Save report to file
    if (diag.SaveReport("test_diagnostic_report.txt")) {
        printf("Report saved to test_diagnostic_report.txt\n");
    } else {
        printf("Failed to save report\n");
    }
    
    printf("Report generation test completed\n");
}

void TestMacroUsage() {
    printf("\n=== Testing Macro Usage ===\n");
    
    // Use convenience macros
    XR_DIAG_SYSTEM("System initialized via macro");
    XR_DIAG_BACKEND("OpenGL", "Backend initialized via macro");
    XR_DIAG_DEVICE("GPU information via macro");
    XR_DIAG_RESOURCE_CREATE("Texture", "texture_002");
    XR_DIAG_WARNING("Warning via macro");
    XR_DIAG_ERROR(XR_INTERNAL_ERROR, "Error via macro");
    
    printf("Macro usage test completed\n");
}

int main(int argc, char* argv[]) {
    printf("========================================\n");
    printf("Xraphics Diagnostic System Test\n");
    printf("========================================\n");
    
    // Initialize the diagnostic system
    Diagnostics& diag = Diagnostics::GetInstance();
    if (!diag.Initialize()) {
        printf("Failed to initialize diagnostic system\n");
        return 1;
    }
    
    printf("Diagnostic system initialized successfully\n");
    
    // Run tests
    TestBasicLogging();
    TestRenderStages();
    TestCounters();
    TestRingBuffer();
    TestReportGeneration();
    TestMacroUsage();
    
    // Shutdown the diagnostic system
    diag.Shutdown();
    
    printf("\n========================================\n");
    printf("All tests completed successfully\n");
    printf("========================================\n");
    
    return 0;
}
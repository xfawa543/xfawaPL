// RenderStageExample.cpp — Example of using RenderStageTracker
// Demonstrates how to integrate render stage tracking into xraphics

#include "RenderStageTracker.h"
#include "Diagnostics.h"
#include <cstdio>
#include <thread>
#include <chrono>

using namespace xraphics::diagnostics;

// Example: Basic render stage tracking
void ExampleBasicRenderStages() {
    printf("\n=== Example: Basic Render Stage Tracking ===\n");
    
    // Initialize diagnostic system
    Diagnostics& diag = Diagnostics::GetInstance();
    if (!diag.IsInitialized()) {
        diag.Initialize();
    }
    
    // Create a frame tracker
    FrameTracker frameTracker;
    
    // Begin a new frame
    RenderStageTracker& tracker = frameTracker.BeginFrame();
    uint64_t frameNumber = tracker.GetFrameNumber();
    
    printf("Starting frame %llu\n", frameNumber);
    
    // BeginFrame stage
    tracker.BeginStage(RenderStage::BEGIN_FRAME);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    tracker.EndStage(RenderStage::BEGIN_FRAME);
    
    // SceneUpdate stage
    tracker.BeginStage(RenderStage::SCENE_UPDATE);
    std::this_thread::sleep_for(std::chrono::milliseconds(3));
    tracker.EndStage(RenderStage::SCENE_UPDATE);
    
    // ResourceUpdate stage
    tracker.BeginStage(RenderStage::RESOURCE_UPDATE);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    tracker.EndStage(RenderStage::RESOURCE_UPDATE);
    
    // SDFRender stage
    tracker.BeginStage(RenderStage::SDF_RENDER);
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    tracker.EndStage(RenderStage::SDF_RENDER);
    
    // MeshRender stage
    tracker.BeginStage(RenderStage::MESH_RENDER);
    std::this_thread::sleep_for(std::chrono::milliseconds(8));
    tracker.EndStage(RenderStage::MESH_RENDER);
    
    // Lighting stage
    tracker.BeginStage(RenderStage::LIGHTING);
    std::this_thread::sleep_for(std::chrono::milliseconds(4));
    tracker.EndStage(RenderStage::LIGHTING);
    
    // PostProcess stage
    tracker.BeginStage(RenderStage::POST_PROCESS);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    tracker.EndStage(RenderStage::POST_PROCESS);
    
    // AntiAliasing stage
    tracker.BeginStage(RenderStage::ANTI_ALIASING);
    std::this_thread::sleep_for(std::chrono::milliseconds(4));
    tracker.EndStage(RenderStage::ANTI_ALIASING);
    
    // Present stage
    tracker.BeginStage(RenderStage::PRESENT);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    tracker.EndStage(RenderStage::PRESENT);
    
    // EndFrame stage
    tracker.BeginStage(RenderStage::END_FRAME);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    tracker.EndStage(RenderStage::END_FRAME);
    
    // End the frame
    tracker.EndFrame();
    
    // Print stage timings
    printf("\nStage Timings:\n");
    printf("%s", tracker.GetStageTimingsString().c_str());
    printf("Total frame time: %.2fms\n", tracker.GetFrameTimeMs());
    
    printf("Basic render stage tracking example completed\n");
}

// Example: Using RAII scoped stages
void ExampleScopedRenderStages() {
    printf("\n=== Example: Scoped Render Stages (RAII) ===\n");
    
    Diagnostics& diag = Diagnostics::GetInstance();
    if (!diag.IsInitialized()) {
        diag.Initialize();
    }
    
    FrameTracker frameTracker;
    RenderStageTracker& tracker = frameTracker.BeginFrame();
    
    printf("Starting frame %llu with RAII stages\n", tracker.GetFrameNumber());
    
    // Use scoped stages for automatic management
    {
        ScopedRenderStage stage(tracker, RenderStage::BEGIN_FRAME);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        stage.Success();
    }
    
    {
        ScopedRenderStage stage(tracker, RenderStage::SCENE_UPDATE);
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        stage.Success();
    }
    
    {
        ScopedRenderStage stage(tracker, RenderStage::SDF_RENDER);
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        stage.Success();
    }
    
    {
        ScopedRenderStage stage(tracker, RenderStage::MESH_RENDER);
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
        
        // Simulate a failure
        if (false) { // Change to true to test error handling
            stage.Fail(XR_MESH_RENDER_FAILED, "Mesh rendering failed: invalid geometry");
        } else {
            stage.Success();
        }
    }
    
    {
        ScopedRenderStage stage(tracker, RenderStage::PRESENT);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        stage.Success();
    }
    
    {
        ScopedRenderStage stage(tracker, RenderStage::END_FRAME);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        stage.Success();
    }
    
    tracker.EndFrame();
    
    printf("\nStage Timings:\n");
    printf("%s", tracker.GetStageTimingsString().c_str());
    
    printf("Scoped render stages example completed\n");
}

// Example: Error handling in render stages
void ExampleRenderStageErrors() {
    printf("\n=== Example: Render Stage Error Handling ===\n");
    
    Diagnostics& diag = Diagnostics::GetInstance();
    if (!diag.IsInitialized()) {
        diag.Initialize();
    }
    
    FrameTracker frameTracker;
    RenderStageTracker& tracker = frameTracker.BeginFrame();
    
    printf("Starting frame %llu with error handling\n", tracker.GetFrameNumber());
    
    // Successful stages
    tracker.BeginStage(RenderStage::BEGIN_FRAME);
    tracker.EndStage(RenderStage::BEGIN_FRAME);
    
    tracker.BeginStage(RenderStage::SCENE_UPDATE);
    tracker.EndStage(RenderStage::SCENE_UPDATE);
    
    // Simulate SDF render failure
    tracker.BeginStage(RenderStage::SDF_RENDER);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    tracker.EndStageWithError(RenderStage::SDF_RENDER, XR_SDF_RENDER_FAILED,
                             "SDF rendering failed: insufficient device memory");
    
    // Even after an error, we can continue with other stages
    tracker.BeginStage(RenderStage::MESH_RENDER);
    std::this_thread::sleep_for(std::chrono::milliseconds(8));
    tracker.EndStage(RenderStage::MESH_RENDER);
    
    // Simulate a skipped stage
    tracker.BeginStage(RenderStage::LIGHTING);
    tracker.SkipStage(RenderStage::LIGHTING, "Lighting disabled in config");
    
    // Present stage
    tracker.BeginStage(RenderStage::PRESENT);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    tracker.EndStage(RenderStage::PRESENT);
    
    tracker.EndFrame();
    
    printf("\nStage Timings:\n");
    printf("%s", tracker.GetStageTimingsString().c_str());
    
    // Check stage status
    printf("\nStage Status:\n");
    printf("SDF_RENDER complete: %s\n", tracker.IsStageComplete(RenderStage::SDF_RENDER) ? "Yes" : "No");
    printf("SDF_RENDER failed: %s\n", tracker.IsStageFailed(RenderStage::SDF_RENDER) ? "Yes" : "No");
    printf("MESH_RENDER complete: %s\n", tracker.IsStageComplete(RenderStage::MESH_RENDER) ? "Yes" : "No");
    
    printf("Render stage error handling example completed\n");
}

// Example: Performance monitoring with stage timings
void ExamplePerformanceMonitoring() {
    printf("\n=== Example: Performance Monitoring ===\n");
    
    Diagnostics& diag = Diagnostics::GetInstance();
    if (!diag.IsInitialized()) {
        diag.Initialize();
    }
    
    FrameTracker frameTracker;
    
    // Simulate multiple frames
    for (int frame = 0; frame < 5; ++frame) {
        RenderStageTracker& tracker = frameTracker.BeginFrame();
        
        printf("\nFrame %llu:\n", tracker.GetFrameNumber());
        
        // Simulate varying stage times
        tracker.BeginStage(RenderStage::BEGIN_FRAME);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        tracker.EndStage(RenderStage::BEGIN_FRAME);
        
        tracker.BeginStage(RenderStage::SDF_RENDER);
        std::this_thread::sleep_for(std::chrono::milliseconds(10 + frame * 2));
        tracker.EndStage(RenderStage::SDF_RENDER);
        
        tracker.BeginStage(RenderStage::MESH_RENDER);
        std::this_thread::sleep_for(std::chrono::milliseconds(5 + frame));
        tracker.EndStage(RenderStage::MESH_RENDER);
        
        tracker.BeginStage(RenderStage::PRESENT);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        tracker.EndStage(RenderStage::PRESENT);
        
        tracker.EndFrame();
        
        // Log performance summary
        printf("  SDF: %.2fms, Mesh: %.2fms, Present: %.2fms, Total: %.2fms\n",
               tracker.GetStageTimeMs(RenderStage::SDF_RENDER),
               tracker.GetStageTimeMs(RenderStage::MESH_RENDER),
               tracker.GetStageTimeMs(RenderStage::PRESENT),
               tracker.GetFrameTimeMs());
        
        // Clean up old frames periodically
        frameTracker.CleanupOldFrames(3);
    }
    
    printf("Performance monitoring example completed\n");
}

// Example: Integration with actual render loop
void ExampleRenderLoopIntegration() {
    printf("\n=== Example: Render Loop Integration ===\n");
    
    Diagnostics& diag = Diagnostics::GetInstance();
    if (!diag.IsInitialized()) {
        diag.Initialize();
    }
    
    FrameTracker frameTracker;
    
    // Simulate a render loop
    const int maxFrames = 10;
    for (int i = 0; i < maxFrames; ++i) {
        RenderStageTracker& tracker = frameTracker.BeginFrame();
        
        // BeginFrame
        tracker.BeginStage(RenderStage::BEGIN_FRAME);
        // ... actual begin frame code ...
        tracker.EndStage(RenderStage::BEGIN_FRAME);
        
        // SceneUpdate
        tracker.BeginStage(RenderStage::SCENE_UPDATE);
        // ... actual scene update code ...
        tracker.EndStage(RenderStage::SCENE_UPDATE);
        
        // ResourceUpdate
        tracker.BeginStage(RenderStage::RESOURCE_UPDATE);
        // ... actual resource update code ...
        tracker.EndStage(RenderStage::RESOURCE_UPDATE);
        
        // SDFRender
        tracker.BeginStage(RenderStage::SDF_RENDER);
        // ... actual SDF render code ...
        bool sdfSuccess = true; // Simulate success
        if (sdfSuccess) {
            tracker.EndStage(RenderStage::SDF_RENDER);
        } else {
            tracker.EndStageWithError(RenderStage::SDF_RENDER, XR_SDF_RENDER_FAILED,
                                     "SDF render failed");
        }
        
        // MeshRender
        tracker.BeginStage(RenderStage::MESH_RENDER);
        // ... actual mesh render code ...
        bool meshSuccess = true; // Simulate success
        if (meshSuccess) {
            tracker.EndStage(RenderStage::MESH_RENDER);
        } else {
            tracker.EndStageWithError(RenderStage::MESH_RENDER, XR_MESH_RENDER_FAILED,
                                     "Mesh render failed");
        }
        
        // Present
        tracker.BeginStage(RenderStage::PRESENT);
        // ... actual present code ...
        tracker.EndStage(RenderStage::PRESENT);
        
        // EndFrame
        tracker.BeginStage(RenderStage::END_FRAME);
        // ... actual end frame code ...
        tracker.EndStage(RenderStage::END_FRAME);
        
        tracker.EndFrame();
        
        // Simulate frame time
        std::this_thread::sleep_for(std::chrono::milliseconds(16)); // ~60 FPS
        
        // Clean up old trackers
        frameTracker.CleanupOldFrames(5);
    }
    
    printf("Render loop integration example completed\n");
}

// Example: Advanced stage tracking with conditional stages
void ExampleConditionalStages() {
    printf("\n=== Example: Conditional Stage Tracking ===\n");
    
    Diagnostics& diag = Diagnostics::GetInstance();
    if (!diag.IsInitialized()) {
        diag.Initialize();
    }
    
    FrameTracker frameTracker;
    RenderStageTracker& tracker = frameTracker.BeginFrame();
    
    printf("Starting frame %llu with conditional stages\n", tracker.GetFrameNumber());
    
    // Always present stages
    tracker.BeginStage(RenderStage::BEGIN_FRAME);
    tracker.EndStage(RenderStage::BEGIN_FRAME);
    
    // Conditional SDF render
    bool enableSDF = true;
    if (enableSDF) {
        tracker.BeginStage(RenderStage::SDF_RENDER);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        tracker.EndStage(RenderStage::SDF_RENDER);
    } else {
        tracker.SkipStage(RenderStage::SDF_RENDER, "SDF rendering disabled");
    }
    
    // Conditional mesh render
    bool enableMesh = true;
    if (enableMesh) {
        tracker.BeginStage(RenderStage::MESH_RENDER);
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
        tracker.EndStage(RenderStage::MESH_RENDER);
    } else {
        tracker.SkipStage(RenderStage::MESH_RENDER, "Mesh rendering disabled");
    }
    
    // Conditional anti-aliasing
    bool enableAA = false;
    if (enableAA) {
        tracker.BeginStage(RenderStage::ANTI_ALIASING);
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
        tracker.EndStage(RenderStage::ANTI_ALIASING);
    } else {
        tracker.SkipStage(RenderStage::ANTI_ALIASING, "Anti-aliasing disabled in config");
    }
    
    // Always present
    tracker.BeginStage(RenderStage::PRESENT);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    tracker.EndStage(RenderStage::PRESENT);
    
    tracker.EndFrame();
    
    printf("\nStage Timings:\n");
    printf("%s", tracker.GetStageTimingsString().c_str());
    
    printf("Conditional stage tracking example completed\n");
}

int main(int argc, char* argv[]) {
    printf("========================================\n");
    printf("Xraphics Render Stage Tracker Examples\n");
    printf("========================================\n");
    
    // Initialize diagnostic system
    Diagnostics& diag = Diagnostics::GetInstance();
    if (!diag.Initialize()) {
        printf("Failed to initialize diagnostic system\n");
        return 1;
    }
    
    printf("Diagnostic system initialized\n");
    
    // Run all examples
    ExampleBasicRenderStages();
    ExampleScopedRenderStages();
    ExampleRenderStageErrors();
    ExamplePerformanceMonitoring();
    ExampleRenderLoopIntegration();
    ExampleConditionalStages();
    
    // Shutdown
    diag.Shutdown();
    
    printf("\n========================================\n");
    printf("All render stage examples completed\n");
    printf("========================================\n");
    
    return 0;
}
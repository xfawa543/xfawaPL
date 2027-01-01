#pragma once
// RenderStageTracker.h — Track render stages with timing and error context
// Provides detailed tracking of each render stage with automatic timing.

#include "Diagnostics.h"
#include <chrono>
#include <string>
#include <vector>

namespace xraphics {
namespace diagnostics {

// Render stage tracker with automatic timing
class RenderStageTracker {
public:
    explicit RenderStageTracker(uint64_t frameNumber)
        : frameNumber_(frameNumber)
        , frameStartTime_(Clock::now()) {
    }
    
    // Begin a render stage
    void BeginStage(RenderStage stage) {
        StageInfo info;
        info.stage = stage;
        info.startTime = Clock::now();
        info.isActive = true;
        
        currentStages_.push_back(info);
        
        // Log stage begin
        Diagnostics::GetInstance().LogRenderStageBegin(frameNumber_, stage);
    }
    
    // End a render stage with success
    void EndStage(RenderStage stage) {
        EndStageInternal(stage, true, "");
    }
    
    // End a render stage with failure
    void EndStageWithError(RenderStage stage, int errorCode, const std::string& errorMessage) {
        EndStageInternal(stage, false, errorMessage);
        Diagnostics::GetInstance().LogRenderStageError(frameNumber_, stage, errorCode, errorMessage);
    }
    
    // End a render stage with error message (no error code)
    void EndStageWithError(RenderStage stage, const std::string& errorMessage) {
        EndStageWithError(stage, XR_INTERNAL_ERROR, errorMessage);
    }
    
    // Skip a render stage
    void SkipStage(RenderStage stage, const std::string& reason = "") {
        auto endTime = Clock::now();
        
        // Find the stage and mark it as skipped
        for (auto& info : currentStages_) {
            if (info.stage == stage && info.isActive) {
                info.isActive = false;
                info.endTime = endTime;
                info.elapsedMs = std::chrono::duration<double, std::milli>(endTime - info.startTime).count();
                info.skipped = true;
                info.skipReason = reason;
                break;
            }
        }
        
        // Log stage skip
        std::string message = "Stage skipped: " + std::string(RenderStageToString(stage));
        if (!reason.empty()) {
            message += " (" + reason + ")";
        }
        Diagnostics::GetInstance().LogWithFrame(LogLevel::DEBUG, LogCategory::RENDER, 
                                               frameNumber_, message);
    }
    
    // End the frame
    void EndFrame() {
        auto frameEndTime = Clock::now();
        double totalFrameMs = std::chrono::duration<double, std::milli>(frameEndTime - frameStartTime_).count();
        
        // End any remaining active stages
        for (auto& info : currentStages_) {
            if (info.isActive) {
                EndStageInternal(info.stage, true, "");
            }
        }
        
        // Log frame summary
        std::string summary = "Frame " + std::to_string(frameNumber_) + " completed in " + 
                            std::to_string(totalFrameMs) + "ms";
        Diagnostics::GetInstance().LogWithFrame(LogLevel::DEBUG, LogCategory::RENDER, 
                                               frameNumber_, summary);
    }
    
    // Get the current frame number
    uint64_t GetFrameNumber() const {
        return frameNumber_;
    }
    
    // Get the total frame time
    double GetFrameTimeMs() const {
        auto now = Clock::now();
        return std::chrono::duration<double, std::milli>(now - frameStartTime_).count();
    }
    
    // Get stage timing
    double GetStageTimeMs(RenderStage stage) const {
        for (const auto& info : currentStages_) {
            if (info.stage == stage && !info.isActive) {
                return info.elapsedMs;
            }
        }
        return 0.0;
    }
    
    // Check if a stage completed successfully
    bool IsStageComplete(RenderStage stage) const {
        for (const auto& info : currentStages_) {
            if (info.stage == stage && !info.isActive && !info.failed) {
                return true;
            }
        }
        return false;
    }
    
    // Check if a stage failed
    bool IsStageFailed(RenderStage stage) const {
        for (const auto& info : currentStages_) {
            if (info.stage == stage && info.failed) {
                return true;
            }
        }
        return false;
    }
    
    // Get all stage timings as a formatted string
    std::string GetStageTimingsString() const {
        std::string result;
        for (const auto& info : currentStages_) {
            result += RenderStageToString(info.stage);
            result += ": " + std::to_string(info.elapsedMs) + "ms";
            if (info.failed) {
                result += " (FAILED)";
            } else if (info.skipped) {
                result += " (SKIPPED)";
            }
            result += "\n";
        }
        return result;
    }

private:
    using Clock = std::chrono::high_resolution_clock;
    
    struct StageInfo {
        RenderStage stage;
        Clock::time_point startTime;
        Clock::time_point endTime;
        double elapsedMs;
        bool isActive;
        bool failed;
        bool skipped;
        std::string skipReason;
        
        StageInfo() : elapsedMs(0), isActive(false), failed(false), skipped(false) {}
    };
    
    void EndStageInternal(RenderStage stage, bool success, const std::string& errorMessage) {
        auto endTime = Clock::now();
        
        // Find the stage and update it
        for (auto& info : currentStages_) {
            if (info.stage == stage && info.isActive) {
                info.isActive = false;
                info.endTime = endTime;
                info.elapsedMs = std::chrono::duration<double, std::milli>(endTime - info.startTime).count();
                info.failed = !success;
                
                // Log stage end
                if (success) {
                    Diagnostics::GetInstance().LogRenderStageEnd(frameNumber_, stage);
                    
                    // Log timing if performance logging is enabled
                    if (Diagnostics::GetInstance().GetConfig().enablePerformanceStats) {
                        std::string message = std::string("Stage completed: ") + 
                                            RenderStageToString(stage) + 
                                            " (" + std::to_string(info.elapsedMs) + "ms)";
                        Diagnostics::GetInstance().LogWithFrame(LogLevel::DEBUG, 
                                                              LogCategory::PERFORMANCE, 
                                                              frameNumber_, message);
                    }
                }
                
                break;
            }
        }
    }
    
    uint64_t frameNumber_;
    Clock::time_point frameStartTime_;
    std::vector<StageInfo> currentStages_;
};

// RAII helper for automatic stage tracking
class ScopedRenderStage {
public:
    ScopedRenderStage(RenderStageTracker& tracker, RenderStage stage)
        : tracker_(tracker), stage_(stage) {
        tracker_.BeginStage(stage_);
    }
    
    ~ScopedRenderStage() {
        // If the stage is still active, end it (assume success unless marked as failed)
        // Note: This is a fallback; explicit EndStage/EndStageWithError should be used
    }
    
    // Mark the stage as failed
    void Fail(int errorCode, const std::string& errorMessage) {
        tracker_.EndStageWithError(stage_, errorCode, errorMessage);
        failed_ = true;
    }
    
    // Mark the stage as failed with just a message
    void Fail(const std::string& errorMessage) {
        Fail(XR_INTERNAL_ERROR, errorMessage);
    }
    
    // Mark the stage as successful (explicit)
    void Success() {
        tracker_.EndStage(stage_);
        completed_ = true;
    }
    
    // Skip the stage
    void Skip(const std::string& reason = "") {
        tracker_.SkipStage(stage_, reason);
        skipped_ = true;
    }
    
    // Check if the stage was handled
    bool IsCompleted() const { return completed_; }
    bool IsFailed() const { return failed_; }
    bool IsSkipped() const { return skipped_; }

private:
    RenderStageTracker& tracker_;
    RenderStage stage_;
    bool completed_ = false;
    bool failed_ = false;
    bool skipped_ = false;
};

// Frame tracker helper
class FrameTracker {
public:
    FrameTracker() : currentFrame_(0) {}
    
    // Begin a new frame
    RenderStageTracker& BeginFrame() {
        currentFrame_++;
        trackers_.push_back(RenderStageTracker(currentFrame_));
        return trackers_.back();
    }
    
    // End the current frame
    void EndFrame() {
        if (!trackers_.empty()) {
            trackers_.back().EndFrame();
        }
    }
    
    // Get the current frame tracker
    RenderStageTracker& GetCurrentTracker() {
        if (trackers_.empty()) {
            BeginFrame();
        }
        return trackers_.back();
    }
    
    // Get the current frame number
    uint64_t GetCurrentFrame() const {
        return currentFrame_;
    }
    
    // Clean up old trackers (keep only the last N frames)
    void CleanupOldFrames(size_t keepFrames = 10) {
        if (trackers_.size() > keepFrames) {
            trackers_.erase(trackers_.begin(), trackers_.end() - keepFrames);
        }
    }

private:
    uint64_t currentFrame_;
    std::vector<RenderStageTracker> trackers_;
};

} // namespace diagnostics
} // namespace xraphics
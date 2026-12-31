#pragma once
// CPUBackend.h — CPU SDF Ray March Backend (Reference implementation)
// Always available on all platforms. Used to verify GPU output.

#include "../IRenderBackend.h"
#include <vector>
#include <cstdint>

class CPUBackend : public IRenderBackend {
public:
    CPUBackend() = default;
    ~CPUBackend() override { Shutdown(); }

    // IRenderBackend
    bool Init(HWND hwnd, const RenderConfig& config) override;
    void Shutdown() override;
    void BeginFrame() override;
    void Render(const RenderView& view, const std::vector<RenderObject>& objects) override;
    void EndFrame() override;
    void Present(HDC hdc, int destX, int destY, int destW, int destH) override;
    void OnResize(int width, int height) override;

    BackendType GetType() const override { return BackendType::CPU; }
    BackendCapabilities GetCapabilities() const override {
        BackendCapabilities c;
        c.supportsCompute = true;
        c.supportsDisplay = true;
        c.name = "CPU Reference";
        return c;
    }
    BackendMemory GetMemoryUsage() const override;
    BackendPerf GetPerformanceInfo() const override;

    const uint32_t* GetFramePixels() const override { return pixelBuffer_.data(); }
    int GetFrameWidth() const override { return renderW_; }
    int GetFrameHeight() const override { return renderH_; }
    bool IsReference() const override { return true; }

    // Access to internal profiling data (for benchmark collection)
    double GetProfilerFrameMs() const { return perf_.frameTimeMs; }
    double GetProfilerComputeMs() const { return perf_.computeTimeMs; }
    double GetProfilerRenderMs() const;

private:
    // Internal rendering is done by delegating to xfawa_winrt.cpp functions
    // (they are declared here as extern; actual definitions stay in xfawa_winrt.cpp
    //  to avoid a monolithic refactoring)

    RenderConfig config_ = {};
    int renderW_ = 0, renderH_ = 0;
    std::vector<uint32_t> pixelBuffer_;
    std::vector<RenderObject> sceneObjects_;
    BackendPerf perf_;

    HDC memDC_ = nullptr;
    HBITMAP hBitmap_ = nullptr;
    void* dibBits_ = nullptr;

    void ResizeInternal(int w, int h);
};

#pragma once
// OpenGLBackend.h — OpenGL Display Backend
// Inherits IRenderBackend. Display-only: receives pixel buffer, uploads as texture, draws fullscreen quad.

#include "../IRenderBackend.h"
#include <gl/GL.h>

class OpenGLBackend : public IRenderBackend {
public:
    OpenGLBackend() = default;
    ~OpenGLBackend() override { Shutdown(); }

    // IRenderBackend
    bool Init(HWND hwnd, const RenderConfig& config) override;
    void Shutdown() override;
    void BeginFrame() override;
    void Render(const RenderView& view, const std::vector<RenderObject>& objects) override;
    void EndFrame() override;
    void Present(HDC hdc, int destX, int destY, int destW, int destH) override;
    void OnResize(int width, int height) override;

    BackendType GetType() const override { return BackendType::OpenGL; }
    BackendCapabilities GetCapabilities() const override {
        BackendCapabilities c;
        c.supportsDisplay = true;
        c.name = "OpenGL Display";
        return c;
    }
    BackendMemory GetMemoryUsage() const override;
    BackendPerf GetPerformanceInfo() const override;
    double GetLastGpuMs() const { return lastGpuMs_; }

    const uint32_t* GetFramePixels() const override { return pixels_; }
    int GetFrameWidth() const override { return texW_; }
    int GetFrameHeight() const override { return texH_; }

    // Store external pixel buffer reference for display
    void SetPixelSource(const uint32_t* pixels, int w, int h) override {
        pixels_ = pixels;
        srcW_ = w;
        srcH_ = h;
    }

private:
    HWND hwnd_ = nullptr;
    HDC hdc_ = nullptr;
    HGLRC hglrc_ = nullptr;
    GLuint texture_ = 0;
    int texW_ = 0, texH_ = 0;
    int srcW_ = 0, srcH_ = 0;
    bool initialized_ = false;

    const uint32_t* pixels_ = nullptr;

    BackendPerf perf_; // existing perf info
    GLuint timerQuery_ = 0; // GL timer query for backend GPU time
    double lastGpuMs_ = 0.0; // last frame GPU time in ms
    RenderConfig config_;

    void CreateTexture();
    void DestroyTexture();
};

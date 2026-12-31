// CPUBackend.cpp — CPU SDF Ray March Backend implementation
// Delegates 3D rendering to existing functions in xfawa_winrt.cpp.
// Display (Present) is handled by WM_PAINT + OpenGL display backend.

#include "CPUBackend.h"
#include <cstring>

// Forward declaration of the existing render function in xfawa_winrt.cpp
extern void xr_cpu_render_frame(uint32_t* pixels, int width, int height,
                                const std::vector<RenderObject>& objects);

// ---- Init ----
bool CPUBackend::Init(HWND hwnd, const RenderConfig& config) {
    (void)hwnd;
    config_ = config;
    renderW_ = (int)config.width;
    renderH_ = (int)config.height;
    pixelBuffer_.resize(renderW_ * renderH_);
    perf_.reset();
    return true;
}

// ---- Shutdown ----
void CPUBackend::Shutdown() {
    pixelBuffer_.clear();
    renderW_ = renderH_ = 0;
}

// ---- Begin / End Frame ----
void CPUBackend::BeginFrame() { perf_.reset(); }
void CPUBackend::EndFrame() {}

// ---- Render (delegates to xfawa_winrt.cpp) ----
void CPUBackend::Render(const RenderView& view, const std::vector<RenderObject>& objects) {
    if (renderW_ <= 0 || renderH_ <= 0) return;
    pixelBuffer_.resize(renderW_ * renderH_);
    xr_cpu_render_frame(pixelBuffer_.data(), renderW_, renderH_, objects);
    (void)view; // view parameters passed through extern function
}

// ---- Present (no-op: display is handled by OpenGLBackend + WM_PAINT) ----
void CPUBackend::Present(HDC hdc, int destX, int destY, int destW, int destH) {
    (void)hdc; (void)destX; (void)destY; (void)destW; (void)destH;
    // CPU backend does NOT handle display directly.
    // The WM_PAINT handler composites 2D+3D and calls the active display backend.
}

// ---- OnResize ----
void CPUBackend::OnResize(int width, int height) {
    if (width == renderW_ && height == renderH_) return;
    renderW_ = width;
    renderH_ = height;
    pixelBuffer_.resize(width * height);
}

// ---- Memory ----
BackendMemory CPUBackend::GetMemoryUsage() const {
    BackendMemory mem;
    mem.totalBytes = pixelBuffer_.capacity() * sizeof(uint32_t);
    return mem;
}

// ---- Perf ----
BackendPerf CPUBackend::GetPerformanceInfo() const { return perf_; }

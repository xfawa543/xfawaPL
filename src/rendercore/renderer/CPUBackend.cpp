// CPUBackend.cpp — CPU SDF Ray March Backend implementation
// Delegates 3D rendering to existing functions in xfawa_winrt.cpp.
// Display (Present) is handled by WM_PAINT + OpenGL display backend.

#include "CPUBackend.h"
#include "xr_scene_types.h"
#include <cstring>
#include <vector>

// Private core implementation in xfawa_winrt.cpp (SDF multi-primitive march).
// Not part of any public API; declared here so the bridge can forward to it.
void renderMultiPrimitiveFrame(uint32_t* pixels, int width, int height,
                               const std::vector<XRSceneObject>& objects);

// Bridge CPUBackend → renderMultiPrimitiveFrame (S3: moved here from
// xfawa_winrt.cpp, next to its only caller). Name, signature, linkage and
// behavior unchanged.
void xr_cpu_render_frame(uint32_t* pixels, int width, int height,
                         const std::vector<RenderObject>& objects) {
    // Convert RenderObject vector to XRSceneObject vector (matching the existing API)
    std::vector<XRSceneObject> sceneObjs;
    sceneObjs.reserve(objects.size());
    for (auto& o : objects) {
        XRSceneObject so;
        so.sceneType = o.sceneType;
        so.posX = o.posX; so.posY = o.posY; so.posZ = o.posZ;
        so.sizeX = o.sizeX; so.sizeY = o.sizeY; so.sizeZ = o.sizeZ;
        so.color = o.color;
        so.rotation = o.rotation;
        sceneObjs.push_back(so);
    }
    // Call the existing CPU render function
    renderMultiPrimitiveFrame(pixels, width, height, sceneObjs);
}

// ---- Init ----
bool CPUBackend::Init(XrWindowHandle window, const RenderConfig& config) {
    (void)window;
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
void CPUBackend::Present(XrSurfaceHandle surface, int destX, int destY, int destW, int destH) {
    (void)surface; (void)destX; (void)destY; (void)destW; (void)destH;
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

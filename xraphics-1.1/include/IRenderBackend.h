#pragma once
// IRenderBackend.h — Unified Backend Interface for Xraphics
// All backends (CPU, OpenGL, OpenCL, Vulkan) must implement this interface.
// Renderer NEVER directly depends on any concrete backend.

#include <cstdint>
#include <string>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

// ---- Backend type ----
enum class BackendType {
    CPU,       // Reference backend (always available)
    OpenGL,    // Display only
    OpenCL,    // Compute only
    Vulkan,    // Compute + Display (future)
    Unknown,
};

// ---- Capabilities ----
struct BackendCapabilities {
    bool supportsCompute  = false;
    bool supportsDisplay  = false;
    bool supportsInterop  = false;
    bool supportsAsync    = false;
    std::string name;
};

// ---- Memory info ----
struct BackendMemory {
    uint64_t totalBytes    = 0;
    uint64_t textureBytes  = 0;
    uint64_t bufferBytes   = 0;
    uint64_t kernelBytes   = 0;
    void reset() { totalBytes = textureBytes = bufferBytes = kernelBytes = 0; }
};

// ---- Performance info ----
struct BackendPerf {
    double frameTimeMs    = 0;
    double computeTimeMs  = 0;
    double displayTimeMs  = 0;
    double uploadTimeMs   = 0;
    double kernelTimeMs   = 0;
    uint32_t frameCount   = 0;
    void reset() { frameTimeMs = computeTimeMs = displayTimeMs = uploadTimeMs = kernelTimeMs = 0; frameCount = 0; }
};

// ---- Render config ----
struct RenderConfig {
    uint32_t width        = 320;
    uint32_t height       = 240;
    uint32_t tileSize     = 8;
    float sdfEpsilon      = 0.003f;
    uint32_t sdfMaxIter   = 40;
    float stepMultiplier  = 0.65f;
    bool enableProfiling  = true;
    float renderScale     = 1.0f; // 0.5 = half-res internal rendering
};

// ---- Render view (camera) ----
struct RenderView {
    float posX = 0, posY = 0, posZ = 4;
    float yaw = 0, pitch = 0;
    float fov = 60;
    float nearPlane = 0.1f;
    float farPlane  = 100.0f;
};

// ---- Scene object (matches XRSceneObject) ----
struct RenderObject {
    int    sceneType = 2;    // 2=box, 3=sphere, etc.
    float  posX = 0, posY = 0, posZ = 0;
    float  sizeX = 2, sizeY = 2, sizeZ = 2;
    uint32_t color = 0xFFFF8800;
    float  rotation = 0;
};

// ---- IRenderBackend (unified interface) ----
class IRenderBackend {
public:
    virtual ~IRenderBackend() = default;

    // --- Lifecycle ---
    virtual bool Init(HWND hwnd, const RenderConfig& config) = 0;
    virtual void Shutdown() = 0;

    // --- Frame ---
    virtual void BeginFrame() = 0;
    virtual void Render(const RenderView& view, const std::vector<RenderObject>& objects) = 0;
    virtual void EndFrame() = 0;
    virtual void Present(HDC hdc, int destX, int destY, int destW, int destH) = 0;

    // --- Events ---
    virtual void OnResize(int width, int height) = 0;

    // --- Query ---
    virtual BackendType GetType() const = 0;
    virtual BackendCapabilities GetCapabilities() const = 0;
    virtual BackendMemory GetMemoryUsage() const = 0;
    virtual BackendPerf GetPerformanceInfo() const = 0;

    // --- Pixel access (for display backends & reference comparison) ---
    virtual const uint32_t* GetFramePixels() const = 0;
    virtual int GetFrameWidth() const = 0;
    virtual int GetFrameHeight() const = 0;

    // --- Pixel source injection (compute → display backends) ---
    virtual void SetPixelSource(const uint32_t* pixels, int w, int h) { (void)pixels; (void)w; (void)h; }

    // --- Reference verification (GPU backends override these) ---
    virtual bool IsReference() const { return true; }
    virtual int CompareWithReference(const IRenderBackend* ref) const {
        // Default: compare own pixels against ref's pixels
        if (!ref) return -1;
        int w = GetFrameWidth(), h = GetFrameHeight();
        if (w != ref->GetFrameWidth() || h != ref->GetFrameHeight()) return -2;
        const uint32_t* a = GetFramePixels();
        const uint32_t* b = ref->GetFramePixels();
        if (!a || !b) return -3;
        int diffs = 0;
        for (int i = 0; i < w * h; i++) {
            uint32_t ca = a[i], cb = b[i];
            int dr = abs((int)((ca>>16)&0xFF) - (int)((cb>>16)&0xFF));
            int dg = abs((int)((ca>> 8)&0xFF) - (int)((cb>> 8)&0xFF));
            int db = abs((int)((ca    )&0xFF) - (int)((cb    )&0xFF));
            if (dr > 1 || dg > 1 || db > 1) diffs++;
        }
        return diffs;
    }
};

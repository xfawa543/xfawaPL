#pragma once
// RenderTypes.h — private render data types shared by the unified backend
// interface and the backends (S4: moved verbatim from IRenderBackend.h).
// Platform-free: no OS/window-system types here. Layout is unchanged, so the
// on-disk ABI of every consumer is preserved. This header is an internal
// implementation header: it is not part of a public platform-adapter SDK.

#include <cstdint>
#include <string>
#include <vector>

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
    bool supportsMeshRaster = false;  // P5: renders MeshRaster via RenderMesh()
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
    // P6 mesh main path extras:
    // cameraMode: 0 = legacy per-primitive camera (renderPrimitiveTile quirk),
    //              1 = unified scene camera (renderMultiPrimitiveFrame look_at).
    int cameraMode = 0;
    // Mesh raster override resolution (0 = use backend config). Lets the mesh
    // path render at the same internal resolution as the march reference.
    int overrideW = 0;
    int overrideH = 0;
    // S4j DIAG: camera up vector (renderer space, normalized). upValid=0 keeps
    // the legacy hardcoded (0,1,0) look_at behavior.
    float upX = 0, upY = 1, upZ = 0;
    int upValid = 0;
};

// ---- Scene object (matches XRSceneObject) ----
struct RenderObject {
    int    sceneType = 2;    // 2=box, 3=sphere, etc.
    float  posX = 0, posY = 0, posZ = 0;
    float  sizeX = 2, sizeY = 2, sizeZ = 2;
    uint32_t color = 0xFFFF8800;
    float  rotation = 0;
};

// ---- Mesh raster input (P5) ----
// Field layout identical to xraphics_surface::MeshVertex so an extracted
// Mesh can be passed by pointer without a copy.
struct MeshRasterVertex {
    float px, py, pz;
    float nx, ny, nz;
    uint32_t color;  // 0xRRGGBB (alpha ignored)
};

struct MeshRaster {
    const MeshRasterVertex* vertices = nullptr;
    uint32_t vertexCount = 0;
    const uint32_t* indices = nullptr;
    uint32_t indexCount = 0;  // multiple of 3 (triangle list)
    uint64_t cookie = 0;      // P6: VBO/IBO cache identity (0 = always re-upload)
};

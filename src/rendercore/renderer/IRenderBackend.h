#pragma once
// IRenderBackend.h — Unified Backend Interface for Xraphics
// All backends (CPU, OpenGL, OpenCL, Vulkan) must implement this interface.
// Renderer NEVER directly depends on any concrete backend.
//
// Platform handles (S4): the interface is window-system agnostic. Native
// window/surface objects are passed as opaque handles; the Win32 mapping
// (HWND/HDC) lives in XrPlatformWin32.h, other platforms provide their own
// adapter header.

#include <cstdint>
#include <string>
#include <vector>

#include "RenderTypes.h"  // private render data types (moved from here, S4)
#include "RenderInfo.h"   // XAA/XSR unified render data channel (placeholder)

// ---- Platform native handles (opaque; S4) ----
//
// XrNativeWindow  — the platform window object.   Win32 adaptation: HWND.
// XrNativeSurface — a presentable drawing surface of that window. Win32: HDC.
//
// Contract:
//   Ownership: created and destroyed by the platform layer (window subsystem),
//     never by a backend.
//   Lifetime: valid from platform window creation until destruction. A backend
//     must not cache a handle beyond the lifetime of the window it belongs to;
//     the window subsystem hands the current window to Init() and the target
//     surface to each Present() call.
//   Usage: borrowed per call. Backends may retain the window given to Init()
//     for context lifetime (e.g. an OpenGL context is bound to it) but must
//     release all platform resources in Shutdown().
//   Convention: plain C++ pointer-sized values; never dereferenced by the
//     renderer core — only the platform adapter header knows the real type.
struct XrNativeWindow;
struct XrNativeSurface;
using XrWindowHandle  = XrNativeWindow*;
using XrSurfaceHandle = XrNativeSurface*;

// ---- IRenderBackend (unified interface) ----
class IRenderBackend {
public:
    virtual ~IRenderBackend() = default;

    // --- Lifecycle ---
    virtual bool Init(XrWindowHandle window, const RenderConfig& config) = 0;
    virtual void Shutdown() = 0;

    // --- Frame ---
    virtual void BeginFrame() = 0;
    virtual void Render(const RenderView& view, const std::vector<RenderObject>& objects) = 0;
    virtual void EndFrame() = 0;
    virtual void Present(XrSurfaceHandle surface, int destX, int destY, int destW, int destH) = 0;

    // --- Events ---
    virtual void OnResize(int width, int height) = 0;

    // --- Mesh rasterization (P5) ---
    // Rasterizes a triangle mesh with the given camera into the backend's
    // frame buffer. Display backends override this; compute-only backends
    // keep the default (returns false = unsupported). Backward compatible:
    // the default does nothing.
    virtual bool RenderMesh(const RenderView& view, const MeshRaster& mesh) {
        (void)view; (void)mesh;
        return false;
    }

    // --- Batch mesh rasterization (P6) ---
    // Draws all meshes into the frame buffer with a single readback (chunked
    // world + frustum culling). Display backends override; others return false.
    virtual bool RenderMeshes(const RenderView& view, const MeshRaster* meshes, uint32_t meshCount) {
        (void)view; (void)meshes; (void)meshCount;
        return false;
    }

    // --- Per-draw model matrix batch (animation_handoff phase B) ---
    // Draws meshes with an independent local->world model matrix per item so a
    // static (cookie-stable) mesh can be re-drawn across frames without
    // re-uploading vertices. Matrix convention (must match
    // OpenGLBackend::BuildMeshCamera): column-major float[16], vectors
    // right-multiplied (v' = M * v), translation in elements 12/13/14,
    // local -> world. The camera view/projection stays the backend's
    // responsibility (built from RenderView); the normal matrix (inverse
    // transpose of view*model) is derived by the fixed-function pipeline.
    // modelMatrix == null means identity. Backends without per-draw support
    // keep returning false.
    struct MeshDrawItem {
        const MeshRaster* mesh;     // mesh raster (cookie-stable for VBO reuse)
        const float* modelMatrix;   // column-major 4x4 local->world, or null
    };
    virtual bool RenderMeshesX(const RenderView& view, const MeshDrawItem* items, uint32_t itemCount) {
        (void)view; (void)items; (void)itemCount;
        return false;
    }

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

    // --- XAA/XSR render data channel (placeholder, NOT implemented) ---
    // TODO(XAA/XSR): future unified RenderInfo data channel:
    //   XGraphics Backend → unified RenderInfo → XAA / XSR.
    // XGraphics backends are the native XAA/XSR data providers; other backends
    // adapt via the future official Adapter SDK (API not decided, see
    // renderer/RenderInfo.h and docs/design/XAA_XSR_AND_XGRAPHICS_NEXT_PHASE.md).
    // This method is an architecture placeholder only: it must not collect data
    // or change rendering behavior, and always returns nullptr until XAA/XSR
    // development starts.
    virtual const RenderInfo* AcquireXAAXSRRenderInfo() const { return nullptr; }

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

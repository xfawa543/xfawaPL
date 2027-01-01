#pragma once
// XrGLSurface.h — OpenGL platform surface component (S5).
//
// Owns every platform-side responsibility of the OpenGL backend:
//   - WGL context creation / current-context management / teardown
//   - loading of the base GL 1.5 entry points (buffer + timer query)
//   - the present texture and the present pipeline
//     (upload → optional present pass → fixed-function quad → flush →
//      capture → SwapBuffers)
//   - the PBO pair used for asynchronous mesh readback (allocation, issue
//     binding, map + Y-flip), with a post-flip hook for caller-owned pixel
//     transforms
//
// It must NOT know about mesh/SDF/XAA algorithms: everything render-specific
// stays in OpenGLBackend (the private renderer). The two hooks below are
// generic function pointers so the renderer can plug in its passes without
// the surface depending on renderer types.
//
// Ownership / lifetime:
//   - The platform layer (window subsystem) owns the OS window; the surface
//     borrows the XrWindowHandle given to InitContext for its own lifetime
//     and releases the DC in ShutdownContext.
//   - The GL context, present texture and PBOs are owned and destroyed here.
//   - GLStageStats is borrowed (attached pointer); the owner resets it.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <gl/GL.h>

#include <cstddef>
#include <cstdint>
#include <vector>

#include "../IRenderBackend.h"  // XrWindowHandle / XrSurfaceHandle
#include "GLStageStats.h"

#ifndef GL_BGRA_EXT
#define GL_BGRA_EXT 0x80E1
#endif
#ifndef GL_PIXEL_PACK_BUFFER
#define GL_PIXEL_PACK_BUFFER 0x88EB
#endif
#ifndef GL_STREAM_READ
#define GL_STREAM_READ 0x88E0
#endif
#ifndef GL_READ_ONLY
#define GL_READ_ONLY 0x88B8
#endif
#ifndef GLuint64
typedef unsigned long long GLuint64;
#endif

// ---- GL 1.5 entry point typedefs (loaded here; see LoadBaseFunctions) ----
typedef void (APIENTRY* PFNGLGENBUFFERSPROC_LOCAL)(GLsizei n, GLuint* buffers);
typedef void (APIENTRY* PFNGLBINDBUFFERPROC_LOCAL)(GLenum target, GLuint buffer);
typedef void (APIENTRY* PFNGLBUFFERDATAPROC_LOCAL)(GLenum target, ptrdiff_t size, const void* data, GLenum usage);
typedef void (APIENTRY* PFNGLDELETEBUFFERSPROC_LOCAL)(GLsizei n, const GLuint* buffers);
typedef void* (APIENTRY* PFNGLMAPBUFFERPROC_LOCAL)(GLenum target, GLenum access);
typedef GLboolean (APIENTRY* PFNGLUNMAPBUFFERPROC_LOCAL)(GLenum target);
typedef void (APIENTRY* PFNGLGENQUERIESPROC_LOCAL)(GLsizei n, GLuint* ids);
typedef void (APIENTRY* PFNGLBEGINQUERYPROC_LOCAL)(GLenum target, GLuint id);
typedef void (APIENTRY* PFNGLENDQUERYPROC_LOCAL)(GLenum target);
typedef void (APIENTRY* PFNGLGETQUERYOBJECTUI64VPROC_LOCAL)(GLuint id, GLenum pname, GLuint64* params);
typedef void (APIENTRY* PFNGLDELETEQUERIESPROC_LOCAL)(GLsizei n, const GLuint* ids);

class XrGLSurface {
public:
    XrGLSurface() = default;
    ~XrGLSurface() { ShutdownContext(); }

    // ---- Context lifecycle ----
    // Creates the WGL context on the platform window (pixel format, context,
    // make-current), loads the base entry points and prints the platform info
    // lines. Parses the frame-capture env (XFAWA_SAVE_FRAME / XFAWA_SAVE_TAG).
    bool InitContext(XrWindowHandle window);
    // XFAWA_NO_VSYNC: disable vsync on the current context.
    void SetupSwapInterval();
    // Tears down context resources in the original order: present texture,
    // then context, then DC. Call the renderer-side deletes (mesh buffers,
    // AA resources) BEFORE this.
    void ShutdownContext();
    // Deletes only the present texture (renderer calls this first at shutdown
    // so GL object deletion order stays byte-identical to the pre-split code).
    void DestroyPresentTexture();
    void MakeCurrentIfNeeded();
    // S138g: unconditional wglMakeCurrent - the IfNeeded variant trusts the
    // curDC_/curRC_ cache, which can claim "current" while another context
    // was made current behind its back (the bridge's upload phase runs
    // between the engine's own context switches). The texture uploads
    // silently no-oped in that state (issue #1).
    void MakeCurrentForced();

    bool ContextReady() const { return initialized_ && hglrc_ != nullptr; }
    // All entry points the mesh raster path needs (context + GL 1.5 buffers).
    bool MeshRasterCapable() const {
        return initialized_ && hglrc_ != nullptr && pfn_glGenBuffers_ && pfn_glBindBuffer_ &&
               pfn_glBufferData_ && pfn_glDeleteBuffers_;
    }

    // Loaded base entry points. The surface owns loading (wglGetProcAddress
    // with opengl32.dll fallback); the renderer reads them for its own GL
    // work (VBO cache, timer queries). Read-only after InitContext.
    PFNGLGENBUFFERSPROC_LOCAL    pfn_glGenBuffers_ = nullptr;
    PFNGLBINDBUFFERPROC_LOCAL    pfn_glBindBuffer_ = nullptr;
    PFNGLBUFFERDATAPROC_LOCAL    pfn_glBufferData_ = nullptr;
    PFNGLDELETEBUFFERSPROC_LOCAL pfn_glDeleteBuffers_ = nullptr;
    PFNGLMAPBUFFERPROC_LOCAL     pfn_glMapBuffer_ = nullptr;
    PFNGLUNMAPBUFFERPROC_LOCAL   pfn_glUnmapBuffer_ = nullptr;
    PFNGLGENQUERIESPROC_LOCAL    pfn_glGenQueries_ = nullptr;
    PFNGLBEGINQUERYPROC_LOCAL    pfn_glBeginQuery_ = nullptr;
    PFNGLENDQUERYPROC_LOCAL      pfn_glEndQuery_ = nullptr;
    PFNGLGETQUERYOBJECTUI64VPROC_LOCAL pfn_glGetQueryObjectui64v_ = nullptr;
    PFNGLDELETEQUERIESPROC_LOCAL pfn_glDeleteQueries_ = nullptr;

    // ---- Pixel source + present pipeline ----
    void SetPixelSource(const uint32_t* pixels, int w, int h) {
        pixels_ = pixels; srcW_ = w; srcH_ = h;
    }
    const uint32_t* PixelSource() const { return pixels_; }
    void SetPixelFilter(bool linear) { linearFilter_ = linear; }
    bool PixelFilter() const { return linearFilter_; }
    // XAA_NEAREST_UPSAMPLE env (platform present-filter switch).
    void EnforceNearestUpsample();
    // Success-path launch diagnostics (context validity as created).
    void NotifyInitSuccess();

    // Present-pass hook: the renderer plugs in its AA present passes. Returns
    // true when the pass drew the frame; false → the surface draws its
    // fixed-function quad (byte-identical to the pre-split fallback path).
    using PresentPassFn = bool (*)(void* user, int destW, int destH);
    void PresentFrame(int destX, int destY, int destW, int destH,
                      PresentPassFn pass, void* passUser);
    // T5 present-path microbench (XFAWA_PRESENT_BENCH, test gate only).
    void PresentBench(int mode, int destW, int destH);

    GLuint PresentTexture() const { return texture_; }
    int PresentTextureW() const { return texW_; }
    int PresentTextureH() const { return texH_; }
    // Dimensions of the pixel source set via SetPixelSource (the internal
    // raster resolution the AA present passes sample at).
    int SourceW() const { return srcW_; }
    int SourceH() const { return srcH_; }

    // ---- Mesh readback machinery (platform PBOs) ----
    bool AsyncReadbackAvailable() const {
        return pfn_glMapBuffer_ && pfn_glUnmapBuffer_ && pbo_[0] != 0;
    }
    // Allocates (or re-allocates on size change) the PBO pair.
    void AllocPBOs(int w, int h);
    // Binds the current PBO slot as GL_PIXEL_PACK_BUFFER for the renderer's
    // glReadPixels issue. Re-allocates when the raster size changed.
    void BindReadbackPBO(int rw, int rh);
    void UnbindReadbackPBO();
    // Persistent staging buffer for the synchronous readback path.
    uint32_t* SyncStaging(size_t bytes);
    // Deletes both PBOs (renderer calls this from DestroyMeshBuffers to keep
    // the original GL deletion order).
    void DestroyPBOs();

    // Maps the previous frame's PBO (pipeline overlap), Y-flips the rows into
    // rawDst (rawW x rawH) and, when postFlip is provided, runs
    // postFlip(user, rawDst, dst, dstW, dstH). Returns dst (or rawDst when
    // postFlip is null), or nullptr when nothing was mapped. Byte semantics
    // (row order, channel order, sizes) are identical to the pre-split code.
    using PostFlipFn = void (*)(void* user, const uint32_t* flipped, uint32_t* dst, int dstW, int dstH);
    const uint32_t* MapPrevReadback(uint32_t* rawDst, int rawW, int rawH,
                                    uint32_t* dst, int dstW, int dstH,
                                    PostFlipFn postFlip, void* user);

    // ---- Stats (borrowed) ----
    void AttachStats(GLStageStats* stats, bool profileEnabled) {
        glStats_ = stats; profileEnabled_ = profileEnabled;
    }

private:
    void CreateTexture();

    // ---- context ----
    HWND hwnd_ = nullptr;
    HDC hdc_ = nullptr;
    HGLRC hglrc_ = nullptr;
    HDC curDC_ = nullptr;      // last HDC made current (wglMakeCurrent skip)
    HGLRC curRC_ = nullptr;    // last HGLRC made current (wglMakeCurrent skip)
    bool initialized_ = false;
    BOOL initMakeCurrentOk_ = FALSE;

    // ---- present texture / pixel source ----
    GLuint texture_ = 0;
    int texW_ = 0, texH_ = 0;
    int srcW_ = 0, srcH_ = 0;
    bool linearFilter_ = true; // GL_LINEAR for the final upsample when true

    const uint32_t* pixels_ = nullptr;

    // ---- PBO readback ----
    GLuint pbo_[2] = {0, 0};
    int pboCur_ = 0;
    bool pboPrimed_ = false;
    int pboW_ = 0, pboH_ = 0;
    std::vector<uint8_t> readback_; // persistent GL readback staging

    // ---- frame capture ----
    int captureFrameN_ = 0;
    char captureTag_[64] = {0};
    long long presentCount_ = 0;
    std::vector<uint8_t> captureBuf_;

    // ---- stats (borrowed) ----
    GLStageStats* glStats_ = nullptr;
    bool profileEnabled_ = false;
};

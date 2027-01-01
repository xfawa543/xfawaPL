#pragma once
// XrGLSurfaceX11.h — OpenGL platform surface for X11/Linux.
// Linux counterpart of XrGLSurface.h (WGL). Owns the GLX context, the present
// texture and the present pipeline (upload → fixed-function quad → flush →
// SwapBuffers), plus the PBO pair for async mesh readback.
//
// Mirrors the XrGLSurface contract so OpenGLBackend can be shared between
// platforms; only the platform-side context/present code differs.

#include <GL/gl.h>
#include <GL/glx.h>
#include <X11/Xlib.h>

#include <cstddef>
#include <cstdint>
#include <vector>

#include "../XrPlatformX11.h"  // XrWindowHandle / XrSurfaceHandle (local, no core deps)

// GLStageStats is borrowed (attached pointer); forward-declared so this header
// stays free of renderer-core includes.
struct GLStageStats;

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
// GLuint64: provided by GL/gl.h on Linux (Mesa headers); no local typedef.

// ---- GL 1.5 entry point typedefs (loaded dynamically; see LoadBaseFunctions) ----
typedef void (*PFNGLGENBUFFERSPROC_LOCAL)(GLsizei n, GLuint* buffers);
typedef void (*PFNGLBINDBUFFERPROC_LOCAL)(GLenum target, GLuint buffer);
typedef void (*PFNGLBUFFERDATAPROC_LOCAL)(GLenum target, ptrdiff_t size, const void* data, GLenum usage);
typedef void (*PFNGLDELETEBUFFERSPROC_LOCAL)(GLsizei n, const GLuint* buffers);
typedef void* (*PFNGLMAPBUFFERPROC_LOCAL)(GLenum target, GLenum access);
typedef GLboolean (*PFNGLUNMAPBUFFERPROC_LOCAL)(GLenum target);
typedef void (*PFNGLGENQUERIESPROC_LOCAL)(GLsizei n, GLuint* ids);
typedef void (*PFNGLBEGINQUERYPROC_LOCAL)(GLenum target, GLuint id);
typedef void (*PFNGLENDQUERYPROC_LOCAL)(GLenum target);
typedef void (*PFNGLGETQUERYOBJECTUI64VPROC_LOCAL)(GLuint id, GLenum pname, GLuint64* params);
typedef void (*PFNGLDELETEQUERIESPROC_LOCAL)(GLsizei n, const GLuint* ids);

class XrGLSurfaceX11 {
public:
    XrGLSurfaceX11() = default;
    ~XrGLSurfaceX11() { ShutdownContext(); }

    // ---- Context lifecycle ----
    // Creates the GLX context on the X11 window, loads base entry points.
    bool InitContext(XrWindowHandle window);
    // XFAWA_NO_VSYNC: disable vsync via GLX_EXT_swap_control.
    void SetupSwapInterval();
    // Tears down context resources: present texture, then context.
    void ShutdownContext();
    void DestroyPresentTexture();
    void MakeCurrentIfNeeded();
    void MakeCurrentForced();

    bool ContextReady() const { return initialized_ && ctx_ != nullptr; }
    bool MeshRasterCapable() const {
        return initialized_ && ctx_ != nullptr && pfn_glGenBuffers_ && pfn_glBindBuffer_ &&
               pfn_glBufferData_ && pfn_glDeleteBuffers_;
    }

    // Loaded base entry points (read-only after InitContext).
    PFNGLGENBUFFERSPROC_LOCAL       pfn_glGenBuffers_ = nullptr;
    PFNGLBINDBUFFERPROC_LOCAL       pfn_glBindBuffer_ = nullptr;
    PFNGLBUFFERDATAPROC_LOCAL       pfn_glBufferData_ = nullptr;
    PFNGLDELETEBUFFERSPROC_LOCAL    pfn_glDeleteBuffers_ = nullptr;
    PFNGLMAPBUFFERPROC_LOCAL        pfn_glMapBuffer_ = nullptr;
    PFNGLUNMAPBUFFERPROC_LOCAL      pfn_glUnmapBuffer_ = nullptr;
    PFNGLGENQUERIESPROC_LOCAL       pfn_glGenQueries_ = nullptr;
    PFNGLBEGINQUERYPROC_LOCAL       pfn_glBeginQuery_ = nullptr;
    PFNGLENDQUERYPROC_LOCAL         pfn_glEndQuery_ = nullptr;
    PFNGLGETQUERYOBJECTUI64VPROC_LOCAL pfn_glGetQueryObjectui64v_ = nullptr;
    PFNGLDELETEQUERIESPROC_LOCAL    pfn_glDeleteQueries_ = nullptr;

    // ---- Pixel source + present pipeline ----
    void SetPixelSource(const uint32_t* pixels, int w, int h) {
        pixels_ = pixels; srcW_ = w; srcH_ = h;
    }
    const uint32_t* PixelSource() const { return pixels_; }
    void SetPixelFilter(bool linear) { linearFilter_ = linear; }
    bool PixelFilter() const { return linearFilter_; }
    void EnforceNearestUpsample();
    void NotifyInitSuccess();

    using PresentPassFn = bool (*)(void* user, int destW, int destH);
    void PresentFrame(int destX, int destY, int destW, int destH,
                      PresentPassFn pass, void* passUser);

    GLuint PresentTexture() const { return texture_; }
    int PresentTextureW() const { return texW_; }
    int PresentTextureH() const { return texH_; }
    int SourceW() const { return srcW_; }
    int SourceH() const { return srcH_; }

    // ---- Mesh readback machinery (platform PBOs) ----
    bool AsyncReadbackAvailable() const {
        return pfn_glMapBuffer_ && pfn_glUnmapBuffer_ && pbo_[0] != 0;
    }
    void AllocPBOs(int w, int h);
    void BindReadbackPBO(int rw, int rh);
    void UnbindReadbackPBO();
    uint32_t* SyncStaging(size_t bytes);
    void DestroyPBOs();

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
    bool LoadBaseFunctions();

    // ---- context ----
    Display* dpy_ = nullptr;
    Window window_ = None;
    GLXContext ctx_ = nullptr;
    bool initialized_ = false;
    char captureTag_[64] = {0};

    // ---- present texture / pixel source ----
    GLuint texture_ = 0;
    int texW_ = 0, texH_ = 0;
    int srcW_ = 0, srcH_ = 0;
    bool linearFilter_ = true;

    const uint32_t* pixels_ = nullptr;

    // ---- PBO readback ----
    GLuint pbo_[2] = {0, 0};
    int pboCur_ = 0;
    bool pboPrimed_ = false;
    int pboW_ = 0, pboH_ = 0;
    std::vector<uint8_t> readback_;

    // ---- stats (borrowed) ----
    GLStageStats* glStats_ = nullptr;
    bool profileEnabled_ = false;
};
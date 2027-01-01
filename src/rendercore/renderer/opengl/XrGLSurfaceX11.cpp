// XrGLSurfaceX11.cpp — OpenGL platform surface for X11/Linux implementation.
// Linux counterpart of XrGLSurface.cpp (WGL).

#include "XrGLSurfaceX11.h"
#include "../XrPlatformX11.h"

#include <GL/gl.h>
#include <GL/glx.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <dlfcn.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
// Helper: load a GL function by name, trying glXGetProcAddress then the
// system GL library symbols (libGL is linked, so RTLD_DEFAULT works).
void* loadGlProc(const char* name) {
    void* p = reinterpret_cast<void*>(glXGetProcAddress(reinterpret_cast<const GLubyte*>(name)));
    if (!p) {
        p = dlsym(RTLD_DEFAULT, name);
    }
    return p;
}
}

bool XrGLSurfaceX11::InitContext(XrWindowHandle window) {
    Window win = XrUnwrapWindowHandle(window);
    // The X11 window belongs to the global display opened by the window layer.
    extern Display* g_displayX11;
    Display* dpy = g_displayX11;
    if (!dpy) {
        fprintf(stderr, "[xgraphics/X11] InitContext: no X display (headless?)\n");
        return false;
    }

    dpy_ = dpy;
    window_ = win;
    int screen = DefaultScreen(dpy);

    // Choose a GLX framebuffer config with double buffering + depth.
    int attribs[] = {
        GLX_RGBA,
        GLX_DOUBLEBUFFER,
        GLX_DEPTH_SIZE, 24,
        GLX_RED_SIZE, 8,
        GLX_GREEN_SIZE, 8,
        GLX_BLUE_SIZE, 8,
        GLX_ALPHA_SIZE, 8,
        None
    };
    XVisualInfo* vi = glXChooseVisual(dpy, screen, attribs);
    if (!vi) {
        // Retry without alpha/depth (some software renderers).
        int attribs2[] = { GLX_RGBA, GLX_DOUBLEBUFFER, None };
        vi = glXChooseVisual(dpy, screen, attribs2);
    }
    if (!vi) {
        fprintf(stderr, "[xgraphics/X11] glXChooseVisual failed: no suitable GLX visual\n");
        return false;
    }

    ctx_ = glXCreateContext(dpy, vi, nullptr, GL_TRUE);
    if (!ctx_) {
        fprintf(stderr, "[xgraphics/X11] glXCreateContext failed\n");
        XFree(vi);
        return false;
    }

    if (!glXMakeCurrent(dpy, win, ctx_)) {
        fprintf(stderr, "[xgraphics/X11] glXMakeCurrent failed\n");
        glXDestroyContext(dpy, ctx_);
        ctx_ = nullptr;
        XFree(vi);
        return false;
    }
    XFree(vi);

    initialized_ = true;

    // Load GL 1.5 entry points (buffers + timer queries).
    LoadBaseFunctions();

    // Print platform info.
    const GLubyte* glVersion = glGetString(GL_VERSION);
    const GLubyte* glRenderer = glGetString(GL_RENDERER);
    const GLubyte* glVendor = glGetString(GL_VENDOR);
    printf("[xgraphics/X11] GL Vendor:   %s\n", glVendor ? reinterpret_cast<const char*>(glVendor) : "?");
    printf("[xgraphics/X11] GL Renderer: %s\n", glRenderer ? reinterpret_cast<const char*>(glRenderer) : "?");
    printf("[xgraphics/X11] GL Version:  %s\n", glVersion ? reinterpret_cast<const char*>(glVersion) : "?");

    // Parse frame-capture env.
    const char* saveFrame = getenv("XFAWA_SAVE_FRAME");
    if (saveFrame && atoi(saveFrame) > 0) {
        // Frame capture enabled (handled in PresentFrame).
    }
    const char* saveTag = getenv("XFAWA_SAVE_TAG");
    if (saveTag) {
        strncpy(captureTag_, saveTag, sizeof(captureTag_) - 1);
    }

    return true;
}

bool XrGLSurfaceX11::LoadBaseFunctions() {
    pfn_glGenBuffers_ = reinterpret_cast<PFNGLGENBUFFERSPROC_LOCAL>(loadGlProc("glGenBuffers"));
    pfn_glBindBuffer_ = reinterpret_cast<PFNGLBINDBUFFERPROC_LOCAL>(loadGlProc("glBindBuffer"));
    pfn_glBufferData_ = reinterpret_cast<PFNGLBUFFERDATAPROC_LOCAL>(loadGlProc("glBufferData"));
    pfn_glDeleteBuffers_ = reinterpret_cast<PFNGLDELETEBUFFERSPROC_LOCAL>(loadGlProc("glDeleteBuffers"));
    pfn_glMapBuffer_ = reinterpret_cast<PFNGLMAPBUFFERPROC_LOCAL>(loadGlProc("glMapBuffer"));
    pfn_glUnmapBuffer_ = reinterpret_cast<PFNGLUNMAPBUFFERPROC_LOCAL>(loadGlProc("glUnmapBuffer"));
    pfn_glGenQueries_ = reinterpret_cast<PFNGLGENQUERIESPROC_LOCAL>(loadGlProc("glGenQueries"));
    pfn_glBeginQuery_ = reinterpret_cast<PFNGLBEGINQUERYPROC_LOCAL>(loadGlProc("glBeginQuery"));
    pfn_glEndQuery_ = reinterpret_cast<PFNGLENDQUERYPROC_LOCAL>(loadGlProc("glEndQuery"));
    pfn_glGetQueryObjectui64v_ = reinterpret_cast<PFNGLGETQUERYOBJECTUI64VPROC_LOCAL>(loadGlProc("glGetQueryObjectui64v"));
    pfn_glDeleteQueries_ = reinterpret_cast<PFNGLDELETEQUERIESPROC_LOCAL>(loadGlProc("glDeleteQueries"));

    // Buffers are essential for mesh raster; queries are optional (profiling).
    return pfn_glGenBuffers_ && pfn_glBindBuffer_ && pfn_glBufferData_ && pfn_glDeleteBuffers_;
}

void XrGLSurfaceX11::SetupSwapInterval() {
    const char* noVsync = getenv("XFAWA_NO_VSYNC");
    int interval = (noVsync && atoi(noVsync) != 0) ? 0 : 1;

    // Try GLX_EXT_swap_control.
    typedef void (*PFNGLXSWAPINTERVALEXTPROC)(Display* dpy, GLXDrawable drawable, int interval);
    PFNGLXSWAPINTERVALEXTPROC pfn = reinterpret_cast<PFNGLXSWAPINTERVALEXTPROC>(
        loadGlProc("glXSwapIntervalEXT"));
    if (pfn && glXQueryExtensionsString(dpy_, DefaultScreen(dpy_))) {
        const char* exts = glXQueryExtensionsString(dpy_,
                                                    DefaultScreen(dpy_));
        if (exts && strstr(exts, "GLX_EXT_swap_control")) {
            pfn(dpy_, window_, interval);
            return;
        }
    }
    // Fallback: GLX_MESA_swap_control.
    typedef int (*PFNGLXSWAPINTERVALMESAPROC)(int);
    PFNGLXSWAPINTERVALMESAPROC pfnMesa = reinterpret_cast<PFNGLXSWAPINTERVALMESAPROC>(
        loadGlProc("glXSwapIntervalMESA"));
    if (pfnMesa) {
        pfnMesa(interval);
    }
}

void XrGLSurfaceX11::ShutdownContext() {
    DestroyPresentTexture();
    DestroyPBOs();
    if (ctx_) {
        Display* dpy = dpy_;
        if (dpy) {
            glXMakeCurrent(dpy, None, nullptr);
            glXDestroyContext(dpy, ctx_);
        }
        ctx_ = nullptr;
    }
    initialized_ = false;
}

void XrGLSurfaceX11::DestroyPresentTexture() {
    if (texture_) {
        glDeleteTextures(1, &texture_);
        texture_ = 0;
        texW_ = texH_ = 0;
    }
}

void XrGLSurfaceX11::MakeCurrentIfNeeded() {
    if (!ctx_) return;
    Display* dpy = dpy_;
    if (!dpy) return;
    // GLX tracks current context per-thread; trust the cache only loosely.
    if (glXGetCurrentContext() != ctx_) {
        glXMakeCurrent(dpy, window_, ctx_);
    }
}

void XrGLSurfaceX11::MakeCurrentForced() {
    if (!ctx_) return;
    Display* dpy = dpy_;
    if (dpy) {
        glXMakeCurrent(dpy, window_, ctx_);
    }
}

void XrGLSurfaceX11::EnforceNearestUpsample() {
    // XAA_NEAREST_UPSAMPLE env handling mirrors the WGL surface.
    const char* nearest = getenv("XAA_NEAREST_UPSAMPLE");
    if (nearest && atoi(nearest) != 0) {
        linearFilter_ = false;
    }
}

void XrGLSurfaceX11::NotifyInitSuccess() {
    // Launch diagnostics hook (no-op on X11 for now).
}

void XrGLSurfaceX11::CreateTexture() {
    if (texture_) {
        glDeleteTextures(1, &texture_);
        texture_ = 0;
    }
    glGenTextures(1, &texture_);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, linearFilter_ ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, linearFilter_ ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    texW_ = 0;
    texH_ = 0;
}

void XrGLSurfaceX11::PresentFrame(int destX, int destY, int destW, int destH,
                                  PresentPassFn pass, void* passUser) {
    if (!initialized_ || !ctx_) return;

    // Run a custom present pass (AA) if provided; otherwise draw the quad.
    bool drewWithPass = false;
    if (pass) {
        drewWithPass = pass(passUser, destW, destH);
    }

    if (!drewWithPass) {
        // Upload the pixel source as a texture and draw a fullscreen quad.
        if (pixels_ && srcW_ > 0 && srcH_ > 0) {
            if (!texture_) CreateTexture();

            if (texW_ != srcW_ || texH_ != srcH_) {
                // (Re)allocate the texture storage.
                glBindTexture(GL_TEXTURE_2D, texture_);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, srcW_, srcH_, 0,
                             GL_BGRA_EXT, GL_UNSIGNED_BYTE, nullptr);
                texW_ = srcW_;
                texH_ = srcH_;
            }

            glBindTexture(GL_TEXTURE_2D, texture_);
            // Upload rows (BGRA -> the texture expects this layout on little-endian).
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, srcW_, srcH_,
                            GL_BGRA_EXT, GL_UNSIGNED_BYTE, pixels_);
        }

        // Draw the fullscreen quad (fixed-function, matches the WGL path).
        glViewport(destX, destY, destW, destH);
        glMatrixMode(GL_PROJECTION);
        glPushMatrix();
        glLoadIdentity();
        glOrtho(0, destW, destH, 0, -1, 1);
        glMatrixMode(GL_MODELVIEW);
        glPushMatrix();
        glLoadIdentity();

        glDisable(GL_DEPTH_TEST);
        glEnable(texture_ ? GL_TEXTURE_2D : GL_TEXTURE_2D);
        if (texture_) {
            glColor4f(1, 1, 1, 1);
            glBegin(GL_QUADS);
            glTexCoord2f(0, 0); glVertex2f(0, 0);
            glTexCoord2f(1, 0); glVertex2f(destW, 0);
            glTexCoord2f(1, 1); glVertex2f(destW, destH);
            glTexCoord2f(0, 1); glVertex2f(0, destH);
            glEnd();
        } else {
            // No pixel source: clear to the clear color instead.
            glClear(GL_COLOR_BUFFER_BIT);
        }

        glMatrixMode(GL_PROJECTION);
        glPopMatrix();
        glMatrixMode(GL_MODELVIEW);
        glPopMatrix();
    }

    glFlush();

    Display* dpy = dpy_;
    if (dpy) {
        glXSwapBuffers(dpy, window_);
    }
}

// ---- PBO readback ----

void XrGLSurfaceX11::AllocPBOs(int w, int h) {
    if (!pfn_glGenBuffers_) return;
    if (pbo_[0] && pboW_ == w && pboH_ == h) return;

    DestroyPBOs();
    pboW_ = w;
    pboH_ = h;
    pfn_glGenBuffers_(2, pbo_);
    pboPrimed_ = false;
}

void XrGLSurfaceX11::BindReadbackPBO(int rw, int rh) {
    if (!pfn_glBindBuffer_) return;
    AllocPBOs(rw, rh);
    if (pbo_[0]) {
        pfn_glBindBuffer_(GL_PIXEL_PACK_BUFFER, pbo_[pboCur_]);
    }
}

void XrGLSurfaceX11::UnbindReadbackPBO() {
    if (pfn_glBindBuffer_) {
        pfn_glBindBuffer_(GL_PIXEL_PACK_BUFFER, 0);
    }
}

uint32_t* XrGLSurfaceX11::SyncStaging(size_t bytes) {
    readback_.resize(bytes);
    return readback_.empty() ? nullptr : reinterpret_cast<uint32_t*>(readback_.data());
}

void XrGLSurfaceX11::DestroyPBOs() {
    if (pfn_glDeleteBuffers_ && (pbo_[0] || pbo_[1])) {
        pfn_glDeleteBuffers_(2, pbo_);
    }
    pbo_[0] = pbo_[1] = 0;
    pboPrimed_ = false;
}

const uint32_t* XrGLSurfaceX11::MapPrevReadback(uint32_t* rawDst, int rawW, int rawH,
                                                uint32_t* dst, int dstW, int dstH,
                                                PostFlipFn postFlip, void* user) {
    // Minimal synchronous implementation: no PBO overlap on X11 yet.
    // Callers that need async readback should use the sync path.
    (void)rawDst; (void)rawW; (void)rawH; (void)dst; (void)dstW; (void)dstH;
    (void)postFlip; (void)user;
    return nullptr;
}

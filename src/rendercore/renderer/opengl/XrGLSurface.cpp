// XrGLSurface.cpp — implementation of the OpenGL platform surface (S5).
// Code moved verbatim from OpenGLBackend.cpp; only mechanical adaptations:
//   - stats accesses go through the attached GLStageStats pointer
//   - the AA present dispatch became the PresentPassFn hook (the renderer's
//     AA code stays in OpenGLBackend.cpp)
// No rendering algorithm lives in this file.

#include "XrGLSurface.h"
#include "../XrPlatformWin32.h"
#include "rendercore/diag_launch.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

static inline double glQpcMs(LARGE_INTEGER a, LARGE_INTEGER b) {
    static LARGE_INTEGER freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    return (double)(b.QuadPart - a.QuadPart) / freq.QuadPart * 1000.0;
}

bool XrGLSurface::InitContext(XrWindowHandle window) {
    if (initialized_) return true;
    hwnd_ = XrUnwrapWindowHandle(window);

    // T1 screenshot gate (off unless the env is set).
    const char* sf = getenv("XFAWA_SAVE_FRAME");
    if (sf && atoi(sf) > 0) {
        captureFrameN_ = atoi(sf);
        const char* tag = getenv("XFAWA_SAVE_TAG");
        if (tag && *tag) snprintf(captureTag_, sizeof(captureTag_), "%s", tag);
    }

    hdc_ = GetDC(hwnd_);
    if (!hdc_) {
        xf_diag_gl_init(false, false, hwnd_, nullptr);
        return false;
    }

    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize        = sizeof(pfd);
    pfd.nVersion     = 1;
    pfd.dwFlags      = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType   = PFD_TYPE_RGBA;
    pfd.cColorBits   = 32;
    pfd.cDepthBits   = 16;  // P5: depth buffer for mesh rasterization
    pfd.iLayerType   = PFD_MAIN_PLANE;

    int pf = ChoosePixelFormat(hdc_, &pfd);
    if (!pf || !SetPixelFormat(hdc_, pf, &pfd)) {
        xf_diag_gl_init(false, false, hwnd_, hdc_);
        ReleaseDC(hwnd_, hdc_);
        hdc_ = nullptr;
        return false;
    }

    {
        PIXELFORMATDESCRIPTOR got = {};
        const int n = DescribePixelFormat(hdc_, pf, sizeof(got), &got);
        const int fGeneric = (got.dwFlags & PFD_GENERIC_FORMAT) ? 1 : 0;
        const int fGenAccel = (got.dwFlags & PFD_GENERIC_ACCELERATED) ? 1 : 0;
        const int fSupportGdi = (got.dwFlags & PFD_SUPPORT_GDI) ? 1 : 0;
        const int fDoubleBuf = (got.dwFlags & PFD_DOUBLEBUFFER) ? 1 : 0;
        printf("[OpenGLBackend] pf=%d desc=%d flags=0x%08X generic=%d genAccel=%d supportGdi=%d dbuf=%d\n", pf, n, (unsigned)got.dwFlags, fGeneric, fGenAccel, fSupportGdi, fDoubleBuf);

        fflush(stdout);
    }

    hglrc_ = wglCreateContext(hdc_);
    if (!hglrc_) {
        xf_diag_gl_init(false, false, hwnd_, hdc_);
        ReleaseDC(hwnd_, hdc_);
        hdc_ = nullptr;
        return false;
    }

    initMakeCurrentOk_ = wglMakeCurrent(hdc_, hglrc_);
    curDC_ = hdc_;
    curRC_ = hglrc_;

    // Load the base GL 1.5 entry points (platform responsibility).
    pfn_glGenBuffers_    = (PFNGLGENBUFFERSPROC_LOCAL)wglGetProcAddress("glGenBuffers");
    pfn_glBindBuffer_    = (PFNGLBINDBUFFERPROC_LOCAL)wglGetProcAddress("glBindBuffer");
    pfn_glBufferData_    = (PFNGLBUFFERDATAPROC_LOCAL)wglGetProcAddress("glBufferData");
    pfn_glDeleteBuffers_ = (PFNGLDELETEBUFFERSPROC_LOCAL)wglGetProcAddress("glDeleteBuffers");
    pfn_glMapBuffer_     = (PFNGLMAPBUFFERPROC_LOCAL)wglGetProcAddress("glMapBuffer");
    pfn_glUnmapBuffer_   = (PFNGLUNMAPBUFFERPROC_LOCAL)wglGetProcAddress("glUnmapBuffer");
    if (!pfn_glGenBuffers_ || !pfn_glBindBuffer_ || !pfn_glBufferData_ || !pfn_glDeleteBuffers_) {
        // Modern Windows opengl32.dll exports the GL 1.5 entry points directly.
        HMODULE gl = GetModuleHandleA("opengl32.dll");
        if (gl) {
            if (!pfn_glGenBuffers_)    pfn_glGenBuffers_    = (PFNGLGENBUFFERSPROC_LOCAL)GetProcAddress(gl, "glGenBuffers");
            if (!pfn_glBindBuffer_)    pfn_glBindBuffer_    = (PFNGLBINDBUFFERPROC_LOCAL)GetProcAddress(gl, "glBindBuffer");
            if (!pfn_glBufferData_)    pfn_glBufferData_    = (PFNGLBUFFERDATAPROC_LOCAL)GetProcAddress(gl, "glBufferData");
            if (!pfn_glDeleteBuffers_) pfn_glDeleteBuffers_ = (PFNGLDELETEBUFFERSPROC_LOCAL)GetProcAddress(gl, "glDeleteBuffers");
            if (!pfn_glMapBuffer_)     pfn_glMapBuffer_     = (PFNGLMAPBUFFERPROC_LOCAL)GetProcAddress(gl, "glMapBuffer");
            if (!pfn_glUnmapBuffer_)   pfn_glUnmapBuffer_   = (PFNGLUNMAPBUFFERPROC_LOCAL)GetProcAddress(gl, "glUnmapBuffer");
            // Load timer query functions
            if (!pfn_glGenQueries_) pfn_glGenQueries_ = (PFNGLGENQUERIESPROC_LOCAL)GetProcAddress(gl, "glGenQueries");
            if (!pfn_glBeginQuery_) pfn_glBeginQuery_ = (PFNGLBEGINQUERYPROC_LOCAL)GetProcAddress(gl, "glBeginQuery");
            if (!pfn_glEndQuery_) pfn_glEndQuery_ = (PFNGLENDQUERYPROC_LOCAL)GetProcAddress(gl, "glEndQuery");
            if (!pfn_glGetQueryObjectui64v_) pfn_glGetQueryObjectui64v_ = (PFNGLGETQUERYOBJECTUI64VPROC_LOCAL)GetProcAddress(gl, "glGetQueryObjectui64v");
            if (!pfn_glDeleteQueries_) pfn_glDeleteQueries_ = (PFNGLDELETEQUERIESPROC_LOCAL)GetProcAddress(gl, "glDeleteQueries");
        }
    }

    {
        typedef const GLubyte* (WINAPI* PFNGLGETSTRINGPROC_LOCAL)(GLenum);
        PFNGLGETSTRINGPROC_LOCAL pfn_glGetString =
            (PFNGLGETSTRINGPROC_LOCAL)GetProcAddress(GetModuleHandleA("opengl32.dll"), "glGetString");
        if (!pfn_glGetString)
            pfn_glGetString = (PFNGLGETSTRINGPROC_LOCAL)wglGetProcAddress("glGetString");
        if (pfn_glGetString) {
            printf("[OpenGLBackend] GL_RENDERER=%s GL_VERSION=%s GL_VENDOR=%s\n", (const char*)pfn_glGetString(0x1F01), (const char*)pfn_glGetString(0x1F02), (const char*)pfn_glGetString(0x1F00));
        }
        fflush(stdout);
    }

    initialized_ = true;
    return true;
}

void XrGLSurface::NotifyInitSuccess() {
    xf_diag_gl_init(true, initMakeCurrentOk_ != FALSE, hwnd_, hdc_);
}

void XrGLSurface::EnforceNearestUpsample() {
    const char* nearestEnv = getenv("XAA_NEAREST_UPSAMPLE");
    if (nearestEnv && atoi(nearestEnv) != 0) {
        linearFilter_ = false; // enforce GL_NEAREST for final upsample
        printf("[OpenGLBackend] XAA_NEAREST_UPSAMPLE enabled: using GL_NEAREST for final upsample\n");
        fflush(stdout);
    }
}

// XFAWA_NO_VSYNC: disable vsync on the current context (platform swap-interval
// configuration; unchanged behavior and position relative to the render loop).
void XrGLSurface::SetupSwapInterval() {
    const char* pv = getenv("XFAWA_NO_VSYNC");
    if (pv && atoi(pv) != 0) {
        typedef BOOL(WINAPI* PFNWGLSWAPINTERVALEXTPROC)(int);
        PFNWGLSWAPINTERVALEXTPROC wglSwapIntervalEXT =
            (PFNWGLSWAPINTERVALEXTPROC)wglGetProcAddress("wglSwapIntervalEXT");
        BOOL ok = FALSE;
        if (wglSwapIntervalEXT) ok = wglSwapIntervalEXT(0);
        printf("[OpenGLBackend] XFAWA_NO_VSYNC: proc=%d swapInterval(0)=%d\n", wglSwapIntervalEXT != nullptr, ok != FALSE);

        fflush(stdout);
    }
}

// wglMakeCurrent is only needed when the target DC/RC is not already current
// on this thread. The mesh raster and texture present paths both run on the
// single render thread against the same window DC/RC, so skipping redundant
// calls avoids the per-call GDI/OpenGL dispatcher round-trip.
void XrGLSurface::MakeCurrentIfNeeded() {
    if (curDC_ == hdc_ && curRC_ == hglrc_) return;
    BOOL ok = wglMakeCurrent(hdc_, hglrc_);
    xf_diag_make_current(ok != FALSE);
    curDC_ = hdc_;
    curRC_ = hglrc_;
}

// S138g: force the render context current - no cache short-circuit. The
// bridge's texture-upload phase runs between the engine's own context
// switches; the IfNeeded cache claimed "current" while wglGetProcAddress
// returned NULL (no context actually current) and every glTexImage2D was
// a silent no-op (the textures were never uploaded - issue #1).
void XrGLSurface::MakeCurrentForced() {
    if (hdc_ && hglrc_) {
        BOOL ok = wglMakeCurrent(hdc_, hglrc_);
        xf_diag_make_current(ok != FALSE);
        curDC_ = hdc_;
        curRC_ = hglrc_;
    }
}

void XrGLSurface::ShutdownContext() {
    DestroyPresentTexture();
    if (hglrc_) {
        wglMakeCurrent(nullptr, nullptr);
        curDC_ = nullptr;
        curRC_ = nullptr;
        wglDeleteContext(hglrc_);
        hglrc_ = nullptr;
    }
    if (hdc_ && hwnd_) {
        ReleaseDC(hwnd_, hdc_);
        hdc_ = nullptr;
    }
    initialized_ = false;
}

void XrGLSurface::CreateTexture() {
    if (!texture_ && texW_ > 0 && texH_ > 0) {
        glGenTextures(1, &texture_);
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, texW_, texH_, 0,
                     GL_BGRA_EXT, GL_UNSIGNED_BYTE, nullptr);
    }
}

void XrGLSurface::DestroyPresentTexture() {
    if (texture_) {
        glDeleteTextures(1, &texture_);
        texture_ = 0;
    }
    texW_ = texH_ = 0;
}

void XrGLSurface::AllocPBOs(int w, int h) {
    const ptrdiff_t size = (ptrdiff_t)w * h * 4;
    for (int i = 0; i < 2; i++) {
        if (!pbo_[i]) pfn_glGenBuffers_(1, &pbo_[i]);
        pfn_glBindBuffer_(GL_PIXEL_PACK_BUFFER, pbo_[i]);
        pfn_glBufferData_(GL_PIXEL_PACK_BUFFER, size, nullptr, GL_STREAM_READ);
    }
    pfn_glBindBuffer_(GL_PIXEL_PACK_BUFFER, 0);
    pboW_ = w;
    pboH_ = h;
    pboPrimed_ = false;
}

void XrGLSurface::BindReadbackPBO(int rw, int rh) {
    if (pboW_ != rw || pboH_ != rh || !pbo_[0]) AllocPBOs(rw, rh);
    pfn_glBindBuffer_(GL_PIXEL_PACK_BUFFER, pbo_[pboCur_]);
}

void XrGLSurface::UnbindReadbackPBO() {
    pfn_glBindBuffer_(GL_PIXEL_PACK_BUFFER, 0);
}

uint32_t* XrGLSurface::SyncStaging(size_t bytes) {
    if (readback_.size() < bytes) readback_.resize(bytes);
    return reinterpret_cast<uint32_t*>(readback_.data());
}

void XrGLSurface::DestroyPBOs() {
    if (initialized_ && pfn_glDeleteBuffers_) {
        if (pbo_[0]) { pfn_glDeleteBuffers_(1, &pbo_[0]); pbo_[0] = 0; }
        if (pbo_[1]) { pfn_glDeleteBuffers_(1, &pbo_[1]); pbo_[1] = 0; }
    }
    pboW_ = 0;
    pboH_ = 0;
    pboPrimed_ = false;
}

const uint32_t* XrGLSurface::MapPrevReadback(uint32_t* rawDst, int rawW, int rawH,
                                             uint32_t* dst, int dstW, int dstH,
                                             PostFlipFn postFlip, void* user) {
    (void)dstW; (void)dstH;
    // Async mode: consume the readback that was issued by the previous
    // raster call (the other PBO). The first frame maps the just-issued
    // PBO synchronously to prime the pipeline.
    const int cur = pboCur_;
    const int prev = 1 - cur;
    const GLuint src = pboPrimed_ ? pbo_[prev] : pbo_[cur];
    pfn_glBindBuffer_(GL_PIXEL_PACK_BUFFER, src);
    LARGE_INTEGER tMap0, tMap1;
    if (profileEnabled_) QueryPerformanceCounter(&tMap0);
    const uint8_t* data = (const uint8_t*)pfn_glMapBuffer_(GL_PIXEL_PACK_BUFFER, GL_READ_ONLY);
    if (data) {
        // Y-flip rows into rawDst (GL delivers bottom-up rows).
        for (int y = 0; y < rawH; y++) {
            memcpy(rawDst + (size_t)y * rawW,
                   data + (size_t)(rawH - 1 - y) * rawW * 4,
                   (size_t)rawW * 4);
        }
        if (postFlip) postFlip(user, rawDst, dst, dstW, dstH);
        pfn_glUnmapBuffer_(GL_PIXEL_PACK_BUFFER);
    }
    if (profileEnabled_) {
        QueryPerformanceCounter(&tMap1);
        glStats_->pboMapWaitMs += glQpcMs(tMap0, tMap1);
    }
    pfn_glBindBuffer_(GL_PIXEL_PACK_BUFFER, 0);
    pboCur_ = prev;   // next raster reads into the other PBO
    pboPrimed_ = true;
    return postFlip ? dst : rawDst;
}

void XrGLSurface::PresentFrame(int destX, int destY, int destW, int destH,
                               PresentPassFn pass, void* passUser) {
    (void)destX; (void)destY;
    if (!initialized_ || !hglrc_ || !pixels_ || srcW_ <= 0 || srcH_ <= 0) return;
    MakeCurrentIfNeeded();

    LARGE_INTEGER tP0, tP1, tQ0, tQ1, tF0, tF1, tS0, tS1;
    if (profileEnabled_) QueryPerformanceCounter(&tP0);

// Upload texture
     // --- timing breakdown for present upload ---
     LARGE_INTEGER tPrep0, tPrep1, tImg0, tImg1, tSub0, tSub1;
     if (profileEnabled_) QueryPerformanceCounter(&tPrep0);
     if (texW_ != srcW_ || texH_ != srcH_) {
         // Texture allocation path
         DestroyPresentTexture();
         glGenTextures(1, &texture_);
         glBindTexture(GL_TEXTURE_2D, texture_);
         // texture state params (bind + parameter setup)
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
         if (profileEnabled_) {
             QueryPerformanceCounter(&tPrep1);
             glStats_->presentUploadPrepMs += glQpcMs(tPrep0, tPrep1);
         }
         if (profileEnabled_) QueryPerformanceCounter(&tImg0);
         glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, srcW_, srcH_, 0,
                      GL_BGRA_EXT, GL_UNSIGNED_BYTE, pixels_);
         if (profileEnabled_) {
             QueryPerformanceCounter(&tImg1);
             glStats_->presentTexImageMs += glQpcMs(tImg0, tImg1);
         }
         texW_ = srcW_;
         texH_ = srcH_;
     } else {
         // Update existing texture
         if (profileEnabled_) QueryPerformanceCounter(&tPrep0);
         glBindTexture(GL_TEXTURE_2D, texture_);
         if (profileEnabled_) {
             QueryPerformanceCounter(&tPrep1);
             glStats_->presentUploadPrepMs += glQpcMs(tPrep0, tPrep1);
         }
         if (profileEnabled_) QueryPerformanceCounter(&tSub0);
         glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, srcW_, srcH_,
                         GL_BGRA_EXT, GL_UNSIGNED_BYTE, pixels_);
         if (profileEnabled_) {
             QueryPerformanceCounter(&tSub1);
             glStats_->presentTexUploadMs += glQpcMs(tSub0, tSub1);
         }
     }
     if (profileEnabled_) {
         QueryPerformanceCounter(&tP1);
         glStats_->presentUploadMs += glQpcMs(tP0, tP1);
     }

    // Present-pass hook: the renderer's AA present passes run here (FXAA /
    // SMAA / XAA / XAA4). Every pass draws the final image to the default
    // framebuffer at the window client size, so the capture path below is
    // unchanged. When no pass drew, aaDrew stays false and the original
    // fixed-function quad runs untouched (including its own viewport/matrix
    // setup).
    LARGE_INTEGER tA0, tA1;
    bool aaDrew = false;
    if (profileEnabled_) QueryPerformanceCounter(&tA0);
    if (pass) aaDrew = pass(passUser, destW, destH);
    if (profileEnabled_) {
        QueryPerformanceCounter(&tA1);
        if (aaDrew) glStats_->aaPassMs += glQpcMs(tA0, tA1);
        QueryPerformanceCounter(&tQ0);
    }

    if (!aaDrew) {
        // Viewport matching the window client area
        LARGE_INTEGER tTexState0, tTexState1, tMisc0, tMisc1;
        if (profileEnabled_) QueryPerformanceCounter(&tTexState0);
        glViewport(0, 0, destW, destH);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, destW, destH, 0, -1, 1);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();

        // Texture state for present quad
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, linearFilter_ ? GL_LINEAR : GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, linearFilter_ ? GL_LINEAR : GL_NEAREST);
        if (profileEnabled_) {
            QueryPerformanceCounter(&tTexState1);
            glStats_->presentTextureStateMs += glQpcMs(tTexState0, tTexState1);
        }

        // No shader program used in fixed-function path → presentProgramStateMs stays 0

        glBegin(GL_QUADS);
        glTexCoord2f(0, 0); glVertex2f(0, 0);
        glTexCoord2f(1, 0); glVertex2f((float)destW, 0);
        glTexCoord2f(1, 1); glVertex2f((float)destW, (float)destH);
        glTexCoord2f(0, 1); glVertex2f(0, (float)destH);
        glEnd();
        // Misc enable/disable state
        if (profileEnabled_) QueryPerformanceCounter(&tMisc0);
        glDisable(GL_TEXTURE_2D);
        if (profileEnabled_) {
            QueryPerformanceCounter(&tMisc1);
            glStats_->presentMiscStateMs += glQpcMs(tMisc0, tMisc1);
        }
    }

    if (profileEnabled_) {
        QueryPerformanceCounter(&tQ1);
        glStats_->presentQuadMs += glQpcMs(tQ0, tQ1);
        QueryPerformanceCounter(&tF0);
    }

    glFlush();

    if (profileEnabled_) {
        QueryPerformanceCounter(&tF1);
        glStats_->presentFlushMs += glQpcMs(tF0, tF1);
        QueryPerformanceCounter(&tS0);
        // Gap between glFlush return and SwapBuffers call (pre-swap interval)
        glStats_->preSwapMs += glQpcMs(tF1, tS0);
        // Also record as generic flush gap for backward compatibility
        glStats_->flushGapMs += glQpcMs(tF1, tS0);
    }

    // T1: capture exactly what is about to be displayed (env-gated, off by
    // default; a single synchronous readback has no steady-state cost).
    presentCount_++;
    if (captureFrameN_ > 0 && presentCount_ == (long long)captureFrameN_) {
        if (captureBuf_.size() < (size_t)destW * destH * 4) captureBuf_.resize((size_t)destW * destH * 4);
        glReadPixels(0, 0, destW, destH, GL_BGRA_EXT, GL_UNSIGNED_BYTE, captureBuf_.data());
        char path[MAX_PATH];
        snprintf(path, sizeof(path), "%s_%lld.bmp", captureTag_[0] ? captureTag_ : "present_capture", presentCount_);
        FILE* f = fopen(path, "wb");
        if (f) {
            const uint32_t w = (uint32_t)destW, h = (uint32_t)destH;
            const uint32_t rowBytes = w * 4, imgBytes = rowBytes * h;
            uint8_t fhdr[14] = { 'B', 'M', 0, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0 };
            uint32_t fileSize = 54 + imgBytes;
            fhdr[2] = (uint8_t)(fileSize & 0xFF); fhdr[3] = (uint8_t)((fileSize >> 8) & 0xFF);
            fhdr[4] = (uint8_t)((fileSize >> 16) & 0xFF); fhdr[5] = (uint8_t)((fileSize >> 24) & 0xFF);
            fwrite(fhdr, 1, 14, f);
            uint8_t ihdr[40] = { 0 };
            uint32_t biSize = 40;
            memcpy(ihdr, &biSize, 4);
            memcpy(ihdr + 4, &w, 4);
            memcpy(ihdr + 8, &h, 4);
            uint16_t planes = 1, bpp = 32;
            memcpy(ihdr + 12, &planes, 2);
            memcpy(ihdr + 14, &bpp, 2);
            memcpy(ihdr + 20, &imgBytes, 4);
            fwrite(ihdr, 1, 40, f);
            for (uint32_t y = 0; y < h; y++) {
                const uint8_t* row = captureBuf_.data() + (size_t)(h - 1 - y) * rowBytes;
                fwrite(row, 1, rowBytes, f);
            }
            fclose(f);
        }
    }

    // --- SwapBuffers interval timing ---
    // tS0 was captured right after glFlush(); now capture start of the swap call
    // tS0 was captured after glFlush above; reuse it for swap timing
    // Record pre-swap gap (already added to preSwapMs in the flush section)
    // Start timing the SwapBuffers() call itself
    LARGE_INTEGER tSwap0, tSwap1;
    if (profileEnabled_) QueryPerformanceCounter(&tSwap0);
    BOOL swapOk = SwapBuffers(hdc_);
    if (profileEnabled_) {
        QueryPerformanceCounter(&tSwap1);
        glStats_->swapCallMs += glQpcMs(tSwap0, tSwap1);
        // Existing presentSwapMs (overall time from start of pre-swap to after SwapBuffers)
        QueryPerformanceCounter(&tS1);
        glStats_->presentSwapMs += glQpcMs(tS0, tS1);
        glStats_->presentDrawMs += glQpcMs(tQ0, tS1);
    }
    xf_diag_present(hdc_, swapOk ? 1 : 0);
    // Post-swap work (currently none, but kept for future consistency)
    if (profileEnabled_) {
        LARGE_INTEGER tPost0, tPost1;
        QueryPerformanceCounter(&tPost0);
        // (no post-swap code presently)
        QueryPerformanceCounter(&tPost1);
        glStats_->postSwapMs += glQpcMs(tPost0, tPost1);
    }
}

void XrGLSurface::PresentBench(int mode, int destW, int destH) {
    if (!initialized_ || !hglrc_) return;
    MakeCurrentIfNeeded();

    // Scratch source at the T1 internal-raster resolution so the upload path
    // behaves like the real mesh-linear path.
    static uint32_t s_scratch[480 * 270];
    static bool s_scratchReady = false;
    if (!s_scratchReady) {
        for (int i = 0; i < 480 * 270; i++) s_scratch[i] = 0xFF00FF00u; // green
        s_scratchReady = true;
    }
    SetPixelSource(s_scratch, 480, 270);

    const bool needUpload = (mode == 1 || mode == 2 || mode == 3 || mode == 5);
    const bool needQuad   = (mode == 1 || mode == 3 || mode == 4 || mode == 5);
    const bool needSolid  = (mode == 8);
    const bool needFlush  = (mode == 1 || mode == 3 || mode == 4 || mode == 5 || mode == 8);
    const bool needClear  = (mode == 6);
    const bool needSwap   = (mode == 1 || mode == 5 || mode == 6 || mode == 7 || mode == 8);

    LARGE_INTEGER t0, t1, t2;
    if (profileEnabled_) QueryPerformanceCounter(&t0);

    if (needUpload) {
        if (texW_ != srcW_ || texH_ != srcH_) {
            DestroyPresentTexture();
            glGenTextures(1, &texture_);
            glBindTexture(GL_TEXTURE_2D, texture_);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, srcW_, srcH_, 0,
                         GL_BGRA_EXT, GL_UNSIGNED_BYTE, pixels_);
            texW_ = srcW_;
            texH_ = srcH_;
        } else {
            glBindTexture(GL_TEXTURE_2D, texture_);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, srcW_, srcH_,
                            GL_BGRA_EXT, GL_UNSIGNED_BYTE, pixels_);
        }
        if (profileEnabled_) { QueryPerformanceCounter(&t1); glStats_->presentUploadMs += glQpcMs(t0, t1); QueryPerformanceCounter(&t0); }
    }

    if (needClear) {
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        if (profileEnabled_) { QueryPerformanceCounter(&t1); glStats_->presentClearMs += glQpcMs(t0, t1); QueryPerformanceCounter(&t0); }
    }

    if (needQuad || needSolid) {
        glViewport(0, 0, destW, destH);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, destW, destH, 0, -1, 1);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        if (needQuad) {
            glEnable(GL_TEXTURE_2D);
            glBindTexture(GL_TEXTURE_2D, texture_);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, linearFilter_ ? GL_LINEAR : GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, linearFilter_ ? GL_LINEAR : GL_NEAREST);
        } else {
            glDisable(GL_TEXTURE_2D);
            glColor4f(0.2f, 0.4f, 0.9f, 1.0f);
        }
        glBegin(GL_QUADS);
        glTexCoord2f(0, 0); glVertex2f(0, 0);
        glTexCoord2f(1, 0); glVertex2f((float)destW, 0);
        glTexCoord2f(1, 1); glVertex2f((float)destW, (float)destH);
        glTexCoord2f(0, 1); glVertex2f(0, (float)destH);
        glEnd();
        glDisable(GL_TEXTURE_2D);
        if (profileEnabled_) { QueryPerformanceCounter(&t1); glStats_->presentQuadMs += glQpcMs(t0, t1); QueryPerformanceCounter(&t0); }
    }

    if (needFlush) {
        glFlush();
        if (profileEnabled_) { QueryPerformanceCounter(&t1); glStats_->presentFlushMs += glQpcMs(t0, t1); QueryPerformanceCounter(&t0); }
    }

    if (needSwap) {
        BOOL swapOk = SwapBuffers(hdc_);
        xf_diag_present(hdc_, swapOk ? 1 : 0);
        if (profileEnabled_) { QueryPerformanceCounter(&t1); glStats_->presentSwapMs += glQpcMs(t0, t1); }
    }

    if (profileEnabled_) {
        glStats_->presentDrawMs += glStats_->presentQuadMs + glStats_->presentFlushMs + glStats_->presentSwapMs;
    }
    (void)t2;
}

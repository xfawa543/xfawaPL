// OpenGLBackend.cpp - OpenGL texture display backend implementation
// P5 adds VBO/IBO triangle mesh rasterization (RenderMesh) with a camera
// matching the CPU ray-march reference (same frustum + same yaw/pitch basis).

#include "OpenGLBackend.h"
#include "diag_launch.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <windows.h>

#ifndef GL_BGRA_EXT
#define GL_BGRA_EXT 0x80E1
#endif
#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER 0x8892
#endif
#ifndef GL_ELEMENT_ARRAY_BUFFER
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#endif
#ifndef GL_STATIC_DRAW
#define GL_STATIC_DRAW 0x88E4
#endif
#ifndef GL_DEPTH_TEST
#define GL_DEPTH_TEST 0x0B71
#endif
#ifndef GL_DEPTH_BUFFER_BIT
#define GL_DEPTH_BUFFER_BIT 0x00000100
#endif
#ifndef GL_COLOR_BUFFER_BIT
#define GL_COLOR_BUFFER_BIT 0x00004000
#endif
#ifndef GL_CLIP_PLANE0
#define GL_CLIP_PLANE0 0x3000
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

#ifndef PFD_GENERIC_FORMAT
#define PFD_GENERIC_FORMAT 0x00000040
#endif
#ifndef PFD_GENERIC_ACCELERATED
#define PFD_GENERIC_ACCELERATED 0x00000800
#endif

// T6 AA: GL 2.0/3.0 constants not present in the GL 1.1 gl.h header.
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif
#ifndef GL_TEXTURE1
#define GL_TEXTURE1 0x84C1
#endif
#ifndef GL_TEXTURE2
#define GL_TEXTURE2 0x84C2
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_RENDERBUFFER
#define GL_RENDERBUFFER 0x8D41
#endif
#ifndef GL_DRAW_FRAMEBUFFER
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#endif
#ifndef GL_READ_FRAMEBUFFER
#define GL_READ_FRAMEBUFFER 0x8CA8
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_DEPTH_ATTACHMENT
#define GL_DEPTH_ATTACHMENT 0x8D00
#endif
#ifndef GL_MAX_SAMPLES
#define GL_MAX_SAMPLES 0x8D57
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_INFO_LOG_LENGTH
#define GL_INFO_LOG_LENGTH 0x8B84
#endif
#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif
#ifndef GL_DEPTH_COMPONENT16
#define GL_DEPTH_COMPONENT16 0x81A5
#endif
#ifndef GL_LUMINANCE8
#define GL_LUMINANCE8 0x8040
#endif
#ifndef GL_LUMINANCE_ALPHA
#define GL_LUMINANCE_ALPHA 0x190A
#endif
#ifndef GL_LUMINANCE
#define GL_LUMINANCE 0x1909
#endif

static LARGE_INTEGER g_qpcFreqGL;
static bool g_qpcInitGL = false;
static double qpcMsGL(LARGE_INTEGER start, LARGE_INTEGER end) {
    if (!g_qpcInitGL) { QueryPerformanceFrequency(&g_qpcFreqGL); g_qpcInitGL = true; }
    return (double)(end.QuadPart - start.QuadPart) / g_qpcFreqGL.QuadPart * 1000.0;
}

bool OpenGLBackend::Init(HWND hwnd, const RenderConfig& config) {
    if (initialized_) return true;
    hwnd_ = hwnd;
    config_ = config;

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

    BOOL mcOk = wglMakeCurrent(hdc_, hglrc_);
    curDC_ = hdc_;
    curRC_ = hglrc_;
    LoadGLFunctions();
    {
        typedef const GLubyte* (WINAPI* PFNGLGETSTRINGPROC_LOCAL)(GLenum);
        PFNGLGETSTRINGPROC_LOCAL pfn_glGetString =
            (PFNGLGETSTRINGPROC_LOCAL)GetProcAddress(GetModuleHandleA("opengl32.dll"), "glGetString");
        if (!pfn_glGetString)
            pfn_glGetString = (PFNGLGETSTRINGPROC_LOCAL)wglGetProcAddress("glGetString");
        if (pfn_glGetString) {
            printf("[OpenGLBackend] GL_RENDERER=%s GL_VERSION=%s GL_VENDOR=%s\n", (const char*)pfn_glGetString(0x1F01), (const char*)pfn_glGetString(0x1F02), (const char*)pfn_glGetString(0x1F00));



    fflush(stdout);
    // Test switches for performance experiments
    const char* skipEnv = getenv("XAA_SKIP_FINAL");
    if (skipEnv && atoi(skipEnv) != 0) {
        skipFinal_ = true;
        printf("[OpenGLBackend] XAA_SKIP_FINAL enabled: final fullscreen quad will be skipped\n");
        fflush(stdout);
    }
    const char* nearestEnv = getenv("XAA_NEAREST_UPSAMPLE");
    if (nearestEnv && atoi(nearestEnv) != 0) {
        linearFilter_ = false; // enforce GL_NEAREST for final upsample
        printf("[OpenGLBackend] XAA_NEAREST_UPSAMPLE enabled: using GL_NEAREST for final upsample\n");
        fflush(stdout);
    }
    }

    }
    initialized_ = true;
    xf_diag_gl_init(true, mcOk != FALSE, hwnd_, hdc_);

    const char* pe = getenv("XFAWA_PROFILE_FRAME");
    const char* db = getenv("XFAWA_DYNAMIC_BENCH");
    const char* dp = getenv("XFAWA_PROFILE_DYNAMIC");
    profileEnabled_ = (pe && atoi(pe) != 0) || (db && atoi(db) != 0) || (dp && atoi(dp) != 0);

// T6 AA gate: XFAWA_MESH_AA=none|fxaa|msaa2|msaa4|smaa|xaa|xaa4 (default: none → the
// runtime is byte-identical to the pre-AA build).
const char* am = getenv("XFAWA_MESH_AA");
    if (am && *am) {
        if (_stricmp(am, "fxaa") == 0) aaMode_ = AA_FXAA;
        else if (_stricmp(am, "msaa2") == 0) aaMode_ = AA_MSAA2;
        else if (_stricmp(am, "msaa4") == 0) aaMode_ = AA_MSAA4;
        else if (_stricmp(am, "smaa") == 0) aaMode_ = AA_SMAA;
        else if (_stricmp(am, "xaa") == 0) aaMode_ = AA_XAA;
        else if (_stricmp(am, "xaa4") == 0) aaMode_ = AA_XAA4;
        else if (_stricmp(am, "none") != 0)
            printf("[OpenGLBackend] XFAWA_MESH_AA='%s' ignored (none|fxaa|msaa2|msaa4|smaa|xaa|xaa4)\n", am);
        else
            printf("[OpenGLBackend] XFAWA_MESH_AA='%s' set (mode=%d)\n", am, aaMode_);
        if (aaMode_ == AA_XAA || aaMode_ == AA_XAA4) {
            printf("[OpenGLBackend] XAA enabled via XFAWA_MESH_AA='%s'\n", am);
            fflush(stdout);
        }
    }
    // Fallback: if no explicit AA mode set, default to XAA for debugging.
    if (aaMode_ == AA_NONE && getenv("XFAWA_MESH_AA") == nullptr) {
        aaMode_ = AA_XAA;
            printf("[OpenGLBackend] XFAWA_MESH_AA not set; defaulting to XAA for debugging\n");
        fflush(stdout);
    }
if (aaMode_ != AA_NONE) {
        LoadAAFunctions();
        if (!aa_.glReady) {
            printf("[OpenGLBackend] AA entry points unavailable, AA disabled\n");
            aaMode_ = AA_NONE;
        } else {
            printf("[OpenGLBackend] AA mode=%d maxSamples=%d\n", aaMode_, aa_.maxSamples);
        }
        fflush(stdout);
        // Test switches for performance experiments
        const char* skipEnv = getenv("XAA_SKIP_FINAL");
        if (skipEnv && atoi(skipEnv) != 0) {
            skipFinal_ = true;
        printf("[OpenGLBackend] XAA_SKIP_FINAL enabled: final fullscreen quad will be skipped\n");
            fflush(stdout);
        }
        const char* nearestEnv = getenv("XAA_NEAREST_UPSAMPLE");
        if (nearestEnv && atoi(nearestEnv) != 0) {
            linearFilter_ = false; // enforce GL_NEAREST for final upsample
        printf("[OpenGLBackend] XAA_NEAREST_UPSAMPLE enabled: using GL_NEAREST for final upsample\n");
            fflush(stdout);
        }
    }

// Test C gate: XFAWA_NONE_BLIT_RESOLVE=1 — legacy gate to force original NONE behavior (no blit).
// If this env var is set and non-zero, we keep the original path without blit.
// By default, NONE mode now uses the blit-resolve path for stable readback.
bool forceOriginalNone = false;
const char* origEnv = getenv("XFAWA_NONE_ORIGINAL");
if (origEnv && atoi(origEnv) != 0) {
    forceOriginalNone = true;
    printf("[OpenGLBackend] XFAWA_NONE_ORIGINAL set: using original NONE readback (no blit)\n");
    fflush(stdout);
}

if (!forceOriginalNone) {
    // Enable blit-resolve for NONE mode by default.
    noneBlitResolve_ = true;
    LoadAAFunctions(); // need FBO entry points for resolveFbo
    printf("[OpenGLBackend] NONE default blit-resolve enabled (FBO 0 → resolveFbo readback)\n");
    fflush(stdout);
} else if (getenv("XFAWA_NONE_BLIT_RESOLVE")) {
    // Legacy env var to explicitly enable the test C path (same as default now).
    noneBlitResolve_ = true;
    LoadAAFunctions();
    printf("[OpenGLBackend] Test C: NONE blit-resolve enabled via XFAWA_NONE_BLIT_RESOLVE\n");
    fflush(stdout);
}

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
    return true;
}

static inline double glQpcMs(LARGE_INTEGER a, LARGE_INTEGER b) {
    static LARGE_INTEGER freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    return (double)(b.QuadPart - a.QuadPart) / freq.QuadPart * 1000.0;
}

// wglMakeCurrent is only needed when the target DC/RC is not already current
// on this thread. The mesh raster and texture present paths both run on the
// single render thread against the same window DC/RC, so skipping redundant
// calls avoids the per-call GDI/OpenGL dispatcher round-trip.
void OpenGLBackend::MakeCurrentIfNeeded() {
    if (curDC_ == hdc_ && curRC_ == hglrc_) return;
    BOOL ok = wglMakeCurrent(hdc_, hglrc_);
    xf_diag_make_current(ok != FALSE);
    curDC_ = hdc_;
    curRC_ = hglrc_;
}

void OpenGLBackend::LoadGLFunctions() {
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
}

void OpenGLBackend::Shutdown() {
    DestroyTexture();
    DestroyMeshBuffers();
    DestroyAAResources();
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

void OpenGLBackend::BeginFrame() {
    perf_.reset();
}

void OpenGLBackend::Render(const RenderView& view, const std::vector<RenderObject>& objects) {
    (void)view; (void)objects;
    // Display-only backend: no compute
}

void OpenGLBackend::EndFrame() {}

// Camera matching the CPU ray-march reference.
//  - cameraMode 0 (legacy, renderPrimitiveTile): per-pixel ray =
//      normalize(M * (ndc_x, ndc_y, -1)) with M = RX(pitch) * Y including the
//      yaw sign and pitch self-reference quirk. The GL frustum has
//      tanHalfX = aspect*fovScale, tanHalfY = fovScale with
//      fovScale = view.fov * 0.5 / 75, and the view matrix is the true 3x3
//      inverse [R | -R*cam]. Matrices are column-major.
//  - cameraMode 1 (scene, renderMultiPrimitiveFrame): standard
//      mat4_look_at(cam, cam+forward, up) with forward=(-sy*cp, sp, -cy*cp) and
//      mat4_perspective(fovDeg, aspect, near, far). The row-major Mat4 flat
//      array equals the GL column-major array, so the same numbers load
//      directly. Aspect uses the override (raster) resolution, which the
//      march path guarantees equals the full-canvas aspect.
void OpenGLBackend::BuildMeshCamera(const RenderView& view, float outProj[16], float outModel[16]) const {
    int w = view.overrideW > 0 ? view.overrideW : (config_.width ? (int)config_.width : 320);
    int h = view.overrideH > 0 ? view.overrideH : (config_.height ? (int)config_.height : 240);
    float aspect = (float)w / (float)h;
    float nearP = view.nearPlane > 0.0f ? view.nearPlane : 0.1f;
    float farP = view.farPlane > 0.0f ? view.farPlane : 100.0f;

    float yawRad = view.yaw * 3.14159265f / 180.0f;
    float pitchRad = view.pitch * 3.14159265f / 180.0f;

    if (view.cameraMode == 1) {
        // ---- Scene look_at camera (renderMultiPrimitiveFrame) ----
        float cy = cosf(yawRad), sy = sinf(yawRad);
        float cp = cosf(pitchRad), sp = sinf(pitchRad);
        float tanHalf = tanf(view.fov * 3.14159265f / 360.0f);
        // Perspective (column-major == row-major Mat4 flat).
        outProj[0] = 1.0f / (aspect * tanHalf); outProj[4] = 0.0f;            outProj[8]  = 0.0f;                       outProj[12] = 0.0f;
        outProj[1] = 0.0f;                      outProj[5] = 1.0f / tanHalf; outProj[9]  = 0.0f;                       outProj[13] = 0.0f;
        outProj[2] = 0.0f;                      outProj[6] = 0.0f;            outProj[10] = -(farP + nearP) / (farP - nearP); outProj[14] = -(2.0f * farP * nearP) / (farP - nearP);
        outProj[3] = 0.0f;                      outProj[7] = 0.0f;            outProj[11] = -1.0f;                       outProj[15] = 0.0f;
        // look_at(cam, cam + forward, up=(0,1,0)), forward = (-sy*cp, sp, -cy*cp)
        float fx = -sy * cp, fy = sp, fz = -cy * cp;
        // s = normalize(cross(f, up)); u = cross(s, f)
        float sx = -fz, syy = 0.0f, sz = fx;  // cross(f, (0,1,0)) = (f.y*0-f.z*1, f.z*0-f.x*0, f.x*1-f.y*0)
        float sl = sx * sx + syy * syy + sz * sz;
        if (sl > 1e-12f) { float inv = 1.0f / sqrtf(sl); sx *= inv; syy *= inv; sz *= inv; }
        float ux = syy * fz - sz * fy, uy = sz * fx - sx * fz, uz = sx * fy - syy * fx;
        float tx = -(sx * view.posX + syy * view.posY + sz * view.posZ);
        float ty = -(ux * view.posX + uy * view.posY + uz * view.posZ);
        float tz = (fx * view.posX + fy * view.posY + fz * view.posZ);
        outModel[0] = sx; outModel[4] = syy; outModel[8]  = sz;  outModel[12] = tx;
        outModel[1] = ux; outModel[5] = uy;  outModel[9]  = uz;  outModel[13] = ty;
        outModel[2] = -fx; outModel[6] = -fy; outModel[10] = -fz; outModel[14] = tz;
        outModel[3] = 0.0f; outModel[7] = 0.0f; outModel[11] = 0.0f; outModel[15] = 1.0f;
        return;
    }

    // ---- Legacy per-primitive camera (renderPrimitiveTile quirk) ----
    float fovScale = view.fov * 0.5f / 75.0f;
    if (fovScale <= 0.0f) fovScale = 0.5f;
    float tanHalfX = aspect * fovScale, tanHalfY = fovScale;

    float l = -tanHalfX * nearP, r = tanHalfX * nearP;
    float b = -tanHalfY * nearP, t = tanHalfY * nearP;
    // Perspective projection: clip = P * view, then divide by w.
    outProj[0] = 2.0f * nearP / (r - l); outProj[4] = 0.0f;             outProj[8]  = 0.0f;                          outProj[12] = 0.0f;
    outProj[1] = 0.0f;                   outProj[5] = 2.0f * nearP / (t - b); outProj[9]  = 0.0f;                  outProj[13] = 0.0f;
    outProj[2] = 0.0f;                   outProj[6] = 0.0f;             outProj[10] = -(farP + nearP) / (farP - nearP); outProj[14] = -2.0f * farP * nearP / (farP - nearP);
    outProj[3] = 0.0f;                   outProj[7] = 0.0f;             outProj[11] = -1.0f;                       outProj[15] = 0.0f;

    float cy = cosf(yawRad), sy = sinf(yawRad);
    float cp = cosf(pitchRad), sp = sinf(pitchRad);
    // Replicate the CPU ray-march camera transform in renderPrimitiveTile
    // EXACTLY (including its yaw sign and pitch self-reference quirk):
    //   yawed_x = x*cy - z*sy;  yawed_z = x*sy + z*cy;
    //   x = yawed_x;  y = y*cp - yawed_z*sp;  z = y*sp + yawed_z*cp;
    // This is the linear map M (camera->world):
    //   M = [cy, 0, -sy; -sy*sp, cp, -cy*sp; sy*k, cp*sp, cy*k], k = cp - sp^2
    // M is not orthogonal (pitch quirk), so the view matrix uses the true
    // 3x3 inverse R = M^-1: view = [R | -R*cam].
    float k = cp - sp * sp;
    float m[3][3] = {
        {cy,       0.0f,     -sy},
        {-sy * sp, cp,       -cy * sp},
        {sy * k,   cp * sp,  cy * k},
    };
    float det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1])
              - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
              + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    float idet = 1.0f / det;
    float inv[3][3];
    inv[0][0] =  (m[1][1] * m[2][2] - m[1][2] * m[2][1]) * idet;
    inv[0][1] = -(m[0][1] * m[2][2] - m[0][2] * m[2][1]) * idet;
    inv[0][2] =  (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * idet;
    inv[1][0] = -(m[1][0] * m[2][2] - m[1][2] * m[2][0]) * idet;
    inv[1][1] =  (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * idet;
    inv[1][2] = -(m[0][0] * m[1][2] - m[0][2] * m[1][0]) * idet;
    inv[2][0] =  (m[1][0] * m[2][1] - m[1][1] * m[2][0]) * idet;
    inv[2][1] = -(m[0][0] * m[2][1] - m[0][1] * m[2][0]) * idet;
    inv[2][2] =  (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * idet;
    // View = [inv | -inv*cam], column-major (column 0 = camera right axis).
    float tx = -(inv[0][0] * view.posX + inv[0][1] * view.posY + inv[0][2] * view.posZ);
    float ty = -(inv[1][0] * view.posX + inv[1][1] * view.posY + inv[1][2] * view.posZ);
    float tz = -(inv[2][0] * view.posX + inv[2][1] * view.posY + inv[2][2] * view.posZ);
    outModel[0] = inv[0][0]; outModel[4] = inv[0][1]; outModel[8]  = inv[0][2]; outModel[12] = tx;
    outModel[1] = inv[1][0]; outModel[5] = inv[1][1]; outModel[9]  = inv[1][2]; outModel[13] = ty;
    outModel[2] = inv[2][0]; outModel[6] = inv[2][1]; outModel[10] = inv[2][2]; outModel[14] = tz;
    outModel[3] = 0.0f; outModel[7] = 0.0f; outModel[11] = 0.0f; outModel[15] = 1.0f;
}

// XAA geometric coverage: merge NxN supersampled blocks into one pixel.
// out RGB  = average of the COVERED subpixels only (black background excluded),
// out A    = xraphics-computed geometry coverage in 0..255 (N*N quantization,
//            so 9 steps at N=3 vs 4 steps at N=2 — drastically reduces the
//            "powder" banding along edges vs 2x).
static inline bool ssaaCovered(uint32_t p) { return (p & 0x00FFFFFFu) > 0x0Au; }

static void MergeSSAACoverageN(const uint32_t* src, uint32_t* dst, int w, int h, int n) {
    const int rw = w * n;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint32_t sumR = 0, sumG = 0, sumB = 0;
            int cov = 0;
            for (int dy = 0; dy < n; dy++)
                for (int dx = 0; dx < n; dx++) {
                    const uint32_t s = src[(size_t)(y * n + dy) * rw + (x * n + dx)];
                    if (ssaaCovered(s)) {
                        cov++;
                        sumB += (s >> 16) & 0xFF;
                        sumG += (s >> 8) & 0xFF;
                        sumR += s & 0xFF;
                    }
                }
            uint32_t R = 0, G = 0, B = 0;
            if (cov > 0) {
                const uint32_t c = (uint32_t)cov;
                B = (sumB + c / 2) / c;
                G = (sumG + c / 2) / c;
                R = (sumR + c / 2) / c;
            }
            const uint32_t a = ((uint32_t)(cov * 255 + (n * n - 1) / 2) / (uint32_t)(n * n));
            dst[(size_t)y * w + x] = (a << 24) | (B << 16) | (G << 8) | R;
        }
    }
}

// Back-compat wrapper: earlier 2x path.
static void MergeSSAACoverage(const uint32_t* src, uint32_t* dst, int w, int h) {
    MergeSSAACoverageN(src, dst, w, h, 2);
}

// XAA upsample pass: NEAREST-preserving directional reconstruction.
// Input tScene.a packs {edgeFlag(1) | dir(2) | posIdx(5)}; flat pixels use the
// NEAREST texel directly (no blur). Edge pixels reconstruct with coverage from
// the edge position, pushing the boundary into true subpixel accuracy.
static const char* kAAUpsFS = R"(
#version 120
varying vec2 vUv;
uniform sampler2D tScene;   // XAA analysis output (internal res; a = tag)
uniform sampler2D tColor;   // original internal-res raster (NEAREST)
uniform vec2  uSrcRes;      // internal resolution
uniform vec2  uInvScale;    // internal-cell size in window-pixel units (src/dest)
void main() {
  vec2 st = vUv * uSrcRes - 0.5;
  vec2 cell = floor(st);
  vec2 frac = st - cell;      // offset within cell, [-0.5, 0.5), cell units
  vec2 cnd = (cell + 0.5) / uSrcRes;   // cell-centre uv
  vec4 info = texture2D(tScene, cnd);
  float a255 = floor(info.a * 255.0 + 0.5);
  if (a255 < 128.0) {
    // Not an edge pixel: use the RAW source texel (upsampled NEAREST).
    // Pass-1's blended result is NOT read here: that is the actual cause of
    // the overall "blurred but still jagged" feel.
    gl_FragData[0] = vec4(texture2D(tColor, cnd).rgb, 1.0);
    return;
  }
  float rem  = a255 - 128.0;
  float dirf = floor(rem / 32.0);          // 0..3 = edge-run direction
  float pIdx = rem - dirf * 32.0;          // 0..31 = edge position index
  float p    = pIdx / 15.5 - 1.0;          // edge position, cell units [-1,1]
  // edge-run direction -> normal (pass1 convention):
  //   dir0 edge along X => normal=(0,1); dir1 => (1,0)
  //   dir2 runs NW-SE    => normal=(1,-1)/sqrt2; dir3 runs NE-SW => (1,1)/sqrt2
  vec2 noff  = (dirf < 0.5) ? vec2(0.0, 1.0) :
               (dirf < 1.5) ? vec2(1.0, 0.0) :
               (dirf < 2.5) ? (vec2(1.0, -1.0) * 0.7071) : (vec2(1.0, 1.0) * 0.7071);
  float d    = dot(frac, noff);
  // one window pixel footprint along the normal, in cell units:
  float fh   = max(abs(noff.x) * uInvScale.x, abs(noff.y) * uInvScale.y);
  float cov  = clamp(0.5 + (d - p) / (2.0 * fh), 0.0, 1.0);
  vec3 cA = texture2D(tColor, (cell + noff + 0.5) / uSrcRes).rgb;
  vec3 cB = texture2D(tColor, (cell - noff + 0.5) / uSrcRes).rgb;
  gl_FragData[0] = vec4(mix(cB, cA, cov), 1.0);
}
)";

bool OpenGLBackend::RenderMesh(const RenderView& view, const MeshRaster& mesh) {
    return RenderMeshes(view, &mesh, 1);
}

bool OpenGLBackend::RenderMeshes(const RenderView& view, const MeshRaster* meshes, uint32_t meshCount) {
    bool ok = DrawMeshesInternal(view, meshes, meshCount);
    xf_diag_render_meshes(ok);
    return ok;
}

bool OpenGLBackend::DrawMeshesInternal(const RenderView& view, const MeshRaster* meshes, uint32_t meshCount) {
    if (!initialized_ || !hglrc_ || !pfn_glGenBuffers_ || !pfn_glBindBuffer_ ||
        !pfn_glBufferData_ || !pfn_glDeleteBuffers_)
        return false;
    if (!meshes || meshCount == 0)
        return false;
    MakeCurrentIfNeeded();

    const int w = view.overrideW > 0 ? view.overrideW : (config_.width ? (int)config_.width : 320);
    const int h = view.overrideH > 0 ? view.overrideH : (config_.height ? (int)config_.height : 240);
    meshW_ = w; meshH_ = h;
    // XAA geometric coverage: rasterize the mesh at 2x the internal resolution
    // and box-downsample on the CPU (xraphics-computed coverage in alpha).
    // Only aaMode_==AA_XAA; never for none/fxaa/smaa/msaa/xaa4.
    // The 2x render goes into a dedicated offscreen FBO with depth (independent
    // of the window framebuffer size).
    ssaaActive_ = false;
    if (aaMode_ == AA_XAA && aa_.glReady) {
        // 3x supersample -> 9-step coverage quantization, much finer than 2x.
        if (EnsureSSAAFBO(w * 3, h * 3)) ssaaActive_ = true;
    }
    static bool s_ssaaLogged = false;
    if (aaMode_ == AA_XAA && !s_ssaaLogged) {
        s_ssaaLogged = true;
        printf("[OpenGLBackend] XAA coverage supersample: mode=%d glReady=%d ssaaFbo=%u active=%d (%d x %d)\n",
               aaMode_, (int)aa_.glReady, aa_.ssFbo, (int)ssaaActive_, w * 2, h * 2);
        fflush(stdout);
    }
    ssaaW_ = ssaaActive_ ? w * 3 : w;
    ssaaH_ = ssaaActive_ ? h * 3 : h;
    const int rw = ssaaW_, rh = ssaaH_;
    if ((int)meshPixels_.size() < w * h) meshPixels_.assign((size_t)w * h, 0);
    if (ssaaActive_ && (int)meshPixelsRaw_.size() < rw * rh) meshPixelsRaw_.assign((size_t)rw * rh, 0);

    float proj[16], model[16];
    // Build camera and scene preparation (timing omitted)
    BuildMeshCamera(view, proj, model);
    // ==== end scenePrep ====

    glViewport(0, 0, rw, rh);
    // T6 MSAA: render into a multisample FBO, then blit-resolve into a
    // dedicated single-sample resolve FBO. The readback below reads from the
    // resolve FBO instead of the window framebuffer (FBO 0).
    const bool wantMsaa = (aaMode_ == AA_MSAA2 || aaMode_ == AA_MSAA4 || aaMode_ == AA_XAA4) && aa_.glReady;
    bool renderToMsaa = false;
        if (wantMsaa && EnsureMSAAFBO(w, h)) {
            // ==== glBindFramebuffer timing ====
            // Bind multisample FBO (timing omitted)
            BindFBOAA(aa_.msFbo, w, h);
            // ==== end glBindFramebuffer ====
            // (original BindFBOAA call moved above)
        renderToMsaa = true;
        BindFBOAA(aa_.msFbo, w, h);
    }
    bool renderToSSAA = false;
    if (ssaaActive_ && EnsureSSAAFBO(rw, rh)) {
        BindFBOAA(aa_.ssFbo, rw, rh);
        renderToSSAA = true;
    } else {
        ssaaActive_ = false; // fallback: v3 color-only behaviour
        ssaaW_ = w; ssaaH_ = h;
    }
    glMatrixMode(GL_PROJECTION);
    glLoadMatrixf(proj);
    glMatrixMode(GL_MODELVIEW);
    glLoadMatrixf(model);

    // T7: When rendering to FBO 0 (window framebuffer) the glClear covers
    // the full window surface (e.g. 2560x1440) even though the mesh viewport
    // is only w x h (e.g. 480x270).  Use glScissor to restrict the clear
    // to the actual viewport, avoiding 28x unnecessary pixel clears on the
    // large display surface.  FBO 0 content is overwritten by the Present
    // fullscreen quad anyway, so the clear only needs to cover the mesh area.
    if (!renderToMsaa && !renderToSSAA) {
        glEnable(GL_SCISSOR_TEST);
        glScissor(0, 0, w, h);
    }
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (!renderToMsaa && !renderToSSAA) glDisable(GL_SCISSOR_TEST);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);

    // Fixed white material + normals so the readback mask is unambiguous
    // (ambient floor guarantees brightness well above the cleared background).
    glEnable(GL_LIGHTING);
    glEnable(GL_LIGHT0);
    float lpos[4] = {0.0f, 0.0f, 1.0f, 0.0f};
    float la[4] = {0.6f, 0.6f, 0.6f, 1.0f};
    float ld[4] = {0.4f, 0.4f, 0.4f, 1.0f};
    glLightfv(GL_LIGHT0, GL_POSITION, lpos);
    glLightfv(GL_LIGHT0, GL_AMBIENT, la);
    glLightfv(GL_LIGHT0, GL_DIFFUSE, ld);
    glEnable(GL_COLOR_MATERIAL);
    glColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);
    glColor4f(0.85f, 0.85f, 0.85f, 1.0f);
    glShadeModel(GL_SMOOTH);

    uint32_t drawnTris = 0;
    // All meshes share the same MeshRasterVertex layout, so the client-state
    // enable/disable is hoisted out of the per-mesh loop. The vertex/normal
    // pointers must be re-specified per mesh after its VBO is bound: this GL
    // implementation reads vertex data from the buffer that was bound when the
    // pointer was set, so a single pointer can not be reused across buffers.
    static_assert(offsetof(MeshRasterVertex, px) == 0, "vertex layout changed");
    static_assert(offsetof(MeshRasterVertex, nx) == 3 * sizeof(float), "normal layout changed");
    static_assert(offsetof(MeshRasterVertex, color) == 6 * sizeof(float), "vertex layout changed");
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_NORMAL_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
LARGE_INTEGER tU, tUe, tD, tDe;
    if (profileEnabled_) { QueryPerformanceCounter(&tU); QueryPerformanceCounter(&tD); }
    for (uint32_t m = 0; m < meshCount; m++) {
        const MeshRaster& mesh = meshes[m];
        if (!mesh.vertices || mesh.vertexCount == 0 || !mesh.indices || mesh.indexCount == 0)
            continue;

        // Per-cookie VBO/IBO cache. cookie==0 always re-uploads (legacy single
        // RenderMesh callers, where buffers were keyed by count only).
        MeshBufferEntry& e = meshBufs_[mesh.cookie];
        const bool reupload = (mesh.cookie == 0) ||
                               (e.vc != mesh.vertexCount) || (e.ic != mesh.indexCount);
        if (reupload) {
            // GPU timer query for upload
            GLuint uploadQuery = 0;
            if (profileEnabled_) pfn_glGenQueries_(1, &uploadQuery);
            if (profileEnabled_) pfn_glBeginQuery_(GL_TIME_ELAPSED, uploadQuery);

            if (e.vbo) { pfn_glDeleteBuffers_(1, &e.vbo); pfn_glDeleteBuffers_(1, &e.ibo); }
            e.vbo = e.ibo = 0;
            pfn_glGenBuffers_(1, &e.vbo);
            pfn_glGenBuffers_(1, &e.ibo);
            pfn_glBindBuffer_(GL_ARRAY_BUFFER, e.vbo);
            // This legacy GL only supports GL_UNSIGNED_BYTE color arrays (byte
            // order R,G,B), while MeshRasterVertex stores 0xAARRGGBB whose
            // little-endian bytes are B,G,R. Swizzle the low 3 bytes once at
            // upload so glColorPointer reads the scene color correctly. The
            // swizzled copy is transient (only the VBO keeps it).
            std::vector<MeshRasterVertex> swiz;
            const void* vertData = mesh.vertices;
            if (mesh.vertexCount > 0) {
                swiz.resize(mesh.vertexCount);
                for (uint32_t vi = 0; vi < mesh.vertexCount; vi++) {
                    const MeshRasterVertex& src = mesh.vertices[vi];
                    MeshRasterVertex& dst = swiz[vi];
                    dst.px = src.px; dst.py = src.py; dst.pz = src.pz;
                    dst.nx = src.nx; dst.ny = src.ny; dst.nz = src.nz;
                    const uint32_t c = src.color;
                    dst.color = 0xFF000000u | ((c & 0xFFu) << 16) | (c & 0x00FF00u) | ((c >> 16) & 0xFFu);
                }
                vertData = swiz.data();
            }
            pfn_glBufferData_(GL_ARRAY_BUFFER, (ptrdiff_t)(mesh.vertexCount * sizeof(MeshRasterVertex)),
                              vertData, GL_STATIC_DRAW);
            pfn_glBindBuffer_(GL_ELEMENT_ARRAY_BUFFER, e.ibo);
            pfn_glBufferData_(GL_ELEMENT_ARRAY_BUFFER, (ptrdiff_t)(mesh.indexCount * sizeof(uint32_t)),
                               mesh.indices, GL_STATIC_DRAW);
            pfn_glBindBuffer_(GL_ARRAY_BUFFER, 0);
            pfn_glBindBuffer_(GL_ELEMENT_ARRAY_BUFFER, 0);
            e.vc = mesh.vertexCount;
            e.ic = mesh.indexCount;
            if (profileEnabled_) {
pfn_glEndQuery_(GL_TIME_ELAPSED);
                GLuint64 uploadTime = 0;
                pfn_glGetQueryObjectui64v_(uploadQuery, GL_QUERY_RESULT, &uploadTime);
                glStats_.meshUploadMs += uploadTime / 1e6; // ns to ms
                pfn_glDeleteQueries_(1, &uploadQuery);
                glStats_.uploads++;
                QueryPerformanceCounter(&tUe);
                glStats_.meshUploadMs += glQpcMs(tU, tUe); // retain legacy fallback if needed
                QueryPerformanceCounter(&tU);
            }
        }

        // GPU timer query for draw
        GLuint drawQuery = 0;
        if (profileEnabled_) pfn_glGenQueries_(1, &drawQuery);
        if (profileEnabled_) pfn_glBeginQuery_(GL_TIME_ELAPSED, drawQuery);

        pfn_glBindBuffer_(GL_ARRAY_BUFFER, e.vbo);
        pfn_glBindBuffer_(GL_ELEMENT_ARRAY_BUFFER, e.ibo);
        glVertexPointer(3, GL_FLOAT, sizeof(MeshRasterVertex), (const void*)offsetof(MeshRasterVertex, px));
        glNormalPointer(GL_FLOAT, sizeof(MeshRasterVertex), (const void*)offsetof(MeshRasterVertex, nx));
        // Per-vertex scene colors. Stored as 0xAARRGGBB (little-endian bytes
        // B,G,R,A); GL_BGRA color-pointer type would read them directly, but
        // this legacy GL (GDI/software 1.1) rejects it, so the extractor packs
        // the color so the memory bytes are R,G,B and we use plain
        // GL_UNSIGNED_BYTE (core since 1.1).
        glColorPointer(3, GL_UNSIGNED_BYTE, sizeof(MeshRasterVertex), (const void*)offsetof(MeshRasterVertex, color));
        glDrawElements(GL_TRIANGLES, (GLsizei)mesh.indexCount, GL_UNSIGNED_INT, (const void*)0);

        if (profileEnabled_) {
pfn_glEndQuery_(GL_TIME_ELAPSED);
            GLuint64 drawTime = 0;
            pfn_glGetQueryObjectui64v_(drawQuery, GL_QUERY_RESULT, &drawTime);
            glStats_.meshDrawMs += drawTime / 1e6;
            pfn_glDeleteQueries_(1, &drawQuery);
            QueryPerformanceCounter(&tDe);
            glStats_.meshDrawMs += glQpcMs(tD, tDe);
            QueryPerformanceCounter(&tD);
        }
    }


    glDisableClientState(GL_VERTEX_ARRAY);
    glDisableClientState(GL_NORMAL_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisable(GL_LIGHTING);
    glDisable(GL_LIGHT0);
    glDisable(GL_COLOR_MATERIAL);
    glDisable(GL_DEPTH_TEST);
    pfn_glBindBuffer_(GL_ARRAY_BUFFER, 0);
    pfn_glBindBuffer_(GL_ELEMENT_ARRAY_BUFFER, 0);

    // Resolve the multisample color into the dedicated single-sample resolve
    // FBO (not FBO 0 / window framebuffer).  Depth is not needed downstream.
    LARGE_INTEGER tR0, tR1;
    if (renderToMsaa && profileEnabled_) QueryPerformanceCounter(&tR0);
    if (renderToMsaa) {
        const GLuint dstFbo = aa_.resolveFbo ? aa_.resolveFbo : 0;
        aa_.glBindFramebuffer(GL_READ_FRAMEBUFFER, aa_.msFbo);
        aa_.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dstFbo);
        aa_.glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        aa_.glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (profileEnabled_) {
            QueryPerformanceCounter(&tR1);
            glStats_.resolveMs += glQpcMs(tR0, tR1);
        }
    }

    // Test C: When noneBlitResolve_ is active, blit the mesh viewport from
    // FBO 0 to the resolve FBO, then readback from the resolve FBO.  This
    // tests whether the render-cache flush on FBO 0 is the readback bottleneck.
    bool testCBlit = false;
    if (noneBlitResolve_ && !renderToMsaa && !renderToSSAA && aa_.glReady) {
        if (EnsureFBOTexAA(aa_.resolveFbo, aa_.resolveTex, aa_.resolveW, aa_.resolveH, rw, rh)) {
            if (profileEnabled_) QueryPerformanceCounter(&tR0);
            aa_.glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
            aa_.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, aa_.resolveFbo);
            aa_.glBlitFramebuffer(0, 0, rw, rh, 0, 0, rw, rh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            aa_.glBindFramebuffer(GL_FRAMEBUFFER, 0);
            testCBlit = true;
            if (profileEnabled_) {
                QueryPerformanceCounter(&tR1);
                glStats_.resolveMs += glQpcMs(tR0, tR1);
            }
        }
    }

    // Read back from the resolve FBO (or FBO 0 for non-MSAA).  GL_BGRA_EXT
    // delivers bytes in B,G,R,A order per pixel, which is exactly the
    // little-endian layout of our 0xAARRGGBB pixel format, so rows can be
    // memcpy'd directly with no per-pixel byte shuffle.  The staging buffer is
    // reused across frames (no per-frame heap allocation).
    // Pipeline-overlap: in async mode the glReadPixels goes into a rotating PBO
    // (no CPU stall); GetMeshPixels() maps the previous frame's PBO.
    if (renderToMsaa && aa_.resolveFbo) {
        aa_.glBindFramebuffer(GL_READ_FRAMEBUFFER, aa_.resolveFbo);
    } else if (renderToSSAA) {
        aa_.glBindFramebuffer(GL_READ_FRAMEBUFFER, aa_.ssFbo);
    } else if (testCBlit && aa_.resolveFbo) {
        aa_.glBindFramebuffer(GL_READ_FRAMEBUFFER, aa_.resolveFbo);
    }
    GLuint readbackQuery = 0;
    if (profileEnabled_) {
        pfn_glGenQueries_(1, &readbackQuery);
        pfn_glBeginQuery_(GL_TIME_ELAPSED, readbackQuery);
        glStats_.readbacks++;
    }
    LARGE_INTEGER tRb0;
    if (profileEnabled_) QueryPerformanceCounter(&tRb0);
    if (asyncReadback_ && pfn_glMapBuffer_ && pfn_glUnmapBuffer_) {
        if (pboW_ != rw || pboH_ != rh || !pbo_[0]) AllocPBOs(rw, rh);
        pfn_glBindBuffer_(GL_PIXEL_PACK_BUFFER, pbo_[pboCur_]);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, 0, rw, rh, GL_BGRA_EXT, GL_UNSIGNED_BYTE, 0);
        pfn_glBindBuffer_(GL_PIXEL_PACK_BUFFER, 0);
    } else {
        if (readback_.size() < (size_t)rw * rh * 4) readback_.resize((size_t)rw * rh * 4);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, 0, rw, rh, GL_BGRA_EXT, GL_UNSIGNED_BYTE, readback_.data());
        if (ssaaActive_) {
            // 2x supersample: flip rows into the raw (2x) buffer, then merge
            // 2x2 blocks into meshPixels_ with xraphics geometry coverage in alpha.
            for (int y = 0; y < rh; y++) {
                memcpy(meshPixelsRaw_.data() + (size_t)y * rw,
                       readback_.data() + (size_t)(rh - 1 - y) * rw * 4,
                       (size_t)rw * 4);
            }
            MergeSSAACoverageN(meshPixelsRaw_.data(), meshPixels_.data(), w, h, 3);
        } else {
            for (int y = 0; y < rh; y++) {
                memcpy(meshPixels_.data() + (size_t)y * rw,
                       readback_.data() + (size_t)(rh - 1 - y) * rw * 4,
                       (size_t)rw * 4);
            }
        }
    }
    if ((renderToMsaa || testCBlit || renderToSSAA) && aa_.glReady && aa_.glBindFramebuffer) {
        aa_.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    if (profileEnabled_) {
        pfn_glEndQuery_(GL_TIME_ELAPSED);
        GLuint64 readbackTime = 0;
        pfn_glGetQueryObjectui64v_(readbackQuery, GL_QUERY_RESULT, &readbackTime);
        glStats_.meshReadbackMs += readbackTime / 1e6; // ns to ms
        pfn_glDeleteQueries_(1, &readbackQuery);
        QueryPerformanceCounter(&tDe);
        glStats_.meshReadbackMs += glQpcMs(tRb0, tDe);
    }
    return true;
}

void OpenGLBackend::Present(HDC hdc, int destX, int destY, int destW, int destH) {
    (void)hdc; (void)destX; (void)destY; (void)destW; (void)destH;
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
         DestroyTexture();
         glGenTextures(1, &texture_);
         glBindTexture(GL_TEXTURE_2D, texture_);
         // texture state params (bind + parameter setup)
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
         glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
         if (profileEnabled_) {
             QueryPerformanceCounter(&tPrep1);
             glStats_.presentUploadPrepMs += glQpcMs(tPrep0, tPrep1);
         }
         if (profileEnabled_) QueryPerformanceCounter(&tImg0);
         glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, srcW_, srcH_, 0,
                      GL_BGRA_EXT, GL_UNSIGNED_BYTE, pixels_);
         if (profileEnabled_) {
             QueryPerformanceCounter(&tImg1);
             glStats_.presentTexImageMs += glQpcMs(tImg0, tImg1);
         }
         texW_ = srcW_;
         texH_ = srcH_;
     } else {
         // Update existing texture
         if (profileEnabled_) QueryPerformanceCounter(&tPrep0);
         glBindTexture(GL_TEXTURE_2D, texture_);
         if (profileEnabled_) {
             QueryPerformanceCounter(&tPrep1);
             glStats_.presentUploadPrepMs += glQpcMs(tPrep0, tPrep1);
         }
         if (profileEnabled_) QueryPerformanceCounter(&tSub0);
         glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, srcW_, srcH_,
                         GL_BGRA_EXT, GL_UNSIGNED_BYTE, pixels_);
         if (profileEnabled_) {
             QueryPerformanceCounter(&tSub1);
             glStats_.presentTexUploadMs += glQpcMs(tSub0, tSub1);
         }
     }
     if (profileEnabled_) {
         QueryPerformanceCounter(&tP1);
         glStats_.presentUploadMs += glQpcMs(tP0, tP1);
     }

    // T6 AA present passes (env-gated; off by default). Every pass draws the
    // final image to the default framebuffer at the window client size, so the
    // capture path below is unchanged. When AA is off, aaDrew stays false and
    // the original fixed-function quad runs untouched (including its own
    // viewport/matrix setup).
    LARGE_INTEGER tA0, tA1;
    bool aaDrew = false;
    if (profileEnabled_) QueryPerformanceCounter(&tA0);
    if (aaMode_ == AA_FXAA && aa_.glReady && InitFXAA()) {
        aaDrew = DrawFXAA(destW, destH);
    } else if (aaMode_ == AA_SMAA && aa_.glReady && InitSMAA()) {
        aaDrew = DrawSMAA(destW, destH);
    } else if ((aaMode_ == AA_XAA || aaMode_ == AA_XAA4) && aa_.glReady && InitXAA()) {
        aaDrew = DrawXAA(destW, destH);
        if (!aaDrew) {
            printf("[OpenGLBackend] XAA draw failed (DrawXAA returned false)\n");
            fflush(stdout);
        }
    }
    if (profileEnabled_) {
        QueryPerformanceCounter(&tA1);
        if (aaDrew) glStats_.aaPassMs += glQpcMs(tA0, tA1);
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
            glStats_.presentTextureStateMs += glQpcMs(tTexState0, tTexState1);
        }

        // No shader program used in fixed‑function path → presentProgramStateMs stays 0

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
            glStats_.presentMiscStateMs += glQpcMs(tMisc0, tMisc1);
        }
    }

    if (profileEnabled_) {
        QueryPerformanceCounter(&tQ1);
        glStats_.presentQuadMs += glQpcMs(tQ0, tQ1);
        QueryPerformanceCounter(&tF0);
    }

    glFlush();

    if (profileEnabled_) {
        QueryPerformanceCounter(&tF1);
        glStats_.presentFlushMs += glQpcMs(tF0, tF1);
        QueryPerformanceCounter(&tS0);
        // Gap between glFlush return and SwapBuffers call (pre‑swap interval)
        glStats_.preSwapMs += glQpcMs(tF1, tS0);
        // Also record as generic flush gap for backward compatibility
        glStats_.flushGapMs += glQpcMs(tF1, tS0);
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
    // Record pre‑swap gap (already added to preSwapMs in the flush section)
    // Start timing the SwapBuffers() call itself
    LARGE_INTEGER tSwap0, tSwap1;
    if (profileEnabled_) QueryPerformanceCounter(&tSwap0);
    BOOL swapOk = SwapBuffers(hdc_);
    if (profileEnabled_) {
        QueryPerformanceCounter(&tSwap1);
        glStats_.swapCallMs += glQpcMs(tSwap0, tSwap1);
        // Existing presentSwapMs (overall time from start of pre‑swap to after SwapBuffers)
        QueryPerformanceCounter(&tS1);
        glStats_.presentSwapMs += glQpcMs(tS0, tS1);
        glStats_.presentDrawMs += glQpcMs(tQ0, tS1);
    }
    xf_diag_present(hdc_, swapOk ? 1 : 0);
    // Post‑swap work (currently none, but kept for future consistency)
    if (profileEnabled_) {
        LARGE_INTEGER tPost0, tPost1;
        QueryPerformanceCounter(&tPost0);
        // (no post‑swap code presently)
        QueryPerformanceCounter(&tPost1);
        glStats_.postSwapMs += glQpcMs(tPost0, tPost1);
    }
}

// T5 present-path microbench (XFAWA_PRESENT_BENCH=1..9). Each mode exercises a
// subset of the real Present() machinery with no scene/mesh/DIB work so the
// present ops can be measured in isolation (see the mode list in the header).
void OpenGLBackend::PresentBench(int mode, HDC hdc, int destW, int destH) {
    (void)hdc;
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
            DestroyTexture();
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
        if (profileEnabled_) { QueryPerformanceCounter(&t1); glStats_.presentUploadMs += glQpcMs(t0, t1); QueryPerformanceCounter(&t0); }
    }

    if (needClear) {
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        if (profileEnabled_) { QueryPerformanceCounter(&t1); glStats_.presentClearMs += glQpcMs(t0, t1); QueryPerformanceCounter(&t0); }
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
        if (profileEnabled_) { QueryPerformanceCounter(&t1); glStats_.presentQuadMs += glQpcMs(t0, t1); QueryPerformanceCounter(&t0); }
    }

    if (needFlush) {
        glFlush();
        if (profileEnabled_) { QueryPerformanceCounter(&t1); glStats_.presentFlushMs += glQpcMs(t0, t1); QueryPerformanceCounter(&t0); }
    }

    if (needSwap) {
        BOOL swapOk = SwapBuffers(hdc_);
        xf_diag_present(hdc_, swapOk ? 1 : 0);
        if (profileEnabled_) { QueryPerformanceCounter(&t1); glStats_.presentSwapMs += glQpcMs(t0, t1); }
    }

    if (profileEnabled_) {
        glStats_.presentDrawMs += glStats_.presentQuadMs + glStats_.presentFlushMs + glStats_.presentSwapMs;
    }
}

void OpenGLBackend::OnResize(int width, int height) {
    (void)width; (void)height;
}

BackendMemory OpenGLBackend::GetMemoryUsage() const {
    BackendMemory mem;
    if (texture_) {
        mem.textureBytes = texW_ * texH_ * 4;
        mem.totalBytes = mem.textureBytes;
    }
    for (const auto& kv : meshBufs_) {
        const MeshBufferEntry& e = kv.second;
        mem.bufferBytes += e.vc * sizeof(MeshRasterVertex) + e.ic * sizeof(uint32_t);
    }
    mem.totalBytes += mem.bufferBytes;
    return mem;
}

BackendPerf OpenGLBackend::GetPerformanceInfo() const {
    return perf_;
}

void OpenGLBackend::CreateTexture() {
    if (!texture_ && texW_ > 0 && texH_ > 0) {
        glGenTextures(1, &texture_);
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, texW_, texH_, 0,
                     GL_BGRA_EXT, GL_UNSIGNED_BYTE, nullptr);
    }
}

void OpenGLBackend::DestroyTexture() {
    if (texture_) {
        glDeleteTextures(1, &texture_);
        texture_ = 0;
    }
    texW_ = texH_ = 0;
}

void OpenGLBackend::DestroyMeshBuffers() {
    if (initialized_ && pfn_glDeleteBuffers_) {
        for (auto& kv : meshBufs_) {
            MeshBufferEntry& e = kv.second;
            if (e.vbo) pfn_glDeleteBuffers_(1, &e.vbo);
            if (e.ibo) pfn_glDeleteBuffers_(1, &e.ibo);
            e.vbo = e.ibo = 0;
        }
        if (pbo_[0]) { pfn_glDeleteBuffers_(1, &pbo_[0]); pbo_[0] = 0; }
        if (pbo_[1]) { pfn_glDeleteBuffers_(1, &pbo_[1]); pbo_[1] = 0; }
    }
    meshBufs_.clear();
    pboW_ = pboH_ = 0;
    pboPrimed_ = false;
}

void OpenGLBackend::AllocPBOs(int w, int h) {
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

const uint32_t* OpenGLBackend::GetMeshPixels() {
    if (meshPixels_.empty()) return nullptr;
    // Sync mode: readback already landed in meshPixels_ during RenderMeshes.
    if (!asyncReadback_ || !pfn_glMapBuffer_ || !pfn_glUnmapBuffer_ || !pbo_[0]) {
        return meshPixels_.data();
    }
    // Async mode: consume the readback that was issued by the previous
    // RenderMeshes call (the other PBO). The first frame maps the just-issued
    // PBO synchronously to prime the pipeline.
    const int cur = pboCur_;
    const int prev = 1 - cur;
    const GLuint src = pboPrimed_ ? pbo_[prev] : pbo_[cur];
    pfn_glBindBuffer_(GL_PIXEL_PACK_BUFFER, src);
    LARGE_INTEGER tMap0, tMap1;
    if (profileEnabled_) QueryPerformanceCounter(&tMap0);
    const uint8_t* data = (const uint8_t*)pfn_glMapBuffer_(GL_PIXEL_PACK_BUFFER, GL_READ_ONLY);
    if (data) {
        // In ssaa mode, pboW_/pboH_ were the 2x sizes; flip into the raw
        // buffer and merge down to meshPixels_ with coverage alpha.
        if (ssaaActive_) {
            const int rw = ssaaW_, rh = ssaaH_;
            for (int y = 0; y < rh; y++) {
                memcpy(meshPixelsRaw_.data() + (size_t)y * rw,
                       data + (size_t)(rh - 1 - y) * rw * 4,
                       (size_t)rw * 4);
            }
            MergeSSAACoverageN(meshPixelsRaw_.data(), meshPixels_.data(), meshW_, meshH_, 3);
        } else {
            const int w = meshW_, h = meshH_;
            for (int y = 0; y < h; y++) {
                memcpy(meshPixels_.data() + (size_t)y * w,
                       data + (size_t)(h - 1 - y) * w * 4,
                       (size_t)w * 4);
            }
        }
        pfn_glUnmapBuffer_(GL_PIXEL_PACK_BUFFER);
    }
    if (profileEnabled_) {
        QueryPerformanceCounter(&tMap1);
        glStats_.pboMapWaitMs += qpcMsGL(tMap0, tMap1);
    }
    pfn_glBindBuffer_(GL_PIXEL_PACK_BUFFER, 0);
    pboCur_ = prev;   // next RenderMeshes reads into the other PBO
    pboPrimed_ = true;
    return meshPixels_.data();
}

// ============================================================================
// T6 GPU anti-aliasing (XFAWA_MESH_AA=none|fxaa|msaa2|msaa4|smaa)
//
// MSAA renders the mesh raster into a multisample FBO and blits the resolved
// color into the default framebuffer region the existing readback reads.
//
// FXAA/SMAA run on the present side: pass 0 upscales the low-res mesh texture
// to the window client size using the fixed-function GL_LINEAR pipeline, the
// AA passes then run at full resolution into intermediate FBOs, and the final
// pass writes the default framebuffer (so the capture path is unchanged).
//
// Shaders are GLSL 1.20 (compatibility profile, fixed-function matrices). SMAA
// is the public iryoku/SMAA 1x algorithm (HIGH preset); FXAA is the public
// FXAA 3.11 (QUALITY-12) GLSL port. Area/search textures are generated at
// runtime from the reference generators (AreaTex.py / SearchTex.py).
// ============================================================================

namespace {

struct AAVec2 { float x, y; };
static AAVec2 aaVec2(float x, float y) { AAVec2 v; v.x = x; v.y = y; return v; }
static float aaClampF(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static float aaLerpF(float a, float b, float t) { return a + (b - a) * t; }
static float aaAbsF(float v) { return v < 0.0f ? -v : v; }
static float aaSignF(float v) { return v < 0.0f ? -1.0f : 1.0f; }
static uint8_t aaByte(float v) {
    int iv = (int)(255.0f * v);
    if (iv < 0) iv = 0;
    if (iv > 255) iv = 255;
    return (uint8_t)iv;
}

// --- SMAA area texture generation (port of Scripts/AreaTex.py, DX9 layout) ---

static void aaAreaPixel(float p1x, float p1y, float p2x, float p2y, int x,
                        float& a0, float& a1) {
    const float d0 = p2x - p1x, d1 = p2y - p1y;
    const float x1 = (float)x, x2 = x + 1.0f;
    const float y1 = p1y + d1 * (x1 - p1x) / d0;
    const float y2 = p1y + d1 * (x2 - p1x) / d0;
    const bool inside = (x1 >= p1x && x1 < p2x) || (x2 > p1x && x2 <= p2x);
    if (!inside) { a0 = 0.0f; a1 = 0.0f; return; }
    const bool istrap = (aaSignF(y1) == aaSignF(y2)) || aaAbsF(y1) < 1e-4f || aaAbsF(y2) < 1e-4f;
    if (istrap) {
        const float a = (y1 + y2) * 0.5f;
        if (a < 0.0f) { a0 = aaAbsF(a); a1 = 0.0f; }
        else { a0 = 0.0f; a1 = aaAbsF(a); }
    } else {
        const float x0 = -p1y * d0 / d1 + p1x;
        const float frac = x0 - floorf(x0);
        const float t1 = (x0 > p1x) ? y1 * frac * 0.5f : 0.0f;
        const float t2 = (x0 < p2x) ? y2 * (1.0f - frac) * 0.5f : 0.0f;
        const float a = aaAbsF(t1) > aaAbsF(t2) ? t1 : -t2;
        if (a < 0.0f) { a0 = aaAbsF(t1); a1 = aaAbsF(t2); }
        else { a0 = aaAbsF(t2); a1 = aaAbsF(t1); }
    }
}

static void aaSmoothArea(float d, const AAVec2& a1, const AAVec2& a2,
                         AAVec2& r1, AAVec2& r2) {
    const float p = aaClampF(d / 32.0f, 0.0f, 1.0f);
    r1.x = aaLerpF(sqrtf(2.0f * a1.x) * 0.5f, a1.x, p);
    r1.y = aaLerpF(sqrtf(2.0f * a1.y) * 0.5f, a1.y, p);
    r2.x = aaLerpF(sqrtf(2.0f * a2.x) * 0.5f, a2.x, p);
    r2.y = aaLerpF(sqrtf(2.0f * a2.y) * 0.5f, a2.y, p);
}

static void aaAreaOrtho(int pattern, int left, int right, float offset,
                        float& o0, float& o1) {
    const int d = left + right + 1;
    const float oa = 0.5f + offset;
    const float ob = 0.5f + offset - 1.0f;
    const auto area = [&](float p1x, float p1y, float p2x, float p2y,
                          float& c0, float& c1) {
        aaAreaPixel(p1x, p1y, p2x, p2y, left, c0, c1);
    };
    switch (pattern) {
        case 0: case 5: case 10: case 15:
            o0 = o1 = 0.0f; break;
        case 1:
            if (left <= right) area(0.0f, ob, d * 0.5f, 0.0f, o0, o1);
            else o0 = o1 = 0.0f;
            break;
        case 2:
            if (left >= right) area(d * 0.5f, 0.0f, (float)d, ob, o0, o1);
            else o0 = o1 = 0.0f;
            break;
        case 3: {
            AAVec2 a1, a2, s1, s2;
            aaAreaPixel(0.0f, ob, d * 0.5f, 0.0f, left, a1.x, a1.y);
            aaAreaPixel(d * 0.5f, 0.0f, (float)d, ob, left, a2.x, a2.y);
            aaSmoothArea((float)d, a1, a2, s1, s2);
            o0 = s1.x + s2.x; o1 = s1.y + s2.y;
            break;
        }
        case 4:
            if (left <= right) area(0.0f, oa, d * 0.5f, 0.0f, o0, o1);
            else o0 = o1 = 0.0f;
            break;
        case 6: {
            AAVec2 a1, a2, a3;
            if (aaAbsF(offset) > 0.0f) {
                aaAreaPixel(0.0f, oa, (float)d, ob, left, a1.x, a1.y);
                aaAreaPixel(0.0f, oa, d * 0.5f, 0.0f, left, a2.x, a2.y);
                aaAreaPixel(d * 0.5f, 0.0f, (float)d, ob, left, a3.x, a3.y);
                o0 = (a1.x + a2.x + a3.x) * 0.5f;
                o1 = (a1.y + a2.y + a3.y) * 0.5f;
            } else {
                area(0.0f, oa, (float)d, ob, o0, o1);
            }
            break;
        }
        case 7: area(0.0f, oa, (float)d, ob, o0, o1); break;
        case 8:
            if (left >= right) area(d * 0.5f, 0.0f, (float)d, oa, o0, o1);
            else o0 = o1 = 0.0f;
            break;
        case 9: {
            AAVec2 a1, a2, a3;
            if (aaAbsF(offset) > 0.0f) {
                aaAreaPixel(0.0f, ob, (float)d, oa, left, a1.x, a1.y);
                aaAreaPixel(0.0f, ob, d * 0.5f, 0.0f, left, a2.x, a2.y);
                aaAreaPixel(d * 0.5f, 0.0f, (float)d, oa, left, a3.x, a3.y);
                o0 = (a1.x + a2.x + a3.x) * 0.5f;
                o1 = (a1.y + a2.y + a3.y) * 0.5f;
            } else {
                area(0.0f, ob, (float)d, oa, o0, o1);
            }
            break;
        }
        case 11: area(0.0f, ob, (float)d, oa, o0, o1); break;
        case 12: {
            AAVec2 a1, a2, s1, s2;
            aaAreaPixel(0.0f, oa, d * 0.5f, 0.0f, left, a1.x, a1.y);
            aaAreaPixel(d * 0.5f, 0.0f, (float)d, oa, left, a2.x, a2.y);
            aaSmoothArea((float)d, a1, a2, s1, s2);
            o0 = s1.x + s2.x; o1 = s1.y + s2.y;
            break;
        }
        case 13: area(0.0f, ob, (float)d, oa, o0, o1); break;
        case 14: area(0.0f, oa, (float)d, ob, o0, o1); break;
        default: o0 = o1 = 0.0f; break;
    }
}

static bool aaInsideDiag(float p1x, float p1y, float p2x, float p2y,
                         float px, float py) {
    if (p1x != p2x || p1y != p2y) {
        const float xm = (p1x + p2x) * 0.5f, ym = (p1y + p2y) * 0.5f;
        const float c = (p2y - p1y) * (px - xm) + (p1x - p2x) * (py - ym);
        return c > 0.0f;
    }
    return true;
}

static float aaArea1Diag(float p1x, float p1y, float p2x, float p2y,
                         float ox, float oy) {
    int count = 0;
    for (int x = 0; x < 30; x++)
        for (int y = 0; y < 30; y++) {
            const float px = ox + x / 29.0f;
            const float py = oy + y / 29.0f;
            if (aaInsideDiag(p1x, p1y, p2x, p2y, px, py)) count++;
        }
    return count / 900.0f;
}

// edgesdiag[pattern] == tile offsets (also drive the `e1/e2 > 0` shifting).
static const int aaEdgesDiag[16][2] = {
    {0,0},{1,0},{0,2},{1,2},{2,0},{3,0},{2,2},{3,2},
    {0,1},{1,1},{0,3},{1,3},{2,1},{3,1},{2,3},{3,3},
};

static void aaAreaDiagPixel(int pattern, int left, int right,
                            float offx, float offy, float& o0, float& o1) {
    const float d = (float)(left + right + 1);
    // area(p1, p2, left) with per-edge subsample shifting.
    const auto area = [&](float p1x, float p1y, float p2x, float p2y,
                          float lf, float& c0, float& c1) {
        if (aaEdgesDiag[pattern][0] > 0) { p1x += offx; p1y += offy; }
        if (aaEdgesDiag[pattern][1] > 0) { p2x += offx; p2y += offy; }
        const float a1 = aaArea1Diag(p1x, p1y, p2x, p2y, 1.0f + lf, lf);
        const float a2 = aaArea1Diag(p1x, p1y, p2x, p2y, 1.0f + lf, 1.0f + lf);
        c0 = 1.0f - a1; c1 = a2;
    };
    const auto blend = [&](float a0x, float a0y, float a1x, float a1y,
                           float b0x, float b0y, float b1x, float b1y,
                           float& c0, float& c1) {
        float x0, y0, x1, y1;
        area(a0x, a0y, a1x, a1y, (float)left, x0, y0);
        area(b0x, b0y, b1x, b1y, (float)left, x1, y1);
        c0 = (x0 + x1) * 0.5f; c1 = (y0 + y1) * 0.5f;
    };
    switch (pattern) {
        case 0:  blend(1,1,1+d,1+d, 1,0,1+d,0+d, o0, o1); break;
        case 1:  blend(1,0,0+d,0+d, 1,0,1+d,0+d, o0, o1); break;
        case 2:  blend(0,0,1+d,0+d, 1,0,1+d,0+d, o0, o1); break;
        case 3:  area(1,0,1+d,0+d, (float)left, o0, o1); break;
        case 4:  blend(1,1,0+d,0+d, 1,1,1+d,0+d, o0, o1); break;
        case 5:  blend(1,1,0+d,0+d, 1,0,1+d,0+d, o0, o1); break;
        case 6:  area(1,1,1+d,0+d, (float)left, o0, o1); break;
        case 7:  blend(1,1,1+d,0+d, 1,0,1+d,0+d, o0, o1); break;
        case 8:  blend(0,0,1,1+d, 1,0,1,1+d, o0, o1); break;
        case 9:  area(1,0,1,1+d, (float)left, o0, o1); break;
        case 10: blend(0,0,1,1+d, 1,0,1+d,0+d, o0, o1); break;
        case 11: blend(1,0,1,1+d, 1,0,1+d,0+d, o0, o1); break;
        case 12: area(1,1,1,1+d, (float)left, o0, o1); break;
        case 13: blend(1,1,1,1+d, 1,0,1,1+d, o0, o1); break;
        case 14: blend(1,1,1,1+d, 1,1,1+d,0+d, o0, o1); break;
        case 15: blend(1,1,1,1+d, 1,0,1+d,0+d, o0, o1); break;
        default: o0 = o1 = 0.0f; break;
    }
}

// LUMINANCE_ALPHA 160x560 (2 bytes/texel; L=area0, A=area1).
static void aaGenerateAreaTex(uint8_t* out) {
    static const float kOrthoOffsets[7] = {0.0f, -0.25f, 0.25f, -0.125f, 0.125f, -0.375f, 0.375f};
    static const float kDiagOffsets[5][2] = {{0,0},{0.25f,-0.25f},{-0.25f,0.25f},{0.125f,-0.125f},{-0.125f,0.125f}};
    static const int kEdgesOrtho[16][2] = {
        {0,0},{3,0},{0,3},{3,3},{1,0},{4,0},{1,3},{4,3},
        {0,1},{3,1},{0,4},{3,4},{1,1},{4,1},{1,4},{4,4},
    };
    for (int band = 0; band < 7; band++) {
        const float offset = kOrthoOffsets[band];
        const int y0 = 80 * band;
        for (int p = 0; p < 16; p++) {
            const int ex = kEdgesOrtho[p][0], ey = kEdgesOrtho[p][1];
            for (int l = 0; l < 16; l++)
                for (int r = 0; r < 16; r++) {
                    float a0, a1;
                    aaAreaOrtho(p, l, r, offset, a0, a1);
                    const int xx = 16 * ex + l, yy = y0 + 16 * ey + r;
                    out[(yy * 160 + xx) * 2 + 0] = aaByte(a0);
                    out[(yy * 160 + xx) * 2 + 1] = aaByte(a1);
                }
        }
    }
    for (int band = 0; band < 5; band++) {
        const float dx = kDiagOffsets[band][0], dy = kDiagOffsets[band][1];
        const int y0 = 80 * band;
        for (int p = 0; p < 16; p++) {
            const int ex = aaEdgesDiag[p][0], ey = aaEdgesDiag[p][1];
            for (int l = 0; l < 20; l++)
                for (int r = 0; r < 20; r++) {
                    float a0, a1;
                    aaAreaDiagPixel(p, l, r, dx, dy, a0, a1);
                    const int xx = 80 + 20 * ex + l, yy = y0 + 20 * ey + r;
                    out[(yy * 160 + xx) * 2 + 0] = aaByte(a0);
                    out[(yy * 160 + xx) * 2 + 1] = aaByte(a1);
                }
        }
    }
}

// --- SMAA search texture generation (port of Scripts/SearchTex.py) ---

static float aaBilinear(const float e[4]) {
    // e[0] e[1]  (top row)   sample at (-0.25,-0.125)
    // e[2] e[3]  (bottom row)
    const float a = aaLerpF(e[0], e[1], 1.0f - 0.25f);
    const float b = aaLerpF(e[2], e[3], 1.0f - 0.25f);
    return aaLerpF(a, b, 1.0f - 0.125f);
}

static int aaDeltaLeft(const int left[4], const int top[4]) {
    int d = 0;
    if (top[3] == 1) d += 1;
    if (d == 1 && top[2] == 1 && left[1] != 1 && left[3] != 1) d += 1;
    return d;
}

static int aaDeltaRight(const int left[4], const int top[4]) {
    int d = 0;
    if (top[3] == 1 && left[1] != 1 && left[3] != 1) d += 1;
    if (d == 1 && top[2] == 1 && left[0] != 1 && left[2] != 1) d += 1;
    return d;
}

// LUMINANCE8 64x16 (1024 bytes), flip baked in (matches SearchTex.tga layout).
static void aaGenerateSearchTex(uint8_t* out) {
    int isKey[33] = {0};
    int tuple[33][4] = {{0}};
    for (int combo = 0; combo < 16; combo++) {
        float e[4];
        for (int i = 0; i < 4; i++) e[i] = (float)((combo >> (3 - i)) & 1);
        const float k = aaBilinear(e);
        const int key = (int)(k * 32.0f + 0.5f);
        isKey[key] = 1;
        for (int i = 0; i < 4; i++) tuple[key][i] = (int)e[i];
    }
    for (int x = 0; x <= 32; x++)
        for (int y = 0; y <= 32; y++) {
            if (!isKey[x] || !isKey[y]) continue;
            const int* left = tuple[x];
            const int* top = tuple[y];
            const int row = 15 - (y - 17);  // crop y=17..32 + flip
            out[row * 64 + x] = (uint8_t)(127 * aaDeltaLeft(left, top));
            if (33 + x <= 63)
                out[row * 64 + 33 + x] = (uint8_t)(127 * aaDeltaRight(left, top));
        }
}

// --- Shaders (GLSL 1.20, compatibility profile) ---

static const char* kAASharedVS = R"(
#version 120
varying vec2 vUv;
void main() {
  vUv = gl_MultiTexCoord0.xy;
  gl_Position = gl_ModelViewProjectionMatrix * gl_Vertex;
}
)";

#if 0
static const char* kAAEdgeFS = R"(
#version 120
varying vec2 vUv;
uniform sampler2D tDiffuse;
uniform vec2 uInvRes;
const float SMAA_THRESHOLD = 0.1;
const float SMAA_LOCAL_CONTRAST_ADAPTATION_FACTOR = 2.0;
void main() {
  vec2 off[6];
  off[0] = vUv + uInvRes * vec2(-1.0,  0.0);
  off[1] = vUv + uInvRes * vec2( 0.0, -1.0);
  off[2] = vUv + uInvRes * vec2( 1.0,  0.0);
  off[3] = vUv + uInvRes * vec2( 0.0,  1.0);
  off[4] = vUv + uInvRes * vec2(-2.0,  0.0);
  off[5] = vUv + uInvRes * vec2( 0.0, -2.0);
  vec3 weights = vec3(0.2126, 0.7152, 0.0722);
  float L = dot(texture2D(tDiffuse, vUv).rgb, weights);
  float Lleft = dot(texture2D(tDiffuse, off[0]).rgb, weights);
  float Ltop = dot(texture2D(tDiffuse, off[1]).rgb, weights);
  vec2 delta = abs(vec2(L) - vec2(Lleft, Ltop);
  vec2 edges = step(vec2(SMAA_THRESHOLD, SMAA_THRESHOLD), delta);
  if (dot(edges, vec2(1.0, 1.0)) == 0.0) discard;
  float Lright = dot(texture2D(tDiffuse, off[2]).rgb, weights);
  float Lbottom = dot(texture2D(tDiffuse, off[3]).rgb, weights);
  vec2 maxDelta = max(delta, abs(vec2(L) - vec2(Lright, Lbottom)));
  float Lleftleft = dot(texture2D(tDiffuse, off[4]).rgb, weights);
  float Ltoptop = dot(texture2D(tDiffuse, off[5]).rgb, weights);
  maxDelta = max(maxDelta, abs(vec2(Lleft, Ltop) - vec2(Lleftleft, Ltoptop)));
  float finalDelta = max(maxDelta.x, maxDelta.y);
  edges *= step(finalDelta, SMAA_LOCAL_CONTRAST_ADAPTATION_FACTOR * delta);
  gl_FragData[0] = vec4(edges, 0.0, 0.0);
}
)";

#endif
#if 0
static const char* kAABlendFS =
    "#version 120
    "varying vec2 vUv;
    "uniform sampler2D tEdges;
    "uniform sampler2D tArea;
    "uniform sampler2D tSearch;
    "uniform vec2 uInvRes;
    "uniform vec2 uWindowSize;
    "const float SMAA_AREATEX_MAX_DISTANCE = 16.0;
    "const float SMAA_AREATEX_MAX_DISTANCE_DIAG = 20.0;
    "const vec2 SMAA_AREATEX_PIXEL_SIZE = vec2(1.0/160.0, 1.0/560.0);
    "const float SMAA_AREATEX_SUBTEX_SIZE = 1.0/7.0;
    "const vec2 SMAA_SEARCHTEX_SIZE = vec2(66.0, 33.0);
    "const vec2 SMAA_SEARCHTEX_PACKED_SIZE = vec2(64.0, 16.0);
    "const int SMAA_MAX_SEARCH_STEPS = 16;
    "const int SMAA_MAX_SEARCH_STEPS_DIAG = 8;
    "const float SMAA_CORNER_ROUNDING_NORM = 0.25;
    "float rnd(float x) { return floor(x + 0.5); }
    "vec2 rndv(vec2 v) { return floor(v + 0.5); }
    "vec4 rndv4(vec4 v) { return floor(v + 0.5); }
    "vec2 DecodeDiagBilinearAccess(vec2 e) {
    "  e.r = e.r * abs(5.0 * e.r - 5.0 * 0.75);
    "  return rndv(e);
    "}
    "vec4 DecodeDiagBilinearAccess4(vec4 e) {
    "  e.rb = e.rb * abs(5.0 * e.rb - 5.0 * 0.75);
    "  return rndv4(e);
    "}
    "float SearchLength(vec2 e, float offset) {
    "  vec2 scale = SMAA_SEARCHTEX_SIZE * vec2(0.5, -1.0);
    "  vec2 bias = SMAA_SEARCHTEX_SIZE * vec2(offset, 1.0);
    "  scale += vec2(-1.0,  1.0);
    "  bias  += vec2( 0.5, -0.5);
    "  scale *= 1.0 / SMAA_SEARCHTEX_PACKED_SIZE;
    "  bias  *= 1.0 / SMAA_SEARCHTEX_PACKED_SIZE;
    "  return texture2D(tSearch, scale * e + bias).r;
    "}
    "vec2 SearchDiag1(vec2 texcoord, vec2 dir, out vec2 e) {
    "  vec4 coord = vec4(texcoord, -1.0, 1.0);
    "  vec3 t = vec3(uInvRes, 1.0);
    "  while (coord.z < float(SMAA_MAX_SEARCH_STEPS_DIAG - 1) && coord.w > 0.9) {
    "    coord.xyz = t * vec3(dir, 1.0) + coord.xyz;
    "    e = texture2D(tEdges, coord.xy).rg;
    "    coord.w = dot(e, vec2(0.5, 0.5));
    "  }
    "  return coord.zw;
    "}
    "vec2 SearchDiag2(vec2 texcoord, vec2 dir, out vec2 e) {
    "  vec4 coord = vec4(texcoord, -1.0, 1.0);
    "  coord.x += 0.25 * uInvRes.x;
    "  vec3 t = vec3(uInvRes, 1.0);
    "  while (coord.z < float(SMAA_MAX_SEARCH_STEPS_DIAG - 1) && coord.w > 0.9) {
    "    coord.xyz = t * vec3(dir, 1.0) + coord.xyz;
    "    e = DecodeDiagBilinearAccess(texture2D(tEdges, coord.xy).rg);
    "    coord.w = dot(e, vec2(0.5, 0.5));
    "  }
    "  return coord.zw;
    "}
    "vec2 AreaDiag(vec2 dist, vec2 e, float offset) {
    "  vec2 texcoord = vec2(SMAA_AREATEX_MAX_DISTANCE_DIAG, SMAA_AREATEX_MAX_DISTANCE_DIAG) * e + dist;
    "  texcoord = SMAA_AREATEX_PIXEL_SIZE * texcoord + 0.5 * SMAA_AREATEX_PIXEL_SIZE;
    "  texcoord.x += 0.5;
    "  texcoord.y += SMAA_AREATEX_SUBTEX_SIZE * offset;
    "  return texture2D(tArea, texcoord).ra;
    "}
    "vec2 CalculateDiagWeights(vec2 texcoord, vec2 e) {
    "  vec2 weights = vec2(0.0, 0.0);
    "  vec4 d; vec2 end;
    "  if (e.r > 0.0) {
    "    d.xz = SearchDiag1(texcoord, vec2(-1.0,  1.0), end);
    "    d.x += float(end.y > 0.9);
    "  } else
    "    d.xz = vec2(0.0, 0.0);
    "  d.yw = SearchDiag1(texcoord, vec2( 1.0, -1.0), end);
    "  if (d.x + d.y > 2.0) {
    "    vec4 coords = vec4(-d.x + 0.25, d.x, d.y, -d.y - 0.25) * uInvRes.xyxy + texcoord.xyxy;
    "    vec4 c;
    "    c.xy = texture2D(tEdges, coords.xy + uInvRes * vec2(-1.0, 0.0)).rg;
    "    c.zw = texture2D(tEdges, coords.zw + uInvRes * vec2( 1.0, 0.0)).rg;
    "    c.yxwz = DecodeDiagBilinearAccess4(c.xyzw);
    "    vec2 cc = vec2(2.0, 2.0) * c.xz + c.yw;
    "    if (d.z >= 0.9) cc.x = 0.0;
    "    if (d.w >= 0.9) cc.y = 0.0;
    "    weights += AreaDiag(d.xy, cc, 0.0);
    "  }
    "  d.xz = SearchDiag2(texcoord, vec2(-1.0, -1.0), end);
    "  if (texture2D(tEdges, texcoord + uInvRes * vec2(1.0, 0.0)).r > 0.0) {
    "    d.yw = SearchDiag2(texcoord, vec2( 1.0,  1.0), end);
    "    d.y += float(end.y > 0.9);
    "  } else
    "    d.yw = vec2(0.0, 0.0);
    "  if (d.x + d.y > 2.0) {
    "    vec4 coords = vec4(-d.x, -d.x, d.y, d.y) * uInvRes.xyxy + texcoord.xyxy;
    "    vec4 c;
    "    c.x  = texture2D(tEdges, coords.xy + uInvRes * vec2(-1.0,  0.0)).g;
    "    c.y  = texture2D(tEdges, coords.xy + uInvRes * vec2( 0.0, -1.0)).r;
    "    c.zw = texture2D(tEdges, coords.zw + uInvRes * vec2( 1.0,  0.0)).gr;
    "    vec2 cc = vec2(2.0, 2.0) * c.xz + c.yw;
    "    if (d.z >= 0.9) cc.x = 0.0;
    "    if (d.w >= 0.9) cc.y = 0.0;
    "    weights += AreaDiag(d.xy, cc, 0.0).gr;
    "  }
    "  return weights;
    "}
    "vec2 AreaLookup(vec2 dist, float e1, float e2, float offset) {
    "  vec2 texcoord = vec2(SMAA_AREATEX_MAX_DISTANCE, SMAA_AREATEX_MAX_DISTANCE) * rndv(4.0 * vec2(e1, e2)) + dist;
    "  texcoord = SMAA_AREATEX_PIXEL_SIZE * texcoord + 0.5 * SMAA_AREATEX_PIXEL_SIZE;
    "  texcoord.y = SMAA_AREATEX_SUBTEX_SIZE * offset + texcoord.y;
    "  return texture2D(tArea, texcoord).ra;
    "}
    "float SearchXLeft(vec2 texcoord, float end) {
    "  vec2 e = vec2(0.0, 1.0);
    "  while (texcoord.x > end && e.g > 0.8281 && e.r == 0.0) {
    "    e = texture2D(tEdges, texcoord).rg;
    "    texcoord += vec2(-2.0, 0.0) * uInvRes;
    "  }
    "  float offset = -(255.0 / 127.0) * SearchLength(e, 0.0) + 3.25;
    "  return uInvRes.x * offset + texcoord.x;
    "}
    "float SearchXRight(vec2 texcoord, float end) {
    "  vec2 e = vec2(0.0, 1.0);
    "  while (texcoord.x < end && e.g > 0.8281 && e.r == 0.0) {
    "    e = texture2D(tEdges, texcoord).rg;
    "    texcoord += vec2(2.0, 0.0) * uInvRes;
    "  }
    "  float offset = -(255.0 / 127.0) * SearchLength(e, 0.5) + 3.25;
    "  return -uInvRes.x * offset + texcoord.x;
    "}
    "float SearchYUp(vec2 texcoord, float end) {
    "  vec2 e = vec2(1.0, 0.0);
    "  while (texcoord.y > end && e.r > 0.8281 && e.g == 0.0) {
    "    e = texture2D(tEdges, texcoord).rg;
    "    texcoord += vec2(0.0, -2.0) * uInvRes;
    "  }
    "  float offset = -(255.0 / 127.0) * SearchLength(e.gr, 0.0) + 3.25;
    "  return uInvRes.y * offset + texcoord.y;
    "}
    "float SearchYDown(vec2 texcoord, float end) {
    "  vec2 e = vec2(1.0, 0.0);
    "  while (texcoord.y < end && e.r > 0.8281 && e.g == 0.0) {
    "    e = texture2D(tEdges, texcoord).rg;
    "    texcoord += vec2(0.0, 2.0) * uInvRes;
    "  }
    "  float offset = -(255.0 / 127.0) * SearchLength(e.gr, 0.5) + 3.25;
    "  return -uInvRes.y * offset + texcoord.y;
    "}
    "void main() {
    "  vec4 weights = vec4(0.0, 0.0, 0.0, 0.0);
    "  vec2 e = texture2D(tEdges, vUv).rg;
    "  if (e.g > 0.0) {
    "    weights.rg = CalculateDiagWeights(vUv, e);
    "    if (weights.r == -weights.g) {
    "      vec4 offset0 = uInvRes.xyxy * vec4(-0.25, -0.125,  1.25, -0.125) + vUv.xyxy;
    "      vec4 offset1 = uInvRes.xyxy * vec4(-0.125, -0.25, -0.125,  1.25) + vUv.xyxy;
    "      vec4 offset2 = uInvRes.xxyy * vec4(-2.0, 2.0, -2.0, 2.0) * float(SMAA_MAX_SEARCH_STEPS) + vec4(offset0.xz, offset1.yw);
    "      vec2 pixcoord = vUv * uWindowSize;
    "      vec2 d; vec3 coords;
    "      coords.x = SearchXLeft(offset0.xy, offset2.x);
    "      coords.y = offset1.y;
    "      d.x = coords.x;
    "      float e1 = texture2D(tEdges, coords.xy).r;
    "      coords.z = SearchXRight(offset0.zw, offset2.y);
    "      d.y = coords.z;
    "      d = abs(rndv(uWindowSize.xx * d - pixcoord.xx));
    "      vec2 sqrt_d = sqrt(d);
    "      float e2 = texture2D(tEdges, coords.zy + uInvRes * vec2(1.0, 0.0)).r;
    "      weights.rg = AreaLookup(sqrt_d, e1, e2, 0.0);
    "      coords.y = vUv.y;
    "      vec2 leftRight = step(d.xy, d.yx);
    "      vec2 rounding = (1.0 - SMAA_CORNER_ROUNDING_NORM) * leftRight;
    "      rounding /= leftRight.x + leftRight.y;
    "      vec2 factor = vec2(1.0, 1.0);
    "      factor.x -= rounding.x * texture2D(tEdges, coords.xy + uInvRes * vec2(0.0,  1.0)).r;
    "      factor.x -= rounding.y * texture2D(tEdges, coords.zy + uInvRes * vec2(1.0,  1.0)).r;
    "      factor.y -= rounding.x * texture2D(tEdges, coords.xy + uInvRes * vec2(0.0, -2.0)).r;
    "      factor.y -= rounding.y * texture2D(tEdges, coords.zy + uInvRes * vec2(1.0, -2.0)).r;
    "      weights.rg *= clamp(factor, 0.0, 1.0);
    "    } else
    "      e.r = 0.0;
    "  }
    "  if (e.r > 0.0) {
    "    vec4 offset0 = uInvRes.xyxy * vec4(-0.25, -0.125,  1.25, -0.125) + vUv.xyxy;
    "    vec4 offset1 = uInvRes.xyxy * vec4(-0.125, -0.25, -0.125,  1.25) + vUv.xyxy;
    "    vec4 offset2 = uInvRes.xxyy * vec4(-2.0, 2.0, -2.0, 2.0) * float(SMAA_MAX_SEARCH_STEPS) + vec4(offset0.xz, offset1.yw);
    "    vec2 pixcoord = vUv * uWindowSize;
    "    vec2 d; vec3 coords;
    "    coords.y = SearchYUp(offset1.xy, offset2.z);
    "    coords.x = offset0.x;
    "    d.x = coords.y;
    "    float e1 = texture2D(tEdges, coords.xy).g;
    "    coords.z = SearchYDown(offset1.zw, offset2.w);
    "    d.y = coords.z;
    "    d = abs(rndv(uWindowSize.yy * d - pixcoord.yy));
    "    vec2 sqrt_d = sqrt(d);
    "    float e2 = texture2D(tEdges, coords.xz + uInvRes * vec2(0.0, 1.0)).g;
    "    weights.ba = AreaLookup(sqrt_d, e1, e2, 0.0);
    "    coords.x = vUv.x;
    "    vec2 leftRight = step(d.xy, d.yx);
    "    vec2 rounding = (1.0 - SMAA_CORNER_ROUNDING_NORM) * leftRight;
    "    rounding /= leftRight.x + leftRight.y;
    "    vec2 factor = vec2(1.0, 1.0);
    "    factor.x -= rounding.x * texture2D(tEdges, coords.xy + uInvRes * vec2( 1.0,  0.0)).g;
    "    factor.x -= rounding.y * texture2D(tEdges, coords.xz + uInvRes * vec2( 1.0,  1.0)).g;
    "    factor.y -= rounding.x * texture2D(tEdges, coords.xy + uInvRes * vec2(-2.0,  0.0)).g;
    "    factor.y -= rounding.y * texture2D(tEdges, coords.xz + uInvRes * vec2(-2.0,  1.0)).g;
    "    weights.ba *= clamp(factor, 0.0, 1.0);
    "  }
    "  gl_FragData[0] = weights;
    "};

static const char* kAANeighborFS =
    "#version 120
    "varying vec2 vUv;
    "uniform sampler2D tDiffuse;
    "uniform sampler2D tBlend;
    "uniform vec2 uInvRes;
    "void main() {
    "  vec4 a;
    "  a.x = texture2D(tBlend, vUv + uInvRes * vec2(1.0, 0.0)).a;
    "  a.y = texture2D(tBlend, vUv + uInvRes * vec2(0.0, 1.0)).g;
    "  a.wz = texture2D(tBlend, vUv).xz;
    "  if (dot(a, vec4(1.0, 1.0, 1.0, 1.0)) < 1e-5) {
    "    gl_FragData[0] = texture2D(tDiffuse, vUv);
    "    return;
    "  }
    "  bool h = max(a.x, a.z) > max(a.y, a.w);
    "  vec4 blendingOffset = vec4(0.0, a.y, 0.0, a.w);
    "  vec2 blendingWeight = a.yw;
    "  if (h) blendingOffset = vec4(a.x, 0.0, a.z, 0.0);
    "  if (h) blendingWeight = a.xz;
    "  blendingWeight /= dot(blendingWeight, vec2(1.0, 1.0));
    "  vec4 blendingCoord = blendingOffset * vec4(uInvRes.xy, -uInvRes.xy) + vUv.xyxy;
    "  vec4 color = blendingWeight.x * texture2D(tDiffuse, blendingCoord.xy);
    "  color += blendingWeight.y * texture2D(tDiffuse, blendingCoord.zw);
    "  gl_FragData[0] = color;
    "};

#endif
// FXAA 3.11 (QUALITY-12) GLSL 100 port (NVIDIA), trimmed to the functional
// pieces. Resolution uniform = 1/screen size; GREEN_AS_LUMA is on.
static const char* kAAFXAAFS =
R"(#version 110
uniform sampler2D tDiffuse;
uniform vec2 resolution;
varying vec2 vUv;
#define FXAA_PC 1
#define FXAA_GLSL_100 1
#define FXAA_QUALITY_PRESET 12
#define FXAA_GREEN_AS_LUMA 1
#ifndef FXAA_PC_CONSOLE
    #define FXAA_PC_CONSOLE 0
#endif
#ifndef FXAA_GLSL_120
    #define FXAA_GLSL_120 0
#endif
#ifndef FXAA_GLSL_130
    #define FXAA_GLSL_130 0
#endif
#ifndef FXAA_HLSL_3
    #define FXAA_HLSL_3 0
#endif
#ifndef FXAA_HLSL_4
    #define FXAA_HLSL_4 0
#endif
#ifndef FXAA_HLSL_5
    #define FXAA_HLSL_5 0
#endif
#ifndef FXAA_GREEN_AS_LUMA
    #define FXAA_GREEN_AS_LUMA 0
#endif
#ifndef FXAA_EARLY_EXIT
    #define FXAA_EARLY_EXIT 1
#endif
#ifndef FXAA_DISCARD
    #define FXAA_DISCARD 0
#endif
#ifndef FXAA_FAST_PIXEL_OFFSET
    #define FXAA_FAST_PIXEL_OFFSET 0
#endif
#ifndef FXAA_GATHER4_ALPHA
    #define FXAA_GATHER4_ALPHA 0
#endif
#ifndef FXAA_QUALITY_PRESET
    #define FXAA_QUALITY_PRESET 12
#endif
#if (FXAA_QUALITY_PRESET == 12)
    #define FXAA_QUALITY_PS 5
    #define FXAA_QUALITY_P0 1.0
    #define FXAA_QUALITY_P1 1.5
    #define FXAA_QUALITY_P2 2.0
    #define FXAA_QUALITY_P3 4.0
    #define FXAA_QUALITY_P4 12.0
#endif
#if (FXAA_GLSL_100 == 1) || (FXAA_GLSL_120 == 1) || (FXAA_GLSL_130 == 1)
    #define FxaaBool bool
    #define FxaaDiscard discard
    #define FxaaFloat float
    #define FxaaFloat2 vec2
    #define FxaaFloat3 vec3
    #define FxaaFloat4 vec4
    #define FxaaHalf float
    #define FxaaHalf2 vec2
    #define FxaaHalf3 vec3
    #define FxaaHalf4 vec4
    #define FxaaSat(x) clamp(x, 0.0, 1.0)
    #define FxaaTex sampler2D
#endif
#if (FXAA_GLSL_100 == 1)
  #define FxaaTexTop(t, p) texture2D(t, p, 0.0)
  #define FxaaTexOff(t, p, o, r) texture2D(t, p + (o * r), 0.0)
#endif
#if (FXAA_GLSL_120 == 1)
    #define FxaaTexTop(t, p) texture2DLod(t, p, 0.0)
    #if (FXAA_FAST_PIXEL_OFFSET == 1)
        #define FxaaTexOff(t, p, o, r) texture2DLodOffset(t, p, 0.0, o)
    #else
        #define FxaaTexOff(t, p, o, r) texture2DLod(t, p + (o * r), 0.0)
    #endif
#endif
#if (FXAA_GREEN_AS_LUMA == 0)
    FxaaFloat FxaaLuma(FxaaFloat4 rgba) { return rgba.w; }
#else
    FxaaFloat FxaaLuma(FxaaFloat4 rgba) { return rgba.y; }
#endif
FxaaFloat4 FxaaPixelShader(
    FxaaFloat2 pos,
    FxaaFloat4 fxaaConsolePosPos,
    FxaaTex tex,
    FxaaTex fxaaConsole360TexExpBiasNegOne,
    FxaaTex fxaaConsole360TexExpBiasNegTwo,
    FxaaFloat2 fxaaQualityRcpFrame,
    FxaaFloat4 fxaaConsoleRcpFrameOpt,
    FxaaFloat4 fxaaConsoleRcpFrameOpt2,
    FxaaFloat4 fxaaConsole360RcpFrameOpt2,
    FxaaFloat fxaaQualitySubpix,
    FxaaFloat fxaaQualityEdgeThreshold,
    FxaaFloat fxaaQualityEdgeThresholdMin,
    FxaaFloat fxaaConsoleEdgeSharpness,
    FxaaFloat fxaaConsoleEdgeThreshold,
    FxaaFloat fxaaConsoleEdgeThresholdMin,
    FxaaFloat4 fxaaConsole360ConstDir
) {
    FxaaFloat2 posM;
    posM.x = pos.x;
    posM.y = pos.y;
    FxaaFloat4 rgbyM = FxaaTexTop(tex, posM);
    #if (FXAA_GREEN_AS_LUMA == 0)
        #define lumaM rgbyM.w
    #else
        #define lumaM rgbyM.y
    #endif
    #if (FXAA_GLSL_100 == 1)
      FxaaFloat lumaS = FxaaLuma(FxaaTexOff(tex, posM, FxaaFloat2( 0.0, 1.0), fxaaQualityRcpFrame.xy));
      FxaaFloat lumaE = FxaaLuma(FxaaTexOff(tex, posM, FxaaFloat2( 1.0, 0.0), fxaaQualityRcpFrame.xy));
      FxaaFloat lumaN = FxaaLuma(FxaaTexOff(tex, posM, FxaaFloat2( 0.0,-1.0), fxaaQualityRcpFrame.xy));
      FxaaFloat lumaW = FxaaLuma(FxaaTexOff(tex, posM, FxaaFloat2(-1.0, 0.0), fxaaQualityRcpFrame.xy));
    #else
      FxaaFloat lumaS = FxaaLuma(FxaaTexOff(tex, posM, FxaaInt2( 0, 1), fxaaQualityRcpFrame.xy));
      FxaaFloat lumaE = FxaaLuma(FxaaTexOff(tex, posM, FxaaInt2( 1, 0), fxaaQualityRcpFrame.xy));
      FxaaFloat lumaN = FxaaLuma(FxaaTexOff(tex, posM, FxaaInt2( 0,-1), fxaaQualityRcpFrame.xy));
      FxaaFloat lumaW = FxaaLuma(FxaaTexOff(tex, posM, FxaaInt2(-1, 0), fxaaQualityRcpFrame.xy));
    #endif
    FxaaFloat maxSM = max(lumaS, lumaM);
    FxaaFloat minSM = min(lumaS, lumaM);
    FxaaFloat maxESM = max(lumaE, maxSM);
    FxaaFloat minESM = min(lumaE, minSM);
    FxaaFloat maxWN = max(lumaN, lumaW);
    FxaaFloat minWN = min(lumaN, lumaW);
    FxaaFloat rangeMax = max(maxWN, maxESM);
    FxaaFloat rangeMin = min(minWN, minESM);
    FxaaFloat rangeMaxScaled = rangeMax * fxaaQualityEdgeThreshold;
    FxaaFloat range = rangeMax - rangeMin;
    FxaaFloat rangeMaxClamped = max(fxaaQualityEdgeThresholdMin, rangeMaxScaled);
    FxaaBool earlyExit = range < rangeMaxClamped;
    if(earlyExit)
        return rgbyM;
    FxaaFloat lumaNW = FxaaLuma(FxaaTexOff(tex, posM, FxaaFloat2(-1.0,-1.0), fxaaQualityRcpFrame.xy));
    FxaaFloat lumaSE = FxaaLuma(FxaaTexOff(tex, posM, FxaaFloat2( 1.0, 1.0), fxaaQualityRcpFrame.xy));
    FxaaFloat lumaNE = FxaaLuma(FxaaTexOff(tex, posM, FxaaFloat2( 1.0,-1.0), fxaaQualityRcpFrame.xy));
    FxaaFloat lumaSW = FxaaLuma(FxaaTexOff(tex, posM, FxaaFloat2(-1.0, 1.0), fxaaQualityRcpFrame.xy));
    FxaaFloat lumaNS = lumaN + lumaS;
    FxaaFloat lumaWE = lumaW + lumaE;
    FxaaFloat subpixRcpRange = 1.0/range;
    FxaaFloat subpixNSWE = lumaNS + lumaWE;
    FxaaFloat edgeHorz1 = (-2.0 * lumaM) + lumaNS;
    FxaaFloat edgeVert1 = (-2.0 * lumaM) + lumaWE;
    FxaaFloat lumaNESE = lumaNE + lumaSE;
    FxaaFloat lumaNWNE = lumaNW + lumaNE;
    FxaaFloat edgeHorz2 = (-2.0 * lumaE) + lumaNESE;
    FxaaFloat edgeVert2 = (-2.0 * lumaN) + lumaNWNE;
    FxaaFloat lumaNWSW = lumaNW + lumaSW;
    FxaaFloat lumaSWSE = lumaSW + lumaSE;
    FxaaFloat edgeHorz4 = (abs(edgeHorz1) * 2.0) + abs(edgeHorz2);
    FxaaFloat edgeVert4 = (abs(edgeVert1) * 2.0) + abs(edgeVert2);
    FxaaFloat edgeHorz3 = (-2.0 * lumaW) + lumaNWSW;
    FxaaFloat edgeVert3 = (-2.0 * lumaS) + lumaSWSE;
    FxaaFloat edgeHorz = abs(edgeHorz3) + edgeHorz4;
    FxaaFloat edgeVert = abs(edgeVert3) + edgeVert4;
    FxaaFloat subpixNWSWNESE = lumaNWSW + lumaNESE;
    FxaaFloat lengthSign = fxaaQualityRcpFrame.x;
    FxaaBool horzSpan = edgeHorz >= edgeVert;
    FxaaFloat subpixA = subpixNSWE * 2.0 + subpixNWSWNESE;
    if(!horzSpan) lumaN = lumaW;
    if(!horzSpan) lumaS = lumaE;
    if(horzSpan) lengthSign = fxaaQualityRcpFrame.y;
    FxaaFloat subpixB = (subpixA * (1.0/12.0)) - lumaM;
    FxaaFloat gradientN = lumaN - lumaM;
    FxaaFloat gradientS = lumaS - lumaM;
    FxaaFloat lumaNN = lumaN + lumaM;
    FxaaFloat lumaSS = lumaS + lumaM;
    FxaaBool pairN = abs(gradientN) >= abs(gradientS);
    FxaaFloat gradient = max(abs(gradientN), abs(gradientS));
    if(pairN) lengthSign = -lengthSign;
    FxaaFloat subpixC = FxaaSat(abs(subpixB) * subpixRcpRange);
    FxaaFloat2 posB;
    posB.x = posM.x;
    posB.y = posM.y;
    FxaaFloat2 offNP;
    offNP.x = (!horzSpan) ? 0.0 : fxaaQualityRcpFrame.x;
    offNP.y = ( horzSpan) ? 0.0 : fxaaQualityRcpFrame.y;
    if(!horzSpan) posB.x += lengthSign * 0.5;
    if( horzSpan) posB.y += lengthSign * 0.5;
    FxaaFloat2 posN;
    posN.x = posB.x - offNP.x * FXAA_QUALITY_P0;
    posN.y = posB.y - offNP.y * FXAA_QUALITY_P0;
    FxaaFloat2 posP;
    posP.x = posB.x + offNP.x * FXAA_QUALITY_P0;
    posP.y = posB.y + offNP.y * FXAA_QUALITY_P0;
    FxaaFloat subpixD = ((-2.0)*subpixC) + 3.0;
    FxaaFloat lumaEndN = FxaaLuma(FxaaTexTop(tex, posN));
    FxaaFloat subpixE = subpixC * subpixC;
    FxaaFloat lumaEndP = FxaaLuma(FxaaTexTop(tex, posP));
    if(!pairN) lumaNN = lumaSS;
    FxaaFloat gradientScaled = gradient * 1.0/4.0;
    FxaaFloat lumaMM = lumaM - lumaNN * 0.5;
    FxaaFloat subpixF = subpixD * subpixE;
    FxaaBool lumaMLTZero = lumaMM < 0.0;
    lumaEndN -= lumaNN * 0.5;
    lumaEndP -= lumaNN * 0.5;
    FxaaBool doneN = abs(lumaEndN) >= gradientScaled;
    FxaaBool doneP = abs(lumaEndP) >= gradientScaled;
    if(!doneN) posN.x -= offNP.x * FXAA_QUALITY_P1;
    if(!doneN) posN.y -= offNP.y * FXAA_QUALITY_P1;
    FxaaBool doneNP = (!doneN) || (!doneP);
    if(!doneP) posP.x += offNP.x * FXAA_QUALITY_P1;
    if(!doneP) posP.y += offNP.y * FXAA_QUALITY_P1;
    if(doneNP) {
        if(!doneN) lumaEndN = FxaaLuma(FxaaTexTop(tex, posN.xy));
        if(!doneP) lumaEndP = FxaaLuma(FxaaTexTop(tex, posP.xy));
        if(!doneN) lumaEndN = lumaEndN - lumaNN * 0.5;
        if(!doneP) lumaEndP = lumaEndP - lumaNN * 0.5;
        doneN = abs(lumaEndN) >= gradientScaled;
        doneP = abs(lumaEndP) >= gradientScaled;
        if(!doneN) posN.x -= offNP.x * FXAA_QUALITY_P2;
        if(!doneN) posN.y -= offNP.y * FXAA_QUALITY_P2;
        doneNP = (!doneN) || (!doneP);
        if(!doneP) posP.x += offNP.x * FXAA_QUALITY_P2;
        if(!doneP) posP.y += offNP.y * FXAA_QUALITY_P2;
        if(doneNP) {
            if(!doneN) lumaEndN = FxaaLuma(FxaaTexTop(tex, posN.xy));
            if(!doneP) lumaEndP = FxaaLuma(FxaaTexTop(tex, posP.xy));
            if(!doneN) lumaEndN = lumaEndN - lumaNN * 0.5;
            if(!doneP) lumaEndP = lumaEndP - lumaNN * 0.5;
            doneN = abs(lumaEndN) >= gradientScaled;
            doneP = abs(lumaEndP) >= gradientScaled;
            if(!doneN) posN.x -= offNP.x * FXAA_QUALITY_P3;
            if(!doneN) posN.y -= offNP.y * FXAA_QUALITY_P3;
            doneNP = (!doneN) || (!doneP);
            if(!doneP) posP.x += offNP.x * FXAA_QUALITY_P3;
            if(!doneP) posP.y += offNP.y * FXAA_QUALITY_P3;
            if(doneNP) {
                if(!doneN) lumaEndN = FxaaLuma(FxaaTexTop(tex, posN.xy));
                if(!doneP) lumaEndP = FxaaLuma(FxaaTexTop(tex, posP.xy));
                if(!doneN) lumaEndN = lumaEndN - lumaNN * 0.5;
                if(!doneP) lumaEndP = lumaEndP - lumaNN * 0.5;
                doneN = abs(lumaEndN) >= gradientScaled;
                doneP = abs(lumaEndP) >= gradientScaled;
                if(!doneN) posN.x -= offNP.x * FXAA_QUALITY_P4;
                if(!doneN) posN.y -= offNP.y * FXAA_QUALITY_P4;
                doneNP = (!doneN) || (!doneP);
                if(!doneP) posP.x += offNP.x * FXAA_QUALITY_P4;
                if(!doneP) posP.y += offNP.y * FXAA_QUALITY_P4;
            }
        }
    }
    FxaaFloat dstN = posM.x - posN.x;
    FxaaFloat dstP = posP.x - posM.x;
    if(!horzSpan) dstN = posM.y - posN.y;
    if(!horzSpan) dstP = posP.y - posM.y;
    FxaaBool goodSpanN = (lumaEndN < 0.0) != lumaMLTZero;
    FxaaFloat spanLength = (dstP + dstN);
    FxaaBool goodSpanP = (lumaEndP < 0.0) != lumaMLTZero;
    FxaaFloat spanLengthRcp = 1.0/spanLength;
    FxaaBool directionN = dstN < dstP;
    FxaaFloat dst = min(dstN, dstP);
    FxaaBool goodSpan = directionN ? goodSpanN : goodSpanP;
    FxaaFloat subpixG = subpixF * subpixF;
    FxaaFloat pixelOffset = (dst * (-spanLengthRcp)) + 0.5;
    FxaaFloat subpixH = subpixG * fxaaQualitySubpix;
    FxaaFloat pixelOffsetGood = goodSpan ? pixelOffset : 0.0;
    FxaaFloat pixelOffsetSubpix = max(pixelOffsetGood, subpixH);
    if(!horzSpan) posM.x += pixelOffsetSubpix * lengthSign;
    if( horzSpan) posM.y += pixelOffsetSubpix * lengthSign;
    return FxaaFloat4(FxaaTexTop(tex, posM).xyz, lumaM);
}
void main() {
  gl_FragData[0] = FxaaPixelShader(
    vUv,
    vec4(0.0),
    tDiffuse,
    tDiffuse,
    tDiffuse,
    resolution,
    vec4(0.0),
    vec4(0.0),
    vec4(0.0),
    0.75,
    0.166,
    0.0833,
    0.0,
    0.0,
    0.0,
    vec4(0.0)
  );
  gl_FragData[0].a = texture2D(tDiffuse, vUv).a;
}
)";

// XAA (Xraphics Anti-Aliasing) v3 — coverage-aware screen-space reconstruction
// with subpixel edge positioning. Single pass at the internal raster
// resolution. Pipeline per fragment:
//   cheap 3x3 edge analysis -> dominant edge direction -> normal profile
//   p[-2..+2] -> subpixel edge position (midpoint crossing) -> geometric
//   coverage approximation -> directional/coverage reconstruction.
// The "coverage" and "edge position" here are APPROXIMATIONS derived from the
// single-sampled image only -- no MSAA sample data is involved anywhere.
// Cheap pixels exit after 9 taps; edge pixels take 11 taps (the tangential
// pair is reused from the 3x3). GLSL 1.20 / Intel HD 5500 compatible.
static const char* kAAXAAFS = R"(
#version 120
varying vec2 vUv;
uniform sampler2D tDiffuse;
uniform vec2 uInvRes;   // 1/width, 1/height
uniform int  uDebug;    // 0=normal 1=edge strength 2=direction 3=coverage 4=classification 5=change amount
uniform int  uCovAlpha; // 1 when tDiffuse alpha carries real geometry coverage (xraphics supersample path)

float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }

void main() {
  vec2 uv = vUv;
  vec2 ox = vec2(uInvRes.x, 0.0);
  vec2 oy = vec2(0.0, uInvRes.y);

  // ---- 3x3 neighbourhood (9 taps, vec4: rgb + xraphics coverage alpha) ----
  vec4 sM  = texture2D(tDiffuse, uv);
  vec4 sN  = texture2D(tDiffuse, uv - oy);
  vec4 sS  = texture2D(tDiffuse, uv + oy);
  vec4 sW  = texture2D(tDiffuse, uv - ox);
  vec4 sE  = texture2D(tDiffuse, uv + ox);
  vec4 sNW = texture2D(tDiffuse, uv - oy - ox);
  vec4 sNE = texture2D(tDiffuse, uv - oy + ox);
  vec4 sSW = texture2D(tDiffuse, uv + oy - ox);
  vec4 sSE = texture2D(tDiffuse, uv + oy + ox);
  vec3 cM = sM.rgb; vec3 cN = sN.rgb; vec3 cS = sS.rgb; vec3 cW = sW.rgb;
  vec3 cE = sE.rgb; vec3 cNW = sNW.rgb; vec3 cNE = sNE.rgb; vec3 cSW = sSW.rgb;
  vec3 cSE = sSE.rgb;

  float lM  = luma(cM);
  float lN  = luma(cN);  float lS  = luma(cS);
  float lW  = luma(cW);  float lE  = luma(cE);
  float lNW = luma(cNW); float lNE = luma(cNE);
  float lSW = luma(cSW); float lSE = luma(cSE);

  // ---- edge-tangent responses on 4 axes (isotropic) ----
  // rE0..rE3 = contrast ALONG the edge-run direction:
  //   dir0: edge runs along X    (contrast across Y)
  //   dir1: edge runs along Y    (contrast across X)
  //   dir2: edge runs along NW-SE (contrast across NE-SW)
  //   dir3: edge runs along NE-SW (contrast across NW-SE)
  float rE0 = abs(lN - lS);
  float rE1 = abs(lW - lE);
  float rE2 = abs(lNE - lSW);
  float rE3 = abs(lNW - lSE);

  float edgeStrength = max(max(rE0, rE1), max(rE2, rE3));
  float lMin = min(lM, min(min(lN, lS), min(lW, lE)));
  float lMax = max(lM, max(max(lN, lS), max(lW, lE)));
  float localRange = lMax - lMin;

  // class ids: 0=NON_EDGE 1=NORMAL_EDGE 2=STRONG_EDGE 3=SUBPIXEL_LINE
  //            4=CORNER 5=HIGH_FREQUENCY
  int   cls = 0;
  int   dir = 0;
  float cov = 0.0;
  bool  reliable = false;
  vec3  outRGB = cM;
  float dbgGeoCov = 0.0;   // coverage from subpixel edge position (v3)
  bool  dbgGeoOK  = false; // subpixel position trustworthy
  float outTag = 0.0;      // edge tag for the upscale pass (0 = not an edge)

  const float THRESHOLD = 0.03;
  // When the input carries real geometry coverage (supersampled XAA input),
  // only partial-coverage pixels (geometry silhouettes) are geometric edges:
  // interior all-covered pixels are shading, NOT edges — return them untouched
  // and keep the glossy/high-frequency shading detail intact.
  if (uCovAlpha != 0 && sM.a > 0.997) {
    gl_FragData[0] = vec4(cM, 1.0);
    return;
  }
  // Early-out: flat OR low relative contrast -> passthrough.
  // (Formerly '&&', which never fired: in a perfectly flat area both sides are
  // zero and '0 < 0' is false, so every flat pixel fell through to full
  // reconstruction and ended up misclassified as HIGH_FREQUENCY.)
  bool maybeEdge = !(edgeStrength < THRESHOLD || edgeStrength < localRange * 0.12);

  if (maybeEdge) {
    // dominant + second-dominant edge-run direction
    float r1 = rE0; dir = 0;
    if (rE1 > r1) { r1 = rE1; dir = 1; }
    if (rE2 > r1) { r1 = rE2; dir = 2; }
    if (rE3 > r1) { r1 = rE3; dir = 3; }
    float r2nd;
    if (dir == 0) r2nd = max(rE1, max(rE2, rE3));
    else if (dir == 1) r2nd = max(rE0, max(rE2, rE3));
    else if (dir == 2) r2nd = max(rE0, max(rE1, rE3));
    else r2nd = max(rE0, max(rE1, rE2));

    // texel offset along the NORMAL (perpendicular to the edge run)
    vec2 noff = (dir == 0) ? oy : (dir == 1) ? ox : (dir == 2) ? (ox - oy) : (ox + oy);

    // ring-2 samples along the normal (2 extra taps)
    vec3 cM2c = texture2D(tDiffuse, uv - 2.0 * noff).rgb;
    vec3 cP2c = texture2D(tDiffuse, uv + 2.0 * noff).rgb;

    // ring-1 normal pair and tangent pair (reused from the 3x3 set)
    vec3  cM1c = (dir == 0) ? cN : (dir == 1) ? cW : (dir == 2) ? cSW : cNW;
    vec3  cP1c = (dir == 0) ? cS : (dir == 1) ? cE : (dir == 2) ? cNE : cSE;
    float t1 = (dir == 0) ? lW : (dir == 1) ? lN : (dir == 2) ? lNW : lNE;
    float t2 = (dir == 0) ? lE : (dir == 1) ? lS : (dir == 2) ? lSE : lSW;

    // ---- two stable side colors ----
    vec3  cA = (cP1c + cP2c) * 0.5;
    vec3  cB = (cM1c + cM2c) * 0.5;
    float lA = luma(cA);
    float lB = luma(cB);

    // ---- monotonicity of the normal profile p[-2..+2] ----
    float p_m2 = luma(cM2c);
    float p_m1 = luma(cM1c);
    float p_p1 = luma(cP1c);
    float p_p2 = luma(cP2c);
    float sideSign = (lA >= lB) ? 1.0 : -1.0;
    const float MONO_EPS = 0.02;
    float viol = 0.0;
    if ((p_m1 - p_m2) * sideSign < -MONO_EPS) viol += 1.0;
    if ((lM   - p_m1) * sideSign < -MONO_EPS) viol += 1.0;
    if ((p_p1 - lM  ) * sideSign < -MONO_EPS) viol += 1.0;
    if ((p_p2 - p_p1) * sideSign < -MONO_EPS) viol += 1.0;

    // ---- coverage approximation from luma (v2 proxy, epsilon-guarded) ----
    float span = lA - lB;
    reliable = abs(span) > 0.02;
    if (reliable) cov = clamp((lM - lB) / span, 0.0, 1.0);

    // ---- v4: xraphics-provided geometric coverage (alpha channel) wins ----
    // The mesh raster was supersampled 2x and box-merged on the CPU; alpha
    // carries the real object-coverage fraction. When the centre pixel's
    // coverage is partial, it is a geometry edge pixel and the renderer's
    // coverage is more trustworthy than any luma proxy: use it directly.
    bool covFromXR = (sM.a > 0.003) && (sM.a < 0.997);
    if (covFromXR) { cov = sM.a; reliable = true; viol = 0.0; }
    // object-object edges (no sky neighbor) keep original colour to preserve
    // shading gloss; only sky-adjacent partial-coverage pixels need mixing.
    bool hasBgNeighbor = (sN.a < 0.003) || (sS.a < 0.003) || (sW.a < 0.003) || (sE.a < 0.003) ||
                         (sNW.a < 0.003) || (sNE.a < 0.003) || (sSW.a < 0.003) || (sSE.a < 0.003);

    // ---- subpixel edge position (v3) ----
    // Find where the normal profile crosses the midpoint level between the two
    // side colors. The crossing position (in texel units, 0 = pixel centre,
    // positive toward cA) is a geometric coverage clue that pure color ratios
    // cannot give. Guarded: profile must be monotone and span must exist.
    float midL = 0.5 * (lA + lB);
    float edgePos = 0.0;
    bool  foundCross = false;
    {
      float q0 = p_m2; float q1 = p_m1; float s0 = -2.0;
      if (!foundCross && (midL - q0) * (midL - q1) <= 0.0 && abs(q1 - q0) > 1e-4) { edgePos = s0 + (midL - q0) / (q1 - q0); foundCross = true; }
      q0 = p_m1; q1 = lM; s0 = -1.0;
      if (!foundCross && (midL - q0) * (midL - q1) <= 0.0 && abs(q1 - q0) > 1e-4) { edgePos = s0 + (midL - q0) / (q1 - q0); foundCross = true; }
      q0 = lM; q1 = p_p1; s0 = 0.0;
      if (!foundCross && (midL - q0) * (midL - q1) <= 0.0 && abs(q1 - q0) > 1e-4) { edgePos = s0 + (midL - q0) / (q1 - q0); foundCross = true; }
      q0 = p_p1; q1 = p_p2; s0 = 1.0;
      if (!foundCross && (midL - q0) * (midL - q1) <= 0.0 && abs(q1 - q0) > 1e-4) { edgePos = s0 + (midL - q0) / (q1 - q0); foundCross = true; }
    }
    bool posOK = foundCross && reliable && viol < 1.0 && edgePos > -1.75 && edgePos < 1.75;
    // Pixel occupies [-0.5,+0.5] along the normal; an edge at position 'edgePos'
    // (toward the cA side) leaves (0.5 - edgePos) of the pixel on the cA side.
    float covGeo = cov;
    if (posOK) covGeo = clamp(0.5 - edgePos, 0.0, 1.0);
    dbgGeoCov = covGeo; dbgGeoOK = posOK;

    // ---- second-axis (3-point) profile for corner vs staircase decision ----
    // A true corner has BOTH edges crossing near the pixel centre; a diagonal
    // staircase step has its secondary response crossing far off-centre.
    vec3  cP1b = (dir == 0) ? cS : (dir == 1) ? cE : (dir == 2) ? cNE : cSE;
    vec3  cM1b = (dir == 0) ? cN : (dir == 1) ? cW : (dir == 2) ? cSW : cNW;
    float lA2 = luma(cP1b);
    float lB2 = luma(cM1b);
    float span2 = lA2 - lB2;
    float cov2 = 0.5;
    float pos2 = 0.0;
    bool  found2 = false;
    if (abs(span2) > 0.02) {
      cov2 = clamp((lM - lB2) / span2, 0.0, 1.0);
      float mid2 = 0.5 * (lA2 + lB2);
      float d0 = lM - lB2;             // segment [B2 -> M]
      float d1 = lA2 - lM;             // segment [M -> A2]
      if ((mid2 - lB2) * (mid2 - lM) <= 0.0 && abs(d0) > 1e-4) { pos2 = -1.0 + (mid2 - lB2) / d0; found2 = true; }
      else if ((mid2 - lM) * (mid2 - lA2) <= 0.0 && abs(d1) > 1e-4) { pos2 = (mid2 - lM) / d1; found2 = true; }
    }
    bool pos2OK = found2 && pos2 > -1.25 && pos2 < 1.25;

    // ---- classification ----
    bool isLine = (abs(lA - lB) < 0.05) &&
                  (abs(lM - lA) > 0.08) &&
                  (abs(t1 - lM) < 0.06) && (abs(t2 - lM) < 0.06);
    // CORNER needs: both responses strong in absolute terms, comparable ratio,
    // AND both edges actually crossing near the pixel centre (otherwise a
    // diagonal staircase step would be misread as a corner).
    bool isCorner = (r2nd > r1 * 0.55) && (r2nd > 0.06) && (r1 > 0.10) &&
                    posOK && pos2OK;
    if (isLine)            cls = 3;
    else if (isCorner)     cls = 4;
    else if (viol >= 2.0 || !reliable) cls = 5;
    else if (edgeStrength > 0.25)      cls = 2;
    else                   cls = 1;

    // ---- reconstruction ----
    if (covFromXR && hasBgNeighbor) {
      // xraphics coverage path: cM is the pure object color (average of covered
      // subpixels); the correct reconstruction is  out = mix(bg, cM, cov).
      // Estimate the background side from the ring-1 neighbour whose alpha is
      // lowest (coverage 0 there means its rgb is the sky/background).
      vec3 bg = cN.rgb;
      float aMin = sN.a;
      if (sS.a < aMin) { bg = cS.rgb; aMin = sS.a; }
      if (sW.a < aMin) { bg = cW.rgb; aMin = sW.a; }
      if (sE.a < aMin) { bg = cE.rgb; aMin = sE.a; }
      // Detect a same-color edge line on the plus side: when the pixel itself
      // and the adjacent cell in the run direction share bg-coverage, blend
      // toward the background color more softly (reduces hard 1px dark seam).
      outRGB = mix(bg, cM, sM.a);
    } else if (covFromXR) {
      // object-internal or object-object edge: leave the raster color alone;
      // any per-pixel blending here is what washes out the shading/gloss.
      // Only if an OTHER object is directly adjacent along the run axis
      // (different coverages collide) do we do a tiny 1-tap settle to avoid
      // leaving a dark seam line on contact borders.
      outRGB = cM;
    } else {
      // Priority: subpixel edge position > luma proxy.
      vec3 recon = mix(cB, cA, posOK ? covGeo : cov);
      if (cls == 1) {
        outRGB = mix(cM, recon, 0.5);
      } else if (cls == 2) {
        outRGB = mix(cM, recon, 0.75);
      } else if (cls == 3) {
        // subpixel line: keep the centre pixel; only a small energy compensation
        // so the line neither thickens nor vanishes.
        float conf = clamp(abs(lM - lA) * 2.0, 0.0, 1.0);
        outRGB = mix(cM, (cA + cB) * 0.5, 0.35 * (1.0 - conf));
      } else if (cls == 4) {
        // corner: two-axis coverage using each axis' own edge position.
        float covG2 = pos2OK ? clamp(0.5 - pos2, 0.0, 1.0) : cov2;
        vec3 recon2 = mix(cM1b, cP1b, covG2);
        outRGB = mix(cM, (recon + recon2) * 0.5, 0.5);
    } else {
      // high-frequency / unreliable profile: constrained symmetric mix.
      outRGB = mix(cM, (cA + cB) * 0.5, 0.25);
    }

    // Tag channel for the upscale pass: 128 + dir*32 + posIdx for
    // reconstructable edge pixels, else 0 (flat = the final pass keeps the
    // NEAREST texel unchanged; no blur, no powder).
    // posIdx packs the edge position (pass-3 space: 0..31 = -1..+1 cell units).
    if ((cls == 1 || cls == 2 || cls == 4) && (posOK || covFromXR)) {
      float posUse = posOK ? (0.5 - covGeo) : (0.5 - sM.a);
      float pIdx = floor((posUse + 1.0) * 15.5 + 0.5);
      pIdx = clamp(pIdx, 0.0, 31.0);
      outTag = (128.0 + dir * 32.0 + pIdx) / 255.0;
    }
  }
  }

  // ---- debug views ----
  if (uDebug == 1) {
    gl_FragData[0] = vec4(vec3(clamp(edgeStrength, 0.0, 1.0)), 1.0);
    return;
  }
  if (uDebug == 2) {
    vec3 dc = (dir == 0) ? vec3(1.0, 0.0, 0.0) :
              (dir == 1) ? vec3(0.0, 1.0, 0.0) :
              (dir == 2) ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 1.0, 0.0);
    gl_FragData[0] = vec4(dc * clamp(edgeStrength * 3.0, 0.0, 1.0), 1.0);
    return;
  }
  if (uDebug == 3) {
    // R = v2 luma coverage proxy, G = v3 edge-position geometric coverage,
    // B = xraphics coverage from supersampled raster (alpha channel).
    float xrCov = (sM.a > 0.003 && sM.a < 0.997) ? sM.a : 0.0;
    vec3 cc = vec3(cov, dbgGeoOK ? dbgGeoCov : 0.0, xrCov);
    gl_FragData[0] = vec4(cc, 1.0);
    return;
  }
  if (uDebug == 4) {
    vec3 cl = (cls == 1) ? vec3(0.0, 1.0, 0.0) :
              (cls == 2) ? vec3(1.0, 0.0, 0.0) :
              (cls == 3) ? vec3(0.0, 1.0, 1.0) :
              (cls == 4) ? vec3(1.0, 0.0, 1.0) :
              (cls == 5) ? vec3(1.0, 1.0, 0.0) : vec3(0.0, 0.0, 0.0);
    gl_FragData[0] = vec4(cl, 1.0);
    return;
  }
  if (uDebug == 5) {
    gl_FragData[0] = vec4(clamp(abs(outRGB - cM) * 4.0, 0.0, 1.0), 1.0);
    return;
  }
  gl_FragData[0] = vec4(outRGB, outTag);
}
)";


} // namespace

// ---------------------------------------------------------------------------
// AA member implementations
// ---------------------------------------------------------------------------

void OpenGLBackend::LoadAAFunctions() {
    HMODULE gl = GetModuleHandleA("opengl32.dll");
#define AALOAD(member, type) \
    do { aa_.member = (type)wglGetProcAddress(#member); \
         if (!aa_.member && gl) aa_.member = (type)GetProcAddress(gl, #member); } while (0)
    AALOAD(glGenFramebuffers, AAResources::PFNGLGENFRAMEBUFFERSPROC_LOCAL);
    AALOAD(glBindFramebuffer, AAResources::PFNGLBINDFRAMEBUFFERPROC_LOCAL);
    AALOAD(glDeleteFramebuffers, AAResources::PFNGLDELETEFRAMEBUFFERSPROC_LOCAL);
    AALOAD(glFramebufferRenderbuffer, AAResources::PFNGLFRAMEBUFFERRENDERBUFFERPROC_LOCAL);
    AALOAD(glFramebufferTexture2D, AAResources::PFNGLFRAMEBUFFERTEXTURE2DPROC_LOCAL);
    AALOAD(glCheckFramebufferStatus, AAResources::PFNGLCHECKFRAMEBUFFERSTATUSPROC_LOCAL);
    AALOAD(glGenRenderbuffers, AAResources::PFNGLGENRENDERBUFFERSPROC_LOCAL);
    AALOAD(glBindRenderbuffer, AAResources::PFNGLBINDRENDERBUFFERPROC_LOCAL);
    AALOAD(glRenderbufferStorage, AAResources::PFNGLRENDERBUFFERSTORAGEPROC_LOCAL);
    AALOAD(glRenderbufferStorageMultisample, AAResources::PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC_LOCAL);
    AALOAD(glDeleteRenderbuffers, AAResources::PFNGLDELETERENDERBUFFERSPROC_LOCAL);
    AALOAD(glBlitFramebuffer, AAResources::PFNGLBLITFRAMEBUFFERPROC_LOCAL);
    AALOAD(glActiveTexture, AAResources::PFNGLACTIVETEXTUREPROC_LOCAL);
    AALOAD(glCreateShader, AAResources::PFNGLCREATESHADERPROC_LOCAL);
    AALOAD(glShaderSource, AAResources::PFNGLSHADERSOURCEPROC_LOCAL);
    AALOAD(glCompileShader, AAResources::PFNGLCOMPILESHADERPROC_LOCAL);
    AALOAD(glGetShaderiv, AAResources::PFNGLGETSHADERIVPROC_LOCAL);
    AALOAD(glGetShaderInfoLog, AAResources::PFNGLGETSHADERINFOLOGPROC_LOCAL);
    AALOAD(glDeleteShader, AAResources::PFNGLDELETESHADERPROC_LOCAL);
    AALOAD(glCreateProgram, AAResources::PFNGLCREATEPROGRAMPROC_LOCAL);
    AALOAD(glAttachShader, AAResources::PFNGLATTACHSHADERPROC_LOCAL);
    AALOAD(glLinkProgram, AAResources::PFNGLLINKPROGRAMPROC_LOCAL);
    AALOAD(glGetProgramiv, AAResources::PFNGLGETPROGRAMIVPROC_LOCAL);
    AALOAD(glGetProgramInfoLog, AAResources::PFNGLGETPROGRAMINFOLOGPROC_LOCAL);
    AALOAD(glUseProgram, AAResources::PFNGLUSEPROGRAMPROC_LOCAL);
    AALOAD(glDeleteProgram, AAResources::PFNGLDELETEPROGRAMPROC_LOCAL);
    AALOAD(glGetUniformLocation, AAResources::PFNGLGETUNIFORMLOCATIONPROC_LOCAL);
    AALOAD(glUniform1i, AAResources::PFNGLUNIFORM1IPROC_LOCAL);
    AALOAD(glUniform2f, AAResources::PFNGLUNIFORM2FPROC_LOCAL);
#undef AALOAD
    aa_.glReady =
        aa_.glGenFramebuffers && aa_.glBindFramebuffer && aa_.glDeleteFramebuffers &&
        aa_.glFramebufferRenderbuffer && aa_.glFramebufferTexture2D && aa_.glCheckFramebufferStatus &&
        aa_.glGenRenderbuffers && aa_.glBindRenderbuffer && aa_.glRenderbufferStorage &&
        aa_.glRenderbufferStorageMultisample && aa_.glDeleteRenderbuffers && aa_.glBlitFramebuffer &&
        aa_.glActiveTexture && aa_.glCreateShader && aa_.glShaderSource && aa_.glCompileShader &&
        aa_.glGetShaderiv && aa_.glGetShaderInfoLog && aa_.glDeleteShader &&
        aa_.glCreateProgram && aa_.glAttachShader && aa_.glLinkProgram &&
        aa_.glGetProgramiv && aa_.glGetProgramInfoLog && aa_.glUseProgram && aa_.glDeleteProgram &&
        aa_.glGetUniformLocation && aa_.glUniform1i && aa_.glUniform2f;
    if (aa_.glReady) {
        glGetIntegerv(GL_MAX_SAMPLES, &aa_.maxSamples);
        if (aa_.maxSamples < 1) aa_.maxSamples = 1;
    }
}

void OpenGLBackend::DestroyAAResources() {
    if (aa_.glDeleteFramebuffers) {
        if (aa_.msFbo) { aa_.glDeleteFramebuffers(1, &aa_.msFbo); aa_.msFbo = 0; }
        if (aa_.resolveFbo) { aa_.glDeleteFramebuffers(1, &aa_.resolveFbo); aa_.resolveFbo = 0; }
        if (aa_.sceneFbo) { aa_.glDeleteFramebuffers(1, &aa_.sceneFbo); aa_.sceneFbo = 0; }
        if (aa_.edgeFbo) { aa_.glDeleteFramebuffers(1, &aa_.edgeFbo); aa_.edgeFbo = 0; }
        if (aa_.blendFbo) { aa_.glDeleteFramebuffers(1, &aa_.blendFbo); aa_.blendFbo = 0; }
    }
    if (aa_.glDeleteRenderbuffers) {
        if (aa_.msColorRb) { aa_.glDeleteRenderbuffers(1, &aa_.msColorRb); aa_.msColorRb = 0; }
        if (aa_.msDepthRb) { aa_.glDeleteRenderbuffers(1, &aa_.msDepthRb); aa_.msDepthRb = 0; }
    }
    if (aa_.glDeleteProgram) {
        if (aa_.fxaaProg) { aa_.glDeleteProgram(aa_.fxaaProg); aa_.fxaaProg = 0; }
        if (aa_.xaaProg) { aa_.glDeleteProgram(aa_.xaaProg); aa_.xaaProg = 0; }
        if (aa_.smaaEdgeProg) { aa_.glDeleteProgram(aa_.smaaEdgeProg); aa_.smaaEdgeProg = 0; }
        if (aa_.smaaBlendProg) { aa_.glDeleteProgram(aa_.smaaBlendProg); aa_.smaaBlendProg = 0; }
        if (aa_.smaaNeighborProg) { aa_.glDeleteProgram(aa_.smaaNeighborProg); aa_.smaaNeighborProg = 0; }
    }
    if (aa_.sceneTex) { glDeleteTextures(1, &aa_.sceneTex); aa_.sceneTex = 0; }
    if (aa_.resolveTex) { glDeleteTextures(1, &aa_.resolveTex); aa_.resolveTex = 0; }
    if (aa_.edgeTex) { glDeleteTextures(1, &aa_.edgeTex); aa_.edgeTex = 0; }
    if (aa_.blendTex) { glDeleteTextures(1, &aa_.blendTex); aa_.blendTex = 0; }
    if (aa_.searchTex) { glDeleteTextures(1, &aa_.searchTex); aa_.searchTex = 0; }
    if (aa_.areaTex) { glDeleteTextures(1, &aa_.areaTex); aa_.areaTex = 0; }
    aa_ = AAResources();
}

GLuint OpenGLBackend::CompileShaderAA(GLenum type, const char* src, const char* label) {
    GLuint s = aa_.glCreateShader(type);
    aa_.glShaderSource(s, 1, &src, nullptr);
    aa_.glCompileShader(s);
    GLint ok = 0;
    aa_.glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        aa_.glGetShaderiv(s, GL_INFO_LOG_LENGTH, &len);
        std::vector<char> log(len > 0 ? (size_t)len : 1, 0);
        if (len > 0) aa_.glGetShaderInfoLog(s, len, nullptr, log.data());
        printf("[OpenGLBackend] AA %s compile failed: %s\n", label, log.data());
        fflush(stdout);
        aa_.glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint OpenGLBackend::LinkProgramAA(GLuint vs, GLuint fs, const char* label) {
    GLuint p = aa_.glCreateProgram();
    aa_.glAttachShader(p, vs);
    aa_.glAttachShader(p, fs);
    aa_.glLinkProgram(p);
    GLint ok = 0;
    aa_.glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        aa_.glGetProgramiv(p, GL_INFO_LOG_LENGTH, &len);
        std::vector<char> log(len > 0 ? (size_t)len : 1, 0);
        if (len > 0) aa_.glGetProgramInfoLog(p, len, nullptr, log.data());
        printf("[OpenGLBackend] AA %s link failed: %s\n", label, log.data());
        fflush(stdout);
        aa_.glDeleteProgram(p);
        return 0;
    }
    return p;
}

bool OpenGLBackend::EnsureSSAAFBO(int w, int h) {
    if (aa_.ssFbo && aa_.ssW == w && aa_.ssH == h) return true;
    if (!aa_.glReady) return false;
    if (!aa_.ssFbo) aa_.glGenFramebuffers(1, &aa_.ssFbo);
    if (!aa_.ssColorRb) aa_.glGenRenderbuffers(1, &aa_.ssColorRb);
    if (!aa_.ssDepthRb) aa_.glGenRenderbuffers(1, &aa_.ssDepthRb);
    aa_.glBindRenderbuffer(GL_RENDERBUFFER, aa_.ssColorRb);
    aa_.glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w, h);
    aa_.glBindRenderbuffer(GL_RENDERBUFFER, aa_.ssDepthRb);
    aa_.glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, w, h);
    aa_.glBindFramebuffer(GL_FRAMEBUFFER, aa_.ssFbo);
    aa_.glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, aa_.ssColorRb);
    aa_.glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, aa_.ssDepthRb);
    const GLenum status = aa_.glCheckFramebufferStatus(GL_FRAMEBUFFER);
    aa_.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) return false;
    aa_.ssW = w; aa_.ssH = h;
    return true;
}

void OpenGLBackend::BindFBOAA(GLuint fbo, int w, int h) {
    aa_.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, w, h);
}

bool OpenGLBackend::EnsureMSAAFBO(int w, int h) {
    const int want = (aaMode_ == AA_MSAA2) ? 2 : 4;
    int samples = want < aa_.maxSamples ? want : aa_.maxSamples;
    if (samples < 1) samples = 1;
    if (aa_.msaaOk && aa_.msW == w && aa_.msH == h && aa_.msSamples == samples)
        return true;
    if (!aa_.msFbo) aa_.glGenFramebuffers(1, &aa_.msFbo);
    if (!aa_.msColorRb) aa_.glGenRenderbuffers(1, &aa_.msColorRb);
    if (!aa_.msDepthRb) aa_.glGenRenderbuffers(1, &aa_.msDepthRb);
    aa_.glBindRenderbuffer(GL_RENDERBUFFER, aa_.msColorRb);
    aa_.glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, w, h);
    aa_.glBindRenderbuffer(GL_RENDERBUFFER, aa_.msDepthRb);
    aa_.glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT16, w, h);
    aa_.glBindFramebuffer(GL_FRAMEBUFFER, aa_.msFbo);
    aa_.glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, aa_.msColorRb);
    aa_.glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, aa_.msDepthRb);
    const GLenum status = aa_.glCheckFramebufferStatus(GL_FRAMEBUFFER);
    aa_.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        aa_.msaaOk = false;
        return false;
    }
    aa_.msaaOk = true;
    aa_.msW = w; aa_.msH = h; aa_.msSamples = samples;
    // Ensure single-sample resolve FBO matches (created once, resized on demand).
    if (!aa_.resolveFbo || aa_.resolveW != w || aa_.resolveH != h) {
        if (!aa_.resolveTex) glGenTextures(1, &aa_.resolveTex);
        glBindTexture(GL_TEXTURE_2D, aa_.resolveTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        if (!aa_.resolveFbo) aa_.glGenFramebuffers(1, &aa_.resolveFbo);
        aa_.glBindFramebuffer(GL_FRAMEBUFFER, aa_.resolveFbo);
        aa_.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, aa_.resolveTex, 0);
        const GLenum rs = aa_.glCheckFramebufferStatus(GL_FRAMEBUFFER);
        aa_.glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (rs == GL_FRAMEBUFFER_COMPLETE) {
            aa_.resolveW = w; aa_.resolveH = h;
        }
    }
    return true;
}

bool OpenGLBackend::EnsureFBOTexAA(GLuint& fbo, GLuint& tex, int& fw, int& fh, int w, int h) {
    if (fbo && tex && fw == w && fh == h)
        return true;
    if (!tex) glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    if (!fbo) aa_.glGenFramebuffers(1, &fbo);
    aa_.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    aa_.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    const GLenum status = aa_.glCheckFramebufferStatus(GL_FRAMEBUFFER);
    aa_.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
        return false;
    fw = w; fh = h;
    return true;
}

bool OpenGLBackend::GenerateSMAAAreaTex() {
    if (aa_.areaTexGenerated) return true;
    if (!aa_.areaTex) glGenTextures(1, &aa_.areaTex);
    std::vector<uint8_t> bytes(160 * 560 * 2);
    aaGenerateAreaTex(bytes.data());
    glBindTexture(GL_TEXTURE_2D, aa_.areaTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, 160, 560, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, bytes.data());
    aa_.areaTexGenerated = true;
    return true;
}

bool OpenGLBackend::GenerateSMAASearchTex() {
    if (aa_.searchTexGenerated) return true;
    if (!aa_.searchTex) glGenTextures(1, &aa_.searchTex);
    uint8_t bytes[64 * 16];
    aaGenerateSearchTex(bytes);
    glBindTexture(GL_TEXTURE_2D, aa_.searchTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE8, 64, 16, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, bytes);
    aa_.searchTexGenerated = true;
    return true;
}

void OpenGLBackend::DrawScreenQuadAA(int w, int h, bool toFbo) {
    glViewport(0, 0, w, h);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    // When rendering into an FBO texture (toFbo=true), use a bottom-up ortho so
    // the stored texture row v=0 corresponds to the source image's TOP row --
    // the same convention as the uploaded present texture (pixels_ row 0 = top).
    // Drawing to the default framebuffer (toFbo=false) keeps the original
    // top-down mapping.  This avoids the one-time vertical flip that occurred
    // when a texture was used as an intermediate render target.
    glOrtho(0, w, toFbo ? 0 : h, toFbo ? h : 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f(0, 0);
    glTexCoord2f(1, 0); glVertex2f((float)w, 0);
    glTexCoord2f(1, 1); glVertex2f((float)w, (float)h);
    glTexCoord2f(0, 1); glVertex2f(0, (float)h);
    glEnd();
}

bool OpenGLBackend::InitFXAA() {
    if (aa_.fxaaReady) return true;
    GLuint vs = CompileShaderAA(GL_VERTEX_SHADER, kAASharedVS, "fxaa vs");
    GLuint fs = CompileShaderAA(GL_FRAGMENT_SHADER, kAAFXAAFS, "fxaa fs");
    if (!vs || !fs) {
        if (vs) aa_.glDeleteShader(vs);
        if (fs) aa_.glDeleteShader(fs);
        return false;
    }
    aa_.fxaaProg = LinkProgramAA(vs, fs, "fxaa");
    aa_.glDeleteShader(vs);
    aa_.glDeleteShader(fs);
    if (!aa_.fxaaProg) return false;
    aa_.fxaaInvRes = aa_.glGetUniformLocation(aa_.fxaaProg, "resolution");
    aa_.fxaaSampler = aa_.glGetUniformLocation(aa_.fxaaProg, "tDiffuse");
    aa_.fxaaReady = true;
    return true;
}

bool OpenGLBackend::InitSMAA() {
    // SMAA disabled – stub
    return false;
}

bool OpenGLBackend::DrawFXAA(int w, int h) {
    if (!aa_.fxaaReady || !aa_.fxaaProg) return false;
    if (!EnsureFBOTexAA(aa_.sceneFbo, aa_.sceneTex, aa_.sceneW, aa_.sceneH, w, h))
        return false;
    // pass 1: fixed-function GL_LINEAR upscale of the low-res mesh texture.
    aa_.glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    aa_.glUseProgram(0);
    BindFBOAA(aa_.sceneFbo, w, h);
    DrawScreenQuadAA(w, h, true);
    // pass 2: FXAA → default framebuffer.
    BindFBOAA(0, w, h);
    aa_.glUseProgram(aa_.fxaaProg);
    glBindTexture(GL_TEXTURE_2D, aa_.sceneTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    aa_.glUniform1i(aa_.fxaaSampler, 0);
    aa_.glUniform2f(aa_.fxaaInvRes, 1.0f / (float)w, 1.0f / (float)h);
    DrawScreenQuadAA(w, h);
    aa_.glUseProgram(0);
    glDisable(GL_TEXTURE_2D);
    return true;
}

bool OpenGLBackend::InitXAA() {
    if (aa_.xaaReady) return true;
    if (aa_.xaaInitTried) return false;
    aa_.xaaInitTried = true;
    GLuint vs = CompileShaderAA(GL_VERTEX_SHADER, kAASharedVS, "xaa vs");
    GLuint fs = CompileShaderAA(GL_FRAGMENT_SHADER, kAAXAAFS, "xaa fs");
    if (!vs || !fs) {
        if (vs) aa_.glDeleteShader(vs);
        if (fs) aa_.glDeleteShader(fs);
        return false;
    }
    aa_.xaaProg = LinkProgramAA(vs, fs, "xaa");
    aa_.glDeleteShader(vs);
    aa_.glDeleteShader(fs);
    if (!aa_.xaaProg) return false;
    aa_.xaaInvRes = aa_.glGetUniformLocation(aa_.xaaProg, "uInvRes");
    aa_.xaaSampler = aa_.glGetUniformLocation(aa_.xaaProg, "tDiffuse");
    aa_.xaaDebug = aa_.glGetUniformLocation(aa_.xaaProg, "uDebug");
    aa_.xaaCovAlpha = aa_.glGetUniformLocation(aa_.xaaProg, "uCovAlpha");
    // Second program: NEAREST-preserving edge-reconstruction upscale.
    GLuint uvs = CompileShaderAA(GL_VERTEX_SHADER, kAASharedVS, "xaa-up vs");
    GLuint ufs = CompileShaderAA(GL_FRAGMENT_SHADER, kAAUpsFS, "xaa-up fs");
    if (uvs && ufs) {
        aa_.xaaUpProg = LinkProgramAA(uvs, ufs, "xaa-up");
        if (uvs) aa_.glDeleteShader(uvs);
        if (ufs) aa_.glDeleteShader(ufs);
        if (aa_.xaaUpProg) {
            aa_.xaaUpScene  = aa_.glGetUniformLocation(aa_.xaaUpProg, "tScene");
            aa_.xaaUpColor  = aa_.glGetUniformLocation(aa_.xaaUpProg, "tColor");
            aa_.xaaUpSrcRes = aa_.glGetUniformLocation(aa_.xaaUpProg, "uSrcRes");
            aa_.xaaUpInvScale = aa_.glGetUniformLocation(aa_.xaaUpProg, "uInvScale");
        }
    }
    aa_.xaaReady = true;
    printf("[OpenGLBackend] XAA initialized (v4: geometric coverage + NEAREST edge-rebuild upsample; debug via XAA_DEBUG=1..5) upsample_shader=%s\n",
           aa_.xaaUpProg ? "ok" : "FAILED (fixed-function fallback)");
    fflush(stdout);
    return true;
}

    // XAA debug mode: XAA_DEBUG=1..5 (1=edge strength, 2=direction, 3=coverage,
    // 4=classification, 5=change amount). Follows the existing XAA_* env naming
    // (XAA_SKIP_FINAL / XAA_NEAREST_UPSAMPLE). Also honored: XFAWA_XAA_DEBUG.
    static int xaaDebugModeEnv() {
        static const int mode = []() {
            int m = 0;
            if (const char* d = getenv("XFAWA_XAA_DEBUG")) m = atoi(d);
            else if (const char* d2 = getenv("XAA_DEBUG")) m = atoi(d2);
            if (m < 0) m = 0;
            if (m > 5) m = 5;
            if (m != 0) {
                printf("[OpenGLBackend] XAA debug mode=%d (1=edge 2=direction 3=coverage 4=classification 5=change)\n", m);
                fflush(stdout);
            }
            return m;
        }();
        return mode;
    }

bool OpenGLBackend::DrawXAA(int w, int h) {
    if (!aa_.xaaReady || !aa_.xaaProg) {
    printf("[OpenGLBackend] XAA draw aborted: shader not ready\n");
    fflush(stdout);
    return false;
}
    // Run the XAA shader at the INTERNAL mesh resolution (e.g. 480x270) then
    // GL_LINEAR upscale to window size.  This keeps the shader work proportional
    // to the source pixel count (~130K) instead of the window pixel count (~3.7M).
    const int sw = srcW_ > 0 ? srcW_ : w;
    const int sh = srcH_ > 0 ? srcH_ : h;
    if (!EnsureFBOTexAA(aa_.sceneFbo, aa_.sceneTex, aa_.sceneW, aa_.sceneH, sw, sh)) {
        printf("[OpenGLBackend] XAA: EnsureFBOTexAA failed for internal resolution %dx%d\n", sw, sh);
        fflush(stdout);
        return false;
    }
    // pass 1: XAA edge-aware smooth at internal resolution.
    aa_.glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    aa_.glUseProgram(aa_.xaaProg);
    BindFBOAA(aa_.sceneFbo, sw, sh);
    aa_.glUniform1i(aa_.xaaSampler, 0);
    // Adaptive tap radius: when the XAA input is the window-sized CPU-composited
    // DIB (srcW_ == destW), the internal mesh raster has already been upscaled
    // with nearest by the CPU composite path, so the stair-step "blocks" are
    // (destWidth / meshWidth) window texels wide. Scale the shader's sampling
    // offsets by that factor so the 3x3/±2 analysis still locks onto the real
    // silhouette in the enlarged pixel grid. Mesh-raster input (internal res)
    // keeps the 1.0 factor. No extra taps are added.
    float tapScaleX = 1.0f, tapScaleY = 1.0f;
    if (meshW_ > 0 && meshH_ > 0 && sw == w && sh == h && meshW_ < w && meshH_ < h) {
        tapScaleX = (float)w / (float)meshW_;
        tapScaleY = (float)h / (float)meshH_;
    }
    aa_.glUniform2f(aa_.xaaInvRes, tapScaleX / (float)sw, tapScaleY / (float)sh);
    // Debug mode: XAA_DEBUG / XFAWA_XAA_DEBUG = 1..5 (see xaaDebugModeEnv).
    aa_.glUniform1i(aa_.xaaDebug, xaaDebugModeEnv());
    // v4: whether the texture alpha actually carries supersample coverage.
    if (aa_.xaaCovAlpha >= 0) aa_.glUniform1i(aa_.xaaCovAlpha, ssaaActive_ ? 1 : 0);
    // GPU timing for the XAA pass (GL_TIME_ELAPSED, profile-gated).
    GLuint xaaQuery = 0;
    if (profileEnabled_ && pfn_glGenQueries_) { pfn_glGenQueries_(1, &xaaQuery); pfn_glBeginQuery_(GL_TIME_ELAPSED, xaaQuery); }
    LARGE_INTEGER tXaa0;
    QueryPerformanceCounter(&tXaa0);
    DrawScreenQuadAA(sw, sh, true);
    // Periodic XAA pass cost log (CPU wall around the pass, prints every
    // 120 presents regardless of XFAWA_PROFILE_FRAME so externally killed
    // benchmark runs still produce numbers).
    {
        static LARGE_INTEGER sFreq = []() { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
        static long long sXaaCalls = 0;
        static double sXaaSum = 0.0, sXaaMin = 1e9, sXaaMax = 0.0;
        LARGE_INTEGER tXaa1; QueryPerformanceCounter(&tXaa1);
        const double ms = (double)(tXaa1.QuadPart - tXaa0.QuadPart) / (double)sFreq.QuadPart * 1000.0;
        sXaaCalls++; sXaaSum += ms;
        if (ms < sXaaMin) sXaaMin = ms;
        if (ms > sXaaMax) sXaaMax = ms;
        if (sXaaCalls % 120 == 0) {
            printf("[OpenGLBackend] XAA pass: presents=%lld avg=%.3f ms min=%.3f max=%.3f\n",
                   sXaaCalls, sXaaSum / (double)sXaaCalls, sXaaMin, sXaaMax);
            fflush(stdout);
        }
    }
    if (xaaQuery) {
        pfn_glEndQuery_(GL_TIME_ELAPSED);
        GLuint64 xaaTime = 0;
        pfn_glGetQueryObjectui64v_(xaaQuery, GL_QUERY_RESULT, &xaaTime);
        const double ms = xaaTime / 1e6;
        glStats_.xaaGpuMs += ms;
        pfn_glDeleteQueries_(1, &xaaQuery);
        // Periodic GPU stats so externally-terminated benchmarks still get data.
        static long long sXaaFrames = 0;
        static double sXaaSum = 0.0, sXaaMin = 1e9, sXaaMax = 0.0;
        sXaaFrames++; sXaaSum += ms;
        if (ms < sXaaMin) sXaaMin = ms;
        if (ms > sXaaMax) sXaaMax = ms;
        if (sXaaFrames % 60 == 0) {
            printf("[OpenGLBackend] XAA GPU: frames=%lld avg=%.3f ms min=%.3f max=%.3f\n",
                   sXaaFrames, sXaaSum / (double)sXaaFrames, sXaaMin, sXaaMax);
            fflush(stdout);
        }
    }
    // If skipFinal_ is set, omit the final fullscreen quad (pass 2)
    if (skipFinal_) {
        aa_.glUseProgram(0);
        glDisable(GL_TEXTURE_2D);
        return true;
    }
    // pass 2: upscale the reconstructed internal-res image to the window.
    // XAA internal-res output already carries coverage-mixed pixels; the
    // final mapping must not double-blur nor re-block those. Use simple
    // NEAREST: the internal image already has its AA treatment, so NEAREST
    // keeps the exact per-pixel values sharp without introducing any
    // additional smoothing or block-perturbation. (XAA_NEAREST_UPSAMPLE env
    // is now a no-op; NEAREST is the canonical pass-2 filter.)
    BindFBOAA(0, w, h);
    aa_.glUseProgram(0);
    glBindTexture(GL_TEXTURE_2D, aa_.sceneTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    DrawScreenQuadAA(w, h);
    aa_.glUseProgram(0);
    glDisable(GL_TEXTURE_2D);
    return true;
}

bool OpenGLBackend::DrawSMAA(int w, int h) {
    if (!aa_.smaaReady) return false;
    if (!EnsureFBOTexAA(aa_.sceneFbo, aa_.sceneTex, aa_.sceneW, aa_.sceneH, w, h) ||
        !EnsureFBOTexAA(aa_.edgeFbo, aa_.edgeTex, aa_.edgeW, aa_.edgeH, w, h) ||
        !EnsureFBOTexAA(aa_.blendFbo, aa_.blendTex, aa_.blendW, aa_.blendH, w, h))
        return false;
    // pass 0: upscale the low-res mesh texture (fixed function, GL_LINEAR).
    aa_.glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    aa_.glUseProgram(0);
    BindFBOAA(aa_.sceneFbo, w, h);
    DrawScreenQuadAA(w, h, true);
    // pass 1: luma edge detection (scene sampled point/nearest).
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    BindFBOAA(aa_.edgeFbo, w, h);
    glClear(GL_COLOR_BUFFER_BIT);
    aa_.glUseProgram(aa_.smaaEdgeProg);
    glBindTexture(GL_TEXTURE_2D, aa_.sceneTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    aa_.glUniform1i(aa_.edgeColorSampler, 0);
    aa_.glUniform2f(aa_.edgeInvRes, 1.0f / (float)w, 1.0f / (float)h);
    DrawScreenQuadAA(w, h, true);
    // pass 2: blending weights.
    BindFBOAA(aa_.blendFbo, w, h);
    glClear(GL_COLOR_BUFFER_BIT);
    aa_.glUseProgram(aa_.smaaBlendProg);
    aa_.glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, aa_.edgeTex);
    aa_.glUniform1i(aa_.blendEdgesSampler, 0);
    aa_.glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, aa_.areaTex);
    aa_.glUniform1i(aa_.blendAreaSampler, 1);
    aa_.glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, aa_.searchTex);
    aa_.glUniform1i(aa_.blendSearchSampler, 2);
    aa_.glUniform2f(aa_.blendInvRes, 1.0f / (float)w, 1.0f / (float)h);
    aa_.glUniform2f(aa_.blendWindowSize, (float)w, (float)h);
    DrawScreenQuadAA(w, h, true);
    // pass 3: neighborhood blending → default framebuffer.
    BindFBOAA(0, w, h);
    aa_.glUseProgram(aa_.smaaNeighborProg);
    aa_.glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, aa_.sceneTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    aa_.glUniform1i(aa_.nbColorSampler, 0);
    aa_.glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, aa_.blendTex);
    aa_.glUniform1i(aa_.nbBlendSampler, 1);
    aa_.glUniform2f(aa_.nbInvRes, 1.0f / (float)w, 1.0f / (float)h);
    DrawScreenQuadAA(w, h);
    aa_.glUseProgram(0);
    aa_.glActiveTexture(GL_TEXTURE0);
    glDisable(GL_TEXTURE_2D);
    return true;
}


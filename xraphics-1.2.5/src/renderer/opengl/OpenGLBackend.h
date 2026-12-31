#pragma once
// OpenGLBackend.h — OpenGL Display Backend
// Inherits IRenderBackend. Display-only: receives pixel buffer, uploads as texture, draws fullscreen quad.
// P5: also rasterizes triangle meshes (MeshRaster) with VBO/IBO + a real camera + depth buffer.
// P6: batch mesh rasterization (RenderMeshes) with a per-cookie VBO/IBO cache.

#include "../IRenderBackend.h"
#include <gl/GL.h>

#ifndef GL_TIME_ELAPSED
#ifndef GL_QUERY_RESULT
#define GL_QUERY_RESULT 0x8866
#endif
#define GL_TIME_ELAPSED 0x88FC
#endif
#ifndef GLuint64
typedef unsigned long long GLuint64;
#endif
#include <unordered_map>
#include <vector>

// GL stage timing breakdown (XFAWA_PROFILE_FRAME=1). All sums are per frame;
// the render loop reads + resets them via GetStageStats()/ResetStageStats().
struct GLStageStats {
    double gpuTotalMs = 0; // Total GPU time measured via GL timer query
    double meshUploadMs = 0;    // VBO/IBO glBufferData uploads (DrawMeshesInternal)
    double meshDrawMs = 0;      // glDrawElements loop
    double meshReadbackMs = 0;  // glReadPixels (pipeline sync) + vertical flip copy
    double presentUploadMs = 0; // full-frame texture upload (Present)
    double presentQuadMs = 0;   // fullscreen quad draw (glBegin/glEnd) only
    double presentFlushMs = 0;  // glFlush only
    double presentSwapMs = 0;   // SwapBuffers wall time only
    double presentClearMs = 0;  // glClear (empty-frame microbench) only
    double presentDrawMs = 0;   // fullscreen quad + glFlush + SwapBuffers
    double aaPassMs = 0;        // T6: AA present passes (FXAA / SMAA only)
    double xaaGpuMs = 0;        // T6: XAA pass1 GPU time (GL_TIME_ELAPSED, profile-gated)
    double resolveMs = 0;       // T6: MSAA blit-resolve (MeshFBO → resolveFBO)
    double pboMapWaitMs = 0;    // glMapBuffer stall waiting for readback data (GetMeshPixels)
    // --- NEW detailed timings (profileEnabled_ only) ---
    double scenePrepMs = 0;           // BuildMeshCamera()
    double cullMs = 0;                // MeshPath::Cull()
    double glStateMs = 0;             // GL state ops in DrawMeshesInternal (excluding upload/draw/readback)
    double presentStateMs = 0;        // GL state ops in Present (excluding upload/quad/flush/swap)
    double presentUploadPrepMs = 0;   // texture bind / param before image upload
    double presentTexImageMs = 0;     // glTexImage2D path (allocation)
    double presentTexUploadMs = 0;    // glTexSubImage2D path (update)
    double pboMapMs = 0;              // glMapBuffer inside GetMeshPixels
    double pboUnmapMs = 0;            // glUnmapBuffer inside GetMeshPixels
    double pboCpuMs = 0;              // sum of map+copy+unmap
    double pixelCopyMs = 0;           // memcpy/Y‑flip conversion in GetMeshPixels
    double flushGapMs = 0;            // gap between glFlush() return and SwapBuffers()
    double glBindFramebufferMs = 0;
    double glViewportMs = 0;
    double glScissorMs = 0;
    double glClearMs = 0;
    double glEnableDisableMs = 0;
    double glClientStateMs = 0;
    double presentTextureStateMs = 0;
    double presentProgramStateMs = 0;
    double presentMiscStateMs = 0;
    // New detailed timings for the SwapBuffers interval
    double preSwapMs = 0;          // gap after glFlush, before SwapBuffers call
    double swapCallMs = 0;         // time spent inside SwapBuffers()
    double postSwapMs = 0;          // any work after SwapBuffers returns
    // Additional fine‑grained gaps (not part of the original stages)
    double meshToPresentGapMs = 0;   // time from end of DrawMeshesInternal to start of Present
    double presentGapMs = 0;         // gap inside Present (after glFlush, before SwapBuffers)
    double endFrameOverheadMs = 0;  // WM_PAINT bookkeeping / printf etc.

    long long uploads = 0;      // number of mesh VBO/IBO pairs uploaded this frame
    long long readbacks = 0;    // glReadPixels calls this frame
    void reset() { *this = GLStageStats(); }
};

class OpenGLBackend : public IRenderBackend {
public:
    OpenGLBackend() = default;
    ~OpenGLBackend() override { Shutdown(); }

    // IRenderBackend
    bool Init(HWND hwnd, const RenderConfig& config) override;
    void Shutdown() override;
    void BeginFrame() override;
    void Render(const RenderView& view, const std::vector<RenderObject>& objects) override;
    void EndFrame() override;
    void Present(HDC hdc, int destX, int destY, int destW, int destH) override;
    void OnResize(int width, int height) override;

    // T5 present-path microbench (XFAWA_PRESENT_BENCH=1..9, test gate only).
    // Measures the present machinery in isolation (no scene/mesh/DIB work):
    //   1 full  upload+quad+flush+swap
    //   2 B     texture upload only
    //   3 C     upload+quad+flush (no swap)
    //   4 D     quad+flush (no upload, no swap)
    //   5 E     quad+flush+swap (no upload)
    //   6 F     glClear+swap (empty frame)
    //   7 G     bare SwapBuffers
    //   8 H     solid 2560x1440 quad+swap (no texture)
    //   9 I     no present work at all (loop baseline)
    // Mode 10 (DIB fill only) is handled in the render loop.
    void PresentBench(int mode, HDC hdc, int destW, int destH);

    BackendType GetType() const override { return BackendType::OpenGL; }
    BackendCapabilities GetCapabilities() const override {
        BackendCapabilities c;
        c.supportsDisplay = true;
        c.supportsMeshRaster = true;
        c.name = "OpenGL Display";
        return c;
    }
    BackendMemory GetMemoryUsage() const override;
    BackendPerf GetPerformanceInfo() const override;

    const uint32_t* GetFramePixels() const override { return pixels_; }
    int GetFrameWidth() const override { return texW_; }
    int GetFrameHeight() const override { return texH_; }

    // Store external pixel buffer reference for display
    void SetPixelSource(const uint32_t* pixels, int w, int h) override {
        pixels_ = pixels;
        srcW_ = w;
        srcH_ = h;
    }

    // T1 quality test: GL_LINEAR filtering for the fullscreen present quad
    // (stretches the texture to the window; used to upscale the low-res mesh
    // raster on the GPU instead of a CPU blit).
    void SetPixelFilter(bool linear) { linearFilter_ = linear; }
    bool PixelFilter() const { return linearFilter_; }

    // --- P5: triangle mesh rasterization (VBO/IBO) ---
    bool RenderMesh(const RenderView& view, const MeshRaster& mesh) override;
    // --- P6: batch draw with one readback ---
    bool RenderMeshes(const RenderView& view, const MeshRaster* meshes, uint32_t meshCount) override;

    // Last RenderMesh result (0xRRGGBB per pixel, top-down), plus readback size.
    // When async readback is on, this maps the previous frame's PBO (stall-free
    // after the first frame) and copies the flipped rows into meshPixels_.
    const uint32_t* GetMeshPixels();
    int GetMeshWidth() const { return meshW_; }
    int GetMeshHeight() const { return meshH_; }

    // Pipeline-overlap readback mode. async=true: RenderMeshes issues the
    // glReadPixels into a rotating PBO (no CPU stall); the result is consumed by
    // the next GetMeshPixels() call. async=false: synchronous readback (selftest
    // and other result-exact paths keep this). Falls back to sync if GL PBO
    // entry points are unavailable.
    void SetAsyncReadback(bool on) { asyncReadback_ = on; }
    bool AsyncReadback() const { return asyncReadback_; }

    // Stage timing (only accumulated when XFAWA_PROFILE_FRAME=1).
    const GLStageStats& GetStageStats() const { return glStats_; }
    void ResetStageStats() { glStats_.reset(); }

private:
    HWND hwnd_ = nullptr;
    HDC hdc_ = nullptr;
    HGLRC hglrc_ = nullptr;
    HDC curDC_ = nullptr;      // last HDC made current (wglMakeCurrent skip)
    HGLRC curRC_ = nullptr;    // last HGLRC made current (wglMakeCurrent skip)
    GLuint texture_ = 0;
    GLuint timerQuery_ = 0; // GL timer query for backend GPU time
    double lastGpuMs_ = 0.0; // last GPU time in ms
    int texW_ = 0, texH_ = 0;
    int srcW_ = 0, srcH_ = 0;
    bool initialized_ = false;
    bool linearFilter_ = true; // Controls texture filter for final upsample (GL_LINEAR if true)
    bool skipFinal_ = false;
    bool gpuProfileEnabled_ = false; // When set, skip final fullscreen quad after AA

    // T1 screenshot: XFAWA_SAVE_FRAME=N captures the presented framebuffer on
    // the N-th Present call (1-based) to a 32bpp BMP named <tag>_<n>.bmp.
    // XFAWA_SAVE_TAG overrides the filename prefix. Off unless the env is set.
    int captureFrameN_ = 0;
    char captureTag_[64] = {0};
    long long presentCount_ = 0;
    std::vector<uint8_t> captureBuf_;

    const uint32_t* pixels_ = nullptr;

    // Mesh raster state
    struct MeshBufferEntry {
        GLuint vbo = 0;
        GLuint ibo = 0;
        uint32_t vc = 0;
        uint32_t ic = 0;
    };
    std::unordered_map<uint64_t, MeshBufferEntry> meshBufs_;
    int meshW_ = 0, meshH_ = 0;
    std::vector<uint32_t> meshPixels_;
    std::vector<uint8_t> readback_; // persistent GL readback staging, avoids per-frame heap alloc

    // XAA geometric coverage: when aaMode_==AA_XAA the mesh is rasterized at 2x
    // the internal resolution and box-downsampled on the CPU. meshPixelsRaw_
    // holds the flipped full-res (2x) image; meshPixels_ holds the final
    // internal-res image with the merged color in RGB and xraphics-computed
    // geometry coverage in the otherwise-unused alpha byte (0..255).
    std::vector<uint32_t> meshPixelsRaw_;
    bool ssaaActive_ = false;
    int ssaaW_ = 0, ssaaH_ = 0;

    // Pipeline-overlap readback: double-buffered PBOs. RenderMeshes reads into
    // pbo_[pboCur_]; GetMeshPixels maps the other PBO (previous frame) and flips
    // it into meshPixels_, then swaps pboCur_.
    GLuint pbo_[2] = {0, 0};
    int pboCur_ = 0;
    bool pboPrimed_ = false;
    int pboW_ = 0, pboH_ = 0;
    bool asyncReadback_ = true;
    bool noneBlitResolve_ = false; // Test C: blit FBO 0 → resolveFbo before readback
    void AllocPBOs(int w, int h);

    // GL 1.5 entry points (loaded via wglGetProcAddress on Windows)
    typedef void (APIENTRY* PFNGLGENBUFFERSPROC_LOCAL)(GLsizei n, GLuint* buffers);
    typedef void (APIENTRY* PFNGLBINDBUFFERPROC_LOCAL)(GLenum target, GLuint buffer);
    typedef void (APIENTRY* PFNGLBUFFERDATAPROC_LOCAL)(GLenum target, ptrdiff_t size, const void* data, GLenum usage);
    typedef void (APIENTRY* PFNGLDELETEBUFFERSPROC_LOCAL)(GLsizei n, const GLuint* buffers);
    typedef void* (APIENTRY* PFNGLMAPBUFFERPROC_LOCAL)(GLenum target, GLenum access);
    typedef GLboolean (APIENTRY* PFNGLUNMAPBUFFERPROC_LOCAL)(GLenum target);
    PFNGLGENBUFFERSPROC_LOCAL    pfn_glGenBuffers_ = nullptr;
    PFNGLBINDBUFFERPROC_LOCAL    pfn_glBindBuffer_ = nullptr;
    PFNGLBUFFERDATAPROC_LOCAL    pfn_glBufferData_ = nullptr;
    PFNGLDELETEBUFFERSPROC_LOCAL pfn_glDeleteBuffers_ = nullptr;
    PFNGLMAPBUFFERPROC_LOCAL     pfn_glMapBuffer_ = nullptr;
    PFNGLUNMAPBUFFERPROC_LOCAL   pfn_glUnmapBuffer_ = nullptr;
    // GL timer query functions
    typedef void (APIENTRY* PFNGLGENQUERIESPROC_LOCAL)(GLsizei n, GLuint* ids);
    typedef void (APIENTRY* PFNGLBEGINQUERYPROC_LOCAL)(GLenum target, GLuint id);
    typedef void (APIENTRY* PFNGLENDQUERYPROC_LOCAL)(GLenum target);
    typedef void (APIENTRY* PFNGLGETQUERYOBJECTUI64VPROC_LOCAL)(GLuint id, GLenum pname, GLuint64* params);
    typedef void (APIENTRY* PFNGLDELETEQUERIESPROC_LOCAL)(GLsizei n, const GLuint* ids);
    PFNGLGENQUERIESPROC_LOCAL    pfn_glGenQueries_ = nullptr;
    PFNGLBEGINQUERYPROC_LOCAL    pfn_glBeginQuery_ = nullptr;
    PFNGLENDQUERYPROC_LOCAL      pfn_glEndQuery_ = nullptr;
    PFNGLGETQUERYOBJECTUI64VPROC_LOCAL pfn_glGetQueryObjectui64v_ = nullptr;
    PFNGLDELETEQUERIESPROC_LOCAL pfn_glDeleteQueries_ = nullptr;

    BackendPerf perf_;
    RenderConfig config_;
    GLStageStats glStats_;
    bool profileEnabled_ = false;

    // --- T6 anti-aliasing (XFAWA_MESH_AA=none|fxaa|msaa2|msaa4|smaa) ---
    // MSAA runs on the mesh raster side (render into a multisample FBO then
    // blit-resolve to the default framebuffer the existing readback reads);
    // FXAA/SMAA run on the present side (window-sized passes into intermediate
    // FBO textures, final pass writes the default framebuffer). Everything is
    // env-gated; unset/"none" leaves the runtime byte-identical.
    enum AAMode { AA_NONE = 0, AA_FXAA = 1, AA_MSAA2 = 2, AA_MSAA4 = 3, AA_SMAA = 4, AA_XAA = 5, AA_XAA4 = 6 };
    int aaMode_ = AA_NONE;
    struct AAResources {
        // GL 2.0+/3.0 entry points (wglGetProcAddress). glReady=false → AA off.
        typedef void (APIENTRY* PFNGLGENFRAMEBUFFERSPROC_LOCAL)(GLsizei n, GLuint* fbs);
        typedef void (APIENTRY* PFNGLBINDFRAMEBUFFERPROC_LOCAL)(GLenum target, GLuint fb);
        typedef void (APIENTRY* PFNGLDELETEFRAMEBUFFERSPROC_LOCAL)(GLsizei n, const GLuint* fbs);
        typedef void (APIENTRY* PFNGLFRAMEBUFFERRENDERBUFFERPROC_LOCAL)(GLenum target, GLenum attachment, GLenum rbTarget, GLuint rb);
        typedef void (APIENTRY* PFNGLFRAMEBUFFERTEXTURE2DPROC_LOCAL)(GLenum target, GLenum attachment, GLenum texTarget, GLuint tex, GLint level);
        typedef GLenum (APIENTRY* PFNGLCHECKFRAMEBUFFERSTATUSPROC_LOCAL)(GLenum target);
        typedef void (APIENTRY* PFNGLGENRENDERBUFFERSPROC_LOCAL)(GLsizei n, GLuint* rbs);
        typedef void (APIENTRY* PFNGLBINDRENDERBUFFERPROC_LOCAL)(GLenum target, GLuint rb);
        typedef void (APIENTRY* PFNGLRENDERBUFFERSTORAGEPROC_LOCAL)(GLenum target, GLenum internal, GLsizei w, GLsizei h);
        typedef void (APIENTRY* PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC_LOCAL)(GLenum target, GLsizei samples, GLenum internal, GLsizei w, GLsizei h);
        typedef void (APIENTRY* PFNGLDELETERENDERBUFFERSPROC_LOCAL)(GLsizei n, const GLuint* rbs);
        typedef void (APIENTRY* PFNGLBLITFRAMEBUFFERPROC_LOCAL)(GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0, GLint dx1, GLint dy1, GLbitfield mask, GLenum filter);
        typedef void (APIENTRY* PFNGLACTIVETEXTUREPROC_LOCAL)(GLenum texture);
        typedef GLuint (APIENTRY* PFNGLCREATESHADERPROC_LOCAL)(GLenum type);
        typedef void (APIENTRY* PFNGLSHADERSOURCEPROC_LOCAL)(GLuint shader, GLsizei count, const char** src, const GLint* len);
        typedef void (APIENTRY* PFNGLCOMPILESHADERPROC_LOCAL)(GLuint shader);
        typedef void (APIENTRY* PFNGLGETSHADERIVPROC_LOCAL)(GLuint shader, GLenum pname, GLint* p);
        typedef void (APIENTRY* PFNGLGETSHADERINFOLOGPROC_LOCAL)(GLuint shader, GLsizei buf, GLsizei* len, char* log);
        typedef void (APIENTRY* PFNGLDELETESHADERPROC_LOCAL)(GLuint shader);
        typedef GLuint (APIENTRY* PFNGLCREATEPROGRAMPROC_LOCAL)(void);
        typedef void (APIENTRY* PFNGLATTACHSHADERPROC_LOCAL)(GLuint prog, GLuint shader);
        typedef void (APIENTRY* PFNGLLINKPROGRAMPROC_LOCAL)(GLuint prog);
        typedef void (APIENTRY* PFNGLGETPROGRAMIVPROC_LOCAL)(GLuint prog, GLenum pname, GLint* p);
        typedef void (APIENTRY* PFNGLGETPROGRAMINFOLOGPROC_LOCAL)(GLuint prog, GLsizei buf, GLsizei* len, char* log);
        typedef void (APIENTRY* PFNGLUSEPROGRAMPROC_LOCAL)(GLuint prog);
        typedef void (APIENTRY* PFNGLDELETEPROGRAMPROC_LOCAL)(GLuint prog);
        typedef GLint (APIENTRY* PFNGLGETUNIFORMLOCATIONPROC_LOCAL)(GLuint prog, const char* name);
        typedef void (APIENTRY* PFNGLUNIFORM1IPROC_LOCAL)(GLint loc, GLint v);
        typedef void (APIENTRY* PFNGLUNIFORM2FPROC_LOCAL)(GLint loc, GLfloat v0, GLfloat v1);

        PFNGLGENFRAMEBUFFERSPROC_LOCAL           glGenFramebuffers = nullptr;
        PFNGLBINDFRAMEBUFFERPROC_LOCAL           glBindFramebuffer = nullptr;
        PFNGLDELETEFRAMEBUFFERSPROC_LOCAL        glDeleteFramebuffers = nullptr;
        PFNGLFRAMEBUFFERRENDERBUFFERPROC_LOCAL   glFramebufferRenderbuffer = nullptr;
        PFNGLFRAMEBUFFERTEXTURE2DPROC_LOCAL      glFramebufferTexture2D = nullptr;
        PFNGLCHECKFRAMEBUFFERSTATUSPROC_LOCAL    glCheckFramebufferStatus = nullptr;
        PFNGLGENRENDERBUFFERSPROC_LOCAL          glGenRenderbuffers = nullptr;
        PFNGLBINDRENDERBUFFERPROC_LOCAL          glBindRenderbuffer = nullptr;
        PFNGLRENDERBUFFERSTORAGEPROC_LOCAL       glRenderbufferStorage = nullptr;
        PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC_LOCAL glRenderbufferStorageMultisample = nullptr;
        PFNGLDELETERENDERBUFFERSPROC_LOCAL       glDeleteRenderbuffers = nullptr;
        PFNGLBLITFRAMEBUFFERPROC_LOCAL           glBlitFramebuffer = nullptr;
        PFNGLACTIVETEXTUREPROC_LOCAL             glActiveTexture = nullptr;
        PFNGLCREATESHADERPROC_LOCAL              glCreateShader = nullptr;
        PFNGLSHADERSOURCEPROC_LOCAL              glShaderSource = nullptr;
        PFNGLCOMPILESHADERPROC_LOCAL             glCompileShader = nullptr;
        PFNGLGETSHADERIVPROC_LOCAL               glGetShaderiv = nullptr;
        PFNGLGETSHADERINFOLOGPROC_LOCAL          glGetShaderInfoLog = nullptr;
        PFNGLDELETESHADERPROC_LOCAL              glDeleteShader = nullptr;
        PFNGLCREATEPROGRAMPROC_LOCAL             glCreateProgram = nullptr;
        PFNGLATTACHSHADERPROC_LOCAL              glAttachShader = nullptr;
        PFNGLLINKPROGRAMPROC_LOCAL               glLinkProgram = nullptr;
        PFNGLGETPROGRAMIVPROC_LOCAL              glGetProgramiv = nullptr;
        PFNGLGETPROGRAMINFOLOGPROC_LOCAL         glGetProgramInfoLog = nullptr;
        PFNGLUSEPROGRAMPROC_LOCAL                glUseProgram = nullptr;
        PFNGLDELETEPROGRAMPROC_LOCAL             glDeleteProgram = nullptr;
        PFNGLGETUNIFORMLOCATIONPROC_LOCAL        glGetUniformLocation = nullptr;
        PFNGLUNIFORM1IPROC_LOCAL                 glUniform1i = nullptr;
        PFNGLUNIFORM2FPROC_LOCAL                 glUniform2f = nullptr;

        bool glReady = false;
        int maxSamples = 0;
        // MSAA render target (mesh raster side).
        GLuint msFbo = 0, msColorRb = 0, msDepthRb = 0;
        int msW = 0, msH = 0, msSamples = 0;
        bool msaaOk = false;
        // Dedicated single-sample resolve FBO (avoids writing to window FBO 0).
        GLuint resolveFbo = 0, resolveTex = 0;
        int resolveW = 0, resolveH = 0;
        // XAA supersampled raster target (2x internal res, color RB + depth RB).
        GLuint ssFbo = 0, ssColorRb = 0, ssDepthRb = 0;
        int ssW = 0, ssH = 0;

        // Present-side FBOs/textures (FXAA/SMAA, window-sized).
        GLuint sceneFbo = 0, sceneTex = 0; int sceneW = 0, sceneH = 0;
        GLuint edgeFbo = 0, edgeTex = 0;  int edgeW = 0, edgeH = 0;
        GLuint blendFbo = 0, blendTex = 0; int blendW = 0, blendH = 0;
        // profiling auxiliary texture (edgeStrength, blendWeight, flags)
        GLuint profileTex = 0; // attached as COLOR_ATTACHMENT1 to sceneFbo when profiling

        GLuint searchTex = 0, areaTex = 0;
        // Programs.
        GLuint fxaaProg = 0;  GLint fxaaInvRes = -1, fxaaSampler = -1;
        GLuint xaaProg = 0;   GLint xaaInvRes = -1, xaaSampler = -1, xaaDebug = -1, xaaProfile = -1;
        // XAA upsample pass shader (NEAREST-preserving edge reconstruction).
        GLuint xaaUpProg = 0; GLint xaaUpScene = -1, xaaUpColor = -1, xaaUpSrcRes = -1, xaaUpInvScale = -1;
        GLint xaaCovAlpha = -1; // v4: whether texture_ alpha carries supersample coverage
        GLuint smaaEdgeProg = 0;   GLint edgeInvRes = -1, edgeColorSampler = -1;
        GLuint smaaBlendProg = 0;  GLint blendInvRes = -1, blendWindowSize = -1, blendEdgesSampler = -1, blendAreaSampler = -1, blendSearchSampler = -1;
        GLuint smaaNeighborProg = 0; GLint nbInvRes = -1, nbColorSampler = -1, nbBlendSampler = -1;
        bool fxaaReady = false, smaaReady = false, xaaReady = false;
        bool xaaInitTried = false; // avoid per-frame recompile attempts after a failure
        bool areaTexGenerated = false, searchTexGenerated = false;
    } aa_ = {};

    void CreateTexture();
    void DestroyTexture();
    void DestroyMeshBuffers();
    void LoadGLFunctions();
    void LoadAAFunctions();
    void DestroyAAResources();
    void MakeCurrentIfNeeded();
    bool DrawMeshesInternal(const RenderView& view, const MeshRaster* meshes, uint32_t meshCount);
    void BuildMeshCamera(const RenderView& view, float outProj[16], float outModel[16]) const;

    // T6 AA helpers.
    GLuint CompileShaderAA(GLenum type, const char* src, const char* label);
    GLuint LinkProgramAA(GLuint vs, GLuint fs, const char* label);
    bool EnsureMSAAFBO(int w, int h);
    bool EnsureSSAAFBO(int w, int h);
    bool EnsureFBOTexAA(GLuint& fbo, GLuint& tex, int& fw, int& fh, int w, int h);
    bool GenerateSMAAAreaTex();
    bool GenerateSMAASearchTex();
    bool InitFXAA();
    bool InitXAA();
    bool InitSMAA();
    bool DrawFXAA(int w, int h);
    bool DrawXAA(int w, int h);
    bool DrawSMAA(int w, int h);
    void DrawScreenQuadAA(int w, int h, bool toFbo = false);
    void BindFBOAA(GLuint fbo, int w, int h);
};

#pragma once
// OpenGLBackend.h — OpenGL Display Backend
// Inherits IRenderBackend. Display-only: receives pixel buffer, uploads as texture, draws fullscreen quad.
// P5: also rasterizes triangle meshes (MeshRaster) with VBO/IBO + a real camera + depth buffer.
// P6: batch mesh rasterization (RenderMeshes) with a per-cookie VBO/IBO cache.
//
// Win32 backend: keeps native HWND/HDC/HGLRC internally (obtained from the
// opaque platform handles passed to Init, see XrPlatformWin32.h).

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <gl/GL.h>

#include "../IRenderBackend.h"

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
// S5: the struct moved to GLStageStats.h (shared with the platform surface).
#include "GLStageStats.h"

// S5: platform component (WGL context, present pipeline, PBO readback).
#include "XrGLSurface.h"

class OpenGLBackend : public IRenderBackend {
public:
    OpenGLBackend() = default;
    ~OpenGLBackend() override { Shutdown(); }

    // IRenderBackend
    bool Init(XrWindowHandle window, const RenderConfig& config) override;
    void Shutdown() override;
    void BeginFrame() override;
    void Render(const RenderView& view, const std::vector<RenderObject>& objects) override;
    void EndFrame() override;
    void Present(XrSurfaceHandle surface, int destX, int destY, int destW, int destH) override;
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
    void PresentBench(int mode, XrSurfaceHandle surface, int destW, int destH);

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

    const uint32_t* GetFramePixels() const override { return surface_.PixelSource(); }
    int GetFrameWidth() const override { return surface_.PresentTextureW(); }
    int GetFrameHeight() const override { return surface_.PresentTextureH(); }

    // Store external pixel buffer reference for display
    void SetPixelSource(const uint32_t* pixels, int w, int h) override {
        surface_.SetPixelSource(pixels, w, h);
    }

    // T1 quality test: GL_LINEAR filtering for the fullscreen present quad
    // (stretches the texture to the window; used to upscale the low-res mesh
    // raster on the GPU instead of a CPU blit).
    void SetPixelFilter(bool linear) { surface_.SetPixelFilter(linear); }
    bool PixelFilter() const { return surface_.PixelFilter(); }

    // Public for verification tooling: exposes the exact camera matrices the
    // mesh path feeds to GL (column-major, v'=M*v; outModel = world->camera view).
    void BuildMeshCamera(const RenderView& view, float outProj[16], float outModel[16]) const;

    // --- P5: triangle mesh rasterization (VBO/IBO) ---
    bool RenderMesh(const RenderView& view, const MeshRaster& mesh) override;
    // --- P6: batch draw with one readback ---
    bool RenderMeshes(const RenderView& view, const MeshRaster* meshes, uint32_t meshCount) override;
    // --- Per-draw model matrices (animation_handoff phase B): each item draws
    // its mesh through an independent local->world transform (column-major,
    // v'=M*v, translation in m[12..14]); null matrix = identity. Static
    // cookie-stable meshes are NOT re-uploaded — only the modelview matrix
    // changes per draw (glLoadMatrixf(view); glMultMatrixf(itemModel)).
    bool RenderMeshesX(const RenderView& view, const MeshDrawItem* items, uint32_t itemCount) override;

    // Last RenderMesh result (0xRRGGBB per pixel, top-down), plus readback size.
    // When async readback is on, this maps the previous frame's PBO (stall-free
    // after the first frame) and copies the flipped rows into meshPixels_.
    const uint32_t* GetMeshPixels();
    int GetMeshWidth() const { return meshW_; }
    int GetMeshHeight() const { return meshH_; }

    // S138g: GL-context gate for the bridge's registration-phase uploads.
    // xr_bridge_tex runs before the first DrawMeshesInternal on the export
    // thread - without a current context every glTexImage2D there was a
    // SILENT NO-OP (the textures were never uploaded; issue #1).
    void MakeCurrentForBridge();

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
    // ---- S5: platform component (owns WGL context, present pipeline, PBOs,
    // capture and base GL function loading). The renderer only uses it. ----
    XrGLSurface surface_;

    bool initialized_ = false;
    bool skipFinal_ = false;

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

    // XAA geometric coverage: when aaMode_==AA_XAA the mesh is rasterized at 3x
    // the internal resolution and box-downsampled on the CPU. meshPixelsRaw_
    // holds the flipped full-res (3x) image; meshPixels_ holds the final
    // internal-res image with the merged color in RGB and xraphics-computed
    // geometry coverage in the otherwise-unused alpha byte (0..255).
    std::vector<uint32_t> meshPixelsRaw_;
    bool ssaaActive_ = false;
    int ssaaW_ = 0, ssaaH_ = 0;

    bool asyncReadback_ = true;
    bool noneBlitResolve_ = false; // Test C: blit FBO 0 → resolveFbo before readback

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

    void DestroyMeshBuffers();
    void LoadAAFunctions();
    void DestroyAAResources();
    bool DrawMeshesInternal(const RenderView& view, const MeshRaster* meshes, uint32_t meshCount,
                            const float* const* modelMatrices = nullptr);


    // S5 hooks: the renderer plugs its AA present passes and its XAA coverage
    // merge into the platform surface through these static thunks (the surface
    // knows only the generic function-pointer signatures).
    static bool PresentPassThunk(void* user, int destW, int destH);
    static void MergeSSAAThunk(void* user, const uint32_t* flipped, uint32_t* dst, int dstW, int dstH);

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

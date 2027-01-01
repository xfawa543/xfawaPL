#include <windows.h>
#include <float.h> // DBL_MAX
#include <windowsx.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

// Backend-agnostic renderer interface
#include "rendercore/renderer/IRenderBackend.h"
#include "rendercore/renderer/XrPlatformWin32.h"  // Win32 mapping of XrWindowHandle/XrSurfaceHandle (S4)
#include "rendercore/renderer/opengl/OpenGLBackend.h"
#include "rendercore/renderer/CPUBackend.h"
#include "rendercore/scene/SDFScene.h"
#include "rendercore/surface/SurfaceExtractor.h"
#include "diag_launch.h"
#include "rendercore/math/Mat4.h"
#include "rendercore/math/Vec3.h"
#include "rendercore/math/Frustum.h"
#if XR_HAS_OPENCL
#include "rendercore/renderer/opencl/OpenCLBackend.h"
#endif

// Log output control for the Xraphics runtime.
// Compiled programs call xr_set_xraphics_log() based on the xfawac.xfconf
// `xraphics_log` setting (default false = no log output). All console
// messages, profiler reports, and debug log files are gated on this flag.
bool g_xrLogEnabled = false;

extern "C" void xr_set_xraphics_log(int enabled) {
    g_xrLogEnabled = (enabled != 0);
}

// UI data structures, command stores, styles and platform-neutral UI logic:
// moved to xr_ui.h/.cpp (S6.3a). GDI paint helpers, calculateTextHeight and
// the clear-color state remain here (paint side).
#include "ui/xr_ui.h"
// GDI paint layer (per-command painters, text measurement, UI font): S6.3b.
#include "ui/xr_ui_gdi.h"

// 3D Canvas scene-object type: moved to xr_scene_types.h (S3, shared with the
// CPU backend bridge).
#include "xr_scene_types.h"
// Camera state + xr_camera_* API: moved to xr_camera.h/.cpp (S6.1).
#include "xr_camera.h"
// Input state + xr_get_* input API: moved to xr_input.h/.cpp (S6.2).
#include "input/xr_input.h"

struct XRCanvas3DCommand {
    int x = 0;
    int y = 0;
    int width = 400;
    int height = 300;
    int sceneType = 0;       // 0=mushroom, 1=tree, 2=box, 3=sphere, 4=plane, 5=cylinder, 6=capsule, 7=cone, 8=torus, 9=mesh
    float time = 0.0f;       // Animation time parameter
    bool autoAnimate = true; // Auto-advance time for continuous animation
    float rotation = 0.0f;   // User-specified rotation angle (radians) for primitive scenes
    uint32_t color = 0xFFFFFFFF; // Base material color (ARGB) for primitive scenes (2-9)
    std::vector<uint32_t> pixels; // Pixel buffer (ARGB format, compatible with Win32 DIB)
    bool needsRender = true; // Flag to indicate re-render is needed
    // Multi-object scene: when sceneObjects is non-empty, render all objects in one scene
    std::vector<XRSceneObject> sceneObjects;
    bool hasCamera = false;
    // P2 persistent scene: parameters stored once (not rebuilt every frame).
    // sceneObjects above is the materialized render list (kept in sync); sdfModel
    // is the persistent parameter store with version/dirty tracking that the
    // extractor/main path (P3+) consumes. sceneDeclIndex resets each frame and
    // acts as a slot counter so repeated declarations update in place.
    SDFModel sdfModel;
    int sceneDeclIndex = 0;
    uint64_t sdfIndexSyncedVersion = 0;  // last sdfModel.version whose grid/bounds were rebuilt
};

// Window infrastructure (class registration, creation, headless fallback,
// show, event pump, close flag): moved to xr_window.h/.cpp (S6.4b).
// g_window/g_shouldClose are defined there and shared via the header;
// XrWindowProc stays here and is passed in at creation.
#include "window/xr_window.h"
// Show FPS in window title when enabled
static bool g_showFps = false;
// Buffer for FPS value used by overlay rendering
static double g_lastFps = 0.0;

// ---------- FPS 统计相关 ----------
constexpr int FPS_STATS_WINDOW = 30;               // 统计窗口帧数
static double fpsTimeRing[FPS_STATS_WINDOW] = {0}; // 环形缓存 (帧时间 ms)
static int fpsRingPos = 0;                         // 当前写入位置
static int fpsRingCount = 0;                       // 已填充的帧数 (≤FPS_STATS_WINDOW)
static double fpsTimeSum = 0.0;                    // 当前窗口内帧时间总和
// 用于 250ms 更新间隔的显示缓存
static double displayInstant = 0.0;
static double displayAvg = 0.0;
static double displayMax = 0.0;
static double displayMin = 0.0;
static LARGE_INTEGER lastOverlayUpdateQpc = {};

COLORREF g_clearColor = RGB(255, 255, 255);  // paint-side background state (S6.3a: stays here)
// UI command stores (g_styles/g_rects/g_texts/g_buttons/g_boxes/g_inputs):
// single definitions in xr_ui.cpp (S6.3a), extern via xr_ui.h.
std::vector<XRCanvas3DCommand> g_canvas3d;
UINT_PTR g_canvas3dTimerId = 0;
DWORD g_canvas3dLastTick = 0;
// Original window title (UTF-8) used to compose the FPS suffix when XFAWA_SHOW_FPS is set.
static std::string g_windowTitleText;

// -----------------------------------------------------------------
// QPC timing helpers (must precede first use in updateFpsStats)
// -----------------------------------------------------------------
static LARGE_INTEGER g_qpcFreq;
static bool g_qpcInit = false;

__forceinline static double qpcMs(LARGE_INTEGER start, LARGE_INTEGER end) {
    if (!g_qpcInit) { QueryPerformanceFrequency(&g_qpcFreq); g_qpcInit = true; }
    return (double)(end.QuadPart - start.QuadPart) / g_qpcFreq.QuadPart * 1000.0;
}

__forceinline static double qpcToMs(LARGE_INTEGER v) {
    if (!g_qpcInit) { QueryPerformanceFrequency(&g_qpcFreq); g_qpcInit = true; }
    return (double)v.QuadPart / g_qpcFreq.QuadPart * 1000.0;
}

// -----------------------------------------------------------------
// Helper: update FPS statistics (ring buffer, avg, max, min)
// Must be called once per frame after tThisFrame is known and g_lastFps
// has been set to the instantaneous FPS for the current frame.
// -----------------------------------------------------------------
static void updateFpsStats(double tThisFrame) {
    // -----------------------------------------------------
    // 1. Insert new frame time into circular buffer, updating sum
    // -----------------------------------------------------
    double oldTime = fpsTimeRing[fpsRingPos];
    if (fpsRingCount == FPS_STATS_WINDOW) {
        // Buffer already full – subtract the value being overwritten
        fpsTimeSum -= oldTime;
    }
    fpsTimeRing[fpsRingPos] = tThisFrame;
    fpsTimeSum += tThisFrame;
    if (fpsRingCount < FPS_STATS_WINDOW) {
        ++fpsRingCount;
    }
    fpsRingPos = (fpsRingPos + 1) % FPS_STATS_WINDOW;

    // -----------------------------------------------------
    // 2. Compute min / max frame times in the current window
    // -----------------------------------------------------
    double minFrameTime = DBL_MAX;
    double maxFrameTime = 0.0;
    for (int i = 0; i < fpsRingCount; ++i) {
        double ft = fpsTimeRing[i];
        if (ft < minFrameTime) minFrameTime = ft;
        if (ft > maxFrameTime) maxFrameTime = ft;
    }

    // -----------------------------------------------------
    // 3. Derive FPS values from the collected times
    // -----------------------------------------------------
    double avgFps = 0.0;
    if (fpsRingCount > 0) {
        avgFps = 1000.0 / (fpsTimeSum / fpsRingCount);
    }
    double maxFps = (minFrameTime > 0.0) ? 1000.0 / minFrameTime : 0.0; // highest FPS seen
    double minFps = (maxFrameTime > 0.0) ? 1000.0 / maxFrameTime : 0.0; // lowest FPS seen

    // -----------------------------------------------------
    // 4. Store values for overlay / title display.
    //    Instant FPS is always the current frame's value (g_lastFps).
    //    The other three are refreshed no more frequently than every 250 ms.
    // -----------------------------------------------------
    displayInstant = g_lastFps; // instantaneous FPS for the current frame
    static LARGE_INTEGER lastUpdate = {};
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (lastUpdate.QuadPart == 0 || qpcMs(lastUpdate, now) >= 250.0) {
        displayAvg = avgFps;
        displayMax = maxFps;
        displayMin = minFps;
        lastUpdate = now;
    }
}

// ====================== Input & Camera State (api.txt) ======================
// S6.2: keyboard/mouse state and the xr_get_* input API moved to
// xr_input.h/.cpp (single storage there). The WndProc updates input state
// through the xr_input_* helpers with the pre-S6.2 semantics.

// Camera state and xr_camera_* API: moved to xr_camera.h/.cpp (S6.1).
// The single camera instance (g_camera) is defined there and shared here.

// Loop callback (called each frame by WM_TIMER)
static void (*g_loopCallback)() = nullptr;

// Debug logging for canvas3d (disabled by default for performance)
#ifdef XR_DEBUG_3D
static int g_canvas3dDebugCallCount = 0;
static int g_canvas3dDebugRenderCount = 0;
static int g_canvas3dDebugPaintCount = 0;
static void canvas3dDebugLog(const char* msg) {
    g_canvas3dDebugCallCount++;
    std::ofstream f("canvas3d_debug.log", std::ios::app);
    if (f) {
        f << "[" << g_canvas3dDebugCallCount << "] " << msg << std::endl;
    }
}
#else
static void canvas3dDebugLog(const char*) {}
#endif

// S6.3a: trim/stripQuotes/parseColor/parseAnimation/resolveStylePath/
// applyDefaultStyles/parseXssFile/updateAnimation/updateButtonAnimations/
// applyButtonAnimation moved to xr_ui.cpp (UI module).
// S6.3b: paintRect/paintText/paintButton/paintBox/paintInput,
// calculateTextHeight and the shared UI font moved to xr_ui_gdi.cpp
// (GDI paint layer; per-call GDI objects stay create/delete-in-call).
// Forward declarations for 3D canvas rendering (defined later in the 3D module section)
static void renderCanvas3D(XRCanvas3DCommand& canvas);
static void paintCanvas3D(HDC dc, const XRCanvas3DCommand& canvas);

// ====================== Dynamic Interactive Bench (XFAWA_DYNAMIC_BENCH=1) ======================
// Automates a mouse/keyboard-style interactive session so camera-movement
// stutters and worst-case long frames are measurable headlessly. Phases run in
// sequence (10s each, override with XFAWA_DYN_SECS=N for all phases). Every
// frame is timestamped; per-phase FPS / 1%-low / P95 / P99 plus a stage
// breakdown are printed, and any frame over XFAWA_DYN_LONG_MS (default 16.7ms)
// is dumped immediately with its stage timing and camera pose.
//
//   static   : camera locked, no movement (steady-state baseline)
//   rotate   : continuous mouse-style yaw sweep
//   rotate+W : yaw sweep + holding W (forward) + small pitch bob
//   combo    : WASD box-strafe + mouse pan
//   keys     : rapid key-tap equivalent (dir toggle each frame)
//   drag     : mouse-drag style pan (yaw/pitch deltas, no translation)
//
// Frames are driven by the compiled codegen main loop (xr_poll_events ->
// xr_end_frame -> synchronous WM_PAINT), so this measures real interactive
// throughput including mesh readback stall + present swap.
enum DynBenchPhase {
    DYN_STATIC = 0,
    DYN_ROTATE,
    DYN_ROTATE_MOVE,
    DYN_COMBO,
    DYN_KEYS,
    DYN_DRAG,
    DYN_PHASE_COUNT
};
static const char* const g_dynPhaseName[DYN_PHASE_COUNT] = {
    "static", "rotate", "rotate+W", "combo", "keys", "drag"
};

struct DynBenchConfig {
    bool on = false;
    double secs[DYN_PHASE_COUNT] = { 10.0, 10.0, 10.0, 10.0, 10.0, 10.0 };
    double yawDegPerSec = 120.0;   // mouse-style rotation speed
    double movePerSec = 4.0;       // camera translation speed
    double pitchDeg = 8.0;         // pitch oscillation amplitude
    double longFrameMs = 16.7;     // frames above this are dumped as long frames
    DynBenchConfig() {
        struct EnvDouble { const char* name; double* dst; };
        static const EnvDouble table[] = {
            { "XFAWA_DYN_YAW_DPS", &yawDegPerSec },
            { "XFAWA_DYN_MOVE_PS", &movePerSec },
            { "XFAWA_DYN_PITCH",   &pitchDeg },
            { "XFAWA_DYN_LONG_MS", &longFrameMs },
        };
        for (const EnvDouble& e : table) {
            if (const char* v = getenv(e.name)) { *e.dst = atof(v); }
        }
        if (const char* s = getenv("XFAWA_DYN_SECS")) {
            double all = atof(s);
            if (all > 0.0) for (int i = 0; i < DYN_PHASE_COUNT; i++) secs[i] = all;
        }
        if (const char* d = getenv("XFAWA_DYNAMIC_BENCH")) {
            on = d && atoi(d) != 0;
        }
    }
};
static const DynBenchConfig g_dynCfg;
static bool g_dynStarted = false;
static double g_dynPhaseStartWall = 0.0;
static int g_dynPhase = DYN_STATIC;
static bool g_dynFinished = false;
static double g_dynCamMsLast = 0.0;

struct DynStageAcc {
    double camMs = 0, cullMs = 0, meshMs = 0, marchMs = 0;
    double uploadMs = 0, drawMs = 0, readbackMs = 0, pboMapMs = 0;
    double presentUMs = 0, presentDMs = 0, backendMs = 0, waitMs = 0;
    double cacheLockMs = 0, rebuildMs = 0; int rebuildFrames = 0;
    double extractMs = 0; int extractFrames = 0;
    int fallbackFrames = 0; double fallbackMs = 0;
};
struct DynPhaseStats {
    std::vector<double> frameMs;
    DynStageAcc st;
    double maxFrameMs = 0;
    int frames = 0;
};
struct DynLongFrame {
    bool valid = false;
    int phase = -1, frameIdx = 0;
    double total = 0;
    DynStageAcc st;
    double extractMs = 0, rebuildMs = 0;
    double cam[3] = {0, 0, 0}, yaw = 0, pitch = 0;
};
static DynPhaseStats g_dynStats[DYN_PHASE_COUNT];
static DynLongFrame g_dynWorst;
static double g_dynStartupTotalMs = 0, g_dynStartupExtractMs = 0, g_dynStartupUploadMs = 0;
static int g_dynStartupFrames = 0;
// Frames that absorb the one-time background extraction cost. Not steady-state
// interactive cost, so excluded from phase stats (reported separately).
static int g_dynWarmupFrames = 0;
static double g_dynWarmupTotalMs = 0, g_dynWarmupExtractMs = 0, g_dynWarmupUploadMs = 0;
static double g_dynPrevFrameWall = 0;
static double g_dynPrevMeshRenderMs = 0, g_dynPrevBackendMs = 0;
static double g_dynPrevMarchMs = 0, g_dynPrevCullMs = 0;
static double g_dynPrevExtractMs = 0, g_dynPrevRebuildMs = 0, g_dynPrevCacheLockMs = 0;
static long long g_dynPrevUploads = 0, g_dynPrevReadbacks = 0;
static long long g_dynPrevRebuildFrames = 0, g_dynPrevExtractFrames = 0;
static int g_dynFrameIndex = 0;
static bool g_dynHeldW = false;
static double g_dynKeysDir = 0.0;
// Scene camera pose captured at the first bench frame (before any loop input is
// applied). Restored at bench start so the static phase is truly locked.
static float g_dynInitCamPos[3] = { 0, 1.6f, 5.0f };
static float g_dynInitCamYaw = 180.0f, g_dynInitCamPitch = 0.0f;

// Fwd decls (defined in the mesh-path section; called from WM_PAINT).
static void dynBenchFrameStart(double frameStartMs, double* outCamMs);
static void dynBenchFrameEnd(double frameStartMs, double frameEndMs, bool meshActive, const GLStageStats& gls);

// ====================== Dynamic Frame Profiler (XFAWA_PROFILE_DYNAMIC=1) ======================
// Measurement-only, opt-in. Default off → runtime byte-identical to the current
// build (every check below is a constant false). When on, records per-frame CPU
// stage timings + mesh dynamic state + a frame classification, logs one raw line
// per frame, and prints P50/P90/P95/P99/MAX + class counts at exit.
// GPU wall-clock time cannot be measured on this GL 1.1/GDI software context
// (no GL_EXT_timer_query / ARB_timer_query), so stage timings are CPU call times
// only; GPU time is marked "无法直接测量" in the report.
static bool g_dynProfileOn = []() {
    const char* v = getenv("XFAWA_PROFILE_DYNAMIC");
    return v && atoi(v) != 0;
}();

enum DynFrameClass {
    DF_STATIC = 0,       // no camera motion, clean frame
    DF_CAMERA_ROT,       // camera rotated only (yaw/pitch, mouse look)
    DF_CAMERA_POS,       // camera translated only (WASD / keys move)
    DF_CAMERA_MIX,       // rotation + translation
    DF_MESH_REBUILD,     // acceleration rebuild this frame
    DF_MESH_EXTRACT,     // mesh extraction ran this frame
    DF_PRESENT_WAIT,     // Present upload+swap > 6 ms (GPU busy / swap stall)
    DF_READBACK_WAIT,    // glReadPixels+PBO stall > 6 ms
    DF_OTHER             // non-mesh fallback frame
};
static const char* const g_dynClsName[] = {
    "STATIC", "CAMERA_ROT", "CAMERA_POS", "CAMERA_MIX",
    "MESH_REBUILD", "MESH_EXTRACT", "PRESENT_WAIT", "READBACK_WAIT", "OTHER"
};

struct DynFrameRecord {
    // markers (CPU wall-clock ms via QPC)
    double tSubmitStart = 0, tSubmitEnd = 0;
    double tDrawStart = 0, tDrawEnd = 0;
    double tReadbackStart = 0, tReadbackEnd = 0;
    double tPresentStart = 0, tPresentEnd = 0;
    double tFrameEnd = 0;
    // CPU stage times (deltas of the frame profile accumulators / GL stage stats)
    double totalMs = 0;
    double camMs = 0;          // loop-callback camera update (real mouse-look path)
    double updateMs = 0;       // updateButtonAnimations (UI)
    double rebuildMs = 0;      // SDFModel::RebuildAcceleration
    double cacheLockMs = 0;    // render-thread wait on g_meshCacheMutex
    double cullMs = 0;         // frustum cull + raster list build
    double meshRenderMs = 0;   // RenderMeshes total (upload + draw + readback)
    double uploadMs = 0;       // VBO/IBO glBufferData
    double drawMs = 0;         // glDrawElements loop
    double readbackMs = 0;     // glReadPixels sync + flip
    double pboMapWaitMs = 0;   // glMapBuffer stall (GetMeshPixels)
    double blitMs = 0;         // meshPathBlitToDIB (240x180 -> window DIB)
    double compositeMs = 0;    // compositing (2D canvases + mesh/march blit into DIB)
    double gdiMs = 0;          // GDI 2D element painting
    double backendMs = 0;      // SetPixelSource + Present (upload + quad + SwapBuffers)
    double presentUploadMs = 0;
    double presentDrawMs = 0;
    double presentQuadMs = 0;
    double presentFlushMs = 0;
    double presentSwapMs = 0;
    double aaPassMs = 0;       // T6: GPU AA passes (FXAA / SMAA only)
    double xaaGpuMs = 0;       // T6: XAA pass GPU time (GL_TIME_ELAPSED)
    double resolveMs = 0;      // T6: MSAA blit-resolve (MeshFBO → resolveFBO)
    double marchMs = 0;        // legacy march fallback
    double waitMs = 0;         // readbackMs + pboMapWaitMs + cacheLockMs
    double fsrEasuMs = 0;      // T2 mesh-FSR EASU kernel time
    double fsrRcasMs = 0;      // T2 mesh-FSR RCAS kernel time
    // mesh dynamic state
    bool meshActive = false;
    bool cameraChanged = false;
    int camAxis = 0;              // bitmask: 1=yaw, 2=pitch, 4=pos (for CAMERA_ROT/POS/MIX)
    float posX = 0, posY = 0, posZ = 0, yaw = 0, pitch = 0;
    int visibleChunks = 0;
    long long visibleTris = 0;
    bool rebuildTriggered = false;
    bool extractTriggered = false;
    bool extractInFlight = false;   // async extraction requested this frame
    bool extractCompleted = false;  // pending -> ready transition this frame
    bool meshVersionChanged = false;
    long long uploads = 0;
    long long readbacks = 0;
    int cls = DF_OTHER;
};
static DynFrameRecord g_dynRec;
static int g_dynFrameSeq = 0;
static double g_dynCamUpdateMs = 0.0;      // loop-callback time (WM_TIMER)
static double g_dynBlitMs = 0.0;           // meshPathBlitToDIB wall time (WM_PAINT)
static double g_dynFsrEasuMs = 0.0;        // T2 mesh-FSR EASU kernel time (WM_PAINT)
static double g_dynFsrRcasMs = 0.0;        // T2 mesh-FSR RCAS kernel time (WM_PAINT)
static uint64_t g_dynMeshVersion = 0;      // canvas.sdfModel.version (meshPathRenderFrame)
static uint64_t g_dynPrevMeshVersion = 0;
static bool g_dynPrevPending = false;      // previous frame had async extract in flight
static std::vector<double> g_dynTotalV, g_dynMeshV, g_dynDrawV, g_dynReadbackV,
                           g_dynBlitV, g_dynPresentV, g_dynCpuV,
                           g_dynFsrEasuV, g_dynFsrRcasV;
static long long g_dynClsCount[DF_OTHER + 1] = {};

// Per-class sample series: one vector per metric per class, so the summary can
// report P50/P90/P95/P99/MAX separately for STATIC vs CAMERA_* vs wait classes.
struct DynClsSeries {
    std::vector<double> total, mesh, draw, readback, blit, present, cpu;
    std::vector<double> update, rebuild, cacheLock, cull, upload, pboMap,
                        composite, gdi, presentU, presentD, presentQ, presentF, presentS,
                        backend, march, wait;
    std::vector<double> fsrEasu, fsrRcas;  // T2 mesh-FSR stage times
};
static DynClsSeries g_dynClsSeries[DF_OTHER + 1];

// Frame-profile accumulators snapshot from the previous frame (for per-frame deltas)
static double g_dynPPrevUpdateMs = 0, g_dynPPrevRebuildMs = 0, g_dynPPrevCacheLockMs = 0;
static double g_dynPPrevCullMs = 0, g_dynPPrevMeshRenderMs = 0, g_dynPPrevMarchMs = 0;
static double g_dynPPrevBackendMs = 0, g_dynPPrevCompositeMs = 0, g_dynPPrevGdiMs = 0;
static double g_dynPPrevExtractMs = 0;
static long long g_dynPPrevUploads = 0, g_dynPPrevReadbacks = 0;
static long long g_dynPPrevExtractFrames = 0, g_dynPPrevRebuildFrames = 0;
static long long g_dynPPrevChunks = 0, g_dynPPrevTris = 0;
static bool g_dynPPrevCamActive = false;
static float g_dynPPrevPos[3] = {0, 0, 0};
static float g_dynPPrevYaw = 0, g_dynPPrevPitch = 0;

// Defined after the mesh-path globals (they reference g_frameProfile /
// g_meshPathPending / g_meshPathActiveThisFrame, declared below).
static void dynProfileFrameBegin(double frameStartMs);
static void dynProfileFrameEnd(double frameStartMs, double frameEndMs, bool meshActive,
                               const GLStageStats& gls);

static double dynProfPct(const std::vector<double>& v, double p) {
    if (v.empty()) return 0.0;
    std::vector<double> s = v;
    std::sort(s.begin(), s.end());
    double idx = p * (double)(s.size() - 1);
    size_t lo = (size_t)floor(idx), hi = (size_t)ceil(idx);
    if (lo == hi) return s[lo];
    return s[lo] + (s[hi] - s[lo]) * (idx - (double)lo);
}
static double dynProfMax(const std::vector<double>& v) {
    double m = 0;
    for (double x : v) if (x > m) m = x;
    return m;
}
static double dynProfAvg(const std::vector<double>& v) {
    if (v.empty()) return 0.0;
    double s = 0;
    for (double x : v) s += x;
    return s / (double)v.size();
}

static void dynProfilePrintSummary() {
    if (!g_dynProfileOn) return;

    // Statistics file (also echoed to stdout). Append so multiple scenes can
    // accumulate into one file; a header separates each run.
    const char* statPath = "dyn_profile_report.txt";
    FILE* f = fopen(statPath, "a");
    if (!f) f = stdout;
    char ts[64] = {0};
    SYSTEMTIME st;
    GetLocalTime(&st);
    sprintf_s(ts, "%04d-%02d-%02d %02d:%02d:%02d",
              st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);

    std::string out;
    char buf[512];
    sprintf_s(buf, "\n[DynProf] ===== Dynamic Frame Profiler Summary (%d frames) @ %s =====\n",
              g_dynFrameSeq, ts);
    out += buf;

    // Overall table: all frames
    const struct { const char* name; const std::vector<double>& v; } rows[] = {
        { "total frame", g_dynTotalV },
        { "RenderMeshes", g_dynMeshV },
        { "Draw", g_dynDrawV },
        { "Readback(+PBO)", g_dynReadbackV },
        { "Blit", g_dynBlitV },
        { "Present", g_dynPresentV },
        { "CPU update", g_dynCpuV },
        { "FSR EASU", g_dynFsrEasuV },
        { "FSR RCAS", g_dynFsrRcasV },
    };
    out += "  ---- all frames (ms) ----\n";
    for (const auto& row : rows) {
        sprintf_s(buf, "  %-16s AVG=%7.3f P50=%7.3f P90=%7.3f P95=%7.3f P99=%7.3f MAX=%7.3f\n",
                  row.name, dynProfAvg(row.v), dynProfPct(row.v, 0.50), dynProfPct(row.v, 0.90),
                  dynProfPct(row.v, 0.95), dynProfPct(row.v, 0.99), dynProfMax(row.v));
        out += buf;
    }

    // Per-class breakdown: for every class with samples, print its own
    // percentile table so STATIC vs CAMERA_* vs wait-class cost is separated.
    out += "  ---- per-class (ms) ----\n";
    for (int i = 0; i <= DF_OTHER; i++) {
        const DynClsSeries& cs = g_dynClsSeries[i];
        if (cs.total.empty()) continue;
        double pct = 100.0 * (double)cs.total.size() / (double)g_dynFrameSeq;
        sprintf_s(buf, "  [%s] frames=%zu (%.1f%%)\n", g_dynClsName[i], cs.total.size(), pct);
        out += buf;
        const struct { const char* name; const std::vector<double>& v; } crows[] = {
            { "  total", cs.total },
            { "  RenderMeshes", cs.mesh },
            { "  Draw", cs.draw },
            { "  Readback(+PBO)", cs.readback },
            { "  Blit", cs.blit },
            { "  Present", cs.present },
            { "  CPU update", cs.cpu },
        };
        for (const auto& row : crows) {
            sprintf_s(buf, "    %-16s AVG=%7.3f P50=%7.3f P90=%7.3f P95=%7.3f P99=%7.3f MAX=%7.3f\n",
                      row.name, dynProfAvg(row.v), dynProfPct(row.v, 0.50), dynProfPct(row.v, 0.90),
                      dynProfPct(row.v, 0.95), dynProfPct(row.v, 0.99), dynProfMax(row.v));
            out += buf;
        }
        // Stage-average breakdown for this class: which stage dominates
        const struct { const char* name; const std::vector<double>& v; } srows[] = {
            { "update", cs.update },
            { "rebuild", cs.rebuild },
            { "cacheLock", cs.cacheLock },
            { "cull", cs.cull },
            { "upload", cs.upload },
            { "readback", cs.readback },
            { "pboMap", cs.pboMap },
            { "blit", cs.blit },
            { "composite", cs.composite },
            { "gdi", cs.gdi },
            { "presentU", cs.presentU },
            { "presentD", cs.presentD },
            { "presentQ", cs.presentQ },
            { "presentF", cs.presentF },
            { "presentS", cs.presentS },
            { "backend", cs.backend },
            { "march", cs.march },
            { "wait", cs.wait },
            { "fsrEasu", cs.fsrEasu },
            { "fsrRcas", cs.fsrRcas },
        };
        sprintf_s(buf, "    stage AVG:");
        out += buf;
        for (const auto& row : srows) {
            sprintf_s(buf, " %s=%.2f", row.name, dynProfAvg(row.v));
            out += buf;
        }
        out += "\n";
    }

    sprintf_s(buf, "  class counts:");
    out += buf;
    for (int i = 0; i <= DF_OTHER; i++) {
        sprintf_s(buf, " %s=%lld", g_dynClsName[i], g_dynClsCount[i]);
        out += buf;
    }
    out += "\n";
    out += "[DynProf] =============================================================\n";

    fwrite(out.c_str(), 1, out.size(), f);
    printf("%s", out.c_str());
    fflush(stdout);
    if (f != stdout) {
        fclose(f);
        printf("[DynProf] statistics written to %s\n", statPath);
        fflush(stdout);
    }
}

// ====================== Profiler ======================
static bool frameProfileEnabled() {
    static const bool enabled = []() {
        const char* v = getenv("XFAWA_PROFILE_FRAME");
        if (v && atoi(v) != 0) return true;
        const char* d = getenv("XFAWA_DETAILED_PROFILE");
        return d && atoi(d) != 0;
    }();
    return enabled || g_dynCfg.on || g_dynProfileOn;
}

struct XRProfiler {
    double frameTimeMs = 0;
    double cpuRenderMs = 0;
    double frustumCullMs = 0;
    double sdfBuildMs = 0;
    double tileRenderMs = 0;
    double compositingMs = 0;
    double gdiPaintMs = 0;
    double backendMs = 0;
    double backendGpuMs = 0; // GPU time measured via GL timer query
    // P6 mesh main path stats
    double meshRenderMs = 0;   // per-frame chunk cull + GL raster + readback
    double meshExtractMs = 0;  // one-time chunked extraction (accumulated once)
    int chunksTotal = 0;       // chunks extracted (latest)
    int chunksVisible = 0;     // accumulated per frame
    long long trisTotal = 0;   // triangles extracted (latest)
    long long trisDrawn = 0;   // accumulated per frame

    // Fine-grained frame stage breakdown (XFAWA_PROFILE_FRAME=1)
    double updateMs = 0;       // updateButtonAnimations (UI)
    double rebuildMs = 0;      // SDFModel::RebuildAcceleration (scene update)
    double canvasMs = 0;       // non-scene 3D canvas renders (renderCanvas3D)
    double marchMs = 0;        // legacy march fallback / selftest march
    double cullBuildMs = 0;    // mesh path: camera/frustum + chunk cull + raster list build
    double skyFillMs = 0;      // T5: meshPathFillSky CPU gradient per frame
    double meshUploadMs = 0;   // VBO/IBO glBufferData uploads
    double meshDrawMs = 0;     // glDrawElements loop
    double meshReadbackMs = 0; // glReadPixels (CPU/GPU sync) + flip
    double blitMs = 0;         // meshPathBlitToDIB CPU upscale (nearest/bilinear) into DIB
    double fsrEasuMs = 0;      // T2 mesh-FSR EASU kernel (GPU)
    double fsrRcasMs = 0;      // T2 mesh-FSR RCAS kernel (GPU)
    double presentUploadMs = 0;// full-frame texture upload (GL backend)
    double presentDrawMs = 0;  // fullscreen quad + SwapBuffers
    double presentQuadMs = 0;  // T5: fullscreen quad draw only
    double presentFlushMs = 0; // T5: glFlush only
    double presentSwapMs = 0;  // T5: SwapBuffers wall time only
    double presentClearMs = 0; // T5: glClear (empty-frame microbench) only
    double aaPassMs = 0;       // T6: GPU AA passes (FXAA / SMAA only)
    double xaaGpuMs = 0;       // T6: XAA pass GPU time (GL_TIME_ELAPSED)
    double resolveMs = 0;      // T6: MSAA blit-resolve (MeshFBO → resolveFBO)
    double cacheLockMs = 0;    // render-thread wait on g_meshCacheMutex (vs extractor)
    long long extractFrames = 0;  // frames that ran a (sync) extraction
    long long rebuildFrames = 0;  // frames that rebuilt acceleration
    long long uploads = 0;        // mesh VBO/IBO uploads per frame
    long long readbacks = 0;      // glReadPixels calls per frame
    double meshFrameMs = 0;       // frameTimeMs summed over mesh-active frames
    long long meshActiveFrames = 0;
    double cleanFrameMs = 0;      // frameTimeMs summed over clean steady frames
    long long cleanFrames = 0;    // frames with no extraction and no GPU upload
    double maxFrameMs = 0;        // worst single frame
    double maxMeshRenderMs = 0;   // worst mesh render stage
    double maxBackendMs = 0;      // worst backend (present) stage

    long long totalRays = 0;
    long long totalSteps = 0;
    long long maxSteps = 0;
    long long totalSDFCalls = 0;
    long long totalNormalSDFs = 0;
    long long totalClosestSearches = 0;
    long long totalHits = 0;

    int objectsTotal = 0;
    int objectsVisible = 0;
    int frameCount = 0;

    void reset() {
        frameTimeMs = cpuRenderMs = frustumCullMs = sdfBuildMs = 0;
        tileRenderMs = compositingMs = gdiPaintMs = backendMs = 0;
        meshRenderMs = meshExtractMs = 0;
        updateMs = rebuildMs = canvasMs = marchMs = cullBuildMs = skyFillMs = 0;
        meshUploadMs = meshDrawMs = meshReadbackMs = blitMs = 0;
        fsrEasuMs = fsrRcasMs = 0;
        presentUploadMs = presentDrawMs = 0;
        presentQuadMs = presentFlushMs = presentSwapMs = presentClearMs = 0;
        aaPassMs = 0;
        resolveMs = 0;
        cacheLockMs = 0;
        extractFrames = rebuildFrames = uploads = readbacks = 0;
        meshFrameMs = 0; meshActiveFrames = 0;
        cleanFrameMs = 0; cleanFrames = 0;
        maxFrameMs = maxMeshRenderMs = maxBackendMs = 0;
        totalRays = totalSteps = maxSteps = totalSDFCalls = 0;
        totalNormalSDFs = totalClosestSearches = totalHits = 0;
        objectsTotal = objectsVisible = 0;
        chunksTotal = chunksVisible = 0;
        trisTotal = trisDrawn = 0;
        frameCount = 0;
    }

    void accumulate(const XRProfiler& o) {
        frameTimeMs += o.frameTimeMs; cpuRenderMs += o.cpuRenderMs;
        frustumCullMs += o.frustumCullMs; sdfBuildMs += o.sdfBuildMs;
        tileRenderMs += o.tileRenderMs; compositingMs += o.compositingMs;
        gdiPaintMs += o.gdiPaintMs; backendMs += o.backendMs;
        meshRenderMs += o.meshRenderMs; meshExtractMs += o.meshExtractMs;
        updateMs += o.updateMs; rebuildMs += o.rebuildMs;
        canvasMs += o.canvasMs; marchMs += o.marchMs; cullBuildMs += o.cullBuildMs;
        skyFillMs += o.skyFillMs;
        meshUploadMs += o.meshUploadMs; meshDrawMs += o.meshDrawMs;
        meshReadbackMs += o.meshReadbackMs;
        blitMs += o.blitMs;
        fsrEasuMs += o.fsrEasuMs;
        fsrRcasMs += o.fsrRcasMs;
        presentUploadMs += o.presentUploadMs; presentDrawMs += o.presentDrawMs;
        presentQuadMs += o.presentQuadMs; presentFlushMs += o.presentFlushMs;
        presentSwapMs += o.presentSwapMs; presentClearMs += o.presentClearMs;
        aaPassMs += o.aaPassMs;
        xaaGpuMs += o.xaaGpuMs;
        resolveMs += o.resolveMs;
        cacheLockMs += o.cacheLockMs;
        extractFrames += o.extractFrames; rebuildFrames += o.rebuildFrames;
        uploads += o.uploads; readbacks += o.readbacks;
        meshFrameMs += o.meshFrameMs; meshActiveFrames += o.meshActiveFrames;
        cleanFrameMs += o.cleanFrameMs; cleanFrames += o.cleanFrames;
        if (o.maxFrameMs > maxFrameMs) maxFrameMs = o.maxFrameMs;
        if (o.maxMeshRenderMs > maxMeshRenderMs) maxMeshRenderMs = o.maxMeshRenderMs;
        if (o.maxBackendMs > maxBackendMs) maxBackendMs = o.maxBackendMs;
        totalRays += o.totalRays; totalSteps += o.totalSteps;
        if (o.maxSteps > maxSteps) maxSteps = o.maxSteps;
        totalSDFCalls += o.totalSDFCalls; totalNormalSDFs += o.totalNormalSDFs;
        totalClosestSearches += o.totalClosestSearches; totalHits += o.totalHits;
        objectsTotal += o.objectsTotal; objectsVisible += o.objectsVisible;
        chunksTotal = o.chunksTotal; trisTotal = o.trisTotal;
        chunksVisible += o.chunksVisible; trisDrawn += o.trisDrawn;
        frameCount += o.frameCount;
    }

    void printReport() const {
        if (frameCount == 0) return;
        double n = (double)frameCount;
        const char* hdr = "\n========== xfawaPL Profiler Report ==========\n";
        char buf[4096]; int o = 0;
        o += snprintf(buf+o, sizeof(buf)-o, hdr);
        o += snprintf(buf+o, sizeof(buf)-o, "Frames: %d\n", frameCount);
        o += snprintf(buf+o, sizeof(buf)-o, "\n--- Timing (ms/frame avg) ---\n");
        o += snprintf(buf+o, sizeof(buf)-o, "  Frame Total:      %8.3f ms  (%6.1f FPS)\n", frameTimeMs/n, 1000.0/(frameTimeMs/n));
        o += snprintf(buf+o, sizeof(buf)-o, "  CPU Render:       %8.3f ms  (%5.1f%%)\n", cpuRenderMs/n, cpuRenderMs/frameTimeMs*100);
        o += snprintf(buf+o, sizeof(buf)-o, "    Frustum Cull:   %8.3f ms  (%5.1f%%)\n", frustumCullMs/n, frustumCullMs/cpuRenderMs*100);
        o += snprintf(buf+o, sizeof(buf)-o, "    SDF Build:      %8.3f ms  (%5.1f%%)\n", sdfBuildMs/n, sdfBuildMs/cpuRenderMs*100);
        o += snprintf(buf+o, sizeof(buf)-o, "    Tile Render:    %8.3f ms  (%5.1f%%)\n", tileRenderMs/n, tileRenderMs/cpuRenderMs*100);
        o += snprintf(buf+o, sizeof(buf)-o, "  Compositing:      %8.3f ms  (%5.1f%%)\n", compositingMs/n, compositingMs/frameTimeMs*100);
        o += snprintf(buf+o, sizeof(buf)-o, "  GDI Paint:        %8.3f ms  (%5.1f%%)\n", gdiPaintMs/n, gdiPaintMs/frameTimeMs*100);
        o += snprintf(buf+o, sizeof(buf)-o, "  Backend (GL):     %8.3f ms  (%5.1f%%)\n", backendMs/n, backendMs/frameTimeMs*100);
        o += snprintf(buf+o, sizeof(buf)-o, "\n--- Ray March Stats (per frame avg) ---\n");
        o += snprintf(buf+o, sizeof(buf)-o, "  Total Rays:       %8.0f\n", totalRays/n);
        o += snprintf(buf+o, sizeof(buf)-o, "  Total Hits:       %8.0f  (%5.1f%%)\n", totalHits/n, (double)totalHits/totalRays*100);
        o += snprintf(buf+o, sizeof(buf)-o, "  Total Steps:      %8.0f\n", totalSteps/n);
        o += snprintf(buf+o, sizeof(buf)-o, "  Max Steps:        %8lld\n", maxSteps);
        o += snprintf(buf+o, sizeof(buf)-o, "  Avg Steps/Ray:    %8.1f\n", (double)totalSteps/totalRays);
        o += snprintf(buf+o, sizeof(buf)-o, "  SDF Calls:        %8.0f  (%.1f per ray)\n", totalSDFCalls/n, (double)totalSDFCalls/totalRays);
        o += snprintf(buf+o, sizeof(buf)-o, "  Normal SDFs:      %8.0f  (%.1f per hit)\n", totalNormalSDFs/n, (double)totalNormalSDFs/totalHits);
        o += snprintf(buf+o, sizeof(buf)-o, "  Closest Searches: %8.0f\n", totalClosestSearches/n);
        o += snprintf(buf+o, sizeof(buf)-o, "\n--- Frustum Culling ---\n");
        o += snprintf(buf+o, sizeof(buf)-o, "  Objects Total:    %8d\n", objectsTotal/frameCount);
        o += snprintf(buf+o, sizeof(buf)-o, "  Objects Visible:  %8d  (%5.1f%%)\n", objectsVisible/frameCount, (double)objectsVisible/objectsTotal*100);
        if (chunksTotal > 0) {
            o += snprintf(buf+o, sizeof(buf)-o, "\n--- P6 Mesh Path ---\n");
            o += snprintf(buf+o, sizeof(buf)-o, "  Mesh Render:      %8.3f ms  (%5.1f%%)\n", meshRenderMs/n, meshRenderMs/frameTimeMs*100);
            o += snprintf(buf+o, sizeof(buf)-o, "  Mesh Extract(once): %.1f ms\n", meshExtractMs);
            o += snprintf(buf+o, sizeof(buf)-o, "  Chunks Total:     %8d\n", chunksTotal);
            o += snprintf(buf+o, sizeof(buf)-o, "  Chunks Visible:   %8d  (%5.1f%%)\n", chunksVisible/frameCount, (double)chunksVisible/chunksTotal/frameCount*100);
            o += snprintf(buf+o, sizeof(buf)-o, "  Tris Total:       %8lld\n", trisTotal);
            o += snprintf(buf+o, sizeof(buf)-o, "  Tris Drawn:       %8.0f\n", (double)trisDrawn/n);
        }
        if (frameProfileEnabled()) {
            o += snprintf(buf+o, sizeof(buf)-o, "\n--- Frame Stage Breakdown (avg over %lld frames, %.1f%% = of frame) ---\n", (long long)frameCount, 100.0);
            o += snprintf(buf+o, sizeof(buf)-o, "  Scene Update:     %8.3f ms\n", updateMs/n);
            o += snprintf(buf+o, sizeof(buf)-o, "  RebuildAccel:     %8.3f ms  [%lld frames]\n", rebuildMs/n, rebuildFrames);
            o += snprintf(buf+o, sizeof(buf)-o, "  March Fallback:   %8.3f ms\n", marchMs/n);
            o += snprintf(buf+o, sizeof(buf)-o, "  Canvas Render:    %8.3f ms\n", canvasMs/n);
            o += snprintf(buf+o, sizeof(buf)-o, "  Mesh Cull/Raster: %8.3f ms  (%5.1f%%)\n", cullBuildMs/n, cullBuildMs/frameTimeMs*100);
            o += snprintf(buf+o, sizeof(buf)-o, "  Mesh Upload:      %8.3f ms  (%5.1f%%)  [%lld uploads]\n", meshUploadMs/n, meshUploadMs/frameTimeMs*100, uploads);
            o += snprintf(buf+o, sizeof(buf)-o, "  Mesh Draw:        %8.3f ms  (%5.1f%%)\n", meshDrawMs/n, meshDrawMs/frameTimeMs*100);
            o += snprintf(buf+o, sizeof(buf)-o, "  Mesh Readback:    %8.3f ms  (%5.1f%%)  [%lld sync]\n", meshReadbackMs/n, meshReadbackMs/frameTimeMs*100, readbacks);
            o += snprintf(buf+o, sizeof(buf)-o, "  Mesh Sky Fill:    %8.3f ms  (%5.1f%%)\n", skyFillMs/n, skyFillMs/frameTimeMs*100);
            o += snprintf(buf+o, sizeof(buf)-o, "  Mesh Blit:        %8.3f ms  (%5.1f%%)\n", blitMs/n, blitMs/frameTimeMs*100);
            o += snprintf(buf+o, sizeof(buf)-o, "  Mesh FSR EASU:    %8.3f ms  (%5.1f%%)\n", fsrEasuMs/n, fsrEasuMs/frameTimeMs*100);
            o += snprintf(buf+o, sizeof(buf)-o, "  Mesh FSR RCAS:    %8.3f ms  (%5.1f%%)\n", fsrRcasMs/n, fsrRcasMs/frameTimeMs*100);
            o += snprintf(buf+o, sizeof(buf)-o, "  Compositing:      %8.3f ms  (%5.1f%%)\n", compositingMs/n, compositingMs/frameTimeMs*100);
            o += snprintf(buf+o, sizeof(buf)-o, "  GDI Paint:        %8.3f ms  (%5.1f%%)\n", gdiPaintMs/n, gdiPaintMs/frameTimeMs*100);
            o += snprintf(buf+o, sizeof(buf)-o, "  Present Upload:   %8.3f ms  (%5.1f%%)\n", presentUploadMs/n, presentUploadMs/frameTimeMs*100);
            o += snprintf(buf+o, sizeof(buf)-o, "  Present Draw/Swap:%8.3f ms  (%5.1f%%)\n", presentDrawMs/n, presentDrawMs/frameTimeMs*100);
            o += snprintf(buf+o, sizeof(buf)-o, "    - Quad draw:    %8.3f ms\n", presentQuadMs/n);
            o += snprintf(buf+o, sizeof(buf)-o, "    - glFlush:      %8.3f ms\n", presentFlushMs/n);
            o += snprintf(buf+o, sizeof(buf)-o, "    - SwapBuffers:  %8.3f ms\n", presentSwapMs/n);
            o += snprintf(buf+o, sizeof(buf)-o, "    - glClear:      %8.3f ms\n", presentClearMs/n);
            o += snprintf(buf+o, sizeof(buf)-o, "    - AA Passes:    %8.3f ms  (T6 present)\n", aaPassMs/n);
            o += snprintf(buf+o, sizeof(buf)-o, "    - XAA GPU:      %8.3f ms  (GL_TIME_ELAPSED)\n", xaaGpuMs/n);
            o += snprintf(buf+o, sizeof(buf)-o, "    - MSAA Resolve: %8.3f ms  (T6)\n", resolveMs/n);
            o += snprintf(buf+o, sizeof(buf)-o, "  Other (overhead): %8.3f ms\n",
                          (frameTimeMs - updateMs - rebuildMs - canvasMs - marchMs -
                           cullBuildMs - meshUploadMs - meshDrawMs - meshReadbackMs - blitMs -
                           compositingMs - gdiPaintMs - presentUploadMs - presentDrawMs - aaPassMs - resolveMs) / n);
            o += snprintf(buf+o, sizeof(buf)-o, "  Max frame:        %8.3f ms   max mesh render: %8.3f ms   max backend: %8.3f ms\n",
                          maxFrameMs, maxMeshRenderMs, maxBackendMs);
            double steady = 0.0;
            if (cleanFrames > 0 && cleanFrameMs > 0) steady = cleanFrameMs / (double)cleanFrames;
            else if (meshActiveFrames > 0 && meshFrameMs > 0) {
                steady = (meshFrameMs - meshExtractMs) / (double)meshActiveFrames;
                if (steady < 0.0) steady = 0.0;
            }
            o += snprintf(buf+o, sizeof(buf)-o, "  Extraction:       %.1f ms over %lld frame(s)\n", meshExtractMs, extractFrames);
            o += snprintf(buf+o, sizeof(buf)-o, "  Steady-state mesh frame (no extract/upload): %8.3f ms  = %.1f FPS\n",
                          steady, steady > 0.0 ? 1000.0 / steady : 0.0);
            o += snprintf(buf+o, sizeof(buf)-o, "  Rebuild frames: %lld | GPU mesh uploads: %lld | glReadPixels syncs: %lld | mesh-active frames: %lld/%lld\n",
                          rebuildFrames, uploads, readbacks, meshActiveFrames, (long long)frameCount);
        }
        o += snprintf(buf+o, sizeof(buf)-o, "=============================================\n\n");
        if (!g_xrLogEnabled && !frameProfileEnabled()) return;
        printf("%s", buf);
        fflush(stdout);
        // Also write to file
        const char* profPath = "profiler_report.txt";
        FILE* f = fopen(profPath, "a");
        if (f) { fwrite(buf, 1, o, f); fclose(f); }
    }
};

static XRProfiler g_profiler;
static XRProfiler g_frameProfile;

// System-wide monotonic clock. QPC absolute values can differ across CPU cores
// on this machine (threads migrate between the long idle gaps of scenes without
// a loop{}), so phase budgeting must not compare QPC absolutes from different
// frames. GetTickCount64 is a single kernel tick shared by all cores.
__forceinline static double wallMs() {
    return (double)GetTickCount64();
}

// Backend-agnostic renderer (IRenderBackend)
static OpenGLBackend  g_glBackend;    // Display backend (OpenGL)
static CPUBackend     g_cpuBackend;   // Compute backend (CPU Reference)
#if XR_HAS_OPENCL
static OpenCLBackend  g_clBackend;    // Compute backend (OpenCL)
static bool           g_clAvailable = false;  // OpenCL init succeeded (mesh FSR usable)
#endif
static IRenderBackend* g_activeCompute  = &g_cpuBackend;  // Active compute backend
static IRenderBackend* g_activeDisplay  = &g_glBackend;   // Active display backend

// Forward declaration for CPU backend bridge
void renderMultiPrimitiveFrame(uint32_t* pixels, int width, int height,
                               const std::vector<XRSceneObject>& objects);

// ====================== P6 Mesh Main Path (forward decls) ======================
// Env-gated next-generation main path: the scene canvas SDF model is extracted
// to chunk meshes once (on version change) and the visible chunks are rasterized
// each frame via OpenGLBackend::RenderMeshes (single readback). Default (env
// unset) keeps the legacy march path unchanged.
struct MeshPathCache {
    std::unordered_map<uint64_t, Mesh> chunks;         // chunk id → extracted mesh
    std::vector<std::pair<uint64_t, Mesh*>> chunkList; // stable draw order
    uint64_t extractedVersion = 0;                     // sdfModel.version consumed
    uint64_t nextCookie = 1;                           // GPU buffer cache cookies
    int chunksTotal = 0;
    long long trisTotal = 0;
    double extractMs = 0;
};
static std::mutex g_meshCacheMutex;
static std::shared_ptr<MeshPathCache> g_meshCacheCurrent;  // published cache (shared_ptr keeps rasters alive)
static bool g_meshPathReady = false;
static bool g_meshPathEnabled = false;
static bool g_meshSelfTest = false;
static bool g_meshPathActiveThisFrame = false;
static const uint32_t* g_meshPathPixels = nullptr;
static int g_meshPathW = 0, g_meshPathH = 0;
static int g_benchFrames = 0;        // 0 = unlimited (XFAWA_BENCH_FRAMES)
static int g_benchFrameCounter = 0;
static bool g_benchClosed = false;   // guard against re-entry from queued WM_PAINTs

// ---- Test-assist (mesh A/B benchmark, S6.5-series): optional per-frame
// timing dump. Zero cost unless XFAWA_FRAME_TIMES_CSV is set. Rows are
// buffered in memory and flushed once at benchmark close / shutdown, so no
// per-frame I/O, no overlay, no extra synchronization. Never alters
// rendering; independent of XFAWA_PROFILE_FRAME (which enables blocking GPU
// timer-query readbacks and is therefore not usable for clean perf runs).
struct XrFrameCsvRow { long long seq; double wallMs; double frameMs; };
static bool g_frameCsvEnabled = false;
static char g_frameCsvPath[MAX_PATH] = {0};
static long long g_frameCsvSeq = 0;
static std::vector<XrFrameCsvRow> g_frameCsvRows;
static void xrFrameCsvFlush() {
    if (!g_frameCsvEnabled || g_frameCsvPath[0] == '\0') return;
    // One-shot: bench close and WM_DESTROY both flush; the second call must
    // not rewrite the file with an emptied buffer.
    g_frameCsvEnabled = false;
    if (g_frameCsvRows.empty()) return;
    FILE* f = fopen(g_frameCsvPath, "w");
    if (!f) return;
    fprintf(f, "seq,wall_ms,frame_ms\n");
    for (const XrFrameCsvRow& r : g_frameCsvRows) {
        fprintf(f, "%lld,%.3f,%.4f\n", r.seq, r.wallMs, r.frameMs);
    }
    fclose(f);
    g_frameCsvRows.clear();
}

static bool g_meshPathPending = false;  // background extraction in flight (skip march fallback)
static bool g_meshPresentPending = false; // render-ahead: DIB holds a composite waiting to be presented
// Legacy march sky gradient, reproduced per-pixel in the mesh path so the GL
// clear (black) reads as the same dark->light vertical ramp as the OpenCL
// march background (OpenCLBackend renderMultiPrimitiveFrame). t is driven by
// the normalized world ray direction: t = 0.5*(rd.y+1); r=(1-t)*.10+t*.32,
// g=(1-t)*.10+t*.48, b=(1-t)*.18+t*.68. Truncation matches the march exactly.
static uint32_t meshPathSkyColor(const Vec3& rd) {
    const float t = 0.5f * (rd.y + 1.0f);
    const float sr = (1.0f - t) * 0.10f + t * 0.32f;
    const float sg = (1.0f - t) * 0.10f + t * 0.48f;
    const float sb = (1.0f - t) * 0.18f + t * 0.68f;
    const int ir = (int)(sr * 255.0f);
    const int ig = (int)(sg * 255.0f);
    const int ib = (int)(sb * 255.0f);
    return (0xFFu << 24) | ((uint32_t)ir << 16) | ((uint32_t)ig << 8) | (uint32_t)ib;
}

// Legacy sky gradient at pixel (x,y), using the same look_at ray basis as the
// march (svec = norm(cross(forward,up)), uvec = cross(svec,forward)).
static uint32_t meshPathSkyAt(const Vec3& svec, const Vec3& uvec, const Vec3& forward,
                              float tanHalf, float aspect, float invW, float invH,
                              int x, int y) {
    const float ndc_x = (2.0f * ((float)x + 0.5f) * invW - 1.0f) * aspect * tanHalf;
    const float ndc_y = (1.0f - 2.0f * ((float)y + 0.5f) * invH) * tanHalf;
    const Vec3 rd = vec3_norm(vec3_add(vec3_add(vec3_scale(svec, ndc_x),
                                                vec3_scale(uvec, ndc_y)),
                                       forward));
    return meshPathSkyColor(rd);
}

// Fill the mesh-path frame buffer's background pixels (GL clear = exactly
// 0xFF000000, since lit mesh pixels are always well above black) with the
// legacy gradient sky. Output goes into `dst` (owned by the mesh path) so the
// backend's internal pixel buffer is never aliased.
static void meshPathFillSky(const Vec3& forward, float fovDeg, float aspect,
                            int rw, int rh, const uint32_t* src, uint32_t* dst) {
    const Vec3 up = {0.0f, 1.0f, 0.0f};
    const Vec3 svec = vec3_norm(vec3_cross(forward, up));
    const Vec3 uvec = vec3_cross(svec, forward);
    const float tanHalf = tanf(fovDeg * 3.14159265f / 360.0f);
    const float invW = 1.0f / rw, invH = 1.0f / rh;
    // Pre-compute sky colour once per row.  The gradient is a vertical ramp;
    // ray.y depends only on y, so the colour at the row centre is
    // representative of the entire row (error < 5 % at FOV 90°).
    const int cx = rw >> 1;
    const int rowSkyCount = rh;
    // Use a small stack buffer for rows up to 4096; larger falls back to per-pixel.
    uint32_t rowSkyBuf[4096];
    const bool useRowLUT = rh <= 4096;
    uint32_t* rowSky = useRowLUT ? rowSkyBuf : nullptr;
    if (useRowLUT) {
        for (int y = 0; y < rh; y++) {
            rowSky[y] = meshPathSkyAt(svec, uvec, forward, tanHalf, aspect,
                                      invW, invH, cx, y) & 0x00FFFFFFu;
        }
    }
    for (int y = 0; y < rh; y++) {
        const uint32_t sky = useRowLUT ? rowSky[y]
            : (meshPathSkyAt(svec, uvec, forward, tanHalf, aspect,
                             invW, invH, cx, y) & 0x00FFFFFFu);
        for (int x = 0; x < rw; x++) {
            const size_t i = (size_t)y * rw + x;
            uint32_t px = src[i];
            if ((px & 0x00FFFFFFu) == 0) {
                px = sky;
            }
            dst[i] = px;
        }
    }
}

// Scratch buffer for the sky-applied frame published as g_meshPathPixels.
static std::vector<uint32_t> g_meshSkyPixels;

// ====================== Launch Diagnostic (XFAWA_DIAG_LAUNCH=1) ======================
// S2: implementation (state, marks, report writer and the extern "C" hooks
// consumed by the OpenGL backend) moved to xr_diag_launch.cpp. The runtime only
// forwards its mark points and computes the mesh-path flags for the report.
// Default off → every hook stays a no-op and the render pipeline is unchanged.
// S6.4b: diagMarkWindowCreated forwarder removed — window creation calls
// xf_diag_mark_window_created directly from xr_window.cpp.
static void diagMarkPaint() { xf_diag_mark_paint(); }
static void diagMarkMeshFrame(bool ok) { xf_diag_mark_mesh_frame(ok); }

static bool meshPathEnabled();
static bool meshPathOverlapEnabled();

static void diagPrintReport() {
    xf_diag_print_report(meshPathEnabled(), meshPathOverlapEnabled());
}

// ====================== Dynamic Frame Profiler (definitions) ======================
// Called at the top of WM_PAINT: snapshot camera + frame-profile accumulators.
static void dynProfileFrameBegin(double frameStartMs) {
    g_dynRec = DynFrameRecord();
    g_dynFrameSeq++;
    g_dynRec.tSubmitStart = frameStartMs;
    g_dynRec.camMs = g_dynCamUpdateMs;
    g_dynCamUpdateMs = 0.0;
    // Camera-change detection vs the previous frame's snapshot
    int camAxis = 0;
    if (g_camera.active) {
        if (g_camera.yaw != g_dynPPrevYaw) camAxis |= 1;
        if (g_camera.pitch != g_dynPPrevPitch) camAxis |= 2;
        if (g_camera.posX != g_dynPPrevPos[0] || g_camera.posY != g_dynPPrevPos[1] ||
            g_camera.posZ != g_dynPPrevPos[2]) camAxis |= 4;
    }
    g_dynRec.camAxis = camAxis;
    g_dynRec.cameraChanged =
        g_camera.active != g_dynPPrevCamActive || camAxis != 0;
    g_dynRec.posX = g_camera.posX; g_dynRec.posY = g_camera.posY; g_dynRec.posZ = g_camera.posZ;
    g_dynRec.yaw = g_camera.yaw; g_dynRec.pitch = g_camera.pitch;
    g_dynPPrevCamActive = g_camera.active;
    g_dynPPrevPos[0] = g_camera.posX; g_dynPPrevPos[1] = g_camera.posY; g_dynPPrevPos[2] = g_camera.posZ;
    g_dynPPrevYaw = g_camera.yaw; g_dynPPrevPitch = g_camera.pitch;
    // Snapshot the frame-profile accumulators (deltas are computed in dynProfileFrameEnd)
    g_dynPPrevUpdateMs = g_frameProfile.updateMs;
    g_dynPPrevRebuildMs = g_frameProfile.rebuildMs;
    g_dynPPrevCacheLockMs = g_frameProfile.cacheLockMs;
    g_dynPPrevCullMs = g_frameProfile.cullBuildMs;
    g_dynPPrevMeshRenderMs = g_frameProfile.meshRenderMs;
    g_dynPPrevMarchMs = g_frameProfile.marchMs;
    g_dynPPrevBackendMs = g_frameProfile.backendMs;
    g_dynPPrevCompositeMs = g_frameProfile.compositingMs;
    g_dynPPrevGdiMs = g_frameProfile.gdiPaintMs;
    g_dynPPrevExtractMs = g_frameProfile.meshExtractMs;
    g_dynPPrevUploads = g_frameProfile.uploads;
    g_dynPPrevReadbacks = g_frameProfile.readbacks;
    g_dynPPrevExtractFrames = g_frameProfile.extractFrames;
    g_dynPPrevRebuildFrames = g_frameProfile.rebuildFrames;
    g_dynPPrevChunks = g_frameProfile.chunksVisible;
    g_dynPPrevTris = g_frameProfile.trisDrawn;
    g_dynBlitMs = 0.0;
    g_dynMeshVersion = 0;
}

// Called at the end of WM_PAINT: compute per-frame deltas, classify, log, accumulate.
static void dynProfileFrameEnd(double frameStartMs, double frameEndMs, bool meshActive,
                               const GLStageStats& gls) {
    DynFrameRecord& r = g_dynRec;
    r.totalMs = frameEndMs - frameStartMs;
    r.meshActive = meshActive;
    r.updateMs = g_frameProfile.updateMs - g_dynPPrevUpdateMs;
    r.rebuildMs = g_frameProfile.rebuildMs - g_dynPPrevRebuildMs;
    r.cacheLockMs = g_frameProfile.cacheLockMs - g_dynPPrevCacheLockMs;
    r.cullMs = g_frameProfile.cullBuildMs - g_dynPPrevCullMs;
    r.meshRenderMs = g_frameProfile.meshRenderMs - g_dynPPrevMeshRenderMs;
    r.marchMs = g_frameProfile.marchMs - g_dynPPrevMarchMs;
    r.backendMs = g_frameProfile.backendMs - g_dynPPrevBackendMs;
    r.compositeMs = g_frameProfile.compositingMs - g_dynPPrevCompositeMs;
    r.gdiMs = g_frameProfile.gdiPaintMs - g_dynPPrevGdiMs;
    r.extractTriggered = (g_frameProfile.extractFrames - g_dynPPrevExtractFrames) > 0 ||
                         (g_frameProfile.meshExtractMs - g_dynPPrevExtractMs) > 0.0;
    r.rebuildTriggered = (g_frameProfile.rebuildFrames - g_dynPPrevRebuildFrames) > 0;
    r.uploads = g_frameProfile.uploads - g_dynPPrevUploads;
    r.readbacks = g_frameProfile.readbacks - g_dynPPrevReadbacks;
    r.visibleChunks = (int)(g_frameProfile.chunksVisible - g_dynPPrevChunks);
    r.visibleTris = g_frameProfile.trisDrawn - g_dynPPrevTris;
    r.uploadMs = gls.meshUploadMs;
    r.drawMs = gls.meshDrawMs;
    r.readbackMs = gls.meshReadbackMs;
    r.pboMapWaitMs = gls.pboMapWaitMs;
    r.presentUploadMs = gls.presentUploadMs;
    r.presentDrawMs = gls.presentDrawMs;
    r.presentQuadMs = gls.presentQuadMs;
    r.presentFlushMs = gls.presentFlushMs;
    r.presentSwapMs = gls.presentSwapMs;
    r.aaPassMs = gls.aaPassMs;
    r.xaaGpuMs = gls.xaaGpuMs;
    r.resolveMs = gls.resolveMs;
    r.blitMs = g_dynBlitMs;
    r.fsrEasuMs = g_dynFsrEasuMs;
    r.fsrRcasMs = g_dynFsrRcasMs;
    r.waitMs = r.readbackMs + r.pboMapWaitMs + r.cacheLockMs;
    r.meshVersionChanged = g_dynMeshVersion != g_dynPrevMeshVersion;
    g_dynPrevMeshVersion = g_dynMeshVersion;
    r.extractInFlight = g_meshPathPending;
    r.extractCompleted = g_dynPrevPending && meshActive;
    g_dynPrevPending = g_meshPathPending;

    // Frame classification (priority: fallback > extract > rebuild > present > readback > camera > static)
    int cls = DF_OTHER;
    if (!meshActive) {
        cls = DF_OTHER;
    } else if (r.extractTriggered) {
        cls = DF_MESH_EXTRACT;
    } else if (r.rebuildTriggered) {
        cls = DF_MESH_REBUILD;
    } else if (r.presentUploadMs + r.presentDrawMs > 6.0) {
        cls = DF_PRESENT_WAIT;
    } else if (r.readbackMs + r.pboMapWaitMs > 6.0) {
        cls = DF_READBACK_WAIT;
    } else if (r.cameraChanged) {
        // Finer camera classification: which components actually moved
        int axis = r.camAxis;
        if (axis == 1 || axis == 2)      cls = DF_CAMERA_ROT;      // yaw or pitch only
        else if (axis == 4)              cls = DF_CAMERA_POS;      // translation only
        else if (axis != 0)              cls = DF_CAMERA_MIX;      // rotation + translation
        else                             cls = DF_STATIC;          // active toggled, no move
    } else {
        cls = DF_STATIC;
    }
    r.cls = cls;
    if (cls >= 0 && cls <= DF_OTHER) g_dynClsCount[cls]++;

    // Reconstruct a cumulative timeline from the measured stage spans so the
    // raw log's submit/draw/readback/present markers reflect the actual frame
    // layout (submit = extract+rebuild+cull+RenderMeshes, then composite (which
    // contains the blit), then GDI, then Present upload+swap). blitMs is inside
    // compositeMs, and presentU/D are inside backendMs, so they are not added
    // again here.
    r.tSubmitEnd = r.tSubmitStart + r.camMs + r.updateMs + r.rebuildMs + r.cacheLockMs +
                   r.cullMs + r.meshRenderMs + r.marchMs;
    r.tDrawStart = r.tSubmitEnd;
    r.tDrawEnd = r.tDrawStart + r.drawMs;
    r.tReadbackStart = r.tDrawEnd;
    r.tReadbackEnd = r.tReadbackStart + r.readbackMs + r.pboMapWaitMs;
    r.tPresentStart = r.tReadbackEnd + r.compositeMs + r.gdiMs;
    r.tPresentEnd = r.tPresentStart + r.presentUploadMs + r.presentDrawMs;
    r.tFrameEnd = frameEndMs;

    // Raw per-frame log (no filtering; one line per frame)
    printf("[DynProf] Frame %d: camera_changed=%d position=(%.1f,%.1f,%.1f) yaw=%.1f pitch=%.1f "
           "visible_chunks=%d visible_tris=%lld rebuild=%d extract=%d uploads=%lld "
           "submit=[%.2f..%.2f] draw=[%.2f..%.2f] readback=[%.2f..%.2f] present=[%.2f..%.2f] "
           "frame_end=%.2f total=%.2fms class=%s\n",
           g_dynFrameSeq, r.cameraChanged, r.posX, r.posY, r.posZ, r.yaw, r.pitch,
           r.visibleChunks, r.visibleTris, r.rebuildTriggered, r.extractTriggered, r.uploads,
           r.tSubmitStart, r.tSubmitEnd, r.tDrawStart, r.tDrawEnd,
           r.tReadbackStart, r.tReadbackEnd, r.tPresentStart, r.tPresentEnd,
           r.tFrameEnd, r.totalMs, g_dynClsName[cls]);
    printf("[DynProf]   stages: cam=%.2f update=%.2f rebuild=%.2f lock=%.3f cull=%.2f mesh=%.2f "
           "upload=%.2f draw=%.2f readback=%.2f pboMap=%.2f blit=%.2f composite=%.2f gdi=%.2f "
           "presentU=%.2f presentD=%.2f presentQ=%.2f presentF=%.2f presentS=%.2f aa=%.2f resolve=%.2f backend=%.2f march=%.2f "
           "prepTexUpd=%.2f texImage=%.2f texSub=%.2f texState=%.2f progState=%.2f miscState=%.2f "
           "bindFBO=%.2f viewport=%.2f scissor=%.2f clear=%.2f enDis=%.2f clientSt=%.2f | wait=%.2f extractDone=%d verChanged=%d meshActive=%d axis=%d\n",
           r.camMs, r.updateMs, r.rebuildMs, r.cacheLockMs, r.cullMs, r.meshRenderMs,
           r.uploadMs, r.drawMs, r.readbackMs, r.pboMapWaitMs, r.blitMs, r.compositeMs,
           r.gdiMs, r.presentUploadMs, r.presentDrawMs, r.presentQuadMs, r.presentFlushMs,
           r.presentSwapMs, r.aaPassMs, r.resolveMs, r.backendMs, r.marchMs,
           gls.presentUploadPrepMs, gls.presentTexImageMs, gls.presentTexUploadMs, gls.presentTextureStateMs,
           gls.presentProgramStateMs, gls.presentMiscStateMs,
           gls.glBindFramebufferMs, gls.glViewportMs, gls.glScissorMs, gls.glClearMs,
           gls.glEnableDisableMs, gls.glClientStateMs,
           r.waitMs, r.extractCompleted, r.meshVersionChanged, r.meshActive, r.camAxis);
    fflush(stdout);

    g_dynTotalV.push_back(r.totalMs);
    g_dynMeshV.push_back(r.meshRenderMs);
    g_dynDrawV.push_back(r.drawMs);
    g_dynReadbackV.push_back(r.readbackMs + r.pboMapWaitMs);
    g_dynBlitV.push_back(r.blitMs);
    g_dynPresentV.push_back(r.presentUploadMs + r.presentDrawMs);
    g_dynCpuV.push_back(r.camMs + r.updateMs + r.rebuildMs + r.cullMs + r.marchMs);
    g_dynFsrEasuV.push_back(r.fsrEasuMs);
    g_dynFsrRcasV.push_back(r.fsrRcasMs);

    // Per-class series (for the per-class percentile table)
    DynClsSeries& cs = g_dynClsSeries[cls];
    cs.total.push_back(r.totalMs);
    cs.mesh.push_back(r.meshRenderMs);
    cs.draw.push_back(r.drawMs);
    cs.readback.push_back(r.readbackMs + r.pboMapWaitMs);
    cs.blit.push_back(r.blitMs);
    cs.present.push_back(r.presentUploadMs + r.presentDrawMs);
    cs.cpu.push_back(r.camMs + r.updateMs + r.rebuildMs + r.cullMs + r.marchMs);
    cs.update.push_back(r.updateMs);
    cs.rebuild.push_back(r.rebuildMs);
    cs.cacheLock.push_back(r.cacheLockMs);
    cs.cull.push_back(r.cullMs);
    cs.upload.push_back(r.uploadMs);
    cs.pboMap.push_back(r.pboMapWaitMs);
    cs.composite.push_back(r.compositeMs);
    cs.gdi.push_back(r.gdiMs);
    cs.presentU.push_back(r.presentUploadMs);
    cs.presentD.push_back(r.presentDrawMs);
    cs.presentQ.push_back(r.presentQuadMs);
    cs.presentF.push_back(r.presentFlushMs);
    cs.presentS.push_back(r.presentSwapMs);
    cs.backend.push_back(r.backendMs);
    cs.march.push_back(r.marchMs);
    cs.wait.push_back(r.waitMs);
    cs.fsrEasu.push_back(r.fsrEasuMs);
    cs.fsrRcas.push_back(r.fsrRcasMs);
}

static bool meshPathEnabled();
static bool meshPathRenderFrame(XRCanvas3DCommand& canvas, const RenderView& rv, int fullW, int fullH);
static void meshPathBlitToDIB(uint32_t* dst, int dstW, int dstH);

// Pipeline-overlap test gate: XFAWA_MESH_SYNC=1 forces the pre-overlap path
// (synchronous readback + present at frame end) for clean A/B measurement.
// Default (unset) = render-ahead enabled, matching production behavior.
static bool meshPathOverlapEnabled() {
    static bool g_ready = false;
    static bool g_on = true;
    if (!g_ready) {
        const char* s = getenv("XFAWA_MESH_SYNC");
        g_on = !(s && atoi(s) != 0);
        g_ready = true;
    }
    return g_on;
}

// ---- T1 quality experiment gates (all default to the pre-experiment path) ----
// XFAWA_MESH_RES: internal mesh raster resolution tier. 1 (default) = 240x180
// cap; 2 = 480x360 cap; 3 = 960x540 cap; 4 = 1280x720 cap (T4 1440p test gate).
// The raster keeps the window aspect ratio either way (so at a 16:9 window,
// tier 3 rasterizes exactly 960x540 and tier 4 exactly 1280x720).
static int meshResMaxW() {
    static const int s = []() {
        const char* v = getenv("XFAWA_MESH_RES");
        int x = v ? atoi(v) : 1;
        if (x >= 4) return 1280;  // tier 4: 1280x720 cap (T4 1440p test gate)
        if (x >= 3) return 960;   // tier 3: 960x540 cap
        if (x == 2) return 480;   // tier 2: 480x360 cap
        return 240;               // tier 1 (default): 240x180 cap
    }();
    return s;
}
static int meshResMaxH() {
    static const int s = []() {
        const char* v = getenv("XFAWA_MESH_RES");
        int x = v ? atoi(v) : 1;
        if (x >= 4) return 720;
        if (x >= 3) return 540;
        if (x == 2) return 360;
        return 180;
    }();
    return s;
}
// XFAWA_MESH_BLIT=bilinear: CPU blit of the mesh raster into the DIB uses
// bilinear interpolation instead of the precomputed-integer nearest map.
static bool meshBlitBilinear() {
    static const bool b = []() {
        const char* v = getenv("XFAWA_MESH_BLIT");
        return v && strcmp(v, "bilinear") == 0;
    }();
    return b;
}
// XFAWA_PRESENT_FILTER=linear: the GL present quad uses GL_LINEAR filtering.
// For the mesh path this also switches Present to upload the mesh raster at its
// internal resolution (GPU-side upscale to the window, skipping the CPU blit).
// Route-1: When AA mode is XAA (`XFAWA_MESH_AA=xaa`) the present path defaults
// to mesh-linear: the internal-res mesh raster (with geometry coverage in
// alpha) is uploaded directly and DrawXAA upscales with GL_LINEAR, instead of
// the CPU NEAREST composite which would re-block the reconstruction.
static bool xaaModeActive() {
    static const bool b = []() {
        const char* v = getenv("XFAWA_MESH_AA");
        return v && _stricmp(v, "xaa") == 0;
    }();
    return b;
}

static bool meshPresentLinear() {
    static const bool b = []() {
        const char* v = getenv("XFAWA_PRESENT_FILTER");
        return v && strcmp(v, "linear") == 0;
    }();
    return b;
}
// T5 present-path microbench gate. XFAWA_PRESENT_BENCH=1..10 selects a mode
// that skips the scene/mesh/DIB work and measures the present machinery in
// isolation (see OpenGLBackend::PresentBench for 1..9; 10 = DIB FillRect only,
// handled in the render loop). Default off -> unchanged behavior.
static int presentBenchMode() {
    static const int m = []() {
        const char* v = getenv("XFAWA_PRESENT_BENCH");
        if (!v) return 0;
        int x = atoi(v);
        return (x >= 1 && x <= 10) ? x : 0;
    }();
    return m;
}
// T5 optimization gate. XFAWA_PRESENT_OPT=1 (test gate only) skips per-frame
// GDI work that the mesh-linear present path never uses (the 2560x1440 DIB
// select/fill), removing a pure per-frame CPU/GDI cost from the frame.
// Values >=2 additionally enable the static-camera raster/sky cache in
// meshPathRenderFrame (XFAWA_PRESENT_OPT=2).
static bool presentOptimized() {
    static const bool b = []() {
        const char* v = getenv("XFAWA_PRESENT_OPT");
        return v && atoi(v) >= 1;
    }();
    return b;
}
// T2 FSR1: XFAWA_MESH_FSR=easu|rcas runs the existing FSR1 EASU(+RCAS) kernels
// (GPU, via the OpenCL backend) on the mesh raster, upscaling to the window.
// Default off → unchanged behavior. XFAWA_MESH_FSR_SHARP sets the RCAS strength.
static int meshFsrMode() {
    static const int mode = []() {
        const char* v = getenv("XFAWA_MESH_FSR");
        if (!v) return 0;
        if (strcmp(v, "easu") == 0) return 1;
        if (strcmp(v, "rcas") == 0) return 2;
        return 0;
    }();
    return mode;
}
static bool meshFsrActive() {
    return meshFsrMode() != 0;
}
static float meshFsrSharp() {
    static const float s = []() {
        const char* v = getenv("XFAWA_MESH_FSR_SHARP");
        return v ? (float)atof(v) : 0.5f;
    }();
    return s;
}
static void presentComposite(HDC dc, uint32_t* dibBits, int W, int H);

// S3: the CPUBackend bridge (xr_cpu_render_frame) moved to CPUBackend.cpp,
// next to its only caller. renderMultiPrimitiveFrame stays here (private core).

// Present the current composite. Default: the full-window DIB is uploaded and
// drawn 1:1 (GL_NEAREST), exactly as before. When the T1 GPU-upscale path is
// active (XFAWA_PRESENT_FILTER=linear) and mesh pixels are current, the mesh
// raster is uploaded at its internal resolution and the GL quad stretches it to
// the window with GL_LINEAR, so the CPU blit is skipped entirely. When the T2
// FSR path is active (XFAWA_MESH_FSR=easu|rcas) and OpenCL is available, the
// mesh raster is upscaled to the window by the existing FSR1 EASU(+RCAS)
// kernels on the GPU and the window-sized result is presented 1:1 (NEAREST).
static void presentComposite(HDC dc, uint32_t* dibBits, int W, int H) {
    g_dynFsrEasuMs = 0.0;
    g_dynFsrRcasMs = 0.0;
#if XR_HAS_OPENCL
    if (meshFsrActive() && g_clAvailable && g_meshPathActiveThisFrame &&
        g_meshPathPixels && g_meshPathW > 0 && g_meshPathH > 0) {
        double eMs = 0.0, rMs = 0.0;
        LARGE_INTEGER tF0, tF1;
        QueryPerformanceCounter(&tF0);
        const bool ok = g_clBackend.RunFSR(g_meshPathPixels, g_meshPathW, g_meshPathH,
                                           W, H, meshFsrMode() == 2, meshFsrSharp(),
                                           &eMs, &rMs);
        QueryPerformanceCounter(&tF1);
        if (ok) {
            g_dynFsrEasuMs = eMs;
            g_dynFsrRcasMs = rMs;
            if (frameProfileEnabled()) {
                g_frameProfile.fsrEasuMs += eMs;
                g_frameProfile.fsrRcasMs += rMs;
            }
            // Window-sized FSR output: present 1:1, NEAREST (no further scaling).
            g_glBackend.SetPixelFilter(false);
            g_glBackend.SetPixelSource(g_clBackend.GetFSROutput(), W, H);
            g_glBackend.Present(XrWrapSurfaceHandle(dc), 0, 0, W, H);
            if (frameProfileEnabled()) {
                g_frameProfile.backendMs += qpcMs(tF0, tF1);
            }
            return;
        }
        // FSR unavailable/failed: fall through to the standard path.
    }
#endif
    const bool linearPath = meshPresentLinear() || xaaModeActive();
    g_glBackend.SetPixelFilter(linearPath);
    if (linearPath && g_meshPathActiveThisFrame && g_meshPathPixels && g_meshPathW > 0 && g_meshPathH > 0) {
        g_glBackend.SetPixelSource(g_meshPathPixels, g_meshPathW, g_meshPathH);
    } else {
        g_glBackend.SetPixelSource((const uint32_t*)dibBits, W, H);
    }
    g_glBackend.Present(XrWrapSurfaceHandle(dc), 0, 0, W, H);
    // Log the camera pose exactly when a frame is captured (XFAWA_SAVE_FRAME=N),
    // so none/xaa captures can be paired at an identical camera. Present count
    // here matches the backend's capture counter 1:1.
    if (getenv("XFAWA_SAVE_FRAME")) {
        static long long s_presentSeq = 0;
        s_presentSeq++;
        long long n = atoll(getenv("XFAWA_SAVE_FRAME"));
        if (n > 0 && n == s_presentSeq) {
            printf("[Capture] present=%lld yaw=%.3f pitch=%.3f pos=(%.2f, %.2f, %.2f)\n",
                   s_presentSeq, g_camera.yaw, g_camera.pitch,
                   g_camera.posX, g_camera.posY, g_camera.posZ);
            fflush(stdout);
        }
    }
}

LRESULT CALLBACK XrWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_LBUTTONDOWN: {
            int mouseX = GET_X_LPARAM(lParam);
            int mouseY = GET_Y_LPARAM(lParam);

            // Track mouse state for api.txt input system
            xr_input_mouse_button(0, 1);
            xr_input_mouse_position_set(mouseX, mouseY);

            // S6.5e: input focus mutations delegated to xr_ui
            uiInputClearFocus();
            if (uiInputFocusAt(mouseX, mouseY)) {
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            
            // Check button clicks
            // S6.5h: button-click triggers delegated to xr_ui
            XrButtonHandlerFn handler = nullptr;
            bool buttonClicked = uiActivateButtonClickTriggers(mouseX, mouseY, &handler);
            if (buttonClicked) {
                if (handler) {
                    handler();
                }
                return 0;
            }
            
            // S6.5h: window-click triggers delegated to xr_ui
            uiActivateWindowClickTriggers(mouseX, mouseY);
            break;
        }
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            xr_input_mouse_wheel_add(delta);  // track for api.txt mouse.wheel
            POINT pt;
            pt.x = GET_X_LPARAM(lParam);
            pt.y = GET_Y_LPARAM(lParam);
            ScreenToClient(hwnd, &pt);

            HDC dc = GetDC(hwnd);
            // S6.5f: box lookup and scroll mutation delegated to xr_ui;
            // GDI text measurement stays here (calculateTextHeight needs HDC).
            XRBoxCommand* box = uiFindBoxAt(pt.x, pt.y);
            if (box) {
                int textHeight = calculateTextHeight(dc, box->text, box->width - 16);
                if (uiScrollBox(*box, delta, textHeight)) {
                    InvalidateRect(hwnd, nullptr, FALSE);
                    ReleaseDC(hwnd, dc);
                    return 0;
                }
            }
            ReleaseDC(hwnd, dc);
            break;
        }
        case WM_CHAR: {
            char ch = static_cast<char>(wParam);
            // S6.5e: character dispatch delegated to xr_ui
            if (uiInputChar(ch)) {
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            break;
        }
        case WM_KEYDOWN: {
            // Track key state for api.txt keyboard input
            int vkDown = static_cast<int>(wParam);
            xr_input_key_down(vkDown);

            // Check key-click triggers
            int vkCode = static_cast<int>(wParam);
            char keyChar = 0;
            
            // Convert VK code to character (A-Z)
            if (vkCode >= 0x41 && vkCode <= 0x5A) {
                keyChar = static_cast<char>('A' + (vkCode - 0x41));
            }
            
            if (keyChar != 0) {
                // S6.5h: key-click triggers delegated to xr_ui
                uiActivateKeyClickTriggers(keyChar);
            }
            
            if (wParam == VK_BACK) {
                // S6.5e: backspace delegated to xr_ui
                if (uiInputBackspace()) {
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
            }
            break;
        }
        case WM_KEYUP: {
            int vkUp = static_cast<int>(wParam);
            xr_input_key_up(vkUp);
            break;
        }
        case WM_MOUSEMOVE: {
            int newX = GET_X_LPARAM(lParam);
            int newY = GET_Y_LPARAM(lParam);
            xr_input_mouse_move(newX, newY);
            break;
        }
        case WM_LBUTTONUP:
            xr_input_mouse_button(0, 0);
            break;
        case WM_RBUTTONDOWN:
            xr_input_mouse_button(1, 1);
            break;
        case WM_RBUTTONUP:
            xr_input_mouse_button(1, 0);
            break;
        case WM_MBUTTONDOWN:
            xr_input_mouse_button(2, 1);
            break;
        case WM_MBUTTONUP:
            xr_input_mouse_button(2, 0);
            break;
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE: {
            int newW = LOWORD(lParam);
            int newH = HIWORD(lParam);
            if (newW > 0 && newH > 0) {
                g_activeCompute->OnResize(newW, newH);
                g_activeDisplay->OnResize(newW, newH);
            }
            return 0;
        }
        case WM_TIMER: {
            if (wParam == 1) {  // Canvas3D animation timer
                DWORD currentTick = GetTickCount();
                float dt = (g_canvas3dLastTick == 0) ? 0.033f : (currentTick - g_canvas3dLastTick) / 1000.0f;
                g_canvas3dLastTick = currentTick;

                // Run the loop callback (api.txt loop {} body) for this frame
                if (g_loopCallback) {
                    LARGE_INTEGER tLoop0, tLoop1;
                    if (g_dynProfileOn) QueryPerformanceCounter(&tLoop0);
                    g_loopCallback();
                    if (g_dynProfileOn) {
                        QueryPerformanceCounter(&tLoop1);
                        g_dynCamUpdateMs += qpcMs(tLoop0, tLoop1);
                    }
                }

                bool hasAnimatedCanvas = false;
                for (auto& canvas : g_canvas3d) {
                    if (canvas.autoAnimate) {
                        canvas.time += dt;
                        canvas.needsRender = true;
                        hasAnimatedCanvas = true;
                    }
                }
                if (hasAnimatedCanvas || g_loopCallback) {
                    InvalidateRect(hwnd, nullptr, FALSE);
                }

                // Reset per-frame mouse deltas after the frame is processed
                xr_input_frame_reset();
            }
            return 0;
        }
        case WM_CLOSE:
            g_shouldClose = true;
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            g_shouldClose = true;
            // Launch diagnostic report (A/B launch comparison)
            diagPrintReport();
            xrFrameCsvFlush();
            // Print final profiler report
            if (g_frameProfile.frameCount > 0) {
                g_profiler.accumulate(g_frameProfile);
                g_frameProfile.reset();
            }
            g_profiler.printReport();
            if (g_dynProfileOn) dynProfilePrintSummary();
            fflush(stdout);
            g_glBackend.Shutdown();
            g_cpuBackend.Shutdown();
            PostQuitMessage(0);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            LARGE_INTEGER frameStart, tUp1, tCompStart, tGdiStart, tBackendStart, frameEnd;
            QueryPerformanceCounter(&frameStart);
            diagMarkPaint();  // launch diagnostic: WM_PAINT entry count + first-arrival
            // Frame-start snapshots for per-frame deltas (extraction/upload
            // detection + max-stage tracking under XFAWA_PROFILE_FRAME=1).
            const double prevMeshRender = g_frameProfile.meshRenderMs;
            const double prevBackend = g_frameProfile.backendMs;
            const double prevExtract = g_frameProfile.meshExtractMs;
            const double prevSky = g_frameProfile.skyFillMs;
            const double prevUpdate = g_frameProfile.updateMs;
            const double prevRebuild = g_frameProfile.rebuildMs;
            const double prevCanvas = g_frameProfile.canvasMs;
            const double prevMarch = g_frameProfile.marchMs;
            const double prevCacheLock = g_frameProfile.cacheLockMs;
            const double prevCull = g_frameProfile.cullBuildMs;
            const double prevComposite = g_frameProfile.compositingMs;
            const double prevGdi = g_frameProfile.gdiPaintMs;
            const double prevBlit = g_frameProfile.blitMs;
            const long long prevUploads = g_frameProfile.uploads;

            const double dynFrameStartMs = qpcToMs(frameStart);
            double dynCamMs = 0.0;
            if (g_dynCfg.on) dynBenchFrameStart(dynFrameStartMs, &dynCamMs);
            if (g_dynProfileOn) dynProfileFrameBegin(dynFrameStartMs);

            LARGE_INTEGER tUp0, tUp1t;
            if (frameProfileEnabled()) QueryPerformanceCounter(&tUp0);
            uiUpdateButtonAnimations();
            if (frameProfileEnabled()) {
                QueryPerformanceCounter(&tUp1t);
                g_frameProfile.updateMs += qpcMs(tUp0, tUp1t);
            }
            tUp1 = tUp1t;

            RECT clientRect{};
            GetClientRect(hwnd, &clientRect);
            int W = clientRect.right - clientRect.left;
            int H = clientRect.bottom - clientRect.top;

            // Reuse cached DIB section for the full frame
            static HDC s_dibDc = nullptr;
            static HBITMAP s_dibBmp = nullptr;
            static HGDIOBJ s_dibOldBmp = nullptr;
            static void* s_dibBits = nullptr;
            static int s_dibW = 0, s_dibH = 0;

            if (s_dibW != W || s_dibH != H) {
                if (s_dibBmp) {
                    SelectObject(s_dibDc, s_dibOldBmp);
                    DeleteObject(s_dibBmp);
                    DeleteDC(s_dibDc);
                }
                BITMAPINFO bi = {};
                bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bi.bmiHeader.biWidth = W;
                bi.bmiHeader.biHeight = -H;
                bi.bmiHeader.biPlanes = 1;
                bi.bmiHeader.biBitCount = 32;
                bi.bmiHeader.biCompression = BI_RGB;
                s_dibDc = CreateCompatibleDC(NULL);
                s_dibBmp = CreateDIBSection(s_dibDc, &bi, DIB_RGB_COLORS, &s_dibBits, nullptr, 0);
                s_dibOldBmp = SelectObject(s_dibDc, s_dibBmp);
                s_dibW = W;
                s_dibH = H;
            }

            HDC dibDc = s_dibDc;
            void* dibBits = s_dibBits;

            // UI font: lazily created and held by xr_ui_gdi (S6.3b), same
            // lifetime as the previous WM_PAINT static.
            HGDIOBJ oldFont = SelectObject(dibDc, uiGetFont());

            // T5 present-path microbench (XFAWA_PRESENT_BENCH=1..10): measure the
            // present machinery in isolation. Skips scene render / mesh path / DIB
            // fill / compositing entirely. Benchmark frames end here.
            const int pbm = presentBenchMode();
            if (pbm > 0) {
                meshPathEnabled();  // lazy-init g_benchFrames/g_meshPath* gates
                LARGE_INTEGER tBench0, tBench1;
                QueryPerformanceCounter(&tBench0);
                if (pbm == 10) {
                    // Mode J: DIB FillRect only (quantify the unused 2560x1440 GDI fill).
                    RECT benchRect{0, 0, W, H};
                    HBRUSH benchBrush = CreateSolidBrush(RGB(0, 0, 0));
                    FillRect(dibDc, &benchRect, benchBrush);
                    DeleteObject(benchBrush);
                } else {
                    g_glBackend.PresentBench(pbm, XrWrapSurfaceHandle(dc), W, H);
                }
                QueryPerformanceCounter(&tBench1);

                const double tThisFrame = qpcMs(frameStart, tBench1);
                g_frameProfile.backendMs += qpcMs(tBench0, tBench1);
                g_frameProfile.frameTimeMs += tThisFrame;
                g_frameProfile.frameCount++;
                if (frameProfileEnabled()) {
                    const GLStageStats& gls = g_glBackend.GetStageStats();
                    g_frameProfile.presentUploadMs += gls.presentUploadMs;
                    g_frameProfile.presentDrawMs += gls.presentDrawMs;
                    g_frameProfile.presentQuadMs += gls.presentQuadMs;
                    g_frameProfile.presentFlushMs += gls.presentFlushMs;
                    g_frameProfile.presentSwapMs += gls.presentSwapMs;
                    g_frameProfile.presentClearMs += gls.presentClearMs;
                    g_frameProfile.aaPassMs += gls.aaPassMs;
                    g_frameProfile.resolveMs += gls.resolveMs;
                    if (g_dynCfg.on) dynBenchFrameEnd(dynFrameStartMs, qpcToMs(tBench1), false, gls);
                    if (g_dynProfileOn) dynProfileFrameEnd(dynFrameStartMs, qpcToMs(tBench1), false, gls);
                    if (tThisFrame > g_frameProfile.maxFrameMs) g_frameProfile.maxFrameMs = tThisFrame;
                    const double beThis = g_frameProfile.backendMs - prevBackend;
                    if (beThis > g_frameProfile.maxBackendMs) g_frameProfile.maxBackendMs = beThis;
                    printf("[PresentBench] frame=%d mode=%d total=%.3f upload=%.3f quad=%.3f flush=%.3f swap=%.3f clear=%.3f\n",
                           g_dynFrameSeq, pbm, tThisFrame, gls.presentUploadMs, gls.presentQuadMs,
                           gls.presentFlushMs, gls.presentSwapMs, gls.presentClearMs);
                    fflush(stdout);
                    g_glBackend.ResetStageStats();
                }

                // Benchmark mode: auto-close like the normal path.
                if (g_benchFrames > 0) {
                    g_benchFrameCounter++;
                    if (g_benchFrameCounter >= g_benchFrames && !g_benchClosed) {
                        g_benchClosed = true;
                        bool savedLog = g_xrLogEnabled;
                        g_xrLogEnabled = true;
                        g_profiler.accumulate(g_frameProfile);
                        // 将关键统计写入文件，方便自动化读取
                        {
                            FILE* out = fopen("bench_report.txt", "a");
                            if (out) {
                                fprintf(out, "--- Benchmark Report (PresentBench) ---\n");
                                fprintf(out, "backendMs: %.3f\n", g_frameProfile.backendMs);
                                fprintf(out, "aaPassMs: %.3f\n", g_frameProfile.aaPassMs);
                                fprintf(out, "presentQuadMs: %.3f\n", g_frameProfile.presentQuadMs);
                                 fprintf(out, "presentDrawMs: %.3f\n", g_frameProfile.presentDrawMs);
                                 fprintf(out, "presentSwapMs: %.3f\n", g_frameProfile.presentSwapMs);
                                fclose(out);
                            }
                        }
                        g_frameProfile.reset();
                        g_profiler.printReport();
                        g_xrLogEnabled = savedLog;
                        printf("[Bench] captured %d frames (present-bench mode %d), exiting.\n", g_benchFrameCounter, pbm);
                        fflush(stdout);
                        SelectObject(dibDc, oldFont);
                        EndPaint(hwnd, &ps);
                        DestroyWindow(hwnd);
                        return 0;
                    }
                }

                SelectObject(dibDc, oldFont);
                EndPaint(hwnd, &ps);
                return 0;
            }

            // Pipeline overlap (render-ahead): if the previous frame deferred its
            // present, the DIB still holds that composite. Present it NOW, before
            // the DIB is cleared/redrawn, so the GPU's upload/quad/swap work for
            // frame N-1 overlaps the upcoming frame N draw/readback.
            if (g_meshPresentPending && dibBits) {
                LARGE_INTEGER tPre0, tPre1;
                if (frameProfileEnabled()) QueryPerformanceCounter(&tPre0);
                presentComposite(dc, (uint32_t*)dibBits, W, H);
                if (frameProfileEnabled()) {
                    QueryPerformanceCounter(&tPre1);
                    g_frameProfile.backendMs += qpcMs(tPre0, tPre1);
                }
                g_meshPresentPending = false;
            }

            // Reuse cached background brush
            static HBRUSH g_cachedBgBrush = nullptr;
            static COLORREF g_cachedClearColor = 0xFFFFFFFF;
            if (g_cachedBgBrush == nullptr || g_cachedClearColor != g_clearColor) {
                if (g_cachedBgBrush) DeleteObject(g_cachedBgBrush);
                g_cachedBgBrush = CreateSolidBrush(g_clearColor);
                g_cachedClearColor = g_clearColor;
            }

            RECT fullRect{0, 0, W, H};
            // T5 optimization gate: in the mesh-linear present path the GL quad
            // covers the whole window with the mesh raster, so the 2560x1440 DIB
            // fill is never consumed. Skip it when the previous frame confirmed
            // the mesh path is covering the window (test gate, default off).
            static bool s_prevMeshActive = false;
            const bool meshCoversWindow = presentOptimized() && meshPresentLinear() &&
                                          meshPathEnabled() && s_prevMeshActive;
            if (!meshCoversWindow) {
                FillRect(dibDc, &fullRect, g_cachedBgBrush);
            }

            // Run active compute backend with real scene objects (skip scene canvas from CPU path)
            bool hasSceneObjects = false;
            {
                // P2: keep the persistent scene's acceleration structures in sync
                // with the latest frame. Rebuild (spatial grid + world bounds +
                // per-primitive constants) only when the model actually changed;
                // the existing compute path below still reads sceneObjects directly,
                // so rendering is bit-identical to the pre-P2 clear+rebuild behavior.
                LARGE_INTEGER tReb0, tReb1;
                if (frameProfileEnabled()) QueryPerformanceCounter(&tReb0);
                for (auto& canvas : g_canvas3d) {
                    if (canvas.sceneType == 10) {
                        if (canvas.sdfModel.version != canvas.sdfIndexSyncedVersion) {
                            canvas.sdfModel.RebuildAcceleration();
                            canvas.sdfIndexSyncedVersion = canvas.sdfModel.version;
                            g_frameProfile.rebuildFrames++;
                        }
                        break;
                    }
                }
                if (frameProfileEnabled()) {
                    QueryPerformanceCounter(&tReb1);
                    g_frameProfile.rebuildMs += qpcMs(tReb0, tReb1);
                }
                // Gather scene objects from the scene canvas (sceneType=10, full-window)
                RenderView rv;
                rv.posX = g_camera.active ? g_camera.posX : 0.0f;
                rv.posY = g_camera.active ? g_camera.posY : 0.0f;
                rv.posZ = g_camera.active ? g_camera.posZ : 4.0f;
                rv.yaw = g_camera.active ? g_camera.yaw : 0.0f;
                rv.pitch = g_camera.active ? g_camera.pitch : 0.0f;
                rv.fov = g_camera.active ? g_camera.fov : 60.0f;

                g_meshPathActiveThisFrame = false;  // reset each frame
                g_meshPathPending = false;          // reset each frame

                if (meshPathEnabled()) {
                    // P6 mesh main path: extract the scene once, frustum-cull and
                    // rasterize the visible chunks with the OpenGL backend.
                    for (auto& canvas : g_canvas3d) {
                        if (canvas.sceneType == 10 && !canvas.sdfModel.primitives.empty()) {
                            const bool meshOk = meshPathRenderFrame(canvas, rv, W, H);
                            diagMarkMeshFrame(meshOk);  // launch diagnostic
                            if (meshOk) {
                                g_meshPathActiveThisFrame = true;
                                hasSceneObjects = true;
                            }
                            break;
                        }
                    }
                }

                // While a background mesh extraction is in flight the frame is
                // skipped entirely: the legacy march fallback over the whole
                // scene (e.g. 65k boxes) would block the render thread, which
                // is exactly what the async path exists to avoid.
                if (!g_meshPathActiveThisFrame && !g_meshPathPending) {
                    LARGE_INTEGER tMar0, tMar1;
                    if (frameProfileEnabled()) QueryPerformanceCounter(&tMar0);
                    // Legacy march path: gather scene objects and run the active compute backend.
                    std::vector<RenderObject> renderObjs;
                    for (auto& canvas : g_canvas3d) {
                        if (canvas.sceneType == 10) {
                            renderObjs.reserve(canvas.sceneObjects.size());
                            for (auto& obj : canvas.sceneObjects) {
                                RenderObject ro;
                                ro.sceneType = obj.sceneType;
                                ro.posX = obj.posX; ro.posY = obj.posY; ro.posZ = obj.posZ;
                                ro.sizeX = obj.sizeX; ro.sizeY = obj.sizeY; ro.sizeZ = obj.sizeZ;
                                ro.color = obj.color;
                                ro.rotation = obj.rotation;
                                renderObjs.push_back(ro);
                            }
                            hasSceneObjects = !renderObjs.empty();
                            break;
                        }
                    }
                    g_activeCompute->BeginFrame();
                    g_activeCompute->Render(rv, renderObjs);
                    g_activeCompute->EndFrame();
                    if (frameProfileEnabled()) {
                        QueryPerformanceCounter(&tMar1);
                        g_frameProfile.marchMs += qpcMs(tMar0, tMar1);
                    }
                }
            }

            // Render non-scene 3D canvases (CPU ray march) and composite into DIB
            {
                LARGE_INTEGER tCan0, tCan1;
                if (frameProfileEnabled()) QueryPerformanceCounter(&tCan0);
                for (auto& canvas : g_canvas3d) {
                    if (canvas.sceneType == 10) continue;
                    if (canvas.needsRender) {
                        renderCanvas3D(canvas);
                    }
                }
                if (frameProfileEnabled()) {
                    QueryPerformanceCounter(&tCan1);
                    g_frameProfile.canvasMs += qpcMs(tCan0, tCan1);
                }
            }

            QueryPerformanceCounter(&tCompStart);
            if (dibBits) {
                for (const auto& canvas : g_canvas3d) {
                    if (canvas.sceneType == 10) continue;
                    if (canvas.pixels.empty()) continue;
                    uint32_t* dst = (uint32_t*)dibBits;
                    const uint32_t* src = canvas.pixels.data();
                    for (int row = 0; row < canvas.height && (canvas.y + row) < H; ++row) {
                        if (canvas.y + row < 0) continue;
                        int dstOffset = (canvas.y + row) * W + canvas.x;
                        int srcOffset = row * canvas.width;
                        for (int col = 0; col < canvas.width && (canvas.x + col) < W; ++col) {
                            if (canvas.x + col < 0) continue;
                            dst[dstOffset + col] = src[srcOffset + col];
                        }
                    }
                }

                // Blit the base 3D layer into dibBits: P6 mesh path pixels when
                // active, otherwise the active compute backend's march pixels.
                // Always blit (not just when hasSceneObjects) to avoid white/gray
                // flash on frames where scene objects aren't ready yet.
                {
                    if (g_meshPathActiveThisFrame) {
                        // T1 GPU-upscale path: the mesh raster is presented
                        // directly (GL_LINEAR quad), so no CPU blit into the DIB.
                        // T2 FSR path: EASU/RCAS replaces the blit as well.
                        if (!meshPresentLinear() && !meshFsrActive()) {
                            meshPathBlitToDIB((uint32_t*)dibBits, W, H);
                        }
                    } else {
                        const uint32_t* framePixels = g_activeCompute->GetFramePixels();
                        int fw = g_activeCompute->GetFrameWidth();
                        int fh = g_activeCompute->GetFrameHeight();
                        if (framePixels && fw > 0 && fh > 0) {
                            uint32_t* dst = (uint32_t*)dibBits;
                            int copyW = (fw < W) ? fw : W;
                            int copyH = (fh < H) ? fh : H;
                            for (int y = 0; y < copyH; y++) {
                                memcpy(dst + y * W, framePixels + y * fw, copyW * sizeof(uint32_t));
                            }
                        }
                    }
                }
            }

            // GDI renders 2D elements on top of the DIB. T5 optimization gate:
            // in the mesh-linear present path the DIB is never uploaded (the
            // present quad shows the mesh raster directly), so the 2D-element
            // GDI paint here is invisible. Skip it when the mesh path covers
            // the window (test gate, default off).
            QueryPerformanceCounter(&tGdiStart);
            if (!meshCoversWindow) {
                for (const auto& rect : g_rects) {
                    paintRect(dibDc, rect);
                }
                for (const auto& box : g_boxes) {
                    paintBox(dibDc, box);
                }
                for (const auto& input : g_inputs) {
                    paintInput(dibDc, input);
                }
                // S6.5i: batch animation application delegated to xr_ui.
                // Must stay inside this gate: mesh-covered frames keep the
                // previously applied button geometry (hit-test semantics).
                uiApplyButtonAnimationsForPaint();
                for (const auto& button : g_buttons) {
                    paintButton(dibDc, button);
                }
                for (const auto& text : g_texts) {
                    paintText(dibDc, text);
                }
                // FPS overlay (drawn on DIB when enabled) – four lines
                if (g_showFps && hwnd) {
                    SetBkMode(dibDc, TRANSPARENT);
                    SetTextColor(dibDc, RGB(255,255,0));
                    char lineBuf[64];
                    // 1) Instantaneous FPS
                    _snprintf(lineBuf, sizeof(lineBuf), "FPS: %.1f", displayInstant);
                    TextOutA(dibDc, 10, 20, lineBuf, strlen(lineBuf));
                    // 2) Average FPS (last 30 frames)
                    _snprintf(lineBuf, sizeof(lineBuf), "AVG: %.1f", displayAvg);
                    TextOutA(dibDc, 10, 40, lineBuf, strlen(lineBuf));
                    // 3) Max FPS (window)
                    _snprintf(lineBuf, sizeof(lineBuf), "MAX: %.1f", displayMax);
                    TextOutA(dibDc, 10, 60, lineBuf, strlen(lineBuf));
                    // 4) Min FPS (window)
                    _snprintf(lineBuf, sizeof(lineBuf), "MIN: %.1f", displayMin);
                    TextOutA(dibDc, 10, 80, lineBuf, strlen(lineBuf));
                }
            }

            // Upload the complete frame via OpenGL display backend
            QueryPerformanceCounter(&tBackendStart);
            if (dibBits) {
                const bool meshOverlap = meshPathEnabled() && meshPathOverlapEnabled() && !g_meshSelfTest;
                if (meshOverlap && g_meshPathActiveThisFrame) {
                    g_meshPresentPending = true;
                } else {
                    // Render-ahead: defer composite to the next frame's presentComposite
                    // call so the GL upload+swap overlaps with the next frame's CPU work.
                    presentComposite(dc, (uint32_t*)dibBits, W, H);
                }
            }
            QueryPerformanceCounter(&frameEnd);

            // Accumulate frame profiler
            const double tThisFrame = qpcMs(frameStart, frameEnd);
            g_frameProfile.compositingMs += qpcMs(tCompStart, tGdiStart);
            g_frameProfile.gdiPaintMs += qpcMs(tGdiStart, tBackendStart);
            g_frameProfile.backendMs += qpcMs(tBackendStart, frameEnd);
            g_frameProfile.frameTimeMs += tThisFrame;
            g_frameProfile.frameCount++;
            // Test-assist: buffer per-frame timing (flushed once at close).
            if (g_frameCsvEnabled) {
                g_frameCsvRows.push_back({ g_frameCsvSeq++, (double)GetTickCount64(), tThisFrame });
            }

            // Real-time FPS in the window title (XFAWA_SHOW_FPS=1).  The flag is
            // captured once; the title is set only when the window exists.
            if (g_showFps && hwnd) {
                double fps = tThisFrame > 0.0 ? 1000.0 / tThisFrame : 0.0;
                printf("[FPS] %.2f\n", fps);
                g_lastFps = fps;
                // Update statistics (average / max / min) – refreshed at most every 250 ms
                updateFpsStats(tThisFrame);
                // Build a consolidated title string containing all four values.
                // displayInstant holds the current frame's FPS, the other three are
                // refreshed only when the 250 ms interval elapses (to avoid flicker).
                char titleBuf[256];
                _snprintf(titleBuf, sizeof(titleBuf), " - FPS: %.1f AVG: %.1f MAX: %.1f MIN: %.1f",
                          displayInstant, displayAvg, displayMax, displayMin);
                std::string full = g_windowTitleText + titleBuf;
                wchar_t wbuf[512];
                MultiByteToWideChar(CP_UTF8, 0, full.c_str(), -1, wbuf, 512);
                SetWindowTextW(hwnd, wbuf);
            }

            if (g_meshPathActiveThisFrame) {
                g_frameProfile.meshFrameMs += tThisFrame;
                g_frameProfile.meshActiveFrames++;
            }
            if (frameProfileEnabled()) {
                const GLStageStats& gls = g_glBackend.GetStageStats();
                g_frameProfile.meshUploadMs += gls.meshUploadMs;
                g_frameProfile.meshDrawMs += gls.meshDrawMs;
                g_frameProfile.meshReadbackMs += gls.meshReadbackMs;
                g_frameProfile.presentUploadMs += gls.presentUploadMs;
                g_frameProfile.presentDrawMs += gls.presentDrawMs;
                g_frameProfile.presentQuadMs += gls.presentQuadMs;
                g_frameProfile.presentFlushMs += gls.presentFlushMs;
                g_frameProfile.presentSwapMs += gls.presentSwapMs;
                g_frameProfile.presentClearMs += gls.presentClearMs;
                g_frameProfile.aaPassMs += gls.aaPassMs;
                g_frameProfile.resolveMs += gls.resolveMs;
                g_frameProfile.uploads += gls.uploads;
                g_frameProfile.readbacks += gls.readbacks;
                if (g_dynCfg.on) dynBenchFrameEnd(dynFrameStartMs, qpcToMs(frameEnd), g_meshPathActiveThisFrame, gls);
                if (g_dynProfileOn) dynProfileFrameEnd(dynFrameStartMs, qpcToMs(frameEnd), g_meshPathActiveThisFrame, gls);
                if (!g_dynCfg.on) {
                    const double skyThis = g_frameProfile.skyFillMs - prevSky;
                    const double beThis = g_frameProfile.backendMs - prevBackend;
                    const double clkThis = g_frameProfile.cacheLockMs - prevCacheLock;
                    const double culThis = g_frameProfile.cullBuildMs - prevCull;
                    const double upThis = g_frameProfile.updateMs - prevUpdate;
                    const double rebThis = g_frameProfile.rebuildMs - prevRebuild;
                    const double canThis = g_frameProfile.canvasMs - prevCanvas;
                    const double marThis = g_frameProfile.marchMs - prevMarch;
                    const double cmpThis = g_frameProfile.compositingMs - prevComposite;
                    const double gdiThis = g_frameProfile.gdiPaintMs - prevGdi;
                    const double blitThis = g_frameProfile.blitMs - prevBlit;
                    const double sumStages = gls.meshDrawMs + gls.meshReadbackMs + skyThis +
                        gls.presentUploadMs + gls.presentQuadMs + gls.presentFlushMs +
                        gls.presentSwapMs + gls.presentClearMs + gls.aaPassMs + gls.resolveMs + upThis + rebThis + canThis +
                        marThis + clkThis + culThis + cmpThis + gdiThis + blitThis;
                    printf("[Frame] seq=%d total=%.3f gap=%.3f be=%.3f meshR=%.3f sky=%.3f upd=%.3f cmp=%.3f gdi=%.3f preUp=%.3f quad=%.3f flush=%.3f swap=%.3f aa=%.3f resolve=%.3f\n",
                           g_dynFrameSeq, tThisFrame, tThisFrame - sumStages, beThis,
                           gls.meshDrawMs, skyThis, upThis, cmpThis, gdiThis,
                           gls.presentUploadMs, gls.presentQuadMs, gls.presentFlushMs,
                           gls.presentSwapMs, gls.aaPassMs, gls.resolveMs);
                    fflush(stdout);
                }
                g_glBackend.ResetStageStats();
                const bool didExtract = g_frameProfile.meshExtractMs > prevExtract;
                const bool didUpload = g_frameProfile.uploads > prevUploads;
                if (!didExtract && !didUpload && g_meshPathActiveThisFrame) {
                    g_frameProfile.cleanFrameMs += tThisFrame;
                    g_frameProfile.cleanFrames++;
                }
                if (tThisFrame > g_frameProfile.maxFrameMs) g_frameProfile.maxFrameMs = tThisFrame;
                const double mrThis = g_frameProfile.meshRenderMs - prevMeshRender;
                const double beThis = g_frameProfile.backendMs - prevBackend;
                if (mrThis > g_frameProfile.maxMeshRenderMs) g_frameProfile.maxMeshRenderMs = mrThis;
                if (beThis > g_frameProfile.maxBackendMs) g_frameProfile.maxBackendMs = beThis;
            }
            s_prevMeshActive = g_meshPathActiveThisFrame;

            // Print report every 10 frames
            if (g_frameProfile.frameCount % 10 == 0 && !g_dynCfg.on) {
                g_profiler.accumulate(g_frameProfile);
                g_profiler.printReport();
                fflush(stdout);
                g_frameProfile.reset();
            }

            // Benchmark mode: auto-close after XFAWA_BENCH_FRAMES frames with a
            // forced final report (so headless runs produce the numbers).
            if (g_benchFrames > 0) {
                g_benchFrameCounter++;
                if (g_benchFrameCounter >= g_benchFrames && !g_benchClosed) {
                    g_benchClosed = true;
                    xrFrameCsvFlush();
                    bool savedLog = g_xrLogEnabled;
                    g_xrLogEnabled = true;
                    g_profiler.accumulate(g_frameProfile);
                    g_frameProfile.reset();  // avoid re-adding the same data below
                    g_profiler.printReport();
                    g_xrLogEnabled = savedLog;
                    printf("[Bench] captured %d frames, exiting.\n", g_benchFrameCounter);
                    fflush(stdout);
                    SelectObject(dibDc, oldFont);
                    EndPaint(hwnd, &ps);
                    // Route through DestroyWindow so WM_DESTROY tears down the
                    // GL/DIB backends before the process exits (avoids a
                    // 0xC000041D fatal-user-callback during CRT teardown).
                    DestroyWindow(hwnd);
                    return 0;
                }
            }

            // Dynamic bench: auto-close after the final phase with the summary.
            if (g_dynCfg.on && g_dynFinished && !g_benchClosed) {
                g_benchClosed = true;
                printf("[DynBench] dynamic bench complete, exiting.\n");
                fflush(stdout);
                SelectObject(dibDc, oldFont);
                EndPaint(hwnd, &ps);
                DestroyWindow(hwnd);
                return 0;
            }

            SelectObject(dibDc, oldFont);

            EndPaint(hwnd, &ps);
            return 0;
        }
    }

    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

// ====================== 3D Rendering Module (ported from Android/POSIX) ======================

// Reusable pixel buffer to avoid per-frame allocation
static std::vector<uint32_t> g_renderBuffer;


// ====================== P6 Mesh Main Path ======================

static void meshPathSelfTestMarch(const Frustum& frustum, const Vec3& camPos,
                                  const Vec3& forward, float fovDeg, float aspect,
                                  int rw, int rh,
                                  const std::vector<XRSceneObject>& objects,
                                  std::vector<uint32_t>& out);

static bool meshPathEnabled() {
    if (!g_meshPathReady) {
        // GPU mesh path is the default renderer. XFAWA_MESH=0 opts back to the
        // legacy full-window CPU march (used for A/B diagnostics only).
        const char* v = getenv("XFAWA_MESH");
        g_meshPathEnabled = !(v && atoi(v) == 0);
        const char* s = getenv("XFAWA_MESH_SELFTEST");
        g_meshSelfTest = s && atoi(s) != 0;
        const char* b = getenv("XFAWA_BENCH_FRAMES");
        g_benchFrames = b ? atoi(b) : 0;
        // Test-assist: per-frame timing dump target (mesh A/B benchmark).
        if (const char* csv = getenv("XFAWA_FRAME_TIMES_CSV")) {
            if (*csv) { g_frameCsvEnabled = true; strncpy(g_frameCsvPath, csv, MAX_PATH - 1); }
        }
        if (g_dynCfg.on) g_benchFrames = 0;  // dyn bench drives its own frame budget
        g_meshPathReady = true;
    }
    return g_meshPathEnabled;
}

// Chunk-local primitive store for the cell range [minC..maxC] (inclusive).
// Primitives are pulled from the spatial hash grid (cells overlapping the range
// plus a 2-cell query margin) so each chunk evaluates only nearby primitives.
// Box primitives (sceneType==2) are diverted into `boxStore` and are NOT part
// of the DC field: they are emitted as exact analytic cube meshes instead (see
// meshPathEmitExactBoxes), because the fixed cell=1.0f extraction grid is far
// too coarse for a ~1.2-unit box (~1-2 cells per axis) and degenerated to a
// lumpy 8-corner shape.
static void meshPathBuildChunkField(const SDFModel& model,
                                    int minCx, int minCy, int minCz,
                                    int maxCx, int maxCy, int maxCz,
                                    std::vector<SDFPrimitive>& store,
                                    std::vector<SDFPrimitive>& boxStore,
                                    SDFLocalField& field,
                                    double* outQueryMs, double* outSortMs) {
    // Store construction: QueryCell neighbors, idxs sort/unique, copy into
    // the AoS store. Measured separately from the near-first sort so the
    // Optimization A overhead is visible (XFAWA_PROFILE_EXTRACT).
    LARGE_INTEGER t0, t1;
    if (outQueryMs) QueryPerformanceCounter(&t0);
    std::vector<uint32_t> idxs;
    for (int cx = minCx - 2; cx <= maxCx + 2; cx++)
        for (int cy = minCy - 2; cy <= maxCy + 2; cy++)
            for (int cz = minCz - 2; cz <= maxCz + 2; cz++)
                model.grid.QueryCell(cx, cy, cz, idxs);
    if (idxs.size() > 1) {
        std::sort(idxs.begin(), idxs.end());
        idxs.erase(std::unique(idxs.begin(), idxs.end()), idxs.end());
    }
    store.clear();
    boxStore.clear();
    store.reserve(idxs.size());
    for (uint32_t i : idxs) {
        const SDFPrimitive& pr = model.primitives[i];
        if (pr.sceneType == 2) boxStore.push_back(pr);
        else store.push_back(pr);
    }
    if (outQueryMs) {
        QueryPerformanceCounter(&t1);
        *outQueryMs += qpcMs(t0, t1);
        QueryPerformanceCounter(&t0);
    }
    // Near-first store ordering: sort primitives by squared distance to the
    // chunk cell center so the running-min d in Eval() converges early. The
    // conservative prefilter and the exact scalar cull then reject far
    // primitives cheaply instead of evaluating them as no-ops while d is still
    // large. Fold order changes (output may differ by ULPs in blend regions),
    // so this must be validated against selftest/meshLit/tris/chunks.
    if (store.size() > 1) {
        const float ccx = 0.5f * (float)(minCx + maxCx);
        const float ccy = 0.5f * (float)(minCy + maxCy);
        const float ccz = 0.5f * (float)(minCz + maxCz);
        std::vector<float> key(store.size());
        for (size_t i = 0; i < store.size(); i++) {
            float dx = store[i].position.x - ccx;
            float dy = store[i].position.y - ccy;
            float dz = store[i].position.z - ccz;
            key[i] = dx * dx + dy * dy + dz * dz;
        }
        std::vector<uint32_t> order(store.size());
        for (size_t i = 0; i < order.size(); i++) order[i] = (uint32_t)i;
        std::sort(order.begin(), order.end(),
                  [&key](uint32_t a, uint32_t b) { return key[a] < key[b]; });
        std::vector<SDFPrimitive> sorted(store.size());
        for (size_t i = 0; i < store.size(); i++) sorted[i] = store[order[i]];
        store.swap(sorted);
    }
    if (outSortMs) {
        QueryPerformanceCounter(&t1);
        *outSortMs += qpcMs(t0, t1);
    }
    field.prims = store.data();
    field.count = (int)store.size();
    field.worldBounds = model.worldBounds;
}

// Emit exact analytic cube meshes for the box primitives (sceneType==2) that
// intersect the chunk's extract range [cxs-1 .. cxr+1] etc. Boxes are diverted
// out of the DC field (see meshPathBuildChunkField), so they never reach the
// surface extractor: the fixed cell=1.0f grid is ~1-2 cells per box axis and
// DC degenerated to a lumpy 8-corner shape. The cube reproduces the SDF
// surface exactly instead: the sdPrimitiveScene case-2 box has half-extent
// 0.6*size per axis (unit half-extent 0.6 scaled by the axis size), rotated
// around Y by `rotation` exactly like Eval()/ColorAt() rotate the query point.
// Per-face vertices carry per-face normals; colors follow the ColorAt rule
// (0xFFRRGGBB, near-black clamped to 0.7 grey). mesh.bounds is grown by the
// rotated AABB of every emitted box so the chunk is never frustum-culled while
// a box straddling the chunk margin is still visible. A box that straddles
// chunk borders is emitted (fully) into every intersecting chunk; that keeps
// each chunk self-contained and deterministic at the cost of overdraw.
static void meshPathEmitExactBoxes(const std::vector<SDFPrimitive>& boxStore,
                                   int cxs, int cys, int czs,
                                   int cxr, int cyr, int czr,
                                   Mesh& mesh) {
    if (boxStore.empty()) return;
    const float rMinX = (float)(cxs - 1), rMinY = (float)(cys - 1), rMinZ = (float)(czs - 1);
    const float rMaxX = (float)(cxr + 1), rMaxY = (float)(cyr + 1), rMaxZ = (float)(czr + 1);
    // 6 faces, 4 corner offsets each (unit cube), wound CCW when viewed from
    // outside so the (0,1,2)+(0,2,3) quad triangulation yields outward-facing
    // triangles. Per-face vertices keep the per-face normal exact.
    static const float kCorners[6][4][3] = {
        { { 1,-1,-1}, { 1, 1,-1}, { 1, 1, 1}, { 1,-1, 1} },  // +X
        { {-1,-1, 1}, {-1, 1, 1}, {-1, 1,-1}, {-1,-1,-1} },  // -X
        { { 1, 1,-1}, {-1, 1,-1}, {-1, 1, 1}, { 1, 1, 1} },  // +Y
        { {-1,-1,-1}, { 1,-1,-1}, { 1,-1, 1}, {-1,-1, 1} },  // -Y
        { {-1,-1, 1}, { 1,-1, 1}, { 1, 1, 1}, {-1, 1, 1} },  // +Z
        { { 1,-1,-1}, {-1,-1,-1}, {-1, 1,-1}, { 1, 1,-1} },  // -Z
    };
    static const float kNormals[6][3] = {
        {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1},
    };
    mesh.vertices.reserve(mesh.vertices.size() + boxStore.size() * 24);
    mesh.indices.reserve(mesh.indices.size() + boxStore.size() * 36);
    for (const SDFPrimitive& b : boxStore) {
        const float hx = 0.6f * b.size.x;
        const float hy = 0.6f * b.size.y;
        const float hz = 0.6f * b.size.z;
        const float c = b.cosRot, s = b.sinRot;
        // Rotated AABB (rotation is around Y only: rotated X-extent takes
        // contributions from both local X and Z half-extents).
        const float ex = hx * fabsf(c) + hz * fabsf(s);
        const float ez = hx * fabsf(s) + hz * fabsf(c);
        if (b.position.x - ex > rMaxX || b.position.x + ex < rMinX) continue;
        if (b.position.y - hy > rMaxY || b.position.y + hy < rMinY) continue;
        if (b.position.z - ez > rMaxZ || b.position.z + ez < rMinZ) continue;
        // Color follows the march ColorAt rule (near-black -> 0.7 grey) so
        // lit box pixels stay above the cleared background.
        uint32_t col = b.color;
        if (((col >> 16) & 0xFF) < 13 && ((col >> 8) & 0xFF) < 13 && (col & 0xFF) < 13)
            col = 0xB2B2B2u;
        col = 0xFF000000u | (col & 0x00FFFFFFu);
        const size_t vbase = mesh.vertices.size();
        for (int f = 0; f < 6; f++) {
            // Rotate the face normal around Y (same transform as Eval).
            float rnx = kNormals[f][0] * c - kNormals[f][2] * s;
            float rnz = kNormals[f][0] * s + kNormals[f][2] * c;
            for (int k = 0; k < 4; k++) {
                MeshVertex v;
                // Rotate the local corner around Y, then translate to the box
                // center (Y is untouched by the rotation).
                v.px = b.position.x + (kCorners[f][k][0] * hx * c - kCorners[f][k][2] * hz * s);
                v.py = b.position.y + kCorners[f][k][1] * hy;
                v.pz = b.position.z + (kCorners[f][k][0] * hx * s + kCorners[f][k][2] * hz * c);
                v.nx = rnx;
                v.ny = kNormals[f][1];
                v.nz = rnz;
                v.color = col;
                mesh.vertices.push_back(v);
            }
        }
        mesh.bounds.Include({b.position.x - ex, b.position.y - hy, b.position.z - ez});
        mesh.bounds.Include({b.position.x + ex, b.position.y + hy, b.position.z + ez});
        const uint32_t ibase = (uint32_t)vbase;
        for (int f = 0; f < 6; f++) {
            uint32_t f0 = ibase + (uint32_t)f * 4;
            mesh.indices.push_back(f0 + 0);
            mesh.indices.push_back(f0 + 1);
            mesh.indices.push_back(f0 + 2);
            mesh.indices.push_back(f0 + 0);
            mesh.indices.push_back(f0 + 2);
            mesh.indices.push_back(f0 + 3);
        }
    }
}

// Chunked DC extraction of the whole scene canvas model. Run once per
// sdfModel.version change (per-frame declarations hit the version bump only
// when a parameter actually changed, so a static scene extracts exactly once).
// Fills `out` (a fresh MeshPathCache per call); never touches the published
// cache directly, so it can run on the render thread (bench/selftest) or on a
// background extraction thread (interactive). The caller owns publication.
static bool extractProfileEnabled() {
    static const bool enabled = []() {
        const char* v = getenv("XFAWA_PROFILE_EXTRACT");
        return v && atoi(v) != 0;
    }();
    return enabled || g_dynCfg.on;
}

static void meshPathExtractModel(const SDFModel& model, MeshPathCache& out) {
    LARGE_INTEGER t0, t1;
    QueryPerformanceCounter(&t0);

    // Profiling: count extraction runs in-process so the first generation can be
    // distinguished from repeat generations (version-bump re-extraction).
    static uint64_t s_extractRun = 0;
    const uint64_t extractRun = ++s_extractRun;

    out.chunks.clear();
    out.chunkList.clear();
    out.trisTotal = 0;

    const float cell = 1.0f;
    const Bounds& wb = model.worldBounds;
    if (!wb.IsValid()) return;

    int minCx = (int)floorf(wb.min.x / cell) - 1;
    int minCy = (int)floorf(wb.min.y / cell) - 1;
    int minCz = (int)floorf(wb.min.z / cell) - 1;
    int maxCx = (int)ceilf(wb.max.x / cell) + 1;
    int maxCy = (int)ceilf(wb.max.y / cell) + 1;
    int maxCz = (int)ceilf(wb.max.z / cell) + 1;

    const int CW = 16, CH = 4, CD = 16;   // chunk cells per axis
    const int ncx = (maxCx - minCx + CW - 1) / CW;
    const int ncy = (maxCy - minCy + CH - 1) / CH;
    const int ncz = (maxCz - minCz + CD - 1) / CD;

    // Flat, deterministically-ordered job list (chunk row-major). Each chunk is
    // fully independent (own field, own mesh), so extraction is embarrassingly
    // parallel; results are merged in job order afterwards.
    struct ChunkJob {
        int cxi, cyi, czi;
        int cxs, cys, czs;
        ChunkRange range;
        uint64_t id;
    };
    std::vector<ChunkJob> jobs;
    jobs.reserve((size_t)ncx * ncy * ncz);
    for (int cxi = 0; cxi < ncx; cxi++) {
        int cxs = minCx + cxi * CW;
        for (int cyi = 0; cyi < ncy; cyi++) {
            int cys = minCy + cyi * CH;
            for (int czi = 0; czi < ncz; czi++) {
                int czs = minCz + czi * CD;
                ChunkJob j;
                j.cxi = cxi; j.cyi = cyi; j.czi = czi;
                j.cxs = cxs; j.cys = cys; j.czs = czs;
                // Extract range = chunk + 1-cell margin so chunk-boundary quads
                // become interior edges of the range and stay sealed.
                j.range.minX = cxs - 1;
                j.range.minY = cys - 1;
                j.range.minZ = czs - 1;
                j.range.sizeX = CW + 2;
                j.range.sizeY = CH + 2;
                j.range.sizeZ = CD + 2;
                j.range.origin = {0.0f, 0.0f, 0.0f};
                j.range.cellSize = cell;
                j.id = ChunkRange::ChunkId(cxi, cyi, czi);
                jobs.push_back(j);
            }
        }
    }

    const bool doProfile = extractProfileEnabled();
    xraphics_surface::ExtractProfile profile;

    struct JobResult {
        Mesh mesh;
        bool have = false;
    };
    std::vector<JobResult> results(jobs.size());
    const size_t nJobs = jobs.size();
    const size_t nWorkers =
        std::max<size_t>(1, std::min<size_t>(std::thread::hardware_concurrency(), nJobs));
    std::vector<xraphics_surface::ExtractProfile> threadProf(nWorkers);
    // Profiling: per-thread time spent building the chunk-local field
    // (meshPathBuildChunkField QueryCell + sort/unique + copy + PrepareCull).
    // This work is outside DualContouringExtractor::Extract() and was previously
    // only visible inside the total extractMs wall time.
    std::vector<double> threadFieldMs(nWorkers, 0.0);
    std::vector<double> threadQueryMs(nWorkers, 0.0);
    std::vector<double> threadSortMs(nWorkers, 0.0);
    std::vector<double> threadCullMs(nWorkers, 0.0);
    std::atomic<size_t> next(0);
    std::atomic<long long> totalStorePrims(0);

    auto worker = [&](size_t tid) {
        xraphics_surface::DualContouringExtractor ex;
        xraphics_surface::ExtractProfile* lp = doProfile ? &threadProf[tid] : nullptr;
        if (doProfile) xraphics_surface::g_activeProfile = lp;
        std::vector<SDFPrimitive> primStore;
        std::vector<SDFPrimitive> boxStore;
        SDFLocalField field;
        field.stats = doProfile ? &lp->eval : nullptr;
        for (;;) {
            const size_t idx = next.fetch_add(1);
            if (idx >= nJobs) break;
            const ChunkJob& j = jobs[idx];
            LARGE_INTEGER f0, f1;
            if (doProfile) QueryPerformanceCounter(&f0);
            double qMs = 0.0, sMs = 0.0;
            meshPathBuildChunkField(model, j.cxs, j.cys, j.czs,
                                    j.cxs + CW - 1, j.cys + CH - 1, j.czs + CD - 1,
                                    primStore, boxStore, field, doProfile ? &qMs : nullptr,
                                    doProfile ? &sMs : nullptr);
            LARGE_INTEGER fCull;
            if (doProfile) QueryPerformanceCounter(&fCull);
            field.PrepareCull();
            totalStorePrims += (long long)primStore.size();
            if (doProfile) {
                QueryPerformanceCounter(&f1);
                threadFieldMs[tid] += qpcMs(f0, f1);
                threadQueryMs[tid] += qMs;
                threadSortMs[tid] += sMs;
                threadCullMs[tid] += qpcMs(fCull, f1);
            }
            JobResult& r = results[idx];
            bool have = ex.Extract(field, j.range, r.mesh);
            // Conservative cull box: chunk cells + the 1-cell margin that the
            // extracted geometry may reach into. Grown by
            // meshPathEmitExactBoxes to cover boxes straddling the margin.
            r.mesh.bounds.min = {(float)(j.cxs - 1), (float)(j.cys - 1), (float)(j.czs - 1)};
            r.mesh.bounds.max = {(float)(j.cxs + CW + 1), (float)(j.cys + CH + 1), (float)(j.czs + CD + 1)};
            // Append exact analytic box cubes (diverted out of the DC field
            // above), so boxes render as crisp 12-triangle cubes instead of the
            // under-resolved 8-corner DC blob.
            meshPathEmitExactBoxes(boxStore, j.cxs, j.cys, j.czs,
                                   j.cxs + CW - 1, j.cys + CH - 1, j.czs + CD - 1,
                                   r.mesh);
            r.have = have || !r.mesh.IsEmpty();
        }
    };
    {
        std::vector<std::thread> pool;
        pool.reserve(nWorkers - 1);
        for (size_t t = 0; t + 1 < nWorkers; t++) pool.emplace_back(worker, t);
        worker(nWorkers - 1);
        for (auto& th : pool) th.join();
    }
    xraphics_surface::g_activeProfile = nullptr;
    if (doProfile) {
        for (auto& tp : threadProf) {
            profile.eval.evalCalls += tp.eval.evalCalls;
            profile.eval.gradientCalls += tp.eval.gradientCalls;
            profile.eval.primIterations += tp.eval.primIterations;
            profile.eval.fullPrimEvals += tp.eval.fullPrimEvals;
            profile.buildFieldMs += tp.buildFieldMs;
            profile.cellVertexMs += tp.cellVertexMs;
            profile.topologyMs += tp.topologyMs;
            profile.orientMs += tp.orientMs;
            profile.dedupMs += tp.dedupMs;
            profile.cornerEvals += tp.cornerEvals;
            profile.edgeTests += tp.edgeTests;
            profile.crossingEdges += tp.crossingEdges;
            profile.edgeCacheLookups += tp.edgeCacheLookups;
            profile.edgeCacheHits += tp.edgeCacheHits;
            profile.crossingCells += tp.crossingCells;
            profile.vertices += tp.vertices;
            profile.triangles += tp.triangles;
        }
        for (double fm : threadFieldMs) profile.chunkFieldMs += fm;
        for (double fm : threadQueryMs) profile.storeQueryMs += fm;
        for (double fm : threadSortMs) profile.storeSortMs += fm;
        for (double fm : threadCullMs) profile.storeCullMs += fm;
    }

    // Merge in deterministic job order (map node pointers stay stable, so
    // chunkList can hold Mesh* into the map).
    for (size_t idx = 0; idx < nJobs; idx++) {
        if (!results[idx].have) continue;
        const ChunkJob& j = jobs[idx];
        auto& mesh = out.chunks.emplace(j.id, std::move(results[idx].mesh)).first->second;
        mesh.cookie = out.nextCookie++;
        out.chunkList.push_back({j.id, &mesh});
        out.trisTotal += (long long)mesh.indices.size() / 3;
    }

    QueryPerformanceCounter(&t1);
    out.extractMs = qpcMs(t0, t1);
    out.extractedVersion = model.version;
    out.chunksTotal = (int)out.chunkList.size();
    g_frameProfile.meshExtractMs += out.extractMs;
    // Profiling line: run marker (FIRST vs RE-EXTRACT), scale data (world bounds,
    // chunk grid, jobs/workers), then cost. Purely observational.
    printf("[MeshPath] extraction #%llu %s: %d chunks (%d jobs/%zu workers, "
           "grid %dx%dx%d of %dx%dx%d cells, world %.0fx%.0fx%.0f), %lld tris, %.1f ms\n",
           (unsigned long long)extractRun, extractRun == 1 ? "(FIRST)" : "(RE-EXTRACT)",
           out.chunksTotal, (int)nJobs, nWorkers,
           ncx, ncy, ncz, CW, CH, CD,
           wb.max.x - wb.min.x, wb.max.y - wb.min.y, wb.max.z - wb.min.z,
           out.trisTotal, out.extractMs);
    if (doProfile) {
        const SDFEvalStats& ev = profile.eval;
        const double sumStages = profile.chunkFieldMs + profile.buildFieldMs +
                                 profile.cellVertexMs + profile.topologyMs +
                                 profile.orientMs + profile.dedupMs;
        printf("[ExtractProfile] total=%.1fms chunkField=%.1fms buildField=%.1fms "
               "cellVertex=%.1fms topology=%.1fms orient=%.1fms dedup=%.1fms "
               "(sumStages=%.1fms, parallelism=%.2fx)\n",
               out.extractMs, profile.chunkFieldMs, profile.buildFieldMs,
               profile.cellVertexMs, profile.topologyMs, profile.orientMs,
               profile.dedupMs, sumStages,
               sumStages > 0.0 ? sumStages / out.extractMs : 0.0);
        printf("[ExtractProfile] store: query=%.1fms sort=%.1fms cull=%.1fms "
               "(chunkField=%.1fms, avg %.0f prims/chunk)\n",
               profile.storeQueryMs, profile.storeSortMs, profile.storeCullMs,
               profile.chunkFieldMs,
               nJobs > 0 ? (double)totalStorePrims / (double)nJobs : 0.0);
        printf("[ExtractProfile] evalCalls=%lld (corner=%lld grad=%lld*6=%lld) "
               "primIter=%lld fullEval=%lld\n",
               ev.evalCalls, profile.cornerEvals, ev.gradientCalls,
               ev.gradientCalls * 6, ev.primIterations, ev.fullPrimEvals);
        printf("[ExtractProfile] edgeTests=%lld crossingEdges=%lld "
               "cacheLookups=%lld cacheHits=%lld (%.1f%%) crossingCells=%lld "
               "vertices=%lld triangles=%lld\n",
               profile.edgeTests, profile.crossingEdges,
               profile.edgeCacheLookups, profile.edgeCacheHits,
               profile.edgeCacheLookups
                   ? 100.0 * profile.edgeCacheHits / profile.edgeCacheLookups
                   : 0.0,
               profile.crossingCells, profile.vertices, profile.triangles);
    }
    fflush(stdout);
}

// ====================== Background extraction (方案D) ======================
// Interactive path: extraction runs on a worker thread so the first frame does
// not block. The render thread snapshots the (quiescent) model, the worker
// extracts into a fresh MeshPathCache, and the result is published atomically
// via shared_ptr swap. Frames before publication fall back to the march path.
// Bench/selftest modes force synchronous extraction so their measurements and
// the silhouette self-test keep their exact current semantics.
static std::mutex g_meshExtractMutex;
static std::condition_variable g_meshExtractCv;
static std::thread g_meshExtractThread;
static bool g_meshExtractRunning = false;
static bool g_meshExtractShutdown = false;
static bool g_meshExtractPending = false;
static std::shared_ptr<SDFModel> g_meshExtractSnapshot;

static void meshPathExtractWorker() {
    for (;;) {
        std::shared_ptr<SDFModel> snap;
        {
            std::unique_lock<std::mutex> lk(g_meshExtractMutex);
            g_meshExtractCv.wait(lk, [] { return g_meshExtractShutdown || g_meshExtractPending; });
            if (g_meshExtractShutdown) return;
            g_meshExtractPending = false;
            snap = g_meshExtractSnapshot;
        }
        auto fresh = std::make_shared<MeshPathCache>();
        meshPathExtractModel(*snap, *fresh);
        std::lock_guard<std::mutex> lk(g_meshCacheMutex);
        g_meshCacheCurrent = std::move(fresh);
    }
}

static void meshPathShutdownExtract();   // fwd (joined via atexit / explicit call)

static void meshPathRequestExtract(const SDFModel& model) {
    std::lock_guard<std::mutex> lk(g_meshExtractMutex);
    // Snapshot on the render thread: the model is quiescent between frames
    // here (RebuildAcceleration already ran, Put/Clear happen during scene
    // building), so copying primitives + rebuilding an identical grid is safe.
    // The worker never touches the live model. Kick off new work only when the
    // version actually changed: the render thread re-requests every frame while
    // the published cache is stale, and re-flagging pending for an identical
    // version would make the worker immediately re-extract the same snapshot
    // (a multi-second repeat loop starving the render thread).
    if (!g_meshExtractSnapshot || g_meshExtractSnapshot->version != model.version) {
        auto snap = std::make_shared<SDFModel>();
        snap->primitives = model.primitives;   // already Prepare()'d by the frame's rebuild
        snap->version = model.version;
        snap->RebuildAcceleration();           // rebuild grid + worldBounds identically
        g_meshExtractSnapshot = snap;
        g_meshExtractPending = true;
        if (!g_meshExtractRunning) {
            g_meshExtractRunning = true;
            std::atexit(meshPathShutdownExtract);   // join the worker at process exit
            g_meshExtractThread = std::thread(meshPathExtractWorker);
        }
        g_meshExtractCv.notify_one();
    }
}

static void meshPathShutdownExtract() {
    {
        std::lock_guard<std::mutex> lk(g_meshExtractMutex);
        g_meshExtractShutdown = true;
        g_meshExtractCv.notify_all();
    }
    if (g_meshExtractRunning) {
        if (g_meshExtractThread.joinable()) g_meshExtractThread.join();
        g_meshExtractRunning = false;
    }
}

// Bench + selftest + dynamic bench keep the synchronous (blocking) first-frame
// extraction so timings and the silhouette comparison behave exactly as before.
// Interactive use gets the non-blocking background extraction.
static bool meshPathSyncExtract() {
    return g_benchFrames > 0 || g_meshSelfTest || g_dynCfg.on;
}

// ====================== Dynamic Interactive Bench (implementation) ======================
// Mirrors xr_camera_move's basis (forward=(-sy,-cy) in XZ, right=(cy,-sy)) so
// simulated movement matches real key input exactly.
static void dynCamMove(int direction, float distance) {
    const float yawRad = g_camera.yaw * 3.14159265f / 180.0f;
    const float sy = sinf(yawRad), cy = cosf(yawRad);
    const float fwdX = -sy, fwdZ = -cy;
    const float rightX = cy, rightZ = -sy;
    switch (direction) {
        case 0: g_camera.posX += fwdX * distance; g_camera.posZ += fwdZ * distance; break; // forward
        case 1: g_camera.posX -= fwdX * distance; g_camera.posZ -= fwdZ * distance; break; // back
        case 2: g_camera.posX -= rightX * distance; g_camera.posZ -= rightZ * distance; break; // left
        case 3: g_camera.posX += rightX * distance; g_camera.posZ += rightZ * distance; break; // right
        case 4: g_camera.posY += distance; break; // up
        case 5: g_camera.posY -= distance; break; // down
    }
}

static double dynPercentile(const std::vector<double>& v, double p) {
    if (v.empty()) return 0.0;
    if (v.size() == 1) return v[0];
    std::vector<double> s = v;
    std::sort(s.begin(), s.end());
    double idx = p * (double)(s.size() - 1);
    size_t lo = (size_t)floor(idx);
    size_t hi = (size_t)ceil(idx);
    if (lo == hi) return s[lo];
    return s[lo] + (s[hi] - s[lo]) * (idx - (double)lo);
}

// Worst sustained "1% low": average of the slowest p-fraction of frames as FPS
// (the 1%-low / 0.1%-low stutter numbers gamers use).
static double dynWorstAvgFps(const std::vector<double>& v, double frac) {
    if (v.empty()) return 0.0;
    std::vector<double> s = v;
    std::sort(s.begin(), s.end());
    size_t n = (size_t)std::max<size_t>(1, (size_t)ceil(frac * (double)s.size()));
    n = std::min(n, s.size());
    double sum = 0;
    for (size_t i = s.size() - n; i < s.size(); i++) sum += s[i];
    const double avgMs = sum / (double)n;
    return avgMs > 0 ? 1000.0 / avgMs : 0.0;
}

static void dynDumpLongFrame(int phase, int frameIdx, double totalMs, const DynStageAcc& f,
                             double extractMs, double rebuildMs) {
    printf("[DynFrame] LONG FRAME: phase=%-11s frame#=%d total=%.2fms (%.1f FPS)\n",
           g_dynPhaseName[phase], frameIdx, totalMs, 1000.0 / totalMs);
    printf("  cam=%.2f cull=%.2f mesh=%.2f march=%.2f | upload=%.2f draw=%.2f readback=%.2f pboMapWait=%.2f | presentU=%.2f presentD=%.2f backend=%.2f | cacheLock=%.3f wait/sync=%.2f\n",
           f.camMs, f.cullMs, f.meshMs, f.marchMs, f.uploadMs, f.drawMs, f.readbackMs, f.pboMapMs,
           f.presentUMs, f.presentDMs, f.backendMs, f.cacheLockMs, f.waitMs);
    printf("  extract=%s(%.1fms) rebuild=%s(%.1fms) meshActive=%s cam=(%.1f,%.1f,%.1f) yaw=%.1f pitch=%.1f\n",
           extractMs > 0.0 ? "YES" : "no", extractMs, rebuildMs > 0.0 ? "YES" : "no", rebuildMs,
           f.meshMs > 0.0 || f.cullMs > 0.0 ? "YES" : "no",
           g_camera.posX, g_camera.posY, g_camera.posZ, g_camera.yaw, g_camera.pitch);
    fflush(stdout);
}

static void dynFinalizePhase(int p, double nowWallMs) {
    DynPhaseStats& ps = g_dynStats[p];
    if (ps.frames == 0) {
        printf("[DynBench] phase %-11s: no frames captured (elapsed=%.1fs)\n",
               g_dynPhaseName[p], 0.001 * (nowWallMs - g_dynPhaseStartWall));
        fflush(stdout);
        return;
    }
    const double n = (double)ps.frames;
    double sum = 0;
    for (double x : ps.frameMs) sum += x;
    const double avgMs = sum / n;
    const double avgFps = 1000.0 / avgMs;
    const double p95 = dynPercentile(ps.frameMs, 0.95);
    const double p99 = dynPercentile(ps.frameMs, 0.99);
    const double low1 = dynWorstAvgFps(ps.frameMs, 0.01);
    const double low01 = dynWorstAvgFps(ps.frameMs, 0.001);
    const double minFps = ps.maxFrameMs > 0 ? 1000.0 / ps.maxFrameMs : 0.0;
    const DynStageAcc& s = ps.st;
    printf("[DynBench] === phase %-11s === frames=%d elapsed=%.1fs mesh-active=%d fallback=%d\n",
           g_dynPhaseName[p], ps.frames, 0.001 * (nowWallMs - g_dynPhaseStartWall),
           ps.frames - s.fallbackFrames, s.fallbackFrames);
    printf("  avg %.2f ms (%.1f FPS)  1%%low %.1f FPS  0.1%%low %.1f FPS  min %.1f FPS  P95 %.2f ms  P99 %.2f ms  max %.2f ms\n",
           avgMs, avgFps, low1, low01, minFps, p95, p99, ps.maxFrameMs);
    printf("  stages(avg ms): cam %.3f cull %.3f mesh %.3f march %.3f | upload %.3f draw %.3f readback %.3f pboMapWait %.3f | presentU %.3f presentD %.3f backend %.3f | cacheLock %.4f wait/sync %.3f | rebuild %.3f(%d) extract %.1f(%d)\n",
           s.camMs / n, s.cullMs / n, s.meshMs / n, s.marchMs / n,
           s.uploadMs / n, s.drawMs / n, s.readbackMs / n, s.pboMapMs / n,
           s.presentUMs / n, s.presentDMs / n, s.backendMs / n,
           s.cacheLockMs / n, s.waitMs / n,
           s.rebuildMs / n, s.rebuildFrames, s.extractMs / n, s.extractFrames);
    fflush(stdout);
}

static void dynPrintSummary() {
    printf("\n[DynBench] ===================== SCENE SUMMARY =====================\n");
    auto avgFpsOf = [](int p) -> double {
        DynPhaseStats& ps = g_dynStats[p];
        if (ps.frames == 0) return 0.0;
        double sum = 0;
        for (double x : ps.frameMs) sum += x;
        return 1000.0 / (sum / (double)ps.frames);
    };
    const double staticFps = avgFpsOf(DYN_STATIC);
    const double rotFps    = avgFpsOf(DYN_ROTATE);
    const double rwFps     = avgFpsOf(DYN_ROTATE_MOVE);
    const double comboFps  = avgFpsOf(DYN_COMBO);
    const double keysFps   = avgFpsOf(DYN_KEYS);
    const double dragFps   = avgFpsOf(DYN_DRAG);
    double worstLow1 = 1e18, worstP99 = 0, worstMax = 0;
    int worstPhase = DYN_ROTATE;
    double worstFps = avgFpsOf(DYN_ROTATE);
    for (int p = DYN_ROTATE; p < DYN_PHASE_COUNT; p++) {
        DynPhaseStats& ps = g_dynStats[p];
        if (ps.frames == 0) continue;
        double low1 = dynWorstAvgFps(ps.frameMs, 0.01);
        if (low1 < worstLow1) worstLow1 = low1;
        double p99 = dynPercentile(ps.frameMs, 0.99);
        if (p99 > worstP99) worstP99 = p99;
        if (ps.maxFrameMs > worstMax) worstMax = ps.maxFrameMs;
        double f = avgFpsOf(p);
        if (f < worstFps) { worstFps = f; worstPhase = p; }
    }
    if (worstLow1 > 1e17) worstLow1 = 0;
    const double staticMs = staticFps > 0 ? 1000.0 / staticFps : 0.0;
    printf("[DynBench] 静态FPS=%.1f 旋转FPS=%.1f 旋转+W=%.1f combo(WASD)=%.1f keys=%.1f drag=%.1f\n",
           staticFps, rotFps, rwFps, comboFps, keysFps, dragFps);
    printf("[DynBench] 最差动态相=%s(%.1f FPS) 跨相1%%low=%.1f FPS 平均P99=%.2fms Max=%.2fms | 相对静态掉帧=%.1f%%\n",
           g_dynPhaseName[worstPhase], worstFps, worstLow1, worstP99, worstMax,
           staticFps > 0 ? (1.0 - worstFps / staticFps) * 100.0 : 0.0);
    printf("[DynBench] 静态单帧(avg)=%.2fms -> 动态最差相单帧(avg)=%.2fms  (pboMapWait最差=%.2fms)\n",
           staticMs, worstFps > 0 ? 1000.0 / worstFps : 0.0, worstP99);
    if (g_dynWorst.valid) {
        const DynLongFrame& w = g_dynWorst;
        printf("\n[DynBench] 最严重长帧: phase=%s frame#=%d total=%.2fms | cam=%.2f cull=%.2f mesh=%.2f march=%.2f upload=%.2f draw=%.2f readback=%.2f pboMap=%.2f presentU=%.2f presentD=%.2f backend=%.2f cacheLock=%.3f wait/sync=%.2f | extract=%.1f rebuild=%.1f | cam=(%.1f,%.1f,%.1f) yaw=%.1f pitch=%.1f\n",
               g_dynPhaseName[w.phase], w.frameIdx, w.total, w.st.camMs, w.st.cullMs, w.st.meshMs,
               w.st.marchMs, w.st.uploadMs, w.st.drawMs, w.st.readbackMs, w.st.pboMapMs,
               w.st.presentUMs, w.st.presentDMs, w.st.backendMs, w.st.cacheLockMs, w.st.waitMs,
               w.extractMs, w.rebuildMs, w.cam[0], w.cam[1], w.cam[2], w.yaw, w.pitch);
    }
    printf("[DynBench] startup: %d frame(s) total=%.1fms extract=%.1fms upload=%.1fms\n",
           g_dynStartupFrames, g_dynStartupTotalMs, g_dynStartupExtractMs, g_dynStartupUploadMs);
    if (g_dynWarmupFrames > 0) {
        printf("[DynBench] warmup: %d extraction frame(s) total=%.1fms extract=%.1fms upload=%.1fms (excluded from phase stats)\n",
               g_dynWarmupFrames, g_dynWarmupTotalMs, g_dynWarmupExtractMs, g_dynWarmupUploadMs);
    }
    printf("[DynBench] ==========================================================\n");
    fflush(stdout);
}

// Simulated input each frame. Cheap on purpose: it mirrors what WM_MOUSEMOVE /
// WM_KEYDOWN actually push (a handful of floats), so it does not hide render cost.
static void dynCamSim(double nowWallMs) {
    if (!g_dynStarted) return;
    const double e = 0.001 * (nowWallMs - g_dynPhaseStartWall); // seconds into phase
    const double d = std::min(std::max(0.001 * (nowWallMs - g_dynPrevFrameWall), 0.0005), 0.25);
    g_camera.active = true;
    switch (g_dynPhase) {
        case DYN_STATIC: break; // locked camera, steady-state baseline
        case DYN_ROTATE: {
            g_camera.yaw += (float)(g_dynCfg.yawDegPerSec * d);
            g_camera.pitch = (float)(g_dynCfg.pitchDeg * sin(e * 3.14159265 * 0.5));
            break;
        }
        case DYN_ROTATE_MOVE: {
            g_camera.yaw += (float)(g_dynCfg.yawDegPerSec * d);
            g_camera.pitch = (float)(g_dynCfg.pitchDeg * sin(e * 3.14159265 * 0.5));
            if (g_dynHeldW) dynCamMove(0, (float)(g_dynCfg.movePerSec * d));
            break;
        }
        case DYN_COMBO: { // WASD box-strafe: forward/right/back/left, 2s per key
            const double cyc = fmod(e, 8.0);
            if (cyc < 2.0) dynCamMove(0, (float)(g_dynCfg.movePerSec * d));
            else if (cyc < 4.0) dynCamMove(3, (float)(g_dynCfg.movePerSec * d));
            else if (cyc < 6.0) dynCamMove(1, (float)(g_dynCfg.movePerSec * d));
            else dynCamMove(2, (float)(g_dynCfg.movePerSec * d));
            g_camera.yaw += (float)(g_dynCfg.yawDegPerSec * 0.5 * d);
            g_camera.pitch = (float)(g_dynCfg.pitchDeg * 0.5 * sin(e * 3.14159265 * 0.75));
            break;
        }
        case DYN_KEYS: { // rapid key-tap equivalent: toggle direction each frame
            g_dynKeysDir = -g_dynKeysDir;
            if (g_dynKeysDir > 0) dynCamMove(0, (float)(g_dynCfg.movePerSec * d));
            g_camera.yaw += (float)(g_dynCfg.yawDegPerSec * d);
            break;
        }
        case DYN_DRAG: { // mouse-drag pan: continuous yaw/pitch deltas, no translation
            g_camera.yaw += (float)(g_dynCfg.yawDegPerSec * 0.6 * d);
            g_camera.pitch = (float)(g_dynCfg.pitchDeg * sin(e * 3.14159265 * 0.4));
            break;
        }
    }
    if (g_camera.pitch > 89.0f) g_camera.pitch = 89.0f;
    if (g_camera.pitch < -89.0f) g_camera.pitch = -89.0f;
}

// Called at the top of WM_PAINT. Runs the simulated input for this frame.
static void dynBenchFrameStart(double frameStartMs, double* outCamMs) {
    const double w = wallMs();
    dynCamSim(w);   // dt derived from g_dynPrevFrameWall (prior frame start)
    g_dynPrevFrameWall = w;
    g_dynCamMsLast = 0.0; // simulated input costs nothing; render cost is what we measure
    *outCamMs = 0.0;
}

// Called at the end of WM_PAINT. Samples the completed frame into the current
// phase and advances phases by wall-clock budget.
static void dynBenchFrameEnd(double frameStartMs, double frameEndMs, bool meshActive, const GLStageStats& gls) {
    const double totalMs = frameEndMs - frameStartMs;
    if (!g_dynStarted) {
        // Accumulate pre-startup frames (march fallback / empty scene) so the
        // time-to-first-mesh-frame is reported. Wait until a mesh-active frame
        // (the sync extraction + first upload) before starting the bench, so
        // that startup work never leaks into phase stats.
        g_dynStartupFrames++;
        g_dynStartupTotalMs += totalMs;
        if (g_dynStartupFrames == 1) {
            // Capture the scene's initial camera pose. Real mouse deltas are
            // suppressed in WM_TIMER while the bench is on, so this is the pose
            // the scene was authored with (not a startup-swing pose).
            g_dynInitCamPos[0] = g_camera.posX;
            g_dynInitCamPos[1] = g_camera.posY;
            g_dynInitCamPos[2] = g_camera.posZ;
            g_dynInitCamYaw = g_camera.yaw;
            g_dynInitCamPitch = g_camera.pitch;
        }
        if (!meshActive) return;
        g_dynStarted = true;
        g_dynPhase = DYN_STATIC;
        g_dynPhaseStartWall = wallMs();
        g_dynPrevFrameWall = wallMs();
        g_dynFrameIndex = 0;
        g_dynStartupExtractMs = g_frameProfile.meshExtractMs;
        g_dynStartupUploadMs = g_frameProfile.meshUploadMs;
        g_dynPrevMeshRenderMs = g_frameProfile.meshRenderMs;
        g_dynPrevBackendMs = g_frameProfile.backendMs;
        g_dynPrevMarchMs = g_frameProfile.marchMs;
        g_dynPrevCullMs = g_frameProfile.cullBuildMs;
        g_dynPrevExtractMs = g_frameProfile.meshExtractMs;
        g_dynPrevRebuildMs = g_frameProfile.rebuildMs;
        g_dynPrevCacheLockMs = g_frameProfile.cacheLockMs;
        g_dynPrevUploads = g_frameProfile.uploads;
        g_dynPrevReadbacks = g_frameProfile.readbacks;
        g_dynPrevRebuildFrames = g_frameProfile.rebuildFrames;
        g_dynPrevExtractFrames = g_frameProfile.extractFrames;
        printf("[DynBench] started: %d pre-startup frame(s) total=%.1fms extract=%.1fms upload=%.1fms\n",
               g_dynStartupFrames, g_dynStartupTotalMs, g_dynStartupExtractMs, g_dynStartupUploadMs);
        fflush(stdout);
        return;
    }

    const double dMeshRender = g_frameProfile.meshRenderMs - g_dynPrevMeshRenderMs;
    const double dBackend    = g_frameProfile.backendMs - g_dynPrevBackendMs;
    const double dMarch      = g_frameProfile.marchMs - g_dynPrevMarchMs;
    const double dCull       = g_frameProfile.cullBuildMs - g_dynPrevCullMs;
    const double dExtract    = g_frameProfile.meshExtractMs - g_dynPrevExtractMs;
    const double dRebuild    = g_frameProfile.rebuildMs - g_dynPrevRebuildMs;
    const double dCacheLock  = g_frameProfile.cacheLockMs - g_dynPrevCacheLockMs;
    const long long dUploads  = g_frameProfile.uploads - g_dynPrevUploads;
    const long long dReadbacks = g_frameProfile.readbacks - g_dynPrevReadbacks;
    const long long dRebuildFrames = g_frameProfile.rebuildFrames - g_dynPrevRebuildFrames;
    const long long dExtractFrames = g_frameProfile.extractFrames - g_dynPrevExtractFrames;

    g_dynPrevMeshRenderMs = g_frameProfile.meshRenderMs;
    g_dynPrevBackendMs = g_frameProfile.backendMs;
    g_dynPrevMarchMs = g_frameProfile.marchMs;
    g_dynPrevCullMs = g_frameProfile.cullBuildMs;
    g_dynPrevExtractMs = g_frameProfile.meshExtractMs;
    g_dynPrevRebuildMs = g_frameProfile.rebuildMs;
    g_dynPrevCacheLockMs = g_frameProfile.cacheLockMs;
    g_dynPrevUploads = g_frameProfile.uploads;
    g_dynPrevReadbacks = g_frameProfile.readbacks;
    g_dynPrevRebuildFrames = g_frameProfile.rebuildFrames;
    g_dynPrevExtractFrames = g_frameProfile.extractFrames;

    const bool extractFrame = dExtract > 0.0;
    if (extractFrame) {
        // The frame that absorbs the background extraction's cost is one-time
        // startup work (model build + full upload), not steady-state interactive
        // cost. Report it and skip the phase distribution so the static baseline
        // stays clean.
        g_dynWarmupFrames++;
        g_dynWarmupTotalMs += totalMs;
        g_dynWarmupExtractMs += dExtract;
        g_dynWarmupUploadMs += gls.meshUploadMs;
        if (totalMs > g_dynCfg.longFrameMs) {
            printf("[DynBench] warmup frame: total=%.2fms extract=%.2fms upload=%.2fms (startup extraction)\n",
                   totalMs, dExtract, gls.meshUploadMs);
            fflush(stdout);
        }
    } else {
    DynStageAcc f;
    f.camMs = g_dynCamMsLast;
    f.cullMs = dCull;
    f.meshMs = dMeshRender;
    f.marchMs = dMarch;
    f.uploadMs = gls.meshUploadMs;
    f.drawMs = gls.meshDrawMs;
    f.readbackMs = gls.meshReadbackMs;
    f.pboMapMs = gls.pboMapWaitMs;
    f.presentUMs = gls.presentUploadMs;
    f.presentDMs = gls.presentDrawMs;
    f.backendMs = dBackend;
    f.cacheLockMs = dCacheLock;
    f.waitMs = f.readbackMs + f.pboMapMs + f.cacheLockMs;
    f.rebuildMs = dRebuild; f.rebuildFrames = (int)dRebuildFrames;
    f.extractMs = dExtract; f.extractFrames = (int)dExtractFrames;
    if (!meshActive) { f.fallbackFrames = 1; f.fallbackMs = totalMs; }

    DynPhaseStats& ps = g_dynStats[g_dynPhase];
    ps.frames++;
    ps.frameMs.push_back(totalMs);
    if (totalMs > ps.maxFrameMs) ps.maxFrameMs = totalMs;
    DynStageAcc& s = ps.st;
    s.camMs += f.camMs;
    s.cullMs += f.cullMs;
    s.meshMs += f.meshMs;
    s.marchMs += f.marchMs;
    s.uploadMs += f.uploadMs;
    s.drawMs += f.drawMs;
    s.readbackMs += f.readbackMs;
    s.pboMapMs += f.pboMapMs;
    s.presentUMs += f.presentUMs;
    s.presentDMs += f.presentDMs;
    s.backendMs += f.backendMs;
    s.waitMs += f.waitMs;
    s.cacheLockMs += f.cacheLockMs;
    s.rebuildMs += f.rebuildMs; s.rebuildFrames += f.rebuildFrames;
    s.extractMs += f.extractMs; s.extractFrames += f.extractFrames;
    s.fallbackFrames += f.fallbackFrames; s.fallbackMs += f.fallbackMs;

    if (totalMs > g_dynCfg.longFrameMs) {
        dynDumpLongFrame(g_dynPhase, g_dynFrameIndex, totalMs, f, dExtract, dRebuild);
        if (!g_dynWorst.valid || totalMs > g_dynWorst.total) {
            g_dynWorst.valid = true;
            g_dynWorst.phase = g_dynPhase;
            g_dynWorst.frameIdx = g_dynFrameIndex;
            g_dynWorst.total = totalMs;
            g_dynWorst.st = f;
            g_dynWorst.extractMs = dExtract;
            g_dynWorst.rebuildMs = dRebuild;
            g_dynWorst.cam[0] = g_camera.posX;
            g_dynWorst.cam[1] = g_camera.posY;
            g_dynWorst.cam[2] = g_camera.posZ;
            g_dynWorst.yaw = g_camera.yaw;
            g_dynWorst.pitch = g_camera.pitch;
        }
    }
    } // end: !extractFrame (warmup frames skipped)
    g_dynFrameIndex++;

    // Phase advance by wall-clock budget (sample-then-advance so the final
    // frame of a phase is attributed to that phase). secs[] is in seconds.
    if ((wallMs() - g_dynPhaseStartWall) >= g_dynCfg.secs[g_dynPhase] * 1000.0) {
        dynFinalizePhase(g_dynPhase, wallMs());
        g_dynPhase++;
        g_dynPhaseStartWall = wallMs();
        g_dynHeldW = (g_dynPhase == DYN_ROTATE_MOVE);
        g_dynKeysDir = 0.0;
        if (g_dynPhase < DYN_PHASE_COUNT) {
            printf("[DynBench] phase -> %s\n", g_dynPhaseName[g_dynPhase]);
            fflush(stdout);
        }
    }
    if (g_dynPhase >= DYN_PHASE_COUNT && !g_dynFinished) {
        g_dynFinished = true;
        dynPrintSummary();
    }
}

// Rasterize the visible chunks of the scene canvas via the GL mesh path.
// Returns true when mesh pixels are ready (the caller blits them instead of the
// march pixels). Camera + frustum follow the scene march convention
// (renderMultiPrimitiveFrame): look_at with forward=(-sy*cp, sp, -cy*cp) and
// perspective(fov, aspect, 0.1, 100) at the same 240x180 internal resolution.
static bool meshPathRenderFrame(XRCanvas3DCommand& canvas, const RenderView& rv, int fullW, int fullH) {
    g_glBackend.SetAsyncReadback(meshPathOverlapEnabled() && !g_meshSelfTest);
    const uint64_t curVersion = canvas.sdfModel.version;
    if (g_dynProfileOn) g_dynMeshVersion = curVersion;
    // T5 static-camera cache (XFAWA_PRESENT_OPT>=2): when camera + scene +
    // raster size are unchanged since the last successfully rendered frame,
    // reuse the previous mesh raster + sky gradient (output is identical).
    static const bool sStaticCacheOn = []() {
        const char* v = getenv("XFAWA_PRESENT_OPT");
        return v && atoi(v) >= 2;
    }();
    static bool sStaticValid = false;
    static double sCamPos[3] = {0, 0, 0};
    static float sYaw = 0, sPitch = 0, sFov = 0;
    static uint64_t sVersion = 0;
    static int sRW = 0, sRH = 0;
    bool cacheHit = false;    std::shared_ptr<MeshPathCache> cache;
    {
        LARGE_INTEGER tLock0, tLock1;
        if (frameProfileEnabled()) QueryPerformanceCounter(&tLock0);
        std::lock_guard<std::mutex> lk(g_meshCacheMutex);
        cache = g_meshCacheCurrent;
        if (frameProfileEnabled()) {
            QueryPerformanceCounter(&tLock1);
            g_frameProfile.cacheLockMs += qpcMs(tLock0, tLock1);
        }
    }
    if (!cache || cache->extractedVersion != curVersion) {
        if (meshPathSyncExtract()) {
            // Bench/selftest: blocking first-frame extraction (exact prior
            // behavior so timings + silhouette comparison stay comparable).
            auto fresh = std::make_shared<MeshPathCache>();
            meshPathExtractModel(canvas.sdfModel, *fresh);
            {
                std::lock_guard<std::mutex> lk(g_meshCacheMutex);
                g_meshCacheCurrent = fresh;
            }
            g_frameProfile.extractFrames++;
            cache = std::move(fresh);
        } else {
            // Interactive: kick off background extraction; frames fall back to
            // the march path until the mesh is ready.
            g_meshPathPending = true;
            meshPathRequestExtract(canvas.sdfModel);
            return false;
        }
    }
    if (!cache || cache->chunkList.empty()) return false;

    int max_w = meshResMaxW(), max_h = meshResMaxH();
    float aspect = (float)fullW / (float)fullH;
    int rw, rh;
    if (aspect > 1.0f) {
        rw = max_w;
        rh = (int)(rw / aspect);
        if (rh > max_h) { rh = max_h; rw = (int)(rh * aspect); }
    } else {
        rh = max_h;
        rw = (int)(rh * aspect);
        if (rw > max_w) { rw = max_w; rh = (int)(rw / aspect); }
    }
    if (rw < 1) rw = 1;
    if (rh < 1) rh = 1;

    const bool sEligible = sStaticCacheOn && !g_meshSelfTest;
    cacheHit = sEligible && sStaticValid &&
        sCamPos[0] == rv.posX && sCamPos[1] == rv.posY && sCamPos[2] == rv.posZ &&
        sYaw == rv.yaw && sPitch == rv.pitch && sFov == rv.fov &&
        sVersion == curVersion && sRW == rw && sRH == rh &&
        g_meshPathPixels != nullptr;
    if (cacheHit) return true;
    if (sEligible) {
        sCamPos[0] = rv.posX; sCamPos[1] = rv.posY; sCamPos[2] = rv.posZ;
        sYaw = rv.yaw; sPitch = rv.pitch; sFov = rv.fov;
        sVersion = curVersion; sRW = rw; sRH = rh;
    }

    float yawRad = rv.yaw * 3.14159265f / 180.0f;
    float pitchRad = rv.pitch * 3.14159265f / 180.0f;
    float cy = cosf(yawRad), sy = sinf(yawRad);
    float cp = cosf(pitchRad), sp = sinf(pitchRad);
    Vec3 camPos = {rv.posX, rv.posY, rv.posZ};
    Vec3 forward = {-sy * cp, sp, -cy * cp};
    Vec3 target = vec3_add(camPos, forward);
    Mat4 view = mat4_look_at(camPos, target, {0.0f, 1.0f, 0.0f});
    Mat4 proj = mat4_perspective(rv.fov * 3.14159265f / 180.0f, aspect, 0.1f, 100.0f);
    Frustum frustum = Frustum::fromViewProjection(mat4_mul(proj, view));

    std::vector<MeshRaster> rasters;
    rasters.reserve(cache->chunkList.size());
    long long trisDrawn = 0;
    LARGE_INTEGER tCull0, tCull1;
    if (frameProfileEnabled()) QueryPerformanceCounter(&tCull0);
    for (const auto& kv : cache->chunkList) {
        const Mesh& mesh = *kv.second;
        if (!frustum.isBoxVisible(mesh.bounds.min, mesh.bounds.max)) continue;
        MeshRaster mr;
        mr.vertices = (const MeshRasterVertex*)mesh.vertices.data();
        mr.vertexCount = (uint32_t)mesh.vertices.size();
        mr.indices = mesh.indices.data();
        mr.indexCount = (uint32_t)mesh.indices.size();
        mr.cookie = mesh.cookie;
        rasters.push_back(mr);
        trisDrawn += (long long)mesh.indices.size() / 3;
    }
    if (frameProfileEnabled()) {
        QueryPerformanceCounter(&tCull1);
        g_frameProfile.cullBuildMs += qpcMs(tCull0, tCull1);
    }
    if (rasters.empty()) {
        sStaticValid = false;
        return false;
    }

    RenderView mrv = rv;
    mrv.cameraMode = 1;      // scene look_at camera
    mrv.overrideW = rw;      // same internal resolution as the march reference
    mrv.overrideH = rh;
    mrv.nearPlane = 0.1f;
    mrv.farPlane = 100.0f;

    LARGE_INTEGER t0, t1;
    QueryPerformanceCounter(&t0);
    bool ok = g_glBackend.RenderMeshes(mrv, rasters.data(), (uint32_t)rasters.size());
    QueryPerformanceCounter(&t1);

    g_meshPathPixels = g_glBackend.GetMeshPixels();
    g_meshPathW = g_glBackend.GetMeshWidth();
    g_meshPathH = g_glBackend.GetMeshHeight();

    // Restore the legacy gradient sky background: the GL path clears to black,
    // so fill every background pixel with the march's dark->light ramp (the
    // sky depends only on the camera, so it is per-frame, not cached).
    if (ok && g_meshPathPixels && rw > 0 && rh > 0 &&
        g_meshPathW == rw && g_meshPathH == rh) {
        LARGE_INTEGER tSky0, tSky1;
        if (frameProfileEnabled()) QueryPerformanceCounter(&tSky0);
        g_meshSkyPixels.resize((size_t)rw * rh);
        meshPathFillSky(forward, rv.fov, aspect, rw, rh, g_meshPathPixels,
                        g_meshSkyPixels.data());
        g_meshPathPixels = g_meshSkyPixels.data();
        if (frameProfileEnabled()) {
            QueryPerformanceCounter(&tSky1);
            g_frameProfile.skyFillMs += qpcMs(tSky0, tSky1);
        }
    }

    g_frameProfile.meshRenderMs += qpcMs(t0, t1);
    g_frameProfile.chunksVisible += (int)rasters.size();
    g_frameProfile.chunksTotal = cache->chunksTotal;
    g_frameProfile.trisDrawn += trisDrawn;
    g_frameProfile.trisTotal = cache->trisTotal;

    // Self-test (XFAWA_MESH_SELFTEST=1): march the same scene at the same
    // internal resolution with the same standard look_at camera and report the
    // silhouette diff vs the mesh rasterization.
    if (g_meshSelfTest && ok && g_meshPathPixels && rw > 0 && rh > 0) {
        LARGE_INTEGER tMar0, tMar1;
        if (frameProfileEnabled()) QueryPerformanceCounter(&tMar0);
        std::vector<uint32_t> marchBuf((size_t)rw * rh, 0xFF1a1a2e);
        meshPathSelfTestMarch(frustum, camPos, forward, rv.fov, aspect, rw, rh,
                              canvas.sceneObjects, marchBuf);
        if (frameProfileEnabled()) {
            QueryPerformanceCounter(&tMar1);
            g_frameProfile.marchMs += qpcMs(tMar0, tMar1);
        }

        const size_t n = (size_t)rw * rh;
        // Both sides share the legacy gradient sky background (mesh pixels are
        // sky-filled above, the march fills it on miss), so "lit" means the
        // pixel differs from the sky color at that pixel, not merely non-black.
        const Vec3 up = {0.0f, 1.0f, 0.0f};
        const Vec3 svec = vec3_norm(vec3_cross(forward, up));
        const Vec3 uvec = vec3_cross(svec, forward);
        const float tanHalf = tanf(rv.fov * 3.14159265f / 360.0f);
        const float invW = 1.0f / rw, invH = 1.0f / rh;
        int meshLit = 0, marchLit = 0, silDiff = 0;
        for (int y = 0; y < rh; y++) {
            for (int x = 0; x < rw; x++) {
                const size_t i = (size_t)y * rw + x;
                const uint32_t sky =
                    meshPathSkyAt(svec, uvec, forward, tanHalf, aspect, invW, invH, x, y);
                uint32_t a = g_meshPathPixels[i], b = marchBuf[i];
                bool meshOn = (a & 0x00FFFFFFu) != (sky & 0x00FFFFFFu);
                bool marchOn = (b & 0x00FFFFFFu) != (sky & 0x00FFFFFFu);
                if (meshOn) meshLit++;
                if (marchOn) marchLit++;
                if (meshOn != marchOn) silDiff++;
            }
        }

        printf("[MeshSelftest] cam=(%.1f,%.1f,%.1f) yaw=%.0f pitch=%.0f fov=%.0f "
               "camActive=%d  meshLit=%d marchLit=%d  "
               "silhouetteDiff=%d/%zu (%.2f%%)\n",
               rv.posX, rv.posY, rv.posZ, rv.yaw, rv.pitch, rv.fov,
               (int)g_camera.active,
               meshLit, marchLit, silDiff, n, 100.0 * silDiff / (double)n);
        const double pct = 100.0 * silDiff / (double)n;
        printf("[MeshSelftest] %s (tolerance 5.0%%)\n",
               pct <= 5.0 ? "PASS" : "FAIL");
        fflush(stdout);
    }

    sStaticValid = ok && g_meshPathPixels;
    return ok && g_meshPathPixels;
}

// Nearest-neighbor upscale of the internal mesh raster (rw x rh) into the
// full DIB, identical to the march path's own internal-res -> canvas upscale.
// 方案6: per-pixel float multiply + clamp is replaced by precomputed integer
// index tables (built once per (dst,src) pair, reused across frames), so the
// inner loop is a pure integer table lookup. The table is built with the same
// float expression + clamp as before, so the mapping is bit-identical.
struct ScaleMap {
    std::vector<int> idx;
    int dst = -1, src = -1;
};
static ScaleMap g_scaleX, g_scaleY;

static const int* getScaleMap(ScaleMap& m, int dst, int src) {
    if (m.dst != dst || m.src != src) {
        m.idx.resize(dst);
        float scale = (float)src / dst;
        for (int i = 0; i < dst; i++) {
            int v = (int)(i * scale);
            if (v >= src) v = src - 1;
            m.idx[i] = v;
        }
        m.dst = dst; m.src = src;
    }
    return m.idx.data();
}

// T1 bilinear upscale (CPU): same pixel-center mapping GL_LINEAR uses, so the
// CPU-bilinear and GPU-linear test cases are visually equivalent. Indexes and
// 8-bit fixed-point weights are precomputed per (dst,src) pair and reused.
struct BilerpTable {
    std::vector<int> lo, hi, w;
    int dst = -1, src = -1;
};
static BilerpTable g_bilX, g_bilY;

static const BilerpTable* getBilerp(BilerpTable& t, int dst, int src) {
    if (t.dst != dst || t.src != src) {
        t.lo.resize(dst); t.hi.resize(dst); t.w.resize(dst);
        float scale = (float)src / (float)dst;
        for (int i = 0; i < dst; i++) {
            float g = (i + 0.5f) * scale - 0.5f;
            if (g < 0.0f) g = 0.0f;
            if (g > (float)(src - 1)) g = (float)(src - 1);
            int lo = (int)g;
            int hi = lo + 1 < src ? lo + 1 : lo;
            int w = (int)((g - lo) * 256.0f + 0.5f);
            if (w > 255) w = 255;
            t.lo[i] = lo; t.hi[i] = hi; t.w[i] = w;
        }
        t.dst = dst; t.src = src;
    }
    return &t;
}

// 2-tap per-channel blend with 8-bit weight wb (0..255); alpha kept from a.
__forceinline static uint32_t bilMix(uint32_t a, uint32_t b, int wb) {
    const uint32_t wa = 256u - (uint32_t)wb;
    uint32_t r = ((a & 0xFFu) * wa + (b & 0xFFu) * (uint32_t)wb + 128u) >> 8;
    r |= ((((a >> 8) & 0xFFu) * wa + ((b >> 8) & 0xFFu) * (uint32_t)wb + 128u) >> 8) << 8;
    r |= ((((a >> 16) & 0xFFu) * wa + ((b >> 16) & 0xFFu) * (uint32_t)wb + 128u) >> 8) << 16;
    r |= a & 0xFF000000u;
    return r;
}

static void meshPathBlitToDIBBilinear(uint32_t* dst, int dstW, int dstH) {
    const uint32_t* src = g_meshPathPixels;
    const int rw = g_meshPathW, rh = g_meshPathH;
    if (!src || rw <= 0 || rh <= 0) return;
    const BilerpTable* tx = getBilerp(g_bilX, dstW, rw);
    const BilerpTable* ty = getBilerp(g_bilY, dstH, rh);
    for (int y = 0; y < dstH; y++) {
        const int y0 = ty->lo[y], y1 = ty->hi[y], wy = ty->w[y];
        const uint32_t* r0 = src + (size_t)y0 * rw;
        const uint32_t* r1 = src + (size_t)y1 * rw;
        uint32_t* drow = dst + (size_t)y * dstW;
        for (int x = 0; x < dstW; x++) {
            const int x0 = tx->lo[x], x1 = tx->hi[x], wx = tx->w[x];
            uint32_t top = bilMix(r0[x0], r0[x1], wx);
            uint32_t bot = bilMix(r1[x0], r1[x1], wx);
            drow[x] = bilMix(top, bot, wy);
        }
    }
}

static void meshPathBlitToDIB(uint32_t* dst, int dstW, int dstH) {
    const uint32_t* src = g_meshPathPixels;
    int rw = g_meshPathW, rh = g_meshPathH;
    if (!src || rw <= 0 || rh <= 0) return;
    LARGE_INTEGER tBlit0, tBlit1;
    if (g_dynProfileOn || frameProfileEnabled()) QueryPerformanceCounter(&tBlit0);
    if (meshBlitBilinear()) {
        meshPathBlitToDIBBilinear(dst, dstW, dstH);
        if (g_dynProfileOn || frameProfileEnabled()) {
            QueryPerformanceCounter(&tBlit1);
            if (frameProfileEnabled()) g_frameProfile.blitMs += qpcMs(tBlit0, tBlit1);
            if (g_dynProfileOn) g_dynBlitMs += qpcMs(tBlit0, tBlit1);
        }
        return;
    }
    const int* colX = getScaleMap(g_scaleX, dstW, rw);
    const int* colY = getScaleMap(g_scaleY, dstH, rh);
    for (int y = 0; y < dstH; y++) {
        const uint32_t* srow = src + (size_t)colY[y] * rw;
        uint32_t* drow = dst + (size_t)y * dstW;
        for (int x = 0; x < dstW; x++) {
            drow[x] = srow[colX[x]];
        }
    }
    if (g_dynProfileOn || frameProfileEnabled()) {
        QueryPerformanceCounter(&tBlit1);
        if (frameProfileEnabled()) g_frameProfile.blitMs += qpcMs(tBlit0, tBlit1);
        if (g_dynProfileOn) g_dynBlitMs += qpcMs(tBlit0, tBlit1);
    }
}

static Vec3 project(Vec3 v, int width, int height) {
    float fov = 1.2f, aspect = (float)width / height;
    float z = v.z;
    if (z < 0.1f) z = 0.1f;
    return { v.x * fov / z * aspect + width / 2.0f, v.y * fov / z + height / 2.0f, z };
}

// --- SDF Primitives ---
static const int SDF_MAX_ITER = 40;
static const float SDF_EPSILON = 0.003f;
static const float SHADOW_EPS = 0.01f;
static const float SHADOW_MAX = 3.0f;
static const float SHADOW_K = 8.0f;

// Single source of truth for all SDF primitive formulas:
//   xraphics/renderer/opencl/kernels/sd_primitives.cl
// written in portable scalar C and shared verbatim with the OpenCL backend
// (embedded via SDFPrimitivesSource.h). The macros below map the OpenCL-style
// math names to their float C++ versions while this file is included.
#define fmax fmaxf
#define fmin fminf
#define fabs fabsf
#define sqrt sqrtf
#define cos cosf
#define sin sinf
#include "rendercore/renderer/opencl/kernels/sd_primitives.cl"
#undef fmax
#undef fmin
#undef fabs
#undef sqrt
#undef cos
#undef sin

__forceinline static float sdSphere(Vec3 p, float r) { return sdSphereP(p.x, p.y, p.z, r); }

__forceinline static float sdCapsule(Vec3 p, Vec3 a, Vec3 b, float r) {
    return sdCapsuleP(p.x, p.y, p.z, a.x, a.y, a.z, b.x, b.y, b.z, r);
}

// Box SDF: centered at origin with half-extents (bx, by, bz)
__forceinline static float sdBox(Vec3 p, Vec3 b) {
    return sdBoxP(p.x, p.y, p.z, b.x, b.y, b.z);
}

// Plane SDF: y = 0 plane (infinite), normal pointing +Y
static float sdPlane(Vec3 p) {
    return sdPlaneP(p.y);
}

// Vertical cylinder along Y axis, half-height h, radius r
// Returns exact SDF: positive outside, negative inside (depth = min distance to surface)
static float sdCylinder(Vec3 p, float r, float h) {
    return sdCylinderP(p.x, p.y, p.z, r, h);
}

// Cone SDF: base at y=0 with radius r, apex at y=h (finite, capped cone)
// Uses exact SDF for the 2D triangle cross-section revolved around Y axis
static float sdCone(Vec3 p, float r, float h) {
    return sdConeP(p.x, p.y, p.z, r, h);
}

// Torus SDF: around Y axis, major radius R, minor radius r
static float sdTorus(Vec3 p, float R, float r) {
    return sdTorusP(p.x, p.y, p.z, R, r);
}

// Generic primitive SDF dispatcher: sceneType 2-9
// 2=box, 3=sphere, 4=plane, 5=cylinder, 6=capsule, 7=cone, 8=torus, 9=mesh(box wireframe)
// (constant sizes / tilt live in the shared sdPrimitiveScene in sd_primitives.cl)
__forceinline static float sdPrimitive(int sceneType, Vec3 p) {
    return sdPrimitiveScene(sceneType, p.x, p.y, p.z);
}

// --- Mushroom SDF Scene ---
static float sdMushroom(Vec3 p) {
    // Cap: flattened sphere
    float dCap = sdSphere({p.x, p.y / 0.45f - 0.2f / 0.45f, p.z}, 1.0f) * 0.45f;
    // Stem: capsule
    float dStem = sdCapsule(p, {0.0f, -0.8f, 0.0f}, {0.0f, 0.0f, 0.0f}, 0.3f);
    return fminf(dCap, dStem);
}

// Tetrahedron normal: 4 SDF evaluations instead of 6
static Vec3 calcNormal(Vec3 p) {
    const float h = 0.003f;
    Vec3 n;
    float d0 = sdMushroom({p.x+h, p.y-h, p.z-h});
    float d1 = sdMushroom({p.x-h, p.y+h, p.z-h});
    float d2 = sdMushroom({p.x-h, p.y-h, p.z+h});
    float d3 = sdMushroom({p.x+h, p.y+h, p.z+h});
    n.x = d0 + d1 - d2 - d3;
    n.y = -d0 + d1 - d2 + d3;
    n.z = -d0 + d1 + d2 - d3;
    float invLen = fastInvSqrt(n.x*n.x + n.y*n.y + n.z*n.z);
    n.x *= invLen; n.y *= invLen; n.z *= invLen;
    return n;
}

// Simplified AO: 2 samples instead of 3
static float calcAO(Vec3 p, Vec3 n) {
    float d1 = sdMushroom(vec3_add(p, vec3_scale(n, 0.02f)));
    float d2 = sdMushroom(vec3_add(p, vec3_scale(n, 0.08f)));
    return fmaxf(0.0f, 1.0f - (0.02f - d1 + (0.08f - d2) * 0.5f) * 1.5f);
}

// Simplified shadow: fewer iterations
static float calcShadow(Vec3 p, Vec3 lightDir) {
    float t = SHADOW_EPS;
    float shadow = 1.0f;
    for (int i = 0; i < 8; i++) {
        float d = sdMushroom(vec3_add(p, vec3_scale(lightDir, t)));
        if (d < 0.001f) return 0.0f;
        shadow = fminf(shadow, SHADOW_K * d / t);
        t += d * 0.8f;
        if (t > SHADOW_MAX) break;
    }
    return fmaxf(0.0f, shadow);
}

static uint32_t mushroomColor(Vec3 p, Vec3 n, float ao, float shadow) {
    float capMask = 0.5f + 0.5f * tanhf(p.y * 5.0f);
    float stemMix = 1.0f - capMask;
    float r = 0.9f * capMask + 0.85f * stemMix;
    float g = 0.4f * capMask + 0.80f * stemMix;
    float b = 0.3f * capMask + 0.70f * stemMix;

    Vec3 lightDir = vec3_norm({0.5f, 0.8f, 0.3f});
    float diffuse = fmaxf(0.0f, vec3_dot(n, lightDir)) * 0.7f + 0.3f;
    float lighting = 0.15f + diffuse * ao * shadow;
    r *= lighting; g *= lighting; b *= lighting;

    int ir = (int)(fminf(1.0f, r) * 255);
    int ig = (int)(fminf(1.0f, g) * 255);
    int ib = (int)(fminf(1.0f, b) * 255);
    return (0xFFu << 24) | (ir << 16) | (ig << 8) | ib;
}

// --- Mushroom Tile Rendering (multi-threaded via std::thread) ---
static const int TILE_SIZE_3D = 8;

struct MushroomTileArgs {
    uint32_t* pixels;
    int width, height;
    Mat4 rot;
    int tile_start, tile_end, tiles_x;
};

static void renderMushroomTile(uint32_t* pixels, int width, int height, Mat4 rot,
                                int tile_x, int tile_y) {
    int start_x = tile_x * TILE_SIZE_3D;
    int start_y = tile_y * TILE_SIZE_3D;
    int end_x = start_x + TILE_SIZE_3D;
    int end_y = start_y + TILE_SIZE_3D;
    if (end_x > width) end_x = width;
    if (end_y > height) end_y = height;

    float aspect = (float)width / height;
    float fov = 0.5f;
    Vec3 cam_pos = {0.0f, 0.0f, 4.0f};
    Vec3 lightDir = vec3_norm({0.5f, 0.8f, 0.3f});
    float invWidth = 1.0f / width;
    float invHeight = 1.0f / height;

    for (int y = start_y; y < end_y; y++) {
        for (int x = start_x; x < end_x; x++) {
            float ndc_x = (2.0f * x * invWidth - 1.0f) * aspect * fov;
            float ndc_y = (1.0f - 2.0f * y * invHeight) * fov;
            Vec3 ray_dir = {ndc_x, ndc_y, -1.0f};
            ray_dir = vec3_norm(ray_dir);

            float t = 0.0f;
            bool hit = false;
            for (int i = 0; i < SDF_MAX_ITER; i++) {
                Vec3 p = vec3_add(cam_pos, vec3_scale(ray_dir, t));
                Vec3 rotated_p = mat4_mul_vec3(rot, p);
                float d = sdMushroom(rotated_p);
                if (d < SDF_EPSILON) { hit = true; break; }
                t += d * 0.5f;
                if (t > 12.0f) break;
            }

            uint32_t color = 0xFF1a1a2e;
            if (hit) {
                Vec3 hit_pos = vec3_add(cam_pos, vec3_scale(ray_dir, t));
                Vec3 rotated_hit = mat4_mul_vec3(rot, hit_pos);
                Vec3 n = calcNormal(rotated_hit);
                float ao = calcAO(rotated_hit, n);
                float shadow = calcShadow(rotated_hit, lightDir);
                color = mushroomColor(rotated_hit, n, ao, shadow);
            }
            pixels[y * width + x] = color;
        }
    }
}

static void mushroomTileWorker(MushroomTileArgs* args) {
    for (int idx = args->tile_start; idx < args->tile_end; idx++) {
        int tile_x = idx % args->tiles_x;
        int tile_y = idx / args->tiles_x;
        renderMushroomTile(args->pixels, args->width, args->height, args->rot,
                           tile_x, tile_y);
    }
}

static void renderMushroomFrame(uint32_t* pixels, int width, int height, float time) {
    // Dynamic resolution cap - reduced for performance
    int max_w = 320, max_h = 240;
    float aspect = (float)width / height;
    int rw, rh;
    if (aspect > 1.0f) {
        rw = max_w;
        rh = (int)(rw / aspect);
        if (rh > max_h) { rh = max_h; rw = (int)(rh * aspect); }
    } else {
        rh = max_h;
        rw = (int)(rh * aspect);
        if (rw > max_w) { rw = max_w; rh = (int)(rw / aspect); }
    }
    if (rw < 1) rw = 1;
    if (rh < 1) rh = 1;

    g_renderBuffer.resize(rw * rh);

    float angle = time * 0.3f;
    Mat4 rot = mat4_rotate_y(angle);

    int tiles_x = (rw + TILE_SIZE_3D - 1) / TILE_SIZE_3D;
    int tiles_y = (rh + TILE_SIZE_3D - 1) / TILE_SIZE_3D;
    int total_tiles = tiles_x * tiles_y;

    unsigned int num_threads = std::thread::hardware_concurrency();
    if (num_threads < 1) num_threads = 1;
    if ((int)num_threads > total_tiles) num_threads = total_tiles;

    std::vector<std::thread> threads;
    std::vector<MushroomTileArgs> args(num_threads);

    int tiles_per_thread = total_tiles / num_threads;
    int remainder = total_tiles % num_threads;
    int start_idx = 0;
    for (unsigned int i = 0; i < num_threads; i++) {
        int count = tiles_per_thread + (i < (unsigned int)remainder ? 1 : 0);
        args[i].pixels = g_renderBuffer.data();
        args[i].width = rw;
        args[i].height = rh;
        args[i].rot = rot;
        args[i].tile_start = start_idx;
        args[i].tile_end = start_idx + count;
        args[i].tiles_x = tiles_x;
        start_idx += count;
        threads.emplace_back(mushroomTileWorker, &args[i]);
    }
    for (auto& t : threads) t.join();

    // Scale to target resolution
    float scale_x = (float)rw / width;
    float scale_y = (float)rh / height;
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            int src_x = (int)(x * scale_x);
            int src_y = (int)(y * scale_y);
            if (src_x >= rw) src_x = rw - 1;
            if (src_y >= rh) src_y = rh - 1;
            pixels[y * width + x] = g_renderBuffer[src_y * rw + src_x];
        }
    }
}

// --- Primitive Tile Rendering (multi-threaded, generic SDF ray marching) ---
struct PrimitiveTileArgs {
    uint32_t* pixels;
    int width, height;
    Mat4 rot;
    Mat4 rotInverse;  // Precomputed inverse rotation for faster per-pixel transform
    int sceneType;
    uint32_t baseColor;
    int tile_start, tile_end, tiles_x;
};

static void renderPrimitiveTile(uint32_t* pixels, int width, int height, Mat4 rot,
                                 int sceneType, uint32_t baseColor,
                                 int tile_x, int tile_y) {
    int start_x = tile_x * TILE_SIZE_3D;
    int start_y = tile_y * TILE_SIZE_3D;
    int end_x = start_x + TILE_SIZE_3D;
    int end_y = start_y + TILE_SIZE_3D;
    if (end_x > width) end_x = width;
    if (end_y > height) end_y = height;

    float aspect = (float)width / height;
    float fov = 0.5f;
    Vec3 cam_pos = {0.0f, 0.0f, 4.0f};
    float camYaw = 0.0f, camPitch = 0.0f;
    bool useUserCamera = false;
    if (g_camera.active) {
        cam_pos = { g_camera.posX, g_camera.posY, g_camera.posZ };
        camYaw = g_camera.yaw * 3.14159265f / 180.0f;
        camPitch = g_camera.pitch * 3.14159265f / 180.0f;
        fov = g_camera.fov * 0.5f / 75.0f;  // scale fov
        useUserCamera = true;
    }

    // Precompute camera rotation trig values once per tile
    float cy = cosf(camYaw), sy = sinf(camYaw);
    float cp = cosf(camPitch), sp = sinf(camPitch);

    // Decode base color (ARGB) into normalized RGB
    float baseR = ((baseColor >> 16) & 0xFF) / 255.0f;
    float baseG = ((baseColor >> 8) & 0xFF) / 255.0f;
    float baseB = (baseColor & 0xFF) / 255.0f;
    if (baseR < 0.05f && baseG < 0.05f && baseB < 0.05f) {
        baseR = baseG = baseB = 0.7f;
    }

    Vec3 lightDir = vec3_norm({0.5f, 0.8f, 0.3f});
    float invWidth = 1.0f / width;
    float invHeight = 1.0f / height;

    for (int y = start_y; y < end_y; y++) {
        for (int x = start_x; x < end_x; x++) {
            float ndc_x = (2.0f * x * invWidth - 1.0f) * aspect * fov;
            float ndc_y = (1.0f - 2.0f * y * invHeight) * fov;
            Vec3 ray_dir = {ndc_x, ndc_y, -1.0f};
            if (useUserCamera) {
                float yawed_x = ray_dir.x * cy - ray_dir.z * sy;
                float yawed_z = ray_dir.x * sy + ray_dir.z * cy;
                ray_dir.x = yawed_x;
                ray_dir.y = ray_dir.y * cp - yawed_z * sp;
                ray_dir.z = ray_dir.y * sp + yawed_z * cp;
            }
            ray_dir = vec3_norm(ray_dir);

            float t = 0.0f;
            bool hit = false;
            for (int i = 0; i < SDF_MAX_ITER; i++) {
                Vec3 p = vec3_add(cam_pos, vec3_scale(ray_dir, t));
                Vec3 rotated_p = mat4_mul_vec3(rot, p);
                float d = sdPrimitive(sceneType, rotated_p);
                if (d < SDF_EPSILON) { hit = true; break; }
                t += d * 0.5f;
                if (t > 12.0f) break;
            }

            uint32_t color = 0xFF1a1a2e;
            if (hit) {
                Vec3 hit_pos = vec3_add(cam_pos, vec3_scale(ray_dir, t));
                Vec3 rotated_hit = mat4_mul_vec3(rot, hit_pos);
                // Tetrahedron normal: 4 SDF calls instead of 6
                float h = 0.003f;
                float d0 = sdPrimitive(sceneType, {rotated_hit.x+h, rotated_hit.y-h, rotated_hit.z-h});
                float d1 = sdPrimitive(sceneType, {rotated_hit.x-h, rotated_hit.y+h, rotated_hit.z-h});
                float d2 = sdPrimitive(sceneType, {rotated_hit.x-h, rotated_hit.y-h, rotated_hit.z+h});
                float d3 = sdPrimitive(sceneType, {rotated_hit.x+h, rotated_hit.y+h, rotated_hit.z+h});
                Vec3 n;
                n.x = d0 + d1 - d2 - d3;
                n.y = -d0 + d1 - d2 + d3;
                n.z = -d0 + d1 + d2 - d3;
                float invLen = fastInvSqrt(n.x*n.x + n.y*n.y + n.z*n.z);
                n.x *= invLen; n.y *= invLen; n.z *= invLen;

                float diffuse = fmaxf(0.0f, vec3_dot(n, lightDir));
                float lighting = 0.2f + diffuse * 0.8f;

                float rim = 1.0f - fmaxf(0.0f, -n.z);
                rim = rim * rim;

                float r = baseR * lighting + rim * 0.15f;
                float g = baseG * lighting + rim * 0.15f;
                float b = baseB * lighting + rim * 0.15f;

                int ir = (int)(fminf(1.0f, r) * 255);
                int ig = (int)(fminf(1.0f, g) * 255);
                int ib = (int)(fminf(1.0f, b) * 255);
                color = (0xFFu << 24) | (ir << 16) | (ig << 8) | ib;
            }
            pixels[y * width + x] = color;
        }
    }
}

static void primitiveTileWorker(PrimitiveTileArgs* args) {
    for (int idx = args->tile_start; idx < args->tile_end; idx++) {
        int tile_x = idx % args->tiles_x;
        int tile_y = idx / args->tiles_x;
        renderPrimitiveTile(args->pixels, args->width, args->height, args->rot,
                            args->sceneType, args->baseColor, tile_x, tile_y);
    }
}

// Generic primitive frame renderer: renders the SDF primitive specified by sceneType
// sceneType 2=box, 3=sphere, 4=plane, 5=cylinder, 6=capsule, 7=cone, 8=torus, 9=mesh
static void renderPrimitiveFrame(uint32_t* pixels, int width, int height, float time,
                                  int sceneType, uint32_t baseColor, float rotation) {
    // Dynamic resolution cap - reduced for performance
    int max_w = 320, max_h = 240;
    float aspect = (float)width / height;
    int rw, rh;
    if (aspect > 1.0f) {
        rw = max_w;
        rh = (int)(rw / aspect);
        if (rh > max_h) { rh = max_h; rw = (int)(rh * aspect); }
    } else {
        rh = max_h;
        rw = (int)(rh * aspect);
        if (rw > max_w) { rw = max_w; rh = (int)(rw / aspect); }
    }
    if (rw < 1) rw = 1;
    if (rh < 1) rh = 1;

    g_renderBuffer.resize(rw * rh);

    // Rotation is now a user-controlled parameter (radians), not auto-rotated by time
    Mat4 rot = mat4_rotate_y(rotation);

    int tiles_x = (rw + TILE_SIZE_3D - 1) / TILE_SIZE_3D;
    int tiles_y = (rh + TILE_SIZE_3D - 1) / TILE_SIZE_3D;
    int total_tiles = tiles_x * tiles_y;

    unsigned int num_threads = std::thread::hardware_concurrency();
    if (num_threads < 1) num_threads = 1;
    if ((int)num_threads > total_tiles) num_threads = total_tiles;

    std::vector<std::thread> threads;
    std::vector<PrimitiveTileArgs> args(num_threads);

    int tiles_per_thread = total_tiles / num_threads;
    int remainder = total_tiles % num_threads;
    int start_idx = 0;
    for (unsigned int i = 0; i < num_threads; i++) {
        int count = tiles_per_thread + (i < (unsigned int)remainder ? 1 : 0);
        args[i].pixels = g_renderBuffer.data();
        args[i].width = rw;
        args[i].height = rh;
        args[i].rot = rot;
        args[i].sceneType = sceneType;
        args[i].baseColor = baseColor;
        args[i].tile_start = start_idx;
        args[i].tile_end = start_idx + count;
        args[i].tiles_x = tiles_x;
        start_idx += count;
        threads.emplace_back(primitiveTileWorker, &args[i]);
    }
    for (auto& t : threads) t.join();

    // Scale to target resolution
    float scale_x = (float)rw / width;
    float scale_y = (float)rh / height;
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            int src_x = (int)(x * scale_x);
            int src_y = (int)(y * scale_y);
            if (src_x >= rw) src_x = rw - 1;
            if (src_y >= rh) src_y = rh - 1;
            pixels[y * width + x] = g_renderBuffer[src_y * rw + src_x];
        }
    }
}

// Multi-object scene SDF: evaluates all objects, union via smooth blend
struct SceneObjectSDF {
    int sceneType;
    float px, py, pz;
    float sx, sy, sz;
    uint32_t color;
    float rotation;
    float boundRadius;
    // Precomputed per-object constants (eliminates trig/div per SDF call)
    float cosRot, sinRot;
    float invSx, invSy, invSz;
    float scaleMin;
};

__forceinline static float sdSceneMulti(const SceneObjectSDF* objs, int count, Vec3 p) {
    if (count == 0) return 1000.0f;
    float d = 1000.0f;
    for (int i = 0; i < count; i++) {
        float dx = p.x - objs[i].px, dy = p.y - objs[i].py, dz = p.z - objs[i].pz;
        float distSq = dx*dx + dy*dy + dz*dz;
        float br = objs[i].boundRadius + d;
        if (distSq > br * br) continue;

        float opx = dx, opy = dy, opz = dz;
        if (objs[i].cosRot != 1.0f) {
            float rx = opx * objs[i].cosRot - opz * objs[i].sinRot;
            float rz = opx * objs[i].sinRot + opz * objs[i].cosRot;
            opx = rx; opz = rz;
        }
        Vec3 sp = { opx * objs[i].invSx, opy * objs[i].invSy, opz * objs[i].invSz };
        float dObj = sdPrimitive(objs[i].sceneType, sp) * objs[i].scaleMin;
        d = opSmoothUnion(d, dObj, 0.15f);
    }
    return d;
}

// Standard-camera CPU march used as the P6 mesh selftest reference. The camera
// matches BuildMeshCamera cameraMode=1 (mat4_look_at + mat4_perspective), NOT
// the legacy renderPrimitiveTile quirk camera, so it agrees with the mesh
// rasterization. The object list is frustum-culled the same way
// renderMultiPrimitiveFrame builds its SceneObjectSDF array.
static void meshPathSelfTestMarch(const Frustum& frustum, const Vec3& camPos,
                                  const Vec3& forward, float fovDeg, float aspect,
                                  int rw, int rh,
                                  const std::vector<XRSceneObject>& objects,
                                  std::vector<uint32_t>& out) {
    std::vector<SceneObjectSDF> sdfObjs;
    sdfObjs.reserve(objects.size());
    for (size_t i = 0; i < objects.size(); i++) {
        const XRSceneObject& o = objects[i];
        Vec3 op = {o.posX, o.posY, o.posZ};
        float br = fmaxf(o.sizeX, fmaxf(o.sizeY, o.sizeZ)) * 1.2f;
        if (!frustum.isSphereVisible(op, br)) continue;
        SceneObjectSDF s;
        s.sceneType = o.sceneType;
        s.px = o.posX; s.py = o.posY; s.pz = o.posZ;
        s.sx = o.sizeX; s.sy = o.sizeY; s.sz = o.sizeZ;
        s.color = o.color;
        s.rotation = o.rotation;
        s.boundRadius = br;
        float rad = o.rotation * 3.14159265f / 180.0f;
        s.cosRot = cosf(rad); s.sinRot = sinf(rad);
        s.invSx = 1.0f / fmaxf(s.sx, 0.001f);
        s.invSy = 1.0f / fmaxf(s.sy, 0.001f);
        s.invSz = 1.0f / fmaxf(s.sz, 0.001f);
        s.scaleMin = fminf(fminf(s.sx, s.sy), s.sz);
        sdfObjs.push_back(s);
    }

    const Vec3 up = {0.0f, 1.0f, 0.0f};
    Vec3 svec = vec3_norm(vec3_cross(forward, up));
    Vec3 uvec = vec3_cross(svec, forward);
    float tanHalf = tanf(fovDeg * 3.14159265f / 360.0f);
    float invW = 1.0f / rw, invH = 1.0f / rh;
    const int objCount = (int)sdfObjs.size();
    for (int y = 0; y < rh; y++) {
        for (int x = 0; x < rw; x++) {
            float ndc_x = (2.0f * (x + 0.5f) * invW - 1.0f) * aspect * tanHalf;
            float ndc_y = (1.0f - 2.0f * (y + 0.5f) * invH) * tanHalf;
            Vec3 rd = vec3_norm(vec3_add(vec3_add(vec3_scale(svec, ndc_x),
                                                  vec3_scale(uvec, ndc_y)),
                                         forward));
            float t = 0.0f;
            bool hit = false;
            for (int i = 0; i < 64; i++) {
                Vec3 p = vec3_add(camPos, vec3_scale(rd, t));
                float d = sdSceneMulti(sdfObjs.data(), objCount, p);
                if (d < 0.003f) { hit = true; break; }
                t += d * 0.65f;
                if (t > 20.0f) break;
            }
            if (hit) out[(size_t)y * rw + x] = 0xFFAAAAAA;
            else out[(size_t)y * rw + x] = meshPathSkyColor(rd);
        }
    }
}

// AO: 4-tap hemisphere ambient occlusion using single-object SDF
__forceinline static float calcAO(Vec3 p, Vec3 n, const SceneObjectSDF& obj) {
    float occ = 0.0f;
    float sca = 1.0f;
    for (int i = 0; i < 4; i++) {
        float h = 0.01f + 0.12f * (float)i;
        auto singleSDF = [&](float qx, float qy, float qz) -> float {
            float opx = qx - obj.px, opy = qy - obj.py, opz = qz - obj.pz;
            if (obj.cosRot != 1.0f) {
                float rx = opx * obj.cosRot - opz * obj.sinRot;
                float rz = opx * obj.sinRot + opz * obj.cosRot;
                opx = rx; opz = rz;
            }
            return sdPrimitive(obj.sceneType, {opx * obj.invSx, opy * obj.invSy, opz * obj.invSz});
        };
        float d = singleSDF(p.x + n.x*h, p.y + n.y*h, p.z + n.z*h);
        occ += (h - d) * sca;
        sca *= 0.95f;
    }
    return 1.0f - fmaxf(0.0f, fminf(1.0f, 3.0f * occ));
}

// Soft shadow: march toward light using single-object SDF
__forceinline static float calcSoftShadow(Vec3 ro, Vec3 rd, const SceneObjectSDF& obj, float mint, float maxt, float k) {
    float res = 1.0f;
    float t = mint;
    for (int i = 0; i < 12; i++) {
        Vec3 p = vec3_add(ro, vec3_scale(rd, t));
        float opx = p.x - obj.px, opy = p.y - obj.py, opz = p.z - obj.pz;
        if (obj.cosRot != 1.0f) {
            float rx = opx * obj.cosRot - opz * obj.sinRot;
            float rz = opx * obj.sinRot + opz * obj.cosRot;
            opx = rx; opz = rz;
        }
        float d = sdPrimitive(obj.sceneType, {opx * obj.invSx, opy * obj.invSy, opz * obj.invSz});
        if (d < 0.001f) return 0.0f;
        res = fminf(res, k * d / t);
        t += fmaxf(d, 0.01f);
        if (t > maxt) break;
    }
    return fmaxf(res, 0.0f);
}

// Scene-level AABB for early ray rejection
struct SceneAABB {
    float minX, minY, minZ;
    float maxX, maxY, maxZ;
    void reset() { minX = minY = minZ = 1e30f; maxX = maxY = maxZ = -1e30f; }
    void include(float x, float y, float z, float r) {
        if (x - r < minX) minX = x - r; if (y - r < minY) minY = y - r; if (z - r < minZ) minZ = z - r;
        if (x + r > maxX) maxX = x + r; if (y + r > maxY) maxY = y + r; if (z + r > maxZ) maxZ = z + r;
    }
};

__forceinline static bool rayMissesAABB(Vec3 ro, Vec3 rd, const SceneAABB& box) {
    float tmin = -1e30f, tmax = 1e30f;
    if (rd.x != 0.0f) { float t1 = (box.minX - ro.x) / rd.x; float t2 = (box.maxX - ro.x) / rd.x; if (t1 > t2) { float tmp = t1; t1 = t2; t2 = tmp; } tmin = t1 > tmin ? t1 : tmin; tmax = t2 < tmax ? t2 : tmax; }
    if (rd.y != 0.0f) { float t1 = (box.minY - ro.y) / rd.y; float t2 = (box.maxY - ro.y) / rd.y; if (t1 > t2) { float tmp = t1; t1 = t2; t2 = tmp; } tmin = t1 > tmin ? t1 : tmin; tmax = t2 < tmax ? t2 : tmax; }
    if (rd.z != 0.0f) { float t1 = (box.minZ - ro.z) / rd.z; float t2 = (box.maxZ - ro.z) / rd.z; if (t1 > t2) { float tmp = t1; t1 = t2; t2 = tmp; } tmin = t1 > tmin ? t1 : tmin; tmax = t2 < tmax ? t2 : tmax; }
    return tmax < 0.0f || tmin > tmax;
}

// Multi-object scene tile renderer
static void renderMultiPrimitiveTile(uint32_t* pixels, int width, int height,
                                     const SceneObjectSDF* objs, int objCount,
                                     Mat4 rot, int tile_x, int tile_y,
                                     XRProfiler* prof, const SceneAABB& sceneBox) {
    int start_x = tile_x * TILE_SIZE_3D;
    int start_y = tile_y * TILE_SIZE_3D;
    int end_x = start_x + TILE_SIZE_3D;
    int end_y = start_y + TILE_SIZE_3D;
    if (end_x > width) end_x = width;
    if (end_y > height) end_y = height;

    float aspect = (float)width / height;
    float fov = 0.5f;
    Vec3 cam_pos = {0.0f, 0.0f, 4.0f};
    float camYaw = 0.0f, camPitch = 0.0f;
    if (g_camera.active) {
        cam_pos = { g_camera.posX, g_camera.posY, g_camera.posZ };
        camYaw = g_camera.yaw * 3.14159265f / 180.0f;
        camPitch = g_camera.pitch * 3.14159265f / 180.0f;
        fov = g_camera.fov * 0.5f / 75.0f;
    }
    float cy = cosf(camYaw), sy = sinf(camYaw);
    float cp = cosf(camPitch), sp = sinf(camPitch);

    Vec3 lightDir = vec3_norm({0.5f, 0.8f, 0.3f});
    float invWidth = 1.0f / width;
    float invHeight = 1.0f / height;

    long long localSteps = 0, localMaxSteps = 0, localSDFCalls = 0;
    long long localNormalSDFs = 0, localClosestSearches = 0, localHits = 0;
    long long localRays = 0;

    for (int y = start_y; y < end_y; y++) {
        for (int x = start_x; x < end_x; x++) {
            float ndc_x = (2.0f * x * invWidth - 1.0f) * aspect * fov;
            float ndc_y = (1.0f - 2.0f * y * invHeight) * fov;
            Vec3 ray_dir = {ndc_x, ndc_y, -1.0f};
            if (g_camera.active) {
                float yawed_x = ray_dir.x * cy - ray_dir.z * sy;
                float yawed_z = ray_dir.x * sy + ray_dir.z * cy;
                ray_dir.x = yawed_x;
                ray_dir.y = ray_dir.y * cp - yawed_z * sp;
                ray_dir.z = ray_dir.y * sp + yawed_z * cp;
            }
            ray_dir = vec3_norm(ray_dir);

            // Opt1: Early ray rejection — skip rays that miss scene AABB
            localRays++;
            if (objCount == 0 || rayMissesAABB(cam_pos, ray_dir, sceneBox)) {
                pixels[y * width + x] = 0xFF1a1a2e;
                continue;
            }

            float t = 0.0f;
            bool hit = false;
            int steps = 0;
            for (int i = 0; i < SDF_MAX_ITER; i++) {
                Vec3 p = vec3_add(cam_pos, vec3_scale(ray_dir, t));
                float d = sdSceneMulti(objs, objCount, p);
                localSDFCalls++;
                steps++;
                if (d < SDF_EPSILON) { hit = true; break; }
                t += d * 0.65f;
                if (t > 12.0f) break;
            }
            localSteps += steps;
            if (steps > localMaxSteps) localMaxSteps = steps;

            uint32_t color = 0xFF1a1a2e;
            if (hit) {
                localHits++;
                Vec3 hit_pos = vec3_add(cam_pos, vec3_scale(ray_dir, t));

                // Find closest object (used for color AND normal estimation)
                int closestIdx = 0;
                float closestD = 1000.0f;
                localClosestSearches++;
                for (int i = 0; i < objCount; i++) {
                    float dx = hit_pos.x - objs[i].px, dy = hit_pos.y - objs[i].py, dz = hit_pos.z - objs[i].pz;
                    float opx = dx, opy = dy, opz = dz;
                    if (objs[i].cosRot != 1.0f) {
                        float rx = opx * objs[i].cosRot - opz * objs[i].sinRot;
                        float rz = opx * objs[i].sinRot + opz * objs[i].cosRot;
                        opx = rx; opz = rz;
                    }
                    Vec3 sp2 = { opx * objs[i].invSx, opy * objs[i].invSy, opz * objs[i].invSz };
                    float dObj = sdPrimitive(objs[i].sceneType, sp2);
                    if (dObj < closestD) { closestD = dObj; closestIdx = i; }
                }

                // Normal estimation (4 taps)
                const SceneObjectSDF& obj = objs[closestIdx];
                float h = 0.003f;
                auto singleSDF = [&](float qx, float qy, float qz) -> float {
                    float opx = qx - obj.px, opy = qy - obj.py, opz = qz - obj.pz;
                    if (obj.cosRot != 1.0f) {
                        float rx = opx * obj.cosRot - opz * obj.sinRot;
                        float rz = opx * obj.sinRot + opz * obj.cosRot;
                        opx = rx; opz = rz;
                    }
                    return sdPrimitive(obj.sceneType, {opx * obj.invSx, opy * obj.invSy, opz * obj.invSz});
                };
                localNormalSDFs += 4;
                float n0 = singleSDF(hit_pos.x+h, hit_pos.y-h, hit_pos.z-h);
                float n1 = singleSDF(hit_pos.x-h, hit_pos.y+h, hit_pos.z-h);
                float n2 = singleSDF(hit_pos.x-h, hit_pos.y-h, hit_pos.z+h);
                float n3 = singleSDF(hit_pos.x+h, hit_pos.y+h, hit_pos.z+h);
                Vec3 n;
                n.x = n0 - n1 - n2 + n3;
                n.y = -n0 + n1 - n2 + n3;
                n.z = -n0 - n1 + n2 + n3;
                float invLen = fastInvSqrt(n.x*n.x + n.y*n.y + n.z*n.z);
                n.x *= invLen; n.y *= invLen; n.z *= invLen;

                // Ambient occlusion
                float ao = calcAO(hit_pos, n, obj);

                // Soft shadow toward light
                Vec3 shadowOrigin = vec3_add(hit_pos, vec3_scale(n, 0.02f));
                float shadow = calcSoftShadow(shadowOrigin, lightDir, obj, 0.02f, 8.0f, 8.0f);

                // Blinn-Phong specular
                Vec3 viewDir = vec3_scale(ray_dir, -1.0f);
                Vec3 halfDir = vec3_norm(vec3_add(viewDir, lightDir));
                float spec = fmaxf(0.0f, vec3_dot(n, halfDir));
                spec = spec * spec * spec * spec;  // high shininess

                float diffuse = fmaxf(0.0f, vec3_dot(n, lightDir));
                float lighting = 0.05f + diffuse * 0.95f * shadow;

                float br = ((obj.color >> 16) & 0xFF) / 255.0f;
                float bg = ((obj.color >> 8) & 0xFF) / 255.0f;
                float bb = (obj.color & 0xFF) / 255.0f;
                if (br < 0.05f && bg < 0.05f && bb < 0.05f) { br = bg = bb = 0.7f; }

                // Apply AO + shadow + specular
                float r = br * lighting * ao + spec * 0.35f;
                float g = bg * lighting * ao + spec * 0.35f;
                float b = bb * lighting * ao + spec * 0.35f;

                // Rim light (soft Fresnel)
                float rim = 1.0f - fmaxf(0.0f, vec3_dot(n, viewDir));
                rim = rim * rim * 0.25f;
                r += rim; g += rim; b += rim;

                int ir = (int)(fminf(1.0f, r) * 255);
                int ig = (int)(fminf(1.0f, g) * 255);
                int ib = (int)(fminf(1.0f, b) * 255);
                color = (0xFFu << 24) | (ir << 16) | (ig << 8) | ib;
            } else {
                // Gradient sky background
                float t_sky = 0.5f * (ray_dir.y + 1.0f);
                float sr = (1.0f - t_sky) * 0.10f + t_sky * 0.32f;
                float sg = (1.0f - t_sky) * 0.10f + t_sky * 0.48f;
                float sb = (1.0f - t_sky) * 0.18f + t_sky * 0.68f;
                int ir = (int)(sr * 255);
                int ig = (int)(sg * 255);
                int ib = (int)(sb * 255);
                color = (0xFFu << 24) | (ir << 16) | (ig << 8) | ib;
            }
            pixels[y * width + x] = color;
        }
    }

    // Merge local stats into per-thread profiler
    prof->totalRays += localRays;
    prof->totalSteps += localSteps;
    if (localMaxSteps > prof->maxSteps) prof->maxSteps = localMaxSteps;
    prof->totalSDFCalls += localSDFCalls;
    prof->totalNormalSDFs += localNormalSDFs;
    prof->totalClosestSearches += localClosestSearches;
    prof->totalHits += localHits;
}

// Multi-object scene frame renderer: renders all objects in one scene
struct MultiPrimitiveTileArgs {
    uint32_t* pixels;
    int width, height;
    const SceneObjectSDF* objs;
    int objCount;
    Mat4 rot;
    int tile_start, tile_end, tiles_x;
    XRProfiler* prof; // per-thread profiler
    SceneAABB sceneBox; // scene AABB for early ray rejection
};

static void multiPrimitiveTileWorker(MultiPrimitiveTileArgs* args) {
    for (int idx = args->tile_start; idx < args->tile_end; idx++) {
        int tile_x = idx % args->tiles_x;
        int tile_y = idx / args->tiles_x;
        renderMultiPrimitiveTile(args->pixels, args->width, args->height,
                                 args->objs, args->objCount, args->rot, tile_x, tile_y,
                                 args->prof, args->sceneBox);
    }
}

// ====================== 方案3: persistent march thread pool ======================
// Replaces the per-frame std::thread create/join: a fixed set of worker threads
// is spawned once (first march frame) and reused for every subsequent frame.
// Each dispatch fills one MultiPrimitiveTileArgs per participating worker; the
// frame's args array stays alive until the pool reports the job done, then the
// frame function's local buffers go out of scope. Tile regions are disjoint so
// the result is bit-identical to the old per-frame spawn/join version.
static std::mutex g_marchPoolMutex;
static std::condition_variable g_marchPoolCv;
static std::vector<std::thread> g_marchPool;
static std::vector<bool> g_marchWorkerDone;   // per-worker "already ran this job"
static bool g_marchPoolExit = false;
static bool g_marchPoolStarted = false;

static struct MarchJob {
    MultiPrimitiveTileArgs* args = nullptr;
    int count = 0;
    int done = 0;
} g_marchJobState;
static MarchJob* g_marchJob = nullptr;

static void marchPoolWorker(int myIdx) {
    std::unique_lock<std::mutex> lk(g_marchPoolMutex);
    for (;;) {
        g_marchPoolCv.wait(lk, [myIdx] {
            return g_marchPoolExit ||
                   (g_marchJob && myIdx < g_marchJob->count && !g_marchWorkerDone[myIdx]);
        });
        if (g_marchPoolExit) return;
        MultiPrimitiveTileArgs* myArgs = &g_marchJob->args[myIdx];
        g_marchWorkerDone[myIdx] = true;
        lk.unlock();
        multiPrimitiveTileWorker(myArgs);
        lk.lock();
        if (++g_marchJobState.done == g_marchJobState.count) {
            g_marchJob = nullptr;
            g_marchPoolCv.notify_all();
        }
    }
}

static void marchPoolEnsure(int poolSize) {
    if (g_marchPoolStarted) return;
    g_marchPoolStarted = true;
    g_marchPool.reserve(poolSize);
    g_marchWorkerDone.resize(poolSize, false);
    for (int i = 0; i < poolSize; i++) g_marchPool.emplace_back(marchPoolWorker, i);
    std::atexit([] {
        {
            std::lock_guard<std::mutex> lk(g_marchPoolMutex);
            g_marchPoolExit = true;
        }
        g_marchPoolCv.notify_all();
        for (auto& t : g_marchPool)
            if (t.joinable()) t.join();
    });
}

// Dispatch `count` jobs (<= pool size) and block until all finish.
static void marchPoolDispatch(MultiPrimitiveTileArgs* args, int count) {
    {
        std::lock_guard<std::mutex> lk(g_marchPoolMutex);
        g_marchJobState.args = args;
        g_marchJobState.count = count;
        g_marchJobState.done = 0;
        std::fill(g_marchWorkerDone.begin(), g_marchWorkerDone.end(), false);
        g_marchJob = &g_marchJobState;
    }
    g_marchPoolCv.notify_all();
    std::unique_lock<std::mutex> lk(g_marchPoolMutex);
    g_marchPoolCv.wait(lk, [] { return g_marchJob == nullptr; });
}

// 方案3: scene constant cache for the march path. The derived per-object
// constants (cosRot/sinRot/invS*/scaleMin/boundRadius) depend only on the
// object's static fields; when the materialized object list is unchanged they
// are computed once and reused across frames. The cache key is the exact byte
// content of the (POD) XRSceneObject list, so reuse is only ever performed on
// an identical scene and the marching result is bit-identical.
static std::vector<XRSceneObject> g_constCacheObjects;
static std::vector<SceneObjectSDF> g_constCacheSdf;

static void rebuildSdfObjCache(const std::vector<XRSceneObject>& objects) {
    g_constCacheSdf.clear();
    g_constCacheSdf.reserve(objects.size());
    for (size_t i = 0; i < objects.size(); i++) {
        const XRSceneObject& o = objects[i];
        SceneObjectSDF s;
        s.sceneType = o.sceneType;
        s.px = o.posX; s.py = o.posY; s.pz = o.posZ;
        s.sx = o.sizeX; s.sy = o.sizeY; s.sz = o.sizeZ;
        s.color = o.color;
        s.rotation = o.rotation;
        s.boundRadius = fmaxf(o.sizeX, fmaxf(o.sizeY, o.sizeZ)) * 1.2f;
        float rad = o.rotation * 3.14159265f / 180.0f;
        s.cosRot = cosf(rad); s.sinRot = sinf(rad);
        s.invSx = 1.0f / fmaxf(s.sx, 0.001f);
        s.invSy = 1.0f / fmaxf(s.sy, 0.001f);
        s.invSz = 1.0f / fmaxf(s.sz, 0.001f);
        s.scaleMin = fminf(fminf(s.sx, s.sy), s.sz);
        g_constCacheSdf.push_back(s);
    }
    g_constCacheObjects = objects;
}

static bool sdfObjCacheMatches(const std::vector<XRSceneObject>& objects) {
    if (g_constCacheObjects.size() != objects.size()) return false;
    if (objects.empty()) return true;
    return memcmp(g_constCacheObjects.data(), objects.data(),
                  objects.size() * sizeof(XRSceneObject)) == 0;
}

void renderMultiPrimitiveFrame(uint32_t* pixels, int width, int height,
                                      const std::vector<XRSceneObject>& objects) {
    if (objects.empty()) return;

    LARGE_INTEGER t0, t1, t2, t3;
    QueryPerformanceCounter(&t0);

    int max_w = 240, max_h = 180;
    float aspect = (float)width / height;
    int rw, rh;
    if (aspect > 1.0f) {
        rw = max_w;
        rh = (int)(rw / aspect);
        if (rh > max_h) { rh = max_h; rw = (int)(rh * aspect); }
    } else {
        rh = max_h;
        rw = (int)(rh * aspect);
        if (rw > max_w) { rw = max_w; rh = (int)(rw / aspect); }
    }
    if (rw < 1) rw = 1;
    if (rh < 1) rh = 1;

    g_renderBuffer.resize(rw * rh);

    Mat4 rot = mat4_rotate_y(0.0f);

    // Compute frustum from camera for culling
    Vec3 camPos = {0.0f, 0.0f, 4.0f};
    float camYaw = 0.0f, camPitch = 0.0f, camFov = 60.0f;
    if (g_camera.active) {
        camPos = { g_camera.posX, g_camera.posY, g_camera.posZ };
        camYaw = g_camera.yaw;
        camPitch = g_camera.pitch;
        camFov = g_camera.fov;
    }
    float yawRad = camYaw * 3.14159265f / 180.0f;
    float pitchRad = camPitch * 3.14159265f / 180.0f;
    float cy = cosf(yawRad), sy = sinf(yawRad);
    float cp = cosf(pitchRad), sp = sinf(pitchRad);
    Vec3 forward = { -sy * cp, sp, -cy * cp };
    Vec3 target = vec3_add(camPos, forward);
    Vec3 up = { 0.0f, 1.0f, 0.0f };
    Mat4 view = mat4_look_at(camPos, target, up);
    Mat4 proj = mat4_perspective(camFov * 3.14159265f / 180.0f, aspect, 0.1f, 100.0f);
    Mat4 vp = mat4_mul(proj, view);
    Frustum frustum = Frustum::fromViewProjection(vp);

    QueryPerformanceCounter(&t1);

    // Build SceneObjectSDF array with frustum culling.
    // 方案3: the per-object derived constants (trig, reciprocal scales, bounds)
    // depend only on the object's static fields, so they are recomputed only
    // when the object list actually changes (bit-identical results).
    int objTotal = (int)objects.size();
    if (!sdfObjCacheMatches(objects)) rebuildSdfObjCache(objects);
    std::vector<SceneObjectSDF> sdfObjs;
    sdfObjs.reserve(objects.size());
    for (size_t i = 0; i < objects.size(); i++) {
        const SceneObjectSDF& c = g_constCacheSdf[i];
        Vec3 objPos = { c.px, c.py, c.pz };
        if (!frustum.isSphereVisible(objPos, c.boundRadius)) continue;
        sdfObjs.push_back(c);
    }

    QueryPerformanceCounter(&t2);

    SceneAABB sceneBox;
    sceneBox.reset();
    for (auto& s : sdfObjs) {
        sceneBox.include(s.px, s.py, s.pz, s.boundRadius);
    }

    int tiles_x = (rw + TILE_SIZE_3D - 1) / TILE_SIZE_3D;
    int tiles_y = (rh + TILE_SIZE_3D - 1) / TILE_SIZE_3D;
    int total_tiles = tiles_x * tiles_y;

    unsigned int num_threads = std::thread::hardware_concurrency();
    if (num_threads < 1) num_threads = 1;
    if ((int)num_threads > total_tiles) num_threads = total_tiles;

    // 方案3: persistent worker pool, reused every frame (no per-frame spawn).
    marchPoolEnsure((int)num_threads);
    if ((int)num_threads > (int)g_marchPool.size()) num_threads = (unsigned int)g_marchPool.size();

    std::vector<MultiPrimitiveTileArgs> mArgs(num_threads);
    std::vector<XRProfiler> threadProfs(num_threads);

    int tiles_per_thread = total_tiles / num_threads;
    int remainder = total_tiles % num_threads;
    int start_idx = 0;
    for (unsigned int i = 0; i < num_threads; i++) {
        int count = tiles_per_thread + (i < (unsigned int)remainder ? 1 : 0);
        mArgs[i].pixels = g_renderBuffer.data();
        mArgs[i].width = rw;
        mArgs[i].height = rh;
        mArgs[i].objs = sdfObjs.data();
        mArgs[i].objCount = (int)sdfObjs.size();
        mArgs[i].rot = rot;
        mArgs[i].tile_start = start_idx;
        mArgs[i].tile_end = start_idx + count;
        mArgs[i].tiles_x = tiles_x;
        mArgs[i].prof = &threadProfs[i];
        mArgs[i].sceneBox = sceneBox;
        start_idx += count;
    }
    marchPoolDispatch(mArgs.data(), (int)num_threads);

    QueryPerformanceCounter(&t3);

    // Merge thread profilers into frame profiler
    for (auto& tp : threadProfs) {
        g_frameProfile.totalRays += tp.totalRays;
        g_frameProfile.totalSteps += tp.totalSteps;
        if (tp.maxSteps > g_frameProfile.maxSteps) g_frameProfile.maxSteps = tp.maxSteps;
        g_frameProfile.totalSDFCalls += tp.totalSDFCalls;
        g_frameProfile.totalNormalSDFs += tp.totalNormalSDFs;
        g_frameProfile.totalClosestSearches += tp.totalClosestSearches;
        g_frameProfile.totalHits += tp.totalHits;
    }
    g_frameProfile.objectsTotal += objTotal;
    g_frameProfile.objectsVisible += (int)sdfObjs.size();
    g_frameProfile.frustumCullMs += qpcMs(t0, t1);
    g_frameProfile.sdfBuildMs += qpcMs(t1, t2);
    g_frameProfile.tileRenderMs += qpcMs(t2, t3);
    g_frameProfile.cpuRenderMs += qpcMs(t0, t3);

    // 方案6: same precomputed-integer-map upscale as meshPathBlitToDIB
    // (identical float mapping, pure integer table lookup in the inner loop).
    const int* colX = getScaleMap(g_scaleX, width, rw);
    const int* colY = getScaleMap(g_scaleY, height, rh);
    for (int y = 0; y < height; y++) {
        const uint32_t* srow = g_renderBuffer.data() + (size_t)colY[y] * rw;
        uint32_t* drow = pixels + (size_t)y * width;
        for (int x = 0; x < width; x++) {
            drow[x] = srow[colX[x]];
        }
    }
}

// --- Tree Rendering (3D projection, ported from tree_final_flip.c) ---
static const bool TREE_INVERTED = true;

static void drawCircleFilled3D(uint32_t* pixels, int width, int height,
                                int cx, int cy, int radius,
                                uint8_t r, uint8_t g, uint8_t b) {
    for (int py = cy - radius; py <= cy + radius; py++) {
        for (int px = cx - radius; px <= cx + radius; px++) {
            if (px < 0 || px >= width || py < 0 || py >= height) continue;
            float dx = px - cx, dy = py - cy;
            if (dx*dx + dy*dy <= radius*radius) {
                pixels[py * width + px] = (0xFFu << 24) | (r << 16) | (g << 8) | b;
            }
        }
    }
}

static void drawTree3D(uint32_t* pixels, int width, int height, Mat4 view) {
    float scale = 0.8f;
    float trunk_h = 2.2f * scale;
    Vec3 root, trunk_top;
    float trunk_top_y;

    if (TREE_INVERTED) {
        root = {0, 0.5f, 0};
        trunk_top_y = 0.5f - trunk_h;
    } else {
        root = {0, -0.5f, 0};
        trunk_top_y = -0.5f + trunk_h;
    }
    trunk_top = {0, trunk_top_y, 0};

    Vec3 tb = mat4_mul_vec3(view, root);
    Vec3 tt = mat4_mul_vec3(view, trunk_top);
    Vec3 pb = project(tb, width, height);
    Vec3 pt = project(tt, width, height);

    // Trunk: thick, brown (139, 90, 43)
    float trunk_pixels = 16.0f * scale;
    for (float t = 0; t <= 1.0f; t += 0.01f) {
        float lx = pb.x + (pt.x - pb.x) * t;
        float ly = pb.y + (pt.y - pb.y) * t;
        int ix = (int)lx, iy = (int)ly;
        for (int dy = -(int)trunk_pixels/2; dy <= (int)trunk_pixels/2; dy++) {
            for (int dx = -(int)trunk_pixels/2; dx <= (int)trunk_pixels/2; dx++) {
                int px = ix + dx, py = iy + dy;
                if (px < 0 || px >= width || py < 0 || py >= height) continue;
                if (dx*dx + dy*dy <= (int)(trunk_pixels*trunk_pixels/4)) {
                    pixels[py * width + px] = (0xFFu << 24) | (139 << 16) | (90 << 8) | 43;
                }
            }
        }
    }

    // Crown: small, at trunk top
    float crown_radius = 0.25f * scale;
    float crown_offset = 0.6f * scale;
    Vec3 crown_center;
    if (TREE_INVERTED) {
        crown_center = {0, trunk_top_y - crown_offset, 0};
    } else {
        crown_center = {0, trunk_top_y + crown_offset, 0};
    }

    Vec3 cc = mat4_mul_vec3(view, crown_center);
    Vec3 cp = project(cc, width, height);
    drawCircleFilled3D(pixels, width, height,
                       (int)cp.x, (int)cp.y,
                       (int)(crown_radius * height / 3.0f),
                       30, 180, 30);

    // Sub-spheres
    for (int i = 0; i < 6; i++) {
        float theta = i * 3.14159f * 2.0f / 6.0f;
        float phi = 1.0f + 0.3f * sinf(i * 1.5f);
        Vec3 offset = {
            crown_radius * 0.9f * sinf(theta) * sinf(phi),
            crown_radius * 0.4f * cosf(phi) + crown_radius * 0.3f,
            crown_radius * 0.9f * cosf(theta) * sinf(phi)
        };
        Vec3 sub_center = vec3_add(crown_center, offset);
        if (!TREE_INVERTED && sub_center.y < trunk_top_y + 0.1f)
            sub_center.y = trunk_top_y + 0.1f;
        if (TREE_INVERTED && sub_center.y > trunk_top_y - 0.1f)
            sub_center.y = trunk_top_y - 0.1f;
        Vec3 sc = mat4_mul_vec3(view, sub_center);
        Vec3 sp = project(sc, width, height);
        int radius = (int)(crown_radius * 0.4f * height / 3.0f);
        drawCircleFilled3D(pixels, width, height,
                           (int)sp.x, (int)sp.y, radius,
                           30, (uint8_t)(160 + i * 8), 30);
    }
}

static void renderTreeFrame(uint32_t* pixels, int width, int height, float time) {
    // Clear to dark background
    for (int i = 0; i < width * height; i++) {
        pixels[i] = (0xFFu << 24) | (25 << 16) | (30 << 8) | 40;
    }

    // Camera: close orbit (radius 2.0)
    float orbit_radius = 2.0f;
    float cam_height = 0.1f;
    float angle = time * 0.25f;

    Vec3 eye = {orbit_radius * cosf(angle), cam_height, orbit_radius * sinf(angle)};
    Vec3 target = {0, cam_height, 0};
    Vec3 up = {0, 1, 0};
    Mat4 view = mat4_look_at(eye, target, up);

    drawTree3D(pixels, width, height, view);
}

// --- Canvas3D render dispatcher ---
static void renderCanvas3D(XRCanvas3DCommand& canvas) {
    int w = canvas.width;
    int h = canvas.height;
    if (w < 1) w = 1;
    if (h < 1) h = 1;

    if ((int)canvas.pixels.size() != w * h) {
        canvas.pixels.resize(w * h);
    }

    // Multi-object scene mode: render all objects in one unified scene
    if (!canvas.sceneObjects.empty()) {
        renderMultiPrimitiveFrame(canvas.pixels.data(), w, h, canvas.sceneObjects);
    } else if (canvas.sceneType == 0) {
        renderMushroomFrame(canvas.pixels.data(), w, h, canvas.time);
    } else if (canvas.sceneType == 1) {
        renderTreeFrame(canvas.pixels.data(), w, h, canvas.time);
    } else if (canvas.sceneType >= 2 && canvas.sceneType <= 9) {
        renderPrimitiveFrame(canvas.pixels.data(), w, h, canvas.time, canvas.sceneType, canvas.color, canvas.rotation);
    } else {
        renderMushroomFrame(canvas.pixels.data(), w, h, canvas.time);
    }

    canvas.needsRender = false;
}

extern "C" int xr_create_window(int width, int height, const char* title) {
    uiApplyDefaultStyles();
    g_shouldClose = false;

    // Keep the original UTF-8 title so the FPS suffix can be appended each frame
    // when XFAWA_SHOW_FPS is enabled.
    g_windowTitleText = title ? title : "xfawa";
    g_showFps = [](){ const char* v = getenv("XFAWA_SHOW_FPS"); return v && atoi(v) != 0; }();
    // ---------- Reset FPS statistics (when the window/program is recreated) ----------
    fpsRingPos = 0;
    fpsRingCount = 0;
    fpsTimeSum = 0.0;
    for (int i = 0; i < FPS_STATS_WINDOW; ++i) fpsTimeRing[i] = 0.0;
    displayInstant = displayAvg = displayMax = displayMin = 0.0;
    lastOverlayUpdateQpc.QuadPart = 0;

    // S6.4b: window infrastructure (class registration, creation incl.
    // XFAWA_WINDOW override + work-area clamp, headless fallback, creation
    // diagnostics) moved to xr_window.cpp. XrWindowProc stays here and is
    // passed in; the backend composition root below keeps the original order.
    int winW = width, winH = height;
    xrWindowCreate(width, height, title, XrWindowProc, g_showFps, &winW, &winH);
    if (!g_window && !xrWindowHeadlessActive()) {
        return 0;
    }

    // Initialize backends (composition root — original order preserved)
    RECT rc;
    if (g_window) {
        GetClientRect(g_window, &rc);
    } else {
        // Head-less fallback: use the requested client size (or defaults) as the render area.
        rc.left = 0; rc.top = 0; rc.right = winW; rc.bottom = winH;
    }
    RenderConfig renderCfg;
    renderCfg.width  = rc.right - rc.left;
    renderCfg.height = rc.bottom - rc.top;
    renderCfg.enableProfiling = true;
    g_cpuBackend.Init(XrWrapWindowHandle(g_window), renderCfg);
    g_glBackend.Init(XrWrapWindowHandle(g_window), renderCfg);
    g_activeCompute = &g_cpuBackend;
    g_activeDisplay = &g_glBackend;
#if XR_HAS_OPENCL
    // Try to init OpenCL backend; if successful, use it for compute
    g_clBackend.SetDisplayBackend(&g_glBackend);
    bool clOk = g_clBackend.Init(XrWrapWindowHandle(g_window), renderCfg);
    g_clAvailable = clOk;
    if (clOk) {
        g_activeCompute = &g_clBackend;
        if (g_xrLogEnabled) {
            printf("[Backend] Using OpenCL compute backend.\n");
        }
    } else if (g_xrLogEnabled) {
        printf("[Backend] OpenCL init failed. Falling back to CPU compute.\n");
    }
#endif

    return 1;
}

// S6.4b: xr_show_window / xr_poll_events / xr_should_close moved to
// xr_window.cpp (event pump + close flag); the extern "C" ABI is unchanged.

extern "C" int xr_begin_frame() {
    g_rects.clear();
    g_texts.clear();
    // Scene objects are now persistent (P2): instead of clearing the scene each
    // frame, reset the per-frame declaration slot counter. xr_add_scene_object
    // updates slot `sceneDeclIndex` in place (same slot → same object); a frame
    // that declares fewer objects is truncated by xr_end_frame. This keeps the
    // per-frame scene identical to the old clear+rebuild while avoiding the
    // per-frame allocation churn.
    for (auto& canvas : g_canvas3d) {
        canvas.sceneDeclIndex = 0;
    }
    // Don't clear g_buttons - keep animation state
    return 1;
}

extern "C" int xr_end_frame() {
    if (!g_window) {
        return 0;
    }

    // Truncate any frame that declared fewer objects than the previous one
    // (conditional / dynamic scenes), keeping the persistent scene exactly
    // equal to "this frame's declared objects" like the old clear+rebuild.
    for (auto& canvas : g_canvas3d) {
        if (canvas.sceneDeclIndex < (int)canvas.sceneObjects.size()) {
            canvas.sceneObjects.resize(canvas.sceneDeclIndex);
            canvas.sdfModel.Resize(canvas.sceneDeclIndex);
        }
    }

    InvalidateRect(g_window, nullptr, FALSE);
    UpdateWindow(g_window);
    return 1;
}
// S6.3a: xr_draw_rect/text/button/box/input and xr_load_style moved to
// xr_ui.cpp (xr_ui.h); C ABI unchanged. xr_append_box stays below: it mixes
// store mutation with window invalidation (InvalidateRect/UpdateWindow).
extern "C" int xr_append_box(const char* id, const char* text) {
    const std::string boxId = id ? id : "";
    const std::string appendText = text ? text : "";
    // S6.5f: box text append delegated to xr_ui; Win32 invalidation stays here
    if (!uiAppendBoxText(boxId, appendText)) {
        return 0;
    }

    if (g_window) {
        InvalidateRect(g_window, nullptr, FALSE);
        UpdateWindow(g_window);
    }

    return 1;
}


// S6.3a: xr_load_style moved to xr_ui.cpp.

extern "C" int xr_set_clear_color(unsigned int color) {
    g_clearColor = RGB(color & 0xFF, (color >> 8) & 0xFF, (color >> 16) & 0xFF);
    return 1;
}

// ====================== 3D Canvas API ======================

extern "C" int xr_draw_canvas3d(int x, int y, int width, int height, int sceneType, float time, uint32_t color, float rotation) {
    if (width < 1 || height < 1) return 0;

    // Check if a canvas at this position already exists
    XRCanvas3DCommand* existing = nullptr;
    for (auto& canvas : g_canvas3d) {
        if (canvas.x == x && canvas.y == y) {
            existing = &canvas;
            break;
        }
    }

    if (existing) {
        // Update existing canvas
        if (existing->width != width || existing->height != height) {
            existing->width = width;
            existing->height = height;
            existing->pixels.clear();
        }
        existing->sceneType = sceneType;
        existing->color = color;
        existing->rotation = rotation;
        // Don't overwrite time if autoAnimate is on (WM_TIMER manages it)
        if (!existing->autoAnimate) {
            existing->time = time;
        }
        existing->needsRender = true;
        return 1;
    }

    // Create new canvas
    XRCanvas3DCommand canvas;
    canvas.x = x;
    canvas.y = y;
    canvas.width = width;
    canvas.height = height;
    canvas.sceneType = sceneType;
    canvas.time = time;
    canvas.color = color;
    canvas.rotation = rotation;
    canvas.autoAnimate = true;
    canvas.needsRender = true;
    g_canvas3d.push_back(std::move(canvas));

    // Set up animation timer if not already active
    if (g_canvas3dTimerId == 0 && g_window) {
        g_canvas3dTimerId = SetTimer(g_window, 1, 33, nullptr);  // ~30 FPS
        g_canvas3dLastTick = GetTickCount();
    }

    return 1;
}

extern "C" int xr_set_canvas3d_auto_animate(int autoAnimate) {
    for (auto& canvas : g_canvas3d) {
        canvas.autoAnimate = (autoAnimate != 0);
    }
    return 1;
}

extern "C" int xr_clear_canvas3d() {
    g_canvas3d.clear();
    if (g_canvas3dTimerId != 0 && g_window) {
        KillTimer(g_window, g_canvas3dTimerId);
        g_canvas3dTimerId = 0;
    }
    return 1;
}

// ====================== Multi-Object Scene API ======================

// Get or create the single scene canvas (full-window, used for all x3d objects)
static XRCanvas3DCommand& getSceneCanvas() {
    // Scene canvas is always at index 0 if it exists, or we create it
    for (auto& c : g_canvas3d) {
        if (!c.sceneObjects.empty() || (c.x == 0 && c.y == 0 && c.sceneType == 10)) {
            return c;
        }
    }
    // Create new scene canvas (sceneType=10 means unified scene mode)
    XRCanvas3DCommand scene;
    scene.x = 0;
    scene.y = 0;
    scene.sceneType = 10;
    scene.autoAnimate = true;
    scene.needsRender = true;

    // Use current window size
    if (g_window) {
        RECT cr;
        GetClientRect(g_window, &cr);
        scene.width = cr.right - cr.left;
        scene.height = cr.bottom - cr.top;
    } else {
        scene.width = 800;
        scene.height = 600;
    }

    g_canvas3d.push_back(std::move(scene));
    return g_canvas3d.back();
}

extern "C" int xr_add_scene_object(int sceneType, float px, float py, float pz,
                                    float sx, float sy, float sz,
                                    uint32_t color, float rotation) {
    auto& canvas = getSceneCanvas();
    XRSceneObject obj;
    obj.sceneType = sceneType;
    obj.posX = px; obj.posY = py; obj.posZ = pz;
    obj.sizeX = sx; obj.sizeY = sy; obj.sizeZ = sz;
    obj.color = color;
    obj.rotation = rotation;

    // Persistent slot update (P2): the frame index is the slot. Declarations are
    // compared against the previous frame's parameters; a slot with identical
    // parameters is left untouched (avoids re-upload / re-extraction churn).
    int slot = canvas.sceneDeclIndex;
    SDFPrimitive prim;
    prim.sceneType = sceneType;
    prim.position = {px, py, pz};
    prim.size = {sx, sy, sz};
    prim.color = color;
    prim.rotation = rotation;
    if (canvas.sdfModel.Put(slot, prim)) {
        canvas.needsRender = true;
    }
    canvas.sceneDeclIndex++;
    if (slot < (int)canvas.sceneObjects.size()) {
        canvas.sceneObjects[slot] = std::move(obj);
    } else {
        canvas.sceneObjects.push_back(std::move(obj));
    }
    canvas.needsRender = true;

    if (g_canvas3dTimerId == 0 && g_window) {
        g_canvas3dTimerId = SetTimer(g_window, 1, 33, nullptr);
        g_canvas3dLastTick = GetTickCount();
    }
    return 1;
}

extern "C" int xr_clear_scene_objects() {
    auto& canvas = getSceneCanvas();
    canvas.sceneObjects.clear();
    canvas.sdfModel.Clear();
    canvas.sceneDeclIndex = 0;
    canvas.needsRender = true;
    return 1;
}

// ====================== Input & Camera API (api.txt) ======================
// S6.2: the input getters (xr_get_key, xr_get_mouse_*) and their single state
// storage moved to xr_input.h/.cpp; the C ABI is unchanged.

// Camera: create/set the active camera
// S6.1: xr_camera_create/move/look/get_*/set_* moved to xr_camera.cpp
// (platform-neutral camera module); declarations in xr_camera.h.

// Loop callback: register a function to be called each frame by WM_TIMER
extern "C" void xr_set_loop_callback(void (*fn)()) {
    g_loopCallback = fn;
    // Ensure the frame timer is running so the loop callback is invoked every frame,
    // even when no canvas3d objects exist (api.txt loop {} standalone usage).
    if (g_canvas3dTimerId == 0 && g_window) {
        g_canvas3dTimerId = SetTimer(g_window, 1, 33, nullptr);  // ~30 FPS
        g_canvas3dLastTick = GetTickCount();
    }
}

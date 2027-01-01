// xr_diag_launch.cpp — launch diagnostic implementation (declared in diag_launch.h).
// S2: moved verbatim from xfawa_winrt.cpp (state, marks, report writer and the
// extern "C" hooks consumed by the OpenGL backend). Measurement-only: every
// hook is a no-op while XFAWA_DIAG_LAUNCH is unset, so the render pipeline is
// unchanged. The mesh-path flags are passed in by the runtime at report time,
// so this file has no dependency on rendering internals.

#include "diag_launch.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

static bool g_diagOn = []() {
    const char* v = getenv("XFAWA_DIAG_LAUNCH");
    return v && atoi(v) != 0;
}();

static LARGE_INTEGER g_diagFreq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
static LARGE_INTEGER g_diagT0 = [] { LARGE_INTEGER q; QueryPerformanceCounter(&q); return q; }();
static double diagWallNowMs() {
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    return (double)(q.QuadPart - g_diagT0.QuadPart) / g_diagFreq.QuadPart * 1000.0;
}

// Snapshot every XFAWA_* variable exactly once, at process start.
static std::string g_diagEnvDump = []() {
    if (!g_diagOn) return std::string();
    std::string s;
    for (char** e = _environ; e && *e; ++e) {
        if (strncmp(*e, "XFAWA_", 6) == 0) {
            s += *e;
            s += "\n";
        }
    }
    return s;
}();

struct DiagLaunchState {
    double tWindowCreated = 0.0;
    double tGLInit = 0.0;
    double tFirstMakeCurrent = 0.0;
    double tFirstPaint = 0.0;
    double tFirstMeshFrame = 0.0;
    double tFirstRenderMeshes = 0.0;
    double tFirstPresent = 0.0;
    double tFirstSwap = 0.0;
    bool glCreated = false;
    bool makeCurrentOk = false;
    bool hwndValid = false;
    bool hdcValid = false;
    bool meshPathActive = false;
    long long paintCount = 0;
    long long meshFrameCount = 0;
    long long activeTrueCount = 0;
    long long activeFalseCount = 0;
    long long renderMeshesCount = 0;
    long long renderMeshesOk = 0;
    long long presentCount = 0;
    long long swapOk = 0;
    long long swapFail = 0;
    int lastSwapResult = -1;
};
static DiagLaunchState g_diag;

static void diagMarkFirst(double& dst, double now) {
    if (dst == 0.0) dst = now;
}

// ---- Runtime-side marks (previously static in xfawa_winrt.cpp) ----

extern "C" void xf_diag_mark_window_created(HWND window) {
    if (!g_diagOn) return;
    g_diag.hwndValid = window != nullptr && IsWindow(window);
    diagMarkFirst(g_diag.tWindowCreated, diagWallNowMs());
}

extern "C" void xf_diag_mark_paint() {
    if (!g_diagOn) return;
    g_diag.paintCount++;
    diagMarkFirst(g_diag.tFirstPaint, diagWallNowMs());
}

extern "C" void xf_diag_mark_mesh_frame(bool ok) {
    if (!g_diagOn) return;
    g_diag.meshFrameCount++;
    g_diag.meshPathActive = ok;
    if (ok) g_diag.activeTrueCount++; else g_diag.activeFalseCount++;
    diagMarkFirst(g_diag.tFirstMeshFrame, diagWallNowMs());
}

// Append the launch-diagnostic report (called from WM_DESTROY via the runtime,
// which computes the mesh-path flags with its own internal state).
extern "C" void xf_diag_print_report(bool meshPathEnabledFlag, bool meshPathOverlapFlag) {
    if (!g_diagOn) return;
    char tag[64] = "unknown";
    const char* tv = getenv("XFAWA_DIAG_TAG");
    if (tv && *tv) snprintf(tag, sizeof(tag), "%s", tv);
    SYSTEMTIME st;
    GetLocalTime(&st);
    char hdr[128];
    snprintf(hdr, sizeof(hdr), "%04d-%02d-%02d %02d:%02d:%02d.%03d",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);

    FILE* f = fopen("diag_launch_report.txt", "a");
    if (!f) return;
    fprintf(f, "\n===================== XFAWA Launch Diagnostic [%s] =====================\n", tag);
    fprintf(f, "local_time: %s\n", hdr);
    fprintf(f, "elapsed_at_report_ms: %.1f\n", diagWallNowMs());
    fprintf(f, "env XFAWA_*:\n%s", g_diagEnvDump.c_str());
    if (g_diagEnvDump.empty()) fprintf(f, "  (none)\n");
    fprintf(f, "meshPathEnabled_final: %d\n", meshPathEnabledFlag ? 1 : 0);
    fprintf(f, "meshPathOverlapEnabled_final: %d\n", meshPathOverlapFlag ? 1 : 0);
    fprintf(f, "opengl_context_created: %d\n", g_diag.glCreated ? 1 : 0);
    fprintf(f, "wglMakeCurrent_ok: %d\n", g_diag.makeCurrentOk ? 1 : 0);
    fprintf(f, "hwnd_valid: %d\n", g_diag.hwndValid ? 1 : 0);
    fprintf(f, "hdc_valid: %d\n", g_diag.hdcValid ? 1 : 0);
    fprintf(f, "g_meshPathActiveThisFrame_final: %d\n", g_diag.meshPathActive ? 1 : 0);
    fprintf(f, "counters: paint=%lld meshFrame=%lld activeTrue=%lld activeFalse=%lld renderMeshes=%lld renderMeshesOk=%lld present=%lld swapOk=%lld swapFail=%lld lastSwapResult=%d\n",
            g_diag.paintCount, g_diag.meshFrameCount, g_diag.activeTrueCount, g_diag.activeFalseCount,
            g_diag.renderMeshesCount, g_diag.renderMeshesOk, g_diag.presentCount,
            g_diag.swapOk, g_diag.swapFail, g_diag.lastSwapResult);
    fprintf(f, "first_arrival_ms: windowCreated=%.1f glInit=%.1f makeCurrent=%.1f paint=%.1f meshFrame=%.1f renderMeshes=%.1f present=%.1f swap=%.1f\n",
            g_diag.tWindowCreated, g_diag.tGLInit, g_diag.tFirstMakeCurrent,
            g_diag.tFirstPaint, g_diag.tFirstMeshFrame, g_diag.tFirstRenderMeshes,
            g_diag.tFirstPresent, g_diag.tFirstSwap);
    fprintf(f, "===================== End Launch Diagnostic =====================\n");
    fclose(f);
}

// ---- extern "C" hooks consumed by the OpenGL backend (bodies unchanged) ----

extern "C" void xf_diag_gl_init(bool created, bool makeCurrentOk, HWND hwnd, HDC hdc) {
    if (!g_diagOn) return;
    g_diag.glCreated = created;
    g_diag.makeCurrentOk = makeCurrentOk;
    g_diag.hwndValid = hwnd != nullptr && IsWindow(hwnd);
    g_diag.hdcValid = hdc != nullptr;
    diagMarkFirst(g_diag.tGLInit, diagWallNowMs());
    if (makeCurrentOk) diagMarkFirst(g_diag.tFirstMakeCurrent, diagWallNowMs());
}
extern "C" void xf_diag_make_current(bool ok) {
    if (!g_diagOn) return;
    if (ok) diagMarkFirst(g_diag.tFirstMakeCurrent, diagWallNowMs());
    g_diag.makeCurrentOk = g_diag.makeCurrentOk || ok;
}
extern "C" void xf_diag_render_meshes(bool ok) {
    if (!g_diagOn) return;
    g_diag.renderMeshesCount++;
    if (ok) g_diag.renderMeshesOk++;
    diagMarkFirst(g_diag.tFirstRenderMeshes, diagWallNowMs());
}
extern "C" void xf_diag_present(HDC hdc, int swapResult) {
    if (!g_diagOn) return;
    g_diag.presentCount++;
    g_diag.lastSwapResult = swapResult;
    if (swapResult) g_diag.swapOk++; else g_diag.swapFail++;
    if (hdc != nullptr) g_diag.hdcValid = true;
    diagMarkFirst(g_diag.tFirstPresent, diagWallNowMs());
    diagMarkFirst(g_diag.tFirstSwap, diagWallNowMs());
}

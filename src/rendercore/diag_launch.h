#pragma once
// diag_launch.h - launch diagnostics hooks shared by the runtime (xfawa_winrt.cpp)
// and the OpenGL display backend. Gated by XFAWA_DIAG_LAUNCH=1; every hook is a
// no-op while the diagnostic is disabled so release builds keep their timing.
//
// Purpose: compare a manual double-click launch (A) with an automation-script
// launch (B). The runtime records the process-start XFAWA_* environment, GL
// context / wglMakeCurrent results, HWND/HDC validity, per-stage first-arrival
// times and per-frame counters, then writes diag_launch_report.txt on exit.

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

// OpenGLBackend::Init outcome: context creation, wglMakeCurrent result and the
// actual window DC/hwnd used.
void xf_diag_gl_init(bool created, bool makeCurrentOk, HWND hwnd, HDC hdc);

// A wglMakeCurrent call actually issued by MakeCurrentIfNeeded.
void xf_diag_make_current(bool ok);

// A RenderMeshes raster pass (mesh path) with its success result.
void xf_diag_render_meshes(bool ok);

// A Present pass with the SwapBuffers result (0 = failure).
void xf_diag_present(HDC hdc, int swapResult);

// ---- Runtime-side diagnostic marks (implemented in xr_diag_launch.cpp) ----

// Window created; records HWND validity.
void xf_diag_mark_window_created(HWND window);

// WM_PAINT entry counter + first-arrival time.
void xf_diag_mark_paint();

// One mesh-path frame attempt with its success result.
void xf_diag_mark_mesh_frame(bool ok);

// Appends the launch-diagnostic report to diag_launch_report.txt (WM_DESTROY).
// The mesh-path flags are provided by the runtime: they are runtime-internal
// decisions, so this module keeps no dependency on rendering internals.
void xf_diag_print_report(bool meshPathEnabled, bool meshPathOverlapEnabled);

#ifdef __cplusplus
}
#endif

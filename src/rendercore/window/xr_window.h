#pragma once
// xr_window.h — window infrastructure module (S6.4b, S6.4a plan 2).
//
// Owns: window-class registration, window creation (styles, XFAWA_WINDOW
// override, work-area clamp), the headless fallback context, ShowWindow,
// the event pump (PeekMessage) and the close flag.
//
// Does NOT own: message dispatch (XrWindowProc stays in xfawa_winrt.cpp and
// is passed in at creation), backend composition (CPU/OpenGL/OpenCL init
// stays in xfawa_winrt.cpp), rendering, DIB/GDI paint state, timers.
//
// Shared state ownership:
//   g_window      — defined here; xfawa_winrt.cpp consumes it via this
//                   header (end_frame invalidation, timers, backend init).
//   g_shouldClose — defined here; written by XrWindowProc (WM_CLOSE /
//                   WM_DESTROY, still in xfawa_winrt.cpp) via this header.
//   g_instance / g_classRegistered — internal to xr_window.cpp.
//   g_windowless / g_hdc / g_hglrc — headless fallback, defined here with
//                   their original external linkage (dormant consumer:
//                   xr_gl_backend.cpp, currently not compiled).

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

// The single application window (null until created / after failed creation).
extern HWND g_window;
// Close flag: set by WM_CLOSE / WM_DESTROY / WM_QUIT handling.
extern bool g_shouldClose;

// Registers the window class (once) and creates the application window.
// wndProc: the host window procedure (XrWindowProc, defined in
//          xfawa_winrt.cpp — message dispatch is NOT part of this module).
// wantTitleBar: when true, a forced-borderless XFAWA_WINDOW popup is
//          upgraded to an overlapped window (FPS title suffix needs it).
// outW/outH: receive the creation dimensions actually used (after the
//          XFAWA_WINDOW override and work-area clamp); the headless path
//          uses them as the render size.
// Returns the window handle, or null when creation failed. On failure of the
// window creation itself the headless fallback runs (same behaviour as the
// pre-S6.4b code, including the error MessageBoxes); check
// xrWindowHeadlessActive() to distinguish headless success from total
// failure.
HWND xrWindowCreate(int width, int height, const char* title,
                    WNDPROC wndProc, bool wantTitleBar,
                    int* outW, int* outH);

// True when the headless fallback context (screen DC + wgl context) is
// active because window creation failed.
bool xrWindowHeadlessActive();

// ShowWindow(SW_SHOWNORMAL) + UpdateWindow.
void xrWindowShow();

// Pumps all pending messages (PeekMessage loop + Sleep(1)); returns 0 once
// the application should close, 1 otherwise.
int xrWindowPollEvents();

// 1 while the application should keep running, 0 after close was requested.
int xrWindowShouldClose();

// ---- Existing public ABI (unchanged; implemented here as thin forwards) ----
extern "C" int xr_show_window();
extern "C" int xr_poll_events();
extern "C" int xr_should_close();

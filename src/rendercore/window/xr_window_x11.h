#pragma once
// xr_window_x11.h — X11 window infrastructure (Linux port of xr_window.h).
//
// Owns: X11 display connection, window creation, the event pump, and the
// close flag. Mirrors the Win32 xr_window.h contract so the runtime core can
// be shared between platforms.
//
// Does NOT own: rendering, GL context, backend composition (those stay in the
// runtime / GLX surface layer).

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <cstdint>

// The single application window (None until created / after failed creation).
extern Window g_windowX11;
// X11 display connection (closed on shutdown).
extern Display* g_displayX11;
// Close flag: set by WM_DELETE_WINDOW / client message handling.
extern bool g_shouldCloseX11;

// Event callback type: invoked for each X11 event that the runtime cares about
// (expose, key press/release, button press/release, motion, client message,
// destroy). The runtime fills this in; the window layer just pumps events.
struct XrX11EventCallbacks {
    // Called on Expose (region needs repaint). x/y/w/h are the exposed area.
    void (*onExpose)(int x, int y, int w, int h);
    // Called on KeyPress. keysym is the resolved X11 keysym; keyboard state is
    // updated by the input layer before this fires.
    void (*onKeyPress)(unsigned long keysym);
    void (*onKeyRelease)(unsigned long keysym);
    // Called on ButtonPress/ButtonRelease. button is 1-3 (left/middle/right),
    // pressed is true for press, false for release.
    void (*onMouseButton)(int button, bool pressed);
    // Called on MotionNotify. x/y are window-relative coordinates.
    void (*onMouseMove)(int x, int y);
    // Called on ClientMessage (WM_DELETE_WINDOW).
    void (*onCloseRequest)();
};

// Sets the event callbacks used by xrWindowX11PollEvents.
void xrWindowX11SetCallbacks(const XrX11EventCallbacks& cbs);

// Opens the X11 display and creates the application window.
// wantTitleBar is ignored on X11 (decorations are managed by the WM); it is
// kept for signature parity with the Win32 path.
// outW/outH receive the creation dimensions actually used.
// Returns the window, or None on failure.
Window xrWindowX11Create(int width, int height, const char* title,
                         bool wantTitleBar, int* outW, int* outH);

// True when running headless (no real X display; e.g. Xvfb or X11 unavailable
// and a fallback was requested). Headless mode still allows offscreen render.
bool xrWindowX11HeadlessActive();

// Maps the window so it is visible (XMapWindow + XFlush).
void xrWindowX11Show();

// Pumps all pending X11 events (XPending loop + short sleep); returns 0 once
// the application should close, 1 otherwise. Dispatches to the registered
// callbacks.
int xrWindowX11PollEvents();

// 1 while the application should keep running, 0 after close was requested.
int xrWindowX11ShouldClose();

// Invalidates the whole window (queues an expose) — the X11 counterpart of
// InvalidateRect.
void xrWindowX11Invalidate();

// Closes the display connection and frees resources.
void xrWindowX11Shutdown();
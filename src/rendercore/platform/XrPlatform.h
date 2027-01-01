#pragma once
// XrPlatform.h — platform abstraction for the xgraphics runtime.
//
// THE contract between the platform-independent runtime core
// (src/rendercore/runtime/xfawa_runtime.cpp) and the OS. The core talks ONLY
// to this interface; it never includes windows.h, Xlib.h, or GL headers.
// Each OS provides one implementation compiled into the build:
//
//   XrPlatformWin32.cpp  (Windows : Win32 window + WGL + GDI-assisted present)
//   XrPlatformX11.cpp    (Linux   : X11 window  + GLX)
//
// xrPlatformCreate() returns the implementation for the current OS (selected
// at compile time), so the upper layer never knows — or needs to know —
// whether it is running on Win32/WGL or X11/GLX.
//
// Design notes:
//   * 2D UI rendering is NOT part of this interface. The runtime core renders
//     UI into a software pixel buffer (platform-independent rasterizer) and
//     hands the finished frame to present(). The platform decides HOW the
//     buffer reaches the screen (GL texture+quad, or a software blit when no
//     GL context is available).
//   * 3D rendering (SDF/Mesh/XAA backends) is likewise not here: those
//     backends consume the pixel buffer / render through their own GL paths
//     and composite into the same software frame before present().
//   * All callbacks are std::function so the core can use lambdas; platform
//     implementations bridge them to their native event models (WndProc /
//     XEvent) internally.

#include <cstdint>
#include <functional>

namespace xgraphics {

class XrPlatform {
public:
    virtual ~XrPlatform() = default;

    // ---- Window lifecycle ----
    // Creates the application window. Returns false on hard failure (no
    // display and no headless fallback). Check headless() after a true return
    // to distinguish a real window from the headless/offscreen fallback.
    virtual bool createWindow(int width, int height, const char* title) = 0;
    virtual void showWindow() = 0;
    virtual void destroyWindow() = 0;
    // True while the app should keep running; false after a close request.
    virtual bool shouldClose() const = 0;
    // Programmatic close request (equivalent to the user closing the window).
    virtual void requestClose() = 0;
    // Requests a repaint (the platform queues an expose/paint).
    virtual void invalidate() = 0;
    virtual int windowWidth() const = 0;
    virtual int windowHeight() const = 0;
    // True when running without a real window (Xvfb-less CI, X11 unavailable
    // with XFAWA_XR_HEADLESS=1, or the Win32 headless fallback).
    virtual bool headless() const = 0;

    // ---- Events ----
    struct Events {
        // The window (or a region of it) needs repainting.
        std::function<void(int x, int y, int w, int h)> expose;
        // Key event. keyCode is a platform-neutral virtual key
        // (Win32 VK codes: VK_W=0x57, VK_A=0x41, VK_SPACE=0x20, ...).
        std::function<void(int keyCode, bool pressed)> key;
        // Text input (translated character; IME-aware on the platform side).
        std::function<void(char ch)> character;
        // Mouse buttons: 0=left 1=right 2=middle.
        std::function<void(int button, bool pressed)> mouseButton;
        // Mouse move, window-relative coordinates.
        std::function<void(int x, int y)> mouseMove;
        // Mouse wheel, in wheel deltas (positive = up).
        std::function<void(int delta)> mouseWheel;
        // The user/window manager asked to close the window.
        std::function<void()> close;
    };
    virtual void setEvents(const Events& ev) = 0;
    // Pumps all pending events, dispatching to the registered callbacks.
    // Returns false once the application should close.
    virtual bool pollEvents() = 0;

    // ---- GL context ----
    // Creates the platform GL context bound to the window (WGL on Windows,
    // GLX on Linux). Returns false when GL is unavailable — the runtime must
    // then fall back to software rendering (present() handles that too).
    virtual bool createGLContext() = 0;
    virtual void makeGLCurrent() = 0;
    virtual void destroyGLContext() = 0;
    virtual bool hasGLContext() const = 0;
    virtual void setSwapInterval(int interval) = 0;

    // ---- Present ----
    // Shows the finished frame: uploads `pixels` (ARGB8888, srcW x srcH) and
    // presents it into the destination rect. With a GL context this is the
    // texture-upload + fullscreen-quad + SwapBuffers pipeline; without one it
    // degrades to a platform blit (or a no-op on a headless display).
    virtual void present(const uint32_t* pixels, int srcW, int srcH,
                         int destX, int destY, int destW, int destH) = 0;

    // ---- Timing ----
    // Monotonic high-resolution milliseconds since process start
    // (QueryPerformanceCounter / clock_gettime).
    virtual double timeMs() = 0;

    // ---- Identity ----
    // "Win32+WGL" / "X11+GLX" / ... for diagnostics.
    virtual const char* platformName() const = 0;
};

// Factory: creates the platform implementation for the current OS.
// The caller owns the returned pointer. Implemented once per platform
// translation unit (guarded by #ifdef), so exactly one definition exists.
XrPlatform* xrPlatformCreate();

} // namespace xgraphics
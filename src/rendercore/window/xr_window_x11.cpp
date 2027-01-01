// xr_window_x11.cpp — X11 window infrastructure implementation.
// Linux port counterpart of xr_window.cpp (Win32).

#include "xr_window_x11.h"

#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <chrono>

// ---- Shared state (defined here, consumed via header) ----
Window g_windowX11 = None;
Display* g_displayX11 = nullptr;
bool g_shouldCloseX11 = false;

// ---- Internal state ----
static XrX11EventCallbacks g_x11Callbacks = {};
static Atom g_wmDeleteWindow = None;
static bool g_headlessActive = false;
static int g_renderW = 0, g_renderH = 0;

// Convert an X11 keysym to a simple virtual-key code matching the Win32 VK
// scheme used by xr_input (VK_W=0x57, VK_A=0x41, ...). Returns 0 for unknown.
static int x11KeysymToVk(unsigned long keysym) {
    switch (keysym) {
        case XK_w: case XK_W: return 0x57; // VK_W
        case XK_a: case XK_A: return 0x41; // VK_A
        case XK_s: case XK_S: return 0x53; // VK_S
        case XK_d: case XK_D: return 0x44; // VK_D
        case XK_space:        return 0x20; // VK_SPACE
        case XK_Shift_L: case XK_Shift_R: return 0x10; // VK_SHIFT
        case XK_Control_L: case XK_Control_R: return 0x11; // VK_CONTROL
        default: return 0;
    }
}

void xrWindowX11SetCallbacks(const XrX11EventCallbacks& cbs) {
    g_x11Callbacks = cbs;
}

Window xrWindowX11Create(int width, int height, const char* title,
                         bool wantTitleBar, int* outW, int* outH) {
    (void)wantTitleBar; // X11 WM manages decorations

    g_shouldCloseX11 = false;
    g_headlessActive = false;

    // Open the X11 display. If DISPLAY is unset / unreachable, fall back to
    // headless mode when XFAWA_XR_HEADLESS=1, otherwise fail.
    g_displayX11 = XOpenDisplay(nullptr);
    if (!g_displayX11) {
        const char* headless = getenv("XFAWA_XR_HEADLESS");
        if (headless && atoi(headless) != 0) {
            g_headlessActive = true;
            g_renderW = width > 0 ? width : 800;
            g_renderH = height > 0 ? height : 600;
            if (outW) *outW = g_renderW;
            if (outH) *outH = g_renderH;
            g_windowX11 = None;
            return None;
        }
        fprintf(stderr, "[xgraphics] XOpenDisplay failed: is DISPLAY set? "
                        "(set XFAWA_XR_HEADLESS=1 for headless rendering)\n");
        if (outW) *outW = width;
        if (outH) *outH = height;
        return None;
    }

    int screen = DefaultScreen(g_displayX11);
    Window root = RootWindow(g_displayX11, screen);

    // Visual + colormap: prefer a truecolor visual for GLX.
    int depth = DefaultDepth(g_displayX11, screen);
    XVisualInfo* vi = nullptr;
    Visual* visual = DefaultVisual(g_displayX11, screen);
    Colormap colormap = DefaultColormap(g_displayX11, screen);

    // Try to find a visually similar truecolor visual (for GLX compatibility).
    XVisualInfo template_vi;
    template_vi.screen = screen;
    int nvi = 0;
    XVisualInfo* visList = XGetVisualInfo(g_displayX11, VisualScreenMask, &template_vi, &nvi);
    if (visList) {
        // Prefer a visual with GLX support (direct rendering capable).
        for (int i = 0; i < nvi; ++i) {
            if (visList[i].depth == 24 || visList[i].depth == 32) {
                vi = &visList[i];
                visual = vi->visual;
                colormap = vi->colormap;
                break;
            }
        }
    }

    // Create the window.
    XSetWindowAttributes attrs;
    attrs.background_pixel = BlackPixel(g_displayX11, screen);
    attrs.border_pixel = BlackPixel(g_displayX11, screen);
    attrs.event_mask = ExposureMask | KeyPressMask | KeyReleaseMask |
                       ButtonPressMask | ButtonReleaseMask |
                       PointerMotionMask | StructureNotifyMask;

    XWindowAttributes wa;
    XGetWindowAttributes(g_displayX11, root, &wa);

    int winW = width > 0 ? width : 800;
    int winH = height > 0 ? height : 600;

    // Clamp to screen work area (rough: full screen minus a margin).
    if (winW > wa.width) winW = wa.width;
    if (winH > wa.height) winH = wa.height;

    unsigned long valueMask = CWBackPixel | CWBorderPixel | CWEventMask |
                              (vi ? CWVisual : 0) | (vi ? CWColormap : 0);
    XSetWindowAttributes attrs2 = attrs;
    if (vi) {
        attrs2.visual = visual;
        attrs2.colormap = colormap;
    }

    g_windowX11 = XCreateWindow(
        g_displayX11, root,
        0, 0,               // position (WM decides)
        winW, winH,
        0,                  // border width
        depth, InputOutput,
        vi ? vi->visual : visual,
        valueMask, &attrs2);

    if (vi) {
        // XGetVisualInfo allocates; free it after we're done selecting.
        // (We keep using visual/colormap which are copies of pointers into vi,
        //  so free only after XCreateWindow — already done above.)
    }
    if (visList) XFree(visList);

    if (!g_windowX11) {
        fprintf(stderr, "[xgraphics] XCreateWindow failed\n");
        XCloseDisplay(g_displayX11);
        g_displayX11 = nullptr;
        if (outW) *outW = winW;
        if (outH) *outH = winH;
        return None;
    }

    // Set the window title.
    XStoreName(g_displayX11, g_windowX11, title && *title ? title : "xfawa");

    // Request WM_DELETE_WINDOW so the close button sets g_shouldCloseX11.
    g_wmDeleteWindow = XInternAtom(g_displayX11, "WM_DELETE_WINDOW", False);
    if (g_wmDeleteWindow != None) {
        XSetWMProtocols(g_displayX11, g_windowX11, &g_wmDeleteWindow, 1);
    }

    // Set WM_CLASS for taskbar grouping.
    XClassHint classHint;
    classHint.res_name = const_cast<char*>("xfawa");
    classHint.res_class = const_cast<char*>("Xfawa");
    XSetClassHint(g_displayX11, g_windowX11, &classHint);

    g_renderW = winW;
    g_renderH = winH;
    if (outW) *outW = winW;
    if (outH) *outH = winH;

    XFlush(g_displayX11);
    return g_windowX11;
}

bool xrWindowX11HeadlessActive() {
    return g_headlessActive;
}

void xrWindowX11Show() {
    if (g_displayX11 && g_windowX11 != None) {
        XMapWindow(g_displayX11, g_windowX11);
        XFlush(g_displayX11);
    }
}

int xrWindowX11PollEvents() {
    if (g_headlessActive) {
        // Headless: no events; yield a little to avoid spinning.
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return g_shouldCloseX11 ? 0 : 1;
    }

    if (!g_displayX11 || g_windowX11 == None) {
        return g_shouldCloseX11 ? 0 : 1;
    }

    // Process all pending events.
    while (XPending(g_displayX11) > 0) {
        XEvent ev;
        XNextEvent(g_displayX11, &ev);

        switch (ev.type) {
            case Expose: {
                if (g_x11Callbacks.onExpose && ev.xexpose.count == 0) {
                    g_x11Callbacks.onExpose(ev.xexpose.x, ev.xexpose.y,
                                            ev.xexpose.width, ev.xexpose.height);
                }
                break;
            }
            case KeyPress: {
                // Resolve keysym (handles keyboard layout).
                KeySym keysym = NoSymbol;
                KeySym keysymOut = NoSymbol;
                Status status = XLookupKeysym(&ev.xkey, 0);
                keysym = status;
                if (g_x11Callbacks.onKeyPress) {
                    g_x11Callbacks.onKeyPress(static_cast<unsigned long>(keysym));
                }
                break;
            }
            case KeyRelease: {
                KeySym keysym = XLookupKeysym(&ev.xkey, 0);
                if (g_x11Callbacks.onKeyRelease) {
                    g_x11Callbacks.onKeyRelease(static_cast<unsigned long>(keysym));
                }
                break;
            }
            case ButtonPress: {
                if (g_x11Callbacks.onMouseButton) {
                    g_x11Callbacks.onMouseButton(ev.xbutton.button, true);
                }
                break;
            }
            case ButtonRelease: {
                if (g_x11Callbacks.onMouseButton) {
                    g_x11Callbacks.onMouseButton(ev.xbutton.button, false);
                }
                break;
            }
            case MotionNotify: {
                if (g_x11Callbacks.onMouseMove) {
                    g_x11Callbacks.onMouseMove(ev.xmotion.x, ev.xmotion.y);
                }
                break;
            }
            case ClientMessage: {
                if (g_wmDeleteWindow != None &&
                    static_cast<Atom>(ev.xclient.data.l[0]) == g_wmDeleteWindow) {
                    g_shouldCloseX11 = true;
                    if (g_x11Callbacks.onCloseRequest) {
                        g_x11Callbacks.onCloseRequest();
                    }
                }
                break;
            }
            case DestroyNotify: {
                g_shouldCloseX11 = true;
                break;
            }
            default:
                break;
        }
    }

    // Small sleep to avoid busy-waiting when idle.
    std::this_thread::sleep_for(std::chrono::milliseconds(1));

    return g_shouldCloseX11 ? 0 : 1;
}

int xrWindowX11ShouldClose() {
    return g_shouldCloseX11 ? 0 : 1;
}

void xrWindowX11Invalidate() {
    if (g_displayX11 && g_windowX11 != None) {
        XClearWindow(g_displayX11, g_windowX11);
        XFlush(g_displayX11);
    }
}

void xrWindowX11Shutdown() {
    if (g_displayX11) {
        if (g_windowX11 != None) {
            XDestroyWindow(g_displayX11, g_windowX11);
            g_windowX11 = None;
        }
        XCloseDisplay(g_displayX11);
        g_displayX11 = nullptr;
    }
    g_headlessActive = false;
    g_shouldCloseX11 = false;
}
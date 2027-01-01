// xr_window.cpp — window infrastructure (S6.4b, S6.4a plan 2).
// Bodies moved verbatim from xfawa_winrt.cpp: class registration, creation
// (XFAWA_WINDOW override + work-area clamp), headless fallback, show, event
// pump and close flag. Message dispatch (XrWindowProc) stays in
// xfawa_winrt.cpp and is passed in at creation. Backend initialization is
// NOT part of this module.

#include "xr_window.h"
#include "rendercore/diag_launch.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cwchar>

// Runtime log flag (defined in xfawa_winrt.cpp; same extern pattern the
// OpenCL backend and the UI module use).
extern bool g_xrLogEnabled;

// ---- Window state (single definitions; ownership documented in xr_window.h) ----
HWND g_window = nullptr;
static HINSTANCE g_instance = nullptr;      // only used by this module
static bool g_classRegistered = false;      // only used by this module
bool g_shouldClose = false;
// Headless fallback (original external linkage preserved; the declared
// consumer xr_gl_backend.cpp is currently not compiled).
bool g_windowless = false;
HDC g_hdc = nullptr;
HGLRC g_hglrc = nullptr;

// ---- Window class registration (moved verbatim from ensureWindowClass) ----
static bool xrWindowEnsureClass(WNDPROC wndProc) {
    if (g_classRegistered) {
        return true;
    }

    g_instance = GetModuleHandleW(nullptr);

    WNDCLASSW wc{};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = g_instance;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = L"XfawaXraphicsWindow";

    if (RegisterClassW(&wc) == 0) {
        return false;
    }

    g_classRegistered = true;
    return true;
}

HWND xrWindowCreate(int width, int height, const char* title,
                    WNDPROC wndProc, bool wantTitleBar,
                    int* outW, int* outH) {
    if (!xrWindowEnsureClass(wndProc)) {
        MessageBoxW(nullptr, L"Failed to register Xraphics window class", L"Xraphics", MB_ICONERROR);
        return nullptr;
    }

    // Convert UTF-8 title to wide char for CreateWindowExW
    wchar_t wtitle[256];
    if (title) {
        MultiByteToWideChar(CP_UTF8, 0, title, -1, wtitle, 256);
    } else {
        wcscpy(wtitle, L"xfawa");
    }

    // XFAWA_WINDOW=WxH: force the window client area to W x H (test-only, T3;
    // default keeps the scene's window{} size). A borderless popup is used so
    // the client is exactly W x H even when the target exceeds the physical
    // display (1920x1080 on a 1366x768 monitor): overlapped windows get clamped
    // by the OS to the work area and the client would silently shrink.
    int winW = width, winH = height;
    int winX = CW_USEDEFAULT, winY = CW_USEDEFAULT;
    DWORD winStyle = WS_OVERLAPPEDWINDOW;
    if (const char* wv = getenv("XFAWA_WINDOW")) {
        int ww = 0, wh = 0;
        if (sscanf(wv, "%dx%d", &ww, &wh) == 2 && ww >= 320 && wh >= 180) {
            winW = ww; winH = wh;
            winX = 0; winY = 0;
            winStyle = WS_POPUP;
        }
    }
    // If FPS display is requested, ensure we have a title bar (overlapped window)
    if (wantTitleBar && winStyle == WS_POPUP) {
        winStyle = WS_OVERLAPPEDWINDOW;
    }

    // Clamp the window size to the usable work area so oversized worlds never
    // spill past the screen edge (which previously made the window impossible
    // to reach/close without Alt+F4).
    RECT wa;
    if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0)) {
        const int maxW = (int)(wa.right - wa.left);
        const int maxH = (int)(wa.bottom - wa.top);
        if (winW > maxW || winH > maxH) {
            // Keep the window style but clamp size; also recenter to the work area.
            winW = std::min(winW, maxW);
            winH = std::min(winH, maxH);
            winX = wa.left;
            winY = wa.top;
            winStyle = WS_OVERLAPPEDWINDOW; // restore titlebar for closability
        }
    }

    g_window = CreateWindowExW(
        0,
        L"XfawaXraphicsWindow",
        wtitle,
        winStyle,
        winX,
        winY,
        winW,
        winH,
        nullptr,
        nullptr,
        g_instance,
        nullptr);

    if (g_window) {
        if (g_xrLogEnabled) {
            printf("[xfawa_winrt] Window created successfully: %dx%d\n", winW, winH);
            fflush(stdout);
        }
    }
    if (!g_window) {
        // Fallback: head-less GL context so benchmark can still run.
        if (g_xrLogEnabled) {
            printf("[xfawa_winrt] CreateWindowExW failed – using head-less GL context.\n");
            fflush(stdout);
        }
        // Acquire a generic device context (screen) and create a normal GL context.
        g_hdc = GetDC(nullptr);
        if (!g_hdc) {
            MessageBoxW(nullptr, L"Failed to obtain dummy DC for head-less mode", L"Xraphics", MB_ICONERROR);
            return nullptr;
        }
        g_hglrc = wglCreateContext(g_hdc);
        if (!g_hglrc) {
            MessageBoxW(nullptr, L"Failed to create dummy GL context for head-less mode", L"Xraphics", MB_ICONERROR);
            ReleaseDC(nullptr, g_hdc);
            return nullptr;
        }
        // No real window – mark as headless.
        g_windowless = true;
    }
    xf_diag_mark_window_created(g_window);

    if (outW) *outW = winW;
    if (outH) *outH = winH;
    return g_window;
}

bool xrWindowHeadlessActive() {
    return g_windowless;
}

void xrWindowShow() {
    if (!g_window) {
        return;
    }

    ShowWindow(g_window, SW_SHOWNORMAL);
    UpdateWindow(g_window);
}

int xrWindowPollEvents() {
    MSG msg{};
    while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            g_shouldClose = true;
        }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    Sleep(1);
    return g_shouldClose ? 0 : 1;
}

int xrWindowShouldClose() {
    return g_shouldClose ? 1 : 0;
}

// ---- Existing public ABI (compiler-generated code calls these symbols
// directly; names, parameters and return values must not change) ----

extern "C" int xr_show_window() {
    if (!g_window) {
        return 0;
    }
    xrWindowShow();
    return 1;
}

extern "C" int xr_poll_events() {
    return xrWindowPollEvents();
}

extern "C" int xr_should_close() {
    return xrWindowShouldClose();
}

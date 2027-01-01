// xfawa_runtime.cpp — platform-independent xgraphics runtime core.
//
// THE single main entry for the xr_* C ABI on Linux. This file never touches
// Win32, X11, or OpenGL directly: every platform operation goes through the
// XrPlatform abstraction (src/rendercore/platform/XrPlatform.h), and the
// platform layer (XrPlatformX11.cpp / XrPlatformX11.cpp) decides whether the
// window is Win32+WGL or X11+GLX.
//
// 2D UI rendering is a software rasterizer into `g_framePixels` — fully
// platform-independent. The finished frame is handed to
// XrPlatform::present(), which decides HOW it reaches the screen.
//
// Scope (walking skeleton, Phase L4 of the port plan):
//   * window lifecycle + event pump via the abstraction
//   * clear-color / rect software fill
//   * present pipeline
//   * core xr_* ABI subset; the remaining functions are stubs that keep the
//     ABI surface intact for linking (full ports land in later phases).
//
// 3D rendering (SDF/Mesh/XAA backends) composites into the same software
// frame in later phases; the architecture already reserves the path
// (renderFrame() below is the single composition point).

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <string>
#include <vector>

#include "../platform/XrPlatform.h"

// ---- Log control (mirrors the Win32 runtime) ----
static bool g_xrLogEnabled = false;
extern "C" void xr_set_xraphics_log(int enabled) {
    g_xrLogEnabled = (enabled != 0);
}

#define XR_LOG(...) do { if (g_xrLogEnabled) printf(__VA_ARGS__); } while (0)

// ---- Runtime state (platform-independent) ----
static xgraphics::XrPlatform* g_platform = nullptr;
static bool g_windowCreated = false;
static int g_renderW = 800, g_renderH = 600;

// Software frame buffer (ARGB8888): everything renders here, then present().
static std::vector<uint32_t> g_framePixels;

// Clear color (0xRRGGBB semantics, matching xr_set_clear_color).
static uint32_t g_clearColor = 0xFFFFFF;

// FPS tracking (XFAWA_SHOW_FPS).
static bool g_showFps = false;
static int g_fpsFrames = 0;
static double g_fpsAccumSec = 0.0;
static double g_lastFrameMs = 0.0;

// ---- Software 2D rasterizer (platform-independent) ----

// Fill a rectangle in the ARGB frame buffer with bounds clipping.
static void fillRect(uint32_t* pixels, int bufW, int bufH,
                     int x, int y, int w, int h, uint32_t rgb) {
    if (!pixels || w <= 0 || h <= 0) return;
    int x0 = std::max(0, x);
    int y0 = std::max(0, y);
    int x1 = std::min(bufW, x + w);
    int y1 = std::min(bufH, y + h);
    if (x0 >= x1 || y0 >= y1) return;

    const uint32_t argb = 0xFF000000u | rgb;
    for (int yy = y0; yy < y1; ++yy) {
        uint32_t* row = pixels + static_cast<size_t>(yy) * bufW;
        std::fill(row + x0, row + x1, argb);
    }
}

// ---- Frame composition (the single render path) ----
// Everything the frame shows is drawn into g_framePixels here, in order:
//   1. clear color fill
//   2. 2D UI commands (rects/text/boxes/buttons) — software rasterized
//   3. (future) 3D scene composite (SDF/Mesh backends)
static void renderFrame() {
    if (g_framePixels.empty()) return;

    // 1. Clear-color fill.
    const uint32_t argb = 0xFF000000u | g_clearColor;
    std::fill(g_framePixels.begin(), g_framePixels.end(), argb);
}

// ---- Public ABI (core subset — single main entry) ----

extern "C" const char* xraphics_version(void) {
    return "1.3pre-linux";
}

extern "C" int xr_create_window(int width, int height, const char* title) {
    if (g_windowCreated) return 1; // already created

    g_showFps = [](){ const char* v = getenv("XFAWA_SHOW_FPS"); return v && atoi(v) != 0; }();

    // Create the platform (X11 or Win32 — decided by the abstraction).
    g_platform = xgraphics::xrPlatformCreate();
    if (!g_platform) {
        fprintf(stderr, "[xgraphics] xrPlatformCreate failed: unsupported platform\n");
        return 0;
    }

    // Wire event callbacks (platform-neutral VK codes / coordinates).
    xgraphics::XrPlatform::Events ev;
    ev.expose = [](int, int, int, int) { /* repaint happens in xr_end_frame */ };
    ev.key = [](int keyCode, bool pressed) {
        (void)keyCode; (void)pressed;
        // TODO(phase L6): route into the input state (xr_input_key_down/up).
    };
    ev.character = [](char ch) { (void)ch; /* TODO: uiInputChar */ };
    ev.mouseButton = [](int button, bool pressed) { (void)button; (void)pressed; };
    ev.mouseMove = [](int x, int y) { (void)x; (void)y; };
    ev.mouseWheel = [](int delta) { (void)delta; };
    ev.close = []() { /* platform sets its own close flag */ };
    g_platform->setEvents(ev);

    if (!g_platform->createWindow(width, height, title)) {
        XR_LOG("[xgraphics] Window creation failed\n");
        return 0;
    }

    g_renderW = g_platform->windowWidth();
    g_renderH = g_platform->windowHeight();
    g_framePixels.assign(static_cast<size_t>(g_renderW) * g_renderH, 0xFF000000u | g_clearColor);

    // GL context (created inside the platform's createWindow for GLX; query it).
    if (g_platform->createGLContext()) {
        g_platform->setSwapInterval(1);
    }

    g_platform->showWindow();
    g_windowCreated = true;
    XR_LOG("[xgraphics] Window created %dx%d \"%s\" (platform: %s)\n",
           g_renderW, g_renderH, title ? title : "xfawa", g_platform->platformName());
    return 1;
}

extern "C" int xr_show_window(void) {
    if (g_platform) g_platform->showWindow();
    return 1;
}

extern "C" int xr_poll_events(void) {
    if (!g_platform) return 1;
    return g_platform->pollEvents() ? 1 : 0;
}

extern "C" int xr_should_close(void) {
    if (!g_platform) return 1;
    return g_platform->shouldClose() ? 0 : 1;
}

extern "C" int xr_begin_frame(void) {
    return 1;
}

extern "C" int xr_end_frame(void) {
    if (!g_windowCreated || !g_platform) return 0;

    // Compose the frame (platform-independent software rendering).
    renderFrame();

    // Present through the abstraction (platform decides WGL vs GLX vs blit).
    g_platform->present(g_framePixels.data(), g_renderW, g_renderH,
                        0, 0, g_renderW, g_renderH);
    return 1;
}

extern "C" int xr_set_clear_color(unsigned int color) {
    g_clearColor = color & 0xFFFFFF;
    return 1;
}

extern "C" int xr_draw_rect(int x, int y, int w, int h, unsigned int color) {
    if (!g_windowCreated || g_framePixels.empty()) return 0;
    fillRect(g_framePixels.data(), g_renderW, g_renderH, x, y, w, h, color & 0xFFFFFF);
    return 1;
}

// ---- Stubs: ABI surface kept intact for linking; full ports land later ----

extern "C" int xr_draw_text(int x, int y, const char* text, unsigned int color) {
    (void)x; (void)y; (void)text; (void)color;
    // TODO(phase L5): software font rasterizer.
    return 1;
}
extern "C" int xr_draw_button(int x, int y, int w, int h, const char* text, unsigned int color) {
    (void)x; (void)y; (void)w; (void)h; (void)text; (void)color;
    return 1;
}
extern "C" int xr_draw_box(int x, int y, int w, int h, const char* id, const char* text) {
    (void)x; (void)y; (void)w; (void)h; (void)id; (void)text;
    return 1;
}
extern "C" int xr_draw_input(int x, int y, int w, int h, const char* id) {
    (void)x; (void)y; (void)w; (void)h; (void)id;
    return 1;
}
extern "C" int xr_append_box(const char* id, const char* text) {
    (void)id; (void)text;
    return 1;
}
extern "C" int xr_load_style(const char* style) { (void)style; return 1; }
extern "C" int xr_draw_canvas3d(int x, int y, int w, int h, int sceneType, float time,
                                uint32_t color, float rotation) {
    (void)x; (void)y; (void)w; (void)h; (void)sceneType; (void)time; (void)color; (void)rotation;
    return 1;
}
extern "C" int xr_set_canvas3d_auto_animate(int a) { (void)a; return 1; }
extern "C" int xr_clear_canvas3d(void) { return 1; }
extern "C" int xr_add_scene_object(int sceneType, float px, float py, float pz,
                                   float sx, float sy, float sz, uint32_t color, float rotation) {
    (void)sceneType; (void)px; (void)py; (void)pz; (void)sx; (void)sy; (void)sz;
    (void)color; (void)rotation;
    return 1;
}
extern "C" int xr_clear_scene_objects(void) { return 1; }
extern "C" void xr_set_loop_callback(void (*fn)()) { (void)fn; }

// Camera API stubs.
extern "C" int xr_camera_create(float x, float y, float z, float yaw, float pitch, float fov) {
    (void)x; (void)y; (void)z; (void)yaw; (void)pitch; (void)fov; return 1;
}
extern "C" int xr_camera_move(int dir, float dist) { (void)dir; (void)dist; return 1; }
extern "C" int xr_camera_look(float dyaw, float dpitch) { (void)dyaw; (void)dpitch; return 1; }
extern "C" float xr_camera_get_yaw(void) { return 0.0f; }
extern "C" float xr_camera_get_pitch(void) { return 0.0f; }
extern "C" float xr_camera_get_fov(void) { return 0.0f; }
extern "C" float xr_camera_get_pos_x(void) { return 0.0f; }
extern "C" float xr_camera_get_pos_y(void) { return 0.0f; }
extern "C" float xr_camera_get_pos_z(void) { return 0.0f; }
extern "C" int xr_camera_set_yaw(float y) { (void)y; return 1; }
extern "C" int xr_camera_set_pitch(float p) { (void)p; return 1; }
extern "C" int xr_camera_set_fov(float f) { (void)f; return 1; }
extern "C" int xr_camera_set_pos(float x, float y, float z) { (void)x; (void)y; (void)z; return 1; }

// Input API stubs (routed through the abstraction in a later phase).
extern "C" int xr_get_key(int vk) { (void)vk; return 0; }
extern "C" int xr_get_mouse_x(void) { return 0; }
extern "C" int xr_get_mouse_y(void) { return 0; }
extern "C" int xr_get_mouse_dx(void) { return 0; }
extern "C" int xr_get_mouse_dy(void) { return 0; }
extern "C" int xr_get_mouse_button(int b) { (void)b; return 0; }
extern "C" int xr_get_mouse_wheel(void) { return 0; }
extern "C" void xr_input_frame_reset(void) {}
extern "C" void xr_input_key_down(int vk) { (void)vk; }
extern "C" void xr_input_key_up(int vk) { (void)vk; }
extern "C" void xr_input_mouse_button(int b, bool pressed) { (void)b; (void)pressed; }
extern "C" void xr_input_mouse_move(int x, int y) { (void)x; (void)y; }
extern "C" void xr_input_mouse_position_set(int x, int y) { (void)x; (void)y; }
extern "C" void xr_input_mouse_wheel_add(int d) { (void)d; }

// Runtime teardown.
extern "C" void xr_runtime_shutdown(void) {
    if (g_platform) {
        g_platform->destroyWindow();
        delete g_platform;
        g_platform = nullptr;
    }
    g_windowCreated = false;
}
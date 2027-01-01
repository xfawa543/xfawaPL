// xr_input.cpp — platform-neutral input state (S6.2).
// State and getter bodies moved verbatim from xfawa_winrt.cpp. The update
// helpers implement exactly the pre-S6.2 WndProc semantics (including the
// bounds checks and the WM_LBUTTONDOWN no-delta position set). The state is
// single-storage, defined once here with internal linkage.

#include "xr_input.h"

// ---- Single storage (was static in xfawa_winrt.cpp) ----
static bool g_keys[256] = {};             // keyboard state (true = currently pressed)
static int g_mouseX = 0, g_mouseY = 0;    // current mouse position (client coords)
static int g_mouseDx = 0, g_mouseDy = 0;  // mouse delta since last frame
static bool g_mouseLeft = false, g_mouseRight = false, g_mouseMiddle = false;
static int g_mouseWheel = 0;              // accumulated wheel delta

// ---- Queries (existing public ABI, bodies unchanged) ----

extern "C" int xr_get_key(int keyCode) {
    if (keyCode < 0 || keyCode >= 256) return 0;
    return g_keys[keyCode] ? 1 : 0;
}

extern "C" int xr_get_mouse_x() { return g_mouseX; }
extern "C" int xr_get_mouse_y() { return g_mouseY; }
extern "C" int xr_get_mouse_dx() { return g_mouseDx; }
extern "C" int xr_get_mouse_dy() { return g_mouseDy; }

extern "C" int xr_get_mouse_button(int button) {
    if (button == 0) return g_mouseLeft ? 1 : 0;
    if (button == 1) return g_mouseRight ? 1 : 0;
    if (button == 2) return g_mouseMiddle ? 1 : 0;
    return 0;
}

extern "C" int xr_get_mouse_wheel() { return g_mouseWheel; }

// ---- Internal update helpers (pre-S6.2 WndProc semantics, verbatim) ----

void xr_input_key_down(int vk) {
    if (vk >= 0 && vk < 256) g_keys[vk] = true;
}

void xr_input_key_up(int vk) {
    if (vk >= 0 && vk < 256) g_keys[vk] = false;
}

void xr_input_mouse_move(int x, int y) {
    g_mouseDx += (x - g_mouseX);
    g_mouseDy += (y - g_mouseY);
    g_mouseX = x;
    g_mouseY = y;
}

void xr_input_mouse_position_set(int x, int y) {
    g_mouseX = x;
    g_mouseY = y;
}

void xr_input_mouse_button(int button, int down) {
    if (button == 0) g_mouseLeft = down != 0;
    else if (button == 1) g_mouseRight = down != 0;
    else if (button == 2) g_mouseMiddle = down != 0;
}

void xr_input_mouse_wheel_add(int delta) {
    g_mouseWheel += delta;
}

void xr_input_frame_reset() {
    g_mouseDx = 0;
    g_mouseDy = 0;
    g_mouseWheel = 0;
}

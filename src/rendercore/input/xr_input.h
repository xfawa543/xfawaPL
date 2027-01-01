#pragma once
// xr_input.h — platform-neutral input state and API (S6.2).
// Moved verbatim from xfawa_winrt.cpp: keyboard state, mouse position/deltas
// /buttons/wheel. Single storage (defined once in xr_input.cpp), written from
// the message-pump thread (WndProc handlers) and read from the loop callback /
// render path on the same thread — no synchronization, same as the pre-S6.2
// code.
//
// The xr_get_* functions keep their names, parameters, return types and C
// linkage (the compiler-generated code declares these symbols directly).
// The xr_input_* update functions are INTERNAL helpers for the WndProc /
// frame timer — they are not a public stable API.

#ifdef __cplusplus
extern "C" {
#endif

// ---- Queries (existing public ABI, unchanged) ----

// Keyboard: returns 1 if key is currently pressed, 0 otherwise.
// keyCode is a Win32 VK code (e.g. 'W'=0x57, VK_SPACE=0x20, VK_SHIFT=0x10,
// VK_CONTROL=0x11). Out-of-range codes return 0.
int xr_get_key(int keyCode);
// Mouse position (client coordinates).
int xr_get_mouse_x();
int xr_get_mouse_y();
// Mouse delta since last frame (accumulated, reset by xr_input_frame_reset).
int xr_get_mouse_dx();
int xr_get_mouse_dy();
// Mouse buttons: button 0=left, 1=right, 2=middle; other indices return 0.
int xr_get_mouse_button(int button);
// Mouse wheel delta (accumulated since last frame).
int xr_get_mouse_wheel();

// ---- Internal update helpers (WndProc / WM_TIMER only; not public API) ----

// Key state update; out-of-range VK codes are ignored (same bounds check the
// WndProc performed before S6.2).
void xr_input_key_down(int vk);
void xr_input_key_up(int vk);
// WM_MOUSEMOVE semantics: accumulate the delta (new - previous absolute),
// then update the absolute position.
void xr_input_mouse_move(int x, int y);
// WM_LBUTTONDOWN semantics: set the absolute client position WITHOUT touching
// the accumulated deltas (pre-S6.2 click behaviour preserved).
void xr_input_mouse_position_set(int x, int y);
// Mouse button update: 0=left, 1=right, 2=middle; other indices are ignored.
void xr_input_mouse_button(int button, int down);
// WM_MOUSEWHEEL semantics: accumulate the raw wheel delta.
void xr_input_mouse_wheel_add(int delta);
// WM_TIMER end-of-frame reset: clears dx/dy/wheel exactly once per frame.
void xr_input_frame_reset();

#ifdef __cplusplus
}
#endif

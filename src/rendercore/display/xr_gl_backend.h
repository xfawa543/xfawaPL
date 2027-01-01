#pragma once
// xr_gl_backend.h - OpenGL texture upload display backend
// Replace this file to swap display backend (e.g. D3D11, Vulkan, GDI fallback)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdint>

#ifdef __cplusplus
extern "C" {
#endif

// Initialize OpenGL context on the given window. Call once after window creation.
int xr_gl_init(HWND window);

// Upload pixel buffer (RGBA/BGRA uint32_t) and draw as texture at (x, y) on DC.
// pixels must be width*height uint32_t values.
int xr_gl_paint(HDC dc, HWND window, const uint32_t* pixels, int x, int y, int width, int height);

// Cleanup OpenGL resources. Call on WM_DESTROY.
void xr_gl_cleanup(HWND window);

#ifdef __cplusplus
}
#endif

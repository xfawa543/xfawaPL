#pragma once
// XrPlatformWin32.h — Win32 adaptation of the platform handle abstraction
// (see IRenderBackend.h for the handle contract). This is the Windows adapter
// header: it is the ONLY renderer header that maps the opaque handles to
// Win32 types. Non-Windows platform adapters provide their own equivalent
// header (e.g. XrPlatformX11.h / XrPlatformAndroid.h) instead.
//
// Mapping:
//   XrWindowHandle  <-> HWND   (platform window object)
//   XrSurfaceHandle <-> HDC    (presentable drawing surface of the window)
//
// Ownership / lifetime: the platform layer (window subsystem, e.g.
// xfawa_winrt.cpp) creates and destroys both the window and its surface. A
// backend only borrows the handles for the duration of the Init/Present calls
// and must revalidate before any deferred use (OpenGLBackend keeps HWND/HDC
// members obtained at Init and releases them at Shutdown).

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "IRenderBackend.h"

// HWND -> opaque window handle
inline XrWindowHandle XrWrapWindowHandle(HWND window) {
    return reinterpret_cast<XrWindowHandle>(window);
}

// opaque window handle -> HWND
inline HWND XrUnwrapWindowHandle(XrWindowHandle window) {
    return reinterpret_cast<HWND>(window);
}

// HDC -> opaque surface handle
inline XrSurfaceHandle XrWrapSurfaceHandle(HDC surface) {
    return reinterpret_cast<XrSurfaceHandle>(surface);
}

// opaque surface handle -> HDC
inline HDC XrUnwrapSurfaceHandle(XrSurfaceHandle surface) {
    return reinterpret_cast<HDC>(surface);
}

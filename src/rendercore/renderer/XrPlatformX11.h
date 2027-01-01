#pragma once
// XrPlatformX11.h — X11 adaptation of the platform handle abstraction.
// This is the Linux adapter header: the ONLY renderer header that maps the
// opaque handles to Xlib types on Linux. (The Windows adapter is
// XrPlatformWin32.h, which is NOT part of the Linux build.)
//
// Deliberately self-contained: defines the opaque handle types locally so the
// Linux xgraphics build does not pull in the closed-source renderer core
// (IRenderBackend.h / RenderTypes.h / RenderInfo.h).
//
// Mapping:
//   XrWindowHandle  <-> Window   (X11 window object)
//   XrSurfaceHandle <-> Drawable (presentable drawing surface)

#include <X11/Xlib.h>

#include <cstdint>

// Opaque handle types (same contract as IRenderBackend.h; void*-based so the
// renderer core never sees Xlib types).
struct XrX11NativeWindow;
struct XrX11NativeSurface;
using XrWindowHandle  = XrX11NativeWindow*;
using XrSurfaceHandle = XrX11NativeSurface*;

// X11 Window -> opaque window handle
inline XrWindowHandle XrWrapWindowHandle(Window window) {
    return reinterpret_cast<XrWindowHandle>(static_cast<uintptr_t>(window));
}

// opaque window handle -> X11 Window
inline Window XrUnwrapWindowHandle(XrWindowHandle window) {
    return static_cast<Window>(reinterpret_cast<uintptr_t>(window));
}

// X11 Drawable -> opaque surface handle
inline XrSurfaceHandle XrWrapSurfaceHandle(Drawable surface) {
    return reinterpret_cast<XrSurfaceHandle>(static_cast<uintptr_t>(surface));
}

// opaque surface handle -> X11 Drawable
inline Drawable XrUnwrapSurfaceHandle(XrSurfaceHandle surface) {
    return static_cast<Drawable>(reinterpret_cast<uintptr_t>(surface));
}
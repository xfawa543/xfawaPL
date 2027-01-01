#pragma once
// xr_ui_gdi.h — GDI paint layer for the UI command stores (S6.3b).
//
// Moved verbatim from xfawa_winrt.cpp: the per-command painters
// (paintRect/paintText/paintButton/paintBox/paintInput), the GDI text
// measurement helper (calculateTextHeight) and the shared UI font cache.
//
// Resource ownership (unchanged from the pre-S6.3b code):
//   - Brushes / pens / clip regions used by the painters are created and
//     deleted within the same call; DC selections are restored before return.
//     No cross-call GDI state is kept by the painters.
//   - The UI font (uiGetFont) is lazily created once (3-step fallback:
//     default → SimSun → Microsoft YaHei), held by this module for the
//     process lifetime and never deleted — identical to the previous
//     WM_PAINT static. Callers only SelectObject it into their DC.
//   - Creation failure of the font falls through to the next candidate;
//     if all three fail, callers keep the DC default font (pre-existing
//     behaviour, unchanged).
//
// The DIB cache, background brush (g_clearColor), the composition loops,
// the FPS overlay and paintCanvas3D remain in xfawa_winrt.cpp.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>

struct XRRectCommand;
struct XRTextCommand;
struct XRButtonCommand;
struct XRBoxCommand;
struct XRInputCommand;

// Per-command painters (draw one command onto the given DC). The DC's
// currently selected font is used for text output.
void paintRect(HDC dc, const XRRectCommand& rect);
void paintText(HDC dc, const XRTextCommand& text);
void paintButton(HDC dc, const XRButtonCommand& button);
void paintBox(HDC dc, const XRBoxCommand& box);
void paintInput(HDC dc, const XRInputCommand& input);

// GDI text measurement (DrawTextA DT_CALCRECT; uses the DC's current font).
int calculateTextHeight(HDC dc, const std::string& text, int width);

// Shared UI font (lazy creation with the original fallback chain).
HFONT uiGetFont();

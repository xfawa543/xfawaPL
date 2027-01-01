#pragma once
// xr_ui.h — UI command store, styles and platform-neutral UI logic (S6.3a).
//
// Owns (single storage, defined in xr_ui.cpp):
//   - the UI command stores (rects / texts / buttons / boxes / inputs)
//   - the style table + XSS style-file parsing
//   - button animation state updates and pure-geometry hit tests
//   - the xr_draw_* command-queue API (C ABI unchanged)
//
// The command data is Win32-typed (COLORREF colors, DWORD animation times,
// HWND field on the input command) because the paint side (WM_PAINT, still in
// xfawa_winrt.cpp) consumes it directly; this module therefore includes
// windows.h for the TYPES but performs no GDI drawing: no HDC parameter, no
// brush/font/text output lives here.
//
// Deliberately NOT moved (still in xfawa_winrt.cpp, see S6.3a report):
//   - GDI paint helpers (paintRect/paintText/paintButton/paintBox/paintInput)
//   - calculateTextHeight (DrawTextA measurement, HDC)
//   - g_clearColor + xr_set_clear_color (paint-side background state)
//   - xr_append_box (mixes store mutation with InvalidateRect/UpdateWindow)
//
// The stores are exposed as extern globals so the existing WM_PAINT paint
// loops and WndProc hit-testing keep working unchanged; xfawa_winrt.cpp is
// the only consumer.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>
#include <vector>

// ---- UI data structures (moved verbatim from xfawa_winrt.cpp) ----

// Animation data structure
struct XRAnimation {
    int initialValue = 0;     // Initial value (pixels)
    int targetValue = 0;      // Target value (pixels)
    int currentValue = 0;     // Current value
    bool active = false;      // Is active
    float progress = 0.0f;    // Animation progress (0.0 - 1.0)
    int duration = 1000;      // Animation duration (milliseconds)
    DWORD startTime = 0;      // Start time
};

// Animation trigger structure
struct XRAnimationTrigger {
    std::string type;  // "window-click", "key-click", "button-click"

    // window-click parameters
    int windowClickX = 0;
    int windowClickY = 0;
    int windowClickWidth = 0;
    int windowClickHeight = 0;
    bool windowClickFullArea = true;  // Trigger on any window click

    // key-click parameters
    std::string keyName;

    // button-click parameters
    std::string buttonNamespace;
};

struct XRButtonStyle {
    COLORREF backgroundColor = RGB(128, 128, 128);
    COLORREF textColor = RGB(0, 0, 0);
    COLORREF borderColor = RGB(0, 0, 0);
    int borderRadius = 0;
    int borderWidth = 0;
    XRAnimation xAnimation;      // X-axis animation
    XRAnimation yAnimation;      // Y-axis animation
    XRAnimation widthAnimation;  // Width animation
    XRAnimation heightAnimation; // Height animation
    std::vector<XRAnimationTrigger> triggers;  // Animation triggers
};

struct XRStyleTable {
    XRButtonStyle button;
};

struct XRRectCommand {
    int x;
    int y;
    int width;
    int height;
    COLORREF color;
};

struct XRTextCommand {
    int x;
    int y;
    std::string text;
    COLORREF color;
    XRAnimation xAnimation;
    XRAnimation yAnimation;
};

struct XRButtonCommand {
    int x;
    int y;
    int width;
    int height;
    int initialX;  // Initial position (for identification)
    int initialY;  // Initial position (for identification)
    std::string text;
    std::string namespace_;  // Button namespace for trigger identification
    XRButtonStyle style;
    void (*handler)() = nullptr;
    XRAnimation xAnimation;
    XRAnimation yAnimation;
    XRAnimation widthAnimation;
    XRAnimation heightAnimation;
    std::vector<XRAnimationTrigger> triggers;  // Animation triggers
};

struct XRBoxCommand {
    std::string id;
    int x;
    int y;
    int width;
    int height;
    std::string text;
    int scrollOffset = 0;
    XRAnimation xAnimation;
    XRAnimation yAnimation;
    XRAnimation widthAnimation;
    XRAnimation heightAnimation;
};

struct XRInputCommand {
    std::string id;
    std::string varName;
    int x;
    int y;
    int width;
    int height;
    std::string text;
    bool focused = false;
    HWND hwnd = nullptr;
    XRAnimation xAnimation;
    XRAnimation yAnimation;
    XRAnimation widthAnimation;
    XRAnimation heightAnimation;
    std::string animationTrigger;  // "window-click" or "button-click"
    bool animationOnWindowClick = false;
    bool animationOnButtonClick = false;
};

// ---- UI state stores (single definitions in xr_ui.cpp; consumed directly by
// the WM_PAINT paint loops and WndProc hit-testing in xfawa_winrt.cpp) ----
extern XRStyleTable g_styles;
extern std::vector<XRRectCommand> g_rects;
extern std::vector<XRTextCommand> g_texts;
extern std::vector<XRButtonCommand> g_buttons;
extern std::vector<XRBoxCommand> g_boxes;
extern std::vector<XRInputCommand> g_inputs;

// ---- Command-queue API (existing C ABI, unchanged) ----
extern "C" int xr_draw_rect(int x, int y, int width, int height, unsigned int color);
extern "C" int xr_draw_text(int x, int y, const char* text, unsigned int color);
extern "C" int xr_draw_button(int x, int y, int width, int height, const char* text, void (*handler)());
extern "C" int xr_draw_box(int x, int y, int width, int height, const char* id, const char* text);
extern "C" const char* xr_draw_input(int x, int y, int width, int height, const char* id, const char* varName);
extern "C" int xr_load_style(const char* path);

// ---- Internal UI helpers (used by xfawa_winrt.cpp; not public API) ----

// Style helpers.
void uiApplyDefaultStyles();
// Advances button animation state once per frame (WM_PAINT calls this).
void uiUpdateButtonAnimations();
// Applies animation results to a button's geometry (WM_PAINT calls this).
void uiApplyButtonAnimation(XRButtonCommand& button);
// Batch-applies animation results to all buttons' geometry, in g_buttons
// order, by deleging to uiApplyButtonAnimation per button (S6.5i: moved
// the WM_PAINT per-button apply call into xr_ui). No animation advance,
// no state reset — pure application of already-computed results. The
// caller must invoke this inside the GDI paint gate so that frames where
// the mesh path covers the window keep skipping geometry application.
void uiApplyButtonAnimationsForPaint();
// Pure-geometry hit tests (WndProc click handling).
bool uiPointInButton(const XRButtonCommand& button, int x, int y);

// ---- Button trigger activation (S6.5h: consolidated from WndProc) ----
// These operate on g_buttons and are called from the message pump thread.

// Handler function pointer type (matches XRButtonCommand::handler).
typedef void (*XrButtonHandlerFn)();

// Attempts button-click trigger activation on the button at (x,y).
// Reverse iterates (topmost first). On hit: activates button-click triggers
// (4 animation channels) and sets *outHandler to the button's handler
// (may be nullptr). Returns true when a button was hit (regardless of
// whether any button-click trigger was present — same as the pre-S6.5h
// inline code, which always returned 0 for a hit button).
bool uiActivateButtonClickTriggers(int x, int y, XrButtonHandlerFn* outHandler);

// Activates window-click triggers on all buttons whose window-click
// trigger area contains (x,y). Forward iterates; may activate multiple
// buttons. Full-area triggers always activate; area triggers activate
// when the click falls within the specified rect.
void uiActivateWindowClickTriggers(int x, int y);

// Activates key-click triggers matching the given character on all
// buttons. Forward iterates; may activate multiple buttons. The caller
// performs the VK-to-character conversion (A-Z only) before calling.
void uiActivateKeyClickTriggers(char keyChar);
bool uiPointInBox(const XRBoxCommand& box, int x, int y);
// Store lookups (xr_append_box in xfawa_winrt.cpp uses the box variant).
XRBoxCommand* uiFindBoxById(const std::string& id);
// Finds the first box whose rect contains (x,y); returns a mutable pointer
// for the caller to measure text via GDI, or null when no box contains it.
XRBoxCommand* uiFindBoxAt(int x, int y);
// Appends text to the box with the given ID (adds "\r\n" separator when
// existing text is non-empty). Returns true when the box was found and
// text was appended.
bool uiAppendBoxText(const std::string& id, const std::string& text);
// Scrolls the given box by the wheel delta, clamped to
// [0, max(0, textHeight - (box.height - 16))]. Returns true when the scroll
// offset was actually updated (overflow condition met). The caller
// pre-computes textHeight via GDI (calculateTextHeight).
bool uiScrollBox(XRBoxCommand& box, int delta, int textHeight);
XRInputCommand* uiFindInputById(const std::string& id);

// ---- Input-field state mutations (S6.5e: consolidated from WndProc) ----
// These operate on g_inputs and are called from the message pump thread only.

// Clears focused on every input command.
void uiInputClearFocus();
// Sets focused=true on the topmost input whose rect contains (x,y).
// Returns true when an input was hit (caller should invalidate).
bool uiInputFocusAt(int x, int y);
// Dispatches a WM_CHAR payload to the focused input: '\b' pops (if
// non-empty), 32..126 appends. Returns true when a focused input consumed
// the character (caller should invalidate regardless of whether text
// changed - same as the pre-S6.5e inline code).
bool uiInputChar(char ch);
// Performs backspace on the focused input (pops last char if non-empty).
// Returns true when a character was actually removed (caller should
// invalidate).
bool uiInputBackspace();

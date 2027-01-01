// xr_ui_gdi.cpp — GDI paint layer for the UI command stores (S6.3b).
// Bodies moved verbatim from xfawa_winrt.cpp. Every GDI object created by a
// painter is deleted within the same call and DC selections are restored, so
// the painters keep no cross-call state; the UI font is the only held
// resource (process-lifetime, never deleted — same as the pre-S6.3b static).

#include "xr_ui_gdi.h"
#include "xr_ui.h"

#include <algorithm>
#include <vector>

void paintRect(HDC dc, const XRRectCommand& rect) {
    HBRUSH brush = CreateSolidBrush(rect.color);
    RECT area{rect.x, rect.y, rect.x + rect.width, rect.y + rect.height};
    FillRect(dc, &area, brush);
    DeleteObject(brush);
    // Draw a contrasting border so rects are visible even when fill matches background
    HPEN pen = CreatePen(PS_SOLID, 1, RGB(0, 0, 0));
    HGDIOBJ oldPen = SelectObject(dc, pen);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, rect.x, rect.y, rect.x + rect.width, rect.y + rect.height);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(pen);
}

void paintText(HDC dc, const XRTextCommand& text) {
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, text.color);

    // Convert to wide string for Unicode support
    int len = MultiByteToWideChar(CP_UTF8, 0, text.text.c_str(), -1, nullptr, 0);
    if (len > 0) {
        std::vector<wchar_t> wstr(len);
        MultiByteToWideChar(CP_UTF8, 0, text.text.c_str(), -1, wstr.data(), len);
        TextOutW(dc, text.x, text.y, wstr.data(), len - 1);
    }
}

void paintButton(HDC dc, const XRButtonCommand& button) {
    RECT rect{button.x, button.y, button.x + button.width, button.y + button.height};

    HBRUSH brush = CreateSolidBrush(button.style.backgroundColor);
    HPEN pen = CreatePen(PS_SOLID, std::max(1, button.style.borderWidth), button.style.borderColor);
    HGDIOBJ oldBrush = SelectObject(dc, brush);
    HGDIOBJ oldPen = SelectObject(dc, pen);

    if (button.style.borderRadius > 0) {
        RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, button.style.borderRadius, button.style.borderRadius);
    } else {
        Rectangle(dc, rect.left, rect.top, rect.right, rect.bottom);
    }

    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);

    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, button.style.textColor);

    // Convert to wide string for Unicode support
    int len = MultiByteToWideChar(CP_UTF8, 0, button.text.c_str(), -1, nullptr, 0);
    if (len > 0) {
        std::vector<wchar_t> wstr(len);
        MultiByteToWideChar(CP_UTF8, 0, button.text.c_str(), -1, wstr.data(), len);
        DrawTextW(dc, wstr.data(), -1, &rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
}

void paintBox(HDC dc, const XRBoxCommand& box) {
    RECT outer{box.x, box.y, box.x + box.width, box.y + box.height};
    HBRUSH brush = CreateSolidBrush(RGB(240, 240, 240));
    HGDIOBJ oldBrush = SelectObject(dc, brush);
    HGDIOBJ oldPen = SelectObject(dc, GetStockObject(BLACK_PEN));
    Rectangle(dc, outer.left, outer.top, outer.right, outer.bottom);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(brush);

    HRGN oldClipRegion = CreateRectRgn(0, 0, 0, 0);
    int hadClipRegion = GetClipRgn(dc, oldClipRegion);

    HRGN boxClipRegion = CreateRectRgn(outer.left + 1, outer.top + 1, outer.right - 1, outer.bottom - 1);
    SelectClipRgn(dc, boxClipRegion);

    RECT inner{
        outer.left + 8,
        outer.top + 8 - box.scrollOffset,
        std::max(outer.left + 8, outer.right - 8),
        outer.top + 8 - box.scrollOffset + 10000
    };
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(0, 0, 0));

    // Convert to wide string for Unicode support
    int len = MultiByteToWideChar(CP_UTF8, 0, box.text.c_str(), -1, nullptr, 0);
    if (len > 0) {
        std::vector<wchar_t> wstr(len);
        MultiByteToWideChar(CP_UTF8, 0, box.text.c_str(), -1, wstr.data(), len);
        DrawTextW(dc, wstr.data(), -1, &inner, DT_LEFT | DT_TOP | DT_WORDBREAK);
    }

    if (hadClipRegion == 1) {
        SelectClipRgn(dc, oldClipRegion);
    } else {
        SelectClipRgn(dc, nullptr);
    }
    DeleteObject(oldClipRegion);
    DeleteObject(boxClipRegion);
}

void paintInput(HDC dc, const XRInputCommand& input) {
    RECT outer{input.x, input.y, input.x + input.width, input.y + input.height};
    HBRUSH brush = CreateSolidBrush(RGB(255, 255, 255));
    HPEN pen = CreatePen(PS_SOLID, 1, input.focused ? RGB(0, 0, 0) : RGB(128, 128, 128));
    HGDIOBJ oldBrush = SelectObject(dc, brush);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    Rectangle(dc, outer.left, outer.top, outer.right, outer.bottom);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);

    RECT inner{outer.left + 4, outer.top + 4, outer.right - 4, outer.bottom - 4};
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(0, 0, 0));
    std::string displayText = input.text;
    if (input.focused) {
        displayText += "|";
    }

    // Convert to wide string for Unicode support
    int len = MultiByteToWideChar(CP_UTF8, 0, displayText.c_str(), -1, nullptr, 0);
    if (len > 0) {
        std::vector<wchar_t> wstr(len);
        MultiByteToWideChar(CP_UTF8, 0, displayText.c_str(), -1, wstr.data(), len);
        DrawTextW(dc, wstr.data(), -1, &inner, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
}

int calculateTextHeight(HDC dc, const std::string& text, int width) {
    RECT rect{0, 0, width, 0};
    DrawTextA(dc, text.c_str(), -1, &rect, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_CALCRECT);
    return rect.bottom - rect.top;
}

// Shared UI font: lazily created once with the original 3-step fallback,
// held for the process lifetime, never deleted (pre-S6.3b behaviour).
HFONT uiGetFont() {
    static HFONT g_cachedFont = nullptr;
    if (!g_cachedFont) {
        g_cachedFont = CreateFontW(
            16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE, NULL);
        if (!g_cachedFont) {
            g_cachedFont = CreateFontW(16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"SimSun");
        }
        if (!g_cachedFont) {
            g_cachedFont = CreateFontW(16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei");
        }
    }
    return g_cachedFont;
}

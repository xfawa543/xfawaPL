// xr_ui.cpp — UI command store, styles and platform-neutral UI logic (S6.3a).
// Code moved verbatim from xfawa_winrt.cpp. Single storage for all UI command
// stores and the style table. This file performs no GDI drawing; the Win32
// API uses here are limited to animation timing (GetTickCount), debug output
// (OutputDebugStringA) and style-path resolution (GetModuleFileNameA).

#include "xr_ui.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>

#include <filesystem>

// Runtime log flag (defined in xfawa_winrt.cpp; same extern pattern the
// OpenCL backend uses).
extern bool g_xrLogEnabled;

// ---- UI state stores (single definitions; extern-declared in xr_ui.h) ----
XRStyleTable g_styles;
std::vector<XRRectCommand> g_rects;
std::vector<XRTextCommand> g_texts;
std::vector<XRButtonCommand> g_buttons;
std::vector<XRBoxCommand> g_boxes;
std::vector<XRInputCommand> g_inputs;

// ---- String / parse helpers (moved verbatim) ----

static std::string trim(const std::string& input) {
    size_t start = 0;
    while (start < input.size() && std::isspace(static_cast<unsigned char>(input[start]))) {
        ++start;
    }

    size_t end = input.size();
    while (end > start && std::isspace(static_cast<unsigned char>(input[end - 1]))) {
        --end;
    }

    return input.substr(start, end - start);
}

static std::string stripQuotes(const std::string& input) {
    if (input.size() >= 2 && input.front() == '"' && input.back() == '"') {
        return input.substr(1, input.size() - 2);
    }
    return input;
}

static COLORREF parseColor(const std::string& raw, COLORREF fallback) {
    std::string value = trim(raw);
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });

    if (value == "red") return RGB(255, 0, 0);
    if (value == "green") return RGB(0, 255, 0);
    if (value == "blue") return RGB(0, 0, 255);
    if (value == "white") return RGB(255, 255, 255);
    if (value == "black") return RGB(0, 0, 0);
    if (value == "gray" || value == "grey") return RGB(128, 128, 128);
    if (value == "yellow") return RGB(255, 255, 0);
    if (value == "cyan") return RGB(0, 255, 255);
    if (value == "magenta") return RGB(255, 0, 255);
    if (!value.empty() && value[0] == '#' && value.size() == 7) {
        int red = std::stoi(value.substr(1, 2), nullptr, 16);
        int green = std::stoi(value.substr(3, 2), nullptr, 16);
        int blue = std::stoi(value.substr(5, 2), nullptr, 16);
        return RGB(red, green, blue);
    }

    return fallback;
}

// Parse animation syntax: animation(initialValue, targetValue)
static XRAnimation parseAnimation(const std::string& value) {
    XRAnimation anim;

    // Find animation keyword
    if (value.find("animation(") == std::string::npos) {
        return anim;
    }

    // Extract parameters inside parentheses
    size_t start = value.find('(');
    size_t end = value.find(')');
    if (start == std::string::npos || end == std::string::npos || end <= start) {
        return anim;
    }

    std::string params = value.substr(start + 1, end - start - 1);

    // Split parameters (separated by comma)
    size_t comma = params.find(',');
    if (comma == std::string::npos) {
        return anim;
    }

    std::string initVal = trim(params.substr(0, comma));
    std::string targetVal = trim(params.substr(comma + 1));

    // Parse values
    anim.initialValue = std::stoi(initVal);
    anim.targetValue = std::stoi(targetVal);
    anim.currentValue = anim.initialValue;
    anim.active = false;  // Don't auto-activate - wait for trigger
    anim.progress = 0.0f;

    return anim;
}

// Resolve a style file path: try as given, then relative to the executable
// directory. NOTE (S6.3a): this helper uses GetModuleFileNameA — a Windows
// path-resolution dependency inside the style loader; a future platform
// adapter would replace this single helper.
static std::filesystem::path resolveStylePath(const std::string& input) {
    std::filesystem::path requested(input);
    if (std::filesystem::exists(requested)) {
        return requested;
    }

    char modulePath[MAX_PATH] = {};
    DWORD length = GetModuleFileNameA(nullptr, modulePath, MAX_PATH);
    if (length > 0 && length < MAX_PATH) {
        std::filesystem::path exeDir(modulePath);
        exeDir = exeDir.parent_path();
        std::filesystem::path candidate = exeDir / requested;
        if (std::filesystem::exists(candidate)) {
            return candidate;
        }
    }

    return requested;
}

void uiApplyDefaultStyles() {
    g_styles = XRStyleTable{};
    g_styles.button.backgroundColor = RGB(128, 128, 128);
    g_styles.button.textColor = RGB(0, 0, 0);
    g_styles.button.borderColor = RGB(0, 0, 0);
    g_styles.button.borderRadius = 0;
    g_styles.button.borderWidth = 0;
}

static bool parseXssFile(const std::filesystem::path& path) {
    std::ifstream file(path);
    if (!file.is_open()) {
        return false;
    }

    uiApplyDefaultStyles();

    bool inButtonBlock = false;
    bool inTriggerBlock = false;
    std::string line;

    // Debug: log file parsing
    static FILE* parseLog = nullptr;
    if (!parseLog && g_xrLogEnabled) {
        parseLog = fopen("xss_parse_debug.log", "w");
        if (parseLog) {
            fprintf(parseLog, "=== XSS Parse Debug ===\n");
            fprintf(parseLog, "Parsing file: %s\n", path.string().c_str());
            fflush(parseLog);
        }
    }

    while (std::getline(file, line)) {
        size_t commentPos = line.find("//");
        if (commentPos != std::string::npos) {
            line.erase(commentPos);
        }

        line = trim(line);
        if (line.empty()) {
            continue;
        }

        if (!inButtonBlock) {
            if (line == "button{" || line == "button {") {
                inButtonBlock = true;
                if (parseLog) {
                    fprintf(parseLog, "\nFound button block\n");
                    fflush(parseLog);
                }
            }
            continue;
        }

        // Handle trigger block
        if (line == "animation-trigger{" || line == "animation-trigger {") {
            inTriggerBlock = true;
            if (parseLog) {
                fprintf(parseLog, "  Found animation-trigger block\n");
                fflush(parseLog);
            }
            continue;
        }

        if (inTriggerBlock && line == "}") {
            inTriggerBlock = false;
            continue;
        }

        if (inButtonBlock && !inTriggerBlock && line == "}") {
            inButtonBlock = false;
            continue;
        }

        // Parse trigger conditions inside trigger block
        if (inTriggerBlock) {
            // Parse window-click(x, y, width, height) or window-click()
            if (line.find("window-click") == 0) {
                XRAnimationTrigger trigger;
                trigger.type = "window-click";

                size_t start = line.find('(');
                size_t end = line.find(')');
                if (start != std::string::npos && end != std::string::npos && end > start) {
                    std::string params = line.substr(start + 1, end - start - 1);
                    params = trim(params);

                    if (!params.empty()) {
                        // Parse x, y, width, height
                        std::vector<int> values;
                        std::istringstream iss(params);
                        std::string token;
                        while (std::getline(iss, token, ',')) {
                            values.push_back(std::stoi(trim(token)));
                        }
                        if (values.size() >= 4) {
                            trigger.windowClickX = values[0];
                            trigger.windowClickY = values[1];
                            trigger.windowClickWidth = values[2];
                            trigger.windowClickHeight = values[3];
                            trigger.windowClickFullArea = false;
                        }
                    }
                }

                g_styles.button.triggers.push_back(trigger);
                if (parseLog) {
                    fprintf(parseLog, "    Added trigger: window-click\n");
                    fflush(parseLog);
                }
            }
            // Parse key-click: "keyName"
            else if (line.find("key-click:") == 0) {
                XRAnimationTrigger trigger;
                trigger.type = "key-click";

                size_t colon = line.find(':');
                std::string value = trim(line.substr(colon + 1));
                // Remove quotes
                if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
                    value = value.substr(1, value.size() - 2);
                }
                trigger.keyName = value;

                g_styles.button.triggers.push_back(trigger);
                if (parseLog) {
                    fprintf(parseLog, "    Added trigger: key-click \"%s\"\n", trigger.keyName.c_str());
                    fflush(parseLog);
                }
            }
            // Parse button-click: "namespace"
            else if (line.find("button-click:") == 0) {
                XRAnimationTrigger trigger;
                trigger.type = "button-click";

                size_t colon = line.find(':');
                std::string value = trim(line.substr(colon + 1));
                // Remove quotes
                if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
                    value = value.substr(1, value.size() - 2);
                }
                trigger.buttonNamespace = value;

                g_styles.button.triggers.push_back(trigger);
                if (parseLog) {
                    fprintf(parseLog, "    Added trigger: button-click \"%s\"\n", trigger.buttonNamespace.c_str());
                    fflush(parseLog);
                }
            }
            // Parse animation properties inside trigger block (not auto-activated)
            else {
                size_t colon = line.find(':');
                if (colon != std::string::npos) {
                    std::string key = trim(line.substr(0, colon));
                    std::string value = trim(line.substr(colon + 1));
                    if (!value.empty() && value.back() == ';') {
                        value.pop_back();
                        value = trim(value);
                    }

                    if (key == "x-animation") {
                        g_styles.button.xAnimation = parseAnimation(value);
                        // Don't auto-activate - wait for trigger
                        if (parseLog) {
                            fprintf(parseLog, "    x-animation: %d -> %d (triggered)\n",
                                    g_styles.button.xAnimation.initialValue,
                                    g_styles.button.xAnimation.targetValue);
                            fflush(parseLog);
                        }
                    } else if (key == "y-animation") {
                        g_styles.button.yAnimation = parseAnimation(value);
                        if (parseLog) {
                            fprintf(parseLog, "    y-animation: %d -> %d (triggered)\n",
                                    g_styles.button.yAnimation.initialValue,
                                    g_styles.button.yAnimation.targetValue);
                            fflush(parseLog);
                        }
                    } else if (key == "width-animation") {
                        g_styles.button.widthAnimation = parseAnimation(value);
                        if (parseLog) {
                            fprintf(parseLog, "    width-animation: %d -> %d (triggered)\n",
                                    g_styles.button.widthAnimation.initialValue,
                                    g_styles.button.widthAnimation.targetValue);
                            fflush(parseLog);
                        }
                    } else if (key == "height-animation") {
                        g_styles.button.heightAnimation = parseAnimation(value);
                        if (parseLog) {
                            fprintf(parseLog, "    height-animation: %d -> %d (triggered)\n",
                                    g_styles.button.heightAnimation.initialValue,
                                    g_styles.button.heightAnimation.targetValue);
                            fflush(parseLog);
                        }
                    }
                }
            }
            continue;
        }

        // Parse normal properties outside trigger block
        size_t colon = line.find(':');
        if (colon == std::string::npos) {
            continue;
        }

        std::string key = trim(line.substr(0, colon));
        std::string value = trim(line.substr(colon + 1));
        if (!value.empty() && value.back() == ';') {
            value.pop_back();
            value = trim(value);
        }

        if (key == "background-color") {
            g_styles.button.backgroundColor = parseColor(value, g_styles.button.backgroundColor);
        } else if (key == "text-color") {
            g_styles.button.textColor = parseColor(value, g_styles.button.textColor);
        } else if (key == "border-radius") {
            g_styles.button.borderRadius = std::max(0, std::stoi(value));
        } else if (key == "border-width") {
            g_styles.button.borderWidth = std::max(0, std::stoi(value));
        } else if (key == "border-color") {
            g_styles.button.borderColor = parseColor(value, g_styles.button.borderColor);
        } else if (key == "x-animation") {
            g_styles.button.xAnimation = parseAnimation(value);
            // Animation outside trigger block = auto-trigger on load
            g_styles.button.xAnimation.active = true;
            if (parseLog) {
                fprintf(parseLog, "  x-animation: %d -> %d (auto-trigger)\n",
                        g_styles.button.xAnimation.initialValue,
                        g_styles.button.xAnimation.targetValue);
                fflush(parseLog);
            }
        } else if (key == "y-animation") {
            g_styles.button.yAnimation = parseAnimation(value);
            g_styles.button.yAnimation.active = true;
            if (parseLog) {
                fprintf(parseLog, "  y-animation: %d -> %d (auto-trigger)\n",
                        g_styles.button.yAnimation.initialValue,
                        g_styles.button.yAnimation.targetValue);
                fflush(parseLog);
            }
        } else if (key == "width-animation") {
            g_styles.button.widthAnimation = parseAnimation(value);
            g_styles.button.widthAnimation.active = true;
            if (parseLog) {
                fprintf(parseLog, "  width-animation: %d -> %d (auto-trigger)\n",
                        g_styles.button.widthAnimation.initialValue,
                        g_styles.button.widthAnimation.targetValue);
                fflush(parseLog);
            }
        } else if (key == "height-animation") {
            g_styles.button.heightAnimation = parseAnimation(value);
            g_styles.button.heightAnimation.active = true;
            if (parseLog) {
                fprintf(parseLog, "  height-animation: %d -> %d (auto-trigger)\n",
                        g_styles.button.heightAnimation.initialValue,
                        g_styles.button.heightAnimation.targetValue);
                fflush(parseLog);
            }
        }
    }

    return true;
}

// Animation execution engine - update animation state
static void updateAnimation(XRAnimation& anim) {
    if (!anim.active) {
        return;
    }

    // If first time starting, record start time
    if (anim.startTime == 0) {
        anim.startTime = GetTickCount();
        // Debug output when animation starts
        if (g_xrLogEnabled) {
            char debugMsg[256];
            snprintf(debugMsg, sizeof(debugMsg),
                     "[Animation] Started: %d -> %d (duration: %dms)\n",
                     anim.initialValue, anim.targetValue, anim.duration);
            OutputDebugStringA(debugMsg);
        }
    }

    // Calculate elapsed time
    DWORD currentTime = GetTickCount();
    DWORD elapsed = currentTime - anim.startTime;

    // Calculate progress (0.0 - 1.0)
    anim.progress = static_cast<float>(elapsed) / static_cast<float>(anim.duration);

    // Limit progress to 0.0-1.0 range
    if (anim.progress >= 1.0f) {
        anim.progress = 1.0f;
        anim.currentValue = anim.targetValue;
        anim.active = false; // Animation complete
        // Debug output when animation completes
        if (g_xrLogEnabled) {
            char debugMsg[256];
            snprintf(debugMsg, sizeof(debugMsg),
                     "[Animation] Completed: final value = %d\n",
                     anim.currentValue);
            OutputDebugStringA(debugMsg);
        }
    } else {
        // Linear interpolation to calculate current value
        anim.currentValue = anim.initialValue +
            static_cast<int>((anim.targetValue - anim.initialValue) * anim.progress);
    }
}

void uiUpdateButtonAnimations() {
    static FILE* logFile = nullptr;
    static int frameCount = 0;

    // Open log file on first call
    if (!logFile && g_xrLogEnabled) {
        logFile = fopen("animation_debug.log", "w");
        if (logFile) {
            fprintf(logFile, "=== Animation Debug Log ===\n");
            fflush(logFile);
        }
    }

    frameCount++;

    // Log button count every 10 frames
    if (frameCount % 10 == 0 && logFile) {
        fprintf(logFile, "[Frame %d] Button count: %zu\n", frameCount, g_buttons.size());
        fflush(logFile);
    }

    for (auto& button : g_buttons) {
        // Update all animations
        updateAnimation(button.xAnimation);
        updateAnimation(button.yAnimation);
        updateAnimation(button.widthAnimation);
        updateAnimation(button.heightAnimation);

        // Log animation progress every 10 frames
        if (frameCount % 10 == 0 && logFile) {
            fprintf(logFile, "[Frame %d] x-anim: %d->%d prog=%.2f%% active=%d, y-anim: %d->%d prog=%.2f%% active=%d\n",
                   frameCount,
                   button.xAnimation.initialValue, button.xAnimation.targetValue,
                   button.xAnimation.progress * 100.0f, button.xAnimation.active,
                   button.yAnimation.initialValue, button.yAnimation.targetValue,
                   button.yAnimation.progress * 100.0f, button.yAnimation.active);
            fprintf(logFile, "  position: x=%d, y=%d, w=%d, h=%d\n",
                   button.x, button.y, button.width, button.height);
            fflush(logFile);
        }
    }
}

// Apply animation to button position and size
void uiApplyButtonAnimation(XRButtonCommand& button) {
    if (button.xAnimation.active || button.xAnimation.progress > 0.0f) {
        button.x = button.xAnimation.currentValue;
    }
    if (button.yAnimation.active || button.yAnimation.progress > 0.0f) {
        button.y = button.yAnimation.currentValue;
    }
    if (button.widthAnimation.active || button.widthAnimation.progress > 0.0f) {
        button.width = button.widthAnimation.currentValue;
    }
    if (button.heightAnimation.active || button.heightAnimation.progress > 0.0f) {
        button.height = button.heightAnimation.currentValue;
    }
}

// S6.5i: batch apply entry — pure loop over g_buttons delegating to the
// existing single-button apply. No extra logic, no side effects.
void uiApplyButtonAnimationsForPaint() {
    for (auto& button : g_buttons) {
        uiApplyButtonAnimation(button);
    }
}

XRBoxCommand* uiFindBoxById(const std::string& id) {
    for (auto& box : g_boxes) {
        if (box.id == id) {
            return &box;
        }
    }
    return nullptr;
}

XRInputCommand* uiFindInputById(const std::string& id) {
    for (auto& input : g_inputs) {
        if (input.id == id) {
            return &input;
        }
    }
    return nullptr;
}

bool uiPointInButton(const XRButtonCommand& button, int x, int y) {
    return x >= button.x &&
           x < button.x + button.width &&
           y >= button.y &&
           y < button.y + button.height;
}

bool uiPointInBox(const XRBoxCommand& box, int x, int y) {
    int effectiveHeight = std::max(box.height, 60);
    return x >= box.x &&
           x < box.x + box.width &&
           y >= box.y &&
           y < box.y + effectiveHeight;
}

// ---- Input-field state mutations (S6.5e: moved verbatim from WndProc) ----

void uiInputClearFocus() {
    for (auto& input : g_inputs) {
        input.focused = false;
    }
}

bool uiInputFocusAt(int x, int y) {
    for (auto it = g_inputs.rbegin(); it != g_inputs.rend(); ++it) {
        if (x >= it->x && x < it->x + it->width &&
            y >= it->y && y < it->y + it->height) {
            it->focused = true;
            return true;
        }
    }
    return false;
}

bool uiInputChar(char ch) {
    for (auto& input : g_inputs) {
        if (input.focused) {
            if (ch == '\b' && !input.text.empty()) {
                input.text.pop_back();
            } else if (ch >= 32 && ch < 127) {
                input.text += ch;
            }
            return true; // consumed by the focused input
        }
    }
    return false; // no focused input
}

bool uiInputBackspace() {
    for (auto& input : g_inputs) {
        if (input.focused && !input.text.empty()) {
            input.text.pop_back();
            return true;
        }
    }
    return false;
}

// ---- Button trigger activation (S6.5h: moved verbatim from WndProc) ----

// Activates all four animation channels on a button (shared by all three
// trigger types; verbatim from the pre-S6.5h inline activation code).
static void activateButtonAnimations(XRButtonCommand& btn) {
    btn.xAnimation.active = true;
    btn.xAnimation.startTime = 0;
    btn.yAnimation.active = true;
    btn.yAnimation.startTime = 0;
    btn.widthAnimation.active = true;
    btn.widthAnimation.startTime = 0;
    btn.heightAnimation.active = true;
    btn.heightAnimation.startTime = 0;
}

bool uiActivateButtonClickTriggers(int x, int y, XrButtonHandlerFn* outHandler) {
    for (auto it = g_buttons.rbegin(); it != g_buttons.rend(); ++it) {
        if (uiPointInButton(*it, x, y)) {
            // Check button-click triggers
            for (auto& trigger : it->triggers) {
                if (trigger.type == "button-click") {
                    activateButtonAnimations(*it);
                    break;
                }
            }

            if (outHandler) *outHandler = it->handler;
            return true;
        }
    }
    return false;
}

void uiActivateWindowClickTriggers(int x, int y) {
    for (auto& btn : g_buttons) {
        for (auto& trigger : btn.triggers) {
            if (trigger.type == "window-click") {
                // Check if click is in trigger area
                bool inArea = false;
                if (trigger.windowClickFullArea) {
                    inArea = true;  // Any window click
                } else {
                    // Check specific area
                    inArea = (x >= trigger.windowClickX &&
                             x < trigger.windowClickX + trigger.windowClickWidth &&
                             y >= trigger.windowClickY &&
                             y < trigger.windowClickY + trigger.windowClickHeight);
                }

                if (inArea) {
                    // Activate animations
                    activateButtonAnimations(btn);
                    break;
                }
            }
        }
    }
}

void uiActivateKeyClickTriggers(char keyChar) {
    std::string keyStr(1, keyChar);
    for (auto& btn : g_buttons) {
        for (auto& trigger : btn.triggers) {
            if (trigger.type == "key-click" && trigger.keyName == keyStr) {
                // Activate animations
                activateButtonAnimations(btn);
                break;
            }
        }
    }
}

XRBoxCommand* uiFindBoxAt(int x, int y) {
    for (auto& box : g_boxes) {
        if (uiPointInBox(box, x, y)) {
            return &box;
        }
    }
    return nullptr;
}

bool uiAppendBoxText(const std::string& id, const std::string& text) {
    XRBoxCommand* box = uiFindBoxById(id);
    if (!box) {
        return false;
    }
    if (!box->text.empty()) {
        box->text += "\r\n";
    }
    box->text += text;
    return true;
}

bool uiScrollBox(XRBoxCommand& box, int delta, int textHeight) {
    int visibleHeight = box.height - 16;
    if (textHeight <= visibleHeight) {
        return false;
    }
    int scrollAmount = delta / WHEEL_DELTA * 20;
    box.scrollOffset -= scrollAmount;
    if (box.scrollOffset < 0) {
        box.scrollOffset = 0;
    }
    int maxScroll = textHeight - visibleHeight;
    if (box.scrollOffset > maxScroll) {
        box.scrollOffset = maxScroll;
    }
    return true;
}

// ---- Command-queue API (bodies moved verbatim; C ABI unchanged) ----

extern "C" int xr_draw_rect(int x, int y, int width, int height, unsigned int color) {
    COLORREF fill = RGB(color & 0xFF, (color >> 8) & 0xFF, (color >> 16) & 0xFF);
    g_rects.push_back(XRRectCommand{x, y, width, height, fill});
    return 1;
}

extern "C" int xr_draw_text(int x, int y, const char* text, unsigned int color) {
    COLORREF value = RGB(color & 0xFF, (color >> 8) & 0xFF, (color >> 16) & 0xFF);
    g_texts.push_back(XRTextCommand{x, y, text ? text : "", value});
    return 1;
}

extern "C" int xr_draw_button(int x, int y, int width, int height, const char* text, void (*handler)()) {
    // Check if button already exists (by initial position)
    XRButtonCommand* existingButton = nullptr;
    for (auto& btn : g_buttons) {
        if (btn.initialX == x && btn.initialY == y) {
            existingButton = &btn;
            break;
        }
    }

    if (existingButton) {
        // Update existing button (keep animation state)
        existingButton->width = width;
        existingButton->height = height;
        existingButton->text = text ? text : "";
        existingButton->handler = handler;
        return 1;
    }

    // Create new button
    XRButtonCommand command{};
    command.x = x;
    command.y = y;
    command.initialX = x;  // Save initial position
    command.initialY = y;  // Save initial position
    command.width = width;
    command.height = height;
    command.text = text ? text : "";
    command.style = g_styles.button;
    command.handler = handler;

    // Copy animation data from style
    command.xAnimation = g_styles.button.xAnimation;
    command.yAnimation = g_styles.button.yAnimation;
    command.widthAnimation = g_styles.button.widthAnimation;
    command.heightAnimation = g_styles.button.heightAnimation;
    command.triggers = g_styles.button.triggers;  // Copy triggers

    // Debug: log button creation
    static FILE* buttonLog = nullptr;
    static int createCount = 0;
    if (!buttonLog && g_xrLogEnabled) {
        buttonLog = fopen("button_create_debug.log", "w");
        if (buttonLog) {
            fprintf(buttonLog, "=== Button Creation Debug ===\n");
            fflush(buttonLog);
        }
    }

    createCount++;
    if (buttonLog && createCount <= 5) {
        fprintf(buttonLog, "\n[Button Created #%d] at (%d, %d) size %dx%d\n", createCount, x, y, width, height);
        fprintf(buttonLog, "  xAnimation: %d -> %d (active=%d)\n",
                command.xAnimation.initialValue, command.xAnimation.targetValue, command.xAnimation.active);
        fprintf(buttonLog, "  yAnimation: %d -> %d (active=%d)\n",
                command.yAnimation.initialValue, command.yAnimation.targetValue, command.yAnimation.active);
        fprintf(buttonLog, "  widthAnimation: %d -> %d (active=%d)\n",
                command.widthAnimation.initialValue, command.widthAnimation.targetValue, command.widthAnimation.active);
        fprintf(buttonLog, "  heightAnimation: %d -> %d (active=%d)\n",
                command.heightAnimation.initialValue, command.heightAnimation.targetValue, command.heightAnimation.active);
        fprintf(buttonLog, "  triggers: %zu\n", command.triggers.size());
        fflush(buttonLog);
    }

    g_buttons.push_back(std::move(command));
    return 1;
}

extern "C" int xr_draw_box(int x, int y, int width, int height, const char* id, const char* text) {
    const std::string boxId = id ? id : "";
    const std::string boxText = text ? text : "";
    if (boxId.empty()) {
        return 0;
    }

    if (XRBoxCommand* existing = uiFindBoxById(boxId)) {
        existing->x = x;
        existing->y = y;
        existing->width = width;
        existing->height = height;
        if (existing->text.empty() && !boxText.empty()) {
            existing->text = boxText;
        }
        return 1;
    }

    XRBoxCommand command{};
    command.id = boxId;
    command.x = x;
    command.y = y;
    command.width = width;
    command.height = height;
    command.text = boxText;
    g_boxes.push_back(std::move(command));
    return 1;
}

extern "C" const char* xr_draw_input(int x, int y, int width, int height, const char* id, const char* varName) {
    const std::string inputId = id ? id : "";
    const std::string inputVar = varName ? varName : "";
    if (inputId.empty()) {
        return "";
    }

    XRInputCommand* existing = uiFindInputById(inputId);
    if (existing) {
        existing->x = x;
        existing->y = y;
        existing->width = width;
        existing->height = height;
        return existing->text.c_str();
    }

    XRInputCommand command{};
    command.id = inputId;
    command.varName = inputVar;
    command.x = x;
    command.y = y;
    command.width = width;
    command.height = height;
    command.text = "";
    g_inputs.push_back(std::move(command));
    return g_inputs.back().text.c_str();
}

extern "C" int xr_load_style(const char* path) {
    uiApplyDefaultStyles();

    if (!path || *path == '\0') {
        return 0;
    }

    std::filesystem::path resolved = resolveStylePath(path);
    return parseXssFile(resolved) ? 1 : 0;
}

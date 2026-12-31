#include <windows.h>
#include <windowsx.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

// Backend-agnostic renderer interface
#include "xraphics/renderer/IRenderBackend.h"
#include "xraphics/renderer/opengl/OpenGLBackend.h"
#include "xraphics/renderer/cpu/CPUBackend.h"
#if XR_HAS_OPENCL
#include "xraphics/renderer/opencl/OpenCLBackend.h"
#endif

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

// 3D Canvas component for rendering 3D scenes (mushroom SDF, tree, etc.)
struct XRSceneObject {
    int sceneType = 0;
    float posX = 0, posY = 0, posZ = 0;
    float sizeX = 1, sizeY = 1, sizeZ = 1;
    uint32_t color = 0xFFFFFFFF;
    float rotation = 0.0f;
};

struct XRCanvas3DCommand {
    int x = 0;
    int y = 0;
    int width = 400;
    int height = 300;
    int sceneType = 0;       // 0=mushroom, 1=tree, 2=box, 3=sphere, 4=plane, 5=cylinder, 6=capsule, 7=cone, 8=torus, 9=mesh
    float time = 0.0f;       // Animation time parameter
    bool autoAnimate = true; // Auto-advance time for continuous animation
    float rotation = 0.0f;   // User-specified rotation angle (radians) for primitive scenes
    uint32_t color = 0xFFFFFFFF; // Base material color (ARGB) for primitive scenes (2-9)
    std::vector<uint32_t> pixels; // Pixel buffer (ARGB format, compatible with Win32 DIB)
    bool needsRender = true; // Flag to indicate re-render is needed
    // Multi-object scene: when sceneObjects is non-empty, render all objects in one scene
    std::vector<XRSceneObject> sceneObjects;
    bool hasCamera = false;
};

HWND g_window = nullptr;
HINSTANCE g_instance = nullptr;
bool g_shouldClose = false;
bool g_classRegistered = false;
COLORREF g_clearColor = RGB(255, 255, 255);
XRStyleTable g_styles;
std::vector<XRRectCommand> g_rects;
std::vector<XRTextCommand> g_texts;
std::vector<XRButtonCommand> g_buttons;
std::vector<XRBoxCommand> g_boxes;
std::vector<XRInputCommand> g_inputs;
std::vector<XRCanvas3DCommand> g_canvas3d;
UINT_PTR g_canvas3dTimerId = 0;
DWORD g_canvas3dLastTick = 0;

// ====================== Input & Camera State (api.txt) ======================
static bool g_keys[256] = {};             // keyboard state (true = currently pressed)
static int g_mouseX = 0, g_mouseY = 0;    // current mouse position (client coords)
static int g_mouseDx = 0, g_mouseDy = 0;  // mouse delta since last frame
static bool g_mouseLeft = false, g_mouseRight = false, g_mouseMiddle = false;
static int g_mouseWheel = 0;              // accumulated wheel delta

// Camera state (single active camera per window)
struct XRCamera {
    float posX = 0.0f, posY = 1.6f, posZ = 5.0f;
    float yaw = 180.0f;    // degrees (horizontal rotation)
    float pitch = 0.0f;    // degrees (vertical rotation)
    float fov = 75.0f;     // degrees
    bool active = false;
};
static XRCamera g_camera;

// Loop callback (called each frame by WM_TIMER)
static void (*g_loopCallback)() = nullptr;

// Debug logging for canvas3d (disabled by default for performance)
#ifdef XR_DEBUG_3D
static int g_canvas3dDebugCallCount = 0;
static int g_canvas3dDebugRenderCount = 0;
static int g_canvas3dDebugPaintCount = 0;
static void canvas3dDebugLog(const char* msg) {
    g_canvas3dDebugCallCount++;
    std::ofstream f("canvas3d_debug.log", std::ios::app);
    if (f) {
        f << "[" << g_canvas3dDebugCallCount << "] " << msg << std::endl;
    }
}
#else
static void canvas3dDebugLog(const char*) {}
#endif

std::string trim(const std::string& input) {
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

std::string stripQuotes(const std::string& input) {
    if (input.size() >= 2 && input.front() == '"' && input.back() == '"') {
        return input.substr(1, input.size() - 2);
    }
    return input;
}

COLORREF parseColor(const std::string& raw, COLORREF fallback) {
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
XRAnimation parseAnimation(const std::string& value) {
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

std::filesystem::path resolveStylePath(const std::string& input) {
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

void applyDefaultStyles() {
    g_styles = XRStyleTable{};
    g_styles.button.backgroundColor = RGB(128, 128, 128);
    g_styles.button.textColor = RGB(0, 0, 0);
    g_styles.button.borderColor = RGB(0, 0, 0);
    g_styles.button.borderRadius = 0;
    g_styles.button.borderWidth = 0;
}

bool parseXssFile(const std::filesystem::path& path) {
    std::ifstream file(path);
    if (!file.is_open()) {
        return false;
    }

    applyDefaultStyles();

    bool inButtonBlock = false;
    bool inTriggerBlock = false;
    std::string line;
    
    // Debug: log file parsing
    static FILE* parseLog = nullptr;
    if (!parseLog) {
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
void updateAnimation(XRAnimation& anim) {
    if (!anim.active) {
        return;
    }
    
    // If first time starting, record start time
    if (anim.startTime == 0) {
        anim.startTime = GetTickCount();
        // Debug output when animation starts
        char debugMsg[256];
        snprintf(debugMsg, sizeof(debugMsg), 
                 "[Animation] Started: %d -> %d (duration: %dms)\n", 
                 anim.initialValue, anim.targetValue, anim.duration);
        OutputDebugStringA(debugMsg);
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
        char debugMsg[256];
        snprintf(debugMsg, sizeof(debugMsg), 
                 "[Animation] Completed: final value = %d\n", 
                 anim.currentValue);
        OutputDebugStringA(debugMsg);
    } else {
        // Linear interpolation to calculate current value
        anim.currentValue = anim.initialValue + 
            static_cast<int>((anim.targetValue - anim.initialValue) * anim.progress);
    }
}

// Update all button animations
void updateButtonAnimations() {
    static int frameCount = 0;
    static FILE* logFile = nullptr;
    
    // Open log file on first call
    if (!logFile) {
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
void applyButtonAnimation(XRButtonCommand& button) {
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

XRBoxCommand* findBoxById(const std::string& id) {
    for (auto& box : g_boxes) {
        if (box.id == id) {
            return &box;
        }
    }
    return nullptr;
}

bool pointInButton(const XRButtonCommand& button, int x, int y) {
    return x >= button.x &&
           x < button.x + button.width &&
           y >= button.y &&
           y < button.y + button.height;
}

bool pointInBox(const XRBoxCommand& box, int x, int y) {
    int effectiveHeight = std::max(box.height, 60);
    return x >= box.x &&
           x < box.x + box.width &&
           y >= box.y &&
           y < box.y + effectiveHeight;
}

int calculateTextHeight(HDC dc, const std::string& text, int width) {
    RECT rect{0, 0, width, 0};
    DrawTextA(dc, text.c_str(), -1, &rect, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_CALCRECT);
    return rect.bottom - rect.top;
}

// Forward declarations for 3D canvas rendering (defined later in the 3D module section)
static void renderCanvas3D(XRCanvas3DCommand& canvas);
static void paintCanvas3D(HDC dc, const XRCanvas3DCommand& canvas);

// ====================== Profiler ======================
struct XRProfiler {
    double frameTimeMs = 0;
    double cpuRenderMs = 0;
    double frustumCullMs = 0;
    double sdfBuildMs = 0;
    double tileRenderMs = 0;
    double compositingMs = 0;
    double gdiPaintMs = 0;
    double backendMs = 0; // CPU measured backend time
    double backendGpuMs = 0; // GPU measured backend time

    long long totalRays = 0;
    long long totalSteps = 0;
    long long maxSteps = 0;
    long long totalSDFCalls = 0;
    long long totalNormalSDFs = 0;
    long long totalClosestSearches = 0;
    long long totalHits = 0;

    int objectsTotal = 0;
    int objectsVisible = 0;
    int frameCount = 0;

    void reset() {
        frameTimeMs = cpuRenderMs = frustumCullMs = sdfBuildMs = 0;
        tileRenderMs = compositingMs = gdiPaintMs = backendMs = 0; backendGpuMs = 0;
        totalRays = totalSteps = maxSteps = totalSDFCalls = 0;
        totalNormalSDFs = totalClosestSearches = totalHits = 0;
        objectsTotal = objectsVisible = 0;
        frameCount = 0;
    }

    void accumulate(const XRProfiler& o) {
        frameTimeMs += o.frameTimeMs; cpuRenderMs += o.cpuRenderMs;
        frustumCullMs += o.frustumCullMs; sdfBuildMs += o.sdfBuildMs;
        tileRenderMs += o.tileRenderMs; compositingMs += o.compositingMs;
        gdiPaintMs += o.gdiPaintMs; backendMs += o.backendMs; backendGpuMs += o.backendGpuMs;
        totalRays += o.totalRays; totalSteps += o.totalSteps;
        if (o.maxSteps > maxSteps) maxSteps = o.maxSteps;
        totalSDFCalls += o.totalSDFCalls; totalNormalSDFs += o.totalNormalSDFs;
        totalClosestSearches += o.totalClosestSearches; totalHits += o.totalHits;
        objectsTotal += o.objectsTotal; objectsVisible += o.objectsVisible;
        frameCount += o.frameCount;
    }

    void printReport() const {
        if (frameCount == 0) return;
        double n = (double)frameCount;
        const char* hdr = "\n========== xfawaPL Profiler Report ==========\n";
        char buf[4096]; int o = 0;
        o += snprintf(buf+o, sizeof(buf)-o, hdr);
        o += snprintf(buf+o, sizeof(buf)-o, "Frames: %d\n", frameCount);
        o += snprintf(buf+o, sizeof(buf)-o, "\n--- Timing (ms/frame avg) ---\n");
        o += snprintf(buf+o, sizeof(buf)-o, "  Frame Total:      %8.3f ms  (%6.1f FPS)\n", frameTimeMs/n, 1000.0/(frameTimeMs/n));
        o += snprintf(buf+o, sizeof(buf)-o, "  CPU Render:       %8.3f ms  (%5.1f%%)\n", cpuRenderMs/n, cpuRenderMs/frameTimeMs*100);
        o += snprintf(buf+o, sizeof(buf)-o, "    Frustum Cull:   %8.3f ms  (%5.1f%%)\n", frustumCullMs/n, frustumCullMs/cpuRenderMs*100);
        o += snprintf(buf+o, sizeof(buf)-o, "    SDF Build:      %8.3f ms  (%5.1f%%)\n", sdfBuildMs/n, sdfBuildMs/cpuRenderMs*100);
        o += snprintf(buf+o, sizeof(buf)-o, "    Tile Render:    %8.3f ms  (%5.1f%%)\n", tileRenderMs/n, tileRenderMs/cpuRenderMs*100);
        o += snprintf(buf+o, sizeof(buf)-o, "  Compositing:      %8.3f ms  (%5.1f%%)\n", compositingMs/n, compositingMs/frameTimeMs*100);
        o += snprintf(buf+o, sizeof(buf)-o, "  GDI Paint:        %8.3f ms  (%5.1f%%)\n", gdiPaintMs/n, gdiPaintMs/frameTimeMs*100);
        o += snprintf(buf+o, sizeof(buf)-o, "  Backend (GL):     %8.3f ms  (%5.1f%%)\n", backendMs/n, backendMs/frameTimeMs*100);
        o += snprintf(buf+o, sizeof(buf)-o, "  Backend GPU (GL): %8.3f ms  (%5.1f%%)\n", backendGpuMs/n, backendGpuMs/frameTimeMs*100);
        o += snprintf(buf+o, sizeof(buf)-o, "\n--- Ray March Stats (per frame avg) ---\n");
        o += snprintf(buf+o, sizeof(buf)-o, "  Total Rays:       %8.0f\n", totalRays/n);
        o += snprintf(buf+o, sizeof(buf)-o, "  Total Hits:       %8.0f  (%5.1f%%)\n", totalHits/n, (double)totalHits/totalRays*100);
        o += snprintf(buf+o, sizeof(buf)-o, "  Total Steps:      %8.0f\n", totalSteps/n);
        o += snprintf(buf+o, sizeof(buf)-o, "  Max Steps:        %8lld\n", maxSteps);
        o += snprintf(buf+o, sizeof(buf)-o, "  Avg Steps/Ray:    %8.1f\n", (double)totalSteps/totalRays);
        o += snprintf(buf+o, sizeof(buf)-o, "  SDF Calls:        %8.0f  (%.1f per ray)\n", totalSDFCalls/n, (double)totalSDFCalls/totalRays);
        o += snprintf(buf+o, sizeof(buf)-o, "  Normal SDFs:      %8.0f  (%.1f per hit)\n", totalNormalSDFs/n, (double)totalNormalSDFs/totalHits);
        o += snprintf(buf+o, sizeof(buf)-o, "  Closest Searches: %8.0f\n", totalClosestSearches/n);
        o += snprintf(buf+o, sizeof(buf)-o, "\n--- Frustum Culling ---\n");
        o += snprintf(buf+o, sizeof(buf)-o, "  Objects Total:    %8d\n", objectsTotal/frameCount);
        o += snprintf(buf+o, sizeof(buf)-o, "  Objects Visible:  %8d  (%5.1f%%)\n", objectsVisible/frameCount, (double)objectsVisible/objectsTotal*100);
        o += snprintf(buf+o, sizeof(buf)-o, "=============================================\n\n");
        printf("%s", buf);
        fflush(stdout);
        // Also write to file
        const char* profPath = "profiler_report.txt";
        FILE* f = fopen(profPath, "a");
        if (f) { fwrite(buf, 1, o, f); fclose(f); }
    }
};

static XRProfiler g_profiler;
static XRProfiler g_frameProfile;

static LARGE_INTEGER g_qpcFreq;
static bool g_qpcInit = false;

__forceinline static double qpcMs(LARGE_INTEGER start, LARGE_INTEGER end) {
    if (!g_qpcInit) { QueryPerformanceFrequency(&g_qpcFreq); g_qpcInit = true; }
    return (double)(end.QuadPart - start.QuadPart) / g_qpcFreq.QuadPart * 1000.0;
}

// Backend-agnostic renderer (IRenderBackend)
static OpenGLBackend  g_glBackend;    // Display backend (OpenGL)
static CPUBackend     g_cpuBackend;   // Compute backend (CPU Reference)
#if XR_HAS_OPENCL
static OpenCLBackend  g_clBackend;    // Compute backend (OpenCL)
#endif
static IRenderBackend* g_activeCompute  = &g_cpuBackend;  // Active compute backend
static IRenderBackend* g_activeDisplay  = &g_glBackend;   // Active display backend

// Forward declaration for CPU backend bridge
void renderMultiPrimitiveFrame(uint32_t* pixels, int width, int height,
                               const std::vector<XRSceneObject>& objects);

// Wrapper: bridge CPUBackend → existing renderMultiPrimitiveFrame
void xr_cpu_render_frame(uint32_t* pixels, int width, int height,
                         const std::vector<RenderObject>& objects) {
    // Convert RenderObject vector to XRSceneObject vector (matching the existing API)
    std::vector<XRSceneObject> sceneObjs;
    sceneObjs.reserve(objects.size());
    for (auto& o : objects) {
        XRSceneObject so;
        so.sceneType = o.sceneType;
        so.posX = o.posX; so.posY = o.posY; so.posZ = o.posZ;
        so.sizeX = o.sizeX; so.sizeY = o.sizeY; so.sizeZ = o.sizeZ;
        so.color = o.color;
        so.rotation = o.rotation;
        sceneObjs.push_back(so);
    }
    // Call the existing CPU render function
    renderMultiPrimitiveFrame(pixels, width, height, sceneObjs);
}

LRESULT CALLBACK XrWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_LBUTTONDOWN: {
            int mouseX = GET_X_LPARAM(lParam);
            int mouseY = GET_Y_LPARAM(lParam);

            // Track mouse state for api.txt input system
            g_mouseLeft = true;
            g_mouseX = mouseX;
            g_mouseY = mouseY;

            for (auto& input : g_inputs) {
                input.focused = false;
            }
            
            for (auto it = g_inputs.rbegin(); it != g_inputs.rend(); ++it) {
                if (mouseX >= it->x && mouseX < it->x + it->width &&
                    mouseY >= it->y && mouseY < it->y + it->height) {
                    it->focused = true;
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
            }
            
            // Check button clicks
            bool buttonClicked = false;
            for (auto it = g_buttons.rbegin(); it != g_buttons.rend(); ++it) {
                if (pointInButton(*it, mouseX, mouseY)) {
                    // Check button-click triggers
                    for (auto& trigger : it->triggers) {
                        if (trigger.type == "button-click") {
                            // Activate animations
                            it->xAnimation.active = true;
                            it->xAnimation.startTime = 0;
                            it->yAnimation.active = true;
                            it->yAnimation.startTime = 0;
                            it->widthAnimation.active = true;
                            it->widthAnimation.startTime = 0;
                            it->heightAnimation.active = true;
                            it->heightAnimation.startTime = 0;
                            break;
                        }
                    }
                    
                    if (it->handler) {
                        it->handler();
                    }
                    buttonClicked = true;
                    return 0;
                }
            }
            
            // If no button clicked, check window-click triggers
            if (!buttonClicked) {
                for (auto& btn : g_buttons) {
                    for (auto& trigger : btn.triggers) {
                        if (trigger.type == "window-click") {
                            // Check if click is in trigger area
                            bool inArea = false;
                            if (trigger.windowClickFullArea) {
                                inArea = true;  // Any window click
                            } else {
                                // Check specific area
                                inArea = (mouseX >= trigger.windowClickX && 
                                         mouseX < trigger.windowClickX + trigger.windowClickWidth &&
                                         mouseY >= trigger.windowClickY && 
                                         mouseY < trigger.windowClickY + trigger.windowClickHeight);
                            }
                            
                            if (inArea) {
                                // Activate animations
                                btn.xAnimation.active = true;
                                btn.xAnimation.startTime = 0;
                                btn.yAnimation.active = true;
                                btn.yAnimation.startTime = 0;
                                btn.widthAnimation.active = true;
                                btn.widthAnimation.startTime = 0;
                                btn.heightAnimation.active = true;
                                btn.heightAnimation.startTime = 0;
                                break;
                            }
                        }
                    }
                }
            }
            break;
        }
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            g_mouseWheel += delta;  // track for api.txt mouse.wheel
            POINT pt;
            pt.x = GET_X_LPARAM(lParam);
            pt.y = GET_Y_LPARAM(lParam);
            ScreenToClient(hwnd, &pt);
            
            HDC dc = GetDC(hwnd);
            for (auto& box : g_boxes) {
                if (pointInBox(box, pt.x, pt.y)) {
                    int textHeight = calculateTextHeight(dc, box.text, box.width - 16);
                    int visibleHeight = box.height - 16;
                    
                    if (textHeight > visibleHeight) {
                        int scrollAmount = delta / WHEEL_DELTA * 20;
                        box.scrollOffset -= scrollAmount;
                        if (box.scrollOffset < 0) {
                            box.scrollOffset = 0;
                        }
                        int maxScroll = textHeight - visibleHeight;
                        if (box.scrollOffset > maxScroll) {
                            box.scrollOffset = maxScroll;
                        }
                        InvalidateRect(hwnd, nullptr, FALSE);
                        ReleaseDC(hwnd, dc);
                        return 0;
                    }
                }
            }
            ReleaseDC(hwnd, dc);
            break;
        }
        case WM_CHAR: {
            char ch = static_cast<char>(wParam);
            for (auto& input : g_inputs) {
                if (input.focused) {
                    if (ch == '\b' && !input.text.empty()) {
                        input.text.pop_back();
                    } else if (ch >= 32 && ch < 127) {
                        input.text += ch;
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
            }
            break;
        }
        case WM_KEYDOWN: {
            // Track key state for api.txt keyboard input
            int vkDown = static_cast<int>(wParam);
            if (vkDown >= 0 && vkDown < 256) g_keys[vkDown] = true;

            // Check key-click triggers
            int vkCode = static_cast<int>(wParam);
            char keyChar = 0;
            
            // Convert VK code to character (A-Z)
            if (vkCode >= 0x41 && vkCode <= 0x5A) {
                keyChar = static_cast<char>('A' + (vkCode - 0x41));
            }
            
            if (keyChar != 0) {
                std::string keyStr(1, keyChar);
                for (auto& btn : g_buttons) {
                    for (auto& trigger : btn.triggers) {
                        if (trigger.type == "key-click" && trigger.keyName == keyStr) {
                            // Activate animations
                            btn.xAnimation.active = true;
                            btn.xAnimation.startTime = 0;
                            btn.yAnimation.active = true;
                            btn.yAnimation.startTime = 0;
                            btn.widthAnimation.active = true;
                            btn.widthAnimation.startTime = 0;
                            btn.heightAnimation.active = true;
                            btn.heightAnimation.startTime = 0;
                            break;
                        }
                    }
                }
            }
            
            if (wParam == VK_BACK) {
                for (auto& input : g_inputs) {
                    if (input.focused && !input.text.empty()) {
                        input.text.pop_back();
                        InvalidateRect(hwnd, nullptr, FALSE);
                        return 0;
                    }
                }
            }
            break;
        }
        case WM_KEYUP: {
            int vkUp = static_cast<int>(wParam);
            if (vkUp >= 0 && vkUp < 256) g_keys[vkUp] = false;
            break;
        }
        case WM_MOUSEMOVE: {
            int newX = GET_X_LPARAM(lParam);
            int newY = GET_Y_LPARAM(lParam);
            g_mouseDx += (newX - g_mouseX);
            g_mouseDy += (newY - g_mouseY);
            g_mouseX = newX;
            g_mouseY = newY;
            break;
        }
        case WM_LBUTTONUP:
            g_mouseLeft = false;
            break;
        case WM_RBUTTONDOWN:
            g_mouseRight = true;
            break;
        case WM_RBUTTONUP:
            g_mouseRight = false;
            break;
        case WM_MBUTTONDOWN:
            g_mouseMiddle = true;
            break;
        case WM_MBUTTONUP:
            g_mouseMiddle = false;
            break;
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE: {
            int newW = LOWORD(lParam);
            int newH = HIWORD(lParam);
            if (newW > 0 && newH > 0) {
                g_activeCompute->OnResize(newW, newH);
                g_activeDisplay->OnResize(newW, newH);
            }
            return 0;
        }
        case WM_TIMER: {
            if (wParam == 1) {  // Canvas3D animation timer
                DWORD currentTick = GetTickCount();
                float dt = (g_canvas3dLastTick == 0) ? 0.033f : (currentTick - g_canvas3dLastTick) / 1000.0f;
                g_canvas3dLastTick = currentTick;

                // Run the loop callback (api.txt loop {} body) for this frame
                if (g_loopCallback) {
                    g_loopCallback();
                }

                bool hasAnimatedCanvas = false;
                for (auto& canvas : g_canvas3d) {
                    if (canvas.autoAnimate) {
                        canvas.time += dt;
                        canvas.needsRender = true;
                        hasAnimatedCanvas = true;
                    }
                }
                if (hasAnimatedCanvas || g_loopCallback) {
                    InvalidateRect(hwnd, nullptr, FALSE);
                }

                // Reset per-frame mouse deltas after the frame is processed
                g_mouseDx = 0;
                g_mouseDy = 0;
                g_mouseWheel = 0;
            }
            return 0;
        }
        case WM_CLOSE:
            g_shouldClose = true;
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            g_shouldClose = true;
            // Print final profiler report
            if (g_frameProfile.frameCount > 0) {
                g_profiler.accumulate(g_frameProfile);
                g_frameProfile.reset();
            }
            g_profiler.printReport();
            fflush(stdout);
            g_glBackend.Shutdown();
            g_cpuBackend.Shutdown();
            PostQuitMessage(0);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            LARGE_INTEGER frameStart, tCompStart, tGdiStart, tBackendStart, frameEnd;
            QueryPerformanceCounter(&frameStart);

            updateButtonAnimations();

            RECT clientRect{};
            GetClientRect(hwnd, &clientRect);
            int W = clientRect.right - clientRect.left;
            int H = clientRect.bottom - clientRect.top;

            // Reuse cached DIB section for the full frame
            static HDC s_dibDc = nullptr;
            static HBITMAP s_dibBmp = nullptr;
            static HGDIOBJ s_dibOldBmp = nullptr;
            static void* s_dibBits = nullptr;
            static int s_dibW = 0, s_dibH = 0;

            if (s_dibW != W || s_dibH != H) {
                if (s_dibBmp) {
                    SelectObject(s_dibDc, s_dibOldBmp);
                    DeleteObject(s_dibBmp);
                    DeleteDC(s_dibDc);
                }
                BITMAPINFO bi = {};
                bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bi.bmiHeader.biWidth = W;
                bi.bmiHeader.biHeight = -H;
                bi.bmiHeader.biPlanes = 1;
                bi.bmiHeader.biBitCount = 32;
                bi.bmiHeader.biCompression = BI_RGB;
                s_dibDc = CreateCompatibleDC(NULL);
                s_dibBmp = CreateDIBSection(s_dibDc, &bi, DIB_RGB_COLORS, &s_dibBits, nullptr, 0);
                s_dibOldBmp = SelectObject(s_dibDc, s_dibBmp);
                s_dibW = W;
                s_dibH = H;
            }

            HDC dibDc = s_dibDc;
            void* dibBits = s_dibBits;

            // Reuse cached font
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
            HGDIOBJ oldFont = SelectObject(dibDc, g_cachedFont);

            // Reuse cached background brush
            static HBRUSH g_cachedBgBrush = nullptr;
            static COLORREF g_cachedClearColor = 0xFFFFFFFF;
            if (g_cachedBgBrush == nullptr || g_cachedClearColor != g_clearColor) {
                if (g_cachedBgBrush) DeleteObject(g_cachedBgBrush);
                g_cachedBgBrush = CreateSolidBrush(g_clearColor);
                g_cachedClearColor = g_clearColor;
            }

            RECT fullRect{0, 0, W, H};
            FillRect(dibDc, &fullRect, g_cachedBgBrush);

            // Run active compute backend with real scene objects (skip scene canvas from CPU path)
            bool hasSceneObjects = false;
            {
                // Gather scene objects from the scene canvas (sceneType=10, full-window)
                std::vector<RenderObject> renderObjs;
                for (auto& canvas : g_canvas3d) {
                    if (canvas.sceneType == 10) {
                        renderObjs.reserve(canvas.sceneObjects.size());
                        for (auto& obj : canvas.sceneObjects) {
                            RenderObject ro;
                            ro.sceneType = obj.sceneType;
                            ro.posX = obj.posX; ro.posY = obj.posY; ro.posZ = obj.posZ;
                            ro.sizeX = obj.sizeX; ro.sizeY = obj.sizeY; ro.sizeZ = obj.sizeZ;
                            ro.color = obj.color;
                            ro.rotation = obj.rotation;
                            renderObjs.push_back(ro);
                        }
                        hasSceneObjects = !renderObjs.empty();
                        break;
                    }
                }
                RenderView rv;
                rv.posX = g_camera.active ? g_camera.posX : 0.0f;
                rv.posY = g_camera.active ? g_camera.posY : 0.0f;
                rv.posZ = g_camera.active ? g_camera.posZ : 4.0f;
                rv.yaw = g_camera.active ? g_camera.yaw : 0.0f;
                rv.pitch = g_camera.active ? g_camera.pitch : 0.0f;
                rv.fov = g_camera.active ? g_camera.fov : 60.0f;
                g_activeCompute->BeginFrame();
                g_activeCompute->Render(rv, renderObjs);
                g_activeCompute->EndFrame();
            }

            // Render non-scene 3D canvases (CPU ray march) and composite into DIB
            for (auto& canvas : g_canvas3d) {
                if (canvas.sceneType == 10) continue;
                if (canvas.needsRender) {
                    renderCanvas3D(canvas);
                }
            }

            QueryPerformanceCounter(&tCompStart);
            if (dibBits) {
                for (const auto& canvas : g_canvas3d) {
                    if (canvas.sceneType == 10) continue;
                    if (canvas.pixels.empty()) continue;
                    uint32_t* dst = (uint32_t*)dibBits;
                    const uint32_t* src = canvas.pixels.data();
                    for (int row = 0; row < canvas.height && (canvas.y + row) < H; ++row) {
                        if (canvas.y + row < 0) continue;
                        int dstOffset = (canvas.y + row) * W + canvas.x;
                        int srcOffset = row * canvas.width;
                        for (int col = 0; col < canvas.width && (canvas.x + col) < W; ++col) {
                            if (canvas.x + col < 0) continue;
                            dst[dstOffset + col] = src[srcOffset + col];
                        }
                    }
                }

                // Blit compute backend pixels into dibBits as the base 3D layer
                // Always blit (not just when hasSceneObjects) to avoid white/gray flash
                // on frames where scene objects aren't ready yet
                {
                    const uint32_t* framePixels = g_activeCompute->GetFramePixels();
                    int fw = g_activeCompute->GetFrameWidth();
                    int fh = g_activeCompute->GetFrameHeight();
                    if (framePixels && fw > 0 && fh > 0) {
                        uint32_t* dst = (uint32_t*)dibBits;
                        int copyW = (fw < W) ? fw : W;
                        int copyH = (fh < H) ? fh : H;
                        for (int y = 0; y < copyH; y++) {
                            memcpy(dst + y * W, framePixels + y * fw, copyW * sizeof(uint32_t));
                        }
                    }
                }
            }

            // GDI renders 2D elements on top of the DIB
            QueryPerformanceCounter(&tGdiStart);
            for (const auto& rect : g_rects) {
                paintRect(dibDc, rect);
            }
            for (const auto& box : g_boxes) {
                paintBox(dibDc, box);
            }
            for (const auto& input : g_inputs) {
                paintInput(dibDc, input);
            }
            for (auto& button : g_buttons) {
                applyButtonAnimation(button);
                paintButton(dibDc, button);
            }
            for (const auto& text : g_texts) {
                paintText(dibDc, text);
            }

            // Upload the complete frame via OpenGL display backend
            QueryPerformanceCounter(&tBackendStart);
            if (dibBits) {
                g_glBackend.SetPixelSource((const uint32_t*)dibBits, W, H);
                g_glBackend.Present(dc, 0, 0, W, H);
            }
            QueryPerformanceCounter(&frameEnd);

            // Accumulate frame profiler
            g_frameProfile.compositingMs += qpcMs(tCompStart, tGdiStart);
            g_frameProfile.gdiPaintMs += qpcMs(tGdiStart, tBackendStart);
            g_frameProfile.backendMs += qpcMs(tBackendStart, frameEnd);
            g_frameProfile.frameTimeMs += qpcMs(frameStart, frameEnd);
            g_frameProfile.frameCount++;

            // Print report every 10 frames
            if (g_frameProfile.frameCount % 10 == 0) {
                g_profiler.accumulate(g_frameProfile);
                g_profiler.printReport();
                fflush(stdout);
                g_frameProfile.reset();
            }

            SelectObject(dibDc, oldFont);

            EndPaint(hwnd, &ps);
            return 0;
        }
    }

    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

// ====================== 3D Rendering Module (ported from Android/POSIX) ======================

// Reusable pixel buffer to avoid per-frame allocation
static std::vector<uint32_t> g_renderBuffer;

// --- 3D Math Library ---
struct Vec3 { float x, y, z; };
struct Mat4 { float m[4][4]; };

// Fast inverse sqrt (must be before vec3_norm)
__forceinline static float fastInvSqrt(float x) {
    float half = 0.5f * x;
    int i = *(int*)&x;
    i = 0x5f3759df - (i >> 1);
    x = *(float*)&i;
    return x * (1.5f - half * x * x);
}

__forceinline static Vec3 vec3_add(Vec3 a, Vec3 b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
__forceinline static Vec3 vec3_sub(Vec3 a, Vec3 b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
__forceinline static Vec3 vec3_scale(Vec3 v, float s) { return {v.x*s, v.y*s, v.z*s}; }
__forceinline static float vec3_dot(Vec3 a, Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
__forceinline static Vec3 vec3_cross(Vec3 a, Vec3 b) {
    return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x};
}
__forceinline static float vec3_len(Vec3 v) { return sqrtf(v.x*v.x + v.y*v.y + v.z*v.z); }
__forceinline static Vec3 vec3_norm(Vec3 v) {
    float l2 = v.x*v.x + v.y*v.y + v.z*v.z;
    if (l2 == 0) return {0, 0, 0};
    float inv = fastInvSqrt(l2);
    return {v.x*inv, v.y*inv, v.z*inv};
}

static Mat4 mat4_identity() {
    Mat4 m = {};
    for (int i = 0; i < 4; i++) m.m[i][i] = 1.0f;
    return m;
}
static Mat4 mat4_rotate_y(float angle) {
    Mat4 m = mat4_identity();
    float c = cosf(angle), s = sinf(angle);
    m.m[0][0] = c;  m.m[0][2] = s;
    m.m[2][0] = -s; m.m[2][2] = c;
    return m;
}
static Mat4 mat4_mul(Mat4 a, Mat4 b) {
    Mat4 r = {};
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            for (int k = 0; k < 4; k++)
                r.m[i][j] += a.m[i][k] * b.m[k][j];
    return r;
}

// For rotation matrix, inverse = transpose (orthogonal matrix)
static Mat4 mat4_transpose(Mat4 m) {
    Mat4 r;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            r.m[i][j] = m.m[j][i];
    return r;
}
static Mat4 mat4_perspective(float fovY, float aspect, float zNear, float zFar) {
    float tanHalf = tanf(fovY * 0.5f);
    Mat4 m = {};
    m.m[0][0] = 1.0f / (aspect * tanHalf);
    m.m[1][1] = 1.0f / tanHalf;
    m.m[2][2] = -(zFar + zNear) / (zFar - zNear);
    m.m[2][3] = -(2.0f * zFar * zNear) / (zFar - zNear);
    m.m[3][2] = -1.0f;
    return m;
}
static Vec3 mat4_mul_vec3(Mat4 m, Vec3 v) {
    return {
        m.m[0][0]*v.x + m.m[0][1]*v.y + m.m[0][2]*v.z + m.m[0][3],
        m.m[1][0]*v.x + m.m[1][1]*v.y + m.m[1][2]*v.z + m.m[1][3],
        m.m[2][0]*v.x + m.m[2][1]*v.y + m.m[2][2]*v.z + m.m[2][3]
    };
}
static Mat4 mat4_look_at(Vec3 eye, Vec3 target, Vec3 up) {
    Vec3 f = vec3_norm(vec3_sub(target, eye));
    Vec3 s = vec3_norm(vec3_cross(f, up));
    Vec3 u = vec3_cross(s, f);
    Mat4 m = mat4_identity();
    m.m[0][0]=s.x; m.m[0][1]=s.y; m.m[0][2]=s.z;
    m.m[1][0]=u.x; m.m[1][1]=u.y; m.m[1][2]=u.z;
    m.m[2][0]=-f.x; m.m[2][1]=-f.y; m.m[2][2]=-f.z;
    m.m[0][3]=-vec3_dot(s, eye);
    m.m[1][3]=-vec3_dot(u, eye);
    m.m[2][3]=vec3_dot(f, eye);
    return m;
}

// --- Frustum Culling ---
struct FrustumPlane { float a, b, c, d; };
struct Frustum { FrustumPlane planes[6]; };

static Frustum frustumFromViewProj(Mat4 vp) {
    Frustum f;
    f.planes[0] = { vp.m[0][3]+vp.m[0][0], vp.m[1][3]+vp.m[1][0], vp.m[2][3]+vp.m[2][0], vp.m[3][3]+vp.m[3][0] };
    f.planes[1] = { vp.m[0][3]-vp.m[0][0], vp.m[1][3]-vp.m[1][0], vp.m[2][3]-vp.m[2][0], vp.m[3][3]-vp.m[3][0] };
    f.planes[2] = { vp.m[0][3]+vp.m[0][1], vp.m[1][3]+vp.m[1][1], vp.m[2][3]+vp.m[2][1], vp.m[3][3]+vp.m[3][1] };
    f.planes[3] = { vp.m[0][3]-vp.m[0][1], vp.m[1][3]-vp.m[1][1], vp.m[2][3]-vp.m[2][1], vp.m[3][3]-vp.m[3][1] };
    f.planes[4] = { vp.m[0][3]+vp.m[0][2], vp.m[1][3]+vp.m[1][2], vp.m[2][3]+vp.m[2][2], vp.m[3][3]+vp.m[3][2] };
    f.planes[5] = { vp.m[0][3]-vp.m[0][2], vp.m[1][3]-vp.m[1][2], vp.m[2][3]-vp.m[2][2], vp.m[3][3]-vp.m[3][2] };
    for (int i = 0; i < 6; i++) {
        float len = sqrtf(f.planes[i].a*f.planes[i].a + f.planes[i].b*f.planes[i].b + f.planes[i].c*f.planes[i].c);
        if (len > 1e-8f) { float inv = 1.0f/len; f.planes[i].a*=inv; f.planes[i].b*=inv; f.planes[i].c*=inv; f.planes[i].d*=inv; }
    }
    return f;
}

static bool sphereInFrustum(const Frustum& f, Vec3 center, float radius) {
    for (int i = 0; i < 6; i++) {
        float dist = f.planes[i].a*center.x + f.planes[i].b*center.y + f.planes[i].c*center.z + f.planes[i].d;
        if (dist < -radius) return false;
    }
    return true;
}

static Vec3 project(Vec3 v, int width, int height) {
    float fov = 1.2f, aspect = (float)width / height;
    float z = v.z;
    if (z < 0.1f) z = 0.1f;
    return { v.x * fov / z * aspect + width / 2.0f, v.y * fov / z + height / 2.0f, z };
}

// --- SDF Primitives ---
static const int SDF_MAX_ITER = 40;
static const float SDF_EPSILON = 0.003f;
static const float SHADOW_EPS = 0.01f;
static const float SHADOW_MAX = 3.0f;
static const float SHADOW_K = 8.0f;

__forceinline static float sdSphere(Vec3 p, float r) { return vec3_len(p) - r; }

__forceinline static float sdCapsule(Vec3 p, Vec3 a, Vec3 b, float r) {
    Vec3 ab = vec3_sub(b, a);
    Vec3 ap = vec3_sub(p, a);
    float t = vec3_dot(ap, ab) / vec3_dot(ab, ab);
    t = fmaxf(0.0f, fminf(1.0f, t));
    Vec3 closest = vec3_add(a, vec3_scale(ab, t));
    return vec3_len(vec3_sub(p, closest)) - r;
}

// Box SDF: centered at origin with half-extents (bx, by, bz)
__forceinline static float sdBox(Vec3 p, Vec3 b) {
    Vec3 q = { fabsf(p.x) - b.x, fabsf(p.y) - b.y, fabsf(p.z) - b.z };
    Vec3 outside = { fmaxf(q.x, 0.0f), fmaxf(q.y, 0.0f), fmaxf(q.z, 0.0f) };
    float outsideDist = vec3_len(outside);
    float insideDist = fminf(fmaxf(q.x, fmaxf(q.y, q.z)), 0.0f);
    return outsideDist + insideDist;
}

// Plane SDF: y = 0 plane (infinite), normal pointing +Y
static float sdPlane(Vec3 p) {
    return p.y;
}

// Vertical cylinder along Y axis, half-height h, radius r
// Returns exact SDF: positive outside, negative inside (depth = min distance to surface)
static float sdCylinder(Vec3 p, float r, float h) {
    // 2D distance to circle of radius r in XZ plane (infinite along Y)
    float d = sqrtf(p.x * p.x + p.z * p.z) - r;
    // Distance to slab between y=-h and y=+h
    float cap = fabsf(p.y) - h;
    // Intersection of two shapes: outside distance is max, inside distance is min (negative)
    float outside = fmaxf(d, cap);
    float inside = fminf(d, cap);
    return (outside < 0.0f) ? inside : outside;
}

// Cone SDF: base at y=0 with radius r, apex at y=h (finite, capped cone)
// Uses exact SDF for the 2D triangle cross-section revolved around Y axis
static float sdCone(Vec3 p, float r, float h) {
    // 2D cross-section in (radius, height) space
    float qx = sqrtf(p.x * p.x + p.z * p.z);  // radial distance
    float qy = p.y;                            // height
    // Three half-spaces whose intersection is the cone triangle:
    //   1. Below the slanted surface: (h*qx + r*qy) <= r*h
    //      Normalized signed distance: (h*qx + r*qy - r*h) / sqrt(h^2 + r^2)
    //   2. Above the base: qy >= 0, signed distance: -qy
    //   3. Below the apex: qy <= h, signed distance: qy - h
    // The cone is the intersection; SDF = max of the three signed distances
    // (exact SDF for convex intersection of half-spaces)
    float inv_norm = 1.0f / sqrtf(h * h + r * r);
    float d_slant = (h * qx + r * qy - r * h) * inv_norm;  // < 0 inside, > 0 outside
    float d_base = -qy;       // < 0 above base, > 0 below base
    float d_apex = qy - h;    // < 0 below apex, > 0 above apex
    return fmaxf(d_slant, fmaxf(d_base, d_apex));
}

// Torus SDF: around Y axis, major radius R, minor radius r
static float sdTorus(Vec3 p, float R, float r) {
    // Project to XZ plane
    float qx = sqrtf(p.x * p.x + p.z * p.z) - R;
    float qy = p.y;
    return sqrtf(qx * qx + qy * qy) - r;
}

// Generic primitive SDF dispatcher: sceneType 2-9
// 2=box, 3=sphere, 4=plane, 5=cylinder, 6=capsule, 7=cone, 8=torus, 9=mesh(box wireframe)
__forceinline static float sdPrimitive(int sceneType, Vec3 p) {
    switch (sceneType) {
        case 2: // box (unit cube, half-extents 0.6)
            return sdBox(p, {0.6f, 0.6f, 0.6f});
        case 3: // sphere (radius 0.8)
            return sdSphere(p, 0.8f);
        case 4: {
            // Plane: finite slab tilted ~30° around X axis to show top surface
            // (infinite plane at y=0 would be invisible since camera is at y=0;
            //  a tilted finite slab shows perspective, making the plane recognizable)
            const float tilt = 0.55f;  // ~31.5 degrees
            const float c = cosf(tilt), s = sinf(tilt);
            // Rotate p around X axis: y' = y*c - z*s, z' = y*s + z*c
            Vec3 tilted = { p.x, p.y * c - p.z * s, p.y * s + p.z * c };
            return sdBox(tilted, {1.4f, 0.04f, 1.4f});
        }
        case 5: // cylinder (radius 0.5, height 0.7)
            return sdCylinder(p, 0.5f, 0.7f);
        case 6: // capsule (along Y, from -0.6 to 0.6, radius 0.35)
            return sdCapsule(p, {0.0f, -0.6f, 0.0f}, {0.0f, 0.6f, 0.0f}, 0.35f);
        case 7: {
            // Cone (radius 0.7, height 1.0), shifted down by 0.5 to center at origin
            // (sdCone has base at y=0, apex at y=h; shifting centers it in view)
            Vec3 shifted = { p.x, p.y + 0.5f, p.z };
            return sdCone(shifted, 0.7f, 1.0f);
        }
        case 8: // torus (major 0.6, minor 0.25)
            return sdTorus(p, 0.6f, 0.25f);
        case 9: // mesh (render as box for now, future: load .obj)
            return sdBox(p, {0.5f, 0.5f, 0.5f});
        default:
            return sdSphere(p, 0.8f);
    }
}


__forceinline static float opSmoothUnion(float d1, float d2, float k) {
    float h = fmaxf(0.0f, fminf(1.0f, 0.5f + 0.5f * (d2 - d1) / k));
    return d1 * h + d2 * (1.0f - h) - k * h * (1.0f - h);
}

// --- Mushroom SDF Scene ---
static float sdMushroom(Vec3 p) {
    // Cap: flattened sphere
    float dCap = sdSphere({p.x, p.y / 0.45f - 0.2f / 0.45f, p.z}, 1.0f) * 0.45f;
    // Stem: capsule
    float dStem = sdCapsule(p, {0.0f, -0.8f, 0.0f}, {0.0f, 0.0f, 0.0f}, 0.3f);
    return fminf(dCap, dStem);
}

// Tetrahedron normal: 4 SDF evaluations instead of 6
static Vec3 calcNormal(Vec3 p) {
    const float h = 0.003f;
    Vec3 n;
    float d0 = sdMushroom({p.x+h, p.y-h, p.z-h});
    float d1 = sdMushroom({p.x-h, p.y+h, p.z-h});
    float d2 = sdMushroom({p.x-h, p.y-h, p.z+h});
    float d3 = sdMushroom({p.x+h, p.y+h, p.z+h});
    n.x = d0 + d1 - d2 - d3;
    n.y = -d0 + d1 - d2 + d3;
    n.z = -d0 + d1 + d2 - d3;
    float invLen = fastInvSqrt(n.x*n.x + n.y*n.y + n.z*n.z);
    n.x *= invLen; n.y *= invLen; n.z *= invLen;
    return n;
}

// Simplified AO: 2 samples instead of 3
static float calcAO(Vec3 p, Vec3 n) {
    float d1 = sdMushroom(vec3_add(p, vec3_scale(n, 0.02f)));
    float d2 = sdMushroom(vec3_add(p, vec3_scale(n, 0.08f)));
    return fmaxf(0.0f, 1.0f - (0.02f - d1 + (0.08f - d2) * 0.5f) * 1.5f);
}

// Simplified shadow: fewer iterations
static float calcShadow(Vec3 p, Vec3 lightDir) {
    float t = SHADOW_EPS;
    float shadow = 1.0f;
    for (int i = 0; i < 8; i++) {
        float d = sdMushroom(vec3_add(p, vec3_scale(lightDir, t)));
        if (d < 0.001f) return 0.0f;
        shadow = fminf(shadow, SHADOW_K * d / t);
        t += d * 0.8f;
        if (t > SHADOW_MAX) break;
    }
    return fmaxf(0.0f, shadow);
}

static uint32_t mushroomColor(Vec3 p, Vec3 n, float ao, float shadow) {
    float capMask = 0.5f + 0.5f * tanhf(p.y * 5.0f);
    float stemMix = 1.0f - capMask;
    float r = 0.9f * capMask + 0.85f * stemMix;
    float g = 0.4f * capMask + 0.80f * stemMix;
    float b = 0.3f * capMask + 0.70f * stemMix;

    Vec3 lightDir = vec3_norm({0.5f, 0.8f, 0.3f});
    float diffuse = fmaxf(0.0f, vec3_dot(n, lightDir)) * 0.7f + 0.3f;
    float lighting = 0.15f + diffuse * ao * shadow;
    r *= lighting; g *= lighting; b *= lighting;

    int ir = (int)(fminf(1.0f, r) * 255);
    int ig = (int)(fminf(1.0f, g) * 255);
    int ib = (int)(fminf(1.0f, b) * 255);
    return (0xFFu << 24) | (ir << 16) | (ig << 8) | ib;
}

// --- Mushroom Tile Rendering (multi-threaded via std::thread) ---
static const int TILE_SIZE_3D = 8;

struct MushroomTileArgs {
    uint32_t* pixels;
    int width, height;
    Mat4 rot;
    int tile_start, tile_end, tiles_x;
};

static void renderMushroomTile(uint32_t* pixels, int width, int height, Mat4 rot,
                                int tile_x, int tile_y) {
    int start_x = tile_x * TILE_SIZE_3D;
    int start_y = tile_y * TILE_SIZE_3D;
    int end_x = start_x + TILE_SIZE_3D;
    int end_y = start_y + TILE_SIZE_3D;
    if (end_x > width) end_x = width;
    if (end_y > height) end_y = height;

    float aspect = (float)width / height;
    float fov = 0.5f;
    Vec3 cam_pos = {0.0f, 0.0f, 4.0f};
    Vec3 lightDir = vec3_norm({0.5f, 0.8f, 0.3f});
    float invWidth = 1.0f / width;
    float invHeight = 1.0f / height;

    for (int y = start_y; y < end_y; y++) {
        for (int x = start_x; x < end_x; x++) {
            float ndc_x = (2.0f * x * invWidth - 1.0f) * aspect * fov;
            float ndc_y = (1.0f - 2.0f * y * invHeight) * fov;
            Vec3 ray_dir = {ndc_x, ndc_y, -1.0f};
            ray_dir = vec3_norm(ray_dir);

            float t = 0.0f;
            bool hit = false;
            for (int i = 0; i < SDF_MAX_ITER; i++) {
                Vec3 p = vec3_add(cam_pos, vec3_scale(ray_dir, t));
                Vec3 rotated_p = mat4_mul_vec3(rot, p);
                float d = sdMushroom(rotated_p);
                if (d < SDF_EPSILON) { hit = true; break; }
                t += d * 0.5f;
                if (t > 12.0f) break;
            }

            uint32_t color = 0xFF1a1a2e;
            if (hit) {
                Vec3 hit_pos = vec3_add(cam_pos, vec3_scale(ray_dir, t));
                Vec3 rotated_hit = mat4_mul_vec3(rot, hit_pos);
                Vec3 n = calcNormal(rotated_hit);
                float ao = calcAO(rotated_hit, n);
                float shadow = calcShadow(rotated_hit, lightDir);
                color = mushroomColor(rotated_hit, n, ao, shadow);
            }
            pixels[y * width + x] = color;
        }
    }
}

static void mushroomTileWorker(MushroomTileArgs* args) {
    for (int idx = args->tile_start; idx < args->tile_end; idx++) {
        int tile_x = idx % args->tiles_x;
        int tile_y = idx / args->tiles_x;
        renderMushroomTile(args->pixels, args->width, args->height, args->rot,
                           tile_x, tile_y);
    }
}

static void renderMushroomFrame(uint32_t* pixels, int width, int height, float time) {
    // Dynamic resolution cap - reduced for performance
    int max_w = 320, max_h = 240;
    float aspect = (float)width / height;
    int rw, rh;
    if (aspect > 1.0f) {
        rw = max_w;
        rh = (int)(rw / aspect);
        if (rh > max_h) { rh = max_h; rw = (int)(rh * aspect); }
    } else {
        rh = max_h;
        rw = (int)(rh * aspect);
        if (rw > max_w) { rw = max_w; rh = (int)(rw / aspect); }
    }
    if (rw < 1) rw = 1;
    if (rh < 1) rh = 1;

    g_renderBuffer.resize(rw * rh);

    float angle = time * 0.3f;
    Mat4 rot = mat4_rotate_y(angle);

    int tiles_x = (rw + TILE_SIZE_3D - 1) / TILE_SIZE_3D;
    int tiles_y = (rh + TILE_SIZE_3D - 1) / TILE_SIZE_3D;
    int total_tiles = tiles_x * tiles_y;

    unsigned int num_threads = std::thread::hardware_concurrency();
    if (num_threads < 1) num_threads = 1;
    if ((int)num_threads > total_tiles) num_threads = total_tiles;

    std::vector<std::thread> threads;
    std::vector<MushroomTileArgs> args(num_threads);

    int tiles_per_thread = total_tiles / num_threads;
    int remainder = total_tiles % num_threads;
    int start_idx = 0;
    for (unsigned int i = 0; i < num_threads; i++) {
        int count = tiles_per_thread + (i < (unsigned int)remainder ? 1 : 0);
        args[i].pixels = g_renderBuffer.data();
        args[i].width = rw;
        args[i].height = rh;
        args[i].rot = rot;
        args[i].tile_start = start_idx;
        args[i].tile_end = start_idx + count;
        args[i].tiles_x = tiles_x;
        start_idx += count;
        threads.emplace_back(mushroomTileWorker, &args[i]);
    }
    for (auto& t : threads) t.join();

    // Scale to target resolution
    float scale_x = (float)rw / width;
    float scale_y = (float)rh / height;
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            int src_x = (int)(x * scale_x);
            int src_y = (int)(y * scale_y);
            if (src_x >= rw) src_x = rw - 1;
            if (src_y >= rh) src_y = rh - 1;
            pixels[y * width + x] = g_renderBuffer[src_y * rw + src_x];
        }
    }
}

// --- Primitive Tile Rendering (multi-threaded, generic SDF ray marching) ---
struct PrimitiveTileArgs {
    uint32_t* pixels;
    int width, height;
    Mat4 rot;
    Mat4 rotInverse;  // Precomputed inverse rotation for faster per-pixel transform
    int sceneType;
    uint32_t baseColor;
    int tile_start, tile_end, tiles_x;
};

static void renderPrimitiveTile(uint32_t* pixels, int width, int height, Mat4 rot,
                                 int sceneType, uint32_t baseColor,
                                 int tile_x, int tile_y) {
    int start_x = tile_x * TILE_SIZE_3D;
    int start_y = tile_y * TILE_SIZE_3D;
    int end_x = start_x + TILE_SIZE_3D;
    int end_y = start_y + TILE_SIZE_3D;
    if (end_x > width) end_x = width;
    if (end_y > height) end_y = height;

    float aspect = (float)width / height;
    float fov = 0.5f;
    Vec3 cam_pos = {0.0f, 0.0f, 4.0f};
    float camYaw = 0.0f, camPitch = 0.0f;
    bool useUserCamera = false;
    if (g_camera.active) {
        cam_pos = { g_camera.posX, g_camera.posY, g_camera.posZ };
        camYaw = g_camera.yaw * 3.14159265f / 180.0f;
        camPitch = g_camera.pitch * 3.14159265f / 180.0f;
        fov = g_camera.fov * 0.5f / 75.0f;  // scale fov
        useUserCamera = true;
    }

    // Precompute camera rotation trig values once per tile
    float cy = cosf(camYaw), sy = sinf(camYaw);
    float cp = cosf(camPitch), sp = sinf(camPitch);

    // Decode base color (ARGB) into normalized RGB
    float baseR = ((baseColor >> 16) & 0xFF) / 255.0f;
    float baseG = ((baseColor >> 8) & 0xFF) / 255.0f;
    float baseB = (baseColor & 0xFF) / 255.0f;
    if (baseR < 0.05f && baseG < 0.05f && baseB < 0.05f) {
        baseR = baseG = baseB = 0.7f;
    }

    Vec3 lightDir = vec3_norm({0.5f, 0.8f, 0.3f});
    float invWidth = 1.0f / width;
    float invHeight = 1.0f / height;

    for (int y = start_y; y < end_y; y++) {
        for (int x = start_x; x < end_x; x++) {
            float ndc_x = (2.0f * x * invWidth - 1.0f) * aspect * fov;
            float ndc_y = (1.0f - 2.0f * y * invHeight) * fov;
            Vec3 ray_dir = {ndc_x, ndc_y, -1.0f};
            if (useUserCamera) {
                float yawed_x = ray_dir.x * cy - ray_dir.z * sy;
                float yawed_z = ray_dir.x * sy + ray_dir.z * cy;
                ray_dir.x = yawed_x;
                ray_dir.y = ray_dir.y * cp - yawed_z * sp;
                ray_dir.z = ray_dir.y * sp + yawed_z * cp;
            }
            ray_dir = vec3_norm(ray_dir);

            float t = 0.0f;
            bool hit = false;
            for (int i = 0; i < SDF_MAX_ITER; i++) {
                Vec3 p = vec3_add(cam_pos, vec3_scale(ray_dir, t));
                Vec3 rotated_p = mat4_mul_vec3(rot, p);
                float d = sdPrimitive(sceneType, rotated_p);
                if (d < SDF_EPSILON) { hit = true; break; }
                t += d * 0.5f;
                if (t > 12.0f) break;
            }

            uint32_t color = 0xFF1a1a2e;
            if (hit) {
                Vec3 hit_pos = vec3_add(cam_pos, vec3_scale(ray_dir, t));
                Vec3 rotated_hit = mat4_mul_vec3(rot, hit_pos);
                // Tetrahedron normal: 4 SDF calls instead of 6
                float h = 0.003f;
                float d0 = sdPrimitive(sceneType, {rotated_hit.x+h, rotated_hit.y-h, rotated_hit.z-h});
                float d1 = sdPrimitive(sceneType, {rotated_hit.x-h, rotated_hit.y+h, rotated_hit.z-h});
                float d2 = sdPrimitive(sceneType, {rotated_hit.x-h, rotated_hit.y-h, rotated_hit.z+h});
                float d3 = sdPrimitive(sceneType, {rotated_hit.x+h, rotated_hit.y+h, rotated_hit.z+h});
                Vec3 n;
                n.x = d0 + d1 - d2 - d3;
                n.y = -d0 + d1 - d2 + d3;
                n.z = -d0 + d1 + d2 - d3;
                float invLen = fastInvSqrt(n.x*n.x + n.y*n.y + n.z*n.z);
                n.x *= invLen; n.y *= invLen; n.z *= invLen;

                float diffuse = fmaxf(0.0f, vec3_dot(n, lightDir));
                float lighting = 0.2f + diffuse * 0.8f;

                float rim = 1.0f - fmaxf(0.0f, -n.z);
                rim = rim * rim;

                float r = baseR * lighting + rim * 0.15f;
                float g = baseG * lighting + rim * 0.15f;
                float b = baseB * lighting + rim * 0.15f;

                int ir = (int)(fminf(1.0f, r) * 255);
                int ig = (int)(fminf(1.0f, g) * 255);
                int ib = (int)(fminf(1.0f, b) * 255);
                color = (0xFFu << 24) | (ir << 16) | (ig << 8) | ib;
            }
            pixels[y * width + x] = color;
        }
    }
}

static void primitiveTileWorker(PrimitiveTileArgs* args) {
    for (int idx = args->tile_start; idx < args->tile_end; idx++) {
        int tile_x = idx % args->tiles_x;
        int tile_y = idx / args->tiles_x;
        renderPrimitiveTile(args->pixels, args->width, args->height, args->rot,
                            args->sceneType, args->baseColor, tile_x, tile_y);
    }
}

// Generic primitive frame renderer: renders the SDF primitive specified by sceneType
// sceneType 2=box, 3=sphere, 4=plane, 5=cylinder, 6=capsule, 7=cone, 8=torus, 9=mesh
static void renderPrimitiveFrame(uint32_t* pixels, int width, int height, float time,
                                  int sceneType, uint32_t baseColor, float rotation) {
    // Dynamic resolution cap - reduced for performance
    int max_w = 320, max_h = 240;
    float aspect = (float)width / height;
    int rw, rh;
    if (aspect > 1.0f) {
        rw = max_w;
        rh = (int)(rw / aspect);
        if (rh > max_h) { rh = max_h; rw = (int)(rh * aspect); }
    } else {
        rh = max_h;
        rw = (int)(rh * aspect);
        if (rw > max_w) { rw = max_w; rh = (int)(rw / aspect); }
    }
    if (rw < 1) rw = 1;
    if (rh < 1) rh = 1;

    g_renderBuffer.resize(rw * rh);

    // Rotation is now a user-controlled parameter (radians), not auto-rotated by time
    Mat4 rot = mat4_rotate_y(rotation);

    int tiles_x = (rw + TILE_SIZE_3D - 1) / TILE_SIZE_3D;
    int tiles_y = (rh + TILE_SIZE_3D - 1) / TILE_SIZE_3D;
    int total_tiles = tiles_x * tiles_y;

    unsigned int num_threads = std::thread::hardware_concurrency();
    if (num_threads < 1) num_threads = 1;
    if ((int)num_threads > total_tiles) num_threads = total_tiles;

    std::vector<std::thread> threads;
    std::vector<PrimitiveTileArgs> args(num_threads);

    int tiles_per_thread = total_tiles / num_threads;
    int remainder = total_tiles % num_threads;
    int start_idx = 0;
    for (unsigned int i = 0; i < num_threads; i++) {
        int count = tiles_per_thread + (i < (unsigned int)remainder ? 1 : 0);
        args[i].pixels = g_renderBuffer.data();
        args[i].width = rw;
        args[i].height = rh;
        args[i].rot = rot;
        args[i].sceneType = sceneType;
        args[i].baseColor = baseColor;
        args[i].tile_start = start_idx;
        args[i].tile_end = start_idx + count;
        args[i].tiles_x = tiles_x;
        start_idx += count;
        threads.emplace_back(primitiveTileWorker, &args[i]);
    }
    for (auto& t : threads) t.join();

    // Scale to target resolution
    float scale_x = (float)rw / width;
    float scale_y = (float)rh / height;
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            int src_x = (int)(x * scale_x);
            int src_y = (int)(y * scale_y);
            if (src_x >= rw) src_x = rw - 1;
            if (src_y >= rh) src_y = rh - 1;
            pixels[y * width + x] = g_renderBuffer[src_y * rw + src_x];
        }
    }
}

// Multi-object scene SDF: evaluates all objects, union via smooth blend
struct SceneObjectSDF {
    int sceneType;
    float px, py, pz;
    float sx, sy, sz;
    uint32_t color;
    float rotation;
    float boundRadius;
    // Precomputed per-object constants (eliminates trig/div per SDF call)
    float cosRot, sinRot;
    float invSx, invSy, invSz;
    float scaleMin;
};

__forceinline static float sdSceneMulti(const SceneObjectSDF* objs, int count, Vec3 p) {
    if (count == 0) return 1000.0f;
    float d = 1000.0f;
    for (int i = 0; i < count; i++) {
        float dx = p.x - objs[i].px, dy = p.y - objs[i].py, dz = p.z - objs[i].pz;
        float distSq = dx*dx + dy*dy + dz*dz;
        float br = objs[i].boundRadius + d;
        if (distSq > br * br) continue;

        float opx = dx, opy = dy, opz = dz;
        if (objs[i].cosRot != 1.0f) {
            float rx = opx * objs[i].cosRot - opz * objs[i].sinRot;
            float rz = opx * objs[i].sinRot + opz * objs[i].cosRot;
            opx = rx; opz = rz;
        }
        Vec3 sp = { opx * objs[i].invSx, opy * objs[i].invSy, opz * objs[i].invSz };
        float dObj = sdPrimitive(objs[i].sceneType, sp) * objs[i].scaleMin;
        d = opSmoothUnion(d, dObj, 0.15f);
    }
    return d;
}

// AO: 4-tap hemisphere ambient occlusion using single-object SDF
__forceinline static float calcAO(Vec3 p, Vec3 n, const SceneObjectSDF& obj) {
    float occ = 0.0f;
    float sca = 1.0f;
    for (int i = 0; i < 4; i++) {
        float h = 0.01f + 0.12f * (float)i;
        auto singleSDF = [&](float qx, float qy, float qz) -> float {
            float opx = qx - obj.px, opy = qy - obj.py, opz = qz - obj.pz;
            if (obj.cosRot != 1.0f) {
                float rx = opx * obj.cosRot - opz * obj.sinRot;
                float rz = opx * obj.sinRot + opz * obj.cosRot;
                opx = rx; opz = rz;
            }
            return sdPrimitive(obj.sceneType, {opx * obj.invSx, opy * obj.invSy, opz * obj.invSz});
        };
        float d = singleSDF(p.x + n.x*h, p.y + n.y*h, p.z + n.z*h);
        occ += (h - d) * sca;
        sca *= 0.95f;
    }
    return 1.0f - fmaxf(0.0f, fminf(1.0f, 3.0f * occ));
}

// Soft shadow: march toward light using single-object SDF
__forceinline static float calcSoftShadow(Vec3 ro, Vec3 rd, const SceneObjectSDF& obj, float mint, float maxt, float k) {
    float res = 1.0f;
    float t = mint;
    for (int i = 0; i < 12; i++) {
        Vec3 p = vec3_add(ro, vec3_scale(rd, t));
        float opx = p.x - obj.px, opy = p.y - obj.py, opz = p.z - obj.pz;
        if (obj.cosRot != 1.0f) {
            float rx = opx * obj.cosRot - opz * obj.sinRot;
            float rz = opx * obj.sinRot + opz * obj.cosRot;
            opx = rx; opz = rz;
        }
        float d = sdPrimitive(obj.sceneType, {opx * obj.invSx, opy * obj.invSy, opz * obj.invSz});
        if (d < 0.001f) return 0.0f;
        res = fminf(res, k * d / t);
        t += fmaxf(d, 0.01f);
        if (t > maxt) break;
    }
    return fmaxf(res, 0.0f);
}

// Scene-level AABB for early ray rejection
struct SceneAABB {
    float minX, minY, minZ;
    float maxX, maxY, maxZ;
    void reset() { minX = minY = minZ = 1e30f; maxX = maxY = maxZ = -1e30f; }
    void include(float x, float y, float z, float r) {
        if (x - r < minX) minX = x - r; if (y - r < minY) minY = y - r; if (z - r < minZ) minZ = z - r;
        if (x + r > maxX) maxX = x + r; if (y + r > maxY) maxY = y + r; if (z + r > maxZ) maxZ = z + r;
    }
};

__forceinline static bool rayMissesAABB(Vec3 ro, Vec3 rd, const SceneAABB& box) {
    float tmin = -1e30f, tmax = 1e30f;
    if (rd.x != 0.0f) { float t1 = (box.minX - ro.x) / rd.x; float t2 = (box.maxX - ro.x) / rd.x; if (t1 > t2) { float tmp = t1; t1 = t2; t2 = tmp; } tmin = t1 > tmin ? t1 : tmin; tmax = t2 < tmax ? t2 : tmax; }
    if (rd.y != 0.0f) { float t1 = (box.minY - ro.y) / rd.y; float t2 = (box.maxY - ro.y) / rd.y; if (t1 > t2) { float tmp = t1; t1 = t2; t2 = tmp; } tmin = t1 > tmin ? t1 : tmin; tmax = t2 < tmax ? t2 : tmax; }
    if (rd.z != 0.0f) { float t1 = (box.minZ - ro.z) / rd.z; float t2 = (box.maxZ - ro.z) / rd.z; if (t1 > t2) { float tmp = t1; t1 = t2; t2 = tmp; } tmin = t1 > tmin ? t1 : tmin; tmax = t2 < tmax ? t2 : tmax; }
    return tmax < 0.0f || tmin > tmax;
}

// Multi-object scene tile renderer
static void renderMultiPrimitiveTile(uint32_t* pixels, int width, int height,
                                     const SceneObjectSDF* objs, int objCount,
                                     Mat4 rot, int tile_x, int tile_y,
                                     XRProfiler* prof, const SceneAABB& sceneBox) {
    int start_x = tile_x * TILE_SIZE_3D;
    int start_y = tile_y * TILE_SIZE_3D;
    int end_x = start_x + TILE_SIZE_3D;
    int end_y = start_y + TILE_SIZE_3D;
    if (end_x > width) end_x = width;
    if (end_y > height) end_y = height;

    float aspect = (float)width / height;
    float fov = 0.5f;
    Vec3 cam_pos = {0.0f, 0.0f, 4.0f};
    float camYaw = 0.0f, camPitch = 0.0f;
    if (g_camera.active) {
        cam_pos = { g_camera.posX, g_camera.posY, g_camera.posZ };
        camYaw = g_camera.yaw * 3.14159265f / 180.0f;
        camPitch = g_camera.pitch * 3.14159265f / 180.0f;
        fov = g_camera.fov * 0.5f / 75.0f;
    }
    float cy = cosf(camYaw), sy = sinf(camYaw);
    float cp = cosf(camPitch), sp = sinf(camPitch);

    Vec3 lightDir = vec3_norm({0.5f, 0.8f, 0.3f});
    float invWidth = 1.0f / width;
    float invHeight = 1.0f / height;

    long long localSteps = 0, localMaxSteps = 0, localSDFCalls = 0;
    long long localNormalSDFs = 0, localClosestSearches = 0, localHits = 0;
    long long localRays = 0;

    for (int y = start_y; y < end_y; y++) {
        for (int x = start_x; x < end_x; x++) {
            float ndc_x = (2.0f * x * invWidth - 1.0f) * aspect * fov;
            float ndc_y = (1.0f - 2.0f * y * invHeight) * fov;
            Vec3 ray_dir = {ndc_x, ndc_y, -1.0f};
            if (g_camera.active) {
                float yawed_x = ray_dir.x * cy - ray_dir.z * sy;
                float yawed_z = ray_dir.x * sy + ray_dir.z * cy;
                ray_dir.x = yawed_x;
                ray_dir.y = ray_dir.y * cp - yawed_z * sp;
                ray_dir.z = ray_dir.y * sp + yawed_z * cp;
            }
            ray_dir = vec3_norm(ray_dir);

            // Opt1: Early ray rejection — skip rays that miss scene AABB
            localRays++;
            if (objCount == 0 || rayMissesAABB(cam_pos, ray_dir, sceneBox)) {
                pixels[y * width + x] = 0xFF1a1a2e;
                continue;
            }

            float t = 0.0f;
            bool hit = false;
            int steps = 0;
            for (int i = 0; i < SDF_MAX_ITER; i++) {
                Vec3 p = vec3_add(cam_pos, vec3_scale(ray_dir, t));
                float d = sdSceneMulti(objs, objCount, p);
                localSDFCalls++;
                steps++;
                if (d < SDF_EPSILON) { hit = true; break; }
                t += d * 0.65f;
                if (t > 12.0f) break;
            }
            localSteps += steps;
            if (steps > localMaxSteps) localMaxSteps = steps;

            uint32_t color = 0xFF1a1a2e;
            if (hit) {
                localHits++;
                Vec3 hit_pos = vec3_add(cam_pos, vec3_scale(ray_dir, t));

                // Find closest object (used for color AND normal estimation)
                int closestIdx = 0;
                float closestD = 1000.0f;
                localClosestSearches++;
                for (int i = 0; i < objCount; i++) {
                    float dx = hit_pos.x - objs[i].px, dy = hit_pos.y - objs[i].py, dz = hit_pos.z - objs[i].pz;
                    float opx = dx, opy = dy, opz = dz;
                    if (objs[i].cosRot != 1.0f) {
                        float rx = opx * objs[i].cosRot - opz * objs[i].sinRot;
                        float rz = opx * objs[i].sinRot + opz * objs[i].cosRot;
                        opx = rx; opz = rz;
                    }
                    Vec3 sp2 = { opx * objs[i].invSx, opy * objs[i].invSy, opz * objs[i].invSz };
                    float dObj = sdPrimitive(objs[i].sceneType, sp2);
                    if (dObj < closestD) { closestD = dObj; closestIdx = i; }
                }

                // Normal estimation (4 taps)
                const SceneObjectSDF& obj = objs[closestIdx];
                float h = 0.003f;
                auto singleSDF = [&](float qx, float qy, float qz) -> float {
                    float opx = qx - obj.px, opy = qy - obj.py, opz = qz - obj.pz;
                    if (obj.cosRot != 1.0f) {
                        float rx = opx * obj.cosRot - opz * obj.sinRot;
                        float rz = opx * obj.sinRot + opz * obj.cosRot;
                        opx = rx; opz = rz;
                    }
                    return sdPrimitive(obj.sceneType, {opx * obj.invSx, opy * obj.invSy, opz * obj.invSz});
                };
                localNormalSDFs += 4;
                float n0 = singleSDF(hit_pos.x+h, hit_pos.y-h, hit_pos.z-h);
                float n1 = singleSDF(hit_pos.x-h, hit_pos.y+h, hit_pos.z-h);
                float n2 = singleSDF(hit_pos.x-h, hit_pos.y-h, hit_pos.z+h);
                float n3 = singleSDF(hit_pos.x+h, hit_pos.y+h, hit_pos.z+h);
                Vec3 n;
                n.x = n0 + n1 - n2 - n3;
                n.y = -n0 + n1 - n2 + n3;
                n.z = -n0 + n1 + n2 - n3;
                float invLen = fastInvSqrt(n.x*n.x + n.y*n.y + n.z*n.z);
                n.x *= invLen; n.y *= invLen; n.z *= invLen;

                // Ambient occlusion
                float ao = calcAO(hit_pos, n, obj);

                // Soft shadow toward light
                Vec3 shadowOrigin = vec3_add(hit_pos, vec3_scale(n, 0.02f));
                float shadow = calcSoftShadow(shadowOrigin, lightDir, obj, 0.02f, 8.0f, 8.0f);

                // Blinn-Phong specular
                Vec3 viewDir = vec3_scale(ray_dir, -1.0f);
                Vec3 halfDir = vec3_norm(vec3_add(viewDir, lightDir));
                float spec = fmaxf(0.0f, vec3_dot(n, halfDir));
                spec = spec * spec * spec * spec;  // high shininess

                float diffuse = fmaxf(0.0f, vec3_dot(n, lightDir));
                float lighting = 0.05f + diffuse * 0.95f * shadow;

                float br = ((obj.color >> 16) & 0xFF) / 255.0f;
                float bg = ((obj.color >> 8) & 0xFF) / 255.0f;
                float bb = (obj.color & 0xFF) / 255.0f;
                if (br < 0.05f && bg < 0.05f && bb < 0.05f) { br = bg = bb = 0.7f; }

                // Apply AO + shadow + specular
                float r = br * lighting * ao + spec * 0.35f;
                float g = bg * lighting * ao + spec * 0.35f;
                float b = bb * lighting * ao + spec * 0.35f;

                // Rim light (soft Fresnel)
                float rim = 1.0f - fmaxf(0.0f, vec3_dot(n, viewDir));
                rim = rim * rim * 0.25f;
                r += rim; g += rim; b += rim;

                int ir = (int)(fminf(1.0f, r) * 255);
                int ig = (int)(fminf(1.0f, g) * 255);
                int ib = (int)(fminf(1.0f, b) * 255);
                color = (0xFFu << 24) | (ir << 16) | (ig << 8) | ib;
            } else {
                // Gradient sky background
                float t_sky = 0.5f * (ray_dir.y + 1.0f);
                float sr = (1.0f - t_sky) * 0.10f + t_sky * 0.32f;
                float sg = (1.0f - t_sky) * 0.10f + t_sky * 0.48f;
                float sb = (1.0f - t_sky) * 0.18f + t_sky * 0.68f;
                int ir = (int)(sr * 255);
                int ig = (int)(sg * 255);
                int ib = (int)(sb * 255);
                color = (0xFFu << 24) | (ir << 16) | (ig << 8) | ib;
            }
            pixels[y * width + x] = color;
        }
    }

    // Merge local stats into per-thread profiler
    prof->totalRays += localRays;
    prof->totalSteps += localSteps;
    if (localMaxSteps > prof->maxSteps) prof->maxSteps = localMaxSteps;
    prof->totalSDFCalls += localSDFCalls;
    prof->totalNormalSDFs += localNormalSDFs;
    prof->totalClosestSearches += localClosestSearches;
    prof->totalHits += localHits;
}

// Multi-object scene frame renderer: renders all objects in one scene
struct MultiPrimitiveTileArgs {
    uint32_t* pixels;
    int width, height;
    const SceneObjectSDF* objs;
    int objCount;
    Mat4 rot;
    int tile_start, tile_end, tiles_x;
    XRProfiler* prof; // per-thread profiler
    SceneAABB sceneBox; // scene AABB for early ray rejection
};

static void multiPrimitiveTileWorker(MultiPrimitiveTileArgs* args) {
    for (int idx = args->tile_start; idx < args->tile_end; idx++) {
        int tile_x = idx % args->tiles_x;
        int tile_y = idx / args->tiles_x;
        renderMultiPrimitiveTile(args->pixels, args->width, args->height,
                                 args->objs, args->objCount, args->rot, tile_x, tile_y,
                                 args->prof, args->sceneBox);
    }
}

void renderMultiPrimitiveFrame(uint32_t* pixels, int width, int height,
                                      const std::vector<XRSceneObject>& objects) {
    if (objects.empty()) return;

    LARGE_INTEGER t0, t1, t2, t3;
    QueryPerformanceCounter(&t0);

    int max_w = 240, max_h = 180;
    float aspect = (float)width / height;
    int rw, rh;
    if (aspect > 1.0f) {
        rw = max_w;
        rh = (int)(rw / aspect);
        if (rh > max_h) { rh = max_h; rw = (int)(rh * aspect); }
    } else {
        rh = max_h;
        rw = (int)(rh * aspect);
        if (rw > max_w) { rw = max_w; rh = (int)(rw / aspect); }
    }
    if (rw < 1) rw = 1;
    if (rh < 1) rh = 1;

    g_renderBuffer.resize(rw * rh);

    Mat4 rot = mat4_rotate_y(0.0f);

    // Compute frustum from camera for culling
    Vec3 camPos = {0.0f, 0.0f, 4.0f};
    float camYaw = 0.0f, camPitch = 0.0f, camFov = 60.0f;
    if (g_camera.active) {
        camPos = { g_camera.posX, g_camera.posY, g_camera.posZ };
        camYaw = g_camera.yaw;
        camPitch = g_camera.pitch;
        camFov = g_camera.fov;
    }
    float yawRad = camYaw * 3.14159265f / 180.0f;
    float pitchRad = camPitch * 3.14159265f / 180.0f;
    float cy = cosf(yawRad), sy = sinf(yawRad);
    float cp = cosf(pitchRad), sp = sinf(pitchRad);
    Vec3 forward = { -sy * cp, sp, -cy * cp };
    Vec3 target = vec3_add(camPos, forward);
    Vec3 up = { 0.0f, 1.0f, 0.0f };
    Mat4 view = mat4_look_at(camPos, target, up);
    Mat4 proj = mat4_perspective(camFov * 3.14159265f / 180.0f, aspect, 0.1f, 100.0f);
    Mat4 vp = mat4_mul(proj, view);
    Frustum frustum = frustumFromViewProj(vp);

    QueryPerformanceCounter(&t1);

    // Build SceneObjectSDF array with frustum culling
    int objTotal = (int)objects.size();
    std::vector<SceneObjectSDF> sdfObjs;
    sdfObjs.reserve(objects.size());
    for (size_t i = 0; i < objects.size(); i++) {
        Vec3 objPos = { objects[i].posX, objects[i].posY, objects[i].posZ };
        float br = fmaxf(objects[i].sizeX, fmaxf(objects[i].sizeY, objects[i].sizeZ)) * 1.2f;
        if (!sphereInFrustum(frustum, objPos, br)) continue;

        SceneObjectSDF s;
        s.sceneType = objects[i].sceneType;
        s.px = objPos.x; s.py = objPos.y; s.pz = objPos.z;
        s.sx = objects[i].sizeX; s.sy = objects[i].sizeY; s.sz = objects[i].sizeZ;
        s.color = objects[i].color;
        s.rotation = objects[i].rotation;
        s.boundRadius = br;
        float rad = objects[i].rotation;
        s.cosRot = cosf(rad); s.sinRot = sinf(rad);
        s.invSx = 1.0f / fmaxf(s.sx, 0.001f);
        s.invSy = 1.0f / fmaxf(s.sy, 0.001f);
        s.invSz = 1.0f / fmaxf(s.sz, 0.001f);
        s.scaleMin = fminf(fminf(s.sx, s.sy), s.sz);
        sdfObjs.push_back(s);
    }

    QueryPerformanceCounter(&t2);

    SceneAABB sceneBox;
    sceneBox.reset();
    for (auto& s : sdfObjs) {
        sceneBox.include(s.px, s.py, s.pz, s.boundRadius);
    }

    int tiles_x = (rw + TILE_SIZE_3D - 1) / TILE_SIZE_3D;
    int tiles_y = (rh + TILE_SIZE_3D - 1) / TILE_SIZE_3D;
    int total_tiles = tiles_x * tiles_y;

    unsigned int num_threads = std::thread::hardware_concurrency();
    if (num_threads < 1) num_threads = 1;
    if ((int)num_threads > total_tiles) num_threads = total_tiles;

    std::vector<std::thread> threads;
    std::vector<MultiPrimitiveTileArgs> mArgs(num_threads);
    std::vector<XRProfiler> threadProfs(num_threads);

    int tiles_per_thread = total_tiles / num_threads;
    int remainder = total_tiles % num_threads;
    int start_idx = 0;
    for (unsigned int i = 0; i < num_threads; i++) {
        int count = tiles_per_thread + (i < (unsigned int)remainder ? 1 : 0);
        mArgs[i].pixels = g_renderBuffer.data();
        mArgs[i].width = rw;
        mArgs[i].height = rh;
        mArgs[i].objs = sdfObjs.data();
        mArgs[i].objCount = (int)sdfObjs.size();
        mArgs[i].rot = rot;
        mArgs[i].tile_start = start_idx;
        mArgs[i].tile_end = start_idx + count;
        mArgs[i].tiles_x = tiles_x;
        mArgs[i].prof = &threadProfs[i];
        mArgs[i].sceneBox = sceneBox;
        start_idx += count;
        threads.emplace_back(multiPrimitiveTileWorker, &mArgs[i]);
    }
    for (auto& t : threads) t.join();

    QueryPerformanceCounter(&t3);

    // Merge thread profilers into frame profiler
    for (auto& tp : threadProfs) {
        g_frameProfile.totalRays += tp.totalRays;
        g_frameProfile.totalSteps += tp.totalSteps;
        if (tp.maxSteps > g_frameProfile.maxSteps) g_frameProfile.maxSteps = tp.maxSteps;
        g_frameProfile.totalSDFCalls += tp.totalSDFCalls;
        g_frameProfile.totalNormalSDFs += tp.totalNormalSDFs;
        g_frameProfile.totalClosestSearches += tp.totalClosestSearches;
        g_frameProfile.totalHits += tp.totalHits;
    }
    g_frameProfile.objectsTotal += objTotal;
    g_frameProfile.objectsVisible += (int)sdfObjs.size();
    g_frameProfile.frustumCullMs += qpcMs(t0, t1);
    g_frameProfile.sdfBuildMs += qpcMs(t1, t2);
    g_frameProfile.tileRenderMs += qpcMs(t2, t3);
    g_frameProfile.cpuRenderMs += qpcMs(t0, t3);

    float scale_x = (float)rw / width;
    float scale_y = (float)rh / height;
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            int src_x = (int)(x * scale_x);
            int src_y = (int)(y * scale_y);
            if (src_x >= rw) src_x = rw - 1;
            if (src_y >= rh) src_y = rh - 1;
            pixels[y * width + x] = g_renderBuffer[src_y * rw + src_x];
        }
    }
}

// --- Tree Rendering (3D projection, ported from tree_final_flip.c) ---
static const bool TREE_INVERTED = true;

static void drawCircleFilled3D(uint32_t* pixels, int width, int height,
                                int cx, int cy, int radius,
                                uint8_t r, uint8_t g, uint8_t b) {
    for (int py = cy - radius; py <= cy + radius; py++) {
        for (int px = cx - radius; px <= cx + radius; px++) {
            if (px < 0 || px >= width || py < 0 || py >= height) continue;
            float dx = px - cx, dy = py - cy;
            if (dx*dx + dy*dy <= radius*radius) {
                pixels[py * width + px] = (0xFFu << 24) | (r << 16) | (g << 8) | b;
            }
        }
    }
}

static void drawTree3D(uint32_t* pixels, int width, int height, Mat4 view) {
    float scale = 0.8f;
    float trunk_h = 2.2f * scale;
    Vec3 root, trunk_top;
    float trunk_top_y;

    if (TREE_INVERTED) {
        root = {0, 0.5f, 0};
        trunk_top_y = 0.5f - trunk_h;
    } else {
        root = {0, -0.5f, 0};
        trunk_top_y = -0.5f + trunk_h;
    }
    trunk_top = {0, trunk_top_y, 0};

    Vec3 tb = mat4_mul_vec3(view, root);
    Vec3 tt = mat4_mul_vec3(view, trunk_top);
    Vec3 pb = project(tb, width, height);
    Vec3 pt = project(tt, width, height);

    // Trunk: thick, brown (139, 90, 43)
    float trunk_pixels = 16.0f * scale;
    for (float t = 0; t <= 1.0f; t += 0.01f) {
        float lx = pb.x + (pt.x - pb.x) * t;
        float ly = pb.y + (pt.y - pb.y) * t;
        int ix = (int)lx, iy = (int)ly;
        for (int dy = -(int)trunk_pixels/2; dy <= (int)trunk_pixels/2; dy++) {
            for (int dx = -(int)trunk_pixels/2; dx <= (int)trunk_pixels/2; dx++) {
                int px = ix + dx, py = iy + dy;
                if (px < 0 || px >= width || py < 0 || py >= height) continue;
                if (dx*dx + dy*dy <= (int)(trunk_pixels*trunk_pixels/4)) {
                    pixels[py * width + px] = (0xFFu << 24) | (139 << 16) | (90 << 8) | 43;
                }
            }
        }
    }

    // Crown: small, at trunk top
    float crown_radius = 0.25f * scale;
    float crown_offset = 0.6f * scale;
    Vec3 crown_center;
    if (TREE_INVERTED) {
        crown_center = {0, trunk_top_y - crown_offset, 0};
    } else {
        crown_center = {0, trunk_top_y + crown_offset, 0};
    }

    Vec3 cc = mat4_mul_vec3(view, crown_center);
    Vec3 cp = project(cc, width, height);
    drawCircleFilled3D(pixels, width, height,
                       (int)cp.x, (int)cp.y,
                       (int)(crown_radius * height / 3.0f),
                       30, 180, 30);

    // Sub-spheres
    for (int i = 0; i < 6; i++) {
        float theta = i * 3.14159f * 2.0f / 6.0f;
        float phi = 1.0f + 0.3f * sinf(i * 1.5f);
        Vec3 offset = {
            crown_radius * 0.9f * sinf(theta) * sinf(phi),
            crown_radius * 0.4f * cosf(phi) + crown_radius * 0.3f,
            crown_radius * 0.9f * cosf(theta) * sinf(phi)
        };
        Vec3 sub_center = vec3_add(crown_center, offset);
        if (!TREE_INVERTED && sub_center.y < trunk_top_y + 0.1f)
            sub_center.y = trunk_top_y + 0.1f;
        if (TREE_INVERTED && sub_center.y > trunk_top_y - 0.1f)
            sub_center.y = trunk_top_y - 0.1f;
        Vec3 sc = mat4_mul_vec3(view, sub_center);
        Vec3 sp = project(sc, width, height);
        int radius = (int)(crown_radius * 0.4f * height / 3.0f);
        drawCircleFilled3D(pixels, width, height,
                           (int)sp.x, (int)sp.y, radius,
                           30, (uint8_t)(160 + i * 8), 30);
    }
}

static void renderTreeFrame(uint32_t* pixels, int width, int height, float time) {
    // Clear to dark background
    for (int i = 0; i < width * height; i++) {
        pixels[i] = (0xFFu << 24) | (25 << 16) | (30 << 8) | 40;
    }

    // Camera: close orbit (radius 2.0)
    float orbit_radius = 2.0f;
    float cam_height = 0.1f;
    float angle = time * 0.25f;

    Vec3 eye = {orbit_radius * cosf(angle), cam_height, orbit_radius * sinf(angle)};
    Vec3 target = {0, cam_height, 0};
    Vec3 up = {0, 1, 0};
    Mat4 view = mat4_look_at(eye, target, up);

    drawTree3D(pixels, width, height, view);
}

// --- Canvas3D render dispatcher ---
static void renderCanvas3D(XRCanvas3DCommand& canvas) {
    int w = canvas.width;
    int h = canvas.height;
    if (w < 1) w = 1;
    if (h < 1) h = 1;

    if ((int)canvas.pixels.size() != w * h) {
        canvas.pixels.resize(w * h);
    }

    // Multi-object scene mode: render all objects in one unified scene
    if (!canvas.sceneObjects.empty()) {
        renderMultiPrimitiveFrame(canvas.pixels.data(), w, h, canvas.sceneObjects);
    } else if (canvas.sceneType == 0) {
        renderMushroomFrame(canvas.pixels.data(), w, h, canvas.time);
    } else if (canvas.sceneType == 1) {
        renderTreeFrame(canvas.pixels.data(), w, h, canvas.time);
    } else if (canvas.sceneType >= 2 && canvas.sceneType <= 9) {
        renderPrimitiveFrame(canvas.pixels.data(), w, h, canvas.time, canvas.sceneType, canvas.color, canvas.rotation);
    } else {
        renderMushroomFrame(canvas.pixels.data(), w, h, canvas.time);
    }

    canvas.needsRender = false;
}

bool ensureWindowClass() {
    if (g_classRegistered) {
        return true;
    }

    g_instance = GetModuleHandleA(nullptr);

    WNDCLASSA wc{};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = XrWindowProc;
    wc.hInstance = g_instance;
    wc.hCursor = LoadCursorA(nullptr, MAKEINTRESOURCEA(32512));
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = "XfawaXraphicsWindow";

    if (RegisterClassA(&wc) == 0) {
        return false;
    }

    g_classRegistered = true;
    return true;
}

extern "C" int xr_create_window(int width, int height, const char* title) {
    applyDefaultStyles();
    g_shouldClose = false;

    if (!ensureWindowClass()) {
        MessageBoxA(nullptr, "Failed to register Xraphics window class", "Xraphics", MB_ICONERROR);
        return 0;
    }

    // Convert UTF-8 title to wide char for CreateWindowExW
    wchar_t wtitle[256];
    if (title) {
        MultiByteToWideChar(CP_UTF8, 0, title, -1, wtitle, 256);
    } else {
        wcscpy(wtitle, L"xfawa");
    }

    g_window = CreateWindowExW(
        0,
        L"XfawaXraphicsWindow",
        wtitle,
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        width,
        height,
        nullptr,
        nullptr,
        g_instance,
        nullptr);

    if (!g_window) {
        MessageBoxA(nullptr, "Failed to create Xraphics window", "Xraphics", MB_ICONERROR);
        return 0;
    }

    // Initialize backends
    RECT rc;
    GetClientRect(g_window, &rc);
    RenderConfig renderCfg;
    renderCfg.width  = rc.right - rc.left;
    renderCfg.height = rc.bottom - rc.top;
    renderCfg.enableProfiling = true;
    g_cpuBackend.Init(g_window, renderCfg);
    g_glBackend.Init(g_window, renderCfg);
    g_activeCompute = &g_cpuBackend;
    g_activeDisplay = &g_glBackend;
#if XR_HAS_OPENCL
    // Try to init OpenCL backend; if successful, use it for compute
    g_clBackend.SetDisplayBackend(&g_glBackend);
    bool clOk = g_clBackend.Init(g_window, renderCfg);
    if (clOk) {
        g_activeCompute = &g_clBackend;
        printf("[Backend] Using OpenCL compute backend.\n");
    } else {
        printf("[Backend] OpenCL init failed. Falling back to CPU compute.\n");
    }
#endif

    return 1;
}

extern "C" int xr_show_window() {
    if (!g_window) {
        return 0;
    }

    ShowWindow(g_window, SW_SHOWNORMAL);
    UpdateWindow(g_window);
    return 1;
}

extern "C" int xr_poll_events() {
    MSG msg{};
    while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            g_shouldClose = true;
        }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    Sleep(1);
    return g_shouldClose ? 0 : 1;
}

extern "C" int xr_should_close() {
    return g_shouldClose ? 1 : 0;
}

extern "C" int xr_begin_frame() {
    g_rects.clear();
    g_texts.clear();
    // Clear scene objects for this frame (rebuilt by xr_add_scene_object calls)
    for (auto& canvas : g_canvas3d) {
        if (!canvas.sceneObjects.empty()) {
            canvas.sceneObjects.clear();
        }
    }
    // Don't clear g_buttons - keep animation state
    return 1;
}

extern "C" int xr_end_frame() {
    if (!g_window) {
        return 0;
    }

    InvalidateRect(g_window, nullptr, FALSE);
    UpdateWindow(g_window);
    return 1;
}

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
    if (!buttonLog) {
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

    if (XRBoxCommand* existing = findBoxById(boxId)) {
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

XRInputCommand* findInputById(const std::string& id) {
    for (auto& input : g_inputs) {
        if (input.id == id) {
            return &input;
        }
    }
    return nullptr;
}

extern "C" const char* xr_draw_input(int x, int y, int width, int height, const char* id, const char* varName) {
    const std::string inputId = id ? id : "";
    const std::string inputVar = varName ? varName : "";
    if (inputId.empty()) {
        return "";
    }

    XRInputCommand* existing = findInputById(inputId);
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

extern "C" int xr_append_box(const char* id, const char* text) {
    const std::string boxId = id ? id : "";
    const std::string appendText = text ? text : "";
    if (boxId.empty()) {
        return 0;
    }

    XRBoxCommand* box = findBoxById(boxId);
    if (!box) {
        return 0;
    }

    if (!box->text.empty()) {
        box->text += "\r\n";
    }
    box->text += appendText;

    if (g_window) {
        InvalidateRect(g_window, nullptr, FALSE);
        UpdateWindow(g_window);
    }

    return 1;
}

extern "C" int xr_load_style(const char* path) {
    applyDefaultStyles();

    if (!path || *path == '\0') {
        return 0;
    }

    std::filesystem::path resolved = resolveStylePath(path);
    return parseXssFile(resolved) ? 1 : 0;
}

extern "C" int xr_set_clear_color(unsigned int color) {
    g_clearColor = RGB(color & 0xFF, (color >> 8) & 0xFF, (color >> 16) & 0xFF);
    return 1;
}

// ====================== 3D Canvas API ======================

extern "C" int xr_draw_canvas3d(int x, int y, int width, int height, int sceneType, float time, uint32_t color, float rotation) {
    if (width < 1 || height < 1) return 0;

    // Check if a canvas at this position already exists
    XRCanvas3DCommand* existing = nullptr;
    for (auto& canvas : g_canvas3d) {
        if (canvas.x == x && canvas.y == y) {
            existing = &canvas;
            break;
        }
    }

    if (existing) {
        // Update existing canvas
        if (existing->width != width || existing->height != height) {
            existing->width = width;
            existing->height = height;
            existing->pixels.clear();
        }
        existing->sceneType = sceneType;
        existing->color = color;
        existing->rotation = rotation;
        // Don't overwrite time if autoAnimate is on (WM_TIMER manages it)
        if (!existing->autoAnimate) {
            existing->time = time;
        }
        existing->needsRender = true;
        return 1;
    }

    // Create new canvas
    XRCanvas3DCommand canvas;
    canvas.x = x;
    canvas.y = y;
    canvas.width = width;
    canvas.height = height;
    canvas.sceneType = sceneType;
    canvas.time = time;
    canvas.color = color;
    canvas.rotation = rotation;
    canvas.autoAnimate = true;
    canvas.needsRender = true;
    g_canvas3d.push_back(std::move(canvas));

    // Set up animation timer if not already active
    if (g_canvas3dTimerId == 0 && g_window) {
        g_canvas3dTimerId = SetTimer(g_window, 1, 33, nullptr);  // ~30 FPS
        g_canvas3dLastTick = GetTickCount();
    }

    return 1;
}

extern "C" int xr_set_canvas3d_auto_animate(int autoAnimate) {
    for (auto& canvas : g_canvas3d) {
        canvas.autoAnimate = (autoAnimate != 0);
    }
    return 1;
}

extern "C" int xr_clear_canvas3d() {
    g_canvas3d.clear();
    if (g_canvas3dTimerId != 0 && g_window) {
        KillTimer(g_window, g_canvas3dTimerId);
        g_canvas3dTimerId = 0;
    }
    return 1;
}

// ====================== Multi-Object Scene API ======================

// Get or create the single scene canvas (full-window, used for all x3d objects)
static XRCanvas3DCommand& getSceneCanvas() {
    // Scene canvas is always at index 0 if it exists, or we create it
    for (auto& c : g_canvas3d) {
        if (!c.sceneObjects.empty() || (c.x == 0 && c.y == 0 && c.sceneType == 10)) {
            return c;
        }
    }
    // Create new scene canvas (sceneType=10 means unified scene mode)
    XRCanvas3DCommand scene;
    scene.x = 0;
    scene.y = 0;
    scene.sceneType = 10;
    scene.autoAnimate = true;
    scene.needsRender = true;

    // Use current window size
    if (g_window) {
        RECT cr;
        GetClientRect(g_window, &cr);
        scene.width = cr.right - cr.left;
        scene.height = cr.bottom - cr.top;
    } else {
        scene.width = 800;
        scene.height = 600;
    }

    g_canvas3d.push_back(std::move(scene));
    return g_canvas3d.back();
}

extern "C" int xr_add_scene_object(int sceneType, float px, float py, float pz,
                                    float sx, float sy, float sz,
                                    uint32_t color, float rotation) {
    auto& canvas = getSceneCanvas();
    XRSceneObject obj;
    obj.sceneType = sceneType;
    obj.posX = px; obj.posY = py; obj.posZ = pz;
    obj.sizeX = sx; obj.sizeY = sy; obj.sizeZ = sz;
    obj.color = color;
    obj.rotation = rotation;
    canvas.sceneObjects.push_back(std::move(obj));
    canvas.needsRender = true;

    if (g_canvas3dTimerId == 0 && g_window) {
        g_canvas3dTimerId = SetTimer(g_window, 1, 33, nullptr);
        g_canvas3dLastTick = GetTickCount();
    }
    return 1;
}

extern "C" int xr_clear_scene_objects() {
    auto& canvas = getSceneCanvas();
    canvas.sceneObjects.clear();
    canvas.needsRender = true;
    return 1;
}

// ====================== Input & Camera API (api.txt) ======================

// Keyboard: returns 1 if key is currently pressed, 0 otherwise.
// keyCode is a Win32 VK code (e.g. 'W'=0x57, VK_SPACE=0x20, VK_SHIFT=0x10, VK_CONTROL=0x11)
extern "C" int xr_get_key(int keyCode) {
    if (keyCode < 0 || keyCode >= 256) return 0;
    return g_keys[keyCode] ? 1 : 0;
}

// Mouse position (client coordinates)
extern "C" int xr_get_mouse_x() { return g_mouseX; }
extern "C" int xr_get_mouse_y() { return g_mouseY; }
// Mouse delta since last frame
extern "C" int xr_get_mouse_dx() { return g_mouseDx; }
extern "C" int xr_get_mouse_dy() { return g_mouseDy; }
// Mouse buttons: button 0=left, 1=right, 2=middle
extern "C" int xr_get_mouse_button(int button) {
    if (button == 0) return g_mouseLeft ? 1 : 0;
    if (button == 1) return g_mouseRight ? 1 : 0;
    if (button == 2) return g_mouseMiddle ? 1 : 0;
    return 0;
}
// Mouse wheel delta (accumulated since last frame)
extern "C" int xr_get_mouse_wheel() { return g_mouseWheel; }

// Camera: create/set the active camera
extern "C" void xr_camera_create(float posX, float posY, float posZ, float yaw, float pitch, float fov) {
    g_camera.posX = posX;
    g_camera.posY = posY;
    g_camera.posZ = posZ;
    g_camera.yaw = yaw;
    g_camera.pitch = pitch;
    g_camera.fov = fov;
    g_camera.active = true;
}

// Camera move: direction 0=forward, 1=backward, 2=left, 3=right, 4=up, 5=down
// Movement is relative to camera yaw (not world coords)
extern "C" void xr_camera_move(int direction, float distance) {
    float yawRad = g_camera.yaw * 3.14159265f / 180.0f;
    // Forward direction (in XZ plane): (-sin(yaw), 0, -cos(yaw))
    // yaw=180 => forward = (0, 0, -1) i.e. towards -Z (default view direction)
    float fwdX = -sinf(yawRad);
    float fwdZ = -cosf(yawRad);
    // Right direction (perpendicular to forward): (cos(yaw), 0, -sin(yaw))
    float rightX = cosf(yawRad);
    float rightZ = -sinf(yawRad);

    switch (direction) {
        case 0: g_camera.posX += fwdX * distance; g_camera.posZ += fwdZ * distance; break;
        case 1: g_camera.posX -= fwdX * distance; g_camera.posZ -= fwdZ * distance; break;
        case 2: g_camera.posX -= rightX * distance; g_camera.posZ -= rightZ * distance; break;
        case 3: g_camera.posX += rightX * distance; g_camera.posZ += rightZ * distance; break;
        case 4: g_camera.posY += distance; break;
        case 5: g_camera.posY -= distance; break;
    }
}

// Camera look: adjust yaw and pitch by deltas (degrees)
extern "C" void xr_camera_look(float deltaYaw, float deltaPitch) {
    g_camera.yaw += deltaYaw;
    g_camera.pitch += deltaPitch;
    // Clamp pitch to avoid gimbal lock
    if (g_camera.pitch > 89.0f) g_camera.pitch = 89.0f;
    if (g_camera.pitch < -89.0f) g_camera.pitch = -89.0f;
}

// Camera property getters
extern "C" float xr_camera_get_pos_x() { return g_camera.posX; }
extern "C" float xr_camera_get_pos_y() { return g_camera.posY; }
extern "C" float xr_camera_get_pos_z() { return g_camera.posZ; }
extern "C" float xr_camera_get_yaw() { return g_camera.yaw; }
extern "C" float xr_camera_get_pitch() { return g_camera.pitch; }
extern "C" float xr_camera_get_fov() { return g_camera.fov; }

// Camera property setters (for camera.position = ..., camera.yaw = ..., etc.)
extern "C" void xr_camera_set_pos(float x, float y, float z) {
    g_camera.posX = x; g_camera.posY = y; g_camera.posZ = z;
}
extern "C" void xr_camera_set_yaw(float v) { g_camera.yaw = v; }
extern "C" void xr_camera_set_pitch(float v) { g_camera.pitch = v; }
extern "C" void xr_camera_set_fov(float v) { g_camera.fov = v; }

// Loop callback: register a function to be called each frame by WM_TIMER
extern "C" void xr_set_loop_callback(void (*fn)()) {
    g_loopCallback = fn;
    // Ensure the frame timer is running so the loop callback is invoked every frame,
    // even when no canvas3d objects exist (api.txt loop {} standalone usage).
    if (g_canvas3dTimerId == 0 && g_window) {
        g_canvas3dTimerId = SetTimer(g_window, 1, 33, nullptr);  // ~30 FPS
        g_canvas3dLastTick = GetTickCount();
    }
}

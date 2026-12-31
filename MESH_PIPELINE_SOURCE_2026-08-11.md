# Xraphics Mesh 渲染管线性能分析 —— 源码与测试资料收集包

> 收集时间：2026-08-11。仅收集，未修改任何源码，未提出优化方案。
> 全部代码段为当前工作区（working tree）最新版本，非 HEAD(a07721e) 旧版。
> 所有源文件为 UTF-8（无 BOM）。

**目录**

1. src/runtime/xfawa_winrt.cpp (4288 行)
2. src/runtime/xraphics/renderer/opengl/OpenGLBackend.cpp (605 行)
3. src/runtime/xraphics/renderer/opengl/OpenGLBackend.h (147 行)
4. src/runtime/xraphics/renderer/IRenderBackend.h (180 行)
5. src/runtime/xraphics/scene/SDFScene.h (417 行, untracked)
6. src/runtime/xraphics/surface/SurfaceExtractor.h (635 行, untracked)
7. test_results/_ab_log.txt (33 行)
8. _ab_out.txt —— 注意：用户指定的 test_results/_ab_out.txt 不存在，实际文件在仓库根目录 _ab_out.txt（run_ab_bench.ps1 输出到根目录）
9. test_results/run_ab_bench.ps1 (86 行)
10. optimization_log_2026-08-09.md (224 行, 方案7)
11. optimization_log_2026-08-11.md (36 行, 方案8)

重点（本包用途）：方案7 Pipeline Overlap（双 PBO 异步 readback + render-ahead present）与方案8 Color Baking 之后的渲染管线瓶颈定位（GPU draw / readback / present upload / SwapBuffers / PBO pipeline overlap）。




====================================================================================================
[1] SOURCE FILE: src/runtime/xfawa_winrt.cpp  (current working tree, 4288 lines, UTF-8)
====================================================================================================

#include <windows.h>
#include <windowsx.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

// Backend-agnostic renderer interface
#include "xraphics/renderer/IRenderBackend.h"
#include "xraphics/renderer/opengl/OpenGLBackend.h"
#include "xraphics/renderer/cpu/CPUBackend.h"
#include "xraphics/scene/SDFScene.h"
#include "xraphics/surface/SurfaceExtractor.h"
#if XR_HAS_OPENCL
#include "xraphics/renderer/opencl/OpenCLBackend.h"
#endif

// Log output control for the Xraphics runtime.
// Compiled programs call xr_set_xraphics_log() based on the xfawac.xfconf
// `xraphics_log` setting (default false = no log output). All console
// messages, profiler reports, and debug log files are gated on this flag.
bool g_xrLogEnabled = false;

extern "C" void xr_set_xraphics_log(int enabled) {
    g_xrLogEnabled = (enabled != 0);
}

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
    // P2 persistent scene: parameters stored once (not rebuilt every frame).
    // sceneObjects above is the materialized render list (kept in sync); sdfModel
    // is the persistent parameter store with version/dirty tracking that the
    // extractor/main path (P3+) consumes. sceneDeclIndex resets each frame and
    // acts as a slot counter so repeated declarations update in place.
    SDFModel sdfModel;
    int sceneDeclIndex = 0;
    uint64_t sdfIndexSyncedVersion = 0;  // last sdfModel.version whose grid/bounds were rebuilt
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
void updateAnimation(XRAnimation& anim) {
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

// Update all button animations
void updateButtonAnimations() {
    static int frameCount = 0;
    static FILE* logFile = nullptr;
    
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
static bool frameProfileEnabled() {
    static const bool enabled = []() {
        const char* v = getenv("XFAWA_PROFILE_FRAME");
        return v && atoi(v) != 0;
    }();
    return enabled;
}

struct XRProfiler {
    double frameTimeMs = 0;
    double cpuRenderMs = 0;
    double frustumCullMs = 0;
    double sdfBuildMs = 0;
    double tileRenderMs = 0;
    double compositingMs = 0;
    double gdiPaintMs = 0;
    double backendMs = 0;
    // P6 mesh main path stats
    double meshRenderMs = 0;   // per-frame chunk cull + GL raster + readback
    double meshExtractMs = 0;  // one-time chunked extraction (accumulated once)
    int chunksTotal = 0;       // chunks extracted (latest)
    int chunksVisible = 0;     // accumulated per frame
    long long trisTotal = 0;   // triangles extracted (latest)
    long long trisDrawn = 0;   // accumulated per frame

    // Fine-grained frame stage breakdown (XFAWA_PROFILE_FRAME=1)
    double updateMs = 0;       // updateButtonAnimations (UI)
    double rebuildMs = 0;      // SDFModel::RebuildAcceleration (scene update)
    double canvasMs = 0;       // non-scene 3D canvas renders (renderCanvas3D)
    double marchMs = 0;        // legacy march fallback / selftest march
    double cullBuildMs = 0;    // mesh path: camera/frustum + chunk cull + raster list build
    double meshUploadMs = 0;   // VBO/IBO glBufferData uploads
    double meshDrawMs = 0;     // glDrawElements loop
    double meshReadbackMs = 0; // glReadPixels (CPU/GPU sync) + flip
    double presentUploadMs = 0;// full-frame texture upload (GL backend)
    double presentDrawMs = 0;  // fullscreen quad + SwapBuffers
    long long extractFrames = 0;  // frames that ran a (sync) extraction
    long long rebuildFrames = 0;  // frames that rebuilt acceleration
    long long uploads = 0;        // mesh VBO/IBO uploads per frame
    long long readbacks = 0;      // glReadPixels calls per frame
    double meshFrameMs = 0;       // frameTimeMs summed over mesh-active frames
    long long meshActiveFrames = 0;
    double cleanFrameMs = 0;      // frameTimeMs summed over clean steady frames
    long long cleanFrames = 0;    // frames with no extraction and no GPU upload
    double maxFrameMs = 0;        // worst single frame
    double maxMeshRenderMs = 0;   // worst mesh render stage
    double maxBackendMs = 0;      // worst backend (present) stage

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
        tileRenderMs = compositingMs = gdiPaintMs = backendMs = 0;
        meshRenderMs = meshExtractMs = 0;
        updateMs = rebuildMs = canvasMs = marchMs = cullBuildMs = 0;
        meshUploadMs = meshDrawMs = meshReadbackMs = 0;
        presentUploadMs = presentDrawMs = 0;
        extractFrames = rebuildFrames = uploads = readbacks = 0;
        meshFrameMs = 0; meshActiveFrames = 0;
        cleanFrameMs = 0; cleanFrames = 0;
        maxFrameMs = maxMeshRenderMs = maxBackendMs = 0;
        totalRays = totalSteps = maxSteps = totalSDFCalls = 0;
        totalNormalSDFs = totalClosestSearches = totalHits = 0;
        objectsTotal = objectsVisible = 0;
        chunksTotal = chunksVisible = 0;
        trisTotal = trisDrawn = 0;
        frameCount = 0;
    }

    void accumulate(const XRProfiler& o) {
        frameTimeMs += o.frameTimeMs; cpuRenderMs += o.cpuRenderMs;
        frustumCullMs += o.frustumCullMs; sdfBuildMs += o.sdfBuildMs;
        tileRenderMs += o.tileRenderMs; compositingMs += o.compositingMs;
        gdiPaintMs += o.gdiPaintMs; backendMs += o.backendMs;
        meshRenderMs += o.meshRenderMs; meshExtractMs += o.meshExtractMs;
        updateMs += o.updateMs; rebuildMs += o.rebuildMs;
        canvasMs += o.canvasMs; marchMs += o.marchMs; cullBuildMs += o.cullBuildMs;
        meshUploadMs += o.meshUploadMs; meshDrawMs += o.meshDrawMs;
        meshReadbackMs += o.meshReadbackMs;
        presentUploadMs += o.presentUploadMs; presentDrawMs += o.presentDrawMs;
        extractFrames += o.extractFrames; rebuildFrames += o.rebuildFrames;
        uploads += o.uploads; readbacks += o.readbacks;
        meshFrameMs += o.meshFrameMs; meshActiveFrames += o.meshActiveFrames;
        cleanFrameMs += o.cleanFrameMs; cleanFrames += o.cleanFrames;
        if (o.maxFrameMs > maxFrameMs) maxFrameMs = o.maxFrameMs;
        if (o.maxMeshRenderMs > maxMeshRenderMs) maxMeshRenderMs = o.maxMeshRenderMs;
        if (o.maxBackendMs > maxBackendMs) maxBackendMs = o.maxBackendMs;
        totalRays += o.totalRays; totalSteps += o.totalSteps;
        if (o.maxSteps > maxSteps) maxSteps = o.maxSteps;
        totalSDFCalls += o.totalSDFCalls; totalNormalSDFs += o.totalNormalSDFs;
        totalClosestSearches += o.totalClosestSearches; totalHits += o.totalHits;
        objectsTotal += o.objectsTotal; objectsVisible += o.objectsVisible;
        chunksTotal = o.chunksTotal; trisTotal = o.trisTotal;
        chunksVisible += o.chunksVisible; trisDrawn += o.trisDrawn;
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
        if (chunksTotal > 0) {
            o += snprintf(buf+o, sizeof(buf)-o, "\n--- P6 Mesh Path ---\n");
            o += snprintf(buf+o, sizeof(buf)-o, "  Mesh Render:      %8.3f ms  (%5.1f%%)\n", meshRenderMs/n, meshRenderMs/frameTimeMs*100);
            o += snprintf(buf+o, sizeof(buf)-o, "  Mesh Extract(once): %.1f ms\n", meshExtractMs);
            o += snprintf(buf+o, sizeof(buf)-o, "  Chunks Total:     %8d\n", chunksTotal);
            o += snprintf(buf+o, sizeof(buf)-o, "  Chunks Visible:   %8d  (%5.1f%%)\n", chunksVisible/frameCount, (double)chunksVisible/chunksTotal/frameCount*100);
            o += snprintf(buf+o, sizeof(buf)-o, "  Tris Total:       %8lld\n", trisTotal);
            o += snprintf(buf+o, sizeof(buf)-o, "  Tris Drawn:       %8.0f\n", (double)trisDrawn/n);
        }
        if (frameProfileEnabled()) {
            o += snprintf(buf+o, sizeof(buf)-o, "\n--- Frame Stage Breakdown (avg over %lld frames, %.1f%% = of frame) ---\n", (long long)frameCount, 100.0);
            o += snprintf(buf+o, sizeof(buf)-o, "  Scene Update:     %8.3f ms\n", updateMs/n);
            o += snprintf(buf+o, sizeof(buf)-o, "  RebuildAccel:     %8.3f ms  [%lld frames]\n", rebuildMs/n, rebuildFrames);
            o += snprintf(buf+o, sizeof(buf)-o, "  March Fallback:   %8.3f ms\n", marchMs/n);
            o += snprintf(buf+o, sizeof(buf)-o, "  Canvas Render:    %8.3f ms\n", canvasMs/n);
            o += snprintf(buf+o, sizeof(buf)-o, "  Mesh Cull/Raster: %8.3f ms  (%5.1f%%)\n", cullBuildMs/n, cullBuildMs/frameTimeMs*100);
            o += snprintf(buf+o, sizeof(buf)-o, "  Mesh Upload:      %8.3f ms  (%5.1f%%)  [%lld uploads]\n", meshUploadMs/n, meshUploadMs/frameTimeMs*100, uploads);
            o += snprintf(buf+o, sizeof(buf)-o, "  Mesh Draw:        %8.3f ms  (%5.1f%%)\n", meshDrawMs/n, meshDrawMs/frameTimeMs*100);
            o += snprintf(buf+o, sizeof(buf)-o, "  Mesh Readback:    %8.3f ms  (%5.1f%%)  [%lld sync]\n", meshReadbackMs/n, meshReadbackMs/frameTimeMs*100, readbacks);
            o += snprintf(buf+o, sizeof(buf)-o, "  Compositing:      %8.3f ms  (%5.1f%%)\n", compositingMs/n, compositingMs/frameTimeMs*100);
            o += snprintf(buf+o, sizeof(buf)-o, "  GDI Paint:        %8.3f ms  (%5.1f%%)\n", gdiPaintMs/n, gdiPaintMs/frameTimeMs*100);
            o += snprintf(buf+o, sizeof(buf)-o, "  Present Upload:   %8.3f ms  (%5.1f%%)\n", presentUploadMs/n, presentUploadMs/frameTimeMs*100);
            o += snprintf(buf+o, sizeof(buf)-o, "  Present Draw/Swap:%8.3f ms  (%5.1f%%)\n", presentDrawMs/n, presentDrawMs/frameTimeMs*100);
            o += snprintf(buf+o, sizeof(buf)-o, "  Other (overhead): %8.3f ms\n",
                          (frameTimeMs - updateMs - rebuildMs - canvasMs - marchMs -
                           cullBuildMs - meshUploadMs - meshDrawMs - meshReadbackMs -
                           compositingMs - gdiPaintMs - presentUploadMs - presentDrawMs) / n);
            o += snprintf(buf+o, sizeof(buf)-o, "  Max frame:        %8.3f ms   max mesh render: %8.3f ms   max backend: %8.3f ms\n",
                          maxFrameMs, maxMeshRenderMs, maxBackendMs);
            double steady = 0.0;
            if (cleanFrames > 0 && cleanFrameMs > 0) steady = cleanFrameMs / (double)cleanFrames;
            else if (meshActiveFrames > 0 && meshFrameMs > 0) {
                steady = (meshFrameMs - meshExtractMs) / (double)meshActiveFrames;
                if (steady < 0.0) steady = 0.0;
            }
            o += snprintf(buf+o, sizeof(buf)-o, "  Extraction:       %.1f ms over %lld frame(s)\n", meshExtractMs, extractFrames);
            o += snprintf(buf+o, sizeof(buf)-o, "  Steady-state mesh frame (no extract/upload): %8.3f ms  = %.1f FPS\n",
                          steady, steady > 0.0 ? 1000.0 / steady : 0.0);
            o += snprintf(buf+o, sizeof(buf)-o, "  Rebuild frames: %lld | GPU mesh uploads: %lld | glReadPixels syncs: %lld | mesh-active frames: %lld/%lld\n",
                          rebuildFrames, uploads, readbacks, meshActiveFrames, (long long)frameCount);
        }
        o += snprintf(buf+o, sizeof(buf)-o, "=============================================\n\n");
        if (!g_xrLogEnabled && !frameProfileEnabled()) return;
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

// ====================== P6 Mesh Main Path (forward decls) ======================
// Env-gated next-generation main path: the scene canvas SDF model is extracted
// to chunk meshes once (on version change) and the visible chunks are rasterized
// each frame via OpenGLBackend::RenderMeshes (single readback). Default (env
// unset) keeps the legacy march path unchanged.
struct MeshPathCache {
    std::unordered_map<uint64_t, Mesh> chunks;         // chunk id → extracted mesh
    std::vector<std::pair<uint64_t, Mesh*>> chunkList; // stable draw order
    uint64_t extractedVersion = 0;                     // sdfModel.version consumed
    uint64_t nextCookie = 1;                           // GPU buffer cache cookies
    int chunksTotal = 0;
    long long trisTotal = 0;
    double extractMs = 0;
};
static std::mutex g_meshCacheMutex;
static std::shared_ptr<MeshPathCache> g_meshCacheCurrent;  // published cache (shared_ptr keeps rasters alive)
static bool g_meshPathReady = false;
static bool g_meshPathEnabled = false;
static bool g_meshSelfTest = false;
static bool g_meshPathActiveThisFrame = false;
static const uint32_t* g_meshPathPixels = nullptr;
static int g_meshPathW = 0, g_meshPathH = 0;
static int g_benchFrames = 0;        // 0 = unlimited (XFAWA_BENCH_FRAMES)
static int g_benchFrameCounter = 0;
static bool g_benchClosed = false;   // guard against re-entry from queued WM_PAINTs
static bool g_meshPathPending = false;  // background extraction in flight (skip march fallback)
static bool g_meshPresentPending = false; // render-ahead: DIB holds a composite waiting to be presented

static bool meshPathEnabled();
static bool meshPathRenderFrame(XRCanvas3DCommand& canvas, const RenderView& rv, int fullW, int fullH);
static void meshPathBlitToDIB(uint32_t* dst, int dstW, int dstH);

// Pipeline-overlap test gate: XFAWA_MESH_SYNC=1 forces the pre-overlap path
// (synchronous readback + present at frame end) for clean A/B measurement.
// Default (unset) = render-ahead enabled, matching production behavior.
static bool meshPathOverlapEnabled() {
    static bool g_ready = false;
    static bool g_on = true;
    if (!g_ready) {
        const char* s = getenv("XFAWA_MESH_SYNC");
        g_on = !(s && atoi(s) != 0);
        g_ready = true;
    }
    return g_on;
}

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
            // Frame-start snapshots for per-frame deltas (extraction/upload
            // detection + max-stage tracking under XFAWA_PROFILE_FRAME=1).
            const double prevMeshRender = g_frameProfile.meshRenderMs;
            const double prevBackend = g_frameProfile.backendMs;
            const double prevExtract = g_frameProfile.meshExtractMs;
            const long long prevUploads = g_frameProfile.uploads;

            LARGE_INTEGER tUp0, tUp1;
            if (frameProfileEnabled()) QueryPerformanceCounter(&tUp0);
            updateButtonAnimations();
            if (frameProfileEnabled()) {
                QueryPerformanceCounter(&tUp1);
                g_frameProfile.updateMs += qpcMs(tUp0, tUp1);
            }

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

            // Pipeline overlap (render-ahead): if the previous frame deferred its
            // present, the DIB still holds that composite. Present it NOW, before
            // the DIB is cleared/redrawn, so the GPU's upload/quad/swap work for
            // frame N-1 overlaps the upcoming frame N draw/readback.
            if (g_meshPresentPending && dibBits) {
                LARGE_INTEGER tPre0, tPre1;
                if (frameProfileEnabled()) QueryPerformanceCounter(&tPre0);
                g_glBackend.SetPixelSource((const uint32_t*)dibBits, W, H);
                g_glBackend.Present(dc, 0, 0, W, H);
                if (frameProfileEnabled()) {
                    QueryPerformanceCounter(&tPre1);
                    g_frameProfile.backendMs += qpcMs(tPre0, tPre1);
                }
                g_meshPresentPending = false;
            }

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
                // P2: keep the persistent scene's acceleration structures in sync
                // with the latest frame. Rebuild (spatial grid + world bounds +
                // per-primitive constants) only when the model actually changed;
                // the existing compute path below still reads sceneObjects directly,
                // so rendering is bit-identical to the pre-P2 clear+rebuild behavior.
                LARGE_INTEGER tReb0, tReb1;
                if (frameProfileEnabled()) QueryPerformanceCounter(&tReb0);
                for (auto& canvas : g_canvas3d) {
                    if (canvas.sceneType == 10) {
                        if (canvas.sdfModel.version != canvas.sdfIndexSyncedVersion) {
                            canvas.sdfModel.RebuildAcceleration();
                            canvas.sdfIndexSyncedVersion = canvas.sdfModel.version;
                            g_frameProfile.rebuildFrames++;
                        }
                        break;
                    }
                }
                if (frameProfileEnabled()) {
                    QueryPerformanceCounter(&tReb1);
                    g_frameProfile.rebuildMs += qpcMs(tReb0, tReb1);
                }
                // Gather scene objects from the scene canvas (sceneType=10, full-window)
                RenderView rv;
                rv.posX = g_camera.active ? g_camera.posX : 0.0f;
                rv.posY = g_camera.active ? g_camera.posY : 0.0f;
                rv.posZ = g_camera.active ? g_camera.posZ : 4.0f;
                rv.yaw = g_camera.active ? g_camera.yaw : 0.0f;
                rv.pitch = g_camera.active ? g_camera.pitch : 0.0f;
                rv.fov = g_camera.active ? g_camera.fov : 60.0f;

                g_meshPathActiveThisFrame = false;  // reset each frame
                g_meshPathPending = false;          // reset each frame

                if (meshPathEnabled()) {
                    // P6 mesh main path: extract the scene once, frustum-cull and
                    // rasterize the visible chunks with the OpenGL backend.
                    for (auto& canvas : g_canvas3d) {
                        if (canvas.sceneType == 10 && !canvas.sdfModel.primitives.empty()) {
                            if (meshPathRenderFrame(canvas, rv, W, H)) {
                                g_meshPathActiveThisFrame = true;
                                hasSceneObjects = true;
                            }
                            break;
                        }
                    }
                }

                // While a background mesh extraction is in flight the frame is
                // skipped entirely: the legacy march fallback over the whole
                // scene (e.g. 65k boxes) would block the render thread, which
                // is exactly what the async path exists to avoid.
                if (!g_meshPathActiveThisFrame && !g_meshPathPending) {
                    LARGE_INTEGER tMar0, tMar1;
                    if (frameProfileEnabled()) QueryPerformanceCounter(&tMar0);
                    // Legacy march path: gather scene objects and run the active compute backend.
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
                    g_activeCompute->BeginFrame();
                    g_activeCompute->Render(rv, renderObjs);
                    g_activeCompute->EndFrame();
                    if (frameProfileEnabled()) {
                        QueryPerformanceCounter(&tMar1);
                        g_frameProfile.marchMs += qpcMs(tMar0, tMar1);
                    }
                }
            }

            // Render non-scene 3D canvases (CPU ray march) and composite into DIB
            {
                LARGE_INTEGER tCan0, tCan1;
                if (frameProfileEnabled()) QueryPerformanceCounter(&tCan0);
                for (auto& canvas : g_canvas3d) {
                    if (canvas.sceneType == 10) continue;
                    if (canvas.needsRender) {
                        renderCanvas3D(canvas);
                    }
                }
                if (frameProfileEnabled()) {
                    QueryPerformanceCounter(&tCan1);
                    g_frameProfile.canvasMs += qpcMs(tCan0, tCan1);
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

                // Blit the base 3D layer into dibBits: P6 mesh path pixels when
                // active, otherwise the active compute backend's march pixels.
                // Always blit (not just when hasSceneObjects) to avoid white/gray
                // flash on frames where scene objects aren't ready yet.
                {
                    if (g_meshPathActiveThisFrame) {
                        meshPathBlitToDIB((uint32_t*)dibBits, W, H);
                    } else {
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
                const bool meshOverlap = meshPathEnabled() && meshPathOverlapEnabled() && !g_meshSelfTest;
                if (meshOverlap && g_meshPathActiveThisFrame) {
                    // Render-ahead: defer this present to the next frame's start so
                    // the GPU can advance its draw/readback while the previous
                    // composite is on screen.
                    g_meshPresentPending = true;
                } else {
                    g_glBackend.SetPixelSource((const uint32_t*)dibBits, W, H);
                    g_glBackend.Present(dc, 0, 0, W, H);
                }
            }
            QueryPerformanceCounter(&frameEnd);

            // Accumulate frame profiler
            const double tThisFrame = qpcMs(frameStart, frameEnd);
            g_frameProfile.compositingMs += qpcMs(tCompStart, tGdiStart);
            g_frameProfile.gdiPaintMs += qpcMs(tGdiStart, tBackendStart);
            g_frameProfile.backendMs += qpcMs(tBackendStart, frameEnd);
            g_frameProfile.frameTimeMs += tThisFrame;
            g_frameProfile.frameCount++;
            if (g_meshPathActiveThisFrame) {
                g_frameProfile.meshFrameMs += tThisFrame;
                g_frameProfile.meshActiveFrames++;
            }
            if (frameProfileEnabled()) {
                const GLStageStats& gls = g_glBackend.GetStageStats();
                g_frameProfile.meshUploadMs += gls.meshUploadMs;
                g_frameProfile.meshDrawMs += gls.meshDrawMs;
                g_frameProfile.meshReadbackMs += gls.meshReadbackMs;
                g_frameProfile.presentUploadMs += gls.presentUploadMs;
                g_frameProfile.presentDrawMs += gls.presentDrawMs;
                g_frameProfile.uploads += gls.uploads;
                g_frameProfile.readbacks += gls.readbacks;
                g_glBackend.ResetStageStats();
                const bool didExtract = g_frameProfile.meshExtractMs > prevExtract;
                const bool didUpload = g_frameProfile.uploads > prevUploads;
                if (!didExtract && !didUpload && g_meshPathActiveThisFrame) {
                    g_frameProfile.cleanFrameMs += tThisFrame;
                    g_frameProfile.cleanFrames++;
                }
                if (tThisFrame > g_frameProfile.maxFrameMs) g_frameProfile.maxFrameMs = tThisFrame;
                const double mrThis = g_frameProfile.meshRenderMs - prevMeshRender;
                const double beThis = g_frameProfile.backendMs - prevBackend;
                if (mrThis > g_frameProfile.maxMeshRenderMs) g_frameProfile.maxMeshRenderMs = mrThis;
                if (beThis > g_frameProfile.maxBackendMs) g_frameProfile.maxBackendMs = beThis;
            }

            // Print report every 10 frames
            if (g_frameProfile.frameCount % 10 == 0) {
                g_profiler.accumulate(g_frameProfile);
                g_profiler.printReport();
                fflush(stdout);
                g_frameProfile.reset();
            }

            // Benchmark mode: auto-close after XFAWA_BENCH_FRAMES frames with a
            // forced final report (so headless runs produce the numbers).
            if (g_benchFrames > 0) {
                g_benchFrameCounter++;
                if (g_benchFrameCounter >= g_benchFrames && !g_benchClosed) {
                    g_benchClosed = true;
                    bool savedLog = g_xrLogEnabled;
                    g_xrLogEnabled = true;
                    g_profiler.accumulate(g_frameProfile);
                    g_frameProfile.reset();  // avoid re-adding the same data below
                    g_profiler.printReport();
                    g_xrLogEnabled = savedLog;
                    printf("[Bench] captured %d frames, exiting.\n", g_benchFrameCounter);
                    fflush(stdout);
                    SelectObject(dibDc, oldFont);
                    EndPaint(hwnd, &ps);
                    PostQuitMessage(0);
                    return 0;
                }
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
#ifndef XR_MATH_VEC3_DEFINED
struct Vec3 { float x, y, z; };
#endif
struct Mat4 { float m[4][4]; };

// Fast inverse sqrt (must be before vec3_norm)
__forceinline static float fastInvSqrt(float x) {
    float half = 0.5f * x;
    int i = *(int*)&x;
    i = 0x5f3759df - (i >> 1);
    x = *(float*)&i;
    return x * (1.5f - half * x * x);
}

#ifndef XR_MATH_VEC3_DEFINED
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
#endif // XR_MATH_VEC3_DEFINED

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

// AABB vs frustum (positive-vertex / n-vertex test). Uses the SDFScene Bounds
// type; the runtime's FrustumPlane layout matches the planes from the shared
// view-projection extraction.
static bool boxInFrustum(const Frustum& f, const Bounds& b) {
    for (int i = 0; i < 6; i++) {
        const FrustumPlane& p = f.planes[i];
        float vx = p.a > 0.0f ? b.max.x : b.min.x;
        float vy = p.b > 0.0f ? b.max.y : b.min.y;
        float vz = p.c > 0.0f ? b.max.z : b.min.z;
        if (p.a * vx + p.b * vy + p.c * vz + p.d < 0.0f) return false;
    }
    return true;
}

// ====================== P6 Mesh Main Path ======================

static void meshPathSelfTestMarch(const Frustum& frustum, const Vec3& camPos,
                                  const Vec3& forward, float fovDeg, float aspect,
                                  int rw, int rh,
                                  const std::vector<XRSceneObject>& objects,
                                  std::vector<uint32_t>& out);

static bool meshPathEnabled() {
    if (!g_meshPathReady) {
        const char* v = getenv("XFAWA_MESH");
        g_meshPathEnabled = v && atoi(v) != 0;
        const char* s = getenv("XFAWA_MESH_SELFTEST");
        g_meshSelfTest = s && atoi(s) != 0;
        const char* b = getenv("XFAWA_BENCH_FRAMES");
        g_benchFrames = b ? atoi(b) : 0;
        g_meshPathReady = true;
    }
    return g_meshPathEnabled;
}

// Chunk-local primitive store for the cell range [minC..maxC] (inclusive).
// Primitives are pulled from the spatial hash grid (cells overlapping the range
// plus a 2-cell query margin) so each chunk evaluates only nearby primitives.
static void meshPathBuildChunkField(const SDFModel& model,
                                    int minCx, int minCy, int minCz,
                                    int maxCx, int maxCy, int maxCz,
                                    std::vector<SDFPrimitive>& store,
                                    SDFLocalField& field,
                                    double* outQueryMs, double* outSortMs) {
    // Store construction: QueryCell neighbors, idxs sort/unique, copy into
    // the AoS store. Measured separately from the near-first sort so the
    // Optimization A overhead is visible (XFAWA_PROFILE_EXTRACT).
    LARGE_INTEGER t0, t1;
    if (outQueryMs) QueryPerformanceCounter(&t0);
    std::vector<uint32_t> idxs;
    for (int cx = minCx - 2; cx <= maxCx + 2; cx++)
        for (int cy = minCy - 2; cy <= maxCy + 2; cy++)
            for (int cz = minCz - 2; cz <= maxCz + 2; cz++)
                model.grid.QueryCell(cx, cy, cz, idxs);
    if (idxs.size() > 1) {
        std::sort(idxs.begin(), idxs.end());
        idxs.erase(std::unique(idxs.begin(), idxs.end()), idxs.end());
    }
    store.clear();
    store.reserve(idxs.size());
    for (uint32_t i : idxs) store.push_back(model.primitives[i]);
    if (outQueryMs) {
        QueryPerformanceCounter(&t1);
        *outQueryMs += qpcMs(t0, t1);
        QueryPerformanceCounter(&t0);
    }
    // Near-first store ordering: sort primitives by squared distance to the
    // chunk cell center so the running-min d in Eval() converges early. The
    // conservative prefilter and the exact scalar cull then reject far
    // primitives cheaply instead of evaluating them as no-ops while d is still
    // large. Fold order changes (output may differ by ULPs in blend regions),
    // so this must be validated against selftest/meshLit/tris/chunks.
    if (store.size() > 1) {
        const float ccx = 0.5f * (float)(minCx + maxCx);
        const float ccy = 0.5f * (float)(minCy + maxCy);
        const float ccz = 0.5f * (float)(minCz + maxCz);
        std::vector<float> key(store.size());
        for (size_t i = 0; i < store.size(); i++) {
            float dx = store[i].position.x - ccx;
            float dy = store[i].position.y - ccy;
            float dz = store[i].position.z - ccz;
            key[i] = dx * dx + dy * dy + dz * dz;
        }
        std::vector<uint32_t> order(store.size());
        for (size_t i = 0; i < order.size(); i++) order[i] = (uint32_t)i;
        std::sort(order.begin(), order.end(),
                  [&key](uint32_t a, uint32_t b) { return key[a] < key[b]; });
        std::vector<SDFPrimitive> sorted(store.size());
        for (size_t i = 0; i < store.size(); i++) sorted[i] = store[order[i]];
        store.swap(sorted);
    }
    if (outSortMs) {
        QueryPerformanceCounter(&t1);
        *outSortMs += qpcMs(t0, t1);
    }
    field.prims = store.data();
    field.count = (int)store.size();
    field.worldBounds = model.worldBounds;
}

// Chunked DC extraction of the whole scene canvas model. Run once per
// sdfModel.version change (per-frame declarations hit the version bump only
// when a parameter actually changed, so a static scene extracts exactly once).
// Fills `out` (a fresh MeshPathCache per call); never touches the published
// cache directly, so it can run on the render thread (bench/selftest) or on a
// background extraction thread (interactive). The caller owns publication.
static bool extractProfileEnabled() {
    static const bool enabled = []() {
        const char* v = getenv("XFAWA_PROFILE_EXTRACT");
        return v && atoi(v) != 0;
    }();
    return enabled;
}

static void meshPathExtractModel(const SDFModel& model, MeshPathCache& out) {
    LARGE_INTEGER t0, t1;
    QueryPerformanceCounter(&t0);

    // Profiling: count extraction runs in-process so the first generation can be
    // distinguished from repeat generations (version-bump re-extraction).
    static uint64_t s_extractRun = 0;
    const uint64_t extractRun = ++s_extractRun;

    out.chunks.clear();
    out.chunkList.clear();
    out.trisTotal = 0;

    const float cell = 1.0f;
    const Bounds& wb = model.worldBounds;
    if (!wb.IsValid()) return;

    int minCx = (int)floorf(wb.min.x / cell) - 1;
    int minCy = (int)floorf(wb.min.y / cell) - 1;
    int minCz = (int)floorf(wb.min.z / cell) - 1;
    int maxCx = (int)ceilf(wb.max.x / cell) + 1;
    int maxCy = (int)ceilf(wb.max.y / cell) + 1;
    int maxCz = (int)ceilf(wb.max.z / cell) + 1;

    const int CW = 16, CH = 4, CD = 16;   // chunk cells per axis
    const int ncx = (maxCx - minCx + CW - 1) / CW;
    const int ncy = (maxCy - minCy + CH - 1) / CH;
    const int ncz = (maxCz - minCz + CD - 1) / CD;

    // Flat, deterministically-ordered job list (chunk row-major). Each chunk is
    // fully independent (own field, own mesh), so extraction is embarrassingly
    // parallel; results are merged in job order afterwards.
    struct ChunkJob {
        int cxi, cyi, czi;
        int cxs, cys, czs;
        ChunkRange range;
        uint64_t id;
    };
    std::vector<ChunkJob> jobs;
    jobs.reserve((size_t)ncx * ncy * ncz);
    for (int cxi = 0; cxi < ncx; cxi++) {
        int cxs = minCx + cxi * CW;
        for (int cyi = 0; cyi < ncy; cyi++) {
            int cys = minCy + cyi * CH;
            for (int czi = 0; czi < ncz; czi++) {
                int czs = minCz + czi * CD;
                ChunkJob j;
                j.cxi = cxi; j.cyi = cyi; j.czi = czi;
                j.cxs = cxs; j.cys = cys; j.czs = czs;
                // Extract range = chunk + 1-cell margin so chunk-boundary quads
                // become interior edges of the range and stay sealed.
                j.range.minX = cxs - 1;
                j.range.minY = cys - 1;
                j.range.minZ = czs - 1;
                j.range.sizeX = CW + 2;
                j.range.sizeY = CH + 2;
                j.range.sizeZ = CD + 2;
                j.range.origin = {0.0f, 0.0f, 0.0f};
                j.range.cellSize = cell;
                j.id = ChunkRange::ChunkId(cxi, cyi, czi);
                jobs.push_back(j);
            }
        }
    }

    const bool doProfile = extractProfileEnabled();
    xraphics_surface::ExtractProfile profile;

    struct JobResult {
        Mesh mesh;
        bool have = false;
    };
    std::vector<JobResult> results(jobs.size());
    const size_t nJobs = jobs.size();
    const size_t nWorkers =
        std::max<size_t>(1, std::min<size_t>(std::thread::hardware_concurrency(), nJobs));
    std::vector<xraphics_surface::ExtractProfile> threadProf(nWorkers);
    // Profiling: per-thread time spent building the chunk-local field
    // (meshPathBuildChunkField QueryCell + sort/unique + copy + PrepareCull).
    // This work is outside DualContouringExtractor::Extract() and was previously
    // only visible inside the total extractMs wall time.
    std::vector<double> threadFieldMs(nWorkers, 0.0);
    std::vector<double> threadQueryMs(nWorkers, 0.0);
    std::vector<double> threadSortMs(nWorkers, 0.0);
    std::vector<double> threadCullMs(nWorkers, 0.0);
    std::atomic<size_t> next(0);
    std::atomic<long long> totalStorePrims(0);

    auto worker = [&](size_t tid) {
        xraphics_surface::DualContouringExtractor ex;
        xraphics_surface::ExtractProfile* lp = doProfile ? &threadProf[tid] : nullptr;
        if (doProfile) xraphics_surface::g_activeProfile = lp;
        std::vector<SDFPrimitive> primStore;
        SDFLocalField field;
        field.stats = doProfile ? &lp->eval : nullptr;
        for (;;) {
            const size_t idx = next.fetch_add(1);
            if (idx >= nJobs) break;
            const ChunkJob& j = jobs[idx];
            LARGE_INTEGER f0, f1;
            if (doProfile) QueryPerformanceCounter(&f0);
            double qMs = 0.0, sMs = 0.0;
            meshPathBuildChunkField(model, j.cxs, j.cys, j.czs,
                                    j.cxs + CW - 1, j.cys + CH - 1, j.czs + CD - 1,
                                    primStore, field, doProfile ? &qMs : nullptr,
                                    doProfile ? &sMs : nullptr);
            LARGE_INTEGER fCull;
            if (doProfile) QueryPerformanceCounter(&fCull);
            field.PrepareCull();
            totalStorePrims += (long long)primStore.size();
            if (doProfile) {
                QueryPerformanceCounter(&f1);
                threadFieldMs[tid] += qpcMs(f0, f1);
                threadQueryMs[tid] += qMs;
                threadSortMs[tid] += sMs;
                threadCullMs[tid] += qpcMs(fCull, f1);
            }
            JobResult& r = results[idx];
            if (ex.Extract(field, j.range, r.mesh)) {
                // Conservative cull box: chunk cells + the 1-cell margin that
                // the extracted geometry may reach into.
                r.mesh.bounds.min = {(float)(j.cxs - 1), (float)(j.cys - 1), (float)(j.czs - 1)};
                r.mesh.bounds.max = {(float)(j.cxs + CW + 1), (float)(j.cys + CH + 1), (float)(j.czs + CD + 1)};
                r.have = true;
            }
        }
    };
    {
        std::vector<std::thread> pool;
        pool.reserve(nWorkers - 1);
        for (size_t t = 0; t + 1 < nWorkers; t++) pool.emplace_back(worker, t);
        worker(nWorkers - 1);
        for (auto& th : pool) th.join();
    }
    xraphics_surface::g_activeProfile = nullptr;
    if (doProfile) {
        for (auto& tp : threadProf) {
            profile.eval.evalCalls += tp.eval.evalCalls;
            profile.eval.gradientCalls += tp.eval.gradientCalls;
            profile.eval.primIterations += tp.eval.primIterations;
            profile.eval.fullPrimEvals += tp.eval.fullPrimEvals;
            profile.buildFieldMs += tp.buildFieldMs;
            profile.cellVertexMs += tp.cellVertexMs;
            profile.topologyMs += tp.topologyMs;
            profile.orientMs += tp.orientMs;
            profile.dedupMs += tp.dedupMs;
            profile.cornerEvals += tp.cornerEvals;
            profile.edgeTests += tp.edgeTests;
            profile.crossingEdges += tp.crossingEdges;
            profile.edgeCacheLookups += tp.edgeCacheLookups;
            profile.edgeCacheHits += tp.edgeCacheHits;
            profile.crossingCells += tp.crossingCells;
            profile.vertices += tp.vertices;
            profile.triangles += tp.triangles;
        }
        for (double fm : threadFieldMs) profile.chunkFieldMs += fm;
        for (double fm : threadQueryMs) profile.storeQueryMs += fm;
        for (double fm : threadSortMs) profile.storeSortMs += fm;
        for (double fm : threadCullMs) profile.storeCullMs += fm;
    }

    // Merge in deterministic job order (map node pointers stay stable, so
    // chunkList can hold Mesh* into the map).
    for (size_t idx = 0; idx < nJobs; idx++) {
        if (!results[idx].have) continue;
        const ChunkJob& j = jobs[idx];
        auto& mesh = out.chunks.emplace(j.id, std::move(results[idx].mesh)).first->second;
        mesh.cookie = out.nextCookie++;
        out.chunkList.push_back({j.id, &mesh});
        out.trisTotal += (long long)mesh.indices.size() / 3;
    }

    QueryPerformanceCounter(&t1);
    out.extractMs = qpcMs(t0, t1);
    out.extractedVersion = model.version;
    out.chunksTotal = (int)out.chunkList.size();
    g_frameProfile.meshExtractMs += out.extractMs;
    // Profiling line: run marker (FIRST vs RE-EXTRACT), scale data (world bounds,
    // chunk grid, jobs/workers), then cost. Purely observational.
    printf("[MeshPath] extraction #%llu %s: %d chunks (%d jobs/%zu workers, "
           "grid %dx%dx%d of %dx%dx%d cells, world %.0fx%.0fx%.0f), %lld tris, %.1f ms\n",
           (unsigned long long)extractRun, extractRun == 1 ? "(FIRST)" : "(RE-EXTRACT)",
           out.chunksTotal, (int)nJobs, nWorkers,
           ncx, ncy, ncz, CW, CH, CD,
           wb.max.x - wb.min.x, wb.max.y - wb.min.y, wb.max.z - wb.min.z,
           out.trisTotal, out.extractMs);
    if (doProfile) {
        const SDFEvalStats& ev = profile.eval;
        const double sumStages = profile.chunkFieldMs + profile.buildFieldMs +
                                 profile.cellVertexMs + profile.topologyMs +
                                 profile.orientMs + profile.dedupMs;
        printf("[ExtractProfile] total=%.1fms chunkField=%.1fms buildField=%.1fms "
               "cellVertex=%.1fms topology=%.1fms orient=%.1fms dedup=%.1fms "
               "(sumStages=%.1fms, parallelism=%.2fx)\n",
               out.extractMs, profile.chunkFieldMs, profile.buildFieldMs,
               profile.cellVertexMs, profile.topologyMs, profile.orientMs,
               profile.dedupMs, sumStages,
               sumStages > 0.0 ? sumStages / out.extractMs : 0.0);
        printf("[ExtractProfile] store: query=%.1fms sort=%.1fms cull=%.1fms "
               "(chunkField=%.1fms, avg %.0f prims/chunk)\n",
               profile.storeQueryMs, profile.storeSortMs, profile.storeCullMs,
               profile.chunkFieldMs,
               nJobs > 0 ? (double)totalStorePrims / (double)nJobs : 0.0);
        printf("[ExtractProfile] evalCalls=%lld (corner=%lld grad=%lld*6=%lld) "
               "primIter=%lld fullEval=%lld\n",
               ev.evalCalls, profile.cornerEvals, ev.gradientCalls,
               ev.gradientCalls * 6, ev.primIterations, ev.fullPrimEvals);
        printf("[ExtractProfile] edgeTests=%lld crossingEdges=%lld "
               "cacheLookups=%lld cacheHits=%lld (%.1f%%) crossingCells=%lld "
               "vertices=%lld triangles=%lld\n",
               profile.edgeTests, profile.crossingEdges,
               profile.edgeCacheLookups, profile.edgeCacheHits,
               profile.edgeCacheLookups
                   ? 100.0 * profile.edgeCacheHits / profile.edgeCacheLookups
                   : 0.0,
               profile.crossingCells, profile.vertices, profile.triangles);
    }
    fflush(stdout);
}

// ====================== Background extraction (方案D) ======================
// Interactive path: extraction runs on a worker thread so the first frame does
// not block. The render thread snapshots the (quiescent) model, the worker
// extracts into a fresh MeshPathCache, and the result is published atomically
// via shared_ptr swap. Frames before publication fall back to the march path.
// Bench/selftest modes force synchronous extraction so their measurements and
// the silhouette self-test keep their exact current semantics.
static std::mutex g_meshExtractMutex;
static std::condition_variable g_meshExtractCv;
static std::thread g_meshExtractThread;
static bool g_meshExtractRunning = false;
static bool g_meshExtractShutdown = false;
static bool g_meshExtractPending = false;
static std::shared_ptr<SDFModel> g_meshExtractSnapshot;

static void meshPathExtractWorker() {
    for (;;) {
        std::shared_ptr<SDFModel> snap;
        {
            std::unique_lock<std::mutex> lk(g_meshExtractMutex);
            g_meshExtractCv.wait(lk, [] { return g_meshExtractShutdown || g_meshExtractPending; });
            if (g_meshExtractShutdown) return;
            g_meshExtractPending = false;
            snap = g_meshExtractSnapshot;
        }
        auto fresh = std::make_shared<MeshPathCache>();
        meshPathExtractModel(*snap, *fresh);
        std::lock_guard<std::mutex> lk(g_meshCacheMutex);
        g_meshCacheCurrent = std::move(fresh);
    }
}

static void meshPathShutdownExtract();   // fwd (joined via atexit / explicit call)

static void meshPathRequestExtract(const SDFModel& model) {
    std::lock_guard<std::mutex> lk(g_meshExtractMutex);
    // Snapshot on the render thread: the model is quiescent between frames
    // here (RebuildAcceleration already ran, Put/Clear happen during scene
    // building), so copying primitives + rebuilding an identical grid is safe.
    // The worker never touches the live model. Kick off new work only when the
    // version actually changed: the render thread re-requests every frame while
    // the published cache is stale, and re-flagging pending for an identical
    // version would make the worker immediately re-extract the same snapshot
    // (a multi-second repeat loop starving the render thread).
    if (!g_meshExtractSnapshot || g_meshExtractSnapshot->version != model.version) {
        auto snap = std::make_shared<SDFModel>();
        snap->primitives = model.primitives;   // already Prepare()'d by the frame's rebuild
        snap->version = model.version;
        snap->RebuildAcceleration();           // rebuild grid + worldBounds identically
        g_meshExtractSnapshot = snap;
        g_meshExtractPending = true;
        if (!g_meshExtractRunning) {
            g_meshExtractRunning = true;
            std::atexit(meshPathShutdownExtract);   // join the worker at process exit
            g_meshExtractThread = std::thread(meshPathExtractWorker);
        }
        g_meshExtractCv.notify_one();
    }
}

static void meshPathShutdownExtract() {
    {
        std::lock_guard<std::mutex> lk(g_meshExtractMutex);
        g_meshExtractShutdown = true;
        g_meshExtractCv.notify_all();
    }
    if (g_meshExtractRunning) {
        if (g_meshExtractThread.joinable()) g_meshExtractThread.join();
        g_meshExtractRunning = false;
    }
}

// Bench + selftest keep the synchronous (blocking) first-frame extraction so
// timings and the silhouette comparison behave exactly as before. Interactive
// use gets the non-blocking background extraction.
static bool meshPathSyncExtract() {
    return g_benchFrames > 0 || g_meshSelfTest;
}

// Rasterize the visible chunks of the scene canvas via the GL mesh path.
// Returns true when mesh pixels are ready (the caller blits them instead of the
// march pixels). Camera + frustum follow the scene march convention
// (renderMultiPrimitiveFrame): look_at with forward=(-sy*cp, sp, -cy*cp) and
// perspective(fov, aspect, 0.1, 100) at the same 240x180 internal resolution.
static bool meshPathRenderFrame(XRCanvas3DCommand& canvas, const RenderView& rv, int fullW, int fullH) {
    g_glBackend.SetAsyncReadback(meshPathOverlapEnabled() && !g_meshSelfTest);
    const uint64_t curVersion = canvas.sdfModel.version;
    std::shared_ptr<MeshPathCache> cache;
    {
        std::lock_guard<std::mutex> lk(g_meshCacheMutex);
        cache = g_meshCacheCurrent;
    }
    if (!cache || cache->extractedVersion != curVersion) {
        if (meshPathSyncExtract()) {
            // Bench/selftest: blocking first-frame extraction (exact prior
            // behavior so timings + silhouette comparison stay comparable).
            auto fresh = std::make_shared<MeshPathCache>();
            meshPathExtractModel(canvas.sdfModel, *fresh);
            {
                std::lock_guard<std::mutex> lk(g_meshCacheMutex);
                g_meshCacheCurrent = fresh;
            }
            g_frameProfile.extractFrames++;
            cache = std::move(fresh);
        } else {
            // Interactive: kick off background extraction; frames fall back to
            // the march path until the mesh is ready.
            g_meshPathPending = true;
            meshPathRequestExtract(canvas.sdfModel);
            return false;
        }
    }
    if (!cache || cache->chunkList.empty()) return false;

    int max_w = 240, max_h = 180;
    float aspect = (float)fullW / (float)fullH;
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

    float yawRad = rv.yaw * 3.14159265f / 180.0f;
    float pitchRad = rv.pitch * 3.14159265f / 180.0f;
    float cy = cosf(yawRad), sy = sinf(yawRad);
    float cp = cosf(pitchRad), sp = sinf(pitchRad);
    Vec3 camPos = {rv.posX, rv.posY, rv.posZ};
    Vec3 forward = {-sy * cp, sp, -cy * cp};
    Vec3 target = vec3_add(camPos, forward);
    Mat4 view = mat4_look_at(camPos, target, {0.0f, 1.0f, 0.0f});
    Mat4 proj = mat4_perspective(rv.fov * 3.14159265f / 180.0f, aspect, 0.1f, 100.0f);
    Frustum frustum = frustumFromViewProj(mat4_mul(proj, view));

    std::vector<MeshRaster> rasters;
    rasters.reserve(cache->chunkList.size());
    long long trisDrawn = 0;
    LARGE_INTEGER tCull0, tCull1;
    if (frameProfileEnabled()) QueryPerformanceCounter(&tCull0);
    for (const auto& kv : cache->chunkList) {
        const Mesh& mesh = *kv.second;
        if (!boxInFrustum(frustum, mesh.bounds)) continue;
        MeshRaster mr;
        mr.vertices = (const MeshRasterVertex*)mesh.vertices.data();
        mr.vertexCount = (uint32_t)mesh.vertices.size();
        mr.indices = mesh.indices.data();
        mr.indexCount = (uint32_t)mesh.indices.size();
        mr.cookie = mesh.cookie;
        rasters.push_back(mr);
        trisDrawn += (long long)mesh.indices.size() / 3;
    }
    if (frameProfileEnabled()) {
        QueryPerformanceCounter(&tCull1);
        g_frameProfile.cullBuildMs += qpcMs(tCull0, tCull1);
    }
    if (rasters.empty()) return false;

    RenderView mrv = rv;
    mrv.cameraMode = 1;      // scene look_at camera
    mrv.overrideW = rw;      // same internal resolution as the march reference
    mrv.overrideH = rh;
    mrv.nearPlane = 0.1f;
    mrv.farPlane = 100.0f;

    LARGE_INTEGER t0, t1;
    QueryPerformanceCounter(&t0);
    bool ok = g_glBackend.RenderMeshes(mrv, rasters.data(), (uint32_t)rasters.size());
    QueryPerformanceCounter(&t1);

    g_meshPathPixels = g_glBackend.GetMeshPixels();
    g_meshPathW = g_glBackend.GetMeshWidth();
    g_meshPathH = g_glBackend.GetMeshHeight();

    g_frameProfile.meshRenderMs += qpcMs(t0, t1);
    g_frameProfile.chunksVisible += (int)rasters.size();
    g_frameProfile.chunksTotal = cache->chunksTotal;
    g_frameProfile.trisDrawn += trisDrawn;
    g_frameProfile.trisTotal = cache->trisTotal;

    // Self-test (XFAWA_MESH_SELFTEST=1): march the same scene at the same
    // internal resolution with the same standard look_at camera and report the
    // silhouette diff vs the mesh rasterization.
    if (g_meshSelfTest && ok && g_meshPathPixels && rw > 0 && rh > 0) {
        LARGE_INTEGER tMar0, tMar1;
        if (frameProfileEnabled()) QueryPerformanceCounter(&tMar0);
        std::vector<uint32_t> marchBuf((size_t)rw * rh, 0xFF1a1a2e);
        meshPathSelfTestMarch(frustum, camPos, forward, rv.fov, aspect, rw, rh,
                              canvas.sceneObjects, marchBuf);
        if (frameProfileEnabled()) {
            QueryPerformanceCounter(&tMar1);
            g_frameProfile.marchMs += qpcMs(tMar0, tMar1);
        }

        const size_t n = (size_t)rw * rh;
        const uint32_t kBG = 0xFF1a1a2e;   // march reference background color
        int meshLit = 0, marchLit = 0, silDiff = 0;
        for (size_t i = 0; i < n; i++) {
            uint32_t a = g_meshPathPixels[i], b = marchBuf[i];
            bool meshOn = (a & 0x00FFFFFFu) != 0;
            bool marchOn = b != kBG;
            if (meshOn) meshLit++;
            if (marchOn) marchLit++;
            if (meshOn != marchOn) silDiff++;
        }

        printf("[MeshSelftest] cam=(%.1f,%.1f,%.1f) yaw=%.0f pitch=%.0f fov=%.0f "
               "camActive=%d  meshLit=%d marchLit=%d  "
               "silhouetteDiff=%d/%zu (%.2f%%)\n",
               rv.posX, rv.posY, rv.posZ, rv.yaw, rv.pitch, rv.fov,
               (int)g_camera.active,
               meshLit, marchLit, silDiff, n, 100.0 * silDiff / (double)n);
        const double pct = 100.0 * silDiff / (double)n;
        printf("[MeshSelftest] %s (tolerance 5.0%%)\n",
               pct <= 5.0 ? "PASS" : "FAIL");
        fflush(stdout);
    }

    return ok && g_meshPathPixels;
}

// Nearest-neighbor upscale of the internal mesh raster (rw x rh) into the
// full DIB, identical to the march path's own internal-res -> canvas upscale.
// 方案6: per-pixel float multiply + clamp is replaced by precomputed integer
// index tables (built once per (dst,src) pair, reused across frames), so the
// inner loop is a pure integer table lookup. The table is built with the same
// float expression + clamp as before, so the mapping is bit-identical.
struct ScaleMap {
    std::vector<int> idx;
    int dst = -1, src = -1;
};
static ScaleMap g_scaleX, g_scaleY;

static const int* getScaleMap(ScaleMap& m, int dst, int src) {
    if (m.dst != dst || m.src != src) {
        m.idx.resize(dst);
        float scale = (float)src / dst;
        for (int i = 0; i < dst; i++) {
            int v = (int)(i * scale);
            if (v >= src) v = src - 1;
            m.idx[i] = v;
        }
        m.dst = dst; m.src = src;
    }
    return m.idx.data();
}

static void meshPathBlitToDIB(uint32_t* dst, int dstW, int dstH) {
    const uint32_t* src = g_meshPathPixels;
    int rw = g_meshPathW, rh = g_meshPathH;
    if (!src || rw <= 0 || rh <= 0) return;
    const int* colX = getScaleMap(g_scaleX, dstW, rw);
    const int* colY = getScaleMap(g_scaleY, dstH, rh);
    for (int y = 0; y < dstH; y++) {
        const uint32_t* srow = src + (size_t)colY[y] * rw;
        uint32_t* drow = dst + (size_t)y * dstW;
        for (int x = 0; x < dstW; x++) {
            drow[x] = srow[colX[x]];
        }
    }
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

// Single source of truth for all SDF primitive formulas:
//   xraphics/renderer/opencl/kernels/sd_primitives.cl
// written in portable scalar C and shared verbatim with the OpenCL backend
// (embedded via SDFPrimitivesSource.h). The macros below map the OpenCL-style
// math names to their float C++ versions while this file is included.
#define fmax fmaxf
#define fmin fminf
#define fabs fabsf
#define sqrt sqrtf
#define cos cosf
#define sin sinf
#include "xraphics/renderer/opencl/kernels/sd_primitives.cl"
#undef fmax
#undef fmin
#undef fabs
#undef sqrt
#undef cos
#undef sin

__forceinline static float sdSphere(Vec3 p, float r) { return sdSphereP(p.x, p.y, p.z, r); }

__forceinline static float sdCapsule(Vec3 p, Vec3 a, Vec3 b, float r) {
    return sdCapsuleP(p.x, p.y, p.z, a.x, a.y, a.z, b.x, b.y, b.z, r);
}

// Box SDF: centered at origin with half-extents (bx, by, bz)
__forceinline static float sdBox(Vec3 p, Vec3 b) {
    return sdBoxP(p.x, p.y, p.z, b.x, b.y, b.z);
}

// Plane SDF: y = 0 plane (infinite), normal pointing +Y
static float sdPlane(Vec3 p) {
    return sdPlaneP(p.y);
}

// Vertical cylinder along Y axis, half-height h, radius r
// Returns exact SDF: positive outside, negative inside (depth = min distance to surface)
static float sdCylinder(Vec3 p, float r, float h) {
    return sdCylinderP(p.x, p.y, p.z, r, h);
}

// Cone SDF: base at y=0 with radius r, apex at y=h (finite, capped cone)
// Uses exact SDF for the 2D triangle cross-section revolved around Y axis
static float sdCone(Vec3 p, float r, float h) {
    return sdConeP(p.x, p.y, p.z, r, h);
}

// Torus SDF: around Y axis, major radius R, minor radius r
static float sdTorus(Vec3 p, float R, float r) {
    return sdTorusP(p.x, p.y, p.z, R, r);
}

// Generic primitive SDF dispatcher: sceneType 2-9
// 2=box, 3=sphere, 4=plane, 5=cylinder, 6=capsule, 7=cone, 8=torus, 9=mesh(box wireframe)
// (constant sizes / tilt live in the shared sdPrimitiveScene in sd_primitives.cl)
__forceinline static float sdPrimitive(int sceneType, Vec3 p) {
    return sdPrimitiveScene(sceneType, p.x, p.y, p.z);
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

// Standard-camera CPU march used as the P6 mesh selftest reference. The camera
// matches BuildMeshCamera cameraMode=1 (mat4_look_at + mat4_perspective), NOT
// the legacy renderPrimitiveTile quirk camera, so it agrees with the mesh
// rasterization. The object list is frustum-culled the same way
// renderMultiPrimitiveFrame builds its SceneObjectSDF array.
static void meshPathSelfTestMarch(const Frustum& frustum, const Vec3& camPos,
                                  const Vec3& forward, float fovDeg, float aspect,
                                  int rw, int rh,
                                  const std::vector<XRSceneObject>& objects,
                                  std::vector<uint32_t>& out) {
    std::vector<SceneObjectSDF> sdfObjs;
    sdfObjs.reserve(objects.size());
    for (size_t i = 0; i < objects.size(); i++) {
        const XRSceneObject& o = objects[i];
        Vec3 op = {o.posX, o.posY, o.posZ};
        float br = fmaxf(o.sizeX, fmaxf(o.sizeY, o.sizeZ)) * 1.2f;
        if (!sphereInFrustum(frustum, op, br)) continue;
        SceneObjectSDF s;
        s.sceneType = o.sceneType;
        s.px = o.posX; s.py = o.posY; s.pz = o.posZ;
        s.sx = o.sizeX; s.sy = o.sizeY; s.sz = o.sizeZ;
        s.color = o.color;
        s.rotation = o.rotation;
        s.boundRadius = br;
        float rad = o.rotation * 3.14159265f / 180.0f;
        s.cosRot = cosf(rad); s.sinRot = sinf(rad);
        s.invSx = 1.0f / fmaxf(s.sx, 0.001f);
        s.invSy = 1.0f / fmaxf(s.sy, 0.001f);
        s.invSz = 1.0f / fmaxf(s.sz, 0.001f);
        s.scaleMin = fminf(fminf(s.sx, s.sy), s.sz);
        sdfObjs.push_back(s);
    }

    const Vec3 up = {0.0f, 1.0f, 0.0f};
    Vec3 svec = vec3_norm(vec3_cross(forward, up));
    Vec3 uvec = vec3_cross(svec, forward);
    float tanHalf = tanf(fovDeg * 3.14159265f / 360.0f);
    float invW = 1.0f / rw, invH = 1.0f / rh;
    const int objCount = (int)sdfObjs.size();
    for (int y = 0; y < rh; y++) {
        for (int x = 0; x < rw; x++) {
            float ndc_x = (2.0f * (x + 0.5f) * invW - 1.0f) * aspect * tanHalf;
            float ndc_y = (1.0f - 2.0f * (y + 0.5f) * invH) * tanHalf;
            Vec3 rd = vec3_norm(vec3_add(vec3_add(vec3_scale(svec, ndc_x),
                                                  vec3_scale(uvec, ndc_y)),
                                         forward));
            float t = 0.0f;
            bool hit = false;
            for (int i = 0; i < 64; i++) {
                Vec3 p = vec3_add(camPos, vec3_scale(rd, t));
                float d = sdSceneMulti(sdfObjs.data(), objCount, p);
                if (d < 0.003f) { hit = true; break; }
                t += d * 0.65f;
                if (t > 20.0f) break;
            }
            if (hit) out[(size_t)y * rw + x] = 0xFFAAAAAA;
        }
    }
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
                n.x = n0 - n1 - n2 + n3;
                n.y = -n0 + n1 - n2 + n3;
                n.z = -n0 - n1 + n2 + n3;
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

// ====================== 方案3: persistent march thread pool ======================
// Replaces the per-frame std::thread create/join: a fixed set of worker threads
// is spawned once (first march frame) and reused for every subsequent frame.
// Each dispatch fills one MultiPrimitiveTileArgs per participating worker; the
// frame's args array stays alive until the pool reports the job done, then the
// frame function's local buffers go out of scope. Tile regions are disjoint so
// the result is bit-identical to the old per-frame spawn/join version.
static std::mutex g_marchPoolMutex;
static std::condition_variable g_marchPoolCv;
static std::vector<std::thread> g_marchPool;
static std::vector<bool> g_marchWorkerDone;   // per-worker "already ran this job"
static bool g_marchPoolExit = false;
static bool g_marchPoolStarted = false;

static struct MarchJob {
    MultiPrimitiveTileArgs* args = nullptr;
    int count = 0;
    int done = 0;
} g_marchJobState;
static MarchJob* g_marchJob = nullptr;

static void marchPoolWorker(int myIdx) {
    std::unique_lock<std::mutex> lk(g_marchPoolMutex);
    for (;;) {
        g_marchPoolCv.wait(lk, [myIdx] {
            return g_marchPoolExit ||
                   (g_marchJob && myIdx < g_marchJob->count && !g_marchWorkerDone[myIdx]);
        });
        if (g_marchPoolExit) return;
        MultiPrimitiveTileArgs* myArgs = &g_marchJob->args[myIdx];
        g_marchWorkerDone[myIdx] = true;
        lk.unlock();
        multiPrimitiveTileWorker(myArgs);
        lk.lock();
        if (++g_marchJobState.done == g_marchJobState.count) {
            g_marchJob = nullptr;
            g_marchPoolCv.notify_all();
        }
    }
}

static void marchPoolEnsure(int poolSize) {
    if (g_marchPoolStarted) return;
    g_marchPoolStarted = true;
    g_marchPool.reserve(poolSize);
    g_marchWorkerDone.resize(poolSize, false);
    for (int i = 0; i < poolSize; i++) g_marchPool.emplace_back(marchPoolWorker, i);
    std::atexit([] {
        {
            std::lock_guard<std::mutex> lk(g_marchPoolMutex);
            g_marchPoolExit = true;
        }
        g_marchPoolCv.notify_all();
        for (auto& t : g_marchPool)
            if (t.joinable()) t.join();
    });
}

// Dispatch `count` jobs (<= pool size) and block until all finish.
static void marchPoolDispatch(MultiPrimitiveTileArgs* args, int count) {
    {
        std::lock_guard<std::mutex> lk(g_marchPoolMutex);
        g_marchJobState.args = args;
        g_marchJobState.count = count;
        g_marchJobState.done = 0;
        std::fill(g_marchWorkerDone.begin(), g_marchWorkerDone.end(), false);
        g_marchJob = &g_marchJobState;
    }
    g_marchPoolCv.notify_all();
    std::unique_lock<std::mutex> lk(g_marchPoolMutex);
    g_marchPoolCv.wait(lk, [] { return g_marchJob == nullptr; });
}

// 方案3: scene constant cache for the march path. The derived per-object
// constants (cosRot/sinRot/invS*/scaleMin/boundRadius) depend only on the
// object's static fields; when the materialized object list is unchanged they
// are computed once and reused across frames. The cache key is the exact byte
// content of the (POD) XRSceneObject list, so reuse is only ever performed on
// an identical scene and the marching result is bit-identical.
static std::vector<XRSceneObject> g_constCacheObjects;
static std::vector<SceneObjectSDF> g_constCacheSdf;

static void rebuildSdfObjCache(const std::vector<XRSceneObject>& objects) {
    g_constCacheSdf.clear();
    g_constCacheSdf.reserve(objects.size());
    for (size_t i = 0; i < objects.size(); i++) {
        const XRSceneObject& o = objects[i];
        SceneObjectSDF s;
        s.sceneType = o.sceneType;
        s.px = o.posX; s.py = o.posY; s.pz = o.posZ;
        s.sx = o.sizeX; s.sy = o.sizeY; s.sz = o.sizeZ;
        s.color = o.color;
        s.rotation = o.rotation;
        s.boundRadius = fmaxf(o.sizeX, fmaxf(o.sizeY, o.sizeZ)) * 1.2f;
        float rad = o.rotation * 3.14159265f / 180.0f;
        s.cosRot = cosf(rad); s.sinRot = sinf(rad);
        s.invSx = 1.0f / fmaxf(s.sx, 0.001f);
        s.invSy = 1.0f / fmaxf(s.sy, 0.001f);
        s.invSz = 1.0f / fmaxf(s.sz, 0.001f);
        s.scaleMin = fminf(fminf(s.sx, s.sy), s.sz);
        g_constCacheSdf.push_back(s);
    }
    g_constCacheObjects = objects;
}

static bool sdfObjCacheMatches(const std::vector<XRSceneObject>& objects) {
    if (g_constCacheObjects.size() != objects.size()) return false;
    if (objects.empty()) return true;
    return memcmp(g_constCacheObjects.data(), objects.data(),
                  objects.size() * sizeof(XRSceneObject)) == 0;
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

    // Build SceneObjectSDF array with frustum culling.
    // 方案3: the per-object derived constants (trig, reciprocal scales, bounds)
    // depend only on the object's static fields, so they are recomputed only
    // when the object list actually changes (bit-identical results).
    int objTotal = (int)objects.size();
    if (!sdfObjCacheMatches(objects)) rebuildSdfObjCache(objects);
    std::vector<SceneObjectSDF> sdfObjs;
    sdfObjs.reserve(objects.size());
    for (size_t i = 0; i < objects.size(); i++) {
        const SceneObjectSDF& c = g_constCacheSdf[i];
        Vec3 objPos = { c.px, c.py, c.pz };
        if (!sphereInFrustum(frustum, objPos, c.boundRadius)) continue;
        sdfObjs.push_back(c);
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

    // 方案3: persistent worker pool, reused every frame (no per-frame spawn).
    marchPoolEnsure((int)num_threads);
    if ((int)num_threads > (int)g_marchPool.size()) num_threads = (unsigned int)g_marchPool.size();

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
    }
    marchPoolDispatch(mArgs.data(), (int)num_threads);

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

    // 方案6: same precomputed-integer-map upscale as meshPathBlitToDIB
    // (identical float mapping, pure integer table lookup in the inner loop).
    const int* colX = getScaleMap(g_scaleX, width, rw);
    const int* colY = getScaleMap(g_scaleY, height, rh);
    for (int y = 0; y < height; y++) {
        const uint32_t* srow = g_renderBuffer.data() + (size_t)colY[y] * rw;
        uint32_t* drow = pixels + (size_t)y * width;
        for (int x = 0; x < width; x++) {
            drow[x] = srow[colX[x]];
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
        if (g_xrLogEnabled) {
            printf("[Backend] Using OpenCL compute backend.\n");
        }
    } else if (g_xrLogEnabled) {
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
    // Scene objects are now persistent (P2): instead of clearing the scene each
    // frame, reset the per-frame declaration slot counter. xr_add_scene_object
    // updates slot `sceneDeclIndex` in place (same slot → same object); a frame
    // that declares fewer objects is truncated by xr_end_frame. This keeps the
    // per-frame scene identical to the old clear+rebuild while avoiding the
    // per-frame allocation churn.
    for (auto& canvas : g_canvas3d) {
        canvas.sceneDeclIndex = 0;
    }
    // Don't clear g_buttons - keep animation state
    return 1;
}

extern "C" int xr_end_frame() {
    if (!g_window) {
        return 0;
    }

    // Truncate any frame that declared fewer objects than the previous one
    // (conditional / dynamic scenes), keeping the persistent scene exactly
    // equal to "this frame's declared objects" like the old clear+rebuild.
    for (auto& canvas : g_canvas3d) {
        if (canvas.sceneDeclIndex < (int)canvas.sceneObjects.size()) {
            canvas.sceneObjects.resize(canvas.sceneDeclIndex);
            canvas.sdfModel.Resize(canvas.sceneDeclIndex);
        }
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

    // Persistent slot update (P2): the frame index is the slot. Declarations are
    // compared against the previous frame's parameters; a slot with identical
    // parameters is left untouched (avoids re-upload / re-extraction churn).
    int slot = canvas.sceneDeclIndex;
    SDFPrimitive prim;
    prim.sceneType = sceneType;
    prim.position = {px, py, pz};
    prim.size = {sx, sy, sz};
    prim.color = color;
    prim.rotation = rotation;
    if (canvas.sdfModel.Put(slot, prim)) {
        canvas.needsRender = true;
    }
    canvas.sceneDeclIndex++;
    if (slot < (int)canvas.sceneObjects.size()) {
        canvas.sceneObjects[slot] = std::move(obj);
    } else {
        canvas.sceneObjects.push_back(std::move(obj));
    }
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
    canvas.sdfModel.Clear();
    canvas.sceneDeclIndex = 0;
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
// Mouse right => deltaYaw > 0 => turn the view right (yaw decreases in the
// standard convention where forward = (-sin yaw, sin pitch, -cos yaw)).
// Mouse down  => deltaPitch > 0 => look down.
extern "C" void xr_camera_look(float deltaYaw, float deltaPitch) {
    g_camera.yaw -= deltaYaw;
    g_camera.pitch -= deltaPitch;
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


====================================================================================================
[2] SOURCE FILE: src/runtime/xraphics/renderer/opengl/OpenGLBackend.cpp  (current working tree, 605 lines, UTF-8)
====================================================================================================

// OpenGLBackend.cpp - OpenGL texture display backend implementation
// P5 adds VBO/IBO triangle mesh rasterization (RenderMesh) with a camera
// matching the CPU ray-march reference (same frustum + same yaw/pitch basis).

#include "OpenGLBackend.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <windows.h>

#ifndef GL_BGRA_EXT
#define GL_BGRA_EXT 0x80E1
#endif
#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER 0x8892
#endif
#ifndef GL_ELEMENT_ARRAY_BUFFER
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#endif
#ifndef GL_STATIC_DRAW
#define GL_STATIC_DRAW 0x88E4
#endif
#ifndef GL_DEPTH_TEST
#define GL_DEPTH_TEST 0x0B71
#endif
#ifndef GL_DEPTH_BUFFER_BIT
#define GL_DEPTH_BUFFER_BIT 0x00000100
#endif
#ifndef GL_COLOR_BUFFER_BIT
#define GL_COLOR_BUFFER_BIT 0x00004000
#endif
#ifndef GL_CLIP_PLANE0
#define GL_CLIP_PLANE0 0x3000
#endif
#ifndef GL_PIXEL_PACK_BUFFER
#define GL_PIXEL_PACK_BUFFER 0x88EB
#endif
#ifndef GL_STREAM_READ
#define GL_STREAM_READ 0x88E0
#endif
#ifndef GL_READ_ONLY
#define GL_READ_ONLY 0x88B8
#endif

bool OpenGLBackend::Init(HWND hwnd, const RenderConfig& config) {
    if (initialized_) return true;
    hwnd_ = hwnd;
    config_ = config;

    hdc_ = GetDC(hwnd_);
    if (!hdc_) return false;

    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize        = sizeof(pfd);
    pfd.nVersion     = 1;
    pfd.dwFlags      = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType   = PFD_TYPE_RGBA;
    pfd.cColorBits   = 32;
    pfd.cDepthBits   = 16;  // P5: depth buffer for mesh rasterization
    pfd.iLayerType   = PFD_MAIN_PLANE;

    int pf = ChoosePixelFormat(hdc_, &pfd);
    if (!pf || !SetPixelFormat(hdc_, pf, &pfd)) {
        ReleaseDC(hwnd_, hdc_);
        hdc_ = nullptr;
        return false;
    }

    hglrc_ = wglCreateContext(hdc_);
    if (!hglrc_) {
        ReleaseDC(hwnd_, hdc_);
        hdc_ = nullptr;
        return false;
    }

    wglMakeCurrent(hdc_, hglrc_);
    curDC_ = hdc_;
    curRC_ = hglrc_;
    LoadGLFunctions();
    initialized_ = true;

    const char* pe = getenv("XFAWA_PROFILE_FRAME");
    profileEnabled_ = pe && atoi(pe) != 0;

    const char* pv = getenv("XFAWA_NO_VSYNC");
    if (pv && atoi(pv) != 0) {
        typedef BOOL(WINAPI* PFNWGLSWAPINTERVALEXTPROC)(int);
        PFNWGLSWAPINTERVALEXTPROC wglSwapIntervalEXT =
            (PFNWGLSWAPINTERVALEXTPROC)wglGetProcAddress("wglSwapIntervalEXT");
        BOOL ok = FALSE;
        if (wglSwapIntervalEXT) ok = wglSwapIntervalEXT(0);
        printf("[OpenGLBackend] XFAWA_NO_VSYNC: proc=%d swapInterval(0)=%d\n",
               wglSwapIntervalEXT != nullptr, ok != FALSE);
        fflush(stdout);
    }
    return true;
}

static inline double glQpcMs(LARGE_INTEGER a, LARGE_INTEGER b) {
    static LARGE_INTEGER freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    return (double)(b.QuadPart - a.QuadPart) / freq.QuadPart * 1000.0;
}

// wglMakeCurrent is only needed when the target DC/RC is not already current
// on this thread. The mesh raster and texture present paths both run on the
// single render thread against the same window DC/RC, so skipping redundant
// calls avoids the per-call GDI/OpenGL dispatcher round-trip.
void OpenGLBackend::MakeCurrentIfNeeded() {
    if (curDC_ == hdc_ && curRC_ == hglrc_) return;
    wglMakeCurrent(hdc_, hglrc_);
    curDC_ = hdc_;
    curRC_ = hglrc_;
}

void OpenGLBackend::LoadGLFunctions() {
    pfn_glGenBuffers_    = (PFNGLGENBUFFERSPROC_LOCAL)wglGetProcAddress("glGenBuffers");
    pfn_glBindBuffer_    = (PFNGLBINDBUFFERPROC_LOCAL)wglGetProcAddress("glBindBuffer");
    pfn_glBufferData_    = (PFNGLBUFFERDATAPROC_LOCAL)wglGetProcAddress("glBufferData");
    pfn_glDeleteBuffers_ = (PFNGLDELETEBUFFERSPROC_LOCAL)wglGetProcAddress("glDeleteBuffers");
    pfn_glMapBuffer_     = (PFNGLMAPBUFFERPROC_LOCAL)wglGetProcAddress("glMapBuffer");
    pfn_glUnmapBuffer_   = (PFNGLUNMAPBUFFERPROC_LOCAL)wglGetProcAddress("glUnmapBuffer");
    if (!pfn_glGenBuffers_ || !pfn_glBindBuffer_ || !pfn_glBufferData_ || !pfn_glDeleteBuffers_) {
        // Modern Windows opengl32.dll exports the GL 1.5 entry points directly.
        HMODULE gl = GetModuleHandleA("opengl32.dll");
        if (gl) {
            if (!pfn_glGenBuffers_)    pfn_glGenBuffers_    = (PFNGLGENBUFFERSPROC_LOCAL)GetProcAddress(gl, "glGenBuffers");
            if (!pfn_glBindBuffer_)    pfn_glBindBuffer_    = (PFNGLBINDBUFFERPROC_LOCAL)GetProcAddress(gl, "glBindBuffer");
            if (!pfn_glBufferData_)    pfn_glBufferData_    = (PFNGLBUFFERDATAPROC_LOCAL)GetProcAddress(gl, "glBufferData");
            if (!pfn_glDeleteBuffers_) pfn_glDeleteBuffers_ = (PFNGLDELETEBUFFERSPROC_LOCAL)GetProcAddress(gl, "glDeleteBuffers");
            if (!pfn_glMapBuffer_)     pfn_glMapBuffer_     = (PFNGLMAPBUFFERPROC_LOCAL)GetProcAddress(gl, "glMapBuffer");
            if (!pfn_glUnmapBuffer_)   pfn_glUnmapBuffer_   = (PFNGLUNMAPBUFFERPROC_LOCAL)GetProcAddress(gl, "glUnmapBuffer");
        }
    }
}

void OpenGLBackend::Shutdown() {
    DestroyTexture();
    DestroyMeshBuffers();
    if (hglrc_) {
        wglMakeCurrent(nullptr, nullptr);
        curDC_ = nullptr;
        curRC_ = nullptr;
        wglDeleteContext(hglrc_);
        hglrc_ = nullptr;
    }
    if (hdc_ && hwnd_) {
        ReleaseDC(hwnd_, hdc_);
        hdc_ = nullptr;
    }
    initialized_ = false;
}

void OpenGLBackend::BeginFrame() {
    perf_.reset();
}

void OpenGLBackend::Render(const RenderView& view, const std::vector<RenderObject>& objects) {
    (void)view; (void)objects;
    // Display-only backend: no compute
}

void OpenGLBackend::EndFrame() {}

// Camera matching the CPU ray-march reference.
//  - cameraMode 0 (legacy, renderPrimitiveTile): per-pixel ray =
//      normalize(M * (ndc_x, ndc_y, -1)) with M = RX(pitch) * Y including the
//      yaw sign and pitch self-reference quirk. The GL frustum has
//      tanHalfX = aspect*fovScale, tanHalfY = fovScale with
//      fovScale = view.fov * 0.5 / 75, and the view matrix is the true 3x3
//      inverse [R | -R*cam]. Matrices are column-major.
//  - cameraMode 1 (scene, renderMultiPrimitiveFrame): standard
//      mat4_look_at(cam, cam+forward, up) with forward=(-sy*cp, sp, -cy*cp) and
//      mat4_perspective(fovDeg, aspect, near, far). The row-major Mat4 flat
//      array equals the GL column-major array, so the same numbers load
//      directly. Aspect uses the override (raster) resolution, which the
//      march path guarantees equals the full-canvas aspect.
void OpenGLBackend::BuildMeshCamera(const RenderView& view, float outProj[16], float outModel[16]) const {
    int w = view.overrideW > 0 ? view.overrideW : (config_.width ? (int)config_.width : 320);
    int h = view.overrideH > 0 ? view.overrideH : (config_.height ? (int)config_.height : 240);
    float aspect = (float)w / (float)h;
    float nearP = view.nearPlane > 0.0f ? view.nearPlane : 0.1f;
    float farP = view.farPlane > 0.0f ? view.farPlane : 100.0f;

    float yawRad = view.yaw * 3.14159265f / 180.0f;
    float pitchRad = view.pitch * 3.14159265f / 180.0f;

    if (view.cameraMode == 1) {
        // ---- Scene look_at camera (renderMultiPrimitiveFrame) ----
        float cy = cosf(yawRad), sy = sinf(yawRad);
        float cp = cosf(pitchRad), sp = sinf(pitchRad);
        float tanHalf = tanf(view.fov * 3.14159265f / 360.0f);
        // Perspective (column-major == row-major Mat4 flat).
        outProj[0] = 1.0f / (aspect * tanHalf); outProj[4] = 0.0f;            outProj[8]  = 0.0f;                       outProj[12] = 0.0f;
        outProj[1] = 0.0f;                      outProj[5] = 1.0f / tanHalf; outProj[9]  = 0.0f;                       outProj[13] = 0.0f;
        outProj[2] = 0.0f;                      outProj[6] = 0.0f;            outProj[10] = -(farP + nearP) / (farP - nearP); outProj[14] = -(2.0f * farP * nearP) / (farP - nearP);
        outProj[3] = 0.0f;                      outProj[7] = 0.0f;            outProj[11] = -1.0f;                       outProj[15] = 0.0f;
        // look_at(cam, cam + forward, up=(0,1,0)), forward = (-sy*cp, sp, -cy*cp)
        float fx = -sy * cp, fy = sp, fz = -cy * cp;
        // s = normalize(cross(f, up)); u = cross(s, f)
        float sx = -fz, syy = 0.0f, sz = fx;  // cross(f, (0,1,0)) = (f.y*0-f.z*1, f.z*0-f.x*0, f.x*1-f.y*0)
        float sl = sx * sx + syy * syy + sz * sz;
        if (sl > 1e-12f) { float inv = 1.0f / sqrtf(sl); sx *= inv; syy *= inv; sz *= inv; }
        float ux = syy * fz - sz * fy, uy = sz * fx - sx * fz, uz = sx * fy - syy * fx;
        float tx = -(sx * view.posX + syy * view.posY + sz * view.posZ);
        float ty = -(ux * view.posX + uy * view.posY + uz * view.posZ);
        float tz = (fx * view.posX + fy * view.posY + fz * view.posZ);
        outModel[0] = sx; outModel[4] = syy; outModel[8]  = sz;  outModel[12] = tx;
        outModel[1] = ux; outModel[5] = uy;  outModel[9]  = uz;  outModel[13] = ty;
        outModel[2] = -fx; outModel[6] = -fy; outModel[10] = -fz; outModel[14] = tz;
        outModel[3] = 0.0f; outModel[7] = 0.0f; outModel[11] = 0.0f; outModel[15] = 1.0f;
        return;
    }

    // ---- Legacy per-primitive camera (renderPrimitiveTile quirk) ----
    float fovScale = view.fov * 0.5f / 75.0f;
    if (fovScale <= 0.0f) fovScale = 0.5f;
    float tanHalfX = aspect * fovScale, tanHalfY = fovScale;

    float l = -tanHalfX * nearP, r = tanHalfX * nearP;
    float b = -tanHalfY * nearP, t = tanHalfY * nearP;
    // Perspective projection: clip = P * view, then divide by w.
    outProj[0] = 2.0f * nearP / (r - l); outProj[4] = 0.0f;             outProj[8]  = 0.0f;                          outProj[12] = 0.0f;
    outProj[1] = 0.0f;                   outProj[5] = 2.0f * nearP / (t - b); outProj[9]  = 0.0f;                  outProj[13] = 0.0f;
    outProj[2] = 0.0f;                   outProj[6] = 0.0f;             outProj[10] = -(farP + nearP) / (farP - nearP); outProj[14] = -2.0f * farP * nearP / (farP - nearP);
    outProj[3] = 0.0f;                   outProj[7] = 0.0f;             outProj[11] = -1.0f;                       outProj[15] = 0.0f;

    float cy = cosf(yawRad), sy = sinf(yawRad);
    float cp = cosf(pitchRad), sp = sinf(pitchRad);
    // Replicate the CPU ray-march camera transform in renderPrimitiveTile
    // EXACTLY (including its yaw sign and pitch self-reference quirk):
    //   yawed_x = x*cy - z*sy;  yawed_z = x*sy + z*cy;
    //   x = yawed_x;  y = y*cp - yawed_z*sp;  z = y*sp + yawed_z*cp;
    // This is the linear map M (camera->world):
    //   M = [cy, 0, -sy; -sy*sp, cp, -cy*sp; sy*k, cp*sp, cy*k], k = cp - sp^2
    // M is not orthogonal (pitch quirk), so the view matrix uses the true
    // 3x3 inverse R = M^-1: view = [R | -R*cam].
    float k = cp - sp * sp;
    float m[3][3] = {
        {cy,       0.0f,     -sy},
        {-sy * sp, cp,       -cy * sp},
        {sy * k,   cp * sp,  cy * k},
    };
    float det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1])
              - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
              + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    float idet = 1.0f / det;
    float inv[3][3];
    inv[0][0] =  (m[1][1] * m[2][2] - m[1][2] * m[2][1]) * idet;
    inv[0][1] = -(m[0][1] * m[2][2] - m[0][2] * m[2][1]) * idet;
    inv[0][2] =  (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * idet;
    inv[1][0] = -(m[1][0] * m[2][2] - m[1][2] * m[2][0]) * idet;
    inv[1][1] =  (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * idet;
    inv[1][2] = -(m[0][0] * m[1][2] - m[0][2] * m[1][0]) * idet;
    inv[2][0] =  (m[1][0] * m[2][1] - m[1][1] * m[2][0]) * idet;
    inv[2][1] = -(m[0][0] * m[2][1] - m[0][1] * m[2][0]) * idet;
    inv[2][2] =  (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * idet;
    // View = [inv | -inv*cam], column-major (column 0 = camera right axis).
    float tx = -(inv[0][0] * view.posX + inv[0][1] * view.posY + inv[0][2] * view.posZ);
    float ty = -(inv[1][0] * view.posX + inv[1][1] * view.posY + inv[1][2] * view.posZ);
    float tz = -(inv[2][0] * view.posX + inv[2][1] * view.posY + inv[2][2] * view.posZ);
    outModel[0] = inv[0][0]; outModel[4] = inv[0][1]; outModel[8]  = inv[0][2]; outModel[12] = tx;
    outModel[1] = inv[1][0]; outModel[5] = inv[1][1]; outModel[9]  = inv[1][2]; outModel[13] = ty;
    outModel[2] = inv[2][0]; outModel[6] = inv[2][1]; outModel[10] = inv[2][2]; outModel[14] = tz;
    outModel[3] = 0.0f; outModel[7] = 0.0f; outModel[11] = 0.0f; outModel[15] = 1.0f;
}

bool OpenGLBackend::RenderMesh(const RenderView& view, const MeshRaster& mesh) {
    return RenderMeshes(view, &mesh, 1);
}

bool OpenGLBackend::RenderMeshes(const RenderView& view, const MeshRaster* meshes, uint32_t meshCount) {
    return DrawMeshesInternal(view, meshes, meshCount);
}

bool OpenGLBackend::DrawMeshesInternal(const RenderView& view, const MeshRaster* meshes, uint32_t meshCount) {
    if (!initialized_ || !hglrc_ || !pfn_glGenBuffers_ || !pfn_glBindBuffer_ ||
        !pfn_glBufferData_ || !pfn_glDeleteBuffers_)
        return false;
    if (!meshes || meshCount == 0)
        return false;
    MakeCurrentIfNeeded();

    const int w = view.overrideW > 0 ? view.overrideW : (config_.width ? (int)config_.width : 320);
    const int h = view.overrideH > 0 ? view.overrideH : (config_.height ? (int)config_.height : 240);
    meshW_ = w; meshH_ = h;
    if ((int)meshPixels_.size() < w * h) meshPixels_.assign((size_t)w * h, 0);

    float proj[16], model[16];
    BuildMeshCamera(view, proj, model);

    glViewport(0, 0, w, h);
    glMatrixMode(GL_PROJECTION);
    glLoadMatrixf(proj);
    glMatrixMode(GL_MODELVIEW);
    glLoadMatrixf(model);

    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);

    // Fixed white material + normals so the readback mask is unambiguous
    // (ambient floor guarantees brightness well above the cleared background).
    glEnable(GL_LIGHTING);
    glEnable(GL_LIGHT0);
    float lpos[4] = {0.0f, 0.0f, 1.0f, 0.0f};
    float la[4] = {0.6f, 0.6f, 0.6f, 1.0f};
    float ld[4] = {0.4f, 0.4f, 0.4f, 1.0f};
    glLightfv(GL_LIGHT0, GL_POSITION, lpos);
    glLightfv(GL_LIGHT0, GL_AMBIENT, la);
    glLightfv(GL_LIGHT0, GL_DIFFUSE, ld);
    glEnable(GL_COLOR_MATERIAL);
    glColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);
    glColor4f(0.85f, 0.85f, 0.85f, 1.0f);
    glShadeModel(GL_SMOOTH);

    uint32_t drawnTris = 0;
    // All meshes share the same MeshRasterVertex layout, so the client-state
    // enable/disable is hoisted out of the per-mesh loop. The vertex/normal
    // pointers must be re-specified per mesh after its VBO is bound: this GL
    // implementation reads vertex data from the buffer that was bound when the
    // pointer was set, so a single pointer can not be reused across buffers.
    static_assert(offsetof(MeshRasterVertex, px) == 0, "vertex layout changed");
    static_assert(offsetof(MeshRasterVertex, nx) == 3 * sizeof(float), "normal layout changed");
    static_assert(offsetof(MeshRasterVertex, color) == 6 * sizeof(float), "vertex layout changed");
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_NORMAL_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    LARGE_INTEGER tU, tUe, tD, tDe;
    if (profileEnabled_) { QueryPerformanceCounter(&tU); QueryPerformanceCounter(&tD); }
    for (uint32_t m = 0; m < meshCount; m++) {
        const MeshRaster& mesh = meshes[m];
        if (!mesh.vertices || mesh.vertexCount == 0 || !mesh.indices || mesh.indexCount == 0)
            continue;

        // Per-cookie VBO/IBO cache. cookie==0 always re-uploads (legacy single
        // RenderMesh callers, where buffers were keyed by count only).
        MeshBufferEntry& e = meshBufs_[mesh.cookie];
        const bool reupload = (mesh.cookie == 0) ||
                              (e.vc != mesh.vertexCount) || (e.ic != mesh.indexCount);
        if (reupload) {
            if (e.vbo) { pfn_glDeleteBuffers_(1, &e.vbo); pfn_glDeleteBuffers_(1, &e.ibo); }
            e.vbo = e.ibo = 0;
            pfn_glGenBuffers_(1, &e.vbo);
            pfn_glGenBuffers_(1, &e.ibo);
            pfn_glBindBuffer_(GL_ARRAY_BUFFER, e.vbo);
            // This legacy GL only supports GL_UNSIGNED_BYTE color arrays (byte
            // order R,G,B), while MeshRasterVertex stores 0xAARRGGBB whose
            // little-endian bytes are B,G,R. Swizzle the low 3 bytes once at
            // upload so glColorPointer reads the scene color correctly. The
            // swizzled copy is transient (only the VBO keeps it).
            std::vector<MeshRasterVertex> swiz;
            const void* vertData = mesh.vertices;
            if (mesh.vertexCount > 0) {
                swiz.resize(mesh.vertexCount);
                for (uint32_t vi = 0; vi < mesh.vertexCount; vi++) {
                    const MeshRasterVertex& src = mesh.vertices[vi];
                    MeshRasterVertex& dst = swiz[vi];
                    dst.px = src.px; dst.py = src.py; dst.pz = src.pz;
                    dst.nx = src.nx; dst.ny = src.ny; dst.nz = src.nz;
                    const uint32_t c = src.color;
                    dst.color = 0xFF000000u | ((c & 0xFFu) << 16) | (c & 0x00FF00u) | ((c >> 16) & 0xFFu);
                }
                vertData = swiz.data();
            }
            pfn_glBufferData_(GL_ARRAY_BUFFER, (ptrdiff_t)(mesh.vertexCount * sizeof(MeshRasterVertex)),
                              vertData, GL_STATIC_DRAW);
            pfn_glBindBuffer_(GL_ELEMENT_ARRAY_BUFFER, e.ibo);
            pfn_glBufferData_(GL_ELEMENT_ARRAY_BUFFER, (ptrdiff_t)(mesh.indexCount * sizeof(uint32_t)),
                              mesh.indices, GL_STATIC_DRAW);
            pfn_glBindBuffer_(GL_ARRAY_BUFFER, 0);
            pfn_glBindBuffer_(GL_ELEMENT_ARRAY_BUFFER, 0);
            e.vc = mesh.vertexCount;
            e.ic = mesh.indexCount;
            if (profileEnabled_) {
                glStats_.uploads++;
                QueryPerformanceCounter(&tUe);
                glStats_.meshUploadMs += glQpcMs(tU, tUe);
                QueryPerformanceCounter(&tU);
            }
        }

        pfn_glBindBuffer_(GL_ARRAY_BUFFER, e.vbo);
        pfn_glBindBuffer_(GL_ELEMENT_ARRAY_BUFFER, e.ibo);
        glVertexPointer(3, GL_FLOAT, sizeof(MeshRasterVertex), (const void*)offsetof(MeshRasterVertex, px));
        glNormalPointer(GL_FLOAT, sizeof(MeshRasterVertex), (const void*)offsetof(MeshRasterVertex, nx));
        // Per-vertex scene colors. Stored as 0xAARRGGBB (little-endian bytes
        // B,G,R,A); GL_BGRA color-pointer type would read them directly, but
        // this legacy GL (GDI/software 1.1) rejects it, so the extractor packs
        // the color so the memory bytes are R,G,B and we use plain
        // GL_UNSIGNED_BYTE (core since 1.1).
        glColorPointer(3, GL_UNSIGNED_BYTE, sizeof(MeshRasterVertex), (const void*)offsetof(MeshRasterVertex, color));
        glDrawElements(GL_TRIANGLES, (GLsizei)mesh.indexCount, GL_UNSIGNED_INT, (const void*)0);
        if (profileEnabled_) {
            QueryPerformanceCounter(&tDe);
            glStats_.meshDrawMs += glQpcMs(tD, tDe);
            QueryPerformanceCounter(&tD);
        }
    }

    glDisableClientState(GL_VERTEX_ARRAY);
    glDisableClientState(GL_NORMAL_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisable(GL_LIGHTING);
    glDisable(GL_LIGHT0);
    glDisable(GL_COLOR_MATERIAL);
    glDisable(GL_DEPTH_TEST);
    pfn_glBindBuffer_(GL_ARRAY_BUFFER, 0);
    pfn_glBindBuffer_(GL_ELEMENT_ARRAY_BUFFER, 0);

    // Read back and flip vertically (GL origin is bottom-left). GL_BGRA_EXT
    // delivers the bytes in B,G,R,A order per pixel, which is exactly the
    // little-endian layout of our 0xAARRGGBB pixel format, so rows can be
    // memcpy'd directly with no per-pixel byte shuffle. The staging buffer is
    // reused across frames (no per-frame heap allocation).
    // Pipeline-overlap: in async mode the glReadPixels goes into a rotating PBO
    // (no CPU stall); GetMeshPixels() maps the previous frame's PBO. In sync
    // mode (selftest/result-exact paths) the readback lands in readback_ and is
    // flipped here, exactly as before. glReadPixels already synchronizes the
    // pipeline in sync mode, so no trailing glFlush() is needed.
    if (profileEnabled_) glStats_.readbacks++;
    if (asyncReadback_ && pfn_glMapBuffer_ && pfn_glUnmapBuffer_) {
        if (pboW_ != w || pboH_ != h || !pbo_[0]) AllocPBOs(w, h);
        pfn_glBindBuffer_(GL_PIXEL_PACK_BUFFER, pbo_[pboCur_]);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, 0, w, h, GL_BGRA_EXT, GL_UNSIGNED_BYTE, 0);
        pfn_glBindBuffer_(GL_PIXEL_PACK_BUFFER, 0);
    } else {
        if (readback_.size() < (size_t)w * h * 4) readback_.resize((size_t)w * h * 4);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, 0, w, h, GL_BGRA_EXT, GL_UNSIGNED_BYTE, readback_.data());
        for (int y = 0; y < h; y++) {
            memcpy(meshPixels_.data() + (size_t)y * w,
                   readback_.data() + (size_t)(h - 1 - y) * w * 4,
                   (size_t)w * 4);
        }
    }
    if (profileEnabled_) {
        QueryPerformanceCounter(&tDe);
        glStats_.meshReadbackMs += glQpcMs(tD, tDe);
    }
    return true;
}

void OpenGLBackend::Present(HDC hdc, int destX, int destY, int destW, int destH) {
    (void)hdc; (void)destX; (void)destY; (void)destW; (void)destH;
    if (!initialized_ || !hglrc_ || !pixels_ || srcW_ <= 0 || srcH_ <= 0) return;
    MakeCurrentIfNeeded();

    LARGE_INTEGER tP0, tP1;
    if (profileEnabled_) QueryPerformanceCounter(&tP0);

    // Upload texture
    if (texW_ != srcW_ || texH_ != srcH_) {
        DestroyTexture();
        glGenTextures(1, &texture_);
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, srcW_, srcH_, 0,
                     GL_BGRA_EXT, GL_UNSIGNED_BYTE, pixels_);
        texW_ = srcW_;
        texH_ = srcH_;
    } else {
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, srcW_, srcH_,
                        GL_BGRA_EXT, GL_UNSIGNED_BYTE, pixels_);
    }
    if (profileEnabled_) {
        QueryPerformanceCounter(&tP1);
        glStats_.presentUploadMs += glQpcMs(tP0, tP1);
        QueryPerformanceCounter(&tP0);
    }

    // Viewport matching the window client area
    glViewport(0, 0, destW, destH);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, destW, destH, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, texture_);

    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f(0, 0);
    glTexCoord2f(1, 0); glVertex2f((float)destW, 0);
    glTexCoord2f(1, 1); glVertex2f((float)destW, (float)destH);
    glTexCoord2f(0, 1); glVertex2f(0, (float)destH);
    glEnd();

    glDisable(GL_TEXTURE_2D);
    glFlush();

    SwapBuffers(hdc_);
    if (profileEnabled_) {
        QueryPerformanceCounter(&tP1);
        glStats_.presentDrawMs += glQpcMs(tP0, tP1);
    }
}

void OpenGLBackend::OnResize(int width, int height) {
    (void)width; (void)height;
}

BackendMemory OpenGLBackend::GetMemoryUsage() const {
    BackendMemory mem;
    if (texture_) {
        mem.textureBytes = texW_ * texH_ * 4;
        mem.totalBytes = mem.textureBytes;
    }
    for (const auto& kv : meshBufs_) {
        const MeshBufferEntry& e = kv.second;
        mem.bufferBytes += e.vc * sizeof(MeshRasterVertex) + e.ic * sizeof(uint32_t);
    }
    mem.totalBytes += mem.bufferBytes;
    return mem;
}

BackendPerf OpenGLBackend::GetPerformanceInfo() const {
    return perf_;
}

void OpenGLBackend::CreateTexture() {
    if (!texture_ && texW_ > 0 && texH_ > 0) {
        glGenTextures(1, &texture_);
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, texW_, texH_, 0,
                     GL_BGRA_EXT, GL_UNSIGNED_BYTE, nullptr);
    }
}

void OpenGLBackend::DestroyTexture() {
    if (texture_) {
        glDeleteTextures(1, &texture_);
        texture_ = 0;
    }
    texW_ = texH_ = 0;
}

void OpenGLBackend::DestroyMeshBuffers() {
    if (initialized_ && pfn_glDeleteBuffers_) {
        for (auto& kv : meshBufs_) {
            MeshBufferEntry& e = kv.second;
            if (e.vbo) pfn_glDeleteBuffers_(1, &e.vbo);
            if (e.ibo) pfn_glDeleteBuffers_(1, &e.ibo);
            e.vbo = e.ibo = 0;
        }
        if (pbo_[0]) { pfn_glDeleteBuffers_(1, &pbo_[0]); pbo_[0] = 0; }
        if (pbo_[1]) { pfn_glDeleteBuffers_(1, &pbo_[1]); pbo_[1] = 0; }
    }
    meshBufs_.clear();
    pboW_ = pboH_ = 0;
    pboPrimed_ = false;
}

void OpenGLBackend::AllocPBOs(int w, int h) {
    const ptrdiff_t size = (ptrdiff_t)w * h * 4;
    for (int i = 0; i < 2; i++) {
        if (!pbo_[i]) pfn_glGenBuffers_(1, &pbo_[i]);
        pfn_glBindBuffer_(GL_PIXEL_PACK_BUFFER, pbo_[i]);
        pfn_glBufferData_(GL_PIXEL_PACK_BUFFER, size, nullptr, GL_STREAM_READ);
    }
    pfn_glBindBuffer_(GL_PIXEL_PACK_BUFFER, 0);
    pboW_ = w;
    pboH_ = h;
    pboPrimed_ = false;
}

const uint32_t* OpenGLBackend::GetMeshPixels() {
    if (meshPixels_.empty()) return nullptr;
    // Sync mode: readback already landed in meshPixels_ during RenderMeshes.
    if (!asyncReadback_ || !pfn_glMapBuffer_ || !pfn_glUnmapBuffer_ || !pbo_[0]) {
        return meshPixels_.data();
    }
    // Async mode: consume the readback that was issued by the previous
    // RenderMeshes call (the other PBO). The first frame maps the just-issued
    // PBO synchronously to prime the pipeline.
    const int cur = pboCur_;
    const int prev = 1 - cur;
    const GLuint src = pboPrimed_ ? pbo_[prev] : pbo_[cur];
    pfn_glBindBuffer_(GL_PIXEL_PACK_BUFFER, src);
    const uint8_t* data = (const uint8_t*)pfn_glMapBuffer_(GL_PIXEL_PACK_BUFFER, GL_READ_ONLY);
    if (data) {
        const int w = meshW_, h = meshH_;
        for (int y = 0; y < h; y++) {
            memcpy(meshPixels_.data() + (size_t)y * w,
                   data + (size_t)(h - 1 - y) * w * 4,
                   (size_t)w * 4);
        }
        pfn_glUnmapBuffer_(GL_PIXEL_PACK_BUFFER);
    }
    pfn_glBindBuffer_(GL_PIXEL_PACK_BUFFER, 0);
    pboCur_ = prev;   // next RenderMeshes reads into the other PBO
    pboPrimed_ = true;
    return meshPixels_.data();
}


====================================================================================================
[3] SOURCE FILE: src/runtime/xraphics/renderer/opengl/OpenGLBackend.h  (current working tree, 147 lines, UTF-8)
====================================================================================================

#pragma once
// OpenGLBackend.h — OpenGL Display Backend
// Inherits IRenderBackend. Display-only: receives pixel buffer, uploads as texture, draws fullscreen quad.
// P5: also rasterizes triangle meshes (MeshRaster) with VBO/IBO + a real camera + depth buffer.
// P6: batch mesh rasterization (RenderMeshes) with a per-cookie VBO/IBO cache.

#include "../IRenderBackend.h"
#include <gl/GL.h>
#include <unordered_map>
#include <vector>

// GL stage timing breakdown (XFAWA_PROFILE_FRAME=1). All sums are per frame;
// the render loop reads + resets them via GetStageStats()/ResetStageStats().
struct GLStageStats {
    double meshUploadMs = 0;    // VBO/IBO glBufferData uploads (DrawMeshesInternal)
    double meshDrawMs = 0;      // glDrawElements loop
    double meshReadbackMs = 0;  // glReadPixels (pipeline sync) + vertical flip copy
    double presentUploadMs = 0; // full-frame texture upload (Present)
    double presentDrawMs = 0;   // fullscreen quad + glFlush + SwapBuffers
    long long uploads = 0;      // number of mesh VBO/IBO pairs uploaded this frame
    long long readbacks = 0;    // glReadPixels calls this frame
    void reset() { *this = GLStageStats(); }
};

class OpenGLBackend : public IRenderBackend {
public:
    OpenGLBackend() = default;
    ~OpenGLBackend() override { Shutdown(); }

    // IRenderBackend
    bool Init(HWND hwnd, const RenderConfig& config) override;
    void Shutdown() override;
    void BeginFrame() override;
    void Render(const RenderView& view, const std::vector<RenderObject>& objects) override;
    void EndFrame() override;
    void Present(HDC hdc, int destX, int destY, int destW, int destH) override;
    void OnResize(int width, int height) override;

    BackendType GetType() const override { return BackendType::OpenGL; }
    BackendCapabilities GetCapabilities() const override {
        BackendCapabilities c;
        c.supportsDisplay = true;
        c.supportsMeshRaster = true;
        c.name = "OpenGL Display";
        return c;
    }
    BackendMemory GetMemoryUsage() const override;
    BackendPerf GetPerformanceInfo() const override;

    const uint32_t* GetFramePixels() const override { return pixels_; }
    int GetFrameWidth() const override { return texW_; }
    int GetFrameHeight() const override { return texH_; }

    // Store external pixel buffer reference for display
    void SetPixelSource(const uint32_t* pixels, int w, int h) override {
        pixels_ = pixels;
        srcW_ = w;
        srcH_ = h;
    }

    // --- P5: triangle mesh rasterization (VBO/IBO) ---
    bool RenderMesh(const RenderView& view, const MeshRaster& mesh) override;
    // --- P6: batch draw with one readback ---
    bool RenderMeshes(const RenderView& view, const MeshRaster* meshes, uint32_t meshCount) override;

    // Last RenderMesh result (0xRRGGBB per pixel, top-down), plus readback size.
    // When async readback is on, this maps the previous frame's PBO (stall-free
    // after the first frame) and copies the flipped rows into meshPixels_.
    const uint32_t* GetMeshPixels();
    int GetMeshWidth() const { return meshW_; }
    int GetMeshHeight() const { return meshH_; }

    // Pipeline-overlap readback mode. async=true: RenderMeshes issues the
    // glReadPixels into a rotating PBO (no CPU stall); the result is consumed by
    // the next GetMeshPixels() call. async=false: synchronous readback (selftest
    // and other result-exact paths keep this). Falls back to sync if GL PBO
    // entry points are unavailable.
    void SetAsyncReadback(bool on) { asyncReadback_ = on; }
    bool AsyncReadback() const { return asyncReadback_; }

    // Stage timing (only accumulated when XFAWA_PROFILE_FRAME=1).
    const GLStageStats& GetStageStats() const { return glStats_; }
    void ResetStageStats() { glStats_.reset(); }

private:
    HWND hwnd_ = nullptr;
    HDC hdc_ = nullptr;
    HGLRC hglrc_ = nullptr;
    HDC curDC_ = nullptr;      // last HDC made current (wglMakeCurrent skip)
    HGLRC curRC_ = nullptr;    // last HGLRC made current (wglMakeCurrent skip)
    GLuint texture_ = 0;
    int texW_ = 0, texH_ = 0;
    int srcW_ = 0, srcH_ = 0;
    bool initialized_ = false;

    const uint32_t* pixels_ = nullptr;

    // Mesh raster state
    struct MeshBufferEntry {
        GLuint vbo = 0;
        GLuint ibo = 0;
        uint32_t vc = 0;
        uint32_t ic = 0;
    };
    std::unordered_map<uint64_t, MeshBufferEntry> meshBufs_;
    int meshW_ = 0, meshH_ = 0;
    std::vector<uint32_t> meshPixels_;
    std::vector<uint8_t> readback_; // persistent GL readback staging, avoids per-frame heap alloc

    // Pipeline-overlap readback: double-buffered PBOs. RenderMeshes reads into
    // pbo_[pboCur_]; GetMeshPixels maps the other PBO (previous frame) and flips
    // it into meshPixels_, then swaps pboCur_.
    GLuint pbo_[2] = {0, 0};
    int pboCur_ = 0;
    bool pboPrimed_ = false;
    int pboW_ = 0, pboH_ = 0;
    bool asyncReadback_ = true;
    void AllocPBOs(int w, int h);

    // GL 1.5 entry points (loaded via wglGetProcAddress on Windows)
    typedef void (APIENTRY* PFNGLGENBUFFERSPROC_LOCAL)(GLsizei n, GLuint* buffers);
    typedef void (APIENTRY* PFNGLBINDBUFFERPROC_LOCAL)(GLenum target, GLuint buffer);
    typedef void (APIENTRY* PFNGLBUFFERDATAPROC_LOCAL)(GLenum target, ptrdiff_t size, const void* data, GLenum usage);
    typedef void (APIENTRY* PFNGLDELETEBUFFERSPROC_LOCAL)(GLsizei n, const GLuint* buffers);
    typedef void* (APIENTRY* PFNGLMAPBUFFERPROC_LOCAL)(GLenum target, GLenum access);
    typedef GLboolean (APIENTRY* PFNGLUNMAPBUFFERPROC_LOCAL)(GLenum target);
    PFNGLGENBUFFERSPROC_LOCAL    pfn_glGenBuffers_ = nullptr;
    PFNGLBINDBUFFERPROC_LOCAL    pfn_glBindBuffer_ = nullptr;
    PFNGLBUFFERDATAPROC_LOCAL    pfn_glBufferData_ = nullptr;
    PFNGLDELETEBUFFERSPROC_LOCAL pfn_glDeleteBuffers_ = nullptr;
    PFNGLMAPBUFFERPROC_LOCAL     pfn_glMapBuffer_ = nullptr;
    PFNGLUNMAPBUFFERPROC_LOCAL   pfn_glUnmapBuffer_ = nullptr;

    BackendPerf perf_;
    RenderConfig config_;
    GLStageStats glStats_;
    bool profileEnabled_ = false;

    void CreateTexture();
    void DestroyTexture();
    void DestroyMeshBuffers();
    void LoadGLFunctions();
    void MakeCurrentIfNeeded();
    bool DrawMeshesInternal(const RenderView& view, const MeshRaster* meshes, uint32_t meshCount);
    void BuildMeshCamera(const RenderView& view, float outProj[16], float outModel[16]) const;
};


====================================================================================================
[4] SOURCE FILE: src/runtime/xraphics/renderer/IRenderBackend.h  (current working tree, 180 lines, UTF-8)
====================================================================================================

#pragma once
// IRenderBackend.h — Unified Backend Interface for Xraphics
// All backends (CPU, OpenGL, OpenCL, Vulkan) must implement this interface.
// Renderer NEVER directly depends on any concrete backend.

#include <cstdint>
#include <string>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

// ---- Backend type ----
enum class BackendType {
    CPU,       // Reference backend (always available)
    OpenGL,    // Display only
    OpenCL,    // Compute only
    Vulkan,    // Compute + Display (future)
    Unknown,
};

// ---- Capabilities ----
struct BackendCapabilities {
    bool supportsCompute  = false;
    bool supportsDisplay  = false;
    bool supportsInterop  = false;
    bool supportsAsync    = false;
    bool supportsMeshRaster = false;  // P5: renders MeshRaster via RenderMesh()
    std::string name;
};

// ---- Memory info ----
struct BackendMemory {
    uint64_t totalBytes    = 0;
    uint64_t textureBytes  = 0;
    uint64_t bufferBytes   = 0;
    uint64_t kernelBytes   = 0;
    void reset() { totalBytes = textureBytes = bufferBytes = kernelBytes = 0; }
};

// ---- Performance info ----
struct BackendPerf {
    double frameTimeMs    = 0;
    double computeTimeMs  = 0;
    double displayTimeMs  = 0;
    double uploadTimeMs   = 0;
    double kernelTimeMs   = 0;
    uint32_t frameCount   = 0;
    void reset() { frameTimeMs = computeTimeMs = displayTimeMs = uploadTimeMs = kernelTimeMs = 0; frameCount = 0; }
};

// ---- Render config ----
struct RenderConfig {
    uint32_t width        = 320;
    uint32_t height       = 240;
    uint32_t tileSize     = 8;
    float sdfEpsilon      = 0.003f;
    uint32_t sdfMaxIter   = 40;
    float stepMultiplier  = 0.65f;
    bool enableProfiling  = true;
    float renderScale     = 1.0f; // 0.5 = half-res internal rendering
};

// ---- Render view (camera) ----
struct RenderView {
    float posX = 0, posY = 0, posZ = 4;
    float yaw = 0, pitch = 0;
    float fov = 60;
    float nearPlane = 0.1f;
    float farPlane  = 100.0f;
    // P6 mesh main path extras:
    // cameraMode: 0 = legacy per-primitive camera (renderPrimitiveTile quirk),
    //              1 = unified scene camera (renderMultiPrimitiveFrame look_at).
    int cameraMode = 0;
    // Mesh raster override resolution (0 = use backend config). Lets the mesh
    // path render at the same internal resolution as the march reference.
    int overrideW = 0;
    int overrideH = 0;
};

// ---- Scene object (matches XRSceneObject) ----
struct RenderObject {
    int    sceneType = 2;    // 2=box, 3=sphere, etc.
    float  posX = 0, posY = 0, posZ = 0;
    float  sizeX = 2, sizeY = 2, sizeZ = 2;
    uint32_t color = 0xFFFF8800;
    float  rotation = 0;
};

// ---- Mesh raster input (P5) ----
// Field layout identical to xraphics_surface::MeshVertex so an extracted
// Mesh can be passed by pointer without a copy.
struct MeshRasterVertex {
    float px, py, pz;
    float nx, ny, nz;
    uint32_t color;  // 0xRRGGBB (alpha ignored)
};

struct MeshRaster {
    const MeshRasterVertex* vertices = nullptr;
    uint32_t vertexCount = 0;
    const uint32_t* indices = nullptr;
    uint32_t indexCount = 0;  // multiple of 3 (triangle list)
    uint64_t cookie = 0;      // P6: VBO/IBO cache identity (0 = always re-upload)
};

// ---- IRenderBackend (unified interface) ----
class IRenderBackend {
public:
    virtual ~IRenderBackend() = default;

    // --- Lifecycle ---
    virtual bool Init(HWND hwnd, const RenderConfig& config) = 0;
    virtual void Shutdown() = 0;

    // --- Frame ---
    virtual void BeginFrame() = 0;
    virtual void Render(const RenderView& view, const std::vector<RenderObject>& objects) = 0;
    virtual void EndFrame() = 0;
    virtual void Present(HDC hdc, int destX, int destY, int destW, int destH) = 0;

    // --- Events ---
    virtual void OnResize(int width, int height) = 0;

    // --- Mesh rasterization (P5) ---
    // Rasterizes a triangle mesh with the given camera into the backend's
    // frame buffer. Display backends override this; compute-only backends
    // keep the default (returns false = unsupported). Backward compatible:
    // the default does nothing.
    virtual bool RenderMesh(const RenderView& view, const MeshRaster& mesh) {
        (void)view; (void)mesh;
        return false;
    }

    // --- Batch mesh rasterization (P6) ---
    // Draws all meshes into the frame buffer with a single readback (chunked
    // world + frustum culling). Display backends override; others return false.
    virtual bool RenderMeshes(const RenderView& view, const MeshRaster* meshes, uint32_t meshCount) {
        (void)view; (void)meshes; (void)meshCount;
        return false;
    }

    // --- Query ---
    virtual BackendType GetType() const = 0;
    virtual BackendCapabilities GetCapabilities() const = 0;
    virtual BackendMemory GetMemoryUsage() const = 0;
    virtual BackendPerf GetPerformanceInfo() const = 0;

    // --- Pixel access (for display backends & reference comparison) ---
    virtual const uint32_t* GetFramePixels() const = 0;
    virtual int GetFrameWidth() const = 0;
    virtual int GetFrameHeight() const = 0;

    // --- Pixel source injection (compute → display backends) ---
    virtual void SetPixelSource(const uint32_t* pixels, int w, int h) { (void)pixels; (void)w; (void)h; }

    // --- Reference verification (GPU backends override these) ---
    virtual bool IsReference() const { return true; }
    virtual int CompareWithReference(const IRenderBackend* ref) const {
        // Default: compare own pixels against ref's pixels
        if (!ref) return -1;
        int w = GetFrameWidth(), h = GetFrameHeight();
        if (w != ref->GetFrameWidth() || h != ref->GetFrameHeight()) return -2;
        const uint32_t* a = GetFramePixels();
        const uint32_t* b = ref->GetFramePixels();
        if (!a || !b) return -3;
        int diffs = 0;
        for (int i = 0; i < w * h; i++) {
            uint32_t ca = a[i], cb = b[i];
            int dr = abs((int)((ca>>16)&0xFF) - (int)((cb>>16)&0xFF));
            int dg = abs((int)((ca>> 8)&0xFF) - (int)((cb>> 8)&0xFF));
            int db = abs((int)((ca    )&0xFF) - (int)((cb    )&0xFF));
            if (dr > 1 || dg > 1 || db > 1) diffs++;
        }
        return diffs;
    }
};


====================================================================================================
[5] SOURCE FILE (UNTRACKED): src/runtime/xraphics/scene/SDFScene.h  (current working tree, 417 lines, UTF-8)
====================================================================================================

#pragma once
// SDFScene.h — Xraphics P2 scene data structures.
//
// Persistent SDF model, spatial index, mesh, and scene containers. Pure data
// plus small helpers: no runtime globals, no backend dependency, so this header
// can be unit-tested and reused by the CPU/OpenCL extractors (P3/P4) and by the
// next-generation main path (P6). See docs/design/NEXT_GEN_ARCHITECTURE.md §4.
//
// The SDF primitive formulas themselves are NOT duplicated here: they come from
// the single shared source renderer/opencl/kernels/sd_primitives.cl (embedded on
// the OpenCL side via SDFPrimitivesSource.h, included as C++ here).

#include "../math/Vec3.h"
#include <cstdint>
#include <cstddef>
#include <cmath>
#include <vector>
#include <unordered_map>
#if defined(_MSC_VER) && !defined(XR_DISABLE_SSE)
#include <immintrin.h>
#define XR_HAS_SSE 1
#else
#define XR_HAS_SSE 0
#endif

// ---- Axis-aligned bounding box ----
struct Bounds {
    Vec3 min, max;

    Bounds() : min{1e30f, 1e30f, 1e30f}, max{-1e30f, -1e30f, -1e30f} {}

    bool IsValid() const { return min.x <= max.x && min.y <= max.y && min.z <= max.z; }

    void Reset() { *this = Bounds(); }

    void Include(Vec3 p) {
        if (p.x < min.x) min.x = p.x; if (p.y < min.y) min.y = p.y; if (p.z < min.z) min.z = p.z;
        if (p.x > max.x) max.x = p.x; if (p.y > max.y) max.y = p.y; if (p.z > max.z) max.z = p.z;
    }

    void IncludeSphere(Vec3 c, float r) {
        Include({c.x - r, c.y - r, c.z - r});
        Include({c.x + r, c.y + r, c.z + r});
    }

    Vec3 Center() const { return {(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f, (min.z + max.z) * 0.5f}; }

    Vec3 Extent() const { return {max.x - min.x, max.y - min.y, max.z - min.z}; }

    bool Intersects(const Bounds& o) const {
        return min.x <= o.max.x && max.x >= o.min.x &&
               min.y <= o.max.y && max.y >= o.min.y &&
               min.z <= o.max.z && max.z >= o.min.z;
    }
};

// ---- SDF primitive (language-side x3d object → here) ----
// sceneType 2..9 reuses the existing mapping (9 = mesh placeholder = box).
struct SDFPrimitive {
    int      sceneType = 2;
    Vec3     position{0.0f, 0.0f, 0.0f};
    Vec3     size{1.0f, 1.0f, 1.0f};
    uint32_t color = 0xFFFFFFFF;
    float    rotation = 0.0f;              // degrees around Y
    float    boundRadius = 1.0f;           // precomputed
    // Precomputed per-object constants (mirrors UploadObjects / sdSceneMulti build)
    float    cosRot = 1.0f, sinRot = 0.0f;
    float    invSx = 1.0f, invSy = 1.0f, invSz = 1.0f;
    float    scaleMin = 1.0f;

    // Recompute boundRadius + transform constants from the raw params.
    void Prepare() {
        boundRadius = fmaxf(size.x, fmaxf(size.y, size.z)) * 1.2f;
        float rotRad = rotation * 3.14159265f / 180.0f;
        cosRot = cosf(rotRad);
        sinRot = sinf(rotRad);
        invSx = 1.0f / fmaxf(size.x, 0.001f);
        invSy = 1.0f / fmaxf(size.y, 0.001f);
        invSz = 1.0f / fmaxf(size.z, 0.001f);
        scaleMin = fminf(size.x, fminf(size.y, size.z));
    }

    bool SameParams(const SDFPrimitive& o) const {
        return sceneType == o.sceneType &&
               position.x == o.position.x && position.y == o.position.y && position.z == o.position.z &&
               size.x == o.size.x && size.y == o.size.y && size.z == o.size.z &&
               color == o.color && rotation == o.rotation;
    }
};

// ---- Spatial acceleration: uniform grid over primitive AABBs ----
struct SpatialHashGrid {
    float cellSize = 1.0f;
    std::unordered_map<int64_t, std::vector<uint32_t>> cells;  // cell key → primitive indices

    static int64_t CellKey(int cx, int cy, int cz) {
        return ((int64_t)(uint32_t)cx << 42) ^ ((int64_t)(uint32_t)cy << 21) ^ (int64_t)(uint32_t)cz;
    }

    void Clear() { cells.clear(); }

    // Insert primIndex into every cell overlapping its AABB.
    void Insert(const Bounds& aabb, uint32_t primIndex) {
        if (!aabb.IsValid()) return;
        int minCx = (int)floorf(aabb.min.x / cellSize), maxCx = (int)floorf(aabb.max.x / cellSize);
        int minCy = (int)floorf(aabb.min.y / cellSize), maxCy = (int)floorf(aabb.max.y / cellSize);
        int minCz = (int)floorf(aabb.min.z / cellSize), maxCz = (int)floorf(aabb.max.z / cellSize);
        if (maxCx - minCx > 64 || maxCy - minCy > 64 || maxCz - minCz > 64) return;  // degenerate guard
        for (int cx = minCx; cx <= maxCx; cx++)
            for (int cy = minCy; cy <= maxCy; cy++)
                for (int cz = minCz; cz <= maxCz; cz++)
                    cells[CellKey(cx, cy, cz)].push_back(primIndex);
    }

    // Appends indices of primitives overlapping the given cell to out.
    void QueryCell(int cx, int cy, int cz, std::vector<uint32_t>& out) const {
        auto it = cells.find(CellKey(cx, cy, cz));
        if (it != cells.end()) out.insert(out.end(), it->second.begin(), it->second.end());
    }
};

// ---- Local SDF field (per-chunk evaluator used by the extractors) ----
// Includes the single shared SDF formula source. The OpenCL-style math names
// are mapped to their float C++ versions for the duration of the include.
#define fmax fmaxf
#define fmin fminf
#define fabs fabsf
#define sqrt sqrtf
#define cos cosf
#define sin sinf
#include "../renderer/opencl/kernels/sd_primitives.cl"
#undef fmax
#undef fmin
#undef fabs
#undef sqrt
#undef cos
#undef sin

// Optional profiling counters attached to a field (nullptr = disabled).
// Pure counters: no timing, no win32 dependency, negligible when disabled.
struct SDFEvalStats {
    long long evalCalls = 0;      // Eval() invocations (incl. gradient samples)
    long long gradientCalls = 0;  // Gradient() invocations (6 Evals each)
    long long primIterations = 0; // total primitives scanned inside Eval()
    long long fullPrimEvals = 0;  // primitives passing the culling test (full eval)
    void reset() { *this = SDFEvalStats(); }
};

struct SDFLocalField {
    const SDFPrimitive* prims = nullptr;   // only primitives overlapping the chunk
    int count = 0;
    Bounds worldBounds;
    SDFEvalStats* stats = nullptr;         // optional profiling (default disabled)
    // Optional SoA cull prefilter (X/Y/Z position + boundRadius). Built once per
    // chunk via PrepareCull(); when empty, Eval falls back to the scalar loop.
    // Results are bit-identical either way (same per-prim math, same order).
    std::vector<float> cullX, cullY, cullZ, cullR;

    void PrepareCull() {
        cullX.resize(count);
        cullY.resize(count);
        cullZ.resize(count);
        cullR.resize(count);
        for (int i = 0; i < count; i++) {
            cullX[i] = prims[i].position.x;
            cullY[i] = prims[i].position.y;
            cullZ[i] = prims[i].position.z;
            cullR[i] = prims[i].boundRadius;
        }
    }

    // Aggregated signed distance, identical to sdSceneMulti/sdSceneMultiImpl.
    float Eval(Vec3 p) const {
        SDFEvalStats* st = stats;
        if (st) st->evalCalls++;
        if (count == 0) return 1000.0f;
        float d = 1000.0f;
#if XR_HAS_SSE
        if (!cullX.empty() && (int)cullX.size() >= count) {
            const float* cx = cullX.data(), *cy = cullY.data();
            const float* cz = cullZ.data(), *cr = cullR.data();
            const __m128 pxv = _mm_set1_ps(p.x);
            const __m128 pyv = _mm_set1_ps(p.y);
            const __m128 pzv = _mm_set1_ps(p.z);
            for (int i = 0; i < count; i += 4) {
                const int n = count - i;
                // Wide conservative prefilter against the batch-start d. This
                // is a superset of the scalar-passing set (d only shrinks, so a
                // prim culled here is culled for any later d too); each lane is
                // then re-checked with the exact scalar cull + current d below,
                // so results are bit-identical to the scalar loop.
                __m128 dxv = _mm_sub_ps(pxv, _mm_loadu_ps(cx + i));
                __m128 dyv = _mm_sub_ps(pyv, _mm_loadu_ps(cy + i));
                __m128 dzv = _mm_sub_ps(pzv, _mm_loadu_ps(cz + i));
                __m128 distSqv = _mm_add_ps(_mm_mul_ps(dxv, dxv),
                                            _mm_add_ps(_mm_mul_ps(dyv, dyv), _mm_mul_ps(dzv, dzv)));
                __m128 brv = _mm_add_ps(_mm_loadu_ps(cr + i), _mm_set1_ps(d));
                __m128 thresh = _mm_mul_ps(brv, brv);
                int mask = _mm_movemask_ps(_mm_cmple_ps(distSqv, thresh));
                if (n < 4) mask &= (1 << n) - 1;
                while (mask) {
                    unsigned long bit = 0;
                    _BitScanForward(&bit, (unsigned long)mask);
                    mask &= mask - 1;
                    const SDFPrimitive& o = prims[i + (int)bit];
                    float dx = p.x - o.position.x;
                    float dy = p.y - o.position.y;
                    float dz = p.z - o.position.z;
                    float distSq = dx*dx + dy*dy + dz*dz;
                    float br = o.boundRadius + d;
                    if (distSq > br * br) continue;
                    if (st) st->fullPrimEvals++;
                    float opx = dx, opy = dy, opz = dz;
                    if (o.cosRot != 1.0f) {
                        float rx = opx * o.cosRot - opz * o.sinRot;
                        float rz = opx * o.sinRot + opz * o.cosRot;
                        opx = rx; opz = rz;
                    }
                    float dObj = sdPrimitiveScene(o.sceneType, opx * o.invSx, opy * o.invSy, opz * o.invSz) * o.scaleMin;
                    d = opSmoothUnion(d, dObj, 0.15f);
                }
            }
            if (st) st->primIterations += count;
            return d;
        }
#endif
        for (int i = 0; i < count; i++) {
            const SDFPrimitive& o = prims[i];
            float dx = p.x - o.position.x, dy = p.y - o.position.y, dz = p.z - o.position.z;
            float distSq = dx*dx + dy*dy + dz*dz;
            float br = o.boundRadius + d;
            if (distSq > br * br) continue;
            if (st) st->fullPrimEvals++;
            float opx = dx, opy = dy, opz = dz;
            if (o.cosRot != 1.0f) {
                float rx = opx * o.cosRot - opz * o.sinRot;
                float rz = opx * o.sinRot + opz * o.cosRot;
                opx = rx; opz = rz;
            }
            float dObj = sdPrimitiveScene(o.sceneType, opx * o.invSx, opy * o.invSy, opz * o.invSz) * o.scaleMin;
            d = opSmoothUnion(d, dObj, 0.15f);
        }
        if (st) st->primIterations += count;
        return d;
    }

    // Normalized gradient via central differences (DC normal source).
    Vec3 Gradient(Vec3 p) const {
        SDFEvalStats* st = stats;
        if (st) st->gradientCalls++;
        const float h = 0.01f;
        float dx = (Eval({p.x + h, p.y, p.z}) - Eval({p.x - h, p.y, p.z})) / (2.0f * h);
        float dy = (Eval({p.x, p.y + h, p.z}) - Eval({p.x, p.y - h, p.z})) / (2.0f * h);
        float dz = (Eval({p.x, p.y, p.z + h}) - Eval({p.x, p.y, p.z - h})) / (2.0f * h);
        return vec3_norm({dx, dy, dz});
    }

    // Color of the primitive with the minimum exact SDF distance at p (the
    // march path's "closest object wins" rule), used to bake per-vertex object
    // colors during surface extraction so the mesh rasterizer shows scene
    // colors. Bound-radius prefilter is safe: a surface point's distance to
    // any center farther than its boundRadius stays > 0, so it can not win.
    // Near-black colors are clamped to grey (same 0.7 rule as the march
    // reference) so lit mesh pixels stay well above the cleared background.
    uint32_t ColorAt(Vec3 p) const {
        if (count == 0) return 0xFFFFFFFFu;
        int best = -1;
        float bestD = 1000.0f;
        for (int i = 0; i < count; i++) {
            const SDFPrimitive& o = prims[i];
            float dx = p.x - o.position.x, dy = p.y - o.position.y, dz = p.z - o.position.z;
            float distSq = dx * dx + dy * dy + dz * dz;
            float br = o.boundRadius;
            if (distSq > br * br) continue;
            float opx = dx, opy = dy, opz = dz;
            if (o.cosRot != 1.0f) {
                float rx = opx * o.cosRot - opz * o.sinRot;
                float rz = opx * o.sinRot + opz * o.cosRot;
                opx = rx; opz = rz;
            }
            float dObj = sdPrimitiveScene(o.sceneType, opx * o.invSx, opy * o.invSy, opz * o.invSz) * o.scaleMin;
            if (dObj < bestD) { bestD = dObj; best = i; }
        }
        if (best < 0) return 0xFFFFFFFFu;
        uint32_t c = prims[best].color;
        if (((c >> 16) & 0xFF) < 13 && ((c >> 8) & 0xFF) < 13 && (c & 0xFF) < 13)
            c = 0xB2B2B2u;   // near-black clamp (march reference rule: 0.7 grey)
        return 0xFF000000u | (c & 0x00FFFFFFu);
    }
};

// ---- Surface extraction ----
enum class ExtractAlgo {
    DualContouring,   // primary (keeps sharp edges)
    SurfaceNets,      // fallback (smooth / low-quality LOD)
};

struct ChunkRange {
    int minX = 0, minY = 0, minZ = 0;   // inclusive cell start
    int sizeX = 16, sizeY = 16, sizeZ = 16;  // cell counts per axis
    Vec3 origin{0.0f, 0.0f, 0.0f};      // world origin of chunk grid
    float cellSize = 0.25f;

    Bounds ToWorldBounds() const {
        Bounds b;
        b.min = {origin.x + minX * cellSize, origin.y + minY * cellSize, origin.z + minZ * cellSize};
        b.max = {origin.x + (minX + sizeX) * cellSize, origin.y + (minY + sizeY) * cellSize, origin.z + (minZ + sizeZ) * cellSize};
        return b;
    }

    static uint64_t ChunkId(int cx, int cy, int cz) {
        return ((uint64_t)(uint32_t)cx << 42) ^ ((uint64_t)(uint32_t)cy << 21) ^ (uint64_t)(uint32_t)cz;
    }
};

// ---- Mesh ----
struct MeshVertex {
    float px, py, pz;
    float nx, ny, nz;
    uint32_t color;
};

struct Mesh {
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;
    Bounds bounds;
    int chunkX = 0, chunkY = 0, chunkZ = 0;  // owning chunk
    uint64_t version = 0;                    // rebuild version
    uint64_t cookie = 0;                     // P6: GPU buffer cache identity
    ExtractAlgo algo = ExtractAlgo::DualContouring;

    void Clear() { vertices.clear(); indices.clear(); bounds.Reset(); }
    bool IsEmpty() const { return vertices.empty() || indices.empty(); }
};

class ISurfaceExtractor {
public:
    virtual ~ISurfaceExtractor() = default;
    // field: chunk-local evaluator (only primitives overlapping the chunk)
    // out:   extracted mesh (vertices / indices / bounds / version)
    virtual bool Extract(const SDFLocalField& field, const ChunkRange& range, Mesh& out) = 0;
};

// ---- Persistent SDF model ----
struct SDFModel {
    std::vector<SDFPrimitive> primitives;
    uint64_t version = 0;          // bumped on any actual change
    SpatialHashGrid grid;
    Bounds worldBounds;

    // Slot-based update matching the per-frame declaration semantics:
    // same slot → same logical object, updated in place. Returns true (and
    // bumps version) only when a parameter actually changed or a slot was added.
    bool Put(size_t slot, const SDFPrimitive& prim) {
        if (slot < primitives.size()) {
            if (primitives[slot].SameParams(prim)) return false;
            primitives[slot] = prim;
        } else {
            primitives.push_back(prim);
        }
        version++;
        return true;
    }

    // Truncate to count (used when a frame declares fewer objects than before).
    void Resize(size_t count) {
        if (count >= primitives.size()) return;
        primitives.resize(count);
        version++;
    }

    void Clear() {
        if (primitives.empty()) return;
        primitives.clear();
        version++;
    }

    // Recompute per-primitive constants + spatial index + world bounds.
    // O(N); call only when version changed.
    void RebuildAcceleration() {
        worldBounds.Reset();
        grid.Clear();
        grid.cellSize = 1.0f;
        for (size_t i = 0; i < primitives.size(); i++) {
            SDFPrimitive& pr = primitives[i];
            pr.Prepare();
            Bounds aabb;
            aabb.IncludeSphere(pr.position, pr.boundRadius);
            worldBounds.IncludeSphere(pr.position, pr.boundRadius);
            grid.Insert(aabb, (uint32_t)i);
        }
    }

    SDFLocalField MakeField() const {
        SDFLocalField f;
        f.prims = primitives.data();
        f.count = (int)primitives.size();
        f.worldBounds = worldBounds;
        return f;
    }
};

// ---- Scene (persistent model + chunk mesh cache + dirty tracking) ----
struct Scene {
    SDFModel model;
    std::unordered_map<uint64_t, Mesh> chunkMeshes;  // key = packed 3D chunk id
    std::vector<uint64_t> dirtyChunks;               // awaiting rebuild / re-upload
    uint64_t extractionVersion = 0;                  // last model.version consumed by extraction

    void MarkChunkDirty(uint64_t chunkId) {
        for (uint64_t id : dirtyChunks) {
            if (id == chunkId) return;
        }
        dirtyChunks.push_back(chunkId);
    }
};


====================================================================================================
[6] SOURCE FILE (UNTRACKED): src/runtime/xraphics/surface/SurfaceExtractor.h  (current working tree, 635 lines, UTF-8)
====================================================================================================

#pragma once
// SurfaceExtractor.h — CPU Dual Contouring + Surface Nets surface extraction (P3).
//
// Header-only (no .cpp / no CMake change, per DEVELOPMENT_CONSTRAINTS §3.2):
// every method is inline, so the whole extractor is available wherever this
// header is included. Consumes the shared SDF field via SDFLocalField
// (SDFScene.h) and emits a Mesh.
//
// Algorithm (docs/design/NEXT_GEN_ARCHITECTURE.md §3):
//   - Sample signed distances at every cell corner.
//   - For each sign-changing cell edge: intersection point + analytic-gradient
//     normal (Hermite data).
//   - Per cell with crossings: one vertex. DualContouring = QEF least squares
//     (3x3 normal equations, degenerate → intersection centroid); SurfaceNets
//     = intersection centroid. Vertex normal = SDF gradient at the vertex.
//   - Topology: one quad per crossed interior grid edge, connecting the four
//     cell vertices of the four cells around that edge (standard MC-lookup
//     dual topology); each quad triangulated. Chunk-boundary edges are skipped
//     (seams are the caller's chunk-margin concern).
//
// Chunk margin / interior culling (design §3.2) is the caller's concern (Scene
// level, P6); this extractor works on the exact ChunkRange it is given.

#include "../scene/SDFScene.h"
#include <vector>
#include <array>
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <chrono>

namespace xraphics_surface {

// Hash for the bit-exact vertex key (three float bit patterns widened to
// int64). std::map -> std::unordered_map: the dedup container is used purely
// for lookup (find/insert), never iterated, so replacing it with a hash map is
// output-identical while cutting the log-factor lookup cost for large meshes.
struct VertexKeyHash {
    size_t operator()(const std::array<int64_t, 3>& k) const noexcept {
        uint64_t h = 0x9E3779B97F4A7C15ull;
        for (int i = 0; i < 3; i++) {
            uint64_t v = (uint64_t)k[i];
            v ^= v >> 33;
            v *= 0xff51afd7ed558ccdULL;
            v ^= v >> 33;
            v *= 0xc4ceb9fe1a85ec53ULL;
            v ^= v >> 33;
            h ^= v;
            h *= 0x94D049BB133111EBull;
        }
        return (size_t)h;
    }
};

// Per-extraction profiling. Set g_activeProfile (thread-local) before calling
// extract() to collect stage timings + counters. All counters/timings are
// additive across chunks within one extraction run.
struct ExtractProfile {
    SDFEvalStats eval;
    double buildFieldMs = 0;    // corner field sampling
    double cellVertexMs = 0;    // edge intersection + QEF + vertex + vertex normal
    double topologyMs = 0;      // quad/index generation
    double orientMs = 0;        // triangle orientation
    double dedupMs = 0;         // vertex dedup
    double chunkFieldMs = 0;    // chunk-local field build outside Extract() (QueryCell+sort+copy+cull), summed across workers
    double storeQueryMs = 0;    // store construction: QueryCell neighbors + idxs sort/unique + copy
    double storeSortMs = 0;     // near-first store ordering sort (Optimization A)
    double storeCullMs = 0;     // PrepareCull SoA cull-array build
    long long cornerEvals = 0;  // corners sampled in buildField
    long long edgeTests = 0;    // edgeIntersect invocations (unique computes)
    long long crossingEdges = 0;// sign-changing edges found
    long long edgeCacheLookups = 0; // edgeHermite() cache lookups
    long long edgeCacheHits = 0;    // lookups that reused a computed Hermite
    long long crossingCells = 0;// cells that produced a vertex
    long long vertices = 0;     // emitted vertices (pre-dedup)
    long long triangles = 0;    // emitted triangles (pre-dedup)
    void reset() { *this = ExtractProfile(); }
};

// Thread-local active profile. Defaults to null (zero overhead). The main
// render thread sets it per extraction; worker threads set their own and the
// caller sums them.
static thread_local ExtractProfile* g_activeProfile = nullptr;

static inline double chronoMs(std::chrono::steady_clock::time_point a,
                              std::chrono::steady_clock::time_point b) {
    return std::chrono::duration<double, std::milli>(b - a).count();
}

namespace detail {

struct HermitePoint {
    float px, py, pz;
    float nx, ny, nz;
};

// Dense corner field for a chunk.
struct Field {
    const SDFLocalField* f = nullptr;
    ExtractProfile* prof = nullptr;      // optional profiling (thread-local)
    int nx = 0, ny = 0, nz = 0;      // corner counts (size+1 per axis)
    std::vector<float> cx, cy, cz;   // corner world coords per axis
    std::vector<float> d;            // signed distances per corner
    std::vector<uint8_t> inside;     // d < 0 per corner

    float cornerDist(int i, int j, int k) const { return d[((size_t)i * ny + j) * nz + k]; }
    bool cornerInside(int i, int j, int k) const { return inside[((size_t)i * ny + j) * nz + k] != 0; }
};

static inline Field buildField(const SDFLocalField& field, const ChunkRange& r) {
    Field g;
    g.f = &field;
    g.prof = g_activeProfile;
    g.nx = r.sizeX + 1;
    g.ny = r.sizeY + 1;
    g.nz = r.sizeZ + 1;
    g.cx.resize(g.nx);
    g.cy.resize(g.ny);
    g.cz.resize(g.nz);
    for (int i = 0; i < g.nx; i++) g.cx[i] = r.origin.x + (r.minX + i) * r.cellSize;
    for (int j = 0; j < g.ny; j++) g.cy[j] = r.origin.y + (r.minY + j) * r.cellSize;
    for (int k = 0; k < g.nz; k++) g.cz[k] = r.origin.z + (r.minZ + k) * r.cellSize;
    g.d.resize((size_t)g.nx * g.ny * g.nz);
    g.inside.resize((size_t)g.nx * g.ny * g.nz);
    for (int i = 0; i < g.nx; i++)
        for (int j = 0; j < g.ny; j++)
            for (int k = 0; k < g.nz; k++) {
                size_t idx = ((size_t)i * g.ny + j) * g.nz + k;
                g.d[idx] = field.Eval({g.cx[i], g.cy[j], g.cz[k]});
                g.inside[idx] = g.d[idx] < 0.0f ? 1 : 0;
                if (g.prof) g.prof->cornerEvals++;
            }
    return g;
}

// Edge intersection between two corners; returns false if no sign change.
static inline bool edgeIntersect(const Field& g, int ia, int ja, int ka,
                                 int ib, int jb, int kb, HermitePoint& out) {
    if (g.prof) g.prof->edgeTests++;
    if (g.cornerInside(ia, ja, ka) == g.cornerInside(ib, jb, kb)) return false;
    if (g.prof) g.prof->crossingEdges++;
    float da = g.cornerDist(ia, ja, ka);
    float db = g.cornerDist(ib, jb, kb);
    float t = (da != db) ? (da / (da - db)) : 0.5f;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    out.px = g.cx[ia] + t * (g.cx[ib] - g.cx[ia]);
    out.py = g.cy[ja] + t * (g.cy[jb] - g.cy[ja]);
    out.pz = g.cz[ka] + t * (g.cz[kb] - g.cz[ka]);
    Vec3 n = g.f->Gradient({out.px, out.py, out.pz});
    out.nx = n.x; out.ny = n.y; out.nz = n.z;
    return true;
}

// Per-chunk cache of grid-edge Hermite results. Every interior grid edge is
// shared by up to 4 cells (each tests it once) plus the topology pass (a 5th
// test); without caching that means up to 5 redundant Gradient() evaluations
// per edge. The Hermite of an edge depends only on its two corners, so all
// consumers can share one exact result. Thread-local (one per worker).
struct EdgeCache {
    int sx = 0, sy = 0, sz = 0;
    int sy1 = 0, sz1 = 0;             // corner counts per axis (size+1)
    std::vector<uint8_t> flag;        // 0=uncached, 1=crossing, 2=clear
    std::vector<HermitePoint> hp;     // valid where flag==1

    void init(int a, int b, int c) {
        sx = a; sy = b; sz = c;
        sy1 = sy + 1; sz1 = sz + 1;
        const size_t n = (size_t)3 * (sx + 1) * sy1 * sz1;
        flag.assign(n, 0);
        hp.resize(n);
    }
    void clear() { if (!flag.empty()) flag.assign(flag.size(), 0); }
    size_t idx(int f, int i, int j, int k) const {
        return (size_t)f * (sx + 1) * sy1 * sz1 + ((size_t)i * sy1 + j) * sz1 + k;
    }
    const HermitePoint* get(int f, int i, int j, int k) const {
        size_t q = idx(f, i, j, k);
        return flag[q] == 1 ? &hp[q] : nullptr;
    }
    bool cached(int f, int i, int j, int k) const { return flag[idx(f, i, j, k)] != 0; }
    void store(int f, int i, int j, int k, bool crossed, const HermitePoint& h) {
        size_t q = idx(f, i, j, k);
        flag[q] = crossed ? 1 : 2;
        if (crossed) hp[q] = h;
    }
};

// Edge Hermite with on-demand caching. Returns the Hermite for the grid edge
// (i,j,k)->(i+di,j+dj,k+dk), computing + caching it on first request.
static inline const HermitePoint* edgeHermite(const Field& g, EdgeCache& ec,
                                              int i, int j, int k,
                                              int di, int dj, int dk) {
    const int f = di ? 0 : (dj ? 1 : 2);
    if (g.prof) g.prof->edgeCacheLookups++;
    if (ec.cached(f, i, j, k)) {
        if (g.prof) g.prof->edgeCacheHits++;
        return ec.get(f, i, j, k);
    }
    HermitePoint h;
    const bool crossed = edgeIntersect(g, i, j, k, i + di, j + dj, k + dk, h);
    ec.store(f, i, j, k, crossed, h);
    return crossed ? ec.get(f, i, j, k) : nullptr;
}

// Solve 3x3 A x = b with partial pivoting. Returns false if singular.
static inline bool solve3x3(float a00, float a01, float a02, float b0,
                            float a10, float a11, float a12, float b1,
                            float a20, float a21, float a22, float b2,
                            float& x, float& y, float& z) {
    float m[3][4] = {
        {a00, a01, a02, b0},
        {a10, a11, a12, b1},
        {a20, a21, a22, b2},
    };
    for (int c = 0; c < 3; c++) {
        int piv = c;
        float best = fabsf(m[c][c]);
        for (int r = c + 1; r < 3; r++) {
            float v = fabsf(m[r][c]);
            if (v > best) { best = v; piv = r; }
        }
        if (best < 1e-12f) return false;
        if (piv != c) std::swap(m[c], m[piv]);
        float dv = m[c][c];
        for (int j = c; j < 4; j++) m[c][j] /= dv;
        for (int r = 0; r < 3; r++) {
            if (r == c) continue;
            float f = m[r][c];
            if (f == 0.0f) continue;
            for (int j = c; j < 4; j++) m[r][j] -= f * m[c][j];
        }
    }
    x = m[0][3]; y = m[1][3]; z = m[2][3];
    return true;
}

// Per-cell vertex from crossing Hermite data. On QEF failure falls back to centroid.
static inline void cellVertex(const HermitePoint* hp, int count, ExtractAlgo algo,
                              float& vx, float& vy, float& vz) {
    if (count == 0) { vx = 0; vy = 0; vz = 0; return; }
    if (algo == ExtractAlgo::DualContouring) {
        float a00 = 0, a01 = 0, a02 = 0, a11 = 0, a12 = 0, a22 = 0;
        float b0 = 0, b1 = 0, b2 = 0;
        for (int q = 0; q < count; q++) {
            float n0 = hp[q].nx, n1 = hp[q].ny, n2 = hp[q].nz;
            float p0 = hp[q].px, p1 = hp[q].py, p2 = hp[q].pz;
            float np = n0 * p0 + n1 * p1 + n2 * p2;
            a00 += n0 * n0; a01 += n0 * n1; a02 += n0 * n2;
            a11 += n1 * n1; a12 += n1 * n2;
            a22 += n2 * n2;
            b0 += n0 * np; b1 += n1 * np; b2 += n2 * np;
        }
        if (!solve3x3(a00, a01, a02, b0, a01, a11, a12, b1, a02, a12, a22, b2, vx, vy, vz)) {
            float sx = 0, sy = 0, sz = 0;
            for (int q = 0; q < count; q++) { sx += hp[q].px; sy += hp[q].py; sz += hp[q].pz; }
            vx = sx / count; vy = sy / count; vz = sz / count;
        }
    } else {
        float sx = 0, sy = 0, sz = 0;
        for (int q = 0; q < count; q++) { sx += hp[q].px; sy += hp[q].py; sz += hp[q].pz; }
        vx = sx / count; vy = sy / count; vz = sz / count;
    }
}

} // namespace detail

// ---- Raw (slot-indexed) extraction for CPU/OpenCL comparison (P4) ----
// Cell slots: cid = (i*sy + j)*sz + k for cell (i,j,k). Raw vertices are NOT
// compacted or deduped: slot arrays hold one entry per cell and present[]
// marks the crossing cells. The OpenCL kernels produce exactly this layout, so
// CPU and GPU raw results can be compared 1:1 (see test_dc_gpu.cpp).

struct RawExtract {
    int sx = 0, sy = 0, sz = 0;
    int minX = 0, minY = 0, minZ = 0;
    float cellSize = 0.25f;
    std::vector<float> cornerD;     // (sx+1)(sy+1)(sz+1), row-major i,j,k
    std::vector<uint8_t> cornerIn;  // cornerD < 0
    std::vector<uint8_t> present;   // sx*sy*sz: 1 = crossing cell
    std::vector<float> vpos;        // 3*sx*sy*sz (valid where present)
    std::vector<float> vnorm;       // 3*sx*sy*sz
    std::vector<uint8_t> crossed;   // rawEdgeCount: 1 = crossed interior edge
    std::vector<uint32_t> indices;  // triangles referencing cell slots
};

inline int rawCellCount(int sx, int sy, int sz) { return sx * sy * sz; }

inline int rawEdgeCount(int sx, int sy, int sz) {
    return sx * (sy - 1) * (sz - 1) + (sx - 1) * sy * (sz - 1) + (sx - 1) * (sy - 1) * sz;
}

// Edge enumeration (must match the OpenCL dc_edge_quad decode and extract()'s
// topology loops exactly): x-edges first, then y-edges, then z-edges, each in
// row-major (i,j,k). r.i/r.j/r.k is the edge's starting corner and fa is the
// axis the edge spans.
struct RawEdge { int fa, i, j, k; };

inline bool decodeRawEdge(int e, int sx, int sy, int sz, RawEdge& r) {
    int ex = sx * (sy - 1) * (sz - 1);
    int ey = (sx - 1) * sy * (sz - 1);
    int ez = (sx - 1) * (sy - 1) * sz;
    if (e < 0 || e >= ex + ey + ez) return false;
    int li, x, y, z;
    if (e < ex)            { r.fa = 0; li = e; x = sx; y = sy - 1; z = sz - 1; }
    else if (e < ex + ey)  { r.fa = 1; li = e - ex; x = sx - 1; y = sy; z = sz - 1; }
    else                   { r.fa = 2; li = e - ex - ey; x = sx - 1; y = sy - 1; z = sz; }
    int k = li % z;
    int t = li / z;
    int j = t % y;
    int i = t / y;
    if (r.fa == 0)      { r.i = i;     r.j = j + 1; r.k = k + 1; }
    else if (r.fa == 1) { r.i = i + 1; r.j = j;     r.k = k + 1; }
    else                { r.i = i + 1; r.j = j + 1; r.k = k; }
    return true;
}

inline int rawCellSlot(int i, int j, int k, int sy, int sz) {
    return (i * sy + j) * sz + k;
}

// The four cell slots around edge (fa, i, j, k) in cyclic order — identical
// mapping to quadAroundEdge.
inline void rawEdgeQuadCells(int fa, int i, int j, int k, int sy, int sz, int c[4]) {
    int a[4][3];
    if (fa == 0) {
        a[0][0] = i;     a[0][1] = j - 1; a[0][2] = k - 1;
        a[1][0] = i;     a[1][1] = j - 1; a[1][2] = k;
        a[2][0] = i;     a[2][1] = j;     a[2][2] = k;
        a[3][0] = i;     a[3][1] = j;     a[3][2] = k - 1;
    } else if (fa == 1) {
        a[0][0] = i - 1; a[0][1] = j;     a[0][2] = k - 1;
        a[1][0] = i - 1; a[1][1] = j;     a[1][2] = k;
        a[2][0] = i;     a[2][1] = j;     a[2][2] = k;
        a[3][0] = i;     a[3][1] = j;     a[3][2] = k - 1;
    } else {
        a[0][0] = i - 1; a[0][1] = j - 1; a[0][2] = k;
        a[1][0] = i - 1; a[1][1] = j;     a[1][2] = k;
        a[2][0] = i;     a[2][1] = j;     a[2][2] = k;
        a[3][0] = i;     a[3][1] = j - 1; a[3][2] = k;
    }
    for (int q = 0; q < 4; q++) c[q] = rawCellSlot(a[q][0], a[q][1], a[q][2], sy, sz);
}

// Rebuild the triangle index list (cell-slot references) from crossed-edge
// flags. Shared by the CPU raw path and the GPU test host so both derive the
// exact same topology from the same crossed[] bits.
inline void buildRawIndices(const std::vector<uint8_t>& crossed, int sx, int sy, int sz,
                            std::vector<uint32_t>& out) {
    out.clear();
    int E = rawEdgeCount(sx, sy, sz);
    for (int e = 0; e < E; e++) {
        if (!crossed[e]) continue;
        RawEdge r;
        decodeRawEdge(e, sx, sy, sz, r);
        int c[4];
        rawEdgeQuadCells(r.fa, r.i, r.j, r.k, sy, sz, c);
        out.push_back((uint32_t)c[0]);
        out.push_back((uint32_t)c[1]);
        out.push_back((uint32_t)c[2]);
        out.push_back((uint32_t)c[0]);
        out.push_back((uint32_t)c[2]);
        out.push_back((uint32_t)c[3]);
    }
}

// ---- Concrete extractors ----

class DualContouringExtractor final : public ISurfaceExtractor {
public:
    bool Extract(const SDFLocalField& field, const ChunkRange& range, Mesh& out) override {
        return extract(field, range, out, ExtractAlgo::DualContouring);
    }

    static bool extract(const SDFLocalField& field, const ChunkRange& range, Mesh& out,
                        ExtractAlgo algo) {
        out.Clear();
        out.algo = algo;
        out.chunkX = range.minX; out.chunkY = range.minY; out.chunkZ = range.minZ;
        out.version = 1;

        ExtractProfile* prof = g_activeProfile;
        auto tB0 = std::chrono::steady_clock::now();
        detail::Field g = detail::buildField(field, range);
        auto tB1 = std::chrono::steady_clock::now();
        if (prof) prof->buildFieldMs += chronoMs(tB0, tB1);
        const int sx = range.sizeX, sy = range.sizeY, sz = range.sizeZ;

        // ---- per-cell vertices ----
        detail::EdgeCache ec;
        ec.init(sx, sy, sz);
        std::vector<int32_t> cellVert((size_t)sx * sy * sz, -1);
        for (int i = 0; i < sx; i++) {
            for (int j = 0; j < sy; j++) {
                for (int k = 0; k < sz; k++) {
                    float vx, vy, vz;
                    Vec3 vn;
                    uint32_t vcolor;
                    if (!cellVertexCompute(g, ec, i, j, k, algo, vx, vy, vz, vn, vcolor)) continue;
                    size_t cellIdx = ((size_t)i * sy + j) * sz + k;
                    cellVert[cellIdx] = (int32_t)out.vertices.size();
                    out.vertices.push_back({vx, vy, vz, vn.x, vn.y, vn.z, vcolor});
                    out.bounds.Include({vx, vy, vz});
                    if (prof) prof->crossingCells++;
                }
            }
        }
        auto tB2 = std::chrono::steady_clock::now();
        if (prof) prof->cellVertexMs += chronoMs(tB1, tB2);

        // ---- topology: one quad per crossed interior grid edge ----
        // The four cells around a crossed edge form the dual quad. Interior
        // edges only: chunk-boundary quads would hang off the mesh (the
        // caller adds a margin when chunk seams matter, see §3.2). Edges were
        // already classified + Hermite-cached by the cell pass, so this is
        // pure cache lookups.
        for (int i = 0; i < sx; i++)
            for (int j = 1; j < sy; j++)
                for (int k = 1; k < sz; k++) {
                    if (detail::edgeHermite(g, ec, i, j, k, 1, 0, 0))
                        quadAroundEdge(cellVert, i, j, k, sx, sy, sz, 0, out);
                }
        for (int i = 1; i < sx; i++)
            for (int j = 0; j < sy; j++)
                for (int k = 1; k < sz; k++) {
                    if (detail::edgeHermite(g, ec, i, j, k, 0, 1, 0))
                        quadAroundEdge(cellVert, i, j, k, sx, sy, sz, 1, out);
                }
        for (int i = 1; i < sx; i++)
            for (int j = 1; j < sy; j++)
                for (int k = 0; k < sz; k++) {
                    if (detail::edgeHermite(g, ec, i, j, k, 0, 0, 1))
                        quadAroundEdge(cellVert, i, j, k, sx, sy, sz, 2, out);
                }
        auto tB3 = std::chrono::steady_clock::now();
        if (prof) prof->topologyMs += chronoMs(tB2, tB3);

        orient(out);
        auto tB4 = std::chrono::steady_clock::now();
        if (prof) prof->orientMs += chronoMs(tB3, tB4);

        dedup(out);
        auto tB5 = std::chrono::steady_clock::now();
        if (prof) prof->dedupMs += chronoMs(tB4, tB5);
        if (prof) {
            prof->vertices += out.vertices.size();
            prof->triangles += out.indices.size() / 3;
        }
        return !out.vertices.empty();
    }

    // Raw slot-indexed extraction (no compaction, no orient, no dedup) for
    // 1:1 comparison against the OpenCL kernels (P4). See RawExtract.
    static bool extractRaw(const SDFLocalField& field, const ChunkRange& range,
                           ExtractAlgo algo, RawExtract& out) {
        out.sx = range.sizeX; out.sy = range.sizeY; out.sz = range.sizeZ;
        out.minX = range.minX; out.minY = range.minY; out.minZ = range.minZ;
        out.cellSize = range.cellSize;
        detail::Field g = detail::buildField(field, range);
        const int sx = range.sizeX, sy = range.sizeY, sz = range.sizeZ;
        out.cornerD = g.d;
        out.cornerIn = g.inside;
        const int nc = rawCellCount(sx, sy, sz);
        out.present.assign(nc, 0);
        out.vpos.assign(nc * 3, 0.0f);
        out.vnorm.assign(nc * 3, 0.0f);
        detail::EdgeCache ec;
        ec.init(sx, sy, sz);
        for (int i = 0; i < sx; i++)
            for (int j = 0; j < sy; j++)
                for (int k = 0; k < sz; k++) {
                    float vx, vy, vz;
                    Vec3 vn;
                    uint32_t vcolor;
                    if (!cellVertexCompute(g, ec, i, j, k, algo, vx, vy, vz, vn, vcolor)) continue;
                    size_t cid = ((size_t)i * sy + j) * sz + k;
                    out.present[cid] = 1;
                    out.vpos[cid * 3 + 0] = vx;
                    out.vpos[cid * 3 + 1] = vy;
                    out.vpos[cid * 3 + 2] = vz;
                    out.vnorm[cid * 3 + 0] = vn.x;
                    out.vnorm[cid * 3 + 1] = vn.y;
                    out.vnorm[cid * 3 + 2] = vn.z;
                }
        const int E = rawEdgeCount(sx, sy, sz);
        out.crossed.assign(E, 0);
        for (int e = 0; e < E; e++) {
            RawEdge r;
            decodeRawEdge(e, sx, sy, sz, r);
            int di = (r.fa == 0) ? 1 : 0;
            int dj = (r.fa == 1) ? 1 : 0;
            int dk = (r.fa == 2) ? 1 : 0;
            if (detail::edgeHermite(g, ec, r.i, r.j, r.k, di, dj, dk))
                out.crossed[e] = 1;
        }
        buildRawIndices(out.crossed, sx, sy, sz, out.indices);
        return true;
    }

private:
    // Per-cell Hermite collection + QEF/centroid vertex + gradient normal.
    // Returns false when the cell has no crossings. Shared by the compacted
    // path (extract) and the raw path (extractRaw) so both stay identical.
    static bool cellVertexCompute(const detail::Field& g, detail::EdgeCache& ec,
                                  int i, int j, int k,
                                  ExtractAlgo algo, float& vx, float& vy, float& vz,
                                  Vec3& vn, uint32_t& vcolor) {
        detail::HermitePoint hp[12];
        int cnt = 0;
        // 12 cell edges: 4 along x, 4 along y, 4 along z. Edge Hermite results
        // are cached per unique grid edge (shared by 4 cells) so the analytic
        // gradient runs once per edge instead of once per adjacent cell.
        for (int q = 0; q < 4; q++) {
            int dj = (q >> 1) & 1, dk = q & 1;
            if (const detail::HermitePoint* h =
                    detail::edgeHermite(g, ec, i, j + dj, k + dk, 1, 0, 0))
                hp[cnt++] = *h;
            if (const detail::HermitePoint* h =
                    detail::edgeHermite(g, ec, i + dj, j, k + dk, 0, 1, 0))
                hp[cnt++] = *h;
            if (const detail::HermitePoint* h =
                    detail::edgeHermite(g, ec, i + dj, j + dk, k, 0, 0, 1))
                hp[cnt++] = *h;
        }
        if (cnt == 0) return false;
        detail::cellVertex(hp, cnt, algo, vx, vy, vz);
        vx = std::max(g.cx[i], std::min(g.cx[i + 1], vx));
        vy = std::max(g.cy[j], std::min(g.cy[j + 1], vy));
        vz = std::max(g.cz[k], std::min(g.cz[k + 1], vz));
        vn = g.f->Gradient({vx, vy, vz});  // vertex normal = analytic gradient
        vcolor = g.f ? g.f->ColorAt({vx, vy, vz}) : 0xFFFFFFFFu;
        return true;
    }

    // Quad of the four cells around the grid edge starting at corner
    // (i,j,k), spanning axis fa (0=x,1=y,2=z). If any surrounding cell is a
    // non-crossing cell the quad is dropped (defensive: cannot happen for a
    // valid sign-change edge, since every cell sharing the edge contains it).
    static void quadAroundEdge(const std::vector<int32_t>& cv, int i, int j, int k,
                               int sx, int sy, int sz, int fa, Mesh& out) {
        int32_t c[4];
        if (fa == 0) {  // x-edge: cells ordered in the (y,z) plane
            c[0] = cellIdx(cv, i, j - 1, k - 1, sx, sy, sz);
            c[1] = cellIdx(cv, i, j - 1, k, sx, sy, sz);
            c[2] = cellIdx(cv, i, j, k, sx, sy, sz);
            c[3] = cellIdx(cv, i, j, k - 1, sx, sy, sz);
        } else if (fa == 1) {  // y-edge: cells ordered in the (x,z) plane
            c[0] = cellIdx(cv, i - 1, j, k - 1, sx, sy, sz);
            c[1] = cellIdx(cv, i - 1, j, k, sx, sy, sz);
            c[2] = cellIdx(cv, i, j, k, sx, sy, sz);
            c[3] = cellIdx(cv, i, j, k - 1, sx, sy, sz);
        } else {  // z-edge: cells ordered in the (x,y) plane
            c[0] = cellIdx(cv, i - 1, j - 1, k, sx, sy, sz);
            c[1] = cellIdx(cv, i - 1, j, k, sx, sy, sz);
            c[2] = cellIdx(cv, i, j, k, sx, sy, sz);
            c[3] = cellIdx(cv, i, j - 1, k, sx, sy, sz);
        }
        if (c[0] < 0 || c[1] < 0 || c[2] < 0 || c[3] < 0) return;
        out.indices.push_back((uint32_t)c[0]);
        out.indices.push_back((uint32_t)c[1]);
        out.indices.push_back((uint32_t)c[2]);
        out.indices.push_back((uint32_t)c[0]);
        out.indices.push_back((uint32_t)c[2]);
        out.indices.push_back((uint32_t)c[3]);
    }

    static int32_t cellIdx(const std::vector<int32_t>& cv, int i, int j, int k,
                           int sx, int sy, int sz) {
        if (i < 0 || j < 0 || k < 0 || i >= sx || j >= sy || k >= sz) return -1;
        return cv[((size_t)i * sy + j) * sz + k];
    }

    // Orient every triangle outward w.r.t. the average of its vertex normals.
    static void orient(Mesh& out) {
        for (size_t t = 0; t + 2 < out.indices.size(); t += 3) {
            uint32_t a = out.indices[t], b = out.indices[t + 1], c = out.indices[t + 2];
            const MeshVertex& va = out.vertices[a];
            const MeshVertex& vb = out.vertices[b];
            const MeshVertex& vc = out.vertices[c];
            float e1x = vb.px - va.px, e1y = vb.py - va.py, e1z = vb.pz - va.pz;
            float e2x = vc.px - va.px, e2y = vc.py - va.py, e2z = vc.pz - va.pz;
            float tx = e1y * e2z - e1z * e2y;
            float ty = e1z * e2x - e1x * e2z;
            float tz = e1x * e2y - e1y * e2x;
            float anx = va.nx + vb.nx + vc.nx;
            float any = va.ny + vb.ny + vc.ny;
            float anz = va.nz + vb.nz + vc.nz;
            if (tx * anx + ty * any + tz * anz < 0.0f) {
                std::swap(out.indices[t + 1], out.indices[t + 2]);
            }
        }
    }

    // Merge bit-identical vertices (grid edges / face points are computed
    // multiple times across adjacent faces). Restores a watertight index
    // topology; duplicates keep the exact same position + normal.
    static void dedup(Mesh& out) {
        std::unordered_map<std::array<int64_t, 3>, uint32_t, VertexKeyHash> seen;
        seen.reserve(out.vertices.size() / 2 + 1);
        std::vector<uint32_t> remap(out.vertices.size());
        std::vector<MeshVertex> vnew;
        vnew.reserve(out.vertices.size());
        for (size_t vi = 0; vi < out.vertices.size(); vi++) {
            const MeshVertex& v = out.vertices[vi];
            uint32_t bx, by, bz;
            std::memcpy(&bx, &v.px, 4);   // bit-exact float keys
            std::memcpy(&by, &v.py, 4);
            std::memcpy(&bz, &v.pz, 4);
            auto key = std::array<int64_t, 3>{ (int64_t)bx, (int64_t)by, (int64_t)bz };
            auto it = seen.find(key);
            if (it == seen.end()) {
                uint32_t ni = (uint32_t)vnew.size();
                seen[key] = ni;
                vnew.push_back(v);
                remap[vi] = ni;
            } else {
                remap[vi] = it->second;
            }
        }
        for (size_t t = 0; t < out.indices.size(); t++) {
            out.indices[t] = remap[out.indices[t]];
        }
        out.vertices.swap(vnew);
    }
};

class SurfaceNetsExtractor final : public ISurfaceExtractor {
public:
    bool Extract(const SDFLocalField& field, const ChunkRange& range, Mesh& out) override {
        return DualContouringExtractor::extract(field, range, out, ExtractAlgo::SurfaceNets);
    }
};

} // namespace xraphics_surface


====================================================================================================
# 测试资料（原样附在末尾）
====================================================================================================

====================================================================================================
[7] TEST DATA: test_results/_ab_log.txt  (A/B 20 行原始数据 + min 汇总, 2026-08-11)
====================================================================================================

cube_gallery overlap  pass1    4.755 ms   210.3 FPS
cube_gallery overlap  pass2    4.504 ms   222.0 FPS
cube_gallery sync     pass1    6.335 ms   157.8 FPS
cube_gallery sync     pass2    6.350 ms   157.5 FPS
mc_p6        overlap  pass1    6.088 ms   164.3 FPS
mc_p6        overlap  pass2    6.612 ms   151.2 FPS
mc_p6        sync     pass1    7.622 ms   131.2 FPS
mc_p6        sync     pass2    8.069 ms   123.9 FPS
stress_4096  overlap  pass1   23.411 ms    42.7 FPS
stress_4096  overlap  pass2    5.887 ms   169.9 FPS
stress_4096  sync     pass1    8.572 ms   116.7 FPS
stress_4096  sync     pass2   11.220 ms    89.1 FPS
stress_128   overlap  pass1   10.907 ms    91.7 FPS
stress_128   overlap  pass2   11.529 ms    86.7 FPS
stress_128   sync     pass1    9.463 ms   105.7 FPS
stress_128   sync     pass2    8.981 ms   111.3 FPS
stress_65536 overlap  pass1    8.647 ms   115.7 FPS
stress_65536 overlap  pass2    9.550 ms   104.7 FPS
stress_65536 sync     pass1    8.760 ms   114.2 FPS
stress_65536 sync     pass2   11.796 ms    84.8 FPS

=== Summary (min per mode) ===
cube_gallery overlap  min   4.504 ms =  222.0 FPS   avg   4.630 ms
cube_gallery sync     min   6.335 ms =  157.8 FPS   avg   6.342 ms
mc_p6        overlap  min   6.088 ms =  164.3 FPS   avg   6.350 ms
mc_p6        sync     min   7.622 ms =  131.2 FPS   avg   7.846 ms
stress_4096  overlap  min   5.887 ms =  169.9 FPS   avg  14.649 ms
stress_4096  sync     min   8.572 ms =  116.7 FPS   avg   9.896 ms
stress_128   overlap  min  10.907 ms =   91.7 FPS   avg  11.218 ms
stress_128   sync     min   8.981 ms =  111.3 FPS   avg   9.222 ms
stress_65536 overlap  min   8.647 ms =  115.7 FPS   avg   9.099 ms
stress_65536 sync     min   8.760 ms =  114.2 FPS   avg  10.278 ms


====================================================================================================
[8] TEST DATA: _ab_out.txt  (位于仓库根目录；用户所指 test_results/_ab_out.txt 不存在。2026-08-11 方案8 A/B 完整输出含 stress_65536 全阶段 profile)
====================================================================================================

[OpenGLBackend] XFAWA_NO_VSYNC: proc=1 swapInterval(0)=1
[MeshPath] extraction #1 (FIRST): 260 chunks (390 jobs/4 workers, grid 2x3x65 of 16x4x16 cells, world 17x5x1025), 96084 tris, 4445.8 ms

========== xfawaPL Profiler Report ==========
Frames: 10

--- Timing (ms/frame avg) ---
  Frame Total:       577.938 ms  (   1.7 FPS)
  CPU Render:          0.000 ms  (  0.0%)
    Frustum Cull:      0.000 ms  (-nan(ind)%)
    SDF Build:         0.000 ms  (-nan(ind)%)
    Tile Render:       0.000 ms  (-nan(ind)%)
  Compositing:         0.661 ms  (  0.1%)
  GDI Paint:           0.000 ms  (  0.0%)
  Backend (GL):       11.350 ms  (  2.0%)

--- Ray March Stats (per frame avg) ---
  Total Rays:              0
  Total Hits:              0  (-nan(ind)%)
  Total Steps:             0
  Max Steps:               0
  Avg Steps/Ray:    -nan(ind)
  SDF Calls:               0  (-nan(ind) per ray)
  Normal SDFs:             0  (-nan(ind) per hit)
  Closest Searches:        0

--- Frustum Culling ---
  Objects Total:           0
  Objects Visible:         0  (-nan(ind)%)

--- P6 Mesh Path ---
  Mesh Render:        51.155 ms  (  8.9%)
  Mesh Extract(once): 4445.8 ms
  Chunks Total:          260
  Chunks Visible:        234  ( 90.0%)
  Tris Total:          96084
  Tris Drawn:          86476

--- Frame Stage Breakdown (avg over 10 frames, 100.0% = of frame) ---
  Scene Update:        0.001 ms
  RebuildAccel:       59.761 ms  [1 frames]
  March Fallback:      3.256 ms
  Canvas Render:       0.000 ms
  Mesh Cull/Raster:    0.025 ms  (  0.0%)
  Mesh Upload:        45.260 ms  (  7.8%)  [260 uploads]
  Mesh Draw:          45.857 ms  (  7.9%)
  Mesh Readback:       5.130 ms  (  0.9%)  [9 sync]
  Compositing:         0.661 ms  (  0.1%)
  GDI Paint:           0.000 ms  (  0.0%)
  Present Upload:      1.835 ms  (  0.3%)
  Present Draw/Swap:   9.510 ms  (  1.6%)
  Other (overhead):  406.642 ms
  Max frame:        5576.205 ms   max mesh render:  457.189 ms   max backend:   40.171 ms
  Extraction:       4445.8 ms over 1 frame(s)
  Steady-state mesh frame (no extract/upload):   16.882 ms  = 59.2 FPS
  Rebuild frames: 1 | GPU mesh uploads: 260 | glReadPixels syncs: 9 | mesh-active frames: 9/10
=============================================


========== xfawaPL Profiler Report ==========
Frames: 20

--- Timing (ms/frame avg) ---
  Frame Total:       295.455 ms  (   3.4 FPS)
  CPU Render:          0.000 ms  (  0.0%)
    Frustum Cull:      0.000 ms  (-nan(ind)%)
    SDF Build:         0.000 ms  (-nan(ind)%)
    Tile Render:       0.000 ms  (-nan(ind)%)
  Compositing:         0.886 ms  (  0.3%)
  GDI Paint:           0.000 ms  (  0.0%)
  Backend (GL):        8.139 ms  (  2.8%)

--- Ray March Stats (per frame avg) ---
  Total Rays:              0
  Total Hits:              0  (-nan(ind)%)
  Total Steps:             0
  Max Steps:               0
  Avg Steps/Ray:    -nan(ind)
  SDF Calls:               0  (-nan(ind) per ray)
  Normal SDFs:             0  (-nan(ind) per hit)
  Closest Searches:        0

--- Frustum Culling ---
  Objects Total:           0
  Objects Visible:         0  (-nan(ind)%)

--- P6 Mesh Path ---
  Mesh Render:        28.766 ms  (  9.7%)
  Mesh Extract(once): 4445.8 ms
  Chunks Total:          260
  Chunks Visible:        247  ( 95.0%)
  Tris Total:          96084
  Tris Drawn:          91280

--- Frame Stage Breakdown (avg over 20 frames, 100.0% = of frame) ---
  Scene Update:        0.001 ms
  RebuildAccel:       29.881 ms  [1 frames]
  March Fallback:      1.628 ms
  Canvas Render:       0.000 ms
  Mesh Cull/Raster:    0.027 ms  (  0.0%)
  Mesh Upload:        22.630 ms  (  7.7%)  [260 uploads]
  Mesh Draw:          23.329 ms  (  7.9%)
  Mesh Readback:       5.313 ms  (  1.8%)  [19 sync]
  Compositing:         0.886 ms  (  0.3%)
  GDI Paint:           0.000 ms  (  0.0%)
  Present Upload:      1.888 ms  (  0.6%)
  Present Draw/Swap:   6.237 ms  (  2.1%)
  Other (overhead):  203.634 ms
  Max frame:        5576.205 ms   max mesh render:  457.189 ms   max backend:   40.171 ms
  Extraction:       4445.8 ms over 1 frame(s)
  Steady-state mesh frame (no extract/upload):   14.709 ms  = 68.0 FPS
  Rebuild frames: 1 | GPU mesh uploads: 260 | glReadPixels syncs: 19 | mesh-active frames: 19/20
=============================================


========== xfawaPL Profiler Report ==========
Frames: 30

--- Timing (ms/frame avg) ---
  Frame Total:       200.168 ms  (   5.0 FPS)
  CPU Render:          0.000 ms  (  0.0%)
    Frustum Cull:      0.000 ms  (-nan(ind)%)
    SDF Build:         0.000 ms  (-nan(ind)%)
    Tile Render:       0.000 ms  (-nan(ind)%)
  Compositing:         0.841 ms  (  0.4%)
  GDI Paint:           0.000 ms  (  0.0%)
  Backend (GL):        6.505 ms  (  3.2%)

--- Ray March Stats (per frame avg) ---
  Total Rays:              0
  Total Hits:              0  (-nan(ind)%)
  Total Steps:             0
  Max Steps:               0
  Avg Steps/Ray:    -nan(ind)
  SDF Calls:               0  (-nan(ind) per ray)
  Normal SDFs:             0  (-nan(ind) per hit)
  Closest Searches:        0

--- Frustum Culling ---
  Objects Total:           0
  Objects Visible:         0  (-nan(ind)%)

--- P6 Mesh Path ---
  Mesh Render:        20.870 ms  ( 10.4%)
  Mesh Extract(once): 4445.8 ms
  Chunks Total:          260
  Chunks Visible:        251  ( 96.7%)
  Tris Total:          96084
  Tris Drawn:          92881

--- Frame Stage Breakdown (avg over 30 frames, 100.0% = of frame) ---
  Scene Update:        0.001 ms
  RebuildAccel:       19.921 ms  [1 frames]
  March Fallback:      1.085 ms
  Canvas Render:       0.000 ms
  Mesh Cull/Raster:    0.042 ms  (  0.0%)
  Mesh Upload:        15.087 ms  (  7.5%)  [260 uploads]
  Mesh Draw:          15.990 ms  (  8.0%)
  Mesh Readback:       4.772 ms  (  2.4%)  [29 sync]
  Compositing:         0.841 ms  (  0.4%)
  GDI Paint:           0.000 ms  (  0.0%)
  Present Upload:      1.569 ms  (  0.8%)
  Present Draw/Swap:   4.925 ms  (  2.5%)
  Other (overhead):  135.933 ms
  Max frame:        5576.205 ms   max mesh render:  457.189 ms   max backend:   40.171 ms
  Extraction:       4445.8 ms over 1 frame(s)
  Steady-state mesh frame (no extract/upload):   12.882 ms  = 77.6 FPS
  Rebuild frames: 1 | GPU mesh uploads: 260 | glReadPixels syncs: 29 | mesh-active frames: 29/30
=============================================


========== xfawaPL Profiler Report ==========
Frames: 40

--- Timing (ms/frame avg) ---
  Frame Total:       152.314 ms  (   6.6 FPS)
  CPU Render:          0.000 ms  (  0.0%)
    Frustum Cull:      0.000 ms  (-nan(ind)%)
    SDF Build:         0.000 ms  (-nan(ind)%)
    Tile Render:       0.000 ms  (-nan(ind)%)
  Compositing:         0.746 ms  (  0.5%)
  GDI Paint:           0.000 ms  (  0.0%)
  Backend (GL):        5.653 ms  (  3.7%)

--- Ray March Stats (per frame avg) ---
  Total Rays:              0
  Total Hits:              0  (-nan(ind)%)
  Total Steps:             0
  Max Steps:               0
  Avg Steps/Ray:    -nan(ind)
  SDF Calls:               0  (-nan(ind) per ray)
  Normal SDFs:             0  (-nan(ind) per hit)
  Closest Searches:        0

--- Frustum Culling ---
  Objects Total:           0
  Objects Visible:         0  (-nan(ind)%)

--- P6 Mesh Path ---
  Mesh Render:        16.765 ms  ( 11.0%)
  Mesh Extract(once): 4445.8 ms
  Chunks Total:          260
  Chunks Visible:        253  ( 97.5%)
  Tris Total:          96084
  Tris Drawn:          93682

--- Frame Stage Breakdown (avg over 40 frames, 100.0% = of frame) ---
  Scene Update:        0.008 ms
  RebuildAccel:       14.941 ms  [1 frames]
  March Fallback:      0.814 ms
  Canvas Render:       0.000 ms
  Mesh Cull/Raster:    0.059 ms  (  0.0%)
  Mesh Upload:        11.315 ms  (  7.4%)  [260 uploads]
  Mesh Draw:          12.154 ms  (  8.0%)
  Mesh Readback:       4.495 ms  (  3.0%)  [39 sync]
  Compositing:         0.746 ms  (  0.5%)
  GDI Paint:           0.000 ms  (  0.0%)
  Present Upload:      1.334 ms  (  0.9%)
  Present Draw/Swap:   4.310 ms  (  2.8%)
  Other (overhead):  102.138 ms
  Max frame:        5576.205 ms   max mesh render:  457.189 ms   max backend:   40.171 ms
  Extraction:       4445.8 ms over 1 frame(s)
  Steady-state mesh frame (no extract/upload):   11.796 ms  = 84.8 FPS
  Rebuild frames: 1 | GPU mesh uploads: 260 | glReadPixels syncs: 39 | mesh-active frames: 39/40
=============================================


========== xfawaPL Profiler Report ==========
Frames: 40

--- Timing (ms/frame avg) ---
  Frame Total:       152.314 ms  (   6.6 FPS)
  CPU Render:          0.000 ms  (  0.0%)
    Frustum Cull:      0.000 ms  (-nan(ind)%)
    SDF Build:         0.000 ms  (-nan(ind)%)
    Tile Render:       0.000 ms  (-nan(ind)%)
  Compositing:         0.746 ms  (  0.5%)
  GDI Paint:           0.000 ms  (  0.0%)
  Backend (GL):        5.653 ms  (  3.7%)

--- Ray March Stats (per frame avg) ---
  Total Rays:              0
  Total Hits:              0  (-nan(ind)%)
  Total Steps:             0
  Max Steps:               0
  Avg Steps/Ray:    -nan(ind)
  SDF Calls:               0  (-nan(ind) per ray)
  Normal SDFs:             0  (-nan(ind) per hit)
  Closest Searches:        0

--- Frustum Culling ---
  Objects Total:           0
  Objects Visible:         0  (-nan(ind)%)

--- Frame Stage Breakdown (avg over 40 frames, 100.0% = of frame) ---
  Scene Update:        0.008 ms
  RebuildAccel:       14.941 ms  [1 frames]
  March Fallback:      0.814 ms
  Canvas Render:       0.000 ms
  Mesh Cull/Raster:    0.059 ms  (  0.0%)
  Mesh Upload:        11.315 ms  (  7.4%)  [260 uploads]
  Mesh Draw:          12.154 ms  (  8.0%)
  Mesh Readback:       4.495 ms  (  3.0%)  [39 sync]
  Compositing:         0.746 ms  (  0.5%)
  GDI Paint:           0.000 ms  (  0.0%)
  Present Upload:      1.334 ms  (  0.9%)
  Present Draw/Swap:   4.310 ms  (  2.8%)
  Other (overhead):  102.138 ms
  Max frame:        5576.205 ms   max mesh render:  457.189 ms   max backend:   40.171 ms
  Extraction:       4445.8 ms over 1 frame(s)
  Steady-state mesh frame (no extract/upload):   11.796 ms  = 84.8 FPS
  Rebuild frames: 1 | GPU mesh uploads: 260 | glReadPixels syncs: 39 | mesh-active frames: 39/40
=============================================

[Bench] captured 40 frames, exiting.


====================================================================================================
[9] TEST SCRIPT: test_results/run_ab_bench.ps1
====================================================================================================

# A/B bench: overlap (default) vs sync (XFAWA_MESH_SYNC=1) on the 5 scenes.
# Usage: pwsh test_results\run_ab_bench.ps1
$ErrorActionPreference = "Continue"
$root = "C:\Users\Administrator\Desktop\xfawaPL"
$outfile = Join-Path $root "test_results\_ab_out.txt"

$scenes = @(
    @{ Name = "cube_gallery"; Exe = "cube_gallery.exe" },
    @{ Name = "mc_p6";        Exe = "mc_p6.exe" },
    @{ Name = "stress_4096";  Exe = "stress_4096.exe" },
    @{ Name = "stress_128";   Exe = "stress_128.exe" },
    @{ Name = "stress_65536"; Exe = "stress_65536.exe" }
)
$modes = @(
    @{ Name = "overlap"; Sync = $false },
    @{ Name = "sync";    Sync = $true }
)
$passes = 2
$frames = 40

function Get-Steady([string]$exe, [bool]$sync) {
    $env:XFAWA_MESH = "1"
    $env:XFAWA_PROFILE_FRAME = "1"
    $env:XFAWA_BENCH_FRAMES = "$frames"
    $env:XFAWA_NO_VSYNC = "1"
    if ($sync) { $env:XFAWA_MESH_SYNC = "1" } else { Remove-Item Env:XFAWA_MESH_SYNC -ErrorAction SilentlyContinue }
    Remove-Item Env:XFAWA_MESH_SELFTEST -ErrorAction SilentlyContinue
    $stdout = Join-Path $root "_ab_out.txt"
    $stderr = Join-Path $root "_ab_err.txt"
    Remove-Item $stdout,$stderr -ErrorAction SilentlyContinue
    Start-Process -FilePath (Join-Path $root $exe) -WorkingDirectory $root -Wait -PassThru -RedirectStandardOutput $stdout -RedirectStandardError $stderr | Out-Null
    if (-not (Test-Path $stdout)) { return $null }
    $txt = Get-Content $stdout -Raw
    if ($txt -match 'Steady-state mesh frame.*?([0-9.]+) ms\s*=\s*([0-9.]+) FPS') {
        $ms = [double]$Matches[1]
        $fps = [double]$Matches[2]
        # last steady line is what we want; regex takes last match by default? take last occurrence
        $m = [regex]::Matches($txt, 'Steady-state mesh frame.*?([0-9.]+) ms\s*=\s*([0-9.]+) FPS')
        if ($m.Count -gt 0) {
            $last = $m[$m.Count - 1]
            $ms = [double]$last.Groups[1].Value
            $fps = [double]$last.Groups[2].Value
        }
        return [PSCustomObject]@{ Ms = $ms; Fps = $fps }
    }
    return $null
}

$results = @()
foreach ($scene in $scenes) {
    foreach ($mode in $modes) {
        for ($i = 1; $i -le $passes; $i++) {
            Get-Process -Name 'cube_gallery','mc_p6','stress_4096','stress_128','stress_65536' -ErrorAction SilentlyContinue | ForEach-Object { Stop-Process -Id $_.Id -Force }
            Start-Sleep -Milliseconds 800
            $r = Get-Steady $scene.Exe $mode.Sync
            if ($r) {
                $results += [PSCustomObject]@{
                    Scene = $scene.Name
                    Mode  = $mode.Name
                    Pass  = $i
                    Ms    = $r.Ms
                    Fps   = $r.Fps
                }
                Write-Host ("{0,-12} {1,-8} pass{2}  {3,7:F3} ms  {4,6:F1} FPS" -f $scene.Name, $mode.Name, $i, $r.Ms, $r.Fps)
            } else {
                Write-Host ("{0,-12} {1,-8} pass{2}  NO DATA" -f $scene.Name, $mode.Name, $i)
            }
        }
    }
}

Write-Host ""
Write-Host "=== Summary (min per mode) ==="
foreach ($scene in $scenes) {
    $lbl = [PSCustomObject]@{}
    foreach ($mode in $modes) {
        $rows = $results | Where-Object { $_.Scene -eq $scene.Name -and $_.Mode -eq $mode.Name }
        if ($rows) {
            $minMs = ($rows | Measure-Object -Property Ms -Minimum).Minimum
            $avgMs = ($rows | Measure-Object -Property Ms -Average).Average
            $minRow = $rows | Where-Object { $_.Ms -eq $minMs } | Select-Object -First 1
            Write-Host ("{0,-12} {1,-8} min {2,7:F3} ms = {3,6:F1} FPS   avg {4,7:F3} ms" -f $scene.Name, $mode.Name, $minMs, $minRow.Fps, $avgMs)
        }
    }
}


====================================================================================================
[10] LOG: optimization_log_2026-08-09.md  (方案7 Pipeline Overlap 记录)
====================================================================================================

# 渲染器性能优化记录 (2026-08-09)

本轮针对通用渲染管线（非 Minecraft/voxel 专项）实施 6 项优化（方案1/2 为 OpenGL 后端局部优化；方案3-6 覆盖 march 线程池、场景常数缓存、去重容器、GL 上下文跟踪、整数缩放表），均保持 Xraphics API 与渲染架构不变。

---

## 方案1：GL 读回优化

### 改动位置
- `src/runtime/xraphics/renderer/opengl/OpenGLBackend.cpp`（`DrawMeshesInternal`，读回段）
- `src/runtime/xraphics/renderer/opengl/OpenGLBackend.h`（新增成员）

### 改动内容
| 项 | 优化前 | 优化后 |
|----|--------|--------|
| 读回临时缓冲 | 每帧 `std::vector<uint8_t> tmp`（堆分配） | 持久成员 `readback_`，按需扩容 |
| 像素格式转换 | `glReadPixels(GL_RGBA)` + 每像素 4 移位 + 4 OR 标量重排 | `glReadPixels(GL_BGRA_EXT)`，B,G,R,A 字节序即 `0xAARRGGBB` 小端布局，整行 `memcpy` |
| 管线同步 | 读回后多余 `glFlush()` | 删除（读回本身已同步） |

### 每帧收益
- 消除 1 次堆分配（w×h×4 字节）
- 消除逐像素字节重排循环（原 43,200 像素/帧 @240×180）
- 消除 1 次冗余 GL flush 调用

### 风险
- 依赖 `GL_BGRA_EXT`；该扩展已在 `Present()` 的 `glTexSubImage2D` 使用，驱动已证实支持。

---

## 方案2：draw call 内状态提升

### 改动位置
- `src/runtime/xraphics/renderer/opengl/OpenGLBackend.cpp`（`DrawMeshesInternal`，mesh 循环）

### 改动内容
| 项 | 优化前 | 优化后 |
|----|--------|--------|
| client-state 开关 | 每 mesh `glEnableClientState×2` + `glDisableClientState×2` | 提升到循环外一次 |
| 顶点/法线指针 | 每 mesh `glVertexPointer` + `glNormalPointer` | 保留每 mesh 设置（见下方坑说明） |
| 每 mesh GL 调用数 | 9 个 | 5 个（bind VBO + bind IBO + 2 指针 + draw） |

新增编译期布局保护：
```cpp
static_assert(offsetof(MeshRasterVertex, px) == 0, "vertex layout changed");
static_assert(offsetof(MeshRasterVertex, nx) == 3 * sizeof(float), "normal layout changed");
```

### 实施中发现的坑（重要）
1. 首次尝试把指针也提到循环外 → 崩溃（`0xC000041D`）：未绑定 VBO 时 `glVertexPointer` 被注册为 client pointer，`glDrawElements` 读到错误地址。
2. 修正为「在首个绑定 buffer 时设置指针一次、后续 mesh 复用」→ 像素回归（`meshLit=418` vs 基线 `4308`）：此 GL 实现在指针设置时刻读取顶点数据，跨 VBO 复用指针不可行。
3. 最终方案：仅提升 enable/disable，指针每 mesh 在各自 VBO 绑定后设置 → 输出逐位一致。

---

## 回归验证（stress_4096 同步 selftest）

命令等价：`XFAWA_MESH=1 XFAWA_MESH_SELFTEST=1 XFAWA_BENCH_FRAMES=3`，场景 `test_results/stress_4096.xf`。

| 指标 | 基线（改动前） | 方案1 后 | 方案2 后（最终） |
|------|--------------|----------|------------------|
| 提取 | 18 chunks, 5984 tris, 834.6 ms | 18 chunks, 5984 tris | 18 chunks, 5984 tris, ~1670 ms* |
| meshLit | 4308 | 4308 | 4308 |
| silhouetteDiff | 4308/36480 (11.81%) | 4308/36480 (11.81%) | 4308/36480 (11.81%) |
| selftest 结论 | FAIL（基准已知 march 参考伪影） | FAIL（同基线） | FAIL（同基线） |

> *Debug 构建下提取耗时波动（单线程 vs 线程池、负载），非本优化相关；提取路径未改动。

**结论**：两项优化输出逐位一致，无渲染回归；仅 backend 侧调用/分配/同步开销下降。

---

## 方案3：march 路径线程池化 + 场景常数缓存

### 改动位置
- `src/runtime/xfawa_winrt.cpp`（`renderMultiPrimitiveFrame`、`multiPrimitiveTileWorker` 之后的线程池 + 常数缓存实现）

### 改动内容
| 项 | 优化前 | 优化后 |
|----|--------|--------|
| march 并行 | 每帧 `std::thread::hardware_concurrency()` 个临时 `std::thread` 创建 + join | 一次性常驻 worker 池（`marchPoolWorker` + `marchPoolDispatch`），帧间复用，`atexit` join |
| 场景常数 | 每帧对每个对象重算 `cosRot/sinRot/invSx/invSy/invSz/scaleMin/boundRadius` | `g_constCacheSdf` 按对象列表字节内容（`memcmp`）缓存；场景未变直接拷贝，公式与顺序不变 → 逐位一致 |
| 帧内 culling | 构建时内联做 | 仍每帧做（相机相关），仅常数复用 |

### 关键实现细节
- 池 worker 用 `g_marchWorkerDone` 位表防同一 job 重复领取；`g_marchJob==nullptr` 表示本帧 job 结束，帧内 `mArgs/threadProfs` 局部缓冲安全。
- 缓存键是 `XRSceneObject`（POD）数组的原始字节，仅完全相同的场景命中 → 输出逐位一致；场景变化时 `rebuildSdfObjCache` 重算。
- 命中路径实测：帧1（建池+建缓存）62ms → 帧3（命中）63ms（64 对象小场景）；重建帧 223ms。

### 风险
- 池只在 march 路径（`xr_cpu_render_frame` → `renderMultiPrimitiveFrame`）激活；OpenCL 激活时该路径不运行（本机验证见下）。
- 线程同步面：job 状态、done 位表均在 `g_marchPoolMutex` 下读写。

### 验证（`test_results/fan3_cpu_pool_test.cpp`，新增回归装置）
- ASan 构建 + 链接 `xraphics.lib` 双跑：`identicalReuse=1 rebuildConsistent=1 nonzero=1`，`FAN3_CPU_POOL_TEST PASS`，退出码 0（atexit join 干净）。
- 缓存命中帧与首帧 checksum 完全一致（`E437AC35E070DEF5`）；改对象后重建（`9017089771E4CAB5`）且下一帧稳定复现。
- 无堆越界 / use-after-return（ASan 0 报错）。

---

## 方案4：dedup `std::map` → `std::unordered_map`

### 改动位置
- `src/runtime/xraphics/surface/SurfaceExtractor.h`（`VertexKeyHash` + `dedup()`）

### 改动内容
| 项 | 优化前 | 优化后 |
|----|--------|--------|
| 顶点去重容器 | `std::map<std::array<int64_t,3>, uint32_t>` | `std::unordered_map<..., VertexKeyHash>` + `reserve` |
| 语义 | 仅 `find`/`insert`，从不迭代 | 输出逐位一致（键为位级 float key，唯一） |

新增 `VertexKeyHash`（splitmix64 混合 3×int64），并把 `#include <map>` 换为 `<unordered_map>`。

### 验证
- 提取输出逐位一致：`18 chunks, 5984 tris`（与基线相同），`meshLit=4308`。

---

## 方案5：`wglMakeCurrent` 上下文跟踪跳过

### 改动位置
- `src/runtime/xraphics/renderer/opengl/OpenGLBackend.h`（新增 `curDC_`/`curRC_` + `MakeCurrentIfNeeded()`）
- `src/runtime/xraphics/renderer/opengl/OpenGLBackend.cpp`（`Init`/`DrawMeshesInternal`/`Present`/`Shutdown`）

### 改动内容
- `MakeCurrentIfNeeded()`：若上次 make 的 DC/RC 与目标一致则跳过 `wglMakeCurrent`（每帧 2-3 次 GL 调用变成 0）。
- `Shutdown` 先清缓存再 `wglDeleteContext`；单渲染线程假设已验证无外部 context 切换（`xr_gl_backend.cpp` 是独立陈旧后端，无调用者，不参与链接）。

### 验证
- 回归 selftest `meshLit=4308`（与基线一致），GL 渲染逐位一致。

---

## 方案6：缩放双循环整数增量替换浮点乘

### 改动位置
- `src/runtime/xfawa_winrt.cpp`（`ScaleMap` + `getScaleMap`；`meshPathBlitToDIB` 与 `renderMultiPrimitiveFrame` 放大循环）

### 改动内容
- 新增 `struct ScaleMap` + `static g_scaleX/g_scaleY`，按 (dst,src) 一次性建立整数查表，复用与原实现完全相同的浮点映射 `(int)(i * scale)` 及钳位 `if (v >= src) v = src - 1;`。
- 两条放大循环（mesh blit 与 march upscale）内层浮点乘/钳位改为查表。

### 验证
- 网格路径：`silhouetteDiff=4308/36480 (11.81%)`（与基线逐位一致）。
- march 路径：池测试 checksum 确定性复现（见方案3）。

---

## 回归验证（stress_4096 同步 selftest）

命令等价：`XFAWA_MESH=1 XFAWA_MESH_SELFTEST=1 XFAWA_BENCH_FRAMES=3`，场景 `test_results/stress_4096.xf`。

| 指标 | 基线（方案1/2 后） | 方案3-6 后 |
|------|--------------|-----------|
| 提取 | 18 chunks, 5984 tris | 18 chunks, 5984 tris（~766-866 ms） |
| meshLit | 4308 | 4308 |
| silhouetteDiff | 4308/36480 (11.81%) | 4308/36480 (11.81%) |
| selftest 结论 | FAIL（基线已知 march 参考伪影） | FAIL（同基线） |

> 注意：selftest 模式下帧含完整 march 参考比对（~8.4s/帧），`PostQuitMessage` 后消息循环不会自行退出（`WM_QUIT` 未被 `xr_poll_events` 终止，属既有行为，非本优化引入）；关闭 selftest 的 bench 运行 `XFAWA_MESH=1 XFAWA_BENCH_FRAMES=3` 正常退出码 0。

**结论**：方案3-6 全部落地，输出与基线逐位一致，无渲染回归；march 路径线程池 + 常数缓存经独立回归装置验证。

---

## 方案7：渲染-呈现重叠（Pipeline Overlap / render-ahead）

针对 `PROFILING_REPORT_2026-08-10.md` §9 建议 5（普通场景渲染端每帧成本）实施：PBO 异步读回 + 延迟 present，使当帧 GPU draw/readback 与上一帧 present 在 GPU 管线中重叠。**不并行做其他优化**；不触碰提取/SDF/去重/chunk 路径。

### 改动位置
- `src/runtime/xfawa_winrt.cpp`：
  - `g_meshPresentPending`（1115 附近）+ `meshPathOverlapEnabled()`（1124）：读 `XFAWA_MESH_SYNC`；默认未设 = 重叠开启（生产行为），设 `XFAWA_MESH_SYNC=1` = 强制旧同步路径（同二进制 A/B 门）。
  - 帧开始延迟 present（1500-1509）：`if (g_meshPresentPending && dibBits) { SetPixelSource; Present; }`。
  - 帧末 present 块（1688-1693）：重叠模式下置 `g_meshPresentPending = true`（present 推迟到下一帧开头），否则照旧 present。
  - `meshPathRenderFrame`（2317）：`g_glBackend.SetAsyncReadback(meshPathOverlapEnabled() && !g_meshSelfTest)`。
- `src/runtime/xraphics/renderer/opengl/OpenGLBackend.cpp/.h`（**未改**，复用既有 PBO 基础设施）：旋转双 PBO `pbo_[0..1]` + `pboPrimed_/pboCur_`；`GetMeshPixels` 异步路径含与同步路径完全相同的行翻转。

### 原理
1. `glReadPixels` 写入 PBO（异步，不阻塞 CPU）；`GetMeshPixels` 在第 N+1 帧映射第 N 帧的 PBO → 当帧读回从不对齐等待（仅首帧同步 prime 1 次）。异步路径行翻转逐字节与同步一致。
2. 帧末 present（纹理上传 + 全屏四边形 + SwapBuffers）推迟到下一帧开头 → 上一帧 present 与当帧 draw/readback 在 GPU 侧重叠（render-ahead）。

### 每帧收益
| 分项（cube_gallery 最终块） | 同步 | 重叠 |
|------|------|------|
| Mesh Draw | 0.44 ms | 0.31 ms |
| Mesh Readback（CPU 侧） | 3.13 ms（同步读回 GPU 停顿，19.6%） | 0.055 ms（仅 PBO 发出） |
| GDI Paint | 3.71 ms | 0.21 ms |
| Present Draw/Swap | 3.32 ms | 7.74 ms（SwapBuffers 成为唯一主导项） |
| Steady-state 帧 | 7.49 ms | 5.28 ms |

### 实测（严格同机顺序 A/B，同二进制切换 `XFAWA_MESH_SYNC`）
环境：`XFAWA_MESH=1 XFAWA_PROFILE_FRAME=1 XFAWA_BENCH_FRAMES=40 XFAWA_NO_VSYNC=1`，每场景每模式 2 次取 min/avg。

| 场景 | tris | overlap min (avg) ms | sync min (avg) ms | 提升 (min) |
|------|------|------|------|------|
| cube_gallery | 610 | 5.369 (5.394) | 6.544 (6.640) | 18.0% |
| mc_p6 | 3352 | 6.428 (6.508) | 9.065 (9.090) | 29.1% |
| stress_4096 | 5984 | 5.342 (5.479) | 7.733 (8.524) | 30.9% |
| stress_128 | 68656 drawn | 7.596 (7.755) | 8.223 (8.533) | 7.6% |
| stress_65536 | 93682 | 7.074 (8.476) | 9.300 (9.727) | 23.9% |

全部 5 场景 × 2 模式 × 2 次 = 20 次运行中，重叠均快于同步。剩余成本以 SwapBuffers 呈现序列化为主。

### 风险 / 局限
- **vsync 关不掉**：本机 `swapInterval(0)=1`（微软基本显示适配器/虚拟化桌面），帧时间含每帧 2 次 GL swap 的串行化下限；绝对帧时间偏保守，但为严格同机顺序 A/B，方向与量级可信。
- 显示内容滞后 1 帧（首帧复制一次）——render-ahead 固有语义；静态评测场景无观感差异。
- 报告中的 "glReadPixels syncs" 计数 = 发出的读回调用总数（含 PBO 路径），非 CPU 停顿次数；CPU 停顿以 Mesh Readback 分项（0.055ms）为准。

### 回归验证（同步 selftest 强制，`XFAWA_MESH_SELFTEST=1`）
| 指标 | 基线 | 方案7 后 |
|------|------|---------|
| 提取（stress_4096） | 18 chunks, 5984 tris | 18 chunks, 5984 tris |
| meshLit | 4308 | 4308 |
| silhouetteDiff | 4308/36480 (11.81%) | 4308/36480 (11.81%) |

提取路径零改动；异步路径每逻辑帧像素与同步路径逐位一致（同一 GL 光栅 + 同一 PBO 数据 + 同一翻转）。

---

## 后续候选（未实施）

| 方案 | 说明 | 风险 |
|------|------|------|
| 8 | mesh 主路径同样线程池化（复用 方案3 池模式，`meshPathExtractWorker` 之外的绘制阶段） | 中 |


====================================================================================================
[11] LOG: optimization_log_2026-08-11.md  (方案8 Color Baking 记录)
====================================================================================================

# 渲染器优化记录 (2026-08-11)

本轮实施 mesh 路径逐顶点颜色烘焙（方案8）：把场景对象颜色烘焙进提取顶点，使 GL 网格路径按对象着色，替代硬编码白色。API 与渲染架构不变，提取结果与 selftest 掩码基线逐位保持。

---

## 方案8：mesh 路径逐顶点颜色烘焙（per-vertex color）

### 目标
把场景对象颜色（`SDFPrimitive.color`，如 stress_4096 的 #7A7A7A/#8B0000/#006400/#1E3A8A/#B8860B/#4B0082）烘焙进 mesh 提取的每个顶点，让 GL 网格路径按对象着色，替代原来硬编码的 `0xFFFFFFFF` 白色。

### 改动
- `SDFScene.h`：新增 `SDFLocalField::ColorAt(Vec3 p)` —— 与 march 参考同规则："closest object wins"（取最小精确 SDF 距离的对象颜色，bound-radius 预筛安全：表面点到任何更远中心的距离仍 > 0，不可能胜出）；近黑（R/G/B < 13）钳到 0.7 灰 `0xB2B2B2`（与 march 同钳制）；返回 `0xFF000000 | (c & 0x00FFFFFF)`。
- `SurfaceExtractor.h`：`cellVertexCompute` 增加 `uint32_t& vcolor` 输出参数（两处调用点），顶点 push 由 `0xFFFFFFFFu` 改为 `vcolor`（梯度计算后 `g.f ? g.f->ColorAt({vx,vy,vz}) : 0xFFFFFFFFu`）。
- `OpenGLBackend.cpp`：`glEnableClientState(GL_COLOR_ARRAY)` / `glDisableClientState(GL_COLOR_ARRAY)`；每 mesh `glColorPointer(3, GL_UNSIGNED_BYTE, ...)`。注意：本机 GDI/软件 GL 1.1 的 `glColorPointer` 拒绝 `GL_BGRA_EXT` 类型（无效枚举 → 整次 draw 静默失败，meshLit 全黑 0），改用 core 的 `GL_UNSIGNED_BYTE`。由于 `MeshRasterVertex.color` 存 0xAARRGGBB（小端内存序 B,G,R,A），在 VBO 上传时对低 3 字节做一次 R↔B 交换（每 chunk 仅一次，稳态帧零成本），使 `glColorPointer` 读到正确 RGB。

### 回归验证（stress_4096 同步 selftest）
| 指标 | 基线 | 方案8 后 |
|------|------|---------|
| 提取 | 18 chunks, 5984 tris | 18 chunks, 5984 tris |
| meshLit | 4308 | 4308 |
| silhouetteDiff | 4308/36480 (11.81%) | 4308/36480 (11.81%) |

颜色抽查（cube_gallery，临时代码按像素直方图验证，已移除）：绿方块 #3D3、红方块 #D33、蓝 #36C、地板 #345（=#334455）、白/灯 #FFF —— R/B 未颠倒，与场景定义一致。

### 性能（含颜色后 A/B，min ms）
| 场景 | overlap | sync | 胜 |
|------|---------|------|----|
| cube_gallery | 4.504 | 6.335 | overlap |
| mc_p6 | 6.088 | 7.622 | overlap |
| stress_4096 | 5.887 | 8.572 | overlap |
| stress_128 | 10.907 | 8.981 | sync（该场景波动大） |
| stress_65536 | 8.647 | 8.760 | overlap |

颜色只在提取期（逐顶点一次 `ColorAt`）与首帧上传（一次字节交换）发生，稳态帧路径零成本，meshFrame 未回退。


// XrPlatformX11.cpp — X11+GLX implementation of the XrPlatform abstraction.
// Compiled only on Linux. Bridges the platform-independent runtime core to:
//   * xr_window_x11   (X11 window + event pump)
//   * XrGLSurfaceX11  (GLX context + present pipeline)

#include "XrPlatform.h"

#ifdef __linux__

#include "../window/xr_window_x11.h"
#include "../renderer/opengl/XrGLSurfaceX11.h"
#include "../renderer/XrPlatformX11.h"

#include <X11/keysym.h>

#include <ctime>
#include <new>
#include <cstring>

namespace xgraphics {

namespace {

// X11 keysym -> platform-neutral VK code (Win32 VK scheme, matching xr_input).
int keysymToVk(unsigned long keysym) {
    switch (keysym) {
        case XK_w: case XK_W: return 0x57;
        case XK_a: case XK_A: return 0x41;
        case XK_s: case XK_S: return 0x53;
        case XK_d: case XK_D: return 0x44;
        case XK_space:        return 0x20;
        case XK_Shift_L: case XK_Shift_R:     return 0x10;
        case XK_Control_L: case XK_Control_R: return 0x11;
        case XK_Escape:       return 0x1B;
        case XK_Return:       return 0x0D;
        case XK_BackSpace:    return 0x08;
        case XK_Tab:          return 0x09;
        case XK_Up:           return 0x26;
        case XK_Down:         return 0x28;
        case XK_Left:         return 0x25;
        case XK_Right:        return 0x27;
        default: return 0;
    }
}

} // anonymous namespace

// X11 platform implementation. External linkage so the factory below (and
// only the factory) can construct it; everything else goes through the
// XrPlatform interface.
class XrPlatformX11 final : public XrPlatform {
public:
    XrPlatformX11() { instance_ = this; }
    ~XrPlatformX11() override {
        if (instance_ == this) instance_ = nullptr;
        destroy();
    }

    // Singleton access for the C-function-pointer trampolines (one window per
    // process, so a single instance is the correct model — matching the Win32
    // runtime's single-window assumption).
    static XrPlatformX11* Get() { return instance_; }

    // ---- Window lifecycle ----
    bool createWindow(int width, int height, const char* title) override {
        int winW = width, winH = height;
        Window win = xrWindowX11Create(width, height, title, false, &winW, &winH);
        width_ = winW;
        height_ = winH;
        if (win == None) {
            headless_ = xrWindowX11HeadlessActive();
            return headless_; // headless fallback counts as success
        }
        window_ = win;

        // Create the GLX surface against this window.
        gl_.InitContext(XrWrapWindowHandle(win));
        return true;
    }

    void showWindow() override { xrWindowX11Show(); }

    void destroyWindow() override {
        gl_.ShutdownContext();
        xrWindowX11Shutdown();
        window_ = None;
    }

    bool shouldClose() const override { return xrWindowX11ShouldClose() == 0; }
    void requestClose() override { g_shouldCloseX11 = true; }
    void invalidate() override { xrWindowX11Invalidate(); }
    int windowWidth() const override { return width_; }
    int windowHeight() const override { return height_; }
    bool headless() const override { return xrWindowX11HeadlessActive(); }

    // ---- Events ----
    void setEvents(const Events& ev) override {
        events_ = ev;

        // Bridge std::function callbacks to the C function pointers that
        // xr_window_x11 understands. Static trampolines forward to the
        // singleton instance's stored callbacks.
        XrX11EventCallbacks cbs;
        cbs.onExpose = &onExposeTrampoline;
        cbs.onKeyPress = &onKeyPressTrampoline;
        cbs.onKeyRelease = &onKeyReleaseTrampoline;
        cbs.onMouseButton = &onMouseButtonTrampoline;
        cbs.onMouseMove = &onMouseMoveTrampoline;
        cbs.onCloseRequest = &onCloseTrampoline;
        xrWindowX11SetCallbacks(cbs);
    }

    bool pollEvents() override { return xrWindowX11PollEvents() != 0; }

    // ---- GL context ----
    bool createGLContext() override {
        if (window_ == None) return false;
        // InitContext was already called in createWindow (GLX needs the window
        // first). Report whether it actually produced a context.
        return gl_.ContextReady();
    }
    void makeGLCurrent() override { gl_.MakeCurrentIfNeeded(); }
    void destroyGLContext() override { gl_.ShutdownContext(); }
    bool hasGLContext() const override { return gl_.ContextReady(); }
    void setSwapInterval(int interval) override { (void)interval; gl_.SetupSwapInterval(); }

    // ---- Present ----
    void present(const uint32_t* pixels, int srcW, int srcH,
                 int destX, int destY, int destW, int destH) override {
        if (window_ == None) return; // headless: nothing to present
        if (!gl_.ContextReady()) {
            // No GL: fall back to invalidating the window (X11 will deliver
            // an expose; a software blit path can be added later).
            xrWindowX11Invalidate();
            return;
        }
        gl_.MakeCurrentIfNeeded();
        gl_.SetPixelSource(pixels, srcW, srcH);
        gl_.PresentFrame(destX, destY, destW, destH, nullptr, nullptr);
    }

    // ---- Timing ----
    double timeMs() override {
        // Monotonic high-resolution clock (clock_gettime CLOCK_MONOTONIC).
        timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
    }

    // ---- Identity ----
    const char* platformName() const override {
        return gl_.ContextReady() ? "X11+GLX" : "X11 (no GL)";
    }

    // Expose the GL surface for advanced use (renderer backends).
    XrGLSurfaceX11& glSurface() { return gl_; }

private:
    static void onExposeTrampoline(int x, int y, int w, int h) {
        if (instance_ && instance_->events_.expose) instance_->events_.expose(x, y, w, h);
    }
    static void onKeyPressTrampoline(unsigned long keysym) {
        if (!instance_) return;
        int vk = keysymToVk(keysym);
        if (vk && instance_->events_.key) instance_->events_.key(vk, true);
        // Text input: printable ASCII via keysym range.
        if (keysym >= 0x20 && keysym <= 0x7E && instance_->events_.character) {
            instance_->events_.character(static_cast<char>(keysym));
        }
    }
    static void onKeyReleaseTrampoline(unsigned long keysym) {
        if (!instance_) return;
        int vk = keysymToVk(keysym);
        if (vk && instance_->events_.key) instance_->events_.key(vk, false);
    }
    static void onMouseButtonTrampoline(int button, bool pressed) {
        if (instance_ && instance_->events_.mouseButton) {
            instance_->events_.mouseButton(button - 1, pressed); // X11 1-3 → 0-2
        }
    }
    static void onMouseMoveTrampoline(int x, int y) {
        if (instance_ && instance_->events_.mouseMove) instance_->events_.mouseMove(x, y);
    }
    static void onCloseTrampoline() {
        if (instance_ && instance_->events_.close) instance_->events_.close();
    }

    void destroy() {
        if (window_ != None || headless_) {
            destroyWindow();
        }
    }

    static XrPlatformX11* instance_;

    Window window_ = None;
    bool headless_ = false;
    int width_ = 0, height_ = 0;
    XrGLSurfaceX11 gl_;
    Events events_;
};

XrPlatformX11* XrPlatformX11::instance_ = nullptr;

// Factory: Linux implementation of xrPlatformCreate().
// The constructor registers itself as the singleton for event trampolines.
XrPlatform* xrPlatformCreate() {
    return new (std::nothrow) XrPlatformX11();
}

} // namespace xgraphics

#endif // __linux__
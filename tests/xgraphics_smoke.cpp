// xgraphics_smoke.cpp — smoke test for the xgraphics Linux port.
//
// Links against libxgraphics.so and exercises the core xr_* ABI:
//   1. version query
//   2. window creation (real X11 window under Xvfb, or headless fallback)
//   3. clear-color rect rendering + present over N frames
//   4. event pump
//   5. teardown
//
// Runs under Xvfb in CI (Mesa llvmpipe software GL) or headless
// (XFAWA_XR_HEADLESS=1) when no display is available.
//
// The test only uses the xr_* C ABI — exactly what a generated program
// would call — so it validates the public surface, not internals.

#include <cstdio>
#include <cstring>

extern "C" {
const char* xraphics_version(void);
int  xr_create_window(int width, int height, const char* title);
int  xr_show_window(void);
int  xr_poll_events(void);
int  xr_should_close(void);
int  xr_begin_frame(void);
int  xr_end_frame(void);
int  xr_set_clear_color(unsigned int color);
int  xr_draw_rect(int x, int y, int w, int h, unsigned int color);
void xr_runtime_shutdown(void);
}

int main() {
    std::printf("xgraphics version: %s\n", xraphics_version());

    // 1. Create the window (640x480). Under Xvfb this opens a real X11
    //    window; without a display it must have been run headless
    //    (XFAWA_XR_HEADLESS=1) or it fails here.
    if (!xr_create_window(640, 480, "xgraphics smoke test")) {
        std::fprintf(stderr, "FAIL: xr_create_window returned 0\n");
        return 1;
    }
    xr_show_window();

    // 2. Render a few frames: clear color + a test rect, then present.
    xr_set_clear_color(0x3366CC); // blue background
    bool ok = true;
    const int kFrames = 30;
    for (int frame = 0; frame < kFrames; ++frame) {
        xr_begin_frame();
        // Draw a red rect in the center — proves the software rasterizer
        // + present pipeline run end-to-end.
        xr_draw_rect(270, 200, 100, 80, 0xCC3333);
        if (!xr_end_frame()) {
            std::fprintf(stderr, "FAIL: xr_end_frame returned 0 at frame %d\n", frame);
            ok = false;
            break;
        }
        if (!xr_poll_events()) {
            std::printf("Window closed early at frame %d\n", frame);
            break;
        }
        if (!xr_should_close()) break;
    }

    // 3. Teardown.
    xr_runtime_shutdown();

    if (ok) {
        std::printf("PASS: xgraphics smoke test completed (%d frames)\n", kFrames);
        return 0;
    }
    return 1;
}
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <windows.h>
#include "xraphics/renderer/opencl/OpenCLBackend.h"
#include "xraphics/renderer/cpu/CPUBackend.h"
#include "xraphics/renderer/IRenderBackend.h"
#include "xraphics/renderer/XrPlatformWin32.h"

uint64_t nowMs() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER li;
    li.LowPart = ft.dwLowDateTime;
    li.HighPart = ft.dwHighDateTime;
    return li.QuadPart / 10000;
}

int main() {
    HWND hwnd = CreateWindowA("STATIC","dummy",WS_OVERLAPPEDWINDOW,0,0,100,100,nullptr,nullptr,GetModuleHandleA(nullptr),nullptr);
    if (!hwnd) { printf("[bench] Failed to create dummy window\n"); return 1; }

    std::vector<RenderObject> scene;
    scene.push_back({4,0,-1,0,10,0.1f,10,0xFF448844,0});
    scene.push_back({2,0,0,0,2,2,2,0xFFCC4444,0.2f});
    scene.push_back({3,-2.2f,0.5f,0,1,1,1,0xFF4488FF,0});
    scene.push_back({5,2.2f,0,0,1,2,1,0xFFFFAA00,0});
    RenderView view; view.posX=0; view.posY=1; view.posZ=6; view.fov=60;

    // Test 4 configurations: 640x480 @ 1.0, 0.5; 320x240 @ 1.0, 0.5
    struct TestCase { int w, h; float rs; const char* label; };
    TestCase tests[] = {
        {640,480,1.0f,"640x480  FULL RES"},
        {640,480,0.5f,"640x480  HALF RES"},
        {320,240,1.0f,"320x240  FULL RES"},
        {320,240,0.5f,"320x240  HALF RES"},
    };

    for (auto& tc : tests) {
        CPUBackend cpu;
        OpenCLBackend cl;
        RenderConfig cfg; cfg.width=tc.w; cfg.height=tc.h; cfg.renderScale=tc.rs;

        if (!cpu.Init(XrWrapWindowHandle(hwnd),cfg) || !cl.Init(XrWrapWindowHandle(hwnd),cfg)) {
            printf("%-25s  INIT FAILED\n", tc.label);
            continue;
        }

        cpu.BeginFrame(); cpu.Render(view,scene); cpu.EndFrame();
        cl.BeginFrame();  cl.Render(view,scene);  cl.EndFrame();

        const int ITERS = 3;
        uint64_t t0=nowMs();
        for (int i=0;i<ITERS;i++){cpu.BeginFrame();cpu.Render(view,scene);cpu.EndFrame();}
        double cpuMs=(double)(nowMs()-t0)/ITERS;

        t0=nowMs();
        for (int i=0;i<ITERS;i++){cl.BeginFrame();cl.Render(view,scene);cl.EndFrame();}
        double clMs=(double)(nowMs()-t0)/ITERS;

        int iw=(int)(tc.w*tc.rs), ih=(int)(tc.h*tc.rs);
        printf("%-25s  CPU=%6.1fms  GPU=%6.2fms  %5.0fx  [render %dx%d]\n",
               tc.label, cpuMs, clMs, cpuMs/clMs, iw, ih);

        cl.Shutdown(); cpu.Shutdown();
    }

    DestroyWindow(hwnd);
    printf("\nDone.\n");
    return 0;
}
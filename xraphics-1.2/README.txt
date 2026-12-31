xraphics-1.2 - XFAWA 3D Graphics Rendering Backend
===================================================

What's New in 1.2
-----------------
  * Fixed camera "snap back" bug: x3d.camera is now created ONCE during window
    setup instead of inside the per-frame render loop. camera.move()/camera.look()
    deltas now persist across frames (WASD + mouse look work correctly).
  * Added 4 OpenCL scene benchmarks with profiler reports:
      examples/test_primitive_tower.xf  (8 objects, 7 SDF types)
      examples/test_morph.xf            (animated morph)
      examples/test_grid_world.xf       (12-object grid scene)
      examples/test_fsr_compare.xf      (FSR1 EASU+RCAS half-res compare)
  * All 8 OpenCL kernels validated against CPU reference (0 mismatches);
    sdRender within +/-5/ch FP tolerance (24/768 pixels).

Overview
--------
OpenCL-accelerated SDF ray marching renderer with FSR1 (EASU+RCAS) upscaling.
Output is composited via GDI + OpenGL display.

Directory Layout
----------------
  src/          - Renderer source files
    OpenCLBackend.cpp/.h   - OpenCL compute backend
    OpenGLBackend.cpp/.h   - OpenGL display backend
    CPUBackend.cpp/.h      - CPU reference backend
    xfawa_winrt.cpp        - Runtime: WM_PAINT, scene management, camera, compositing
    kernels/sd_sphere.cl   - OpenCL kernel source (combined into OpenCLBackend at build)
    math/, scene/          - Math (Vec3/Mat4/Frustum) and RenderScene headers
  include/      - Public headers
    IRenderBackend.h       - Abstract render backend interface
  lib/          - Static libraries
    xraphics.lib           - Compiled renderer library
  bin/          - Executables
    xfawac.exe             - XFAWA compiler (.xf -> .exe)
    internal/xraphics.lib  - Required next to the compiler to link windowed scenes
  bench/        - Benchmark
    test_opencl_standalone.exe/.cpp - OpenCL performance/validation test
  examples/     - Scene sources (.xf)
  test_results/scenes/ - Per-scene profiler reports

Build
-----
  CMake 3.15+, MSVC 2022, LLVM 19+, OpenCL SDK
  See CMakeLists.txt for details.

Usage
-----
  xfawac.exe <scene.xf> -o <output.exe> [-d]
  Compiles a windowed scene. Requires internal/xraphics.lib next to xfawac.exe
  (already provided under bin/).

  Sample scenes:
    free_roam_scene.xf        - WASD + mouse free roam (camera bug-fix demo)
    test_api_camera_loop.xf   - camera + keyboard/mouse + loop API
    test_primitive_tower.xf   - 8 objects / 7 SDF primitives
    test_morph.xf             - animated morph scene
    test_grid_world.xf        - 12-object grid world (heaviest scene)
    test_fsr_compare.xf       - FSR1 EASU+RCAS half-res upscaling

FSR1 Pipeline
-------------
  renderScale < 1.0:
    sd_render (internal res) -> sd_easu (full res) -> sd_rcas (sharpen)
    -> readback -> display

  renderScale = 1.0:
    sd_render (full res) -> readback -> display

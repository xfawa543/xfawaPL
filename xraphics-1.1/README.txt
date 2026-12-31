xraphics-1.1 — XFAWA 3D Graphics Rendering Backend
===================================================

Overview
--------
OpenCL-accelerated SDF ray marching renderer with FSR1 (EASU+RCAS) upscaling.
Output is composited via GDI + OpenGL display.

Directory Layout
----------------
  src/          — Renderer source files
    OpenCLBackend.cpp/.h  — OpenCL compute backend
    OpenGLBackend.cpp/.h  — OpenGL display backend
    CPUBackend.cpp/.h     — CPU reference backend
    xfawa_winrt.cpp       — Runtime: WM_PAINT, scene management, compositing
  include/      — Public headers
    IRenderBackend.h      — Abstract render backend interface
  lib/          — Static libraries
    xraphics.lib          — Compiled renderer library
  bin/          — Executables
    xfawac.exe            — XFAWA compiler (compiles .xf -> .exe)
  bench/        — Benchmark
    test_opencl_standalone.exe — OpenCL performance/validation test
    test_opencl_standalone.cpp — Benchmark source code

Build
-----
  CMake 3.15+, MSVC 2022, LLVM 19+, OpenCL SDK
  See CMakeLists.txt for details.

FSR1 Pipeline
-------------
  renderScale < 1.0:
    sd_render (internal res) -> sd_easu (full res) -> sd_rcas (sharpen)
    -> readback -> display

  renderScale = 1.0:
    sd_render (full res) -> readback -> display

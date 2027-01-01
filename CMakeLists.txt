cmake_minimum_required(VERSION 3.15)
project(xfawac C CXX)

include(CTest)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS /utf-8")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /Z7 /O2")
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} /SUBSYSTEM:CONSOLE /STACK:1048576")
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
endif()

# LLVM: Windows uses the pinned local "zero-dependency" build; Linux resolves
# the system LLVM via -DLLVM_DIR=/usr/lib/llvm-<ver>/lib/cmake/llvm (set in CI).
if(WIN32)
    set(LLVM_DIR "D:/llvm-zero-dependency/lib/cmake/llvm")
endif()

# On Linux, LLVM's CMake config may try to find LLD as a dependency, but we
# don't need it (Linux uses system cc for linking). Pre-set LLD_FOUND to skip
# the search entirely.
if(UNIX AND NOT WIN32)
    set(LLD_FOUND TRUE CACHE INTERNAL "LLD not needed on Linux")
endif()

find_package(LLVM REQUIRED CONFIG)

if(WIN32)
    find_package(LLD REQUIRED CONFIG HINTS "D:/llvm-zero-dependency/lib/cmake/lld")
    # lld is linked in-process on Windows (COFF); on Linux the generated
    # programs are linked with the system cc, so no lld is needed at all.
endif()

message(STATUS "Found LLVM ${LLVM_PACKAGE_VERSION}")

include_directories(
    ${CMAKE_SOURCE_DIR}/src/include
    ${LLVM_INCLUDE_DIRS}
)

separate_arguments(LLVM_DEFINITIONS_LIST NATIVE_COMMAND ${LLVM_DEFINITIONS})
add_definitions(${LLVM_DEFINITIONS_LIST})

llvm_map_components_to_libnames(llvm_libs support core X86Info X86AsmParser X86CodeGen Analysis Passes TransformUtils ScalarOpts option)

# lld ELF libraries for in-process linking (Linux + Windows)
# On Windows: lldCOFF (already linked separately)
# On Linux: lldELF (replaces external cc dependency)
if(UNIX AND NOT APPLE)
    # lld + its LLVM dependencies for in-process ELF linking
    find_library(LVD_ELF_LIB lldELF HINTS ${LLVM_LIBRARY_DIRS})
    find_library(LVD_COMMON_LIB lldCommon HINTS ${LLVM_LIBRARY_DIRS})
    find_library(LVD_OPTION_LIB LLVMOption HINTS ${LLVM_LIBRARY_DIRS})
    find_library(LVD_LTO_LIB LLVMLTO HINTS ${LLVM_LIBRARY_DIRS})
    find_library(LVD_PLUGINS_LIB LLVMPlugins HINTS ${LLVM_LIBRARY_DIRS})
    find_library(LVD_DTLTO_LIB LLVMDTLTO HINTS ${LLVM_LIBRARY_DIRS})
    find_library(LVD_MC_LIB LLVMMC HINTS ${LLVM_LIBRARY_DIRS})
    find_library(LVD_OBJ_LIB LLVMObject HINTS ${LLVM_LIBRARY_DIRS})
    find_library(LVD_BINARYFORMAT_LIB LLVMBinaryFormat HINTS ${LLVM_LIBRARY_DIRS})
    find_library(LVD_DEBUGINFO_DWARF_LIB LLVMDebugInfoDWARF HINTS ${LLVM_LIBRARY_DIRS})
    find_library(LVD_ASMPARSER_LIB LLVMAsmParser HINTS ${LLVM_LIBRARY_DIRS})
    find_library(LVD_BITREADER_LIB LLVMBitReader HINTS ${LLVM_LIBRARY_DIRS})
    find_library(LVD_BITWRITER_LIB LLVMBitWriter HINTS ${LLVM_LIBRARY_DIRS})
    find_library(LVD_LINKER_LIB LLVMLinker HINTS ${LLVM_LIBRARY_DIRS})
    find_library(LVD_IRREADER_LIB LLVMIRReader HINTS ${LLVM_LIBRARY_DIRS})
    find_library(LVD_TARGET_LIB LLVMTarget HINTS ${LLVM_LIBRARY_DIRS})
    find_library(LVD_TARGETPARSER_LIB LLVMTargetParser HINTS ${LLVM_LIBRARY_DIRS})
    find_library(LVD_REMARKS_LIB LLVMRemarks HINTS ${LLVM_LIBRARY_DIRS})
    find_library(LVD_EXTENSIONS_LIB LLVMExtensions HINTS ${LLVM_LIBRARY_DIRS})
    if(LVD_ELF_LIB AND LVD_COMMON_LIB)
        message(STATUS "Found lld ELF: ${LVD_ELF_LIB}")
        message(STATUS "Found lld Common: ${LVD_COMMON_LIB}")
    else()
        message(STATUS "lld ELF libraries NOT found — linking will use system cc")
    endif()
endif()

set(SOURCES
    src/main.cpp
    src/lexer/lexer.cpp
    src/parser/parser.cpp
    src/llvm/xfawa_llvm_codegen.cpp
    src/llvm/xfawa_codegen_expr.cpp
    src/llvm/xfawa_codegen_stmt.cpp
    src/llvm/xfawa_codegen_window.cpp
    src/llvm/xfawa_codegen_types.cpp
    src/config/config.cpp
    src/xfawa_types.cpp
    src/include/xfawa_xfw.cpp
    src/include/xfawa_transpiler.cpp
)

if(WIN32)
    list(APPEND SOURCES src/os/os_win32.cpp)
else()
    list(APPEND SOURCES src/os/os_posix.cpp)
endif()

if(WIN32)
    # xraphics -- window / UI / composition layer + rendering algorithm core.
    # Built twice from the same sources (Windows only; the Win32/GDI/wgl stack
    # has no Linux port yet, so Linux builds are console-only):
    #   xraphics_static STATIC -- static lib for direct C++ linking
    #   xraphics SHARED -- self-contained DLL (MSVC static CRT /MT is set
    #                      project-wide) that generated programs link against
    #                      through the xr_* C ABI (exports via xraphics.def).
    set(XR_GRAPHICS_SOURCES
        src/rendercore/runtime/xfawa_winrt.cpp
        src/rendercore/xr_camera.cpp
        src/rendercore/xr_diag_launch.cpp
        src/rendercore/input/xr_input.cpp
        src/rendercore/ui/xr_ui.cpp
        src/rendercore/ui/xr_ui_gdi.cpp
        src/rendercore/window/xr_window.cpp
        src/rendercore/renderer/opengl/OpenGLBackend.cpp
        src/rendercore/renderer/opengl/XrGLSurface.cpp
        src/rendercore/renderer/CPUBackend.cpp
        src/rendercore/xraphics_version.cpp
    )

    add_library(xraphics_static STATIC ${XR_GRAPHICS_SOURCES})
    add_library(xraphics SHARED ${XR_GRAPHICS_SOURCES} src/rendercore/xraphics.def)
    # A shared lib must resolve its own imports at DLL link time (a static lib
    # defers them to the final executable link).
    target_link_libraries(xraphics PRIVATE user32 gdi32 advapi32 opengl32 kernel32)

    foreach(xr_target xraphics_static xraphics)
        target_include_directories(${xr_target} PRIVATE
            ${CMAKE_SOURCE_DIR}/src/include

            ${CMAKE_SOURCE_DIR}/src
            ${CMAKE_SOURCE_DIR}/src/rendercore
        )
    endforeach()

    # Optional: OpenCL backend
    set(OPENCL_INCLUDE_DIR "D:/opencl/include")
    set(OPENCL_LIBRARY "D:/opencl/lib/OpenCL.lib")
    if(EXISTS "${OPENCL_INCLUDE_DIR}/CL/cl.h" AND EXISTS "${OPENCL_LIBRARY}")
        message(STATUS "OpenCL found: ${OPENCL_INCLUDE_DIR}")
        foreach(xr_target xraphics_static xraphics)
            target_compile_definitions(${xr_target} PRIVATE XR_HAS_OPENCL=1)
            target_sources(${xr_target} PRIVATE
                src/rendercore/renderer/opencl/OpenCLBackend.cpp
            )
            target_include_directories(${xr_target} PRIVATE ${OPENCL_INCLUDE_DIR})
        endforeach()
        # The DLL must load on machines without an OpenCL runtime: delay-load the
        # ICD loader and probe it at InitCL time (LoadLibrary guard -> CPU fallback).
        target_link_libraries(xraphics PRIVATE "${OPENCL_LIBRARY}" delayimp)
        set_property(TARGET xraphics PROPERTY LINK_FLAGS "/DELAYLOAD:OpenCL.dll")
    else()
        message(STATUS "OpenCL NOT found. CPU backend only.")
        foreach(xr_target xraphics_static xraphics)
            target_compile_definitions(${xr_target} PRIVATE XR_HAS_OPENCL=0)
        endforeach()
    endif()

    set_target_properties(xraphics_static PROPERTIES
        OUTPUT_NAME "xraphics_static"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/internal"
        ARCHIVE_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/Debug/internal"
        ARCHIVE_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/Release/internal"
        ARCHIVE_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}/RelWithDebInfo/internal"
        ARCHIVE_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}/MinSizeRel/internal"
    )
    set_target_properties(xraphics PROPERTIES
        OUTPUT_NAME "xraphics"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/internal"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/Debug/internal"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/Release/internal"
        RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}/RelWithDebInfo/internal"
        RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}/MinSizeRel/internal"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/internal"
        ARCHIVE_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/Debug/internal"
        ARCHIVE_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/Release/internal"
        ARCHIVE_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}/RelWithDebInfo/internal"
        ARCHIVE_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}/MinSizeRel/internal"
    )
endif()

if(UNIX AND NOT APPLE)
    # ------------------------------------------------------------------
    # xgraphics Linux port (walking skeleton — Phase L1-L4 of
    # docs/XRGRAPHICS_LINUX_PORT_PLAN.md).
    #
    # Architecture: a platform-independent runtime core (xfawa_runtime.cpp)
    # talks ONLY to the XrPlatform abstraction (platform/XrPlatform.h);
    # XrPlatformX11.cpp decides that the window is X11 and the GL context is
    # GLX. The upper layer (generated programs / the xr_* ABI) never knows
    # whether it is OpenGL-on-X11 or anything else.
    #
    # The full backend port (OpenGLBackend/CPUBackend/SDF/Mesh/XAA) lands in
    # later phases; those sources are Win32-coupled today and are NOT part of
    # this target.
    # ------------------------------------------------------------------
    find_package(X11 REQUIRED)
    find_package(OpenGL REQUIRED)

    add_library(xgraphics SHARED
        src/rendercore/runtime/xfawa_runtime.cpp
        src/rendercore/platform/XrPlatformX11.cpp
        src/rendercore/window/xr_window_x11.cpp
        src/rendercore/renderer/opengl/XrGLSurfaceX11.cpp
    )
    target_include_directories(xgraphics PRIVATE
        ${CMAKE_SOURCE_DIR}/src/include
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_SOURCE_DIR}/src/rendercore
    )
    target_link_libraries(xgraphics PRIVATE X11::X11 OpenGL::GL dl)
    set_target_properties(xgraphics PROPERTIES
        OUTPUT_NAME "xgraphics"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/internal"
        LIBRARY_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/Debug/internal"
        LIBRARY_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/Release/internal"
    )

    # Smoke test: links against libxgraphics.so and exercises the core ABI
    # (window create + a few frames). Run under Xvfb in CI.
    add_executable(xgraphics_smoke tests/xgraphics_smoke.cpp)
    target_link_libraries(xgraphics_smoke PRIVATE xgraphics)
    set_target_properties(xgraphics_smoke PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/internal"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/Debug/internal"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/Release/internal"
    )

    # Cross-backend verification: renders the same test scene through the CPU
    # reference march and (later) the GPU pipeline, saves BMPs, compares hashes.
    # Pure math + stdio — no platform or GL dependency.
    add_executable(backend_verify tests/backend_verify.cpp)
    target_include_directories(backend_verify PRIVATE ${CMAKE_SOURCE_DIR}/src/rendercore)
    set_target_properties(backend_verify PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/internal"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/Debug/internal"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/Release/internal"
    )

    # Real GPU-path verification: same scene, but the second render goes
    # through an actual GLX context (fullscreen-triangle fragment shader that
    # re-implements the reference march in GLSL). Requires a display — run
    # under xvfb-run in CI. Links libxgraphics for the XrPlatform window +
    # GLX context, and OpenGL for the GL entry points.
    add_executable(backend_verify_gl tests/backend_verify_gl.cpp)
    target_include_directories(backend_verify_gl PRIVATE ${CMAKE_SOURCE_DIR}/src/rendercore)
    target_link_libraries(backend_verify_gl PRIVATE xgraphics OpenGL::GL)
    set_target_properties(backend_verify_gl PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/internal"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/Debug/internal"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/Release/internal"
    )
endif()

# xruntime -- the freestanding runtime linked into every generated program:
# printf family (exact big-integer %f/%g), heap, strings, parsing, math, time,
# exit. No CRT references: MSVC /Zl omits defaultlib directives, /GS- drops
# the security cookie; GCC builds use -ffreestanding to the same effect.
add_library(xruntime STATIC
    src/xruntime/xcore.c
    src/xruntime/xstdio.c
    src/xruntime/xinput.c
    src/xruntime/xparse.c
    src/xruntime/xmath.c
    src/xruntime/xtime.c
    src/xruntime/xexit.c
)
if(MSVC)
    target_compile_options(xruntime PRIVATE
        /Zl /GS- /EHs-c- /Zc:threadSafeInit- /O2 /Oi- /W3
    )
else()
    target_compile_options(xruntime PRIVATE
        -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-exceptions -Wno-unused-parameter
    )
endif()
set_target_properties(xruntime PROPERTIES
    OUTPUT_NAME "xruntime"
    PREFIX ""
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/internal"
    ARCHIVE_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/Debug/internal"
    ARCHIVE_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/Release/internal"
    ARCHIVE_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}/RelWithDebInfo/internal"
    ARCHIVE_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}/MinSizeRel/internal"
)

add_executable(xfawac ${SOURCES})

if(WIN32)
    add_dependencies(xfawac xraphics_static xraphics)
endif()
add_dependencies(xfawac xruntime)

add_custom_target(verify_no_clang
    COMMAND ${CMAKE_COMMAND} -DROOT_DIR=${CMAKE_SOURCE_DIR} -P ${CMAKE_SOURCE_DIR}/cmake/verify_no_clang.cmake
    COMMENT "Verifying that the compiler pipeline does not depend on clang"
)

if(BUILD_TESTING)
    add_test(
        NAME no_clang_dependency
        COMMAND ${CMAKE_COMMAND} -DROOT_DIR=${CMAKE_SOURCE_DIR} -P ${CMAKE_SOURCE_DIR}/cmake/verify_no_clang.cmake
    )
endif()

target_link_libraries(xfawac
    ${llvm_libs}
)

if(MSVC)
    target_link_libraries(xfawac
        lldCOFF
        ntdll.lib
        kernel32.lib
        user32.lib
        ole32.lib
        uuid.lib
        advapi32.lib
        Ws2_32.lib
        Version.lib
        Shell32.lib
        Shlwapi.lib
        DbgHelp.lib
        Psapi.lib
        opengl32.lib
        "D:\\opencl\\lib\\OpenCL.lib"
    )
elseif(UNIX)
    # os_posix.cpp uses dlopen (in libc since glibc 2.34; link dl for older ones)
    target_link_libraries(xfawac ${CMAKE_DL_LIBS})
    # lld ELF + all its LLVM dependencies for in-process linking.
    # GNU ld resolves static archives in a single left-to-right pass, but lldELF
    # references symbols from LLVM libs that only appear earlier on the link
    # line (Core/Support), so the whole set — llvm_libs included — is wrapped
    # in --start-group/--end-group, which makes ld rescan until every
    # reference is satisfied, independent of ordering.
    if(LVD_ELF_LIB AND LVD_COMMON_LIB)
        set(LVD_ALL_LIBS "")
        foreach(LVD_LIB ${LVD_ELF_LIB} ${LVD_COMMON_LIB} ${LVD_OPTION_LIB} ${LVD_LTO_LIB} ${LVD_PLUGINS_LIB} ${LVD_DTLTO_LIB}
                        ${LVD_MC_LIB} ${LVD_OBJ_LIB} ${LVD_BINARYFORMAT_LIB}
                        ${LVD_DEBUGINFO_DWARF_LIB} ${LVD_ASMPARSER_LIB}
                        ${LVD_BITREADER_LIB} ${LVD_BITWRITER_LIB}
                        ${LVD_LINKER_LIB} ${LVD_IRREADER_LIB}
                        ${LVD_TARGET_LIB} ${LVD_TARGETPARSER_LIB}
                        ${LVD_REMARKS_LIB} ${LVD_EXTENSIONS_LIB}
                        ${llvm_libs})
            if(LVD_LIB AND NOT LVD_LIB MATCHES "NOTFOUND")
                list(APPEND LVD_ALL_LIBS ${LVD_LIB})
            endif()
        endforeach()
        target_link_libraries(xfawac -Wl,--start-group ${LVD_ALL_LIBS} -Wl,--end-group)
    endif()
endif()

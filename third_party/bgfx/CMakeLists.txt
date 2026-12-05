# ---------------------------------------------------------------------------------------------------------------------
# bgfx, bx and bimg: the foundation of OkayRenderer (docs/rendering/okay_renderer.md), vendored as our own fork
# (third_party/bgfx/README.okay.md: the pinned upstream commits, what was kept and how to pull an update).
#
# Our own CMake. bgfx's own build uses GENie (scripts/*.lua upstream, not vendored); nothing here depends on it.
# Three static libraries, each built with C++20 (bx needs it; the engine stays C++17, which is one more reason only
# OkayRenderer's backend folder may include these headers: scripts/branch_lint.py bgfx).
#
#   okay_bx    bx: base library (allocators, math, strings, threads, files)
#   okay_bimg  bimg: image formats; only image.cpp (bgfx's texture format conversion) and astc-encoder (its ASTC decode)
#   okay_bgfx  bgfx: the renderer, with the backends for the platform (below) plus Noop, which is always there
#
# Backends per platform (BGFX_CONFIG_RENDERER_*; everything not named is 0):
#   Linux          OpenGL 4.3 (EGL, loaded at run time from libEGL.so.1), Vulkan (libvulkan.so.1 loaded at run time)
#   Windows/MinGW  Direct3D 11, Direct3D 12, Vulkan, OpenGL 4.3 (WGL); every API DLL is loaded at run time
#   macOS / iOS    Metal (metal-cpp), Objective-C++ for the files that need it; NOT compiled here (no Mac)
#   Android        OpenGL ES 3.0 (EGL), Vulkan; NOT compiled here, and not wired into the Android build (another lane)
#   Emscripten     OpenGL ES 3.0 (WebGL 2); NOT compiled here (no emcc on the build machine)
# ---------------------------------------------------------------------------------------------------------------------
cmake_minimum_required(VERSION 3.16)

set(OKAY_BGFX_ROOT ${CMAKE_CURRENT_SOURCE_DIR})

# bx -----------------------------------------------------------------------------------------------------------------
add_library(okay_bx STATIC ${OKAY_BGFX_ROOT}/bx/src/amalgamated.cpp)
target_include_directories(okay_bx SYSTEM PUBLIC ${OKAY_BGFX_ROOT}/bx/include)
if(MINGW)
    target_include_directories(okay_bx SYSTEM PUBLIC ${OKAY_BGFX_ROOT}/bx/include/compat/mingw)
elseif(MSVC)
    target_include_directories(okay_bx SYSTEM PUBLIC ${OKAY_BGFX_ROOT}/bx/include/compat/msvc)
    target_compile_options(okay_bx PUBLIC /Zc:__cplusplus /Zc:preprocessor)
elseif(APPLE AND CMAKE_SYSTEM_NAME STREQUAL "iOS")
    target_include_directories(okay_bx SYSTEM PUBLIC ${OKAY_BGFX_ROOT}/bx/include/compat/ios)
elseif(APPLE)
    target_include_directories(okay_bx SYSTEM PUBLIC ${OKAY_BGFX_ROOT}/bx/include/compat/osx)
elseif(CMAKE_SYSTEM_NAME MATCHES "FreeBSD")
    target_include_directories(okay_bx SYSTEM PUBLIC ${OKAY_BGFX_ROOT}/bx/include/compat/freebsd)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_include_directories(okay_bx SYSTEM PUBLIC ${OKAY_BGFX_ROOT}/bx/include/compat/linux)
endif()
# OKAY_BGFX_DEBUG: bgfx's and bx's own checks and trace lines (bgfx takes BGFX_CONFIG_DEBUG from BX_CONFIG_DEBUG); with it,
# OKAY_RENDERER_TRACE=1 prints bgfx's trace to stderr. Slower; for finding why a backend does not start.
option(OKAY_BGFX_DEBUG "Build bgfx and bx with their debug checks and trace lines" OFF)
if(OKAY_BGFX_DEBUG)
    set(_okay_bx_debug 1)
else()
    set(_okay_bx_debug 0)
endif()
target_compile_definitions(okay_bx PUBLIC
    BX_CONFIG_DEBUG=${_okay_bx_debug}
    __STDC_LIMIT_MACROS __STDC_FORMAT_MACROS __STDC_CONSTANT_MACROS)
target_compile_features(okay_bx PUBLIC cxx_std_20)
set_target_properties(okay_bx PROPERTIES CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)
# bx's SIMD code uses SSE4.1/4.2 intrinsics on x86 (upstream builds with -msse4.2 too): x86 processors from 2008 on.
# PUBLIC, because bx's inline headers carry those intrinsics into every file that includes them (OkayRenderer's backend).
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64|i.86" AND NOT EMSCRIPTEN)
    target_compile_options(okay_bx PUBLIC -msse4.2)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_SYSTEM_NAME STREQUAL "Android")
    target_link_libraries(okay_bx PUBLIC ${CMAKE_DL_LIBS})
    find_package(Threads)
    if(Threads_FOUND)
        target_link_libraries(okay_bx PUBLIC Threads::Threads)
    endif()
elseif(WIN32)
    target_link_libraries(okay_bx PUBLIC psapi)
elseif(APPLE)
    target_link_libraries(okay_bx PUBLIC "-framework Foundation")
endif()

# bimg ---------------------------------------------------------------------------------------------------------------
file(GLOB OKAY_ASTC_SOURCES ${OKAY_BGFX_ROOT}/bimg/3rdparty/astc-encoder/source/*.cpp)
add_library(okay_bimg STATIC ${OKAY_BGFX_ROOT}/bimg/src/image.cpp ${OKAY_BGFX_ROOT}/bimg/src/image_encode_wic.cpp ${OKAY_ASTC_SOURCES})
target_include_directories(okay_bimg SYSTEM PUBLIC ${OKAY_BGFX_ROOT}/bimg/include)
target_include_directories(okay_bimg PRIVATE ${OKAY_BGFX_ROOT}/bimg/3rdparty/astc-encoder/include)
target_compile_definitions(okay_bimg PRIVATE ASTCENC_F16C=0 ASTCENC_NEON=0 ASTCENC_SSE=0 ASTCENC_AVX=0 ASTCENC_POPCNT=0)
target_link_libraries(okay_bimg PUBLIC okay_bx)
set_target_properties(okay_bimg PROPERTIES CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)

# bgfx ---------------------------------------------------------------------------------------------------------------
set(OKAY_BGFX_SOURCES ${OKAY_BGFX_ROOT}/bgfx/src/amalgamated.cpp)
if(APPLE)
    # The Metal backend and the macOS/iOS glue are Objective-C++.
    set(OKAY_BGFX_SOURCES ${OKAY_BGFX_ROOT}/bgfx/src/amalgamated.cpp)
    set_source_files_properties(${OKAY_BGFX_ROOT}/bgfx/src/amalgamated.cpp PROPERTIES COMPILE_FLAGS "-x objective-c++")
endif()
add_library(okay_bgfx STATIC ${OKAY_BGFX_SOURCES})
target_include_directories(okay_bgfx SYSTEM PUBLIC ${OKAY_BGFX_ROOT}/bgfx/include)
target_include_directories(okay_bgfx SYSTEM PRIVATE
    ${OKAY_BGFX_ROOT}/bgfx/3rdparty
    ${OKAY_BGFX_ROOT}/bgfx/3rdparty/khronos)
target_link_libraries(okay_bgfx PUBLIC okay_bimg okay_bx)
set_target_properties(okay_bgfx PROPERTIES CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(okay_bgfx PUBLIC
    BGFX_CONFIG_MULTITHREADED=0      # OkayRenderer calls bgfx from the engine's render thread only: no render thread of its own
    BGFX_CONFIG_PREFER_DISCRETE_GPU=0)  # our editor, launcher and player export NvOptimusEnablement / AmdPowerXpress... themselves (a second copy fails the Windows link)

# Every backend switch is set explicitly (0 or on), so code that reads them (OkayRenderer's BackendCompiled) sees them all.
set(_r_d3d11 0)
set(_r_d3d12 0)
set(_r_vulkan 0)
set(_r_gl 0)
set(_r_gles 0)
set(_r_metal 0)
if(WIN32)
    target_include_directories(okay_bgfx SYSTEM PRIVATE ${OKAY_BGFX_ROOT}/bgfx/3rdparty/directx-headers/include/directx)
    set(_r_d3d11 1)
    set(_r_d3d12 1)
    set(_r_vulkan 1)
    set(_r_gl 43)
    target_link_libraries(okay_bgfx PUBLIC gdi32 psapi user32)
elseif(APPLE)
    target_include_directories(okay_bgfx SYSTEM PRIVATE ${OKAY_BGFX_ROOT}/bgfx/3rdparty/metal-cpp)
    set(_r_metal 1)
    target_link_libraries(okay_bgfx PUBLIC "-framework Cocoa" "-framework IOKit" "-framework QuartzCore"
        "-weak_framework Metal" "-weak_framework MetalKit")
elseif(EMSCRIPTEN)
    set(_r_gles 30)
elseif(ANDROID)
    set(_r_gles 30)
    set(_r_vulkan 1)
    target_link_libraries(okay_bgfx PUBLIC EGL GLESv3 android log)
else()   # Linux and the BSDs
    set(_r_gl 43)
    set(_r_vulkan 1)
endif()
target_compile_definitions(okay_bgfx PUBLIC
    BGFX_CONFIG_RENDERER_DIRECT3D11=${_r_d3d11}
    BGFX_CONFIG_RENDERER_DIRECT3D12=${_r_d3d12}
    BGFX_CONFIG_RENDERER_VULKAN=${_r_vulkan}
    BGFX_CONFIG_RENDERER_OPENGL=${_r_gl}
    BGFX_CONFIG_RENDERER_OPENGLES=${_r_gles}
    BGFX_CONFIG_RENDERER_METAL=${_r_metal}
    BGFX_CONFIG_RENDERER_WEBGPU=0
    BGFX_CONFIG_RENDERER_AGC=0
    BGFX_CONFIG_RENDERER_GNM=0
    BGFX_CONFIG_RENDERER_NVN=0)

# Vendored code: its own warnings are upstream's business; ours stay strict.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    foreach(t okay_bx okay_bimg okay_bgfx)
        target_compile_options(${t} PRIVATE -w)
    endforeach()
endif()

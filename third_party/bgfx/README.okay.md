# bgfx, bx and bimg: our fork

> **What this is:** OkayRenderer's foundation (docs/rendering/okay_renderer.md), vendored here as a fork we maintain. The
> owner allowed these three libraries on 2026-12-05 (CLAUDE.md rule 19h). Nothing else from outside may be added here.
>
> **Status:** stage 1. Built by our own CMake (`CMakeLists.txt` in this folder). Linux (OpenGL, Vulkan, Noop) and Windows
> through MinGW (Direct3D 11, Direct3D 12, Vulkan, OpenGL) are compiled; the web, Android, macOS and iOS settings are
> written but not compiled (see "Platforms").
>
> **Last checked:** 2026-12-05.

## The pinned upstream commits

| Library | Upstream | Commit | Date | Licence |
|---|---|---|---|---|
| bgfx | https://github.com/bkaradzic/bgfx | `b0dfc53a696849269bb7133f4a5a3c712902883c` | 2026-12-04 | BSD 2-clause (`bgfx/LICENSE`) |
| bx | https://github.com/bkaradzic/bx | `c6b9a68aaf2e255c501aa4e334ae33e3e74a9b44` | 2026-12-04 | BSD 2-clause (`bx/LICENSE`) |
| bimg | https://github.com/bkaradzic/bimg | `38ceda5c7778228f976f75900623fb5923b49107` | 2026-11-21 | BSD 2-clause (`bimg/LICENSE`) |

Copyright 2010-2026 Branimir Karadzic (all three).

## What was kept

Only what we build, plus every licence and copyright file.

| Folder | Kept | Licence of what was kept | Why |
|---|---|---|---|
| `bgfx/` | `include/`, `src/` (with the built-in shaders' `.sc` sources and their compiled `.bin.h`), `LICENSE`, `README.md` | BSD 2-clause | the renderer |
| `bgfx/3rdparty/khronos/` | OpenGL, OpenGL ES, EGL, GLX, WGL and Vulkan API headers | MIT (GL, GLES, GLX, WGL), Apache-2.0 (EGL), Apache-2.0 OR MIT (Vulkan), the Khronos licence in `KHR/khrplatform.h`; each header carries its notice | declarations of the APIs bgfx loads at run time |
| `bgfx/3rdparty/directx-headers/` | Direct3D 12 and DXGI headers (`include/`), `LICENSE` | MIT (Microsoft) | MinGW's own Direct3D 12 headers are older than bgfx needs |
| `bgfx/3rdparty/renderdoc/` | `renderdoc_app.h` | MIT (Baldur Karlsson; in the file) | bgfx can talk to the RenderDoc debugger when it is installed; nothing is loaded otherwise |
| `bgfx/3rdparty/h264/` | `h264.h` | MIT (Turánszki János; in the file) | bgfx's video decoding parses H.264 headers; compiled in, not used by OkayRenderer |
| `bgfx/3rdparty/metal-cpp/` | `metal.hpp`, `LICENSE.txt` | Apache-2.0 | the Metal backend (Apple builds only) |
| `bx/` | `include/` (with `compat/`), `src/`, `LICENSE`, `README.md` | BSD 2-clause | base library |
| `bimg/` | `include/`, `src/image.cpp`, `src/image_encode_wic.cpp` with `src/image_wic.h` (bgfx calls its encoder for screenshots), `src/bimg_p.h`, `src/config.h`, `LICENSE`, `README.md` | BSD 2-clause | texture formats bgfx converts between |
| `bimg/3rdparty/astc-encoder/` | `include/`, `source/`, `LICENSE.txt` | Apache-2.0 (Arm) | bimg decodes ASTC textures with it |

Dropped: bgfx's `examples/` (149 MB), `tools/` (shaderc, geometryc, texturec, texturev), `bindings/`, `docs/`, `scripts/`
(GENie), and its `3rdparty/` folders we do not compile (dawn, glslang, spirv-cross, spirv-tools, spirv-headers, dear-imgui,
meshoptimizer, stb, cgltf, l-smash, sdf, iconfontheaders, native_app_glue, d3d4linux); bx's `tests/`, `tools/`, `scripts/`,
`3rdparty/catch`; bimg's decoders and encoders (`image_decode.cpp`, `image_encode.cpp`, `image_decode_wic.cpp`, `image_cubemap_filter.cpp`, and
their 3rdparty folders: dav1d, libavif, lodepng, nvtt, tinyexr, ...). Nothing in OkayRenderer needs them: the engine decodes
pictures itself and OkayRenderer writes its own shader binaries (docs/rendering/okay_renderer.md, "Shaders").

## Our changes to the fork

None to the upstream files yet. Every change we make to a file in here is listed in this table, with the reason, so an
update from upstream can carry it over.

| File | Change | Why |
|---|---|---|
| `bgfx/src/renderer_gl.cpp`, `renderer_d3d11.cpp`, `renderer_d3d12.cpp`, `renderer_vk.cpp`, `renderer_mtl.cpp`, `renderer_webgpu.cpp` | each program's record of its uniforms (`m_constantBuffer` / `constantBuffer`) is made with 8192 bytes instead of 1024 (lines marked `// okay:`) | the record takes about 10 bytes per uniform and its writer silently drops what does not fit, so a program past about 100 uniforms (OkayRenderer's lit with a custom surface's properties) left a cut record that crashed the next draw's uniform upload (found 2026-12-07 on OpenGL) |

The build settings that differ from upstream's GENie build live in `CMakeLists.txt`, not in the sources:
`BGFX_CONFIG_MULTITHREADED=0` (OkayRenderer calls bgfx from one thread), `BX_CONFIG_DEBUG=0` (bgfx takes its debug setting from it; `-DOKAY_BGFX_DEBUG=ON` turns both on, and then `OKAY_RENDERER_TRACE=1` prints bgfx's trace), the
backend switches per platform, `-msse4.2` on x86 (as upstream: bx's SIMD code needs SSE4.1/4.2, so x86 processors from
2008 on), and `-w` (upstream's warnings are not ours to fix).

## Pulling an update from upstream

1. Clone the three repositories somewhere outside the repository (not into `third_party/`), and pick the commits.
2. For each library, replace only the kept folders above with the new ones (`rsync -a --delete <clone>/bgfx/include/ bgfx/include/`
   and so on), and copy the licence files again.
3. Check the table "Our changes to the fork" and re-apply each change.
4. Build: `cmake --build <tree> --target okay_bgfx` on Linux, and the MinGW cross build (`cmake/mingw-w64-x86_64.toolchain.cmake`)
   of the same target. New source files in bgfx are picked up through `amalgamated.cpp`; a new 3rdparty folder that bgfx
   now includes must be added to the "What was kept" table with its licence, and to `docs/status/THIRD_PARTY.md` and
   `dist/THIRD_PARTY_NOTICES.txt`.
5. The shader container version: bgfx's reader is in `bgfx/src/bgfx_p.h` (`createShader`). If its version number moved past
   14, update `engine/include/okay/Render/OkayRenderer/ShaderBinary.hpp` (and its writer and reader) from the new reader.
6. Run the tests `okay_renderer`, `okay_renderer_gl` and `okay_renderer_isolation`, update the commits table above and
   the date, and say in the change what moved.

## Platforms

| Platform | Backends | State |
|---|---|---|
| Linux | OpenGL 4.3 (EGL from `libEGL.so.1`, loaded at run time), Vulkan (`libvulkan.so.1`, loaded at run time), Noop | compiled and tested (OpenGL on Mesa llvmpipe under Xvfb; Vulkan compiled, not run: no driver here) |
| Windows (MinGW cross build) | Direct3D 11, Direct3D 12, Vulkan, OpenGL 4.3 (WGL); every API DLL is loaded at run time | compiled with MinGW; not run on Windows yet |
| Web (Emscripten) | OpenGL ES 3.0 (WebGL 2) | settings written, not compiled (no emcc here); `OKAY_RENDERER_BGFX` is OFF there |
| Android | OpenGL ES 3.0, Vulkan | settings written, not compiled; not wired into the Android build (another lane) |
| macOS / iOS | Metal (metal-cpp, Objective-C++) | settings written, not compiled (no Mac); `OKAY_RENDERER_BGFX` is OFF there |

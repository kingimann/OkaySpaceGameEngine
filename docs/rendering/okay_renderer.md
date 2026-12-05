# OkayRenderer: one rendering system on bgfx

> **What this is:** the design record and plan of OkayRenderer, the one rendering system the engine and editor will draw
> through, built on our fork of bgfx (owner, 2026-12-05). Internal record, not a guide.
>
> **Status:** stage 1 (2026-12-05, branch `claude2/okayrenderer-1`). bgfx, bx and bimg are vendored and built by our own
> CMake; the OkayRenderer layer, the backend choice with the software fallback, the scene path (meshes, the standard
> material, lights, the sun's shadow) and the C interface exist. OpenGL draws and is tested here (Mesa llvmpipe under
> Xvfb). Direct3D 11 and 12 compile with MinGW and were never run. Vulkan and Metal start but have no scene program yet,
> so they fall back. **Off by default**: the editor and the player use OkayRenderer only when `OKAY_RENDERER` is set,
> because it does not draw everything the old renderers draw yet (list below). Nothing old was deleted.
>
> **Last checked:** 2026-12-05.

## Why

The owner's request (2026-12-05): "consolidate our entire graphics architecture into one unified rendering system called
OkayRenderer, built on bgfx... stop maintaining multiple independent graphics backends... Use bgfx as our single primary
graphics abstraction layer... All engine and editor rendering must communicate through OkayRenderer... Retain our CPU
software renderer as an emergency fallback. Remove redundant graphics backend implementations only after their
replacements are fully functional." Today the engine has four scene renderers (`GLRenderer`, `D3D11Renderer`,
`D3D12Renderer`, the software rasterizer) and an RHI under them with five devices (docs/rendering/rhi.md). OkayRenderer
replaces the GPU ones with one path on bgfx; the software rasterizer stays as the fallback.

CLAUDE.md rule 19h records the exception to rule 19a for bgfx, bx and bimg (and only them). Diligent Engine and any other
rendering foundation are not used.

## Architecture

```
 editor / player / tests / OkayScript (later, through the C interface)
        |                                  |
 okr::OkayRenderer  (choice, fallback)     okr_* C functions (OkayRendererC.h)
        |                                  |
 okr::SceneRenderer (scene -> draws)  ---- okr::Device (plain types, handles)      <- engine-facing, C++17, no bgfx
        |                                  |
 ------------------------------------------+---------------------------------------
 engine/src/Render/OkayRenderer/bgfx/: BgfxDevice                                    <- the ONLY bgfx code (C++20)
        |
 third_party/bgfx: bgfx (+ bx, bimg)  ->  Direct3D 11 / 12, Vulkan, OpenGL, Metal, Noop
 software fallback: RenderMeshesSS (our CPU renderer)
```

| Piece | Where | What |
|---|---|---|
| `okr::Device` | `engine/include/okay/Render/OkayRenderer/Device.hpp` | Buffers, textures, render targets (colour and/or depth; a sampled depth is a shadow map; read-back), programs (built `.okayshader` containers per shading language, their uniforms), views (numbered passes drawn in order), draw state, submit, frame, read-back, caps, last-frame counts. Matrices column-major, clip space OpenGL's; pictures RGBA8 top-down. |
| `okr::OkayRenderer` | `OkayRenderer.hpp`, `engine/src/Render/OkayRenderer/OkayRenderer.cpp` | Picks the backend (below), owns the device and the scene path, `RenderScene` (w*h RGBA8, the old renderers' `RenderToPixels` shape), drops to the software renderer for good when the device fails, `FromEnvironment` for the editor and player. |
| `okr::SceneRenderer` | `SceneRenderer.hpp`, `SceneRenderer.cpp`, `assets/shaders/okr/lit.okayshader`, `shadow.okayshader` | A `Scene` drawn on a `Device`: visibility (`visibility::Build`), the sun's cascades (`PlanShadows`) in one depth atlas (views 0-3), the colour pass (view 4), read-back. |
| bgfx backend | `engine/src/Render/OkayRenderer/bgfx/BgfxDevice.cpp` | `okr::Device` on bgfx. Headless: no window, everything drawn into our targets and read back (blit to a read-back texture, `bgfx::read`). bgfx's fatal errors are caught by our callback (no abort): the device reports `Failed()`. |
| Shader containers | `ShaderBinary.hpp`, `ShaderCompile.hpp` (the shader pipeline, `docs/rendering/okay_renderer_shaders.md`) | One writer of bgfx's shader binary (version 14) and one `CompileHlsl` (D3DCompile) for the engine; the device uses them for its programs. |
| C interface | `OkayRendererC.h`, `OkayRendererC.cpp` | `okr_create(backend)`, caps, buffers, textures, targets, programs (`.okayshader` text, compiled for the backend), views, uniforms, textures, state, submit, frame, read-back, last-frame draws. Handles are 16-bit ids in structs. |
| The fork | `third_party/bgfx/` | bgfx, bx, bimg at pinned commits, our CMake, `README.okay.md`. |

### Isolation

Only `engine/src/Render/OkayRenderer/bgfx/` (and the fork itself) may include a `bgfx/`, `bx/` or `bimg/` header.
`scripts/branch_lint.py bgfx` checks the whole tree (also part of `all`, and the ctest `okay_renderer_isolation`). The
backend is an OBJECT library (`okay_renderer_bgfx`) compiled with C++20, which bx needs; its objects go into `okay_engine`
(C++17). `okay_engine` links the bgfx library files only (`$<TARGET_FILE:...>`), so no bgfx setting (C++20, `-msse4.2`,
include paths) reaches engine code. Nothing outside the backend sees a bgfx type: an engine change never depends on bgfx.

### The OpenGL context

bgfx's OpenGL backend makes its own context (EGL on Linux, WGL on Windows) and keeps believing it is current. The editor
and the player draw their UI with their own context on the same thread, and Mesa's dispatch (glvnd) lets only one of EGL
and GLX be current on a thread. So the device puts bgfx's context back before each bgfx call that runs GL (init, frame,
shutdown) and leaves the thread with none current after it (`GlContextGuard`); the hosts release theirs before calling
OkayRenderer and restore it after (`CurrentGL` / `ReleaseCurrent` / `RestoreGL`).

## Choosing the backend

1. The request: `OKAY_RENDERER=auto|d3d11|d3d12|vulkan|gl|metal|software|noop` (the player also takes `--renderer NAME`),
   else `Config::backend` (default Auto). A value that names nothing means Auto; the report quotes it.
2. Candidates (`CandidateOrder`): Auto tries, per OS (`AutoOrder`): **Windows** Direct3D 11, Direct3D 12, Vulkan, OpenGL;
   **Linux** OpenGL, Vulkan; **macOS / iOS** Metal; **Android** OpenGL ES, Vulkan; **web** OpenGL ES (WebGL 2). Then the
   software renderer. A named backend is tried alone, then software. `noop` is tried alone (tests).
3. A candidate counts only when: bgfx starts it (`fallback` off: we pick the next ourselves and record why), it is the
   backend asked for, its caps pass `CheckCaps` (textures of 2048, 8 views, 2 samplers, a shading language the scene
   program is written in), and the scene programs build on it (a shader the driver refuses fails here, not mid-frame).
4. The report (`Choice::Summary`, logged once; the editor's console, the player's log) names every attempt and why it was
   refused: `OkayRenderer: OpenGL (asked: auto from OKAY_RENDERER; OpenGL: ok (OpenGL, pci 0000:0000, a CPU rasterizer))`.
5. While drawing, a device that reports a fatal error or a failed frame is dropped and the software renderer takes over
   for good (`FellBack()`, `FallbackReason()`); the frame is still drawn, by the CPU.

Only one bgfx device can exist in a process (bgfx is a singleton): a second `CreateBgfxDevice` is refused with the reason.

## Shaders

bgfx's own shader compiler (shaderc) needs glslang, SPIRV-Cross and SPIRV-Tools, which we do not vendor. OkayRenderer
writes bgfx's shader container itself, with the shader pipeline's writer (`WriteShaderBinary`, `ShaderBinary.hpp`):

| Backend | What goes in the container | State |
|---|---|---|
| OpenGL | GLSL 4.30 text (bgfx adds `#version 430`); uniforms found by name after linking, as bgfx's own GLSL output does | runs |
| Noop | the same GLSL container (nothing is compiled) | runs |
| Direct3D 11 / 12 | DXBC from `D3DCompile` (`vs_5_0` / `ps_5_0`) at run time; the uniform table with byte offsets in the one constant buffer, the vertex inputs, the buffer size | compiled with MinGW; never run |
| Vulkan | SPIR-V from our own compiler, bgfx's binding layout | written and checked by our SPIR-V checker; never run (no Vulkan driver here) |
| Metal | MSL from our own compiler (`xlatMtlMain`, `_mtl_u`) | written and checked by our MSL text checks; never compiled (no Mac) |

Every program reaches the device built (`ProgramDesc::binaries`, `okr::ToProgramDesc`): the shader pipeline compiles the
`.okayshader` text with its uniform layout, so the layout in the shader and in the container cannot disagree. There is no
hand-written GLSL / HLSL path any more; the C interface takes `.okayshader` text too (`okr_program_desc::okayshader`).
The shader pipeline (`claude2/okayrenderer-shaders-1`, merged into this branch; `docs/rendering/okay_renderer_shaders.md`)
compiles `.okayshader` programs into bgfx containers for every target (GLSL, SPIR-V, MSL, DXBC) with a cache and hot
reload. A device takes such containers through `ProgramDesc::binaries`. The scene draws with
`assets/shaders/okr/lit.okayshader` and `shadow.okayshader` (built into the engine; `OKAY_SHADER_DIR` names a folder of
copies that win and are hot reloaded), compiled when the renderer starts for the device's backend: GLSL for OpenGL, SPIR-V
for Vulkan, MSL for Metal, Direct3D bytecode through `D3DCompile` on Windows. The hand-written GLSL / HLSL of
`SceneShaders.cpp` is deleted. Vulkan and Metal now pass the capability check (their scene programs exist), but neither
has run here (no Vulkan driver, no Mac): unverified.

## The scene material (stage 1)

Ported from the OpenGL renderer's standard material (`GLRendererShaders.cpp`, itself mirroring `okay::Lighting` and
`okay::ShadowMath`), written once in `.okayshader` (`assets/shaders/okr/lit.okayshader`; the uniforms it reads are listed at
its top):

- base colour x vertex / face colour x the material's picture (`MeshRenderer::texture`, tiling, offset, Pixel filter);
- unlit materials (`unlit` or the Unlit shader) show colour + emission exactly;
- hemisphere ambient from the scene's Ambient Mode (`SceneAmbientColors`);
- up to 16 gathered lights (`SceneLights`): directional, point and spot with the same attenuation (linear or windowed
  inverse square), smooth cone and area wrap as the GL renderer; the global sun when a scene has none;
- Blinn-Phong highlights, metalness (diffuse cut, highlight tint), sky reflection with Schlick's term, rim glow, emission;
- the soft roll-off of summed light, or the filmic path (ACES, sRGB encode) when the scene's tone mapping is on;
- distance fog (linear, exponential, height);
- the sun's shadow: up to 4 cascades from `PlanShadows`, side by side in one depth atlas read as plain depth and compared
  in the program, the same normal-offset bias, a 12-tap rotated golden-angle disk (no blocker-ring early-out yet),
  cascade blend and distance fade;
- transparent materials (alpha < 1) blended after the opaque ones without writing depth; both faces drawn (the GL
  renderer never culls).

## What is not migrated yet (why OkayRenderer is off by default)

| Missing in OkayRenderer | The old path that has it |
|---|---|
| Normal, gloss, AO, metal-roughness and emission maps; per-slot pictures | GL, D3D11 |
| Shading modes Toon, Gradient, Fresnel, Iridescent, Hologram, Posterize, Velvet (drawn as Standard) | GL, D3D11 |
| Custom `.okayshader` surfaces (drawn as Standard) | GL |
| Spot / point light shadow tiles; rectangle area panels; light masks (cookies) | GL, D3D11, software |
| Flat ground contact shadows when shadow maps are off | GL |
| The procedural sky pass behind the meshes | GL, D3D11 |
| The post chain (SSAO, bloom, exposure, grading, depth of field, edge smoothing) and MSAA | GL, D3D11 (RHI `PostChain`) |
| Particles inside the frame | GL, D3D11 (RHI `ParticlePass`) |
| GPU skinning (OkayRenderer skins on the CPU; the hosts switch GPU skinning off while it runs) | GL, D3D11 |
| Static batches kept between frames by content, index buffers over shared vertices | GL |
| Frame-without-read-back presentation into the view's texture | GL, D3D11 |
| LOD debug tint: done; frustum, occlusion, LOD: done (`visibility::Build`) | - |
| Scene programs on Vulkan and Metal (SPIR-V, MSL) | Vulkan: RHI device only; Metal: RHI device only |
| GPU timing and the frame statistics (`RenderStats`) | GL, D3D11 |

Until these are in and a Windows run shows parity, the old renderers stay the default and none of them is deleted.

## Dependency and platform audit

What bgfx needs, per platform, as compiled by `third_party/bgfx/CMakeLists.txt` (from the sources' `#include`s and their
`dlopen` / `LoadLibrary` names):

| Platform | Linked | Loaded at run time (only if present) | Headers from the fork |
|---|---|---|---|
| Linux | `libdl`, `pthread` | `libEGL.so.1` (OpenGL through EGL), `libvulkan.so.1`, `libwayland-egl.so.1` (Wayland windows only), `libX11-xcb.so.1`, `librenderdoc.so` (debugger) | khronos (GL, EGL, GLX, Vulkan), renderdoc |
| Windows (MinGW) | `gdi32`, `psapi`, `user32` (plus `d3dcompiler` the engine links already) | `d3d11.dll`, `d3d12.dll`, `D3D12Core.dll`, `dxgi.dll`, `dxgidebug.dll`, `vulkan-1.dll`, `opengl32.dll`, `dcomp.dll`, `dwmapi.dll`, `WinPixEventRuntime.dll`, `renderdoc.dll`, `amd_ags_x64.dll`, `Nvda.Graphics.Interception.dll` (NVIDIA), `d3d9.dll` | khronos (WGL, Vulkan), directx-headers (D3D12, DXGI: MinGW's are too old), renderdoc |
| macOS / iOS | Cocoa, IOKit, QuartzCore, Metal, MetalKit (weak) | `libMoltenVK.dylib` only for Vulkan (not built) | metal-cpp |
| Android | `EGL`, `GLESv3`, `android`, `log` | `libvulkan.so` | khronos (EGL, GLES, Vulkan) |
| Web | Emscripten's WebGL 2 | - | khronos (GLES) |

Every optional DLL is looked for and skipped when missing; none ships with us. bx's SIMD code needs SSE4.1/4.2 on x86
(`-msse4.2`, as upstream builds): processors from 2008 on. The built-in shaders bgfx carries (`src/*.bin.h`: clear,
debug font, blits, mip generation) are compiled binaries from upstream; they are kept as they are (their `.sc` sources
are kept beside them).

Mobile and Apple: the CMake settings above are written but not compiled here, `OKAY_RENDERER_BGFX` is OFF there, and the
Android and iOS build files (another lane) are not touched. What they need: the Android build adding
`third_party/bgfx` with the NDK toolchain and a `ANativeWindow` handed to bgfx; iOS a `CAMetalLayer` and MSL scene
programs; both a present path instead of read-back.

## Plan by stage (honest status)

| Stage | What | State |
|---|---|---|
| 1 | Vendor bgfx / bx / bimg as our fork, our CMake (Linux, MinGW; web / Android / Apple settings written), the OkayRenderer API, isolation lint, backend choice with capability checks and the software fallback, `OKAY_RENDERER`, the C interface, the scene path (meshes, standard material, lights, sun cascades, fog, transparency), editor and player behind the switch, tests | **Done** (this branch). OpenGL tested on Mesa; Direct3D compile-checked only |
| 2 | Run on Windows: Direct3D 11 first (the owner's release), then 12; fix what the first run shows; a Windows CI test (WARP) like `rhi_d3d11` | not started |
| 3 | The `.okayshader` path to bgfx binaries (shaders agent) for SPIR-V and MSL: Vulkan and Metal scene programs | in progress on `claude2/okayrenderer-shaders-1` |
| 4 | The rest of the look: maps, shading modes, custom surfaces, local shadows, sky, post chain (onto OkayRenderer views), particles, GPU skinning, MSAA; present into the view without read-back | not started |
| 5 | Parity checked against the old renderers (the benchmark agent's matrix and numbers, `claude2/okayrenderer-bench-1`), then the owner's approval to make it the default | not started |
| 6 | One release later: delete `GLRenderer`, `D3D11Renderer`, `D3D12Renderer` and the RHI GPU devices; the software renderer stays | not started |

## Tests

| Test | What | Where it runs |
|---|---|---|
| `okay_renderer` | names and the request, the order per OS, `CheckCaps`, the shader container (written and read back), the scene programs built for GLSL, SPIR-V and MSL and the vertex layout, the software renderer requested (same picture as `RenderMeshesSS`), a backend the build lacks (refused with the reason, then software), the `OKAY_RENDERER` override and a bad value, the scene path end to end on Noop (items, cascades, casters, draws, no second upload), one device per process, a program without a build for the device's language refused, the C interface on Noop and on software | headless, every platform |
| `okay_renderer_gl` | bgfx's OpenGL on Mesa under Xvfb: the box scene against the software renderer (the D3D11 / D3D12 tests' check) and against the old OpenGL renderer's frame (the reference picture), the unlit colour exact, a red point light, the sun's shadow under a raised box (on vs off), a picture on a material, a transparent object blending | Linux with Xvfb (skips otherwise) |
| `okay_renderer_isolation` | `branch_lint.py bgfx` over the tree | everywhere with Python |

## First benchmark run (2026-12-05, this machine)

`OKAY_RENDERER=gl okay-render-bench --renderer okayrenderer --size 320x180 --warmup 3 --frames 20` under Xvfb (Mesa llvmpipe,
a CPU rasterizer, on a shared machine: times are rough), compared with `tests/render_bench/baseline/gl` (60 frames) by
`compare_runs.py`. Draw calls equal the old OpenGL renderer's in every scene (19, 5979, 396, 202, 228, 66, 75, 380, 90).
Pictures (mean absolute difference per channel, share of pixels off by more than 8):

| Scene | OkayRenderer vs old GL | Why it differs |
|---|---|---|
| simple | 0.33, 0.9% (close) | edges |
| shadows | 0.82, 2.8% | spot / point shadow tiles not ported |
| terrain | 0.40, 1.7% | not looked into |
| many_lights | 1.10, 6.5% | not looked into (65 lights: only 16 drawn, as in the GL renderer) |
| water | 2.23, 16% | not looked into |
| many_objects | 4.58, 19% | not looked into (moving objects; the two runs had different frame counts) |
| particles | 8.62, 23% | no particles inside the frame |
| post, sky_fog | 66-70, 72-99% | no sky pass and no post chain |

Not a parity verdict: the GL baseline used 60 frames and this run 20, and the differences above are the first leads for
stage 4, not checked one by one.

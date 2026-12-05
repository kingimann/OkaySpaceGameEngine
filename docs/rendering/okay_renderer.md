# OkayRenderer: one rendering system on bgfx

> **What this is:** the design record and plan of OkayRenderer, the one rendering system the engine and editor will draw
> through, built on our fork of bgfx (owner, 2026-12-05). Internal record, not a guide.
>
> **Status:** stage 2 (2026-12-05, branch `claude2/okayrenderer-2`, on top of stage 1 = #1564 and the shader pipeline =
> #1566). OkayRenderer now draws everything the old OpenGL renderer draws in the benchmark scenes: the material maps, the
> shading modes, custom `.okayshader` surfaces, spot / point / area shadows, area panels, light masks, contact shadows, the
> sky, the whole post chain in HDR, MSAA, particles inside the frame and GPU skinning. All nine benchmark scenes are "close"
> to the old OpenGL renderer's pictures (table below). **On by default** in the editor and the player, but only while its
> GPU device works: when no device starts (or it fails), the old renderers draw as before. `OKAY_RENDERER=legacy` turns it
> off; `OKAY_RENDERER=gl|d3d11|...|software` forces a backend (then the CPU renderer is the fallback). Tested here on
> OpenGL only (Mesa llvmpipe under Xvfb); the editor's Scene view and the player's frame there are the same as the old renderers'. **Direct3D 11 / 12 have never run** (no Windows here): the owner's first Windows
> run is the real test. Nothing old was deleted (what deleting needs: the last section).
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

0. Whether OkayRenderer draws at all (`RendererWanted`): on by default (stage 2); `OKAY_RENDERER=legacy` (or `old`, `off`,
   `0`) gives the editor and player their old renderers. On by default it draws only while its GPU device works (no CPU
   fallback: `RenderScene` returns nothing and the old renderers draw); named explicitly it always draws, on the CPU if
   need be.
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

## The scene (stage 2)

`SceneRenderer` (Device-only code) draws, per frame, in numbered views:

| Views | What | Program |
|---|---|---|
| 0-3 | the sun's cascades in one depth atlas (`PlanShadows`) | `shadow.okayshader` (`SKINNED` variant for GPU-skinned casters) |
| 4-19 | spot / point / area light tiles, one view per tile, 4 x 4 atlas (one tile per spot, six cube faces per point / area light) | the same |
| 20 | the colour pass: the sky first (procedural, or the Colour gradient while the post chain runs), every visible item, ground contact shadows when shadow maps are off, then particles inside the frame | `sky`, `lit` (+ `SKINNED`, + a custom surface spliced in), `contactshadow`, `particles` |
| 21 | the opaque meshes' linear distance at half size, when ambient occlusion or depth of field runs | `lineardepth` |
| 22+ | the post chain, one view per pass, into an RGBA8 picture | `post` with each `rhi::PostSources()` surface |
| last | the read-back copy | (device) |

The colour pass is RGBA16F (linear light) when the post chain runs with the filmic tone curve, and multisampled when the
host asks (`RenderScene(..., samples)`; the editor and player ask for 4, as for the old renderers). Every pass program is
built when the renderer starts (`SceneRenderer::Init`): building a program runs a device frame, which must never cut a
scene's submission in two (that bug, and uniforms lost to a view's empty clear draw, were found by the pixel tests).

The material (`lit.okayshader`, the GL renderer's `kFrag` maths): base colour x vertex colour x picture with the picture's
own mip chain and import Filter / Wrap / anisotropy; normal, gloss, AO, metal-roughness and emission maps; per-slot
pictures (`MeshRenderer::slotTextures`, one draw per slot range as the GL renderer); unlit; the Standard shader's modes
(toon bands, gradient, fresnel, iridescent, hologram, posterize, velvet); hemisphere ambient; 16 lights with the GL
falloffs and cones, rectangle Area panels (3 x 3 points) and light masks (sun: tiled across the world; spot: fitted to the
cone); Blinn-Phong, metalness, sky reflection, rim glow, emission; fog; the sun's cascades and the local tiles with the GL
renderer's filter (blocker ring with Soft Edges, 12-tap Poisson disk turned per pixel, each tap a 2 x 2 bilinear compare
like the GL renderer's filtered depth compare); custom `.okayshader` surfaces (MeshRenderer Custom) spliced in with their
properties and pictures from `shaderParams`, rebuilt when the file changes; GPU skinning (the bind pose with four joints
per vertex in one buffer, the joint matrices through bgfx's `u_model`, at most 32 joints; bigger rigs deform on the CPU).

The frame's statistics (`Device::LastFrame`: draws, triangles, uploads and bytes, read-backs, texture memory, CPU and GPU
ms) and a GPU frame timer (`OkayRenderer::HardwareTimer`, whole frames from the API's timer queries) feed the benchmark.

## What is still not done

| Item | Old path that has it | State |
|---|---|---|
| Presenting without a CPU read-back (into the editor's / player's texture, or a swap chain) | GL (shared context), D3D11 (shared texture, swap chain) | **not done.** bgfx's OpenGL context is its own and does not share objects with the painter's; it would need the painter's context handed to bgfx (`PlatformData::context`) or a D3D11 shared texture. Every OkayRenderer frame is read back (one blit and `bgfx::read`) |
| Index buffers over shared vertices (fewer vertices to transform) | GL | every mesh is expanded to three vertices per triangle |
| GPU timing per pass (shadows, opaque, post) | GL, D3D11 (scopes) | whole frames only (bgfx's frame timer; per-view times need bgfx's profiler) |
| Hot reload of the SKINNED variants and the pass programs from `OKAY_SHADER_DIR` | - | lit and shadow reload; the variants and passes are built once at start |
| `Precompile` into the exporter; the editor watching `.okayshader` files | - | not wired (shader pipeline, PR #1566) |
| Direct3D 11 / 12, Vulkan, Metal | - | compiled (D3D with MinGW), never run here |
| Speed | - | on Mesa llvmpipe (a CPU rasterizer) 0.56-0.93 x the old GL renderer's frames per second (table below); not measured on a GPU |

## Deleting the old backends (stage 3, after the owner's Windows check)

Not done in this stage. What it needs, in order:

1. The owner runs the Windows release with OkayRenderer on (it is the default): editor Scene / Game views and the player
   on Direct3D 11, on a real GPU; then `OKAY_RENDERER=d3d12` and `vulkan`. Anything wrong is fixed first.
2. A Windows CI test like `rhi_d3d11`: `okay_renderer_gl`'s checks on bgfx's Direct3D 11 with WARP.
3. Presentation without read-back (above), or the owner accepts the read-back's cost.
4. One release with OkayRenderer as the default and the old renderers behind `OKAY_RENDERER=legacy` (rule 17: delete one
   release after the switch).
5. Then delete `GLRenderer*` (`GLRenderer.cpp`, `GLRendererPasses.cpp`, `GLRendererResources.cpp`, `GLRendererShaders.cpp`,
   `GLRendererInternal.hpp`, `GLRenderer.hpp`, `GLFunctions.hpp`), `D3D11Renderer*` and its HLSL headers, `D3D12Renderer*`,
   the RHI GPU devices (`RHI/GLDevice.cpp`, `D3D11Device.cpp`, `D3D12Device.cpp`, `VulkanDevice.cpp`, `MetalDevice.mm`) and
   the RHI passes only they use (`BloomPass`; `PostChain` and `ParticlePass` keep their sources and CPU gathering, which
   OkayRenderer uses: `rhi::PostSources`, `rhi::ParticlePass::AddScene`); the hosts' code paths for them
   (`editor/main.cpp` Render3DTexture / Render3DPassPixels GPU branches, `player/PlayerRun.cpp`'s renderer choice), the
   renderer selection in Build Settings, the bench backends `gl`, `d3d11`, `d3d12` (keep the baselines), and their tests
   (`rhi_gl`, `gl_post_alpha`, `gl_draw_order`, `gl_dds_upload`, `gl_texture_asset`, `gpu_frame_bench`, `d3d11_renderer`,
   `rhi_d3d11`, `d3d12_renderer`, `rhi_d3d12`, `rhi_vulkan`); `okay_renderer_gl` then compares with the software renderer
   and stored pictures instead of the old GL renderer. The software renderer stays (the fallback), and so do the 2D
   painters (the UI).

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
| 1 | Vendor bgfx / bx / bimg as our fork, the OkayRenderer API, isolation lint, backend choice with the software fallback, `OKAY_RENDERER`, the C interface, the scene path, editor and player behind the switch, tests | **Done** (#1564) |
| 1b | The `.okayshader` path to bgfx binaries for every target (lit, shadow and the engine programs) | **Done** (#1566) |
| 2 | The rest of the look: maps, shading modes, custom surfaces, local shadows, area panels, masks, contact shadows, sky, post chain, MSAA, particles, GPU skinning, statistics and GPU timing; benchmark parity with the old GL renderer; on by default | **Done on Linux / OpenGL** (this branch): all nine benchmark scenes close. Not done: presenting without read-back, per-pass GPU timing (above). Windows never run |
| 3 | The owner's Windows run; fixes; a WARP CI test; one release later delete the old backends (list above) | not started |

## Tests

| Test | What | Where it runs |
|---|---|---|
| `okay_renderer` | names and the request, the order per OS, `CheckCaps`, the shader container (written and read back), the scene programs built for GLSL, SPIR-V and MSL and the vertex layout, the software renderer requested (same picture as `RenderMeshesSS`), a backend the build lacks (refused with the reason, then software), the `OKAY_RENDERER` override and a bad value, the scene path end to end on Noop (items, cascades, casters, draws, no second upload), one device per process, a program without a build for the device's language refused, the C interface on Noop and on software | headless, every platform |
| `okay_renderer_gl` | bgfx's OpenGL on Mesa under Xvfb: the box scene against the software renderer and against the old OpenGL renderer's frame, the unlit colour exact, a red point light, the sun's shadow (on vs off), a picture, a transparent object; stage 2, each against the old OpenGL renderer's frame of the same scene: the procedural sky (mean difference 0.21), the whole post chain in HDR with bloom, grading, vignette, AO, depth of field and edge smoothing (0.11, 22 passes), MSAA x4 (0.00; partly covered edge pixels appear only with samples), particles inside the frame (0.14; the hidden puff stays hidden), spot and point light shadow tiles (0.99; 7 tiles; the floor behind the pillar darker), a rectangle area panel with a light mask on a spot (0.83), toon and gradient (1.41), a custom `.okayshader` surface (its property's colour exact), the frame statistics and the GPU frame timer | Linux with Xvfb (skips otherwise) |
| `okay_renderer_isolation` | `branch_lint.py bgfx` over the tree | everywhere with Python |

## Benchmark against the old OpenGL renderer (2026-12-05, stage 2, this machine)

`OKAY_RENDERER=gl okay-render-bench --renderer okayrenderer --samples 4 --size 320x180 --warmup 5 --frames 60` under Xvfb
(Mesa llvmpipe, a CPU rasterizer, a shared machine: times are rough), compared with `tests/render_bench/baseline/gl` by
`compare_runs.py`. `--samples 4` because the old GL renderer's target of "1 sample" is a 4-sample renderbuffer on llvmpipe
(`RenderbufferStorageMultisample` rounds up; checked in `okay_renderer_gl`): its baseline pictures are anti-aliased, and
OkayRenderer takes the count as asked. Draw calls and triangles are equal in every scene.

| Scene | Picture vs old GL (mean abs, pixels off by > 8) | FPS old GL / OkayRenderer |
|---|---|---|
| simple | 0.00, 0.00 % close | 25.1 / 17.6 |
| many_objects | 0.01, 0.03 % close | 3.4 / 3.1 |
| many_lights | 0.00, 0.00 % close | 32.8 / 18.4 |
| shadows | 0.00, 0.00 % close | 17.0 / 11.2 |
| terrain | 0.00, 0.00 % close | 7.5 / 5.6 |
| water | 0.00, 0.00 % close | 13.1 / 7.4 |
| particles | 0.00, 0.00 % close | 13.5 / 10.0 |
| post | 0.00, 0.00 % close | 17.3 / 10.6 |
| sky_fog | 0.04, 0.02 % close | 19.8 / 11.9 |

Before stage 2 (stage 1's run, 1 sample): post and sky_fog were 66-70 off with 72-99 % of pixels different, particles 23 %,
water 16 %, many_objects 19 %. Speed: OkayRenderer is slower on this CPU rasterizer (0.56-0.93 x); the frame is read back
every time and the shadow filter makes four compares per tap where the GL renderer's hardware compare does one. Not
measured on a GPU.

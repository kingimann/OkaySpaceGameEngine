# OkayRenderer: one rendering system on bgfx

> **What this is:** the design record and plan of OkayRenderer, the one rendering system the engine and editor will draw
> through, built on our fork of bgfx (owner, 2026-12-05). Internal record, not a guide.
>
> **Status:** stage 2 (2026-12-05, branch `claude2/okayrenderer-2`, on top of stage 1 = #1564 and the shader pipeline =
> #1566). OkayRenderer now draws everything the old OpenGL renderer draws in the benchmark scenes: the material maps, the
> shading modes, custom `.okayshader` surfaces, spot / point / area shadows, area panels, light masks, contact shadows, the
> sky, the whole post chain in HDR, MSAA, particles inside the frame and GPU skinning. All nine benchmark scenes are "close"
> to the old OpenGL renderer's pictures (table below). **The one renderer** in the editor and the player (owner,
> 2026-12-05: "i just want our main renderer no fall back"): when no GPU device starts (or it fails), OkayRenderer's own
> software backend draws, never the old renderers. `OKAY_RENDERER=legacy` brings the old renderers back as a temporary
> opt-in (a warning is logged), removed when OkayRenderer is finished (the finish line below);
> `OKAY_RENDERER=gl|d3d11|...|software` forces a backend. Stage 3 (branch `claude2/okayrenderer-3`): presenting without a
> read-back (window swap chains; the Direct3D 11 painter's texture as a trial), index buffers and instancing, per-pass
> timing, the shader tool chain (export precompile, hot reload of everything, the editor's file watch). Tested here on
> OpenGL only (Mesa llvmpipe under Xvfb); the editor's Scene view and the player's frame there are the same as the old renderers'. **Direct3D 11 / 12 have never run** (no Windows here): the owner's first Windows
> run is the real test. Nothing old was deleted (what deleting needs: the last section). Stage 4 parts 1 and 2 (section
> "Stage 4"): a CI job that runs the tests and the bench on Direct3D 11 / 12 with Windows' software adapter WARP (written,
> runnable on a branch by hand, never run yet), and shadow maps read with the hardware depth compare (same pictures, faster
> on every bench scene here).
>
> **Last checked:** 2026-12-06.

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
| `okr::SceneRenderer` | `SceneRenderer.hpp`, `SceneRenderer.cpp`, `assets/shaders/okr/lit.okayshader`, `shadow.okayshader` | A `Scene` drawn on a `Device`: visibility (`visibility::Build`), the sun's cascades (`PlanShadows`) in one depth atlas (views 0-3), the local light tiles (views 4-67), the screen shadows (68-69), the clouds (70-72), the colour pass (view 73), read-back (the views table under "The scene"). |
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

0. Whether OkayRenderer draws at all (`RendererWanted`): always (owner, 2026-12-05: "i just want our main renderer no fall
   back"). When no GPU backend starts, or one fails while drawing, OkayRenderer's own software backend draws
   (`EnvironmentConfig`: the software fallback is always allowed); the hosts never drop to the old GL / Direct3D renderers.
   `OKAY_RENDERER=legacy` (or `old`, `off`, `0`) gives the editor and player their old renderers: a **temporary opt-in,
   removed when OkayRenderer is finished** (the finish line: "Deleting the old backends" below). It logs a warning once.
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
| 0-3 | the sun's cascades in one depth atlas (`PlanShadows`; a cascade nothing in which moved is kept from the last frame and not drawn: the shadow cache, "Shadows: soft by distance, contact shadows, stable cascades, the cache"); in a ray-traced frame instead the trace passes: 0 see-through items' sun share, 1 sun shadow and occlusion, 2 mirror rays, 3 traced local lights | `shadow.okayshader` (`SKINNED` variant for GPU-skinned casters); a cut-out caster `shadow_cutout` (+ `SKINNED`; round 12); `raytrace` (+ `CUTOUT`) |
| 4-67 | spot / point / area light tiles, one view per tile (kept like the cascades when nothing in them moved), 4 x 4 atlas (8 x 8 with the light clusters when more than 16 tiles are wanted; one tile per spot, six cube faces per point / area light); in a ray-traced frame (at most 56 tiles then) 60-61 the water's normals and mirror rays (round 7, `kRtWaterNormalView`, `kRtWaterView`), 62-65 the sun's cascades for the volumetric fog only, and 66-67 the GI probes' rays and update (`kGIRayView`, `kGIUpdateView`) | `shadow`, `shadow_cutout`; `lit` `WATER` 2, `raytrace` MODE 1 `WATER`, MODE 4, `ddgi` |
| 68, 69 | the shadow tint maps (round 11, `kSunTintView`, `kLocalTintView`): what the see-through shadow casters let through of the sun (its cascades side by side) and of the local lights (their tiles), drawn into two regions of the lit program's data picture after every depth view, each face compared with the depth atlas; only in a frame with such casters ("Round 11"). Round 12: also the puffs of the particle systems that cast shadows, facing the light, and in a frame the rays may trace the cut-out casters (black where solid), in the sun's map | `shadow_tint` (+ `SKINNED`), `particles` `TINT` |
| 70 | in a ray-traced frame first the traces' smoothing (compute, `kRtResolveView`; view 4 until round 6); the opaque scene's full-size distances drawn before the colour pass, when contact shadows run (`kEarlyDistView`; the water and the volumetric fog reuse them that frame; copies of one mesh in one draw since round 7; kept from last frame when the camera and every opaque item are unchanged, editor speed round 3) | `rtresolve`; `lineardepth` (+ `INSTANCED`; + `CUTOUT` for a cut-out material, round 12) |
| 71 | the screen shadows (`kScreenShadowView`, round 6): per pixel the contact shadows toward the sun and the six strongest shadowed local lights (round 8: an RGBA32F picture, three lamps a channel; two lamps in RGBA8 where RGBA32F cannot be drawn), with last frame's AO carried to this frame's pixels, into the picture lit reads in its screenAo slot (this frame's: no lag) | `gtao` MODE 3 |
| 72 | the screen shadows' temporal smoothing (`kScreenShadowHistView`, round 7): last frame's smoothed picture read where each point was, clamped to this frame's 3 x 3 neighbourhood, blended in; lit reads this one | `gtao` MODE 4 |
| 73-75 | the volumetric clouds: shadow map, march, resolve (`Sky.hpp`, `PassOfView` "clouds") | `clouds` |
| 76 | the colour pass: the sky first (procedural, or the Colour gradient while the post chain runs), every visible item, ground contact shadows when shadow maps are off, then particles inside the frame | `sky`, `lit` (+ `SKINNED`, + a custom surface spliced in), `contactshadow`, `particles` |
| 77-79 | round 13: the alpha-blended items' weighted sums against the colour pass's depth (77 added up, 78 what they let through) and their composite over the colour target, then the particles (`kOitAccumView`, `kOitRevealView`, `kOitCompositeView`; "Round 13" (e)). Round 14: the alpha-blended particles go into the sums (`particles` with `u_pScreen.w`), the added-light ones after the composite; in a frame with glass mixed in too these views draw nothing (89-91 instead). Round 15: in a frame with water, only the part on the far side of the water's level (lit's `u_refract.w`, the particles' `u_pLights.z`; the near side in 106-108) | `lit` (`u_refract.y` 1, 2), `oit`, `particles` |
| 80 | the opaque meshes' linear distance at half size, when ambient occlusion or depth of field runs (`kDepthView`; before the copy since editor speed round 3) | `lineardepth` |
| 81-83 | the motion, surface and reflection-weight passes (`kMotionView`; round 8: the motion pass ends with the sky's motion, the camera's turning, where it drew nothing; round 12: the moving particles' own motion before it). Before the copy since editor speed round 3: they read nothing the colour pass writes | `motion` MODE 0, 1, 2 (+ `CUTOUT` for a cut-out material), `particles` `MOTION` |
| 84-88 | the opaque frame copied (and blurred) for the see-through items (`kRefractView`) | `post` copy surfaces |
| 0 (dispatches) | the FFT oceans of the visible Waters (section "Water"; one per distinct spectrum and time, up to 4): 16 compute dispatches each before the view's draws | `ocean` MODE 0, 1, 2 (compute) |
| 89-91 | round 14: in a frame whose glass (transmission) is mixed in any order, the weighted sums of the see-through items, the glass (reading the copy) and the blended particles, and their composite, after the copy (`kOitLateAccumView`, `kOitLateRevealView`, `kOitLateCompositeView`; "Round 14" (b)) | `lit` (`u_refract.y` 1, 2), `oit`, `particles` |
| 92 | the opaque scene's full-size distances for the water when view 70 did not draw them (`kWaterDistView`; the volumetric fog reuses them that frame) | `lineardepth` |
| 93 | the caustics atlas (`kWaterCausticView`, 2 x 2 tiles of 256 x 256, one per Water, each on its water around the camera) | `caustics` MODE 0 / 1 |
| 94-98 | round 15: in a frame with water and glass mixed in any order, the frame copied again after the far side's sums, so the water refracts the see-through things under it (`kWaterCopyView`) | `post` copy surfaces |
| 99 | the water surfaces (lit `WATER`), then the see-through items (`MeshRenderer::transmission`, `kTransView`); round 16: without "See-through in any order", the near side of the alpha-blended items (their far side is drawn at the end of view 76) | `lit` (+ `WATER`) |
| 100 | round 15: the water surfaces' distances, for the particles drawn over the water (their soft edge; `kWaterSoftView`) | `lineardepth` |
| 101-108 | round 15: the near side of the water's level: the frame copied once more for the glass there (101-105, `kOverCopyView`), then its weighted sums and their composite (106-108, `kOitOverAccumView` .. `kOitOverCompositeView`; without the sums, the particles over the water in 108) | `post` copy surfaces, `lit` (`u_refract.y` 1, 2), `oit`, `particles` |
| 109+ | round 13's subsurface blur (the widths picture, two passes) and bounced light (the diffuse colour, the gather, round 14's history, the apply), the SSR passes, the underwater pass (camera under a Water), the fog / GTAO passes, then the post chain, one view per pass, into an RGBA8 picture | `post` with each `rhi::PostSources()` surface, `underwater` |
| 109+ (in the chain) | the camera effects (section "Camera effects"): automatic exposure (three compute dispatches, then a multiply onto the frame), the Water surfaces' own motion into the motion picture just before motion blur (round 7), motion blur, the bloom's five halvings, four build-ups and its composite, the bokeh gather and composite, the look-up table and grain; each only when on | `exposure` (compute), `exposure_apply`, `motionblur`, `bloom`, `bokeh`, `finish` |
| (after the post chain) | the Water surfaces' own motion into the motion picture (round 6; its depth kept, so what is in front hides them), when TAA runs and motion blur did not draw it already | `motion` (`DEFORMED`) |
| (after the post chain) | TAA into the output's size (the history is the output's size; below full scale it upscales the drawn frame), then below full scale the adaptive sharpening, one view each ("Render scale and dynamic resolution") | `taa`, `sharpen` |
| the device's last views - 4 | round 16: the opaque scene's distances at 128 texels across for particles that collide with what the camera sees (`SeenDepthForParticles`, `PassOfView` "seen depth"; read back without waiting) | `lineardepth` |
| 120 | a reflection or light probe capture's face copy, in the capture's own frames (`ReflectionProbes.cpp`) | envlight picture pass |
| last - 2 | the occluders' small depth (`OcclusionCull`) | `lineardepth` |
| last - 1 | the present copy into a window or host texture (`PresentScene`) | `post` with a copy surface |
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

## Stage 3 (branch `claude2/okayrenderer-3`)

**Presenting without a CPU read-back.** `OkayRenderer::PresentScene(scene, vp, eye, w, h, clear, PresentTarget, ...)` draws the
frame as usual and then copies the finished picture (one full-screen draw with the `post` program and a copy surface) into
a target the device does not read back:

- **A window** (`PresentTarget::Kind::Window`, the native window handle: HWND, X11 window): a bgfx swap chain
  (`Device::CreateWindowTarget`, `bgfx::createFrameBuffer(nwh, ...)`, needs `BGFX_CAPS_SWAP_CHAIN`); `bgfx::frame` presents it.
  Used by `okay-render-bench --present window`; measured on Linux / OpenGL (Mesa) below.
- **A host texture** (`Kind::HostTexture`): the Direct3D 11 painter's own `ID3D11Texture2D` wrapped as a bgfx texture
  (`Device::CreateHostTarget`, `createTexture2D(..., _external)`), which needs the device started on the painter's
  `ID3D11Device` (`DeviceOptions::sharedDevice`, only ever handed to bgfx's Direct3D 11: `sharedFor`). The editor's Scene /
  Game views and the player's 3D frame use it with **`OKAY_RENDERER_DIRECT=1`** (Windows only, **a trial, off by default**:
  it has never run). Any failure goes back to the read-back for good (the editor after 5 failures, the player at once).
- **Not possible on Linux / OpenGL:** bgfx's OpenGL on Linux runs on EGL and only accepts an EGL context to share, while
  the painter's context is GLX; so the editor on Linux keeps reading the frame back.

The target is kept while the window / texture and the size stay the same. Rows: a host texture whose rows start at the
top is filled the right way up on a device whose pictures start at the bottom (`PresentTarget::topRowFirst`).

**Index buffers and instancing.** Each static mesh is uploaded once as its distinct vertices plus an index buffer
(`IndexCorners`: corners equal in every byte share one vertex; 16-bit indices up to 65535 vertices, 32-bit when the device
has them, else the expanded copy as before). Objects whose meshes are equal in every value (`meshhash::MeshFull`) share one
uploaded entry, even when each object holds its own copy of the mesh. The colour pass takes each run of consecutive items with
the same material (every material value and picture equal; the draw order already groups materials), groups the run by mesh
entry and draws each group as **one instanced draw** (`lit.okayshader` with `INSTANCED`: the object matrix as four
per-instance vectors, `i_data0..3`); only the order of opaque pixels at exactly equal depth inside one material can differ
from drawing one by one. The shadow views draw all static casters of one mesh as one instanced draw per view
(`shadow.okayshader` with `INSTANCED`). Skinned, deformed,
see-through, custom-shader and per-slot-picture items, and frames with ground contact shadows (their order matters), draw
one by one as before. Frame-wide values (lights, fog, shadow matrices) are set once per colour view instead of per draw.
Statistics: `SceneRenderer::Stats::colorDraws`, `shadowDraws`, `instancedDraws`, `instances`.

**Per-pass timing.** `Device::SetProfiling(true)` turns bgfx's profiler on; `FrameStats::viewTimes` then has, per view, the
CPU time to submit it and the GPU time from the API's timer queries (a frame or two late). `okr::PassOfView` names the
pass of a view: shadows, colour, depth, post, present, readback. The benchmark turns it on and writes `pass_ms` per scene.

**Shader tool chain.** The exporter precompiles every program into the game's `data/ShaderCache` and the player reads it
first (no compile at start); the pass programs and the `SKINNED` / `INSTANCED` variants reload with `OKAY_SHADER_DIR`; the
editor watches the project's `.okayshader` files and says "reloaded" or shows the error
(`docs/rendering/okay_renderer_shaders.md`, "Export" and "Hot reload").

Written from: the bgfx API documentation and headers (`bgfx.h`: `createFrameBuffer` with a native window handle,
`createTexture2D`'s `_external`, `PlatformData::context`, `setInstanceDataBuffer`, `Stats::viewStats`), Microsoft's Direct3D 11
documentation (sharing one device and its immediate context), and the engine's own read-back and Direct3D 11 painter paths.
The vertex de-duplication is an open-addressed hash table of our own (FNV-1a over the vertex bytes).

## Stage 4 (taken over from Claude 2's `claude2/okayrenderer-4`)

**Part 1: Direct3D on Windows' software adapter (WARP) in CI.** `DeviceOptions::softwareAdapter` (set by
`OKAY_RENDERER_ADAPTER=warp`) starts Direct3D 11 / 12 on DXGI's Microsoft Basic Render Driver (vendor 0x1414, device
0x008C) even when a GPU is present; a device asked for WARP that gets another adapter refuses to start, and the reason
names the adapter it got. `test_okay_renderer_gl` takes `OKAY_RENDERER_TEST_BACKEND` (`d3d11`, `d3d12`, ...): the same
pixel checks on that backend; the comparisons with the old OpenGL renderer run only where there is a display (`$DISPLAY`).
`tools/render_bench/check_backend.py` runs the bench on one backend and fails when the run did not draw on the expected
API (a software fallback fails), a scene has an error, or a picture is not "same" or "close" to
`tests/render_bench/baseline/gl`. CI: the Windows cross-compile also builds `test_okay_renderer.exe` and
`test_okay_renderer_gl.exe`; the job "OkayRenderer on Windows (WARP)" runs them and the bench on Direct3D 11 (required)
and Direct3D 12 (continue-on-error until it has been seen green). It runs with the full suite (nightly, on main, any
manual run) and alone on a branch: a manual run of CI with `pr_check_only` and `okayrenderer_warp` runs only the
cross-compile and this job, so a renderer branch is checked on Direct3D before it merges. Not on pull requests (they run
the cross-compile only, CLAUDE.md rule 6). The job has run (Direct3D 11: every check passes since run 47703580759).

**Direct3D 12 on WARP.** The Direct3D 12 steps ("not required yet": `continue-on-error`, so a failure leaves the job
green; they also write a warning, the failed checks into the run's summary page, and upload the test's log with the bench
pictures) first ran in run 48188614179 (2026-12-09, branch `claude/okayrenderer-r6`). bgfx's Direct3D 12 renderer is in
the MinGW build (`BGFX_CONFIG_RENDERER_DIRECT3D12=1`, the headers from `bgfx/3rdparty/directx-headers`) and started on
WARP (`renderer Direct3D 12, pci 1414:008c (WARP), depth 0..1, origin top-left`). Result: `test_okay_renderer_gl`
567 checks, **13 failures**; the bench **6 of 9 pictures DIFFERENT** (simple, shadows, terrain, water, particles, post;
many_objects, many_lights and sky_fog close). What failed looks like one kind: light missing where a shadow map is read
outside its first tile (a red point lamp lit nothing; a point lamp's soft shadow had no edge; no lamp glow in the fog;
the sun's shadow in the second cascade and beyond covered everything, so sunlit floors came out at the ambient level;
the probes baked on the GPU and the ray-traced picture compared against those shadow maps differed).

The cause found by reading bgfx (not yet confirmed by a run): the shadow atlases are drawn by views that each cover the
whole atlas with a scissor on their tile, and the first view clears the atlas once (`ViewDesc`: "the clear still covers
the whole view rectangle"). bgfx's Direct3D 11, OpenGL and Metal renderers clear the view's rectangle; its Direct3D 12
and Vulkan renderers clear the rectangle cut by the view's scissor (`renderer_d3d12.cpp` / `renderer_vk.cpp`:
`clearRect.setIntersect(clippedRect, viewScissorRect)`). So on Direct3D 12 only the first tile was ever cleared; the
other tiles kept the depth a new texture starts with (the log fits 0: nothing passes the depth test, everything
reads as in shadow). The fix is in our backend, not the fork (`BgfxDevice::SetView`): a view that both clears and has a scissor
gets no view scissor, and each of its draws carries the rectangle instead (`bgfx::setScissor`, one entry of bgfx's
per-frame rectangle table per view), the same way on every backend. **Unverified**: not compiled or run here (two other
builds were using the machine); OpenGL and Direct3D 11 take the same new path, so their required tests check the
mechanism, and the next WARP run shows what is left on Direct3D 12. Vulkan had the same fault and has never run.

Read for other Direct3D 12 differences, nothing changed: the tests and the bench pick the backend from
`OKAY_RENDERER_TEST_BACKEND` / `OKAY_RENDERER` and `check_backend.py --expect "Direct3D 12"` matches the device name the
run printed; the shader container already carries what bgfx's Direct3D 12 reads (the raw-buffer masks, the samplers'
dimensions); read-back, the origin and the depth range come from bgfx's caps and were right in the log. One thing to
watch if failures remain: bgfx's Direct3D 12 moves a buffer between "written by compute" and "read by a draw" only the
first time a set of bindings is used in a frame (its bindings are shared between draws with the same set), so a buffer
written by compute again later in the frame and read through the same set would be read in the wrong state.

**Part 2: the shadow compare sampler.** The sun's cascades and the local shadow tiles were read four depths per tap
(12 Poisson taps and the 6-tap blocker ring), compared in the program and blended: the GL renderer's filtered depth
compare written out by hand, 72 reads for a shadowed pixel. Now both atlases are compare textures (`texture shadowMap
compare;`, `sampleCompare`, docs/rendering/okay_renderer_shaders.md) bound with a less-or-equal compare sampler and
bilinear filtering (`SamplerDesc::compareLessEqual`): one hardware compare per tap, which compares the same 2 x 2 texels
at the same positions and blends them with the same weights, so the picture is the same. The depth targets were already
made with bgfx's compare flag; the binding no longer turns it off. Every backend bgfx drives has compare samplers
(OpenGL `GL_TEXTURE_COMPARE_MODE`, Direct3D comparison filters, Vulkan `compareEnable`, Metal `compareFunction`), so
there is no second path; the software renderer does not run programs. On Direct3D, Vulkan and Metal this is written and
checked as text (HLSL, MSL) and by our SPIR-V checker only, never run.

Measured on this machine (Mesa llvmpipe under Xvfb, `OKAY_RENDERER=gl okay-render-bench --renderer okayrenderer
--samples 4 --size 320x180 --warmup 5 --frames 60`, the machine shared with another build, load about 4.5 on 4 threads),
one run before and two after (frames per second; colour pass GPU ms, where the shadow filter runs):

| Scene | FPS before / after / after again | Colour pass GPU ms before / after / after again |
|---|---|---|
| simple | 22.1 / 24.1 / 24.3 | 10.5 / 7.9 / 7.9 |
| many_objects | 5.3 / 6.3 / 5.5 | 93.1 / 75.8 / 88.0 |
| many_lights | 29.8 / 38.3 / 40.6 | 5.6 / 4.8 / 4.6 |
| shadows | 16.1 / 20.5 / 20.9 | 18.3 / 11.9 / 11.8 |
| terrain | 9.7 / 10.6 / 10.8 | 45.2 / 40.8 / 40.3 |
| water | 12.3 / 13.9 / 15.0 | 36.2 / 30.2 / 28.6 |
| particles | 14.3 / 15.8 / 17.1 | 32.6 / 31.1 / 27.0 |
| post | 15.9 / 20.2 / 18.6 | 17.7 / 11.9 / 12.6 |
| sky_fog | 19.6 / 24.3 / 19.9 | 15.2 / 11.1 / 12.3 |

Faster or equal on every scene in both runs (the `shadows` scene 16.1 -> 20.5 fps, its colour pass 18.3 -> 11.9 ms); the
"shadows" pass itself (drawing the depth atlas, about 25-40 ms on llvmpipe) does not change, only the reading does.
Pictures: before against after, all nine "same" or "close" (largest pixel difference 1 except `sky_fog`, 7, which moves
between any two runs); against `tests/render_bench/baseline/gl`, all nine "close", the same mean differences as stage 3.
Not measured on a GPU.

**Part 3: speed against the old OpenGL renderer.** Paired runs on this machine (Mesa llvmpipe under Xvfb, the bench
settings above, scenes run in turn renderer by renderer, median of 5 rounds; this machine's times still move by 10-20 %
between rounds) showed OkayRenderer behind on 8 of 9 scenes. Turning things off one at a time (no shadows, small shadow
maps, no clears, a tiny picture) and sampling the call stacks found three causes, all fixed:

- **Depth with stencil.** `TextureFormat::Depth24` was bgfx's D24S8. Clearing only the depth of a depth + stencil
  buffer has to keep the stencil, and llvmpipe does that pixel by pixel; nothing here uses a stencil. The device now
  picks depth-only D24 where the device can draw into it and sample it, else D32F (bgfx's OpenGL lists D24 as not
  sampleable, so OpenGL gets D32F), else D24S8 (`BgfxDevice.cpp ToBgfx`).
- **One clear per shadow tile.** Each cascade and each local tile was its own view with its own clear, a scissored clear
  that llvmpipe cannot turn into a fast clear. Now every shadow view covers its whole atlas with a scissor on its tile
  (`ViewDesc::scissor*`, new), only the first clears, and the tile's projection is folded into the draw
  (`AtlasTileClip`: x' = x / cols + (2 col + 1) / cols - 1, y' likewise from the top), so each draw lands on the pixels the
  tile's own viewport gave it. Removing the clears entirely took `simple` from 29 to 14 ms in a test run.
- **Animated meshes.** A mesh that changes every frame (the water scene's waves) was hashed, expanded, de-duplicated
  (`IndexCorners`) and uploaded again each frame: a tenth of that scene's frame. After 3 changing frames in a row it
  gets its own entry refilled with plain corners (`SceneRenderer::MeshFor`, `MeshLink::changeRun`).

| Scene | Old GL | OkayRenderer before part 3 | after |
|---|---|---|---|
| simple | 62.0 | 37.0 | 61.2 |
| many_objects | 7.6 | 8.6 | 9.6 |
| many_lights | 59.0 | 54.6 | 57.6 |
| shadows | 47.1 | 27.5 | 46.0 |
| terrain | 18.5 | 14.4 | 19.1 |
| water | 36.4 | 23.0 | 29.1 |
| particles | 31.4 | 23.0 | 28.4 |
| post | 39.7 | 27.9 | 38.0 |
| sky_fog | 51.4 | 33.8 | 47.7 |

(Frames per second. "Before" is from a paired run of the same kind with the three changes switched off by a temporary
switch, since removed; the other two columns from the final paired run.) OkayRenderer is now faster on every scene than
before part 3. Against the old renderer it is ahead on `many_objects` and `terrain`, and within 1-4 % on `simple`,
`many_lights`, `shadows` and `post`, which is less than this machine's noise. It is **still behind on `water` (about
20 %), `particles` (about 10 %) and `sky_fog` (about 7 %)**, so parity is not reached. The stack samples there are
inside the GL driver: the main thread waits for llvmpipe's rendering at the MSAA resolve, and llvmpipe runs vertex work
on that thread. What makes OkayRenderer's share of that work larger is not found yet; a GPU (not a CPU rasterizer)
may also order these differently. **Left for later** (owner, 2026-12-06: "Forget about speed. We can fix that after"):
what a second look found before it stopped, at 64 x 36 so the pixel count drops out: the gap is in `lit`'s fragment
work, not in uploads or draws (a stripped `lit` through `OKAY_SHADER_DIR` ran water at 50 fps against 29; the sun's
shadow filter is about 4 ms of it); not the cause: one sample instead of four, the Poisson offsets written as selects,
a new vertex buffer per frame for the animated water (a dynamic buffer refilled in place gave the same time), the
filter looping over four cascades (two passes gave the same time). Pictures: all nine "close" to `tests/render_bench/baseline/gl`, with the same
differences as before; the pixel tests unchanged (local shadow tiles against the old GL renderer still 0.99).

**Part 4: culling and LOD (plan and first slice).** What exists already, shared by every GPU renderer
(`Render/Visibility`, feature map 2.8.4): the camera's frustum test per object (bounding sphere / box), occlusion against
Occluder components (a 160 x 90 CPU depth buffer), the LOD Group component (levels made by our own simplifier,
`Optimize/MeshSimplify`, chosen per camera by distance or screen size with hysteresis, a cull distance), static and
dynamic batching, and per shadow view the light's frustum test per caster (`Frame::ShadowCaster`). OkayRenderer's
instanced runs are built from these lists, so an instance the camera or the light cannot see is already left out (the
plan's "cull per instance inside an instanced run" exists). What "GPU culling and LOD" adds on top, in this order:

1. **Shadow LOD** (done, below): casters draw one LOD level coarser than the camera's.
2. **Small casters per cascade:** a caster whose bounding sphere covers less than about a texel of a cascade is left out
   of that cascade (its shadow could not show); the cascade's `texelWorld` is known. Pictures checked against the bench
   baseline before it is on.
3. **LOD for every imported mesh:** the import makes the levels (the simplifier exists) so scenes without a hand-made
   LOD Group get them; instancing then groups per level, as it already groups per mesh.
4. **Hierarchical depth occlusion:** last frame's depth as a mip chain of maxima (a full-screen pass on the device), each
   object's box tested against it on the CPU from a small read-back one frame late (no stall); this replaces the Occluder
   components' CPU depth buffer where the device can do it. Written from the hierarchical-Z papers (Greene, Kass, Miller
   1993) and the API documentation.
5. **Culling on the GPU:** the same test as a compute pass writing an indirect draw list (`bgfx::dispatch`, indirect
   buffers) where the backend has compute; the CPU path stays for the others.

Slice 1, shadow LOD: `visibility::ShadowLodBias()` (default 1; 0 turns it off) makes `Frame::ShadowCaster` return the
LOD Group's level one coarser than the camera's (clamped to the last level; a caster outside the camera's frustum counts
as level 0; a forced level, a skinned or a character mesh keeps its own). It is the shared rule, so the old OpenGL
renderer's shadows follow it too. Measured in `okay_renderer_gl` (144 spheres with generated LOD Groups and the sun,
OpenGL on llvmpipe): 96,816 triangles per frame with the camera's levels, 54,360 one level coarser; 30-33 ms against
23-28 ms per frame in three runs; picture mean difference 0.87 (17 of 19,200 pixels off by more than 40, at shadow
edges). The nine bench scenes have no LOD Group, so their pictures and times do not change (`check_backend.py` PASS).

**Part 5: textures (compressed, cube, streamed).** The one place OkayRenderer was behind the renderers it replaces: the
old OpenGL and Direct3D 11 renderers upload a .dds picture's BC levels as they are, OkayRenderer took RGBA8 only.

- **Formats in `okr::Device`** (its texture block in `Device.hpp`): `TextureFormat` gains BC1, BC2, BC3, BC4, BC5, BC6H
  (unsigned half floats, bgfx's BC6HU) and BC7; `Device::CreateTextureLevels(desc, levels, count)` makes a texture of any
  colour format from its levels (one, or the whole chain), 2D or cube. `Caps::textureFormats` (sampled natively),
  `emulatedFormats` (bgfx decodes them to RGBA8 on the CPU when the texture is made: its fallback for an API without the
  format) and `cubeFormats`; `TextureFormatUsable`. A block format whose top level is not a multiple of 4 is refused on
  every backend (Direct3D would); `TextureLevelBytes`; the chain length is `optimize::FullMipCount` (Optimize/MipBudget.hpp, reused).
- **DDS pictures in the scene** (`Textures.hpp`, `PlanDdsUpload`): the same data the OpenGL renderer uploads
  (`gputex::Source`: a .dds file, or the compressed copy a picture's `compress` import setting asks for) and the same rule
  (`gputex::PlanUpload`: compressed where the device samples it natively and the size is a multiple of 4, else every
  level decoded on the CPU by our own decoder). No second DDS loader. A file whose chain stops early gets its last levels
  made from its smallest (our mip filter, our BC encoder), since a bgfx texture has one level or all of them.
- **Cube textures:** six faces (+X, -X, +Y, -Y, +Z, -Z, rows from t = 0), each with its levels; `texture env cube;` and
  `sample` / `sampleLevel` with a direction in `.okayshader` programs for every target
  (`docs/rendering/okay_renderer_shaders.md`). For the PBR / IBL work (environment and irradiance maps).
- **Partial mip residency** (`okr::TextureStreamer`, used by `SceneRenderer` for every picture it draws): each frame every
  picture a visible object uses is given to the texture streaming planner (`tex::StreamPlanner`, Texture/Stream.hpp, which
  extends `optimize::PlanMips`) with the object's box (the point nearest the camera, its longest side) and how often the
  picture repeats across it (the mesh's UV extent times the larger `tiling`; world units for triplanar). The planner picks
  the base level from the on-screen size, keeps the total under a budget (512 MB, `OKAY_TEXTURE_STREAM_MB`) and holds finer
  levels back beyond an upload cap per frame (32 MB, `OKAY_TEXTURE_STREAM_UPLOAD_MB`; a picture with nothing on the device
  is never held back, so frame one is complete). A safety margin of one level sharper than the estimate (`mipBias -1`).
  The picture is made again from its kept CPU levels when its base level changes: bgfx cannot start sampling a texture at
  a later level, so a texture of the smaller size with the rest of the chain replaces it. A picture no visible object used
  for 300 frames is planned as unseen (only its smallest levels); a picture asked for only by name (particles, a custom
  surface's own pictures) stays whole. On by default; `OKAY_TEXTURE_STREAMING=0` turns it off. Stats:
  `SceneRenderer::Stats::streamedTextures`, `compressedTextures`, `textureRemakes`.

Measured here (Mesa llvmpipe under Xvfb, `okay_renderer_gl`): every format BC1-BC5, BC6H and BC7 is native on llvmpipe
(none emulated); each solid block samples as our own decoder's colour (BC7 exactly). A 64 x 64 BC1 / BC3 .dds on a box
stays compressed on the device and draws with a mean difference of 1.91 (no pixel off by more than 40) from the same top
level decoded on the CPU and uploaded as RGBA8, 2.90 from the uncompressed picture, and 2.15 from the old OpenGL renderer's
frame of the same file (2.16 for the RGBA8 picture: the renderers' usual difference). Streaming: a 256 x 256 picture on a
1-unit box 60 units away is resident from level 6 only, and the frame is the same as with every level (mean 0.00); at 1.5
units level 0 is back in one frame; an upload cap of one byte holds the second picture back a frame; a 64 KB budget keeps
it from level 2. Direct3D 11 / 12, Vulkan and Metal: compiled or written only, never run (the WARP job will run the same
pixel checks). Not measured on a GPU. Not done: the C interface (`OkayRendererC.h`) has no compressed or cube textures
yet; .dds files with BC6H, BC7 or cube faces are not read (the DDS reader refuses them).

**Geometry streaming (the plan; built since in stage 6 piece 1).** What existed then: `WorldStreamer` (a grid of cell prefabs loaded and unloaded around a
target, decided by `optimize::StreamingGrid`, made a few objects a frame through the asset streamer), and OkayRenderer
uploads a mesh the first time it draws it and forgets meshes not drawn for 300 frames. So cells already stream through
OkayRenderer; what is missing, in this order: (1) an upload cap per frame for meshes, like the texture cap (a cell's
meshes now all go up in the frame they first show); (2) uploading a loaded cell's meshes and pictures before they are
visible (the streamer knows the cells in flight), so the cap never shows as pop-in; (3) dropping by a memory budget
instead of only by age; (4) the LOD levels of item 3 of part 4 streamed like mip levels (coarsest first). Each needs the
cell-load hook from `WorldStreamer` into `SceneRenderer`; not started.

**Part 6: temporal anti-aliasing and screen-space reflections** (`ScreenEffects.hpp`, `assets/shaders/okr/motion.okayshader`,
`taa.okayshader`, `ssr.okayshader`; owner: "Forget about speed. We can fix that after", so the cost is measured, not
fought).

- **Anti-aliasing mode** (`SceneRenderer::Screen().antiAliasing`, `OKAY_ANTIALIAS=taa|msaa|edge|host|off`): **`Temporal`
  is the default** (owner rule 17, new features ship on; the coordinator's decision 2026-12-06): one sample, MSAA off.
  `Msaa` at least 4 samples, no edge smoothing; `EdgeSmoothing` one sample and the post chain's edge smoothing (the chain
  runs for it); `Host` what the frame was before TAA (the host's MSAA count, the scene's FXAA box); `Off` one sample. The
  history is kept per view (up to 4): one renderer draws the editor's Scene and Game views in turn, so each frame's camera
  picks the view whose last view-projection is close and of the same size (else the least recently used view starts
  afresh), with its own history, last camera and last object matrices.
- **Motion vectors.** The shading language has one colour output, so instead of a second target of the colour pass a
  second geometry pass (`motion.okayshader`, like the linear depth pass; `lit.okayshader` untouched) writes each opaque
  surface's screen motion (this frame's position under this frame's matrices minus its position under the last frame's
  view-projection and the object's last model matrix, both without the jitter), its distance from the camera, and it is
  rasterized with the jittered matrix so its pixels line up with the frame. Static, moving and camera-moving surfaces are
  exact; GPU-skinned meshes keep last frame's joint matrices per view (`ViewState::joints`, `u_mPrevJoints`), so an
  animated limb has its own motion: an arm swinging 5 degrees a frame under TAA is 9.6 away from its frame without
  anti-aliasing (13.7 when the joints were left out in a trial run) and leaves no ghost. (Since the jitter is undone in the
  resolve the test judges it against a 16-sample reference instead: 8.6, against 15.9 without anti-aliasing.) Meshes deformed on the CPU
  (dual quaternion or big rigs, Characters) draw the motion pass with `DEFORMED`: each corner carries its world position
  of last frame (kept per view, `ViewState::corners`; a changed corner count starts again), so their motion is the
  vertices' own: the same arm skinned on the CPU is 7.1 away (24.1 without the kept positions in a trial run). Transparent objects and the sky
  have none (zero).
- **Jitter.** `Halton(index, base)` (the radical inverse, ours), `TaaJitter`: bases 2 and 3 over 8 frames, -0.5..0.5
  pixel; `JitterMatrix` moves clip x / y by a multiple of w, put in front of the colour pass's view-projection (the sky,
  the meshes, particles, contact shadows; not the shadow maps or culling).
- **Resolve** (`taa.okayshader`), on the finished display picture after the post chain (RGBA8; the post passes never
  write into the history): the history read where the pixel was last frame (the motion of the nearest surface in the
  3 x 3 neighbourhood), clamped into the neighbourhood's YCoCg box, dropped when it comes from outside the picture or on
  the first frame, blended with weight 0.9; the new frame sharpened first by an unsharp mask (`TaaSettings::sharpen`,
  0.25). Two history targets, ping-pong; it starts again on a size change. **The new frame is read with its jitter
  undone** (owner report of 2.904.0.976, "the models flicker"): at full scale each pixel reads the drawn frame bilinearly
  at its own point (`uv + jitter`), so the part of the new frame blended in each frame does not step back and forth by
  the jitter. Its 3 x 3 neighbourhood (the clamp's box, the sharpening, the motion) stays the drawn pixels read at their
  centres: read at the de-jittered points they are bilinear mixes, the box narrows and clips the history of thin things
  (a 1-pixel line settled at 0.84 of its 16-sample brightness instead of 1.0, the courtyard's clear coat lost 11 levels).
  The thin line also checks the de-jitter's sign: undone the wrong way in y it settles at 0.89 (and fails 7 other checks).
  **Traced reflections that come and go on Direct3D 11 (open; found with PR 1720, 2026-12-12):** on WARP the traced
  reflections in `okay_renderer_gl` (the courtyard's mirror image of the sail, the traced water's red block) are lost or
  kept depending on what the run drew before, while OpenGL keeps them. Not TAA and not this change's engine code: a
  bisect against main found that main's engine fails the water too once the fast-turn check runs before it, and that
  neither the anti-aliasing mode, the camera, the frame size, ray tracing in that block, the mesh content nor the frame
  count is the cause. The fast-turn check therefore runs after the traced water step; the cause has an issue of its own.
  Before, a still edge changed by 10.1 grey levels a
  frame and, in a fast turn (about 15 pixels a frame, the editor at 12 FPS) where little history is kept, each frame's
  error changed by 110 a frame against 71 without anti-aliasing: TAA made edges flicker more than none. Now 4.9 and 68
  (`okay_renderer_gl`, 64 x 64, llvmpipe). On the owner's own scene (448 objects, the Scene view camera, 640 x 360) the
  pixels changing by more than 8 levels between two frames of a still camera went from 0.25 % to 0.09 % (4-sample MSAA:
  0 %). Measured and not kept: the Catmull-Rom filter for that read (tried twice; with the neighbourhood at the pixels'
  centres: the thin line overshoots to 218 against 201.5, a still edge 6.05 against 4.89, the fast turn 76 against 68,
  worse than no anti-aliasing's 70.5, the still box's edges 13.5 against 11.7 from the reference; clear coat 183.7
  against 182.4); no sharpening (0.06 % still, the
  fast turn worse); keeping more history in fast motion (smears: 1.7 against 1.1 from the reference).
- **Screen-space reflections** (`ssr.okayshader`, `SsrSettings`; **on by default**, `OKAY_SSR=0` turns it off): a second
  run of the motion program (`MODE 1`) writes each surface's world normal, a third (`MODE 2`) the weight `lit.okayshader`
  gives its sky reflection, by lit's own rule (kk = reflK + (1 - reflK)(1 - n.v)^5 with reflK = max(reflectivity,
  metalness), f0 = mix(1, colour, metalness)), times a fade by the roughness the gloss implies. For each such pixel the
  view ray reflected about the normal is marched (40 steps over 30 world units) through the motion pass's distances; a
  point behind the surface seen there by less than 0.6 units is a hit, refined by four halvings. **SSR and lit share the
  reflectivity:** where the ray hits, what it hits takes the place of lit's sky term (colour + weight x (hit - sky in that
  direction), the sky gradient lit uses); where it misses, lit's sky term stays, so nothing is counted twice. With lit's
  sky reflection off (no skybox) a hit is mixed in by the same weight. Faded near the picture's edges and where the ray
  turns back to the camera. **Rough surfaces blur** (`ssrblur.okayshader`): the frame is copied at half and quarter size
  with a tent blur, and each hit reads the sharp frame or those copies by the width of the reflected cone (roughness x 0.6
  x the ray's length, in pixels at the hit's distance), blended between levels; MODE 1 stores the roughness for it, and
  the weight now fades only the roughest (1 - 0.7 roughness^2). Measured: the cube's mirror image has a soft edge of 0
  pixels on the mirror and 4 on the half-rough floor; redness at the hit point 210 / 159 / 19 (mirror, half rough,
  roughest) against -58 with SSR off. With TAA the march starts at a different
  offset each frame and the history smooths it. Before the post chain. Approximations: the weight uses the geometric
  normal and the material colour (no normal, gloss, metal-roughness or albedo maps), and in the filmic path without the
  post chain the sky term is replaced in the encoded colour, not in linear light. Since physically based light, `MODE 2` is
  lit's own environment weight (the split sum with multiple scattering) and the subtracted term is the environment cube's
  prefiltered level for the surface's roughness, read as lit reads it ("Physically based light").
- Views: the motion, surface and weight passes, SSR, then the post chain, then TAA, all from view 81 on (`kPostView`; the views table under "The scene").
- **Pictures:** `tests/render_bench/baseline/gl` is the old OpenGL renderer's pictures, which has neither TAA nor SSR, so
  it is not replaced: `check_backend.py` compares like for like (`OKAY_ANTIALIAS=host`, `OKAY_SSR=0` unless the caller
  sets them; 9 of 9 close). With the real defaults every bench scene moves, from TAA alone (mean 0.4-5.5 against the
  4-sample MSAA baseline; SSR changes none of them: no bench material reflects). `okay_renderer` and `okay_renderer_gl`
  pick the host's mode with SSR off for their comparisons with the CPU and old OpenGL renderers, and check the defaults in
  their own steps. No stored picture was changed.

The resolve reads the history through a Catmull-Rom filter (nine bilinear reads; one bilinear read softened a moving
picture frame after frame), clamps it by variance (the neighbourhood's mean plus or minus 1.25 standard deviations, inside
its min / max: min / max alone let the bench's many small moving objects smear), and keeps less history at high speed
(down to half the weight at 16 pixels a frame).

Measured (Mesa llvmpipe under Xvfb, machine shared with other builds, times move 20-50 % between runs):
`okay_renderer_gl` at 64 x 64: a still box after 32 TAA frames is 23 away from a 16-sample reference on its edge pixels
(68 without anti-aliasing); with the camera moving 3.5 pixels a frame 52 (68); a box moving 1.5 pixels a frame leaves no
background pixel brighter than 24 behind it. TAA 16.6-21.0 ms a frame against 13.3-18.6 ms without (the motion pass and
the resolve, 2-5 ms here). SSR at 96 x 72: 23.9 against 23.3 ms in one run, 29.1 / 24.8 in another (the motion and surface
passes and the march; the noise is as big as the cost at this size). The bench with `OKAY_ANTIALIAS=taa` (320 x 180, against
its 4-sample MSAA default): faster on 5 of 9 scenes here (no 4-sample target on llvmpipe; `many_objects` 3.4 -> 5.1 fps),
slower on `many_lights` (32.8 -> 26.8: its 400 separate draws are drawn twice, the motion pass is not instanced) and
`simple`; pictures differ from the MSAA baseline as expected (mean 0.6-5.3; `many_objects` the most: hundreds of objects
a few pixels wide under an orbiting camera). Not measured on a GPU or at a full-screen size.

**Answers to the open texture items (part 5), not built:**

- *The C interface for cube and compressed textures* (**built**, `OkayRendererC.h`): `okr_create_texture_levels(r, desc,
  levels, level_count)` with `okr_texture_desc { width, height, format, cube, linear, clamp }` and `okr_texture_level { data,
  bytes }`, `okr_format_usable(r, format, cube)` and `okr_texture_level_bytes(format, w, h)`; the format numbers
  (`OKR_FORMAT_RGBA8 = 0, RGBA16F = 1, BC1 = 4 ... BC7 = 10`) are `okr::TextureFormat`'s (a static assert keeps them so);
  depth formats are refused; the device's refusals come back through `okr_last_error`. Tested on Noop in `okay_renderer`
  (sizes, usability, a BC1 chain, an RGBA8 cube, the refusals).
- *BC6H, BC7 and cube textures in the DDS reader* (**built**, `Texture/Dds.hpp`): DXGI 95 (BC6H unsigned; 96, signed,
  is refused), 98 / 99 (BC7, sRGB) and cube maps (the caps2 flags with all six faces, or the DX10 header's TEXTURECUBE;
  `DdsImage::faces` 6, `mips` face after face, `Levels()`) are read and written as they are; a cube with missing faces,
  cut off anywhere or not square is refused. OkayRenderer uploads BC6H / BC7 pictures natively where the device takes
  them (`PlanDdsUpload`; with no picture asset, the streamer reads the file itself) and makes cube maps with
  `CreateDdsCube`. There is no CPU decoder for BC6H / BC7 (it needs the BPTC partition and anchor tables from the format's
  specification, which wait on the owner's approval, rule 19a): the CPU paths (the picture asset, the software renderer,
  the old renderers' decode fallback) refuse those files with that reason (`DdsLevelToRGBA8`'s `why`). A cube map used
  as a material's picture shows its +X face.

## Stage 5: GPU-driven rendering (compute, indirect draws, culling on the GPU)

The owner (2026-12-06): features first, speed after; this stage builds what culling on the GPU needs, then the culling.
In order: (1) compute and indirect draws in `okr::Device` and a `compute` stage in the `.okayshader` compiler, (2) small
casters out of a cascade, (3) occlusion against last frame's depth (Hi-Z), (4) culling in a compute pass that writes
the indirect draws, (5) LOD levels made at import.

**Piece 1: compute and indirect draws (done).** The `.okayshader` compiler takes compute programs
(`docs/rendering/okay_renderer_shaders.md`, "Compute programs") and emits GLSL, HLSL, MSL and SPIR-V for them; the bgfx
container writer and reader take compute containers ('C', with Metal's workgroup size and Vulkan's buffer entries);
`BuildProgram` makes them and the shader cache keeps them. `okr::Device` (its own block in `Device.hpp`) gains
`GetComputeCaps`, `CreateComputeProgram`, compute buffers (vec4 arrays, also usable as per-instance data with
`SetInstanceBuffer`), indirect buffers, `SetComputeBuffer`, `Dispatch` and `SubmitIndirect`; `BgfxDevice` maps them to
bgfx's dynamic vertex buffers with compute access, `createIndirectBuffer`, `setBuffer`, `dispatch` and the indirect
`submit`. Checked on Linux, OpenGL on Mesa llvmpipe: `okay_renderer_gl`'s new step runs a compute pass that places 16
quads in a buffer and writes one indexed draw command per quad (instance count 1 for the even ones, 0 for the odd ones,
first instance = the quad's record), then one indirect draw reads both; all 16 quad centres are right. Direct3D 11 / 12
(HLSL through `D3DCompile` with `cs_5_0`), Vulkan and Metal are written and checked as text or by our SPIR-V checker
only: unverified until the WARP job runs this step on Direct3D. The first WARP run (Direct3D 11) drew only 2 of the 8 kept quads: our HLSL
reads the indirect buffer as a raw buffer (`RWByteAddressBuffer`), but the containers did not set bgfx's raw UAV mask, so
bgfx bound its typed view. The Direct3D compute containers now set the indirect buffers' bits (`MakeStageBinary`). Not
yet run again on WARP. The same bug probably hit GPU shadow caster culling there; its check passed because 4 cm pebbles
hardly change the picture. The second WARP run (47703580759) passed every Direct3D 11 pixel check (135 / 0, quads 16 of 16); its
bench against the GL baseline had 5 of 9 scenes DIFFERENT, all with small mean differences (0.19 to 2.19) and the bad
pixels spread with the scene's edges (many_objects, 2,000 small objects: 12.5 %; simple, 6 objects: 0.5 %). Read as
rasterisation, not bugs: Direct3D and OpenGL cover edge pixels differently (rasterisation rules, the 4x multisample
positions), and shadow edges move by a texel with them. The triangle counts in that log (393k against 124k) are the
stored baseline's, taken with the old OpenGL renderer before instancing and shadow LOD; OkayRenderer on OpenGL counts
the same 124k as Direct3D. Two changes follow: the depth targets now take 32-bit float before 24-bit (OpenGL already did;
Direct3D took D24, so its shadow precision differed), and `compare_runs.py` reports the bad pixels away from edges ("flat
bad") and the bad share of 8 x 4 regions, with `--edge-tolerant` ("close (edges only)": flat bad <= 1 % and mean <= 3),
which `check_backend.py` uses for every backend but OpenGL. OpenGL keeps the strict check. The 65-light baseline
picture's hash in `baseline/gl/results.json` now matches the retaken picture. WARP run 47734141458 then
had many_lights at 1.19 % flat bad: an edge was found by brightness alone (more than 24 between neighbours), and in that
dark scene with coloured props on a green floor a large part of the outlines have the same brightness on both sides
(18 % of its picture is a colour edge that the brightness test missed; 2 % in many_objects and shadows). A pixel is
now on an edge when some channel steps by more than twice the tolerance (16) to a neighbour, in either picture: an edge
like that can make a pixel bad when half its samples move. The limits are unchanged (1 % flat, mean 3). Checked with the
GL baseline: a whole picture moved by one pixel is 10.9 % bad but 0.04 % flat ("close (edges only)"), the lower half 12
levels brighter is 27.5 % flat (DIFFERENT), and the 16-light against 65-light pictures stay DIFFERENT (38 % flat). A
DIFFERENT picture now also lists its six worst flat pixels with their colours in both runs. Unverified on Direct3D
until the next WARP run: whether many_lights' flat pixels were those colour edges is my reading, not seen.

**Piece 2: small casters out of a cascade (done).** A sun caster whose bounding sphere is narrower than
`SceneRenderer::SmallCasterTexels()` texels of a cascade (default 1; 0 keeps every caster) is left out of that cascade:
its shadow there would be under one texel, which the filter cannot show. Local light tiles keep every caster.
`Stats::smallCastersSkipped` counts them. Measured in `okay_renderer_gl` (2,500 pebbles of 4 cm on an 80 m floor, the
sun's three cascades, OpenGL on llvmpipe): 2,962 caster draws with every caster, 522 with the rule (2,440 left out),
142.9 against 80.9 ms per frame, the pictures identical (mean difference 0.000). The nine bench scenes have no caster
that small: `check_backend.py` PASS, 9 of 9 close.

**Piece 3: occlusion against an earlier frame's occluders (done).** Each frame, the items covering at least
`SceneRenderer::OccluderScreenSize()` of the view height (15 %) draw their distance into a 160 x 90 picture (the linear
depth program), read back without stopping the frame (`Device::StartRead` / `FinishRead`, new). When it arrives, a frame
or two later, it is loaded into the engine's `OcclusionBuffer` (`LoadInverseDepth`, new: 1 / distance, each pixel the
farthest of its 3 x 3 neighbours so a partly covered pixel hides nothing), and items whose box is behind it in the view
it was drawn with (`OcclusionBuffer::Test`, 2 % depth margin) are left out of the colour pass. They still cast shadows.
1 / distance is never above 1 / view depth, so the test can miss a hidden item but never hide a visible one; an item that
has just come into view shows when the next picture arrives. It runs in frames with at least
`OcclusionMinItems()` (256) visible items, and after a test that hides less than 1 / 20 of them it rests
`OcclusionRestFrames()` (30) frames: bgfx's read-back waits for the GPU on OpenGL and Direct3D, so a view with nothing in
front pays for one occluder pass in 30 frames. A picture is tested only in frames of the view it was drawn for (the
same size and `SceneRenderer::SameView`, the view-slot rule): the editor draws several views through one renderer (the
Scene view, the Game view, a camera preview, `viewport.screenshot`), and another view's occluders left the Scene view's
meshes out on some frames, a flicker in big scenes (fixed 2026-12-11; `okay_renderer_gl` draws a front and a back view
in turn and checks the front one loses nothing). Measured in `okay_renderer_gl` (a 40 m wall, 400 balls behind it, 20 in
front, OpenGL on llvmpipe): 418 items drawn without it, 45 with it (373 left out), 61.9 against 49.3 ms per frame, the
pictures identical. The bench scenes have no big occluders: `check_backend.py` PASS, 9 of 9 close; in paired runs of
`many_objects` and `many_lights` the difference was inside this machine's noise. Not done here: the hierarchy on the GPU
(a mip chain of maxima) and the test in a compute pass; that is piece 4.

**Piece 4: the sun's casters culled in a compute pass that writes the indirect draws (done).** Until now the CPU tested
every caster against every cascade (`Frame::ShadowCaster` per object and view) and copied the kept copies' matrices into
each instanced draw. Now `SceneRenderer::GpuCastersPrepare` gathers the frame's instanceable sun casters once (the rules
without the frustum, `Frame::ShadowCasterAnyView`, new; indexed static meshes; skinned, deformed and expanded meshes stay
on the CPU path), uploads their matrices, bounding spheres and mesh groups, and dispatches `assets/shaders/okr/cull.okayshader`
into view 0 before cascade 0's draws: a reset pass writes each cascade's command per mesh group with no instances, then
one invocation per caster tests it against each cascade's frustum and the small-caster rule (the CPU path's own tests) and
adds it with `addInstance` (new in the language: an atomic add on a command's instance count, returning the copy's place:
GLSL `atomicAdd`, HLSL `InterlockedAdd` on a raw buffer, MSL `atomic_fetch_add_explicit`, SPIR-V `OpAtomicIAdd`, checked
by our SPIR-V checker) and writes its matrix there. Each cascade then makes one indirect draw per mesh group
(`GpuCastersDraw`). Compute buffers can now hold records of up to 4 vec4 (a matrix per instance). It runs where the device
has compute and indirect draws and the frame has at least `GpuShadowCullMin()` (64) such casters; `GpuShadowCulling()`
turns it off. Checked in `okay_renderer_gl`: the pebble scene (2,501 casters in 2 mesh groups) draws the same picture as
the CPU path (mean difference 0.000); the nine bench scenes stay close to `baseline/gl` (`check_backend.py` PASS). Speed:
on llvmpipe the "GPU" is the CPU, so this moves work between CPU threads: the pebble scene was 73.4 against 62.4 ms (the
GPU path slower there), paired bench runs of many_objects, shadows, terrain and post were inside the noise of a machine
loaded by other builds (load 7 on 4 threads). Not measured on a GPU, where the gain is expected; Direct3D, Vulkan and
Metal unverified.

**Piece 5: LOD levels made at import (done).** `ImportModelScene` gives every imported mesh of at least
`lodMinTriangles` (2,000) triangles an LOD Group made by our simplifier (`LODGroup::Generate`: 100 / 50 / 25 / 10 %),
with no cull distance (an imported object only gets coarser, it never vanishes). Skinned and blend-shape meshes and
meshes that already have one are left alone. The model's sidecar turns it off (`set generateLods 0`) or moves the
threshold (`set lodMinTriangles N`). Visibility then picks the level per camera and the shadow passes one coarser
(piece 2's neighbour, `ShadowLodBias`). Checked in `import_settings_real`: a 3,200-triangle grid gets 4 levels (the first
coarser one 1,600 triangles), a 2-triangle one none, and both sidecar keys work; twelve model reader tests unchanged;
the bench scenes stay close (`check_backend.py` PASS).

**Volumetric fog and light shafts** (`VolumetricFog.hpp`, `assets/shaders/okr/volfog.okayshader`, `volfog_atlas.okayshader`,
`volfog_apply.okayshader`; on top of stage 5's compute). Where the scene's fog is on and the device has compute, the fog is
a froxel grid instead of lit's analytic fog (which stays the fallback, and is turned off in lit for frames the grid
draws): `ScreenSettings::fog` (`VolumetricFogSettings`), on by default, `OKAY_VOLUMETRIC_FOG=0` goes back.

- **The grid:** 32 x 18 cells across the view, 48 depth slices spaced exponentially from 0.5 to the fog's own far distance
  (linear fog: its end; exponential and height fog: where 2 % of the light gets through, at most 200), in a compute buffer.
- **Scatter pass** (compute, one invocation per cell): the fog's density at the cell's centre (linear fog becomes the
  density that leaves 2 % at its end and is zero before its start; exponential; height fog thinning above its height) and
  the light it scatters: the fog colour (so with no lights it is exactly the analytic fog), the sun through its shadow
  cascades (`sampleCompare` on the cascade atlas in a compute program: cells in a shadow scatter no sun, which makes the
  light shafts) with a Henyey-Greenstein phase (g 0.5), and up to 8 point / spot lights in range, each through its shadow
  tiles where it casts shadows (the local atlas the lit program reads: a spot's one tile, a point light's cube face the
  cell lies on; measured: the fog under a plate that shades half a spot's cone 2.1 against 17.1 beside it, 17.1 on both
  sides with the lamp's shadows off), times `lightStrength` (0.35).
- **Integrate pass** (compute, one invocation per column): front to back, T *= exp(-density x length), L += T x light x
  (1 - exp(-density x length)); each slice keeps (L, T) at its far edge.
- **Atlas:** the cells go into an RGBA16F picture (slices side by side) by one instanced draw of one-texel quads whose
  per-instance data is the compute buffer itself (no trip through the CPU).
- **Apply:** before the post chain, each pixel's distance (its own full-size linear depth pass: the post chain's half-size
  one left halos at near edges) picks the two slices around it; frame x T + L. Pixels with nothing drawn (the sky) are left
  alone, as the analytic fog does. With the filmic curve the frame runs through the HDR chain so the fog is added in
  linear light before the curve, as lit adds its analytic fog (without that the first test differed by a mean of 22).
- Unlit surfaces get the fog too (lit's analytic fog skips them); every other difference from the analytic fog is the
  light it scatters.

Measured (Mesa llvmpipe under Xvfb, `okay_renderer_gl`, 96 x 64): with the lights' scattering at 0 the grid draws the
analytic fog's picture (mean difference 0.06, no pixel off by more than 40); the sun straight down with a roof over the
left half: fog luma 46.9 under the roof and 160.2 in the sun (the analytic fog: 10.0 on both); a point light lights the fog
around it (centre 90 66 36 against 7 7 10 without it, the far corner unchanged); 45.8-47.1 ms a frame against 21.9-23.0
with the analytic fog at this size. The bench's `sky_fog` scene (320 x 180): 35.0 -> 21.8 fps, the picture changes (mean
9.9 against the baseline: the sun's scattering, warm haze towards the sun), so `check_backend.py` compares with
`OKAY_VOLUMETRIC_FOG=0`. Not measured on a GPU. Direct3D, Vulkan, Metal: the compute programs are checked as text and by
our SPIR-V checker only.

Fixed on the way (in the merged stage 4 part 3 code): a static mesh could be taken for an animated one when a new mesh
object got a freed one's address in the frames after (a scene replaced by another), so it lost its index buffer and the
GPU caster culling left it out; a change now counts towards "animated" only when the mesh keeps its arrays.


## Stage 6: streaming, many lights, more shadowed lights

**Piece 1: geometry streaming (done).** The plan (stage 4 part 5 on `local/okr-tex`) in four parts, all in the
existing mesh cache (`SceneRenderer::MeshFor`, keyed by the mesh's content):
(1) **an upload cap per frame**: `SceneRenderer::MeshUploadCapBytes()` (32 MB) of new vertex and index data per frame;
a mesh whose upload would go over it waits for a later frame (the first upload of a frame always goes; once the cap is
spent the rest are not even hashed). `Stats::meshUploadBytes`, `meshDeferred`.
(2) **coarse LOD levels first**: while an object's full mesh waits, a coarser level of its LOD Group that is already
resident (or fits) is drawn instead, coarsest first (`Stats::lodFallbacks`).
(3) **a memory budget with eviction**: `MeshBudgetBytes()` (512 MB); at the end of a frame the entries not used for the
longest time (never one used this frame) are dropped until the cache is under it (`Stats::meshEvicted`,
`meshResidentBytes`).
(4) **loaded cells first**: `WorldStreamer` puts the root of each cell it finishes loading into
`WorldStreamer::LoadedCellRoots()`; the renderer takes them and, with what is left of the frame's cap, uploads their
meshes (coarsest LOD levels first, then the full mesh) before they come into view (`Stats::meshPrefetched`).
Checked in `okay_renderer` (Noop): 30 new spheres with a cap of 4 meshes: 4 drawn and uploaded in the first frame, all
30 after 8 frames; two LOD rocks with a cap of one full mesh draw a coarser level first, then the full one; a budget of 3
meshes drops 34 entries when the camera looks away (3,143,808 to 281,016 bytes); a loaded cell's 6 meshes are uploaded
behind the camera and draw with 0 uploads when it turns round. Also the mesh-cache fix from `local/okr-tex` (a change
counts toward "animated" only when the mesh keeps its arrays) with a test that frees a mesh and reuses its address 5
frames running (0 animated). Measured in `okay_renderer_gl` (OpenGL on llvmpipe, 400 new meshes, about 29 MB, appearing
at once): no cap, worst frame 271.0 ms (all in 1 frame); a 4 MB cap, worst frame 242.9 ms, all in after 5 frames. The
gain is small here because llvmpipe's upload is cheap next to its drawing; not measured on a GPU. Bench scenes:
`check_backend.py` PASS, 9 of 9 close.

**Piece 2: clustered lighting, past 16 lights (done).** Where the device has compute, `assets/shaders/okr/cluster.okayshader`
cuts the camera's view into 16 x 9 tiles times 24 depth slices (exponential between near and far) and, one invocation
per cluster, lists the lights whose sphere (range, plus a rectangle panel's half diagonal, plus 1 % and 1 cm) is not wholly
outside one of the cluster's six planes (the four side planes come from the view-projection's rows, the ends from the
depth along its forward axis, so any projection works); a directional light is in every cluster. lit's new `CLUSTERED`
define fetches the lights from the `lights` buffer (8 records per light, the fixed list's eight uniforms) and loops over
its pixel's cluster's list only; the per-light shading is the same code, only the fetch changed. Up to 1,024 lights a frame
(`SceneRenderer::kMaxClusterLights`), up to 32 per cluster (the first ones in the light list). The pass runs in view 0,
before every view that reads it. lit and its SKINNED / INSTANCED / custom-surface variants are built CLUSTERED when the
cluster program builds (`SceneRenderer::ClusteredLighting()`, on; `OKAY_RENDERER_CLUSTERS=0` turns it off to compare);
without compute, or if the device refuses the CLUSTERED lit, lit takes the first 16 lights as before
(`Stats::lightsDropped` counts the rest). The exporter precompiles both forms. New in the shader language: read buffers in
vertex / fragment programs (`okay_renderer_shaders.md`). Checked: `okr_shaders` (lit CLUSTERED with every variant and
surface in every target, the cluster program, read buffers, the cache); `okay_renderer` (40 lights on Noop: all 40 kept);
`okay_renderer_gl` (OpenGL on llvmpipe): 16 lights draw the same picture with clusters as with the fixed list (mean
difference 0.000); 160 lights: all 160 shade with clusters (mean brightness 129.3 against 113.9 with the fixed list's
16). Bench: `many_lights` (65 lights) now shows all of them, so its GL baseline picture was taken again; the other eight
scenes stay close. Speed: "Known, for later" below. Written from Olsson, Billeter and Assarsson 2012 ("Clustered
Deferred and Forward Shading") as an idea; the code is our own. Direct3D, Vulkan and Metal unverified.

**Which lights a capped list keeps (2026-12-07).** The fixed list took the first 16 lights in scene order, so in
`many_lights` the sun (the 65th light) was dropped wherever there is no compute. Now `ChooseLights` (ShadowSetup.hpp)
chooses for every capped list, the same rule everywhere: the fixed list's 16, the clusters' 1,024 (and, by their order,
each cluster's 32) and the local shadow tiles (`PlanShadows`' `importance`). Directional lights come first; a local light
counts for its brightness x reach^2 / (reach^2 + distance^2), a thousandth of that when its reach misses the view; a light
kept last frame counts 1.25 times as much, so lights do not pop in and out as the camera moves. The older OpenGL and
Direct3D 11 renderers keep their first-16 rule (they are being retired). Checked in `light_shadows`: 64 lamps and the sun
last: the sun is kept and first, every kept lamp is nearer than every dropped one, and a 3 m camera move changes no
choice (2 changes without the memory of last frame). `okay_renderer_gl`: 160 lamps on the fixed list are 115.2 bright
against 113.9 with the first 16. Pictures: with clusters the bench is unchanged (many_lights the same, bit for bit); the
fixed list's many_lights (`OKAY_RENDERER_CLUSTERS=0`) is now the sun and the 15 nearest lamps, still DIFFERENT from the
65-light baseline (mean 2.13, against 52.4 with the first 16). No test compares the fixed list's picture with a stored one:
the WARP job runs Direct3D 11, which has compute. The volumetric fog's 8 point / spot lights follow the same rule
(`VolumetricFog::ChooseLights`: ChooseLights over the frame's point and spot lights, with the fog's own memory of last
frame), not the first 8 in the list; checked in `okay_renderer`: the sun is left out, the nearest lamps and a spot win over
far lamps listed first, and a small camera move keeps the same eight.

**Piece 3: more lights cast local shadows (done).** With the light clusters, every light (not only the first 16) may cast
spot / point / area shadows, and when the casting lights want more than 16 tiles the local atlas grows from 4 x 4 to
8 x 8 tiles (`PlanShadows`' new `maxLocalGrid` and `maxLocalLights`; `ShadowPlan::localGrid`) at the same tile size,
at most 4096 texels wide (the tiles halve only if they must): up to ten shadowed point lights instead of two. lit reads
the grid from `u_localAtlas.w`, and with `CLUSTERED` the tiles' matrices from the lights buffer (after the lights), so
the fixed list's 16 `u_localMatrix` uniforms stay as they were. The local tiles now take views 4-67, so the colour pass
moved to view 68, the linear depth to 69 and the post chain to 70+ (the probe captures' face copy, which ran in view 40, moved to view 120: in view 40 it ran before the colour pass and
copied the previous face) (`CheckCaps` asks for 128 views; this bgfx has
4096). The old OpenGL and Direct3D 11 renderers call `PlanShadows` with the old values, unchanged. Also in the shader
compiler: a read buffer no stage reads takes no texture stage, and the 16-stage limit is checked once the stages are
known (lit's plain form with a 3-texture surface keeps its room). Checked in `okay_renderer_gl` (OpenGL on llvmpipe): five
shadowed point lamps beside five pillars: 30 local tiles with the clusters, 12 with the fixed list; the floor behind the
farthest pillar 165 against 201 (in its lamp's shadow only with the clusters). The local-shadow step against the old GL
renderer (7 tiles) is unchanged; bench `check_backend.py` PASS, 9 of 9 close. The bigger atlas is 4096 x 4096 depth
(64 MB at 32 bits) only while more than 16 tiles are wanted.

**With physically based light (merged later):** lit has 13 samplers (the environment and two reflection probe cubes, the
light data picture, the screen AO), so with the two light buffers a surface with three pictures (the engine's
`terrain.okayshader`) needs 18 stages, past bgfx's 16. Such a surface is built without `CLUSTERED` (`CustomFor` tries
the clustered program first, then the plain one, with a warning) and lit's plain form then reads at most the fixed
list's 16 lights and only the first 16 local shadow tiles (a light whose tile lies past them is unshadowed there). The
export precompile marks those surfaces' `CLUSTERED` variants optional. Lit's own plain and clustered forms fit (13 and
15). The volumetric fog reads the local atlas by its tiles per side too (4, or 8 with the clusters) and gives a light its
shadow only when its tiles are among the first 16.

## Ray tracing (branch `local/okr-rt`, 2026-12-07)

The owner's list had "Ray tracing: Later"; with "Keep expanding the renderer" and "Forget about speed" (features first),
it is built now. bgfx exposes no hardware ray tracing (no DXR, no Vulkan ray queries), so this is **hybrid ray tracing
through compute buffers and ordinary programs, on every backend with compute**: rays are walked in our own shader code.

**The scene for the rays (`RayTracing.hpp`, `RayScene`).** A two-level hierarchy, rebuilt only where something changed:
one tree per distinct mesh (by its positions and triangles; copies share it) in the mesh's own space, which is the
physics `TriMesh`'s tree (median split, at most 4 triangles a leaf; reused, not a second builder), and one tree over the
frame's objects, built again only when an object was added, removed or moved, with the surface area heuristic over 12
binned centroids per axis. Both are laid out depth first with "escape" records (the node after a subtree), so the walk
needs no stack: a box hit goes to the next node, a miss to the escape; an object leaf moves the ray into the object's
space (its world-to-local rows; the ray's t stays the same) and walks that mesh's tree, keeping one value, the top-level
node to come back to. Everything is one array of vec4 records (node: min + escape or first triangle, max + triangle
count; triangle: three corners; object: three world-to-local rows, its tree's records, flags, its albedo) uploaded as
one compute buffer: all of it when a mesh came or went, only the top level when something moved, nothing when the
scene stood still. The CPU walks the same array the same way (`RayScene::Trace`), which is how the GPU's answers are
checked. The objects are the frame's shadow casters wherever they are (`ShadowCasterAnyView`), so shadows and
reflections can come from outside the view.

**The passes.** When a frame traces, the sun's cascades are not drawn: their views take the rays instead. View 1 draws
every visible opaque item again with `raytrace.okayshader` MODE 0: per pixel, three shadow rays in a cone toward the sun
(its half angle 0.27 degrees plus 2.3 degrees x the sun's Soft Edges; a golden-angle spiral turned per pixel by
interleaved gradient noise) and one ambient-occlusion ray (cosine-weighted, `RayTracedOcclusion()` metres, 1 m). View 2
draws the smooth, reflective items (metallic, specular or reflectivity above 0.01 and a roughness under 0.6) with MODE 1:
one mirror ray, shaded where it hits as albedo x (sun x N.L x a shadow ray toward the sun from the hit + ambient). View 3
runs `rtresolve.okayshader` (compute): the shadow and the occlusion smoothed over 5 x 5 pixels at about the same
distance (cross-bilateral), two records per pixel written into the buffer lit already reads its light clusters from
(after the lists; a buffer of its own without the clusters, so lit needs no new texture stage: it has none to spare with
a 4-texture surface). lit's `RAYTRACED` define reads its pixel's records and, where the traced distance is its own,
takes the traced sun visibility instead of the shadow map, multiplies the ambient by the occlusion and puts the traced
reflection in place of the prefiltered environment (fading back to it as roughness rises from 0.2 to 0.6). A pixel whose
distance does not match (a transparent object in front) keeps the plain light. The walk is one loop of at most 4,096 steps
per pixel shared by its rays (the language's loop limit); a ray still walking then counts as open sky.

**Reflections and SSR.** This branch has no screen-space reflections, so the traced reflection is a standalone pass for
every reflective pixel. When SSR comes, it slots in front: SSR first, and MODE 1 only for the pixels whose screen-space
ray missed (the reflection target then holds SSR's hits and the traced fill-in; lit's mix is unchanged).

**On by default** (owner rule 17) wherever the device has compute and the frame's distinct meshes hold at most
`RayTracingTriangleBudget()` triangles (1,000,000); over it, or without compute, the frame takes the shadow maps quietly.
`OKAY_RAYTRACING=0` when the renderer starts, or `SceneRenderer::RayTracing() = false` at any time, gives the shadow maps
back. `Stats::rayTraced`, `rtInstances`, `rtTriangles`, `rtMeshesBuilt`, `rtTopRebuilt`, `rtUploadRecords`,
`rtReflectors`, `rtOverBudget`. The exporter precompiles lit `CLUSTERED, RAYTRACED` (plain, SKINNED, INSTANCED, custom
surfaces), both trace modes with SKINNED, and the resolve. Per-pass timing counts views 1-3 as "shadows" (they are
the sun's shadow views in a traced frame).

**Checked** (Linux, OpenGL on Mesa llvmpipe under Xvfb): `okay_renderer` (CPU): 60 turned and scaled objects of three
meshes (672 triangles, 3,460 records), 2,000 random rays: the packed walk's nearest hit, any hit and shadow-only hit are
the brute force's for every ray (0 wrong; 25.8 nodes a ray on average, 162 at most); the same frame again uploads
nothing, a moved frame only the top level; over the budget nothing is traced. `okay_renderer_gl`: the GPU's walk
(MODE 2, one camera ray per pixel, 96 x 72, 40 objects) against the CPU's: 1,710 hits each, 0 pixels differ in hit,
object or distance (28 steps a ray on average); traced sun shadows against the shadow maps on a box and a ball: mean
difference 0.43 of 255, the box's shadow 160 against 163, the open floor 227 both; a 5 m post under a low sun with
Soft Edges 1: the edge's 10-90 % blur 0.10 m at its foot, 0.275 m 4.8 m along its shadow (hard at contact, softer with
distance); a mirror floor shows a red box that is above the top of the view (red over green by 29 in the reflection,
none without the rays); the floor beside a box 181 with traced occlusion, 192 without, the open floor 192 both. The
steps before these take the shadow maps (`RayTracing() = false`): they test the shadow maps and compare with the old
OpenGL renderer. Pictures (outside the repository): a large showcase step draws three scenes at 960 x 540 with the rays
on and off when `OKAY_TEST_SHOTS` is set.

**Cost** (llvmpipe: the "GPU" is the CPU, so these are not GPU numbers). At 160 x 120 the traced frame was faster than the
shadow-map frame (31.9 against 42.3 ms: no cascades to draw); at 960 x 540 it was slower, about 200-270 ms against 70-95 ms
(four rays per pixel walked in a fragment program, a mirror ray per reflective pixel, a second draw of every visible item
twice). Memory: 16 bytes a record; a 100,000-triangle mesh is about 5.6 MB (3 records a triangle, about 1 node pair per 2
triangles), two RGBA16F pictures and their depth at the frame size, two records a pixel for the results. The nine bench scenes (320 x 180, 4x MSAA, one
run each, ray tracing on against off, a machine loaded by other builds): simple 25.7 / 34.7 fps, many_objects 3.6 / 5.9,
many_lights 11.1 / 24.1, shadows 18.7 / 20.0, terrain 4.1 / 7.9, water 9.4 / 12.5, particles 17.9 / 17.1, post 12.3 /
14.6, sky_fog 24.0 / 20.1. The trace passes draw every visible item one by one (no instancing yet: many_objects 3,771
draws against 30), which is the first thing to fix for speed. **Bench pictures:** with the rays on, 6 of 9 scenes are
DIFFERENT from `baseline/gl` (the shadows' edges and the occlusion change on purpose); with `OKAY_RAYTRACING=0` all nine
are close. `check_backend.py` therefore runs the bench with `OKAY_RAYTRACING=0` (the baseline is the old renderer's look;
`--raytracing` keeps them on); the traced pictures are checked by `okay_renderer_gl` instead. No baseline picture was
retaken.

**Round 2 (same branch, 2026-12-07): the gaps closed.**
1. *The trace passes are instanced.* Copies of one static mesh (the colour pass's rule: not skinned, not deforming, not
   batched) are grouped by their mesh entry and drawn in one draw each with raytrace's `INSTANCED` variant (the copies'
   matrices as per-instance data, as lit's). `Stats::rtDraws`, `rtInstancedDraws`. The bench's many_objects scene: 25 draws a frame with the rays on (was 3,771),
   29 without; its frame rate with the rays on went from 3.6 to 4.5 fps (5.7 with them off). Checked: 400 crates trace in
   2 draws (1 instanced); without the traced occlusion the picture is within a mean of 6.24 of the shadow maps' (soft
   traced edges against the maps' filter on many small objects).
2. *Meshes skinned on the GPU are in the ray scene.* Each frame such a mesh is skinned on the CPU for the rays (the
   palette's linear blend, the SKINNED programs' maths) and handed to `RayScene::AddDeforming`, which builds its tree once
   from the first pose (the physics `TriMesh`, now keeping each triangle's source index) and afterwards only refits it:
   the triangles' corners and normals are written again and every box is grown or shrunk around them, walking the
   depth-first nodes backwards so children are done before their parent. The upload then starts at that mesh's records
   (`DirtyFirst`), not at 0. New triangles (another mesh) build it again. `Stats::rtDeforming`. Skinning on the GPU into a
   buffer (a compute pass) is the next step once the device can read a compute buffer as vertices of a draw and the CPU
   copy shows up in a profile; it is not done.
3. *Masks per ray.* An instance's flags now say which rays see it: 1 shadow rays (it casts shadows), 2 reflection and
   camera rays. Every opaque object is in the ray scene (`visibility::Frame::OpaqueAnyView`, new: `ShadowCasterAnyView`
   without the cast-shadows switch), so an object that casts no shadow still shows in reflections. *See-through items get
   the sun's traced shadow:* they are drawn with MODE 0 into a target of their own in view 0 (the nearest per pixel); lit
   uses that record when its pixel's distance is the see-through surface's (no occlusion, reflection or traced local
   lights for them).
4. *Better reflected hits.* A triangle is now 6 records: its corners, then its vertex normals, with the three uvs in the
   w's. A hit is shaded with the blended vertex normal (no facets on round meshes), its material's base-colour picture
   from an atlas (each picture box-filtered once to a 64 x 64 tile of a 1024 x 1024 RGBA8 texture, made when a picture is
   first seen: up to 256 pictures; the material's tiling and offset in the instance's records; one bilinear tap, no
   mips), and the frame's first 16 lights from the light clusters' `lights` buffer (lit's falloff and spot cone; no
   shadows for them at the hit). A texture array would avoid the atlas's fixed tile size, but the device has no array
   textures yet (`TextureDesc` has 2D and cube only), so the atlas is the portable path. `Stats::rtPictures`.
5. *Traced shadows for spot and point lights.* Up to `RayTracedLocalLights()` (4) of the lights the shadow plan gives
   tiles to, in its order, have their shadows traced instead: MODE 3 shoots one ray per light per pixel toward a point
   of a disk of the light's size (from its Soft Edges) in view 3; their tiles are not drawn, and lit reads the smoothed
   visibility from the third record by the light's slot (`u_rtLocal`). Area lights and lights past the budget keep their
   tiles. `Stats::rtLocalLights`.

The views of a traced frame: 0 see-through items (and the clusters' compute pass), 1 opaque items' sun and occlusion,
2 reflections, 3 local lights' shadows, the resolve in view 4 (the first local tile's view: after 0-3, before the colour
pass); four records per pixel now.

**Merging onto the branch with TAA, SSR, clusters and PBR** (the plan of round 2; done in round 3 below).
- *TAA history:* the trace passes turn their sample pattern per pixel with interleaved gradient noise from `fragcoord`
  only, so the pattern is still. With TAA, add the frame index to the noise (rotate the cone and the occlusion ray by a
  golden-ratio step each frame) and let TAA's history accumulate: the resolve's 5 x 5 spatial filter can then shrink to
  3 x 3, or the shadow / occlusion records can be blended with the previous frame's, reprojected with TAA's motion and
  rejected where the distance (record 0's z) changed. The hook is `RayTracingDraw` (a frame index in `u_rtScene.w`, unused
  outside MODE 2) and `rtresolve.okayshader` (a history buffer bound beside `rtOut`).
- *SSR:* SSR goes first; the reflection pass (MODE 1) then runs only for pixels whose screen-space ray missed: give
  raytrace MODE 1 SSR's hit mask as a texture and skip the mirror ray where it hit (or keep both and let lit prefer
  SSR's hit). lit's mix of the reflection into `envS` is unchanged.
- *Clusters:* already here (the results live after the cluster lists; the reflected hits read the `lights` buffer).
- *PBR:* already here (lit's GGX `envS` is what the traced reflection replaces).

**Round 2 checked** (Linux, OpenGL on llvmpipe): `okay_renderer` (CPU): a deforming 512-triangle sheet over 5 frames,
1 tree built and 4 refits, 1,500 rays: 0 differ from testing every triangle; a refit uploads from that mesh's records
(5,534) instead of 0; a ball that casts no shadow is seen by reflection rays and not by shadow rays; on a sphere the
blended normal is 28x closer to the true one than the flat one. `okay_renderer_gl`: a block skinned on the GPU and posed
3 m away shadows the floor under its pose (166) and not under its bind pose (230); a second pose refits (0 trees built);
a non-caster above the view shows red in the mirror (+54); a see-through panel is darker under a slab (141) than in the
sun (180); a white box with a green picture is green in the mirror, and a lamp in front of it brightens its reflection
(green 140 to 172); a point lamp's shadow behind a pillar is traced with 0 tiles drawn (6 with the maps), 182 against
182. Bench pictures with `OKAY_RAYTRACING=0`: 9 of 9 close. Bench frame rates with the rays on / off (320 x 180, 30
frames, loaded machine): simple 25.0 / 22.9, many_objects 4.5 / 5.7, many_lights 12.5 / 23.5, shadows 15.5 / 24.2,
terrain 4.6 / 9.8, water 6.0 / 15.7, particles 18.8 / 19.0, post 12.2 / 17.2, sky_fog 16.5 / 20.6. Large showcase
pictures (960 x 540): 180-380 ms a frame traced against 50-95 ms with the maps here.

**Not done after round 2 (known gaps; round 3 closed GPU skinning, glossy reflections and the temporal denoise):**
shadows of local lights at reflected hits; local-light shadows and
occlusion on see-through surfaces; normal maps and texture mips at reflected hits; more than 4 traced local lights or
area lights; MSAA edges read the nearest pixel's traced value. Direct3D 11 /
12, Vulkan and Metal: unverified (written and compiled only); not measured on a real GPU.

**Round 3 (same branch, 2026-12-07, with stage 6's TAA, SSR, clusters and physically based light merged in).**
1. *Temporal denoise.* The trace passes turn their noise every frame (`u_rtFrame.x`: the frame times the golden ratio,
   fractional part, added to the interleaved gradient noise). rtresolve.okayshader keeps a history: two buffers of one
   packed record a pixel (sun and occlusion, distance, reflection, local shadows; see the memory line below), swapped
   every frame. Each pixel finds where it was last
   frame with last frame's view-projection (with its TAA jitter) and takes that history only if the distance from the
   eye there matches (a point hidden last frame starts again). The history is clipped to this frame's 3 x 3 neighbourhood
   (mean plus or minus 3 standard deviations, plus 0.05; Salvi 2016's variance clipping), then `RayTracedHistory()` (0.85)
   of it is kept. With history the spatial filter shrinks from 5 x 5 to 3 x 3. A new scene (address and name) or a new
   size starts the history again. 0 turns it off.
2. *Glossy reflections.* MODE 1's ray is spread over a cone around the mirror ray, half-angle roughness squared x 1.2,
   with a new direction each frame. It is still one ray a pixel a frame: the resolve smooths the reflection over a window
   that grows with roughness, and the history adds up the frames. lit fades the traced colour to the environment only
   above roughness 0.8 (smoothstep 0.8 to 1); items rougher than 0.95 are not drawn into the pass.
3. *SSR first.* When SSR is on, ssr.okayshader `MASK=1` writes its hit mask after the SSR pass. The reflection pass reads
   last frame's mask (reprojected with last frame's view-projection) and skips the pixels SSR hit; lit keeps SSR there.
   `Stats::rtSsrMask`.
4. *GI in the volumetric fog.* The fog has no harmonics grid to write into (it never read one), so the traced probes
   go to it directly: volfog reads the probes buffer (`u_vfGi*`), and each froxel's in-scattered light is scaled by its
   probes' mean radiance. In a traced frame there are no sun cascades, so the probes' first ray goes to the sun and its
   share of hits is stored in the probe; the fog uses that for the sun when it has no cascades. (Since the courtyard test the
   sun's cascades are drawn for the fog in traced frames, "All of it together".)
5. *Skinning on the GPU for the rays.* rtskin.okayshader (compute) replaces the CPU copy. MODE 0 runs once a triangle:
   it blends each corner by its four joints' matrices (the same sum as the SKINNED programs) and writes the triangle's
   records into the ray scene buffer. MODE 1 then refits the tree one depth at a time from the deepest: a leaf's box is
   made from its triangles' corners, an inner node's from its children's boxes made by the dispatch before. Two box
   buffers swap between depths, so no pass reads what it writes (Direct3D 11 cannot load four floats from a read-write
   buffer). The tree is built once from the bind pose; the mesh's box over every pose is the bind box moved by each joint.
   Fixed tables go up once; only the palettes go up each frame. A mesh with a leaf of more than 64 triangles stays on the
   CPU path. `RayTracedGpuSkinning()` or `OKAY_RT_GPU_SKIN=0` switch back. `Stats::rtGpuSkinned`, `rtSkinDispatches`.

**Round 3 checked** (Linux, OpenGL on llvmpipe under Xvfb; `okay_renderer_gl` 337 checks): a still scene's flicker (the
mean change of a pixel from one frame to the next) 0.089 without history, 0.012 at frame 2 and 0.009 at frame 12 with
it. A box moved 2.5 m: the floor where it was is 224 (open floor 226), no trail. Glossy: red in the mirror 199 / 146 / 13
at shininess 2000 / 60 / 2, the reflection's edge 5 / 21 / 29 pixels wide. SSR first: SSR gives the on-screen ball
(green), the rays give the box above the view (red), mask read. Fog: a closed room's fog 0.0 with the probes against
235.1 with the fog's own colour. GPU skinning: a 768-triangle ball with its top half on a second joint gives the same
picture as the CPU path (mean difference 0.25, the same as two frames' own noise, 0.29); the shadow follows the pose
(163 under the moved top, 230 open floor). `okay_renderer` (CPU): rtskin's two steps worked on the CPU give back
RayScene's records exactly (744 triangles, 511 nodes, 9 depths). `okr_shaders`: rtskin and ssr `MASK` build in every target.

**Round 3 costs** (llvmpipe: what the CPU pays, not a GPU's numbers): history 58.6 ms a frame against 56.8 without
(192 x 192; a second run on a quieter machine 23.8 against 24.6, so within noise); SSR first with its mask 67.0 ms against
60.5 with the rays alone (160 x 120; second run 23.3 against 20.1, about 15 % for the SSR pass and its mask); GPU skinning of a 30,720-triangle
mesh 50.1 ms a frame against 44.1 ms skinned on the CPU (llvmpipe runs the "GPU" on the CPU, so this says nothing about a
GPU; real-GPU speed unverified). Memory: the history is packed into one record a pixel (rtresolve.okayshader's header: sun and
occlusion 12 bits each, distance as a 12-bit log code with 0.34 % steps, the reflection's hit share 12 bits and colour
8 bits a channel as c / (1 + c), the traced local lights 12, 8 or 6 bits each for up to 2, 3 or 4 of them; whole numbers a
32-bit float holds exactly), so 2 buffers x 16 bytes = 32 bytes a pixel: 66 MB at 1920 x 1080, 265 MB at 3840 x 2160
(it was 96 bytes a pixel, 199 MB at 1080p). With `RayTracedHistory()` 0 the buffers are one record each.
`Stats::rtHistoryBytes`. The tests' results stayed within their tolerances (flicker at frame 12: 0.010 against 0.009). GPU skinning: 48 bytes a triangle of corners and
2 x 32 bytes a node of boxes, plus its tables.

**Round 3 not done:** the history is rejected only by distance (a camera cut at the same distance keeps a frame of old
light until the clip catches it); glossy is one ray a pixel a frame, so rough reflections are grainy while the camera
moves (the 960 x 540 glossy picture shows dither at the reflection's edges); GPU skinning keeps the CPU copy's bind-pose records in RayScene's own data (`RayScene::Trace`
on the CPU sees the bind pose for these meshes). Direct3D 11 / 12, Vulkan, Metal: unverified (compiled only).

Written from: T. Kay and J. Kajiya 1986 (slab test), T. Moller and B. Trumbore 1997 (ray-triangle test), J. D.
MacDonald and K. S. Booth 1990 (surface area heuristic), I. Wald 2007 (binned SAH build), I. Wald et al. 2001 (two
levels over instances), B. Smits 1998 (escape pointers, a walk without a stack), H. Vogel 1979 (golden-angle spiral),
J. Jimenez 2014 (interleaved gradient noise), C. Tomasi and R. Manduchi 1998 (bilateral filter); round 3: M. Salvi 2016
(variance clipping of temporal history), B. Karis 2014 (temporal reprojection with neighbourhood clamps), the definition of
linear blend skinning and of bounding-volume refitting. Our own code; no other
project's code read or used.

## Ray-traced global illumination (branch `claude/okayrenderer-rt`, 2026-12-07)

Light bounces off walls onto the surfaces near them, and follows lights and objects as they move: the scene's light-probe
grid is lit by rays every frame. The idea is dynamic diffuse global illumination (Z. Majercik, J.-P. Guertin,
D. Nowrouzezahrai, M. McGuire, "Dynamic Diffuse Global Illumination with Ray-Traced Irradiance Fields", JCGT 8(2), 2019);
the code is our own, on the ray scene above.

**One probe system.** The grid is the scene's `LightProbeGrid` (its origin, spacing and counts; when a scene has none, a
grid of at most 8 x 4 x 8 probes is placed over everything the rays can hit, half a spacing in from its box). The rays are
a new way to keep that grid lit, next to the CPU bake (`LightProbeBake`) and the GPU cube bake of the physically based
light round (`realtime`): in a traced frame lit reads the traced probes; without rays (no compute, `OKAY_RAYTRACING=0`,
`OKAY_RAYTRACED_GI=0`) it reads the baked first-order harmonics as before. **Why the format was extended:** a probe of
the existing grid holds 12 floats of first-order spherical harmonics, which can give neither the sharp irradiance near a
wall nor, above all, the distances lit needs to know whether a probe can see a point (without them light leaks through
every wall thinner than the spacing). Each traced probe keeps instead an 8 x 8 octahedral map (Cigolle et al. 2014's
mapping: x and z across, folded for y < 0) of irradiance and of the mean and mean square of its rays' distances. These
live in the rays' results buffer (the light clusters' buffer, after its lists; before the pixels' records), not in the
`lightData` picture: the GPU writes them from a compute pass, which a picture cannot be written by here, and lit has no
texture stage to spare. 129 records a probe (2 KB); 256 probes 528 KB.

**Each frame.** `RayTracedGIProbes()` probes (256; in turn when the grid has more) shoot `kRayTracedGIRays` (64) rays each,
a spherical Fibonacci set turned by a new rotation every frame (raytrace.okayshader MODE 4: a full-screen quad of 64 x
probes, one pixel per ray, in the second-last local tile view). A ray that hits is shaded like a reflected hit (its
picture, the sun with a shadow ray, the frame's first 16 lights, its emission) with the probes' own last irradiance as its
ambient, so each update adds one more bounce; a miss brings the sky's hemisphere colour; a back face is flagged (negative
distance). ddgi.okayshader (compute, the last local tile view) then blends the rays into every texel of those probes: the
cosine-weighted mean radiance, the distance moments weighted by cos^12 (DDGI uses a sharper lobe with more rays; with 64 rays a frame many texels got no weight), with `RayTracedGIHysteresis()` (0.9) of the old
kept (none the first time). It also classifies each probe: off when more than a quarter of its rays met back faces (it is
buried in a wall or a floor), and moved off a front face nearer than a third of the spacing (at most 0.45 spacing from its
grid point).

**Reading the probes in lit (`u_probeDims.w` 2, `u_ddgi`).** The 8 probes around the point (moved off the surface a tenth
of the spacing along the normal and toward the eye), each read bilinearly in the normal's direction, weighted by trilinear
position, by how much the probe faces the surface ((cos + 1) / 2 squared, plus 0.2), and by a Chebyshev test on its
distance moments toward the point (as variance shadow maps use it, Donnelly and Lauritzen 2006; cubed): a probe that sees
a wall nearer than the point adds almost nothing. Probes not yet updated or turned off are skipped; where no probe
counts, the hemisphere ambient stays. The traced ambient occlusion still multiplies the result (contact detail the probes
are too coarse for). Reflected hits (MODE 1) take their ambient from the probes too.

**Checked** (Linux, OpenGL on Mesa llvmpipe under Xvfb, `okay_renderer_gl`): the box room (a white floor, ceiling and back
wall of 75 % white, a red and a green wall, the sun through a window in the ceiling; 256 probes, all updated every frame):
the floor beside the red wall turns red (red minus green +13; 0 with GI off), beside the green wall green (-8); two closed
rooms sharing a wall, a bright lamp in one: the other room's floor 0.0 without the lamp and 3.0 with it (the lamp's own
floor 188.6). It was 23 before the visibility test was also applied where the probes' rays hit: a ray hitting the dark
side's floor near the wall took the lit side's probes' light. After the sun moves, the change in the bounce beside the red
wall is half way after 11 frames (one more bounce arrives each frame; a change of more than a quarter keeps only 0.6 of
the usual hysteresis). The picture's mean brightness from a fresh start: 37.2, 56.0 after 10 frames, 59.9 after 20, 62.0
after 40, never above where it settles (frames 31-40 within 61.1..62.0). The CPU test (`okay_renderer`) and the shader
tests pass unchanged; the bench check (`OKAY_RAYTRACING=0`) stays 9 of 9 close. Pictures: the room at 960 x 540 with GI on
and off (`OKAY_TEST_SHOTS`).

**Cost** (llvmpipe; not GPU numbers): the room at 960 x 540, 798 ms a frame with GI against 699 ms without (256 probes x 64
rays = 16,384 rays a frame, and lit's 8-probe read with its visibility tests). The bench (320 x 180) on a machine shared by
four builds was too noisy to separate GI's cost (paired runs differed by up to 2x either way); not measured on a GPU.
Memory: 2 KB a probe; the rays' picture 64 x 256 RGBA16F (128 KB).

**Not done:** the probes' rays see the sun with a sharp shadow and the local lights without shadows (a lamp's light at a hit
is not blocked by a wall between them; the distance test keeps it from leaking into the probes behind the wall); glossy (specular)
indirect light (the reflections stay MODE 1's); probe relocation is the simple push above, not a search; the grid is
one per scene (no cascades of grids for large worlds); the volumetric fog reads the traced probes directly (round 3; it
never read harmonics); a grid change (an auto grid when the scene's box changes) starts every probe again. With TAA (merged
branch) nothing changes for GI: its noise is already averaged by the hysteresis. Direct3D, Vulkan, Metal unverified; not
measured on a GPU.

## Physically based light (branch `claude/okayrenderer-pbr`, 2026-12-06)

**What changed.** `lit.okayshader` no longer uses Blinn-Phong. Every light (directional, point, spot, area) is shaded with
a Cook-Torrance metal-roughness model: the GGX distribution (Walter et al. 2007), the height-correlated Smith visibility
(Heitz 2014) and Schlick's Fresnel; F0 is the base colour for metals and 0.08 x `specular` for the rest (Burley 2012:
0.5 -> 4 %), raised toward a mirror by `reflectivity`. The diffuse is Lambert, less what the specular reflected (per light
1 - F; for the ambient 1 - (F0 A + F90 B)); metals have no diffuse. Rectangle Area panels reflect from a representative
point (the panel point nearest the reflected ray, clamped to the panel) with the lobe widened by the panel's size seen from
the surface and the peak lowered by (alpha / alpha')^2: our own approximation after Karis 2013's representative-point idea.
The CPU form of every formula is `Render/OkayRenderer/Pbr.hpp` (the tests' reference).

**Old materials, how they map** (decided here, so existing scenes keep their look):

| MeshRenderer field | Becomes |
|---|---|
| `shininess` (Blinn-Phong exponent n) | roughness = (2 / (n + 2))^(1/4) (Walter et al.'s alpha = sqrt(2 / (n + 2)), alpha = roughness^2): the highlight keeps about its old size. 16 -> 0.58, 32 -> 0.49, 128 -> 0.35, 256 -> 0.30; at least 0.045 |
| with a metal-roughness map | roughness = the importer's roughness factor (`1 - (n - 4) / 124`, the inverse of `ModelImport.cpp`'s line) x the map's green, as glTF says; non-metals get glTF's 4 % (specular 0.5) |
| `specular` | F0 = 0.08 x specular for non-metals. **0 (the default) reflects nothing**: F90, the grazing reflectance, is 25 x F0 up to 1 (after Schueler 2009's idea), so a default material has no highlight and no environment reflection, exactly as before |
| `reflectivity` | raises a non-metal's F0 toward 1 (1 = a mirror, as before) |
| `metallic` | F0 from the base colour, no diffuse (it kept 10 % before) |
| gloss map, AO map | the gloss map scales every specular term; AO darkens the diffuse (as before) and the environment's reflection |

**`MeshRenderer::roughness`** (new field, -1 by default). Model import now stores glTF's roughness there as it is (glTF 0
reads as 0, clamped to 0.045 in the shader; 1 as 1), and with a metal-roughness map it is the factor the map's green
multiplies. Older materials and saved scenes have no `rough` record, so they stay at -1 and keep reading their roughness from
`shininess` exactly as before (and an old metal-roughness map's factor from the old importer rule). Saved as its own
`  rough <value>` record only when set; in the property registry, the Inspector (slider, -1 shows "from shininess"), the
material hash used for instancing and the voxel material copy.

**Image-based light** (`EnvironmentLight.hpp`, `envlight.okayshader`). Generated on the GPU by us, in a device frame of its
own before the scene's frame, and only when the environment changed (sun moved by about a quarter of a degree, a sky or
ambient colour changed): a still scene bakes once. Steps: the sky in every direction into a 256 x 256 RGBA16F cube
(`sky.okayshader` with `CUBE`: the procedural sky's maths through each face; the Colour gradient as its zenith / horizon /
ground when the sky is not procedural; the hemisphere ambient when the scene has no sky, so metals never go black), a
16 x 16 copy, then the environment cube (256, whole chain): levels 0..5 for roughness 0, 0.2 .. 1 (level 0 a copy, level 1
sampled with 128 GGX half vectors, levels 2-5 an exact sum over the 16 x 16 x 6 copy weighted by D x n.l x solid angle),
level 6 (4 x 4) the irradiance (cosine sum / pi), level 7 the mean. The lit program reads the cube at level
roughness x 5 (the hardware blends two levels); the 4 x 4 irradiance relies on filtering across faces (bgfx turns on
OpenGL's seamless cube filtering; Direct3D always does it). **Cube render targets** are the new `okr::Device` block
(`CreateCubeTarget`, `CubeFaceTarget`: one face and one level drawn by a view; `Caps::cubeTargetFormats`); every bgfx backend
we use can draw into RGBA16F cubes, so the octahedral 2D path of the first version is deleted, not kept. A device without
them gets no environment cube and the lit program falls back to the plain sky gradient for reflections. Texel directions
follow the OpenGL face table (the specification's section 8.13; Direct3D's is the same); a texel's solid angle is
(2 / size)^2 / |p|^3 (checked: the texels sum to 4 pi). The lit program's **data picture** (`LightDataTarget`) is one RGBA16F
render target with three regions: the split-sum table (32 x 32, drawn once on the GPU by envlight mode 7; `pbr::BrdfTable` is
its CPU reference), the light masks (copied from their picture when the store changes; they had their own sampler before)
and the light-probe grid (raw harmonics). One sampler for all three keeps lit within bgfx's 16 with the screen AO and two
reflection probes added (13; terrain's surface adds 3: 16). Diffuse
ambient: the baked probes; else, in Lighting's Sky ambient mode, the scene's ambient level plus (irradiance - mean) x sky
tint (as `SceneAmbientColors` does with the gradient); else the hemisphere ambient as before.

**Multiple scattering.** One-bounce GGX loses the light that bounces between microfacets more than once (a rough white
metal under an even grey sky showed 64 of 127). The ambient reflection now adds it back after Fdez-Aguera 2019 ("A
Multiple-Scattering Microfacet Model for Real-Time Image-based Lighting", JCGT 8(1)): with Ess = A + B from the table and
Favg = F0 + (1 - F0) / 21, the reflected share is Fss + Fss Favg (1 - Ess) / (1 - Favg (1 - Ess)); the lights' highlights
are scaled by 1 + F0 (1 / Ess - 1) (the energy-compensation idea of Kulla and Conty 2017). Our own code from the papers.

**Reflection probes** (`ReflectionProbe` component, `ReflectionProbes.cpp`). A box (centred on its object, lined up with
the world), a blend distance, a face size (64-256; 32 is raised to 64 so the irradiance level exists), an intensity and box
projection. OkayRenderer draws the scene from the
probe's position into a cube (the scene through `SceneRenderer::Draw` six times, 95-degree cameras, no post effects; each
picture laid into its face by envlight's picture pass, which projects every texel's direction into it, and the environment
shows where the picture is empty; objects whose box holds the probe are left out of its pictures, since this renderer
draws both faces of every triangle and a ball around the probe would fill them), then prefilters it like the sky. Drawn when the probe first appears, moves, its box or
size changes, or `Rebake()` is called (at most 4 per frame), in frames of their own before the scene's frame: never every
frame, so moving things are not in it until the next bake. In lit, each item gets the (up to) two probes whose boxes hold
its object's position, the smaller first; per pixel each takes its share (1 inside the box, fading to 0 over the blend
distance at the faces), the next probe of what is left, the sky the rest; the same shares give the probes' irradiance
(the cube's level 6, prefiltered with the rest) to the diffuse ambient inside the box, so a red room's light tints a white
ball in it. Box projection: the reflected ray leaves the box
at its far wall (the slab test) and the probe is read toward that point from where it was drawn (after Lagarde and
Zanuttini, SIGGRAPH 2012). Saved through the generic property record (`reflectionprobe`), in the property registry and the
display names ("Reflection Probe", Lights & Camera). Costs: a bake draws the scene 6 times at the probe's size plus the
prefilter, in 7 extra device frames; each probe keeps a cube of size^2 x 6 x 8 bytes x 4/3 (64: about 260 KB); lit reads
one more cube per probe, only for shiny pixels.

**Light probes on the GPU.** The scene's baked `LightProbeGrid` (first-order spherical harmonics, `LightProbes.hpp`, baked
by `LightProbeBake.hpp`: the existing code, no second copy) is copied into the data picture's probe region as raw floats
(`pbr::ProbeGridPicture`: one texel per probe and colour channel, x and y blended by the sampler, z by the program) and
evaluated in `lit.okayshader` as `LightProbeGrid::Ambient` does on the CPU; copied again only when the grid changes. No
probes: the hemisphere ambient.

**Light probes drawn on the GPU** (`LightProbeGrid::realtime`, the Lighting window's "Update on the graphics card";
`LightProbesGpu.cpp`). **On by default** (owner rule 17), also for scenes saved before the setting existed: a baked grid in an
old scene is kept up to date by the GPU from its first frame (no stored picture test uses a probe grid, so none changed);
only "off" is saved (`probegridgpu 0`). Where the device cannot draw the probes (no cube render targets, a capture that
fails) the CPU bake is used as it is, with one line in the log. The CPU bake sets the grid and the starting values; then OkayRenderer draws the scene
from each probe into a 32 x 32 cube (`CaptureCube`, the reflection probes' capture with the light probes' rules: lit reads
no probes, no reflection probes, no filmic curve and no screen AO, so a probe holds one bounce as the CPU bake does; the sky
behind is scaled to the ambient level as the CPU bake scales it) and projects it onto the same harmonics (envlight mode 9,
an exact sum over the 6 x 32 x 32 texels by solid angle) straight into the probe's three texels. All probes are marked
again whenever the scene's objects, materials, lights, sky or ambient change (a hash of them per frame);
`SceneRenderer::LightProbeBudget()` of them (4 by default) are drawn a frame; none while the scene is still. This is the
renderer's dynamic diffuse global illumination: a moved wall or a changed light reaches the probes within count / budget
frames. Cost: 7 device frames per probe (six 32 x 32 scene pictures and the projection); 4 probes a frame is 28 small
frames while the scene changes. Matching the CPU: on the test scene (floor, red wall, sun) the GPU probes' picture is within
a mean of 2.5 of the CPU bake's (they differ in the sky's sun disc, the shadow filter and the GPU's exact sum against the
CPU's 64 rays).

**Screen ambient occlusion on the ambient light only.** The horizon-based AO (gtao.okayshader, merged from
`claude/okayrenderer-tex`) was multiplied onto the finished frame, darkening sunlit corners too. lit now reads last frame's
resolved AO (`PostPasses::HorizonAo`, the history the temporal pass keeps per view slot) where each point was in that frame
(`u_aoPrevVP`, exact for still geometry) and applies it with gtao's strength and power to the ambient, probe, reflection
probe and environment terms only; the post passes then skip their multiply (`PostPasses::SetAoToFrame`). The first frame of
a view (no history) and the old depth-only SSAO (`OKAY_AO=legacy`) still multiply onto the frame. It costs one more sampler
in lit (paid for by moving the light masks into the data picture) and nothing else: the AO passes ran already.

**Screen-space reflections with the cube IBL.** SSR replaces lit's environment reflection where its ray hits
(`colour + weight x (hit - what lit added)`). Both halves now follow lit: motion.okayshader MODE 2 writes lit's reflected
share (F0 A + F90 B from the split-sum table in the data picture, with the multiple-scattering term, F0 from specular,
reflectivity and metalness, the roughness from `MeshRenderer::roughness` or the shininess) and MODE 1 lit's roughness; SSR
subtracts the environment cube read at that roughness (display colours when the frame is not linear) instead of the sky
gradient. Not mirrored (approximations, as before): maps (gloss, normal, metal-roughness, albedo), reflection probes and AO.

**glTF materials.** Import now gives glTF metal-roughness materials `specular` 0.5 (F0 = 4 % for the non-metal part, as glTF
says) and `reflectivity` 0 (it was metallic x smoothness, which raised the non-metal F0 toward a mirror), besides the exact
roughness above. Saved scenes keep the values they were saved with, so they look as before.

**Pictures.** Default materials (`specular` 0, not metal, no reflectivity) look as before; shiny and metal materials
change on purpose. `okay_renderer_gl`'s comparisons with the old OpenGL renderer are unchanged in value (box 1.11, sky
0.24, post 0.11, local shadows 0.99, area panel 0.83, toon 1.41). The bench against `tests/render_bench/baseline/gl`: six
scenes still "close"; three changed on purpose and **their stored pictures were replaced with OkayRenderer's new ones**:
`many_objects` (specular 0.1-0.25 boxes now GGX: mean difference 0.90, 3.7 % of pixels over 8), `water` (the water surface's
reflection is now the prefiltered sky for its roughness: 6.65, 23 %) and `sky_fog` (the sunset scene uses the Sky ambient
mode, now from the sky's irradiance: 6.26, 33 %). So for those three the baseline is no longer the old GL renderer's frame.
The cube version (cube render targets, the 4 x 4 irradiance level instead of the 32 x 32 octahedral tile) moved `sky_fog`
again (mean 1.10 against the first version's picture, 6.8 % of pixels over 8): its stored picture was replaced once more.
The other eight are close to their stored pictures (water 0.25, post 0.54, the rest 0.00-0.01); the multiple-scattering
compensation changes no bench picture beyond the tolerance.

**Not done:** reflection probes drawn again when the scene around them changes (light probes are; reflection probes still
wait for a move, a size change or `Rebake()`); probes with a rotated box; the GPU light probes without a CPU bake first (the
CPU bake sets the grid); SSR's weight without maps, probes and AO. Never run on Direct3D, Vulkan or Metal or on a real GPU.

**Ambient occlusion by horizons** (`assets/shaders/okr/gtao.okayshader`, `PostPasses::RecordAo`; item 5 of the plan
below, built). The post chain's ambient occlusion (and the one without the chain, `SSAOEnabled`) is now horizon based, in
the manner of ground-truth ambient occlusion (Jimenez, Wu, Pesce, Jarabo 2016), our own code from the paper's slice
integral: per pixel two slices through the view direction (turned per pixel by interleaved gradient noise and per frame by
the golden ratio), six steps on each side through the motion pass's full-size distances, the highest horizon per side
(samples past 70 % of the radius fade out, none past it), and the share of the cosine-weighted hemisphere above the normal
(the motion pass's normals, projected into the slice) the horizons leave open, in closed form. Then a temporal pass: the
history (per view, like TAA's) read where the pixel was last frame, clamped to this frame's 3 x 3 neighbourhood, dropped
outside the picture or where the distance there differs by more than 10 % (another surface: no halo behind moving
objects), weight 0.9; then a 3 x 3 blur that keeps to one surface and the strength / power, multiplied onto the frame. It
needs the motion pass (and its normals), which now runs whenever AO is on. **Applied to the whole frame, not the ambient
term alone:** the frame is already lit when the post chain runs; occluding only the ambient and indirect light needs lit
to read this picture for its ambient term (the PBR / IBL work owns lit's lighting: a picture `ao` sampled by screen
position, with the strength applied there and not here). The old depth-only SSAO surface (`rhi::PostSources` "ao") is
what the old renderers still run; OkayRenderer uses it only with `OKAY_AO=legacy` (`ScreenSettings::aoHorizon` false), for
like-for-like comparisons with their pictures, and both go when the old renderers are deleted.

Measured (Mesa llvmpipe under Xvfb, `okay_renderer_gl`, 96 x 72, a floor, a back wall and a box, radius 0.6): open floor
0.99 of the frame without AO, the floor at the wall 0.85, the wall's foot 0.88; frame 15 against frame 16 of a still view
mean 0.14 (settled); a box sliding 1.5 pixels a frame leaves no pixel darker by more than 25 than a settled frame of the
same place. The bench's `post` scene (320 x 180, its AO on): 21.6 fps with the old SSAO, 9.0 with the horizons (every pixel
at full size, 2 x 2 x 6 distance reads plus the reconstruction: the costliest effect here); its picture moves (mean 3.4:
darker contacts), so `check_backend.py` compares with `OKAY_AO=legacy`. Not measured on a GPU.

## Decals and richer material models (branch `local/okr-mat`, 2026-12-07)

**Decals.** The existing `Decal` component (a box that projects a picture along its +Z) is now drawn by OkayRenderer itself,
every frame, in `lit.okayshader`: no cut mesh (its `Project` mesh is left out in OkayRenderer; the old renderers still draw
it). Inside the box the decal changes the **base colour** (picture x tint, its alpha and the tint's alpha the strength), the
**normal** (`normalMap`, a tangent-space picture along the box's right and up, its alpha a mask, `normalStrength`; with a normal picture and no colour picture the decal only bumps) and the **roughness**
(`roughness`, -1 leaves it). It fades **by angle** (none where the surface turns more than `maxAngle` from the projector,
full before `maxAngle - angleFade`, smoothstep between), toward the far end of the box (the last 15 %), and **by distance**
from the camera (`fadeDistance`, 0 never). A decal on a child object follows its parent: the box is read from the object's
world matrix each frame. **Many decals (clustered):** where lit is built CLUSTERED (the device has compute) every decal in
view, up to `SceneRenderer::kMaxClusterDecals` (256), goes into the light clusters' buffer after the lights and the local
shadow matrices, 8 records each (the box's bounding sphere, the box's four columns, pictures, tint, fades);
`cluster.okayshader` tests each decal's sphere against each cluster exactly as it tests a light's and lists it after the
cluster's lights (the 32 entries per cluster are shared: lights first). lit then loops over its pixel's cluster's decals
only. Without compute (or a custom surface built without clusters) the uniforms keep the ranked list: the 8 in view with
the largest box radius over distance (`Decals.cpp`, the same "how large does it look" ranking `ShadowSetup.hpp`'s
`ChooseLights` uses for lights), `SceneRenderer::DecalBudget()`. **Samplers:** no new one. The pictures are copied once
into 128 x 128 tiles (8 x 4 of them, least recently used given away; shared with the material maps below) in the lit
program's data picture (`LightDataTarget`, rows 544-1055; the probe rows from 1056). Written by us; the box
test, fades and tile cache are our own design. The editor's Decal inspector has the new fields, the existing gizmo draws
the box.

**Material models** (constants per material, and maps through the picture tiles below: the 16-sampler budget is kept). Each is off by default (0 /
black) and on the moment it is set (rule 17); the CPU forms are in `Pbr.hpp`.

| MeshRenderer field | What it does | Written from |
|---|---|---|
| `clearCoat`, `clearCoatRoughness` | a second GGX lobe with F0 4 % on top; the layers below dimmed by 1 - coat x F(n.v); its environment from the prefiltered cube at the coat's roughness and the split-sum table | the KHR_materials_clearcoat spec's layering formula; GGX / Smith as above |
| `sheenColor`, `sheenRoughness` | cloth's grazing rim: the "Charlie" distribution and Neubelt's visibility | Estevez and Kulla 2017 ("Production Friendly Microfacet Sheen BRDF"); Neubelt and Pettineo 2013; KHR_materials_sheen |
| `subsurface`, `subsurfaceColor`, `thickness` | wrap lighting (the diffuse reaches past the terminator by `subsurface`) and light through the object from behind, `exp(-10 x thickness)` | our own approximation (wrap lighting as commonly described; a Beer-Lambert style thickness term) |
| `anisotropy`, `anisotropyRotation` | GGX with two roughnesses along the mesh's tangent (turned by the rotation) and bitangent | Burley 2012 (anisotropic GGX), Heitz 2014 (anisotropic Smith); KHR_materials_anisotropy's alpha mapping |
| `transmission`, `ior`, `thickness`, `attenuationColor`, `attenuationDistance` | glass: see "Transmission" below | KHR_materials_transmission, _ior, _volume; Snell's law; Beer-Lambert |
| `emissiveStrength` | multiplies the emissive colour (above 1 it passes white and blooms) | KHR_materials_emissive_strength |
| `emissiveNits` | the glow in nits on the lights' real-world scale: x pi x nits / the scene's reference lux (`SimpleEmissionFromNits`) | Lambert's relation between illuminance and luminance (L = E / pi) |

**glTF import** (`Gltf.hpp` ResolveMaterial, `ModelImport.cpp`), from the Khronos extension specs: KHR_materials_clearcoat
(factor, roughness factor), _sheen (colour, roughness), _anisotropy (strength, rotation in radians -> degrees),
_emissive_strength, _diffuse_transmission (factor -> `subsurface`, colour), _volume (thickness, attenuation colour and
distance), _transmission (factor), _ior, and the clear coat, clear coat roughness, sheen colour, sheen roughness and
anisotropy textures (as file paths onto the maps below). Not read: the transmission and thickness textures (constants
only). Saved in the scene file as one `matx` record, only when a field
differs from its default.

**Transmission (glass).** A material with `transmission` above 0 is drawn after everything else in the colour pass (sky,
opaque and alpha-blended items, particles), in a view of its own (`kTransView`) over the same target. Before it the frame
is copied (`ScreenEffects::RefractionCopies`: SSR's blur chain, `ScreenEffects::BlurChain`, with three copies into one
picture `w x (h + h / 2)`: the frame at full size at the top, its half and quarter size blurred copies under it), and lit
reads that copy through its `screenAo` slot: the see-through items take no screen AO, so while they draw the slot holds the
copy instead (no new sampler: lit stays at 13, 15 with the clusters' two buffers, and a terrain surface's three pictures
still fit). Per pixel: the eye ray is bent into the surface by Snell's law (`ior`), crosses `thickness` metres along the bent
direction, and the copy is read where that exit point is on the screen; roughness picks between the full, half and quarter
copies (rough glass blurs). Inside, Beer-Lambert absorption: `attenuationColor ^ (path / attenuationDistance)`. The result
is tinted by the base colour and takes the place of the diffuse share (`transmission`); the specular reflection stays on
top and what it reflects does not pass. The frame is turned back to linear light first when it was tone mapped (the ACES
fit solved as a quadratic). Without a copy (reflection probe captures) the environment cube along the bent ray stands in.
Limits: the scene behind is read where the exit point is on the screen (a thin-slab model: exact for something just
behind the glass, approximate further away); see-through items do not see each other; the blur is three fixed levels.
CPU forms in `Pbr.hpp` (`RefractInto`, `TransmissionExit`, `VolumeTransmittance`). Written from the glTF extension specs,
Snell's law and the Beer-Lambert law; our own code.

**Uniforms.** The material models' fields reach lit packed four to a property (`matCoat`, `matSheen`, `matSss`,
`matExtra`, `matVolume`, `matTiles`, `matTiles2`) instead of one each: bgfx keeps each program's uniforms in a fixed
1 KB record that silently cut off what did not fit, and lit had reached it (the next draw crashed on OpenGL). The record
is now 8 KB in our bgfx fork (`third_party/bgfx/README.okay.md`, "Our changes").

**Material maps.** `clearCoatMap` (red: coat strength), `clearCoatRoughnessMap` (green), `sheenColorMap` (rgb),
`sheenRoughnessMap` (alpha) and `anisotropyMap` (red-green the direction -1..1 in the tangent plane, blue the strength, as
KHR_materials_anisotropy) are copied, like decal pictures, into 128 x 128 picture tiles of the data picture when a visible
object uses them, and lit reads them at the texture coordinates' fraction (`matTiles`, `matTiles2`: the tile of each).
**What does not fit:** they cost no sampler, but each is reduced to 128 x 128 (fine detail is lost), read without mip
levels (far away they shimmer) and repeated by `fract` (a seam can show at the edges with bilinear reads); at most 32 tiles
are shared by every decal picture and map in view. Real samplers for them do not fit: lit CLUSTERED uses 15 of 16 stages,
and a surface such as the terrain takes the rest.

Tests (`okay_renderer_gl`, Mesa llvmpipe): a clear coat adds a sharp highlight on a rough base and the white furnace with a
coat stays within 6 of the grey; sheen brightens the rim more than the middle; subsurface lets red light through a thin ball
lit from behind, less through a thick one; the brushed highlight stretches and turns 90 degrees with the rotation; glow
strength 3 is three times strength 1 and the nits match the same strength; a decal colours only inside its box, fades
between its angles on a ball, and follows a moving parent; a glass slab turned 35 degrees moves the edge behind it to the
column Snell's law predicts for ior 1.0, 1.5 and 2.0 (within one pixel); tinted glass keeps the Beer-Lambert share in 0.05
and 0.4 m; rough glass widens an edge; 64 decals on a wall all show through the clusters, and a renderer without clusters
shows the ranked 8; a clear coat or sheen map at half strength gives the halfway picture and a brushed map turns the
stretch like the rotation. `okay_renderer`: glTF extension import (transmission, ior, volume distance, the maps' paths)
and save / load round trip. Not run on Direct3D, Vulkan or Metal.

## Sky: atmosphere and clouds (2026-12-07)

`Sky.hpp` / `Sky.cpp`, `assets/shaders/okr/atmosphere.okayshader`, `clouds.okayshader`, `sky.okayshader`'s physical branch.
It extends the sky pass (`SkyPass`, the Procedural sky mode): no second sky. `ScreenSettings::sky` (`SkySettings`), on by
default (rule 17); `OKAY_ATMOSPHERE=0` goes back to the gradient sky, `OKAY_CLOUDS=0` to the flat cloud layer. The Colour
sky mode is unchanged. The old renderers do not have it, so `check_backend.py` sets both to 0 for like-for-like pictures.

- **The atmosphere** (`AtmosphereModel`: an Earth-like planet, 6360 km ground radius and a 100 km atmosphere; Rayleigh
  scattering (5.802, 13.558, 33.1) per 1000 km with an 8 km scale height, Mie scattering 3.996 and absorption 4.40 per
  1000 km with 1.2 km and g 0.8, an ozone tent from 10 to 40 km absorbing (0.650, 1.881, 0.085) per 1000 km: the values
  quoted in Hillaire 2020). Three tables, each one full-screen pass into an RGBA16F target:
  - transmittance (256 x 64), by height and angle with Bruneton and Neyret's mapping, 40 steps a texel;
  - multiple scattering (32 x 32), by sun angle and height: Hillaire's second-order integral over 64 directions and
    20 steps each, divided by 1 - f_ms (every order after the first), the ground's bounce included;
  - sky view (192 x 108), the camera's whole sky for the sun as it is (azimuth from the sun, elevation squared towards the
    horizon), 30 steps a texel with the sun through the transmittance table and the multiple scattering table.
  The first two are drawn again only when the model changes, the sky view when the sun's height moves by 0.001 or the
  camera's height by 10 m, all in a device frame of their own before the frame (as the environment bake). The sky pass
  reads the sky view by direction, adds the sun's disc through the transmittance table, times `sunIlluminance` (16, in
  the frame's linear light); the environment bake (`sky (CUBE)`) draws the same sky, so image-based light matches it.
  Without RGBA16F targets the analytic sky stays.
- **Aerial perspective and the fog:** where the volumetric fog runs, each froxel cell gets the air too: the Rayleigh and
  Mie scattering of the sun (through the transmittance table and the sun's shadow cascades) and of the sky's light (the
  multiple scattering table), with the air's mean extinction added to the fog's density (one grey transmittance, the
  light chromatic). Distances in world units count as metres (`metresPerUnit`), stretched by `aerialScale` (1). The fog's
  sun colour is the light's colour times the air's transmittance for the sun's height over the overhead sun's, so the fog
  is lit redder at sunset.
- **The clouds** (`CloudLayer`): one layer from 1.5 to 4 km over the round planet, ray-marched (48 steps over at most 24 km, 5 towards the
  sun) at half the frame's width and height (a quarter of its pixels). The density is the weather map's coverage (128 x 128,
  four octaves of periodic Perlin noise from `NoiseField`, equalised by rank so a cover of c covers exactly c of it) times a
  height profile (rounded base, tops that rise with the coverage), eroded by a shape volume (32^3 Perlin-Worley and finer
  Worley from `NoiseField`, packed as 32 tiles with a wrap-around border): where the noise is below 1 - coverage x
  profile nothing is left, so edges break into puffs. Lit by the sun (its colour through the atmosphere at the
  layer, from the CPU) with a two-lobe Henyey-Greenstein phase (g 0.75 and -0.25), three octaves of lower extinction for
  multiple scattering, the powder term, and the sky's ambient light. Each frame's start along the ray is shifted (interleaved
  gradient noise), and a resolve pass blends the last frames, reprojected with the camera's view slot's last
  view-projection and clamped to the neighbourhood (a fixed start where the frame chain keeps no slot). The scene's
  `cloudCover`, `cloudDensity`, `cloudScale` and `cloudSpeed` (with the wind) drive it: no new scene keys. The sky pass
  puts the clouds over the atmosphere; the environment light keeps the flat layer.
- **The cloud shadow:** a 128 x 128 top-down map over 8 km around the camera (snapped to its texels), from each ground
  point towards the sun through the layer, drawn into the light data picture's new region 3 (lit's sampler limit: the
  terrain surface already uses 16), and lit multiplies the sun's light by it. The shadow follows the coverage and height
  profile (not the shape noise), so it is a little larger than the clouds' eroded edges. NoiseField gained a period (Perlin2/3,
  Worley3) so the noise textures tile.

Views: the clouds' three passes (shadow, march, resolve) run in views 70-72 (`PassOfView` "clouds"; 68-69 since round 6 are the contact shadows' distances and screen shadows), before the colour view (73); the see-through items' copy and draw follow it (74-78, then the water's distances 79 and caustics 80, the draw 81), the depth is 82 and the post passes start at 83 (the table under "The scene").

Measured (Mesa llvmpipe under Xvfb, `okay_renderer_gl`, "the physical sky"; `okay_renderer` for the CPU maths):
the CPU's transmittance straight up from the ground equals the hand-worked closed form (0.9359, 0.8635, 0.7587) to 2e-4
(and from 50 km); the GPU table's zenith texel 0.937 0.867 0.761 (8-bit read-back), every sampled texel within 0.004 of the
CPU's numeric integral; the multiple scattering table grows with the sun's height. Looking level 30 degrees beside the sun,
red over blue just above the horizon: 1.64 at sunset against 0.79 higher up and 0.97 at noon. With the sun overhead and
one weather tile across the shadow map, a cover of 0.3 shades 0.296 of the ground and 0.6 shades 0.594 (the weather map:
0.301 and 0.604). The floor seen from 3 km (one unit = 50 m): mean brightness 203.5 clear, 164.1 under a 0.7 cover, 203.5
with the shadow's strength at 0. A dark wall 150 units away behind thin fog with the air stretched 300 times: red 28 /
blue 27 becomes 176 / 237. A frame at 320 x 180 with the HDR chain: analytic sky 35-48 ms, atmosphere 40-43 ms, with the
clouds 45-46 ms (the machine was shared and noisy); the sun moving every frame costs the same either way (about 760 ms,
nearly all of it the environment bake drawn again each frame, as before). Pictures (960 x 540, not in the repository):
noon, sunset and cloudy, each with the atmosphere and the clouds on and off.

**Second round (2026-12-07):**

- **Clouds in the environment light and reflections:** the environment bake draws the clouds into each cube face after the
  sky (`clouds.okayshader` MODE 3: the same march for the texel's direction, 16 steps and 2 towards the sun, no history,
  blended as light + background x transmittance), seen from the camera's height with the scene's drift. Switch:
  `SkySettings::cloudsInEnvironment`. A mirror ball under a 0.7 cover: mean picture difference 5.6-6.0 with them in or left
  out.
- **Clouds inside the frame:** while the camera is below the layer, the resolved clouds are put on a dome at the layer's
  base (MODE 4: a 64 x 16 grid of directions placed in the vertex program, its depth held inside the far plane) drawn after
  the meshes with the depth test, so a mesh nearer than the clouds' base along a pixel's ray hides them and a farther one
  (a mountain) is covered; the sky pass then leaves the clouds out. The base is used as the clouds' depth (their bottoms sit
  there; a mountain inside the layer is a little wrong). Switch: `cloudsInFrame` (off: behind everything, as before). A
  dark wall 10 km away seen from the ground: 2535 of its 3586 pixels covered, 0 with the switch off; a box 20 m away: 0 of
  62 pixels changed.
- **The fog under the clouds:** the froxel fog's sunlight is multiplied by the cloud shadow map (the light data picture's
  region, a compute texture in the scatter pass). The fog's scattered light (its atlas, read back): 33.7 clear, 6.6 under
  an overcast sky (the pinned clock below).
- **Shadows from the cloud shapes:** the shadow map runs the march's density with the shape noise (16 steps). Cover 0.3 /
  0.6 shades 0.207 / 0.425 of the ground (0.297 / 0.593 by coverage only, `cloudShadowShape` off).
- **A settable clock:** `SkySettings::clockSeconds` >= 0 makes the sky's time and the clouds' drift a function of it alone
  (real time otherwise). The tests pin it at 0, and every cloud number above is the same on every run (two runs compared).
- **Editor:** the Sky panel (Procedural mode) has "Realistic Sky" (on/off), "Sun Strength" and "Ground Colour", with the
  accurate terms in their tooltips (rule 19f), and tooltips on the cloud controls ("Cloud Scale" is now shown as "Cloud
  Size"). They are scene settings (`Scene::RenderSettings::skyAtmosphere`, `skySunStrength`, `skyGroundAlbedo`), saved
  as a `skyair` record only when they differ from the defaults; the renderer takes them each frame
  (`OKAY_ATMOSPHERE=0` still turns the atmosphere off).
- **Frame buffers:** bgfx frees a destroyed frame buffer only after the next frame, and an environment bake makes about 60
  (one per cube face and level) of its 128; with a resized frame in the same frame the device ran out (the OpenGL test fell
  back to software). The bake now ends with one empty frame.

Not done: never run on Direct3D / Vulkan / Metal; the clouds are not in the volumetric fog as a medium (only their shadow
is); the cloud shadow covers 8 km around the camera; from above or inside the layer the clouds stay behind every mesh; the
environment's clouds do not drift between bakes; no night sky from the atmosphere (the moon), the stars stay as they were.

## All of it together: the courtyard (branch `local/okr7-mix`, 2026-12-08)

Every recent part had been tested on its own. `okay_renderer_gl` now draws one scene with all of them on at once
("everything at once: the courtyard ..."): ray tracing and its GI, clustered decals (one low enough for the floor to
reflect it), a glass block, a clear-coat ball, the physical sky with volumetric clouds at sunset, TAA, SSR and the
volumetric fog, a street lamp with a traced soft shadow, and a glowing red sail above the courtyard, outside the frame.
Built-in meshes only (`BuildCourtyard` in the test). It checks: drawn with every part active, no black pixel (a NaN shows
as black), nothing logged; each part's own effect (the decal's blue, the glass's offset against the same glass with an
index of 1, the clear coat's highlight, the sail only in the traced floor reflection, the red wall's GI bleed, the
clouds' shadow); and that turning decals, glass or clear coat off changes only their own region on screen and its mirror
image in the floor. Without the rays that is exact (0 pixels outside); with them the allowance is what the GI's probes
move by on their own over the same frames. With the rays the glass's region also holds its sun shadow on the floor (its box
carried along the low sunlight to the ground): a see-through object's traced shadow is lighter than an opaque one's, so
turning the glass's transmission off rightly changes that shadow. Measured on the combined branch: glass off changed 341
pixels outside its box and mirror image (allowance 291) before this, 125 outside the box, mirror and shadow after (the
probes alone 11 there; the region is 14,278 of 36,864 pixels: the shadow is a long strip at this sun height).

**What it found, fixed here:**
- A Decal's own cut mesh (the older renderers' way of drawing a decal) was in the ray scene and in the trace passes;
  with it the traced sun shadows vanished from the whole courtyard. lit projects the decal itself, so the cut mesh is now
  left out of both, as it already was from the colour pass.
- The trace passes drew copies of one mesh as one instanced draw with the first copy's roughness: a glossy floor drawn
  with a glass block's roughness reflected sharply or not depending on which came first. Copies are now grouped by mesh
  and shininess.
- Without the rays, every frame logged "screen-space reflections:" with no message (an `else` that belonged to the SSR
  result had ended up on the hit-mask line).
- SSR drew stripes along a glossy floor: every pixel started its march at the same place, and a step was longer than the
  thickness, so rays jumped past surfaces. Each pixel now starts at its own place (interleaved gradient noise, moved every
  frame) and a step counts as thick enough.
- In a traced frame the volumetric fog had no sun shadow but the probes' (as coarse as their spacing). The sun's cascades
  are now drawn in a traced frame too when the froxel fog runs, for the fog only (views 62-65; lit keeps the rays'
  shadow). `Stats::fogCascades`.
- With no probe grid of its own a scene's GI grid spans everything the rays can hit; over a 200 m ground the probes were
  25 m apart and the courtyard got no bounce. Not changed: the courtyard sets its own grid (`renderSettings.probes`).

**Numbers** (Linux, OpenGL on llvmpipe, 256 x 144, each picture the mean of the last 8 of 16-48 frames): decal blue
over red 85 (off -47); the post through the glass at column 149.70 against 148.58 through glass of index 1; the clear
coat's brightest point 183.6 against 167.3; the sail's reflection red over green 28 traced, 12 without the rays; the
floor by the red wall red over green 48 with GI, 22 without; the sunlit floor 160.3 under an overcast sky, 221.8 without
clouds (the sun raised to 40 degrees for this: at sunset the clouds that shade a point are past the 8 km shadow map).
Turning off decals / glass / clear coat changed 601 / 822 / 30 of their own pixels and 202 / 196 / 121 outside (the
probes alone moved 145 / 112 / 247 there); without the rays 506 / 803 / 25 inside and 0 outside.

**Showcase** (`OKAY_TEST_SHOTS`): the courtyard at 1280 x 720 at sunset with everything on, and with everything new off
(no rays, GI, SSR, TAA, froxel fog, physical sky, clouds, glass, clear coat or light clusters). Not done: light shafts
through the window do not show at the thin fog the decals' colours need; the physical sky at a 3.4 degree sun stays blue
overhead with a warm horizon (the analytic sky in the "off" picture is the redder one); the glass block's top shows a
speckle of traced reflection; the red wall's reflection at the floor's right edge has a stepped edge. Not saved as an
example scene.

## Camera effects (branch `local/okr-post`, 2026-12-08)

**What existed** (`find_existing.py bloom exposure tonemap "depth of field" "motion blur" vignette "lens flare" "color grading" LUT`):
the post chain shared with the old renderers (`rhi::PostSources`, drawn by `PostPasses`): a manual exposure multiplier, a
bright-pass glow (threshold, soft knee, gaussian blur at half and quarter size), the ACES fit and Hable's filmic curve,
grading by white balance / saturation / contrast / lift-gamma-gain, a vignette, depth of field blurred by a focus range
(two gaussian rounds), edge smoothing. Nothing measured the exposure, nothing read a 3D look-up table, there was no
motion blur, film grain or lens flare, and the depth of field had no lens and no bokeh. **Extended in place**
(`PostPasses::Apply`): the old passes stay as the fallback when a switch is off, and the old renderers' chain is untouched.

| Effect | What it does | Switch (`ScreenSettings::camera`, env to turn off) | Scene setting | Written from |
|---|---|---|---|---|
| Automatic exposure | three compute passes (`exposure.okayshader`): a 64-bin histogram of log2 luminance (16 x 16 tiles of 8 x 8 points), its mean between the 50 % and 95 % shares, eye adaptation 1 - exp(-dt x speed) in log2 (half speed going darker); then `exposure_apply` multiplies the HDR frame by 1 / (9.6 L) x 2^EV | `autoExposure`, `OKAY_AUTO_EXPOSURE=0`; needs compute | `autoExposure`, `exposureCompensation`, `adaptationSpeed` | ISO 12232 saturation exposure as in Lagarde and de Rousiers 2014; Pattanaik et al. 2000 (exponential adaptation) |
| Physically based bloom | five halvings with a 13-tap filter (the first weighting each box by 1 / (1 + luma): no fireflies), built back up with 3 x 3 tents, mix(frame, bloom / 5, strength); strength = the scene's bloom intensity x 0.04 / 0.6 | `physicalBloom`, `OKAY_PHYSICAL_BLOOM=0` (the old glow) | `bloom`, `bloomIntensity` | Jimenez 2014 (Call of Duty: Advanced Warfare post processing); Karis 2013 (luma-weighted average) |
| Filmic tone curve | already there: Hable's curve (`tonemap` 2) and the ACES fit (1) in the uber pass | - | `tonemap` | (existing) |
| Colour grading through a 3D LUT | `finish.okayshader` on the display picture: an N^2 x N strip texture (made from a `.cube` file or a strip picture), trilinear (two bilinear reads mixed by blue), mixed by the strength; set in the editor's Post-processing panel | `lut`, `OKAY_LUT=0` | `gradingLut`, `lutStrength` | the Adobe / Resolve Cube LUT text format |
| Depth of field with bokeh | `bokeh.okayshader`: the circle of confusion from the lens (thin lens: c = A f \|S2 - S1\| / (S2 (S1 - f)), A = f / N, over the sensor height) or from the focus range; a 48-point golden-angle gather at half size where each neighbour counts when its own circle reaches the pixel (discs from bright points), then mixed in at full size; largest circle 6 % of the picture height | `bokeh`, `OKAY_BOKEH=0` (the old blur) | `dof`, `dofFocus`, `dofFStop` (0: the range), `dofFocalLength`, `dofSensorHeight` | the thin-lens equation; gathering what a neighbour's circle scatters (our own form) |
| Motion blur | `motionblur.okayshader`: 12 reads along the pixel's own motion from TAA's motion picture x the shutter, at most 32 pixels; the motion pass runs when it is wanted even without TAA | `motionBlur`, `OKAY_MOTION_BLUR=0` | `motionBlur`, `motionBlurShutter` | a shutter integrating the image over its open time |
| Vignette, film grain | the vignette was there (uber pass); grain in `finish.okayshader`: interleaved gradient noise per pixel and frame, mean 0, x 2 sqrt(luma (1 - luma)) | `filmGrain`, `OKAY_FILM_GRAIN=0` | `vignette`; `filmGrain`, `grainSize` (both 0 / off by default) | Jimenez 2014 (interleaved gradient noise) |

Order in the chain: AO, automatic exposure (multiplied onto the HDR frame), motion blur, bloom, the uber pass (manual
exposure, tone curve, grading, vignette), depth of field, the look-up table and grain, edge smoothing; TAA after. The
CPU forms are in `Render/OkayRenderer/CameraEffects.hpp` and `Render/DofMath.hpp` (`ThinLensCoc`); the scene's settings are
saved as one `postcam` record (key = value) when not the defaults. Samplers: at most two per pass (bloom, bokeh three);
lit is unchanged. Lens flare: built in round 9 (below), between bloom and the uber pass. **DisplaySettings:** the six switches are
`RendererSwitch` entries (`AutoExposure`, `Bloom`, `ColourGrading`, `DepthOfField`, `MotionBlur`, `FilmGrain`; keys
`auto_exposure` ... `film_grain`), set by the quality level (exposure, bloom, the look-up table and grain at every level,
depth of field and motion blur from Medium; each allows what the scene asks for) and read into
`SceneRenderer::ScreenSettings::camera` by `FollowSettings`; their environment variables still win. Automatic exposure is
reported unsupported (greyed out) without compute. The editor's Graphics features window shows them under "Camera"; the
game's Settings screen has no room for them (docs/engine/display_settings.md), they follow its quality level.

Every pass program counts the draws it submits with a sampled texture slot left unbound since the last pass submit
(`PassProgram::UnboundDraws`, `AllUnboundDraws`; the first is logged): bgfx forgets a draw's textures at each submit,
OpenGL keeps sampling the stage's old picture, Direct3D 11 reads zero (the bokeh composite once lost its depth that way on
WARP only). `okay_renderer` and `okay_renderer_gl` check the count is 0.

Tests (Mesa llvmpipe, `okay_renderer_gl`): the first frame's exposure is the histogram's, then each frame follows the
adaptation formula within 2 levels and converges, darkening at half the speed; bloom keeps the picture's light within 4 %
while spreading it past the object, and a dot 10 x brighter makes less than 4 x the halo; a thin line's blur matches the
thin-lens circle (f/1.4 focused at 0.7 m, the line at 5 m), in focus it stays sharp; a box moving N pixels a frame blurs its
edges over N x the shutter; an inverting LUT (strip picture and `.cube` file) inverts, half strength gives grey; grain keeps
the mean, spreads the pixels and moves every frame. `okay_renderer` (Noop): every effect runs when asked and falls back
with its switch off; the maths against hand-worked values; the settings saved and loaded. Not run on Direct3D, Vulkan or
Metal; not measured for speed (owner: speed later).

## Render scale and dynamic resolution (branch `local/okr-upscale`, 2026-12-08)

The frame can be drawn smaller than the picture asked for and brought back to full size by TAA, and the size can follow a
frame-time target.

**What existed and what was extended.** TAA (`ScreenEffects::ApplyTaa`, `taa.okayshader`): the Halton jitter, the motion
pass's velocities, a Catmull-Rom history read and a YCoCg neighbourhood clamp, all at the drawn size. The editor's own
"Render scale" (`g_renderScale` in `editor/main.cpp`) and the OkayUI scene view's adaptive scale (`sv::PickRenderScale` in
`editor/SceneViewCore.hpp`) draw fewer pixels and stretch the picture; neither is inside the renderer and neither
upscales temporally, so they are left as they are. Nothing in OkayRenderer drew below the output's size. (`python3
scripts/find_existing.py upscale "render scale" ...` ran out of time after 30 minutes; the search was done with `grep`.)
TAA was extended in place; no second upscaler.

- **Render scale** (`SceneRenderer::ScreenSettings::upscale`, `UpscaleSettings::renderScale`, 0.5-1, `OKAY_RENDER_SCALE`).
  Only with TAA. `Draw` takes the output's size and draws everything up to and including the post chain at the drawn size
  (`DrawnSize`): the colour pass, motion, SSR, GTAO, the volumetric fog, the clouds and every ray-traced pass with its
  denoiser and GI (they all take the drawn size; the traced history is 32 bytes a drawn pixel). TAA then resolves into the
  output's size: its history is kept at the output's size; the jitter is in drawn pixels and its cycle is longer below
  full scale (`JitterFramesFor`: 8 / scale^2, at most 64); each output pixel takes the drawn sample whose jittered point is
  nearest it, weighted by a Gaussian of the distance in output pixels (sigma half a pixel); the clamp is the drawn 3 x 3's
  plain min / max box (the tighter variance box threw away details narrower than a drawn pixel in every frame that
  missed them); with no history the drawn frame is read bilinearly at the pixel's own point. At full scale none of this
  runs: the frame is the same as before. Views and slots are keyed by the output's size, so a scale change keeps the
  TAA history. lit reads its material pictures with `sampleBias` (new in the shader language) at a bias of
  log2(scale), the levels a full-size frame would pick.
- **Adaptive sharpening** (`sharpen.okayshader`, `ScreenEffects::ApplySharpen`, `UpscaleSettings::sharpen` 0.35,
  `OKAY_SHARPEN`), below full scale only: an unsharp mask of the four neighbours scaled by (1 - local contrast)^2 (the
  Michelson contrast of the five pixels' luma), held within a quarter of their range beyond their min / max. Without TAA it
  is a plain bilinear upscale (so a frame never comes out at the wrong size).
- **Dynamic resolution** (`RenderScaleController`, `UpscaleSettings::dynamic` / `targetMs`, `OKAY_DYNAMIC_RESOLUTION=<ms>`):
  the frame time (the device's GPU time where it measures it, else its CPU time) smoothed by an exponential moving average;
  nothing changes within +/-8 % of the target; above it the scale drops at once to what time-proportional-to-pixels
  predicts; below it the scale rises by at most 0.1 and only when the larger size is predicted to stay under 95 % of the
  target; 8 frames' hold after every change; steps of 0.05.
- **Settings.** `ScreenSettings::upscale` from three `RendererSwitch` entries: `RenderScale` (100 / 85 / 67 / 50 %;
  Low 67 %, Medium 85 %, High and Ultra 100 %), `Sharpening` (on at every level; it only runs below 100 %) and
  `DynamicResolution` (Off / keep 30 / 60 / 120 fps; off at every level). Low smooths edges over time (TAA), which the
  render scale needs. The environment variables above keep their exact values (`OKAY_RENDER_SCALE=0.6`, a sharpening
  strength, a target in ms). The editor's Graphics features window shows the three under "Resolution" (greyed out unless
  Smooth edges is "Over time"); the game's Settings screen has no room for them and follows its quality level.

**Checked** (Linux, OpenGL on llvmpipe; `okay_renderer_gl`, `okay_renderer`, `okr_shaders`):
- A rotated box and thin bars (1.3 output pixels wide, 4 apart) at 64 x 64, edge pixels against a 16-sample reference:
  TAA at full size 24.9; at 50 % (32 x 32 drawn) the first frame 56.5 and after 64 frames 20.3 (20.4 sharpened).
- A box moving 1.5 output pixels a frame at 50 %: 0 background pixels brighter than 24 behind it.
- The traced shadows, mirror reflections, SSR and the volumetric fog at 50 % (160 x 120 asked, 80 x 60 drawn, traced
  history 153,600 bytes = 32 a drawn pixel) against 100 %: 8 x 8 blocks' brightness differ by 0.46 on average, 7.3 at most.
- The controller (a modelled frame of 4 ms + 20 ms x scale^2, +/-0.3 ms of noise, target 16.7 ms): settles at 0.80 after
  one change and stays (0 changes in frames 200-400, none over the target by 5 %); when the load doubles it steps to 0.55
  on the first frame; back up to 0.75 when it goes back.
- At full scale every existing TAA and ray-tracing step passes unchanged; `sampleBias` builds for GLSL, HLSL, MSL and
  SPIR-V (the SPIR-V checker and the MSL checker learnt the Bias operand and `bias()`).

**Not done:** the dynamic scale on llvmpipe follows the device's CPU time (no GPU timer queries there); not measured on a
GPU; a change of size starts the drawn-size histories again (GTAO, clouds, the traced history); the editor's own render
scale still stretches without TAA. Direct3D, Vulkan, Metal: unverified.

Written from: temporal supersampling and upsampling by reprojection with a jittered sample pattern and a neighbourhood
clamp (L. Yang, D. Nehab, P. Sander, P. Sitthi-amorn, J. Lawrence, H. Hoppe, "Amortized supersampling", SIGGRAPH Asia
2009; B. Karis, "High quality temporal supersampling", SIGGRAPH 2014 course), the Halton sequence, the unsharp mask and
Michelson contrast, and a moving-average feedback controller with a dead band. Our own code; no other project's code read.

## Shadows: soft by distance, contact shadows, stable cascades, the cache (branch `local/okr-shadows`, 2026-12-08)

**What existed.** The sun's cascades (`PlanShadows`, one depth atlas) and the spot / point / area tiles, both read with the
hardware depth compare; the sun's filter: a ring of six taps, then a 12-tap Poisson disk whose radius widens by the sun's
Soft Edges times the share of the ring that was shadowed (not by the distance to the caster); the local tiles: the same
disk at a fixed radius. Cascades already tied to the world's texel grid (`shadowmath::CascadeSnapShift`, used by
`FitCascade`) with radii rounded to 9 % steps, and the outer 18 % of each cascade blended into the next (the last fades
out). The ray-traced shadows (above) soften with distance, but only where rays run. The flat "ground contact shadows" are
the planar fallback when shadow maps are off, not screen-space. Nothing kept a shadow map from one frame to the next.
`shadowmath` already had `PenumbraTexels` and `DiscTap` for the software renderer. Found with `grep` (as before,
`find_existing.py` was not used: it hung for others).

**What was added** (each a `RendererSwitch` at the end of the table, `SceneRenderer::ScreenSettings`, the editor's
Graphics features window under "Light and shadow"):

- **Soft shadows by distance** (`soft_shadows`, `OKAY_SOFT_SHADOWS`; from Medium). In the manner of percentage-closer soft
  shadows (Fernando 2005): a blocker search, then one filter whose radius is half the penumbra the blockers give by similar
  triangles. The sun's size is `shadowmath::SunHalfAngle(Soft Edges)` (0.27 to 2.6 degrees), a lamp's radius
  `shadowmath::LightSourceRadius(Soft Edges)` (2 to 32 cm, in `u_lightRect.w`), the same numbers the ray-traced shadows now
  take from there. lit has no room for a second, plain-depth sampler (16 are used), so the search reads only the compare
  samplers: 17 taps (the centre and a golden-angle spiral out to 60 texels), each compared at the receiver's depth and at
  six depths moved toward the light, the gaps whose penumbras would be 1, 3, 8, 20, 50 and 120 texels (for a lamp the
  points moved along the ray to it, so they stay on the same texel). The share of the blocked taps still blocked at each
  depth is the blockers' spread of penumbras; its integral is their mean penumbra (the mean of a quantity from its
  survival function). The filter: 32 taps of Vogel's disc, turned per pixel; each tap compares against the receiver's
  plane there (two tangents projected into the map; slope capped at 6, as `shadowmath::SlopeTan`), so a wide filter on
  sloped ground does not shadow itself. At least the old radius (ShadowSoftness texels). Off: the old filter, unchanged.
- **Contact shadows** (`contact_shadows`, `OKAY_CONTACT_SHADOWS`; from High, where corner shading is Detailed). The
  horizon AO pass (`gtao.okayshader` MODE 0) also marches, per pixel, 16 steps of a 0.4 m ray toward the sun
  (`ScreenSettings::contactLength`) through the motion pass's distances; a step behind a nearer surface by less than a
  quarter of the ray is blocked (near steps count fully, the far end and the picture's border fade). The result goes in
  the AO picture's blue, through the AO's temporal history (clamped to the 3 x 3 neighbourhood), and lit takes the
  minimum of it and the sun's shadow, last frame's, read where the point was then (as the AO itself). The sun only; not
  in a frame whose sun shadow is traced.
- **Cascade stability**: nothing new was needed (snapping and blending existed); a pixel test now checks it.
- **The shadow cache** (`shadow_cache`, `OKAY_SHADOW_CACHE`; every level). Per cascade tile and per local tile a key:
  the light's matrices, the atlas, and every caster the view would draw (the same tests as `DrawCasters`: object, mesh,
  its arrays, `meshhash::MeshSample`, model matrix), `SceneRenderer::ShadowViewKey`. A view whose key equals the one last
  drawn into its tile is kept: no draws, no clear. When every view is drawn, one clear as before; when only some are,
  each is drawn in a view the size of its tile (bgfx clears a view's whole rectangle), with the tile's own projection.
  A view with a skinned or Character caster is never kept. `Stats::shadowViewsDrawn`, `shadowViewsCached`,
  `cascadesDrawn`, `localTilesDrawn`.

**Checked** (Linux, OpenGL on llvmpipe; `okay_renderer_gl`, `okay_renderer`, `okr_shaders*`, `display_settings`):
- Sun, Soft Edges 1, a 3 m wall 5 m tall, the sun 40 degrees up: the edge's 10-90 % width 0.8, 2 and 4 m from the wall's
  foot 0.060 / 0.160 / 0.310 m against the formula's 0.064 / 0.160 / 0.321 m (0.687 x 2 tan(half angle) x gap); without
  soft shadows 0.060 m all along. The picture shows a small step in the edge's width about halfway along the shadow (where
  the cascade changes, most likely; not looked into).
- Point light (Soft Edges 1, a 0.32 m ball) 8-9 m away: 0.110 m at a 1.15 m gap (formula 0.073: the filter's floor of
  ShadowSoftness texels is wider there), 0.260 m at a 4.24 m gap (formula 0.366, 0.71 of it); without, 0.110 m at both.
- Contact shadows: a 6 cm cube the cascades leave out (2 casters left out): the floor just behind it 208 without, 168.3
  with; open floor 208 both.
- Stable cascades: an orthographic camera moved by 1/64 m (one pixel; the cascade's texel 0.0241 m): the picture moved
  back by that pixel matches the first exactly (mean 0.000, worst 0); unmoved it differs (mean 1.28).
- Shadow cache (3 cascades and a point lamp's 6 faces): frame 1 draws 9 views; a still frame draws 0 (0 shadow draws) and
  is the same picture (mean 0.000); one box moved beside the lamp: 3 views drawn (cascades 1 and 2, the +X face only), 6
  kept, the picture the same as with every view drawn (mean 0.000).
- Time on llvmpipe (one frame each, noisy): the soft-shadow scene 172 ms with them, 48 ms without; the cache scene 16 ms
  a still frame kept, 64 ms every view drawn.
- Two older steps counted the shadow views' triangles / casters on later frames of a still scene; with the cache those
  views are kept, so those two steps (LOD shadow casters, small casters) now turn the cache off while they count.

**Not done / unverified:** contact shadows only from the sun, only with Detailed corner shading, one frame late; the
blocker search is 119 compares a shadowed pixel plus 32 for the filter (llvmpipe numbers above; not measured on a GPU);
the cache's keys walk every caster of every shadow view every frame (CPU), and a lone-vertex edit that
`meshhash::MeshSample` does not sample is missed (as `MeshFor`); Direct3D, Vulkan, Metal unverified.

Written from: R. Fernando, "Percentage-Closer Soft Shadows" (SIGGRAPH 2005 sketch) for the blocker search and the
similar-triangles penumbra; the mean of a non-negative quantity as the integral of its survival function (our own way of
getting the blockers' mean from compare samples only); H. Vogel, "A better way to construct the sunflower head" (1979)
for the golden-angle taps; receiver-plane depth from the receiver's tangents (as `shadowmath::ReceiverPlaneShift`
describes); screen-space ray marching through a depth picture (M. McGuire, M. Mara, "Efficient GPU Screen-Space Ray
Tracing", JCGT 2014) for the contact ray; the disc's covered share (circle-segment area) for the 10-90 % width. Our own
code; no other project's code or shader read.

## Water (branch `local/okr-water`, 2026-12-08)

**What existed** (`find_existing.py` ran out of time; searched with `grep` for water, ocean, wave, caustics, refraction,
foam): the `Water` component (`Components/Water.hpp`: a CPU mesh animated every frame; the Classic sines, the Ocean and Calm
Gerstner waves of `Environment/WaterWaves.hpp` that the boat and floating things also read; a per-vertex "realistic look"
from `Environment/WaterShading.hpp`: depth colour, crest and shore foam, glow, ripples, rings, a noise look-alike of caustics,
an underwater fog that rewrites the scene's fog); `assets/shaders/okr/water.okayshader` (a custom surface with drifting ripple
noise, unchanged); OkayRenderer drew the Water's mesh as any alpha-blended item; the glass feature's copy of the opaque frame
(`ScreenEffects::RefractionCopies`); SSR as a post pass over opaque surfaces only. **Extended in place**: the component, its
two maths headers and lit; no second water.

| Piece | What it does | Switch (`ScreenSettings::water`; quality levels) | Component settings (saved) | Written from |
|---|---|---|---|---|
| Ocean waves | new `Water::WaveStyle::Spectrum`: a wind-wave spectrum (Phillips or JONSWAP with its fetch laws) on two cascades (`patchSize` and 0.1891 of it, split at \|k\| = 2 pi 24 / patch so no wave counts twice); the CPU's 64 x 64 FFT of cascade 0 moves the mesh and floats things (`waves::Ocean`, the same Displace / At / Height as the Gerstner field); on the GPU both cascades at 128 x 128 by an inverse FFT in compute every frame (`ocean.okayshader`: spectra at time t, 7 + 7 radix-2 rounds, the records), read per pixel by lit WATER: slopes and the Jacobian of the sideways shift, the normal of the shifted surface. Without compute, or the switch off: the 8 strongest short waves as Gerstner waves summed per pixel on the mesh's normal. The Ocean and Calm styles now sum their own Gerstner waves per pixel too | `OceanWaves` (on from High, Gerstner waves below; `OKAY_OCEAN_FFT`) | `style`, `spectrumKind`, `windSpeed`, `fetch`, `patchSize`, `choppiness`, `spectrumScale` (`waveDirection` is the wind's way, `waveSeed` the sea) | J. Tessendorf, "Simulating Ocean Water" (SIGGRAPH 2001 course notes); O. M. Phillips 1958 (in Tessendorf's form); K. Hasselmann et al. 1973 (JONSWAP); the Cooley-Tukey radix-2 FFT |
| Refraction and depth colour | the view ray bent by Snell's law (1.333) at the per-pixel normal, down to the scene as deep as it is straight below (the opaque scene's full-size distances, drawn before the water's view, `lineardepth`), the frame copy read there (the glass feature's copy; something in front of the water: straight through); Beer-Lambert absorption per channel along the bent path (`watershade::Absorption`: red 4 / clarity, green 1 / clarity, blue 0.5 / clarity) and the shallow-to-deep colour scattered in, lit like a surface | `WaterRefraction` (every level; off: straight through, the absorption stays; `OKAY_WATER_REFRACTION`) | `clarity`, `shallowColor`, `deepColor`, `refractionStrength` | Snell's law; the Beer-Lambert law |
| Reflections | water's own Fresnel (F0 2 %, Schlick); a screen-space march of the reflected ray through the same distances (32 steps growing by 1.2), what it hits from the copy, faded at the picture's edges; where it misses the environment cube or a reflection probe (lit's own) | `WaterReflections` (from Medium; `OKAY_WATER_SSR`) | (`reflectivity` is the older renderers' only) | screen-space ray marching as generally described; Schlick 1994 |
| Foam | on crests where the Jacobian is below `foamThreshold` (smoothstep over 0.35) and where the water is shallower than `shoreFoamWidth`, broken up by two drifting noise layers; foam is a rough white diffuse layer over the see-through water | `WaterFoam` (every level; `OKAY_WATER_FOAM`) | `foamAmount`, `foamThreshold`, `shoreFoamWidth`, `foamColor` | Tessendorf 2001 (the Jacobian of the choppy waves) |
| Caustics | a 256 x 256 picture on the water around the camera (40 m, snapped to its texels): sunlight refracted at the waves' normals onto a bottom `causticDepth` down, brightness = 1 / \|det dQ/dP\| of the landing points (gathered, central differences); lit WATER multiplies the bottom seen through the surface by it, the underwater pass the bottom seen from below; faded by depth | `Caustics` (from High; `OKAY_CAUSTICS`) | `causticStrength`, `causticDepth` | the area ratio of a refracted beam (M. Watt 1990, "Light-water interaction using backward beam tracing"); Snell's law |
| Underwater view | a full-screen pass after SSR when the camera is under a Water with `underwaterEffect`: per pixel the view ray from the near plane, its first stretch under the surface (the waves' tangent plane at the camera) up to the surface or the scene, absorbed by Beer-Lambert with the water's colour scattered in; the near plane cut by the surface splits at the exact line (a clean waterline); the water in front also makes the frame opaque there (the sky is drawn with the clear colour's alpha, 0 when the host shows its own backdrop, which showed through as a white band under the horizon until this was added); the surface seen from below shows the air through it, and past the critical angle mirrors the water (total internal reflection). The Water then leaves the scene's fog alone (`Water::RendererDrawsUnderwater`) | `Underwater` (every level; `OKAY_UNDERWATER`) | `underwaterEffect`, `clarity`, colours | the Beer-Lambert law; Snell's law |

**How it is drawn.** A visible Water's mesh is no longer an alpha-blended item: it draws with lit's `WATER` variant (built
with the renderer's CLUSTERED / RAYTRACED like lit) in the see-through view, after the frame copy, before the glass, with no
blending (it draws what is behind it). **Samplers:** lit WATER reuses the material slots water does not use (as the glass
reuses the AO slot): `mrMap` holds the distances, `emissiveMap` the caustics, `screenAo` the copy; the FFT ocean is a buffer
(`ocean`), so lit WATER CLUSTERED uses 13 textures + 3 buffers = 16. `SceneRenderer::WaterSurfaces()` (`OKAY_WATER=0`) draws
the Water as before. The FFT ocean and the caustics are computed for one Water a frame (the first visible); other Spectrum
waters sum their short waves per pixel. CPU forms: `WaterWaves.hpp` (`OceanCascade`, `Ocean`, the spectra, `Fft`),
`WaterShading.hpp` (`Absorption`, `CausticIntensity`, `UnderwaterLength`). The editor's Water inspector has the settings
(Waves: Ocean spectrum; Look: crest foam point, caustics, refraction) and the Graphics features window a "Water" group.

**Checked** (`water_visuals`, CPU; `okay_renderer_gl` on llvmpipe, numbers in the test output): JONSWAP's energy against its
closed form (gamma 1: alpha g^2 / (5 wp^4)), its peak at wp, the same energy over the wave-vector plane; Phillips' against
A pi L^2 / 2; the random amplitudes' mean square against E(k) dk^2 / 2 over 400 seas; Parseval for one sea; every field of
both cascades' FFT against the direct sum of the waves (16 x 16); the choppy shift bunching the highest crest (J < 1);
Beer-Lambert per channel; caustics 1 on flat water, mean near 1 and focused lines under a wave; the underwater length
switching at the surface (1 mm either side) and splitting a near plane at the tangent plane. On the GPU: a white bottom
seen through 0.5, 1, 2 and 3 m of water against Beer-Lambert per channel; a bottom edge moved to the column Snell's law
predicts (and not moved with refraction off); foam at the pixels whose Jacobian (CPU) is below the threshold and none on flat
water, for the Gerstner waves and for the GPU's FFT ocean against the CPU's FFT of the same waves; caustics raising the
bottom's variance and keeping its mean; a red block mirrored in the water by the screen-space march; under the surface a
white wall fogged as Beer-Lambert predicts, unfogged 6 cm above, and the fog starting at the row where the surface cuts the
near plane. **Not done:** ray-traced reflections on the water (the trace passes record one reflection per pixel, for the
opaque surface behind the water; the water uses SSR, then the environment or a probe); the caustics' picture is from cascade 0 only (the short waves are finer than its texels) and for one
depth and one Water a frame; the waves' horizontal shift is left out of the caustics; the underwater pass uses the tangent
plane at the camera (far waves seen from below are their mean level); the water's own motion is not in the motion picture
(TAA reprojects it by what is behind); no wave-to-wave reflections between waters. Direct3D, Vulkan, Metal: unverified.
Not measured for speed (owner: speed later).

## Round 6: the gaps of shadows and water (branch `local/okayrenderer-r6`, 2026-12-08)

**What existed:** round 5's sections above ("Shadows: ...", "Water"); extended in place (lit, gtao, caustics,
underwater, `Water.hpp`/`.cpp`, `SceneRenderer`), no second copy.

- **Soft shadow width along an edge.** Round 5's note of "a step about halfway along the shadow" was measured: in its
  scene the whole edge is in one cascade (cascade texels 5.5, 6.6, 7.8 mm), and the width over the formula's jumped
  between 0.77 and 1.35 every few tens of centimetres (a step of 0.35 between samples 0.25 m apart). The cause: every
  search tap compared at the same six penumbra steps (1, 3, 8, 20, 50, 120 texels), so the estimate only knew which
  step bracket the gap was in (a staircase). Now each tap's steps are `l x 2.6^j` (j 0..5) with `l = 1.2 x 2.6^u`, u
  staggered over the 17 taps by the golden ratio, and each tap's own integral of "still blocked" over the penumbra (by
  trapezoids) is summed; divided by 1.158, the trapezoids' mean overshoot for a sharp step worked out over the staggered
  starts (1.10 to 1.22). The steps also reach 3 times further (the widest gaps were underestimated). At a cascade seam the
  search's reach, steps and the filter's floor are in `txRef` metres (the picked cascade's texel, moving to the next one's
  across the 18 % blend band), so both cascades of the band measure alike. Measured (`okay_renderer_gl`, Soft Edges 1,
  2 to 5 m from the wall every 0.25 m): from above, ratio 0.90 to 1.00, largest step 0.10 (before: 0.77 to 1.35, 0.35);
  from a low camera along the shadow, crossing cascade 0 to 1: ratio 0.82 to 1.06, step at the seam 0.04 (before 0.66 to
  0.93, seam 0.03: the seam itself was not the problem).
- **A lamp's penumbra at 0.71 of the formula.** Found: the search worked in `tw`, a tile texel's world size on the
  tile's axis, but the filter's radius was then used in tile texels; off the axis a cube face's texel is smaller (cos of
  the angle across, cos squared along it; here cos 0.75). Now the filter's disc lies square to the light's ray and each
  tap is carried into the tile by the map's own scale there (two tw steps square to the ray projected into the tile).
  Measured: 0.350 m against the formula's 0.366 (0.96; before 0.260, 0.71).
- **Contact shadows without lag, and for lamps.** A distance pre-pass of the opaque scene (view 68, `lineardepth`, the
  same picture the water and the volumetric fog read, so they no longer draw their own that frame) and the screen-shadow
  pass (view 69, `gtao` MODE 3) before the colour pass: per pixel the 16-step contact ray toward the sun (blue) and
  toward the two shadowed local lights brightest at the camera (green, alpha; `u_contactLights` names them in lit), and
  last frame's AO carried to this frame's pixels (red). Lit reads this one picture at its own pixel in its screenAo slot
  (no new sampler). Contact shadows no longer need the horizon AO. `gtao` MODE 0 no longer marches them. Measured: the
  6 cm cube moved 0.3 m for one frame: behind it now 119.7 (open floor 208), where it was 208.0 (before: 208.0 and 143.0,
  the shadow a frame behind); a point lamp with the cube casting no map shadow: 212.0 without, 115.3 with (before: no
  change). `Stats::contactLights`. Views from the clouds on moved up by 2 (table above).
- **Water in TAA.** After the post chain, before TAA, each Water's mesh is drawn into the motion picture with its own
  corners' last-frame positions (`DrawDeformedMotion`, as a CPU-skinned rig), depth-tested against the opaque scene's
  motion depth. After every other reader of that picture (AO, SSR, motion blur), which keep the scene under the water.
  Measured: a sea of still waves carried 0.12 m a frame: TAA against the same frame without it 1.47 (still sea 0.36;
  before 6.06). `Stats::waterMotion`.
- **Several Waters a frame.** `WaterPasses` keeps 4 ocean slots (waves at rest and finished records each; one per
  distinct spectrum and time, waters with the same share one; a slot keeps its waves so a still spectrum is not uploaded
  again) and a 2 x 2 caustics atlas (one 256 x 256 tile per Water; lit reads tile `u_waterCaustic.w - 1`, the underwater
  pass `u_uwCaustic2.zw`). The underwater pass takes the Water the camera is under. Measured: two seas of different winds
  side by side: 2 FFT oceans, 2 caustics tiles, the second sea's half identical to it drawn alone (mean difference 0.00;
  before 19.50, it took the Gerstner stand-in and no caustics); the same spectrum twice: 1 FFT. `Stats::oceanFfts`,
  `causticWaters`.

**Not done:** ray-traced reflections on water (done in round 7, below); the contact pre-pass draws items one by one (not instanced; the
instancing unit test now turns contact shadows off), and the contact shadows have no temporal smoothing of their own
(TAA smooths them); the water's motion is its mesh's (heave, its object), not the waves' travelling pattern, and motion
blur does not see it; more than 4 spectra or 4 Waters a frame take the old fallbacks. Direct3D, Vulkan, Metal: unverified.

Written from: R. Fernando, "Percentage-Closer Soft Shadows" (2005) and the survival-function mean (as round 5); the
golden-ratio sequence for staggering (low-discrepancy sampling as generally described); the pinhole projection's
derivative for the cube face's texel size; McGuire and Mara 2014 for the contact rays (as round 5); motion vectors as
in motion.okayshader. Our own code; no other project's code read.

## Round 7: ray-traced reflections on water, the water in motion blur, the distance pass instanced, smoothed contact shadows (branch `local/okayrenderer-r7`, 2026-12-08)

**What existed:** rounds 5 and 6 above ("Ray tracing", "Water", "Round 6"); extended in place (raytrace, rtresolve, lit
`WATER`, lineardepth, gtao, `SceneRenderer`, `PostPasses`), no second copy. Views from the clouds on moved up by 1 (table above).

- **Ray-traced reflections on water.** The trace passes' results gain a fifth record per pixel (`kRtRecordsPerPixel`):
  the nearest water surface's traced reflection (colour, 1 where its ray hit). It lives in the same buffer lit RAYTRACED
  already reads (the light clusters' lists, or `m_rtOut`), so lit's CLUSTERED + RAYTRACED + WATER program stays at 13
  textures + 3 buffers = 16 stages: no sampler was added, so none had to be freed (`okr_shaders` checks the 13 + 3 and
  that the water reads one record more than plain lit). When a Water is in a traced frame, two extra passes run before
  the resolve: lit `WATER 2` (the same water program, writing the normal it shades each pixel with: the waves per pixel,
  the ripples) into an RGBA16F picture (view 60, `kRtWaterNormalView`), then raytrace `MODE 1 WATER` (one mirror ray per
  water pixel along that normal, water's roughness 0.05, no SSR mask) into another (view 61, `kRtWaterView`). The resolve
  (moved from view 4 to view 68, `kRtResolveView`, so it runs after both) writes the record; lit WATER mixes it over the
  environment / probe by the share that hit, and its own screen-space march still goes on top where it hits. A water the
  camera is under is not traced (from below lit WATER shows the air and mirrors the water). In a traced frame local
  shadow tiles stop at 56 (views 60-61 are the water's). `Stats::rtWater`, `rtWaterDraws`.
- **Motion blur sees the water.** `PostTargets::beforeMotionBlur`: the post chain calls the renderer just before motion
  blur, after the ambient occlusion, and the Water surfaces' own motion is drawn into the motion picture there (the same
  draw as round 6's, once a frame); TAA after the chain then reads it too (when motion blur is off it is drawn just
  before TAA, as before). SSR and the AO still read the opaque scene under the water.
- **The distance pass is instanced.** `lineardepth INSTANCED`; `DrawLinearDepth` draws through `DrawOpaqueItems` (the
  trace passes' grouping by mesh entry), so the contact shadows' pre-pass (view 68), the water's and the fog's distances
  and the occluders' picture draw copies of one mesh in one draw. `Stats::distanceDraws`, `distanceInstancedDraws`. The
  `okay_renderer` instancing step runs with contact shadows on again: 24 cubes, 1 distance draw.
- **Contact shadows smoothed over time.** `gtao MODE 4` (view 70, `kScreenShadowHistView`) right after MODE 3: last
  frame's smoothed picture read where the pixel's point was then (last frame's view-projection), clamped to this frame's
  3 x 3 minimum and maximum, and `ScreenSettings::contactHistory` (0.8) of it kept, less where the clamped history differs
  from the 3 x 3 mean by 0.3 to 0.6, none past that. Two RGBA8 pictures swapped each frame; lit reads the newest. Started
  again after a frame without it or a size change. `Stats::contactHistory`.

**Checked** (Linux, OpenGL on Mesa llvmpipe under Xvfb; each new check failed before the change):
`okay_renderer_gl`: a red glowing block above the top of the view: the water at its mirror image is red 124 / 0 / 0
traced, 2 / 2 / 2 without the rays (before: 2 / 2 / 2 traced too); rows with red: 16 flat, 69 with the ripples' normals
(the rays follow lit's per-pixel normal), 0 without the rays. A sea of still waves moved 0.4 m a frame with motion blur
and no TAA: the frame against the same without blur differs by 3.15 (before 0.00: the water was not in the motion
picture), a still sea 0.00. Contact shadows without TAA on a still scene: the mean frame-to-frame change of a pixel around
the cube 1.939 raw, 0.384 smoothed (before 1.966 and 1.921: no smoothing); the cube moved 0.3 m: on the first frame the shadow behind it
reads 170 against 150 unsmoothed (open floor 208, the old spot 207.3: no ghost). `okay_renderer` (Noop): 1 distance draw of
24 copies with contact shadows on (before: 24 draws, the check failed). `okr_shaders`: lit WATER 2, raytrace MODE 1 WATER,
rtresolve's `rtWater`, lineardepth INSTANCED, gtao MODE 4 build in every target (5 new checks failed before).

**Not done:** the waves' own travel in the motion vectors: lit WATER shades at each point's rest position, where the pattern
is a sum of waves running at different speeds and ways (deep-water dispersion), so no single motion per pixel moves all of it;
an estimate (the slopes' optical flow, exact for one wave) was not built; the motion picture keeps the mesh's own motion (the
heave, the object). The water's traced reflection has no temporal history or spatial smoothing (a mirror at roughness 0.05;
foam's roughness is not traced); one water normal per pixel (the nearest water). The contact shadows' smoothing trades a
little lag on a shadow's first frame (170 against 150 above) for about 80 % less flicker. Direct3D, Vulkan, Metal: unverified (not
run here). Speed not measured (owner: speed later).

Written from: the law of reflection and Schlick's Fresnel (as rounds 5 and 6); B. Karis, "High Quality Temporal
Supersampling" (SIGGRAPH 2014) for the neighbourhood clamp; motion blur's input as the round-6 water motion. Our own code;
no other project's code read.

## Round 8: the waves' travel in the motion picture, the sky's motion, contact shadows for six lamps (branch `local/okayrenderer-r8`, 2026-12-09)

**Chosen** from round 7's "not done" and the UNFINISHED row (none about speed or Direct3D / Vulkan / Metal checks): the
water's look smeared by TAA when its waves run (a visible smear on every running sea, the biggest visible gap left in
the water); the sky not moving in the motion picture when the camera turns (TAA left a trail of the sun and clouds, and
motion blur never blurred the sky: a camera effect a game shows at once); contact shadows for only two lamps (a room with
more lamps lost them). Lens flare (not built) was left for a later round: it needs a scene setting, a switch, the editor
and the saved record, and these three were smaller and closer to work already open.

**What existed** (searched with `grep`: flow, optical, motion, phase speed, sky motion, camera rotation, contactLights, RGBA32F):
round 6's water motion (`DrawDeformedMotion`: each corner's last world position), the motion pass (`DrawMotion`,
`motion.okayshader`) leaving the sky empty (alpha 0), TAA and motion blur treating alpha 0 as "does not move", and the
screen-shadow picture (`gtao` MODE 3 / 4) in RGBA8 with two lamp channels. Extended in place; no second copy.

- **The waves' travelling pattern in the motion picture.** `waves::PatternFlow` / `PatternFlowFit` (`WaterWaves.hpp`):
  the one sideways velocity that best carries the surface's slopes from one moment to the next, by least squares on the
  optical-flow constraint over the sum of waves: (sum W k k^T) v = sum W w k with W = A^2 |k|^2 (each wave's slope), a
  2 x 2 system; exact for one wave (its phase speed along it), with a coherence (the share of the pattern's change it
  explains; 0 for two equal waves running opposite ways). `Field::Flow()` for the Ocean and Calm styles, `Ocean::Flow()`
  (both cascades' 8,192 modes, worked out once per spectrum) for Spectrum, `Water::PatternFlowNow()`. In
  `DrawDeformedMotion` a Water's corner's last-frame place is its place now carried back by v x (the water time between
  the frames) through last frame's model matrix, mixed with the corner's own last place by the coherence.
  `WaterSettings::patternMotion` (on), `Stats::waterPatternMotion`.
- **The sky's motion.** `SceneRenderer::DrawSkyMotion`: at the end of the motion pass a quad over the view just inside
  the far plane, each corner's last place the same offset from last frame's eye (so its motion is the camera's turning
  only, exact per pixel), depth-tested so it fills only the empty pixels, written with alpha 0.25: below the 0.5 that AO,
  SSR and the contact shadows read as "a surface", above the 0.1 that TAA (when no surface is in its 3 x 3) and motion
  blur now read as "moves". `ScreenSettings::skyMotion` (on), `Stats::skyMotion`, `ViewState::eye`.
- **Contact shadows for six lamps.** The screen-shadow picture is RGBA32F (`TextureFormat::RGBA32F` added to the device;
  `Caps::targetFormats`): red the AO, blue the sun, green lamps 1-3 and alpha lamps 4-6, each lamp 8 bits of one whole
  number (q1 65536 + q2 256 + q3, exact in a 32-bit float). `gtao` MODE 3 marches 7 rays; MODE 4 takes the numbers
  apart, reads its history texel by texel and blends it bilinearly itself, clamps and blends each lamp, and packs again;
  lit reads its screenAo slot unfiltered when packed and takes the numbers apart (`u_contactLights[4]`: places, the
  packed flag, strengths). No sampler added. Where the device cannot draw RGBA32F (or making it fails), the RGBA8 layout
  with two lamps as before. `ScreenSettings::contactLamps` (6), `Stats::contactPacked`.

**Checked** (Linux, OpenGL on Mesa llvmpipe under Xvfb, `okay_renderer_gl`, 630 checks, 0 failures; the "before" numbers
are the same scenes with the new switch off, which is the old path):
- One running wave (Ocean style, 4 m), TAA against the same frame without it: still waves 0.97, heave only (before) 12.54,
  carried by the pattern 4.57; six waves (coherence 0.98): 0.72 / 10.77 / 4.24. CPU: one wave's flow equals its phase
  speed along it (coherence 1.0000); two opposite waves 0 (coherence 0.0000); the default JONSWAP sea (1.553, 0.007) m/s,
  coherence 0.878.
- The camera turning 4 degrees a frame toward the procedural sky's sun, motion blur against a still camera's blurred frame:
  79 pixels changed by more than 8 grey levels with the sky's motion, 0 without (before); TAA against the frame without it
  while turning 1.5 degrees a frame: 0.34 with, 1.41 without (still camera 0.67).
- Six lamps on a ring around a 6 cm cube with no map shadow: behind the cube away from each lamp the floor is darker with
  contact shadows for all six (6 of 6 darkened by more than 8 grey levels, e.g. 232.0 -> 222.0), 0 of 6 with the two-lamp
  layout (each strip there gets only a few levels from the two picked lamps); `Stats::contactLights` 6 / 2.
- Round 7's moved-cube check (the contact shadow's strength on its first frame) is now the mean of four moves: single
  moves measured 123 to 179 depending on the frame number (the rays' jitter and the 3 x 3 clamp), so adding steps before it
  made it fail; the mean 157.5 (open floor 208).
- `PassProgram::AllUnboundDraws()` 0.

**Not done / unverified:** the running waves keep about 4 grey levels of error over still waves under TAA (also with a
mesh of 256 x 256 cells: still 1.02, heave 6.63, carried 4.45), not explained yet (the view-dependent glints, which do
not travel with the pattern, are the first suspect; not measured). A spectrum running every way (Phillips, symmetric
about the wind) has a low coherence and keeps more of the heave. The sky's motion does not include clouds' own drift.
Contact shadows: at most six lamps (the brightest at the camera), seven rays of 16 steps a pixel (not measured for speed;
owner: speed later); RGBA32F render targets are not checked on Direct3D, Vulkan or Metal here (bgfx reports them on
all; the RGBA8 fallback is used where the caps say no). Direct3D, Vulkan, Metal: unverified.

Written from: the optical-flow constraint (brightness constancy, B. Horn and B. Schunck, "Determining Optical Flow",
1981) and least squares, worked out here for a sum of travelling waves; the deep-water dispersion relation w^2 = g k
(as round 5); the perspective projection of a direction (a point infinitely far moves only with the camera's turning);
whole numbers in IEEE 754 single precision (24-bit significand) for the packing. Our own code; no other project's code read.

## Round 9: the running waves' TAA smear found and fixed, lens flare (branch `local/okayrenderer-r9`, 2026-12-09)

**Chosen** from round 8's "not done": the smear TAA left on running waves (about 4 grey levels over still waves, cause
unknown) and lens flare, which round 8 left because it needs a scene setting, a switch, the editor and the saved record:
all four are done here. The clouds' own drift in the sky's motion (round 8's third gap) is not done (below).

**What existed** (searched with `grep` / `rg` for flare, lens flare, ghost, starburst, halo: nothing in the code; the camera
effects' plumbing of round `local/okr-post` for the pattern; `find_existing.py lens flare` ran for over 20 minutes on this
machine and was stopped): the camera effects (`PostPasses::Apply`, `CameraEffectSwitches`, `PostChainSettings`, the
`postcam` record, the editor's Post-processing panel, the `RendererSwitch` table), TAA (`taa.okayshader`), the water's
foam (lit `WATER`). Extended in place; no second copy.

**1. The smear's real cause, measured** (a scratch copy of round 8's scene, OpenGL on Mesa llvmpipe, mean grey-level
difference of the TAA frame against the same frame without anti-aliasing over the near sea): one wave still 0.92, its
waves running 4.41; **a sea of still waves moved rigidly toward the camera at the wave's phase speed (the same motion on
screen, about a pixel a frame) 3.69**. So almost all of it was not about the waves: anything moving at a fraction of a
pixel a frame got it. Ruled out one by one with shader copies (`OKAY_SHADER_DIR`): the history clamp (without it: worse,
4.73 / 5.46), the sun's glints (water's specular off: 4.59, no change), the foam's break-up pattern (frozen: 4.41 -> 4.03,
a tenth of it; it stood still while the crests ran through it). The cause: the history is read between its texels every
frame, and the Catmull-Rom filter loses a little fine detail there; kept frame after frame (weight 0.9), the loss
compounds: for a pattern 4 pixels across read half a texel off, the filter's response is 0.88 and the history keeps
0.1 / (1 - 0.9 x 0.88) = 0.49 of the contrast. Lowering the history's weight for moving pixels brought the error down in
proportion (x 0.7 when moving: 2.25 / 2.88), which confirmed it.
- **The fix in TAA:** the history counts less the further between its texels it is read: weight x (1 - 0.6 (fx + fy)), f
  the distance from the nearest texel centre per axis (`TaaSettings::subTexel`, 0.6; 0 the old weight; `u_taa2.y`). 1 for
  a still picture or motion by whole pixels. 0.5 / 0.6 / 0.8 / 1.0 measured; 0.6 keeps at least 0.36 of the history at
  the worst place (half a texel off on both axes).
- **The foam rides the waves:** lit's foam pattern is read at the rest point minus the pattern's drift (`u_waterFlow`:
  `waves::PatternFlow` x its coherence, the velocity the motion picture carries the water by) x the water's time, so it
  travels with the crests, with the pattern's motion on (`WaterSettings::patternMotion`, on; any anti-aliasing: the look
  does not depend on TAA). `OKAY_WATER_PATTERN_MOTION=0` turns both off: `check_backend.py` sets it, since the old
  renderers' foam stands still (the bench's water scene was DIFFERENT with it, 1.30 % bad; "close" without).
- **Numbers** (the new step in `okay_renderer_gl`, where the steps before put the jitter elsewhere): one wave still 0.77,
  moved rigidly 2.22 (4.01 with the old weight), its waves running 2.54 (3.98 with the old weight, the foam already
  riding); six waves still 0.49, running 2.43 (4.08). Round 8's own step now: carried 2.77 (was 4.57), six waves 1.57
  (4.24). What is left over the still sea (about 1.5 grey levels) is TAA's softness on anything moving at fractions of a
  pixel, the same for the rigid sea; less of it would mean less history, so less smoothing of moving edges.
  Those are single frames. A moving picture's error swings with the frame's place in the jitter cycle (the newest
  frame counts for more now, and it is drawn up to half a pixel off): the running wave 2.02 to 3.45 over the 8 places,
  the moved sea 1.87 to 3.25 (old weight: 3.97 to 4.35 and 3.69 to 4.10); at two of the eight places the weighting
  takes only a fifth off, not a third. The step now takes each number as the mean over a whole cycle (the test's
  `RunningSeaTaaError`): moved 2.46 to 2.53 (old weight 3.94 to 4.10), running 2.55 to 2.60 (4.11 to 4.26), six waves
  2.11 to 2.14 (4.32 to 4.37), whatever was drawn before; with single frames it failed on Direct3D 11 (WARP) and with
  `OKAY_TEST_SHOTS`. Not looked at yet: whether that swing shows as a shimmer on moving water.

**2. Lens flare** (`flare.okayshader`, `PostPasses::RecordLensFlare`; the CPU form in `CameraEffects.hpp`: `SunInPicture`,
`FlareEdgeFade`, `SunVisibility`, `FlareGhostMag`). In the frame's linear light, after bloom and before the uber pass:
the light above a threshold (4 in the HDR chain: over the gradient sky's halo, under the sun's disc and a lit bulb; 0.98
for a frame already in display values) at quarter size, its luma capped at 16; the chain's gaussian ("post blur", reused)
before the ghosts (the smaller copies would skip texels) and after; five ghosts (copies magnified -0.6, -1.05, 0.45,
-1.7, -2.6 about the picture's centre, each tinted and read slightly apart for red, green and blue) and a halo (the
picture mirrored through the centre, spread over a ring of 0.32 picture heights); then the composite adds them x the
strength, plus the sun's star where the sun is in front of the camera: a soft glow and six spikes with six thinner ones
between (the aperture's blades), its visibility the share of 16 points on the sun's disc the depth picture shows as sky
(a wall in front: no star), fading out as the sun leaves the picture by a quarter of it. Six passes at quarter size and
one at full size; textures bound right before each submit (`AllUnboundDraws` 0).
- **When it runs:** inside the post chain. On its own it starts the chain only while the sun is in front of the camera and
  near or in the picture (and the sky is drawn); other bright light (a lamp's bulb) flares whenever the chain runs for
  something else. A scene with no post effects and no sun in view keeps the plain path.
- **Settings:** the scene's `post.lensFlare` (on, rule 17) and `lensFlareStrength` (1; 0 to 4), saved in `postcam` as
  `flare` / `flareStr` only when changed (a file from before loads with the flare on); the editor's Post-processing panel
  ("Lens Flare", "Flare Strength"); the player's switch "Lens flare" (`RendererSwitch::LensFlare`, key `lens_flare`, on at
  every level, `OKAY_LENS_FLARE=0`), shown under "Camera" in the editor's Graphics features window;
  `CameraEffectSwitches::lensFlare`; `Stats::lensFlare`, `Stats::sunStar`. The old renderers have no flare:
  `okay_renderer_gl` turns it off for its comparisons with them, and `tools/render_bench/check_backend.py` sets
  `OKAY_LENS_FLARE=0` (9 of 9 scenes "close" or "same" on Linux OpenGL with both round-9 variables set).
- **Measured** (`okay_renderer_gl`, 192 x 108, the physical sky, the sun up and right of the centre; the frames with and
  without the flare both through the HDR chain): the star's ring (2 to 10 disc radii) 3.70 grey levels brighter, the
  ghosts' half of the picture 6.47; with a wall over the sun 0.01 / 0.00; the switch off: 0.000 and the flare not run; the
  sun behind the camera: neither the flare nor the chain run. On the gradient sky (its disc about 10 in linear light) the
  ghosts are faint; the physical sky's disc is thousands.

**Checked** (Linux, OpenGL on Mesa llvmpipe under Xvfb, `okay_renderer_gl` 648 checks, 0 failures; `okay_renderer` on Noop:
the flare runs in the chain, off with its switch, the switch follows `DisplaySettings`, `postcam` saved and loaded, an old
file and a hostile strength; `display_settings`: the switch's key, label, variable and levels; `okayui_editor_panels`: the
Post-processing panel's two golden pictures redrawn, as they were already out of date since the camera effects' rows
(Automatic Exposure, Colour Look-up Table, Motion Blur; the new Lens Flare rows fall below the picture); `okr_shaders`,
`okr_shaders_gl`, `okr_shaders_bgfx` with `flare` in the programs list and precompiled for exported games;
`water_visuals`; `check_backend.py --expect OpenGL` 9 of 9). The new checks fail before
round 9: the running wave's error against the still sea (3.98 against a limit of 3.38) and against the old weight (the
same number before), the flare's differences (0 without it).

**Not done / unverified:** the clouds' own drift in the sky's motion (round 8's gap): the sky's motion quad would need the
clouds' coverage per pixel to mix the wind's motion in, and the motion pass runs before the clouds are drawn; left for a
later round. The flare's ghosts and halo come from the bright parts of the picture only (a light off the picture makes no
ghost); no anamorphic streaks, no dirt texture; the star has one fixed shape (six blades). The TAA weighting trades a
little smoothing of moving edges for sharpness (not measured as flicker). Direct3D, Vulkan, Metal: unverified (the WARP
job's margins are guesses of about 25 %); not measured for speed (owner: speed later).

Written from: the Catmull-Rom (cubic convolution, a = -0.5) kernel's frequency response, worked out here; the
exponential history of TAA as a geometric series; the optical flow of round 8. Lens flare from the physics of a camera
lens: reflections between glass surfaces make images magnified about the optical axis (the ghosts' positions on the
line through the light and the picture's centre follow from that), a ring from the mirrored picture, diffraction by an
aperture's straight blades making spikes at right angles to them; interleaved gradient noise (Jimenez 2014) to turn the
halo's reads. Our own code and formulation; no other project's code read. The look (a star of six spikes, a row of
tinted discs) resembles what photographs and many games show; nothing was taken from a particular product.

## Round 10: what a modern renderer shows that was missing; lit, shadowed and soft particles; lamps with a size (branch `local/okayrenderer-r10`, 2026-12-09)

**The audit.** Each item was checked against the code before it was called missing (`rg` over `engine/`,
`assets/shaders/okr/` and the feature map; `find_existing.py` was not run: it takes over 20 minutes here).

| What a modern game renderer shows | State before this round | Where the code shows it |
|---|---|---|
| Transparent objects drawn back to front | **has** | `Render/Visibility.cpp` (`optimize::DrawOrder`: transparent items after the opaque ones, far to near) |
| Glass that bends what is behind it | **has** | lit's transmission (`Pbr.hpp` `RefractInto`, `ScreenEffects::RefractionCopies`) |
| Shadows from see-through things | **missing** (done in round 11) | `Visibility.cpp` `OpaqueAnyView`: an object with alpha under 1 casts no shadow at all; glass (`transmission`) casts a full black one. No tinted or partial shadow in the maps or the rays. Round 11: the shadow tint maps |
| Blending that does not depend on the order (OIT) | **done (round 13)** | weighted blended OIT for the alpha-blended items ("Round 13" (e)); round 14: the particles and glass with transmission in it too; round 15: the water split at its level (what is under it refracted, what is above it over it) |
| Particles lit by the scene's lights | **missing** (done here) | `particles.okayshader` multiplied the picture by the particle's colour only |
| Particles soft against the scene | **missing** (done here) | the depth test alone: a hard line where a puff meets the ground. Round 15: also near the camera and against the water's surface |
| Particle flipbooks (a picture of animation frames) | **missing** (done in round 15) | `ParticleSystem` had one picture for the whole life; round 15: a grid of frames played over the life, the frames mixed |
| Particles in the sun's shadow | **missing** (done here) | no shadow read in the particle pass |
| Particles in the motion picture (TAA, motion blur) | **missing** (done in round 12) | `motion.okayshader` draws the opaque meshes and the water only; moving particles are smoothed with the motion of what is behind them |
| Particles casting shadows | **missing** (done in round 12) | the shadow passes draw meshes only |
| Cut-out materials (leaves, fences: a picture's alpha cuts holes) | **missing** (found in round 11; done in round 12) | lit never reads the colour picture's alpha and `MeshRenderer` has no cut-off value; `shadow_cutout.okayshader` exists but only tests and the precompile list build it |
| Rectangle area lights with a proper highlight | **has** | lit: 3 x 3 points for the diffuse, the panel's point nearest the mirror ray for the highlight |
| Ball and tube lamps (a highlight in the lamp's shape) | **partly** (done here) | every point / spot light was a pinpoint in the highlight; only the soft shadows knew a size (`shadowmath::LightSourceRadius`, from Shadow Softness) |
| Skin (light spreading under the surface) | **done (round 13)** | `subsurface`: wrapped diffuse and light through thin parts; round 13 spreads the diffuse light across the surface in screen space by Light Spread ("Round 13" (c)) |
| Hair | **done (round 13)** | the Hair shader: Kajiya-Kay with two shifted highlights ("Round 13" (f)); round 14 strands and light through them; round 15 a strand picture's ends and light inside the hair |
| Cloth sheen, clear coat, brushed metal | **has** | "Decals and richer material models" above |
| Glowing surfaces lighting the scene without ray tracing | **partly** | `Light.hpp` `ApplySceneLight`: an object with `glowLightRange` becomes a small lamp of its colour (no shadow); with ray tracing the probes' rays see emission. Round 16: the lamp has the object's size and shape (a ball or a tube) |
| Bounced light without ray tracing | **done (round 13)** | baked first-order probes; round 13's screen-space bounce ("Round 13" (d)), on screen only |
| Reflection probes with parallax correction | **has** | lit: the box projection of `ReflectionProbe` (`ReflectionProbes.cpp`) |
| Terrain: layers blended by a painted map, by height | **done (round 13)** | a Terrain's painted layers blended per pixel with Height Blend ("Round 13" (b)); `terrain.okayshader` (by slope and height) unchanged; no blending of objects into the ground |
| Depth in flat surfaces (parallax occlusion, displacement) | **missing** (parallax occlusion done in round 11; no displacement of the mesh) | lit has normal maps only. Round 11: `MeshRenderer::heightMap` |
| The clouds' own drift in the sky's motion | **done (round 13)** | clouds MODE 5 ("Round 13" (g)) |

**Chosen:** the particles (their light, the sun's shadow on them, soft edges) and lamps with a size. Why: smoke, dust, rain
and snow are in most scenes and looked pasted on (full bright at night, a hard line at the ground); every lamp's
highlight was a pinpoint however big the lamp. Neither is speed work, and neither touches mesh selection or mesh upload
(another agent's work this round). **Not chosen**, although it would show: shadows from see-through things. It changes which
meshes the shadow passes take (`Visibility.cpp`'s caster rules), which is where the level-of-detail work is being done
this round; left for the next.

**What existed** (searched with `rg` for soft particle, depth fade, particle light, sphere light, tube, area light,
source radius): the particle pass (`ParticleFramePass`, the RHI pass's gathering), the opaque scene's distance picture
(`DrawLinearDepth`, drawn early for the contact shadows), the sun's cascades as the volumetric fog reads them, lit's
fixed light list and its rectangle panel code, the soft shadows' light radius. All extended in place; no second copy.

**1. Particles take the scene's light** (`particles.okayshader`, `ParticleFramePass::Draw`, `ParticleFrameLight` in
`FramePasses.hpp`). A particle system has a new **Lit by Lights** value (`ParticleSystem::lighting`, 0 to 1, 1 by default):
1 is lit like smoke, dust, rain or snow; 0 shines by itself as every particle did before (fire, sparks, magic); between
is a mix.
- **What lights them:** the ambient light (from above and below, as lit's hemisphere) and the frame's first 16 lights (the
  lit program's fixed list: the sun, point and spot lights with lit's own falloff and cone; an area light counts as a
  point). The light is worked out at the four corners of each particle's quad and blended across it.
- **A side that faces the light:** a puff has no surface, so each corner gets a made-up facing: toward the camera,
  leaning outward toward its own corner (1.5 x the corner's offset), like a ball seen from the front. A light counts
  0.25 + 0.75 max(N . L, 0): in full where the corner faces it, a quarter where it faces away (smoke lets light through).
  So a puff is brighter on the side its light comes from.
- **The sun's shadow** (`receiveShadows`, on): the light whose shadow the cascades hold is kept apart and, per pixel, goes
  through the cascade the pixel's world point lies in (one hardware compare, the tap's 2 x 2 blend; the fog's cascade
  rule). In a frame whose shadows the rays trace, the cascades are now also drawn when a lit particle system wants them
  (they were drawn there only for the volumetric fog).
- Without the HDR chain the sum rolls off above 1, as lit's does.
- **Presets:** Fire, Sparks, Explosion and Magic set it to 0; Smoke, Rain, Snow and Dust keep 1.

**2. Soft particle edges** (`ParticleSystem::softness`, metres, 0.3 by default; 0 the hard line). A pixel's alpha is
multiplied by clamp((scene distance - pixel distance) / softness, 0, 1): the particle fades out as it comes near what is
behind it. The scene's distance is the opaque scene's distance picture (`DrawLinearDepth` into the early distance view,
at the frame's size): the one the contact shadows already draw before the colour pass, drawn for the particles when the
contact shadows did not. Past its far distance the picture knows nothing: no fade. The depth test still hides what is
behind a surface. Sparks and Rain presets set 0 (too thin for it).

**Settings (both):** per system in the Inspector (Particle System > Appearance: "Lit by Lights", "In Sun's Shadow",
"Soft Edge") and the property registry; saved as one `particleslight` record only when not the defaults (a file from
before loads lit, with shadows and 0.3 m); the player's switches "Light and shadow on particles"
(`RendererSwitch::ParticleLighting`, key `particle_lighting`, `OKAY_PARTICLE_LIGHTING=0`) and "Soft particle edges"
(`RendererSwitch::SoftParticles`, `soft_particles`, `OKAY_SOFT_PARTICLES=0`), on at every level, shown under "Fog and
particles" in the editor's Graphics features window and the game's Settings screen; `ScreenSettings::particleLighting` / `softParticles`;
`Stats::particlesLit` / `particlesShadowed` / `particlesSoft` (batches). The old renderers have neither:
`okay_renderer_gl` turns both off for its comparisons with them and `check_backend.py` sets both variables to 0.
**Samplers:** the particle program has three (its picture, the cascades, the distance picture), all bound right before
each submit; lit is unchanged.

**Something to know (decided here, the owner may want it otherwise):** Lit by Lights is on by default, also for a
scene saved before this round. A fire or spark effect built by hand in an older scene (not through the presets after
this round) is now lit by the scene: in daylight it looks about the same, at night it goes dark until its Lit by Lights
is set to 0. Rule 17 (nothing off by default) and round 9's lens flare (on in old files) were followed.

**3. Lamps with a size** (lit's light loop; CPU forms `pbr::SphereLightPoint`, `TubeLightPoint`, `LampAlpha` in
`Pbr.hpp`). A Point or Spot light has two new values: **Bulb Radius** (`Light::sourceRadius`, metres; 0 a pinpoint, as
before) and **Tube Length** (`sourceLength`; above 0 the lamp is a tube along the light's red, right, arrow).
- **The highlight** takes the lamp's shape: instead of the lamp's centre, the point of the lamp nearest the mirror ray
  lights the GGX lobe (for a tube: the point of its axis nearest the ray, then the bulb's radius around that point). Its
  peak is lowered by the lobe the lamp's size would widen it to (alpha / alpha' along a tube, squared for a ball,
  alpha' = alpha + size / (2 x distance)), so a larger lamp of the same power is not brighter in all.
- **A tube's diffuse light:** five points along it (the middles of five equal pieces), each with its own cosine and
  falloff, as the rectangle panel's 3 x 3. Range is measured from the tube's middle (a window by the distance to the
  middle keeps the light inside the sphere the light clusters and the culling use).
- **Soft shadows** use the lamp's size when it has one (the radius plus half a tube's half length; before: only the
  radius Shadow Softness stands for), for the shadow tiles and the traced local shadows.
- No new uniform or sampler: a point / spot light's size travels in the two places of its record a rectangle panel uses
  (`u_lightRect` x, y; lit tells them apart by the light's type), in the fixed list and in the clusters' buffer alike.
- **Settings:** the Light Inspector ("Bulb Radius", "Tube Length" under Point / Spot) and the property registry; saved as
  a `lightsize` record only when set; off until set, like the material models (so no switch: a scene without sized
  lamps is unchanged, and the bench check needs nothing).
- Not in: the ray-traced reflections' and the GI probes' shading of a hit, the volumetric fog and the particles still take
  the lamp as a point (its middle).

**Measured** (`okay_renderer_gl`, OpenGL on Mesa llvmpipe; the plain path, no tone curve):
- *Lit particles* (160 x 120; a white puff, the sun from the left at 1.0, ambient 0.2): shining by itself 255 in the middle,
  the same left and right; lit: the sun adds 124.0 grey levels in the middle (the corner formula gives 124.9) and the left
  side is 29.4 brighter than the right (formula 30.6); the ambient light alone 43.4; a red lamp on the right makes the
  right side's red 10.5 higher than the left's, red 62 over green. Behind a wall: 43.2 (the ambient light's 43.4, so
  none of the sun), not taking shadows 167.4 (the open value); in a ray-traced frame 43.2 with three cascades drawn for
  it. The switch off: no pixel differs from shining by itself.
- *Soft edges* (320 x 240; a white puff half in a floor, seen about 15 degrees above it, softness 1 m): at 0.07 / 0.144 / 0.25 m
  over the floor the puff keeps 0.25 / 0.56 / 1.00 of itself; the gap behind those points gives 0.26 / 0.57 / 1.00 (worst
  0.004 apart; the same through the contact shadows' distance picture). The hard edge: white at all three. The switch
  off: the hard picture exactly.
- *Lamps* (240 x 180; a lamp 1 m over a glossy floor of roughness 0.3, its mirror image seen from its own height; the
  highlight is the lamp on less the lamp off; columns x rows above half of the peak): a pinpoint 10 x 21; a ball of
  0.4 m 26 x 32 with 0.41 of the pinpoint's peak per unit of intensity and 1.09 of its sum; a 3 m tube across the
  picture 140 x 22 (sum 1.45); the same tube turned along the view 8 x 28 (12 x 53 above a quarter of the peak; sum
  0.69). On a rough floor from above (under the lamp / 2.5 m along the tube / 2.5 m across it): a pinpoint
  199.4 / 53.8 / 54.0, the tube 153.0 / 61.0 / 49.8.

**Checked** (Linux, OpenGL on Mesa llvmpipe under Xvfb): `okay_renderer_gl` 678 checks, 0 failures (648 before; 213 s);
`okay_renderer` (Noop) 4997 checks: the lamp points against a brute-force search, the light sample's size for point and
spot lights only, save and load of `lightsize` and `particleslight`, an old file and hostile values, the presets, the
switches; `display_settings` 632: the two switches' keys, labels, variables and levels; `particles_serialize` 57;
`okr_shaders` 64759, `okr_shaders_gl` 122, `okr_shaders_bgfx` 1865; `water_visuals` 248; `PassProgram::AllUnboundDraws()`
0; `check_backend.py --expect OpenGL` 9 of 9 scenes "close" or "same" (with the two new variables at 0). **The new checks fail before:** the three new steps run against round 9's shaders (`OKAY_SHADER_DIR`) fail 15 of
their 31 checks (the puff stays 255 whatever the light, the soft edge keeps 1.00 at every height, every lamp's highlight
is the pinpoint's 10 x 22). The editor's two changed files (`editor/main.cpp`, `RendererSettingsPanel.cpp`) were
compiled (syntax only); the editor was not built or run. Pictures (outside the repository): before / after pairs at
640 x 400 of a smoke column at dusk behind a wall and of three lamps over a glossy floor.

**Not done / unverified:** particles cast no shadow and take no lamp's shadow or cloud shadow (the sun's cascades only,
one tap: a hard edge across a puff); they are lit at their quads' corners (a lamp inside a large puff lights its corners,
not its middle) by the frame's first 16 lights (with the light clusters, lights after the 16th do not reach them);
particles are not in the motion picture; the soft edge needs the distance picture, so it is off in reflection probe
captures; water is not in that picture (a puff does not fade into a water surface). A sized lamp is still a point for
the ray-traced hits, the GI probes, the fog and the particles; a tube's soft shadow is round, not wider along the tube;
a tube's ends are not rounded in its diffuse light (five points); the highlight's energy is kept only roughly (a ball
1.09, a tube 0.69 to 1.45 of a pinpoint's sum here, by the view); a spot light's cone is taken from its middle. The
rest of the audit's "missing" rows. With `OKAY_TEST_SHOTS` set, round 9's wave step fails (the extra picture frames
before it move TAA's jitter; seen here, not looked into). Direct3D, Vulkan, Metal: unverified (the margins for WARP are
reasoned, not run); not measured for speed (owner: speed later; the lit particle program loops over 16 lights per corner,
and a frame with lit particles draws the sun's cascades even when the rays trace the shadows).

Written from: Lambert's cosine law softened for a thin medium (a constant plus a cosine term; our own choice of 0.25
and 0.75) and lit's own falloff and cone; the soft edge as a linear ramp of the gap behind the particle (the common
"soft particles" idea, our own code); the cascade lookup as the volumetric fog's. Lamps: the representative point idea
of B. Karis, "Real Shading in Unreal Engine 4" (SIGGRAPH 2013 course notes) for ball and tube lights and its widened
roughness; the closest-point formulas were worked out here (a point and a line; two lines) and checked against a
brute-force search; the five-point diffuse is our own, after the rectangle panel's 3 x 3. Our own code; no other
project's code read. Possible IP conflicts: none found (a published shading idea, no data tables, no names taken).

## Round 11: shadows from see-through things, depth in flat surfaces (branch `local/okayrenderer-r11`, 2026-12-09)

Two rows of round 10's audit table (above; its states are updated there). Searched first (`rg` over `engine/`,
`assets/shaders/okr/`, the feature map; `find_existing.py` not run, as in round 10) for translucent / tinted / coloured
shadow, stochastic, dither, parallax, relief, height map, displacement: nothing in OkayRenderer; the pieces extended in
place are the shadow passes' caster rule (`Visibility.cpp`, `ViewCaster`), the lit program's data picture
(`LightDataTarget`) and its 128 x 128 picture tiles ("Decals and richer material models"), lit's light loop and the ray
scene's "casts a shadow" flag.

### 1. Shadows from see-through things

**Before:** an object with alpha under 1 cast no shadow; glass (`transmission`) cast a solid black one.

**The choice: a colour map beside the depth maps (a "shadow tint map"), not dithered depth.** Why:
- *Dithered (stochastic) depth* would need no new picture: a see-through caster writes its depth on a share of the texels and
  the soft filter averages them. But a depth map has one channel: the shadow could only be lighter, never coloured, so
  coloured glass would still cast grey. It also puts a dot pattern into the shadow cache's depths and into the fog's and the
  particles' cascade reads, and the blocker search of the soft shadows would take the dots for blockers.
- *A colour map* holds what each see-through caster lets through per colour channel. The depth atlases keep the opaque
  casters only, so the shadow cache, the soft filter, the fog and the particles read them as before. The price is a
  picture to read in lit, whose 16 samplers are all in use: the maps are therefore two **regions of the data picture**
  lit already samples (`lightData`, `LightDataTarget` regions 5 and 6), so lit has no sampler more (below).
- *The rays:* a shadow ray has no colour either. Glass is left out of the shadow rays (its `kRayCastsShadow` flag) and
  the tint map colours the traced sunlight; reflection rays still see the glass.

**How it works** (`shadow_tint.okayshader`, `SceneRenderer::GatherTintCasters` / `DrawShadowTint`, lit's `u_tintMap`):
- **Which casters:** a mesh that casts shadows with alpha under 1, or with See-Through (`transmission`) on a lit material
  (`SeeThroughCaster`; `visibility::Frame::SolidAnyView` is the caster rule without the alpha test). In a frame that has
  any, they are left out of the depth atlases (`ViewCaster`, the GPU caster culling, the shadow cache's keys) and out of
  the shadow rays. A Water's surface is not one (lit WATER shades its own bottom). A frame without any is drawn exactly
  as before (no view, no read).
- **The maps:** two regions of the data picture, right of the picture tiles and the probes (the picture is now 2048 wide,
  the smallest largest-texture size the renderer accepts; RGBA16F, 9.7 MB before, 17 MB now): the sun's, 896 x 224, its
  cascades side by side (four: 224 x 224 each); the local lights', 800 x 800, their tiles in the depth atlas's own layout
  (4 x 4 tiles: 200 each; 8 x 8: 100). Each is one view over its region (views 68 and 69, after every depth view),
  cleared to white. The clear is the view's own rectangle, which is what a view clears on every backend (also Direct3D 12
  and Vulkan, where a clear covers only the view's scissor): nothing here relies on a scissored view clearing more.
- **The draw:** every see-through caster of a light view (frustum and range tested by its bounding sphere) is drawn from
  the light, both faces, with Multiply blending: the map times what the face lets through. A fragment outside its own
  tile is discarded in the program (the draw covers the whole region). Its depth is compared with the depth atlas (one
  hardware compare, the share of the 2 x 2 nearest texels it is in front of): a face behind the nearest opaque caster
  changes nothing, since whatever is lit there is in front of it.
- **What a face lets through** (`pbr::ShadowTransmittance`, our own rule; add + mul x the surface's colour picture):
  alpha a, colour c: (1 - a) x mix(1, c, a) (white and half see-through: half the light; coloured: also filtered by its
  colour in proportion to its opacity; 0 casts nothing, 1 a full shadow); glass: (1 - F0) x c x Beer-Lambert over
  `thickness`, F0 = ((ior - 1) / (ior + 1))^2; between the two by `transmission`. Every face crossed multiplies: a
  closed box is crossed twice (in and out), as the picture shows both of its faces (the colour pass draws both faces
  of every triangle), so a half see-through box hides three quarters of the light, a half see-through sheet half.
- **In lit:** per light, the light's colour is multiplied by the map (the sun's: the cascade the point is in, faded with
  the shadow distance and scaled by the light's shadow strength; a lamp's: its tile, at the depth tile's own
  coordinates), read through 3 x 3 taps a tint texel apart with weights 1 2 1 each way (with the bilinear read a 4 x 4
  tent: the map's texels would otherwise show as steps along a shadow's edge), the sun's blended into the next cascade's
  across the outer 18 % of a cascade as the shadow is. Only on opaque surfaces: a see-through
  surface is in the map itself and would tint itself.
- **Ray tracing:** a traced frame draws the sun's cascades when there are see-through casters (as it does for the fog
  and the lit particles), so the tint has depths to compare with; a spot or point light a see-through caster stands in
  keeps its shadow tiles instead of being traced.
- **Samplers:** lit still declares 13 textures (`okr_shaders` checks `plain.textures.size() == 13`; with CLUSTERED's two
  buffers and WATER's `ocean` 16 stages, bgfx's limit): the maps are read through `lightData`. One uniform more
  (`u_tintMap[4]`). `shadow_tint` has two samplers (the surface's picture, the depth atlas), both bound right before
  each submit; `PassProgram::AllUnboundDraws()` stays 0.
- **Settings:** the player's switch "Shadows from see-through objects" (`RendererSwitch::SeeThroughShadows`, key
  `seethrough_shadows`, `OKAY_SEETHROUGH_SHADOWS=0`: as before), on at every level, under "Light and shadow" in the
  editor's Graphics features window; `ScreenSettings::seeThroughShadows`; `Stats::tintCasters`, `sunTintDraws`,
  `localTintDraws`. The old renderers have none: `check_backend.py` sets the variable to 0 and `okay_renderer_gl` turns
  it off for its comparisons with them.

### 2. Depth in flat surfaces (parallax occlusion mapping)

**Before:** normal maps only: a brick wall looked painted when seen along it.

- **The material:** `MeshRenderer::heightMap` ("Height Picture": white the top, black the deepest), `heightScale`
  ("Depth": how deep black lies, as a share of one repeat of the texture; 0.05), `heightShadows` ("Depth Shadows", on),
  `heightClipEdges` ("Cut Off At Edges", off). In the Inspector's Material models section through the property registry
  and the names table (as the clear coat maps are); saved as one `relief` record only when a picture is set; part of the
  material's draw key only when set.
- **The picture** follows the material maps' pattern: a 128 x 128 copy in a picture tile of the data picture
  (`matTiles2.y`), so it costs no sampler; `matRelief` carries Depth, Depth Shadows and Cut Off At Edges.
- **The march** (lit, before any picture is read): the view ray in the surface's own frame (tangent, bitangent,
  normal) enters at the top and travels -V.xy / V.z x Depth across the texture on its way to the full depth. It is
  stepped in depth, 12 steps face on to 48 at grazing angles, until it is under the height picture; the crossing is found
  between the last two steps by the secant. Every picture of the surface (colour, normal, metal-roughness, emission,
  occlusion, gloss, the material maps, a custom surface's `uv`) is then read where the ray landed.
- **Grazing angles:** the travel is the true -V.xy / V.z (no "offset limiting"), so the shift is right up to 87.7 degrees
  from the normal; past that it is capped at 25 depths (V.z 0.04).
- **Depth Shadows:** from the landing point 16 steps toward the sun; a part of the relief that rises above that ray
  shades the point, softly (by how far it rises, over 0.08 of the depth). Applied to the sun's light with the sun's
  shadow strength, whether shadow maps are on or not.
- **The mesh's edge:** with Cut Off At Edges a pixel whose ray leaves the texture's 0..1 square before landing is
  discarded, so a panel's far edge shows the relief's real outline. Off by default: on a mesh the texture wraps around
  (a ball, a pipe) the seam would open.
- **Without a normal map** the relief's own slope turns the normal (central differences of the height picture).
- **Mirrored texture coordinates:** the march must know which way v grows across a face. `ExpandMesh` now writes that
  into the vertex colour's alpha (1: along normal x tangent; 0: the other way; lit read the alpha for nothing), found
  from each face's uv. (A face whose uvs the renderer projects along +y, a plain floor, is mirrored.) The normal map
  code is unchanged (it keeps the old renderers' rule).
- **Settings:** the switch "Depth in flat surfaces" (`RendererSwitch::Relief`, `relief`, `OKAY_RELIEF=0`: flat), on at
  every level, under "Edges and surfaces" in the Graphics features window; `Stats::reliefDraws`.

**Measured** (`okay_renderer_gl`, OpenGL on Mesa llvmpipe; the plain path, anti-aliasing off):
- *See-through shadows* (200 x 120; a thin pane, a 2 x 0.05 x 2 m box, 1.5 m over a light floor, the light straight
  above; the floor under its middle, seen from the side past the pane; "let through" is (the floor - the floor under a
  solid pane) / (the open floor - the same), per colour channel). The pane is a box, so the light crosses two faces and
  each face's share is squared:

  | Light | open floor / under a solid pane | half see-through white (rule 0.25) | half see-through red (rule 0.25, 0.063, 0.063) | green glass 0.2, 0.8, 0.3 (rule 0.037, 0.590, 0.083) | the switch off: white / glass |
  |---|---|---|---|---|---|
  | the sun | 159.0 / 38.0 | 0.25, 0.25, 0.25 | 0.25, 0.07, 0.07 | 0.033, 0.587, 0.083 | 1.00 / 0.00 |
  | a spot light | 183.6 / 38.0 | 0.25, 0.25, 0.25 | 0.25, 0.06, 0.06 | 0.034, 0.588, 0.082 | 1.00 / 0.00 |
  | a point light (six tiles) | 154.4 / 38.0 | 0.25, 0.25, 0.25 | 0.25, 0.06, 0.06 | 0.034, 0.589, 0.086 | 1.00 / 0.00 |

  An opaque box above the pane (nearer the sun): its top 184.0 with the pane and 184.0 without (the depth compare). In a
  ray-traced frame: three cascades drawn for the tint, the green glass lets through 0.000, 0.556, 0.051 (a little under
  the rule: the traced ambient occlusion also darkens the floor under a pane); a spot light with the glass in reach is not
  traced (0 traced lamps, 1 tile, 1 tint draw).
- *Relief* (240 x 160; a 4 m panel, its texture once across it, Depth 0.1: 0.4 m). A flat floor at 0.502 of the depth
  (0.201 m down): a colour edge on it is seen 0.198 m further from the camera at 45 degrees (similar triangles: 0.195)
  and 0.692 m at 75 degrees (0.690); the same 0.198 m along the texture's v on a panel whose uvs are mirrored. The
  switch off: the flat picture exactly (0 pixels differ). A cliff 0.4 m high seen at 60 degrees: of the 770 red pixels
  of a strip 0.5 m wide under it, 0 are left from the high side (the cliff hides 0.69 m) and 1456 show from the low side
  (the strip and the cliff's wall). Depth Shadows with the sun 45 degrees from the high side, seen from straight above:
  the floor 0.2 m from the cliff 59.0, 1.3 m from it 167.0, the high part 167.0; without them 167.0 and 167.0. Cut Off
  At Edges at 45 degrees: 8798 of 9360 pixels of the panel are left (0.940; the far 0.2 m of 4 m is about 0.95).

**Checked** (Linux, OpenGL on Mesa llvmpipe under Xvfb): `okay_renderer_gl` 711 checks, 0 failures (678 before; about 360 s);
`okay_renderer` (Noop) 5026 (4997 before): `ShadowTransmittance` by hand, the `relief` record saved, loaded and saved
again, hostile values, the uv handedness in `ExpandMesh`, the switches; `display_settings` 653: the two switches' keys,
labels, variables and levels; `okr_shaders` 66524 (lit still 13 textures; `shadow_tint` and its SKINNED variant in every
shader language), `okr_shaders_gl` 122, `okr_shaders_bgfx` 1883; `water_visuals` 248; `save_coverage` 229,
`display_names` 8078, `inspector_model` 192, `visibility_lod` 76, `light_shadows` 136; `PassProgram::AllUnboundDraws()`
0; `check_backend.py --expect OpenGL` 9 of 9 scenes "close" or "same" (with the two new variables at 0).
`property_registry`: 94896 of 94899, the 3 failures are the base's (`Water.spectrumKind`, not touched here; the four
new fields pass). **The new checks fail before:** the round 11 steps run against round 10's shaders (`OKAY_SHADER_DIR`)
fail 16 of their 33 checks (see-through panes let through 1.00, no shift, no cliff, no relief shadow, no cut), and
nothing else fails. With `OKAY_TEST_SHOTS` set round 9's wave step still fails its 3 checks, as round 10 noted (the
extra picture frames before it; not looked into). The editor's changed file (`RendererSettingsPanel.cpp`) was not
compiled; the editor was not built or run. Pictures (outside the repository): before / after pairs at 640 x 400 of
three coloured glass panes and a half see-through sheet in low sun, and of a cobbled floor seen along it. In the glass
picture the tint's edge shows the map's texels as two or three shallow steps where it runs nearly along the map's rows,
and the tint starts a few centimetres from the pane's foot (the filter's width).

**Not done / unverified:**
- **Cut-out materials.** The brief asked that leaves and fences cast their cut-out shape "if they don't already". They do
  not, and cannot yet: the renderer has no cut-out material at all (lit never reads the colour picture's alpha;
  `MeshRenderer` has no cut-off value; `shadow_cutout.okayshader` is built by tests and the precompile list only). That
  is a material feature of its own (a cut-off value, lit, every depth-like pass: shadow, distance, motion, the rays) and
  was not started.
- **Particles cast no shadow** (item 3: not started; the tint maps are the place for it: a puff drawn facing the light
  with 1 - its alpha).
- See-through shadows: a see-through *receiver* takes no tint (a second pane behind a first is lit as if the first were
  not there); the tint's edge shows its map's texels as shallow steps where it runs nearly along the map's rows; an
  opaque object that casts no shadow (Cast Shadows off) but stands between the light and the glass is
  tinted (the map has no depth of its own); the tint's edge is as soft as its map's texels (a cascade's 224 across, a
  lamp tile's 100 to 200), not widened by the gap as the opaque soft shadows are; a closed glass shape counts its
  thickness per face; the surface's picture tints by its colour only (its alpha is not read, as in lit); the froxel fog
  and the particles read the depth atlas only, so glass no longer blocks light shafts and they take no tint; the
  contact shadows' short rays still stop at glass; a see-through caster skinned on the GPU needs the SKINNED tint
  program (built; not tested here); the tint maps are drawn every frame that has see-through casters (no cache); lamps
  whose shadows the rays would trace keep their tiles when a see-through caster is in reach.
- Relief: the height picture is a 128 x 128 copy per repeat (fine detail comes from the normal map); the march reads level
  0 (it can shimmer far away without TAA); the pictures are read with the landing point's own derivatives (a thin
  blurred line where the relief hides itself); Depth assumes the texture is as wide as it is tall on the surface;
  Depth Shadows are from the sun only (no lamp); shadow maps, contact shadows and the depth pictures still see the flat
  mesh (a shadow falling across the relief does not bend over it; no depth written per pixel); skinned meshes and other
  vertex sources than `ExpandMesh` count as not mirrored; the normal map on mirrored faces is as before; no relief on
  Water or in the rays' hits.
- Direct3D, Vulkan, Metal: unverified (the margins for WARP in the tests are reasoned, not run). Not measured for speed
  (owner: speed later; the march is up to 48 + 16 + 4 reads of the data picture per pixel of a relief surface, and a
  frame with see-through casters draws them once more per light view).

Written from: the common "translucent shadow map" idea (a colour map beside the depth map; our own layout, compare and
rule), the Beer-Lambert law and Fresnel's reflectance at normal incidence for the glass's share; steep parallax mapping
(M. McGuire, M. McGuire, "Steep Parallax Mapping", I3D 2005 poster) and parallax occlusion mapping with soft
self-shadows (N. Tatarchuk, "Practical Parallax Occlusion Mapping", SIGGRAPH 2006 course notes), the secant step as in
relief mapping (F. Policarpo, M. Oliveira, J. Comba, "Real-Time Relief Mapping on Arbitrary Polygonal Surfaces", I3D
2005). Our own code; no other project's code read. Possible IP conflicts: none found (published methods, no data
tables, no names taken).

## Round 12: cut-out materials, shadows from particles, particles in the motion picture (branch `claude/okayrenderer-r12`, 2026-12-10)

Searched first (`rg` over `engine/`, `assets/shaders/okr/`, `editor/` and the feature map for cutoff, alpha test, alphaMode,
cutout, MASK, particle shadow, particle motion; `find_existing.py` not run, as in rounds 10 and 11): no cut-out value
anywhere; `shadow_cutout.okayshader` existed with a cut-off property but nothing drew it; glTF's `alphaMode` was not read.
Extended in place: `MeshRenderer`, the glTF material reader (`gltf_detail::GltfMat`), `shadow_cutout.okayshader`, the
shadow passes' `DrawCasters`, `DrawOpaqueItems` (the distances, the motion pictures, the traced passes), round 11's tint
maps (`DrawShadowTint`, `shadow_tint.okayshader`) and the particle pass (`ParticleFramePass`, `particles.okayshader`).

**1. The red tests.** `property_registry` (94 976 checks) and round 9's wave step with `OKAY_TEST_SHOTS` set (the
showcase pictures drawn first: still 0.86, moved 2.50, running 2.58, six waves 2.15) both pass in this round's build
without a change. The `Water.spectrumKind` failure did not reproduce here (Release build of this branch, before and
after the merge of main and of the fixed round 11 branch: 94 976 checks, 0 failures); its cause was not found. The wave step's extra frames were most likely made harmless by the merge
of main into round 10 (`RestartHistory` now also forgets the kept distance picture, `m_earlyDistKey`); not proven by a run
of the older build.

**2. Cut-out materials** (`MeshRenderer::alphaCutoff`, "Cut-Out Level"; 0 off, as before). Where the material's alpha
times the colour picture's alpha is under the level the surface is cut away; everywhere else it is solid, whatever its
alpha (`MeshRenderer::CutOut()`, `Blended()`: a cut-out material is drawn with the opaque meshes, so the depth order and
the shadows treat it as solid).
- **lit:** the picture is read once (`albedoTexel`), the pixel discarded under the level (`matRelief.w`: no new uniform;
  lit's record is near bgfx's size); its alpha out is 1.
- **Shadow maps** (the sun's cascades and every lamp tile): a cut-out caster is drawn alone through
  `shadow_cutout.okayshader` (extended: the material's opacity, a `SKINNED` variant), so its holes cast no shadow. It is
  left out of the instanced caster batches and of the GPU caster culling (those draw depth only). The shadow cache's key
  takes its picture, level, opacity, tiling and offset.
- **The other depth-like passes** (`DrawOpaqueItems`): the early and the half-size distances, the occluders' picture,
  the motion, surface and reflection-weight pictures, and the traced passes (MODE 0, 1, 3) draw a cut-out item alone
  through their program's `CUTOUT` variant (`lineardepth`, `motion`, `raytrace`: a nested define, so the variants without
  it have no extra sampler), made from the base program by `PassProgram::BuildVariant` (rebuilt when the base was:
  `PassProgram::Generation`). So the contact shadows, AO, depth of field, TAA, SSR and the traced shadows see the holes.
  The kept full-size distance picture's key takes the cut-out values too.
- **Ray-traced frames:** a shadow ray cannot read a picture, so in a frame the rays may trace (and with
  "Shadows from see-through objects" on) the cut-out casters are left out of the shadow rays and drawn into the sun's
  tint map instead, black where solid (`u_stCut`). A lamp near one keeps its depth tile (which has the holes).
- **Settings:** the property registry and the names table ("Cut-Out Level", Material section); saved as one `cutout`
  record only when set (held to 0..1, a NaN to 0); part of the material's draw key only when set. glTF: `alphaMode`
  `MASK` sets it from `alphaCutoff` (0.5 when not given; a cut-off of 0 becomes the smallest level above 0); `BLEND` and
  `OPAQUE` leave it at 0 (OPAQUE still keeps the base colour's alpha, as before; the specification says to ignore it).
- **Not cut:** a GPU-skinned cut-out mesh in the distance, motion and traced passes (their skinned programs have no
  `CUTOUT` variant; the shadow maps do cut it), the ground contact shadow drawn when shadow maps are off, the GI probes'
  and reflection rays' hits, the old renderers (GL, Direct3D 11 and 12 draw the whole quad). No alpha-to-coverage: the
  cut edge is one pixel hard (TAA smooths it); far away a picture's mip levels average its alpha down, so thin leaves can
  thin out (the editor's import has an alpha-coverage mip option, `ddsCutout`; runtime pictures do not use it).

**3. Shadows from particles** (`ParticleSystem::castShadows`, "Casts Shadows", on; the Fire, Sparks, Explosion, Magic and
Rain presets off). Each live particle of such a system is drawn into round 11's tint maps (the sun's cascades and each
shadowed lamp's tiles) as the same quad, facing the light (`rhi::ParticleView` from the light view's matrix), with
Multiply blending: a pixel lets through 1 - its alpha (grey). It is compared with the depth tile as a see-through face
is (behind the nearest opaque caster it changes nothing). lit then darkens the light on every opaque surface under it.
- Switch "Shadows from particles" (`RendererSwitch::ParticleShadows`, key `particle_shadows`, `OKAY_PARTICLE_SHADOWS=0`),
  on at every level, under "Particles" in the editor's Graphics features window; `ScreenSettings::particleShadows`;
  `Stats::particleShadowBatches`; saved as `particlesshadow 0` only when off. The old renderers have none:
  `check_backend.py` sets the variable to 0.
- Not in: a lamp whose shadow the rays trace (its tiles are not drawn; a see-through mesh in reach keeps them, a
  particle does not); particles casting on particles or on see-through surfaces; colour (a puff's shadow is grey).

**4. A see-through caster's picture alpha** (round 11's "the surface's picture tints by its colour only"): a see-through
caster that is not glass, with a picture, now lets through (1 - a) x mix(1, c, a) with a = its alpha x the picture's,
c = its colour x the picture's (`u_stCut.z`), so a blended leaf card casts its leaf's shape.

**(a) Particles in the motion picture** (from the owner's list after "expand the renderer"). Each particle also
carries how far it moved in its system's last step (its velocity x `ParticleSystem::LastStep()`,
`rhi::ParticlePass::MoveData`), and the motion pass draws the particles after the meshes (`particles.okayshader`
`MOTION`, a fifth instance vector: `SetTransientInstances` now takes up to 80 bytes) where a puff is at least half
opaque, with alpha 0.4: TAA now takes the nearest motion with alpha above 0.3 in a pixel's 3 x 3 (a surface's or a
particle's), the sky's 0.25 only where there is neither; AO, SSR and the contact shadows, which test 0.5, skip it.
`ScreenSettings::particleMotion` (no player switch: it is part of TAA being right); `Stats::particleMotionBatches`. Not
in: a particle's spin and growth, an emitter that moves in Local space.

**Measured** (`okay_renderer_gl`, OpenGL on Mesa llvmpipe; the plain path; round 11's scene: a sheet 1.5 m over a light
floor, lit from straight above):
- *Cut-out* (a 4 m sheet whose picture is solid on one half and see-through on the other, level 0.5; the light at four
  floor points under its quarters, 0 the uncut sheet's shadow, 1 the open floor): sun, spot and point light all
  0.00 / 1.00 / 0.00 / 1.00 (the uncut sheet 0.00 at all four). A blended sheet (alpha 0.5, no cut-out) with the same
  picture: 0.50 / 1.00 / 0.50 / 1.00 (round 11: 0.50 at all four). Seen from above over a blue background (96 x 96):
  2112 red pixels whole and cut, 4860 background pixels whole, 7038 cut (the see-through half); with alpha 0.5 the
  cut-out stays solid (1980 red, 0 half-red pixels: the cut line moves by about a texel as the opacity times the
  filtered edge falls under the level). TAA and contact shadows on: 2 draws through the `CUTOUT` variants. A ray-traced
  frame: -0.03 / 0.97 / -0.03 / 0.97 through the tint map (1 cut-out tint caster).
- *Particle shadows* (a still white puff 2 m across, 2.2 m over the floor): the floor under it keeps 0.50 of the light
  for alpha 0.5, 0.25 for two puffs, 0.10 for alpha 0.9 (the rule: 0.5, 0.25, 0.1), the same for the sun, a spot and
  a point light; not casting, or the switch off: 1.00.
- *Particles in the motion picture* (a white puff flying across a dark wall at 3 m/s, TAA against the frame without it,
  over the puff and its trail, the mean of a jitter cycle after 16 frames): 9.54 grey levels with its own motion, 19.20
  with the wall's (before).
- *Speed* (`okay-render-bench`, OkayRenderer on llvmpipe, 60 frames, three runs each; owner: speed later): the
  `particles` scene (20 000 particles, the sun's shadows) 176.8 / 188.3 / 187.0 ms a frame with particle shadows off,
  217.4 / 210.5 / 216.4 ms on (about 15 % more; 39 against 69 draws: each system once per cascade); `simple` (no
  particles) unchanged within the noise (120.2 / 100.6 / 121.3 against 132.8 / 118.7 / 120.8). The particles' motion
  pass and the cut-out variants were not timed apart (a frame without a cut-out material draws exactly as before).

**Checked** (Linux, OpenGL on Mesa llvmpipe under Xvfb): `okay_renderer_gl` 743 checks, 0 failures (711 in round 11),
also with `OKAY_TEST_SHOTS` set; `okay_renderer` (Noop) 5064: the `cutout` and `particlesshadow` records saved, loaded,
saved again, an old file, hostile levels, the presets; `display_settings` 666: the new switch's key, label, variable and
levels; `gltf_pbr_maps` 49: MASK with and without a cut-off, BLEND, OPAQUE, a cut-off of 0, each saved and loaded;
`property_registry` 94 976; `okr_shaders` 66545 (the new variants in every shader language), `okr_shaders_bgfx` 1854,
`okr_shaders_gl` 122; `PassProgram::AllUnboundDraws()` 0; all again after merging main. **The new checks fail before:** run against round 11's
shaders (`OKAY_SHADER_DIR`), 10 of the round's checks fail (the blended sheet 1.00 at all four points, the sheet not cut
in lit, the traced frame -0.03 at all four, the puffs let through 1.00); the shadow maps' halves pass even then, because
round 11's `shadow_cutout.okayshader` already cut by its picture (nothing drew it before this round: the C++ is the
change). The editor's changed file (`RendererSettingsPanel.cpp`) was not compiled; the editor was not built or run.
Pictures (outside the repository, 640 x 400): a fence and a shrub of leaf cards in low sun with and without cut-outs; a
chimney's smoke column with and without its shadow.

**Not done / unverified:** the rest of the owner's list after (a): (b) painted terrain layers blended per pixel (the
weights are baked into one ground picture that every renderer draws), (c) skin's light spread in screen space, (d)
bounced light without ray tracing, (e) order-independent blending, (f) hair, (g) the clouds' drift in the sky's motion;
round 11's see-through receiver (a second pane behind a first still takes no tint); what "Not cut" and "Not in" above
list. Direct3D, Vulkan, Metal: unverified.

Written from: the glTF 2.0 specification (3.9.4 "Alpha Coverage": MASK, alphaCutoff and its 0.5 default); alpha
testing as the common technique (a fragment discarded under a threshold), our own code; the particles' shadow as round
11's tint map with a puff's coverage (1 - alpha); per-instance motion vectors from the particle's velocity and step
(the usual screen-space motion definition, as motion.okayshader). Our own code; no other project's code read. Possible IP
conflicts: none found (a published file format's field names, no data tables, no names taken).

## Round 13: painted terrain layers per pixel, and the rest of the owner's list (branch `claude/okayrenderer-r13`, 2026-12-10)

The owner's list after "expand the renderer", items (b) to (g), then two leftovers of round 11 and round 12. Searched first
(`rg` over `engine/`, `assets/shaders/okr/`, `editor/` and the feature map for each item's words; `find_existing.py` not run,
as in rounds 10 to 12: it is very slow here). Each item below says what existed and what was extended.

### (b) Painted terrain layers blended per pixel

**What existed:** `Terrain::layers` (up to four, each a picture, a tint and a tiling), painted weights per height-grid
vertex (`Terrain::splat`, saved as `terrainlayers`), and one baked ground picture of `splatResolution` texels (64..4096,
"Detail") that the layers are composited into on the CPU and that every renderer draws as the terrain's colour picture.
Up close the bake blurs (a 50 m terrain at 512 texels: 10 cm a texel) and a picture tiled finer than the bake aliases.
`terrain.okayshader` (an engine surface: grass, dirt and stone by slope and height) is a different feature (no painting)
and is unchanged.

**What changed:**
- **The weights as a picture:** the terrain keeps its weights also as a registered picture (`Terrain::WeightsName()`,
  `@terrainweights:N`, `Dim()` x `Dim()`, layer k in channel k, the bytes of `splat`; linear values, not colours), updated
  with the bake (a brush stroke updates only the vertices it touched) and told to the renderers with the baked picture.
- **lit per pixel:** where a MeshRenderer is a Terrain's with layers (its picture is the terrain's baked one), OkayRenderer
  binds the weights in the colour slot and the layers' own pictures in the four slots a terrain does not use (gloss,
  occlusion, metal-roughness, emission: their use flags 0), so lit needs no sampler more (it stays at 13). `matLayers` (x the
  layers, y Height Blend, z the weights picture's size) and `matLayer0..3` (rgb tint, w the repeats across the terrain;
  negative where the picture's alpha is its height). lit reads the weights at the vertex grid's own texel centres
  ((uv (n - 1) + 0.5) / n: the bake's bilinear weights), each layer's picture at uv x its repeats with its mips, and mixes
  them by `Terrain::BlendLayers`. The terrain's normal map, relief and everything after the colour are as before.
- **Height Blend** (`Terrain::layerHeightBlend`, "Height Blend" in the editor's Texture Layers section; 0 by default, saved
  as `hb` in `terrainlayers` only when above 0, held to 0..1, a NaN to 0): each layer scores weight + Height Blend x its
  height; a layer with weight keeps max(score - (best - 0.1), 0) x weight, normalised. So where two layers are painted
  together the higher parts of one picture (stones, clumps) push through the other instead of the two fading evenly, and
  a layer without weight never shows. A picture's height is its alpha where it has see-through texels
  (`Terrain::PictureHasAlpha`, looked at on a whole bake), else the brightness of the tinted picture. **The bake uses the
  same rule** (`Terrain::BlendLayers` is one function), so the other renderers show the height blending at the bake's
  resolution.
- **Settings:** the switch "Sharp painted ground" (`RendererSwitch::TerrainLayers`, `terrain_layers`,
  `OKAY_TERRAIN_LAYERS=0`: the baked picture, as before), on at every level, under "Surfaces" in the editor's Graphics
  features window; `ScreenSettings::terrainLayers`; `Stats::terrainLayerDraws`. `check_backend.py` sets the variable to 0
  (the old renderers draw the bake). The benchmark's `terrain` scene now has three painted layers (`proc:grass`,
  `proc:sand`, `proc:stone`, Height Blend 0.5). Its stored picture in `tests/render_bench/baseline/gl` was not taken
  again with that change, so it still showed the old scene (green auto colours, no sand or stone) and the WARP job's
  Direct3D 11 bench failed on `terrain` (46.67 % bad, "DIFFERENT"; CI run 48669846649) while drawing the new scene
  correctly. The `terrain` picture and its `results.json` entry were taken again with the old OpenGL renderer on Mesa
  llvmpipe (`okay-render-bench --renderer gl --scenes terrain`, the baseline's settings). Against it: OkayRenderer on
  OpenGL "close" (mean 0.00, 0 % bad); that run's Direct3D 11 picture (the job's uploaded one) "close (edges only)"
  (mean 0.40, 1.06 % bad, 0.02 % flat bad). No renderer code changed.
- **Not in:** per-layer normal maps (the terrain's one normal map covers all layers), triplanar layers on cliffs (the
  layers run along the terrain's uv as the bake does), more than four layers, the rays' hits and the GI probes (they see
  the baked picture's colour as before), the old renderers (the bake).

**Measured** (`okay_renderer_gl`, OpenGL on Mesa llvmpipe, 200 x 120, no shadows): an 8 m terrain with a checker layer (64
repeats: 6.25 cm a block) on its left half and a plain blue layer on its right, a 64-texel bake. Seen from 1.2 m over the
checker: the luma's spread 97.3 per pixel, 0.0 from the bake (each bake texel read its block at the same place); from 9 m
up the blue half is 48 72 217 per pixel and 48 73 217 from the bake. Both layers at half weight, the red picture's alpha 1
on its left half and 0 on its right, the blue layer's brightness 0.32: red minus blue 11 / 11 (left / right) with Height
Blend 0, 192 / -169 with 0.5 per pixel, and 192 / -169 from the bake. Speed (`okay-render-bench`, OkayRenderer on llvmpipe,
`terrain` scene, 60 frames, three runs each; the machine was shared): the colour pass 58.0 / 67.2 / 60.6 ms on the GPU
with the switch off, 98.9 / 77.9 / 74.9 ms on (about a third more; four picture reads more per terrain pixel); the frame
437 / 528 / 473 ms off, 519 / 485 / 478 ms on (inside the noise: the shadows take most of it).

**Checked:** `okay_renderer_gl` with `OKAY_TEST_ROUND13_ONLY` (a new variable: only round 13's parts, right after the
renderer starts) 7 checks; `terrain` 156 (the blend rule by hand, Height Blend saved, not written at 0, a NaN; the weights
picture); `display_settings` 679; `okay_renderer` 5079; `okr_shaders` 68750. **Fail before:** run against round 12's shaders
(`OKAY_SHADER_DIR`), 4 of the 7 fail (the spread 0.0, the blue half drawn as the weights' green, no height blend). The editor's changed files
(`RendererSettingsPanel.cpp`, `LevelTools.cpp`) were not compiled; the editor was not built or run. Pictures (outside the
repository, 640 x 400): grass, sand and stone painted on a hill, the switch off and on.

Written from: texture splatting by per-vertex weights (C. Bloom, "Terrain Texture Compositing by Blending in the
Frame-Buffer", 2000) and height-based blending of layers (A. Mishkinis, "Advanced Terrain Texture Splatting", Gamasutra
2013; our own scoring, 0.1 band and weighting). Our own code; no other project's code read. Possible IP conflicts: none
found.

### (c) Skin: the light under the surface spread across the screen

**What existed:** `MeshRenderer::subsurface` / `subsurfaceColor` / `thickness`: lit's wrapped diffuse (light past the
terminator in the subsurface colour) and light through thin parts lit from behind. Nothing spread light from one pixel to
its neighbours, so a shadow's edge or a fine bump on skin stayed as hard as on plastic.

**What changed:**
- **Light Spread** (`MeshRenderer::subsurfaceRadius`, "Light Spread", metres, 0.01 by default, 0..0.5; in the Inspector's
  Material models section through the property registry and the names table; saved as `sssRad` in the `matx` record only
  when it is not 0.01; a NaN back to 0.01). Each colour spreads Light Spread x Subsurface x Subsurface Colour (skin's
  1, 0.35, 0.25: red the furthest).
- **The widths picture** (`motion.okayshader` MODE 3, `ScreenEffects::SubsurfaceWidths`, RGBA16F with depth): every opaque
  mesh drawn (a plain one in front hides a subsurface one), rgb each colour's spread in metres, a the distance. Drawn only in
  a frame whose scene has such a material (`SceneHasSubsurface`), in the post views, with the `INSTANCED`, `SKINNED` and
  `CUTOUT` variants of the other motion modes.
- **The highlights stay sharp:** with `u_frame.w` lit writes a subsurface pixel's diffuse share of its colour (lit light and
  light through, under the clear coat, against everything) into its alpha; only that share is spread.
- **The blur** (`sss.okayshader`, `ScreenEffects::ApplySubsurface`, two passes, before SSR and the post chain): a 13-tap
  Gaussian along x, then along y (a 2D Gaussian is the product of two), each colour with its own width in pixels (its spread
  x the focal length / the distance, at most 48 pixels), over +-3 widths of the widest colour. A tap that is not on a
  subsurface surface, or lies further in depth than three spreads plus 0.2 % of the distance, counts as the centre pixel
  (no light leaks across edges and none is lost). Then the highlights are added back and alpha is 1.
- **Settings:** the switch "Soft light in skin" (`RendererSwitch::SubsurfaceBlur`, `subsurface_blur`,
  `OKAY_SUBSURFACE_BLUR=0`: as before), from Medium, under "Surfaces" in the Graphics features window;
  `ScreenSettings::subsurfaceBlur`; `Stats::subsurfaceBlur`. `check_backend.py` sets the variable to 0.
- **Not in:** a profile of several Gaussians per colour (one per colour; skin's real profile has a sharper core), the
  colour picture's detail kept outside the spread (the picture is spread with the light, "pre-scatter"), light through thin
  parts spread (it is part of the diffuse share and is spread with it), see-through and water surfaces, the rays' hits, the
  old renderers.

**Measured** (`okay_renderer_gl`, OpenGL on Mesa llvmpipe, 200 x 120): a panel 1.5 m away whose picture is white on the left
and black on the right, lit by the ambient light only, Subsurface 1, Light Spread 0.05 m. The step's 10-90 % width with the
spread / without: red 11.33 / 0.88 px (a Gaussian of 4.29 px gives 2.563 x 4.29 = 11.0 with the 0.88 underneath: 11.03),
green 4.30 / 0.88 (3.95), blue 3.17 / 0.88 (2.89); the row's light 1948 / 1950 (red), 1950 / 1950. A glossy skin panel's
highlight peak (red) 181 with the spread, 180 without (with round 12's lit, which writes no diffuse share, 51: the
highlight would be spread too). A panel without Subsurface: 0 bytes differ with the switch on. Speed (no benchmark scene
has a subsurface material; the test's picture scene, a ball and a candle at 640 x 400 on llvmpipe, mean of 6 frames read
back): 21.2 ms a frame with the switch off, 26.3 ms on (three views more: the widths picture and the two blur passes).

**Checked:** `okay_renderer_gl` round 13 alone 16 checks; `okay_renderer` 5087 (Light Spread saved only when not 0.01,
read back, the same text again, 1e30 held to 0.5, a NaN to 0.01); `display_settings` 692; `property_registry` 95008;
`display_names` 8087; `save_coverage` 229; `okr_shaders` 68751 (`sss` and motion MODE 3 in every shader language).
**Fail before:** against round 12's shaders 8 of the 16 fail (no blur program: the three widths and the highlight among
them); with only round 12's lit (no diffuse share) the highlight check fails (51 against 180). The editor's changed file
(`RendererSettingsPanel.cpp`) was not compiled. Pictures (outside the repository, 640 x 400): a skin-coloured ball and a
wax candle with a rod's shadow across them, the switch off and on (the shadow's edge and the ball's terminator soften
and warm).

Written from: the separable screen-space subsurface scattering idea (J. Jimenez et al., "Separable Subsurface
Scattering", Computer Graphics Forum 2015) and diffusion profiles as sums of Gaussians (E. d'Eon, D. Luebke, GPU Gems 3,
2007): one Gaussian a colour, our own taps, depth test, diffuse share and code. Possible IP conflicts: none found.

### (d) Bounced light without ray tracing: on the screen

**What existed:** bounced light only from baked light probes (`LightProbeBake`, the GPU cube bake) or ray-traced GI (DDGI
probes, Ultra with compute). A red wall beside a white floor tinted nothing without them.

**What changed:**
- **The diffuse-colour picture** (`motion.okayshader` MODE 4, `ScreenEffects::Albedo`, RGBA8 with depth): every opaque mesh,
  rgb the material colour times its colour picture (as lit reads them, raised to 2.2 when the frame is linear) times 1 -
  metalness; with the `INSTANCED`, `SKINNED` and `CUTOUT` variants.
- **The gather** (`ssgi.okayshader` MODE 0): from each pixel (its distance from the motion picture, its normal from the
  surface picture) 6 rays over the hemisphere, cosine-weighted (Malley's method: a golden-angle disc lifted onto the
  hemisphere), turned per pixel and frame by interleaved gradient noise; each marched 12 steps growing with the square up
  to 3 m through the distances, as SSR marches; a step behind a surface by less than 0.5 m is a hit, which counts only if
  that surface faces the ray. The mean of what the hits send (the frame's colour there) is the irradiance over pi.
- **The apply** (MODE 1): the gather smoothed over 5 x 5 pixels that keep to one surface (distance within 5 %, normals
  alike), times the diffuse colour and the strength, added to the frame. Misses add nothing: the sky's share is in lit's
  ambient light, which the ambient occlusion already darkens where something blocks it.
- **Where:** in the post views before SSR (a mirror shows bounce-lit things), when the frame has the motion and surface
  pictures (it asks for them); not in a frame with ray-traced GI (that bounces already) or a probe capture.
- **Settings:** the switch "Bounced light on screen" (`RendererSwitch::ScreenGi`, `screen_gi`, `OKAY_SCREEN_GI=0`), from
  High, under "Light and shadow"; `ScreenSettings::screenGi` (`ScreenGiSettings`: strength 1, reach 3 m, thickness 0.5 m,
  6 rays, 12 steps); `Stats::screenGi`. `check_backend.py` sets the variable to 0.
- **Not in:** what is off screen or hidden (screen space only), a second bounce, temporal smoothing of its own (TAA smooths
  the per-frame turn), vertex colours, decals and terrain layers in the diffuse colour, the old renderers.

### (e) See-through surfaces in any order (weighted blended order-independent transparency)

**What existed:** alpha-blended items drawn after the opaque ones, sorted back to front by their centres; where two cross,
one is wrong on one side, and it can swap as the camera moves.

**What changed:**
- **The sums:** the alpha-blended items (not glass with transmission, which keeps its own pass, and not water) are drawn
  twice against the colour pass's depth (a new `RenderTargetDesc::depthOf`: a target that borrows another's depth buffer;
  `BgfxDevice` keeps it out of the borrower's destruction): into an RGBA16F picture added up, colour x alpha x w and alpha x w,
  w = alpha x clamp(10 / (1e-5 + (d / 5)^2 + (d / 200)^6), 0.01, 3000) by the distance d (McGuire and Bavoil's equation 7);
  and into a second one multiplied, 1 - alpha. lit does both through `u_refract.y` (1, 2), no uniform more.
- **The composite** (`oit.okayshader`, view 79): the weighted mean colour sum.rgb / sum.a over 1 - (what is let through) of
  the opaque frame, alpha-blended. The particles follow it in that view.
- **Views:** 77 and 78 the sums, 79 the composite; every view after the colour pass moved three on (the post chain starts at 92;
  the views table above; round 14 moved it to 95).
- **Settings:** the switch "See-through in any order" (`RendererSwitch::BlendedTransparency`, `blended_transparency`,
  `OKAY_BLENDED_TRANSPARENCY=0`: sorted as before), at every level, under "Surfaces"; `Stats::oitItems`. Where the targets
  cannot be made the items are drawn sorted, as before.
- **Not in:** the particles (drawn over the see-through surfaces, not mixed with them), glass with transmission, water. A
  weighted mean, not an exact order: where many surfaces of similar distance overlap, colours mix rather than layer.

### (f) Hair (a shading model)

**What existed:** the brushed-metal anisotropy (anisotropic GGX), no hair model.

**What changed:** `MeshRenderer::Shader::Hair` ("Hair" in the Shader list; value 10, after Custom, so saved scenes keep
their values). lit (shadingMode 10): the strand runs along the Brushed Highlights direction (`anisotropyRotation` from the
texture's u, as the anisotropy); diffuse Kajiya-Kay (the sine of strand and light, wrapped 0.25..1 by N.L); two highlights by
the sine of strand and half vector raised to the roughness's Blinn-Phong exponent (2 / alpha^2 - 2, normalised by
(e + 2) / 2 pi): a white one with the strand tilted 0.08 toward the root, a wider (exponent / 4) one in the hair's colour
tilted 0.12 toward the tip. `Stats::hairDraws`. The old renderers draw a Hair material as Standard. Two old comparisons in
lit that took every mode above Posterize (posterize, velvet's sheen) now stop at Velvet.
**Not in:** per-strand noise (no shift picture), a hair picture's alpha for cards beyond the cut-out level, Marschner's
transmission lobe (light through the hair), self-shadowing inside the hair. The strand direction follows the mesh's
tangents: on a sphere whose tangents change per face the highlight shows the faces.

### (g) The clouds' drift in the motion picture

**What existed:** round 8's sky motion (the camera's turning) over the whole sky, clouds included; the clouds' own drift
was not in it, so TAA and motion blur treated drifting clouds as still.

**What changed:** `clouds.okayshader` MODE 5 (`CloudLayer::DrawMotion`, `SkyPass::DrawCloudsMotion`): MODE 4's dome at the
layer's base drawn into the motion picture after the sky's motion, depth-tested against the meshes; where the resolved
clouds cover more than half the light, the screen motion of the cloud point between last frame and this one, the pattern's
drift included (last frame it was (this drift - the last) / km per unit further along; `CloudLayer` keeps the drift of the
Draw before), alpha 0.25 as the sky's. `ScreenSettings::cloudMotion` (no player switch: part of TAA being right);
`Stats::cloudMotion`. **Not in:** the cloud tops' own height (the base is used), the clouds inside the frame's colour pass
seen against meshes (the dome is depth-tested as MODE 4).

**Measured** (`okay_renderer_gl`, OpenGL on Mesa llvmpipe):
- *Bounced light* (200 x 120; a white floor, a red wall lit by a low sun from the side, no shadows, ambient occlusion off):
  the floor 0.25 m from the wall red minus green 79.9 with the bounce, 0.0 without; 3.5 m away 0.0 / 0.0; the wall's sunlit
  face 255 / 236 (the white floor sends light back to it). Speed: the picture scene (two walls, a box, 640 x 400) 23.8 ms
  a frame without, 73.5 ms with (6 rays x 12 steps a pixel and a 25-tap smoothing on llvmpipe; owner: speed later).
  `okay-render-bench` (OkayRenderer on llvmpipe, 40 frames, two runs each, with `OKAY_RAYTRACING=0`: where ray tracing runs,
  its GI bounces and this pass is not drawn, so with the defaults here nothing changes): `simple` 63.9 / 69.4 ms a frame
  without, 89.2 / 90.2 ms with; `shadows` 97.9 / 94.9 without, 118.5 / 119.0 with (about 20 to 25 ms more at the bench's
  size on the software OpenGL; not measured on a graphics card).
- *See-through in any order* (200 x 120; a red and a blue pane of alpha 0.5 crossing in an X, unlit, over a grey wall): red
  minus blue 44 on the left, -44 on the right in any order (each side shows its nearer pane more); sorted -144 / -144 (the
  blue pane, drawn last, over the red on both sides). One pane alone: the two ways differ by 1.0 at most. Speed: four
  crossing panes at 640 x 400, 57.4 ms sorted, 72.3 ms in any order (two more draws of each pane and the composite).
- *Hair* (160 x 160; a flat 3 m patch under a small lamp beside the camera): the highlight's spread across x and y (pixels,
  weighted standard deviation of the bright pixels) 6.6 / 45.4 with strands along x, 45.4 / 6.6 with them turned 90 degrees,
  5.9 / 5.9 for the Standard model (round).
- *The clouds' drift* (160 x 96, the camera still looking up, motion blur on, the sky's clock pinned at 0, 1, 2 s: about
  0.2 km of drift a frame): the clouds' own motion changes the blurred picture by 1.05 grey levels on average, against 0.19
  from run to run (the clouds' temporal history).

**Checked:** `okay_renderer_gl` round 13 alone 33 checks (with the skinned cut-out part below); the whole program 777 checks, 0 failures (743 in round 12;
round 13's parts run at its end; the earlier steps keep round 13's switches off where they compare with the old renderers,
and "the defaults" step leaves the bounced light out of its comparison as it does the lens flare);
`okay_renderer` (Noop) 5090 (the screen passes with the bounced light: 10; a deformed mesh's draw count checked with it off,
its motion pass draws the mesh on its own path); `okr_shaders` 68753 (`ssgi`, `oit`, motion MODE 4, clouds MODE 5 in every
shader language; the precompile list); `okr_shaders_bgfx` 1899; `okr_shaders_gl` 122; `display_settings` 718;
`property_registry` 95009; `display_names` 8087; `save_coverage` 229; `terrain` 156. **Fail before:** against round 12's
shaders (`OKAY_SHADER_DIR`) these parts' checks fail (no `ssgi`, `oit` or clouds MODE 5 program: nothing drawn; no Hair in
lit: a round highlight). The editor's changed files (`RendererSettingsPanel.cpp`, `main.cpp`'s Shader list) were not
compiled. Pictures (outside the repository, 640 x 400): a red and a green wall with a white box, without and with the
bounce; four coloured panes crossing, sorted and in any order; a ball of brown hair, Standard and Hair.

Written from: (d) the rendering equation's irradiance integral with cosine-weighted sampling (Malley's method), screen-space
ray marching (M. McGuire, M. Mara, "Efficient GPU Screen-Space Ray Tracing", JCGT 2014) and screen-space indirect light
(T. Ritschel, T. Grosch, H.-P. Seidel, "Approximating Dynamic Global Illumination in Image Space", I3D 2009); (e) M. McGuire,
L. Bavoil, "Weighted Blended Order-Independent Transparency", JCGT 2013; (f) J. Kajiya, T. Kay, "Rendering Fur with Three
Dimensional Textures", SIGGRAPH 1989, and T. Scheuermann, "Hair Rendering and Shading", GDC 2004 (the shifted highlights,
after S. Marschner et al., "Light Scattering from Human Hair Fibers", SIGGRAPH 2003); (g) the usual screen-space motion
definition (motion.okayshader's). Our own code; no other project's code read. Possible IP conflicts: none found (published
methods; no data tables; no names taken).

### Round 12's GPU-skinned cut-outs; round 11's see-through receiver

- **A GPU-skinned cut-out mesh** is now cut in the distance, motion and traced passes too: `DrawOpaqueItems` draws it
  through the skinned program's own `CUTOUT` variant (`CutVariantOf(skinProg)`: `SKINNED` and `CUTOUT` together; the
  motion pass gives that variant last frame's joints as the plain skinned program), made before the frame
  (`PrepareCutouts`) and in the precompile list. Checked: a GPU-skinned sheet with a Cut-Out Level draws 1 draw through
  the variants (0 without the level; before this round 0 either way: the skinned program drew it whole). The pixels of the
  cut in those passes were not measured.
- **Not done: a see-through receiver taking the tint** (a second pane behind a first still takes none). The tint maps hold
  no depth, so a see-through surface cannot tell the casters in front of it from itself; it needs a depth per tint texel
  (or a second map for see-through receivers). Not started this round. (Done in round 14 (a).)

## Round 14: see-through receivers, more in any order, cheaper bounced light, hair, terrain layers (branch `claude/okayrenderer-r14`, 2026-12-10)

Round 13's gaps and the owner's list after it. Searched first (`rg` over `engine/`, `assets/shaders/okr/`, `editor/` and the
feature map for each item's words; `find_existing.py` not run, as in rounds 10 to 13). Each item extends what existed.

### (a) A see-through surface takes the tint of the see-through casters in front of it

**What existed:** round 11's tint maps (rgb: what the see-through casters let through), read only by opaque surfaces: a
see-through surface is in the map itself and would tint itself.
**What changed (a depth per tint texel, not a second map):** the maps' alpha now keeps 1 - the nearest see-through face's
depth per texel (`shadow_tint.okayshader` and `particles.okayshader` `TINT` write it where the face is in front of the
opaque casters; a new blend `RenderState::Blend::MultiplyMax`, colour multiplied and alpha the larger, bgfx's max blend
equation; the two tint views clear alpha to 0). lit (`tintSee`): a see-through surface that receives shadows reads the
same 3 x 3 taps and takes a tap's tint only where the stored depth is nearer the light than its own by a gap (the sun: 5 cm
in the cascade's depth units, from `u_tintMap[3].y`, the cascade's depth range less four radii, plus two steps of the
half float; a lamp: 2 % of the distance, as 1 - depth is about near / distance there), and divides its own share out of
it when it casts (`receiveShadows` 3: casts and receives; the share by `Pbr.hpp ShadowTransmittance`'s rule from its
alpha, colour, transmission, ior and volume, at least 0.02 per channel). Opaque receivers are unchanged. A second map was
not needed: one depth a texel tells the receiver from what is in front of it, and the division removes its own share.
**Not in:** a see-through caster between the receiver and the opaque surface behind it also tints the receiver (one depth
a texel: the map's product holds it); a channel a receiver lets none of through (pure red glass's green) stays dark
behind any caster; the old renderers. No new switch: part of "Shadows from see-through objects".

### (b) Particles and glass with transmission in see-through in any order

**What existed:** round 13's weighted sums for the alpha-blended items; particles drawn over the composite; glass with
transmission drawn sorted after the frame copy it refracts.
**What changed:**
- **Particles:** the alpha-blended systems go into the two sums (`ParticleFrameLight::oit` 1, 2; `particles.okayshader`
  `u_pScreen.w`: lit's weight, McGuire and Bavoil's equation 7); the added-light systems are drawn after the composite
  (adding light does not depend on the order; `oit` 3). The second pass reuses the first's gathering. Soft edges and the
  scene's light work as before. `Stats::oitParticleBatches`.
- **Glass:** in a frame with glass the sums move after the frame copy (new views 89..91, `kOitLateAccumView` ..
  `kOitLateCompositeView`; every later view moved three on: the post chain starts at 95), the copy then holds the opaque
  frame only, and the glass is drawn into the sums with the copy bound (`u_refract.x` 1, its own refraction as before, its
  alpha 1). The composite then mixes glass, panes and particles by distance. `Stats::oitGlass`. Where the targets cannot be
  made, glass is drawn after the copy as before.
- **Not in:** the water (still after the composite; in a frame with glass mixed in, the water's copy holds the opaque
  frame only, so see-through things under the water are not refracted); a pane behind glass is not seen through the
  glass's refraction but mixed with it by the weights; within one particle system the puffs are weighted, not sorted.

### (c) Bounced light on screen: half size and a history

**What changed:** the gather (`ssgi.okayshader` MODE 0) runs at half the frame's size (a quarter of the rays) and writes the
pixel's distance in alpha; a new history pass (MODE 2, half size, one history per view slot, `ScreenEffects::m_giHist`)
mixes this frame's gather with last frame's result where the pixel was (the motion picture's screen motion back), 0.85 of
the history where it saw the same surface (distance within 5 %), the history first held inside the range of this frame's
3 x 3 gather; the apply (MODE 1) smooths over 3 x 3 texels of the half-size picture (was 5 x 5 full-size pixels).
`ScreenGiSettings::halfSize` (true) and `history` (0.85) bring round 13's way back for comparisons; no new player switch.
Four views now (the diffuse colour, the gather, the history, the apply). The history is forgotten with `RestartHistory`.
**Not in:** a check that the history was drawn last frame (after the switch was off for a while the first frame may read
an old history; the distance test rejects most of it).

### (d) Hair: strands, light through them, smooth tangents

- **Per-strand noise** (no picture): a value noise across the strands (256 strands a picture repeat, across the Brushed
  Highlights direction in uv; our own hash: a golden-ratio step plus a small quadratic) moves both highlights along the
  strand (tilt 0.08 / 0.12 +- 0.05) and changes their strength (+-40 %). No fade with distance (no derivatives in the shader
  language): far away TAA averages it.
- **Light through the hair** (a simple TT lobe): along the strand a Gaussian of the sum of the sines of the light's and the
  view's angles to the strand (width 0.2), around it the cosine across the strand toward -1 to the 4th, times 1 - |N.V| (seen
  where hair is thin, at its outline), in the hair's colour twice; not shadowed (as light through skin).
- **Smooth tangents** (`ExpandMesh`, every mesh with its own normals and uvs): each corner takes the area-weighted mean of
  its vertex's faces' tangents where that is within 60 degrees of its own face's. The mesh's indexed corners then share
  more (smaller uploads: the Noop streaming step's spheres now carry no uvs so its cap stays counted in MeshFor's
  estimate).
**Not in:** a hair picture (strand masks, per-strand shift picture), self-shadowing inside the hair, Marschner's exact
lobes and their azimuthal terms.

### (e) Terrain layers: per-layer normal pictures, triplanar cliffs

- **Per-layer normal pictures** (`TerrainLayer::normalMap`, "Normal Map" in the editor's Texture Layers section; saved as
  `l<i>nm` only when set): lit's samplers are all in use, so the pictures go into round 7's 128 x 128 picture tiles of the
  data picture (`PictureTile`, filled by `UpdateDecals` for each terrain's layers), their tile numbers two to a float in
  `matTiles2.zw`. Read at the layer's repeats, mixed by the layers' shares, faded to flat where a texel gets smaller than
  about a pixel (0.0015 x the distance: the tiles have no mip levels), applied on top of the terrain's own normal map.
- **Triplanar on cliffs:** where the geometric normal's upright share (to the 4th power, normalised) is under 0.98 (about
  40 degrees), each layer is also read on the world's x and z planes (`matLayers.w`: a uv unit in metres, the terrain's
  side times its scale) and mixed by the normal's shares. Switch "Pictures on cliffs" (`RendererSwitch::TerrainCliffs`,
  `terrain_cliffs`, `OKAY_TERRAIN_CLIFFS=0`), from Medium, under "Surfaces" in the Graphics features window;
  `ScreenSettings::terrainCliffs`.
- **Not in:** the layers' normal pictures on the cliffs' side projections (they follow the flat map), the rays' hits and the
  GI probes (still the baked picture: not cheap, the ray shader would need the weights and four pictures more), the bake
  (the old renderers: no normals, no triplanar), more than four layers.

### Measured (`okay_renderer_gl`, OpenGL on Mesa llvmpipe; round 14's parts with `OKAY_TEST_ROUND14_ONLY`)

- *(a)* a white half see-through sheet B 1 m up, a red half see-through sheet A 2.5 m up over half of it, lit from
  above: B under A keeps r g b 0.50 0.25 0.25 of the light (the rule: 0.50 0.25 0.25) for the sun, a spot and a point light;
  round 13's shaders 1.00 1.00 1.00. B beside A: the same with A as without (86.0 / 86.0 sun). Cost: the stacked-panes picture
  (640 x 400) 20.4 ms a frame, 19.9 with round 13's shaders (inside the noise).
- *(b)* a white puff 0.8 m in front of or behind a blue pane: red 124 in front, 65 behind in any order; sorted 155 both. Glass
  (transmission) and a red pane crossing in an X: red minus green 48 left, -11 right in any order; sorted 13 / 13 (glass
  over both sides; before the change, 13 / 13 in any order too). Cost: the glass, panes and smoke picture (640 x 400) 17.3 ms
  sorted, 23.5 ms in any order.
- *(c)* round 13's red wall and white floor: the bounce's red near the wall 80.3 every pixel (round 13's way), 68.9 at half
  size with the history after 12 frames; 0.0 / 0.0 at 3.5 m; the change from one frame to the next over the floor 10.24 /
  6.40 grey levels. Cost (round 13's picture scene at 640 x 400): 18.7 ms without, 47.9 every pixel, 34.8 half size with
  history (a second run: 16.4 / 45.1 / 29.8): the bounce costs about 13 to 16 ms instead of 29.
- *(d)* round 13's flat patch: the streak's change from pixel to pixel across the strands 7.50 for Hair, 4.33 for Standard
  (round 13's shaders: 0.02 for Hair); a ball lit from straight behind, its outline 28.2 for Hair, 5.3 Standard (round 13:
  5.4); a coarse ball (12 x 16 faces, strands pole to pole) against a fine one: the mean difference 4.04 with smooth
  tangents, 4.65 with each face's (lit already turns the tangent square to the smooth normal, which hid most of the faces).
- *(e)* an 8 m terrain, a grey layer with a ridged normal picture seen from 1.5 m: luma spread 55.9 with it, 0.0 without
  (round 13's shaders 0.0); from 60 m up 0.0 / 0.0 (faded). A 3 m cliff with a checker layer: the blocks change 5 times
  down the face (round 13's shaders 0), 0 with the switch off. Cost (a 20 m terrain with a 5 m cliff filling much of the view,
  640 x 400; the machine was shared): with the cliffs' pictures 32.1 / 32.6 ms a frame, without 21.8 / 22.3 (one run), and
  46.7 / 47.9 against 28.6 / 32.7 (two later runs): about 45 to 65 % more in a view that is mostly cliff, nothing on flat
  ground; the normal pictures cost nothing measurable (31.5 / 32.2 against 32.1 / 32.6 ms).
- Not run: `okay-render-bench` (none of its scenes has stacked see-through things, glass with panes or a cliff; the
  `terrain` scene was not timed with the new switch).

**Checked:** `okay_renderer_gl` round 14 alone 33 checks; the whole program 810 checks, 0 failures (777 in round 13);
`okay_renderer` (Noop) 5090; `okr_shaders` 68753; `okr_shaders_bgfx` 1899; `okr_shaders_gl` 122; `terrain` 158 (the normal
picture saved only when set and read back); `display_settings` 731; `property_registry` 95009; `display_names` 8087;
`save_coverage` 229. **Fail before:** against round 13's shaders (`OKAY_SHADER_DIR`) 8 of round 14's checks fail ((a) at
all three lights, the puff behind the pane, the strands' noise, the light through hair, the ridges, the cliff); the glass
checks (3) fail with the glass kept out of the sums (a build with that line reverted); the hair's facet check measured 4.65
with the smoothing off in the same build (over its limit of 4.35: a narrow margin, measured once each way). The editor's changed files (`RendererSettingsPanel.cpp`,
`LevelTools.cpp`) were not compiled. Pictures (outside the repository, 640 x 400): stacked panes before and after; glass,
panes and smoke sorted and in any order; the bounce every pixel and at half size; a ball of hair before and after; a
terrain with a cobbled cliff before, after and with the cliffs switch off.

Written from: (a) round 11's tint map with a nearest-depth channel (the idea of a depth beside a translucent shadow map, as
in "translucent shadow maps"; our own max-blend and self-share division); (b) M. McGuire, L. Bavoil, "Weighted Blended
Order-Independent Transparency", JCGT 2013; (c) reverse reprojection (D. Nehab et al., Graphics Hardware 2007) with
TAA's neighbourhood clamp (B. Karis, SIGGRAPH 2014 course); (d) S. Marschner et al., "Light Scattering from Human Hair
Fibers", SIGGRAPH 2003 (the TT lobe's shape, simplified), T. Scheuermann, GDC 2004 (shifted highlights, per-strand
shift), per-vertex tangents averaged over the faces (the usual smooth-tangent construction); (e) triplanar projection
(blending three planar projections by the normal, as in R. Geiss, GPU Gems 3, 2007, chapter 1, the idea only). Our own
code; no other project's code read. Possible IP conflicts: none found (published methods; no data tables; no names taken).

## Round 15: water among see-through things, softer and animated particles, hair pictures, cliffs' bumps (branch `claude/okayrenderer-r15`, 2026-12-10)

Round 14's gaps and the owner's list after it. Searched first (`rg` over `engine/`, `assets/shaders/okr/`, `editor/` and the
feature map for each item's words: water / OIT / refraction copy, soft particle, flipbook / sheet / frame, hair, triplanar,
history; `find_existing.py` not run, as in rounds 10 to 14: it is very slow here). Each item extends what existed.

### (a) Water in "see-through in any order"

**What existed:** the water drawn after the frame copy, over everything else (its depth written); round 13's sums and their
composite before it. So a pane, a puff or glass in front of the water was drawn under it (seen only faintly in the water's
refraction, displaced), and in a frame with glass mixed in (round 14) the water's copy held the opaque frame only, so see-through
things under the water were not seen through it.
**What changed (a split at the water's level, not the water in the sums):** in a frame with water the see-through items, the glass
and the particles are drawn twice, each time only the part on one side of the water's level (`u_refract.w` in lit, `u_pLights.z`
in the particles: |w| - 10000 the level, the sign the side; a `discard` per pixel by the world height): the **far side** (from the
camera) first, mixed and composited as before, then the frame is copied for the water (round 14's glass path copies once more,
views 94-98), so the water refracts what is under it; then the water (depth written); then the **near side**, against the depth
with the water in it: the glass reads a copy taken after the water (views 101-105), the sums and their composite (106-108), the
added-light particles after them. One plane a frame: the level of the water the camera is over or under (`Water::SurfaceAt`), else
the nearest visible water's; waves move the surface around it by their height. With "See-through in any order" off, the
particles are split the same way (the panes are not: they stay in the colour pass, under the water). `ScreenSettings::waterSplit`
(on; no player switch: part of see-through in any order being right, off only for comparisons), `Stats::waterSplit`.
**Not in:** several waters at different levels in one view (one level; done in round 16 (d)), the waves' own height at a pixel (a flat level), the
panes with "See-through in any order" off (done in round 16 (d)); the water itself is not in the weighted sums (it stays a surface that refracts).

### (b) Particles: soft everywhere, the sun's shadow across a puff, flipbooks

- **Near the camera:** with a Soft Edge, a puff fades as it comes within its Soft Edge of the camera (clamp((distance - 0.1 m)
  / Soft Edge, 0, 1)): no hard cut where the near plane slices it, also where there is no distance picture (reflection probe
  captures: the soft switch, not the picture, decides; `ParticleFrameLight::soft`).
- **Against the water:** the puffs drawn over the water (the near side of (a)) also fade against its surface: the water meshes'
  own distances (`DrawLinearDepth`'s new `onlyWater`, view 100, `m_waterSoftRt`), read in a fourth sampler (`waterDist`, the
  nearer of it and the scene's distance; `u_pExtra.x`).
- **The sun's shadow across a puff:** four compares at points a quarter of the puff's half size around the pixel (along the
  camera's right and up) instead of one: a shadow's edge across a thick puff is as soft as the depth of smoke the light goes
  through there (round 10: one compare, a hard line across the puff).
- **Flipbooks** (`ParticleSystem::sheetColumns`, `sheetRows`, `sheetCycles`, `sheetBlend`; "Flipbook Columns", "Flipbook
  Rows", "Flipbook Cycles", "Smooth Flipbook" in the Inspector; saved as one `particlessheet` record only when the picture has
  more than one frame; the grid held to 1..64, a NaN cycle count to 1): the picture is a grid of frames played left to right,
  top to bottom over each particle's life, Cycles times. `rhi::ParticlePass` gives each particle its frame's cell (so the old
  renderers step through the frames too) and, in `SheetData()`, the next frame's offset and share; OkayRenderer's particle pass
  then sends a fifth instance vector (80-byte records, as the motion pass's; `Impl::Records` now makes both) and mixes the two
  frames (`u_pExtra.y`).
- **Not in:** the lamps' shadow tiles and the clouds' shadow on particles, light per pixel inside a large puff (still at the
  quad's corners, the frame's first 16 lights), particles colliding with the depth picture (the simulation is on the CPU and
  has no depth picture: its plane and Terrain collisions stay), flipbook motion vectors between frames. (Round 16 (b): the
  lamps' and the clouds' shadows, light per pixel and collisions with what the camera sees done.)

### (c) Hair: a strand picture, light inside the hair

- **A picture's strand ends:** a Hair material with a Cut-Out Level keeps a pixel under the level with the chance alpha / level
  (the level times interleaved gradient noise per pixel, stepped each frame by `u_time.y`, the frame in a 16-frame cycle), so
  the thin, fading ends of the strands in a hair card's picture stay (TAA smooths them into soft ends) instead of being cut off
  at one hard level. Above the level solid, as any cut-out; the shadow and depth passes still cut at the level.
- **The picture's strands in the highlights:** with a colour picture, the strand noise of round 14 comes from the picture: its
  brightness at the pixel against its mean (its smallest level), so a strand drawn lighter or darker moves and strengthens its
  highlight. Without a picture, round 14's made-up noise.
- **Light inside the hair** (the sun): where the sun's shadow falls on hair, its depth is compared four times more with the
  receiver moved 1..4 steps of a quarter of the material's Thickness (0.1 m by default: 2.5 cm steps) toward the sun, weighted
  0.4, 0.3, 0.2, 0.1: a strand just under the hair's lit outside keeps most of the light, one a whole Thickness inside none
  (a deep-opacity approximation from the one depth map); never darker than the shadow itself.
- **Not in:** the lamps' shadows inside the hair (done in round 16 (c), with the traced sun; the sun's cascades only; a frame whose sun shadow the rays trace has no
  light inside the hair), alpha-to-coverage with MSAA (TAA does the smoothing), Marschner's exact lobes. The picture's strands
  in the highlights were not measured on their own (no check).

### (d) Terrain cliffs: the layers' normal pictures on the side projections

On a cliff (round 14's triplanar band) each layer's normal picture is now also read on the world's x and z planes at the same
repeats, its bend mixed by the normal's shares and added in world space (u along z or x, v up; the flat map's bend counts by
its share only). Two picture-tile reads more per layer on cliffs, none on flat ground. **Not done: the ray-traced hits and
the GI probes still see the baked ground picture** (`raytrace.okayshader` reads one 64 x 64 atlas tile per instance and has no
sampler or record room for a weights picture and four layer pictures; the bake follows the same blend rule, so the hits' colours
match at the bake's resolution). Done in round 16 (a).

### (e) The bounced light's history knows whether it was drawn last frame

`ViewState::giFrame` keeps the frame the bounced light was drawn in for each view; when that is not the view's last frame (the
switch was off, or a frame of that view had no screen passes: `FindViewSlot` then clears it), the history is forgotten
(`ScreenEffects::ResetGiHistory`) before the gather; `Stats::screenGiRestart`.

### Measured (`okay_renderer_gl`, OpenGL on Mesa llvmpipe; round 15's parts with `OKAY_TEST_ROUND15_ONLY`)

- *(a)* a calm lake (y = 0) over a white floor 1 m down, seen from 3 m up (200 x 120): a red pane above the water, red minus
  green 172.0 with the split, 7.4 in round 14's order (under the water), -74.3 in round 14's order with glass in the frame; a red
  pane 0.45 m under the water with glass in the frame 10.0 with the split, -73.0 in round 14's order (not in the water's copy;
  10.1 without glass either way); a white puff above the water, luma 231.5 / 187.0. Cost (the lake with glass, panes and smoke,
  640 x 400; the machine was shared): 77.0 against 81.8 ms a frame, a second run 53.6 against 59.1 (about 5 ms: the second copy
  chain and the second sums).
- *(b)* a puff straight ahead with a 0.3 m Soft Edge keeps 0.50 / 0.73 / 1.00 of itself at 0.25 / 0.32 / 1 m (the rule 0.50,
  0.73, 1.00); round 14's shaders 1.00 at all three. A puff over the lake, 4 cm above the water with the surface 0.22 m behind
  it, Soft Edge 1 m: it keeps 0.21 of its top's brightness (round 14's shaders 0.88: the floor 1 m down was the only surface).
  A two-frame flipbook (red, blue) a quarter through its life: red 127 blue 128 mixed, 255 / 0 stepped (round 14: the whole
  picture, 85 / 170). A lit puff 2.2 m across half in a roof's shadow: 18 pixels between lit and shadowed across its middle
  row, 0 with round 14's shaders. Cost: the smoke over the lake (640 x 400) 41.0 / 33.1 ms without the split, 46.7 / 36.8 with
  it (the water's distances and the near side's own draw); `okay-render-bench` `particles` (60 frames, three runs each, the
  machine shared) 262 / 271 / 234 ms a frame against 287 / 242 / 224 with round 14's shaders (inside the noise).
- *(c)* a hair card with picture alpha 0.25 under a Cut-Out Level of 0.5 keeps 0.50 of its pixels (the rule 0.5), 1.00 with alpha
  0.75; Standard 0.00 / 1.00 (round 14's shaders: hair 0.00 too). Two hair sheets (Thickness 1.2 m: 30 cm steps), the sun at 45
  degrees: the lower one where the upper's shadow falls keeps 33.5 with a 45 cm gap, 13.8 with 1.8 m, 80.4 open; a Standard
  sheet 13.8 / 98.6 (round 14's shaders: 13.8 at both gaps). The hair picture's cost was inside the noise (36.8 and 29.8 ms
  a frame here, 55.6 and 55.2 with round 14's shaders on a busier minute).
- *(d)* a 3 m cliff with a ridged normal picture, seen from the side: the luma's spread along a row across its face 53.1 with the
  picture, 0.0 without (round 14's shaders 2.7). Cost: round 14's cobbled cliff picture (640 x 400) 147.6 ms against 112.1 with
  round 14's shaders, one run each on a shared machine (not separated from the noise).
- *(e)* twelve frames of a red wall's bounce, two frames without the bounce and a green wall, then one with it: the history
  restarted (`screenGiRestart` 1; 0 on the next frame) and the floor's red minus green -68.9, the same as a view that never saw
  the red wall. Without the restart the same -68.9 (round 14's neighbourhood clamp keeps most of an old bounce out already); its
  flag check fails.

**Checked:** `okay_renderer_gl` round 15 alone 27 checks; the whole program 837 checks, 0 failures (810 in round 14);
`okay_renderer` (Noop) 5100 (the `particlessheet` record saved only for a flipbook, read back, hostile grids held; the gathering
of a two-frame sheet: frame 0's cell, the next +0.5, mixed 0.50); `okr_shaders` 68887; `okr_shaders_bgfx` 1905; `okr_shaders_gl`
122; `property_registry` 95137 (the flipbook's cycles and mixing ride on its columns, as the conditional records in
`docs/engine/properties.md`); `display_names` 8099; `save_coverage` 229; `particles_serialize` 57; `display_settings` 731;
`terrain` 158. **Fail before:** against round 14's shaders (`OKAY_SHADER_DIR`) 7 of the 27 fail ((b) near the camera, against
the water, the flipbook's mix, the puff's shadow edge; (c) the card's ends, the light inside the hair; (d) the cliff); (a)'s
checks against round 14's order in the same build (`waterSplit` off: the pane above the water and the pane under it with glass);
(e)'s restart flag with the restart taken out (one build). The editor was not built or run (no editor file changed: the
flipbook's fields are in the Inspector through the property registry). Pictures (outside the repository, 640 x 400): a lake with
panes, glass and smoke before and after; smoke over the lake before and after; a fringe of hair cards over a ball of hair before
and after; round 14's cobbled cliff before and after.

**Not done / unverified:** what "Not in" above lists; (f) (the next audit items) was not started; Direct3D, Vulkan, Metal:
unverified; not measured on a graphics card.

Written from: (a) the plane split as our own construction (a fragment's side of a level; the order "under the surface, the
surface, above it" is the painter's rule); (b) the soft edge's linear ramp (round 10's), the camera fade as the same ramp of the
distance to the eye, a texture-sheet flipbook as a grid of frames with a linear mix between neighbours (the usual idea; our own
code), the shadow's spread over points of the puff (our own); (c) interleaved gradient noise (J. Jimenez, SIGGRAPH 2014, as lit's
shadow filter already uses) for stochastic alpha, deep shadow maps' idea of light falling off through a volume (T. Lokovic,
E. Veach, SIGGRAPH 2000; T.-Y. Kim, U. Neumann, "Opacity Shadow Maps", 2001), approximated from one depth map (our own ladder and
weights); (d) triplanar normal blending (the idea of R. Geiss, GPU Gems 3, chapter 1, as round 14's colours), the bends added in
world space as a "whiteout"-style blend (our own form); (e) the history rule (our own). Our own code; no other project's code
read. Possible IP conflicts: none found (published methods; no data tables; no names taken).

## Round 16: terrain layers in the rays, particles lit per pixel and colliding, hair in traced frames, several waters, glowing objects with a size (branch `claude/okayrenderer-r16`, 2026-12-10)

Round 15's gaps and the owner's list after it. Searched first (`rg` over `engine/`, `assets/shaders/okr/`, `editor/` and the
feature map for each item's words: atlas / tile / weights, particle light / shadow tile / cloud shadow / collision, hair /
deep opacity, water level / split, glow light; `find_existing.py` not run, as in rounds 10 to 15: it is very slow here). Each
item extends what existed.

### (a) The ray-traced hits and the GI probes see the painted terrain layers

**What existed:** the rays' atlas (`SceneRenderer::RayAtlasTile`: 256 tiles of 64 x 64 in one 1024 x 1024 picture, a box
filter of each base-colour picture), one tile per instance (its baked ground picture for a terrain), eight records per
instance with two free floats.
**What changed (an atlas and a packed record):** the weights picture and each layer's picture get atlas tiles like any
other picture (the weights box-filtered to 64 x 64: a lower resolution than lit's, which reads the full weights; at most one
texel per 2 m on a 128 m terrain); an instance with layers points (record 4's w) at a block of ten records after the
instances (layers, Height Blend, the weights' size; the weights tile; then each layer's tile and its tint and repeats).
`raytrace.okayshader` blends them at the hit by lit's rule (`Terrain::BlendLayers`, Height Blend included), in MODE 1
(reflections) and MODE 4 (the probes' rays). A picture made in memory (`@` names: the bake and the weights) gets its tile made
again when its serial moves, so a brush stroke reaches the rays (before, a tile was made once, also for the bake).
`ScreenSettings::rayTerrainLayers` (on; off only for comparisons: the baked tile, as round 15), `Stats::rtTerrainLayers`.
**Not in:** the cliffs' side projections and the layers' normal pictures in the rays (the flat map's colours only); the
weights at their full resolution; more than four layers.

### (b) Particles: lit per pixel, the lamps' and the clouds' shadows, colliding with what the camera sees

- **Light per pixel:** the light loop moved from the quad's corners into the fragment (moved, not copied); the corners keep
  the ambient light and the made-up facing, blended across the quad and normalised per pixel. A lamp near a large puff now
  lights a spot on it. (Round 10's check of the corner formula now checks the per-pixel one: the middle of a sunlit puff
  takes 0.25 of the sun where the corners' blend gave their mean.)
  Every lit puff pays for it, not only large ones (one loop for both, no second copy); the cost is below.
- **The lamps' shadows:** a spot's or point light's shadow tile (lit's `u_localShadow` / `u_localMatrix`, the first 16
  tiles) at four points of the puff around the pixel, as the sun's; only for systems that receive shadows.
  `Stats::particlesLampShadowed`.
- **The clouds' shadow** on the sun: the data picture's clouds region (lit's), at the pixel's ground point.
  `Stats::particlesCloudShadowed`.
- **Collisions with the depth picture, on the CPU (chosen):** the simulation runs on the CPU (`ParticleSystem::Update`, with
  its plane and Terrain collisions; nothing simulates particles on the GPU), so the renderer draws the opaque scene's distances
  128 texels across (a 16:9 view 128 x 72) and reads them back without waiting (`SeenDepthForParticles`, one or two frames
  late, only for a scene with such a live system), into `ParticleSeenDepth`. A system with **Collide with What the Camera
  Sees** (`ParticleSystem::collideSeen`, with Collision on; saved as `particlesseen 1` only when on; in the Inspector through
  the property registry) puts a particle that went behind a seen surface (by at most a quarter of its distance plus 0.3 m)
  back on it, with the normal from the neighbouring texels and the Terrain collision's response (one shared code path).
  `Stats::particleSeenDepth`. Why not on the GPU: it would need the whole simulation there (positions, life, emission,
  the CPU's other collisions); the read-back is 37 KB a frame and a draw of the opaque scene at 128 x 72.
- **Not in:** lamps whose tiles are past the first 16, and lamps the rays trace (they have no tile; in a frame whose lamp
  shadows are traced, particles take no lamp shadow); particles off the screen or behind something else (they pass
  through); the water's surface as a collider; the old renderers.

### (c) Light inside hair for lamps and in ray-traced frames

lit: a lamp's shadow tile on a Hair material takes round 15's ladder (the receiver moved 1..4 steps of a quarter of
Thickness toward the lamp, along its ray so the same texel, compared with the tile's depth; weights 0.4, 0.3, 0.2, 0.1;
never darker than the shadow). `raytrace.okayshader` MODE 0 and 3: a Hair item's shadow rays (`u_rtHair`, its step) find
the nearest blocker instead of any, and keep 0.4 + 0.3 + 0.2 + 0.1 of the light for a blocker within 1, 2, 3, 4 steps; the
trace passes group copies by the step too. **Not in:** a lamp's soft-shadow filter for hair (the ladder is on top of it).

### (d) Several waters in one frame; the panes split without "See-through in any order"

Round 15 split at one level. Now lit and the particles test the line from the eye to the point against up to four water
squares (`u_waterCut`: centre, level, the square's axis and half sizes; the ones the camera is over or under first, then the
nearest): a point behind a water from the eye is drawn before the water, the rest after it. With "See-through in any order"
off, in a frame with water the alpha-blended items keep their back-to-front order and are drawn twice: the far side at the
end of the colour pass, the near side over the water (view 99). `Stats::waterSplitWaters`, `waterSplitPanes`.
**Not in:** more than four waters (the four nearest), tilted waters, the waves' height at a pixel (the flat level), glass with
transmission without the sums (still after the water).

### (e) Picked: a glowing object's light has its size and shape

Of the audit's rows still open (glowing surfaces lighting the scene "partly", displacement of the mesh, objects blended
into the ground), the glow light is what a game maker sees in most scenes (neon signs, screens, lava, strip lights): a glow
lamp shone from the object's pivot as a pinpoint, so a 3 m neon tube lit a round spot under its middle. Now
`ApplySceneLight` puts the lamp at the middle of the shown mesh's box and gives it the object's size through round 10's lamps
with a size: a tube along the longest side when that is over twice the others, else a ball as big as the object on average.
No switch (no cost: the same light, a size). **Not in:** shadows from glow lamps (the lamp is inside its own object), the
panel's one-sided light.

### Measured (`okay_renderer_gl`, OpenGL on Mesa llvmpipe; round 16's parts with `OKAY_TEST_ROUND16_ONLY`)

- *(a)* a 32 m terrain (a 64-texel bake: 50 cm a texel) painted with a 16 x 16 checker at 128 repeats (12.5 cm blocks), seen
  in a mirror turned 45 degrees down with ray-traced reflections (200 x 120): the luma's spread in the mirror 51.8 with the
  layers per hit, 0.0 with the baked tile (round 15's way, `rayTerrainLayers` off); the whole terrain painted blue
  (`FillLayer`, a new serial): the mirror's red / blue 43.9 / 180.7 (129.2 / 129.2 before the stroke). Round 15's shaders: 0.5
  and the stroke not seen (199.5 / 199.5).
- *(b)* a 3 m lit puff with a lamp 0.4 m in front of its middle (reach 1 m, every corner out of it): luma 255.0 in the middle,
  65.1 0.6 m aside (round 15's shaders: 32.6 / 32.6, the corners' blend). A 3 m puff under a spot light 2.2 m above, a board over
  its left half: luma 59.2 left, 130.8 right (round 15's shaders 48.0 / 48.0). A 2 m puff under a full cloud cover: 77.5 without
  the clouds' shadow, 21.4 to 39.3 with it (the clouds' history moves from run to run; round 15's shaders 97.6 / 97.6). 40 sparks
  falling onto a 3 m slab (no Terrain, the plane 5 m below): 0 of 40 on it without Collide with What the Camera Sees, 40 of 40
  with it (192 put back over 45 frames; 44 distance pictures arrived in the 45 frames, so one frame late).
- *(c)* round 15's two hair sheets (Thickness 1.2 m), the lower one in the upper's shadow, luma with a 45 cm / 1.8 m gap, open:
  a spot light's tile 47.2 / 13.8 / 69.4 (round 15's shaders 13.8 / 13.8); the traced sun 35.5 / 15.7 / 80.4 (15.6 / 14.7); a
  traced spot light 31.6 / 14.8 / 69.4 (14.8 / 14.5). A Standard sheet takes the shadow whole in all three (13.8 to 14.7).
- *(d)* a low pond (level 0) with a red pane 0.5 m above it, a high pond (level 1.5) with a red pane 0.5 m under its surface,
  the camera nearer the high one (round 15's single level would have been the high pond's): red minus green on the upper pane
  202.1 split, 100.3 without the split (under the water); the lower pane 99.6 (seen through its water) both ways. With "See-through
  in any order" off: 203.0 split, 100.3 not (round 15 drew the panes in the colour pass, under every water); 2 waters in the
  split, 2 panes split.
- *(e)* a 3 m glowing tube 0.4 m over a floor: the floor under its middle / 1 m along it 54.3 / 44.2 as a tube, 108.2 / 31.9 as
  round 15's pinpoint at the pivot.
- *Cost* (the test's 640 x 400 pictures, 6 frames each read back, mean ms a frame on llvmpipe; round 15's shaders through
  `OKAY_SHADER_DIR` for the before; the machine was shared with other builds): the lit puff by a lamp 7.5 against 5.7, the puff
  under a spot light with its shadow 12.4 against 9.0 (the lights per pixel and the lamp's four tile reads: about a third more
  for a puff filling much of the view); the mirrored terrain 161.3 with the layers in the rays, 178.3 with the baked tile (the
  same within the noise: four atlas reads more per reflected hit); the two ponds, panes sorted, 34.4 split against 30.8 not split
  (the panes' second draw and the near side's views). The particles' collision costs a 128 x 72 draw of the opaque scene and a
  37 KB read-back a frame, only while such a system is alive: not timed on its own. Not run: `okay-render-bench` (not built
  this round: the disk and the shared machine), so the `particles` scene's cost of the per-pixel light is not measured.

**Checked:** `okay_renderer_gl` round 16 alone 28 checks, 0 failures; the whole program 865 checks, 0 failures (837 in round 15); `okay_renderer` (Noop) 5109 checks, 0 failures
(the layer block's records). **Fail before:** against round 15's shaders (`OKAY_SHADER_DIR`) 8 of the 28 fail ((a) the spread
and the stroke, (b) the light per pixel, the lamp's shadow and the clouds' shadow, (c) all three hair cases); (b)'s collision and
(e) are C++ only and are compared inside the test (without the setting / as a pinpoint); (d) is compared with the split off.
Not built or run: the editor (no editor file changed: the new particle setting is in the Inspector through the property
registry), `property_registry`, `display_names`, `save_coverage`, `particles_serialize`, `okr_shaders*` (the shaders were built
by the renderer at run time on OpenGL only). Pictures (outside the repository, 640 x 400): the mirrored terrain with the baked tile and with the layers; a puff by a lamp and a puff in a spot light's shadow, round
15's shaders and round 16's; two ponds with panes, not split and split (sorted); a neon tube as a pinpoint and as a tube.

**Not done / unverified:** what "Not in" above lists; Direct3D, Vulkan, Metal: unverified; not measured on a graphics card.

Written from: (a) texture atlases and record packing (our own layout), Terrain::BlendLayers (round 13's rule); (b) the
same light formulas as round 10, per pixel; shadow-map lookups (L. Williams, SIGGRAPH 1978) at four points as round 15;
collision against a depth picture (the common real-time idea of colliding particles with what the camera's depth buffer holds;
the idea only: our CPU form, thickness rule and normal from neighbouring texels);
(c) deep shadow maps / opacity maps (Lokovic and Veach 2000; Kim and Neumann 2001) as round 15, along the shadow ray;
(d) a segment-against-rectangle test (plain geometry); (e) sphere and tube lights (round 10's; B. Karis, SIGGRAPH 2013
course, the idea). Our own code; no other project's code read. Possible IP conflicts: none found (published methods; no
data tables; no names taken).

## Frame cost of a built map (branch `claude/scene-fps`, 2026-12-09)

The owner's report: the editor's Scene view (about 1072 x 473) showed 28 frames a second on a low-poly island of 447
objects in Edit mode, 60 with 7 objects, and "the fog makes the editor really slow too". Measured with
`tests/bench_okr_frame.cpp` on the fixed scene `tests/island_scene.hpp` (446 mesh objects: 64 ground tiles, 50 road and
river pieces, 300 trees of three kinds, 24 rocks, 8 houses, a 300 unit sea, a sun). **Nothing here was measured on
Windows or on a graphics card.** Two kinds of numbers: the Noop device (every call accepted, nothing drawn: draws per
frame and the renderer's own CPU time) and OpenGL on Mesa llvmpipe (a CPU rasterizer: its "GPU" times are the shader
work done on the CPU, a rough guide to what costs most, and they move by 20 % or more from run to run on this shared
machine).

**What a frame cost before (still camera, no quality level chosen, which is how the editor started):**

| | objects | device draws | of those, distance and motion passes | renderer CPU ms (Noop, 1072 x 473) | frame ms (llvmpipe, 536 x 236) |
|---|---|---|---|---|---|
| island without the trees | 146 | 430 | 420 | 0.98 | 98 |
| island | 446 | 1,210 | 1,191 | 3.99 | 276 |
| island + sea | 446 | 1,613 | 1,588 | 4.14 | 342 |
| island + fog | 446 | 1,611 | 1,588 | 4.61 | 293 |
| island + sea + fog | 446 | 1,617 | 1,588 | 4.61 | 354 |

The causes, largest first (llvmpipe, same run unless said):

1. **Ray tracing was on.** With no level chosen the editor drew every feature (rule 17), ray tracing included: the sun's
   shadow and the ambient occlusion are rays per pixel through the scene's tree in a fragment program. Island: 276 ms
   traced against 115 ms with `OKAY_RAYTRACING=0`; without the trees 98 against 51. In a later run the traced view alone
   was 239 of 363 ms. Its cost grows with the object count (65 ms at 146 objects, 205 to 239 ms at 446). No quality
   level has it except Ultra.
2. **The colour pass.** 40 ms without the trees, 90 to 120 ms with them (no ray tracing): every tree pixel that a later
   draw covers was shaded in full first. Not changed here (below, "not done").
3. **The sea.** About +28 ms a frame (115 to 143); its two views (the water surface, the copy it refracts) were 37 ms.
4. **Fog.** +22 ms (115 to 137) at the shipped switches, +24 ms at High, +3 ms at Medium (the froxel fog is off there:
   lit's own fog formula). Its parts: a full-size distance pass over every object (397 draws), the froxel passes and
   the apply pass (about 19 ms together). In a traced frame the fog also has the sun's cascades drawn for itself.
5. **The distance and motion passes drew one object per draw.** TAA, SSR and detailed corner shading each need a pass
   over every visible object (motion, surface, reflection weight), the water and the fog a distance pass: four passes
   of 397 draws each beside a colour pass of 16 draws.
6. **The renderer's own CPU time per object.** A profile (callgrind, Noop): `meshhash::MeshSample` was 43 % of the
   frame (every mesh's vertices hashed again in every pass and every shadow view), `visibility::Build` 14 % (a third of
   it reading every vertex for a box), the shadow plan's scene bounds 6 % (the same), GPU caster culling 9 % (run every
   frame, also when every cascade was kept).

**What changed:**

- `DrawMotion` goes through `DrawOpaqueItems`, which groups copies of one static mesh into one instanced draw (`motion`
  got INSTANCED variants, in the precompile list). Motion pass: only objects that did not move since the view's last
  frame (the same matrix, bit for bit) share a draw; surface pass: equal roughness; reflection-weight pass: equal
  material values (`groupKey`). A moved object draws alone with its own last-frame matrix. A Decal's cut mesh is no
  longer drawn in these passes (the colour pass never drew it). The distance pass (`DrawLinearDepth`) was instanced the
  same way by round 7 on main while this branch was open (the same change, made twice; main's is the one kept).
- `SceneRenderer::SampleOf`: a mesh's sample hash once a frame.
- `MeshLocalBox` (Culling.hpp, the cache `MeshLocalSphere` already had): `visibility::Build`'s boxes and
  `ShadowSceneBounds` no longer read every vertex each frame. The cache now also works its bounds out again on every
  64th lookup, so a vertex moved in place that its three probes miss is right a few frames later (before: never, for
  the sphere the frustum test uses).
- GPU caster culling is prepared only when a cascade is drawn.
- The editor starts at this PC's automatic quality level for the run when no level was chosen (below).

**After (same scene, same machine):**

| | device draws | distance and motion passes | renderer CPU ms (Noop) |
|---|---|---|---|
| island without the trees | 22 | 12 | 0.79 |
| island | 46 | 27 | 1.93 |
| island + sea | 58 | 33 | 2.06 |
| island + fog | 56 | 33 | 2.16 |
| island + sea + fog | 62 | 33 | 2.17 |
| island + sea + fog, camera moving (cascades drawn) | 78 (before 1,625) | 33 | 2.50 (before 5.15) |
| island + sea at Medium | 35 (before 817) | 12 | 1.96 (before 3.72) |

Measured again after main's rounds 6 and 7 were merged in (round 7 adds a distance pass for contact shadows): island
54 draws and 1.92 ms, island + sea 61 and 2.25 ms, island + sea + fog 65 and 2.32 ms, the same with the camera moving
81 and 2.27 ms, island + sea at Medium 36 and 1.82 ms. (No "before" exists for that merged state.)

The profile's frame went from 25.5 to 13.8 million instructions. On llvmpipe the frame times did not change beyond
the noise: there the pixels cost, not the draws. What fewer draws save in Direct3D 11's driver is **not measured**.

**The quality level decides most of the frame** (llvmpipe, before the changes, one run): island 276 ms with nothing
chosen, 133 ms at High, 84 ms at Medium; island + sea + fog 354, 175 and 106 ms. So the editor no longer starts at
"every feature on": with no level chosen it applies this PC's automatic level for the run (`hwstartup::Resolved()`,
`DisplaySettings::SetQualityForThisRun`; what a built game picks on its first run), says so in the Console, and Lighting
> Graphics features shows "(automatic for this PC)". Nothing is saved; a saved or picked level or switch replaces it;
Ultra is still every feature. This is the owner's to reverse (rule 17 against the frame rate): it is one commit.
No editor was built here: the two files pass `-fsyntax-only` with g++ and with the MinGW compiler, and the change was
**never run**.

**Not done:** the colour pass's overdraw (a depth-only pass before it, or drawing the instanced groups nearest first;
needs a GPU to check that the two programs' depths agree); ray tracing's own speed; the froxel passes and the sea's two
views; presenting the editor's views without the read-back (`OKAY_RENDERER_DIRECT=1`, a trial); the editor's own panels
(Hierarchy, Inspector, diagnostics) were read, not measured: the scene fingerprint for the Problems list walks every
object and component each frame in Edit mode.

### Round 2 (branch `claude/editor-speed-2`, 2026-12-09)

Same scene and machine. Every change was measured with the old and new code run in turns in one sitting (an
environment switch in a local build, removed before the commit), because this shared machine's times move by 20 % and
more between sittings. llvmpipe numbers: `bench_okr_frame --backend gl --profile --size 536x236 --quality 2` (High,
what most PCs get as their automatic level), median of the runs with the range. **Nothing here was run on Windows or on
a graphics card.**

| Change | Scene | Device draws | Renderer CPU ms (Noop) | llvmpipe frame ms before | after | Kept |
|---|---|---|---|---|---|---|
| 1. The Problems list's scene hash at most 4 times a second | the editor, 448 objects | - | 0.29 ms per hash (Release); 17.5 ms of every second at 60 frames a second, now at most 1.2 | - | - | yes |
| 2. Opaque instanced groups drawn nearest first | island | 69 / 69 | 1.8-2.5 both (noise) | 152.5 (148-157) | 162.2 (157-167) | no |
| 3. Froxel fog keeps last frame's cells when nothing changed | island + fog | 84 / 83 | 1.9-2.7 before, 2.4-2.6 after (noise) | 187.3 (170-218) | 162.6 (153-177) | yes |
| 3. same | island + sea + fog | 91 / 90 | 2.2-3.2 before, 2.3-2.9 after (noise) | 211.7 (203-259) | 203.0 (194-232) | yes |

1. **The Problems list.** `ProjectDiagRunner::SceneHash` (moved out of `ProblemsPanel.cpp`) walked every object and
   component in every Edit-mode frame to see whether the scene's checks must run again. The runner now works it out
   only on the first tick and then at most every `sceneThrottle` (0.25 s), the time the checks already waited; a change
   is still seen within that time. `test_project_diag_runner` checks that the hash notices every kind of change the checks
   read (a rename, active, mesh, sprite, script path and text, visual script path, follow target, main camera, state
   count, nav mesh, objects and components added and removed), that it runs at most 5 times in a second of 60 frames,
   and that an unannounced rename is picked up within 16 frames. Its cost on the island is printed by the test. The
   Hierarchy already rebuilds its rows only when the scene's structure changes; the Inspector draws only the selection;
   neither was changed.
2. **The colour pass's hidden pixels: measured, not kept.** The colour pass is about 100 of the 150 ms of a High frame
   on llvmpipe (view 74; the next largest are the post chain and the full-size distance pass of the contact shadows,
   9 to 13 ms). Drawing the instanced groups nearest first (so the near trees come before the ground behind them) gave no
   gain on llvmpipe (two interleaved runs each: colour 100-107 ms before, 106-109 after), so it was taken out again. A
   depth-only pre-pass was not built: with no gain from fewer hidden pixels here, it would only add its own pass on this
   machine, and what either does on a graphics card (where early depth rejection is much stronger) cannot be measured
   here. Also learned: the bench's llvmpipe pictures are not the same byte for byte from run to run (two runs of the same
   build: 0.6 % of the island's pixels differ, up to 35 levels; 7 to 8 % with the sea), so "the same picture bit for bit"
   can only be checked by the renderer's own tests, which compare within their tolerances. (The final build against the
first: no_trees the same byte for byte, the others 1.4 to 8.6 % of pixels differing, the same spread as two runs of
one build.)
3. **The froxel fog keeps its cells.** `VolumetricFog::Apply` hashes every value its two compute programs read (camera,
   fog, sun, lights, cascade and local matrices, the atmosphere's values) and the handles of the pictures they sample. When
   the hash equals last frame's and the shadow cache kept every shadow view (`VolumetricFogInput::shadowsKept`: no cascade
   and no local tile drawn again this frame), the scatter and integrate passes and the atlas draw are skipped and the
   atlas from last frame is applied. With ray-traced GI probes or the clouds' shadow (both change on their own) the cells
   are made every frame as before. A still camera in the editor therefore runs no froxel passes: about 10 ms less of
   "post" on llvmpipe (40-54 to 29-33 ms on island + fog), and the fog's cost over the plain island went from about 32 to
   about 13 ms (medians). `test_okay_renderer_gl` (volumetric fog step) checks that a still frame keeps the cells, a moved
   camera makes them again, and that the kept atlas equals the one made again for the same view byte for byte. On by
   default; no switch (rule 17).
4. **What else the profile shows** (High, llvmpipe, per view): the water surface (view 82) about 20 ms, and the post
   chain about 50 ms more with the sea (its reflections and smoothing read more); the full-size distance pass for the
   contact shadows 9 to 13 ms; the half-size distance pass for the post chain 2.5 to 3.4 ms. The distance pass is already
   drawn once and shared by the contact shadows, the water and the fog. Not changed.

**Not done (round 2):** a depth-only pre-pass and the nearest-first order on a real graphics card (they may well help
there; unmeasured); the sea's surface and its post-chain cost; making the half-size distance picture from the full-size
one instead of drawing it again (its pixels would differ slightly: AO and depth of field read it); presenting without the
read-back on Windows (`OKAY_RENDERER_DIRECT=1`, still a trial), which on a real graphics card may matter more than any of
the above.

### Round 3 (branch `claude/editor-speed-3`, 2026-12-09)

Same scene, machine and way of measuring as round 2 (old and new builds run in turns in one sitting, five runs each,
`bench_okr_frame --backend gl --profile --size 536x236 --quality 2`, both reading the same shader files through
`OKAY_SHADER_DIR`; median and range). **Nothing here was run on Windows or on a graphics card.**

| Change | Scene | Device draws | llvmpipe frame ms before (main) | after | Kept |
|---|---|---|---|---|---|
| 1 + 2 together | no trees | 39 / 36 | 65.5 (59.9-68.0) | 61.7 (57.8-67.1) | yes |
| 1 + 2 together | island | 69 / 63 | 154.2 (153.4-161.1) | 143.7 (137.5-145.4) | yes |
| 1 + 2 together | island + fog | 83 / 77 | 165.3 (153.9-170.0) | 155.6 (151.0-161.9) | yes |
| 1 + 2 together | island + sea | 76 / 70 | 204.2 (192.7-208.9) | 163.7 (159.3-172.4) | yes |
| 1 + 2 together | island + sea + fog | 90 / 84 | 196.2 (187.0-201.4) | 172.8 (169.4-185.3) | yes |
| 1 alone (four runs) | island + sea | 76 / 76 | 193.8 (188.9-198.3) | 172.6 (170.5-182.7) | yes |
| 2 alone (four runs, over 1) | island | 69 / 63 | 156.1 (151.8-160.3) | 146.4 (141.0-154.1) | yes |
| 2 alone (four runs, over 1) | island + sea + fog | 90 / 84 | 188.0 (183.5-193.2) | 172.5 (171.4-177.4) | yes |
| 3. Water's reflection march without a matrix product per step | island + sea | - | - | no change measured | no |
| 4. The half-size distances made from the full-size ones | island + sea | - | - | at most 2 to 5 ms (upper bound) | not built |

1. **Where the sea's cost really was.** Its surface program is not it: the same bench with the water's whole reflection
   march taken out, and with the water drawn plain red, gave the same frame times. Taking the frame copy for the
   see-through items away (a diagnostic build) gave back about 35 ms. The copy reads the colour pass's picture, so on a
   device that draws a view while the next ones are being sent (Mesa's llvmpipe) the CPU waits there for the whole colour
   pass; the motion, surface and reflection-weight passes and the half-size distances, which only draw the opaque meshes
   and read nothing the colour pass writes, came after that wait. They now have the views just after the colour pass,
   before the copy (views 75 to 78; the copy, water and post chain moved up by three: okay_renderer "Views" in
   `SceneRenderer.cpp`); the same work in the same order for every picture they make. Without the sea nothing changes
   (SSR, their first reader, already came after them).
2. **A still camera keeps the full-size distance picture.** `SceneRenderer::OpaqueDistanceKey` hashes the camera, the
   size and every opaque item the contact shadows' distance pass draws (object, model matrix, mesh, its device copy and
   that copy's last change, the mesh's sample hash), as the shadow cache's `ShadowViewKey` does. When it equals last
   frame's, view 68 keeps last frame's picture (no clear, no draws; ray tracing's resolve in the same view still runs),
   and `Stats::distanceKept` says so (the bench prints "[distances kept]"). A skinned or Character mesh, a mesh not on the
   device yet (streaming) or drawn from the CPU gives no key (drawn every frame); any other draw into that picture (the
   water's or the fog's own pass, a probe capture, a new size) forgets it. The contact shadows, their smoothing and
   everything after still run every frame (they change with each frame's noise). `test_okay_renderer_gl` (contact shadows
   step): a still frame keeps it, a moved cube and a moved camera draw it again, and the contact shadows' checks pass with
   it on. Noop (no drawing): the renderer's CPU time moved by 0.1 to 0.3 ms, inside the noise; the key costs a little on a
   moving camera, where it never matches. With the Scene and the Game view both open, the two cameras share the picture,
   so it is drawn every frame as before.
3. **Measured, not kept:** the water's screen-space reflection march works out each step's place on the copy with a
   matrix product; the place is linear along the ray, so one product before the loop would do. Taking the whole march out
   changed nothing measurable on llvmpipe, so the smaller change was taken out again. On a graphics card it may matter
   (unmeasured).
4. **Not built:** making the half-size distances from the full-size ones. Leaving the half-size pass out entirely (a
   diagnostic, wrong pictures) saved at most 2 to 5 ms after change 1, less than the noise with the sea, and a copy would
   cost part of that and change the pixels AO and depth of field read.

Pictures: the bench's pictures of main and of this branch differ as much as two runs of one build do (island 0.7 %,
island + sea 12 to 13 % of pixels, at most 46 levels; no trees the same byte for byte), the same spread round 2 found.

**Not done (round 3):** the colour pass itself (about 100 ms of the island's frame here); the frame copy's wait for it
(needed by the see-through items); keeping the distances with two editor views open (one picture per view slot would do
it, at the memory of one more full-size picture each); the post chain's own cost; everything on a graphics card.

### Round 4: what each added object and light costs (branch `claude/editor-speed`, 2026-12-11)

The owner: "with every 3d object or light i add the fps drops". `bench_okr_frame --scaling` (tests/bench_okr_frame.cpp)
draws a ground, a sun and 1, 100, 1,000 and 5,000 cubes made as the editor's Add Cube makes them (each its own
`Mesh::Cube`), then 100 cubes with 1, 8, 32 and 128 point and spot lights made as Add Light makes them (shadows on);
`--cubes N --lights M` runs one. **Nothing here was run on Windows or on a graphics card.**

The renderer's CPU work per frame on the Noop device (bgfx accepts every call and draws nothing): instructions per
steady frame by callgrind (deterministic: frames 3 to 5 minus frames 3 to 2, `RenderScene` only), and the median frame
time of three runs of main and of this branch taken in turns (this shared machine's times move by 20 % and more).

| Scene | main: instructions per frame | branch | change | main: ms (Noop) | branch ms |
|---|---|---|---|---|---|
| 1 cube | 3.93 M | 3.89 M | -1 % | 0.42 | 0.51 (60-frame runs: 0.43-0.50 against 0.35-0.45; noise) |
| 100 cubes | 7.30 M | 5.55 M | -24 % | 0.82 | 0.73 |
| 1,000 cubes | 38.3 M | 21.1 M | -45 % | 4.91 | 2.34 |
| 5,000 cubes | 177.0 M | 91.1 M | -49 % | 25.2 | 14.1 |
| 100 cubes, 1 light | 8.29 M | 5.67 M | -32 % | 0.90 | 0.65 |
| 100 cubes, 8 lights | 11.7 M | 6.03 M | -49 % | 1.04 | 0.65 |
| 100 cubes, 32 lights | 17.5 M | 6.53 M | -63 % | 2.11 | 0.70 |
| 100 cubes, 128 lights | 20.5 M | 6.63 M | -68 % | 1.75 | 0.71 |

With the lights, main's CPU work grew by about 0.1 M instructions for every light (every shadow tile walked the scene);
the branch's by about 0.008 M. On llvmpipe (Mesa's software OpenGL, where the "GPU" is the CPU) the pixels cost far more
than the submission: 100 cubes with 8 lights took 160 to 390 ms a frame here, most of it the colour pass's lighting
and shadows (change 2 below) and, with ray tracing on (the editor's default), the traced shadows.

What was found and changed:

1. **The renderer's CPU work per object** (callgrind on Noop, 5,000 cubes): a third of it was `dynamic_cast` inside
   `GameObject::GetComponent` (every object asked for its SkinnedMesh, Character, Decal ... in every pass, a cast per
   component on each miss), and a quarter the shadow cache's keys: `ShadowViewKey` and `DrawCasters` walked the whole
   scene once per sun cascade and per lamp tile (up to 64), each time asking every object for its components and working
   out its matrix and bounding sphere again. Now the components the renderers and the Scene view's gizmos ask every
   object for are `final` (a lookup is a type compare; `GameObject.hpp` lists them; none has a subclass, Light keeps one
   in a test so it is not), the frame's casters are gathered once (`SceneRenderer::GatherCasters`: mesh, material,
   matrix, sphere, skinned, see-through) and every cascade's and tile's key and draws test only those with the same tests,
   and the passes over the visible items read each item's Decal and skinned facts once a frame (`ItemFacts`) and find an
   instanced group by a hash (it was a `std::map` per item per pass). callgrind, `--cubes 5000`, 5 frames (102 M of them
   building shaders): 980 M to 547 M instructions.
2. **Each shadowed light's cost per pixel.** The soft shadows by distance (sun and lamps) made 17 taps x 7 compares (119)
   for every pixel a shadowed light reaches, then 32 more where a blocker was found. The ladder's six depths are nearer
   the light than the receiver's, so a tap that is not blocked at the receiver is not blocked at any of them and adds 0:
   its six compares are now made only for a blocked tap. A lit pixel makes 17 compares instead of 119; the result is the
   same (byte-identical frames against main's lit.okayshader for cubes 1000, lights 8 and lights 32, default and
   `--quality 2`, through `OKAY_SHADER_DIR`). Time on llvmpipe, 100 cubes and 8 lights at 640 x 360, old and new lit run
   in turns in a quiet hour: colour pass 152 to 113 ms (default) and 249 to 140 ms (`--quality 2`). Later runs on the busy
   machine moved by a factor of two between rounds for both builds, so they show nothing either way.

Tests: `okay_renderer` has a step that counts the shadow work (only the casters are tested per view: 101 listed for 100
cubes, 64 lamps and 64 empty objects; tests at most casters x 2 x views) and times 200 against 2,000 cubes and one
against 64 shadowed lamps (optimised builds only, generous bounds: 30 and 3 times); `okay_renderer`, `okay_renderer_gl`,
`okr_shaders`, `okr_shaders_gl` and `okr_shaders_bgfx` pass.

**Not done (round 4):** the remaining per-object work is spread thin (the visible list's boxes and material keys, the
shadow plan's scene bounds, the draw order's sort, the mesh lookups per pass); the editor's own per-object work (the
Scene view's gizmo loop asks each object for about 25 components; most are now `final`, Light is not) was read, not
measured: no editor was built; ray tracing's cost per object (the editor's default "every feature on" traces the
sun's shadows) and the lit pass's cost for lights that overlap (each pixel loops over every light of its cluster) are
unchanged; everything on a graphics card.

## LOD and geometry streaming: the gaps closed (branch `local/okayrenderer-lod`, 2026-12-09)

Both were built already; this round looked for what was missing against the plan ("Next", item 2) and the old row in
"What is still not done", and finished that. Nothing new was made beside the existing parts: the LOD Group component and
`Render/Visibility` choose the level, `SceneRenderer`'s mesh cache streams.

**What existed.** LOD Groups with levels from our simplifier, chosen per camera by distance or by size on screen with
hysteresis (`visibility::Build`, shared by every renderer); shadows one level coarser (`ShadowLodBias`); levels made at
import; instanced draws grouped per mesh, so per level; the mesh upload cap, coarse levels drawn while a full mesh
waits, the memory budget dropping the least recently drawn first, and the prefetch of loaded cells (stage 6 piece 1).

**What was missing, and is done now.**

1. **Imported LOD Groups are chosen by their size on screen** (`ImportModelScene` sets `useScreenSize`, no cull size).
   They were chosen by a distance measured on the unscaled mesh, so a rock placed ten times bigger switched to its
   coarse mesh at the same distance as the small one. By screen size the bigger one keeps its detail ten times as far,
   and a zoomed or larger view keeps more. Hand-made groups keep what their author chose.
2. **A quality setting: "Detail of far objects"** (`RendererSwitch::ObjectDetail`, key `object_detail`, in the Graphics
   features window under "Speed and memory", part of the quality level). Low / Medium / High / Ultra keep every LOD
   level 0.5 / 0.75 / 1 / 2 times as far (`DisplaySettings::LodBiasOf` -> `visibility::LodBias()`, which `ChooseLod`
   passes to `SelectLod` for screen-size groups and divides the distance by for distance groups). High is the groups'
   own switch points, so nothing changes until someone picks another level. It is the shared rule: the old renderers
   follow it too.
3. **An object whose level changes while the upload cap is spent keeps drawing.** `MeshForStreamed` only looked at
   coarser levels, so an object going from its full mesh to a coarser level that was not on the device yet vanished for
   the frames that level waited. It now first takes a level that is on the device already, the nearest to the one
   wanted, finer ones included (`ResidentMesh`), and only then uploads a coarser one, coarsest first.
4. **A loaded cell's meshes are kept while the cell lives.** The prefetch uploaded them, but a mesh not looked up for
   300 frames is forgotten, so a cell loaded behind the camera uploaded again when it was finally seen. `StreamMeshes`
   now keeps every loaded cell's root (`m_cellRoots`) and refreshes its meshes' age every 100 frames; only the budget
   drops them (least recently drawn first), and an unloaded cell's meshes age out like any deleted object's.
5. **A shadow drawn while a caster's mesh waited is not kept.** The shadow cache's key did not know whether a caster
   was really drawn: a cascade (or lamp face) drawn in a frame in which a caster's mesh still waited for the cap was
   kept, and that object's shadow stayed missing until something moved. Such a view's key is now cleared, so it is
   drawn again next frame. Found by the new picture test (5,793 of 129,600 pixels wrong before).
6. **The sizes can be set at start**, as the pictures' can: `OKAY_MESH_STREAM_UPLOAD_MB` (the cap per frame, 32) and
   `OKAY_MESH_STREAM_MB` (the budget, 512), read by the shared `okr::EnvMegabytes`.

**What is drawn while a mesh waits for the cap.** An object with an LOD Group: the level it has on the device (the one
it drew last frame, or its coarsest, which goes up first). An object with no LOD Group: nothing until its mesh arrives
(the first new mesh of a frame always goes, so every object arrives; with the default 32 MB cap a frame takes many
meshes). Its shadow appears in the same frame as the object. Nothing that was drawn stops being drawn.

**Checked.** `okay_renderer` (Noop): 24 balls with screen-size groups in a near and a far row draw with levels 0 and 3
in 2 instanced draws of 12 copies each; the detail setting moves the near row to level 1 at Low and the far row to
level 2 at Ultra; a ball's level 0 is left at 12.1 units and comes back at 9.8, and a camera trembling 2 % between
them changes the level 0 times in 40 frames (40 times with hysteresis 0); a level change with the cap spent still
draws the object (before: 1 of 2 items drawn); a loaded cell unseen for 700 frames draws with 0 uploads (before: 6),
and its meshes are gone 700 frames after it is unloaded; the switches step checks that the renderer follows the
setting (bias 2 at Ultra, 1 at High, 0.5 at Low). `okay_renderer_gl` (OpenGL on llvmpipe): a bumpy rock far away drawn
with level 3 (216 of 2,160 triangles) against its full mesh: mean difference 0.058, 29 of 172,800 pixels off by more
than 40 (its outline and its shadow's edge; the same level up close: 1.88 and 1,187 pixels, so the choice matters);
60 new meshes under a cap of two a frame: with balls only, settled after 30 frames, 0 pixels that reached their final
colour changed again and the count of unfinished pixels never rose; with 12 of them rocks with LOD Groups, 27 frames,
32 such pixels (rock outlines and shadow edges as the levels refine), never a rise; the settled picture equals one
drawn afresh without the shadow cache (0.000). `import_settings_real`: an imported grid's group is by screen size with
falling thresholds. `display_settings`: the switch's key, values and levels. The nine bench scenes have no LOD Group
and stay close (`check_backend.py --expect OpenGL`: 9 compared, 0 different).

**Not done, honestly.** Levels are whole meshes: there is no finer-grained streaming of one mesh. The picture limits
leave room for Direct3D 11 on WARP but were only measured on OpenGL; Direct3D, Vulkan and Metal are unverified. Speed was
not measured (owner: features first). The per-camera level and the cross-fade, listed here before, are done: next section.

## LOD: a level per camera, the cross-fade, one settings table (branch `local/okayrenderer-lod2`, 2026-12-09)

Built on the section above; nothing new beside what existed (`Render/Visibility`, the LOD Group component, lit, the
`DisplaySettings` switches).

**1. Each camera keeps its own remembered level.** The level an LOD Group remembered (the hysteresis) was one number
on the component, so two cameras on one scene took turns overwriting it: a camera trembling at a switch distance was
judged from the other camera's level and flipped every frame. `visibility::Build` now takes a view id
(`visibility::ViewId`) and `LODGroup::viewLevels` keeps one memory per id (at most 8, the least recently used is
dropped). The hosts say which camera draws: `visibility::RenderViewId()`, set with `ViewIdScope` the way
`RenderViewFovY` is set. Who passes what:

| Caller | View id |
|---|---|
| The five renderers (`SceneRenderer`, `GLRenderer`, `D3D11Renderer`, `D3D12Renderer`, the software renderer) | `RenderViewId()`, whatever the host set (0, `kViewMain`, when it set none) |
| `SceneRenderer` while it bakes a reflection or light probe (six pictures from one place) | `kViewCapture` (no cross-fade) |
| The editor: `Render3DTexture` and the camera-stack path | `kViewEditor` + the view's slot (Scene view 0, Game view 1, camera preview 2, animation preview 3) |
| `CompositeCameraStack` (the player's and the editor's camera stacks, split screen) | `kViewStack` + 16 x the host's id + the camera's place in the stack |
| The player's single camera, the bench, the tests | `kViewMain` |

Shadow views do not choose levels of their own: they take the camera's level one step coarser (`ShadowLodBias`), so
they follow their camera's memory. `LODGroup::activeLevel` is still the last camera's choice (the editor's "Active
level" line); `ActiveLevelFor(view)` gives one camera's. `lodState` is gone (`ForgetLevels()` clears the memories).

**2. A change of level is cross-faded** ("Smooth detail changes", `RendererSwitch::LodCrossFade`, key
`lod_cross_fade`, on at every level and as shipped; `OKAY_LOD_CROSS_FADE=0` for comparisons). When a camera's level
changes, `visibility::Build` keeps the old level for 8 frames (`visibility::LodFadeFrames`): the new level's item has
`Item::fade` = step / 9, the old one is in `Frame::leaving` with `-fade`. OkayRenderer's colour pass draws both with
lit (`u_lodFade`): each pixel has a fixed dither value (a 4 x 4 ordered dither, Bayer 1973, `visibility::LodDither`),
the new level draws the pixels whose value is below the fade and the old level the others. Every pixel is drawn by
exactly one of the two, opaque: no blending, so depth is written as always and nothing sorts differently.

- *Everything else sees one mesh.* Only the colour pass reads `Frame::leaving`. The shadow passes, the motion and
  depth pictures, the occlusion test and the ray tracing read `Frame::items` and so draw the new level whole from the
  first frame: a shadow never has holes, and motion vectors (the two levels share one model matrix) stay right.
- *What does not fade.* A forced level, an object the camera did not draw last frame (first sight, or back in view:
  it takes its level at once), a see-through or refracting material, a custom surface's own program, skinned meshes
  (they have no LOD), a probe's capture. A fading object is left out of instancing and static batches for those
  frames (its two draws carry their own fade value).
- *The older renderers* (OpenGL, Direct3D, software) ignore the fade and switch in one frame, as before.
- *The pattern does not move from frame to frame* (the decision for TAA). A pattern that changes every frame would
  flicker for the 8 frames without TAA, and with TAA it would feed the history a new noise each frame. With the fixed
  pattern a pixel changes owner exactly once in the fade (the threshold only rises), and under TAA's sub-pixel jitter
  the two levels, whose colours are close, simply mix in the history. Measured below: 16 frames after a fade under TAA
  the picture is 0.026 from the one a hard switch gives, 0 pixels off by more than 40.
- *lit.okayshader* carries two marked blocks ("LOD cross-fade: begin / end"): the uniform just above `fragment {`, and
  nine lines at the top of the fragment stage that discard the other level's pixels. The uniform is zero outside the
  two draws of a fading object (set to zero with the frame's uniforms, and again after those draws).

**3. An object with no LOD Group under a spent upload cap: the choice.** It is not drawn until its own mesh is on the
device. The other choices were worse: a stand-in shape (a box, another mesh) is a wrong object that pops into the
right one; holding the frame until every mesh is up is a stall, which the cap exists to prevent. So the cap stays, the
first new mesh of every frame always goes (everything arrives, a frame takes many meshes at the default 32 MB), and
the object appears a few frames late, complete, and never goes away again. The shadow passes and the colour pass ask
one mesh cache with one cap, the shadow passes first, so an object and its shadow appear in the same frame (tested
now per object: next paragraph). To have no delay at all: an LOD Group (imports of 2,000 triangles or more get one),
a streamed cell (its meshes are uploaded ahead), or a larger cap (`OKAY_MESH_STREAM_UPLOAD_MB`).

**4. Mesh memory is a setting** ("Mesh memory", `RendererSwitch::MeshMemory`, key `mesh_memory`: 256 MB / 512 MB /
1 GB / 2 GB, the texture memory's sizes and levels; `SceneRenderer::MeshBudgetBytes`; `OKAY_MESH_STREAM_MB` still sets
an exact size). The editor's Graphics features window and the game's Settings screen now draw every switch from one
table (`DisplaySettings::SwitchRow`): docs/engine/display_settings.md.

**5. `SceneRenderer::RestartHistory`.** Forgets every view's history (TAA, ambient occlusion, contact shadows, the
ray tracing's denoise, the ray-traced probes' light, the adapted exposure) and starts the frame-by-frame sequences
again (the TAA jitter cycle, the noise's turns: `SequenceFrame()`, the frames since the start or the last restart;
`m_frame` itself now only ages the caches). For a cut to another scene or camera, and for tests. Found through the
`okay_renderer_gl` step "ray tracing, round 3: a mesh of many triangles skinned for the rays on the GPU": its three
frames (two on the GPU path, one on the CPU path) were drawn at whatever the renderer's frame count was, so the
trace's noise turn and the jitter place differed with the number of frames earlier steps had drawn (with
`OKAY_TEST_SHOTS` they draw more). With 0 to 7 other frames drawn before the step, the channels off by more than 24
between the GPU and CPU paths were 15, 69, 36, 81, 96, 99, 117, 105 against 75, 69, 51, 66, 24, 42, 72, 69 between two
GPU frames: one of the eight over the limit (twice the noise + 40), the limit itself was fine. Restarting only the
sequences made all eight the same; forgetting only the histories did not (30 to 96 against 27 to 75), so the cause
was the frame number, not a history. The step now calls `RestartHistory` first: 78 against 90 in all eight runs; the
test keeps three of them (0, 3 and 6 frames before) and checks that they agree.

**Checked.** `visibility_lod`: two cameras on one group, the trembling one changes level 0 times in 40 frames with
its own memory (39 with one shared id, how it was); the fade's 8 steps, the leaving item, one view's fade not seen by
another, no fade for a see-through object, a forced level, a capture, a first sight or with the switch off; the dither
has 16 different values in every 4 x 4 block. `okay_renderer` (Noop): the same two-camera count through the renderer
with `ViewIdScope` (0 against 39); a level change draws both levels for 8 frames (two colour draws for the one item),
then one; the renderer follows the two new switches. `okay_renderer_gl` (OpenGL on llvmpipe), a rock close up going
from its full mesh to level 3 with the camera still: without anti-aliasing the pictures of the two levels are 1.869
apart (1,123 pixels by more than 40); frames 1, 4, 8 of the fade are 0.371, 0.900, 1.654 from the old level's picture
and 1.549, 1.002, 0.223 from the new one's; 0 pixels are unlike both (no holes); afterwards 0.000 from a hard switch.
With TAA: 0.152, 0.364, 0.991 and 1.661, 1.380, 0.635; at most 252 pixels unlike both (the history's mix at the
outline; the limit is half the pixels in which the two levels differ, plus 40); afterwards 0.026, 0 pixels. With the
leaving level's side of the dither broken on purpose (both levels drawing the same pixels; lit edited through
`OKAY_SHADER_DIR`, not committed) the same step fails: 28,784 pixels unlike both levels without anti-aliasing, 32,558 with TAA. The streaming step now watches each ball
with no LOD Group and its shadow: 33 of 60 balls (22 of 48 with rocks) have a shadow pixel the camera sees; ball and
shadow settle in different frames: 0. `ui_input_guard`, `display_settings`: the settings table (see
display_settings.md).

**Not done, honestly.** The fade's length is in frames (8), not seconds: at 30 frames a second it lasts twice as long
as at 60. Only OkayRenderer draws the fade. A fading object is two draws and leaves its instanced group for 8 frames;
many objects changing level in one frame (a fast camera) cost that many extra draws for those frames; not measured.
The dither shows as a fine dot pattern for those frames without anti-aliasing (it is what replaces the pop). Under
MSAA the discard is per pixel, not per sample. The level memory is per view id, and the ids come from the host: a host
that draws two cameras without setting `RenderViewId` (none here does) shares one memory as before. The editor's
"Active level" line shows the last camera's level, not a chosen view's. Direct3D, Vulkan and Metal are unverified
(the dither reads `fragcoord`, whose rows run the other way there: the pattern is mirrored, still complementary).

## Next: the plan after stage 3 (item 6)

In this order, each behind a switch that is off until it matches the pictures, then on by default:

1. **GPU frustum culling and occlusion culling.** Today culling is on the CPU (`visibility::Frame`, a bounding-sphere test
   per object). Step 1: keep the CPU frustum test but cull per instance inside an instanced run (cheap, no GPU work).
   Step 2: a hierarchical depth buffer (the previous frame's depth, mip chain of maxima, built with a compute or a
   full-screen pass) and a test per object's bounding box against it; first on the CPU from a small read-back (one frame
   late, no stall), later as a compute pass writing an indirect draw list (`bgfx::dispatch`, indirect buffers) where the
   backend has compute. Written from the hierarchical-Z papers (Greene, Kass, Miller 1993) and the API documentation.
2. **LOD** (built: stage 4 part 4 slice 1, stage 5 piece 5 and "LOD and geometry streaming: the gaps closed" above). The
   levels are the LOD Group component's (the import makes 100 / 50 / 25 / 10 % meshes with our own edge-collapse
   simplifier, from Garland and Heckbert 1997), chosen per object by its screen size with hysteresis; shadows use one
   step coarser. Instancing groups per level. There is no separate `MeshLOD` list: the LOD Group already was that list.
   Each camera keeps its own level and a change is cross-faded ("LOD: a level per camera, the cross-fade").
3. **A render graph.** Passes declare what they read and write (shadow atlas, colour, depth, post pictures); the graph
   orders them, gives each its view id, reuses targets whose lifetimes do not overlap, and skips passes nobody reads. This
   replaces today's fixed view numbers (0-3, 4-67, 68-70, 71, 72-76, 77-79, 80, 81+) and makes per-pass timing and new passes cheap to add.
4. **Screen-space reflections** (a first version is built: stage 4 part 6, off by default). From the linear depth and a normal / roughness picture written by the colour pass (a
   second render target): a ray march in screen space with a hierarchical depth step, fading at the screen edges and with
   roughness, mixed with the sky reflection the material already has. Off on the software renderer.
5. **Better ambient occlusion** (built: "Ambient occlusion by horizons" above). Replace the current 8-tap AO with a horizon-based estimate (several directions, a few
   steps each, from the depth and normal pictures), a bilateral blur that respects depth edges, and a temporal pass when
   there is a velocity picture. Pictures compared against the current AO in the bench `post` scene before it becomes the
   default.
6. **Volumetric fog** (built: "Volumetric fog and light shafts" above). A froxel grid (view-aligned 3D picture, e.g. 160 x 90 x 64) filled with density and the lights'
   in-scattering (with the sun's cascades for shadowed shafts), integrated front to back, then sampled by the colour pass;
   needs compute and 3D textures (bgfx has both on Direct3D 11 / Vulkan / Metal / GL 4.3); the current height fog stays where
   they are missing.

## Default look against Unity's default 3D scene (2026-12-15)

The owner's report: a Meshy character (FBX, one Phong material with base colour, normal, roughness and metallic pictures)
looked "so bad" next to Unity, with no visible shadow and flat light. Audit of what a new scene does by default, ours
against Unity's documented defaults, and what changed:

| Part | Unity's default 3D scene | Ours before | Ours now |
|---|---|---|---|
| Sun shadows | One directional light, soft shadows on | Sun casts soft shadows (PCSS, cascades or traced); every MeshRenderer casts and receives by default; ground receives. The editor picks a quality level per PC at start, and **Low turns shadows off** | Same; the shadow is seen on the ground under the cube, sphere and character (test `DefaultLook`: the shadowed ground below 0.75 of open ground; measured 59-61% with cascades, 42-43% traced). Low still turns them off |
| Ambient | From the skybox, linear | New Scene used a colour-gradient sky with hemisphere ambient; with the procedural sky, ambient was in gamma units and the sky's HDR reflections outweighed it, so shaded sides read blue and chrome-like | New Scene uses the procedural sky and the new **Environment** ambient: irradiance from the sky cube, linear, at strength 0.3 (`ApplyDefaultSceneLighting`, `LightingPresets.hpp`; editor's New Scene calls it). At strength 1 the sky outshone the sun and cascade shadows almost vanished (88% of open ground; 0.5 gave 73%, 0.3 gives 59%, 0.2 gives 48%) |
| Tone mapping and exposure | Tonemapping off in the built-in pipeline, Neutral/ACES in URP volumes; exposure 1 | ACES, exposure 1 | Unchanged |
| Colour space | Linear, sRGB textures | Linear pipeline, sRGB colour pictures, linear data pictures | Unchanged |
| Anti-aliasing | MSAA in URP's asset | Temporal AA by quality level; FXAA off | Unchanged |
| Normal maps | Green leans toward the picture's top (OpenGL style) | Turned round on usual faces: bumps lit from the wrong side | Fixed (`lit.okayshader`; test `NormalMapGreen`) |
| Roughness / metallic pictures | Metallic map with smoothness in alpha | Only a packed glTF-style map; separate FBX pictures dropped, so a Phong material got one flat roughness | Separate roughness/glossiness and metal pictures packed into one `_metalrough.png` at import (`ModelImport.cpp`); test `RoughnessGrid` checks highlights narrow with low roughness |

Frame cost on Mesa llvmpipe (640 x 400, 4 samples, the `DefaultLook` scene): traced about 890 ms (38 draws, 124 views), cascades
about 480 ms (35 draws, 126 views). No measurement was taken before the change; the Environment ambient adds one cube
sample per pixel. Not seen on a real GPU or on Windows yet.

Left: an FBX Phong material with no pictures keeps specular 0 from its shininess; Environment has no intensity field of its
own (it reuses the sky tint), and its scale is not physical (0.3 is tuned by the shadow it leaves); the traced path takes its ambient
from the traced light probes and ignores the ambient mode; the software renderer treats Environment as Sky and ignores the packed map; the Low quality
level has no shadows, which may be what the owner saw.

## What is still not done

| Item | Old path that has it | State |
|---|---|---|
| Presenting without a CPU read-back in the editor and player | GL (shared context), D3D11 (shared texture) | **partly.** Window swap chains work (bench, Linux / GL). The Direct3D 11 painter path is written and MinGW-compiled but a **trial behind `OKAY_RENDERER_DIRECT=1`, never run**. On Linux the editor and player still read back (EGL vs GLX, above) |
| Direct3D 11 / 12, Vulkan, Metal | - | Direct3D 11: passes on WARP in CI. Direct3D 12: first WARP run failed 13 of 567 pixel checks and 6 of 9 bench pictures (shadow atlas tiles never cleared; a fix is written, not yet run: "Direct3D 12 on WARP"). Vulkan, Metal: compiled or written only, never run |
| Speed | - | on Mesa llvmpipe (a CPU rasterizer): against the stored baseline at least the old GL renderer on 7 of 9 scenes, in a paired run on 3 of 9 (the machine's noise is larger than the difference; table below). Parity not shown; not measured on a GPU. Stage 4 part 2 made the shadow filter one hardware compare per tap (1.1-1.3x fps on the shadowed scenes here); part 3 (depth without stencil, one clear per shadow atlas, animated meshes): on par or ahead on 6 of 9 scenes in paired runs, behind on water (about 20 %), particles (about 10 %), sky_fog (about 7 %) |
| Known, for later: clustered lighting's speed | - | on by default (owner, 2026-12-06: features first, speed after). On llvmpipe, paired bench runs (load 7-10, noisy): simple about 15 against 19 fps, shadows about 9 against 12.5 fps (the cluster pass costs about 20 % here: 3,456 invocations on the CPU); many_lights 10.5 against 16 fps while shading all 65 lights instead of 16. `OKAY_RENDERER_CLUSTERS=0` gives the fixed list to compare. Not measured on a GPU (stage 6, piece 2) |
| Known, for later: ray tracing's speed | - | on by default (owner: features first, speed after). On llvmpipe: 31.9 against 42.3 ms at 160 x 120 (no cascades to draw), about 200-270 against 70-95 ms at 960 x 540 (rays per pixel in a fragment program); the bench scenes 0.5-1.2x the fps (the trace passes draw every item one by one, no instancing yet). `OKAY_RAYTRACING=0` gives the shadow maps. Not measured on a GPU ("Ray tracing") |
| Known, for later: GPU shadow caster culling's speed | - | on by default (owner, 2026-12-06: features first, speed after; rule 17). On llvmpipe the pebble scene was 73.4 ms on the GPU path against 62.4 ms on the CPU path (the "GPU" is the CPU there); not measured on a GPU (stage 5, piece 4) |
| One shared corner expansion | - | `ExpandMesh` is a fourth copy of the renderers' mesh-to-corners loop (its uv and tangent rules now match theirs, with a test); it switches to `expanded::ExpandCorners` (`ExpandedVerts.hpp`) once `claude2/dedup-script-render` is merged |
| Geometry streaming through the renderer (mesh upload cap, prefetch of loaded cells, memory budget) | - | **done** (stage 6 piece 1; "LOD and geometry streaming: the gaps closed"; the budget is the "Mesh memory" setting). By design an object with no LOD Group is not drawn until its mesh arrives (a few frames late under a spent cap, with its shadow, never flickering: "LOD: a level per camera", item 3). Left: a mesh outside a loaded cell is still forgotten after 300 frames unseen |
| BC6H / BC7 decoded on the CPU (software renderer, decode fallback) | - | waits on the owner's approval of the BPTC tables (rule 19a); GPUs that sample them draw them |
| Unused RHI SPIR-V pass code (`SpirvStage.cpp`, SurfaceShader's SPIR-V part) | - | to delete once this branch no longer changes `ParticlePass` (it still does) |

## Read-back streams: the editor's views without waiting for the GPU (2026-12-15)

The owner's report: 59 FPS while editing and 44 FPS in Play with one animated character. The engine's own update took
about 0.2 ms and the panels 2-5 ms; the rest was the 3D views. Each view drew its picture and then read it back to the CPU
(`Device::ReadRenderTarget`): bgfx queues that copy after the frame's draws and runs it in the same frame (Direct3D 11
maps a staging texture, OpenGL reads the texture, Vulkan waits on a fence), so the CPU waited for the GPU to finish
every view, every frame, and ran two bgfx frames per view. A frame a little over 16.7 ms then waits for the next display
refresh (vsync), so frames alternate 16.7 / 33.3 ms: about 44 FPS.

**What changed.** A live view now reads back through a stream (`SceneRenderer::SetReadbackStream`, `OkayRenderer::
SetReadbackStream`; the device's `StreamCopy`, `StreamRead`, `StreamLatest`, `StreamDrop`), as the old Direct3D 11
renderer's `SetReadbackStream` did:

- the frame's picture is copied on the GPU into one of the stream's two read-back buffers after the frame's views
  (nothing waits);
- the CPU copy of that buffer is queued in a later frame, **before** that frame's draws are submitted, in a bgfx frame of
  its own: the API's copy then waits only for work the GPU has had a whole editor frame to finish. One such pass serves
  every view of an editor frame (the first view that finds its own copy waiting queues the copies of all streams);
- the view shows its picture of one frame earlier. The first frame of a stream, a new size, or a stream that did not draw
  while others drew 24 frames (or for a second) waits once for its own picture, so a view never shows an old one.

The editor's Scene view, Game view, Camera Preview and emulated-device views use streams (their slot is the stream's id);
the Animation preview, camera stacks, automation captures and every other caller still wait for their own picture.
Bgfx frames per view: two before (draw, then the read's extra frame), one now plus one read pass per editor frame. The
picture is still uploaded to the view's painter texture each frame (about 8 MB at 1920 x 1080); drawing straight into the
painter's texture with no CPU copy is `OKAY_RENDERER_DIRECT=1` (Windows, Direct3D 11 painter), which stays a trial: it
has never been run.

The Camera Preview inset (a third view while a camera is selected) draws every third editor frame (`perf::PreviewCadence`,
`editor/EditorPerf.hpp`), at once for another camera or size. Besides a whole extra frame, its small size makes the
renderer resize its shared frame pictures twice more per editor frame (see below).

On Windows the platform backend now sets the system timer to 1 ms (`timeBeginPeriod`, from `winmm.dll` at run time) while
it runs: without it every `Sleep` and timed wait rounded up to 15.6 ms (the editor's frame limiter, the idle throttle, the
OpenGL painter's pacing). The OpenGL painter's pacing now uses the display's exact period (16.67 ms, not 16).

**Measured** (Linux, Xvfb, OpenGL on Mesa llvmpipe, a CPU rasterizer; a busy shared machine, load 7 on 4 cores).
`okay_renderer_gl`'s step "read-back streams" (`OKAY_TEST_STREAM_ONLY=1`): each streamed frame returns exactly the frame
before's picture (the unlit box's colour changes every frame), runs 2 bgfx frames (the read pass and the draw) and queues
no read after its draws; two views of different sizes get their own pictures, 3 bgfx frames for the pair (4 before). The
time of a frame did not change there (640 x 360: 18.0 ms waiting, 16.9 ms streamed, within the noise): on a CPU
rasterizer the "GPU" work runs inside the driver calls whichever way, so the wait this removes cannot show. The editor
(`OKAY_PERF_DUMP`, 1600 x 900 window, new project, two runs each, the old way through a temporary switch not kept):
the `Render3D` scope was about 130-145 ms a frame either way while editing and about 200-210 either way in Play with a
rigged character; with the camera selected (the Camera Preview inset) it went from 198 and 227 ms to 157 and 154 ms.
**Not measured on a graphics card or on Windows**, which is where the wait was.

**Not changed, found while measuring:** the renderer's frame pictures (colour, depth, the post chain's and screen
effects' targets) are shared by all views and remade whenever the size changes (`SceneRenderer::EnsureTargets`,
`ScreenEffects`' `EnsureFrameTarget`). Two views of different sizes (Scene and Game view, or the Camera Preview inset)
remake them twice per editor frame. Keeping them per size is a renderer change, left for the renderer's own work.

## Deleting the old backends (stage 3): the finish line

The owner (2026-12-05): "i just want our main renderer no fall back. the fallback should only be there only until our
renderer is fully built". So OkayRenderer never falls back to the old renderers today (only the temporary
`OKAY_RENDERER=legacy` opt-in shows them), and the old renderers and that switch are deleted when **all** of these hold:

1. **Parity on every bench scene:** `okay-render-bench --renderer okayrenderer` against `tests/render_bench/baseline/gl`
   says "close" (or "same") for all nine scenes, with no "does not draw" line, and OkayRenderer's frames per second are at
   least the old GL renderer's on each scene (on this machine's Mesa and on the owner's PC).
2. **Windows Direct3D 11 verified by the owner:** the editor's Scene and Game views and the player on Direct3D 11 on a real
   GPU look right (then `OKAY_RENDERER=d3d12` and `vulkan` are tried); anything wrong is fixed first. Until then this is
   the one item no test here can close.
3. **Stage 3 items done:** presenting without a CPU read-back on Windows (the Direct3D 11 painter path), index buffers and
   instancing, per-pass GPU timing, the shader tool chain (exporter precompile, editor hot reload), and a Windows CI test
   like `rhi_d3d11` (`okay_renderer_gl`'s checks on bgfx's Direct3D 11 with WARP).
4. **One release** with OkayRenderer as the only default and the legacy switch still there (rule 17: delete one release
   after the switch). **Deletion date:** the first release made on or after the owner confirms item 2; the legacy switch,
   `GLRenderer`, `D3D11Renderer`, `D3D12Renderer` and the RHI GPU devices go in the release after that one. The release
   numbers are written here when item 2 is confirmed (not yet: 2026-12-05).

What is deleted then:

- `OKAY_RENDERER=legacy` (`LegacyRequested`) and the hosts' branches for it; `GLRenderer*` (`GLRenderer.cpp`, `GLRendererPasses.cpp`, `GLRendererResources.cpp`, `GLRendererShaders.cpp`,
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
| 2 | The rest of the look: maps, shading modes, custom surfaces, local shadows, area panels, masks, contact shadows, sky, post chain, MSAA, particles, GPU skinning, statistics and GPU timing; benchmark parity with the old GL renderer; on by default | **Done on Linux / OpenGL** (this branch): all nine benchmark scenes close. Windows never run |
| 3 | Present without read-back, instancing and index buffers, per-pass timing, the shader tool chain, no fallback to the old renderers; then the owner's Windows run; fixes; a WARP CI test; one release later delete the old backends (list above) | **Built on Linux / OpenGL** (`claude2/okayrenderer-3`): window present, instancing, timing, tool chain, no fallback. Not done: the Windows run (and the `OKAY_RENDERER_DIRECT=1` trial), speed parity shown, the deletion |
| 5 | GPU-driven rendering: compute and indirect draws, small casters per cascade, Hi-Z occlusion, culling in a compute pass, LOD at import | **Pieces 1-5 done** (compute and indirect draws, tested on OpenGL; small casters out of a cascade; occlusion against an earlier frame's occluders; the sun's casters culled in a compute pass writing the indirect draws); piece 5 (LOD at import) done |
| 4 | 1: the WARP CI job; 2: the shadow compare sampler; 3: speed parity; 4: GPU culling and LOD ("Next" below); 5: compressed, cube and streamed textures; 6: TAA and SSR | **Parts 1-3 built** (section "Stage 4"): the job is written and runnable on a branch, **never run**; the compare sampler is tested on Linux / OpenGL; part 3 fixed three causes (on par or ahead on 6 of 9 scenes here, behind on water, particles, sky_fog). Part 4: plan written, slice 1 (shadow LOD) done here, slices 2-5 done in stage 5; LOD by screen size for imported meshes and the detail setting in "LOD and geometry streaming: the gaps closed". Part 5: BC1-BC7, cube textures, DDS pictures compressed on the device, partial mip residency, tested on Linux / OpenGL; geometry streaming built in stage 6 piece 1. Part 6: TAA as an anti-aliasing mode (not the default) and SSR (off by default), tested on Linux / OpenGL |

## Tests

| Test | What | Where it runs |
|---|---|---|
| `okay_renderer` | names and the request, the order per OS, `CheckCaps`, the shader container (written and read back), the scene programs built for GLSL, SPIR-V and MSL and the vertex layout, the software renderer requested (same picture as `RenderMeshesSS`), a backend the build lacks (refused with the reason, then software), the `OKAY_RENDERER` override and a bad value, the scene path end to end on Noop (items, cascades, casters, draws, no second upload), one device per process, a program without a build for the device's language refused, the C interface on Noop and on software | headless, every platform |
| `okay_renderer_gl` | bgfx's OpenGL on Mesa under Xvfb: the box scene against the software renderer and against the old OpenGL renderer's frame, the unlit colour exact, a red point light, the sun's shadow (on vs off), a picture, a transparent object; stage 2, each against the old OpenGL renderer's frame of the same scene: the procedural sky (mean difference 0.21), the whole post chain in HDR with bloom, grading, vignette, AO, depth of field and edge smoothing (0.11, 22 passes), MSAA x4 (0.00; partly covered edge pixels appear only with samples), particles inside the frame (0.14; the hidden puff stays hidden), spot and point light shadow tiles (0.99; 7 tiles; the floor behind the pillar darker), a rectangle area panel with a light mask on a spot (0.83), toon and gradient (1.41), a custom `.okayshader` surface (its property's colour exact), the frame statistics and the GPU frame timer | Linux with Xvfb (skips otherwise) |
| `okay_renderer_gl` (physically based light) | a smooth white metal's sun highlight brighter and at least 4x smaller than a rough one's; a red metal's highlight red and no diffuse, a non-metal's white; `MeshRenderer::roughness` 1 wins over shininess 256; white furnace (no light, an even grey sky and the same ambient: non-metals and a rough white metal show the grey, the metal thanks to the multiple-scattering compensation); the reflection shows the sky above and the ground below, the cube is not baked again for a still scene and is for a changed sky; light probes colour the ambient as `LightProbeGrid::Ambient` does on the CPU, uploaded only when the grid changes; a mirror ball in a red room reflects the room with a reflection probe and the blue sky without, the probe baked once, again when moved and on `Rebake()` | Linux with Xvfb |
| `okr_shaders` (physically based maths) | `Pbr.hpp`: the shininess mapping, GGX integrates to 1, the split-sum table against a numeric integral of the BRDF, the cube face table and its inverse, cube texel solid angles summing to 4 pi, the data picture's packing (table and probes); `envlight` (two cubes and a picture) and the sky's `CUBE` variant built for every target |
| `okay_renderer` (roughness field) | a glTF with roughness 0 and 1 imports as `MeshRenderer::roughness` 0 and 1; save, load, save gives the same text; an older material stays -1 | headless, every platform |
| `okay_renderer`, `okay_renderer_gl` (LOD and geometry streaming) | Noop: levels by screen size, one instanced draw per level, hysteresis, the detail setting, a level change under a spent cap, a loaded cell kept for 700 frames, `EnvMegabytes`. OpenGL: a far coarse level against the full mesh; the upload cap spreading 60 meshes with no pixel going back and the settled shadows equal to fresh ones | headless; Linux with Xvfb |
| `okay_renderer_isolation` | `branch_lint.py bgfx` over the tree | everywhere with Python |
| `okr_shaders` (compare textures) | `texture <name> compare;` and `sampleCompare` in every target (GLSL `sampler2DShadow`, HLSL `SampleCmpLevelZero`, MSL `sample_compare`, SPIR-V `OpImageSampleDrefExplicitLod` through our checker), the container's compare bit, `UniformsOf` giving `ShadowSampler`, and the misuse errors; lit's two atlases are compare textures | headless, every platform |
| Textures (part 5) | `okr_shaders`: cube textures in every target (GLSL `samplerCube`, HLSL `TextureCube`, MSL `texturecube`, SPIR-V Dim Cube through our checker), the container's dimension, misuse errors. `okay_renderer` (Noop): levels and sizes, refusals, streaming far / near, `PlanDdsUpload` (a short chain completed, from a later level, a size not a multiple of 4 decoded). `okay_renderer_gl`: six cube faces x three levels sampled by direction (face row order), RGBA16F, a solid block of each BC format against our decoder, BC1 / BC3 .dds in a scene against RGBA8 and the old GL renderer, streaming far / near / upload cap / budget | headless; Linux with Xvfb |
| Ambient occlusion by horizons | `okay_renderer_gl`: a corner darker than open floor (0.85 vs 0.99), a still frame settles (frame 15 vs 16 mean 0.14), no halo behind a sliding box, `OKAY_AO=legacy` still runs the old SSAO. `okr_shaders*`: gtao in every target | Linux with Xvfb |
| Volumetric fog | `okr_shaders`: both compute passes (a compare texture in a compute program) in every target, SPIR-V and MSL checked. `okay_renderer_gl`: the grid without light scattering against lit's analytic fog (mean 0.06), the sun's shafts under a roof (46.9 vs 160.2), a point light's glow | headless; Linux with Xvfb |
| Physical sky (atmosphere, clouds) | `okay_renderer`: transmittance against the hand-worked closed form (ground and 50 km), the tables' mapping both ways, the sun redder near the horizon, the single-scattering sunset; the weather map covers exactly the asked fraction, the shape volume tiles. `okay_renderer_gl`: the GPU transmittance table against the closed form and the CPU integral (largest difference 0.004), multiple scattering, a redder sunset horizon, cloud cover 0.3 / 0.6 -> 0.296 / 0.593 of the ground shaded, the floor darker under clouds (203.5 -> 162.6), aerial perspective in the fog, the switch back. `math_geometry`: NoiseField's period | headless; Linux with Xvfb |
| Screen effects (part 6) | `okay_renderer` (Noop): Halton values, the jitter cycle and its mean, `JitterMatrix`, `ParseAntiAliasing`, TAA and SSR passes counted, one sample with TAA. `okay_renderer_gl`: a still box with TAA against a 16-sample reference (edge pixels 67.9 -> 23.2 mean error), a box moving 1.5 pixels a frame leaves no background pixel brighter than 24 behind it, a mirror floor shows the red cube (200 redness), half-rough fainter (50), rough none (0). `okr_shaders*`: motion, taa, ssr in every target | headless; Linux with Xvfb |
| Shadows: soft by distance, contact, stable, cached | `okay_renderer_gl`: the sun's and a point light's edge width against the penumbra formula at two or three gaps, a contact shadow behind a cube the cascades leave out, a one-pixel camera move giving the same picture moved, the cache drawing 0 views when still and only the moved box's views (the +X face, not the -X) with the same picture as all drawn. `okay_renderer`: the soft-shadow maths (`ShadowMath.hpp`). `display_settings`: the three switches. `okr_shaders*`: lit and gtao in every target | Linux with Xvfb; headless |
| OkayRenderer on Windows (WARP), CI | `test_okay_renderer`, `test_okay_renderer_gl` and `check_backend.py` on Direct3D 11 (required) and 12 (not required yet) with WARP | Windows runner; Direct3D 11 green; Direct3D 12 ran once (48188614179): 13 of 567 checks and 6 of 9 pictures failed, fix not yet run |

## Benchmark against the old OpenGL renderer (2026-12-05, stage 3, this machine)

`tools/render_bench/check_backend.py` compares like for like with the old renderer: besides the other new defaults it
turns off the camera effects that replace an old pass (`OKAY_PHYSICAL_BLOOM=0`, `OKAY_BOKEH=0`). With them on, the "post"
scene (bloom and depth of field) was DIFFERENT on Linux OpenGL (bad 7.55 %) as on Direct3D 11 WARP (8.37 %); with bloom
alone off 6.40 %, with bokeh alone off 2.52 %, with both off "close" (0.86 %). Their own pictures are measured by
`okay_renderer_gl` ("Camera effects").
Round 5 (shadows and water, 2026-12-08, Linux OpenGL): soft shadows by distance made `many_objects` DIFFERENT (bad 3.68 %,
"close" with them off), so the check also sets `OKAY_SOFT_SHADOWS=0`. The new water made `water` DIFFERENT (mean 13.19, bad
26.4 %; still DIFFERENT with all six water switches off, mean 18.96, because the surface now always draws with lit
`WATER`): a change on purpose (refraction, depth colour, shore foam), so **its stored picture was replaced** with the new
one; a second run was "close" to it (mean 0.02). Its baseline is OkayRenderer's own picture since stage 4, not the old
renderer's.

`OKAY_RENDERER=gl okay-render-bench --renderer okayrenderer --samples 4 --size 320x180 --warmup 5 --frames 60` under Xvfb
(Mesa llvmpipe, a CPU rasterizer, on a machine shared with other builds: times move by 2x between runs), compared with
`tests/render_bench/baseline/gl` by `compare_runs.py`. `--samples 4` because the old GL renderer's target of "1 sample" is a
4-sample renderbuffer on llvmpipe (`RenderbufferStorageMultisample` rounds up; checked in `okay_renderer_gl`): its baseline
pictures are anti-aliased, and OkayRenderer takes the count as asked. Triangles are equal in every scene.

| Scene | Picture vs old GL (mean abs, pixels off by > 8) | Draws old GL / stage 2 / stage 3 (instanced draws, copies) | FPS old GL baseline / stage 2 / stage 3 | Paired run (old GL / stage 3, back to back) |
|---|---|---|---|---|
| simple | 0.00, 0.00 % close | 19 / 19 / 17 (2, 4) | 25.1 / 17.6 / 22.8 | 27.0 / 12.8 |
| many_objects | 0.01, 0.03 % close | 5979 / 5979 / **29** (28, 5978) | 3.4 / 3.1 / 5.0 | 3.5 / 3.3 |
| many_lights | 0.00, 0.00 % close | 396 / 396 / 396 (0: every object has its own material) | 32.8 / 18.4 / 34.2 | 28.2 / 24.5 |
| shadows | 0.00, 0.00 % close | 325 / 325 / 33 (28, 320) | 17.0 / 11.2 / 17.3 | 17.9 / 11.8 |
| terrain | 0.00, 0.00 % close | 228 / 228 / 8 (4, 224) | 7.5 / 5.6 / 8.9 | 4.6 / 6.5 |
| water | 0.00, 0.00 % close | 66 / 66 / 13 (7, 60) | 13.1 / 7.4 / 12.6 | 7.7 / 13.2 |
| particles | 0.00, 0.00 % close | 85 / 85 / 15 (3, 73) | 13.5 / 10.0 / 16.2 | 8.3 / 11.6 |
| post | 0.00, 0.00 % close | 546 / 546 / 179 (12, 379) | 17.3 / 10.6 / 20.0 | 13.1 / 12.1 |
| sky_fog | 0.03, 0.00 % close | 103 / 103 / 27 (6, 82) | 19.8 / 11.9 / 23.3 | 15.8 / 11.7 |

What this says, honestly:

- **Pictures:** unchanged by stage 3: all nine "close", the same mean differences as stage 2.
- **Draws:** instancing and shared mesh entries cut them by 4x to 200x (`many_objects` 5979 -> 29).
- **Speed:** the stage 3 run against the stored baseline is at least the old GL renderer on 7 of 9 scenes (not `simple`, 0.91 x;
  not `water`, 0.96 x) and 1.3-1.9 x stage 2 everywhere. But a paired run (old GL then OkayRenderer, back to back, a few
  minutes later) gives at least the old GL on 3 of 9 only: on this loaded 4-thread machine the noise is larger than the
  difference. **Speed parity is not shown;** it needs a quiet machine or the owner's GPU. The biggest cost left in the
  per-pass times is the sun's shadow cascades on the "GPU" (llvmpipe): `simple` 30 ms of 42, from the shadow filter (12
  taps of four compares where the GL renderer's hardware compare does one); a hardware-compare sampler in the shader
  language is the next lever.
- **No read-back (`--present window`):** every scene drew into a window and was "close"; on llvmpipe it is no faster (the
  CPU waits for the frame either way: two paired runs gave `simple` 12.3 / 14.8 and 12.7 / 13.7 fps, read-back / window,
  `many_lights` 16.7 / 17.0 and 17.7 / 18.7). The gain is on a real GPU, where the read-back stalls the CPU; not measured.

Per pass (stage 3 run, mean ms CPU / GPU): `simple` colour 13.3 / 11.1, shadows 1.1 / 29.6, read-back 27.6 / 0.8; `post`
colour 39.1 / 14.9, post chain 7.1 / 7.1, shadows 0.8 / 26.1 (`results.json`, `pass_ms`).

Stage 2's run (for the record): FPS 17.6, 3.1, 18.4, 11.2, 5.6, 7.4, 10.0, 10.6, 11.9 in the order above, every frame
read back. Before stage 2 (stage 1's run, 1 sample): post and sky_fog were 66-70 off with 72-99 % of pixels different,
particles 23 %, water 16 %, many_objects 19 %. Not measured on a GPU.

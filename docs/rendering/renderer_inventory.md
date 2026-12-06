# Renderer inventory and the OkayRenderer migration matrix

> **What this is:** every rendering backend and rendering feature in the repository today: where it lives, how big it is,
> which platforms use it, what works, what is partial and which tests cover it. Then the migration matrix: what
> OkayRenderer (the one renderer on bgfx the owner asked for on 2026-12-05) must reproduce, in what order, and how parity
> is checked for each item.
>
> **Status:** first version, 2026-12-05, read off the code at `origin/main` dc7eded32 (branch `claude2/okayrenderer-bench-1`).
> Line counts are `wc -l` of the files named. "Works" means the code is there and a test or a person has seen it draw;
> "written, unverified" means it compiles but nobody has seen a frame (no Windows, no GPU, no Mac in this environment).
> The benchmark that measures each renderer is [benchmarks.md](benchmarks.md).
>
> **Last checked:** 2026-12-05 against the tree.

## 1. The backends

There are four whole-scene 3D renderers, one hardware layer (the RHI) with six devices under them, three 2D painters for
the UI, a separate JavaScript WebGL renderer for okay.js games, and a text-mode renderer. They share a lot of maths
headers (lighting, shadows, sky, fog, culling, post maths) but no drawing code, except where a feature already moved onto
the RHI (bloom, the post chain, particles).

| Backend | Files | Lines | Platforms that use it | State |
|---|---|---|---|---|
| **Software rasterizer** | `Render/SoftwareRenderer.hpp`, `SoftwareRendererMeshes.cpp`, `SoftwareRendererPost.cpp`, `SoftwareRendererShadows.cpp`, `TriangleSpan.hpp`, `ShadowMath.hpp` | 3 294 | every platform; the fallback when no GPU renderer starts; the only 3D renderer of the web (Emscripten) player; editor thumbnails; golden-image tests | **Works.** The reference picture, the only renderer tested headless. CPU, multithreaded by row bands. 8-bit frame, no HDR, no MSAA. |
| **OpenGL** (`GLRenderer`) | `GLRenderer.cpp`, `GLRendererPasses.cpp`, `GLRendererResources.cpp`, `GLRendererShaders.cpp`, `GLRendererInternal.hpp`, `GLRenderer.hpp`, `GLFunctions.hpp` | 3 467 | Windows (when chosen or when Direct3D 11 fails), Linux (parked), macOS (parked); GLSL 1.20 on a 3.2 compatibility context | **Works** on Mesa llvmpipe under Xvfb (CI). The most complete GPU renderer. Not seen on a real graphics card in this environment. |
| **Direct3D 11** (`D3D11Renderer`) | `D3D11Renderer.cpp`, `D3D11Draw2D.cpp`, `D3D11Renderer.hpp`, `D3D11Hlsl.hpp`, `D3D11Layout.hpp`, `D3D11OverlayHlsl.hpp`, `D3D11Present.hpp`, `D3D11Draw2D.hpp` | 3 478 | **Windows default** (player and editor), Xbox UWP (precompiled shader bundle) | **Written; runs on the owner's PC; unverified here** (MinGW compile-check only; `d3d11_renderer` runs on WARP in the windows-tests workflow). Level with OpenGL on paper; AO and depth of field never looked at on a GPU. |
| **Direct3D 12** (`D3D12Renderer`) | `D3D12Renderer.cpp`, `D3D12Renderer.hpp` | 1 479 | Windows, opt-in preview | **Partial.** Mesh pass, MSAA, one sun shadow map, fog, sky gradient. No post chain, no spot/point shadows, no cascades, no GPU skinning, no in-frame particles. |
| **RHI core** (`okay::rhi`) | `RHI/RHI.hpp`, `RHI/RHI.cpp`, `RHI/BackendTables.hpp` | 1 196 | all | **Works** (devices, command lists, validation, barriers, lifetime). Design record: [rhi.md](rhi.md). |
| RHI Software device | `RHI/SoftwareDevice.cpp` | 579 | all | **Works**; the RHI's reference picture. |
| RHI OpenGL device | `RHI/GLDevice.cpp` | 679 | GL hosts | **Works** under Xvfb (`rhi_gl`). |
| RHI Direct3D 11 device | `RHI/D3D11Device.cpp`, `RHI/D3DShared.hpp` | 848 | Windows | Written; WARP test in windows-tests. |
| RHI Direct3D 12 device | was `RHI/D3D12Device.cpp` | 0 (990 deleted) | - | **Deleted 2026-12-05**: no renderer used it; OkayRenderer is the Direct3D 12 path ([duplicates](../status/duplicates_script_render.md)). |
| SPIR-V (was: RHI Vulkan device + SPIR-V) | `RHI/SpirvStage.*`, `Spirv.cpp`, `Spirv.hpp` | about 1 690 | OkayRenderer's Vulkan shaders | The RHI Vulkan device (`VulkanDevice.cpp`, `VulkanApi.hpp`, `VulkanMemory.hpp`, 1 921 lines) was **deleted 2026-12-05**: never run, no renderer used it. Our SPIR-V writer stays. |
| RHI Metal device | `RHI/MetalDevice.mm`, `RHI/MetalTables.hpp`, `RHI/MslCheck.cpp`, `RHI/MetalDevice.hpp` | 1 066 | iOS (not compiled; no Mac) | **Written, never compiled.** Tables tested on Linux. |
| RHI passes | `RHI/BloomPass.*`, `RHI/PostChain.*`, `RHI/ParticlePass.*`, `RHI/PixelBlit.*`, `RHI/SurfaceShader.*` | 2 057 | GL and D3D11 renderers | **Works** on GL (bloom, the whole post chain, in-frame particles); D3D11 unverified. |
| **OkayShader** compiler | `OkayShader.cpp`, `OkayShader.hpp`, `ShaderBundle.hpp` | 2 703 | all | **Works**: one `.okayshader` source to GLSL, HLSL, MSL, SPIR-V and a CPU program ([shaders.md](shaders.md)). |
| 2D painters (UI) | `Platform/Painter.cpp`, `Platform/TrianglePainter.*` (software), `Platform/GLPainter.cpp` (GL 3.3 / GL ES 3.0 = WebGL 2), `Platform/D3D11Painter.cpp`, `Platform/Painter.hpp` | 1 411 | every host window; WebGL 2 in the browser | **Works** (software and GL tested; D3D11 painter in windows-tests). Draws the editor UI, in-game UI, gizmos overlay, the 3D frame as a texture. |
| okay.js WebGL renderer | `web/okayjs/src/renderer.js`, `material.js`, `geometry.js` | 546 | okay.js web games only | **Works** in the browser test (`tests/okayjs`). A separate JavaScript engine; not part of the C++ frame. |
| Text-mode renderer | `ConsoleRenderer.cpp/.hpp`, `Renderer.hpp` (`IRenderer`) | 192 | terminal demos | Works; quads as characters. Not a 3D renderer. |

**Shared maths, not backends** (each renderer calls them; OkayRenderer must call the same ones): `Lighting.hpp` (431,
light gathering, `ApplySceneLight`, ambient, light probes), `LightingPresets.hpp` (180), `ShadowSetup.hpp` (244, cascade
and local-shadow planning), `ShadowMath.hpp` (107), `LocalShadowMath.hpp` (76), `Atmosphere.hpp` (293, sky palette, fog
modes, post settings), `SkyStars.hpp` (46), `SsaoMath.hpp` (178), `DofMath.hpp` (65), `PostQualityMath.hpp` (57),
`Culling.hpp` (157), `Visibility.hpp/.cpp` (477, static batching, LOD), `CameraStack.hpp` (200), `Material.hpp` (209),
`TextureAsset.hpp/.cpp` (963), `GpuTexture.hpp/.cpp` (298, DDS/BC uploads), `ProcTexture.hpp` (223), `Lightmap.hpp`
(122), `LightProbes.hpp` (73), `LightProbeBake.hpp` (125), `Mesh.hpp` (2 669). The machine-readable "which switch does
which renderer draw" table is `RendererFeatures.hpp` (249); the editor shows its notes under each switch.

**How a host picks the renderer** (`player/PlayerRun.cpp` around line 2105, the editor the same way): Build Settings >
Graphics > 3D renderer: 0 = automatic (Direct3D 12 if opted in, else Direct3D 11, else OpenGL, else software), 1 = only
Direct3D 11, 2 = only OpenGL, 3 = software only. A GPU renderer that fails three frames in a row is dropped for software
for the rest of the run. The web player always uses software (`#ifndef __EMSCRIPTEN__` around the GPU start-up). Every
GPU renderer has the same frame call: `RenderToPixels(scene, vp, eye, w, h, samples, clear rgba)` returns RGBA8 top row
first; GL and D3D11 can also draw straight into the painter's texture (`RenderToGLTexture`, `RenderToTexture`) with no
read-back.

## 2. Features by backend

Yes = drawn; part = drawn with the limit in the note; no = not drawn; host = the editor or player draws it outside the
renderer (on the 2D painter). What OkayRenderer must do is in section 4.

| Feature | Software | OpenGL | D3D11 | D3D12 | Notes, where the code is |
|---|---|---|---|---|---|
| Static meshes | yes | yes | yes | yes | All draw `MeshRenderer`; GL draws static meshes indexed over de-duplicated vertices; static batches merged by `Visibility.cpp`. |
| Skinned meshes | part (CPU skin) | yes (GPU) | yes (GPU) | part (CPU skin) | GPU skinning: `SupportsGpuSkinning`, `SkinnedMesh::GpuSkinning()`; D3D12 and software skin on the CPU. |
| Lit materials (Standard: albedo, normal, metallic-roughness, AO, emissive maps) | part | yes | yes | yes | Software lights per vertex unless per-pixel lighting or a shadow map is on (`ShadowsUsePerPixel`). |
| Shader modes (Unlit, Toon, Gradient, Fresnel, Iridescent, Hologram, Posterize, Velvet) | yes | yes | yes | part | `MeshRenderer::Shader`; GL `kFrag`, D3D11 `PSMain`, D3D12 a copy (`kHLSL12`). |
| Custom `.okayshader` | yes (CPU program) | yes | written, unverified | no (drawn as Standard) | [shaders.md](shaders.md). |
| Directional, point, spot lights | yes | yes | yes | yes | `Lighting.hpp` gathers them for every backend. |
| Area lights, light masks (cookies), soft shadow edges | yes | yes (unrun on a GPU) | yes (unrun) | no | `RendererFeatures::LightShapes`. |
| Sun shadows | yes | yes | yes | yes | |
| Sun shadow cascades | yes | yes | yes | no | `PlanShadows` (`ShadowSetup.hpp`); D3D12 one map. |
| Spot / point / area shadows | yes | yes | yes | no | 16-tile budget; software `RenderLocalShadowMaps`. |
| GI: baked lightmaps | yes | yes | yes | yes | Baked into the mesh's face colours (`Lightmap.hpp`), so every backend draws them. |
| GI: light probes | part | no | no | no | Only the software per-pixel path reads `AmbientAtPoint` (`SoftwareRenderer.hpp`); the GPU shaders use the flat / hemisphere ambient. **Gap.** |
| GI: reflections | part | part | part | part | Sky gradient only (`uSky`, `EnvSky`); no reflection probes anywhere. |
| Terrain (heightmap) | yes | yes | yes | yes | `Terrain` builds a mesh (+ a baked splat picture) on its Mesh Renderer; every backend draws it as a mesh. No GPU terrain shader, no terrain LOD. |
| Voxel terrain | yes | yes | yes | yes | CPU-meshed chunks (`VoxelTerrain.cpp`, 1 278). |
| Foliage | yes | yes | yes | yes | Instances baked to meshes (`Foliage.cpp`); no GPU instancing in the renderers. |
| Water | yes | yes | yes | yes | A CPU-animated mesh (`Water.hpp`, 783) re-uploaded per frame; no water shader, no refraction, no caustics on any backend. |
| Sky: colour gradient | host | host / in-frame with post | host / in-frame with post | host | The host paints the gradient behind the transparent frame; GL and D3D11 draw it in-frame while the post chain runs. |
| Sky: procedural (sun disc, halo, haze, clouds, stars) | no (colours only) | yes | yes | no (colours only) | GL `kSkyFrag`, D3D11 `PSSky`. |
| Fog (linear, exponential, height, match sky) | yes | yes | yes | yes | Same maths per backend (`Atmosphere.hpp`). |
| Particles | host overlay (with depth) | yes in-frame (`rhi::ParticlePass`, opt-in) or host overlay | written in-frame (unverified) or host | host overlay | Hosts draw particles, lines and trails as 2D after the frame; `SetDrawParticles` is the in-frame GPU path ([particles.md](particles.md)). |
| Lines, trails | host | host | host | host | `LineRenderer.cpp` builds ribbons; painted by the host. |
| Decals | yes | yes | yes | yes | `Decal.cpp` clips into a mesh; drawn as a mesh. |
| Sprites (3D) | part | part | part | part | `SpriteRenderer` (15 lines + painter): drawn by the host / as quads. |
| Post: exposure, tonemap (ACES / filmic), linear lighting | part (8-bit, no linear) | yes | yes | no | GL and D3D11 through `rhi::PostChain` (one OkayShader source per effect). |
| Post: bloom | yes (own CPU version) | yes | yes | no | Software `ApplyBloom`; GPU `rhi::PostChain` / `rhi::BloomPass`. |
| Post: colour grading, vignette | yes | yes | yes | vignette only (host overlay) | |
| Post: SSAO | part (own algorithm) | yes | yes (unrun) | no | |
| Post: depth of field | yes (perspective only) | yes | yes (unrun) | no | |
| Anti-aliasing: MSAA | no | yes | yes | yes (up to 4x) | |
| Anti-aliasing: edge smoothing (FXAA-like) | yes (own) | yes | yes | no | |
| UI rendering (in-game UI, editor UI) | n/a | n/a | n/a | n/a | Not the 3D renderers: `okayui` + `platform::Painter` (software, GL, D3D11, WebGL 2 painters). |
| Editor viewport | yes | yes | yes | yes | `editor/main.cpp` (Scene / Game views) calls the chosen renderer's frame call or `RenderMeshesSS`; `editor/SceneViewCore.hpp` is the UI-free software path. Grid, gizmos and labels are 2D overlays (Dear ImGui draw lists) on top of the frame. |
| Gizmos | host | host | host | host | 2D overlay in the editor; `PlayerDebug.hpp` for in-game debug draws. |
| Render targets / camera stack | yes | yes | yes | yes | `CameraStack.hpp`: each camera drawn by the same frame call into its own viewport, composited on the CPU. No render-to-texture component for game code. |
| Presentation | CPU frame | read-back or shared GL texture | read-back, shared texture or swap chain (`D3D11Present.hpp`) | read-back | Only D3D11 has a real swap chain path. |
| GPU timing and counters | no (CPU) | yes (timer queries, `RenderStats`) | yes (timestamp queries) | yes | `Debug/GpuTimer.hpp`, `Debug/RenderStats.hpp`. |

**Gaps in coverage today** (no backend, or only one, does it): light probes on the GPU; reflection probes anywhere;
GPU instancing for foliage and many objects (each object is a draw); a water shader (refraction, depth colour, caustics);
terrain LOD and a GPU terrain shader; procedural sky detail on software and D3D12; post-processing on D3D12; a swap chain
outside D3D11 (every other GPU frame is read back to the CPU); compute.

## 3. Tests today, by backend

| Backend | Tests (ctest names) | Where they run |
|---|---|---|
| Software | `software_renderer`, `shadows`, `lighting`, `light_shadows`, `software_local_shadows`, `software_default_shadows`, `software_scene_post`, `ssao_math`, `dof_math`, `post_quality_math`, `post_sky`, `lighting_upgrade`, `lightmap`, `skinning`, `frustum_culling`, `visibility_lod`, `terrain`, `terrain_ops`, `terrain_audit`, `water_visuals`, `voxel*`, `particles_*`, `thumbnail_render_cost`, `okayshader_render`, `bench_frame_smoke`, **`render_bench_smoke`** (new) | Linux CI, headless |
| OpenGL | `rhi_gl`, `okayshader_gl`, `gl_post_alpha`, `gl_draw_order`, `gl_painter`, `gl_dds_upload`, `gl_texture_asset`, `gpu_frame_bench` (count gate) | Linux CI under Xvfb + Mesa llvmpipe; skip (77) without a display |
| Direct3D 11 | `d3d11_renderer`, `rhi_d3d11`, `d3d11_painter`, `d3d11_layout`, `d3d_post_hlsl` (text check, all platforms) | windows-tests workflow (WARP); MinGW `-fsyntax-only` |
| Direct3D 12 | `d3d12_renderer` (`rhi_d3d12` deleted with the device) | windows-tests workflow (WARP) |
| Vulkan | `okayshader_spirv` (`rhi_vulkan` deleted with the device) | Linux; always skipped here |
| Metal | `rhi_metal_tables`, `okayshader_msl` (MSL text against `tests/golden/okayshader_msl`) | Linux (no Mac) |
| RHI | `rhi` (Software device; golden `tests/golden/rhi/software_scene.png`), `rhi_pixel_blit` | Linux headless |
| Shared | `renderer_features`, `shaders`, `okayshader`, `shader_compile_cache`, `debug_gpu_stats` | Linux |

## 4. Migration matrix for OkayRenderer

OkayRenderer replaces the four renderers with one on bgfx. The order is: first the frame call and the mesh pass so it can
run every scene at all, then what every scene needs, then the features in order of how many shipped scenes use them.
Each row is checked the same way: `okay-render-bench --renderer okayrenderer` against `--renderer gl` (and software and
d3d11 on the owner's PC) on the benchmark scenes, with `tools/render_bench/compare_runs.py`, plus the feature's own test.
"Picture parity" means `compare_runs.py` says "same" or "close" (default: at most 1 % of pixels more than 8/255 off)
against the OpenGL frame, or the row names the expected difference. "Speed parity" means FPS and CPU ms no worse than the
renderer it replaces on the same machine.

| # | Item OkayRenderer must reproduce | Today's reference | Parity check | Bench scene |
|---|---|---|---|---|
| 1 | The frame contract: `RenderToPixels`-style call (scene, view-projection, eye, size, MSAA, clear with alpha 0 = empty), RGBA8 top row first; a renderer-bench adapter registered as `okayrenderer` | `GLRenderer::RenderToPixels` | harness runs every scene with no error; pictures non-empty | all |
| 2 | Opaque mesh pass: Standard lit material, directional + point + spot lights, ambient, per-object colour, culling, draw order (opaque front to back, transparent back to front) | GL `kFrag`, `optimize::DrawOrder` | picture parity with GL on `simple`, `many_objects`; draw calls no more than GL's (`gpu_frame_bench` counts) | simple, many_objects, many_lights |
| 3 | Textures: `TextureAsset` handles, mips, sampling settings, DDS/BC uploads | `GLRenderer::TextureFor`, `GpuTexture.cpp` | `gl_texture_asset`, `gl_dds_upload` ported; picture parity on a textured scene | water (textured crates), sky_fog |
| 4 | Sun shadows with cascades, then spot / point / area shadow tiles, soft edges, light masks | `PlanShadows`, GL `localShadow` | picture parity on `shadows`; `light_shadows` planner tests unchanged | shadows |
| 5 | Fog (all modes, match sky) and the sky: colour gradient in-frame and the procedural sky | GL `kSkyFrag`, `Atmosphere.hpp` | picture parity on `sky_fog` | sky_fog |
| 6 | Post chain: exposure, tonemap, bloom, grading, vignette, SSAO, depth of field, edge smoothing, in HDR | `rhi::PostChain` (one OkayShader source per effect) | picture parity on `post`; `gl_post_alpha` cases (empty pixels stay empty) | post |
| 7 | MSAA and resolve | GL `EnsureTargets(samples)` | picture parity with `--msaa`-style samples (harness option to add) | simple |
| 8 | Skinned meshes on the GPU | GL skinning (`SKIN` shader block) | `skinning` test picture; joint limit reported | (a skinned scene to add) |
| 9 | Shader modes and custom `.okayshader` surfaces (OkayShader already emits GLSL/HLSL/MSL/SPIR-V; bgfx needs its own shader binaries) | GL `EnsureCustomProgram` | `okayshader_gl` scenes against OkayRenderer | examples/shaders/shader_demo |
| 10 | Particles in-frame (instanced quads, depth-tested), then lines and trails in-frame | `rhi::ParticlePass` | picture parity on `particles` against GL with `SetDrawParticles(true)`; particle draws = systems | particles |
| 11 | Terrain, water, foliage, decals, voxel chunks (all meshes today; per-frame re-upload of water) | GL mesh path | picture parity on `terrain`, `water`; uploads per frame no more than GL | terrain, water |
| 12 | Camera stack and multiple viewports; editor Scene/Game view frames; thumbnails | `CameraStack.hpp`, editor `DrawScene3D` | editor and player run on OkayRenderer; thumbnails test | (editor) |
| 13 | Presentation without read-back (into the painter's texture, then a swap chain) | `RenderToGLTexture`, `D3D11Present.hpp` | `readbacks` = 0 in the bench JSON; frame time | all |
| 14 | Statistics and timing: draw calls, state changes, uploads into `RenderStatsCollector`; a `GpuTimer` | GL `HardwareTimer` | bench JSON has counters and GPU ms for okayrenderer | all |
| 15 | Gaps nobody has today (after parity): light probes on the GPU, reflection probes, instancing, water shader, terrain LOD, compute | software only / none | new tests; bench numbers | many_objects, terrain, water |

What stays outside OkayRenderer for now: the 2D painters and the UI (they could move onto it later), the okay.js WebGL
renderer (a separate JavaScript engine), the text-mode renderer, and the software rasterizer as a fallback until the
owner decides (CLAUDE.md rule 17: own backend off by default, criteria, then the owner flips the default, then the old
code goes one release later).

## 5. Differences the benchmark found

- **Terrain colours differ between software and OpenGL.** In the `terrain` bench scene OpenGL tints the snow green and
  darkens the grass, as if the terrain's vertex colours were multiplied by the Terrain colour (`mr->color`, set by
  `Terrain::Apply`), while the software renderer shows the auto colours as they are. One of the two is wrong; not
  investigated yet (pictures: `tests/render_bench/baseline/software/images/terrain.png` and `.../gl/images/terrain.png`).
- **Particles:** OpenGL draws them inside the frame when asked (`SetDrawParticles`); the software frame has none (the
  host paints them afterwards). Expected, listed by the harness.
- **Everything else differs by look, not by content:** the software renderer lights in display space (8-bit, per vertex
  unless a shadow map is on), the GPU renderers in linear space with a tonemap. OkayRenderer should be compared with
  OpenGL and Direct3D 11, not with software.

## 6. What was not checked

- Nothing here was run on a real graphics card, on Windows or on a Mac. GL numbers come from Mesa llvmpipe (a CPU
  implementation of OpenGL). D3D11, D3D12, Vulkan and Metal facts are read off the code and the existing docs.
- The feature table was read off the code and `RendererFeatures.hpp`; where the two disagreed the code won (the
  Direct3D 12 renderer does feed the draw-call statistics, for example).

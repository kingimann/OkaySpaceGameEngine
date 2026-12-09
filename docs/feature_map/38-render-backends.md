# 38. Render backends & GPU (OkayRender)

The things that actually put a 3D frame on screen: the OpenGL, Direct3D 11, Direct3D 12 and software renderers, the console renderer, the web path, the shader programs, GPU resources and the frame and present path in the editor and player.
Covers the backend files of `engine/include/okay/Render` and `engine/src/Render` (`GLRenderer`, `D3D11Renderer`, `D3D12Renderer`, `SoftwareRenderer`, `ConsoleRenderer`, `ShadowSetup`, `Renderer`), about 8k lines, plus the host code that calls them in `editor/main.cpp` and `player/PlayerRun.cpp`.
Split out of 2.1 so each backend can be targeted ("fix shadows on Direct3D 11"). What the frame looks like (lights, sky, post effects, materials) stays in area 2. Nothing is open: #574 added GPU timing, render stats and a frame debugger as library code (not called by any renderer yet) and #575 made all four renderers skip children of an inactive parent.

## 38. Render backends & GPU (OkayRender)

### 38.1 Renderer interface and backend selection
- **System:** Renderer
- **What:** How the engine talks to a renderer and how the editor and the player pick one for the machine they run on.
- **Parts:**
  - 38.1.1 Interface - `Render/Renderer` - `IRenderer` with five calls, implemented only by the console renderer (see 2.1.1)
  - 38.1.2 GPU contract - `Render/GLRenderer`, `Render/D3D11Renderer`, `Render/D3D12Renderer` - no common base class: each exposes `RenderToPixels(scene, viewProj, eye, w, h, samples, clear colour, ignore)` returning a w*h RGBA8 buffer owned by the renderer; the software equivalent is `RenderMeshesSS`
  - 38.1.3 Editor choice - `editor/main.cpp` (`Render3DTexture`) - GPU on by default: Direct3D 11 on Windows, else OpenGL, else software; three failed frames put it on software for 5 seconds before retrying
  - 38.1.4 Player choice - `player/PlayerRun.cpp` - Direct3D 12 when opted in, then Direct3D 11, then OpenGL, then software; three failed frames switch to software for the rest of the run; `gpu=0` in the build config skips GPUs
  - 38.1.5 Quality presets - `Core/DisplaySettings` - Low/Medium/High (see 1.15)
- **Code:** `Render/Renderer`, `editor/main.cpp`, `player/PlayerRun.cpp`
- **API:** `IRenderer`, `GLRenderer::RenderToPixels`, `D3D11Renderer::RenderToPixels`, `RenderMeshesSS`, Build Game "GPU renderer" and "Prefer Direct3D 12" options
- **Editor:** View > Rendering & Performance (a read-only "Renderer: <backend>" line and 3D Anti-aliasing 2x); Build Game > quality preset, GPU renderer and Prefer Direct3D 12
- **Docs:** `docs/rendering/rendering.md`, `docs/rendering/lighting.md` (which renderers do what)
- **Tests:** `software_renderer`
- **Status:** Works - read both selection chains; but the backends cannot be unit tested headless (no GL or D3D context), so only the software path and the planning maths have tests
- **Open:** no shared backend interface, so every feature is copied three times; no Vulkan or Metal scene renderer (the RHI has a Metal device, 38.12, used by the iOS host; its Direct3D 12 and Vulkan devices were deleted on 2026-12-05 as unused, OkayRenderer 38.13 is that path); the editor retries the GPU after 5 seconds but the player gives up for the session after three failures; the editor never offers Direct3D 12
- **Related:** 2.1, 38.2, 38.3, 38.4, 38.5, 38.10, 1.15
- **Words:** renderer, backend, GPU, OpenGL, Direct3D, DirectX, D3D11, D3D12, software renderer, fallback, RenderToPixels, GPU renderer toggle
- **Seen as:** the 3D view is black or very slow; the editor says "GPU renderer failing; using the software renderer briefly"; the game looks different on another machine
- **Ask me like:** "Force the player to use OpenGL"; "Add a Vulkan backend behind the same RenderToPixels contract"

### 38.2 OpenGL backend
- **System:** Render Backends - The OpenGL, Direct3D 11, Direct3D 12 and CPU (software) drawing code; the software one needs no graphics card and is used by tests.
  Home: `engine/include/okay/Render/`, `engine/src/Render/`. Entry: `engine/include/okay/Render/GLRenderer.hpp`. Also called: GLRenderer, D3D11Renderer, D3D12Renderer, SoftwareRenderer, OpenGL, Direct3D.
- **What:** The GPU renderer for every platform: an MSAA offscreen render with per-pixel lighting, shadow atlases, a procedural sky and a full post chain.
- **Parts:**
  - 38.2.1 Loading and context - `Render/GLRenderer` - `LoadGL(getProc)` resolves modern GL functions at run time (no link-time GL dependency) through the one OpenGL loader `Render/GLFunctions.hpp` (`glfn::LoadFunctions`, shared with the OpenGL painter and OkayUI's OpenGL backend); the host makes a hidden `okay::platform` window with a 3.2 compatibility context (`CreateGLContext`); shaders are `#version 120`
  - 38.2.2 Main pass - `Render/GLRenderer` - depth-tested MSAA target resolved to one sample; up to 16 lights, textures with normal, specular and AO maps, 9 shader modes, fog, reflections, emissive and alpha
  - 38.2.3 Shadows - `Render/GLRenderer`, `Render/ShadowSetup` - sun cascade atlas and a local-light tile atlas, 12-tap filtered compare
  - 38.2.4 Sky and post chain - `Render/GLRenderer` - procedural sky pass, HDR targets and the depth pre-pass; the post chain itself (SSAO, bloom, exposure/tonemap/grade/vignette, depth of field, edge smoothing) is `rhi::PostChain` on the renderer's RHI device (38.12.9)
  - 38.2.5 GPU skinning - `Render/GLRenderer` - bone rows in the vertex shader (`SupportsGpuSkinning`, `GpuSkinJoints`)
  - 38.2.6 Cleanup - `Render/GLRenderer` - `Destroy()` frees every GL object with the context current
- **Code:** `Render/GLRenderer`
- **API:** `GLRenderer`, `GLRenderer::LoadGL`, `GLRenderer::RenderToPixels`, `GLRenderer::RenderToGLTexture`, `GLRenderer::SupportsGpuSkinning`
- **Editor:** the Scene, Game and Camera Preview views when OpenGL is the backend; Lighting panel effects (2.4, 2.5)
- **Docs:** `docs/rendering/rendering.md`, `docs/rendering/lighting.md`
- **Tests:** `light_shadows`, `shadows` (the shadow plan, not a GL run)
- **Status:** Works - read the header and the shader and uniform lists in `GLRenderer.cpp` (2.5k lines); no test creates a GL context
- **Open:** frames are read back to the CPU only when the painter is not OpenGL (or Direct3D 11 on Windows, 38.10.3) or the driver will not share contexts (38.10.1); needs a 3.2 compatibility context; possible doc mismatch: `docs/rendering/rendering.md` says OpenGL also runs in the web player, but `player/PlayerRun.cpp` skips every GPU backend under Emscripten (see 38.7)
- **Related:** 38.1, 38.8, 38.9, 2.3, 2.5
- **Words:** GLRenderer, OpenGL, GL, MSAA, FBO, GLSL, shadow atlas, SSAO, bloom, depth of field, GPU skinning, hidden GL window
- **Seen as:** shadows or bloom missing on Linux; black view with an old driver; the editor stutters on a big scene
- **Ask me like:** "Add a screen-space reflections pass to the OpenGL chain"

### 38.3 Direct3D 11 backend
- **System:** Render Backends
- **What:** The default GPU renderer on Windows: same contract as OpenGL, with an isolated device, optional direct rendering into the editor's own textures and pipelined read-back.
- **Parts:**
  - 38.3.1 Device - `Render/D3D11Renderer` - `Init()` makes an isolated device with an offscreen target; `InitShared(device)` builds on an existing device: the Direct3D 11 painter's in the Windows player and editor (2026-12-03), a WARP device in the Windows tests
  - 38.3.2 Main pass - `Render/D3D11Renderer` - HLSL compiled at start with d3dcompiler (vs_4_0, ps_4_0), up to 4x MSAA resolved before read-back, lighting, textures, fog and 9 shader modes
  - 38.3.3 Shadows - `Render/D3D11Renderer`, `Render/ShadowSetup` - sun cascades and local tiles from the shared plan, plus a planar ground shadow
  - 38.3.4 Post chain - `Render/D3D11Renderer` - `rhi::PostChain` (38.12.9) on the renderer's RHI device over its resolve, its R32F depth pre-pass and its output; compile-checked only, UNVERIFIED on a GPU
  - 38.3.5 Zero-copy and pipelined read-back - `Render/D3D11Renderer` - `RenderToTexture` resolves into a painter texture on the shared device (`Painter::D3D11Texture`; the player's single-camera frame and the editor's views); `SetReadbackStream(id)` shows the previous frame to avoid a GPU stall
  - 38.3.6 GPU skinning and sky - `Render/D3D11Renderer` - 256-joint bone palette; procedural sky and clouds
- **Code:** `Render/D3D11Renderer`
- **API:** `D3D11Renderer::Init`, `D3D11Renderer::InitShared`, `D3D11Renderer::RenderToTexture`, `D3D11Renderer::SetReadbackStream`, `D3D11Renderer::ReleaseCom`
- **Editor:** Scene and Game views on Windows; Build Game "GPU renderer" option
- **Docs:** `docs/rendering/rendering.md`, `docs/rendering/lighting.md`
- **Tests:** -
- **Tests:** `d3d11_renderer` (Windows only, WARP: a fixed scene against the software renderer, RenderToTexture equals RenderToPixels pixel for pixel, particles depth-tested in the frame), `rhi_d3d11` (the RHI device against Software)
- **Status:** Works - read the header, the effect counts in `D3D11Renderer.cpp` (2k lines) and the editor and player call sites; compiled only on Windows (guarded by `_WIN32`); the WARP tests are registered for the windows-tests workflow and had not run yet when they were added (2026-12-03)
- **Open:** the new SSAO and depth of field passes have never run on a GPU (only the shared maths is unit tested, `ssao_math`, `dof_math`); no automated runtime test; the editor's direct path is off since SDL left (no shared device, 38.10.3), so the editor always reads back
- **Related:** 38.1, 38.8, 38.9, 38.10, 2.3, 2.5
- **Words:** D3D11, Direct3D 11, DirectX 11, HLSL, shared device, RenderToTexture, readback stream, zero-copy, Windows renderer
- **Seen as:** Windows-only black view or driver crash; GPU stall in the editor view; ambient occlusion looking wrong or missing on Windows (the pass is unrun)
- **Ask me like:** "Check the Direct3D 11 SSAO pass on a real GPU"; "Check the Direct3D 11 depth of field pass on a real GPU"

### 38.4 Direct3D 12 backend
- **System:** Render Backends
- **What:** An opt-in explicit-API sibling of the Direct3D 11 backend, used only by the player when Build Game asks for it.
- **Parts:**
  - 38.4.1 Opt-in selection - `player/PlayerRun.cpp` - Build Game "Prefer Direct3D 12" (config `d3d12=1`); the editor does not use it
  - 38.4.2 Device and command plumbing - `Render/D3D12Renderer` - isolated device, queue, list, descriptors and an offscreen target; barriers; a ring of 3 frames in flight (allocator, upload buffers, shader-visible descriptor range and a fence value per slot): the CPU waits only when the slot it takes next is still busy; texture uploads are recorded on the frame's list and old resources are released once their frame's fence passes (no wait per frame, no wait mid-frame)
  - 38.4.3 Shader - `Render/D3D12Renderer` - a copy of the Direct3D 11 HLSL (`kHLSL12`, ps_5_1) so shading matches
  - 38.4.4 Features - `Render/D3D12Renderer` - sun shadow map with PCF, fog, textures; per the file comment up to 4x MSAA and a planar ground shadow; normal, gloss, AO, metallic-roughness and emissive maps (the header comment was corrected to match the code)
  - 38.4.5 Missing - `Render/D3D12Renderer` - no cascades, no spot or point shadows, no post chain, no GPU skinning, no sky pass (no matches in the source)
  - 38.4.6 Read-back and timing - `Render/D3D12Renderer` - a ring of read-back buffers per stream: `SetReadbackStream(id)` returns the newest finished frame without waiting (the player's single camera uses it); the synchronous read-back waits once for its frame; `HardwareTimer()` stamps timestamp queries into a query heap, resolved at the end of the frame and read when its fence passes; draws, uploads, constants and read-backs counted into the render statistics; `CpuWaits` / `FullGpuWaits` count the waits
- **Code:** `Render/D3D12Renderer`
- **API:** `D3D12Renderer::Init`, `D3D12Renderer::RenderToPixels`, `D3D12Renderer::SetReadbackStream`, `D3D12Renderer::HardwareTimer`, Build Game "Prefer Direct3D 12"
- **Editor:** Build Game > GPU renderer > Prefer Direct3D 12 (Windows only)
- **Docs:** `docs/rendering/lighting.md` (limitations), `docs/rendering/rhi.md` ("Direct3D 12")
- **Tests:** `d3d12_renderer` (Windows only, WARP: a fixed scene against the software renderer, one wait per synchronous frame, at most one full wait in 10 streamed frames, the GPU timer)
- **Status:** Partial - opt-in and incomplete; compiled with MinGW only; the WARP tests are registered for the windows-tests workflow and had not run yet when they were added (2026-12-03)
- **Open:** labelled "preview" in Build Settings; no post effects, cascades or skinning; the renderer does not draw through the RHI device yet
- **Related:** 38.1, 38.3, 2.3
- **Words:** D3D12, Direct3D 12, DirectX 12, explicit API, command queue, opt-in backend
- **Seen as:** characters do not animate or post effects are off when D3D12 is chosen; shadows only from one sun
- **Ask me like:** "What is missing before Direct3D 12 can be the default?"

### 38.5 Software rasterizer
- **System:** Render Backends
- **What:** The CPU renderer that runs everywhere and is the fallback and the test renderer: a z-buffered triangle rasterizer with lighting, shadows and its own post passes.
- **Parts:**
  - 38.5.1 Rasterizer - `Render/SoftwareRenderer` - `Raster`: W-buffer depth, perspective-correct textured triangles with mip maps, flat or per-pixel lighting (per-pixel is chosen automatically while a shadow map exists, `ShadowsUsePerPixel`)
  - 38.5.2 Scene draw - `Render/SoftwareRenderer` - `RenderMeshes` and `RenderMeshesSS` (supersampled), frustum culling, camera culling mask, row-parallel passes (`ParallelRows`: bands of rows on the engine's job system, `EngineJobs()`, about two per thread; no threads started per frame and no `<thread>` in the header; any split gives the same pixels, test `software_renderer`)
  - 38.5.3 Shadows - `Render/SoftwareRenderer` - cascaded sun shadow maps with soft filtering (`ShadowMap`, `ShadowFactor`), plus spot, point and area light shadow maps (`RenderLocalShadowMaps`, `LocalShadowFactor`, `LocalShadowMath.hpp`); drawn by default (the per-pixel path is used while a shadow map exists)
  - 38.5.4 Post passes - `Render/SoftwareRenderer` - SSAO, bloom, tonemap, colour grade, vignette, FXAA; the process-wide switches (see 2.5.3) and, for everything but SSAO, the scene's Post-processing section (`PlanScenePost`, `ApplyScenePost`); its own C++, kept because the RHI Software device runs `rhi::PostChain` about 130 times slower (docs/rendering/rhi.md, round 4)
  - 38.5.5 Texture caches - `Render/SoftwareRenderer` - `RegisterTexture`, `GetCachedTexture`, mip chains; the GPU backends reuse this cache, including `proc:` textures
  - 38.5.6 Occlusion depth - `Render/SoftwareRenderer` - `SceneOcclusionDepth` lets particles and lines hide behind geometry
- **Code:** `Render/SoftwareRenderer`
- **API:** `Raster`, `RenderMeshes`, `RenderMeshesSS`, `Shadows()`, `ShadowsEnabled()`, `PerPixelLighting()`, `SceneOcclusionDepth`
- **Editor:** the fallback for the Scene and Game views; Lighting panel > Rendering section switches
- **Docs:** `docs/rendering/rendering.md`, `docs/rendering/lighting.md`
- **Tests:** `software_renderer`, `shadows`, `light_shadows`, `software_local_shadows`, `software_default_shadows`, `software_scene_post`, `ssao_math`, `shaders`, `lighting`, `frustum_culling`
- **Status:** Works - read the header (1.9k lines, header-only) and tests such as the depth-test one
- **Open:** slow on big imported models (the editor drops the render scale by triangle load); per-pixel lighting (without shadows), SSAO and bloom are off by default; no procedural sky, clouds or DoF; the scene's SSAO switch is not read
- **Related:** 38.1, 38.10, 2.3, 2.5, 2.8
- **Words:** software renderer, Raster, RenderMeshes, RenderMeshesSS, CPU rasterizer, z-buffer, W-buffer, supersampling, fallback renderer, mip map
- **Seen as:** 1 FPS with a large model; jagged edges; shadows missing after turning `ShadowsUsePerPixel` off
- **Ask me like:** "Why is the software renderer used when I have a GPU?"; "Draw software shadows on the vertex path"

### 38.6 Console renderer
- **System:** Render Backends
- **What:** A dependency-free renderer that draws 2D quads as characters in the terminal, so the engine runs headless.
- **Parts:**
  - 38.6.1 Frame buffer - `Render/ConsoleRenderer` - glyph and depth per cell, nearer quad wins, framed output with an optional screen clear
  - 38.6.2 Camera and quads - `Render/ConsoleRenderer` - orthographic `SetCamera`, `DrawQuad` from `SpriteRenderer::OnRender`
  - 38.6.3 Test access - `Render/ConsoleRenderer` - `FrameBuffer()` exposes the characters
- **Code:** `Render/ConsoleRenderer`
- **API:** `ConsoleRenderer`, `ConsoleRenderer::FrameBuffer`, `Application::Config::clearScreen`
- **Editor:** none
- **Docs:** -
- **Tests:** `scene`
- **Status:** Works - read the header and `ConsoleRenderer.cpp` (99 lines); colour is only used for alpha, 3D is not drawn
- **Open:** no colour or 3D output; used by `sandbox/main.cpp` and the default `Application` only
- **Related:** 2.1, 1.1
- **Words:** ConsoleRenderer, ASCII, terminal renderer, headless, glyph
- **Seen as:** a text-mode demo shows only boxes
- **Ask me like:** "Add ANSI colours to the console renderer"

### 38.7 Web (WebGL) path
- **System:** Web, Mobile and Console Export
- **What:** How the player runs in a browser: the player is compiled to WebAssembly and uses the software path for 3D; there is no engine WebGL renderer class.
- **Parts:**
  - 38.7.1 Web build - `scripts/build-web.sh` - Emscripten, our own web backend (no SDL2 since 2026-11-27), the game packed beside the player by `scripts/web_package.py`; libsodium and the relay are off
  - 38.7.2 Renderer in the browser - `player/PlayerRun.cpp` - GPU backend creation is compiled out under `__EMSCRIPTEN__`, so frames use `RenderMeshesSS`; the 2D and UI drawing go through the OpenGL painter on WebGL 2
  - 38.7.3 CI job - `.github/workflows/ci.yml` - the "WebGL build (Emscripten)" job builds the player with that script
- **Code:** `scripts/build-web.sh`, `player/PlayerRun.cpp`
- **API:** `scripts/build-web.sh <scene>`, Build Game Platform "Web (WebGL / WASM)"
- **Editor:** Build Game > Platform > Web (WebGL / WASM)
- **Docs:** `docs/platform/web_mobile.md`
- **Tests:** -
- **Status:** Basic - the build and the software path exist (read `build-web.sh` and the `__EMSCRIPTEN__` guards); 3D in the browser is the CPU rasterizer
- **Open:** no WebGL or WebGPU backend, so GPU-only effects (SSAO, depth of field, procedural sky and clouds) are missing in the browser; possible doc mismatch in `docs/rendering/rendering.md` ("OpenGL in the editor and the Linux / web player"); software speed limits web scenes
- **Related:** 18.2, 38.1, 38.5, 2.5
- **Words:** WebGL, WASM, Emscripten, web player, browser, HTML5 build, okay-player.html
- **Seen as:** web export looks flatter or runs slowly than desktop; no clouds or bloom in the browser
- **Ask me like:** "Add a WebGL2 renderer using the OpenGL shaders"

### 38.8 Shader pipeline
- **System:** Shaders - The small GPU programs that colour each pixel, including our own `.okayshader` language for custom looks.
  Home: `engine/include/okay/Render/OkayShader.hpp`, `engine/include/okay/Render/ShaderBundle.hpp`. Entry: `engine/include/okay/Render/OkayShader.hpp`. Also called: .okayshader, OkayShader, HLSL, GLSL, shader pipeline.
- **What:** The shader programs the backends run, how they stay in step with the CPU maths, and the places a custom shader would plug in.
- **Parts:**
  - 38.8.1 GLSL programs - `Render/GLRenderer` - `#version 120` source strings: main mesh, depth-only shadow, procedural sky, the linear-depth pre-pass; the post passes are OkayShader sources in `rhi::PostChain` (38.12.9)
  - 38.8.2 HLSL programs - `Render/D3D11Renderer`, `Render/D3D12Renderer` - compiled at start with d3dcompiler; Direct3D 12 keeps its own copy
  - 38.8.3 Shader modes - `Components/MeshRenderer` - `Standard`, `Unlit`, `Toon`, `Gradient`, `Fresnel`, `Iridescent`, `Hologram`, `Posterize`, `Velvet` selected by a uniform (see 2.2.2)
  - 38.8.4 CPU mirrors - `Render/Atmosphere`, `Render/Lighting` - sky palette, fog factor, tonemap curves and light attenuation are written once on the CPU and mirrored in the shaders so values agree
  - 38.8.5 Shadow plan - `Render/ShadowSetup` - the cascade and tile layout both GPU backends consume
  - 38.8.6 Custom shaders - planned (area 26): there are no shader files, no shader graph and no hook for user shaders
- **Code:** `Render/ShadowSetup`, `Render/Atmosphere`, `Render/Lighting`, `Render/GLRenderer`, `Render/D3D11Renderer`
- **API:** `MeshRenderer::Shader`, `PlanShadows`, `FogFactor`, `LightAttenuation`
- **Editor:** Mesh Renderer shader dropdown; Lighting panel; no shader editor
- **Docs:** `docs/rendering/lighting.md` ("How it works")
- **Tests:** `shaders`, `light_shadows`, `post_sky`, `lighting`
- **Status:** Works - read the shader sources and uniform lists; the `shaders` test covers only the Material side
- **Open:** every lighting or fog change must be repeated in GLSL, HLSL (twice) and the software renderer; custom shaders, a shader graph and a PBR model are area 26; no shader compile-error surface beyond the log
- **Related:** 26, 2.2, 2.3, 2.4, 2.5, 38.9
- **Words:** shader, GLSL, HLSL, uniform, shader mode, toon, hologram, fresnel, material shader, shader graph, custom shader, d3dcompiler
- **Seen as:** a shader mode looks different between OpenGL and Direct3D; a new light feature works on one backend only
- **Ask me like:** "Add a dissolve shader mode to all backends"

### 38.9 GPU resources
- **System:** Render Backends
- **What:** What the backends keep on the GPU between frames: render targets, vertex buffers, textures, shadow maps and bone palettes.
- **Parts:**
  - 38.9.1 Render targets - `Render/GLRenderer` - MSAA target and resolve, shadow atlases, the SSAO depth image and the post chain's output, re-created when the view size changes (the chain's own targets are `rhi::PostChain`'s)
  - 38.9.2 Parked size sets - `Render/GLRenderer` - targets for the other view sizes (Scene, Game, Camera Preview, Animation preview) are parked and swapped back instead of rebuilt
  - 38.9.3 Mesh buffer cache - `Render/GLRenderer`, `Render/D3D11Renderer` - static meshes expanded and uploaded once, checked by a pointer fingerprint, a sampled hash and a periodic full hash; skinned meshes keyed by `SkinnedMesh::version`
  - 38.9.4 Texture cache - `Render/GLRenderer`, `Render/D3D11Renderer` - name to GPU texture, uploaded on first use from the shared CPU cache
  - 38.9.5 Bone palette - `Render/GLRenderer`, `Render/D3D11Renderer` - joint rows for GPU skinning (256 joints in Direct3D 11)
  - 38.9.6 Memory tracking - (#574) `Debug/MemoryTracker`, nothing reports GPU memory into it; the asset manager does not track GPU textures (1.11)
- **Code:** `Render/GLRenderer`, `Render/D3D11Renderer`, `Render/D3D12Renderer`
- **API:** `GLRenderer::Destroy`, `D3D11Renderer::Destroy`, `D3D11Renderer::ReleaseCom`
- **Editor:** editor view slots 0-3 (`ResetViewTextures` after device loss, editor/main.cpp)
- **Docs:** -
- **Tests:** `frustum_culling`
- **Status:** Works - read the cache structs in the headers; behaviour verified only by use, not by tests
- **Open:** no GPU memory budget, no texture streaming or compression (import setting `compress` is stored but unused, 1.12); a changed mesh relies on hash checks, so in-place edits can lag up to about a second until the full hash refreshes (per the header comment)
- **Related:** 38.2, 38.3, 38.10, 1.11, 1.12, 27
- **Words:** GPU memory, vertex buffer, texture cache, render target, framebuffer, atlas, bone palette, VRAM, upload
- **Seen as:** a hitch when a new texture appears; an edited mesh updates a moment late; memory grows when many views are open
- **Ask me like:** "Where do we upload textures and can we compress them?"

### 38.10 Frame and present path
- **System:** Renderer
- **What:** The journey from a rendered 3D image to the screen in the editor and the player, including the fallbacks and what is drawn on top.
- **Parts:**
  - 38.10.1 Offscreen render, then shared texture or upload - `editor/main.cpp`, `player/PlayerRun.cpp`, `Render/GLRenderer`, `Platform/GLPainter` - OpenGL with the OpenGL painter: the renderer's context shares textures with the painter's and draws straight into the view texture (`RenderToGLTexture`, fences both ways, no read-back; docs/rendering/rhi.md "Presentation"); otherwise the backend returns RGBA8 and the host uploads it into a streaming painter texture (`platform::TextureDesc::streaming`); either way the texture is drawn under the UI
  - 38.10.2 Editor view slots - `editor/main.cpp` - `Render3DTexture` serves the Scene view, Game view, Camera Preview and Animation preview with separate textures; supersampling and auto render scale for software
  - 38.10.3 Windows direct path - `Render/D3D11Renderer`, `Render/D3D11Present`, `Platform/D3D11Painter` - the Direct3D 11 painter (`CreateD3D11Painter`: `TrianglePainter` + `D3D11Draw2D`) presents through a flip-model swap chain (`D3D11SwapChain`, shared with the Xbox presenter); the renderer on the painter's device draws the frame straight into a painter texture (`Painter::D3D11Texture`, `RenderToTexture`) with no CPU read-back; the Windows player and editor (`g_d3dDirect`) take it first when Direct3D 11 draws their 3D, the software or OpenGL painter when it cannot start; UNVERIFIED on Windows until the windows-tests workflow runs `d3d11_painter`
  - 38.10.4 Pipelined read-back - `Render/D3D11Renderer` - one frame of latency in exchange for no GPU stall
  - 38.10.5 Fallback and self-heal - `editor/main.cpp`, `player/PlayerRun.cpp` - repeated failures drop to software (editor retries after 5 s)
  - 38.10.6 Host-drawn layers - `player/PlayerRun.cpp` - particles, lines, trails, text and UI are drawn after the 3D image; a half-resolution software depth pass fills the occlusion buffer when particles exist
- **Code:** `Render/SoftwareRenderer`, `Render/D3D11Renderer`, `editor/main.cpp`, `player/PlayerRun.cpp`
- **API:** `Render3DTexture`, `platform::Painter::UpdateTexture`, `platform::Painter::GLTextureName`, `platform::Painter::GLFence`, `platform::GLAttributes::shareWith`, `GLRenderer::RenderToGLTexture`, `SceneOcclusionDepth`, `D3D11Renderer::RenderToTexture`, `D3D11SwapChain`, `platform::CreateD3D11Painter`, `platform::Painter::D3D11Device`, `platform::Painter::D3D11Texture`, `D3D11Draw2D`
- **Editor:** Scene view, Game view, Camera Preview, Animation preview; Stats and Profiler panels show render time
- **Docs:** -
- **Tests:** `gl_painter` (the shared-texture frame equals the read-back frame pixel for pixel and makes no read-back; Xvfb, Mesa); `d3d11_painter` (Windows only, WARP: the Direct3D 11 painter against the software painter, its direct 3D frame equals the read-back one pixel for pixel, a window swap chain when the machine gives one)
- **Status:** Works - read `Render3DTexture` in `editor/main.cpp` and the player's frame code; `gl_painter` covers the shared-texture path, not the hosts themselves
- **Open:** Direct3D 11 / 12, the software painter, camera stacks and the colour vision filter still read every frame back (38.10.3); "GPU" time in the profiler is a synchronous render proxy, not a GPU timer (1.10); no swap chain or vsync control inside the backends
- **Related:** 38.1, 38.3, 38.5, 2.7, 15.3, 1.10
- **Words:** present, swap chain, readback, frame path, view texture, view slot, Scene view render, Game view render, supersampling, auto performance
- **Seen as:** a frame of delay in the Scene view; the editor view freezes while the GPU recovers; particles show through walls only with a GPU backend
- **Ask me like:** "Can the editor view present without reading pixels back on OpenGL?"

### 38.11 GPU timing and frame debugging
- **System:** Profiler
- **What:** Knowing what the GPU spent: real GPU timers, draw-call lists and render stats.
- **Parts:**
  - 38.11.1 Today - `Core/Profiler`, `Render/Culling` - a synchronous render-time proxy (`Prof().Gpu`) and the drawn/culled object counts
  - 38.11.2 Data layers - (#574) `Debug/GpuTimer`, `Debug/RenderStats`, `Debug/DrawCallRecorder`, `Debug/FrameHistory`, `Debug/MemoryTracker`, `Debug/DebugStatsOverlay`: GPU scopes with a CPU-fence fallback, per-frame render counters, a one-frame draw list, memory categories and an overlay text builder
  - 38.11.3 Renderer hooks - `Render/GLRenderer`, `Render/D3D11Renderer`, `Render/RHI/RHI` - `RenderFrameMarks` per frame with pass scopes (Shadows, Sky, Meshes, Post, Readback); draws, uploads and bytes, per-object constants, switches and read-backs counted; `TimestampGpuTimer` ring with `GLRenderer::HardwareTimer` (GL timestamp queries) and `D3D11Renderer::HardwareTimer` (compile-checked only)
  - 38.11.4 GPU frame benchmark - `tests/bench_gpu_frame.cpp` - four fixed scenes through the OpenGL renderer: counts, CPU ms, GPU ms; the `gpu_frame_bench` test gates the counts against `tests/gpu_frame_bench_baseline.txt`
  - 38.11.5 Renderer benchmark (okay-render-bench) - `tools/render_bench/`, `Debug/RenderStats` - nine fixed scenes (simple, many objects, many lights, shadows, terrain, water, particles, post, sky and fog) with the same frames, camera path and size on any renderer by name (`--renderer software | gl | d3d11 | d3d12`, OkayRenderer through one adapter file): FPS, CPU and process CPU ms, GPU ms (timestamp queries, or "not available" with the reason), first frame, shader builds and their time (`ShaderBuildScope`), memory, draw calls and state changes, a picture per scene; `compare_runs.py` diffs two runs (numbers and pictures with a tolerance); baselines in `tests/render_bench/baseline/`; inventory and migration matrix in `docs/rendering/renderer_inventory.md`
- **Code:** `Core/Profiler`, `Render/Culling`, `Debug/GpuTimer`, `Debug/RenderStats`, `Debug/DrawCallRecorder`, `Render/GLRenderer`, `Render/D3D11Renderer`
- **API:** `Prof().Gpu`, `LastCullCounters`, `GpuTimer`, `GpuScope`, `TimestampGpuTimer`, `RenderFrameMarks`, `GLRenderer::HardwareTimer`, `D3D11Renderer::HardwareTimer`, `DrawCallRecorder`, `ShaderBuildsSoFar`, `ShaderBuildScope`, `renderbench::RenderBenchBackend`
- **Editor:** Stats and Profiler windows (editor/main.cpp)
- **Docs:** `docs/engine/debug_tools.md`, `docs/rendering/rhi.md` ("Upgrade round"), `docs/rendering/benchmarks.md`, `docs/rendering/renderer_inventory.md`
- **Tests:** `profiler`, `debug_gpu_stats`, `debug_draw_calls`, `gpu_frame_bench`, `render_bench_smoke`
- **Status:** Partial - the OpenGL and Direct3D 11 renderers and the RHI feed the render stats and GPU timer scopes; GL timestamps run on Mesa llvmpipe here (software GL, not real GPU numbers); Direct3D 11 is compile-checked only; the editor and player do not show the hardware timer yet (their "GPU" number is still the synchronous render-time proxy)
- **Open:** show `HardwareTimer` results in the editor Stats window and the player overlay; Direct3D 12 timer; run the Direct3D 11 timer on Windows; a frame debugger window (area 23)
- **Related:** 1.10, 23, 38.9
- **Words:** GPU timer, draw calls, frame debugger, render stats, GPU profiler, overdraw, render benchmark, okay-render-bench, renderer comparison, shader compile time
- **Seen as:** cannot tell whether the CPU or GPU is the bottleneck
- **Ask me like:** "Show draw calls and triangles per frame on a debug overlay"

### 38.12 Rendering hardware interface (RHI)
- **System:** Graphics Interface - One set of drawing commands that OpenGL, Direct3D and the software renderer all understand, so a drawing feature is written once and works on all of them.
  Home: `engine/include/okay/Render/RHI/`, `engine/src/Render/RHI/`. Entry: `engine/include/okay/Render/RHI/RHI.hpp`. Also called: RHI, rendering hardware interface, graphics abstraction layer, GAL, okay::rhi, render device, command list.
- **What:** The layer under the renderers: features move onto it one at a time, each proved with a picture test, and each backend's own copy of that feature is deleted in the same change.
- **Parts:**
  - 38.12.1 Core - `Render/RHI/RHI` - `Device`, `CommandList` (validation, uniform memory, texture state transitions placed before passes), handles, `Caps`, deferred destruction for backends that run ahead
  - 38.12.2 Software backend - `Render/RHI/SoftwareDevice` - CPU clipping, fixed-point rasterizer with a top-left rule, depth, blending, GL-style sampling; the reference picture
  - 38.12.3 OpenGL backend - `Render/RHI/GLDevice` - shares `GLRenderer::LoadGL`'s entry points; `WrapGLTexture` for the renderer's own targets
  - 38.12.4 OkayShader bridge - `Render/RHI/SurfaceShader` - an unlit `.okayshader` surface as one RHI shader (GLSL on OpenGL, the CPU program on Software)
  - 38.12.5 Bloom pass - `Render/RHI/BloomPass` - the first feature moved onto the RHI: Bloom without the post chain, on the post chain's OkayShader programs (38.12.9); used by the OpenGL and Direct3D 11 renderers
  - 38.12.6 Direct3D 11 backend - `Render/RHI/D3D11Device` - on the D3D11 renderer's own device and context (no second device); HLSL from `ShaderDesc` compiled with D3DCompile; `WrapD3D11Texture`; context state saved and restored around each submit; unverified until run on Windows
  - 38.12.7 Instancing - `Render/RHI/RHI` - per-vertex and per-instance vertex streams, `SetVertexStream`, `DrawInstanced`, `DrawIndexedInstanced`, `Caps::instancing`, `UpdateBufferDiscard`; Software, OpenGL (GL 3.3 / ARB instanced arrays, with a one-draw-per-instance fallback) and Direct3D 11 (compile-checked only)
  - 38.12.8 Particle pass - `Render/RHI/ParticlePass` - Particle Systems drawn inside the 3D frame: one instanced draw per system, camera-facing quads built in the vertex stage, depth-tested against the renderer's own depth, alpha sorted back to front on the CPU; `GLRenderer::SetDrawParticles` and `D3D11Renderer::SetDrawParticles` (the player's single camera on OpenGL and Direct3D 11, the editor's Scene and Game views on OpenGL; camera stacks, Direct3D 12 and software keep CPU billboards; Direct3D 11 compile-checked only)
  - 38.12.9 Post chain - `Render/RHI/PostChain` - the scene post chain written once (round 4): ambient occlusion, bloom, exposure / tone curve / grading / vignette, depth of field and edge smoothing as OkayShader sources, each compiled to GLSL, HLSL, MSL and the Software device's CPU program (`rhi::ShaderFromPass`); `rhi::PostSettingsFor`; used by the OpenGL and Direct3D 11 renderers (Direct3D 11 compile-checked only); not Direct3D 12 or the software renderer yet
  - 38.12.11 SPIR-V - `Render/Spirv`, `Render/RHI/SpirvStage` - our own SPIR-V 1.0 writer and structural checker (`spirv::Module`, `spirv::Validate`, `spirv::Disassemble`), OkayShader's SPIR-V output (`Compiled::spirvPass` / `spirvSurface`), the RHI's hand-built stages (`rhi::SpirvStage`), `rhi::ValidateSpirvDesc`; every RHI shader (post chain, bloom, particles, pixel blit, surfaces, the test shaders) carries SPIR-V; no glslang, shaderc or SPIRV-Tools
- **Code:** `Render/RHI/RHI`, `Render/RHI/SoftwareDevice`, `Render/RHI/GLDevice`, `Render/RHI/D3D11Device`, `Render/RHI/SurfaceShader`, `Render/RHI/BloomPass`, `Render/RHI/ParticlePass`, `Render/RHI/PostChain`, `Render/RHI/SpirvStage`, `Render/Spirv`
- **API:** `rhi::Device`, `rhi::CreateSoftwareDevice`, `rhi::CreateOpenGLDevice`, `rhi::CreateD3D11Device`, `rhi::WrapD3D11Texture`, `rhi::ValidateHlslDesc`, `rhi::CommandList`, `rhi::ShaderDesc`, `rhi::PipelineDesc`, `rhi::ShaderFromSurface`, `rhi::BloomPass`, `rhi::ParticlePass`, `rhi::PostChain`, `rhi::PostSettingsFor`, `rhi::ShaderFromPass`, `rhi::WrapGLFramebuffer`, `rhi::WrapD3D11Targets`, `GLRenderer::SetDrawParticles`, `rhi::ValidateSpirvDesc`, `rhi::SpirvStage`, `spirv::Module`, `spirv::Validate`
- **Editor:** none directly; the OpenGL and Direct3D 11 Scene and Game views use it for Bloom (View > Lighting "Bloom", when the scene's post chain is off)
- **Docs:** `docs/rendering/rhi.md`
- **Tests:** `rhi`, `rhi_gl`, `okayshader_spirv` (SPIR-V goldens worked out by hand, broken modules refused, every RHI shader's SPIR-V checked)
- **Status:** Partial - core, Software and OpenGL backends run here; Direct3D 11 and 12 compile-checked with MinGW only (unverified on Windows); the post chain written once (round 4; Xbox stages in the shader bundle, unverified without fxc); Vulkan (round 5) compiled and its SPIR-V checked by our own checker, but never run (no Vulkan driver here); Metal written, not compiled; WebGPU a later round
- **Open:** run the Direct3D 11 backend on Windows (picture test against Software); HLSL for OkayShader surfaces; run the Xbox shader bundle's RHI stages (in the bundle since round 4: `platform/xbox_uwp/shaders/rhi_stages.txt`) through fxc and on a console; the post chain on Direct3D 12 (needs `WrapD3D12Texture` and the renderer's list split around the RHI's) and in the software renderer (step 7); the rest of the passes (migration order in the design note); lines, scissor, mips, MSAA, base vertex on OpenGL; switch the player (and editor) to `SetDrawParticles` and drop their CPU particle quads and the software occlusion pass; instancing on Metal; GPU particle simulation (needs compute or transform feedback in the RHI); run the Vulkan device on a machine with a driver (`rhi_vulkan`), then a Vulkan swap chain (a surface and present) and a renderer that picks it
- **Related:** 38.1, 38.2, 38.5, 38.8, 2.1
- **Words:** RHI, rendering hardware interface, graphics API abstraction, render device, command list, command buffer, pipeline state, render pass, barrier, swap chain, Vulkan, SPIR-V, vkCreateInstance, descriptor set, sub-allocator
- **Seen as:** a feature looks different on OpenGL and Direct3D; adding an effect means writing it four times
- **Ask me like:** "Move the SSAO pass onto the RHI"; "Add a Direct3D 11 backend to the RHI"

### 38.13 OkayRenderer (one rendering system on bgfx)
- **System:** OkayRenderer - The one rendering system the engine and editor draw through, built on our fork of bgfx: it picks the graphics API for the machine (Direct3D 11 or 12, Vulkan, OpenGL, Metal) and falls back to the software renderer.
  Home: `engine/include/okay/Render/OkayRenderer/`, `engine/src/Render/OkayRenderer/`. Entry: `engine/include/okay/Render/OkayRenderer/OkayRenderer.hpp`. Also called: okay::okr, okr, OKAY_RENDERER, bgfx renderer, unified renderer, okr_renderer.
- **What:** Stages 1 and 2 (2026-12-05) of consolidating every graphics backend onto bgfx. bgfx, bx and bimg are vendored as our fork in `third_party/bgfx/` (pinned commits, our own CMake, licences shipped); only the backend folder includes their headers (lint `bgfx`). The engine sees plain types: a `Device` (buffers, textures, render targets, programs, uniforms, views, draw state, read-back), a scene path (`SceneRenderer`: meshes, the standard lit material, directional / point / spot lights, the sun's shadow cascades, fog, camera) and a C interface for OkayScript and other languages. Stage 2 adds the rest of the old renderers' look (maps, shading modes, custom surfaces, local and contact shadows, area panels, light masks, the sky, the post chain, MSAA, particles, GPU skinning, statistics, a GPU timer). On by default in the editor and player while its GPU device works; `OKAY_RENDERER=legacy` brings the old renderers back.
- **Parts:**
  - 38.13.1 Backend choice - `Render/OkayRenderer/OkayRenderer` - `OKAY_RENDERER=auto|d3d11|d3d12|vulkan|gl|metal|software|noop` (player: `--renderer NAME`), the order per OS (Windows: Direct3D 11, 12, Vulkan, OpenGL; Linux: OpenGL, Vulkan; Apple: Metal), capability checks, the scene program as the last check, the software renderer as the fallback, a one-line report of what was tried and why
  - 38.13.2 Device - `Render/OkayRenderer/Device` - the engine-facing API: handles and plain structs, no bgfx type
  - 38.13.3 bgfx backend - `Render/OkayRenderer/bgfx/BgfxDevice` - the only bgfx code: headless device (draws into its own targets, reads back), bgfx fatal errors caught (no abort), OpenGL context kept apart from the host's
  - 38.13.4 Programs on the device - `Render/OkayRenderer/bgfx/BgfxDevice` - a program from GLSL 4.30 text (OpenGL, Noop) or HLSL compiled with `CompileHlsl` (Direct3D 11 / 12, Windows), or from containers the shader pipeline built (`ProgramDesc::binaries`: SPIR-V, MSL ...); the container itself is the shader pipeline's `WriteShaderBinary` (`Render/OkayRenderer/ShaderBinary`); no shaderc
  - 38.13.5 Scene path - `Render/OkayRenderer/SceneRenderer` - visibility, the sun's cascades in one depth atlas, the colour pass with the GL renderer's standard material as `assets/shaders/okr/lit.okayshader` (compiled per backend by 38.14; hot reload from `OKAY_SHADER_DIR`), transparent objects blended
  - 38.13.6 C interface - `Render/OkayRenderer/OkayRendererC` - `okr_create`, buffers, textures (also `okr_create_texture_levels`: any colour format, 2D or cube; `okr_format_usable`, `okr_texture_level_bytes`), targets, programs, views, draws, `okr_read_target`
  - 38.13.7 Frame passes - `Render/OkayRenderer/FramePasses` - engine programs on the device (`PassProgram`), the sky (procedural and Colour gradient, `sky.okayshader`), particles inside the frame (`particles.okayshader`, instanced, gathered by `rhi::ParticlePass`), linear depth and contact shadows
  - 38.13.8 Post chain - `Render/OkayRenderer/PostPasses` - the old renderers' chain (AO, bloom, exposure / tone curve / grading / vignette, depth of field, edge smoothing, glow-only bloom) as `post.okayshader` with each `rhi::PostSources` surface, one view per pass, HDR when filmic
  - 38.13.9 Local shadows and lights - `Render/OkayRenderer/SceneRenderer` - sun casters narrower than a texel left out of that cascade (`SceneRenderer::SmallCasterTexels`), spot / point / area shadow tiles (4 x 4 atlas; 8 x 8 with the light clusters when more than 16 tiles are wanted), rectangle panels, light masks, the GL renderer's shadow filter (each tap one hardware depth compare: `texture ... compare;` and `sampleCompare` in `lit.okayshader`, a less-or-equal compare sampler), contact shadows when maps are off
  - 38.13.10 GPU skinning - `Render/OkayRenderer/SceneRenderer` - SKINNED lit / shadow / depth / contact programs, joints through bgfx's `u_model` (32), the bind pose in one buffer
  - 38.13.11 Present without read-back - `Render/OkayRenderer/OkayRenderer` - `PresentScene` into a window (bgfx swap chain; `okay-render-bench --present window`) or the Direct3D 11 painter's texture on the painter's own device (`DeviceOptions::sharedDevice`; editor and player with `OKAY_RENDERER_DIRECT=1`, a trial)
  - 38.13.12 Instancing and index buffers - `Render/OkayRenderer/SceneRenderer` - meshes as distinct vertices plus indices (`IndexCorners`), runs of one mesh and one material as one instanced draw in the colour pass and per shadow view (`INSTANCED` lit / shadow)
  - 38.13.13 Per-pass timing - `Render/OkayRenderer/Device` - `SetProfiling`, `FrameStats::viewTimes` (CPU and GPU per view), `PassOfView`; the bench's `pass_ms`
  - 38.13.14 Direct3D on WARP in CI - `Render/OkayRenderer/bgfx/BgfxDevice`, `tools/render_bench/check_backend.py` - `OKAY_RENDERER_ADAPTER=warp` (`DeviceOptions::softwareAdapter`: Windows' software Direct3D adapter, any other adapter refused), `test_okay_renderer_gl` on any backend (`OKAY_RENDERER_TEST_BACKEND`), the bench checked against the GL baseline; CI job "OkayRenderer on Windows (WARP)" (Direct3D 11 required, 12 not yet), run alone on a branch by a manual CI run with `pr_check_only` and `okayrenderer_warp`; never run yet
  - 38.13.15 Compute and indirect draws - `Render/OkayRenderer/Device`, `Render/OkayRenderer/bgfx/BgfxDevice` - compute programs, compute buffers (vec4 arrays, also per-instance data), indirect buffers, `Dispatch`, `SubmitIndirect`, `GetComputeCaps`; the base of culling on the GPU (stage 5)
  - 38.13.16 Occlusion culling - `Render/OkayRenderer/SceneRenderer` - the big items' distance drawn small each frame, read back without waiting (`Device::StartRead` / `FinishRead`), loaded into `OcclusionBuffer` (`LoadInverseDepth`); items hidden behind it left out of the colour pass; rests while it hides little (`OcclusionCulling`, `OcclusionMinItems`, `OcclusionRestFrames`)
  - 38.13.17 GPU shadow caster culling - `Render/OkayRenderer/SceneRenderer`, `assets/shaders/okr/cull.okayshader` - the sun's instanceable casters gathered once, culled per cascade in a compute pass that writes the indirect draws and the copies (`addInstance`), one indirect draw per mesh group and cascade (`GpuShadowCulling`, `GpuShadowCullMin`)
  - 38.13.18 Textures (compressed, cube, streamed) - `Render/OkayRenderer/Textures`, `Render/OkayRenderer/Device` - `Device::CreateTextureLevels` (RGBA8, RGBA16F, BC1-BC5, BC6H, BC7; 2D or cube; one level or the whole chain), `Caps::textureFormats` / `emulatedFormats` / `cubeFormats`; DDS pictures compressed on the device by the OpenGL renderer's rule (`gputex::Source`, `PlanUpload`; `PlanDdsUpload` completes short chains); `TextureStreamer`: partial mip residency planned per frame by `tex::StreamPlanner` from on-screen size, a memory budget and an upload cap (`OKAY_TEXTURE_STREAMING`, `OKAY_TEXTURE_STREAM_MB`, `OKAY_TEXTURE_STREAM_UPLOAD_MB`); tested on Linux / OpenGL only, geometry streaming planned only
  - 38.13.19 Temporal anti-aliasing and screen-space reflections - `Render/OkayRenderer/ScreenEffects`, `assets/shaders/okr/motion.okayshader`, `taa.okayshader`, `ssr.okayshader` - anti-aliasing mode TAA (default) / MSAA / edge smoothing / host / off (`SceneRenderer::Screen()`, `OKAY_ANTIALIAS`), TAA history per view; motion vectors from a second geometry pass (current vs previous view-projection and model matrix; GPU-skinned: last frame's joints too; CPU-deformed: last frame's vertex positions); Halton (2, 3) jitter; resolve with history reprojection, YCoCg neighbourhood clamp, off-screen rejection, sharpen; SSR ray-marched through the motion pass's distances, sharing lit's physically based environment weight (the split sum; a hit replaces lit's prefiltered environment term, a miss keeps it), blurred by roughness (half / quarter-size blurred copies chosen by the reflected cone's width) (on by default, `OKAY_SSR=0`); round 9: a history read between its texels counts less (`TaaSettings::subTexel`: the reprojection's filter loses detail there, which compounded into a blur on anything moving); tested on Linux / OpenGL only
  - 38.13.20 Volumetric fog and light shafts - `Render/OkayRenderer/VolumetricFog`, `assets/shaders/okr/volfog.okayshader`, `volfog_atlas.okayshader`, `volfog_apply.okayshader` - a froxel grid (32 x 18 x 48, exponential slices) filled in a compute pass (the scene's fog density, the fog colour, the sun through its shadow cascades with a Henyey-Greenstein phase, point / spot lights through their shadow tiles), integrated along the view rays in a second, copied into an atlas by an instanced draw from the compute buffer and applied by distance before the post chain; replaces lit's analytic fog where it runs, the analytic fog stays without compute (`OKAY_VOLUMETRIC_FOG=0`); tested on Linux / OpenGL only
  - 38.13.21 Physically based light - `Render/OkayRenderer/Pbr`, `Render/OkayRenderer/EnvironmentLight`, `Components/ReflectionProbe` - GGX / height-correlated Smith / Schlick metal-roughness shading for every light type in `lit.okayshader` (rectangle panels from a representative point), `MeshRenderer::roughness` (glTF's, as imported) or the Blinn-Phong exponent mapped to roughness, multiple-scattering energy compensation; cube render targets in `okr::Device` (`CreateCubeTarget`, `CubeFaceTarget`); image-based light baked on the GPU when the sky changes (`envlight.okayshader`: the sky into an RGBA16F cube, six prefiltered roughness levels, irradiance and mean in its last levels; the split-sum table on the CPU); the scene's light probes (`LightProbeGrid`) evaluated on the GPU for the diffuse ambient, and with `realtime` drawn on the GPU from captures of the scene when it changes (a budget per frame: dynamic diffuse GI); reflection probes (box-projected local cubes drawn from the scene on the GPU when they change, two per draw, blended by their boxes, the sky outside; their irradiance lights the diffuse in their box); the horizon AO applied in lit to the ambient light only; SSR's weight and subtraction following lit's PBR environment term; glTF import with exact roughness and 4 % F0
  - 38.13.22 Geometry streaming - `Render/OkayRenderer/SceneRenderer`, `Components/WorldStreamer` - the mesh cache's upload cap per frame (`MeshUploadCapBytes`), coarser LOD levels drawn while the full mesh waits, a memory budget with least-recently-used eviction (`MeshBudgetBytes`), a loaded cell's meshes uploaded before they are visible (`WorldStreamer::LoadedCellRoots`)
  - 38.13.23 Clustered lighting - `Render/OkayRenderer/SceneRenderer`, `assets/shaders/okr/cluster.okayshader` - the frame's lights sorted into 16 x 9 x 24 clusters by a compute pass, lit (`CLUSTERED`) looping over its pixel's cluster only: up to 1,024 lights a frame, 32 per cluster; the fixed list of 16 without compute (`ClusteredLighting`, `OKAY_RENDERER_CLUSTERS=0`)
  - 38.13.24 Ambient occlusion by horizons - `Render/OkayRenderer/PostPasses`, `assets/shaders/okr/gtao.okayshader` - the post chain's AO in the manner of ground-truth AO (two slices, six steps a side, the cosine-weighted visible arc above the motion pass's normals, closed form), temporal accumulation per view with disocclusion by distance, a surface-keeping blur; the old depth-only SSAO only with `OKAY_AO=legacy` (like-for-like with the old renderers); applied to the whole frame (lit's ambient term needs lit to read it); tested on Linux / OpenGL only
  - 38.13.25 Ray tracing - `Render/OkayRenderer/RayTracing`, `Render/OkayRenderer/SceneRenderer`, `assets/shaders/okr/raytrace.okayshader`, `assets/shaders/okr/rtresolve.okayshader`, `assets/shaders/okr/rtskin.okayshader` - hybrid ray tracing on every backend with compute (no DXR / Vulkan RT in bgfx): a two-level hierarchy (the physics `TriMesh` tree per distinct mesh, a binned-SAH tree over the objects, rebuilt only where something changed) packed into one compute buffer and walked without a stack; soft sun shadows from a cone of rays (hard at contact, softer with distance) replacing the cascades (and for see-through surfaces), ray-traced ambient occlusion, mirror reflections (also of objects off screen and of objects that cast no shadow; hits shaded with blended vertex normals, the base-colour picture from an atlas and the frame's first 16 lights), traced shadows for up to 4 spot / point lights instead of their tiles (`RayTracedLocalLights`), glossy reflections (a roughness cone, fading to the environment only when very rough), SSR first (the rays trace only SSR's misses), GPU-skinned meshes skinned and their trees refitted on the GPU for the rays (`rtskin`, `RayTracedGpuSkinning()`; the CPU path stays for meshes it cannot refit), instanced trace passes, a temporal denoise (reprojected history with neighbourhood clipping and disocclusion rejection, `RayTracedHistory()`) and a distance-aware 3 x 3 / 5 x 5 filter; on by default with compute and up to `RayTracingTriangleBudget()` triangles (`RayTracing()`, `OKAY_RAYTRACING=0`)
  - 38.13.26 Ray-traced global illumination - `Render/OkayRenderer/SceneRenderer`, `assets/shaders/okr/raytrace.okayshader` (MODE 4), `assets/shaders/okr/ddgi.okayshader`, `Render/LightProbes` - the scene's light-probe grid lit by rays every frame (Majercik et al. 2019's idea): each probe's 64 rays shaded with the sun, lights, emission and the probes' last light (bounces), blended into 8 x 8 octahedral irradiance and distance maps with hysteresis; buried probes turned off, probes nudged off near faces; lit reads 8 probes with a visibility test so light does not leak through walls; the volumetric fog scales its light by the probes; on with the rays (`RayTracedGI()`, `OKAY_RAYTRACED_GI=0`)
  - 38.13.27 Decals and richer material models - `Render/OkayRenderer/Decals`, `Render/OkayRenderer/Pbr`, `Components/Decal`, `Components/MeshRenderer` - decals projected in the lit program (base colour, normal, roughness; angle, far-end and distance fades; the 8 largest-looking; pictures in tiles of the light data picture); clear coat, cloth sheen (Charlie), subsurface (wrap and thickness), brushed highlights (anisotropic GGX along the mesh tangent), glow strength and glow in nits; glass (transmission: refraction of a copy of the opaque frame by Snell's law, Beer-Lambert absorption, blurred by roughness); decals in the light clusters (up to 256; the ranked 8 without compute); clear coat, sheen and anisotropy maps as 128 x 128 picture tiles; glTF KHR_materials_clearcoat / sheen / anisotropy / emissive_strength / diffuse_transmission / volume / transmission / ior imported with their textures; tested on Linux / OpenGL only
  - 38.13.28 Physical sky: atmosphere and volumetric clouds - `Render/OkayRenderer/Sky`, `assets/shaders/okr/atmosphere.okayshader`, `assets/shaders/okr/clouds.okayshader`, `assets/shaders/okr/sky.okayshader` - in the Procedural sky mode, Rayleigh and Mie scattering with an ozone layer over a round planet: a transmittance table, a multiple scattering table and a sky-view table drawn on the GPU when the atmosphere, the sun or the camera's height changes (Bruneton & Neyret 2008, Hillaire 2020), the sun's disc through the air, the same sky in the environment light; its air in the volumetric fog (aerial perspective) and the sun's colour through it; a volumetric cloud layer ray-marched at a quarter of the pixels from NoiseField noise textures (an equalised weather map: a cover of c covers c of the sky), lit with a two-lobe Henyey-Greenstein phase, a multiple-scattering approximation and the powder term, reprojected over frames, and a cloud shadow map (following the clouds' shapes) that darkens the sun's light on the ground and in the volumetric fog; the clouds drawn inside the frame depth-tested against the meshes (in front of far mountains) and into the environment light and reflections; the scene's cloud cover / density / scale / speed and its Realistic Sky, Sun Strength and Ground Colour (the editor's Sky panel, the `skyair` record) drive it; a settable sky clock for tests; on by default, `OKAY_ATMOSPHERE=0` / `OKAY_CLOUDS=0` go back to the gradient sky and the flat cloud layer; tested on Linux / OpenGL only
  - 38.13.29 Camera effects - `Render/OkayRenderer/PostPasses`, `Render/OkayRenderer/CameraEffects`, `Render/DofMath` - automatic exposure from a luminance histogram in compute with eye adaptation; physically based bloom (13-tap halvings with firefly weighting, tent build-up, energy kept); colour grading through a 3D look-up table (.cube or strip picture, set in the editor); depth of field from the lens (thin-lens circle of confusion) with bokeh; per-object motion blur from the motion picture (round 8: the sky moves with the camera's turning, `DrawSkyMotion`, for motion blur and TAA); film grain; lens flare (round 9, `flare.okayshader`: five ghosts magnified about the picture's centre and a halo ring from the light above a threshold at quarter size, and the sun's star while it is in front of the camera, its visibility from the depth picture; on by default, scene setting `lensFlare` / `lensFlareStrength`, editor Post-processing panel, switch "Lens flare"); each with a switch (`ScreenSettings::camera`, OKAY_AUTO_EXPOSURE / PHYSICAL_BLOOM / LUT / BOKEH / MOTION_BLUR / FILM_GRAIN / LENS_FLARE=0) and the old pass as its fallback (none for the flare); tested on Linux / OpenGL only
  - 38.13.30 Render scale and dynamic resolution - `Render/OkayRenderer/ScreenEffects`, `Render/OkayRenderer/SceneRenderer`, `assets/shaders/okr/taa.okayshader`, `assets/shaders/okr/sharpen.okayshader` - the frame drawn at 50-100 % of the output's width and height (`UpscaleSettings::renderScale`, `OKAY_RENDER_SCALE`) and brought to full size by TAA (its history at the output's size, a longer jitter cycle, each output pixel taking the jittered samples near it), material pictures read with a lower mip bias (`sampleBias`), an adaptive sharpening pass after it (`OKAY_SHARPEN`), and dynamic resolution (`RenderScaleController`: the scale follows a frame-time target with a dead band and a hold, `OKAY_DYNAMIC_RESOLUTION=<ms>`); the traced passes, their denoiser, SSR and the volumetric fog run at the drawn size
  - 38.13.31 Shadows: soft by distance, contact, stable, cached - `Render/OkayRenderer/SceneRenderer`, `Render/ShadowMath`, `assets/shaders/okr/lit.okayshader`, `assets/shaders/okr/gtao.okayshader` - soft shadows whose edge widens with the gap between caster and receiver (percentage-closer soft shadows: a blocker search through the compare samplers at seven depths, the mean penumbra from the blockers' spread, then a 32-tap filter sized by it; the sun's size from its Soft Edges, a lamp's radius from its own; receiver-plane depth per tap; round 6: the penumbra steps staggered per tap so the width follows the gap smoothly, the same metres on both sides of a cascade seam, a lamp's filter disc square to its ray), screen-space contact shadows from the sun and the two strongest shadowed local lights (round 6: a distance pre-pass and the screen-shadow pass `gtao` MODE 3 before the colour pass, this frame's, no lag), cascades tied to the world's texel grid with the 18 % blend (checked: a one-pixel camera move changes no pixel), the shadow cache (a cascade or a local tile drawn again only when its key, its matrices and every caster in it, changes); round 7: the contact shadows' distance pre-pass instanced (`lineardepth INSTANCED`) and their own temporal smoothing (`gtao` MODE 4: reprojected history, 3 x 3 clamp); round 8: contact shadows for the six brightest shadowed lamps (an RGBA32F screen-shadow picture, three lamps a channel as 8-bit parts of one whole number; two lamps in RGBA8 where RGBA32F cannot be drawn); `RendererSwitch::SoftShadows`, `ContactShadows`, `ShadowCache` (`OKAY_SOFT_SHADOWS`, `OKAY_CONTACT_SHADOWS`, `OKAY_SHADOW_CACHE`)
  - 38.13.32 Water - `Render/OkayRenderer/Water`, `Environment/WaterWaves`, `Environment/WaterShading`, `assets/shaders/okr/ocean.okayshader`, `caustics.okayshader`, `underwater.okayshader`, lit `WATER` - the Water component's surface drawn after the frame copy: the Spectrum style's FFT ocean (Phillips / JONSWAP, two cascades, 128 x 128 in compute; Gerstner waves summed per pixel without compute), refraction by Snell's law with Beer-Lambert absorption per channel, screen-space reflections then the environment or a probe, foam where the Jacobian drops and at the shore, caustics from the wave normals, the underwater view split exactly at the surface; round 6: an FFT ocean per distinct spectrum and time (up to 4) and a caustics tile per Water (2 x 2 atlas) so several waters a frame each get their own, the water's own motion in the motion picture for TAA; round 7: ray-traced reflections on water (a fifth traced record per pixel, lit `WATER 2`'s per-pixel normals for the mirror rays, raytrace `MODE 1 WATER`; no sampler added) and the water's motion drawn before motion blur so motion blur sees it; switches `ocean_waves`, `water_refraction`, `water_reflections`, `water_foam`, `caustics`, `underwater`; round 8: the waves' travelling pattern in the motion picture (`waves::PatternFlow`: the least-squares optical flow of the waves' slopes, exact for one wave, mixed with the mesh's own motion by its coherence); round 9: the foam's break-up pattern rides that pattern too (`u_waterFlow`; `OKAY_WATER_PATTERN_MOTION=0` turns both off)
- **Code:** `Render/OkayRenderer/OkayRenderer`, `Render/OkayRenderer/SceneRenderer`, `Render/OkayRenderer/RayTracing`, `Render/OkayRenderer/FramePasses`, `Render/OkayRenderer/EnvironmentLight`, `Render/OkayRenderer/ReflectionProbes`, `Render/OkayRenderer/Pbr`, `Components/ReflectionProbe`, `Render/OkayRenderer/PostPasses`, `Render/OkayRenderer/OkayRendererC`, `Render/OkayRenderer/bgfx/BgfxDevice`, `third_party/bgfx/CMakeLists.txt`, `Render/OkayRenderer/Decals`, `Render/OkayRenderer/Sky`
- **API:** `okr::OkayRenderer::Create`, `okr::OkayRenderer::RenderScene`, `okr::OkayRenderer::PresentScene`, `okr::PassOfView`, `okr::IndexCorners`, `okr::FromEnvironment`, `okr::Device`, `okr::CreateBgfxDevice`, `okr::CandidateOrder`, `okr::CheckCaps`, `okr::SceneRenderer`, `okr_create`, `okr_submit`, `okr_read_target`
- **Editor:** the Scene and Game views and camera stacks draw through it by default (4x MSAA, particles inside the frame, GPU skinning; the overlay names it "OkayRenderer: ..."); the console shows its choice once; `OKAY_RENDERER=legacy` for the old renderers
- **Docs:** `docs/rendering/okay_renderer.md`, `third_party/bgfx/README.okay.md`
- **Tests:** `okay_renderer` (headless: choice and fallback, the override, the container, the scene path on Noop, the C interface), `okay_renderer_gl` (OpenGL on Mesa under Xvfb: against the software renderer and the old GL renderer, lights, the sun's shadow, a picture, a transparent object; the sky, the post chain, MSAA, particles, local shadows, shading modes, a custom surface, statistics and the GPU timer against the old GL renderer), `okay_renderer_isolation` (no bgfx include outside the backend folder)
- **Status:** Partial - stage 3 on `claude2/okayrenderer-3`: OpenGL draws and is tested here (Mesa llvmpipe); all nine okay-render-bench scenes close to the old GL renderer's pictures; the one renderer (no fallback to the old renderers: its own software backend draws when no GPU starts; `OKAY_RENDERER=legacy` a temporary opt-in); instancing, index buffers, per-pass timing, window present (Linux / GL); Direct3D 11 / 12 compile with MinGW but were never run; the Direct3D 11 no-read-back path is a trial (`OKAY_RENDERER_DIRECT=1`), never run; Vulkan and Metal never run
- **Open:** run it on Windows (Direct3D 11 first) and check `OKAY_RENDERER_DIRECT=1`; no read-back on Linux (EGL vs the painter's GLX); speed at least the old GL renderer's on every bench scene; the plan after stage 3 (GPU culling, LOD, render graph, SSR, better AO, volumetric fog: `okay_renderer.md`); then delete the old backends and `OKAY_RENDERER=legacy` one release later (`okay_renderer.md`, "Deleting the old backends")
- **Related:** 38.1, 38.2, 38.3, 38.4, 38.5, 38.12, 2.1
- **Words:** bgfx, bx, bimg, OkayRenderer, okr, OKAY_RENDERER, graphics backend, Direct3D 11, Direct3D 12, Vulkan, OpenGL, Metal, Noop, shader binary, DXBC, render target, read-back
- **Seen as:** the 3D view draws with a different API than expected; OKAY_RENDERER does nothing; the overlay says "OkayRenderer: software"
- **Ask me like:** "Draw the scene with OkayRenderer on Vulkan"; "Why did OkayRenderer fall back to software?"

### 38.14 OkayRenderer shader pipeline (.okayshader to bgfx)
- **System:** Shaders
- **What:** Every engine shader written once in our own `.okayshader` language (a program form with vertex and fragment stages) and compiled by our own compiler to every backend bgfx drives, inside bgfx's own shader files; an on-disk shader cache that exported games carry; hot reload that swaps a program while the editor runs.
- **Parts:**
  - 38.14.1 Program language - `Render/OkayShader` (`oshader::CompileProgram`) - `program;` files: attributes (bgfx's names, per-instance `i_data`), varyings, vec4 / mat4 uniforms and arrays (indexes checked when compiling, or clamped), bgfx's own uniforms, `clip` / `color` / `fragcoord`, `sampleLevel`, `sampleBias`, compare textures and `sampleCompare` (shadow maps read with the hardware depth compare), compute programs (`compute(x, y, z)`, `buffer`, `indirect`, `drawIndexedIndirect`, `addInstance`, `globalId`), cube textures (`texture env cube;`, `sample` / `sampleLevel` with a direction), defines with dead-branch removal, `surface;` splicing a surface file into a program; GLSL (OpenGL 4.3 and ES 3.0), HLSL 5, MSL and SPIR-V per stage
  - 38.14.2 bgfx shader files - `Render/OkayRenderer/ShaderBinary` - writer and strict reader of bgfx's shader container (version 14) with bgfx's binding rules per target (Vulkan image 2 + t / sampler 18 + t, Direct3D registers, Metal `_mtl_u`)
  - 38.14.3 Per-target build - `Render/OkayRenderer/ShaderCompile` - `okr::BuildProgram` (glsl, spirv, msl here; dxbc through `D3DCompile` on Windows only), `CanCompileTarget`, `ShaderTargetFor`, `BackendShadersAvailable`, `ToProgramDesc` (`ProgramDesc::binaries`)
  - 38.14.4 Cache and hot reload - `Render/OkayRenderer/ShaderCache` - `ShaderCache` keyed by text, target and defines (damaged entries are misses), `Precompile` for export, `ShaderLibrary` (Poll, OnSwap, the last good program kept on a broken edit)
  - 38.14.5 Engine programs - `assets/shaders/okr`, `Render/OkayRenderer/EngineShaders` (embedded at build time; `OKAY_SHADER_DIR` copies win) - clear, UI, shadow depth (and alpha cutout), lit (the standard material, sun cascades, skinning, custom surfaces), post (hosts every post-chain pass), sky, particles, motion (motion vectors, normals for SSR), taa, ssr; terrain and water surfaces
  - 38.14.6 Export precompile and runtime cache - `Render/OkayRenderer/SceneRenderer` (`PrecompileScenePrograms`), `editor/BuildGame` - every scene program and the project's `.okayshader` surfaces built into the game's `data/ShaderCache`; the player reads it first (`SetRuntimeShaderCache`, read-only)
  - 38.14.7 Editor shader watch - `Render/OkayShader` (`oshader::ShaderFileWatch`) - the project's `.okayshader` files compiled again when saved, "[shader] reloaded" or the error in the Console (`OKAY_SHADER_HOT_RELOAD=0` off); pass programs and variants reload from `OKAY_SHADER_DIR`
- **Code:** `Render/OkayShader`, `Render/Spirv`, `Render/OkayRenderer/ShaderBinary`, `Render/OkayRenderer/ShaderCompile`, `Render/OkayRenderer/ShaderCache`, `assets/shaders/okr`
- **API:** `oshader::CompileProgram`, `oshader::ProgramOptions`, `okr::BuildProgram`, `okr::WriteShaderBinary`, `okr::ReadShaderBinary`, `okr::ShaderCache`, `okr::Precompile`, `okr::PrecompileScenePrograms`, `okr::SetRuntimeShaderCache`, `oshader::ShaderFileWatch`, `okr::ShaderLibrary`, `okr::ToProgramDesc`, `okr::BuildSceneProgram`, `okr::EngineShaderSource`
- **Editor:** the Console says when a project `.okayshader` file was reloaded or shows its error; Build (Windows standalone) precompiles the programs into `data/ShaderCache`
- **Docs:** `docs/rendering/okay_renderer_shaders.md`
- **Tests:** `okr_shaders` (every program and surface variant, SPIR-V checks with bgfx's bindings, containers read back, language rules, cache, hot reload), `okr_shaders_gl` (every program compiled and linked as GLSL 4.30 and ESSL 3.00 on Mesa, three drawn), `okr_shaders_bgfx` (every program and target through bgfx's own reader on Noop; clear and lit drawn by bgfx's OpenGL)
- **Status:** Partial - GLSL runs on Mesa (and through bgfx's OpenGL); SPIR-V passes our own checker but has never run (no Vulkan driver here); MSL passes our text checks only (no Mac); Direct3D bytecode can only be made on Windows and never has been (unverified); the scene path (38.13.5) draws with `lit.okayshader` on every backend
- **Open:** run Direct3D on Windows, Vulkan and Metal on real drivers; port area panels, light masks, spot / point shadow tiles, the shadow ring early-out and the shading modes into `lit.okayshader`
- **Related:** 38.8, 38.12.11, 38.13, 26.3
- **Words:** okayshader program, shader pipeline, bgfx shader binary, shader cache, hot reload, SPIR-V, MSL, HLSL, GLSL, DXBC, D3DCompile, precompiled shaders, shader variants, defines
- **Seen as:** a shader edit needs a restart; a backend has no shaders; an exported game compiles shaders at start
- **Ask me like:** "Add a vertex wobble to the lit program"; "Precompile the shaders for Windows"

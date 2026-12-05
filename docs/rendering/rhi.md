# RHI: the rendering hardware interface

> **What this is:** the design record of the RHI, the one set of calls every drawing backend implements, so a
> rendering feature is written once instead of once per renderer. Internal record, not a guide.
>
> **Direction (2026-12-05):** the owner asked for one rendering system on bgfx, OkayRenderer ([okay_renderer.md](okay_renderer.md)).
> When it draws everything, the RHI's GPU devices and the renderers on them are removed; until then this page stays true.
>
> **Status:** round 2 (2026-11-26, owner: "yes i want a custom one"). The core, the OpenGL, Software and Direct3D 11
> backends, the OkayShader bridge for unlit surfaces and Bloom without the post chain (OpenGL and Direct3D 11
> renderers) are in. The Direct3D 11 backend is compile-checked with MinGW only: unverified until it runs on Windows.
> Round 3 (2026-12-03) added the Direct3D 12 device (compile-checked with MinGW only, unverified). Round 4 (2026-12-04) moved
> the scene post chain onto the RHI (`rhi::PostChain`, one OkayShader source per effect; see "Round 4"). Round 5 (2026-12-04) added the
> Vulkan device and our own SPIR-V output (see "Vulkan"; compiled, never run: no Vulkan driver here). **On 2026-12-05 the Direct3D 12 and
> Vulkan devices were deleted**: no renderer used them, and OkayRenderer (bgfx) is the Direct3D 12 and Vulkan path
> ([duplicates_script_render.md](../status/duplicates_script_render.md)); their sections below are history. WebGPU is a later round. Code: `engine/include/okay/Render/RHI/`, `engine/src/Render/RHI/`.
> Tests: `rhi` (Software, headless; the HLSL rules as text), `rhi_gl` (OpenGL against Software, Xvfb), `rhi_d3d11`
> (Windows, WARP), `okayshader_spirv` (SPIR-V, headless).
>
> **Last checked:** 2026-12-05 (the Direct3D 12 and Vulkan device deletion); 2026-11-29 (repo paths, code names in backticks, `OKAY_*` variables and links checked against the tree; the text itself was not re-checked).

## Why

Before the RHI the engine had four 3D renderers (`GLRenderer`, `D3D11Renderer`, `D3D12Renderer`, the software
rasterizer) that share no interface: every effect (sky, shadows, bloom, SSAO, depth of field...) is written four times
and drifts (`docs/status/foundations_gap.md` row 8). The RHI is the layer under the renderers. Features move onto it one
at a time, each proved with a picture test, and each backend's own copy of that feature is deleted in the same change
(rules 19c and 19d: never two paths side by side).

## The API (`RHI/RHI.hpp`, namespace `okay::rhi`)

| Object | What it is |
|---|---|
| `Device` | Makes and destroys every resource, answers `GetCaps()`, runs command lists (`Submit`), reads textures back. `CreateSoftwareDevice()`, `CreateOpenGLDevice()`, `CreateD3D11Device(ID3D11Device*)`. |
| `SwapChain` | The picture shown in a window: `BackBuffer()` is a texture a render pass can draw into, `Present()` shows it. OpenGL: framebuffer 0 and a swap callback. Software: a texture the host reads. |
| `Buffer` | Vertex or index bytes (`BufferUsage`), optional initial data, `UpdateBuffer`. |
| `Texture` | 2D, `RGBA8`, `RGBA16F`, `RGBA32F` or `Depth`; sampled and/or a render target. Upload and read-back take rows bottom first. |
| `Sampler` | Filter (nearest, linear) and wrap (clamp, repeat). No mip levels yet. |
| `Shader` | One program for every backend: GLSL 1.20 text (OpenGL), HLSL shader model 4.0 text (Direct3D 11, rules below), the same program as two C++ functions (Software). It declares its vertex attribute names (location i), ONE uniform block (named fields at byte offsets) and named texture slots. |
| `Pipeline` | Shader + vertex layout (streams: stride and rate, per vertex or per instance; attributes: location, format, offset, stream) + topology + cull mode + blend state (separate colour and alpha factors, add, write mask) + depth state (test, write, compare). |
| `RenderPassDesc` | Colour and/or depth attachment, load op (load, clear, don't care), clear values. |
| `CommandList` | Recorded, then submitted: `BeginRenderPass`, `SetViewport`, `SetPipeline`, `SetVertexBuffer` / `SetVertexStream(stream, buffer, offset)`, `SetIndexBuffer`, `SetTexture(slot, texture, sampler)`, `SetUniforms(bytes)`, `Draw`, `DrawIndexed`, `DrawInstanced`, `DrawIndexedInstanced`, `EndRenderPass`. |

**Conventions** (OpenGL's, so the OpenGL backend converts nothing): clip space -w..w on all three axes, depth = z/w * 0.5
+ 0.5; window y goes up and texture row 0 is the bottom (NDC y = -1, v = 0, the first row uploaded); front faces are
counter-clockwise. A later Direct3D or Vulkan backend flips y in its viewport and remaps depth, not the features.

**Uniforms.** A shader has one uniform block described by `UniformField`s (name, type, offset). Fields follow the
HLSL constant-buffer rule (no field crosses a 16-byte boundary, a `mat4` starts on one); `ValidateShaderDesc` checks it,
so the same bytes become a D3D11 cbuffer or a Vulkan uniform buffer without change. OpenGL 2.1 has no uniform buffers
that we can rely on, so its backend calls `glUniform*` per field by name. `SetUniforms` copies the bytes into the command
list (the frame's uniform memory); explicit backends will copy that arena into a per-frame ring buffer.

**HLSL rules** (Direct3D 11; `ValidateHlslDesc` checks them as text on every platform, and the backend runs it before
`D3DCompile`): entry points `VSMain` and `PSMain`; vertex attribute location i is the input semantic `TEXCOORDi`; the
uniform block is a `cbuffer` at `register(b0)` with the same byte layout; texture slot i is `register(ti)` with its
sampler at `register(si)`; the vertex stage returns `rhiClip(clipPos)` as `SV_Position`. `rhiClip` comes from
`kHlslPrelude`, which the backend puts before each stage: it flips y and maps z from -w..w to 0..w. Texture rows are
stored as given (RHI row 0 = Direct3D row 0), so with that one flip texture coordinates, viewports (TopLeftY = the RHI's
y), `SV_Position` (= the RHI's fragCoord) and read-back need no change, and the RHI's counter-clockwise front faces are
Direct3D's clockwise ones (`FrontCounterClockwise = FALSE`).

**Validation.** The command list refuses mistakes while recording and `Submit` then refuses the list: a draw outside a
pass or without a pipeline, nested passes, sampling a texture that is the current pass's own attachment (a feedback
loop), a texture bound without a sampler. `Submit` also refuses a destroyed handle, an index or vertex read past the end
of a buffer, and a bad attachment. Handle ids are never reused, so a stale handle is caught, not aliased.

**State tracking and barriers.** The command list records a `Transition` (texture, new state: render target, depth
write, shader read...) whenever a texture's use changes. A transition asked for inside a pass is moved to just before
that pass begins (Direct3D 12 and Vulkan cannot change a state inside one). OpenGL and Software count and ignore them
(`Caps::needsBarriers` false); the Direct3D 12 backend turns them into resource barriers (Vulkan will too), checking the
device's last known state so a transition that is already true costs nothing.

**Lifetime.** `Device::Destroy(handle)` frees at once on backends with `Caps::framesInFlight` 1 (OpenGL, Software).
A backend that lets the CPU run ahead (Direct3D 12, Vulkan: 2 or 3 frames) keeps the resource until that many
`EndFrame()` calls have passed (tested with a stand-in device); Direct3D 12 then releases its objects once the GPU's fence
passes the last work that used them. `LiveResources()` counts what is alive, for leak checks;
the tests check it returns to 0. Destroying a swap chain's back buffer alone does nothing; it goes with its swap chain.

**Capabilities** (`Caps`): backend, device name, max texture size, texture slots, float render targets, depth textures,
32-bit indices, base vertex, instancing (one device draw for an instanced draw), whether barriers matter, frames in flight. Features ask before using something optional.

## Backends

| Backend | State | Mapping |
|---|---|---|
| Software | Round 1, done | Runs the lists on the CPU: homogeneous clipping on all six planes, 8 sub-pixel bits, edge functions with a top-left tie rule (two triangles sharing an edge never both draw a pixel: a blended full-screen quad must not add its diagonal twice), perspective-correct varyings, depth, GL-style bilinear sampling (texel centres at (i + 0.5) / size), blending in float with the destination read as 8-bit or rounded to half floats. It is the reference picture for the other backends. The software renderer's own rasterizer (`TriangleSpan.hpp`) was not reused: its float edge test draws shared edges twice, right for its opaque passes, wrong for blending. |
| OpenGL | Round 1, done | Shares `GLRenderer::LoadGL`'s entry points (no second loader; six optional ones were added). Buffer objects, 2D textures (sampler state applied when bound: GL 2.1 has no sampler objects), one program per shader with attribute locations bound by name, a cached framebuffer object per (colour, depth) pair, back buffer = framebuffer 0. Its own vertex array object when the context has them. `Submit` leaves GL in the state `GLRenderer` expects (no program, framebuffer 0, blend/depth/cull off, masks on, unit 0, the old vertex array object). `WrapGLTexture` lets an RHI pass draw into a texture the renderer made. Not yet: `glDrawElementsBaseVertex`, read-back of depth. |
| Direct3D 11 | Round 2, written; unverified | `RHI/D3D11Device.cpp`. Runs on the D3D11 renderer's own `ID3D11Device` and immediate context (it keeps a reference; no second device, no loader: `D3DCompile` from d3dcompiler, already linked). Buffers: default usage, `UpdateSubresource`. Textures: the views their use needs (SRV, RTV, DSV; a sampled depth texture is typeless R24G8); RGBA16F converted to and from halves (`tex::FloatToHalf`). Samplers: state objects. Shaders: VS + PS compiled at `CreateShader` (vs_4_0 / ps_4_0) and one dynamic constant buffer, written with `Map(WRITE_DISCARD)` before a draw when the uniforms changed. Pipeline: input layout + blend, depth-stencil and rasterizer state objects (Direct3D 11 returns the same object for an identical description, so there is no cache of our own). Render pass: `OMSetRenderTargets` + clears; shader inputs of the last pass unbound first. `Submit` saves the context state it touches (input assembler, shaders, b0, t0-t7, s0-s7, targets, blend, depth, rasterizer, viewport) and puts it back. `WrapD3D11Texture` uses a renderer texture. Swap chains are off-screen textures for now (as on Software). Xbox (UWP) has no run-time compiler: `CreateShader` fails there until RHI shaders go into the shader bundle. Compiles with MinGW win32 (rule 21a); not run on Windows yet: `rhi_d3d11` (Windows only, WARP) runs it in the windows-tests workflow. |
| Direct3D 12 | Deleted 2026-12-05 | Was `RHI/D3D12Device.cpp` (round 3); no renderer used it. OkayRenderer draws Direct3D 12 through bgfx. |
| Metal | Written 2026-11-30, not compiled (no Mac; owner: iOS is not compiled) | `RHI/MetalDevice.mm` for iOS (`docs/platform/ios.md`). MSL in every `ShaderDesc` (`mslVertex` / `mslFragment`, checked on every platform by `ValidateMslDesc`; OkayShader emits MSL), shared-storage buffers and colour textures, a 3-frame uniform ring (256-byte offsets), one pipeline state per (pipeline, colour format, depth), `rhiClip` flips y like Direct3D (front faces clockwise), the swap chain's back buffer is a texture drawn the right way up into the CAMetalLayer drawable at `Present`. The Apple-free tables (`RHI/MetalTables.hpp`) are tested on Linux (`rhi_metal_tables`). |
| Vulkan | Deleted 2026-12-05 | Was `RHI/VulkanDevice.cpp` (round 5, never run); no renderer used it. OkayRenderer draws Vulkan through bgfx with SPIR-V from our own writer (`Spirv.cpp`, kept). `rhi::SpirvStage` and the passes' SPIR-V have no reader now: next to delete. |
| WebGPU | Later | Close to Vulkan in shape; WGSL from OkayShader. Only if the web player comes back. |

## Shaders and OkayShader

OkayShader (`Render/OkayShader.hpp`) compiles one surface source to GLSL, HLSL and a CPU register program. Round 1
uses it directly: `ShaderFromSurface` (`RHI/SurfaceShader.hpp`) wraps an **unlit** surface in a mesh vertex stage and a
fragment `main`, so one `.okayshader` file draws on OpenGL (its GLSL) and Software (its CPU program); the uniform block
puts the time and each property in their own 16 bytes, the same slots as the HLSL cbuffer OkayShader emits. Lit
surfaces wait for lighting on the RHI.

**Pass shaders (round 4).** A full-screen pass is written as an unlit OkayShader surface that reads `uv` and samples its
textures; `ShaderFromPass` (`RHI/SurfaceShader.hpp`) puts it on the full-screen quad's vertex stage, so one source gives
the GLSL, the HLSL, the MSL and the CPU program the Software device runs. `oshader::CompileOptions::rhiRegisters` makes
the compiler write the HLSL and MSL with the RHI's binding rules (the property cbuffer at `b0`, texture i at `t i` with its
own sampler at `s i`); GLSL and the CPU program are the same either way. Uniform block: the time at byte 0, property i
at byte 16 + 16 i. The post chain and the bloom pass use it (`RHI/PostChain.cpp`); their hand-written GLSL / HLSL / MSL /
C++ twins are deleted. No `stage vertex { }` syntax was needed: every pass so far uses the same quad.

**SPIR-V (round 5).** OkayShader also writes binary SPIR-V (`Compiled::spirvPass`, `spirvSurface`): a whole fragment stage per
host, because a binary module cannot be pasted together like text. The vertex stages (full-screen quad, surface mesh) and the
hand-written RHI shaders (particles, pixel blit, the test shaders) are built in C++ with `rhi::SpirvStage`, the twin of their
GLSL / HLSL / MSL text. See "Vulkan".

The 2D `platform::Painter` (UI) stays separate. It could later sit on the RHI (its OpenGL painter is quads, a texture
atlas and scissors: a pipeline, a dynamic vertex buffer and `SetViewport`), once the RHI has scissor rects and dynamic
buffer rings; that would also give the UI a Direct3D path for free.

## Migration order

Each step moves one feature, adds its picture test (the old output against the RHI output, on every backend that had
it), and deletes the replaced per-backend code in the same change.

| # | Feature | Picture test | State |
|---|---|---|---|
| 1 | OpenGL Bloom without the post chain (bright pass, 2 blur rounds, additive composite) | `rhi_gl`: the renderer's frame equals the RHI OpenGL bloom pixel for pixel, and the Software device's bloom within 3/255 | **Done (round 1).** `kBrightFrag`, `kAddFrag`, their programs, uniforms and `EnsureBloomTargets` deleted from `GLRenderer`. Before deleting, the same test run against the old code gave 0 differing pixels. |
| 2 | Direct3D 11 backend; Bloom without the post chain on it | compare D3D11 against Software on Windows (not run yet) | **Written (round 2), unverified.** The D3D11 renderer had no Bloom without the post chain (View > Lighting "Bloom" did nothing there unless the scene's post chain ran), so there was no copy to delete: it now runs `rhi::BloomPass`, the same pass as OpenGL. Its bloom inside the post chain moved with step 3. |
| 3 | The rest of the full-screen passes: SSAO estimate / blur / multiply, the post chain (downsample, uber, DoF, edge smoothing) on OpenGL and Direct3D 11 | each effect OpenGL against Software (`rhi_gl`), and against Direct3D 11 / 12 on WARP (`rhi_d3d11`, `rhi_d3d12`); the OpenGL renderer's frames old against new (`bench_gpu_frame --dump`) | **Done (round 4)** on OpenGL; Direct3D 11 compile-checked only. `rhi::PostChain`; see "Round 4". |
| 4 | Sky pass (procedural) | old vs RHI per backend; Software against OpenGL within a tolerance | round 3 |
| 5 | Shadow depth passes (depth-only pipelines, viewport per cascade) | depth atlas compare | round 3 |
| 6 | Unlit then lit mesh pass (lighting uniforms as a block, then the main shader) | the existing `okayshader_gl` scenes, renderer vs RHI | round 3-4 |
| 7 | Software renderer onto the RHI Software backend (its own rasterizer then deleted, after its look is matched) | `software_renderer` goldens | round 4 |
| 8 | Direct3D 12 backend; `D3D12Renderer` deleted | Windows | round 4 |

The Software renderer's own post passes (`SoftwareRendererPost.cpp`: bloom as a 4x box downsample and box blurs, a
G-buffer hemisphere SSAO, its own FXAA) are a different look from the GPU chain, and the RHI's Software device runs the
chain about 130 times slower than they run (round 4 numbers below); they stay until step 7, when the software renderer
moves onto the RHI and the owner chooses one look. Its uber maths (`ScenePostColor`) already equals the chain's uber pass
(test `software_scene_post`).

## Round 1 status

- Done: the API above; Software and OpenGL backends; `ShaderFromSurface`; `BloomPass` used by `GLRenderer`;
  tests `rhi` (device, upload/read-back, layout rules, validation, transitions placed before passes, every pixel of a
  tiled surface drawn exactly once, exact triangle coverage, blending maths, write mask, depth order, culling, indexed
  U16/U32 equal to expanded draws, out-of-range index refused, the test scene against `tests/golden/rhi/software_scene.png`,
  OkayShader surface colours, bloom properties, swap chain, lifetime) and `rhi_gl` (the same scene on OpenGL against
  Software, an OkayShader surface on both, and the Bloom equality above).
- Not yet: lines and strips, scissor, mip levels, multisampled targets and resolve, more than one colour attachment,
  base vertex on OpenGL, depth read-back on OpenGL, texture copies, compute.
- Unverified: any real GPU (the GL tests run on Mesa's llvmpipe under Xvfb), Windows (the files compile with MinGW
  `-fsyntax-only`), Direct3D.

## Round 2 status

- Done: `ShaderDesc::hlslVertex` / `hlslFragment`, the HLSL rules and `ValidateHlslDesc`; the Direct3D 11 backend
  (`CreateD3D11Device`, `WrapD3D11Texture`); the bloom pass's HLSL (the GLSL line for line); the D3D11 renderer runs
  `rhi::BloomPass` for Bloom without the post chain, on its own device (its resolve texture became a render target too,
  so the glow is drawn onto it). Test `rhi`: the HLSL rules (each one refused when broken), the prelude, a stand-in
  device that refuses HLSL breaking the rules runs the whole bloom pass, and no D3D11 device or wrap off Windows.
- Unverified: everything Direct3D 11. It compiles with MinGW (`x86_64-w64-mingw32-g++-win32 -fsyntax-only`, also with
  `OKAY_XBOX_UWP`); no HLSL was compiled and nothing was drawn. The first Windows run should compare the D3D11 bloom
  against the Software device's, as `rhi_gl` does for OpenGL.
- Not done: scissor, mip levels and texture copies (nothing moved so far needs them); OkayShader pass shaders (one
  source for GLSL, HLSL and the CPU program, so the hand-written twins in `BloomPass.cpp` go; done in round 4); HLSL for OkayShader
  surfaces (`ShaderFromSurface`: its property cbuffer is at b4 with its own layout, the RHI has one block at b0);
  a real Direct3D 11 swap chain (DXGI, a window).

## Upgrade round (wave 1A: measure GPU frames, cheaper mesh path)

- Step 1, measurement. `Debug/GpuTimer` and `Debug/RenderStats` are now fed by the renderers. `GLRenderer` and
  `D3D11Renderer` bracket each `RenderToPixels` with `RenderFrameMarks` and scope the passes (Shadows, Sky, Meshes,
  Post, Readback). Counted per frame: draws and triangles, buffer uploads and bytes, per-object constants set,
  program / material / base-texture switches, read-backs. `TimestampGpuTimer` is the shared ring of timestamp frames,
  read a frame or more later and never waited for; `GLRenderer::HardwareTimer()` (GL 3.3 or `GL_ARB_timer_query`,
  written from the GL 3.3 specification's timer queries) and `D3D11Renderer::HardwareTimer()` (`D3D11_QUERY_TIMESTAMP`
  inside `D3D11_QUERY_TIMESTAMP_DISJOINT`, from Microsoft's public Direct3D 11 documentation) sit on it. RHI devices
  count draws, pipeline binds, uploads and read-backs into the same statistics (`Device::CountDraw` and friends).
  `tests/bench_gpu_frame.cpp` renders four fixed scenes through `GLRenderer`; the `gpu_frame_bench` test fails when a
  count goes above `tests/gpu_frame_bench_baseline.txt`. Times are reported, never gated.
- Step 2, static batches kept. `Visibility` merged every static batch again each frame into new arrays, so the GL
  buffer cache re-uploaded them (static600: 2 to 4 uploads, 0.6 to 1.2 MB a frame). A batch is now kept while its
  members, mesh arrays, sampled contents and transforms stay the same (exact contents checked about once a second);
  a change merges it again into the same `Mesh`. static600: 0 uploads, same picture.
- Step 3, GL mesh path. Items come in `optimize::DrawOrder` (PlanBatches' rules, now shared): opaque grouped by program,
  material and mesh, then front to back; transparent last, back to front (opaque order kept while flat ground shadows
  are drawn). `GLRenderer` skips per-object constants that did not change (matrices always sent), and draws static
  meshes through an index buffer over de-duplicated vertices (bit-for-bit the same values, so the same picture).
- Numbers (bench_gpu_frame, 320x180, Mesa llvmpipe under Xvfb, before step 1 behaviour -> after step 3):

  | scene | constants | material switches | texture switches | uploads/frame | CPU ms | GPU ms |
  |---|---|---|---|---|---|---|
  | cubes400 | 11151 -> 1989 | 400 -> 9 | 1 -> 1 | 0 -> 0 | ~111 -> ~62 | ~112 -> ~61 |
  | static600 | 1710 -> 1644 | 4 -> 4 | 1 -> 1 | 2-4 (0.6-1.2 MB) -> 0 | ~60 -> ~42 | ~58 -> ~41 |
  | textured240 | 6960 -> 1224 | 240 -> 4 | 240 -> 4 | 0 -> 0 | ~39 -> ~22 | ~39 -> ~20 |
  | glass60 | 1588 -> 328 | 61 -> 61 | 1 -> 1 | 0 -> 0 | ~34 -> ~21 | ~35 -> ~21 |

  Draw counts did not change (cubes400 1551, static600 1614, textured240 960, glass60 64). llvmpipe is a software GL:
  its "GPU" is the CPU and `RenderToPixels` waits for it, so CPU ms and GPU ms are about equal and are not
  graphics-card numbers; the machine was shared with another build, so times are rough (about +-20 percent).
  Much of cubes400's time gain is front-to-back order letting llvmpipe skip hidden pixels.
- Pictures: identical (frame hash) for static600 and textured240; glass60 changed on purpose (back to front, test
  `gl_draw_order`); cubes400 differs in 1 pixel of 57600, a tie between two surfaces at exactly the same depth (a box
  resting on the ground), which the new opaque order resolves the other way.
- Unverified / not done: everything Direct3D 11 is compile-checked with MinGW only (its timer, counters, and the new
  item order it walks); no real GPU was used. Not done: indexed buffers and redundant-constant skipping in
  `D3D11Renderer` (its per-object constant buffer also carries the lights, so it is rewritten whole each draw); skipping
  repeated texture binds and `glTexParameteri` calls in GL; uniform blocks (GL 3.1) for the per-object constants;
  shadow-pass casters are still drawn one by one (not batched); the editor's "GPU ms" still shows CPU wall time
  (wiring `HardwareTimer` into the editor and player is presentation work, `editor/main.cpp` / `player/PlayerRun.cpp`).

## Presentation

How a finished 3D frame reaches the screen (2026-12-03, branch `local/render-present`). Before: every GPU frame was read
back (`glReadPixels` + a row flip on the CPU, or a D3D11 staging copy), then uploaded again into the 2D painter's texture:
two full-frame copies through the CPU per frame.

- OpenGL, now: the renderer's hidden context is made with `GLAttributes::shareWith` = the GL painter's window
  (`Painter::GLShareWindow`), so the two contexts share textures (OpenGL 3.3 core specification, appendix D). Per frame the
  host takes a fence from the painter (`Painter::GLFence`), `GLRenderer::RenderToGLTexture` waits for it on the GPU, draws
  the frame and blits it, rows flipped, into the painter's view texture (`Painter::GLTextureName`), then makes its own fence,
  which the painter waits for on the GPU (`Painter::GLTextureWritten`). Copies through the CPU: none; one GPU blit. Pixels
  equal the read-back path's exactly (test `gl_painter`). Hosts: the editor's views (`Render3DTexture`) and the player's
  single-camera frame. The player uses the OpenGL painter whenever OpenGL draws its 3D (Linux; Windows with "OpenGL only").
- Still read back: camera stacks (composited on the CPU), the colour vision filter (a CPU pass), a camera that also writes
  a render texture, thumbnails and screenshots; the software painter; a driver that refuses to share (the context is then
  made unshared, as before) or a direct frame that fails (the host goes back to the read-back path and logs it).
  `GLRenderer::PixelReadbacks` and `SharedTextureFrames` count both kinds of frame.
- Direct3D 11 (2026-12-03, branch `local/render-d3d`): a Direct3D 11 painter. `okay::platform::CreateD3D11Painter` makes its own
  device (hardware; `CreateD3D11PainterOffscreen` can take WARP, Microsoft's software rasteriser, for tests) and presents through
  `okay/Render/D3D11Present.hpp`'s `D3D11SwapChain`, the one flip-model swap chain (HWND or CoreWindow; the Xbox presenter is built
  on it), resized with the window. Its drawing is two shared pieces, no second copy: `TrianglePainter`
  (`engine/src/Platform/TrianglePainter.hpp`: every primitive as device-pixel triangles with the software painter's rules, batched by
  state; moved out of `GLPainter.cpp`, which still has its own copy until it moves onto it, see "not done") and `okay::D3D11Draw2D`
  (`okay/Render/D3D11Draw2D.hpp`: shader, state objects, buffers, RGBA8 textures and targets, a staging read-back; moved out of
  OkayUI's Direct3D 11 render backend, which now draws with it, its HLSL in `Render/D3D11Hlsl.hpp`). `D3D11Renderer::InitShared`
  builds the 3D renderer on the painter's device (`Painter::D3D11Device`); per frame the host takes `Painter::D3D11Texture(t)`
  (the painter draws what it queued first, so last frame's draw of `t` goes before it is overwritten), calls
  `D3D11Renderer::RenderToTexture` into it and `Painter::D3D11TextureWritten(t)`. Both use the device's one immediate context, so the
  GPU keeps them in order with no fence; `RenderToTexture` saves and restores the context state, and the painter sets its whole
  pipeline at every batch. Copies through the CPU per frame: none (before: a staging copy and `Map` read-back, then
  `UpdateTexture`, which is two full-frame copies through the CPU). Hosts: the Windows player picks the Direct3D 11 painter when
  Direct3D 11 draws its 3D (Build Settings > 3D renderer not "OpenGL only" or "software"; `OKAY_OWN_PAINTER=opengl` or `software`
  keeps those painters) and draws its single-camera frame straight into the painter texture, with particles inside the frame
  (`SetDrawParticles`); the Windows editor takes it first for its main window and `g_d3dDirect` is on again (the views'
  `Render3DTexture`). Fallbacks kept: no Direct3D 11 painter (the software painter in the player; the window made again with a GL
  pixel format for the OpenGL painter in the editor); a direct frame that fails (the read-back path, logged); camera stacks, the
  colour filter, render-target cameras, thumbnails and Direct3D 12 still read back. A window that carries a GL pixel format is
  never given the flip-model swap chain (the hosts make it without one). Tests, Windows only, on WARP (no graphics card needed):
  `rhi_d3d11` (the RHI's Direct3D 11 device draws `rhi_gl`'s scenes, instancing and particles, against Software with `rhi_gl`'s
  tolerances; instanced equals separate draws exactly), `d3d11_renderer` (a fixed scene against the software renderer,
  `RenderToTexture` equals `RenderToPixels` pixel for pixel, particles depth-tested in the frame), `d3d11_painter` (the painter
  against the software painter, the direct 3D frame equals the read-back one pixel for pixel, a window swap chain when the machine
  gives one). They are registered for WIN32 builds only, so `.github/workflows/windows-tests.yml` cross-compiles and runs them;
  until it has run them, everything Direct3D 11 here is compiled with MinGW only and UNVERIFIED on Windows. Not done: the
  OpenGL painter moving onto `TrianglePainter` (`GLPainter.cpp` was off limits to this branch; the change is prepared and its copy is
  marked `dup-allow` until then); the launcher and other apps keep the OpenGL painter (`OKAY_OWN_PAINTER=direct3d11` picks the
  Direct3D 11 one in any app); the Xbox overlay still draws with its own presenter path.
- Direct3D 12: still read back (no Direct3D 12 painter), but without a full GPU wait per frame since round 3 (below).

## Particles round (wave 2: instancing, particles inside the 3D frame)

- Step 1, instancing. A vertex layout has up to `kMaxVertexStreams` (4) streams, each with a stride and a rate
  (`InputRate::PerVertex` or `PerInstance`); an attribute names its stream. `SetVertexStream(stream, buffer, offset)` binds
  one (`SetVertexBuffer` is stream 0; a per-instance stream's offset also picks the first instance, because OpenGL 3.3
  has no base instance). `DrawInstanced` / `DrawIndexedInstanced` draw n copies; the result is defined as n separate
  draws in instance order. `Caps::instancing`, `Stats::instances`, `Device::CountDraw(count, instances)` (the frame's
  render statistics count every instance). Validation: a stream out of range, an attribute past its stream's stride,
  `stride` disagreeing with `streams[0]`, a stream the pipeline reads with no buffer, and an instance read past the end
  of its buffer are refused. `Device::UpdateBufferDiscard` writes the start of a buffer and drops the rest, for data
  rebuilt every frame (OpenGL: `glBufferData` "orphaning" then `glBufferSubData`; Direct3D 11: `Map(WRITE_DISCARD)` of a
  `BufferDesc::dynamic` buffer, now `D3D11_USAGE_DYNAMIC`).
  - Software: per-instance streams read at the instance number, instances drawn in order.
  - OpenGL: `glVertexAttribDivisor` + `glDrawArraysInstanced` / `glDrawElementsInstanced` (GL 3.3, or
    `GL_ARB_instanced_arrays` + `GL_ARB_draw_instanced`; a loaded pointer alone is not trusted, `gl_render::ContextHas`
    checks the version or the extensions). Without them (`Caps::instancing` false, or `GLDeviceOptions::noInstancing` in
    the tests) the device loops the instances itself: per-instance attributes become constant attributes
    (`glVertexAttrib4fv`) read from a CPU copy of the buffer, one draw each; same picture. Divisors go back to 0 after
    `Submit`.
  - Direct3D 11: per-instance input elements (`D3D11_INPUT_PER_INSTANCE_DATA`, step rate 1) in the stream's input slot,
    every stream bound with one `IASetVertexBuffers`, `DrawInstanced` / `DrawIndexedInstanced`; the saved context state
    now covers all four vertex buffer slots. Compile-checked with MinGW only.
  - Metal (not compiled here): `Caps::instancing` false and instanced draws refused; per-instance streams not written.
- Step 2, particles. `rhi::ParticlePass` (`RHI/ParticlePass.hpp`): per particle one 52-byte `ParticleInstance` (centre,
  half size, stretch vector, rotation, picture rectangle, RGBA8 colour); all of a frame's systems in one reused dynamic
  buffer uploaded once; one `DrawIndexedInstanced` per batch (one batch per Particle System: its picture and blend). The
  vertex stage turns the corners to face the camera (right and up from the view-projection matrix,
  `ParticleView::FromCamera`); Stretch mode lays the quad along the velocity (length 1 + stretchScale x speed half sizes,
  as the player's streaks). Depth test on against the frame's own depth buffer, depth writes off; alpha batches sorted
  back to front on the CPU with reused index and key buffers, additive batches not sorted, batches drawn far to near.
  No picture: the soft puff (core to 0.625 of the quad, a third of the alpha out to its edge: the player's two circles).
  GLSL, HLSL and the C++ twin in one file. Pictures are the renderers' own cached textures (`WrapGLTexture`,
  `WrapD3D11ShaderView`; the GL renderer puts the picture's own filter and wrap back afterwards with
  `gl_render::ApplyTextureSampling`, shared with its upload code). The renderers' scene targets are wrapped with
  `WrapGLFramebuffer` / `WrapD3D11Targets` (colour and depth handles that only go together), so the pass draws INSIDE the
  multisampled frame after the meshes and before the post chain; in the HDR chain the colours are made linear.
  `GLRenderer::SetDrawParticles(true)` / `D3D11Renderer::SetDrawParticles(true)` turn it on; off by default, because the
  player and the editor still draw particles themselves (the player's switch is the coordinator's, after the
  presentation branch merges). `GLDevice` no longer makes GL calls for resources freed after `AbandonGLDevice` (a
  renderer destroyed without its context used to delete its RHI bloom resources with no context current).
- Tests: `rhi` (an instanced draw equals the separate draws byte for byte, indexed and not; the layout and draw
  validation; the particle pass instanced = one draw per particle byte for byte; the puff in front of a wall has its
  colour, the one behind it leaves the wall untouched; the near particle given first is blended over the far one
  (the hand-computed right order matches, the wrong order does not); additive glows add; the quad's size and the stretch
  against the projection worked out in the test; a scene's systems gathered, an inactive one left out) and `rhi_gl`
  (on OpenGL: instanced = separate draws = the fallback, exactly; OpenGL against Software within a small tolerance; the
  particle scene the same way, with one upload a frame; `GLRenderer` with `SetDrawParticles`: the front puff covers the
  box, the one behind the box leaves every pixel as it was, 15 particles in 3 draws, the upload counted in the render
  statistics).
- Step 3, numbers (`bench_gpu_frame`, 320x180, Mesa llvmpipe under Xvfb: a software GL, its "GPU" is the CPU; the
  machine was shared with another build, so times are rough):

  | scene | particles | particle draws | uploads (bytes) | frame ms without / with particles | particle pass CPU ms | player's CPU steps ms |
  |---|---|---|---|---|---|---|
  | particles10k | 10 000 | 10 | 1 (520 000) | ~20 / ~34 | ~0.6 | ~0.8 |
  | particles100k | 100 000 | 10 | 1 (5 200 000) | ~22 / ~131 | ~8 | ~7.3 |

  "Particle pass CPU ms" is gathering, sorting, the one upload and recording (no driver work). "Player's CPU steps" is
  the player's current path for the same particles without its drawing: the half-resolution software depth pass
  (`FillOcclusionDepth`), projection, occlusion test and sort. The player then makes one or two 2D painter quads per
  particle (10 000 to 200 000 painter calls a frame), which the benchmark cannot time without a painter: that path costs
  more than the column says. The frame time "with particles" is mostly llvmpipe rasterizing the quads on the CPU (100 000
  blended quads); on a real GPU that part runs on the graphics card (not measured here). The other four scenes' counts
  did not change (the switch is off for them).
- Simulation stays on the CPU (`ParticleSystem::Update`). Moving it to the GPU needs, on OpenGL, transform feedback
  (GL 3.0: a vertex program that writes the next state into a second buffer, ping-ponged, with emission and death as a
  free list or a fixed ring) or compute shaders (GL 4.3, not on the GL 3.3 minimum); on Direct3D 11 a compute shader
  with an append/consume buffer and `DrawInstancedIndirect`. The RHI has none of these yet: it needs compute pipelines,
  storage (UAV / SSBO) buffers, buffer barriers in the command list, and indirect draws, plus GPU twins of the modules
  (noise, orbit, vortex, terrain collision reads the height field, gradients and curves as small textures). Not started.

## Round 2E (editor GPU particles, one OpenGL loader, painter resize)

- Editor particles. The editor's Scene and Game views on OpenGL now draw particles the way the player does (round 1):
  `Render3DTexture` turns on `GLRenderer::SetDrawParticles`, and when the OpenGL renderer drew the view (straight into the
  view's painter texture, or read back) the view skips its CPU billboard loop and asks `SceneHasOverlayNeedingDepth(scene, true)`,
  so the half-resolution software depth pass runs only for lines and trails. Camera stacks (`Render3DPassPixels` turns the switch
  off: they are composited on the CPU), Direct3D 11 (the other agent's branch switches it), Direct3D 12 and the software renderer
  keep the CPU billboards. The camera preview and the Animation preview, which also go through `Render3DTexture`, now show
  particles drawn by the renderer as well. The 2D view's particle circles are not a renderer path and stay as they were.
  Test `gl_painter`: on a context that shares with the painter, `RenderToGLTexture` with the switch on draws 10 particles in
  2 draws, the front puff covers the box, the hidden one leaves every pixel as it was, nothing is read back; and a source check
  of `editor/main.cpp` (the switch, the flag, the depth-pass call and the skipped loop).
- One OpenGL loader. `okay/Render/GLFunctions.hpp` (header only, `okay::glfn`): one table of entry points, each marked with the
  users that cannot start without it (the 3D renderer, the painter, OkayUI's backend), and `LoadFunctions`, which loads all of
  them for everyone, falls back to the ARB names for the three instancing calls, and keeps `glFenceSync` only on OpenGL 3.2+ or
  ES 3.0+ (the renderer used to refuse fences on ES; ES 3.0 has them). `GLRenderer::LoadGL` (and so the RHI OpenGL device),
  `GLPainter.cpp` and `OkayUIRender_GL.cpp` use it; their three tables and loaders are gone. Pointers carry the Windows
  calling convention (`OKAY_GLAPI`, `__stdcall`), which the renderer's and OkayUI's tables lacked (no effect on x64).
- Painter resize bug. Found: not the second context. Mesa's software GL on X11 without DRI3 (llvmpipe under Xvfb) takes a
  window's new size only at a buffer swap: it asks the X server at the first use after a swap. A frame that ends in a read-back
  instead of `Present` used that up, so the first frame after a later resize was drawn and read back at the old size (the rest
  zeros). The round 1 test's timing loop ended in a read-back, which is why it looked tied to the renderer. Fix: the painter's
  window `Clear` checks, when the window size changed, that the cleared corner pixel of the new size has the clear colour and
  the pixels just past it do not; if not, one swap (it shows the last frame again) and the clear again. Cost: a 2x2 read-back
  on frames where the size changed. Test `gl_painter`: grow after a frame with no swap (failed before: corner 0, 76800 of 97100
  pixels cleared), then shrink.
- Run here (Mesa llvmpipe, Xvfb): `gl_painter`, and the tests listed in the round report. Not run: Windows (WGL) and any real
  GPU; the editor was compile-checked only (its source check runs in `gl_painter`).

## Direct3D 12 (round 3, 2026-12-03, branch `local/render-d3d12`)

> History: the RHI device described here was deleted on 2026-12-05 (unused). The Direct3D 12 *renderer* parts stay.

- The RHI device, `RHI/D3D12Device.cpp` (`CreateD3D12Device(ID3D12Device*, ID3D12CommandQueue* or null)`). Same HLSL and rules as
  Direct3D 11, compiled as shader model 5.0. The pieces the two Direct3D devices share (HLSL compile, DXGI formats, blend and
  compare mappings, pixel conversions) moved to `RHI/D3DShared.hpp`, and the per-draw stream and index checks to
  `BackendTables.hpp` (`CheckDrawStreams`, `IndexRangeFits`), one copy for both.
  - Frames in flight: 3 slots, each with a command allocator, an upload ring (1 MB pages, persistently mapped; uniforms,
    dynamic buffers, texture and buffer uploads; uploads over 4 MB get their own buffer, released after the frame) and
    shader-visible descriptor heaps (4096 shader views, 1024 samplers per page), and the fence value signalled after the
    slot's last work. `EndFrame()` sends the open command list, signals, takes the next slot and waits only if that slot's
    fence value is not reached yet (`Stats::frameWaits`); then it resets the slot. `Device::FrameEnding()` is the new hook
    that `EndFrame()` calls for this. `Stats::cpuWaits` counts every wait (frame slots and read-backs).
  - One command list, open while a frame records: `Submit`, uploads and copies record into it; it is sent at `EndFrame`,
    `ReadTexture` (which then waits for it: the one wait a read-back needs) and `Present`.
  - Root signature, made once for the RHI's binding model: b0 = root constant buffer view (the draw's uniform block copied
    into the upload ring, 256-byte aligned), a table of 8 shader views (t0-t7) and a table of 8 samplers (s0-s7), all
    stages; an empty slot holds a null view and a point/clamp sampler. Textures and samplers have CPU-side descriptors,
    copied into the frame's heap when a draw's bindings changed.
  - Pipelines: one PSO per distinct (pipeline description, colour format, depth format), cached by those bytes; two RHI
    pipelines with the same description share it (`D3D12PipelineStates(dev)` counts them). `CreatePipeline` makes the
    RGBA8 one at once, so a bad input layout fails there as on Direct3D 11; other target formats at first use.
  - Buffers: default heap, uploads through the ring with `CopyBufferRegion`. Dynamic buffers live in the ring itself:
    `UpdateBufferDiscard` writes a fresh range and draws read it there; a CPU copy writes it again the first time a later
    frame uses it. Buffers decay to COMMON after each `ExecuteCommandLists` (Microsoft's implicit transition rules), so
    their state is tracked per command list; textures' states are tracked across lists, and each recorded transition or
    use becomes a barrier only when the state really changes.
  - Destroy: kept for 3 `EndFrame` calls (as before), then the Direct3D objects wait in a list tagged with the fence value
    of the last work that may use them.
- `D3D12Renderer` (the scene renderer, still its own device and HLSL) runs on the same kind of ring. Before, a frame waited
  for the whole GPU once at its end (read-back) and again mid-frame for every texture upload, for a vertex buffer that grew
  and for a target or shadow-map resize. Now: texture uploads are recorded at the start of the frame's own list (the
  upload buffer is released after the frame), grown buffers, old targets and old shadow maps are released once their
  frame's fence passes, and the only waits are a frame slot that is still busy 3 frames later and the read-back. The
  read-back is a ring of 3 buffers per stream: `SetReadbackStream(id)` (as Direct3D 11's) returns the newest finished frame
  without waiting for the one just sent; the player's single-camera frame uses it (camera stacks stay synchronous); the
  synchronous read-back waits once, for its own frame. A side effect fixed on the way: a vertex buffer that grew used to be
  released while the frame's unsent list still drew from it. `CpuWaits()` / `FullGpuWaits()` count the waits.
  `HardwareTimer()`: timestamp queries in a query heap at the frame's and passes' edges (Shadows, Meshes, Readback), resolved
  into a read-back buffer at the end of the frame and read once its fence passes (`TimestampGpuTimer`); the render
  statistics count draws, uploads, constants and read-backs. Output: the same draws in the same order, so the same
  pixels (a stream returns an earlier frame by design).
- Waits per frame, Direct3D 12 renderer: before, 1 full wait at the end plus 1 per texture uploaded, per vertex-buffer
  growth and per resize; after, synchronous read-back: 1 (its own frame); streaming: 0 once the stream runs (a wait for an
  older frame only when none of the 2 before has finished), plus a frame-slot wait only when the GPU is 3 frames behind.
- Tests (Windows only, WARP from `IDXGIFactory4::EnumWarpAdapter`; registered for WIN32 builds, so windows-tests runs them):
  `rhi_d3d12` (the shared device checks `tests/rhi_device_checks.hpp`, which `rhi_d3d11` now uses too: upload and
  read-back, the test scene, instancing and particles against Software with `rhi_gl`'s tolerances; the PSO cache; a texture
  drawn into, sampled, drawn into again; 10 frames with at most 7 frame-slot waits and no other wait; a dynamic buffer left
  for longer than the ring) and `d3d12_renderer` (the box scene of `tests/renderer_box_scene.hpp`, shared with
  `d3d11_renderer`, against the software renderer; one wait per synchronous frame; at most one full wait in 10 streamed
  frames, every frame the same picture; a resize mid-stream; the GPU timer returns hardware frames).
- Unverified: all of it. Compiled with MinGW (`x86_64-w64-mingw32-g++-win32`, the windows-tests flags); nothing was run on
  Direct3D 12. Written from Microsoft's public Direct3D 12 documentation (command queues, allocators and lists, fences,
  descriptor heaps and tables, root signatures, pipeline state objects, resource barriers and implicit state transitions,
  upload and read-back heaps, copyable footprints, timestamp queries) and the MinGW headers the engine already uses.
- Not done: the scene renderer drawing through the RHI device (it keeps its own HLSL and root signature, migration step 8);
  a Direct3D 12 swap chain and painter (frames are still read back); wrapping the renderer's targets for RHI passes
  (`WrapD3D12*`); depth read-back. Fixed with this round: the toon-band and rim-strength constants were never set on
  Direct3D 12 (their line sat inside a comment), so Toon and Rim materials ignored those settings there.

## Round 4: the post chain on the RHI (2026-12-04, branch `local/render-post`)

Migration step 3. Before, the scene post chain was written four times: GLSL in the OpenGL renderer
(`GLRendererShaders.cpp` + the passes in `GLRenderer.cpp`), HLSL shared by the Direct3D renderers (`D3DPostHLSL.hpp`,
`OKAY_SSAO_HLSL` in `SsaoMath.hpp`, `OKAY_DOF_HLSL` in `DofMath.hpp`, `OKAY_BLOOM_KNEE_SRC`), C++ in the software renderer
(`SoftwareRendererPost.cpp`) and the RHI bloom (`BloomPass.cpp`: GLSL, HLSL, MSL and C++ twins by hand).

| Effect | OpenGL renderer | Direct3D 11 (shared HLSL) | Direct3D 12 | Software renderer | Now |
|---|---|---|---|---|---|
| Ambient occlusion: estimate, blur, multiply | `kSsaoFrag`, `kBlurFrag`, `kMulFrag` (blended onto the resolve) | `PSAo`, `PSBlur`, `PSAoMul` (into a separate full-size copy) | none | `ApplySSAO`: G-buffer hemisphere, 3x3 box blur | `post ao`, `post blur`, `post ao apply` |
| Bloom: bright pass with soft knee + 2x2 downsample, gaussian rounds at half and quarter size | `kDownFrag`, `kBlurFrag` | `PSDown`, `PSBlur` | none | `ApplyBloom`: 4x4 box, 3 box rounds | `post down`, `post blur` |
| Bloom without the chain | `rhi::BloomPass` | `rhi::BloomPass` | none | `ApplyBloom` | `bloom bright`, `post blur`, `bloom add` |
| Exposure, bloom composite, tone curve (none / ACES / filmic) + display gamma, grading, vignette ("colour at coverage") | `kUberFrag` | `PSUber` | none | `ApplyScenePost` (same maths, 8-bit) + `ApplyToneMap` / `ApplyColorGrade` (process-wide switches) | `post uber` |
| Depth of field: premultiplied half-size copy, rgba gaussian, mix by circle of confusion | `kDofCopyFrag`, `kDofBlurFrag`, `kDofFrag` | `PSDofCopy`, `PSDofBlur`, `PSDof` | none | `ApplySceneDof` (binomial 9-tap) | `post dof copy`, `post blur rgba`, `post dof` |
| Edge smoothing (the scene's "fxaa" switch, provenance audit A3) | `kEdgeSmoothFrag` | `PSEdgeSmooth` | none | `ApplyFXAA` (another algorithm) | `post edge smoothing` |

Fog is part of the mesh shaders and the sky is migration step 4: neither is a post pass. There is no chromatic aberration,
film grain or lens effect anywhere.

- **One source per effect.** `RHI/PostChain.cpp` holds 11 OkayShader sources (`rhi::PostSources()`); `rhi::ShaderFromPass`
  turns each into GLSL, HLSL, MSL and the CPU program (see "Shaders and OkayShader"). The constants still come from
  `SsaoMath.hpp`, `DofMath.hpp` and `PostQualityMath.hpp` (their CPU maths and tests stay). `rhi::PostChain` runs the chain
  in the OpenGL renderer's order and keeps its intermediate targets (half and quarter size in the frame's format, two
  full-size RGBA8 ping-pong targets, two depth-size AO targets; one set per frame size, at most 4). `rhi::PostSettingsFor`
  turns a scene's render settings and the process-wide Bloom / Ambient Occlusion switches into the chain's settings, as
  both renderers did. `rhi::BloomPass` runs the same programs.
- **Renderers.** `GLRenderer` wraps its resolve, its half-size packed depth image and its RGBA8 output (`WrapGLTexture`) and
  calls `PostChain::Apply`, or `ApplyAo` for ambient occlusion without the chain. `D3D11Renderer` wraps its resolve
  (`WrapD3D11Texture`), its R32F depth image (`WrapD3D11ShaderView`) and the output (`WrapD3D11Targets`: the host's texture
  for `RenderToTexture`, else its RGBA8 target). Both keep only the depth pre-pass (it draws scene geometry) and the sky.
  Deleted: the OpenGL renderer's 9 post programs, their uniforms and 16 of its GL target objects (`SizeSet` now parks 10 GL objects,
  not 26); the Direct3D 11 renderer's 9 post pixel shaders, its bloom, ping and AO targets; `D3DPostHLSL.hpp`,
  `OKAY_SSAO_HLSL`, `OKAY_DOF_HLSL`, `OKAY_BLOOM_KNEE_SRC`; BloomPass's twins. About 1070 lines removed from the engine
  (`git diff --numstat`), about 1110 added (PostChain.cpp is 600 lines, most of it the commented sources).
- **Where the copies disagreed (what was picked).**
  1. Reading the depth image: OpenGL sampled its packed RG8 depth with a LINEAR filter (blending the high and low bytes of
     neighbouring depths: wrong depths at every depth edge); Direct3D 11 read the texel (`Load`). Picked: the nearest texel,
     for ambient occlusion and depth of field. Visible change on OpenGL: AO and depth of field at depth edges (bench scene
     `postall`: 25 884 of 57 600 pixels differ, 1 504 by more than 4 / 255, at most 40 / 255, mean 0.66 / 255). With a
     linear sampler the new chain gives the old OpenGL frame exactly (0 pixels differ; checked once, then put back).
  2. The depth of field's half-size copy: OpenGL took one bilinear tap per half-size texel (an exact 2 x 2 average);
     Direct3D 11 took four bilinear taps at +-1 full texel (a 4 x 4 average, a wider blur). Picked OpenGL's (it is what the
     software renderer and DofMath.hpp describe). Visible change on Direct3D 11 (unverified): a slightly sharper blur.
  3. Applying the occlusion: OpenGL blended it onto the resolve (frame x ao), Direct3D 11 wrote a separate full-size copy.
     Same maths; picked the blending (one full-size target and pass fewer on Direct3D 11).
  4. Quarter-size bloom: OpenGL half / 2, Direct3D 11 full / 4 (the same except for some odd sizes). Picked OpenGL's.
  The Direct3D 11 renderer still runs ambient occlusion only with the chain (OpenGL also without it): unchanged.
- **The software renderer keeps its own C++ passes** (rule 2b: no measured path slower). `bench_gpu_frame` ("software_post"
  line, the same effects on the same frame, Mesa machine shared with other work): the software renderer's passes 3.6 ms at
  320x180 and 14.8 ms at 640x360; the chain on the RHI's Software device 476 ms and 1703 ms (540 ms and 2161 ms with
  ambient occlusion): about 130 times slower. The Software device runs one interpreted CPU program per pixel per pass, on one
  thread; it stays the reference picture, not a renderer.
- **Direct3D 12: not wired.** `D3D12Renderer` has no post chain, and the RHI device cannot run one on its targets yet: it
  needs a `WrapD3D12Texture` (an existing resource and its current state), the renderer's frame list sent before the RHI's
  list and its read-back recorded after it (both on one queue: `CreateD3D12Device(dev, queue)`), an RGBA16F scene target
  with linear output from its mesh shader, and a depth pre-pass. The RHI's Direct3D 12 device runs the chain on its own
  textures in the `rhi_d3d12` test (WARP, unverified).
- **Xbox (UWP): the RHI's shaders are in the precompiled shader bundle.** A UWP app cannot compile HLSL, so before this round
  the RHI bloom and particles were off on Xbox, and moving the post chain would have turned it off too. Now every stage of the
  RHI's own programs (the 11 post / bloom programs, particles, the pixel blit: 15 distinct stages, the full-screen vertex stage
  shared) is in the same bundle as the renderer's shaders (`ShaderBundle.hpp`). Each stage is its own small HLSL file (kHlslPrelude
  + the stage, as the device would compile it), compiled by fxc on its own; its entry is named by the FNV-1a 64 of that text
  (`shaderbundle::RhiStageEntry`), and the RHI's Direct3D 11 device, built with `OKAY_XBOX_UWP`, computes the same name and takes the
  bytecode from the renderer's bundle (`D3D11Renderer::BundleShader`). The stage texts come from the engine's code
  (`rhi::BundleStagesText`) and are committed as `platform/xbox_uwp/shaders/rhi_stages.txt` (a build input, not a doc), which
  `scripts/xbox-compile-shaders.ps1` hands to `okay-shaders dump`; the `rhi` test fails while that file differs from what the code
  makes and rewrites it with `OKAY_RHI_STAGES_WRITE=1`. The manifest's source hash covers the renderer's HLSL and the stages file
  (`BundleIdentity`), so a bundle built before an RHI shader changed is refused, as before for the renderer's HLSL. The bundle has 10
  renderer entries (the 7 old post entries are gone) plus the 15 RHI stages. Tests: `xbox_uwp_runtime` (the committed file has a
  pixel stage for each of the 13 programs; okay-shaders' manifest over fake bytecode loads and every stage is found; a bundle made
  for the renderer's text alone is refused; a stage fxc failed on only warns), `rhi` (the file is current; every stage the device
  would ask for, for every program, is found in such a bundle; hostile stage files are refused). Run here once: `okay-shaders
  dump / manifest / verify` over fake bytecode (25 entries, verify OK; a changed stages file is refused), and our own HLSL compiler
  (okay-winrun's D3DCompile, tools/okaywinrun) compiles all 15 RHI stage files and the 10 renderer entries as written into the
  package's work folder. Not run: Microsoft's fxc (Windows only), a UWP build, a console: UNVERIFIED.
- **Tests.** `rhi` (Software: all 11 programs compile and pass the HLSL, MSL and layout checks; every effect runs; a flat
  frame passes ambient occlusion, depth of field and edge smoothing unchanged; bloom of a dark frame is dark, a bright spot
  glows; target sets per size, at most 4; nothing leaks), `software_scene_post` (the chain's uber pass on the Software device
  equals `ScenePostColor` and `ScenePostVignette` within 1 / 255; red when the uber source is broken on purpose: 13 / 255),
  `rhi_gl` (each effect alone and all together, OpenGL against Software, compared as seen (colour x coverage): largest
  difference 2 / 255 per effect, 12 / 255 on 3 pixels with everything on; each effect changes the picture), the text tests
  `d3d_post_hlsl`, `ssao_math`, `dof_math`, `post_quality_math` (the one source, no copy left in either renderer),
  `gl_post_alpha` and `okayshader_gl` unchanged and passing. Windows only, on WARP: `rhi_d3d11` and `rhi_d3d12` run the
  same post checks against Software (`RunPostChecks` in `tests/rhi_device_checks.hpp`); `d3d11_renderer` turns every effect
  on (the frame changes, saturation 0 makes every covered pixel grey, `RenderToTexture` equals `RenderToPixels`).
  The Direct3D parts were syntax-checked with MinGW (`x86_64-w64-mingw32-g++-win32 -fsyntax-only`, also with
  `OKAY_XBOX_UWP`), not linked and not run: UNVERIFIED until the windows-tests workflow runs them.
- **Numbers** (`bench_gpu_frame`, Mesa llvmpipe under Xvfb: a software GL, its "GPU" is the CPU; the machine was shared).
  Counts per frame did not change for any scene (postall: 628 draws, 881 constants, 16 program switches; postlite: 496,
  639, 8). Pictures: identical for every scene except `postall` (the depth sampling above). CPU ms, median of 5 runs of 40
  frames each, old binary and new binary run in turn: postlite 29.6 -> 30.1 (320x180), 43.1 -> 40.9 (640x360); postall
  34.5 -> 35.6 (320x180), 53.0 -> 51.7 (640x360). The runs of one binary spread by 3 to 7 ms, so no change is measurable.
- **Not done.** The software renderer on the chain (step 7, see above); Direct3D 12 (above);
  the okay-ms tool's engine-shader check (`tools/okayms/tests/winrun_d3d`) no longer compiles the post shaders, which are
  not in a .cpp literal any more (it could read rhi_stages.txt; it needs Wine, which this machine does not have, so it was not
  run; the WARP tests and the okay-winrun compile above cover them).
- **Not done.** The software renderer on the chain (step 7, see above); Direct3D 12 (above); RHI shaders in the Xbox
  bundle; the okay-ms tool's engine-shader check (`tools/okayms/tests/winrun_d3d`) no longer compiles the post shaders,
  which are not in a .cpp literal any more (the WARP tests compile them instead).

## Vulkan (round 5, 2026-12-04, branch `local/render-vulkan`)

> History: this device was deleted on 2026-12-05 (unused; OkayRenderer draws Vulkan through bgfx).

A native Vulkan device for the RHI, our own code end to end: no Khronos header, no loader library linked, no glslang, shaderc
or SPIRV-Tools (rule 19a). Off unless Vulkan is present, and no renderer picks it yet: the player and the editor keep their
backends.

- **Declarations** (`RHI/VulkanApi.hpp`, namespace `okay::vk`): only what the device calls, typed by us from the public Vulkan
  1.0 specification (function names and parameters, structure members in order, enumerant values). Layout checks at compile
  time: `VkPhysicalDeviceLimits` 504 bytes, `VkPhysicalDeviceProperties` 824, `VkPhysicalDeviceMemoryProperties` 520,
  `VkGraphicsPipelineCreateInfo` 144, `VkImageMemoryBarrier` 72, `VkBufferImageCopy` 56 (on 64-bit). The properties are read
  into a buffer with 1 KB to spare, and only the first limits (the 2D image size) are used. Recorded in
  `docs/status/THIRD_PARTY.md` as interface facts, flagged for the owner like the DirectX facts of rule 24e.
- **Loader**: `libvulkan.so.1` / `vulkan-1.dll` opened at run time (`dlopen` / `LoadLibrary`), every function from
  `vkGetInstanceProcAddr` and `vkGetDeviceProcAddr`. `rhi::CreateVulkanDevice(&why)` returns null and says why when there is
  no loader, no driver (`VK_ERROR_INCOMPATIBLE_DRIVER`), no physical device or no graphics queue; the caller falls back as
  before. Physical device: a discrete one first, then integrated, virtual, CPU.
- **SPIR-V** (`Render/Spirv.hpp`, `Render/Spirv.cpp`): `spirv::Module` writes SPIR-V 1.0 (Shader capability, GLSL.std.450,
  Logical / GLSL450): types and constants made once, `main` written block by block, the sections laid out in the order the
  specification asks. `spirv::Validate` is our own structural checker, written from the specification's validation rules
  and the Vulkan shader-interface rules: header, word counts, logical layout, ids below the bound and defined once, values
  defined before use (stricter than the dominance rule, enough for what we write), types well formed and non-aggregate
  types not repeated, the operand types of every instruction we write, decorations (Block, Offset at its alignment, no
  overlap, MatrixStride and ColMajor on matrices, Location on every non-built-in interface variable, DescriptorSet and
  Binding on resources), entry points and their interface lists, OriginUpperLeft on fragment stages, block structure
  (labels, terminators, merge instructions just before their branch, one construct per merge block), OpKill and implicit-LOD
  sampling only in fragment stages. It knows only the instructions we write and refuses anything else.
  `spirv::Disassemble` prints a module as text.
- **OkayShader's SPIR-V** (`OkayShader.cpp`, `SpirvEmitter`): the same syntax tree as the text outputs. Locals, loop
  variables and the surface outputs are Function variables (load / store, no phi); `if` is a structured selection, `for` a
  structured loop with an int counter (as the GLSL text), `discard` is OpKill (statements after it are not written: never
  reached). The helpers (`ok_mod`, `ok_smooth`, `ok_norm`, the noise and hash cells) are written inline with the same
  operations in the same order as the GLSL; `!=` on floats is the unordered compare, the others ordered. Two hosts: the pass
  (uv at location 0; time at byte 0, property i at 16 + 16 i) and the surface (world, normal, uv, colour at 0-3; time at
  128, eye at 144, property i at 160 + 16 i, V and N normalised with the GLSL host's fallbacks). Written only when asked
  (`CompileOptions::spirv`, or `rhiRegisters`, which the post chain uses): the renderers' own compiles stay as fast as before
  (the `everything` test source: 0.124 ms per compile before, 0.125 ms after without SPIR-V, 0.27 ms with both modules;
  g++ -O2, best of 5 x 200, a scratch timing, not a gated benchmark).
- **Binding rules** (`spirv::kRhiSet` and friends): descriptor set 0; the uniform block at binding 0 (a Block struct with the
  description's offsets; a stage declares only the fields it reads); texture slot i at binding 1 + i, a combined image and
  sampler; vertex attribute i at input location i; varyings by location; colour at output location 0. `rhi::ValidateSpirvDesc`
  checks a description against them; the device runs it before `vkCreateShaderModule`.
- **rhiClip on Vulkan**: z' = (z + w) / 2 (depth 0..1), y NOT flipped: Vulkan's NDC y = -1 is framebuffer row 0, which is the
  RHI's row 0, so rows, viewports and texture coordinates need no change. Vulkan's polygon area has the opposite sign of
  OpenGL's for the same coordinates, so the RHI's counter-clockwise front faces are `VK_FRONT_FACE_CLOCKWISE`.
- **The device** (`RHI/VulkanDevice.cpp`):
  - Frames in flight: 3 slots, each with a command pool, an upload ring (1 MB pages of host-visible coherent memory, mapped
    once: uniforms, dynamic buffers, staging; uploads over 4 MB get their own buffer) and descriptor pools (512 sets each,
    more made when one fills). One command buffer records at a time; `Flush` submits it with a fence from a pool and a
    serial number. `EndFrame` flushes, takes the next slot and waits only for that slot's last submission (framesInFlight
    frames ago, `Stats::frameWaits`); `ReadTexture` waits for its own copy (`Stats::cpuWaits` counts both). No full wait per
    frame.
  - Binding model: one descriptor set layout and pipeline layout for every pipeline (binding 0 uniform buffer, 1-8 combined
    image samplers); a draw whose uniforms or textures changed takes a set from the frame's pool; the uniform block is a
    256-byte-aligned ring range. Empty slots hold a 1x1 zero texture and a nearest / clamp sampler.
  - Pipelines: one `VkPipeline` per distinct (description, colour format, depth format), cached by those bytes
    (`rhi::VulkanPipelineCount`); made against a render pass of those formats (compatible with every load-op variant);
    viewport and scissor dynamic. A vertex input the shader reads but the layout does not give reads (0, 0, 0, 1) from a
    stride-0 buffer, as OpenGL's default attribute.
  - Render passes cached per (formats, load ops); framebuffers per (colour, depth) texture pair, dropped with either texture.
  - States: every image's layout is tracked; recorded transitions, attachments and sampled textures become image barriers
    (batched, a second change of one image in a batch flushes first) only when the layout changes, attachments once per
    pass; all before `vkCmdBeginRenderPass`. Buffers: one global barrier after uploads before the next pass (transfer write
    to vertex, index, uniform, shader reads) and one before an upload that follows draws.
  - Memory: our own sub-allocator (`RHI/VulkanMemory.hpp`, `rhi::RangeAllocator` per block): 32 MB blocks per memory type,
    buffers and images in separate blocks (so `bufferImageGranularity` never matters), anything over 16 MB a block of its
    own. `rhi::VulkanMemoryBlocks` counts the blocks.
  - Lifetime: `Destroy` keeps a resource for framesInFlight `EndFrame` calls; its Vulkan objects then wait in a list tagged
    with the serial of the last submission that may use them.
  - The pixel conversions (RGBA16F as halves) moved from `D3DShared.hpp` to `BackendTables.hpp` (`table::ToGpu`,
    `table::FromGpuRow`), one copy for the Direct3D and Vulkan devices; so did the ring and submit bookkeeping the Direct3D 12
    and Vulkan devices share (`table::InitBufferRecord`, `UpdateRingBuffer`, `DiscardRingBuffer`, `MakeSwapChain`,
    `ReleaseSwapChain`, `SubmitBindings`; Direct3D 12 compile-checked with MinGW only after the move).
- **Tests.** `okayshader_spirv` (headless): a minimal fragment module word for word, the full-screen vertex stage as text and
  OkayShader's block structure for `if` + `discard` and for a loop, all worked out by hand from the specification; 15 broken
  modules each refused for the right reason; every RHI shader (11 post programs, bloom, particles, pixel blit, the 3 test
  shaders) and every example `.okayshader` (pass and surface hosts) passes the checker and `ValidateSpirvDesc`.
  `rhi_vulkan` (Linux and Windows): the sub-allocator's bookkeeping on every machine; with a driver, the shared device checks
  of `rhi_d3d11` / `rhi_d3d12` (upload and read-back, the test scene, instancing, particles and the post chain against
  Software) and the explicit-device checks now shared with `rhi_d3d12` (`RunExplicitDeviceChecks`: pipeline cache, barriers,
  the frame ring, a long-lived dynamic buffer), plus 300 small buffers in at most one more memory block. Without a driver
  it prints `SKIP: no Vulkan: ...` and exits 77.
- **Unverified: the device itself.** This machine has `libvulkan.so.1` but no installable client driver, so
  `CreateVulkanDevice` stops at `vkCreateInstance` and `rhi_vulkan` skips; no Vulkan driver or tool was installed (rule 19a).
  Every line after instance creation, and whether a driver accepts our SPIR-V (our checker is not Khronos's), stays
  unverified until `rhi_vulkan` runs on a machine with a driver. Compiled with g++ (Linux) and `x86_64-w64-mingw32-g++-win32
  -fsyntax-only`.
- **Not done.** A Vulkan swap chain (surface, present) and a painter; a renderer that picks Vulkan; wrapping a renderer's own
  images; depth read-back; validation layers (a third-party tool: not loaded); SPIR-V for lit surfaces (they are not on the
  RHI yet); linear filtering of RGBA32F is optional in Vulkan and not checked per device.

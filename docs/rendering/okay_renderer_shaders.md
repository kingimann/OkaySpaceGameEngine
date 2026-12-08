# OkayRenderer shaders: .okayshader programs on bgfx

> **What this is:** the shader pipeline of OkayRenderer, the one renderer built on bgfx (owner, 2026-12-05). Our own
> shader language compiles every engine shader once, to every backend bgfx drives, into bgfx's own shader files;
> a cache keeps the results on disk (and ships them in exported games), and hot reload swaps a program while the editor
> runs.
>
> **Status:** the compiler, the bgfx shader files, the cache and hot reload are written and tested on Linux. GLSL is
> compiled, linked and drawn on Mesa. SPIR-V passes our own checker. MSL passes our own text checks only (no Mac).
> Direct3D bytecode can only be made on Windows and has never been made (no Windows here): **unverified**. The
> OkayRenderer scene path draws with `lit.okayshader` and `shadow.okayshader` on every backend (see "The scene path").
>
> **Last checked:** 2026-12-06.

## The pieces

| Piece | File | What it does |
|---|---|---|
| Program language | `engine/include/okay/Render/OkayShader.hpp` (`CompileProgram`) | `.okayshader` files that say `program;` hold a whole vertex + fragment program in the surface language |
| bgfx shader files | `engine/include/okay/Render/OkayRenderer/ShaderBinary.hpp` | writes and reads bgfx's shader container (version 14); the device writes its own source-path containers with it too, so the engine has one writer |
| Compile per target | `engine/include/okay/Render/OkayRenderer/ShaderCompile.hpp` | `BuildProgram(source, options, target)`: both stages as bgfx shader files; `CanCompileTarget`, `ShaderTargetFor(backend)`, `ToProgramBinaryDesc`, `BackendShadersAvailable` |
| Device entry | `engine/include/okay/Render/OkayRenderer/Device.hpp` | `ProgramDesc::binaries` (`okr::ToProgramDesc`): a program from the two files, its uniforms known to `FindUniform` |
| Engine programs in the binary | `engine/include/okay/Render/OkayRenderer/EngineShaders.hpp` | the `assets/shaders/okr` texts embedded at build time; `OKAY_SHADER_DIR` copies win |
| Cache and hot reload | `engine/include/okay/Render/OkayRenderer/ShaderCache.hpp` | `ShaderCache` (disk, keyed by text + target + defines), `Precompile` (export), `ShaderLibrary` (hot reload) |
| Engine programs | `assets/shaders/okr/*.okayshader` | clear, UI, shadow (and alpha-cutout shadow), lit (PBR-style), post (hosts every post-chain pass), sky, particles; terrain and water surfaces |
| SPIR-V | `engine/include/okay/Render/Spirv.hpp` | our own SPIR-V writer and checker, now with separate images and samplers, arrays in blocks, explicit-LOD sampling, matrix products, float-to-int and SClamp |

## Targets

| bgfx renderer | Target | What we make | Verified here |
|---|---|---|---|
| OpenGL 4.3+, OpenGL ES 3, WebGL 2 | `glsl` | GLSL text without `#version` (bgfx writes `#version 430` or `#version 300 es`); valid for both | yes: every program compiles and links on Mesa llvmpipe as GLSL 4.30 **and** ESSL 3.00; three are drawn and their pixels checked (`okr_shaders_gl`) |
| Vulkan | `spirv` | SPIR-V 1.0 from our own emitter, bgfx's binding model | our checker only (`okr_shaders`); no Vulkan driver here |
| Metal | `msl` | Metal Shading Language text, `xlatMtlMain`, `_mtl_u` at buffer 0 | our MSL text checker only; no Mac |
| Direct3D 11 and 12 | `dxbc` | HLSL Shader Model 5 from our compiler, turned into bytecode by `D3DCompile` (Windows' `d3dcompiler_47.dll`) at run time or at export | **no**: only on Windows; the HLSL text is checked for its offsets and registers only |

`okr::CanCompileTarget(target)` says what this machine can make: `glsl`, `spirv` and `msl` always; `dxbc` only on Windows
desktop (never in the Xbox UWP build, which may not call `D3DCompile`). OkayRenderer must not offer a backend whose
target cannot be compiled here **and** is not in the shader cache.

## The program language

A program file is a surface file's language with two stages. Example (`assets/shaders/okr/ui.okayshader`):

```
shader "Okay/UI";
program;
attribute vec2 a_position;
attribute vec2 a_texcoord0;
attribute vec4 a_color0;
varying vec2 v_uv;
varying vec4 v_color;
texture atlas;
vertex {
    v_uv = a_texcoord0;
    v_color = a_color0;
    clip = u_modelViewProj * vec4(a_position, 0.0, 1.0);
}
fragment {
    color = sample(atlas, v_uv) * v_color;
}
```

- **Declarations:** `attribute` (bgfx's names: `a_position`, `a_normal`, `a_tangent`, `a_bitangent`, `a_color0..3`,
  `a_indices`, `a_weight`, `a_texcoord0..7`, and `i_data0..15` for per-instance data), `varying`, `uniform vec4 / mat4`
  (optionally an array, `uniform vec4 u_lights[16];`), `property` (a material value: uniform `okp_<name>`), `texture`
  (sampler `s_<name>`, texture stage = its place), `define NAME = 0;` (a default the options override).
- **bgfx's own uniforms** need no declaration: `u_viewRect`, `u_viewTexel`, `u_view`, `u_invView`, `u_proj`,
  `u_invProj`, `u_viewProj`, `u_invViewProj`, `u_model[32]`, `u_modelView`, `u_invModelView`, `u_modelViewProj`,
  `u_alphaRef4`.
- **Stage values:** the vertex stage writes `clip`; the fragment stage reads `fragcoord` and writes `color` (a fragment
  stage that never writes it is depth-only, like the shadow pass).
- **New types and calls:** `mat4` (from uniforms; `mat4 * vec4`, `mat4 * mat4`), `sampleLevel(texture, uv, lod)`
  (both stages; `sample` stays fragment-only), `sampleBias(texture, uv, bias)` (fragment stage: the level the screen's
  derivatives choose moved by `bias` levels; GLSL `texture(t, uv, bias)`, HLSL `SampleBias`, MSL `bias()`, SPIR-V's Bias
  image operand; lit reads its material pictures with it at a render scale below 1).
- **Compute programs:** `compute(x, y, z) { }` (the workgroup size, y and z default to 1) instead of the vertex and
  fragment blocks; no attributes or varyings. `buffer <name> read|write|readwrite;` declares an array of vec4,
  read as `name[i]` and written as `name[i] = value;` (a float index, its whole part; keeping it inside the buffer is
  the program's job, as in every shading language); `indirect <name>;` an array of draw commands written with
  `drawIndexedIndirect(name, slot, indexCount, instanceCount, firstIndex, baseVertex, firstInstance)` or
  `drawIndirect(name, slot, vertexCount, instanceCount, firstVertex, firstInstance)` (32 bytes each, bgfx's stride, the
  layout of OpenGL's, Direct3D's and Vulkan's indirect arguments); `globalId` is the invocation's place in the dispatch
  (vec3). `addInstance(name, command)` adds one instance to a command atomically and returns the count before (the new
  copy's place; many invocations may add to one command at once). Uniforms and textures (`sampleLevel`) as in the other stages. Buffer stages follow the texture stages
  (bgfx shares the numbers). Per target: GLSL `layout(local_size_x ...) in;` and std430 storage blocks at binding =
  stage; HLSL `[numthreads]`, `Buffer` / `RWBuffer` at t / u = stage, `SV_DispatchThreadID`; MSL a `kernel` with device
  pointers at buffer(stage + 1) and the workgroup size in the container (bgfx's Metal renderer reads it before the
  code); SPIR-V the GLCompute model with LocalSize, `GlobalInvocationId`, BufferBlock structs holding a runtime array
  (ArrayStride 16, NonWritable / NonReadable by access) at set 0, binding 2 + stage, and in the Vulkan container one
  table entry per buffer (bgfx's type End, regCount 7 = storage buffer). Containers are kind 'C'; the shader cache keeps
  them with their buffers. Our SPIR-V checker knows the new pieces (runtime arrays, BufferBlock, the unsigned
  conversions, `OpIMul`, `OpBitcast` between integers, GLCompute and LocalSize). Written from the GLSL 4.30 and ESSL
  3.10 specifications (compute shaders, shader storage blocks), Microsoft's HLSL reference (compute shaders, typed
  buffers), Apple's MSL specification (kernel functions, device address space), the SPIR-V specification (sections on
  GLCompute, BufferBlock, OpTypeRuntimeArray) and bgfx's renderers for its binding numbers.
- **Read buffers in a vertex / fragment program:** `buffer <name> read;` is allowed in a program too (write, readwrite
  and indirect stay compute-only), read as `name[i]` in either stage. Each stage declares only the buffers it reads
  (`ProgramBuffer::inVertex` / `inFragment`), so a read inside a branch a `define` turns off declares nothing: lit's
  `CLUSTERED` variant reads its lights from two buffers, its plain form declares none (and still compiles as ESSL 3.00).
  Per target as the compute ones, read-only: GLSL a `readonly buffer` std430 block at binding = stage, HLSL
  `Buffer<float4>` at t = stage, MSL a `const device float4*` at buffer(stage + 1) (bgfx's Metal renderer binds a draw's
  buffer there), SPIR-V a NonWritable BufferBlock at binding 2 + stage with the Vulkan table entry in that stage's
  container. The shader cache keeps a program's buffers (flag 32, each buffer's stages in its bits byte).
- **Compare textures (shadow maps):** `texture shadowMap compare;` declares a depth texture read with the hardware depth
  compare; `sampleCompare(shadowMap, uv, depth)` gives a float: the share of the 2 x 2 nearest texels whose stored depth
  passes the sampler's compare (the renderer binds it with less-or-equal), blended bilinearly; level 0, so any stage.
  A compare texture is read only with `sampleCompare`, and `sampleCompare` reads only compare textures; programs only.
  Per target: GLSL `highp sampler2DShadow` and `textureLod(t, vec3(uv, depth), 0.0)`; HLSL `SamplerComparisonState` and
  `SampleCmpLevelZero`; MSL `depth2d<float>` and `sample_compare(..., level(0))`; SPIR-V an image with Depth 1 and
  `OpImageSampleDrefExplicitLod` (Lod 0). The container marks its sampler with bgfx's compare bit (0x80; bgfx masks it
  off, its WebGPU renderer reads it), and `okr::UniformsOf` lists it as `UniformType::ShadowSampler`. Written from the
  GLSL 4.30 and ESSL 3.00 specifications (shadow samplers, `textureLod`), Microsoft's HLSL reference
  (`SamplerComparisonState`, `SampleCmpLevelZero`), Apple's MSL specification (depth textures, `sample_compare`) and the
  SPIR-V specification (`OpTypeImage` Depth, `OpImageSampleDrefExplicitLod`).
- **Cube textures:** `texture env cube;` declares a cube texture (six square faces, `okr::Device::CreateTextureLevels` with
  `TextureDesc::cube`), read with a direction: `sample(env, dir)` (fragment stage) and `sampleLevel(env, dir, lod)` (any
  stage) with a `vec3` `dir`; a 2D texture still takes a `vec2`, and `sampleCompare` does not take a cube. Programs only.
  Per target: GLSL `samplerCube` with `texture` / `textureLod`; HLSL `TextureCube` with `Sample` / `SampleLevel`; MSL
  `texturecube<float>` with `sample(s, dir)` / `level(lod)`; SPIR-V an image of Dim Cube (3), sampled with a 3-component
  coordinate (our checker refuses anything else). The container's `texDimension` is 4 (cube) instead of 2, which bgfx
  compares between the two stages and uses for the Direct3D and Vulkan views. Written from the same specifications
  (GLSL `samplerCube`, HLSL `TextureCube`, MSL `texturecube`, SPIR-V Dim Cube) and bgfx's container layout.
- **Array indexes are safe by construction:** a whole number or a loop variable is checked against the array when
  compiling; any other float (a bone index from an attribute) is truncated and clamped into the array on every backend.
- **Defines and dead branches:** an `if` whose condition is only numbers and defines is decided when compiling. The branch
  not taken is still checked but is not emitted, and what it names is not used, so `if (SKINNED > 0.5)` removes the
  skinning attributes and uniforms from the program built without `SKINNED`.
- **Surfaces:** `surface;` in the fragment stage splices in a surface file's statements (`ProgramOptions::surface`). They
  read and write the fragment stage's locals named like the surface inputs and outputs (`uv`, `position`, `view`,
  `vcolor`, `time`, `albedo`, `emission`, `alpha`, `normal`, `metallic`, `specular`, `shininess`). The surface sees only
  what a surface sees (its locals, properties, textures, defines): never the program's attributes, varyings or uniforms,
  and its inputs stay read-only. Its properties and textures become the program's (first). `HAS_SURFACE` and
  `SURFACE_UNLIT` tell the program what it got. Errors inside a surface are reported as `file (surface):line:col`.
  This is how one lit program lights every custom surface, and how one post program runs every post-chain pass.

There is no CPU form of a program (the software renderer keeps running surfaces only).

## bgfx's shader file

Written from bgfx's readers (`bgfx_p.h` `createShader`, and each renderer's `ShaderX::create`), version 14, little-endian:
magic `VSH`/`FSH` + version; `hashIn`, `hashOut` (bgfx refuses a program whose vertex `hashOut` is not the fragment
`hashIn`: both are the FNV-1a hash of the varyings; the fragment `hashOut` is `0x80000000 | 1` per colour output, bgfx's
`kFragDataValid`); two raw-binding masks (0); the uniforms (name, type with the fragment and sampler bits, array length,
`regIndex` = byte offset or texture stage, `regCount` = 16-byte registers, 4 per mat4, texture component and dimension);
the code and a 0 byte; the attribute ids (bgfx's `vertexlayout.cpp` ids; `i_data<n>` = `0x0100 + n`); the uniform block
size. `ReadShaderBinary` refuses anything malformed (every cut length, a bad magic, version < 12, trailing bytes).

Per target, the uniform rules bgfx expects:

- **Uniform block:** bgfx's own uniforms, then the file's, then the properties, 16 bytes per vec4 and 64 per mat4 in that
  order. GLSL: plain uniforms (bgfx finds them by name). HLSL: `cbuffer OkayUniforms : register(b0)` with `packoffset`.
  MSL: `struct _Global` at `[[buffer(0)]]` named `_mtl_u` (bgfx reads its members by reflection). SPIR-V: a Block at
  set 0, binding 0 (vertex) or 1 (fragment), with Offset, ArrayStride, ColMajor and MatrixStride.
- **Textures:** stage `t`. HLSL `t<t>` / `s<t>`; MSL `[[texture(t)]]` / `[[sampler(t)]]`; SPIR-V a separate image at
  binding `2 + t` and its sampler at `18 + t` (bgfx's `kSpirvBindShift` 2 and `kSpirvSamplerShift` 16). The Vulkan
  container lists the sampler's `regIndex` as `2 + t`.
- **Attributes:** SPIR-V location `i` = the i-th attribute in the container's list (bgfx's Vulkan renderer maps them so);
  HLSL semantics from bgfx's Direct3D input layout (`POSITION`, `NORMAL`, `TANGENT`, `BITANGENT`, `COLORn`,
  `BLENDINDICES`, `BLENDWEIGHT`, `TEXCOORDn`; `i_data<n>` = `TEXCOORD<31 - n>`); MSL `[[attribute(i)]]` with bgfx's names
  (bgfx matches them by name).
- **Clip space and texture rows** are bgfx's business, not the shader's: the renderer builds its matrices with bgfx's
  caps (`homogeneousDepth`, `originBottomLeft`). The two places a program needs to know are uniforms, not per-backend
  text: the shadow matrices map straight to shadow-map coordinates, and the post program's `u_uvFlip`.
- **Matrices** are column-major everywhere: bgfx uploads them as `bx` makes them; HLSL multiplies with `mul(m, v)` under
  its default column-major packing.

This depends on the bgfx revision: the container version (14) and the instance-data semantic (`TEXCOORD31` down) are from
bgfx as of 2026-12-04. When the lead's vendored copy (`third_party/bgfx`) is a different revision, check
`isShaderVerLess`, `readUniformNum`, `BGFX_CONFIG_INSTANCE_DATA_FIRST_TEXCOORD` and the Vulkan binding shifts against it.

## The engine programs

| Program | File | Notes |
|---|---|---|
| Clear | `clear.okayshader` | one colour at the far plane |
| UI | `ui.okayshader` | textured, vertex-coloured quads; text uses the same program with the font atlas |
| Shadow depth | `shadow.okayshader`, `shadow_cutout.okayshader` | depth only; the cutout version discards texels under `cutoff` |
| Lit | `lit.okayshader` | the Standard lighting, physically based (GGX metal-roughness; image-based light from the environment atlas, the baked light probes or the hemisphere ambient; 16 directional / point / spot / area lights with linear or windowed inverse-square falloff and smooth cones, normal, metallic-roughness, emissive and AO maps, three fog modes, ACES + sRGB), sun shadows from up to 4 cascades with a 12-tap rotated golden-angle disk and the outer 18 % of each cascade blended into the next, `SKINNED` (4 of bgfx's 32 `u_model` joints), and `surface;` for custom surfaces |
| Post | `post.okayshader` | full-screen host; every pass of `rhi::PostSources()` (bloom, blur, AO, AO apply, uber tone/grade/vignette, depth of field, edge smoothing) compiles into it unchanged |
| Sky | `sky.okayshader` | the Physical sky: gradient, haze toward the sun, sun disc and halo, stars, a five-octave cloud layer (our noise, so a different pattern); in the Procedural mode with the atmosphere on, the sky-view table, the sun's disc through the transmittance table and the volumetric clouds (Sky.hpp) |
| Atmosphere | `atmosphere.okayshader` | the physical atmosphere's tables (`MODE` 0 transmittance, 1 multiple scattering, 2 sky view), full-screen passes into RGBA16F targets |
| Clouds | `clouds.okayshader` | the volumetric clouds (`MODE` 0 the march at a quarter of the pixels, 1 the temporal resolve, 2 the cloud shadow map) |
| Particles | `particles.okayshader` | the RHI particle pass: instanced camera-facing (or stretched) quads, picture or soft puff |
| Terrain | `terrain.okayshader` (a surface for lit) | grass / dirt / stone by slope and height, world-space tiling |
| Water | `water.okayshader` (a surface for lit) | two drifting ripple layers turn the normal, shallow-to-deep colour, white caps |
| Ray tracing | `raytrace.okayshader`, `rtresolve.okayshader` (compute) | the walk of the ray-traced scene's two-level hierarchy in a fragment stage with no stack (escape records; one loop of 4,096 steps shared by a pixel's rays; MODE 0 sun cone + occlusion, 1 mirror reflection, 2 camera rays for tests, 3 local lights' shadows, 4 the light probes' rays), the smoothing and temporal history into the buffer lit `RAYTRACED` reads, `ddgi.okayshader` (compute: the probes' update), `rtskin.okayshader` (compute: MODE 0 skins a GPU-skinned mesh's triangles into the ray scene, MODE 1 refits its tree one depth a dispatch with two box buffers swapped, so nothing reads a buffer it writes), and `ssr.okayshader` `MASK=1` (SSR's hit mask, which the reflection rays skip). No new language features: read and write buffers, loops, defines (`okay_renderer.md`, "Ray tracing") |

**Not ported yet** (the OpenGL renderer has them): rectangular area-light panels, light masks (cookies), spot / point
shadow tiles, the shadow filter's ring early-out, the eight Standard shader modes (toon, gradient, fresnel, iridescent, hologram,
posterize, velvet), the Colour sky mode and the linear-depth pre-pass. Each is more statements in `lit.okayshader` /
`sky.okayshader`, not new compiler work, except the shadow tiles (need an index by a tile number: allowed now through
the clamped index).

The lit program's engine uniforms are listed at the top of `lit.okayshader`. Textures that a material does not set must
be bound to a 1x1 white picture by the renderer (bgfx binds nothing by itself).

## Cache

`okr::ShaderCache cache(project + "/" + okr::kProjectShaderCacheFolder);`

- **Key:** the engine's string hash (`StringId::HashOf`, FNV-1a 64) of `kShaderCompilerVersion`, the target, the defines (sorted, so their order does not matter), the
  program text and the surface text. Any change is a new file (`<key>.<target>.okrs`); bump `kShaderCompilerVersion`
  when the compiler's output changes.
- **Entry:** both bgfx shader files plus the program's properties and textures (a hit needs no compile), and a hash of
  the whole entry. A damaged entry (any byte changed, cut short) is a miss and is rebuilt; both shader files are read
  back before use.
- **Writes** go to a temporary file renamed into place. A read-only cache (an exported game) reads hits and writes
  nothing. Sources that do not compile are never stored.
- **Export:** `okr::Precompile(cache, programs, targets)` builds every program for every target this machine can make,
  so the game ships the folder and needs no compiler; Direct3D entries must be made on Windows. **Wired** (stage 3): the
  exporter (`editor/BuildGame.cpp`) calls `okr::PrecompileScenePrograms` into the game's `data/ShaderCache` folder:
  every program file of `assets/shaders/okr` with the variants the renderer makes (`lit` and `shadow` with `SKINNED` and
  `INSTANCED`; `lineardepth`, `contactshadow` and `motion` with `SKINNED`; `gtao` and `motion` per `MODE`; the compute
  passes `volfog` per `MODE` and `cull` per `RESET`; `clear`, `ui`, `shadow_cutout` too), every post pass, the present copy,
  `lit` with the engine surfaces `terrain` and `water`, and `lit` with every `.okayshader` file in the project's Assets
  (and its `SKINNED` variant). Targets: Direct3D bytecode, SPIR-V and GLSL when the editor runs on Windows; GLSL and
  SPIR-V elsewhere (Direct3D is listed as skipped in the build report). The player sets that folder as the **runtime
  cache** (`okr::SetRuntimeShaderCache(dir, readOnly = true)`): every `BuildProgram` call reads it first, so a shipped game
  compiles nothing it was exported with. A read-only cache refuses to compile for a target this machine cannot make
  (Direct3D without `D3DCompile`) instead of failing later.

## Hot reload

`okr::ShaderLibrary lib(target, &cache); lib.OnSwap(...); int id = lib.Load({path, surfacePath, defines});`

`lib.Poll()` (at most every 250 ms) reads the program and surface files; a changed text is compiled again (through the
cache) and `OnSwap` gets the new binaries, where the renderer makes the new bgfx program and destroys the old one. An edit
that does not compile keeps the last good program running and logs the error once (`[okr shader] file:line:col: error:
...`). A deleted file is an error, the last good program stays. Editing the surface file rebuilds the program it is
spliced into. OkayRenderer calls `Poll` once a frame.

**Stage 3 (wired):**

- **The pass programs and the variants** reload too: with `OKAY_SHADER_DIR` set, `SceneRenderer` looks at the stamps of
  `sky`, `post`, `particles`, `lineardepth`, `contactshadow`, `envlight`, `motion`, `taa`, `ssr` and the volumetric fog's three every 250 ms and builds the passes again when one changed;
  when `lit` or `shadow` is swapped, their `SKINNED` and `INSTANCED` variants (and the custom surfaces spliced into `lit`)
  are built again from the new text at the next frame.
- **The editor watches the project's `.okayshader` files** (`oshader::ShaderFileWatch`, once a second, `Assets` and its
  folders, hidden folders skipped): a saved file is compiled at once and the Console says `[shader] reloaded name.okayshader`,
  or shows the first error (`[shader] file:line:col: ...`, drawn in magenta until fixed). Every renderer draws the new version
  at its next frame (they all read `oshader::LoadShaderFile`). `OKAY_SHADER_HOT_RELOAD=0` turns the watch off.

## Tests

- `okr_shaders` (`tests/test_okr_shaders.cpp`): every engine program alone; lit with the three example surfaces, terrain and
  water, with and without `SKINNED`; post with all 11 post-chain passes; every SPIR-V module through our checker with
  bgfx's bindings and locations; every bgfx container for glsl, spirv and msl read back and compared field by field with
  the layout; a small program's container checked byte by byte; every cut length refused; the MSL checker on every MSL
  stage; the HLSL offsets; 30 language rules (one error each), defines, dead branches, surface splicing; the cache (miss,
  hit, keys, damage at many places, read-only, Precompile of 11 programs x 3 targets, a second export compiling nothing);
  hot reload (surface edit, broken edit, fix, program edit, cache hit, interval, deleted file); the editor's file watch
  (first look records only, a new file, a broken edit, the fix, the interval, a removed file, hidden folders skipped); the
  exporter's `PrecompileScenePrograms` for GLSL and SPIR-V with a custom surface, a second export finding every program,
  and the player's read-only runtime cache answering an `INSTANCED` lit build without compiling.
- `okr_shaders_gl` (`tests/test_okr_shaders_gl.cpp`, Mesa llvmpipe under Xvfb): every program and every surface variant
  compiled and linked as GLSL 4.30 and as ESSL 3.00; the clear program, an arrays / loop / mat4 / clamped-index program
  and the lit program drawn and their centre pixels checked against hand-worked values.
- `okr_shaders_bgfx` (`tests/test_okr_shaders_bgfx.cpp`): every program (with every surface and post pass) for glsl, spirv
  and msl handed to `Device::CreateProgram (ProgramDesc::binaries)` on bgfx's Noop renderer, so bgfx's own `createShader` reads every
  file and `createProgram` pairs the stages (a mismatched pair is refused); then, under Xvfb, the clear and lit programs
  drawn by bgfx's OpenGL renderer into a read-back target and their pixels checked.
- Existing `okayshader`, `okayshader_spirv`, `okayshader_msl` still pass (surfaces unchanged; the lexer now knows `[` `]`).

## The scene path

`SceneRenderer` builds `lit` and `shadow` for `ShaderTargetFor(caps.backend)` when it starts (`BuildSceneProgram`,
`EngineShaders.hpp`: the copies built into the engine, or `OKAY_SHADER_DIR`'s) and hands them to the device as
`ProgramDesc::binaries`. It folds the device's depth range into its matrices (`u_viewProjection`, `u_shadowMvp`) and builds
`u_cascadeMatrix` straight to shadow-map coordinates with the caps, so the program text is the same on every backend; it
binds the white picture to every map a material lacks and binds the two shadow atlases with a less-or-equal compare
sampler and bilinear filtering (`SamplerDesc::compareLessEqual`): `lit` declares them `compare` and reads each tap with
`sampleCompare`, one hardware compare of the 2 x 2 nearest texels (stage 4; until then the program read four depths per
tap and compared them itself). With `OKAY_SHADER_DIR` set (a folder with `lit.okayshader` and `shadow.okayshader`), it polls the files every
250 ms through `ShaderLibrary`: an edit that compiles replaces the program at once; one that does not keeps the old one
and logs `[okr shader] file:line:col: error: ...`. The hand-written GLSL / HLSL (`SceneShaders.cpp`) is deleted.

Try it: set `OKAY_RENDERER=gl` and `OKAY_SHADER_DIR` to a copy of `assets/shaders/okr`, start the editor, change
`baseColor` handling or the ambient line in the copy of `lit.okayshader`, save: the Scene view changes within a second.
(The Windows release runs Direct3D first, which needs D3DCompile at start; unverified.)

## Written from

The Khronos SPIR-V specification (unified: 2.16 validation rules, 3.32 instructions: OpSampledImage,
OpImageSampleExplicitLod and the Lod image operand, OpConvertFToS, OpMatrixTimesMatrix, OpTypeArray, ArrayStride), the
GLSL.std.450 specification (SClamp), the GLSL 4.30 and GLSL ES 3.00 specifications, Microsoft's HLSL documentation
(cbuffer, packoffset, semantics, `mul`, `SampleLevel`, `D3DCompile`), Apple's Metal Shading Language specification
(`[[stage_in]]`, `[[attribute(n)]]`, `[[user(locn)]]`, `[[color(0)]]`, `level()`), and bgfx's file format and binding
rules as read in bgfx's own source (allowed by the owner for bgfx, bx and bimg). No code from shaderc, glslang,
SPIRV-Cross, bgfx's examples or any engine; nothing was copied from bgfx.

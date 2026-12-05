# Duplicate work in OkayScript and rendering

> **What this is:** the list of places in OkayScript and in rendering where two or more copies of code do the same job,
> which copy each program uses, and a decision for each: delete now, merge, or keep for now (with the reason and what
> must happen first). Also the plan for reaching one OkayScript front end. The owner asked on 2026-12-05: "Delete
> duplicate work"; his priorities are OkayScript and OkayRenderer.
>
> **Status:** first version, 2026-12-05, branch `claude2/dedup-script-render`, read off `origin/main` f898a4893. Line
> counts are `wc -l`. Copy-paste runs come from `python3 scripts/dup_lint.py scan` (80+ identical tokens).
>
> **Last checked:** 2026-12-05.

## What was done on this branch

| Change | Files | Lines removed (net) |
|---|---|---|
| **Deleted** the RHI's own Vulkan device: nothing but its own test used it; OkayRenderer (bgfx) is the Vulkan path | `engine/src/Render/RHI/VulkanDevice.cpp`, `engine/include/okay/Render/RHI/VulkanApi.hpp`, `VulkanMemory.hpp`, `tests/test_rhi_vulkan.cpp` | 2,027 |
| **Deleted** the RHI's own Direct3D 12 device: nothing but its own test used it (the Direct3D 12 *scene renderer* does not use it and stays); OkayRenderer (bgfx) is the Direct3D 12 path | `engine/src/Render/RHI/D3D12Device.cpp`, `tests/test_rhi_d3d12.cpp`, the declarations in `RHI.hpp`, the "run ahead" helpers only these two devices used (`BackendTables.hpp`), `ViewFormat` (`D3DShared.hpp`), the explicit-device checks (`tests/rhi_device_checks.hpp`) | about 1,420 |
| **Merged** the mesh-to-GPU-vertices loop (14 floats per corner): three copies (OpenGL, Direct3D 11, Direct3D 12) became one | new `engine/include/okay/Render/ExpandedVerts.hpp`; `GLRendererResources.cpp`, `D3D11Renderer.cpp`, `D3D12Renderer.cpp` | about 120 |
| **Merged** the GPU-skinning joint/weight stream: two copies (OpenGL, Direct3D 11) became one (`expanded::ExpandSkinCorners`) | same | about 20 |
| **Merged** "grow a box by a moved mesh box": five copies became one (`GrowByMovedBox`, `okay/Math/Bounds.hpp`) | `ShadowSetup.hpp`, `LightingPresets.hpp`, `SoftwareRendererShadows.cpp` (3) | about 20 |

The merged helpers are the old code's arithmetic in the same order, so pictures and shadow boxes come out bit for bit as
before (the golden-image and renderer tests check this; results in the branch report).

## Rendering

### Who uses which renderer today

| Program | Default | Other choices |
|---|---|---|
| Editor (`editor/main.cpp`) | Direct3D 11 on Windows, OpenGL elsewhere; the software renderer when no GPU renderer starts | OkayRenderer when `OKAY_RENDERER` is set |
| Player (`player/PlayerRun.cpp`) | Direct3D 11 on Windows, then OpenGL, then software | Direct3D 12 (opt-in), OkayRenderer (`OKAY_RENDERER`, `--renderer`) |
| Web export (Emscripten player) | software only | - |
| Xbox (`platform/xbox_uwp`) | Direct3D 11 | - |
| iOS (`platform/ios`) | RHI Metal device | - |
| Thumbnails, golden tests | software | - |
| `tools/render_bench` | every renderer, for comparison | - |

All of these use the RHI only through the OpenGL and Direct3D 11 devices (post chain, bloom, particles, pixel blit) and
the Software device (the reference). The RHI Direct3D 12 and Vulkan devices were used by nothing but their own tests.

### The duplicates and the decision for each

| # | What is duplicated | Copies (lines) | Used by | Decision |
|---|---|---|---|---|
| R1 | RHI Vulkan device (OkayRender rounds 4-5, PR #1556) against OkayRenderer's Vulkan through bgfx | `RHI/VulkanDevice.cpp` 1,316 + `VulkanApi.hpp` 527 + `VulkanMemory.hpp` 78; OkayRenderer `bgfx/BgfxDevice.cpp` | its own test only (always skipped here: no driver) | **Deleted** (this branch) |
| R2 | RHI Direct3D 12 device against OkayRenderer's Direct3D 12 through bgfx | `RHI/D3D12Device.cpp` 990 | its own test only | **Deleted** (this branch) |
| R3 | Mesh to 14-float GPU corners | GL `BuildExpandedVerts`, D3D11 `BuildExpandedVerts`, D3D12 inline loop (~70 each) | editor, player | **Merged** into `ExpandedVerts.hpp` (this branch) |
| R3b | A fourth copy of the same loop in OkayRenderer: `okr::ExpandMesh` (`engine/src/Render/OkayRenderer/SceneRenderer.cpp`), 15 floats per corner (tangent before uv, colour with alpha), slightly different small-number limits (1e-12 / 1e-8 for the tangent) and a different tie rule for box-projected uvs (`ay >= az` without `ay >= ax`) | 1 | OkayRenderer (opt-in) | **Merge** - reported, not edited (`engine/src/Render/OkayRenderer/**` belongs to `claude2/okayrenderer-2`). Give `expanded::ExpandCorners` an output layout (or let OkayRenderer reorder after it) and delete `okr::ExpandMesh`; the tie-rule difference is probably a bug (a face whose x and y normals are equal and larger than z gets x/z uvs in the old renderers and x/y here): decide which is right and test it. |
| R4 | Skin joints/weights stream | GL `BindSkin`, D3D11 `EnsureSkinVB` | editor, player | **Merged** (this branch) |
| R5 | World box of moved mesh boxes | `ShadowSetup.hpp`, `LightingPresets.hpp`, `SoftwareRendererShadows.cpp` x3 | every renderer's shadows, lighting presets | **Merged** (this branch) |
| R6 | The standard material, written once per renderer: GLSL `kFrag` (`GLRendererShaders.cpp` 542), HLSL `PSMain` (`D3D11Hlsl.hpp` 510), a forked HLSL `kHLSL12` (`D3D12Renderer.cpp`, ~450 tokens identical with D3D11 in several runs), the CPU version (`SoftwareRenderer*.cpp`), OkayRenderer's `assets/shaders/okr/lit.okayshader` | 5 | editor, player (each its own renderer) | **Keep for now.** This is the duplication OkayRenderer exists to remove. The GL, D3D11 and D3D12 copies go when OkayRenderer is verified on Windows and the owner flips the default (owner rule: the old backends stay until then); software stays for good as the fallback. Merging the two HLSL copies first is not worth it: the D3D12 copy has its own constant buffer (16 lights, a light matrix) and can only be checked on a Windows GPU, and both copies are deleted together later. |
| R7 | D3D12 constant-buffer struct mirrors D3D11's (`D3D11Layout.hpp` against `D3D12Renderer.cpp`) | 2 | player (D3D12 opt-in) | **Keep for now**: not the same layout (`lights[256]`, `lightVP`); goes with R6. |
| R8 | Mesh buffer cache check (`EnsureMeshVB`: pointer and size compare, sample hash, full hash once a second) in GL and D3D11 | 2 (~30 each) | editor, player | **Keep for now**: the two hold different GPU objects; small. Goes with R6. |
| R9 | Post effects: software `ApplyBloom` / SSAO / DOF (`SoftwareRendererPost.cpp` 422), `rhi::PostChain` + `BloomPass` (GL, D3D11), OkayRenderer's `post.okayshader` | 3 | software: web, fallback; RHI: editor and player; OkayRenderer: opt-in | **Keep for now**: software stays (fallback); the RHI chain goes when GL and D3D11 go. |
| R10 | In-frame particles: `rhi::ParticlePass` and OkayRenderer's `particles.okayshader` (stage 2, `claude2/okayrenderer-2`) | 2 | GL/D3D11 (opt-in), OkayRenderer | **Keep for now**: goes with the GL and D3D11 renderers. |
| R11 | SPIR-V stages in the RHI passes (`RHI/SpirvStage.cpp` 140, the SPIR-V half of `SurfaceShader.cpp`, `ShaderDesc::spirv*`) | - | only the deleted Vulkan device read them; `tests/rhi_test_scene.hpp` still fills them | **Delete next**: dead now that R1 is gone. Not done here because it touches `ParticlePass`, which `claude2/okayrenderer-2` is changing. The SPIR-V writer itself (`Spirv.cpp`) stays: OkayRenderer's Vulkan shaders use it. |
| R12 | `engine/src/Render/OkayRenderer/SceneShaders.cpp` (441): the hand-written GLSL/HLSL that `okay_renderer.md` says was deleted; it is not in any CMake list (dead), and dup_lint finds a 173-token copy inside it | 1 | nothing | **Delete** - reported, not edited: it is in `engine/src/Render/OkayRenderer/**`, which `claude2/okayrenderer-2` owns (that branch changes the file). |
| R13 | RHI Metal device (`RHI/MetalDevice.mm` 567) against OkayRenderer's Metal through bgfx | 2 | iOS host (`platform/ios/app/IosHost.mm`) | **Keep for now**: the iOS host uses it (mobile is out of scope here). Goes when the iOS host draws through OkayRenderer. |
| R14 | 2D painters: software, GL, D3D11 (`Platform/*Painter.cpp`) | 3 | every window | **Keep**: one per window API; not scene renderers. |
| R15 | Repeated blocks inside one file: `SoftwareRenderer.hpp` (rasterizer variants, ~270 tokens x5), `Mesh.hpp` | - | everything | **Keep**: hot inner loops written out on purpose; not two systems. |
| R16 | Model readers under `engine/src/Render/` (`XmlLite.hpp`, Collada, Irr, Md3/Mdc, Amf/3MF...) | - | import | Out of scope (not rendering); listed so nobody counts them as renderer work. |

## OkayScript

### The three front ends

| | Native compiler | Script VM | Engine typed scripts ("okayscript-next" and C#) |
|---|---|---|---|
| Where | `okayscript/native/src/` (24,995 lines) | `okayscript/src/` + `okayscript/include/okayscript/` (5,404 + 3,020) | `engine/src/Script/` (12,478) |
| Used by | the `okayscript build` command; engine systems moved to OkayScript (`cmake/OkayScriptSystems.cmake`) | `okayscript script f.okay`; the engine's `OkayScriptVM` (language "okayscript", `engine/src/Scripting/`), the default for game scripts | `NextScriptVM` (language "okayscript-next") and `CSharpScriptVM` (language "csharp") |
| Lexer | **shared**: uses the VM's `okayscript/src/Lexer.cpp` (+ `MergeTypeWords`) | `Lexer.cpp` 380 | own: `Lexer.cpp` 388 |
| Parser | own: `ModuleParser.cpp` 3,030 (its file says it waits for PR #1517 to join the VM's parser) | `Parser.cpp` 1,917, `Ast.cpp` 343 | own: `Parser.cpp` 1,438 |
| Checker | `Check.cpp` 11,345, `CompileTime.cpp` 1,082 | `Verify.cpp` 384 (bytecode check only; types are checked at run time) | `Checker*.cpp` 3,910 |
| Back end | `Lower.cpp` 4,814 to OkayCodegen (machine code) | `Compile.cpp` 903 to bytecode, `Runtime.hpp` | `Interpreter.cpp` 1,968 (tree walking) |
| Values | static types (int, float, string, structs...) | `Value.cpp` 183 (floats for numbers) | `ScriptInternal.hpp` `Value` |
| Built-ins | the `okay.*` library in OkayScript (`okayscript/okay/*.okay`) | `CoreBuiltins.hpp` 1,138, `Stdlib.cpp` 179 | `EngineApi_*.cpp` 3,184 |
| Errors | `Diag.hpp`, OS codes (632 in `Check.cpp`) | `Error.hpp` | `RuntimeError` with line and column |

### Duplicates and decisions

None of these were edited: five handed-over branches change `okayscript/**`, `tools/okaycodegen/**`,
`cmake/OkayScriptSystems.cmake` and `engine/src/Script/**` (#1565 `claude/dreamy-newton-5vql42`,
`claude/handover-e8-interop`, `claude/handover-syntax-w3`, `claude/handover-runtime-c1`, `claude/handover-migrate-1`).

| # | What is duplicated | Copies | Decision |
|---|---|---|---|
| S1 | Parser: three parsers of overlapping grammars | `native/src/ModuleParser.cpp` 3,030, `okayscript/src/Parser.cpp` 1,917, `engine/src/Script/Parser.cpp` 1,438 | **Keep for now**; plan step 2 below. |
| S2 | Lexer: two | `okayscript/src/Lexer.cpp` 380 (used by native and VM), `engine/src/Script/Lexer.cpp` 388 | **Merge** (plan step 1): the engine front end takes the shared lexer with its keyword list. After the handover branches land. |
| S3 | Type checking: native `Check.cpp` and the engine `Checker*.cpp` both resolve names, check calls and operators, and report line and column | 11,345 / 3,910 | **Keep for now**; plan step 3. |
| S4 | Value conversions: `okayscript/src/Value.cpp` repeats `engine/include/okay/VisualScript/VsValue.hpp` (to-number, to-text, equality; four runs of 100-150 tokens) | 2 | **Merge**: one conversion file used by both, after the handover branches land (it is in `okayscript/src/`). |
| S5 | Interpreters: the VM's bytecode runtime and the engine's tree-walking `Interpreter.cpp` run the same kind of program | 2 | **Keep for now**; plan step 4. |
| S6 | Engine bindings, four layers: the shared OkayEngine API (`scripts/okay_api.json`, 308 entries, `OkayApi*.cpp` 2,691 lines incl. the generated `OkayApiGenerated.cpp` 1,073); the component bindings generated from the headers (`ScriptBindingsGenerated.cpp` 4,696); the VM's hand-written built-ins (`OkayScriptVM_*.cpp`, 1,227 `b["name"]` entries, 9,557 lines); the typed table of the engine front end (`EngineApi_*.cpp` 3,184) | 4 | **Keep for now**, but this is the largest duplicate. Rule 19g says one API written once in C++. Each hand-written built-in that the shared API covers becomes a thin alias (then a removed name with a message), area by area: tests `script_api_parity`, `okay_api`, the `script_*` suites. `engine/src/Scripting/` was not changed here because the deletion must follow the API coverage list, which nobody has made yet (a first look by name only: 62 of the VM's 1,225 built-in names are also names in `okay_api.json`; most do the same job under another name, for example `time()` and `Okay.Time.delta`, so the list must be made by hand, area by area). |
| S7 | Repeated blocks inside the VM built-ins (`OkayScriptVM_Gameplay.cpp`: `follow`, `follow3`, `flee`, `smooth_follow`, `orbit` share the same "find me and the target" opening, 5 copies of ~120 tokens) | 5 | **Merge** with S6 (they move to the shared API's helpers). |
| S8 | Interface boilerplate (`NextScriptVM.hpp`, `OkayScriptVM.hpp`, `LuaScriptVM.hpp` declare the same `IScriptVM` overrides) | 3 | **Keep**: declarations of one interface, not code. |

### The plan for one OkayScript front end

The goal: one lexer, one parser, one checker, one set of values and one error format; the VM, the native back end and
the engine scripts are back ends of that one front end. Each step keeps every test green and deletes the old copy in the
same change (rules 17 and 19c).

1. **One lexer.** The engine front end (`engine/src/Script/Lexer.cpp`) switches to `okayscript/src/Lexer.cpp`; its
   C#-only words become a keyword set passed to the lexer. Delete `engine/src/Script/Lexer.cpp`. Tests:
   `okayscript_next`, `okayscript_next_csharp`, `okayscript_csharp`, `okayscript_lang_lexer`.
2. **One parser.** Land the module grammar in the VM's parser (PR #1517, named in `ModuleParser.cpp`); the native
   compiler then parses with it and `ModuleParser.cpp` is deleted. Then the engine front end's class syntax
   (`class X extends Behaviour`, fields, methods) is added to the same parser as a mode, and `engine/src/Script/Parser.cpp`
   is deleted. One AST (`okayscript/include/okayscript/Ast.hpp`) for all three.
3. **One checker.** The native checker (`Check.cpp`) becomes the checker for every program; the VM keeps running
   unchecked text only for old scripts, behind a warning. `engine/src/Script/Checker*.cpp` is replaced by the native
   checker plus the engine API's types (from `scripts/okay_api.json`). Error codes: the native OS codes everywhere.
4. **One run-time.** Engine scripts run on the VM's bytecode (fed by the one checker, typed numbers instead of floats:
   the "same text prints differently" gap in `Language-Development-Roadmap.md` point 13), and the tree-walking
   `engine/src/Script/Interpreter.cpp` is deleted; later the engine scripts compile natively (`GameScripts.dll`, roadmap
   stage 15).
5. **One API.** S6 above: every language reaches the engine only through the shared OkayEngine API and the generated
   component bindings; `OkayScriptVM_*.cpp` built-ins and `EngineApi_*.cpp` become aliases, then removed names.

Each step needs the handover branches merged first, so nobody edits the same files twice.

## Duplicate counts (dup_lint)

`python3 scripts/dup_lint.py scan` (exact copy-paste pairs of 80+ tokens, the whole tree): 3,618 before (f898a4893),
3,607 after the deletions and merges (C/C++: 3,481 to 3,470). The pairs counted are 80+ token runs, so the five-line box
loop (R5) did not count as a pair before; the 1,921 Vulkan and 990 Direct3D 12 lines had few pasted twins because they
were the only copies of their kind. `dup_lint check` on the branch: 0 errors, 0 pasted copies.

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
>
> **Progress on the OkayScript plan** (branch `claude2/okayscript-one-front-1`, 2026-12-05): step 1 (one lexer) done,
> step 3 prepared on the engine side, step 5's coverage list made. See "Progress: one front end" at the end.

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
| S2 | Lexer: two | `okayscript/src/Lexer.cpp` 380 (used by native and VM), `engine/src/Script/Lexer.cpp` 388 | **Merged** (plan step 1, branch `claude2/okayscript-one-front-1`): `engine/src/Script/Lexer.cpp` deleted; the engine front end reads with `okayscript::Lexer` in its engine dialect (`LexOptions::engine`). The handover branches do not touch the lexer files. |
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

1. **One lexer.** (**Done**, see the end.) The engine front end (`engine/src/Script/Lexer.cpp`) switches to `okayscript/src/Lexer.cpp`; its
   C#-only words become a keyword set passed to the lexer. Delete `engine/src/Script/Lexer.cpp`. Tests:
   `okayscript_next`, `okayscript_next_csharp`, `okayscript_csharp`, `okayscript_lang_lexer`.
2. **One parser.** Land the module grammar in the VM's parser (PR #1517, named in `ModuleParser.cpp`); the native
   compiler then parses with it and `ModuleParser.cpp` is deleted. Then the engine front end's class syntax
   (`class X extends Behaviour`, fields, methods) is added to the same parser as a mode, and `engine/src/Script/Parser.cpp`
   is deleted. One AST (`okayscript/include/okayscript/Ast.hpp`) for all three.
3. **One checker.** (**Prepared** on the engine side: members that are the same as an OkayEngine API entry are made
   from it; the differences are listed at the end.) The native checker (`Check.cpp`) becomes the checker for every program; the VM keeps running
   unchecked text only for old scripts, behind a warning. `engine/src/Script/Checker*.cpp` is replaced by the native
   checker plus the engine API's types (from `scripts/okay_api.json`). Error codes: the native OS codes everywhere.
4. **One run-time.** Engine scripts run on the VM's bytecode (fed by the one checker, typed numbers instead of floats:
   the "same text prints differently" gap in `Language-Development-Roadmap.md` point 13), and the tree-walking
   `engine/src/Script/Interpreter.cpp` is deleted; later the engine scripts compile natively (`GameScripts.dll`, roadmap
   stage 15).
5. **One API.** (**Coverage list made**: `docs/scripting/vm_builtin_coverage.md`.) S6 above: every language reaches the engine only through the shared OkayEngine API and the generated
   component bindings; `OkayScriptVM_*.cpp` built-ins and `EngineApi_*.cpp` become aliases, then removed names.

Each step needs the handover branches merged first, so nobody edits the same files twice.

## Duplicate counts (dup_lint)

`python3 scripts/dup_lint.py scan` (exact copy-paste pairs of 80+ tokens, the whole tree): 3,618 before (f898a4893),
3,607 after the deletions and merges (C/C++: 3,481 to 3,470). The pairs counted are 80+ token runs, so the five-line box
loop (R5) did not count as a pair before; the 1,921 Vulkan and 990 Direct3D 12 lines had few pasted twins because they
were the only copies of their kind. `dup_lint check` on the branch: 0 errors, 0 pasted copies.

## Progress: one front end

Branch `claude2/okayscript-one-front-1` (from `origin/main` 2e4e357c7). Plan steps 2 (one parser) and 4 (one run-time)
wait for the handover branches; nothing here touches the native compiler's parser, checker or lowering, the VM parser
or the run-time.

### Step 1: one lexer (done)

- **Deleted** `engine/src/Script/Lexer.cpp` (388 lines). The engine front end ("okayscript-next" and C#) now reads with
  `okayscript::Lexer` (`okayscript/src/Lexer.cpp`), the lexer the script VM and the native compiler already shared.
- The engine's rules are a dialect of that lexer, `okayscript::LexOptions::engine` (and `csharp`), not a second lexer.
  The cursor, comments, names, escapes, `@"verbatim"` text and the operator table are written once for both; what only
  the engine dialect does (int/float numbers, `$"..."` split into tokens, C# chars and `#region` lines, errors that are
  kept while reading goes on) is in one part of the same file. `okayscript/src/Lexer.cpp` grew from 380 to 675 lines;
  `engine/src/Script/Parser.cpp` gained the 95-line adapter (`Lex`: the shared token kinds as the engine parser's, with
  its keywords; `TokenName` moved there unchanged). Lines: 388 deleted, about 450 added, so the count stays about the
  same; what goes away is the second lexer to keep in step. Step 2 (one parser) removes the engine dialect with the
  engine parser.
- New shared token kinds, made only in the engine dialect: `Tok::Char`, `InterpBegin`, `InterpHole`, `InterpFormat`,
  `InterpHoleEnd`, `InterpEnd`; `Token::isFloat`. The VM and the native compiler never see them, and their tokens are
  unchanged.
- **Same tokens, messages and positions, checked:** a differential test ran the deleted lexer (from `origin/main`) and
  the new path side by side on every `.cs`/`.okay` file in the repository, the script test sources, 3,000,000 random
  texts made of the characters that matter (quotes, `$`, `@`, `#`, braces, escapes, CR, UTF-8 bytes, number suffixes)
  and 300,000 mutated file pieces, in both dialects: 3,302,214 cases, 0 differences in kind, text, line, column or
  error. The same check of the VM dialect (old `okayscript/src/Lexer.cpp` against the new one, tokens, numbers and thrown
  errors): 1,101,984 cases, 0 differences. (The first run found one difference, a message holding a NUL byte from a C#
  char, which a `ScriptError` would cut short; problems are kept as `okayscript::LexProblem` with a `std::string`.)
- **Dialect differences kept on purpose** (the engine scripts read exactly as before; listed in `Lexer.hpp`): engine
  words are never keywords or dotted names; numbers are int or float, no `0..n` or `123L`; `"text"` ends at the line's
  end and an unknown escape is an error; no `#` comments, no `"""..."""`, no bit operators, no `->`; an unclosed `/*` is an
  error; `\r` counts as a column; errors are collected instead of thrown. Each goes when step 2 makes the engine
  scripts use the one parser.
- **Another tokenizer found:** `FindRemovedApiUses` in `engine/src/Scripting/OkayApi.cpp` has its own small tokenizer
  for every script language (Lua, JavaScript, C#) to find retired names. Not changed (it reads four languages); it can
  use the shared lexer for OkayScript and C# when the removed-name check moves into the checker (step 3).

### Step 3 prepared: the engine front end reads the OkayEngine API where it is the same

`engine_api::Ctx::sharedMethod` / `sharedProp` (`engine/src/Script/EngineApiInternal.hpp`) make a typed-table member from
an OkayEngine API entry (`scripts/okay_api.json`): its types, code and words come from the entry; the hand-written copy
is deleted. The pairs were taken from `okay_api.json`'s own removed-name list (old name -> new entry) and each pair's C++
was read side by side. **Switched (the same engine call and the same edge cases):**

| Typed member | Now made from | Note |
|---|---|---|
| `Mathf.PI` | `Okay.Math.pi` | |
| `Mathf.Clamp(value, low, high)` | `Okay.Math.clamp` | parameter names and help text are the entry's now (`low, high` for `min, max`) |
| `Mathf.Lerp(a, b, t)` | `Okay.Math.lerp` | the old body was `Mathf::Lerp` written out |
| `Time.unscaledDeltaTime` | `Okay.Time.real_delta` | |
| `Time.timeScale` (reading) | `Okay.Time.scale` | |
| `Time.timeScale = x` (setting) | `Okay.Time.set_scale` | branch 2. Visible: the error is now "the time scale must be 0 or more" (was "timeScale can't be negative"), and NaN or infinity is refused (was taken) |
| `GameObject.Find(name)` / `FindWithTag(tag)` | `Okay.Objects.find` / `find_tagged` | branch 2. Visible: `Find("Base/Turret")` finds a child by its path; an object switched off through its parent is not found; with no scene the call is an error (was null). Checked in `test_okayscript_object_refs` |
| `Time.HitStop(seconds, scale)` | `Okay.Time.hit_stop` | branch 2. Visible: `scale` may be left out (0, a freeze frame), and a negative number counts as 0 |
| `Input.mousePosition` | `Okay.Input.mouse_position` | |

**Differences found (kept hand-written, decide before they become one):**

| Typed member | OkayEngine API entry | Difference |
|---|---|---|
| `Debug.Log` / `LogWarning` / `LogError` | `Okay.log` / `warn` / `error` | typed writes `[script] ` before the message and prints values its own way (`ValueToString`); the entry writes the text alone |
| `Time.deltaTime` | `Okay.Time.delta` | typed reads the delta its host passed into the call; the entry reads the running script's delta, else the engine clock's (fixed step inside FixedUpdate). The same in a normal frame, not proven for every host |
| `Time.fixedDeltaTime` | `Okay.Time.step_delta` | the host's value against `Time::FixedDeltaTime()` |
| `Time.PushPause`, `PopPause`, `IsPausedBy`, `SlowMotion`, `RampTimeScale`, `paused`, `sessionTime`... | none | missing from the API (`okay_api.json` names `set_scale`/`scale` as what to use, not as the same job) |
| `Input.GetMouseButton` / `Down` / `Up` | `Okay.Input.mouse_held` / `pressed` / `released` | typed allows buttons 0-2 with its own error; the entry allows 0-4, another error text, and the button may be left out |
| `Input.GetAxis("Horizontal")` | `Okay.Input.action_direction` | different shape: typed gives one number for an axis name, the entry a vector for an action |
| `Transform.Translate(v)` | `Okay.Transform.move_by` | typed moves relative to the parent, the entry in world space: different for a child of a turned or scaled parent |
| `Transform.Rotate`, `LookAt`, `eulerAngles`; `GameObject.name`, `tag`, `active` and the other members on a reference | `Okay.Transform.turn_by`, `face`, `rotation`; `Okay.Objects.name`... | the same engine data, but a member on a reference against a function with a target argument, and other error text for a null or destroyed reference ("This reference is null..." against the entry's). Needs the receiver passed as the target before they can share code |
| `Mathf.Abs`, `Sqrt`, `Sin`, `Min`, `MoveTowards`... | none | language maths: `okay_api.json` says "Okay.Math or the language's own maths"; they belong in the language library, not the engine API |

**Duplicates inside the shared layer itself:** the shared registry (`ScriptApiCore.cpp`) and the OkayEngine API both
have entries for the same jobs: `key` / `key_down` / `key_up` (Input.GetKey...) against `Okay.Input.key_held` /
`key_pressed` / `key_released` (an unknown key is false in the first, an error in the second), `save_game`,
`load_game`, `has_save`, `delete_save`, `save_label`, `play_time` against `Okay.Save.*`, `set_group_volume` /
`group_volume` against `Okay.Audio.*`, `time` / `frame_count` against `Okay.Time.since_start` / `frame`, `add_force`
against `Okay.Physics.push`. One of each pair should go (the registry's, once the old names become aliases). **Branch 2:** `key` / `key_down` /
`key_up`, `set_group_volume` / `group_volume` and `time` / `frame_count` now call the OkayEngine API's own functions
(`okayapi::InputKeyHeld`... in `ScriptApiCore.cpp`); the registry's copies of the code (`KeyArg`, `GroupArg`) are
deleted, so each job has one body. Visible change: an unknown key name in `key("...")` is now an error (OkayScript
logs it once as a warning and reads false) instead of a silent false. Then the rest of the pairs: `save_game`, `load_game`, `has_save` (and `save_exists`), `delete_save`, `save_label`,
`play_time` now run `Okay.Save.save` / `load` / `exists` / `erase` / `label` / `play_time`, and `add_force`,
`add_impulse`, `add_torque` run `Okay.Physics.push` / `kick` / `twist` on the script's own object. The registry's own
bodies (`SceneOf`, `Push`) are deleted. Visible changes: a slot name that is not a safe file name (`"../x"`) is an
error instead of false; an object with both a 2D and a 3D body is now pushed through the 3D one (the API's order; the
registry took the 2D one first); the "no Rigidbody" message is the API's. **`Debug.Log` stays as it is**: the typed
one writes `[script] ` before the message and prints vectors and lists its own way, `Okay.log` writes the text alone.
Making them one changes every Console line a script writes, so it is left for the owner to choose which form wins.

In C# scripts the old names (`Debug.Log`, `Time.deltaTime`, `Input.GetKey`, `Mathf.*`) are already refused with the
new name (`FindRemovedApiUses`); the typed table keeps them for "okayscript-next" scripts only.

### Step 5: the coverage list

`docs/scripting/vm_builtin_coverage.md`, made by `python3 scripts/vm_builtin_coverage.py` (`--check` says whether it is
current): every `b["name"]` built-in of the VM (1,228 entries, 1,226 names: two are written twice) marked against the
204 OkayEngine API entries (and the 205 names it retired), the 50 shared-registry entries and the 254 generated
component classes:

| Mark | Built-ins |
|---|---|
| same as an OkayEngine API or shared-registry entry | 92 |
| same as a generated component binding | 166 |
| language function (standard library, not engine API) | 37 |
| missing from the OkayEngine API | 909 |
| remove (a retired name, or the same body as another built-in) | 24 |

plus 125 `alias(...)` second names (all **remove** once scripts use one name). The marks come from names and engine
calls read from the source; each "same" row is checked when it becomes an alias. No built-in was deleted. The large
"missing" count is the real size of step 5: the OkayEngine API has to grow (networking 236, UI 102, gameplay 97,
world 93, input 85, physics 83, tween 83...) before the VM's own copies can go.

### Step 5, area 1: mouse and hit stop (branch `claude2/okayscript-one-front-2`)

Seven hand-written VM built-ins are deleted and their names are now `alias("name", "Okay.X.y")`: they call the shared
OkayEngine API function itself. Each was checked by running it, not by name: `tests/test_script_vm_aliases.cpp` feeds
the mouse (buttons up, down, held, released, the wheel) and runs the old name and the `Okay.*` name in the same frame,
and compares both with the engine's own answer; hit stop is checked through `Time::HitStopActive()`.

| Old built-in | Now | Visible change |
|---|---|---|
| `mouse(b)`, `mouse_held(b)` | `Okay.Input.mouse_held` | a button outside 0-4 warns once (it read false silently); still reads false |
| `mouse_down(b)` | `Okay.Input.mouse_pressed` | the same |
| `mouse_up(b)` | `Okay.Input.mouse_released` | the same |
| `mouse_wheel()` (written twice, in `OkayScriptVM_Gameplay.cpp` and `_Input.cpp`) | `Okay.Input.mouse_wheel` | none |
| `hit_stop(seconds, scale)` | `Okay.Time.hit_stop` | `hit_stop()` with no length warns once (did nothing silently); negative numbers count as 0 (the engine already ignored them) |

**Area 2, objects** (branch `claude2/okayscript-one-front-3`): `name`, `set_name`, `tag`, `set_tag`, `has_tag` and
`tag_of` are now `Okay.Objects.name` / `set_name` / `tag` / `set_tag` / `has_tag` (`tag_of("Door")` is
`Okay.Objects.tag("Door")`). Checked in `test_script_vm_aliases` (the old and new names on this object and on another
one). Visible: each takes an optional object as its last argument now; with no object to work on (a missing name, a
script on no object) it warns once instead of answering "" or doing nothing; `tag_of("self")` is no longer this object
(use `tag()`). Not aliased: `set_parent` (the API puts the object at the root when the parent's name is not found; the
VM leaves it where it is) and `parent_of` (a name against an object).

**Area 3, UI** (same branch): `set_text`, `set_image`, `ui_get_text` and `ui_clicked` are now `Okay.UI.set_text` /
`set_image` / `text` / `was_clicked`, checked in `test_script_vm_aliases`. Visible: `set_text` also sets a button's or
toggle's label, `set_image` also sets a SpriteRenderer and refuses a path outside the game; on an object with nothing to
change, or a missing name, they warn once instead of doing nothing.

**Most of the other "same" rows are not the same.** Reading the bodies showed 33 that only share a name or an engine
call: `stop` stops the body (`Okay.Audio.stop` a sound), `save` / `load` keep keys in a file (`Okay.Save.*` whole-game
slots), `exists` asks about an object (`Okay.Save.exists` about a slot), `show` / `hide` the renderer (the API switches
the object), the network and crafting calls answer 1 / 0 (the API yes / no), several take their arguments in another
order. They now have their own mark, **differs**, with the reason, in `scripts/vm_builtin_coverage.py`
(`CHECKED_DIFFERENT`). Each needs its own API entry or a decision before it can go. Then the last 43 "same" rows were
read the same way, and none is a true match: one-number getters (`scale_x`, `forward_x`, `velocity_x`, `action_x`)
against API entries that answer a vector, the VM's own timers against engine timers (`after`, `every`), slot facts
(`save_date`) matched to `Okay.Save.label`, a child model's animation machine (`anim_state`). So every row the name
match called "same" is now either an alias (17 built-ins so far) or **differs** (76), and the page's "same" count is 0.

Area 4, animation: `anim_set_float`, `anim_set_bool`, `anim_trigger`, `anim_get_float` and `anim_state` are now
aliases of `Okay.Animation.set_number` / `set_flag` / `fire` / `number` / `state`. To make them match, the API took
the VM's better rule: `Okay.Animation.*` now finds the AnimStateMachine on the object, then on its children (a child
model), then on its parents, like `FindAnimComponent`. Visible changes: `Okay.Animation.*` now works when the machine
sits on a child model; the old `anim_*` names now warn once when there is no machine instead of doing nothing quietly.
`anim_get_bool` (answers 1 / 0) and `anim_get_int` stay hand-written. Checked by running script in
`test_script_vm_aliases` (suite "animation state machine on the model").

Component rows, group 1 (transform, physics, audio): the API grew six entries, each written from our own engine
code: `Okay.Transform.move_local_by` (Transform::Translate), `local_rotation` / `set_local_rotation`
(Transform::localRotation), `Okay.Audio.master_volume` / `set_master_volume` (AudioMixer::masterVolume, NaN ignored)
and `set_muted` (AudioMixer::muted). Then thirteen VM names became aliases: `move`, `set_pos`, `move3`, `set_pos3`,
`rotate3`, `set_rot3`, `rotation_euler`, `add_force3`, `add_impulse3`, `set_velocity3`, `set_volume`, `volume`,
`mute`. The shared call reads three numbers in a row as one vector, so `move3(1, 0, 0)` and `move(2, -1)` (Z 0) call
the vector entries unchanged. Visible changes: `set_velocity3` now wakes a sleeping body and works on a 2D body;
`add_force3` / `add_impulse3` also push a 2D body; all of them warn once when the object has no body instead of doing
nothing quietly; a call with no numbers at all warns instead of moving by 0; `set_volume()` with no number warns
instead of setting the volume to 1 (the volume is required, so the visual-script check `vs_registry_effect` sees
every form of the node do something). Checked by running script in
`test_script_vm_aliases` (suites "transform", "physics", "audio"). Still different, so not aliased: `set_scale3`
(a missing axis is 1, the API's 0), `set_gravity3` (3D only; the API also sets 2D gravity), `move_to`,
`on_key_move`, `on_key_move3`, `look_at3` and `move_toward3` (an object, not a point).

Component rows, group 2 (music player and particles, branch `claude2/okayscript-one-front-4`): new entries
`Okay.Audio.music_play` / `music_next` / `music_previous` / `music_stop` / `music_pause` / `music_resume` (the scene's
first MusicPlayer), `Okay.Audio.set_ducking` and `mute_group` (AudioMixer), and a new area `Okay.Particles` with
`emit`, `set_playing` and `alive` (ParticleSystem). The VM's `music_*`, `set_ducking`, `mute_group`, `emit`,
`particles_on` and `particles_alive` are now aliases of them. Visible: with no MusicPlayer in the scene or no
ParticleSystem on the object they warn once instead of doing nothing (`music_play` still answers false);
`music_play("")` replays the current track instead of adding an empty track; `mute_group` with an unknown group name
warns. Checked in `test_script_vm_aliases` (suites "music player, ducking and group mute" and "particles").

Component rows, group 3 (UI widgets, same branch): 66 new `Okay.UI` entries in a new file
`engine/src/Scripting/OkayApi_Widgets.cpp`, written from the widgets' own headers (each body is one call of the
widget): sliders, toggles, dropdowns, tabs (`select_tab`, `set_tab_badge`, `close_tab` ...), search bar, date picker,
accordion, breadcrumbs, pager, skeleton, bottom sheet, crosshair, ring progress, scroll view, tooltip, text field,
and the scene-wide toast (`show_toast`), modal, dialogue box and damage numbers. The API keeps its rule that the
object comes last (`Okay.UI.set_tab_badge(tab, badge, widget)`); the old names take the widget first
(`ui_set_tab_badge(widget, tab, badge)`), so a new VM helper, `aliasTargetFirst`, moves the first argument to the
object's place (filling left-out optional arguments with their defaults) and calls the same shared function. 73 VM
built-ins became aliases this way or plainly (`set_tab_badge(tab, n)`, `slider_value()`, `toggle_on()`,
`set_toggle`, `tab_value`, `set_tab` on the script's own object). Visible: a missing widget, a missing argument or
a scene with no toast / modal now warns once instead of doing nothing. Not aliased: `set_slider` (it uses
`UISlider::SetValue`, which snaps and fires on_change; `ui_set_slider` sets the value as it is), `ui_radio_value`
(a radio group by name), and the ones whose "nothing there" answer is -1 (`slot_value`, `swatch_value`,
`ui_dialogue_choice`). Checked in `test_script_vm_aliases` (suite "ui widgets").
The visual-script side came along: every new entry is a node in the playground coverage graph
(`examples/visual_script/playground/coverage.okayvs`), each sits in the palette topic of its job (sliders under
Buttons & Inputs, tabs and pages under Bars & Layout, toasts and modals under Popups & Dialogs, music under Music &
Volume, particles under Particles & Trails; `editor/VisualScriptPlaceRules.hpp`), and `vs_registry_effect` now also
watches the mixer's ducking and group mutes, so `Okay.Audio.set_ducking` is proven like the rest.

Component rows, group 4 (story, branch `claude2/okayscript-one-front-5`): a new area `Okay.Story` with 17 entries,
written from DialogueRunner, StoryState and QuestLog: `start_dialogue`, `stop_dialogue`, `dialogue_active`,
`set_value` / `value` / `has_value`, `set_flag` / `flag`, `start_quest`, `complete_objective`, `add_quest_progress`,
`complete_quest`, `fail_quest`, `quest_state`, `quest_active`, `quest_completed`, `toggle_journal`. The VM's
`start_dialogue`, `stop_dialogue`, `dialogue_active`, `set_story` / `get_story` / `has_story`, `set_story_flag` /
`story_flag` and the quest names are aliases of them. Reading what is not there stays an answer, as before (no
QuestLog: the quest is "inactive"); `start_dialogue` with no runner and `toggle_journal` with no QuestLog warn once.
Checked in `test_script_vm_aliases` (suite "story values, flags and quests"); `vs_registry_effect` shows the journal
toggle with a start-only scenario (a toggle run every frame for 8 frames ends where it began) and lists
`StopDialogue` with no dialogue running as silent, like `Okay.Audio.Stop` on a silent source.

Component rows, group 5 (spawners, logic and actions, branch `claude2/okayscript-one-front-6`): two new areas.
`Okay.Spawners` (`start`, `stop`, `alive`, from Spawner) and `Okay.Logic` (`press`, `state`, `fire_output`,
`send_message`, `run_action`, `load_actions`, from LogicSource, LogicTarget and ActionList). The VM's `spawner_start`,
`spawner_stop`, `spawner_alive`, `logic_press`, `logic_state`, `send_message`, `fire_output`, `run_action` and
`actions_load` are aliases of them. The old names take the object first; left out, `""` or `"self"` still mean this
object (the target-first alias now reads `""` and `"self"` that way for every old name, as `FindNamedFn` did). A missing
Spawner or Logic Source now warns once and answers false, as the music aliases do. Checked in
`test_script_vm_aliases` (suite "spawner and logic names"); `vs_registry_effect` proves `run_action` with a move step
and `send_message` with an Actions list that listens for it, and lists `load_actions` as silent (the probe does not
count components; the alias test loads a real list under both names).

Build mode and navigation are kept as they are, on purpose. The build-mode built-ins (`build_enter`, `build_exit`,
`build_toggle`, `build_active`, `build_link_mode`, `build_palette_clear`, `build_selected`, `build_clear`, `build_undo`,
`build_redo`) drive the scene's first BuildMode (the player's) and are quiet without one; the `Okay.Inventory` build
entries act on the target object's BuildMode. The navigation built-ins (`nav_move_to`, `nav_arrived`, `nav_remaining`,
`grid_move_to`, `grid_move_cell`, `grid_arrived`, `grid_set_tile_cost`, `grid_set_cell_cost`, `grid_block`) take an
optional object name first and answer 1 / 0 quietly. Making them plain aliases would change what existing game scripts
do, so they stayed hand-written and the coverage page listed them as "differs" (group 7 below made them aliases with a
helper that keeps both).

Component rows, group 6 (inventory, branch `claude2/okayscript-one-front-7`): five new `Okay.Inventory` entries written
from Inventory, InventoryUI, GridInventory, ItemPickup and ItemDatabase: `add_some` (adds what fits and gives the
leftover), `selected_item`, `grid_add`, `grid_fits`, `grid_weight`. The VM's `inv_add`, `inv_selected`, `grid_add`,
`grid_fits` and `grid_weight` are aliases of them; they already took the object last, so the arguments are unchanged.
The new entries keep what the old names did: an item may be an id, an old name or a display name (ItemDatabase::Resolve),
`add_some` finds the Inventory on the object or its root and answers "all of it is left over" when there is none (no
warning: that is an answer), and `grid_add` with fewer than 1 adds one. A missing InventoryUI or GridInventory now warns
once and answers "" / false / 0, the values the old names gave. Checked in `test_script_vm_aliases` (suite "inventory
and grid inventory names") and the existing `test_inventory_script`, which still uses the old names.

Component rows, group 7 (navigation, branch `claude2/okayscript-one-front-8`): the navigation names from group 5 are now
aliases after all, with their old answers kept. A new area `Okay.Navigation` has 12 entries written from NavMeshAgent,
GridPathAgent2D, GridCostLayer and GridObstacle2D: `move_to`, `stop`, `arrived`, `remaining`, `grid_move_to`,
`grid_move_cell`, `grid_stop`, `grid_arrived`, `set_tile_cost`, `set_cell_cost`, `block_cells`, `unblock_cells`. A new
alias helper, `aliasNameFirst`, keeps the old shape: a leading text or object reference is the object (`""` and
`"self"` mean this object), the object goes last for the shared call, and a yes / no answer comes back as the number
1 / 0, as before. So `nav_move_to("Guard", x, y, z)`, `nav_arrived()` and `grid_block("Map", 4, 4)` give the same
numbers as before. Two things change: a missing agent, cost layer or obstacle now warns once (the answer is still 0),
and `nav_move_to` with only two numbers still does nothing and answers 0 but now says the point is missing. The
VM's `nav_move_to`, `nav_stop`, `nav_arrived`, `nav_remaining`, `grid_move_to`, `grid_move_cell`, `grid_stop`,
`grid_arrived`, `grid_set_tile_cost`, `grid_set_cell_cost`, `grid_block` and `grid_clear` are aliases. Build mode stays
hand-written (the scene's first BuildMode is a different object, not just a different argument order). Checked in
`test_script_vm_aliases` (suite "navigation names").

Group 8 (inventory slots and equipment, branch `claude2/okayscript-one-front-9`): eleven new `Okay.Inventory`
entries written from Inventory, InventoryUI, InventoryOps, Equipment and ItemPickup: `has`, `slot`, `set_slot`,
`capacity`, `select_slot`, `move_stack`, `give`, `equip`, `unequip`, `equipped`, `drop`. The existing `add`, `take`,
`count`, `is_full` and `empty_out` now also find the Inventory on the object's root and read item names through the
item database, as the old names always did (ids work as before). The VM's `inv_remove`, `inv_count`, `inv_has`,
`inv_clear`, `inv_slot`, `inv_set_slot`, `inv_capacity`, `inv_select`, `inv_move`, `inv_transfer`, `equip`, `unequip`,
`equipped` and `drop_item` are aliases; they already took the object last. A third alias helper, `aliasNumberBool`,
keeps the old names' 1 / 0 answers where the shared entry answers yes / no. `slot` still answers `["", 0]` without an
Inventory (scripts index it straight away); the others now warn once when the Inventory, Equipment or Inventory UI is
missing or the equipment slot name is unknown, and answer what the old names answered (0, "" or nothing). Checked in
`test_script_vm_aliases` (suite "inventory slots and equipment") and `test_inventory_script`, which still uses every
old name with its exact answers.

Group 9 (item info, crafting, pickups, loot and behavior trees, branch `claude2/okayscript-one-front-10`): three new
`Okay.Inventory` entries written from ItemDatabase, ItemPickup and LootTable (`item_info`, `spawn_pickup`,
`roll_loot`), and a new `Okay.Behavior` area written from BehaviorTreeRunner (`set_value`, `value`, `run`, `stop`).
`Okay.Inventory.craft` and `can_craft` now read item names through the item database and craft at least once, as
`craft` always did, so `craft` and `can_craft` left the "differs" list. The VM's `item_def`, `craft`, `can_craft`,
`spawn_pickup`, `loot_roll`, `bt_set`, `bt_get`, `bt_run` and `bt_stop` are aliases. `bt_set` / `bt_get` take the
object first, but only when an argument is extra (their first argument is a text key anyway), so a fourth helper,
`aliasNameFirstIfExtra`, keeps that rule. Without a Crafting or Behavior Tree Runner the old names answer 0 as
before and now warn once; a tree file that does not load warns once instead of every call. The navmesh queries
(`nav_path_exists` and the rest) stay hand-written: their from / to points are counted, not named. Checked in
`test_script_vm_aliases` (suites "item info, crafting, pickups and loot" and "behavior tree names"),
`test_inventory_script` and `test_behavior_tree`, which still use the old names with their exact answers.

What is left of step 5 is the 61 "component" rows (the same check against the generated bindings) and the 838
"missing" ones (the API has to grow first).

Not aliased, because running or reading them showed they differ: `action_held` (the VM gives seconds held, the API a
yes/no), `mouse_x` / `mouse_y` (one number each; the API gives a vector), `slow_motion` (arguments the other way round).
The coverage page now lists the done aliases at the top (1,221 built-ins left: same 86, component 166).

### Tests

- Engine scripting suites on the branch (Release, Linux): `scripting`, `okay_api`, `script_api_parity`,
  `okayscript_next`, `okayscript_next_csharp`, `okayscript_csharp`, `csharp_script`, `script_ide`,
  `script_removed_langs`, `script_time`, `scripting_examples`, `localization`, `splines`, `anim_ik_tools`,
  `vs_acceptance`, `lua_script`, `okayscript_engine_lang` and the ten `okayscript_lang_*` (lexer, parser, interpreter,
  native, errors, classes, vm, bytecode, fuzz, language): 27 of 27 passed. Not re-run locally on `origin/main` (its CI
  is the "before").
- `okayscript/native/build.sh --test` (linux-x64): native 286, panic 70, bad 512, interop 23 + 23 + 21, commands 14,
  thread stress 220 runs, selfhost lexer dumps the same for 1,020 files and 2,000 random inputs: all passed; the
  benchmarks ran the same instruction counts (no change above 2%). One `lsp` check failed only because the build was
  outside the source tree (go-to-definition looks for `okay/` beside the program); with `OKAYSCRIPT_LIBRARY` set it
  passes 70 of 70.
- The two differential lexer checks above (0 differences).
- Warning for anyone building the native compiler by hand: `build.sh` does not rebuild objects when a shared header
  (here `Token.hpp`) changes; a stale build segfaulted until its `obj/` folder was removed. CI builds from clean.


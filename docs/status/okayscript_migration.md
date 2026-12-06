# C++ to OkayScript migration tracker

The one record of moving OkayEngine's own code from C++ to OkayScript (owner, 2026-12-04). Every system has a row; a
row never disappears. `python3 scripts/okayscript_migration.py check` checks this page (statuses, plans, line counts,
every engine folder covered); `update` rewrites the Lines column; `count` prints the baseline.

## Ready to migrate: the checklist

What OkayScript must have before batch B1 (and every later batch) starts moving engine code (owner, 2026-12-05:
"finish the renderer and okayscript to a point where [we] can start migrating the engine over to okayscript"). Each
item is done, in progress (with its branch) or not started. "Not merged" means the branch is written and tested but
not on main yet.

| Item | State |
|---|---|
| Interop with the engine's C++: `export "C"` lists, slices and `ref` across the boundary, `defer` (round E8) | in progress: done on `claude/handover-e8-interop`, not merged |
| Visibility (`public`/`internal`/private members), named arguments, `get`/`set` properties (owner points 3, 8, 9) | in progress: done on `claude/handover-syntax-w3`, not merged |
| Structured threads (round E7: `thread.Gather`, `Each`, `Scope`, `spawn`) | in progress: done in PR #1565 (`claude/dreamy-newton-5vql42`), not merged |
| One OkayScript runtime per engine binary, `import engine.*` between systems (C1) | in progress: done on `claude/handover-runtime-c1`, not merged |
| Speed: no migrated system slower than its C++ version | in progress: a path slower than its C++ stays C++ in the engine (Base64's lenient decoder 1.2-1.3x, the UTF-8 whole-text functions 1.3-1.9x: off by default; the PNG filters are not switched); **open:** Adler-32, switched on in the engine since before this checklist, measured 1.6-1.9x the C++ in the interop test on 2026-12-05 (loaded machine; its row says it was at C++ speed), so it needs re-measuring on a quiet machine and, if confirmed, the C++ back until it is fixed; the faster-than-C++ work is on `claude2/okayscript-faster-1` |
| The test-against-C++ harness (`tests/okayscript_compare/`, `tests/test_okayscript_systems.cpp`: each system against its C++ on random inputs, with timings) | done |
| The switch (`cmake/OkayScriptSystems.cmake`: `-DOKAY_OKAYSCRIPT_SYSTEMS=OFF` or `-DOKAY_OKAYSCRIPT_<NAME>=OFF` goes back to the C++ version) | done |
| Windows build: the engine cross-built with MinGW with its OkayScript systems, and run on a real Windows machine | in progress: the MinGW build links them; the real-Windows run that refuses a build without them is on `claude/handover-migrate-1` and has not run yet |
| The OkayRenderer C interface (`engine/include/okay/Render/OkayRenderer/OkayRendererC.h`) usable from OkayScript, for render-side scripts | in progress: the C header is on main (Claude 2's OkayRenderer stage 1); the OkayScript declarations of it (an `extern "C"` module) are not started |

**Who does what.** Claude 2 owns the whole migration: the language, the compiler (`okayscript/native/`,
`tools/okaycodegen/`), the renderer (`engine/src/Render/`) and every batch (`okayscript/engine/` and the engine files the
batch moves). Batches are still claimed one at a time in `docs/lanes.json`, so parallel agents never overlap. A
language gap found during a batch goes to the compiler work first; it is not added inside the batch.

## Rules for a row

- **Statuses**, in order: Not started; Blocked by missing language capability; Missing capability under development;
  Implementation in progress; Integrated into the engine; Under testing; Verified replacement; Original C++
  implementation retired.
- **Integrated into the engine** means the engine's own build compiles the OkayScript code and the engine runs it
  (`cmake/OkayScriptSystems.cmake`, `-DOKAY_OKAYSCRIPT_<NAME>=OFF` goes back to C++). Compiled or tested on its own does
  not count.
- **Verified replacement** needs: the same results as the C++ on the comparison tests (`tests/okayscript_compare/`:
  they include engine headers, so they live outside `okayscript/`) and the engine's own tests,
  speed and memory measured against the C++ (no measured path slower without a fix), error handling and thread use
  checked, and runs on real hardware of every shipped target (Windows x64 first, rule 14). Until then the C++ stays.
- **Retired** means the C++ copy is deleted in the same change that makes OkayScript the only path (rules 17, 19c).
- A wrapper of OkayScript around C++, or C++ around OkayScript, is not a migration. Temporary C++ interop is listed
  under "Temporary interop" below and does not count.
- **Tested on** says "simulated" for our ARM64 simulator and the kernel32 stand-ins, "real" only for runs on real
  machines (named).
- **The real Windows run** of the integrated systems is `.github/workflows/windows-tests.yml` (on every push to main,
  nightly and by hand): it cross-builds the engine with MinGW and its OkayScript systems (the configure step stops if
  they are off), and runs `okayscript_systems` (every system against its C++, with
  `OKAY_REQUIRE_OKAYSCRIPT_SYSTEMS=1`: a build without them fails) and the systems' own tests (`brotli`, `base64`,
  `utf8`, ...) on a windows-latest machine. A row's "Tested on" says "Windows real" only after such a run passed, with
  its run number.
- A blocked row names the missing capability and the plan that builds it; the capability is built (owner: "when
  OkayScript cannot do something, teach OkayScript how to do it"), not the system dropped.

## Baseline (2026-12-04, counted at d5101d35c: main 17751e006 plus OkayScript compiler work)

Lines are every line of tracked C/C++ files (`wc -l`, comments and blank lines in). 1,383,246 lines in 4,731 files:

| Group | Lines |
|---|---|
| Engine (`engine/`) | 489,962 |
| Editor (`editor/`) | 126,095 |
| Launcher (`launcher/`) | 42,162 |
| OkayUI, OkayInput and shared editor/launcher code | 79,655 |
| Player, console, installer and other programs | 39,443 |
| Platform ports (Android, iOS, Xbox, web) | 18,383 |
| Our compilers and build tools (okay-cc, okay-ms, OkayCodegen, okay-build, the OkayScript compiler) | 213,412 |
| Tests (move with the code they test) | 374,134 |

**Why earlier numbers were 660,000 and 829,000:** the 660,000 counted only `engine/`, `editor/` and `launcher/`
(658,219 today). The 829,000 was the sum of the engine audit of 2026-12-02 (design note 23.1), which added our
compiler tools, OkayUI, the script hosts and the OkayScript compiler, left out the tests, and gave rounded figures
from three separate reviews (its rows sum to 839,000; the 829,000 was a sub-total of three classes). This page's
groups replace both; each file is counted once.

## Systems

Rows may overlap where a small port is part of a larger system; the small row is the part being moved first.

| System | C++ code | Lines | Status | OkayScript code | Blocker and plan | Tested on |
|---|---|---|---|---|---|---|
| Checksums (CRC-32, Adler-32) | `engine/include/okay/Core/ImageWrite.hpp`, `engine/src/Core/ImageWrite.cpp` | 432 | Integrated into the engine | `okayscript/engine/core/checksum.okay` (both in the engine: `OKAY_OKAYSCRIPT_CHECKSUMS`; the C++ kept as `Crc32Cpp` and `Adler32Cpp`) | CRC-32: the same results as the C++ on 20,000 buffers in the engine test, 0.99-1.00x its time. Adler-32: the same on 20,000 buffers, 0.97x (was 1.24x until OkayCodegen did 32-bit sums in one instruction, design note 59.6); the engine's two C++ copies are one. Next: a real Windows run, then "Under testing" | linux-x64 real (engine test; Adler-32's engine test so far built by hand, not yet in the CMake build); Windows not yet |
| Inflate (DEFLATE, zlib, gzip decoding) | `engine/include/okay/Core/Inflate.hpp` | 718 | Integrated into the engine | `okayscript/engine/core/inflate.okay` (in the engine: `OKAY_OKAYSCRIPT_INFLATE`, needs the checksums; the C++ kept as `RawIntoCpp`, `ZlibIntoCpp`, `GzipCpp`) | The same success, error message, bytes and input count as the C++ on 28,500 streams in the compiler's interop test (engine-encoded, fixed-Huffman, gzip-wrapped, each damaged, and random bytes; six option sets) and on 1,200 in the engine test; 0.8-1.1x the C++ time on 16 MiB (zlib; measured while a build ran). The decoded bytes go straight into the caller's vector through a C callback (not OkayScript's heap, whose lock covers only OkayScript's own threads). Next: a real Windows run, then "Under testing" | linux-x64 real (interop test and engine test); windows-x64 code through the Linux stand-ins (interop); Windows not yet |
| Deflate (DEFLATE and zlib encoding: PNG saving) | `engine/src/Core/ImageWrite.cpp` | 250 | Integrated into the engine | `okayscript/engine/core/deflate.okay` (in the engine: `OKAY_OKAYSCRIPT_DEFLATE`; the C++ kept as `DeflateCpp`; `ZlibCompress` wraps it) | The same bytes as the C++ on 1,300 inputs in the interop test and 400 in the engine test, all decoded back; 0.83-1.02x the C++ time (the port looks codes up by table and compares matches 8 bytes at a time where the C++ searches and compares bytes; same output). To make the bytes reproducible, the C++ Huffman construction was first changed from the standard library's heap (whose tie order is the library's own) to a fully specified two-queue method; sizes unchanged (9,375,580 against 9,375,645 bytes on 400 inputs). Next: a real Windows run, then "Under testing" | linux-x64 real (interop and engine test, the engine test built by hand); windows-x64 code through the Linux stand-ins; Windows not yet |
| Brotli (RFC 7932 decoding: WOFF2 web fonts) | `engine/src/Core/Brotli.cpp` | 720 | Integrated into the engine | `okayscript/engine/core/brotli.okay` (in `okay_brotli`: `OKAY_OKAYSCRIPT_BROTLI`; the C++ kept as `DecodeCpp`; every dictionary word comes from the C++ `detail::DictionaryWord` through a C callback, so the RFC data has one home) | The same success, error message, bytes and input count as the C++ on 34,000 inputs in the interop test (2,000 random streams that use every part of the format, 12,000 damaged copies, 20,000 random byte strings; six option sets: caps below, at and above the size, trailing bytes allowed) and on 1,800 in the engine test; every reachable error message of the C++ is hit; 0.84-1.00x the C++ time on 16 MiB (three stream shapes, `--release`, a loaded machine). The panic hook moved into its own small library (`okay_okayscript_host`), because `okay_brotli` is linked by the launcher and the browser without the engine. Next: a real Windows run, then "Under testing" | linux-x64 real (interop, `test_brotli` and `test_browser_webfont` through the CMake build, the engine test built by hand); windows-x64 code through the Linux stand-ins (interop); linux-arm64 objects built, not run; Windows not yet |
| PNG row filtering (saving and reading) | `engine/include/okay/Core/PngFilter.hpp` | 120 | Implementation in progress | `okayscript/engine/core/png_filter.okay` (not in the engine build yet; `okay::png::FilterRows` and `UnfilterRow` dispatch under `OKAY_OKAYSCRIPT_PNG_FILTER`) | The same filtered rows, PNG files and unfiltered rows as the C++ on 1,500 images, and the image back after both; but slower: the filter choice 2.1x, unfiltering 1.4x (Average) to 7.5x (Sub; g++ vectorizes these loops). Blocked on language gaps for SIMD: vector `Load`/`Store` through a `ptr`, widening 8-bit lanes to 16-bit, and branch-free selects in the Paeth predictor. Switched in once at parity (rule 2b) | linux-x64 (interop); windows-x64 code through the stand-ins |
| Base64 | `engine/include/okay/Core/Base64.hpp` | 157 | Integrated into the engine | `okayscript/engine/core/base64.okay` (in the engine: `OKAY_OKAYSCRIPT_BASE64` for `Encode`, `DecodePadded` and `DecodeUnpadded`; the C++ kept as `EncodeCpp`, `DecodePaddedCpp`, `DecodeUnpaddedCpp`; `DecodeLenient` stays C++, see the speed) | The same text, bytes and answers as the C++ on 50,000 inputs per function in the interop test and 6,000 in the engine test. The lenient decoder was 1.6x the C++ time: its fast loop kept four table values and every index sum (`text[i + 1]`) in registers, more than the 11 there are, so the text length waited in memory and was read every turn. Fixed in OkayCodegen (`x64/select.cpp`: an index `i + c` becomes the address's displacement; `opt/scalar.cpp`: a narrowing `as` of an already narrow load is a copy) and in the port (the four values joined into one number as they are read): the author measured 0.82-0.91x. **Re-measured 2026-12-05 after round E8 (the port moved to slices) and C1, on a loaded 4-core machine: lenient 1.36x at the step's own commit and 1.49x after the merge, so the claim did not reproduce here; two groups of four a turn, a loop bound worked out once and no `& 255` before a byte store brought it to 1.19-1.33x (load average 7 to 20 during the runs); the lenient decoder stays C++ in the engine (`Base64.hpp`) until it is at or below (the faster-code work, `claude2/okayscript-faster-1`)**; its OkayScript version is still compared in both tests. The strict decoders use the table and keep the count in a register: 0.27-0.28x (the C++ adds one byte at a time to its vector); encode 0.45-0.60x. Next: a real Windows run, then "Under testing" | linux-x64 real (interop and engine test); windows-x64 code through the Linux stand-ins; Windows not yet |
| UTF-8 (whole-text functions) | `engine/include/okay/Core/Utf8.hpp` | 264 | Integrated into the engine | `okayscript/engine/core/utf8.okay`, using okay.core's one `Utf8Decode`/`Utf8Encode` (in the engine: `OKAY_OKAYSCRIPT_UTF8` for `Sanitize`, `Substr`/`Truncate`, `TruncateBytes`, `ToUtf16`, `FromUtf16`, `ToUtf32`; the C++ kept as `SanitizeCpp` and the other `*Cpp`) | The same strings as the C++ on 50,000 texts per function in the interop test and 6,000 in the engine test (valid and broken text, lone surrogates). Speed: the interop test had every function 1.1-1.4x the C++, because `Utf8Decode` was a call per character (too many blocks for the optimizer to inline it). It now checks each byte in turn with no loop and few live values, and is inlined: the author measured the six switched functions at 0.82-0.98x in the interop test. **Re-measured 2026-12-05 (loaded 4-core machine): 1.3-1.6x at the step's own commit and 1.6-1.9x after round E8 moved the port to slices (`Utf8DecodeAt` per character), so the system is integrated but off by default (`DEFAULT_OFF` in `engine/CMakeLists.txt`; `-DOKAY_OKAYSCRIPT_UTF8=ON` builds it in, and the real-Windows test run does) until it is at or below the C++ (`claude2/okayscript-faster-1`).** `Length`, `Offset`, `IsValid`, `IsAscii` and `FromUtf32` are 0.98-1.14x and stay C++ until they are at or below (rule 2b); the per-character ones are the next row. `ToWide`/`FromWide` are C++ around `ToUtf16`/`ToUtf32` (no `wchar_t` in OkayScript; see the capabilities) | linux-x64 real (interop and engine test); others through the stand-ins; Windows not yet |
| UTF-8 (functions called once per character: `Next`, `NextChecked`, `Prev`, `Append`, `CellWidth`) | `engine/include/okay/Core/Utf8.hpp` | 264 | Blocked by missing language capability | `okayscript/engine/core/utf8.okay` (ported, 0 differences on 50,000 texts each; not switched) | Called by C++ loops one character at a time: across the C boundary they are 1.1-1.7x (`CellWidth` 4.3x) the inlined C++. Plan: "Inlining across the C boundary, or moving callers too" below; they switch with their callers (text layout, the text field, the localisation checker) | linux-x64 real (comparison); others simulated |
| Random numbers (PCG32) | `engine/include/okay/Core/Rng.hpp` | 183 | Implementation in progress | `okayscript/engine/core/rng.okay` (0 differences on 100,000 draws; Gaussian within 1 ulp) | NextUInt32 is 1.9x slower when called one number at a time across the C boundary: it switches with its callers (or the compiler gets inlining across objects). `Choose` and generic `Shuffle` need generics over the caller's types: they come with the callers | linux-x64 real (comparison); others simulated |
| Math (vectors, matrices, bounds, noise, IK maths) | `engine/include/okay/Math/**` | 3,342 | Implementation in progress | `okayscript/engine/math/noise.okay`, `vec3.okay`, `bounds.okay` (comparative, 0 differences; not in the engine) | Small inline functions (Vec3 add, AABB test; Raycast is 1.36x) called across the C boundary are slower than inlined C++; they move with their callers (physics, animation). Imports between engine modules work since C1 (design note 78: `import engine.math.vec3`) | linux-x64 real; others simulated |
| Core (loop, time, assets, saves, files, utilities) | `engine/src/Core/**`, `engine/include/okay/Core/**` | 44,881 | Not started | - | - | - |
| Scenes, objects and components | `engine/src/Scene/**`, `engine/include/okay/Scene/**`, `engine/src/Components/**`, `engine/include/okay/Components/**` | 120,135 | Not started | - | - | - |
| Engine modules (particles, weather, vehicles...) | `engine/src/Modules/**`, `engine/include/okay/Modules/**`, `engine/modules/**` | 915 | Not started | - | - | - |
| Rendering and graphics | `engine/src/Render/**`, `engine/include/okay/Render/**`, `engine/src/Graphics/**`, `engine/include/okay/Graphics/**`, `engine/src/Texture/**`, `engine/include/okay/Texture/**`, `engine/include/okay/Environment/**` | 78,040 | Not started | - | Dynamic library loading and calls through function tables (GL, D3D COM) are done (design note 60). SIMD vector types are done too (design note 61). First step: the software rasterizer's triangle loop (`TriangleSpan.hpp`); `raster_bench` already draws the engine's shadow depth raster in `f32x4` with the same checksums at 1.35-1.47x the C++ time, so the compiler gets faster on it before anything switches (rule 2b) | - |
| Platform layer and windowing | `engine/src/Platform/**`, `engine/include/okay/Platform/**` | 27,059 | Not started | - | Dynamic library loading (design note 60) and C callbacks (design note 41) are done, so nothing blocks it | - |
| Audio | `engine/src/Audio/**`, `engine/include/okay/Audio/**` | 6,642 | Not started | - | WASAPI COM calls and ALSA through dlopen are possible now (design note 60) | - |
| Input | `engine/src/Input/**`, `engine/include/okay/Input/**` | 727 | Not started | - | - | - |
| Physics | `engine/src/Physics/**`, `engine/include/okay/Physics/**` | 14,484 | Not started | - | - | - |
| Animation | `engine/src/Animation/**`, `engine/include/okay/Animation/**` | 8,032 | Not started | - | - | - |
| AI and navigation | `engine/src/AI/**`, `engine/include/okay/AI/**` | 6,623 | Implementation in progress | `okayscript/engine/ai/grid_path.okay` (2D grid A*, line test, string pulling: `Navigation::GridPath`, `GridLineClear`, `SmoothGridPath`) and `perception.okay` (sight cone, hearing, `Sense` given the ray's answer; the C++ pure part moved to `AI/PerceptionMath.hpp` so the test can include it), each with a `*_c.okay` C interface; comparative, not in the engine; and `navmesh.okay` (`NavMesh::FindPath` with its lookup grid, nearest polygon, A* over polygons with area mask, area costs and off-mesh edges, and the funnel; the mesh comes in as the C++ keeps it after `Finalize`); `examples/okayscript_ai/path_demo.okay` runs all three | **Pure (portable now):** the 2D grid paths (`NavigationGrid.cpp`, `GridAStar.hpp`; ported), the sight and hearing maths (`Perception.cpp` minus its ray; ported), the navmesh path query (`NavMesh.cpp`, only `SafeCast`; `FindPath` and what it calls ported; `Finalize`, `Raycast`, random points, the file format not yet), carving (`NavMeshCarve.cpp`), the blackboard values (`BtValue`). **Not pure:** the 3D grid fallback (`NavGrid3D.hpp`: physics probes; its sparse reopen-search variant of the A* is not ported), the bake (`NavMeshBake.cpp`: scene colliders, terrain), agents and steering (`NavMeshAgent.cpp`: components, rigidbodies), behavior-tree running (`BehaviorTreeRunner.cpp`: 20 component types), `GridPath2D.cpp` (tilemap components), `Navigation.cpp` (scene cache), `NavMeshSurface.cpp` (files, logging), the sight ray. **Results:** `grid_path_compare` 6,000 searches (3,485 with a route, 2,515 without: walls, cut grids, ends on walls or outside, start = goal, open grids full of ties, prices of 0, below 0, infinite, NaN, wrong-length price lists, 4 and 8 directions, smoothing), 7 bad sizes, 50,000 line tests, 6,000 string pulls: 0 differences; `perception_compare` 200,000 cases each for distance, cone and `Sense`: 0 differences; `navmesh_compare` 10,000 path queries on 400 random meshes (5,793 found, 231 corners reached by an off-mesh edge; holes, slopes, degenerate rectangles, partial portals, second floors, an empty and huge meshes, filtered and not) and 20,000 nearest-polygon queries: 0 differences, but 53 cone answers on the cone's exact edge differ from glibc's `acosf` in its last bit (OkayScript's `math.Acos` is the correctly rounded one; the test checks those against a correctly rounded acos). Mutations seen failing: tie order 1,107 paths, corner rule 235 paths and 116 lines, the degrees constant 543 cones, the funnel's `<=` 2,970 navmesh paths, the area cost 514. **Time** (loaded machine): small grids 0.33-0.64x the C++ time (the C++ rebuilds the whole open grid for every line test while smoothing), one 200x200 priced 8-way search 2.2x (`--release`) to 3.0x (debug), `Sense` 1.6-4.6x (an acos in double and structs across the C boundary); navmesh paths 11.5x (`--release`) to 19-37x (debug), because the port builds the lookup grid (up to 600 x 600 cells) and its scratch lists on every call where the C++ keeps them in the mesh (a mesh handle across the C boundary is not written yet). **Language gaps found:** no constant arrays (`const int[8] X = [...]`, OS1002; module variables instead); no priority queue in the library (a binary heap written in the port); `math.Acos` cannot match the C library's `acosf` bit for bit (no port of a C-library-float result can be exact; the C++ itself differs between Linux and Windows here); a windows-x64 program may not hold `export "C"` (OS2040), so a module that a shipped example imports cannot carry its own C interface; an `export "C"` list names only its own module's functions (OS2180), so the `*_c.okay` files wrap each; no package root, so the modules are named `grid_path`, `perception` and `navmesh` (not `engine.ai.*`) to be importable from beside them; no `List` filled with n copies (Reserve + Push loop). **Next:** a navmesh handle that keeps the grid between calls (then time it again), `Finalize`, `Raycast` and random points; then behavior-tree node evaluation once its scene calls are behind an interface | linux-x64 real (comparison as objects and as a shared library, debug and `--release`; the example, debug and `--release`); windows-x64 code through the stand-ins (comparison and example); windows-x64 programs linked by MinGW, not run here (the okaycodegen-run Windows job runs them); linux-arm64 objects built, not run |
| Gameplay (inventory, combat) | `engine/src/Inventory/**`, `engine/include/okay/Inventory/**`, `engine/src/Combat/**`, `engine/include/okay/Combat/**` | 3,510 | Not started | - | - | - |
| Modeling and file readers | `engine/src/Modeling/**`, `engine/include/okay/Modeling/**` | 13,361 | Not started | - | - | - |
| Streaming and optimization | `engine/src/Stream/**`, `engine/include/okay/Stream/**`, `engine/src/Optimize/**`, `engine/include/okay/Optimize/**` | 5,223 | Not started | - | - | - |
| Game UI | `engine/src/UI/**`, `engine/include/okay/UI/**` | 7,771 | Not started | - | - | - |
| Networking, backend and web browser | `engine/src/Net/**`, `engine/include/okay/Net/**`, `engine/include/okay/Backend/**`, `engine/src/Browser/**`, `engine/include/okay/Browser/**` | 39,208 | Blocked by missing language capability | - | Sockets, TLS through the OS and asynchronous code: plan: `okay.net` sockets over the one OS-call table (Linux system calls, Winsock through `okay.os.layer`), then async tasks on the existing threads and channels (design 23.2, stage 14) | - |
| Script hosts (OkayScript VM, JavaScript, Lua) | `engine/src/Script/**`, `engine/include/okay/Script/**`, `engine/src/Scripting/**`, `engine/include/okay/Scripting/**`, `engine/src/JavaScript/**`, `engine/include/okay/JavaScript/**`, `engine/src/Lua/**`, `engine/include/okay/Lua/**` | 62,110 | Blocked by missing language capability | - | Script values of any type at run time: `dynamic` values in compiled OkayScript are there (design note 62); next the interpreters move | - |
| Visual Scripting | `engine/src/VisualScript/**`, `engine/include/okay/VisualScript/**` | 18,727 | Blocked by missing language capability | - | As the script hosts: `dynamic` values are there (design note 62); next the move itself | - |
| OkayGuard (anti-cheat) | `engine/src/AntiCheat/**`, `engine/include/okay/AntiCheat/**` | 9,014 | Not started | - | OS module and process APIs through dynamic library loading are possible now (design note 60) | - |
| Cryptography | `engine/src/Crypto/**`, `engine/include/okay/Crypto/**` | 2,326 | Not started | - | Rule 18: cryptography is not replaced without an outside review; libsodium stays the default. Kept in C++ until the owner decides | - |
| Debug, testing and automation | `engine/src/Debug/**`, `engine/include/okay/Debug/**`, `engine/src/Testing/**`, `engine/include/okay/Testing/**`, `engine/src/Automation/**`, `engine/include/okay/Automation/**` | 13,275 | Not started | - | - | - |
| C API (the engine's C boundary) | `engine/src/CApi/**`, `engine/include/okay/CApi/**`, `engine/include/Okay.hpp` | 10,442 | Not started | - | Moves last: it is the boundary other languages call | - |
| Editor | `editor/**` | 126,085 | Not started | - | - | - |
| Launcher | `launcher/**` | 42,162 | Not started | - | - | - |
| OkayUI | `okayui/**` | 62,057 | Not started | - | - | - |
| OkayInput | `okayinput/**` | 13,172 | Not started | - | - | - |
| Shared editor and launcher code | `shared/**` | 35,315 | Not started | - | - | - |
| Player, console and installer | `player/**`, `console/**`, `installer/**` | 29,236 | Not started | - | - | - |
| Platform ports | `platform/**` | 18,450 | Not started | - | Platform interfaces (Android NDK, Apple SDK, UWP) stay as the platform needs; our own code in them moves | - |
| The OkayScript compiler (self-hosting) | `okayscript/native/src/**`, `okayscript/src/**`, `okayscript/include/**`, `okayscript/cli/**` | 28,043 | Implementation in progress | `okayscript/native/selfhost/lexer.okay` (the lexer: same tokens as the C++ on every repository file) | - | linux-x64 real |
| Our C/C++ compilers and build tool | `tools/okaycc/**`, `tools/okayms/**`, `tools/okaycodegen/**`, `tools/okaybuild/**`, `tools/okaywinrun/**` | 186,349 | Not started | - | - | - |

## Language capabilities the migration needs

Built in the compiler, runtime or standard library, with tests (design note 23.2 has the full list).

| Capability | State | Design note |
|---|---|---|
| Tables computed while compiling | done: a module variable's starting value may be a call | 57 |
| Arrays over 1 MiB | done: module variables up to 1 GiB | 56 |
| Dynamic library loading, calls through function tables and COM | done: `okay.dylib` in Windows programs and objects and Linux objects (not in static Linux programs); real Windows and ARM64 runs not yet | 60 |
| SIMD vector types | done: ten 16-byte types, SSE2 on x86-64 and NEON on ARM64; real Windows and ARM64 runs not yet | 61 |
| `dynamic` values (run-time types) | done 2026-12-04: okay.dynamic with JSON (design note 62) | 23.2 row 24 |
| Async code and networking (`okay.net`) | planned | 23.2, stage 14 |
| A panic hook for a host program | done: the engine logs a panic in OkayScript code and flushes its log before the process ends (`engine/src/Core/OkayScriptHost.cpp`); recovering from it is not done | 58 |
| Module variables over 1 MiB in objects linked into the engine | planned | 56 |
| C1: one OkayScript runtime per engine binary | done 2026-12-05: the standard library and its heap compiled once (`okayscript build --emit runtime`, in okay_okayscript_host), every system object built with `--shared-runtime`; memory may pass between systems; the four integrated systems' objects 547,474 bytes before, 134,685 after (runtime included); the heap is not locked yet (C5); real Windows and ARM64 runs not yet | 73 |
| Imports between engine modules (`engine.math.vec3` from another engine file) | done 2026-12-05 (C1): `import engine.core.checksum` is found from the engine package root (the folder above the file with `engine/` or `okayscript/engine/`); inflate calls checksum directly, compiled once | 73 |
| `~` (bitwise not) | planned (written as `^ 0xFFFFFFFF` today) | 59 |
| Inlining across the C boundary, or moving callers too (small functions such as Vec3 and PCG32 are slower one call at a time) | planned | 59 |
| A 16-bit text type for Windows (`wchar_t` strings: `ToWide`, `FromWide`, wide Windows paths and API calls) | planned: a UTF-16 text type in okay.os over `ptr<unsigned short>` (the UTF-16 conversions are OkayScript already); then `ToWide`/`FromWide` and the Windows path code move | 59 |

## Temporary interop (does not count as migrated)

- Every integrated system is called from the engine's C++ through `export "C"` functions while its callers are C++.
  This is the boundary, not a wrapper: the system's whole logic is OkayScript. It goes away as callers move.

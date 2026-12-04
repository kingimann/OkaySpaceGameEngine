# C++ to OkayScript migration tracker

The one record of moving OkayEngine's own code from C++ to OkayScript (owner, 2026-12-04). Every system has a row; a
row never disappears. `python3 scripts/okayscript_migration.py check` checks this page (statuses, plans, line counts,
every engine folder covered); `update` rewrites the Lines column; `count` prints the baseline.

## Rules for a row

- **Statuses**, in order: Not started; Blocked by missing language capability; Missing capability under development;
  Implementation in progress; Integrated into the engine; Under testing; Verified replacement; Original C++
  implementation retired.
- **Integrated into the engine** means the engine's own build compiles the OkayScript code and the engine runs it
  (`cmake/OkayScriptSystems.cmake`, `-DOKAY_OKAYSCRIPT_<NAME>=OFF` goes back to C++). Compiled or tested on its own does
  not count.
- **Verified replacement** needs: the same results as the C++ on the comparison tests and the engine's own tests,
  speed and memory measured against the C++ (no measured path slower without a fix), error handling and thread use
  checked, and runs on real hardware of every shipped target (Windows x64 first, rule 14). Until then the C++ stays.
- **Retired** means the C++ copy is deleted in the same change that makes OkayScript the only path (rules 17, 19c).
- A wrapper of OkayScript around C++, or C++ around OkayScript, is not a migration. Temporary C++ interop is listed
  under "Temporary interop" below and does not count.
- **Tested on** says "simulated" for our ARM64 simulator and the kernel32 stand-ins, "real" only for runs on real
  machines (named).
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
| Checksums (CRC-32, Adler-32) | `engine/include/okay/Core/ImageWrite.hpp`, `engine/src/Core/ImageWrite.cpp` | 416 | Implementation in progress | `okayscript/engine/core/` (in progress) | - | - |
| Base64 | `engine/include/okay/Core/Base64.hpp` | 157 | Implementation in progress | `okayscript/engine/core/` (in progress) | - | - |
| UTF-8 | `engine/include/okay/Core/Utf8.hpp` | 264 | Implementation in progress | `okayscript/engine/core/` (in progress), merged with `okayscript/std/core.okay`'s Utf8Decode/Utf8Encode | - | - |
| Random numbers (PCG32) | `engine/include/okay/Core/Rng.hpp` | 183 | Implementation in progress | `okayscript/engine/core/` (in progress) | - | - |
| Math (vectors, matrices, bounds, noise, IK maths) | `engine/include/okay/Math/**` | 3,342 | Implementation in progress | `okayscript/engine/math/noise.okay`, `vec3.okay` (comparative, not in the engine) | Small inline functions (Vec3 add, AABB test) called across the C boundary would be slower than inlined C++; they move with their callers (physics, animation), and Noise's batch functions first | linux-x64 real; others simulated |
| Core (loop, time, assets, saves, files, utilities) | `engine/src/Core/**`, `engine/include/okay/Core/**` | 44,844 | Not started | - | - | - |
| Scenes, objects and components | `engine/src/Scene/**`, `engine/include/okay/Scene/**`, `engine/src/Components/**`, `engine/include/okay/Components/**` | 120,135 | Not started | - | - | - |
| Engine modules (particles, weather, vehicles...) | `engine/src/Modules/**`, `engine/include/okay/Modules/**`, `engine/modules/**` | 915 | Not started | - | - | - |
| Rendering and graphics | `engine/src/Render/**`, `engine/include/okay/Render/**`, `engine/src/Graphics/**`, `engine/include/okay/Graphics/**`, `engine/src/Texture/**`, `engine/include/okay/Texture/**`, `engine/include/okay/Environment/**` | 72,192 | Missing capability under development | - | GL function tables, D3D COM calls and SIMD for the software rasterizer: dynamic library loading and calls through function tables (design 23.2 row 17) and SIMD vector types (row 22) are being built now | - |
| Platform layer and windowing | `engine/src/Platform/**`, `engine/include/okay/Platform/**` | 27,059 | Missing capability under development | - | Window procedures, dynamic library loading (row 17, being built); C callbacks are done (design note 41) | - |
| Audio | `engine/src/Audio/**`, `engine/include/okay/Audio/**` | 6,642 | Missing capability under development | - | WASAPI COM calls and ALSA through dlopen: row 17, being built | - |
| Input | `engine/src/Input/**`, `engine/include/okay/Input/**` | 727 | Not started | - | - | - |
| Physics | `engine/src/Physics/**`, `engine/include/okay/Physics/**` | 14,484 | Not started | - | - | - |
| Animation | `engine/src/Animation/**`, `engine/include/okay/Animation/**` | 8,032 | Not started | - | - | - |
| AI and navigation | `engine/src/AI/**`, `engine/include/okay/AI/**` | 6,623 | Not started | - | - | - |
| Gameplay (inventory, combat) | `engine/src/Inventory/**`, `engine/include/okay/Inventory/**`, `engine/src/Combat/**`, `engine/include/okay/Combat/**` | 3,510 | Not started | - | - | - |
| Modeling and file readers | `engine/src/Modeling/**`, `engine/include/okay/Modeling/**` | 13,361 | Not started | - | - | - |
| Streaming and optimization | `engine/src/Stream/**`, `engine/include/okay/Stream/**`, `engine/src/Optimize/**`, `engine/include/okay/Optimize/**` | 5,223 | Not started | - | - | - |
| Game UI | `engine/src/UI/**`, `engine/include/okay/UI/**` | 7,771 | Not started | - | - | - |
| Networking, backend and web browser | `engine/src/Net/**`, `engine/include/okay/Net/**`, `engine/include/okay/Backend/**`, `engine/src/Browser/**`, `engine/include/okay/Browser/**` | 39,208 | Blocked by missing language capability | - | Sockets, TLS through the OS and asynchronous code: plan: `std.net` sockets over the one OS-call table (Linux system calls, Winsock through `std.os.layer`), then async tasks on the existing threads and channels (design 23.2, stage 14) | - |
| Script hosts (OkayScript VM, JavaScript, Lua) | `engine/src/Script/**`, `engine/include/okay/Script/**`, `engine/src/Scripting/**`, `engine/include/okay/Scripting/**`, `engine/src/JavaScript/**`, `engine/include/okay/JavaScript/**`, `engine/src/Lua/**`, `engine/include/okay/Lua/**` | 62,110 | Blocked by missing language capability | - | Script values of any type at run time: plan: `dynamic` values in compiled OkayScript (design 23.2 row 24), then the interpreters move | - |
| Visual Scripting | `engine/src/VisualScript/**`, `engine/include/okay/VisualScript/**` | 18,727 | Blocked by missing language capability | - | As the script hosts: `dynamic` values (row 24) | - |
| OkayGuard (anti-cheat) | `engine/src/AntiCheat/**`, `engine/include/okay/AntiCheat/**` | 9,014 | Missing capability under development | - | OS process and module APIs through dynamic library loading (row 17, being built) | - |
| Cryptography | `engine/src/Crypto/**`, `engine/include/okay/Crypto/**` | 2,326 | Not started | - | Rule 18: cryptography is not replaced without an outside review; libsodium stays the default. Kept in C++ until the owner decides | - |
| Debug, testing and automation | `engine/src/Debug/**`, `engine/include/okay/Debug/**`, `engine/src/Testing/**`, `engine/include/okay/Testing/**`, `engine/src/Automation/**`, `engine/include/okay/Automation/**` | 13,275 | Not started | - | - | - |
| C API (the engine's C boundary) | `engine/src/CApi/**`, `engine/include/okay/CApi/**`, `engine/include/Okay.hpp` | 10,442 | Not started | - | Moves last: it is the boundary other languages call | - |
| Editor | `editor/**` | 126,095 | Not started | - | - | - |
| Launcher | `launcher/**` | 42,162 | Not started | - | - | - |
| OkayUI | `okayui/**` | 62,052 | Not started | - | - | - |
| OkayInput | `okayinput/**` | 13,172 | Not started | - | - | - |
| Shared editor and launcher code | `shared/**` | 35,312 | Not started | - | - | - |
| Player, console and installer | `player/**`, `console/**`, `installer/**` | 29,232 | Not started | - | - | - |
| Platform ports | `platform/**` | 18,383 | Not started | - | Platform interfaces (Android NDK, Apple SDK, UWP) stay as the platform needs; our own code in them moves | - |
| The OkayScript compiler (self-hosting) | `okayscript/native/src/**`, `okayscript/src/**`, `okayscript/include/**`, `okayscript/cli/**` | 27,057 | Implementation in progress | `okayscript/native/selfhost/lexer.okay` (the lexer: same tokens as the C++ on every repository file) | - | linux-x64 real |
| Our C/C++ compilers and build tool | `tools/okaycc/**`, `tools/okayms/**`, `tools/okaycodegen/**`, `tools/okaybuild/**`, `tools/okaywinrun/**` | 186,355 | Not started | - | - | - |

## Language capabilities the migration needs

Built in the compiler, runtime or standard library, with tests (design note 23.2 has the full list).

| Capability | State | Design note |
|---|---|---|
| Tables computed while compiling | done: a module variable's starting value may be a call | 56 |
| Arrays over 1 MiB | done: module variables up to 1 GiB | 55 |
| Dynamic library loading, calls through function tables and COM | being built | 23.2 row 17 |
| SIMD vector types | being built | 23.2 row 22 |
| `dynamic` values (run-time types) | planned next | 23.2 row 24 |
| Async code and networking (`std.net`) | planned | 23.2, stage 14 |
| A panic hook for a host program (a panic inside the engine becomes an engine error and a crash report instead of ending the process at once) | planned, needed before any system is a verified replacement | 21.3 |
| Module variables over 1 MiB in objects linked into the engine | planned | 55 |

## Temporary interop (does not count as migrated)

- Every integrated system is called from the engine's C++ through `export "C"` functions while its callers are C++.
  This is the boundary, not a wrapper: the system's whole logic is OkayScript. It goes away as callers move.

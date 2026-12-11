# OkayScript for every kind of development: audit and roadmap

Internal record (CLAUDE.md rule 5). Owner, 2026-12-12: "i want okayscript to be able to support all types of
development". This page says, for each kind of development, whether OkayScript can be used for it today, with the file
that proves it, and the stages that take each kind to "Works". The detailed per-feature record stays
`okayscript/LANGUAGE_COMPLETENESS.md` (548 rows, audit of 2026-12-08, updated since); this page does not repeat it, it
points to its row IDs. The web part (servers, backends, WebAssembly, browser and DOM bindings) is its own design,
`docs/design/okayscript_web.md` (being written on `local/okayscript-web`); here it is one row each, by reference.

Checked against main at f4053864f on 2026-12-11.

## Words

- **Works**: a program of that kind can be written in OkayScript today, and a test in the repository shows it.
- **Partly**: some of it works (the row says what), or it works only inside the engine, or only on some targets.
- **Missing**: an OkayScript program of that kind cannot be written today.
- **In progress (local/okayscript-systems)**: another agent is building it now (owner's scope note of 2026-12-12):
  cryptography over libsodium, TLS, response streaming in okay.http, okay.dylib on Linux (a hosted build mode with the
  C library), Unix domain sockets. Not repeated here.
- Paths: `okay/` = `okayscript/okay/`, `src/` = `okayscript/native/src/`, `tests/` = `okayscript/native/tests/`.

## 1. Audit

| Kind of development | Status | What works | What is missing | Evidence (file) |
|---|---|---|---|---|
| Game logic and engine scripting | **Works** | game scripts on the engine's script VM with one engine API for every language; engine systems written in OkayScript and compiled natively into the engine as objects | game scripts are not compiled natively yet (stage 15, `GameScripts.dll`); the VM and the native compiler still differ in places (rows U-*) | `engine/include/okay/Scripting/OkayScriptVM.hpp`, `scripts/okay_api.json`, `cmake/OkayScriptSystems.cmake`, `okayscript/engine/` |
| Command-line tools | **Works** | arguments and options, stdin and buffered I/O, files and folders, exit codes, environment, logging, CSV/INI/TOML/JSON | Ctrl+C and signal handlers (Y-23); Windows console code page (P-3) | `okay/os/cmdline.okay`, `okay/io.okay`, `okay/fs.okay`, `tests/run/os_cmdline.okay`, `tests/run/fs_files.okay` |
| Desktop GUI applications | **Missing** | OkayUI exists, in C++, with a software painter; an OkayScript object can be linked into a C++ program that uses it | an OkayScript program cannot open a window: on Windows a program may call only kernel32 (`src/Check.cpp`, the `kernel32` rule of OS2040), on Linux the X11 protocol needs a Unix domain socket (in progress (local/okayscript-systems)); no OkayUI binding | `okayui/src/OkayUI.cpp`, `okayui/soft/OkayUI_SoftPainter.cpp`, `src/Check.cpp` (OS2040), `tests/interop/` |
| Mobile (Android, iOS) | **Partly** | game scripts run in the engine on phones through the VM; the engine's Mobile system has OkayScript parts (`engine/platform/mobile.okay`) | no android-arm64 or iOS target (P-7, P-8); OkayScript engine objects are off on Android and iOS, the C++ copy is used (I-22) | `engine/include/okay/Platform/Mobile.hpp`, `okayscript/engine/platform/mobile.okay`, `src/Target.hpp`, `cmake/OkayScriptSystems.cmake` |
| Servers and backends | **Partly** | TCP, UDP, DNS, a poller, `await` on sockets, an HTTP/1.1 client and server | TLS and streaming (in progress (local/okayscript-systems)); the rest of the plan is in `docs/design/okayscript_web.md` | `okay/net.okay`, `okay/http.okay`, `tests/run/async_net.okay` |
| Web frontend | **Missing** | - | no WebAssembly target (P-9), no JavaScript or DOM binding; the plan is `docs/design/okayscript_web.md` | `src/Target.hpp` (three targets) |
| Systems programming | **Partly** | raw pointers in `unsafe`, `ptr<void>`, pointer arithmetic, heap calls, raw system calls, atomics, threads, 16-byte SIMD (Experimental), `@packed`/`@align`, C objects both ways | calling C from a program on Linux (I-4, I-12: in progress (local/okayscript-systems)); inline assembly (Y-5), `volatile` (Y-13), signals (Y-23), memory-mapped files (Y-24), static and shared libraries (Y-18, Y-19), CPU intrinsics (Y-6) | `okay/mem.okay`, `okay/sync.okay`, `tests/run/pointer_gaps.okay`, `tests/run/simd_float.okay` |
| Embedded and bare metal | **Partly** (Experimental) | `--freestanding --entry NAME`: no OS layer, start code without system calls, OS calls refused (OS2241), a panic handler | no heap, no `volatile`, no sections or linker control (Y-14), linux-x64 and linux-arm64 ELF only (no 32-bit or microcontroller target), never run on real hardware | `src/Driver.cpp` (`--freestanding`), `tests/freestanding/run_freestanding.sh` |
| Data processing and scientific computing | **Partly** | `double`/`float` and sized integers, checked and wrapping arithmetic, okay.math (Erf, Gamma, hyperbolics...), `List`, `Map`, sorted collections, CSV/JSON, threads with `Gather`/`Each`, SIMD | no matrix or n-dimensional array module, no complex numbers, no 256-bit SIMD; local arrays over 1 MiB refused (OS2021); okay.math is slower than the C library (the wiki says about 2.1x, CLAUDE.md rule 2b says about 6x for parts; the benchmark check keeps it from getting worse) | `okay/math.okay`, `okay/collections.okay`, `okay/csv.okay`, `tests/math/` |
| Databases | **Missing** | the engine (C++) talks to Postgres through PostgREST over HTTP (`okay/Backend/Database.hpp`); OkayScript has an HTTP client that could do the same | no SQL client (no Postgres wire protocol), no file database, no SQL reader in okay.*; Postgres logins need SCRAM-SHA-256 and TLS (in progress (local/okayscript-systems)) | `engine/include/okay/Backend/Database.hpp`, `okay/http.okay` |
| Scripting and automation | **Works** | programs without `main` (top-level statements), `okayscript run file.okay`, starting programs with pipes, waiting, killing, environment changes, `fs.Walk`, temporary files, regular expressions | signals; no glob patterns or shell-style pipelines in one call | `okay/process.okay`, `okay/os.okay` (`SetEnv`), `okay/regex.okay`, `tests/run/os_process.okay`, `tests/commands.sh` |
| Testing tools | **Works** | `@test` functions, `okayscript test` with each test in its own process, `--filter`, `--release`; `test.Equal`, `True`, `Near` | no setup/teardown, no table tests, no benchmarks in the runner; Windows unverified (D-27) | `okay/test.okay`, `src/Test.cpp`, `tests/testcmd/run_testcmd.sh` |
| Packaging (packages, modules, versions) | **Missing** before this work (D-29) | modules found beside the importing file, beside the program and in the standard library | no project manifest, no dependencies, no versions, no lock file, no package server; a library could only be shared by copying it next to each program | `src/Frontend.cpp` (`FindModule`) |
| Tooling (editor, debugger, formatter, docs) | **Partly** | language server (diagnostics, hover, completion, rename, references...), `okayscript debug` (gdb on our DWARF; PDB on Windows), `fmt`, `doc`, `profile`, `migrate`; a VS Code extension is written | the VS Code extension was never run in VS Code (D-15); no semantic tokens or inlay hints (D-12); no debug adapter for editors; no incremental or parallel compile (D-20, D-21) | `src/Lsp.cpp`, `tests/lsp/test_lsp.py`, `tools/okayscript-vscode/`, `src/Debug.cpp`, `src/Format.cpp`, `src/Doc.cpp` |
| Concurrency | **Works** | threads with race checks, `Atomic`, `Mutex`, `RwLock`, `Condition`, `Once`, `WaitGroup`, `Channel` with select and time limits, structured `Gather`/`Each`/`Scope`, `async`/`await` with an executor and timers | task cancellation, timeouts and WhenAll/WhenAny (Q-26 to Q-28); an IOCP / io_uring backend | `okay/thread.okay`, `okay/sync.okay`, `okay/async.okay`, `tests/run/thread_gather.okay`, `tests/run/async_tasks.okay` |
| Interop: C | **Partly** | `export "C"` and `extern "C"` in objects on all three targets, structs by value, callbacks, varargs calls, C++ exceptions through our frames, one shared runtime; `okay.dylib` on Windows | a Linux program calling a C library (I-4) and `okay.dylib` on Linux: in progress (local/okayscript-systems); no C header writer or reader (I-18, I-19) | `tests/interop/`, `tests/run_interop.sh`, `okay/dylib.okay` |
| Interop: C++ | **Partly** (by design) | through C functions only (decision: no C++ name mangling); about 66 engine ports linked this way | classes across the boundary (not planned) | `cmake/OkayScriptSystems.cmake`, `tests/okayscript_compare/interop/` |
| Interop: C#, Lua, JavaScript | **Partly** | inside the engine all four languages call the same engine API, described once | no direct calls between an OkayScript program and C#, Lua or JS code; JS interop for the browser is in the web plan | `scripts/okay_api.json`, `engine/include/okay/Scripting/CSharpScriptVM.hpp`, `engine/include/okay/Lua/Lua.hpp`, `engine/include/okay/JavaScript/JavaScript.hpp` |
| Cryptography | **In progress (local/okayscript-systems)** | - | a module over libsodium (rule 18) | - |
| Cross-compilation targets | **Partly** | linux-x64 (Complete), linux-arm64 and windows-x64 (Experimental: real runners pass a selected set) from any Linux host; `--freestanding` ELF | windows-arm64 (P-5), macOS (parked, rule 14), Android (P-8), iOS (P-7), WebAssembly (P-9) | `src/Target.hpp`, `src/Target.cpp`, `tests/target_programs.sh`, `.github/workflows/okaycodegen-run.yml` |

**Count**: Works 5 (game logic, command-line tools, scripting, testing tools, concurrency); Partly 10; Missing 4
(desktop GUI, web frontend, databases, packaging); In progress elsewhere 1
(cryptography), plus parts of four rows.

## 2. Where language gaps block a domain

From `okayscript/LANGUAGE_COMPLETENESS.md` and the wiki's
[Language-Development-Roadmap](../wiki/okayscript/Language-Development-Roadmap.md):

| Gap (row IDs) | Blocks |
|---|---|
| No packages or manifest (D-29) | reusable libraries in every domain; the owner's "backend functionality as reusable OkayScript libraries" |
| A program cannot call C (I-4, I-12) | desktop GUI on Windows (user32/gdi32), any system library on Linux, systems programming; in progress elsewhere |
| Script VM and native compiler differ (U-1 to U-18; work order steps 6 to 9) | game logic as one language; game scripts compiled natively (stage 15) |
| Three targets only (P-5, P-7, P-8, P-9) | mobile programs, web frontend, Windows on ARM |
| No `volatile`, sections, inline assembly, custom entry beyond `--entry` (Y-5, Y-13, Y-14) | embedded and bare metal |
| No cancellation or timeouts for tasks (Q-26 to Q-28); no IOCP / io_uring | long-running servers |
| No matrix/array module; okay.math speed; no 256-bit SIMD (Y-9) | scientific computing |
| No incremental or parallel compile (D-20, D-21) | large projects in any domain |

## 3. Roadmap

Each stage names what proves it. Stages are in dependency order inside a domain; the shared foundations below come
first because they unlock several domains at once.

### Shared foundations

| # | Foundation | Unlocks | State |
|---|---|---|---|
| F1 | **Packages**: a manifest, local dependencies with versions, module lookup through them (stage 1); a lock file with SHA-256 sums (stage 2, through the libsodium module); our own package server on Supabase storage with `pkg publish`/`fetch` and signatures (stage 3, rule 19b, rule 18) | every domain | stage 1 being built on `local/okayscript-domains` (not merged) |
| F2 | **Calling C from programs** (hosted build mode, `okay.dylib` on Linux, Unix sockets) | GUI, systems, databases over system libraries | in progress (local/okayscript-systems) |
| F3 | **A window and OkayUI for programs**: `okay.window` (open a window, events, put pixels: Win32 through the kernel32-style import list extended to user32/gdi32, X11 over a Unix socket), then OkayUI's software painter reached from OkayScript | desktop GUI, tools with a UI, mobile UI later | not started; needs F2's Unix sockets on Linux |
| F4 | **New targets**: WebAssembly (web plan), android-arm64 shared objects (AAPCS64 objects exist, P-8), windows-arm64 | web, mobile, Windows on ARM | not started (wasm: see the web plan) |
| F5 | **One language for scripts and programs** (work order steps 6 to 9 of the completeness file) | game logic, engine scripting, mobile games | in progress on `claude/okayscript-lang-10`, `-lang-11` |
| F6 | **Freestanding runtime**: a heap over a given memory block, `volatile`, sections and a linker map, inline assembly | embedded, bare metal, systems | `--freestanding` Experimental; the rest not started |

### Per domain

| Domain | Stage 1 | Stage 2 | Stage 3 | Proof of "Works" |
|---|---|---|---|---|
| Game logic | natively compiled game scripts (`GameScripts.dll`, stage 15) after F5 | hot reload of the native scripts | - | a sample game's scripts built natively, same results as the VM in `tests/both/` |
| Command-line tools | Ctrl+C handler (Y-23) | console colours and code page on Windows | - | `tests/run/` program that catches Ctrl+C, run on real Windows |
| Desktop GUI | F3 `okay.window` on Windows (user32/gdi32 imports) | X11 over a Unix socket (after F2) | OkayUI widgets from OkayScript (binding over the C ABI first, port later) | an example program that opens a window with a button and a text box, run on real Windows |
| Mobile | android-arm64 shared object target (F4) | OkayScript engine objects on in Android builds (I-22) | iOS (needs macOS un-parked) | a game built for Android with native OkayScript, run on a device (unverified until then) |
| Servers and backends | see `docs/design/okayscript_web.md` | task cancellation and timeouts (Q-26 to Q-28) | io_uring / IOCP | the web plan's proofs |
| Web frontend | see `docs/design/okayscript_web.md` (WebAssembly target, JS interop, DOM) | - | - | the web plan's proofs |
| Systems programming | F2 (in progress elsewhere) | `volatile`, inline assembly, signals, memory-mapped files | static and shared library output, C header writer | `tests/run/` and `tests/interop/` programs per feature |
| Embedded | F6 heap over a given block and `volatile` | sections and a linker map | a 32-bit Arm (Cortex-M) target | a freestanding program run in a simulator, then on a board |
| Data and science | `okay.matrix`: dense matrices and vectors of any number type, with tests against hand-worked values | okay.math to within 2x of the C library everywhere | 256-bit SIMD, parallel loops over arrays | `tests/math/run_math.sh`, benchmark rows |
| Databases | a Postgres client over its documented frontend/backend protocol v3 on okay.net (needs TLS and SCRAM-SHA-256 from F2's crypto) | an SQL reader for a small file database of our own | - | a test against a local Postgres in CI; the file database's own tests |
| Scripting and automation | glob patterns and a one-call pipeline helper in okay.process | signals | - | `tests/run/` programs |
| Testing tools | setup/teardown, table tests | benchmarks in `okayscript test` | run on real Windows | `tests/testcmd/run_testcmd.sh` |
| Packaging | F1 stage 1 (this work) | F1 stage 2 lock file with sums | F1 stage 3 our server, publish/fetch, signatures | `tests/pkg/run_pkg.sh` |
| Tooling | the VS Code extension tried in VS Code | semantic tokens, inlay hints, a debug adapter | incremental compile | `tests/lsp/test_lsp.py`, a recorded VS Code session |
| Concurrency | cancellation and timeouts for tasks | WhenAll / WhenAny | io_uring / IOCP | `tests/run/async_*` |
| Interop | F2 | C header writer and reader (I-18, I-19) | C#/Lua calls through the engine API from programs (only if asked) | `tests/interop/` |
| Targets | F4 windows-arm64 | android-arm64 | wasm (web plan) | `tests/target_programs.sh` on each, real runners |

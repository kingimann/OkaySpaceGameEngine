# OkayScript capability tracker

The one capability tracker the owner asked for (2026-12-12, `docs/design/okayscript_mandate.md`, section 17: "Maintain a
centralized capability tracker"). Internal record (CLAUDE.md rule 5). It has three parts: the audit of the toolchain the
request opens with, one row per capability of sections 1 to 16, and the dependency-aware roadmap.

Other records, not repeated here: the per-feature language record `okayscript/LANGUAGE_COMPLETENESS.md` (548 rows, IDs
such as I-4 or D-29 below point into it), the web plan `docs/design/okayscript_web.md` (being written on
`local/okayscript-web`), and the wiki's [Language-Development-Roadmap](../wiki/okayscript/Language-Development-Roadmap.md).
The earlier domain audit, `okayscript_domains.md`, is merged into this page.

Checked against main at f4053864f (2026-12-11/12).

## How a status is given

The owner's five statuses, exactly one per row:

| Status | Rule used here |
|---|---|
| **Not implemented** | no OkayScript code does it. |
| **Partially implemented** | some of it exists (the row says what is missing), or it exists only inside OkayEngine, or only in C++ with no OkayScript way in. |
| **Implemented but untested** | the code is there and claims to do it, but no test of it was seen to pass for this tracker. Engine features reached through the script API are here: their C++ tests exist (`tests/test_okay_api.cpp` and others) but main's full Ubuntu test run was red when this was written (commit 18cc1bd), so none was seen to pass. |
| **Tested and functional** | a positive test and a negative test (a refused program in `tests/bad/` or a panic in `tests/panic/`) were seen to pass in the run listed under "Test runs" below. Unless a row says otherwise this is on linux-x64 only. |
| **Production-ready** | tested and functional, and used by a reference application of section 16. None of section 16's applications is finished yet (OpenWar, outside this repository, is the first real one and still works around gaps), so no row is Production-ready. |

Paths: `okay/` = `okayscript/okay/`, `src/` = `okayscript/native/src/`, `tests/` = `okayscript/native/tests/`,
`engine:` = `okayscript/engine/` (engine systems written in OkayScript). "In engine only" means a game script can use it
through the script API (`scripts/okay_api.json`, one API for OkayScript, C#, Lua and JavaScript), but a standalone
OkayScript program cannot.

**Being built by other agents now (not merged)** — rows name them in the last column:
- **wasm**: branch `claude/okayscript-wasm` (`docs/design/okayscript_wasm.md`): the wasm32 back end, its validator and
  JavaScript loader, JavaScript interop, `okay.web` (DOM, events, storage), server-side wasm on Deno (Edge Functions).
- **web**: `/home/user/osweb`, branch `local/okayscript-web` (`docs/design/okayscript_web.md`): WebAssembly, JS interop,
  browser and DOM bindings, HTTP server and WebSocket libraries.
- **systems**: `/home/user/oscrypto`, branch `local/okayscript-systems`: cryptography over libsodium, TLS, response
  streaming in okay.http, okay.dylib on Linux (a hosted build mode with the C library), Unix domain sockets.
- **unify**: `/home/user/osuni`: one language for the script VM and the native compiler.
- **diag**: `/home/user/osdiag`: compiler diagnostics and the language server.
- **db**: another session, branch `claude/okayscript-db`: databases (section 6): the SQLite file format and an SQL engine, the PostgreSQL, MySQL, SQL Server and Redis protocols, one interface, pooling, migrations, a query builder.
- **workflow**: another session, branch `claude/okayscript-workflow`: the developer workflow (sections 11 and 12): the package and dependency manager, `okayscript new <template>`, build/run/test/publish commands, the project file.

**Third-party code** is allowed for cryptography and TLS only (owner, 2026-12-12: "third party only for crpyto").
Every other row that other languages solve with a library is marked **own** in the roadmap: our own implementation
required, written from the public specification (CLAUDE.md rule 19a).

## Test runs behind "Tested and functional"

Run by this audit on 2026-12-12, with the compiler built from main f4053864f (`okayscript/native/build.sh`, linux-x64 host):

| Suite | Result |
|---|---|
| `tests/run_tests.sh` (`OKAYSCRIPT_TARGET=linux-x64`) | native programs 402 passed, panic programs 84 passed, bad programs 875 passed, warnings 9 passed, 0 failed |
| `tests/testcmd/run_testcmd.sh` (`okayscript test` and `doc`) | 12 passed, 0 failed |
| `tests/freestanding/run_freestanding.sh` | 10 checks passed |
| `tests/fmt/run_fmt.sh` | every file of main formatted and compared (the one failure it showed was a file of this work in progress, since fixed) |
| `tests/lsp/test_lsp.py` | **138 of 139 passed; 1 failed**: "lsp definition in the standard library: got nothing" (seen twice; reported to **diag**) |
| `tests/run_interop.sh` (linux-x64) | 108 interop programs passed, 0 failed |
| `tests/debug/run_debug.sh` | ok (`--no-launch`, no debugger, a gdb session with List, Map, string and string_view, `--mi`) |
| `tests/profile/run_profile.sh` | ok (110 samples) |
| `tests/commands.sh` | 56 passed, 0 failed |
| `tests/both/run_both.sh` (native and script VM agree) | 968 passed, 0 failed |
| `tests/window/run_window.sh` (this work, against Xvfb) | 12 checks passed (events, controls, widgets, Unicode text and its fallback, errors, three authorization cases, the text editor driven from outside: its output, its exit code, the file it saved) |

Not run for this tracker (rows that rest on them say "untested (here)"): the linux-arm64 and windows-x64 runs of
`run_tests.sh`, the arm64 and Windows interop runs, the VM's C++ tests, and every engine test.


## 0. Audit of the toolchain

| Part | What is complete | What is incomplete or missing | Needs an architectural change |
|---|---|---|---|
| Compiler (`okayscript build/run/check`, `src/`, OkayCodegen) | sized numbers, structs, classes with reference counts and `weak`, generics, interfaces, enums with data and `match`, closures, typed errors, ownership and borrowing, threads with race checks, `async`/`await`, compile-time code; optimizer about even with `g++ -O2` (geometric mean, benchmark check) | inline assembly, `volatile`, static/shared library output, several targets (below); release compile time on huge functions (D-22) | none for the native compiler itself |
| Runtime | static executables with no C runtime (ELF, PE with kernel32 only), panics with stack traces, the async executor, thread start-up | signals (Y-23), stack overflow as a panic on ARM64 and Windows (Y-30); a program cannot call a C library on Linux (I-4: **systems**) | the hosted mode (C library) beside the no-C-runtime mode: **systems** |
| Script VM (`okayscript script`, the engine's game scripts) | runs game scripts, async tasks once a frame, typed numbers in `okayscript script` | 137 rows where the VM and the compiler differ (section U of the completeness file) | **one language** for scripts and programs: **unify** (work order steps 6 to 9) |
| Standard library (`okay.*`, 33 modules, about 30k lines) | text, collections, maths, files, folders, processes, clocks, dates (UTC), threads, sync, async, networking, HTTP/1.1, JSON, CSV, INI, TOML, XML, regular expressions, Base64, checksums, logging, random numbers, tests | time zones, Unicode tables, localization, compression and archives (the engine's OkayScript ports exist, not in `okay.*`), images, audio, PDF, email, matrices, a database client; the VM has a different library surface (U-16) | none: modules are the right shape |
| Module system | `module a.b` / `import a.b`, files found beside the importing file, beside the program, in the standard library; `engine.*` found from the repository; cycles refused (OS2028) | no project manifest, no dependencies, no versions, no library search path (D-29) | a **package system**: In progress (other session) — **workflow** |
| Targets | linux-x64 (Complete), linux-arm64 and windows-x64 (Experimental: real runners pass a selected set), `--emit obj` on all three, `--freestanding` ELF | windows-arm64, macOS (parked, rule 14), Android, iOS, 32-bit microcontrollers; wasm32 is Experimental (**wasm**) | none for wasm32: OkayCodegen has its back end (**wasm**) |
| Package management | - | everything (D-29): manifest, dependencies, lock file, server, publishing | In progress (other session) — **workflow** |
| Tooling | `okayscript lsp` (diagnostics, hover, completion, rename, references, signature help), `fmt`, `doc`, `test`, `debug` (gdb, PDB), `profile` (Linux x86-64), `migrate`; a VS Code extension written | the extension never run in VS Code (D-15); semantic tokens and inlay hints (D-12, **diag**); no REPL, no linter beyond warnings OS3001 to OS3006, no benchmark runner, no project templates, no SDK manager | none |
| Documentation | the wiki source `docs/wiki/okayscript/` (24 pages), every example compiled and run by `scripts/wiki_examples.py` | tutorials per kind of development are not written; the wiki has no Packages page before phase 1 | none |

## 1. Web development (section 1) — all rows: plan and work in **web**

| Capability | Status | Evidence | Note |
|---|---|---|---|
| WebAssembly compilation | Tested and functional (Chromium only) | `okayscript build --target wasm32` (`tools/okaycodegen/wasm/`, our own validator `check_wasm`); `tests/wasm/run_wasm.sh`: 709 of 748 native test programs give the native output in headless Chromium; negative `tests/bad/web_on_linux.okay` | P-9; **wasm** (`docs/design/okayscript_wasm.md`); no files or processes in a page, not yet Firefox/Safari |
| JavaScript interoperability | Tested and functional (numbers, bool, char, enums, pointers, strings, slices of numbers as typed arrays, structs as objects) | `export "C"`/`extern "C"` as the module's exports and imports; `tests/wasm/interop/`; negative `tests/bad/wasm_boundary_struct.okay`, `wasm_boundary_slice.okay`, `wasm_extern_string_result.okay` (OS2264, OS2041) | **wasm** |
| Browser API bindings | Partially implemented | `okay/web.okay` (events, timers, frame calls, title, console, storage), the loader's `okay_web_*` imports; `tests/wasm/web/counter.okay`; fetch (`okay/web/fetch.okay`), a WebSocket client, IndexedDB and canvas 2D (`okay/web/websocket.okay`, `indexeddb.okay`, `canvas.okay`; `tests/wasm/socket`, `storage`, `canvas`; branch `claude/okayscript-web-9`, Experimental) | **wasm**; HTTP requests through the page's fetch (okay.http's Send, Get, Post; `tests/wasm/fetch/`); no WebGL or WebGPU yet |
| DOM manipulation | Tested and functional (Chromium only) | `okay.web` `Element` (find, make, text, attributes, styles, classes, values, append, remove, focus, events); `tests/wasm/web/run_web.js` and the reference app `examples/okayscript_web/todo` (`run_todo.js`); negative `tests/bad/web_on_linux.okay` (OS2265) | **wasm** |
| Reactive user interfaces | Not implemented | - | **web** |
| Reusable UI components | Not implemented | - | **web** |
| HTML and CSS generation | Not implemented | - | `engine:core/css_color.okay` reads CSS colours only |
| Client-side routing | Not implemented | - | **web** |
| Server-side routing | Partially implemented | `okay/http.okay` (`Serve` takes one handler) | no router: the handler reads `Request.target` itself |
| Server-side rendering | Not implemented | - | **web** |
| Forms and validation | Not implemented | `okay/text.okay` has percent-decoding only | **web** |
| Browser storage | Tested and functional (localStorage; IndexedDB Experimental) | `web.Store`, `Stored`, `Forget`; `tests/wasm/web/run_web.js`; IndexedDB as a key/value store (`okay.web.indexeddb`, `tests/wasm/storage`, branch `claude/okayscript-web-9`) | **wasm**; headless Chromium only |
| HTTP clients and servers | Tested and functional (HTTP/1.1, no https) | `tests/run/http_server.okay`, `tests/run/http_messages.okay`; negative `tests/bad/http_get_without_try.okay` | https: **systems** (TLS) |
| REST APIs | Partially implemented | `okay/http.okay` + `okay/json.okay` | no router, no JSON body binding helper |
| WebSockets | Not implemented | - | **web** |
| Sessions and cookies | Not implemented | `okay/http.okay` header comment: cookies not handled | **web** |
| Authentication and authorization | Not implemented | - | needs crypto (**systems**) |
| File uploads and downloads | Partially implemented | `okay/http.okay` (whole bodies, Content-Length and chunked) | no multipart/form-data; streaming: **systems** |
| Web development server | Not implemented | - | **web** |
| Hot reload | Partially implemented (web) | the engine reloads game scripts: `engine/include/okay/Scripting/ScriptHotReload.hpp`; web pages reload on a change and the back end restarts (`okay.http.dev`); an OkayScript front end is built again when a file it uses changes (`okayscript serve --app`, `tests/wasm/hotreload`, branch `claude/okayscript-web-9`) | **web**; no state-keeping module swap |
| Production web application packaging | Tested and functional (Experimental) | `okayscript build --target wasm32 --site <folder> --package` (hashed names, gzip copies), `--source-map`; `tests/wasm/notes/run_packaged.js` (branch `claude/okayscript-web-9`) | **web**; not tried on a real static host yet |

## 2. Desktop applications (section 2)

Before this work no OkayScript program could open a window. Now `okay.window` and `okay.window.controls` (branches
`local/okayscript-domains` and `local/okayscript-desktop`, not merged) open windows on Linux through our own X11
protocol code, without OkayEngine, tested against a private Xvfb display by
`okayscript/native/tests/window/run_window.sh` (12 checks: events, controls, widgets, Unicode text and its fallback,
four bad display names, a refused and an accepted MIT-MAGIC-COOKIE-1, and the reference text editor run as its own
program and driven from outside by `editor_driver.okay`, with the files it saved compared on disk) plus
`tests/run/window_canvas.okay` and `tests/run/window_textedit.okay` (linux-x64, the ARM64 simulator, the Windows
stand-ins) and `tests/bad/window_open_without_try.okay`, `tests/bad/controls_field_without_ref.okay`,
`controls_textarea_without_ref.okay`, `controls_list_state_without_ref.okay`, `controls_dialog_result_ignored.okay`.
Windows: the same API over user32, gdi32 and comdlg32 loaded while the program runs (okay.os.layer's loader, shared with
okay.dylib), built for windows-x64 and started through the kernel32 stand-ins, which have no user32
(`tests/run/window_windows.okay` stops at Open there); **unverified** until it runs on a real Windows machine
(`window_windows.real.out`, through `target_programs.sh` in `okaycodegen-run`). Text beyond Latin-1 on X11: drawn with a
Unicode server font when there is one (`tests/window/unicode.okay`); `?` with `fixed`. Not yet: macOS (parked), Wayland,
a local X server through its Unix socket (Unix sockets: **systems**). OkayUI stays the C++ toolkit of the engine's
tools; `okay.window.controls` is the programs' side, in OkayScript, until a program can call OkayUI (a C library call
from a program: **systems**) and the two can be compared.

| Capability | Status | Evidence | Note |
|---|---|---|---|
| Windows and application management | Partially implemented | `okay/window.okay`: open, title, place and size, close, Close/Resize/Redraw/focus events; `tests/window/events.okay`; Windows back end (user32, gdi32) built, `tests/run/window_windows.okay` | tested on Linux X11; Windows unverified (stand-ins have no user32); no macOS |
| Buttons, text fields, menus, UI controls | Tested and functional (Linux X11) | `okay/window/controls.okay`: label, button, check box, one-line text field, multi-line `TextArea` (caret, selection by mouse and keys, scrolling, copy/cut/paste, undo/redo, line numbers), `ListBox`, scroll areas, menu bar, context menus, status line; `tests/window/controls.okay`, `widgets.okay`, `tests/run/window_textedit.okay`, the text editor's run | no caret in the one-line field, no Tab focus order, no keyboard menus; Windows unverified |
| Responsive layouts | Partially implemented | `okay.window.controls` rows and fields that reach the window's edge, `Resize` events | no grid or constraints |
| File and folder dialogs | Partially implemented | `controls.FileDialog` + `Form.ShowFileDialog` (Open, Save as; drawn from okay.fs on X11), `Display.ChooseFile`; `tests/window/widgets.okay` (a missing file refused, a folder gone into, Up, a file chosen), the text editor's run | no folder-only dialog; the Windows system dialogs: see the Windows row |
| Notifications | Not implemented | - | |
| System tray applications | Not implemented | - | |
| Clipboard access | Partially implemented | `Display.SetClipboard`, `Display.Clipboard` (ICCCM CLIPBOARD, UTF-8), tested through the server in `tests/window/events.okay`; text areas copy, cut and paste through it (`tests/window/widgets.okay`, the text editor); Windows: CF_UNICODETEXT, unverified | tested on Linux X11 only |
| Drag and drop | Not implemented (for programs) | OkayUI C++: `okayui/src/OkayUI_DragDrop.cpp` | |
| Printing | Not implemented | - | |
| Accessibility | Not implemented | - | |
| Multiple windows | Tested and functional (Linux X11) | several windows on one `Display`, events say which (`tests/window/events.okay`); the text editor's File > New window, each window with its own form and file, driven in its run | Windows unverified |
| Hardware-accelerated graphics | Not implemented (for programs) | `okay.window` draws with the CPU and sends pixels; OkayRenderer is C++ (bgfx) | |
| Native operating system integration | Partially implemented | `okay/os.okay`, `okay/process.okay`, `okay/fs.okay` (files, processes, environment) | no shell integration, registry, desktop files |
| Application packaging and installers | Not implemented (for programs) | OkayInstaller is C++ (`docs/engine/okayinstaller_plan.md`) | |
| Automatic application updates | Not implemented (for programs) | the launcher's updater is C++ | |
| Simulated input for UI tests and automation | Tested and functional (Linux X11) | `Display.SimulateKey/Move/Button`, `RequestClose` over XTEST; `tests/window/`; `Unsupported` without XTEST | not in the owner's list; added because the tests need it |

## 3. Mobile applications (section 3)

| Capability | Status | Evidence | Note |
|---|---|---|---|
| Native application compilation and packaging | Not implemented | `src/Target.hpp` (no android-arm64, no iOS) | P-7, P-8 |
| Touch and gesture handling | Partially implemented (in engine only) | `scripts/okay_api.json` area Input; `okayui/src/OkayUI_Touch.cpp` (C++) | |
| Responsive mobile interfaces | Partially implemented (in engine only) | `scripts/okay_api.json` area UI | |
| Camera access | Not implemented | - | |
| Microphone access | Not implemented | - | |
| Device sensors | Not implemented | - | |
| GPS and location services | Not implemented | `engine/include/okay/Platform/Mobile.hpp` asks permission only (C++) | |
| Notifications | Not implemented (for OkayScript) | `engine/include/okay/Platform/Mobile.hpp` local notifications (C++) | |
| Local storage | Partially implemented (in engine only) | `scripts/okay_api.json` areas Save, Store | |
| Secure credential storage | Not implemented | - | needs the platform key stores |
| Background tasks | Not implemented | - | |
| Application permissions | Not implemented (for OkayScript) | `engine/include/okay/Platform/Mobile.hpp` (C++) | |
| Platform lifecycle management | Implemented but untested | `engine:platform/mobile.okay` (lifecycle states, power decisions; an engine port) | off on Android and iOS builds, the C++ copy runs there (I-22) |
| Native Android and iOS API interoperability | Not implemented | - | needs the Android and iOS targets |
| App signing and deployment tooling | Not implemented (for OkayScript) | the engine's Android/iOS export is C++ and CI | |

## 4. Game development (section 4)

Inside OkayEngine every row below is reached through the script API (`scripts/okay_api.json`, 364 functions in 26
areas). A standalone OkayScript game (no engine) has none of them except what the row says.

| Capability | Status | Evidence | Note |
|---|---|---|---|
| 2D and 3D rendering | Implemented but untested (in engine only) | `scripts/okay_api.json` areas Objects, Camera, Particles | no rendering library for programs |
| Audio | Implemented but untested (in engine only) | area Audio (24 functions) | |
| Physics | Implemented but untested (in engine only) | area Physics (22); `engine:physics/` ports | |
| Animation | Implemented but untested (in engine only) | area Animation; `engine:animation/` | |
| Input and controller handling | Implemented but untested (in engine only) | area Input; `engine:okayinput/`, `engine:input/` | |
| Multiplayer networking | Partially implemented | area Net (engine); programs: `okay/net.okay` TCP/UDP, `tests/run/net_udp.okay` | no game-networking library for programs |
| Dedicated servers | Partially implemented | programs: `okay/net.okay`, `okay/async.okay`; the engine's dedicated server is C++ | |
| Entity management | Implemented but untested (in engine only) | area Objects (27) | |
| AI and pathfinding | Implemented but untested (in engine only) | areas Navigation, Behavior; `engine:ai/` | |
| Procedural generation | Partially implemented | `okay/random.okay` (`tests/run/random_basic.okay`), `engine:math/noise.okay` | noise is an engine module |
| Save systems | Implemented but untested (in engine only) | area Save; `engine:core/save_text.okay` | programs: `okay/json.okay`, `okay/fs.okay` |
| Asset management | Partially implemented (in engine only) | area Scenes | |
| Virtual and augmented reality | Not implemented | - | |
| Cross-platform game compilation | Partially implemented | the engine exports games (C++); scripts run on the VM everywhere | natively compiled game scripts: stage 15 (`GameScripts.dll`), after **unify** |
| Engine APIs kept apart from general libraries | Implemented but untested | `okay.*` never imports `engine.*`; `okayscript/tests/check_no_engine.cmake` | the rule the request asks for already holds |

## 5. Backend and server development (section 5)

| Capability | Status | Evidence | Note |
|---|---|---|---|
| HTTP and HTTPS servers | Tested and functional (HTTP only) | `tests/run/http_server.okay`; `tests/bad/http_get_without_try.okay` | HTTPS: **systems** |
| Asynchronous networking | Tested and functional | `tests/run/async_net.okay`, `async_tasks.okay`; `tests/bad/async_*` (18) | no IOCP or io_uring |
| TCP and UDP communication | Tested and functional | `tests/run/net_tcp.okay`, `net_udp.okay`, `net_poller.okay`; negative cases inside `net_tcp.okay` (refused connection) | real Windows not run (Y-29) |
| WebSockets | Not implemented | - | **web** |
| API development | Partially implemented | `okay/http.okay`, `okay/json.okay` | no router or middleware |
| Middleware | Not implemented | - | |
| Database connection pooling | Not implemented | - | no database client (section 6) |
| Background workers | Tested and functional | `tests/run/thread_pool.okay`, `async_tasks.okay`; `tests/bad/thread_*` (59) | |
| Scheduled tasks | Partially implemented | `okay/async.okay` timers (`async.Delay`, `tests/run/async_basic.okay`) | no cron-style schedule |
| Message queues | Partially implemented | in-process `Channel<T>` (`tests/run/thread_channel_pipeline.okay`) | no queue between processes or machines |
| Distributed services | Not implemented | - | |
| Interprocess communication | Partially implemented | pipes of `okay/process.okay` (`tests/run/os_process.okay`), TCP | Unix sockets: **systems**; no shared memory (Y-24) |
| Caching | Not implemented | `Map` only | |
| Load balancing support | Not implemented | - | |
| Logging and monitoring | Tested and functional (logging) | `tests/run/log_basic.okay`, `log_rotate.okay`; `tests/bad/log_level_as_text.okay` | no metrics |
| Rate limiting | Not implemented | - | |
| Secure authentication | Not implemented | - | needs crypto (**systems**) |
| Graceful shutdown | Not implemented | - | needs signals (Y-23) |
| Server configuration | Tested and functional | `tests/run/toml_basic.okay`, `ini_basic.okay`, `cmdline_options.okay`; `tests/bad/toml_read_without_try.okay` | |
| Container deployment | Not implemented | static executables need no runtime (Y-17), which suits containers | no image tooling |

## 6. Databases (section 6)

The engine talks to Postgres through PostgREST over HTTP in C++ (`engine/include/okay/Backend/Database.hpp`); OkayScript
has no database code. All database protocols and file formats are **own** (not cryptography). Every row of this
section: In progress (other session) — **db**.

| Capability | Status | Evidence | Note |
|---|---|---|---|
| SQLite (a file database) | Not implemented | - | own file database, not SQLite's code |
| PostgreSQL | Not implemented | - | protocol v3 over TCP; SCRAM-SHA-256 and TLS from **systems** |
| MySQL and MariaDB | Not implemented | - | |
| Microsoft SQL Server | Not implemented | - | TDS protocol |
| Redis | Not implemented | - | RESP protocol, the smallest first step |
| Document databases | Not implemented | `okay/json.okay` and `okay/dynamic.okay` hold documents | |
| Geospatial databases | Not implemented | - | |
| Prepared statements | Not implemented | - | |
| Transactions | Not implemented | - | |
| Migrations | Not implemented | - | |
| Connection pooling | Not implemented | - | |
| Query builders | Not implemented (for OkayScript) | the C++ PostgREST query builder in `Database.hpp` | |
| Serialization | Tested and functional | `tests/run/json_fields.okay`, `binary_fields.okay`; `tests/bad/json_field_kind.okay` | |
| Safe parameter handling | Not implemented | - | |

## 7. Systems programming (section 7)

| Capability | Status | Evidence | Note |
|---|---|---|---|
| Manual memory management | Tested and functional | `okay/mem.okay`; `tests/run/pointers.okay`, `heap_box_tree.okay`; `tests/bad/ptr_*`, needs-unsafe tests | |
| Automatic memory management | Tested and functional | ownership and destructors, `class` reference counts: `tests/run/own_moves.okay`, `class_weak.okay`; `tests/bad/move_*` | no cycle collector (by decision) |
| Custom allocators | Not implemented | one global allocator (Y-26) | |
| Pointers and memory-safe abstractions | Tested and functional | `tests/run/pointer_gaps.okay`, `slice_views.okay`; `tests/bad/void_ptr_*`, `view_*` (26) | |
| SIMD | Tested and functional (linux-x64; 16-byte types only) | `tests/run/simd_float.okay`, `simd_int.okay`; `tests/bad/simd_*` (16) | real ARM64/Windows not run (Y-9) |
| Multithreading | Tested and functional | `tests/run/thread_*` (40); `tests/bad/thread_*` (59) | |
| Atomic operations | Tested and functional | `tests/run/thread_atomic_ops.okay`; `tests/bad/thread_*` | |
| Shared memory | Not implemented | - | Y-24 |
| Dynamic library creation | Partially implemented | position-independent objects linked into a `.so` by g++ (`OKAY_INTEROP_TARGET=linux-x64-shared` in `build.sh --test`) | no `--emit shared` (Y-19) |
| Static library creation | Not implemented | `--emit obj` only | Y-18 |
| Foreign function interfaces | Partially implemented | `extern "C"` in objects: `tests/interop/cfunc`; refused in programs: `tests/bad/extern_in_executable.okay` | programs calling C: **systems** |
| C-compatible ABI | Tested and functional (linux-x64) | `tests/interop/abi` (108 interop programs passed); `tests/bad/cfunc_struct_param`, `class_c_boundary` | Win64 and AAPCS64 not run here |
| Hardware communication | Not implemented | - | needs `volatile` (Y-13) |
| Serial ports | Not implemented | - | |
| Operating system APIs | Tested and functional | `tests/run/os_calls.okay`, `syscall_direct.okay`; `tests/bad/target_*` | Windows: kernel32 only |
| Embedded systems | Partially implemented | `--freestanding` (`tests/freestanding/run_freestanding.sh`, `tests/bad/freestanding_*`) | no heap, no `volatile`, no microcontroller target |
| Freestanding compilation | Tested and functional (simulator and linux-x64 host) | `src/Driver.cpp` `--freestanding --entry`; `tests/freestanding/run_freestanding.sh` (10 checks), `tests/bad/freestanding_*` | never on real hardware (Y-16) |
| Operating system and kernel development | Not implemented | - | needs F6 (roadmap) |
| Cross-compilation | Tested and functional (building) | `--target linux-arm64`/`windows-x64` from Linux: `tests/run_tests.sh` with `OKAYSCRIPT_TARGET` | real hardware: CI's `okaycodegen-run` |

## 8. Automation and command-line tools (section 8)

| Capability | Status | Evidence | Note |
|---|---|---|---|
| Command-line applications | Tested and functional | `tests/run/os_cmdline.okay`, `cmdline_options.okay`, `toplevel_args.okay`; `tests/bad/process_args_on_windows.okay` | |
| Build systems | Partially implemented | processes and files exist; the package system of phase 1 builds OkayScript projects | no general build-graph library |
| File management tools | Tested and functional | `tests/run/fs_files.okay`, `fs_paths_temp.okay`, `fs_seek.okay`; `tests/bad/fs_walk_without_try.okay` | no permissions or symbolic links |
| System administration tools | Partially implemented | `okay/os.okay`, `okay/process.okay` | no users, services, signals |
| Task automation | Tested and functional | `tests/run/os_process.okay`, `async_process.okay`, `os_env_change.okay`; `tests/bad/os_set_current_dir_without_try.okay` | no glob or pipeline helper |
| Data processing pipelines | Tested and functional | `tests/run/csv_basic.okay`, `queries.okay`, `thread_channel_pipeline.okay`; `tests/bad/csv_read_without_try.okay`, `query_*` | |
| Backup utilities | Partially implemented | `fs.Copy`, `fs.Walk`, `okay/checksum.okay` | no compression or archives in `okay.*` |
| Network utilities | Tested and functional | `tests/run/net_lookup.okay`, `net_dns_packets.okay`, `net_tcp.okay` | |
| Development tools | Partially implemented | the language's own tools are C++; programs can read files, run processes | |
| Interactive terminal applications | Partially implemented | `okay/io.okay` stdin lines (`tests/run/io_buffered.okay`) | no raw terminal mode, colours or cursor control |

## 9. AI and scientific computing (section 9) — every library here is **own**

| Capability | Status | Evidence | Note |
|---|---|---|---|
| Matrix and vector operations | Partially implemented | `tests/run/matrix_multiply.okay` (a program, not a library); `engine:math/vec3.okay` | no `okay.matrix` |
| Statistics | Not implemented | - | |
| Numerical computing | Tested and functional | `okay/math.okay`; `tests/run/math_more.okay`, `math_special.okay`, `checked_math.okay`; `tests/bad/math_*`; `tests/math/run_math.sh` | okay.math slower than the C library (rule 2b notes about 6x for parts) |
| Data analysis | Partially implemented | CSV, queries, sorting (`tests/run/queries.okay`, `sorting.okay`) | no table/frame type |
| Machine learning | Not implemented | - | |
| Neural networks | Not implemented | - | |
| Model inference | Not implemented | - | own readers for model formats |
| GPU computing | Not implemented | - | |
| Image processing | Not implemented (for programs) | `engine:core/png_filter.okay` (PNG filters, engine port) | |
| Audio processing | Not implemented (for programs) | `engine:audio/` ports | |
| Computer vision | Not implemented | - | |
| Scientific simulations | Partially implemented | doubles, threads, SIMD | no ODE solvers or units |
| Data visualization | Not implemented | - | needs a window or image output |

## 10. Standard library (section 10)

| Capability | Status | Evidence | Note |
|---|---|---|---|
| Mathematics | Tested and functional | see section 9 | |
| Collections | Tested and functional | `tests/run/list_basic.okay`, `map_basic.okay`, `set_deque_search.okay`, `sorted_map.okay`, `priority_queue.okay`; `tests/panic/list_index`, `map_missing_key`, `deque_empty` | |
| Strings and text processing | Tested and functional | `tests/run/str_*.okay`, `text_tools.okay`; `tests/bad/text_*`, `tests/panic/str_index_high` | |
| Regular expressions | Tested and functional | `tests/run/regex_basic.okay`; `tests/bad/regex_compile_without_try.okay` | |
| Dates and times | Tested and functional (UTC) | `tests/run/time_dates.okay`; `tests/bad/time_format_no_pattern.okay` | |
| Time zones | Not implemented | - | no time-zone database (rule 19a); OS zone files at run time is the plan |
| File systems | Tested and functional | section 8 | |
| Networking | Tested and functional | section 5 | |
| JSON | Tested and functional | `tests/run/json_rfc.okay`, `json_fuzz.okay`; `tests/bad/json_*` | |
| XML | Tested and functional (reading) | `tests/run/xml_basic.okay`; `tests/panic/xml_no_such_node` | no writer |
| CSV | Tested and functional | `tests/run/csv_basic.okay`; `tests/bad/csv_read_without_try.okay`, `tests/panic/csv_separator_not_ascii` | |
| Other formats (INI, TOML, Base64, binary records) | Tested and functional | `tests/run/ini_basic.okay`, `toml_write.okay`, `base64_crc32.okay`, `binary_fields.okay`; `tests/bad/toml_write_without_try.okay` | |
| Compression | Partially implemented | `engine:core/inflate.okay`, `deflate.okay`, `brotli.okay` (engine modules, compared with C++ in `tests/okayscript_compare/`) | not in `okay.*`; a package (phase 1) can share them |
| Archives | Not implemented | - | own ZIP and TAR readers |
| Cryptography (vetted implementations) | Partially implemented | `okay/crypto.okay` (#1757: libsodium and OpenSSL loaded at run time; `tests/run/crypto_vectors.okay` passes on linux-x64); wasm32: SHA-1/256/512, HMAC, PBKDF2 and secure random through Web Crypto, the same bytes as linux-x64 (`tests/wasm/crypto/`, Chromium only) | Windows unverified; the wasm32 gaps are the next row |
| Password hashing and other libsodium-only cryptography on wasm32 (Argon2id, BLAKE2b, Ed25519, X25519, XChaCha20-Poly1305) | Not implemented | `okay/crypto.okay` throws `CryptoError.Unavailable` on wasm32 | libsodium only; no wasm32 build of it for now (coordinator, 2026-12-12); PBKDF2-SHA256 works for password storage |
| Unicode | Partially implemented | UTF-8 decode and checks (`tests/run/str_utf8_decode.okay`, `utf8_broken.okay`) | no normalization, case folding or properties tables (rule 19a) |
| Localization | Not implemented | - | |
| Configuration | Tested and functional | INI, TOML, command line (section 5) | |
| Error handling | Tested and functional | typed errors: `tests/run/err_*.okay` (25); `tests/bad/err_*` (28) | |
| Logging | Tested and functional | section 5 | |
| Testing | Tested and functional | `okay/test.okay`, `okayscript test`: `tests/testcmd/run_testcmd.sh` (failing tests and panics are its negative cases) | |
| Random number generation | Tested and functional | `tests/run/random_basic.okay`; `tests/panic/random_pick_empty` | not for cryptography |
| Image manipulation | Tested and functional | `okay.image` (L-119): crop, flips, turns, resizing, channels, blending; Netpbm, BMP, TGA and PNG read and write; GIF (all frames) and JPEG (baseline and progressive) read on branch `claude/okayscript-stdlib`, not merged (`tests/run/image_*.okay`) | no GIF or JPEG writing; no CMYK, arithmetic or lossless JPEG; no colour spaces |
| Audio manipulation | Not implemented (for programs) | | own |
| PDF and document generation | Not implemented | - | own |
| Email protocols | Partially implemented | `okay.mime`, `okay.smtp`/`okay.smtps` (sending); `okay.pop3`/`okay.pop3s` and `okay.imap`/`okay.imaps` (reading; branch `claude/okayscript-stdlib`, not merged); scripted-server and real-TLS tests on Linux (L-117) | never run against a real mail server; Windows TLS not run; no APOP, IDLE, APPEND, MOVE |
| Geographical calculations | Not implemented | - | |
| Concurrency | Tested and functional | section 7 | |
| Process management | Tested and functional | section 8 | |
| A module system that avoids naming conflicts and bloated executables | Partially implemented | `okay.*` names, unreachable code left out of executables (design note 115) | packages: In progress (other session) — **workflow** |

## 11. Developer experience (section 11)

| Capability | Status | Evidence | Note |
|---|---|---|---|
| Package manager | Not implemented | D-29; `src/Frontend.cpp` `FindModule` | In progress (other session) — **workflow** |
| Dependency management | Not implemented | D-29 | In progress (other session) — **workflow** |
| Project templates | Not implemented | - | In progress (other session) — **workflow** |
| Project scaffolding | Not implemented | - | In progress (other session) — **workflow** |
| Build system | Partially implemented | `okayscript build <file>` follows imports itself; no project file | In progress (other session) — **workflow** |
| Code formatter | Tested and functional | `okayscript fmt`, `src/Format.cpp`; `tests/fmt/run_fmt.sh` (every file formatted and compared; `--check` and a broken file refused are its negative cases) | |
| Linter | Partially implemented | warnings OS3001 to OS3006 (`tests/warn/`) | no separate lint rules |
| Debugger | Tested and functional (Linux) | `okayscript debug`, `src/Debug.cpp`; `tests/debug/run_debug.sh` (a gdb session; no debugger: exit 69) | Windows launch never run |
| Profiler | Implemented but untested | `okayscript profile`, `src/Profile.cpp`; `tests/profile/run_profile.sh` passes (positive only: no negative test, so not "Tested") | Linux x86-64, main thread |
| Language Server Protocol | Implemented but untested | `src/Lsp.cpp`; `tests/lsp/test_lsp.py`: 138 of 139 checks pass, "definition in the standard library" fails on main | **diag** |
| IDE integration | Implemented but untested | `tools/okayscript-vscode/` | never run in VS Code (D-15) |
| Autocomplete | Implemented but untested (here) | `src/Lsp.cpp` completion | |
| Syntax highlighting | Implemented but untested | `tools/okayscript-vscode/syntaxes/` | |
| Automatic documentation generation | Tested and functional | `okayscript doc`, `src/Doc.cpp`; `tests/testcmd/run_testcmd.sh` (a module with a mistake refused) | |
| Interactive REPL | Not implemented | - | |
| Helpful compiler diagnostics | Tested and functional | every `tests/bad/*.err` compares the exact message; "did you mean" (`tests/bad/meant_*`) | **diag** |
| Automated testing framework | Tested and functional | section 10 | |
| Benchmarking framework | Partially implemented | the compiler's own benchmark check (`tests/bench/bench_check.py`) | nothing for users' programs |
| Cross-platform SDK management | Not implemented | Windows releases carry `Tools\okayscript.exe` | |

## 12. Unified development workflow (section 12)

| Capability | Status | Evidence | Note |
|---|---|---|---|
| Create / run / test / build / publish: websites | Not implemented | - | **web** |
| ... web applications | Not implemented | - | **web** |
| ... desktop applications | Partially implemented | `okay.window` and its controls build and run a windowed program on Linux (this branch) | no template or packaging; Windows next |
| ... mobile applications | Not implemented | - | phase 5 |
| ... games | Partially implemented | the engine's editor creates game projects (C++) | |
| ... dedicated servers | Not implemented | - | |
| ... command-line tools | Partially implemented | `okayscript build/run/test` per file | In progress (other session) — **workflow** |
| ... libraries | Not implemented | - | In progress (other session) — **workflow** |
| ... embedded applications | Not implemented | `--freestanding` only | |
| ... system software | Not implemented | - | |
| Consistent conventions across platforms | Partially implemented | one command for three targets (`--target`) | |

## 13. Performance and compilation (section 13)

| Capability | Status | Evidence | Note |
|---|---|---|---|
| Native ahead-of-time compilation | Tested and functional | `tests/run_tests.sh` (run and bad files) | |
| Just-in-time compilation | Not implemented | decision: no JIT (wiki roadmap, "Decisions already taken") | the owner can change it |
| Bytecode execution | Tested and functional | `okayscript script`: `tests/both/run_both.sh` (968 agree with the compiler, including refusals); `tests/commands.sh` (56) | the engine's VM C++ tests not run here; **unify** |
| WebAssembly | Not implemented | - | **web** |
| Cross-compilation | Tested and functional (building) | section 7 | |
| Debug and release builds | Tested and functional | `--release`, `--no-opt`, `-O`: `tests/run/release_wrap.okay`, `when_release.okay` | |
| Link-time optimization | Partially implemented | the whole program is one unit already; the `claude2/okayscript-pgo-lto` branch is not merged | |
| Dead code elimination | Implemented but untested (here) | unreachable functions left out (design note 115) | |
| Incremental compilation | Not implemented | D-20 | |
| Profile-guided optimization | Not implemented | branch `claude2/okayscript-pgo-lto`, not merged | |
| Tree shaking for web applications | Not implemented | - | **web** |
| Benchmarks against other languages | Implemented but untested (here) | `tests/bench/` against `g++ -O2`, geometric mean about 0.95x to 1.05x (wiki Performance page) | the benchmark check is run for compiler changes |

## 14. Interoperability (section 14)

| Capability | Status | Evidence | Note |
|---|---|---|---|
| C and C++ | Partially implemented | objects both ways (`tests/interop/`); C++ only through C functions (decision) | programs calling C: **systems** |
| Rust through compatible interfaces | Partially implemented | the C ABI is the interface; no test with Rust | |
| JavaScript | Not implemented (for programs) | the engine runs JS game scripts beside OkayScript ones through one API | browser: **web** |
| Python | Not implemented | - | |
| Java and Kotlin | Not implemented | - | needs JNI over the C ABI and an Android target |
| Swift and Objective-C | Not implemented | - | needs macOS/iOS |
| Native operating system libraries | Partially implemented | kernel32 on Windows; user32, gdi32 and comdlg32 loaded while running (okay.window, unverified on Windows); system calls on Linux | **systems** |
| Existing shared libraries | Partially implemented | `okay/dylib.okay` on Windows (`tests/run/dylib_windows.okay`); refused on Linux (`tests/bad/dylib_linux_program.okay`) | **systems** |
| REST APIs | Partially implemented | HTTP client (`okay.http.Get/Post`) and JSON | https: **systems** |
| Standard binary and data formats | Tested and functional | JSON, CSV, XML, TOML, INI, Base64, binary records (section 10) | |

## 15. Documentation (section 15)

| Capability | Status | Evidence | Note |
|---|---|---|---|
| Beginner tutorials | Partially implemented | wiki Getting-Started | |
| Language syntax reference | Tested and functional | wiki Language-Reference; examples run by `scripts/wiki_examples.py` | |
| Standard library reference | Partially implemented | wiki Standard-Library-Reference | not every function listed |
| Module documentation | Tested and functional | `okayscript doc` (`tests/testcmd/run_testcmd.sh`) | |
| Web development tutorials | Not implemented | - | **web** |
| Desktop application tutorials | Not implemented | - | |
| Mobile application tutorials | Not implemented | - | |
| Game development tutorials | Partially implemented | wiki Scripts-and-Programs | |
| Backend development tutorials | Not implemented | - | |
| Systems programming tutorials | Partially implemented | wiki Memory-Management, Native-Library-Interoperability | |
| Complete example projects | Partially implemented | `examples/` and the wiki's Working-Code-Examples | none of section 16's |
| Performance guidelines | Implemented but untested | wiki Performance-and-Benchmarks, Faster-Than-Cpp | |
| Security guidelines | Not implemented | - | |
| Migration guides | Implemented but untested | wiki Cpp-to-OkayScript-Migration-Guide | |
| Platform compatibility tables | Implemented but untested | wiki Platform-Compatibility | |

## 16. Reference applications (section 16)

| Application | Status | What it waits on |
|---|---|---|
| A complete website | Not implemented | **web** |
| A full-stack web application | Not implemented | **web**, a database client |
| A desktop text editor | Tested and functional (Linux X11; branch `local/okayscript-desktop`) | a real Windows run (built, never run there), packaging; it is `examples/okayscript_desktop/text_editor/text_editor.okay` (open, edit, save, save as, find, undo/redo, clipboard, context menu, more windows), run by `tests/window/run_window.sh` as its own program, driven with simulated keys and clicks, and its saved files compared |
| An Android application | Not implemented | phase 5 (android-arm64) |
| An iOS application | Not implemented | macOS/iOS un-parked (rule 14) |
| A multiplayer game | Partially implemented | the engine's sample games use scripts; no standalone one |
| A database-backed REST API | Not implemented | phase 4 (database client), https (**systems**) |
| A dedicated multiplayer server | Not implemented | buildable now on `okay.net` and `okay.async`; not written |
| A command-line utility | Not implemented | buildable now; phase 1 gives it a project and template |
| A data analysis application | Not implemented | `okay.matrix`, statistics |
| A low-level systems application | Not implemented | buildable now for Linux; not written |
| **OpenWar** (outside this repository: public repo `kingimann/OpenWar`, branch `claude/lucid-feynman-6ffbql`): a game backend in OkayScript with a PostgreSQL database and a web frontend | Partially implemented (a real application; it works around the gaps below) | its gap list `docs/OKAYSCRIPT_GAPS.md` (read from a local read-only clone) |

### Gaps OpenWar found, and who owns each

| Gap (from OpenWar's `docs/OKAYSCRIPT_GAPS.md`) | Owner |
|---|---|
| No cryptography (hashes, HMAC, password hashing, secure random) | `claude/okayscript-systems` (**systems**) |
| No TLS (HTTPS server and client) | `claude/okayscript-systems` |
| okay.http cannot stream a response (client side) | `claude/okayscript-systems` |
| okay.http server streaming: Server-Sent Events, chunked writes, a WebSocket server | `claude/okayscript-web` (**web**) |
| okay.dylib refused in Linux executables | `claude/okayscript-systems` |
| Threads not supported in `--emit obj` objects | `claude/okayscript-systems` |
| No Unix domain sockets in okay.net | `claude/okayscript-systems` |
| Standard-library tables not usable from threads (`ParseF64`, float printing, `math.Log/Exp`, the DNS id counter) | branch `claude/okayscript-const-array-threads` (another session, no PR yet) |
| Constant arrays cannot be passed as slices (no read-only slices) | `claude/okayscript-unify` (**unify**) |
| `panic` takes only a literal | `claude/okayscript-unify` |
| `@test` functions cannot throw | `claude/okayscript-unify` |
| Only one `catch` per `try` | `claude/okayscript-unify` |
| No package or import path for modules outside the program folder | `claude/okayscript-workflow` (**workflow**) |

## Summary

Counted by row (sections 1 to 16): see the table below; recount when rows move.

| Status | Rows |
|---|---|
| Not implemented | 118 |
| Partially implemented | 54 |
| Implemented but untested | 20 |
| Tested and functional | 58 |
| Production-ready | 0 |
| total | 250 |


## Roadmap (dependency-aware phases)

Foundations that unlock several categories come first (the request's final paragraph). Each phase names what proves it.

| Phase | Foundation | Unlocks | Proof | Who |
|---|---|---|---|---|
| 0 | One language for game scripts and programs | games (4), mobile games, unified workflow (12), bytecode mode (13) | `tests/both/` grows until every program runs the same on both sides | **unify** |
| 0 | Cryptography (libsodium), TLS, programs calling C on Linux, `okay.dylib` on Linux, Unix sockets, HTTP streaming | backend (5), databases (6), systems (7), interop (14), desktop on Linux (2) | the **systems** branch's tests | **systems** |
| 0 | WebAssembly, JS interop, browser APIs, DOM, WebSocket, the web server libraries | web (1), web workflow (12), tree shaking (13) | `docs/design/okayscript_web.md` | **web** |
| 0 | Diagnostics and the language server | developer experience (11) | `tests/lsp/test_lsp.py`, `tests/bad/` | **diag** |
| 1 | **Packages and projects**: the project file, dependencies with versions, `okayscript new <template>`, build/run/test/publish on a project | every category: reusable libraries (11, 12); the engine's compression and other OkayScript modules shared as packages | the session's tests; templates built and run | In progress (other session) — **workflow** |
| 2 | Package lock file with SHA-256 sums, then our package server (Supabase storage, rule 19b) with `publish`/`fetch` and libsodium signatures (rule 18) | publishing (12), dependency management (11) | lock-file tests; a published and fetched package | **workflow**, after **systems** (crypto) |
| 3 | `okay.window` (Win32 user32/gdi32 imports on Windows; X11 over a Unix socket on Linux), then OkayUI reached from programs, then the desktop rows of section 2 one by one | desktop (2), data visualization (9), tools with a window (8) | the desktop text editor (section 16): runs on Linux X11, driven end to end | in progress on `local/okayscript-domains` and `local/okayscript-desktop` (not merged); Windows back end built, unverified |
| 4 | Database clients: Redis (RESP), then Postgres (protocol v3, SCRAM through libsodium, TLS), then an own file database with an SQL reader; prepared statements, transactions, pooling, migrations | databases (6), backend (5) | the database-backed REST API (section 16), tests against a local Postgres | In progress (other session) — **db** |
| 5 | New targets: android-arm64 shared objects (AAPCS64 objects exist), windows-arm64; then the mobile rows (camera, sensors... through the platform's own APIs) | mobile (3), Windows on ARM | an Android application (section 16) on a device | |
| 6 | Freestanding runtime: a heap over a given memory block, `volatile`, sections and a linker map, inline assembly, a 32-bit Arm target | embedded and kernels (7) | a freestanding program in a simulator, then on a board | |
| 7 | Server toolkit on phase 1 packages: router, middleware, sessions and cookies, rate limiting, graceful shutdown (signals, Y-23), cron-style schedules | backend (5) | the dedicated multiplayer server and the REST API | with **web** |
| 8 | Scientific libraries as packages: `okay.matrix`, statistics, then model formats and inference (own readers) | AI and science (9) | the data analysis application | |
| 9 | Library breadth as packages: archives (ZIP, TAR) over the engine's inflate/deflate, images, audio, PDF, email (SMTP over TLS), Unicode tables written from the standard's text, localization | standard library (10) | each package's tests and an example | |
| 10 | Tooling: REPL, a benchmark runner in `okayscript test`, incremental compile (D-20), the VS Code extension tried in VS Code | developer experience (11), performance (13) | tests per tool | partly **diag** |

**Own implementation required** (no third-party library may be used; only cryptography and TLS may use one): every
database protocol and file format, compression and archives, image, audio and PDF formats, email protocols, Unicode and
localization data written from the standards' text, machine-learning model formats and inference, GPU computing, the
windowing and UI layers, WebAssembly output.

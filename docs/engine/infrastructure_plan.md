# Infrastructure plan: nine systems (audit and build plan)

> **What this is:** the audit of what already exists for the nine infrastructure systems the owner asked for on
> 2026-11-29, and a round-by-round plan to build them. It is a plan: no code in this change.
>
> **Status:** plan. Audit read on `origin/main` at `dd34e3e8d` (2026-11-29). Line counts are `wc -l` on that commit.
> Nothing here was built or run for this page except reading code, docs and test lists.
>
> **Last checked:** 2026-11-29.

The owner's request (2026-11-29), in short: (1) a bytecode VM for OkayScript, (2) a JIT, (3) AOT compilation, (4) a
process sandbox, (5) IPC between our programs, (6) distributed compilation, (7) deterministic simulation, (8) hardware
capability detection, (9) hot reload. "Infrastructure first, advanced features after."

## General rules for every round

These come from the owner's message and from CLAUDE.md. Every round below follows them.

- **One system, one home.** Each system is modular and can be maintained on its own. Before a new file, run
  `python3 scripts/find_existing.py <words>` and extend what exists ([no_duplicates.md](../process/no_duplicates.md),
  [shared_code.md](shared_code.md)). A new folder needs a `- **System:**` line in `docs/feature_map/`.
- **Reuse what we have:** okay-build, okay-ms / OkayLink, AssetManager / AssetDatabase, `Core/Log.hpp`, the crash
  handler, the Automation link, `ScriptApiRegistry`, our own SHA-256.
- **Write it ourselves** (rule 19a). From specifications, papers and general algorithms only. Not allowed: LLVM,
  asmjit, xbyak, DynamoRIO, libuv, asio, ZeroMQ, protobuf, gRPC, Cap'n Proto, flatbuffers, distcc, icecc, sccache,
  Bazel remote execution code, Chromium/Firefox sandbox code, Lua/LuaJIT/V8 code. Each new file says what it was
  written from.
- **No new third-party libraries or SDKs.** OS APIs (Win32, POSIX) are fine.
- **Every round has** automated tests, a performance benchmark where speed is the point, a compatibility check
  (old files still load, old behaviour unchanged), docs of the design and the interfaces, and a "how to try it" step
  in the Windows release (rule 4a).
- **Off by default, never delete the working path early** (rules 17 and 19). The old path stays until the new one has
  passed its criteria and the owner approved the switch.
- **No placeholders.** A round lands finished and tested, or it does not land. "Unverified" is written where it is.
- **Windows first** (rule 14). Linux code only where the Linux CI tests need it. macOS parked.
- **Threads:** no `<thread>`, `<mutex>`, `<condition_variable>` (rule 21a); use `shared/OkayThreads.hpp` or poll loops.

## Status at a glance

"Exists" = code on main for part of the job. "Upgrade" = that code is the base. "Tested" = automated tests exist for
the existing part. "Incomplete" = what the owner asked for that is not there.

| # | System | Exists | Upgrade or new | Tested | Incomplete (main gaps) |
|---|---|---|---|---|---|
| 1 | OkayScript bytecode VM | **Partial.** A real compiler and stack VM is the only way OkayScript runs (`okayscript/`, ~8,800 lines). **VM1 and VM2 built** on `claude2/infra-vm` (2026-11-29, not merged): self-contained bytecode, `.okbc` files, verifier, limits | Upgrade | Yes: ~110 recorded programs (also from `.okbc`), bench with a 10% guard, format/verifier/limit tests, a fuzz test | No step debugger (VM3), no precompiled scripts in exported games (VM4), no cycle collector (VM5) |
| 2 | JIT | **Missing.** Two x64 code generators exist in our C/C++ compilers (okay-ms, okay-cc), none at run time | New (reuses an encoder) | No | Everything |
| 3 | AOT | **Missing** for scripts. Our linker OkayLink exists, off and not in production | New | OkayLink: yes | Everything on the script side |
| 4 | Process sandbox | **Seeds only.** A child-process helper with a Windows job object (kill tree), the crash handler, in-language budgets for OkayScript / Lua / JS | Upgrade the process helper, new sandbox | Process helper and crash handler: yes | No limits, no restricted token / AppContainer, no host process, no permissions |
| 5 | IPC | **Partial.** Automation Link: loopback TCP, per-session token, one JSON-RPC line per message, used by `okay mcp` | Upgrade into a general IPC library | Yes (`test_automation`) | No named pipes, no shared memory, no events/subscriptions, no versioned binary framing, no reconnect; the launcher, script editor and visual-script programs do not talk to the editor at all |
| 6 | Distributed compilation | **Partial (local only).** okay-build: graph, scheduler, pools, compiler cache, shared-folder cache, toolchain probe | Upgrade okay-build | Yes (`test_okaybuild`, ~3,000 lines) | No network workers, no worker auth, FNV-1a keys (not collision-safe), okay-build itself is not in CMake/CI |
| 7 | Deterministic simulation | **Partial, strong pieces.** Fixed-step loop, PCG32 named RNG streams, deterministic physics core with a state hash, frame recorder, rollback netcode | Upgrade, plus a scene-wide contract | Yes (physics determinism, game loop, frame record, RNG) | No engine-wide state hash or snapshot, no replay file (feature map 46.x Planned), no written list of non-deterministic systems, `std::sin` etc. differ between C runtimes |
| 8 | Hardware detection | **H1-H2 built (branch `claude2/infra-hw`, 2026-11-29).** One interface `okay::hw` ([hardware_detection.md](hardware_detection.md)): CPU and the instruction-set list, cores, memory, OS and restrictions, storage, GPUs / video memory / D3D levels, the renderer's caps; the automatic profile pick with `OKAY_QUALITY` and the saved level | New common interface over existing pieces (CPU count, RAM and the asset budget now read it) | Yes: `hardware` (Linux); Windows code compiled with MinGW only, never run | Run on Windows; H3 (apply the auto pick on first run, owner approval); H4 (systems choose their paths from it) |
| 9 | Hot reload | **Partial.** AssetManager hot reload (used by textures only), OS folder watch in AssetDatabase, shader file recheck, script and visual-script `Reload()`, editor plugins reload on save | Upgrade | Textures, shaders, asset DB: yes | Models, sounds, materials; state kept across script reload; dependency propagation; rollback; "needs restart" flags |

## How the nine depend on each other

```
 (8) Hardware detection ──────┬──────────────┬───────────────┐
                              │              │               │
 (1) VM: IR + file format ────┼──> shared x64 backend ──> (3) AOT ──> (2) JIT
        │                     │       (encoder)          (OkayLink)    (needs 8 for CPU features)
        └──> (9) script hot reload (state transfer)
 (5) IPC ──> (4) Sandbox (host process talks over IPC)
     └─────> (6) Distributed compilation (worker protocol, auth)  <── okay-build cache + strong hash, (8) worker detection
 (7) Determinism: independent; later feeds replay, rollback and multiplayer tests
```

- **AOT and JIT need the VM's IR first** (one language meaning, one IR, rule from the owner). Both need one x64
  backend; AOT writes it to COFF objects (OkayLink or MinGW `ld` links them), JIT writes it to executable memory.
- **The sandbox needs IPC**: the isolated process gets its authorized engine functions over an IPC channel.
- **Distributed compilation needs** a strong content hash, the IPC framing and auth ideas (over TCP on the LAN), and
  hardware detection on workers.
- **The JIT needs hardware detection** (which instructions the CPU has; whether the OS allows run-time code).
- **Hot reload of scripts** is easier once state can be moved by name between two compiled versions (VM round 1).
- **Determinism and hardware detection** depend on nothing new.

---

## 1. OkayScript bytecode VM

### What exists

| Part | Path | Lines | Notes |
|---|---|---|---|
| Language library (lexer, parser, AST, compiler, VM, builtins) | `okayscript/src/`, `okayscript/include/okayscript/` | ~8,800 | C++17 only, no engine headers (checked by `okayscript_no_engine`) |
| Instruction set and `Chunk` | `okayscript/include/okayscript/Bytecode.hpp` | 163 | ~75 ops; `Instr {op, tok, a, b, f, c, p}` |
| Compiler and disassembler | `okayscript/src/Compile.cpp` | 835 | slots for locals, constant folding, compare-and-jump fusion |
| The machine | `okayscript/include/okayscript/detail/Vm.ipp` | 525 (29 KB) | template over the value type |
| Runtime, limits | `okayscript/include/okayscript/Runtime.hpp`, `detail/Runtime.ipp` | 418 + 982 | `Limits::maxLoopIterations`, `StepBudget()` |
| CLI `okayscript` | `okayscript/cli/main.cpp` | 123 | runs a script without the editor |
| Engine glue (`OkayScriptVM`, builtins, scene names) | `engine/src/Scripting/`, `engine/include/okay/Scripting/` | 16,336 | engine value is `vs::VsValue` (floats only) |
| One table of engine functions for scripts | `engine/include/okay/Scripting/ScriptApiRegistry.hpp`, `engine/src/Scripting/ScriptApiCore.cpp` | | the native interop seam |
| Tests | `okayscript/tests/` (1,994 lines), `tests/test_okayscript_*.cpp`, `tests/okayscript_cli/`, `tests/bench_okayscript.cpp` | | `vm_expected.txt` ~110 programs; bench fails at +10% |
| Design note | [okayscript_vm.md](../scripting/okayscript_vm.md) | 157 | |

Other script engines in the tree, each with its own compiler and VM: our JavaScript (`engine/src/JavaScript/`, 20,462
lines, own stack bytecode), our Lua 5.4 (`engine/src/Lua/`, 8,658 lines, own bytecode), Typed OkayScript (the C#-style
checked language, `engine/src/Script/`, 8,063 lines, a tree walker), and visual scripts (`engine/src/VisualScript/` and
headers, 19,155 lines, an interpreted node graph). C# through .NET is not on main.

### How complete

Good as a VM for one process: calls, slots, closures, classes, generators, modules, try/catch/finally, a loop limit, a
step budget, error lines, a benchmark. Missing for the owner's list:

- **No file format.** Many instructions carry `p`, a pointer to a syntax-tree node (`MemberExpr`, `CallExpr`,
  `VarDeclStmt` ...). The bytecode cannot be saved, loaded, versioned, validated, or handed to a JIT or AOT.
- **No verifier** (stack depth, jump targets, constant indexes) for bytecode that comes from a file.
- **Dynamic scoping and lookup by name** stay (a function sees its callers' locals). Any JIT or AOT must keep that
  meaning exactly, which limits how fast compiled code can be.
- **Memory:** reference counting, no cycle collector (a self-capturing lambda leaks; stated in the design note).
- **Limits:** loop count and step budget; no memory cap or call-depth setting per script.
- **Debugging:** no step debugger for text scripts (feature map 13.5 "Open"); the editor draws breakpoint marks only.
- **Two value types** (`okayscript::Value` with 64-bit ints, engine `VsValue` floats only). Games run the engine one.

### Upgrade and build

Upgrade, not replace. The IR is the existing bytecode made self-contained: the "OkayScript IR" (a working name).

| Round | What lands | Tests and bench | How the owner tries it |
|---|---|---|---|
| VM1 **(built, `claude2/infra-vm`)** | Self-contained chunks: a constant pool, a name table and operand records replace every `p` pointer; `okayscript --compile a.okay -o a.okbc` and `okayscript a.okbc`; a versioned header (magic, format version, language version, value kind) | Every `vm_expected` program compiled, saved, loaded and run gives the same output; old version refused with a clear message; bench must not regress | Release zip: `Tools\okayscript.exe --compile examples\...\x.okay -o x.okbc`, then run `x.okbc`; same output as the `.okay` |
| VM2 **(built, `claude2/infra-vm`)** | Verifier (stack heights, jump targets, pool indexes, slot counts) and limits: instruction budget, memory cap, call depth; one error type with file and line | Fuzz test of random and truncated `.okbc` files (never crash); limit tests | Run a damaged `.okbc`: a plain error, no crash |
| VM3 | Debug hooks in the VM (line events, breakpoints, step in/over/out, locals and globals view) and the Script Editor step debugger | Headless debugger tests on recorded programs | Editor: set a breakpoint in a script, press Play, step, see variables |
| VM4 | Exported games carry precompiled `.okbc` (Build Settings "Precompile scripts", off by default); the player loads them, falls back to source | Export test: game runs the same with and without | Build a game with the switch on; it runs; `okay_log.txt` says "scripts: precompiled" |
| VM5 | Cycle collector for maps, lists and closure boxes (mark and sweep from the roots) | Leak tests (self-capturing lambda freed), bench | Memory panel stays flat in an example scene that made the leak |

Native interop stays `ScriptApiRegistry` (one table for every language); VM1 resolves native calls to table indexes at
load time instead of by name.

**Progress (2026-11-29, branch `claude2/infra-vm`, not merged).** VM1 and VM2 are built; guide:
[okayscript_bytecode.md](../scripting/okayscript_bytecode.md), try it: `docs/try_it/vm1-okayscript-bytecode.md`.
What landed: every operand is a number or an index into the chunk's pools (strings, ints, key lists, lambdas), so no
instruction points into the syntax tree; lambdas are compiled with the code that makes them; `WriteBytecode` /
`ReadBytecode` / `LoadProgram` with a header (magic, format 1.0, language 1, value kind, flags, CRC-32) and tagged
sections; a verifier on every loaded chunk (indexes, jump targets, stack heights, try depth, text types, role shape);
`Limits::maxInstructions` (a counting copy of the machine runs only while a budget is set) and `maxMemoryBytes` with the
host's meter, next to the call-depth, loop and step limits, all `LimitError` with a line and the file; the CLI
`--compile`, `--verify`, `--disasm`, `--max-instructions`, `--max-memory`, `--max-depth`, now shipped in `Tools\`; the
engine's `OkayScriptVM::Load` accepts a bytecode file. Tests: all recorded programs from source, from `.okbc` and from
`.okbc` saved again; every CLI case from bytecode; `okayscript_lang_bytecode`; `okayscript_lang_fuzz` (also run under
ASan/UBSan). Differences from the table above: the "old version refused" message and the fuzz test are in; native calls
are **not** resolved to table indexes yet (still by name with the per-site cache); the engine has no memory meter or
instruction budget setting yet. Windows: unverified. Bench (callgrind, before -> after): arith 57.65M -> 58.16M,
calls 72.92M -> 74.42M, deep 9.32M -> 9.51M, list 82.94M -> 82.94M, text 816.18M -> 816.19M; `okayscript_bench` passes.

### Decisions for the owner

| Decision | Safe default I would pick |
|---|---|
| Keep dynamic scoping? It blocks fast JIT/AOT code | Keep it (no game breaks); compiled code calls runtime helpers for names it cannot prove |
| One IR for Lua, JS, Typed OkayScript and visual scripts too? | No for now: OkayScript only. Revisit after AOT |
| Ship `.okbc` in games | Off by default; source stays in the pack as the fallback |

### Risks

- A file format is an attack surface: the verifier is required before any `.okbc` is loaded from a game pack.
- Removing AST pointers touches every complex instruction: biggest refactor in this plan. The recorded-output test
  is the guard.

---

## 2. JIT for OkayScript

### What exists

No run-time code generation anywhere. Pieces that help:

- x64 code generation in our compilers: okay-ms `tools/okayms/src/gen.cpp`, `gen_expr.cpp`, `emit.cpp` (874 + 1,512 +
  873 lines) and okay-cc `tools/okaycc/src/codegen.cpp` (771) with a three-address IR (`ir.hpp`, `ir.cpp` 833). These
  are two separate encoders already: a duplicate to avoid making a third.
- CPU feature check: `CpuHasShaNi()` in `engine/include/okay/Crypto/Sha256.hpp` (cpuid by inline asm).
- `-ffp-contract=off` in `CMakeLists.txt` (no fused multiply-add), needed for identical float results.
- The bench `tests/bench_okayscript.cpp` with its callgrind baseline.

### Build (all new)

| Round | What lands | Tests and bench | How the owner tries it |
|---|---|---|---|
| J1 | One x64 encoder library, taken out of okay-ms (okay-ms then uses it), standard-library only; written from the Intel/AMD manuals | Encodings checked against the manuals' tables; okay-ms tests unchanged | Nothing visible: developer round (said so in the PR) |
| J2 | Executable memory seam: allocate writable, write, switch to read+execute (`VirtualAlloc` / `VirtualProtect` / `FlushInstructionCache`); never writable and executable at once; a probe that says whether the OS allows it | Tests that the page is never W+X; probe on Windows CI | `OKAY_SCRIPT_JIT=1` + log line "JIT: available / not allowed (reason)" |
| J3 | Baseline JIT: hot-function counter, each IR op becomes machine code with fast paths for float maths and compares, runtime helpers for everything else; 32-bit float rules kept | Every `vm_expected` program run in VM and JIT gives identical output, errors and lines; bench shows the gain | Example scene "Script speed" with a counter: frame time with `OKAY_SCRIPT_JIT=0` and `=1` |
| J4 | Code cache in memory, thrown away on reload; fallback to the VM when the JIT is off, refused or a function is too big | Fallback tests (probe says no: same results) | Debugger attached: JIT turns off for that script (log line) |

On-disk JIT cache and an ARM64 backend: not planned until asked (ARM64 is a second backend behind the same interface).

### Decisions for the owner

| Decision | Safe default I would pick |
|---|---|
| Ship the JIT at all (exported games could use AOT instead) | Editor and player get it off by default; owner turns it on after the criteria |
| Where the shared encoder lives | Out of okay-ms into a small library both okay-ms and okayscript link |
| On-disk code cache | No (cached machine code on disk is a tampering target) |

### Risks

- **Security:** run-time code is the classic exploit target. Rules: never W+X, no code from files, bounds-checked
  helpers, JIT off when the OS refuses (Windows "Arbitrary Code Guard" processes) or when debugging.
- **Code signing:** an unsigned program that writes code may trip antivirus heuristics. Signing is the owner's, later.
- **Consoles and stores** (Xbox UWP, iOS) forbid or restrict run-time code: the VM (and AOT) must stay complete.
- **Identical behaviour** is hard with dynamic scoping and two value types: the differential test is the gate.

---

## 3. AOT for OkayScript

### What exists

- OkayLink, our linker (`okay-link`, `tools/okayms/`, guide [okaylink.md](../platform/okaylink.md)): writes Windows x64
  EXE and DLL; off, not in production (releases link with MinGW `ld`).
- COFF writer `tools/okayms/src/coff.cpp` (478), archives `archive.cpp` (277), `okay-lib`.
- okay-build can call our compilers (round 15 in [own_build_plan.md](../platform/own_build_plan.md)).
- Game export: `editor/BuildGame.cpp`, `engine/include/okay/Core/BuildPipeline.hpp`. An exported game is a copy of
  the player plus a content pack.
- No script AOT, no dead-code pass on scripts.

### Build

| Round | What lands | Tests and bench | How the owner tries it |
|---|---|---|---|
| A1 | The J1 encoder and the J3 code generator write COFF objects (same backend as the JIT, not a third compiler); `okayscript --aot a.okay -o a.obj` | Objects pass `okay-pedump` checks; linked test program gives the `vm_expected` output | Developer round, plus `okayscript --aot` in the zip |
| A2 | Whole-game AOT: reachability from the build's scenes and event names removes dead functions; release (no line tables, no checks that cannot fail) and debug (line tables, VM fallback) | Size and speed numbers per mode; same outputs | Build Settings "Compile scripts to native (experimental)", off by default |
| A3 | Link the game's script objects into `GameScripts.dll` with OkayLink (shipped in `Tools/`, so no Visual Studio needed); the player loads it only when its SHA-256 matches the game manifest, else runs `.okbc` | Export test with and without; tampered DLL refused | Build a game with native scripts: same game, log says "scripts: native" |

### Decisions for the owner

| Decision | Safe default I would pick |
|---|---|
| A DLL next to the game vs. relinking a whole game EXE | DLL (no need to ship the player as objects) |
| Link with OkayLink before OkayLink is approved for the engine | OkayLink for this DLL only, MinGW `ld` as fallback; flag it "experimental" |

### Risks

- A native DLL in a game folder is code another person can replace: hash check against the signed manifest.
- OkayLink is not yet trusted for production; this is its first real user, kept off by default.
- Dead-code removal must not drop functions called by name from text (`CallFunction`, `+=` by name): keep any name
  that appears as text unless proven unused.

---

## 4. Process sandbox (scripts, plugins, external tools)

### What exists

| Part | Path | Lines | Notes |
|---|---|---|---|
| Child processes: run, detached, `Child` with polled output; Windows job object kills the whole tree; POSIX process group | `tools/okay-cli/Process.hpp`, `Process.cpp` | 131 + 999 | the CLI's "one place that starts another program" |
| Run okay commands in-process with Stop | `tools/okay-cli/CommandJob.hpp` | 62 | |
| Install-and-relaunch helper, Windows argument quoting | `shared/AppRestart.hpp` | 891 | its own `CreateProcessW` |
| Editor starts files and the player | `editor/LaunchFile.cpp` | 332 | another spawn site |
| Crash handler (report written first, no heap) | `shared/CrashHandler.hpp`, `CrashReports.hpp`, `CrashUpload.hpp` | 840 + 306 | in-process only |
| In-language sandboxes and budgets | OkayScript `Limits`/`StepBudget`, Lua run budget (`engine/include/okay/Lua/Lua.hpp`), JS budget | | same process as the editor |
| Editor plugins | OkayScript files in `EditorPlugins/` ([editor-plugins.md](../editor/editor-plugins.md)) | | in-process; no native plugins (feature map 24.1 Planned) |

`OKAY_BUILD_SANDBOX` in `CMakeLists.txt` is only the demo game in `sandbox/`, not a security sandbox.

### How complete

There is no isolation: a runaway script is stopped by its budget, but a crash in a plugin takes the editor down. No
memory, CPU, file or network limit is applied to any child.

### Build

| Round | What lands | Tests | How the owner tries it |
|---|---|---|---|
| S1 | One process library: move `tools/okay-cli/Process.*` into the platform layer; okay-cli, `AppRestart` and `LaunchFile` use it (dedup) | Existing CLI and restart tests pass unchanged | Nothing changes for a user (said so) |
| S2 | Limits on Windows: job object with memory, CPU rate, process count, kill on close; hang detection by heartbeat; crash detection by exit code plus the crash report | Windows CI (`windows-tests.yml` runs on `windows-latest`): a child over its memory is ended; a hung child is found | `okay sandbox run --memory 64 -- <program>` prints why it was stopped |
| S3 | File and network permissions: AppContainer profile (no network unless granted, files only in granted folders), restricted token + low integrity as the fallback | Windows CI: write outside the folder refused; socket refused | Same command with `--allow-folder` / `--allow-network` |
| S4 | `OkaySandboxHost.exe`: runs OkayScript, Lua or JS in the sandbox; the engine functions it may call come over IPC (needs I1-I2); restart without the editor going down | Endless loop and crash tests: editor keeps running, host restarts | Editor: Plugins > Plugin Manager > "Run in sandbox"; a plugin that crashes shows an error, editor stays up |
| S5 | External tools (importers, converters) run through the same host | Importer crash test | Import a broken file: import fails, editor stays |

Linux: only `setrlimit` and no-new-privileges where the Linux tests need them; seccomp and namespaces are parked with
Linux builds (rule 14).

### Decisions for the owner

| Decision | Safe default I would pick |
|---|---|
| Sandbox editor plugins by default | No: opt-in per plugin until the host is proven, then the owner decides |
| AppContainer vs restricted token first | AppContainer (OS-enforced network and file rules), token as fallback |

### Risks

- **Sandbox escape:** the authorized engine API is the attack surface; each call is checked in the parent, never
  trusted from the child. Shared memory is read-only to the child unless needed.
- AppContainer behaviour varies by Windows version; only Windows CI and the owner's machine can verify it (okay-winrun
  and Wine do not implement it).

---

## 5. IPC between our programs

### What exists

| Part | Path | Lines | Notes |
|---|---|---|---|
| Automation Link: loopback TCP on a system-picked port, 32-byte token per session in a user-only file, one JSON-RPC message per line, polled once a frame | `engine/include/okay/Automation/Link.hpp`, `engine/src/Automation/Link.cpp` | 93 + 397 | `LinkServer`, `LinkClient`; test `tests/test_automation.cpp` |
| MCP server over stdio | `engine/include/okay/Automation/Mcp.hpp`, `engine/src/Automation/Mcp.cpp` | 63 + 214 | |
| Command table | `engine/include/okay/Automation/Automation.hpp`, `Automation.cpp`, `EngineCommands.cpp` | 232 + 469 + 1,022 | |
| Sockets | `engine/src/Net/UdpSocket.cpp` (207), own HTTP client `engine/include/okay/Platform/OwnHttp*.hpp` | | |
| Launcher starts the editor | `launcher/main.cpp` (command line), editor single-instance lock (`editor/main.cpp`, `flock` / Windows) | | a process start, not a channel |
| OkayBackend Local backend | `engine/include/okay/Backend/` (1,004 lines of interfaces), design in [okay_backend.md](../platform/okay_backend.md) section 7 | | Local backend not built (planned round 9) |

The Script Editor (`scripteditor/`) and Visual Script (`visualscript/`) programs share files with the editor, nothing
else. No named pipes and no shared memory anywhere in the engine.

### Build: one IPC library, the Automation Link becomes its first user

| Round | What lands | Tests and bench | How the owner tries it |
|---|---|---|---|
| I1 | `okay::ipc` in the platform layer: Windows named pipes with a current-user-only ACL (loopback TCP fallback), length-prefixed frames, a versioned handshake (protocol name, version, token, permissions), request/response with ids, events with subscribe, timeouts; poll-based (rule 21a); Automation Link moves onto it, same wire for `okay mcp` | Round-trip and fuzz tests; old-version client refused with a message; latency and throughput bench | `okay mcp` still drives the editor as today |
| I2 | Disconnect, restart and reconnect (client retries; server keeps no half state); permissions per connection (read-only, edit, scripts) | Kill-the-server tests | Close and reopen the editor while `okay mcp` runs: it reconnects |
| I3 | Shared memory blocks for big data (textures, meshes, frame pictures) handed over by name in a message; owner process frees them | Bench: 64 MB handover vs. sending | Developer round; used by I4 |
| I4 | Launcher to running editor ("open this project" goes to the open editor instead of failing on the lock); Script Editor and Visual Script programs get "Run in editor" and live errors from the editor | Two-process tests headless | Launcher: open a project while the editor runs: it switches; Script Editor shows the editor's errors |
| I5 | Documented API page (messages, versions, permissions) | Doc check | `docs/engine/ipc.md` |

### Decisions for the owner

| Decision | Safe default I would pick |
|---|---|
| Named pipes vs. loopback TCP | Named pipes on Windows (no firewall prompt, user-only ACL), TCP as fallback |
| Message encoding | Our own JSON (`Core/Json.hpp`) for control, raw bytes for bulk; no schema compiler |

### Risks

- **Authentication:** other programs of the same user can read the token file; per-connection permissions and "ask
  the person" for script permission stay as the Automation Link does today.
- Every new endpoint is reachable by local malware of the same user: no endpoint that runs native code.

---

## 6. Distributed compilation

Owner's list: workers, hardware and toolchain detection, dependency tracking, scheduling, load balancing, a
content-addressed cache, retry or move failed jobs; compile over the local network with no paid cloud; authenticate
workers and verify returned results; fall back to local compiling when no worker is there.

### What exists (okay-build, [own_build_plan.md](../platform/own_build_plan.md))

| Part | Path | Lines | Notes |
|---|---|---|---|
| okay-build: manifest, graph, scheduler (pools, memory budget, jobserver, `-k`, resume), incremental state, test runner, trace | `tools/okaybuild/okay-build.cpp`, `cmake_reader.hpp` | 4,561 + 1,898 | not in CMake, CI or releases |
| Compiler cache: key = preprocessed text + command + compiler bytes; LRU; shared-folder "remote" cache; `path_map` gives byte-identical objects across folders | same | | key is FNV-1a 64-bit: change detection only |
| Toolchain probe (gcc, clang, MinGW, MSVC roots and registry) | same | | not run on a real Visual Studio |
| Tests | `tools/okaybuild/test_okaybuild.cpp` | 3,002 | |
| A remote-cache design (GET/PUT, strong hash first) | own_build_plan.md "Design for a real remote cache" | | no code |
| CI uses ccache (a third-party tool, not linked into anything) | `.github/workflows/*.yml` | | |
| SHA-256 (our own, the one copy, shipped) | `engine/include/okay/Crypto/Sha256.hpp` | | header-only |

### Build (upgrade okay-build)

| Round | What lands | Tests and bench | How the owner tries it |
|---|---|---|---|
| D1 | SHA-256 cache keys and an object hash stored and checked on restore (replaces FNV-1a for the cache; state file may keep FNV for change checks) | Cache tests; collision test with forced FNV collision now misses | `okay-build cache stats` shows the new key kind |
| D2 | `okay-build worker`: listens on the LAN, reports cores, memory, load and the SHA-256 of each compiler it has (hardware via system 8) | Two workers on one machine in tests | Start `okay-build worker` on a second PC |
| D3 | Remote compile: preprocess locally, send preprocessed text + command, receive object; jobs go only to workers with the same compiler hash; scheduling by free slots and measured speed; timeout, retry, move to another worker, then local | Fault tests (worker killed mid-job, slow worker, wrong compiler); bench: 1 vs 2 workers | `okay-build --workers pc2:port` builds the engine faster; pull the cable: build finishes locally |
| D4 | Authentication: a pre-shared key file per team; challenge-response and an authenticated, encrypted channel (libsodium, as `Net/SecureChannel.hpp`; decision 10); spot check: 1 in N jobs is also compiled locally and the bytes compared (possible because `path_map` objects are byte-identical) | Wrong key refused; altered object caught | Worker with a different key is refused with a plain message |
| D5 | Discovery on the LAN (UDP broadcast, opt-in) and an artifact cache server (GET/PUT design above) | Discovery tests | `okay-build workers` lists the PCs it found |

### Decisions for the owner

| Decision | Safe default I would pick |
|---|---|
| Crypto for worker auth: our HMAC-SHA256 (already in every release, not independently reviewed) or libsodium (the release default, needs linking into okay-build) | libsodium, as the network code does today (rule 18); our HMAC only behind the own-crypto switch |
| Put okay-build into CI first | Yes, as a non-required job, before D3 |
| Encrypt traffic on the LAN | Yes (source code is private), with the same libsodium channel as `Net/SecureChannel.hpp` |

### Risks

- A worker can return a wrong object: MAC proves who sent it, spot checks catch lying workers, a strong key stops
  planted cache entries.
- Rule 21a: okay-build on Windows runs steps on one thread today; network waits must be poll-based.
- Different compiler versions give different objects: matching compiler hashes is required, not optional.

---

## 7. Deterministic simulation

### What exists

| Part | Path | Lines | Notes |
|---|---|---|---|
| Fixed time step loop, one order of events per frame | `engine/include/okay/Core/GameLoop.hpp` | 345 | 50 steps/s default; order documented in [loop_and_time.md](loop_and_time.md); test `test_game_loop` |
| Deterministic RNG with named streams and saved state (PCG32) | `engine/include/okay/Core/Rng.hpp` | 183 | `okay::Random` (xorshift128+) kept for old seeds |
| Frame recorder and player (timing replay) | `engine/include/okay/Core/FrameRecord.hpp` | 230 | test `test_frame_record` |
| Input recorder | `okayinput/include/okay/Input/InputRecorder.hpp` | 49 | small |
| Physics core, deterministic whatever the thread count, `StateHash()` | `engine/include/okay/Physics/Core/World.hpp` | | test `test_physics3d_determinism` (0, 1, 3, 7 workers) |
| Rollback netcode (input delay, prediction, rewind, desync checksum of game state) | `engine/include/okay/Net/Rollback.hpp`, `engine/src/Net/Rollback.cpp` | 136 + 358 | game supplies save/load of its state |
| Play-mode tests at fixed 1/60 | `engine/include/okay/Testing/PlayTest.hpp` | 248 | wall-clock reads break it (UNFINISHED 33.1) |
| No fused multiply-add | `CMakeLists.txt` (`-ffp-contract=off`) | | |
| Save framework (could carry snapshots) | `engine/include/okay/Core/SaveFramework.hpp` | | |
| Replay system | feature map 46.1-46.3 | | all Planned |

### Gaps

No scene-wide snapshot and state hash (physics has one; scripts, components, RNG streams do not), no replay file, no
generic save/load for rollback (each game writes its own), no declared update order contract for components beyond
what the loop says, and no written list of what is not deterministic.

### Systems that cannot promise determinism across platforms (first list, to be checked in round T1)

- `std::sin`, `cos`, `exp`, `pow` and friends: each C runtime (MinGW, MSVC, glibc) may round differently.
- Anything reading the wall clock: OkayScript `now()`, `clock`, JS `Date`, frame-time-driven code in `Update`.
- Background threads that finish in any order: asset loading, job system results used in gameplay.
- Audio, particles, animation blending on variable frame time (visual only; fine if gameplay does not read them).
- Physics 2D (not covered by the determinism test; unverified).
- Different compilers or flags (MSVC vs MinGW), x87 vs SSE (we build x64 SSE), GPU results read back.
- `okay::Random` used from several threads; JS `Math.random`, Lua `math.random` unless seeded from `Rng`.

### Build

| Round | What lands | Tests | How the owner tries it |
|---|---|---|---|
| T1 | The list above checked and written in `docs/engine/determinism.md`; a "Deterministic simulation" project setting that warns when a script calls a wall-clock function | Test per listed item where it can be shown | Project Settings: turn it on; Console warns on `now()` in a script |
| T2 | Scene snapshot and state hash (components, script globals, RNG streams, physics) through the save framework | Same scene, same inputs: same hash per tick, on Linux and on Windows CI | Debug overlay shows the state hash per tick |
| T3 | Replay file: header (version, scene, seed), inputs per tick, hash every N ticks; replay viewer with pause and speed (feature map 46.1, 46.3) | Replay verification: record, play, hashes match | Example scene: record 30 s, play it back, "verified" |
| T4 | Our own deterministic maths (sin, cos, exp ... written from published algorithms) used in determinism mode | Bit-identical tables Linux vs Windows CI | Same replay verified on two machines |
| T5 | Rollback uses the scene snapshot (no game-written save/load needed) | Two-peer rollback test with the scene | Multiplayer example with rollback on |

### Decisions and risks

| Decision | Safe default I would pick |
|---|---|
| Determinism mode on by default for new projects | No (costs speed); off, opt-in |
| Promise cross-platform determinism | Only "same build, same OS family" until T4 is verified |

Risk: determinism breaks silently; the hash test on Windows CI is the only guard.

---

## 8. Hardware capability detection

### What exists

| Part | Path | Notes |
|---|---|---|
| CPU count, RAM in MB | `engine/src/Platform/Platform.cpp` (`CpuCount`, `SystemRamMB`), declared in `okay/Platform/Platform.hpp` | Win32 and POSIX |
| cpuid, SHA-NI check | `engine/include/okay/Crypto/Sha256.hpp` (`CpuHasShaNi`) | one feature only |
| Renderer capabilities | `engine/include/okay/Render/RHI/RHI.hpp` `Caps` (backend, device name, max texture size, float targets, depth textures ...) | per device |
| GPU to software fallback | `player/main.cpp`, `editor/main.cpp` (D3D11/OpenGL by OS, software if it fails) | |
| Low / Medium / High presets | `engine/include/okay/Core/DisplaySettings.hpp` (159 lines), test `test_display_settings` | chosen by the player; no auto pick |
| Anti-cheat hardware hash | `engine/include/okay/AntiCheat/AntiCheatHardware.hpp` (179) | identifiers, salted; must stay separate (privacy) |
| RAM for the asset budget | `engine/src/Core/AssetManager.cpp` (`GlobalMemoryStatusEx`) | a second copy of the RAM query |

### Build

Status (2026-11-29): **H1 and H2 built** on branch `claude2/infra-hw` and tested on Linux (`ctest -R hardware`); the
Windows code is compiled with MinGW only and has not run. The interface is `okay::hw::Snapshot` / `okay::hw::Current()`
(not `Capabilities`); see [hardware_detection.md](hardware_detection.md). **H3 built** (branch `claude2/infra-hw3`,
owner approval 2026-11-29): a game applies the pick on its first run and saves it as "Auto" (Settings shows "Auto
(High)" and a way back to it); the player's choice, a level in an older settings file and `OKAY_QUALITY` still win; the
software renderer gives Low for the run; Build Settings > Graphics can turn it off per game (on by default). Tested on
Linux; unverified on Windows. H4 not started (worker count and texture budget looked at and left; reasons in
hardware_detection.md "What is not done").

| Round | What lands | Tests | How the owner tries it |
|---|---|---|---|
| H1 | `okay::hw::Capabilities` in the platform layer: CPU vendor, architecture, instruction sets (SSE4.2, AVX, AVX2, AVX-512, SHA, BMI ...), physical and logical cores, RAM, OS version, disk free space for the project and save folders, store/console restrictions (UWP: no JIT); the existing RAM and CPU-count copies use it | cpuid table tests; Windows CI log of real values | Editor: Help > System Information; also a line in `okay_log.txt` |
| H2 | GPU list (DXGI adapters on Windows: name, dedicated VRAM, D3D feature level; GL version), merged with RHI `Caps` | Software renderer path tested; Windows CI prints adapters | System Information shows the graphics card and memory |
| H3 | Auto profile: first run picks Low / Medium / High from H1+H2; the player's choice always wins; `OKAY_QUALITY=low` override | Pick table tests | Delete settings, start the player: Settings shows the picked level |
| H4 | Feature selection reads the one interface (JIT on/off, job worker count, texture budget, SHA-NI path) | Each user has a fallback test | Log lists which paths were chosen |

### Decisions and risks

| Decision | Safe default I would pick |
|---|---|
| Send hardware info anywhere (telemetry) | No. Local only. Crash reports keep what they have today |
| Share code with the anti-cheat collector | Only the non-identifying parts; serials and machine ids stay in anti-cheat |

Risk: a wrong auto pick feels like a bug; the player's own choice always overrides and is kept.

---

## 9. Hot reload

### What exists

| Part | Path | Lines | Notes |
|---|---|---|---|
| AssetManager hot reload: polls size and time, decodes in the background, swaps in place, `Version()` bumps, failed decode keeps old data | `engine/include/okay/Core/AssetManager.hpp`, `engine/src/Core/AssetManager.cpp` | 306 + 804 | only textures use it (`TextureAsset.cpp`) |
| OS folder watch (ReadDirectoryChangesW, inotify), dependency graph, `AttachHotReload` | `engine/include/okay/Core/AssetDatabase.hpp`, `engine/src/Core/AssetDatabase.cpp` | 1,543 (cpp) | test `test_asset_database` |
| Shader reload (`.okayshader` rechecked every 250 ms) | `engine/src/Render/OkayShader.cpp` | 1,790 | test `test_okayshader` |
| Script reload from file (recompile, field overrides applied again) | `engine/include/okay/Components/ScriptComponent.hpp` `Reload()` | | globals and state start over |
| Visual script reload (waits if the graph is running) | `engine/include/okay/Components/VisualScriptComponent.hpp` | | |
| Editor plugins reload on save | `editor/main.cpp` | | feature map 34.3.1 |
| Feature map | 34.3 Hot reload: Partial | | UNFINISHED row 34.3 |

### Build

| Round | What lands | Tests | How the owner tries it |
|---|---|---|---|
| R1 | One reload service: the AssetDatabase watch feeds AssetManager; models, sounds and materials get reload like textures; dependents are reloaded from the dependency graph (a material reloads when its texture does) | Rewrite-file tests per type; half-written file keeps old data | Edit a texture, a model and a sound in their own programs during Play: they change in the editor |
| R2 | Validate before apply, roll back on failure: new data is decoded and checked first; a failed reload keeps the old version and shows the error; the project files are never written by a reload | Broken-file tests | Save a broken model: an error in the Console, the scene keeps the old one |
| R3 | Script reload that keeps state: globals and public fields whose names and kinds still match are copied into the new version; others start fresh and are listed in the Console | State transfer tests (OkayScript, visual scripts) | Change a script during Play: the score stays, the new code runs |
| R4 | "Needs restart" flags: changes that cannot be applied live (render backend, project settings that rebuild the world, native code) show a banner | Flag tests | Change the render backend: banner "restart to apply" |
| R5 | Native module reload: only for AOT script DLLs (system 3) where safe; nothing else is native and loadable today (C++ plugins are Planned, 24.1) | DLL swap test on Windows CI | Rebuild native scripts during an editor session: reloaded or "restart needed" |

### Decisions and risks

| Decision | Safe default I would pick |
|---|---|
| Hot reload in exported games | Off (player only with `OKAY_TEXTURE_HOT_RELOAD=1`-style switches, as today) |
| Keep state across script reload by default | Yes, by matching names and kinds; a Console line lists what was reset |

Risk: in-place swaps happen in `Pump()`, so readers on other threads can see a change mid-frame (UNFINISHED 34.3):
reloads stay on the main thread.

---

## Recommended order

Three tracks can run in parallel (different agents, different folders). Inside a track the order matters.

| Order | Round(s) | Why here |
|---|---|---|
| 1 | **H1-H2** hardware detection | Small, no dependencies; JIT, distributed workers and quality profiles read it |
| 2 | **VM1-VM2** IR, file format, verifier, limits | The one IR every later script system needs |
| 3 | **I1-I2** IPC core, Automation Link moved onto it | Sandbox and tools need it |
| 4 | **R1-R2** hot reload of assets (parallel track) | Uses existing asset code only |
| 5 | **T1-T2** determinism list, snapshot and state hash (parallel track) | Uses existing loop, RNG, physics |
| 6 | **S1-S3** process library and OS limits | Needs nothing new; S4 waits for I2 |
| 7 | **D1-D3** strong cache keys, workers, remote compile | Needs H1 and the IPC framing ideas |
| 8 | **VM3-VM4** debugger, precompiled scripts in games | Users get value before native code |
| 9 | **S4-S5, I3-I5, D4-D5, H3-H4, R3-R4, T3-T5, VM5** | Finishing rounds of the infrastructure |
| 10 | **J1** shared x64 encoder, then **A1-A3** AOT | Native code without run-time code generation first (safer) |
| 11 | **J2-J4** JIT, then **R5** native module reload | Highest risk last; VM and AOT already cover every platform |

## Decisions the owner is asked for (with the default used until told otherwise)

| # | Decision | Default |
|---|---|---|
| 1 | Keep OkayScript's dynamic scoping | Keep |
| 2 | Precompiled scripts and native scripts in exported games | Both off by default, source kept as fallback |
| 3 | Where the shared x64 encoder lives | Taken out of okay-ms into a small library both use |
| 4 | Ship the JIT | Off by default; owner turns it on after the criteria |
| 5 | On-disk JIT code cache | No |
| 6 | AOT output | A game script DLL linked by OkayLink, hash-checked, MinGW `ld` fallback |
| 7 | Sandbox plugins by default | No, opt-in per plugin first |
| 8 | Sandbox mechanism | AppContainer, restricted token fallback |
| 9 | IPC transport | Named pipes with a user-only ACL, loopback TCP fallback |
| 10 | Worker authentication crypto | libsodium (release default, rule 18) |
| 11 | okay-build in CI | Yes, as a non-required job before remote compile |
| 12 | Determinism mode for new projects | Off, opt-in |
| 13 | Cross-platform determinism promise | Same build and OS family only, until our own maths is verified |
| 14 | Hardware info leaves the machine | Never |
| 15 | Script state kept on reload | Yes, by matching names and kinds |

## Risks across all nine

- **Security:** JIT memory never writable and executable at once; verifier before loading any bytecode file; sandbox
  API checked in the parent; IPC endpoints user-only with tokens and per-connection permissions; distributed workers
  authenticated, objects MAC'd and spot-checked; AOT DLLs hash-checked. Code signing is the owner's, later.
- **Platforms:** Windows first; Linux code only for tests; macOS parked. Consoles and stores that forbid run-time code
  get the VM or AOT. AppContainer and job-object behaviour can only be verified on real Windows (Windows CI, the
  owner's PC), not under okay-winrun or Wine.
- **Write it ourselves:** no LLVM, asmjit, libuv, protobuf, gRPC, distcc/icecc or sandbox libraries; each file names
  its source document. libsodium stays the crypto default (rule 18).
- **Size of the work:** VM1 and the JIT are the two big, risky pieces. Each lands behind a switch with a differential
  test against the VM.
- **Disk and CI time** (rule 20): each round builds only its targets; okay-build joins CI as a non-required job first.

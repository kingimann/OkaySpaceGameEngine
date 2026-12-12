# OkayScript developer workflow: projects, packages, templates (design note)

Internal record for the owner's OkayScript request, sections 11 (developer experience: package manager, dependency
management, templates, scaffolding, build system, documentation generation, REPL, testing and benchmarking frameworks,
cross-platform SDK management) and 12 (one workflow for every application type). The request itself is
`docs/design/okayscript_mandate.md`. The status section below moves into the central capability tracker
(`docs/design/okayscript_capabilities.md`) when that lands. The user-facing description is the wiki page
`docs/wiki/okayscript/Projects-and-Packages.md`.

## 1. Audit (2026-12-12, before this work)

What existed, and was reused rather than written again:

| Piece | Where | What it gave |
|---|---|---|
| The `okayscript` command | `okayscript/native/src/Driver.cpp` | `build`, `run`, `check`, `script`, `fmt`, `test`, `doc`, `profile`, `debug`, `lsp`, `migrate`, one file at a time |
| The import search | `okayscript/native/src/Frontend.cpp` (`FindModule`) | `a.b` is `a/b.okay` beside the importing file, beside the program, then the standard library; no search path, no packages |
| `okayscript test` and okay.test | `okayscript/native/src/Test.cpp`, `okayscript/okay/test.okay` | `@test` discovery, one process per test, failures with their place |
| `okayscript doc` | `okayscript/native/src/Doc.cpp` | Markdown pages from `///` comments, one per module |
| A TOML reader | `okayscript/okay/toml.okay` (native) and `okayscript/src/StdlibData.cpp` (the VM's, in C++) | TOML 1.0.0, used here for the project and lock files |
| CRC-32 | `okayscript/include/okayscript/BytecodeFile.hpp` | the lock file's accident check |
| A timer | `okay.os.MonotonicNs` | the benchmark clock |
| The script VM | `okayscript/cli/main.cpp`, `Interpreter::Run` (keeps globals and functions between calls) | made a REPL practical |
| `tools/okaybuild/` | our own build tool for the C++ engine (CMake replacement) | not used: OkayScript programs need no build graph beyond the compiler's import graph; a project file is enough |
| The engine's export and packaging | `editor/BuildGame.cpp` and the launcher's publishing | games made in OkayEngine; not used for OkayScript programs |

Not there at all: a project file, templates, a project-wide build, a benchmark runner, packages of any kind, a lock
file, a registry, a REPL. No SHA-256 was reachable from the `okayscript` command (the engine's comes from libsodium or
`okay::crypto`, neither linked into it; rule 18 forbids writing our own); it now loads libsodium at run time.

## 2. Decisions

- **One project file, TOML, `okayscript.toml`.** The repository already reads TOML for OkayScript (okay.toml); its VM
  reader is exposed to C++ as `ReadTomlDocument` (`Stdlib.hpp`), so there is one TOML reader for the command, not two.
  Unknown tables and keys are refused.
- **Project commands live in the driver** (`Project.cpp`), like `test`, `doc` and `fmt`: they call the same compiler
  in-process. The project tooling is not yet written in OkayScript; moving it is part of the language-first plan once
  the compiler can be called from OkayScript.
- **`bench` extends `test`** (rule 19d): one runner in `Test.cpp` with a mode, not a second copy. okay.bench is its
  library module (attribute `bench`, `Keep`, the clock).
- **Packages are folders with `src/`.** A package named `p` provides `import p` (`src/p.okay`) and `import p.x`
  (`src/x.okay`, `module p.x`). The import search gained a project step (`SetPackagePaths`).
- **Archives are POSIX ustar**, written deterministically (no times, no owners, sorted), read with path checks (no
  absolute paths, no `..`, files and folders only).
- **The lock file records size and SHA-256**, from libsodium loaded while the command runs (the same design as
  okay.crypto, PR #1757: nothing linked, rule 18). Without libsodium it records CRC-32 and warns; a SHA-256 lock is never
  checked with anything weaker. (The first version had CRC-32 only, before okay.crypto showed the way to load libsodium.)
- **Registries are folders now.** A hosted registry must be our own storage (rule 19b: never GitHub), like the
  engine's downloads; it needs the owner's go-ahead (cost, accounts, moderation of what is published).
- **Templates are real files** in `okayscript/templates/<name>/`, embedded into the compiler by `build.sh` (like the
  standard library). The placeholder `template_project` is a valid OkayScript name, so every template file is
  ordinary OkayScript. Only templates that build, pass their tests and run today exist; the others print what they wait
  on.
- **The REPL is on the script VM**, because it can keep state between inputs; a native REPL would need incremental
  compilation and loading code into a running process.

## 3. Capability status

Statuses: Not implemented / Partially implemented / Implemented but untested / Tested and functional / Production-ready.
"Tested" means `okayscript/native/tests/project/run_project.sh` (70 checks) and the existing `testcmd` tests, on Linux
x86-64. Nothing here was run on Windows or macOS.

| Capability (section) | Status | Evidence and gaps |
|---|---|---|
| Project file (11, 12) | Tested and functional | `okayscript.toml`: project, build, registry, dependencies; unknown keys refused |
| Project scaffolding, `okayscript new` (11, 12) | Tested and functional | 6 templates made, tested, built and run by the test script |
| Template: command-line tool (12) | Tested and functional | `cli`: runs with arguments, built program runs |
| Template: library (12) | Tested and functional | `library`: tests, benchmark, object build, doc pages, pack, publish |
| Template: dedicated server (12) | Tested and functional | `server` (TCP, answered over a real socket) and `game-server` (UDP tick loop, state received over a real socket) |
| Template: website (12) | Tested and functional | `website`: static pages written; no development server (waits on the web session's HTTP server) |
| Template: embedded application (12) | Partially implemented | `embedded`: freestanding ELF builds for linux-x64 and linux-arm64; never run on a device |
| Template: system software (12) | Not implemented | waits on boot code and linker scripts for kernels |
| Template: web application (12) | Not implemented | waits on an HTTP server library and a development server (web session) |
| Template: desktop application (12) | Not implemented | waits on a desktop UI library (capabilities session) |
| Template: mobile application (12) | Not implemented | waits on Android and iOS packaging of OkayScript programs |
| Template: game (12) | Not implemented | waits on rendering, audio and input for standalone OkayScript programs |
| Build system for projects (11) | Tested and functional | `build`/`run`/`check` with no file; `[build]` defaults; library to an object; cross targets through `--target` |
| Testing framework (11) | Tested and functional | `okayscript test` (existed); now finds `src/` and `tests/` in a project |
| Benchmarking framework (11) | Tested and functional | `okayscript bench`, okay.bench; median of runs, calibrated call counts; times are wall clock (no CPU counters) |
| Documentation generation (11) | Tested and functional | `okayscript doc` (existed); in a project writes `build/doc/` |
| Library search path (11; first gap of the OpenWar application) | Tested and functional | `OKAYSCRIPT_PATH` (folders, `name=folder`) for the native compiler and the script VM; `[build] library_paths`; `okayscript script` in a project gets the project's folders |
| Package manager: path dependencies (11) | Tested and functional | `add --path`, transitive dependencies, conflicts reported |
| Package manager: archive dependencies (11) | Tested and functional | ustar archives, path checks, `add --archive` |
| Package manager: versions and resolution (11) | Tested and functional | semver requirements `^ ~ = >= > <= < *`, pre-releases, one version per package, the newest allowed, the lock kept until `--update` |
| Lock file (11) | Tested and functional | versions, sources, size and SHA-256 (libsodium); refuses a changed archive; CRC-32 fallback with a warning where libsodium is missing (that fallback is not tested: libsodium is installed here) |
| Package registry: client and folder registries (11) | Tested and functional | `publish` (immutable versions), `fetch` from a folder |
| Package registry: hosted (11) | Not implemented | our own Supabase storage; needs the owner's go-ahead |
| Package signatures (11) | Not implemented | libsodium signatures, after SHA-256 |
| Interactive REPL (11) | Tested and functional | `okayscript repl` on the script VM; not the native compiler's language in every detail (Scripts-and-Programs page) |
| Cross-platform SDK management (11) | Partially implemented | the native targets (linux-x64, linux-arm64, windows-x64) need no SDK: the compiler writes them itself; Android and iOS SDKs are not managed by `okayscript` |
| Consistent conventions across application types (12) | Tested and functional | every template has the same layout (`src/`, `tests/`, `bench/`, `okayscript.toml`) and the same commands |
| Publishing applications (12) | Partially implemented | `publish` is for libraries; publishing an application (installers, stores) is the engine's Publishing Manager and is not wired to OkayScript projects |
| `okayscript remove` (11) | Tested and functional | takes the dependency out of the project file and the lock |
| Pre-release versions (11) | Tested and functional | Semantic Versioning 2.0.0 order, build metadata kept and ignored; a pre-release only when a requirement names one of the same numbers |
| Workspaces (several projects) (11, 12) | Tested and functional | `[workspace] members`; build/check/test/bench/doc/fetch across members; member libraries by name; a shared registry |

## 4. Next steps, in order

1. Signed packages (libsodium signatures), with the hosted registry.
2. The waiting templates, each when its library lands (webapp, desktop, game, mobile), with tests in `run_project.sh`.
3. A hosted registry on our own storage, after the owner's go-ahead; then `okayscript search`.
5. Run the commands on Windows (`_spawnv` in the runner, paths with `\`).

## Sources

Written from the code and tests named above; the semantic-versioning rules from semver.org (2.0.0); the archive layout
from IEEE Std 1003.1 (pax/ustar interchange format); TOML from the TOML 1.0.0 specification (through okay.toml's reader).

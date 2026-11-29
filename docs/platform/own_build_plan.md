# Own build tool (okay-build): internal plan

> **What this is:** Internal note, not a guide. Owner, 2026-11-17: start, do not replace CMake tomorrow.
>
> **Status:** Internal record (audit, plan or status): read it as a dated record, newest facts in the code.
>
> **Last checked:** 2026-11-29 (current state: still outside CMake and CI; the SDL2 and `engine/third_party` words were taken out of the tool on 2026-11-29; the rounds were not re-checked).

Internal note, not a guide. Owner, 2026-11-17: start, do not replace CMake tomorrow. OFF: not in CMake, CI or releases.
Written from general knowledge of build systems (action graph, compiler depfiles, content hashes, worker pool).
No code from CMake, Ninja, Make, Meson, Bazel, MSBuild, ccache or sccache was read or used (rule 19a).

**Now (2026-11-29).** The newest round in this note is 19 (2026-11-25, below). `CMakeLists.txt`, `cmake/` and `.github/` still do not
name okay-build. SDL2 and Dear ImGui left the repository on 2026-11-27 and `engine/third_party/` is gone; on 2026-11-29 `okay-build native`
stopped writing `/usr/include/SDL2`, `OKAY_PLATFORM_HAVE_SDL2`, `-lSDL2` and the `engine/third_party/stb` / `ufbx` paths and target (its
platform list now follows the Linux list of `cmake/OkayPlatform.cmake`, and `OKAY_PLATFORM_X11_HEADERS` is written only when the X11 and
GLX headers exist), and `package dist` no longer needs a `dll` (the engine ships none). Rounds below that mention SDL2, ufbx or the fetched
Dear ImGui are history.
Names such as `tests/test_math` below are build targets; `okayscript/.../Parser.hpp` and `engine/.../Platform.hpp` are shortened paths.

## Audit, re-done at cf85d6db and updated for claude/okaybuild-2 (owner brief: 12 subsystems, one build system)
Read of `tools/okaybuild/okay-build.cpp` (about 2800 lines) and `test_okaybuild.cpp` on `grok/okaybuild-1` at `cf85d6db`, then each claim checked by running the tool (`sh tools/okaybuild/build.sh`: 194 checks passed before this branch's changes). One executable, one manifest format (`build.okay`), one state file (`.okaybuild/state`, binary OKB1). Nothing is wired into CMake, CI or releases. No Windows machine was used: Windows code is only cross-compiled with MinGW (a test does that) and, where Wine exists, run under Wine.

Dependency map, in the order a build walks them:

1. **CLI** (`main`) picks a command and options, then loads the manifest.
2. **Manifest parser** (`build.okay`: `toolchain`, `config`, `option`, `if`, `target`, `action`, `pool`, `package`, `dist`, `buildfile`) and its generators (`modules`, `native`, `import`).
3. **Configuration** (`config.okay`, `--config`, `--opt`) edits the toolchain flags. **Toolchain resolution** (`toolchain auto`, `--toolchain`) fills the compiler paths from detection. Both run before planning.
4. **Planner** turns targets and actions into a graph (compile, archive, link, raw command), orders links, finds cycles, applies MSVC flag spelling.
5. **Incremental check** loads the state file and decides each step from output, command hash, depfile headers and a stat shortcut. FNV-1a 64-bit, change detection only.
6. **Compiler cache** is asked before a compile runs: preprocess, key, restore or compile and store.
7. **Scheduler** (pools, `-k`, memory budget, jobserver, Ctrl+C, journal resume). POSIX uses `<thread>`, Windows uses `CreateProcessW` handles.
8. **Reports** (per-step notes, `report`, history, diff, json), **tests** (`test`), **packages** (`okay.lock`, `package`), **compdb**.

The coordinator's table (the first version of this note repeated it) was out of date, because Grok's rounds 3 to 6 had already added most of the missing rows. Corrected state, with what this branch adds:

| # | System | Exists | Incomplete | Missing |
|---|---|---|---|---|
| 1 | Configuration | Named configs, typed options, `config.okay`, `--config`, `--opt`, `if` blocks | Flags are written GNU-style and respelled for MSVC at plan time | Per-config build dirs (a config does not get its own output tree) |
| 2 | Build graph | Compile/archive/link/raw, link order, target and action cycles, `needs`, `graph`, `targets` | | |
| 3 | Scheduler | Pools, `-k`, memory budget, jobserver client and publisher, Ctrl+C, journal resume | `--memory N` is still a number the author picks; `--memory-mb N` uses measured peaks from the last run (POSIX only) | Measurement on Windows; peak is the largest single process, not a sum over a process tree |
| 4 | Incremental | Content hashes, depfiles, stat shortcut, restat, OKB1 state | | |
| 5 | Compiler cache | Preprocessed-text key, LRU size limit, `cache stats|clean`, imported gcc/clang/cl compiles. **Added here:** one cache shared by many build trees (`--cache-dir`, `OKAY_CACHE_DIR`, keys no longer depend on the output path), atomic entry writes, size-checked entries (damaged entry is a miss and is removed) | Shared cache is not locked across processes beyond rename; two builds can both miss and both store the same entry (harmless). `--cache-compress` is opt-in. `--remote-cache DIR` shares entries through a folder | Remote cache over a network (design below, no code) |
| 6 | Toolchain manager | Presets gcc/clang/mingw/msvc, `toolchains` probe including MSVC roots and (Windows host) registry. **Added here:** `toolchain auto` and `--toolchain NAME` use the detected paths | MSVC needs `INCLUDE`/`LIB` from a Visual Studio prompt: detection finds `cl.exe` but does not set them | Not run on a real Visual Studio layout (only fake folders) |
| 7 | Packages | Local packages, `okay.lock` with tree hashes | | Download, registry |
| 8 | Testing | `test` runs test exes in parallel with PASS/FAIL and check counts. **Added here:** `test NAME...`, a failing test's output, `--timeout`, `--junit FILE`, `--shard I/N` | | Per-test run time in XML, retry of flaky tests |
| 9 | Asset pipeline | `importer` blocks (pattern to command per file, partial-output rename, settings key), see Importers | No engine-side headless converter yet (coordinator adds it when asked) | |
| 10 | Packaging | `package` and the `dist` layout block | Not run against the real engine | |
| 11 | Diagnostics | Per-step time, hit/miss per step, report history and diff. **Added here:** cache changes in `report diff`, totals by step kind, `report json` | | |
| 12 | CLI | `tool` helpers, build, clean, compdb, import, graph, targets, modules, native, toolchains, report, test, cache, lock, package | | |

The scheduler gaps, packages, assets and packaging keep their old order. This branch did configurations/toolchains, the cache, diagnostics and testing, in that order, one commit each.

## Configurations and toolchain detection
Named configs live in the manifest: `config NAME` then `optimize` (0–3, emitted as `-O`), `debug` (on adds `-g`), `flags`, `link_flags`, `define`. `--config NAME` selects one. With no selection, the first config is used. A custom name is just another block.

Typed options are one line, the same shape in the manifest and in `config.okay`: `option NAME bool|int|string = VALUE`. `config.okay` sits next to the manifest and may also say `config = NAME`. `--opt name=value` overrides the file. `if OPTION` and `if OPTION == VALUE` add flags and defines when the value matches. Bool words are on/off, yes/no, true/false, 1/0. A bad value is an error at load time. The chosen flags become part of the command line, so the existing incremental check rebuilds when the config changes.

`okay-build toolchains` looks for gcc, clang and the MinGW cross compiler on PATH, plus any `--search DIR`. MSVC is `cl.exe` and `link.exe`. `--msvc-root DIR` walks `VC/Tools/MSVC/<version>/bin/Hostx64/x64`. On a Windows build the same walk also reads `VSINSTALLDIR`, `VCToolsInstallDir`, and `HKLM\SOFTWARE\Microsoft\VisualStudio\SxS\VS7` (and the WOW6432Node copy) through advapi32. It does not run vswhere. The registry read is compiled into the Windows program only. It was cross-compiled and started under Wine here. It was not run on Windows, and no Visual Studio install was present, so a real `cl.exe` discovery is unverified.

## Distribution layout
A `dist` block tells `okay-build package` to assemble the same shape as `scripts/build-windows-dist.sh`: the launcher and its DLL at the top, `Tools/` with the other programs and a second copy of the DLL, `VERSION.txt` in both places, `Assets/Textures`, `Assets/Fonts`, `examples/<folder>/`, and `README.txt`. The script itself is not run.

## Response files for MSVC
The `msvc` preset writes response files as UTF-16LE with a BOM (`FF FE`) and a CRLF after each argument. `rsp_utf16 = off` in the toolchain block turns that off. Other toolchains stay one byte per character.

## FIFO jobserver
If `MAKEFLAGS` or `OKAY_JOBSERVER` contains `--jobserver-auth=fifo:PATH`, okay-build opens that fifo and takes a byte before each command, the same way it takes a byte from the pipe form. It is a client only.

## Package checksums
`okay.lock` now ends each line with an FNV-1a 64-bit hash of the files under that package path (relative names, then bytes). A later build refuses to run when the tree hash differs. This is change detection, not a security hash.

## Report diff
`okay-build report diff A B` reads two saved reports (history numbers or file paths) and prints steps that are only in one of them, and steps whose time changed.

## Imported compiles in the cache
An imported command whose first word is gcc, g++, clang, clang++ or cl, and which passes `-c` or `/c`, is preprocessed and keyed like a structured compile. A later build that is missing the object copies it back and does not compile. Archives and links are left as ordinary commands.

## Native manifest (no CMake)
`okay-build native <repo>` reads the source tree, not a CMake build directory. It writes a `build.okay` with `okay_crypto`, `okay_platform`, `okay_engine` and `test_math`. Files that are only compiled for other platforms or optional backends (Steamworks, the Win32 and web platform files) are left out. Includes and the Linux defines (`OKAY_HAVE_SODIUM`, `OKAY_NET_CRYPTO`, `OKAY_PLATFORM_HAVE_OWN`, and `OKAY_PLATFORM_X11_HEADERS` when those headers exist) are written into that manifest. The real `test_math` run is recorded below when it has been measured.

## Compact state (OKB1)
The state file is now binary, version 1, magic `OKB1`. Paths are stored once. Hashes are 8-byte integers. The whole file is read in one shot (mapped, then copied into a pool the records point at). A file that still starts with `okaybuild-state 3` or `okaybuild-state 4` is read as the old text. A journal after a killed build is still text and is applied on top. The mtime+size shortcut is unchanged: a matching stamp is not hashed again. `--profile` prints plan time and state time apart.

## Benchmarks on the 339-step test_math tree (2026-11-17, this machine, OKB1)
Same configure as before: shallow clone, Ninja Debug `-O0 -g0`, tests on, player/editor/launcher/sandbox/assimp off, sodium on, `-j2`. Import is 335 compiles, 3 archives, 1 link. Not Windows. These numbers replace the earlier 63.5 ms no-op.

No-op, median of 20, process start included, after the binary state existed:
- okay-build: 29.6 ms (runs from 27.8 to 35.0). Profile of one of them: plan 2 ms, state 12 ms, dirty-check 8 ms, wall 23 ms inside the process.
- Ninja `test_math`: 28.7 ms (27.8 to 33.3).

The state file is 3.9 MB (`OKB1`) instead of 11 MB of text. The old gap of about 38 ms is about 1 ms on this run.

Cold build, clean tree, same `-j2`:
- Ninja: 439.7 s
- okay-build: 413.5 s. Profile: plan 3 ms, state 0 ms (nothing saved yet), dirty-check 5 ms, preprocess 0 ms, run command 819723 ms summed on two workers, depfile+hash 1495 ms, wall 413489 ms. Ran 339 of 339.

Preprocess is 0 because an imported step is the compiler command itself, not a structured compile that runs `-E` first. The cache therefore does not restore those outputs: deleting them and building again would compile them again. A cache-hit rebuild was not measured on this tree for that reason. The separate preprocess timer is in `--profile` for structured compiles.

## Asset pipeline (design only, not built)
Round 15 update: the first piece is built (`importer` key `tool = TARGET`, see Round 15). The text below is the older design.
A pipeline would be a rule in the manifest: a source suffix, a tool, an output suffix, and a folder to scan. okay-build would turn each match into an action edge. The engine's importers are inside the engine and the editor, not a program this tool can run. Until there is a command-line importer, assets stay as hand-written `action` blocks. No engine file was changed. The question for the owner is in the round report: is a small importer program allowed, or do assets stay as actions?

## MSVC flag spelling
The `msvc` toolchain preset drives `cl.exe`, `link.exe` and `lib.exe` (object `.obj`, library `.lib`, program `.exe`). Configs, defines and includes are spelled for that driver: `/Od` `/O1` `/O2` `/Ox`, `/Zi`, `/D`, `/I`, `/Fo` on a compile, `/OUT:` on `link.exe` and `lib.exe`, `/Fe` when the linker itself is `cl.exe`, `/LIBPATH:` and `name.lib` for libraries. A compile passes `/showIncludes`. Lines that say `including file:` are written into the same depfile the gcc path already reads, so a named header is a real dependency. Long commands use the existing response-file path (`tool @file`, one argument per line). This was checked with a fake `cl.exe` that records its arguments. It was not run against a real Microsoft compiler.

## Compiler cache
Before a compile that is going to run, okay-build preprocesses that file and builds a cache key from three pieces: the preprocessed text, the compile command, and the compiler file's own bytes. The hash is FNV-1a 64-bit. It is not collision-safe. Two different inputs can land on the same key. The cache is a speed-up, not a security boundary, and it is not a cryptographic check. `--no-cache` turns it off.

A hit copies the stored object and its depfile back and does not compile. A miss compiles and stores both under `.okaybuild/cache/<key>/`. Changing the source, a header that the preprocessor sees, the command line, or the compiler file produces a different key, so the old entry is simply not used. `--cache-max N` (bytes, or a `k`/`m`/`g` suffix) evicts the least recently used entries until the total fits. One entry that is itself bigger than the limit is kept. `okay-build cache stats` prints the entry count, the bytes, and the limit. `okay-build cache clean` deletes the cache.

## Report history and test check counts
Each build keeps a copy under `.okaybuild/reports/N.txt`. The last 20 are kept. `okay-build report history` lists how many. `okay-build test` reads a line such as `4 checks, 1 failed` from the program's output and repeats those counts next to PASS or FAIL.

## Diagnostics
Each step that runs records its kind, its description, how long it took, and whether the compiler cache hit, missed, or was not involved. The build writes that to `.okaybuild/report`. `okay-build report` prints the step count, the cache hit rate, the slowest steps (up to ten), and the summed time. `--profile` still prints the older plan/dirty/command/wall line. The report is the per-step view.

## Testing
`okay-build test` builds every exe marked `test = on` (a library cannot be a test) and then runs those programs. If none are marked, it runs exe targets whose names start with `test`. Anything else is left alone. The runs use `-j`, the same limit as the build. On Windows the wait is `WaitForMultipleObjects`, so the tool still does not use `<thread>`. The command prints `PASS` or `FAIL name exit N`, then `N tests, M failed`, and writes the same facts to `.okaybuild/test-report`. Exit status is 1 when a test fails.

## Scheduler memory limit
An action may say `memory = N` (a plain integer, the unit is whatever the manifest author means). `--memory N` is the budget. The scheduler will not start a step whose memory would push the running total over that budget, on top of the existing pools. A step that by itself needs more than the budget is refused before anything runs. With no `--memory`, nothing is counted and the old behaviour stays.

## Cancellation and a killed build
Each finished step is appended to `.okaybuild/state.journal` before the build ends. The final save folds that into `.okaybuild/state` and deletes the journal. If the process is killed first, the next run reads the journal and does not repeat a step that finished. Ctrl+C sets a flag, stops starting new steps, and ends the running command (its process group). The process then exits 130. ## Packaging
`okay-build package` builds an exe and copies it into `dist/<name>/` with each `runtime` file beside it and each `assets` folder kept as a folder. `PACKAGE.txt` lists every copied path. Windows loads a DLL from the exe's own directory, so runtime files sit next to the exe on purpose.

`scripts/build-windows-dist.sh` (read, not called) does more, and only for the whole engine: `OkaySpace.exe` at the top, the editor and the player under `Tools/` (no DLL since 2026-11-27; `dist` copies one only when a `dll` line names it), `VERSION.txt` in both places, `Assets/Textures`, `Assets/Fonts`, a curated `examples/` list, and `README.txt`. okay-build package is the general layout for one target. It does not assemble that full engine distribution.

## Packages and lockfiles
A manifest may declare local packages: `package NAME`, then `path`, `version`, and `depend = OTHER VERSION`. There is no download and no registry. Resolving checks that every dependency names a package in the same manifest and the same version. A mismatch is an error that names both versions. The first build writes `okay.lock` (name, version, path, sorted). Later builds refuse to run when the lock and the manifest disagree, so the set of packages stays reproducible. `okay-build lock` writes or checks the same file.

## Jobserver
`--jobserver` opens a pipe and puts `-j` minus one `+` tokens in it (this process keeps one slot without a token, which is the usual arrangement). It publishes the read and write ends in `OKAY_JOBSERVER` and in `MAKEFLAGS` as `--jobserver-auth=R,W`. A later okay-build sees that and takes a token before each real command, then puts it back. One slot stays implicit so a nested run can make progress without waiting for a token that its parent is holding for it. On Windows the same idea is a named semaphore (`OKAY_JOBSERVER=sem:NAME`) instead of a pipe. The test runs two child okay-builds, each with `-j8`, under a parent `-j2 --jobserver`, and the number of leaf commands in flight stays at 2.

## Stage A (done, prototype): `tools/okaybuild/`
- `okay-build.cpp` (one file, ~350 lines, C++17, POSIX fork/exec). `build.sh` builds it and runs `test_okaybuild.cpp`.
- Manifest `build.okay`: `toolchain [gcc|clang|mingw]` block (cc, cxx, ar, flags, link_flags, suffixes), `target NAME exe|lib`
  block (sources, include, export_include, define, flags, link_flags, libs, deps), `outdir = DIR`.
- Commands: `build` (default), `clean`, `compdb`; options `-f FILE`, `-j N`, `--dry-run`, `--explain`, `-v`.
- Graph: compile -> archive/link actions; link order is computed (dependents before dependencies); target cycles reported.
- Up to date = output exists AND stored hash of (command line) AND hashes of source + every header the compiler listed
  (`-MMD -MF`, parsed by our own make-syntax reader) all match `.okaybuild/state`. Touching without editing rebuilds nothing;
  a recompiled object with identical bytes does not relink.
- Stage B additions (2026-11-17): stat shortcut (size+mtime trusted only if the file was already 2 s older than the moment
  it was recorded; `--no-stat` turns it off; `-v` prints hashed/trusted counts), response files for long link/archive lines
  (`rsp_threshold` in the toolchain block, default 30000 chars), quoted words so paths may contain spaces, `--build-dir DIR`
  (state, objects and outputs go there; manifest stays in the source dir), raw `action` blocks and `okay-build import`.
- The Windows host is now in this file (see the later note). The hash is still FNV-1a 64-bit: fine for change
  detection, not collision-safe for security. Structured targets use -MMD (system headers not tracked),
  imported ones keep CMake's -MD.

## No-op speed (2026-11-17, measured on this machine)
The old "27 ms vs Ninja 8 ms on 51 files" was before the -O2 and stat work. Re-measured here, median of several runs,
process start included, nothing else busy on the machine:
- 52 translation units, just built (105 inputs). Before: okay-build 2.54 ms and it read every input (hashed 105, trusted 0);
  Ninja 1.94 ms. After: okay-build 2.00 ms, hashed 0, trusted 105; Ninja 1.82 ms.
- 200 copies of a 64 KiB file, just built. Before: okay-build 12.7 ms (hashed all 200). Ninja 2.2 ms.
  After: okay-build 2.61 ms (hashed 0, trusted 200). Ninja 2.08 ms.
What changed: a modification time with sub-millisecond digits is trusted immediately (an ordinary write cannot keep it).
Whole-second and whole-millisecond stamps still wait until they were 2 s old when recorded, because two writes can share
them. A clean tree is checked on the calling thread and returns without starting workers. Reading a file, when it is
still required, uses one `read` loop. Forged timestamps that keep the same size are still not detected.

## Regenerating the manifest (2026-11-17)
A single `buildfile` block names a command, `inputs`, and an optional `depfile` (same make-style reader as compile
depfiles). `okay-build build` hashes those files. If the hashes differ from `.okaybuild/buildfile`, or there is no
record yet, it runs the command and reads the manifest again (at most twice). A hand edit of `build.okay` is left
alone until an input changes. `clean` deletes the record, so the next build regenerates. `graph`, `targets`,
`compdb` and `clean` do not regenerate. `--dry-run` does regenerate, because the planned steps come from the new file.

## Stage A follow-up (2026-11-17, grok/okaybuild-1): pools, generators, restat, -k, listings
Written from the same general ideas (a named slot counter beside the worker count, declared outputs as edges,
content hash of an output after the command, keep scheduling work that does not depend on a failure). No other
build tool's code was read.
- `pool NAME` / `depth = N` (at least 1). A step runs only when a worker is free and its pool has a free slot.
  Link steps (`LD`) use the built-in pool `link` with depth 1 unless the manifest sets `pool link` or `pool = none`
  on the target. `pool = console` is depth 1 and the command writes straight to the terminal.
- An action may list `outputs` (more than one), `restat = 1` and `pool`. A target may list `needs` (order-only:
  wait for the action that produces that file) and `pool` (the link or archive step only). A source that is some
  action's output does not have to exist when the graph is planned.
- `restat`: after the command, if every declared output has the same bytes as last time, the previous modification
  time is put back and dependents are not rebuilt. Dependents already skip identical bytes; restoring the time is
  what a later mtime check can see.
- `-k` / `--keep-going`: a failed step does not run its dependents, and other ready steps still run. Without `-k`
  the build stops taking new steps (steps already running finish).
- `okay-build targets` prints `name<TAB>lib|exe` and one line per raw output. `okay-build graph [name...]` prints
  each step as `id<TAB>kind<TAB>desc<TAB>output<TAB>pool=NAME` plus `deps` lines.
- Bug fixed (2026-11-17): a `#` used to end the line even inside quotes and inside `cmd`, so `sources = "a#b.cpp"` and
  `cmd = printf '#define V 3'` were cut in half. Comments are now stripped only outside quotes, and a `cmd` line is kept whole.
  The same test aborted the process: an output in the current directory has an empty parent path, and
  `create_directories` on that path throws out of the worker thread (`std::terminate`). Empty parents are skipped, and a
  worker exception fails that step instead of killing the process.

## What Ninja/Make do that okay-build does not yet
This list is the gap as of the first prototype. Later sections on this page land pools, restat, generator outputs,
`-k`, `graph`/`targets`, the console pool, manifest regeneration and a faster no-op. Still open after that: compdb of
imported commands, a jobserver, and a Windows host (see the design note). The old timing (27 ms vs Ninja 8 ms on 51
files) is replaced by the measurements in "No-op speed".

## Stage B: CMake importer (done as prototype)
`okay-build compdb` writes structured compiles and also imported commands that contain `-c` (the source is the argument after `-c`; links are left out). The entry uses `command` with the raw text and `directory` from the action.
`okay-build import <cmake build dir> [--run-dir DIR] [-o build.okay] [ninja targets/objects...]` runs `ninja -t commands` in an
already configured build dir (simplest robust source: every compile, archive, link and custom command, exact text, in dependency
order, with CMake's -MD -MF depfile flags). compile_commands.json is not enough alone (no link steps, no depfile flag), so it is
only a cross-check: the compile count matched (1284 = 1284). Each command becomes an `action` block (`cmd` is run verbatim by
`sh -c "cd DIR && CMD"`); edges are inferred from inputs/outputs (objects -> archive -> link); compiles wait for any custom step
that precedes them (`after`). `--run-dir` builds into another directory so Ninja's own tree is untouched (output paths in CMake
commands are relative). Result on the engine configure (Debug -O0, tests ON, editor/launcher OFF): all 2078 commands imported
(1284 compile, 7 archive, 787 link, 0 custom); dry run of the whole graph 0.14 s.
Real slice: the 53 `src/Core` objects of okay_engine + libokay_crypto.a (62 compiles + 1 archive), -j4, 4 cores:
Ninja 80.3 s, okay-build 87.8 s; no-op Ninja 35 ms, okay-build 82 ms (660 inputs trusted by stat, 9 hashed); all 53 Core objects
and the archive byte-identical to Ninja's; header edit (AssetManager.hpp): both rebuild 3 steps, 8.5 s vs 8.6 s; touch only: Ninja
rebuilds 3, okay-build 0. Where it fails / is weak on real commands: nothing broke on this slice, but untested: a real link of an
engine exe (needs the full 330-file engine lib), PCH (none in this configure), generated files (no custom steps in this
configure; order-only edges are not in `ninja -t commands`, so only the conservative `after` rule protects us), MinGW/Windows
configures, multi-config generators, `cmake -E` helper steps (need cmake installed), depfiles with unusual escapes. Imported
commands are CMake's, so include order and flags are exact by construction; the weak point is edge inference by file name.

## Stage C (design only): manifests from modules
Per-module manifests (the idea on branch `claude/modular-1`, `engine/modules/*/module.okaymodule`) would list sources,
public include dirs, defines and deps. A generator step turns them into `build.okay`. Not depending on that branch yet.

First slice (2026-11-17): `okay-build modules DIR [-o build.okay]` reads every `*.okaymodule` in that directory
(flat `key = values` lines: name, kind lib|exe, sources, include, export_include, define, deps) and writes one
`build.okay`. Unknown deps and a dep on an exe are errors. It does not build; the usual `okay-build` does that next.
It does not read the engine's real modules.

## Stage D (design only): CMake option logic
Today CMake decides: which backends (SDL/own), platform, MinGW cross, crypto (libsodium default), tests, packaging. Replace by a
`config.okay` of named options with typed values, `if` conditions on options/platform in the manifest, and a printed config
summary. Last step, only after B and C work and the owner agrees (rule 19).

## Honest effort estimate to replace CMake and Ninja for this repo
Ninja role: Stage A is about 70% of it; pools, restat, Windows host and speed work are about 1-2 weeks.
CMake role: import (B) about 1 week for compile/link of the engine; the hard part is what CMake also does here: ctest tests,
install/package steps, shader and asset generation, third-party fetch/config, MinGW cross toolchain quirks, WebGL/Emscripten
job. Realistic total 6-10 weeks of agent time to match the current CI matrix, and CMake must stay until every CI job passes
with okay-build. Worth continuing only as the staged, optional path: B first (cheap, shows whether the engine builds).

## Real engine executable through the importer (2026-11-17)
Configure: Ninja, Debug, `-O0 -g0`, tests ON, sandbox/launcher/editor/player/assimp/tools/OkayUI tests OFF,
libsodium found (packet encryption on). C files used clang (`/usr/bin/cc`), C++ used g++ (`/usr/bin/c++`).
`GL/gl.h` was missing at first (`libgl1-mesa-dev` installed, then the build continued). No code change in okay-build.

`ninja -j2 test_math`: 339 steps, exit 0. The program printed `15 checks, 0 failures`.
`okay-build import` of that target: 335 compile, 3 archive, 1 link, 2 order-only edges, 0 custom commands.
Built with `okay-build -j2` into a separate directory so Ninja's tree stayed put. 339 of 339 steps, exit 0.
Byte comparison of every `.o`, the three archives (`libokay_engine.a`, `libokay_crypto.a`, `libokay_platform.a`)
and `tests/test_math`: 339 files, 339 identical. The okay-build program also printed `15 checks, 0 failures`.
`libokay_engine.a` is 463,143,278 bytes on both sides.

No-op of that same 339-step import, measured after a clean okay-build so every stamp matched (median of 5, process start included):
okay-build 66 ms, Ninja 24 ms. Inside okay-build: plan+state load 42 ms, dirty check 9 ms, wall 52 ms, hashed 0, trusted 1835.
The state file is 11 MB and 105,057 rows because every compile records every header. A rewrite that interned paths and stored hashes as integers was not faster (state load about 54 ms, wall about 67 ms), so it was not kept. The gap with Ninja is that table, not re-reading file bytes.

## Player through the importer (2026-11-17)
Same configure as test_math, plus `-DOKAY_BUILD_PLAYER=ON` (SDL2 2.30 dev headers were installed). Ninja `okay-player`:
347 steps, `bin/okay-player` is 87 MB. okay-build import: 350 compile, 6 archive, 1 link, 14 order-only edges.
`okay-build -j2` in a separate directory: `ran 357 of 357 steps`, exit 0. Byte comparison of every `.o`, every
archive and `bin/okay-player`: 357 files, 357 identical. Both binaries exit 0 on `--help`. The help text differs
only because it prints its own path. The player was not given a scene and was not opened on a display.

## Windows host (2026-11-17, implemented, POSIX path unchanged)
`okay-build.cpp` compiles with `x86_64-w64-mingw32-g++-win32` (`-std=c++17 -O2 -static-libgcc -static-libstdc++`).
The Windows build does not include `<thread>`, `<mutex>`, `<condition_variable>` or `std::call_once`. Jobs are
started with CreateProcessW and the one thread waits on their handles with WaitForMultipleObjects (at most 64),
draining the stdout/stderr pipe every 20 ms so a full pipe cannot stall the child. Raw commands are written to a
`.cmd` file and run with `cmd.exe /C`, with the manifest `dir` as the process working directory. A tool invocation
longer than about 7000 characters, or any direct argv longer than 30000 (and never past 32767), is put in a
response file. File stamps use `GetFileAttributesExW` (100 ns ticks). A leading `/` path is tried as `Z:\...`
because Wine maps `/` to `Z:`. Under Wine (`WINEPREFIX=$HOME/.wine-okay`) a two-step `echo` graph and `-k` both
passed. The program was not tried on a real Windows machine.

## Windows host design note (2026-11-17, the plan this was written from)
The `toolchain mingw` block already names `x86_64-w64-mingw32-gcc-win32`, `g++-win32` and `x86_64-w64-mingw32-ar`,
object suffix `.o`, executable suffix `.exe`. On this machine that compiler linked a two-file static library and a
program. `file` reported `PE32+ executable (console) x86-64, for MS Windows`. The program was not run (no Wine).
The same shape is locked in by `testMingwSlice` in `tools/okaybuild/test_okaybuild.cpp`.

`okay-build.cpp` does not compile as a Windows program. Both the win32 and the posix MinGW g++ stop at
`#include <sys/wait.h>`. The tool runs commands with `fork`, `execvp`, `pipe` and `sh -c`. A Windows host has to
replace that, not just switch compilers.

What was checked about threads, because rule 21a says the win32 thread model cannot compile `<thread>`, `<mutex>`
or `<condition_variable>`: a small program that creates a thread, a mutex and a condition variable compiled and
linked with BOTH `x86_64-w64-mingw32-g++-win32` and `g++-posix` (MinGW-w64 gcc 13.2 on this machine). The win32
exe imported KERNEL32, msvcrt, libgcc and libstdc++. The posix exe also imported libwinpthread-1.dll. Neither exe
was run. This does not change rule 21a for the launcher, editor and player. It only says this particular compiler
accepted those headers. The build tool stays a POSIX program until the process code is replaced.

Replacement, when it is written (still not in this branch):
- `runCmd` becomes CreateProcessW. The working directory is the process argument (`dir` in the manifest), not a
  `cd` glued onto the command. Stdout and stderr come back through an inheritable pipe. Wait with
  WaitForSingleObject. One job at a time needs no thread header. A worker pool on the win32 compiler can use the
  threads that compiler accepted here, or a loop that waits on several process handles.
- Raw actions on Windows go through `cmd.exe /C`, because imported CMake lines use shell syntax (`: && ... && :`).
  A command with no shell metacharacters can be an argv array instead.
- Paths in the manifest already use `/`. Keep that until a tool rejects it.
- The command-line limit is 32767 characters. Response files already exist and the default threshold (30000) is
  under that limit. A Windows host should keep the threshold below 32767.
- Modification times: NTFS ticks are 100 ns, FAT is 2 seconds. The sub-millisecond shortcut is for stamps that
  actually change on every write. On a coarse Windows filesystem the 2 second rule is the one that is correct.
  That choice is part of writing the host, not something this note turns on.
- No cryptography. The change-detection hash stays a non-cryptographic 64-bit mix.

## Windows host plan (not implemented)
Replace `runCmd` (fork/exec/pipe) with CreateProcessW and an inheritable pipe; run raw actions with `cmd /C` instead of `sh -c`
(or run argv directly); lexically-normal paths use `/` already; mtime via `std::filesystem` is fine; 32767-char command limit
makes response files mandatory (done, threshold must be below it); no `cd` chaining, so set the working directory in
CreateProcess. Threads: use `std::thread`/`mutex` only in this dev tool, never in headers the launcher/editor/player reach
(rule 21a), and MinGW "win32" thread model cannot compile them, so build the tool with the posix MinGW or MSVC.

## Stage B follow-up (2026-11-17, second round)
Machine was loaded by other agents (load 5-8 on 4 cores) and disk fell under 4.5 GB, so some measurements are partial.
- Whole engine library (334 compiles + 3 archives, -O0 -g0, -j3): okay-build 7 min wall (423 s) when the machine was quieter; the
  Ninja run on the same configure took 725 s wall, 939 s user, 61 s sys (heavily loaded; wall times are NOT comparable, CPU times are).
  Objects: 333 of 334 byte-identical to Ninja's. `third_party/ufbx/ufbx.c.o` differs (47 bytes, same size; cause not found, no
  __DATE__ string seen) so libokay_engine.a differs too. No-op: okay-build 381 ms before the speed work, Ninja 52 ms.
- Test exes through okay-build (tests/test_serialize + tests/test_math, 341 steps incl. 2 links, 792 s wall under load, 977 s user):
  both run and pass (67 checks / 15 checks, 0 failures). The Ninja-built twin was NOT compared: disk ran low, so unverified.
  No-op of those 341 steps: 180 ms (before the speed work: not measured on this tree).
- Order-only edges: `ninja -t commands` drops them, so the importer reads `build.ninja` (build statements, phony nodes) and keeps
  every edge that leads to another imported output as `after`. On the engine configure only 2 exist (archive after crypto/platform
  archives); no real generated file exists in the Linux configure (only `configure_file` at configure time and a Windows version
  resource in cmake/OkayWinVersion.cmake). The mechanism is tested with a real CMake+Ninja tiny project (custom command makes gen.h).
  Custom steps: their output is found by matching a build.ninja CUSTOM_COMMAND output against the command words (if none matches
  the step always runs); absolute existing file inputs of the edge are tracked. With `--run-dir`, absolute paths of the build tree in
  commands (`cd BUILD`, `-IBUILD`) are rewritten to the run tree.
- Speed: the "9% slower" earlier was load noise. `--profile` on the 62-file slice: user CPU 70-72 s for both tools; okay-build's own
  work is plan 80 ms, dirty checks 9 ms, depfile+hash 40 ms in total (below 0.3% of the run). The real problem was the no-op:
  copying each state record, stringstream parsing, two filesystem calls per file, and building the tool with -O0. Fixes: no copy,
  hand-parsed state, one stat(2), hash maps, `build.sh` now -O2. Slice no-op 250 ms -> 23 ms at -O2 (30 ms at -O0); Ninja 25-29 ms.
- MinGW: importing a MinGW configure of the engine works after two importer fixes (archive tool is `x86_64-w64-mingw32-ar`,
  objects end in `.obj`); the Core slice imports as 62 compiles + 1 archive. It was NOT built (disk stop), so bytes vs Ninja are
  unverified for MinGW. The CMake configure used: toolchain cmake/mingw-w64-x86_64.toolchain.cmake, tests/sandbox/launcher/
  player/editor/assimp OFF (the launcher/player/editor targets need SDL2 for MinGW).

## Added on claude/okaybuild-2 (what was written from)
Written from general knowledge only (a content-addressed store, write-to-temp-then-rename, a process-group kill, JSON text), no other tool's code.
- `toolchain auto` / `--toolchain auto|gcc|clang|mingw|msvc`: runs the same probe as `okay-build toolchains` (`--search`, `--msvc-root`, PATH). `auto` takes the first found: msvc, clang, gcc, mingw on a Windows host; gcc, clang, mingw, msvc elsewhere. `cc`, `cxx`, `ld`, `ar` set by hand in the `toolchain` block are kept. Nothing found is an error that says so. How to try: `okay-build compdb --toolchain gcc` and read `compile_commands.json`.
- Cache: `--cache-dir DIR` or `OKAY_CACHE_DIR`. The key leaves out the values of `-o`, `-MF`, `-MT` and `/Fo`, `/Fd`, so a second build tree with the same sources hits. The key is still FNV-1a 64 bit: not cryptographic, not collision-safe, a speed-up only. Entry format `okaybuild-cache 2` (key, object size, depfile size); old format-1 entries are refused and rebuilt.
- `okay-build report json`; `report` ends with totals by step kind; `report diff A B` prints `cache: STEP miss -> hit`.
- `okay-build test [NAME...] [--timeout SECONDS]`. A timeout kills the test's process group (POSIX) or the process (Windows, `TerminateProcess`), exit code shown as 124. The Windows timeout code is only cross-compiled, never run.

## Round 6 on claude/okaybuild-3: engine library and `test_math` from a native manifest (2026-11-17)
Written from general knowledge only; no other tool's code was read. Linux only: nothing here was run on Windows.

How to try it (Linux, g++, SDL2 and libsodium dev headers, about 2 GB of disk for the tree):
`g++ -std=c++17 -O2 -pthread tools/okaybuild/okay-build.cpp -o /tmp/okay-build` then
`sh tools/okaybuild/examples/native_test_math.sh /tmp/okay-build /tmp/okb-tree 2`.
It runs `okay-build native` (writes a manifest from the source tree), builds `okay_crypto`, `okay_platform`, `ufbx`, `okay_engine` and `test_math` (340 steps, Debug `-O0 -g0`) with no CMake or Ninja, and runs `test_math`. You should see `15 checks, 0 failures`. Delete the tree afterwards.

What this found and fixed:
- The generated manifest missed the `shared/` include directory (`AntiCheatChecks.hpp`, `RobotoFont.h`), so `Net/RelayServer.cpp` did not compile. `native` now adds `shared` to the include list when the folder exists. (CMake adds it per file; we add it for the whole engine target, which is a small difference in include paths and no difference in the result.)
- After a build that restored objects from the cache, every later no-op re-read those object files (the saved size+mtime no longer matched), about 300 ms for 52 objects. The saved stamps are now refreshed when the bytes still match (`refreshStamps`), also on a no-op run.

Result: the okay-build `test_math` printed `15 checks, 0 failures`, the same as the CMake/Ninja `test_math` built from the same tree. Not compared: object files byte for byte (the two builds use different flag sets, for example CMake adds `-DOKAY_DEFAULT_ACCOUNT_*` and per-file options), so only the final run result was compared.

Timings, this machine (4 cores, `-j2`, Debug `-O0 -g0`, g++, one run each for the long ones, same source tree, CMake 339 steps vs okay-build 340; not Windows):
| | okay-build | Ninja |
|---|---|---|
| cold build (cache on, 0 hits) | 8 min 40 s | 9 min 09 s |
| one header edit (`Core/Time.hpp`, 52 compiles + archive + link), cache on, all misses | 4 min 59 s | 4 min 01 s |
| same edit, `--no-cache` | 3 min 28 s | 4 min 01 s |
| no-op, median of 15 | 12 ms | 34 ms |
So with the compiler cache on, a miss costs one extra preprocess run per file (that is the 20% on the edit). The cache earns it back only on a hit: the same header edit as a comment only (same preprocessed text) took 7 s because all 52 compiles were hits. A cold build is compiler-bound in both tools, so the two cold numbers are close and one run each does not show a real difference. The first okay-build cold attempt (not counted) was disturbed by other work on the machine.

## Importers (claude/okaybuild-3, written from general knowledge, no other tool's code)
An `importer` block maps a file pattern to a command line, one action per matching file. It is a way to say "turn every `assets/*.png` into `out/*.tex` with this tool". The tool itself can be any program; okay-build links no engine code and the engine importers are untouched.
```
importer textures
  pattern = assets/**/*.png        # one folder, or ** for sub folders; * and ? match inside a file name
  output  = out/{dir}/{stem}.tex   # must use {stem}, {name} or {input}
  cmd     = sh tools/conv.sh {input} {output} {settings}
  settings = --quality 5           # part of the command key: changing it rebuilds every file
  inputs  = tools/conv.sh          # extra files every output depends on (the tool, a shared table)
  depfile = out/{stem}.d           # optional, make-style, like an action
  pool    = none                   # optional
end
```
Fillers: `{input}` the file, `{name}` its name, `{stem}` the name without extension, `{ext}` the extension without the dot, `{dir}` the folder under the pattern's base (empty at the top), `{output}`, `{depfile}`, `{settings}`.
- Each file becomes an ordinary `RUN` step, so it is tracked, hashed, listed by `targets` and `graph`, and can be built by output name or waited on with a target's `needs`.
- Only a changed asset rebuilds. A changed `settings`, `cmd` or `inputs` file rebuilds all. A deleted output rebuilds only itself. A new matching file is picked up on the next run. A removed source leaves its old output in place (nothing deletes outputs).
- `{output}` in the command is really `out/{stem}.partial.tex`: the tool writes there and okay-build renames it to the real name only when the command succeeded. A failing importer leaves neither the partial nor the real output (an older good copy is removed too, so a later step cannot use it by mistake).
How to try: `sh tools/okaybuild/build.sh /tmp/okb` runs the tests (`importer blocks ...` is the group). By hand: make `assets/a.txt`, `tools/conv.sh` containing `cat "$1" > "$2"`, the block above with `pattern = assets/*.txt`, `output = out/{stem}.bin`, `cmd = sh tools/conv.sh {input} {output}`, then `okay-build`, edit one file and run it again with `--explain`.
Also fixed on this round: `poolStr` (the string pool the state records point into) was written from several worker threads without a lock, which could make a record lose an input on a parallel build (seen once as a flaky "new input" rebuild in the new test); it has its own lock now.

## Per-configuration output folders and a build trace (claude/okaybuild-3)
Written from general knowledge only (the Chrome trace event format is a public JSON description: complete events with name, category, phase `X`, start and duration in microseconds, process and thread ids).
- `outdir = build/{config}` in the manifest: `{config}` becomes the selected configuration's name (`--config NAME`, `config.okay`, or the first `config` block), or `default` when the manifest has no config blocks. Programs go to `build/<config>/`, objects to `.okaybuild/obj/<config>/<target>/...`. Outputs are tracked by path, so building `release` after `debug` does not touch the debug files, and going back to `debug` rebuilds nothing. `clean --config release` removes only that folder. Without `{config}` in `outdir` nothing changes from before.
- `--trace FILE` writes the steps of that run as Chrome-trace JSON (`{"traceEvents":[...]}`): one `X` event per step (`cat` is the step kind CC/AR/LD/RUN, `args.cache` is hit/miss/-/fail), one row per worker thread (`worker N`, named by `M` events), times from the first step. Open it in a trace viewer that reads this format (for example a browser's trace page). A no-op run writes a file with no steps; a failed build still writes it. It is written to a temp file and renamed. Windows builds record every step on row 1 (that path runs steps from one thread).
How to try: `printf 'outdir = build/{config}\nconfig debug\n optimize = 0\nend\nconfig release\n optimize = 2\nend\ntarget app exe\n sources = main.cpp\nend\n' > build.okay`, then `okay-build --config debug --trace t.json`, `okay-build --config release`, `ls build`; the tests are the group `outdir with {config} ...` in `sh tools/okaybuild/build.sh /tmp/okb`.

## Round 7 on claude/okaybuild-4: test XML, test shards, toolchain versions (2026-11-18)
Written from general knowledge only. The JUnit-style XML layout (testsuites, testsuite, testcase, failure with a message) is a widely used public convention; no other tool's code was read. Linux run only; the Windows build was cross-compiled, not run.
- `okay-build test --junit FILE` writes the run as XML: one `testcase` per test, a `failure` element (message `exit N` or `timed out`, the last 4000 bytes of the test's output, XML-escaped) for each failing one. No run times are recorded.
- `okay-build test --shard I/N` runs the tests whose position in the sorted name list is I, I+N, I+2N and so on (1-based I). Only that shard's programs are built. An empty shard passes. Use it to split the tests over several machines.
- `okay-build toolchains --versions` adds `version=...` to each found toolchain: the first line of `cxx --version` for gcc/clang/mingw, and for MSVC the folder name under `VC/Tools/MSVC/<version>/` (`unknown` when the path has no such folder). It does not run `cl.exe` (that needs the Visual Studio environment). Choosing between several installs by version is not done.
How to try: `sh tools/okaybuild/build.sh /tmp/okb` (group `test --junit writes XML ...`); by hand, in a manifest with `test = on` programs, `okay-build test --junit r.xml`, `okay-build test --shard 1/2`, `okay-build toolchains --versions`.

## Round 8 on claude/okaybuild-4: MSVC version choice, `tool` helpers, compressed cache, first byte comparison (2026-11-18)
Written from general knowledge only; no other tool's code read. Linux only, nothing run on Windows.
- **MSVC versions.** Every install found (PATH, `--msvc-root`, registry on Windows) is a candidate with its version folder name. The old code sorted version names as text (14.9 after 14.10) and let the first root win. Now: the cl.exe on PATH still wins (someone opened a developer prompt on purpose); otherwise the highest version, compared number by number. `--msvc-version PREFIX` pins one (`14.3` matches `14.38.33130`), and a pin that matches nothing leaves msvc missing. Tested with fake folders only. No test was run on the old code first (the text-sort bug was seen by reading it).
- **`okay-build tool ...`** for importer and action commands: `copy SRC DST` (makes folders, writes via a `.partial` file and renames), `hash FILE...` (FNV-1a 64, not a security hash), `pack DIR OUT`, `unpack PACK DIR`, `list PACK`, `z IN OUT` and `unz IN OUT`. Pack format `OKPK` is our own (table of contents of sorted paths, sizes and hashes, then the bytes; no times, so the same folder always gives the same bytes). Unpack refuses paths that are absolute, hold `..` or `:`, cut-short files and damaged entries. No directories, links or permissions are stored.
- **`--cache-compress`.** New cache entries are stored compressed in our own LZ77 format `OKLZ` (written from the general idea of distance/length pairs; layout in the source comment). Off by default. Reading always works for both kinds, marked by a fifth `lz` line in the entry's `meta`. A damaged compressed entry is a miss and is removed. The test shows the object is under half the size on repetitive code. Speed was not measured. The hash is FNV-1a: damage detection only.
- **Manifest quoting (found by the comparison below).** A define could not hold a double quote, so the engine's `OKAY_DEFAULT_ACCOUNT_*` string defines could not be written. `\"` inside a value is now a literal quote (`define = "NAME=\"text\""`), and the manifest writers escape quotes the same way. Side effect: a value ending in backslash then quote, such as `"C:\dir\"`, now means something different. Use forward slashes. `okay-build native` does not add those two defines yet.
- **Byte comparison against CMake, small target.** `okay_crypto` (9 files), CMake Debug-less (`CMAKE_BUILD_TYPE=None`, `-O0 -g0`) with Ninja versus an okay-build manifest taken from `okay-build native` plus `-I engine/include` and the two account defines (`-g` from CMake's Debug type was avoided on purpose, because debug info records paths). Result: all 9 object files byte-identical. The archive differs only in member order (CMake lists them in its own order, we sort by source name); extracted members are identical. Warning flags (`-Wall` and so on) do not change the output. Only this one library was compared, not `okay_engine` or `test_math`, and with debug info on the paths would differ.
How to try: `sh tools/okaybuild/build.sh /tmp/okb`; by hand `okay-build tool pack some_folder out.okpk`, `okay-build tool list out.okpk`, `okay-build --cache-compress` then `okay-build cache stats`, `okay-build toolchains --versions --msvc-version 14.3`.

## Round 9 on claude/okaybuild-4: account defines, archive order, measured memory, engine objects against CMake (2026-11-18)
Written from general knowledge only; no other tool's code read. Linux only. The "wait4 resource usage" and "ELF object" facts are from the public OS documentation and by looking at our own outputs.
- **Account defines.** `account_defines = on` (a top-level line, written by `okay-build native`) adds `-DOKAY_DEFAULT_ACCOUNT_URL="..."` and `-DOKAY_DEFAULT_ACCOUNT_KEY="..."` to every compile, found the way `CMakeLists.txt` finds them: the environment when either variable is set, else `config/public-account.json` (`url`, `key`). The values are never put in a manifest, never printed (`-v`, `-n`, failure messages show `<hidden>`) and never written to `compile_commands.json`. The line `okay-build: account defines: url yes, key yes (from environment)` says only where they came from. Not hidden: the compiler's own output if the compiler itself prints the macro text, the preprocessed text held in memory for the cache key, and the object file (the strings are compiled in, as with CMake). A `-D` option is not supported (CMake's third source).
- **Archive member order.** `okay-build native` orders each target's sources by where the path first appears in `engine/CMakeLists.txt` (only that order is read), the rest by name. `okay_crypto` now gives a `libokay_crypto.a` byte-identical to CMake's. The full engine archive was not compared (the objects were, see below, but not the archive; the order rule is the same one).
- **Measured memory.** Each command's peak resident size comes from `wait4` (POSIX). Saved per step in `.okaybuild/memory`. `--memory-mb N` sets the budget in MiB and gives a step without a declared `memory` its measured peak from the previous run (rounded up, at most N). A step with no record counts as 0, so a first run is unthrottled. Not measured on Windows. Cache hits run nothing and keep the old value. The peak is the biggest single process in that step's tree, so two big children that run at once count once.
- **Engine objects against CMake (`okay_engine` plus the 6 platform files and ufbx: 337 files, `-O0 -g0`, `CMAKE_BUILD_TYPE=None`, g++ 13.3 and gcc, Linux).** Result: 337 of 337 byte-identical when the manifest spells include folders and source paths as absolute paths, the way CMake does (`OKB_ABS_INCLUDES=1`). Without that, 335 of 337: two files differ and only because of the path spelling:
  - `Render/ModelImport.cpp`: a header macro embeds `__FILE__`, which shows `engine/include/...` (relative) against `/home/.../engine/include/...` (absolute).
  - `third_party/ufbx/ufbx.c`: ufbx records `__FILE__` too, and ours also had `-std=c11` where CMake uses the compiler default; the flag was removed.
  Two more differences were handled in `native`: CMake gives `BuildInfo.cpp` `-DOKAY_ENGINE_VERSION="<project version>"` (now read from `CMakeLists.txt` `project(... VERSION x)` and given to the whole engine) and `ImageDecodeJpeg.cpp` gets `-Wno-narrowing` (now global). Neither changes any other object. Warning flags and `-isystem` against `-I` for SDL2 do not change an object.
  Cost of the absolute spelling: the object depends on where the source tree sits. The compiler cache key already ignores output paths but includes the preprocessed text, so two checkouts in different folders would not share entries for these files.
  How to try (about 20 minutes, a few hundred MB at a time): configure CMake (`-G Ninja -DCMAKE_BUILD_TYPE=None -DCMAKE_CXX_FLAGS="-O0 -g0" -DCMAKE_C_FLAGS="-O0 -g0"`), then `OKB_ABS_INCLUDES=1 python3 tools/okaybuild/examples/compare_objects.py /path/okay-build . /path/cmake-build /tmp/work 40`. It builds batches with both tools, compares, deletes. A first run of this script lost one batch to an interrupted ninja (the shell timed out and killed it); `OKB_ONLY=FILE` re-checks listed sources.
- Not compared: the linked `libokay_engine.a`, `test_math`, `-g` builds, other configures, Windows.

## Round 10 on claude/okaybuild-4: path_map, a shared-folder cache, remote-cache design (2026-11-18)
Written from general knowledge only; no other tool's code read. Tests for these parts were written before the code.

### path_map (checkout-independent objects)
`path_map = on` in the `toolchain` block (`okay-build native` writes it). For GNU-style compiles okay-build then spells the source file and every `-I` folder as an absolute path and adds `-ffile-prefix-map=<manifest folder>=/okay-src`. Everything the compiler records from a path (`__FILE__` in the file and in headers, and debug-info paths) then reads `/okay-src/...` wherever the tree sits. The command hash and the compiler-cache key replace the manifest folder by a fixed word, and so do the preprocessed text's line markers, so two checkouts in different folders share cache entries and do not rebuild when the tree is moved. Test: the same sources in two folders give byte-identical objects, print `/okay-src/a.cpp`, and the second folder hits the first folder's cache entry. Off, the relative spelling stays.
Are CMake builds still comparable? Yes, if CMake gets the same map: `-DCMAKE_CXX_FLAGS="-O0 -g0 -ffile-prefix-map=$PWD=/okay-src"` (and the same for `CMAKE_C_FLAGS`). CMake already spells everything absolutely. Without that flag CMake's objects hold the real folder and only files that embed a path differ (seen: `Render/ModelImport.cpp`, `ufbx.c`). The hash change also means the first build after upgrading rebuilds everything once (command hashes now use the fixed word for the manifest folder).
MSVC spelling (`/pathmap`) is not done.

### Shared-folder cache (`--remote-cache DIR`, `OKAY_REMOTE_CACHE`, `--remote-cache-readonly`)
Off by default. The local cache stays first. On a local miss okay-build looks in `DIR/<key>/`; a good entry is copied into the local cache and used (log line `remote cache hit`). A new local entry is copied to `DIR/<key>/` (unless read-only). The key and the entry layout (`meta`, `obj`, `dep`; compressed or not) are exactly the local ones, so a folder can be rsynced or put on a network share by hand. An entry is built as `<key>.tmpN` and renamed, so readers never see a half entry; a reader never deletes a bad remote entry (it counts as a miss) and the next push replaces it. A folder that cannot be used is a warning and the build goes on without it. Tests use fake folders only.
How to try: two clones, `okay-build --remote-cache /some/shared/dir`, build in the first, then in the second and look for `remote cache hit`.

### Design for a real remote cache (not written)
- **Same key.** FNV-1a of (preprocessed text with the checkout folder normalised, compile command without output names, compiler file bytes). FNV is not collision-safe: a shared network cache is a place where someone could plant a colliding entry, so before any network tier the key must become a strong hash (our own, written from a public description) and the entry must carry the hash of the object, checked on restore. Today's local and folder tiers are for one user or one trusted team folder.
- **Protocol.** `GET /<key>` returns the entry as one file (meta, obj, dep with lengths), `PUT /<key>` stores it, with plain HTTP over our own socket code (no library). Objects are compressed with `--cache-compress` before sending. A PUT never overwrites a good entry; a GET that fails or is slow (a few seconds) is a miss, so the network can never fail a build.
- **Trust and secrets.** Read-only for ordinary builds, write only for CI. A token comes from an environment variable and is never printed (the `redact` list already exists). No entry is executed, only copied.
- **Not decided:** eviction on the server (the local LRU idea), entry size limits, and whether to ship objects built with `-g` (their paths are covered by path_map).

### Linked outputs against CMake, and native_test_math.sh re-run (2026-11-18, Linux, `-O0 -g0`, g++ 13.3)
- `sh tools/okaybuild/examples/native_test_math.sh okay-build /tmp/tree 2` on the merged tree: 352 steps, 0 cache hits (cold), `15 checks, 0 failures`. Tree 1.2 GB including the cache.
- CMake `test_math` (351 steps) configured with `-O0 -g0 -ffile-prefix-map=<repo>=/okay-src`, against okay-build with `path_map = on` (the way `native` now writes it):
  - `libokay_engine.a`: our archive holds 330 members and CMake's 331. All 330 shared members are byte-identical, in the same order. The one extra is `ufbx.c.o`: CMake puts the ufbx object inside the engine archive (at position 304); we build ufbx as its own library, because a manifest target has one flag set per target and ufbx needs `-w -O2` and no C++ flags. Cause: manifest shape, not a compile difference.
  - `libokay_platform.a`: all 6 members byte-identical. The archives differed only in member order, because the platform files are listed in `cmake/OkayPlatform.cmake`, which `native` did not read. It does now (order hint only). The new order was checked on the real tree by looking at the generated list, not by rebuilding the archive.
  - `libokay_crypto.a`: byte-identical.
  - `test_math`: byte-identical (`cmp`), 31,784 bytes both.
- Not compared: `libufbx.a` (no CMake counterpart), builds with `-g`, other compilers, a Release configure.

## Round 11 on claude/okaybuild-4: okay-build reads the CMake files itself, runs add_test lines, per-file flags (2026-11-18)
Goal: get nearer to building the real engine (library, launcher, editor, player, tests) with okay-build instead of CMake, off by default (CMake stays the build).
Written from the public description of the CMake language (commands, quoting, `${}` expansion, `if()` conditions, lists, functions and macros) and from what ctest is for; no CMake, Ninja or other build-tool code or tests were read or used (rule 19a). The reader is `tools/okaybuild/cmake_reader.hpp`, included by `okay-build.cpp`.

**Measured before (at `69495456`).** `okay-build native` wrote 5 targets (`okay_crypto`, `okay_platform`, `ufbx`, `okay_engine`, `test_math`): 347 compile commands, 1 test program, no options, no per-file settings, a Debug-like `-O0 -g0` and libsodium switched on by hand. CMake's own list for the same tree is 1,183 sources in 820 targets with 834 `add_test` lines. Against CMake's `compile_commands.json` none of the 347 had the same `-D`/`-I`/flags (the hand-picked `-O0` and sodium defines, and no `shared` include folder on most). Nothing read the CMake files except to order archive members.

**What changed.**
- **`okay-build cmake <repo> [-o FILE] [--opt NAME=VALUE] [--build-type T] [--fetched NAME=DIR] [--audit]`.** Runs the CMake language subset the project uses and writes a manifest: variables and cache options (`--opt` is `-D`), `if/elseif/else`, `foreach` (lists, `IN LISTS`, `IN ITEMS`, `RANGE`), `function` and `macro` (parameters, `ARGN`, `PARENT_SCOPE`), `list`, `string` (including regex), `file(READ/STRINGS/GLOB)`, `find_package` (SDL2, Threads, OpenGL, PkgConfig), `find_program`, `find_path`, `check_include_file_cxx`, `pkg_check_modules` (asks `pkg-config`), `execute_process`, `add_subdirectory`, `include`, `FetchContent_*` (never downloads; `--fetched` names a folder), `add_executable`, `add_library` (static, interface, alias), every `target_*` command with PUBLIC/PRIVATE/INTERFACE propagation, `set_target_properties`, `set_source_files_properties`, `add_compile_options/definitions`, `add_link_options`, `include_directories`, `add_test`, `set_tests_properties`, and the generator expressions the project uses (`$<BUILD_INTERFACE>`, `$<TARGET_FILE>`, `$<TARGET_PROPERTY:t,INTERFACE_INCLUDE_DIRECTORIES>`). Anything else is counted under "not understood" in `--audit`, never guessed. A target whose source is missing or needs a download is left out with the reason (and so is everything that depends on it). The account-server defines are not written into the manifest: `account_defines = on` is written instead (they are read at build time, as before). The compiler's own include folders (`/usr/include`) are not passed as `-I`, because the compiler already searches them in its own order. `CMAKE_BINARY_DIR` reads `{bin}`, which a build turns into `<build dir>/<outdir>/ctest`.
- **Manifest: per-target `file_flag`, `file_define`, `file_include`** (`file_flag = src/a.cpp -w`): extra words for one source only (CMake's `set_source_files_properties`). A C file does not get `-std=c++17`/`-std=gnu++17`.
- **Manifest: `ctest NAME` blocks** (`cmd`, `cwd`, `timeout`, `will_fail`, `skip_code`, `serial`). In words, `{src}` is the checkout, `{bin}` the test folder and `{target:NAME}` a built program (it is built first). **`okay-build ctest [REGEX...]`** builds what the chosen tests need, runs them `-j` at a time (serial ones afterwards) in their folder (default `<build>/<outdir>/ctest/<folder of the CMakeLists>`, created), and prints `PASS`/`FAIL`/`SKIP` with the last 30 lines of a failing test. Default limit 1500 s (CTest's), `TIMEOUT` and `--timeout` override. Not done on Windows.
- **`output_name = NAME`** on a target (CMake's `OUTPUT_NAME`, for example the launcher that is built as `OkaySpace`); `ctest` and `package` follow it.
- **`tools/okaybuild/examples/compare_cmake_commands.py`** compares okay-build's compile commands with CMake's `compile_commands.json`.

**Measured after (Linux, g++ 13.3, this machine).**
- Default options: `okay-build cmake . --audit` reads the whole project in about 0.05 s: 3,447 commands run, 54 options, **815 of 820 targets written (the other 5 are 4 aliases and 1 generator target, not build targets), 1,338 compile commands, 830 of 834 tests written** (the 4 left reuse a name an earlier test already has; only the first is written). Not understood: 5 `string(MD5)` calls (their result is not used for any target).
- With the editor and player on (`--opt OKAY_BUILD_EDITOR=ON --opt OKAY_BUILD_PLAYER=ON --fetched imgui=...`): 818 targets, 1,391 compile commands.
- Against real CMake (configured on the same tree with `-DCMAKE_EXPORT_COMPILE_COMMANDS=ON`): default options **1,183 of 1,183 sources have identical `-D`, `-I` and flag sets**; with editor, player and launcher on **1,217 of 1,217** (the build folder inside `OKAY_TEST_OUTPUT_DIR` is ignored on purpose, the account defines are hidden on purpose). Found and fixed on the way: unquoted `NAME="x"` words keep their quotes, `file(STRINGS)` escapes `;`, `string(REGEX REPLACE)` argument order, `$<TARGET_PROPERTY>`, `-I/usr/include`, `-std=c++17` on a C file. The script compares the first command of each source: a source compiled in two targets is compared once.
- Tests: `tools/okaybuild/test_okaybuild.cpp` has 378 checks that pass here and 7 that need wine or libsodium (the same 7 as before this round; the first 340 checks are unchanged). 42 new checks (a second test covers comments, [[bracket]] arguments, macros, functions, lists, string commands and conditions): a synthetic project with options, `if`, `foreach`, functions, regex, an ALIAS, an INTERFACE library, per-file defines with quotes, a skipped target, `--opt`, `message(FATAL_ERROR)`, then building it and running its tests (PASS, WILL_FAIL, SKIP, a failing test with output, a timeout, a bad filter, a working-folder check).
- Real run, no CMake or Ninja: `okay-build cmake . --build-type None`, then `okay-build -f build.cmake.okay -j2 --build-dir /tmp/tree test_math` built the engine and `test_math` from that manifest: 351 of 351 steps, cold, `-O0`, `-j2` (wall time not meaningful: the machine was also running the test suite), tree 1.6 GB. Then `okay-build ... ctest` ran `math`, `sandbox`, `scene`, `serialize`, `structure_version`, `parent_cycles`, `jobs` and `versions_index` (a Python script test): 8 of 8 PASS. This machine has no libsodium, so the engine built the way CMake configures it here (own crypto fallback, `OKAY_HAVE_SODIUM` not set). The editor, player and launcher were compared at the compile-command level only and were **not built or linked** with okay-build (the link order of the mutually dependent UI libraries is unverified).
- **Not done:** Windows and MSVC (the reader compiles for MinGW; nothing was run), `ctest` on Windows, downloads (FetchContent sources are given with `--fetched`), `install`, `configure_file` and custom commands (counted in `--audit`), shared and object libraries (the target is skipped with its reason), per-test `ENVIRONMENT`/`LABELS`/`DEPENDS`, test run time in JUnit XML for `ctest`, the CMake regular-expression dialect (the C++ standard library's is used; the patterns the project uses behave the same), and link-step flags that CMake adds (`-rdynamic`, RPATH). Source compiled by two targets is checked once by the comparison script. Next gaps in order: build and link the editor, player and launcher; compare the linked programs; `ctest` JUnit and `DEPENDS`; Windows run.
- How to try it: `docs/try_it/okay-build.md`.

## Round 12 on claude/third-party-okaybuild-1: files the CMake code writes, the module commands, linking the programs (2026-11-23)
Written from the documented behaviour of each CMake command; no CMake, Ninja or other build-tool code was read or used (rule 19a).
- **Measured before (main at `6d3fc2ec`).** `okay-build cmake` wrote 6 of 26 targets with the editor and player on: `okay_engine` and everything that links it (14 targets, all tests) were skipped, because the engine now writes `ui_library_data.cpp` while CMake reads its files (`file(READ)`, `file(WRITE)`, `cmake -E copy_if_different`), and the reader dropped those writes. The reader also ran a real `cmake` for `execute_process(COMMAND ${CMAKE_COMMAND} ...)`. `modules_enabled.cpp` (from `cmake/OkayModules.cmake`) needed `file(GLOB)` with a `*` in a folder name, `get/set_property(GLOBAL)`, `cmake_parse_arguments`, `while`, `math`, `list(TRANSFORM)`, `separate_arguments`, `get_target_property`, `cmake_language(DEFER)` (`math` was skipped without a count). The folder glob found nothing, which hid the rest; once it worked, 209 commands were not understood.
- **What changed.** The reader keeps `file(WRITE/APPEND)` text in memory, reads it back, does `cmake -E copy_if_different/copy/make_directory/remove` itself and never runs `cmake`. A manifest `generate PATH` block carries each file (`text = "..."` lines with C escapes); the build writes it under `{bin}` before planning, only when the text changed, and a source in `{bin}` compiles like any other. `okay-build cmake` adds a `buildfile` block (every CMake file read plus `CMAKE_CONFIGURE_DEPENDS` inputs), so editing `assets/ui/*.okaydata` or a `CMakeLists.txt` makes the next build read the project again (`--no-regen` turns it off). Added commands: the ones listed above, `find_library`, `file(RELATIVE_PATH)`, `file(GLOB ... RELATIVE)`, `set_property(SOURCE/TARGET)`. `add_compile_definitions` now reaches every target of its folder, also ones made earlier (CMake applies it when it generates). Function scopes keep an undo record instead of copying every variable, and patterns are compiled once: reading the project takes 1.6 s of CPU (CMake's configure: 11 s here).
- **Measured after (Linux, g++ 13.3).** Editor and player on: 1,039 of 1,045 targets written (the 6 others are aliases and a generator target), 1,050 of 1,054 tests, not understood 8 (`string(MD5)` x5, unused; `set_property(CACHE)` x2; `get_property(DIRECTORY)` x1, test labels only). Against real CMake's `compile_commands.json` on the same tree: **1,559 of 1,559 sources have identical `-D`, `-I` and flags**. `ui_library_data.cpp` and `modules_enabled.cpp` are byte-identical to CMake's. `okay_modules.tsv` differs only in the two build-folder paths (`{bin}` against CMake's real path).
- **Building the programs from this manifest (no CMake, no Ninja):** `okay-build -f build.cmake.okay -j2 okay-editor okay-player okayspace-launcher test_math` plans 571 steps (about 440 of them the engine and its libraries). Run on a shared machine (load average 12 to 14 on 4 cores, about 2 compiles a minute) and stopped after 31 minutes: 70 of 571 steps done with no compile error (editor, player, launcher and engine objects, and `libokay_imgui.a`); the 2 steps running when it was stopped show as failed because they were interrupted. The linked editor, player and launcher are **not verified** yet.
- Tests: `test_okaybuild.cpp` gains `testConfigureTimeFiles` (13 checks) and `testCmakeModuleCommands` (7 checks, one of them covers about 40 `expect()` values inside the CMake file); both fail on the old tool (13 of 13 and the first check). `testDistLayout` read only one-line example lists; the dist script now has one name per line.
- **Review fixes (PR #1194).**
  - A generated file must stay inside `{bin}`. The reader tidies `{bin}/a/../b` and refuses a write or copy that climbs above `{bin}`, as well as `{bin}x`; it counts these as "write outside the build folder". The manifest parser accepts only `generate {bin}/<path>` and treats two spellings of one file as a duplicate. `plan()` follows links and refuses a file that lands outside `<build>/<outdir>/ctest`.
  - Only a real build writes generate files, and only the ones its planned compiles use, plus headers. `targets`, `graph`, `compdb` and `--dry-run` write nothing, and `clean` removes the files.
  - `cmake -E copy` into a folder copies into it.
  - `math(EXPR)` wraps `+ - * -x` around. A shift outside 0..63 and `INT64_MIN / -1` are errors.
  - Test: `testGeneratedFileSafety` (22 checks; 19 failed on the tool before the fix, and the old tool wrote `build/ctestx.txt` and `build/x.txt` from bad manifests). The real tree still gives 1,559 of 1,559 identical compile commands, and a real build writes the two engine sources byte-identical to CMake's.
- **Not done / unverified:** Windows (nothing run; the `buildfile` command runs through `sh`), `string(MD5)`, CMake's own regular-expression dialect (the C++ library's is used), install, custom commands, Release builds and `-g` objects not compared. Next: compare the linked editor, player and launcher with CMake's; `ctest` over the whole tree; a Windows run.

## Round 13 on claude/third-party-okaybuild-2: linking the editor, launcher and player (2026-11-24)
Written from the documented behaviour of each CMake command and from RFC 1321 (MD5); no CMake, Ninja or other tool's code was read or used (rule 19a).
- **Gaps found by comparing link lines** (`tools/okaybuild/examples/compare_link_commands.py`, new: it maps each object back to its source through both compile databases, and opens an OBJECT library that okay-build links whole):
  - `$<TARGET_OBJECTS:okay_editor_wm_panels>` expanded to nothing, so the editor lacked 3 objects (`OkayUIHostMenu/Objects/Panels.cpp`).
  - The player's `LINKER:-Map={bin}/maps/okay-player.map` was passed through as written: no `-Wl,` and no build-folder path.
  - The folder for the map (`file(MAKE_DIRECTORY)`) was never made.
- **What changed.**
  - `$<TARGET_OBJECTS:lib>` in a source list makes the program link that OBJECT library whole.
  - `LINKER:` becomes `-Wl,`, and `SHELL:` is split into words.
  - `{bin}` is resolved in compile and link flags.
  - New manifest line `folder {bin}/<path>` (from `file(MAKE_DIRECTORY)`, only inside `{bin}`); a real build makes it.
  - `string(MD5)` follows RFC 1321. The 5 anticheat key tests are named by an MD5 and had all been called `..._0`, so 4 were set aside; now all 1,055 tests are written.
  - `set_property(CACHE)` is accepted (editor hints only). `get_property(DIRECTORY PROPERTY TESTS)` and `set_property(TEST)` work, so the module labels reach 993 tests.
  - "Not understood" is now 0, both with default options and with the editor and player on.
- **Link lines against CMake/Ninja** (same tree, `-DCMAKE_BUILD_TYPE=None`):
  - Editor `OkayEngine`: 63 of 63 objects, the same set; the order differs, because the 3 panel objects come in through the whole-linked archive.
  - Launcher `OkaySpace`: 20 of 20 objects, same order.
  - Player `okay-player`: 2 of 2, same order; the map flag is the same apart from the build folder.
  - For all three, our libraries are the same set but in a different order: ours is a dependency order, CMake's is the listed order with repeats.
  - System libraries: CMake `-ldl -lSDL2`, okay-build the same plus `-lpthread` (CMake's Threads target adds nothing on this glibc).
  - The player's POST_BUILD `module_sizes.py` step (a size report, not needed to run it) is not run.
- **Built and linked with okay-build only** (no CMake, no Ninja; Linux, g++ 13.3, `-j2`, no optimisation):
  - `okay-build -f build.cmake.okay -j2 okay-editor okayspace-launcher okay-player` ran 572 steps plus the 31 the first, stopped run had already done (603 in all), in 41 minutes, with no errors.
  - The results: `OkayEngine` 148 MB, `OkaySpace` 119 MB and `okay-player` 113 MB, with the player's linker map in `{bin}/maps`.
  - A second build ran 0 of 603 steps.
- **Do they start?**
  - `OkayEngine --selftest` printed `editor selftest: OK` (rc 0). `okay-build ctest '^editor$'` gave `PASS editor`.
  - `okay-player --help` printed its usage (rc 0); `--build-info` said `build.json is missing` (rc 1, expected outside an exported game).
  - The launcher has no headless mode. With `SDL_VIDEODRIVER=dummy` it started its UI and kept running, but did not stop on SIGTERM and had to be killed. Whether CMake's launcher behaves the same was not checked.
- **Not compared:** the linked files byte for byte (CMake did not build them here), Release and `-g` builds, and Windows.

## Round 14 on claude/okaybuild-14: Release and Debug flags, the MinGW cross build, POST_BUILD (2026-11-25)
Written from the CMake language documentation (used as a specification: configure_file, add_custom_command, project, the
CMAKE_<LANG>_FLAGS_<CONFIG> and CMAKE_<KIND>_LINKER_FLAGS variables, toolchain files, WIN32/MINGW/CMAKE_CROSSCOMPILING,
config-mode find_package, FindPython3), the Ninja manual (behaviour only) and the GCC, GNU ld and windres command-line
documentation. Expected command lines in the tests were taken by running real CMake and `ninja -t commands` on the same small
projects. No CMake, Ninja, Meson or make code was read or used (rule 19a). No cryptography was added.
- **Found first: `okay-build cmake .` no longer worked on main.** `okayscript/CMakeLists.txt` (added 2026-11-24) walks a link
  closure with `continue()`, `list(POP_FRONT)` and `get_target_property(LINK_LIBRARIES / INTERFACE_LINK_LIBRARIES /
  ALIASED_TARGET)`. The reader knew none of them, so the loop never ended (stopped after minutes). Added all three, kept
  `$<LINK_ONLY:x>` as text (a link item spelled so is linked as `x`). The tree reads again in about 4 s; the generated
  `okayscript_link_closure.txt` is byte-identical to CMake's.
- **Release, RelWithDebInfo, Debug and the CI ASan options.** The build type's flags were added to the target flags and never to
  the link line, and `-DCMAKE_CXX_FLAGS...`/`-DCMAKE_EXE_LINKER_FLAGS` were ignored (the ASan job sets both). New toolchain keys
  `c_flags`, `cxx_flags` (first on every C / C++ compile), `link_lead`, `exe_link_flags`, `shared_link_flags` (before the
  objects on a link); `okay-build cmake` fills them from `CMAKE_<LANG>_FLAGS` + `_<CONFIG>` and the linker-flag variables
  (GNU defaults when not given). Source file properties now belong to the folder that set them (only that folder's targets see
  them; `set_source_files_properties` replaces), and `get_source_file_property` works. This fixed two real differences in
  the ASan configuration: `engine/` gave `Image.cpp` `-w` everywhere, and `platform/xbox_uwp` gave `ModelImport.cpp` in the
  engine library its test-only define `OKAY_PREFER_OWN_READERS_DEFAULT`.
- **Measured (Linux, g++ 13.3, against CMake's `compile_commands.json` on the same tree, default options):** Release,
  RelWithDebInfo and Debug each 1,640 of 1,640 sources identical (1,870 compile commands; `compare_cmake_commands.py` now
  compares every command of a source built by several targets, not only the first). The CI ASan configuration
  (Debug, `-g1 -gz`, sanitizers, Xbox test on): 1,637 of 1,637 identical apart from the build-folder path in
  `OKAY_TEST_TMP_DIR`. `test_math`'s link line now starts `-O3 -DNDEBUG` like CMake's.
- **MinGW cross build** (`okay-build cmake . --opt CMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.toolchain.cmake`). The reader runs
  the toolchain file first, sets `WIN32`, `MINGW`, `CMAKE_CROSSCOMPILING`, `.exe`/`.obj`, takes the compilers, `ar` and
  `windres` from it, runs `configure_file` (`@VAR@`, `${VAR}`, `@ONLY`, `#cmakedefine`), and `project(VERSION)` now sets the
  `_MAJOR/_MINOR/_PATCH` parts. okay-build compiles `.rc` files with `windres -O coff -D... -I dir file out.res`, adds
  `-mwindows` for WIN32 programs (`win32_executable = on`), CMake's import-library words and the Windows standard libraries
  (`exe_import_lib`, `std_libs`). The toolchain file's configure-time copy of `libwinpthread.a` (copy, `ar d version.o`,
  `ranlib`, all on a build-folder file) becomes one manifest action that the links wait for; `execute_process` now honours
  `OUTPUT_STRIP_TRAILING_WHITESPACE` (without it the copy was skipped and `-lwinpthread` used). Packages for a Windows target
  are looked for only under `CMAKE_PREFIX_PATH`/`CMAKE_FIND_ROOT_PATH` (their config file is run), never the host's SDL2.
  Measured with the release script's options (tests off; launcher, player, editor on; Release) against CMake's MinGW
  configure: **498 of 498 compile commands identical**; the 3 windres lines identical apart from build paths; the 3 generated
  `.rc` files, `modules_enabled.cpp`, `ui_library_data.cpp` and `okayscript_link_closure.txt` byte-identical; `okay.exe`'s
  link line has the same words, with libraries in dependency order instead of CMake's listed order (as in round 13).
  `okayscript.exe` built by okay-build and by CMake+Ninja: same size, `.text` identical, 3 bytes differ (PE time stamp and
  checksum).
- **POST_BUILD.** `add_custom_command(TARGET t POST_BUILD COMMAND ...)` becomes `post_build` lines (and `post_build_dir`) on the
  target. The build runs them after the link in the target's build folder, again whenever the program is linked again, never
  from the cache. `$<TARGET_FILE_DIR:t>` works. A step that would run `cmake` is not written (counted as not understood).
  `find_package(Python3 COMPONENTS Interpreter)` finds `python3` on PATH, so the player's `module_sizes.py` step is planned and
  the 4 Python tests are written: **1,129 of 1,129 test names equal CMake's** (was 1,125).
- **Tests:** `test_okaybuild.cpp` gains `testLoopControlAndLinkProperties`, `testConfigurationFlags`,
  `testSourcePropertiesPerFolder`, `testMingwToolchainFile` (it builds `app.exe` with a resource and checks `.rsrc`, the GUI
  subsystem and the winpthread copy without `version.o`) and `testPostBuild`. Run against the tool from main: 30 of their 30
  checks fail; with this round: all pass. Whole suite (`tools/okaybuild/build.sh`): 497 checks pass, 7 fail; the 7 are the
  known ones that need wine (5) or libsodium (2: the old native manifest links `-lsodium`), as in earlier rounds.
- **A finding outside okay-build (not changed here):** `okayscript.exe` from the MinGW build (CMake's as well as ours) imports
  `libstdc++-6.dll`, although `okayscript/CMakeLists.txt` links it `-static` to need no MinGW runtime DLLs. The toolchain
  file's `-Wl,...,-Bdynamic` comes before `-static` on the link line.
- **Not done / unverified:** nothing was run on Windows (the `.exe` files were checked with objdump only; wine here cannot start
  them); no SDL2 MinGW package is on this machine, so the MinGW launcher, editor and player were not configured by either tool
  and their link lines are not compared; the config-package path was tested with a small package we wrote, not SDL2's real
  one. CMake gives an imported target's include folders as `-isystem`, okay-build as `-I`, and okay-build adds `-std=gnu++17`
  when a project sets no standard (CMake adds none); neither matters on this tree. The player's POST_BUILD step was planned,
  not run (no full player build this round). MSVC and `.rc` with MSVC are not read. Static libraries are made with `ar rcs`
  (CMake: `ar qc` then `ranlib`; same archive). The asset pipeline design (item 4) was not started.

## Round 15 on claude/okaybuild-15: our own compilers from okay-build, skips instead of known failures, asset tool (2026-11-25)
Written from the command-line descriptions in `docs/platform/own_compiler_plan.md` and `own_msvc_plan.md` and from running the
four programs (`okay-cc --help`, `okay-ld`, `okay-cl`, `okay-link` with wrong flags to see what each takes); the include scan from
the C and C++ standards' description of `#include` (quoted names looked up from the including file's folder first). No code from
CMake, Ninja, Meson, make or any other project was read or used (rule 19a). No cryptography; no engine file was compiled that holds any.
- **Our own compilers.** New toolchain presets `toolchain okay-cc` (tools/okaycc: `okay-cc`, `okay-ld`, Linux ELF) and
  `toolchain okay-ms` (tools/okayms: `okay-cl`, `okay-link`, Windows PE, MSVC spelling), also as `--toolchain okay-cc|okay-ms`
  (no probe: the names on PATH, or the tools the manifest names). Commands okay-build writes (from `-v`):
  `okay-cc --obj OUT.o -Irepo/tools/okaycc/include -Irepo/engine/include repo/engine/src/Graphics/Font.cpp`,
  `okay-ld -o build/font font_main.cpp.o Font.cpp.o write.c.o ...` (a library's objects, not its archive),
  `okay-cl /c /O1 /I. /DBASE=3 /FoOUT.obj src/util.c`, `ar rcs build/util.lib util.c.obj`,
  `okay-link /ENTRY:start /SUBSYSTEM:CONSOLE entry.c.obj build/util.lib /OUT:build/app.exe`.
  Flag translation: GCC words are spelled the MSVC way first for okay-ms (as for `msvc`). A word the compiler has no switch for and
  that only tunes the result is left out (`-O*` and `-g` for okay-cc, `-W*`, `-w`, `-std=`, `-f*`, `-pthread`; `/nologo`, `/W*`,
  `/EH*`, `/std:`, `/MD`/`/MT`, `/Zc:`, `/Od`; `/INCREMENTAL`, `/OPT:`, `/MACHINE:` on a link). `/Zi` becomes `/Z7`, `/Ox` `/O2`.
  A word that would change what is built is an error naming the gap: a define with okay-cc ("okay-cc has no -D"), a sanitizer,
  any unknown word, a system library or `std_libs` with okay-ld, a shared library, a WIN32 program with okay-cc.
  The compilers write no dependency file, so okay-build lists the headers itself after each compile (every `#include "x"` / `<x>`
  of the source and of each header found, in the file's folder and the `-I`/`/I` folders; `#if` is not followed, so the list can
  only be too long: an extra rebuild, never a missed one). The compiler cache is off for them (it needs `-E`), and so are
  response files on Linux. okay-ld writes no execute bit: okay-build sets it. `link_archives = off` (the okay-cc default) links a
  library's objects; on (the okay-ms default) links the `.lib`.
- **Results (this machine):** a two-library program (C and C++ files, our libc from `tools/okaycc/lib` as a library target)
  builds with okay-cc and runs (`7 14`); a second build does nothing; changing `util.h` rebuilds exactly the two files that
  include it. **Engine files:** 5 programs with 7 unchanged engine files (`Graphics/Font.cpp`, `UI/FocusGraph.cpp`,
  `Texture/Mip.cpp` + `Texture.cpp`, `Input/GestureRecognizer.cpp`, `Texture/Bc.cpp`, drivers from
  `tools/okaycc/tests/progs_cpp_engine`) built by okay-build once with okay-cc and once with g++ from the same targets: all 5
  print the same. okay-ms: a `.lib` and a PE32+ x86-64 program (`app.exe`, checked by its headers); 9 unchanged engine files
  (the 7 above, `Core/BuildInfo.cpp`, `Audio/WavDecoder.cpp`, `Optimize/MipBudget.cpp`) compile to x86-64 COFF through okay-build.
- **What the compilers lack (found here, recorded, not changed; other agents own them):** okay-cc has no `-D`, no `-E`, no depfile
  and no response files; okay-ld reads no archives, takes no system libraries and leaves the program without the execute bit;
  neither tree has an archiver (okay-build makes archives with GNU `ar`, as for the gcc preset); okay-link misreads GNU `ar`'s
  long-name table (names of 16 or more characters, "long archive name is missing a terminator": it wants the PE document's
  NUL-ended names), so okay-build stops with a clear message and `link_archives = off` works around it; okay-cl rejects
  `/nologo` and has no `/showIncludes`; okay-cl at `/O2` stops on `Texture/Bc.cpp` ("not an address (in okay::tex::EncodeBc)"),
  `/O1` and no optimisation compile it; okay-ms has no command that writes an import library, so a program that calls Windows
  (`kernel32.lib`, needed by `runtime/startup.c`) was not linked through okay-build (the test program uses `/ENTRY:` and no imports).
- **The 7 known failures** (5 need Wine's `cmd.exe`, 2 need libsodium and SDL2): wine 9.0 here is installed but aborts
  (`free(): invalid pointer`; wine32 is missing), and libsodium is not installed. The tests now ask first (`wine cmd.exe /c echo`
  must print the word; `g++` must link an empty program with `-lsodium -lSDL2`) and count the checks as **skipped with the reason**,
  never as passed. The summary line is `N checks passed, F failed, S skipped`; `OKAYBUILD_NO_SKIP=1` turns every skip into a failure.
  A machine with a working wine and those libraries runs them as before.
- **Asset pipeline, first piece:** an `importer` can name its converter as a program of the same manifest, `tool = TARGET`.
  `{tool}` in `cmd` is that program's path, every step lists the program as an input (so it is built first, and a rebuilt
  converter converts every asset again), and asking for one output (`okay-build out/a.up`) builds the converter and that file only.
  A library or an unknown name is an error. Design for the next pieces: the converter is a real engine tool such as
  `tools/okaytexture` (`okay-texture compress in.png out.dds`, which exists now, so the old question "is a command-line importer
  allowed" is answered); then a `package` takes importer outputs as assets; then a converter that writes a depfile for the files it
  reads (a model and its textures). Not built: those three; okay-texture was not run through okay-build (it links the whole engine
  library, too large a build for this shared machine).
- **Tests:** `testToolchainOkayCc` (12 checks), `testOkayCcEngineFiles` (4), `testToolchainOkayMs` (13, one skipped
  here: running `app.exe` needs wine), `testImporterTool` (6). Before: 16 own-compiler checks failed ("unknown toolchain
  preset 'okay-cc'") and the run then stopped at a folder that was never made (the test now checks the folder exists) and all 6 importer checks failed ("unknown importer key 'tool'"). After: all pass.
  `tools/okaybuild/build.sh` builds the four compiler programs into `<out>/compilers` (only again when their sources change);
  `OKAYBUILD_OKAY_COMPILERS=DIR` uses others, `OKAYBUILD_OKAY_COMPILERS=none` skips those checks. One older check ("build type None adds no
  flags") looked for `-O` anywhere in the line and failed when the temp folder's path held `-O`; it now looks for ` -O`. Whole suite (`tools/okaybuild/build.sh`): **531 checks passed, 0 failed, 8 skipped**
  (was 497 passed, 7 failed; the 8 skips are the 7 old failures and running `app.exe`, all for wine or libsodium).
- **Not done / unverified:** nothing ran on Windows; no okay-ms program was run (wine here cannot start anything); okay-build's own
  Windows host was not tried with these toolchains (there it always uses a response file over 30,000 characters, which okay-cl
  does not read). The include scan does not follow `#include MACRO` or a header found only in the compiler's built-in folders.

## Round 16 on claude/okaybuild-16: tests that are CMake scripts, output rules for tests, CMake's regex dialect (2026-11-25)
Written from the CMake documentation (used as a specification: script mode `cmake -P`, `message()`, `file()`, `execute_process()`,
`cmake -E env`, `list(FILTER)`, the regular-expression syntax of `string(REGEX)`, and the test properties `PASS_REGULAR_EXPRESSION`,
`FAIL_REGULAR_EXPRESSION`, `SKIP_REGULAR_EXPRESSION` and `WORKING_DIRECTORY`). Expected outputs, exit codes and test results in the
new tests were taken by running real `cmake -P` and CTest on the same small scripts and projects on this machine. No code from CMake,
CTest, Ninja or any other project was read or used (rule 19a). No cryptography.
- **Found first.** 34 of the tree's 1,142 tests run `cmake` itself (33 `cmake -D... -P script.cmake`, 1 `cmake -E env`), so
  `okay-build ctest` needed CMake for them. 5 tests decide their result from their output (`PASS_REGULAR_EXPRESSION`, `SKIP_REGULAR_EXPRESSION`);
  okay-build dropped those properties without a word and judged by the exit code only. The reader's regular expressions were the C++
  library's, not CMake's: `.` did not match a line break, `{` was a repeat count, and the replacement text `\\` stayed two backslashes.
  The last one hid a real bug: `cmake/OkayModules.cmake` escapes a file pattern with `([][.+?^$(){}|\\])`; in the C++ dialect `[]` matches
  nothing, so the escaping silently did nothing and the module list only came out right by luck.
- **`okay-build script [-D NAME=VALUE]... -P FILE [ARG...]`** runs a CMake script with our own reader, the way `cmake -P` does:
  `message()` (STATUS on standard output as `-- text`, plain text on standard error, `CMake Error at FILE:LINE (message):` for errors;
  SEND_ERROR carries on and ends with exit 1, FATAL_ERROR stops with exit 1), `file(WRITE/APPEND/MAKE_DIRECTORY/REMOVE/TOUCH)` on the disk,
  `execute_process()` (one command, folder, input file, output and error variables or files, quiet, strip, `RESULT_VARIABLE`,
  `COMMAND_ERROR_IS_FATAL`), `include()`, `return()`, `CMAKE_ARGV<n>`. Anything a script does not understand stops it with the
  command's name (never a guess). **`okay-build tool env [--unset=NAME] NAME=VALUE... COMMAND`** is `cmake -E env`.
- **The manifest** writes a test's `cmake -D... -P` as `{okaybuild} script ...` and `cmake -E env` as `{okaybuild} tool env ...`; `ctest`
  puts its own path for `{okaybuild}`. The audit line now reads "CMake scripts run by okay-build 34, run cmake itself 0" for the tree
  (was "run cmake itself 34"). A test that reads a file the CMake code wrote at configure time (`okayscript_no_engine` reads
  `okayscript_link_closure.txt`) failed under okay-build, because only a build wrote such files and only the ones compiles need;
  `ctest` now writes the generate files a chosen test names, first.
- **Output rules:** new ctest keys `pass_regex`, `fail_regex`, `skip_regex` (CMake patterns, a list; checked when the manifest is read).
  A skip text skips; with a pass text the output decides and the exit code does not; a fail text fails; WILL_FAIL turns the result
  round. The reason is printed (`FAIL x exit 0 0.0s (required regular expression not found)`) and goes into the JUnit file. The
  `WORKING_DIRECTORY` test property is used (it was dropped); any other test property is counted as not understood.
- **CMake's regex dialect** (`cmakeRegexToStd`, used for every pattern the reader matches): `.` matches any character including a line
  break, `{ }` are plain, `\x` is the plain character x, and inside `[ ]` a backslash or `[` is plain and a `]` right after `[` is a member.
  Replacement texts: `\1`..`\9`, `\0`, `\\` is one backslash. `list(FILTER ... INCLUDE|EXCLUDE REGEX)` added.
- **Measured on the tree (Linux, g++ 13.3).** The manifest's compile commands, link lines and generated files are byte-identical to
  round 15's for default options, editor+player+launcher on, and the MinGW cross build (only the test blocks changed). Not understood: 0.
  The 32 script tests that need no engine program (19 `okayscript_cli_*`, `okayscript_no_engine`, 8 key checks: 7 `anticheat_keys_*`
  and `update_keys_ok`, 4 wiring checks): **32 of 32 PASS with okay-build** (it built `okayscript_cli` in 10 steps,
  38 s at `-j1`) and 32 of 32 pass with CMake+CTest on the same tree; the same 32 names; `okayscript_link_closure.txt` byte-identical.
  The same scripts run directly with `okay-build script` and with `cmake -P` give the same exit codes (11 of 11 compared); standard output
  and error are the same for the simple ones, but CMake wraps long error messages at about 75 characters and adds a "Call Stack"
  for an error inside a function; okay-build prints the message on one line and no call stack.
- **Tests:** `testCtestOutputRules` (8 checks) and `testCmakeScriptMode` (11 checks). On the tool from main, 18 of the first 18
  failed (the 19th, the configure-time file check, was added later and not run against main). Whole suite
  (`tools/okaybuild/build.sh`): **550 checks passed, 0 failed, 8 skipped** (was 531 passed, 0 failed, 8 skipped; the same 8 skips, all
  for wine or libsodium). The MinGW build of okay-build itself (in `testWindowsHost`) still compiles.
- **Not done / unverified:** `okay-build script` and `tool env` on Windows (script mode says "not done on Windows yet"; `tool env` is
  written for Windows with `_spawnvp` but not built or run there). `execute_process` with several piped COMMANDs, `TIMEOUT`, `ENCODING`
  and `ECHO_*`, and `execute_process(${CMAKE_COMMAND} ...)` inside a script stop the script as not understood. `RESULT_VARIABLE` of a
  program that cannot be started is 127 (CMake gives an error text). A timed-out test is still turned round by WILL_FAIL (CTest may
  not; not checked). `okayscript_bench` (needs `bench_okayscript`, which links the whole engine) and `walk_vs_run_old` (engine) were
  not run here. Of the 5 tests with an output rule, the 3 `platform_default_env_*` (pass text, `test_platform`, 9 steps) PASS with
  okay-build and with CTest; `playtest_runner_list` and `okayscript_bench` were not run (both link the whole engine; too large a build
  for this shared machine this round).

## Round 17 on claude/okaybuild-17: piped execute_process, CTest's crash and time-out rules, script mode on Windows, a larger slice against Ninja (2026-11-25)
Written from the CMake documentation of `execute_process()` (used as a specification), the POSIX descriptions of `fork`, `execvp`,
`pipe`, `dup2`, `poll` and `waitpid`, and Microsoft's documentation of `CreateProcessW`, `CreatePipe`, `SetHandleInformation`,
`STARTF_USESTDHANDLES` and `FormatMessage`. Every expected text and result was taken by running real `cmake -P` and CTest 3.28 on small
scripts and projects on this machine. No code from CMake, CTest, Ninja or any other project was read or used (rule 19a). No cryptography.
- **`execute_process` in a script, now complete for what the CMake documentation lists.** Several `COMMAND`s are piped (each one's
  output is the next one's input; standard error of every command goes to the error text). `RESULTS_VARIABLE` lists every command's
  result. `TIMEOUT` ends the whole pipe ("Process terminated due to timeout"; 0 or less is no limit; a word that is not a number stops
  the script with CMake's error). `COMMAND_ECHO STDOUT|STDERR|NONE` and the variable `CMAKE_EXECUTE_PROCESS_COMMAND_ECHO` print each command
  in single quotes first. `ECHO_OUTPUT_VARIABLE` / `ECHO_ERROR_VARIABLE` show the output and keep it. Output that is not kept now goes
  through as it arrives (it was printed at the end). `ENCODING` is taken and changes nothing (CMake only converts on Windows).
  `OUTPUT_FILE` and `ERROR_FILE` naming the same file get both texts.
- **A program that cannot start** now gives the system's reason for the whole run ("No such file or directory"), as CMake does, and
  is told apart from a program that exits 127 (the child reports a failed `execvp` through a close-on-exec pipe). **A signal** gives
  CMake's words ("Segmentation fault", "Subprocess killed", "Subprocess terminated", `SIGHUP`..., "Signal N"; the table was taken by
  sending every signal under `cmake -P`). **`COMMAND_ERROR_IS_FATAL ANY|LAST`** with several commands gives CMake's messages (ANY lists the
  failed command numbers; LAST, a start failure, a time-out and a signal each have their own text).
- **CTest's rules for a test that does not end normally** (checked with CTest, then matched): a test that timed out, was ended by a
  signal, or could not start **fails whatever WILL_FAIL, PASS_REGULAR_EXPRESSION or SKIP_REGULAR_EXPRESSION say**. okay-build turned all
  three round with WILL_FAIL before (a timed-out `WILL_FAIL` test passed). A test that exits 124 or 127 is an ordinary exit code (okay-build
  used to read 124 as "timed out"). The reason is printed (`FAIL x exit 128 0.0s (crashed: Segmentation fault)`, `(timeout)`,
  `(not run: cannot start (No such file or directory))`) and goes into the JUnit file. CTest calls the last one "Not Run" and counts it
  among the failures; okay-build counts it as failed too.
- **`okay-build script` on Windows.** Script mode no longer says "not done on Windows yet": `execute_process` runs through our own
  `CreateProcessW` pipe runner. Every pipe handle is made private; just before each `CreateProcessW` the three handles that child gets are
  made inheritable, and private again afterwards, so no child holds another pipe's write end. Exit codes are numbers (CMake's words for
  Windows exceptions are not known here), and a start failure gives `FormatMessage`'s text.
- **Found and fixed while building the larger slice: a missing source anywhere stopped every build.** The real tree's
  `launcher_imgui` needs Dear ImGui from a fetch that was not run, so `okay-build ... test_md2_reader` failed with "source
  '_deps/imgui-src/imgui.cpp' does not exist", although that program does not need it. Ninja only complains about files a wanted
  step uses. okay-build now checks a missing source after it has picked the wanted steps: a target nobody asked for may lack one;
  a wanted target that needs it still gets the same error.
- **Larger slice of the real tree, against CMake+Ninja+CTest (Linux, g++ 13.3, default options, `-j1`).** The slice: every program
  that does not link the engine library, built from `okay-build cmake .`'s manifest. Left out: anything whose name or sources point
  at cryptography or hashing (8 programs; rule 18 caution) and `test_okayui_host_layering` (it compiles the fetched Dear ImGui).
  That is **136 programs, 419 steps** (Ninja: the same 419 for those programs). Cold build time is not a fair comparison here: the
  machine was shared with other heavy jobs (Ninja 1,408 s for 425 steps, okay-build 949 s for 419). **Tests: the 159 tests that use
  only these programs: CTest 157 passed and 2 skipped (exit 77), okay-build ctest the same 157 passed and the same 2 skipped**, test
  by test the same result.
- **Incremental rebuild correctness, measured.** After each change both tools rebuilt the slice; the objects whose files changed were
  compared by target and file name. Results (objects rebuilt, Ninja / okay-build, same set?): no change 0 / 0, yes;
  a test's own `.cpp` 1 / 1, yes; `tests/sib_fixtures.hpp` 1 / 1, yes; `shared/ProjectDelete.hpp` 2 / 2, yes;
  `okayscript/.../Parser.hpp` 5 / 5, yes; `editor/EditorLayoutMath.hpp` 8 / 8, yes; `engine/.../Platform.hpp` 15 / 15, yes;
  `engine/include/okay/Math/Vec3.hpp` 130 / 130, yes (792 s / 773 s). **Every content change rebuilt exactly the same objects as Ninja.**
  One planned difference: touching a header without changing it (new time, same bytes) makes Ninja rebuild 1 object and okay-build
  0, because okay-build compares the file's contents when the time changed. The script is not in the repository (it edited real
  headers and was undone); the method is: append a comment line, build with both, compare object times.
- **Tests:** `testExecutePipelines` (9 checks; the last one runs real `cmake -P` too when it is installed and compares the bytes of
  8 scripts, else it is a skip), `testCtestEndStates` (5), 3 new checks in `testMissingHeader` (missing source only when wanted) and
  1 in `testWindowsHost` (the Windows program has script mode). On the round-16 tool: 15 of the 15 new Linux checks that test new
  behaviour failed (the 2 "still an error" checks passed, as they should); the Windows check fails on round 16's MinGW program (it
  holds "script: not done on Windows yet"). After: all pass. Whole suite (`tools/okaybuild/build.sh`): **568 checks passed, 0 failed,
  8 skipped** (was 550 passed, 0 failed, 8 skipped; the same 8 skips, all for wine or libsodium).
- **Not done / unverified:** nothing ran on Windows (wine here cannot start programs), so the `CreateProcessW` pipe runner is only
  compiled with MinGW, never run; CMake's words for Windows crash codes are not known, so okay-build gives numbers there.
  `ENCODING` changes nothing. `execute_process(${CMAKE_COMMAND} ...)` inside a script still stops the script as not understood.
  `okay-build ctest` itself is still not done on Windows. When a time-out kills a pipe, only the commands we started are killed, not
  programs they started. The cold-build times above were taken on a busy machine and say nothing about speed. The engine library and
  the programs that link it (about 950) were not built this round.

## Round 18 on claude/okaybuild-18: the engine library against Ninja, compile lines in CMake's order, scripts that run CMake (2026-11-25)
Written from the CMake documentation (used as a specification: `INCLUDE_DIRECTORIES`, `SYSTEM`, imported targets' include folders,
`DEFINE_SYMBOL`, `POSITION_INDEPENDENT_CODE`, script mode and `CMAKE_ARGV<n>`) and the POSIX descriptions of `setpgid` and `kill`. Every
expected line was taken by running real CMake 3.28 with Ninja, and `cmake -P`, on small projects on this machine. No code from CMake,
Ninja or any other project was read or used (rule 19a). No cryptography was written or changed. `okay_crypto` was compiled, because
the engine library needs it; no crypto or hash test was chosen.
- **Compile lines in CMake's order.** Round 17's lines had the same words as CMake's, but in another order and with `-I` where CMake
  writes `-isystem`. Now `okay-build cmake` writes `compile_order = cmake` in the toolchain block, and a GCC-style compile is laid out as
  CMake's Ninja files do it: the definitions sorted without repeats (the account definitions among them), then the source's own
  definitions sorted, then the source's include folders, the target's `-I` folders, its `-isystem` folders, then the flags. A new target
  key `system_include` holds the system folders: `SYSTEM` in `target_include_directories`, `include_directories(SYSTEM ...)`, and the
  folders of an IMPORTED target (here `SDL2::SDL2`). A folder that is a system folder anywhere is one, and system folders come after
  the others. The target's own folders and options keep call order (PRIVATE and PUBLIC mixed). Folder names keep `.` and `..` as CMake
  does (`okayui/../shared` and `shared` are two `-I` words in both tools). A shared library gets `-D<target>_EXPORTS` and `-fPIC` right
  after the language standard. Hand-written manifests keep okay-build's own order (`compile_order = okay`, the default); the MSVC and
  our-compiler presets do not use the CMake order.
- **`okay-build compdb TARGET...`** lists only the compiles a build of those targets runs (it listed everything, and stopped on the
  fetched Dear ImGui source that is missing here).
- **`tools/okaybuild/examples/compare_cmake_commands.py --exact`** compares each object's command word for word, paired by target and
  source. It leaves out only the compiler name, the output, the dependency-file options, `-c` and the source, and okay-build's
  `-ffile-prefix-map`. Account definitions are compared by name and place, not value. `--map` spells CMake's build folder as okay-build's.
- **Measured on the tree (Linux, g++ 13.3).** Default options (Release): **1,826 of 1,826 compile commands identical word for word**
  (every target except the 37 that need the fetched Dear ImGui; CMake has 1,928). On round 17's tool: 0 of 486 for the engine libraries.
  The engine library and what it links (`okay_engine` 458 objects, `okay_platform` 6, `okay_crypto` 9, `okay_physcore` 6,
  `okayscript_lang` 7): 486 of 486 identical. The same with build type None and `-O0` (the build below): 506 of 506 for the libraries and
  the 20 test programs, and again 1,826 of 1,826 for the tree.
- **Built at `-j1`, build type None, `-O0`** (to fit the machine; the flags are compared above for Release too). Both tools ran 531 steps:
  Ninja 2,868 s, okay-build 2,960 s (a shared, busy machine: not a speed comparison). **Archive members: the same names in the same order
  in all 5 libraries** (`ar t`). **Objects: all 484 library objects byte-identical.** The 20 test objects differ only in the source path
  that `__FILE__` puts in them (`/okay-src/...` from okay-build's path map, the real path from CMake). A no-op build with the final tool
  of this round ran 0 of 531 steps, so its command lines are the ones measured.
- **20 test programs that link the engine** (audio_formats, component_order, data_load_checks, frame_overlay, humanoid_bones,
  lua_script, module_vs_weapons, navmesh_carving, net_backend, net_resume_resend, profiler_jobs, scheduler_scale, script_debug, survival,
  text, tilemap_collision, ui_text_example, user_reports, voxel_more, wav_playback): **CTest 20 passed, okay-build ctest 20 passed**, test
  by test the same.
- **Round 17's rebuild check is in the repository:** `tools/okaybuild/examples/compare_rebuilds.py` (rewritten). It builds both trees,
  then per change (`noop`, `edit:PATH`, `touch:PATH`) builds both again and compares the objects each rebuilt, by target and source. An edit
  is undone afterwards (the bytes come back with a new time) and the undo is compared too. A touch that only Ninja rebuilds is reported as
  the planned difference. Found while writing it: putting a touched file's bytes back made Ninja rebuild twice, so a touch is not undone.
- **Scripts that run CMake.** In `okay-build script`, `${CMAKE_COMMAND} [-D N=V]... -P FILE` runs `okay-build script`, and
  `${CMAKE_COMMAND} -E env ...` runs `okay-build tool env`; `CMAKE_COMMAND` is okay-build's own path, as CMake gives its own. Any other
  `cmake` command still stops the script as not understood. Output, errors and results are byte for byte `cmake -P`'s on the test
  script. **`CMAKE_ARGV1`.. were off by one** (okay-build counted its word `script`); they are now the words after the program, as in CMake.
- **A TIMEOUT now ends the programs a command started.** With a TIMEOUT, the commands of one `execute_process` get a process group of
  their own (as okay-build's test runner already does), and a time-out kills the group. Checked: `sh -c "sleep 30 & ...; wait"` with
  TIMEOUT 0.5 leaves the sleep dead under CMake and now under okay-build; round 17 left it running. Without a TIMEOUT nothing changes, so
  a command can still read the terminal.
- **Tests:** `testCmakeCompileOrder` (8 checks), `testCompareRebuildsScript` (5), `testScriptRunsItself` (4). On round 17's tool, 8 of the
  12 checks of the first and third failed (one only because the "not understood" message now names `cmake -E`); the rebuild script did not
  exist in the repository. After: all pass. Whole suite (`tools/okaybuild/build.sh`): **585 checks passed, 0 failed, 8 skipped** (was 568
  passed, 0 failed, 8 skipped; the same 8 skips, all for wine or libsodium).
- **Not done / unverified:** nothing ran on Windows. The rebuild script was run on a small project and in the suite, not again on the
  real tree this round (the disk fell below 5 GB after the two builds, so the trees were deleted). The build used `-O0` and build type
  None, not the default Release. MSVC `/external:I` is not used for system folders (plain `/I`). The 37 targets that need the fetched
  Dear ImGui were not compared. The engine programs other than these 20 (about 930) were not built.

## Round 19 on claude/okaybuild-19: ctest on Windows, MSVC external folders, the MinGW compile lines against CMake (2026-11-25)
Written from Microsoft's documentation (Job Objects: `CreateJobObjectW`, `AssignProcessToJobObject`, `TerminateJobObject`; `CreateProcessW`
with `CREATE_SUSPENDED` and `CREATE_UNICODE_ENVIRONMENT`; environment blocks; the exception codes of `GetExceptionCode`; the cl options
`/external:I` and `/external:W0`) and the CMake documentation (used as a specification). Expected lines were taken by running real CMake 3.28
with Ninja on small projects and on the tree. No code from CMake, CTest, Ninja or any other project was read or used (rule 19a). No
cryptography was written or changed, and no crypto or hash test was run.
- **`okay-build ctest` on Windows.** It said "not done on Windows yet". Now one thread starts the tests with `CreateProcessW` and waits on
  their handles (no `<thread>` or `<mutex>`, rule 21a). Each test runs in its own Job Object: the process is started suspended, put in the
  job, then resumed, so every program it starts is in the job too. A time-out ends the whole job (`TerminateJobObject`), as a process
  group does on Linux. The test gets its folder and its environment (ours with the test's `NAME=VALUE` words over it; names compared
  without case; the block sorted by name, as Microsoft asks). An exit code that is a Windows exception (0xC0000000 and up) counts as a
  crash: `FAIL x ... (crashed: Exception 0xC0000005 (access violation))`; like a crash on Linux it fails whatever WILL_FAIL says. A test
  that cannot start is "not run" with `FormatMessage`'s words. Programs a test leaves running when it ends are not killed (the same as on
  Linux). The choice of the next test (DEPENDS, serial tests last) is now one piece of code that the Linux threads and the Windows loop share.
- **MSVC system folders.** A target's `system_include` folders are now `/external:I DIR` after one `/external:W0` (no warnings from
  those headers), after the plain `/I` folders. A header there is still a dependency (`/showIncludes` lists it). These options are not
  experimental from cl 19.29 (Visual Studio 2019 16.10); `external_includes = off` in the toolchain block gives plain `/I` for an older
  cl. Our own okay-cl keeps plain `/I`.
- **The MinGW cross build against CMake.** Configured CMake with `cmake/mingw-w64-x86_64.toolchain.cmake` and the release script's
  options (Release, tests off; launcher, player, editor and Xbox on) into a temp folder (configure and compile database only), and
  `okay-build cmake` with the same options. Found: okay-build's `compile_commands.json` left out the 3 windres compiles that CMake lists,
  and the windres lines had the definitions in another order (CMake sorts them, as on a compile line). Now with `compile_order = cmake`
  the windres line has the same layout as a compile (sorted definitions, the source's own sorted, then the source's, the target's and the
  system folders, all as `-I DIR`), compdb lists resource compiles, and every compdb entry has `"output"` as CMake writes it.
  `compare_cmake_commands.py --exact` now also leaves out a windres line's source and `.res`. **Measured: 510 of 510 commands identical
  word for word** (507 compiles and 3 windres lines; before this round 507 of 507 compiles, and the 3 windres lines missing). No SDL2
  MinGW package is here, so the launcher, editor and player are not in either tool's list.
- **Rebuild check on a small real slice** (`compare_rebuilds.py`, Linux, g++ 13.3, default options, `-j1`). Targets: `okayscript_cli`,
  `test_okayscript_lang_lexer`, `test_okayscript_lang_parser`, `okay_physcore`, `okay_platform`, `test_md2_reader` (31 Ninja steps; none needs
  the engine library). First builds: Ninja 80 s, okay-build 84 s (a shared machine). Objects rebuilt, Ninja / okay-build, same set?: no change
  0 / 0, yes; `okayscript/.../Parser.hpp` 3 / 3, yes (undo 3 / 3); `Lexer.hpp` 4 / 4, yes (undo 4 / 4); `Physics/Core/Shape.hpp` 5 / 5, yes
  (undo 5 / 5); `Platform/Platform.hpp` 6 / 6, yes (undo 6 / 6); `Render/Md2Reader.cpp` 1 / 1, yes (undo 1 / 1); `Core/Paths.hpp` 0 / 0, yes
  (nothing in the slice includes it). Touching `Ast.hpp` without changing it: Ninja 8, okay-build 0 (the planned difference). **Every
  content change rebuilt the same objects as Ninja.** The edited files have their bytes back; the build trees were deleted.
- **Tests:** `testMsvcExternalIncludes` (7 checks), 3 new checks in `testWindowsHost` (no "not done" text; the Job Object functions are
  imported; the exception names are in the program) and 2 in `testMingwToolchainFile` (compdb lists windres with `output`; the windres line
  in CMake's order, taken from real CMake). On round 18's tool 9 of the 12 fail (the 3 that pass check things that already worked: the
  build exits 0, a header in a system folder is a dependency, okay-cl keeps `/I`). After: all pass. Whole suite
  (`tools/okaybuild/build.sh`): **597 checks passed, 0 failed, 8 skipped** (was 585 passed, 0 failed, 8 skipped; the same 8 skips, all
  for wine or libsodium).
- **Not done / unverified:** nothing ran on Windows. The Windows ctest is only compiled with MinGW (`-Wall -Wextra`, no new warnings);
  wine here crashes before it starts any program, so the Job Objects, the environment block and the exception names were never run.
  CTest's own words for Windows exceptions were not checked (no Windows CTest here); okay-build gives the code and Microsoft's name. On a
  Windows older than 8, where a process already in a job cannot join a second one, a test runs without its job (a time-out then ends only
  the test itself). `/external:I` was checked with a fake cl that records its words, not with a real cl. MSVC manifests from `okay-build
  cmake` are still not made (it reads GCC-style toolchain files only). The MinGW launcher, editor and player were not compared (no SDL2
  MinGW package here).

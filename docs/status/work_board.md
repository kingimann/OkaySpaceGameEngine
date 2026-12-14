# Work board

> **What this is:** a hand-written snapshot of what the Claude sessions are doing, the open PRs, the releases and what waits on the owner.
>
> **Status:** Internal record (audit, plan or status): read it as a dated record, newest facts in the code.
>
> **Last checked:** 2026-11-29 (open PRs and releases from GitHub's REST API and `git log origin/main`, branches from `git ls-remote`).

**Live version:** `WORK_BOARD.md` on the `work-board` branch, rewritten every 10 minutes from GitHub (open PRs and CI
state, branches, the #422 thread) by `scripts/work_board.py` and `.github/workflows/work-board.yml`. This page is the
hand-written part. Snapshot time: **2026-11-29**. The pull request list is the source of truth.

The rules are in `CLAUDE.md`; this page does not repeat them.

## Who is working on what

- **Coordinator** (`claude/*`): unfinished features, the Xbox UWP port, our own replacements for third-party code, reviews,
  CI and test builds. Today it is bringing the internal docs up to date with the code (branch `claude/dreamy-newton-5vql42`).
- **Claude 2** (`claude2/*`, and the `claude/*` branches it took over): out 2026-11-27, back on 2026-11-29. Its claims on #422:
  `claude/component-names-1`, `claude/dock-tabs-2`, `claude/okayms-com`, `claude/project-versions-1`,
  `claude2/fix-windows-scenemanager`, `claude2/okayui-editor-scale-audit`, and the TicketClient `<thread>` bug (rule 21a).
  The four `claude/*` branches are on the remote; the two `claude2/*` ones were not pushed yet when this was written.
- **Claude 3**: out since 2026-11-27; its lane is run by the coordinator.
- **Grok**: reads code and reports bugs on #888 only (rules 24 and 24d).

## Open pull requests

| PR | What | Next |
|---|---|---|
| #1369 | OkayAntiCheat round 2: one home (`engine/AntiCheat`), the `okay_anticheat` library and a layering test | Has merge conflicts with main (GitHub: "dirty"); merge main in, precheck, push |

#1420 (OkayUI round 9: editor and launcher text at 150 percent, program icons, Visual Script Blocks tab, plain system names)
is merged (commit `301005ea`).

## Releases out

Only the owner starts a release (rule 11); everything else goes out as a test build (`dev-build.yml`).

| Version | What (`dist/CHANGELOG.txt` title) | State |
|---|---|---|
| 2.903.7 | Downloads, our own editor windows and more model readers | Released 2026-11-24 |
| 2.903.8 | The okay command line, OkayScript on its own, and our own FBX and WAV | Released 2026-11-24 |
| 2.903.9 | Easy multiplayer and much faster OkayScript | Changelog block only: no GitHub release or tag `v2.903.9` |
| 2.904.0 | The editor works again, and faster | Released 2026-11-26 (the latest release) |
| 2.904.1 | A web browser, JavaScript, a new graphics layer and better editors | The version in `CMakeLists.txt` and the top changelog block; not released (owner, 2026-11-26: "no more releases only test builds") |

The "Checked" items of rule 13 (Supabase publish, "make latest", checksums in `versions.json`) were not re-checked for this page.

## Owner decisions (kept as a list; superseded ones are marked)

- Visual Script is the main way to script and must be easy for beginners; text scripting is for people who already
  know it (2026-11-19). Still current (rule 24c).
- (2026-11-20) OkayScript to be replaced by C# and Lua. **Superseded 2026-11-24** (rule 24c): OkayScript stays as our own
  language and is being made standalone (`okayscript/`); C# and Lua are alternatives next to it.
- C# runs on the Microsoft .NET runtime loaded at run time (rule 24c), opt-in and off by default. On 2026-11-29 the hosted
  C# runtime is not on main (no hostfxr code; branch `claude/csharp-2` exists); C#-style scripts run on OkayScript
  (`tests/test_okayscript_csharp.cpp`). Lua is written by us from the manual (`engine/src/Lua/`).
- Release often, one small release at a time. **Superseded 2026-11-25 and 2026-11-26** (rule 11): test builds all the time;
  a release is one big update and only when the owner says "release".
- Nothing replacing third-party code is the default until the owner approves it. **Superseded 2026-11-22 and 2026-11-23**
  (rule 17): our own parts are on by default and replace the library in the same change. Cryptography stays the exception
  (rule 18: libsodium stays).
- A PR merges only when every CI job is green. **Changed 2026-11-23** (rule 6): the checks run before the push
  (`scripts/precheck.sh`); on a PR GitHub runs branch-lint, the PR-body check and the Windows cross-compile.

## Our own replacements: how far

Only libsodium is left of the third-party libraries (rule 18 keeps it). SDL2 and Dear ImGui (2026-11-27), Assimp
(2026-11-24), ufbx (2026-11-23) and curl (2026-11-25) are gone. The build tool `okay-build` and the compilers `okay-cc` and
`okay-ms` stay out of CMake, CI and releases (rule 24a). Per-library detail: `docs/status/own_code_roadmap.md`.

## Waiting on the owner

- Saying "release" for 2.904.1 (or later); until then only test builds go out.
- Windows runs of what was only cross-compiled: the Win32 platform backend, the editor and launcher on OkayUI, the OkayUI
  round 9 scale changes.
- A Windows machine with the .NET SDK to try hosted C# once it is on main.

## Lessons kept

- A file name Windows cannot check out breaks the Windows checkout (the `winpaths` check named here before was not found in `scripts/` or `.github/` on 2026-11-29: unverified that a check still exists).
- `far` and `near` are Windows macros: never use them as variable names in code the MinGW build compiles.
- Test programs built from one source file must not share a temp folder: CTest runs them side by side.
- New component types must be added to the list in `tests/test_save_coverage.cpp`.
- Do not commit files the editor writes while running (`imgui.ini`, `okay_settings.txt`, `okay_recovery/`).

## Machine limits

Disk is tight (rule 20: stop at 5 GB free, `ninja -j2`, only the targets you need). The machine is shared by many agents,
so agents compile only what they touch; the full suite runs on GitHub on every push to main and nightly.

## Windows tests

`.github/workflows/windows-tests.yml` builds the whole unit-test suite with the release compiler (MinGW, cross-compiled on
Ubuntu) and runs it on a real Windows runner (`scripts/run_windows_tests.py`). It runs on pushes to main, nightly at 03:17 UTC
and by hand (input `ref`). It never runs on pull requests, so it blocks no merge or release; the owner decides later whether
to make it required. Results: the run's summary page and the `windows-tests-log` artifact. The test job checks out the
exact commit the executables were built from (`wt/source-sha.txt` in the bundle), not the branch: on 2026-12-07 a run built
11d9da58a but tested against newer main's examples and docs, and four visual-script tests failed for that reason alone.

History: PR #1074 (`claude/windows-tests-fix-1`, merged), the last 7 failures of the run on 2026-11-22, fixed 2026-11-23 (later Windows fixes: #1391):
engine bugs: prefabs were saved with CRLF (`SaveObjectToFile` in text mode); scenes and prefabs under a non-ASCII folder could not be
opened or saved (narrow paths read as ANSI; `SceneSerializer` now opens UTF-8 paths as wide paths); `copy_file` with
`overwrite_existing` fails over an existing file with MinGW (new `okay/Core/FileCopy.hpp` `CopyFileOver`, used by the project restore,
the scene `.bak` and the save thumbnail); the asset scan asked Windows four times per file (now one `GetFileAttributesExW`).
Test bugs: `okayui_calls` read a pointer after the call that frees it; `decimal_to_double` trusted the Windows `strtod`, which is one
step off on some 16-digit inputs (an exact big-integer referee now decides); `obj_texture_roots` wrote the model folder with '/'
where the readers give '\'. `ui_render_bench` and `project_panel_db` are now RUN_SERIAL, and `run_windows_tests.py` runs RUN_SERIAL
tests alone after the others, as ctest does. Still open then: about 20 other `overwrite_existing` copies. On 2026-11-29 `git grep` finds 40 uses of `CopyFileOver` and 14
lines that still name `overwrite_existing` in `editor/`, `launcher/`, `shared/` and `engine/src/` (not checked one by one).

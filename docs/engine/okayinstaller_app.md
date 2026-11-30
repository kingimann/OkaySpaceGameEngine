# OkayInstaller, the program (stage 3)

> **What this is:** how `OkayInstaller.exe` works: its pages, its command line and exit codes, its offline and online
> payloads, how it is built next to the NSIS Setup, how it was tested, and what is not done. Internal record (rule 5).
> The plan and stages 1 and 2 are in [okayinstaller_plan.md](okayinstaller_plan.md).
>
> **Status:** built and tested on Linux; its command line built with MinGW and run under Wine; its window drawn headless
> only. **Never run on a real Windows PC (unverified).** **Not the published Setup:** the NSIS Setup stays the one
> `release.yml` publishes until the owner approves the switch (plan section 7).
>
> **Last checked:** 2026-11-30, branch `claude2/okayinstaller-3`.

## 1. What it is

One program, `installer/app/`, over the installation core (`installer/core`) and the Windows backend (`installer/windows`):

| Part | Files | Written from |
|---|---|---|
| Command line and exit codes | `include/okayinstall/app/Args.hpp`, `src/Args.cpp` | our design |
| Payload container (OKPK) | `Container.hpp`, `src/Container.cpp`; `scripts/okayinstaller_pack.py` | our design; RFC 1951 (DEFLATE) through the engine's own decoder `okay/Core/Inflate.hpp`; Python's zlib only in the build tool |
| Where the files come from | `Source.hpp`, `src/Source.cpp` | our design; RFC 3986 (percent-encoding); the core's download queue and the stage 2 WinHTTP transfer |
| One job (install, modify, repair, verify, update, uninstall, recover) | `Session.hpp`, `src/Session.cpp` | our design on the core |
| The pages as plain state | `Model.hpp`, `src/Model.cpp` | our design |
| The window | `ui/InstallerUI.hpp`, `ui/InstallerUI.cpp`, `main.cpp` | OkayUI's layout calls; the frame loop of the browser and Script Editor programs (`shared/OkayUIFrameLoop.hpp`); the launcher's design (`OkayUI::design`, `shared/OkayUIAppKit.hpp`); our folder browser (`shared/FileDialog*`) |
| The program glue (platform, Windows steps, elevation, `--quiet`) | `Program.hpp`, `src/Program.cpp` | Microsoft: GetModuleFileNameW, AttachConsole, GetStdHandle; the stage 2 backend for the rest |

No code was copied, ported or closely followed from NSIS, Inno Setup, WiX, Squirrel or any other installer. No library
was added. The program runs as the person who started it (`cmake/okayspace.exe.manifest`, `asInvoker`), which also keeps
Windows' "installer detection" from asking for administrator rights because the name contains "Install".

## 2. The pages

| Page | When | What it does |
|---|---|---|
| Recovery | at start, when a change was interrupted (a crash, a power cut, the window closed) | Finish it, or Undo it (everything as it was before). Undo is always possible; Finish needs the files the change had fetched |
| Welcome (simple) | nothing of this product installed | the product and version, the folder (for you only, no administrator rights), the space needed, Install, "Read the licence", "Options" |
| Options (advanced) | the Options link | folder (typed, Browse..., Default), for you or for everyone, side by side, optional components with sizes, Start menu and desktop shortcuts, channel, licence, and the command line that does the same with no window |
| Licence | from Welcome or Options | LICENCE.txt from the payload, or a short built-in text; "I accept" |
| Maintenance | the product is installed | each install (version, for you / everyone, state, folder); Modify, Repair, Verify files, Update to this installer's version (only offered, never done by itself), Uninstall, Install this version side by side |
| Modify | Maintenance > Modify, or `--modify --dir X` (Apps & features "Change") | the components of that install; needs the installer of the same version |
| Uninstall | Maintenance > Uninstall, or `--uninstall --dir X` | says what is kept: projects, settings, saves, anything the person made |
| Progress | a job runs (on a worker thread) | bar, what it is doing, the file, bytes; Pause / Resume; Cancel (puts everything back) |
| Done / Error | after a job | the result in one sentence, missing or changed files, what was kept, where the log is |

## 3. The command line

`OkayInstaller [action] [options]`. Without `--quiet` the window opens on the page the action names. With `--quiet`
nothing is shown and the exit code says what happened. Every option is taken once; anything unknown is an error.

| Action | Does |
|---|---|
| `--install` | install (default folder unless `--dir`); needs `--accept-licence` with `--quiet` |
| `--modify` | add or remove optional components (`--components`) |
| `--repair` | put back every installed file that is missing or changed (needs that version's files) |
| `--verify` | only check (the launcher's "Verify files" on the core); exit 12 when files are missing or changed |
| `--update` | move the install in `--dir` to this installer's version |
| `--uninstall` | remove the install's files; the person's files are kept and listed |
| `--recover finish\|undo` | finish or undo every interrupted change |
| `--list` | list the installs |

Options: `--dir <folder>` (also `--root`, which the Apps & features entry uses), `--scope user|machine` (also `system`),
`--components a,b` (`none` = only the required ones), `--channel stable|beta|experimental` (also `lts`, `latest`, `dev`),
`--quiet`, `--log <file>`, `--accept-licence` (also `--accept-license`), `--payload <file|folder>`, `--source-url <url>`,
`--manifest-sha256 <hex>`, `--side-by-side`, `--no-start-menu`, `--desktop-shortcut`, `--help`, `--version`.

### Exit codes

| Code | Meaning |
|---|---|
| 0 | done (also "nothing to do", and `--verify` with every file right) |
| 1 | an unexpected error |
| 2 | the command line is wrong |
| 3 | `--quiet --install` without `--accept-licence` |
| 4 | no files to install from, or the payload / manifest / a file was refused |
| 5 | the folder cannot be used, or nothing is installed there |
| 6 | the checks before installing failed (space, system) |
| 7 | a step failed; everything was put back |
| 8 | a step failed and putting things back failed too; the next run recovers it |
| 9 | another installer is working on this install |
| 10 | cancelled; everything was put back |
| 11 | administrator rights were needed and not given |
| 12 | `--verify`: files are missing or changed (nothing was changed) |

## 4. Where the files come from

In this order: `--payload` (a container file, or a folder with `install-manifest.json` and the files at their install
paths, so a release folder works as it is); `--source-url` (online); a container appended to the program itself (an
offline installer); `payload/` or `payload.okpk` next to the program. With none, Verify, Uninstall, Recover (undo) and
List still work.

**Online:** `<url>/install-manifest.json`, then each file from `<url>/<install path>`, downloaded with the core's resumable
queue (a pause keeps the part file; Resume continues it with a Range request) and checked by its SHA-256. `{channel}` in
the address becomes the release server's folder. https only, except plain http to this computer for tests. The manifest
can be pinned with `--manifest-sha256`; without a pin it is trusted as fetched over https (see section 8).

**Channels** (decision, safe default): stable reads `latest`, stable with `lts` reads `lts`, experimental reads `dev`
(test builds). There is no beta channel on the release server yet, so beta reads `latest` and the page says so. An offline
installer carries one channel; the choice only changes online installs, and the page says that too.

## 5. The payload container (OKPK 1)

```
[anything before it, e.g. OkayInstaller.exe]
"OKPKDATA"                      8 bytes, the start (offset S)
entry bytes, back to back       stored, or raw DEFLATE (RFC 1951)
index                           UTF-8 JSON: {"format":"okpk","version":1,"entries":[{"name","offset","size","rawSize","method","sha256"}]}
trailer, 64 bytes               "OKPKEND1", u64 length L (S = file size - L), u64 index offset, u64 index size (from S), SHA-256 of the index
```

Entries are named by install path; `install-manifest.json` and an optional `LICENCE.txt` are entries too. The reader
(`Container.cpp`) refuses: no or a wrong trailer, a length past the file's start, an index outside the data, an index
whose SHA-256 differs, another format or version, unsafe or duplicate names (without case), entries outside the data or
overlapping, stored entries whose sizes differ, unknown methods, and any entry whose bytes do not give `rawSize` bytes with
its SHA-256. Stored entries are copied in 1 MiB pieces; a deflated entry is inflated in memory (at most 512 MB). The
manifest's SHA-256 for every file is checked again by the core before anything is moved into place.

Not zip: the repository's own zip reader (`engine/src/Render/ZipLite.hpp`) reads a whole archive into memory and has no
ZIP64, which does not fit a release of several hundred MB.

`scripts/okayinstaller_pack.py` writes it: `manifest` (the schema 2 manifest of a release folder: components launcher and
editor, required; examples, assets and xbox, optional and chosen by default, so a default install has what the zip has),
`pack`, `offline` (the program with the container appended), `list` (checks every entry), `--self-test`. The release's own
`install-manifest.json` stays schema 1: the launcher's Verify files reads schema 1 only.

## 6. Things worth knowing

- **The maintenance copy.** Before an install or an update the program (without an appended payload) is copied to
  `<list of installs>/programs/OkayInstaller.<product>.<12 hex>/OkayInstaller.exe` (on Linux `okay-installer`), outside the
  install, and the Apps & features entry's Modify and Uninstall commands start it. So an uninstall never runs from the
  folder it removes. A copy left behind (it was running) is removed by the next run.
- **Pause** waits before the next file and before the next journal step; nothing is half-done while paused.
- **Cancel** is a rollback. A cancelled fresh install leaves nothing: no folder, no list entry, no maintenance copy. A
  failure that is not a cancel keeps the fetched files, so the next try reuses them (the core's decision 4).
- **Crash recovery.** At start, the Recovery page lists interrupted changes. `--recover undo` rolls back every journal;
  `--recover finish` resumes it. A fresh install that stopped while fetching (no journal yet) is removed by Undo, and
  finished by Finish when this installer carries the same version (the fetched files are reused).
- **Everyone (machine scope).** On Windows, when the process has no administrator rights, the job runs in one elevated
  copy of the program (stage 2's ShellExecuteExW "runas"); the window waits and shows its exit code. Elsewhere the core
  refuses with exit 11.
- **`--quiet` output.** The program is a GUI program on Windows. Started from a console with no redirection it attaches
  to that console; redirected output (a file, a pipe) is left as it is.

## 7. The release build

`scripts/build-windows-dist.sh` builds `OkayInstaller.exe` with everything else, and after the distribution folder is
laid out makes `build-win-installer/OkayInstaller.exe`, `OkaySpace-Offline-Installer.exe` (deflated payload) and its
`install-manifest.json`. The zip, the release's schema 1 manifest and the NSIS Setup are unchanged. `OKAY_OKAYINSTALLER=0`
skips it. `release.yml` does not publish these files: switching the published Setup needs the owner's approval
(plan section 7, `docs/status/own_code_roadmap.md`). Note: `release.yml` signs the programs after this script, so the
offline installer carries the unsigned copies until signing moves before it (signing needs the owner's certificate anyway).

## 8. Tests and results (2026-11-30)

| Where | What ran | Result |
|---|---|---|
| Linux, g++ 13 | `installer_app`: the command line (every option, aliases, 16 kinds of error, `ToArgs` round trip, exit codes, channels); the container (stored and appended, 3 MB in pieces, `CopyPrefix`, 13 refusals of hostile containers, a stored and a fixed-Huffman DEFLATE entry); sources (folder, file, appended, damaged, next to the program, online with `{channel}`, the pin, http refused); whole jobs on a fake platform (install, a second install refused, verify, repair with the wrong and the right version, modify, update, side by side, uninstall keeping the person's file, the maintenance copy and its sweep); rights, a forbidden folder, no space, busy, no files; pause with nothing moving, resume, cancel while fetching / while paused / while applying / during an update (the old version back exactly); a crash then finish and undo from the Recovery page; a fetch that stopped then finish (only the missing file fetched again) and undo; every page's model | 248 checks, 0 failed |
| Linux | `installer_app_ui`: every page drawn headless with OkayUI's software renderer (header, body and footer must draw), Install / Back / Uninstall / Finish clicked with the test pointer, a real install and uninstall on the worker thread; run 3 times | 39 checks, 0 failed |
| Linux | `installer_program_e2e`: the real `okay-installer` with its own HOME on a fake release folder (section 1's list: errors and exit codes, install, list, verify 0 and 12, repair, modify, update, an offline installer made by `okayinstaller_pack.py --deflate`, the maintenance copy uninstalling while a project stays, a crash during an install then `--recover undo` and `--recover finish`, a crash during an uninstall then the next run, online from `range_server.py` with a pin, a wrong pin, a damaged file and a missing manifest) | 55 checks, 0 failed |
| Linux, Xvfb | `installer_program_window_starts`: the real window opens on Welcome with a payload, draws 5 frames, ends | passes |
| Linux | `installer_core` 1378, `installer_download` 15, `installer_windows` 1432 checks, and both no-engine checks, after the merge with main | all pass |
| Linux | `scripts/okayinstaller_pack.py --self-test`, `scripts/install_manifest.py --self-test` | ok |
| MinGW (`x86_64-w64-mingw32-g++-win32`, `-Wall -Wextra`) | `installer/app/tools/build_cli_mingw.sh`: the whole program but the window, linked statically; `-fsyntax-only` of `ui/InstallerUI.cpp`, `main.cpp` and `shared/FileDialogUI.cpp` | no warnings, no errors |
| Wine 64-bit (own prefix, `LANG=C.UTF-8`, the `wine` wrapper script) | that build's command line: errors and exit codes, install into a folder with a space and "é", `--list`, the Apps & features entry under HKCU with its values, Start menu and desktop shortcuts, verify 0 / 12, repair, modify, update (the entry shows the new version), an offline installer (the Windows program with a payload appended) and its two maintenance copies, uninstall with the maintenance copy keeping a project (its entry gone), online through WinHTTP from `range_server.py`, plain http elsewhere refused, an install for everyone into Program Files with its HKLM entry and its uninstall | 27 checks, 0 failed |

Pictures of every page (headless OkayUI) were saved outside the repository for the owner.

**Not run:** the full Windows `OkayInstaller.exe` with its window (built only by CMake with the engine and OkayUI for
Windows; its window files were only syntax-checked with MinGW); anything on a real Windows PC; `installer_app` under ASan
and UBSan. The crash hook (`OKAY_INSTALLER_FAULT`) exists only in the Linux test build, so the Wine run has no crash test.

## 9. Not done, and what needs someone else

- **Unverified on real Windows: all of it.** The window on Windows (only drawn headless on Linux), the UAC prompt and the
  elevated copy, Apps & features' Change and Uninstall buttons starting the maintenance copy, shortcuts in the real Start
  menu, WinHTTP through a proxy and https, `AttachConsole` output, Windows' installer detection with the manifest.
- **The real release online:** the release server publishes only six programs on their own and the zip, not a file tree,
  so `--source-url` cannot install the real release yet; and the online installer does not yet read the signed
  `versions.json` (plan section 5). Needs: publishing the release tree or the OKPK payload to the bucket, and the
  signature check through `shared/UpdateSignature.hpp`.
- **Owner's approval:** replacing the NSIS Setup (plan section 7); a beta channel on the release server.
- **Owner's certificate:** signing `OkayInstaller.exe` and the offline installer (unsigned, SmartScreen warns).
- **Not moved onto the core yet:** the launcher's Verify files repair (`launcher/InstallVerify.cpp`) and the Versions page
  (plan follow-ups 2 and 3). The program's `--verify` is Verify files on the core for installs that have a record; the
  launcher's own Verify files still serves installs made by NSIS or a zip, and folding them needs launcher work (not small).
- Repair does not re-make a missing shortcut or entry when no file is damaged (stage 2's note).
- The window's Browse... uses the system folder dialog on Windows and our own built-in browser where there is none.

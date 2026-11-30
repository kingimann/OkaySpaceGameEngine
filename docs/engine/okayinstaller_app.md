# OkayInstaller, the program (stage 3) and installers for games (stage 4)

> **What this is:** how `OkayInstaller.exe` works: its pages, its command line and exit codes, its offline and online
> payloads, how it is built next to the NSIS Setup, how it was tested, and what is not done (sections 1 to 9). Section 10
> is for game developers: making a branded installer for a game exported from OkayEngine (stage 4). Internal record (rule 5).
> The plan and stages 1 and 2 are in [okayinstaller_plan.md](okayinstaller_plan.md).
>
> **Status:** built and tested on Linux; its command line built with MinGW and run under Wine; its window drawn headless
> only. **Never run on a real Windows PC (unverified).** **Not the published Setup:** the NSIS Setup stays the one
> `release.yml` publishes until the owner approves the switch (plan section 7).
>
> **Last checked:** 2026-11-30. Stage 3 merged (#1478); stage 4 (section 10) merged (#1480); stage 5 (section 11) on branch
> `claude2/okayinstaller-5`.
>
> **Stage 5** (section 11, the Development tools page and `--sdks`): built and tested on Linux, `--sdks` run under Wine with
> stand-in SDK folders, the page drawn headless only. Never run on Windows (unverified).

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
| Recovery | at start, when a change was interrupted (a crash, a power cut, the window closed) | Finish it, or Undo it (everything as it was before). Undo is always possible; Finish needs the files the change had fetched. When the change's journal is damaged and cannot be read, both are replaced by "Set the damaged journal aside and check all files" (stage 7): the journal is renamed to `.okayinstall/txn-<date>.damaged` (kept), then every file is checked against the record and the wrong ones put back |
| Welcome (simple) | nothing of this product installed | the product and version, the folder (for you only, no administrator rights), the space needed, Install, "Read the licence", "Options" |
| Options (advanced) | the Options link | folder (typed, Browse..., Default), for you or for everyone, side by side, optional components with sizes, Start menu and desktop shortcuts, channel, licence, and the command line that does the same with no window |
| Licence | from Welcome or Options | LICENCE.txt from the payload, or a short built-in text; "I accept" |
| Maintenance | the product is installed | each install (version, for you / everyone, state, folder); Modify, Repair, Verify files, Update to this installer's version (only offered, never done by itself), Uninstall, Install this version side by side; for an install whose journal is damaged, "Set the damaged journal aside and check all files" |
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
| `--repair --set-aside-damaged-journal` | when the journal of an interrupted change is damaged and cannot be read (exit 13): rename it to `.okayinstall/txn-<date>.damaged` (kept, never deleted), then check every file and repair what is wrong. Nothing is ever undone from a damaged journal |
| `--verify` | only check (the launcher's "Verify files" on the core); exit 12 when files are missing or changed |
| `--update` | move the install in `--dir` to this installer's version |
| `--uninstall` | remove the install's files; the person's files are kept and listed |
| `--recover finish\|undo` | finish or undo every interrupted change |
| `--list` | list the installs |

Options: `--dir <folder>` (also `--root`, which the Apps & features entry uses), `--scope user|machine` (also `system`),
`--components a,b` (`none` = only the required ones), `--channel stable|beta|experimental` (also `lts`, `latest`, `dev`),
`--quiet`, `--log <file>`, `--accept-licence` (also `--accept-license`), `--payload <file|folder>`, `--source-url <url>`,
`--manifest-sha256 <hex>`, `--side-by-side`, `--no-start-menu`, `--desktop-shortcut`, `--set-aside-damaged-journal` (only with
`--repair`), `--help`, `--version`.

Long paths (stage 7): an install folder, or a file in it, may be longer than 260 characters. The installer hands such
paths to Windows in the `\\?\` form itself, so this needs no Windows setting (not yet tried on Windows). Since stage 8 this
covers the whole program too: shortcut files, the Apps & features entry, downloads, the signature check, the OKPK container,
payload folders and the game installer builder. Two things stay in the ordinary form because other programs read them: the
paths inside a shortcut (target, working folder, icon) and the Apps & features values. A shortcut to a program whose path is
260 characters or longer is not made (a Windows shortcut cannot hold it), and the log says which program to start from its
folder instead. The Apps & features entry is still written, and its step says which values Windows opens only when long
paths are turned on for this PC (plan section 10e).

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
| 13 | the journal of an earlier change is damaged and cannot be read; nothing was changed (run `--repair --set-aside-damaged-journal --dir <folder>`) |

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
- **One check and one repair (stage 6):** the program's `--verify`, the launcher's Verify files and the core's Repair use the
  same check, `okayinstall::CheckFiles` (`installer/core/include/okayinstall/Verify.hpp`); the launcher's repair of an install
  without a record (NSIS or zip) is `okayinstall::RepairFiles`, journaled per file. The launcher's Versions page installs editor
  versions through the core too, with a record per version (plan section 10c).
- Repair does not re-make a missing shortcut or entry when no file is damaged (stage 2's note).
- The window's Browse... uses the system folder dialog on Windows and our own built-in browser where there is none.

## 10. Installers for your game (stage 4)

> **For game developers.** Status: built and tested on Linux; a produced Setup's command line run under Wine; the editor
> window drawn headless only. **Never run on a real Windows PC (unverified).**

### 10.1 What you get

Your game's installer is OkayInstaller itself with your game inside it, so everything in sections 2 to 6 works for your
players too: a simple Install page with an Options link, for one person or for everyone, optional parts, shortcuts, Modify,
Repair and Uninstall from Windows' Apps & features (the player's saves and other files they made are kept), pause and cancel
(everything put back), crash recovery, and the unattended command line with exit codes. What changes is the look: your
game's name, logo, colours, background picture and description instead of OkaySpace's.

| File | What it is |
|---|---|
| `<Game>-Setup.exe` | the offline installer: everything in one file |
| `<Game>-Setup-Online.exe` | optional: a small installer that downloads the files from your website |
| `online/` | optional: the files to upload to that address (the game's files at their install paths, `install-manifest.json`, `LICENCE.txt`) |

### 10.2 Making one in the editor

1. Build your game for **Desktop** (File > Build Settings..., Build).
2. Open **File > Game Installer...**. The name, version, company and output folder come from the Build window.
3. Fill in the simple part: name, publisher, version, description, a logo and a background picture (PNG files), the accent
   and header colours, and the licence text (or a .txt file). The preview on the right is the installer's first page, drawn
   by the installer's own code.
4. Press **Build installer**. The files go to `Builds/Installer/` in your project. The window says where they are, the
   command line that installs with no window, and what to upload for the online installer.

The settings are saved with the project in `ProjectSettings/installer.json` (`.okay/installer.json` in an older project)
as you change them.

**Advanced** has: the product id (keep it the same in every version: it is how the installer finds your installed game for
updates, Modify and Uninstall), the install folder's name, "for everyone" as the default, a website line, optional parts,
shortcuts, the online installer, compression and the output folder.

### 10.3 Pictures

- **Logo:** a PNG, at most 1024 x 1024 and 8 MB. It is scaled to the header's height (about 52 pixels), keeping its shape.
- **Background:** a PNG, at most 4096 x 4096 and 8 MB, shown behind the Welcome page, cropped to fill it, under a dark veil so
  the text stays readable. About 820 x 470 pixels fills it exactly.
- Anything else is refused with one sentence, in the window and in the build: a JPEG, BMP or GIF renamed to `.png`, a damaged
  PNG, a picture larger than the limits, or a PNG the engine's own decoder cannot read. Save it as PNG first.
- Colours: `#rrggbb`. The header text is white or near-black, whichever reads better on the header colour (WCAG contrast).

### 10.4 Optional parts

A part is a group of exported files the player can leave out (movies, a soundtrack, high-resolution textures). Files in no
part are the game itself, always installed. Patterns are matched against the path inside the exported folder, `/` between
folders, without case:

| Pattern | Matches |
|---|---|
| `Movies/` | everything in the Movies folder |
| `*.mp4` | .mp4 files at the top of the export |
| `**/*.ogg` | .ogg files anywhere |
| `Data/?.pak` | `Data/a.pak`, not `Data/ab.pak`; `*` and `?` never cross a `/`, `**` does |

A file belongs to the first part with a matching pattern. A part with no files is left out of the installer. Each part has
"Always installed" and "Ticked by default".

### 10.5 Shortcuts

With none listed, the installer makes one shortcut named after the game to the first program (`.exe`) at the top of the
export. You can list up to 8, each with a name, its program (a path inside the export) and Start menu / Desktop. Players
untick them on the Options page; "Desktop shortcut ticked by default" sets that box. With `--quiet`, the Start menu
shortcut is made unless `--no-start-menu`, and the desktop one only with `--desktop-shortcut` (stage 3's rules).

### 10.6 The online installer

Tick "Also an online installer" and give the address where you will upload the `online/` folder (https; `{channel}` in it
becomes `latest`). Upload everything in `online/` there, as it is. The online Setup carries only the program, your branding
and the address; it downloads each file and checks its SHA-256. With "Accept only this exact build" (on by default) it also
refuses a hosted `install-manifest.json` other than the one it was built with, so build it again after uploading a new
version.

### 10.7 Installing with no window (for your players, IT departments and stores)

The produced Setup takes OkayInstaller's command line unchanged (section 3), exit codes included:

```
StarMiner-Setup.exe --install --quiet --accept-licence
StarMiner-Setup.exe --install --quiet --accept-licence --dir "D:\Games\Star Miner" --components movies,music
StarMiner-Setup.exe --install --quiet --accept-licence --scope machine        (everyone; asks for administrator rights once)
StarMiner-Setup.exe --list
StarMiner-Setup.exe --verify --quiet --dir "D:\Games\Star Miner"            (12 = files missing or changed)
StarMiner-Setup.exe --repair --quiet --dir "D:\Games\Star Miner"
StarMiner-Setup.exe --uninstall --quiet --dir "D:\Games\Star Miner"         (the player's saves are kept)
```

`--components none` installs the game alone. The ids of your parts are shown in the window's Advanced section. `--log <file>`
writes the log where you want it. `--help` lists everything.

### 10.8 Signing your installer

Windows SmartScreen warns about unsigned installers. Sign `<Game>-Setup.exe` (and the online one) with **your own**
code-signing certificate after building, for example `signtool sign /fd sha256 /tr <timestamp server> /td sha256
StarMiner-Setup.exe`. OkaySpace never stores or asks for your certificate. Signing adds the signature after the game files;
the installer still finds them (it looks before the certificate table; tested with a made-up signature, not with signtool).
The copy the installer keeps for Modify and Uninstall is the program part only, so it is unsigned.

### 10.9 How it is built (for engine developers)

| Part | Files | Written from |
|---|---|---|
| Branding block | `installer/app/include/okayinstall/app/Branding.hpp`, `src/Branding.cpp` | our design; PNG specification (2nd edition) sections 5.2 and 11.2.2 for the header check |
| The builder | `GameInstaller.hpp`, `src/GameInstaller.cpp` | our design over the core's manifest (`Manifest.hpp`, new optional `installFolder`) and stage 3's container writer (`WriteContainer`, now with an optional compressor: the editor passes the engine's own `okay::ImageWrite::Deflate`) |
| The look | `installer/app/ui/BrandLook.hpp`, `ui/BrandLook.cpp` | OkayUI's draw list; WCAG 2 relative luminance for the header text; pictures decoded by `okay::DecodeImage` |
| Reading the branding | `src/Source.cpp` (container, payload folder, beside the program; an appended container with a branding and no manifest is an online installer), `src/Program.cpp` (publisher, shortcuts, default scope, the `Branding:` line, the branding written beside the maintenance copy), `ui/InstallerUI.cpp`, `main.cpp` (textures from the window's painter) | our design |
| Signed programs | `src/Container.cpp` (`PeCertificateTable`) | Microsoft "PE Format": optional header data directory 4 (the certificate table, a file offset), "Attribute Certificate Table" (8-byte aligned, at the end) |
| The editor window | `editor/InstallerBuilderHook.hpp` (main.cpp's only include), `InstallerBuilderModel.*` (no drawing), `InstallerBuilderPanel.cpp`, `InstallerBuilderStub.cpp` (a build without OkayInstaller) | our design on OkayUI's calls |
| The command-line builder | `installer/app/tools/game_installer_tool.cpp` (`okay-game-installer build ...`, `check-image`) | our code; the end-to-end test runs it; not shipped yet |

The editor's hook into its own code is three lines in `editor/main.cpp` (the include, `file.installer` calling
`oked::instbuild::Open()`, and `oked::instbuild::DrawWindow(...)` once per frame) and one item in `editor/MenuBarModel.hpp`.
The Build Settings window and `Core/BuildPipeline` are not changed (they are the coordinator's). `OkayInstaller.exe` is
copied into the release's `Tools/` folder by `scripts/build-windows-dist.sh`, beside the editor, which finds it there.

No code was copied, ported or closely followed from NSIS, Inno Setup, WiX, Squirrel, Advanced Installer or any other
installer builder. No library was added; no font or picture was added (the tests make their own pictures).

### 10.10 Tests and results (2026-11-30)

| Where | What ran | Result |
|---|---|---|
| Linux, g++ 13 | `installer_game`: the branding's round trip and 13 refusals (format, colours, picture names, unsafe shortcut target, a shortcut name Windows refuses, plain http, a bad pin, scope, version, empty and control-character names); PNG checks (a real PNG, JPEG / BMP / GIF / text named .png, truncated, a bad bit depth, too large); the settings file's round trip and checks; the patterns; a container found after a made-up Authenticode certificate table and the maintenance copy's cleared entry; a fake game built (offline, deflated by the engine's encoder; online stub and tree) and read back as the program reads itself; the page model with the branding; an install with the components the person chose, Modify, Uninstall keeping a save; the maintenance copy's branding and its Maintenance page in the game's look; the online stub through a fake fetch, a changed hosted manifest refused by the pin, `--source-url` keeping the look; builds refused for a JPEG logo, a missing export, a program that already carries files, a game file named like the installer's own, a licence given twice, and an `online/` folder not made by the builder | 98 checks, 0 failed (run 3 times) |
| Linux | `installer_builder_model`: the editor window's model: defaults from the Build window, problems (no export, picture problems), the lists, the preview folder, saved and read back (`ProjectSettings/`, and `.okay/` in an older project), a damaged file kept until a change, finding the program, a build and its result lines | 35 checks, 0 failed (3 runs) |
| Linux | `installer_brand_ui`: the real window's Welcome, Options and Licence pages branded (header colour, accent line, logo, background, title and window title), the plain look without a branding, the editor's Game Installer window with its live preview, Build installer, a JPEG logo refused; textures drawn by the test itself (the software renderer skips them) | 23 checks, 0 failed (3 runs) |
| Linux | `installer_game_e2e`: `okay-game-installer` builds the Setup on the real `okay-installer`; the Setup with `--quiet`: exit 3 without the licence, components chosen, the `Branding:` line, `--list`, `--modify`, `--verify` 12, `--repair`, `--components none`, uninstall; the maintenance copy (the plain program with the branding beside it) uninstalling while a save stays; the online stub from `range_server.py` on 127.0.0.1; a changed hosted manifest refused; a JPEG logo refused | 21 checks, 0 failed (3 runs) |
| Linux, Xvfb | the real window of a produced Setup (`--frames 5`, software painter): opens on Welcome with the branding, both pictures made into textures | ran, no errors |
| Linux | stage 1 to 3 tests after the change: `installer_core` 1378, `installer_windows` 1432, `installer_download` 15, `installer_app` 248, `installer_app_ui` 39 checks, `installer_program_e2e`, `installer_program_window_starts`, both no-engine checks | all pass |
| MinGW (`x86_64-w64-mingw32-g++-win32`, `-Wall -Wextra`) | `installer/app/tools/build_cli_mingw.sh`: the command-line program with the branding and builder code, statically linked; `-fsyntax-only` of `ui/BrandLook.cpp`, the editor's `InstallerBuilderModel.cpp`, `InstallerBuilderPanel.cpp` (as the editor compiles it) and `InstallerBuilderStub.cpp`, and the tool | no warnings, no errors |
| Wine 64-bit (own prefix, `LANG=C.UTF-8`, the `wine` wrapper script) | `installer_game_e2e.py` with `WINE=<wrapper>`: the Setup built on that MinGW program by the Linux `okay-game-installer`, then the same steps as on Linux, plus the HKCU Apps & features entry with the game's name and publisher and the game's own Start menu shortcut (`Star Miner.lnk`); the online stub through WinHTTP | 21 checks, 0 failed |

Pictures of the branded pages and of the editor window (headless OkayUI) were saved outside the repository for the owner.

**Not run:** the editor itself with the window open (only drawn headless, compiled with the editor's flags; `editor/main.cpp`
syntax-checked by precheck); anything on a real Windows PC; signtool on a real Setup; the new tests under ASan and UBSan.

### 10.11 Not done, and what needs someone else

- **Unverified on real Windows: all of it.** The branded window on Windows (drawn headless on Linux only), the shortcuts and
  Apps & features entry with the game's publisher, signtool on a produced Setup.
- **The game developer's certificate:** signing their Setup (section 10.8).
- **The Setup's icon and version resource** are still OkayInstaller's: Explorer shows OkayInstaller's icon and "OkaySpace
  Installer" in the file's properties. Needs our own PE resource writer (plan follow-up 8).
- **Not built after every export by itself:** press Build installer after building the game. Wiring it into the Build window
  (one call after a successful Desktop build) is for the Build window's owner (plan follow-up 7).
- **`okay-game-installer` is not shipped** in the release (plan follow-up 9).
- The online installer has no "check for updates" for the game; a new version is a new Setup (Update is offered by it).
## 11. Development tools: the SDK and dependency manager (stage 5)

Section 10 is stage 4 (installers for games, merged in #1480). This section is stage 5, on branch `claude2/okayinstaller-5`.

### What it does

The person ticks what they make games for: **Windows, Web, Xbox (Developer Mode), Android** (saved in
`<user data>/OkayInstaller/dev_targets.json`; Windows when nothing was saved). For those targets only, OkayInstaller lists
each development tool with one state and one plain sentence:

| State | Means | Shown as |
|---|---|---|
| Found | there, and at least the oldest version accepted | "Found 10.0.22621.0" |
| Missing | not on this PC | "Missing", what to install, "Get it" |
| Too old | there, but older than the table below | "Too old (14.29.30133)", what to install |
| Incompatible | there but not usable: a half-removed SDK, Visual Studio without the C++ compiler, a 32-bit or non-Windows GCC | what is wrong and how to fix it |

A target is **Ready** when every *needed* row is Found. Optional rows are shown for information.

**It only looks.** OkayInstaller never downloads, redistributes or installs an SDK. "Get it" opens the vendor's official page in
the browser (https only); "Licence" opens the vendor's licence page; nothing is recorded. The person installs from the vendor,
under the vendor's licence (plan section 6). The vendor addresses below were written from memory: this build machine cannot
reach them, so **they were not opened (unverified)**.

### What each target needs

| Target | Row | Needed? | Found by | Official page |
|---|---|---|---|---|
| Windows | Visual Studio C++ build tools (MSVC) | optional: only for building C++ code; exporting a Windows game needs nothing extra (the player is shipped) | `vswhere -format json` (the editor's Xbox probe, reused), then `VC/Tools/MSVC/<v>/bin/Hostx64/x64/cl.exe` | visualstudio.microsoft.com/visual-cpp-build-tools, licence visualstudio.microsoft.com/license-terms |
| Windows | Windows SDK | optional | HKLM `SOFTWARE\Microsoft\Windows Kits\Installed Roots` (`KitsRoot10`, one subkey per version) and its `WOW6432Node` twin, and `Program Files (x86)\Windows Kits\10`; each version needs `Include\<v>\um\windows.h` and `Lib\<v>\um\x64\kernel32.lib` | developer.microsoft.com/windows/downloads/windows-sdk |
| Windows | MinGW-w64 GCC | optional (builds OkaySpace from source the way the release is) | `x86_64-w64-mingw32-g++.exe` or `g++.exe` on PATH; the version from `<prefix>/lib/gcc/x86_64-w64-mingw32/<v>` (no program is run) | www.mingw-w64.org/downloads |
| Web | Emscripten SDK | needed (`build-web.sh`) | `%EMSDK%\upstream\emscripten` or `emcc` on PATH; `emscripten-version.txt` | emscripten.org/docs/getting_started/downloads.html |
| Xbox | MSVC, Windows SDK | needed | as above | as above |
| Xbox | Microsoft GDK | optional, **detected / not detected only** | `%GameDK%` or `Program Files (x86)\Microsoft GDK\<edition>\GRDK` | github.com/microsoft/GDK |
| Android | the rows in `sdks.json` | needed | `<user data>/OkaySpace/sdks.json` only (below) | from the file (https only) |

The Xbox rows check the compiler and the SDK. The UWP parts (the UWP C++ toolset, WindowsApp.lib, SignTool) are still checked
in detail by the editor's Xbox page (`platform/xbox_uwp/XboxSdkCheck.hpp`). The GDK row never says Too old or Incompatible, and
its page has only its official link: using the GDK needs the owner's approval (CLAUDE.md rule 24d).

### Minimum versions (the one table)

The build states no minimum for these tools (`CMakeLists.txt` asks only for C++17 and CMake 3.16), so the table takes the
numbers the repository already uses, in `installer/sdk/src/Sdk.cpp` `MinimumTable()`:

| Tool | Oldest accepted | Where the number comes from |
|---|---|---|
| Windows SDK | 10.0.17763.0 | `XboxSdkCheck.hpp` `MinSdkVersion()` (Windows 10 version 1809); the Xbox export's choice, used for Windows too (a test checks they agree) |
| MSVC toolset | 14.30 | Visual Studio 2022's first toolset; `XboxSdkCheck.hpp` asks for "Visual Studio 2022 or newer" (v143) |
| MinGW-w64 GCC | 13 | the release's own cross-compiler (`scripts/ci-install-mingw.sh`, GCC 13, win32 threads); a choice, not a proven need. The check cannot tell the thread model and says so |
| Emscripten | any | `scripts/build-web.sh` states none |
| GDK | none | detection only |
| Android | the Android tools decide | `sdks.json` |

### The command line

```
OkayInstaller --sdks [--targets windows,web,xbox,android|all] [--details] [--json]
```

Without `--targets` it uses the page's saved choice. It prints the same list as the page (`--details`: every copy found, its
folder and the oldest version accepted) and ends with exit 0. `--json`, `--details` and `--targets` without `--sdks` are exit 2.
`--json` prints `{"format": "okayinstaller-sdks-report", "version": 1, "targets": [{"target", "title", "ready", "managed",
"summary", "rows": [{"id", "name", "version", "path", "state", "note", "licenceUrl", "getUrl", "managedBy", "required", "why",
"todo", "minimum", "copies": [...]}]}]}`; `state` is `found`, `missing`, `too-old` or `incompatible` (the GDK's `found` means
detected).

### The page

"Development tools" in `OkayInstaller.exe`: a link on the Welcome, Maintenance, Done and Error pages (so a bare
`OkayInstaller.exe` with no payload reaches it too). Four boxes for the targets, then per target one line ("Web: 1 thing to
do.") and its rows with Get it / Licence buttons; "Show details" adds what each row is for, the oldest version accepted and every
copy with its folder. "Check again" runs the check again; it runs on a worker thread because vswhere may take up to 5 seconds.

### The mobile seam: sdks.json (pending Agree from claude/mobile-1)

OkayInstaller reads `<user data>/OkaySpace/sdks.json` and nothing else about Android (on Windows `%LOCALAPPDATA%\OkaySpace`). It
never writes it and has no Android, NDK or iOS code. The format is the mobile tools' to define; until `claude/mobile-1` agrees,
the reader accepts only this minimal version 1:

```
{"format": "okayspace-sdks", "version": 1, "writer": "optional text",
 "sdks": [{"id": "android-sdk", "name": "Android SDK", "version": "34.0.0", "path": "C:/Android/Sdk",
           "state": "found|missing|too-old|incompatible", "note": "one sentence",
           "licenceUrl": "https://...", "getUrl": "https://..."}]}
```

`id` and `state` are required; unknown fields are ignored; addresses that are not https are dropped; at most 64 entries and
64 KB. **Any other version, a damaged file or no file** is shown as one row, "Managed by the Android tools", with the reason; it
is never guessed at. The `Sdk` struct gained one field for this, `managedBy`, which is part of what `claude/mobile-1` is asked
to agree (plan section 8).

### Files

| File | What it is | Written from |
|---|---|---|
| `installer/sdk/include/okayinstall/sdk/Sdk.hpp`, `src/Sdk.cpp` | states, targets, the minimum table, the provider registry, the report text and JSON, the saved targets | our design (plan section 8's seam) |
| `Providers.hpp`, `src/Providers.cpp` | the Windows SDK, MSVC, MinGW-w64, GDK, Emscripten and Android providers on a `SystemView` | Microsoft's "Windows Kits\10" folder layout and the Installed Roots key, the Visual Studio Locator (vswhere) page, the MSVC folder layout (all as in `XboxSdkCheck.hpp`); GCC's documented `libdir/gcc/<target>/<version>` layout; the GDK and Emscripten folder layouts as remembered (unverified) |
| `MobileSeam.hpp`, `src/MobileSeam.cpp` | the sdks.json reader | our design; RFC 8259 through `okay/Core/Json.hpp` |
| `Host.hpp`, `src/Host.cpp` | this PC's registry, folders, PATH and vswhere; opening a page; the saved targets | Microsoft: GetEnvironmentVariableW, ShellExecuteW; POSIX posix_spawnp (xdg-open) |
| `installer/app/include/okayinstall/app/ToolsModel.hpp`, `src/ToolsModel.cpp` | the page as plain state | our design |
| `installer/app/ui/InstallerUI.cpp` (`DrawTools`), `src/Args.cpp`, `src/Program.cpp` | the page, `--sdks` | OkayUI's layout calls; our design |
| `installer/sdk/tests/test_installer_sdk.cpp`, `installer/app/tests/installer_sdks_cli.py` | the tests | ours |

Reused, not copied: `okay::xbox::FsView`, `ParseDottedVersion(Loose)`, `VersionLess`, `MinSdkVersion` (`XboxSdkCheck.hpp`),
`ParseVswhereJson` (`XboxVswhereJson.hpp`), `ProbeThisPc` and `RealFs` (`XboxSdkProbe.hpp`), the stage 2 registry
(`okayinstall::win::Registry`, its in-memory fake for tests). Note: `XboxSdkCheck.hpp` has no GDK check (it is about UWP), so
the GDK provider is new and reuses only its folder view and version parsing. No code was copied from vswhere, CMake's Visual
Studio finder, any SDK manager or any other project.

### Tests and results (2026-11-30)

| Where | What ran | Result |
|---|---|---|
| Linux, g++ 13 | `installer_sdk`: every provider on a fake registry (the stage 2 in-memory one), a fake folder tree, a fake PATH and fake vswhere JSON. Windows SDK: missing; five versions from the registry (an EXPAND_SZ root) with one too old, two found, one without its x64 libraries and one listed but removed; found from the folder alone; the WOW6432Node key; a KitsRoot10 of the wrong type. MSVC: no vswhere, damaged and empty answers, three installs (2022 with two toolsets and a folder without cl.exe, 2019 too old, Build Tools without the compiler). MinGW: none, found, too old, 32-bit, Cygwin, no lib/gcc, duplicate PATH entries, the Linux cross compiler's `13-win32`. GDK: none, two editions, a folder without GRDK, `%GameDK%`. Emscripten: none, EMSDK without emcc, found with its version. sdks.json: good, empty list, no file, version 2, 14 kinds of damage, 65 entries, non-https addresses dropped. The registry and report: each provider runs once, rows by id, readiness per target, text, details and JSON; the saved targets; the minimum table agreeing with `XboxSdkCheck.hpp` | 185 checks, 0 failed |
| Linux | `installer_sdks_cli`: the real `okay-installer --sdks` with its own HOME: errors (exit 2), the default target, a MinGW-w64 GCC on PATH found and then too old, `--details`, all targets, `--json` parsed, sdks.json good / version 2 / damaged, the saved choice | 27 checks, 0 failed |
| Linux | `installer_app` (now with `--sdks` options and the page's state) and `installer_app_ui` (now with the Development tools page drawn headless on a fake developer PC and a fresh PC, Check again and Back clicked, the choice saved) | 272 and 58 checks, 0 failed |
| Linux | every installer test after merging main (stage 4): `ctest -R installer`, 15 tests | all pass |
| MinGW (`x86_64-w64-mingw32-g++-win32`, `-Wall -Wextra`) | `installer/app/tools/build_cli_mingw.sh` (now with `installer/sdk`), and `-fsyntax-only` of the window's files | no warnings, no errors |
| Wine 64-bit (own prefix, `LANG=C.UTF-8`, the `wine` wrapper) | that build's `--sdks`: first on an empty prefix (Windows: Ready, three optional rows Missing); then with stand-ins: an HKLM Installed Roots key (`reg add`, 64-bit view) naming `C:\Kits\10` with versions 10.0.16299.0, 10.0.22621.0 and one with no folder, a stand-in `vswhere.exe` (a small MinGW program printing vswhere-shaped JSON) at Visual Studio Installer's path with `C:\VS2022\VC\Tools\MSVC\14.40.33807\bin\Hostx64\x64\cl.exe`, `C:\mingw64` on WINEPATH, `EMSDK=C:\emsdk`, a GDK edition folder, and sdks.json in `%LOCALAPPDATA%\OkaySpace` (none, good, version 7, damaged); `--targets all --json`, `--details`, `--targets nope` (exit 2), `--json` alone (exit 2) | every row as expected: the real registry read, the stand-in vswhere started and its JSON read, the too old and the broken SDK version reported, Xbox Ready, the GDK "Detected 241000", Android managed / found / missing as the file said |

Pictures of the page (headless OkayUI) were saved outside the repository for the owner.

**Not run:** anything on a real Windows PC; a real `vswhere.exe`; the window of the Windows build (its files were only
syntax-checked with MinGW); "Get it" opening a browser (only the refusal of a non-https address is tested).

### Not done, and unverified

- **Unverified on real Windows: all of it.** In particular: the real Installed Roots key and folders of a real Windows SDK, a real
  `vswhere.exe` answer, a real GDK folder name, `ShellExecuteW` opening the browser, the page's window on Windows.
- **The vendor addresses** were never opened from here (no access).
- **Needs approval:** the GDK beyond "detected / not detected" (owner, rule 24d); the `sdks.json` format (`claude/mobile-1`).
- **Not done:** the editor's "Tools check" (Help > System Information is a non-Build-window place for it; it needs the library
  linked into the editor and an editor build and run, plan follow-up 10); a .NET SDK provider (follow-up 11); the Xbox row does
  not check the UWP parts (the editor's Xbox page does).


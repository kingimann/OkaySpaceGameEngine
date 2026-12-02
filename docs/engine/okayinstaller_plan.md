# OkayInstaller: audit, plan and stage 1

> **What this is:** the audit, the plan and the state of OkayInstaller, our own installation system (owner request
> 2026-11-30). Internal record (rule 5).
>
> **Status:** stage 1 (the installation core) is built and tested on Linux. Stage 2 (the Windows backend) is built,
> tested on Linux, and its Win32 calls were run under Wine and partly under okay-winrun; it was never run on Windows.
> Stage 3 (the program, `OkayInstaller.exe`) is built and tested on Linux, its command line run under Wine, its window drawn
> headless only; never run on Windows, and not the published Setup ([okayinstaller_app.md](okayinstaller_app.md)).
> Stage 4 (the installer builder for exported games: File > Game Installer... in the editor) is merged (#1480): built and
> tested on Linux, a produced Setup's command line run under Wine; never run on Windows ([okayinstaller_app.md](okayinstaller_app.md)
> section 10). Stage 5 (the SDK and dependency manager, `installer/sdk`) is built and tested on Linux, its command line run
> under Wine with stand-in SDK folders, its page drawn headless only; never run on Windows ([okayinstaller_app.md](okayinstaller_app.md)
> section 11). Stage 6 (hardening, and the launcher's Verify files and Versions page on the core) is built and tested on Linux,
> also under ASan and UBSan (section 10c), on branch `claude2/okayinstaller-6`; its Windows half was compiled with MinGW, never
> run on Windows.
>
> **Last checked:** 2026-11-30. Stage 1: merged (#1475). Stage 2: merged (#1477). Stage 3: merged (#1478). Stage 4: merged (#1480).
> Stage 5: merged (#1482). Stage 6: branch `claude2/okayinstaller-6`.
> Stage 5: branch `claude2/okayinstaller-5`.

## Contents

1. [The request in one paragraph](#1-the-request-in-one-paragraph)
2. [Audit: what already exists](#2-audit-what-already-exists)
3. [Architecture](#3-architecture)
4. [Stages](#4-stages)
5. [Security](#5-security)
6. [Licensing and SDKs](#6-licensing-and-sdks)
7. [Replacing NSIS](#7-replacing-nsis)
8. [The SDK seam with the mobile work](#8-the-sdk-seam-with-the-mobile-work-coordinate-with-claudemobile-1)
9. [What needs something from outside](#9-what-needs-something-from-outside)
10. [Stage 1 in detail](#10-stage-1-in-detail)
10b. [Stage 2 in detail](#10b-stage-2-in-detail)
10c. [Stage 6 in detail](#10c-stage-6-in-detail)
10d. [Stage 7 in detail](#10d-stage-7-in-detail)
10e. [Stage 8 in detail](#10e-stage-8-in-detail)
11. [Decisions taken (safe defaults)](#11-decisions-taken-safe-defaults)
12. [Follow-ups](#12-follow-ups)

## 1. The request in one paragraph

The owner wants our own installer, called OkayInstaller. It installs, repairs, changes and removes OkaySpace, for one
person or for everyone. It keeps several engine versions side by side and never forces an upgrade. It manages SDKs. It
checks space, the system and every download, can pause and resume, rolls back failures and survives crashes and power
cuts. It keeps logs. Developers can build branded installers for their games in the editor. It must be independent of
the engine and launcher, Windows first, and use the operating system's own APIs. Nothing may be called done until it is
built and tested.

## 2. Audit: what already exists

Read on 2026-11-30. "Reuse" means OkayInstaller calls it as it is. "Upgrade" means it is extended or moved onto the core.
"Replace" means our own code takes its place and it is deleted afterwards (rule 17).

| What | Where | What it does today | Decision |
|---|---|---|---|
| NSIS Setup script | `scripts/okayspace-installer.nsi`, built by `makensis` in `.github/workflows/release.yml` | Per-user install to `%LOCALAPPDATA%\OkaySpace`; finds an earlier install (registry, Apps entry, its own folder) and updates it in place; waits for running programs; Start menu and desktop shortcuts; Apps & features entry (`NoModify`, `NoRepair`); an uninstaller with a hard-coded file list | **Replace** (section 7). NSIS is a third-party tool |
| Windows distribution and zip | `scripts/build-windows-dist.sh`, the release zip | Lays out `build-win-dist/` (launcher, `Tools/`, examples, assets); the zip is made from it | **Reuse.** The folder becomes the installer's payload; the zip stays for people who unzip |
| Per-file list of a release | `scripts/install_manifest.py` writes `install-manifest.json` (schema 1); `scripts/publish-supabase.sh` puts its SHA-256 in `versions.json` | Every file of the release with size and SHA-256, the zip name and its root folder | **Reuse and upgrade.** The core reads schema 1 unchanged. Schema 2 adds the product, the channel and components (stage 3 makes the script write it) |
| Verify files | `launcher/InstallVerify.cpp`, `launcher/VerifyFilesJob.cpp` (#1458) | Checks every installed file against the per-file list; repairs only bad files from the release (temp name, SHA-256, swap); never touches user data | **Upgrade, stage 3.** Today it repairs installs that have no record. Once installs carry a record, Verify files calls `okayinstall::Repair` and its zip reader becomes a core payload, so there is one repair, not two |
| Launcher updater and self-update | `launcher/UpdaterCore.hpp`, `shared/SelfUpdate.hpp`, `shared/AppRestart.hpp`, `editor/Updater.cpp` | Refuses any file without a SHA-256 in `versions.json`; stages to `<file>.new`; all-or-nothing swap with put-back; a helper process swaps the running exe after it exits; a self-check of the new exe; rollback at the next start | **Reuse.** Replacing a running exe stays theirs. The core is for everything else |
| Signed release list | `shared/UpdateSignature.hpp` (ed25519 through libsodium, rule 18), `shared/UpdateGuard.hpp` (replay floor), `scripts/sign_index.py` | A launcher built with `OKAY_UPDATE_TRUSTED_KEYS` refuses an unsigned or wrongly signed `versions.json` | **Reuse** for the online installer's index (stage 3). No new crypto |
| Release channels | `docs/release/release_channels.md`, `shared/TestBuild.hpp`, `launcher/VersionsManager.cpp` (`Channel`) | latest, LTS, and test builds under `dev/` (four-number versions) | **Reuse.** The core's channels are stable, beta, experimental. `latest` and `lts` read as stable, `dev` as experimental. A real beta channel on the server is stage 3 |
| Engine versions side by side | `launcher/VersionsManager.cpp`, `VersionsNet.cpp`, `VersionsUI.cpp` | Installs editor versions under `Versions/<v>/`, lists them, removes and prunes them, keeps projects safe | **Upgrade, stage 3.** The page stays the launcher's. Its install and remove steps move onto core transactions so they roll back and survive crashes |
| Official game installer | `shared/OfficialGame.hpp` | Manifest, safe relative paths, a journaled swap for the official game | **Upgrade later.** Its swap can move onto the core; its `SafeRelPath` rules are repeated in the core (follow-up 1) |
| HTTP | `engine/include/okay/Platform/NativeFetch.hpp` (WinHTTP on Windows), `OwnHttpDownload.hpp` (our own client on Linux: Range, If-Range, retries, SHA-256 while streaming) | Downloads with resume inside one run; a kept part can be adopted by a later run | **Reuse.** The core's queue sits on top (pause, a part kept across runs, its own SHA-256 check). WinHTTP transfer: stage 2 |
| SHA-256 | `engine/include/okay/Crypto/Sha256.hpp` (header-only, FIPS 180-4) | The engine's one SHA-256 | **Reuse.** No new crypto (rule 18) |
| JSON | `engine/include/okay/Core/Json.hpp` | Strict RFC 8259 reader and writer | **Reuse** |
| Hardware detection | `okay::hw`: `engine/src/Platform/Hardware.cpp`, `HardwareModel.cpp`, `HardwareGpu.cpp` | CPU, memory, OS, storage, GPU | **Reuse.** The three files build on their own; target `okayinstall_hw` |
| Protected secrets | `okay::account::detail::WriteSecretFile` (DPAPI on Windows, mode 0600 elsewhere), `shared/SavedSecret.hpp` (#1467, #1469) | Saves a secret for the current user | **Reuse if ever needed.** The installer stores no secrets. Signing keys never go near it |
| Atomic writes | `okay::account::detail::WriteFileAtomic` (`AccountDetail.hpp`) | Temp file and rename, no fsync | **Not reused.** A journal must be on the disk before the next step, so the core has `WriteDurable` (fsync file, rename, fsync folder) |
| Crash recovery | `engine/include/okay/Core/Recovery.hpp` (editor autosave), `shared/CrashHandler.hpp` | Documents and crash reports | **Not related.** The core has its own journal |
| Game export and build profiles | `editor/BuildGame.cpp`, `engine/src/Core/BuildPipeline.cpp`, `editor/BuildSettings*` | Builds a game folder or zip; a build report lists every shipped file | **Reuse, stage 4.** The report's file list becomes the game installer's manifest. The Build window belongs to the coordinator's lane: stage 4 needs an `Agree:` |
| SDK detection | `platform/xbox_uwp/XboxSdkCheck.hpp`, `XboxSdkProbe.hpp`, `XboxVswhereJson.hpp`, `scripts/xbox-check-sdk.ps1`; `tools/okay-cli/Engine.cpp` | Finds Visual Studio (vswhere), the Windows SDK, MakeAppx and SignTool from documented folder layouts; tested with fake folders | **Reuse, stage 5.** The SDK manager reads these. No Android code exists on main; it is `claude/mobile-1`'s |
| Folder helpers | `shared/ProjectDelete.hpp` (`Normalized`, `IsSameOrInside`), `shared/ProjectVersion.hpp` (`CompareVersions`) | The launcher's "is this inside that" and version comparison | **Reuse** (the core includes them) |
| Earlier install audit | `docs/release/install.md` (24 findings, decisions D1 to D11) | Setup and uninstall problems found on 2026-11-15 | **Input.** The core fixes finding 5 (a half-written folder) and finding 11 (uninstall leaves things or deletes too much) by design |

What is missing today: a journal for installs, crash recovery for installs, components, system-wide installs, repair and
modify in Setup, an index of installs, a preflight, a pause that survives a restart, an installer builder for games, and
an SDK manager.

`python3 scripts/find_existing.py installer install manifest rollback journal` was started but was stopped after 30
minutes (it also scans open branches). The audit above was done by hand with `grep` instead.

## 3. Architecture

```
installer/
  core/          the installation core: a library, no engine / launcher / editor link   (stage 1, built)
  windows/       Windows-only steps: Apps & features, shortcuts, elevation, WinHTTP, Restart Manager   (stage 2, built)
  app/           OkayInstaller.exe: the window (OkayUI) and the command line   (stage 3, built)
  sdk/           the SDK manager: providers that detect and point to SDKs   (stage 5, built)
editor/          the installer builder page in Build Settings   (stage 4, with the Build window's owner)
```

- **The core** (`installer/core`, `okayinstall::`) knows manifests, records, plans, the journal, safe paths, detection,
  preflight and downloads. It uses only the C++17 library, the OS, and header-only files the engine already has
  (SHA-256, JSON, string helpers, our HTTP client on Linux) plus two `shared/` headers. The test
  `installer_core_no_engine` fails if anything else is included.
- **Platform backends** are behind `okayinstall::Platform` (where programs go per scope, forbidden folders, rights, a
  lock) and behind custom transaction steps (`OpKind::Custom` with a registered handler). Windows is written now
  (known folders, token elevation); Linux uses XDG and `/opt`. macOS is prepared (the same POSIX code; its folders are
  added when macOS is un-parked, rule 14).
- **The installer app** (stage 3) is a small program on OkayUI, our own UI toolkit. Beginners see five pages: Welcome,
  Where, What, Installing, Done. "Advanced" shows scope, components, channel, the log and the command line it would run.
- **The installer builder** (stage 4) is a page in the editor's Build Settings. It writes a branded installer config
  and pairs it with the same installer program.
- **The SDK manager** (stage 5) is a list of providers. Each detects one SDK and says what is missing. Installing an SDK
  always goes through its official source.

## 4. Stages

Each stage lists what it delivers, its tests, and what needs something from outside. Nothing is "done" until built and
tested; "unverified" means not run on the platform it is for.

### Stage 1: the installation core (this branch, built)

- **Delivers:** install manifest (schema 1 read, schema 2 written), install record; plans and transactions with a
  journal (roll back on failure; roll back or resume after a crash or power cut); install, repair, modify, update,
  uninstall; detection of installs per user and system-wide, side by side, unfinished, missing, damaged, and old Setup
  installs by their files; preflight (space, OS, 64-bit, memory, threads through `okay::hw`); safe-path rules; an
  install log; resumable downloads with pause, resume and retry, and a SHA-256 check with the engine's hash.
- **Tests:** `installer_core`, `installer_download`, `installer_core_no_engine` (details in section 10).
- **Needs external:** nothing. The Windows backend compiles and links with MinGW but was never run on Windows.
- **Covers request sections:** 1 (core parts), 3 (all but signature checks), 4 (side by side, channels, no forced
  upgrade, updates in place, user files kept), 6 (safe paths, elevation only when needed), 7 (independent core, backends).

### Stage 2: the Windows backend (branch `claude2/okayinstaller-2`, built; details in section 10b)

- **Delivers:** Apps & features entries (`HKCU` or `HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\<id>`,
  RegCreateKeyExW / RegSetValueExW, with `NoModify` and `NoRepair` off so Windows' Modify and Repair buttons work) as
  custom steps with undo; Start menu and desktop shortcuts (IShellLinkW and IPersistFile) as custom steps; asking for
  administrator rights only for an all-users install (the installer manifest says `asInvoker`; ShellExecuteExW with
  the `runas` verb starts an elevated copy for that one job); the WinHTTP transfer with Range; finding programs that
  hold files (Restart Manager: RmStartSession, RmRegisterResources, RmGetList) and asking to close them; reading the
  NSIS Setup's registry keys and taking its install over; checking an executable's Authenticode signature with
  WinVerifyTrust before it is run.
- **Tests:** the custom steps against a fake registry and a fake shell on Linux; MinGW compile; the core test made
  portable so the nightly `windows-tests.yml` runs it on a real Windows machine.
- **Needs external:** a Windows PC run by the owner for the registry, shortcuts and the UAC prompt (the nightly job has
  no UAC prompt). Signature checks need signed files to check (section 9).
- **Done (2026-11-30):** everything in "Delivers", with two changes found while building it: `NoRepair` is 1 (Windows
  only shows its own Repair button for Windows Installer packages; Repair is on our Modify page), and the "core test
  made portable for the nightly Windows job" is not done (follow-up 4). Tests: `installer_windows` (Linux), the probe
  under Wine and okay-winrun (section 10b).

### Stage 3: the installer program, and NSIS replaced

- **Delivers:** `OkayInstaller.exe` on OkayUI (Welcome, Where, What, Installing, Done; Advanced); per-user (default) or
  for everyone; component choice; Repair, Modify and Uninstall from Apps & features; unattended use from the command line
  (`--quiet`, `--root`, `--scope user|system`, `--components a,b`, `--channel`, `--log <file>`, `--repair`,
  `--modify`, `--uninstall`, `--accept-license`, documented exit codes); online installers (read the signed
  `versions.json`, then download) and offline installers (the payload next to or inside the program); a pause button;
  the launcher's Versions page and Verify files moved onto the core; `install_manifest.py` writes schema 2.
- **Tests:** the command-line parser; a headless OkayUI run of the pages (the launcher's golden-image tests are the
  pattern); a full offline install and uninstall of a fake release on Linux; under Wine if the owner allows it, else the
  nightly Windows job.
- **Needs external:** the owner's code-signing certificate to sign `OkayInstaller.exe` (unsigned it works but SmartScreen
  warns); a Windows run by the owner.
- **Done (2026-11-30, branch `claude2/okayinstaller-3`; details in [okayinstaller_app.md](okayinstaller_app.md)):** the
  program with its window on OkayUI (Recovery, Welcome, Options, Licence, Maintenance, Modify, Uninstall, Progress with
  pause / resume / cancel, Done, Error); per-user or for everyone (the elevated copy only then); components with sizes;
  shortcuts; channels (stable = latest, lts, beta = latest until the server has one, experimental = dev); Modify, Repair,
  Verify, Update (offered, never forced), Uninstall keeping the person's files, another version side by side; crash
  recovery at start (finish or undo); the command line with exit codes 0 to 12 (`--dir` is the plan's `--root`, both
  work; `--scope machine` is `system`); offline installers (our OKPK container appended to the program, or next to it)
  and online installs (each file downloaded and checked); `scripts/okayinstaller_pack.py` writes the schema 2 manifest and
  the container; `scripts/build-windows-dist.sh` makes `OkayInstaller.exe` and `OkaySpace-Offline-Installer.exe` next to
  the NSIS Setup. Tests: `installer_app`, `installer_app_ui`, `installer_program_e2e` on Linux; MinGW `-Wall -Wextra`;
  the command line under Wine.
- **Not done in stage 3:** NSIS is not replaced (owner approval; section 7); the online installer cannot install the real
  release yet (the server publishes no file tree or payload) and does not read the signed `versions.json`; the launcher's
  Verify files and Versions page are not on the core yet (follow-ups 2 and 3); `install_manifest.py` still writes schema 1
  for the release (the launcher reads only that), the schema 2 manifest is the packer's.

### Stage 4: the installer builder in the editor

- **Delivers:** a page in Build Settings: product name, logo, background, colours, description, licence text, which
  components (from the build report's file list), online or offline, the default folder and scope, and the unattended
  command line. It writes the game's installer (the same program plus a branded config and the payload).
- **Tests:** the config's validation and round trip; a built game installer installs and uninstalls on Linux; the
  editor page model tested like the other Build Settings pages.
- **Needs external:** an `Agree:` from the Build window's owner (the coordinator's lane); the game developer's own
  certificate to sign their installer (optional; documented, never stored by us).
- **Done (2026-11-30, branch `claude2/okayinstaller-4`; details in [okayinstaller_app.md](okayinstaller_app.md) section 10):**
  not a page in Build Settings but its own window, **File > Game Installer...** (`editor/InstallerBuilderPanel.cpp`), because
  the Build window is the coordinator's (claimed for Android on #422): the editor's whole hook is one menu item and one draw
  call (`editor/InstallerBuilderHook.hpp`). The settings are saved with the project (`ProjectSettings/installer.json`):
  name, publisher, version, description, logo, background, accent and header colours, licence text or file, the default
  folder name and scope, optional components (groups of exported files by folder or pattern), shortcuts, offline and / or
  online (an address the developer hosts, the manifest pinned). A live preview draws the installer's Welcome page with the
  installer program's own code (`installer/app/ui/BrandLook.cpp`). "Build installer" makes `<Game>-Setup.exe` (stage 3's
  program with the game appended in the same OKPK container; `installer/app/src/GameInstaller.cpp`, C++, no Python at run
  time) and optionally `<Game>-Setup-Online.exe` plus the `online/` tree to upload. The program reads a branding block
  (`installer-branding.json` and two PNGs) from its payload or from beside it and shows the game's name, logo, background
  and colours; without one it keeps the plain look. The produced Setup takes stage 3's command line unchanged. Pictures must
  be PNGs the engine's decoder reads; anything else is refused with a plain sentence. Also fixed on the way: a container
  appended to a program is still found after the program is signed with Authenticode (the certificate table moves the
  trailer), and the maintenance copy of a signed Setup drops its now broken signature entry.
- **Not done in stage 4:** the Setup's icon and version resource are still OkayInstaller's (changing a PE's resources
  needs our own resource writer); the build does not run by itself after each export (one more call in the Build window,
  listed for its owner); signing (the developer's certificate); `okay-game-installer` is not shipped in the release yet.

### Stage 5: the SDK manager

- **Delivers:** platform choice (Windows, Web, Android, Xbox Developer Mode); detection of the Windows SDK and Visual
  Studio (the existing Xbox checks), the .NET SDK (okay-cli's check) and the Android SDK and NDK through the mobile
  seam (section 8); missing, too old and incompatible shown with one plain sentence each; "Get it" opens or downloads from
  the official source only after its licence is shown and accepted.
- **Tests:** every provider with fake folders and fake command output on Linux.
- **Needs external:** the SDKs themselves (installed by the person, from their vendors); Microsoft GDK only if the owner
  asks (section 6). Remote macOS builds for iOS are parked: the owner said on 2026-11-30 there is no iOS export.
- **Done (2026-11-30, branch `claude2/okayinstaller-5`; details in [okayinstaller_app.md](okayinstaller_app.md) section
  11):** the `okayinstall::sdk::Provider` interface and a registry of providers (`installer/sdk`); detection of the Windows
  SDK (the registry's Installed Roots and the folders, every version), Visual Studio and the Build Tools with their MSVC
  toolset (vswhere's JSON through `XboxVswhereJson.hpp`, reused), MinGW-w64 GCC on PATH, Emscripten (the Web target needs
  it), and the Microsoft GDK as "detected / not detected" only; one table of minimum versions; the mobile seam's reader
  (`sdks.json`, section 8); the platform choice (Windows, Web, Xbox, Android) saved per person; a "Development tools" page in
  `OkayInstaller.exe` (beginner view and details); `OkayInstaller --sdks [--json] [--details] [--targets ...]`. "Get it"
  only opens the vendor's page. Tests: `installer_sdk`, `installer_sdks_cli`, additions to `installer_app` and
  `installer_app_ui`; MinGW `-Wall -Wextra`; `--sdks` under Wine.
- **Changed from the first plan:** "Get it" never downloads, and no licence acceptance is recorded (section 6, owner's brief
  2026-11-30). The .NET SDK (okay-cli's check) is not a provider yet, and the editor has no "Tools check" yet (follow-ups 10
  and 11).

### Stage 6: hardening

- **Delivers:** fuzzing of the manifest, record and journal readers; a soak test (thousands of crash points over a large
  install); a code-signature check of downloads where the publisher signs them; the owner's real-PC runs.
- **Tests:** fuzz targets under ASan and UBSan; the soak test.
- **Needs external:** the owner's PC; signed releases.
- **Done (2026-11-30, branch `claude2/okayinstaller-6`; details in section 10c):** one check and one repair: the launcher's
  Verify files reads the list, checks and repairs through the core (`okayinstall::CheckFiles` and `RepairFiles`, journaled per
  file, crash recovery included), and the Versions page installs and keeps editor versions through core transactions with an
  install record each (follow-ups 2 and 3); fuzzing of the manifest, record, list of installs, journal, OKPK container and
  `sdks.json`; a soak test of install, update, modify, repair and uninstall with random crashes; long paths and unusual
  names; every core, app and SDK test under ASan and UBSan. Four bugs found and fixed, each with a test that failed first.
  Not done: the code-signature check of downloads (needs signed releases) and the owner's real-PC runs.

### Stage 7: long paths, a damaged journal, recovery at launcher start

- **Delivers:** stage 6's follow-ups 12, 13 and 14 (section 10d): paths over 260 characters on Windows through the core's
  own extended-length form and the programs' `longPathAware` manifest entry; an explicit, safe way out of a journal damaged
  beyond reading ("Set the damaged journal aside and check all files"); recovery of cut-off version installs at launcher
  start, off the UI thread, with no list showing a half-installed version.
- **Done (2026-11-30, branch `claude2/okayinstaller-7`):** all three, with tests on Linux (also under ASan and UBSan).
  Not run on Windows: the `\\?\` form, the manifest entry and the directory rename (`MoveFileExW` on a folder) are unverified there.

### Stage 8: long paths outside the core

- **Delivers:** follow-up 15 (section 10e): the Windows backend, the OkayInstaller program and the launcher's own file code
  (Verify files, the Versions page, the self-updater) make every file call through the same long-path helper as the core,
  and keep the ordinary form wherever a path is stored for, or handed to, another program.
- **Done (2026-11-30, branch `claude2/okayinstaller-8`):** with tests on Linux, including install, update, repair and
  uninstall with shortcuts and the Apps & features entry, the program's jobs, Verify files and a Versions install under folders
  of more than 300 characters. Not run on Windows.

## 5. Security

- **Hashes.** No file is installed without a SHA-256 from the manifest. Staged files are hashed again before the move,
  downloads are hashed by the core even when the transport already checked them, and a mismatch is deleted, never kept.
- **Our update signing.** An online installer trusts a release list only as the launcher does: `versions.json` signed
  with ed25519 (`shared/UpdateSignature.hpp`, libsodium, rule 18) and the manifest's SHA-256 listed in it. No new
  crypto; `okay::crypto` stays off.
- **Code signing.** We check Authenticode signatures with the OS (WinVerifyTrust, stage 2), never with our own parser.
  We sign our programs with the owner's certificate (SignTool, rule 24d) once the owner provides it. macOS notarisation
  is the owner's, later (rule 14).
- **Elevation only when needed.** A per-user install never asks for administrator rights; the core refuses a per-user
  folder that would need them. An all-users install says it needs them (`needsElevation`) and stage 2 asks once, for that
  job only.
- **Safe paths.** Manifest paths: relative, no `..`, no drive letters, no streams, no reserved device names, no
  characters Windows cannot store, not our own folder. When joined to the install folder, no part may be a link. The
  install folder: absolute, no `..`, not a drive root, not the home, Program Files, Desktop or Documents folder itself,
  not in or below the Windows folder or `/usr`, `/etc` and the like, not through a link that leads into one of those.
- **Only our files.** Repair, update and uninstall only touch files the install record lists. Projects, saves,
  settings and anything else the person made are never written, moved or deleted. Uninstall lists what it kept.
- **Unauthorised changes.** Repair finds every changed file by its SHA-256. A lock stops two installers working on one
  install at once.
- **OS protections.** We never turn off or work around Windows Defender, SmartScreen, UAC, code integrity, Gatekeeper
  or SIP. We never ask the person to.
- **Drivers.** OkayInstaller installs no drivers. If a component ever needs one (the OkayInput driver), it is only
  shipped signed through Microsoft's process (attestation signing), and never in test-signing mode.
- **Logs.** No secrets: addresses are logged without their query part.

## 6. Licensing and SDKs

- **OkayInstaller never downloads, redistributes or installs a Microsoft SDK (or any other SDK) itself.** The person
  installs it from the vendor, under the vendor's licence. The SDK manager only detects what is there; its "Get it" button
  opens the vendor's official page in the browser, next to a link to the vendor's licence, and records nothing (stage 5,
  2026-11-30). This replaces the first plan's "download after the licence is accepted, and record the acceptance".
- Every SDK comes from its official source and with its own licence.
- We redistribute nothing proprietary: no Android SDK, NDK, Windows SDK, GDK or Visual Studio files in our installer,
  our repository or our releases.
- The Windows SDK and Visual Studio tools only through Microsoft's official channels (rule 24d). The Microsoft GDK only
  through Microsoft and only if the owner approves (rule 24d says no GDK without asking). Until then the SDK manager shows the
  GDK only as "detected" or "not detected", with its official page, and nothing more.
- Android SDK and NDK: the mobile lane fetches them as build tools (`claude/mobile-android-1`); OkayInstaller only
  detects them and points to them (section 8).
- Our own installer code is ours (rule 19a). Branded game installers carry the developer's licence text, which they
  supply.

## 7. Replacing NSIS

NSIS is third-party build tooling, so it is replaced by our own installer, following `docs/status/own_code_roadmap.md`:

1. **Seam:** `release.yml` builds `OkaySpace-Setup.exe` in one step. Stage 3 adds a step that builds the same file from
   OkayInstaller, chosen by one switch.
2. **Ours, side by side:** OkayInstaller's Setup is built and tested next to the NSIS one. Rule 17 says new parts ship
   on; for the one file every new player runs first, the NSIS Setup stays the published one until the owner says so.
   That is the safe default picked here (section 11).
3. **Criteria:** fresh install, update over an NSIS install, update over an unzipped copy, uninstall, silent install,
   a path with spaces and non-ASCII letters, a full disk, programs still running: all pass on a Windows PC, plus the
   automated tests.
4. **Flip** with the owner's approval, then **delete** the NSIS script and the `makensis` step one release later.

## 8. The SDK seam with the mobile work (coordinate with claude/mobile-1)

Mobile belongs to the other lane (owner decision 2026-11-30; issue #422, claim `claude/mobile-1`, with
`claude/mobile-android-1` for the Android toolchain). OkayInstaller writes no Android or iOS toolchain code. It only
detects and points to what the mobile work installs and configures. The seam (stage 5; to be agreed on #422):

```
namespace okayinstall::sdk {
enum class State { Found, Missing, TooOld, Incompatible };
struct Sdk {
    std::string id;            // "android-sdk", "android-ndk", "windows-sdk", "visual-studio", "dotnet-sdk"
    std::string name, version; // shown to people
    std::string path;          // where it is ("" when missing)
    State state;
    std::string note;          // one plain sentence
    std::string licenceUrl;    // the vendor's licence page
    std::string getUrl;        // the vendor's official download page
};
struct Provider {              // one per SDK family; the mobile lane owns the Android one
    virtual ~Provider() = default;
    virtual std::vector<Sdk> Detect() const = 0;
};
}
```

The mobile lane already plans to keep its tool paths in its own settings. The simplest shared point is a small file,
`<user data>/OkaySpace/sdks.json`, written by the mobile tools when they install or find the Android SDK and NDK, and
read by OkayInstaller's Android provider. The format is theirs to define; we read it. Until they agree, stage 5 shows
"Android: managed by the Android tools" and nothing more.

**Status: pending Agree from claude/mobile-1.** Stage 5 built the reader behind the Provider interface for a minimal,
versioned format (version 1, documented in [okayinstaller_app.md](okayinstaller_app.md) section 11 and in
`installer/sdk/include/okayinstall/sdk/MobileSeam.hpp`). A missing file, a damaged one, or any other format version is shown as
"Managed by the Android tools", never guessed at. OkayInstaller writes no Android, NDK or iOS code and never writes the file.
One field was added to `Sdk` for this, `managedBy` ("android-tools" when the state is not ours to judge); it is part of what
claude/mobile-1 is asked to agree.

## 9. What needs something from outside

| Item | Needs |
|---|---|
| Signing `OkayInstaller.exe` and Setup so SmartScreen does not warn | The owner's code-signing certificate (an EV certificate builds reputation fastest), as a GitHub secret |
| Signing a game's `<Game>-Setup.exe` (stage 4) | The game developer's own certificate, used by them with signtool after the build (never stored by us) |
| Checking signatures of what we download (WinVerifyTrust) | Signed files to check, so the certificate above |
| All-users installs, the UAC prompt, Apps & features, shortcuts | A run on a real Windows PC by the owner |
| Any driver (none planned) | Microsoft attestation signing, Hardware Dev Center account |
| Microsoft GDK | The owner's approval and Microsoft's own channel |
| Android SDK and NDK | Installed by the person or the mobile tools from Google |
| Remote macOS builds for iOS | A Mac and Apple's developer programme; parked (no iOS export, owner 2026-11-30) |
| macOS installers | Apple signing and notarisation (owner's, later, rule 14) |

## 10. Stage 1 in detail

### Files

| File | What it is | Written from |
|---|---|---|
| `installer/core/include/okayinstall/Common.hpp`, `src/Common.cpp` | hex, file SHA-256, sizes, time, random names | C++17; the engine's SHA-256 (FIPS 180-4) |
| `Manifest.hpp`, `src/Manifest.cpp` | manifest and record; schema 1 and 2; validation | our design; schema 1 is `scripts/install_manifest.py`'s |
| `SafePath.hpp`, `src/SafePath.cpp` | relative paths, `ResolveInside`, `CheckTarget` | Microsoft "Naming Files, Paths, and Namespaces"; POSIX lstat(2) |
| `Platform.hpp`, `src/Platform.cpp` | the backends and the lock | Microsoft SHGetKnownFolderPath, KNOWNFOLDERID, GetTokenInformation(TokenElevation), CreateFileW; XDG Base Directory spec, FHS, access(2), flock(2) |
| `Durable.hpp`, `src/Durable.cpp` | durable writes and moves | POSIX open/write/fsync/rename; Microsoft CreateFileW, FlushFileBuffers, MoveFileExW |
| `Transaction.hpp`, `src/Transaction.cpp` | plans, journal, apply, roll back, recover | our design from the general write-ahead idea |
| `Operations.hpp`, `src/Operations.cpp` | install, repair, modify, update, uninstall, recover all | our design |
| `Detect.hpp`, `src/Detect.cpp` | the list of installs and detection | our design |
| `Preflight.hpp`, `src/Preflight.cpp` | free space and system checks | std::filesystem::space |
| `HardwareFacts.hpp`, `src/HardwareFacts.cpp` | facts from `okay::hw` | a mapping only |
| `InstallLog.hpp`, `src/InstallLog.cpp` | the log | C stdio |
| `Download.hpp`, `src/Download.cpp`, `src/HttpTransfer.cpp` | the queue and the HTTP transfer | our design; RFC 9110 range requests through our own client |
| `tests/test_installer_core.cpp`, `tests/test_installer_download.cpp`, `tests/check_no_engine.cmake` | the tests | ours |

No code was copied, ported or closely followed from any installer or other project (Inno Setup, NSIS, WiX, MSI tools,
Squirrel, Steam, Unreal, Godot or others). IP conflicts: none found.

### The journal, in plain words

Before a change touches anything, its list of steps is written to `<install>/.okayinstall/txn/plan.json` and flushed to
the disk. Before each step, a small `state.json` saying "step N is next" is written the same way (temporary file,
flush, rename, flush the folder). A step that replaces a file first moves the old file into `txn/backup/N`; a step that
creates something new first writes an empty marker `txn/backup/N.none`. So after a crash the recovery always knows what
to put back. Undo is safe to run twice. When all steps are done, the state says "committed", then the backups and the
journal are deleted. One flushed write per step keeps big installs linear.

### Tests and results (2026-11-30, Linux, g++ 13.3)

| Test | What it checks | Result |
|---|---|---|
| `installer_core` | manifest and record round trips; schema 1 read; 14 kinds of bad manifest refused; channel names; selection; safe relative paths; links inside the install; every install-folder rule; durable writes and torn temporary files; the lock; the log hides query strings; install, repair (2 bad files fixed, the person's files untouched), modify (add and remove components, empty folders removed), update (only 3 changed files fetched), going back to an older version, side by side, uninstall (the person's 2 files kept and listed), all-users needing rights; detection (installed, missing, old Setup); preflight blocking a full disk; a tampered payload refused; custom steps undone; **a failure at each of 33 points of an install and 29 points of an update** puts everything back; **a crash at each of those points**, then recovery by roll-back (back to before) and by resume (on to after), then running the change again; a crash in the middle of a roll-back; a failed roll-back finished by the next run; the download queue with a fake transfer (pause, resume, restart, retries with doubling waits, giving up, SHA-256 mismatch, no checksum) and an online install paused and resumed | 1378 checks, 0 failed (also 0 under ASan and UBSan) |
| `installer_download` | our HTTP client against a server on 127.0.0.1: pause half-way, resume with `Range: bytes=N-`; a part left by an earlier run continued by a new queue; two 503 answers then success; a SHA-256 mismatch refused with nothing kept; a 404 fails at once | 15 checks, 0 failed (also under ASan and UBSan) |
| `installer_core_no_engine` | the core includes nothing from the engine but the allowed header-only files (checked to fail when an engine header is added) | passes |

Windows: every core file compiles with MinGW (`x86_64-w64-mingw32-g++-win32`, `-Wall -Wextra`, no warnings), and a
small program using the Windows backend, the durable write, the lock and `okay::hw` links. It was **not run** (no
Windows here, no Wine). Unverified on Windows: known-folder paths, token elevation, the write probe, `MoveFileExW`
durability, the lock, `_wfopen` logs.

What stage 1 does **not** do yet: no installer program or window, no command line, nothing uses the core yet. (The Apps &
features entry, shortcuts, the UAC prompt, the Windows download transfer and the code-signature check are stage 2,
section 10b. The core's own `HttpTransfer()` still answers "not available" on Windows; the Windows transfer is
`okayinstall::win::WinHttpTransfer()`.)

## 10b. Stage 2 in detail

### Files

All under `installer/windows/` (library `okayinstall_windows`, namespace `okayinstall::win`). The `*Win32.cpp` files and
`WinHttpTransfer.cpp` are only built on Windows; everything else is built and tested everywhere.

| File | What it is | Written from |
|---|---|---|
| `Registry.hpp`, `src/Registry.cpp`, `src/RegistryWin32.cpp` | the registry interface, key snapshots, an in-memory registry for tests, the real one | Microsoft: RegCreateKeyExW, RegOpenKeyExW, RegQueryInfoKeyW, RegEnumValueW, RegEnumKeyExW, RegSetValueExW, RegDeleteValueW, RegDeleteKeyExW, "Registry Value Types", "Accessing an Alternate Registry View" |
| `CommandLine.hpp`, `src/CommandLine.cpp` | quoting and splitting Windows command lines | Microsoft: "Parsing C++ command-line arguments", CommandLineToArgvW |
| `AppsEntry.hpp`, `src/AppsEntry.cpp` | the Apps & features entry's values and key | Microsoft: "Uninstall Registry Key" and the app-registration values (DisplayIcon, QuietUninstallString, NoModify, NoRepair) |
| `Shortcuts.hpp`, `src/Shortcuts.cpp`, `src/ShellWin32.cpp` | the shortcut plan, a fake shell, the real Shell Link object | Microsoft: KNOWNFOLDERID, SHGetKnownFolderPath, "Shell Links", IShellLinkW, IPersistFile, CoInitializeEx, "Naming Files, Paths, and Namespaces" |
| `WindowsSteps.hpp`, `src/WindowsSteps.cpp` | the entry and the shortcuts as custom steps of the core's transaction, with undo | our design on the stage 1 journal |
| `Elevation.hpp`, `src/Elevation.cpp`, `src/ElevationWin32.cpp` | when to ask for administrator rights; the elevated relaunch | Microsoft: ShellExecuteExW, SHELLEXECUTEINFOW, WaitForSingleObject, GetExitCodeProcess, system error codes |
| `WinHttp.hpp`, `src/HttpRange.cpp`, `src/WinHttpTransfer.cpp` | range answers, ETags, allowed addresses; the WinHTTP transfer | RFC 9110 (Range, Content-Range, If-Range, 206, 416), RFC 3986; Microsoft's WinHTTP reference |
| `FileLocks.hpp`, `src/FileLocks.cpp`, `src/RestartManagerWin32.cpp` | what a Restart Manager scan means; the scan | Microsoft: RmStartSession, RmRegisterResources, RmGetList, RM_PROCESS_INFO, RM_APP_TYPE, RM_REBOOT_REASON, RmEndSession |
| `Signature.hpp`, `src/Signature.cpp`, `src/SignatureWin32.cpp` | what WinVerifyTrust's answers mean, the policy, the download wrapper; the check | Microsoft: WinVerifyTrust, WINTRUST_DATA, WINTRUST_FILE_INFO, "Verifying the Signature of a PE File", the trust error codes |
| `Takeover.hpp`, `src/Takeover.cpp` | reading the NSIS Setup's keys, the adopt plan, the takeover | our NSIS script (`scripts/okayspace-installer.nsi`, our own file) and the registry pages above |
| `WinText.hpp` | UTF-8 and UTF-16 for the Win32 files | Microsoft: MultiByteToWideChar, WideCharToMultiByte, FormatMessageW |
| `tests/test_installer_windows.cpp` | the Linux tests | ours |
| `probe/okayinstall_winprobe.cpp`, `probe/build_probe.sh`, `probe/range_server.py` | a program that runs the real Win32 calls; its MinGW build; a local range server for the WinHTTP check | ours |

The core got one addition: `Context::platformSteps` (Operations.hpp). It lets a platform add custom steps to a change,
after the files and before the install record, inside the same transaction.

No code was copied, ported or closely followed from NSIS, Inno Setup, WiX, Squirrel, Wine, ReactOS or any other
project. okay-winrun got its own registry, token, `CommandLineToArgvW`, `SHGetKnownFolderPath` and Shell Link object in
a separate commit (`tools/okaywinrun/advapi32.cpp`, `shell32_links.cpp`; [MS-SHLLINK] for the `.lnk` format).

### How the Windows steps undo themselves

The Apps & features entry and the shortcuts are steps in the same journal as the files. Before anything is touched, the
plan saves in each step what undo needs: the entry's key as it is now (there or not, and every value), and for each
shortcut whether a file was already there and where its backup goes (`<install>/.okayinstall/txn/backup/link-*.lnk`).
Apply copies an existing shortcut to that backup (flushed) before replacing or removing it. Undo writes the key back
from the snapshot, and copies the backup back (or removes a shortcut that was not there before). A key that cannot be
put back exactly (it has subkeys or a value type we do not keep) is never changed: the change is refused before it
starts. A shortcut is only removed when it points into this install, so the person's own shortcuts are never touched.

### Taking over the NSIS install, in order

1. Read `HKCU\Software\OkaySpace` (InstallDir) and `HKCU\...\Uninstall\OkaySpace`.
2. Check: both name the same folder (when both are there), it exists, it holds `OkaySpace.exe` and `Tools/OkayEngine.exe`,
   and it has no install record yet. Count files that are right, changed or missing.
3. Install our manifest into that folder: one transaction; only changed or missing files are written (the old ones are
   backed up in the journal); the record, the list of installs, our Apps & features entry and shortcuts are added; the
   person's projects and anything else not in the manifest stay. A failure puts everything back.
4. Only when step 3 succeeded: delete the two NSIS keys and the NSIS `Uninstall.exe` (it would delete our files without
   updating our record). If that fails it is reported; the install is ours either way.

### Tests and results (2026-11-30)

| Where | What ran | Result |
|---|---|---|
| Linux, g++ 13 | `installer_windows`: command-line quoting against Microsoft's examples; registry snapshots; the entry's values and key; the shortcut plan; elevation decisions; range answers, ETags and allowed addresses; Restart Manager answers; signature answers, the policy and the download wrapper; install / update / modify / uninstall with the Windows steps (fake registry and shell); per-user and all-users; side by side; a refused registry and shell; a key that cannot be put back; **a failure and a crash at each of 31 install, 26 update and 26 uninstall points**, with roll-back and resume; NSIS takeovers that work and that fail | 1432 checks, 0 failed |
| Linux | `installer_windows_no_engine`, `installer_core` (unchanged by the hook) | pass; 1378 checks, 0 failed |
| MinGW (`x86_64-w64-mingw32-g++-win32`, `-Wall -Wextra`) | every file of `installer/windows` and the probe, linked statically | no warnings |
| Wine 64-bit (own prefix, `LANG=C.UTF-8`) | the probe, all sections: registry (six value types, non-ASCII), the entry under HKCU (UninstallString split by Wine's `CommandLineToArgvW`), shortcuts through IShellLinkW / IPersistFile, a whole install / failed update rolled back / update / uninstall with the real registry and shell, elevation decision, WinVerifyTrust on the unsigned probe (unsigned) and a text file (not signed), the NSIS takeover, the `runas` relaunch (exit code returned), and WinHTTP against `range_server.py` on 127.0.0.1: paused half-way, resumed from byte 1 503 232 with a 206 answer, a wrong SHA-256 refused, the core's queue on top | 44 checks pass, 1 skipped: the Restart Manager check, because Wine's RmGetList returns an empty list although the file is really held (sharing violation checked) |
| okay-winrun | the probe's cmdline, registry, entry, shortcut, steps, elevation and adopt sections | 34 of 34 pass. Not run there: trust and locks (okay-winrun has no wintrust or Restart Manager), WinHTTP (okay-winrun has no network) |
| okay-winrun and Wine | a `.lnk` written by one and read by the other, both ways | the same target, arguments, folder, icon and description |

**Unverified on real Windows:** all of it. In particular: how Settings and Control Panel show the entry; the UAC prompt
and "No" (Wine has no consent prompt); shortcuts in the real Start menu; the Restart Manager finding a program (Wine
does not implement it); WinVerifyTrust on a signed file and on a tampered one (no signed file exists yet); WinHTTP
through a real proxy and https; the HKLM 64-bit view.

**Not done in stage 2:** nothing uses the backend yet (stage 3: OkayInstaller.exe); Repair does not re-make a missing
shortcut or entry when no file is damaged (it returns "nothing to do" first); the core test is not yet portable for the
nightly Windows job (follow-up 4).

## 10c. Stage 6 in detail

### What moved onto the core (follow-ups 2 and 3)

- **Verify files.** `launcher/InstallVerify.cpp` keeps the launcher's rules (what is user data, where a program lives, what to
  check against, the words) and nothing else. Reading `install-manifest.json` is `okayinstall::ParseManifest` (schema 1 as it is;
  the launcher still refuses any other schema). Checking is `okayinstall::CheckFiles`; repairing is `okayinstall::RepairFiles`
  (`installer/core/include/okayinstall/Verify.hpp`), which fetches each bad file to `<file>.verify-new`, checks its size and
  SHA-256, and puts it in place by one small transaction per file through the journal. The running launcher's old file is kept
  as `OkaySpace.exe.old` by a journaled custom step (`okayinstall.keep-old`), so a crash between the two moves is put back. The
  next Verify files recovers a cut-off repair before it checks (`RecoverFolder`). The install has no record, so the installer's
  folder `.okayinstall` is removed again at the end (`TidyMetaFolder`). The installer program's `--verify` uses `CheckFiles`
  too: one check.
- **The Versions page.** `launcher/VersionsInstall.cpp` (the store, moved out of `VersionsManager.cpp` so the version-list reader
  that the editor and six tests compile stays free of the core): Install and KeepCurrent build a manifest for the version
  (product `okayspace-editor`, the editor last) and run `okayinstall::Install` into `Versions/<v>`, with the launcher's own
  download, URL order, messages and step names (the core's fault points are mapped onto them through `TxnHooks::planned`). Each
  version gets a record, `Versions/<v>/.okayinstall/record.json`, and Verify files checks a version against its record when it
  agrees with `versions.json`. `ListInstalled` skips a version whose journal is open; `CleanStale` rolls it back.
- **Decision: Remove is not journaled.** It renames `Versions/<v>` away in one step and then deletes it, as before. One rename is
  already all-or-nothing; a journaled uninstall would be many steps instead of one, with no added safety.
- **Deleted:** the launcher's own manifest parser, scan, hash loop, swap-based repair (`okay::restart::SwapFile` is no longer used
  by Verify files), and the scratch-folder install of Install and KeepCurrent (`ScratchGuard`).

### Bugs found, each with a test that failed first

1. **A stale backup was put back by a roll-back** (`Transaction.cpp`). When a change's clean-up could not delete a backup (on
   Windows: a file still open), `txn/backup/<N>` stayed. The next change's step N, putting a new file where there was none,
   wrote its "none" marker, and its roll-back found `backup/<N>`, took it for its own and moved the old file over the new one.
   Fixed: `Apply` clears leftovers of a finished change first, and waits (Busy) when they cannot be removed.
   Test: `installer_hardening` TestStaleBackup.
2. **Two names Windows stores as one file were accepted** (`Manifest.cpp`). Duplicates were compared with ASCII lower case only,
   so `Été.txt` and `été.txt` passed. Fixed: `FoldNameCase` (`SafePath.cpp`, written from the Unicode code charts: ASCII,
   Latin-1, Latin Extended-A, Greek, basic Cyrillic, full-width Latin). Test: TestCaseFolding.
3. **An update that only changed such a letter deleted the new file on Windows** (`Operations.cpp`). It planned "put été.txt"
   and "remove Été.txt", which on Windows is the same file. Fixed: the plan's keys use `FoldNameCase`. Test: TestCaseFolding
   (the plan, seen through `TxnHooks::planned`).
4. **The OKPK container accepted the same pair of names** (`Container.cpp`), and found entries with ASCII lower case only.
   Fixed the same way. Test: `installer_fuzz_formats`.

### Tests and results (2026-11-30, Linux, g++ 13.3)

| Test | What it checks | Result |
|---|---|---|
| `installer_hardening` (new) | the four bugs; `CheckFiles` (missing, changed, unreadable, extra, leftovers) and `RepairFiles` (a bad download refused, the kept old file, refused and running files), with a failure and a crash at each of the 14 fault points of a two-file repair, then recovery: each file old or new, never lost; long paths (over 260 characters) and unusual names (spaces, accents, CJK, emoji, punctuation, a 250-character part, 30 folders deep) through install, repair and uninstall, and a 255-character name; fuzzing (3000 manifests and records, 1000 lists of installs, 1000 damaged journals: nothing crashes, nothing outside the folder changes, what is accepted is valid and round-trips); a soak of 400 install / update / modify / repair / uninstall rounds with a crash at a random point and a random recovery, after each the folder exactly one valid state | 13021 checks, 0 failed |
| `installer_fuzz_formats` (new) | 3000 damaged OKPK containers and 3000 with a damaged index (its SHA-256 recomputed so the JSON is reached), hostile trailers at the edges of 64 bits, a 512 MB inflate claim; 9000 damaged `sdks.json` files | 28811 checks, 0 failed |
| `install_verify` | the earlier 169 checks unchanged; a repair cut off half-way then finished by the next one; a step that cannot finish rolled back; an editor version checked against its record (and not when the record disagrees with `versions.json`); schema 1 through the core | 198 checks, 0 failed |
| `launcher_versions` | the earlier checks unchanged (13 named steps, a failure at each); the record; a crash at every journal point of an install, then the Versions page's recovery (rolled back, or finished after the commit), and the same for a kept copy; a copy changed under the copy refused | 15834 checks, 0 failed |
| `installer_core`, `installer_download`, `installer_app`, `installer_windows`, `installer_sdk`, `install_manifest`, `update_security`, `installer_core_no_engine` | unchanged | all pass |
| all of the above under ASan and UBSan (`-fsanitize=address,undefined`, leaks on, halt on error) | | 0 errors, 0 failed |

A longer run under ASan and UBSan (`OKAY_FUZZ_ROUNDS=20000 OKAY_SOAK_ROUNDS=3000`): `installer_hardening` 20000 manifests and
records, 6666 lists of installs, 6666 damaged journals and 3000 soak rounds (1066 of them crashed and recovered), 88900 checks, 0
failed; `installer_fuzz_formats` 20000 rounds each way and 60000 `sdks.json` files, 182628 checks, 0 failed. Most damaged journals
cannot be read at all, and recovery then keeps them and touches nothing (follow-up 13). MinGW
(`x86_64-w64-mingw32-g++-win32 -Wall -Wextra`): every changed launcher and core file and the two launcher tests compile with no
warning. Nothing was run on Windows; the nightly Windows tests (`windows-tests.yml`, not run on pull requests) run `install_verify` and `launcher_versions`, which now run the core's
Windows file code (MoveFileExW, the lock) for the first time.

## 10d. Stage 7 in detail

### Long paths (follow-up 12)

- **What changed.** `installer/core/include/okayinstall/LongPath.hpp`, `src/LongPath.cpp` (new), written from Microsoft's
  "Naming Files, Paths, and Namespaces" and "Maximum Path Length Limitation" pages. `ToExtendedLength` is a pure function:
  `C:\a` or `C:/a` becomes `\\?\C:\a`, `\\server\share\a` becomes `\\?\UNC\server\share\a`, an already prefixed path is
  kept; relative, drive-relative (`C:a`) and rooted-without-drive (`\a`) paths, devices (`\\.\`), `.` and `..` parts, parts
  ending in a dot or space, and NUL are refused. `SysPath` gives the operating system that form on Windows for absolute
  paths of 240 characters or more (after `lexically_normal`); shorter paths are handed over exactly as before, so normal
  installs behave as they did. Every file call of the core goes through it (std::filesystem calls, `CreateFileW`,
  `MoveFileExW`, `_wfopen`, the streams, the payload's destination); `MakeDirs` replaces `create_directories` and makes
  each folder with its own extended path. `PathText` strips the prefix, so no message, log or record ever shows it.
- **The manifest.** `cmake/okayspace.exe.manifest` (shared by OkaySpace.exe, OkayEngine.exe, OkaySpacePlayer.exe,
  OkayInstaller.exe and the other programs through `okay_win_version`) declares `longPathAware`. That only takes effect when
  the PC's own LongPathsEnabled setting is on; we never change that setting. The core does not depend on it.
- **Not covered:** the Windows backend (`installer/windows`: shortcuts, Apps & features, elevation) and the launcher's own
  file code outside the core still use ordinary paths; with the system setting on, the manifest covers them.

### A journal damaged beyond reading (follow-up 13)

- **The state.** `InspectJournal` (Transaction.hpp) reads the journal without changing anything: damaged means the plan or
  the state cannot be parsed, is larger than any journal we write, is not a file, names an unsafe path, belongs to another
  change, or a state says "in the middle" without its plan. A file that cannot be read right now (a lock, a permission) is
  not called damaged. `Recover` sets `RecoverResult::damaged` and the file; `OpReport` and Detect's `Installation` carry it.
- **The way out, always explicit.** `SetAsideDamagedJournal` takes the folder's lock, refuses a readable journal, writes a
  "full check owed" marker (`.okayinstall/full-check-owed`), then renames the whole `txn` folder (plan, state, backups) to
  `.okayinstall/txn-<UTC date and time>.damaged` in one step. Nothing is ever deleted or undone from it. Then every file is
  checked against the manifest or record and the bad ones repaired; `ClearFullCheckOwed` removes the marker only when that
  check was complete. A crash before the rename leaves the damaged journal (asking again works); after it, the marker says
  the check is still owed. An uninstall keeps set-aside journals; only the person deletes them.
- **Where the person finds it.** The launcher's Verify files says the journal is damaged, with its path, and offers "Set the
  damaged journal aside and check all files" (the repair then starts by itself); a version folder in that state is shown on
  the Versions page under "Needs a full check". OkayInstaller: the Recovery page (Finish and Undo are replaced by the
  button), the Maintenance page, and `--repair --set-aside-damaged-journal`; any other action on such a folder ends with
  exit code 13 and the command to run.

### Recovery at launcher start (follow-up 14)

- `okayversionsui::BeginStartupRecovery` runs before the first frame. `CutOffInstalls` costs one file check per version
  folder; when none has a journal (the usual case) nothing else happens. Otherwise `RecoverCutOffInstalls` (the second half
  of `CleanStale`, moved out) runs on an `okay::thr` worker thread; `Tick` collects it, and the page's own clean-up waits for
  it. Meanwhile, and always, `okayver::InstalledVersions` (which the editor's "Open with" and every launcher list read) skips a
  folder with an open journal or an owed full check (`okayver::HasOpenChange`, header-only; the test checks its file names
  against the core's).

### Tests and results (2026-11-30, Linux, g++ 13.3)

| Test | What it checks | Result |
|---|---|---|
| `installer_hardening` | stage 6's checks, plus: the extended form (drive, UNC, mixed slashes, already prefixed, 19 refusals, back again); `MakeDirs`; install, check, repair with and without a record, a crash during a repair and its recovery, and uninstall under a folder of more than 300 characters (files over 450); damaged plans and states, an unsafe path, a state without its plan; nothing touched by Recover, Repair, Update or RecoverFolder; the set-aside with a failure and a crash at each of its three points, then the full repair; a held lock; two set-asides in one second; every fuzzed journal that recovery keeps is either damaged and set aside, or refused | 16957 checks, 0 failed |
| `installer_app` | the option and exit 13; Repair, Verify, Update and Recover on a damaged journal (exit 13, the path, nothing changed); the Recovery page's button; a crash at each set-aside point, then the job again; files back to the record's version, the person's file kept, the journal kept | 398 checks, 0 failed |
| `launcher_versions` | a cut-off version is never listed by `okayver::InstalledVersions` (6 checks failed before the fix), the recovery at start on its thread for half of the crash points, no thread when nothing is cut off, a damaged version folder left alone and listed by `VersionsNeedingCheck` until its check | 15905 checks, 0 failed |

## 10e. Stage 8 in detail

### One helper for every program

- `shared/LongPathForm.hpp` (new, header-only, namespace `okaylongpath`) holds the stage 7 code, moved, so the editor and
  the launcher's header-only updater can use it without linking the core; `installer/core/src/LongPath.cpp` is now the core's
  names for it (one implementation, one threshold). New pure decisions: `ExtendedIfLong` (what `SysPath` does to an absolute,
  normalised Windows path), `PlainPath` (the ordinary form), `WindowsLength` and `PastMaxPath` (a path's length in UTF-16
  units, as Windows counts it, on every OS, so the decision is tested on Linux).
- Two kinds of places. A **file call** (std::filesystem, the file streams, `_wfopen`, `MoveFileExW`, `CopyFileOver`, the
  `.lnk` file's `IPersistFile::Save` and `Load`, the file `WinVerifyTrust` opens, a download's destination) gets `SysPath`.
  A **path kept for, or handed to, another program** gets `PlainPath`, never the `\\?\` form.
- Written from Microsoft's "Naming Files, Paths, and Namespaces", "Maximum Path Length Limitation" and the API pages named in
  each file's header; our own code. Those pages were not re-read in this session (learn.microsoft.com is not reachable from
  here); the limits below are stated as those pages describe them, and none was tried on Windows.

### A bug in stage 7 found here: folder walks past MAX_PATH listed the wrong folder

- **What.** MinGW's `std::filesystem` lists a folder through the C runtime's `_wopendir`, which first makes the path absolute
  in a buffer of MAX_PATH characters. A longer path, even in the `\\?\` form, does not fit. Under Wine, the probe below
  showed `directory_iterator` on such a path listing the **current folder** instead, and `remove_all` on it hung while it
  walked that folder. So stage 7's core, which walked and removed folders with `directory_iterator(SysPath(...))` and
  `remove_all(SysPath(...))`, could have walked (and removed from) the wrong folder for an install folder over 260
  characters. Under Wine, an install there hung when the journal was cleaned up. Paths under 260 characters were never
  affected, and our Linux tests could not see it (Linux has no such limit).
- **Fix.** `okaylongpath::ListDir`, `WalkTree`, `IsEmptyDir` and `RemoveAll` (in `LongPathForm.hpp`). On Windows they list
  with `_wfindfirst64` on the `\\?\` form, which hands the pattern to FindFirstFileW as it is. Each child's path is built from
  the folder's ordinary path. A link or junction (reparse point) is never followed. Every folder walk and tree removal in the
  core, the program and the launcher now uses them; no `directory_iterator`, `recursive_directory_iterator`, `remove_all` or
  `is_empty` is given a long path any more. Tried under Wine with a small program first (in an empty folder, so a wrong
  listing could not touch anything), then through the probe.

### What moved onto the helper

- **Windows backend** (`installer/windows/src/`): the shortcut step (the `.lnk` exists, is backed up, removed, saved and
  loaded through `SysPath`), the WinHTTP transfer (`.part`, `.etag`, `_wfopen`, the final `MoveFileExW`), the signature
  wrapper's removal and `WinVerifyTrust`'s file, the NSIS takeover's checks and its removal of `Uninstall.exe`, the lock
  check's file list.
- **OkayInstaller program** (`installer/app/src/`): the OKPK container (open, extract, write, rename), payload folders and
  the copy of a fetched payload, the game installer builder (its walk of the export folder now lists `SysPath(folder)` and takes
  names relative to it), the job's clean-up and the maintenance copy. `SelfExecutable` returns the ordinary form.
- **Launcher**: `VersionsInstall.cpp` (the install marker, sizes, copies, the walks of the Versions folder, removal),
  `VersionsManager.cpp` (`VerifyFile`, the kept editor), `VersionsNet.cpp` (the download's folder and file),
  `VerifyFilesJob.cpp` and `InstallVerify.cpp`, `UpdaterCore.hpp` (stage, commit, put back), `shared/AppRestart.hpp`
  (`SwapFile`, also used by the editor's updater), `shared/SelfUpdate.hpp` (the state file and the rollback),
  `shared/UpdateGuard.hpp`, `shared/ProjectVersion.hpp` (`IsInstalled`, `HasOpenChange`, `InstalledVersions`).

### Places that stay in the ordinary form, and why

| Place | What is stored or passed | Why not `\\?\` |
|---|---|---|
| Apps & features entry (`InstallLocation`, `DisplayIcon`, `UninstallString`, `ModifyPath`) | the ordinary path (`PlainPath`) | Windows' Apps & features and Explorer read the value and use it as it is; the prefix is for the file functions, and the "Maximum Path Length Limitation" page warns that the shell may not handle paths the file functions can make |
| Inside a `.lnk`: target, working folder, icon (`StoredLinkSpec`) | the ordinary path | the shell reads them back and opens them; Microsoft's IShellLinkW pages size these fields by MAX_PATH |
| `ShellExecuteExW` (the "runas" restart for administrator rights) | the program path as given | a shell function, not one of the file functions the prefix is documented for |
| Restart Manager (`RmRegisterResources`) | the ordinary file names | its page asks for full file names and does not name the prefix; if it refuses one, the lock check reports "could not check" and the change still stops and rolls back on a file in use |
| Starting a program (`CreateProcessW` in `launcher/VersionsNet.cpp`, the editor and player starts in `launcher/main.cpp`, `shared/AppRestart.hpp`) | unchanged | not changed in this stage: the current folder and the program path of a new process are not among the file calls this stage covers (follow-up 16) |

**Shortcuts past MAX_PATH are not made.** Under Wine, a shell link given a target of 369 characters saved without an error
but read back one stray character, so the shortcut would point nowhere and the uninstall could not tell it was ours.
okay-winrun keeps the whole target, but that says nothing about Windows. The safe default: a shortcut whose target or
working folder is 260 characters or longer is not made, and the change's log says so, naming the program to start
(`PlanWindowsSteps` notes, written by `AttachWindowsSteps`). The Apps & features entry is still written; its step says which
values are 260 characters or longer and that Windows opens them only with long paths turned on (`EntryValuesPastMaxPath`).
Nothing here changes any Windows setting or asks for administrator rights.

**WinVerifyTrust.** It is given the `\\?\` form (it opens the file itself). Under Wine it answered ERROR_INVALID_PARAMETER
(0x57) for a file past MAX_PATH. That is read as "the signature could not be checked", which the policy treats as invalid, so
a download that needs the check is refused there (the safe side). With the prefix on a short path Wine answers normally.
okay-winrun answers "unsigned". Unverified on Windows.

### Tests and results (2026-11-30, Linux, g++ 13.3; Wine; okay-winrun)

| Test | Result |
|---|---|
| `installer_hardening` (the shared decisions added) | 16975 checks, 0 failed |
| `installer_windows` (`TestLongPaths` added) | 1463 checks, 0 failed |
| `installer_app` (`TestLongFolders` added) | 410 checks, 0 failed |
| `install_verify`, `launcher_versions` (a long-folder block each) | 271 and 15914 checks, 0 failed |
| `installer_core`, `installer_download`, `installer_sdk`, `installer_fuzz_formats`, `self_update`, `update_signature`, `update_security`, `dev_channel`, both include checks | all pass (15 of 15 ctest tests) |
| the probe under Wine (own prefix, `LANG=C.UTF-8`), all sections plus the new `longpath` section | 47 passed, 0 failed |
| the probe under okay-winrun, all sections | 47 passed, 1 failed: `locks` (okay-winrun does not keep a file shared between two processes; not touched by this stage) |

Not run (they need the full engine build, which did not fit on the disk here): `installer_app_ui`, `installer_brand_ui`,
`okayui_port_versions`, `installer_program_e2e`, `installer_game`, `installer_game_e2e`, `installer_builder_model`,
`installer_sdks_cli`, `installer_program_window_starts`. New checks: `installer_hardening` (the shared decisions),
`installer_windows` (`TestLongPaths`: what a shortcut and the entry store, which values are past MAX_PATH, the five step notes,
install / update / repair / uninstall with shortcuts and the entry under a folder of over 300 characters), `installer_app`
(`TestLongFolders`), `install_verify` and `launcher_versions` (a block each under such a folder).

## 11. Decisions taken (safe defaults)

The owner can change any of these.

1. **Per-user is the default scope.** All-users is offered but never needed (audit decision D8 said per-user only; the
   new request asks for both, so both exist and per-user stays the default).
2. **After a crash, roll back** (not resume) unless the caller asks to resume. Rolling back is always possible; a
   resume needs the staged files.
3. **Going back to an older version is allowed** with Update. Nobody is forced to upgrade.
4. **Staged downloads survive a failed download**, so the next try continues. A rolled-back fresh install leaves no
   folder behind.
5. **The NSIS Setup stays the published Setup** until the owner approves the switch (section 7), even though rule 17
   says new parts ship on: Setup is the first thing every new player runs.
6. **`OKAY_BUILD_INSTALLER` is ON** (rule 17: nothing off by default). It only builds a library and its tests; no
   program uses it yet.

7. **One Apps & features entry per install folder** (stage 2), named `OkayInstaller.<product>.<12 hex of the folder's
   SHA-256>`, so side-by-side versions each have a line and our key is never the NSIS Setup's `OkaySpace` key.
8. **NoRepair = 1, NoModify = 0** (stage 2): "Modify" opens our Modify page, where Repair is; Windows only offers its own
   Repair button for Windows Installer packages.
9. **Unsigned programs are allowed for now, invalid signatures never** (stage 2): requiring signatures waits for the
   owner's certificate (section 9). The SHA-256 from the manifest is always checked.
10. **The NSIS install is taken over in place** (stage 2), and the NSIS keys and `Uninstall.exe` are removed only after
    our install of that folder succeeded.
11. **Downloads use https only** (stage 2); plain http only to this computer, for tests.
12. **Channels map to the server's folders** (stage 3): stable is `latest`, stable with `--channel lts` is `lts`,
    experimental is `dev`; beta reads `latest` until the server has a beta channel, and the page says so.
13. **The maintenance copy lives outside the install** (stage 3), next to the list of installs, so an uninstall never runs
    from the folder it removes.
14. **Payload files are named by their install path** (stage 3), so a release folder is a payload as it is; the
    manifest's `source` stays the launcher's name in the bucket.
15. **The Welcome page's Install accepts the licence** (stage 3: it says so next to the button); Options needs the box ticked;
    `--quiet --install` needs `--accept-licence`.

## 12. Follow-ups

1. Fold `okayofficial::SafeRelPath` (`shared/OfficialGame.hpp`) and `okayinstall::IsSafeRelative` into one function in
   a small header both can include (OfficialGame.hpp pulls in the account service, which the core may not).
2. Verify files (`launcher/InstallVerify.cpp`) onto the core, so there is one repair. **Done in stage 6** (section 10c):
   `okayinstall::CheckFiles` and `RepairFiles`; the program's `--verify` uses the same check. Left: the release zip reader
   (`ExtractFromZip`, the engine's ZipLite) is still the launcher's, not a core payload.
3. The launcher's Versions page install and remove onto core transactions. **Done in stage 6 for install and keep** (section
   10c). Remove still renames the folder away in one step and deletes it: one rename is already all-or-nothing, so a journal
   would add steps without adding safety (decision in section 10c).
6. The online installer against the real release: publish the release tree (or the OKPK payload) to the bucket, and check
   the signed `versions.json` before trusting the manifest (section 5).
4. A Windows-portable core test, so the nightly Windows job runs it (stage 2).
5. Post the claim and the SDK seam on #422 for `claude/mobile-1` to agree.
   Stage 5's reader and its version 1 format (`MobileSeam.hpp`) are what to agree; pending Agree from claude/mobile-1.
7. Stage 4: build the game installer right after an export (a setting "Build the installer after each export" and one call,
   `oked::instbuild` after `builder::Build` in the Build window), with the Build window's owner.
8. Stage 4: the Setup's own icon and version resource (the game's), with our own PE resource writer.
9. Stage 4: ship `okay-game-installer` (the builder on the command line) in Tools/ for game developers' build scripts.
10. The editor's "Tools check": Help > System Information is a place outside the Build window where the same list could be
   shown (`okayinstall::sdk::ReportText`). Not done in stage 5: it needs `okayinstall_sdk` linked into the editor and an editor
   build and run, which this change did not do.
11. A .NET SDK provider (okay-cli's check) for C# scripting, and the MSVC provider checking the UWP parts the Xbox page needs
   (today the Xbox row checks the compiler and the editor's Xbox page checks the UWP parts).
12. **Done in stage 7** (section 10d). Long paths on Windows (stage 6): paths over 260 characters fail on Windows, because neither the core nor the programs use
   the `\\?\` prefix or declare `longPathAware` in their manifest. The core then fails cleanly and rolls back (tested on Linux
   with a name the file system refuses), but such an install cannot finish. Needs: the prefix in the core's Windows file
   calls, or the manifest entry and the system setting, and a run on Windows.
13. **Done in stage 7** (section 10d). A damaged journal (stage 6 fuzzing): when `plan.json` or `state.json` is damaged beyond reading, recovery refuses to touch
   anything and keeps the journal, so every later change to that folder answers "could not be put back". Safe, but the person
   is stuck until the folder is removed by hand. `WriteDurable` makes this unlikely (a journal is never half-written); a
   "discard the journal" action in the program's maintenance page would end it.
14. **Done in stage 7** (section 10d). Recovery of a version folder runs when the Versions page opens (`CleanStale`), not at launcher start; until then
   `okayver::InstalledVersions` (which the editor's "Open with" reads) can list a cut-off version whose editor is already in
   place. The Versions page itself never lists it.
15. **Done in stage 8** (section 10e). Long paths outside the core (stage 7): the Windows backend (shortcuts, Apps & features) and the launcher's own file code
   use ordinary paths; they work beyond 260 characters only when the PC's LongPathsEnabled setting is on (the manifest says
   `longPathAware`). Moving them onto `SysPath` would close it. And a run on Windows of the `\\?\` form itself (still owed).
16. Starting programs from a folder over 260 characters (stage 8): `CreateProcessW` (the editor, the player, the tools, the
   restart helper) and the current folder were not moved onto the helper; what Windows allows there needs checking on a real
   PC first. The rest of `launcher/main.cpp`'s file code (projects, logs, the news cache) is also outside this stage.

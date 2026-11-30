# OkayInstaller: audit, plan and stage 1

> **What this is:** the audit, the plan and the state of OkayInstaller, our own installation system (owner request
> 2026-11-30). Internal record (rule 5).
>
> **Status:** stage 1 (the installation core) is built and tested on Linux. Stages 2 to 6 are not started.
>
> **Last checked:** 2026-11-30, against `origin/main` at `5c9e11419`. Branch `claude2/okayinstaller-1`.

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
  windows/       Windows-only steps: Apps & features, shortcuts, elevation, WinHTTP, Restart Manager   (stage 2)
  app/           OkayInstaller.exe: the window (OkayUI) and the command line   (stage 3)
  sdk/           the SDK manager: providers that detect and point to SDKs   (stage 5)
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

### Stage 2: the Windows backend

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

### Stage 4: the installer builder in the editor

- **Delivers:** a page in Build Settings: product name, logo, background, colours, description, licence text, which
  components (from the build report's file list), online or offline, the default folder and scope, and the unattended
  command line. It writes the game's installer (the same program plus a branded config and the payload).
- **Tests:** the config's validation and round trip; a built game installer installs and uninstalls on Linux; the
  editor page model tested like the other Build Settings pages.
- **Needs external:** an `Agree:` from the Build window's owner (the coordinator's lane); the game developer's own
  certificate to sign their installer (optional; documented, never stored by us).

### Stage 5: the SDK manager

- **Delivers:** platform choice (Windows, Web, Android, Xbox Developer Mode); detection of the Windows SDK and Visual
  Studio (the existing Xbox checks), the .NET SDK (okay-cli's check) and the Android SDK and NDK through the mobile
  seam (section 8); missing, too old and incompatible shown with one plain sentence each; "Get it" opens or downloads from
  the official source only after its licence is shown and accepted.
- **Tests:** every provider with fake folders and fake command output on Linux.
- **Needs external:** the SDKs themselves (installed by the person, from their vendors); Microsoft GDK only if the owner
  asks (section 6). Remote macOS builds for iOS are parked: the owner said on 2026-11-30 there is no iOS export.

### Stage 6: hardening

- **Delivers:** fuzzing of the manifest, record and journal readers; a soak test (thousands of crash points over a large
  install); a code-signature check of downloads where the publisher signs them; the owner's real-PC runs.
- **Tests:** fuzz targets under ASan and UBSan; the soak test.
- **Needs external:** the owner's PC; signed releases.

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

- Every SDK comes from its official source and with its own licence. The SDK manager shows that licence and the person
  accepts it before anything is downloaded. We record which licence was accepted.
- We redistribute nothing proprietary: no Android SDK, NDK, Windows SDK, GDK or Visual Studio files in our installer,
  our repository or our releases. We point to them or download them from the vendor's own address.
- The Windows SDK and Visual Studio tools only through Microsoft's official channels (rule 24d). The Microsoft GDK only
  through Microsoft and only if the owner approves (rule 24d says no GDK without asking).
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

## 9. What needs something from outside

| Item | Needs |
|---|---|
| Signing `OkayInstaller.exe` and Setup so SmartScreen does not warn | The owner's code-signing certificate (an EV certificate builds reputation fastest), as a GitHub secret |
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

What stage 1 does **not** do yet: no installer program or window, no Apps & features entry, no shortcuts, no UAC
prompt, no Windows download transfer (it answers "not available"), no code-signature check, no command line, nothing
uses the core yet.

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

## 12. Follow-ups

1. Fold `okayofficial::SafeRelPath` (`shared/OfficialGame.hpp`) and `okayinstall::IsSafeRelative` into one function in
   a small header both can include (OfficialGame.hpp pulls in the account service, which the core may not).
2. Verify files (`launcher/InstallVerify.cpp`) onto `okayinstall::Repair` (stage 3), so there is one repair.
3. The launcher's Versions page install and remove onto core transactions (stage 3).
4. A Windows-portable core test, so the nightly Windows job runs it (stage 2).
5. Post the claim and the SDK seam on #422 for `claude/mobile-1` to agree.

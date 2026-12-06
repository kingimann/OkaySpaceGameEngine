# The updater: integrity, self-update, rollback

> **What this is:** How the launcher (and the editor) replace their own files, what is checked before anything is replaced, what the person sees when it does not work, and what is still open.
>
> **Status:** Reference page for this feature. Kept as written; not extended (rule 5).
>
> **Last checked:** 2026-11-29 (the export-runtime row against `editor/BuildGame.cpp` and `editor/Updater.cpp`; the other rows were not re-checked).

How the launcher (and the editor) replace their own files, what is checked before anything is replaced, what the person sees when it
does not work, and what is still open. The Versions page (installing other editors next to the running one) is described in
[launcher_versions.md](launcher_versions.md); this page is about the **in-place update** of `OkaySpace.exe`, `OkayEngine.exe` and
`OkaySpacePlayer.exe`.

Code: `launcher/UpdaterCore.hpp` (stage, verify, all-or-nothing swap), `shared/SelfUpdate.hpp` (state file, start-up verdict, retry
rule, self-check, rollback), `shared/AppRestart.hpp` (the detached helper), `launcher/main.cpp` (`RunUpdateCheck`,
`ApplyStartupUpdateVerdict`, `BeginUpdatedRestart`), `editor/main.cpp` (`updater::FetchVerified`, `InstallUpdate`, `EnsurePlayer`),
`scripts/versions_index.py` and `scripts/publish-supabase.sh` (the publish side).
Tests: `self_update`, `app_restart`, `launcher_versions`, `update_signature` (all in `tests/`; temp folders only, no network).
Signing: `shared/UpdateSignature.hpp`, `scripts/sign_index.py`, [Signed releases](#signed-releases).
Test builds (an opt-in feed for the owner): `shared/TestBuild.hpp`, `LoadDevIndex` in `launcher/VersionsManager.cpp`, `scripts/publish-supabase-dev.sh`,
`scripts/dev_index.py`, [Test builds](#test-builds-the-dev-folder).

## The rules

1. **No checksum, no install.** A file is downloaded only when `versions.json` lists a size and a 64-hex SHA-256 for it. A missing or
   unreadable `versions.json`, a version that is not in it, a file that is not in it, or a bad checksum is a refusal with the reason in
   plain words. There is no "install anyway" anywhere (the Versions page's old "Install without a checksum?" question was removed).
2. **Stage, verify, then swap.** Every file is downloaded to `<name>.new` and its size and SHA-256 are checked first. Nothing live is
   replaced until all of them passed.
3. **The swap is all or nothing.** The launcher's own file goes first (the swap most likely to be refused). If any swap fails, the ones
   already done are put back from their `.old` backups, and the message says so (`okayupdater::CommitAll`).
4. **The new launcher must prove itself before it is started.** After the old launcher exits, the helper runs
   `OkaySpace.exe --okay-selfcheck <published version>`. It must start and answer that it is exactly that version. If it cannot be
   started, or is another version, the helper puts the previous file back (`OkaySpace.exe.old` over `OkaySpace.exe`, the bad file kept as
   `OkaySpace.exe.failed`), records the failure, and starts the previous launcher.
5. **The new launcher confirms itself.** At start, the launcher compares its own version with `okay_selfupdate.state`: running the target
   version clears the state and the `.old` backup ("confirmed"). The helper waits up to 20 s for that and logs whether it happened.
6. **Failures are loud, logged and not a loop.** Every failure is shown in the update dialog and the sidebar note (with what to do), written to
   `okay_update.log`, and counted per target version in `okay_selfupdate.state`. The automatic check at launch stops trying a version after
   2 failures ("failed 2 times, so it is not tried again automatically. Use Retry"); a click on Retry always tries once more. A
   newer release is a new chance. After a rollback `VERSION.txt` is reset so the next check still sees the update.
7. **The tool programs come with the update when the list has them.** `OkaySpaceBrowser.exe`, `OkaySpaceScriptEditor.exe`,
   `OkaySpaceVisualScript.exe`, `OkayConsole.exe` (since 2026-11-30) and `okay.exe`, the engine's command line (since 2026-12-01;
   the editor's "Connect to Claude" and Claude Code start `okay mcp` from it) go into `Tools/` by the same rules
   (`okayversions::kToolAssets`, `okayupdater::PlanTools`). A version whose list does not name one (made before it shipped) installs
   without it, never as a failure; the Versions page names it as missing and says Repair cannot get it, only a newer version.

8. **Only what changed is downloaded (owner, 2026-12-05).** A newer version number alone is not a reason to download. Before anything is
   fetched, the published SHA-256 of each program (the editor, the player, the launcher and the tool programs the list has) is compared with
   the installed file. One shared rule does this for the launcher, the editor and OkayInstaller: `okaychanged::Decide` in
   `shared/ChangedFiles.hpp` (the launcher and the editor reach it through `okayupdater::ChangedPrograms` / `ProgramFileState` in
   `launcher/UpdaterCore.hpp`; OkayInstaller's `Update` in `installer/core/src/Operations.cpp`).
   * **Nothing changed:** no notification, no prompt and no download. The installed version label (`VERSION.txt`, and a test build's
     marker) moves forward quietly, so "Skip this version" and "your test build is newer" keep comparing against the right version. The
     update window (after "Check for updates") says "Nothing to download: vX has no changed program files, so you already have it."
   * **Some changed:** only those are downloaded, each still staged and checked against its SHA-256 (rules 1 to 3).
   * **The list is missing or wrong** (no `versions.json`, the version is not in it, a program without a usable SHA-256, a refused
     signature): the decision is "unknown" and the update goes on exactly as before (and rule 1 refuses it when checksums are missing). It
     is never a silent skip.
   * It covers releases and test builds (`dev/versions.json`) alike. It is not used for the way back from a test build (that always
     replaces everything) or for Repair.
   * Every check writes one line to `okay_update.log`: `update check: vX has no changed program files; nothing to download`,
     `update check: vX changes 2 program files: OkayEngine.exe, OkaySpace.exe`, or `update check: vX could not be compared (...); asking as before`.
   * A program that a release left unchanged keeps its old label inside the file. It is not reported as "another version" when its bytes
     are the published file of the installed version (the launcher's mismatch check and Repair skip it). What the update check found is
     written to `okay_same_programs.txt` beside the launcher (version, name, size, SHA-256; `okayupdater::DropRecordedSame`), so the
     Versions page does not ask for a Repair for it either; the installed file is still checked, so one changed or damaged since is reported.
   * The copy of the current editor kept in `Versions/` is only made when the update replaces the editor or the player.
   * **Limit today:** every program carries the version it was built for (its version resource), so a build with a new version number
     has new bytes in every program and is still downloaded. This check saves the download only when a published build's programs are
     byte for byte the installed ones. The other half, not starting a test build for changes that do not touch the engine, is
     `scripts/engine_changed.py` (PR #1571).

## What the person sees

| Situation | Message (update dialog + sidebar note; same text in `okay_update.log`) |
|---|---|
| No `versions.json` | "Update refused. The release server has no checksum list (versions.json) for v9.0.0. Nothing was installed and your current version is unchanged. This release has no usable checksums, so it can't be checked: tell the publisher to publish it again (scripts/publish-supabase.sh), or download the full installer." |
| Checksum does not match | "The downloaded OkaySpace.exe is not the published file (its checksum does not match). Nothing was installed and your current version is unchanged." |
| Rename refused (antivirus lock, read-only folder) | "Could not replace OkaySpace.exe: couldn't move the existing program aside: ... The launcher's own file could not be replaced while it is running (security software often locks it); your current version is unchanged." |
| The helper could not be started | "Couldn't restart the launcher (...). The update is installed: close OkaySpace and open it again to finish." |
| New file does not start / is another version | At the next start: "The update to v2.856.0 was not installed: The new version did not pass its start-up check: the new file could not be started (...). The previous version was put back. Your current version still works. Close any security software that may be blocking the file, then use Retry in the update dialog. If it keeps failing, download the full installer from the release page." (dialog the first time, sidebar note afterwards) |
| Swapped, but the old version came up | "The update to v2.856.0 did not apply. After the restart the launcher is still v2.855.0, not v2.856.0. ..." |
| Failed twice | "The update to v2.856.0 failed 2 times, so it is not tried again automatically. Use Retry to try once more." |

## Audit: what was already there, what was missing

"HAVE" is what PR #650 and the restart work already did. "GAP" is what this pass found; the status column says what became of it.

| Area | HAVE (before this pass) | GAP found | Now |
|---|---|---|---|
| Checksum required for launcher / engine / player | `Stage` refuses a file with no 64-hex SHA-256 in the index (#650) | A fallback index (no `versions.json`) got the vague "does not list v..." message | Says "no checksum list ... for v..." |
| No index = refuse | `IndexProblem` refuses before any download | Versions page: "Install anyway" for any version without a checksum (size check only, after a click) | Removed: `PlanInstall` refuses, `Install` refuses a hand-built plan too. Tests: `launcher_versions`, `self_update` |
| Editor's own update | none | `editor/main.cpp` `InstallUpdate` downloaded `OkayEngine.exe` from GitHub with only a size and an "MZ" check; `EnsurePlayer` did the same for the player | Both go through the same index rules (`FetchVerified`). Not run here (see "Known gaps") |
| Verify before replace | all files staged and verified first (#650) | Swap of several files was not atomic: a failed launcher swap left the engine and player already replaced | `CommitAll` puts the earlier ones back. Test: `self_update` |
| Swap safety | `SwapFile`: old file aside, put back on failure | - | unchanged |
| Failure is shown | Reason in the dialog and `okay_update.log` (#650) | Not kept across a restart; a failure after the swap (new file does not start, wrong version) was invisible | `okay_selfupdate.state` + start-up verdict (dialog once, sidebar note afterwards) |
| Restart | Detached helper waits for exit, relaunches once (#584) | On Linux the restart used `/proc/self/exe`, which points at the renamed `OkaySpace.old` after the swap, so the OLD launcher was relaunched ("version after restart unchanged") | The path captured at start is used (`SelfProgramPath`). Windows behaviour not checked here |
| Version after restart | none | - | Helper runs `--okay-selfcheck <version>` before the real start; the launcher confirms itself at start |
| Rollback | only a failed swap | New file that cannot start was left in place | Helper rolls back (`RollBack`), keeps the bad file as `.failed`, starts the previous launcher. Test: `app_restart` (real processes) |
| No retry loop | - | A release that failed would be retried on every start | 2 automatic attempts per target version (`AutoRetryAllowed`) |
| Publish side | `publish-supabase.sh` fails without a checksum for each file, writes `versions.json` before `VERSION.txt`, reads it back (#650) | Nothing checks that the published `OkaySpace.exe` reports the published version | Open (see below) |
| Hostile index inputs | `ParseIndex` is tolerant and strict (schema, sizes, hex) | Not tested against an attacker's index for the updater's invariant | Test: any text, `PlanInstall` ok implies a checksum and size for every download |
| Windows CI | `windows-restart` job runs `app_restart` | New process-level cases are inside `app_restart`; the job also builds and runs `self_update` now | **Not run by the author** (no Windows runner here); CI will be the first run |
| Signing | none | `versions.json` is plain JSON from the same bucket | **Built** (ed25519, [Signed releases](#signed-releases)); off until the owner creates a key, so today's feed is still unsigned |
| Editor: server and cross-OS export runtimes | none | `okay-server-linux-x64` and `SDL2.dll` were fetched from GitHub's latest release with a size check only; they are not in `versions.json` | Partly: they now come from the releases bucket (`updater::RawUrl`, never GitHub; the server through `publish-supabase-downloads.sh`), and `SDL2.dll` is no longer used (2026-11-27). Still a size check only: open until they are published with checksums |
| Release on GitHub only | launcher says it cannot update in place | no `versions.json` there | Unchanged by design (refusal is the safe behaviour) |

## Known gaps

- A launcher that passes the self-check and then crashes later (after the helper started it) is **not** rolled back automatically. The
  state stays "swapped"; the next start of the same broken build will not confirm. The person must reinstall. A watchdog that
  notices the launched process dying before it confirms would close this (needs the launched process id from `LaunchOnce`).
- The self-check blocks until the new file exits; a new file that hangs on `--okay-selfcheck` would hang the helper (the old launcher is
  already closed). Not seen; a timeout is a small follow-up.
- On Windows, renaming a running `.exe` works, but a scanner holding the file can make the swap fail: that case is reported (row 3 of the
  table) but was not reproduced here.
- The editor's own update gets the same checksum rule, self-check and rollback, but has no start-up verdict: after a rollback the previous
  editor simply starts again and the reason is only in `okay_update.log`. Its download code compiles with the launcher's list reader
  (`launcher/VersionsManager.cpp`) but was not run against a fake server here.
- `versions.json` is trusted as far as its bucket is **until a signing key exists**: see [Signed releases](#signed-releases).
- The publish scripts cannot run the Windows binary, so "the published launcher reports the published version" is only checked on the
  user's machine by the self-check, after download. (The test-build workflow does one more check the release job does not: it looks for the version
  text inside the built launcher and editor before it publishes.)

## Signed releases

`versions.json` lists every file's size and SHA-256; the updater installs nothing a checksum does not cover. Without a signature, an
attacker who controls the release bucket can publish a bad file **and** a matching `versions.json`. A signature closes that.

**How it works.** The publish script (`scripts/publish-supabase.sh`, which calls `scripts/sign_index.py`) signs the exact bytes of
`versions.json` with an ed25519 key and uploads `versions.json.sig` next to it: one line, `okay-sig1 <128 hex digits>`, over the message
`okayspace-versions-json-v1\n` + the file (the prefix keeps a signature for this from being valid for another use of the same key).
The launcher and the editor (`launcher/VersionsManager.cpp` `LoadIndex`, so the Versions page, the in-place updater and the editor's own
update all go through it) are built with `-DOKAY_UPDATE_TRUSTED_KEYS=<hex>[,<hex>]` (public keys; up to four). With a key built in:

- an index with no signature, a damaged signature, or a signature no trusted key made is **refused**: *"Update refused: the release
  list (versions.json) was not signed by the publisher's key. Nothing was installed and your current version is unchanged..."* It never
  falls back to the unsigned `VERSION.txt` heads, which carry no checksums and so could not be installed anyway;
- a bad key list (malformed, weak key) refuses everything: it never becomes "no keys, so accept";
- the verify code is `shared/UpdateSignature.hpp` on the repository's own ed25519 (`engine/include/okay/AntiCheat/AntiCheatCrypto.hpp`, libsodium when present,
  its portable code otherwise), and tests/test_update_signature.cpp checks that the publish tool and the C++ verifier agree.

The channel heads (`VERSION.txt`, `LTS.txt`) and notes are not signed and are not trusted: a version can only be installed from the signed
index. There is no separate "manifest" to sign: `versions.json` is the manifest (the game's own signed `Data/manifest.json` is the
anti-cheat's, signed with its own key, see [anticheat.md](../online/anticheat.md#keys-setup-for-the-owner)).

**The transition (what is true today).** No key exists, so no build has one and the feed is unsigned. A build **without**
`OKAY_UPDATE_TRUSTED_KEYS` accepts an unsigned feed exactly as before, and a signed feed too (it just doesn't check). So publishing a
signature first breaks nobody. Nothing is refused until you ship a launcher that has a key, and that is the step that makes unsigned
feeds fail for it. Older launchers in the wild never verify, so signing protects only users who have updated to a build with the key.

**Owner steps** (once):

1. On a machine you trust, not CI: `python3 scripts/sign_index.py genkey`. It prints two lines and writes nothing:
   `OKAY_UPDATE_SIGNING_SEED=<64 hex>` (the **private** key) and `OKAY_UPDATE_TRUSTED_KEYS=<64 hex>` (the public key).
2. Keep the seed in your password manager or hardware-backed store, with an offline backup. It goes in no file in the repository, no
   chat, no log.
3. Set the **public** key as the repository variable `OKAY_UPDATE_TRUSTED_KEYS` (Settings > Secrets and variables > Actions >
   Variables; `release.yml` passes it to the build, `scripts/build-windows-dist.sh` to CMake as `-DOKAY_UPDATE_TRUSTED_KEYS`). The seed
   is **not** a repository secret unless you decide to publish from CI; if you do, use a protected environment with required reviewers.
4. Publish a release that is signed but still accepted by every build: `export OKAY_UPDATE_SIGNING_SEED=<seed>` in the shell that runs
   `scripts/publish-supabase.sh` (or `scripts/release-local.sh`). It uploads the signature, downloads both files back and verifies the
   published pair; on failure VERSION.txt is not written.
5. Release a launcher built with the public key (step 3). From then on that launcher refuses an unsigned or wrongly signed feed. Once you
   are sure every publish is signed, set `REQUIRE_SIGNED=1` so a publish without the seed stops instead of uploading an unsigned index.

**Rotation** (two keys at a time, up to four). Make the next key pair; release a launcher built with
`OKAY_UPDATE_TRUSTED_KEYS=<current>,<next>` (still signed with the current key). When that launcher is what almost everyone runs, start
signing with the next seed; later builds can trust only `<next>`. A launcher that only knows the old key refuses an index signed with the
new one, so never switch the signing key before the two-key build has been out long enough. If a seed leaks: sign with a new key
the same way, but know that a launcher that only trusts the leaked key cannot be told to stop trusting it; it needs a new installer
that carries the new public key (the full installer is the recovery path). If the seed is lost, the same applies.

**What this does not do.**

- It does not stop a **freeze**: an attacker who keeps serving the current signed `versions.json` can hide a newer one; there is
  no signed timestamp or expiry yet. A **replay** of an older signed list is refused since SEC1: each program remembers the newest
  version a validly signed list named (`okay_update_floor.txt`, `shared/UpdateGuard.hpp`) and refuses an older list. See
  [security.md](../online/security.md#3-updater-signing).
- It does not sign the executables (item 2 of the old design: code signing for the OS and scanners). That needs a purchased
  certificate and a release-workflow step.
- A mismatch while a publish is in flight (the new `versions.json` is up and `versions.json.sig` is not yet) makes a launcher that
  checks at that moment refuse once ("try again in a minute"); it retries on the next check.
- It protects the update path only; whoever can build and sign with the seed can ship anything, so protect the seed.

**Checks.** `tests/test_update_signature.cpp` (verdicts, rotation, domain separation, a refusal never falls back, the transition, the
Python tool against the C++ verifier), `tests/scripts/test_sign_index.sh` (RFC 8032 vector, tamper and wrong-key refusal, the seed is
read from the environment only and never printed, the publish script's guards). CI runs them in the `ticket-and-script-tests` and
`anticheat-crypto` jobs.

## Test builds (the dev folder)

An opt-in second feed for the owner: builds of a branch, published to `dev/` in the release bucket by `.github/workflows/dev-build.yml` and offered only
when **Settings > Behavior > Get test builds** is on (off by default). What it is, who starts it and the files are in
[release_channels.md](release_channels.md#test-builds-for-the-owner-to-try-a-branch-not-a-channel-for-players). For the updater it means:

1. **Same rules, same code.** A test build goes through `RunUpdateCheck`, `okayupdater::IndexProblem`, `Stage`, `CommitAll`, the self-check and the rollback
   above. Its checksums come from `dev/versions.json` (same format, same signature rule: `LoadDevIndex` checks `dev/versions.json.sig` against the same
   built-in keys). A test build with no checksum for a program is never offered, and the plan refuses it.
2. **Separate lists, never mixed.** The number has four numbers (2.876.0.17, `shared/TestBuild.hpp`). The real reader (`ParseIndex`, `ParseVersionTxt`,
   the launcher's `LooksLikeVersion`) skips any version with more than three numbers, and the test reader (`LoadDevIndex`) keeps only versions with exactly
   four, so neither list can name the other's versions. With the setting off the launcher does not request anything under `dev/`.
3. **Order.** A test build is newer than the release it was made on and older than every later release (`2.876.0 < 2.876.0.17 < 2.876.1`), so the normal
   "installed < published" rule offers it to a launcher on its release and the next release replaces it.
4. **Which one.** With the setting on, `okay::testbuild::ChooseTarget` takes the newer of the newest release and the newest installable test build of `main` (builds of other branches are installed by hand: release_channels.md "Test builds"); the
   long-term-support channel never gets one. Nothing is installed that is not newer than what runs.
5. **The way back.** **Go back to the stable version** (Settings, while a test build runs and the setting is off) installs the newest normal release over a
   test build: the one deliberate downgrade. It is the same update with `target.goBack`; `EvaluateStartup` treats a downgrade strictly (only the exact
   target, or something newer than where it started, is "confirmed"; the test build coming up again is "did not apply"), and the helper's
   `--okay-selfcheck <version>` was already exact in both directions. Never while the editor is open.
6. **Where it shows.** The update toast, notification, sidebar card and update window say "Test build of walk-vs-run (abc1234)" (from the signed list, cleaned);
   the version carries "(test build)" in About, the What's New page (the Dear ImGui one; the OkayUI preview page shows the plain number), the Versions page and the editor's About and title bar. `okay_testbuild.txt` next to the
   launcher records which test build was installed; it is a hint for About only, and counts only while its version is the running one.

**Not verified:** the whole flow was never run on Windows or against the real release server (only the pure rules, the list reader, the publisher against a
fake storage server, and a syntax-only compile of the launcher and editor). The restart, the self-check and the rollback of a real test build are the same
code as for releases, but nobody has watched them do it for a four-number version.

## Verify files

Owner, 2026-11-29: "for launcher and editor can you add verify files". Like a game store's "verify integrity of game files": a button
checks every installed file, says what is missing or changed, and downloads only those files again, from the same version.

**Where.** The launcher's Versions page: "Verify files" in the THIS VERSION card (the whole install: `OkaySpace.exe`, `Tools/` with the
editor, the player and the other programs, the examples, the starter assets) and on every row under "Installed next to this version" (that
editor version's programs under `Versions/<v>/Tools`). The editor's Help > Verify Files... starts the launcher with
`--verify-files <its version>` (a running launcher gets it through the same hand-off note as `--versions`), which shows the page and starts
the check: a kept editor checks its own `Versions/<v>` folder, the main editor the whole install.

**Against what.**
- `install-manifest.json`, the per-file list of a release (schema 1: `version`, `package` = the release zip, `packageRoot` = its folder in
  the zip, and `files[]` with `path`, `size`, `sha256`, `part` = `launcher` or `editor`, and `source` for the six programs that are
  published on their own). `scripts/install_manifest.py` writes it in release.yml's "Package zip" step, after the programs are signed and
  before the zip is made, so it lists exactly the zip's and the installer's bytes. `scripts/publish-supabase.sh` uploads it as
  `v<version>/install-manifest.json` and puts its size and SHA-256 in `versions.json`, so the signed index covers it the same way it covers
  the programs. The launcher downloads it, refuses it unless its SHA-256 matches `versions.json` and every program in it matches
  `versions.json` too, then checks every file.
- Test builds (since 2026-11-30) get the list too: dev-build.yml makes it without a zip (no `package`), so a damaged program is downloaded
  again on its own and any other damaged file is put back by reinstalling.
- Without it (every release before the first one made with this change, and test builds before 2026-11-30), only the programs
  are checked, from `versions.json`. The result is never green then: "The 6 programs are OK." in plain text, with a line saying the other
  files (examples, starter assets, fonts) could not be checked and why, and a **Download the 6 programs again** button (each program
  downloaded again with its checksum, then checked again). There is no "reinstall it" dead end any more (owner, 2026-11-30).
- **The installer** (`OkaySpace-Setup.exe`, NSIS) is offered ("Download the installer") only when a damaged file cannot be repaired file
  by file (no download of its own and no release zip), and only when the version's entry in `versions.json` / `dev/versions.json` lists
  `OkaySpace-Setup.exe` with a size and SHA-256 (`okayverify::InstallerUrl`): `publish-supabase.sh` and `publish-supabase-dev.sh` list it
  when they upload it. Otherwise the page says there is no installer for this version and that Repair downloads its programs again; it never
  shows an address that does not exist (owner, v2.904.0.540: the button opened a "not found" page because test builds had no installer).
- An editor version under `Versions/<v>/` holds only its programs. One the Versions page installed (from the release after this change on)
  has an install record, `Versions/<v>/.okayinstall/record.json`, with every file it put there and its SHA-256: it is checked against the
  record (SDL2.dll included), when the record agrees with `versions.json`. Older ones are checked against `versions.json`'s programs.

**One repair, not two.** Since stage 6 of OkayInstaller ([okayinstaller_plan.md](../engine/okayinstaller_plan.md), follow-ups 2 and 3)
the list is read, the files checked and the bad ones repaired by OkayInstaller's core (`installer/core`: `okayinstall::ParseManifest`,
`CheckFiles` and `RepairFiles` in `Verify.hpp`), the same core the installer program uses. `launcher/InstallVerify.cpp` keeps the launcher's
own rules (user data, where a program lives, what to check against, the words).

**Rules** (`launcher/InstallVerify.cpp` over `installer/core/src/Verify.cpp`, tests `install_verify` and `installer_hardening`): sizes first, then SHA-256 in pieces, on a worker thread with progress and
Cancel. Missing, changed and unreadable files are listed; extra files (in the folders the release has files in, never in user data) are only
listed and never deleted, except our own `<file>.verify-new` left by a repair that did not finish. User data is never read as extra and never
written, whatever a list says: `Versions/`, `Games/`, `Projects/`, saves, logs, dot-folders, and `.cfg`, `.ini`, `.log`, `.db`, `.sav` files.
Repair downloads each bad file to `<file>.verify-new`, checks size and SHA-256 against the list, then puts it in place through the core's
journal (`<install>/.okayinstall/txn`): the old file goes into the journal's backup and is deleted when the step is done, and a failure, a
crash or a power cut half-way is rolled back (the next Verify files puts back a cut-off repair before it checks anything). If that journal is
damaged and cannot be read (stage 7), Verify files says so with its path and offers **Set the damaged journal aside and check all files**:
the journal is renamed to `.okayinstall/txn-<date>.damaged` (kept, never deleted), every file is checked, and the repair of the wrong ones
starts by itself; nothing is ever undone from a damaged journal. An editor version in that state is shown under **Needs a full check** on
the Versions page, with the same button, and no list or "Open with" shows it until its check is done. An install folder longer
than 260 characters works too (OkayInstaller stage 8): Verify files, its repair, Versions installs and removals and the self-updater's
stage and swap hand such paths to Windows in the `\\?\` form, with no Windows setting needed (not yet tried on Windows). One small
transaction per file, so a file that cannot be replaced does not undo the others. A bad download is deleted and the installed file left
alone. The installer's folder `.okayinstall` is removed again when the repair ends (this install has no record). The six programs
come from `v<version>/<name>`; every other file comes out of the release zip `v<version>/OkaySpace-windows-v<version>.zip` (published by
`publish-supabase-downloads.sh`), downloaded once per repair and read with the engine's own zip reader. A file of the editor is not replaced
while that editor is open ("Close the editor first"); no repair while the launcher's own update runs. A repaired `OkaySpace.exe` (the
running launcher) keeps its previous file as `OkaySpace.exe.old` (a journaled step of its own, so a crash puts it back) and restarts through the self-update path (same helper, same start-up
check and rollback).

**What the page shows** (owner, 2026-11-30: "upgrade verify files and version to work better"): while it runs, a progress bar with "File 3
of 214" and the bytes, and Cancel (the work is on a worker thread; the window never waits). Then one headline (`okayverify::DescribeScan`):
"All 214 files are OK." (green, only for a complete check), "The 6 programs are OK." (plain, when only the programs could be checked), or
"3 of 214 files need repair: 2 missing, 1 changed." with one line per file saying what is wrong and what Repair does with it ("Repair
downloads it again", or "It can't be repaired on its own" when there is no download for it). One **Repair N files** button repairs them
all, with a progress bar over all their bytes, and then checks the same files again: "3 files were repaired. Checked again: all 214 files
are OK." A check of a version next to this one opens right under its row. Every file is also on its own line in `okay_update.log` (lines
start with `verify files:`), including any file still bad after the repair.

**Note.** The in-app update replaces only the programs, so after an update the examples, the starter assets and `Tools/VERSION.txt` are
still the older release's: Verify files reports them as changed and Repair brings them to the installed version. That is expected.

**Not verified:** nothing ran on Windows or against the real release server (the core's journal on Windows, `MoveFileExW` and the lock,
is compiled with MinGW and runs in the nightly Windows tests' `install_verify` and `launcher_versions` (`windows-tests.yml`), never on the owner's PC); no release has published a per-file list yet (the first one
is the next release made with release.yml). The Versions page buttons were compiled, not clicked. Tested on Linux: the rules with a fake
install folder and a fake download source, the generator's self-test, and the publish script's refusal of a list for another version.

## The start-up update screen

When the launcher opens it checks for updates, like Steam, and installs one before you start. It is on by default for new installs
(Settings > Behavior > "Check for updates when the launcher starts"). "On by default" means new installs and "Reset to defaults" only:
the launcher has always written `update_on_launch=0/1` into `launcher.cfg`, so most existing installs already hold a saved 0 and keep it.
Only a missing key means on. For developers, CI and screenshots, `OKAY_UPDATE_ON_LAUNCH=0` switches it off, and the demo modes
(`okay::IsLauncherDemoMode()` in `shared/LauncherDemo.hpp`: any variable named `OKAY_UI_DEMO_*` or `OKAY_*_DEMO*`) skip it so they work without a network.

- A small centred panel replaces the launcher: "Checking for updates", then "Downloading 2 of 3", "Installing", "Restarting", with a
  progress bar. **Skip** shows only while it is just checking, never while an update is being installed.
- No update: the panel goes away by itself. If the check takes longer than 8 seconds (slow or no network) the launcher carries on and
  a toast says "Could not check for updates (offline)". A check that fails at once says why in the updater's own words (offline, "paused
  after repeated failures", no long-term-support version).
- An update: it is downloaded, verified and installed by the same updater as the button (same checksum and signature checks, same
  restart helper). While it runs the panel stays up (even past 8 seconds) and the editor and games cannot be started (a toast says why).
  If the person pressed Skip or the check ran long and an editor or game was started meanwhile, the update stops before replacing any file
  ("close them, then Retry") instead of swapping programs that are running.
- A download that gets no data for 60 seconds (or runs past a hard cap of 10 minutes, more for a very large file) is given up: the update
  fails with a plain reason and the usual Retry dialog, so the locked panel never stays for ever. curl also has its own speed limit. Neither a
  stall nor "an editor or game was open" counts toward "failed 2 times, so it is not tried again automatically". Not run against a real
  hung connection.
- The restart cannot hang the screen: if the restart helper cannot start, the editor is open, or 12 seconds pass, the panel goes away,
  a toast says "Update installed. Close and reopen OkaySpace to finish." and the update dialog opens with "Restart now".
- An install that fails opens the usual update dialog with the plain reason and Retry; the person can close it and carry on.
- Never while the editor is running (updating replaces `OkayEngine.exe`): the check is skipped. A launcher started again within a
  minute of a start-up check does not repeat it (`last_startup_check` in `launcher.cfg`), so a restart can never loop.
- It runs before any sign-in screen and needs no account.

The rules are in `shared/StartupUpdate.hpp` (tests: `tests/test_startup_update.cpp`); the drawing and the start are `StartupUpdateBegin` /
`StartupUpdateFrame` in `launcher/main.cpp`. Not run: a real download or restart, Windows, or how it feels on a slow network. The OkayUI backend draw order (the panel is drawn with
Dear ImGui after the OkayUI frame) is unverified.

## Manual check

Under a virtual display with a local fake release server (`OKAY_UPDATE_SERVER=http://127.0.0.1:<port>`, plain http is accepted only
for 127.0.0.1): serve `<server>/storage/v1/object/public/releases/VERSION.txt`, `versions.json` and `v<ver>/<file>`; start the launcher
(the start-up check is on by default; or click the version label). Refused cases: wrong SHA-256 in the index, no `versions.json`.
Applied case: a launcher built with a higher `OKAY_ENGINE_VERSION` as `OkaySpace.exe`. Rollback case: the same launcher binary served as
`OkaySpace.exe` under a higher version number (it reports its own version, so the self-check fails).

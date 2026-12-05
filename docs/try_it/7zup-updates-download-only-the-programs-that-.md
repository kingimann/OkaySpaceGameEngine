---
id: 7zup
row: | 7zup | Updates download only the programs that changed; a build with the same programs is not offered | Launcher: Check for updates, then `okay_update.log` beside `OkaySpace.exe`; OkayInstaller: Update | New in this change; the decision is unit-tested on Linux, nothing was run on Windows |
---
## 7zup. Updates download only the programs that changed

**What it is.** Before the launcher (or the editor, or OkayInstaller's Update) downloads an update, it compares the published
checksum of each program with the file you have. If none changed, you are not asked and nothing is downloaded: the version
you have is just marked as the new one. If some changed, only those are downloaded. If the checksum list is missing or wrong,
the update is offered as before, never skipped silently. This covers releases and test builds.

**Steps.**
1. Open `OkaySpace.exe` and use **Check for updates** (or wait for the automatic check).
2. Open `okay_update.log` in the same folder as `OkaySpace.exe` and look at the last `update check:` line.

**What you should see.**
* A new version whose programs are the ones you have: no notification and no update window. The log says
  `update check: vX has no changed program files; nothing to download`, and **Check for updates** says
  "Nothing to download: vX has no changed program files, so you already have it." The launcher then shows vX as installed.
* A new version with changed programs: the update as usual, and the log names the changed files
  (`update check: vX changes 3 program files: OkayEngine.exe, OkaySpacePlayer.exe, OkaySpace.exe`). Only those are downloaded.
* In the editor, **Help > Check for Updates...** on a version with the same editor program says "Nothing to download".
* OkayInstaller `--update` over an install whose files are all the same ends with
  "Updated to X: no program files changed, so nothing was downloaded."

**Honest limit.** Every program has its version number built in, so a build with a new number has new bytes in every program
and is still downloaded today. This check saves the download when the published programs really are the same bytes. Test builds
are no longer started for changes that do not touch the engine (PR #1571); that is the part you will notice first.

**Status.** The decision (nothing changed, one file changed, the list missing, the list wrong) is unit-tested on Linux
(`test_launcher_versions`, `test_installer_core`). Unverified: nothing was run on Windows, and the launcher and editor screens were
not opened.

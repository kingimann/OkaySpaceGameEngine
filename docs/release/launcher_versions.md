# The launcher's Versions page

> **What this is:** The launcher keeps other versions of the editor next to the one you are running, so every project can be opened with the version it was made with.
>
> **Status:** Reference page for this feature. Kept as written; not extended (rule 5).
>
> **Last checked:** 2026-11-29 (the download address and SDL2.dll notes against `launcher/VersionsManager.cpp`; the rest was not re-checked).

The launcher keeps other versions of the editor next to the one you are running, so every project can be opened with the version it
was made with. This page is the other half of [project_upgrade.md](../editor/project_upgrade.md) (the editor's question when it opens a project of
another version) and uses the release feed described in [release_channels.md](release_channels.md).

The rules are in `launcher/VersionsManager.hpp/.cpp` (no SDL, ImGui or network code: the tests run on a temp folder with an injected
downloader), the download is `launcher/VersionsNet.cpp`, and the page is `launcher/VersionsUI.cpp`.

## What the page shows (nav: **Versions**)

| Card | What it does |
|---|---|
| **This version** | One status card: the version you are running with **Latest** / **LTS** badges, one state with a coloured dot (**Up to date**, **Update available: vX**, **Needs a repair**, **Couldn't check for updates**, **Development build**; `okayversions::DescribeTop`), one short sentence, and ONE main button for that state (**Verify files**, **Update now** = the launcher's own update, **Repair** = download this version's programs again (the full reason in its tooltip), **Try again**). Under it, small: **Verify files**, **Refresh versions** (reads the version list again) and **Open install folder**. An incomplete version list is one amber line with the reason under "(?)". A Verify files check of this install shows in its own card right under it. |
| **Updates** | Three lines, each with its explanation under "(?)": **Follow** Latest / Long-term support (LTS), **Get test builds**, **Default editor**. With LTS, the LTS offer (see below). |
| **Installed next to this version** | First a line with the disk use: what the versions next to this one take in all and what is free on the drive. Then every version under `Versions/`: its size, where it came from (kept when the launcher updated / installed by you) and when, **Last used** (written to `Versions/<v>/.last-used` each time the launcher starts that editor; "not recorded yet" before), the projects in the project list saved with that line, and **Verify files**, **Repair** (checks, then repairs what is bad without a second click), **Make default**, **Open folder**, **Remove** on a line of their own. Its Verify files result opens right under the row. **Remove** is greyed out, with the reason in its tooltip, for the running version, a version an open editor uses, and a version the long-term-support rules keep; for the default editor the confirmation first asks which editor becomes the new default ("Change default and remove"), so it never refuses after you confirm. The confirmation says how much space it frees and which projects were saved with it. At the bottom: **Keep previous versions: N** (default 1), explained under "(?)". |
| **Available to install** | The versions in the list that are not installed (the newest 3 releases and, with Get test builds on, the newest 3 test builds), newest first, with the date, the download size, "older than the version you're running" when it is, **What's new** (a release's own notes from the launcher's notes history, a test build's one-line note; another version's notes are never shown), an **Older** badge, and one button that says what it does next to the running version (`AvailableAction`): **Update to vX** for the update the status card offers (the launcher's own update; it replaces this version and keeps the old one in Versions), **Install beside** for every other one (put next to this version; the running one stays). There is no "Roll back to": the launcher is never changed to an older version in place, so an older version is installed beside it and used through Make default or Open with. Then a progress bar with "X of Y" and **Cancel**. A line at the top says "Install beside keeps your current version. Update replaces it." An install that will not fit (with the 16 MB margin the install itself needs) says so on its row and its Install button is greyed out before anything is downloaded. A failed check ("OkayEngine.exe did not match its checksum, so it was not installed. The download may be damaged: try again.") stays under the row until the next try. |

Wording stays plain: "v2.850.x is the long-term-support version: it only gets fixes."

Opened with `--versions 2.850.1` (the editor's **Open launcher** button, see below) the page shows a banner ("The editor needs v2.850.x to
open that project with its own version. Install v2.850.1 below.") and the matching row is highlighted and scrolled into view.

## The folder

```
<launcher dir>/Versions/<version>/Tools/OkayEngine.exe          <version> is canonical: 2.850.1
                                       /OkaySpacePlayer.exe
                                       /OkaySpaceBrowser.exe, OkaySpaceScriptEditor.exe, OkaySpaceVisualScript.exe, OkayConsole.exe, okay.exe (when listed)
                                       /SDL2.dll (only versions from before 2026-11-27)
<launcher dir>/Versions/<version>/install.txt                   source=kept | installed, date
<launcher dir>/Versions/<version>/.okayinstall/record.json      every file with its size and SHA-256 (OkayInstaller's install record)
<launcher dir>/Versions/<version>/.okayinstall/txn, staging      only while it is being installed (the journal and the downloads)
<launcher dir>/Versions/.partial-<version>-N/                   scratch of older launchers (cleaned up, never listed)
<launcher dir>/Versions/.removing-<version>-N/                  scratch while one is being deleted (never listed)
```

This is the layout the editor reads (`okayver::InstalledEditorPath`, `InstalledVersions`). A version folder is **whole or not there**.
Since OkayInstaller stage 6 ([okayinstaller_plan.md](../engine/okayinstaller_plan.md), follow-up 3) installing and keeping a version go
through OkayInstaller's core (`launcher/VersionsInstall.cpp` over `installer/core`): the files are downloaded and checked (size and SHA-256)
into `<version>/.okayinstall/staging`, then put in place by one journaled transaction, the editor last and the install record after it. A
failed, cancelled or full-disk install is rolled back and its folder removed. A crash or a power cut half-way is rolled back the next time
the Versions page opens (or that version is installed again), and until then the page does not list it, even when its editor is already
in place. A remove renames the folder away first, so the version disappears at once or not at all (one rename is already all-or-nothing,
so it needs no journal). Leftover scratch folders are deleted when the launcher starts.

## Where a version comes from, and how it is checked

1. The launcher fetches `<bucket>/versions.json` (the bucket address it already uses for updates) and reads it tolerantly: the schema must
   be exactly `1`; an entry it cannot use is skipped; sizes must be whole numbers under 4 GiB; checksums are 64 hex digits; the `archive`
   and `bucketPath` templates cannot leave their place; garbage, a newer schema or a 404 page is "no index".
2. The index can lag (it is written after the files, and a failure there only warns), so the heads are checked against
   `<bucket>/VERSION.txt` and `LTS.txt`: a newer head there is listed, but **it cannot be installed** until `versions.json` carries its
   checksums (the row says "no checksum: can't be installed here" and the install says why).
3. **Download address**: `<bucket>/<bucketPath>` when the version is `inBucket`. The `archive` GitHub address is ignored (the programs
   never use GitHub, rule 19b; `IsGitHubUrl` refuses one). (**Outdated:** older text said the GitHub copy was tried after the bucket.)
4. **Every file's size and SHA-256 must match the index before it is moved into place.** Nothing that failed is ever kept or run.
5. `SDL2.dll` is needed only by editors from before 2026-11-27 (SDL2 left the programs then). When the index does not list it, it is
   copied from the launcher's own `Tools/` if one is there.

**No index at all** (offline bucket, old server): the heads of `VERSION.txt` (bucket only) and `LTS.txt` give a short
list without checksums, and the page says so. **Nothing in that list can be installed**: there is no "install anyway" (the old "Install
without a checksum?" question is gone). The row says "no checksum: can't be installed here", and trying it explains that versions.json
could not be read from the release server and what to do. With nothing reachable the page says "Couldn't reach the version list" with
**Try again**, and every other part of the launcher behaves as it always did. How the updater itself treats a missing or damaged index
is in [updater.md](updater.md).

The downloads only ever go under `<launcher dir>/Versions`. The launcher never writes into a project folder.

## The channel (Latest or LTS)

Settings > Behavior > Startup & updates (and the Versions page) has the channel.

* **Latest** (default): follows `VERSION.txt`, exactly as before.
* **Long-term support**: follows `LTS.txt`. The launcher only offers the LTS line's patches; if there is no LTS information (offline, or no
  line has been promoted yet) it does **not** fall back to the latest version (that would move you off the line you chose); it says so.

* **Get test builds** (a switch beside the channel, off by default): also offers builds made for testing, from the `dev/` folder of the bucket
  ([release_channels.md](release_channels.md#test-builds-for-the-owner-to-try-a-branch-not-a-channel-for-players)). Latest channel only. A test build
  shows "(test build)" after its version on this page. The one in-place downgrade the launcher does is **Go back to the stable version**, offered in
  Settings while a test build runs.

The launcher itself is **never downgraded in place** (the one exception is that way back from a test build). When it is newer than the LTS line, choosing LTS installs the LTS editor next to it
in `Versions/` and offers **Use v2.850.x as my default editor**. The default editor is used when opening a project that has no version
recorded, and any installed editor can be picked for one project from its **Open with** menu. `okayversions::DecideChannel` holds this
decision (a test walks every combination and checks an in-place update never goes to an older version than the one that runs).

## Only what changed is downloaded

The update check in the launcher (and the editor's, and OkayInstaller's Update) compares the published SHA-256 of each program with the
installed file before it downloads anything (`okaychanged::Decide`, `shared/ChangedFiles.hpp`; the rules are in
[updater.md](updater.md) rule 8). A newer version whose programs are byte for byte the installed ones is not offered: the installed
version label moves forward quietly and `okay_update.log` says `update check: vX has no changed program files; nothing to download`.
Only changed programs are downloaded otherwise. A missing or wrong checksum list is never read as "nothing changed". This is the
launcher's own update; installing another version beside it on this page is not changed.

## Keeping the previous editor on update

When the launcher installs an update it first copies the current `Tools/` editor, player and `SDL2.dll` into
`Versions/<current>/Tools/` (all or nothing), unless that folder already exists, **Keep previous versions** is 0, or the build is a
development build (no version). If free space would drop under 256 MB after the copy it is skipped and the update says so ("Not enough
free disk space to keep v2.855.0 ... The update goes on without keeping it."). A failed copy never blocks the update; if the update itself
then fails, the copy is deleted again (it would only duplicate what still runs).

After a successful update the automatic copies beyond **Keep previous versions: N** are removed, newest kept first. **Never** pruned:
versions you installed yourself, the newest installed patch of the LTS line, the default editor. The downloads of the update itself
(the in-place updater, `launcher/UpdaterCore.hpp`) REQUIRE `versions.json` to list a size and SHA-256 for each file: with no index, no entry for
the version or no checksum the update is refused, and so is a failed download, a size or checksum mismatch or a failed swap. Each case shows its
reason in the update dialog, is logged in `okay_update.log`, and leaves the installed files as they were (every file is staged and checked before any is replaced).

## Project cards and Open with (Create page)

* Each card shows the project's version (`okayver::ReadProjectVersion`; "version unknown" when there is none) and a small badge when it is
  not this editor's line: **older: v2.850.x**, **newer** (hover for the sentence).
* Right-click (or **...**) > **Open with** lists every installed editor, the project's line first ("this project's version"), then
  **Get more versions...**. The editor is started as `<launcher dir>/Versions/<v>/Tools/OkayEngine --launcher <pid> --open "<scene>"
  --keep-version`.
* A plain **Open** starts this launcher's editor, which asks the upgrade question itself: the launcher asks nothing. The exception is the
  default editor: a project with no version goes to it (with `--keep-version`).
* **One editor at a time.** The editors share a single-instance lock, so a second one only hands its project to the first. If the open
  editor is another version than the one wanted, the launcher asks it to save and close (the same window the update uses), then starts the
  other. The launcher remembers which version it started last; an editor opened by hand is taken to be this version's.

## Command line

| | |
|---|---|
| `OkaySpace --versions [<version>]` | open the Versions page, highlighting that version (or the newest of its line). If a launcher is already running, the second one leaves a note (`okayspace_launcher_open.txt` in the temp folder) and exits; the running one polls it, comes forward and opens the page. |
| `OKAY_UPDATE_SERVER=http://127.0.0.1:<port>` | test the page against a local fake release feed (the launcher's existing override; plain http is accepted only for 127.0.0.1 / localhost) |

The editor's "v2.850.x is not installed" window has an **Open launcher** button that starts `OkaySpace --versions <version>` through the
same helper process the self-updater uses.

## launcher.cfg

`update_channel=latest|lts`, `keep_previous=1` (0 to 9), `default_editor=2.850.1`, `lts_line=2.850` (the LTS line last seen, so
pruning can protect it while offline), `test_builds=1` (only written when **Get test builds** is on; absent means off, and the launcher then never reads
the `dev/` folder). Settings > Behavior > Reset preferences puts the channel back to
Latest, Keep previous versions to 1, the default editor to "this version" and Get test builds to off (installed versions are left alone).

## Failure cases

| What | What happens |
|---|---|
| Not enough free space for an install | refused before downloading, says how much is needed and free |
| The disk fills mid-download, or any step fails | the change is rolled back and the folder removed; no version folder; other versions untouched |
| The launcher crashes or the power goes while a version is being put in place | not listed; opening the Versions page rolls it back (or finishes it, when the crash came after the commit) |
| Cancel | the curl child is stopped, the partial file removed, "Nothing was installed" |
| A file does not match its checksum / size | not kept; the other source is tried; then "did not match its checksum, so it was not installed" |
| No checksum known | refused before anything is downloaded ("no checksum in the version list"; there is no install-anyway) |
| Remove the running version, the launcher's version, the default editor, a version an open editor uses | refused with the reason |
| A remove cannot delete everything after renaming | the version is gone from the list; the scratch folder is deleted at the next start |
| The Versions folder cannot be made (a file is in the way, read-only) | a plain failure message |

## Tests

`launcher_versions`: the old and shared comparison agree for every value the launcher compares; `versions.json` (garbage, missing fields,
schema 0/2/huge/text, huge numbers, hostile names and templates, duplicates, a BOM, a 4 MB body); the VERSION.txt / LTS.txt fallback and
head reconciliation; download sources and plans; install (good path, bucket tampered then GitHub, both tampered, wrong sizes, 404, cancel
at five points, full disk, a failure at every one of the 13 steps in turn); installing without a checksum; remove with every guard;
keep-on-update with a failure at every step; prune planning and on disk; the channel decision for every combination; settings lines; badges;
Open with choices, command-line quoting for both platforms and unicode/space/quote paths; the project folder staying byte-identical; the
`--versions` command line and hand-off; the cancellable download with a stub `curl` (no network).

## Design choices

* **Rename into place.** The only atomic step common to every file system the launcher runs on is renaming a folder: everything else is
  prepared beside it.
* **The index is the root of trust** (the checksums come from it), so a version that is not in it can only be installed
  with a typed confirmation.
* **LTS never falls back to Latest.** Offline, or with no LTS published, choosing LTS changes nothing; a silent move to a newer line would
  be the one thing a person on LTS does not want.
* **Only automatic copies are pruned.** Anything installed on purpose stays until it is removed on purpose.
* **No second prompt.** The editor owns the upgrade question; the launcher only picks which editor starts.
* **Windows paths.** The launcher's own folder is found with the wide-character API; its older helpers still turn paths into the ANSI code
  page on Windows (`CreateProcessA`), so a launcher installed in a folder with characters outside that code page cannot start an editor
  (this was already so). On other platforms every path with spaces, quotes or unicode is quoted per argument.

## What changed

New: `launcher/VersionsManager.hpp/.cpp`, `launcher/VersionsNet.hpp/.cpp`, `launcher/VersionsUI.hpp/.cpp`, `tests/test_launcher_versions.cpp`, this
page. Edited: `launcher/main.cpp` (hook calls: version comparison, prefs, update flow, command line and hand-off, nav row and page, Settings
rows, project cards and Open with), `launcher/CMakeLists.txt`, `editor/ProjectUpgradeUI.cpp` (the **Open launcher** button),
`tests/CMakeLists.txt`, [project_upgrade.md](../editor/project_upgrade.md), [release_channels.md](release_channels.md). The launcher's own
`CompareVersions` now calls `okayver::CompareVersions` (one difference: `0.0.0` used to equal text that is no version, now it is newer).

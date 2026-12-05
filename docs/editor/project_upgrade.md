# Project versions, formats, upgrades and backups

> **What this is:** the internal record of how a project remembers which OkaySpace saved it, which project format it is in,
> which engine version the person chose for it, when an upgrade is offered, and how upgrade backups and rollback work.
>
> **Status:** redesigned 2026-11-29 (owner: "Stop creating full project backups every time the editor updates"). The work
> is split into steps; **step 1 is built** (branch `claude/project-versions-1`) and tested headless on Linux. Nothing here
> was run on Windows, and no real old project from the owner was opened.

| Step | What | State |
|---|---|---|
| 1 | The project format number (`project_format=`), separate from `engine_version`, and the format table. The same format opens with no question and no backup, whatever version saved it; an older format asks first and upgrades only after **Upgrade**; a newer or unreadable one is refused. Old projects (no format line) are mapped from the version that saved them. Old `(backup v...)` folders are kept, listed in File > Project Upgrade... with their size, and deleted only after **Delete...** and a yes. | **Built** (sections 2 to 4, and "the old folders" in 6) |
| 2 | Incremental backups inside the project (`.okay/backups/`, only the files that change, SHA-256 checked), file-by-file rollback, restore from them, "Delete all old full copies". A first try is in commit `95efbe706` (`shared/ProjectBackups.hpp`, never built), kept in git history only. | Not started. Until then a format upgrade still makes the old full copy next to the project (only on a format upgrade, never on an update; no format bump exists yet, so it does not happen today). |
| 3 | The upgrade window's full explanation before accepting (files that change, backup size: section 7) and the result report. | Not started: step 1's question lists the format steps' summaries and says a backup is made. |
| 4 | Each project's chosen engine version in the launcher (`selected_engine_version=`, section 5), the launcher's badges by format, **Open with vX** on the refusal. | Not started: the launcher still shows the engine_version stamp as before. |

The rules live in these places, one job each:

| File | Job |
|---|---|
| `shared/ProjectVersion.hpp` | the numbers: versions, release lines, the project format number (`kProjectFormat`), the format table (`FormatChanges()`), `DecideFormat`, the lines of `project.okayproj` that hold them, the launcher's `Versions/` folder. Header only, no engine code, so the launcher uses the same rules. |
| `editor/ProjectUpgrade.hpp/.cpp` | the upgrade job (backup, check, rewrite, stamp, roll back), the backups next to a project (`ListBackups`, `RestoreBackup`, `DeleteBackup`), and `ProjectGate`, the question asked before a project opens. No ImGui. `editor/ProjectUpgradeUI.cpp` draws its windows. |

## 1. How it worked until 2026-11-29, and why every update made a full copy

- `project.okayproj` held one version line, `engine_version=2.903.0`: the editor that LAST SAVED the project
  (`shared/ProjectVersion.hpp`, `StampKey`). Nothing else said what format the project's files were in.
- On open, `okayver::Decide(projectVersion, runningVersion)` compared that version with the running editor's
  (`shared/ProjectVersion.hpp:218-226`). Only two patches of one line (`2.850.0` and `2.850.1`) counted as the same. Every
  release and every test build has a new build number (`2.895.0`, `2.896.0`, ... `2.903.8.130`), so after every update the
  project was **Older**.
- Older made `ProjectGate::Open` ask (`editor/ProjectUpgrade.cpp:1389-1393`). The window's first, highlighted button was
  **Upgrade project to v...** (`editor/ProjectUpgradeUI.cpp:206`); the other choices were to start the old editor or cancel.
- **Upgrade** ran `UpgradeJob` (`editor/ProjectUpgrade.cpp:1476` -> `StartJob(true)`), whose backup step copied **the whole
  project**, every texture and model, into a sibling folder `<Name> (backup v<old>)` (`BackupFolderName`, `FreeBackupPath`,
  `DoBackup`, `editor/ProjectUpgrade.cpp:274, 391, 617`), and only then rewrote the scenes that needed it (usually none) and
  the version line.
- A project with no version line (**Unknown**) asked the same way, and a project last saved by a NEWER editor offered
  **Open anyway (a backup is made first)** (`editor/ProjectUpgradeUI.cpp:232`), another full copy.

So one full copy was made per editor update, even when no file format had changed at all. That is the six folders
`MyGame-17 (backup v2.895.0)` ... `(backup v2.903.8.130)` the owner found next to one project.

## 2. Three separate numbers

| Number | What it is | Where it lives |
|---|---|---|
| **Editor version** (the app) | the release of OkaySpace: launcher, editor, player and tools are built together from one commit and share one number, `2.904.1` (`CMakeLists.txt` `project(VERSION)`, `OKAY_ENGINE_VERSION`). A test build has four numbers (`2.903.8.130`). | in the programs. In a project, `engine_version=` records the version that **last saved** it (the name is frozen: older editors write it). |
| **Engine version** | the runtime a game is exported with: Export Game copies `OkaySpacePlayer.exe` from the same install as the editor. Today it is always the editor's own version; there is no separate engine number. | (step 4, not built) a project's **chosen engine version**, `selected_engine_version=2.903.0` in `project.okayproj`, will say which installed release opens (and so exports) it. |
| **Project format** | a small whole number. It goes up ONLY when a saved file changes in a way an older editor cannot read. | `project_format=1` in `project.okayproj`. **No line:** the format that the editor named in `engine_version=` writes (`okayver::FormatOfVersion`, from the format table), and format 1 when no version is recorded. Every release so far writes format 1, so every project saved before formats were numbered (including the owner's, and `examples/old_project`) is format 1. A line that is not a whole number from 1 up is **unreadable** (format 0): the project is refused with the reason, never opened on a guess. The running editor's format is `okayver::kProjectFormat`, which must equal the format table's top (a test checks it). New projects get the line when they are made; an existing project gets it at its next save (settings save or scene save); a save never changes a line that is there. |

The other file formats keep their own numbers, inside each file, and they are part of what a project format covers:
`okayscene N` (scenes and prefabs, now 3, `SceneSerializer::kSceneFormatVersion`, with `SceneMigration` steps), and
`okayitems 1`, `okayinput 1`, `okaydialog 1`, `okayquest 1`, `okaybt 1`, `okayseq 1`, `okaynav 1`, `okayloc 1` and the other
`okay<kind> 1` data files. `project.okayproj`, `.okaymat` and the build settings are `key=value` files with no number:
unknown keys are skipped by every reader, which is what makes adding a setting safe.

Format 1 covers scenes of `okayscene` 1, 2 and 3: this editor reads all three (the loader upgrades 1 and 2 in memory) and
writes 3 when a scene is saved. Those bumps happened long before formats were numbered; editors that old cannot read
`okayscene 3` and are not offered by the launcher.

## 3. What counts as a breaking change, and how to bump the format

**Breaking:** an older editor of the current format would refuse a file, misread it, or lose data from it when it saves.
Examples: a new `okayscene` number; a component whose saved fields change meaning; a file moving to another folder; a
`key=value` value whose meaning changes.

**Not breaking (no bump):** a new optional record, field, key, component, asset type or file (older editors skip what
they do not know, and the scene loader keeps unknown records); a fix; anything only the editor's UI uses.

To bump the format, in one change:

1. add a row to the format table, `okayver::FormatChanges()` in `shared/ProjectVersion.hpp`: the new `format`, the
   `firstVersion` (the release that ships it) and a one-line plain `summary` of what changes in a project's files (the
   upgrade question shows it);
2. raise `okayver::kProjectFormat` by one (the `project_version` test checks the table and the number agree);
3. make the upgrade job do the migration (today `UpgradeJob` runs the scene migrations, `CheckSceneFile`, and writes the
   new `project_format=`; a change to another kind of file needs its own step there);
4. add a test that upgrades a project of the old format (the gate tests in `project_upgrade` stand in a format-2 editor
   with `GateEnv::format`).

The format table (what bumped the project format):

| Format | First release | What changes |
|---|---|---|
| 1 | every release up to now | The first numbered format: scenes and prefabs `okayscene` 1 to 3 (read), 3 (written); the data files above. |
| (none above 1 yet) | | |

## 4. The rules

| The project's format is ... | The editor does |
|---|---|
| **the same** as this editor's (any version saved it: older, newer, none recorded) | opens it. No question, no backup. Saving changes the files saved and re-stamps `engine_version=` ("last saved with"); the format line is never added or changed. |
| **older** | asks: **Upgrade to format M**, **Keep using vX** (the newest installed editor, other than this one, that reads the project's format), **Not now**. The question lists each format step's summary, says a backup is made first and that editors of the old format will not open it afterwards. Nothing is changed until **Upgrade** is pressed. |
| **newer** | refuses: "This project uses project format N, made by vX. This editor (vY) reads format M and older." and "Nothing was changed." Buttons: **Update OkaySpace**, **Cancel**. (**Open with vX** is step 4.) |
| **unreadable** (a broken `project_format=` line, or a project file that can't be read) | refuses the same way, saying which line is wrong: "Fix or remove that line in ProjectSettings/project.okayproj, then open the project again." Button: **Cancel**. Removing the line makes it an old project again (mapped from its version). |

- **Not now** and **Cancel** change nothing; the editor stays where it was (or shows the project chooser).
- **Keep using vX** closes this editor and starts vX on the project, as the old Keep did (`--keep-version`, the restart
  helper, one editor at a time); it writes nothing into the project (writing `selected_engine_version=` is step 4). If no
  installed editor reads the format: "No installed editor reads project format N (vX last saved it). Open the OkaySpace
  launcher > Versions to install one." with **Back**, **Open launcher**, **Cancel**.
- `--keep-version` only marks the status bar `(kept)`; it never lets an editor open a project of another format.
- A development build has a format too, and follows the same rules (it still writes no `engine_version=`).
- The question is asked in every way a project is opened (startup chooser, File > Open Project Folder, Open Recent, Open,
  a scene from the Project panel or dropped in, the launcher's `--open`) and `EditorState::Load` refuses a scene of a project
  nobody answered for (`EditorState::beforeLoad` -> `ProjectGate::MayLoad`), as before.
- Old editors still open projects of their format: format 1 projects written by this editor have no new line they would
  trip on (`project_format=` is an unknown key to them, skipped, and kept when they save).
- File > Project Upgrade... shows the project's format, this editor's format and the version that last saved it; its
  **Upgrade to format M...** button works only for a project in an older format.

## 5. Each project's chosen engine version (step 4, not built)

- Stored in the project: `selected_engine_version=<version>`. No line = "the newest" (this launcher's own editor), which is
  how every existing project starts, so nothing changes for them until the person chooses.
- The launcher's project card shows it: `Engine v2.903.0` (chosen) or `Engine: newest (v2.904.1)`, and a badge only when the
  project's FORMAT differs from this launcher's (`older format` / `newer format`), never just because another version
  last saved it.
- **Open** starts the chosen version (`ChooseEditorForOpen`). Not installed: the card says so and offers **Install vX**,
  which opens the Versions page on that version (`VersionsManager` installs it, as before).
- **More > Engine version** lists "Newest (vY)" and every installed version that reads the project's format
  (`okayver::ReadsFormat`), and switching writes the one line. The launcher writes nothing else into a project.
- Pruning on update never removes a version a project in the list has chosen (`PlanPrune`'s keep list).

## 6. Backups

Step 1 (built): a backup is made only before a format upgrade, never on open, on save or on an editor update, and nothing
deletes a backup on its own. Until step 2 that backup is still the old full copy next to the project. The rest of this
section, down to "The old folders", is step 2 (not built).

- Made **only before a format upgrade**. Never on open, never on save, never on an editor update.
- **Incremental:** only the files the upgrade will change (plus `project.okayproj`, whose format line changes) are copied,
  into the project's own `.okay/backups/<YYYY-MM-DD HH-MM-SS> format N to M/files/<path>`, with `okay_backup.txt`
  beside them: the formats, the editor versions, the date, and each file's size and SHA-256 (`okay::crypto::Sha256`). It is
  built as `<name>.partial` and renamed only when every copy has been read back and matches its hash. `.okay/backups` is
  inside the project, so it never shows in the launcher's project list.
- **Rollback:** the upgrade writes files one at a time, each whole-or-nothing, and `project.okayproj` last. Any failure
  puts every file written so far back from the backup, checks each against its hash, removes files the upgrade created,
  and the window says so ("Every file the upgrade had changed was put back: the project is exactly as it was."). The
  backup stays.
- **Restore** (File > Project Upgrade... and the launcher's **More > Backups...**): checks every backed-up file's hash first,
  copies the files it will replace to `.okay/backups/restore-N/`, then puts the originals back; all or nothing.
- **Delete** asks first, showing the folder and its size; **Delete all old full copies** asks once with the total.
- **Nothing ever deletes a backup on its own**: not the upgrade, not restore, not the launcher, not an update.

### The old `<Name> (backup v...)` folders (step 1, built)

- Left exactly where they are; never moved or deleted on their own (opening, saving and upgrading leave them alone).
- Listed in **File > Project Upgrade...** under "Backups next to this project", with their versions, file count and size,
  **Open folder**, **Restore...** (puts back the files that upgrade rewrote, as before) and **Delete...**, which asks first
  ("Delete the backup folder ... (N files, M MB) for good?", **Cancel** is the default) and then calls `okayup::DeleteBackup`.
  The launcher's project list still hides them (`okayproj::IsUpgradeBackup`); a launcher Backups page is step 2.
- `DeleteBackup` deletes only a folder that carries the backup marker (`.okay/upgrade_backup.txt`), sits next to this
  project and is named after it; a folder someone named "(backup ...)" by hand is listed with Open folder only.

## 7. What the upgrade window shows before the person accepts (step 3, not built; step 1 shows the format steps' summaries)

```
UPGRADE PROJECT FORMAT
MyGame-17 uses project format 1. This editor (v2.910.0) uses format 2.

What the upgrade changes:
  - format 1 to 2: <the step's one-line summary>
Files that change (3):  Assets/Scenes/Level1.okayscene, ..., ProjectSettings/project.okayproj
Backup: those 3 files (41 KB) are copied first into .okay/backups/ inside the project. If anything fails, they are put back.
Older editors (format 1) will not open the project after the upgrade.

[Upgrade to format 2]  [Keep using v2.903.0]  [Not now]
```

The plan is worked out by reading only (`okayup::PlanUpgrade`); nothing is written until **Upgrade**. Afterwards the result
window lists what was done and anything that could not be kept, and the upgrade report is saved in the backup folder
(`report.txt`).

## 8. Compatibility checklist (step 1)

- [x] Every existing project opens: no `project_format=` line = the format of the version that saved it = format 1 =
  today's format (tests: `project_version`, `project_upgrade` "the owner's case": 2.850.0, 2.895.0, 2.903.8.130, 2.860.0
  and no version all open with no question, no backup, nothing written).
- [x] Nothing is upgraded without asking: same format opens with no prompt and no backup; older format waits for **Upgrade**.
- [x] Opening changes nothing. Saving changes the stamp line (`engine_version=`) and adds `project_format=` once.
- [x] Old editors still open format 1 projects (the new key is an unknown key to them).
- [x] `--keep-version` and Keep keep working (Keep now picks by format).
- [x] Old full-copy backups are kept, listed, restorable, and deleted only after a yes.
- [ ] The launcher's per-project engine version and badges by format (step 4).

## OkayScript in the project (2026-12-05, branch `claude2/okayscript-migrate-cmd`)

When a project opens, the editor looks at its `.okay`, `.okayscene` and `.okayprefab` files in the background with the
same code as `okayscript migrate` (`okayscript/src/Migrate.cpp`). If some use the older OkayScript syntax, the Console
says how many and a small window **OkayScript upgrade** offers to show them. **File > Project Upgrade...** has a part
**OKAYSCRIPT IN THIS PROJECT**: the files, what changes in each, the refused ones and why, **Upgrade scripts** (asks to
save first, copies the old files to `<project>/.okayscript-backup/<date-time>/`, writes, opens the scene again),
**Look again** and **Open scripts backup**. Refused files are left as they are. Steps: `docs/try_it/okayscript-migrate.md`.
Unverified: the windows have not been run (the file compiles; the scan and upgrade code is tested by
`test_examples_work` and `okayscript_lang_migrate`).

## Command line and environment

| | |
|---|---|
| `--keep-version` / `--keep-version=<ver>` | the version was chosen on purpose for the `--open` project (status bar `(kept)`) |
| `OKAY_DEV=1` with `OKAY_FAKE_VERSION=2.855.0` | development builds only: the editor reports and stamps that version |
| `OKAY_NO_SCRIPT_UPGRADE_OFFER=1` | no OkayScript upgrade window when a project with old scripts opens (the Console line stays) |

## Tests

`project_version` (versions, lines, the stamp; the format: the line, no line, a broken line, the format table agreeing with
`kProjectFormat`, `DecideFormat`, `NewestReadingFormat`, a save keeping the line), `project_upgrade` (the gate: same format
silent for older, newer and unknown versions; older format asks, Not now writes nothing, Upgrade writes the format line;
Keep by format; newer and unreadable refused; old full copies listed, kept on open, deleted only by `DeleteBackup` and
never a folder without the marker; the job, restore and the disk failing at every step as before), `editor_hooks` and
`templates_work` (the gate under `EditorState::Load`; a new project has the format line and asks nothing), `project_list`
(backups never listed as projects).

## How the owner checks step 1

1. Install the new release. Open a project made with an older release (for example one that already has
   `MyGame (backup v2.895.0)` folders next to it) from the launcher.
2. Expected: the project opens straight away. No "Project version" question, and **no new `(backup v...)` folder** appears
   next to the project. `ProjectSettings/project.okayproj` is unchanged until you save; after a save it holds
   `engine_version=<new version>` and `project_format=1`.
3. File > Project Upgrade...: "Project format 1", "Up to date: same project format", the Upgrade button greyed out, and
   the old backup folders listed with their sizes. **Delete...** on one asks first; **Cancel** keeps it, **Delete** removes
   that folder only.

## Not done / unverified

- Nothing was run on Windows; the editor and launcher windows were compiled, not seen.
- The tidy (moving an old flat project's files into `Assets/`, `ProjectSettings/`...) still writes its own small backup
  `<Name> (backup before tidy)` next to the project (only the moved files); it is listed with the old backups.

# Project versions, formats, upgrades and backups

> **What this is:** the internal record of how a project remembers which OkaySpace saved it, which project format it is in,
> which engine version the person chose for it, when an upgrade is offered, and how upgrade backups and rollback work.
>
> **Status:** redesigned 2026-11-29 (owner: "Stop creating full project backups every time the editor updates"). Built and
> tested headless on Linux. Nothing here was run on Windows.

The rules live in three places, one job each:

| File | Job |
|---|---|
| `shared/ProjectVersion.hpp` | the numbers: versions, release lines, the project format number, the lines of `project.okayproj` that hold them, the launcher's `Versions/` folder. Header only, no engine code, so the launcher uses the same rules. |
| `shared/ProjectBackups.hpp` | upgrade backups: the manifest, listing (new and old backups), restore with hash checks, delete. Header only, no engine code, so the editor and the launcher both list, restore and delete. |
| `editor/ProjectUpgrade.hpp/.cpp` | the format steps table, the upgrade job (plan, backup, rewrite, roll back), and `ProjectGate`, the question asked before a project opens. No ImGui. `editor/ProjectUpgradeUI.cpp` draws its windows. |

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
| **Engine version** | the runtime a game is exported with: Export Game copies `OkaySpacePlayer.exe` from the same install as the editor. Today it is always the editor's own version; there is no separate engine number. | a project's **chosen engine version**, `selected_engine_version=2.903.0` in `project.okayproj`, says which installed release opens (and so exports) it. No line = "the newest this launcher has". |
| **Project format** | a small whole number. It goes up ONLY when a saved file changes in a way an older editor cannot read. | `project_format=1` in `project.okayproj`. **No line means format 1**: every project saved before formats were numbered (including the owner's, and `examples/old_project`) is format 1. The running editor's format is `okayver::kProjectFormat` (`shared/ProjectVersion.hpp`), which must equal the format steps table's top (a test checks it). |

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

1. add a row to the format steps table, `BuiltinFormatSteps()` in `editor/ProjectUpgrade.cpp`: `from` (the old number),
   a short `name`, a one-line plain `summary` (the upgrade window shows it), `touches(rel)` (which files it may change) and
   `apply(rel, text)` (the migration: returns the new text, what it did and anything it could not keep). A scene format bump
   uses `SceneFilesStep(from, summary)`, which runs the scene migrations and the loader check (`CheckSceneFile`);
2. raise `okayver::kProjectFormat` by one;
3. in the release PR, add the release version to `okayver::FormatFirstVersions()`, so the launcher knows which installed
   editors read the new format;
4. add a test that upgrades a project of the old format.

Format steps (the table the upgrade window shows):

| Step | Migration function | What it changes |
|---|---|---|
| (none yet) | | Format 1 is the first numbered format. |

## 4. The rules

| The project's format is ... | The editor does |
|---|---|
| **the same** as this editor's (any version saved it: older, newer, none recorded) | opens it. No question, no backup. Saving changes the files saved and re-stamps `engine_version=` ("last saved with"); the format line is never added or changed. |
| **older** | asks: **Upgrade to format M...**, **Keep using vX** (the installed editor that last saved it; its line reads the old format), **Not now**. Nothing is changed until **Upgrade** is pressed. |
| **newer** (or unreadable) | refuses: "This project uses project format N, made by vX. This editor (vY) reads format M and older, so it can't open it safely. Nothing was changed." Buttons: **Open with vX** (when installed), **Update OkaySpace**, **Cancel**. |

- **Not now** and **Cancel** change nothing; the editor stays where it was (or shows the project chooser).
- **Keep using vX** writes `selected_engine_version=X` (the person's own choice, one line), closes this editor and starts
  vX on the project, as the old Keep did (`--keep-version`, the restart helper, one editor at a time). If vX is not
  installed: "vX is not installed. Open the launcher's Versions page to install it." with **Open launcher**, **Back**.
- `--keep-version` only marks the status bar `(kept)`; it never lets an editor open a project of another format.
- A development build has a format too, and follows the same rules (it still writes no `engine_version=`).
- The question is asked in every way a project is opened (startup chooser, File > Open Project Folder, Open Recent, Open,
  a scene from the Project panel or dropped in, the launcher's `--open`) and `EditorState::Load` refuses a scene of a project
  nobody answered for (`EditorState::beforeLoad` -> `ProjectGate::MayLoad`), as before.
- Old editors still open projects of their format: format 1 projects written by this editor have no new line they would
  trip on (`project_format=` and `selected_engine_version=` are unknown keys to them, skipped, and kept when they save).

## 5. Each project's chosen engine version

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

### The old `<Name> (backup v...)` folders

- Left exactly where they are; never moved or deleted on their own.
- Still listed (marked "full copy, made by an older editor"), with their size, **Open folder**, **Restore...** (puts back
  the files that upgrade rewrote, as before) and **Delete...** (asks first). The launcher's project list still hides them
  (`okayproj::IsUpgradeBackup`).
- Only folders that carry the backup marker (`.okay/upgrade_backup.txt`) can be deleted from here; a folder someone named
  "(backup ...)" by hand is listed with Open folder only.

## 7. What the upgrade window shows before the person accepts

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

## 8. Compatibility checklist

- [x] Every existing project, scene and prefab opens: no `project_format=` line = format 1 = today's format (test:
  `project_upgrade`, "every scene and project in examples/ and tests/data").
- [x] Nothing is upgraded without asking: same format opens with no prompt and no backup; older format waits for **Upgrade**.
- [x] Opening and saving changes only the stamp line (`engine_version=`) in `project.okayproj`.
- [x] Old editors still open format 1 projects (the new keys are unknown keys to them).
- [x] The launcher's installed versions, Versions page, **Open with** and `--keep-version` keep working.
- [x] Old full-copy backups are kept, listed, restorable, and deleted only after a yes.

## Command line and environment

| | |
|---|---|
| `--keep-version` / `--keep-version=<ver>` | the version was chosen on purpose for the `--open` project (status bar `(kept)`) |
| `OKAY_DEV=1` with `OKAY_FAKE_VERSION=2.855.0` | development builds only: the editor reports and stamps that version |

## Tests

`project_version` (versions, lines, the stamp, the format line, `ReadsFormat`, the Versions layout), `project_upgrade`
(the gate: same format silent, older asks, newer refused; the plan; the incremental backup; the disk failing at every step
in turn with byte-for-byte rollback; restore; old full copies listed and kept; examples and test data round trips),
`project_list` (backups never listed as projects), `launcher_versions` (badges by format, Open with the chosen version,
switching, compatible choices, pruning keeps chosen versions).

## Not done / unverified

- Nothing was run on Windows; the editor and launcher windows were compiled, not seen.
- The tidy (moving an old flat project's files into `Assets/`, `ProjectSettings/`...) still writes its own small backup
  `<Name> (backup before tidy)` next to the project (only the moved files); it is listed with the old backups.

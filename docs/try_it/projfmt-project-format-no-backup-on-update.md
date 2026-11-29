---
id: projfmt
row: | projfmt | Project format: no upgrade question and no backup copy after an editor update | Open any older project; File > Project Upgrade...; example `examples\old_project` | Tested headless (project_version, project_upgrade, editor_hooks, templates_work); the editor window and Windows not run |
---
## projfmt. Project format: no upgrade question and no backup copy after an editor update

**What it is.** Projects now carry a project format number (`project_format=1` in `ProjectSettings/project.okayproj`), separate from the version that last saved them. The editor asks to upgrade only when the FORMAT is older, so an editor update no longer asks, and no longer makes a full "(backup v...)" copy of the project every time. Old projects (no format line) are format 1, worked out from the version that saved them. The old backup folders are kept and listed, and are deleted only when you say so. Design: `docs/editor/project_upgrade.md` (step 1).

**Steps.**
1. Copy `examples\old_project` somewhere you can write (it was made by `2.1.0`), or use one of your own projects that already has "(backup v...)" folders next to it.
2. Open it from the launcher ("Open a project folder", or its card).
3. File > Project Upgrade...
4. In "Backups next to this project", press **Delete...** on one old backup, then **Cancel**; then **Delete...** again and **Delete**.

**What you should see.**
- Step 2: the project opens at once. No "Project version" question, and no new "(backup v...)" folder appears next to it.
- After you save (Ctrl+S), `ProjectSettings\project.okayproj` holds `engine_version=<this version>` and `project_format=1`.
- Step 3: "Project format 1", "Up to date: same project format. Nothing to upgrade, and no backup is needed.", and the Upgrade button greyed out. Old backup folders are listed with their file count and size.
- Step 4: Cancel keeps the folder; Delete removes that one folder (the project is untouched). A folder you named "(backup ...)" yourself can't be deleted from here.
- The launcher card may still show an "older" badge: badges by format are a later step.

**Status.** Tested on the build machine only (`test_project_version`, `test_project_upgrade`, `test_editor_hooks`, `test_templates_work`). The editor window was compiled, not seen; Windows was not run; no real old project of the owner was opened. A project in an older format can't be tried on a release yet: no format bump exists (every release writes format 1), so the upgrade question only appears in the tests.

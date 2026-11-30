---
id: okayinstaller-7
row: | okayinstaller-7 | OkayInstaller stage 7: long install paths, a damaged journal, cut-off versions recovered at start | `OkayInstaller.exe --quiet --install --accept-licence --dir <a folder of over 260 characters>`; a broken `.okayinstall\txn\plan.json`, then Versions > Verify files or OkayInstaller's Recovery page | Tests pass on Linux (`installer_hardening`, `installer_app`, `install_verify`, `launcher_versions`, also under ASan and UBSan); nothing was run on Windows |
---
## okayinstaller-7. Long install paths, a damaged journal, and cut-off versions recovered at start

**What it is.** Three fixes to our own installer's core (`docs/engine/okayinstaller_plan.md`, section 10d):
paths longer than 260 characters now work (the installer uses Windows' `\\?\` long-path form itself; no Windows setting
is changed); a journal that is damaged and cannot be read no longer blocks a folder for ever (you get a button that sets
it aside, kept, and checks every file); and an editor version whose install was cut off by a crash is put right when the
launcher starts, before any list can show it half-installed.

**Steps (a long path).**
1. Open a Command Prompt in the folder with `OkayInstaller.exe` (next to the Setup in the release, `build-win-installer`).
2. Run `OkayInstaller.exe --quiet --install --accept-licence --payload <the release folder> --dir "C:\OkayTest\` followed
   by about 150 letters, `\`, and another 150 letters, `"`.
3. Then `OkayInstaller.exe --quiet --verify --dir "<the same folder>"`, and `--uninstall` with the same folder.

**What you should see.** Exit code 0 for each (`echo %errorlevel%`): installed, all files right, removed. Before stage 7
the install failed and was put back.

**Steps (a damaged journal).**
1. In the launcher's install folder, make the folder `.okayinstall\txn` and in it a file `plan.json` with the text `broken`.
2. Start the launcher, Versions > THIS VERSION > **Verify files**.
3. Click **Set the damaged journal aside and check all files**.

**What you should see.** Step 2: a red message saying an earlier repair's journal is damaged, with the file's path, and
the button. Step 3: every file is checked (and any wrong ones repaired by themselves); the journal is now
`.okayinstall\txn-<date and time>.damaged` (kept; you may delete it). The same works in `OkayInstaller.exe`: it opens on
the Recovery page with the same button, or `OkayInstaller.exe --quiet --repair --dir <folder>` ends with exit code 13
and `--repair --set-aside-damaged-journal` fixes it.

**Steps (recovery at start).** Versions page: install an older version, and end the launcher in Task Manager while it
says "Installing". Start the launcher again.

**What you should see.** The cut-off version is not in the Installed list or in a project's "Open with"; the launcher's
log (`okay_update.log`) says `versions: recovered the version installs a crash had cut off`. Install it again normally.

**Not verified.** None of this was run on Windows: the long-path form, the manifest's `longPathAware` and the folder
rename are tested on Linux only.

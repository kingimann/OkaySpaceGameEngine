---
id: osmigrate
row: | osmigrate | OkayScript upgrade tool: `okayscript migrate` upgrades a project's scripts and scenes from the older syntax (a report first, a backup, then the upgrade; a second run changes nothing); the editor offers it when a project with old scripts opens | `Tools\okayscript.exe migrate <folder>`; File > Project Upgrade... > Upgrade scripts; example `examples\okayscript_old_project` | New on `claude2/okayscript-migrate-cmd`, not merged or released; tested on Linux (command, compiler checks, unit tests); the editor window and Windows not run |
---
## osmigrate. OkayScript upgrade tool (`okayscript migrate`, branch `claude2/okayscript-migrate-cmd`, not merged or released yet)

OkayScript's syntax changed in 2026-12 (type names such as `i32` became `int`, `void F()` became `function F()`,
`import std.math` became `import okay.math`, and more). Scripts written before that are refused by today's compiler
with errors such as OS2100 and OS2101. The upgrade tool rewrites them for you. It only reports until you ask it to
write, it copies every file it changes first, and running it again finds nothing more to do.

The example `examples\okayscript_old_project` is written in the old syntax on purpose: a script
(`Assets\Scripts\player.okay`), a scene whose object holds a script (`Assets\Scenes\old_scripts.okayscene`) and two
module files for the native compiler (`Tools\stats.okay`, `Tools\report.okay`).

**From the command line.** Open a Command Prompt in the folder where you unpacked the release.

1. Copy the example somewhere you can write: `xcopy /E /I examples\okayscript_old_project %USERPROFILE%\Desktop\oldscripts`
2. See what would change: `Tools\okayscript.exe migrate %USERPROFILE%\Desktop\oldscripts`
   You should see `4 file(s) looked at ...: 4 to upgrade, 0 refused, 0 already current.`, one `upgrade` line per
   file with what changes in it (for example `type names, declarations` for `Assets/Scripts/player.okay`), and at the
   end `Nothing was written (a dry run).` Add `--diff` to see each changed line (`-` old, `+` new).
3. Upgrade: `Tools\okayscript.exe migrate %USERPROFILE%\Desktop\oldscripts --apply`
   You should see `Upgraded 4 file(s). The old files are in ...\oldscripts\.okayscript-backup\<date-time>`. That
   folder holds the four old files and `MIGRATE.txt`, which lists them. Open `Assets\Scripts\player.okay` in Notepad:
   `i32 jumps = 0` is now `int jumps = 0` and `void on_start() {` is now `function on_start() {`.
4. Run it again: `Tools\okayscript.exe migrate %USERPROFILE%\Desktop\oldscripts` says `0 to upgrade` and
   `Nothing to upgrade.` (`--check` gives exit code 1 when something would change and 0 when nothing would.)
5. A file it does not understand is left alone: make a file `bad.okay` in the copy with the text
   `i32 x = 1` on one line and `str s = "never closed` on the next, then run step 3 again. You should see
   `REFUSED  bad.okay: the tool does not understand it: a string that is never closed on its line (line 2)`, exit
   code 3, and nothing written. `--skip-refused` upgrades the other files and still leaves that one as it is.

**In the editor.**

6. Copy the example again (a fresh copy), open the editor and **File > Open** its `Assets\Scenes\old_scripts.okayscene`.
   The Console shows `OkayScript: 4 files in this project use the older syntax. File > Project Upgrade... > Upgrade
   scripts upgrades them (a backup is made first).` and a window **OkayScript upgrade** asks; **Not now** closes it
   (set `OKAY_NO_SCRIPT_UPGRADE_OFFER=1` to get only the Console line).
7. **Show and upgrade...** (or **File > Project Upgrade...**) shows the part **OKAYSCRIPT IN THIS PROJECT** with the
   four files and what changes in each. **Upgrade scripts** asks to save if needed, upgrades them, says
   `Upgraded 4 file(s). The old files are in ...` and opens the scene again. **Open scripts backup** shows the copies.
8. Press **Play**: the Console shows `scene script start: Spinner` and, two frames later, `Spinner ticked 2 times`.
   Before the upgrade the scene's script did not run: the Console said `` `i32` is not a type in OkayScript any more:
   write `int` ``.

With the native compiler (the release's `Tools\okayscript.exe` from #1581 on, or `okayscript` built by
`okayscript/native/build.sh`), each upgraded
module file is also checked by the compiler, `public` is written before the members of `Limits` in
`Tools\stats.okay` (report.okay reads them; members are private to their type since 2026-12; the report lists
`visibility words` for that file), and `okayscript run Tools\report.okay` in the upgraded copy prints `count=3 sum=15`,
an empty line, `2` and `0`, `1`, `2`. An `okayscript.exe` without the native compiler (a release built when the
compiler could not be built) does not write the words: its report has a line
`note: this program has no native compiler, so members used outside their type were not made public ...`.
Unverified on Windows: this step was run on Linux only.

Verified on Linux: the command on the example and on 771 OkayScript files of the repository as they were on
2026-12-03 gives, byte for byte, what `scripts/okayscript_migrate_types.py` gives (607 upgraded; the 2 refused are
the repository's tests of syntax errors); the dry run, the backup, the second run, the refusals, "\r\n" files
(`okayscript_lang_migrate`, `okayscript_migrate_matches_script`); the native compiler's check and the upgraded
programs running (`okayscript/native/tests/commands.sh`). The editor file compiles. Not run: the editor windows (steps
6 to 8 are unverified), Windows, the release zip.

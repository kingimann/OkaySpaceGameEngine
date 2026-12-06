---
id: serun1
row: | serun1 | Script Editor: a Run button that runs OkayScript programs (live output, Stop, clickable errors) and game scripts, and a sidebar with Files, Outline, Problems, Search, Run and Examples pages | `Tools\OkaySpaceScriptEditor.exe` (and the editor's Script Editor window) | New on `claude2/script-editor-run`, not merged or released; verified on Linux by the Script Editor's OkayUI test and a real run of `hello.okay`; never run on Windows |
---
## serun1. Script Editor: Run both kinds of OkayScript, and a more useful sidebar (branch `claude2/script-editor-run`, not merged or released yet)

The Script Editor (`Tools\OkaySpaceScriptEditor.exe`, and the editor's Script Editor window, which is the same app) has a
**Run** button (a green triangle) and a **Stop** button (a square) at the right end of its menu row, beside a
**Run as** box. F5 is Run, Shift+F5 is Stop.

* A **program** (an OkayScript file with statements at the top, like `print("hi")`, or with `function main()`) is built
  and run by the OkayScript compiler, `Tools\okayscript.exe run <file>`. What it prints comes into the **Output** panel
  at the bottom while it runs. A mistake shows as a red line `file.okay:line:column: error ...`; click it and the file
  opens at that place. Stop ends the program.
* A **game script** (one with `on_start` / `on_update`, or that uses `Okay.`) runs in a small sandbox scene: start, then
  as many frames as the sidebar's Run page says (60 frames = one second of game time). Its `print` and log lines show in
  the Output panel.
* **Run as**: Auto (the default; it says which kind it picked), Game script, Program, or Script VM
  (`okayscript script <file>`). Your choice is remembered for each file.

The left **sidebar** now has pages, picked with the icons on its thin left rail: **Files** (the project tree with New File, New Folder and a "..."
button for Rename, Delete and Reveal; right-click a row for the same), **Outline** (the functions, classes and fields of
the open file; click one to go there), **Problems**, **Search** (Find in Files), **Run** (Run as, frames, arguments,
working folder, which compiler is used, recent runs) and **Examples** (the shipped OkayScript examples). Drag its right
edge to make it wider; click the icon of the page already shown (or press Alt+1) to fold it so only the rail stays. It remembers its page and
width.

Steps (in the folder where you unpacked the release, the one with `OkaySpace.exe`):

1. Start `Tools\OkaySpaceScriptEditor.exe`.
2. Open `examples\okayscript_native\hello.okay`: in the sidebar press **Examples** and click `hello.okay`
   (or File > Open Folder... and pick `examples\okayscript_native`, then click `hello.okay` in Files).
   The Run as box should say "Run as: Auto: Program".
3. Press the green **Run** button (or F5). The Output panel opens and should show, after a moment:
   ```text
   > okayscript.exe run hello.okay    (in the folder okayscript_native)
   Hello from compiled OkayScript!
   1 + 2 + ... + 100 = 5050
   Ended with exit code 0 after 0.xx s
   ```
4. Make a mistake: change `total = total + i` to `total = totl + i`, press Run. It saves the file first, then a red line
   `hello.okay:6:...: error ...` appears. Click it: the caret goes to that place. Undo the change and save.
5. A game script: in Examples click `player.okay` (under `scripting/okayscript`). Run as says "Auto: Game script". Press
   Run. The Output panel should show the lines the script prints or logs, then
   "Test run OK: start() + 60 update() frames (sandbox)" (this exact file was not tried on a release yet; the test
   suite checks the same path with its own small game script). On the sidebar's **Run** page set the frames to 600 (ten seconds
   of game time) and run again.
6. Stop: write a program that never ends, for example a new file (Files > New File, `forever.okay`) with
   `while (true) { }` and run it. Press the red **Stop** square (or Shift+F5): the Output panel says "Stopped after ...".
7. The sidebar: press **Outline** with `player.okay` open and click `on_update`; try Files > New Folder, rename it with
   "...", delete it. Drag the sidebar's right edge, close the program and start it again: the width and the page stay.

If Run says "No OkayScript compiler found", the Output panel lists every place it looked (beside the program, its
`Tools` folder, PATH). Put the path of `okayscript.exe` in the sidebar's Run page ("OkayScript compiler") and run again.

What is verified (Linux, this branch): the Script Editor's OkayUI test (`test_okayui_script_ide_app`) runs programs
through a stand-in compiler (output read while it runs, the error line opening its file at line 3 column 5, Stop with
Shift+F5 and with the API, Run as kept per file, the "not found" message), a game script's prints over 10 and 30 frames,
the Outline, Examples and Files pages, the collapse and the dragged width, with two new golden pictures; and it runs
`examples/okayscript_native/hello.okay` through the real native compiler built by `okayscript/native/build.sh`
(both lines seen in the Output panel). The program `okay-script-editor --run hello.okay` was also run under Xvfb.
Unverified: everything on Windows (the Windows child-process code, `CreateProcessW` with a job object, was written from
Microsoft's documentation and compiled only by reading; it has not been built or run), the editor's Script Editor window
(the editor is not built here), and Reveal in File Manager.

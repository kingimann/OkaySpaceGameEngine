---
id: ostools
row: | ostools | OkayScript tools: `okayscript fmt` (one layout for .okay files), Format Document and Rename Symbol (F2) in VS Code, types and variables for gdb, `okayscript profile` | `okayscript.exe fmt <folder>` from a test build (the native compiler); VS Code with the OkayScript extension; gdb and `profile` on Linux only | New on `claude2/okayscript-tools`, not merged or released; tested on Linux (fmt over every library and test file, language-server tests, a gdb session, a profile run); Windows and VS Code not run |
---
## ostools. OkayScript tools: fmt, rename, debugger variables, profile (branch `claude2/okayscript-tools`, not merged or released yet)

These need the native OkayScript compiler, `okayscript.exe` from a **test build** (the dev-build workflow puts it in
`Tools\`; the release's `Tools\okayscript.exe` is still the script runner and does not have `fmt`). Open a Command
Prompt in the folder where you unpacked the test build.

**Format files (`okayscript fmt`).**

1. Make a file `messy.okay` on the Desktop with Notepad, with these three lines:
   `function main() {`, `print(1+2)` and `}`.
2. Check it: `Tools\okayscript.exe fmt --check %USERPROFILE%\Desktop\messy.okay`. You should see the file's path,
   then `1 file(s) not formatted (okayscript fmt to format them)`, and exit code 1.
3. Format it: `Tools\okayscript.exe fmt %USERPROFILE%\Desktop\messy.okay`. You should see `formatted ...messy.okay`.
   Open it again: the middle line is now `    print(1 + 2)` (four spaces, spaces around `+`).
4. Run step 3 again: nothing is printed (a second run changes nothing). A whole folder works too:
   `Tools\okayscript.exe fmt --check examples` lists the files that are not in the standard layout and changes none.

**In VS Code** (with the OkayScript extension installed from `Tools\okayscript-vscode.vsix` and `okayscript.path` set
to the test build's `Tools\okayscript.exe`):

5. Open `messy.okay` (before step 3, or undo it), press Shift+Alt+F (Format Document): the same layout as step 3.
6. Make a folder with two files: `geometry.okay` (`module geometry`, then `public function Area(int w, int h) -> int {`,
   `    return w * h`, `}`) and `app.okay` (`import geometry`, then `print(geometry.Area(3, 4))`). Open the folder,
   open `app.okay`, put the cursor on `Area` and press F2, type `Surface`, Enter: both files change (`geometry.okay`'s
   declaration and `app.okay`'s call). Press F2 on `Surface` again and type `while`: VS Code shows that it is not a
   name that can be used, and nothing changes.

**Not on Windows yet.** The debugger information is DWARF, written into Linux programs only: on Linux,
`okayscript build --no-opt prog.okay -o prog` then `gdb ./prog`, `break prog.okay:5`, `run`, `info locals`, `print p`
shows the variables and structs (without `--no-opt` the optimizer removes some, and gdb says `<optimized out>`). A
Windows .exe has no debug information yet (that needs PDB files, not started). `okayscript profile prog.okay` works on Linux x86-64 only (it uses ptrace); on Windows it says so and stops.

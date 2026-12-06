---
id: osdebug
row: | osdebug | Debugging compiled OkayScript: `okayscript debug` opens a program in a debugger; every Windows .exe gets a .pdb beside it | `Tools\okayscript.exe debug examples\okayscript_native\debug_me.okay` (needs WinDbg or Visual Studio) | New on `claude2/okayscript-debug`, not merged or released; tested on Linux (gdb, LLDB) and on GitHub's Windows runner with the console debugger cdb (a breakpoint by source line, the variables, the stack); the WinDbg and Visual Studio windows are unverified |
---
## osdebug. Debugging compiled OkayScript (`okayscript debug`, PDB files)

What it is: `okayscript debug <file.okay>` builds a program for debugging (no optimization, so every variable can be
read) and opens it in a debugger. On Windows every program `okayscript build` makes now also gets a `.pdb` file beside
the `.exe`: that is the file Windows debuggers read to show functions, source lines and variables. Guide: the wiki's
Compiler Commands and Options, sections "okayscript debug" and "Debugging on Windows: the PDB".

Where: the release (from the first release after this is merged) and the test build from the "Dev build" workflow:
`Tools\okayscript.exe` and the example `examples\okayscript_native\debug_me.okay`.

You need a debugger. Either:
* WinDbg: open a Command Prompt and run `winget install Microsoft.WinDbg` (or install "WinDbg" from the Microsoft
  Store), or
* Visual Studio Community with "Desktop development with C++".

Steps on Windows:
1. Open a Command Prompt in the folder where you unpacked the release or test build (the one with `OkaySpace.exe`).
2. Run `Tools\okayscript.exe debug --no-launch examples\okayscript_native\debug_me.okay`.
   You should see lines `exe ...\debug_me-debug.exe`, `pdb ...\debug_me-debug.pdb`, `debugger <path>` (or `none`) and
   `command ...`. The two files are now in `examples\okayscript_native`.
3. Run `Tools\okayscript.exe debug examples\okayscript_native\debug_me.okay`.
   * With **WinDbg**: WinDbg opens, loads the program and stops at `main` (it was told `bu main; g`). Open
     `examples\okayscript_native\debug_me.okay` in WinDbg (File > Open source file), click on the line
     `print($"{title} {p.name}: {total}")` and press F9 (breakpoint), then F5 (go). It should stop there. The Locals
     window should list `p`, `bonus`, `hits`, `seen`, `title` and `total` with values: `bonus` 2, `total` 47, and `p` as
     a `Player *` (a pointer: expand it to see `name` and `level` 4). The Call Stack should show `Score` (line 22) then
     `main` (line 28); the frame under `main` is the program's start code and may carry a wrong name. F10 steps one line.
   * With **Visual Studio**: Visual Studio opens with the program as a project. Press F11: it should stop at the first
     line of `main` in `debug_me.okay`. Set a breakpoint on the `print($"{title} ...` line in `Score`, press F5, and look
     at the Locals window as above.
   * With **neither**: the command prints how to install one and how to open the program by hand, and exits with code
     69 (check with `echo %ERRORLEVEL%`).
4. Optional: `set OKAYSCRIPT_DEBUGGER=C:\path\to\cdb.exe` (or windbg.exe) and run step 3 again to choose the debugger.
5. A plain build also writes the PDB: `Tools\okayscript.exe build examples\okayscript_native\hello.okay -o hello.exe`
   leaves `hello.exe` and `hello.pdb`.

What you should see: the debugger shows the `.okay` source, stops at lines, and shows the variables with their values
(numbers, the struct `p`, the `List` `hits` and the `Map` `seen` as their fields, the string `title`). A `List` and a
`Map` show their raw fields on Windows (items pointer, count, room); only gdb on Linux shows their items as a list.

Linux (what was run): `okayscript debug examples/okayscript_native/debug_me.okay` starts gdb; `break debug_me.okay:22`,
`run` stops at `Score (p=..., bonus=2)`; `info args` shows `p = {name = "ann", level = 4}` and `bonus = 2`; `info locals`
shows `hits = List<int>, 2 items = {3, 5}`, `seen = Map<string_view, int>, 1 items = {["ann"] = 4}`, `title = "hero"`,
`total = 47`; `bt` shows `Score` then `main`.

Status: on Linux, gdb as above; the PDB is checked by our own reader on every Windows test program, LLVM's
`llvm-pdbutil` reads it without errors, and LLDB finds lines, functions, variables and types in it. On Windows (GitHub's
runner, every CI run): `okayscript debug --no-launch debug_me.okay` builds the .exe and .pdb (it found Visual Studio
there), and the console debugger `cdb` stops at `debug_me.okay:22` and lists `int bonus = 0n2`, `int64 total = 0n47`,
`p`, `hits`, `seen` and `title` with their types, and the stack `Score` (line 22), `main` (line 28). **Not run:** the
WinDbg and Visual Studio windows, and `okayscript debug` actually starting them. If a step fails, the PDB or the
debugger search is wrong: tell us which debugger and what it said.

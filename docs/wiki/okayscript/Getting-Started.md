# Getting Started

This page takes you from a fresh checkout of the repository to a running OkayScript program. It shows how to build
the `okayscript` command, write a first program, check it, build it into an executable, run it, and build it for the
other two targets (Linux on ARM64 and Windows on x86-64). Everything here was run on a Linux x86-64 machine while
this page was written.

Contents

- [What you need](#what-you-need)
- [Build the compiler](#build-the-compiler)
- [The first program](#the-first-program)
- [check, build and run](#check-build-and-run)
- [What a mistake looks like](#what-a-mistake-looks-like)
- [Targets](#targets)
- [Arguments and exit codes](#arguments-and-exit-codes)
- [Several files](#several-files)
- [Program files, module files and script mode](#program-files-module-files-and-script-mode)
- [Editor support](#editor-support)
- [Next steps](#next-steps)

## What you need

Status: **Implemented** (building the compiler on Linux x86-64). **Experimental**: the Windows build of the compiler.

- A Linux machine (x86-64) with `bash` and a C++17 compiler (`g++`). The compiler is built by a plain shell script,
  not CMake. (The engine's CMake build runs the same script with `--compiler-only` when it compiles engine systems
  written in OkayScript, and the Windows releases carry a ready `Tools\okayscript.exe`.)
- About 300 MB of free disk space for the build folder (`okayscript/native/build/` was 262 MB here).
- To build `okayscript.exe` for Windows: the MinGW cross-compiler `x86_64-w64-mingw32-g++`. Windows releases and test
  builds of the engine carry it as `Tools\okayscript.exe`, so on Windows you can skip building it:
  `Tools\okayscript.exe build hello.okay` makes `hello.exe` (try `examples\okayscript_native`).

## Build the compiler

From the root of the repository:

```text
JOBS=2 bash okayscript/native/build.sh
```

`JOBS` is how many C++ files are compiled at once (default 2). When it ends it prints
`built .../okayscript/native/build/okayscript`. That one file is the whole tool: the native compiler, the
standard library (built into it as text) and the script VM. It needs no other files at run time.

Other forms of the same script:

| Command | What it does |
|---|---|
| `bash okayscript/native/build.sh` | builds `okayscript/native/build/okayscript` and the test helpers |
| `bash okayscript/native/build.sh --test` | then runs the full exit test on all three targets (a long run) |
| `SAN=1 bash okayscript/native/build.sh --test` | the same with AddressSanitizer and UBSan, into `build-san/` |
| `bash okayscript/native/build.sh --windows` | cross-compiles `build-win/okayscript.exe` with MinGW |

A rebuild only recompiles the C++ files that changed. To use the command by its name, add the folder to your `PATH`
or call it with its full path. The rest of this page writes plain `okayscript`.

## The first program

Status: **Implemented** (top-level statements, design note 65).

A program is a file of statements. They run from top to bottom; there is no `main` to write and no `module` line.
This one line is a whole program:

```okayscript run
print("Hello, world!")
```

```output
Hello, world!
```

- `print(x)` writes one number, `bool`, `char` or `string_view` and then a newline. `print()` writes only a newline.
- Save it as `hello.okay` and run it with `okayscript run hello.okay`.

Declarations (functions, structs, classes, enums, constants) can stand anywhere between the statements, before or
after the code that uses them. A slightly bigger program with a function, a loop and a variable:

```okayscript run
function Square(int n) -> int {
    return n * n
}

int total = 0
for (int i = 1; i <= 4; i++) {
    print(Square(i))
    total += Square(i)
}
print(total)
```

```output
1
4
9
16
30
```

## check, build and run

| Command | What it does |
|---|---|
| `okayscript check file.okay` | reads and type-checks the program and every file it imports. Writes nothing. Exit code 0 when it is correct, 2 when it has a mistake. |
| `okayscript build file.okay` | compiles to an executable next to the source: `file` on Linux targets, `file.exe` for windows-x64. `-o name` picks the name. |
| `okayscript run file.okay [args...]` | builds into a private temporary file, runs it with the arguments, deletes it, and ends with the program's own exit code. Options for `run` (`--release`, `--no-opt`) go **before** the file name: everything after it is passed to the program. |
| `okayscript build file.okay --release` | the same, with integer overflow wrapping instead of panicking and more optimization (inlining). |

So, for `hello.okay`:

```text
$ okayscript check hello.okay
$ okayscript run hello.okay
Hello, world!
$ okayscript build hello.okay -o hello
$ ./hello
Hello, world!
```

The executable is a static program: it does not need OkayScript, a C library or anything else installed to run.
Every option is on [Compiler Commands and Options](Compiler-Commands-and-Options).

## What a mistake looks like

The compiler stops at the first mistake. It prints the file, line and column, an error code, a short message, the
source line and a caret under the column, and ends with exit code 2.

```okayscript error=OS2002
int count = true
```

```text
oops.okay:1:13: error OS2002: expected int, found bool
    int count = true
                ^
```

The codes are explained on [Common Errors and Solutions](Common-Errors-and-Solutions). A mistake found while the
program runs (an index out of range, an integer overflow, a division by zero) is a *panic*: the program prints
`panic: ...` and where it happened, and ends with exit code 70.

```okayscript panic
int[3] a = [1, 2, 3]
int i = 5
print(a[i])
```

```text
panic: index out of bounds (index 5, length 3)
  at main (bounds.okay:3:8)
```

## Targets

Status: **Implemented** for linux-x64. **Experimental** for linux-arm64 and windows-x64: every test program is run
for them in our ARM64 simulator and through Linux stand-ins for `kernel32.dll`, and a selection of 36 programs
is run on real Windows and ARM64 machines by the `okaycodegen-run` workflow.

| Target | What `build` writes |
|---|---|
| `linux-x64` (the default on Linux) | a static x86-64 Linux ELF executable |
| `linux-arm64` | a static AArch64 Linux ELF executable |
| `windows-x64` (the default for `okayscript.exe` on Windows) | a Windows x64 console program (`.exe`) that imports only `kernel32.dll` |

```text
$ okayscript build hello.okay --target windows-x64        # writes hello.exe
$ okayscript build hello.okay --target linux-arm64 -o hello-arm64
$ okayscript check hello.okay --target windows-x64        # checks with that target's rules
```

`run` only runs programs for the machine it is on; for another target, `build` it and copy it there. A few things
differ per target (raw system calls, `export "C"` executables); [Platform Compatibility](Platform-Compatibility) lists
them.

## Arguments and exit codes

A `return` with an `int` at the top level ends the program with that number as its exit code (`return` alone, or
the end of the file, gives 0).

```okayscript run exit=3
print("leaving with 3")
return 3
```

```output
leaving with 3
```

Command-line arguments come from `okay.os`. `os.Args()` gives a `List<string>`; item 0 is the program's own path.

```okayscript run
import okay.os

List<string> a = os.Args()
print(a.Length())
```

```output
1
```

A run with arguments (shown as text, because the example checker passes none). `args2.okay` is the program above
with the `print` line replaced by
`for (unsigned long i = 1; i < a.Length(); i++) { print(a[i].AsStr()) }`, which skips item 0:

```text
$ okayscript run args2.okay one "two words"
one
two words
```

`foreach` does not work on a `List` (only on arrays, slices and `string_view`); use an index loop as above.

## Several files

`import name` reads `name.okay` beside the importing file (then beside the main file, then the standard library).
Only names marked `public` can be used from another module, written `module.Name`.

```okayscript file=geo.okay
module geo

public struct Point {
    public int x
    public int y
}

public function Dist(Point a, Point b) -> int {
    return Abs(a.x - b.x) + Abs(a.y - b.y)
}

function Abs(int v) -> int {
    if (v < 0) {
        return -v
    }
    return v
}
```

```okayscript run
import geo

var p = geo.Point { x = 1, y = 2 }
var q = geo.Point { x = 4, y = 6 }
print(geo.Dist(p, q))
```

```output
7
```

Build the main file only (`okayscript build main.okay`); the compiler finds the others through `import`. An imported
file always starts with `module` and its name and holds only declarations, so importing it never runs anything. The
rules are on [Language Reference](Language-Reference#modules-and-imports).

## Program files, module files and script mode

Status: **Implemented**.

- A **program file** has no `module` line. Its top-level statements are the program. It may also have an explicit
  `function main()` instead of top-level statements (not both: OS2110).
- A **module file** starts with `module name`. It holds declarations only (a statement at its top level is OS2111)
  and is meant to be imported. The file you build may also be a module file with a `function main()`; that is the
  older form of a program and still works.
- The **command** says how a file runs, not the file: `build`, `run` and `check` use the native compiler;
  `okayscript script file.okay` runs the file on the OkayScript virtual machine, the dynamic scripting mode the engine
  uses for game scripts (numbers are 32-bit floats there, variables hold any value, `function` declares a function).
  `okayscript file.okay` with no command is the same as `okayscript script file.okay`.

```okayscript vm
var x = 2
function twice(v) { return v * 2 }
print(twice(x) + 1)
print("hi " + "there")
```

```output
5
hi there
```

The same text can mean different things in the two modes: `7 / 2` is `3` natively (integer division) and `3.5` on the
VM, and a top-level variable is a local of the program natively but a global on the VM. So always say which one you
want: `okayscript run` or `okayscript script`. `okayscript script` on a module file is refused ("this is a module
file"). [Scripts and Programs](Scripts-and-Programs) has the table of what works in each way and the same job written
both ways; the script mode's own guide is `docs/scripting/okayscript.md`.

**Upgrading old files.** A project written with the older syntax (`i32`, `void F()`, `std.math`) is upgraded by
`okayscript migrate <project folder>`: a report first, then `--apply` with a backup
([Compiler Commands and Options](Compiler-Commands-and-Options#okayscript-migrate)).

## Editor support

Status: **Implemented** (`okayscript lsp`); **Experimental** (the VS Code extension).

`okayscript lsp` is a language server (the Language Server Protocol, which editors use to show errors, hovers and "go to
definition"). The VS Code extension in `tools/okayscript-vscode/` starts it. Details are on
[Compiler Commands and Options](Compiler-Commands-and-Options).

The engine's own **Script Editor** (`Tools\OkaySpaceScriptEditor.exe` in the Windows release, and the editor's Script
Editor window) runs a program for you: open the file and press **Run** (F5, the green triangle at the right of its menu
row). It calls `okayscript run <file>` (found beside the Script Editor, in its `Tools` folder, on PATH, or where its Run
page says), shows what the program prints in its **Output** panel while it runs, turns each `file:line:col: error` line
into a link to that place, and **Stop** (Shift+F5) ends the program. "Run as" chooses between a program (`okayscript
run`), the script VM (`okayscript script`) and a game script (the engine's sandbox scene); Auto decides from the file:
statements at the top or `function main()` make a program, `on_start` / `on_update` or `Okay.` a game script.
Status: **Implemented** on Linux (tested); the Windows build of this part is unverified.

## Next steps

- [Language Reference](Language-Reference): every rule of the language in one place.
- [Data Types and Variables](Data-Types-and-Variables) and [Functions and Control Flow](Functions-and-Control-Flow).
- [Working Code Examples](Working-Code-Examples): complete programs, including async tasks, events, JSON, networking
  and a game script.
- [Scripts and Programs](Scripts-and-Programs): compiled programs and game scripts side by side.
- [Common Errors and Solutions](Common-Errors-and-Solutions) when the compiler says no.

Sources: `okayscript/native/build.sh`, `okayscript/native/src/Driver.cpp` (commands, exit codes, default output
names), `shared/ScriptIdeAppRun.cpp` (the Script Editor's Run), `okayscript/native/src/Frontend.cpp` (where imports are found), `okayscript/native/src/Target.cpp`,
`okayscript/okay/os.okay`, `docs/scripting/okayscript_systems_design.md` sections 20 and 31.

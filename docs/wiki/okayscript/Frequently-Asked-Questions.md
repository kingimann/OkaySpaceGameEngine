# Frequently Asked Questions

Short, honest answers to the questions people ask first about OkayScript: what it is, where it runs, how it
handles memory and errors, how fast it is, what it cannot do yet, and why some familiar things are missing. Each
answer links to the page with the details.

Contents

- [The language](#the-language)
- [Running and platforms](#running-and-platforms)
- [Memory, safety and errors](#memory-safety-and-errors)
- [Speed](#speed)
- [Missing features](#missing-features)
- [Tools and debugging](#tools-and-debugging)
- [The project](#the-project)

## The language

**What is OkayScript?**
OkaySpace's own programming language. Its compiler turns a `.okay` file into a native executable for Linux x86-64,
Linux ARM64 or Windows x64: `okayscript run hello.okay`. A program needs no `main` and no `module` line;
`print("hi")` alone is a whole program. The same `okayscript` command also runs a file on a bytecode virtual machine
(`okayscript script game.okay`); that is the dynamic scripting mode the engine uses for game scripts. See [Home](Home).

**Are compiled programs and game scripts the same language?**
The same family of syntax, but two different sets of rules, and the command picks which one runs a file. With
`okayscript run`, `build` or `check` every value has a fixed type checked while compiling, `int` is a real 32-bit
integer, scoping is lexical, and there is no `null`. With `okayscript script` (and in the engine) numbers are floats,
variables can hold any value and scoping is dynamic. So the same text can print different things: `7 / 2` is `3` in a
program and `3.5` in a script. A file with a `module` line is always compiled: the VM refuses it. [Scripts and
Programs](Scripts-and-Programs) has a table of what works where; the script guide is `docs/scripting/okayscript.md`.
One shared lexer is done; one parser and one checker for both are **Planned**.

**Does it look like C, C++ or C#?**
The surface is C-family and type-first (`function Add(int a, int b) -> int { .. }`, `for`, `while`, `switch`), with optional
semicolons. The rules are its own: parameter modes (`ref`, `own`), no `null`, no implicit narrowing, `switch` without
fall-through, `match` that must cover every case, typed errors. The
[C++ to OkayScript Migration Guide](Cpp-to-OkayScript-Migration-Guide) maps C++ habits to OkayScript.

**Are the type names the same as in C++?**
The words are (since 2026-12-04): `signed char`, `short`, `int`, `long`, `unsigned char` ... `unsigned long`,
`float`, `double`, `bool`, `char`, `string`, `string_view`. The sizes are not left to the platform: they are fixed and
the same on every target, so `long` is 64-bit also on Windows. `char` is one Unicode character (4 bytes), and the
8-bit integers are `signed char` and `unsigned char`. The older names (`i32`, `u8`, `f64`, `str`, `String`, ...) and
spellings such as `long long` are refused with OS2100. See [Data Types and Variables](Data-Types-and-Variables#integers).

**Is there a formal grammar?**
The grammar sketch is in `docs/scripting/okayscript_systems_design.md` section 1.4 (it also shows planned parts).
What the compiler accepts today is on [Language Reference](Language-Reference); the parser
(`okayscript/native/src/ModuleParser.cpp`) is the final word.

**Is Unicode supported?**
Yes for text: `string_view` and `string` hold UTF-8, `char` is a full Unicode character, `foreach` over a `string_view` decodes
UTF-8, and slicing a `string_view` in the middle of a character panics. Names in code are ASCII only. There is no Unicode
case mapping or normalization (no third-party data tables, by the project's rules).

## Running and platforms

**Which platforms can I compile for?**
`--target linux-x64` (default on Linux), `linux-arm64`, `windows-x64` and `wasm32`. Status: linux-x64 **Implemented**;
linux-arm64 and windows-x64 **Experimental**: every test program runs for them in our own ARM64 simulator and through
Linux stand-ins for `kernel32.dll`, and 36 programs (plus 11 C interop programs) run on real Windows and ARM64 machines in the
`okaycodegen-run` workflow. wasm32 (WebAssembly in a browser) is **Experimental** since 2026-12-12: most test programs
run in headless Chromium, threads included (in Web Workers), without files or sockets. macOS, Windows on ARM, Android and iOS targets are not
started. See
[Platform Compatibility](Platform-Compatibility).

**Does a compiled program need a runtime or the C library?**
No. The executable is static and self-contained: on Linux it uses system calls directly, on Windows it imports only
`kernel32.dll`. The standard library is OkayScript code compiled into each program.

**Can the compiler itself run on Windows?**
`bash okayscript/native/build.sh --windows` cross-compiles `okayscript.exe` with MinGW, and the engine's Windows
releases and test builds carry it as `Tools\okayscript.exe` (`Tools\okayscript.exe build hello.okay` makes `hello.exe`;
`examples\okayscript_native` has a hello program and a small benchmark). GitHub's okaycodegen-run job builds and runs
those examples with it on a real Windows machine (**Experimental**: nothing more than that has run on Windows). There is no macOS build of the compiler.

**Can the engine run compiled OkayScript yet?**
For its own parts, yes; for game scripts, not yet. Some engine systems are written in OkayScript and compiled into the
engine when it is built (`cmake/OkayScriptSystems.cmake`, list in `docs/status/okayscript_migration.md`), each with its
C++ version kept as a fallback. Game scripts in the editor and player run on the VM. Compiling game scripts natively
(`GameScripts.dll`) is **Planned** (roadmap stage 15). See [Scripts and Programs](Scripts-and-Programs).

**How do I read command-line arguments, environment variables, files?**
`okay.os` (`os.Args()`, `os.Env(..)`, clocks, `os.Run` for child processes) and `okay.fs` (read, write, list, stat,
make and remove files and folders). See [Standard Library Reference](Standard-Library-Reference). There is no
ready-made "read a line from standard input" function yet (**Planned**). Network sockets are in `okay.net`
([Standard Library Reference](Standard-Library-Reference#okaynet)).

## Memory, safety and errors

**Is there a garbage collector?**
No. Every value has one owner and is cleaned up when the owner ends (a destructor runs by itself, then the
fields are cleaned up). Values move instead of being copied when they own memory, and the compiler refuses using a
moved value (OS2059). `class` objects are shared and reference-counted; there is no cycle collector, so use `weak`
fields for back links. See [Memory Management](Memory-Management).

**Is there `null`?**
No. A value that may be missing is `T?` (`Optional<T>`, with `None` and `Has(v)`), taken apart with `match`.

**Is it memory-safe?**
Outside `unsafe` blocks: indexes and slices are bounds-checked, there are no null pointers, moved values cannot be
used, borrows of `ref` parameters and lambdas cannot escape, and data races on module variables are refused when a
program uses threads. A `string_view` taken from a `string` is checked so it cannot outlive the
`string` (the view rule, OS2155 to OS2158, since round E5). Known gaps (**Incomplete**): the same rule for array
slices (`T[]`), and `unsafe` code is trusted. See [Memory Management](Memory-Management).

**What does exit code 70 mean?**
The program panicked: it found a bug (index out of range, integer overflow, division by zero, a missing map key, ...).
Standard error has `panic: <message>` and a stack trace with file, line and column.
[Common Errors and Solutions](Common-Errors-and-Solutions#runtime-panics) lists every message.

**Does integer overflow wrap?**
In a normal build, overflow of `+ - *`, unary `-`, `++` and `--` panics. With `okayscript build --release` it wraps
(two's complement). The operators `+%`, `-%` and `*%` wrap in every build. Division by zero and
shifts past the width always panic.

**Are there exceptions?**
No exceptions and no unwinding. Errors are typed values: `function F(..) -> R throws E`, `throw`, `try F(..)`, `F(..) catch v`,
`try { } catch (E e) { }`, and the compiler refuses an ignored error (OS2090). Panics are for bugs and cannot be
caught. See [Functions and Control Flow](Functions-and-Control-Flow#typed-errors-throws-try-catch).

## Speed

**How fast is compiled OkayScript?**
The project's target is: with `--release`, within 2x of `g++ -O2` on every benchmark in
`okayscript/native/tests/bench/` and 1.3x on their geometric mean, with the same output bit for bit. It was met on
2026-12-03, and after speed round F1 (2026-12-05) the geometric mean over 19 benchmarks is about even with
`g++ -O2` (0.97 and 1.00 in two runs on a loaded machine). The owner's next goals are 0.90, then 0.75 where it can be
reached ([Faster Than C++](Faster-Than-Cpp)). Every change to the compiler or standard library is checked against
stored instruction counts so it does not get slower. `okay.math` functions are still slower than the C library's
(about 2.1x in wall clock on 2026-12-04; the goal is 2x). Numbers and method: [Performance and Benchmarks](Performance-and-Benchmarks).

**What does `--release` change?**
Integer overflow wraps instead of panicking, and the optimizer does more: it inlines small functions, moves
loop-invariant code, turns small `if`s into conditional moves, and checks an array's bounds once before a loop when it
can prove every index of the loop is inside. Bounds checks, division checks and the other panics stay on (a check
moved out of a loop still panics with the same message).

## Missing features

**Why can't I write `x++` inside an expression, `a ? b : c`, or `a = b = c`?**
They are not in the language: `++`, `--` and assignments are statements, and there is no conditional operator. This
keeps every change to a variable on its own line. Use an `if`/`else`.

**Does `foreach` work on a `List` or a `Map`?**
Yes, since round E6: `foreach (x in list)`, `foreach (k, v in map)`, `foreach (ref x in list)` to change items in
place, and `for i in 0..n` for a range. See [Arrays and Collections](Arrays-and-Collections).

**Is there function overloading?**
No, on purpose: a call always has one meaning. Use different names, or default argument values.

**Is there inheritance?**
Not of fields. Use interfaces (`interface Shape { double Area(this) }`, `struct Circle : Shape`) and composition. An
interface method may have a default body that every struct without its own gets, an interface may extend one other
(`interface Solid : Shape`), and `extend Type : I { .. }` adds an interface and methods to an existing type. See
[Structures and Objects](Structures-and-Objects#default-method-bodies).

**How do I write code for one operating system only (`#ifdef`)?**
With a `when` block: `when os == windows { .. } else { .. }`, also on `arch`, `release` and `debug`. Only the kept
branch is checked. See [when](Functions-and-Control-Flow#when-choices-made-while-compiling).

**Is there string interpolation or `+` on strings?**
Interpolation, yes (round E5): `$"hp {hp}, id {id:x8}"`. `+` on `string_view` is refused (OS2012): write
`$"{a}{b}"`, or build with `string`: `s.Append("x")`. See [Language Reference](Language-Reference#interpolated-strings).

**Is there `async`/`await`?**
Yes, since 2026-12-05, in compiled programs and in game scripts. In a program, `async function F() -> T` gives a task
run on a pool of worker threads, and `await` waits for it without holding a thread. In a game script, tasks take
turns once a frame and `delay(ms)` counts game time. What is not done: async methods, `await` inside a larger
expression in programs, and awaiting a socket. See [Multithreading and Async](Multithreading-and-Async#async-and-await).

**Is there networking?**
Yes, in compiled programs: `okay.net` has TCP, UDP, name lookup and a poller (one thread serving many connections).
Not yet: TLS (encrypted connections), awaiting a socket from `async` code, and runs on real Windows and ARM64 machines.
Game scripts have no network access. See [Standard Library Reference](Standard-Library-Reference#okaynet).

**What else is not there yet?**
Number suffixes, the conditional operator `a ? b : c` (use
`if` as a value), async methods, a cycle collector for
classes (on purpose: use `weak`). Each is refused with an error rather than half working. Plans and their order:
[Language Development Roadmap](Language-Development-Roadmap).

**Can I use third-party OkayScript libraries or a package manager?**
There is no package manager. A program is its own files plus the standard library built into the compiler; `import`
finds files beside the importing file or beside the main file.

## Tools and debugging

**Is there editor support?**
Yes: `okayscript lsp` is a Language Server Protocol server (errors while typing, hover, go to definition, completion),
and `tools/okayscript-vscode/` is a VS Code extension that starts it. See
[Compiler Commands and Options](Compiler-Commands-and-Options).

**How do I debug a compiled program?**
Panics print a stack trace with file, line and column. linux-x64 executables carry DWARF 5 debug information (lines,
types, functions, parameters and local variables) and unwind tables, so gdb can stop at a line, show `info locals` and
print a struct (build with `--no-opt` to keep every variable; tested with gdb 15.1 on 2026-12-06; see [Compiler Commands and Options](Compiler-Commands-and-Options#debugging-with-gdb)).
`okayscript debug <file.okay>` builds with `--no-opt` and opens the program in gdb (Linux, with printers for `List`,
`Map` and `string`) or in WinDbg or Visual Studio (Windows: every windows-x64 .exe gets a PDB beside it; **not yet tried
in those debuggers**, see [okayscript debug](Compiler-Commands-and-Options#okayscript-debug)). `okayscript profile`
lists the busiest functions and lines (Linux x86-64). `okayscript build --ir` prints the compiler's intermediate code, `--asm` the x86-64 assembly, and `--map`
writes which functions came from which module.

**Why does the compiler stop at the first error?**
It is built that way today: one error with a code, a position and a short message, then exit code 2. Fix it and
compile again.

## The project

**Was any of it copied from another compiler?**
No. The project's rules forbid copying code from other projects. The compiler, code generator, linkers and standard
library were written from language and file-format specifications, CPU manuals and general algorithms, and each design
note section says what it was written from.

**Is OkayScript written in OkayScript?**
Not yet. The compiler is C++ (`okayscript/native/src/`, `tools/okaycodegen/`). The first self-hosting step is done:
the OkayScript lexer has been ported to OkayScript (`okayscript/native/selfhost/lexer.okay`) and gives the same tokens
as the C++ one. The rest of the compiler follows the plan in `docs/scripting/okayscript_systems_design.md` section 9.

**Where is the truth when this wiki and the compiler disagree?**
The compiler and its tests (`okayscript/native/tests/`). Every example on these pages is compiled and run by
`python3 scripts/wiki_examples.py`, so the examples cannot drift; the prose can, and should then be fixed.

Sources: `okayscript/native/src/Driver.cpp`, `okayscript/native/build.sh`, `okayscript/okay/`,
`docs/scripting/okayscript_systems_design.md` (sections 1, 9, 20, 23, 31, 32, 35, 38), `CLAUDE.md` rule 2b (the speed
target), `.github/workflows/okaycodegen-run.yml`.

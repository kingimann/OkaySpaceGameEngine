# OkayScript

OkayScript is OkaySpace's own programming language, written from scratch for this engine. One command, `okayscript`,
does two jobs, and the command says which. It is a **native compiler**: `okayscript build`, `run` and `check` type-check
a program and compile it straight to a real executable program for Linux on x86-64, Linux on ARM64 or Windows on
x86-64, with no C library and no other compiler involved. A program needs no `main` and no `module` line:
`print("Hello World")` alone is a whole program. And it is a **script runner**: `okayscript script file.okay` (or
the bare `okayscript file.okay`) runs a file on the OkayScript bytecode virtual machine (VM), the dynamic scripting
mode the engine uses for game scripts. This wiki is mainly about the native compiler; the script mode has its own
internal guide (`docs/scripting/okayscript.md`).

Contents

- [What OkayScript is](#what-okayscript-is)
- [A first program](#a-first-program)
- [What works today](#what-works-today)
- [What is not there yet](#what-is-not-there-yet)
- [Status words used on every page](#status-words-used-on-every-page)
- [All pages](#all-pages)

## What OkayScript is

- **Our own language and compiler.** The lexer, parser, type checker, lowering, optimizer, machine-code writers and
  linkers are all written in this repository (`okayscript/`, `okayscript/native/`, `tools/okaycodegen/`). No code was
  taken from another compiler.
- **Type-first, C-family syntax.** `function Add(int a, int b) -> int { return a + b }`. Semicolons are optional. Types are known
  at compile time; there is no `null` (an optional value is `T?`).
- **Memory without a garbage collector.** Values have one owner and are cleaned up when their owner ends (a
  destructor runs by itself). Parameters say whether they read (`T x`), change (`ref T x`) or take (`own T x`)
  their argument, and the compiler checks it. `class` objects are reference-counted. Raw pointers (`ptr<T>`) exist but
  only inside `unsafe` blocks.
- **Safe by default at run time.** Array indexes, slices, integer overflow and division by zero are checked. A failed
  check is a *panic*: the program prints `panic: ...` and a stack trace and ends with exit code 70. `--release` turns
  the integer overflow check off (numbers then wrap); the other checks stay.
- **No C library.** Programs talk to the operating system directly: Linux system calls on Linux, and only
  `kernel32.dll` on Windows. The standard library (`okayscript/okay/`) is OkayScript, built into the compiler.

## A first program

```okayscript run
print("Hello, world!")
```

```output
Hello, world!
```

Save it as `hello.okay` and run `okayscript run hello.okay`, or build an executable with
`okayscript build hello.okay -o hello`. [Getting Started](Getting-Started) has the whole setup.

## What works today

Status: **Implemented** on linux-x64, linux-arm64 and windows-x64 unless a line says otherwise: each feature passes its
tests for all three targets. The linux-arm64 and windows-x64 targets as a whole are **Experimental**, because most of
their testing is in our simulator and stand-ins ([Platform Compatibility](Platform-Compatibility)). Every feature has test programs in `okayscript/native/tests/` (`run/` with exact output, `panic/`,
`bad/` with the exact first error line). linux-arm64 programs are run in our own ARM64 simulator and windows-x64 programs through Linux "stand-ins" for
`kernel32.dll` in the normal test run; a selection of 36 programs (`okayscript/native/tests/target_programs.sh`)
is also run on real Windows x64 and real ARM64 Linux machines by the `okaycodegen-run` workflow.

| Area | What you get | Page |
|---|---|---|
| Numbers | `signed char`, `short`, `int`, `long` and `unsigned char` ... `unsigned long` (C++ names, sizes fixed on every target: `long` is 64-bit), `float`, `double`, `bool`, `char` (a Unicode character); wrapping operators `+%`, `-%`, `*%` | [Data Types and Variables](Data-Types-and-Variables) |
| Text | `string_view` (a borrowed UTF-8 view), `string` (owned, growable), interpolation `$"hp {hp}, id {id:x8}"`, text methods (`Find`, `Split`, `Trim`, `Replace` ...) | [Data Types and Variables](Data-Types-and-Variables), [Language Reference](Language-Reference#interpolated-strings) |
| Control flow | `if`, `while`, `for`, `for i in a..b`, `do`-`while`, `foreach`, `switch` (no fall-through), `match` (checked to cover every case), `break`, `continue`; `if` and `match` as values; `defer`; `when` blocks chosen while compiling (per OS, CPU, release/debug) | [Functions and Control Flow](Functions-and-Control-Flow) |
| Functions | `function Name(..) -> type`, default argument values, `ref`/`own` parameters, `ref` results, generics, lambdas and closures; programs need no `main` | [Functions and Control Flow](Functions-and-Control-Flow) |
| Types you define | `struct` (values), `enum` (plain or with data), `interface` (with default bodies, bases, type parameters), `extend`, `class` (reference-counted), `constructor`/`destructor`, operators as methods, attributes (`@packed`, `@json("key")`), equality, hashing, copying and text made from the fields | [Structures and Objects](Structures-and-Objects) |
| Events | `event Died(string_view who)`, `emit`, `+=`, `-=`; handlers run in the order added and may remove themselves during an emit | [Structures and Objects](Structures-and-Objects) |
| Collections | fixed arrays `T[N]`, slices `T[]`, `List<T>`, `Map<K, V>`, `Box<T>`, tuples; queries (`Keep`, `Convert`, `Total`, `Sorted` ...) compiled into plain loops | [Arrays and Collections](Arrays-and-Collections) |
| Memory | moves, automatic cleanup, use-after-move errors, `defer`, `unsafe` pointers, `okay.mem` heap | [Memory Management](Memory-Management) |
| Errors | typed errors: `throws`, `throw`, `try`, `catch` (errors are enums with any data; `main`, interface methods and lambdas may throw); panics for bugs | [Functions and Control Flow](Functions-and-Control-Flow#typed-errors-throws-try-catch) |
| Threads | `spawn`, `Join`, `Atomic`, `Mutex`, `Channel`, `Shared`, `threadlocal`, `thread.Gather`/`Each`/`Scope` (structured threads), compile-time race checks | [Multithreading and Async](Multithreading-and-Async) |
| Async | `async function`, `await`, `async.Delay`, tasks on a pool of worker threads | [Multithreading and Async](Multithreading-and-Async#async-and-await) |
| Network | `okay.net`: TCP, UDP, IPv4 and IPv6 addresses, name lookup, a poller for many connections in one thread | [Standard Library Reference](Standard-Library-Reference#okaynet) |
| Saving data | `okay.json` and `okay.binary` read and write any struct from its fields; `okay.dynamic` for untyped JSON | [Standard Library Reference](Standard-Library-Reference#okayjson) |
| C interop | `export "C"` (one function or a list), `extern "C"`, C function pointers, `--emit obj` objects for C and C++ programs, `okay.dylib` | [Native Library Interoperability](Native-Library-Interoperability) |
| Standard library | `okay.core`, `okay.math`, `okay.text`, `okay.collections`, `okay.mem`, `okay.hash`, `okay.meta`, `okay.test`, `okay.json`, `okay.binary`, `okay.dynamic`, `okay.os`, `okay.fs`, `okay.sync`, `okay.thread`, `okay.async`, `okay.net`, `okay.dylib` | [Standard Library Reference](Standard-Library-Reference) |
| Tools | `okayscript build`, `check`, `run`, `script`, `migrate`, `lsp` (editor support); a VS Code extension; Windows releases ship `Tools\okayscript.exe` with the compiler | [Compiler Commands and Options](Compiler-Commands-and-Options) |
| Speed | `--release` is about even with `g++ -O2` over the 19 benchmarks (geometric mean 0.97 to 1.00 after round F1, 2026-12-05); every benchmark within 2x; `okay.math` is still slower than the C library | [Performance and Benchmarks](Performance-and-Benchmarks), [Faster Than C++](Faster-Than-Cpp) |

**Game scripts.** The script VM mode (`okayscript script file.okay`) is **Implemented** and is what game scripts in
the engine use today: classes, events, `async`/`await` with tasks run once a frame in game time, hot reload. It reads
much of the same syntax with different rules (its numbers are floats, so `7 / 2` is `3.5` there and `3` in a compiled
program). [Scripts and Programs](Scripts-and-Programs) says what works where. Some engine systems are written in
OkayScript and compiled into the engine; games do not run compiled OkayScript yet.

## What is not there yet

Status: **Planned** unless said otherwise. The compiler refuses each of these with an error (often OS2011, "not in
the language yet", or a syntax error), so nothing silently half-works. Checked against the compiler on 2026-12-06:

- In compiled programs: `const` type parameters (`struct Buf<const unsigned long N>`), number suffixes (`5L`,
  OS2011), `a ? b : c` (write `if (c) a else b`), `repeat`, named arguments,
  properties with `get`/`set`, `private`/`protected` on members, `[1, 2]` as a `List` literal (it is an array), a
  generic function used as a value (OS2011), `ptr<void>`.
- `async` methods (OS2201), `await` inside a larger expression (OS2203), and awaiting a socket or a file from `async`
  code (stage 14).
- TLS (encrypted network connections), buffered `okay.io`, a package manager (the test runner, `okayscript test`, came
  2026-12-08; the formatter and the debugger command before).
- Game scripts compiled to machine code; one parser and one checker for scripts and programs
  ([Scripts and Programs](Scripts-and-Programs#one-language-later)).
- Targets other than the three above (macOS, Windows on ARM) are not started.

Some of these are on branches that are not merged yet
([Language Development Roadmap](Language-Development-Roadmap#coming-next-not-merged)). The roadmap has the full list
and where each plan is written down.

## Status words used on every page

- **Implemented**: in the compiler or standard library and covered by tests (the page says on which targets).
- **Experimental**: works and is tested, but may change, or is only on some targets, or only checked in our simulator
  or stand-ins.
- **Incomplete**: partly there; the page says exactly what is missing.
- **Planned**: not in the compiler. No compiling example is shown for it.

## All pages

1. [Home](Home), this page
2. [Getting Started](Getting-Started): build the compiler, the first program, `build`, `check`, `run`, targets
3. [Language Reference](Language-Reference): every keyword, operator, literal, statement and declaration
4. [Data Types and Variables](Data-Types-and-Variables)
5. [Functions and Control Flow](Functions-and-Control-Flow)
6. [Memory Management](Memory-Management)
7. [Structures and Objects](Structures-and-Objects)
8. [Arrays and Collections](Arrays-and-Collections)
9. [Standard Library Reference](Standard-Library-Reference)
10. [Multithreading and Async](Multithreading-and-Async)
11. [Native Library Interoperability](Native-Library-Interoperability)
12. [Compiler Architecture](Compiler-Architecture)
13. [Compiler Commands and Options](Compiler-Commands-and-Options)
14. [C++ to OkayScript Migration Guide](Cpp-to-OkayScript-Migration-Guide)
15. [Performance and Benchmarks](Performance-and-Benchmarks)
16. [Platform Compatibility](Platform-Compatibility)
17. [Working Code Examples](Working-Code-Examples)
18. [Common Errors and Solutions](Common-Errors-and-Solutions)
19. [Language Development Roadmap](Language-Development-Roadmap)
20. [Frequently Asked Questions](Frequently-Asked-Questions)
21. [AI Developer Guide](AI-Developer-Guide)
22. [Scripts and Programs](Scripts-and-Programs): compiled programs and game scripts, what works where
23. [Faster Than C++](Faster-Than-Cpp): the speed goal against C++ and the plan for it

Every `okayscript` example on these pages is compiled and run with the real compiler by
`python3 scripts/wiki_examples.py`, and its output is compared with the page.

Sources: `okayscript/native/src/Driver.cpp` (the command), `docs/scripting/okayscript_systems_design.md` (section
23.2 is the table of what is done), `okayscript/native/tests/`, `okayscript/native/tests/target_programs.sh` and
`.github/workflows/okaycodegen-run.yml` (real-machine runs), `docs/scripting/okayscript.md` (script mode).

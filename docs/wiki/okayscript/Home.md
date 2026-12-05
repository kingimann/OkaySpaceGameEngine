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
| Numbers | `signed char`, `short`, `int`, `long` and `unsigned char` ... `unsigned long` (C++ names, sizes fixed on every target: `long` is 64-bit), `float`, `double`, `bool`, `char` (a Unicode character) | [Data Types and Variables](Data-Types-and-Variables) |
| Text | `string_view` (a borrowed UTF-8 view), `string` (owned, growable) | [Data Types and Variables](Data-Types-and-Variables) |
| Control flow | `if`, `while`, `for`, `do`-`while`, `foreach`, `switch` (no fall-through), `match` (checked to cover every case), `break`, `continue`; `when` blocks chosen while compiling (per OS, CPU, release/debug) | [Functions and Control Flow](Functions-and-Control-Flow) |
| Functions | default argument values, `ref`/`own` parameters, `ref` results, generics, lambdas and closures | [Functions and Control Flow](Functions-and-Control-Flow) |
| Types you define | `struct` (values), `enum` (plain or with data), `interface` (with default bodies, a base, type parameters), `extend`, `class` (reference-counted), operators as methods | [Structures and Objects](Structures-and-Objects) |
| Collections | fixed arrays `T[N]`, slices `T[]`, `List<T>`, `Map<K, V>`, `Box<T>` | [Arrays and Collections](Arrays-and-Collections) |
| Memory | moves, automatic cleanup, use-after-move errors, `unsafe` pointers, `okay.mem` heap | [Memory Management](Memory-Management) |
| Errors | typed errors: `throws`, `throw`, `try`, `catch` (errors are enums with any data; `main`, interface methods and lambdas may throw); panics for bugs | [Functions and Control Flow](Functions-and-Control-Flow#typed-errors-throws-try-catch) |
| Threads | `spawn`, `Join`, `Atomic`, `Mutex`, `Channel`, `Shared`, `threadlocal`, `thread.Gather`/`Each`/`Scope` (structured threads), compile-time race checks | [Multithreading and Async](Multithreading-and-Async) |
| C interop | `export "C"`, `extern "C"`, C function pointers, `--emit obj` objects for C and C++ programs | [Native Library Interoperability](Native-Library-Interoperability) |
| Standard library | `okay.math`, `okay.text`, `okay.collections`, `okay.mem`, `okay.os`, `okay.fs`, `okay.sync`, `okay.thread` | [Standard Library Reference](Standard-Library-Reference) |
| Tools | `okayscript build`, `check`, `run`, `lsp` (editor support); a VS Code extension | [Compiler Commands and Options](Compiler-Commands-and-Options) |
| Speed | the target "`--release` within 2x of `g++ -O2` on every benchmark in `okayscript/native/tests/bench/`" was met on 2026-12-03 and is checked on every compiler change; `okay.math` is still slower than the C library | [Performance and Benchmarks](Performance-and-Benchmarks) |

The script VM mode (`okayscript file.okay` on a file without a `module` line) is **Implemented** and is what game
scripts in the engine use today; the engine does not run compiled module files yet.

## What is not there yet

Status: **Planned** unless said otherwise. The compiler refuses these with error OS2011 ("not in the language yet")
or a syntax error, so nothing silently half-works: interpolated strings (`$"..."`), `async`/`await`,
attributes such as `@packed`, `const` type parameters, methods with their own type
parameters, `extend` of a generic type, an interface with more than one base, slices stored in structs or returned
from functions, `??`/`?.`, and the `~` operator. Targets other than the three above (macOS, Windows on ARM) are not
started. [Language Development Roadmap](Language-Development-Roadmap) has the full list and where each plan is
written down.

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

Every `okayscript` example on these pages is compiled and run with the real compiler by
`python3 scripts/wiki_examples.py`, and its output is compared with the page.

Sources: `okayscript/native/src/Driver.cpp` (the command), `docs/scripting/okayscript_systems_design.md` (section
23.2 is the table of what is done), `okayscript/native/tests/`, `okayscript/native/tests/target_programs.sh` and
`.github/workflows/okaycodegen-run.yml` (real-machine runs), `docs/scripting/okayscript.md` (script mode).

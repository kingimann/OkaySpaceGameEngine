# Compiler Commands and Options

This page lists every command and option of the `okayscript` program: the native compiler's `build`, `check`, `run`
and `lsp`, and the script VM's options (`okayscript file.okay`, `--compile`, the limits). It gives the exit codes, the
one environment variable, the default output names, and how the VS Code extension calls the compiler. Every option
below was run with the compiler built from this repository on 2026-12-04; outputs shown are copied from those runs.

**Contents**

- [One program, two ways to run](#one-program-two-ways-to-run)
- [Getting the compiler](#getting-the-compiler)
- [okayscript build](#okayscript-build)
- [okayscript check](#okayscript-check)
- [okayscript run](#okayscript-run)
- [Targets: --target](#targets---target)
- [Debug and release builds: --release, --no-opt](#debug-and-release-builds---release---no-opt)
- [Looking inside: --ir, --asm, --map](#looking-inside---ir---asm---map)
- [Objects for C and C++: --emit obj](#objects-for-c-and-c---emit-obj)
- [Test-only option: --windows-stand-ins](#test-only-option---windows-stand-ins)
- [How mistakes are reported](#how-mistakes-are-reported)
- [Exit codes](#exit-codes)
- [Imports and where files are found](#imports-and-where-files-are-found)
- [Environment variables](#environment-variables)
- [okayscript lsp (the language server)](#okayscript-lsp-the-language-server)
- [The VS Code extension](#the-vs-code-extension)
- [The script VM's command line](#the-script-vms-command-line)
- [Sources](#sources)

## One program, two ways to run

One command, `okayscript`, holds two different things:

| You type | What runs | For |
|---|---|---|
| `okayscript build`, `check`, `run`, `lsp` | the **native compiler**: a module file (first line `module name`) becomes a real executable | everything on the other pages of this wiki |
| `okayscript file.okay`, `-e`, `--compile`, `--verify`, `--disasm`, `--version`, `--help` | the **script VM** (a bytecode machine): a dynamic script file, as the engine runs game scripts | engine scripts; see [Compiler Architecture](Compiler-Architecture#the-script-vm-path) |

The first word decides. `build`, `check` and `run` go to the native compiler; `lsp` alone goes to the language server;
anything else goes to the VM command line, unchanged. The script VM refuses a module file (since 2026-12-04): it would
run it with the VM's own rules (numbers are floats there, so `5000000000 + 1` printed `5000000000`), so it stops at the
`module` line with `file:1:1: this is a module file (`module foo`): the script runner can't run it; compile it with
`okayscript run <file>` or `okayscript build <file>`` (exit code 2). The engine's script VM gives the same error.

**A trap:** `okayscript prog.okay` (no `build` or `run`) does not compile a module file. It hands the file to the
dynamic VM, which reads a different, untyped language. Some module files even run there, with different results:
the program in [Debug and release builds](#debug-and-release-builds---release---no-opt) panics when compiled, but the
VM prints `4000000000`, because the VM does not hold an `int` to 32 bits (all its integer types share one kind of value). Always write `okayscript run prog.okay` for a module file.

## Getting the compiler

**Status: Experimental.** The native compiler is built by its own script, outside CMake, CI and releases (CLAUDE.md
rule 24a). Test builds of the editor carry `Tools/okayscript.exe` for Windows (unverified on Windows).

```text
JOBS=2 bash okayscript/native/build.sh          # builds okayscript/native/build/okayscript and the test tools
bash okayscript/native/build.sh --test          # then runs every test on every target (see Platform-Compatibility)
bash okayscript/native/build.sh --windows       # cross-compiles build-win/okayscript.exe with MinGW
SAN=1 bash okayscript/native/build.sh --test    # the same tests with AddressSanitizer and UBSan, in build-san/
```

The build needs only a C++17 compiler (`g++` by default, `CXX=` to change it). The standard library
(`okayscript/okay/*.okay`) is copied into the compiler as text, so the compiler needs no files at run time.

Besides `okayscript`, the build makes four test tools in the same folder: `check_exe` (checks a Linux executable has
no interpreter, no dynamic section and only our code), `check_pe` (the same for a Windows `.exe`), `check_dwarf` (the
line table) and `arm64_run` (runs a linux-arm64 program in OkayCodegen's AArch64 simulator on any machine). `count_insns`
is the benchmark check's instruction counter ([Performance and Benchmarks](Performance-and-Benchmarks)).

## okayscript build

```text
okayscript build <file.okay> [-o <executable>] [--target <t>] [--map <file>] [--ir] [--asm] [--no-opt] [--release]
                             [--emit exe|obj]
```

Compiles one module file and everything it imports into one executable. The program file names only itself; the
other files are found through `import` ("one source file at a time" is a usage error).

| Option | Meaning | Default |
|---|---|---|
| `-o <file>` | the output file | the input name without `.okay`; `.exe` added for windows-x64; `.o` for `--emit obj` |
| `--target <t>` | `linux-x64`, `linux-arm64` or `windows-x64` | the machine the compiler runs on (`windows-x64` for `okayscript.exe`, `linux-x64` everywhere else, also on ARM64 Linux) |
| `--release` | integer overflow wraps (two's complement) instead of panicking; the optimizer also inlines and moves loop-invariant code | off (a debug build) |
| `--no-opt` | skip the optimizer (every pass) | off |
| `--ir` | print the program's IR (after optimization) on standard output | off |
| `--asm` | print the x86-64 code as a listing on standard output (linux-x64 only; prints nothing for other targets) | off |
| `--map <file>` | write a link map: every function and data symbol and the module it came from | none |
| `--emit exe` / `--emit obj` | an executable, or a relocatable object for a C or C++ program | `exe` |
| `--windows-stand-ins` | test only, with `--target windows-x64` (below) | off |

Options can come before or after the file name. The output name rules, exactly as `Driver.cpp` writes them:

| Input | Target | Default output |
|---|---|---|
| `game.okay` | linux-x64 or linux-arm64 | `game` |
| `game.okay` | windows-x64 | `game.exe` |
| `game.okay --emit obj` | any | `game.o` (also for a windows-x64 COFF object) |
| `game.txt` (no `.okay`) | linux | `game.txt.out` |

A Linux program is a static ELF file with no C library and no interpreter (about 189 KB for hello world, because the
whole standard library is linked; there is no dead-function removal yet). A Windows program is a PE32+ console
program that imports only `kernel32.dll`. Example, as run:

```text
$ okayscript build hello.okay && ./hello
Hello, world!
$ okayscript build hello.okay --target windows-x64        # writes hello.exe
$ okayscript build hello.okay --target linux-arm64 -o hello_arm
$ okayscript/native/build/arm64_run hello_arm               # in the AArch64 simulator
Hello, world!
```

## okayscript check

```text
okayscript check <file.okay> [--target <t>]
```

Reads, parses and checks the program and its imports, and writes nothing. Exit code 0 when it is correct, 2 with the
first mistake. `--target` matters: some programs are correct for one target only (a raw system call that Windows does
not have, `extern "C"` outside an object, a `when os == windows` branch). `check` takes no other option and always
reads the program as a debug build (`when debug` is true): `okayscript check x.okay --release` is a usage error
(exit 64).

```okayscript check
module hello

function main() {
    print("Hello, world!")
}
```

## okayscript run

```text
okayscript run [--target <t>] [--release] [--no-opt] <file.okay> [args...]
```

Builds the program into a private temporary file, runs it, deletes it, and ends with the program's own exit code.
Everything after the file name goes to the program, **options included**: `okayscript run prog.okay --release`
passes `--release` to the program. Put `--release` and `--no-opt` before the file. `run` only runs programs for the
machine it is on: `--target linux-arm64` on Linux x86-64 is a usage error that tells you to `build` instead.

```okayscript run exit=3
module args
import okay.os

function main() -> int {
    List<string> a = os.Args()
    print(a.Length())
    for (unsigned long i = 1; i < a.Length(); i++) {
        print(a.Get(i).AsStr())
    }
    return 3
}
```

```output
1
```

Run as `okayscript run args.okay one "two words"` it printed `3`, `one`, `two words` and ended with exit code 3.
`main` returns `int` (the exit code) or nothing (exit code 0). `os.Args()` includes the program's own path first.

## Targets: --target

**Status:** linux-x64 **Implemented**; linux-arm64 and windows-x64 **Experimental** (every test passes in our
simulator and with stand-ins; a selection also runs on real machines in CI). Details per target:
[Platform Compatibility](Platform-Compatibility).

| Target | Output | Operating system calls |
|---|---|---|
| `linux-x64` | static x86-64 ELF executable | the `syscall` instruction |
| `linux-arm64` | static AArch64 ELF executable | `svc #0` with the arm64 numbers |
| `windows-x64` | PE32+ console `.exe`, imports only `kernel32.dll` | kernel32 functions through small adapters |

The standard library calls the operating system through one interface; on linux-arm64 and windows-x64 the compiler
turns each call into the target's own. A raw system call that the target does not have is refused while compiling
with OS2031, which names the target and the call:

```okayscript error=OS2031 target=windows-x64
module rawopen
import okay.arch.linux_x64 as sys

function main() {
    unsafe {
        sys.Syscall3(sys.OPEN, 0, 0, 0)
    }
}
```

The same program checks cleanly for linux-x64.

`--target` also sets the build constants `os` (`linux` or `windows`) and `arch` (`x64` or `arm64`) that `when` blocks
test, so a program can choose code per target without any option of its own
([when](Functions-and-Control-Flow#when-choices-made-while-compiling)).

## Debug and release builds: --release, --no-opt

**Status: Implemented** on all three targets.

| | Debug (default) | `--release` |
|---|---|---|
| `+ - *` and unary `-` on integers | panic when the result does not fit the type | wrap (two's complement) |
| Array and slice bounds, division by zero, `MIN / -1`, shifts past the width | panic | panic (the same) |
| Optimizer | level 1: folding, propagation, redundancy and dead code removal, loop rotation; every call kept, so a panic's stack trace lists every frame | level 2: also inlining and loop-invariant code motion (an inlined call has no frame in a trace) |
| Leak report for class objects | on (each object 8 bytes bigger) | off |
| Build constants for `when` | `debug` true, `release` false | `release` true, `debug` false |

`--no-opt` turns the optimizer off in either build. Output must be the same with and without it; the test suite checks
that.

```okayscript panic
module ov

function Grow(int x) -> int {
    return x * 2
}

function main() {
    int big = 2000000000
    print(Grow(big))
}
```

```text
panic: integer overflow in int multiplication
  at ov.Grow (main.okay:4:14)
  at main (main.okay:9:11)
```

The same program with `--release` wraps:

```okayscript run flags=--release
module ov

function Grow(int x) -> int {
    return x * 2
}

function main() {
    int big = 2000000000
    print(Grow(big))
}
```

```output
-294967296
```

A panic prints `panic: <message>` and one `at function (file:line:col)` line per frame on standard error, and the
process ends with exit code 70. For wrapping on purpose in a debug build, okay.math has `WrappingAdd`, `WrappingMul`
and the others (see [Standard Library Reference](Standard-Library-Reference)).

## Looking inside: --ir, --asm, --map

These print what the compiler made. They are for compiler work and for finding out why something is slow.

**`--ir`** prints the whole program in OkayCodegen's IR (a three-address code: one operation per line on virtual
registers `v0`, `v1`...), after the optimizer, with the source position of each instruction. The whole standard
library is printed too (about 8,800 lines for a two-function program in a debug build). For this program:

```okayscript run
module add

function Add(long a, long b) -> long {
    return a + b
}

function main() {
    print(Add(40, 2))
}
```

```output
42
```

`okayscript build add.okay --ir` began with this (real output, trimmed after `main`): the debug build's overflow check
is the `xor`/`and`/`clt` sequence and the branch to `PanicSite`.

```text
func add.Add
entry:
  add v2, v0, v1  @add.okay:4:14
  xor v3, v0, v2  @add.okay:4:14
  xor v4, v1, v2  @add.okay:4:14
  and v5, v3, v4  @add.okay:4:14
  clt v6, v5, 0  @add.okay:4:14
  br v6, @1, @2  @add.okay:4:14
@2:
  ret v2  @add.okay:4:14
@1:
  leasym v7, .site.0  @add.okay:4:14
  call _, okay.core.PanicSite(v7, 0, 0, 0)  @add.okay:4:14
  ret 0  @add.okay:4:14
func main
entry:
  call v0, add.Add(40, 2)  @add.okay:8:11
  call _, okay.core.PrintI64(v0)  @add.okay:8:5
  ret 0  @add.okay:8:5
```

With `--release --ir`, `Add` has no check and `main` was inlined and folded to a constant (real output, trimmed):

```text
func add.Add
entry:
  add v2, v0, v1  @add.okay:4:14
  ret v2  @add.okay:4:14
func main
entry:
  call _, okay.core.PrintI64(42)  @add.okay:8:5
  ret 0  @add.okay:8:5
```

**`--asm`** (linux-x64 only) prints the machine code as a listing: offset, bytes, instruction in Intel syntax. It is
not assembler input. `okayscript build add.okay --asm --release`, real output, trimmed to the first two functions:

```text
; OkayCodegen x86-64 listing (Intel syntax): offset, bytes, instruction. Not assembler input.
.text
add.Add:
  000000  55                              push rbp
  000001  48 89 E5                        mov rbp, rsp
  000004  48 81 EC 20 00 00 00            sub rsp, 32
  00000b  48 89 BD F8 FF FF FF            mov [rbp-8], rdi
  000012  48 89 B5 F0 FF FF FF            mov [rbp-16], rsi
  000019  48 8B B5 F8 FF FF FF            mov rsi, [rbp-8]
  000020  48 8B BD F0 FF FF FF            mov rdi, [rbp-16]
add.Add_entry:
  000027  48 01 FE                        add rsi, rdi
  00002a  48 89 F0                        mov rax, rsi
add.Add_epilogue:
  00002d  48 89 EC                        mov rsp, rbp
  000030  5D                              pop rbp
  000031  C3                              ret
main:
  000032  55                              push rbp
  000033  48 89 E5                        mov rbp, rsp
main_entry:
  000036  BF 2A 00 00 00                  mov rdi, 42
  00003b  E8 00 00 00 00                  call okay.core.PrintI64
```

(The listing shows that a function which is never inlined still keeps its parameters in stack slots first; that is
the real code today.)

**`--map <file>`** writes one line per item: `program NAME`, `module NAME` for each standard library module linked,
`func SYMBOL MODULE` and `data SYMBOL MODULE` for every symbol, `start _start okaycodegen`, and for windows-x64 one
`import NAME kernel32.dll` per imported function. The tests use it to prove a program holds only our own code. The
start of the map of `add.okay` (639 lines in all):

```text
program add
module okay.mem
module okay.collections
module okay.math
module okay.text
func add.Add add
func main add
func okay.core.WriteAll okay.core
```

The windows-x64 map of the same program ends with these imports: `GetStdHandle`, `WriteFile`, `ReadFile`,
`GetLastError`, `GetCurrentProcessId`, `ExitProcess`, `VirtualAlloc`, `VirtualFree` (a program that uses threads,
files or processes imports more).

## Objects for C and C++: --emit obj

**Status:** linux-x64 **Implemented**; windows-x64 COFF objects and linux-arm64 objects **Experimental** (checked with
stand-ins and the simulator here; linked and run on real Windows and ARM64 machines in the `okaycodegen-run` workflow).

`--emit obj` writes a relocatable object (ELF on Linux, COFF on Windows) for a C or C++ program to link. Only
`export "C"` functions are global symbols; everything else stays local, so two OkayScript objects link side by side.
The object needs no `main`. Without `--emit obj`, a file with no `main` is refused (OS2014).

```okayscript check
module lib

export "C" function okay_square(long x) -> long {
    return x * x
}

function main() {
}
```

As run (the module above without its empty `main`, saved as `lib.okay`):

```text
$ okayscript build lib.okay --emit obj -o lib.o
$ g++ -O2 main.cpp lib.o -o mixed && ./mixed
144
```

with this C++ side:

```cpp
#include <cstdint>
#include <cstdio>
extern "C" int64_t okay_square(int64_t x);
int main() {
    std::printf("%lld\n", (long long)okay_square(12));
    return 0;
}
```

Objects carry unwind tables (`.eh_frame` on Linux, `.pdata`/`.xdata` on Windows), so a C++ exception and a debugger
pass through OkayScript frames. ELF objects can also go into a shared library (`g++ -shared`); tested on linux-x64.
The whole interop story (types that cross, callbacks, `...` functions): [Native Library
Interoperability](Native-Library-Interoperability).

### --panic-hook

With `--emit obj --panic-hook`, a panic inside the object also calls the program's own
`extern "C" void okayscript_panic(const char* message, unsigned long messageLength, const char* file,
unsigned long fileLength, long line, long column)` after writing its usual text to standard error; the C or C++
program must define it. If the hook returns, the process ends with exit code 70 as before. OkayEngine builds its
OkayScript systems this way and logs the panic. Without `--emit obj` it is a usage error. In code, `when panic_hook { }`
is true in such a build.

## Test-only option: --windows-stand-ins

`okayscript build --target windows-x64 --windows-stand-ins` writes the Windows program's exact code as a Linux ELF in
which every kernel32 function is a stand-in that does the documented job with Linux calls and checks the Microsoft
x64 calling rules (stack alignment, shadow space). The test suite uses it to run Windows code on Linux. It is never
shipped and must not be mistaken for a Windows build.

## How mistakes are reported

The checker stops at the **first** mistake. It prints one line in the form `file:line:col: error CODE: message`,
then the source line and a caret under the column, on standard error, and exits with 2. Codes are `OS1xxx` for
the lexer and parser and `OS2xxx` for the checker. As run:

```okayscript error=OS2002
module bad

function main() {
    int x = "five"
    print(x)
}
```

```text
bad.okay:4:13: error OS2002: expected int, found string_view
        int x = "five"
                ^
```

A mistake in an imported file is reported in that file. The list of codes with fixes is on [Common Errors and
Solutions](Common-Errors-and-Solutions).

## Exit codes

| Code | `build` / `check` | `run` |
|---|---|---|
| 0 | done | the program's own code (0..255) |
| 2 | the source has a mistake | the same, before anything ran |
| 64 | usage: unknown option, no file, two files, unknown target, `run` for another target | the same |
| 66 | the source file cannot be read | the same |
| 70 | the compiler could not finish (OkayCodegen could not write the output, the built-in standard library is missing) | also: a program that panicked (panics always exit 70), or a program that could not be started |
| 73 | the output (or `--map` file) cannot be written | the temporary file cannot be written |
| 128+N | | the program was killed by signal N (Linux), for example 139 for a bad pointer in `unsafe` code, or for a stack overflow on linux-arm64 (on linux-x64 a stack overflow is a panic, exit code 70) |

These match the VM command line's codes (64, 66, 73 are the BSD `sysexits` numbers).

## Imports and where files are found

`import a.b` looks for `a/b.okay`, in this order: beside the importing file, then beside the program file, then in the
standard library built into the compiler (for `okay.*` names). Both `/` and `\` work in paths on Windows. An import
cycle is OS2028, a missing module OS2027 ("looked for a/b.okay beside this file"), a file whose `module` line does
not match its import name OS2029. `okay.os.layer` is special: the target picks its file (`okay/os/linux.okay` or
`okay/os/windows.okay`).

```okayscript file=geo.okay
module geo

public function Area(long w, long h) -> long {
    return w * h
}
```

```okayscript run
module main
import geo

function main() {
    print(geo.Area(6, 7))
}
```

```output
42
```

## Environment variables

| Variable | Read by | Meaning |
|---|---|---|
| `OKAYSCRIPT_LIBRARY` | `okayscript lsp` | the folder of the standard library's `.okay` files, for hover and go to definition into `okay/`. Without it the server looks for `okay/` beside the program, then the source tree's `okayscript/okay`. Compiling never needs it (the library is inside the compiler). |
| `TEMP` | `okayscript run` on Windows | where the temporary `.exe` is written (else the current folder) |

The compiler reads no other variables. A compiled program reads only what its own code asks for (`os.Env`). The test
scripts use their own: `OKAY_TEST_DIR` (an empty folder per test program), `TARGETS`/`OKAYSCRIPT_TARGET` (which
targets the suite runs), `OKAY_ARM64_STEPS=1` (the simulator prints its step count), `OKAYSCRIPT` (the compiler
`scripts/wiki_examples.py` uses).

## okayscript lsp (the language server)

**Status: Experimental** (tested by `tests/lsp/test_lsp.py`: 58 checks passed on 2026-12-04; not yet tried in a real editor
session).

`okayscript lsp` (with no other argument) speaks the Language Server Protocol 3.17 on standard input and output:
`Content-Length` headers and JSON-RPC 2.0. It offers:

- **Diagnostics** on open and on every change (full text): the one first mistake, with its code and the range of the
  word it points at. A mistake in an imported file is shown there and at the `import` line. Script files (no `module`
  line) get the script language's checks instead.
- **Hover** (type, owner, signature, struct size, field offset, constant value), **go to definition** (also into
  imported files and the standard library), **completion** (after `alias.`, `Enum.`, `value.`, `import`, and plain
  names), **document symbols** (the outline).
- Not done: rename, find references, signature help, incremental sync, more than one diagnostic at a time.

Its answer to `initialize`, as run:

```text
{"jsonrpc":"2.0","id":1,"result":{"capabilities":{"positionEncoding":"utf-16","textDocumentSync":{"openClose":true,
"change":1,"save":{"includeText":false}},"hoverProvider":true,"definitionProvider":true,"completionProvider":
{"triggerCharacters":["."]},"documentSymbolProvider":true},"serverInfo":{"name":"okayscript"}}}
```

(One line in reality; wrapped here.) After opening the `bad.okay` above it published the diagnostic
`"code":"OS2002","message":"expected int, found string_view"` at line 3, characters 12 to 13 (the protocol counts from 0).

## The VS Code extension

**Status: Experimental, unverified in VS Code** (nobody has installed it yet; its package was checked by our own
script). Source: `tools/okayscript-vscode/` (`package.json`, `extension.js`, the colour grammar
`syntaxes/okayscript.tmLanguage.json`, `make_vsix.py` which writes the `.vsix`). Test builds of the editor ship it as
`Tools/okayscript-vscode.vsix` beside `Tools/okayscript.exe`; install it with Extensions > "..." > Install from VSIX.

- Language `okayscript` for `.okay` files, comments `//` and `/* */`, bracket pairs, colours.
- Commands **OkayScript: Build** (Ctrl+Shift+B in a `.okay` file), **OkayScript: Run** (Ctrl+F5), **OkayScript:
  Check**, **OkayScript: Restart the language server**. Build, Run and Check run `okayscript` as a VS Code task; a
  problem matcher reads `file:line:col: error CODE: message`.
- Settings: `okayscript.path` (empty: `%LOCALAPPDATA%\OkaySpace\Tools\okayscript.exe`, else `okayscript` on PATH),
  `okayscript.target` (empty: this computer), `okayscript.languageServer` (default true: start `okayscript lsp`).
- The language client is our own code over the child process's standard input and output; no npm package.

## The script VM's command line

**Status: Implemented** (the engine's scripting language; a different, dynamic language from the module files this
wiki is about). The usage text:

```text
usage: okayscript [limits] <file.okay|file.okbc> [args...]
       okayscript [limits] -e "code" [args...]
       okayscript --compile <file.okay> [-o <file.okbc>]
       okayscript --verify <file.okbc>
       okayscript --disasm <file.okay|file.okbc>
       okayscript --version
Runs the program's top level, then main() if it is defined.
Limits: --max-instructions N, --max-memory N[K|M|G], --max-depth N.
--debug: stop at the first statement and take debugger commands from stdin (help lists them).
Exit codes: 0 ok, 1 runtime error, 2 syntax error or unreadable bytecode, 64 usage error, 66 unreadable file;
exit(n) in a script ends with n.
```

- `--compile` writes checked bytecode (`.okbc`); `--verify` reads and checks one without running it; `--disasm` lists
  the instructions; `--version` printed `okayscript 0.2.0 (bytecode format 1.0)`.
- `--` before a file name that starts with `-`.
- The limits stop a runaway script with exit code 1 and a message; `--max-depth` is at most 1,000,000.

A VM script, run with `okayscript script.okay`:

```okayscript vm
print("hi from the VM")
let x = 6 * 7
print(x)
```

```output
hi from the VM
42
```

Giving the same script to `okayscript build` is refused, because it is not a module file:

```okayscript error=OS1003
print("hi from the VM")
let x = 6 * 7
print(x)
```

```text
s.okay:1:1: error OS1003: a module file starts with `module name`
```

## Sources

- Commands, options, exit codes, output names: `okayscript/native/src/Driver.cpp` (the usage text and `NativeMain`).
- Targets and system calls: `okayscript/native/src/Target.hpp`, `Target.cpp`; Windows layer `WindowsOs.cpp`.
- Import search: `okayscript/native/src/Frontend.cpp` (`FindModule`, `LoadImports`).
- Optimizer levels: `tools/okaycodegen/opt/opt.cpp` (`run`), chosen in `Driver.cpp` (`optimizeModule(m, release ? 2 : 1)`).
- Language server: `okayscript/native/src/Lsp.cpp`, tests `okayscript/native/tests/lsp/test_lsp.py`; design note section 31.
- VS Code: `tools/okayscript-vscode/package.json`, `extension.js`.
- VM command line: `okayscript/cli/main.cpp`; `docs/scripting/okayscript.md` ("The command line").
- Build script: `okayscript/native/build.sh`.

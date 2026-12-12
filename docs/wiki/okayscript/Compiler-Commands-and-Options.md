# Compiler Commands and Options

This page lists every command and option of the `okayscript` program: the native compiler's `build`, `check`, `run`,
`fmt`, `test`, `bench`, `doc`, `profile`, `debug` and `lsp`, the script VM's `script`, `repl` and their options
(`--compile`, the limits). Projects (`okayscript.toml`, `new`, `add`, `fetch`, `pack`, `publish`) are on
[Projects and Packages](Projects-and-Packages). It gives the exit codes, the
one environment variable, the default output names, and how the VS Code extension calls the compiler. Every option
below was run with the compiler built from this repository on 2026-12-04; outputs shown are copied from those runs.

**Contents**

- [One program, two ways to run](#one-program-two-ways-to-run)
- [Getting the compiler](#getting-the-compiler)
- [okayscript build](#okayscript-build)
- [okayscript check](#okayscript-check)
- [okayscript run](#okayscript-run)
- [Program files and module files](#program-files-and-module-files)
- [Targets: --target](#targets---target)
- [Debug and release builds: --release, -O, --no-opt](#debug-and-release-builds---release--o---no-opt)
- [Looking inside: --ir, --asm, --map](#looking-inside---ir---asm---map)
- [Objects for C and C++: --emit obj](#objects-for-c-and-c---emit-obj)
- [Test-only option: --windows-stand-ins](#test-only-option---windows-stand-ins)
- [How mistakes are reported](#how-mistakes-are-reported)
- [Warnings: --warnings-as-errors, --no-warnings](#warnings---warnings-as-errors---no-warnings)
- [Exit codes](#exit-codes)
- [Imports and where files are found](#imports-and-where-files-are-found)
- [Environment variables](#environment-variables)
- [okayscript fmt](#okayscript-fmt)
- [okayscript test](#okayscript-test)
- [okayscript doc](#okayscript-doc)
- [okayscript serve](#okayscript-serve)
- [okayscript bench and okayscript repl](#okayscript-bench-and-okayscript-repl)
- [Debugging with gdb](#debugging-with-gdb)
- [Debugging on Windows: the PDB](#debugging-on-windows-the-pdb)
- [okayscript debug](#okayscript-debug)
- [okayscript profile](#okayscript-profile)
- [okayscript lsp (the language server)](#okayscript-lsp-the-language-server)
- [The VS Code extension](#the-vs-code-extension)
- [okayscript migrate](#okayscript-migrate)
- [The script VM's command line](#the-script-vms-command-line)
- [Sources](#sources)

## One program, two ways to run

**Status: Implemented** (the commands decide since 2026-12-05, design note 65).

One command, `okayscript`, holds two different things. The **command** says which one runs a file, not the file:

| You type | What runs | For |
|---|---|---|
| `okayscript build`, `run`, `check` | the **native compiler**: the file becomes a real executable | everything on the other pages of this wiki |
| `okayscript script file.okay` | the **script VM** (a bytecode machine): a dynamic script, as the engine runs game scripts | engine scripts; see [Compiler Architecture](Compiler-Architecture#the-script-vm-path) |
| `okayscript lsp` | the language server for editors | [below](#okayscript-lsp-the-language-server) |
| `okayscript file.okay`, `-e`, `--compile`, `--verify`, `--disasm`, `--version` | the script VM, as before: `okayscript file.okay` is the same as `okayscript script file.okay` | old command lines; write `script` in new ones |

`okayscript` alone prints the list of commands (exit code 64); `okayscript --help` prints it and ends with 0.

```text
usage: okayscript <command> <file.okay> ...
  build  <file.okay>   compile to a native executable ([-o <exe>] [--target <t>] [--release] [--ir] [--asm]
                       [--map <file>] [--no-opt] [--emit exe|obj|runtime] [--shared-runtime] [--panic-hook];
                       --target wasm32: [--site <folder> [--package]] [--source-map] [--no-threads] [--no-jspi])
  run    <file.okay>   compile natively and run it ([args...])
  check  <file.okay>   find mistakes without building ([--target <t>] [--emit exe|obj] [--visibility-list])
  script <file.okay>   run it on the script VM, the engine's scripting mode ([limits] before the file, [args...])
  lsp                  the language server for editors
A program file needs no `main` and no `module`: its top-level statements run in written order.
`okayscript <file.okay>` with no command is the same as `okayscript script <file.okay>`.
targets: linux-x64, linux-arm64, windows-x64 (default linux-x64)
```

`script` passes everything after it to the VM command line unchanged, so its limits and the script's arguments work
as before: `okayscript script --max-depth 50 game.okay one two`. The script VM refuses a module file (since
2026-12-04): it would run it with the VM's own rules (numbers are floats there, so `5000000000 + 1` printed
`5000000000`), so it stops at the `module` line with `file:1:1: this is a module file (`module foo`): the script runner
can't run it; compile it with `okayscript run <file>` or `okayscript build <file>`` (exit code 2). The engine's
script VM gives the same error.

**A trap:** a program file without a `module` line is also something the VM can read, with different meanings. The
same three lines

```text
int a = 7
int b = 2
print(a / b)
```

print `3` with `okayscript run` (integer division) and `3.5` with `okayscript script` or the bare `okayscript
file.okay` (the VM's numbers are floats). An `int` that overflows panics natively and keeps counting on the VM, and a
top-level variable is a local of the program natively but a global on the VM. Always write the command:
`okayscript run prog.okay` for a native program, `okayscript script game.okay` for a VM script.

## Getting the compiler

**Status: Experimental.** The native compiler is built by its own script, outside CMake, CI and releases (CLAUDE.md
rule 24a). Windows releases (from `claude2/okayscript-build-windows`, 2026-12-05) and test builds carry it as
`Tools\okayscript.exe` (`scripts/build-windows-dist.sh`); GitHub's okaycodegen-run job runs `okayscript build` with it on
a real Windows machine (`examples/okayscript_native`).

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
okayscript build <file.okay> [-o <executable>] [--target <t>] [--map <file>] [--ir] [--asm] [--no-opt] [-O] [--release]
                             [--emit exe|obj|runtime] [--shared-runtime] [--panic-hook]
                             [--warnings-as-errors] [--no-warnings] [--report json]
```

Compiles one module file and everything it imports into one executable. The program file names only itself; the
other files are found through `import` ("one source file at a time" is a usage error).

| Option | Meaning | Default |
|---|---|---|
| `-o <file>` | the output file | the input name without `.okay`; `.exe` added for windows-x64, `.wasm` for wasm32 (its loader `.js` beside it); `.o` for `--emit obj` |
| `--target <t>` | `linux-x64`, `linux-arm64`, `windows-x64` or `wasm32` | the machine the compiler runs on (`windows-x64` for `okayscript.exe`, `linux-x64` everywhere else, also on ARM64 Linux) |
| `--no-threads` | wasm32 only: one thread and plain (not shared) memory, for hosts that refuse shared memory (Supabase's Edge Runtime); starting a thread then fails (EAGAIN) | threads on: a program that can start one gets shared memory and runs in Web Workers |
| `--site <folder>` | wasm32 only, **Experimental** (2026-12-12, branch `claude/okayscript-web-9`, in review): writes `app.wasm` and `app.js` into the folder (made if needed), and `index.html` when the folder has none (a page that only starts the module); `-o` is not used with it | none |
| `--package` | with `--site`, **Experimental** (same branch): makes the folder ready to publish: a copy of every file but the pages, `.map` and `.gz` files named by its content (`app.<12 hex digits>.wasm`, FNV-1a), each page naming those copies, a gzip copy (`x.gz`, our own DEFLATE from okay.compress) of each text and WebAssembly file that it makes smaller, and `okay-package.txt` so that the next run takes it all back first. The plain names stay, for pages a server draws itself | off |
| `--source-map` | wasm32 only, **Experimental** (same branch): `<output>.map`, a Source Map revision 3 file from the back end's line table (columns are byte offsets in the module, as browsers read a module's map; the sources' text inside it), and a `sourceMappingURL` section in the module naming it | off |
| `--deps <file>` | **Experimental** (same branch): writes the program's own source files to `<file>`, one a line (the standard library's left out); what `okayscript serve --app` watches | none |
| `--no-jspi` | wasm32 only: the module waits (sleeps, sockets, TLS, crypto, name lookup) without JSPI, by stopping and going on by itself (the loader drives it); for hosts without WebAssembly.Suspending (Supabase's Edge Runtime); somewhat bigger (a web server example: 1.15 times) | JSPI where the host has it, else calls that wait cannot wait |
| `--release` | integer overflow wraps (two's complement) instead of panicking; the optimizer also inlines and moves loop-invariant code | off (a debug build) |
| `-O` (also `--optimize`) | the full optimizer (inlining, loop-invariant code motion), as `--release`, but integer overflow still panics: a debug build's checks with release speed elsewhere | off |
| `--no-opt` | skip the optimizer (every pass); wins over `-O` and `--release`'s optimizing | off |
| `--ir` | print the program's IR (after optimization) on standard output | off |
| `--asm` | print the x86-64 code as a listing on standard output (linux-x64 only; prints nothing for other targets) | off |
| `--map <file>` | write a link map: every function and data symbol and the module it came from | none |
| `--emit exe` / `--emit obj` | an executable, or a relocatable object for a C or C++ program | `exe` |
| `--emit runtime` | the one standard library object that `--shared-runtime` objects share; takes every system file of the program ([below](#one-runtime-for-several-objects---emit-runtime-and---shared-runtime)) | |
| `--shared-runtime` | with `--emit obj`: an object without its own copy of the standard library (below) | off |
| `--panic-hook` | with `--emit obj`: a panic also calls the host's `okayscript_panic` ([below](#--panic-hook)) | off |
| `--windows-stand-ins` | test only, with `--target windows-x64` (below) | off |

Options can come before or after the file name. The output name rules, exactly as `Driver.cpp` writes them:

| Input | Target | Default output |
|---|---|---|
| `game.okay` | linux-x64 or linux-arm64 | `game` |
| `game.okay` | windows-x64 | `game.exe` |
| `game.okay` | wasm32 | `game.wasm` and `game.js` (the loader) |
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
okayscript check <file.okay> [--target <t>] [--emit exe|obj] [--visibility-list] [--warnings-as-errors] [--no-warnings] [--report json]
```

Reads, parses and checks the program and its imports, and writes nothing. Exit code 0 when it is correct (also when
it only has [warnings](#warnings---warnings-as-errors---no-warnings)), 2 when it has a mistake; every mistake it finds
is printed ([How mistakes are reported](#how-mistakes-are-reported)). `--target` matters: some programs are correct for one target only (a raw system call that Windows does
not have, `extern "C"` outside an object, a `when os == windows` branch). `--emit obj` checks it as an object for C
or C++ (no `main` of its own: top-level statements are refused, OS2113). `check` always reads the program as a debug
build (`when debug` is true): `okayscript check x.okay --release` is a usage error (exit 64).

`--visibility-list` (for the migration tool, design note 75): instead of stopping at a member used where it is not
visible (OS2190) or an interface method implemented without `public` (OS2192), `check` writes one line per
declaration that needs a wider word, `file:line:col: public` (or `internal`), on standard output, and goes on.
`okayscript migrate` (step 9, below) and `scripts/okayscript_migrate_types.py --visibility` read it and write the
words.

```okayscript check
print("Hello, world!")
```

## okayscript run

```text
okayscript run [--target <t>] [--release] [-O] [--no-opt] <file.okay> [args...]
```

Builds the program into a private temporary file, runs it, deletes it, and ends with the program's own exit code.
Everything after the file name goes to the program, **options included**: `okayscript run prog.okay --release`
passes `--release` to the program. Put `--release`, `-O` and `--no-opt` before the file. `run` only runs programs for the
machine it is on: `--target linux-arm64` on Linux x86-64 is a usage error that tells you to `build` instead.

```okayscript run exit=3
import okay.os

List<string> a = os.Args()
print(a.Length())
for (unsigned long i = 1; i < a.Length(); i++) {
    print(a.Get(i).AsStr())
}
return 3
```

```output
1
```

Run as `okayscript run args.okay one "two words"` it printed `3`, `one`, `two words` and ended with exit code 3.
A top-level `return` with an `int` (or `main` returning `int`) gives the exit code; `return` alone, or the end of the
program, gives 0. `os.Args()` includes the program's own path first.

## Program files and module files

**Status: Implemented** (design note 65).

| The file you build | What runs |
|---|---|
| no `module` line, statements at the top level | the statements, in written order (the compiler makes the program's `main` from them) |
| no `module` line, `function main()` and no statements | `main` |
| `module name` and `function main()` | `main` (the older form; still works) |
| `module name`, no `main` | nothing: OS2014 `nothing to run` |
| top-level statements and `function main()` | refused: OS2110 |

A file that is imported must start with `module name` (else OS1003) and holds only declarations (a statement there is
OS2111), so importing a module never runs anything. The program's functions are named after its module: the `module`
name, or for a program file its file name (`add.okay` gives `add.Add`; a name that is not a plain identifier, or a
word of the language, gives `program`). The program's `main` is always the symbol `main`, so panic traces say
`at main (file:line:col)` with the line of the statement. The full rules are on
[Language Reference](Language-Reference#program-files).

## Targets: --target

**Status:** linux-x64 **Implemented**; linux-arm64 and windows-x64 **Experimental** (every test passes in our
simulator and with stand-ins; a selection also runs on real machines in CI); wasm32 **Experimental** (since 2026-12-12:
709 of the 748 test programs run in headless Chromium with the native output; no files or sockets in a page). Details
per target: [Platform Compatibility](Platform-Compatibility).

| Target | Output | Operating system calls |
|---|---|---|
| `linux-x64` | static x86-64 ELF executable | the `syscall` instruction |
| `linux-arm64` | static AArch64 ELF executable | `svc #0` with the arm64 numbers |
| `windows-x64` | PE32+ console `.exe`, imports only `kernel32.dll` | kernel32 functions through small adapters |
| `wasm32` | WebAssembly module `.wasm` and its JavaScript loader `.js` | the loader's `syscall` function (output, exit, memory, clocks; ENOSYS for files, processes and sockets) |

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

`--target` also sets the build constants `os` (`linux`, `windows` or `web`) and `arch` (`x64`, `arm64` or `wasm32`) that
`when` blocks test, so a program can choose code per target without any option of its own
([when](Functions-and-Control-Flow#when-choices-made-while-compiling)).

### WebAssembly: --target wasm32

**Status: Experimental** (2026-12-12). `okayscript build --target wasm32 game.okay` writes `game.wasm` and `game.js`.
A page imports the loader as an ES module and runs the program; what it prints goes to the browser's console unless
the page gives its own `stdout` and `stderr` functions:

```text
<script type="module">
  import { runOkayScript } from "./game.js";
  const code = await runOkayScript("game.wasm", { stdout: (line) => console.log(line) });
</script>
```

The program's `export "C"` functions are the module's exports, which JavaScript calls; its `extern "C"` functions are
JavaScript functions the page gives in `imports`. Whole numbers of 32 bits or fewer, `bool`, `char`, plain enums and
pointers are JavaScript numbers, `long` and `unsigned long` are BigInts, `float` and `double` are numbers, and a
`string_view` is a JavaScript string (the loader copies one from JavaScript into the program's heap for the call; an
export's `string_view` result must point at text that stays, such as a literal). A slice of numbers (`int[]`,
`const unsigned char[]`, `double[]`, and every whole-number and floating type) is a typed array of the same kind
(`Int32Array`, `Uint8Array`, `Float64Array`, `BigInt64Array` for `long[]` ...): an export takes a typed array or a plain
array, which the loader copies into the program's heap for the call, and a typed array gets the program's changes copied
back after it; a JavaScript function is given a typed array over the program's own memory, so what it writes there the
program sees (only during the call: the memory can move when it grows). A slice result, and a slice of anything else
(bool, char, structs, text), is refused with OS2264, as is a JavaScript function that gives back a `string_view`. A
struct in C's layout (numbers, `bool`, pointers, arrays of them and structs of them; its fields `public` to be read
from another module) is a plain JavaScript object with the same field names, as a parameter and as a result, both
ways: an export copies the object into the program's heap for the call (a missing field is 0, `long` fields are
BigInts, an array field is an array) and gives back a struct result as a new object; a JavaScript function is given an
object and may give one back. A struct with text, a slice or a class object inside has no C layout (OS2041). Calling an `extern "C"` function needs an
`unsafe` block, as on every target:

```okayscript check target=wasm32
module page

extern "C" function show_score(int score)

export "C" function AddPoints(int score, int points) -> int {
    int total = score + points
    unsafe {
        show_score(total)
    }
    return total
}

export "C" function Average(double[] values) -> double {
    double sum = 0.0
    foreach (v in values) {
        sum += v
    }
    return if (values.length > 0) sum / values.length as double else 0.0
}

function main() {
    print(AddPoints(0, 10))
}
```

```text
const game = await loadOkayScript("page.wasm", { imports: { show_score: (n) => console.log("score", n) } });
game.run();                          // main: prints 10 (and calls show_score)
game.exports.AddPoints(10, 5);       // 15
game.exports.Average([1, 2, 6]);     // 3 (a Float64Array works too)
```

Waiting: in a browser with JSPI (WebAssembly.Suspending, which Chromium has), a program that sleeps (`os.SleepMs`)
or reads standard input waits without freezing the page: `run()` and `runOkayScript` give a Promise, the page's timers
and events go on meanwhile, and the page's `stdin` function may answer with a Promise of the bytes. Without JSPI a
sleep is a busy wait.

Sockets: TCP works where the host has it, through `options.net`, an object shaped like Deno's `Deno.connect` and
`Deno.listen` (under Deno the loader uses Deno itself; a browser has no TCP). `prog.waiting.Name(...)` calls an exported
function as a Promise that may wait on sockets; such calls and main run one at a time. A server program (`net.Listen`
and `http.Serve`) runs as a Supabase Edge Function or under any `Deno.serve` through the loader's `serveOkayScript`:
each request reaches the program as a connection on its listener, and its answer comes back as a `Response`.
Supabase's Edge Runtime has neither shared memory nor JSPI: build for it with `--no-threads --no-jspi`. Experimental: tested in Chromium (also with JSPI removed) and plain Node, and a real server (OpenWar's) runs this way on Supabase Edge Functions.

HTTP in a page: a browser has no sockets, so `http.Send`, `Get` and `Post` and `https.Send`, `Get` and `Post` go through
the page's `fetch` while main waits (with JSPI, or a `--no-jspi` build), with the same calls and the same `Response`.
What the browser does by itself differs from a socket: it follows redirects, sets `Host`, `Connection` and
`Content-Length` itself, checks https certificates itself (a `tls.ClientConfig` does not reach it), lets a page read only
the fields CORS allows, and refuses another origin that does not allow the page (seen as a refused connection). The
streamed calls (`Open`, `OpenGet`) still need sockets. Where the host has sockets (Deno), okay.http speaks HTTP/1.1
itself, as on every other target. Experimental: tested in Chromium (GET, POST, a 404, another origin through CORS, a
closed port; also with JSPI removed).

```text
import { serveOkayScript } from "./server.js";
Deno.serve(await serveOkayScript(new URL("./server.wasm", import.meta.url), { env: Deno.env.toObject() }));
```

A panic prints its message, the failed check's position and then the stack as `  at <function>` lines (the
JavaScript engine's WebAssembly frames, by the module's function names; without lines and columns, which only the
failed check has).

A site to publish (**Experimental**, 2026-12-12, branch `claude/okayscript-web-9`, in review): `--site <folder>` writes
`app.wasm`, `app.js` and an `index.html` that starts it; `--package` adds content-hashed copies and gzip copies;
`--source-map` writes a source map the browser's developer tools read (see the options above).

Not yet on wasm32: files and processes (the browser has none: an IoError), UDP, `net.Poller`, structs and arrays across
the JavaScript boundary. Design and status: `docs/design/okayscript_wasm.md`.

## Debug and release builds: --release, -O, --no-opt

**Status: Implemented** on all three targets (`-O` since 2026-12-08, design note 115).

| | Debug (default) | `-O` | `--release` |
|---|---|---|---|
| `+ - *` and unary `-` on integers | panic when the result does not fit the type | panic (as debug) | wrap (two's complement) |
| Array and slice bounds, division by zero, `MIN / -1`, shifts past the width | panic | panic | panic (the same) |
| Optimizer | level 1: folding, propagation, redundancy and dead code removal, loop rotation; every call kept, so a panic's stack trace lists every frame | level 2: also inlining and loop-invariant code motion (an inlined call has no frame in a trace) | level 2, as `-O` |
| Leak report for class objects | on (each object 8 bytes bigger) | on | off |
| Build constants for `when` | `debug` true, `release` false | as debug | `release` true, `debug` false |

`-O` changes only how much the optimizer does, never what a program means: the same output and the same panics as a
debug build (only a panic's stack trace can have fewer frames). `--release` is `-O` plus wrapping overflow and no leak
report. Every executable leaves out the functions `main` cannot reach before it is optimized (most of the standard
library in a small program), and the optimizer's inlining has a total budget for the whole program, so neither option
makes a build slow or large: a one-line program builds in about 0.15 s with `--release`, and a 2,000-function call chain
in about 0.5 s ([Performance and Benchmarks](Performance-and-Benchmarks#compile-time)).

`--no-opt` turns the optimizer off in either build. Output must be the same with and without it; the test suite checks
that.

```okayscript panic
function Grow(int x) -> int {
    return x * 2
}

int big = 2000000000
print(Grow(big))
```

```text
panic: integer overflow in int multiplication
  at program.Grow (main.okay:2:14)
  at main (main.okay:6:7)
```

With `-O` it still panics (the same message; `Grow` may be inlined, so the trace can be shorter):

```okayscript panic flags=-O
function Grow(int x) -> int {
    return x * 2
}

int big = 2000000000
print(Grow(big))
```

```text
panic: integer overflow in int multiplication
  at main (main.okay:2:14)
```

The same program with `--release` wraps:

```okayscript run flags=--release
function Grow(int x) -> int {
    return x * 2
}

int big = 2000000000
print(Grow(big))
```

```output
-294967296
```

A panic prints `panic: <message>` and one `at function (file:line:col)` line per frame on standard error, and the
process ends with exit code 70. For wrapping on purpose in a debug build, write the wrapping operators `+%`, `-%`, `*%`
(see [Data Types and Variables](Data-Types-and-Variables)).

## Looking inside: --ir, --asm, --map

These print what the compiler made. They are for compiler work and for finding out why something is slow.

**`--ir`** prints the whole program in OkayCodegen's IR (a three-address code: one operation per line on virtual
registers `v0`, `v1`...), after the optimizer, with the source position of each instruction. The whole standard
library is printed too (about 8,800 lines for a two-function program in a debug build). For this program:

```okayscript run
function Add(long a, long b) -> long {
    return a + b
}

print(Add(40, 2))
```

```output
42
```

`okayscript build add.okay --ir` began with this (real output, trimmed after `main`): the debug build's overflow check
is the `xor`/`and`/`clt` sequence and the branch to `PanicSite`.

```text
func add.Add
entry:
  add v2, v0, v1  @add.okay:2:14
  xor v3, v0, v2  @add.okay:2:14
  xor v4, v1, v2  @add.okay:2:14
  and v5, v3, v4  @add.okay:2:14
  clt v6, v5, 0  @add.okay:2:14
  br v6, @1, @2  @add.okay:2:14
@2:
  ret v2  @add.okay:2:14
@1:
  leasym v7, .site.0  @add.okay:2:14
  call _, okay.core.PanicSite(v7, 0, 0, 0)  @add.okay:2:14
  ret 0  @add.okay:2:14
func main
entry:
  call _, okay.core.StackGuardStart(0)  @add.okay:5:1
  call v0, add.Add(40, 2)  @add.okay:5:7
  call _, okay.core.PrintI64(v0)  @add.okay:5:1
  ret 0  @add.okay:5:1
```

With `--release --ir`, `Add` has no check and `main` was inlined and folded to a constant (real output, trimmed):

```text
func add.Add
entry:
  add v2, v0, v1  @add.okay:2:14
  ret v2  @add.okay:2:14
func main
entry:
  call _, okay.core.StackGuardStart(0)  @add.okay:5:1
  call _, okay.core.PrintI64(42)  @add.okay:5:1
  ret 0  @add.okay:5:1
```

The top-level statements cost nothing: the same program written as `module add` with `function main() { print(Add(40,
2)) }` gives the same IR and the same machine code (only the source positions after `@` differ). The compiler's tests
check this (`okayscript/native/tests/zero_cost/`).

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
  000036  BF 00 00 00 00                  mov rdi, 0
  00003b  E8 00 00 00 00                  call okay.core.StackGuardStart
  000040  BF 2A 00 00 00                  mov rdi, 42
  000045  E8 00 00 00 00                  call okay.core.PrintI64
```

(The listing shows that a function which is never inlined still keeps its parameters in stack slots first; that is
the real code today.)

**`--map <file>`** writes one line per item: `program NAME`, `module NAME` for each standard library module linked,
`func SYMBOL MODULE` and `data SYMBOL MODULE` for every symbol, `start _start okaycodegen`, and for windows-x64 one
`import NAME kernel32.dll` per imported function. The tests use it to prove a program holds only our own code. The
start of the map of `add.okay` (655 lines in all):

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

### One runtime for several objects: --emit runtime and --shared-runtime

**Status: Implemented** on linux-x64 (programs and shared libraries); windows-x64 and linux-arm64 objects
**Experimental** (checked with the stand-ins, MinGW's linker and the simulator here, not yet run on real machines).

A plain `--emit obj` object carries its own copy of the standard library: its own `okay.core`, its own `okay.mem` heap
and its own copy of every module it imports. Two such objects cannot hand each other memory, and an object that
imports another's module holds a second copy of it. For a program with several OkayScript objects (OkayEngine's
systems), build them like this instead:

```text
$ okayscript build a.okay --emit obj --shared-runtime -o a.o
$ okayscript build b.okay --emit obj --shared-runtime -o b.o
$ okayscript build --emit runtime a.okay b.okay -o okayscript_runtime.o
$ g++ main.cpp a.o b.o okayscript_runtime.o -o program
```

- `--shared-runtime` objects hold only their own module's code and data and their `export "C"` functions. Their
  module's functions and variables are global symbols with hidden visibility (other objects of the same program or
  shared library see them; a shared library does not export them), so `b.okay` can `import a` and call it directly.
- `--emit runtime` writes the standard library functions those systems use, once, and one heap: a block one object
  allocates may be freed by another. It takes every system file of the program (each has its own object); a module a
  system imports that is not in that list (for example another system that is switched off) goes into the runtime.
- Small functions are still inlined into each object as before (each object is optimized with everything it
  imports); only the copies that another object defines are taken out afterwards. Generic instances, lambdas and
  strings stay private to each object.
- Build the runtime and the objects with the same `--target`, `--release` and `--panic-hook`: each object refers to
  a symbol named after them (`okayscript.runtime.linux_x64.release.panic_hook`), so a mix fails to link with that name
  in the message.
- The one heap is not locked: as before, OkayScript code in objects must not allocate on two threads at once (threads
  in objects are not done yet).

Engine modules are imported by their full name, `import engine.core.checksum`: the compiler looks beside the
importing file, then in the folders above it for `engine/core/checksum.okay` or `okayscript/engine/core/checksum.okay`.

## No operating system: --freestanding

Status: **Experimental** (2026-12-10, design note 123): linux-x64 and linux-arm64 machine code; tested with
executables and objects whose code is searched for system call instructions, a linux-arm64 one run in our AArch64
simulator and a linux-x64 object called from a C++ program. Not yet run on real hardware with no OS.

```text
okayscript build kernel.okay --freestanding --entry Start [--target linux-x64|linux-arm64] [-o kernel]
okayscript build kernel.okay --freestanding --emit obj    # an object for your own boot code or C to call
okayscript check kernel.okay --freestanding --entry Start
```

For code with no operating system under it (a kernel, boot code, a small device): no operating system layer is
linked, and nothing the program calls may need one.

- **The entry point.** An executable starts at the function `--entry` names (OS2242 without it): a function of the file
  built, with no parameters and no result. The start code (no system call) runs the module variables' setup, calls it,
  and if it returns, loops for ever: there is no process to end. Whatever jumps to the start (a loader, boot code)
  must give it a stack. An object needs no entry: the code it is linked with calls its `export "C"` functions.
- **What works:** numbers, structs, arrays, enums, `match`, generics, lambdas that capture nothing, module variables,
  pointers in `unsafe` (a device's memory), and `export "C"` / `extern "C"` in an object. `when freestanding { }`
  chooses code for these builds.
- **What is refused:** every call that reaches the operating system, at its place in your code (OS2241, the system
  call named): `print`, files, the heap (a `List` that grows, `string` building, `spawn`), threads, clocks. `extern
  "C"` in an executable (OS2040: nothing links it). `--target windows-x64` (a Windows image needs the Windows loader),
  `--panic-hook`, `--shared-runtime` and `--emit runtime` are usage errors with it; `--entry` without it too.
- **Panics.** A failed check (an index out of bounds, an overflow in a debug build) calls the program's own handler,
  set with `SetPanicHandler(handler)`; the handler gets a `PanicInfo` (`message`, `file`, `line`, `column`), and the
  program then stops in a loop that never ends (also when no handler was set).

```okayscript check flags=--freestanding,--entry,Start
module kernel

const unsigned long kDevice = 0x9000000  // where this machine's result register is (an example address)

long checks = 0

function OnPanic(PanicInfo info) {
    checks += 1
    unsafe {
        ptr<long> device = kDevice as ptr<long>
        device[1] = info.line
    }
}

function Sum(long[4] items) -> long {
    long s = 0
    for i in 0..4 {
        s += items[i]
    }
    return s
}

function Start() {
    SetPanicHandler(OnPanic)
    long[4] items = [1, 2, 3, 4]
    unsafe {
        ptr<long> device = kDevice as ptr<long>
        device[0] = Sum(items)
    }
}
```

## Test-only option: --windows-stand-ins

`okayscript build --target windows-x64 --windows-stand-ins` writes the Windows program's exact code as a Linux ELF in
which every kernel32 function is a stand-in that does the documented job with Linux calls and checks the Microsoft
x64 calling rules (stack alignment, shadow space). The test suite uses it to run Windows code on Linux. It is never
shipped and must not be mistaken for a Windows build.

## How mistakes are reported

**Status: Implemented** (several mistakes per run and "did you mean" since 2026-12-09; several syntax mistakes in one
body, keyword suggestions and `--report json` since 2026-12-12; tested by `okayscript/native/tests/bad/multi_*` and
`bad/meant_*`, whose whole report is compared, and `tests/commands.sh` for `--report json`).

Each mistake is one line in the form `file:line:col: error CODE: message`, then the source line and a caret under the
column, on standard error; the exit code is 2. Codes are `OS1xxx` for the lexer and parser, `OS2xxx` for the checker
and `OS3xxx` for warnings. As run:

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

**Several mistakes in one run.** The compiler does not stop at the first mistake. The parser goes on at the next
top-level declaration; the checker goes on at the next statement and the next function. Each independent mistake is
reported once, and nothing that only follows from an earlier one: a variable whose declaration failed is not
"unknown" on the lines that use it. As run (`total` is never reported again, `Twice` has its own mistake):

```okayscript error=OS2001
module several

function Sum(int a, int b) -> int {
    var total = a + missing
    total = total + b
    return total
}

function Twice(int x) -> int {
    bool wrong = x
    return x * 2
}

function main() {
    print(Sum(1, 2) + Twice(3))
}
```

```text
several.okay:4:21: error OS2001: unknown name `missing`
        var total = a + missing
                        ^
several.okay:10:18: error OS2002: expected bool, found int
        bool wrong = x
                     ^
```

The rules, so the report can be trusted:

- The first mistake printed is the first one found, the same one earlier versions stopped at. The others follow in
  file order (file, line, column).
- At most 20 are printed; then one line says how many more there are (`... and 5 more errors (the first 20 are
  shown)`).
- While a file does not parse, only its syntax mistakes are reported: checking a half-read file would only give
  mistakes that follow from them. Inside a function body the parser goes on at the next statement (the next line
  indented like the broken one, outside the brackets it left open), so several syntax mistakes in one function are
  all reported. A line that goes on with the broken statement (`else`, `catch`, `.Method()`, `&&`, `||`) is never
  read as a new statement, a stray `{` or `}` in the middle of a line opens or closes nothing, and a second mistake on
  the line of the last one, or one that only follows from a lost `}`, is not printed.
- A mistake in a declaration (a struct's fields, a function's parameter types, two things with one name) is reported
  with the other mistakes of the same kind, and the function bodies are then not checked. Mistakes inside function
  bodies, constants and module variables are all reported together.
- A mistake in a generic function is reported once, not once per type it is used with.

**"Did you mean".** When a name, a type, a field, a method, an enum case, a named argument, a name of an imported
module or a module is not known and exactly one known name is close to it (one or two letters added, removed, changed
or swapped, or the same word in other capitals), a second line under the caret suggests it. The first line does not
change. As run:

```okayscript error=OS2001
module meant

function Total(int count) -> int {
    return coutn + 1
}

function main() {
    print(Total(3))
}
```

```text
meant.okay:4:12: error OS2001: unknown name `coutn`
        return coutn + 1
               ^
    did you mean `count`?
```

Nothing is suggested when two names are equally close, or none is close.

A misspelt keyword is suggested the same way, when the statement or declaration it starts does not read
(`retrun x + 1`, `whiel (..)`, `strcut Point { .. }`) or is one lone word (`retun`, `brek`). As run:

```okayscript error=OS1002
module keywords

function Count(int n) -> int {
    int total = 0
    whiel (total < n) {
        total = total + 1
    }
    return total
}

function main() {
    print(Count(3))
}
```

```text
keywords.okay:5:23: error OS1002: expected the end of the statement, found '{'
        whiel (total < n) {
                          ^
    did you mean `while`?
```

**`--report json`** (`build`, `check`, `run`): each mistake and warning is one line of JSON on standard error instead
of the text form, for editors and tools. The fields are `file`, `line`, `column`, `severity` (`"error"` or
`"warning"`), `code` and `message`, and, when there is one, `note` (the "did you mean" line) with `replace` and `with`
(the word on that line and the word that replaces it). More mistakes than are shown are one line `{"more":N}`. Any
other format after `--report` is a usage error (exit code 64). For the `coutn` example above (its parameter `count`
is then unused, so a warning follows):

```text
{"file":"meant.okay","line":4,"column":12,"severity":"error","code":"OS2001","message":"unknown name `coutn`","note":"did you mean `count`?","replace":"coutn","with":"count"}
{"file":"meant.okay","line":3,"column":20,"severity":"warning","code":"OS3002","message":"the parameter `count` is never used (name it `_count` if that is meant)"}
```

Not done: `--explain CODE` (a longer text per code).

## Build flags: -D

Status: **Implemented** (2026-12-10, design notes 157 and 195), `build`, `check`, `run` and `script`.

`-D NAME=VALUE` (or `-DNAME=VALUE`; `-D NAME` is `-D NAME=true`) sets the program file's top-level constant `NAME`
to VALUE for this build: `true` or `false`, a number, or else text. A `const bool` set this way, or as written, is a
build flag that `when` can test ([when](Functions-and-Control-Flow#when-choices-made-while-compiling)). A name with
no top-level constant is OS2099 (so a misspelling is never quietly ignored), a value that does not suit the
constant's type OS2002, and the compiler's own build constants (`os`, `arch`, `release`, `debug`, `panic_hook`,
`object`, `freestanding`) cannot be set (exit code 64). `okayscript script` takes the same options before the file,
with the same values and the same refusals; a module the program imports is not changed.

```text
okayscript build game.okay -D LOGGING -D LEVEL=3 -D MODE=fast
okayscript script -D LOGGING -D LEVEL=3 game.okay
```

## Warnings: --warnings-as-errors, --no-warnings

**Status: Implemented** (2026-12-09; tested by `okayscript/native/tests/warn/`, where everything printed is compared).

A warning is about code that is allowed but is probably a mistake. It is printed like a mistake, with the word
`warning` and a code `OS3xxx`, after the mistakes of the same run. A warning does not stop a build and does not change
the exit code: `okayscript check` of a program that only has warnings exits with 0. `build`, `check`, `run`, `profile`
and `debug` all print them.

| Code | Warns about |
|---|---|
| OS3001 | a local variable that is never used |
| OS3002 | a parameter that is never used |
| OS3003 | an `import` whose name is never written |
| OS3004 | code right after `return`, `break`, `continue`, `throw` or `panic(..)` in the same block |
| OS3005 | a local variable that is given values and never read |
| OS3006 | a comparison of an unsigned value with a literal 0 that is always true or always false |
| OS3007 | a local variable or parameter whose name hides a function or a type of the module, a function of the prelude, or `print` (2026-12-12) |
| OS3008 | the result of a call is dropped, and the call can change nothing: a method of a plain struct that only works out a value (2026-12-12) |

```okayscript warning=OS3001
function Area(int width, int height) -> int {
    var unused = width + 1
    return width * height
}

print(Area(2, 3))
```

```text
warn.okay:2:9: warning OS3001: the variable `unused` is never used (remove it, or name it `_unused`)
        var unused = width + 1
            ^
```

Options (before the file name):

- `--warnings-as-errors`: a warning stops the build. The warnings are printed as usual, then one line says why, and
  the exit code is 2. For a build that must stay clean (CI).
- `--no-warnings`: no warning is printed.

Silencing one warning in the code:

- A variable or parameter whose name starts with `_` is never reported unused (`_unused`, `_event`).
- A comment `// allow(OS3002)` on the line the warning points at silences that code there
  (`// allow(OS3001, OS3005)` for several). Text after it in the comment is free: say why.

What is never reported, on purpose: a variable whose type has cleanup (a `string`, a `List`, a file, a lock's guard:
holding it is its use); a `ref` parameter that is only set; a parameter of a method of a type that lists an interface,
of an interface's own method, of a C function (`export "C"`, `extern "C"`) or of a lambda (their shape is fixed by
something else), and a parameter whose type is a generic function's own type parameter (`Kind<T>(T x)`: it may be
there only to say the type); an import of `okay.thread` or `okay.async` (`spawn` and `async` need them without naming them) and of
a module that adds `extend` methods, attributes or C functions; OS3006 inside a generic function's copy. The details
per code are on [Common Errors and Solutions](Common-Errors-and-Solutions#warnings).

OS3007 and OS3008 are kept narrow so they are never wrong. OS3007 is about the module's functions and types, the
prelude's functions and `print`/`panic` (a local that hides another local, a parameter, a field or a module variable
is already a mistake, OS2004; an import's name is not listed, as `text` beside `import okay.text` is common). OS3008
is only for a method of a struct (not a class) whose fields hold no pointer, string, class object, slice or function
value, that takes `this` and its other parameters to read only, and whose body is one `return` of an expression that
calls nothing but other such methods; a call with `try` is never reported. As run:

```okayscript warning=OS3008
struct Vec {
    public int x
    public int y

    public function Doubled() -> Vec {
        return Vec { x = x * 2, y = y * 2 }
    }
}

Vec v = Vec { x = 1, y = 2 }
v.Doubled()
print(v.x)
```

```text
main.okay:11:3: warning OS3008: the result of `Doubled` is not used, and the call changes nothing (`Doubled` only works out a value): use the result, or remove the call
    v.Doubled()
      ^
```

```okayscript warning=OS3007
function Count() -> int {
    return 1
}

int Count = 7
print(Count)
```

```text
main.okay:5:5: warning OS3007: the variable `Count` hides the function `Count` (line 1) here (rename it, or name it `_Count`)
    int Count = 7
        ^
```

The standard library and every test program and example in the repository compile without a warning.

## Exit codes

| Code | `build` / `check` | `run` |
|---|---|---|
| 0 | done | the program's own code (0..255) |
| 2 | the source has a mistake (or, with `--warnings-as-errors`, a warning) | the same, before anything ran |
| 64 | usage: unknown option, no file, two files, unknown target, `run` for another target | the same |
| 66 | the source file cannot be read | the same |
| 70 | the compiler could not finish (OkayCodegen could not write the output, the built-in standard library is missing) | also: a program that panicked (panics always exit 70), or a program that could not be started |
| 73 | the output (or `--map` file) cannot be written | the temporary file cannot be written |
| 128+N | | the program was killed by signal N (Linux), for example 139 for a bad pointer in `unsafe` code, or for a stack overflow on linux-arm64 (on linux-x64 a stack overflow is a panic, exit code 70) |

These match the VM command line's codes (64, 66, 73 are the BSD `sysexits` numbers).

## Imports and where files are found

`import a.b` looks for `a/b.okay`, in this order: beside the importing file, then beside the program file, then (in a
project) in the project's `src/` folder and in the package named `a` ([Projects and
Packages](Projects-and-Packages#where-imports-are-found-in-a-project)), then in the standard library built into the
compiler (for `okay.*` names). Both `/` and `\` work in paths on Windows. An import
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
| `OKAYSCRIPT_DEBUGGER` | `okayscript debug` | the debugger to start (a full path; `--debugger` wins over it). Without it: gdb on `PATH` (Linux); WinDbg, Visual Studio, then the Windows SDK's windbg and cdb (Windows) |
| `PATH`, `LOCALAPPDATA`, `ProgramFiles(x86)` | `okayscript debug` | where it looks for gdb (Linux), and for WinDbg, `vswhere` and the Windows SDK debuggers (Windows) |
| `OKAYSCRIPT_PATH` | `okayscript build`, `run`, `check`, `test`, `doc` and `script` | the library search path: folders separated by `:` (`;` on Windows), searched for imports after the program's own folders; `name=folder` gives the package `name` ([Projects and Packages](Projects-and-Packages#libraries-outside-the-programs-folder-okayscript_path-and-library_paths)) |
| `OKAYSCRIPT_REGISTRY` | `okayscript fetch`, `add`, `publish`, and the project commands | the registry folder when `okayscript.toml` names none ([Projects and Packages](Projects-and-Packages#okayscript-pack-and-publish-registries)) |
| `OKAYCODEGEN_TIME` | `okayscript build`, `run` | set (to anything): print each compile phase's time and the peak memory so far on standard error (`time: check 0.046 s (peak 37 MB)`, ...), and the inlining budget (`inline: module 7274 instructions, budget 40000, used 15233`). For finding where a slow build goes; design note 115 |

The compiler reads no other variables (`OKAYSCRIPT_PATH` for imports, `OKAYSCRIPT_REGISTRY` only for packages; `debug` reads the three above to find a debugger; `OKAYCODEGEN_TIME` only adds the report). A compiled program reads only what its own code asks for (`os.Env`). The test
scripts use their own: `OKAY_TEST_DIR` (an empty folder per test program), `TARGETS`/`OKAYSCRIPT_TARGET` (which
targets the suite runs), `OKAY_ARM64_STEPS=1` (the simulator prints its step count), `OKAYSCRIPT` (the compiler
`scripts/wiki_examples.py` uses).

## okayscript fmt

**Status: Implemented** 2026-12-05 (native compiler; tested on Linux by `tests/fmt/run_fmt.sh`: two layout cases, and
the 322 `.okay` files of the library, the run tests and selfhost formatted, formatted again with no change, and the 10
it changes compiled to the same `--release --ir`; 2026-12-06).

```text
okayscript fmt [--check] <file.okay | folder>...
```

Puts each file in the one standard layout, in place; a folder means every `.okay` file under it (folders whose name
starts with `.` are skipped). `--check` changes nothing: it prints the files that are not in the layout and exits 1
when there is one. There are no style options. The layout:

- 4 spaces of indent per open `{`, `(` or `[` (several opened on one line count once); a line that starts by closing
  one goes back to the opening line's indent; `case` and `default` sit one step left of the statements of a `switch`;
  a line that continues an expression (the line before ends with an operator, or this one starts with `.` or one)
  gets one more step, except inside `( )` and `[ ]`, where a line written further right (arguments aligned under the
  line above) keeps its place; the body of `if (...)`, `for (...)`, `while (...)` or `else` written without braces on
  the next line gets one step. `} while (...)` and `do x while (...)` end a `do` and are not headers.
- One space around `=` and the binary operators, after `,` and `;`, before `{`, between a keyword and its `(`
  (`if (`, `while (`); none inside `( )` and `[ ]`, before `,` `;` `)` `]`, or between a name and its call's `(`.
- `<`, `>`, `.`, `..`, `..=`, `?`, `:`, `++`, `--` and `@` keep the spacing they were written with: `List<int>` and
  `a < b` look the same to the formatter, and `>>`, `..` and `+%` are two tokens side by side. A `+ - * &` that starts
  a value (after an operator, `(`, or the `)` of `if (...)`: `if (x < 0) -x else x`) has no space after it; one that
  starts a line keeps its spacing (`x = x` then `+ 10` on the next line is a sum).
- At most one blank line in a row, none after a line ending with `{` or before a line starting with `}`; no spaces at
  line ends; Unix line ends; one line end at the end of the file.
- Comments stay where they are; a comment after code keeps the gap it was written with (aligned comments stay
  aligned). The inside of a string or comment that spans lines is never changed. Lines are never joined or split.

Formatting never changes what a program does: before a file is written, the new text is read by the lexer again and must
give exactly the same tokens (and the same tokens on each line). A file the lexer refuses, or one the formatter would
change wrongly, is left as it is with a message (exit code 2). Formatting twice gives the same text as formatting once.

Example, as run (`messy.okay` holds `function main() {`, `print(1+2)` and `}`):

```text
$ okayscript fmt --check messy.okay
messy.okay
1 file(s) not formatted (okayscript fmt to format them)
$ okayscript fmt messy.okay
formatted messy.okay
$ cat messy.okay
function main() {
    print(1 + 2)
}
```

| Exit code | Meaning |
|---|---|
| 0 | done (with `--check`: every file is in the layout) |
| 1 | `--check` only: some file is not in the layout |
| 2 | a file could not be formatted (the lexer refuses it); it was left as it is |
| 64 | usage: no file, an unknown option |
| 66 / 73 | a file cannot be read / written |

The language server does the same for **Format Document** (`textDocument/formatting`, below).

## okayscript test

**Status: Implemented** 2026-12-08 (native compiler; tested on Linux x86-64 by `tests/testcmd/run_testcmd.sh`: passing
tests, failing `Equal`, `True` and `Near` checks, a panic, `--release`, `--filter`, an import alias, refused files. Not
yet run on Windows, where it starts each test with `_spawnv`: unverified).

```text
okayscript test [file.okay | folder]... [--filter text] [--release]
```

Runs the tests of module files. A test is a function marked `@test` (an attribute of
[okay.test](Standard-Library-Reference#okaytest)) with no parameters and no result, in a module file that imports
`okay.test`; its checks are `test.Equal(got, want)`, `test.True(condition)` and `test.Near(got, want, within)`. A
folder means every `.okay` file under it; with no file, the current folder. Files that do not import `okay.test` are
skipped.

```okayscript obj
module shapes_test
import okay.test

function Grow(int x) -> int {
    return x + 1
}

@test
function GrowsByOne() {
    test.Equal(Grow(2), 3)
}

@test
function NearEnough() {
    test.Near(0.1 + 0.2, 0.3, 0.000001)
}
```

How it runs: each test file is compiled once for this machine, with a `main` added after its last line (so every line
and column stays the file's own) that runs the test named by the program's first argument. The program is then started
once per test, with its output kept: exit code 0 is a pass. A failed check writes `check failed: ...` and panics; a
panic of any kind ends only that test's process, so the other tests still run. The report gives the message and the
line and column in the test file (the first frame of the panic's stack trace that is in the file); what a failed test
printed is shown under it. `--filter text` runs only the tests whose name contains the text. `--release` builds the
tests as `okayscript build --release` does (integer overflow wraps there instead of panicking).

Example, as run (`tests/testcmd/shapes_test.okay` of the repository, 8 tests):

```text
$ okayscript test shapes_test.okay
shapes_test.okay
  pass  AreaOfABox
  pass  TextsAreEqual
  FAIL  AreaIsWrong  shapes_test.okay:32:10: Equal: got 10, want 11
        | about to check
  pass  NearEnough
  FAIL  NotNear  shapes_test.okay:42:10: Near: got 1.5, want 1.25 (within 0.1)
  FAIL  NotTrue  shapes_test.okay:47:10: True: the condition is false
  FAIL  Overflows  shapes_test.okay:14:14: panic: integer overflow in int addition
  pass  StillRunsAfterAPanic
8 tests: 4 passed, 4 failed
```

A test file may not have a `main` of its own, and must be a module file; a `@test` function with parameters or a result
is refused. A test may say `throws E` (since 2026-12-12, design note 211): it uses `try` like any function, and an error
that leaves it fails the test with "the test ended with the error E.Case" at the test's own line. Not done yet: a time limit for a test that never ends; tests of other targets (`--target`); running tests
at the same time.

| Exit code | Meaning |
|---|---|
| 0 | every test passed (or none was found: it says `no tests found`) |
| 1 | a test failed |
| 2 | a test file has a mistake (the other files still run) |
| 64 | usage: an unknown option, `--filter` with no text |
| 66 / 73 | a file cannot be read / the test program cannot be written |

## okayscript doc

**Status: Implemented** 2026-12-08 (native compiler; tested on Linux x86-64 by `tests/testcmd/run_testcmd.sh`, the
page compared with `tests/doc/geometry.expected.md`). The pages are for our own use (CLAUDE.md rule 5): plain Markdown,
no website.

```text
okayscript doc <file.okay | folder>... [-o <folder>]
```

Writes one reference page per module file from the `///` comments on its public declarations. A doc comment is the run
of `///` lines right above a declaration (attribute lines may stand between); `//` comments are not doc comments. The
`///` lines above the `module` line describe the module. Each file is checked first, as `okayscript check --emit obj`
checks it, so a page is only made for code that compiles; program files (no `module` line) are left out.

A page lists the public types (structs and classes with their public fields, properties and methods; enums with their
cases; interfaces with their methods), the public constants and module variables, and the public functions, in written
order within each group. Each entry shows its declaration as the compiler sees it (the same text as the language
server's hover; a constant's value and a variable's type are the checker's) and then its doc comment; a public
declaration with no doc comment is listed too. With `-o` the pages go to that folder as `<module name>.md` (the folder
is made if missing); without it, to standard output.

```okayscript obj
/// Shapes on a flat plane.
module geometry_doc

/// A point on the plane.
public struct Point {
    /// Across, from the left.
    public double x
    public double y
}

/// The largest side a shape may have.
public const int kMaxSide = 1000
```

Part of its page, as run:

```text
$ okayscript doc geometry_doc.okay
# Module `geometry_doc`

`geometry_doc.okay`, made by `okayscript doc` from its `///` comments.

Shapes on a flat plane.

## Types

### `Point`

    public struct Point

A point on the plane.

Fields:

- `public double x`: Across, from the left.
- `public double y`

## Constants and module variables

### `kMaxSide`

    public const int kMaxSide = 1000

The largest side a shape may have.
```

(On the real page each declaration is in a fenced `okayscript` block; it is indented here so it reads inside this
example.) Not done yet: the methods an `extend` block adds, links between pages.

| Exit code | Meaning |
|---|---|
| 0 | done |
| 2 | a file has a mistake (the other files are still done) |
| 64 | usage: no file, an unknown option |
| 66 / 73 | a file cannot be read / a page cannot be written |

## okayscript serve

**Status: Implemented** 2026-12-12 (branch `local/okayscript-web-3`; tested on Linux x86-64 by
`okayscript/native/tests/web_dev/run_dev.sh`; not run on Windows yet).

```text
okayscript serve <folder> [--port N] [--api <server.okay>] [--app <client.okay>]
```

The development server for a web front end and its OkayScript back end (stage W6 of
`docs/design/okayscript_web.md`). It serves the folder's files on `http://127.0.0.1:N` (8000 when no port is given) with
no caching, and every open HTML page reloads itself when a file in the folder changes (`okay.http.dev`'s live reload).
With `--api`, it also builds the back end with this same compiler, starts it with the `PORT` environment variable set to
a free port (the back end listens on 127.0.0.1 at that port), and forwards every request to `/api` or `/api/...` to it,
so the page and its back end share one origin. When a file under the back end's folder changes, the back end is rebuilt
and restarted; a change that does not build keeps the old one running and prints the compiler's message. Ctrl+C stops
it. The server itself is an OkayScript program kept inside the compiler (`okayscript/native/src/serve.okay`), built for
this machine each time.

With `--app` (**Experimental**, 2026-12-12, branch `claude/okayscript-web-9`, in review; tested on Linux x86-64 in
headless Chromium by `okayscript/native/tests/wasm/hotreload/run_hotreload.js`), it also builds an OkayScript front end
for wasm32 into the folder (as `okayscript build --target wasm32 --no-threads --site <folder>`: the dev server's pages are
not cross-origin isolated, which a module with threads needs), and builds it again when one of the `.okay` files it
uses changes (the files the compiler read, from `--deps`; a file it does not use changes nothing). The new module in the
folder reloads the open pages; a change that does not build keeps the last good front end and prints the compiler's
message (`okay.http.dev`'s `Frontend`).

A packaged site (`--site <folder> --package`) is served by `okayscript serve <folder> --api <server.okay>` or by any
static file host; a host that sends `x.gz` with `Content-Encoding: gzip` to browsers that accept gzip, and lets
browsers keep the hashed names for a long time, gets the most from it. Tested with the Notes application both ways
(`okayscript/native/tests/wasm/notes/run_packaged.js`; the static server is one written in the test).

## okayscript bench and okayscript repl

**Status: Implemented** (`bench`) and **Experimental** (`repl`), 2026-12-12; Linux x86-64 tested by
`tests/project/run_project.sh`, Windows unverified.

```text
okayscript bench [file.okay | folder]... [--filter text] [--time ms] [--runs n] [--debug]
okayscript repl [--max-instructions N] [--max-memory N] [--max-depth N]
```

`bench` runs the `@bench` functions of module files that import okay.bench, as `test` runs tests (the same runner):
each in its own process, as a release build, timed over enough calls to fill `--time`, `--runs` times; it reports the
median time per call. `repl` is an interactive prompt on the script VM. Both are described, with examples, on
[Projects and Packages](Projects-and-Packages#okayscript-bench-benchmarks).

## Debugging with gdb

**Status: Implemented for linux-x64** 2026-12-05 (tested with gdb 15 by `tests/gdb/run_gdb.sh`). linux-arm64 programs
carry the same information since 2026-12-06 (checked by our own reader, `check_dwarf`, on every test program; **not
tried with a debugger on a real ARM64 machine**). Windows programs: see [Debugging on Windows](#debugging-on-windows-the-pdb).

Every linux-x64 and linux-arm64 program `okayscript build` writes carries DWARF 5 debug information: the line table (`.debug_line`),
unwind tables (`.eh_frame`), and since 2026-12-05 the types and variables (`.debug_info`, `.debug_abbrev`): each
function with its parameters and local variables, numbers, `bool`, `char`, structs, classes (a pointer to the object),
enums (an enum with data is a union of its `tag` and one struct per case), arrays, `ptr<T>`, `string_view` and slices
(`{data, length}`), `List` and `string` (the structs they are). gdb then stops at a line, shows `info args` and
`info locals` and prints structs, arrays and enums:

```text
$ okayscript build --no-opt debug_info.okay -o prog
$ gdb -q ./prog
(gdb) break debug_info.okay:29
(gdb) break debug_info.okay:30
(gdb) run
Breakpoint 1, Area (p=..., scale=2) at ./debug_info.okay:29
29          long total = p.x * p.y * scale + weights[scale - 1]
(gdb) info args
p = {x = 3, y = 4}
scale = 2
(gdb) continue
Breakpoint 2, Area (p=..., scale=2) at ./debug_info.okay:30
30          print($"{label} {total} {half} {color as int}")
(gdb) info locals
weights = {1, 2, 3}
color = Green
shape = {tag = Box, Box = {w = 3, h = 4}}
label = {data = 0x4308b8 "area", length = 4}
half = 0.5
total = 26
w = <optimized out>
h = <optimized out>
(gdb) bt
#0  Area (p=..., scale=2) at ./debug_info.okay:30
#1  0x00000000004007c0 in main () at ./debug_info.okay:39
```

(`tests/run/debug_info.okay`, run with GNU gdb 15.1 on 2026-12-06; `tests/gdb/run_gdb.sh` checks these lines.) Limits:

- A value kept in a register is shown from where it is set (a DWARF location list with that one range). A `--no-opt`
  build keeps every named variable's value in its register to the end of the function, so a parameter is still
  readable after its last use (above: `scale` at the second stop); before a variable is set gdb says
  `<optimized out>` (above: `w` and `h`). A normal build gives the register to other values after the last use, and
  gdb then says `<optimized out>`. A value kept in memory has one place for the whole function, so before its first
  assignment it shows an old value.
- A normal build runs the optimizer, which folds constants and splits small structs: such variables show
  `<optimized out>` (in the example, `label` and `total`). Build with `--no-opt` to keep every variable.
- `okayscript debug` (below) does the build with `--no-opt` and starts gdb with printers that show a `List`, a `Map`,
  a `string` and a `string_view` as their items and text.

## Debugging on Windows: the PDB

**Status: Implemented; read by the Windows SDK's debugger `cdb` on CI, not yet tried in the Visual Studio or WinDbg windows** (2026-12-06). Every windows-x64 program
`okayscript build` writes gets a PDB beside it (`prog.exe`, `prog.pdb`), the file Microsoft's debuggers read; the .exe
names it (with its full path) in its debug directory. It holds the functions, the source lines, the parameters and local
variables with their places (a register over the stretch of code where the value is there, or the frame), and their
types: numbers, `bool`, `char`, structs, enums, enums with data (a union), arrays, pointers, `string_view`, `List`,
`string`. Each function's result type is in it too.

Tested here (Linux), without Windows: our own reader `check_pdb` reads the PDB of every windows-x64 test program and
checks it against the .exe and its trace table (`tests/run_tests.sh`), LLVM's `llvm-pdbutil` reads it without errors,
and LLDB (a real debugger, with its own PDB reader) loads `prog.exe` with its PDB: a breakpoint at a source line finds
its address, and at that address it shows the function, the line, the variables with their types, a struct's fields
and an enum's names (`tests/pdb/run_lldb_pdb.sh`; the enum values are checked by OkayCodegen's `test_pdb`). Running a program under WinDbg or Visual Studio has **not** been
done yet (no Windows machine here). A CI check (`okaycodegen-run.yml`, Windows job) runs the Windows SDK's console
debugger `cdb` on `debug_me.okay` with its PDB when the runner has it: it stops at a source line and must list the
variables with their values. Its first runs: cdb stopped at the source line and listed the variables with their types
and values (`bonus = 0n2`, `total = 0n47`). The programs now also carry Windows unwind tables (`.pdata`, `.xdata`), so
a debugger can walk the call stack past the current function. Limits:

- The source paths in the PDB are the full paths as they were when it was built; standard library files
  (`okay/core.okay` ...) are inside the compiler and not on disk, so a debugger has no text for them.
- A value whose place is "the address kept in a stack slot" has no CodeView record; such a variable is listed as
  optimized out. Build with `--no-opt` (or use `okayscript debug`) to keep every variable.
- The program has no checksums of its source files in the PDB (a debugger does not warn when the file changed).

## okayscript debug

**Status: Implemented** on Linux (gdb; tested by `tests/debug/run_debug.sh` with gdb 15.1 on 2026-12-06). On Windows
`--no-launch` runs on every CI run (on GitHub's runner it found Visual Studio); actually starting WinDbg or Visual Studio
has not been tried.

```text
okayscript debug [--no-launch] [--mi] [--debugger <path>] [-o <exe>] <file.okay> [args...]
```

Builds the program for this machine with `--no-opt` (every variable keeps a place a debugger can read) and opens it in
a debugger; the arguments after the file go to the program. The program is written beside the source as
`<name>-debug` (Linux) or `<name>-debug.exe` with `<name>-debug.pdb` (Windows); `-o` picks another name.

- **Linux:** starts gdb (found on `PATH`) with a small Python file of OkayScript printers, written beside the program
  as `<name>-debug.printers.py`. gdb then shows a `List` as its items, a `Map` as its keys and values, a `string` and a
  `string_view` as text. A session, as run (gdb 15.1, 2026-12-06; the commands typed after `(gdb)`):

```text
$ okayscript debug examples/okayscript_native/debug_me.okay
okayscript debug: OkayScript printers loaded (string, string_view, List, Map).
  break <file.okay>:<line>   run   next   step   continue   info args   info locals   print <name>   bt   quit
(gdb) break debug_me.okay:22
Breakpoint 1 at 0x4002a0: file ./debug_me.okay, line 22.
(gdb) run
Breakpoint 1, Score (p=..., bonus=2) at ./debug_me.okay:22
22          print($"{title} {p.name}: {total}")
(gdb) info args
p = {name = "ann", level = 4}
bonus = 2
(gdb) info locals
hits = List<int>, 2 items = {3, 5}
seen = Map<string_view, int>, 1 items = {["ann"] = 4}
title = "hero"
total = 47
(gdb) bt
#0  Score (p=..., bonus=2) at ./debug_me.okay:22
#1  0x00000000004006f8 in main () at ./debug_me.okay:28
```

- **Windows:** writes the .exe and its PDB and opens the program in the first debugger it finds: the one
  `OKAYSCRIPT_DEBUGGER` or `--debugger` names, WinDbg from the Microsoft Store (`WinDbgX.exe`), Visual Studio (found with
  `vswhere`; opened with `/DebugExe`, press F10 or F11 to start stepping), then the Windows SDK's `windbg.exe` and
  `cdb.exe`. WinDbg and cdb are started with `-y` (the PDB's folder), `-srcpath` (the source's folder) and `bu main; g`,
  so they stop at `main`. With no debugger it says how to install WinDbg (`winget install Microsoft.WinDbg`) or Visual
  Studio, and how to open the program by hand, and exits 69.
- **For editors and tools** (the Script Editor's Debugger panel): `--no-launch` builds, starts nothing and prints one
  `key value` line per fact: `exe`, `pdb` (Windows), `printers` (Linux), `debugger` (a path, or `none`) and `command`
  (the command line it would run). `--mi` starts gdb with its machine interface (`--interpreter=mi3`) for a front end.

Exit codes: as `build` for a mistake in the program (2, 64, 66, 73); 69 when no debugger was found (the program is
built); otherwise the debugger's own exit code (Windows' window debuggers are left running and the command returns 0).
`debug` builds for this machine only, like `run`. We start gdb rather than a debugger of our own over ptrace: gdb
already reads all of our DWARF (types, location lists), steps, stops at any line and follows threads and signals; a
debugger of ours that did as much would be a large project of its own.

## okayscript profile

**Status: Implemented (simple), Linux x86-64 only** 2026-12-05.

```text
okayscript profile <file.okay> [args...]
```

Compiles the program as `run` does (the same options: `--release`, `--no-opt`), runs it, and every millisecond stops
its main thread for a moment to see where it is (ptrace). When the program ends it prints, on standard error, the
functions and source lines the samples fell in, the busiest first; the exit code is the program's. Only the main thread
is sampled, and stopping it each millisecond makes the program run slower (about four times here). On other systems it says `profile works on Linux x86-64 only for now` and exits 64. Example, as run:

```text
$ okayscript profile busy.okay
149905800600
profile: 111 samples of the main thread, one every millisecond
functions (share of samples, samples, function):
   98.2%       109  busy.Slow
    1.8%         2  busy.Fast
lines:
   93.7%       104  busy.okay:6  busy.Slow
    4.5%         5  busy.okay:5  busy.Slow
    0.9%         1  busy.okay:13  busy.Fast
    0.9%         1  busy.okay:14  busy.Fast
```

## okayscript lsp (the language server)

**Status: Experimental** (tested by `tests/lsp/test_lsp.py`: 156 checks passed on 2026-12-12; not yet tried in a real editor
session).

`okayscript lsp` (with no other argument) speaks the Language Server Protocol 3.17 on standard input and output:
`Content-Length` headers and JSON-RPC 2.0. It offers:

- **Diagnostics** on open and on every change: every mistake of the run (as `okayscript check` prints them, at most
  20) with severity 1, and the [warnings](#warnings---warnings-as-errors---no-warnings) with severity 2, each with its
  code and the range of the word it points at. A "did you mean" is the second line of the message. A mistake in an
  imported file is shown there and at the `import` line. A file with a `module` line and no `main` is checked as a
  module (as `okayscript check --emit obj` does), so "nothing to run" is not reported for it. A file without a
  `module` line is a program file and gets the native checks too, unless it is an engine script: a `project.okayproj`
  in its folder or a folder above, or the client's `initializationOptions` `{"fileKind": "script"}` (`"program"` makes
  every such file a program), gives it the script language's checks instead.
- **Changes** (`textDocument/didChange`) may be incremental (a range and its new text; several in one message, applied
  in order) or the whole text.
- **Hover** (type, owner, signature, struct size, field offset, constant value; on a generic's name written with its
  type arguments, `Ring<long, 4> r`, the copy as laid out: each field's type, offset and size, and the copy's size,
  design note 123), **go to definition** (also into
  imported files and the standard library), **completion** (after `alias.`, `Enum.`, `value.`, `import`, and plain
  names), **document symbols** (the outline; the `main` made from a program file's top-level statements is not
  listed). Hover over a top-level variable says `top-level variable (local of the program's main)`. These work in a
  file that has mistakes inside function bodies (the checker goes on after them); while a file does not parse, or a
  declaration is wrong, they answer from the last version that had neither. Hover also answers for the standard
  library's functions (`math.Abs`, `text.Trim`, a `string`'s methods) and for `math.Sqrt` and `math.Floor`, which
  the compiler makes itself.
- **Find references** (`textDocument/references`, with or without the declaration) and **highlights**
  (`textDocument/documentHighlight`): the places that mean the same declaration, as rename finds them: a variable or
  parameter in its function; other names in every native `.okay` file of the document's folder and the folders under
  it that checks cleanly. Highlights are for the open document only.
- **Signature help** (`textDocument/signatureHelp`, after `(` and `,`): the function whose call the cursor is in
  (this file's, `alias.Name` of an imported module, the prelude's, a constructor, a method) and which parameter the
  cursor is at. Found from the text, so it works while the call is still being typed.
- **Workspace symbols** (`workspace/symbol`): the top-level names (and methods) of the open documents and of the
  native `.okay` files in their folders that contain the query, whatever the capitals; at most 500.
- **Quick fix** (`textDocument/codeAction`, kind `quickfix`): for a mistake with a "did you mean", an edit that
  changes the misspelt word to the suggested name.
- **Rename** (`textDocument/prepareRename`, `textDocument/rename`; 2026-12-05): a variable or parameter in its
  function; a function, method, struct, class, enum, case, field, constant or module variable in every native `.okay`
  file of the document's folder and the folders under it (open documents as the editor has them). Only places that
  mean the same declaration change (not comments, strings, or other names spelled the same). Refused, with the reason:
  standard library names, `main`, constructors and destructors, keywords and type names, a name already declared in
  the same place, a file that has a mistake, and any rename after which some file of the project would no longer check.
- **Formatting** (`textDocument/formatting`; 2026-12-05): the whole document in the layout of
  [okayscript fmt](#okayscript-fmt), as one edit (none when nothing changes).
- **Semantic tokens** (`textDocument/semanticTokens/full`; 2026-12-12): every word with what it is, so an editor
  colours them apart: `namespace` (a module's name), `type`, `struct`, `enum`, `interface`, `typeParameter`,
  `parameter`, `variable`, `property` (a field, also one a method uses without `this.`), `enumMember`, `function`,
  `method`, `keyword`, `string`, `number`; modifiers `declaration` (where it is declared), `readonly` (a constant, an
  enum case) and `defaultLibrary` (a built-in type, `print`). Found from the lexer's tokens and the last syntax tree
  that parsed (a declaration by its place, a use by its name in the function around it, then the module), so a file
  with a syntax mistake still gets its keywords, numbers and strings; comments are left to the editor's grammar.
- **Inlay hints** (`textDocument/inlayHint`; 2026-12-12): the type the checker gave each `var` and each `foreach`
  item whose type is not written, shown after the name (`var total` shows `: int`), in the range asked about, from the
  last version that checked.
- **Folding ranges** (`textDocument/foldingRange`; 2026-12-12): every `{ .. }` over several lines (its closing line
  stays visible), the import lines together, and runs of `//` comment lines.
- **Code lenses** (`textDocument/codeLens`, `codeLens/resolve`; 2026-12-12): "N references" over each function,
  struct, enum and method of the document (not `main`, constructors or destructors). The list comes from the parsed
  tree; each count is worked out only when the editor shows that lens, with the same search as Find references. A
  lens has no command to run (its title is the count).
- Not done: quick fixes other than "did you mean"; references in a file that has a mistake; parameter-name hints at
  call sites; semantic tokens worked out from the checked program (today they come from names, so a local that a
  lambda declares is a `variable` in the whole function).

Its answer to `initialize`, as run:

```text
{"jsonrpc":"2.0","id":1,"result":{"capabilities":{"positionEncoding":"utf-16","textDocumentSync":{"openClose":true,
"change":2,"save":{"includeText":false}},"hoverProvider":true,"definitionProvider":true,"completionProvider":
{"triggerCharacters":["."]},"documentSymbolProvider":true,"documentFormattingProvider":true,"renameProvider":
{"prepareProvider":true},"referencesProvider":true,"documentHighlightProvider":true,"signatureHelpProvider":
{"triggerCharacters":["(",","]},"workspaceSymbolProvider":true,"codeActionProvider":{"codeActionKinds":["quickfix"]},
"semanticTokensProvider":{"legend":{"tokenTypes":["namespace","type","struct","enum","interface","typeParameter",
"parameter","variable","property","enumMember","function","method","keyword","string","number"],"tokenModifiers":
["declaration","readonly","defaultLibrary"]},"full":true},"inlayHintProvider":true,"foldingRangeProvider":true,
"codeLensProvider":{"resolveProvider":true}},"serverInfo":{"name":"okayscript"}}}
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
  Check**, **OkayScript: Run as Script (VM)** (`okayscript script`), **OkayScript: Restart the language server**.
  They run `okayscript` as a VS Code task; a problem matcher reads `file:line:col: error CODE: message` and the
  `warning` lines.
- From the language server, besides hover, definition, completion, outline, formatting and rename: Find All
  References, the highlights of the name under the cursor, parameter hints inside a call, Go to Symbol in Workspace
  and the quick fix of a "did you mean" (added 2026-12-09); colours by meaning (semantic tokens), the types of `var`s
  as inlay hints, folding and "N references" code lenses (added 2026-12-12, version 0.3.0). Edits are sent to the
  server as ranges (incremental), not the whole text, since 0.3.0. All unverified in VS Code like the rest.
- Settings: `okayscript.path` (empty: `%LOCALAPPDATA%\OkaySpace\Tools\okayscript.exe`, else `okayscript` on PATH),
  `okayscript.target` (empty: this computer), `okayscript.languageServer` (default true: start `okayscript lsp`),
  `okayscript.fileKind` (how a file without a `module` line is checked: `auto`, the default, checks it as a native
  program unless a `project.okayproj` in its folder or a folder above makes it an engine script; `program`; `script`).
- The language client is our own code over the child process's standard input and output; no npm package.

## okayscript migrate

**Status: Implemented** 2026-12-05 (branch `claude2/okayscript-migrate-cmd`), in both `okayscript` programs (the
VM-only one CMake builds, and the native compiler's, which releases ship as `Tools\okayscript.exe`). It upgrades a project written
in the older OkayScript syntax to today's:

```text
okayscript migrate <project folder> [--apply] [--check] [--diff] [--native] [--no-loops] [--no-appends]
                   [--no-visibility] [--skip-refused] [--backup <folder>]
okayscript migrate --rules                    print the rules (old name = new name)
okayscript migrate --convert <file> [--native]   print one file after the rules (no checks, nothing written)
```

- It looks at every `.okay`, `.okayscene` and `.okayprefab` file under the folder (not in folders whose name starts
  with `.`). In `.okay` files and in the scripts that scenes hold it rewrites the old type names (`i32` to `int`,
  `str` to `string_view` ...), declarations (`long Add(..) { }` to `function Add(..) -> long { }`, `Init`/`Cleanup`
  to `constructor`/`destructor`, a script's `update(dt) { }` to `function update(dt) { }`), `std.*` modules to
  `okay.*`, `math.WrappingAdd(a, b)` to `a +% b`, okay.math's F32 names (`math.SinF32(x)` to `math.Sin(x)`) and a
  module's own copies of Clamp, Min, Max and Abs; in module files also runs of appends (one `s.Append($"..")`) and index
  loops (`foreach`, `for i in 0..n`). `--native`: every `.okay` file is a native file (also program files with no
  `module` line); without it a file with no `module` line is a script for the VM, which has no ranges.
- Step 9, visibility (design note 75): a member with no visibility word is private to its type, so older code that uses
  one outside its type is refused (OS2190; OS2192 for an interface method). In the native compiler's `okayscript`, each
  native file is checked with `--visibility-list` (every file read as it will be after the other steps) and `public` is
  written before each declaration the list names, in the project's own files (a wider word replaces `internal` or
  `private`, never the reverse; the standard library is never edited). The VM-only `okayscript` (the script runner alone, as
  CMake builds it) cannot do this step: its report says so in a `note:` line when the project has native files, and the
  compiler's OS2190 message names the declaration and the word. `--no-visibility` skips the step. VM scripts are not
  covered (the VM checks visibility when the script runs).
- Without `--apply` it only reports: one line per file to upgrade with what changes in it (`--diff`: each changed
  line). With `--apply` every file it changes is first copied to `<folder>/.okayscript-backup/<date-time>/` (same
  relative paths, and `MIGRATE.txt` listing them); then each file is written. A second run finds nothing to do.
- A file it does not understand is refused and left as it is: not UTF-8, both `\r\n` and `\n` line ends, a string,
  comment or bracket that is never closed, a result that a second run would change again, or a result the checker
  would not accept (a script: the VM's parser; a module file, in the native compiler's `okayscript`: `okayscript
  check`'s front end, with the project's other upgraded files as its imports). While a file is refused `--apply`
  writes nothing; `--skip-refused` upgrades the others. `\r\n` files keep their line ends, and a BOM stays.
- Exit codes: 0 done, 1 `--check` found files to upgrade, 3 files refused, 64 usage, 66 the folder can't be read, 73 a
  file could not be written.

The rules are the ones `scripts/okayscript_migrate_types.py` applies to the repository; the renamings are one file,
`okayscript/src/MigrateRules.inc`, which both read. The editor runs the same code: when a project with old scripts
opens it says so in the Console and offers the upgrade, and **File > Project Upgrade... > Upgrade scripts** does it.
More: [C++ to OkayScript Migration Guide](Cpp-to-OkayScript-Migration-Guide#upgrading-older-okayscript-okayscript-migrate).

## The script VM's command line

**Status: Implemented** (the engine's scripting language; a different, dynamic language from the module files this
wiki is about). The usage text:

```text
usage: okayscript [script] [limits] <file.okay|file.okbc> [args...]
       okayscript [limits] -e "code" [args...]
       okayscript --compile <file.okay> [-o <file.okbc>]
       okayscript --verify <file.okbc>
       okayscript --disasm <file.okay|file.okbc>
       okayscript migrate <project folder> [--apply] [--check] [--diff]   (okayscript migrate --help)
       okayscript --version
Runs the program's top level, then main() if it is defined.
Limits: --max-instructions N, --max-memory N[K|M|G], --max-depth N.
--debug: stop at the first statement and take debugger commands from stdin (help lists them).
Exit codes: 0 ok, 1 runtime error, 2 syntax error or unreadable bytecode, 64 usage error, 66 unreadable file;
exit(n) or `return n` at the top level ends with n.
```

- `--compile` writes checked bytecode (`.okbc`); `--verify` reads and checks one without running it; `--disasm` lists
  the instructions; `--version` printed `okayscript 0.2.0 (bytecode format 1.0)`.
- `--` before a file name that starts with `-`.
- The limits stop a runaway script with exit code 1 and a message; `--max-depth` is at most 1,000,000.

A VM script, run with `okayscript script game.okay`:

```okayscript vm
print("hi from the VM")
let x = 6 * 7
print(x)
```

```output
hi from the VM
42
```

Giving the same script to `okayscript build` reads it as a native program, and `let` is not a word of the native
language:

```okayscript error=OS2001
print("hi from the VM")
let x = 6 * 7
print(x)
```

```text
s.okay:2:1: error OS2001: unknown type `let`
    let x = 6 * 7
    ^
```

The VM-only `okayscript` that CMake builds (`okayscript_cli`) has only this command line: it accepts `script` in
front of the file too, and refuses `build`, `run`, `check` and `lsp` with "this okayscript has only the script VM"
(exit code 64).

## Sources

- Commands, options, exit codes, output names: `okayscript/native/src/Driver.cpp` (the usage text and `NativeMain`).
- Targets and system calls: `okayscript/native/src/Target.hpp`, `Target.cpp`; Windows layer `WindowsOs.cpp`.
- Import search: `okayscript/native/src/Frontend.cpp` (`FindModule`, `LoadImports`).
- Optimizer levels: `tools/okaycodegen/opt/opt.cpp` (`run`), chosen in `Driver.cpp` (`optimizeModule(m, release || fullOpt ? 2 : 1)`;
  `fullOpt` is `-O`). Unreachable functions left out: `PruneExecutable` in `okayscript/native/src/SharedRuntime.cpp`.
  The inlining budget: `InlineBudget` in `tools/okaycodegen/opt/opt.hpp`, `opt/inline.cpp`. Compile-time tests:
  `okayscript/native/tests/compile_time/`.
- Language server: `okayscript/native/src/Lsp.cpp`, tests `okayscript/native/tests/lsp/test_lsp.py`; design note section 31.
- `okayscript fmt`: `okayscript/native/src/Format.cpp`, tests `okayscript/native/tests/fmt/`; `okayscript profile`:
  `Profile.cpp`; debug information: `DebugTypes.cpp`, `tools/okaycodegen/obj/debug_info.cpp`, `x64/select.cpp`
  (`recordDebug`), tests `tests/check_dwarf.cpp`, `tests/run/debug_info.vars`, `tests/gdb/run_gdb.sh`; design note
  section "Stage 12 tools".
- VS Code: `tools/okayscript-vscode/package.json`, `extension.js`.
- VM command line: `okayscript/cli/main.cpp`; `docs/scripting/okayscript.md` ("The command line").
- `okayscript migrate`: `okayscript/src/Migrate.cpp`, the rules `okayscript/src/MigrateRules.inc`; tests
  `okayscript/tests/test_migrate.cpp`, `tests/scripts/test_okayscript_migrate_cmd.py`, `okayscript/native/tests/commands.sh`.
- Build script: `okayscript/native/build.sh`.

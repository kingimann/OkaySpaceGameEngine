# Platform Compatibility

This page says, for each machine OkayScript can compile for, what works and how sure we are: what is **run on real
hardware**, what is only **checked in our own simulator or with stand-ins** on a Linux x86-64 machine, and what is not
done. It also covers the machines the compiler itself runs on, and Android, iOS and macOS. Words used: a *target* is the
machine and operating system a program is built for (`okayscript build --target ...`); a *simulator* is our own
program that executes ARM64 instructions on an x86-64 machine; *stand-ins* are Linux versions of the Windows
functions a Windows program calls, used to run Windows code on Linux.

**Contents**

- [Summary table](#summary-table)
- [How each target is tested](#how-each-target-is-tested)
- [linux-x64](#linux-x64)
- [linux-arm64](#linux-arm64)
- [windows-x64](#windows-x64)
- [Features by target](#features-by-target)
- [Objects for C and C++ programs, and shared libraries](#objects-for-c-and-c-programs-and-shared-libraries)
- [Where the compiler itself runs](#where-the-compiler-itself-runs)
- [Android, iOS, macOS and other targets](#android-ios-macos-and-other-targets)
- [Known differences between targets](#known-differences-between-targets)
- [Sources](#sources)

## Summary table

| Target | Status | Every test program | On real hardware |
|---|---|---|---|
| `linux-x64` (Linux, x86-64) | **Implemented** | runs natively: 203 run, 45 panic, 281 refused programs pass (2026-12-04, after #1552) | yes: every test runs on a real x86-64 Linux machine |
| `linux-arm64` (Linux, AArch64) | **Experimental** | runs in our AArch64 simulator: 203 / 45 / 281 pass (2026-12-04, after #1552) | 36 programs and 11 interop programs on a GitHub ARM64 runner, every push to the compiler (`okaycodegen-run`); last checked run on `main` passed on 2026-12-04 |
| `windows-x64` (Windows 10/11, x86-64) | **Experimental** | runs with the kernel32 stand-ins: 203 / 45 / 281 pass (2026-12-04, after #1552); every real `.exe` is checked by `check_pe` | the same 36 programs and 11 interop programs on a GitHub Windows runner (`okaycodegen-run`); last checked run on `main` passed on 2026-12-04 |
| macOS, Windows on ARM, iOS | **Planned**, parked (CLAUDE.md rule 14) | none | none |
| Android | **Incomplete**: no Android target; ARM64 objects for an Android `.so` are written but never linked or run on a device | | none |
| WebAssembly | **Planned** (asked for on 2026-12-12; not started in the compiler; stages W7 to W13 of `docs/design/okayscript_web.md`). Game scripts already run in the browser inside the engine's web player (the VM compiled with Emscripten) | | |
| `wasm32` (WebAssembly in a browser) | **Experimental** (2026-12-12) | runs in headless Chromium: 642 of the 674 programs of `tests/both` and `tests/run` give the native output; 32 need files, sockets, processes or a deeper stack than a page has (`tests/wasm/expect_fail.txt`) | Chromium only (the headless one in our test container); not yet Firefox, Safari or a phone |

"Experimental" here means: the code generation and the operating-system layer for the target are written and every
test passes in the simulator or with stand-ins, and a selected set of programs runs correctly on real machines, but most
programs have never run on real hardware of that kind.

## How each target is tested

`bash okayscript/native/build.sh --test` (by hand and before pushes; it is not part of GitHub's CI) runs the whole
exit test once per target (`TARGETS="linux-x64"` for one):

- **linux-x64:** each program is built and run as a real process. Its standard output, standard error and exit code
  are compared with the expected files, and `check_exe` checks the executable (static ELF, no interpreter, no dynamic
  section, no C library, only our own code in the link map), `check_dwarf` its line table.
- **linux-arm64:** each program is built with `--target linux-arm64` and run in OkayCodegen's AArch64 simulator
  (`build/arm64_run`). The simulator passes the program's system calls to the Linux kernel of the machine it runs on
  (translating the arm64 numbers), so files, folders, clocks, pipes and processes are real; threads run interleaved by
  the simulator (1,000 different interleavings were tested for the thread programs), but the simulator does not reorder
  memory as a real ARM64 core can.
- **windows-x64:** each program is built twice. With `--windows-stand-ins` it becomes a Linux ELF holding the exact
  Windows code, in which each kernel32 function is a stand-in (written in OkayScript, `okayscript/native/src/
  kernel32_standins.okay`) that does the documented job with Linux calls and checks the Microsoft x64 calling rules
  (stack alignment, shadow space); this runs here. The real `.exe` is built too and checked by `check_pe` (PE32+,
  AMD64, console program, entry in an executable section, 8 MiB stack, only `kernel32.dll` with exactly the imports the
  map lists, no C runtime).

**Real machines:** the `okaycodegen-run` workflow (`.github/workflows/okaycodegen-run.yml`) runs on every push that
changes `okayscript/native/`, `okayscript/okay/`, `tools/okaycodegen/` or `tools/okaycc/`, and by hand. It builds the
compiler on Linux, writes programs for both targets with `okayscript/native/tests/target_programs.sh`, and runs them on a
GitHub `windows-latest` runner and a GitHub `ubuntu-24.04-arm` runner, comparing exit code, standard output and standard
error byte for byte with the exit test's own expected files. The 36 programs:

- hello, float printing (shortest form, basic, functions), exit codes from `main` and from a system call, a raw
  system call, a program of two files, long output, deep recursion, factorial;
- four panics with their stack traces (index out of bounds, overflow, three frames deep, across files);
- `os_cmdline` (Windows command-line splitting and quoting), `os_clock`, `fs_files` (files and folders), `os_process`
  (the program starts itself with awkward arguments);
- all 16 `thread_*` programs and a panic on another thread.
- On branch `local/okayscript-desktop` (not merged, **not run on a real machine yet**): `window_windows`, okay.window's
  Windows back end (a window shown, read back, sized and closed; its real-machine output is `window_windows.real.out`).

Also on the real machines: the 11 C interop programs (OkayScript objects linked into C++ programs: MinGW's g++ for
Windows, the ARM64 runner's own g++ for ARM64), and okay-cc's 509 C and C++ programs built for ARM64 (the same back
end). The run on `main` at commit 17751e006 (workflow run 47237691267, 2026-12-04) passed on both machines.

## linux-x64

**Status: Implemented.** The default target on Linux. Static ELF executables that call the kernel with the `syscall`
instruction; no C library, no dynamic loader. Everything in the language and standard library works here first; the
benchmark timings ([Performance and Benchmarks](Performance-and-Benchmarks)) are from this target. Programs carry
`.debug_line`, `.eh_frame` and `.eh_frame_hdr`, so gdb and perf can follow the stack.

## linux-arm64

**Status: Experimental.** Static AArch64 ELF executables (`EM_AARCH64`), system calls with `svc #0` and the arm64
numbers of the kernel's generic table. The standard library is the same; the compiler swaps in the arm64 number of
each call (`Target.cpp`). A few Linux calls have no arm64 form (`OPEN`: arm64 has only `openat`); a program that makes
such a raw call is refused with OS2031. The standard library itself uses `openat`.

Every test passes in the simulator; 36 programs and 11 interop programs pass on a real ARM64 runner. Not tested on real
hardware: the rest of the run programs, the 1,000-interleaving thread runs (simulator only), memory ordering of the
atomics on a weakly ordered core (checked only against the Arm Architecture Reference Manual), and shared libraries.
The optimizer gains less here than on x86-64 (no division by a constant, no addressing-mode folding, no float literal
pool yet).

## windows-x64

**Status: Experimental.** PE32+ console programs that import only `kernel32.dll`. Inside, the program uses the System V
calling convention like Linux; each kernel32 call goes through a small adapter that switches to the Microsoft x64
convention. Standard handles 0, 1, 2 are the console's; `okay.os.Args()` reads `GetCommandLineW` and splits it by
Microsoft's documented rules; text crosses into Windows as UTF-16.

What works with stand-ins and in the 36 real-Windows programs: output, exit codes, panics with stack traces, files and
folders, clocks, sleeping, the environment, running other programs with captured output, threads (`CreateThread`, SRW
locks, TLS slots), the heap (`VirtualAlloc`).

Not done or not verified on Windows (design note 20.3, 28.5, 30.7):

- Programs have no `.pdata` unwind tables yet (COFF objects do), so a Windows debugger cannot walk an OkayScript stack.
- No DWARF line table in `.exe` files (the panic trace does not need it).
- The console code page: output is written as UTF-8 bytes; a console set to another code page shows non-ASCII text
  wrongly (pipes and files get the exact bytes).
- Paths longer than 260 characters (no `\\?\` prefix), inheritable handles, file times other than the last write.
- `extern "C"` and `export "C"` in a program (not an object) are refused on windows-x64 (OS2040); only the standard
  library imports kernel32.
- No code signing (the owner's, later).

## Features by target

| Feature | linux-x64 | linux-arm64 | windows-x64 |
|---|---|---|---|
| Language (types, generics, interfaces, closures, classes, typed errors) | Implemented | simulator + 36 real programs | stand-ins + 36 real programs |
| Panics with stack traces | Implemented | simulator + real | stand-ins + real |
| Stack overflow as a panic (exit 70, message) | Implemented (main and spawned threads) | no: SIGSEGV, exit status 139 | no: Windows' stack overflow exception |
| `when` blocks (`os`, `arch`, `release`, `debug`) | Implemented | simulator (`when_build` gives its arm64 output) | stand-ins (`when_build` gives its Windows output) |
| `print`, `okay.text`, `okay.collections`, `okay.mem`, `okay.math` | Implemented (okay.math checked on 1,000,000 inputs per function) | simulator (okay.math on 100,000 inputs) | stand-ins (okay.math on 100,000 inputs) |
| `okay.os`: args, environment, clocks, sleep, exit, run programs, CPU count, current folder | Implemented | simulator + real | stand-ins + real |
| `okay.fs`: whole files, `File`, Stat, folders, rename, remove, listing | Implemented | simulator + real | stand-ins + real |
| Threads, `okay.sync`, `threadlocal` | Implemented (16,000 runs, 0 failures) | simulator (16,000 runs, 1,000 interleavings) + real | stand-ins (16,000 runs) + real |
| Raw system calls `sys.SyscallN` | any number | only calls in the table (OS2031 otherwise) | only calls the Windows layer does (OS2031 otherwise) |
| `extern "C"` / `export "C"` in an executable | export: yes; extern: no in the program's own files (OS2040); a program that imports okay.dylib is hosted (dynamically linked to glibc, 2026-12-12) | no (OS2040) | no (OS2040) |
| `okay.dylib`, `okay.crypto` in a program | yes (hosted: needs glibc and, for okay.crypto, libsodium and libcrypto installed) | no (OS2040) | yes (unverified on real Windows) |
| `okay.tls`, `okay.https` (client and server) | yes (hosted; libssl 1.1 or 3 installed) | no (OS2040) | client and server on SChannel (TLS 1.3/1.2; the server from a PFX file): built and PE-checked; a test on a real Windows runner is in okaycodegen-run, not run yet |
| Unix domain sockets (`net.ConnectUnix`, `ListenUnix`) | yes, with abstract names | written, not run (the simulator runs threads in turns) | written (Windows 10 1803+, paths only), not run |
| `--emit obj` objects | Implemented (ELF) | Experimental (ELF, AAPCS64 edges, `.eh_frame`; linked with g++ on a real ARM64 runner) | Experimental (COFF, `.pdata`/`.xdata`; linked with MinGW and run on a real Windows runner) |
| Shared libraries from objects | tested (`g++ -shared`, 11 programs) | not linked or run | DLLs not tested |
| Unwind tables in programs (gdb, perf) | yes | yes | no |
| `--asm` listing | yes | no | no |
| `okayscript run` | on a Linux x86-64 machine | no (build, then copy) | on Windows (`okayscript.exe`, unverified) |

The source code is the same for every target: there is no text preprocessor and no `#ifdef`. The standard library's
operating-system layer (`okay.os.layer`) has one file per OS (`okay/os/linux.okay`, `okay/os/windows.okay`), and the
target picks the file. Your own program chooses code per target with a `when` block (**Implemented** since 2026-12-03,
design note section 48): `when os == windows { .. } else { .. }`, also `arch == arm64`, `release` and `debug`. Only the
kept branch is checked and compiled, so the other branch may call what exists only on another target. Full rules:
[when](Functions-and-Control-Flow#when-choices-made-while-compiling).

The same program, checked for each target:

```okayscript check target=linux-arm64
module portable
import okay.os

function main() {
    List<string> a = os.Args()
    print(a.Length() > 0)
    print(os.CpuCount() > 0)
}
```

```okayscript check target=windows-x64
module portable
import okay.os

function main() {
    List<string> a = os.Args()
    print(a.Length() > 0)
    print(os.CpuCount() > 0)
}
```

And run on this (linux-x64) machine:

```okayscript run
import okay.os

List<string> a = os.Args()
print(a.Length() > 0)
print(os.CpuCount() > 0)
```

```output
true
true
```

A raw Linux call that Windows has no equivalent for is refused for windows-x64 but compiles for linux-x64:

```okayscript error=OS2031 target=windows-x64
module rawopen
import okay.arch.linux_x64 as sys

function main() {
    unsafe {
        sys.Syscall3(sys.OPEN, 0, 0, 0)
    }
}
```

```okayscript check
module rawopen
import okay.arch.linux_x64 as sys

function main() {
    unsafe {
        sys.Syscall3(sys.OPEN, 0, 0, 0)
    }
}
```

## Objects for C and C++ programs, and shared libraries

`okayscript build --emit obj` writes an object a C or C++ program links (see [Native Library
Interoperability](Native-Library-Interoperability)):

| Target | Object | Tested |
|---|---|---|
| linux-x64 | ELF, System V AMD64, `.eh_frame`, `.note.GNU-stack` | 11 interop programs linked with g++ and run here; the same 11 as a shared library (`lib<NAME>.so`) |
| linux-arm64 | ELF AArch64, AAPCS64 at the edge, `.eh_frame` | 11 programs linked by g++ and run on a real ARM64 runner; C++ exceptions pass through OkayScript frames |
| windows-x64 | COFF, Microsoft x64 at the edge, `.pdata`/`.xdata` | 10 programs with stand-ins here; 11 linked by MinGW's g++ and run on a real Windows runner |

Objects are position-independent, so they can go into a shared library. Inside a C or C++ program a panic prints only
the failed check's position (an object has no trace table) and ends the process with exit code 70.

## Where the compiler itself runs

| Machine | Status |
|---|---|
| Linux x86-64 | **Implemented**: built with `bash okayscript/native/build.sh` (g++), where all testing happens |
| Windows x64 (`okayscript.exe`) | **Experimental**: cross-compiled with MinGW (`build.sh --windows`), one static file; releases ship it as `Tools\okayscript.exe` with `Tools\okay\` (test builds also with the VS Code extension); GitHub's okaycodegen-run job runs `build` and `run` with it on a real Windows machine (`examples/okayscript_native`), nothing more is checked on Windows. Its default target is windows-x64; `run` writes the program to `%TEMP%` |
| Linux ARM64 | the C++ code is portable, but nobody has built it there; its default target would still be linux-x64 (`HostTarget()` knows only Windows and "not Windows"), so pass `--target linux-arm64`, and `run` would not work |
| macOS | not built (parked) |

## Android, iOS, macOS and other targets

- **Android: Incomplete.** There is no `--target android`. What exists: linux-arm64 objects use the AAPCS64 convention
  Android uses, never touch the x18 register (as Android requires), and are position-independent, so they can in
  principle go into an Android `.so` built with the NDK. No AArch64 shared library has been linked, and nothing has
  run on an Android device. The engine's Android support (`platform/android/`) does not use OkayScript's native
  compiler.
- **iOS and macOS: Planned, parked** (CLAUDE.md rule 14; design note 6.4). They need Mach-O object and executable
  writers and calls through `libSystem` (macOS system calls are not a stable interface). Neither exists. The engine's
  iOS app (`platform/ios/`) does not use the native compiler.
- **Windows on ARM: Planned, parked** (needs ARM64 COFF and the ARM64 Windows convention).
- **Freestanding** (no OS: kernels, boot code): **Experimental** (2026-12-10, design note 123): `--freestanding
  --entry NAME` for linux-x64 and linux-arm64 machine code (ELF executables and objects), no system call in the
  output, calls that need the OS refused (OS2241); run in our AArch64 simulator and from a C++ program, not yet on real
  hardware ([Compiler Commands and Options](Compiler-Commands-and-Options#no-operating-system---freestanding)).
- **WebAssembly:** Planned (owner, 2026-12-12): a wasm back end in OkayCodegen, the browser OS layer, JavaScript interop and DOM bindings, in the order of `docs/design/okayscript_web.md`. Until then a web front end is TypeScript, HTML and CSS, and the back end is OkayScript.
- **WebAssembly (`wasm32`): Experimental** (2026-12-12, `docs/design/okayscript_wasm.md`). `okayscript build
  --target wasm32 prog.okay` writes `prog.wasm` and `prog.js`, the loader a page imports (`runOkayScript`,
  `loadOkayScript`). The standard library's system calls are answered by the loader: output, exit and panics, memory,
  clocks, arguments and environment work; files, processes, sockets and threads do not (an IoError, ENOSYS). The
  program's `export "C"` functions can be called from JavaScript and its `extern "C"` functions are JavaScript functions
  the page gives: numbers, bool, char, pointers and text (`string_view`) cross (OS2264 refuses the rest). SIMD vectors use wasm
  SIMD128. Threads run in Web Workers on shared memory (the page must be cross-origin isolated). Not yet: a stack
  trace of OkayScript frames on a panic, arrays and structs across the JavaScript
  boundary, the DOM.
  `when os == web` and `when arch == wasm32` select code for it.
- **Engine game scripts compiled natively** (`GameScripts.dll`): **Planned**, stage 15. Games use the script VM today.

## Known differences between targets

Programs give the same output on every target; the test suite compares them byte for byte. The differences that
remain:

- `print` of floats, integer wrapping, overflow panics and every run-time check are the same on all three.
- A raw system call (`sys.SyscallN`) is only portable for the calls in `OsCalls()` (`Target.cpp`); others are OS2031.
- Thread stacks: on Linux a thread gets 1 MiB with a 1 MiB guard below it; running off it is a panic with a message
  (exit code 70) on linux-x64, and ends with SIGSEGV (exit status 139) and no message on linux-arm64. On Windows the
  stack and guard page are Windows' own (a stack overflow ends the program there, no message).
- Exit status: `main`'s `int` goes to `exit_group` on Linux, which keeps the low 8 bits, and to `ExitProcess` on
  Windows, which takes the whole 32-bit value (from the Windows documentation; not tested with values above 255).
- Line ends: OkayScript writes `\n` everywhere (no CR LF on Windows).

## Sources

- Targets and the system call table: `okayscript/native/src/Target.hpp`, `Target.cpp`; Windows layer `WindowsOs.cpp`,
  stand-ins `kernel32_standins.okay`; OS layer files `okayscript/okay/os/linux.okay`, `okayscript/okay/os/windows.okay`.
- Test scripts: `okayscript/native/tests/run_tests.sh`, `target_programs.sh`, `run_interop.sh`, `interop_windows.sh`,
  `arm64_run.cpp`, `check_exe.cpp`, `check_pe.cpp`.
- Real-machine runs: `.github/workflows/okaycodegen-run.yml`; run 47237691267 (commit 17751e006, 2026-12-04).
- Design note `docs/scripting/okayscript_systems_design.md`: sections 6.4 (targets), 17 and 18 (first Windows and ARM64
  work), 20 (targets), 28 (okay.os and okay.fs), 30 (threads), 33 (Windows objects), 37 (ARM64 objects), 42 (shared
  libraries), 44 (unwind tables).
- Local results: `bash okayscript/native/build.sh --test`, run 2026-12-04.

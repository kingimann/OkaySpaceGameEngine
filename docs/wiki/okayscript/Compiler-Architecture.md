# Compiler Architecture

This page explains how `okayscript build` turns a module file into an executable: the lexer, the module parser, the
checker, the lowering into OkayCodegen's IR, the optimizer passes, x86-64 and AArch64 instruction selection, the ELF,
PE and COFF writers, debug information and stack traces, and the language server that shares the same front end. It
also explains the second path of the same `okayscript` command, the script VM. Every stage names the file it lives
in, so a reader can go from a symptom to the code. Words a reader may not know are explained where they first appear.

**Contents**

- [The pipeline in one picture](#the-pipeline-in-one-picture)
- [Where the code lives](#where-the-code-lives)
- [1. Reading the files: the front end](#1-reading-the-files-the-front-end)
- [2. The lexer](#2-the-lexer)
- [3. The module parser](#3-the-module-parser)
- [4. The checker](#4-the-checker)
- [5. Lowering to OkayCodegen IR](#5-lowering-to-okaycodegen-ir)
- [6. The optimizer](#6-the-optimizer)
- [7. Instruction selection and register allocation](#7-instruction-selection-and-register-allocation)
- [8. Output files: ELF, PE, COFF](#8-output-files-elf-pe-coff)
- [9. The runtime: no C library](#9-the-runtime-no-c-library)
- [10. Panics, stack traces and debug information](#10-panics-stack-traces-and-debug-information)
- [11. The language server](#11-the-language-server)
- [The script VM path](#the-script-vm-path)
- [Self-hosting: the compiler in OkayScript](#self-hosting-the-compiler-in-okayscript)
- [How the compiler is tested](#how-the-compiler-is-tested)
- [Known structural debts](#known-structural-debts)
- [Sources](#sources)

## The pipeline in one picture

```text
 program.okay ─┐
 imports ──────┼─> Frontend ─> lexer ─> module parser ─> syntax tree ─> checker ─> checked Program
okay (built in)┘   (Frontend.cpp) (okayscript/src/   (ModuleParser.cpp)          (Check.cpp: names, types,
                                    Lexer.cpp)                                    generics, moves, borrows,
                                                                                  races, errors)
                                                                                        │
                       lowering (Lower.cpp): checks, destructor calls, error flags, vtables, trace sites
                                                                                        v
                OkayCodegen IR (tools/okaycodegen/ir) ─> optimizer (opt/) ─> selection + registers
                                                                              x64/select.cpp | arm64/select.cpp
                                                                                        │
                    executable / object writers: ELF (obj/elf.cpp), PE (obj/pe.cpp, x64/windows_pe.cpp),
                    COFF (obj/coff.cpp, x64/windows_coff.cpp), unwind tables (obj/eh_frame.cpp)
                                                                                        v
                                     linux-x64 ELF | linux-arm64 ELF | windows-x64 .exe | .o object
```

There is no assembler and no outside linker in this path: OkayCodegen encodes machine instructions itself and writes
the finished file. Nothing from a C library, GCC, LLVM or the engine is in the output.

**Status:** the whole pipeline is **Implemented** for linux-x64 and **Experimental** for linux-arm64 and windows-x64
(see [Platform Compatibility](Platform-Compatibility)). The native compiler is built outside CMake, CI and releases
(CLAUDE.md rule 24a) by `okayscript/native/build.sh`.

## Where the code lives

| Part | Files | Lines (2026-12-04) |
|---|---|---|
| Command line | `okayscript/native/src/Driver.cpp` | 433 |
| Front end (reading files and imports) | `okayscript/native/src/Frontend.{hpp,cpp}` | 222 |
| Lexer | `okayscript/src/Lexer.cpp` (shared with the VM) plus the module fixes in `ModuleParser.cpp` (`LexModule`) | |
| Parser | `okayscript/native/src/ModuleParser.{hpp,cpp}`, tree in `ModuleAst.hpp` | 1,824 + 319 |
| Checker | `okayscript/native/src/Check.{hpp,cpp}` | 5,438 + 332 |
| Lowering | `okayscript/native/src/Lower.{hpp,cpp}` | 4,066 + 59 |
| Targets and the system call table | `okayscript/native/src/Target.{hpp,cpp}` | |
| Windows operating system layer (in IR) | `okayscript/native/src/WindowsOs.{hpp,cpp}` | |
| Windows stand-ins for tests (OkayScript) | `okayscript/native/src/kernel32_standins.okay` | 811 |
| Errors (`CompileError`) | `okayscript/native/src/Diag.hpp` | |
| Language server | `okayscript/native/src/Lsp.{hpp,cpp}` | 1,480 |
| The shared back end, OkayCodegen | `tools/okaycodegen/` (`ir/`, `opt/`, `x64/`, `arm64/`, `obj/`, `link/`) | |
| Standard library (built into the compiler) | `okayscript/okay/*.okay`, `okayscript/okay/os/*.okay` | 5,904 |

OkayCodegen is the back end of both our compilers: okay-cc (our C and C++ compiler, `tools/okaycc/`) uses the same IR,
optimizer and writers. A change to OkayCodegen therefore changes both, and both test suites must pass.

## 1. Reading the files: the front end

`CheckSource` (`Frontend.cpp`) is the one entry used by `build`, `check`, `run` and the language server, so all of them
check exactly the same thing:

1. File 0 is the program; file 1 is always the prelude `okay.core` (imported into every module).
2. Each `import a.b` is found as `a/b.okay`: beside the importing file, then beside the program, then (for `okay.*`)
   in the standard library text built into the compiler (`StdFiles.hpp`, generated by `build.sh` from
   `okayscript/okay/`). `okay.os.layer` picks `okay/os/linux.okay` or `okay/os/windows.okay` by target.
3. Every file is lexed and parsed once; import cycles (OS2028), missing modules (OS2027) and a `module` line that does
   not match the import name (OS2029) are refused here.
4. All trees go to the checker together.

The language server passes the editor's unsaved text through the same function (`ReadSource`).

## 2. The lexer

**One lexer for everything** (since 2026-12-05, #1576). The lexer cuts the text into tokens: names, numbers, strings,
operators. There is one, `okayscript/src/Lexer.cpp`, and three readers use it: the native compiler's module files, the
script VM, and the engine's typed front end (`engine/src/Script/`, the base of the engine's C# interpreter), which reads
with it in its own dialect (`LexOptions::engine` and `LexOptions::csharp`: its extra words, verbatim strings, how it
reports a mistake). The engine's second lexer (`engine/src/Script/Lexer.cpp`, 388 lines) was deleted. Before the switch
a test fed the old and the new lexer 3.3 million texts in both engine dialects and found no difference in tokens,
messages or positions, and the VM dialect was checked unchanged on 1.1 million texts, so no script reads differently.
This is step 1 of the plan for one OkayScript front end; the next steps (one parser, one checker, one run-time) are
**Planned** ([Scripts and Programs](Scripts-and-Programs#one-language-later), `docs/status/duplicates_script_render.md`).

The module files use that lexer unchanged. `LexModule` in
`ModuleParser.cpp` then fixes what the module language reads differently: `..` ranges, hexadecimal, binary and
exponent number literals (`1e5`), character literals and escapes (`'\u{1F600}'`). Lexer mistakes are `OS1001`.
Nesting deeper than 512 levels of brackets, blocks or operators is refused (`OS1002`), so deep input cannot overflow
the compiler's own stack (found by the fuzzer, `okayscript/native/tests/fuzz/`).

## 3. The module parser

`ModuleParser.cpp` is a hand-written recursive-descent parser (each grammar rule is a function that calls the rules
inside it). It reads the module grammar (summary in [Language Reference](Language-Reference)) into the tree of
`ModuleAst.hpp`. Some facts that shape the language:

- The file given to build/run/check may be a **program file** (no `module` line, design note 65): the parser reads
  its top level as declarations (a line starting with a declaration word) and statements (anything else, read by the
  ordinary statement rule), and makes a `FuncDecl` named `main` (`generated`) whose body is the statements in written
  order; its result is `int` when a top-level `return` has a value. Imported files and `okay.core` are parsed as
  module files (`module name` first, `OS1003` otherwise; a statement at the top is `OS2111`), so a made `main` only
  ever comes from the program file. The checker treats the made `main` as any `main`, with three differences: it may
  end without `return` (exit code 0), it takes the error type of the first error that leaves it, and a function that
  names one of its variables gets `OS2112`. The lowering does not know it was made: it is the symbol `main`, so the
  machine code equals that of the same statements inside `function main()`.
- Before parsing, the parser collects every `struct`, `class`, `enum` and `interface` name, so `Name {` can be read as
  a struct literal and `Name<` as the start of a type. `List`, `Map`, `Box`, `string`, `Optional` are known names.
- Statements end at a newline or `;`. An expression continues over a line break inside brackets, or when the next line
  starts with a binary operator (other than `*`).
- Words of later stages are refused with OS2011 and the stage that brings them (`ptr<void>`). `async`/`await` and
  `event`/`emit` are in (design note 73): an async function is lowered to a resume function over a heap block, and
  `emit` is written out by the checker as a loop over okay.core's `Event<F>`. `dynamic` is a type name; when a module uses it, the front end adds `okay.dynamic` to the prelude, and the
  checker turns its conversions, `as`, indexing, operators and `foreach` into calls of that module (design note 62).
- **`when` blocks are decided here** (design note 48). The front end gives the parser the build constants (`os` and
  `arch` from `--target`, `release` from `--release`); every branch is parsed, only the kept branch's items or
  statements go into the tree, so the checker and the lowering never see a `when`. An unknown constant or value is
  OS2099.
- `do`, `when` and `extend` are not reserved words: the parser reads them as keywords only where a statement or an
  item starts (so the standard library may keep variables with those names).
- The parser stops at the first mistake (`CompileError` in `Diag.hpp`).

## 4. The checker

`Check.cpp` turns the trees into a checked `Program` (`Check.hpp`): every function, struct, enum, interface, global
and constant, with types filled in. It stops at the first mistake (one diagnostic per run; the language server shows
that one). What it decides:

- **Names and types**: name resolution across modules (`alias.Name`, `public`), literal typing (a number literal takes
  the type the place needs and must fit, OS2003), widening within one signedness, `as` conversions (OS2016),
  operators (OS2012), struct layout (fields in order at natural alignment: C's layout).
- **Generics**: each use of a generic function, struct or enum with a new list of type arguments makes one *instance*
  (its own copy of the declaration, checked like any function). This is *monomorphization*: one compiled copy per
  type, as C++ templates. Constraints `T: Shape` are checked against the interface (OS2062); a generic struct's method
  is checked only when something calls it. A generic interface (`Source<T>`) is instanced the same way: each list of
  type arguments is an interface of its own.
- **Interfaces** (design note 47): each struct that implements an interface gets a vtable [cleanup, size, struct id,
  methods]. An interface with a base puts the base's methods first, so a `Solid` value is a `Shape` value as it is. A
  default body is copied into each struct that takes it and checked as that struct's method, seeing only the
  interface's methods (OS2063). `extend` blocks add methods (and interfaces) to a struct of any module; they are
  checked in the module that writes them.
- **Definite assignment**: a variable read before it is set on some path is refused (OS2007); a function that can end
  without `return` is refused.
- **Ownership** (design note 3): moves of values that need cleanup, use after move (OS2059), `own`/`ref` parameters,
  read-only parameters (OS2006), lending one thing twice in one call (OS2049), lambdas that borrow and must not
  outlive what they borrow (OS2064), where drop flags are needed (a move on some paths only).
- **Classes**: counted references, `weak` fields, constructor/field checks (OS2054), `shareable class` rules (OS2097, OS2098).
- **Typed errors**: `throws`, `try`, `catch`, no ignored error (OS2089 to OS2095). The error comes back in the second
  result register (0: none) when it is up to 8 bytes and owns nothing; otherwise the caller passes the address of an
  error slot as a hidden argument and the register only says "failed" (design note 52). Interface methods and function
  values carry their error type in their type (sections 49, 50); a `main` that throws gets okay.core's `MainError`,
  which prints the error and ends with exit code 1 (section 51).
- **Threads**: what may go to another thread (Transferable, OS2082), what may be shared (Shareable, OS2083), and the
  race walk (OS2084): every function reachable from a `spawn` is followed and each module variable it uses without a
  lock or atomic is reported.
- **`unsafe`**: what needs it (OS2009).
- **Targets**: what a target cannot do (a system call with no equivalent, OS2031; `extern "C"` outside objects, OS2040).

The Program also records what the lowering must add: whether the program uses threads, class objects, process
arguments, the vtables needed (one per struct and interface pair), and the prelude functions the compiler calls itself.

## 5. Lowering to OkayCodegen IR

`Lower.cpp` writes the checked Program straight into OkayCodegen's IR (`tools/okaycodegen/ir/ir.hpp`): a
*three-address code*, one simple operation per line (`add v2, v0, v1`) on unlimited *virtual registers* `v0, v1, ...`,
grouped into basic blocks (straight runs that end in a jump, branch or return). Every instruction carries its source
file, line and column. There is no separate OkayScript IR (design note 6.2).

How values are kept (`Lower.hpp`):

- Integers, `bool` and pointers are one 64-bit virtual register, kept sign-extended (signed types) or zero-extended
  (unsigned) from their width; after `+ - * <<` the result is cut back to the width.
- Structs and `string_view` live in memory (an IR *local*, a stack slot) and are handled by address. A struct argument is the
  address of a copy the caller made (or of the caller's value when it is only lent); a struct result is written
  through a hidden first argument. `string_view` is 16 bytes: the address of the bytes, then the length.
- A local whose address is taken (`&x`) lives in memory.

What lowering adds that the source does not show:

| Added | When |
|---|---|
| Overflow checks on `+ - *` and unary `-` (branch to a call of `okay.core.PanicSite`) | debug builds only (`LowerOptions::overflowChecks`) |
| Bounds checks, division by zero, `MIN / -1`, shift width, `double as long` range | always |
| destructor calls at scope end, overwrite, `break`, `return`; drop flags for moves on some paths | always |
| The second result register for `throws` functions, and the branches after each `try` | when a function throws |
| Reference count increments and decrements for `class` values (atomic for `shareable class`) | when classes are used |
| vtables for interface values; closure environments | when used |
| Panic *sites*: a record of file, line and column for each check | always (the trace reads them) |
| `switch`: tests in order (4 values or fewer), a jump table (dense values), else a binary search | always |
| What a system call becomes on the target (`syscall`, `svc #0`, or a call into `WindowsOs.cpp`) | per target |

`--ir` prints the IR after the optimizer ([Compiler Commands and Options](Compiler-Commands-and-Options#looking-inside---ir---asm---map)).

## 6. The optimizer

`tools/okaycodegen/opt/` (entry `opt::run(module, level)` in `opt.cpp`). The IR is not in SSA form (a register may be
set more than once); the passes use dataflow facts instead. The driver picks the level: **level 1** for a normal
build, **level 2** for `--release`, **none** for `--no-opt`.

| Pass (file) | What it does | Level |
|---|---|---|
| `promote.cpp` | scalar replacement: a stack slot used only through fixed field offsets gets one register per field | 1 |
| `cfg.cpp` | the control-flow graph and dominators; removes empty blocks and jumps to jumps; folds a `switch` on a known value; jump threading; a jump to a block that only returns becomes that return (so `return if (c) a else b` is the same code as a `return` on each side, and is inlined the same way); **loop rotation** (the loop test copied to the bottom); **cold blocks** (panic paths) moved after the hot code | 1 |
| `scalar.cpp` | constant folding, constant and copy propagation that follows only the branches that can be taken (Wegman and Zadeck's idea), algebra, copy coalescing; a narrowing `as` of a value that is already that narrow (`p[i] as unsigned int` after a byte load) is a plain copy | 1 |
| `cse.cpp` | redundancy elimination over the dominator tree: repeated computations and loads, a compare a branch already decided (a bounds check after a loop test of the same index disappears), store-to-load forwarding, value ranges (drops `table[k & 63]`'s bounds check) | 1 |
| `dce.cpp` | dead code removal from liveness | 1 |
| `inline.cpp` | inlining of small functions and leaves called in loops (an inlined call has no frame in a panic trace) | 2 |
| `licm.cpp` | loop-invariant code motion (loads too, when the loop writes no memory); copies of read-only values into innermost loops so they stay in registers; constants too wide for a 32-bit immediate put in a register in front of innermost loops | 2 |
| `select.cpp` | if-conversion: a small `if`, `if`/`else` or two returning sides of integer work becomes `select` (CMOVcc on x86-64, CSEL on AArch64), after Allen, Kennedy, Porterfield and Warren (1983) | 2 |
| `version.cpp` | loop versioning: a loop counting up by 1 gets a copy without bounds checks, picked by one test in front of the loop that proves every check would pass (after ABCD, Bodik, Gupta and Sarkar 2000) | 2 |

Level 1 runs `promote`, then up to 8 rounds of block clean-up, propagation, redundancy elimination and dead code
until nothing changes, then loop rotation and cold-block placement. Level 2 adds two rounds of inlining with the
scalar passes after each, then rotation and loop-invariant motion. A function with an IR operation a pass does not
know is left alone ("never fold what is not understood"). The front end sets `Function::plainLoads` (OkayScript has
no `volatile`; another thread's writes are seen only through okay.sync's calls), which lets `cse.cpp` merge and move
loads; okay-cc does not set it.

Every pass is tested by `tools/okaycodegen/tests/test_opt` (directed tests plus random programs run through the IR
interpreter before and after optimization), and every OkayScript test program must print the same with and without
`--no-opt`.

## 7. Instruction selection and register allocation

- **Register allocation** (`ir/ir.cpp`): linear scan over live ranges with spill weights (uses count 8 to the power of
  the loop depth), register hints so a copy takes its source's register, and no save/restore of a value that is dead
  after a call.
- **x86-64** (`x64/select.cpp`, `x64/encode.cpp`): each IR operation becomes x86-64 instructions, encoded by our own
  encoder (REX, ModRM, SIB, SSE). Addressing modes `[base + index*scale + disp]` are folded in (`p[i + 2]` reads
  `[p + i + 2]`, with no add); division by a
  constant becomes a multiply by a "magic" number and a shift; floats live in xmm registers; float constants sit in a
  pool after each function, read RIP-relative; dense `switch`es become a `jmp` through a table of 32-bit offsets.
  Calling conventions: System V AMD64 (`x64/abi_sysv.cpp`) and Microsoft x64 (`x64/abi_win64.cpp`).
- **AArch64** (`arm64/select.cpp`, `arm64/encode.cpp`): the same IR to A64 instructions, AAPCS64 calling convention
  (`arm64/abi_aapcs64.cpp`), `svc #0` system calls. It has fewer tricks than x86-64 (no division by a constant, no
  addressing-mode folding, no float literal pool yet), so ARM64 code gains less from the optimizer.
- **Windows: System V inside, kernel32 at the edge.** A windows-x64 program's own functions use the System V
  convention (the same code as Linux, plus a page-by-page stack touch for frames of 4 KiB or more). Only calls into
  Windows cross conventions: each imported kernel32 function gets one small adapter `__okay_win_<Name>` that moves the
  arguments into the Microsoft x64 registers and shadow space. `export "C"` functions in a Windows object get a
  Microsoft x64 entry the same way.
- `--asm` prints the selected x86-64 code as a listing (`x64/listing.cpp`), from the encoder's own choices.

## 8. Output files: ELF, PE, COFF

| Output | Writer | Notes |
|---|---|---|
| linux-x64 executable | `x64/linux_elf.cpp`, `obj/elf.cpp` | static ELF, one loaded segment, no interpreter, no dynamic section; `.debug_line`, `.eh_frame` and `.eh_frame_hdr` |
| linux-arm64 executable | `arm64/linux_elf.cpp`, `obj/elf.cpp` | the same for `EM_AARCH64` |
| windows-x64 executable | `x64/windows_pe.cpp`, `obj/pe.cpp` | PE32+, console subsystem, imports only `kernel32.dll`, 8 MiB stack; no unwind tables yet in programs |
| ELF object (`--emit obj`) | `obj/elf.cpp` | only `export "C"` symbols are global; `.note.GNU-stack`; `.eh_frame`; position-independent, so it can go into a shared library |
| COFF object (`--emit obj --target windows-x64`) | `obj/coff.cpp`, `x64/windows_coff.cpp` | Microsoft x64 entries for `export "C"`, `.pdata`/`.xdata` unwind tables, kernel32 through `__imp_` pointers |
| AArch64 ELF object | `obj/elf.cpp`, `arm64/c_edge.cpp` | AAPCS64 edge stubs for C functions whose result goes through x8 or is a float aggregate |

`obj/image.cpp` holds what all writers share: the final layout of code and data, the trace table, and the filling of
jump tables once every block has its address. `link/link.cpp` is okay-ld, our static ELF linker (used by okay-cc and by
the ARM64 interop tests).

## 9. The runtime: no C library

A program links only OkayScript's own runtime, written in OkayScript in `okayscript/okay/` and compiled with every
program:

- `_start` (made by OkayCodegen) sets up the stack and calls `main` (written, or made from a program file's top-level
  statements); `main`'s result is the exit code.
- `okay.core`: `print`, number and float printing (the shortest text that reads back as the same float), text
  helpers, the panic routine.
- `okay.mem`: the heap allocator over `mmap` (`VirtualAlloc` on Windows), `Box`, the live block counters.
- `okay.os.layer`: one interface to the operating system, one file per OS (`okay/os/linux.okay`: system calls;
  `okay/os/windows.okay`: kernel32 functions declared `extern "C"`).
- `okay.thread` and `okay.sync`: threads on `clone`/futex (Linux) and `CreateThread`/SRW locks (Windows).

The standard library talks to the OS through `okay.arch.linux_x64` (`SyscallN` with Linux x86-64 numbers). On
linux-arm64 the compiler swaps in the arm64 number; on windows-x64 it calls the matching function of `WindowsOs.cpp`
(written directly in IR), which uses kernel32. The table of calls and their numbers is `OsCalls()` in `Target.cpp`.

## 10. Panics, stack traces and debug information

A failed run-time check calls `okay.core.PanicSite` with the address of its site record. The panic routine walks the
frame-pointer chain (every function keeps `rbp`/`x29`), looks each return address up in the **trace table** the writer
put into the executable (`__okay_trace`: functions, address ranges and source rows), prints one `at function
(file:line:col)` line per frame, and ends the process with exit code 70. A second thread that panics waits while the
first one prints. Objects linked into C or C++ programs have no trace table and print only the failed check's
position.

In a normal build every call keeps its frame. With `--release`, an inlined function has no frame of its own: the trace
shows the caller's name with the inlined code's position. The same program, built both ways:

```okayscript panic
function Pick(long[4] xs, long i) -> long {
    return xs[i]
}

long[4] xs = [1, 2, 3, 4]
print(Pick(xs, 2))
print(Pick(xs, 9))
```

```output
3
```

```text
panic: index out of bounds (index 9, length 4)
  at program.Pick (main.okay:2:14)
  at main (main.okay:7:7)
```

With `--release` (as run): `panic: index out of bounds (index 9, length 4)` then only `  function main (tr.okay:4:14) -> at`.

Debug information: Linux programs carry DWARF `.debug_line` (address to line), checked against the trace table by
`tests/check_dwarf.cpp`, and `.eh_frame` with `.eh_frame_hdr`, so gdb and perf can walk the stack through OkayScript
frames. Since 2026-12-05 (stage 12) linux-x64 programs also carry `.debug_info` and `.debug_abbrev` (DWARF 5): one
compile unit with the program's types (numbers, `bool`, `char`, structs, classes as pointers to their objects, plain
enums, enums with data as a union of the tag and one struct per case, arrays, `ptr<T>`, `string_view` and slices as
`{data, length}`, `List` and `string` as the structs they are) and one subprogram per function with its parameters and
local variables and where each lives (`DebugTypes.cpp` makes the types; OkayCodegen's x86-64 selector records the
places, `obj/debug_info.cpp` writes the sections). A value in a register is described by a location list
(`.debug_loclists`) with one range, its live interval from the register allocator, so after its last use gdb shows
`<optimized out>` rather than whatever the register holds next; a value in memory has one place for the whole function,
so read before it is set it shows an old value; one the optimizer folded away shows `<optimized out>`. gdb
shows `info args`, `info locals` and `print` of structs, arrays and enums (tested by `tests/gdb/run_gdb.sh`).
linux-arm64 programs carry the same DWARF since 2026-12-06 (one shared `recordDebugFunction`, with AArch64's register
numbers). Windows programs get a PDB beside the .exe (OkayCodegen `obj/pdb.cpp`: the MSF container, the type, debug,
module, global and public symbol streams, CodeView `S_GPROC32`, `S_LOCAL` with `S_DEFRANGE_*` places, C13 line tables),
named by the .exe's RSDS record; they have no `.pdata` yet (objects do).

## 11. The language server

`okayscript lsp` (`Lsp.cpp`) is the front end of sections 1 to 4 behind the Language Server Protocol: it runs
`CheckSource` on each change and answers hover, definition, completion and symbols from the checker's annotations of
the last version that checked cleanly. JSON is read and written with the language library's own JSON code
(`okayscript/include/okayscript/CoreBuiltins.hpp`). Script files (no `module` line) get the VM language's checks
(`ValidateSource`) and completion (`okayscript/src/Complete.cpp`). Details and limits:
[Compiler Commands and Options](Compiler-Commands-and-Options#okayscript-lsp-the-language-server).

## The script VM path

**Status: Implemented.** The same `okayscript` command runs dynamic scripts when its first word is not `build`,
`check`, `run` or `lsp` (`okayscript/cli/main.cpp`). This is the engine's game scripting language: untyped values,
dynamic scoping, a budget of instructions, memory and depth for sandboxing. It shares only the lexer with the native
compiler. What each way can do: [Scripts and Programs](Scripts-and-Programs).

```text
script.okay ─> Lexer.cpp ─> Parser.cpp ─> Ast ─> Compile.cpp ─> bytecode chunks ─> stack machine (detail/Vm.ipp)
                                                     │
                                                     └─> .okbc file (BytecodeFile.cpp), checked on load (Verify.cpp)
```

| Part | File |
|---|---|
| Lexer, parser, syntax tree | `okayscript/src/Lexer.cpp`, `Parser.cpp`, `Ast.cpp` |
| Bytecode compiler, disassembler | `okayscript/src/Compile.cpp` |
| The machine | `okayscript/include/okayscript/detail/Vm.ipp`, operations in `detail/Eval.ipp` |
| `.okbc` files and their verifier | `okayscript/src/BytecodeFile.cpp`, `Verify.cpp` |
| Completion for the Script Editor | `okayscript/src/Complete.cpp` |
| Command line | `okayscript/cli/main.cpp` |
| Tests | `okayscript/tests/test_vm.cpp`, `vm_expected.txt` |

Each function, lambda and top-level body is compiled to a chunk of stack-machine instructions the first time it runs
(or read from an `.okbc` file). The machine keeps locals in frame slots, caches variable and call lookups, folds
constants and fuses a compare with the jump after it. There is no JIT and none is planned (design note 7): typed code
is compiled ahead of time by the native compiler instead. Full design: `docs/scripting/okayscript_vm.md` and
`docs/scripting/okayscript_bytecode.md`.

```okayscript vm
let total = 0
for (let i = 1; i <= 10; i = i + 1) {
    total = total + i
}
print(total)
```

```output
55
```

### Type names in scripts

**Status: Implemented** (since 2026-12-04). Script files take the same type names as module files, one or two words:
`signed char`, `short`, `int`, `long`, `unsigned char` ... `unsigned long`, `float`, `double`, `bool`, `char`,
`string`, `string_view`, in typed declarations, parameters, results, fields, casts (`(unsigned int)x`), generics
(`List<unsigned char>`), `new` and `is`. In a script the type is checked and converted at run time (all integer
types share one kind of value, so sizes are not enforced the way the native compiler does).

```okayscript vm
unsigned char small = 200
long big = 9000000000L
string name = "Okay"
print(small + 1, big, name, (unsigned int)7.9)
```

```output
201 9000000000 Okay 7
```

The old names (`i8` ... `u64`, `f32`, `f64`, `str`, `String`, `isize`, `usize`, `sbyte`, `byte`, `ushort`, `uint`,
`ulong`, `decimal`) and C++ spellings OkayScript does not have (`unsigned` alone, `long long`, `short int`,
`long double`) are refused at their line and column with the same wording as the native compiler's OS2100, without
the code (script errors have no codes); the command exits with 2. A script with `i32 total = count * 2` on line 2
gave:

```text
vo.okay:2:1: `i32` is not a type in OkayScript any more: write `int`
```

`.okbc` files written before the change still load: the old cast words in them are renamed when the file is read.
Sources: `okayscript/src/Parser.cpp`, `okayscript/src/BytecodeFile.cpp`, the tests `okayscript/tests/test_errors.cpp`,
`test_bytecode.cpp`, `tests/okayscript_cli/type_names.okay` and `old_type_name.okay`.

Since 2026-12-05 a script file writes its functions and methods as module files do: `function Name(params) -> type`.
The parameters and the result may have types or not (the VM is typed while it runs): `function F(a)` returns what its
`return` gives, `function F(int a) -> int` converts the result to an `int` as a typed variable would. A class has
`constructor(params) { ... }` (one per number of values, run by `new P(..)`) and may have one `destructor() { ... }`,
which runs once the object's last reference has gone: when the function call that dropped it returns, or when the
top-level code ends. A class it extends runs its own destructor after it. An object still referenced when the script
stops, or held in a reference cycle, never runs it. The C#-style forms (OS2101: `int F()`, `void Update()`, `public P(int h)`
for a constructor) and `name(params) { }` with no word before it are refused at their first word with the same
message as the native compiler (here with the code in the text, `error OS2101: ...`):

```okayscript vm
class Lamp {
    public string name
    public constructor(string n) { name = n }
    destructor() { print("off: " + name) }
    public function Label() -> string { return "lamp " + name }
}
function Show() {
    var l = new Lamp("desk")
    print(l.Label())
}
Show()
print("done")
```

```output
lamp desk
off: desk
done
```

Sources: `okayscript/src/Parser.cpp` (FunctionAhead, ParseResultType, RefuseOldFunction, the class members),
`okayscript/include/okayscript/detail/Runtime.ipp` (MakeInstance, RunDestructorsNow), the tests
`okayscript/tests/test_parser.cpp` and `tests/okayscript_cli/constructor_destructor.okay`, `old_function_form.okay`.

## Self-hosting: the compiler in OkayScript

**Status: Incomplete** (step 1 of 5). The plan (design note 9) rewrites the compiler in OkayScript part by part, each
compared with the C++ part on the same inputs: lexer, parser, checker, lowering, OkayCodegen. Step 1 is done:
`okayscript/native/selfhost/lexer.okay` gives the same tokens and errors as the C++ lexer. In the 2026-12-04 test run:
"same dump for 593 repository files and 2000 random inputs", both for the raw lexer and the module fixes. It is not
used by the compiler yet; the parser (step 2) is next.

## How the compiler is tested

`bash okayscript/native/build.sh --test` runs everything below. Results of the run on 2026-12-04 (this wiki's base
commit, linux-x64 machine):

| Suite | Result |
|---|---|
| `tests/run/` programs (output and exit code compared), per target | linux-x64, linux-arm64 (simulator), windows-x64 (stand-ins): 203 passed, 0 failed each (re-run after #1552) |
| `tests/panic/` programs (panic text and trace compared) | 45 passed on each target |
| `tests/bad/` programs (first error line compared) | 281 passed on each target (re-run after #1552) |
| `tests/interop/` (OkayScript objects in C++ programs) | linux-x64 11, linux-x64 shared library 11, windows stand-ins 10 passed |
| self-hosted lexer | same dump for 593 files and 2000 random inputs |
| thread stress | 160 + 48 + 160 runs, 0 failed |
| okay.fs against C++ (`compare/fs`) | same output on all three targets (1,268 files) |
| language server (`tests/lsp/test_lsp.py`) | 58 checks passed (also after #1552) |
| okay.math against the C library (`tests/math`) | 56 functions pass on all three targets (linux-x64 re-run after #1552) |
| benchmark check (`tests/bench/bench_check.py`) | no benchmark above its baseline (also after #1552: +0.00% each) |

The C++ side is also run with AddressSanitizer and UBSan (`SAN=1`) and a fuzzer (`tests/fuzz/`). OkayCodegen has its
own suites (`bash tools/okaycodegen/build.sh --test`).

## Known structural debts

These are recorded in the code and the design note; they are not bugs in behaviour:

- `ModuleParser.cpp` is a second parser beside the VM's `okayscript/src/Parser.cpp` (a known duplicate listed in
  `docs/engine/shared_code.md`); the design puts the module grammar into that one parser after PR #1517.
- The checker lives in `okayscript/native/src/` instead of `okayscript/src/` for the same reason.
- The checker reports only the first mistake.
- The whole standard library is linked into every program (no removal of unused functions), so hello world is
  about 189 KB.

## Sources

- Driver and front end: `okayscript/native/src/Driver.cpp`, `Frontend.cpp`; checker `Check.hpp` (the `Program`
  struct), `Check.cpp`; lowering `Lower.hpp` (value conventions), `Lower.cpp`.
- OkayCodegen: `tools/okaycodegen/opt/opt.hpp` (pass list), `opt/opt.cpp` (`run`), `ir/ir.hpp`, `x64/`, `arm64/`,
  `obj/`, `link/`.
- Design note `docs/scripting/okayscript_systems_design.md`: sections 6 (pipeline), 20 (targets), 25, 26, 32, 39, 45
  (optimizer and code generation), 31 (language server), 44 (unwind tables), 9 and 27 (self-hosting).
- VM: `okayscript/cli/main.cpp`, `docs/scripting/okayscript_vm.md`, `docs/scripting/okayscript_bytecode.md`.
- Test results: the output of `bash okayscript/native/build.sh --test`, run 2026-12-04.

# OkayScript as a systems language: design

> **What this is:** the internal design note for growing OkayScript into a general-purpose systems language with its
> own native compiler, runtime and standard library, and for making it compile itself later. The stages in section 11
> follow it.
>
> **Status:** internal record. Stage 0 (inspection and design), stage 1 (OkayCodegen taken out of okay-cc) and stage 2
> (first native programs), 2026-12-02; the stage 1 report is section 14, the stage 2 report section 15. Stage 3a (control flow, arrays, panics) is section 16; stage 3b (floats, `char`, `str` methods, `import`) is section 19.
> Every fact in section A was read from the code on `claude/dreamy-newton-5vql42` (2026-12-02) and from open PR #1517.

The owner's goal, in short: OkayScript becomes a full language of its own, as capable as C++ and Rust, with static
types, structs, pointers, generics, interfaces, memory safety, threads and async. A native compiler written first in
C++ (our own lexer, parser, checker, IR, optimizer and machine code for x86-64 and ARM64; no C++ output), a runtime
that needs neither the engine nor a C library, our own standard library, and later a compiler written in OkayScript
that builds itself. No placeholders, no fake APIs, tested steps, old scripts keep working.

---

## A. What exists today

### A.1 `okayscript/`: the language library and CLI (C++17, no engine)

About 7,600 lines in `okayscript/` (headers and sources) plus about 2,000 lines of tests.

| Part | Files | Lines | What it does |
|---|---|---|---|
| Tokens, lexer | `include/okayscript/Token.hpp`, `src/Lexer.cpp` | 33 + 260 | Tokens with line and column. Keywords such as `class`, `enum`, `struct`, `try` are identifiers the parser checks by text. |
| Syntax tree | `Ast.hpp`, `src/Ast.cpp` | 375 + 340 | 25 expression kinds, 18 statement kinds. `Dump()` prints an S-expression (`(+ 1 (* 2 3))`). No type nodes: a typed declaration keeps a small "kind" byte. |
| Parser | `src/Parser.cpp` | 1,547 | C-family syntax: `function f(a)` and C#-style `int f(int a)`, classes (inheritance, statics, properties, operators), enums, events, lambdas, generators, destructuring, `import "file.okay" as name`, try/catch/finally, optional semicolons. |
| Kinds of variables | `Environment.hpp`, `src/Instantiate.cpp` | 20 + 33 | `int`, `long`, `short`, `unsigned int`, `signed char` ... all map to one kind `KInt`; `float`, `double` to `KFloat`; `string`, `string_view` to `KString` (the old words `i32`, `byte`, `uint`, `decimal` ... are errors since 2026-12-04). The kind is checked and converted **at run time**. |
| Values | `Value.hpp`, `src/Value.cpp` | 127 + 183 | Dynamic value: 32-bit float numbers (the engine's choice), opt-in 64-bit ints (`123L`), text, Vector3, colour, handle, shared list, shared map. A missing value is 0. |
| Bytecode compiler | `Bytecode.hpp`, `src/Compile.cpp` | 199 + 897 | Stack-machine code, 73 ops. Operands are numbers and pool indexes only, so chunks can be saved and checked. |
| Stack machine | `detail/Vm.ipp`, `detail/Runtime.ipp`, `detail/Eval.ipp` | 532 + 994 + 514 | The only way OkayScript runs (the tree walker is deleted). Template over the value type, so the engine runs the same core on its own value. Dynamic scoping; locals in frame slots; name and call caches. |
| Bytecode files and verifier | `BytecodeFile.hpp`, `src/BytecodeFile.cpp`, `Verify.hpp`, `src/Verify.cpp` | 64 + 729 + 42 + 384 | `.okbc` files with magic, versions, CRC-32 and sections; every chunk is checked by abstract interpretation before it runs. |
| Builtins and library | `CoreBuiltins.hpp`, `Stdlib.hpp`, `src/Stdlib.cpp`, `detail/Text.hpp` | 1,116 + 27 + 179 + 261 | Maths, text, lists, maps, JSON, random, time; the CLI adds print, input, exit, files, env. |
| CLI | `cli/main.cpp` | 341 | `okayscript file.okay`, `.okbc`, `-e`, `--compile`, `--verify`, `--disasm`, run limits. Exit codes 0, 1, 2, 64, 66, 73. |

**Run for this note (2026-12-02):** built the library, the CLI and `okayscript_lang_vm` with g++ by hand (`-O1`,
outside CMake): `503 checks, 0 failures`. A probe program confirmed the typing today is run-time only:

```
int x = 7
x = 7.9          // prints 7: the int kind drops the fraction
var big = 16777217
print(big)       // prints 16777216: numbers are 32-bit floats
print(16777217L) // prints 16777217: the opt-in 64-bit int
int f(int a) { return a / 2 }
print(f(5))      // prints 2: 2.5 converted on return
```

What it does **not** have: static types, compile-time checks of types, value structs (`struct` is a shared object
like `class`), sized integers, pointers, generics of its own (`new Dictionary<string, int>()` is accepted but the type
words are ignored), interfaces, threads, native code. Scoping is dynamic: a function sees its caller's locals, and
assigning an undeclared name makes a global.

### A.2 The engine side

- `engine/src/Scripting/OkayScriptVM*.cpp` (17 files, about 9,700 lines): the engine's `IScriptVM` for OkayScript. It
  instantiates the `okayscript/` core on the engine value (`vs::VsValue`) and adds scene names, components and
  coroutines. It does not have its own language core.
- `engine/src/Script/` (about 9,500 lines): a second, older typed language, id `okayscript-next` (C#-style
  `class X : Behaviour`), with its own lexer, parser, **static checker** (`Checker*.cpp`, about 2,500 lines) and tree
  interpreter. The C# interpreter (`CSharpScriptVM`) runs on the same pipeline. It is tied to the engine through the
  `EngineApi` registry. Its checker is the only static type checker we have for an OkayScript-like language.
- `engine/src/Scripting/ScriptLanguageGlue.cpp`: picks the VM by file type.

### A.3 Open PR #1517 (`claude/okay-api`), so we do not collide

It changes 26 files in `okayscript/`: `Token.hpp` (new tokens `BitNot`, `Shl`, `Shr`, `Is`; bytecode format 3),
`Lexer.cpp`, `Parser.cpp` (+241), `Ast.hpp`, `Compile.cpp`, `Runtime.hpp`, `detail/*.ipp`, new `Complete.hpp/.cpp`
(completion for the Script Editor) and `Debug.hpp/.ipp` (a VM debugger), new `tests/test_language.cpp`, and
`vm_expected.txt`; plus `docs/feature_map/13-scripting.md` and most of `docs/scripting/*`. **Rule for us:** stage 1
does not touch `okayscript/`. Stage 2 (front end work in `Lexer`, `Parser`, `Ast`) starts after #1517 is merged, on top
of it. The `>>` rule of #1517 (the parser joins `>` `>` into a shift, so `List<List<int>>` parses) is kept.

### A.4 okay-cc (`tools/okaycc/`): our C and C++ compiler

About 37,500 lines of compiler sources and `lib/`. Linux x86-64 only. Off by default, outside CMake, CI and releases (rule 24a); built and tested by
`tools/okaycc/build.sh`.

| Part | File | Lines | Shape |
|---|---|---|---|
| C/C++ front end | `lexer`, `preproc`, `parser.cpp` (12,434), `check.cpp` (8,551), `templates`, `packs`, `mangle` | about 25,000 | C and a large C++ subset. Stays okay-cc's own. |
| Lowering | `lower.cpp` | 3,470 | AST to IR. Fills x86-64 System V call details (`stack`, `xmm`, `va`) into the IR. |
| IR and optimizer | `ir.hpp`, `ir.cpp` | 123 + 843 | Three-address code: `Module` of `Function`s of `Block`s of `Inst`. Virtual registers, not SSA (a register may be set twice). 33 ops (`Add`, `Load`, `Br`, `Call`, `Cvt`, `Sqrt`...); width in `extra`, flags `uns`, `fp`, `arith`. Constant folding, copy propagation, dead code removal, linear-scan register allocation over 11 integer registers (floats stay in stack slots). No source line on an instruction. |
| Machine code | `elf.cpp` | 1,352 | Our own x86-64 encoder (REX, ModRM, SIB, SSE) written from the Intel SDM, instruction selection per IR op, and the ELF64 writers (relocatable object and static executable). The three jobs are in one file. |
| Assembly text | `codegen.cpp` | 779 | A second x86-64 generator that prints AT&T text; tests assemble it with the system gcc. Same job as `elf.cpp`: a duplicate inside okay-cc. |
| Linker | `link.cpp`, `ldmain.cpp` (`okay-ld`) | 395 + 57 | Static ELF64 linking of our objects; adds `_start` that calls `main`. No shared libraries. |
| COFF | `coff.cpp` | 81 | A COFF object writer, not wired to the code generator. |
| C library | `lib/*.c` | about 4,200 | Our own libc on Linux system calls: `alloc.c` (malloc/free), `sys.c`, `stdio.c`, `printf.c`, `m.c` (maths), `net.c`, `time.c`, `eh.c` (our exception runtime, not the Itanium one). |

**Run for this note:** `bash tools/okaycc/build.sh` (`-O0`, one compile at a time). Results are in section 13.

There is **no ARM64 code** anywhere in the repository, no Mach-O writer, and no DWARF writer in okay-cc.

### A.5 okay-ms (`tools/okayms/`) and okay-build (`tools/okaybuild/`)

- okay-ms (about 18,900 lines): our MSVC-style C compiler for Windows x64. Has a **third** x64 encoder (`gen.cpp`,
  `gen_expr.cpp`, `emit.cpp`), a COFF writer with CodeView line tables (`.debug$S`) and x64 unwind data
  (`.pdata`/`.xdata`, `unwind.cpp`), an archive writer (`archive.cpp`), and OkayLink (`link*.cpp`, about 3,700 lines),
  which writes Windows EXE and DLL files with import tables. `tools/okayms/**` is held by another open claim: read only
  for now.
- okay-build (`tools/okaybuild/okay-build.cpp`, 4,561 lines): our build tool prototype (action graph, content hashes).
- `docs/engine/infrastructure_plan.md` sections 2 and 3 plan a JIT (rounds J1 to J4) and script AOT (A1 to A3) on
  **one** shared x64 encoder. None of it is built. This note replaces J1's "take the encoder out of okay-ms" with
  "take it out of okay-cc" (okay-ms is claimed; okay-cc's encoder already feeds a complete ELF path), see section 6.

### A.6 Summary

| Need | Exists? |
|---|---|
| Lexer, parser for OkayScript syntax | Yes (`okayscript/`), dynamic language only |
| Static type checker | Only the engine-bound `okayscript-next` checker; none in `okayscript/` |
| IR, optimizer, register allocation | Yes, in okay-cc (x86-64 System V details mixed in) |
| x86-64 machine code | Yes, three times (okay-cc `elf.cpp`, okay-cc `codegen.cpp` as text, okay-ms) |
| ARM64 machine code | No |
| ELF object, executable, static linker | Yes (okay-cc) |
| PE/COFF, Windows linker with imports | Yes (okay-ms OkayLink), claimed |
| Mach-O | No |
| Debug info | CodeView lines in okay-ms; no DWARF |
| Runtime without libc | okay-cc's `lib/` is our own libc on syscalls (Linux) |
| Bytecode VM, verifier, file format | Yes (`okayscript/`) |
| JIT, AOT for scripts | No |

---

## 1. Identity and syntax

### 1.1 Two kinds of file, one language

OkayScript keeps one syntax family and gets two kinds of file:

- A **script file** is every `.okay` file that exists today. It runs on the bytecode VM, exactly as now: dynamic
  values, run-time type words, dynamic scoping, hot reload. Nothing changes for it.
- A **module file** starts with a `module` line. Its first non-comment token is `module`, followed by a dotted name:

  ```
  module game.physics
  ```

  A module file is checked statically and compiled to native code. Inside it, types are known at compile time,
  scoping is lexical, an undeclared name is an error, and `int` is a real 32-bit integer.

**Why a line in the file, not a flag or a file extension:** the file says what it is, so the editor, the CLI, the
engine and the package tool all agree without settings. A flag on the command line would let the same file mean two
things. A new extension would split tools and the Script Editor's file lists. A script whose first line uses
`module` as a variable (`module = 5`) stays a script: the rule needs `module` followed by a name and no `=`.

**Old code does not silently become typed.** Type inference cannot make an old script safe to compile, because its
meaning depends on run-time rules (`int` is a float without its fraction, dynamic scoping, globals made by assignment).
Instead a tool helps: `okayscript migrate file.okay` (stage 12) infers what it can, adds the `module` line and type
words, and lists each place that needs a person's choice. Module files and script files can live in one project; a
script calls a module's exported functions through the native bridge (section 7).

(2026-12-05: a different `okayscript migrate <project folder>` exists now, for the 2026-12 syntax changes, not for
turning scripts into module files: it renames types, rewrites declarations and `std.` imports, with a dry run, a backup
and refusals; see `docs/wiki/okayscript/Compiler-Commands-and-Options.md` and `okayscript/src/Migrate.cpp`. The
script-to-module tool described above is still not built.)

### 1.2 What changes inside a module file

| Topic | Script file (today, unchanged) | Module file |
|---|---|---|
| `int` | 32-bit float, fraction dropped at run time | 32-bit signed integer |
| Plain number literal `5` | 32-bit float | Takes the type it is used as; `i32` when nothing decides |
| `1.5` | 32-bit float | `f64`; `1.5f` is `f32` (as today's suffix) |
| `struct` | A shared object, like `class` | A value: copied or moved, never shared |
| `class` | A shared object (map), inheritance | A reference-counted object; interfaces, no inheritance at first |
| `var x = e` | Holds any value | Type inferred from `e`, fixed after |
| Reading an undeclared name | 0 | Compile error |
| Assigning an undeclared name | Makes a global | Compile error |
| Scoping | Dynamic (callee sees caller's locals) | Lexical |
| Null | 0 stands for "nothing" | No null; `T?` is an optional |
| `try` / `catch` / `throw` | Run-time errors and thrown values | Typed errors returned as values (section 4) |
| Runs on | Bytecode VM | Native code (x86-64, ARM64 later) |

Kept the same in both: comments, string and interpolated string literals (`$"..."`, `"""`, `@"..."`), operators
including `??`, `?.`, `??=`, `=>` lambdas, `is` (from #1517), optional semicolons, `if`/`while`/`for`/`foreach`/
`switch`/`do`, the C#-style type-first declarations OkayScript already has (`int Score() { ... }`), `import`, and
`print`.

### 1.3 Why the syntax looks like this

- **It grows from today's OkayScript, not from another language.** OkayScript already declares typed things type
  first (`int dmg`, `float Speed()`), uses `var`, `foreach`, `=>`, `??`. Module files keep all of that, so a script
  author can read a module on day one.
- **New words are few and say what they do:** `module`, `own`, `ref`, `unsafe`, `throws`, `match`, `extend`,
  `spawn`, `async`/`await`, `extern`/`export`, `ptr<T>`. No `fn`, `impl`, `let mut`, `func`, `::` paths or
  lifetime marks.
- **Parameter modes instead of reference types.** Whether a function reads, changes or takes a value is written on
  the parameter (`ref`, `own`) and again at the call (`ref x`), not hidden in a type. This is the heart of the memory
  model (section 3).
- **Raw pointers are spelled `ptr<T>`, not `T*`.** In type-first syntax `a * b;` would be both a multiplication and
  a declaration. `ptr<T>` cannot be confused, and reads as what it is.
- **Conversions use `as`** (`n as u64`), already a word in OkayScript (`import ... as`). The C-style `(int)x` cast
  stays allowed for the primitive type words, for old habits.
- **Generic parameters go after the name** (`T Max<T: Ordered>(T a, T b)`), like the generic class uses OkayScript
  accepts today. The parser decides "declaration or comparison" by trying a type first and going back if it fails
  (it already scans ahead for typed declarations).

### 1.4 Grammar sketch (module files)

EBNF-ish: `{ x }` is zero or more, `[ x ]` optional, `|` choice. Statements end at a newline or `;` as today.

```
file        = "module" path { import } { item }
path        = ident { "." ident }
import      = "import" ( path | string ) [ "as" ident ]
item        = { attribute } [ "public" ] ( func | struct | class | enum | interface | extend | const | extern )
attribute   = "@" ident [ "(" args ")" ]                         // @packed, @align(16), @c_layout, @section(".x")
func        = [ "async" ] [ "unsafe" ] type ident [ generics ] "(" [ params ] ")" [ "throws" [ type ] ] block
            | "void" ident [ generics ] "(" [ params ] ")" [ "throws" [ type ] ] block
generics    = "<" gparam { "," gparam } ">"
gparam      = ident [ ":" type { "+" type } ] | "const" type ident  // T: Ordered + Hash; const unsigned long N
params      = param { "," param }
param       = [ "ref" | "own" ] ( type ident | "this" ) [ "=" expr ]
struct      = "struct" ident [ generics ] [ ":" types ] "{" { field | func } "}"
class       = [ "shared" ] "class" ident [ generics ] [ ":" types ] "{" { field | func } "}"
field       = [ "public" ] [ "weak" ] type ident [ "=" expr ]
enum        = "enum" ident [ generics ] [ ":" type ] "{" variant { "," variant } "}"
variant     = ident [ "(" type ident { "," type ident } ")" ] [ "=" expr ]
interface   = "interface" ident [ generics ] [ ":" types ] "{" { signature | func } "}"
extend      = "extend" type [ ":" types ] "{" { func } "}"
const       = "const" [ type ] ident "=" expr
extern      = "extern" string ( signature | "{" { signature } "}" )   // extern "C" int puts(ptr<unsigned char> s)
type        = prim | path [ "<" types ">" ] | type "?" | type "[" [ expr ] "]" | "ptr" "<" type ">"
            | "(" types ")" "=>" type | "dynamic"
prim        = "signed" "char" | "short" | "int" | "long"
            | "unsigned" ( "char" | "short" | "int" | "long" )
            | "float" | "double" | "bool" | "char" | "string_view" | "string"   // section 55: every other spelling is OS2100
block       = "{" { stmt } "}"
stmt        = decl | "if" "(" expr ")" stmt [ "else" stmt ] | "while" "(" expr ")" stmt
            | "for" "(" [ decl ] ";" [ expr ] ";" [ expr ] ")" stmt | ( "for" | "foreach" ) "(" [ "var" ] ident "in" expr ")" stmt
            | "match" "(" expr ")" "{" { pattern "=>" ( expr | block ) } "}"
            | "return" [ expr ] | "break" | "continue" | "throw" expr
            | "try" block "catch" [ "(" type ident ")" ] block
            | "unsafe" block | "defer" stmt | block | expr
decl        = ( "var" | type ) ident [ "=" expr ] | "const" ident "=" expr
pattern     = literal | ident | path [ "(" pattern { "," pattern } ")" ] | "_" | pattern "if" expr
expr        = the operators of today's OkayScript, plus:  "try" expr  |  expr "as" type  |  expr "is" type [ ident ]
            |  "ref" expr (argument)  |  "&" expr | "*" expr (in unsafe)  |  "await" expr  |  "spawn" call
            |  type "{" field "=" expr { "," ... } "}" (struct literal)  |  expr "catch" expr
```

### 1.5 Example programs

**Hello world.**

```
module hello

void main() {
    print("Hello, world!")
}
```

**Structs as values, methods, `ref this`.**

```
module geometry

struct Vec2 {
    f32 x
    f32 y
    f32 Length() { return math.Sqrt(x * x + y * y) }
    void Scale(ref this, f32 k) { x *= k; y *= k }
}

void main() {
    var a = Vec2 { x = 3, y = 4 }
    var b = a               // a copy: Vec2 is all copyable fields
    b.Scale(2)              // the method takes `ref this`: b changes, a does not
    print($"{a.Length()} {b.Length()}")   // 5 10
}
```

**Pointers and memory, only in `unsafe`.**

```
module rawmem
import okay.mem

void main() {
    unsafe {
        ptr<u8> buf = mem.Alloc(16) as ptr<u8>
        for (usize i = 0; i < 16; i++) { buf[i] = (i * 2) as u8 }
        print(buf[7])            // 14
        mem.Free(buf as ptr<void>)
    }
}
```

**Generics and interfaces (static and dynamic dispatch).**

```
module shapes

interface Shape { f32 Area() }

struct Circle : Shape { f32 r;  f32 Area() { return 3.14159f * r * r } }
struct Rect : Shape   { f32 w; f32 h;  f32 Area() { return w * h } }

T Largest<T: Shape>(T[] items) {          // one copy of the code per T (static dispatch)
    var best = items[0]
    foreach (var s in items) { if (s.Area() > best.Area()) best = s }
    return best
}

f32 Total(List<Box<Shape>> all) {          // Shape as a type: a vtable call (dynamic dispatch)
    f32 sum = 0
    foreach (var s in all) sum += s.Area()
    return sum
}
```

**Enums with data and `match`.**

```
module tokens

enum Token { Number(i64 value), Name(String text), End }

String Describe(Token t) {
    match (t) {
        Number(v) if v < 0 => return "negative"
        Number(v)          => return $"number {v}"
        Name(s)            => return $"name {s}"
        End                => return "end"
    }                       // missing a case is a compile error
}
```

**Errors.**

```
module config
import okay.fs

enum ConfigError { Missing(String path), Bad(i32 line) }

i32 ReadPort(str path) throws ConfigError {
    var text = fs.ReadText(path) catch throw ConfigError.Missing(path)   // turn one error into ours
    var n = text.Trim().ParseInt() catch throw ConfigError.Bad(1)
    return n as i32
}

void main() {
    try {
        print(try ReadPort("port.txt"))
    } catch (ConfigError e) {
        match (e) { Missing(p) => print($"no file {p}")  Bad(l) => print($"bad line {l}") }
    }
    var port = ReadPort("port.txt") catch 8080    // a default instead
}
```

**Threads and channels.**

```
module workers
import okay.thread
import okay.sync

void main() {
    var ch = sync.Channel<i64>(8)
    var workers = List<thread.Handle>()
    for (i32 w = 0; w < 4; w++) {
        var tx = ch.Sender()                        // a Sender is Transferable
        workers.Add(spawn SumRange(own tx, w * 1000, (w + 1) * 1000))
    }
    i64 total = 0
    for (i32 k = 0; k < 4; k++) total += ch.Receive()
    foreach (var h in workers) h.Join()
    print(total)                                    // 7998000
}

void SumRange(own sync.Sender<i64> tx, i64 from, i64 to) {
    i64 s = 0
    for (i64 i = from; i < to; i++) s += i
    tx.Send(s)
}
```

**A system call (Linux x86-64), no library at all.**

```
module rawhello
import okay.arch.linux_x64 as sys

i32 main() {
    str msg = "hi from a syscall\n"
    unsafe {
        sys.Syscall3(sys.WRITE, 1, msg.Data() as usize, msg.Length())   // write(1, msg, len)
    }
    return 0
}
```

---

## 2. Type system

### 2.1 Types

| Group | Types | Notes |
|---|---|---|
| Integers | `signed char short int long` (1, 2, 4, 8 bytes), `unsigned char unsigned short unsigned int unsigned long` | Two's complement. The sizes are fixed on every target (`long` is 64-bit also on Windows). Since 2026-12-04 these C++ names are THE names; the earlier `i8`..`i64`, `u8`..`u64`, `isize`, `usize` and the alias words `sbyte byte ushort uint ulong` are refused (OS2100, section 55). |
| Floats | `float double` | IEEE 754 binary32 and binary64. No fused multiply-add unless asked (same results everywhere). No `long double`. |
| Others | `bool` (1 byte, 0 or 1), `char` (a Unicode scalar value U+0000..U+10FFFF without surrogates, 32 bits, unsigned), `void` | `signed char`/`unsigned char` are integers, not characters. |
| Text | `string_view` (a read-only view of UTF-8 bytes: pointer + length), `string` (owned, growable) | Literals are `string_view`. Before 2026-12-04: `str` and `String`. |
| Arrays | `T[N]` fixed size, a value; `T[]` a slice (view: pointer + length), passed like a borrow | Indexing is bounds-checked. |
| Optional | `T?` | `none`, `??`, `?.`, `if (x is T v)`. No null anywhere else. |
| Structs | `struct` | Values. Copyable when every field is copyable, it has no `Cleanup` and it holds no okay.sync value (22.1); otherwise move-only. |
| Enums | `enum`, plain or with data per case | A tag plus the largest case. `match` must cover every case. |
| Classes | `class`, `shared class` | Heap objects with a reference count. `shared class` uses atomic counts and may cross threads. |
| Owners | `Box<T>` (one owner on the heap), `Rc<T>`-like sharing is `class` | `Box<Shape>` holds any Shape (dynamic dispatch). |
| Functions | `(i32, i32) => i32` | Function values and lambdas; a lambda that captures is a small object. |
| Raw pointers | `ptr<T>`, `ptr<void>` | Made and used only in `unsafe`. |
| Dynamic | `dynamic` | Today's script value (number, text, list, map...) inside a module, for talking to scripts and JSON; every operation is checked at run time. |

### 2.2 Generics

- Functions, structs, classes, enums and interfaces take type parameters, and `const` value parameters
  (`Buffer<u8, const 256>`).
- **Monomorphization:** one copy of the code per distinct set of type arguments, made on first use and cached by a
  key of the mangled type names. Fast code, bigger binaries; the same idea okay-cc uses for C++ templates.
- **Constraints are interfaces**, checked when the generic is declared, not when it is used: inside
  `T Max<T: Ordered>(T a, T b)` only what `Ordered` offers may be called on `a`. So a generic error points at the
  generic or at the call, never deep inside an instance.
- **As built (section 22, 2026-12-02):** interfaces do not exist yet, so constraints are refused (OS2011) and each
  instance is checked on its own copy of the declaration, like a C++ template; a mistake inside an instance names the
  instance and where it was first used (`... (in Max<bool>, used at main.okay:9:11)`). A generic struct's methods are
  checked and compiled only when called, so `List<String>` works although `List.Sort` needs `<`. When interfaces
  come, constraints are checked at the declaration as written above.

### 2.3 Interfaces

- An `interface` lists methods (and may give default bodies). A type implements it in its declaration
  (`struct Circle : Shape`) or later with `extend Circle : Shape { ... }` (so a library type can get our interface).
- **Static dispatch:** a generic parameter with an interface constraint. Calls are direct.
- **Dynamic dispatch:** the interface's name used as a type, behind `ref`, `Box<>` or a class. The value is then a
  data pointer plus a vtable pointer (a table of function addresses per type and interface).
- As built in compiled OkayScript (section 29): the interface's name is a type of its own (no `Box<>` needed); its
  value owns the struct in a block of its own, like a `Box`, so the struct's Cleanup still runs. Default bodies,
  `extend` and interfaces that extend another: built in section 47.
- Built-in capability interfaces, worked out by the compiler from the fields: `Copyable`, `Transferable` (may move to
  another thread), `Shareable` (may be read from several threads). See section 5.

### 2.4 Inference

- Local inference only: `var x = expr` takes the type of `expr`. Function parameters and results are always written
  (results may be inferred for lambdas). Public declarations are always fully written.
- A number literal takes the type the context needs (`u8 b = 200`); with no context `i32` (whole) or `f64`.
  A literal that does not fit is a compile error.
- Implicit conversions: only widening that loses nothing (`i32` to `i64`, `u8` to `u32`, `f32` to `f64`, `T` to `T?`).
  Everything else is written with `as`. Mixing signed and unsigned needs `as`.
- Generic arguments are inferred from the call's arguments (`Max(3, 7)` is `Max<i32>`).

### 2.5 Where the dynamic value fits

(Built differently on 2026-12-04, section 62: a native program has no VM, so `dynamic` is a tagged value written in
OkayScript in okay.dynamic, not the VM's `okayscript::Value`. Passing values across the boundary to the script VM, as
planned below, is not built yet.)

`dynamic` is the same value the VM uses (`okayscript::Value`), so a module function can take and return script data.
A script file calls `export`ed module functions; arguments are converted at the boundary (`f32` to a script number,
`String` to text, a struct to a map) by code the compiler writes for each exported function. A module never sees the
script's dynamic scope.

---

## 3. Memory model and safety

### 3.1 The model: values with one owner, borrows that cannot escape

We pick **one** model: *every value has exactly one owner; functions borrow values for the length of a call, and a
borrow can never be stored or outlive the statement that made it.* Sharing on the heap is explicit, through
reference-counted `class` objects. Raw pointers exist only in `unsafe`.

The rules:

1. **Ownership.** A variable, field or list item owns its value. When the owner ends (scope exit, overwrite, removal),
   the value is cleaned up: its `Cleanup(ref this)` method runs if it has one, then its fields, then its memory.
2. **Move or copy.** Assigning or passing a copyable value copies it. A move-only value (one that owns memory, a
   `Box`, a `List`) moves: the old variable can no longer be read until it is assigned again. Reading it is a
   compile error ("`buf` was moved on line 12").
3. **Parameter modes.** A parameter is one of:
   - *(no word)* **borrow to read**: the function may read the argument, not change it, not keep it;
   - **`ref`**: **borrow to change**: the function may change the argument in place; the caller writes `ref x`;
   - **`own`**: **take it**: the argument moves into the function (copyable values are copied).
4. **Borrows are second-class.** A borrow is not a type. It cannot be put in a variable, a field, a list, a lambda's
   captures or a return value, so it can never point at something that is gone. One exception keeps collections
   usable: a function may return `ref T` drawn from one of its `ref` parameters (`list.At(i)`); the result must be used
   inside the same statement (`list.At(i).hp -= 5`) and cannot be stored. (Section 22: a function with no `ref`
   parameter may return `ref T` drawn from a read parameter, and then the place is only read: `list.Get(i).hp`. This
   lets a read-only borrow of a List hand out its items without copying them.)
5. **Exclusive change.** While a value is borrowed to change, nothing else may read or change it: `Swap(ref a, ref a)`
   and `Push(ref list, list[0])` are compile errors. A `foreach` borrows its collection for the whole body, so the
   body cannot add to or remove from it.
6. **Heap sharing.** A `class` object is shared by counting references. Copying a class variable adds one; the
   object is cleaned up when the count reaches zero. **Cycles:** a field marked `weak` does not count; reading it gives
   `T?` (`none` once the object is gone). A leak check in debug builds reports the objects still alive at the end of
   `main`, so an unbroken cycle is found in testing (built in section 38: the count only, not yet the line that made
   each one). No tracing garbage collector.
7. **`unsafe`.** Inside `unsafe` blocks or `unsafe` functions: `ptr<T>`, `&x`, `*p`, `p[i]`, `p + n`, casts between
   integers and pointers, calls to `extern` functions, `volatile` reads and writes, CPU instructions
   (`okay.arch`), and unchecked indexing. The compiler checks nothing about the pointers there; the rest of the language
   stays checked. `--deny-unsafe` makes a package refuse it.

**Why this model and not the others:**

| Model | Safety | Cost to write the compiler | Cost to use | Verdict |
|---|---|---|---|---|
| Garbage collection | Safe | Medium (a collector, stack maps) | Pauses; bad for engines, OS parts, real time | No |
| Reference counting for everything | Safe (with cycle story) | Low | A count change on every copy; slow inner loops | Only for `class` |
| Ownership with borrow checking over whole functions and lifetime marks | Safe, no run-time cost | **High**: a lifetime solver, hard error messages, hard to self-host early | Steep to learn | No |
| Manual (C, C++) | Unsafe | Low | Use-after-free and overflow bugs | Only inside `unsafe` |
| **Values + call-length borrows (chosen)** | Safe, nearly no run-time cost | Medium: a per-function flow check for moves and exclusive change; no lifetimes | Close to writing value-type C# or C structs | **Yes** |

Values with call-length borrows keep game and engine code fast (structs in arrays, no counts in inner loops), are
simple enough to explain in a page, and are simple enough to check that the first self-hosted compiler can carry the
checker without a lifetime solver. The price: a few patterns (a struct holding a borrowed view of another) are
written with indexes, handles or `class` objects instead. That is how most game code already works (handles to scene
objects).

### 3.2 What is checked when

| Check | Compile time | Run time |
|---|---|---|
| Types, names, missing `match` cases | Yes | |
| Use before set, use after move | Yes | |
| Borrow escapes, exclusive change | Yes | |
| Null | Yes (no null; `T?` must be checked) | |
| Array and slice bounds | Removed when proven (stage 11) | Yes, panic otherwise |
| Integer overflow | Constant cases | Debug builds: panic. Release builds: wraps (two's complement). `WrappingAdd`, `CheckedAdd` methods say it on purpose. |
| Division by zero, shift past the width | Constant cases | Always a panic |
| Use after free | Impossible in safe code (rules 1 to 6) | Debug allocator poisons freed blocks for `unsafe` code |
| Data races | Yes (section 5) | |
| Stack overflow | | A guard page; the panic handler reports it |

### 3.3 Allocation

- **The runtime allocator** gets pages from the OS (`mmap` on Linux, `VirtualAlloc` on Windows) and hands out
  blocks. ~~Stage 5 links the allocator that already exists, okay-cc's `lib/alloc.c`, through `extern "C"`.~~
  **Changed 2026-12-02 (section 22):** the owner asked for the allocator to be written in OkayScript on the OS layer,
  and `extern "C"` only exists for objects linked into C++ programs (section 21), not for executables. So
  `okayscript/okay/mem.okay` is the allocator, in OkayScript. That leaves two allocators in the repository (this one and
  okay-cc's `lib/alloc.c`); the next step is to export the OkayScript one under the C names and delete `alloc.c` in the
  same change (rule 19d; listed in `docs/engine/shared_code.md`).
- **Allocators are values** that implement `interface Allocator { ptr<u8> Alloc(usize size, usize align); void
  Free(ptr<u8> p, usize size) }`. Collections take one as a generic parameter with the global allocator as the default
  (`List<T, A: Allocator = Global>`), so arenas and frame allocators (games, the compiler itself) need no new
  collections.
- **Out of memory:** a panic by default. `TryAdd`, `TryAlloc` return an error instead, for code that must survive it.
- **Debug allocator:** counts live blocks (the leak report), fills new blocks with one byte and freed ones with
  another, and keeps freed blocks out of reuse for a while to catch `unsafe` mistakes.

---

## 4. Errors

Three kinds, each with one job:

1. **Expected failures: typed errors returned as values.** A function that can fail says so: `throws E` (or plain
   `throws` for the standard `Error` interface). `throw e` returns the error. The caller must deal with it in one of
   three ways: `try f()` passes it up (the caller must throw a compatible type), `try { ... } catch (E e) { ... }`
   handles it, `f() catch default` gives a value instead. Ignoring it is a compile error. The words are the ones
   OkayScript already has; the meaning becomes checked.
   **How it lowers:** no tables and no unwinding. A throwing function returns its result plus an error flag in a
   second register; the caller tests the flag after the call. Cost: one compare and branch per call that can fail.
   `Cleanup` of locals runs on the normal exit path, so error paths free memory like any return.
   **As built (section 35):** `throws E` names an enum of at most 8 bytes that owns nothing (since section 52 any size; the whole error travels
   in the second register); there is no plain `throws` and no `Error` interface. The caller must pass up exactly the
   same type; a change of type is written in a `catch` block.
2. **Bugs: panics.** Bounds, overflow in debug, `none` forced, `panic("...")`, `assert`. A panic prints a message and
   a stack trace and ends the process with exit code 70 (the "software error" code of the same family as the CLI's 64,
   66 and 73). A panic is not caught in stage 1 to 10; later a thread's panic may end only that thread and be reported
   to `Join()` (decided in stage 10).
3. **Diagnostics from the compiler.** Every error has a file, line and column, a short plain message, the source line
   with a caret, and where useful a second place ("moved here"). The VM's message style is kept
   (`file:line: message`), with the column added. Error codes (`OS1023`) let docs and tests refer to them.

**Stack traces:** frame pointers are always kept (`rbp` on x86-64, `x29` on ARM64), so the panic handler walks the
frame chain. The compiler writes a DWARF `.debug_line` table (DWARF 5, section 6.2) and a function-name table into
every program; the runtime reads them to print `at file.okay:12:9 in Sum`. One format for the runtime, the debugger
and the profiler.

---

## 5. Concurrency

- **Threads:** `spawn f(args)` starts a thread running `f` and returns a `thread.Handle` (`Join()`, `Id`). The runtime
  makes threads with `clone` on Linux and `CreateThread` on Windows (no pthreads, no C library).
- **The data-race rule:** in safe code, two threads can never write the same memory, or one write while another
  reads, without synchronization. The compiler enforces it with two capabilities it works out from the fields:
  - **Transferable**: may be moved to another thread (arguments of `spawn`, `Channel.Send`). Everything is
    Transferable except `class` objects (non-atomic counts), types holding them, and `ptr<T>` (unless an `unsafe`
    declaration promises it).
  - **Shareable**: may be read by several threads at once. Immutable data, `Atomic<T>`, `Mutex<T>`, `shared class`
    objects whose fields are Shareable.
  Borrows cannot cross threads at all (they cannot be stored), so a borrow never races.
- **Tools in `okay.sync`:** `Atomic<T>` (load, store, swap, compare-and-swap, add with memory orders relaxed,
  acquire, release, sequentially consistent), `Mutex<T>` (the data lives inside the lock; `Lock()` gives scoped
  access), `Channel<T>` (bounded, many senders, one receiver), `Once`, `WaitGroup`. Locks are built on the OS
  wait primitive (`futex` on Linux, `WaitOnAddress` on Windows); atomics are CPU instructions (`LOCK` prefixes on
  x86-64, `LDADD`/`CAS` or load/store-exclusive on ARM64).
- **As built (section 30):** `Channel<T>` is many senders and many receivers; locks wait on futex (Linux) and on SRW
  locks with condition variables (Windows: `WaitOnAddress` is outside kernel32.dll); `Once` and `WaitGroup` are not
  built yet; `Shared<T>` gives read access from many threads; `threadlocal` module variables.
- **Async:** an `async` function is compiled into a state machine: a struct holding its live locals and a state
  number, and a `Poll` function that runs to the next `await` and returns "not ready" or the result. This is the same
  idea as the VM's generators (a saved frame resumed later), done at compile time. `await` only appears in `async`
  functions. `okay.async` gives an executor (one thread first, a thread pool later) and I/O through `epoll` on Linux and
  I/O completion ports on Windows. A task is cancelled by dropping it. The same Transferable rule applies when a task
  moves between pool threads.

---

## 6. Compiler pipeline

```
source ──> Lexer ──> Parser ──> syntax tree ──> Checker (types, names, generics, moves, borrows, races)
                                                    │
                                   lowering (monomorphize, insert Cleanup calls, bounds checks, error flags)
                                                    │
                                                    v
                               OkayCodegen IR ──> optimizer ──> x86-64 or ARM64 selection ──> encoder
                                                                                                  │
                                                         object writer (ELF / COFF / Mach-O) ──> linker ──> exe / lib
```

### 6.1 Front end: reuse and extend, no second parser

- **Lexer and parser:** the one `okayscript/` lexer and parser are extended in place (rule 19d). A `module` file turns
  on the module grammar in the same parser; script files parse exactly as today (tested by the existing 503 checks
  and `vm_expected.txt` staying unchanged).
- **Syntax tree:** `Ast.hpp` gets type expressions and the new nodes (struct literal, match, unsafe, spawn, await,
  try-expression). Script nodes are untouched.
- **Checker (new, in `okayscript/src/Check*.cpp`, part of `okayscript_lang`):** name resolution, types, inference,
  generic instantiation, interface conformance, definite assignment, moves, borrow rules, Transferable/Shareable,
  `match` coverage. It is written against `okayscript/`'s tree, not the engine. It is the type checker the editor and
  the language server use too.
  The engine's `okayscript-next` checker (`engine/src/Script/Checker*.cpp`) is engine-bound and shares its pipeline
  with C#. It is **not** extended and not copied. When module files can be engine scripts (stage 15), the owner decides
  whether `okayscript-next` is retired (default: yes, after its tests pass as module files).

### 6.2 One IR: OkayCodegen's, taken from okay-cc

**Decision:** OkayScript does not get its own machine-level IR. okay-cc's three-address IR (`ir.hpp`) becomes the
shared IR, improved in place for both compilers. OkayScript's checker lowers its tree straight into it, the way
okay-cc's `lower.cpp` does for C++.

Why: it already has what the first stages need (integers, floats, loads and stores of any width, calls, branches,
globals, relocations), an optimizer and a register allocator, and an encoder and ELF writer that consume it. A second
IR would be a second optimizer and a second encoder (rule 19d). Things OkayScript needs that it lacks are added to it,
and okay-cc gets them too:

| Change to the shared IR | Why | Stage |
|---|---|---|
| A source position (file, line, column) on every instruction | Stack traces, DWARF, the debugger | 1 |
| Calls carry neutral argument classes (integer/float/memory, size) instead of x86-64 System V fields (`stack`, `xmm`, `xmmW`, `va`); each target's ABI code assigns registers | Windows x64 and ARM64 calling conventions | 1 (System V moved behind the interface, same output) then 8, 13 |
| Two results from a call (value + error flag) | `throws` lowering | 6 |
| Overflow-checked add, sub, mul (branch to a panic block) | Debug overflow checks | 3 |
| Atomic ops as real IR ops (today: calls to `__okay_atomic_*` names) | Threads, both targets | 10 |
| SSA form, dominator tree | Optimizer stage 11 | 11 |

### 6.3 The shared back end: OkayCodegen

- **Official name:** OkayCodegen, "Compiler Back End" in the registry (rule 19e: one name, one home). **Home:**
  `tools/okaycodegen/`, namespace `okaycodegen`. Registry entry (feature map 41.16, part 41.16.6) made in stage 1.
  This note first called it "OkayBackend"; stage 1 renamed it, because OkayBackend is already the official name of
  the online services layer (feature map 17.19, `engine/include/okay/Backend/`), and one name may not name two
  systems.
- **Status:** under rule 24a like okay-cc: built by its own `build.sh`, outside CMake, CI and releases, until the
  owner says otherwise. So the native compiler is built the same way (section 6.6).
- **Layout:**

| Folder | Holds | Comes from |
|---|---|---|
| `ir/` | IR types, printer, register allocation | okay-cc `ir.hpp`, `ir.cpp` (moved, not copied) |
| `opt/` | the optimizer: block clean-up, constant and copy propagation that follows only the branches that can be taken, algebra, dead code from liveness, inlining, loop-invariant code motion (`optimizeModule` in `ir/` calls it; stage 11 part A, section 25) | okay-cc's folding and propagation (moved here and extended), new passes from textbooks and papers |
| `x64/` | encoder (REX, ModRM, SIB, SSE), instruction selection per IR op, System V and Windows x64 ABI | okay-cc `elf.cpp` (split into encoder and selection) |
| `arm64/` | encoder, selection, AAPCS64 ABI | new (stage 13), from the Arm Architecture Reference Manual |
| `obj/` | ELF64 object and executable writers; COFF writer; archive writer; Mach-O later | okay-cc `elf.cpp` (writer half), `coff.cpp`; okay-ms `coff.cpp`, `archive.cpp` when its claim allows |
| `link/` | static ELF linker; the PE linker (OkayLink) joins later | okay-cc `link.cpp`; okay-ms OkayLink when its claim allows |
| `debug/` | DWARF writer (lines, then types and variables) | new (stage 3, 12), from the DWARF 5 standard |

- **Extraction steps (stage 1):** (1) move `ir.hpp`/`ir.cpp` to `ir/`, okay-cc includes them from there; the
  okay-cc-only `lowerSource` and `irText` stay in okay-cc. (2) Split `elf.cpp` into `x64/encode`, `x64/select` and
  `obj/elf`, without changing a byte of output. (3) Move `link.cpp` to `link/`, `coff.cpp` to `obj/`. (4) Add source
  positions to `Inst`. (5) Move the System V call details out of the IR into `x64/abi_sysv`. (6) Replace okay-cc's
  `codegen.cpp` (the AT&T text generator, a second x64 generator) by a text listing printed from the encoder's own
  instruction choices, and delete `codegen.cpp`; the gcc-assembled tests switch to comparing run results of our own
  executables, which `test_diff` already does. (7) okay-ms's encoder joins when its claim is released; until then it
  is listed as a known duplicate in `docs/engine/shared_code.md`.
- **Proof that nothing changed:** every okay-cc program in `tests/progs*` compiles to the same bytes before and
  after (a SHA-256 list made before step 1 and checked after each step), and `build.sh` passes.

### 6.4 Targets and output formats

| Target | When | Object and executable | OS calls |
|---|---|---|---|
| x86-64 Linux | Stage 2 | ELF64, static executables (existing writer and linker) | System calls with the `syscall` instruction; numbers from the Linux x86-64 system call ABI |
| x86-64 Windows | Stage 8 | COFF objects, PE EXE/DLL through OkayLink | `kernel32.dll` imports (`WriteFile`, `ExitProcess`, `VirtualAlloc`, `CreateThread`...); Windows system call numbers change between versions, so they are never used |
| ARM64 Linux | Stage 13 | ELF64 (machine `EM_AARCH64`, its relocations) | `svc #0` system calls, ARM64 numbers |
| ARM64 Windows, macOS (both arches) | Parked (rule 14) | COFF ARM64; Mach-O | macOS: `libSystem` calls only (its system calls are not a stable interface) |
| WebAssembly | Not planned until asked | | |

### 6.5 Runtime: no C library needed

- A native OkayScript program links only OkayScript's runtime: `_start` (made by the linker, as okay-cc does today),
  the panic handler, the allocator, and the `okay.os` layer. It links no C library and nothing from the engine.
- Stage 2 needs only `write` and `exit`: two `okay.arch` system call wrappers. Stage 5 adds the allocator (okay-cc's
  `alloc.c`, see 3.3). Everything else of the runtime is written in OkayScript module files under
  `okayscript/okay/`, compiled with the program.
- `--freestanding` builds with no OS layer at all (OS kernels, boot code, embedded): the program brings its own
  `_start` and panic handler.

### 6.6 Where the native compiler lives and how it is built

- Checker: `okayscript/src/Check*.cpp`, in the existing `okayscript_lang` library, built by CMake and tested in CI
  (the editor needs it for diagnostics; it has no back-end code).
- Lowering to the IR and the driver: `okayscript/native/` (`Lower*.cpp`, `Driver.cpp`), built by
  `okayscript/native/build.sh` together with `tools/okaycodegen/`, outside CMake, CI and releases (rule 24a) until the
  owner allows it. The `okayscript` command gains `build`, `check`, `run` subcommands; the VM path (`okayscript
  file.okay`) is unchanged.
- Tests: `okayscript/native/tests/` with program, expected output, expected exit code and expected diagnostics files,
  in the same shape as `tests/okayscript_cli/`.

### 6.7 C interop

- `extern "C" { i32 puts(ptr<u8> s) }` declares C functions; calling them is `unsafe`. `export "C" i32 Add(i32 a,
  i32 b)` makes an OkayScript function callable from C with the platform's C calling convention.
- `@c_layout struct` lays fields out as C does (System V / Windows x64 rules); other structs may be reordered by the
  compiler.
- Libraries: `okayscript build --lib` writes a static archive (`.a`/`.lib`); `--shared` writes `.so`/`.dll`
  (stage 9; the ELF linker needs dynamic sections for `.so`, a new piece).
- C++ interop is only through C functions (no C++ name mangling or classes across the boundary).
- **Built (section 21, linux-x64):** `export "C"`, `extern "C" { ... }` and `okayscript build --emit obj`. `@c_layout` was
  not added: the compiler never reorders fields, so every struct already has C's layout; the attribute (and the rule
  that a struct crossing the boundary needs it) comes with the first change that reorders fields. `--lib`/`--shared`
  are not done.

---

## 7. The VM, JIT and AOT

- **The bytecode VM stays.** It runs script files: engine gameplay scripts, hot reload while the game runs, the
  sandbox limits (instruction, memory and depth budgets), the `.okbc` format, consoles and stores that forbid
  run-time code. Nothing in this plan removes it or changes its behaviour.
- **AOT is the native compiler.** A module file compiled ahead of time is the AOT path; the infrastructure plan's A1 to
  A3 rounds become "compile module files to a DLL" instead of "compile dynamic bytecode to machine code". Compiling the
  dynamic bytecode itself to native code gains little: every operation would still be a call into the dynamic value
  helpers.
- **JIT: not now.** With typed module files compiled ahead of time, a JIT would only speed up dynamic scripts, needs
  writable-then-executable memory (refused on consoles, iOS and hardened Windows processes) and is a security target.
  Default: no JIT; revisit only with measurements showing script files are the bottleneck in a real game. If it is
  ever built, it reuses OkayCodegen's encoder (J1 becomes "OkayCodegen exists").
- **Engine scripts native, later (stage 15):** a module file may declare engine behaviours. The engine API is offered
  to module code as `extern` functions over the engine's existing script API table (`OkayApi`, from #1517), the game's
  module files are compiled into `GameScripts.dll`, and the player loads it only when its SHA-256 matches the game's
  manifest, else runs nothing native (infrastructure plan A3). Hot reload in the editor reloads the DLL between frames.

---

## 8. Standard library and the OS layer

All in OkayScript module files under `okayscript/okay/`, written by us. A small **prelude** is imported into every
module (`print`, `println`, `panic`, `assert`, `String`, `str`, `List`, `Map`, `Box`, the optional and error basics).

| Module | Holds | First stage |
|---|---|---|
| `okay.core` | primitives' methods, `Copyable`/`Ordered`/`Equatable`/`Hashable`, optional, panic | 2-4 |
| `okay.arch.linux_x64`, `.windows_x64`, `.linux_arm64` | system calls / imports, CPU instructions (`cpuid`, `rdtsc`, fences, `pause`), volatile access | 2 |
| `okay.mem` | allocators, `Box`, copy/fill, alignment, `Layout` | 5 |
| `okay.text` | `str`, `String`, UTF-8, formatting (`$"..."`), parsing numbers | 3-7 |
| `okay.collections` | `List`, `Map` (hash), `Set`, `Deque`, `SortedMap`, sorting, searching | 5 |
| `okay.math` | integer and float maths, vectors and matrices (the engine's `Vector3` shape) | 4 |
| `okay.io` | readers and writers, buffered, stdin/stdout/stderr | 7 |
| `okay.fs` | files, folders, paths, metadata | 7 |
| `okay.os` | args, environment, process (run, wait, exit), time and clocks, sleep | 7 |
| `okay.thread`, `okay.sync` | threads, atomics, mutex, channel | 10 |
| `okay.async` | executor, timers, async I/O | 14 |
| `okay.net` | TCP, UDP, DNS lookups over the OS; HTTP over our own code later. **Done 2026-12-06** (networking half of stage 14): `okayscript/okay/net.okay`, `net/linux.okay` (system calls, epoll), `net/windows.okay` (ws2_32, `WSAPoll`), `net/dns.okay` (RFC 1035, our own); see the wiki's Standard Library Reference | 14 |
| `okay.ffi` | C strings, `extern` helpers | 9 |
| `okay.crypto` | **not written by us** (rule 18): hashing and signatures call libsodium through C interop when needed | owner decides |

**The OS layer is one interface per need** (`os.Write(handle, bytes)`, `os.MapPages(size)`, `os.SpawnThread(...)`)
with one implementation file per OS under `okay/os/`. Library code above it never names an OS. Linux uses raw system
calls; Windows uses `kernel32.dll` functions; macOS (parked) would use `libSystem`.

---

## 9. Self-hosting

### 9.1 What the language needs first

A compiler needs: structs and enums with data, `match`, generics (`List<T>`, `Map<K, V>`), `String` and `str`,
`Box` for trees, typed errors, files, args and exit codes, hashing, sorting, modules across files, and good speed.
All of these are in stages 2 to 7. Threads are not needed. So self-hosting can start after stage 7.

### 9.2 Order of rewriting

Each part is rewritten in OkayScript and **compared against the C++ part on the same inputs** before it replaces
it:

| Step | Part | Compared by |
|---|---|---|
| 1 | Lexer | the token stream (kind, text, line, column) of every test file |
| 2 | Parser | `Dump()` S-expressions of every test file (the C++ parser already prints them) |
| 3 | Checker | the diagnostics (code, line, column, message) of every test, good and bad |
| 4 | Lowering | the IR text (`printModule`) of every test program |
| 5 | OkayCodegen (optimizer, x86-64, ELF, linker) | byte-identical objects and executables |

**Status (2026-12-03):** step 1 done (section 27): `okayscript/native/selfhost/lexer.okay` gives the same tokens and
errors as the C++ on every repository file and 60,000 random inputs (11 to 23 times slower); it is not in the bootstrap
yet. Step 2 next.

Steps 1 to 4 can use the C++ OkayCodegen through `extern "C"` while the back end is still C++. Step 5 makes the
OkayScript back end the one back end: okay-cc then calls it through the C interface instead of its C++ copy, so there
are never two back ends (rule 19d). That is a decision for the owner (section 12).

### 9.3 The bootstrap chain and its test

```
stage0 = the C++ compiler (built with g++ / MinGW)
stage1 = OkayScript compiler sources, compiled by stage0
stage2 = the same sources, compiled by stage1
stage3 = the same sources, compiled by stage2
```

**Proof:** stage2 and stage3 are byte-identical files, and the full native test set passes with stage2. This needs
deterministic output (no addresses, times or hash-table order in what is written), which stage 1's "same bytes"
test already starts to guarantee. After the proof the C++ front end is frozen. It stays buildable as the way to
bootstrap from source until the owner decides to drop it (default: keep it frozen, see section 12).

---

## 10. Tooling

| Tool | Plan | Builds on |
|---|---|---|
| CLI | One command `okayscript`: `run`, `build`, `check`, `test`, `fmt`, `doc`, `migrate`, `pkg`, `debug`, `lsp`. A plain `okayscript file.okay` keeps running scripts as today. | `cli/main.cpp` |
| Debugger | `okayscript debug`: breakpoints, stepping, locals, stack, on our DWARF; `ptrace` on Linux, the Windows debugging API on Windows. One debug protocol for the VM debugger (#1517's `Debug.hpp`) and native code, so the Script Editor has one debugger panel. | #1517 `Debug.hpp`, DWARF from stage 12 |
| Profiler | `okayscript profile`: a timer signal samples the program counter and walks frame pointers; results by function and line. Linux first, Windows through a sampling thread. | frame pointers, DWARF lines |
| Package manager | `okayscript pkg`. The manifest is itself a module file (`package.okay`, constants only), so there is no new file format. Packages are hosted on our Supabase project (rule 19b: nothing public on GitHub); a lock file pins versions and SHA-256 sums; signatures use libsodium (rule 18). | Supabase storage |
| Build | `okayscript build` follows `import`s itself (no build file for pure OkayScript). Mixed C, C++ and OkayScript projects use okay-build with an `okayscript` action. Not a second build system. | okay-build |
| Language server | `okayscript lsp` over the checker: errors as you type, completion, go to definition, rename, hover types. The Script Editor's completion (#1517's `Complete.cpp`) moves onto the checker for module files instead of growing a second one. **Done 2026-12-03 except rename** (section 31): diagnostics, hover, definition, completion, document symbols; script files use `Complete.cpp` and `ValidateSource`. | Checker (`Frontend.hpp`), `Complete.cpp` |
| Editor | The engine's Script Editor (module files get checker errors and completion); the LSP for other editors. **VS Code extension 2026-12-03** (section 31, `tools/okayscript-vscode/`, unverified in VS Code). | Script Editor |
| Formatter | `okayscript fmt`, one fixed style, on the syntax tree. | Parser |
| Docs | `okayscript doc` writes internal reference pages from `///` comments (rule 5: internal use). **Done 2026-12-08** (section 114), with `okayscript test` and okay.test. | Checker |

---

## 11. Stages and exit tests

Each stage is one batch (rule 9) on the coordinator's `work` branch. "Done" means its exit test passed and was
reported with the command and its output (rule 4). Programs in exit tests check standard output, standard error and
the exit code. Native tests run on Linux x86-64 here; Windows ones on Windows CI.

| # | Stage | What is built | Exit test |
|---|---|---|---|
| 0 | Inspection and design | This note | Note reviewed; feature map row; `branch_lint`, `gen_feature_map --validate` clean |
| 1 | **OkayCodegen extracted** | `tools/okaycodegen/` with `ir/`, `x64/`, `obj/`, `link/` moved out of okay-cc as in 6.3 steps 1 to 6; source positions on `Inst`; System V details behind the ABI interface; `codegen.cpp` deleted | `tools/okaycc/build.sh` passes; every okay-cc test program's object and executable SHA-256 is the same as before the move; `dup_lint` passes; no file of the back end is left in `tools/okaycc/src`  **Done 2026-12-02** (section 14): every okay-cc suite as before (cppdiff's 2 known failures, no new one); 1,112 object, executable and link SHA-256 values identical; `dup_lint` clean. |
| 2 | **First native programs** | `module` files; types `i8`..`i64`, `u8`..`u64`, `bool`; functions, parameters, returns, recursion; locals, `var` inference; `if`/`else`, `while`, `return`; arithmetic, comparisons, `&&`/`||`; structs by value (fields, literals, pass, return, copy); `unsafe` with `ptr<T>`, `&`, `*`, `p[i]`; `okay.arch.linux_x64` `Syscall1..6` and `print` for integers and `str` literals over `write`; `exit` code from `main`; x86-64 ELF static executables through OkayCodegen | 30 programs compiled and run, output and exit codes match; 15 bad programs give the expected error code, line and column; no C library and no engine in the link (the link map lists only our objects); all existing `okayscript_lang_*` and CLI tests unchanged  **Done 2026-12-02** (section 15): 42 programs and 25 bad programs pass (also without the optimizer and under ASan/UBSan); every executable is a static ELF with no interpreter, no dynamic section and only our own code in its map; the 9 `okayscript_lang_*` programs and the 40 CLI cases unchanged. Code in `okayscript/native/` and `okayscript/okay/core.okay`, outside `okayscript/src` until #1517 merges (15.2). |
| 3 (3a done, section 16; 3b done, section 19) | Control, arrays, panics | `for`, `foreach` over arrays, `break`/`continue`, `switch` on integers, `const`, globals, `T[N]` and `T[]` with bounds checks, `f32`/`f64`, `char`, `str` methods, multi-file modules and `import`, debug overflow checks, panic with stack trace (DWARF `.debug_line`) | 40 more programs; 10 panic programs print the expected message and `at file:line:col` frames and exit 70 |
| 4 | Generics, interfaces, enums | generic functions and structs (monomorphized), interfaces with static and dynamic dispatch, `extend`, enums with data, `match` with coverage check, `T?` with `??`/`?.`/`is` | 40 programs, including one generic used with 5 types; 20 bad programs (missing case, unmet constraint, wrong dispatch) with exact diagnostics |
| 5 | Ownership and the heap | moves and use-after-move errors, `own`/`ref` parameters, exclusive change, `foreach` borrow, `Cleanup`, `Box<T>`, allocator through `extern "C"` to okay-cc's `alloc.c`, `List<T>`, `Map<K, V>`, `String` in the library (`okay`) | 40 programs end with zero live blocks (debug allocator report); 30 bad programs, one per safety rule (escape, double borrow, use after move...), rejected with the right code |
| 6 | Errors | `throws`, `throw`, `try` expression, `try`/`catch` blocks, `catch` default; two-result calls in the IR | 25 programs including errors passed up 5 calls with `Cleanup` on every level (zero live blocks); unhandled-error programs rejected |
| 7 | Standard library I | `okay.text` (formatting, parsing), `okay.io`, `okay.fs`, `okay.os` (args, env, time, process exit), `class` with reference counts and `weak` | a word-count, a file-copy and a JSON pretty-printer written in OkayScript give the same output as the same programs run by the VM on 20 inputs; leak report clean |
| 8 | Windows x64 | Windows x64 ABI in `x64/`, COFF from OkayCodegen, PE through OkayLink, `okay.os` on `kernel32` | the whole native test set runs on Windows CI with the same outputs |
| 9 | C interop and libraries | `extern "C"`, `export "C"`, `@c_layout`, static archives, `.so`/`.dll` | an OkayScript program calls okay-cc-compiled C; a C program calls an OkayScript static library and a shared one; struct layouts match okay-cc's on 20 cases |
| 10 | Threads | `spawn`, `Join`, `Atomic<T>`, `Mutex<T>`, `Channel<T>`, Transferable/Shareable checks, atomic IR ops | 15 programs (counters, pipelines) give exact results over 1,000 runs; 15 bad programs (sharing a `class`, sending a borrow) rejected  **Done 2026-12-03** (section 30): 16 programs exact over 1,000 runs on linux-x64, windows-x64 (stand-ins) and linux-arm64 (simulator, 1,000 seeds); 17 bad programs rejected; real Windows and ARM64 runs go through the okaycodegen-run workflow. `class` is not in the language yet, so its check waits on stage 7. |
| 11 | Optimizer | SSA, constant propagation, inlining, loop-invariant code motion, bounds-check removal, float registers | all tests give identical output at `-O0` and `-O2`; 10 benchmarks recorded against the VM and against g++ `-O2` (g++ is already on the machine)  **Part A (the integer optimizer) done 2026-12-02** (section 25); bounds-check removal, float registers and the benchmark set are not. |
| 12 | Debug and tools | DWARF types and variables, `okayscript debug`, `profile`, `lsp`, `fmt`, `migrate` | debugger tests (break, step, print locals) on 10 programs; LSP request/response tests; `migrate` turns 10 old scripts into module files that compile and print the same |
| 13 | ARM64 | `arm64/` encoder (from the Arm Architecture Reference Manual, encodings checked against its tables), AAPCS64, ELF AArch64 relocations, `okay.arch.linux_arm64` | the whole native test set on a GitHub ARM64 Linux runner with the same outputs |
| 14 | Async and networking | `async`/`await` state machines, executor, `epoll` and IOCP, `okay.net` TCP/UDP | an echo server and client in OkayScript pass 1,000 round trips; timers fire in order |
| 15 | Self-hosting, engine native | the compiler rewritten in OkayScript (9.2 order); engine module scripts compiled to `GameScripts.dll` | stage2 and stage3 compilers byte-identical; full test set passes with stage2; one example game runs with native scripts and prints the same log as with the VM |

Self-hosting is the end of the list but starts early: from stage 7, each new part of the OkayScript compiler is a
real test program (the lexer port after stage 7, the parser after stage 7 too).

---

## 12. Risks, decisions for the owner, and IP

### 12.1 Risks

| Risk | What we do |
|---|---|
| The size of the work (a language, a compiler, a library) | Small stages, each with a hard exit test; no stage is "done" untested |
| Collisions with PR #1517 in `okayscript/` | Stage 1 stays in `tools/`; stage 2 stays in new files under `okayscript/native/` and `okayscript/okay/` and moves into `okayscript/src` after #1517 is merged (15.2) |
| Type-first syntax with generics is harder to parse | The parser tries a type and backs up; tests cover `a < b > c` and `List<List<i32>>` |
| okay-cc's IR has x86-64 System V details in it | Stage 1 moves them behind an ABI interface with a same-bytes test |
| okay-ms is claimed; Windows needs OkayLink | Stage 8 waits for or coordinates with that claim on #422 |
| Borrow rules too strict for some code | `class`, handles and indexes cover the common cases; collected cases go into the stage 5 tests |
| Deterministic output for the bootstrap test | Ordered containers keyed by names, no addresses in output; checked from stage 1 |
| ARM64 cannot run here | Test on GitHub's ARM64 runners; no emulator (rule 19a) |
| Two typed OkayScript checkers until stage 15 (`okayscript-next` and the new one) | `okayscript-next` gets no new features; the retire decision is listed below |

### 12.2 Decisions for the owner (with the default picked)

| Decision | Default picked |
|---|---|
| How a file opts in | A `module` line at the top; old scripts unchanged |
| Memory model | One owner per value, borrows for the length of a call, reference-counted `class`, `unsafe` for raw pointers |
| Integer overflow | Panic in debug builds, wrap in release builds |
| Shared IR | okay-cc's IR, improved in place, in `tools/okaycodegen/` |
| Where the encoder comes from (infrastructure plan J1) | okay-cc, not okay-ms (okay-ms joins when its claim is free) |
| Native compiler in CMake, CI, releases | No, until the owner says (rule 24a); the checker is in `okayscript_lang` and CMake |
| First native target | Linux x86-64 ELF (testable here and on Ubuntu CI); Windows x64 is stage 8 although Windows is the only release platform (rule 14) |
| Allocator | okay-cc's `alloc.c` through `extern "C"` until an OkayScript one replaces it for both |
| JIT | None for now |
| Panics | End the process (exit 70); per-thread panics decided in stage 10 |
| Dropping C++ after self-hosting | Keep the C++ front end frozen as the bootstrap path |
| The back end after self-hosting | The OkayScript back end becomes the only one; okay-cc calls it through the C interface |
| `okayscript-next` | Retired at stage 15 after its tests pass as module files |
| Cryptography in the library (`okay`) | libsodium through C interop (rule 18) |
| Packages hosted where | Our Supabase project (rule 19b) |

### 12.3 What each part is written from, and IP

- **Language design:** general ideas that appear in many languages, textbooks and papers (static types, type
  inference, monomorphization, interfaces with vtables, ownership and moves, value semantics with non-escaping
  references, errors as return values, state-machine async, data-race freedom by type capabilities). No other
  language's grammar, reference text, compiler code or standard library code is copied. Today's OkayScript syntax is
  the starting point.
- **x86-64:** Intel 64 and IA-32 Architectures Software Developer's Manual, AMD64 Architecture Programmer's Manual,
  System V AMD64 psABI, Microsoft's public x64 calling convention documentation.
- **ARM64:** Arm Architecture Reference Manual for A-profile, Procedure Call Standard for the Arm 64-bit Architecture
  (AAPCS64), ELF for the Arm 64-bit Architecture.
- **Object formats and linking:** System V ELF gABI, Microsoft PE/COFF specification, Apple's public Mach-O
  documentation, the `ar` archive layout.
- **Debug info:** DWARF Debugging Information Format version 5.
- **OS interfaces:** Linux man pages and the documented system call ABI (system call numbers are interface facts, the
  same source okay-cc's `lib/` uses), Microsoft's public Win32 API documentation.
- **Possible IP conflicts:**
  - Trademarks: other languages' names (Rust, C#, Swift, Go and so on) are their owners' trademarks; they are never
    used in OkayScript's names, commands, file formats or user-facing text. "OkayScript" itself has not been checked
    for existing trademarks (owner's call).
  - Syntax: keywords and short syntax forms are not protected by copyright, but copying a whole grammar would look
    derivative; ours is an evolution of OkayScript's own grammar and the new words were chosen to say what they do
    (section 1.3).
  - Patents: none known for these general compiler techniques; no patent search was done.
  - Cryptography: stays libsodium (rule 18).
  - Otherwise none found.

---

## 13. Stage 0 report (2026-12-02)

What was run for this note, on Linux x86-64 in the worktree, no engine build:

- `okayscript/`: the 9 library sources, the CLI and `okayscript/tests/test_vm.cpp` compiled by hand with g++ `-O1`;
  `test_vm`: `503 checks, 0 failures`. The typing probe in A.1 printed `7`, `16777216`, `16777217`, `2`.
- `tools/okaycc/build.sh` (`-O0`): lexer 69, preproc 77, parser 18, typecheck 32, ir 7, codegen 88, elf 70, diff 53
  passed, 0 failed; cppdiff 484 passed, **2 failed**: `tests/test_chat_json.cpp` and `tests/test_blocks_privacy.cpp`, both
  `engine/include/okay/Platform/NativeFetch.hpp:259:66: error: struct has no field 'concat'` (okay-cc cannot compile that
  engine header yet; not caused by this note). The script stops there, so test_link, test_libc, test_var and test_coff
  did not run. Stage 1's "same bytes" baseline must be taken with these two known failures listed.

Not run: the CMake build, the engine, any Windows build, okay-ms, okay-build.

---

## 14. Stage 1 report (2026-12-02): OkayCodegen extracted

**Name.** The back end is **OkayCodegen** ("Compiler Back End" in the registry, feature map 41.16 and part 41.16.6),
home `tools/okaycodegen/`, namespace `okaycodegen`, not "OkayBackend": that name is the online services layer
(17.19), and rule 19e allows one system per name.

**What moved where** (moved with `git mv` where the file stayed whole; nothing left behind in `tools/okaycc/src`):

| Was (okay-cc) | Now (OkayCodegen) |
|---|---|
| `src/ir.hpp`, `src/ir.cpp` (less `lowerSource`, `irText`, which stay in okay-cc's `lower.hpp`/`lower.cpp`) | `ir/ir.hpp`, `ir/ir.cpp` |
| `src/elf.cpp`: the encoder | `x64/encode.hpp`, `x64/encode.cpp` |
| `src/elf.cpp`: selection per IR op, prologue and epilogue | `x64/select.hpp`, `x64/select.cpp` |
| `src/elf.cpp`: the layout of the globals | `obj/image.hpp`, `obj/image.cpp` (`Image`, `layoutData`) |
| `src/elf.cpp`: the ELF64 object and executable writers | `obj/elf.hpp`, `obj/elf.cpp` |
| `src/elf.cpp`: `compileToObject`/`compileToElf`'s back half and the start code | `x64/linux_elf.hpp`, `x64/linux_elf.cpp` (okay-cc keeps the front half in `src/compile.cpp`) |
| `src/coff.*` | `obj/coff.*` |
| `src/link.*` | `link/link.*` (`okay-ld` is still built from okay-cc's `src/ldmain.cpp`) |
| `tests/test_coff.cpp` | `tests/test_coff.cpp` |
| System V rules in `src/lower.cpp` (6 and 8 registers, aggregates over 16 bytes, `va_list` layout, the save area) | `ir/abi.hpp` (the `CallConv` interface), `x64/abi_sysv.*` |
| `src/codegen.cpp`, `src/codegen.hpp` (the AT&T text generator) | deleted; `x64/listing.*` prints a listing from the encoder's own notes |

**Improvements made in this stage (only those 6.2 and 6.3 put here):** a source position (`SrcPos`: file index,
line, column) on every `Inst`, filled by okay-cc's lowering from the innermost expression or statement and printed by
`printModule(m, true)`; calls and functions name their arguments by class (`args`, `memArgs`, `fpArgs`, `fpWidths`,
`variadic`; `fpParams`, `varIntNamed`, `varFpNamed`) instead of the x86-64 names, and the lowering asks the target's
`CallConv` where each one goes; `okay-cc --asm` prints the listing (Intel syntax, offset, bytes; not assembler input).
Not done here, as planned: Windows x64 and AAPCS64 behind `CallConv` (stages 8, 13); okay-ms's encoder, COFF writer
and OkayLink (6.3 step 7, claimed elsewhere; listed in `docs/engine/shared_code.md`).

**Tests, before and after** (`tools/okaycc/build.sh` at `-O0`; test_link, test_libc and test_var run by hand
because the script stops at cppdiff):

| Suite | Before | After |
|---|---|---|
| lexer, preproc, parser, typecheck, ir | 69, 77, 18, 32, 7 passed | the same |
| codegen | 88 passed (gcc assembled codegen.cpp's text) | 18 passed: it now runs our own executables and reads the listing; the 17 programs test_elf also runs and the loop over `tests/progs` (test_elf and test_diff run every one) were dropped |
| elf, diff | 70, 53 passed | the same |
| cppdiff | 484 passed, 2 failed (`test_chat_json`, `test_blocks_privacy`: `NativeFetch.hpp:259:66: struct has no field 'concat'`) | the same 484 and the same 2 failures, same message |
| link, libc, var | 2, 1, 1 passed | the same |
| coff | 1 passed (okay-cc) | 1 passed (OkayCodegen) |
| plan check | passed | passed |
| OkayCodegen's own (`tools/okaycodegen/build.sh`) | none | encode 40, objfile 20, abi 12, ir 4, coff 1 passed |

**Same bytes:** `tools/okaycodegen/tests/same_bytes.sh` compiles every okay-cc test program (`tests/progs*`,
`lib/*.c`, the engine files test_cppdiff uses) to an object and an executable through the command line and links the
multi-file programs: 584 objects, 513 executables (38 by `--elf`, 475 linked with our C library) and 15 multi-file
links, 1,112 SHA-256 values (4 programs are refused before and after: the two cppdiff failures and the two
`progs_cpp_err` programs). The list from the okay-cc before the move and the list from the final code are byte for
byte the same. One program, `datetime42.cpp`, prints `__DATE__` and `__TIME__`, so its bytes change every second; the
script compiles a copy with fixed strings in their place (checked stable across runs). `okay-cc --ir` text is also the
same for the 99 programs of `tests/progs` and `tests/progs_cpp`.

**Written from:** the Intel SDM vol. 2 (encodings and the listing's mnemonics), the System V AMD64 psABI 3.2.3 and
3.5.7, the System V ELF gABI, the Microsoft PE/COFF specification; the code itself is okay-cc's, moved. **IP:** none
found.

---

## 15. Stage 2 report (2026-12-02): first native programs

### 15.1 What was built

All of it is outside CMake, CI and releases (rule 24a), built by `okayscript/native/build.sh` together with OkayCodegen.
OkayCodegen itself was not changed: the lowering uses only what stage 1 offers.

| File | Job |
|---|---|
| `okayscript/native/src/ModuleAst.hpp` | The syntax tree of module files (types, expressions, statements, structs, functions) |
| `okayscript/native/src/ModuleParser.*` | The module grammar (1.4, the stage 2 part) over the tokens of OkayScript's own lexer, which it calls unchanged (`okayscript/src/Lexer.cpp`) |
| `okayscript/native/src/Check.*` | The checker: names, types, literal typing and widening (2.4), struct layout, read-only parameters (3.1 rule 3), what needs `unsafe` (3.1 rule 7), "used before set", missing `return`, constant division by zero and shifts past the width |
| `okayscript/native/src/Lower.*` | The checked tree into OkayCodegen's IR (6.2), then `optimizeModule` and `x64::elfExecutable` |
| `okayscript/native/src/Driver.cpp` | `okayscript build`, `check`, `run`; every other command line goes to the VM's `main` (`okayscript/cli/main.cpp`, compiled unchanged with its `main` renamed), so script files run exactly as before |
| `okayscript/native/src/Diag.hpp` | The error codes (15.4) |
| `okayscript/native/src/StdFiles.hpp` | The standard library files inside the compiler (build.sh writes their text into `build/gen/StdFiles.cpp`) |
| `okayscript/okay/core.okay` | The prelude, written in OkayScript: `print` for integers, `bool` and `str` over the `write` and `writev` system calls (6.5) |
| `okayscript/native/tests/` | `run/` (42 programs with `.out` and `.code`), `bad/` (25 programs with `.err`), `run_tests.sh`, `check_exe.cpp` (the static-ELF and map check, without readelf) |

A program's executable is made from one OkayCodegen `Module`: the program's functions, the prelude's, their string
literals, and OkayCodegen's start code (`_start` calls `main`, then the `exit` system call with its result). There is
no other linker input, so nothing from a C library or the engine can be in it; `--map` lists each function and data
item with the module it came from, and `check_exe` refuses anything else. `hello` is 2,917 bytes.

### 15.2 Where the code lives, and what moves after #1517

6.1 and 6.6 put the module grammar inside `okayscript/src/Parser.cpp`, the module nodes in `Ast.hpp`, the checker in
`okayscript/src/Check*.cpp` (in `okayscript_lang`, so the editor gets the diagnostics) and the subcommands in
`okayscript/cli/main.cpp`. Open PR #1517 rewrites `Lexer.cpp`, `Parser.cpp`, `Ast.hpp` and `cli/main.cpp`, so stage 2
changed none of `okayscript/src`, `okayscript/include` or `okayscript/cli` and put the new front end in
`okayscript/native/src/`. After #1517 merges, in one change:

1. `ModuleAst.hpp`'s nodes go into `Ast.hpp` beside the script nodes.
2. `ModuleParser.cpp` becomes the module grammar inside `Parser.cpp` (one parser; the copy here is deleted). It is a
   known duplicate until then (`dup-allow` in the file, row in `docs/engine/shared_code.md`). #1517's shift tokens
   replace the joining of two adjacent `<` or `>` tokens, and its `~` token brings bitwise not.
3. `Check.*` moves to `okayscript/src/Check.cpp` in `okayscript_lang` (built by CMake; it has no back-end code).
4. `build`, `check`, `run` move into `cli/main.cpp`; `check` can then ship in the CMake-built `okayscript`, while `build`
   and `run` stay in the native build until the owner allows OkayCodegen in CMake. The `-Dmain=` rename in build.sh
   goes away.

### 15.3 The language stage 2 accepts

- **File:** `module a.b` first (anything else is not a module file, OS1003); `import okay.arch.linux_x64 [as name]` (the
  only import of stage 2); then `struct`s and functions in any order (a function may call one written below it).
  Statements end at a newline or `;`; an expression goes on over a line break inside brackets, or when the next line
  starts with a binary operator other than `*`.
- **Types:** `i8 i16 i32 i64 u8 u16 u32 u64` (`isize`, `usize` are `i64`, `u64` on x86-64), `bool`, `str`, structs,
  `ptr<T>`. The old words `int long short sbyte byte uint ulong ushort` are aliases (2.1). (As accepted on
  2026-12-02. Since 2026-12-04 the names are `signed char short int long`, `unsigned char` ... `unsigned long`,
  `string_view`, and the short names are refused: section 55.)
- **Literals:** whole decimal numbers take the type the context needs (`i32` when nothing decides) and must fit it
  (OS2003); with `as`, a literal takes the target type when it fits, else `i64`. `true`, `false`. String literals are
  `str`, with `s.Length()` (`u64`) and `s.Data()` (`ptr<u8>`).
- **Functions:** `T name(T a, ...) { }`, `void name(...)`, `unsafe` functions, `public` (accepted, no meaning until
  modules span files), recursion, more than six arguments, struct arguments and results. Parameters can be read, not
  changed (3.1 rule 3: the no-word mode is a borrow to read).
- **Statements:** `var x = e`, `T x = e`, `T x` (then "used before set" is checked on every path), `=`, `+= -= *= /=
  %=`, `++`, `--`, `if`/`else`, `while`, `return`, `{ }`, `unsafe { }`, calls. A statement that does nothing (`x + 1`)
  is an error.
- **Expressions:** `+ - * / %`, `& | ^`, `<< >>`, `== != < <= > >=`, `&& || !` (short-circuit), unary `-`, `e as T`,
  `(T)e` for the primitive words, calls, fields (`a.b.c`, `f().x`), struct literals `Vec2 { x = 1, y = 2 }` (every field
  set once). Two integer operands of one signedness widen to the wider type; mixing signed and unsigned needs `as`
  (2.4). Precedence as C.
- **Structs:** values: copied on assignment and when passed or returned; fields of any stage 2 type, structs inside
  structs; laid out in order at natural alignment; a struct that contains itself is refused (OS2018).
- **`unsafe`:** `&x` (variables, fields, `*p`, `p[i]`), `*p`, `p[i]`, `p + n`, `p - n` (in elements), `as` between
  pointers and integers or two pointer types, calls of `unsafe` functions, `sys.Syscall0` .. `Syscall6` (`i64`
  arguments and result) and the constants `sys.READ`, `WRITE`, `OPEN`, `CLOSE`, `WRITEV`, `GETPID`, `EXIT`,
  `EXIT_GROUP` (Linux x86-64 system call numbers). Holding or copying a pointer needs no `unsafe`.
- **`print(x)`** writes an integer, `true`/`false` or a `str`, then a newline (`print()` only the newline). `main`
  takes nothing and returns `i32` (the exit code) or nothing (exit code 0).
- **At run time** integers wrap (two's complement), the release rule of 3.2. The debug overflow panic and the panics
  for division by zero and shifts past the width are stage 3 (its row): until then a run-time division by zero, or the
  most negative `i64` divided by -1, ends the process with SIGFPE and no message, and a shift count of the width or
  more uses the CPU's count (taken mod 64).
- **Refused with the stage that brings them** (OS2011; `for`, `foreach`, `break`, `continue`, `switch`, `const`,
  globals and arrays came in stage 3a, section 16; floats, `char`, `str` methods and imports of other files came in
  stage 3b, section 19): methods, generics, enums, `match`, `ref`/`own`,
  `String`, `throws`, `class`, `extern`.

Three of the test programs:

```
module passreturn

struct Vec2 { i32 x; i32 y }

Vec2 add(Vec2 a, Vec2 b) {
    return Vec2 { x = a.x + b.x, y = a.y + b.y }
}

void main() {
    var r = add(Vec2 { x = 1, y = 2 }, Vec2 { x = 10, y = 20 })
    print(r.x)          // 11
    print(r.y)          // 22
}
```

```
module ptrarith

struct Four { i32 a; i32 b; i32 c; i32 d }

void main() {
    var f = Four { a = 0, b = 0, c = 0, d = 0 }
    unsafe {
        ptr<i32> p = &f as ptr<i32>
        i32 i = 0
        while (i < 4) {
            p[i] = (i + 1) * 10
            i++
        }
        print(f.c)      // 30
        u32 v = 16909060
        ptr<u8> bytes = &v as ptr<u8>
        print(bytes[0]) // 4: little-endian
    }
}
```

```
module rawsys
import okay.arch.linux_x64 as sys

void main() {
    str msg = "raw write\n"
    unsafe {
        i64 n = sys.Syscall3(sys.WRITE, 1, msg.Data() as i64, msg.Length() as i64)
        print(n)                     // 10
        sys.Syscall1(sys.EXIT, 7)    // the process ends with 7
    }
}
```

### 15.4 Diagnostics

`file:line:col: error CODE: message`, then the source line and a caret (4.3). The first mistake stops the compile;
`okayscript build` and `check` then end with exit code 2.

| Code | Mistake | Code | Mistake |
|---|---|---|---|
| OS1001 | the lexer refused a character or string | OS2010 | a struct field unknown or not set |
| OS1002 | syntax: expected one thing, found another | OS2011 | not in the language yet (names the stage) |
| OS1003 | not a module file | OS2012 | operator not allowed for these types, or mixed signedness |
| OS2001 | unknown name or type | OS2013 | a statement that does nothing |
| OS2002 | wrong type | OS2014 | no `main`, or a wrong one |
| OS2003 | a literal does not fit its type | OS2015 | constant division by zero, or a shift past the width |
| OS2004 | defined twice | OS2016 | conversion not allowed with `as` |
| OS2005 | wrong number of arguments | OS2017 | a `return` value where none is allowed, or none where one is needed |
| OS2006 | a parameter changed | OS2018 | a struct contains itself |
| OS2007 | used before set | OS2019 | not assignable, or has no address |
| OS2008 | a function can end without `return` | | |
| OS2009 | needs `unsafe` | | |

### 15.5 How it is lowered

Integers, `bool` and pointers are one 64-bit virtual register, kept sign-extended (signed types) or zero-extended
(unsigned, `bool`, pointers) from their width, so OkayCodegen's 64-bit compare, divide and shift give the narrow
type's answer; after `+ - * / <<` the result is cut back to the width with a narrowing `Mov`. Structs and `str` live in
stack memory (`Local`) and travel by address: an argument is the address of a copy the caller made, a result is
written through a hidden first argument. A local whose address is taken lives in memory. `&&` and `||` branch.
`sys.SyscallN` is OkayCodegen's existing `syscall` call. These are OkayScript's own conventions between its own
functions; C's layout and calling convention are stage 9.

### 15.6 Tests, as run (Linux x86-64, g++ for the compiler itself)

- **Failing first.** The test programs, the expected files, `run_tests.sh` and `check_exe.cpp` were written before any
  compiler source. `bash okayscript/native/tests/run_tests.sh` then printed `FAIL: no compiler at ../build/okayscript`
  and exited 1. The first complete build passed every case (41 programs, 25 bad ones), so there was no partial-failure
  step to show; to prove the harness can fail, three expectations were broken in a scratch copy and it reported
  `native programs: 39 passed, 2 failed`, `bad programs: 24 passed, 1 failed`. Probing with more programs then found
  one bug, `if (c) print(1) else print(2)` on one line refused with `OS1002: expected the end of the statement, found
  'else'`; it was fixed and the probe became test program 42 (`structs_and_pressure`).
- `okayscript/native/build.sh --test`: `native programs: 42 passed, 0 failed`, `bad programs: 25 passed, 0 failed`.
  The same with `OKAYSCRIPT_BUILD_FLAGS=--no-opt` (no optimizer) and with `SAN=1` (the compiler under ASan and UBSan;
  0 sanitizer reports while compiling all 67 programs).
- The existing tests, built by hand with g++ from the same sources (CMake not run): `okayscript_lang_lexer` 50,
  `parser` 65, `interpreter` 105, `native` 41, `errors` 35, `classes` 23, `vm` 503, `bytecode` 88, `fuzz` 220 checks,
  0 failures each; the 40 `tests/okayscript_cli` cases (plain and from `.okbc`) through `run_cli_case.cmake` against
  the new `okayscript`: 40 passed; `check_no_engine.cmake`'s include check over `okayscript/`: 55 files, no engine
  includes.
- okay-cc (`tools/okaycc/build.sh`), which shares OkayCodegen (not changed in this stage): lexer 69, preproc 77, parser 18, typecheck 32, ir 7, codegen 18, elf 70, diff 53 passed, 0 failed; cppdiff 484 passed, 2 failed: the same two known failures as stages 0 and 1 (`NativeFetch.hpp:259:66: struct has no field 'concat'`), so the script stops there as before.
- Not run: the CMake build and CI, any Windows build (stage 8), `same_bytes.sh` (OkayCodegen did not change).

### 15.7 Measurements (Linux x86-64, 4 cores, the machine busy with other builds: load about 4.5)

- Compiling the 42 test programs (each with the prelude, optimizer on): 190 ms in all, about 4.5 ms each, process
  start included. Refusing the 25 bad programs: 53 ms.
- `fib(30)` (the same recursive function, prints 832040): native 9 ms (best of 5, the same with and without the
  optimizer); today's VM (`okayscript fib.okay`, a script file) 375 ms with the VM built at `-O2` and 411 ms at `-O1`
  (best of 3). About 40 times faster; both include starting the process.

### 15.8 Written from, and IP

The x86-64 Linux system call numbers and the `write`/`writev`/`exit` interfaces from the Linux man pages and the
kernel's documented x86-64 system call table; the ELF checks from the System V ELF gABI; the language rules from this
note. Everything else is our own code. OkayScript's lexer is called, not copied. **IP:** none found.


## 16. Stage 3a report (2026-12-02): control flow, arrays, panics

Stage 3 was split: 3a is this section; 3b (floats, `char`, `str` methods, multi-file modules and `import`) is
section 19. Still outside CMake, CI and releases (rule 24a). OkayCodegen was not changed.

### 16.1 What works
- **Loops:** `for (init; cond; step)` with every part optional (`for (;;)`), `break`, `continue`. `break` leaves the
  innermost loop or `switch`; `continue` goes to the innermost loop (in a `switch` with no loop it is OS2024).
  Definite assignment follows `break`/`continue`; `while (true)` and `for (;;)` with no `break` end the flow.
- **`const`** (local and module level) and **module variables**. An untyped `const N = 4` acts like a literal and takes
  the type it is used as; a typed one has that type. Both are worked out while compiling (OS2020 if not, also for a
  cycle). A name never hides a module `const` or variable (OS2004). Module variables start with a compile-time value;
  all-zero ones are bytes in the executable (the ELF has one RWX segment and no .bss).
- **`switch` on integers:** `case 1, 2:` and `default:`. **No fall-through:** each case runs only its own
  statements, then leaves the switch; an empty case is an error (OS2026) and `case 1, 2:` shares a body. Duplicate
  values or two `default`s are OS2025. Lowered as a chain of compares (no jump table).
- **Arrays `T[N]`** (values; dims are C-style: `i32[3][2]` is 3 arrays of 2), literals `[a, b]`, copy on assignment,
  at most 1 MiB per array type (OS2021; since section 56 up to 1 GiB, over 1 MiB only as a module variable).
  **Slices `T[]`** (16 bytes: pointer and length) are views made from an array
  or a range `a[lo..hi]`, `a[..hi]`, `a[lo..]`, `a[..]`; `.length` is `u64`. Slices may only be locals and parameters;
  as a field, element, module variable or result they are OS2011 (stage 5, borrows). **`foreach (x in e)`** and
  `foreach (i, x in e)` over arrays and slices; the names are read-only.
- **Panics** (always on, also with `--release`): index or range out of bounds, division and remainder by zero,
  MIN / -1, shift count of the width or more. **Debug overflow** on `+ - *`, unary `-`, `++`, `--` and the compound
  forms, off with `okayscript build --release` (wraps). A panic writes `panic: <msg>` and `  at <file>:<line>:<col>`
  (the operator token) to stderr and exits 70.
- **One frame only.** There is no stack walk and no DWARF: the "at" line is the check's own position. The multi-frame
  trace and `.debug_line` are not done.

### 16.2 How a panic is built
Each check has a read-only record (message pointer and length, file pointer and length, line, column, kind). On failure
the check jumps to a cold block that calls the prelude's `PanicSite(ptr<u64> site, i64 a, i64 b, i64 c)`, which
formats the message (the kind's low 4 bits select its shape: 1 index, 2 range, 5 shift; bits 16/32/64 mark a, b, c
unsigned), writes to fd 2 and calls `exit_group(70)`. 64-bit add/sub use sign and carry tests; 64-bit multiply a 32-bit
fast path, then `r / a != b`; narrower types are narrowed and compared.

### 16.3 New error codes
OS2020 not a constant; OS2021 bad or too large array size; OS2022 constant assigned; OS2023 constant index or range out
of range (also a backwards range); OS2024 `break`/`continue` outside a loop; OS2025 duplicate `case` or `default`;
OS2026 empty `case`.

### 16.4 Tests (all run by `bash okayscript/native/build.sh --test`)
- `native programs: 73 passed, 0 failed` (old 42 plus 31 new), `panic programs: 18 passed, 0 failed` (exact stderr and
  exit 70), `bad programs: 50 passed, 0 failed` (old 25 plus 25 new). Same counts with `OKAYSCRIPT_BUILD_FLAGS=--no-opt`
  and with `SAN=1` (compiler under ASan and UBSan, 0 sanitizer reports).
- Two kinds of change to old tests, both because debug checks are now the default: ten old programs that rely on
  wrapping got a `run/NAME.flags` file with `--release` (the harness passes it to `build`); and `ints_i32` no longer
  divides MIN by -1 (that now always panics; `panic/min_divided_by_minus_one` covers it).
- **Failing first:** the new tests against the stage 2 compiler (built from the base commit): `native programs: 34
  passed, 39 failed`, `panic programs: 0 passed, 18 failed`, `bad programs: 25 passed, 22 failed` (3 more bad tests
  were added after that run). `checks_pass` and `multiply_edges` pass on the old compiler by design: they only check
  that edge values do not panic falsely.
- **Mutation:** with `BoundsCheck` made to return at once, 5 panic tests failed (`global_array_index`,
  `in_a_called_function`, `index_high`, `index_negative`, `slice_index`); restored, all green.
- Not run: CMake build and CI, any Windows build, the okaycodegen tests (not touched).

### 16.5 Written from, and IP
The x86-64 instruction manuals (overflow tricks, through OkayCodegen's existing ops), the Linux `exit_group` and `write`
interfaces, this note's language rules (sections 1 to 3), and general compiler ideas (compare-chain switch, bounds
checks). No code from other compilers. **IP:** none found.

### 16.6 Unverified and not done
Unverified: Windows, CMake/CI, panics on any machine but this Linux x86-64 one. Not done: a jump table for `switch`,
`do`-`while`, slices in structs or as
results (stage 5).

## 17. Windows x64 (stage 8 part A) report (2026-12-02)

What was built, in OkayCodegen only (`tools/okaycodegen/`): the Microsoft x64 calling convention, a Windows target
for instruction selection, COFF objects from the code generator, and PE console programs that import `kernel32.dll`.
The hook into `okayscript build --target windows` is not done (the other agent owns `okayscript/native/`).

- `x64/abi_win64.{hpp,cpp}`: `Win64CallConv`, next to `abi_sysv`. Written from Microsoft Learn's "x64 calling
  convention" pages. Four register arguments by position (rcx, rdx, r8, r9; xmm0-3), 32 bytes of shadow space, other
  arguments in 8-byte slots, structs of 1, 2, 4, 8 bytes in a register and any other size by pointer, a hidden result
  pointer in rcx. `ir/abi.hpp` got three additive virtuals with System V defaults: `aggregateByReference`,
  `aggregateResultInMemory`, `shadowBytes`.
- `x64/select.cpp`: `selectFunction(im, f, Target::Win64)` (System V stays the default; byte output for System V is
  unchanged). Win64 calls open the shadow space right before the call and pop it, the stack arguments and an alignment pad
  after it; parameters 5 and up are read at `[rbp+48+8*(i-4)]`; a function that keeps a value in rsi or rdi saves it
  (they are callee-saved on Windows, caller-saved in System V); a frame over 4 KiB touches each page.
- `obj/coff.cpp`: `writeCoffObject(Image)`, the COFF twin of `writeElfObject`. `x64/windows_coff.cpp`: module to COFF.
- `obj/pe.{hpp,cpp}`: `linkPe`, a thin call into okay-link's linker (`okayms::read_coff`, `okayms::link_executable`).
  OkayCodegen has NO PE writer of its own: the DOS stub, headers, sections, import directory and call thunks are
  okay-link's (`tools/okayms/src/link.cpp`). Nothing in `tools/okayms/` changed.
- `x64/windows_pe.cpp`: `peExecutable(module)`: adds `entry` (calls `main`, then `ExitProcess`), and the runtime
  functions `__okay_write` (GetStdHandle, WriteFile) and `__okay_print_i64`, written in IR; imports GetStdHandle,
  WriteFile, ExitProcess from `kernel32.dll`; console subsystem.
- `ir/build.hpp`: small helpers to write IR by hand (used by the runtime and the tests).
- `build.sh` builds the Windows files into `build/obj_win` (they need okay-ms's headers and objects), not `build/obj`,
  because okay-cc links every `build/obj/*.o`. `okayscript/native/build.sh` lists OkayCodegen sources one by one and
  still links: `select.cpp` needs no object from `abi_win64.cpp` (the constants are in the header).

Tests (`bash tools/okaycodegen/build.sh`): the old five suites (77 checks) plus `test_win64_abi` 32, `test_win64_pe` 42,
`test_win64_programs` 10, `test_win64_exec` 23. `test_win64_exec` RUNS the Win64 machine code here: g++ on x86-64 Linux
can call and be called with the Microsoft convention (`ms_abi`), so fib(20), five-parameter calls, a six-argument call
out (stack alignment), rsi/rdi preservation and the three programs (exit 42, `5050`, `6765`) are run with only
`WriteFile` replaced. The PE files themselves have been checked only for structure (and by `okay-pedump`), not run.
**Run on Windows (2026-12-02).** The `okaycodegen-run` workflow runs the three programs on a GitHub Windows runner. The
first run found a real bug: Windows refused every program ("not a valid Win32 application") because the COFF object
always had `.rdata` and `.data`, empty or not, and okay-link made image sections of size 0 from them, which leaves a gap
in the section addresses. `writeCoffObject` now leaves out a section with no bytes, relocations or symbols, and
`test_win64_pe` checks the loader's layout rules (no empty section, sections back to back, SizeOfImage at the end; it
failed for all three programs before the fix). After the fix, on Windows: `exit42.exe` exits 42, `sum100.exe` prints
`5050\n`, `fib20.exe` prints `6765\n`.

Not done, and what the hook needs: (1) the IR does not carry argument positions, so a call or function that mixes integer
and float arguments is refused with a reason (`im.bad`), as are variadic functions and the System V built-ins
(setjmp, atomics, syscall); the front end must fill the positional `args`/`fpArgs` for that. (2) No `.pdata` unwind
data: stack unwinding and C++ or structured exceptions through generated code do not work. (3) Weak symbols are written as
ordinary ones. (4) Hooking `okayscript build --target windows`: add `abi_win64.cpp`, `windows_coff.cpp`, `obj/coff.cpp`
to its source list, call `x64::peExecutable` (or `coffObject` and `linkPe`), compile the okayms linker files the way
`build.sh` does, and write `okay.os` on `kernel32` instead of Linux system calls. (5) A Windows CI run of the programs
(proposed in the stage 8 report message).

Written from: Microsoft Learn (x64 calling convention, x64 stack usage, PE Format), the Intel SDM encodings (`test
[rsp], rax`), the Win32 documentation of GetStdHandle, WriteFile, ExitProcess. IP: none found.

## 18. ARM64 (stage 13 part A) report (2026-12-02)

- **What exists:** `tools/okaycodegen/arm64/`: `encode` (A64 encoder: data processing, loads and stores, pairs,
  exclusives, branches, ADR/ADRP, scalar floating point, SVC), `abi_aapcs64` (AAPCS64 behind `CallConv`: x0-x7,
  v0-v7, a value that goes to the stack stops later arguments of its class using registers, large structs by
  address, x8 for a struct result), `select` (every IR operation the x64 selector supports, the same plan: slots
  below the frame pointer, `assignRegs` homes x19-x23 and x9-x14, calls, setjmp/longjmp, the `__okay_atomic_*`
  helpers as exclusive loops, the `syscall` helper with x8) and `linux_elf` (`elfObject`, `elfExecutable`).
  Shared code was extended, not copied: `Image::arch`, the AArch64 fix kinds, `dataAlign` and
  `addFunctionSymbol` in `obj/image`, `resolveLocal`/`resolveAll`/the ELF writers take the machine in `obj/elf`
  (EM_AARCH64 183, R_AARCH64 types 257, 275, 277, 278, 282-286), and `CallConv` got two defaulted virtuals.
- **Tests (`bash tools/okaycodegen/build.sh --test`):** the old ones are unchanged (encode 40, objfile 20, abi 12,
  ir 4, coff 1); new: `test_arm64_encode` 153, `test_arm64_abi` 20, `test_arm64_elf` 42, `test_arm64_programs` 11.
  The programs test builds exit-42, sum-and-print and fib(20) plus a self-checking program (89 checks, one per IR
  operation), writes them as AArch64 executables to a temp folder (`OKAY_ARM64_OUT`) and runs them in
  `tests/arm64_sim.hpp`, a small interpreter of ours written from the manual.
- **Run on hardware (2026-12-02).** The `okaycodegen-run` workflow (`.github/workflows/okaycodegen-run.yml`) runs the
  four programs on a GitHub ARM64 Linux runner (`uname -m`: aarch64): exit-42 exits 42, sum-and-print prints `5050`,
  fib(20) exits 109 (6765 & 255), the 89-check program prints `PASS` and exits 0. The same results as the
  interpreter, so the encoder and the interpreter do not share a misreading on what these programs use.
- **Not done:** no front end targets it (the native OkayScript compiler is another change); a linker for AArch64
  objects (`link/`) and a listing; homogeneous floating-point aggregates and 16-byte-aligned arguments; logical
  (bitmask) immediates; `__okay_cpuid` and `__okay_xgetbv` are refused (x86 only); Apple and Windows ARM64 variants.
- **Written from:** the Arm Architecture Reference Manual for A-profile (A64 encodings), AAPCS64, ELF for the Arm
  64-bit Architecture, the Linux arm64 system call numbers (exit 93, write 64, rt_sigreturn 139). IP: none found.
---

### 18.1 okay-cc on ARM64 (2026-12-02)

- **What exists now:** `okay-cc --target arm64 --obj|--elf out file.c` (`--target x86-64` is the default and writes the
  same bytes as before). One switch, `okaycc::setTarget` (`tools/okaycc/src/target.hpp`), is read by three places: the
  preprocessor (defines `__aarch64__` and `__AARCH64EL__` instead of `__x86_64__`), the lowering (`cc_` is
  `arm64::aapcs64()` instead of `x64::sysv()`; the `va_list` of AAPCS64 is lowered by `lowerVaNegative`: `gr_top`, `vr_top`
  and the negative `gr_offs`/`vr_offs`) and `compile.cpp` (`arm64::elfObject` / `elfExecutable`). `include/stdarg.h` has the
  32-byte AAPCS64 `va_list` under `#ifdef __aarch64__`. `--asm` has no AArch64 listing yet and says so.
- **The C library** (`tools/okaycc/lib/*.c`): the system call numbers are names from `include/__okay_sysnum.h` (x86-64
  numbers on x86-64, the numbers of the kernel's generic system call table on AArch64: read 63, write 64, brk 214,
  mmap 222, clock_gettime 113, ...). The generated x86-64 code is unchanged. setjmp, longjmp, the atomics and the
  `syscall` helper are intrinsics of the back end, so they needed no library code. The calls the generic table has no
  number for (open, stat, lstat, fstat, pipe, poll, select, fork, pause, unlink, rmdir, mkdir, rename, readlink, access,
  chmod, symlink) go through one set of functions in `lib/sys.c`, `__okay_sys_*`, used by the rest of the library and by
  `<filesystem>`: on AArch64 they are the `*at` forms with `AT_FDCWD`, `ppoll`, `pselect6`, `clone(SIGCHLD)` and `statx`
  written out in the x86-64 `struct stat` layout of `include/sys/stat.h`; the four open flags whose values differ are
  moved. `getenv` reads `/proc/self/environ` with `openat`. `lib/signal.c` is unchanged: the AArch64 kernel's
  `struct sigaction` has the restorer field too, because its uapi `signal.h` defines `SA_RESTORER` (read from the
  kernel's headers as documented; unverified on hardware).
- **The linker** (`link/link.cpp`, the one linker): objects of either machine (not mixed); on AArch64 the relocations
  `ABS64`, `PREL32`, `CONDBR19`, `JUMP26`, `CALL26`, `ADR_PREL_PG_HI21`, `ADD_ABS_LO12_NC` and `LDST8/16/32/64/128_ABS_LO12_NC`
  (range and alignment checked), a start stub written with the AArch64 encoder (argc, argv, envp, `__okay_init_*`,
  `main`, `__okay_fini_*`, exit 93), `EM_AARCH64` and a 64 KiB `p_align`.
- **Bugs found and fixed on the way:** (1) exceptions: the try record (`parser.cpp`, `ehRecordDecl`) held 8 longs for the
  saved registers, enough for x86-64's setjmp but not AArch64's 14: a `try` overwrote the stack above it. It is 20 longs
  on AArch64. (2) the lowering sent a struct result's address in x0 and counted no register for it, so the first
  argument also went to x0; AAPCS64 says x8, which the IR cannot carry, so the address is x0 on AArch64 (counted as one
  register, like System V): only a call into code not made by okay-cc would notice.
- **Tests:** `tools/okaycc/tests/test_arm64.cpp` (in `build.sh`) builds and links the programs of `tests/progs` (the ones
  `test_diff` runs), the multi-file sets of `test_link`, `libc/use.c` and `var/main.c` for AArch64, runs each in
  OkayCodegen's AArch64 interpreter and compares exit code and output with the same program built for x86-64 and run
  natively. `OKAY_ARM64_CPP=1` adds the C++ programs of `test_cppdiff`. `tools/okaycodegen/tests/test_arm64_link.cpp`
  tests the linker alone. The interpreter learnt brk, mmap, mprotect, munmap, getpid, read, close and openat (no files).
- **Round 2 (2026-12-03): the C++ programs in the interpreter.** `okaycodegen-run`'s step (`OKAY_ARM64_CPP=1`) failed
  with 22 programs that differed and 4 the interpreter could not run. None was a code generation bug. Three causes:
  (1) the AArch64 C library had no open, stat, pipe, fork, unlink, ... (they were ENOSYS, see above), and `<filesystem>`
  and `<random>` called x86-64 system call numbers directly (on AArch64, 4 is epoll_create1 and 318 nothing): wrong on
  real hardware too; fixed as above. (2) The interpreter was a model with no files, environment, clock, sockets, child
  processes or signals. `test_arm64` now runs each AArch64 program the way it runs the x86-64 one: in a child process
  with this process's environment and standard output to a file, its system calls done by this machine's kernel
  through `tools/okaycodegen/tests/arm64_host.hpp` (moved out of `okayscript/native/tests/arm64_run.cpp`, which uses it
  too, and extended with lseek, fcntl, statfs, uname, getrandom, the `*at` calls, ppoll, pselect6, sockets, inotify,
  kill of its own children, ...). Signals a program sends itself are modelled in `arm64_sim.hpp` as Linux delivers them
  (rt_sigaction, rt_sigprocmask, kill and tgkill to itself, rt_sigtimedwait of a pending signal, the handler frame and
  rt_sigreturn, a default action that ends the program); signals from outside the program are not. (3) One program is
  just slow: `std_strtod43` takes 0.82e9 steps, so the limit is 2e9 (the test is built with `-O2`; the whole step takes
  about 10 minutes here). Result: 511 programs, 510 built (`std_asm40` is x86 assembly), 509 matched the x86-64 run, 0
  differ, 0 not run, and one is listed as not comparable (`std_posix39` prints `uname`'s machine, which the hook answers
  as an ARM64 machine would, `aarch64`). `OKAY_ARM64_ONLY=<name>,...` runs only the named programs.
- **Hardware:** `okaycodegen-run` writes these executables on the Linux job (`OKAYCC_ONLY=arm64 bash tools/okaycc/build.sh`
  with `OKAY_ARM64_CC_OUT`) and the ARM64 job runs each, one line per program and a total. Unverified until that run.
- **Differences from the ABI, because okay-cc has no other callers:** `char` is signed (AArch64 Linux's is unsigned),
  structs over 16 bytes travel in the stack argument area instead of by address, homogeneous floating-point aggregates
  go in integer registers.
- **Written from:** the Arm Architecture Reference Manual (A64), AAPCS64, ELF for the Arm 64-bit Architecture (relocation
  operations), the Linux generic system call table, the C standard. IP: none found.

## 19. Stage 3b report (2026-12-02): every frame, DWARF lines, floats, `char`, `str`, imports

Still outside CMake, CI and releases (rule 24a). OkayCodegen got additive changes only (`ir`, `x64`, `obj`).

### 17.1 What works
- **Panics show every frame.** `panic: message`, then `  at function (file:line:col)` for each caller, innermost
  first, at most 20, then `  ... N more frames`; exit 70. The panic routine walks the frame pointers and looks each
  return address up in a trace table the linker writes into the program (little-endian: the `_start` address, `OKTR`,
  a version, counts, then functions `{start,end,name}`, line rows `{address,file,line,col}` and file names). The names
  are the program's own; the table is read by our own checker too.
- **DWARF 5 `.debug_line`** (section 6.2 of the DWARF 5 standard) is written into every executable. Our own reader
  `tests/check_dwarf.cpp` decodes it and compares it with the trace table and with the source rows the compiler
  reports (`.rows`), for every test program. No other program (gdb, objdump, readelf) was run.
- **`f32` and `f64`:** literals (`1.5`, `2e3`; the type comes from the context, default `f64`), `+ - * /`, unary `-`,
  comparisons, `as` to and from integers and between the two floats. An integer becomes a float only with `as`; an
  `f32` widens to `f64` by itself. Float to integer truncates toward zero, saturates, and gives 0 for NaN. Division by
  zero gives infinity or NaN and does not panic. SSE2 scalar instructions; System V passes floats in xmm0..7.
  Printing is the shortest text that reads back to the same value (128-bit fixed point scaled by a generated table of
  powers of ten, after the ideas of Ryu and Schubfach; Burger and Dybvig 1996 on small bignums when that cannot decide;
  all written in `okay.core`): plain for exponents -5 to 15 (`1.0`, `0.1`, `1e16` is `1e16`), else `d.ddde-N`; `nan`, `inf`, `-inf`, `-0.0`.
- **`char`:** a 32-bit Unicode scalar value. `'a'`, `'\n'`, `'\u{1F600}'`, and multi-byte literals. `u32 as char` is
  checked (a surrogate or a value above 0x10FFFF panics with `invalid character value`; a constant is refused with
  OS2003); `u8 as char` and `char as u32` always work; other `char` conversions are OS2016. `print` writes UTF-8.
- **`str`:** `s.length` (bytes), `s[i]` (a `u8`, bounds checked), `s[a..b]` (bounds checked and must not cut a
  character: panic `string slice not on a character boundary`), `==`, `!=`, `startsWith`, `endsWith`, `find` (byte
  index or -1), and `foreach (char c in s)` with UTF-8 decoding (RFC 3629; the loop index is the byte offset).
- **Imports.** `import lib` reads `lib.okay` beside the importing file (then beside the main file, then the standard
  library embedded in the compiler: `okay.x` is `okayscript/okay/x.okay`); `import a.b as c`; a name is used as `lib.name`
  for functions, structs (types and `lib.Point { ... }` literals), constants and variables, also in array sizes and
  `case` labels. Only `public` names can be used from another file. A file's `module` line must equal the name it is
  imported by. A file imported twice is read once; every file becomes one executable, and the map file gets a
  `module NAME` line for each imported file.

### 17.2 New error codes
OS2027 module not found (names the file looked for), OS2028 import cycle (the chain, reported in the file that
closes it, at the import line), OS2029 module name does not match the import, OS2030 name is private to its module.
A second import with the same alias is OS2004. Three old messages changed wording because `char` and `str` join the
list of allowed types: `switch_on_bool`, `foreach_over_integer`, `index_not_an_array`.

### 17.3 Tests
`bash okayscript/native/build.sh --test`: 104 run programs (73 old, 31 new), 26 panic programs (18 old, 8 new), 81 bad
programs (50 old, 31 new; the float and string "not yet" ones were replaced). Before the work, with the stage 3a
compiler, the new test set gave 0 of 104 run, 0 of 26 panic and 52 of 81 bad. The run also passes with `--no-opt`.
`bash tools/okaycodegen/build.sh --test` is green.

### 17.4 Written from, and IP
Float printing: Burger and Dybvig, "Printing Floating-Point Numbers Quickly and Accurately" (1996); U. Adams, "Ryu: Fast
Float-to-String Conversion" (PLDI 2018) and R. Giulietti, "The Schubfach way to render doubles" (2020) for the idea of
the fixed-point scaling; our own code, the table made by `okayscript/native/tests/math/gen_shortest_tables.py`.
UTF-8: RFC 3629. Line table: DWARF 5 section 6.2. SSE2 encodings: Intel SDM (instruction set reference). No code,
tables or tests were taken from another project. IP conflicts: none found.

### 17.5 Unverified and not done
Unverified: Windows, CMake/CI, any machine but this Linux x86-64 one, and the DWARF section with any debugger (only our
own reader checked it). The shared lexer was not changed, so literals are re-read from the source text inside the
native parser (`FixLiterals`). Not done: floats in `switch`, `str` concatenation and `String` (stage 5), DWARF types and
variables (stage 12), package folders and search paths beyond the three places above, `import` of a name list.

## 20. Targets (2026-12-02): `okayscript build --target linux-x64 | linux-arm64 | windows-x64`

Still outside CMake, CI and releases (rule 24a). `--target` is new on `build` and `check`; without it nothing changes
(linux-x64, the same bytes as before). `run` runs linux-x64 programs only and says so for the others. A windows-x64
program's default name ends in `.exe`.

### 20.1 The design
- **One operating system interface.** The standard library keeps talking to the operating system through
  `okay.arch.linux_x64` (`sys.Syscall3(sys.WRITE, ...)`, Linux x86-64 numbers). `okayscript/native/src/Target.{hpp,cpp}`
  holds the one table (`OsCalls`): each call's name, its x86-64 number, its arm64 number and the compiler function that
  does it on Windows. The checker's `okay.arch.linux_x64` constants are read from it (no second list). On linux-x64 a call
  is the `syscall` instruction with the number as written. On the other targets the number must be known while compiling
  and be in the table, and the compiler turns it into the target's own call; anything else is error **OS2031**, which
  names the target and the call (`system call OPEN does not exist on target linux-arm64 (arm64 has only openat)`,
  `system call CLOSE is not done yet on target windows-x64 ...`, a number worked out at run time). The same programs,
  user ones that make system calls included, therefore build for every target.
- **linux-arm64:** the lowering puts the arm64 number (READ 63, WRITE 64, CLOSE 57, WRITEV 66, GETPID 172, EXIT 93,
  EXIT_GROUP 94; the kernel's generic table) in the call; OkayCodegen's arm64 selector already emits `svc #0` with x8.
  `arm64::elfExecutable(module, error, ExecutableOptions)` is new: it fills the trace table and writes DWARF
  `.debug_line` as the x86-64 writer does. The frame record at x29 is `{caller's x29, return address}`, the same chain
  the panic routine in `okay.core` walks on x86-64, so stack traces need no change.
- **windows-x64: System V inside, kernel32 at the edge.** Windows has no system calls, and OkayCodegen's Microsoft x64
  selection refuses a call that mixes integer and float arguments (the IR has no argument positions, section 17), which
  almost every OkayScript program has. So the program's own functions stay System V code
  (`x64::Target::SysVOnWindows`: the same code, plus the page-by-page stack touch Windows needs for a frame of 4 KiB or
  more), and only the calls into Windows cross conventions: `x64::peExecutable(module, error, PeOptions)` with
  `systemVInside` adds one adapter `__okay_win_<Name>` per imported function (System V arguments in rdi, rsi, rdx, rcx,
  r8, r9 moved to rcx, rdx, r8, r9 and the stack above 32 bytes of shadow space, stack 16-aligned at the call). This is
  safe both ways: Windows keeps every register System V asks a callee to keep (and more). The compiler's operating
  system layer (`okayscript/native/src/WindowsOs.cpp`, IR) does READ, WRITE, WRITEV, GETPID, EXIT and EXIT_GROUP with
  GetStdHandle, ReadFile, WriteFile, GetLastError, GetCurrentProcessId and ExitProcess: file descriptors 0, 1, 2 are
  the standard handles (others give -EBADF, a failed WriteFile -EIO, a read whose pipe writer is gone 0). The start code
  sets rbp to 0, calls `main` and gives its result to ExitProcess. The trace table is filled in for Windows too, so a
  panic on Windows prints the same trace with source lines as on Linux. The .exe imports only `kernel32.dll`, has the
  console subsystem and an 8 MiB stack (as Linux gives; `linkPe` got a stack size). No `.debug_line` on Windows (it is an
  ELF section; the trace does not need it).
- **Shared code moved, not copied:** the trace table builder left `x64/linux_elf.cpp` for `obj/image.{hpp,cpp}`
  (`kTraceGlobal`, `withTraceTable`), used by all three writers; `ExecutableOptions` moved to `obj/elf.hpp`;
  `writeElfExecutable` with extra sections takes the machine. `okayscript/native/build.sh` now reads OkayCodegen's
  source lists (`SOURCES`, `WIN_SOURCES`, `OKAYMS_SOURCES`) from `tools/okaycodegen/build.sh`, as `tools/okaybuild/build.sh`
  does, so there is one list.

### 20.2 Tests
- `bash okayscript/native/build.sh --test` runs the exit test once per target (`TARGETS=` picks fewer):
  linux-x64 natively; **linux-arm64** in OkayCodegen's AArch64 simulator (`tests/arm64_run.cpp`; the simulator got
  separate standard output and error, writev, getpid and a stack size), with `check_exe --machine arm64` and
  `check_dwarf`; **windows-x64** twice per program: built with `--windows-stand-ins` (OkayCodegen `x64::standInElf`:
  the same code, adapters, operating system layer, start code and trace table, written as a Linux ELF whose kernel32
  functions are stand-ins that check the Microsoft x64 promises: rsp 8 mod 16 on entry, the shadow space, WriteFile's
  fifth argument on the stack; a broken promise is `ud2`) and run here, and built as the real `.exe` and checked by
  `tests/check_pe.cpp` (PE32+, AMD64, console, entry in an executable section, 8 MiB stack, only `kernel32.dll` with
  exactly the imports the map lists, no C runtime). Results on 2026-12-02: every target 105 run programs, 26 panic
  programs and 85 bad programs pass (with and without `--no-opt`); new tests: `run/os_calls` (writev, a write to a
  bad file, getpid on every target) and four OS2031 programs (`bad/target_*`, with `.flags`). Changing the adapter's
  56-byte frame to 48 made the windows-x64 run fail (SIGILL from the stand-ins' alignment check), so the stand-ins do
  catch a convention mistake.
- `bash tools/okaycodegen/build.sh`: 13 suites green; `test_win64_programs` now builds `sysv_mixed.exe` (main calls
  `f(40, 2.0)`, which the Microsoft x64 selection refuses) with `systemVInside` and runs its stand-in build here (exit 42).
- `okaycodegen-run` (`.github/workflows/okaycodegen-run.yml`, now also on pushes to `okayscript/native/**` and
  `okayscript/okay/**`) builds the compiler, writes 15 OkayScript programs for each of windows-x64 and linux-arm64
  (`okayscript/native/tests/target_programs.sh`: hello, float printing, exit codes 42, 3 and 7, a raw write, imports,
  long output, deep recursion, panics with traces, also across files) and runs them on a real Windows runner and a real
  ARM64 runner, comparing the exit code, standard output and standard error byte for byte with the exit test's files.
  **Run on real machines, 2026-12-02** (`okaycodegen-run` run 46990979790, commit d3be49986): the 15 programs of
  `tests/target_programs.sh` (hello, float printing, exit codes 42, 3 and 7, a raw write, imports, long output, deep
  recursion, four panics with traces, one across files) gave the expected exit code, standard output and standard
  error byte for byte on a GitHub Windows runner and on a GitHub ARM64 Linux runner (`uname -m`: aarch64), and
  `sysv_mixed.exe` exited 42 on Windows. The other 90 run programs have run on real machines only on Linux x86-64.

  **okay-cc's executables changed by padding only.** `tests/same_bytes.sh` after this work: 1,157 of 1,191 outputs
  (all objects) the same; 34 of okay-cc's `--elf` executables differ, because the data now starts 8-aligned (the trace
  table is read in 64-bit words): the program header sizes and the data addresses move by up to 7 bytes, the code
  bytes are unchanged, and okay-cc's `diff` (53) and `cppdiff` (484 passed, the 2 known failures) suites give the
  same results (checked 2026-12-02 against the pre-targets build).

### 20.3 Not done
CLOSE and OPEN on Windows (file descriptors are not handles yet; a file system API is stage 6 `okay.os`), OPEN on
arm64 (openat), command-line arguments and the environment on Windows (`main` gets none there), `.pdata` unwind data,
Windows ARM64 and macOS targets, the console code page (WriteFile writes the UTF-8 bytes as they are; a console set to
another code page shows them wrongly, a pipe or file gets them exactly).

### 20.4 Written from, and IP
Linux system call numbers: the kernel's documented ABI tables (x86-64 `syscall_64.tbl`, generic `asm-generic/unistd.h`
used by arm64). Windows: Microsoft Learn's x64 calling convention and stack usage pages, the PE Format document and the
Win32 reference pages of GetStdHandle, ReadFile, WriteFile, GetLastError, GetCurrentProcessId and ExitProcess.
Encodings: Intel SDM vol. 2. Our own code; no code, tables or tests were taken from another project. IP conflicts:
none found (the kernel32 function names and the system call numbers are interface facts, needed to talk to the
operating systems).
## 21. C interop and the first comparative port (2026-12-02)

The owner's goal is to move OkayEngine from C++ to OkayScript a piece at a time without losing function, speed or
stability. This step builds the bridge (6.7) and ports one real engine piece next to its C++ original, compared bit for
bit. Nothing in the engine or its CMake build changed: the C++ code is still what the engine runs. Outside CMake, CI
and releases (rule 24a). **linux-x64**, and since 2026-12-03 **windows-x64 objects** (section 33: COFF objects that
MinGW links, the Microsoft x64 convention at their edge): `export "C"`/`extern "C"` on linux-arm64, or in a windows-x64
executable, is OS2040, and `--emit obj` refuses linux-arm64.

### 21.1 The language

```
extern "C" {                       // C functions defined elsewhere; calling one needs `unsafe`
    i32 host_add(i32 a, i32 b)
    void host_note(ptr<u8> text, u64 length)
}
export "C" Vec3 okay_vec_add(Vec3 a, Vec3 b) { ... }   // callable from C as `okay_vec_add`
```

- `export "C"` before a function: its symbol is its own name (not `module.name`) and it uses the C calling convention,
  also when OkayScript code calls it. `extern "C"` declares functions with no body; `extern "C" T f(...)` on one line
  works too. Only `"C"` is accepted.
- Types that may cross: integers, floats, `bool`, `ptr<T>`, and structs of those (arrays allowed inside a struct).
  `str`, slices, `char` and arrays as parameters are OS2041 (pass `ptr<u8>` and a length; `char` is a `u32`).
- `okayscript build file.okay --emit obj [-o file.o]` writes an ELF64 relocatable object. `--emit exe` is the default.
  In an object: no `main` is needed (a `main` there is an ordinary function); only `export "C"` functions are global
  symbols, everything else (the program's functions, the prelude okay.core, strings, check records, module variables) is
  local, so two OkayScript objects link into one program side by side (`tests/interop/two_modules`); an empty
  `.note.GNU-stack` section keeps the program's stack non-executable; data that holds addresses (check records) is
  writable, so a position-independent executable (g++'s default) needs no relocations in read-only memory.
- An `extern "C"` function in an executable build is OS2040 (no C library is linked into OkayScript executables).
- New codes: OS2040 `extern`/`export` used wrongly (not "C", on a struct/const/variable, a body on an extern, an extern
  in an executable, another target), OS2041 a type that cannot cross, OS2042 one C name defined twice (in two modules).

### 21.2 The calling convention (System V AMD64 ABI, AMD64 supplement 3.2.3)

`Lower.cpp`'s `PlanCCall` places every parameter and the result once, for both sides (the function's entry and every
call of it): a struct is cut into eightbytes; an eightbyte with only floats is SSE (xmm), any other INTEGER (rdi..r9 /
rax, rdx); a struct over 16 bytes, or one whose eightbytes do not all fit in the registers left, is copied into the
argument area (later arguments may still take registers); a result over 16 bytes goes through a hidden pointer in rdi
and comes back in rax. Scalars go through OkayCodegen's `SysvCallConv` (`placeInt`, `placeFp`, `placeMem`), reused,
not copied. Narrow integers and `bool` are extended again on entry and after a call, because the ABI leaves a
register's upper bits undefined. The argument area is padded to 16 bytes.

OkayCodegen got one additive IR field: `Inst::fpB` (a second result eightbyte of class SSE), so the four two-register
result shapes work: rax:rdx, xmm0:xmm1, rax:xmm0 and xmm0:rax (`x64/select.cpp` Call and Ret; `ir.cpp` keeps such a
value in its stack slot). Also `Image::noteGnuStack` and `x64::elfObject(m, error, ObjectOptions)`; okay-cc's output is
unchanged (both default off). OkayScript's own convention between its own functions is unchanged.

### 21.3 The runtime when C++ owns `main`

The prelude needs no C library and no start code, so it works inside a host's process: `print` writes with write(2)
(C's stdout buffer is separate: flush it before an OkayScript call prints, or the lines come out of order), module
variables keep their state between calls. **Panics:** an object has no trace table (it would need the executable's
`_start`), so a failed check writes `panic: <message>` and `  at <file>:<line>:<col>` (the check's own position) to
standard error and ends the whole process with exit_group(70), as an executable does. C's buffered output and C++
destructors and atexit handlers do not run. A hook the host can define (to flush or to turn a panic into an engine
error) is not done: it needs weak undefined symbols in our object writer.

### 21.4 Also added because the port needed them

- `import okay.math` (`okayscript/okay/math.okay`): compiler intrinsics `math.Sqrt` and `math.Floor` (f32 or f64) and
  `math.WrappingAdd`, `WrappingSub`, `WrappingMul` (two values of one integer type; they wrap in debug builds too, where
  `+ - *` panic on overflow, design note 3.2). Sqrt is the IR's existing `Sqrt` op (SQRTSS/SQRTSD). Floor is lowered
  to IR: a value of magnitude 2^23 (f32) / 2^52 (f64) or more, NaN and ±0 are returned as they are; otherwise truncate
  through a 64-bit integer and step down by one when that went up. Checked against the C library's floor on 2,000,000
  random bit patterns of each width (0 differ; NaN results compared as NaN). The names follow 2.x's `math.Sqrt` and
  3.2's `WrappingAdd`; they become ordinary generic functions when generics come (stage 4).
- Hexadecimal and binary literals: `0x9E3779B1`, `0b1011` (the shared lexer reads `0` and a name; the module parser
  joins them; a bad digit or a value over u64 is OS1001).
- A bug found on the way: any builtin number above `kSyscall0` was lowered as a system call; the check is now the
  exact range `kSyscall0`..`kSyscall0 + 6`.

### 21.5 The first comparative port: okay::NoiseField

- **Chosen:** `engine/include/okay/Math/Noise.hpp` (273 lines, pure, deterministic, every float path in IEEE single
  precision; tested by `TestNoise` in `tests/test_math_geometry.cpp`). **Home:** `okayscript/engine/math/noise.okay`,
  module `engine.math.noise`: `okayscript/engine/` mirrors the engine's folders for ported code until the engine
  builds OkayScript itself; the system keeps its one name and registry entry (Math), this is not a second noise system
  but the same one in the language it is moving to. The C++ header is unchanged and stays the engine's code.
- **What is ported:** Hash, Hash01, Value2/3, Perlin2/3, Simplex2/3 (the template written once with the dimension as
  a parameter), Worley2/3 (returns the 12-byte `WorleyResult` in xmm0:xmm1), Sample2/3 and the layered functions
  (fBm, ridged, turbulence; `FractalParams` by value: rdi plus xmm0). The seed is the first argument (no methods yet).
  Same operations in the same order, so the same bits; the comparison found no difference to explain.
- **Comparison test:** `tests/okayscript_compare/interop/noise_compare.cpp` links the C++ header and the OkayScript object into one
  program and calls both on 100,000 pseudo-random cases per function (seeds, coordinates with fractions, whole numbers,
  -0.0, values beside lattice lines, values up to ±500,000; octaves from -2 to 17, so both clamps run). Results:
  `hash` integers equal and `value2 value3 perlin2 perlin3 simplex2 simplex3 worley2 worley3 layer2 layer3` 0 of
  100,000 differ each (bits compared, Worley's three fields each). **Mutation check:** with `15.0` changed to
  `15.000001` in the OkayScript `Fade`, value2/3, perlin2/3 and layer2/3 reported 57,874 to 78,596 differences each.
  Inputs are kept inside C++'s defined range: a float-to-int conversion out of `int`'s range is undefined in C++ (the
  OkayScript one saturates), so the layered functions get coordinates within ±200.
- **Speed (honest):** g++ 13.3 `-O2` for the C++ (its functions inlined into the loop), OkayScript with the optimizer
  on, called through the C interface; best of 5 over the 100,000 cases, ns per call, 4 cores, load about 4:

| Function | C++ | OkayScript default | OkayScript `--release` |
|---|---|---|---|
| hash | 3.1 | 12.5 | 13.7 |
| value2 / value3 | 14.3 / 36.5 | 111.8 / 218.1 | 131.7 / 248.4 |
| perlin2 / perlin3 | 20.7 / 38.9 | 140.1 / 343.9 | 119.4 / 285.4 |
| simplex2 / simplex3 | 89.2 / 123.4 | 376.1 / 623.8 | 338.4 / 585.9 |
| worley2 / worley3 | 63.7 / 193.8 | 548.8 / 1954.2 | 439.8 / 1922.0 |
| layer2 / layer3 | 416.7 / 601.9 | 1877.5 / 3502.7 | 1528.8 / 2934.4 |

  OkayScript is **3.3 to 11 times slower**. Why: OkayCodegen keeps every float in a stack slot (no xmm register
  allocation), inlines nothing (every Fade, Lerp and Hash is a call with a frame), and the C++ side has its calls
  inlined. Until the optimizer closes this, the port is proof of correctness, not a replacement: replacing the engine's
  noise with it now would lose speed. The run-to-run spread on this busy machine was about ±30%.

### 21.6 Tests (as run, linux-x64 machine, after merging the targets work of section 20)

- `bash okayscript/native/build.sh --test`: per target linux-x64, linux-arm64, windows-x64: native programs 106 passed,
  panic programs 26 passed, bad programs 95 passed, 0 failed each; then `interop programs: 4 passed, 0 failed`
  (`tests/run_interop.sh`: `abi`, `noise_compare`, `panic_in_host`, `two_modules`, each linked by g++ `-O2` with linker
  warnings fatal). The interop programs also pass with `OKAYSCRIPT_BUILD_FLAGS=--no-opt` and `--release`, and the
  linux-x64 run/panic/bad set with `--no-opt`. New: `run/math_intrinsics`, 10 bad programs (OS2040, OS2041, OS2042,
  OS2002, OS2012, OS1001; the C ones carry `.flags` with `--target`, since the rules differ per target).
- `tests/interop/abi`: every System V class both ways: scalars of every width (u8, i8, u16, bool extended again),
  INTEGER pairs, SSE pairs (Vec3), INTEGER+SSE, SSE+INTEGER, MEMORY structs as argument and result, 8 integer and 10
  float arguments (the argument area), a struct pushed to memory after the registers ran out, calls from OkayScript into
  C++ (`extern "C"`), module state across calls. It passed on its first run.
- `bash tools/okaycodegen/build.sh --test`: all suites passed (encode 40, objfile 20, abi 12, ir 4, coff 1, win64_abi
  32, arm64 encode 153, arm64 abi 20, arm64 elf 42, arm64 programs 11, arm64 link 23, win64_pe 45, win64_programs 15,
  win64_exec 23).
- Not run: the SAN=1 build (the container restarted while it ran; not repeated, to keep memory low), CMake and CI,
  any linking with a linker other than the system's GNU ld through g++, the engine's own `TestNoise` (the C++ did not
  change).

### 21.7 Not done, and the language features still missing for more ports

Not done: `--lib`/`--shared`, a panic hook (windows-x64 objects: done in section 33; linux-arm64 objects with AAPCS64 and
`.eh_frame`: done in section 37),
calls of variadic C functions (done in section 40), function pointers across the boundary (done in section 41), `@c_layout`. Missing for the next ports (the coordinator
gave methods, generics, enums/`match` and heap collections to another agent): methods (the seed had to be an argument),
generics (the math intrinsics are per-call type rules), float math beyond Sqrt/Floor (done in section 24, compared
with <cmath> within a stated error), `const` arrays in read-only data (the gradient tables are writable module variables), inlining and xmm register
allocation in OkayCodegen (speed, 21.5).

### 21.8 Written from, and IP

The System V Application Binary Interface, AMD64 Architecture Processor Supplement (3.2.3 parameter passing and
results); the System V ELF gABI and the GNU `.note.GNU-stack` convention (an empty section named so); IEEE 754 for
floor and square root; the C++ `Noise.hpp` of this repository (our own code) for the port. g++ and the system linker
were used only to build and link the test programs. No code from other compilers or libraries. **IP:** none found.

## 22. Stage 4 and 5 report (2026-12-02): methods, enums and `match`, generics, ownership, the heap, collections

Built on the local branch `local/okayscript-stage4` (commits `00a0966ff`, `37dd2069a`, `da4906f9d`, `d9bec0d67`,
`cff1f0624`; the targets work of section 20 and the C interop of section 21 merged in). The code is in
`okayscript/native/src` (ModuleParser, Check, Lower) and `okayscript/okay` (`mem.okay`, `collections.okay`,
`text.okay`, small changes to `core.okay`). Everything below runs on linux-x64, linux-arm64 and windows-x64.

### 22.1 What works

**Methods** (1.4): functions written inside a struct. `this` is the value the method is called on: borrowed to read
(no word), to change (`ref this`) or taken (`own this`). Fields and other methods are named on their own inside a
method (`hp`, `Heal(5)`). Calls work on variables, fields, array elements, `ref` results and new values
(`MakeList().Length()`). `void Init(ref this, ...)` makes a value: `Vec2(1, 2)` is zeros, then Init; `T()` is zeros
when T allows it (OS2054 otherwise). `void Cleanup(ref this)` runs by itself (calling it by hand is OS2045).

**Parameter modes** (3.1 rule 3): `ref T x` (the caller writes `ref a`) and `own T x` (`own a`, optional), checked
both ways (OS2048). Exclusive change (rule 5, OS2049): `Swap(ref a, ref a)` is refused, `Swap(ref c[0], ref c[3])` and
different fields are allowed; a number, bool, char or pointer read from the lent value as another argument is allowed
(`list.Push(list.Length())`: it is copied into a register before the call), an aggregate is not unless it is another
part of the value. Two items of one List are allowed with a check while the program runs (design note 98).

**Enums and `match`** (2.1, 1.4): plain enums (`enum Dir : u8 { N, E = 5 }`, compared, `as` integer, `switch`) and
enums with data (`Shape.Circle(2.0)`), laid out as the tag then the largest case. `match` takes enums, integers,
chars, bools and strs; arms bind the data of a case (`Rect(w, _) if w > 2.0 => ...`), and the checker proves every
value has an arm (OS2050, naming the missing cases) and that every arm can be reached (OS2051), with a usefulness
matrix over nested patterns.

**Generics** (2.2): generic functions, structs and enums, one copy per distinct list of type arguments (cached;
symbols such as `okay.collections.Map<str,i64>.Get`). Type arguments are inferred at calls from the arguments, from the
type the value goes to, and from Init's parameters (`Box(5)` is `Box<i32>`); OS2053 when they cannot be. See 2.2 for
the deviation: instances are checked one by one; constraints wait for interfaces. `SizeOf<T>()` and
`NeedsCleanup<T>()` are constants.

**Ownership** (3.1 rules 1 and 2): a value needs cleanup when its type has a Cleanup method or holds one that does. It
is cleaned up when its variable's block ends (newest first), when it is overwritten, after its statement when it is a
new value that is only lent (`Print(MakeString().AsStr())`), and on `return`, `break` and `continue` for what they
leave. Assigning it to a variable, passing it to an `own` parameter, putting it in a struct, an enum case or a list,
or returning it moves it: its old variable is not cleaned up and cannot be read again until it is set again (OS2059,
"`a` was moved on line 7"), also when the move happened on only one path of an `if`; a move inside a loop of a
variable from before the loop is refused unless it is set again before the round ends (OS2059). Moving out of a value
that is only lent (a parameter without `own`, a `foreach` item, a `match` name) is OS2057; out of a field, an element
or a `ref` result, OS2058. A module variable cannot hold a value that needs cleanup (OS2060). An array of such values
without a starting value must allow zeros (OS2054). How it is built: a variable that can move, or starts empty, has a
drop flag (one stack word) that its cleanup tests; the others are cleaned up without a test. Cleanup code ("drop glue")
is emitted inline per type: the Cleanup method, then the fields; for an enum, the fields of the case it holds; for an
array, each element (a loop above 4).

**`ref` results** (3.1 rule 4): `ref T At(ref this, u64 i)` returns a place inside a parameter; the call can be read,
assigned (`list.At(i) = x`, `box.At().hp -= 5`), passed as `ref` and used as a method receiver, inside the statement.
The checker proves the place is inside a `ref` parameter, a read aggregate parameter (then the place is read-only:
OS2006 when written), behind a raw pointer in `unsafe`, or another `ref` result of those (OS2061 otherwise).

**The heap** (`okayscript/okay/mem.okay`, 3.3): `Alloc(size)`, `Free(p, size)`, `Realloc(p, old, new)`,
`CopyBytes`, `MoveBytes`, `LiveBlocks()`. Nine size classes (16 to 4096 bytes) with free lists, refilled from 1 MiB
chunks; larger blocks are their own mappings and go back to the OS when freed; out of memory is a panic. The only OS
calls are `sys.MMAP` and `sys.MUNMAP`, two new rows in the one OS-call table (`okayscript/native/src/Target.cpp`):
x86-64 `mmap`/`munmap`, arm64 222/215, windows-x64 `VirtualAlloc`/`VirtualFree` (new functions in `WindowsOs.cpp`,
with Linux stand-ins in OkayCodegen's `windows_pe.cpp` for the tests). `Box<T>`: one T on the heap; `Get()`, `At()`,
`Take()`; recursive types go through it (`enum Tree { Leaf, Node(i64 v, Box<Tree> l, Box<Tree> r) }`).

**Collections** (`okayscript/okay/collections.okay`): `List<T>` (Push, Pop, At, Get, Insert, RemoveAt, Swap, Clear,
Reserve, Length, Sort: introsort with median-of-three, insertion sort below 17 items and heapsort past 2 log n levels;
indexes checked with "index out of bounds (index 3, length 3)"). `Map<K, V>` (open addressing with linear probing,
removed-slot markers, grows at three quarters; Set, Has, Get, At, Remove, Length, and Slots/Filled/KeyAt/ValueAt to go
through it). Keys are whole numbers, bools, chars, plain enums, strs, or structs with `u64 Hash()` and
`bool Equals(T other)` methods (String has both): the intrinsics `Hash(x)` and `Equal(a, b)` pick one. `HashU64`
(shifts and xors around two multiplications by 2^64 divided by the golden ratio, made odd: every step is a bijection)
and `HashStr` use `math.WrappingMul` (section 21).

**String** (`okayscript/okay/text.okay`; `string` names it too): `String("text")`, Append, Push (a char as UTF-8),
PushByte, AppendI64, AppendU64, AppendF64 (the shortest text that reads back, the same digits `print` shows, through
okay.core's new `FormatF64`, which `PrintF64` now uses too), AsStr, Slice, Equals, Hash, Clear, Reserve.
`ParseI64(s, ref out)` and `ParseF64(s, ref out)` return false for text that is not a number (or an i64 that does not
fit).

**Other intrinsics:** `panic("message")` (a function may end with it), `CheckIndex(i, n)`, `CleanupAt(p)` (unsafe: run
the cleanup of what p points at; how the collections clean up their items).

**Values that hold a lock** (added 2026-12-06; 3.1 rules 2 and 3): an okay.sync value (an `Atomic`, a `Mutex`, a
`Channel` and the rest of that module), or a struct, array or enum case that holds one by value, is shared state that
other threads use through its address, so it is never copied. A plain parameter is a borrow to read (rule 3), and for
such a value the caller now passes the address of its own value, not the address of a copy it made (other struct
arguments still get a copy: it costs little and keeps `unsafe` code from changing what the callee reads). Before this,
`function Bump(sync.Mutex<long> m)` locked a copy of the caller's Mutex, so the lock protected nothing and the change
was lost. Everything that would copy such a value moves it instead, as a value that needs cleanup (rule 2): `var b =
a` leaves `a` moved (OS2059 if it is read again), a plain parameter cannot give it away (OS2057), a field, an element
or a module variable cannot either (OS2058, "holds a lock, so it is never copied"), a `spawn () => ..` lambda that uses
it takes it, and `spawn F(m)` with a plain parameter is refused like a borrow of a value that needs cleanup (OS2081;
OS2205 for an async function). So the Copyable rule of section 2.1 reads: copyable when every field is copyable, it has
no Cleanup and it holds no okay.sync value. Decision: the design already says a plain parameter is a borrow, so the
value is lent, not refused; only copies are refused. `TypeHoldsLock` (`Check.cpp`) decides it; the call lowering
(`Lower.cpp`, `CallWith`) reads it. Not done: a `Guard` taken from a Mutex does not keep the Mutex from moving while the
Guard lives (it points into the old place; the Guard cannot leave its function, OS2088, so this needs a move inside one
function).

**Fields a constructor sets** (added 2026-12-06): `T(args)` starts as zeros and then runs the constructor. A field whose
type needs cleanup and cannot start as zeros (a struct with a constructor and no `@zeroable`, such as okay.fs's
`File`, whose zero handle is standard input on Linux; a class reference; a function or interface value) holds no value
until the constructor sets it. Before this, the constructor's first `file = fs.Open(..)` cleaned up the zero bytes
first, so a `File` field closed handle 0. Now the checker follows such fields through the constructor as it follows
variables that start without a value (set on every path, merged at `if` and loops): the constructor must set each one
on every path before it ends or returns, and must not read it, or use `this` as a whole (a method call, `this` passed
on), before it is set (OS2250). An `=` that the checker cannot prove comes after an earlier one (the first, or one after
an `if` that set it on one path only) gets a hidden flag (`Stmt::fieldSetVar`, a register that starts false): the old
value is cleaned up only when the flag says there is one. Later `=`, moves and the value's own end clean up every value
once (`tests/run/ctor_field_first_set.okay` counts them). A field with a starting value (`Res r = Res(1)`) is set before
the constructor runs and is not followed. Not followed yet: a lambda made inside the constructor that uses `this`.

### 22.2 Example (from `tests/run/tokenizer.okay`, which uses all of the above together)

```
enum Token { Number(i64 value), Name(String text), Op(char symbol), Open, Close, End }
enum Expr { Num(i64 value), Var(String name), Bin(char op, Box<Expr> left, Box<Expr> right) }

Expr Parse(List<Token> toks, ref u64 at, i32 minPrec) {
    Expr left = Primary(toks, ref at)
    while (true) {
        char op = ' '
        match (toks.Get(at)) {
            Op(s) => op = s
            _ => {}
        }
        ...
        left = Expr.Bin(op, Box<Expr>(left), Box<Expr>(right))   // left moves into the Box, then is set again
    }
    return left
}
```

### 22.3 New error codes

OS2045 Cleanup called by hand; OS2046 Init or Cleanup of the wrong shape; OS2048 `ref`/`own` written or missing
wrongly; OS2049 a value lent to be changed used again in the same call; OS2050 `match` does not cover every value;
OS2051 an arm that is never reached; OS2052 a pattern that does not fit; OS2053 type arguments that cannot be worked
out; OS2054 a type that cannot start as zeros; OS2055 `this` misused; OS2056 wrong number of type arguments; OS2057
move out of a lent value; OS2058 move out of a field, an element or a `ref` result; OS2059 use after move, move inside
a loop; OS2060 a module variable that needs cleanup; OS2061 a `ref` result that is not inside a parameter. OS2250 (2026-12-06, 22.1
"Fields a constructor sets"): a constructor field that cannot start as zeros read, or `this` used, before the
constructor sets it, or not set on every path. (OS2040 to
OS2042 are C interop's, section 21; the stage 4 codes that collided were renumbered to OS2055 and OS2056 at the merge.)

### 22.4 Tests (as run, linux-x64 machine, 4 cores)

- `JOBS=2 bash okayscript/native/build.sh --test`: for each of linux-x64, linux-arm64 (our simulator) and windows-x64
  (kernel32 stand-ins): native programs 119 passed, panic programs 30 passed, bad programs 146 passed, 0 failed;
  interop programs 4 passed. New in stages 4 and 5: run/ `methods_basic`, `methods_ref_params`, `enum_match`,
  `enum_layout`, `generics_basic`, `generics_nested`, `own_cleanup_order`, `own_moves`, `heap_box_tree`, `list_basic`,
  `map_basic`, `string_basic`, `tokenizer`; panic/ `list_index`, `list_pop_empty`, `map_missing_key`, `panic_call`;
  52 bad/ programs (one or more per rule above; `export_generic` for C interop). The heap and collection programs end with `LiveBlocks()` = 0.
- `bash tools/okaycodegen/build.sh --test`: every suite 0 failed (encode 40, objfile 20, abi 12, ir 4, coff 1,
  win64_abi 32, arm64 encode 153, arm64 abi 20, arm64 elf 42, arm64 programs 11, arm64 link 23, win64_pe 45,
  win64_programs 15, win64_exec 23).
- Hash values and the Map test's sums were checked against values worked out independently with Python integers.

### 22.5 Comparative test (`okayscript/native/tests/compare/run_compare.sh`)

The same work in OkayScript (`okayscript build --release`) and in C++ (`g++ -std=c++17 -O2`, std::unordered_map,
std::vector, std::sort); the outputs (checksums) must be equal, and they are. Best of 3 runs, wall clock, the machine
shared with other builds (load about 2.5):

| Work | OkayScript | C++ -O2 | Checksums |
|---|---|---|---|
| Map: 1,000,000 keys set, all found, 1,000,000 misses, half removed, all looked up again | 0.474 s | 0.433 s | equal |
| List: 1,000,000 pushes, sum, sort, weighted sum | 0.167 s | 0.067 s | equal |

Without `--release` (overflow checks on): 0.51 s and 0.18 s. Why the List is 2.5 times slower: no inlining yet (every
`Get` and every `<` in the sort is a call or a check), floats and many values on the stack (section 23.2 row 25). The
Map test looks each key up twice (`Has`, then `Get`); the C++ uses one `find`.

### 22.6 Not done

- **Borrows of strs from a String are not checked:** `AsStr()` and `Slice()` return a str that points into the
  String; keeping it after the String changes or ends is a use after free. The design's answer (a str borrowed from a
  String is second-class, like `ref` results) is not built.
- Partial moves (moving one field out of a struct) are refused, not tracked; `Box.Take` and `List.Pop` cover the
  common cases. Moves out of `match` bindings are refused (they borrow).
- Raw pointer code is trusted: `unsafe` code that copies a value that needs cleanup out of memory (`T v = *p`) owns a
  second copy; the collections take care, user code must.
- A value that needs cleanup must be valid as all zeros (Cleanup of a zero value does nothing); the library types are.
- Field starting values (23.2 row 5), interfaces, constraints, closures, `const` generic parameters, `TryAdd`/
  allocators as values (3.3), the debug allocator (poisoning, 3.3), the leak report at exit (LiveBlocks is the count;
  class objects have one since section 38).
- `ParseF64` was correctly rounded only for short inputs; since section 27 it is for every input (`ParseF64Status`).
- `Map` has no single-probe lookup that returns the value (Has then Get); `List.Sort` needs `<` on T (numbers,
  chars).
- Two allocators in the repository (this one and okay-cc's `lib/alloc.c`), see 3.3.
- `export "C"` refuses generic functions (OS2040) and `ref` results; methods cannot be exported.
- The arm64 and windows-x64 runs are in our simulator and through stand-ins (section 20); not on real hardware here.

### 22.7 Written from, and IP

Written from this design note (sections 1 to 3), general compiler knowledge (monomorphization, pattern-matrix
usefulness for `match`, drop flags), and general algorithms: size-class free-list allocation, open addressing with
linear probing and tombstones, introsort (Musser's idea: quicksort, heapsort past a depth limit, insertion sort for
short runs), LCG test sequences with Knuth's MMIX constants (in the tests only), the golden-ratio multiplier (worked out
here with integer arithmetic), UTF-8 from RFC 3629, mmap/munmap from the Linux man pages, VirtualAlloc/VirtualFree from
Microsoft's public documentation. No code from Rust, Swift, Zig, the C++ standard library or any other project; g++
built only the C++ side of the comparison. **Possible IP conflicts:** none found.

## 23. Engine migration audit (2026-12-02)

The owner asked (2026-12-02) for a review of the whole engine against compiled OkayScript, to move the engine from
C++ to OkayScript step by step "without sacrificing functionality, performance, stability or platform
compatibility", first building the language parts the engine needs and proving each one against the C++ code it
would replace. No engine rewrite starts before that. Temporary C interop is allowed during the move; a permanent C++
wrapper standing in for a missing OkayScript feature is not. The end goal is that OkayScript builds the engine, its own
compiler and the tools. Three read-only reviews covered every area of the feature map; their full notes (with
file:line for every claim) were working files, summed up here. Line counts are `wc -l` and include comments.

### 23.1 Classes

READY: can be written in compiled OkayScript today. PARTIAL: needs only stages already planned in section 11.
UNSUPPORTED: needs language features no stage had planned (now planned in 23.4). PLATFORM: needs OS, GPU or vendor
APIs, so it moves only with C interop (stage 9) and the OS layer, and keeps calling those APIs through it.

| Area | System | Lines | Class | Blocking it most |
|---|---|---|---|---|
| 01 | Scenes and Objects, Scene Files, Property Registry | 39,400 | UNSUPPORTED | interfaces with dynamic dispatch, downcasts (63 `dynamic_cast`), closures, heap, `List`/`Map`/`String` |
| 01 | Core (loop, time, assets, saves, utilities) | 50,200 | UNSUPPORTED | heap, `String`, closures, errors, `okay.fs` |
| 36 | Math | 3,300 | PARTIAL | methods, `okay.math` (sqrt, sin...), operator overloading (73 lines), wrapping arithmetic |
| - | Memory (OkayMemory) | 1,500 | UNSUPPORTED | generics, heap, `thread_local` |
| - | Jobs (OkayJobs) | 1,500 | UNSUPPORTED | threads, atomics, closures, `thread_local` |
| 37 | Platform Layer, windowing | 23,300 | PLATFORM | C interop, callbacks (WndProc), dynamic library loading |
| 08 | Input | 13,900 | UNSUPPORTED | classes, `String`, containers (OS parts PLATFORM) |
| 17 | Launcher | 42,500 | PLATFORM | everything above plus sockets and processes |
| 16 | Networking | 18,100 | PLATFORM | sockets through C interop, threads |
| 39 | OkayGuard | 9,000 | PLATFORM | OS APIs |
| 39 | okay::crypto | 2,400 | not moved | rule 18: libsodium stays the default |
| 18 | Export, installer, live updates | 25,200 | PLATFORM | processes, `okay.fs`, C interop |
| 02 | Rendering (world) | 27,700 | UNSUPPORTED | methods, heap, containers, `okay.math`, interfaces |
| 38 | Render backends (GL, D3D11, D3D12, software) | 17,200 | PLATFORM | GL function tables, COM calls, threads, SIMD (software rasterizer) |
| 03 | Modeling and import (37,000 of it file readers) | 52,600 | UNSUPPORTED | heap, containers, errors, `okay.fs`; CRC32/Adler32 inside it are READY |
| 04 | Characters and cameras | 11,700 | UNSUPPORTED | methods, interfaces, `okay.math` |
| 05 | Animation and IK | 12,100 | UNSUPPORTED | `okay.math`, containers; easing and IK maths PARTIAL |
| 06 | Physics (and ragdolls) | 13,900 | UNSUPPORTED | containers, operator overloading, threads; AABB and ray tests PARTIAL |
| 07 | Audio | 7,200 | PLATFORM | WASAPI COM, ALSA through `dlopen`, threads; WAV/PCM decoding PARTIAL |
| 09 | AI and navigation | 7,300 | UNSUPPORTED | generics, heap, closures; grid A* PARTIAL |
| 10 | Story and cinematics | 4,800 | UNSUPPORTED | `dynamic` values, containers |
| 11 | Gameplay systems | 9,300 | UNSUPPORTED | methods, containers, interfaces |
| 15 | Editor | 126,000 | PLATFORM | everything, plus processes, files and OkayUI |
| 12 | Game UI | 7,900 | PLATFORM | the painter interface and renderer; layout and focus maths PARTIAL |
| 40 | OkayUI | 62,100 | PLATFORM | GPU back ends; `okayui/soft/` and the layout core PARTIAL |
| 13 | OkayScript language library (VM, parser) | 5,500 | PARTIAL | heap, enums, `Map`, errors |
| 13 | Script hosts and the OkayEngine API (VM bindings, C#, Lua, JavaScript) | 61,800 | PLATFORM | the engine API itself, the .NET host |
| 14 | Visual Scripting | 21,500 | PLATFORM | the engine, `dynamic` values |
| 41 | okay-build | 9,500 | PARTIAL | processes, directories, threads |
| 41 | okay-cc | 56,800 | PARTIAL | heap, enums, `Map`, operator overloading (101 lines) |
| 41 | OkayCodegen | 9,100 | PARTIAL | heap, interfaces (`CallConv`), closures |
| 41 | okay-ms | 79,600 | PARTIAL | as okay-cc (not checked in depth) |
| 19 | Test harness | 41 (+ 335,000 lines of tests) | PARTIAL | an assert intrinsic with expression text and position; tests move with the code they test |
| 13 | The native OkayScript compiler itself | 5,400 + 826 library | PARTIAL | heap, enums, `Map`, `String`, errors, `okay.fs`/`okay.os`, C interop to the C++ back end until it is ported |

No system is READY as a whole. Small READY or PARTIAL pieces inside them are the first ports (23.3).

### 23.2 What compiled OkayScript lacks, in the order it is built

Merged from the three reviews: priority is how many systems it blocks, then how early it can be built. "Who" is
the work in progress on 2026-12-02 (agents report into sections 20 to 22).

| # | Capability | Stage | Needed by | Who / state |
|---|---|---|---|---|
| 1 | C interop: `export "C"` (C++ calls OkayScript), `extern "C"` (OkayScript calls C++), `--emit obj`, System V struct layout | 9 (moved first) | every gradual migration step; self-hosting steps 1-4 (9.2) | done on linux-x64 (section 21); windows-x64 objects for MinGW with the Microsoft x64 convention and unwind tables (section 33; run on real Windows only through `okaycodegen-run`); linux-arm64 objects with AAPCS64 at the edge and `.eh_frame` on both Linux targets (section 37; run on real ARM64 only through `okaycodegen-run`) |
| 2 | Windows x64 and ARM64 targets in `okayscript build`, with the OS layer per target; mixed int/float arguments on Win64 | 8 part B, 13 part B | all shipped code (rule 14) | done (section 20); 15 programs checked on real Windows and ARM64 (20.2); files, args and env on Windows done in section 28 (`okay.os.layer`) |
| 3 | `okay.math`: sqrt, abs, floor, ceil, min, max, sin, cos, tan, asin, acos, atan2, pow, exp, log, fmod; inf, pi (written by us from the IEEE 754 definitions and series, rule 19a) | 4 | 9 of 10 runtime systems | done (section 24): Sqrt and Floor intrinsics (section 21), the rest in OkayScript, compared with <cmath> on 1,000,000 inputs per function; speed waits on row 25 |
| 4 | Wrapping and checked integer operations per operation (hashes, RNGs, checksums), not only whole-program `--release` | 4 | Math (noise), Core (Rng, FNV), Net, file readers | with section 21 |
| 5 | Methods on structs, and field starting values | 4 | all | done (sections 22 and 29) |
| 6 | Enums, enums with data, `match` with coverage check | 4 | all | done (section 22) |
| 7 | Generics (monomorphized functions, structs, enums) | 4 | all (containers, `GetComponent<T>`, pools) | done (section 22); constraints `T: I` done (section 29) |
| 8 | Heap: allocator in the library (`okay`) over the OS layer, `Box`, `Cleanup`, moves, use-after-move errors | 5 | all except Math | done (section 22); str borrows from a String not checked (22.6) |
| 9 | `List<T>`, `Map<K, V>`, owned `String`, number formatting into a `String`, number parsing, generic sort | 5, 7 | all | done (section 22); ParseF64 correctly rounded for every input since section 27 |
| 10 | Interfaces with dynamic dispatch, and downcasts (`is`/`as` to a concrete type) | 4 | Scene (Component), render backends, decoders, platform | done (section 29); default bodies, `extend`, bases, generic interfaces and generic implementers done (section 47) |
| 11 | Function values and closures | 4 | Scene, Core, Jobs, sort, callbacks | done (section 29); `List.SortBy` takes a comparator |
| 12 | `ref` and out parameters | 5 | all (`float& distance` style results) | done (section 22: `ref` parameters and `ref` results) |
| 13 | Typed errors (`throws`/`try`/`catch`) | 6 | Core, file readers, tools (350 exception sites) | done (section 35): `T F(..) throws E`, `throw`, `try F(..)`, `F(..) catch value`, `try { } catch (E e) { }`; the error an enum of up to 8 bytes in the second result register, a larger one in a slot the caller gives (section 52; no tables, no unwinding); ignored errors refused (OS2089 to OS2095); okay.fs and okay.os throw `os.IoError`; on all three targets and in `--emit obj` (`export "C"` functions cannot throw) |
| 14 | `okay.fs`, `okay.os`: args, env, clocks, files, folders, processes | 7 | Scene Files, Core, tools, export | done (section 28): args, environment, clocks, sleep, exit, Run with captured output, current folder, CPU count; files (whole, an owned `File`), Stat, folders, rename, remove, listing, path text; on linux-x64, linux-arm64 and windows-x64 (kernel32 through `okay.os.layer`); real Windows and ARM64 runs unverified until `okaycodegen-run`; errors are `os.IoError` since row 13 (section 35) |
| 15 | `class` with reference counts and `weak` | 7 | Scene, Net, Launcher, VM objects | done (section 38): `class` and `shareable class`, counts, `weak` fields read as `T?`, borrowing read parameters, the debug leak report, atomic counts and thread checks for shareable classes; on all three targets and in `--emit obj`; a 100,000-node scene graph matches std::shared_ptr's checksums at about its speed |
| 16 | Threads, `Atomic<T>`, locks, channels, parallel-for, thread-local storage | 10 | Jobs, physics, software rasterizer, NavMesh bake, audio, okay-build | done (section 30): `spawn`/`Join`, `okay.sync` (Atomic, Mutex, Channel, Shared), `thread.ParallelFor`, `threadlocal`, the Transferable/Shareable and race checks, on all three targets; spawning a closure is next (the entry function of 30.1 is where it plugs in) |
| 17 | Dynamic library loading and calls through function tables; COM-style calls | 9 | GL loading, D3D, WASAPI, ALSA | done (section 60): `okay.dylib` (Open, Library.Symbol, Library.Close, `LibraryError`), an address turned into a C function pointer with `as` in `unsafe`, `mem.TableSlot` for COM-style methods; Windows programs and objects through kernel32, Linux x64 and ARM64 objects through the host's dlopen; a Linux program has no C library, so it is refused there (OS2040); real Windows and ARM64 runs unverified until `okaycodegen-run` |
| 18 | Operator overloading | new (23.4) | Math, physics, okay-cc, okay-ms | done (section 29) |
| 19 | Default argument values | new (23.4) | most engine APIs | done (section 29) |
| 20 | Compile-time choices per OS and build option | new (23.4) | Platform, Jobs, Memory | done (section 48): `when` on os, arch, release, debug |
| 21 | Tables computed at compile time (`constexpr` tables, e.g. CRC) | new (23.4) | file readers, audio | done (section 57): a module variable's starting value may be a call, run while compiling; methods, `match` and the heap inside it not yet |
| 22 | SIMD vector types | new (23.4) | software rasterizer (and crypto, which is not moved) | done (section 61): ten 16-byte vector types with operators, lanes, masks, select, min/max, sqrt, sums, shuffles, loads and stores; SSE2 on x64 and NEON on ARM64 through OkayCodegen's IR; `raster_bench` 1.35 to 1.47x of g++ -O2 |
| 23 | Arrays over 1 MiB, growable byte buffers | 5 | linkers, object writers | done (section 56): array types up to 1 GiB, module variables over 1 MiB in memory mapped at start; `List<unsigned char>` is the growable buffer (section 22) |
| 24 | `dynamic` values inside module code | later | Visual Scripting, dialogue, JSON | done (section 62): `dynamic` is okay.dynamic's tagged value (null, bool, long, double, string, list, map with keys in order), with literals and conversions, `as` checked while running, `d[i]`/`d["key"]`, operators, `foreach`, `print`, and JSON text both ways (`ParseJson` throws `JsonError` with line and column, `ToJson`); a script VM value is not passed across yet (2.5) |
| 25 | Floats in registers, inlining (speed of maths loops) | 11 | rendering, physics, animation, audio | the optimizer agent (OkayCodegen) |

### 23.3 First comparative ports

Each is real engine code with an existing C++ test. A port is linked into one test program with the C++ original and
both are run on the same inputs: same results (bit for bit for integers; for floats bit for bit when the order of
operations is the same), and the time of each is reported. The engine keeps its C++ copy until the port has matched
it and the switch is made in the same change that deletes the C++ copy (rules 17, 19c).

| Order | Code | Lines | Needs | C++ test |
|---|---|---|---|---|
| 1 | Noise (`engine/include/okay/Math/Noise.hpp`) and PCG32 (`Core/Rng.hpp`) | 273 / 183 | C interop, wrapping ops, sqrt | `tests/test_math_geometry.cpp` (TestNoise), `tests/test_random_extras.cpp`; Noise done 2026-12-02 (section 21.5); PCG32 done 2026-12-04 (section 59: `okayscript/engine/core/rng.okay`, the same numbers and state text, Gaussian within 1 ulp; NextUInt32 1.9 times slower with `--release`) |
| 2 | CRC32 and Adler32 (`Core/ImageWrite.hpp` Crc32, `Core/Inflate.hpp` Adler32) | 32 | C interop | `tests/test_brotli.cpp:50-68`; done 2026-12-04 (section 59: `okayscript/engine/core/checksum.okay`, the same values; CRC-32 as fast, Adler-32 1.2 times slower with `--release`) |
| 3 | Base64 (`Core/Base64.hpp`) | 157 | C interop, slices | `tests/test_base64.cpp`; done 2026-12-04 (section 59: `okayscript/engine/core/base64.okay`, the same bytes and answers; 0.5 to 1.6 times the C++ time with `--release`) |
| 4 | AABB and ray tests (`Math/Bounds.hpp`) | 135 | `okay.math` | `tests/test_math_geometry.cpp:157-208`; done 2026-12-04 (section 59: `okayscript/engine/math/bounds.okay`, the same bits; Raycast 1.4 times slower with `--release`) |
| 5 | UTF-8 (`Core/Utf8.hpp`), merged with `core.okay`'s `Utf8Decode`/`Utf8Encode` so one copy is left | 263 | C interop | `tests/test_utf8.cpp`; done 2026-12-04 (section 59: `okayscript/engine/core/utf8.okay` on okay.core's decoder and encoder, now the only ones; the same results; 0.7 to 1.3 times the C++ time with `--release`) |
| 6 | The OkayScript lexer (`okayscript/src/Lexer.cpp`), the first self-hosting step (9.2) | 280 | enums, `List`, `String`, number parsing | `okayscript/tests/test_lexer.cpp`; done 2026-12-03 (section 27: `okayscript/native/selfhost/lexer.okay`, same token dump as the C++, 15 to 23 times slower) |

### 23.4 Decisions taken (defaults; the owner can change them)

Features no stage had planned. Picked by rule 1 (safe default, said, carried on):

- **Operator overloading: yes, limited.** Only on value structs, only arithmetic, comparison and indexing operators,
  each declared as a method with a fixed name; no overloading of `&&`, `||`, `=` or calls. Without it the Math API
  would change shape (`a.Add(b)`) in 73 engine lines and every caller.
- **Function overloading: no.** Different names instead, so a call always has one meaning. **Default argument values:
  yes**, which covers most of today's overloads.
- **Compile-time choices: `when` blocks on build constants** (`when os == windows { ... }`), checked and evaluated by
  the compiler; no text preprocessor.
- **Downcasts:** `x is T` and `x as T` (giving `T?`) on interface values. Built (section 29), plus `if (x is T name)`;
  `as` only for structs without cleanup (a copy of one with cleanup would own what the interface value owns).
- **Operator method names (section 29):** `Plus`, `Minus`, `Times`, `Divide`, `Remainder`, `Negate`, `Equals`
  (`==`, `!=`), `Compare` (one method for `<`, `<=`, `>`, `>=`), `Get` and `At` (`x[i]`, to read and to change).
- **Thread-local storage:** a `threadlocal` global, with threads (stage 10).
- **SIMD:** built-in vector types (`f32x4`, `i32x4`...) with element-wise operators, lowered to SSE2 and NEON, after
  threads. No copies of C intrinsic names. Built (section 56).
- **Compile-time tables:** functions the compiler can run at compile time, after the optimizer; until then a table is
  filled once at start.

### 23.5 Side findings

- CRC32 is written at least four times in C++ (`Core/Inflate.hpp:538`, `ImageWrite.cpp:220`,
  `tests/test_image_hostile.cpp:111`, `shared/OkfDecode.hpp`): a duplicate to merge (rule 19c) before or with its port.
- UTF-8 decoding exists in `core.okay` (`Utf8Decode`) and in the engine (`utf8::Next`): the port must leave one.
- In debug builds an unsigned `+ - *` that wraps panics; code that wraps on purpose needs the operations of 23.2 item 4.
- `BehaviorTree.cpp:1073` uses `std::mutex` in a `.cpp` (rule 21a is about headers; not checked on the Windows build).
- There is no Vulkan backend (the feature map should not suggest one).

## 24. `okay.math` (2026-12-02)

Still outside CMake, CI and releases (rule 24a). `import okay.math` gives the f64 and f32 maths the engine's Math,
animation, physics and rendering code needs (23.2 row 3), in one file, `okayscript/okay/math.okay`, beside section 21's
intrinsics `math.Sqrt` and `math.Floor` (one module, one home, rule 19e).

### 24.1 What is in it

- **f64** (plain names) and **f32** (`...F32`; no overloading, 23.4): `Abs`, `CopySign`, `Min`, `Max`, `Clamp`,
  `Trunc`, `Ceil`, `Round` (halves away from zero), `Fmod`, `Hypot`, `Sin`, `Cos`, `Tan`, `Asin`, `Acos`, `Atan`,
  `Atan2`, `Exp`, `Exp2`, `Log`, `Log2`, `Log10`, `Pow`, `IsNan`, `IsInf`, `IsFinite`; `Sqrt` and `Floor` are the
  intrinsics of section 21 and take either width. Constants `PI`, `TAU`, `E`, `INF`, `NAN` and `PI_F32` ... `NAN_F32`.
  `Bits`/`FromBits` (and `BitsF32`/`FromBitsF32`) give a float's IEEE 754 encoding as an unsigned integer and back
  (they use the `unsafe` pointer cast that already existed; no new language feature was needed).
- **Semantics:** IEEE 754-2019 and ISO C Annex F: every special case of `pow` and `atan2` in F.10, NaN in gives NaN out,
  signed zeros kept (`Ceil(-0.5)` is `-0.0`, `Atan2(0.0, -0.0)` is pi), `Fmod` exact with x's sign, `Hypot(inf, NaN)` is
  inf. `Min`/`Max` are IEEE 754-2019 minimumNumber/maximumNumber: a NaN (also a signalling one) counts as missing, and
  `-0.0 < +0.0` (glibc's `fmin`/`fmax` return their first argument for two zeros). `Clamp(x, lo, hi)` keeps a NaN x.
- **How** (written from the maths; our own code): bit operations for the rounding functions (no conversion to integers,
  so every f64 works); long division of the significands, 11 bits per step, for `Fmod`; double-double values (Dekker's
  exact product, Knuth's exact sum) inside the transcendental functions, so the only large error is the last rounding:
  `exp` = 2^(k/64) table times a degree-6 polynomial on |r| <= ln2/128, rounding subnormal results once; `log` = 128
  intervals with an exact reduction r = m * (1/c) - 1 (Dekker), centred on 1, a degree-8 polynomial; `pow` =
  exp(y * log|x|) with log good to about 2^-70; `log2`, `log10`, `exp2` through the same parts (so `Log2(2^n)` and
  `Log10(1000)` are exact); `sin`, `cos`, `tan` = Cody-Waite reduction with pi/2 in four pieces below 2^18, Payne-Hanek
  above (the 2/pi bits that matter, multiplied in 32-bit pieces: about 128 good bits even for the worst case), degree-15
  and degree-14 polynomials, tan as a double-double quotient; `atan` = the nearest j/8 and a degree-11 odd polynomial
  on |t| <= 1/16; `atan2`, `asin` (= atan2(x, sqrt(1 - x^2))), `acos` on the same core with exact scaling; `hypot` with
  an exact sum of squares and one Newton step. The f32 functions compute in f64 and round once.
- **The numbers** come from `okayscript/native/tests/math/gen_math_tables.py` (Python standard library only): pi by
  Machin's formula and ln 2, ln 10 by atanh series in 1600-bit integers, 2/pi to 1280 bits, the tables as
  double-doubles, and every polynomial by our own Remez exchange on the series remainder ((sin r - r)/r^3 and so on),
  weighted for relative error, with the coefficients rounded to doubles one at a time and the rest refitted. Its
  `--check` says whether the generated block of `math.okay` is current (`--write` rewrites it). Achieved weighted
  errors after rounding: sin 2^-63.3, cos 2^-64.2, exp 2^-70.1, log 2^-66.8, atan 2^-62.6.
- **Compiler:** one small change: inside `okay.math` itself the intrinsics are called without `math.`
  (`Check.cpp`, 3 lines). Nothing else in the compiler or OkayCodegen changed.

### 24.2 Comparison with g++'s <cmath> (glibc 2.39), as run

`bash okayscript/native/tests/math/run_math.sh --bench` (linux-x64, 1,000,000 records per function; then
`--target windows-x64` with 1,000,000 and `--target linux-arm64 --count 100000` for 19 functions). For each function it
builds `acc.okay` (which imports `fns.okay` and `okay.math`) with `okayscript build`, runs it, and pipes the records
(argument bits, result bits) into `math_ref.cpp` (built with `g++ -O2 -ffp-contract=off`), which computes <cmath>'s
answer for each. Inputs: the 40 edge values first (every pair of them for two arguments: zeros, infinities, NaN,
subnormals, the largest double, 1 +- 1 ulp, overflow and underflow points, halves...), then a mix of random bit patterns
(30%), uniform values in a typical range (30%), log-uniform magnitudes over the function's whole exponent range with
both signs (30%) and hard places (10%: near multiples of pi/2, near 1 for the logarithms and for pow with large y, pow
with integer y and negative x, subnormal results of exp, fmod with quotients up to 2^1100, near +-1 for asin and acos).
"special" counts results that differ where an input or a result is NaN, an infinity or a zero (must be, and is, 0
everywhere). "true error" is the largest error of each side against glibc's long double functions (f64) or double
functions (f32), in ulps. Results:

| Function | f64: max / mean ulps from <cmath>, records that differ, special | true error ours / <cmath> | f32: max / mean, differ, special | true error ours / <cmath> |
|---|---|---|---|---|
| Sqrt, Abs, Floor, Ceil, Trunc, Round, Min, Max, Fmod, CopySign, Clamp, IsNan, IsInf, IsFinite | 0 / 0, 0, 0 (exact) | - | 0 / 0, 0, 0 (exact) | - |
| Sin | 1 / 0.0105, 10,518, 0 | 0.713 / 0.515 | 1 / 0.0077, 7,726, 0 | 0.500 / 0.559 |
| Cos | 1 / 0.0098, 9,796, 0 | 0.739 / 0.514 | 1 / 0.0072, 7,205, 0 | 0.500 / 0.560 |
| Tan | 1 / 0.0167, 16,688, 0 | 0.827 / 0.556 | 1 / 0.0210, 21,022, 0 | 0.500 / 1.286 |
| Asin | 1 / 0.0005, 547, 0 | 0.502 / 0.512 | 1 / 0.0252, 25,206, 0 | 0.500 / 0.852 |
| Acos | 1 / 0.0003, 285, 0 | 0.502 / 0.518 | 1 / 0.0253, 25,347, 0 | 0.500 / 0.890 |
| Atan | 1 / 0.00005, 53, 0 | 0.500 / 0.509 | 1 / 0.0076, 7,623, 0 | 0.500 / 0.788 |
| Atan2 | 1 / 0.0001, 127, 0 | 0.501 / 0.520 | 1 / 0.1120, 112,006, 0 | 0.500 / 1.386 |
| Exp | 1 / 0.0007, 695, 0 | 0.512 / 0.505 | 1 / 0.0001, 93, 0 | 0.500 / 0.501 |
| Exp2 | 1 / 0.0009, 866, 0 | 0.511 / 0.505 | 1 / 0.0001, 85, 0 | 0.500 / 0.501 |
| Log | 1 / 0.0001, 66, 0 | 0.500 / 0.510 | 1 / 0.0020, 2,042, 0 | 0.500 / 0.799 |
| Log2 | 1 / 0.0001, 144, 0 | 0.500 / 0.524 | 1 / 0.0074, 7,406, 0 | 0.500 / 0.748 |
| Log10 | 2 / 0.0488, 48,760, 0 (23 records 2 ulps apart: glibc's error there, ours 0.500) | 0.500 / 1.582 | 2 / 0.0380, 37,875, 0 (121 records, the same) | 0.500 / 2.009 |
| Pow | 1 / 0.0005, 457, 0 | 0.512 / 0.505 | 1 / 0.0002, 157, 0 | 0.500 / 0.505 |
| Hypot | 1 / 0.0010, 992, 0 | 0.500 / 0.550 | 0 / 0, 0, 0 | 0.500 / 0.500 |

So: the exact functions are bit for bit the same; every other function is within 1 ulp of <cmath> on every record except
`Log10`/`Log10F32`, where glibc itself is up to 1.6 / 2.0 ulps off and ours is the closer one each time (the test
accepts a record more than 1 ulp off only when okay.math is the closer to the true value). Our largest true errors are
0.71 to 0.83 ulp for sin, cos and tan (the polynomial's evaluation error near pi/4; a place to improve) and about 0.5
ulp elsewhere; the f32 versions are correctly rounded on every record seen, where glibc's f32 functions reach 0.8 to
2.0 ulps. Where the reference had to be chosen (documented in `math_ref.cpp`): `Min`/`Max` of two zeros or with a
signalling NaN follow IEEE 754-2019 (above); `powf(1, sNaN)`, `pow(x, 0)` and `hypotf(inf, sNaN)` follow Annex F (1, 1,
+inf), where glibc's f32 functions return NaN for a signalling NaN.

**windows-x64** (the `--windows-stand-ins` build run here, plus every real `.exe` built and checked by `check_pe`) and
**linux-arm64** (in OkayCodegen's simulator) give the same results (24.3). **Speed** (ns per call on this machine, the
call through `fns.Run` included, which costs okay.math about 10 ns of the numbers below and <cmath> about 1.5; the
machine was shared with other builds, so numbers can be off by half): Sqrt 10-12 against 1.9, Abs/CopySign/IsNan
17-40 against 1.5-3, rounding 22-30 against 2, Fmod 38-95 against 11, Exp/Exp2 56-89 against 8-9, Log/Log2/Log10
107-142 against 4-9, Pow 112 against 13, Sin/Cos/Tan 119-254 against 12-15, Atan/Asin/Acos/Atan2 244-363 against 8-28;
f32 about the same as f64 (it computes in f64) against glibc's 1.4-20. So okay.math is about 10x (simple functions,
exp, pow, sin) to 40x (asin, acos, log2) slower than glibc today. The cause is the code generator, not the algorithms:
floats live in stack slots (every operation loads and stores), there is no inlining (each `Bits`, `TwoProd`, `TwoSum`
is a call, a struct result goes through memory), and debug builds check integer overflow. 23.2 row 25 (floats in
registers, inlining) is what closes it; the comparison should be re-run then.

### 24.3 Tests
- `bash okayscript/native/build.sh --test` now also runs the short comparison on every target: 20,000 records per
  function on linux-x64 and windows-x64, 5,000 in the arm64 simulator; all 56 functions pass on all three, with the
  exit test (now 107 run, 26 panic and 95 bad programs per target; `run/std_math.okay` prints 27 results of okay.math) and the interop test green.
- Full runs, 2026-12-02: linux-x64 1,000,000 records for each of the 56 functions, table above (`--bench`); windows-x64
  1,000,000 for each of the 56 (the stand-in build; the real .exe of each built and passed `check_pe`); linux-arm64
  100,000 for Sin, Cos, Tan, Asin, Acos, Atan, Exp, Exp2, Log, Log2, Log10, Fmod, Atan2, Pow, Hypot and SinF32, CosF32,
  ExpF32, PowF32 in the simulator. All pass. windows-x64 printed exactly the linux-x64 numbers for every function (the
  same code); linux-arm64 the same picture on its 100,000 (for example Sin max 1 ulp, 1,026 differ, true error 0.713;
  Log10 2 records 2 ulps apart where glibc is the farther; 0 special everywhere).

### 24.4 Unverified and not done
Unverified: real Windows and real ARM64 machines (the simulator uses the host's IEEE arithmetic for each instruction,
so it checks our code generation, not ARM's floating point unit); `okaycodegen-run` does not run these programs yet.
Not done: speed (row 25 of 23.2); `Expm1`, `Log1p`, `Sinh`/`Cosh`/`Tanh`, `Cbrt`, `Fma` and the rest of C's list
(added when a port needs them); f32 versions with their own f32 polynomials (faster, once floats are in registers);
`Ceil`, `Trunc`, `Round` as instructions on ARM64 (FRINTP, FRINTZ, FRINTA) and SSE4.1 (not in the x86-64 baseline);
sin/cos/tan closer to 0.5 ulp (an exact r^2 and the r^3/6 term as a double-double).

### 24.5 Written from, and IP
IEEE 754-2019 (formats, rounding, minimumNumber/maximumNumber, special values); ISO C17 Annex F (special cases of pow,
atan2, hypot, fmod); W. J. Cody and W. Waite, "Software Manual for the Elementary Functions" (the idea of subtracting
pi/2 in exactly multipliable pieces); M. Payne and R. Hanek, "Radian reduction for trigonometric functions" (1983, the
idea of using only the bits of 2/pi that matter); T. J. Dekker (1971) and D. Knuth, TAOCP vol. 2 (exact product and
sum); E. Remez's exchange algorithm and J.-M. Muller, "Elementary Functions" (table-based reduction, the general
method). All code, tables and coefficients are our own: computed by our script from the definitions, none taken from a
math library (glibc, musl, fdlibm, Cephes, SLEEF, CRlibm or others were not opened). okay-cc's C library has its own
math functions (`tools/okaycc/lib/m.c`, double-double series, slower and without Payne-Hanek); it is C for C programs
and stays until okay-cc can call OkayScript objects (then it can be replaced by this file: noted in
`docs/engine/shared_code.md`). The comparison uses g++'s <cmath> on this machine as the reference, as allowed. IP
conflicts: none found (the algorithms are published mathematics; the 2/pi bits, pi and the tables are computed here).

## 25. Stage 11 part A report (2026-12-02): the optimizer

**What changed (all in `tools/okaycodegen/`).** `optimizeModule` (ir/) now calls `opt/`, which has one file per pass and
an optimization level (0 nothing, 1 the scalar passes, 2 adds inlining and loop-invariant code motion; the one-argument
`optimizeModule` is level 2, and OkayScript's `--no-opt` still turns it off). okay-cc and the native OkayScript compiler
are unchanged and get the new passes.

| File | Pass | Written from |
|---|---|---|
| `opt/scalar.cpp` | constant folding and propagation, copy propagation, algebra (`x+0`, `x*1`, `x*0`, `x-x`, `x==x`, multiply by 2^k is a shift, unsigned divide and modulo by 2^k are a shift and a mask); a branch that a known constant decides is not followed; float operations on constants (`foldFloatConstant`, round M1: one IEEE 754 operation at a time, never a NaN result or an out-of-range conversion, so the bits match both targets) | Wegman and Zadeck 1991 (the idea), ISO C integer rules, IEEE 754-2019 |
| `opt/cfg.cpp` | graph, dominators, removal of unreachable blocks, branches on constants, jump threading, joining blocks that run in a row | Cooper, Harvey, Kennedy 2001 |
| `opt/dce.cpp` | dead code from liveness (also removes a value that is overwritten before it is read) | Aho, Lam, Sethi, Ullman |
| `opt/inline.cpp` | inlining of small direct calls (cost: instructions, a call inside counts 8; at most 14, or 26 with a constant argument) | textbook inlining |
| `opt/licm.cpp` | loop-invariant code motion of pure operations to a preheader (natural loops from back edges) | Aho, Lam, Sethi, Ullman |

Later passes (section 32): `opt/promote.cpp` (stack slots in registers), `opt/cse.cpp` (redundancy elimination and
store-to-load forwarding), loop rotation, copy coalescing, loads out of loops and live-range splitting at loops, and
larger inlining limits for leaves in loops and callees given a caller's slot.

**Levels in `okayscript build`.** A normal build uses level 1 (no inlining, no loop-invariant code motion), so a
panic's stack trace still lists every frame; with level 2 two panic tests lost the frame of the small function they
panic in (`panic/in_a_called_function`, `panic/char_invalid_value`). `--release` uses level 2: faster, and an inlined
call has no line of its own in a trace. okay-cc uses level 2.

**SSA: not built, on purpose.** The IR sets a register more than once, and the register allocator and the selection rely
on that. The passes use explicit facts that are sound on this form (a cell per register joined at block starts,
liveness, dominators), so no conversion in and out of SSA (Cytron et al. 1991) was needed. Passes that need it (range
analysis for bounds-check removal) will bring it.

**Must-not-fold cases (tested):** a division or modulo by a constant 0, `INT64_MIN / -1`, a shift count below 0 or above
63, a narrowing move of a register (it is not a copy), anything float, a register whose address is taken (the old
propagation treated one as a constant, a bug found by the new tests), a function that calls setjmp (left alone). A load,
a division, a call and a store never move or vanish.

**Inlining is refused when** the callee is bigger than the limit, calls itself, has a stack local, takes an address
(Lea, LeaFrame), returns a second result, is variadic, calls setjmp, longjmp or alloca, is an inline (weak) function that reaches file-local data such as the static local of an inline function (okay-cc's `link41` test found this: the linker keeps one copy of such a function, and inlining it elsewhere made a second object), or the call passes memory arguments or takes a
second result. (Float code, float parameters and float results are inlined since section 26.) The callee stays defined.

**Tests.** `tools/okaycodegen/tests/test_opt.cpp` (72 checks: each pass, every must-not-fold case, and 600 random
programs run by a small interpreter before and after at level 1 and 2, `OPT_FUZZ=N` for more; 20,000 were run clean).
OkayCodegen: 14 suites pass. Native OkayScript: 73 run, 18 panic and 50 bad programs pass with the optimizer, with
`--no-opt` and under ASan and UBSan. okay-cc: see the numbers in the change's report. Breaking a pass on purpose (LICM
without the "not live at the loop top" test) turned 3 checks red, among them the random-program one.

**Measured** (5 programs, median CPU time of 15 runs, a loaded machine; old = before this change):
fib(32) 24.9 ms to 25.9 ms (no change), collatz 343 ms to 173 ms (unsigned `%2` and `/2` became a mask and a shift),
primes 102 ms to 95 ms, sort 25 ms to 26 ms (no change), matmul 19.4 ms to 16.5 ms. The programs grow by 7 to 10 percent
(inlined helpers and the code after them). Small honest gains: most time is stack traffic and the overflow checks, which
this optimizer cannot remove without range analysis.

**Not done:** bounds-check and overflow-check removal (needs ranges), float registers (done in section 26), common subexpression
elimination, moving panic blocks out of the hot path (needs a hook in `x64/select` that omits the jump to the next block),
signed divide by 2^k, the 10-benchmark set against g++ `-O2`, the Windows and ARM64 targets run with the optimizer on
real machines (their program tests pass here).

## 26. Stage 11 part B report (2026-12-03): floats in registers, and where the time went

**Why.** Section 21 found the Noise port 3 to 11 times slower than g++ `-O2`, and section 24 found `okay.math` 10 to 40
times slower than glibc. Every float value lived in a stack slot and every operation loaded and stored it. All changes
are in `tools/okaycodegen/`; okay-cc and the native OkayScript compiler get them without changes of their own.

### 26.1 What changed, in the order the time was found

1. **Float values in registers** (`ir/ir.cpp` `assignRegs`, `x64/select.cpp`, `arm64/select.cpp`). The existing
   linear-scan allocator (Poletto and Sarkar 1999) runs a second scan for the float class, over the same intervals; no
   second allocator. A virtual register used in any float position (a float operation, a float compare, the float side
   of a convert, a float call argument or result, a float return, a float parameter) gets a float home; an integer
   instruction that reads or writes it (bit tricks such as `Abs` or `Floor`'s magnitude test) moves it with `movq`
   (x86-64) or `fmov` (AArch64). `RegHomes` gained `fhome`, `fsaved` and the target's `FloatPool` (callee-saved and
   caller-saved counts):
   - System V AMD64: no callee-saved float registers (ABI 3.2.1); homes xmm8-xmm15, all caller-saved.
   - Microsoft x64: xmm6-xmm15 are callee-saved in full (all 128 bits); homes xmm6-xmm15 and xmm4-xmm5. The prologue
     saves each used one with `movups` to 16-byte slots, and the epilogue restores it.
   - AAPCS64: only the low 64 bits of v8-v15 are callee-saved (5.1.2); homes v8-v15 (saved as `d` registers, 8 bytes)
     and v16-v31 (caller-saved).
   A value in a caller-saved home that is live across a call is stored to its slot before the call and read from there
   after it, as the integer homes already were. A function that calls `__okay_setjmp` gets no float homes (longjmp
   does not restore them).
2. **Integer selection on x86-64** (`x64/select.cpp`, `x64/encode.cpp`). With floats in registers, callgrind showed the
   integer code (Noise's hash, the simplex lattice) taking the most time: every operation went through rax and rcx.
   It now works on the homes: register-register forms, `imm32` operands, `[rbp+disp]` memory operands and loads and
   stores with any base register (SIB for rsp and r12, a displacement for rbp and r13; Intel SDM vol. 2, 2.1.5).
   A compare whose result is used once, by the branch after it, becomes `cmp`/`ucomisd` and one conditional jump
   (float: `jp` for unordered, `ja`/`jae` with the operands swapped for less-than). A jump to the next block is left
   out, and a `ret` in the last block falls into the epilogue. Constants use the shortest move
   (`mov r32, imm32`, `mov r/m64, imm32`, `movabs`). Call arguments are loaded straight into the argument registers.
3. **Parameters straight to their homes** in the prologue (a home that is itself an argument register goes through
   its slot; variadic functions keep the old path), and narrowing moves read the source register (`movsx`/`movzx`).
4. **Inlining of float functions** (`opt/inline.cpp`). The inliner refused any float code; now float parameters,
   arguments and results are copied with 8-byte float moves. A callee with no calls inside is inlined up to 40
   instructions (`kInlineLeaf`); other limits are those of section 25. Level 2 only (`--release`, okay-cc).

`Sqrt` and `Floor` were already lowered inline by the native compiler (one `sqrtsd`, and a few IR operations), so they
needed no change here. Struct results through memory are the native compiler's lowering (`okayscript/native/`, another
lane) and are not changed.

### 26.2 Results (linux-x64, as run, a shared machine with load 2 to 7 from other agents)

Noise (`tests/okayscript_compare/interop/noise_compare.cpp`, ns per call, best of the internal 5 runs, twice; old =
before this change, `claude/okaycodegen-opt` merged with the interop and okay.math work). Output still equals
`noise_compare.out`: 0 differences on 100,000 inputs per function.

| Function | g++ -O2 | old default | new default | old --release | new --release | new --release / g++ |
|---|---|---|---|---|---|---|
| hash | 2.9 | 14 | 7 | 12 | 5 | 1.1 |
| value2 | 14.5 | 135 | 49 | 109 | 40 | 2.1 |
| value3 | 36.4 | 276 | 96 | 213 | 64 | 1.3 |
| perlin2 | 15.3 | 131 | 49 | 96 | 45 | 2.1 |
| perlin3 | 30.0 | 327 | 117 | 232 | 114 | 2.9 |
| simplex2 | 72.6 | 320 | 144 | 277 | 173 | 1.9 |
| simplex3 | 96.8 | 497 | 220 | 472 | 255 | 2.1 |
| worley2 | 51.3 | 546 | 131 | 438 | 124 | 1.9 |
| worley3 | 160.2 | 1930 | 442 | 1596 | 309 | 1.9 |
| layer2 | 330.4 | 1923 | 685 | 1820 | 604 | 1.6 |
| layer3 | 492.7 | 2924 | 1204 | 3008 | 964 | 2.0 |

So Noise went from 3 to 11 times slower than g++ to 1.1 to 2.9 times with `--release` (2 to 4 times by default).

Re-measured later on 2026-12-03, after sections 32 and 39 (`--release`, ns per call, the middle of three runs, load
about 2; output still identical): hash 3.6 / 3.9 (1.1), value2 15.9 / 29.4 (1.6 to 2.1, the C++ side varies),
value3 38.7 / 44.4 (1.1), perlin2 14.9 / 33.6 (2.3), perlin3 32.2 / 78.5 (2.4), simplex2 77.8 / 122 (1.6), simplex3
103.5 / 156.6 (1.5), worley2 54.8 / 92.4 (1.7), worley3 169.6 / 288.5 (1.7), layer2 353.3 / 522.7 (1.5), layer3 526.2 /
783.8 (1.5). So Noise is now 1.1 to 2.4 times g++ (1.6 on the geometric mean); only perlin2 and perlin3 are above 2x.

`okay.math` (`run_math.sh --bench`, ns per call; new = best of 3 runs, old = one run). Accuracy: `run_math.sh` without
`--bench` prints exactly the same lines as before (the file compared byte for byte), and the `--quick` runs on all three
targets pass.

| Function | <cmath> | old default | new default | old --release | new --release |
|---|---|---|---|---|---|
| Sqrt | 1.5 | 13 | 8 | 12 | 6 |
| Floor | 2.2 | 26 | 15 | 24 | 15 |
| Sin | 13.1 | 100 | 42 | 133 | 43 |
| Cos | 13.5 | 138 | 36 | 92 | 35 |
| Tan | 12.0 | 168 | 76 | 244 | 66 |
| Asin | 11.4 | 341 | 139 | 350 | 118 |
| Atan | 8.7 | 279 | 86 | 237 | 87 |
| Atan2 | 21.3 | 292 | 107 | 320 | 84 |
| Exp | 10.2 | 73 | 19 | 73 | 21 |
| Log | 4.6 | 159 | 36 | 109 | 32 |
| Log10 | 9.3 | 126 | 45 | 148 | 44 |
| Pow | 12.6 | 127 | 53 | 134 | 44 |
| Hypot | 22.5 | 174 | 77 | 160 | 38 |
| Fmod | 11.7 | 76 | 30 | 61 | 32 |
| Clamp | 3.0 | 46 | 25 | 47 | 19 |

Over all 56 functions (geometric mean) the new code is 2.7 times faster, and `okay.math` went from about 15 times
slower than glibc to about 6 times (from 1.7 times for Hypot to 16 times for Log2F32). Most of what is left: every
`okay.math` function is a call at the default level (no inlining), the small ones pay a frame and the overflow checks,
and float constants are built with `movabs` and `movq` each time instead of being read from a constant pool.

### 26.3 Tests

- `tools/okaycodegen/tests/float_programs.hpp` (new): a program with 28 float values alive across a call, more than any
  target has float homes, so the allocator must spill; the expected result is computed by the host in the same order.
- `test_win64_exec.cpp`: that program run as System V and as Microsoft x64 code, with host callees that overwrite
  every caller-saved xmm register; a Windows x64 function using many float homes called from assembly that checks
  xmm6-xmm15 come back with all 16 bytes; an inlined float function (lerp) built at level 2 and run.
- `test_arm64_programs.cpp`: the same pressure across calls in the AArch64 simulator, and a check that `main`'s values
  sit in callee-saved homes and that the callee saves d8-d15.
- Broken on purpose: leaving out the Windows `movups` restore turned the xmm6-xmm15 check red; leaving out the AArch64
  `d` restore turned the arm64 float-calls program red. Both were put back.
- Results as run: OkayCodegen all 15 suites pass (`bash tools/okaycodegen/build.sh --test`); native OkayScript
  (`okayscript/native/build.sh --test`): linux-x64, linux-arm64 and windows-x64 each 107 programs, 26 panic programs and
  95 bad programs pass, interop 4 pass, okay.math passes on all three; okay-cc (`tools/okaycc/build.sh`): lexer to diff
  all pass, cppdiff 484 passed and 2 failed (`test_chat_json`, `test_blocks_privacy`, failing before this change too).
  okay-cc's `test_ir` (`fact`, `join`) and `test_codegen` (regalloc) expectations were updated to the optimized output;
  the two `test_ir` ones already failed on the base branch. Under `--release`, 10 panic tests expect frames that
  inlining removes; the base branch gives the same 10.

### 26.4 Unverified and not done

Unverified: Windows x64 and AArch64 code was run only here (the Windows calling convention in-process on Linux, ARM64
in our simulator), not on a real Windows PC or ARM64 machine. `.github/workflows/okaycodegen-run.yml` should prove, on
real machines: the float programs give the host's bits on windows-x64 and linux-arm64; a function using xmm6-xmm15
called from a real MSVC or MinGW program leaves them unchanged (and d8-d15 on ARM64); the Noise and `okay.math` test
programs built for those targets print the same output as on linux-x64.

Not done: the AArch64 integer selection and compare-branch fusion of 26.1 step 2 (AArch64 got the float homes only);
a float constant pool; argument-register hints for homes; common subexpression elimination; bounds-check and
overflow-check removal; inlining at the default level; struct results in registers (native compiler). Since done
(section 32): common subexpression elimination, removal of a bounds check a loop test decides, register hints for
copies and dying operands; the benchmark ratios of section 32.2 replace this section's Noise table as the measure.

### 26.5 Written from, and IP

System V AMD64 ABI 1.0 (3.2.1 registers, 3.2.3 parameter passing); Microsoft's x64 calling convention and x64 prolog
and epilog pages (xmm6-xmm15 non-volatile); Arm's AAPCS64 (5.1.2, v8-v15 low 64 bits); Intel SDM vol. 2 (ModRM, SIB,
REX, `movq`, `movups`, `ucomisd`, `cvtsi2sd`, `xorps`, `Jcc`) and the Arm ARM (`fmov`, `ldr`/`str` of `d`
registers); Poletto and Sarkar 1999 (linear scan); Aho, Lam, Sethi and Ullman (inlining). Nothing copied from LLVM,
GCC, Cranelift or any other compiler. Possible IP conflicts: none found.

## 27. Self-hosting step 1: the lexer (2026-12-03)

The first part of the compiler written in OkayScript (9.2 step 1, 23.3 row 6): the lexer, compared token for token with
the C++ one. Built on the local branch `local/okayscript-selfhost`. Nothing in the engine, CMake, CI or releases uses it
(rule 24a); the native compiler still lexes with the C++.

### 27.1 What was built

- **`okayscript/native/selfhost/lexer.okay`** (module `lexer`): a port of `okayscript/src/Lexer.cpp` (`Scan`: every
  token kind, text, number, line, column, the C# suffix flags, `TokName`, the error messages) and of the native
  compiler's module lexing in `okayscript/native/src/ModuleParser.cpp` (`LexModule`: Scan, then SplitRanges and
  FixLiterals: range dots, hex and binary literals, exponents, character literals, `\r \0 \u{..}` escapes, errors as
  OS1001). Errors are returned as values (`LexError`: code, message, line, column), as section 4 has no `throws` yet.
  **Home:** `okayscript/native/selfhost/` holds the compiler's own OkayScript sources. It is inside the native
  compiler's home (`okayscript/native/`, part of the OkayScript system in `docs/SYSTEMS.md`), so there is no new system
  and no new top-level folder (rule 19e); the parser, checker and lowering of steps 2 to 4 go beside it (`import lexer`).
- **`okayscript/native/selfhost/lexdump.okay`**: a command-line program on top of it that prints a canonical token dump
  (`--raw` for Scan, `--module` for LexModule, `--numbers` for ParseF64Status, `--bench N` for timings). It is the
  first OkayScript program that reads its arguments and files.
- **Replacement plan (rule 19d):** once `lexer.okay` is in the bootstrap (9.3: stage1 built by the C++ compiler lexes
  with it), `okayscript/src/Lexer.cpp`'s use by the native compiler and the FixLiterals/SplitRanges code in
  `ModuleParser.cpp` are deleted in that same change; the VM's script files keep the C++ lexer only until the VM itself
  moves (the two must never drift: the comparison below runs on every `build.sh --test`). Not deleted now.

### 27.2 What the language needed, added to the standard library

| Piece | Where | How |
|---|---|---|
| `os.Args()`: the command line as `List<String>` | `okayscript/okay/os.okay` (new, `okay.os`) | the new `sys.ProcessArgs()` intrinsic: a program that calls it keeps the argc and argv the start code passes `main` (System V AMD64 ABI 3.4.1; the same on arm64) in a 16-byte global `__okay_args`; programs that do not call it are byte for byte unchanged. Empty in an `--emit obj` object (the host owns `main`). |
| `os.Write(fd, text)` | `okay.os` | okay.core's `WriteAll`, now public |
| `fs.ReadAll(path, ref String out) -> i64` | `okayscript/okay/fs.okay` (new, `okay.fs`) | openat(AT_FDCWD, path, O_RDONLY \| O_CLOEXEC), read until 0 (EINTR read again), close. 0, or the negative Linux error number (-2 no such file, -13, -21 a folder, -22 a path with a 0 byte): the error-as-value form until `throws` (section 4, 23.2 row 13). |
| `OPENAT` | the one OS-call table, `okayscript/native/src/Target.cpp` | x86-64 257, arm64 56 (asm-generic/unistd.h); no Windows function yet |
| `String.AppendBytes(p, n)` | `okayscript/okay/text.okay` | append raw bytes (the OS's) |
| `ParseF64Status(s, ref out) -> i32`; `ParseF64` now correctly rounded | `okay.text` | The nearest f64, ties to even, for any length of digits, and C's ERANGE rule (2: overflow to inf, or tiny after rounding to 53 bits and inexact, as glibc's strtod), which the lexer needs because `std::stod` throws exactly then. The first 800 significant digits are kept (a value halfway between two f64s has at most 767), a nonzero digit after them becomes a 1 in place 801; small cases are one exact f64 operation; the rest are exact on big integers: D * 10^e divided by 10^-e by long division to a 54-bit quotient and a remainder. This closes 22.6's "ParseF64 is correctly rounded only when ...". |
| big integers with a length | `okayscript/okay/core.okay` | `BigSet/BigMul/BigShl/BigMulPow10/BigCmp/BigAdd/BigSub` (the float printer's, 40 limbs) take the limb count and are public, plus `BigShr1` and `BigBitLength`; ParseF64 uses 160 limbs. One set of helpers, no second copy (rule 19c). |

**Windows:** `os.Args()` and `okay.fs` are refused while compiling for windows-x64 with OS2031 and a plain reason
(`bad/os_args_on_windows`, `bad/fs_on_windows`; the error points into `okay/os.okay` / `okay/fs.okay`). Next: Args from
kernel32's GetCommandLineW (split by the documented command-line rules), files through CreateFileW with a handle table
in `WindowsOs.cpp`. The OS2031 Windows message now lists the calls from the table instead of a fixed, stale list.

### 27.3 Bugs found in the C++ on the way (fixed, each with a test that failed first)

- **A number too large for a double crashed the native compiler.** `std::stod` throws `std::out_of_range` for a
  literal like a 400-digit number (or `0.000...1` so small it loses precision); the lexer let it escape, so
  `okayscript build` stopped with "terminate called" (exit 134), and the VM CLI said "bad number: stod" with no line.
  Now `Lexer::Number` reports `number out of range` at the number (`okayscript/tests/test_lexer.cpp`; native
  `bad/number_too_large`). The same for the right end of a range (`0..999...`), which SplitRanges reads with stod
  (`bad/range_number_too_large`, OS1001).
- **Kept as they are (the port does the same; changing them is the language owner's call):** a message holding a 0
  byte from the source ends there, because `what()` is a C string (`unexpected character '`); an interpolated string
  whose `{` hole runs to the end of a line ends at that line break, which it takes as its closing quote; `1e-5L` joins
  to `1e-5` and the `L` is dropped; a `\r` in the middle of a line does not move the column, so FixLiterals re-reads a
  string after it from the wrong byte (the source of a character or string literal after a lone `\r` on its line is
  then taken as written).

### 27.4 Tests and comparison (as run, linux-x64, 4 cores, the machine shared)

- `okayscript/native/tests/selfhost/run_selfhost.sh`: builds `lexdump.okay` with our compiler and runs it next to
  `lexdump_cpp` (`tests/selfhost/lexdump.cpp`: the same dump from `okayscript::Lexer` and `native::LexModule`, the
  latter now declared in `ModuleParser.hpp`), on every `.okay` file of the repository (372) and random inputs written by
  `lexdump_cpp --gen` (pieces of the language with random gaps and 0 bytes, random bytes, numbers of up to 800
  digits, ranges with huge ends, repository files with bytes changed, inserted, cut or truncated). The dumps must be
  byte for byte equal for Scan and for LexModule, and ParseF64Status must give strtod's bits and ERANGE status on a
  file of number texts (edges written out: halfway cases, DBL_MAX, DBL_MIN, the subnormals, 1e-330 to 1e310, exact
  decimal expansions of powers of two).
- Short run, in `bash okayscript/native/build.sh --test`: 372 files and 2,000 random inputs; Scan 108,024 tokens and
  1,356 errors, LexModule 105,275 tokens and 1,443 errors, 2,687 numbers: all equal (about 1 second).
- Full run (`run_selfhost.sh ... --full`, seeds 1, 2 and 3): 372 files and 20,000 random inputs each, all equal: Scan
  497,342 / 508,887 / 511,670 tokens with 13,626 / 13,614 / 13,567 errors; LexModule 472,329 / 481,832 / 477,364 tokens
  with 14,567 / 14,589 / 14,478 errors; 20,687 numbers each. Every error message occurs in the random set except
  ReadEscape's "unterminated string" / "unterminated character literal", which Scan always reports first.
- New programs in the exit test (all three targets): `run/parse_f64_exact` (the exact path and the edges, expected
  values from glibc's strtod), `bad/number_too_large`, `bad/range_number_too_large`, `bad/os_args_on_windows`,
  `bad/fs_on_windows`.

**Timings** (the 372 repository files, 60,144 Scan tokens / 59,364 LexModule tokens, lexed 20 times after reading,
whole-process wall clock, best of 3, six runs; C++ `g++ -O2`, OkayScript `--release`; the machine shared):

| | C++ | OkayScript | OkayScript is |
|---|---|---|---|
| Scan | 11.2 to 17.2 million tokens/s | 0.73 to 0.88 million tokens/s | 15 to 23 times slower |
| LexModule | 6.2 to 8.0 million tokens/s | 0.45 to 0.58 million tokens/s | 11 to 18 times slower |

Where the time goes (callgrind on 60 files): no inlining of the small methods (`Peek`, `Advance`: 13 percent), struct
copies of each 56-byte Token (List Push/Pop/Swap and okay.mem's CopyBytes: about 25 percent), local arrays that start
as zeros (ParseF64Status keeps 801 digit bytes), every index bounds-checked. They wait on the optimizer (23.2 row 25:
inlining across `this`, registers for small structs) more than on the port.

### 27.5 Not done, unverified

- Not done: Args and files on windows-x64 (above); the lexer as part of a compiler run (step 2, the parser, comes
  next and will read `List<Token>` from it); speed (above); a `okay.fs` write side, folders, metadata; `okay.os`
  environment, clocks, exit codes other than main's.
- Unverified: linux-arm64 runs of `lexdump.okay` (it compiles for arm64, and Args was checked in our simulator,
  which starts programs with one argument and has no files); real Windows and ARM64 machines.

### 27.6 Written from, and IP

`okayscript/src/Lexer.cpp` and `okayscript/native/src/ModuleParser.cpp` (our own code) for the port; the System V
AMD64 ABI (3.4.1, the process stack at entry) and the Linux man pages of openat(2), read(2), close(2) and the
asm-generic system call table for okay.os and okay.fs; IEEE 754 (round to nearest, ties to even; subnormals) and the C
standard's strtod (7.22.1.3, ERANGE) for ParseF64Status, with glibc's observed behaviour (tininess after rounding)
taken from running strtod, not from its code; RFC 3629 for UTF-8. glibc's strtod and g++ were used only as the
comparison in tests. No code from any other lexer, compiler or C library. **Possible IP conflicts:** none found.

## 28. okay.os and okay.fs on every target (2026-12-03)

23.2 row 14 (stage 7): the process and the file system for compiled OkayScript on linux-x64, linux-arm64 and
windows-x64, with real implementations on all three. Built on the local branch `local/okayscript-os` (from
`local/okayscript-selfhost`). Nothing in the engine, CMake, CI or releases uses it (rule 24a).

### 28.1 The design: one interface, one file per operating system

As section 8 planned: `okay.os` (`okayscript/okay/os.okay`) and `okay.fs` (`okayscript/okay/fs.okay`) never name an
operating system. They import `okay.os.layer`, and the compiler (`Driver.cpp`, `FindModule`) gives that one module name
the file of the target: `okayscript/okay/os/linux.okay` for linux-x64 and linux-arm64, `okayscript/okay/os/windows.okay`
for windows-x64. Both files have the same public functions with the same meaning (Args, Environment, Env, MonotonicNs,
UnixTimeNs, SleepMs, CpuCount, CurrentDir, Open/Read/Write/Close, Stat, MakeDir, Remove, Rename, ListDir, Run,
IsSeparator). Pure text rules that Windows needs but every target can test live in `okayscript/okay/os/cmdline.okay`
(`okay.os.cmdline`) and `okay.text` (UTF-16).

- **Linux** (`okay/os/linux.okay`): system calls through `okay.arch.linux_x64`, as before; the one OS-call table
  (`okayscript/native/src/Target.cpp`) got 14 rows with their arm64 numbers: GETDENTS64, STATX, MKDIRAT, UNLINKAT,
  RENAMEAT2, GETCWD, CLOCK_GETTIME, NANOSLEEP, SCHED_GETAFFINITY, PIPE2, DUP3, CLONE, EXECVE, WAIT4. Calls arm64 lacks
  are not used (fork: clone with only SIGCHLD; dup2: dup3; renameat: renameat2; stat: statx, whose layout is the same on
  every architecture), nor flags whose values differ (O_DIRECTORY). The environment is read after argv's 0, as the
  System V ABI lays the process stack out (3.4.1).
- **Windows** (`okay/os/windows.okay`): kernel32 functions declared with `extern "C"`. In the standard library of a
  windows-x64 program an `extern "C"` function is now a kernel32.dll import (`Check.cpp`; a program's own `extern "C"`
  is still for objects only, OS2040): the call goes to OkayCodegen's System V adapter `__okay_win_<Name>`, and the driver
  adds the name to the .exe's imports and the map (`Kernel32Imports`). The adapter learned imports with more than six
  arguments (`PeOptions::importArgs`; CreateFileW 7, CreateProcessW 10): the 7th and later are copied from the System V
  stack to the Microsoft x64 slots above the 6th. Text is turned from UTF-8 to UTF-16 and back (`okay.text`:
  `AppendUtf16`, `String.AppendUtf16`, RFC 2781; a lone surrogate becomes U+FFFD, bytes that are not UTF-8 are refused
  with -22). GetLastError codes become the Linux error numbers (`Errno`). The arguments are GetCommandLineW split by
  Microsoft's documented rules (`okay.os.cmdline.Split`); Run writes the command line with the inverse
  (`cmdline.Join`/`AppendArgument`) for CreateProcessW. Imports used: GetCommandLineW, GetEnvironmentStringsW,
  FreeEnvironmentStringsW, GetEnvironmentVariableW, SetLastError, GetLastError, QueryPerformanceCounter/Frequency,
  GetSystemTimePreciseAsFileTime (Windows 8 or later), Sleep, GetCurrentDirectoryW, GetSystemInfo, GetStdHandle,
  CreateFileW, ReadFile, WriteFile, CloseHandle, GetFileAttributesExW, CreateDirectoryW, DeleteFileW, RemoveDirectoryW,
  MoveFileExW, FindFirstFileW, FindNextFileW, FindClose, CreatePipe, SetHandleInformation, CreateProcessW,
  WaitForSingleObject, GetExitCodeProcess (33 imports with the 8 of the compiler's own layer).
- **Files are one i64 on both.** A Linux descriptor and a Windows HANDLE are both whole numbers that are never
  negative, so `fs.File` holds one i64 (`handle`, -1 when closed) and only `okay.os.layer` knows which it is; no handle
  table was needed. The compiler's IR layer (`WindowsOs.cpp`, READ/WRITE for descriptors 0 to 2 through GetStdHandle) is
  unchanged: okay.core's printing still uses it.
- **Errors** are typed errors since section 35: every okay.fs and okay.os function that can fail says
  `throws os.IoError`. Inside the standard library `okay.os.layer` still reports a failure as a negative Linux error
  number on every target (Windows' GetLastError codes are turned into those, `Errno`); `os.ErrorFromNumber` picks the
  IoError case (NotFound, NotAllowed, AlreadyExists, NotAFolder, IsAFolder, FolderNotEmpty, InUse, InvalidArgument,
  NameTooLong, NotOpen, NotAProgram, OtherDrive, NoSpace, OutOfMemory, TooManyOpen, PipeClosed, DeviceFailed, and
  `Other(number)` for the rest) and `os.ErrorText(e)` says it in words. (Until section 35 the public functions returned
  the numbers themselves.)

### 28.2 What a program can call

| Module | Functions |
|---|---|
| `okay.os` | `Args()`, `Write(fd, text)`, `Env(name, ref out) -> bool` (case-insensitive names on Windows), `EnvList()` (Windows' hidden `=C:` entries left out), `MonotonicNs()`, `UnixTimeNs()`, `SleepMs(ms)`, `Exit(code)`, `Run(program, args) -> exit code`, `RunCapture(program, args, ref output) -> exit code`, `CurrentDir() -> String`, `CpuCount()`, `CommandLine(program, args)`; errors (section 35): `IoError`, `ErrorText(e)`, `ErrorFromNumber(n)`, `Checked(n)`. Run, RunCapture and CurrentDir `throws IoError` |
| `okay.fs` | every function that can fail `throws os.IoError` (section 35): `ReadAll(path) -> String`, `WriteAll(path, data)` (create/truncate), `Append(path, data)`; `File` (owned, closed by its Cleanup): `Open(path)`, `Create(path)`, `OpenAppend(path)` give one, `f.Read(ref out, max) -> u64` (0 at the end), `f.Write(data)`, `f.Close()`, `f.IsOpen()`; `Info` and `Stat(path) -> Info` (size, isDir, modifiedNs), `Exists`, `IsDir` (bool, no error); `MakeDir`, `MakeDirs` (recursive), `Remove` (a file or an empty folder), `RemoveAll`, `Rename` (replaces); `ListDir(dir) -> List<String>` (sorted by bytes, no `.`/`..`); path text: `Join`, `FileName`, `Parent`, `Extension`, `IsSeparator` ('\' too on Windows) |
| `okay.os.cmdline` | `Split(line)`, `AppendArgument(ref line, arg)`, `Join(program, args)`: Microsoft's command-line rules |

Run: Linux finds a name without '/' through PATH, starts it with clone(SIGCHLD) and execve, reports an execve failure
through a close-on-exec pipe (so a missing program is -2, not exit 127), waits with wait4; a program ended by a signal
gives 128 + the signal. Windows: CreateProcessW with no application name (Windows' own search), the standard handles
passed with STARTF_USESTDHANDLES (made inheritable), the captured output through CreatePipe, WaitForSingleObject and
GetExitCodeProcess.

### 28.3 How it is tested on the three targets

- **linux-arm64, in the simulator:** OkayCodegen's AArch64 simulator (`tools/okaycodegen/tests/arm64_sim.hpp`) got a
  system call hook, the program's arguments and environment laid out on its stack as Linux does, and register/memory
  access for the hook; `okayscript/native/tests/arm64_run.cpp` uses it to do the program's calls with this machine's
  kernel (the arm64 number turned into the same call; the structures are the generic UAPI ones, identical on both;
  the four open flags whose values differ are translated). So files, folders, clocks and pipes are real; clone with
  SIGCHLD is fork of the simulator, and execve of an AArch64 ELF starts the simulator again on it (`--argv0`).
- **windows-x64, with stand-ins:** the new kernel32 functions have stand-ins written in OkayScript
  (`okayscript/native/src/kernel32_standins.okay`, built into the compiler): in a `--windows-stand-ins` build of a
  program that imports more than the compiler's own layer, the driver compiles that file for linux-x64 as an object,
  renames its symbols (`__okay_si.`) and adds it to the module (`AddStandIns`). OkayCodegen's stand-in for such a
  function checks the Microsoft x64 promises as before (rsp 8 mod 16, shadow space) and calls `__okay_standin_<Name>`
  with the address of the argument slots (`windows_pe.cpp`, `standIn`); `__okay_standin_start` gets the Linux start
  stack. Each stand-in does the documented job with Linux calls and sets the last error as Windows would (a folder
  opened as a file is ERROR_ACCESS_DENIED, a pipe whose writer is gone ERROR_BROKEN_PIPE, ...). A started program gets
  its exact command line in OKAY_STANDIN_COMMAND_LINE, which its GetCommandLineW gives back. Not modelled (written at the
  top of the file): inheritance flags, share modes, file times other than the last write, the sizes and times of
  WIN32_FIND_DATAW, waits other than INFINITE, Windows' program search. The real .exe never holds the stand-ins;
  check_pe checks its imports against the map.
- **Exit-test programs** (all three targets, the same expected output): `run/os_cmdline` (the splitting rules on 12
  lines worked out by hand from Microsoft's page, two round trips of nine awkward arguments, UTF-16 with a surrogate
  pair, a lone surrogate, bytes that are not UTF-8), `run/fs_files` (whole files, an open File in 1,000 writes and 4
  reads, append, Stat, MakeDirs, sorted ListDir, Rename over a file, Remove of full and empty folders, RemoveAll, the
  error numbers, path text; in the folder OKAY_TEST_DIR that `run_tests.sh` now gives every program),
  `run/os_clock` (clocks, sleeping, CPU count, current folder, environment), `run/os_process` (the program starts
  itself with arguments that need quoting, captured and not, exit code 7, and a missing program: -2). They are also in
  `tests/target_programs.sh`, so `okaycodegen-run` runs them on a real Windows and a real ARM64 machine.
- **bad/**: `os_args_on_windows` and `fs_on_windows` became `process_args_on_windows` (ProcessArgs itself on Windows:
  OS2031) and `openat_on_windows` (a Linux call with no Windows function: OS2031), since okay.os and okay.fs now build there.
- **Comparison with C++** (`okayscript/native/tests/compare/fs/run_fs_compare.sh`, run by `build.sh --test`):
  `fs_walk.okay` and `fs_walk.cpp` (<filesystem>, <fstream>) walk `okayscript/` (without build folders) and print every
  file's path, Stat size, line count, word count and FNV-1a hash, the totals, then copy the largest file in 64 KiB
  pieces through two open Files, compare and remove it.

### 28.4 Results (as run, linux-x64 machine, 4 cores, shared)

- `run_fs_compare.sh`: the OkayScript output equals the C++ output byte for byte on linux-x64, linux-arm64 (simulator)
  and windows-x64 (stand-ins): 796 files, 41 folders, 1,724,897 bytes, 51,030 lines, 228,460 words; the 179,487-byte
  copy the same. Time (linux-x64, `--release`, best of 3): OkayScript 0.089 s, C++ -O2 0.022 s; the per-byte loop
  (counting and hashing) is where it goes: no inlining of `WrappingMul`, every index checked (23.2 row 25).
- `JOBS=1 bash okayscript/native/build.sh --test`: for each of linux-x64, linux-arm64 (simulator) and windows-x64
  (stand-ins, plus check_pe on the real .exe): native programs 125 passed, panic programs 30 passed, bad programs 150
  passed, 0 failed; interop 4 passed; the selfhost short run the same dumps; okay.math PASS on all three; the four new
  programs also give the same output with `--no-opt`. `bash tools/okaycodegen/build.sh --test`: every suite 0 failed
  (the adapter of an import with at most six arguments is byte for byte the old one).

### 28.5 Not done, unverified

- Unverified: everything on a real Windows machine and a real ARM64 machine until `okaycodegen-run` runs the four new
  programs there (the stand-ins and the simulator are models; the stand-ins could share a wrong idea of a Windows
  function with the layer). Windows: console code pages, paths over 260 characters (no `\\?\` prefix), handles that are
  not inheritable in the caller's console.
- Not done: Run without waiting (a process handle), standard input to a child, timeouts; file times other than the
  last write, permissions, symbolic links (Stat follows them; ListDir lists them as names); a monotonic clock that
  counts sleep on Linux (CLOCK_BOOTTIME). (Environment changes, a working folder for Run, seek and reads at an offset,
  and buffered `okay.io` were done on 2026-12-06: section 75.)
- `extern "C"` in a program's own module on windows-x64 stays refused; only the standard library imports kernel32.

### 28.6 Written from, and IP

Linux: the man pages of openat, read, write, close, getdents64, statx, mkdirat, unlinkat, renameat2, getcwd,
clock_gettime, nanosleep, sched_getaffinity, pipe2, dup3, clone, execve, wait4, and the kernel's system call tables
(x86-64 `syscall_64.tbl`, the generic `asm-generic/unistd.h`), the System V AMD64 ABI 3.4.1. Windows: Microsoft Learn's
Win32 reference pages of the 33 kernel32 functions above, their structures' documented x64 layouts, "System Error
Codes" and "Parsing C command-line arguments"; UTF-16 from RFC 2781. FNV-1a's constants (offset basis and prime) are
the published parameters of that public-domain hash, used in the test only. g++ and its <filesystem> were used only to
build the C++ side of the comparison. No code from any C library, runtime or other project. **Possible IP conflicts:**
none found (kernel32 function names, structure layouts and error codes are interface facts needed to call Windows).

## 29. Stage 4 completion: interfaces, closures, operators (2026-12-03)

Rows 5, 10, 11, 18 and 19 of 23.2, with the decisions of 23.4. Every part has run, panic and bad tests, run on
linux-x64, linux-arm64 (simulator) and windows-x64 (stand-ins and the PE structure check). Our own code, written from
this design note; no other compiler's or language's code or names were used.

### 29.1 What works

- **Field starting values** (`i32 hp = 100` in a struct). The checker gives the struct a hidden `$init` method that
  sets them; `T()`, `T(args)` (before Init), arrays without a value and struct literals that leave a field out use
  them. The value is worked out in the struct's module. A panic in one is reported in `S.$init`.
- **Default argument values** (`void Hit(i32 n = 1, str why = "")`). Only the last parameters; never on `ref`
  (OS2066). Each value is checked where it is written and again at each call that leaves it out, in the module of
  the function (so a constant there is that module's). No function overloading (23.4).
- **Operators on value structs** as methods with fixed names (23.4): `Plus`, `Minus`, `Times`, `Divide`,
  `Remainder`, `Negate`, `Equals` (`==`, `!=`), `Compare` (`<`, `<=`, `>`, `>=` all from one method that returns a
  signed number), and `Get`/`At` for `x[i]` (At where the place is changed; `List` and `Map` have them, so
  `list[i] = v` works). `a += b` is `a = a + b`. Arithmetic and comparison are refused on a struct that needs cleanup
  (OS2065): they would copy it. Indexing is allowed on any struct, as it lends a place and copies nothing.
- **Function values and lambdas.** `(i32, i32) => bool` is a type. A function named on its own is a value (not a
  generic, unsafe, C-convention or `ref`-parameter one). `(i32 a) => a + 1`, `(a, b) => a < b` (types from the function
  type it goes to), `() => { ... }`. A lambda borrows the names it uses and can change them; it can only be passed to a
  parameter or kept in a local variable (OS2064 otherwise), and a name a kept lambda borrows cannot move out while the
  lambda lives. `own (..) => ..` (or `own` before a lambda argument) keeps copies, moving in the ones that need
  cleanup; it can be returned, stored in a field and given away. A value is 16 bytes {code, env}: env is 0, the
  addresses of what it borrows (in the frame), or a block from `okay.mem` that starts with its cleanup function. A call
  through a value passes env as the last integer argument (a plain function ignores it). `export "C"` refuses
  function values (OS2041): C cannot call a closure.
- **`List.SortBy(before)`**: `Sort()` is now `SortBy((a, b) => a < b)`, one sort (introsort, as before). The sort now
  only swaps items, so a list of `String`s can be sorted too.
- **Interfaces** (2.3). `interface Shape { f64 Area(this) void Grow(ref this, f64 by) }`; `struct Circle : Shape,
  Named` must have each method with the same `this`, parameters and result (OS2063). A value of type `Shape` owns its
  struct in a block of its own (like `Box`, so the struct's Cleanup runs) and calls through a vtable [cleanup, size,
  struct, methods in the interface's order]. Given to a read parameter, a struct is only looked at (a vtable without
  cleanup, no block). Constraints: `f64 AreaOf<T: Shape>(T s)`, `T: Shape + Named`, also on generic structs; a generic
  function with constraints is checked once with `T` having only the interfaces' methods, then each instance is
  compiled with direct calls; a type argument must implement them (OS2062). `x is Circle`, `if (x is Circle c)` (c
  reads the struct inside) and `x as Circle`, which gives `Circle?`: `T?` is okay.core's new `Optional<T>`
  (`None`, `Has(T value)`).

### 29.2 The Vec3 port and comparison

`okayscript/engine/math/vec3.okay` ports `okay::Vec3` with the operators and a default argument (`SmoothDamp`'s
`maxSpeed`). `tests/okayscript_compare/interop/vec3_compare.cpp` (in `run_interop.sh`) calls 23 functions of both on 100,000 random
inputs each (zero vectors, values near `Mathf::Epsilon`, large values, negative zero): **0 differ** on every
function, bit for bit. Not ported: Angle, SignedAngle and Slerp (they use the C library's acos, sin and cos, which
okay.math does not match bit for bit).

Timings (this machine, best of 5; `OKAY_INTEROP_TIMING=1`): a 1,000,000-step loop of SmoothDamp, Cross, Normalized,
Dot, Reflect and Distance: **C++ -O2 0.014 s, OkayScript 0.32 s (about 22 times slower)**, the same with
`--release`. Every Vec3 is passed and returned through memory and every method is a call; row 25 (floats in
registers, inlining) is what closes this. `List.Sort` through a comparator: `tests/compare/list_bench` went from
0.138 s to 0.207 s (C++ 0.065 to 0.081 s on the same runs), because each comparison is now a call through a function
value; inlining a lambda that captures nothing (row 25) would win it back.

### 29.3 Not done, and limits

- Default bodies, `extend`, an interface that extends another, a generic struct that implements an interface and
  generic interfaces: built in section 47.
- `as` only for structs without cleanup; use `if (x is T name)`.
- Lambda parameters are read only; a function value cannot be compared or printed.
- A panic inside a default argument taken from another module shows the caller's file with the callee's line.
- A lambda that borrows a name and is passed in the same call that moves that name is not caught.
- The constraint error (OS2062) points at the constraint, with "used at" the call.
---

## 30. Stage 10: threads (2026-12-03)

Threads in compiled OkayScript on linux-x64, linux-arm64 and windows-x64 (section 11 stage 10, 23.2 row 16, 23.4
`threadlocal`). Built on the local branch `local/okayscript-threads`. Nothing in the engine, CMake, CI or releases
uses it (rule 24a).

### 30.1 What was built

- **`spawn F(args)`** (an expression; also a statement) runs the function F on a new thread and gives a
  `thread.Handle<R>` (`import okay.thread` is required, OS2080). `Join()` waits and gives F's result (`thread.NoResult`
  for a function without one); a Handle that ends without Join waits for its thread there, so a thread never outlives
  what it was given. `thread.Current()` and `Handle.Number()` give thread numbers (main is 0). Arguments are moved into
  the thread: each must be Transferable (30.2), `ref` and read-borrowed values that need cleanup cannot be passed
  (OS2081), and methods are not spawned yet (OS2080: write a function that takes the value with `own`). **Closures
  (section 29) plug in at one place:** the compiler makes one entry function per spawned function (`__okay_spawn.NAME`: ThreadEnter,
  the arguments read from the thread's block, F, the result stored, ThreadLeave); a closure is a function plus an
  environment, so `spawn` of a closure value becomes an entry that passes the environment as F's first argument, with
  the same block, Transferable check on the captured values, and Handle.
- **The thread's block** (okay.thread): one heap block per thread: its own address (the thread pointer points here),
  the Linux tid word (CLONE_CHILD_CLEARTID: the kernel clears it and wakes a futex when the thread is gone), the
  Windows done word, the thread number, the stack mapping, then the thread-local variables, then F's result and
  arguments. **Start:** Linux: a 1 MiB stack from mmap with a 1 MiB no-access guard below it (mprotect PROT_NONE),
  then `clone(CLONE_VM|FS|FILES|SIGHAND|THREAD|SYSVSEM|CHILD_CLEARTID)` through a small inline stub (`__okay_thread_start`
  in OkayCodegen's x64 and arm64 selectors: the child pops the entry and the block from its new stack, clears the
  frame pointer and calls the entry). Windows: `CreateThread` (Windows gives the stack and its own guard page), the
  handle closed at once. **End:** Linux: `exit` (this thread only), the joiner then unmaps the stack and frees the
  block; Windows: the done word, a wake, `ExitThread`. Programs now end with `exit_group` (Linux x64 231, arm64 94)
  so the end of main ends every thread, as ExitProcess does on Windows.
- **Thread pointer and `threadlocal`.** `threadlocal i64 counter = 5` is a module variable with one copy per thread,
  each starting from the starting value (a copy of `__okay_tls_image`). It lives in the thread's block at a fixed
  offset from the thread pointer: `fs` (arch_prctl ARCH_SET_FS) on x86-64 Linux, read with `mov rax, fs:[0]`;
  `TPIDR_EL0` (MSR/MRS) on arm64; one `TlsAlloc` slot on Windows. The main thread's block is a data global
  (`__okay_main_block`) set at main's entry, only in programs that use threads (others are byte for byte unchanged).
  Our own block, not the platforms' TLS formats (ELF TLS sections, the PE TLS directory): we have no C library or
  loader that would read those. A threadlocal variable cannot hold a value that needs cleanup (OS2085: nothing would
  clean it when the thread ends), nor be `const`; in `--emit obj` there are no threadlocals and no threads (OS2087:
  the host's C library owns the thread pointer there).
- **`okay.sync`** (`okayscript/okay/sync.okay`): `Order` (Relaxed, Acquire, Release, AcqRel, SeqCst); `Atomic<T>` for
  whole numbers of 1, 2, 4 and 8 bytes, bool, char, plain enums and raw pointers (OS2086 otherwise): Load, Store,
  Exchange, CompareExchange, Add, Sub (wrapping), And, Or, Xor, and `sync.Fence`; `Mutex<T>` (the data lives inside;
  `Lock()` gives a `Guard<T>` whose `At()`/`Get()` reach the data and whose Cleanup unlocks); `Channel<T>` (bounded:
  Send waits while full, Receive while empty; Close; items left are cleaned up); `Shared<T>` (one value read by many
  threads, an atomic owner count; `Clone()`). Locks are a 32-bit word with three states (0 free, 1 held, 2 held with
  waiters) over futex wait/wake; channels add two notice words. `thread.ParallelFor(job, count, parts)` runs
  `job.Get().Run(first, end)` over `parts` ranges on their own threads and joins them (a form that takes a function
  value comes with closures).
- **Atomics are CPU instructions**, as OkayCodegen builtins expanded inline (`__okay_atomic_*`): x86-64 loads are
  plain `mov` (already acquire), release stores `mov`, sequentially consistent stores `xchg`, read-modify-writes
  `lock xadd`/`xchg`/`lock cmpxchg`, the fence `mfence`; arm64 loads `LDAR`, stores `STLR`, read-modify-writes
  `LDAXR`/`STLXR` loops (new encoder functions `ldar`/`stlr`), the fence `DMB ISH`. Every operation does at least what
  its Order asks (stronger is allowed by the C11/C++11 model); And/Or/Xor are compare-exchange loops.
- **Windows:** the OS layer (`WindowsOs.cpp`) gets FUTEX, SCHED_YIELD and MPROTECT as kernel32 calls, only in programs
  that use threads: futex wait/wake become 64 buckets of an SRW lock and a condition variable
  (`AcquireSRWLockExclusive`, `SleepConditionVariableSRW`, `WakeAllConditionVariable`; the word is compared under the
  bucket's lock, so no wake is lost), `SwitchToThread`, `VirtualProtect`, plus `TlsAlloc`/`TlsGetValue`/`TlsSetValue`,
  `CreateThread`, `CloseHandle`, `ExitThread`. Not `WaitOnAddress`: it lives in an api-ms DLL, and our programs import
  only kernel32.dll (check_pe). The stand-in ELF (`--windows-stand-ins`) got Linux stand-ins for all twelve, which make
  real Linux threads, so every Windows test runs here with real concurrency. Their SRW lock is a three-state futex lock (0 free, 1 held,
  2 held with waiters), so a waiting thread sleeps in the kernel instead of spinning with sched_yield.
- **The heap** (`okay/mem.okay`) is thread-safe: the first `spawn` calls `mem.ShareHeap()`, and from then on Alloc and
  Free take a spin lock (test and test-and-set, PAUSE/YIELD while waiting). In a program with no `spawn` the check is a compile-time
  false and costs nothing; before any thread starts it is one load and compare of `heapShared` (30.4 has the cost).
- **Panics on any thread** print `panic in thread N: message` and that thread's stack trace (it stops at the thread's
  entry function), then end the whole process with exit code 70; a second panicking thread waits so the traces do not
  mix. Main's panics still print `panic: message`.
- **The ARM64 simulator** (OkayCodegen `tests/arm64_sim.hpp`) runs threads: clone (needs CLONE_VM, SIGHAND and THREAD;
  CLEARTID), exit, exit_group, futex wait/wake, sched_yield, gettid, real munmap; TPIDR_EL0; LDAR/STLR; one exclusive
  monitor per thread that a switch clears, so a STXR after another thread ran fails as on hardware; a deadlock (every
  thread waiting) ends the run. Threads switch after a seeded random number of instructions (1 to 64; `OKAY_ARM64_SEED`
  sets the seed), so each seed is a different interleaving. It is a model of an interleaving machine, not of the Arm
  memory model's reorderings: it checks the programs' logic and the instruction sequences, not their barriers.

### 30.2 The checks (compile time)

- **Transferable** (may move to another thread): numbers, bool, char, enums, `str` literals, arrays and structs of
  Transferable values, `String`, `List`/`Map`/`Box` of Transferable, and okay.sync's own types; not raw pointers, not a
  `str` that is not a literal (it may point into a String that ends), not `Handle` (it is Transferable but not
  Shareable). **Shareable** (read by several threads at once): `Atomic`, `Mutex`, `Channel`, `Shared`, and immutable
  plain data. `spawn` arguments must be Transferable (OS2082), `Mutex<T>`/`Channel<T>` contents Transferable (OS2082),
  `Shared<T>` contents Shareable (OS2083).
- **Data races on module variables (OS2084):** the checker walks every function a spawned function can call; a module
  variable used there outside `unsafe` is an error unless it is `threadlocal` or synchronized (`Atomic`, `Mutex`,
  `Channel`, arrays and structs of them), and a synchronized one may not be assigned whole. Not followed (a gap): the
  implicit Cleanup calls, and the main thread's own uses (they race only with a thread that also uses the variable,
  which the walk already reports).
- Error codes: OS2080 spawn misuse (not a call, a method, no `import okay.thread`), OS2081 lending to a thread, OS2082
  not Transferable, OS2083 not Shareable, OS2084 data race on a module variable, OS2085 threadlocal misuse, OS2086
  Atomic of a wrong type, OS2087 threads in `--emit obj`.

### 30.3 Exit test

- **Programs:** 16 run programs (`okayscript/native/tests/run/thread_*.okay`: results of every type through Join,
  atomic counters, atomic operations on every width, Mutex counters and a Mutex<List>, a channel pipeline and a
  three-stage pipeline with Strings, parallel sum and histogram through ParallelFor, a read-only List shared by four
  threads, owned values in and out, Join at the end of a scope, 64 threads and then 200 started and joined one by one
  with zero live blocks after, release/acquire message passing, thread numbers and threadlocal copies), 1 panic program
  (`panic/thread_panic.okay`) and 19 bad programs (`bad/thread_*.okay`, every code of 30.2).
- **Every target:** `JOBS=1 bash okayscript/native/build.sh --test` runs them once per target in `run_tests.sh`, then
  10 more runs each natively and with the Windows stand-ins and 3 seeds in the simulator (`tests/thread_stress.sh`,
  the short run). **The 1,000-run test:** `bash okayscript/native/tests/thread_stress.sh build/okayscript
  build/arm64_run` (RUNS=1000; linux-arm64 with seeds 1 to 1,000). Results in 30.5.
- **Real machines:** `tests/target_programs.sh` now writes every thread program for windows-x64 and linux-arm64, so
  `.github/workflows/okaycodegen-run.yml` runs them on a real Windows x64 runner (CreateThread, SRW locks, TLS slots)
  and a real ARM64 Linux runner (clone, futex, TPIDR_EL0, LDAXR/STLXR on real out-of-order cores).

### 30.4 The cost for code with one thread (owner rule 2b)

`allocbench` (20,000,000 Alloc/Free pairs of mixed small sizes, `--release`), before and after, on the same machine
(4 cores, shared with other work, load 6 to 9, so wall times are noisy; the instruction counts of the ARM64 simulator
are exact and the same on every run):

| Program | linux-arm64, instructions (2,000,000 pairs) | linux-x64, user CPU, best of 10 |
|---|---|---|
| before (the compiler without threads) | 747,714,969 | 0.194 to 0.199 s |
| after, a program that starts no thread | 747,714,969 (identical) | 0.179 to 0.185 s (noise) |
| after, a program that starts a thread later (the loop runs before it) | 813,716,378 (+33 per pair, +8.8 percent) | 0.205 s (about +5 percent) |

How: the heap's check is `sys.ThreadsUsed() && heapShared != 0`. `sys.ThreadsUsed()` is a constant the compiler writes
once the whole program is checked (`P.usesThreads`), so in a program without threads the check and the locked path
are removed by the optimizer and Alloc and Free are the same code as before. In a program with threads the check is one
load and one branch; the locking itself (the compare-exchange, the release store, reading the thread pointer) sits in
`SharedAlloc`/`SharedFree`, outside Alloc and Free, because OkayCodegen's register allocator treats the atomic builtins
as calls and their presence in Alloc cost 30 instructions per call even when they never ran (measured: 873,714,969).
The lock word holds the holder's thread pointer, so the holder runs Alloc's own code inside the lock and nothing is
written twice. Other changes leave single-threaded code as it was: `ThreadPointer()` is the constant 0 and the start
code sets no thread pointer in a program without threads; `exit_group` instead of `exit` is one different number.

### 30.5 Results

- **The full test** (`JOBS=1 bash okayscript/native/build.sh --test`, after the merge of sections 28, 29 and 31): on
  each of linux-x64, linux-arm64 and windows-x64 147 native, 37 panic and 208 bad programs passed, 0 failed; interop 5,
  lsp 49, selfhost and okay.math as before; the short thread stress 160 + 48 + 160 runs, 0 failed.
- **The 1,000-run test** (every run's output and exit code compared): linux-x64 16,000 runs (16 programs x 1,000),
  0 failed; windows-x64 with the stand-ins 16,000 runs, 0 failed; linux-arm64 in the simulator with seeds 1 to 1,000
  (every seed a different interleaving): 16,000 runs (two processes of seeds 1 to 500 and
  501 to 1,000), 0 failed, in about 1 hour 55 minutes (the programs built before the merge of sections 28, 29 and 31;
  the x64 runs used the merged compiler).
- **Two bugs the stand-ins found and fixed on the way:** (1) the x64 writers laid the first writable global right after
  the read-only bytes at any offset (`Image::dataAlign` was 1), so the Windows futex table was misaligned, futex(2)
  refused every wait with EINVAL and the waits became busy loops (a three-stage channel program took 24 s instead of
  0.2 s; the answers were right). Every global is now 8-aligned on every target (`tests/test_objfile.cpp` checks it,
  and fails with the old alignment). On real Windows the SRW locks of that table were misaligned too. (2) the stand-in
  SRW lock spun with sched_yield; it is now a three-state futex lock (30.1).
- **Comparison with C++** (`tests/compare/run_compare.sh`, `thread_sum`: four threads each hash a quarter of
  200,000,000 numbers into a sum and a 256-bucket histogram and return them through Join; the C++ one uses std::thread,
  g++ -O2): the same
  checksums `6553505707764 25500000477 200000000`. Best of 5, wall clock, 4 cores shared with other work: OkayScript
  0.276 to 0.311 s against C++ 0.080 to 0.082 s (load 5 to 9); 1.044 s against 0.244 s in a later run (load 11). The
  gap is OkayCodegen's code for the hash loop (the one-thread list benchmark in the same runs: 0.118 against 0.082 s),
  not the threads: both start four threads once and share nothing while they run.
- **Probes:** a thread that recurses past its stack ends with SIGSEGV (exit status 139); threads with okay.fs work on
  all three targets.

### 30.6 Security

- **Data races:** checked at compile time as in 30.2 (arguments, the contents of Mutex, Channel and Shared, module
  variables reached from a thread). `Shared<T>.Get()` lends the value to read only: changing a shared `List` through
  it is refused (OS2006). A `Guard` cannot leave the function that locked (OS2088: no result, field, generic argument
  or List of one), so it cannot outlive its Mutex across functions. Inside okay.sync, okay.thread and okay.mem the code is
  `unsafe` and was checked by hand: every shared word is read and written with the atomic builtins, the channel's
  fields change only under its lock, the heap's lists only under the heap lock.
- **Closed 2026-12-08 (the language audit's UH-1 to UH-5 and CRASH-1):**
  - UH-2: `Lock()` on a temporary Mutex is refused (OS2088), and so is `Lock()` on a Mutex inside an object of a class
    that is not `shareable` (another reference to the object could replace the Mutex while the Guard holds it).
  - UH-3: a Guard kept in a local variable is tied to the local variables its Mutex is inside (`VarInfo::guardOf`, set
    from the `Lock()` call's receiver, through fields, array items, `ref` locals and `ref` results such as
    `shared.Get()`); replacing, moving or lending one of them with `ref` while the Guard is in scope, set and not moved
    is OS2088 (only for a place that holds a Mutex: another field of the struct is free). A module variable's Mutex
    cannot be replaced or lent with `ref` at all: any function or thread may hold a Guard of it.
  - UH-4: the race walk follows a call through an interface value to the method of every type that implements it.
  - UH-5: the race walk follows the destructors each reached function's values run when they end (its variables and
    its temporaries: their own Cleanup and those of their fields, List and Box items, enum cases and every type that
    implements an interface they hold). Calls through function values and lambdas were already followed.
  - CRASH-1: Transferable and Shareable had no case for an interface type (the checker crashed on one at a thread
    boundary). An interface value is Transferable (Shareable) only when every type in the program that implements it
    is; the error names the type. The uses are recorded per interface, and an implementation the checker meets later (a
    generic struct's instance, `extend`) is checked against them (OS2082/OS2083 at its declaration).
  - UH-1 (section 38): a `string_view` or slice argument made from a place inside a class object (`d.text.AsStr()`,
    `b.items.Items()`, a slice of it, a call's view result made from it) marks the object busy to read for the call, as a
    place lent to read does: replacing or growing that place through another reference to the object inside the call
    panics instead of freeing the bytes the view shows (`Lower.cpp` `ViewPlaces`/`LendViews`).
  - A constant `Order` that an Atomic's Load (Release, AcqRel) or Store (Acquire, AcqRel) cannot take is OS2086 while
    compiling (a value worked out while running still panics).
- **Known gaps:** `unsafe` code is trusted. A Guard is tied to whole local variables: replacing a second Mutex field of
  the same struct while a Guard of the first lives is refused too (safe, stricter than needed).
- **Stack overflow:** a new thread's 1 MiB stack has a 1 MiB guard of no-access pages below it on Linux; running off
  the end ends the process with SIGSEGV (checked: a thread recursing 100,000,000 deep with 512-byte frames ends with
  signal 11, exit status 139, nothing overwritten). There is no message: a fault handler that prints the thread's trace
  is not done. OkayCodegen does not probe the stack on Linux, so a single frame over 1 MiB could still jump the guard
  (on every thread, main included). On Windows the stack and its guard page are Windows' own, and the code probes
  every page of a large frame (`__chkstk`'s job, select.cpp).
- **Handles and system calls:** every result is checked: mmap, mprotect (the guard), clone and CreateThread failures
  panic with a message instead of running on; a Handle's block is set to 0 after Join (Join takes the Handle by `own`,
  so it cannot be joined twice), and a Handle that is not joined waits in its Cleanup before the block and stack are
  freed, so no thread runs on freed memory. Windows thread handles are closed at once (the block is the join point).
- **Panics:** the second thread to panic waits forever (an atomic exchange on `panicking`) while the first prints and
  ends the process with `exit_group(70)`/ExitProcess(70), so the output is never mixed and no thread runs on after a
  panic.

### 30.7 Not done, unverified

- Not done: spawning methods and function values kept in variables (lambdas written at the spawn and the structured
  calls are done: section 71; the race walk follows function values, interface calls and destructors since 2026-12-08);
  a trace for a thread that runs off its stack;
  thread-local variables that need cleanup; a heap lock that sleeps (it spins with PAUSE/YIELD, so a thread waits
  out the holder's time slice when there are more threads than cores); threads in `--emit obj`. (`Once`, `WaitGroup`, `Condition`, read-write locks, timed waits and a thread pool: section 119.2.) (User `class` types: only a `shareable class`
  is Transferable or Shareable, section 38.)
- Unverified: real Windows (CreateThread, SRW locks, TLS slots, the real kernel32; the stand-ins model them with Linux
  threads) and real ARM64 hardware (the simulator interleaves but does not reorder memory, so the barriers of the
  arm64 atomics are checked only against the Arm ARM, not on a weakly ordered machine). Both run when the
  okaycodegen-run workflow is dispatched with these programs. The timings above were taken on a loaded machine.

### 30.8 Written from, and IP

The Linux manual pages clone(2), futex(2), mmap(2), mprotect(2), arch_prctl(2), exit(2), exit_group(2),
sched_yield(2) and the asm-generic and x86-64 system call tables; Microsoft's public documentation of CreateThread,
ExitThread, CloseHandle, TlsAlloc/TlsGetValue/TlsSetValue, the SRW lock and condition variable functions,
SwitchToThread and VirtualProtect, and of the x64 calling convention; the Intel SDM (vol. 2 encodings of LOCK
CMPXCHG/XADD, XCHG, MFENCE, PAUSE, MOV with FS; vol. 3 8.2 memory ordering) and the Arm Architecture Reference Manual
(LDAR, STLR, LDAXR/STLXR, YIELD, DMB, MRS/MSR TPIDR_EL0, the exclusive monitor, B2 memory model); the C11/C++11 memory
model as published (orders and what each guarantees); the three-state futex lock and the test-and-test-and-set spin
lock as textbook algorithms. The stand-in machine code was encoded by hand from the SDM. No code from any C library,
threading library, runtime or other language. **Possible IP conflicts:** none found.

## 31. Editor support: `okayscript lsp` and VS Code (2026-12-03)

The owner asked (2026-12-03) to write, build and run `.okay` files in VS Code on Windows, with errors and completion.
Three parts, on the local branch `local/okayscript-vscode`.

### 31.1 `okayscript.exe` for Windows

- `okayscript/native/build.sh --windows` cross-compiles the native compiler (the same sources: OkayCodegen, okay-ms's
  linker parts, the VM command line and `okayscript/native/src`) with the MinGW release compiler
  (`x86_64-w64-mingw32-g++`, win32 threads, rule 21a) into one static `build-win/okayscript.exe`. It is THE
  `okayscript` command: `build`, `check`, `run`, `lsp`, and every older use (`okayscript file.okay`, `--compile`, ...)
  goes to the unchanged VM command line, as on Linux.
- On Windows the default target is `windows-x64` (`HostTarget()`, `Target.hpp`); `run` writes the program to `%TEMP%`
  and starts it with `_spawnv`, arguments quoted by the rules of `CommandLineToArgvW` (Microsoft's documented parsing
  rules). Import paths accept `\` as well as `/`.
- The standard library is inside the compiler (`StdFiles.hpp`), so compiling needs no files. The `.okay` files of
  `okay/` are shipped beside `okayscript.exe` for reading and for go to definition; the server finds them through
  `$OKAYSCRIPT_LIBRARY`, else `okay/` beside the program, else the source tree's `okayscript/okay`.
- Test builds only (`.github/workflows/dev-build.yml`, "Build okayscript.exe ..."): `Tools/okayscript.exe` (this one
  replaces the CMake-built script runner in the test build), `Tools/okay/`, `Tools/okayscript-vscode.vsix`, put in
  before the installer is made, so the installer carries them; also in the `dev-dist` artifact. `release.yml` and
  `scripts/build-windows-dist.sh` are unchanged (rule 24a keeps OkayCodegen out of releases until the owner says).
- The cross-compile was built here with MinGW 13 (win32 threads) and is a PE32+ x86-64 console program. **Running it
  on Windows is unverified** (no Windows machine here).

### 31.2 `okayscript lsp` (`okayscript/native/src/Lsp.cpp`)

Written from the Language Server Protocol specification 3.17: the base protocol (Content-Length headers, JSON-RPC
2.0), `initialize`/`initialized`/`shutdown`/`exit`, full text sync (`didOpen`, `didChange` with change kind 1,
`didClose`), `publishDiagnostics`, `hover`, `definition`, `completion`, `documentSymbol`; positions in UTF-16 units
(the protocol's default `positionEncoding`), converted from the compiler's 1-based byte columns.

- **One front end, no second checker.** The loading of imports, the parse and the check moved from `Driver.cpp` into
  `Frontend.hpp`/`Frontend.cpp` (`CheckSource`, unchanged in behaviour), used by `okayscript check` and by the server,
  which passes the editor's unsaved text for open files. The import search picks `okay.os.layer`'s file for the target
  (section 28) there too, so the server checks for the machine it runs on (`HostTarget()`), and the kernel32 stand-ins
  of `--windows-stand-ins` are checked through it as well. JSON is read and written with the language's own JSON code
  (`CoreBuiltins.hpp`: `detail::JsonReader`, `detail::JsonEscape`); the engine's `okay::json` cannot be used here
  because nothing under `okayscript/` may include an engine header (`okayscript_no_engine`).
- **Diagnostics:** the checker stops at the first mistake, so there is at most one, with its code (`OS2001`...), message
  and the range of the word it points at. A mistake in an imported file is published in that file and at the
  `import` line of the open file (with "in file:line:col:"); script files (no `module` line) get the script language's
  `ValidateSource` (all its errors and warnings).
- **Hover and definition** read the checker's annotations of the last version that checked cleanly (while the file has
  a mistake, positions may be off by the lines changed since): variables and parameters (type, owner), functions and
  methods (signature, module), structs (fields, size), enums and cases, fields (type, offset), constants (value), module
  variables, import aliases; definitions go into imported files and, when `okay/` is found, the standard library.
- **Completion:** after `alias.` a module's public names (okay.math also gets its compiler intrinsics Sqrt, Floor,
  Wrapping*), after `Enum.` its cases, after `value.` the fields and methods of its type (`str` and arrays too), after
  `import` the standard library's modules; otherwise locals and parameters above the cursor, the file's names, imports,
  the prelude's public names, `print`, keywords and types. Script files use `CompleteAt` (`Complete.cpp`, 13.8.11).
- **Not done:** rename, references, signature help, incremental sync, more than one diagnostic per check (needs a checker
  that goes on after a mistake), and `Complete.cpp` itself is not yet moved onto the checker for the Script Editor.
- **Tests:** `okayscript/native/tests/lsp/test_lsp.py` (in `build.sh --test`) pipes requests into `okayscript lsp` and
  checks 49 replies: a clean file (no diagnostics), a bad one (OS2001, message, exact range), 12 hovers, 9 definitions
  (one into `okay/math.okay`), 6 completions, document symbols, a change that breaks and fixes the file, a mistake in an
  imported file, didClose clearing, a script file, an unknown method (-32601), a request before initialize (-32002),
  and exit code 0 after shutdown.

### 31.3 The VS Code extension (`tools/okayscript-vscode/`)

- `package.json`: the `okayscript` language for `.okay`, `language-configuration.json` (comments `//` and `/* */`,
  brackets, auto-closing pairs), the colour grammar `syntaxes/okayscript.tmLanguage.json` (written from the lexer's
  comment, string, character and number forms and the module parser's words), commands **OkayScript: Build / Run /
  Check / Restart the language server** (Ctrl+Shift+B and Ctrl+F5 in `.okay` files, and the editor's Run menu), a
  problem matcher for `file:line:col: error CODE: message`, settings `okayscript.path` (empty: the installer's
  `%LOCALAPPDATA%\OkaySpace\Tools\okayscript.exe`, else PATH), `okayscript.target`, `okayscript.languageServer`.
- `extension.js`: our own language client over the child process's stdio (no `vscode-languageclient` or any npm
  package, rule 19a); Build/Run/Check run `okayscript.exe` as a VS Code task.
- `make_vsix.py` writes the `.vsix` with Python's `zipfile` from the documented layout (Open Packaging Conventions:
  `[Content_Types].xml`; the VSIX manifest 2.0 `extension.vsixmanifest`; the files under `extension/`), the same bytes
  every time, and checks it: ZIP layout, both XML files well formed and matching `package.json`, every content type
  declared, every named file present, every JSON file parses, every grammar pattern compiles in Python's `re`, only
  VS Code's and Node's own modules required, and 12 sample lines coloured as worked out by hand. No node, npm or vsce
  was installed or run. **Unverified in VS Code**: nobody has installed it yet (Extensions view, "..." menu,
  "Install from VSIX...").

### 31.4 Sources and possible IP conflicts

Written from: the Language Server Protocol specification 3.17, the VS Code extension API reference and its
contribution points (languages, grammars, commands, configuration, problem matchers, task definitions), the TextMate
grammar format, ECMA-376 part 2 (Open Packaging Conventions) and the VSIX manifest 2.0 schema, RFC 8089 (file URIs) and
RFC 3986 (percent-encoding), Microsoft's documented `CommandLineToArgvW` rules. No code from any other language server,
LSP client, extension or packaging tool. Possible conflicts: none found. "VS Code" and "Visual Studio Code" are
Microsoft's trademarks, used only to say what the extension is for; the extension's name and display name are
"okayscript" / "OkayScript".

## 32. Performance (2026-12-03): compiled OkayScript within 2x of g++ -O2

**Why.** Owner, 2026-12-03: "can we also focus on performance of the language make sure its fast", then "i want speed
to be up to par before we move on" (CLAUDE.md rule 2b). Target: `okayscript build --release` against `g++ -std=c++17
-O2` on the benchmark set (`okayscript/native/tests/compare/`, each `NAME.okay` with a C++ twin that prints the same
checksums): every benchmark within 2x, the geometric mean within 1.3x, the output the same byte for byte. **Met.**
Almost all of the work is in OkayCodegen (`tools/okaycodegen/`), so okay-cc gets it too; the native compiler's only
change is one line in `Lower.cpp` (`Function::plainLoads`, below).

### 32.1 What changed, in the order the time was found

Each step is one commit; the tests of 32.4 passed at each.

1. **Stack slots in registers** (`opt/promote.cpp`, new; scalar replacement of aggregates): a local whose address is
   used only to load and store fields at fixed offsets gets one register per field. The native compiler marks its
   locals `noEscape` (calls may read and write them but do not keep the address), so a struct handed to a method by
   `this` still qualifies; around such a call the fields are stored and read back. **Calls that never return**
   (`Inst::noReturn`, the panic of a failed bounds or overflow check) are not counted against inlining, and their
   blocks are moved after the hot code (`placeColdBlocks`). **Inlining of callees with locals** (the slot becomes
   the caller's), and of callees given a caller's slot up to 120 instructions, so the slot can then be promoted.
2. **Demanded bytes** (Hacker's Delight 2-1): a narrowing move whose result is read only in its low bytes is a copy;
   float copies are propagated like integer ones.
3. **Loop rotation** (`opt/cfg.cpp` `rotateLoops`): a back edge to a loop test of at most four pure instructions and
   a branch gets a copy of the test, so each turn runs one conditional branch instead of a jump and a branch.
4. **Spill weights** (`ir/ir.cpp`): uses weigh 8^loop depth; when the linear scan must spill, the range with the
   least weight per instruction it covers goes to memory (Poletto and Sarkar 1999, with spill weights).
5. **Redundancy elimination** (`opt/cse.cpp`, new; Muchnick 13.1, scoped value numbering over the dominator tree):
   repeated computations and loads are merged; a branch on a compare decides the same, swapped or opposite compare
   below it, so a bounds check right after a loop test of the same index is gone. Loads count only with
   **`Function::plainLoads`**, the front end's promise that memory is plain (OkayScript has no `volatile`; another
   thread's writes are seen only through okay.sync's calls, and atomics are calls, which end every memory fact).
   okay-cc does not set it, so C loads are never merged or moved. **Loads out of loops** (`opt/licm.cpp`): a loop
   that writes no memory has its invariant loads moved to the preheader, when the load runs on every turn.
6. **Copy coalescing on the IR** (`opt/scalar.cpp` `coalesceCopies`): "t = E; x = t" is "x = E" when t has no
   other use, so a loop counter is one register.
7. **Division by a constant** (x86-64, `x64/select.cpp`; Granlund and Montgomery 1994, Hacker's Delight 10-8 and
   10-9): unsigned `n / d` and `n % d` become a multiply by a "magic" number and a shift, with the 65-bit form when
   no 64-bit one is exact. `AppendU64`'s `x / 10` no longer runs a 64-bit `div`.
8. **Inlining of leaves called in loops** up to 80 instructions (`kInlineLoopLeaf`): `Particle.Step` in
   particles_bench, whose loads and stores then meet the loop's in step 5.
9. **Store-to-load forwarding** (`opt/cse.cpp`): a load after a store to the same address reads the stored value
   (an integer load as a narrowing move, so width and sign extension stay exact); a store forgets only the loads it
   may overlap (base register set once plus a constant offset; two ranges of one base that do not overlap are apart).
10. **Live-range splitting at innermost loops** (`opt/licm.cpp` `copyInvariantsIntoLoops`; Cooper and Simpson 1998):
    an innermost loop with no calls reads copies, made in its preheader, of up to 8 registers it only reads, so the
    allocator can keep the loop's short range in a register while the long one sits on the stack.
11. **Addressing modes** (x86-64): selection works on its own copy of each function and folds an add of a constant
    or of a register shifted by 0 to 3 into the load or store that uses it (`[base + index * scale + disp]`, the
    SIB byte and REX.X; Intel SDM vol. 2, 2.1.3 and 2.1.5), over runs of blocks with one predecessor.
12. **Register hints** (`ir/ir.cpp`): a value made by a copy or an integer operation (a float add, sub, mul, div or
    copy: operand a only, so two NaNs still give the first one's payload) whose operand dies there takes that
    operand's register; x86-64 swaps a commutative operation's operands when the result shares b's register.
    Executed x86-64 instructions (measured with valgrind's callgrind during this work, before rule 19a's "no other
    projects' programs" was applied to it; history): vec3 -19%, particles -15%, matmul -6%, string -5%.

### 32.2 Results (linux-x64, CPU seconds, best of 11; a shared 4-core machine, other builds running)

| Benchmark | before | after (3 runs) |
|---|---|---|
| crc | 1.21 | 0.98, 1.04, 0.98 |
| dispatch | 1.71 | 1.26, 1.15, 0.99 |
| lexer | 2.79 | 1.26, 1.57, 1.37 |
| list | 1.90 | 1.26, 1.32, 1.32 |
| map | 0.55 | 0.42, 0.38, 0.38 |
| matmul | 17.85 | 1.53, 1.38, 1.19 |
| noise | 1.75 | 1.09, 1.15, 1.10 |
| particles | 2.73 | 1.32, 1.25, 1.48 |
| string | 2.48 | 0.73, 0.86, 1.12 |
| thread_sum | (not in the set yet) | 1.14, 1.17, 1.24 |
| vec3 | 8.27 | 0.99, 1.03, 1.30 |
| **geometric mean** | **2.52** | **1.04, 1.06, 1.08** |

Ratio = OkayScript `--release` / g++ -O2. "Before" is the compiler and standard library at the benchmark set's commit
(bf398f64c), built and run on the same machine minutes before the third "after" run (its script then timed the wall
clock). Single runs move by up to 20 % on this machine, so the counts below are the steadier measure. All 11 outputs
are the same bytes as C++'s. The standard library also got faster in the same days (section 34), so "after" includes
that; the executed-instruction counts below separate them only roughly.

Executed instructions at the benchmark check's sizes (32.5), before and after. History: the x86-64 columns were
measured with valgrind's callgrind, which the check no longer uses (rule 19a); new x86-64 numbers come from our own
counter (32.5). The AArch64 columns are our simulator's:

| Benchmark | x86-64 before | x86-64 after | AArch64 before | AArch64 after |
|---|---|---|---|---|
| crc | 164.7 M | 53.1 M | 332.0 M | 188.4 M |
| dispatch | 98.5 M | 63.8 M | 167.3 M | 127.2 M |
| lexer | 89.0 M | 28.4 M | 170.2 M | 77.5 M |
| list | 114.3 M | 25.4 M | 201.4 M | 64.9 M |
| map | 110.9 M | 51.9 M | 238.4 M | 162.6 M |
| matmul | 1,241.7 M | 144.7 M | 1,997.2 M | 497.5 M |
| noise | 164.3 M | 97.7 M | 257.3 M | 190.9 M |
| particles | 288.5 M | 106.2 M | 429.4 M | 218.4 M |
| string | 87.1 M | 32.8 M | 170.0 M | 92.1 M |
| vec3 | 211.3 M | 29.0 M | 318.1 M | 27.7 M |

AArch64 gains less: steps 7 and 11 are x86-64 selection only, and its integer selection still goes through scratch
registers (26.4).

**okay.math against glibc** (`tests/math/run_math.sh --bench`, linux-x64, `--release`): wall clock, geometric mean over
the 56 functions, 3.6 times `<cmath>` (6.0 in section 34.2). Executed instructions per call (measured with callgrind, history as above; the difference
of 30 and 10 passes over 4,096 inputs, the call through `fns.Run` and `math_ref`'s switch included on both sides):
geometric mean over the 56 functions 2.7 times `<cmath>` (6.0 in 34.2); over the 28 transcendental ones 3.5 times
(6.6). Examples: Sin 252 against 119, Atan 359 against 95, Log 265 against 81, Exp 182 against 92, Sqrt 36 against
33. Still outside the 2x target; what is left is mostly 34.4's items 2 (struct results through memory), 5 (no float
constant pool) and 6 (`f64 as i64` checks).

### 32.3 Where the remaining time is

- matmul (1.2 to 1.5): the inner loop keeps two bounds checks (`c[i*n+j]`, `b[k*n+j]`): the loop test is on `j`, the
  checks are on `i*n+j`, which no fact decides. Loop versioning (one check of the whole range before the loop) would
  remove them.
- list and dispatch (about 1.3): `SortBy` and `Fold` call a function value per element; specializing a generic
  function for a known function value would inline it.
- lexer (1.3 to 1.6): byte classification goes through `String.At` with its bounds check, and `bool` results of
  inlined compares are still materialised (34.4 item 4; **partly done** 2026-12-03, section 39: a `&&` or `||`
  chain now branches straight to its targets, and `switch` with more than 4 cases is a binary search).
- **Done** 2026-12-03 (section 39): a float constant pool and `f64 as i64` without the checks when the range is
  known (32.6's "a float constant pool").

### 32.4 Tests

- `tools/okaycodegen/build.sh --test`: 16 suites pass. `test_opt` (98): directed tests for each pass, and random
  programs (1,200 per level) run before and after optimization at levels 1 and 2, which now repeat computations,
  re-test decided compares, and load and store a slot that stays in memory at 4 and 8 bytes. Broken on purpose,
  each turned them red: a wrong branch fact, a store that does not clear the table, "two addresses are always apart",
  a wrong extension in forwarding. `test_encode`: 7 hand-derived SIB encodings.
- `okayscript/native/build.sh --test`: linux-x64, linux-arm64 and windows-x64 each 148 programs, 37 panic and 209 bad
  programs pass; interop 5 + 5, selfhost, thread stress, fs compare, lsp, okay.math on all three; the benchmark check.
  `tests/run/div_by_constant` checks 14 divisors (both magic forms) on 40,006 values against a divisor the compiler
  cannot see (a magic shift off by one fails it).
- okay-cc (`tools/okaycc/build.sh`): lexer to diff, link, libc, var, arm64 (114) and the plan check pass; cppdiff 484
  passed and 2 failed (`test_chat_json`, `test_blocks_privacy`, failing before this work too). `test_ir`'s `fact` expectation now
  shows the rotated loop and the coalesced copy, and `test_codegen`'s "hot loop stack" scan starts at the loop body
  (rotation removed the separate test block). Both are the correct optimized output.

### 32.5 The benchmark check (CLAUDE.md rule 2b: the speed is kept)

`okayscript/native/tests/bench/bench_check.py` builds every benchmark at a smaller size (a table of loop bounds in
the script; a benchmark without an entry fails) and counts executed instructions, which do not depend on the
machine's load. The AArch64 count, the main gate, comes from OkayCodegen's simulator (`arm64_run`,
`OKAY_ARM64_STEPS=1`; exact everywhere). The x86-64 count comes from `tests/bench/count_insns.cpp` (ours, written from
the perf_event_open(2) manual page): the CPU's retired-instructions counter for the benchmark process and its threads,
user space only (`exclude_kernel`, `exclude_hv`), started at its `execve` (`enable_on_exec`); the smallest of 3 runs.
Where the counter cannot be opened (`perf_event_paranoid` above 2, a virtual machine or runner without it) the x86-64
part prints "skipped: no hardware counter" and never fails the check. A count more than 2 % above
`tests/bench/baseline.txt` fails, and every change is printed. `--update-baseline` rewrites the file and is used only in a change that says why (as with
dup_lint's baseline). It takes about 35 seconds and runs from `okayscript/native/build.sh --test` and from
`scripts/precheck.sh` (step 4c) when a change touches `okayscript/native/`, `okayscript/okay/` or
`tools/okaycodegen/`. Checked (with the callgrind count it then had) by turning the register hint (32.1 step 12)
off: vec3 +23.7 % and particles +17.0 % x86-64 instructions, both reported; the AArch64 count barely moved for that
change (a copy costs little there), which is why both counts are kept. This machine has no hardware counter
(`perf_event_open` gives ENOENT, no `cpu` PMU in the virtual machine), so the x86-64 baseline is empty ("-") and the
counter's drift over 10 runs is not yet measured: the first run on a machine with the counter should check it, set
`X64_LIMIT` to match and fill the column with `--update-baseline`. The helper's process handling (counting from
`execve`, threads included, exit code passed on) was checked here with a software event (task clock) in place of the
instruction counter.

### 32.6 Unverified and not done

Unverified: the AArch64 and Windows x64 code was run only in our simulator and with the kernel32 stand-ins, not on a
real ARM64 machine or Windows PC; the benchmark timings are from one shared Linux machine; the x86-64 hardware count
of the benchmark check has not run on a machine with the counter (32.5). Not done: loop versioning
for bounds checks, specialization for function values, AArch64 division by a constant and addressing modes, a float
constant pool (done 2026-12-03 for x86-64, section 39), struct results in registers, and a timed run of the check's
sizes on GitHub's runners.

### 32.7 Written from, and IP

Muchnick, "Advanced Compiler Design and Implementation" (13.1 value numbering, 14 loop optimizations); Aho, Lam, Sethi
and Ullman (dominators, natural loops, code motion); Briggs, Cooper and Simpson, "Value Numbering" (1997, the scoped
table idea); Cooper and Simpson, "Live Range Splitting in a Graph Coloring Register Allocator" (1998); Poletto and
Sarkar, "Linear Scan Register Allocation" (1999); Granlund and Montgomery, "Division by Invariant Integers using
Multiplication" (PLDI 1994); Warren, "Hacker's Delight" (2-1, 10-8, 10-9); Intel SDM vol. 2 (ModRM, SIB, REX); the
Linux perf_event_open(2) manual page (`count_insns.cpp`). The
magic numbers are worked out by long division in our code and checked by tests. Nothing copied from GCC, LLVM,
Cranelift or any other compiler. Possible IP conflicts: none found.

## 33. Windows objects (2026-12-03): `okayscript build --target windows-x64 --emit obj`

Why: moving engine parts to OkayScript needs OkayScript code linked into the engine, and the engine's Windows build is
the MinGW cross-compile (rule 14). Section 21's C interop worked for linux-x64 only. This makes the same interop work in
a Windows program; it is a fix of the existing feature on the target that matters (rule 2b), not a new language
feature. Still outside CMake and the engine build (rule 24a): it makes objects that MinGW's `x86_64-w64-mingw32-g++`
links into a C++ program.

### 33.1 The design: System V inside, the Microsoft x64 convention at the edge

As in a windows-x64 `.exe` (section 20.1) the program's own functions stay System V code (`x64::Target::SysVOnWindows`).
Only what crosses the object's edge changes, so there is one Microsoft x64 implementation, OkayCodegen's
`Win64CallConv` (`x64/abi_win64.hpp`), and one COFF writer, `obj/coff.cpp`:
- **Calls out (`extern "C"`)**: `Lower.cpp`'s `PlanMsCall` places every argument with `Win64CallConv` (positions 0-3
  in rcx, rdx, r8, r9 or xmm0-xmm3; then 8-byte stack slots above the 32-byte shadow space; a struct of 1, 2, 4 or 8
  bytes as an integer of that size; any other struct as a pointer to a copy; a result struct of other
  sizes through a hidden pointer in rcx, given back in rax). `CallMs` then writes an ordinary System V call whose values
  land where the Microsoft x64 callee reads them: System V's rdx, rcx, r8 and r9 (its argument registers 3-6) carry
  positions 1, 0, 2, 3, xmm0-xmm3 the float positions, and the pushed stack arguments start with 32 bytes of shadow
  space. Safe both ways: the callee keeps every register System V asks a callee to keep (and rsi, rdi, xmm6-xmm15 too).
  Narrow integer results are extended again (the convention leaves the upper bits undefined).
- **Calls in (`export "C"`)**: the C name is a **Microsoft x64 entry** OkayCodegen writes (`x64/windows_pe.cpp`,
  `exportEntry`): push rsi and rdi, save xmm6-xmm15 (Microsoft x64 keeps them, System V does not), copy the caller's
  stack argument slots 4 and up to the same places above its own return address, call the body, restore, return with
  rax or xmm0 untouched. The body (`__okay_cbody.<name>`, a local symbol) is System V code whose entry (`MsEntry`) reads
  the arguments where the Microsoft x64 convention put them (rcx, rdx, r8, r9 are System V parameter registers 4, 3, 5
  and 6; xmm0-xmm3; the stack slots at the frame offset 48 + 8 (k - 4)). OkayScript code that calls an `export "C"`
  function of its own program calls the entry, like a C caller.
- **kernel32**: the standard library's `extern "C"` functions (`okay.os.layer`) and the compiler's operating system
  layer (`WindowsOs.cpp`) keep their System V adapters `__okay_win_<Name>`, which in an object call through
  `call [rip + __imp_<Name>]`; MinGW's import library for kernel32.dll defines `__imp_<Name>`. The checker marks those
  externs (`FuncInfo::kernel32`); the object's map lists them as `import` lines. The operating system layer's
  functions are local symbols in an object, so two OkayScript objects link side by side (`interop/two_modules`).
- **Names and sections**: `.text`, `.rdata`, `.data`, `.xdata`, `.pdata` (empty ones left out); only the `export "C"`
  entries are global; everything else is a static (local) symbol; undefined names are the C++ side's functions and the
  `__imp_` pointers. MinGW's ld links these objects with `-Wl,--fatal-warnings`.

### 33.2 Unwind tables (.pdata and .xdata)

So that a C++ exception, a debugger or a stack walk can pass through OkayScript frames, every function, adapter and
entry has unwind data (Microsoft Learn, "x64 exception handling"; PE Format, ".pdata"). The x86-64 selector records each
prologue as it writes it (`Image::frames`: push rbp, the allocation, each register saved with `mov` and where), and
each place where a call's stack arguments are pushed (`FrameAdjust`). `x64::unwindTables` cuts every function into
stretches, each with a RUNTIME_FUNCTION (begin, end, record; `IMAGE_REL_AMD64_ADDR32NB` relocations against local
symbols at the start of `.text` and `.xdata`) and an UNWIND_INFO, version 1, no handler, **no frame register**: the
stack pointer is fixed between prologue and epilogue except around a call with stack arguments, and those stretches
are described as the frame is there (that much more allocated, every save that much further up), which is exact
whichever stack pointer an unwinder measures saves from. The first stretch carries the prologue's codes at their
offsets; the others have a prologue size of 0. A prologue over 255 bytes (a frame that touches many stack pages) is
described with size 0 and codes at offset 0: exact at every return address, which is the only place a C++ exception
or a stack walk meets it. The UNWIND_INFO records are encoded by okay-ms's encoder (`okayms/unwind.hpp`, extended with
UWOP_SAVE_NONVOL and UWOP_SAVE_XMM128 and their _FAR forms): one encoder for both. OkayScript frames have no handler:
an exception passing through does not run OkayScript cleanups (owned heap blocks of those frames are not freed, as in
C).

### 33.3 The runtime inside a C++ program on Windows

The same as on Linux (21.3): no trace table in an object; `print` writes with WriteFile to the standard handles (flush
C's `stdout` first); the heap is VirtualAlloc pages; module variables keep their state. **A panic** writes
`panic: <message>` and `  at <file>:<line>:<col>` (the failed check's position; an object has no trace table, so no
function frames) to standard error, then ends the process with **ExitProcess(70)**, as exit_group(70) does on Linux.
ExitProcess tells loaded DLLs the process is ending, so a C runtime DLL may flush its buffers; C++ destructors and the
program's own atexit handlers do not run. Do not rely on either: flush before calling OkayScript. `tests/interop/
panic_in_host` checks the message and the exit code.

### 33.4 Tests (as run, linux-x64 machine, 4 cores, shared)

- `tools/okaycodegen` unit tests: `test_coff` (9, up from 1: `.xdata`/`.pdata` section layout, flags, ADDR32NB
  relocations against the local section-start symbols, no change without entries) and the new `test_win64_object`
  (26: three UNWIND_INFO records of a hand-made frame byte for byte against records worked out by hand from the
  document, including the stretch around a call; a whole object read back: the entry's prologue and xmm saves, its
  slot copy, its record, `__imp_WriteFile` undefined, `.pdata` sorted, covering every byte of code without a gap).
- **Running the Windows code here**: `--target windows-x64 --windows-stand-ins --emit obj` writes the same code as an
  ELF object whose kernel32 imports are OkayCodegen's stand-ins (each checks the Microsoft x64 promises), and
  `tests/run_interop.sh` with `OKAY_INTEROP_TARGET=windows-stand-ins` links it with the C++ side compiled by g++ with
  `-DOKAY_C=__attribute__((ms_abi))` (`tests/interop/c_abi.hpp`): the C++ calls OkayScript and is called back with the
  Microsoft x64 convention. All interop programs (`abi`, `noise_compare`, `panic_in_host`, `two_modules`,
  `vec3_compare`) pass, also with `--no-opt` and `--release`; `abi` covers integers of every width, floats in every
  position, structs of 4, 8, 12, 16 and 32 bytes as arguments and results (by value and by pointer), 20 arguments with
  floats among them on the stack, a struct after the registers, calls back into C++ and module state. Mutation checks:
  the windows-x64 object called with the System V convention crashes, and the linux-x64 object called with ms_abi
  ends in a panic (exit 70).
- **Linked for Windows**: `tests/interop_windows.sh` builds the six interop programs (the five above and
  `throw_through`: a C++ exception thrown from a function OkayScript calls with stack arguments, through 4 to 9
  OkayScript frames and the entry, caught in `main`, three times) with MinGW's g++ (`-static`, linker warnings fatal)
  and checks each with `check_pe --linked` (PE32+ AMD64 console program, the map's kernel32 imports present, a sorted
  exception directory inside the code with version-1 records). All six link and pass the check.
- **Real Windows**: `.github/workflows/okaycodegen-run.yml`'s build job installs MinGW (the same script and apt cache
  as `ci.yml`) and links them; its Windows job runs them next to the other OkayScript programs and compares exit code,
  standard output and standard error (the C++ side's CR LF made LF). **Unverified until that job runs**: nothing
  here was run on Windows.
- The rest stayed green: see the report of this change (counts of `build.sh --test`, okay-cc's suites and the
  same-bytes check).

### 33.5 Not done

`.pdata` in OkayScript's own `.exe` files (okay-link writes no exception directory yet; a C++ exception never passes
through them); `export "C"` in a windows-x64 executable (OS2040); calls of variadic C functions (done in section 40) and function pointers across the boundary (done in section 41); MSVC's `link.exe` was not tried (only MinGW's ld).

### 33.6 Written from, and IP

Microsoft Learn's "x64 calling convention", "x64 stack usage" and "x64 exception handling" pages (RUNTIME_FUNCTION,
UNWIND_INFO, UNWIND_CODE, the operation codes and register numbers), Microsoft's PE Format document (COFF sections,
`IMAGE_REL_AMD64_ADDR32NB`, `.pdata`, the import address table's `__imp_` names as MinGW's import libraries use them)
and the Intel SDM vol. 2 for the encodings. Our own code; no code, tables or tests from GCC, binutils, LLVM, MSVC or
any other project. MinGW's g++ and ld were used only to compile and link the test programs (as the engine's Windows
build does). IP conflicts: none found (kernel32's function names and the unwind format's numbers are interface facts
needed to work with Windows).

## 34. Standard library speed (2026-12-03)

Owner rule 2b (speed first): this change makes the standard library written in OkayScript (`okayscript/okay/`) faster
by changing only its own algorithms and data layout. The compiler and OkayCodegen are not changed here (another
change works on them); what only the compiler can fix is listed in 34.4. Every result stays the same, bit for bit.

### 34.1 What changed

- **`List.Sort` and `List.SortBy`** (`collections.okay`): one introsort, `SortItems<T, O>`, generic over an order
  type with a `Before` method. `Sort` passes `NaturalOrder<T>` (`a < b`, inlined at `--release`); `SortBy` passes
  `OrderByFunction<T>`, which calls the caller's function value as before. Before, `Sort` was `SortBy((a, b) => a < b)`,
  so every comparison was a call through a function value (29.2). The loops now walk pointers instead of indices.
- **`okay.math`**: the double-double helpers return only the low part as an `f64` (`TwoSumLo`, `QuickSumLo`,
  `TwoProdLo`: the caller already has the high part), and every function that gives a hi + lo value writes it to a
  `ref DD` argument instead of returning a `DD` (a struct result goes through memory and is never inlined; a `ref`
  argument is). `Reduce` returns the quadrant and writes the reduced angle the same way. Where the value cannot be a
  NaN, `Abs`, `CopySign` and the `Bits` trick that turns 1.5 * 2^52 + x into an integer are replaced by float compares
  and a conversion (`Bits` and `FromBits` go through a stack slot and are calls). The same floating point operations
  run in the same order, so no result changed: the raw records of `acc.okay` (argument and result bits) for all 56
  functions, 1,000,000 each, are byte for byte the same as before, in debug and `--release` builds, and
  `run_math.sh` prints exactly the same lines.
- **`ParseF64Status`** (`text.okay`): the common path no longer fills an 801-byte digit array; it keeps the first 19
  significant digits as a whole number D. One f64 multiply or divide is used for every D up to 2^53 with |exp10| <= 22
  (was: at most 15 digits), and D * 10^(exp10 - 22) up to 2^53 for exponents up to 37 (Clinger 1990). The exact path
  (big integers, long division) reads the digits from the text again and uses only the 32-bit limbs the value can
  need (10^d < 2^(3.4 d), plus 56 bits for the scaling) instead of all 160. Correct rounding makes the result unique,
  so it is the same as before: the selfhost comparison with C's strtod (20,687 random number texts) and 200,009 more
  (16 to 40 digits, exponents -40 to 45, values next to 2^53) give the same bits and status.
- **Number formatting** (`core.okay`, `ShortestDigits`, used by `print` and `String.AppendF64`): a whole number below
  2^p (f64: 2^53, f32: 2^24) is written straight from its digits (its neighbours are at most 1 away, so no shorter
  text reads back as it), and the big numbers use only the limbs they can need (from the exponent and the power of
  ten) instead of all 40. 2,118,006 printed values (random bits, whole numbers, f32, subnormals, values near 1, 2^53
  and 2^24) and 1,200,000 more are the same text as before.
- **Shortest digits in fixed point** (round M1, 2026-12-05; `core.okay`, `ShortestDigitsScaled`): the interval's two
  ends and the value (4f - 2 or 4f - 1, 4f, 4f + 2 times 2^(e-2)) are each multiplied by 10^-j, j = floor((e-2) log10 2),
  kept as a 128-bit number from a generated table (616 entries, `tests/math/gen_shortest_tables.py`, which also checks
  the log formula and the shift range for every exponent); the 192-bit product keeps 64 bits after the point and is at
  most 1.07 units of 2^-64 below the true value. Whether a scaled number is whole is decided exactly from its factors of
  2 and 5; a fraction too close to the next whole number gives up (0), and then the big-integer method answers. Digits
  are cut while a multiple of the next power of ten stays in the interval; the cut digits pick the nearer neighbour.
  Checked against the big-integer method on 6,014,080 values (random binary64 and binary32 bits, short decimals, every
  exponent's power of two and largest significand, subnormals, powers of ten and their neighbours): 0 differences, 0
  give-ups; 2,000,000 random doubles read back by ParseF64 to the same bits; the short run is
  `tests/run/float_shortest_scaled.okay`. It also found a bug in the big-integer method: its first guess at the exponent
  (top * 1233 / 4096) could be 1 too high for negative exponents, so 9.93609067034236e-265 printed as ...e-264; the
  guess is now floor(top * 78913 / 2^18) + 1. json_bench executes 46.5% fewer instructions, json_typed_bench 53.7%.
- **`fs.ReadAll`** asks `Stat` for the size and reserves it once, then reads into the room that is left (a file that
  fits: one read and one more that sees the end). Before, each read reserved 64 KiB more, so every file grew its
  String to 64 KiB and then to 128 KiB, and okay.mem's `Realloc` copied the whole old block. **`String.Reserve`** now
  copies only the bytes in use; **`AppendBytes`** does not copy bytes the OS already wrote in place; **`AppendU64`**
  reserves once instead of once per digit.

### 34.2 Results (linux-x64, as run; the machine was shared with other builds, load 3 to 6)

Wall clock, best of 5, the old and the new standard library built into the same compiler, run back to back:

| Comparison | C++ (g++ -O2) | before | after | after / C++ |
|---|---|---|---|---|
| `tests/compare/list_bench` (1,000,000 pushed, summed, sorted) | 0.077 s | 0.152 s | 0.084 s | 1.1 |
| `tests/compare/map_bench` | 0.436 s | 0.265 s | 0.242 s | 0.6 |
| `tests/compare/fs/fs_walk` (932 files, 1.97 MB) | 0.014-0.018 s | 0.045 s | 0.017 s | about 1.0-1.2 |
| selfhost lexer, raw (20 rounds, 84,285 tokens) | 112 ms | 746 ms | 311 ms | 2.8 |
| selfhost lexer, module | 235 ms | 1,130 ms | 554 ms | 2.4 |
| 400,000 `AppendF64` (200,000 whole numbers, 200,000 multiples of 0.37) | 17 ms (`std::to_chars`, a different text) | 3,297 ms | 377 ms | 22 |

`okay.math`: instructions per call (callgrind, the difference of 30 and 10 passes over 4,096 inputs, the call through
`fns.Run` included on both sides; deterministic, unlike the wall clock here, which moved by up to 50 % between runs):

| Function | <cmath> | before | after | before / after |
|---|---|---|---|---|
| Sin, Cos (and F32) | 120-124 (60) | 667-703 | 428-457 | 1.55 |
| Tan | 126 | 1,058 | 679 | 1.56 |
| Asin, Acos | 95-100 | 1,468-1,524 | 893-942 | 1.63 |
| Atan | 96 | 1,191 | 718 | 1.66 |
| Atan2 | 178 | 1,360 | 816 | 1.67 |
| Exp, Exp2 | 77-92 | 356-479 | 329-422 | 1.08-1.14 |
| Log, Log2, Log10 | 82-122 | 682-805 | 527-614 | 1.29-1.32 |
| Pow | 145 | 807 | 651 | 1.24 |
| Hypot | 80 | 780 | 508 | 1.54 |
| Sqrt, Floor, Ceil, Trunc, Round, Min, Max, CopySign, IsNan, IsFinite, Fmod | 30-49 | 125-335 | the same | 1.0 |
| Abs, IsInf | 29-32 | 176-215 | 152-207 | 1.04-1.17 |
| Clamp (the harness passes `Abs(y)`) | 34-35 | 285-305 | 237-252 | 1.2 |

Over the 28 transcendental functions (f64 and f32) the geometric mean went from 9.4 to 6.6 times <cmath>'s
instructions; over all 56, from 7.2 to 6.0. About 90 of the 124 instructions of `Sqrt` are the harness (`fns.Run`'s
switch and two `Bits`/`FromBits` calls), so the small functions are mostly harness on our side. Wall clock (best of 5,
noisy): geometric mean over the 56 functions 6.7 times <cmath> before, 6.0 after; Sin 3.6 to 2.8, Atan 12.1 to 6.7,
Log 10.1 to 6.9, Exp 2.1 to 1.6.

### 34.3 Tests

`JOBS=1 okayscript/native/build.sh --test`: linux-x64, linux-arm64 and windows-x64 each 131 programs, 36 panic and 190
bad programs pass; interop 5 + 5; lsp 49 checks; selfhost raw, module and numbers; fs compare on all three targets;
okay.math on all three. `run_math.sh` (1,000,000 records, linux-x64) passes and prints the same lines as before;
`run_selfhost.sh --full` (20,000 random inputs) passes. Three expected files changed only because okay.collections'
lines moved: `panic/map_missing_key.err`, `panic/sort_comparator_panic.err` (the trace now goes through
`OrderByFunction.Before` and `SortItems`) and `bad/hash_of_struct_without_method.err`.

### 34.4 What only the compiler can fix (for the compiler speed work)

Measured on the code above with callgrind and the disassembly:

Status 2026-12-03 (section 39): items 1, 5 and 6 are done, item 4 is done for `&&` and `||` chains; items 2, 3 and 7
are not.

1. **Done** (by 32.1's promotion and inlining: `Bits` and `FromBits` are now one `movq`). **Functions that take an address of a local are never inlined.** `math.Bits(x)` (`var x = v; (&x as
   ptr<u64>)[0]`) costs a call, a store and a load; `Abs`, `CopySign`, `Trunc`, `Round`, `Fmod`, every rounding and
   every `fns.Run` record pays it. A bit-cast intrinsic (`movq` on x86-64, `fmov` on AArch64) or store-to-load
   forwarding of such locals before inlining would fix it.
2. **Struct results go through memory and stop inlining** (26.4, "struct results in registers"). A two-`f64` result
   cost 61 instructions per call in a test loop against 28 for the same work through a `ref` argument.
3. **Copies between registers are not coalesced**: most float code is `movaps` chains (`mulsd` into a temporary, then
   copied); `QuickSum` inlined is about twice the instructions it needs.
4. **Done for `&&` and `||`** (section 39: a jump to a block that only branches gets a copy of the branch, and a
   branch on "not c" branches on c the other way). **A compare whose result is a `bool` returned from an inlined function is materialised** (`setl`, `movzx`,
   `test`, `je`) instead of becoming one compare and branch; this is most of the sort's inner loop, and why the
   per-byte `IsSpace` in `fs_walk` is a call (the `||` chain is too long for the inliner as built).
5. **Done** (section 39: ranges decide the bounds check; x86-64 reads float constants from a pool after each
   function). **Bounds checks on `table[k & 63]`** and float constants built with `movabs` + `movq` each time (no constant pool).
6. **Done** (section 39: no check when the range is known; otherwise the conversion first and one compare).
   **`f64 as i64`** checks NaN and range (about 12 instructions) even when the value is known to be a small whole
   number.
7. **A generic call with an integer literal argument** (`F(a, 0, n)` for a `u64` parameter) is refused (OS2002, the
   literal is taken as `i32`); the library code writes `0 as u64`.

Example for 1 and 2: `f64 Abs(f64 x) { return FromBits(Bits(x) & ABS_MASK) }` compiles to a call to `Abs`, which calls
`Bits` and `FromBits` (each `push rbp`, a store, a load, `ret`): about 50 instructions for one `andpd`.

Also outside this change's files: **okay.mem** (another change makes it thread-safe): every block over 4,096 bytes is
its own `mmap` and `munmap`, so a growing `List` or `String` maps and unmaps at each doubling, and `Realloc` copies the
whole old block; `CopyBytes` moves 8 bytes per loop step. This is 14 % of the selfhost lexer's instructions (its token
lists). `print` makes one `write` system call per line (no buffer).

### 34.5 Not done

A table-driven shortest float printer (Grisu or Ryu style: our own table of powers of ten from a script) would bring
`AppendF64` of non-whole numbers near C++; not done (the digits must stay exactly the same, which needs care with
ties). `ParseF64` for 17 to 19 digits with large exponents still takes the big-integer path (an Eisel-Lemire style
128-bit table would fix it). The f32 functions computed in f64 until section 43. `okay.math`'s algorithms (polynomials, reductions)
are unchanged: their results had to stay the same, and the time now goes to the code generator (34.4).

### 34.6 Written from, and IP

IEEE 754-2019; ISO C17 7.22.1.3 (strtod); W. D. Clinger, "How to read floating point numbers accurately" (PLDI 1990,
the exact-operation fast path); G. L. Steele and J. L. White, "How to print floating-point numbers accurately" (1990,
the existing ShortestDigits, unchanged apart from its size bound and the whole-number case, worked out here);
D. Musser, "Introspective sorting and selection algorithms" (1997, introsort; the sort was already introsort); T. J.
Dekker (1971) and D. Knuth, TAOCP vol. 2 (the exact sum and product, unchanged). Our own code; nothing taken from
glibc, musl, fdlibm, libstdc++, Rust's std, Go or any other library. Possible IP conflicts: none found.

## 35. Typed errors (2026-12-03)

23.2 row 13 (stage 6), the design of section 4 item 1 as built. Built on the local branch `local/okayscript-errors`
(from `local/next`). Nothing in the engine, CMake, CI or releases uses it (rule 24a).

### 35.1 The language

```
enum ParseError {        // an error type: an enum that owns nothing (any size since section 52)
    Empty,
    BadChar(i32 at),
}

i64 ParseDec(str s) throws ParseError {
    if (s.length == 0) {
        throw ParseError.Empty                      // fail: the error goes to the caller
    }
    ...
}

i64 Sum(str a, str b) throws ParseError {
    return try ParseDec(a) + try ParseDec(b)        // `try`: pass the error on, unchanged
}

void Show(str s) {
    print(ParseDec(s) catch -1)                     // `catch value`: the value instead, when it fails
    try {
        print(try Sum(s, "1"))
    } catch (ParseError e) {                        // a `try` block: its `try` calls and `throw`s come here
        match (e) {
            Empty => print("empty")
            BadChar(at) => print(at)
        }
    }
}
```

- **`T F(params) throws E`**: F can fail with an error of type E. E is an enum (plain or with data) of 1, 2, 4 or 8
  bytes that owns nothing (OS2093): the whole error travels in a register. There is no plain `throws` and no `Error`
  interface (section 4 had planned one): an interface value is 16 bytes and may own a heap block, so it would need
  memory or a register pair and a cleanup on every error path. A program that needs more detail keeps it beside the
  error (a field of the object that failed, a log) and gives the error a case that says where to look.
- **`throw value`**: the error goes to the innermost `try` block around it, or out of the function.
- **`try F(args)`** (a call, also a method call `try f.Read(..)`): when F fails, the error goes on the same way as a
  `throw`; when it works, the call's value. Written before every call that can fail, so every place an error can come
  from is marked. `try` on a call that cannot fail is refused (OS2094).
- **`F(args) catch value`**: the call's value, or `value` when it fails (worked out only then; a value that owns
  something moves in). A function with no result needs a `try` block instead (OS2090).
- **`try { ... } catch (E name) { ... }`**: a `try` call or a `throw` of type E inside the first block runs the second
  with the error in `name` (a `match` takes it apart). Cleanups of the first block run before the catch. A block in
  which nothing can fail is refused (OS2094). The catch block starts from what is true at every place an error can
  come from (a value that moved before one of them is moved there, OS2059; a variable set only later is not set,
  OS2007).
- **An error is never ignored**: a call of a function that throws without `try` or `catch` is refused (OS2090).
- **Conversion between error types is explicit**: `try` and `throw` must give exactly the type the enclosing `try`
  block catches or the function throws (OS2092); a change is written in a catch block
  (`catch (store.StoreError e) { match (e) { Missing => throw AppError.NotThere ... } }`). This is also how an error of
  one module becomes another module's.
- **Where an error cannot go** (OS2095): `main` (no caller), `export "C"` functions (C cannot see the error: catch it
  inside and return a number or a value, as `tests/interop/typed_errors.okay` does), `extern "C"` declarations,
  interface methods and the struct methods that implement them, function values (`Get` as a value) and therefore
  lambdas (a `try` in a lambda needs its own `try` block, OS2091), the function `spawn` starts, `Init` and `Cleanup`
  methods. A function with a `ref` result cannot throw yet.
- Codes: OS2089 (`try`/`catch` not on a call, or both on one), OS2090 (an error ignored), OS2091 (`try` or `throw` where
  nothing takes the error), OS2092 (another error type), OS2093 (not a usable error type), OS2094 (nothing can fail
  there), OS2095 (a function that cannot throw).
- Panics are unchanged (section 4 item 2): a bug still ends the program with its message and stack trace; a panic is not
  an error value and no `catch` sees it.

### 35.2 How it is compiled (the cost)

No tables, no unwinding, no exceptions: an error is an ordinary second return value.

- A function that throws returns its result as before (rax / x0, xmm0 / d0, or through the hidden result address) and
  the **error word** in the second integer result register (rdx on x86-64, x1 on ARM64; both targets' System V and
  AAPCS64 return a 16-byte pair there, and OkayCodegen's `Ret`/`Call` already carry a second result, `Inst::b`): 0 when
  it worked, else the error's bytes plus one (a plain enum's number zero-extended from its width; an enum with data
  read as its 1, 2, 4 or 8 bytes). Plus one never gives 0: the checker refuses an 8-byte plain enum and an enum whose
  tag could be all ones (`ErrorType` in `Check.cpp`). On windows-x64 the program's own functions use System V inside
  (section 33), so it is the same register.
- **Success path:** the callee sets the error register to 0 at its return (`mov edx, 0`); the caller moves it to a
  register, tests it and takes one branch (`test r, r; je`). Nothing else: no extra argument, no memory, no tables, no
  thread-local state. Code that does not use `throws` is not changed at all (the same instructions as before).
- **Error path:** `throw` computes the word and returns it (after the same cleanups as a `return`); `try` sends the
  word on unchanged (no decoding) or jumps to the catch with it in a register; the catch decodes it (minus one, then the
  width's sign or zero extension, or a store into the catch variable's place for an enum with data).
- **Float results** of a function that throws come back through the hidden result address (one store, one load): the
  error needs an integer register beside the float one, and OkayCodegen's ARM64 `Ret` of a float carries no second
  result. Other results are as before.
- **Cleanup on the error path** is the return's: every owned value of the function, newest first (drop flags decide at
  run time for values that may have moved), and the statement's temporaries. Values already made for an unfinished
  call, struct, enum or array literal when a later part fails (`F(own MakeString(), try G())`,
  `Record { name = try A(), list = try B() }`) are cleaned up too (`Inflight` in `Lower.cpp`), so an error never leaks.
- A function that throws is not inlined by OkayCodegen's optimizer (its inliner takes no second result); its callers
  can still be.

### 35.3 okay.fs and okay.os

Every function that can fail throws `os.IoError` (section 28.1 lists the cases, 28.2 the functions):
`fs.ReadAll(path) -> String`, `fs.Open/Create/OpenAppend(path) -> File`, `f.Read(ref out, max) -> u64`, `fs.Stat(path)
-> Info`, `fs.ListDir(path) -> List<String>`, `os.CurrentDir() -> String`, `os.Run`, `os.RunCapture` and the rest. The
old forms (numbers and `ref` out parameters, `fs.NewFile`, `os.ErrorText` of a number) are gone (rule 19d); every caller
in the standard library, the tests, `fs_walk.okay` and the selfhost `lexdump.okay` was moved. `okay.os.layer` keeps its
negative Linux numbers inside the standard library; `os.Checked(n)` turns one into the IoError (`os.ErrorFromNumber`).
Exists and IsDir stay plain bool. `fs.File` is made by Open, Create and OpenAppend (a closed one is `fs.File()` inside
okay.fs only).

### 35.4 Tests (as run, linux-x64 machine, 4 cores, shared)

- run/ (15 programs, every target): `err_basic`, `err_data` (cases with data, `match` with guards), `err_cleanup`
  (cleanup order on the error path, printed by Cleanup methods), `err_catch_value` (every kind of result: i8, u16, bool,
  char, plain enum, str, String, struct, array), `err_float` (f32 and f64 through memory), `err_results` (String, List,
  struct, Box results; a struct literal whose second field fails), `err_methods` (`this`, `ref this`, a generic struct's
  methods), `err_generic`, `err_nested` (try blocks inside try blocks, `throw` from a catch), `err_modules` (three
  modules, a conversion written out), `err_loops` (`break`/`continue` in try blocks, an error leaving two loops, a move
  inside the try block), `err_small_tags` (1, 2, 4 and 8 bytes, -1, -32768, -2147483648, 255, 65535), `err_recursion`
  (an error passed up through 6,000 frames), `err_lambda`, `err_thread` (4 threads, each with its own errors); and
  `fs_files`, `os_process`, `os_clock` moved to the new API. Six of them end with `LiveBlocks() = 0`.
- panic/ (3): a panic in a catch block, below a `try` call (the trace shows every frame), and in a `catch` value.
- bad/ (23): one per refusal above, among them a value moved inside the try block used in the catch, a variable set
  after the failing call read in the catch, and a module's error passed up unconverted.
- interop: `tests/interop/typed_errors` (an object for a C++ program: exports that catch and return a value or the
  case's number; `LiveBlocks` 0 after the error paths), linux-x64 and the windows-x64 stand-ins.
- lsp: `throws` in hover, the catch name (hover and definition), the error words in completion, OS2090 at the call.

### 35.5 Speed (measured 2026-12-03, before = `local/next`, after = this change)

`--release`, x86-64 best wall time (interleaved runs, shared machine) and exact ARM64-simulator instruction counts:

| Program | x86-64 before | x86-64 after | ARM64 before | ARM64 after |
|---|---|---|---|---|
| tests/compare/list_bench | 0.0870 s | 0.0878 s | 972,305,751 | 972,305,751 (same) |
| tests/compare/map_bench | 0.2465 s | 0.2251 s | 2,334,897,173 | 2,334,897,173 (same) |
| tests/compare/fs/fs_walk (1,103 files) | 0.0055 s (median 0.0071) | 0.0063 s (median 0.0071) | 127,465,725 | 127,480,752 (+0.012%) |
| selfhost lexdump (524 files, 2 passes) | 0.0235 s | 0.0215 s | 498,809,901 | 498,812,335 (+0.0005%) |

Programs that do not throw run the same instructions. fs_walk and lexdump were rewritten to the new okay.fs, and do a
few more instructions per file call (the success check, and results now returned as values); their times are within
the machine's noise.

### 35.6 Security

An error cannot be lost or mistaken for a value: the checker refuses an ignored error (OS2090) and a conversion that is
not written out (OS2092), and the error word cannot be 0 for an error. Every owned value is cleaned up on the error
path, including parts of an unfinished literal or call (the run tests check `LiveBlocks() = 0`), and no error path
skips a `Cleanup` (err_cleanup). An `export "C"` function cannot throw, so C never receives a half-made result. Panics
(bugs) still stop the program; `catch` does not swallow them.

### 35.7 Not done yet / unverified

- Nothing left in the language for typed errors. Throwing interface methods: section 49. Throwing function values
  and lambdas: section 50. A `main` that throws: section 51. Errors larger than 8 bytes: section 52. A `ref` result
  with an error: section 53. Errors that own something: section 54.
- OkayCodegen does not inline a function that throws.
- Values made for a `spawn`'s arguments are not tracked as in flight (a `try` cannot be written there today, as the
  started function cannot throw).
- Unverified: real Windows and real ARM64 hardware (windows-x64 runs on the Linux stand-ins, ARM64 on the simulator).

Written from: section 4 of this note and the System V AMD64 and AAPCS64 return-register rules. Possible IP conflicts:
none found.

## 37. ARM64 objects and unwind tables (2026-12-03): `okayscript build --target linux-arm64 --emit obj`

Why: the engine's mobile and ARM64 builds (rule 24e) need OkayScript code linked into C++ programs on AArch64, as
section 21 does on linux-x64 and section 33 on windows-x64. It finishes the existing C interop on one more target and
adds the unwind tables Linux objects lacked; it adds no language feature. Still outside CMake and the engine build
(rule 24a).

### 37.1 The object

`okayscript build --target linux-arm64 --emit obj f.okay -o f.o` writes an ELF64 relocatable object for AArch64
(`EM_AARCH64`, little-endian) through OkayCodegen's one ELF writer (`obj/elf.cpp`), with the arm64 back end's code and
its relocations (CALL26, ADR_PREL_PG_HI21, ADD_ABS_LO12_NC and the load/store LO12 forms), `.note.GNU-stack` and
`.eh_frame`. Only the `export "C"` functions are global; the rest are local, so two OkayScript objects link side by side.

### 37.2 AAPCS64 at the edge

Inside, the program keeps OkayCodegen's arm64 convention. At the edge `Lower.cpp`'s `PlanA64Call` places every
parameter and result of an `export "C"` or `extern "C"` function by AAPCS64 6.8.2 (stages B and C) and 6.9, reusing
OkayCodegen's `Aapcs64CallConv` (`arm64/abi_aapcs64.hpp`) for the counts NGRN, NSRN and NSAA:
- integers, bools and pointers in x0-x7, floats in v0-v7 (narrow integers extended again on entry: AAPCS64 leaves the
  upper bits unspecified), then 8-byte stack slots;
- a homogeneous floating-point aggregate (HFA: 1 to 4 members of one float type, at any depth) one member per v
  register if they all fit, else NSRN = 8 and a copy on the stack;
- another composite over 16 bytes: the caller's copy, its address passed like an integer;
- another composite: rounded up to 8 bytes, in consecutive x registers if they all fit, else NGRN = 8 and on the stack.

Two parts cannot be said in the IR, so OkayCodegen writes a small stub for each (`arm64/c_edge.cpp`, one per function
that needs it): a composite result over 16 bytes, whose address the caller gives in x8, and an HFA result of 2 to 4
members, which comes back in v0-v3. An export's C name is then the stub (it keeps x8 and x30 and 32 bytes of result
space in a 48-byte frame and calls the body, `__okay_cbody.<name>`, local); an extern call goes through the local stub
`__okay_ccall.<name>`, which loads x8 from a word the caller left above its stack arguments, calls the C function and
stores v0-v3 for an HFA. x19-x28 and d8-d15 are kept by every function (the back end saves what it uses; the stubs use
none of them), and the stack stays 16-byte aligned (the stubs' frames are 48 bytes or none).

### 37.3 Unwind tables (.eh_frame), one writer for both Linux targets

So that a C++ exception, a debugger or a profiler can walk through OkayScript frames, every Linux object now has an
`.eh_frame` (DWARF 5, 6.4; the Linux Standard Base's `.eh_frame` with the "zR" augmentation and pc-relative 4-byte
pointers). One writer, `obj/eh_frame.cpp`, turns `Image::frames` (the prologue steps both selectors already record for
Windows, section 33.2, now with the frame register and the epilogue) into one CIE and one FDE per function, adapter and
stub, for both machines:
- x86-64: code alignment 1, data alignment -8, return address column 16, CFA = rsp + 8 at entry; after
  `push rbp; mov rbp, rsp` the CFA is rbp + 16, so the stretches around stack arguments need no rules;
- AArch64: code alignment 4, return address column 30, CFA = sp at entry; after `stp x29, x30, [sp, #-16]!;
  mov x29, sp` the CFA is x29 + 16, each saved x or d register at its slot;
- at the epilogue: the entry rule again and every saved register restored.

The FDE's pc_begin is relocated with R_X86_64_PC32 or R_AARCH64_PREL32 against `.text`; the section is
SHT_X86_64_UNWIND on x86-64 and PROGBITS on AArch64, as the psABIs ask. OkayScript frames have no personality routine:
an exception passing through runs no OkayScript cleanups (as in C). OkayScript's own executables have them too
since section 44 (for debuggers and profilers).

### 37.4 Panics

As on linux-x64 (21.3): `panic: <message>` and the failed check's position on standard error, then exit_group(70).
`interop/panic_in_host` checks both on every target that runs it.

### 37.5 Tests (as run, linux-x64 machine, 4 cores, shared)

- `bash tools/okaycodegen/build.sh --test`: every suite passes, with the new `eh_frame` suite 38 checks
  (`tests/test_eh_frame.cpp`): the CIE and FDE bytes of both machines worked out by hand (an x86-64 frame with rbp, an
  x86-64 frame without a frame register around a stretch of stack arguments, an AArch64 frame with saved x and d
  registers), the two stubs' instruction words and FDEs, and whole objects: section types and flags, the
  R_X86_64_PC32 / R_AARCH64_PREL32 relocations and addends, no `.eh_frame` when the option is off.
- `JOBS=1 bash okayscript/native/build.sh --test`: all green (162 native, 40 panic and 232 bad programs on each of
  the three targets; interop linux-x64 8 programs, windows-stand-ins 7, windows-x64 objects linked by MinGW). The
  linux-x64 run now includes `throw_through` (a C++ exception through OkayScript frames, caught in main with main's
  callee-saved values intact): it passes with `.eh_frame`, and terminates when the section is stripped from the
  object (checked once by hand). New in the test: `OKAY_INTEROP_TARGET=linux-arm64` writes every program's objects
  (8), and `linux-arm64-okaycc` runs 5 programs in our ARM64 simulator with the C++ side
  compiled by okay-cc and linked by okay-ld: typed_errors, two_modules, panic_in_host (its message and exit code 70),
  throw_through and `c_self` (OkayScript calling its own `export "C"` functions through the C convention: HFA arguments
  and results of 2 and 4 members, results through x8, a by-reference copy, stack arguments under an x8 result, an HFA
  that no longer fits in v0-v7); the same with `--no-opt` and `--release`.
- abi, vec3_compare and noise_compare (structs and HFAs to and from C++) need a compiler with AAPCS64's struct rules:
  they run with g++ in `okaycodegen-run`'s ARM64 job (the build job writes the objects with
  `OKAY_INTEROP_KEEP`, the ARM64 job links them with its g++ and runs them, `OKAY_INTEROP_OBJECTS`).
- okay-cc unchanged: `bash tools/okaycc/build.sh` cppdiff 484 passed (test_chat_json and test_blocks_privacy fail, as
  before).

### 37.6 Speed and security

Speed: an `export "C"` call from C++ costs the same as a call to a C++ function: 19 instructions per call in the
simulator for both (100,000 calls of `a * b + c`, okay-cc's C++ loop, `--release`). The stubs add 5 instructions to a
call whose result goes through x8 or is an HFA of 2-4 members, and nothing to any other call. Unwind tables add no
instructions: the selectors only record the prologue they already write, and OkayScript executables are unchanged:
1,182 executables (the run and panic programs, the benchmarks of `tests/compare` and `tests/math`, the self-hosted
lexer and the noise port, for all three targets, with and without `--release`) are byte for byte the same as the base
compiler's, so the benchmark counts cannot move.
Security: the CFI writer refuses a frame it cannot describe (an offset that is not a multiple of 8) instead of writing
wrong tables; the stub refuses a call with more stack arguments than its offsets reach. No input is read that a user
controls beyond the source the compiler already checks.

### 37.7 Not done / unverified

- Real ARM64 hardware: the g++ run of the interop programs is in `okaycodegen-run`'s ARM64 job (unverified until it
  runs). Here the C++ side is compiled by okay-cc, which passes structs its own way on AArch64 (18.1), so abi,
  vec3_compare and noise_compare (struct arguments and results, HFAs, x8) run only on real ARM64 (`.only`).
- `--lib`/`--shared`: done in section 42 (every object can go into a shared library).
- x18 (the platform register) is never used, as AAPCS64 asks for Linux and Android; calls of variadic C functions (done in section 40) and function
  pointers across the boundary (done in section 41).
- Unwind tables in OkayScript's own executables.

### 37.8 Written from, and IP

The Procedure Call Standard for the Arm 64-bit Architecture (AAPCS64: 5.9.5, 6.8.2, 6.9), ELF for the Arm 64-bit
Architecture (relocation numbers and their calculations), DWARF for the Arm 64-bit Architecture (register numbers), the
System V gABI and AMD64 psABI (ELF layout, SHT_X86_64_UNWIND, DWARF register numbers), DWARF 5 chapter 6.4 and the
Linux Standard Base's `.eh_frame` description; the A64 encodings from the Arm Architecture Reference Manual (through the
existing encoder). Our own code; no code, tables or tests from GCC, binutils, LLVM or any other project. The CFI bytes in
`tools/okaycodegen/tests/test_eh_frame.cpp` were worked out by hand from those documents. Possible IP conflicts: none
found (register numbers, relocation numbers and the CFI encoding are interface facts needed to work with the tools).

## 38. Classes (2026-12-03)

23.2 row 15 (stage 7), the heap sharing of section 3.1 rule 6 as built. Built on the local branch
`local/okayscript-class` (from `local/next`). Nothing in the engine, CMake, CI or releases uses it (rule 24a).

### 38.1 The language

```
class Node : Shape {               // `class`: an object on the heap, shared by counting references
    i64 id
    weak Node parent               // does not keep the parent alive; reads as Node? (None once it has ended)
    List<Node> children            // owned values inside the object end with it
    void Init(ref this, i64 i) { id = i }
    void Add(Node c) {             // a read parameter: borrowed, no count change
        children.Push(c)           // kept: counted here
        c.parent = this            // a weak field is set from a T or a T?
    }
    void Cleanup(ref this) { }     // runs when the last strong reference ends
}

shareable class Stats {            // atomic counts: may go to other threads
    sync.Atomic<i64> hits          // every field safe to use from several threads (OS2097)
    i64 limit                      // set in Init, then only read (OS2098)
}
```

- **A class value is a reference** (8 bytes, never empty). `Node(args)` makes an object (Init as for structs; a class
  without Init starts its fields at zero and their starting values). `Node? n` is the way to say "maybe none".
- **Counting.** Copying a reference adds one (a variable, a field, a list slot, an interface value, a lambda
  capture); a reference that ends takes one; at zero `Cleanup` runs, the fields end (in the order they are
  declared), and the block is freed. `return local` and `own` arguments move the reference (no count change).
- **Borrowing.** A read parameter (and every method's `this`, which is always a reference to read through: `ref this`
  and `this` mean the same for a class, `own this` is refused, OS2096) takes the reference without a count change, so a
  call costs a pointer argument. A borrowed reference that is kept (stored, returned, captured) is counted then.
- **Fields are changed through any reference** (`b.items.Push(1)` with a read parameter `b`): an object is shared on
  purpose. Its own memory safety is kept by the checks of 38.3.
- **`weak` fields** (in classes and structs): reading gives `T?`, which holds a counted reference while the object is
  alive; setting takes a T or a T? (only with `=`; a weak field cannot be lent with `ref` or given a starting value,
  OS2096). There is no cycle collector: two objects that hold each other strongly stay alive until a link is cut.
- **`==` and `!=`** compare which object, for a class without `Equals`; with `Equals`, call it by name (OS2065).
- **Interfaces, `is`/`as`, generics** work as for structs; a generic class is one class per instance.
- **Threads.** A plain class's count is not atomic: its objects cannot go to `spawn`, a Channel, a Mutex or Shared
  (OS2082, OS2083). A `shareable class` counts with atomic operations; its fields must be Shareable (OS2097) and are set
  only in Init and field starting values (OS2098: a change goes through an Atomic, Mutex or Channel field).
- **Refused:** a struct literal for a class (`Node { .. }`, OS2096), a class at the C boundary (OS2041), a class
  without Init whose class-reference fields have no starting value (OS2054; with an Init, such a field is checked when
  Init returns, and a panic names it), and `Init` that throws (OS2095, as for structs).

### 38.2 How it is compiled

- **Object layout:** a 16-byte header, then the fields at their offsets: the strong count (8 bytes, offset 0), the
  weak count (4 bytes, offset 8: the weak references, plus one while the strong count is not zero) and a busy word
  (4 bytes, offset 12, 38.3). The block comes from `okay.mem.Alloc` (the size classes of 3.3).
- **Retain** is a load, add, store (for a shareable class, the atomic add of section 30); **release** is a load,
  subtract, store and a branch to the class's `$drop` function at zero. `$drop` runs Cleanup, ends the fields,
  then frees the block, or lets the weak count's own one go when weak references remain (the block is freed by the
  last of them).
- **Weak read:** if the strong count is not zero, add one and give Has(object), else None (a compare-and-swap loop for
  a shareable class, so a count that is reaching zero on another thread is never brought back).
- **Read parameters** arrive in a register; a word of the frame holds the reference only where something needs it in
  memory, so a method that only reads fields compiles to the same code as a struct passed by address and is inlined
  like one.
- **Typed errors:** a reference made before an error is let go on the error path, as any owned value (section 35:
  drop flags, `Inflight` for half-made calls and literals).
- **Debug builds** count live objects (`okay.mem.LiveObjects()`) and `main` ends with `ClassLeakCheck` (okay.core): when
  objects are still alive it writes `leak check: N class object(s) still alive at the end of main (a cycle of strong
  references? make one side `weak`)` on standard error, then one line per place that made them (38.7). Release builds
  count nothing.
- **A program without classes** compiles to the same bytes as before (the leak check, LiveObjects and its counter are
  only put in a program that uses classes or calls them): checked on all 155 non-class run programs, debug and
  release, on linux-x64, windows-x64 and linux-arm64, the `tests/compare` programs, and `--emit obj` objects.

### 38.3 Memory safety with shared objects

Sharing makes two dangers that a value with one owner does not have; both are checked.

- **The object ends while it is used.** A borrowed reference is safe while some count holds the object. Locals, `own`
  parameters and borrowed read parameters are such roots (the caller holds the count). Anything else that leads to an
  object (a `ref` parameter, a match or `is` binding, a `foreach` item, a field of another object, a `ref` result)
  could be replaced by the code the statement runs, so the object reached through it is **pinned**: counted until the
  statement ends. A field read into a register (a number) needs no pin. The checker refuses the one case the pin cannot
  cover: a variable lent with `ref` to a call, and the same variable used to reach an object in that call or
  assignment (OS2049).
- **A place inside an object is replaced while it is lent.** `Fill(ref b.items, other)` where `other` is the same
  object, and Fill sets `other.items = List()`: the list being changed would be freed under Fill. So while a place
  inside an object that owns heap memory is lent to a call, matched, or walked by `foreach`, the object's busy word
  says so, and an assignment that replaces such a place checks it first: a conflict is a panic ("a place inside this
  object is replaced while a call, match or foreach uses it"), never a use after free. Shareable classes need no busy
  word: their fields cannot be changed after Init.
  A `string_view` or slice argument made from such a place (`Show(d.text.AsStr(), d)`, `Sum(b.items.Items(), b)`)
  lends it to read in the same way (2026-12-08, UH-1 of note 30.6): before, the call could replace the place through
  the second reference and go on reading freed bytes through the view.
- What is not covered: the `str` borrows of 22.6 (a str taken from a String field of an object, kept after the String
  changes); `unsafe` code.

### 38.4 Tests (as run, linux-x64 machine, 4 cores, shared with other agents)

- run/ (15, every target, each ends with `LiveObjects()` and `LiveBlocks()` both 0): `class_basic` (counts, Cleanup
  order, identity), `class_interfaces`, `class_weak` (weak in classes and structs, None after the end), `class_errors`
  (references let go on every error path, in order), `class_collections` (List, Map, Optional, Box, arrays),
  `class_borrow` (read, own, return), `class_lambdas` (captures, generic functions and structs), `class_generic`,
  `class_scene` (re-parenting), `class_fields` (starting values, owned and nested fields), `class_loops` (match and
  foreach on objects' fields), `class_modules` (a public class from another module), `class_threads` and
  `class_shared_weak` (shareable classes through spawn, a Channel field, Atomic and Mutex fields; weak upgrades racing
  with the last release; 30 and 20 runs identical), `class_cycles` (cycles cut by hand, weak back links).
- panic/ (5): the busy check in a call, a match and a foreach; a class field Init did not set; a panic in a method.
- bad/ (17): one per refusal of 38.1 and 38.3 (OS2041, OS2049, OS2054, OS2065, OS2082, OS2083, OS2096, OS2097, OS2098).
- interop: `tests/interop/classes` (an object whose export builds, reads and drops a tree), linux-x64 and the
  windows-x64 stand-ins. LSP: hover shows `class`/`shareable class`, `weak` fields and the object's size; document
  symbols and completion use the Class kind.
- Debug leak report: `run/class_leak_sites` (a run program may now have a `.err` file: its standard error is compared
  instead of having to be empty).

### 38.5 Comparison: a scene graph (`tests/compare/scene_bench`)

100,000 nodes (children strong, parent weak, a list of weak references to every node), walked; 50,000 re-parentings
(never under itself, checked by walking up the weak parents), walked; 10,000 subtrees dropped; the living nodes counted
and walked. The C++ side is `std::shared_ptr`/`std::weak_ptr`, or with `-DOKAY_INTRUSIVE` an intrusive strong and weak
count laid out as OkayScript's. Same checksums on all three (`63849879180 49984 398793740613 1772 1090733453`, also the
debug build, whose leak check stays quiet). Best of 9 interleaved runs, `--release` and `g++ -O2`, on the shared
machine (load average about 7 on 4 cores, so only roughly): OkayScript 0.089 s, `shared_ptr` 0.084 s, intrusive
0.069 s. `run_compare.sh` builds and times it with the other comparisons.

Borrow cost (ARM64 simulator, exact instruction counts, a million calls of a function reading two fields): a class
read parameter 44 instructions per iteration, the same struct passed by address 55 (the call is inlined in both).

### 38.6 Speed and security

Speed: programs without classes are byte-for-byte unchanged (38.2), so no measured path got slower. Security: a class
object cannot be used after its end through safe code (38.3 pins, counts, busy words; the run tests check every block
comes back), weak references never give an ended object, and objects with non-atomic counts cannot reach another thread.

### 38.7 Not done yet / unverified

- **Deep chains: fixed (2026-12-03).** Ending a chain of a million objects linked by strong references, or a million
  `Box<T>`, used to overflow the stack in recursive cleanup. Now a class's cleanup function puts the objects of its own
  class that it lets go on a list and cleans them up in a loop: the list is linked through each waiting object's count
  word, which holds `~next` (always below zero), and a weak read takes only a count above zero as alive, so a waiting
  object is never brought back. `Box<T>`'s Cleanup uses `CleanupAndFree(p, size)`: the T is cleaned up from a work
  stack (16 blocks in the frame, then doubled on the heap), and a `Box<T>` met inside it gives its block to the stack.
  The order is the one nested calls gave (an object's Cleanup, then each one it let go with all of theirs, first field
  first), checked against the old compiler. Only a class that can hold an object of its own class directly in its fields (a
  field, a `T?`, an enum case, a struct or array held inline) gets the list and the signed weak-read test; every other
  class compiles as before (the benchmark counts are unchanged, `scene_bench` included). A chain through k different
  classes still nests k deep, and one through a collection (a `List<T>` of children) nests one level per object. Test:
  `run/class_deep_chain`.
- **The leak report names the place: done (2026-12-03).** In a debug build each place that makes an object (a call of
  the class, a struct literal) has a writable record: how many of its objects are alive, the class name, the file, line
  and column. An object keeps its record's address in one word after its fields (debug builds only: the fields'
  offsets do not change, and release objects are as before), the count goes up when it is made and down when its strong
  count reaches zero (atomically for a shareable class), and the leak check lists every record still above zero, for
  example `  2 Node made at run/class_leak_sites.okay:13:13`. Each object is 8 bytes bigger in a debug build.
- **Done (2026-12-03):** okay.sync's `Shared<T>` is now a generic `shareable class` holding one T, so the shared,
  atomically counted object is written once (rule 19d). `Shared<T>(v)`, `Clone()` and `Get()` keep their meaning;
  copying a Shared is now also another owner. The thread programs that use it give the same output, the refusals
  (OS2083) the same messages, and the benchmark counts are unchanged.
- **Operators on classes: done (2026-12-03).** `+ - * / % ==  != < <= > >=` and unary `-` work on a class, and on a
  struct that needs cleanup, through the same fixed method names as for value structs: the operator is a method call,
  so operands and results are counted and cleaned up as a call's are. `==` on a class with Equals calls it; without
  Equals it still compares which object. Test `run/operators_class` (`a + b + c` on objects and on owned text, every
  object and block back at the end); the two refusals it replaces (`bad/class_equals_method`,
  `bad/operator_cleanup_type`) are gone.
- **Class module variables: done (2026-12-03).** A module variable may hold `C?` for a class C: None at the start, and
  it ends when main ends (last declared first, None put in before its cleanup runs, then the leak check). An object
  reached through it is pinned while a statement uses it, so a method that replaces the variable keeps running on a
  live object (`run/class_module_var`). Still refused (OS2060): a class without `?` (a module variable starts as zeros),
  other values that need cleanup (a List's buffer could be replaced while a foreach walks it), an object for C or C++
  (no main), and a program that starts threads (a thread could still use the variable when main ends cleans it up).
- **Struct literals for classes: done (2026-12-03).** `C { a = 1, b = x }` makes a new object with those fields, as a
  struct literal makes a struct: a field left out takes its starting value (one with none must be given), a weak field
  left out starts empty, and Init is not run. An error while a field's value is worked out lets the half-made object go
  (its Cleanup runs). Test `run/class_literal`; `bad/class_struct_literal` (the old refusal) is gone.
- A nested struct field of an object that holds a class reference is not checked after Init (only the object's own
  class fields are).
- Shareable classes use full-barrier atomic adds where release/acquire would do.
- Unverified: real Windows and real ARM64 hardware (windows-x64 runs on the Linux stand-ins, ARM64 on the simulator).

Written from: section 3.1 of this note, the System V AMD64 and AAPCS64 ABIs for the atomic instructions already used by
section 30, and general reference counting (strong and weak counts). Possible IP conflicts: none found.

## 39. okay.math speed (2026-12-03)

**Why.** CLAUDE.md rule 2b: okay.math was about 3.6 times glibc's `<cmath>` in wall clock and 2.7 times in
instructions (32.2), the one part outside the speed target. Goal: within 2x on the geometric mean. **Not reached
yet**: 2.24x in instructions and 3.0x in wall clock (below). Every result is the same, bit for bit. Only the compiler
changed (`tools/okaycodegen/`, `okayscript/native/src/`); `okayscript/okay/math.okay` is unchanged.

### 39.1 What changed

1. **Bit casts.** Nothing to do: `Bits` and `FromBits` were already one `movq` (x86-64) or `fmov` (AArch64) after
   32.1's slot promotion and inlining; no call to them is left in a `--release` build.
2. **Float constant pool** (x86-64, `x64/select.cpp`, `x64/encode.cpp` `sseRip`): each function's 8-byte float
   constants follow its `ret` (8-aligned, each value once, labels `<function>#fcN`), read with `movsd`/`addsd`/
   `ucomisd` and the other scalar forms from `[rip + disp32]` (ModRM mod 00, rm 101; Intel SDM vol. 2, 2.2.1.6). Before,
   each constant was `movabs rax` plus `movq` at every use. The 16-byte forms (`xorps`) never take a pool operand
   (the executable's load offset does not keep 16-byte alignment). `opt/scalar.cpp` puts a non-NaN constant second in
   a float add or multiply (IEEE 754-2019: they commute except for which NaN comes out). `lea` of a symbol now goes
   straight to the value's register.
3. **Ranges** (`opt/cse.cpp`, interval analysis on the dominator walk; Cousot and Cousot 1977, Moore 1966): a float
   register may be known to be in [lo, hi] and not a NaN (from a branch on a compare with a constant, and through add,
   subtract and multiply, whose rounding is monotone), an integer in [ilo, ihi] (`x & m`, a logical shift right, a
   narrowing move, an f64 converted to i64 within its bounds). A compare the ranges decide becomes 0 or 1. This drops
   the bounds check of `table[k & 63]` (Log's `LOG_INVC[(b >> 45) & 127]`, 128 entries); AtanCore's `ATAN_C_HI[j]`
   keeps its check (j comes from a parameter with no known range).
   **`f64 as i64`** (`Lower.cpp`) converts first and tests only the one result that needs a fix-up, i64's lowest value
   (x86-64 gives it for a NaN or out of range, "integer indefinite"; AArch64 FCVTZS saturates): a conversion, a
   compare and a branch instead of about 12 instructions; the ranges drop the compare when the value is known.
4. **Branches** (`opt/cfg.cpp`): a branch on `!c` (`c xor 1`) branches on the compare c the other way; a jump into a
   block that only branches gets a copy of the branch (`a && b`, `a || b` and `!` no longer make a 0 or 1 first).
   **`switch` with more than 4 values** is a binary search on the value's bits (`Lower.cpp` `SwitchSearch`), about
   log2(n) compares instead of up to n (values close together became a jump table later, design note 45).
5. **Registers** (`ir/ir.cpp`, `x64/select.cpp`, `arm64/select.cpp`): a caller-saved value that is dead after a
   call and not read by it is not stored and reloaded around it; parameters go straight to their registers (no store
   and reload through the slot); on System V x86-64 floats also live in xmm2-xmm7 after xmm8-xmm15 (a call reads such
   an argument from its slot, and a parameter whose home is another parameter's incoming register goes through its slot).
6. **`okayscript build --asm`** (linux-x64) prints the selected x86-64 code, with the pool, for this work.

Tried and dropped (2026-12-03): letting promotion keep a lent slot in registers around a call whose result is a
plain number (a front-end promise that the result is no address into the slot). Sin's `DD` stayed out of memory, but
every lent field is then stored before and loaded after each such call, and `map_bench` (lookups in a loop, each with a
lent key) became 7.4% slower in the benchmark check; Sin's count moved by 1%. A slot should be kept in registers only
where it is not lent in a loop: a future change, with the benchmark check deciding.

Not done: struct results in registers (item 4 of the brief; the `DD` slot of Sin and the others still lives in
memory because promotion refuses a slot passed to a call with an integer result, `ReduceHuge`), swapping float
operands to avoid `movaps` copies (safe only when one operand is known not to be a NaN; 34.4 item 3), a jump table for
`switch` (OkayCodegen has no indirect jump), an AArch64 literal pool (the simulator has no LDR literal yet), and FMA.

### 39.2 Results (linux-x64)

Instructions per call (our own ptrace single-step counter in the scratchpad, not in the repository: 64 inputs, the
difference of 3 and 1 passes, `fns.Run`'s call included; `<cmath>` measured the same way through `math_ref`'s
switch). AArch64: steps of our simulator per call (1,024 inputs).

| Function | `<cmath>` | before | after | AArch64 before | after |
|---|---|---|---|---|---|
| Sin | 112.6 | 243.9 | 179.8 | 405.4 | 368.1 |
| Cos | 118.8 | 256.7 | 181.3 | 424.6 | 360.7 |
| Atan | 90.8 | 357.3 | 277.3 | 499.3 | 433.3 |
| Asin | 86.7 | 415.9 | 333.6 | 522.2 | 472.2 |
| Exp | 89.2 | 181.1 | 115.8 | 383.9 | 280.7 |
| Log | 77.1 | 263.7 | 193.7 | 449.2 | 349.2 |
| Pow | 138.8 | 366.1 | 242.5 | 693.2 | 506.8 |
| Sqrt | 28.1 | 34.1 | 40.1 | 89.0 | 112.0 |
| IsNan | 27.1 | 93.1 | 53.1 | 299.0 | 138.0 |
| **geometric mean / `<cmath>`, all 56** | | **2.96** | **2.24** | 334.8 steps | 256.1 steps |
| **the 28 transcendental ones** | | **3.66** | **2.68** | | |

Sqrt, Abs and the rounding functions got slower here only through the harness: `fns.Run`'s switch over 56 ids is now
a binary search (about 6 compares) where id 0 used to be the first test of a chain.

Wall clock (`run_math.sh`'s `bench.okay`, best of 5 runs each, the old and new compiler and `<cmath>` run in turn; a
shared machine, load about 1): geometric mean 3.40 to **3.00** times `<cmath>` over the 56, 3.94 to 3.65 over the
transcendental ones. Examples: Log 4.67 to 2.61, Atan 4.59 to 3.83, Atan2 2.25 to 1.83, CopySign 2.18 to 1.13, IsNan
3.74 to 1.49; Sin 1.41 to 1.56 and Exp 0.83 to 1.01 moved the other way within this machine's noise. What is left is
mostly the algorithms' double-double work (Asin and Acos 6 to 7 times, the f32 functions computed in f64) and the
`movaps` copies of two-address SSE.

### 39.3 Tests

New: `tests/run/switch_search` (signed, unsigned and i8 switches against if-chains; fails with a signed compare in
the search), `tests/run/float_to_i64` (NaN of both signs, the infinities, +-2^63, the doubles next to them, 9.3e18,
-0.0, +-1.5; also the same rule written as tests over 80 values around +-2^63), `test_opt` "range:" (5 checks: `k &
63 < 64` decided, `k & 127 < 64` kept, float compares decided only where the bounds and NaN allow). The raw records of
`acc.okay` (argument and result bits) for all 56 functions, 1,000,000 each, debug and `--release`, are the same bytes
as from the compiler before this work (112 builds, linux-x64). Results of the suites: in the report of this change.

### 39.4 Written from, and IP

Intel SDM vol. 2 (RIP-relative addressing, CVTTSD2SI's integer indefinite, the SSE encodings); the Arm ARM (FCVTZS);
the System V AMD64 psABI 3.2.1 and 3.2.3 (xmm registers); IEEE 754-2019; P. Cousot and R. Cousot, "Abstract
interpretation" (1977) and R. E. Moore, "Interval Analysis" (1966); general compiler techniques (binary search
lowering of a switch, tail duplication of a branch, liveness at calls). Our own code; nothing taken from GCC, LLVM or
any other compiler or library. Possible IP conflicts: none found.

## 40. C functions with `...` (2026-12-03)

**What.** An `extern "C"` declaration may end its parameters with `...` (a C function that takes further arguments,
such as `printf`): `extern "C" { f64 host_mix(i32 count, ptr<u8> kinds, ...) }`. A call passes the named arguments as
before and any number after them. This was one of the C interop gaps of 21.7, 33.5 and 37.7.

- **The further arguments** are numbers, bools, chars, plain enums and pointers, passed with C's default argument
  promotions (ISO C17 6.5.2.2): an f32 goes as a double, a whole number, bool or char narrower than 32 bits as an int
  (its register already holds it sign- or zero-extended), a whole-number literal as an i32 if it fits, else an i64 (as
  a C integer constant). A struct, str, slice, class or closure is refused (OS2040), as are `ref` and `own` there
  (OS2048); fewer arguments than the named parameters says "takes at least N arguments" (OS2005). `...` is refused on
  a function that is not `extern "C"` and as the only parameter (OS2040).
- **linux-x64** (System V AMD64 ABI 3.2.3, 3.5.7): the further arguments go where named ones of their type would, and
  `al` holds how many vector registers carry arguments (OkayCodegen already did this for okay-cc's calls).
- **windows-x64 objects** (Microsoft x64 convention for varargs): a double in positions 0 to 3 goes in its xmm
  register and its bits in the integer register of the same position, since the callee may read either.
- **linux-arm64** (AAPCS64 as Linux uses it): further arguments are passed exactly as named ones (Apple's platforms put
  them on the stack; not a target here).
- `okayscript lsp` shows `, ...` in such a function's signature.

**Tests.** `interop/varargs` (OkayScript calls a C++ function with `...` with 3, 6, 23 and 6 arguments: promotions of
i8, u8, bool, char, f32, i16, u16, a pointer, an i64 literal, more integers and doubles than registers; the C++ side
reads them with `va_arg` and makes the same calls itself, and both answers are printed side by side): linux-x64 and
the windows-stand-ins run (GCC's `ms_abi` with its `__builtin_ms_va_*` built-ins); linux-arm64 in our simulator with
okay-cc compiling the C++ side (`linux-arm64-okaycc`, all four lines the same); real ARM64 and real Windows runs are
okaycodegen-run's jobs (unverified until they run). `bad/varargs_not_extern`, `bad/varargs_struct_arg`,
`bad/varargs_too_few`.

**Not done.** An OkayScript function that itself takes `...` (`export "C"` with `...`, reading the arguments: a
`va_list` in the language); function pointers across the boundary (done in section 41).

**Written from**, and IP: ISO C17 6.5.2.2 and 7.16 (default argument promotions, `<stdarg.h>`); the System V AMD64
psABI 3.2.3 and 3.5.7; Microsoft's x64 calling convention documentation (varargs); AAPCS64 6.4 and the Linux use of it.
Our own code. Possible IP conflicts: none found.

## 41. C function pointers across the boundary (2026-12-03)

**What.** A new type, `extern "C" (T, U) => R`: the address of a function that follows the target's C calling
convention, 8 bytes. It closes the other C interop gap of 21.7, 33.5 and 37.7 (with section 40).

- **Made from** the name of an `export "C"` or `extern "C"` function used as a value (before this, OS2011 refused
  that): `host_sort(&items[0], 5, okay_descending)`. It may also start a module variable (`extern "C" (f64, i32) =>
  f64 saved = okay_scale_twice`: the address is a relocation in the data). A plain OkayScript function or a lambda
  cannot be one (they use this program's own convention and may carry captures): "only an `export "C"` or `extern
  "C"` function has a C address" (OS2002).
- **Passed** to and from C as a parameter or result of `extern "C"` and `export "C"` functions, kept in locals,
  struct fields and module variables.
- **Called** with `f(args)`, `s.f(args)` or through a module variable, inside `unsafe` (OS2009: C's code runs), with
  the C convention of the target: System V on linux-x64 (`call` through a register), the Microsoft x64 convention in
  windows-x64 objects, AAPCS64 on linux-arm64.
- **Limits:** its parameters and result are numbers, bools, pointers and other C function pointers (OS2041 for a
  struct: an AAPCS64 HFA or an x8 result needs the edge stub of 37.2, which is per named function today); no zero
  value (OS2050's "has no zero"), no `==`; a C function with `...` cannot be named as one yet.
- Also: a call through a module variable that holds a function value (closure or C pointer) now works (it was
  "unknown name"), and `okayscript lsp` writes function types as `(T) => R` and `extern "C" (T) => R` (it wrote
  `<T>` before).

**Tests.** `interop/cfunc`: OkayScript's compare function given to a C++ insertion sort; C++ calling back through a
pointer; a pointer C returns, called from a local, a struct field and a module variable; a C++ pointer and an
OkayScript one passed in and called with an f64 and an i32 argument. Passes on linux-x64, the windows-stand-ins run
(`ms_abi` pointers) and linux-arm64 in our simulator with okay-cc; real Windows and ARM64 in okaycodegen-run
(unverified until it runs). `bad/cfunc_needs_unsafe`, `bad/cfunc_struct_param`, `bad/cfunc_from_plain`.

**Not done.** Structs through C function pointers; a null test (C may hand over a null pointer; calling it crashes as
in C); OkayScript closures given to C with a context pointer (the usual `void* user` pattern can be written by hand).

**Written from**, and IP: the System V AMD64 psABI 3.2.3, Microsoft's x64 calling convention documentation, AAPCS64
6.4; ISO C17 6.3.2.1 and 6.5.2.2 (function designators and calls through pointers). Our own code. Possible IP
conflicts: none found.

## 42. Objects for shared libraries (2026-12-03)

**What.** OkayScript's ELF objects (linux-x64 and linux-arm64, `--emit obj`) can now be linked into a shared library
(`g++ -shared`, an Android `.so`, a plugin) as well as into a program. Before, `ld -shared` refused them ("relocation
R_X86_64_PC32 against symbol `okay_descending' can not be used when making a shared object; recompile with -fPIC");
it is the `--lib`/`--shared` gap of 21.7 and 37.7. There is no new option: every object is written this way, and a
program links the same as before.

The code was already position-independent apart from two kinds of reference, which the object writer
(`tools/okaycodegen/obj/elf.cpp`) now writes differently:

- **To a function or variable this object defines and exports** (`export "C"`): the relocation is against the
  section's own symbol plus the offset, not the global name. A global with default visibility can be replaced by
  another library's copy at load time ("preempted"), so a linker refuses a PC-relative reference to it in a shared
  library; a reference to the section is local. The exported name is still exported. A weak definition keeps its
  name (another object's strong one must win). One effect: inside the library, the function's address is its own,
  while a non-PIE program that takes the address itself may get a PLT stub's address; OkayScript has no `==` on C
  function pointers (section 41), and a PIE program (the default on current Linux and on Android) gets the same one.
- **The address of a C function the object does not define** (section 41, `host_apply(host_double, 21)`): loaded
  from the GOT, the table of addresses the loader fills in. x86-64: the `lea r, [rip+s]` becomes
  `mov r, [rip+s@GOTPCREL]` (opcode 8D to 8B, `R_X86_64_REX_GOTPCRELX`); AArch64: `adrp` + `add :lo12:` becomes
  `adrp :got:` + `ldr :got_lo12:` (`R_AARCH64_ADR_GOT_PAGE`, `R_AARCH64_LD64_GOT_LO12_NC`). Linking a program, GNU
  ld turns them back into the direct form; our own linker (okay-ld, `tools/okaycodegen/link/link.cpp`) does the same
  (it keeps no GOT). Calls of outside functions were already `PLT32` and `CALL26`, which work in a shared library.

Data that holds addresses (string tables, class tables, `extern "C"` pointers in module variables) uses 64-bit
absolute relocations in `.data`, which the loader fills in (`R_X86_64_RELATIVE` once linked). There are no TLS
relocations: in an object, OkayScript never reads `fs` or `tpidr_el0` (its thread pointer is 0 there, `ThreadPointer`
in `Lower.cpp`), so nothing needs a TLS model that a shared library cannot use.

**Tests.** A new interop run, `OKAY_INTEROP_TARGET=linux-x64-shared` (in `build.sh --test`): each program's
OkayScript objects linked into `lib<NAME>.so`, the C++ program linked against it and run; 11 programs pass, the same
output as the static run. `interop/cfunc` gained the GOT case (`named: 43008`), which passes on linux-x64, the shared
run, the windows-stand-ins run and linux-arm64 in our simulator through okay-ld's relaxation. Not run: an AArch64
shared library (no AArch64 linker here; okaycodegen-run's ARM64 job links statically), and an Android `.so` on a
device (unverified). Windows COFF objects are unchanged (a DLL needs no GOT).

**Speed.** A program's code is unchanged except a C function named as a value (one `mov` from the GOT, which a static
link turns back into the `lea`); the benchmark counts cannot move (none of them names a C function).
**Security.** No text relocations: the code stays read-only in a shared library. The writer changes a `lea` or an
`add` only when the bytes are exactly that instruction; otherwise it leaves the relocation as before.

**Written from**, and IP: the System V AMD64 psABI 4.4 (relocation types, GOTPCRELX and its relaxation), ELF for
the Arm 64-bit Architecture 5.7.3 (GOT relocations), the Arm Architecture Reference Manual's ADD (immediate) and LDR
(immediate, unsigned offset) encodings, the System V gABI (symbol binding and visibility, section symbols). Our own
code. Possible IP conflicts: none found.

## 43. okay.math f32 functions in their own precision (2026-12-03)

**What.** Before this change the f32 functions of `okay.math` (`SinF32` to `HypotF32`, 14 of them) converted to f64,
called the f64 function with its double-double work for 0.5 ulp f64 results, and rounded back: the f32 answer
needs about 24 good bits, the f64 path computes 53. They now compute with f64 arithmetic and short polynomials sized
for f32 (`okayscript/okay/math.okay`, four shared cores):

- `TrigF32` (sin, cos, tan; replaced by a correctly rounded version in 43.1): three-part Cody-Waite reduction by pi/2 (`k = round(x * 2/pi)`), then a polynomial to r^11
  for sin and r^12 for cos on |r| <= pi/4 (the first terms of the f64 functions' `SIN_C`/`COS_C` coefficients); the quadrant picks sin, cos or their quotient. Inputs with |x| >= 524288
  (where three parts no longer reduce exactly enough) go to the f64 functions, as do -0 for sin and tan.
- `Exp2F32Core` (exp, exp2, pow): `2^w = 2^(n/64) * 2^r` with the existing 64-entry table and a degree-4 polynomial.
- `Log2F32Core` (log, log2, log10, pow): exponent and mantissa from the bits, mantissa in [sqrt(2)/2, sqrt(2)),
  `log(m) = 2 atanh(s)` with `s = (m-1)/(m+1)`, series to s^13.
- `AtanPosF32` (atan, asin, acos, atan2): 1/a above 1, the sqrt(3) step and pi/6 above tan(pi/12), series to t^15.
  `asin(a) = atan(a / sqrt((1-a)(1+a)))`, `acos(v) = 2 atan(sqrt((1-v)/(1+v)))`.

`HypotF32` is `sqrt(a*a + b*b)` in f64 (no overflow or loss is possible for f32 inputs). Every function sends NaN,
infinities, zeros and the edge of its range to the f64 function, so special cases give the same answers as before.

**Accuracy.** Same rule as the f64 functions (32.3): each result within 1 ulp of glibc's `float` function or closer
to the exact value. `tests/math/run_math.sh` on the 14 functions: 1,000,000 records on linux-x64, 100,000 on
linux-arm64 (our simulator) and windows-x64 (stand-ins), 0 failures. The polynomials' error bounds were worked out
for f32 and checked against the f64 functions over the whole reduced range: largest error 0.500 f32 ulp after
rounding for sin and tan (0.528 and 0.541 before `SIN_C4`/`COS_C4` were added).

**Speed (linux-x64, instructions per call, 1024 calls through the same loop as 39.2):**

| Function | Before | After |
|---|---:|---:|
| SinF32 | 155 | 120 |
| CosF32 | 156 | 117 |
| TanF32 | 246 | 122 |
| AsinF32 | 308 | 102 |
| AcosF32 | 323 | 95 |
| AtanF32 | 248 | 83 |
| Atan2F32 | 295 | 128 |
| ExpF32 | 74 | 73 |
| Exp2F32 | 140 | 72 |
| LogF32 | 172 | 89 |
| Log2F32 | 206 | 88 |
| Log10F32 | 206 | 89 |
| PowF32 | 352 | 137 |
| HypotF32 | 163 | 58 |

Measured by a direct loop per function (1,024 calls minus 0 calls through the same loop on both sides, our ptrace
single-step counter in the scratchpad, the old and new compiler run side by side): the 14 functions went from 1.64 to
3.45 times `<cmath>`'s `float` functions to 0.71 to 1.58 (SinF32 1.58 and CosF32 1.53 are the two above 1.25). Over all
56 functions the geometric mean went from **1.50 to 1.25** times `<cmath>`, and over the 28 transcendental ones from
1.88 to 1.29. This harness has no dispatch switch, so its numbers are lower than 39.2's (2.24 there, which counted
`fns.Run`'s 56-way switch in every call); 39.2's harness was not re-run. The f64 functions' code is unchanged.
Wall clock (`run_math.sh --bench --count 2000`, `--release`, the best of two runs each, the old and new compiler run in
turn on a shared machine): geometric mean over the 56 from **3.00 to 2.34** times `<cmath>` (3.00 is 39.2's number
again), over the 28 f32 functions from 3.91 to 2.40; AsinF32 81 to 19 ns, AcosF32 83 to 13, TanF32 46 to 13, LogF32 25
to 9 (`<cmath>` 6.3, 6.7, 11.4 and 2.6). Still above the 2x goal; what is left is mostly the f64 functions'
double-double work (32.3) and the call and conversion overhead of the short ones.

The f64 functions and every benchmark are unchanged (`bench_check.py`: no benchmark above its baseline).

**Written from**, and IP: Taylor series of sin, cos, atanh and atan, and of 2^r; W. J. Cody and W. Waite, "Software
Manual for the Elementary Functions" (1980, the split constant reduction); the identities asin(a) = atan(a/sqrt(1-a^2)),
acos(v) = 2 atan(sqrt((1-v)/(1+v))), atan(a) = pi/2 - atan(1/a) and atan(a) = pi/6 + atan((a sqrt3 - 1)/(a + sqrt3));
IEEE 754-2019. The exp, log and atan coefficients are 1/n! and 1/n; sin and cos reuse the f64 functions' existing constants. Our own code; nothing taken from glibc, musl, fdlibm or any
other library. Possible IP conflicts: none found.

## 43.1 float Sin, Cos and Tan correctly rounded (2026-12-06)

**Why.** Section 43's short polynomial gave a float within 1 ulp, but not always the nearest float: the clip port
(`clip_compare`) found nine arguments, such as sin(194.045166), where `math.Sin(float)` was one ulp from
`(float)sin((double)x)`. A port that must match C++ bit for bit needs the nearest float every time.

**How** (`TrigFloat`, `TrigParts`, `RoundDDToFloat` in `okayscript/okay/math.okay`). The float is widened exactly and
run through the double functions' own steps, keeping their low parts: `Reduce` (Cody and Waite, or Payne and Hanek for
huge arguments) gives r in [-pi/4, pi/4] as hi + lo, then sin r = r + `SinLo`, cos r = `CosHi` + `CosLo`, and tan is
their quotient with `DivDD`. That hi + lo is within about 2^-58 of the exact value, relative to it. `RoundDDToFloat`
rounds hi to a float and, only when hi is exactly halfway between two floats, lets lo decide. So the answer is the
nearest float unless the exact value lies within 2^-58 of a halfway point. NaN, infinities and zeros still go to the
double functions (sin and tan of -0 stay -0). The old 2^19 limit for huge arguments is gone: every finite float takes
this path.

**Checked.**
- `tests/math/trig_float_scan.okay` runs every positive finite float (2,139,095,039 of them) through all three
  functions. Where the double result is farther than 2^-45 of itself from every halfway point, the nearest float is
  simply the double result rounded once, and the float function must give exactly that. Every other case is printed,
  with any break of sin(-x) = -sin(x), cos(-x) = cos(x), tan(-x) = -tan(x). Result (four parts at once, about 15
  minutes in all): 2,601 cases printed (924 cos, 1,677 sin and tan), no symmetry breaks; all 2,601 are the correctly
  rounded float by the next check.
- `tests/math/trig_float_ref.py` works the printed cases out exactly: pi from Machin's formula, Taylor series at 150
  decimal digits, then the nearest float chosen by exact distance. No C library function is used for a reference.
- `tests/run/math_trig_float.okay` (in `build.sh --test`) holds 507 arguments with their exact answers from that
  script: the nine clip cases, subnormals, values near pi/4, pi/2, pi, 2 pi, huge values up to the largest float, and
  a spread over all exponents with both signs; plus zeros, NaN and infinities. 0 wrong.

**Cost.** The float functions now do the double functions' work, plus one bit test to see whether hi is exactly
halfway (a normal float keeps 24 of the double's 53 bits, so hi is halfway only when the 29 bits below are 1 and then
zeros; only then is the slower check run). Only the needed one of sin and cos is computed. A rough timing (a
`--release` loop of 20 million calls, x in 0..100, wall clock on a shared, loaded machine): `Sin(float)` about 37 ns,
`Sin(double)` about 21 ns. Section 43's figures for SinF32, CosF32 and TanF32 no longer hold; the other eleven float
functions are unchanged. `run_math.sh --bench` did not build on this day (its bench.okay reads a private field,
OS2190), so the table was not re-measured. `bench_check.py`: no benchmark above its baseline (none calls trig).

**Against glibc** (`run_math.sh --only "38 39 40" --count 1000000`): largest true error 0.500 ulp for all three, against
glibc 2.39's `sinf` 0.559, `cosf` 0.560 and `tanf` 1.286; 0.77%, 0.72% and 2.1% of the results differ from glibc's
by one ulp, every time with okay.math the nearer. So a C++ original that calls `std::sin` on a float still differs from
the port in those cases; one that computes `(float)std::sin((double)x)` agrees except in rare cases very close to a halfway
point, where rounding twice (to double, then to float) differs from rounding once.

**Written from**, and IP: the double functions' existing kernels (sections 24 and 32.3); IEEE 754-2019 round to
nearest, ties to even; the reference from Machin's formula and the Taylor series. Our own code; nothing taken from any
C library. Possible IP conflicts: none found.

## 44. Unwind tables in OkayScript's own programs (2026-12-03)

**What.** `okayscript build` for linux-x64 and linux-arm64 now puts `.eh_frame` and `.eh_frame_hdr` into the program,
so gdb, perf and other tools that walk the stack can go through OkayScript frames. Before, only objects had them
(section 37.3): in a program, `gdb`'s `bt` stopped at the first frame (`#1 0x0 in ?? ()`). Now, at a panic's
`exit_group`, it lists the panic routine, each `Deep` frame, `main` and the start code, by address (the program has no
symbol table; the panic's own stack trace names them).

The tables are the ones objects get (`obj/eh_frame.cpp`, one CIE and one FDE per function, adapter and stub). The
executable writer (`writeElfExecutable` for an Image, `obj/elf.cpp`, `ExecutableOptions::unwindTables`) puts them in
the loaded segment after the code and data, resolves each FDE's place-relative `pc_begin` itself (there is no linker),
ends the section with a 4-byte zero, and writes `.eh_frame_hdr`: version 1, `eh_frame_ptr` pc-relative sdata4, the FDE
count, and a table of (start address, FDE address) pairs sorted by start address, data-relative to the header, which
unwinders search by binary search. A `PT_GNU_EH_FRAME` program header points at it. The code does not move: the payload
still starts right after the first program header, and the program header table (now two entries, the `PT_LOAD` and
`PT_GNU_EH_FRAME`) is written at the end of the loaded bytes, where `e_phoff` points; it is inside the segment, so the
kernel's `AT_PHDR` is a mapped address. Both sections are named in the section header table with their addresses
(`SHF_ALLOC`; `SHT_X86_64_UNWIND` on x86-64).

**Cost.** No instruction changes, so the benchmark counts cannot move. The file grows by about 40 bytes per function (its
FDE) plus 8 in the search table (a small test program: 171,080 to 190,152 bytes, 11 %). Windows
programs are unchanged (they have no tables yet; a PE `.pdata` is a separate job). The start code gets an FDE of its own
whose return address is undefined (`DW_CFA_undefined`, `Image::Frame::outermost`), so a debugger stops there instead
of guessing a caller.

**Tests.** `tools/okaycodegen/tests/test_eh_frame.cpp`, `executables()`: for both machines, the same entry and code
bytes as without the option, two program headers (the `PT_LOAD` copied, `PT_GNU_EH_FRAME` over `.eh_frame_hdr`), both
sections loaded, the CIE bytes, the terminator, each FDE's resolved `pc_begin` inside the code and the first one at
the payload's start, the start code's FDE marking it outermost, and the search table sorted and naming each FDE (36 checks). `build.sh --test` runs every native,
panic and bad program on all three targets with the new layout (the ARM64 simulator loads it). By hand: `readelf
--debug-dump=frames` decodes the tables, and gdb's backtrace above.

**Written from**, and IP: the System V gABI (program headers, section headers), the Linux Standard Base Core
specification (`.eh_frame`, `.eh_frame_hdr` and its pointer encodings, `PT_GNU_EH_FRAME`), DWARF 5 chapter 6.4, the x86-64
psABI (`SHT_X86_64_UNWIND`). Our own code. Possible IP conflicts: none found.

## 45. Jump tables for `switch` (2026-12-03)

**What.** A `switch` with 5 or more case values that lie close together is now one compare and one indexed jump
instead of the binary search of note 39 (about log2(n) compares and branches). This is what g++ does with a dense
`switch`, and it was a large part of the cost of the small okay.math functions in their timing harness: every call goes
through `fns.Run`, a 28-way `switch` per precision, which C++'s `math_ref` does with a table.

**OkayCodegen.** One new block end in the IR, `switch index, default, [targets]` (`Inst::Op::Switch`, the targets in
`Inst::labels`): to `labels[index]` when the index, read as an unsigned 64-bit number, is below the table's length,
else to the default. The front end moves the index to start at 0. Every pass that follows the edges of the graph now
goes through one helper, `forEachSuccessor` (and `terminatesBlock`), in `ir/ir.hpp`, instead of each one listing `jmp`
and `br`: the graph (`opt/cfg.cpp`), liveness and register allocation (`ir/ir.cpp`), the constant propagation's feasible
edges (`opt/scalar.cpp`), inlining's label renaming (`opt/inline.cpp`), the loop pre-header (`opt/licm.cpp`) and
x86-64's straight-line runs (`x64/select.cpp`). A switch on a known index, or whose every entry is its default, becomes
a jump (`foldSwitch`); jump threading moves its entries past blocks that only jump.

- x86-64: `cmp idx, n; jae default; lea rcx, [rip+table]; movsxd rdx, dword [rcx+idx*4]; add rcx, rdx; jmp rcx`, the
  table right after it in the code. rcx and rdx are scratch registers of one instruction (not register homes). The same
  code serves System V and Windows x64.
- AArch64: `cmp; b.lo +2; b default; adr x16, table; ldrsw x17, [x16, idx, lsl #2]; add x16, x16, x17; br x16`
  (b.lo skips a plain branch because a conditional one reaches only 1 MiB).
- The entries are 32-bit offsets of each block from the table's start, so the code needs no relocation: it works in
  shared libraries, in Windows images at any base and in objects. The selector writes them once every block of the
  function has its address (`fillJumpTables`, `obj/image.cpp`).

**OkayScript** (`Lower.cpp` `SwitchTable`). After the short case (4 values or fewer, tested in order) a table is used when
the values, taken modulo 2^64, fit in a run of at most 4 slots per value and 4,096 slots in all; the run is the shorter
of the signed and the unsigned order, so `-3 .. 4` and `2^64 - 4 .. 1` (wrapping) both qualify. Holes go to the
default. Otherwise the binary search stays.

**Results.** Executed instructions, exact, in the AArch64 simulator (`okayscript build --release --target
linux-arm64`): every okay.math function through `fns.Run`, 200 inputs each (11,200 calls), 3,155,415 to 2,771,415
(12 % fewer, about 34 instructions per call), the same output. Wall clock on linux-x64 (`run_math.sh --bench --count
2000`): two runs before and after gave 2.29 to 2.04 and 2.13 to 2.16 times `<cmath>` on the geometric mean; this
machine's timing noise is larger than the change, so no wall-clock gain is claimed. The benchmark check
(`tests/bench/bench_check.py`) is unchanged at +0.00 % on every benchmark (none has a dense `switch`).

**Tests.** `tools/okaycodegen/tests/switch_programs.hpp` builds `pick(x)`: a table that names one block twice and the
default once, an index moved to start at 0 and the argument read again after the jump. It runs on this machine for
System V and Windows x64, with the index in a register, in its stack slot and after the optimizer (`test_win64_exec`,
12 checks), in the AArch64 simulator plain and optimized (`test_arm64_programs`, 4), and through the IR interpreter
before and after each optimizer change (`test_opt`, 8: decided, inlined and renamed, threaded, all-default, negative
constant). The new encodings are checked byte for byte (`test_encode`, `test_arm64_encode`). OkayScript:
`tests/run/switch_table.okay` (six switches, all tables: crossing zero, wrapping around the end of u64, the top of u8 and
the bottom of i8, 57 of 64 values, and a state machine with `break` and `continue`), each against a chain of ifs, on all
three targets in `build.sh --test`, also with `--no-opt` and `--release` by hand.

**Written from**, and IP: the Intel SDM vol. 2 (JMP r/m64, LEA, MOVSXD, CMP, Jcc) and the Arm Architecture Reference
Manual (ADR, LDRSW register, BR, B.cond); the jump table itself is a general compiler technique (Aho, Lam, Sethi,
Ullman, "Compilers", 8.5 on switch statements). Our own code. Possible IP conflicts: none found.

## 46. One division in the arctangent core (2026-12-03)

**What.** Atan, Atan2, Asin and Acos all end in `Angle` and `AtanCore` (`okayscript/okay/math.okay`). `Angle` divided
y by x as hi + lo (`DivDD`: two divisions and an exact product), then `AtanCore` divided again for
t = (u - c) / (1 + u c): four dependent divisions per call. Since u = y / x, t = (y - c x) / (x + c y), so `AtanCore`
now takes y and x and forms t directly: one plain division picks c = j/8, and one division (a reciprocal, then the
exact remainder n - q d times the same reciprocal, as `DivDD` does) gives t as hi + lo. c has at most 3 significant
bits, so c times the top 48 bits of a number (Veltkamp's split with 2^5 + 1) is exact and so is c times the rest: c x
and c y as hi + lo cost two multiplications each instead of an exact product (`TwoProdLo`). The numerator, the
denominator and t are each put back in order (hi the rounded value) before use; without that the polynomial was
evaluated on a quotient up to 2^-44 off and the largest error rose from 0.502 to 0.574 ulp (caught by `run_math.sh`'s
true-error column, fixed before this was committed).

**Results.** The same results as before: on 1,000,000 inputs each the same number of differences from `<cmath>` (Asin
547, Acos 285, Atan 53, Atan2 127) and the same largest true errors (0.502, 0.502, 0.500, 0.501 ulp). Wall clock on
linux-x64, `--release`, inputs in [-1, 1], the fastest of 7 runs with the old and new programs taking turns, against
the compiler with jump tables (note 45): Asin 52.8 to 41.3 ns (22 % less), Acos 52.0 to 45.3 (13 %), Atan 26.9 to 21.0
(22 %), Atan2 35.5 to 29.6 (17 %). Executed instructions rise (about 60 per call in the AArch64 simulator): the splits
and re-normalizations are cheap instructions, the two divisions they replace are each one instruction of about 15 to
20 cycles, so the count is not the measure here (the benchmark check has no arctangent). `<cmath>` takes about 8 to 13
ns for these, so Asin and Acos are still about 4 times it: the square root of `Cofactor` (with its own division) and the
division that picks c remain.

**Written from**, and IP: the identity atan u - atan c = atan((u - c) / (1 + u c)); Veltkamp's splitting and Dekker's
exact sums and products (T. J. Dekker, "A floating-point technique for extending the available precision", 1971);
Sterbenz's lemma. Our own code. Possible IP conflicts: none found.

## 47. `do` loops and the rest of interfaces: default bodies, `extend`, bases, generics (2026-12-03)

The language parts that 2.3 and 29.3 listed as not built: with this section all of them are.

- **`do <body> while (condition)`.** The body runs once, then the condition decides whether it runs again; `continue`
  goes to the condition, `break` leaves. A body without braces ends at `while` (`do m += 7 while (m < 20)`). What the
  body sets is set after the loop (it always ran once); a value moved in the body and not set again is refused (OS2059)
  as in the other loops. `do` without `while` after its body is OS1002. `do` is no longer reserved as "stage 3".
- **Default bodies.** An interface method may have a body: a struct or class that implements the interface and does not
  write that method gets the default. The default is copied into each struct that takes it and compiled as a method of
  that struct (so its calls are direct and it fills the struct's vtable slot), but it sees only the interface's own
  methods: a field of the struct, or a method that only the struct has, named on its own or after `this.`, is refused
  (OS2063, "a default body of I sees only I's methods"). So a default means the same for every struct, which is what
  checking it once at the interface would give. Names inside it resolve in the module of the interface that declares
  it. A struct with a field of the method's name cannot take the default (OS2063).
- **`extend S : I, J { methods }`.** Methods and interfaces added to a struct or class declared elsewhere, maybe in
  another module, so a library type can get the program's interface. The methods are checked in the module that writes
  the `extend` and are methods of S everywhere (`public` as usual for use from other modules); no fields. An `extend`
  without `: I` only adds methods; several may extend the same struct. Refused: a type that is not a struct or class
  (OS2062), a generic type (OS2011), a method S already has (OS2004), `Init` or `Cleanup` (OS2046: they belong to S's own
  declaration), an interface whose methods S still lacks (OS2063, unless it has a default).
- **`interface Solid : Shape`.** Solid has Shape's methods, then its own. Its vtable is [cleanup, size, struct id, Shape's
  methods in Shape's order, Solid's own], so a Solid value is a Shape value as it is: `Shape s = solid` copies the two
  words, and `is`/`as` still work (they read the struct id). A struct that implements Solid implements Shape too, and a
  type parameter `T: Solid` has Shape's methods. One base per interface (more than one: OS2011, since the second base's
  methods would not start the vtable); a chain is fine (`Labeled : Solid : Shape`). Refused: a cycle (OS2004), a method
  of the base listed again (OS2004), a Shape value where a Solid is wanted (OS2002). A default body of Shape taken
  through Solid still sees only Shape's methods.
- **A generic struct that implements an interface** (`struct Stack<T> : Sized`). Each instance implements it: the
  interface names are read with the instance's type arguments, its methods (made only when used) are marked used when a
  vtable needs them, and a default body is copied into the instance like any method. An instance without a method
  the interface needs is refused when it is first used (OS2063, naming `Box<i32>`). `extend` of a generic type is still
  OS2011.
- **Generic interfaces** (`interface Source<T>`, `interface Keyed<K, V>`, `interface Sink<T> : Source<T>`). Each list of
  type arguments is an interface of its own (`Source<i64>`), made on first use from the template's declaration, like
  a generic struct's instance; a struct implements `Source<i64>`, a generic struct `Sink<T>` (each instance its own),
  and constraints name them (`M: Keyed<K, V>`: a constraint may now use the generic's other type parameters, for the
  declaration check and at each instance). A default body reads T as the instance's argument. Without its type
  arguments the name is refused (OS2056); a constraint on an interface's own type parameter is OS2011.

**Tests.** `run/do_while.okay` (false at the start, counting, `continue` and `break`, the condition called once per
round, a body without braces, a variable first set in the body, nested loops), `run/interface_default.okay` (defaults
calling other interface methods, a struct that overrides some, a class, dynamic and static dispatch, a list of
interface values), `run/extend_local.okay` and `run/extend_modules/` (a library's struct and class given the
program's interface and new methods), `run/interface_extends.okay` (a three-level chain, Solid to Shape, `is` through
the base, a constraint by Solid), `run/generic_implements.okay` (two generic structs, several instances in one list of
interface values, a default through an instance, `is Stack<str>`), `run/generic_interface.okay` (one and two type
arguments, a generic base, a default with T, a constraint using the other parameters); 16 bad programs. The old `bad/interface_method_body` (a body
was refused) is gone: a body is now a default.

**Written from**, and IP: design note 2.3 and the general ideas of interfaces with default methods and of vtables whose
prefix serves a base interface (single inheritance laid out as a prefix is textbook, e.g. Appel, "Modern Compiler
Implementation", 14.2). Names and rules are our own. Possible IP conflicts: none found.

## 48. `when`: choices made while compiling (2026-12-03)

23.2 row 20 and the decision in 23.4 ("`when` blocks on build constants, no text preprocessor"), as built.

```
when os == windows {                 // at the top of a file: functions, structs, constants... for one target
    const i64 kSep = 92
} else when os == linux {
    const i64 kSep = 47
}
void main() {
    when debug { print("debug build") } else { print("release build") }   // inside a function: a block
}
```

- **The build constants:** `os` (`linux`, `windows`), `arch` (`x64`, `arm64`) from `--target`, and `release` / `debug`
  from `--release`. A condition is made of `os == v`, `os != v`, `arch == v`, `arch != v`, `release`, `debug`, `!`,
  `&&`, `||` and parentheses. Any other name, or a value that is not one of the constant's (a misspelling such as
  `linxu`), is refused (OS2099), so a typo cannot quietly turn a branch off.
- **Where:** among the items of a file (any item, also nested `when`; not `import`, which stays at the top) and as a
  statement. `else when` and `else` chain; the first true branch is kept, none if no branch is true and there is no
  `else`. Inside a function the kept branch is a block of its own: names declared in it end with it (OS2001 after it).
- **Parsed, not checked:** every branch is parsed (a syntax error anywhere is an error on every target), but only the
  kept one is checked and compiled, so a branch may call what only another target has. This is decided in the parser
  (`ModuleParser.cpp`, `BuildConstants`), which the front end gives the target and `--release`; the checker and the
  lowering never see a `when`. The language server parses as a Linux x86-64 debug build.
- **`when` is not reserved:** it is the word only at the start of an item or statement and followed by a name, `!` or
  `(`, so the standard library's variables named `when` stay as they are.
- Tests: `run/when_build.okay` with one expected output per target (`when_build.out`, `.out.linux-arm64`,
  `.out.windows-x64`; `expected_result.sh` now takes `<base>.out.<target>` when it is there), `run/when_release.okay`
  (built with `--release`), and 5 bad programs (an unknown constant, an unknown value, a syntax error in a branch not
  taken, a mistake in the taken branch, a name used after its `when` block).

**Written from**, and IP: design note 23.4; the idea of compile-time conditions on target constants is general (C's
`#if`, conditional compilation in many languages); the syntax and rules are our own. Possible IP conflicts: none found.

## 49. Interface methods that throw (2026-12-03)

The first gap of 35.7. An interface method may say `throws E` (also with a default body). Its error comes back from
the call through the vtable exactly as from a direct call (design note 35: the error word in the second result
register, 0 for none; a float result through the hidden slot), so `try`, `catch` and `try { } catch` work on it and
an ignored error is refused as for a direct call (OS2090). The checker finds the method a call runs (`CalledFunc`: a
function of the program, the interface's method behind a vtable call, or a constraint's method in a generic body) and
takes its error from there; the lowering passes the interface method's error type to the indirect call.

A struct's method that implements an interface method must say the same about errors: both throw the same type, or
neither throws (OS2095, "`Count.Next` does not throw, but Source.Next throws E: they must say the same"); a caller
through the interface reads the error word as the interface says, so a mismatch either way would read a register the
callee never set or drop an error. Before this, any throwing interface method or implementation was refused.

Tests: `run/err_interface.okay` (an error from a struct, a class and a default body that uses `try` on another
interface method; `catch` values, a `try` block with `match` on the error) on all three targets;
`bad/err_interface` (a throwing method for a non-throwing interface method), `bad/err_interface_not_throwing` (the
other way round), `bad/err_interface_ignored`. The old `bad/err_interface_method_throws` is gone: that is allowed now.

Still not done (35.7): `main`, errors larger than 8 bytes. Throwing function values and lambdas: section 50.

**Written from** design note 35 (the same calling rule); our own code. Possible IP conflicts: none found.

## 50. Function values and lambdas that throw (2026-12-04)

The second gap of 35.7. A function type may say `throws E`: `(i64) => i64 throws E`. A value of that type is called
like a throwing function: the error comes back in the second result register (design note 35), so `try f(x)`,
`f(x) catch v` and `try { } catch` work on it, and an ignored error is refused (OS2090, "`f` can fail with E").
The error type is part of the function type: `(i64) => i64 throws E` and `(i64) => i64` are different types, and one
is never used as the other (OS2002), because the caller reads the error word as the type says; reading a register the
callee never set, or dropping an error, would both be wrong.

A named function that throws can now be used as a value of the matching type. A lambda throws only when the type it is
made for says so: `(i64) => i64 throws E f = (x) => { if (x < 0) { throw E.Neg; } return x; };`. A lambda made for a
plain function type that uses `throw` or `try` is refused (OS2091, "this lambda does not throw (it throws only where a
function type `(..) => R throws E` is wanted)"). A C function pointer (`extern "C" (T) => R`) cannot throw (OS2095):
C returns no error of ours. The checker finds the error type of a call through a value from the value's type
(`CallError`), and the lowering passes it to the indirect call, as for interface methods (section 49).

Tests: `run/err_func_value.okay` (a named throwing function and a throwing lambda as values, passed to a function that
uses `try` and `catch` on them, a `try` block) on linux-x64, linux-arm64 (simulator) and windows-x64 (stand-ins);
`bad/err_func_value_ignored`, `bad/err_func_value_mismatch`, `bad/err_lambda_plain_throws`, `bad/err_cfunc_throws`;
`bad/err_func_value` now checks that a throwing function is not a value of a plain function type (it was refused
outright before).

Still not done (35.7): `main` (section 51), errors larger than 8 bytes.

**Written from** design notes 29 and 35; our own code. Possible IP conflicts: none found.

## 51. A `main` that throws (2026-12-04)

The third gap of 35.7. `void main() throws E` and `i32 main() throws E` are allowed. An error that leaves `main` (a
`throw` or `try` outside any `try` block) first runs the cleanups a return would run, then okay.core's `MainError`
writes on standard error

    error: `main` ended with the error LoadError.TooBig
      at run/main_throws.okay:28:17

(the case's name, found from the error's tag, and the `throw` or failing call in `main` it left from) and ends the
program with exit code 1; panics keep 70. A `main` that throws and does not fail ends as any `main` does. `MainError`
is compiled into a program only when its `main` throws, so other programs are unchanged. In an object for a C or C++
program (`--emit obj`) the host owns `main`, so nothing changes there.

Tests: `run/main_throws` (a value cleaned up first, then the message and exit code 1), `run/main_throws_ok`, on all
three targets. The old `bad/err_main_throws` is gone: that is allowed now.

Still not done (35.7): an error type that owns something. Errors larger than 8 bytes: section 52; a `ref` result
with an error: section 53.

**Written from** design note 35 and the panic records of design note 3.2; our own code. Possible IP conflicts: none
found.

## 52. Errors larger than 8 bytes (2026-12-04)

The last size limit of 35.7. An error type may be any enum that owns nothing, of any size:
`enum ParseError { Empty, At(i64 line, i64 col), Range(i64 low, i64 high, i64 got) }` (32 bytes) is allowed. One of up
to 8 bytes still travels in the second result register as its bytes plus one. A larger one does not fit there, so:

- The caller passes the address of an **error slot** as a hidden integer argument after the others and before a
  closure's env. A named function called through a function value gets an env it does not read after that, so the slot
  is in the same place for both. The callee writes the error into the slot and returns the error word 1 (0 is still
  "no error"), so the test after each call is the same one compare and branch as before.
- The slot a call gets: for `try F(..)`, the slot the error is going on to: the innermost `try` block's (a local of the
  block) or the function's own (the caller's slot, passed on, so an error passed up through many calls is written once
  and never copied); for `F(..) catch value`, a local that is not read. A `throw` copies the value into that same slot.
  `catch (E e)` reads `e` from its block's slot.
- `main` has no caller to give it a slot: it keeps a local one, and `MainError` (section 51) reads the case from there.

No heap, no tables and no unwinding: the cost is one extra argument on calls of functions that throw a large error.
Errors that own something were still refused (OS2093) until section 54.

Tests: `run/err_big.okay` (a 32-byte error passed on through calls and recursion, caught with a value, in a `try`
block and a nested one with a rethrow, through an interface method, a named function as a value, a capturing lambda,
with a float result and a struct result), `run/main_throws_big.okay`, on all three targets and with `--release`. The
old `bad/err_too_big` is gone: that is allowed now.

**Written from** design note 35 and the hidden-result convention of design note 26; our own code. Possible IP
conflicts: none found.

## 53. A `ref` result with an error (2026-12-04)

`ref T F(..) throws E` is allowed. The place comes back in the first result register as for any `ref` result, the
error word in the second (or the error in the caller's slot, section 52), so `try F(..)` passes the error on and the
place can be read or changed through: `(try Find(ref units, id)).hp -= damage`, `try Slot(ref xs, i) += 10`. The rules
of a `ref` result are unchanged (the place is inside a parameter, design note 29). `F(..) catch value` is refused
(OS2090): `catch` gives a value, and a `ref` result is a place; the call goes in `try { } catch (E e) { }` instead.

Tests: `run/err_ref_result.okay` (a place found in a List and changed through, an error caught in a `try` block, with a
small and a 24-byte error) on all three targets and with `--release`; `bad/err_ref_result_catch`.

Still not done (35.7): an error type that owns something (section 54).

**Written from** design notes 29 and 35; our own code. Possible IP conflicts: none found.

## 54. Errors that own something (2026-12-04)

The last item of 35.7: an error type may own something, such as `enum LoadError { NotFound(String path), Short(i64
got) }`. Such an error always travels in the caller's slot (section 52), even when it is 8 bytes or less (a `Box<T>`
inside one), so it is moved, never copied as plain bytes. The rules are those of any owned value:

- `throw e` moves the value into the slot; `try F(..)` passes the slot on, so the error is not copied on its way up.
- `F(..) catch value` drops the error it does not use, before the value is worked out.
- `catch (E e)`: `e` owns the error and is cleaned up at the end of its block, unless the block moves it out (`throw
  e`, or `match` taking its data).
- An error that leaves `main` ends the program (section 51) without its cleanup, as a panic does.

Tests: `run/err_owning.okay` (a String inside an error: caught with a value, through two calls, in `try` blocks, a
rethrow, a block that does not use it, a small error holding a `Box`; `LiveBlocks()` is 0 at the end) on all three
targets and with `--release`. The old `bad/err_owns` is gone: that is allowed now.

With this, typed errors have no gaps left from 35.7.

**Written from** design notes 22 (ownership and cleanup), 35 and 52; our own code. Possible IP conflicts: none found.

## 55. C++-style type names (2026-12-04)

The owner asked for the traditional C++ type names in place of the short ones, with sizes that stay the same on every
target. What changed:

| Before | Now | Size |
|---|---|---|
| `i8` / `u8` | `signed char` / `unsigned char` | 1 byte (integers; they print as numbers) |
| `i16` / `u16` | `short` / `unsigned short` | 2 bytes |
| `i32` / `u32` | `int` / `unsigned int` | 4 bytes |
| `i64`, `isize` / `u64`, `usize` | `long` / `unsigned long` | 8 bytes on every target, also on Windows |
| `f32` / `f64` | `float` / `double` | 4 / 8 bytes, IEEE 754 binary32 / binary64 |
| `str` / `String` | `string_view` / `string` | 16 / 24 bytes; text is UTF-8 |

`bool`, `void`, `var` and `char` keep their names. `char` is one Unicode scalar value (U+0000..U+10FFFF without
surrogates), stored as a 32-bit unsigned value; character literals are `char`s. The alias words `sbyte`, `byte`,
`ushort`, `uint`, `ulong` are gone. Two-word names are one type everywhere a type can be written (declarations,
parameters, results, fields, generics, arrays, slices, `ptr<..>`, `as`, C-style casts, function types, `extern "C"`
signatures, `SizeOf<..>`). Layouts, precision, overflow rules and generated code are unchanged: only the spelling is.

**OS2100** (checker, `okayscript/native/src/Check.cpp`): a type name OkayScript does not have, at its line and column,
naming what to write. The old names: "`i32` is not a type in OkayScript any more: write `int`". C++ spellings
OkayScript does not have: "`signed` alone is not a type in OkayScript: write `signed char` (8 bits), or `short`, `int`
or `long` (they are signed)", "`unsigned` alone ...: write `unsigned int` (or ...)", "`long long` is not a type in
OkayScript: write `long` (64 bits on every target)", and the same for `long int`, `signed int`, `signed long`,
`short int`, `unsigned short int`, `unsigned long long`, `long double` (write `double`). Tests:
`okayscript/native/tests/bad/old_type_*` and `type_*`.

The script VM takes the same names and refuses the old ones (and `decimal`) with the same wording and no code; `.okbc`
files written before the change load, with their cast words renamed on read (`okayscript/src/Parser.cpp`,
`BytecodeFile.cpp`). Every OkayScript file in the repository, the standard library, the tests and the wiki were
rewritten with `scripts/okayscript_migrate_types.py` (code, expected messages, Markdown). Function and method names
that contain an old type name (`ParseI64`, `AppendF64`, `AsStr`, `HashU64`, `SinF32`, ...) are not renamed: the owner
decides (listed in the wiki, Standard Library Reference, "Names kept for now").
## 56. Arrays over 1 MiB (2026-12-04)

Row 23 of 23.2. An array type (and a struct) may now take up to 1 GiB; before, 1 MiB was the limit of every array
type. Where such a value may live:

- **Module variables over 1 MiB** live in memory the program maps when it starts: the data item is one 8-byte word,
  and `main` fills it with zeroed pages from okay.mem's `OsMap` (mmap on Linux, VirtualAlloc on Windows, through the
  one table of OS calls) before anything else runs. Every use loads that address first (one load, then the same code
  as for any module variable). So a program with `unsigned char[16777216] buffer` is about 190 KB, not 16 MiB, on all three
  targets. Such a variable starts as zeros and takes no starting value; it cannot be `threadlocal` (each thread would
  need its own copy) or hold values that need cleanup, and it is not done yet in `--emit obj` objects (the host's
  program has no start of ours to map it): each is refused with OS2021.
- **Locals, parameters and results** stay at most 1 MiB, as they live on the stack (OS2021 names the variable and
  says what to do instead: a module variable, a List, or lending with `ref`, which passes only the address). A `ref`
  parameter of a large array type is allowed.
- Array literals stay at most 1 MiB (they are built on the stack).

Growable byte buffers, the other half of row 23, are `List<unsigned char>` (section 22).

Tests: `run/big_global.okay` (a 16 MiB buffer, a 2.4 MB table passed with `ref`, a struct with a 4 MiB array; reads,
writes and the starting zeros) on all three targets and with `--release`; `bad/big_local`, `bad/big_param`,
`bad/big_global_init`, `bad/big_threadlocal`.

**Written from** the mmap(2) and VirtualAlloc behaviour okay.mem already uses (design note 22); our own code. Possible IP
conflicts: none found.

## 57. Tables computed while compiling (2026-12-04)

Row 21 of 23.2. A module variable's starting value may now be a call of a function of the program:
`unsigned int[256] crcTable = MakeCrcTable()`. The checker runs the call after every body is checked (`CompileTime.cpp`), on
the checked syntax tree, and puts the result's bytes in the program's data, so nothing runs when the program starts and
the table costs no start-up time (file readers and audio decoders build their tables this way).

- **How it runs:** an interpreter over the checked tree. Every value is a byte array laid out as in memory, so structs,
  arrays, nested arrays and struct literals with default field values come out exactly as the compiled code would see
  them. Integer arithmetic is checked as in a debug build (overflow, division by zero, shifts too far, array bounds);
  floats are IEEE 754 single or double, as the targets compute them (no fused multiply-add, the same rounding).
- **What it may use:** locals, parameters, arrays, structs, `if`, `while`, `for`, `do`, `switch`, `break`, `continue`,
  `return`, calls of other functions of the program (also recursive, up to 1,000 deep), casts and constants.
- **What it refuses**, with OS2020 "while running this at compile time: ..." at the exact place: reading or changing
  another module variable (only constants are known then), methods, `unsafe` code and pointers, functions that throw,
  `match`, lambdas, the heap (`List`, `string`, classes) and system calls; a panic (the message is the one the
  program would print); more than 20,000,000 steps (about 2 seconds here); calls nested over 1,000 deep. A
  starting value that is a call inside a larger expression (`five() + 1`) is still OS2020 (only a whole call is run).
- Module variables over 1 MiB (section 56) still start as zeros: a computed table must fit in 1 MiB.

Not done yet (listed, not dropped): methods, `match` and enums, and `List`/`string` inside a compile-time call (they
need the heap model in the interpreter). They are the next step of row 21 when an engine port needs them.

Tests: `run/compile_time_table.okay` (the CRC-32 table, checked against hand-worked entries 1, 128 and 255 and the CRC
of "hello"; a struct with a default-free literal computed from a loop) on all three targets; `bad/ct_panic`,
`bad/ct_forever`, `bad/ct_global`; `bad/global_not_constant` now uses `five() + 1`.

**Written from** the language's own rules (sections 2, 3.2 and 22) and IEEE 754; our own code. Possible IP conflicts:
none found.
## 58. A panic hook for the program an object is linked into (2026-12-04)

Needed before any engine system written in OkayScript can be a verified replacement (the migration tracker,
`docs/status/okayscript_migration.md`): a failed check inside OkayScript code linked into the engine ended the
process at once (section 21.3), so the engine could not log it or write its crash report.

- `okayscript build --emit obj --panic-hook` makes the object's panics call the host's
  `extern "C" void okayscript_panic(const char* message, unsigned long messageLength, const char* file,
  unsigned long fileLength, long line, long column)` after the usual text on standard error. If the hook returns, the
  process ends with exit code 70 as before; the hook may also end it itself.
- How: a new build constant `panic_hook` for `when` (design note 48), true only with `--panic-hook`; okay.core declares
  the hook and calls it inside `when panic_hook { }`, so an object built without the option, and every executable,
  compiles to the same code as before. `--panic-hook` without `--emit obj` is a usage error (a program of ours handles
  its own panics).
- Not done: a weak symbol (so the hook could be optional in one object), and turning a panic into an error the engine
  recovers from (the OkayScript frames would need cleanup on the way out). The engine's hook logs, writes the crash
  report and ends the process.

Tests: `interop/panic_hook` (the host's hook sees the message and place; exit code 70) on linux-x64, the shared-library
run and the Windows stand-ins.

**Written from** our own section 21.3; our own code. Possible IP conflicts: none found.

## 59. Comparative ports 2 to 5 and PCG32 (2026-12-04)

Rows 1 to 5 of 23.3. Five more pieces of the engine written in OkayScript, each linked into one C++ test program with
the C++ original (`okayscript build --emit obj`, section 21) and run on the same random inputs. The engine keeps running
its C++ copies; no engine C++ file or CMake file changed.

| Port (OkayScript file) | C++ original | Test program (`okayscript/native/tests/interop/`) | What is compared |
|---|---|---|---|
| `okayscript/engine/core/checksum.okay` | `okay::ImageWrite::Crc32` (`Core/ImageWrite.hpp`), `okay::inflate::detail::Adler32` (`Core/Inflate.hpp`) | `checksum_compare` | 20,000 buffers (every length 0 to 63, a tenth longer than Adler-32's 5552-byte run, 40,000 bytes of 0xFF), whole and continued over two pieces; the check values of "123456789" |
| `okayscript/engine/core/base64.okay` | `okay::base64` (`Core/Base64.hpp`) | `base64_compare` | 50,000 encodes (both alphabets, with and without padding) and 50,000 texts for each of the three decoders: good, broken (a character changed, added or removed, line breaks, an extra '='), random |
| `okayscript/engine/math/bounds.okay` | `okay::Bounds` / `okay::AABB` (`Math/Bounds.hpp`) | `bounds_compare` | 14 functions on 100,000 cases: empty, flat and huge boxes, NaN and infinities, rays with zero, axis-parallel and unnormalised directions, starts inside, TRS, perspective and random matrices for Transform |
| `okayscript/engine/core/utf8.okay` | `okay::utf8` (`Core/Utf8.hpp`) | `utf8_compare` | 15 functions on 50,000 texts: well-formed characters of every length mixed with every broken kind (lone continuation bytes, cut-short sequences, overlong forms, encoded surrogates, values above U+10FFFF, C0/C1/F5..FF, random bytes) |
| `okayscript/engine/core/rng.okay` | `okay::Rng` (`Core/Rng.hpp`, PCG32) | `rng_compare` | 2,000 generator pairs (random seeds and streams, 0, all ones) drawing 50 times each through every function, the state text after every draw, forks by number and by name, SetState on 9 broken texts |

**Results, as run here** (linux-x64; `run_interop.sh` also on the windows-x64 objects through the stand-ins, as a shared
library, and with `--release`; the linux-arm64 objects are built, their run is the ARM64 job's): every function gives
**0 differences**: the same integers, the same bytes, the same float bits (a NaN result only has to be a NaN in
`bounds_compare`: which operand's NaN an instruction keeps is not the source's choice; none differed). Gaussian goes
through log, cos and sqrt, okay.math's on one side and the C library's on the other, so it is allowed 1 ulp: all 7,765
draws were exact. Each test was seen failing first: `utf8_compare` against the okay.core decoder as it was (18,354 of
50,000 walks differ: it read a broken sequence as one byte), and each of the others with one rule broken on purpose
(Adler-32 modulo 65520: 19,709 differ; a CRC polynomial bit: 19,987; Base64's leftover-bits rule: 2,368; the slab
test's `>`: 5,853; Below without its rejection step: 9,460 draws). A test cannot pass by seeing only one answer: the
strict decoders, IsValid and Raycast print whether both outcomes were seen.

**Time** (`OKAY_INTEROP_TIMING=1`, best of 5, ns per byte or per call; a shared 4-core machine with a load of about 10
from other builds, so differences under about 30% are noise; C++ is g++ -O2):

| Work | C++ | OkayScript debug | ratio | OkayScript `--release` | ratio |
|---|---|---|---|---|---|
| CRC-32, 1 MiB | 2.8 ns/byte | 2.8 | 1.00 | 2.8 | 0.99 |
| Adler-32, 1 MiB | 0.38 | 0.88 | 2.29 | 0.48 | 1.24 |
| Base64 encode, 1 MiB | 1.6-1.7 | 1.04 | 0.63 | 0.81 | 0.48 |
| Base64 decode lenient, 1 MiB | 0.6 | 1.41 | 2.44 | 1.01 | 1.63 |
| Base64 decode padded, 1 MiB | 17-22 (it grows a std::vector) | 31.8 | 1.89 | 26.5 | 1.18 |
| Bounds Raycast (409,600 rays) | 45-47 ns/call | 102 | 2.16 | 61 | 1.36 |
| UTF-8 Length, 1 MiB | 4.8-8.5 ns/byte | 11.9 | 2.49 | 9.3 | 1.10 |
| UTF-8 IsValid, 1 MiB | 5.1-8.8 | 12.6 | 2.49 | 5.9 | 0.67 |
| UTF-8 ToUtf32, 1 MiB | 4.4-8.5 | 12.2 | 1.43 | 5.6 | 1.25 |
| Rng NextUInt32 (10,000,000) | 1.81 ns/call | 6.44 | 3.56 | 3.41 | 1.88 |

With `--release` every port is within 2x of the C++. The debug builds are slower mostly from their overflow checks on
`+` and `*` (Adler-32's sums, the loop counters) and from calls the optimizer leaves (NextUInt32 through a `ref this`
pointer). The base64 encoder was 10.6 times slower in its first version, which picked each character with a chain of
`if`s; it now indexes the alphabet's text, as the C++ does.

**UTF-8: one decoder and one encoder.** okay.core's `Utf8Decode` and `Utf8Encode` were the language's copies (`foreach`
over a str, okay.text); the engine port is built on them instead of carrying its own, and the self-hosted lexer's own
decoder (`DecodeUtf8At` in `okayscript/native/selfhost/lexer.okay`) now calls `Utf8Decode` too. To give the engine's
results, two rules changed: a broken sequence now takes its maximal subpart (the bytes that were right so far, at least
one; Unicode section 3.9), not always one byte, so a cut-short character is one U+FFFD and not one per byte; and
`Utf8Encode` writes U+FFFD for a surrogate or a value above U+10FFFF (a `char` is always a scalar, so `print` and
`string.Push` are unchanged). `Utf8Decode` with 0 bytes left gives 0 and takes 0. Valid text is decoded by the same
straight-line code as before (the broken case goes to a new `Utf8BrokenLength`); the benchmark check
(`tests/bench/bench_check.py`, arm64 counts) shows +0.00% on all 12 benchmarks. `okay.text`'s `AppendUtf16(List<u16>,
str)` told a broken byte from a real U+FFFD by its length of 1; it now checks for the three bytes EF BF BD. New run test
`tests/run/utf8_broken.okay` (its output worked out by hand): broken sequences of 1, 2 and 3 bytes, a cut-short end,
nothing left, and the encoder on surrogates and U+110000. The selfhost comparison still gives the same token dump as
the C++ lexer.

**How the ports look.** Each keeps the C++ structure and order of operations (rule: same results first), as plain
functions over `ptr<unsigned char>` and a length inside `unsafe`, with methods where the C++ has an object (`Bounds`, `Rng`:
`Rng(seed, stream)` through `Init`), default arguments where the C++ has them, and an `export "C"` function per entry
point for the test. The CRC-32 and Base64 tables are made on the first call (the language has no values computed while
compiling); every call makes the same table, so two threads that both make it write the same numbers. `compare_util.hpp`
gained the shared input sequence, count line and timing helpers the five tests use (no test carries its own copy).

**Compiler gaps found** (not changed here; candidates for the list in 23.2):
- No package root for imports: `engine.math.bounds` cannot `import engine.math.vec3`, its neighbour, because a module
  `a.b.c` is looked for at `a/b/c.okay` beside the importing file or the program, which for a file in
  `okayscript/engine/math/` is `okayscript/engine/math/engine/math/vec3.okay`. So `bounds.okay` declares the three-float
  `Vec3` layout itself (needed at the C boundary anyway) and writes its few vector steps per component, including
  Vec3::Normalized inside Raycast. When a package root exists it should import `engine.math.vec3` and drop them.
- No `~` (bitwise not): written as `x ^ 0xFFFFFFFF` (CRC-32) and `WrappingSub(0, x)` (PCG32's rotation). (`~` done in
  section 82.)
- No values computed while compiling (the CRC and Base64 tables are built on first use, behind a flag).
- An object (`--emit obj`) cannot hold a module variable over 1 MiB (section 56); none of these needed one.

**Not done.** Rng's `Shuffle` and `Choose` are templates over any container in C++; the port has `ShuffleI32` over
`int`s and leaves `Choose` (one call of `Below`) to the caller. `Fork(const char*)` is `ForkNamed(string_view)` and, at the C
boundary, a pointer and a length. `okay::utf8::ToWide`/`FromWide` (the platform's wchar_t) are not ported: OkayScript
has no wchar_t; ToUtf16/ToUtf32 are what they call. Bounds keeps C++'s `Encapsulate`, `Expand` overloads under
`EncapsulatePoint`/`Encapsulate` and `Expand`/`ExpandBy` (OkayScript has no overloading). `okay.text`'s
`string.AppendUtf16` and the port's `FromUtf16` still both join surrogate pairs (one into a String, one into a buffer);
both encode through `Utf8Encode`. Found on the way, in the engine (not changed, the engine's C++ is not this work's):
the engine has two Adler-32 copies, `okay::inflate::detail::Adler32` (header) and `okay::ImageWrite::Adler32`
(`engine/src/Core/ImageWrite.cpp`), the same function. Unverified: the ARM64 runs (objects built here, run in
`okaycodegen-run`), real Windows, and the timings on a quiet machine.

**Written from**: CRC-32: ISO 3309 / ITU-T V.42 (the reflected polynomial 0xEDB88320, all bits flipped at start and
end); Adler-32: RFC 1950 section 8.2; Base64: RFC 4648 sections 3.2, 4 and 5; UTF-8 and UTF-16: RFC 3629 and RFC 2781,
and the Unicode standard's section 3.9 for U+FFFD of maximal subparts; PCG32: M. E. O'Neill's paper (2014), SplitMix64's
mixing function and FNV-1a as the engine's header describes them; the box and slab ray test from the engine's own C++
and general geometry. Every file is our own code, ported from our own C++ (same structure and constants). Possible IP
conflicts: none found (CellWidth's ranges are the engine's own, written from UAX #11's property as ranges; PCG, SplitMix
and FNV are published algorithms, not copied code).
### 59.6 Adler-32 at the C++ speed: 32-bit sums in one instruction (2026-12-04)

Adler-32's inner loop (`a += p[i]; b += a` on `unsigned int` sums) was 9 x64 instructions a byte against g++'s 6: each
sum was a 64-bit add into a scratch register, then a `mov r32, r32` back to keep the low 32 bits, so every sum's chain
was two instructions long. OkayCodegen's x64 selection now folds "op t, a, b; mov.u32 d, t" (Add, Sub, And, Or, Xor,
Mul) into one 32-bit instruction into d when the move follows at once and nothing else reads or sets t
(`fuseLow32`, `x64/select.cpp`; `Inst::low32`): a 32-bit operation gives the low 32 bits of the 64-bit result and
zeroes the upper half (Intel SDM vol. 1, 3.4.1.1), which is what the move kept. The loop is now `movzx; add r9d, ebx;
add r8d, r9d; add; cmp; jb`. Adler-32 over 1 MiB: 0.92-1.05x the C++ time (three runs; was 1.24x), the same output;
in the engine test over 16 MiB 0.97x. It now runs in the engine like CRC-32 (`Adler32` calls `okay_adler32` under
`OKAY_OKAYSCRIPT_CHECKSUMS`, the C++ kept as `Adler32Cpp`), checked on 20,000 random buffers. ARM64's selection is separate and
not changed by this (its Adler-32 speed is not measured: no real ARM64 machine here). bench_check compares ARM64 instruction counts only on this machine (no x64
counter), so it shows no change; the x64 gain is the timing above.

### 59.7 Inflate: the engine's DEFLATE decoder in OkayScript (2026-12-04)

`okayscript/engine/core/inflate.okay` is a full port of `okay::inflate` (`engine/include/okay/Core/Inflate.hpp`): raw
DEFLATE, zlib and one gzip member, the five options, and every error message. The engine calls it under
`OKAY_OKAYSCRIPT_INFLATE` (`okay_okayscript_system(... NEEDS CHECKSUMS)`: it calls `okay_crc32` and `okay_adler32`, so
it is used only with the OkayScript checksums); `RawInto`, `ZlibInto` and `Gzip` dispatch, and the C++ stays as
`RawIntoCpp`, `ZlibIntoCpp` and `GzipCpp`. The design is the C++'s: a 10-bit direct table per code (entry = symbol,
base, extra bits and code length), a search by length for longer codes, and the same fast path (the bit buffer topped
up to 56 bits a symbol, up to three literals a turn, matches copied 8 bytes at a time while the output has 266 bytes
of room). Decisions:

- **The output is the caller's memory.** `okay_inflate` takes a context and a C function `grow(ctx, want)`; the
  engine passes its `std::vector` and a template that resizes it. Not `okay.mem`: its heap lock covers only threads
  OkayScript started, and the engine decodes on several of its own threads at once. It also saves a copy.
- **The fixed codes are built once per stream** that has a fixed block, not at compile time: the compile-time
  evaluator runs no pointer code (OS2020), and a module variable filled on first use would be shared by threads
  unguarded.
- **The table tests are written without wrapping** (`e != 0 && e < (256 << 23)`, not the C++'s `e - 1 < ...`), so
  the code is right in a debug build (overflow panics) as well as with `--release`.
- **Errors are codes** with their text in `Message`; `okay_inflate_message` copies the text, so the engine's `why`
  strings are the same as before.

Checked: `tests/okayscript_compare/interop/inflate_compare.cpp` (through the engine header itself, with
`OKAY_OKAYSCRIPT_INFLATE` defined) on 4,500 whole streams (the engine's encoder, fixed-Huffman streams written by the
test, gzip members with the optional header fields), 18,000 damaged copies (bits flipped, cut short, a byte added) and
6,000 random inputs, each with one of six option sets: 0 differences in success, message, bytes and input used, on
linux-x64, linux-x64-shared and the windows-x64 stand-ins; no panic on any of them. `tests/test_okayscript_systems.cpp`
does the same in the engine build on 1,200 streams. Time on 16 MiB of zlib: 0.8-1.1x the C++ (release build, five runs
while an engine build was running; the debug build about the same). Unverified: a real Windows run, the ARM64 run
(objects built here, run in `okaycodegen-run`), and timings on a quiet machine.

**Written from**: RFC 1950, 1951 and 1952, and our own C++ (`Inflate.hpp`, itself written from the RFCs). Our own
code. Possible IP conflicts: none found (the length and distance tables are derived from RFC 1951's rule while
compiling, as in the C++).

### 59.8 Deflate: the engine's DEFLATE encoder in OkayScript (2026-12-04)

`okayscript/engine/core/deflate.okay` ports `okay::ImageWrite::Deflate` (`engine/src/Core/ImageWrite.cpp`): hash-chain
LZ77 (32 KiB window, chains of 48, 65,536 tokens a block), one dynamic-Huffman block per token block, stored blocks
when smaller, the same bytes. The engine calls it under `OKAY_OKAYSCRIPT_DEFLATE`; the C++ is kept as `DeflateCpp`,
and `ZlibCompress` stays the C++ wrapper (header, `Deflate`, `Adler32`, both of which dispatch). Decisions:

- **The C++ was made reproducible first.** Its Huffman lengths came from `std::make_heap`/`pop_heap`, whose order
  among equal weights is the standard library's own, so no port could give the same bytes without copying that
  library's code (rule 19a). `BuildLengths` now uses Huffman's two-queue construction (leaves sorted by weight then
  symbol, merged nodes in the order made, a leaf taken on a tie), the same in both languages. Output sizes did not
  change (9,375,580 against 9,375,645 bytes over 400 inputs; every stream decodes back).
- **Memory from the caller.** The output grows through the same `grow(ctx, want)` callback as Inflate's, and the hash
  heads, chain links and tokens are in a scratch block the C++ allocates (`okay_deflate_scratch(size)` bytes): no
  `okay.mem`, for the engine's threads (59.7).
- **Faster pieces, same output.** Length and distance codes come from tables made while compiling (the C++ searches
  29 bases per token), matches are compared 8 bytes at a time with an XOR (the C++ compares bytes), and the token
  loop keeps the bit buffer in locals and stores 8 bytes at once (OkayCodegen does not inline `Writer.Put`, which the
  C++ compiler does). Before these it was 1.2-1.4x the C++; after, 0.83-1.02x. The language gap seen on the way:
  no bit-count functions (trailing zeros, leading zeros, population count) in okay.math; the 8-byte compare counts
  bytes instead.

Checked: `tests/okayscript_compare/interop/deflate_compare.cpp` (through the engine's own dispatch, with
`OKAY_OKAYSCRIPT_DEFLATE` defined): 1,300 inputs, every length 0-300 and up to 400 KiB (several 65,536-token blocks),
random, repeating, few-valued and text-like: 0 differences, all decoded back, on linux-x64, linux-x64-shared and the
windows-x64 stand-ins. `tests/test_okayscript_systems.cpp`: 400 more, 0.83x the C++ over 8 MiB (that test built by
hand with the three OkayScript objects; the CMake build is run by the precheck). Unverified: a real Windows run, ARM64,
quiet-machine timings.

**Written from**: RFC 1951 and our own C++. Huffman's construction with two queues is a textbook method (J. van
Leeuwen, 1976). Our own code. Possible IP conflicts: none found.

### 59.9 PNG row filtering: same bytes, not yet the speed (2026-12-04)

PNG filtering got one home first: `engine/include/okay/Core/PngFilter.hpp` (`okay::png`) holds the writer's filter
choice (`FilterRowsCpp`, moved out of `EncodePNG`) and the reader's unfiltering (`UnfilterRowCpp`, moved out of the PNG
decoder), with one Paeth predictor where each file had its own. `FilterRows` and `UnfilterRow` dispatch to
`okayscript/engine/core/png_filter.okay` under `OKAY_OKAYSCRIPT_PNG_FILTER`. The port sums the five candidate filters
in one pass and writes the winner in a second (no memory of its own), and undoes Up 8 bytes at a time in a 64-bit
word (each byte's own sum, no carry between them). `tests/okayscript_compare/interop/png_filter_compare.cpp`: the same rows and PNG files on
1,500 images, the same unfiltered rows for every filter number 0-5 on random rows, and the image back after both, on
linux-x64 and the windows stand-ins. Not in the engine build (rule 2b): with `--release` the filter choice is 2.1x the
C++ and unfiltering 1.4x (Average) to 7.5x (Sub), because g++ -O2 vectorizes these byte loops. What it needs from the
language, for section 61: vector `Load`/`Store` through a `ptr` in `unsafe` code (today an array or a slice only, and a
`ptr` cannot be made a slice), widening `u8x16` lanes to 16 bits (the average and Paeth need 9-bit sums), and
branch-free selects for scalar code like Paeth. **Written from**: the PNG specification (ISO/IEC 15948, section 9)
and our own C++. Our own code. Possible IP conflicts: none found.

### 59.10 Brotli: the engine's RFC 7932 decoder in OkayScript (2026-12-05)

`okayscript/engine/core/brotli.okay` is a full port of `okay::brotli::Decode` (`engine/src/Core/Brotli.cpp`, used for
WOFF2 web fonts): every meta-block kind, block switching, context maps with runs and move-to-front, the four context
modes, NPOSTFIX / NDIRECT, the last-distance ring, static dictionary words, both options and all 36 error messages. The
engine calls it under `OKAY_OKAYSCRIPT_BROTLI` on the `okay_brotli` library; the C++ stays as `DecodeCpp`. Decisions:

- **The RFC data stays in the C++.** The static dictionary (Appendix A, 122,784 bytes) and the 121 transforms
  (Appendix B) are not in the OkayScript file. The C++ dictionary step became one function,
  `detail::DictionaryWord(length, wordId, dst)` (the length check, NDBITS, the transform check, the transformed word),
  which `DecodeCpp` now calls too; the OkayScript code gets it as a C callback `word` and maps its -1 / -2 to the same
  two messages. Every other table (insert, copy and block-count lengths, the context lookups) is worked out while
  compiling from the RFC's rules, as the C++ does.
- **Memory from the caller, twice.** The output grows through `grow(ctx, want)` as Inflate's does (59.7); the prefix
  codes of a meta-block live in a second caller buffer (`std::vector` in `Decode`) through the same callback, as
  32-bit words: a code is the offset of its 8-bit direct table, with its per-length first code, count and slot in the
  33 words before it and its sorted symbols after it (offsets, not pointers, so growing the buffer is safe). Not
  `okay.mem`, for the engine's threads.
- **Speed.** The literal loop keeps the bit reader in locals and loads 8 input bytes at once (the C++ loads one at a
  time); a literal's context is `ctxLast[mode][p1] | ctxBefore[mode][p2]` for all four modes (no branch on the mode);
  each insert-and-copy symbol's two bases and extra-bit counts are one word from a table made while compiling. With
  `--release`: 0.84-1.00x the C++ time (three 16 MiB stream shapes, best of 5, three runs, a machine with load about 5
  on 4 cores); the engine test 0.91x.
- **The panic hook got its own library.** `--panic-hook` objects call `okayscript_panic` (note 58), which was in
  `okay_engine`; the launcher, the browser program and `test_brotli` link `okay_brotli` without the engine, so
  `engine/src/Core/OkayScriptHost.cpp` is now the small library `okay_okayscript_host` that `okay_engine` and
  `okay_brotli` both link (one copy; `okay::Log` is header-only).
- **A compiler bug, worked around here and since fixed** (`CompileTime.cpp` now reads a shift's count with the count's own type; test `tests/run/compile_time_shift_count.okay`): the compile-time evaluator (note 57) reads a shift
  count of type `int` (a literal such as `s >> 6`) with 32 stray bits on top, so `OS2020 shift past the width of
  unsigned long (count 0x55bb00000006)`; whether it shows depends on what was in that slot (it failed on the
  windows-x64 target every time and on linux-x64 for some statements). Smallest case: a function run while compiling
  with `unsigned long[11] a = [...]`, `unsigned long s = 300` and `t[0] = a[s >> 6]`. Compiled code is not affected.
  Brotli's compile-time tables use no shift (division, multiplication, a `Pow2` loop). Other compile-time tables that
  shift by an `int` may be exposed to it.

Checked: `tests/okayscript_compare/interop/brotli_compare.cpp` (through the engine's own dispatch, `OKAY_OKAYSCRIPT_BROTLI`
defined): 2,000 random streams from `tests/brotli_writer.hpp`'s new `RandomStream` (which plans each meta-block in the
order a decoder reads it and works out the output, so the C++ is also checked to decode each to what was written), the
RFC's trivial-compressor streams, 12,000 damaged copies and 20,000 random byte strings, with six option sets: 0
differences in success, message, bytes and input count, on linux-x64 (debug and `--release`), linux-x64-shared and the
windows-x64 stand-ins (debug and `--release`); the ARM64 objects build. Every error message the C++ can reach is hit
(the ones never hit, such as "bad block switch", cannot follow from a complete prefix code in either version). The
failing-first run (a stub port) showed all 34,000 different. `tests/test_okayscript_systems.cpp`: 1,800 more, the same;
`test_brotli` (1,817 checks) and `test_browser_webfont` (76) pass through the OkayScript decoder in the CMake build.
Unverified: a real Windows run, an ARM64 run, quiet-machine timings, the whole engine's CMake build (only `okay_brotli`,
`okay_browser` and their two tests were built through CMake; the engine test was built by hand).

**Written from**: RFC 7932 and our own C++ (`Brotli.cpp`, itself written from the RFC). Our own code. Possible IP
conflicts: none found in the new code; the RFC's dictionary and transform list stay where they were recorded
(`docs/status/THIRD_PARTY.md`, `engine/src/Core/BrotliDictionary-LICENSE.txt`) and are not copied.

### 59.11 Input: the engine's input glue in OkayScript, chosen at start (2026-12-06)

`okayscript/engine/input/input.okay` holds the decisions of the engine's Input folder (`engine/include/okay/Input/**`,
`engine/src/Input/**`, the tracker's row "Input"): `TapHold` (tap or hold), the physical-key glue of `PlatformKeys.hpp`
(`KeyForLetter`, the chars of a key press, of the held main keys and of the extended keys, the mouse masks, the Game
view's button rule), the touch controls of `TouchControls.cpp` (which control holds which finger or the mouse, the pad's
directions, the stick's knob, value and dead zone) and `GameInput.cpp` (the order of the block reasons, the Interact
action's bindings, a component's use key, who owns a pickup, drop or lean key). Decisions:

- **What stays C++, and why.** Walking the scene and reading and writing components stays: the scene is C++ (row
  "Scenes") and OkayScript cannot hold its objects. The calls into OkayInput (`Input::...`, `InputActions::...`) stay:
  OkayInput is C++ (its own row). `engine/src/Input/EngineInputHost.cpp` stays whole: it is only the engine's side of
  OkayInput's C++ interfaces (Prefs, Paths, Accessibility, the platform's controllers, the toast), C++ virtual classes
  installed before `main`. `FeedMouseWheelEvent` stays: two OkayInput calls and a sign. The C++ hands the decisions
  plain facts (structs with the same fields in the same order on both sides, flags as `unsigned char`) or, where a fact
  must be read lazily and in order, a C callback with a context pointer: the block reasons ask `probe(ctx, reason)` one
  at a time, the Interact bindings `read(ctx, device, what, code, player)`, the key glue `held(ctx, key)` and
  `charKey(ctx, c)`. A C++ template that took a lambda gets one `extern "C"` thunk per lambda type (`inputlogic::thunk`).
- **One home for the C++ decisions.** `engine/include/okay/Input/InputLogic.hpp` has every decision as a `...Cpp`
  function on the same facts, and the dispatching functions the engine calls. It includes only the standard library, so
  the comparison test includes it; the key numbers it writes out are checked against `okay::platform::Key` and
  `okay::Input`'s key chars by `static_assert` in `PlatformKeys.hpp`. The C++ files now gather facts first and decide
  after; the decisions are the same, but some facts are now read even when an earlier one already decided (a seat list
  when a build key already matched); none of those reads has an effect.
- **Chosen at start, C++ by default.** With `--release` the OkayScript calls are 1.6x to 3.2x the C++ time per call
  (table below): the C++ inlines these small functions and its lambdas, the OkayScript ones are calls into an object and
  each callback an indirect call. Rule 2b allows no measured path to get slower, so the engine built with
  `OKAY_OKAYSCRIPT_INPUT` (on wherever OkayScript builds objects, as for every system) has both versions and runs the
  C++ one unless the environment variable `OKAY_OKAYSCRIPT_INPUT=1` is set when it starts (`inputlogic::UseOkayScript`,
  read once; tests switch with `SetUseOkayScript`). That keeps the release as fast as before and lets the owner try the
  OkayScript version on it (docs/try_it.md "osinput"). The player and the editor log which one runs
  (`[input] input glue: ...`). `-DOKAY_OKAYSCRIPT_INPUT=OFF` builds the C++ one only. The dispatching functions sit in an
  inline namespace named after the build (`okayscript_version` / `cpp_version`): OkayConsole links the engine and
  `console/system`, which uses `TapHold.hpp` without the engine, so the two sets keep different names.
- **One file.** The four parts share the key numbers and `Char` (a C++ `char` as a sign-extended int); engine modules
  cannot import each other yet (59, "imports between engine modules"), so they are one module.
- **No language capability was missing.** Everything used was there: structs at the C boundary, `ref` to an element
  through a `ptr`, C function pointers with a context, `switch`, float `math.Sqrt`.

Checked: `tests/okayscript_compare/interop/input_compare.cpp`: 2,000 tap-or-hold buttons over 200 frames, 153,600
letter keys, 384,000 key presses, 9,000 held-key sets on 3,000 random keyboard layouts (letters missing, repeated or
anywhere), 10,269 mouse masks and buttons, 2,000 Game-view sequences, 360,000 touch frames (3,000 scenes of up to 8
controls with fingers that land, move, lift, repeat an id and come back, and a mouse), 8,000 edge cases (a finger on a
pad's exact diagonal, a stick exactly at its dead zone, a pickup or seat exactly at its reach), 204,800 block-reason
masks, 120,000 Interact reads and 160,000 each of the four use-key questions, 50,000 each of the pickup and lean owners:
0 differences, floats bit for bit, and every callback asked the same questions in the same order; on linux-x64 (debug
and `--release`), linux-x64-shared and the windows-x64 stand-ins. Changing the OkayScript in five places (a `<` for a
`<=` at the dead zone, at the pad's diagonal, at a seat's and a pickup's reach, a skipped taken-finger check, a wrong
reason bit) made the test fail each time. Time per call or frame, `--release`, best of 5, a machine with load about 10 on
4 cores: a touch frame of 8 controls 2.7x (59 against 163 ns), the held main keys 2.8-3.0x, the extended keys 1.6-1.7x,
tap-or-hold 2.1x (1.2 against 2.5 ns), "use key is" 3.1x. In the engine (Release build, `tests/test_okayscript_systems.cpp`, a 210-object scene with 8 touch controls and 2 fingers, best of 5): `TouchControls::Sample` 4.0 against 4.1 us (+3%, the scene walk dominates), `LeanKeyTaken` 0.96 against 0.99 us (+3%), the held keys 0.17 against 0.44 us (2.5x); the same test found 24,000 touch frames and 155,600 key cases the same. The engine's input tests (`test_input_deep`, `test_input_keyboard_mouse`, `test_touch_controls`, `test_ui_input_guard`, `test_okayscript_systems`) pass with `OKAY_OKAYSCRIPT_INPUT=1` and with `=0` (`test_input_wiring`, `test_interact_seat_dialogue` and `test_mobile` were not run here: the disk was too full to link them). Unverified: a real Windows run,
quiet-machine timings.

**Plain char on ARM64.** The first real ARM64 run (CI) differed in the Interact reads and "use key down": the C++
widened a key's char with `(int)(char)code`, and plain char is unsigned on Linux AArch64 (signed on x86-64 and with
MSVC), so a code above 127 reached the device read as 200 there and as -56 everywhere else; the OkayScript always
sign-extends (`Char`). The C++ now says `signed char`, the same answer on every machine (the engine turns the code
back into a `char`, so nothing it reads changes). `input_compare` checks codes -128 to 255 directly, and
`input_compare_uchar` runs the whole program with `-funsigned-char` (`interop/NAME.cxxflags`), which gave the ARM64
job's exact counts on x86-64 before the fix. Not a compiler problem: the ARM64 code generator did what it was asked.

**Written from**: our own C++ (the functions named above); no outside source. Our own code. Possible IP conflicts: none
found.

### 59.12 Animation: the keyframe curves and the humanoid's procedural motion (2026-12-06)

Row "Animation" of `docs/status/okayscript_migration.md`, the part with no scene: `okayscript/engine/animation/animation.okay`.

- **What moved.** AnimationCurve's `Locate`, `Evaluate` (linear, and the monotone cubic Hermite with Fritsch-Butland
  tangents) and `Reduce` (keyframe reduction of a linear curve); and all of `HumanoidMotion` (the walk and run strides,
  the old and the natural gait, the crouch walk and the crawl, idle, jump, fall, hang, the gestures and emotions, the
  landing's knee give, the kneeling poses). The C++ is the reference and the fallback: the curve functions moved into
  `engine/include/okay/Animation/AnimationLogic.hpp` (`Curve...Cpp`, the class calls them), HumanoidMotion's into
  `HumanoidMotion::cpp`; the public functions dispatch.
- **Run-time choice**, as in the Input port (59.11, PR #1597): an engine built with `OKAY_OKAYSCRIPT_ANIMATION` has both and runs the C++
  unless `OKAY_OKAYSCRIPT_ANIMATION=1` is set at start, because the OkayScript copy is slower per call (rule 2b). The
  player and the editor log `[anim] animation math: ...` once.
- **The C library's math.** The motion calls sin, cos, atan2, acos and pow; the C library chooses their last bit, and
  okay.math's are correctly rounded (float) or within 1 ulp, so the two copies cannot agree to the bit with different
  libraries. HumanoidMotion.cpp names those five through `OKAY_HUMANOID_MOTION_MATH` (std by default), and the
  comparison test compiles it with okay.math's (exported by `animation_compare.okay`): then every value must be the
  same. The engine test measures the real difference: at most 0.000069 degrees on 20,000 poses (78% the same bits).
- **The segment search** is written out in both copies (halving for the first key not before t, what std::lower_bound
  is specified to return), so a curve with a NaN time is searched the same way too.
- **No language capability was missing.** `in` is a keyword (parameters are named `mi`); a struct local must be set
  before use, so a pose starts from `ZeroPose()` (an array without a value is zeros).

Checked: `tests/okayscript_compare/interop/animation_compare.cpp`: 360,000 curve readings and locates (6,000 curves of up
to 40 keys: repeated and nearly repeated times, flat and straight runs, a NaN or an infinity in one in fifty; times
inside, outside, on a key and odd; every wrap mode and out-of-range ones; linear and smooth), 24,000 reductions at nine
tolerances and odd ones, 120,000 each of poses, hip heights, stride frequencies, start phases and landing gives (every
state and invalid ones, random and edge clocks, speeds, phases, blends, angles, landing envelopes; old and natural
gait), the kneeling poses, and 3,904 edges (phase sixty-fourths, a phase exactly at lift-off and touch-down, a curve
spanning exactly Mathf::Epsilon): 0 differences on linux-x64 (debug and `--release`), linux-x64-shared and the windows-x64
stand-ins; the arm64 objects build; the windows-x64 objects link into a MinGW program (not run). Changing the OkayScript
in ten places (the tangent's peak test, the search's `<`, the reduction's `>`, the stance end, the crawl and flight
thresholds, the landing's angle sign, a walk clamp, the wrap's span test) made the test fail each time, except the
idle glance's start (`cyc > 6` against `>=`), which changes nothing: the glance's weight is sin 0 there. Engine
(Release, `tests/test_okayscript_systems.cpp`): 120,000 curve readings and 3,000 reductions the same bits through
AnimationCurve; time per call, best of 5, a machine with load about 5: `AnimationCurve::Evaluate` on 300 smooth keys
25.6-31.9 ns against 49.0-62.6 ns (1.9-2.0x), `HumanoidMotion::Pose` (walk-run blend) 446-571 against 1,143-1,461 ns
(2.6x); interop with `--release`, 2.1x for the curve. The engine's animation tests (`test_animation`, `test_anim_playback`,
`test_animclip`, `test_gait_continuity`, `test_walk_vs_run`, `test_locomotion`, `test_char_anim`, `test_anim_jitter`,
`test_humanoid_template`, `test_stance`, `test_okayscript_systems`) pass with `OKAY_OKAYSCRIPT_ANIMATION=1` and `=0`.
Unverified: a real Windows run, quiet-machine timings.

**Written from**: our own C++ (the functions named above); no outside source. Our own code. Possible IP conflicts: none
found.

### 59.13 Animation: the clip graph's evaluation on plain numbers (2026-12-06)

Row "Animation" of `docs/status/okayscript_migration.md`, the second part: the clip graph part of
`okayscript/engine/animation/animation.okay`, the C++ in `engine/include/okay/Animation/ClipGraphLogic.hpp`.

- **What moved.** Clip sampling (`AnimationClip`): a key's unit quaternion, the per-component quaternion track's
  normalisation, the shorter-arc slerp of two keys (in double), the angle between two rotations and the greedy
  reduction of a linear quaternion rotation. Blend trees and transitions (`AnimStateMachine`): the 2D gradient-band
  weights, the 1D pair a value falls between, a speed-matched tree's rate, an IK weight curve, a transition's exit time,
  its float, int and bool conditions, a layer motion's clip time and phase. Pose blending (`ModelAnimator`): the shared
  blend phase, the directional locomotion blend's two strongest motions, their weight and the order kept from last
  frame, the two-clip crossfade of one bone, and the many-clip weighted sum of one bone with how it lands (override at
  an amount, or additive).
- **What stays C++, and why.** Everything that finds or writes scene objects: binding clips to bones, the masks, root
  motion, events, mirroring, reading parameters by name, `Try`/`Enter`, the interruption order, imported stand-ins
  (rows "Scenes", "Components"). The clip graph builder (`ClipGraph.hpp`) adds components. `Quat::Euler` for euler
  tracks stays with the Math row. The C++ hands the OkayScript plain values: points, IK keys, `Trs` (position,
  rotation, scale) and `PoseAccum` (one bone's sums), laid out the same on both sides.
- **One reference.** The functions moved into `ClipGraphLogic.hpp` as `...Cpp` with the same operations in the same
  order; the classes call dispatchers. Blend-tree functions take an accessor `at(i)`, so the C++ path reads the motions
  in place, with no copy; only the OkayScript path gathers them into an array.
- **The same switch as 59.12.** `OKAY_OKAYSCRIPT_ANIMATION=1` at start runs this part in OkayScript too; the
  `[anim] animation math: ...` line covers it. The C++ path now goes through a dispatcher that reads one relaxed atomic
  per call; that was not timed against the build before this change.
- **The math.** The slerps call acos and sin (double for two keys, float for a layer's `Quat::Slerp`, copied as
  `SlerpCpp`) and cos; they go through `OKAY_CLIPGRAPH_MATH` (std by default), and the comparison test gives them
  okay.math's (`clipgraph_compare.okay`), so every value must be the same.
- **PickMotions without sorting.** The C++ sorts the motions (stable) and walks the sorted pairs. The OkayScript finds
  the same pair in one pass: the nearest threshold at or above the value (lowest index on ties) and the nearest below
  it (highest index on ties). No memory. Thresholds that are NaN have no order in the C++ sort and are not compared.
- **No language capability was missing.** `ref` is a keyword (the fields are `qref`, `rqref`); `math.Round` stands in
  for `std::lround` (ints beyond int's range are left to each platform in the C++ and are not compared).

Checked: `tests/okayscript_compare/interop/clipgraph_compare.cpp`: about 2.6 million cases: 200,000 key and track
quaternions (zero, tiny, NaN, infinite, not unit); 200,000 slerps and angles (near, equal, opposite and random
rotations at fractions in and outside 0..1, dots on both sides of the 0.99999 and 0.9995 lerp limits); 26,000
rotation reductions (repeated and backward times, wobbles, jumps, six tolerances, 2,000 at exactly the skipped key's
angle); 150,000 each of 2D weights, 1D pairs and speed-matched rates (repeated, coinciding and nearly coinciding
motions, values on, between and far outside them, NaN); 200,000 IK curves; 200,000 exit times and conditions (halves,
both sides of 1, odd floats); 200,000 layer times, layer phases and blend phases; 150,000 directional pairs (the
engine's layout and random ones) and pair orders; 200,000 crossfades; 100,000 weighted sums of up to five clips, and
those sums landed as override and additive layers at every amount. 0 differences on linux-x64 (debug and `--release`),
linux-x64-shared and the windows-x64 stand-ins; the arm64 objects build; the windows-x64 objects link into a MinGW
program (not run). Changing the OkayScript in 32 places made the test fail in 29. The three that passed do not change
any result we could reach. Two are the nearest-motion fallback of the 2D weights and the 0.0001 floor of the
directional pair's weight; neither was reached in 3 million random tries, including infinities and NaN. The third is
`QInverse`'s length floor: it is only ever given a unit quaternion. Engine (Release, `tests/test_okayscript_systems.cpp`):
20,000 cases of blend weights, pairs, crossfades, sums and phases the same bits through the dispatchers; slerps and
landed sums within 1.4e-7 with the C library. Time per call, best of 5, load about 5: `SlerpShort` 32.6 against
106.6 ns (3.3x), `Weights2D` of 7 motions 61.9 against 108.6 ns (1.75x), a bone's two-clip layer blend 41.5 against
134.8 ns (3.2x). Most of that is the C boundary and the calls into okay.math's sin and acos; the interop test, where
both sides call okay.math, gives 1.2x, 1.35x and 0.83x. The engine's animation tests (`test_animation`,
`test_anim_playback`, `test_animclip`, `test_anim_clip_tools`, `test_anim_core`, `test_anim_layers`,
`test_anim_state_machine`, `test_anim_sm_layers`, `test_anim_sm_realloc`, `test_anim_quat_slerp`, `test_clip_graph`,
`test_ik_state_weight`, `test_animator`, `test_anim_script_control`, `test_death_lock`, `test_gait_continuity`,
`test_walk_vs_run`, `test_locomotion`, `test_char_anim`, `test_anim_jitter`, `test_humanoid_template`, `test_stance`,
`test_okayscript_systems`) pass with `OKAY_OKAYSCRIPT_ANIMATION=1` and `=0`. Unverified: a real Windows run,
quiet-machine timings, a real imported model's blend in the editor.

**Written from**: our own C++ (the functions named above); no outside source. Our own code. Possible IP conflicts: none
found.

## 60. Libraries loaded while running, and calls through tables of C functions (2026-12-04)

Row 17 of 23.2. OkayScript can load a DLL or a shared object while it runs, find functions and variables in it by name,
and call them; and it can call through a table of C function pointers, such as a COM object's (Direct3D, WASAPI) or
the table a GL loader or a driver hands over.

- **`okay.dylib`** (`okayscript/okay/dylib.okay`): `Open(path) throws LibraryError` gives a `Library`;
  `lib.Symbol(name) throws LibraryError` gives the address (`ptr<unsigned char>`) of a function or a variable; `lib.Close()` lets
  it go; `ErrorText(e)` says an error in words. `LibraryError` is `NotFound`, `NotALibrary`, `NoSuchSymbol`,
  `InvalidName` (a 0 byte in a name; on Windows also text that is not UTF-8), `Closed` (Symbol or Close after Close),
  or `Failed(string reason)` (the loader's own words: dlerror on Linux, "Windows error N"). Linux's dlopen gives only
  words, so `NotFound` (a path with a '/' that does not exist) and `NotALibrary` (a file whose first 4 bytes are not
  ELF's) are worked out by okay.dylib; a bare name that is not found is `Failed` with the loader's words. Every
  function is bound when the library is loaded (RTLD_NOW). A `Library` is not closed when it goes out of scope:
  pointers taken from it would point at code that is gone; it stays loaded until `Close` or the end of the program.
- **An address as a C function pointer:** `addr as extern "C" (T, U) => R` inside `unsafe` (OS2009 outside), from a
  pointer, a u64 or an i64, and back to those; one C function pointer type to another (as C allows). Anything else is
  OS2016. The call then uses the C convention of the target, as for any C function pointer (section 41: System V,
  the Microsoft x64 convention, AAPCS64, through the same `CallC` and `PlanCCall`).
- **COM-style calls:** `mem.TableSlot(object, n)` (okay.mem) reads slot n of the table whose address is the object's
  first word; it is turned into a C function pointer whose first parameter is the object and called with the object
  first: `var release = mem.TableSlot(device, 2) as extern "C" (ptr<unsigned char>) => unsigned int` then `release(device)`. On Windows
  x64 a COM method uses the ordinary Microsoft x64 convention, so nothing else is needed.

**Where it works.** Windows: programs and objects, through kernel32's LoadLibraryW, GetProcAddress and FreeLibrary
(okay.dylib's `extern "C"` functions are kernel32 imports, as okay.os.layer's are; Wide, Units and LastErrorCode of
the Windows layer are public for it). Linux x64 and ARM64: objects (`--emit obj`) only, through the C library of the
program they are linked into (dlopen, dlsym, dlclose, dlerror). A Linux program OkayScript writes is static and has
no C library, and glibc's loader cannot be used without it (it needs the C library's start-up, its thread pointer and
its own TLS), so `import okay.dylib` in a Linux program is refused at the import line (OS2040, saying to build an
object). Writing our own ELF loader for such programs is possible but is not done: a library the program loads would
still need the C library it was linked against.

**Stand-ins.** In `--windows-stand-ins` programs (the tests here) LoadLibraryW knows only kernel32.dll, and its
GetProcAddress gives the stand-ins of GetStdHandle, WriteFile, GetLastError and GetCurrentProcessId, which check the
Microsoft x64 convention (stack alignment, shadow space, the fifth argument on the stack) as every stand-in does, so a
call through such a pointer is checked; a file that exists is ERROR_BAD_EXE_FORMAT and other names
ERROR_MOD_NOT_FOUND (`kernel32_standins.okay`).

**Tests** (as run, linux-x64 machine, shared):
- `run/dylib_windows.okay` (windows-x64 only, `run/NAME.only`, which `run_tests.sh` and `target_programs.sh` now
  read): kernel32.dll opened, GetStdHandle, WriteFile (five arguments) and GetCurrentProcessId found and called through
  pointers, a pointer to u64 and to another pointer type, then each error. Passes with `--windows-stand-ins`, with
  `--release` and with `--no-opt`; the real .exe passes check_pe and is in the okaycodegen-run Windows list (not run
  on Windows yet: unverified).
- `interop/plugin` (linux-x64, linux-x64-shared, windows-x64, linux-arm64): a shared library built by the test
  (`interop/plugin.library`; `run_interop.sh` and `interop_windows.sh` build `NAME.library` files beside the program)
  loaded by path; integer and float functions called, its variable read and changed through its address, a COM-style
  object made by the library and its methods called through `mem.TableSlot` (one with five arguments after the object),
  the library closed and loaded again (its variable starts over), and every error: missing library, a text file, a
  folder (Failed, with the loader's words), a missing name, a 0 byte in a name and a path, Symbol and Close after
  Close. Passes on linux-x64 and in the shared-library run; the linux-arm64 objects are built here (run on ARM64 by
  okaycodegen-run, unverified); the Windows DLL and program are built by `interop_windows.sh` only where MinGW is
  (not here; unverified). Not in the windows-stand-ins run: the object stand-ins have no loader.
- `interop/ctable` (all five runs, including windows-stand-ins and the ARM64 simulator with okay-cc): a COM-style
  counter with AddRef, Release, Add and a six-argument Mix (three doubles; two arguments on the stack with the
  Microsoft x64 convention), a plain table of three functions, and an `export "C"` function's address through u64,
  two other pointer types and `ptr<unsigned char>`.
- Bad programs: `cfunc_cast_needs_unsafe`, `cfunc_cast_small_int`, `dylib_linux_program`, `dylib_arm64_program`.

**Speed and security.** No code a program had before changes (a cast to or from a C function pointer is the same 8
bytes). Loading a library runs its code: a program loads what its author names, and the paths are the program's; on
Windows a bare name follows LoadLibraryW's search, which can find a DLL in the current folder (Microsoft's "Dynamic-
Link Library Search Order"); a program that must not do that passes a full path.

**Not done.** Our own ELF loader for Linux programs (above); `RTLD_GLOBAL` and other dlopen modes, and
LoadLibraryExW's flags; a struct through a C function pointer (section 41's limit); a typed `Symbol<T>` (a function
pointer type cannot be a type argument yet); finding which library a name came from (dladdr).

**Written from**, and IP: Microsoft's Win32 reference pages of LoadLibraryW, GetProcAddress and FreeLibrary and
"System Error Codes"; POSIX.1-2017 dlopen, dlsym, dlclose and dlerror (RTLD_NOW 2 as the Linux C libraries define it);
the System V gABI's ELF identification bytes; the COM binary layout (an object whose first word points to a table of
function pointers that take the object first) as Microsoft's COM documentation describes it. Our own code. Possible
IP conflicts: none found ("COM", "Direct3D", "WASAPI" and "ALSA" are named only to say what can be called).

## 61. SIMD vector types (2026-12-04)

Row 22 of 23.2. OkayScript has ten built-in vector types, each 16 bytes: `f32x4`, `f64x2`, `i8x16`, `u8x16`, `i16x8`,
`u16x8`, `i32x4`, `u32x4`, `i64x2`, `u64x2` (lane type, then lane count). They keep these names after the C++-style type names (section 55): C++ has no
built-in vector types to follow, and a name such as `float4` would hide the lane type's size; the lanes themselves are
`float`, `double`, `signed char` and so on (`v[0]` of an `f32x4` is a `float`).

### 61.1 What the language has

- **Making a vector:** `f32x4()` (zeros), `f32x4(x)` (every lane `x`), `f32x4(a, b, c, d)` (one value per lane),
  `f32x4.Load(arrayOrSlice, i)` (lanes `i` to `i + 3`), `f32x4.FromBits(v)` (the same 16 bytes seen as another vector
  type). Vectors made only of constants may be module variables.
- **Storing:** `v.Store(arrayOrSlice, i)`. Load and Store check the bounds and panic with "vector lanes out of bounds"
  at the call.
- **Operators, lane by lane:** `+ - *` on every type, `/` on float lanes, `& | ^` on integer lanes (refused on float
  lanes, with a pointer to `FromBits`), `<< >>` by one scalar count (a constant past the lane width is refused; a
  variable count is checked at run time: "shift count past the width of the X lanes of T"), unary `-`. `==` and `!=`
  compare whole vectors and give a `bool`.
- **Lanes:** `v[i]` reads a lane (a constant index is one instruction; a variable index is checked); `v[i] = x` writes
  one. Vectors copy, pass, return and sit in structs and arrays like any other 16-byte value.
- **Masks and choice:** `Equal`, `NotEqual`, `Less`, `LessOrEqual`, `Greater`, `GreaterOrEqual` give a mask (the
  integer vector of the same lane width, all ones where true); `mask.Select(a, b)` takes `a` where the mask is set;
  `Any`, `All`, `Not`, `AndNot`.
- **Maths:** `Min`, `Max`, `Abs`, `Sqrt` (float lanes), `Sum` (the horizontal add, giving one lane value).
- **Lane order:** `Shuffle(p0, p1, ...)` picks lanes of one vector, `ShuffleWith(other, ...)` from two; every pick
  is a constant checked against the lane count.
- **Conversions:** `ToF32x4`, `ToI32x4`, `ToF64x2`, `ToI64x2` (float to integer truncates toward zero).

Errors have their own codes and say what to use instead; 16 `bad/simd_*` tests cover them.

### 61.2 IR and code

The front end (Check.cpp, Lower.cpp; the SIMD functions are grouped in their own sections) turns every vector
operation into one IR instruction `Vec` with a sub-operation, the lane width and whether the lanes are floats or
unsigned. Vector values are 16-byte vregs in the float register class; the optimizer passes treat them like other
values (copy propagation, coalescing, dead code, keeping them in registers instead of stack slots).

- **x64 (SSE2 only, `tools/okaycodegen/x64/vector.cpp`):** each operation is the SSE2 instruction for it where one
  exists (packed add, sub, mul, compare, min/max for the lane types SSE2 has, sqrt, shuffles, unpacks, conversions).
  Where SSE2 has none, a lane path does the work one lane at a time through 64 bytes of scratch memory in the frame:
  8- and 64-bit multiplies, 8-bit shifts, 64-bit arithmetic right shifts, 64-bit compares and min/max, unsigned
  compares are done by flipping the sign bit, and i64 to f64 conversions. A function with vector code uses the
  System V float registers xmm4 to xmm15 for values and keeps xmm0 to xmm3 for scratch; spills use 16-byte slots.
- **ARM64 (NEON, `tools/okaycodegen/arm64/vector.cpp`):** every operation has a NEON instruction or a short sequence
  (the three-same, two-register-misc, across-lanes, copy, shift-by-immediate and TBL groups; 64-bit multiplies take
  the lane path). v0 to v7 are scratch; vector values are not kept across calls (AAPCS64 keeps only the low 64 bits
  of v8 to v15), so they live in 16-byte slots there.
- **Windows x64** uses the same x64 code with the Microsoft register split: xmm6 to xmm15 hold values across calls,
  and the prologue saves all 16 bytes of each one it uses.

Every encoding was written from the Intel SDM volume 2 and the Arm ARM A64 Advanced SIMD tables, and the bytes were
checked against hand-worked values. The ARM64 simulator in `tools/okaycodegen/tests/arm64_sim.hpp` gained those NEON
groups so the ARM64 code is run here.

### 61.3 Tests and speed

- `run/simd_int`, `run/simd_float`, `run/simd_memory`: every operation on every type, with expected output worked
  out by hand and by small generators (bits of float results from IEEE 754 rounding); all pass on linux-x64,
  linux-arm64 (simulated) and windows-x64 (Linux stand-ins), each in debug, `--release` and `--no-opt`.
- `panic/simd_load_bounds`, `panic/simd_store_bounds`, `panic/simd_shift_count`.
- `compare/raster_bench`: 60 rounds of 20,000 triangles into a 256x256 buffer, 4 pixels at a time with `f32x4`
  edge functions, against the engine's own C++ `TriangleSpan.hpp` with g++ -O2: same checksums, 1.35 to 1.47 times
  the C++ time (within the 2x target, rule 2b). The geometric mean of all 13 benchmarks stays 1.05. `bench_check`
  has it in its baseline; no other benchmark changed.

### 61.4 Not done yet

- Conversions u64 to and from float, float to u32 and u64, and f32x4 to and from f64x2 (width changes).
- No `~` operator on vectors (`Not()` does it); array literals `[...]` are not vector values.
- A lane write with a constant index goes through memory; a Store inside a loop makes LICM reload slice pointers.
- On x64 the lane path is slow for the operations listed in 61.2; SSE4.1 and AVX are not used (SSE2 runs on every
  x64 CPU).
- Speed on real ARM64 and real Windows is unmeasured (simulated and stand-ins only).

**Written from** the Intel 64 and IA-32 Architectures Software Developer's Manual volume 2 (SSE2 instruction
encodings), the Arm Architecture Reference Manual A64 Advanced SIMD encoding tables, IEEE 754 for the float results,
and the engine's own `TriangleSpan.hpp` for the benchmark's C++ side; our own code, no C intrinsic names. Possible IP
conflicts: none found.

## 62. `dynamic` values and JSON (2026-12-04)

Row 24 of 23.2. Module code can now hold a value whose kind is known only while the program runs, which the engine
needs for JSON files, dialogue data and Visual Scripting values (docs/status/okayscript_migration.md).

### 62.1 Design

- **A value in the standard library, not in the compiler.** A native program has no VM, so `dynamic` is a struct
  written in OkayScript in `okayscript/okay/dynamic.okay` (module `okay.dynamic`): a kind (null, bool, long, double,
  string, list, map) and 16 bytes for the value (a bool or long, a double, or the address of a heap part). A string's
  heap part is a `string`; a list's is a `List<dynamic>`; a map's is two lists (keys and values, in the order the keys
  were added) with a hash index once it has more than 8 keys (linear probing over positions, `HashStr` of the key;
  built again after a removal). Twenty-four bytes in all; all zero bytes is null, so it starts as zeros and its
  `Cleanup` of zeros does nothing (the rule for every type that needs cleanup).
- **Owned like `List` and `string`.** A dynamic needs cleanup, so it moves; its `Cleanup` frees its heap part, which
  cleans up what it holds (`CleanupAndFree`). There is no hidden sharing: `d.Copy()` makes a new one with the same
  contents, all the way down. Reading an item gives a place inside its owner (`d["a"]` is a `ref` result), as `List`
  does; taking it out needs `Copy`, `Pop`, `RemoveAt` (OS2058 says so).
- **Map order.** Keys keep the order they were added in, so JSON read and written again keeps its order, and printing
  is the same on every run. Equality of two maps does not depend on order (JSON objects are unordered).
- **The compiler's part** (Check.cpp, "dynamic values" section; Frontend.cpp; ModuleParser.cpp; Lower.cpp's
  `foreach`). The module is loaded only for programs that write the word `dynamic` (the parser notes it; Frontend adds
  `okay.dynamic` to okay.core's imports, which makes it part of the prelude); others never read it. Then:
  - a bool, a whole number, a float, a `string_view` or a `string` where a dynamic is wanted becomes one (Require
    calls `FromBool`, `FromLong`, `FromUnsigned`, `FromDouble`, `FromText`, `FromString`); a literal there is a
    `long` (or an `unsigned long` past the longs); `x as dynamic` too;
  - `d as T` calls `AsBool`, `AsLong`, `AsDouble`, `AsString`, or `AsWholeIn(lo, hi) as T` for the narrower integer
    types (the range of T written by the compiler);
  - `d[i]` with any whole number calls `Get`/`At` (the index as a `long`), and `d[key]` with a `string_view` or a
    `string` calls `GetKey`/`AtKey`; the place-changing forms are picked where the place changes, as for `List`;
  - operators are the struct's methods (section 29): `Plus`, `Minus`, `Times`, `Divide`, `Remainder`, `Negate`,
    `Equals`, `Compare`; a plain value on the left of a dynamic (`1 + d`) becomes a dynamic first;
  - `print(d)` calls `PrintDynamic` (the JSON text);
  - `foreach (v in d)` and `foreach (i, v in d)` call `LoopItems` (where the items of a list or the values of a map
    lie, one after another) and `Count`, then walk them like an array's; `i` is the position (a map's key is
    `d.KeyAt(i)`). The variable walked is frozen inside the loop (changing or moving it is OS2006/OS2057), so the items
    cannot move under the loop.
  The calls the checker makes name their function directly (a Name with the module in `qual`), so a program's own
  function of the same name does not take their place.
- **Wrong kinds are a panic.** `d as long` on a string, `+` on a bool, a missing key, an index out of range, `<` on
  two lists: each is a panic with its own message, like an index out of range of a `List` (a bug in the program, not a
  condition to handle). Every such operation has a check that does not panic (`Kind()`, `IsLong()`, `Has(key)`,
  `Count()`), so a program that does not trust its data asks first. `==` never panics (different kinds are not equal).
  Text that comes from outside is different: **`ParseJson` throws `JsonError`** (a typed error, section 35) with the
  line, the column (in characters) and the reason, because bad input is normal there and must not stop the program.
- **Numbers.** Two longs give a long (checked for overflow in a debug build, as long arithmetic is); a double on
  either side gives a double; `+` also joins two strings. `==` and `<` compare a long and a double exactly (the
  double's whole part, then its fraction), so `9007199254740993 == 9007199254740992.0` is false although converting
  the long would round it. NaN is never equal and cannot be ordered (a panic).
- **JSON (RFC 8259).** `ParseJson(text)`: one value with white space around it (section 2); objects, arrays, the
  literals, strings (section 7: the two-character escapes, `\uXXXX`, UTF-16 surrogate pairs joined into one character,
  a surrogate without its pair refused because UTF-8 cannot hold it, control characters refused, UTF-8 checked as
  section 8.1 asks, Unicode table 3-7), numbers (section 6: a whole number that fits a long is a long; one with a
  fraction or an exponent, or past the longs, is the nearest double, read by okay.text's correctly rounded
  `ParseF64Status`; `-0` is the double -0.0; a number past the doubles is refused). A key written twice in one object
  is refused (section 4 leaves it open; refusing is the safe choice). Nesting deeper than 512 is refused
  (`kJsonMaxDepth`): reading, copying, printing and cleaning up go one call deeper per level. `ToJson()`: no spaces,
  keys in order, `"`, `\` and U+0000 to U+001F escaped, doubles as the shortest text that reads back as the same
  double (okay.text's `AppendF64`), so finite numbers make the round trip exactly; NaN and the infinities, which JSON
  cannot write, become `null`.
- **Names** are plain words of our own (rule 19g): `Kind`, `KindName`, `IsNull` ... `IsMap`, `AsBool`, `AsLong`,
  `AsDouble`, `AsString`, `Count`, `Push`, `Pop`, `RemoveAt`, `Has`, `Set`, `Remove`, `KeyAt`, `Copy`, `ToJson`,
  `AppendJson`, `ParseJson`, `DescribeJsonError`, `DynamicList()`, `DynamicMap()`, `DynamicKind`, `JsonError`.

### 62.2 Tests (as run, linux-x64 machine, 4 cores, shared with other agents)

- `run/dynamic_basic` (making values, `as`, kinds, lists, maps, `foreach`, `Copy`, building a map from null),
  `run/dynamic_ops` (every operator, exact long/double comparison, a 100-key map through its index and removals),
  `run/dynamic_json` (50 JSON texts worked out by hand from RFC 8259, mistakes with their line and column, bytes that are
  not UTF-8, a round trip), `run/dynamic_json_big` (nesting of exactly 512 read, 513 refused, for arrays and objects;
  20,000 records, 1.56 MB, read, walked and written back byte for byte the same). Each ends with `LiveBlocks()` 0: no
  heap block is left, also after errors thrown in the middle of a document.
- 9 `panic/dynamic_*` (each wrong-kind panic, a missing key, an index, a range, division by zero) and 10
  `bad/dynamic_*` (what cannot become a dynamic, `as char`, an index of the wrong type, changing or moving the walked
  value inside `foreach`, moving out of an item, ignoring `ParseJson`'s error, `&`).
- All of them on linux-x64, linux-arm64 (simulated) and windows-x64 (stand-ins); the whole suite on the three targets.
- `compare/json_bench`: a 300 KB document of 4,000 records read 30 times, walked and written back, against the engine's
  own C++ reader and writer (`engine/include/okay/Core/Json.hpp`) with g++ -O2: the same checksums, 1.16 to 1.26 times
  the C++ time (best of 3 CPU seconds, on a loaded machine). It is in the benchmark check's baseline; no other benchmark
  changed.

### 62.3 Not done yet

- Passing a dynamic to and from the script VM (2.5): the engine's script hosts still use their own values.
- `d.name` for a map key (`.` is for methods; `d["name"]` does it).
- `foreach` gives a map's position, not its key directly (`d.KeyAt(i)`): the key's type would differ between lists and
  maps, which the compiler cannot know.
- Converting to `char`, a struct or an array, and from a struct or an enum (OS2002/OS2016): write the fields one by one.
- Panic messages name the kind found but not the operation's operands (a panic message is a constant; the stack trace
  names the method).
- Nesting deeper than 512 made by a program (not read from JSON) is allowed; cleaning up or printing it goes one call
  deeper per level and can run out of stack (a panic on linux-x64).
- Pretty-printed JSON (with line breaks) is not written; `ToJson` writes one line.

**Written from** RFC 8259 (JSON grammar, sections 2 to 8), the Unicode Standard's table 3-7 (well-formed UTF-8), RFC
2781 (UTF-16 surrogate pairs), IEEE 754 (the exact comparison of a long and a double), and this design note; the hash
index is a textbook open-addressing table. Our own code; the names are our own words. The benchmark's C++ side is the
engine's own JSON code. Possible IP conflicts: none found.

## 63. `function Name(...) -> type`, `constructor` and `destructor` (2026-12-05)

The owner's syntax points 1 and 2 ("function Name(...) -> type", "constructor and destructor"), with no old form kept:

- Every named function and method is `[public] [unsafe] [export "C" | extern "C"] function Name[<T>](params) [-> [ref] R]
  [throws E] { body }`; nothing after the parameters means no result (`-> void` is refused). Interface methods,
  `extern "C"` declarations, `extend` methods and generic functions are written the same way. The lexer has one new
  token, `->` (`Tok::ResultArrow`, added after `Is`, so bytecode token numbers do not move); function types and
  lambdas keep `=>` (`(int) => int`, `(int x) => x + 1`), so `function Adder(long k) -> (long) => long` reads "returns a
  function". No clash: OkayScript has no `->` member access (`p.x` reaches through a `ptr<T>` too).
- `constructor(params) { body }` and `destructor() { body }` go in a struct or class body, without `function` and
  without `this` (both always change the value being made or ended). Inside the native compiler they are still the
  methods named `Init` and `Cleanup` (`FuncDecl.name`), with `ref this`: every rule (who runs them, when, the
  ownership and drop rules, `T(args)`, `T { .. }` skipping the constructor) and the generated code are unchanged. A
  program can no longer write a method named `Init` or `Cleanup` (OS2101) nor call either by hand (OS2045, also for
  `p.constructor()` and `p.destructor()`). Messages, traces and symbols name them `P.constructor` and `P.destructor`
  (MemberWord in `Check.cpp`); one constructor per type (OS2004), default values give it optional parameters.
- **OS2101** (parser, `okayscript/native/src/ModuleParser.cpp`; the texts are shared with the VM in
  `okayscript/include/okayscript/TypeNames.hpp`): a declaration in the old form, at its first word, naming what to
  write: "a function is written `function Name(parameters) -> result`: write `function Add(...) -> long`", the same
  for "a method", "... (no result: nothing after the parameters)", "a constructor is written `constructor(parameters)
  { ... }` (no `function`, no `this`); `Init` is not a method name any more", the destructor likewise, "leave out
  `-> void`". OS2046 covers a constructor with a result, a destructor with parameters, either in an interface or
  `extend`; OS2055 a `this` parameter in either.
- Script VM (`okayscript/src/Parser.cpp`): the same `function` form; parameters and result may stay untyped (no `->`:
  the function returns what `return` gives, as before; `-> int` converts as `int F()` did). C#-style `int F()`, `void
  Update()`, `name(params) { }` and a constructor named like its class are OS2101 (code in the message text). A
  class's `constructor(..)` replaces the class-named one (one per number of values); `destructor()` (kept as the
  method "~", so `.okbc` files need no new format) runs once the object's last reference has gone: the object's map is
  made with a deleter that moves its fields to a waiting list, and the runtime runs the waiting destructors after
  each script call returns and after the top-level code (BasicRuntime::RunDestructors). A class it extends runs its own
  after it. Objects alive when the runtime ends, and reference cycles, never run theirs.
- `scripts/okayscript_migrate_types.py` gained step 2 (declarations) and the `--cpp` (C++ string literals) and
  `--scene` (`script "okayscript" "..."` in scenes) modes; every `.okay` file, the standard library, the self-hosted
  lexer, the wiki, the scenes and the VM test strings in C++ were rewritten with it, the tests of refused forms kept
  (`okayscript-migrate: keep`, and `error=OS2100`/`error=OS2101` wiki blocks).

## 64. Expressiveness round E1: expressions (2026-12-05)

The first round of the expressiveness plan (the owner's request of 2026-12-05: about half the code of C++ for the same
work, with static types, native speed and safety kept). Numbered 64: sections 56 to 62 came from `claude2/work` and 63 is the function and constructor syntax (wave 2). Native
compiler only (`okayscript/native/src/`): the script VM has none of it (its parser is a separate one). Our own design,
from the language's own rules (statements, `match`, `Optional`, typed errors) and general compiler ideas; the owner
defaults of the plan were taken (questions 1, 5, 13, 14). Error codes OS2103 to OS2109.

- **`if` and `match` as values (X6).** `if (c) a else b` where a value is wanted (`else` required, OS2103; `else if`
  chains); `match (v) { pattern [if guard] => value ... }` with the statement's coverage (OS2050) and reachability
  (OS2051) checks. One type for every branch: the wanted type when there is one, else the first branch that is not a bare
  literal (literals take it); a mismatch is OS2002. Only the taken branch runs; what a branch gives moves into the result
  (a variable moved on one path is moved after the `if`, OS2059, as for statements). `throw E.Case` may stand as a branch
  or arm, after `??` or after `catch` (anywhere else OS2105). Patterns gained ranges of whole numbers and chars
  (`'a'..='z'` includes the high end, `0..10` does not; an empty range is OS2052, an arm a range above covers OS2051).
  Lowering: the branches of the statement form, each writing one result (a register, or a slot made before the branches
  for an aggregate); what a branch makes only for itself is cleaned up where the branch ends, so a `string_view` or slice
  result that would look into such a value is refused (OS2108). A `match` value whose arms are literals (or a plain enum's
  cases) with at most a last `_` and no guard is dispatched as `switch` is (section 45: a jump table or a search), through
  the helper `Dispatch` that `switch` now shares. A returned `if` value meets its branches at a block that only returns
  the result; OkayCodegen's `cfg.cpp` copies such a return into each jump to it (and `mov v, X` then `ret v` becomes
  `ret X`), so `return if (c) a else b` is the same IR as a `return` on each side and the inliner sizes it the same.
  Before that it was two instructions bigger, okay.math's `Ceil` was no longer inlined (raster_bench +0.93%), and the
  44 rewrites of round E1 were each one to twelve instructions bigger; `tests/same_code/` checks the two forms on every
  target.
- **Optional sugar (X13).** A `T` where a `T?` is wanted becomes `Has(it)` (`return v`, `T? x = v`, arguments, fields;
  it moves in as `Optional<T>.Has(v)` would); `None` alone where a `T?` is wanted (else OS2053); `a ?? b` (the value inside
  `a`, which moves out, or `b`, worked out only for None; `b` may be a `T?` or `throw`); `a?.Field`, `a?.Method(..)`
  (parsed as `if (a is Has($o)) $o.Field else None`; a `U?` result is not wrapped twice; a method that gives nothing runs
  only for `Has`); `x is Case(..)` for any enum value (`x is None`, `t is Token.Number(n)`). A pattern that names values
  is allowed only as a test of an `if`/`while` condition or of an `if` value, alone or joined with `&&` (else OS2104); its
  names are seen by the later tests and the guarded part. The first test's value lives to the end of the statement (a
  `while`: until the next test); a later test may not name parts of a new value that needs cleanup or of a class object's
  field (OS2104). A name that points into a local variable (an aggregate part, given by `is` or by a `match` arm) cannot
  be used after that variable is changed, moved or lent with `ref` (OS2059 "points into"); this also closes the old hole
  of `match` (an arm that set its subject and then read the name read freed memory).
- **Made from the fields; `with` (X3).** A struct or class with no constructor is made from its fields in order,
  `P(a, b)`; fields with a starting value may be left off the end; too many or too few values is OS2005; a generic one
  takes its type arguments from the fields (`Pair(7, "x")`). It becomes the struct literal `P { x = a, y = b }` (the same
  code). `v with { f = x }` copies the struct `v` (moved when it needs cleanup), cleans up each changed field's old value
  and puts the new one in; on a class or a `weak` field it is OS2107. Named arguments (syntax point 8) are not part of it.
- **Leaving on an error; `from` cases (X14).** `F(x) catch return v`, `catch continue`, `catch break` drop the error and
  leave that way (checked as those statements: OS2017, OS2024). An error enum case written `Case(from E e)` (one value;
  one case per error type, else OS2106) takes the error `E` of a `try` call in a function or `try` block whose error type
  is that enum: the lowering makes the case from the error (through a slot of its own for an error over 8 bytes or one
  that owns something) and sends it on. `throw` is not converted.
- **Wrapping operators (X23)** `+%`, `-%`, `*%`, `+%=`, `-%=`, `*%=`: the operand rules of `+` (the narrower side
  widens), whole numbers only (OS2012), two's complement at the type's width in every build, constant-folded. They are
  the same IR as the removed intrinsics (`Fit(Bin(op))`), so the benchmark set's counts did not move. Owner default 5:
  one spelling, so `math.WrappingAdd/Sub/Mul` are refused with OS2109; `scripts/okayscript_migrate_types.py` step 4
  rewrote every call (23 files) and the wiki's code.
- **ASCII literals as bytes (X24) and the widening shift.** A character literal below 128 where an `unsigned char` is
  wanted is that byte (`c == '/'`, `b - '0'`, `case '+'`, array literals); a non-ASCII one is OS2002. An `unsigned char`
  or `unsigned short` shifted left by a constant not below its width, where a wider unsigned type is wanted, is
  computed in that type (`unsigned int w = p[0] << 24 | p[1] << 16`) instead of OS2015.
- Used in existing code: `okayscript/engine/math/vec3.okay`, `tests/compare/scene_bench.okay`, the self-hosted lexer's
  `Ident`/`OrEq`/`Operator`, and 44 `if (c) { return a } return b` shapes in `okay/math.okay`, `okay/os/*.okay` and
  `okay/thread.okay`. The benchmark check: every count the same except scene_bench, 0.47% fewer instructions.

## 65. Top-level statements: no mandatory `main` or `module`; the command picks native or VM (2026-12-05)

Owner, 2026-12-05: a program needs no `main()` and no `module` line; top-level statements run in written order and the
entry point is made for them; declarations and statements mix; an explicit `main` stays optional and never clashes
with a made one; `module` stays for reusable code; native or VM is chosen by the command (`build`, `run`, `script`,
`check`), not by `module`; engine scripting is unchanged; imported modules never run a program's statements.
`print("Hello World")` alone is a whole native program. Plan: the inspection of 2026-12-05 (fifteen decisions, taken as
the safe defaults); the error codes are OS2110 to OS2113 (not the plan's OS2103 to OS2106, which round E1, section 64, uses).

- **Program file and module file** (`ModuleParser.cpp`, `ParseModule(.., FileRole)`, `ModuleFile.isProgram`). The
  file given to build/run/check (`FileRole::Program`, `Frontend.cpp` files[0]) without a `module` line is a program
  file. The prelude and every imported file are module files (`module` first, else OS1003; an imported one names the
  import: "an imported file starts with `module <name>` (this file is imported as `util`); a file without `module` is
  a program and cannot be imported"). A module file holds declarations only: a statement at its top level is
  **OS2111** "a module file holds declarations only; statements at the top level are for a program file (no `module`
  line): move this into a function" (it used to be OS1002 "expected a variable name"). So an import never runs
  statements, by construction: only files[0] can have a made `main`.
- **Parsing the top level of a program file.** A line that starts with `function`, `struct`, `class`, `shareable
  class`, `enum`, `interface`, `extend`, `const`, `public`, `unsafe` (not `unsafe {`), `threadlocal`, `extern "C"` or
  `export "C"` is a declaration (`Item`, as in a module file); a top-level `when` keeps its declarations in the file and
  runs its statements where it stands, as one block; anything else is `Statement()`. A declaration in the old form
  (`int Add(int a) {`) is OS2101 first, never a call statement. `import` after anything else is OS1002 "`import` lines
  go at the top of the file, before everything else".
- **The made `main`** (`GeneratedMain`, `FuncDecl.generated`): name `main`, position of the first statement, body the
  statements in written order, appended to the file's functions. Its result is `int` when a top-level `return` outside
  lambdas has a value (a bare `return` then gets the value 0), else void. Explicit `main` plus top-level statements is
  **OS2110** at the first statement: "this file has `function main()` and statements at the top level: put the
  statements inside `main`, or delete `main` (the top-level statements are then the program)". A program file with
  neither: OS2014 "nothing to run: write statements at the top of the file, or a `function main()`" (also the new
  text for a module file without `main`). The program's module name is the file's stem when it is a plain identifier
  that is not a word of the language, a type or an imported module's name, else `program` (`add.okay`: `add.Add`).
- **Top-level variables are locals of the made `main`** (decision 2): fully static (definite assignment, moves), any
  type (globals that need cleanup are refused, OS2060, and globals with a run-time value do not exist, OS2020), in
  registers. A function or method that names one gets **OS2112** "`count` is a variable of the program's top-level
  code; a function cannot use it: pass it as a parameter, or make it a `const`" (`ModuleFile.topVars`, checked where
  OS2001 would be said, not inside the made `main` or its lambdas). Top-level `const` and `threadlocal` stay file
  declarations. A program whose functions share a mutable variable keeps `module` + `main`.
- **Checker** (`Check.cpp`): the made `main` may end without `return` (OS2008 skipped; the lowering already ends an
  int `main` with `ret 0`); a top-level `return` of another type is OS2014 "a top-level `return` gives the exit code:
  an int, found long"; the made `main` takes the type of the first error that leaves it (`TakesTopLevelError`, in
  `PassError` and `throw`, after `ErrorType` checks a thrown value), so it ends through okay.core's `MainError` as in
  section 51; a second type is OS2092 "... but the top-level code throws E". In an object (`--emit obj`) top-level
  statements are **OS2113** "an object for a C or C++ program has no main of its own, so top-level statements would
  never run: put them in an `export "C"` function".
- **Lowering: unchanged.** Everything keys on the symbol `main` (arguments, thread setup, `StackGuardStart`, the exit
  code, `CleanTo`, the class-reference module variables and the leak report). Cleanup order is the explicit `main`'s:
  top-level variables in reverse order at the end, at `return` and on the error path. **Zero cost:**
  `okayscript/native/tests/zero_cost/` holds programs written both ways; `run_tests.sh` checks on every target that
  `--release --ir` is the same apart from the source positions, and on linux-x64 that the `--asm` `.text` is the same.
- **Commands** (`Driver.cpp`): `build`, `run`, `check` (native; `check` now takes `--emit obj` too), `script` (the VM
  command line gets everything after `script` unchanged, limits included), `lsp`; `okayscript` alone or `--help`
  lists them. The bare `okayscript file.okay` stays the VM (decision 14: 103 CLI cases, bytecode variants and users
  call it; the engine does not start the binary). The VM-only CMake binary (`okayscript/cli/main.cpp`) accepts a
  leading `script` and refuses `build`/`run`/`check`/`lsp` with "this okayscript has only the script VM". Known
  difference, documented: the VM reads the same text with its own rules (`7 / 2` is 3.5, no 32-bit `int`, top-level
  variables are globals), so docs and the VS Code extension always name the command.
- **Language server** (`Lsp.cpp`): a file with a `module` line is native; one without is a native program unless a
  `project.okayproj` in its folder or one above makes it an engine script, or the client says `fileKind` `program` or
  `script` (`initializationOptions`; VS Code setting `okayscript.fileKind`). The made `main` is not in the outline;
  hover on a top-level variable says so. VS Code extension 0.2.0: **OkayScript: Run as Script (VM)**.
- **Migration** (`scripts/okayscript_migrate_types.py --toplevel`, opt-in step 6 (step 4 is the wrapping operators of section 64, step 5 the generic maths of section 66); `--native` makes step 2 read files
  without `module` as module grammar): a module file with `function main()` at the top level, no module variables
  (other than `const`, `threadlocal`, `extern "C"`), not imported by a file given, becomes a program file (the
  `module` line goes, `main` is replaced by its body one level less indented). The wiki's single-file run and panic
  examples were converted with it; the test programs were not (they are the regression tests of the explicit form),
  except six pairs `run/toplevel_pair_*` that show the same output.
- Tests: `run/toplevel_*` (both owner examples, order, declarations after use, cleanup order, `return` and exit codes,
  errors at the top level, arguments, threads and `threadlocal`, lambdas, `when`, an imported module, an explicit `main`
  without `module`, the six pairs), `panic/toplevel_*`, `bad/` for every refusal (OS2110 to OS2113, OS1003 for an
  import, OS2014 twice, OS2092, OS2101, OS2001, OS2093, OS1002), `tests/commands.sh`, `tests/lsp/test_lsp.py`, CLI
  cases `tests/okayscript_cli/script_*` and `vm_only_build`. Written from the compiler's own sources and general
  compiler practice (an entry function made from top-level code); no other project's code.

## 66. Expressiveness round E2: generic maths (2026-12-05)

The second round of the expressiveness plan (item X5): one generic okay.math for every number type, the constraints
the built-in types meet, ordering for text, and `Self`. Native compiler only (`okayscript/native/src/`); the script VM
has none of it. Our own design, from the language's generics and interfaces (sections 2.3 and 29) and general compiler
ideas (constraints checked once, a choice made per monomorphized copy); owner default 6 of the plan was taken (one
generic `math.Abs` and so on for every number type, the old `*F32` names refused with a message naming the new one, no
second spelling). Error codes OS2120 to OS2125.

- **Built-in constraints.** Four interfaces the compiler knows by module and name (`Check.cpp` `BuiltinIface`):
  `core.Ordered` (`function Compare(this, Self other) -> int`; met by every number type, `char`, `string_view`, and a
  struct that lists it, `string` among them), `math.Number : Ordered` (the integer types, `float`, `double`),
  `math.Integer : Number` and `math.Floating : Number`. A built-in type meets them without listing them; a struct cannot
  list the three number ones (OS2125). A body checked once against its constraints (section 2.3) gets what they give
  `T`: comparisons for Ordered; `+ - * /`, unary `-`, compound assignment, whole-number literals and `as` to and from
  numbers for Number; `% & | ^ << >> ++ -- +% -% *%` for Integer; float literals for Floating. Anything else is OS2124,
  which names the constraint that would give it. A type parameter with one of these constraints is read as a plain
  copied value there (no cleanup); each instance is checked again with its real type (as before), so a step the type
  lacks is refused at the instance, naming it and where it was made (`math.Min` of two `string`s: OS2057, since it
  would move one of two borrowed values). A failed constraint (OS2062) now names the types that meet a built-in one and
  is reported in the file that states the constraint (it was the caller's file with the library's line).
- **A choice by type.** `when T == float { } else when T != long && os == linux { } else { }` inside a generic function
  or a generic struct's methods (the parser knows the type parameters in scope, `TypeScope`, and reads such a `when` as
  the statement `TypeChoice`; build constants in it are decided as before). The checker, working on the instance's own
  copy of the body, keeps the first block whose condition holds and replaces the statement by it; the other blocks are
  neither checked nor lowered for that instance. In the once-only check against the constraints nothing can be decided:
  no block is checked, and a chain with an `else` counts as leaving on every path. Outside a generic, `when T == float`
  is OS2123.
- **Self.** In an interface's methods `Self` is a placeholder for the implementing type: a struct method matches it
  with its own type, a call on a type parameter puts that parameter in its place. An interface that takes or gives
  `Self` cannot be the type of a value (OS2122: the vtable call would not know which type its argument must be), and
  neither can a built-in constraint (`Ordered o = 5`). In a struct's or class's methods and in a default body an
  interface gives them, `Self` is that type (a binding in the method's type parameters). Elsewhere OS2121.
- **Text order.** `<`, `<=`, `>`, `>=` on `string_view` call okay.core's new `StrCompare` (bytes, which for UTF-8 is
  code point order; a prefix first) and compare its result with 0; `x.Compare(y)` is built in on numbers, `char` and
  `string_view` (`(x > y) - (x < y)` on numbers, so a NaN gives 0); `string` implements Ordered with `Compare`, so the
  operator methods of section 29 give it `<` and `List<string>.Sort()` works. `<` on `string_view` was OS2012 before.
- **Generic okay.math.** Each function with a `float` and a `double` version is one generic, `function Sin<T:
  Floating>(T x) -> T { when T == float { the old SinF32 body } else { the old Sin body } }`; `Abs<T: Number>`,
  `Min`/`Max<T: Ordered>` add a block for the other types (`-x` below zero, unsigned as is; the smaller of two, the first
  when neither is). Inside the float blocks the calls of the double functions got `as double` where the old code relied
  on a float argument widening to a `double` parameter (a generic call would have made the float version again).
  `Clamp<T: Ordered>` has one body for every type; for `float` it clamps in `float` where ClampF32 went through
  `double`: the same values, except that a signaling NaN is no longer quieted. `Sqrt` and `Floor` stay intrinsics, and
  accept a `math.Floating` parameter in a constraint-only check. `Bits` and `FromBits` cannot be one generic (the
  result's type follows the argument's width), so the checker sends `math.Bits(x)` to the private `DoubleBits` or
  `FloatBits` by the argument's type, as Sqrt does (an integer literal to `FromBits` is an `unsigned long`). `PI`,
  `TAU`, `E`, `INF`, `NAN` lost their type: like literals they take the type where they are used, so `float p =
  math.PI` is the old `PI_F32` (the double nearest pi rounded once to float is the float nearest pi; the same for TAU
  and E, checked by the test). The 28 `...F32` functions and 5 `..._F32` constants are refused with OS2120.
- **Same code.** A generic is compiled once per type it is used with, as a direct call: the instance's body is the old
  function's body, so the code is the same. Measured on a program calling Sin (float and double), Abs, Min, Pow and Clamp
  with the old compiler (F32 names) and the new one (`scratchpad` script `asmcmp.py`: names mapped, offsets, panic-site
  numbers and alignment padding left out): the x86-64 machine code of all 40 okay.math functions both programs contain
  is the same instruction for instruction, and the IR of all 40 is the same for linux-x64, linux-arm64 and windows-x64.
  The executable is smaller (196,272 to 168,232 bytes on linux-x64): a non-generic public function was compiled whether
  used or not, an instance only when used. Results, old against new, on the inputs of `tests/math/run_math.sh` (edge
  values, random bits, uniform and log-uniform values, each function's hard places): the record files are byte for byte
  the same for 55 of the 56 functions (200,000 records each on linux-x64, 20,000 in the arm64 simulator, 50,000 through
  the windows-x64 stand-ins); the 56th, float Clamp, differs in 116 of 200,000 records, each one a signaling NaN input
  (old: quieted, new: as given). `run/generic_math` prints the bits of every function on special inputs; its expected
  output was printed by the old compiler from the same program with the old names. The benchmark check: every count the
  same as before the round.
- **Migration.** `scripts/okayscript_migrate_types.py` step 5 (`--maths-only`; self-tests added): the old names (a call
  with only literal arguments gets `<float>` written, a literal given to `BitsF32`/`FromBitsF32` gets its type, a
  float constant keeps its type with `as float` unless it initializes a `float`), and a module's private copies of
  Clamp (block or one-line form, bounds as parameters or constants) and of Min, Max and Abs on whole numbers are deleted
  and their calls rewritten. Private float copies whose rule differs from okay.math's are kept and listed: C++'s
  `a < b ? a : b` (Mathf::Min, std::min) and `n < 0 ? -n : n` give a NaN or a zero's sign differently from IEEE 754
  minimumNumber and from fabs, and the ports must stay bit-identical to their C++. On this branch: vec3.okay's Clamp01,
  noise.okay's Clamp1 and Clamp01 went to math.Clamp; vec3's Min and Max and noise's Abs stay (C++ rules); the c2 ports
  (`bounds.okay`, `raster_bench.okay`, not on this branch) were run through the tool on a copy: bounds' Clamp goes,
  its MinF/MaxF and raster_bench's MinD, MaxD, AbsD, MinF, MaxF stay for the same reason. Wiki examples that write a
  private helper on purpose keep it (Markdown: names only).
- **Counts** (scratchpad `sloc.py`, code lines / tokens, before and after this round): `engine/math/vec3.okay` 90 / 900
  to 89 / 884 (C glue not counted), `engine/math/noise.okay` 307 / 2,489 to 297 / 2,466, c2's `bounds.okay` (tool run
  on a copy, not compiled) 173 / 1,426 to 168 / 1,410; the library itself grew, `okay/math.okay` 1,129 / 6,988 to
  1,181 / 7,066 (each pair of functions became one generic with a `when` block per type, and the constraints were
  added). Fewer names: 33 public okay.math names (28 functions, 5 constants) are gone.
- Not done: the script VM; `Sign`, `Sorted2` and the Fieldwise maths of the plan (X4, round E3); a type choice in an
  interface's default body; `Self` in a field's type; `math.Min`/`Max`/`Clamp` on `string` values (they would move a
  borrowed value; use `string_view`).

## 67. Expressiveness round E3: reflection (2026-12-05)

The third round of the expressiveness plan (items X17, X2, X1, X4, X15, X26): attributes, `okay.meta`, the methods
okay.core's interfaces make from a type's fields, Fieldwise maths, enum reflection and more that runs while compiling.
Native compiler only (`okayscript/native/src/`, the library `okayscript/okay/`); the script VM has none of it. Our own
design, from the language's rules (interfaces with default bodies, section 47; `when`, section 48; a generic checked
per instance, section 2.2; the interpreter of section 57) and general compiler ideas (code made from a type's fields
while compiling and unrolled before lowering, so the result is the code a person writes by hand); no other language's
names (`derive`, `Debug`, `Clone`, `reflect`, `constexpr` are not used). Owner defaults of the plan taken: 2 (a type
asks by listing interfaces after `:`, no new keyword), 3 (the five interfaces in the prelude), 7 (`@name`,
`@name(args)`). Error codes OS2130 to OS2135.

- **Ordering is `Ordered`.** Round E2 had already put `core.Ordered` (`Compare(this, Self other) -> int`) in the prelude
  as the constraint of things that can be put in order. The plan's `Ordering` would have been a second interface for the
  same method (rule 19e: one thing, one name), so `Ordered` got the default body instead: a struct that lists it without
  writing Compare gets one made from its fields. The five interfaces are Equality, Hashing, Ordered, Copying and Text.
- **Attributes.** The lexer makes `@` a token in module files only (`Lexer(src, attributes)`; the VM's scripts still
  refuse `@`, so their bytecode and tests are unchanged; the self-hosted lexer does the same). `@name` / `@name(args)`
  stands before a struct, class, enum, case, interface, function, method, constant, field or module variable
  (ModuleAst `Attribute`, kept on each declaration and shared by generic instances); an argument is a constant or a
  plain word. The checker resolves every attribute once after the declarations (`ResolveAttributes`): `@packed` and
  `@align(n)` (1 to 16, a power of two: the stack and the heap align to 16) are the compiler's own and only go before a
  struct, where `Layout` puts the fields with no padding (alignment 1) or raises the alignment; `attribute name`
  declares the others, found in the module, then its imports and the prelude, `@alias.name` across modules. Unaligned
  fields of a packed struct are read with the ordinary instructions (x86-64 and AArch64 allow it on normal memory; the
  test runs on all three targets); a packed struct cannot hold an okay.sync value (atomics need alignment).
- **okay.meta** (`okayscript/okay/meta.okay` holds only the text that says what each question is: the compiler answers
  them). `when foreach (f in meta.Fields<T>()) { body }` is the statement `FieldLoop`: in a checked instance (T a real
  type) the checker replaces it by one block per field, each a copy of the body in which the loop's name is replaced
  (`SubstStmt`/`SubstExpr`): `f.name` becomes a text literal, `f.index` a number, `f.Get(v)` the field access `v.x`
  (marked so that it may be written inside an interface's default body, which otherwise sees no fields: listing the
  interface is the type's permission), `f.Has(@a)` true or false, `f.Argument(@a, i)` the attribute's argument. Each copy
  is then checked like hand-written code with that field's type. An `if` whose condition the copy knows (`f.Has(@x)`,
  `f.index == 0`) keeps only the branch taken, as `when` does. `meta.Cases<E>()` walks an enum's cases (`c.name`,
  `c.index`, `c.value`, `c.count`, `c.Is(v)` a tag test made as an `is` pattern, `c.Make((f) => value)` the case made from
  a value per field); `when foreach (f in c.Fields())` inside it walks one case's values, where `f.Get(v)` reads v's
  value of that case: allowed only for a parameter that is only read and that an `if (c.Is(v))` around the loop tested,
  so it never reads another case's bytes. `meta.Make<T>((f) => value)` is a struct literal with every field,
  `meta.All<T>((f) => condition)` the conditions joined with `&&`, `meta.TypeName<T>()`, `meta.Count<T>()`,
  `meta.Has<T>(@a)` constants. In a body checked once against its constraints (T only a type parameter) nothing is
  unrolled: each instance does it. A mistake in a copy says which field it was for; in a copy the library makes for a
  type (an interface's default body, okay.core's helpers for enums) it is OS2132, shown at the field's declaration.
  Once a function that unrolled something is checked, its code is tidied (`Tidy`): an `if` on a constant keeps its
  branch, what follows a `return` goes, a block that declares nothing joins its parent, and `s.Append("a")` then
  `s.Append("b")` on one string variable become `s.Append("ab")`, so `Text`'s pieces are one text per field as by hand.
- **The five interfaces** (`okayscript/okay/core.okay`, the prelude): Equality's Equals is `meta.All` of `==` per field;
  Hashing's Hash starts at 0 and mixes `h *% 31 +% f.Get(this).Hash()` per field; Ordered's Compare compares field by
  field, the last one returned as it is; Copying's Copy is `meta.Make` of each field's `Copy()`; Text's AppendText writes
  `Name { a = 1, b = x }`. For a field of any type to take part, every value has these methods (`ValueMethod`): on the
  numbers, bool, char and string_view `x.Hash()` (okay.collections' HashU64/HashStr, and new HashF32/HashF64 that hash
  0.0 and -0.0 alike), `x.Compare(y)` (round E2's, now also bool and plain enums), `x.Copy()` (any value that owns nothing
  is its own copy, also a struct that lists Copying), `x.AppendText(ref s)` (the string's AppendI64, AppendU64,
  AppendF64, new AppendF32 with its own shortest-digits FormatF32, Push, Append); arrays go to okay.core's SliceEquals,
  SliceHash, SliceCompare, SliceText; enums to EnumEquals, EnumHash, EnumCompare, EnumCopy, EnumText (written in OkayScript
  with meta.Cases: the case first, then its values) and `e.Name()` (a `match` the compiler writes, a jump table or a few
  compares). `==` and `!=` on arrays and on enums with values were OS2012 and now call those. `List` gained Equals, Hash,
  Compare, Copy and AppendText, `Map` Equals, Copy and AppendText, `string` Copy and AppendText (it lists all five now).
  `print(x)` takes anything with text through okay.core's `PrintText`.
- **Fieldwise** (`math.Fieldwise<T>`, okay.math): default bodies for Plus, Minus, Times(T), Divide(T), Negate, Scale,
  Min, Max, Abs, Clamp (okay.math's own per field), AllAtLeast, AllAtMost, and Get/At (`v[i]`, CheckIndex first). Two
  small language changes came with it: an interface method may return a `ref` place when the interface takes or gives
  Self (it is never a value, so no vtable call returns a place); and inside a method, a call `Min(a, b)` whose count of
  arguments does not fit the type's own Min goes to a function of that name the module sees (so Fieldwise's Min can call
  okay.math's). Every field must be the one number type T (OS2133). Not done: `Zero()` and `All(s)` of the plan (the
  language has no static methods; `V()` is the zero value, `V(s, s, s)` the other).
- **Enum reflection.** `E.Count` (a constant), `E.Cases()` (an array of the cases, plain enums), `E.FromValue(n)` (a
  `match` on n giving `E?`, None for no case: never a cast), `e.Name()`, `print(e)`. `T[E]` is an array type with one
  element per case of a plain enum numbered 0, 1, 2 ... (OS2134 otherwise), indexed only by E (OS2135); its literal
  must give every case. The index is still checked while running (a value made with `as` could be out of range).
- **More runs while compiling** (`CompileTime.cpp`, section 57 extended): a module `const` may be a call (`const long K =
  F(5)`, then an array size): the functions it reaches are checked on demand first (`ConstFromCall`, the `ready`
  callback). The interpreter now runs methods (this read or `ref`), `match` statements and values, `if` values, enums
  with values and `T?` (`??`, `is` patterns), `ref` results (`list[i]`), `+% -% *%`, and the heap: memory is a table of
  blocks (each local whose address is taken, each Alloc, each text literal), a pointer is the block number and an
  offset, so every read and write is checked against its block, a freed block or a returned function's local is a
  mistake at its place, and okay.mem's Alloc, Realloc, Free, CopyBytes and MoveBytes are done on the table (256 MiB at
  most). A List or a string can be used inside the call; a result that still holds such memory is refused (the
  program's data cannot point at it). A mistake inside the library is shown at the program's call, with the library's
  place after it. Base64's decode tables are now made this way (no first-call check, and no thread can see them half
  made).
- **Same code as by hand.** Measured with `--asm` and `--ir` on a test program with three structs (int, int, double;
  string, string, int; a nested struct of floats with bool, char and long), each written twice: with the five methods by
  hand (field by field, `&&` for Equals, `h * 31 + next` from 0, the last field's Compare returned) and listing the
  interfaces. Of the 16 method pairs (scratchpad `fncmp.py`: names mapped, offsets left out, virtual registers numbered
  by first use), the IR is the same for 15 on linux-x64, linux-arm64 and windows-x64; the 16th (Hash of the nested
  struct) is one instruction shorter made (the hand-written one needed `c as unsigned int as unsigned long`). On x86-64
  11 are byte for byte the same, 4 the same instructions with a larger stack frame (the made code names one more local:
  one `int c` per field in Compare, `h` where the hand-written Hash was one expression), and the made Hash of the nested
  struct one instruction shorter. vec3.okay's Plus, Minus, Times, Divide and Negate through Fieldwise are the same x86-64 code and IR as its
  hand-written ones; its C comparisons (and those of bounds and base64) still pass bit for bit on all targets.
- **Counts** (scratchpad `sloc.py`, code lines / tokens, before and after): the plan's struct-key program
  (`p/assetkey_today.okay` 86 / 400, its C++ 43 / 282) is 17 / 117 (`p/assetkey_e3.okay`, compiled and run, the same
  three output lines); `engine/math/vec3.okay` 89 / 884 to 82 / 735, `engine/math/bounds.okay` 168 / 1,408 to 155 / 1,112,
  `engine/core/base64.okay` 163 / 1,144 to 159 / 1,141 (all without C glue); the ten programs of the plan that have a C++
  original 1,053 / 6,643 to 910 / 5,912 (C++ 889 / 7,064). The library grew: `okay/core.okay` 1,078 to 1,270 lines,
  `okay/collections.okay` 426 to 547, `okay/math.okay` 1,181 to 1,238, `okay/text.okay` 476 to 491. The compiler grew by
  about 2,000 lines (mostly Check.cpp and CompileTime.cpp).
- **Speed.** The benchmark check: every count the same as before the round (raster_bench is 0.93% above its stored count
  already at the start of the round, measured on the round's base commit). A new benchmark, `compare/derive_bench` (a
  Map with 400,000 struct keys and a Sort of them, against std::unordered_map, std::sort and hand-written operators), is
  in the baseline: 0.66x the C++ time here.
- Not done: the script VM; field visibility (none exists yet, so meta sees every field); a choice by type inside a
  default body; `@c_layout` and `@section`; lambdas, interface values, classes and errors while compiling.

## 68. Expressiveness round E4: serialization (2026-12-05)

The fourth round of the expressiveness plan (item X16): typed JSON (`okay.json`) and our own binary form
(`okay.binary`), made from a type's fields with round E3's okay.meta, and one JSON reader for the whole library. Native
compiler only (`okayscript/native/src/`, the library `okayscript/okay/`); the script VM has none of it. Our own design,
from RFC 8259 (JSON text: numbers section 6, strings and escapes section 7, UTF-8 section 8.1; Unicode 15 table 3-7
for well-formed UTF-8) and general ideas (writing and reading a value field by field with code made while compiling,
so no tree is built); no other library's names or API. Owner default 8 of the plan taken: a missing key keeps the
field's starting value; a value of the wrong kind or an enum number out of range is a mistake; unknown keys are passed
over; `@json(strict)` on a type refuses them. Error codes OS2140 and OS2141.

- **One JSON reader (rule 19c).** c2's reader (`okay.dynamic`'s JsonReader) became `json.Reader` in
  `okayscript/okay/json.okay`, the token reader both use: white space, `true`/`false`/`null`, numbers (`NumberEnd`,
  `NumberValue`, and for typed fields `Whole`/`Unsigned` that read the digits straight into a number), strings (`TextInto`,
  escapes, surrogate pairs, UTF-8), keys (`Key`: a key with no escapes is a view of the text, no copy), the steps of
  objects and arrays (`ObjectStart`/`ObjectNext`, `ArrayStart`/`ArrayNext`), passing over a value (`Skip`, which checks it
  all the same, keys once each), the depth limit (512) and every mistake. `ParseJson` builds its tree with the Reader's
  pieces (`JsonValue`, `JsonArray`, `JsonObject` in okay.dynamic: the arrays and objects walked in line, as before, since
  a call per step cost 1.3%), and turns a `json.ReadError` into its `JsonError` (unchanged for programs). `json_bench`:
  -0.35% instructions (the Reader's loops keep the text and the place in locals).
- **Mistakes, out of the way.** Every ReadError is made by one function (`Reader.Failure`, which calls itself once for
  "expected X, found Y", so the inliner never copies it into the reading code): the line, the column (characters) and
  the place in the document (`cookies[3].sameSite`), found by reading the text before the mistake again (`PathTo`: a
  stack of the arrays and objects open there, with the key or position of each). Reading pays nothing for it.
- **`json.Fields`** (an interface with two default bodies, as round E3's Equality): `WriteJson(this, ref string out)` is
  `{`, then per field (but `@json(skip)` ones) the key text and `WriteValue(ref out, f.Get(this))` and `,`; the last `,`
  becomes `}` (`CloseObject`). Round E3's tidying joins the constant pieces, so a field costs one append of `,"name":`.
  `ReadJson(ref this, ref json.Reader r)` reads the keys of one object: per field (`when foreach`) one comparison of the
  key with the field's key, then `ReadValue(ref r, ref f.Get(this))`; a bit per field (an array sized by
  `meta.Count<Self>()`) refuses a key given twice; a key no field has is remembered (each once) and passed over with
  `Skip`, or refused with `@json(strict)`; after the object, `@json(required)` fields must have been seen. A struct may
  write either method itself: `dynamic` lists `json.Fields` with its own two (any JSON value), so a `dynamic` field
  holds a part of the document whose shape is not known.
- **What each type is** (`WriteValue<T>` and `ReadValue<T>`, one generic each, a `when` chain on T): bool; whole numbers
  of any size (no fraction or exponent; the range of the field's type checked; `unsigned long` read to 2^64 - 1); float
  and double (any number; one too large for a double, or for a float field, is a mistake; NaN and the infinities are
  written as `null`, which reads back as a mistake); char (a string of one character); string (read into the field's
  own buffer); string_view (written only: reading it is refused while compiling, it would point into the text);
  `List<T>` (array), `Map<string, T>` (object, keys once each), `T?` (`null` or the value), plain enums (the case's number,
  `@json(names)` on the enum: its name; a number or name no case has is a mistake, never a cast), structs that list
  `json.Fields`. Anything else (a function value, a class, a pointer, an enum with values, a Map with other keys) stops
  the compile with OS2140 at the field (below).
- **`json.Write(v)`, `json.AppendTo(ref out, v)`, `json.Read<T>(text) throws json.ReadError`, `json.Describe(e)`** take any
  of these types at the top (`json.Read<List<Record>>`). Read starts from `T()`: the fields' starting values.
- **Field attributes.** `@json("key")` (the key in the text; `f.HasText(@json)` and `f.TextArgument(@json, f.name)`,
  new okay.meta questions, give it while compiling, and such a key is written through `AppendQuoted`, so any text is
  safe), `@json(skip)`, `@json(required)`; on a type `@json(strict)`; on an enum `@json(names)`. The module declares
  `attribute json(skip, required, names, strict)`: **an attribute may list the words it takes** (new: ModuleAst
  `AttributeDecl.words`), and any other word is OS2141 at the word, so a misspelt `@json(skp)` is a mistake, not a field
  quietly written.
- **`okay.binary`** (`okayscript/okay/binary.okay`), the same shape: `binary.Fields` (`WriteBinary`, `ReadBinary`),
  `binary.Write(v) -> string` (the bytes, so okay.fs writes them as they are), `binary.AppendTo`, `binary.Read<T>(bytes)
  throws binary.ReadError` (`Invalid(offset, reason)`), `binary.Describe`, `@binary(skip)`. **The form** (ours):
  `4F 4B 42 01` ("OKB" and the form's version 1; another version is refused), then the value with no names: bool one byte
  0 or 1; whole numbers their own size, little-endian, two's complement; float and double their IEEE 754 bits (4 or 8
  bytes); char 4 bytes (a Unicode scalar value: at most U+10FFFF, no surrogate); string 8 bytes of length and the UTF-8
  bytes; `List<T>` 8 bytes of count and the items; `Map<string, T>` 8 bytes of count and each key and value (keys once);
  `T?` one byte 0 or 1, then the value; plain enums 8 bytes, the case's number; a struct its fields in declaration
  order. Every length and count is checked against the bytes left before anything is made from it (a count can never
  ask for more items than there are bytes), UTF-8 is checked (okay.core's Utf8Decode), nesting stops at 512, all bytes
  must be used. A save file that must change shape keeps its own `long version` field.
- **The language, extended in place (rule 19d).**
  - `when` on a type parameter (round E2's choice by type) asks more: `T == List` (a generic type's name alone: any of
    its instances; `T == Optional`, `T == Map`), `T == enum` (a plain enum), and `T : I` (T meets the interface or the
    built-in constraint I: `T : math.Integer`, `T : math.Floating`, `T : Ordered`, `T : json.Fields`). As before, only
    the block that holds is checked and compiled for each type. An earlier draft of this round added `meta.IsA`,
    `meta.IsWhole` and an `if` that dropped branches; they were a second way to do what `when T == ...` does and were
    taken out before the round was merged.
  - `meta.Refuse("why")`: OS2140 where the block holding it is kept. Reached from a copy okay.meta made for a field
    (directly, or through the generic functions that copy calls: each instance remembers the field it was first made
    for, FuncInfo `originText`), the mistake is shown at the field: `JSON has no form for this type ... (in the copy
    for the field `onClick` (() => int) of Button)`.
  - `meta.Count<T>()` (and any okay.meta constant) may size an array.
  - `ref f.Get(this)` keeps its `ref` when the copy is made (it was dropped, so a field could not be passed to be changed).
  - `@zeroable` (the compiler's, before a struct with a constructor): zero bytes are a value of it. `string` has it (its
    zero is the empty text; `string()` is the empty text too, the constructor's argument defaults to ""), so a struct with
    `string` fields can start as zeros: `Cookie()`, `T()` in Read, `E()` for each item of a list.
- **A panic fixed in c2's reader.** `ParseJson("tr€")` panicked (`string slice not on a character boundary`): the reader
  compared `src[at..at+4]` with `true`, and the slice ended inside the `€`. The same for `null`, `false`, and a number
  followed by a byte that continues a character. The reader no longer slices the text where it does not know a boundary:
  words are compared byte by byte (`WordAt`), a continuation byte after a number is "not valid UTF-8", and the path of a
  mistake copies the key byte by byte. Found by reading the code while splitting it; the fuzz test below would have found
  it; run/json_rfc keeps the cases.
- **Security (rule 2b).** No input makes a reader panic, read outside its input, or make something larger than the input
  allows. `tests/run/json_fuzz.okay` (in the test run, 1,500 rounds: 4,953 JSON reads three ways and 1,651 binary reads;
  inputs damaged by one to four mutations from our own xorshift numbers: bytes changed, put in, cut, repeated, swapped;
  pieces that break readers put in; random bytes) is a debug build, so every index is checked. A value that is read is
  written and read again and must be equal. `tests/fuzz/run_reader_fuzz.sh` runs it at 200,000 rounds for three seeds,
  debug and `--release` (2,000,000 reads).
- **Speed.** New `compare/json_typed_bench` (json_bench's document, 4,000 records, read 30 times into
  `List<Record>` and written back; the C++ side reads with the engine's `okay/Core/Json.hpp` into a tree, fills the same
  structs by hand and writes them by hand, as `CookieStore` does): 0.127 s against 0.090 s (1.40x C++), against 0.187 s
  for the dynamic path (json_bench, same document and output); reading alone is 59 M instructions per round in the
  AArch64 simulator against 92 M for ParseJson. Most of the writing is `AppendF64` (shortest digits), shared by both
  paths. Added to the benchmark baseline. Every other benchmark count the same as the round's base commit, json_bench
  -0.35% (the baseline file's lexer_bench and scene_bench were already 7.40% and 0.47% lower at the base commit and were
  brought down to it).
- **Counts** (scratchpad `sloc.py`, code lines / tokens): the plan's Cookie save and load (`p/cookies_today.okay` lines
  26-120, the helpers, ToJson and FromJson over dynamic) 92 / 477; with okay.json (`p/cookies_e4.okay`, compiled and run,
  the same output) 30 / 185; the C++ (`CookieStore::ToJson`/`FromJson`) 54 / 554. The plan's 18 needs E6's queries
  (`Keep`, `First`) and E1's `catch return`, which the port does not use yet. The library: `okay/json.okay` 1,145 lines
  (the reader moved from `okay/dynamic.okay`, 1,166 to 901), `okay/binary.okay` 347.
- Not done: the script VM; JSON with spaces and new lines (pretty output); a compile-time check that two fields' JSON
  keys differ (a second field with the same key is never read); binary versions beyond the form's own (a type's own
  `version` field is the way).
- **Written from** RFC 8259 and Unicode 15 table 3-7 (UTF-8), the design note's earlier sections; our own code and
  names. Possible IP conflicts: none found.

## 69. Expressiveness round E5: text (2026-12-05)

The fifth round of the expressiveness plan (items X7, X8 and X28): interpolated strings with our own format marks,
okay.text's text tools, okay.hash, the view rule (the borrow check of string views), and then a `string` read as a
`string_view`. Native compiler (`okayscript/native/src/`) and the library (`okayscript/okay/`); the script VM keeps its
own `$"..."` with `format` (it now splits holes with the same splitter). Owner defaults 9 and 10 of the plan taken. Our
own design from general ideas (building text piece by piece, borrow checking by flow analysis, ownership of text as in
design note 22); no other language's format grammar, names or code. Error codes OS2150 to OS2158.

- **Interpolation (X7).** `$"text {hole} text {hole:marks}"` and `$"""..."""`. The lexer (`okayscript/src/Lexer.cpp`)
  already read the token; the inner text is split by **one splitter** (`SplitInterpolation`, Lexer.hpp), now shared by
  the script parser (`Parser.cpp` BuildInterp) and the module parser (`ModuleParser.cpp` Interpolation), which reads the
  text again from the source so escapes are its own (`\u{..}`, `\0`, `\r`), lexes and parses each hole at its line and
  column, and reads the marks (`ReadFormatMarks`, our own set in a fixed order: `x`/`X`, `+`, `0`, a width, `.N`; owner
  default 10). The checker (`InterpAppends`) turns the pieces into calls, checking each as it is made so a hole sees
  what the pieces before it did (moves, changes): a literal piece is `Append`, a one-byte piece `PushByte`, a hole
  `AppendText` of its type (round E3's: `AppendI64`/`AppendU64`/`AppendF64`/`AppendF32`/`Append`/`Push`, the words
  true and false, enums, arrays, structs that list Text), a `string` hole `Append(s.AsStr())`; marks call okay.text's
  `AppendHex`, `AppendFixed`, `AppendLongMarked`, `AppendUnsignedMarked`, `AppendDoubleMarked`, `PadStart`. `s.Append($"..")`
  as a statement on a string in a variable or field becomes those calls on `s` (no string in between); elsewhere the
  value is a hidden string variable (zero bytes, the empty text) that the calls fill (ExprKind::Interp, lowered as a
  new value, so `string t = $".."` is that variable). **Zero cost:** `tests/same_code/interp_append` (string_bench's
  line, a value form with bool, char and string holes, a string hole into a `ref` parameter) compiles to the same
  `--release --ir` as the appends written by hand on linux-x64, linux-arm64 and windows-x64 (string literals renumbered
  in order of use; the normalizer of run_tests.sh learned that). `string()` itself got cheaper on the way: the
  constructor appends only a non-empty text, so `string()` is three zero stores.
- **`.N`** is rounded from the double's exact binary value with ties to the even digit (C's `printf("%.Nf")`, checked
  against g++'s snprintf for the test's values): a 64-bit path when `f * 10^N` and the shift fit, else our big-integer
  helpers (okay.core's `Big*`, with `BigShr`, `BigBit`, `BigAnyBelow`, `BigAddSmall`, `BigDivSmall` added).
- **okay.text (X8).** `Find`, `FindLast`, `Contains`, `StartsWith`, `EndsWith`, `CountOf`, `Trim`, `TrimStart`,
  `TrimEnd`, `Split` and `Lines` (views: `Pieces`, a struct with `Next(ref this) -> string_view?`; **`foreach` walks any
  struct with such a `Next`**, as `{ var $walk = x; while ($walk.Next() is Has(item)) body }`), `Replace`, `Repeat`,
  `ToUpper`, `ToLower` (ASCII; no Unicode tables, rule 19a), `ParseLong`, `ParseDouble`, `ParseHex` (`throws
  text.ParseError { NotANumber, OutOfRange }`), and `List<T>.Join(sep)` in okay.collections. **A public okay.text
  function whose first parameter is a `string_view` is also a method of `string_view` and `string`** (the checker's
  `TextMethod`), so the tools are written once. `find`, `startsWith`, `endsWith` became `Find`, `StartsWith`,
  `EndsWith` (the library's capitals; the old names are OS2153). `foreach` over a `string` walks its characters.
- **okay.hash.** HashU64, HashStr, HashF64 and HashF32 moved from okay.collections (the compiler's `Hash(x)` looks there);
  one 64-bit FNV-1a (`Fnv1a`, `Fnv1aBytes`, from the published offset basis and prime; tested with the published values
  of "", "a" and "foobar") and `Mix` (the SplitMix64 finalizer). The four FNV-1a copies (engine.core.rng's,
  json_bench's, json_typed_bench's, string_bench's) and rng's private Mix are gone (rule 19c).
- **The view rule (owner default 9; security, rule 2b).** Before E5 a `string_view` taken from a `string` was not
  checked (section 22.6). Now each local variable whose type can hold a view (a view, a struct, enum, array, List or
  `T?` holding one, a function value, an interface value) keeps the roots it may look into (`VarInfo::viewRoots`: local
  strings and parameters; `kRootTemp` a new string of the statement; `kRootShared` a string inside a class object;
  `kRootCaller` what a parameter's views look into). Roots come from `ViewRoots`/`PlaceRoots`: `s.AsStr()`, a slice of
  a view, a field of a view-holder, and **any call returning a view-holder looks into every string and view it was
  lent** (conservative: no lifetimes to write). Rules: (1) changing, moving or lending a root with `ref`, or calling a
  borrowing lambda that captured it, makes the variables that look into it unusable until set again (the move flow:
  `StaleViews` from `ChangedRoot`; OS2155); a view read in a loop whose root changes in the loop is OS2155
  (`ViewLoopEnd`, the reads of each loop collected), and so is changing a string while a `foreach` walks a view of it
  (a hidden `$each` view) or its `Split` pieces (`$walk`); (2) a view is kept only where its roots live at least as
  long (`KeepView`: not a shallower scope, not the caller's places for a local root, not a `ref` string parameter's view
  in another parameter, not a class object or module variable, never a new string or a class object's string; OS2156);
  (3) a function returns only views of what its caller gave (OS2157); (4) a call given a view and lent its string to
  change (`ref`, or a borrowing lambda that captured it) is OS2155, a `ref` place in a call keeps the views the call is
  given, and a function value that looks into a local string cannot be given away with `own` (OS2158). Unsafe code's
  pointer writes are its own (a List's items are stored through a pointer; the caller's view of the List carries the
  roots). The rule found one real ordering hazard in the library (json.Reader.Key took a view of `scratch` before
  `Colon()`, which changes the reader: fixed by taking it after) and needed two test programs' class fields to become
  `string` (a class object cannot keep its caller's view). `tests/bad/view_*` (22 programs) cover every refusal;
  `tests/run/view_rule_ok` what it must allow.
- **X28: `string` read as `string_view`** (after the rule, as the plan required): where a `string_view` is wanted, a
  `string` is its view (`Require` inserts `.AsStr()`), under the rule; `print(s)` of a string prints its bytes with no
  second string. `hash.Fnv1a(line)` instead of `hash.Fnv1a(line.AsStr())`.
- **Migration (one tool, rule 19d).** `scripts/okayscript_migrate_types.py --text-tools` (step 7, self-tested): the
  renames, and runs of two or more `Append`/`AppendU64`/`AppendI64`/`Push`/`PushByte` lines on one string become one
  `Append($"..")` (only runs with a call a List does not have; AppendF64 left alone, a float widened to double prints
  differently as a hole). Run over every `.okay` file: 41 runs, 140 lines to 41 (99 fewer). The plan's "~588 Append
  lines" counted every append; most stand alone (one append between other statements) and stay.
- **Speed (rule 2b).** The benchmark check (executed AArch64 instructions at the check's sizes): string_bench -2.32%
  (string_bench's line now written with interpolation; `string.Reserve` keeps only its test inline and calls `Grow`
  for the rare path, which also undid a +2.9% the round's other changes had caused through the inliner),
  json_bench -2.93%, json_typed_bench -0.56%, every other count the same; text_bench added. `okay.core.StrFind` looks
  for the first byte eight bytes at a time (the zero-byte test on a 64-bit word: `(x - 0x01..01) & ~x & 0x80..80`) and
  compares the rest only where it is found. Wall clock (best of 5, CPU seconds, `run_compare.sh`): string_bench 0.021 s
  against 0.025 s for the C++ (0.85x); the new **text_bench** (a 20,000-record text: Lines, Split, Trim, `List.Join`,
  `Replace`, FNV-1a of the results, 20 rounds; the C++ twin uses `std::string_view::find`, which is glibc's memchr)
  0.094 s against 0.057 s (1.65x, within the 2x target).
- **Counts** (scratchpad `sloc.py`, code lines / tokens, before E5 and after): string_bench 37 / 189 to 23 / 106 (the
  plan's sketch: 21); engine.core.rng 174 / 1183 to 138 / 964 (FNV-1a and Mix from okay.hash, GetState one
  interpolation; the plan's sketch 110 also rewrites SetState with Split and ParseHex, which takes a pointer and a length
  from C, so it stays); json_bench 53 to 43, json_typed_bench 57 to 47. The migration step joined 41 runs of appends,
  140 lines to 41, across the library, the self-hosted lexer and the tests.
- **Not done:** the script VM (its `$"..."` keeps `format`); the view rule for array slices (`T[]` of a local array can
  still outlive it); a lifetime per parameter (a call that returns a view is taken to look into everything it was
  given, and a class object never keeps a view: both refuse some safe programs, which keep a `string` copy instead);
  Unicode letter case and spaces (ASCII only: no Unicode tables, rule 19a); `print` of an interpolation writes one
  string (no allocation-free path); `ParseI64`/`ParseF64` (bool and `ref out`) stay beside the throwing ParseLong and
  ParseDouble, which use them.
- **Written from** the design note's earlier sections (22 for strings and views, 3.1 and 64 for the move and exclusive
  change checks this rule extends), IEEE 754 and the C standard's description of `%.*f` (correct rounding of the exact
  binary value), the published FNV-1a parameters and test values, the SplitMix64 paper, and the textbook zero-byte
  test; our own code and names. The format marks are our own short set in our own order (owner default 10), not a copy
  of another language's format grammar. Possible IP conflicts: none found.

## 70. Expressiveness round E6: queries (2026-12-05)

The sixth round of the expressiveness plan (items X10, X11, X12, X9, X21, X18 and X22) with the two syntax-plan points
it needed (5: `foreach` over a List and a Map; 6: `for i in a..b`). Native compiler (`okayscript/native/src/`),
OkayCodegen's x64 back end and optimizer (`tools/okaycodegen/`), and the library (`okayscript/okay/`). Owner defaults 4
(our own names for the query steps) and 12 (unnamed tuples, no `.0`) of the plan taken. Our own design from general
ideas (generic instantiation per argument type, loop fusion, borrowing by flow analysis, division by multiplication
from Granlund and Montgomery's paper); no other language's collection API, names or code. Error codes OS2160 to OS2165.

- **X12 first: a copy per lambda (rule 2b).** A lambda written as an argument (or a function named there) where a
  generic function, a method of a generic struct's instance or any function of the program takes a function value
  (`(T) => bool f`) gets **its own type** (`Type::lambdaFn`: laid out as the function type it fits, `plainFn`), and the
  call goes to a copy of the callee made for it (`Specialize`: one per function and list of lambda arguments, from an
  unchecked copy of the declaration, `FuncInfo::pristine`, kept when a signature has a function parameter). In the copy
  a call of that parameter is a direct call of the lambda (`Lower.cpp` kCallValue), which OkayCodegen's inliner takes
  in: `Count(xs, (x) => x > 2)` compiles to `cgt` in the loop where the plain copy has `call *v12`. A function value
  held in a variable is still called through it. A type parameter can be a function: `function Twice<T, F: (T) => T>(T
  x, F f)` (the constraint gives a lambda its parameter types; F is the lambda's own type; `List.SortBy` is now
  `SortBy<F: (T, T) => bool>(ref this, F before)`, so a sort calls its comparator directly). Lambdas whose parameter
  types are left out are worked out from the generic's parameter after the other arguments (`TypeArgsOf`'s last pass),
  and their result decides the rest (`p.Map2((x) => x * 1.5)` makes U a double). A copy's symbol ends in `$n`, which a
  panic's trace leaves out. Benchmark: dispatch_bench (a lambda and a named function given to `Fold`, 15,000,000 calls
  each) went from 121,315,458 to 77,065,457 executed AArch64 instructions (-36.5%); every other count of the benchmark
  check stayed the same.
- **X10: a method's own type parameters.** `function Map2<U>(this, (A) => U f) -> Pair<U>` in a struct (or a generic
  struct: each instance's method is a template of its own, instantiated per list of arguments with the struct's T and
  Self bound beside U). An interface method cannot have them (OS2160: a call through an interface value would not know
  which copy to run).
- **X11.** `extend List<T> { .. }` from any module gives every instance of the generic type the methods (instances made
  before the extend and after it; checked in the extending module, only when called, as an instance's own methods are);
  `extend List<long>` is OS2160 (an extend names type parameters). `interface C : A, B`: C has A's methods, then B's
  (a method both bases share is one), a struct listing C implements A and B, and a constraint `T: C` gives all three; a
  C value is passed on as its first base only (its method table starts with A's), so `B b = c` is OS2160.
- **Point 5: `foreach` over a List and a Map.** `foreach (x in list)` and `foreach (i, x in list)` walk the items in
  place (the List's pointer and count, read once; no per-item bounds check, so it is cheaper than the index loop it
  replaces); `foreach (key, value in map)` walks the filled slots (a Map gives two names, OS2163). The collection is
  frozen in the loop as a `dynamic` is (OS2006 on Push or Set). `foreach (ref x in xs)` (X21) changes items in place
  (Lists, arrays, slices; `foreach (k, ref v in map)` the values).
- **Point 6: ranges.** `for i in a..b body` (and `foreach (i in a..b)`) is `{ T $end = b  for (T i = a; i < $end; i++)
  body }`: b worked out once, i read only in the body, T the type of the ends (int for two literals that fit). The test
  comes before the step, so i never passes b (no overflow at the type's top). `..=` is for `match` patterns. A range is
  not a value of its own (OS2161) but can start a query: `(0..n).Convert((i) => i * i).Total()`.
- **X9: queries, compiled into one loop.** On a List, an array, a slice, a Map (key and value), text (characters), a
  range, `Iterate(start, step)` and any struct with `Next() -> T?` (round E5's walk shape, so `text.Split(",")` too):
  views `Keep`, `Convert`, `Indexed`, `First`, `After`, `Reversed` (first, on a List, array or slice), `Paired`; results
  `Total`, `Combine`, `CountOf`, `Any`, `All`, `FindFirst`, `IndexOf`, `Smallest`, `Largest`, `SmallestBy`,
  `LargestBy`, `ToList`, `Sorted`, `SortedBy`, `Unique`, `Grouped`, `Joined`. **Design choice, and how it differs from
  the plan:** the plan sketched views as library structs with `Next()` that the optimizer would reduce to the loop. A
  first measurement showed it does not yet (an inlined `Next()` leaves the `T?` in a stack slot, stored and loaded per
  item, and a lambda kept in a struct needs a lifetime for what it borrows). So the checker compiles a query where it is
  written (`QueryValue`, `QueryLoop`): the source's own loop (foreach, range, a backwards index loop, Iterate's loop),
  each lambda's expression in place with its parameters renamed to the item's variables (`QApply`; a lambda in a query
  is one expression, OS2164), and the result in a hidden variable that starts as zeros (an empty List or Map, None,
  0). The steps' types are worked out on a copy of each lambda (`QResultType`), which is never compiled. Nothing is
  allocated until a step that makes a List, a Map or a string. **Zero cost, checked:** `tests/same_code/queries.okay`
  (Keep+Total over a List, CountOf over a slice of structs, Convert+Total over a range, Any with a break, Keep+ToList,
  Indexed over a slice, a foreach over Keep+Convert, Total over a Map) compiles to the same `--release --ir` as the loops
  written by hand (`queries.ref.okay`) on every target. A view is walked where it is written: keeping one in a
  variable (`var big = xs.Keep(..)`) is OS2165, as is `Iterate` with nothing that ends it.
- **X21: `ref` locals.** `ref var x = place` / `ref T x = place` names a place (a variable, a field or item of one, a
  slice's item, or a call with a `ref` result: `items.At(i)`, `items[i]`, `map.At(k)`); like a `match` name it points
  into its variable, so changing, moving or lending that variable ends it (OS2059). It can change the place when the
  place can be changed (At, or `[ ]` on a List the function may change, which becomes At); else it is read only. A new
  value or a class object's field is OS2161.
- **X18: tuples (owner default 12).** `(A, B)` up to four items is okay.core's `Tuple2<A, B>` .. `Tuple4` (named `(A,
  B)` in messages), made by `(a, b)`, given back by a function (`-> (long, long)`), taken apart by `var (q, r) = ..`
  (`_` skips an item; an item that owns something is a `ref` into the hidden tuple, which keeps it). `==`, Hash, order
  and Copy come from the items (Equality, Hashing, Ordered, Copying listed, made only where used), print writes `(a,
  b)`; a tuple can be a Map key. Items have no names (OS2162); a struct is for that.
- **X22: slices as struct fields and results (the plan's E8 item, done here because List views need it).** A function
  may return a slice of what its caller gave it, a struct (not a class: OS2161) may hold a slice, and
  `List.Items()` is a List's items as a slice. **Adapted to what exists now:** round E5's view rule already followed
  string views through structs, calls and returns; a slice is now a view too (`SeesText`), a slice of an array looks into
  the array, and a call returning a slice looks into the Lists and arrays it was lent (`OwnsItems`). An array's items
  never move, so changing an array does not end the views of it (`BytesMove`); changing a List does (OS2155). A slice of
  an array literal lives in the function's frame (`kRootFrame`: kept anywhere in the function, never returned). In
  unsafe code `p[a..b]` makes a slice from a pointer (no check). This closes design note 69's "array slices can outlive
  their array".
- **Speed (rule 2b).** OkayCodegen: a signed division or remainder by a constant (3 to 2^31 - 1, not a power of two)
  on x64 is a multiply by a magic number (Granlund and Montgomery, PLDI 1994, section 5: the smallest p from 64 up with
  2^p > nc (d - 2^p mod d), m = (2^p + d - 2^p mod d) / d, then the high half, a shift and the sign's correction; checked
  against plain division for every d below 5,000 and 13 million n), by a power of two a shift with the rounding
  correction; and a division by a constant other than 0 and -1 cannot fault, so `opt::pureOp` lets it move out of loops
  (licm) and merge (cse). arm64 keeps `sdiv` (one instruction; the benchmark check counts instructions). The benchmark
  check after the round: dispatch_bench -36.5%, lexer_bench -0.10%, scene_bench -0.07%, json_bench -0.06%,
  json_typed_bench -0.01%, the others +0.00% (baseline.txt rewritten with these counts and query_bench added); **query_bench** added (filters,
  converts, totals, Any, a generic function given a lambda, Grouped, over 10,000,000 numbers). Wall clock (CPU seconds,
  best of 7, this machine): query_bench (queries) and the same program with the loops written by hand within 1-5% of
  each other, run to run (noise; their IR is the same), and 1.2x to 1.3x the C++ twin; `run_compare.sh` over all 18
  benchmarks: geometric mean 1.07, every one within 2x (query_bench 1.32, dispatch_bench 0.91 where it was 1.22). **Measured and left:** with random numbers
  every filter's branch is a coin toss; g++ turns `if (x > limit) t += x` into a conditional move and OkayCodegen does
  not (no if-conversion yet), so a branchy loop, written by hand or as a query, is about 3x the C++ on random data. The
  benchmark uses a sawtooth (`i * 7919 mod 1,000,000`) so it measures the queries; if-conversion is listed below.
- **Migration (one tool, rule 19d).** `scripts/okayscript_migrate_types.py --loops` (step 8, self-tested): an index
  loop over a List, array or slice declared in the file whose body uses the index only as `xs[i]` (read, no method
  called on it) becomes `foreach (x in xs)`, and `for (int i = 0; i < N; i++)` with a constant N and an index the body
  does not change becomes `for i in 0..N`, as does `for (T i = 0; i < n; i++)` when n is a local or parameter of type T
  the body does not change (or the length of an array, a slice, or a List the body does not resize). Run over the
  library, the engine's OkayScript systems, the self-hosted lexer and the run and interop tests (350 files; the
  benchmarks, `bad/`, `panic/`, `same_code/` and `zero_cost/` left as they are): 313 index loops of those shapes, 13
  became foreach and 192 ranges, in 83 files; 241 C-style loops are left (their index is changed in the body, the bound
  is a field or an expression, or the item is changed through a method). The migration found two gaps, fixed: the lexer took a
  name's first letter after `0..` as a number suffix (`0..dims`, `0..l`), and the compile-time interpreter (note 67)
  walks a List and a slice with `foreach` now, not only an array. thread_sum (ranges and
  a foreach over `r.Items()[1..]`) and map_bench (ranges) were rewritten by hand: tokens 271 to 255 and 254 to 219,
  checksums the same.
- **Not done:** keeping a view in a variable or passing it to a function (the library structs and the optimizer work
  above); a block lambda in a query; `.0` on tuples (owner default 12: not planned); if-conversion (conditional moves)
  in OkayCodegen; signed magic division on arm64; `extend List<long>` for one instance; a slice in a class object.
- **Written from** the design note's earlier sections (2.2 generics, 22 collections, 29 lambdas, 66 constraints, 69
  the view rule), Granlund and Montgomery's paper for the division, and textbook loop fusion; our own code and names.
  The query step names are our own list (owner default 4), not another language's collection API. Possible IP
  conflicts: none found.

## 71. Expressiveness round E7: structured threads (2026-12-05)

The seventh round of the expressiveness plan (item X20) on top of round E6's lambda copies (X12). Native compiler
(`okayscript/native/src/`) and the library (`okayscript/okay/thread.okay`). Owner default 11 of the plan taken: the
structured calls run on OS threads now; `async` tasks are to reuse the `Scope` shape later. Our own design from general
ideas (fork-join, a scope that joins what it started, borrowing checked by flow), extending section 30's threads and
race check in place (rule 19d: one thread system; `ParallelFor` and its job struct are gone, `thread.Each` replaces
them). Error codes OS2170 to OS2175.

- **The calls.** `thread.Gather(count, (i) => value) -> List<R>` (results in order of i), `thread.Each(count, parts,
  (first, end) => ..)` (ranges of nearly equal length, at least 1 part, no more than count), `thread.Scope((s) => {
  s.Start(() => ..) .. })` (every task started has ended when Scope returns), and `spawn () => body`. All four are
  library code: generic functions whose lambda parameter is a type parameter `F: (unsigned long) => R`, so each lambda
  gets its own copy of the call (E6), and the thread runs a small trampoline (`RunIndex`, `RunRange`, `RunNothing`)
  spawned with the lambda value as an argument; in the trampoline the call of the lambda is a direct call. The calling
  thread runs the last task itself (n tasks start n - 1 threads).
- **Spawning a lambda value.** `spawn` refused function values (they may borrow the frame that made them). It now
  takes one only in okay.thread's `unsafe` code (Check.cpp `Spawn`): the checker has checked the lambda where the program
  wrote it, and okay.thread joins the thread before that frame ends. A function type is not Transferable anywhere else
  (`ThreadSafe` gave a wrong answer for it before: it fell through to the struct case).
- **The race check, extended (ThreadLambda, CaptureAt).** The lambda given to Gather, Each, Start (and the Scope's own
  lambda, which runs beside its tasks) is marked where it is checked (`taskArg_`, `LambdaFrame::task`); every name it
  captures is **read only** (`VarInfo::threadShared`; nested lambdas inherit it; assignment, `ref` arguments, `ref this`
  methods such as `Push`, `foreach (ref ..)` and moves are refused, OS2171) and must be **Shareable** (OS2172; a
  `string_view` or slice is allowed there because what it looks into belongs to a caller that waits). A lambda given to
  Start may not capture a variable of the Scope's lambda (or of a lambda inside it), `s` included (OS2173): that frame
  ends before the Scope joins. Only a lambda written at the call or a function's name is taken (OS2170): a function
  value in a variable may capture what nothing checked, and an `own` lambda's copies would be shared and cleaned up by
  one thread. A Gather result must be Transferable (OS2175). The lambda (or named function) is a root of section 30's
  walk for module variables (OS2084), so everything it can reach is searched. `Tasks` is neither Transferable nor
  Shareable, has a destructor (so it cannot be copied out of the parameter it is lent as), and its only constructor is
  in okay.thread.
- **A Scope task's captures outlive the Scope's lambda.** A borrowing lambda's captures block (the addresses of what it
  uses) is in the frame of the function that wrote it, here the Scope's lambda, which returns before the Scope joins.
  The thread stress test found it (a task's count missing in one run of three on x86-64). `Tasks.Start` now copies the
  block (`LambdaEnvSize<F>()`, a compile-time constant only okay.thread may ask for) into a block of its own that the
  Scope frees after the join; the addresses in it point outside the Scope's lambda (OS2173), so they stay valid.
- **Errors (owner's requirement: errors from threads go to the scope).** A lambda given to these calls may throw: its
  error type is taken from its first `throw` or `try` (`FuncInfo::inferError`). The call then becomes the library's
  `..Throwing` twin (`GatherThrowing<R, E, F>` and so on: a generic error type `throws E` is now allowed, checked per
  instance; `Unify` binds E from a function type's `throws`). Each task's error waits in a slot of its own (an `E?`,
  zeroed, written only by its task); after every thread has ended, the first error in task order is thrown and the
  others cleaned up. For a Scope, a task that can fail passes its error type to the Scope's lambda as a `try` would
  (only directly in that lambda, outside `try` blocks, one error type: OS2174), and the Scope's own error comes first.
  Messages and traces show the name the program wrote (`Gather`), and calling a twin by name is refused (OS2170).
- **Panics** in a task end the process with exit code 70 and the task's thread number and trace, as section 30 does
  for any thread (`panic/thread_gather_panic`).
- **Fixes found on the way.** A literal for a parameter of a named type of a generic function (`Gather(5, ..)`'s
  `unsigned long count`) was checked as an `int` before the parameter's type was known (the old ParallelFor calls wrote
  `1000000 as unsigned long`). A capture first made by a lambda inside a loop of another lambda read as "used before it
  is set" after the loop (`IsSet`). The instance a generic is checked as, and functions of types that mention a type
  parameter deeper down (`List<Handle<R>>`), are no longer compiled (`CheckOnly`; before, one failed to link).
- **Tests.** run: `thread_gather`, `thread_scope_borrow`, `thread_errors`, `thread_spawn_lambda`,
  `thread_race_allowed` (the cases the check must let through), `thread_scope_stress`, and `thread_parallel_sum` and
  `thread_parallel_histogram` moved from ParallelFor to Each; panic: `thread_gather_panic`; bad (one per refusal, 26):
  `thread_gather_write_capture`, `thread_gather_push_capture`, `thread_each_ref_capture`, `thread_nested_lambda_write`,
  `thread_scope_write_capture`, `thread_scope_body_write`, `thread_scope_foreach_ref`, `thread_scope_local`,
  `thread_scope_tasks_capture`, `thread_scope_inner_local`, `thread_scope_keep_tasks`, `thread_gather_function_value`,
  `thread_gather_own_lambda`, `thread_gather_class_capture`, `thread_gather_pointer_capture`,
  `thread_gather_view_result`, `thread_gather_global_race`, `thread_each_global_named`, `thread_scope_global_direct`,
  `thread_start_error_in_try`, `thread_start_error_mismatch`, `thread_gather_error_ignored`,
  `thread_spawn_lambda_class`, `thread_spawn_lambda_global`, `thread_spawn_lambda_pointer`, `thread_throwing_direct`.
  Results (`build.sh --test`, this machine): run 286/286, bad 512/512 on each of linux-x64, linux-arm64 (simulator) and
  windows-x64 (stand-ins); panic 69/70, 67/68, 67/68 in that run, the one failure being `thread_gather_panic`'s expected
  trace naming an old library line, fixed and checked on the three targets; interop, selfhost, fs and command tests
  pass. The thread stress test (every `run/thread_*.okay`, now 22 programs) run 100 times each per target: 6,600 runs,
  0 failures (the run before the captures fix failed on `thread_scope_stress`).
- **Speed (rule 2b).** The benchmark check: every count +0.00% except thread_sum, rewritten with Gather and
  queries, 292,172,121 to 248,361,760 executed AArch64 instructions (-15.0%: a struct result with an array instead of a
  List whose items were bounds-checked); `thread_scope_bench` added (3,000 rounds of a Gather of 4 tasks and a Scope of
  2 tasks plus its own work; the C++ twin uses std::thread the same way). Wall clock (CPU seconds, best of 7, 4 cores
  shared with other work): thread_sum 0.150 s against 0.199 s before the rewrite and 0.160 s for the C++ (0.90x to 1.05x
  over runs); thread_scope_bench 1.08 to 1.12 s against 0.80 to 0.89 s (1.2x to 1.4x: each task is a new thread with
  an mmap'd stack, where glibc keeps stacks for reuse); `run_compare.sh` over all 19 benchmarks, geometric mean 1.04.
  Lines (scratchpad sloc.py: code lines / tokens): thread_sum 44 / 255 to 30 / 182 (the C++ 34 / 277; the plan's 28 /
  166); thread_parallel_histogram 37 / 187 to 33 / 158; thread_parallel_sum 20 / 132 to 22 / 109.
- **Not done:** a task that changes its own part of a borrowed List or slice (each task its range; today results go
  through Gather, an Atomic or a Mutex); a pool of reusable threads (each task is a new OS thread; the new benchmark's
  extra system time is the stack's mmap and munmap); `async` tasks on the Scope shape; `spawn` of a method or of a
  function value in a variable. Unverified: real Windows and real ARM64 machines (the stand-ins and the simulator only).
- **Written from** the design note's sections 29 (lambdas), 30 (threads and the race check), 35 and 50 (typed errors)
  and 70 (lambda copies); fork-join and scoped threads as general ideas; our own code, names and messages. The C++
  twins use std::thread only as the comparison (tests not built for Windows, rule 21a). Possible IP conflicts: none
  found.

## 72. Expressiveness round E8: interop and safety (2026-12-05)

The eighth and last round of the expressiveness plan: X27 (`export "C"` lists), the rest of X22 (safe forms that
replace the common `unsafe` pointer patterns of the interop ports and the library; slices as fields and results came in
round E6, section 70) and X25 (`defer`). Native compiler (`okayscript/native/src/`), the library (`okayscript/okay/`)
and the engine ports (`okayscript/engine/`). Owner default 15 of the plan taken: the name prefix is written once. Our
own design from general ideas (generated wrapper functions, scope-exit actions run by the existing cleanup list); no
other language's syntax for these or code. Error codes OS2180 to OS2186 (OS2182 not used).

- **X27: `export "C" "okay_vec3_" { add = Vec3.Plus, dot = Dot }`.** The parser keeps the list (`ModuleFile::
  exportLists`, `ExportList`/`ExportListEntry`; `Vec3.Plus` is one token, split at the dot). The checker makes one
  `export "C"` function per entry (`Checker::ExportLists`, `ExportEntryFunc`) after every signature and interface
  default body is known, so `Vec3.Plus` from math.Fieldwise is found: a `FuncDecl` owned by its `FuncInfo`
  (`ownDecl`), its types named with `TypeRefOf` (the `$typeN` names the query code already uses), its C symbol checked
  by the one helper the hand-written ones use (`CSymbol`, split out of `Declare`: OS2040 where C functions cannot be,
  OS2042 for a name used twice). Then it is checked and lowered as if written by hand, so every type rule (OS2041) is
  the existing one, shown at the entry. Its parameters: a method's `this` by value (`ptr<T>` for `ref this`), each
  parameter by value, `ptr<T>` for `ref`, `ptr<T>` and `unsigned long` for a slice; its body, in `unsafe`: a null
  pointer (`ref`) or a null pointer with a count above 0 (slice) is a panic that names the function and the parameter,
  then the call with `p[0]` (lent with `ref`) and `p[0..n]`. Refused: a target that is not a function or a struct's
  method of the module (OS2180; another module's function: write one here that calls it), a bad prefix or an empty list
  (OS2180), a generic target, a constructor or destructor, a C function, a target that throws, a `ref` or slice result
  (OS2181). Default argument values do not apply (C passes every parameter).
- **Zero cost.** `tests/same_code/export_list` (methods by value and through a pointer, a `ref` parameter, a slice)
  compiles to the same `--release --ir` as the wrappers written by hand with the same checks, on all three targets
  (`--emit obj`: same_code cases may now have a `.flags` file; the comparison puts functions in name order first, since
  the list's functions come after the module's own, and numbers panic sites in order of first use as it did strings).
  The added work against the old hand-written wrappers, which did not check, is the null test: one or two compares per
  pointer per call.
- **X22: the safe forms, and the ports moved to them.** Most `unsafe` code in the ports was one of five patterns, each
  with a safe form: a pointer and a count read with `p[i]` (a slice), a pointer to an output (`ref`), an output buffer
  with no length (a slice: C now says how much room there is, and writing past it is a panic, where it wrote over
  memory before), a pointer cast to read a float's bits (`math.Bits`/`math.FromBits`), and the C wrapper that
  dereferences C's pointers (an `export "C"` list). The library gained the slice forms its ports needed, written once
  around the existing code (rule 19d): okay.core's `Utf8DecodeAt` and `Utf8EncodeAt` (the one decoder and encoder, on a
  slice; the encoder writes through a 4-byte local and copies with checked indexes), and `hash.Fnv1aBytes` takes a slice
  (it took a pointer and a count). `tests/same_code/safe_forms` shows a `ref` parameter instead of a pointer to a local,
  `math.Bits`/`FromBits` instead of a pointer cast and a slice from C's pointer walked with `foreach` the same IR as the
  unsafe code on all three targets. A safe function that takes a slice and is also kept as a function of its own (not
  only inlined) receives the slice by its address: two loads more at its entry, its loop the same (checksum's CRC-32
  loop: the same instructions per byte; Adler-32 takes each 5,552-byte run as a slice of the slice, two range checks a
  run).
  - Ports moved (all seven that only the comparison programs link): `engine/math/vec3.okay`, `bounds.okay`,
    `noise.okay`, `engine/core/rng.okay`, `utf8.okay`, `base64.okay`, `checksum.okay`. Lines inside `unsafe` (blocks
    and unsafe functions, counted by a script that follows the braces): 457 to 61; `unsafe` blocks 51 to 7, unsafe
    functions 27 to 0. What stays: the two adapters that give a `string_view`'s bytes to Crc32 and Adler32, bounds'
    timing loop (kept as it was, so the timing measures Raycast and not a new loop around it: a loop over two slices was
    6% slower), and four hot loops (Base64's encoder, lenient and padded decoders, UTF-8's ToUtf32) that check the output's room once and
    then go through `s.Data()` (new: a slice's first item as a pointer, as `string_view.Data()`; taking it is safe):
    with every index checked they were 2.4x slower (encode and lenient decode) and 9-14% slower (padded, ToUtf32) in
    the comparison programs' timing, and a measured path may not get slower (rule 2b). Their whole files 1,285 to
    1,218 code lines (9,744 to 8,269 tokens). Timing of the comparison programs (`OKAY_INTEROP_TIMING=1`, `--release`,
    best of two runs, this shared machine; before is HEAD's port with its harness): base64 encode 0.49 and 0.49 ns a
    byte, lenient 0.60 and 0.60, padded 10.9 and 10.7; utf8 length, is_valid and to_utf32 within 5% (noise of the
    machine); rng NextUInt32 1.34 and 1.32 ns; checksum CRC-32 2.10 and 2.09, Adler-32 the same; bounds raycast 28-29
    ns both; noise unchanged (only its C entry and a `ref` changed; same IR). C signatures that changed (the comparison programs follow them):
    every output buffer gains its room (`okay_base64_encode(p, n, out, room, ..)`, the utf8 converters, rng's
    get_state), and rng's `fork`, `fork_named` and `get_state` take the Rng by value (they only read it). Unchanged: checksum's (the engine links it).
  - Not moved: inflate, deflate, brotli and png_filter (2,273 lines inside `unsafe`): the engine links them with fixed
    C signatures and they are measured paths (PNG, HTTP, WOFF2); png_filter reads 8 bytes at a time through a pointer
    cast, which has no safe form yet (a checked little-endian load of a slice would be one). The language's own interop
    tests (`tests/interop/*.okay`) test the raw forms on purpose and stay.
  - Soundness fixes in the library: okay.core's `Utf8Decode` (reads `left` bytes at a pointer) and the prelude's
    `PanicSite`, `MainError`, `ClassLeakCheck` (compiled code calls them with its own records) were plain functions
    taking pointers, so safe code could call them with any address; they are `unsafe function`s now, as is inflate's
    private `Le32`. The library (`okayscript/okay/**`): lines inside `unsafe` 2,766 to 2,760, `unsafe` blocks 207 to 204,
    unsafe functions 78 to 81 (four that were wrongly safe now say so; `Fnv1aBytes` is no longer one); five pointer
    casts became `math.Bits`/`FromBits`, and the two slice forms add two small blocks. Most of the library's `unsafe`
    is the heap, the collections and the operating system layer, which are pointer code by nature.
- **X25: `defer statement`.** Runs the statement at every way out of the block it is written in, the latest first,
  mixed in that order with the cleanup of the block's own values. Lowering: one more kind of entry in the list of what
  a block owns (`Owned::kind == kDefer`, the statement), so `CleanTo`, which every way out already calls (a block's
  end, `return`, `break`, `continue`, an error leaving through `SendError`), lowers the statement there; a deferred
  statement is lowered once per way out. While compiling (section 57) a block runs its `defer`s when it is left. A
  panic does not run them (no unwinding, section 35). Checked where it is written (`DeferStmt`, called only from
  `BlockStmts`, so only directly in a block, OS2183; also no declaration or `defer` as its statement), and kept sound
  by four rules: it cannot leave its own code (`return`, `throw`, `break`/`continue` to a loop outside it, a `try`
  whose error would leave it: OS2184; `loops` and `tries` are emptied while it is checked); it cannot move a variable
  from outside it, and no variable it uses can move before its block ends (OS2185; the names it uses are recorded as
  they are checked, `DeferUsesVar`, and the move path of `Consume` asks, `DeferMoveCheck`); it cannot use a name that
  points into another variable or a view (a `match` or `is` name, a `ref` local, a `string_view`, slice or struct
  holding one, a lambda that borrows names: OS2186), whose target could change before it runs; a view parameter may be
  used, and then cannot be set again (OS2185). The flow after a `defer` is the flow before it (it runs later). `Tidy`
  no longer merges a block that holds a `defer` into the block around it. `defer` stays a usable name (`AtDefer`: a
  statement only when a name, `{` or `if` follows on the same line).
- **Tests.** run: `defer_basic` (loops with break and continue, return from an inner block, errors, owned values and
  defers in one order, switch, match, a `try` inside a defer, lambdas, the top level), `defer_handles` (a block from
  `mem.Alloc` freed on every way out: LiveBlocks 0), `defer_compile_time`, `hash_fnv` (the slice form); panic:
  `defer_panic` (not run on a panic), `export_list_null`, `export_list_null_slice` (linux-x64: an executable with
  `export "C"`); bad: `defer_*` (13) and `export_list_*` (15); same_code: `export_list`, `safe_forms`; interop:
  `export_list` (C++ calling a list's functions: a method by value and through a pointer, slices read and written,
  `ref` parameters) and the seven moved ports' comparisons, the same results bit for bit as before; `run/slice_data` (`s.Data()`). Results (`build.sh --test`, this machine): run 290/290, panic 73/73, bad 541/541, same_code 5/5 on linux-x64; run 290/290, panic 69/69, bad 541/541, same_code 5/5 on linux-arm64 (simulator); run 291/291, panic 69/69, bad 541/541, same_code 5/5 on windows-x64 (stand-ins); interop 24/24 linux-x64, 24/24 linux-x64-shared, 22/22 windows-stand-ins, 24 linux-arm64 and windows-x64 objects built (the okay-cc ARM64 run needs an okay-cc build, not here); selfhost, commands (14/14), lsp and okay.math pass; wiki examples 376/376.
- **Speed (rule 2b).** No change to the code the compiler makes for existing programs: the benchmark check +0.00% on all 19 benchmarks (arm64 instruction counts; the x64 counter is not available on this machine). The ports' timings are in the X22 item above.
- **Not done:** `string_view` parameters in an `export "C"` list (C text would have to be checked as UTF-8 first); a
  list naming another module's function; a safe little-endian load of a slice (png_filter); moving inflate, deflate,
  brotli and png_filter; `string.AppendBytes` on a slice (its pointer callers would only move their `unsafe`, and json's
  writer is a measured path); `defer` in the script VM. Unverified: real Windows and real ARM64 machines (stand-ins and
  the simulator only).
- **Written from** the design note's sections 3 (memory model), 21, 33 and 37 (C interop), 22 (cleanup), 35 (errors),
  57 (compile-time calls), 69 (the view rule) and 70 (slices as views); generated wrappers and scope-exit actions as
  general ideas; our own code, names and messages. Possible IP conflicts: none found.

## 73. async, await and events (2026-12-05)

Owner syntax points 10 (`async`/`await` with a real scheduler) and 11 (events: `event`, `emit`, subscribe and
unsubscribe), in the native compiler (`okayscript/native/src/`, `okayscript/okay/async.okay`, `okayscript/okay/core.okay`)
and in the script VM (`okayscript/src/`, `okayscript/include/okayscript/`). Our own design, written from general
compiler texts (stackless coroutines lowered to a state machine, liveness of values across a suspension point), work
queues and the observer pattern; no code, names or messages from another compiler or runtime. Error codes OS2200 to
OS2209 (async) and OS2220 to OS2224 (events).

### 73.1 Native async: the language

- `async function F(params) -> T [throws E]` in a program or module file. A call gives `async.Task<T>`
  (`async.TaskThrows<T, E>` when F throws); the body runs on okay.async's workers. `Task.Wait()` blocks the calling
  thread and gives the result (consumes the task); `Done()` asks; the destructor of a task never awaited waits for it,
  as a thread handle's does (a TaskThrows also cleans up an error nobody read).
- `await t` only in an async function (OS2202), only as a whole statement, a variable's value, the right side of `=`,
  or `return`'s value (OS2203): the suspension point is then always between statements, which keeps the lowering to
  one shape. `try await t` and `await t catch v` work as for calls (section 35); `Case(from E)` too.
- Parameters are values: no `ref`, `borrow`, view or `ref` result (OS2205); each parameter and the result must be
  Transferable (OS2206), since the task may run on another thread. An async function is a root of the race walk
  (section 30), as a spawned function is. Not as a function value or with `spawn` (OS2207); `try F()` on the call
  (OS2208); a throwing task dropped unawaited (OS2209); no import of okay.async (OS2200); `main`, methods and C
  functions cannot be async (OS2201).

### 73.2 Native async: the lowering (Lower.cpp, FnLower::RunAsync and the functions after it)

- The async function becomes `F.resume(block) -> bool` (true: ended) and a starter `__okay_async_new.F(args)` that
  allocates the task block with `async.NewTask(size, code)`, copies the arguments in, and calls `async.Start`.
- The block: a 64-byte header (0 resume code, 8 first env word, 16 state number, 20 done, 24 lock word, 28 failed, 32
  the waiter, 40 the queue link, 48 the block size, 56 a timer's deadline), then the result, the error slot
  (`64 + Round16(max(16, size of the result))`), the parameters, and every local variable of the body: `Local()` gives a
  frame slot in the block instead of a stack slot, so locals keep their values across a suspension with no copying.
- Each `await` is a numbered stop. Before it, the virtual registers live after it (from `opt::computeLiveness`, those
  set outside block 0) are stored into the block; the task calls `async.AwaitReady(child, self)`; if the child has not
  ended, the resume function returns false. The dispatch at the top switches on the state number to the restore code
  of each stop, which loads the saved registers and jumps back. A 16-byte vector register is saved whole. An await
  inside a loop makes the control flow irreducible; the optimizer's loop code is dominance-based and stays correct.
- `return v` stores the result and ends; an error (`throw`, a failed `try`) stores the error word and sets failed. The
  task then calls `async.Complete`, which wakes the waiter (a task: queued again; a thread in `Wait()`: woken by a futex).

### 73.3 Native async: the scheduler (okay.async)

- A first-in first-out run queue under a futex lock word; one worker thread per CPU (at least 2, at most 64), started
  the first time a task is, detached (`thread.Detach`) and running until the program ends. A worker that blocks in
  `Wait()` or in a dropped task's destructor while no worker is idle adds one worker, so blocked workers cannot stop
  the queue. `AwaitReady` and `Complete` take the task's lock word, so a child that ends while its parent is suspending
  cannot be missed.
- Timers: `Delay(ms)` is a task with no code and a deadline, in a list sorted by deadline; one timer thread looks every
  millisecond (Windows has no futex wait with a timeout in our stand-ins) and completes the tasks that are due.
- This is the first thread pool in OkayScript: section 71's structured threads still start an OS thread per task.

### 73.4 Native events

- `event Died(string_view who, int hp)` in a struct or class, or as a local, declares a value of okay.core's
  `Event<(string_view, int) => void>` that starts empty. Its parameters are read only (OS2222 on `ref`, `own`, `borrow`);
  it has no result (OS2223).
- `x.Died += handler` calls `Subscribe` and `x.Died -= handler` calls `Unsubscribe` (the most recently subscribed
  handler that is the same function value). `Subscribe` gives a number for `Cancel(id)`; `Count()` and `Clear()` too.
  A handler is kept, so a lambda that borrows names is refused (OS2064): write `own (..) => ..`. The event is named by
  a name or fields of one (OS2224).
- `emit x.Died(args)` (OS2220 if `x.Died` is not an event, OS2221 for the wrong number of arguments) is written out by
  the checker (Check.cpp `Emit`) as: each argument once into a hidden variable (a name, a field of one or a constant is
  used as it is), `n = x.Died.EmitBegin()`, then for i below n, `if (x.Died.EmitLive(i))` call the handler at
  `EmitAt(i)`, then `EmitEnd()`.
- **Order and removal during an emit.** Handlers run in the order they were subscribed. While an emit runs, nothing in
  the event's arrays moves: a handler subscribed during it is past n and not called by it; a handler removed during it
  has its number set to 0 and is not called if it has not run yet. When the outermost emit ends (a depth count), the
  removed ones are cleaned up and the rest closed up. So a handler may remove itself, remove another, subscribe new
  ones or emit the same event again.

### 73.5 The script VM

- **async.** `async function` (a modifier word the parser already skipped; now kept as `FunctionDecl::isAsync`) compiles
  to a chunk flagged `async` (bytecode: bit 2 of the body-kind byte, which was 0 or 1). A call makes the frame as for a
  generator (`NewGenerator`, shared with generators) and a task `{"__task": id}` queued on the runtime's scheduler.
  `await e` is the call `__await(e)` compiled to `Op::Await`. In the async body, a task that has not ended stops the
  body: the operand stack is saved as at a generator's `yield`, with the program counter on the Await itself, so when
  the task is resumed the op runs again and finds the task ended. At the top level, `await t` and `t.wait()` run the
  scheduler until t ends. Errors: a task that throws keeps the exception and `await` throws it again (so `try`/`catch`
  works); one nobody awaited is thrown when the tasks are run (`RunTasks`). A limit (instruction count, memory) stops
  the whole script, not one task. `delay(ms)` is a task with a deadline; when nothing is ready the scheduler sleeps
  until the earliest one. `Interpreter::Run` runs the ready tasks at its end; `Interpreter::RunTasks(waitForDelays)` is
  for hosts, and the `okayscript` command calls `RunTasks(true)` before it exits. `await` in a plain function or a
  lambda is a syntax error; an async function cannot `yield`.
- **Events.** The VM had `event Name` with `+=`, `-=` and raising by a call. New: `emit Name(args)` and `emit
  obj.Name(args)` (the call `__emit(event, args)`, `Op::Emit`, which refuses a value that is not an event), and the same
  removal rule as the native one: during an emit a removed handler is blanked out (not called if it has not run yet)
  and erased when the outermost emit ends; one added is not called by it; `-=` removes the most recent equal handler
  (it removed the first before). Raising by a call now goes through the same code. Global events (the host's
  `FireSubs`, `RemoveSub`) follow the same rule.
- New ops `Await` and `Emit` are numbered after `End`, so older files' ops keep their numbers; an older program refuses
  a file that has them ("unknown op"). The bytecode language version stays 2.

### 73.6 Tests and what is left

- Native: `tests/run/async_basic`, `async_errors`, `async_tasks` (500 tasks, fib(20) fan-out), `async_values`,
  `events_basic`, `events_order`; 18 `tests/bad/async_*` and 10 `tests/bad/events_*` (a bad test for every code).
  Run on linux-x64, linux-arm64 (the simulator) and windows-x64 (stand-ins).
- VM: `tests/okayscript_cli/async_events`, `async_unawaited_error`, `await_plain_function`, `await_not_task`,
  `async_yield`, `emit_not_event` (each also from bytecode), and `okayscript/tests/test_language.cpp`.
- **Not done:** async methods; `await` inside a larger expression in compiled code; I/O completion ports (73.7 uses
  readiness and a blocking pool instead); timers finer than the 1 ms poll; stopping the workers; events as
  module-level variables in module files.
  Unverified: real Windows and real ARM64 machines (stand-ins and the simulator only).
- **Possible IP conflicts:** none found. The words `async`, `await`, `event` and `emit` and the observer pattern are
  common to many languages; the design and code here are our own.

### 73.7 Async I/O: sockets, files and programs (2026-12-06)

What async code can wait on besides another task and a delay, in `okay.async`, `okay.net`, `okay.process` and the two
OS layers. Our own code, written from this note, the Linux man pages (epoll(7), recv(2) MSG_DONTWAIT, pidfd_open(2),
pidfd_send_signal(2), wait4(2), ppoll(2)) and Microsoft's pages (WSAPoll, ioctlsocket FIONBIO, CreatePipe,
CreateProcessW, WaitForSingleObject, TerminateProcess). No TLS: encryption stays with libsodium (CLAUDE.md rule 18),
so an encrypted connection is not part of this.

- **Tasks made by hand.** A task block with no code (`[0]` 0) is ended by whoever made it: it puts the result at 64
  and calls `async.Complete` (public now, with `LockWord`/`UnlockWord`; `async.TaskOf<T>(block)` wraps the block). A
  timer is one (`[8]` 0); so is a readiness wait of okay.net; an **Offload** task has `[8]` 1.
- **Sockets: the reactor (okay.net).** `net.WhenReady(handle, interest)` is a hand-made `Task<int>` whose result is
  the Event flags (1 readable, 2 writable, 4 hangup, 8 failed) or a negative error number when the socket cannot be
  watched. Parking puts the block on a pending list under a lock word and wakes the reactor through its Poller's
  Waker; the reactor is one thread, started with the first parked task, that owns a `net.Poller` (epoll on Linux,
  WSAPoll on Windows: Add and Change belong to the waiting thread there, hence the hand-over). It keeps the parked
  blocks in a list through `[40]` and the watched sockets with their interest in two Lists; after each wait it ends
  the blocks whose socket is ready (a reader on 1, 4 or 8; a writer on 2, 4 or 8) and then adds, changes or removes
  the socket so the Poller watches exactly what the remaining blocks want (a socket nobody waits for is not watched,
  so a level-triggered Poller cannot spin). A socket number that Linux dropped from epoll on close and that comes back
  as a new socket is handled (Change gives ENOENT: Add). EPOLLRDHUP is asked for only with reading, so a waiting
  writer is not woken again and again by the other end's half-close. Cost: one pass over the parked blocks per ready
  socket, fine for hundreds of connections; a table by socket would be the next step for many thousands.
- **The socket calls.** `TcpStream.ReadAsync(max) -> TaskThrows<string, NetError>` ("" at the end),
  `WriteAsync(data) -> TaskThrows<Nothing, NetError>`, `TcpListener.AcceptAsync() -> TaskThrows<TcpStream,
  NetError>` and `net.ConnectAsync(Address) -> TaskThrows<TcpStream, NetError>`. Each is a method (async methods are
  not in the language, OS2201) that starts an `async function` taking the socket's number: try the call without
  waiting; on EAGAIN `await Ready(h, interest)` and try again. Linux reads and writes with `MSG_DONTWAIT`, so the
  socket's mode is not touched; Winsock has no such flag, so the Windows layer's `RecvNow`/`SendNow` make the socket
  non-blocking (FIONBIO). AcceptAsync makes the listener non-blocking on both, ConnectAsync connects non-blocking and
  gives back a blocking stream. The blocking calls stay right after that: `Read`, `Write` and `Accept` meeting
  EAGAIN on a socket the program did not make non-blocking (a new `nonBlocking` field of TcpStream) wait for readiness
  and try again. The socket's timeout does not bound the async calls. Windows before 10 version 2004: WSAPoll does not
  report a refused connect, so ConnectAsync would wait on there (unverified). No UDP async calls yet.
- **Files: the blocking pool (okay.async).** epoll refuses regular files, and a completion port backend for Windows
  is not done, so files use `await async.Offload()`: AwaitReady sees an Offload task, makes the awaiting task its
  waiter and puts the Offload block on the pool's queue; a pool thread ends it and runs the waiting task's resume
  function itself, so the code after the await runs on the pool thread until the task's next `await` (whose end puts
  it back on the workers) or its end. The pool starts with the first Offload and grows by one thread when a job finds
  none free, up to 64 (then jobs queue); its threads run until the program ends. Waited for with `Wait()` (no task)
  an Offload ends at once. `async.ReadFile(path) -> TaskThrows<string, IoError>`, `WriteFile(path, data)` and
  `AppendFile(path, data)` are okay.fs's ReadAll, WriteAll and Append after an Offload. They live in okay.async
  because okay.fs importing okay.async would put the scheduler in every program that reads a file (30 to 40 KB more).
- **Programs (okay.process, a new module).** `process.Start(program, args, pipes) -> Process` with `kInput`, `kOutput`,
  `kError`; `Write`, `CloseInput`, `Read`, `ReadError`, `Wait`, `WaitTimeout(ms, ref code) -> bool`, `Done`, `Kill`,
  `Id`, and the async `WaitAsync`, `ReadAsync`, `ReadErrorAsync`, `WriteAsync` (on the blocking pool on both systems:
  pipes and process handles are not sockets, so WSAPoll cannot watch them). The Process and its running async calls
  share a heap block (lock word, ended flag, holders count, exit code, process id, wait handle, three pipe ends); the
  last holder closes the pipes and frees it. Reaping and Kill happen under the lock, so Kill never reaches a process
  number that was given back. Linux: clone + execve with dup3 of the pipe ends onto 0 to 2 (as Run); a pidfd
  (`pidfd_open`, Linux 5.3) to wait with a time limit (ppoll) and to send SIGKILL (`pidfd_send_signal`); without one
  (older kernels, the simulator) the wait asks wait4 with WNOHANG every 1 to 10 ms. Windows: CreatePipe,
  CreateProcessW with STARTF_USESTDHANDLES, WaitForSingleObject, GetExitCodeProcess, TerminateProcess with code 137 so
  a killed program's code is the same as on Linux (128 + 9). The layer functions are new names (Spawn, ChildTryEnd,
  ChildWaitEnd, ChildKill, ChildRelease); `layer.Run`'s signature is unchanged, so `claude2/okayscript-stdlib-gaps`
  (RunIn, RunCaptureIn, a folder for Run) merges beside it; a `StartIn(folder, ...)` can follow that branch.
- **Tests and tools.** `tests/run/async_net` (three clients of a server task, a 1 MB write against a slow reader, a
  refused connect, blocking calls after async ones, a closed socket), `async_files` (thirty tasks writing, appending
  and reading back; a missing file; 70 Offload tasks that sleep while 100 quick tasks finish), `async_process` (a
  WaitTimeout, Kill and its 137, output and error read, four children fed and read by tasks at once, NotOpen,
  NotFound) and `thread_async_echo` (twenty clients, five round trips each; a thread program, so
  `tests/thread_stress.sh` repeats it), all on linux-x64, linux-arm64 (simulator) and windows-x64 (stand-ins). The
  shipped example `examples/okayscript_async/async_echo_server.okay` (with `async_echo_client.okay`) runs in its demo
  form in `tests/shipped_examples.sh`. Tool changes: the AArch64 simulator answers a ppoll or epoll wait with no time
  limit, and a blocking recvfrom or accept with nothing waiting, by giving the turn to the other simulated threads and
  asking again (`Machine::callAgain`), since all of them run on one host thread; the kernel32 stand-ins gained
  TerminateProcess and WaitForSingleObject with a time limit, and their own heap now takes its lock (the stand-ins are
  called from the program's threads at once: `LowerOptions::standIns` makes their thread pointer gettid, and their
  `heapShared` starts at 1; before, two threads in CreateProcessW could break that heap).
- **Not done:** an I/O completion port backend on Windows and io_uring on Linux (files and programs hold a pool thread
  while they wait); timeouts on the async socket calls; UDP async calls; TLS (see above); cancelling a parked task.
  Unverified: real Windows (WSAPoll, FIONBIO, the process calls) and real ARM64 machines.

## Stage 12 tools: `fmt`, rename, DWARF types and variables, `profile` (2026-12-05, location lists 2026-12-06)

Stage 12 of the roadmap ("Debug and tools"), branch `claude2/okayscript-tools`. Native compiler only; the script VM and
the engine are not changed. Not numbered, so it does not clash with the expressiveness rounds' sections written beside it.

- **`okayscript fmt [--check] <files or folders>`** (`okayscript/native/src/Format.cpp`). One layout, no options: 4
  spaces per open `{ ( [` (several on one line count once; a line that starts by closing one goes back to the opening
  line's indent), `case`/`default` one step left of a `switch` body, one more step for a line that continues an
  expression; one space around assignments and binary operators, after `,` `;`, before `{`, between a keyword and its
  `(`; none inside brackets or before `, ; ) ]` or a call's `(`. `<`, `>`, `.`, `..`, `..=`, `?`, `:`, `++`, `--`,
  `@` keep their written spacing (a lexer cannot tell a generic's `<` from a comparison, and `>>`, `..`, `+%` are
  tokens side by side). Inside `( )` and `[ ]` the bracket's step is the continuation and a line written further right
  (aligned arguments) keeps its place; a brace-less body after `if (...)`, `for (...)`, `while (...)` or `else` gets one
  step; a `while` in the middle of a line ends a `do`. A `+ - * &` after an operator, `(` or the `)` of a condition
  (`if (x < 0) -x`) is a prefix; one that starts a line keeps its spacing (`x = x` then `+ 10` is a sum). Lines are
  never joined or split (a newline ends a statement), comments stay (a comment after code keeps its gap, so aligned
  comments stay aligned), the inside of a multi-line string or comment is never touched. Safety: the new text is lexed
  again and must give the same tokens (kind, text, value, which share a line, and whether the pairs the parser joins,
  `<<` `>>` `..` `.5` `+%` `@name`, touch); otherwise the file is left as it was with the reason. Tested
  (`tests/fmt/run_fmt.sh`): two case files against their expected layout, and the 322 `.okay` files of
  `okayscript/okay`, `tests/run` and `selfhost` formatted, formatted again (no change), and the 10 it changes compiled
  before and after to the same `--release --ir` without positions. `FMT_FULL=1` also removes every file's indentation
  first, so every line is re-indented, and compares the IR (by hand; about 20 minutes).
  The language server answers `textDocument/formatting` with the same text.
- **Rename** (`Lsp.cpp`, `textDocument/prepareRename` and `textDocument/rename`). Every whole-word place of the old name
  is looked up with the same finder as go-to-definition, so comments, strings and other names spelled the same stay.
  A variable or parameter changes in its function; a function, method, struct, class, enum, case, field, constant or
  module variable in every native `.okay` file of the document's folder and the folders under it. Refused: the standard
  library's names, `main`, constructors and destructors, a keyword or a type's name, a name already declared in the
  same place (module, struct, enum, function), a name that a local of a using function already has, and any rename after
  which a file of the project no longer checks (each changed text is checked again before the edit is sent).
- **DWARF types and variables** (DWARF 5 sections 2.5, 2.6, 3.1.1, 3.3, 4.1, 5.1 to 5.7, 7.5). The IR gained
  `DebugType` (Module) and `DebugVar` (Function): the lowering records each named variable's value or address register
  (`Lower.cpp` `DebugVariables`) and `DebugTypes.cpp` turns checker types into debug types. The x86-64 selector writes a
  DWARF location for each (`recordDebug`: the register home, else the stack slot `rbp - 8(v+1)`, a variable held by
  address as the memory there, a `Local`'s own frame place directly; frame base `rbp`; psABI register numbers), and
  `obj/debug_info.cpp` writes `.debug_abbrev` and `.debug_info` beside `.debug_line` in linux-x64 executables. A value
  in a home register gets a location list (`.debug_loclists`, section 7.29: one `DW_LLE_start_length` range) over its
  live interval, which `assignRegs` now keeps (`RegHomes::liveBegin`/`liveEnd`) with the code start of every instruction
  (`Image::instStarts`, filled by `selectBlocks`); a parameter's range starts at the function's start. Without it gdb
  showed another value that later got the same register (seen: `scale=26`, the later `total`). A stack-slot value has
  one place for the whole function: before its first assignment it shows an old value. A variable the optimizer folded
  away (no instruction mentions its register any more) has no location and shows `<optimized out>`; `--no-opt` keeps
  them. `check_dwarf` decodes the sections and the lists with its own reader; `tests/run/debug_info.vars` lists what
  must be there (built with `--no-opt`); `tests/gdb/run_gdb.sh` drives gdb with two stops.
- **`okayscript profile <file.okay> [args]`** (`Profile.cpp`): ptrace (PTRACE_TRACEME, then a thread-directed SIGSTOP
  every millisecond with tgkill, PTRACE_GETREGS for the instruction pointer, the SIGSTOP dropped on PTRACE_CONT); the
  samples are mapped to functions and lines with the program's own trace table. Linux x86-64 and the main thread only.
  Tested by `tests/profile/run_profile.sh` (a slow and a fast function: the slow one must be on top).
- **Not done:** location lists with more than one range (a value that moves between a register and its slot around
  calls is shown only from its register); profiling other threads.
- **Written from** the DWARF 5 standard, the System V AMD64 psABI (DWARF register numbers), the Language Server
  Protocol 3.17 (rename, prepareRename, formatting, WorkspaceEdit), the Linux man pages ptrace(2), tgkill(2), waitpid(2),
  and this design note's lexer rules; our own code. No formatter, debugger or profiler code was looked at.

### Stage 12 debugging: arm64 DWARF, the Windows PDB, `okayscript debug` (2026-12-06)

Branch `claude2/okayscript-debug` (on top of `claude2/okayscript-tools`).

- **DWARF for linux-arm64.** The x86-64 selector's `recordDebug` became `recordDebugFunction` (`obj/debug_info.cpp`),
  given a `DebugFrameMap` (the frame register and, per value, its integer or float home register and its slot, in DWARF
  numbers). The AArch64 selector calls it with AADWARF64's numbers (x0-x30 0-30, v0-v31 64-95; frame base x29) and the
  arm64 ELF writer passes the module's debug types, so `.debug_info` and `.debug_loclists` are written as on x86-64.
  `NAME.vars` files are checked on linux-arm64 too. Not tried with a debugger on ARM64 (no machine, no gdb-multiarch).
- **The PDB** (`tools/okaycodegen/obj/pdb.cpp`). `peExecutable(m, error, options, pdb)` with `PeOptions::pdbPath`
  writes the .exe with a debug directory (okay-link's `LinkOptions::debug`, which now takes the PDB path, GUID and
  age) and returns the PDB: an MSF 7.00 file of 4096-byte blocks (superblock, two free block maps, the directory) with
  the PDB info stream (version 7.0, GUID, age, the named stream `/names`, feature VC140), TPI (simple types; `LF_POINTER`,
  `LF_ARRAY`, `LF_STRUCTURE`, `LF_UNION`, `LF_ENUM` with `LF_FIELDLIST`; a forward reference first for every structure,
  union and enum, which pointers and members name, so a structure that points at itself needs no later index; the full
  records hashed by name in the hash stream, so a debugger finds them; `LF_PROCEDURE` with the result type, which the
  lowering now records as `Function::debugResult`), an empty IPI, DBI (one module, its section contribution, the section
  map, the file list, EC names, the PE's section headers in a stream), the module's CodeView symbols (`S_OBJNAME`,
  `S_COMPILE3` as C, per function `S_GPROC32`, `S_FRAMEPROC` (rbp), per variable `S_LOCAL` and `S_DEFRANGE_REGISTER`
  (a home register, over its live range) or `S_DEFRANGE_REGISTER_REL` (memory at rbp or a register plus an offset),
  `S_END`), its C13 lines (`DEBUG_S_FILECHKSMS` without checksums, one `DEBUG_S_LINES` per function, a row at the
  function's first byte at its own line), the globals (`S_PROCREF`) and publics (`S_PUB32`) with their 4096-bucket
  hash tables and the address map. The GUID is a hash of the COFF object and the PDB path, so a build is repeatable.
  Every function symbol of the code is described (the start code and adapters too, with no variables). Places come from
  the same DWARF expressions the selector records (read back: `DW_OP_reg*`, `DW_OP_breg*`, `DW_OP_fbreg`); "the address
  in a stack slot" (`DW_OP_fbreg` then `DW_OP_deref`) has no CodeView record and is written as optimized out.
  `okayscript build --target windows-x64` writes `prog.pdb` beside `prog.exe`; source paths are made absolute.
  okay-link puts the debug directory's section before `.reloc`: `.reloc` is reserved at its largest and shrinks once the
  relocations are known, so a section after it was left behind a hole, and Windows refused the program (found by the
  first CI run on Windows; `check_pdb` now checks that the sections are adjacent).
  Line rows that repeat the line before them are merged (the trace table has one per expression): the Windows SDK's
  `cdb` read the PDB on the second CI run, found `debug_me.okay:22` at six addresses and refused the breakpoint as
  ambiguous. `check_pdb` now refuses a repeated row. On the third run cdb stopped at that line and listed `bonus = 0n2`, `total =
  0n47`, `p`, `hits`, `seen` and `title` with their types, but its stack ended at `Score`: the .exe had no unwind
  tables. Every windows-x64 .exe now carries `.pdata` and `.xdata` (`unwindTables`, as the `--emit obj` objects already
  did), the tables Windows debuggers and the system unwinder walk the stack with.
- **Checks.** `tests/check_pdb.cpp`, our own reader (MSF, every stream above, the hash tables found with its own hash
  function), runs on every windows-x64 test program's PDB and compares its rows with the trace table of the .exe (every
  row, every address) and `NAME.vars`. `tools/okaycodegen/tests/test_pdb.cpp` builds a small module by hand. LLDB reads
  `debug_info.okay`'s PDB in `tests/pdb/run_lldb_pdb.sh` (a breakpoint at a line, the function, variables, types); LLVM's
  `llvm-pdbutil dump -all` reads it without an error. Found that way: a procedure type whose result is "no type" makes
  LLDB drop the function (hence `debugResult`, and `void` for functions without one), and `XMMnL` (the low 64 bits) is
  unknown to LLVM's tools (a float in xmm is now named by the whole register, as clang-cl does).
- **Variables to the end in a debug build.** A `--no-opt` build sets `Function::debugKeepVars`; `assignRegs` then
  stretches each named variable's live interval to the function's last instruction, so its home keeps the value and the
  location (DWARF and PDB) covers the rest of the function. Before this a parameter read after its last use showed as
  `<optimized out>` even in a debug build. Optimized builds are unchanged.
- **`okayscript debug <file.okay> [args]`** (`okayscript/native/src/Debug.cpp`). Builds for this machine with
  `--no-opt` into `<name>-debug` (Linux) or `<name>-debug.exe` and `.pdb` (Windows), then starts the debugger:
  - Linux: gdb from `PATH` (or `OKAYSCRIPT_DEBUGGER`, `--debugger`) with `-x <name>-debug.printers.py` (pretty printers
    in gdb's Python API: `string` and `string_view` as text through lazy strings, `List<T>` as its items, `Map<K, V>` as
    its full slots' keys and values, at most 200), `--directory` the source folder and `--args`. We chose gdb over a
    debugger of our own over ptrace: gdb already reads all of our DWARF, steps, breaks at lines, follows threads and
    signals; ours would be a large project (a roadmap item of its own, not started).
  - Windows: the first of `OKAYSCRIPT_DEBUGGER`, WinDbg (`%LOCALAPPDATA%\Microsoft\WindowsApps\WinDbgX.exe` or on
    `PATH`), Visual Studio (`vswhere -latest -property productPath`, then `devenv /DebugExe prog.exe`), the Windows SDK's
    `windbg.exe` and `cdb.exe`. WinDbg and cdb get `-y <exe folder> -srcpath <source folder> -c "bu main; g"`. With none,
    the install and by-hand steps, exit code 69.
  - For a front end: `--no-launch` prints `exe`, `pdb`, `printers`, `debugger` and `command` lines and starts nothing;
    `--mi` starts gdb with `--interpreter=mi3`. The Script Editor's Debugger panel can drive it that way (not wired
    here: another branch owns the Script Editor).
  Tested by `tests/debug/run_debug.sh` (the plan, no debugger, a gdb session printing a List, a Map, a string and a
  string_view, `--mi`). On Windows, `--no-launch` runs on CI (it found Visual Studio on GitHub's runner); starting a debugger window has not been tried.
- **CI on Windows** (`okaycodegen-run.yml`, the Windows job): `okayscript.exe debug --no-launch debug_me.okay` on
  Windows (the .exe and .pdb written, the program's output), then, when the runner has the Windows SDK's `cdb.exe`, cdb
  loads the program with our PDB, breaks at the `print` line of `Score` by source line and must list `bonus = 0n2` and
  `total = 0n47` and the stack. It passes since the fixes above (run on 2026-12-06: `Score` at line 22, then `main` at
  line 28; the frame under `main`, the start code, has no function symbol and borrows the nearest name before it).
- **Not done:** trying the PDB in Visual Studio and WinDbg's window; a function symbol for the start code; source checksums in the PDB; locations for a
  variable whose address is kept in a stack slot; a caller's frame (`up` in a debugger) may show a wrong value for a
  variable whose home is a caller-saved register, since the slot it is saved in around a call is not described (not
  checked); a debugger of our own.
- **Written from** Microsoft's "PE Format" (the debug directory and the RSDS record), Microsoft's published CodeView
  definitions (record kinds and layouts, register numbers), the LLVM project's documentation "The PDB File Format" (MSF,
  PDB info, TPI/IPI and their hashes, DBI and module information, the global and public symbol streams, the string
  table) and its CodeView pages, AADWARF64 (Arm's DWARF register numbers), the gdb manual (command line, pretty-printer
  API, MI), Microsoft Learn's pages on the WinDbg and cdb command lines, `devenv /DebugExe` and vswhere. Descriptions
  only: no PDB writer, reader or debugger code was looked at; our own code.

## 74. Script tasks in the engine, once a frame (2026-12-05)

Section 73 gave the script VM `async function`, `await` and `delay(ms)`, but the engine only ran a script's tasks as
far as they could go when the script loaded. Now the engine runs them every frame.

- **When.** `OkayScriptVM::CallUpdate` (each Script component's Update, the same in the player and in the editor's Play
  mode) runs the script's tasks at its end: after `on_update`, the `after()`/`every()` timers and the coroutines, and
  before the engine's LateUpdate pass (`on_late_update`). A task runs until it ends or stops at an `await` of something
  not done yet. Tasks also run once at the end of `Load` (the ones the top level started) and at the end of `CallStart`
  (the ones `on_start` started), so a task's first part does not wait a frame. A task started in an event handler runs
  at the next of these points.
- **Game time.** In the engine, `delay(ms)` counts game time, not wall-clock time: the runtime has a game clock
  (`UseGameClock`, `AdvanceTaskClock`), which `CallUpdate` moves by the frame's scaled time before it runs the tasks. So
  `await delay(1000)` ends after one second of game time, the delay stops while the game is paused (time scale 0), and
  a slow-motion time scale slows it down. The command-line `okayscript script` keeps the steady clock.
- **No waiting inside a frame.** With the game clock, a top-level `await` or `t.wait()` of a delay that has not ended
  would have to stop the game. It is refused with an error that says to `await` it inside an async function.
- **Stopping.** A script's tasks live in its runtime: when Play stops or the scene unloads, the Script component and
  its VM go and the tasks with them; nothing more of them runs. Loading new source (hot reload, a pooled object
  reused) drops the old program's tasks first (`StopTasks`), so a task never runs code that is no longer loaded.
- **Errors.** A task error that nobody can await any more (the task value is gone) is reported once, in the Console, as
  `OkayScript task: line N: message`, with the object and the file from the Script component's Console source, like any
  other script error. A task whose value is still held keeps its error for the `await` that may come.
- **Tests.** `tests/test_okayscript_engine_lang.cpp` part 4 (a cube moved one unit per second of game time, its event,
  a pause, a task error with its line, a reload that ends the old tasks, an object destroyed with a task waiting, the
  top-level wait refused) and `tests/test_scripting_examples.cpp` (the shipped scene `examples/okayscript_async/
  hopper.okayscene` loaded as an exported game and played for 2.5 seconds).
- **Not done:** async I/O (epoll, I/O completion ports) and `okay.net`; the other script languages have no tasks.

## 75. Syntax wave 3: visibility, named arguments, properties (owner points 3, 8, 9; 2026-12-05)

The third wave of the owner's 15 syntax points (the tracker on the wiki's Language Development Roadmap page), in the
native compiler (`okayscript/native/src/`) and the script VM (`okayscript/src/`, `okayscript/include/okayscript/`).
Sections 72, 73 and 74 are round E8, async/events and script tasks in the engine, so this is 75 (it was 73 on its
branch). Error codes OS2190 to OS2199. It extends what was
there (rule 19d): the parser's `public` on members (accepted, never checked), the VM's run-time privacy check, its
named arguments and its properties; no second system.

- **Visibility, the rule (point 3).** The coordinator's announced default: a member (field, method, constructor,
  property, accessor) with no word is **private**, as in a C++ class; `internal` is its module; `public` everyone.
  "Private" means the type's own code: its methods, constructor, destructor and accessors, the lambdas written in
  them, and the methods of an `extend` of the type written in the type's module, on any value of the type (a
  `Richer(Account other)` method reads `other.cents`); the instances of one generic template are one type for this.
  Top-level names keep their rule (`public`, else the module; `private` and `internal` may be written and mean the
  same). The library's modules (`okay.*`) are one module for `internal`, because they are built and shipped together
  and read each other's internals (okay.dynamic a List's items, okay.json a string's bytes); without that, List's
  memory would have had to be `public`. **`protected` is refused** (OS2191) in both front ends: native types do not
  inherit (interfaces and `extend` only), and in the VM the classes that extend a class already count as its own code,
  so there is nothing left for it to mean. A destructor takes no word (it runs wherever the value ends, OS2192), an
  interface's methods take none (they are public), and a method that implements an interface method must be `public`
  (anyone holding the interface may call it; OS2192 names its declaration). An accessor may be less visible than its
  property, never more (OS2192). One word per declaration (OS2192).
- **Where it is checked (Check.cpp).** `Sees(sid, vis, module)`, built on `MemberSeen` (Check.hpp, shared with the
  language server): a field read or written (`x.f`, a bare field name inside a method becomes `this.f` first), a method
  call, `P(args)` (the constructor), a struct literal, `with`, `P(a, b)` made from the fields (each field they set),
  `meta.Make` (it sets every field). A miss is **OS2190**, which names the member, the type and its declaration's
  place, and the word that would make it visible there (`internal` when the use is in the member's module). Compiler-made
  accesses are not checked: okay.meta's `f.Get(v)` (already filtered, below), a tuple's items (`$tuple`, and tuple
  types' literals), `$init`, and the lowering's own field reads (foreach over a List reads its items in Lower.cpp).
- **okay.meta and the made methods.** `meta.Fields<T>()`, `meta.Count<T>()` and `meta.All<T>()` see only the fields
  visible at the use site, renumbered (`f.index` counts the fields seen, so `index < Count` stays true); a free generic
  over a type with private fields sees only its public ones. An interface's default body that a type takes by listing
  the interface is that type's own code (the type asked for it), so `Equality`, `Hashing`, `Ordered`, `Copying`, `Text`,
  `json.Fields`, `binary.Fields` and `Fieldwise` work on every field: **json.Fields saves and loads private fields too**
  (the decision the brief left open; the safe default it named). The copies of default bodies are public methods.
- **Named arguments (point 8).** `F(1, height: 4)`, the VM's form. The parser keeps the names beside the arguments
  (`Expr::argNames`); the checker's `NameArgs` puts the arguments in parameter order before anything else looks at them
  (generic inference included) and fills a skipped parameter with its default value (the same `defaultArg` copy
  FillDefaults makes, checked in the function's module), then clears the names: the tree is the positional call's, so
  the IR is too (`same_code/named_args`). Functions, methods, constructors (generic ones: the template's constructor),
  interface methods through an interface value, and `P(name: v)` made from the fields (which becomes a struct literal
  with those names, its values worked out as written). Refused: an unknown name (OS2193, listing the parameters), a
  parameter given twice (OS2194), a positional argument after a named one (OS2195), a required parameter left out, and
  names for a callee that has none, a function value or a built-in (OS2196; `Call` refuses any names a path did not
  take). **Evaluation order:** the arguments run in parameter order (zero cost: no temporaries). When named arguments
  are written in another order and two of the moved ones contain a call, the order the program runs them in would
  differ from the written one: OS2197 (decided instead of silently running them out of written order, or adding
  temporaries that would change ownership and the code).
- **Properties (point 9).** The VM's form, used in both: `T Name { get { .. } set { .. } }`, `get => expr`, a
  visibility word before an accessor. The parser makes the accessors methods named `get_Name` (`this` read, result T)
  and `set_Name` (`ref this`, one parameter `T value`), the names the VM gives them, so they show in traces and can be
  called by name, and a struct cannot have a property and a method of those names. The checker turns `x.Name` into the
  call `x.get_Name()` (`PropertyRead`), `x.Name = v` into `x.set_Name(v)`, and `x.Name op= v` / `x.Name++` into
  `x.set_Name(x.get_Name() op v)` (`PropertyWrite`; refused when the code before `.Name` calls something, since it would
  run twice, OS2198); a property's name alone inside a method is `this.Name`. A property is not a place: `ref x.Name`
  is OS2198, okay.meta does not list it, literals do not set it. Zero cost: the same trees as the method calls, so the
  same IR once inlined (`same_code/properties` compares a program with properties against the same program calling
  `get_`/`set_` methods by hand). Not done: properties in interfaces; `{ get; set; }` without bodies is OS2199 (it would
  be a field).
- **The script VM, made to agree.** Private was "the same object only" (`SameInstance`); it is now the class's own code
  (`methodClass` or a class extending it is the member's owner) on any object, as native. `internal` (the whole script
  file, one module) is kept per member (`FieldDef`/`MethodDef::isInternal`) and is not shown in the Inspector. A
  constructor was always public; it now has the written visibility, private by default, checked in `MakeInstance`. An
  accessor's own word (`private set`) was ignored; it is kept. `protected` is OS2191 and a word on a destructor OS2192,
  at parse time. A property's name alone inside a method was read as an unknown global; it now runs the accessor
  (`SelfProperty` in `Get`, `Assign`, `AssignCached`). `new P(y: 4, x: 1)` takes named arguments (`NewExpr::argNames`,
  `Op::New` with its name list in `c`), and a constructor with default values takes fewer values (it needed the exact
  count). Bytecode files are language version 3 (a visibility byte may be 2, `new` may carry names); version 2 files
  are refused with "compile again".
- **Migration (point 14's tool, rule 19c: one tool).** Step 9 of `scripts/okayscript_migrate_types.py`, `--visibility`:
  it runs `okayscript check --visibility-list` on each program (the checker notes, instead of failing, each declaration a
  use needs made visible, `file:line:col: word`), writes `public` before the declaration (after its attributes; a wider
  word replaces `internal`/`private`, never the reverse), `internal` in the library when the use is in the library, and
  handles test folders, `.flags` files, `--emit obj` programs and the wiki's ```okayscript blocks. Run over the
  library (rebuilt between runs), the native tests, the engine ports, the self-hosted lexer and the wiki. Results:
  1,154 declaration lines in 238 files: 11 library files (only `internal` words, apart from okay.fs's `Info` fields
  `size`, `isDir`, `modifiedNs`, which programs read and are `public`), 15 wiki pages, the rest tests and engine ports. Fixed by hand: one
  test that read a List's memory (`os_cmdline`, now copies the items), one that used okay.meta on a type with private
  fields (`when_type_kinds`, fields made `public`), a destructor written `public` (`err_cleanup`), the tuple types'
  items (`internal`), the expected columns of 9 tests whose line gained a word, and the VM scripts with a constructor
  (`public constructor`, 14 places: CLI cases, the bytecode example, C++ test strings, one wiki block). The known gap is
  closed: `m.Find(1)` on a Map from user code is OS2190 (`bad/vis_map_find`), and so is a List's `items`.
  `okayscript migrate` (a person's own project) has the same step as its step 9: in the native compiler's `okayscript`
  it checks each native file with the list on (`SetVisibilityLister` in `okayscript/native/src/Driver.cpp`) and writes
  `public` in the project's own files; the words and the refusal codes are in `okayscript/src/MigrateRules.inc`
  (`[visibility]`, `refused`), which the script reads too. Written from the script's step, compared with it on the
  same project (`commands.sh`, `test_okayscript_migrate_cmd.py`).
- **Language server.** Completion after `value.` offers only the members visible at the cursor (the enclosing
  function's module and type), and properties as properties; hover and the outline show the words and the properties.
- **Tests.** `run/visibility` (two modules), `run/named_args`, `run/properties`, `panic/property_get_panic`, 35
  `bad/` tests (`vis_*`, `named_*`, `prop_*`), `same_code/named_args` and `same_code/properties`, one LSP check; VM:
  `test_classes.cpp` (visibility, accessors, `new` with names), `tests/okayscript_cli/members`, `vm_expected.txt`.
- **Written from** the owner's points 3, 8 and 9, the syntax inspection of 2026-12-04, and general language ideas
  (member access control, named arguments matched to parameters, accessor methods); our own code, names and messages.
  The words `public`, `private`, `internal`, `protected`, `get`, `set` and `value` are common keywords. Possible IP
  conflicts: none found.

## 78. One OkayScript runtime per program, and `engine.*` imports (2026-12-05)

Capability C1 of the engine migration (`docs/status/okayscript_migration.md`). Until now every engine system object
(`--emit obj`: checksum, inflate, deflate, brotli) carried its own copy of the standard library: its own okay.core,
its own okay.mem heap (a block one object allocated must not be freed by another), about 90 KB each, and a system could
not import another system's module (inflate called CRC-32 and Adler-32 through their C names, `okay_crc32`).

**Design: split after optimizing.** Two new kinds of output, from the same front end and lowering as before:
- `okayscript build --emit obj --shared-runtime system.okay`: the object is lowered and optimized from the whole
  program exactly as a plain object is (so what the inliner inlined from okay.* or an imported module stays inlined,
  and the code of the system's own functions is the same), then split (`SharedRuntime.cpp`, `SplitSystemObject`):
  every function and variable that exactly one object of the program defines (a "shared" symbol: non-generic functions
  and module variables of a module, and the compiler's windows-x64 OS layer) is taken out unless it belongs to the
  system's own module; the own module's become global symbols with hidden visibility (ELF STV_HIDDEN: the program's or
  library's other objects call them, a shared library does not export them), so another system can import the module.
  Private copies stay local in each object that uses them: generic instances, lambdas and the copies made for them,
  cleanup functions, interface default bodies, vtables, strings, check records, the kernel32 adapters. What nothing
  uses any more is dropped (a reachability walk from the global symbols and the `export "C"` bodies).
- `okayscript build --emit runtime a.okay b.okay ... -o okayscript_runtime.o`: the program is a module that imports
  every named system (`CheckRuntimeSources`; the files are taken as named, whatever their folder). Before optimizing,
  only what the systems' functions reach is kept (`PruneRuntime`: the runtime is not every function of every imported
  module, as each plain object was); after optimizing, the systems' own code is taken out (each is in its own object)
  and the rest becomes global and hidden (`FinishRuntime`). An engine module a system imports that is not one of the
  named systems (inflate's checksum, when `-DOKAY_OKAYSCRIPT_CHECKSUMS=OFF`) goes into the runtime, so a system that
  imports another needs nothing more in CMake (the old `NEEDS` is gone).
- The runtime defines a mark, `okayscript.runtime.<target>.<release|debug>[.panic_hook]`, and every --shared-runtime
  object refers to it, so objects and a runtime built with different options fail to link, naming it.
- The object writers learned hidden visibility (`Function/Global::hiddenSym`, `Module::hiddenRefs`, `Image::Pub::hidden`;
  ELF st_other 2, gABI "Symbol Visibility"): an undefined reference to a hidden symbol is reached directly (PC-relative),
  not through the GOT, which keeps data loads of inlined code (the heap's lists, CRC-32's table) as fast as before and
  works in `-shared` libraries. COFF has no visibility: the symbols are plain externals there.
- In every object, an imported module's `export "C"` functions are now local (only the own module's are exported, and
  only its C entries are written on windows-x64 and its AAPCS64 export stubs on linux-arm64): before, importing a
  module with C exports into two objects defined its C names twice.
- Why split after optimizing rather than compile the standard library alone: the same inlining decisions as before
  (the speed rule, 2b), and one place that decides what is shared. The price is that each system still compiles what
  it imports (milliseconds).

**`engine.*` imports.** `import engine.core.checksum` is found beside the importing file, beside the program, and then
in the folders above the importing file: the nearest one with `engine/core/checksum.okay` or
`okayscript/engine/core/checksum.okay` (the engine package root; a relative path goes up only through its own named
folders). inflate.okay now imports engine.core.checksum and calls `checksum.Adler32(out.data[0..out.size], 1)` and
`checksum.Crc32(...)` directly; in the release objects both are inlined into inflate's trailer checks and read
checksum's CRC table, defined once in checksum's object.

**CMake** (`cmake/OkayScriptSystems.cmake`): `okay_okayscript_runtime(okay_okayscript_host)` adds the runtime object
to the small library every target with systems links (okay_okayscript_host, which also holds the panic hook), so a
program that links okay_brotli (the launcher, the browser), okay_engine or both gets it once. Each
`okay_okayscript_system` call adds its file to a property of that library, which the runtime's command reads when the
build files are generated (and a list file written then, so Makefile generators rebuild the runtime when a system is
switched on or off). The C++ entry points (okay::inflate, okay::deflate, the Brotli decoder, the checksums) are
unchanged; the runtime is below them.

**Sizes** (linux-x64 release objects with --panic-hook, `size`): before, checksum 107,831 + inflate 136,025 + deflate
136,465 + brotli 167,153 = 547,474 bytes (text and data); after, checksum 4,180 + inflate 30,960 + deflate 30,051 +
brotli 60,957 + the runtime 8,537 = 134,685 bytes (75% less).

**Not done:** a lock on the one heap (objects still have no threads, C5; none of the four systems allocates from the
OkayScript heap today, they grow C++ buffers through callbacks); a windows-x64 C entry for an imported module's
`export "C"` function that ends up in the runtime (OkayScript callers call the OkayScript function); real Windows and
ARM64 runs.

**Tests.** interop `shared_runtime` (two systems built separately against one runtime: blocks of 1 byte to 300,000
bytes allocated in one and freed in the other, both ways, then reused; one live-block count; a direct call and a module
variable read through `import`; a private `List<long>` instance in each) on linux-x64, linux-x64-shared and the
windows stand-ins, built for linux-arm64 and linked with MinGW; the checksum, inflate, deflate and brotli comparisons
now link that way too (`NAME.runtime`) and still match the C++ bit for bit; the engine's test_okayscript_systems and
test_brotli, and the launcher and browser linked.

**Written from** the ELF gABI (symbol binding, STV_HIDDEN), the System V AMD64 psABI (PC-relative and GOT
relocations), the PE/COFF specification (external symbols), CMake's documentation (generator expressions,
file(GENERATE)), and general compiler ideas (linking separately compiled units, available-externally bodies for
inlining); our own code. Possible IP conflicts: none found.

## 80. Comparative ports: AI grid paths, perception and navmesh paths (2026-12-06)

The first pieces of "AI and navigation" (`docs/status/okayscript_migration.md`), ported the way of section 59: written
again in OkayScript beside the C++, linked into one C++ test program with the C++ original, run on the same inputs.
The engine keeps running its C++; nothing calls the OkayScript copies yet.

| Port (`okayscript/engine/ai/`) | C++ original | Test (`tests/okayscript_compare/interop/`) | What is compared |
|---|---|---|---|
| `grid_path.okay` (C interface `grid_path_c.okay`) | `Navigation::GridPath`, `GridLineClear`, `SmoothGridPath` (`AI/NavigationGrid.cpp`) and the dense A* of `AI/GridAStar.hpp` | `grid_path_compare` (includes `NavigationGrid.cpp`; `Tilemap` is inline) | 6,000 searches on grids up to 80 x 80 (walls 0-55%, open grids full of equal routes, grids cut in two; 4 and 8 directions; prices including 0, negative, infinite, NaN and lists of the wrong length; smoothing; ends on walls, outside, equal), 7 bad sizes, 50,000 line tests, 6,000 string pulls (found paths and random walks): the same cells in the same order |
| `perception.okay` (C interface `perception_c.okay`) | `HorizontalDistance`, `InSightCone`, and `Sense` after its ray (`SenseWithLine`), moved from `AI/Perception.cpp` to the new `AI/PerceptionMath.hpp` (inline, only `Vec3`; the cone's cosine is its own function, `SightConeCosine`, which the test reuses for its acos check) so the test can include them; `Perception.cpp` keeps the ray and calls `SenseWithLine` | `perception_compare` | 200,000 cases: targets near, far, behind, on top, exactly on the cone's edge; facings straight up; cones 0-365 degrees; deaf and hearing; line of sight on and off with either ray answer: the same distance bits and flags |
| `navmesh.okay` (C interface `navmesh_c.okay`) | `NavMesh::FindPath` and `FindNearestPoly` with what they call: the lookup grid (`BuildGrid`, `PolysNear`), `HeightAt`, `FindPolyPath` (area mask, area costs, off-mesh edges), `PortalLeftRight`, `StringPull` (`AI/NavMesh.cpp`); the mesh comes in as the C++ keeps it after `Finalize` | `navmesh_compare` (includes `NavMesh.cpp`) | 400 random meshes (irregular grids of rectangles with holes, sloped corners, rectangles of no or 0.0005 width, areas 0-4, partial portals in either order, second floors 3 units up, one empty mesh, some wider than 64 grid cells), 25 queries each (on, beside and off the mesh, either floor, smoothed or not, no filter or a random mask, costs including 0 and below 0, up to 4 off-mesh edges): the same corners, float bits and edge ids; 20,000 nearest-polygon queries |

- **How the search is matched.** The C++ open list is `std::priority_queue` of (f, cell id) under `std::greater`: the
  smallest f first, the smaller id on a tie. The port keeps its own binary min-heap with that order. Because a cell is
  only pushed again with a strictly smaller g, two entries are never ordered differently by any correct heap, so the
  pop sequence, and so every path, is the same. Every float step is the C++'s in its order (`ng = g + step * price`,
  `f = ng + h`, the octile heuristic `(dx + dy) + (1.41421356 - 2) * min(dx, dy)`, times the cheapest price). Breaking
  the tie rule on purpose changes 1,107 of the 6,000 paths; the line test's corner rule, 235 paths and 116 lines. The
  navmesh search uses the same heap (grid_path's `OpenList`, public for it) with the polygon as the id, as the C++'s
  `std::push_heap` of (f, polygon) pairs; the funnel's `<=` broken on purpose changes 2,970 of the 10,000 navmesh paths,
  the area cost 514, HeightAt's 1e-4 flat-case limit 134 paths and 192 nearest points.
- **acos.** `InSightCone` compares `acos(dot)` in degrees with half the cone. glibc 2.39's `acosf` is not correctly
  rounded (on 40 million floats in [2^-31, 1), 418,088 are off from `acosl` rounded to float, against 4,986 for
  `math.Acos`), so on the cone's exact edge the C++'s answer depends on the C library (Linux and Windows differ). The
  test recomputes a differing case with a correctly rounded acos; 53 of 200,000 cases needed it, none differed
  otherwise. The count goes to standard error only with `OKAY_INTEROP_TIMING=1`, since it depends on the C library.
- **The C interface in its own file.** A windows-x64 program may not contain `export "C"` (OS2040), and the shipped
  example `examples/okayscript_ai/path_demo.okay` imports the ports, so each port's export list lives in `*_c.okay`,
  which imports the port and wraps each function (an export list names only its own module's functions, OS2180).
  Only the `*_c.okay` file is listed in the test's `.sources`: its object carries the imported port.
- **Module names.** `grid_path`, `perception` and `navmesh`, not `engine.ai.*`: imports are looked for beside the importing file
  and beside the program, and there is no package root yet (the "Math" row's plan).
- **Time** (`OKAY_INTEROP_TIMING=1`, best of 5, a machine loaded by other builds): the 6,000 searches 0.33x (`--release`)
  to 0.64x (debug) the C++ time, because the C++ string pulling rebuilds the whole open grid for every line test;
  one 200 x 200 priced eight-way search 2.2x (`--release`) to 3.0x (debug); `Sense` 1.6-4.6x per call (acos in double,
  and three structs by value across the C boundary); navmesh paths 11.5x (`--release`) to 19-37x (debug), because the port builds the lookup grid (up to
  600 x 600 cells on the widest test meshes) and its scratch lists on every call, where the C++ keeps them in the mesh:
  the C interface has no mesh handle yet. No speed work was done.
- **Language gaps found** (listed in the tracker row): constant arrays (`const int[8] X = [...]` is OS1002; done in
  section 82); no
  priority queue in `okay.collections`; C-library float functions cannot be matched bit for bit; `export "C"` refused
  in windows-x64 programs; export lists only of the own module; no package root; no `List` of n copies of a value.

**Written from** our own C++ (the functions named above) and the textbook A* algorithm (Hart, Nilsson and Raphael,
1968) and binary heap; the line test from plain geometry (where a segment meets the grid lines); the funnel from the
general string-pulling idea (a funnel from the apex to the portal ends that narrows and drops a corner where its sides
cross), following our C++'s steps. Our own code. Possible
IP conflicts: none found.

## 81. A kept navmesh, Finalize and Raycast (2026-12-06)

The second round of the navmesh port of section 80 (`okayscript/engine/ai/navmesh.okay`, `navmesh_c.okay`).

- **A kept mesh.** `navmesh.Mesh` holds what `okay::NavMesh` holds between queries: the vertices, polygons and links
  (as `List`s, copied in), the mesh bounds, the lookup grid, and the search's scratch lists (`g`, `parent`,
  `parentLink`, the epoch stamps that make old entries count as unseen so nothing is cleared per query, `closed`,
  the `PolysNear` marks with their own stamp, the open list, the near-polygon, path, funnel and corner lists). Every
  query takes it by `ref` and reuses the lists. `Build(vertices, polys, links)` makes one from the arrays before
  `Finalize`; `FromFinalized` from arrays `Finalize` filled in (the round-1 interface uses it once per call).
- **The handle.** `okay_navmesh_create` allocates one `Mesh` with `okay.mem.Alloc`, stores `Build`'s result into it
  (`*p = value`) and returns its address as a `uint64_t`; `okay_navmesh_destroy` moves the `Mesh` out (so its lists
  are cleaned up when the function ends) and frees the block. `path`, `nearest` and `raycast` pass `ref *p` to the
  port; `polys`, `links` and `bounds` copy the finalized arrays out for the test. `create` refuses (returns 0) arrays
  `Finalize` would read out of range: a corner that names no vertex, a link from no polygon. A handle of 0 is a mesh
  with nothing on it.
- **Finalize.** Per polygon its bounds (start at 1e30 / -1e30, `std::min` / `std::max` over the four corners, NaN
  handled the same way) and centre (`+= v * 0.25`, in corner order); the links grouped by `from` with a counting sort,
  which is stable as `std::stable_sort` is (links of one polygon keep their order); `firstLink` / `linkCount`; the mesh
  bounds; the grid; the scratch sizes. The fields `Finalize` fills in are given rubbish in the test, so a port that
  read them would differ. The area sums for random points are not ported (random points are not).
- **Raycast.** From the start snapped onto the mesh, leave each rectangle by the side the line crosses first (the
  smallest crossing parameter of the sides it moves toward, `kEps` on the direction), clamp a negative parameter to 0,
  and go on through a link on that side (both ends within 1e-3 of it) whose span holds the crossing point (1e-3 to
  spare), nudged 1e-5 of the direction past it; stop at a side with no such link, when the end is inside the rectangle
  (with `kEps`), or after polygons + 2 steps. One difference by design: a link leading to no polygon makes the C++
  read past its array; the port stops there as at a wall (the test meshes have none).
- **Tests** (`navmesh_compare`): `Finalize` on 400 meshes (39,428 links), polygons, links and bounds byte for byte;
  10,000 paths through the handle and through the round-1 interface; 20,000 nearest-polygon queries through both;
  40,000 raycasts (random, along x, along z, of no length, ending up to 200 units off the mesh): the same answer, hit
  point bits and last polygon. 0 differences, debug and `--release`, as objects, as a shared library and as Windows
  code through the stand-ins. Mutations seen failing: the 1e-5 nudge made 1e-4, 4,275 raycasts; the clamp of a
  negative parameter dropped, 81 raycasts; the centre summed then scaled, 398 meshes.
- **Time** (`OKAY_INTEROP_TIMING=1`, best of 5, machine loaded by other builds): paths on the kept mesh 2.1x
  (`--release`) to 3.5x (debug) the C++ time (was 11.5x to 37x with the grid built per call), raycasts 1.7x to 2.6x,
  create (copy in, Finalize, grid, scratch) 7.2x to 8.2x the C++ copy-and-Finalize. The round-1 interface now copies
  the arrays into a `Mesh` per call, 22x to 33x. No other speed work was done.
- **Gap found:** no library type for one value on the heap that C owns through a handle (`Box<T>` has no way to give
  up its pointer and take it back); the port writes `Alloc`, `*p = value`, a move out and `Free` by hand.

**Written from** our own C++ (`NavMesh::Finalize`, `BuildGrid`, `Contains`, `Raycast` in `engine/src/AI/NavMesh.cpp`,
the same float operations in the same order and the same constants), the general counting sort, and plain geometry
(where a line crosses an axis-aligned rectangle's sides). Our own code. Possible IP conflicts: none found.

## 82. Language gaps from the ports: the `for` head, `~`, constant arrays, RoundEven, MinOrFirst (2026-12-06)

Five gaps the comparative ports (sections 59, 80, 81 and the animation port) ran into, closed in the native compiler
(`okayscript/native/`) and okay.math. Native programs on linux-x64, linux-arm64 and windows-x64; the script VM is not
changed (it already had `~`; it has no `for i in a..b`, constant arrays or these okay.math functions).

- **The head of `for i in a..b`.** `for i in 0..fx.LINES {` was read as the struct literal `fx.LINES { .. }` (a dotted
  name whose last part starts with a capital, then `{` on the same line), so the body became the literal's fields and
  the program failed to parse; `for i in 0..Color.Count {` (an enum's case count) failed the same way. The rule now:
  while the head is read, a `{` after an expression starts the body, not a struct literal (nor `with { .. }`); inside
  `( )` or `[ ]` deeper than the head, inside any block (a lambda's body) and in the arms of a `match` value,
  literals are read as usual (`ModuleParser.cpp`: `noStructAt_`, the head's bracket depth, cleared by `Block` and
  `MatchArms`). So a struct literal in the head goes
  in parentheses: `for i in 0..(Span { n = 4 }).n {`. Written without them, the body is the literal's braces and a `.`
  or `{` follows them on the same line; the parser then says so (OS1002, "the `{` after `P` starts the loop's body; a
  struct literal there goes in parentheses") instead of a bare syntax error. `if`, `while`, `switch`, `match` and
  `foreach` have their condition in parentheses in this grammar, so the question does not come up there; `when` takes
  build constants only. This is the rule Rust and Swift use for their unparenthesised heads. Every `.okay` file in the
  repository (1,199) was checked with the rule instrumented: none reaches it, so every existing program parses the same.
- **`~x` (bitwise not).** The lexer already had the token (`Tok::BitNot`, also in `selfhost/lexer.okay`); the parser
  now reads it with `-`, `!`, `*`, `&` (level 2). The checker takes every integer type and gives the operand's type
  (`~` of an `unsigned char` is an `unsigned char`: no promotion to `int` as in C); a type parameter needs
  `T: math.Integer` (OS2124); a float, `bool` (the message points to `!`), `char`, `string_view` or a SIMD vector (the
  message points to `Not()`) is OS2012. Constants fold (`~v` on 128 bits, cut to the type: the same bits as at run
  time; `const unsigned int ALL = ~0`), and the while-compiling interpreter already had it (section 57). Lowered as
  `x XOR -1` cut to the width (`Fit`), one instruction.
- **Constant arrays.** `const T[N] NAME = value` and `const T[] NAME = [a, b, ..]` at module level. The parser makes a
  module variable marked `constArray` (`GlobalDecl`); `T[]` takes N from the literal (an empty one, or a value that is
  not a literal, is OS2020: write `T[N]`, whose value may be a call run while compiling, section 57). It is laid out as
  any module variable with a starting value (data, not a copy per use), so indexing, `.length`, `foreach` and copying
  (`var t = NAME`) are what an array has. The checker refuses (OS2022, "`NAME` is a constant array: ...", ending "copy it
  into a variable to change the copy: `var t = NAME`") every way it could change: assignment of an item or the whole
  (also from another module, `tables.SEEDS[0] = 1`), `+=`, `++`, `ref` arguments, `ref var` locals, `foreach (ref ..)`,
  `&` (a pointer could write), lending it where a slice `T[]` is wanted and `NAME[a..b]` (a slice can change its
  items; there is no read-only slice type yet). One helper, `ConstArrayRoot`, walks fields and array items down to the
  name, so a field of an item (`kPoints[1].x = 0`) is caught too. Inside a function a constant array is OS2011 (declare
  it in the module). Not done: placing them in a read-only section (they are in `.data` like module variables; only
  `unsafe` pointer casts could write them), and lending them as a read-only view.
- **`math.RoundEven`.** IEEE 754-2019 roundToIntegralTiesToEven, on the bits as `Round` is: |x| >= 2^52 (and inf) is
  returned, a NaN as `x + x` (so a signaling NaN comes back quiet, as the standard and `nearbyint` do); |x| < 0.5 gives
  a zero of x's sign; 0.5 <= |x| < 1 gives a signed 0 for exactly 0.5 and 1 otherwise; otherwise the integer's lowest
  bit is `unit = 2^52 >> e` (for 1 <= |x| < 2 that is the exponent's lowest bit, which is 1 there, so the integer 1 is
  odd as it should be), the bits below it are the fraction, and the bits are cut and `unit` added when the fraction
  is above half, or exactly half with `unit` set (the carry into the exponent gives the next power of two). The float
  version rounds in double and converts back, exact because a float's halves and integers are doubles.
- **`math.MinOrFirst` / `MaxOrFirst`.** C++'s `std::min` / `std::max` exactly: `b < a ? b : a` and `a < b ? b : a`, on
  every `Ordered` type. When neither is smaller (equal values, two zeros of either sign, a NaN on either side) the
  answer is the first argument, so the order of the arguments matters. `Min`/`Max` (IEEE 754 minimumNumber /
  maximumNumber: a NaN counts as missing, -0 below +0, the same answer in either order) are unchanged. The names say
  what they do; `MinNum` was not used because IEEE 754-2008's minNum ignores NaNs (it is `Min`'s rule, not std::min's).
- **Tests.** `tests/run/for_range_qualified/` (another module's constants and struct type in the head, literals in
  parentheses, a call with a literal argument, a body without braces, literals and `with` in the body),
  `run/bit_not.okay` (every width signed and unsigned at run time, folded constants, `~a & b`, `~~x`, 2,001 values
  against `-x - 1` and `MAX - x`, a generic over `math.Integer`, a CRC-32 step against Python's `binascii.crc32`),
  `run/const_arrays/` (numbers, chars, bools, structs, `string_view`s, a public table read from another module, one
  computed while compiling, copies changed and lent as slices), `run/math_round_even.okay` (18 shown values: halves,
  one bit off them, 2^52 - 0.5, 1e300, zeros, infinities, NaN; then 200,000 random inputs, double and float, against the
  rule worked out with Floor and the distance to it), `run/math_min_or_first.okay` (NaN and zero orders, float,
  integers, text, a struct whose equal values differ in another field). All on the three targets (`build.sh --test`),
  plus `--release`. Bad programs: `for_head_struct_literal`, `for_head_struct_literal_body`, `bit_not_float`, `_bool`,
  `_char`, `_vector`, `_generic`, and `const_array_write`, `_step`, `_assign`, `_slice_arg`, `_slicing`, `_ref_arg`,
  `_ref_local`, `_address`, `_foreach_ref`, `_empty`, `_no_literal`, `_local`, `_wrong_count`, `_other_module/`.
  `tests/math/run_math.sh` has ids 28-30 (and 60-62 for float): `RoundEven` against `std::nearbyint`, which
  `math_ref` itself checks against the ties-to-even rule written separately on every record; `MinOrFirst`/`MaxOrFirst`
  against `std::min`/`std::max`; these three must match bit for bit (any difference fails, not only one over 1 ulp).
  The input generator gives the rounding functions halves k + 0.5 at every scale up to 2^53 and values one to two bits
  off them. 1,000,000 records each, linux-x64, 0 differences; `--quick` on linux-arm64 and windows-x64, 0 differences.
  A mutation (ties away from zero) fails 488 of 20,000 float records.
- **Docs.** Wiki: Language Reference (operators, the `for` row, declarations, constant arrays), Data Types and
  Variables (Constant arrays), Functions and Control Flow (the head rule), Standard Library Reference (RoundEven,
  MinOrFirst, MaxOrFirst, the exact list, the example), C++ migration guide (`~` without promotion, std::min/max,
  nearbyint, constexpr tables), and the stale "no `~`" lines (Home, FAQ, Common Errors, Scripts and Programs).
  Try it: `docs/try_it/okayscript-lang-gaps-2.md` with `examples/okayscript_native/language_gaps.okay`.

**Written from** the IEEE 754-2019 standard (roundToIntegralTiesToEven, minimumNumber, the quiet-NaN rule), the C++
standard's definitions of `std::min` and `std::max` (the comparison `b < a`, returning the first when false), the
binary64 and binary32 layouts, and our own parser and checker. The `for`-head rule is the general idea of keeping a
`{` for the body in an unparenthesised condition, written for our parser. No code was taken from another compiler or
library. Our own code. Possible IP conflicts: none found.

## 91. Gameplay port: inventory rules and combat maths (2026-12-06)

The fourth group of comparative ports (section 59, docs/status/okayscript_migration.md row "Gameplay (inventory,
combat)"): the engine's inventory rules and combat maths in OkayScript, beside the C++, which stays the engine's code.

- **First, one C++ text the engine and the test share.** The rules were mixed with engine calls (the item database,
  instance data, events, network notices, the scene). They moved, unchanged, into two headers that use only the
  standard library: `engine/include/okay/Inventory/InventoryLogic.hpp` (templates over any inventory type: Count,
  TotalWeight, WeightFit, CanAdd, AddRaw, RemoveRaw, Add, AddPartial, Remove, Exchange, and InventoryOps's Move,
  Split, QuickMove, Transfer, TransferAll, TransferMatching, SortByName, Drop, Craft, Wear, Repair) and
  `engine/include/okay/Combat/CombatLogic.hpp` (SaneDamage, the Health Stat's and Survival Stats' hit, healing,
  resistance, WeaponBook's clean-up and number checks, the Melee Attacker's swing, combo, damage and reach, the Ranged
  Weapon's magazine, reload and fire timing). `okay::Inventory`, `InventoryOps`, `ItemDatabase::StackLimit`,
  `HealthStat`, `SurvivalStats`, `WeaponBook`, `MeleeAttacker` and `RangedWeapon` call them with their own data; the
  events, network notices and scene walks stay where they were and happen at the same points. The comparison tests use
  the same templates on plain data, so what is compared is the engine's own text. The engine's own tests pass with the moved
  C++ (Release build, Linux): inventory core, ops, moves, durability, persist and craft, gameplay, use, equipment, grid
  inventory, NPC crafting, weapons, damage, survival and death lock (14 programs, 881 checks, 0 failures).
- **The ports.** `okayscript/engine/gameplay/inventory.okay` works on the caller's slot buffer through pointers (two
  bags may be the same buffer, as in the C++), with items and instance data as numbers and their facts in tables (stack
  size, weight, definition or none, display-name rank; empty, unique, stacks at all). `combat.okay` is plain functions
  on small structs laid out as CombatLogic.hpp's. Both were written from the C++ above: the same tests in the same
  order, the same IEEE 754 single-precision operations, std::max/min and Mathf::Max/Min kept apart (they differ for NaN
  and signed zero), and wrapping adds (`+%=`) where the C++ sums can pass INT_MAX.
- **Results.** `tests/okayscript_compare/interop/inventory_compare.cpp`: 64,256 cases (every operation on random bags
  with random item and data facts: full bags, weight limits at the edge, counts near INT_MAX, zero and negative counts
  and amounts, bad slots, moves inside one bag), bags compared slot for slot with the events they fired: 0
  differences. `combat_compare.cpp`: 254,000 cases and call sequences with NaN, infinities, signed zeros and edges on
  the cone and box: 0 differences, floats bit for bit (a NaN's sign is not compared). Both run on linux-x64, as a
  shared library and as windows-x64 code through the stand-ins. Changing one comparison in either port makes the tests
  fail (checked by hand for eleven such changes).
- **Speed** (measured, not worked on): through the C boundary against inlined C++, `--release`, a loaded machine:
  inventory move + shift-click + sort 2.7x the C++ time, a hit's damage 1.9x, the reach test 3.2x.
- **Language gaps found** (not worked around in the compiler; each has a workaround here):
  1. `List.SortBy` is not stable, and there is no stable sort. SortByName needs std::stable_sort's order: the port sorts
     by (name rank, first place).
  2. A call that changes a `List` cannot read that list in its arguments: `split.Push(Sorted { order =
     split.Length() as long })` is OS2049. The port reads the length first.
  3. No C++ `std::string` or `std::vector` at the C boundary: the engine's item ids and instance data have to become
     numbers and its slots a plain buffer before an OkayScript inventory can run in the engine.
  4. No bit-exact C library `cosf`: `okay.math`'s Cos is our own and can differ in the last bit, so the cone's cosine
     is computed by the caller (as in the C++, once per test).
- **C++ problems found and kept** (the port does the same, so the engine does not change): QuickMove, TransferAll,
  TransferMatching and Craft add counts in `int` and can pass INT_MAX (undefined in C++; wraps in practice, and
  QuickMove then reports "no room" after moving items); SortByName splits every packed stack by its stack size before
  it checks the room, so a stack of two billion with a stack size of 1 builds two billion slots (the test keeps its
  counts below 5000).
- **Not done:** the grid bag (GridInventory, the grid moves, ToGrid and FromGrid), Use (it walks the scene), loot
  tables, recipes, equipment, weapon file reading and writing; running the OkayScript side in the engine (a CMake
  switch like `OKAY_OKAYSCRIPT_INPUT`); a Windows run.

## 86. Comparative ports: Core text helpers and the CSS colour reader (2026-12-06)

The first pieces of the "Core" row (`docs/status/okayscript_migration.md`), ported the way of sections 59 and 80:
written again in OkayScript beside the C++, linked into one C++ test program with the C++ original, run on the same
inputs. The engine keeps running its C++; nothing calls the OkayScript copies yet. These are the pure parts first:
they take plain bytes and give plain bytes or numbers.

| Port (`okayscript/engine/core/`) | C++ original | Test (`tests/okayscript_compare/interop/`) | What is compared |
|---|---|---|---|
| `text_util.okay` (C interface `text_util_c.okay`) | `okay::str` (`Core/StringUtil.hpp`: `LowerAscii`, `UpperAscii`, `LowerAsciiChar`, `XmlEscape`, `EqualsNoCaseAscii`, `Trim`, `SkipSpacesTabs`, `ForEachKeyValueLine`, `SplitTrimmed`, `SplitExact`, `HexDigitValue`), `okay::pathsafety` (`Core/PathSafety.hpp`: `Check` in its three modes, `Describe`, `IsSafeRelative`), `StringId::HashOf` and the `#hex` name of an id never interned (`Core/StringId.hpp`, `StringId.cpp`) | `text_util_compare` (includes `StringId.cpp`) | every byte for the one-character helpers; 20,000 generated texts, 20,000 settings-like texts, 20,000 path-like names (device names, `..`, drive letters, bad characters, trailing dots and spaces, NUL, near and over 240 bytes), 20,000 case-varied pairs, 20,000 ids; the repository: 15 files whole, each of their lines and words (169,876 inputs today), and the relative paths of every file under `docs`, `engine/include`, `okayscript/okay`, `examples` and `tests/data` with `/` and `\` (5,628 today): the same bytes, lengths and answers |
| `css_color.okay` (C interface `css_color_c.okay`) | `okay::csscolor::Parse` (`Core/CssColor.hpp`; the browser's CSS and the SVG reader call it) | `css_color_compare` | 100,000 generated colours (`#hex` of every length, `rgb()`/`rgba()`/`hsl()`/`hsla()` with numbers in many forms: exponents, `inf`, `nan`, hex, huge, tiny, signs; units `%`, `deg` and wrong ones; every separator; missing or extra brackets; the 147 names in mixed case), 100,000 of them damaged (characters changed, added or removed), 100,000 random byte strings, every name four ways; the repository: every declaration value and word of the HTML pages in `tests/data/browser_pages` and five more files, each also damaged (29,668 today): the same true/false and four bytes, and on false the colour left as it was |

- **Text as bytes.** The C++ takes `std::string`, which may hold any bytes. The ports take `unsigned char[]` and write
  into `string`, so no text has to be valid UTF-8 (a `string_view` may need to be). A caller holding a `string_view`
  copies it into a `List<unsigned char>` (the demo's `Bytes`): there is no checked byte view of a text on main yet.
- **ForEachKeyValueLine** gives each line to a callback; the port returns a `List<KeyValue>`, because a slice cannot be
  a parameter of a function type (OS2011). Same lines in the same order.
- **Numbers in colours.** The C++ reads a number with `strtod` after checking it starts with a digit or a '.', and
  refuses one with an 'x' in it. The port finds the same decimal prefix (digits, one '.', an exponent only when a digit
  follows `e`) and reads it with okay.text's `ParseF64Status`, which rounds correctly as glibc's and Microsoft's strtod
  do; overflow is refused (not finite), underflow kept (as strtod returns a tiny or zero value). `lround` is
  `math.Round` (half away from zero) after the same float clamp.
- **A C++ bug found and fixed.** `NumberWithUnit` took the unit with `std::string(stop)`, which ends at a NUL byte,
  so `rgb(10\0px, 0, 0)` was read as `rgb(10, 0, 0)` with the rest of the word ignored. The unit is now the whole
  rest of the word (`word.substr(stop - start)`), so a NUL makes it no colour. `tests/test_css_color.cpp` failed on
  this before (4 of 11 checks) and passes now; the comparison found it (318 generated and 196 damaged colours
  differed before the fix, 0 after).
- **Planted bugs** (each changed in the port, seen failing, put back): `\r` not counted as white space
  (`IsSpace` ending at 12): 7,187 + 14,453 texts; the `\r` before a line end kept: 558 + 2,772; the FNV prime off by 2: almost
  every text, line and path; `COM0` counted as a device: 235 paths; rounding by `+ 0.49` instead of `lround`: 114 + 49
  colours and 9 repository values; the number clamp at 1e6 instead of 1e7: 1 colour. One change was not seen and
  cannot be: `t <= 0.5` for `t < 0.5` in the hue step gives the same byte (both branches give `hi` there).
- **Time** (loaded machine, best of 5; ns per byte or per call; ratio = OkayScript / C++): `--release`: `XmlEscape`
  0.99x, `StringId` hash 1.00x, `SplitExact` 3.3x (one string per piece on both sides; the port's pieces go through
  the C interface's length-prefixed buffer), `LowerAscii` 3.8x (g++ makes the C++ loop vector code; OkayScript has no
  SIMD for it yet, the gap of the PNG-filter row), `Parse` 1.4x. Debug objects: 1.0x to 5.2x, `Parse` 2.8x. The ports
  copy runs of bytes with okay.text's `AppendBytes` and change case in place, which took `LowerAscii` from 5.3x to 3.8x.
- **Repository inputs.** These compares are the first that read repository files. `run_interop.sh` now exports
  `OKAY_INTEROP_ROOT` (the programs fall back to `../../..`, the runner's working folder being
  `okayscript/native/tests`); `compare_util.hpp` has `ReadRepoFile` and `ReportRepo`, whose line has no count (it
  changes with the repository) but fails when fewer than a minimum were compared or a file cannot be read; with
  `OKAY_INTEROP_TIMING=1` the counts go to standard error.
- **Not ported (not pure):** `StaysInside` (the file system), StringId's interning table (a lock and a global map).
- **Demo:** `examples/okayscript_core/text_demo.okay` (the release copies `text_util.okay` and `css_color.okay` into
  `engine/core` beside it, where `import engine.core.text_util` finds them; `scripts/build-windows-dist.sh`; `shipped_examples.sh` builds it the same way, debug, `--release` and as Windows
  code through the stand-ins, and checks `text_demo.out`).

**Written from** our own C++ (`StringUtil.hpp`, `PathSafety.hpp`, `StringId.hpp`/`.cpp`, `CssColor.hpp`: the same
steps and the same float operations in the same order), the FNV-1a description (offset basis 14695981039346656037,
prime 1099511628211), the CSS Color Module Level 4 specification (hex forms, the colour functions, HSL to RGB, the named
colours) and the C standard's description of `strtod`. Our own code. Possible IP conflicts: none found.

## 84. Comparative ports: the streaming cell grid, LOD choice and the mip budget (2026-12-06)

(Numbers 82 and 83 are left to the gameplay and animation ports on their branches.) The first pieces of "Streaming and
optimization" (`docs/status/okayscript_migration.md`), ported the way of sections 59 and 80: written again in OkayScript
beside the C++, linked into one C++ test program with the C++ original, run on the same inputs. The engine keeps
running its C++; nothing calls the OkayScript copies yet.

| Port (`okayscript/engine/stream/`) | C++ original | What is compared (`stream_compare`) |
|---|---|---|
| `streaming_grid.okay` (C interface `streaming_grid_c.okay`) | all of `okay::optimize::StreamingGrid` (`Optimize/StreamingGrid.cpp`) | `CellOf`, `DistanceToCell`, `Reach`, `Priority` on 200,000 random cases; 400 worlds of 200 frames run on both sides at once: every frame's three lists and six counts, every hook call in order, the loaded and loading cells, the resident cost's bits, states, failure counts |
| `lod.okay` (C interface `lod_c.okay`) | `LodGroup.cpp` but `MakeLodGroup`, with `LodScreenHeightFor` and `LodDistanceFor` (`MeshSimplify.cpp`) | `Valid`, `FovHeightPx`, the screen heights, `SelectLod`, `SelectLodByHeight`, `LodSwitchDistance` on 40,000 random groups (valid and broken) x 4; 2,000 walks of 200 frames feeding the state back; 60,000 `SelectLodByDistance` cases |
| `mip_budget.okay` (C interface `mip_budget_c.okay`) | all of `MipBudget.cpp` | `FullMipCount`, `MipChainBytes`, `DesiredMip` on 100,000 textures; 20,000 `PlanMips` runs (up to 48 textures, copies of a few to force equal scores, budgets from none to far too small): every choice and total |

- **Ordered containers.** The C++ grid keeps its cells in a `std::map` and its loading and loaded cells in a `std::set`,
  both ordered by (x, y, z); the port keeps two Lists sorted the same way and searched by halves. So every walk over
  them, every float sum (`ResidentCost` adds in that order) and every hook call comes in the C++'s order. The three
  sorts of `Update` all end on the coordinate, so their order is total and any sort algorithm gives it.
- **The hooks.** `StreamingHooks` (four optional `std::function`s) became an interface, `streaming_grid.Hooks`, and
  `Update` and `UnregisterCell` take `ref H hooks` with `H: Hooks`; a missing hook is a method that does what the C++
  does without it (`NoHooks`). The C interface keeps one C function pointer, called with which hook it is, and a bit
  mask of the hooks the world has (there is no null test for a C function pointer, section 41). In the test both
  sides' hooks are the same C++ function writing into its own log and answering from a hash of the call and the
  frame, so a refused load or a kept cell happens at the same call on both sides, and the logs must be equal.
- **The mip heap.** The C++ demotes from a `std::priority_queue` of (score, index), the smallest score first, the
  smaller index on a tie. A texture has at most one entry at a time, so all entries differ and every correct heap pops
  the same sequence; the port's binary heap keeps that order. Textures copied within one plan give equal scores, so
  the tie rule is tested (reversing it changes 1,218 of 20,000 plans).
- **The C library's tanf and log2f.** The C++ calls `std::tan` and `std::log2` on floats; glibc 2.39's `tanf` is one
  unit off in its last bit for about 5% of view angles (measured: 53,995 of 1,000,000 fields of view between 20 and
  120 degrees), while `math.Tan` and `math.Log2` compute in double and round once. The test includes the engine's
  `.cpp` files with `std::tan` and `std::log2` sent through a switch that calls the C library unless
  `g_roundedLibm` is set; a differing answer is run again with the switch set and must then equal OkayScript's exactly.
  28,039 LOD answers needed that, none of the mips; the count goes to standard error only with
  `OKAY_INTEROP_TIMING=1`, since it depends on the C library.
- **Results.** 0 differences on every line, as objects and as a shared library, debug and `--release`, and as Windows
  code through the stand-ins. Mutations seen failing: the wanted cells' tie order 370 of 400 worlds, eviction's strict
  `>` made `>=` 54 worlds, the LOD hysteresis `>=` made `>` 1,167 groups, the mip heap's tie order 1,218 plans.
- **Time** (`OKAY_INTEROP_TIMING=1`, best of 5, a machine loaded by other builds): one update of a 64 x 64 world with a
  circling viewer 2.9x (`--release`) to 5.2x (debug) the C++ time; `PlanMips` of 500 textures 2.1x to 6.8x. No speed
  work was done.
- **The example.** `examples/okayscript_stream/stream_demo.okay` (shipped; the release copies the three ports beside it,
  `scripts/build-windows-dist.sh`) streams a 9 x 9 world with hooks that print, picks LOD levels at seven distances and
  in distance mode with hysteresis, and plans three textures' mips; `okayscript/native/tests/shipped_examples.sh`
  checks its output (`stream_demo.out`), debug, `--release` and Windows code through the stand-ins.
- **Language gaps found** (listed in the tracker row): a lambda inside a generic function with an interface
  constraint is not emitted (`function F<H: Hooks>(..) { l.SortBy((a, b) => ..) }` stops at "missing symbol
  F<H>.lambda"; without the constraint it works), so `Update` sorts with named functions; no ordered map or set in the
  library; no null test for C function pointers; no priority queue (again, as in section 80); C-library float
  functions cannot be matched bit for bit.

**Written from** our own C++ (the functions named above: the same float operations in the same order, the same
constants, the same order of hook calls), plain geometry (the distance from a point to an axis-aligned box, an object's
height on screen under a perspective view), binary search over a sorted list, and the general binary min-heap. Our own
code. Possible IP conflicts: none found.
## 87. Comparative ports: JSON, tolerant floats and the command line (2026-12-06)

The second round of the "Core" row, ported the way of section 86: written again in OkayScript beside the C++,
linked into one C++ test program with the C++ original, run on the same inputs. The engine keeps its C++.

| Port (`okayscript/engine/core/`) | C++ original | Test (`tests/okayscript_compare/interop/`) | What is compared |
|---|---|---|---|
| `json.okay` (C interface `json_c.okay`) | `okay::json` (`Core/Json.hpp`: `Parse` with its limits, `Write`, `Escape`, `AsIndex`) | `json_compare` | 30,000 generated documents (every value kind, escapes, surrogate pairs, numbers in every form, deep and wide), 30,000 damaged, 30,000 random byte strings, 2,000 deeply nested texts around the depth limit, 200,000 numbers written (random bits, whole numbers, powers of two, ties, subnormals) and read back with `AsIndex`, 30,000 texts escaped, and every `.json` file in the repository read three ways (as is, with a small limit, damaged; 78 files today, at least 60 required): the same result or the same error text and byte, a dump of the whole value with each number's bits, and the same written text |
| `tolerant_numbers.okay` (C interface `tolerant_numbers_c.okay`) | `okay::ParseTolerantFloat` (`Core/TolerantNumbers.cpp`: `std::istream >> float` in the C locale, plus `nan`/`inf` words) | `tolerant_numbers_compare` (includes `TolerantNumbers.cpp`) | 100,000 generated texts (numbers, signs, the words in any case and with payloads, white space and text around them), 100,000 damaged, 100,000 random byte strings: the same true/false and float bits (NaN too); and okay.text's new `ParseF32Status` against the C library's `strtof`: 100,000 decimals, 100,000 halfway points between neighbouring floats written out exactly (and just above and below), 99,625 floats written with 9 digits: the same bits and the same out-of-range answer |
| `command_line.okay` (C interface `command_line_c.okay`) | `okay::CommandLine` (`Core/CommandLine.hpp`/`.cpp`: flags, values, optional values, short names, unknown options, every getter, `Usage`; `ParseIntStrict`, `ParseFloatStrict`) | `command_line_compare` (includes `CommandLine.cpp`) | 30,000 generated declarations and argument lists (each argument's bytes, `--`, `-x`, `--name=value`, repeats, unknown options) with every getter's answer and the usage text dumped; 200,000 whole texts read by `strtol`/`strtod` (signs, white space, hex, hex floats with `p`, `inf`, `nan`, overflow, subnormals, NUL inside); 15 command lines like the player's |

- **What the C++ number rules turned out to be.** `std::to_chars(double)` (the JSON writer) writes the shortest
  digits that read back; it picks fixed or scientific (`d.ddde+XX`, at least two exponent digits) by length and fixed
  on a tie; a whole number in fixed form gets its exact integer digits (`1e+21` is shorter, but `123456789012345680000`
  is written in full when it wins); when two shortest texts are equally close it takes the even last digit, but only
  if the lower one still reads back (at a power of two the lower gap is half as wide). The port uses okay.core's
  `ShortestDigits`, an exact big-integer tie test (`IsTie`), and `AppendExactWhole`; a cheap test (the tie can only
  happen when the value's power of two cancels exactly) keeps the slow test off almost every number.
  `std::from_chars(double)` (the reader) refuses overflow and a number with a nonzero digit that comes out as 0, and
  accepts subnormal results; the port reads with `ParseF64Status` and applies the same two rules.
- **libstdc++'s `istream >> float`** collects characters first (digits, one '.', an 'e' only after a mantissa digit,
  then an optional sign), reads them with `strtof`, and fails if `strtof` stops early or gives infinity. The port does
  the same with the new `ParseF32Status`.
- **Library feature used: `text.ParseF32Status(string_view, ref float) -> int`** (okay.text, section 89). This
  round was first written with its own copy (a double read, then an exact big-integer test of the halfway point); when
  it was combined with the section 89 branch the copy was deleted and the ports use section 89's one-rounding reader.
  Test `okayscript/native/tests/run/parse_f32.okay` (13 cases, checked against glibc) still runs against it, with the
  300,000 strtof inputs above.
- **Negative zero and NaN signs.** The C++ negates a float with unary minus, which flips the sign bit. `0.0 - v` loses
  `-0` and a NaN's sign, so the port flips the bit (`Negated`).
- **A C++ bug found and fixed.** `ParseIntStrict` and `ParseFloatStrict` checked `*end == '\0'`, so a value with a
  NUL inside (`--width 5<NUL>x`) was read as 5 with the rest ignored. They now check that `end` is the end of the
  whole string. A NUL can reach these from a response file or a launcher passing bytes through. New test
  `tests/test_command_line_strict.cpp`: 4 of 8 checks failed before, 8 of 8 pass now. This is the same kind of bug as
  section 86's CSS colour fix: a C function that stops at NUL given a `std::string` that may hold one.
- **Windows run (2026-12-07): the C++ read numbers differently on Windows.** The first run on the Windows runner
  (PR #1630) found two things the C library decided, not our code. `long` is 32 bits on Windows, so `ParseIntStrict`
  refused 2147483648 there (the getters' int range check hid it). And MinGW's `strtod` (mingw-w64's own: libstdc++
  turns on `__USE_MINGW_ANSI_STDIO`) gives no ERANGE for a hexadecimal subnormal such as `-0xb8b596ecbC733A0Fp-1098`,
  which glibc refuses; the C standard leaves that to each library (7.22.1.3p10). Now `ParseIntStrict` reads a 64-bit
  `long long` with `strtoll`, and `ParseFloatStrict` judges the range from the value: refused are a NaN, an infinity
  from a finite text, any subnormal result (exact ones too, which glibc accepted) and a nonzero text that rounds to
  zero. The port's `InRange` is the same rule. A Linux model of the Windows behaviour (`long` cut to 32 bits, ERANGE
  dropped for hex subnormals) gave 25 of 25 command-line differences and 3,931 against Windows' 3,895 number
  differences (the 36 are hex subnormals mingw-w64 does refuse; not worked out further, the rule no longer depends on
  it). `test_command_line_strict` pins the cases: 4 checks fail on that model before the fix, 1 on glibc (the exact
  subnormal), all pass after. The tolerant float test also met a wrong answer in MinGW's `strtof` (2^-126 without
  ERANGE for 54 long texts at halfway points between tiny subnormals): `tolerant_numbers_compare` now checks
  OkayScript against strtod's pair of floats where the C library's `strtof` falls outside it, and prints that count
  (`tolerant_numbers_compare.windows-x64.out`). The engine's own `ParseTolerantFloat` reads through libstdc++'s
  stream reader, which calls the same `strtof`, so it likely misreads those texts on Windows too (not seen in its own
  compare, whose inputs are short; `docs/status/UNFINISHED.md`).
- **Bytes, not text.** Arguments and JSON input may hold any bytes. The ports never cut a `string_view` at a byte that
  may be inside a character (that panics); they copy byte ranges (`Sub`, `AppendBytes`).
- **Planted bugs** (each changed in the port, seen failing, put back): JSON depth limit one higher: 245 + 191 + 801
  inputs; fixed-versus-scientific tie taken the other way: 80 + 35 + 1,586; tie to even off: 1 + 82; the lone low
  surrogate check removed: 1,060 + 971; tolerant reader's white space without `\r`: 3,530 + 1,807 + 1; command line's
  dash rule for optional values: 2; the subnormal edge of hex floats moved: 23; hex float rounding always up: 342.
  One planted change (dropping a `!sci` test in the tolerant reader) gives the same answers on every input: the
  condition it guards cannot happen there.
- **Time** (`--release`, loaded machine, OkayScript / C++): JSON read, dump and write 5.3x; writing numbers 2.2-3.5x
  (18x before the cheap tie filter); tolerant float 2.0x; command line parse and getters 3.0x.
- **Counts are the same on every platform.** Every generated input comes from the fixed-seed `InputRandom`, and the
  repository line prints no count (it changes with the repository, and the Windows job has no checkout; it has
  `json_compare.windows-x64.out`).
- **Demo:** `examples/okayscript_core/config_demo.okay` reads a JSON settings document and writes it indented, shows
  four error messages, reads six tolerant floats, and parses a player-like command line and prints its usage text.
  The release copies the five port files into `examples/okayscript_core/engine/core`; `shipped_examples.sh` builds
  both demos debug, `--release` and as Windows code through the stand-ins (6 of 6).
- **Not done in this round:** `LocTable`, the countdown and tween timers, time and number formatting. Save-file and
  asset encoding belong to another port branch (`claude2/okayscript-port-core-assets`).

**Written from** our own C++ (`Json.hpp`, `TolerantNumbers.cpp`, `CommandLine.hpp`/`.cpp`: the same steps in the same
order), RFC 8259 (JSON), the C++ standard's description of `to_chars`/`from_chars` (shortest round trip, the
fixed/scientific choice), the C standard's description of `strtof`, `strtod` and `strtol` (including hex floats with a
binary exponent), and IEEE 754 binary32/binary64 rounding (round half to even). The tie rules were worked out with
tests against the C++ library, not taken from its code. Our own code. Possible IP conflicts: none found.

## 88. Comparative port: the Countdown and Cooldown timers (2026-12-06)

| Port (`okayscript/engine/core/`) | C++ original | Test (`tests/okayscript_compare/interop/`) | What is compared |
|---|---|---|---|
| `countdown.okay` (C interface `countdown_c.okay`) | `okay::Countdown` and `okay::Cooldown` (`Core/Countdown.hpp`: start, restart, stop, pause, resume, extend, tick, consume, use, trigger, reset, reduce, every getter, Save and Load) | `countdown_compare` | 30,000 generated lists of up to 40 operations on one countdown and one cooldown, with every kind of number (0, -0, frames at 30/60/144 fps, huge, past the cap, subnormal, infinities, NaNs, any bits), saves with any fields missing and any state number, unknown operations and arguments cut short; 20 long runs (3,000 ticks each at five frame rates, countdowns of 0.25 s to a week, a cooldown held down): after every operation, every answer and the saved fields, floats as bits |

- **Same bits.** The C++ keeps time in `double` and reads and writes `float` (a float cannot take a frame off a long
  timer). The port keeps the same fields and puts every cast where the C++ has one, so each answer has the same bits.
- **Saves.** The C++ `Save`/`Load` are templates over the save framework's writer and reader (`Core/SaveFramework.hpp`,
  ported on `claude2/okayscript-port-core-assets`). Here `Save` returns a `Saved` record of the same fields and `Load`
  takes one, with a flag per field (a field an older save never wrote leaves the timer as it was). The test's C++
  side gives the real `Save`/`Load` a small writer and reader over the same record.
- **Planted bugs** (each seen failing, then put back): the cooldown keeping an old frame's credit: 1,310 lists; a
  loaded countdown paused while not running: 3,923; `Extend` not lengthening the duration: 4,660; a tick of 0 or -0
  counted: 549; reaching 0 exactly not finishing: 3,536.
- **Demo:** `examples/okayscript_core/timers_demo.okay` (a fuse, a jump buffer, held fire at 30, 60 and 144 fps giving
  40 shots in 10 s each, a day-long countdown keeping time, bad numbers, a save and load). The release copies
  `countdown.okay` beside it; `shipped_examples.sh` now builds the three core demos three ways each (9 of 9).
- **Not ported:** `Tween.hpp` (`okay::Tweener`): it is tied to the scene (game objects, the tween manager, shared
  pointers, callbacks, the property system) and is not a pure part; it waits for those.

**Written from** our own C++ (`Countdown.hpp`: the same steps and the same float and double operations in the same
order). Our own code. Possible IP conflicts: none found.
## 89. Library: float text as C writes and reads it, byte views, C exports in imported modules (2026-12-06)

Language and library parts that the ports of C++ readers and writers needed (owner direction: "if you see you're
missing something that is needed to port, add it"). Each was added with tests, not worked around in a port.

- **`ParseF32Status` and `ParseF32`** (okay.text): the nearest float to a decimal text, read in one rounding from its
  exact value as C's `strtof` does (reading a double and then rounding it to a float can land on the other side of a
  halfway point). Status 0 (in range), 1 (not a number, the value unchanged), 2 (out of range, as `strtof`'s ERANGE:
  an infinity, or below the smallest normal float and not exact). Written from IEEE 754's rounding rule and the C
  standard's description of `strtof` (7.22.1.3), on the same exact quotient as `ParseF64Status`.
- **`string.AppendGeneral(v, precision)`**: `printf("%.*g", precision, v)`, rounded from v's exact binary value
  (ties to even), with C's choice between the plain and the exponent form, the trailing zeros removed, and glibc's
  words for NaN and the infinities. `"%.9g"` of a float reads back as the same float.
- **`ByteRange(s, a, b)`**: bytes a..b of a text as a view, also inside broken UTF-8 (`s[a..b]` asks for both ends to
  start a character, which a byte-oriented reader cannot promise).
- **A module with `export "C"` functions can be imported by a program on every target.** In a program the exports
  are plain functions with no C symbol; in an object they are the C entry points (`okayscript/native/src/Check.cpp`).
- Tests: `interop/float_text` (against the C library: 200,000 texts read and 200,000 floats written), `run/float_text_f32` (fixed
  cases, 5,000 round trips: 100,000 passed the arm64 simulator's step limit), `run/byte_range`,
  `run/m_export_in_module`.

## 90. Comparative ports: the save-file text and the asset import settings (2026-12-06)

The first ports of Core's asset and save layer (owner direction: "port the core engine first"; tracker row "Core:
assets and saves"). The C++ stays the engine's code; nothing in the engine calls the ports yet.

- **First, one C++ text the engine and the test share.** SaveFile's reader and writer were in an anonymous namespace
  inside `engine/src/Core/SaveFile.cpp`. They are now `okay::savefmt::ParseSaveText(raw, out, why)` and
  `okay::savefmt::SaveText(map)` (declared in `SaveData.hpp`), and `SaveFile::Save` and the file reader call them, so
  the bytes on the disk are unchanged. They stayed in `SaveFile.cpp` because `tools/okaycodegen/tests/same_bytes.sh`
  compiles that file with `test_backup.cpp`. A new block in `tests/test_savedata.cpp` ("The save text without a file")
  checks them without a disk.
- **`okayscript/engine/core/cxx_stream.okay`**: reading words and numbers as `std::istringstream >> x` does in the
  "C" locale (GCC's library): skip white space; gather a number byte by byte (a sign, leading zeros collapsed, one
  point, an exponent only after a digit); then convert all of the gathered text (`strtof`/`strtod` through
  `ParseF32Status`/`ParseF64Status`, too large fails, too small is read; integers in base 10, too large fails, a
  negative `size_t` wraps). Once a read fails, every later read fails. Written from the C++ standard's description of
  `num_get` and checked by the comparisons that use it.
- **`save_text.okay`**: the save file's text. The line helpers (Escape, Unescape, FindSeparator), the number texts
  (FormatFloat, TryParseFloat, ParseInt: `strtoll` and, for a float's text, a stream read of the whole text, with
  `strtod`'s ERANGE making the result clamp), the checksum (FNV-1a 64 and 16 hex digits), the text `Save` writes
  (`okaysave 3`, keys in byte order, `#end`, `#sum`), the reader for formats 3, 2, 1 and none with every refusal
  message, and the typed values of a store (`type:payload` for float, int, bool, string, Vec3).
- **`import_settings.okay`**: asset kinds (names, the extension table, paths with `/` and `\`), and an asset's
  import settings: FromPairs (bad values take the default with a note, unknown keys kept in byte order, ranges
  clamped), ToPairs, Describe, Fingerprint, SameAs, the layout versions (Migrate from v1 for textures and audio,
  AcceptOlderKeys for old names in a current block, a newer layout read best effort). `strtol` is followed to the
  letter, including that the C++ sees a text only up to its first 0 byte; `std::min`/`std::max` are written as the
  C++ library defines them, because that decides what a -0 becomes.
- **Results.** `tests/okayscript_compare/interop/save_text_compare.cpp`: 147,000 cases (40,000 escapes and checksums,
  60,000 numbers, 6,000 stores with every Get and the written text, then reading 2,000 written files, 3,000 files in
  the older formats, 12,000 damaged copies and 12,000 random texts: the same answer, the same refusal message, the
  same keys and values), 0 differences. `import_settings_compare.cpp`: 100,029 cases (kinds, extensions and paths;
  40,000 FromPairs of random blocks of every kind and version with 10,000 read back from their own ToPairs; 30,000
  Migrate and AcceptOlderKeys; 10,000 SameAs), every field compared, floats by their bits, 0 differences. Both pass
  on linux-x64, as a shared library, as windows-x64 code through the stand-ins and with `--release`. Planted bugs:
  every change that alters behaviour was caught (save text 11 of 11, import settings 15 of 15). Five more changes
  were not caught and turned out not to change anything: the NaN check after a stream read (a stream never reads
  a NaN), the clamp at exactly 2147483647.0, the sign test of a clamped value (never 0), and the end-of-name test of
  an extension.
- **Second step: data assets and the meta block reader.** `data_asset.okay` ports okay::DataAsset's fields and text
  (the `.okaydata` files: Has, GetString, GetNumber, GetInt, GetBool, TryGetNumber, Set, Remove, the text Save writes
  and the text Load reads, both formats, a byte order mark, `\r` line ends). Before it, the C++ got
  `DataAsset::ToText` and `DataAsset::FromText` (Save and Load call them; the file bytes and what is read are
  unchanged), and ImportSidecar.cpp's block reader moved into ImportSettings.cpp as the public `ParseMetaBlock` (the
  sidecar reads the file into a text and calls it), ported into `import_settings.okay`. New blocks in
  `tests/test_dataasset.cpp` and `tests/test_import_settings_real.cpp` check both without files. GetNumber needed C's
  `strtod` on the start of a text (section 94). `data_asset_compare.cpp`: 70,000 cases (20,000 assets built by random
  Set and Remove with every getter on present and missing keys, 10,000 ToText and read back, 20,000 hand-written texts,
  20,000 damaged texts), 0 differences; `import_settings_compare.cpp` adds 30,000 `.okaymeta` texts through
  ParseMetaBlock, 0 differences. Planted bugs: every change that alters behaviour was caught (DataAsset 10 of 10; two
  more changed nothing). The C++'s own ToText then FromText gave the same fields back on all 10,000 random assets.
- **Demo.** `examples/okayscript_core/assets_demo.okay` writes a save, reads it back, refuses a hand-edited copy,
  reads an old format 1 file, names asset kinds by path and reads three import-settings blocks (a v1 upgrade, a bad
  value, a newer layout). The release puts the three port files in `engine\core` beside it
  (`scripts/build-windows-dist.sh`); `okayscript/native/tests/shipped_examples.sh` builds that layout three ways.
- **C++ behaviour found and kept** (the port does the same, because files on disk depend on it):
  1. The save checksum starts FNV-1a from 1469598103934665603, not FNV's published offset basis
     14695981039346656037 (a digit is missing). Every `okaysave 3` file already written carries sums made that way.
  2. ImportSettings' FloatText takes the fewest `%g` digits that read back, so 60 is written `6e+01` and 100 `1e+02`
     in a `.okaymeta` file and in fingerprints. Its comment says the aim is readable files. Changing it would change
     every fingerprint and cause reimports, so it is left for the owner.
  3. `ParseInt` in ImportSettings accepts a value that starts with a 0 byte as 0 (strtol sees an empty C string).
  4. ImportSettings' ParseInt/ParseFloat/FloatText and SaveData's ParseInt are separate copies with different rules
     (strtol clamped to 1e9 against strtoll then a stream read clamped to int).
  5. `ReadTextureSettings` (engine/src/Render/TextureAsset.cpp) reads the same `.okaymeta` lines with its own loop and
     slightly different rules: `importer texturex` also counts as the texture block (only the first 7 letters are
     compared, in their case), a tab does not end a key, and blanks before a value are kept. Not changed here (it is
     the renderer's); one reader (ParseMetaBlock) would end the difference.
- **Language notes** (each had a workaround; none was needed badly enough to add): a struct of strings has no
  automatic `Copy`, so `List<Pair>.Copy()` needs a hand-written one; a global array's length must be written
  (`string_view[45]`) and kept in step with its items by hand.
- **Not done:** SaveFile's disk side (atomic writes, backups, Load/Save), DataAsset's files and cache, the sidecar
  file cache, the asset database, SaveGame and GameSaves; a CMake switch to run the ports in the engine; real Windows and arm64 runs
  (they run in `okaycodegen-run`).

## 94. Library: C's strtod on the start of a text (2026-12-06)

`ReadF64Prefix(s, ref out, ref status) -> bytes used` in okay.text, for the DataAsset port (section 90), whose C++
reads numbers with `strtod`: "12abc" is 12, "0x1p4" is 16, "inf" and "nan(7)" are words it knows, and nothing at all is
0 with no bytes used. Written from the C standard's description of strtod (7.22.1.3) and IEEE 754's rounding rule:
white space first, an optional sign, then the longest of: a decimal number (exponent only when digits follow the `e`;
the value through ParseF64Status), `inf`/`infinity`, `nan` with an optional `(letters, digits, _)`, or a hexadecimal
number (`0x` with hex digits and an optional point, then an optional `p` exponent with digits; the first 15
significant hex digits kept and the rest folded into one "more" bit, which is enough to round to 53 bits, to nearest
with ties to even, subnormals included). `0x` with no hex digit after it reads as the 0 alone. `status` 2 matches
strtod's ERANGE: an overflow, or a result below the smallest normal double after rounding to 53 bits and not exact.
Test: `interop/strtod_prefix` against glibc's strtod on 300,000 texts (value bits, bytes used, ERANGE): 0 differences.
Planted bugs: 6 of 6 that change behaviour were caught; two more changed nothing.
## 92. The scene while it moves: a C boundary, and the transform hierarchy port (2026-12-06)

The first step of the "Scenes, objects and components" row (docs/status/okayscript_migration.md). The scene is the
part everything else reads (physics, rendering, audio, AI, gameplay all walk objects, transforms and components), so it
cannot move in one go. This note says how C++ and OkayScript share it while it moves, then reports the first pure part
ported: the transform hierarchy. The C++ scene stays the engine's scene; nothing here is switched on.

**Who owns what, in three stages.**
1. *Now: C++ owns the scene.* `okay::Scene` keeps its objects, transforms and components. A system ported to
   OkayScript (an OkayScript physics step, an OkayScript animator, ...) does not reach into C++ objects: it calls a small
   set of C functions the engine exports (below). The pure kernels (this note's transform tree) run only in the
   comparison tests and the demo.
2. *Next: the data moves, the C++ classes become views.* One table at a time moves into OkayScript behind the same C
   functions: first the transform tree (a `transform_tree.Tree` holds every transform; `okay::Transform` keeps its
   number in the tree and forwards to it), then the object table (ids, names, active flags), then component lists. Each
   move is behind a CMake switch, off by default, like `OKAY_OKAYSCRIPT_INPUT`, and is switched on only with the owner's
   approval, after the engine's own tests and the comparison tests pass with it on.
3. *Last: C++ is the view.* The C functions are implemented in OkayScript, and what is left of the C++ classes calls them.

**The C boundary** (proposed; written in C terms so either side can implement it; not built yet). Rules: no C++
pointers cross it, only numbers; floats in `okay::Vec3` and `okay::Quat` layout by value (x y z; x y z w); one thread
(the main thread; the C++ registry's mutex stays C++'s business); no callbacks into OkayScript in stage 1. Names start
with `okay_scene_`.
- *Objects.* An object is its InstanceId (`uint64_t`, from 1 up, never reused in a run; 0 means none), which the engine
  already has (`GameObject::InstanceId`, `GameObject::FromInstanceId`). `okay_scene_alive(id)`,
  `okay_scene_create(name) -> id`, `okay_scene_destroy(id)` (at the end of the frame, as `Scene::Destroy`),
  `okay_scene_active_self(id)`, `okay_scene_active_in_hierarchy(id)`, `okay_scene_set_active(id, bool)`,
  `okay_scene_layer(id)`, `okay_scene_structure_version()` (moves whenever objects or component lists change, as
  `Scene::StructureVersion`, so an OkayScript system can keep its own lists and rebuild them only then).
- *Transforms.* Through the object id, the same calls as `transform_tree_c.okay` below (local get and set, world
  position, rotation and lossy scale, the matrix, set parent with or without keeping the world pose, child count and
  child, sibling index and moves, the point and direction conversions), plus `okay_scene_world_version(id)`, the
  transform's world stamp: a system that cached a world value can check it with one call instead of reading it again.
- *Components.* A component type is a number the engine gives out by name (`okay_scene_type("Rigidbody") -> type`,
  with `okay_scene_type_base(type)` for the parent type, so "this type or one derived from it" can be answered on
  either side). A component is (object id, component serial): the serial is a new per-component number given out when
  it is added, never reused, because a list position changes when a component before it is removed.
  `okay_scene_get_component(id, type) -> serial` (the first of that type or a derived type, in list order, the Transform
  first, as `GetComponent<T>`), `okay_scene_components(id, type, out, max) -> count`, `okay_scene_add_component(id,
  type) -> serial` (applying RequireComponent and DisallowMultipleComponent as `AddComponent<T>` does),
  `okay_scene_remove_component(id, serial) -> bool`, `okay_scene_component_alive(id, serial)`.
- *Component data.* A ported component keeps its own fields in an OkayScript table indexed by serial; the C++ component
  keeps the serial. A C++ system that reads a ported component's field calls a getter that component's port exports
  (as the audio and AI ports do now). No general reflection crosses the boundary.

**Why numbers and not pointers.** A pointer to an `okay::Transform` is only good while the object lives and the scene
does not move it; an id can be checked (`okay_scene_alive`) and the C++ and OkayScript sides can each keep their own
storage behind it. The transform port below already works this way (transforms are numbers in a Tree).

**The transform hierarchy port.** `okayscript/engine/scene/transform_tree.okay` (module `transform_tree`, 727 lines)
is `engine/src/Scene/Transform.cpp` and the maths it uses (Mat4 and Quat from `okay/Math`) written again from our own
C++: transforms are numbers in a `Tree` instead of pointers; everything else is the C++'s steps in the C++'s order, so
every float has the same bits:
- local position, rotation and scale; the world matrix, rotation and lossy scale built root first;
- the world cache: no dirty flag (the C++'s local fields are public and written directly), but a per-transform copy of
  the local values' bits, the parent and the parent's stamp the cache was built from; a read checks the chain up to the
  root and rebuilds from the first level that changed. The stamps and the C++'s three counters (walk steps, rebuilds,
  child-list work) move exactly as the C++'s do, so the comparison checks the cost as well as the answers;
- reparenting with and without keeping the world pose (the parent's inverse when it has one, else the per-axis undo),
  loops refused; the child lists, where a child leaving a list of 64 or more leaves a hole that is swept out in bulk once
  holes pass half the list; sibling index, move by one, move to an edge, reorder next to another child, detach all;
- conversions of points, vectors and directions to and from the world (the pseudo-inverse for a collapsed axis).
Not ported (they need the scene or the C library's sin and cos, or are not pure): the sibling order of a scene's root
objects (the port gives -1 for a root's sibling index), names and Find, LookAt, Rotate by angles, Euler angles, and
Translate in Self space (its two world reads are one C++ expression whose order the compiler picks, the problem of
the audio ports' random draws, on the audio branches).

`transform_tree_c.okay` exports it as `okay_tt_*` (a tree is a handle; 29 functions). This is the shape stage 2's
`okay_scene_*` transform calls will have.

The port imports `engine.math.vec3`. Its C interface (`okay_vec3_*` and the timing loop) moved out of `vec3.okay` into
`vec3_c.okay`, as grid_path_c.okay did for the AI port: a program that imports vec3.okay could not be built for
windows-x64 while it held `export "C"` functions (OS2040), and the shipped demo is built that way. An export list
names only its own module's functions (OS2180), so vec3_c.okay has a one-line function per entry that calls
vec3.okay's. `vec3_compare` now lists `vec3_c.okay` and gives the same output (linux-x64, shared, stand-ins).

**Results.** `tests/okayscript_compare/interop/transform_tree_compare.cpp` includes the engine's own
`engine/src/Scene/Transform.cpp` (with two stand-in definitions for the two Scene functions it names but that a
parented transform never calls: the root sibling order) and runs both on 400 random forests (80 of them wide: 70 to
150 children under one parent, to make holes), 250 random steps each over 22 kinds of step (locals with zero,
negative, tiny and huge scales, and zero, NaN and non-unit quaternions; world sets; translate; parenting with and without keeping the pose,
loops; every child-order call; every conversion), comparing after every step and in full at the end: parent, local
values, child order and the three counters, floats bit for bit (a NaN's sign is not compared). Two fixed cases are
added because random steps would not reach them: a rotation of length exactly Mathf::Epsilon (1e-6 as a float; it must
be scaled up, not reset), and 60 children leaving a list of 100 with no lookup between (the sweep must happen exactly
when holes pass half). Result: 100,000 steps and 2 fixed cases, 0 differences; counters 107,711 walk steps, 26,379
rebuilds, 100,295 child-list work on both sides. Run on linux-x64, as a shared library and as windows-x64 code
through the stand-ins.

**Planted bugs.** 22 one-line changes to the port; the test catches 20. The 2 it misses cannot change any result:
`rw != 1.0` before the perspective divide (dividing by exactly 1.0 changes no bits), and the sibling-index fast path
that trusts a child's stored slot (the slot is always right; the C++ keeps a slow search behind it, "should always
be", and both give the same number).

**Speed.** Not measured yet.

**Language gaps found.** None new. Two known ones cost lines here: a list index must be `unsigned long`, so every
`nodes[i]` is `nodes[i as unsigned long]`; and a call that changes `this` cannot read `this` in its arguments (OS2049,
the Gameplay port note's gap 2): `SetPosition(i, Position(i) + delta)` needs a local first.

**Not done:** the object table (ids, registry, FromInstanceId), the component lists and their lookups and rules
(the next step; their C++ first moves into a standard-library header the engine and the test share, as the Gameplay port note did for
the inventory, because GameObject.cpp cannot be linked on its own), the C boundary itself (above is the design),
running any of it in the engine, a Windows run of the comparison.

## 93. Scene port step 2: object ids and component lists (2026-12-06)

The second step of the scene port (note 92's stage 1: pure parts, compared with the C++, not switched on): the
run-wide object ids and each object's component list, with the RequireComponent and DisallowMultipleComponent rules.

- **First, one C++ text the engine and the test share.** GameObject.cpp cannot be linked into a test on its own: it
  needs the scene (its constructor is private to `Scene`, whose constructor builds physics, tweens and the scheduler),
  the component classes (a SpriteAnimator rule is declared there) and the renderer's types. So, as the Gameplay port
  note did for the inventory, the pure rules moved unchanged into `engine/include/okay/Scene/ComponentListLogic.hpp`
  (standard library only, no locks): `InstanceTable` (ids from 1, never reused; found until removed),
  `AddRequirementTo` (one owner's rule list, no repeats), `ApplyRequirements` (needed types added first, with the
  "A needs B needs A" stop), `RequiredBy`, `IndexOf`, `MoveTarget` and `MoveItem` (MoveComponent, the Transform pinned
  first), `Reorder` (ReorderComponents) and `FirstToSearch` (where a lookup starts). `GameObject` calls them with its
  own data; its mutexes, atomics, scene notices and callbacks stay where they were and happen at the same points.
  Checked here: GameObject.cpp, Scene.cpp and SceneSerializer.cpp compile with the engine's flags and no new warning.
  Not checked here: the engine's own test programs (a full engine build does not fit on this machine's disk); the
  "Build & test (Ubuntu)" CI job runs them.
- **The port.** `okayscript/engine/scene/component_lists.okay` (module `component_lists`): a `Store` with the id table
  (an `okay.collections.Map` from id to object), component types as numbers with one base type each (0 Component,
  1 Transform; "this type or a derived one" is a walk up the bases, where the C++ uses `dynamic_cast`), the rules with
  their generation number, and per object a list of component serials (from 1, never reused; 0 is none) with the
  Transform first. AddComponent (a second Transform gives back the first; a unique type's existing one comes back; the
  needed types are added first), GetComponent and GetComponents (list order, past the Transform unless the type could
  be it), RemoveComponent, MoveComponent, ReorderComponents, RequiredBy, StripToTransform (the end of Destroy), and id
  lookups that find a destroyed object as none. `component_lists_c.okay` exports it as `okay_cl_*` (25 functions).
- **Results.** `tests/okayscript_compare/interop/component_lists_compare.cpp` runs ComponentListLogic.hpp on plain data
  (what GameObject does around those calls, the type check per component, the unique test, the Transform coming back
  and the erases, is written as GameObject.hpp and .cpp write it) against the port: 14 random types (derived from
  Component, from Transform and from each other), random rules (chains, loops, a type that needs itself, needs of
  Component, unique types, rules cleared), 300 objects with 60 random steps each (add, get one, get all into a buffer
  that may be too small, remove, move, reorder with nulls, repeats, the Transform and strangers, RequiredBy, destroy,
  free, lookups of live, destroyed, freed and never-issued ids), the answers and the object's whole list compared after
  every step: 18,000 steps, 3,250 components made, 0 differences. The outcomes that matter were reached: 293 components
  added first by rules, 267 adds that gave back one already there, 469 removes, 251 moves, 472 reorders, 92 RequiredBy
  answers that block. Run on linux-x64, as a shared library and as windows-x64 code through the stand-ins.
- **Planted bugs.** 26 one-line changes to the port; the test catches 20. The 6 it misses cannot change a result, and
  each says something true about the C++: the "A needs B needs A" stop at the top of ApplyRequirements never fires,
  because a type already being added is never added again further down (the in-progress check stops it first); the
  Transform is always at slot 0 (nothing can move or remove it), so StripToTransform's test and Reorder's first-slot
  comparison could use the position; RequiredBy's "no rules" exit gives what the empty rule list gives anyway; the
  unique test never sees a Transform (it comes back earlier); MoveComponent's null test is covered by "not found".
- **C++ behaviour kept** (the port does the same, so the engine does not change): RequireComponent's rules compare
  exact types. A Rigidbody that needs a Collider is satisfied by a BoxCollider when it is added (GetComponent finds
  derived types), but RequiredBy does not protect that BoxCollider (it counts only exact Colliders). The demo shows it.
- **Speed.** Not measured.
- **Language gaps found.** None. A `Map` keyed by `unsigned long`, a list of structs that each hold a list, and an
  `int[]` from C (pointer and length) all worked as written.
- **Not done:** what happens around these calls in the C++ (the scene's pending and removal notices, OnDisable and
  OnDestroy, a component's owned parts, the scene file load scope), names, tags, layers, the active flags and their
  cached hierarchy answer, guids and Scene::FindByGuid's index, the structure and component version numbers; the C
  boundary of note 92 itself; running any of it in the engine; a Windows run of the comparison.

## 83. Comparative ports: audio spatial effects, WAV decoding and mixer arithmetic (2026-12-06)

The first pieces of "Audio" (`docs/status/okayscript_migration.md`), ported the way of sections 59 and 80: written
again in OkayScript beside the C++, linked into one C++ test program with the C++ original, run on the same inputs.
The engine keeps running its C++; nothing calls the OkayScript copies yet. The output device (WASAPI, ALSA) is not
part of this.

| Port (`okayscript/engine/audio/`) | C++ original | Test (`tests/okayscript_compare/interop/`) | What is compared |
|---|---|---|---|
| `spatial_fx.okay` (C interface `spatial_fx_c.okay`, the reverb as a `uint64_t` handle) | all of `Audio/SpatialFx.cpp`: `PresetSettings`, `ReverbPresetName`, `RoomReverb` (`Prepare`, `Clear`, `Configure`, `BeginBlock`, `Process`, `Silent`, `DecaySeconds`, `LineLength`), `DopplerRatio`, `DistanceLowPassHz`, `OcclusionAttenuation` | `spatial_fx_compare` (includes `SpatialFx.cpp`) | 8 presets (in and out of range), 200,000 each of Doppler ratios (NaN, infinite and past-sound speeds), distance cutoffs (empty and reversed ranges), occlusion tones; 60 reverbs at 12 fixed and random rates, used before `Prepare` too, 2,400 blocks of noise, impulses, tiny values (the denormal snap), NaN, infinities and huge values, with random settings: 1,451,688 output samples (693,996 not zero), every block's silence flag, decay time, rate and line lengths |
| `wav.okay` (C interface `wav_c.okay`) | `Audio/WavDecoder.cpp`: `DecodeWav` (the chunk walk, the format checks, PCM 1-32 bit, float 32 and 64 bit, A-law, mu-law, Microsoft ADPCM with standard or own coefficients, IMA ADPCM), `ToS16`, `ImaAdpcmSteps`, `ImaAdpcmIndexAdjust`; not `WavStream` | `wav_compare` (includes `WavDecoder.cpp`; `-Wno-subobject-linkage` in its `.cxxflags` because a `.cpp` is included) | 30,000 files made by the test from the RIFF layout (every encoding, extensible with right and wrong GUIDs, odd and junk chunks, data before fmt, second fmt and data chunks, data longer than the file, cuts, bit flips, noise) under default and small `Limits`: success or the same error text, the format, every sample's bits, every warning's text in order (12,410 decoded, 36,313,284 samples, 7,538 warnings; 17,590 refused); `ToS16` on 362,416 values on and beside every rounding half |
| `mixer_math.okay` (C interface `mixer_math_c.okay`) | the new header `Audio/MixerMath.hpp`: the mixer's arithmetic moved unchanged out of `AudioMixer.cpp` (which now calls it): `Attenuation` for the three rolloffs, `PanGains`, `MotionVelocity`, `DuckStep`, `FrameAt`, `MixVoice`, `LowPassCoefficient`, `OnePole`, `OcclusionFollow`, `FadeTowards`, `MasterOut`, `GroupFromName` | `mixer_math_compare` | 300,000 fades; 200,000 each of pan, motion, duck, frame, low-pass coefficient, occlusion and fade cases; 20,000 voices (mono, stereo, three channels; looping, running out, starting past the end; steps 0.01-4) with 20,412,364 output samples and the playhead's bits; 2,557,883 low-pass and 2,978,969 master-out samples (NaN and infinities among them, peaks too); 20,020 group names in mixed case |

- **Storage.** The C++ reverb keeps each of its ten rings (eight delay lines, two diffusers) in its own `std::vector`;
  the port keeps them in one `List<float>` with a start, a length and a position per ring. `Prepare` wipes every ring
  in both (it calls `Clear`), so the change cannot be seen.
- **std::min, std::max, nearbyint.** `std::min(a, b)` is `b < a ? b : a`; `okay.math`'s `Min` is IEEE minimumNumber,
  which answers differently for a NaN, so `mixer_math.okay` writes `StdMin` and `StdMax` the C++ way. `ToS16` rounds
  with `std::nearbyint` (halves to even); the port writes it with `Floor` and `Fmod`.
- **logf and expf.** The distance fade's logarithms and the low-pass and occlusion exponentials are the C library's
  float functions in the C++, which glibc does not round correctly in every case; `okay.math`'s float `Log` and `Exp`
  work in double and round once. `mixer_math_compare` recomputes a differing case with `(float)log((double)x)` or
  `(float)exp((double)x)`; 244 cases needed it, none differed otherwise (the count goes to standard error with
  `OKAY_INTEROP_TIMING=1` only, since it depends on the C library). The reverb's `std::pow` is in double, where glibc
  and `okay.math` agreed on every case tried.
- **Mutations seen failing:** the reverb's input level 0.226 made 0.2261, 1,232 of 2,400 blocks; `ToS16`'s
  half-to-even test made 0.75, 893 files.
- **Time** (`OKAY_INTEROP_TIMING=1`, debug objects, best of 5, a machine shared with other builds): the reverb 3.3x the
  C++ time per sample, 16-bit PCM decoding 2.7x per byte, IMA ADPCM decoding 10x, voice mixing 5.9x per frame. No speed
  work was done.
- **The demo.** `examples/okayscript_audio/audio_demo.okay` imports the three ports (the release copies them beside it,
  `scripts/build-windows-dist.sh`; `okayscript/native/tests/shipped_examples.sh` lays them out the same way and checks
  `audio_demo.out` in debug, `--release` and through the Windows stand-ins): a WAV made in memory and decoded, a cut one
  refused, a Hall reverb's impulse response, a Doppler ratio, cutoffs, occlusion, fades, pan, a group name and a voice
  mixed at half speed.
- **Language gaps found** (listed in the tracker row): no `~`; no constant arrays; `for i in 0..fx.LINES {` is read as
  a struct literal `fx.LINES { ... }` (a range that ends in an imported constant needs a C-style `for`); no
  round-half-to-even in `okay.math`; `okay.math`'s `Min`/`Max` differ from `std::min`/`std::max` on NaN; C-library float
  functions cannot be matched bit for bit.

**Written from** our own C++ (the functions named above, the same float, double and integer operations in the same
order and the same constants and messages), the papers `SpatialFx.hpp` cites for the reverb (Stautner and Puckette
1982, Jot and Chaigne 1991, Schroeder 1962), the public WAV documents `WavDecoder.hpp` cites (RIFF/WAVE and the
WAVEFORMAT layouts, ITU-T G.711, the Microsoft and IMA ADPCM block layouts with the IMA step table), and plain
arithmetic for the mixer (linear interpolation, a one-pole low-pass, an exponential follower). No other program's code
was read. Our own code. Possible IP conflicts: none found.

## 95. Physics port: the core's broad and narrow phase (2026-12-07)

The first step of the Physics row (`docs/status/okayscript_migration.md`): the scene-free part of the physics core,
`engine/src/Physics/Core/` without the world and its solver, ported and compared with the C++; not switched on in the
engine. Four modules in `okayscript/engine/physics/`, each with a `*_c.okay` C interface:

- **`pmath.okay`** (`engine.physics.pmath`): what `Core/PMath.hpp` adds to a vector. The vector itself is
  `engine.math.vec3`'s `Vec3` (rule 19d: its `+`, `-`, `*` by a float, unary `-`, `Dot` and `Cross` are the same float
  operations in the same order as PMath's `V3`, so it is reused, not copied); here are only the parts that differ: the
  normalisation with a fallback, `a < b ? a : b` per component, the exact `==` (vec3's `Equals` is approximate, so the
  port never uses `==` on vectors), the basis, quaternions, the row-major 3x3 matrix (`float[9]`, the layout of
  `float m[3][3]`), transforms and boxes. `ToRotationVector` waits for the solver (it calls `atan2`).
- **`dynamic_tree.okay`**: the whole of `DynamicTree.cpp` and the two query templates. The tree is the same tree after
  every call: the same node numbers (the free list is kept the same way), boxes, heights and rotations. `Query` takes a
  C callback (`extern "C" (ptr<unsigned char>, int) => bool`), and `QueryInto` fills a list for OkayScript callers;
  both keep the C++'s order (a 256-entry stack, then an overflow list that is emptied first). `RayCast` takes the
  clipping callback.
- **`shape.okay`**: all of `Shape.cpp` and `Horizon.hpp`. `TriangleSource` is a C++ interface with three kinds; here
  one `MeshSource` struct carries a kind (a triangle list with its own `dynamic_tree`, or a height grid) and an
  optional scale. One layer of scale only: the C++ allows a scaled source over a scaled source, which nothing in the
  engine makes. `floor(x)` as an int in the height grid gives `INT_MIN` for a NaN or a value out of range, as x86-64
  converts it. The C++ left that to the CPU (a plain `(int)` cast, undefined there; AArch64 saturates, so a grid seen
  through a zero scale found triangles on arm64 and none on x86-64); it now says it too (`FloorToInt` in `Shape.cpp`).
- **`collide.okay`**: all of `Collide.cpp`. The C++'s lambdas became small structs (`Sat` for the box-box axes) and
  fixed arrays became struct fields (`Points`: 40 vectors; `Contacts`: 64 points), passed by `ref`. `Collide` takes its
  shapes by `ref` because a mesh source's tree keeps its search lists between calls.

**Floats.** Everything is single precision, written in the C++'s order (`a * b * c` as `(a * b) * c`, `std::min` as
`b < a ? b : a`, `std::max({...})` as a left-to-right chain). Three calls go to the C library in the C++: `atan2f` in
`SortPolygon` (only the order of a face's corners depends on it) and `cosf`/`sinf` for the 12 corners of a cylinder or
cone cap. okay.math's are correctly rounded and glibc's can be one unit off; in these runs that decided nothing. On
Windows the test computes them in double and rounds once on the C++ side too, so MinGW's library cannot fail it.

**Results** (`tests/okayscript_compare/interop/physics_tree_compare.cpp` and `physics_collide_compare.cpp`, run by
`okayscript/native/tests/run_interop.sh`): trees: 90,491 random calls on 300 trees, every answer and count, 529,200
fat boxes, 33,525 queries and 33,525 ray casts in visiting order with their clip distances; shapes and collisions: 3,000
hulls (random clouds, cube corners, spheres, fewer than 4 points, lines, planes, repeats, NaN and infinite points,
4,200-point clouds) and 3,000 taken from triangles (flipped, slivers, bad indices), 6,000 shapes of every convex kind
(supports, features, world boxes, masses, radii), 20,000 polygons sorted, 40,000 shape pairs of every kind pair (GJK,
EPA, manifolds), 20,000 contact reductions, 1,500 mesh sources (15,000 collects, 12,000 pairs with a mesh on either
side). 0 differences: every float is the same bits. Run as linux-x64 objects, as a shared library and as windows-x64
code through the stand-ins; the linux-arm64 objects build.

**Planted bugs.** 17 one-line changes to the port (mostly `<` made `<=` and constants nudged), each run against the
tests: 10 caught. The 7 missed: two are equivalent (the inverse of a zero ray direction is never read, the slab test
takes the zero branch first; a zero displacement stretches neither side of the fat box); four move a boundary that
random floats do not hit exactly (the basis switch at |n.x| = 0.57735, the hull's line test at best = eps^2, a hull
face's corner tolerance, the tree search's pruning bound, which changes the work but not the answer); one is never
reached (the height grid's 200,000-triangle cap). The first tree test missed ties in the sibling cost and the rotation
gain; copies of a leaf's box and boxes inside one were added to its inputs, and both are caught now.

**Speed** (`--release`, each call through the C boundary against inlined C++, a loaded 4-core machine): building a
4,000-leaf tree and moving leaves 16,000 times 1.13-1.45x the C++ time, box queries 1.08-1.15x; a support point 2.5-4.4x (one
call does very little), a feature 1.9-2.5x, a 200-point hull 1.6-2.0x, a whole `Collide` 2.0-2.6x. At the default
level (no inlining) the tree is 4.0x and 1.7x. `okayscript profile --release` on a collide loop: EPA's face loops, the
horizon search and the Minkowski support calls lead; the algorithms are the C++'s, so the gap is the code generator
(struct copies of 40-byte nodes and 480-byte point arrays, bounds checks, no inlining across modules at the default
level). Until that closes, the port is a proof of the same results, not a replacement.

**Language gaps found.** (1) No type alias: `type V3 = v3.Vec3` is refused (OS2001 where it is used), so the port spells
`v3.Vec3` everywhere. (2) A `ref` local into a `List` (`ref Node n = t.nodes.At(i)`) cannot be held while another field
of the same struct changes (`t.big.Push(...)`, OS2059), so the tree walks copy each 40-byte node; field-level borrows
would remove the copy. Neither blocked the port.

**Not done.** The island solver and joints (`Core/Solver.cpp`, `Core/Joint.cpp`): they read and write the world's body
and contact state (`WorldInternal.hpp`), which needs plain structs at a C boundary first, as the scene port did for
GameObject (note 93); then `Core/World.cpp` (steps, islands, sleeping, queries). Outside the core: the 2D shapes
(`ColliderShapes2D.cpp`), `TriMesh.cpp` and `MeshCollider3D.cpp` (pure parts), and the engine's Physics2D/Physics3D and
colliders, which are scene code. A real Windows and a real ARM64 run.

**Written from** our own C++ (`engine/src/Physics/Core/`), itself written from the papers its headers name: C. Ericson,
"Real-Time Collision Detection" (2005); G. van den Bergen (1999, 2001, 2003); Gilbert, Johnson and Keerthi (1988);
Goldsmith and Salmon (1987); Bittner, Hapala and Havran (2015); Kopta et al. (2012); Blow and Binstock (2004); de Berg
et al., "Computational Geometry"; D. Gregorius (GDC 2015). No other engine's code (Box2D, Bullet, Jolt, PhysX) was read.
Our own code. Possible IP conflicts: none found.

### 95.2 Part 2: the world, its island solver and its joints (2026-12-07)

The rest of the core: `Core/World.cpp`, `Core/Solver.cpp`, `Core/Joint.cpp` and the state they share
(`WorldInternal.hpp`), 2,135 C++ lines, ported and compared; not switched on in the engine. Five more modules in
`okayscript/engine/physics/` (they import part 1, nothing is copied):

- **`world_data.okay`**: the world's state as plain structs, as the scene port did for GameObject (note 93). A body,
  a collider, a contact pair and a joint are each one struct of numbers with no list inside: the C++'s BodyData keeps
  its collider and joint lists inline; here they are the World's `links`, one per body slot. The structs a caller fills
  or reads (BodyDef, JointAxis, JointDef, ContactPair, ContactEvent) have the C++'s layouts (88, 36, 424, 336 and 48
  bytes), so `world_c.okay` takes and gives them by pointer and the test reads them in place. A joint's accumulated
  impulses are one `float[32]` with named entries (the C++'s twelve fields). A collider's shape is a heap Shape the world
  owns, a handle as in `shape_c.okay` (see gap 2 below).
- **`joint.okay`** (all of Joint.cpp): a row names its accumulated impulse by its index in the joint's impulse array
  (the C++ keeps a `float*` into JointData), and a JointSolver carries a copy of that array, read when the island is set
  up and written back in JointsFinish; the C++'s lambdas (moveLin, turn, pushAlong, addPivot) are functions.
- **`solver.okay`** (all of Solver.cpp): a contact point keeps a copy of its pair's impulses (the C++ keeps a pointer
  into the ContactPair), written back at the end. Each contact and joint is in exactly one island and nothing reads them
  in between, so both copies give the same bits.
- **`world.okay`** (World.cpp): ids with generations, bodies, colliders, joints and their setters, SetupJoint,
  UpdateMass, and the whole Step: the boxes stretched over this step's motion, new pairs from the tree, the sorted
  contact list, the narrow phase with speculative margins and warm-start matching, begin and end events, waking through
  contacts and joints, the late narrow phase, islands by union-find, kinematic motion, the solve, sleeping, the
  non-finite guard and the tree moves; Advance, InterpolatedTransform and JointAngles. Not ported (callbacks, timing or
  queries, not the simulation): SetParallelFor (islands are solved one after another, which the C++ promises gives the
  same bits), shouldCollide, contactEnabled and combineMaterials (unset, as in a world that does not set them), the
  stats' timings, ForEachTouching, GetManifold, Overlap and StateHash.
- **`world_c.okay`**: 38 functions `okay_phys_world_*` (a world is a handle).
- `pmath.okay` gets `ToRotationVector` (okay.math's Atan2).

**Results.** `tests/okayscript_compare/interop/physics_world_compare.cpp` builds 400 random worlds on both sides by the
same calls (random settings: iterations, warm starting, cone or pyramid friction, block solver, sleeping, continuous
margins, still pairs, speed caps; a ground that is a tilted plane, a box or a height grid; 3 to 28 bodies, dynamic,
kinematic and static, of every convex kind, some with two colliders, sensors, contact offsets, materials, locks,
bullets, set masses; joints of all seven types with random limits, motors, springs, drives, cones, ropes, rods and
springs, break forces; no-collide pairs) and steps them 60 to 240 frames with random actions between steps (forces,
impulses, velocities, teleports, wake and sleep, type and mass changes, bodies, colliders and joints removed and added,
joint edits, materials, sensors, locks, Advance with a frame time). After every step every body slot, every joint slot
(impulses, force, torque, broken), every contact pair (points, impulses, materials, flags), the events and the counts
must be the same bits, and now and then the joint angles and interpolated poses. Result: 400 worlds, 60,074 steps,
9,905 actions, 969,624 body states, 250,626 joint states (62,409 broken), 946,024 contact pairs, 695,916 points
(513,897 warm-started), 22,907 events, 551,793 islands: 0 differences. Run as linux-x64 objects (default level and
`--release`), as a shared library and as windows-x64 code through the stand-ins. Not run: a real Windows or ARM64 machine.

**atan2, cos and sin.** The first run computed the C++'s atan2 in double and rounded once: 395 of 400 worlds were the
same bits, 5 parted (a few units in the last place) after 41 to 93 frames. okay.math's float Atan2 is a series in
double, about 1e-11 from the true value, then rounded: it can round differently from a correctly rounded atan2, and a
world is chaotic, so one unit grows. As `animation_compare` does, the test now gives the C++ okay.math's own atan2,
cos and sin (`physics_world_compare.okay` exports them); then every float operation is the same. With the C library's
(`-DOKAY_TEST_LIBM`), 378 of 400 worlds part, most in the first step (not traced further; the shapes' cosf, sinf and atan2f
run before any joint, so part 1's "decided nothing" held only for the shape tests' inputs): so a
switch to the port must move the engine's C++ to okay.math's functions too, or accept that the two are only alike.

**Planted bugs.** 12 one-line changes to the port, each run against the 400 worlds (the first input set, before each
random value got its own statement): 7 caught (the block solver's
regularisation, the warm-start match `<` made `<=`, the bullet margin, the angular correction cap, the sleep time `>=`
made `>`, the moved-flag reset, the cone's smallest span: 1 to 346 worlds part). The 5 missed all move an exact float
equality that random worlds do not reach: a closing speed exactly at the restitution threshold, an angle exactly pi in
Wrap, a closing distance exactly equal to the gap in the waking test, a sliding speed exactly at the still-grip speed,
and a drive with exactly zero stiffness and zero damping (the test gives a zero stiffness one time in ten but almost
never a zero damping with it).

**Speed** (120 steps of a scene, one call per step through the C boundary, a loaded 4-core machine): a pile of 100
bodies 6.9-8.1x the C++'s time, 250 bodies 8.1-9.8x, a chain of 60 ball joints 6.1-7.5x at the default level; with
`--release` 5.4-5.6x, 4.4-5.8x and 2.5-3.7x (two runs each; the machine was shared with other builds). Slower than part 1's kernels because the port copies: two solver bodies out of their list and
back for every contact and joint in every iteration (gap 2), a 1.6 KB JointSolver read through a `ref` but its rows
copied, whole contact pairs (336 bytes) copied in and out of the narrow phase. Until the language closes gap 2 the port
is a proof of the same results, not a replacement.

**Language gaps found.**
1. *Fixed:* a `ref` local outlived its block in the checker: after `for .. { ref Item b = w.items.At(0) .. }`, lending
   `w` in a later loop was refused (OS2059 "`b` moves out here inside a loop"). Check.cpp's loop rule now skips a name
   that points into a variable once its block has ended; `run/ref_local_scope_loop.okay` and
   `bad/ref_local_loop_lend.okay` (still refused while the `ref` is in scope); the wiki's ref-locals section says so.
2. *Open:* two places in one value cannot be lent at once: `Apply(ref sb.At(a), ref sb.At(b))` and
   `Basis(c.n, ref c.t1, ref c.t2)` are OS2049 (the whole list, the whole struct is lent). Field-level and
   element-level borrows (with a run-time check that a != b for elements) would remove the copies above. Here: locals,
   copy-out and write-back, and shapes behind handles so Collide can take two of them by `ref`.
3. *Open:* a module alias and a parameter share one name space: a parameter `dt` hides `import ... as dt` (OS2010
   "float has no method FatAabb"); the tree is imported as `bvh` in world.okay.
4. Still open from part 1: no type alias; a `ref` into a list across a change to another field of the same struct.

**Not done.** The callbacks, the parallel island solve, Overlap, GetManifold, ForEachTouching and StateHash (above);
the 2D shapes, `TriMesh.cpp`, `MeshCollider3D.cpp`; running any of it in the engine (Physics3D's C++ still owns the
world); a real Windows and ARM64 run; the speed (gap 2 first).

**Written from** our own C++ (`engine/src/Physics/Core/World.cpp`, `Solver.cpp`, `Joint.cpp`, `WorldInternal.hpp`),
itself written from E. Catto's papers and GDC talks (2005, 2006, 2009, 2011, 2013: sequential impulses, soft
constraints, speculative contacts), K. Erleben's thesis (2004: islands, sleeping, the position pass), D. Baraff's
SIGGRAPH notes (2001), F. S. Grassia (1998, the exponential map) and K. Murty (1988, small LCPs). No other engine's
code (Box2D, Bullet, Jolt, PhysX) was read. Possible IP conflicts: none found.
## 96. Threads in objects for C and C++ programs (2026-12-07)

Until now an object for a C or C++ program (`--emit obj`, `--shared-runtime`, `--emit runtime`) refused `spawn`,
`threadlocal` and the thread intrinsics (OS2087), so nothing that imports `okay.async` or `okay.net` could be linked
into the engine (the networking port, `okayscript/engine/net/`, was blocked on it), and the one heap of design note 78
had no lock against the engine's own threads (C5). Built on the local branch `claude/okayscript-obj-threads`.

### 96.1 What was missing

An executable is all OkayScript's: its start code makes the main thread's block the thread pointer (`fs` through
`arch_prctl`, `TPIDR_EL0`, a Windows TLS slot), `spawn` clones a thread with a stack from `mmap`, and `threadlocal`
variables live in the block at a fixed offset. In an object none of that holds: the C or C++ program's C library
already owns the thread pointer (glibc's thread control block is at `fs`; Windows' TEB at `gs`), every thread the
program starts carries C library state (its `errno`, its allocator's per-thread caches, its own TLS), and a thread
cloned behind its back has none of it, so it could not call back into C. And the program may call an `export "C"`
function from any of its threads at any time, so the heap must be locked whether or not the object starts threads.

### 96.2 The design: ask the C library

- **The thread pointer is a thread-local item.** In an object, `sys.ThreadPointer()` is the address of this thread's
  copy of `__okay_thread_self`, a 64-byte item the platform's loader or C library copies (as zeros) for every thread,
  the C++ program's threads included. It is unique and never 0 for a live thread, so the heap lock (whose word holds
  the holder's thread pointer) and `thread.Current()` (word 2: the thread's number) work on every thread with no setup.
  It is listed under okay.core, so with a shared runtime (note 78) the runtime object has the one copy and every system
  object reaches it as a hidden symbol.
- **`threadlocal` variables are the platform's thread-local data**: each one is a thread-local item of its own, with
  its starting value (and relocations: a `string_view` literal), not a slot in the thread's block. Per item, not one
  area, so a shared runtime can split them like other module variables (a function inlined into another object still
  names the variable, not an offset that only its own object knew). `ThreadLocalSize()` is 0 in an object.
- **OkayCodegen** got thread-local data: `Global::tls` and `Inst::tls` (a `LeaSym` of a thread-local symbol: the
  address of this thread's copy), laid out as their own run after the writable data (`Image::tlsStart`), written as:
  - ELF, x86-64: `.tdata` (SHF_WRITE|SHF_ALLOC|SHF_TLS) and `.rela.tdata`, symbols STT_TLS (also the undefined ones a
    TLS relocation names), and the initial-exec sequence `mov r, [rip+s@gottpoff]` (R_X86_64_GOTTPOFF) then
    `add r, fs:[0]` (the thread pointer's first word is its own address on x86-64). A linker making a program turns the
    load into a constant (local exec); in a shared library it stays a GOT entry. Initial exec works in programs and in
    libraries loaded when the program starts; a library loaded later with `dlopen` uses the C library's spare static
    TLS room (glibc keeps some; Android's bionic allows initial exec only for libraries loaded at start: unverified).
  - ELF, AArch64: `mrs x0, tpidr_el0; adrp x1, :gottprel:s; ldr x1, [x1, :gottprel_lo12:s]; add x0, x0, x1`
    (R_AARCH64_TLSIE_ADR_GOTTPREL_PAGE21 541, R_AARCH64_TLSIE_LD64_GOTTPREL_LO12_NC 542).
  - COFF (Windows): a `.tls$` section, which the linker puts between the C runtime's `.tls` (`_tls_start`) and
    `.tls$ZZZ`, and `mov eax, [rip+_tls_index]; mov rcx, gs:[0x58]; mov rcx, [rcx+rax*8]; lea r, [rcx+s@secrel]`
    (the TEB's ThreadLocalStoragePointer, this module's block, IMAGE_REL_AMD64_SECREL). `_tls_index` and the TLS
    directory come from the C runtime (MinGW's and MSVC's both have them).
  - Executables OkayCodegen writes have no thread-local data (no loader would copy it): `resolveAll` refuses it.
  Objects without threads still get the 64-byte `__okay_thread_self` (the heap lock reads it); objects of okay-cc are
  unchanged byte for byte (no TLS item, no new section).
- **Threads (okay.thread).** A new build constant `object` (`when object { }`, true for `--emit obj` and
  `--emit runtime`) chooses: on Linux `SpawnStart` calls the C library's `pthread_create(&t, NULL, entry, block)` and
  `pthread_detach(t)` (POSIX; the program's own C library, nothing new is linked), the spawn entry takes the block as
  its first argument there, `ThreadEnter` writes the thread's number into its header instead of setting a thread
  pointer, `ThreadLeave` sets the done word, wakes it and returns, so the C library's thread start ends the thread and
  frees its stack; `Join` waits on the done word (as on Windows). On Windows `CreateThread` and `ExitThread` stay, as
  in programs. The Linux stack guard handler (note 30.6) is not set up on such threads: the program owns its signals.
- **The heap is locked from the start** in an object (`heapShared` is 1 and `sys.ThreadsUsed()` is true there), since
  the program may call in from several threads whether or not the object starts any: one compare-exchange and one
  release store per Alloc and Free. Executables are unchanged (the check still folds away without threads).
- **Checks.** OS2087 now refuses only `sys.SetThreadPointer` in an object, and `sys.StartThread`/`sys.EndThread` in a
  Linux one (the C library owns them); `spawn`, `threadlocal`, `okay.sync`, `okay.async` and `okay.net` are allowed.
- **The Windows stand-ins** (`--windows-stand-ins --emit obj`, Windows code linked into a Linux C++ test) needed real C
  library threads too: in objects their CreateThread calls `pthread_create` (a first function that keeps its stack
  pointer in a thread-local word, frees the 16-byte record, calls the start routine the Microsoft way and returns),
  and their ExitThread loads that stack pointer back and returns from it, so glibc ends and frees the thread
  (`x64/windows_pe.cpp`, standInThreadForObject). The stand-ins of executables are unchanged.

### 96.3 Tests and results

- **Interop programs** (`okayscript/native/tests/interop/`, each a C++ program linked with OkayScript objects):
  `threads_obj` (eight C++ threads at once call into OkayScript 2,000 times each: an Atomic count, Lists and Strings on
  the shared heap, each thread's own `threadlocal` copy starting at 100; OkayScript `spawn` with a Channel pipeline, a
  thread checking its fresh threadlocal copy and `thread.Gather`, started from the C++ threads too; the thread numbers;
  the heap's live blocks back to where they were), `net_obj` (UDP datagrams over 127.0.0.1 to an echo thread
  OkayScript starts, a TCP echo of okay.async tasks on okay.net's reactor thread, Fibonacci tasks on okay.async's
  workers; from the main thread and four C++ threads), `threads_rt` (two systems with one shared runtime, note 78:
  each its own threadlocal variable, one starting threads that call the other, from four C++ threads) and
  `panic_thread_obj` (a failed check on a spawned thread: `panic in thread 2: ...`, exit code 70).
  `OKAY_INTEROP_RUNS=N` (new in `run_interop.sh`) runs each program N times, every run checked.
- **Results** (this machine, 4 cores): linux-x64: threads_obj and net_obj 2,000 runs each, threads_rt and
  panic_thread_obj 1,000 each, 0 failed; the same counts as a shared library (`linux-x64-shared`), 0 failed; the
  Windows stand-ins: threads_obj 2,000 runs, threads_rt and panic_thread_obj 1,000 each, 0 failed (net_obj is not a
  stand-in program: okay.os's Winsock and environment stand-ins exist only for executables). windows-x64: all 47
  interop programs linked by MinGW with `check_pe --linked` passing; the TLS directory, `_tls_index`, the `.tls` layout
  (`_tls_start` at the section's start, `threads_obj.mine` holding 100) and the SECREL relocations checked with
  objdump; not run (wine does not start in this container). linux-arm64: objects written for every program, and
  linked by `ld.lld` as a program and as a shared library (`STATIC_TLS`, `R_AARCH64_TLS_TPREL64`); not run.
- **The full test** (`bash okayscript/native/build.sh --test`): native programs 326 (linux-x64), 324 (linux-arm64),
  327 (windows-x64), 0 failed; panic and bad programs passed but two expected files that this change moved (a line
  number in okay/thread.okay, the new OS2087 test's column), fixed afterwards; interop 56 (linux-x64), 56 (shared),
  53 (stand-ins), arm64 objects 55; the short thread stress, commands, shipped examples, lexer, lsp, fmt, math: as
  before. `bench_check`: no benchmark above its baseline (executables do not change; json 0.6 to 0.8 percent from
  other work on main, within the 2 percent rule).

### 96.4 What it costs

- **Executables:** nothing (the same code: `when object` is false, the heap check still folds away without threads).
- **Objects:** the heap lock on every Alloc and Free. Measured (`--release`, 20,000,000 Alloc/Free pairs of 16 to 271
  bytes from one C++ thread, best of 5, user time): 0.663 s locked against 0.155 s with the lock taken out by hand and
  0.124 s in an executable, about 25 ns more per pair. None of the engine's integrated systems allocates from the
  OkayScript heap today (checksum, inflate, deflate, Brotli, base64, input, animation use C++ buffers or none), so the
  engine is not slower; heap-heavy ports linked into the engine will be until the heap has per-thread caches (below).
- **Size:** 64 bytes of `.tdata` per object, or once in a shared runtime.

### 96.5 Not done, unverified

- Not done: per-thread caches of free blocks, so an object's Alloc and Free need no compare-exchange in the common case;
  stopping okay.async's worker, timer and reactor threads (they run until the process ends, so a shared library with
  them cannot be unloaded); the general-dynamic TLS model (initial exec relies on the C library's spare static TLS for
  a library loaded with dlopen); threads in the `linux-arm64-okaycc` interop run (okay-cc's C library has no
  `pthread_create`, so these programs leave that run out, `.only`; okay-ld links `.tdata` since 96.7); the Windows
  stand-ins of okay.os and okay.net for objects; a message for a thread that runs off its stack in an object.
- Unverified: real Windows (CreateThread and COFF TLS in a MinGW program: linked and checked, not run) and real ARM64
  (objects linked by lld, not run); Android's bionic with initial-exec TLS in a library loaded at run time.
- Found on the way, not fixed: `return threads_rt.Total()` in another module is refused with "`threads_rt` is a module,
  not a value" while `threads_rt.Count()` works (the module has a variable `total`; renamed in the test). Unconfirmed
  cause; needs a test of its own.

### 96.6 Written from, and IP

The System V gABI (sections, symbol types STT_TLS, SHF_TLS), the System V AMD64 psABI and its thread-local storage
supplement (R_X86_64_GOTTPOFF, the initial-exec sequence, the thread pointer's self pointer), ELF for the Arm 64-bit
Architecture (R_AARCH64_TLSIE_ADR_GOTTPREL_PAGE21 and TLSIE_LD64_GOTTPREL_LO12_NC) and the Arm ARM (MRS TPIDR_EL0,
ADRP, LDR), Ulrich Drepper's "ELF Handling For Thread-Local Storage" (variants I and II, the models), Microsoft's PE
Format specification (the .tls section, the TLS directory, IMAGE_REL_AMD64_SECREL) and its TEB documentation
(ThreadLocalStoragePointer at gs:0x58), POSIX `pthread_create` and `pthread_detach`, the Linux futex(2) and mmap(2)
pages, the Intel SDM vol. 2 encodings. Our own code; no code from GCC, LLVM, glibc, musl, MinGW's runtime or any other
project. **Possible IP conflicts:** none found.

### 96.7 okay-ld links thread-local data (AArch64)

Every OkayScript object has thread-local data since 96.2 (at least `__okay_thread_self`), so after #1637 okay-ld
refused all of the `linux-arm64-okaycc` interop programs ("unsupported AArch64 relocation 541"). okay-ld
(`tools/okaycodegen/link/link.cpp`) now links them:
- each object's `.tdata` and `.rela.tdata` are read; any other SHF_TLS section (`.tbss`) is refused, not dropped;
- AArch64 TLS variant 1: the thread pointer points at a 16-byte thread control block and the TLS block follows at that
  size rounded up to the block's alignment. No loader runs before an okay-ld program, so the linker lays out the
  main thread's block in the image itself (TCB, then every `.tdata` with its relocations applied in place), and the
  start code begins with `adrp x0, block; add x0, x0, :lo12:block; msr tpidr_el0, x0`. Programs without thread-local
  data keep their old start code byte for byte;
- R_AARCH64_TLSIE_ADR_GOTTPREL_PAGE21 (541) and TLSIE_LD64_GOTTPREL_LO12_NC (542): one 8-byte GOT entry per symbol and
  addend, after everything else, holding the TP offset of S + A (G(GTPREL(S+A))); the ADRP gets the entry's page and
  the LDR its low 12 bits scaled by 8. A GOT entry rather than rewriting the pair into MOVZ/MOVK: it is right even when
  the ADRP and the LDR use different registers;
- refused: a TLS relocation against an ordinary symbol, an ordinary relocation against a thread-local one, 542 on an
  instruction that is not a 64-bit LDR, and `.tdata` in x86-64 objects (okay-ld does not set `fs` up).
Not done: threads (okay-cc's C library has none, so no copy of the block is ever made at run time), a `PT_TLS`
program header, x86-64 TLS in okay-ld. Tests: `tools/okaycodegen/tests/test_arm64_link.cpp` (two objects sharing a
thread-local variable, a third's local one, an ABS64 inside `.tdata`, run in the simulator, plus the refusals);
`OKAY_INTEROP_TARGET=linux-arm64-okaycc run_interop.sh`: 11 passed, 0 failed (0 of 11 before). Written from ELF for
the Arm 64-bit Architecture (AAELF64: the TLSIE relocations, G(GTPREL(S+A)), Page()), Drepper's "ELF Handling For
Thread-Local Storage" (variant I, the TCB, the TP offset) and the Arm ARM (ADRP, ADD, LDR, MSR TPIDR_EL0); our own
code, no code from lld, gold, binutils, mold or any other linker. **Possible IP conflicts:** none found.

## 97. OkayInput port: gestures, pad remapping and timing (2026-12-07)

The first step of the OkayInput row (`docs/status/okayscript_migration.md`): parts of `okayinput/` that read no device
and call no OS, ported and compared with the C++; not switched on in `okay_input`. Three modules in
`okayscript/engine/okayinput/`, each with a `*_c.okay` C interface (an `export "C"` list of small local wrappers: a list
may only name its own module's functions, OS2180):

- **`gestures.okay`** (`engine.okayinput.gestures`): all of `GestureRecognizer.cpp` (tap, double tap, long press, swipe
  and its direction, pinch, two-finger rotate; the eight-finger cap, the setting fallbacks, the double-precision times
  and their float casts in the C++'s order), the name side of `Gestures.cpp` (`Fold`, `NameIndex`, `NameKey`,
  `NameLabel`, `Matches`) and `TouchMath.hpp` (`FlingTrack`, `FlingStep`, `TouchTargetReach`). The recogniser is a
  handle for C; an event's direction name is a number (none, up, down, left, right).
- **`pad_remap.okay`**: Input's stick and trigger model (`Input::ProcessStick`, `ProcessTrigger` with `Ramp`, `Curve`,
  `Clamp01` of `Input.cpp`) and a remapping block applied to a frame (`PadRemap.cpp`: `RemapControls`,
  `ProcessRemapped`, `ProcessWithOutputs` with its layers, keys and mouse buttons, stick keys and stick mouse;
  `PadRemapEntry::HasOutputs`; `PadPointer::Apply`). A block crosses as plain structs (`Entry`, `Layer`: the
  processing fields without the device line and names, C layout); the C++ keeps the file format, the device match and
  the active profiles.
- **`timing.okay`**: `InputBuffer` and `CoyoteTime` (`InputBuffer.hpp`), on the caller's state structs.

**Floats.** Three C library calls in the C++: `atan2f` (the twist angle), `expf` (the fling's slowing) and `powf` (the
response curve). okay.math's float versions are correctly rounded; glibc's are sometimes one unit in the last place off
(first run: 11 of 60,000 curve calls, 17 of 40,000 fling steps, and twists that drifted by it in 10,002 of 119,707
recogniser calls). The tests therefore compute those three on the C++ side in double and round once, on every platform
(what physics_collide_compare does on Windows); the engine's C++ with the C library's float functions can differ from
the port in that last bit. A NaN made from two infinities in `FlingTrack` comes out with the other sign bit (the C++
`ffc00000`, the port `7fc00000`); the fling check takes any NaN as equal to any NaN there. So does the pad remap
check for mouse movement: on AArch64, g++ writes `y -= v * step` as `y + (-(v * step))`, which flips the sign of a
NaN made by the multiply (the C++ `ffc00000`, the port `7fc00000`, which subtracts); IEEE 754 leaves a NaN's sign open.

**Results** (`tests/okayscript_compare/interop/okayinput_gestures_compare.cpp`, `okayinput_pad_remap_compare.cpp`,
`okayinput_timing_compare.cpp`, run by `okayscript/native/tests/run_interop.sh`): 119,943 recogniser calls over 3,000
random touch streams (14,266 gestures: 1,533 taps, 418 double taps, 1,644 long presses, 1,760 swipes, 4,599 pinches,
4,312 rotates; exact edge times, up to ten fingers, cancels, drops, resets, odd settings), 20,408 gesture names, 40,000
finger-maths cases; 60,000 stick and trigger calls, 120,000 frames through random blocks (39,736 with outputs, 20,080
in a layer), 60,000 pointer frames; 360,000 buffer and coyote calls. 0 differences, every float the same bits. Run as
linux-x64 objects, as a shared library and as windows-x64 code through the stand-ins; the linux-arm64 objects build.

**Planted bugs.** 8 one-line changes (`<=` made `<`, a separator dropped from the name fold, the finger cap, the
double-tap gap, "past half", the layer number, a stick-key threshold, the stall cap): 7 caught. The one missed is
equivalent (`dt > 0.25` made `>=`: at exactly 0.25 both give the same step). The first version of the tests missed the
`<=` edges; exact setting times and exact half pulls were added to the inputs and they are caught now.

**Speed** (default level, each call through the C boundary against the C++): a gesture sample 3.9x the C++ time, a
remapped frame 2.5x. Not tuned.

**Language gaps found.** None blocked the port. (1) An `export "C"` list names only its own module's functions, so each
`*_c.okay` has one-line wrappers. (2) A struct field with no starting value must be named in every literal (OS2010), so
the recogniser's state fields all carry starting values.

**Not done.** `ActionSet` and `InputActions` (bindings and action evaluation, about 1,950 lines of C++ with string
keys), the remap file (`ParsePadRemap`, `WritePadRemap`), `PadProfiles`, `RemapModel`, `ControllerMapping`, the
recorder's encoding (`InputRecorder.cpp`), `VirtualOutput`'s pure logic; then switches in `okay_input` as the engine's
Input row has. A real Windows and a real ARM64 run.

**Written from** our own C++ (`okayinput/src/GestureRecognizer.cpp`, `Gestures.cpp`, `Input.cpp`, `PadRemap.cpp`,
`okayinput/include/okay/Input/TouchMath.hpp`, `InputBuffer.hpp`), itself written from plain physics (exponential decay)
and the platforms' public touch-target guidance named in `TouchMath.hpp`. Our own code; no other project's code.
**Possible IP conflicts:** none found.

### 97.2 OkayInput port, part 2: actions, bindings and the remap file (2026-12-07)

The second step of the OkayInput row: the action layer and the remapping profile file, ported and compared with the
C++; still not switched on in `okay_input`. In `okayscript/engine/okayinput/`:

- **`actions.okay`** (`engine.okayinput.actions`, C interface `actions_c.okay`): `ActionSet.cpp` (processors: parse,
  text, apply with Smooth's memory per controller slot; interactions: parse, text, progress and the phase machine of
  `RunInteractions`; the player's response, `ShapeResponse`; the set itself: maps, schemes, actions, composite and chord
  bindings, `Eval`/`EvalAction`/`Update` with consuming and blocking maps, held chords that keep their keys,
  per-controller reads, on-screen contributions, hold-to-toggle, press timing and phase events; `PushMap`, `PopMap`,
  `Consumed`; the editing calls; `Rebind`, `Conflicts`, `SetBindings`, `AuthoredBindings`, `ExportOverrides`,
  `ImportOverrides`, `ResetOverrides`, `ResetOverride`) and the `InputBinding` part of `InputActions.cpp` (`Parse`,
  `ToString`, `Label`, `Value`, `Vector`, the saved "a;b" list, `SetResponse`'s limits). No device is read: what Input
  and Gestures report this frame comes in as one plain struct (`Devices`: each key as `GetKeyGameExact` sees it, mouse
  buttons, wheels and movement, each controller's buttons, triggers and sticks, the gestures that happened, the device
  used last), and the accessibility setting as a `toggle` flag per action. Phase events carry the action's index; the
  callbacks (`Subscribe`) and the Prefs store (`SaveOverrides`/`LoadOverrides`) stay C++, as does InputActions' global
  glue (its registry of code definitions, the read-only view, InputRuntime's players).
- **`keys.okay`**: Input's key and button names (`KeyFromName`, `IsKnownKeyName` and its table, `KeyName`,
  `GamepadButtonFromName`, `GamepadButtonKey`, `GamepadButtonName`, `GamepadButtonLabel` for each pad family).
- **`text_bytes.okay`**: cutting text byte by byte (see the gaps below), shared by actions.okay and pad_remap.okay.
- **`pad_remap.okay`**, extended in place: the profile file (`ParsePadRemap` with its error text, line numbers and
  warnings; `WritePadRemap`; `ParseDecimal`, `Decimal`, `KeyToken`, the device line), on `Profile`/`Block`/`NamedLayer`
  built from part 1's `Entry` and `Layer`.

**Floats.** As in 97: `expf` (Smooth) and `powf` (Curve) are computed on the C++ side in double and rounded once. One
more case: a set adds up readings, and when two NaNs of opposite sign meet in a `+` or a `*` the one that comes out is
the one the compiler put first (C++ lets it swap the operands; GCC does, in `x*x + y*y`), so the sets check takes any
NaN as equal to any NaN; every other value has the same bits. Two C++ details are kept as the x86-64 build gives them:
`std::atoi` as glibc's (`(int)strtol` with a 64-bit long), and `(int)` of a float that does not fit (a multitap count)
as `cvttss2si` (INT_MIN).

**Results** (`tests/okayscript_compare/interop/okayinput_actions_compare.cpp`, `okayinput_pad_remap_file_compare.cpp`):
20,340 key and button names; 106,000 binding cases (40,000 texts, 19,431 of them bindings, in other cases, spacing,
with "@n", damaged with any byte; their text and label in every pad family; the saved list; 60,000 readings on 3,000
fed device frames); 30,000 processor, step-list, interaction and response cases (14,112 steps accepted, each applied
to runs of values with NaN and infinities on random slots); 1,500 random sets over 60,000 frames (87,573 phase events,
19,928 presses) with 20,047 random calls between frames (contexts, contributions, schemes, rebinds, conflicts,
override text exported and imported and damaged: 323 lines applied, resets, removing and renaming actions, maps and
schemes) and the timing questions after every frame; 37,916 profile texts and written profiles (15,667 read, 14,333
refused with the same error and line, every statement's right and wrong arguments, damaged texts, profiles written and
read again, and 4,000 profiles built field by field with odd values). 0 differences. Run as linux-x64 objects, as a
shared library and as windows-x64 code through the stand-ins; the linux-arm64 objects build.

**Speed** (default level, through the C boundary): an action set's frame 8.6x the C++ time, a binding parsed 3.3x, a
profile read, dumped and written 3.8x. Not tuned (the claim lists are rebuilt as lists per call, and interactions are
copied to be changed).

**Language gaps found** (worked around, the compiler not changed): (1) okay.text's `Trim` and `s[a..b]` panic when a
cut is not on a UTF-8 character boundary, and engine.core.text_util's byte helpers take `unsigned char[]`, which a
`string_view` cannot be passed as, so `text_bytes.okay` cuts with `ByteRange`; (2) `string == string_view` is refused
(OS2002): `.AsStr()` on the left; (3) `ref` cannot name a place inside a place (`s.actions.At(i).bindings.At(j)`,
OS2161): two `ref var`s; (4) a `ref var` that is still alive when its owner is lent to a call is a move (OS2059):
scoped blocks; (5) a module function named `Joined` is read as the query method of that name (`a.Joined(..)`, OS2001):
named `JoinList`; (6) `in` is a keyword, so not a parameter name.

**Not done.** `PadProfiles.cpp`, `RemapModel.cpp`, `ControllerMapping.cpp`, the recorder's text (`InputRecorder::Text`
and `StartPlayback`), `VirtualOutput`'s pure logic; InputActions' glue around the table; then switches in `okay_input`.
A real Windows and a real ARM64 run.

**Written from** our own C++ (`okayinput/src/ActionSet.cpp`, `InputActions.cpp`, `Input.cpp`, `PadRemap.cpp`,
`okayinput/include/okay/Input/Input.hpp`, `ActionSet.hpp`, `PadRemap.hpp`) and the C++ standard library's descriptions
of the calls it uses (`std::isspace`, `std::tolower`, `std::atoi`, `std::atof`, `printf`'s `%g`). Our own code; no
other project's code. **Possible IP conflicts:** none found.

### 97.3 OkayInput port, part 3: controllers, the Controls model, the recorder and virtual output (2026-12-08)

The third step of the OkayInput row: the rest of `okayinput/`'s pure logic, ported and compared with the C++; still not
switched on in `okay_input`. In `okayscript/engine/okayinput/`, each with a `*_c.okay` C interface:

- **`gamepad_info.okay`**: all of `GamepadInfo.cpp` (`ClassifyGamepad` with its USB id table, the host's controller
  type, the name, the maker and the shape; `FamilyName`, `GlyphStyleOf`, `CoarseFamily`, `FormatUsbId`,
  `PadButtonName`, `PadExtraName`). Needed by the profiles and the setup prompts.
- **`controller_mapping.okay`**: all of `ControllerMapping.cpp`: `ApplyMapping`, the one-line text (`Serialize`,
  `Parse` with the C library's `strtol` rules: white space and a sign before the digits, a zero byte ending the token as
  `c_str()` does), `MappedCount`, `BuildGenericMapping`, `DeviceKey`, and Controller Setup (`Begin`, `Feed`, `Skip`,
  `Back`, `Cancel`, `Prompt`). `Mapping` and `Logical` have the C++ layouts.
- **`pad_profiles.okay`**: `PadProfiles.cpp` as one `Profiles` value instead of statics: connect and disconnect with the
  notices, `Update` (driving the slot's setup), the texts (`ButtonName`, `BindingLabel`, `Describe`, `RawText`,
  `BatteryText`), `BeginSetup`, `SaveSetup`, `ClearSaved`, `HasSaved`, `SaveMapping`, `LoadMapping`, the event queue and
  the requests (lightbar, trigger rumble with `std::clamp`/`std::max`'s NaN and -0, swap, mirror). The Prefs entries it
  reads and writes (`padmap.<device key>`) are its `store` and the notices the C++ hands to the toast handler are its
  `toasts`; what Input says (the game's pad family, the last controller) comes in as numbers.
- **`remap_model.okay`**: all of `RemapModel.cpp` (`RemapOverlap`, `RemapRows`, `RemapDirectionChoices`,
  `RemapConflicts`, `RemapAllConflicts`, `RemapBind` with cancel, swap, unbind and allow) on a plain table of actions,
  with InputActions' `Find`, `Rebind` and `SetBindings` ported on it; a binding list given to an action reads back as
  InputActions' view shows it (through its saved text; a four-key direction with a nameless key as none).
- **`recorder.okay`**: `InputRecorder.cpp` but the copy to and from Input's state: the frames and switches, `BeginFrame`'s
  step (it says which frame the C++ puts back), `Text`, and `StartPlayback`'s reading through `std::istringstream`. The
  port follows libstdc++'s `>>` as the x86-64 build gives it: the sentry and its fail and end-of-text bits, the
  characters `num_get` gathers for a float (one point, one `e` after a digit, a sign after it, leading zeros as one)
  then `strtof` on all of them (too large: the largest float and a failure), `>> int` read as a long and failed outside
  int, `>> unsigned` with a minus that wraps; `std::getline`, `std::atoi`, `std::strtoull` on `c_str()`.
- **`virtual_output.okay`**: the portable part of `VirtualOutput.cpp`: the Windows key tables both ways, `Describe`,
  `ToWinInput`, `OutputRequested`, `KeyboardRules::From`, and the controller (held counts, the queue checked against
  what was sent, the hook's decisions with the loop guard and Ctrl+Alt+Pause, releasing on off, a profile change, the
  panic call, the crash handler and closing). One value used from one thread: the spin lock and atomics are not needed;
  what the C++ hands its sink and its log is written to `trace`. The Windows calls and the hook threads stay C++.
- **`text_bytes.okay`**, extended: `FindText`, `CStr`, `Strtol`, `Atoi` (moved from actions.okay), `Strtoull`, and
  `FromC`/`ToC` for the C interfaces (the copies in `actions_c.okay` and `pad_remap_c.okay` now use them).

**Results** (`tests/okayscript_compare/interop/okayinput_controller_compare.cpp`, `okayinput_profiles_compare.cpp`,
`okayinput_remap_model_compare.cpp`, `okayinput_recorder_compare.cpp`, `okayinput_virtual_output_compare.cpp`): 32,679
classifier and name cases (every USB id row, names built from the words it looks for and damaged); 320,000 mapping cases
(written, read back right, damaged and as random token lines with signs, white space and zero bytes: 8,794 read; random
raw states through random mappings; generic guesses; device keys); 853,232 checks over 3,000 Controller Setup sessions
(224 finished); 447,292 checks over 1,500 profile sessions (13,719 connects, 43 setups saved, damaged saved text);
45,003 checks of the Controls model on the C++ InputActions (15,002 rebinds, 5,811 done, every way of resolving);
83,849 recorder checks (texts written, damaged and made of odd numbers: 1,184 of 6,000 read; playback); 74,512 table,
event and rule cases and 178,776 controller checks (34,876 events sent). 0 differences, every float the same bits. Run as
linux-x64 objects, as a shared library and as windows-x64 code through the stand-ins.

**Planted bugs.** 11 one-line changes (a key bound, the point after an exponent, the press threshold, a token's index
limit, a USB id row, the repeat check, the movement cap, the event queue's length, `std::max`'s operand order, the
unbind's fall back to defaults, a four-key overlap): 10 caught. The first tests missed three; the id table rows, the
odd recorder numbers and frame heads that read were added and two are caught now. The one missed (a repeat press of a
key not sent down) needs the crash-handler release and then a held mapped key's auto-repeat; the sessions do not reach it.

**Speed** (default level, through the C boundary, the raw state copied into lists per call): a mapping applied 12x the
C++ time, a mapping text read 2.7x, a pad frame through virtual output 6.4x, a profile update 18x, every conflict of
the table 2.9x (36x before the actions stopped being copied per pair), a recording read 52x and written 34x (`%g` and
the reader's number scanning). Not tuned.

**Language gaps found** (worked around, the compiler not changed): (1) `export "C"` entries of an imported module are
not in the importing program's object: a program that needs two C interfaces links both objects (the remap test lists
pad_profiles_c.okay and remap_model_c.okay); (2) a string field cannot be appended to while another field of the same
struct is read in the same call (`e.text.Append(e.name)`, OS2049): copy first (section 98, merged after this was
written, may have lifted this; not tried again); (3) a fixed array cannot be made with
zeros as an expression (`int[256]()`): a struct holding it; (4) a `string_view` constant is refused (OS2002): functions;
(5) a `List` field cannot be moved out (OS2058): `.Copy()` and a new list; (6) as 97.2's (3), `ref` cannot name a place
inside a place (`(*P(h)).setup.At(i)`): the call moved into the module.

**Not done.** InputActions' glue around the table and the toast and Prefs links of the profiles; then switches in
`okay_input`. A real Windows and a real ARM64 run (the linux-arm64 objects were not built this time).

**Written from** our own C++ (`okayinput/src/GamepadInfo.cpp`, `ControllerMapping.cpp`, `PadProfiles.cpp`,
`RemapModel.cpp`, `InputActions.cpp`, `InputRecorder.cpp`, `VirtualOutput.cpp` and their headers; the Windows tables
were written there from Microsoft's public scan code and virtual-key documentation) and the C and C++ standard
libraries' descriptions of the calls the C++ uses (`strtol`, `strtoull`, `strtof`, `atoi`, `std::getline`, `num_get`'s
reading of numbers, `std::clamp`, `std::max`, `printf`'s `%g`, `%.2f`, `%02X`, `%+d`). Our own code; no other project's
code. **Possible IP conflicts:** none found (the virtual-key and scan code values are Windows interface facts, already in
the C++ and recorded there).

## 98. Two `ref`s to different parts of one value (2026-12-07)

Ported engine code copied values out and back because the checker treated a lent place as its whole variable: in
`Basis(c.n, ref c.t1, ref c.t2)` the read of `c.n` was OS2049, and a `ref` local into `w.bodies` ended when `w.steps`
changed (OS2059). Built on the local branch `claude/okayscript-borrows`.

### 98.1 What was there

`ExclusiveCheck` (Check.cpp) already let two `ref`s to different fields or different constant array items through
(`Swap(ref c[0], ref c[3])`), but any aggregate read of the same variable was refused, and a place reached through a
call with a `ref` result (`xs.At(i)`, `xs[i]`) had no variable at all, so it was **not checked**:
`Apply(ref xs.At(i), ref xs.At(i))` and even `Grow(ref xs.At(0), ref xs)` were accepted (Grow could push, move the items
and leave its first argument pointing at freed memory). The report said `Apply(ref sb.At(a), ref sb.At(b))` was
refused; on main it was accepted without any check. The ref-local rule (`ChangedPlace`) ended every `ref` local into a
variable whenever any part of the variable changed.

### 98.2 The design: places as steps, and one compare for List items

A place is its root variable and its steps from there: `.f` a field, `[k]` an array item at a constant index, `[?]`
one at an index not known while compiling, and `@i` an item of a List reached through okay.collections' `At` or `Get`
(the two calls that name an item without moving the others). Any other call with a `ref` result (a Map's `At`, which
may add the key and grow the table) stands for its whole receiver. A `ref` local stands for the place it names (its
variable and the steps it was made from). Two places of one variable are compared step by step:

- different fields, or array or List items at different constant indexes: **apart**, allowed (fields of a struct
  never overlap; there are no unions);
- one is a prefix of the other, or the same index expression twice (`xs.At(i)` and `xs.At(i)`: the same constant, or the
  same variables, fields, casts and operators, no call): **the same**, OS2049 while compiling;
- they differ only in List items whose indexes are not known to differ (`xs.At(i)`, `xs.At(j)`): **maybe**.

For *maybe* the checker records a check on the call: the lowering compares the two addresses just before the call and
panics ("the same List item is given twice to one call that changes it with `ref`") when they are the same item. It is
one subtraction and one compare per pair. A place that is a field of the item (`ref xs.At(i).v`) is compared through its
item (its address minus the field's offset, worked out while checking), so `ref xs.At(i).v` and `ref xs.At(j)` panic
only when i == j, and `ref xs.At(i).v` with `ref xs.At(i).w` is apart without a check. Two different Lists can never
give one address (each has its own buffer); an item of size 0 is never checked (two such are never in conflict). The
same check runs when a function runs while compiling (CompileTime.cpp: a compile error that names the panic).

Why a check while running and not a library call such as `xs.Pair(i, j)` that returns two `ref`s: OkayScript has no
value that holds two `ref`s, the call sites the ports need are already written as `F(ref xs[a], ref xs[b])`, and the
check is the same cost as the bounds check `At` already makes. The compare only covers places given in the call itself:
a `ref` local that may be the same item as an argument (`ref var p = xs.At(i)` then `F(ref p, ref xs.At(j))`) is
refused while compiling (OS2049, with a note saying so), and a call of a C function never gets the check (refused
instead).

Reading another argument from the lent variable follows the same steps: `Basis(c.n, ref c.t1, ref c.t2)` reads a field
apart from both, so it is allowed; `Basis(c.t1, ref c.t1, ..)` is still OS2049. A read that may be the same List item as
a lent one (`F(ref xs.At(i), xs[j])`) gets the same check (an aggregate is passed by its address).

**The ref-local gap.** A `ref` local keeps its steps (VarInfo::lentPath). A change to its variable ends it only when the
changed place is not apart from it: after `ref var b = w.bodies.At(0)`, `w.steps += 1`, `w.gravity[0] = 1` and
`w.asleep.Push(..)` leave b usable; `w.bodies.Push(..)` or `w = ..` end it (OS2059, as before). This works with the
loop rule of the physics part 2 branch (a `ref` local whose block ended is not counted), which only skips names out of
scope.

### 98.3 Also fixed

`stats.Total()` (a module's function whose name is also a query step: Total, Any, CountOf, ..) was read as a query over
a value named `stats` and refused with "`stats` is a module, not a value"; `stats.Count()` worked because Count is not
a query step. The report (`threads_rt.Total()`) reproduced. A query's source that is a module's name or an enum's name
is now not a query (`NamesNoValue`).

### 98.4 Tests and results

New: `run/ref_parts.okay` (fields read and lent together, two List items by `At` and `[ ]` at run-time indexes, fields of
one item, items of two Lists of one struct, a `ref` local kept across changes to other fields and another List),
`run/module_query_name/` (a module's Total and Any called through its name, and a real query beside them),
`panic/ref_same_item.okay` (equal indexes: the panic and its trace), and bad/: `ref_same_field` (the same field twice),
`ref_field_read_lent` (a lent field read), `ref_same_item_index` (the same index expression twice),
`ref_item_and_list` (an item and its List: the hole above), `ref_local_list_push` (a `ref` local across a push to its
List), `ref_local_maybe_item` (a `ref` local that may be the item), `ref_map_at_twice` (a Map's At twice),
`ref_same_item_const` (the check while compiling).

**The physics port uses it** (merged from main, design note 95 part 2): solver.okay's four per-contact loops (warm
start, velocity, restitution, position) and joint.okay's WarmStart, SolveVelocity and SolvePosition no longer copy the
two solver bodies out of the island's list and back; each loop body became a function (`SolveContact(ref c,
ref sb[c.a as unsigned long], ref sb[c.b as unsigned long], ..)`, `WarmStartOne`, ..) with the same float operations
in the same order. A contact's and a joint's two slots always differ (two different bodies), so the check never fires.

**Results** (`okayscript/native/build.sh --test`, after merging main with the physics part 2): native programs 329
(linux-x64), 327 (linux-arm64, simulator), 330 (windows-x64, stand-ins) passed, 0 failed; panic programs 74 / 70 / 70,
0 failed; bad programs 643 on each target, 0 failed; interop programs 61 (linux-x64), 61 (shared), 58 (stand-ins)
passed, 0 failed, with `physics_world_compare` still 400 worlds, 0 differ (60,074 steps, every body, joint and contact
pair the same bits); bench_check: no benchmark more than 2% above its baseline. The wiki examples: 423 of 423. The speed
of the physics port without the copies was not measured.

### 98.5 Not done, unverified

- Two `ref` locals into one List at once (`ref var a = xs.At(i)`, `ref var b = xs.At(j)`): the second `At` still ends
  the first (OS2059). It would need the same compare when the second is made and a rule that the two stay items; the
  ports can pass `ref xs[i], ref xs[j]` to a function instead.
- Slices: `F(ref s[i], ref s[j])` on a slice is not checked (as before): two slices can view the same memory, so the
  root variable says nothing. Unchanged by this note.
- A place reached through a class object (`o.inner.v`) is compared by its root variable as before; two variables that
  refer to one object are not seen as the same (design note 38's busy flags guard objects while the program runs).
- Two read-only copies stay in the physics port (solver.okay's contact setup and joint setup read `A = sb[..]`,
  `B = sb[..]` without writing back): two `ref` locals into one List are not allowed (above).
- windows-x64 and linux-arm64 were run through the exit test only (stand-ins and the ARM64 simulator), not on a real
  machine.

### 98.6 Written from, and IP

General compiler ideas: places as paths from a root variable (the access paths of alias analysis, as in textbooks on
data-flow analysis) and a run-time exclusivity check where the compiler cannot prove two places apart. Our own code;
no code from any other compiler. **Possible IP conflicts:** none found.

### 98.7 A literal that reads the lent value is a copy (2026-12-07)

The Game UI port (its design note, "Language findings") wrote three pushes through a local because
`g.traps.Push(Trap { restore = g.focus })` was OS2049: the literal's argument mentions `g`, and the read rule above only
let a number or a place apart from the lent one through. The refusal was false: a struct, array or tuple literal is a
new value built in its own place before the call starts, and what it reads is copied into it then, so nothing in it
can see the push move the List's items. Such a literal now counts as a copy (`BuiltCopy`, Check.cpp) when it only
reads: its parts are numbers, names, fields, array items, List items through `At`, `Get` or `[ ]` (which move
nothing), casts, operators and other such literals. A literal with any other call in it is still refused, since that
call could change the lent variable before the borrowing call starts (`xs.At(0).items.Push(Item { n = Grow(ref xs) })`:
Grow may move the item the push is about to use). An item of the List itself given as it is (`b.verts.Push(b.verts[0])`)
is passed by its address and stays OS2049.

Tests: `run/push_literal_reads_own.okay` (struct, nested, array and tuple literals reading fields, array items and the
same List's items, and a `ref` call with a literal copy of the lent field); bad/ `push_literal_call_lent` and
`push_item_of_same_list`.

**Not done (found while checking this):** a *number* argument is let through without looking at what it calls, so
`xs.At(0).items.Push(Grow(ref xs))`, where Grow pushes to xs, is accepted though the receiver item may move while the
argument is worked out. It was so before this section; closing it needs the same "changes nothing" walk for numbers,
and the ports should be checked against it first.

Written from our own checker; general compiler ideas only. **Possible IP conflicts:** none found.

**The Game UI port's other two findings (section 99), fixed with this.** The `switch` in `RingStep` that crashed
through the export list: not the switch itself but x86-64's frame (OkayCodegen `x64/select.cpp`, slotCount), which
gave a slot only to values seen in integer operands; the float parameter `t`, seen only as a call's float argument,
had none, so its spill before the call wrote over the saved rbx, and the C wrapper then read through a float's bits.
The jump table only made the function small enough for the two to meet. Slots now come from the register homes and
the float parameters, as on ARM64 (test: interop/float_param_spill, which crashed before). `fo.First(...)` through an
alias was the query-step read of 98.3, already fixed there; a chain on such a function's result
(`s.First(6).Keep(..)`) is now a query too (test: run/module_alias_names). The port's original `switch`, `First` and
`Last` compiled and compared with ui_focus_compare: the same output as the C++.

## 99. Game UI port, step 1: focus, frame transforms, the keyboard lift, inventory hit tests, batching (2026-12-07)

The first step of the Game UI row (`docs/status/okayscript_migration.md`): the pure logic of `engine/src/UI/`, ported
and compared with the C++ bit for bit; not switched on in the engine (the C++ stays the engine's code). Five modules in
`okayscript/engine/ui/`, each with a `*_c.okay` C interface:

- **`focus.okay`**: all of `FocusGraph.cpp` (nodes, links, traps, tab and reading orders, directional moves with the
  three wrap modes, FocusScore) and the pure parts of `UIFocus.cpp` (which device moved focus and so whether the ring
  shows, the manual pulse clock, the pulse alpha, the accessibility rules applied to a ring style). `std::stable_sort`
  is an insertion sort, which gives the same order for any strict weak order. ResolveUIFocusStyle's theme lookup (a
  walk of GameObjects) stays C++; the port takes the theme's style as input.
- **`frame_transform.okay`**: all of `UIFrameTransform.cpp`. The scene facts it reads (each widget's resolved rect, its
  UIFrame's rotation, scale and pivot, its UI parent) come in as a slice of `Frame` records with the parent as an index.
- **`layout.okay`**: `UIKeyboardLift` from `UILayoutUpdate.cpp`; the rest of that file walks the scene.
- **`inventory_input.okay`**: the hit tests of `InventoryInput.cpp` (HotbarLayout, ChestLayout and CraftingLayout's slot
  positions and picks). The layout builders and the mouse and drag handlers read components, Input and InventoryOps
  and wait for the scene's C boundary (note 92).
- **`batcher.okay`**: the batching decisions of `UIBatcher.cpp`'s BatchPainter: every draw call into quads (rects,
  outlines, Bresenham runs for lines, points, image copies turned and flipped, raw triangles), shelf packing on the
  atlas pages with doubling up to 4096, when the pending triangles are handed over, and the backend's clip. Instead of
  calling a backend it writes a list of events. Not ported: pass-through mode, font atlases, LoadTextureSized and the
  path cache (the caller keeps the entry), the pixel copies.

**Tests** (`tests/okayscript_compare/interop/ui_*_compare.cpp`). The engine's own `.cpp` files are compiled into each
test unchanged. Three tricks keep the rest of the engine out: `FocusGraph.cpp` and `UIBatcher.cpp` need almost nothing
(the batcher test gives a recording backend and stubs `Image::Load` and `UIDownscaleImage`; the focus test holds the
accessibility settings); `UIFrameTransform.cpp` is included after macros rename `GameObject`, `GetUIScreenRect` and
`OwningUIParent` to a table of random test widgets; `UILayoutUpdate.cpp` and `InventoryInput.cpp` are linked with one
section per function and `--gc-sections`, so their uncalled scene code and its missing symbols are dropped. That works
with the GNU linker on ELF only, and four of the tests need okayinput's headers (`.cxxflags`, which the MinGW run does
not read), so only the batcher test is in the windows-x64 run; the windows-x64 code of all five runs through the
stand-ins.

**Results**, 0 differences each, every float the same bits (a NaN only as a NaN: its sign is not the source's choice):
focus: 300 random graphs, 36,000 calls of 11 kinds (adds with new, automatic and repeated ids on grids so rows tie,
removes, enabling, links, traps pushed and popped, focus set and moved with random wrap options), 4,800 whole-graph
checks (nodes, candidates, both orders, First, Last and 330,726 moves from every node in six directions); 50,000
FocusScores with NaN, infinities and -0; 20,000 accessibility settings; 50,000 pulses; 20,000 UIFocus calls. Frames:
44,692 widgets in 6,000 random forests (loops back to an ancestor, missing rects, NaN, infinite, zero and negative
rotations, scales and pivots), their maps and corners and 268,152 screen points, and 60,000 sets of Mul, RotateScale
and Invert. Keyboard lift: 200,000 fields. Inventory hit tests: 60,000 layouts and 1,800,000 points. Batcher: 500
random sequences (80,000 draw calls), 34,615 backend calls with 1,373,040 vertices, page 1 grown 145 times and to 4096
in 111 uploads, 1,477 own textures, 5,227 clips. Run as linux-x64 objects, as a shared library and as windows-x64 code
through the stand-ins; linux-arm64 objects built. The batcher program also links with MinGW as a windows-x64
program and passes `check_pe --linked`; it was not run (no Windows here).

**Speed** (`--release` objects, each call through the C boundary against the C++ compiled into the test, best of 5, a
shared and loaded machine): a focus move on a 48-node grid 1.85x the C++ time, a screen point into a widget under 8
turned frames 1.45x, a filled rect into the batch 6.2x (each vertex is a 20-byte struct pushed onto a `List` one at a
time, against the C++'s one `resize` and four stores; a `List` reserve-and-write path would be the fix). So this
port is a proof of the same results, not a replacement yet.

**glibc's sinf and cosf are not correctly rounded.** okay.math's float `Sin` and `Cos` are; glibc's differed in the last
bit on 25,837 of 2,000,000 probed angles (degrees times pi/180, up to a million degrees), so the first runs of the
frame, batcher and pulse comparisons differed by one or two units in the last place (2,748 of 60,000 rotations). The
tests now compile the engine's code with `sin` and `cos` of a float computed in double and rounded once (equal to
okay.math's on all 2,000,000), as the physics test already did on Windows (note 95). The engine itself keeps the C
library's, so an engine switched to this port would turn UI frames by up to an ulp differently; nothing visible.

**Language findings.** (1) OS2049 three times: a `List` push cannot read the same struct in its arguments
(`g.traps.Push(Trap { restore = g.focus })`, `b.outVerts.Push(b.v[k])`); a local first. (2) A function named `First`
or `Last` in a module could not be called as `fo.First(...)` from another module ("`fo` is a module, not a value",
OS2001); renamed `FirstNode` and `LastNode`. (3) A `switch` on module constants with `default: return` in `RingStep`
crashed (SIGSEGV inside the function) when called through the export list; a small program with the same shape did
not crash, so it is not reduced yet; written as `if`/`else if`. The compiler was not changed.

**Not done.** UILayoutUpdate's scene walk and UIKeyboardAvoid, ResolveUIFocusStyle's theme lookup, InventoryInput's
layout builders and handlers, the batcher's font atlases and pass-through mode, and the drawing files (`UIRenderer.cpp`,
`UIScenePass.cpp`, `UIGameHudDraw.cpp`, `UIAppPartsDraw.cpp`, `UIWidgetsMoreDraw.cpp`, `UIImageScale.cpp`), which call
the renderer and stay C++. A real Windows and a real ARM64 run.

**Written from** our own C++ (`engine/src/UI/`), itself written from the W3C's descriptions of sequential focus
navigation and tabindex, textbook 2D affine maps, the platforms' documented keyboard behaviour (Android's adjustPan),
SDL's documented drawing rules and Bresenham (1965). No other engine's or UI library's code was read. Our own code.
Possible IP conflicts: none found.

## 100. Visual Scripting port, step 1: values, literals, declared types, pin types, signatures, the .okayvs text (2026-12-08)

The first step of the Visual Scripting row (`docs/status/okayscript_migration.md`), which was "blocked" on dynamic
values. The survey of the 18,727 lines found that most of the folder is not logic that can move on its own yet:

- **Scene and runtime glue (stays C++ for now).** `NodeGraph.cpp` (the node factory, Pull and Run, suspension, the
  debugger hooks), the ~500 node classes in the `Nodes*.hpp` headers (each reads or changes GameObjects, components,
  physics, audio, input, the story system), `VsApi.cpp`, `VsBuiltins.cpp`, `VsCustomNodes.cpp` (custom nodes run
  OkayScript snippets through the VM), `VsVariables.cpp` (scene and global variable tables keyed by `Scene*`),
  `VsDebug.cpp`, `ActionGraph.cpp` (reads the ActionList component). They wait for the scene's C boundary (note 92)
  and a decision on how a graph's nodes would be dispatched from compiled code.
- **Data shared by the editor, runtime and checker (stays in one home, C++).** The node table of `VsTypes.cpp` (about
  600 rows plus `library_rows.inc` and `gplib_rows.inc`), with the quick blocks, API entries, built-ins and custom
  nodes added at run time. A second copy would break rule 19c.
- **Pure logic (ported).** The value on a wire and every conversion, the literal text of declared values, declared
  types, the pin-type rules, function signatures and the `.okayvs` quoting and references. These are what the
  graph's text, the Inspector, the checker and every node lean on, so they are the base the later steps build on.

Four modules in `okayscript/engine/visualscript/`, with three C interfaces (`value_c.okay`, `pin_types_c.okay`,
`okayvs_text_c.okay`):

- **`value.okay`**: `VsValue.hpp` as data: the eight kinds, `AsFloat`, `AsBool`, `AsVec3`, `AsColor`, `AsString` with
  `FormatNumber` (`%f` through okay.text's `AppendFixed`, then the zeros trimmed) and `HexColor` (lround), `VsParseFinite`
  (C's `strtof` on the whole text: decimal through `ParseF32Status`, hexadecimal rounded once here from the exact
  value with a sticky bit, because `ReadF64Prefix` then a cast would round twice), `VsKindName`, and the binary form a
  value crosses the C boundary in. Two design differences, neither visible in what these functions return: a list or
  map is a tree the value owns (the C++ shares them through `shared_ptr`; nothing ported here shares one, and
  `VsSameValue`'s identity test stays with the runtime), and an object reference carries the name and the alive flag the
  host found, because the port cannot look the scene up (`VsObjectName`, `VsObjectAlive`, `VsComponentName`,
  `VsComponentAlive` are the host's answers, as the frame-transform port takes the scene's facts as input, note 99).
  Maps keep their entries sorted by the key's bytes, as `std::map<std::string>` does.
- **`decl.okay`**: all of `VsDecl.cpp` (scope names, `ParseVarType` and `VarTypeText`, the literal writer and reader
  with the 16-level, 100,000-item and 1 MB limits and the same "(at character N)" messages, `VsDescribe`,
  `VsDefaultFor`, `VsDeepCopy` with its 64-level cut, `VsCoerce` with its in-place conversion and 32-level limit,
  `VsParseTyped`, `VsCompare`) and `DeclOutType` / `DeclInType` of `VsTypes.cpp`. Numbers in literals are read as
  `strtod` reads them (`ReadF64Prefix` on the text up to its first NUL byte, as `c_str()` ends there) and cast to float.
- **`pin_types.okay`**: the pin letters, `PinTypeName`, `PinCompatible`, `ConversionHint`, `PinTypeFromName`,
  `ConstType`, `FunctionNameOf` and `ParseFunctionSignature` with its error texts and the partial result it leaves.
  `VsValidIdent` (VsDecl.cpp) and `ValidName` (VsTypes.cpp) are the same rule; the port has one (`ValidName`).
- **`okayvs_text.okay`**: `TokenizeLine` (two passes: with escapes, then the old escape-free way when a quote never
  closes), `QuoteText`, `QuoteIfNeeded`, `ParseQuoted`, and `VsRefs.hpp` (`@self`, `@guid:`, `@prefab:` and the other
  asset prefixes, `VsBareAsset`, `VsClipToken`, `VsExtOf`, `VsExtOk`, `VsUpgradeRefString` without a scene).

**One engine change.** The four quoting functions moved unchanged from `NodeGraph.cpp` to a new
`engine/src/VisualScript/VsQuote.cpp` (declared in `NodeGraph.hpp` as before), so a test can compile them without the
node factory: compiling `NodeGraph.cpp` pulls in every node header, and the first try at that was killed for lack of
memory.

**Tests** (`tests/okayscript_compare/interop/visualscript_values_compare.cpp`, `visualscript_types_compare.cpp`,
`visualscript_text_compare.cpp`). The engine's `VsDecl.cpp`, `VsTypes.cpp` and `VsQuote.cpp` are compiled into them
unchanged; `VsTypes.cpp`'s node table and checker are dropped by one section per function and `--gc-sections` (GNU
linker on ELF, so these are not in the windows-x64 run; the windows-x64 code runs through the stand-ins). The scene
lookups are fixed stand-ins in the test (some names empty, some objects dead, component handles). Values cross in the
port's binary form, so every float keeps its bits, NaN payloads included. Results, 0 differences each:

- values: 40,000 random values (every kind; NaN with payloads, infinities, -0, subnormals, any bits; texts of the
  characters the readers treat specially; objects alive, gone and component handles; 853 large or nested past the
  16-level literal and 64-level copy limits), each through all four conversions, the literal at a random depth,
  `VsDescribe` with a random item limit and `VsDeepCopy` at a random depth; 60,006 literal texts (27,654 read; written
  from random values, damaged, numbers in every strtod form, colours of 4 to 10 digits, nesting 14 to 18, and the
  limits: 100,001 items, a text past 1 MB); 200,000 numbers written; 100,000 texts read as finite numbers (decimal,
  `%a` hexadecimal, hexadecimal with up to 26 digits near the float's ends, damaged); 60,000 compares; 40,400
  `VsCoerce` calls against random struct tables (15,163 fit; 400 of them a struct whose field is itself, 20 to 45
  levels deep); 40,000 typed literals; 20,000 defaults.
- types: every pair of 12 letters (the nine types and three that are none) through `PinCompatible` and
  `ConversionHint`; 40,000 type names, identifiers, scope names and Const texts (with NUL bytes); 60,000 function
  signatures (10,226 valid; random and damaged); 40,000 type texts against struct tables (17,012 known); 40,000
  declared-type lookups.
- text: 60,000 random lines (each tokenized, quoted both ways and read back as a quoted field three ways), the 6,114
  lines of the repository's 72 `.okayvs` files, 40,000 references of every kind.

Run as linux-x64 objects, as a shared library and as windows-x64 code through the stand-ins; the linux-arm64 objects
build (not run: no ARM64 machine here).

**Not bit for bit in one place.** A vector's length (`AsFloat` of a Vector3) with two NaN components is a NaN whose
payload and sign depend on which operand of `+` the CPU keeps, and the compiler may swap the operands of a commutative
add; the test takes any NaN as that NaN there (49 of the first 40,000 values hit it). Everything else is the same bytes.

**Planted bugs.** 15 one-line changes in the port (the zero trim, the hexadecimal rounding, the nesting limit, the
40-byte cut in `VsDescribe`, the Object fit of 0, NaN's place in the order, "no" as false, an end check in
`VsParseFinite`, a pin rule, the Const quote test, the "array" spelling, the pin check of `DeclInType`, the backslash
escape, the clip token's dot rule, the tab in `QuoteIfNeeded`): 13 caught. The two missed are equivalent (`strtof` never
reads past the trimmed end, so `!=` and `<` agree there; a one-byte `"` is Text either way).

**Speed** (`--release` objects, each call through the C boundary against the C++ compiled into the test, best of 5, on a
shared machine, two runs): reading a literal and writing the value's binary form 2.8-2.9x the C++ time; a value's four
conversions, its literal, its description and its deep copy 3.5-3.6x (at the default level, not `--release`: 3.6x and 7.0x). The port copies more than the C++ (each value is one wide struct
with every kind's fields; deep copies clone texts that the C++ shares), and the C interface copies its input. A proof
of the same results, not a replacement yet: nothing in the engine calls it.

**Language findings.** No compiler bug was hit; nothing blocked the port. (1) `string_view` cannot be an `export "C"`
parameter (note 21.7), so each C entry copies its bytes into a `string` (`value.okay`'s `FromBytes`). (2) There is
no `strtof` prefix reader in okay.text, only the double one; the port composes one from `ReadF64Prefix`,
`ParseF32Status` and its own hexadecimal rounding (`StrtofPrefix`), which could move to okay.text when another port needs
it.

**Not done.** The runtime (`NodeGraph`, the nodes, variables, the debugger), the node table and the checker
(`ValidateGraphText`, which loads the graph with the runtime's parser), `ActionGraph`, the quick-block expansion of
`QuickBlocks.hpp`, `VsSameValue`. Then a switch in the engine as the other integrated rows have. A real Windows and a
real ARM64 run.

**Written from** our own C++ (`engine/src/VisualScript/VsDecl.cpp`, `VsTypes.cpp`, `VsQuote.cpp`,
`engine/include/okay/VisualScript/VsValue.hpp`, `VsRefs.hpp`, `VsPinType.hpp`), the same steps in the same order, and
the C standard's descriptions of `strtof`, `strtod` (7.22.1.3), `printf`'s `%f`, `lround` and the "C" locale's
`isspace`, `isalpha` and `tolower`, with IEEE 754's rounding to nearest, ties to even. No other project's code. Our own
code. **Possible IP conflicts:** none found.

## 101. Compiler and library gaps from the OkayInput port, part 2 (2026-12-08)

The OkayInput port's second step (design note 97.2, merged to main while this was built) listed six
language gaps it worked around, and note 98.7 left one hole open. Each was first written as a test that failed, then
fixed (or decided), and the test passes. Built on the local branch `claude/okayscript-compiler-fixes-2` (from
`claude/okayscript-borrows`).

- **`string == string_view` (97.2 gap 2), fixed.** It was OS2002 ("expected string, found string_view"): `==` on a
  `string` called string's `Equals(string)`, which a view could not be given, so the port wrote `name.AsStr() == x`.
  Now a `string` compared with a `string_view`, either way round (`s == "key"`, `view != s`, `s < "m"`), is read as
  its view (`AsStr()`, the same rewrite as everywhere a view is wanted, round E5 X28) and compared by bytes, as two
  views are (`StrEq`, `StrCompare`). Two strings keep string's `Equals` and `Compare`; a string with a number is still
  refused. Tests: `run/string_eq_view` (both orders, every operator, a new string from a call, List items' fields),
  `bad/string_eq_number`.
- **A module function named `Joined` (97.2 gap 5): already fixed** by note 98.3/98.7's `NamesNoValue` (a query's
  source that is a module's name is not a query). The port was written before that fix. The test
  `run/module_query_name` now also calls a `Joined` with a `ref` argument and no result, and a `Sorted`, through the
  module's name and through an alias, beside a real `xs.Joined(",")`.
- **`in` as a parameter name (97.2 gap 6): kept a keyword, by design.** The lexer reserves twelve words (`var if else
  while for in function return true false break continue`, Language Reference, Keywords); `in` is foreach's
  (`foreach (x in xs)`) and is shared with the script VM's lexer. Making it a name only outside a `foreach` head would
  make `foreach (in in xs)` legal and buys little. What changed is the message: a reserved word where a name is wanted
  now says so (OS1002 "..., found 'in', a word the language reserves (it is never a name): pick another name"). Test:
  `bad/param_name_in`.
- **okay.text cutting text that is not UTF-8 (97.2 gap 1), fixed in the library; `s[a..b]` kept.** `s[a..b]` asks both
  ends to start a character by design (note 89; a cut in the middle of a character is almost always a mistake), and
  `ByteRange(s, a, b)` is the cut at any byte. But okay.text's own functions cut with `s[a..b]` at offsets they found
  themselves: `CountOf` and `FindLast` tried every byte offset, so they **panicked on correct UTF-8** (`CountOf("aé",
  "x")`, `FindLast("aé", "x")`); `Trim`, `TrimStart`, `TrimEnd`, `Split`, `Lines` and `Replace` panicked on text that is
  not UTF-8 (a file's or a player's bytes, which the engine's readers take as std::string does). They now cut with
  `ByteRange`; on UTF-8 every cut they make is where it was (next to an ASCII space, at a found separator), so their
  results do not change. Test: `run/text_byte_cuts` (multi-byte text, and bytes 0x80 and 0xC3 next to spaces and
  separators). The port (merged to main while this was built, and merged in here) now calls the library for what it
has: `text_bytes.okay` dropped `TrimBytes` (`text.Trim`: the same six spaces), `Sub` (`text.ByteRange`), `Begins`
(`text.StartsWith`, a byte compare) and `LowerCopy` (`text.ToLower`, the same ASCII rule); `From`, `IsSpace`,
`FindByte`, `FindLastByte`, `SameNoCase` and `SplitTrim` have no library twin and stay there (rule 19d: one copy).
The OkayInput compare programs were run again after the change (results below).
- **A number argument that changes the lent place's List (98.7 "Not done"), closed.**
  `xs.At(0).items.Push(Grow(ref xs))` compiled: a number is a copy, so its argument was not looked at, but Grow runs
  before the push and can move the item the push's receiver is in. A number (or literal copy) argument is now refused
  (OS2049) when the lent place is reached through a call with a `ref` result (a List's At, a Map's At) and a call inside
  the argument lends, with `ref` or as a `ref this` receiver, the List the place is in or what holds it (a place that is
  a prefix of the lent place's path up to its last List item, or may be the same item of that List). Reading the List
  (`Count(xs)`, `xs.Length()`), changing another variable, changing a field apart from the path, and `ys.Push(Grow(ref
  ys))` (the receiver is the variable itself, which does not move) stay allowed. Before closing it, every `.okay` under
  `okayscript/engine` was checked with `okayscript check --emit obj`: 95 of 95 on this line and 99 of 99 on the
  OkayInput part 2 branch compile with it (none refused). Tests: `bad/push_number_call_lent`, `run/push_number_reads`.
- **`ref` to a place inside a place (97.2 gap 3, OS2161), fixed.** `ref var b = s.actions.At(i).bindings.At(j)` was
  refused ("`ref` names a place inside a variable") because the `ref` local's variable was looked for with the plain
  field walk, which stops at a call. It now goes through the calls as note 98's places do (`LocOf`), so b points into
  `s` with the path `.actions @i .bindings @j`; a change apart from that path leaves b usable and one that can reach it
  ends it (OS2059), as one place deep. A path through a class object is still refused. Tests:
  `run/ref_place_in_place`, `bad/ref_place_in_place_ended`.
- **A `ref` local "moved" by a loop that never reads it (97.2 gap 4, OS2059), fixed.** With `ref var a =
  s.actions.At(i)` still in scope, `for (..) { Change(ref s) }` was refused ("`a` moves out here inside a loop, so the
  next round would use it moved") although the loop never uses a. Ending a `ref` local is not a use of it, so the loop
  rule (`LoopMoves`) now lets one through that the loop does not read or write (each loop keeps the set of such names
  it uses, as the view rule's loop check does); one the loop does use is still OS2059. Tests: `run/ref_place_in_place`
  (the loop part), `bad/ref_local_read_in_loop`.
- **Found while checking that: a write through an ended `ref` local was let through.** `ref var f = xs.At(0)`,
  `xs.Push(2)`, then `f += 1` or `f = 5` compiled (a read of f was OS2059), and wrote where the item had been. A write
  to a `ref` local whose variable changed since is now refused like a read. Test: `bad/ref_local_write_after_change`.

**Results** (`okayscript/native/build.sh --test`): native programs 335 (linux-x64), 333 (linux-arm64, simulator), 336
(windows-x64, stand-ins) passed, 0 failed; panic programs 74 / 70 / 70, 0 failed; bad programs 651 on each target, 0
failed; after merging main (the OkayInput part 2 port) and moving it onto the library: interop programs 72
(linux-x64), 72 (shared), 69 (stand-ins) passed, 0 failed (okayinput_actions_compare and
okayinput_pad_remap_file_compare among them, 0 differences), linux-arm64 objects of 71 programs built; commands 20, shipped examples all passed; bench_check: no benchmark more than 2% above its baseline
(text_bench 3.45% fewer arm64 instructions, ByteRange's cut has no character check). The wiki examples: 423 of 423.

**Not done.** Two `ref` locals into one List at once (98.5) still end each other: `s.actions.At(0).uses += 1` ends a
`ref` local to `s.actions.At(1)` (At is a `ref this` call on the List). The port's other workarounds (`AsStr()` on the
left, `JoinList`, the two `ref var`s, the blocks) still compile and were left as they are; they can be simplified
when that code is next changed.

**Written from** our own checker and library (general compiler ideas: access paths, liveness of names in loops). Our own
code; no other compiler's or library's code. **Possible IP conflicts:** none found.

## 103. OkayGuard port, step 1: bans, rule packs and enforcement (2026-12-08)

The first step of the OkayGuard row (`docs/status/okayscript_migration.md`): the anti-cheat's plain logic, ported and
compared with the C++; not switched on in the engine. A survey of the 9,014 lines first sorted them into three kinds:

- **Pure logic** (taken as data, answers as data): `BanMatch.hpp`, the ban list of `AntiCheatLog.cpp`, the reader,
  writer and built-in rules of `RulePack.hpp`, all of `Enforcement.hpp`, `DetectInspector.hpp`'s settings text,
  `CheatDetect` (the server's detection engine), the "plain logic" halves of `ClientDetectors.hpp` and
  `AntiCheatChecks.hpp`, `AntiCheat.cpp`'s ownership and rate checks, the request builders and answer parsers of
  `AntiCheatBackend.hpp`, `AntiCheatAdminTools.hpp` and `TicketClient.hpp`.
- **OS and process glue**: the probes of `AntiCheatChecks.hpp` and `ClientDetectors.hpp` (debugger, module list,
  memory regions, handles, `/proc`), `AntiCheatHardware.hpp`'s machine id reads, `CheatSim.cpp` (starts servers),
  the files of `RulePackStore`, `BanList::Load`/`Save` and `AuditLog`.
- **Cryptographic** (rule 18 of CLAUDE.md: stays C++ on libsodium and the engine's SHA-256): `AntiCheatCrypto.hpp`,
  the pack signature (`SignRulePack`, `VerifyRulePack`, the key lists), the integrity manifest's signature, the hardware
  hash's HMAC, `IncidentLog`'s hash chain and HMAC, the audit log's salted SHA-256 tags, the clock heartbeat's HMAC. The
  port takes their results as inputs: a pack's `signature` line is read into `keyId` and `signature` and handed on.

Four modules in `okayscript/engine/okayguard/`, each with a `*_c.okay` C interface:

- **`ban_match.okay`**: all of `BanMatch.hpp` (RFC 4291 address texts with "::" and dotted tails, IPv4 kept
  IPv4-mapped, RFC 4632 prefixes, `Contains`, `TooWide`, device ids `<machine>.<volume>.<cpu>` and their fuzzy match).
- **`ban_list.okay`**: `BanList` on text: the file's lines read as `Load` reads them (getline's lines, a `\r` taken
  off, the 512-byte line and 10,000-entry caps, columns split on tabs), `IsBanned`, `Check` (account, anonymous address,
  ranges, devices; the longest ban wins), `Add` (expired bans dropped first, hours turned to seconds and rounded half
  away from zero as `llround`, a longer ban kept), `Remove`, the saved text (sorted by identity as `std::string`'s `<`),
  `ValidIdent`, `CleanText`, `BanKindName` and `UtcTimeText` (the Gregorian calendar counted in 400-year cycles; our own
  arithmetic, not the C library's `gmtime`). Files stay with the C++.
- **`rule_pack.okay`**: levels, categories and match kinds with their names; `ParseRulePack` with every error text and
  line number; `RulePackText` (window and cooldown as the C++ stream writes a double: `%g`, `AppendGeneral(v, 6)`);
  `BuiltInRules`, `WithBuiltIns`, `Find`, `Matching`, `OfKind` (indexes instead of pointers), `ForGame`,
  `RuleSignedBytes`, `RulePackObjectPath`.
- **`enforcement.okay`**: `EnforcementConfig::ParseLine` and `ToText` (`std::to_string` of a double: `AppendFixed(v,
  6)`; the C++'s ordered maps written sorted), and `EnforcementPolicy::Decide` with every protection, word for word, the
  per-player tracks (the last 64 times per rule), `Forget`, and the eviction past 4,096 players.

**One engine change.** `RulePack.hpp`'s `ParseNumber` read numbers with the C runtime's `strtod`; it now uses
`numparse::ReadDouble` (`engine/include/okay/Core/NumberParse.hpp`), the engine's own reader of C's rules, so a pack
and an `enforce.banHours` line read the same on Windows as on Linux. The port reads them with okay.text's
`ReadF64Prefix`, the same rules. Only digits, `.`, signs and `e` reach it, so no NaN, infinity or hexadecimal text.

**Not bit for bit, on purpose.** Nothing in the outputs: every text, number and float bit compared is the same. Where the
C++'s answer depends on `std::unordered_map`'s order, the tests ask only what does not: `Check` reports the winning ban's
end time (two bans ending at the same second are equal answers; which entry the C++ hands back follows its hash order),
and the players past the cap are evicted by "quietest first", which the eviction test makes unambiguous by giving every
finding a later time than the last. Two C++ cases are left out of the inputs because the C++ itself is undefined or
runtime-dependent there: a finding time so far from the last action that `(int)(t - lastActed)` overflows, and
`UtcTimeText` outside 1970..3000 (Windows' `gmtime_s` refuses those; the port answers as glibc does).

**Results** (`tests/okayscript_compare/interop/okayguard_ban_compare.cpp`, `okayguard_rules_compare.cpp`, run by
`okayscript/native/tests/run_interop.sh`): 120,000 address and range texts (IPv4 with out-of-range and long parts, IPv6
in every short form, mixed case, dotted tails, prefixes right and wrong, damaged), 80,000 range checks (random bytes,
prefixes -3..132, bits flipped next to the prefix's edge) and IPv4 conversions, 80,000 device checks; 160,000 identity,
kind, UTC time and clean-text cases; 1,500 ban list files read by both (the C++ from a real file) with 73,257 checked
calls (9,488 entries read, 45,004 lines skipped, 4,796 bans found, 1,004 checks that matched, 6,751 added, 2,814
removed) and each list's saved file compared byte for byte, plus a list filled to its cap (100 refused, then room once
the timed bans ended); 240,001 name, number, value-check and identifier cases; 12,000 pack texts (7,190 read, 37,008
rules; the canonical text of each read again by both), merged packs, `Find`, `Matching`, `OfKind`, `ForGame`; 19,542
setting checks; 106,188 decisions over 1,500 random sessions (63,048 log, 10,834 warn, 7,939 block, 19,296
disconnect, 2,540 ban), 600 decisions on repeats around 64, 18,000 checks past the player cap. 0 differences. Run as
linux-x64 objects, as a shared library and as windows-x64 code through the stand-ins; both programs linked for
windows-x64 by MinGW and checked by `check_pe` (not run); the linux-arm64 objects build.

**Planted bugs.** 10 one-line changes (the range mask, the two-of-three device rule, the longer-ban test, the line
length limit, the 400-year leap rule, the window's upper bound, `%g`'s precision, the 600-second evidence window, the
64-finding track, the one-hour quiet rule): all caught. Three were missed by the first tests (the longer-ban test, the
line limit, the range mask); same-second re-bans, lines of exactly 512 and 513 bytes, bit flips at the prefix edge and
a long-repeat session were added and they are caught now.

**Speed** (default level, through the C boundary, both sides writing their answer as text): address and range texts
0.78x the C++ time (the C++ test writes its hex with `snprintf`), a pack read and dumped 1.7x, a decision 3.6x (the
port copies the rule and looks the player up three times per decision). Not tuned.

**Language gaps found** (worked around, the compiler not changed): (1) as in 97.3 (3), a fixed array cannot be made as
an expression (`unsigned int[8]()`, `string_view[5]()`): a struct holding it; (2) a value taken from a `List` or a
`Map` (`l.entries.Get(key)`, `p.rules[i]`) cannot be moved out (OS2058): `.Copy()`, or `ref var`; (3) a parameter must
be `own` to be pushed into a list (OS2057); (4) a branch of an `if` expression may not give a `string_view` into a
value it makes (OS2108): a variable first; (5) a struct's fields are private to it unless marked (OS2190), even inside
its own module: `internal`. None blocked the port.

**Not done.** `DetectInspector`'s settings text, `CheatDetect` (about 1,800 lines, the largest pure part), the plain
halves of `ClientDetectors` and `AntiCheatChecks`, `AntiCheat.cpp`'s checks, the backend request builders; then switches
in the engine. A real Windows and a real ARM64 run.

**Written from** our own C++ (`engine/include/okay/AntiCheat/BanMatch.hpp`, `RulePack.hpp`, `Enforcement.hpp`,
`AntiCheatLog.hpp`, `engine/src/AntiCheat/AntiCheatLog.cpp`, themselves written from RFC 4291 and RFC 4632 and the
design document) and the C and C++ standard libraries' descriptions of the calls the C++ uses (`strtod`, `llround`,
`std::getline`, `std::to_string`, the stream's default float format, `std::isalnum` and `std::tolower` in the C locale,
`gmtime`'s calendar). Our own code; no other project's code. **Possible IP conflicts:** none found.

## 104. OkayGuard port, step 2: the detection engine and the inspector's settings (2026-12-08)

The second step of the OkayGuard row (`docs/status/okayscript_migration.md`), after note 103: the server-side detection
engine `CheatDetect` (the largest pure part, 1,780 lines of C++) and `DetectInspector`'s settings text, ported and
compared with the C++; not switched on in the engine.

Four new modules in `okayscript/engine/okayguard/`, reached from C through one interface file, `cheat_detect_c.okay`
(the settings and the inspector work on a detector handle's settings, so they share it):

- **`detect_settings.okay`**: the 26 detector kinds and 7 responses with their names, `DetectSettings` with every
  default, the weapon, ability and counter tables, `ParseLine` (every `detect.*` key with every error text: 68 numbers,
  13 whole numbers, 26 weights, `weapon`, `ability`, `economy`, `enabled`) and `ToText`. The C++ finds each number
  through a table of member pointers; here the numbers are two arrays in that table's order (`F_*`, `I_*`), so the reader,
  the writer and the inspector walk them the same way. Numbers are read as `strtof` reads them (`ReadF32Prefix`: white
  space, signs, decimal through `okay.text`'s `ParseF32Status`, one rounding; hexadecimal through our own `HexToF32`, also
  one rounding, subnormals included) and whole numbers as `std::from_chars` (a `-` allowed, past an int refused).
- **`evidence_bundle.okay`**: snapshots, evidence records, the bundle, `Scrub`, the compact JSON (`%.Ng` through
  `AppendGeneral`, cut to size by the C++'s order) and the bounded reader with its errors. The reader keeps every value in
  one list (an object or array holds its members' indexes) where the C++ nests `JVal`s.
- **`cheat_detect.okay`**: `CheatDetector`: every detector (travel budget, three speed windows, teleport, ghost movement,
  fly, hover, wall climb, noclip, jump rate, button regularity, recorded macros, damage, reach, fire rate, aim snaps,
  accuracy, headshots, counters, items, abilities, message bursts, replays, malformed packets, corrections, client ticks,
  the clock, violations), the suspicion model (risk halving over time, the response ladder and its release, soft detectors
  and their confirmations, one score per interval, evidence snapshots), the grace rules, the queries and `Bundle`.
  Every float and double operation is the C++'s, in its order and width (`as double` where the C++ widens a float).
- **`detect_inspector.okay`**: the inspector's 30-field table (group, key, label, tooltip, range, drag speed, format),
  `FindField`, `FieldValueText`, `SetField`, observe mode and its memory, `ToText`, `FromText` (all or nothing, the bad
  line's number).

**What differs in form.** The C++'s callbacks (`onResponse`, `onEvidence`, `onEnforce`) are a log in the detector (one
line per response and per scored record, in the order the C++ calls them), read and cleared by the caller. The world's
hooks are an interface (`World`: `GroundAt`, `HasBlocked`, `StaticBlocked`) handed to `OnMove`, as the streaming grid's
`Hooks` (the C interface's `CWorld` calls two C functions). A player's scoring state (`Score`) is its own struct and its
movement tracks live beside the players (`Detector.tracks`), so a detector holding a track (`ref var tr`) can score
(`Raise(.., ref p.sc, p.ring, ..)`) without lending the whole player twice (OS2049). `std::remainder(x, 360.0f)` is
`Remainder360`: `fmod` by 720 (exact, keeps the quotient's parity), one exact subtraction (Sterbenz), the tie at 540 to
the even multiple, a zero with x's sign.

**Engine changes** (`engine/src/AntiCheat/CheatDetect.cpp`; compiled with g++ and MinGW, `-fsyntax-only`; the engine's
tests that include `CheatDetect.hpp` are unchanged, the header is):
- `ParseF` read settings with the C runtime's `strtof`; it now uses `numparse::ReadFloat` (Microsoft's runtime reads
  `inf`, `nan` and hexadecimal text differently). The evidence reader's `strtod` is `numparse::ReadDouble`.
- `LogSev` took `std::log10` of a float (`log10f`, not correctly rounded in every C library: glibc's and the port's
  correctly rounded one differed in the last bit about once in a few hundred damage records); it now takes the logarithm
  in double and rounds once, so a damage or economy severity, and the risk it adds, is the same on every platform.
- Seven float-to-integer casts in detail texts that a hostile or odd value could take out of range (a damage of 1e30, a
  clock rate, a gap after hours of silence, an economy jump past 2^63) are `SafeInt` / `SafeInt64` (saturating, NaN to
  0), which is also what OkayScript's `as int` does.

**Not bit for bit, on purpose.** Nothing in the outputs. Where the C++'s answer depends on `std::unordered_map`'s order
the tests stay where it cannot: past 16 movement tracks a player's C++ drops the first other track in hash order, the port
the oldest other one; the generator uses at most 7 subjects per player. `std::pow` (risk decay) and `std::log10` in
double are glibc's on the C++ side and `okay.math`'s on the port's (within one unit in the last place, almost always the
same); the float they are rounded to was the same in every case compared.

**Results** (`tests/okayscript_compare/interop/okayguard_detect_compare.cpp`): 60,000 number texts through `ParseF`,
`strtof` and `ParseI` (decimal, hexadecimal with long mantissas and subnormals, inf, nan, signs, white space, junk,
damaged; 28,612 taken); 200,000 `std::remainder` cases (every tie, random bits, NaN, infinities); 400 settings sessions,
12,537 lines (4,221 taken) with their errors and texts; 1,500 inspector sessions (23,071 checks: fields set, observe mode,
9,364 texts read back with comments, `\r`, damage; 5,197 taken; every field's value text after each step); 300 detector
sessions with 1 to 4 players (peers up to 2^32-1), 133,713 events, each answer, each callback line and the clock compared
(12,101 scored records, 2,430 responses, every one of the 26 kinds scored at least 4 times), 3,488 checkpoints (every
player's risk bits, rung, counts, suppressed counts, records, snapshots, and a bundle with random options and caps);
8,829 bundle texts read (the bundles above, damaged, and hostile JSON: deep nesting, long strings, escapes, 700-element
arrays; 3,787 read); 40,000 `Scrub` texts. 0 differences. Run as linux-x64 objects, as a shared library and as windows-x64
code through the stand-ins; linked for windows-x64 by MinGW and checked by `check_pe` (not run); the linux-arm64 objects
build. About 40 s for one run.

**Planted bugs.** 13 one-line changes: the 1e9 bound, the half-even rounding of a hexadecimal float, the evidence
interval, the risk floor, the remainder's tie, the macro's fewest presses, the window's keep time, Scrub's 32-byte run,
the reader's 512 elements, `FromText`'s `\r` trim, the replay window's edge, the fly check's 0.15 s. 11 caught. Four were
missed by the first tests: the remainder's tie (the aim check only uses the turn's size, so the sign of an exact 180 never
shows: a direct `std::remainder` comparison was added, which also found the port giving +0 where `remainder` gives -0;
fixed), the macro's fewest presses (sessions now set `macroPatternMinPresses` to the edge of three copies) and the replay
window's edge (sequence numbers exactly a window behind are generated now): caught now. The window's keep time (+1 s to
+0.5 s) is not caught and cannot be: the trim always keeps one sample older than the keep time, so both windows find the
same start sample (an equivalent change).

**Speed** (`OKAY_INTEROP_TIMING=1`, default level, through the C boundary): a detector event (move, aim, a third of a
shot, a message) 7.2x the C++ time (2.3 us against 0.32 us; maps of strings looked up per event, `List.RemoveAt(0)` for
the C++'s deques, the log text written for every record); a bundle read and written back 3.5x. Not tuned.

**Language gaps** (worked around, the compiler not changed): (1) a `ref` local into a part of a value reached through a
Map's `At` stands for the whole map, so holding a track and scoring the same player needed the two kept in different maps
(OS2049); (2) `var` is a keyword (a variable named `var` is OS1002); (3) no deque: `List.RemoveAt(0)`. None blocked the
port.

**Still C++, and why.** Everything cryptographic (rule 18: the pack and manifest signatures, the hardware hash's HMAC,
`IncidentLog`'s chain, the audit tags, the clock heartbeat's HMAC) and everything that asks the OS or a process (the
probes of `AntiCheatChecks` and `ClientDetectors`, `AntiCheatHardware`, `CheatSim`, the files). **Not done** (the next
step): the plain halves of `ClientDetectors` and `AntiCheatChecks`, `AntiCheat.cpp` (its settings text, which forwards
`detect.*` lines here, the ownership, spawn, message and RPC checks), the backend request builders and answer parsers;
then switches in the engine. A real Windows and a real ARM64 run.

**Written from** our own C++ (`engine/include/okay/AntiCheat/CheatDetect.hpp`, `DetectInspector.hpp`,
`engine/src/AntiCheat/CheatDetect.cpp`), RFC 8259 (JSON's grammar), the C standard's descriptions of `strtof`,
`remainder`, `fmod` and printf's `%g`, IEEE 754's rounding and remainder rules, and the C++ standard's `std::from_chars`,
`std::to_string`, `std::getline` and the stream's float format. The tooltips are our own text, copied from our C++. Our
own code; no other project's code. **Possible IP conflicts:** none found.

## 105. OkayGuard port, step 3: client checks, server checks and the backend calls (2026-12-08)

The third step of the OkayGuard row (`docs/status/okayscript_migration.md`), after notes 103 and 104: the rest of the
anti-cheat's plain logic (data in, data out), ported and compared with the C++; not switched on in the engine. With it
every pure part the survey of note 103 listed is ported.

Three new modules in `okayscript/engine/okayguard/`, each with a `*_c.okay` C interface:

- **`client_detect.okay`**: the plain halves of `AntiCheatChecks.hpp` and `ClientDetectors.hpp`. Module paths
  (`NormalizeModulePath`, `FileNameOf`, `IsCodeFile` with std::filesystem's extension rule), the allowlist and
  `DefaultModuleAllowlist`, `CheckModules`, `CheckDebugger`; `CheckProcessAccess`, `CodeIntegrity` (against the file's
  bytes, else against the first hash this run saw), the PE/COFF reader (`ParsePe`, `RvaToOffset`, `LoadedSectionBytes`
  with DIR64 and HIGHLOW relocations, 32-bit sums wrapping as the C++'s), `/proc` maps lines (`ParseMaps`, sscanf's
  "%llx-%llx %7s %llx %*s %*s%n" rules: a sign, "0x" after a leading 0, too large is the largest value, the path only
  when both fields after the offset are there, the line seen up to its first zero byte), `CheckInjectedModules`,
  `CheckExecPrivate`, `CheckThreads`, `FileRecheck`'s walk, `CheckDrivers`; the `ClientScanner`'s schedule (one
  detector per call, the first due in the C++'s order), its one-signal-once memory (4,096) and its last 256 signals,
  `Available`; `ClockHeartbeat` (windows, the round-trip allowance, runs of off windows, one flag per episode, expiry of
  unanswered challenges) and `RuntimeGuard` (5 s debugger, 10 s modules, a challenge a second, the "%.1f%%" clock
  text, the enforce mode's quit).
- **`server_checks.okay`**: `AntiCheat.cpp`. `AntiCheatSettings::Parse` (every key and error text; "detect.*" lines go
  to `detect_settings.ParseLine`, "enforce.*" lines are checked by `enforcement.ParseLine`; the ticket key is checked as
  32 bytes of strict unpadded base64url through `engine.core.base64`) and `ToText` (floats as the stream writes them,
  the defaults left out), `ParseSpawnMessage`, `CheatKindName`, and the checks: ownership (SpawnOwned ids, claiming,
  unowned objects refused once-logged and not counted), spawns (allowlist, per second, live count, radius), despawns,
  transforms (the travel budget at 1.25 x maxSyncSpeed, re-anchored on a refused jump), SyncVars (server-only and client
  prefixes, every '.'/'/' prefix as an object, the rate), RPCs and "__ev" events (size, per-name rate with the shared
  count past 64 names, the game's rule), `Tick`'s windows, `ForgetPeer`, `ParkPeer`/`RestorePeer`, `Reset`, `Report`,
  and the detection engine (cheat_detect.okay) fed as the C++ feeds it (ping, message budget, kick, moves, malformed
  positions, violations with forgeries weighing 2).
- **`backend.okay`**: `AntiCheatBackend.hpp`, `AntiCheatAdminTools.hpp` and `TicketClient.hpp`. Every request built
  (reports, server kicks with evidence, client checks with paths cut to file names, appeals, the admin calls, linked
  accounts, bans with devices, session tickets short and checked with `hw_parts`) with its checks and error texts;
  every answer parsed (report, ban, appeal, my-ban, username and linked rows, the ban count, a report's raw evidence
  text, the ticket answer, `ErrorText`); `IsoTime` ("%04ld" with a sign for years before 0) and `ParseTime` (sscanf's
  "%4d-%2d-%2d%c%2d:%2d:%2d" and the offset's "%2d:%2d", each on the text as a C string from where the C++ starts);
  `og::CleanText`, `og::UrlEncodePath`; the ticket client (`okay_tickets.cfg`, `AudienceFor`, `Acquire` with retries,
  growing waits inside the time budget, the renewed sign-in, the cache, the service's clock against ours, and `Decide`).

**What differs in form.** The C++'s std::function probes and hooks are interfaces: `Probes` and `GuardProbes`
(client), `Hooks` (the server's serverOwns, positionOf, exists, claimable, validateRpc, rttOf, rpcRulesFor, coversRpc),
`TicketHooks` and `JoinHooks` (transport, clocks, wait, sign-in, the machine's hash and device id, the ban page); a
missing std::function is a `Has*` false. The C++'s callbacks and log (`onCheat`, `onForgetPeer`, `onParkPeer`,
`onRestorePeer`, every OKAY_WARN) are one list of lines in `server_checks`' `AntiCheat.log`. Cryptographic results come
in as data (rule 18): a name's or file's SHA-256 (`NameHash`, `FileHashCached`, the code baseline's hash), the
heartbeat's HMAC check (`tagOk`) and its nonce; the guard's in-process heartbeat answers itself, so its tag is right and
its nonce is a counter (the verdicts do not depend on the nonce's value). `FileRecheck`'s "is this file still right"
(resolve inside the game folder, size, SHA-256) is asked of the caller.

**Shared code extended, not copied.** `engine.core.json` got `Limits.officialRules` and `OfficialLimits()`: the
launcher's small reader (`okayofficial::json::Reader`, which every backend answer goes through) takes any run of digits,
'.', 'e', 'E', '+', '-' after a '-' or a digit as a number's text and counts depth per value (16 containers around a
value); the backend reads its JSON there instead of a second reader. `engine.core.cxx_stream` got `LineTo` (getline with
a delimiter), `Char` (`>> char`) and `Get` (`get(c)`). `detect_settings`' whole-number reader is split into
`FromCharsInt` (std::from_chars of an int), which `ParseI` and `server_checks.ParseInt` both use.

**Engine changes** (compiled with g++ and MinGW, `-fsyntax-only`; headers' interfaces unchanged):
- `engine/src/AntiCheat/AntiCheat.cpp`: `ParseFloat` read settings with the C runtime's `strtof`; it now uses
  `numparse::ReadFloat`. `ParseSpawnMessage` and the two readings of a "__xform" position used `std::stringstream`; they
  now use `numparse::StreamReader`, extended in `Core/NumberParse.hpp` with `Char`, `Get` and `Line(out, delim)`. A
  scratch program read 2,000,000 odd texts (numbers in every form, separators, cut off, any byte) with the old stream
  code and the new: the same path, position bits and id every time, and the same position answer.
- `AntiCheatBackend.hpp`: the rows' numbers (`detail::N`) and `ParseBanCount` read with `atol`; they now use
  `detail::Atol` (`numparse::ReadLong`, saturated to `long`). `long` itself is 32 bits on Windows (times after 2038 and
  ids past 2^31 still differ there; the port follows the 64-bit `long`): the header's types were left as they are.
- `docs/engine/shared_code.md`'s NumberParse row names the new users and functions.

**Not bit for bit, on purpose.** Nothing in the outputs. The C++'s `Decide` asks for the machine's hash and the device
id as two arguments of one call, in an order the compiler picks; the test does not compare that order (both answers are
the same either way). The scanner's tracer and holder probes are likewise two arguments of one call; each probe kind has
its own script in the test, so the order does not change the answers. Paths with a tab or newline are not in the
client test (the C interface's lists are lines of tab-separated fields). Damaged PE sizes between 64 KiB and 256 MiB
are not loaded twice (both refuse above 256 MiB; the sizes below are compared).

**Results** (`tests/okayscript_compare/interop/okayguard_client_compare.cpp`, `okayguard_server_compare.cpp`,
`okayguard_backend_compare.cpp`): client: 60,000 path cases, 7,816 allowlist checks (600 allowlists, random and
default), 39,000 detector checks over 1,500 random packs (every client match kind), 4,000 PE images (3,715 parsed;
22,290 offsets, 9,131 sections loaded with relocations at moved bases), 6,000 maps texts (28,203 lines read, odd
numbers, signs, "0x", zero bytes), 1,540 file-recheck steps over real files (changed, missing, outside the folder), 400
scanner sessions (46,750 ticks, 18,981 new signals), 1,500 heartbeat sessions (93,329 answers, forged, altered, unknown,
late; 825 drift verdicts; 250,491 compared), 300 guard sessions (78,280 ticks). Server: 15,000 settings texts (6,577
taken) with their texts or errors, 30,000 spawn messages, 500 sessions (173,134 operations, 78,284 refused, 114,783 log
lines, 5,928 detector responses; 196,798 compared), 200 edge sessions (moves at the travel budget, RPC name bursts past
64, the minute window in exact half seconds; 138,200 compared). Backend: 264,000 value cases, 360,000 requests, 20,000
answer bodies (6,993 row lists read, 4,934 rows; damaged and hostile JSON) with ticket answers and error texts, 6,000
config texts, 5,660 `Acquire` and 2,886 `Decide` calls over a scripted transport and clock (every call each side made
compared in order). 0 differences. Run as linux-x64 objects, as a shared library and as windows-x64 code through the
stand-ins; the three programs linked for windows-x64 by MinGW and checked by `check_pe` (not run); the linux-arm64
objects build. The other comparisons on the changed shared modules (`json`, `save_text`, `import_settings`, `navmesh`,
`bt_value`, `base64`, and steps 1 and 2) pass on the same three.

**Planted bugs.** 14 one-line changes: the default access mask, the maps "%7s" width, a relocation at a section's end,
the heartbeat's round-trip allowance, the guard's module interval, the travel budget's 1.25, the 64 RPC names, the five
refusals logged a minute, the minute window's edge, the leap second in `ParseTime`, the UTF-8 cut of `CleanText`, the
back-off doubling, the floor of a negative time in `IsoTime`, and the official reader refusing a lone "-": all caught.
Four were missed by the first tests (the 1.25, the 64 names, the minute edge, the negative floor): moves near the
budget, a burst of 90 names in one second, ticks of exactly 0.5 s and times on day edges before 1970 were added, and
they are caught now.

**Speed** (`OKAY_INTEROP_TIMING=1`, default level, through the C boundary, both sides writing text): injected-module
check 6.4x the C++ time, a 40-line maps text 2.9x, a transform check 5.6x (each hook a C call with text), a settings
text 8.1x, ban rows 4.1x, a ban request 3.3x. Not tuned.

**Language gaps** (worked around, the compiler not changed): (1) as in note 103, a fixed array cannot be made as an
expression (a List and `Items()` for the base64 buffer); (2) `function` is a reserved word, so `Request.function` is
`serverFunction`; (3) a generic struct implementing an interface for a generic parameter (a verifier over `P: Probes`)
was avoided: `FileRecheck.Step` is two halves (`StepIndex`, `StepResult`); (4) an `if` expression may not give a text
that looks into a value made in the branch (OS2108): a variable first. None blocked the port.

**Still C++, and why.** Every OS probe (debugger, handle table, module list and ranges, memory regions, threads,
drivers, `/proc`, the program file), the files (rule packs, bans, audit and evidence logs, the manifest's files) and
everything cryptographic (rule 18: SHA-256 names and files, HMACs, Ed25519, the hash chain). **Not done:** switches in
the engine (the engine still runs the C++); `LoadConfig`'s file read and `Send`'s network call (the port takes the
file's text and an injected transport); a real Windows and a real ARM64 run.

**Written from** our own C++ (`engine/include/okay/AntiCheat/AntiCheatChecks.hpp`, `ClientDetectors.hpp`,
`AntiCheatBackend.hpp`, `AntiCheatAdminTools.hpp`, `TicketClient.hpp`, `engine/src/AntiCheat/AntiCheat.cpp`,
`shared/OfficialGame.hpp`'s JSON reader, CleanText and UrlEncodePath), Microsoft's public "PE Format" specification (the
headers, section table and base relocation blocks), the proc(5) manual page, RFC 8259 (JSON), RFC 4648 (base64url),
RFC 3986 (percent-encoding), the C standard's descriptions of sscanf, strtoull, strtol, atol, printf's "%llx", "%04ld"
and "%.1f", and the C++ standard's std::getline, std::from_chars, num_get and std::filesystem::path::extension. Our own
code; no other project's code. **Possible IP conflicts:** none found.

## 102. AI and navigation port, step 2: random points, the .okaynav file, carving, blackboard values (2026-12-08)

The rest of the pure logic the tracker's "AI and navigation" row listed (owner direction: port the engine to
OkayScript system by system; the coordinator's AI port, step 2, on the local branch `claude/okayscript-ai-2`). The C++
stays the engine's code; nothing in the engine calls the ports yet.

- **First, the C++ reads and writes the same everywhere.** `NavMesh::Deserialize` read with `std::istringstream`, whose
  numbers come from the C runtime (Microsoft's reads "nan", "inf" and hexadecimal text as 0), and `Serialize` wrote with
  `snprintf` into a 160-byte buffer (a bounds or link line of huge coordinates was cut off, and MinGW writes a negative
  NaN as "nan"). It now reads with `numparse::StreamReader`, which is OkayInput's recorder's reader (`FieldReader`)
  moved into `Core/NumberParse.hpp` and extended (`Size` for `size_t`, `Line` for `std::getline`, the `ended` bit), and
  writes with `numparse::GText` ("%g") and the new `numparse::FixedText` ("%.4f", a NaN's sign kept); InputRecorder.cpp
  now uses the shared reader (no copy left). A scratch program read 300,000 odd texts (records in any order, numbers in
  every form, cut off, with random bytes put in) with the old istream reader and the new one: the same answer, message
  and mesh every time (10,633 loaded). `NavCarveRects` turned `ceil(width / strip)` into an int with a plain cast, which
  is undefined for a NaN or a value past int (x86 gives INT_MIN, so 1 strip; ARM64 saturates, so 64): it is now
  `SafeInt`, the same on every CPU.
- **BtValue without the scene.** BtValue and Blackboard lived in `BehaviorTree.cpp` beside the tree reader and the
  scene calls. Their value logic moved to `engine/src/AI/BtValue.cpp` (with `BtText.hpp`: ParseNumber, ParseVector,
  NumText, VecText, which BehaviorTree.cpp keeps using; its own Trim and Lower were copies of `okay::str::Trim` and
  `LowerAscii`, Core/StringUtil.hpp, and both files now call those); the live object behind an object value is asked
  through `BtLiveObjectName` and `BtLiveObjectPosition` (BehaviorTree.cpp answers from the scene's instance table, the
  test from its own list). `AsObject`, `ToVs`, `FromVs`, `GetGameObject` and `GetPosition` stay in BehaviorTree.cpp.
  ParseNumber now reads with `numparse::ReadFloat` (strtof's rules, a 0 byte still ending the text as `c_str()` did)
  and ParseVector with `StreamReader`.
- **`navmesh.okay`, extended in place:** the mesh keeps its bake settings (`Settings`, NavMeshBuildSettings' layout)
  and the running area sums Finalize makes; `Area`, `RandomPoint` (the C++'s LCG draw, `std::lower_bound`'s halving
  steps, so even a NaN in the sums gives the same index), `RandomPointNear` and `SamplePosition` are ported, and
  Finalize, PolysNear, HeightAt and Contains are public for the new modules. The shipped example (`path_demo`) still
  builds and prints its `.out` three ways.
- **`navmesh_file.okay`** (C interface `navmesh_file_c.okay`): `Serialize` and `Deserialize` of `.okaynav` text, every
  refusal message, a file cut off in a record still loading as the C++ does. It reads with `engine.core.cxx_stream`,
  which got `IntStored` and `FloatStored` (the value libstdc++ stores when a read fails after the sentry: 0, or the
  nearest end of int, or the largest float; a later `!in.eof()` test sees it), `Line` (std::getline) and `AtEnd` (the
  eof bit).
- **`navmesh_carve.okay`** (C interface `navmesh_carve_c.okay`): `SetHull` (monotone chain after the near-duplicate
  merge; the C++'s `std::sort` is an insertion sort here, which gives the same order because no two points compare
  equal after the merge), `SetCircle`, `Delta`, `NavCarveRects` and `NavMesh::Carve` (per-polygon cut lists and pieces
  kept as start/count runs instead of vectors of vectors).
- **`bt_value.okay`** (C interface `bt_value_c.okay`): BtValue's reads (AsNumber, AsBool, AsString, AsVector, IsSet),
  `==`, ToText, FromText, Infer, Converted, TypeName, TypeFromName, and the Blackboard (Find, Set, Declare, Remove,
  Clear, the getters, the version). The live objects are a `World` (ids, names, positions). strtof on a text is
  `Strtof` here: okay.text has `ReadF64Prefix` (strtod) but no float twin, so the decimal part goes through
  `ParseF32Status` (one rounding) and a hexadecimal number through its own exact rounding to 24 bits (rounding the
  double again could land on the wrong side of a halfway point).
- **C interfaces.** The three navmesh interfaces work on one handle (`okay_navmesh_create`/`load`/`carve` make one,
  `okay_navmesh_destroy` ends any), so `navmesh_compare` links `navmesh_c`, `navmesh_file_c` and `navmesh_carve_c`
  on one shared runtime (`navmesh_compare.runtime`, design note 78). New on `navmesh_c`: `area`, `random_point`,
  `random_point_near`, `sample_position`, `settings`, `set_settings`, `vertices`.

**Results.** `tests/okayscript_compare/interop/navmesh_compare.cpp` (everything it compared before, unchanged, plus):
random points on 400 meshes (20 draws each from a random seed: 7,880 drawn; the area), 10,000 RandomPointNear (9,399
found; radii below 0, 0 and NaN) and 10,000 SamplePosition: 0 differences, the same seed after every draw; 400 files
written by both with random settings (a third with NaN of both signs, infinities, -0, tiny and huge values): the same
bytes; 28,400 texts read by both (the 400 written, 20,000 made of odd records and numbers, 6,000 damaged copies, 2,000
random bytes; 5,700 loaded): the same answer, message and mesh (vertices, polygons, links, bounds, settings byte for
byte, and the same text written again); 6,000 footprints (4,550 hulls, 1,450 circles), their strips (51,247) and Delta:
0 differences; Carve on 400 meshes with 1-4 volumes each (3,280 polygons cut): the same count and the same carved mesh
byte for byte, and 4,000 paths and 4,000 raycasts on the carved meshes: 0 differences.
`bt_value_compare.cpp`: 60,000 values read every way, 60,000 pairs compared and converted, 60,000 texts read as each
of the five types and inferred, 2,007 type names, 11,969 blackboard steps on 300 boards (entries, version and getters
after each): 0 differences. Both programs pass on linux-x64, as a shared library and as windows-x64 code through the
stand-ins; their linux-arm64 objects build (not run here). The other compare programs that share the changed code
(`grid_path`, `perception`, `okayinput_recorder`, `save_text`, `import_settings`, `data_asset`) pass on the same three.

**Not bit for bit, and why.** (1) RandomPointNear and SetCircle call `std::cos`/`std::sin` of a float, which is the C
library's cosf and sinf; glibc's are not correctly rounded (a scratch run: 2,634 of 200,000 angles differ from the
correctly rounded cosine in the last bit), Microsoft's have their own errors, OkayScript's `math.Cos` and `math.Sin` of
a float are correctly rounded. Where the answers differ (11 of 10,000 RandomPointNear calls on glibc 2.39; no circle),
the test recomputes the C++ steps with correctly rounded cos and sin (through volatile doubles, so the compiler does not
turn them back into cosf) and the port must then agree, as the perception test does for acosf. (2) A blackboard number
made from the length of a vector holding NaNs of both signs is a NaN of either sign (which NaN an add keeps depends on
the operand order the compiler picks; IEEE 754 does not say): such numbers are compared as "both NaN". (3) `SetHull` on
a NaN coordinate: the C++'s std::sort with a comparator that is not a strict order is unspecified, so NaN hull points
are not compared.

**Planted bugs.** 14 one-line changes; 12 caught: the LCG's mask, the negative radius, the overflow value a failed
float read stores, the area clamp, "a failed read at the end ends the file", a sliver test, the strip minimum, the
trailing-zero cut of a number's text, the hexadecimal tie rule, Remove's version bump, the "0" string as false, and
`lower_bound`'s "not below" (first missed: it matters only when a draw lands exactly on a running sum, so a test with
zero-area polygons first and a draw of exactly 0, from seeds worked out with the LCG's inverse, was added). 2 not
caught and found to change nothing the tests can reach: `Line` not taking the '\n' (every read after it skips white
space first) and the carve's "portal on this line" tolerance 0.01 made 0.008 (the test's portals lie on their edges).

**Speed** (C++ time = 1; debug / `--release`, through the C boundary): random points 2.6x / 1.8x; file read 2.8x /
2.1x; file written 25x / 11x (okay.text's AppendFixed writes "%.4f" from the exact binary value with big integers, the
C library's printf is faster); carve 5.0x / 2.5x; BtValue Infer 3.4x / 2.4x; AsString 11x / 5.5x (each call builds a
string from the C text and copies the answer out). Kept-mesh paths 3.7x / 1.9x, raycasts 2.1x / 1.9x (as before). Not
tuned.

**Language and library gaps found** (worked around; the compiler not changed): (1) no `ReadF32Prefix` (strtof on the
start of a text) in okay.text: `bt_value.Strtof` with its own hexadecimal rounding; (2) a `List<float>` cannot be
handed where a `float[]` is wanted (no slice of a List's items), so `okay_navmesh_carve_hull` takes the C arrays as
slices directly; (3) `in` is reserved (note 101), the stream variable is `rd`; (4) a struct's fields are private to the
struct unless marked (`internal` on carve's Rect); (5) a struct of strings has no automatic copy (`bt_value.Copy`), as
note 90 found.

**Not done.** The bake, agents and steering, the behavior-tree runner and node evaluation (scene calls),
`NavGrid3D`'s probes, `GridPath2D`, `Navigation.cpp`, `NavMeshSurface.cpp` (files, logging), the sight ray; BtValue's
visual-script conversions. The engine's own unit tests (`test_navmesh*`, `test_behavior_tree`, the input recorder
tests) were not built or run here (no engine build tree: the disk is short); the compare programs include and run the
changed C++ files (NavMesh.cpp, NavMeshCarve.cpp, BtValue.cpp, InputRecorder.cpp). Real Windows and ARM64 runs happen
in `okaycodegen-run`.

**Written from** our own C++ (`engine/src/AI/NavMesh.cpp`, `NavMeshCarve.cpp`, `BehaviorTree.cpp`/`BtValue.cpp`,
`VisualScript/VsValue.hpp`'s FormatNumber), the C and C++ standard libraries' descriptions of the calls the C++ uses
(strtof, printf's "%g" and "%.4f", num_get and getline, std::lower_bound, std::sort's ordering), IEEE 754's rounding
rule and general algorithms (Andrew's monotone chain, a linear congruential generator). Our own code; no other
project's code. **Possible IP conflicts:** none found.

## 103. OkayGuard port, step 1: bans, rule packs and enforcement (2026-12-08)

The first step of the OkayGuard row (`docs/status/okayscript_migration.md`): the anti-cheat's plain logic, ported and
compared with the C++; not switched on in the engine. A survey of the 9,014 lines first sorted them into three kinds:

- **Pure logic** (taken as data, answers as data): `BanMatch.hpp`, the ban list of `AntiCheatLog.cpp`, the reader,
  writer and built-in rules of `RulePack.hpp`, all of `Enforcement.hpp`, `DetectInspector.hpp`'s settings text,
  `CheatDetect` (the server's detection engine), the "plain logic" halves of `ClientDetectors.hpp` and
  `AntiCheatChecks.hpp`, `AntiCheat.cpp`'s ownership and rate checks, the request builders and answer parsers of
  `AntiCheatBackend.hpp`, `AntiCheatAdminTools.hpp` and `TicketClient.hpp`.
- **OS and process glue**: the probes of `AntiCheatChecks.hpp` and `ClientDetectors.hpp` (debugger, module list,
  memory regions, handles, `/proc`), `AntiCheatHardware.hpp`'s machine id reads, `CheatSim.cpp` (starts servers),
  the files of `RulePackStore`, `BanList::Load`/`Save` and `AuditLog`.
- **Cryptographic** (rule 18 of CLAUDE.md: stays C++ on libsodium and the engine's SHA-256): `AntiCheatCrypto.hpp`,
  the pack signature (`SignRulePack`, `VerifyRulePack`, the key lists), the integrity manifest's signature, the hardware
  hash's HMAC, `IncidentLog`'s hash chain and HMAC, the audit log's salted SHA-256 tags, the clock heartbeat's HMAC. The
  port takes their results as inputs: a pack's `signature` line is read into `keyId` and `signature` and handed on.

Four modules in `okayscript/engine/okayguard/`, each with a `*_c.okay` C interface:

- **`ban_match.okay`**: all of `BanMatch.hpp` (RFC 4291 address texts with "::" and dotted tails, IPv4 kept
  IPv4-mapped, RFC 4632 prefixes, `Contains`, `TooWide`, device ids `<machine>.<volume>.<cpu>` and their fuzzy match).
- **`ban_list.okay`**: `BanList` on text: the file's lines read as `Load` reads them (getline's lines, a `\r` taken
  off, the 512-byte line and 10,000-entry caps, columns split on tabs), `IsBanned`, `Check` (account, anonymous address,
  ranges, devices; the longest ban wins), `Add` (expired bans dropped first, hours turned to seconds and rounded half
  away from zero as `llround`, a longer ban kept), `Remove`, the saved text (sorted by identity as `std::string`'s `<`),
  `ValidIdent`, `CleanText`, `BanKindName` and `UtcTimeText` (the Gregorian calendar counted in 400-year cycles; our own
  arithmetic, not the C library's `gmtime`). Files stay with the C++.
- **`rule_pack.okay`**: levels, categories and match kinds with their names; `ParseRulePack` with every error text and
  line number; `RulePackText` (window and cooldown as the C++ stream writes a double: `%g`, `AppendGeneral(v, 6)`);
  `BuiltInRules`, `WithBuiltIns`, `Find`, `Matching`, `OfKind` (indexes instead of pointers), `ForGame`,
  `RuleSignedBytes`, `RulePackObjectPath`.
- **`enforcement.okay`**: `EnforcementConfig::ParseLine` and `ToText` (`std::to_string` of a double: `AppendFixed(v,
  6)`; the C++'s ordered maps written sorted), and `EnforcementPolicy::Decide` with every protection, word for word, the
  per-player tracks (the last 64 times per rule), `Forget`, and the eviction past 4,096 players.

**One engine change.** `RulePack.hpp`'s `ParseNumber` read numbers with the C runtime's `strtod`; it now uses
`numparse::ReadDouble` (`engine/include/okay/Core/NumberParse.hpp`), the engine's own reader of C's rules, so a pack
and an `enforce.banHours` line read the same on Windows as on Linux. The anti-cheat's independence check (`tests/check_anticheat_deps.cmake`, section 12.7 of `okay_anticheat.md`) now allows that one header in the core: it includes only system headers. The port reads them with okay.text's
`ReadF64Prefix`, the same rules. Only digits, `.`, signs and `e` reach it, so no NaN, infinity or hexadecimal text.

**Not bit for bit, on purpose.** Nothing in the outputs: every text, number and float bit compared is the same. Where the
C++'s answer depends on `std::unordered_map`'s order, the tests ask only what does not: `Check` reports the winning ban's
end time (two bans ending at the same second are equal answers; which entry the C++ hands back follows its hash order),
and the players past the cap are evicted by "quietest first", which the eviction test makes unambiguous by giving every
finding a later time than the last. Two C++ cases are left out of the inputs because the C++ itself is undefined or
runtime-dependent there: a finding time so far from the last action that `(int)(t - lastActed)` overflows, and
`UtcTimeText` outside 1970..3000 (Windows' `gmtime_s` refuses those; the port answers as glibc does).

**Results** (`tests/okayscript_compare/interop/okayguard_ban_compare.cpp`, `okayguard_rules_compare.cpp`, run by
`okayscript/native/tests/run_interop.sh`): 120,000 address and range texts (IPv4 with out-of-range and long parts, IPv6
in every short form, mixed case, dotted tails, prefixes right and wrong, damaged), 80,000 range checks (random bytes,
prefixes -3..132, bits flipped next to the prefix's edge) and IPv4 conversions, 80,000 device checks; 160,000 identity,
kind, UTC time and clean-text cases; 1,500 ban list files read by both (the C++ from a real file) with 73,257 checked
calls (9,488 entries read, 45,004 lines skipped, 4,796 bans found, 1,004 checks that matched, 6,751 added, 2,814
removed) and each list's saved file compared byte for byte, plus a list filled to its cap (100 refused, then room once
the timed bans ended); 240,001 name, number, value-check and identifier cases; 12,000 pack texts (7,190 read, 37,008
rules; the canonical text of each read again by both), merged packs, `Find`, `Matching`, `OfKind`, `ForGame`; 19,542
setting checks; 106,188 decisions over 1,500 random sessions (63,048 log, 10,834 warn, 7,939 block, 19,296
disconnect, 2,540 ban), 600 decisions on repeats around 64, 18,000 checks past the player cap. 0 differences. Run as
linux-x64 objects, as a shared library and as windows-x64 code through the stand-ins; both programs linked for
windows-x64 by MinGW and checked by `check_pe` (not run); the linux-arm64 objects build.

**Planted bugs.** 10 one-line changes (the range mask, the two-of-three device rule, the longer-ban test, the line
length limit, the 400-year leap rule, the window's upper bound, `%g`'s precision, the 600-second evidence window, the
64-finding track, the one-hour quiet rule): all caught. Three were missed by the first tests (the longer-ban test, the
line limit, the range mask); same-second re-bans, lines of exactly 512 and 513 bytes, bit flips at the prefix edge and
a long-repeat session were added and they are caught now.

**Speed** (default level, through the C boundary, both sides writing their answer as text): address and range texts
0.78x the C++ time (the C++ test writes its hex with `snprintf`), a pack read and dumped 1.7x, a decision 3.6x (the
port copies the rule and looks the player up three times per decision). Not tuned.

**Language gaps found** (worked around, the compiler not changed): (1) as in 97.3 (3), a fixed array cannot be made as
an expression (`unsigned int[8]()`, `string_view[5]()`): a struct holding it; (2) a value taken from a `List` or a
`Map` (`l.entries.Get(key)`, `p.rules[i]`) cannot be moved out (OS2058): `.Copy()`, or `ref var`; (3) a parameter must
be `own` to be pushed into a list (OS2057); (4) a branch of an `if` expression may not give a `string_view` into a
value it makes (OS2108): a variable first; (5) a struct's fields are private to it unless marked (OS2190), even inside
its own module: `internal`. None blocked the port.

**Not done.** `DetectInspector`'s settings text, `CheatDetect` (about 1,800 lines, the largest pure part), the plain
halves of `ClientDetectors` and `AntiCheatChecks`, `AntiCheat.cpp`'s checks, the backend request builders; then switches
in the engine. A real Windows and a real ARM64 run.

**Written from** our own C++ (`engine/include/okay/AntiCheat/BanMatch.hpp`, `RulePack.hpp`, `Enforcement.hpp`,
`AntiCheatLog.hpp`, `engine/src/AntiCheat/AntiCheatLog.cpp`, themselves written from RFC 4291 and RFC 4632 and the
design document) and the C and C++ standard libraries' descriptions of the calls the C++ uses (`strtod`, `llround`,
`std::getline`, `std::to_string`, the stream's default float format, `std::isalnum` and `std::tolower` in the C locale,
`gmtime`'s calendar). Our own code; no other project's code. **Possible IP conflicts:** none found.

## 106. Debug, testing and automation port, step 1: console, frame history, memory, diagnostics, chat text (2026-12-08)

The first step of the "Debug, testing and automation" row (`docs/status/okayscript_migration.md`): the largest pure
parts of the engine's debugging data layers and of the AI chat's text model, ported and compared with the C++; not
switched on in the engine. A survey of the 15,075 lines first sorted every file into three kinds:

- **Pure logic** (taken as data, answers as data): `DebugUtil.hpp` (but the spin lock and `WriteTextFile`),
  `ConsoleModel.cpp` (but the Log hook, the lock, the clock and the thread-local source stack), `FrameHistory.cpp` (but
  the file writers), `MemoryTracker.cpp` (its atomics are plain counters on one thread), `Diagnostics.cpp` (but
  `ApplyDiagnosticFix`), the text halves of `RenderStats.cpp` (`GpuFrameStats::ToText` / `ToJson`,
  `EstimateTextureBytes`), `DrawCallRecorder.cpp`'s capture model (filter, step, summary, exports; not its hook slot),
  `DebugStatsOverlay.cpp`'s lines and graphs (it reads the models above), `TestRegistry.cpp` (glob patterns, the
  command line, the text and JUnit XML reports; not the running of tests), `Regression.cpp`'s text golden compare
  (lines, numbers within tolerances), `SceneDigest`'s text and FNV-1a hash, `DiffDigests`, `CompareImages` and the PPM
  reader and writer (on bytes), `SceneValidator`'s report text and JSON, `ChatLayout.hpp` (greedy line breaking with a
  measure function), `Chat.cpp` (the events parser, the stream assembler, token counts, titles, saved chats as JSON,
  Markdown, settings), `Automation.cpp`'s parameter schema and checks, `Mcp.cpp`'s JSON-RPC answers (over a command
  table), `Agent.cpp`'s request builders and answer readers, `Link.cpp`'s `ReadLinkInfo`.
- **OS, GPU, network and process glue**: `GpuTimer.cpp` (GPU timestamp queries and the CPU fence), `MemoryHooks.hpp`
  (replaces operator new), the renderers' hooks (`RenderStatsCollector`'s atomics, `DrawCallRecorder`'s hook slot and
  replay), `Link.cpp` (127.0.0.1 sockets, the OS's random token, the user-only file), `Agent.cpp`'s HTTP request on the
  job system and its protected key file, `ScriptRun.cpp` (runs the Lua, JavaScript and OkayScript runtimes),
  `ChatStore`'s files, `Mcp.cpp`'s stdio transport, the files of `Regression.cpp` and `TestRegistry.cpp`.
- **Scene-bound** (they read or change a live `Scene`): `SceneValidator.cpp`'s checks, `ProjectDiagnostics.cpp`,
  `PlayTest.cpp`, `GoldenImage.cpp` (the software renderer), `ObjectPath`, `DigestScene`, `ApplyDiagnosticFix`,
  `EngineCommands.cpp` and `SystemCommands.cpp` (each command calls the system it drives), `Automation.cpp`'s hosts.
  These can take data instead of the scene only after the scene itself is ported; they stay C++.

No cryptography is in this row. Six modules in `okayscript/engine/debug/`, each but the first with a `*_c.okay` C
interface:

- **`debug_util.okay`**: `DebugUtil.hpp`'s `FormatBytes` ("1.50 MB": the binary units, "%lld" below 1 KB, "%.2f"
  above), `AppendNum` (NaN and infinity as 0), `PercentileSorted`, the case-free `Contains`; `AppendJsonString` is
  `engine.core.json`'s `Escape` (the same escapes, no second copy); printf's byte-counted "%-Ns" and "%Ns", and
  numparse's `FixedText` (a NaN with its sign). Listed in `docs/engine/shared_code.md`.
- **`console_model.okay`**: `ParseConsoleSource` (the earliest `[Object: ..]` / `[GameObject: ..]` / `[Asset: ..]` /
  `[File: ..]` tag with a body, any case; a `file.ext:line[:col]` token anywhere, the extension 1 to 10 letters and
  digits with a letter, at most 9 digits; an OkayScript error's "line N, column M:"), the `[tag] ` category prefix, the
  ring (capacity 0 drops, a full ring overwrites the oldest, `SetCapacity` keeps the newest), pause and the dropped count,
  pause on error, filters (level mask, exact category, text in the message, category or path, with or without case),
  rows with repeats collapsed wherever they are (the row stays where its first entry was), `Find` forward and back with
  wrapping, `FindAll`, `FormatRow` ("[12.345s f60] ERROR [net] message (x3)"), `CopyAll`, the counts. The C++ asks a
  clock and a thread-local `ConsoleSourceScope` stack; the port takes the time and the active source as arguments.
- **`frame_history.okay`**: records and their scope trees (`AddScope` finds the parent by depth; a name's self time,
  its inclusive time with recursion counted once), `FromProfiler` (buckets sorted by start, then depth, stably) and
  `Capture` over the Profiler's frames given as a list (a Profiler whose time runs behind starts over), the ring with
  sequence numbers, `Distribution` (sum in sorted order, percentiles interpolated), `ScopeStat`, `AllScopeStats` (per
  frame a name's values summed in scope order; the highest average first, then by name), `FindSpikes` (the culprit is
  the name rising most above its own median, names in byte order as the C++'s `std::map`), the call tree (children by
  inclusive time, stably), its text at any depth and percent, folded stacks (`llround` of microseconds), JSON and layout
  rectangles, and the text, JSON and Chrome trace exports.
- **`memory_tracker.okay`**: the ten built-in categories and the 64 cap, Add / Remove (clamped at zero, underflows
  counted) / Resize / Set with their peaks and the total, `EndFrame`'s history rings (the count ring shares the bytes
  ring's head) and deltas, `LeakSuspects`, snapshots and diffs with their text (snprintf's cut at the buffer's 160 and
  200 bytes kept) and JSON.
- **`diagnostics.okay`**: `DiagSource::Key`, `Empty`, `ToConsole`, `Report`, `ReplaceOwner` (the first old row of a key
  gives its id), `ClearOwner`, `ClearSource`, the counts, `ForObject` (worst first, stably), the log line, and the node
  requirement table (sorted by component). The C++ logs through `Log::Error` / `Log::Warning` inside a
  `ConsoleSourceScope`; the port keeps each line with its level and console source for the caller to take.
- **`chat.okay`**: the plain-text parts of `Chat.cpp`: the server-sent events parser (CR, LF and CRLF, a CRLF split
  between chunks, comments, one space after the colon taken off, the last event without its blank line), `Usage`,
  `UsageTally` (a message seen again keeps the larger count of each field; a total wins), `CostUsd`, `TitleFrom` (never
  cut inside a UTF-8 character), the Markdown subset (`ParseInline`: `code` runs, bold, italic, backslash escapes of C's
  `ispunct`, snake_case; `ParseMarkdown`: headings, rules, quotes, bullets and numbered items with their indent, fenced
  code open or closed, paragraphs joined; `CodeBlocks`), `ToolGroupOf`, `ToolGroupName`, `ChatSettings` (`ToolAllowed`,
  `PromptAddendum`, the "key=value" text read and written), `Grouped`, `UsageLine`.

**Engine change** (`engine/src/Automation/Chat.cpp`; compiled with g++ and MinGW, `-fsyntax-only`, and into the chat
comparison program, which is built for Linux and, by MinGW, for Windows): `LoadSettingsText` read numbers with the C
runtime's `strtod` (Microsoft's reads "nan", "inf" and hexadecimal text as 0); it now uses `numparse::ReadDouble` on
the same text (up to a NUL byte, as the C string was). A NaN then reaches the whole-number settings, so `style` and
`tool_groups` go through `SafeInt` / `SafeUInt32` (NaN is 0; `(int)NaN` was undefined). The "%.2f" of the temperature
and font size and the "%.3f" of a price are `numparse::FixedText`, so a NaN is written the same on every runtime. The
port reads with okay.text's `ReadF64Prefix` and writes with `AppendFixed` (`AppendGeneral` for a NaN, which keeps its
sign). Headers unchanged.

**Not bit for bit, on purpose.** Nothing in the outputs: every text, number and float bit compared is the same. Where
the C++'s answer is open, the tests ask only what is not: `LeakSuspects` sorts with `std::sort` (equal growth in no set
order), so the port sorts equal growth by category and the test sorts the C++'s list the same way first. The tests keep
away from three C++ spots that are undefined or truncate: an OkayScript error line number past 2^31 (`int` overflow; the
port wraps, as GCC's code did on the inputs that reached it), byte counts near 2^63 (signed overflow in Add) and NaN frame
times (`std::sort` of NaN). `MemoryTracker`'s relaxed atomics and the console's lock are one thread's plain values here.

**Results** (`tests/okayscript_compare/interop/debug_console_compare.cpp`, `debug_frames_compare.cpp`,
`debug_memory_compare.cpp`, `debug_diagnostics_compare.cpp`, `debug_chat_compare.cpp`, run by
`okayscript/native/tests/run_interop.sh`): 120,000 message sources (tags in any case, empty bodies, paths with lines and
columns, OkayScript errors, damaged; 70,509 found); 1,500 console sessions (71,572 entries with explicit and active
sources, Log lines with their prefix, frames, pause, pause on error, clears, capacity changes, filters; 22,504 checks of
rows, entries, finds, copies and counts; 399 collapsed rows seen); 600 frame-history sessions (11,138 frames with
recursive names, jumping and negative depths, odd times; 22,438 checks: records, series and distributions, FPS, scope
statistics, 641 spikes, 20,797 call-tree nodes with their text, folded stacks, JSON and layout, the three exports),
20,000 Profiler frames with tied starts and depths through `FromProfiler`, 612 captures from two real Profilers (one
paused for a while); 100,016 byte texts at every unit's edge, 500 tracker sessions (64,871 operations, 84,107 frames,
1,310 leak suspects; 23,435 checks), the category cap and 10,871 snapshot diffs in both orders; 30,000 sources' keys and
console sources, 1,500 diagnostics sessions (24,034 reports, 30,605 staged rows with repeats, every one of the 31,100 log
lines compared with the C++'s Log sink and its `ConsoleSourceScope`; 74,223 checks), 5,391 node requirement checks;
20,000 event streams cut at random (34,757 events), 32,000 token, price and usage-line checks, 30,000 titles, 40,000
inline texts and 30,000 Markdown replies (87,059 blocks, 10,126 code blocks), 36,152 settings and tool-group checks
(nan, hexadecimal, NUL bytes, out of range; each saved text read back). 0 differences. Run as linux-x64 objects, as a
shared library and as windows-x64 code through the stand-ins; the five programs linked for windows-x64 by MinGW and
checked by `check_pe` (not run); the linux-arm64 objects build. The tests' shared helpers went into `compare_util.hpp`:
`HexBits` (a double's or a float's bits as hex; `okayguard_rules_compare.cpp`'s own copy removed) and
`ConsoleSourceText`.

**Planted bugs.** 14 one-line changes (the category prefix's 33-byte limit, the 9-digit line limit, the row key without
the category, the scope statistics' name order, the spike culprit's `>`, folded stacks' `us > 0`, Remove's count
underflow, the leak tolerance's `<`, the 160-byte snapshot line, ClearSource's node rule, the title's half-way word cut,
snake_case's `_`, the events parser's one space, `FormatBytes`' `>= 1024`): all caught.

**Speed** (`OKAY_INTEROP_TIMING=1`, default level, through the C boundary): a console line added 4.0x the C++ time
(`ParseSource` lowers the whole message per tag), a 600-frame JSON export and call tree 1.2x, a tracker Add and Remove
0.81x, a diagnostics report 2.5x, a Markdown reply 4.5x (a `string` per span and per line). Not tuned.

**Language gaps found** (worked around, the compiler not changed): (1) a type named `Lines` clashes with okay.text's
`Lines` function (OS2005: "takes 1 argument"): renamed; (2) a string's `\x..` escape does not exist (OS1001): a byte
loop for a NUL, `PushByte` for others; (3) as in note 103 (2), a string field cannot be moved out (OS2058): `.Copy()`
then `Clear()`; (4) a value lent to be changed cannot be read again in the same call (OS2049): copies first. None
blocked the port. Stateful C functions called twice by `CBufferText` (once for the length) were reshaped: the events
and log lines wait in the handle and a `take` call returns them, cleared once they fit.

**Still C++, and why.** The OS, GPU, network and process glue and the scene-bound code above. **Not done** (the next
steps, by size of pure logic): `TestRegistry`'s patterns, command line and reports; `Regression`'s text golden compare,
digest text, image compare and PPM; `DrawCallRecorder`'s capture model; `RenderStats` and `DebugStatsOverlay` texts;
`ChatLayout`; `Chat`'s stream assembler and saved chats (on `engine.core.json`); `Automation`'s parameter checks;
`Mcp`'s answers; `Agent`'s request builders; `SceneValidator`'s report text; then switches in the engine. A real
Windows and a real ARM64 run.

**Written from** our own C++ (`engine/include/okay/Debug/DebugUtil.hpp`, `ConsoleModel.hpp`, `FrameHistory.hpp`,
`MemoryTracker.hpp`, `Diagnostics.hpp`, `engine/include/okay/Automation/Chat.hpp` and their `.cpp` files, themselves
written from the WHATWG HTML standard's server-sent events section, the Anthropic Messages API's public usage fields and
CommonMark's description of the constructs above), the C standard's descriptions of `printf` ("%.*f", "%-Ns", "%lld",
"%+lld" and snprintf's cut), `strtod`, `atoi`, `llround`, `ispunct` and `isalnum` in the C locale, and the C++
standard's `std::stable_sort`, `std::map` order and `std::string` comparison. Our own code; no other project's code.
**Possible IP conflicts:** none found.

## 107. Debug, testing and automation port, step 2: test reports, regression compares, frame debugger, render stats, automation checks (2026-12-08)

The second step of the "Debug, testing and automation" row, after note 106 (whose survey sorted the files): the next
largest pure parts, ported and compared with the C++; not switched on in the engine. Six modules in
`okayscript/engine/debug/`, five C interfaces:

- **`test_registry.okay`** (`TestRegistry.cpp`): `Matches` (a glob with one way back to the last `*`, on the C strings
  as `c_str()` gives them; a pattern with neither `*` nor `?` a substring), `Select` (sorted by suite, then name,
  stably), the console's result line and detail lines (notes only for a failure or verbose), the summary, the text
  report, the JUnit XML (one `<testsuite>` per suite in first-seen order, `?` for control bytes XML 1.0 forbids) and
  `RunMain`'s command line (`--name=value` and `--name value`, comma lists, the usage, every error, `--list`, no match)
  over tests whose outcomes are given as data, with the report files' write results as inputs. Running a body
  (`std::function`, exceptions, the clock) stays C++.
- **`regression.okay`** (`Regression.cpp`'s pure half): `CompareText` (CR, LF and CRLF, trailing blanks and blank lines,
  numbers picked out as strtod reads them, never from inside a word, within an absolute or relative tolerance),
  `CompareBinary` (bytes within a tolerance, or little-endian floats, two NaNs alike), the golden-file answers (the
  file's bytes, or that it could not be read or written, are inputs), the scene digest's `Fixed` text, its FNV-1a hash
  (the engine's start value 1469598103934665603, through `engine.core.save_text`'s `Fnv1a`), `HashHex`, the golden
  text and `DiffDigests`, `CompareImages` with its diff image, `HasExtension`, the PPM reader (P6 and P3, `#`
  comments) and writer on bytes, and `CheckImageGolden`'s message. `DigestScene` (a live Scene), PNG files and the
  software renderer stay C++.
- **`draw_calls.okay`** (`DrawCallRecorder.cpp`): capture requested, begun at the next frame, ended at its end, the call
  limit and "truncated", the break with its stepping and clamping, the executed count, replay's skip test, the filter
  (kinds, exact pass, material, mesh and shader, triangles, executed only, text in seven fields with or without case),
  the summary (switches, unique counts through `Map`) and its text (snprintf's cut at 319 bytes kept), the JSON and
  text exports. The atomics and the spin lock are one thread's plain values; the global hook slot stays C++.
- **`render_stats.okay`** (`RenderStats.cpp`): `EstimateTextureBytes`, `GpuFrameStats`' text (the 479-byte cut kept)
  and JSON, and the collector as plain values (counters, switches when the bound id changes, the byte totals clamped
  at zero, the last frame, the history ring). The GPU timer, `ApplyToProfiler` and the shader build clock stay C++.
- **`stats_overlay.okay`** (`DebugStatsOverlay.cpp`) on the ported models of note 106 and this note: FPS and frame
  time over the smoothing window, the detailed percentiles (the 159-byte cut kept), CPU and GPU time, spikes, memory
  with its biggest categories and leak warnings, the render lines, providers' lines (their texts are inputs: a
  `std::function` stays C++), `FormatCount`, and the frame and memory graphs.
- **`automation.okay`** (`Automation.cpp`'s checks): the parameter types and their JSON Schema, `InputSchema`,
  `Describe`, `Validate`, the registry's rules (the name, one MCP tool name per command, parameter names, Undoable
  implies Mutates) and its sorted order, aliases, the commands by prefix, everything `Run` answers before a handler
  (unknown command with the similar ones, invalid parameters, no editor, no scene, the two Play refusals) as Result
  JSON, the `Call` readers, and a job's `Report`, `Note` (the newest 200) and JSON. JSON comes in through
  `engine.core.json`'s reader and goes out as text written field by field, the same bytes as `json::Write`
  (`engine.core.json` has no builder, and its `Value` is not `Copying`; text keeps the port small). The handlers, the
  job table's running, the hosts and the engine's command list stay C++.

No cryptography is in this step (the FNV-1a digest hash is not a cryptographic hash).

**Shared code extended** (rule 19c): `engine.core.text_util`'s `XmlEscape` takes an optional byte to write for a
forbidden control byte (the test report's `?`; the manifests still leave them out); `debug_util.okay` gained `Records`
and `Fields` for the C interfaces' records (on `text_util`'s `SplitExact`), and its `AppendNum` now keeps the C++'s
63-byte snprintf cut (a value past about 1e60; step 1's tests never reached it). `text_util_compare` and step 1's five
programs were run again: no difference.

**Engine changes** (compiled with g++ and MinGW, `-fsyntax-only`, and into the comparison programs; the
`test_testing_registry` and `test_debug_draw_calls` unit tests built standalone and passed, 119 and 93 checks):
`Regression.cpp` reads the numbers in a text line with `numparse::ReadDouble` (was `strtod`: Microsoft's runtime reads
"0x1p3" as 0), the PPM header and P3 values with `numparse::Atoi` (was `atoi`), a P3 value times 255 in `long long`
(an `int` overflow for a value past 8,421,504), writes a float difference with `numparse::FixedText` (was
`std::to_string`, whose NaN text differs by runtime), and the allowed pixel count through `SafeSize` (a NaN fraction
was an undefined cast). `TestRegistry.cpp`: milliseconds through `SafeInt64`, the JUnit times by `FixedText` (no
longer cut at 31 bytes). `RenderStats.cpp`, `DebugStatsOverlay.cpp`: the "%.3f", "%.1f" and "%.2f" of times by
`FixedText` (a huge time is no longer cut at 95 bytes; the detailed line keeps its 159). `Automation.cpp`: `Call::Int`
through `SafeInt64`. Headers unchanged.

**Results** (`tests/okayscript_compare/interop/debug_tests_compare.cpp`, `debug_regression_compare.cpp`,
`debug_draw_calls_compare.cpp`, `debug_render_stats_compare.cpp`, `debug_automation_compare.cpp`): 100,000 name patterns (NUL bytes among them), 6,000 registries through `Select` (13,171 tests selected), 16,000 report checks (text, JUnit XML, result lines plain and verbose; NaN, infinite and huge times, XML entities and control bytes), 3,000 command lines run through `RunMain` (1,170 that ran tests whose bodies pass, fail, stop, skip and throw); 30,000 text compares (17,492 that differ), 1,200 golden-file answers on real files (read, missing, updated, not writable), 30,000 binary compares, 100,000 `Fixed` numbers, 16,000 digest texts and diffs, 10,000 image compares (every option, NaN fractions, sizes that differ), 9,000 PPM checks (6,000 random, commented and damaged files read, 2,710 of them good; 1,500 written; 1,500 `CheckImageGolden` answers), 20,000 extensions; 800 frame-debugger sessions (135,881 checks: 26,420 calls recorded, 8,089 exports, filters, stepping, replay); 400 render-stats sessions (68,445 checks with the overlay: 58,625 overlay lines, 678 leak warnings, 2,540 spike counts above 0) and 40,000 counts and texture estimates; 1,500 automation registries (97,682 checks: 3,180 commands added, describes, validates, 1,438 runs that would go on, 1,231 refusals, the Call readers) and 300 jobs (900 checks). 0 differences. Run as linux-x64 objects, as a shared library and as windows-x64 code through the stand-ins; the five programs
linked for windows-x64 by MinGW and checked by `check_pe` (not run; MinGW's linker keeps the undefined references of
the sections `--gc-sections` drops, so the regression and automation tests define never-called stand-ins under `_WIN32`);
the linux-arm64 objects build.
The C++ sides that include scene-bound files (`Regression.cpp`, `RenderStats.cpp` with the overlay, `Automation.cpp`)
are linked with `-ffunction-sections -fdata-sections -Wl,--gc-sections` (`NAME.cxxflags`), so the scene half they do
not call is left out instead of linking the engine; `Image::Load` and `SavePNG` are stand-ins in the regression test
(only `.ppm` paths). The regression test uses a temporary folder for its golden files and removes it.

**Planted bugs.** 14 one-line changes (an empty pattern matching, "1 tests", the number tolerance's `<=`, the 'E' after
a number, `Fixed`'s `>= 9e15`, the diff image's dim grey, the byte after a P6 header, replay's `>`, StepBack's
`count - 2`, the texture bind's switch test, the 479-byte cut, `FormatCount`'s `>= 10000`, Describe's "refused", the
newest 200 job notes): all caught; two (the 'E' and `FormatCount`) only after the tests gained "1E" tokens and the
exact count edges.

**Speed** (`OKAY_INTEROP_TIMING=1`, default level, through the C boundary, each including its text in and out): a 200-test JUnit report 6.1x the C++ time,
a 400-line text compare 5.2x, a 256x256 image compare 28x (the image is copied in from C a byte at a time and the diff
image out the same way), a 2,000-call JSON export 2.2x, the overlay's lines 31x (the C interface copies the whole frame
history and tracker into the sources each call), a parameter check 47x (the port parses the JSON text each call; the C++
is given the parsed value).
Not tuned.

**Not bit for bit, on purpose.** Nothing in the outputs. The C++'s `std::sort` of leak suspects leaves equal growth in no
set order, so the overlay test sorts each run of "Possible leak:" lines on both sides before comparing; NaN frame times
are left out (`std::sort` of NaN). The test registry's run prints real milliseconds; the test sets them to 0 in the
C++'s text and gives the port 0 seconds.

**Language gaps found** (worked around): (1) a function named `List` clashes with the type (OS2056, as note 106's
`Lines`): renamed `WithPrefix`; (2) a `string_view` constant is refused (OS2002: a constant is a number, a bool or a
char): the usage text is a function; (3) integer overflow panics, so FNV-1a and the 64-bit counters use `*%` and `+%`.
None blocked the port.

**Not done** (the next steps): `Mcp`'s JSON-RPC answers, `Agent`'s request builders and answer readers, `Chat`'s
stream assembler and saved chats, `ChatLayout`, `SceneValidator`'s report text; then switches in the engine. A real
Windows and a real ARM64 run.

**Written from** our own C++ (`engine/include/okay/Testing/TestRegistry.hpp`, `Regression.hpp`,
`engine/include/okay/Debug/DrawCallRecorder.hpp`, `RenderStats.hpp`, `DebugStatsOverlay.hpp`,
`engine/include/okay/Automation/Automation.hpp` and their `.cpp` files), the C standard's `printf` ("%.*f", "%4u",
"%-13s", "%llu", "%zu" and snprintf's cut), `strtod`, `atoi` and `isspace` / `isalnum` in the C locale, RFC 8259 (JSON),
JSON Schema's core vocabulary (draft 2020-12), the Netpbm PPM format's description (P6 and P3, `#` comments), the
JUnit XML report's usual shape and XML 1.0's character rules, and the FNV-1a hash's public description. Our own code; no
other project's code. **Possible IP conflicts:** none found.

## 108. Debug, testing and automation port, step 3: MCP server, AI agent, stream assembler, saved chats, chat layout, validator report (2026-12-08)

The third step of the "Debug, testing and automation" row, after notes 106 and 107: the rest of the pure logic their
"Not done" listed, ported and compared with the C++; not switched on in the engine. Four modules in
`okayscript/engine/debug/` are new (`mcp.okay`, `agent.okay`, `chat_layout.okay`, `scene_validator.okay`), `chat.okay`
grew, and four C interfaces are new or grew:

- **`mcp.okay`** (`Mcp.cpp`, all of `McpServer` but the transport): one JSON-RPC 2.0 message in (a request, a
  notification or a batch), its answer out as one line of text: the parse error, the invalid request in each of its
  forms (not an object, a bad id, no method, a wrong `jsonrpc`, a method that is not a string, params that are neither
  object nor array), a client's response left unanswered, initialize with version negotiation and the options, ping,
  tools/list (descriptions, annotations, the gate's offer), tools/call (no name, an unknown tool, the gate's refusal, a
  call held for the person when its arguments are right, a long command answered later by `Pump`, waited for inside a
  batch), resources/list and resources/read (a resource whose command the host lacks is not offered; the command
  reference as Markdown), resources/templates/list, prompts/list and prompts/get (the arguments filled in, a missing
  required one refused), the notifications (the session tag, a cancelled request's job stopped and its answer dropped),
  unknown methods; `Pump`'s progress notifications (only a real step forward) and deferred answers; and `ServeStdio`'s
  line handling over a whole text (`ServeText`: '\r' taken off, blank lines skipped, each job run out before the next
  line). What `McpServer` reaches in the host is the `Hooks` interface: the approval gate (has one, offers, needs, start
  the held call's job), running a command, the job table (find, running, pump, cancel). The sockets and stdio stay C++.
- **`agent.okay`** (`Agent.cpp` but its HTTP transport, its key file and the environment): the whole agent, API key and
  Claude Code backends, as a state machine over `Hooks` (the transport's start, poll, poll a chunk and abort; the host's
  undo count, run, jobs; the `claude` process's start, poll, stop and exit code; the OS's random session tag). The
  request builders (`RequestBody`: the allowed tools sorted by name, deferred behind the tool search tool when the model
  has it, eager input streaming, the effort the model takes, fallbacks, temperature, stream; `RequestHeaders`, the key
  being an input; `ClaudeCodeArgs`; `ToolsJson`), the answer readers (`TakeResponse`: a whole answer or a stream through
  chat.okay's parser and assembler, cut-off and stopped streams, inputs that arrived broken, the API's error statuses with
  their hints, refusal, `max_tokens`, `pause_turn`, usage; `TakeClaudeCodeEvent`: system, stream events, assistant
  messages with their usage counted once per message, tool results, the result with its errors in plain words), the
  steps (approval once or "always", refusals, jobs, the tool_result blocks with their images, the limits by steps,
  tokens and cost), `Stop`, `UndoRun`, follow-ups with the history repaired and trimmed (`TrimOldResults`,
  `EstimateTokens`), `Describe`, `PlainValue`, `CutResult`, the prices, `EffortForModel`, `ToolSearchForModel`,
  `PlanError`, `DefaultEndpoint` (the environment variable an input) and the `ApprovalGate` (its `offer` function is
  the run's chat settings, which is all the C++ ever puts there). The key only goes into the request's header; nothing
  stores, logs or shows it, and the tests use a fake value.
- **`chat.okay`** grew `Chat.cpp`'s `StreamAssembler` (message_start, the content blocks' start, deltas of text, tool
  input, thinking and signature, and stop, message_delta's usage replacing, message_stop and "[DONE]", ping, error, an
  index capped at 4096, `Message()`, the token counts) and the saved chats: `Conversation`'s JSON written and read back,
  `TextHistory`, `LastUserIndex`, `SessionBefore`, `PrepareRetry`, `PrepareEdit`, `ChatStore`'s `SafeId` and `Ordered`.
  The chat files (`ChatStore`'s folder, load, save, rename, delete) stay C++.
- **`chat_layout.okay`** (`ChatLayout.hpp`'s `LayoutMarkdown`): the runs, code blocks, used width and end of a Markdown
  reply at a width, every float worked out in the same order as the C++, in float; the width of a piece of text is the
  `Measure` interface (the editor's font; the test's table of a float per byte).
- **`scene_validator.okay`** (`SceneValidator.cpp`'s report): `SeverityName`, the counts, `ToText` from a severity up
  (errors first, each severity in the order found) and `ToJson`. The checks read a live Scene (objects, components,
  transforms, files) and cannot take plain data until the scene itself is ported; they stay C++.

No cryptography is in this step (the session tag's random bytes are the C++'s; the key is an opaque input).

**Shared code extended** (rule 19c): `engine.core.json` gained the builders the C++'s `json::Value` has (`Str`, `Num`,
`Boolean`, `Arr`, `Obj`, `Set`, `Push`), `Clone` (a deep copy: the C++ copies a Value by assignment), `GetText`, `Index`
and `WriteText`; the MCP and agent answers are built as values and written by its writer, the same bytes as
`json::Write`. `automation.okay` gained `CommandFromText` (moved from `automation_c.okay`: the C interfaces' command
text, now shared by the MCP and agent interfaces); `mcp.okay` has `AnswerFromText` and `JobViewFromText` (the hooks'
text, shared by `mcp_c.okay` and `agent_c.okay`). The tests' shared helpers went into `compare_util.hpp`:
`AutomationCommandText` (moved from `debug_automation_compare.cpp`), `AutomationAnswerText`, `AutomationJobText`,
`SplitAt` and `DoubleFromHexBits`. `json_compare`, `debug_automation_compare` and `debug_chat_compare` were run again.

**Engine changes** (compiled with g++ and MinGW, `-fsyntax-only`, and into the comparison programs; headers
unchanged): `Chat.cpp` reads JSON numbers as whole numbers through `SafeInt64` (token counts, times) and `SafeInt`
(a step's state, undo steps), and a stream event's index through `SafeSize` (a huge index was an undefined cast; on
x86-64 1e300 became index 0). `Agent.cpp` writes `Describe`'s numbers with `numparse::GText` (was "%g" through
snprintf), the cost limit and the finish line's cost with `numparse::FixedText`, and reads the answer's token counts
through `SafeInt64`.

**Found and fixed:** `Agent::TakeResponse` reset the stream assembler before it read its error, so a stream stopped by
an `error` event failed with "The Anthropic API stopped the answer: " and no reason. The C++ and the port now read the
error first.

**Results** (`tests/okayscript_compare/interop/debug_mcp_compare.cpp`, `debug_agent_compare.cpp`,
`debug_validator_compare.cpp`, and `debug_chat_compare.cpp` grown; each side gets its own copy of one fake world):
1,200 MCP sessions (43,923 checks: every answer of 4,421 tools/call messages and the rest of a random mix of
requests, notifications, batches and broken messages, 8,609 of them JSON-RPC errors; 158 deferred answers, 30 progress
notifications, 54 decisions on held calls; the state after each) and 400 whole stdio texts with their command references
and the tool names (806 checks); 2,400 agent sessions, a third of them on the Claude Code backend (113,941 checks of
everything the agent shows after each of its actions, every request sent and every command line started: 1,979 requests,
767 steps, 258 approvals, 350 runs done, 819 failed, 435 stopped, 28 streams cut off or stopped, 8 runs undone) and
83,172 checks of the helpers (Describe, ClaudeCodeArgs, ToolsJson, effort, tool search, prices, CutResult, PlanError,
TrimOldResults, EstimateTokens, the state names, the endpoint, the gate's rules); 6,000 stream-assembler sessions
(123,854 events, odd indexes among them, 175 broken tool inputs; 25,634 checks), 8,000 saved chats, damaged now and then
(6,063 read back), 4,000 ids and 3,000 chat orders (15,000 checks), 6,000 layouts (126,113 runs, every float compared by
its bits); 20,000 validator reports (89,941 issues; 160,000 checks). 0 differences. Run as linux-x64 objects, as a shared
library and as windows-x64 code through the stand-ins; the linux-arm64 objects build. The four new programs are not
linked for windows-x64 by MinGW: they compile `Agent.cpp`, whose network half MinGW's linker would still ask for after
`--gc-sections` (note 107), so each would need stand-ins for the HTTP client, the job system and the paths; not done.
Step 1 and 2's programs and `json_compare` were run again on the three targets: no difference.

**Planted bugs.** 14 one-line changes (the version for an unknown one, `destructiveHint`, progress's `>`, the style
argument's text, the stream index cap, failed replies in the text history, a bullet's dot radius, `Fit`'s `<=`, the
recent tool calls `TrimOldResults` keeps, the step limit's `>=`, `transform.set`'s first separator, the task's trailing
new lines, a refused Claude Code step, the report's severity filter): all caught; three (the index cap, `Fit` and the
kept tool calls) only after the tests gained the cap's exact edges, whole-number widths and a plant that changes
behaviour (the first version of that plant changed a loop condition that could not change the result).

**Speed** (`OKAY_INTEROP_TIMING=1`, default level, through the C boundary, each including its text in and out): a
tools/list and a tools/call message 1.9x the C++ time, `Describe` 23x (the C interface parses the parameters' JSON each
call), a 200-issue validator JSON 5.0x (the report is read from text each call), a Markdown reply 5.4x (note 106). Not
tuned.

**Not bit for bit, on purpose.** Nothing in the outputs. `McpServer::Handle` catches a C++ exception from a handler as
an internal error; the port's hooks do not throw, so that path is not compared. The job table's `Pump` runs slices for a
time budget, so the tests give the jobs a fixed number of steps (or one) and pump with a budget of 0, or only compare
answers that do not depend on how many slices ran (the stdio texts carry no progress tokens).

**Language gaps found** (worked around): (1) a `string_view` constant is still refused (OS2002, note 107 (2)): the
model names and URLs are functions; (2) a function-type alias (`type F = extern "C" (...) => ...`) does not exist:
the hook's type is written out at each use; (3) a value lent to be changed cannot be read again in the same call
(OS2049, note 106 (4)): copies first; (4) a field of a non-`Copying` value cannot be moved out (OS2058): `Copy()` or a
local list built directly. None blocked the port.

**Not done** (the next steps): switches in the engine (the editor's MCP link, the agent panel and the chat window on
the ports); `SceneValidator`'s checks, `ProjectDiagnostics`, `PlayTest`, `GoldenImage`, `EngineCommands` and
`SystemCommands` once the scene is ported; `ChatStore`'s files and `Link.cpp` with the OS layer. A real Windows and a
real ARM64 run.

**Written from** our own C++ (`engine/include/okay/Automation/Mcp.hpp`, `Agent.hpp`, `Chat.hpp`, `ChatLayout.hpp`,
`engine/include/okay/Testing/SceneValidator.hpp` and their `.cpp` files), JSON-RPC 2.0 (request, notification, response,
error object, batch, the error codes), the Model Context Protocol's public specification (lifecycle, tools, resources,
prompts, progress, cancellation), the Anthropic Messages API's public documentation (the request and response fields,
the streaming events, tool use and tool results, the headers), Claude Code's public CLI reference (print mode, the
stream-json events, the options the C++ passes), the WHATWG HTML standard's server-sent events section, RFC 8259 (JSON),
the C standard's `printf` ("%g", "%.2f", "%.3f") and `toupper` / `tolower` in the C locale, and the general greedy
line-breaking method. Our own code; no other project's code. **Possible IP conflicts:** none found ("Claude", "Claude
Code" and "Anthropic" appear as the names of the service the C++ already talks to, in strings the C++ already sends).

## 109. Platform layer port, step 1: the HTTP client logic, HID descriptors, the pad map file, the desktop tables (2026-12-08)

The first step of the "Platform layer and windowing" row (`docs/status/okayscript_migration.md`): the largest pure parts
of the platform layer, ported and compared with the C++; not switched on in the engine. A survey of the 27,158 lines
(`engine/src/Platform/**` with `Account/` and `Steam/`, and the 42 headers of `engine/include/okay/Platform/**`) first
sorted every file into three kinds:

- **Pure logic** (data in, data out): `OwnHttp.hpp` (all but the `Fetch` loop's Connector and clock), `HidParser.hpp`,
  `PadMap.hpp`, `DisplayModeMath.hpp`, `CursorMap.hpp`, `Win32Keys.hpp`, `HeldInput.hpp`, `UriList.hpp`,
  `TrayProtocol.hpp`, `WindowLogic.hpp`, `Win32Messages.hpp` (click counting and the window procedure's decisions),
  `Win32PadIdentity.hpp`, `Win32XInput.hpp` (slots, hot-plug, rumble timer), `AudioPump.hpp`, `PullAudio.hpp` (its
  conversion; the atomics are one thread's here), `WebInput.hpp`, `HardwareModel.cpp` (cpuid decoding, names, profiles,
  the report text), `TrianglePainter.cpp` (the painters' API-free rules), `BmpWriter.hpp`, `Lifecycle.hpp`,
  `SuspendSave.hpp`, `MobilePower.hpp`, `Mobile.cpp`'s rules and `MobileSettings.cpp` (but `ApplyAtStart`),
  `TextFilter.hpp` (but its file read), `Privacy.hpp`, `ChatDelivery.hpp`, `HttpCache.hpp`'s rules, and the request
  builders and answer readers inside `Account/AccountService.hpp`, `AccountData.hpp`, `Friends.hpp`, `Invites.hpp`,
  `Messages.hpp`, `Forums.hpp`, `Workshop.hpp`, `Profiles.hpp`, `Parties.hpp`, `Servers.hpp`, `Admin.hpp`,
  `TestSessions.hpp`, `Notifications.hpp`, `ProjectSync.hpp` (its plans and texts) and `PlayFab.hpp`.
- **OS, window, audio, GPU, socket and process glue**: `OwnWin32.cpp`, `OwnWin32Audio.cpp`, `OwnWin32Hid.cpp`,
  `Win32Display.hpp`, `Win32Ime.hpp`, `Win32Icon.hpp`, `Win32KeyMouse.hpp`, `Win32Hid.hpp`, `OwnLinux.cpp/.hpp`,
  `OwnLinuxX11.cpp`, `OwnLinuxEvdev.cpp`, `OwnLinuxAudio.cpp`, `WebBackend.cpp` (the browser), `GLPainter.cpp`,
  `D3D11Painter.cpp`, `Painter.cpp/.hpp`, `NullAudio.cpp`, `Platform.cpp`, `BackendWait.cpp`, `Internal.hpp`,
  `Hardware.cpp`, `HardwareGpu.cpp`, `SystemWindow.hpp`, `Mobile.cpp`'s platform hooks, `MobileScriptApi.cpp` (script
  bindings), `OwnHttpNet.hpp` (sockets, the proxy tunnel, TLS through the system library), `OwnHttpDownload.hpp`
  (files and resume), `NativeHttp.hpp` and `NativeFetch.hpp` (WinHTTP and the HTTP seam), `WebFetch.hpp`,
  `Achievements.hpp` and `GameIpc.hpp` (files), `BlockList.hpp` (network calls), the network calls of every social
  header above, `Account/Account.cpp`, and `Steam/` (the Steamworks SDK hook and its simulation).
- **Cryptography** (rule 18, stays C++; a port takes its results as inputs): SHA-256, HMAC-SHA-256 and PBKDF2 used by
  `Account/AccountDetail.hpp` and `AccountService.hpp` (password hashing, signed requests), the SHA-256 checks of
  `NativeFetch.hpp`, `OwnHttpDownload.hpp` and `ProjectSync.hpp`, and TLS in `OwnHttpNet.hpp`.

Four modules in `okayscript/engine/platform/`, each with a `*_c.okay` C interface:

- **`http.okay`** (`OwnHttp.hpp`, 959 lines): `ParseUrl` (http and https only, IPv6 literals, no user info, ports
  1..65535, the fragment dropped, an empty path made "/"), `RemoveDotSegments` (RFC 3986 5.2.4), `ResolveLocation`
  (absolute, scheme-relative, absolute-path, query-only, fragment-only and relative Locations), `ParseHeaderLine`,
  `BuildRequest` (the client's own headers refused in any case, User-Agent, Accept-Encoding, Connection, the
  Content-Length rule), the response `Reader` over a list of chunks as the C++'s reader is over its `Stream` (reads of
  up to 16 KiB, empty reads skipped, read errors with their `Err`), `Line` (bare LF, CR or NUL refused, the line
  limits), `ReadHead` (interim answers, 101 refused, the head and header-count limits), `ContentCoding`,
  `DetermineFraming`, `ReadBody` (length, chunked with extensions and trailers, close-delimited; gzip and deflate
  bodies collected under `maxEncodedBytes` and decoded at the end; a sink that can stop the transfer), the cookie jar
  (`Store` and `HeaderFor`: host-only, Path, Secure, Max-Age, the 64-cookie and 8000-byte caps, longer paths first,
  stably), `ParseContentRange`, `RequestedRangeStart`, `ParseRangeRequest`, `SensitiveHeader`, `ConnectionReusable`,
  `ErrName`. The clock is not read: the jar takes the time in seconds.
- **`hid.okay`** (`HidParser.hpp`): the HID 1.11 short-item parser (global, local and main items, push and pop to depth
  8, long items skipped, the 4096-field, 4096-usage and 65536-bit limits, a field's usages filled with the last one),
  `ReportBits`, `ReadBits` (little-endian bit order, sign extension, a wrapping bit offset), `LayoutFromFields` (8 axes,
  32 buttons, 2 hats), `NormalizeAxis`, `HatBits`.
- **`pad_map.okay`** (`PadMap.hpp`): standard axes and buttons from raw axes, buttons and hats (inverted, one half, a
  trigger's 0..32767, a stick past a quarter as a press), `GuessMap`, the pad map file (sections, hex ids, names cut at 80
  bytes, every control, comments, a later entry replacing an earlier one, each problem reported with its line), the
  product name made safe to show (cut at 63 bytes outside a UTF-8 character) and the fallback name. Not OkayInput's
  controller mapping (`okayscript/engine/okayinput/controller_mapping.okay`), which ports a separate C++ system with its
  own text; each port follows its own C++.
- **`desktop.okay`**: `DisplayModeMath.hpp` (a mode line's rate, the mode list with the current one first),
  `CursorMap.hpp` (both tables), `Win32Keys.hpp` (scan codes with and without the extended flag), `HeldInput.hpp` (the
  held table, Shift/Ctrl/Alt/Gui, the release events copied from a base event, `Sync`), `UriList.hpp` (percent-decoding
  and file URIs), `TrayProtocol.hpp` (both callback versions, positions, the actions, "TaskbarCreated") and
  `WindowLogic.hpp` (DIPs to pixels, the first-run UI scale, the focus rules).

**Shared code extended:** `engine.core.inflate` got `DecodeTo(kind, bytes, maxOut, ref out)` (zlib or gzip into a
`string` with the strict options of `okay::inflate::Zlib` / `Gzip`), listed in `docs/engine/shared_code.md`. It gives
the decoder a block of its whole limit, so the decoder's grow callback is never called: a first try with a small limit
and, when that runs out, tries with four times the room up to `maxOut` (a try that ends within a smaller limit ends the
same with a larger one, so the last try's answer is the answer with `maxOut`). The `inflate_compare` program still
passes. Other reuse: `engine.core.text_util` (`LowerAsciiChar`, `LowerAscii`, `HexDigitValue`) and
`engine.okayinput.text_bytes` (`SameNoCase`, `FindByte`, `FindLastByte`, `FindText`, the C text helpers).

**Engine change** (`engine/src/Platform/DisplayModeMath.hpp`; `-fsyntax-only` with g++ and MinGW, and compiled into
`platform_desktop_compare`): `RefreshFromModeLine` turned a double into an int with a plain cast, undefined for a rate
past 2^31 (a broken mode line with a huge clock and tiny totals); it now goes through `SafeInt`, which saturates as
OkayScript's `as int` does. Header interfaces unchanged.

**Not bit for bit, on purpose.** Nothing in the outputs. The port has no Brotli hook (`Limits::brotli` is a C++
function pointer); the tests give the C++ none either, and then both treat "br" alike. The cookie jar's expiry is
compared only where no cookie can expire: the C++ reads the steady clock and the port takes 0, and a Max-Age is at
least one second while a jar session in the test lasts microseconds. `Fetch` (the redirect loop over a `Connector`,
deadlines, the keep-alive pool) is not ported.

**Results** (`tests/okayscript_compare/interop/platform_http_compare.cpp`, `platform_hid_compare.cpp`,
`platform_pad_map_compare.cpp`, `platform_desktop_compare.cpp`, run by `okayscript/native/tests/run_interop.sh`):
60,000 URLs from pieces and damaged (19,565 read), each with a Location resolved against it (17,345 resolved) and a
dot-segment path; 40,000 header lines, requests from any method, raw URL parts, headers and bodies, and the Range checks
on their headers; 25,000 response streams (interim answers, status lines good and bad, every framing and its
conflicts, chunk sizes of 16 and 17 hex digits, lines at the 4096-byte and head limits, gzip and zlib bodies written by
the engine's own DEFLATE writer and damaged, up to three answers on one connection, read errors, small limits, a sink
that stops) cut into random reads; 80,000 cookie-jar steps (17,999 cookies stored); 50,018 Content-Range and error-name
checks; 40,000 HID descriptors (126,571 fields; runs of push and pop; reports read through every layout) and 300,000
bit reads, scales and hats; 3,000 pad-map databases fed 9,000 files (3,641 entries, 94,528 problems reported) with
24,000 reads through them and through guesses, 60,000 sources, product names and fallback names; 200,000 mode lines,
30,000 mode lists, every cursor shape and scan code, 180,000 held-input steps, 60,000 uri-lists (5,839 paths), 200,000
tray callbacks and 220,008 window-rule checks. 0 differences. Run as linux-x64 objects, as a shared library and as
windows-x64 code through the stand-ins; the four programs linked for windows-x64 by MinGW and checked by `check_pe`
(not run); the linux-arm64 objects build.

**Planted bugs.** 15 one-line changes (the rate's rounding, ReleaseKeys keeping mods, the percent-escape's last
position, the tray position without wParam, the push depth, ReadBits' signed test, a 4-way hat, the head limit's `>`,
the chunk size's 16 digits, the cookie default path at '/', the trailing '/' of dot segments, a line's length limit,
the pad map index limit, the product name's 63 bytes, and `Line`'s `Avail() > maxLen`): 14 caught. Three needed
stronger inputs first (runs of push, 16- and 17-digit chunk sizes, lines at the limits). The last one is missed: with
`maxLen + 1` the reader asks for one more read and then reports the same "response line too long", unless the stream
ends at exactly that byte; it is listed rather than chased.

**Speed** (`OKAY_INTEROP_TIMING=1`, default level, through the C boundary): a 2,000-line uri-list 2.8x the C++ time, a
usual pad's descriptor and layout 4.7x (a `List` per field's usages), a 66 KB chunked response 11x (it was 33x until the
C interface copied each chunk in one go; most of what is left is the copies at the boundary). Not tuned.

**Language gaps found** (worked around, the compiler not changed): (1) an `export "C"` function of an *imported* module
gets no Microsoft x64 edge stub in a windows-x64 object, so its name used as a C function pointer does not link there
(it does on linux-x64): `DecodeTo` was written without a callback; (2) `in` is a reserved word, not a parameter name
(OS1002); (3) no `[0; N]` array repeat (OS1002): a struct field holds the zeroed array; (4) a struct with a `string`
field has no `.Copy()` (OS2010): a copy function; (5) `ref var` on a place reached through `(*p).` is refused (OS2161):
indexing instead; (6) `List` has no `Set`: `At(i) = v`; (7) as in note 106, no `\x..` escape: `PushByte`. None blocked
the port.

**Still C++, and why.** The OS, window, audio, GPU, socket, file and process glue and the cryptography above.
**Not done** (the next steps, by size of pure logic): the social headers' request builders and answer readers
(`AccountService`, `Messages`, `ProjectSync`'s plans, `Friends`, `Workshop`, `Forums`, `Profiles`, `Invites`,
`ChatDelivery`, `Admin`, `Servers`, `TestSessions`, `Parties`, `Privacy`, `TextFilter`, `HttpCache`'s rules,
`Notifications`, `PlayFab`), `MobileSettings.cpp` and `Mobile.cpp`'s rules, `MobilePower`, `Lifecycle`, `SuspendSave`,
`PullAudio`, `AudioPump`, `WebInput`, `Win32Messages`, `Win32PadIdentity`, `Win32XInput`, `HardwareModel.cpp`,
`TrianglePainter.cpp`, `BmpWriter`, `Fetch`'s redirect loop; then switches in the engine. The Steam folder was not
started. A real Windows and a real ARM64 run.

**Written from** our own C++ (`engine/include/okay/Platform/OwnHttp.hpp`, `WindowLogic.hpp`,
`engine/src/Platform/HidParser.hpp`, `PadMap.hpp`, `DisplayModeMath.hpp`, `CursorMap.hpp`, `Win32Keys.hpp`,
`HeldInput.hpp`, `UriList.hpp`, `TrayProtocol.hpp`), themselves written from RFC 9110 and RFC 9112, RFC 3986, RFC 6265
(a strict subset), RFC 2483, RFC 1950 and RFC 1952, the USB "Device Class Definition for HID 1.11" and HID Usage
Tables, the X Resize and Rotate extension protocol, and Microsoft's public documentation of scan codes, cursor ids,
window messages and Shell_NotifyIcon; the C standard's descriptions of the integer and float conversions. Our own code;
no other project's code. **Possible IP conflicts:** none found (the cursor ids, scan codes and message numbers are
interface facts from public documentation, as in the C++).

## 110. Platform layer port, step 2: the community request builders and answer readers, privacy, chat delivery, the text filter, the HTTP cache rules, battery saving, the app lifecycle (2026-12-08)

The second step of the "Platform layer and windowing" row (`docs/status/okayscript_migration.md`), from note 109's "Next"
list in its order: the pure text and JSON parts of the online-service headers first, then the chat, filter and cache rules,
then the small Mobile and Windows rules. Comparative, as step 1: nothing is switched on in the engine.

**What the community headers hold.** Their pure parts are of three kinds. (1) `Account/AccountDetail.hpp`'s text helpers,
used by every header and the backend. (2) Each header's own row helpers: `SplitObjects`, `Field` and `JStr` are copied into
Admin, Forums, Friends, Messages, Parties, Profiles, Servers and Workshop, and the copies differ: Admin's `SplitObjects`
counts a `}` with nothing open (the depth goes below 0); Friends reads a string with `JsonReadString` (every escape, `\u`
as UTF-8), Admin, Forums, Messages and Servers read only `\n` and `\t`, Parties only `\n`, Profiles skips any white space
and trims the value, Workshop parses the row as JSON and writes a number with `%.17g`; Friends' `JStr` is
`okay::json::Escape`, the others drop `\r` (Parties also leaves a tab raw). Each port follows its own C++ (note 109), so the
differences are kept as a "kind" argument (`FIELD_NT`, `FIELD_DECODE`, `FIELD_N`, `FIELD_PROFILES`, `FIELD_JSON`;
`JSTR_FULL`, `JSTR_DROP_CR`, `JSTR_PARTIES`; `SPLIT_GUARDED`, `SPLIT_ADMIN`) named after the headers that use them, and
the test compares every header's copy with its kind. Making the C++ copies one is a separate decision (it changes what
damaged rows read as); listed below. (3) Builders and readers callable without the network: the static and free functions.
Readers that sit inside a network call (Forums', Servers' and Profiles' row loops, most of Messages) are not reachable
without a server; they are listed for a later split into pure readers.

**Modules** in `okayscript/engine/platform/`, each with a C interface:

- **`account_text.okay`**: `PublicName`, `JsonEscape`, `JsonReadString`, `JsonField`, `JsonStringArray`,
  `JsonFieldValues`, `JsonNumberValues`, `ParseIsoUtc`, `PercentEncode`, `PlainNetReason` (the WinHTTP codes, our own
  client's error names, "?..." parts cut, 160 bytes), `NotReachedMessage`, `ChooseServerUrl`. Not ported: SHA-256, HMAC,
  PBKDF2, the password records, OS random bytes (rule 18) and the file writes.
- **`social_rows.okay`**: the row helpers above with their kinds; Profiles' `RawField`, `FlatObject`, `Array`; `Trim`,
  `Upper`, `Url`.
- **`privacy.okay`**: `Privacy.hpp` but `ProfilesGet` (a network read): the missing-table test, the `okay_rule:` refusals
  and their sentences, the settings JSON both ways, the offline block-list changes (`QueueOp`, `ApplyPending` on a sorted
  set, `EncodeOp`, `DecodeOp`) and the old list's move.
- **`social.okay`**: Friends' `GroupFeed`; Admin's `RankOf`, `RankName`; Parties' invite message; Messages' client-id
  field and missing-column test, its own missing-table test, `DmFromRow`, `GroupFromRow`, `HumanSize` (`%.1f`, `%.2f`
  through `AppendFixed`), `FileMessageBody`, `MimeFor` (POSIX path rules for the extension: the file names are local ones,
  and Windows' `\` and drive letters are where the C++ itself differs by platform); Workshop's `IsPlatform`, `RunsOn`,
  `PlatformFields`, `ReadPlatforms`, `ParseItems` with `IsServerPublicObjectUrl` (from `Backend/SupabaseRoutes.hpp`);
  Invites' cards (`ViewInvite`, `ViewLegacyInvite`, `ViewSentInvite`, `CardForInvite`), answers, events, `CheckJoinFriend`,
  `ValidKind`, `SendBody` (without its expiry, which the C++ reads from the clock), `FromRow`, `RpcAnswer`.
- **`chat_delivery.okay`**: `ChatDelivery.hpp` but `MakeClientId` (the C++'s seeded generator): client ids, retries, the
  "okaychatq1" queue file, `MergeById` and `OldestId` (for a row of an id and a text), the scroll rule, unread counts,
  pictures and file messages, badges, the link rules (with the C++'s quirk kept: `strchr` finds a zero byte, so a link may
  hold one), `CheckOutgoing` (characters counted with `engine.core.utf8`), the event.
- **`text_filter.okay`**: `TextFilter.hpp`; the player's list goes in and out as text (`LoadUserText`, `SaveUserText`),
  the files stay C++.
- **`http_cache.okay`**: `HttpCache.hpp`'s record text, Cache-Control, and `ResponseCache::Get`'s rules over a list in
  memory: the key (the C++'s SHA-256 of the address and headers) and the network answer are inputs, the clock an argument,
  and Get says what it would have asked (the conditional headers). Eviction by age, then sequence, the new entry last.
- **`mobile.okay`**: `MobilePower.hpp`'s `DecidePower`; `Lifecycle.hpp`'s state machine (sizes through step 1's
  `DipsToPixels`), `LifecycleEvents` and `AppRunState`.
- **`desktop.okay`** (extended): `Win32Messages.hpp` (the click counter across the 32-bit message time wrap, `SC_KEYMENU`,
  `WM_MENUCHAR`) and `BmpWriter.hpp` (both encoders).
- **`okayscript/engine/net/join_link.okay`**: `Net/JoinLink.hpp`, which the invite cards and the join check read (its home is
  the Networking row's folder).

**C interfaces.** The community, chat, filter and cache modules are many functions of short texts, so their `*_c.okay`
files are one call by number each (`okay_platform_social_call`, `okay_platform_chat_call`, and with a handle
`okay_platform_text_filter_call`, `okay_platform_http_cache_call`); inputs and answers are fields framed as
`<length>:<bytes>` by the new `engine.platform.c_fields` (any byte may be in a text, which damaged inputs need;
`debug_util`'s `Records` / `Fields` use separator bytes). Listed in `docs/engine/shared_code.md`. `mobile_c.okay` and the
desktop additions are plain functions, as in step 1. A switch in the engine would give each function its own entry.

**C++ fixed first** (the brief's rule: a platform-dependent number reader is fixed before it is compared; `-fsyntax-only`
with g++ and MinGW, and compiled into the tests): the community headers read numbers with `std::atol` and `std::atoi` (in
74 places), their eight copies of `ParseIso` used `sscanf` and `timegm` / `_mkgmtime` (Windows' `_mkgmtime` refuses what
`timegm` normalises, and both differ from the hand-counted reader on damaged times), `JsonNumberValues` used `std::stol`
(32-bit `long` on Windows), ChatDelivery's queue reader `strtol`, HttpCache's record reader `std::stoll`. Now: a new
`okay::numparse::Atol` (strtol held to this platform's `long`), `Atoi`, `ReadLong`, and `ParseIsoUtc` for every
`ParseIso`. Server times with a space for the T now read (PostgREST may send either); a time that is not one reads as 0
everywhere. Tests: `tests/test_number_parse.cpp` (Atol by hand and against glibc's `atol`) and `tests/test_friends_json.cpp`
(good, zoned and damaged times; three of its checks failed before). `HttpCache.hpp`'s max-age reader kept multiplying a
`long long` along a run of digits it had already refused (overflow, undefined behaviour); it now stops counting there. The
compare runs these on the C++ side, so the C++ and the port agree on the fixed readers. `MatchResults.hpp` (Networking) keeps
its own copy of the old `ParseIso`; listed.

**Results** (`tests/okayscript_compare/interop/platform_social_compare.cpp`, `platform_chat_compare.cpp`,
`platform_mobile_compare.cpp`, new sections of `platform_desktop_compare.cpp`): 2,818,429 community answers: 60,000 names and
escapes; 150,000 JSON-reader calls on PostgREST answers built from rows of every field the headers read (strings with every
escape, numbers past a long, nested objects and arrays, braces in strings) and damaged; 280,000 times, encodings, reasons and
server addresses; 900,000 row-helper calls against each header's own copy; 446,000 privacy checks with 6,000 block-list
sessions; 240,000 join-link checks (15,149 links read); 368,000 feed, rank, party and message checks; 80,000 workshop
checks (7,951 listings read); 294,429 invite checks. 952,725 chat, filter and cache answers: 325,000 client-id, retry and
queue-file checks (16,540 queued messages read back from damaged files), 60,000 history, scroll and unread checks, 360,000
picture, file, link and limit checks, 88,078 filter answers over 2,000 sessions (14,865 texts refused; the player's list
read and written through real files on the C++ side), 119,647 cache answers: 30,000 record and Cache-Control checks and
600 sessions of 25 steps where the C++ `ResponseCache` works on a folder of files with a scripted network and clock and the
port on its list, compared after every step (the answer, the conditional headers asked, and every stored record's text).
450,000 mobile answers (200,000 power decisions, 4,000 lifecycle sessions of 40 steps, 3,000 run-state sessions),
220,001 window-message checks (10,359 double clicks) and 3,000 BMP files. 0 differences. Run as linux-x64 objects, as a
shared library and as windows-x64 code through the stand-ins; the four programs linked for windows-x64 by MinGW and checked
by `check_pe` (not run; `interop_windows.sh` now also links WinHTTP's import library, which `HttpCache.hpp`'s seam needs);
the linux-arm64 objects build (not run). Random draws are one per statement (the ARM64 trap of note 105).

**Planted bugs.** 23 one-line changes: the seconds' limit of a time, the reason's 160 bytes, Parties' tab escape, Admin's
unguarded `}`, the join link's 13 digits, the rule word's end, the minute of `Left`, Workshop's `.exe` test, the zero byte
of a link, the retry delay's cap, the endings' shortest word, the joined single letters, the freshness edge, the eviction
order, the max-age's 12 digits, the file size's last byte, `DecidePower`'s critical heat, the suspend deadline's 500 ms,
`Resuming` from Inactive, the frame-clock reset, the double-click gap, the BMP's channel order, `SC_KEYMENU`'s mask. 21
caught; four of them only after stronger inputs (13-digit counts with a cap past 13 digits, invites sent exactly a minute
ago, two-letter user words, cache steps in the same second). Two change no answer: the retry cap at 6 tries instead of 5
(2 << 5 is 64, held to 60 either way) and the deadline test at `>= 500` (500 - 500 is 0 either way).

**Speed** (`OKAY_INTEROP_TIMING=1`, default level, through the C interfaces): a text through the filter 1.5x the C++
time, a 200-row message page split and read 4.8x, a 200-message queue file 5.2x, a join link 6.9x. Most of the gap is
the call-by-number framing at the C boundary (each answer is written as fields and read back by the C++); not tuned.

**Language and library gaps found** (worked around; the compiler and library not changed, so the wiki is unchanged):
(1) no `\x..` escape in a string (notes 106 and 109): `PushByte` for the middle dot; (2) `string.Slice` asks for UTF-8
character boundaries and panics inside a character: byte work uses `ByteRange` (a trap more than a gap: the port's first
run panicked on a JSON escape); (3) no ordered map or set (`std::map`, `std::set`): sorted `List`s with a binary search
(`privacy.SetInsert`, `chat_delivery.PeerSet`); (4) no float-to-bits builtin: a pointer cast in `unsafe`; (5) as in
note 109, `ref var` from `List.Get` reads only (`At` to change); (6) checked integer arithmetic panics where the C++ wraps
or has undefined behaviour (HttpCache's max-age, found this way; `+%`, `-%`, `*%` where the C++ wraps on purpose:
unsigned times, BMP sizes).

**Still C++, and why.** Everything of note 109's list; the network calls of every community header (OkayBackend's
Database and Storage), `MakeClientId`'s generator, the clock in `SendBody`'s expiry, the files of the cache and the filter,
SHA-256 for the cache key (rule 18).

**Not done** (next steps): `ProjectSync`'s plans (hashes as inputs), `MobileSettings.cpp`, `Mobile.cpp`'s rules,
`SuspendSave`, the row readers inside Forums', Servers', Profiles' and Notifications' network calls (a split into pure
readers first), `TestSessions` (its header reaches `shared/OfficialGame.hpp`, outside the interop include path), `PlayFab`,
`PullAudio`, `AudioPump`, `WebInput`, `Win32PadIdentity`, `Win32XInput`, `HardwareModel.cpp`, `TrianglePainter.cpp`,
`Fetch`'s redirect loop; making the headers' row-helper copies one (an owner-visible change for damaged rows); the same
`ParseIso` fix in `Net/MatchResults.hpp`; switches in the engine. A real Windows and a real ARM64 run.

**Written from** our own C++ (`engine/include/okay/Platform/Account/AccountDetail.hpp`, `Privacy.hpp`, `Friends.hpp`,
`Admin.hpp`, `Forums.hpp`, `Messages.hpp`, `Parties.hpp`, `Profiles.hpp`, `Servers.hpp`, `Workshop.hpp`, `Invites.hpp`,
`ChatDelivery.hpp`, `TextFilter.hpp`, `HttpCache.hpp`, `MobilePower.hpp`, `Lifecycle.hpp`, `BmpWriter.hpp`,
`engine/src/Platform/Win32Messages.hpp`, `engine/include/okay/Net/JoinLink.hpp`, `Backend/SupabaseRoutes.hpp`), itself
written from RFC 8259, RFC 3629, RFC 3986, RFC 4122, RFC 9111 and RFC 7232, the BMP file format description, Microsoft's
documentation of WM_SYSCOMMAND, WM_MENUCHAR, GetDoubleClickTime and the WinHTTP error codes, Apple's App Review guideline
1.2, the platforms' public app-lifecycle documentation, and our SQL rules (`docs/sql/`); the C standard's descriptions of
strtol, atol and atoi. Our own code; no other project's code. The filter's word list is the engine's own (written for it,
not a third-party list). **Possible IP conflicts:** none found (WinHTTP error numbers and window-message numbers are
interface facts from public documentation, as in the C++).

## 111. Audio port, step 2: the FLAC decoder (2026-12-08)

The next step of the "Audio" row (`docs/status/okayscript_migration.md`): `engine/src/Audio/FlacDecoder.cpp` and its
header, ported whole to `okayscript/engine/audio/flac.okay` with the C interface `flac_c.okay`, compared with the C++;
not switched on in the engine.

**What is ported.** `DecodeFlac` and the decoder behind it (the C++ `Engine`): the optional ID3v2 tag in front (its
size in 7-bit bytes, the footer flag), the fLaC marker, up to 128 metadata blocks with their lengths checked against the
file and the 16 MiB cap, STREAMINFO (rate, channels, bits, total frames; a second one or a short one refused, the same
limits), then frames: the sync code and reserved bits, the block size, rate, channel and sample size codes with their
extra 8 or 16 bits (rate code 15 and sample size code 3 fall back to STREAMINFO, as in the C++), the coded frame or sample
number of 1 to 7 bytes, the CRC-8 of the header, one subframe per channel (constant, verbatim, fixed orders 0 to 4, LPC
orders 1 to 32 with a precision of 1 to 15 bits and a shift of 0 to 15; the reserved bit, wasted bits, the side
channel's extra bit), Rice and Rice2 residuals with partition orders 0 to 15 and escaped partitions, the unary limit of
2^22, zero padding to the byte, the CRC-16 of the frame, the left/side, side/right and mid/side modes, and the samples
as floats (the integer times 2^(1-bits)). A frame that fails anywhere is retried one byte on, at most 4 MiB from where
the search began. `FlacStream`'s Open, Read, Seek (from the nearest frame already visited), SampleRate, Channels and
TotalFrames, over bytes the stream keeps. The seven error texts are the C++ ones (`flac.Message`).

**Shared code.** CRC-8 (polynomial 0x07) and CRC-16 (0x8005) were not in OkayScript yet; they went into
`okayscript/engine/core/checksum.okay` beside CRC-32 and Adler-32 (`ck.Crc8`, `ck.Crc16`, with compile-time tables and a
running value), and `docs/engine/shared_code.md` lists them. The C++ keeps its two loops inside `FlacDecoder.cpp`.

**Not the same, on purpose.** The port reads a slice of bytes in memory; the C++ reads an `AudioByteSource` one byte at
a time (memory or a file in pieces). `FlacStream.Open` takes a `List` of the bytes it then owns (the C++ `FromPointer`
source does not copy). The bit reader fails at once when a read needs more bits than are left, where the C++ reads the
ones it has first; nothing looks at the position of a failed reader (every failure ends the frame), so the answers are
the same. `MemoryBytes` (sizes of C++ objects) is not ported. Where the C++ cuts a 64-bit sum to `int32_t` and where its
left/side and side/right sums overflow `int32_t` (undefined in C++, GCC wraps; only damaged or wrapped data gets there),
the port computes in `long` and cuts with `as int`, so debug builds do not stop on the overflow check.

**Results** (`tests/okayscript_compare/interop/flac_compare.cpp`, run by `okayscript/native/tests/run_interop.sh`; the
engine's `FlacDecoder.cpp` compiled into the test). The streams come from an encoder in the test, written from RFC 9639:
STREAMINFO with the total right, 0, too small or too big, other metadata blocks of random types, an ID3v2 tag now and
then; frames of 1 to 65,536 samples (every block size code, standard sizes also given in extra bytes), every rate code,
every sample size code, 1 to 8 channels and the three stereo modes, fixed and variable blocking; signals of silence,
noise, triangles, random walks and extremes, 1 to 32 bits, with wasted bits; residuals worked out from the predictor the
decoder uses (wrapping to 32 bits where the decoder does), each partition coded with a Rice parameter near the mean or
escaped; and wrong reserved bits, reserved subframe types and precisions, negative shifts, partition orders the block
does not allow, unary runs past the limit, flipped CRCs, non-zero padding, garbage between frames, cut, bit-flipped and
random streams. 6,000 streams (5,155 decoded, 845 refused: 124 not FLAC, 157 cut metadata, 109 bad stream info, 77
unsupported, 28 without stream info, 348 without a readable frame), 35,480 frames made (4,188 constant, 11,299
verbatim, 29,570 fixed and 39,879 LPC subframes; 14,262 with wasted bits; 27,364 Rice2 residuals; 224,747 escaped
partitions; 30,884 residuals with partitions; about 4,000 of each stereo mode; coded numbers of every length): DecodeFlac
gave 23,506,275 samples, the same bits, the same error texts, rates and channels; `FlacStream` on a third of them, 1,795
opened, 8,978 reads (3,395,944 samples) and 4,549 seeks: the same. 40,000 CRC-8 and CRC-16 values on random bytes with
running values. The five FLAC files of `tests/data/audio/flac` (made by another encoder), whole and 995 damaged
copies. 0 differences everywhere. Run as linux-x64 objects (debug and `--release`), as a shared library and as
windows-x64 code through the stand-ins; linked for windows-x64 by MinGW and checked by `check_pe` (not run; the
repository part prints "not run" there, `flac_compare.windows-x64.out`); the linux-arm64 object builds (not run).

**Planted bugs.** 16 one-line changes, each run and then removed: mid/side without the side's low bit, the Rice sign
without its `- 1`, a fixed order-3 coefficient, wasted bits one short, STREAMINFO's bits field with 4 bits, the first
partition shortened when there is one partition, rate code 14 times 100, the resync stepping two bytes, an escape width
of 1 read as 0, the CRC-16 polynomial 0x8007, a shift of -1 allowed, mid/side's side channel without its extra bit,
Seek's restart sample 0, Seek's clamp one short: 14 caught (5 to 4,649 streams each). The two missed give the same
answers: `served > total` for `>=` in Read (the next line already caps the count at 0), and `<` for `<=` in Seek's choice
of mark (it decodes forward from the mark before to the same samples).

**Speed** (`OKAY_INTEROP_TIMING=1`, through the C boundary, which copies the samples out; machine shared with other
builds): 108 frames of 16-bit stereo, 0.84x to 0.95x the C++ time per sample; 40 frames of 24-bit 6 channels, 0.81x to
0.85x; debug and `--release` about the same. The C++ is slower here because it pulls every byte through a virtual
one-byte `Read` and reads one bit at a time; the port reads several bits at once from the slice. Not tuned further.

**Language gaps found** (worked around, the compiler not changed): (1) a method of one struct field given a view of
another field of the same struct, `dec.Open(bytes.Items())` in a method of the struct, is refused (OS2049: `this` lent
to be changed twice), and so is the view in a local first (OS2155) or the same through a free function: the checker does
not see that `dec` and `bytes` are different fields when one is a view. `FlacStream` makes the view from the List's
pointer inside `unsafe`; (2) `List` has no `Resize` or fill (a `Push` loop grows the work buffer); (3) as in note 109,
no `~`. None blocked the port.

**Not done.** `WavStream` (next), MP3 and Vorbis; a byte-source interface so `FlacStream` can read a file in pieces as
the C++ does; `MemoryBytes`; switching the engine to the port. A real Windows and a real ARM64 run.

**Written from** our own C++ (`engine/src/Audio/FlacDecoder.cpp`, `engine/include/okay/Audio/FlacDecoder.hpp`) and the
FLAC format specification, RFC 9639 (stream and metadata layout, frame header, coded number, CRC-8 and CRC-16
polynomials, subframes, residual coding, channel modes); the test's encoder from the same RFC; the ID3v2 header layout
(10 bytes, size in four 7-bit bytes, footer flag) from the public ID3v2.4 structure document. No other decoder or
encoder was read or run, and no FLAC tool made any of the test's streams. Our own code. **Possible IP conflicts:** none
found (FLAC is an open, royalty-free format; the rate table and the fixed predictor coefficients are format facts from
the RFC, as in the C++).

## 114. `okayscript test` and `okayscript doc` (2026-12-08)

Two tools of design note 10 that were Planned (owner, 2026-12-08: "Just focus on expanding okayscript we will port once
it's done").

### 114.1 What was there

`okayscript fmt` walked files and folders (`Format.cpp`'s `Collect`, private), the language server wrote a
declaration's text for hover (`Lsp.cpp`'s `Signature`, `StructText`, `EnumText`..., private), the driver compiled one
file read from disk, and attributes declared by a module (`attribute json`, round E3) were read only by okay.meta.
Nothing found test functions or read `///` comments (`find_existing.py test runner doc comments`: no runner, no doc
tool, no okay.test).

### 114.2 The design

- **Reused, not copied:** the file walk is now `OkayFilesOf` (Format.hpp) for `fmt`, `test` and `doc`; the declaration
  text moved unchanged from Lsp.cpp to `DeclText.hpp/.cpp`, used by hover and by `doc`; the driver's `Compile` takes the
  source text from the caller (`Options::haveSource`) instead of the disk.
- **Marking a test:** okay.test (`okayscript/okay/test.okay`, one new small module) declares `public attribute test`, so
  `@test` before a function is ordinary OkayScript (an imported module's public attribute, round E3); no new syntax, no
  checker change, no name from another language (rule 19g). With `import okay.test as t`, `@t.test` works too. The
  runner finds the marks with the parser only (`ParseModule`), in files whose text names `okay.test`.
- **Running:** each test file is compiled once (for this machine, `--release` if asked) with a `main` appended after its
  last line: one `if (test.RunnerPicked("Name")) { Name() }` per test, so line and column numbers stay the file's.
  The program is started once per test with standard output and error sent to temporary files (POSIX `fork`, `dup2`,
  `execv`; on Windows the C runtime's `_dup2` and `_spawnv`). Exit 0 is a pass. A separate process per test is what makes
  a panic (any run-time check) fail one test without stopping the others, with no unwinding in the language.
- **Checks:** `test.Equal<T>(got, want)` (`==` and `AppendText`), `test.True(condition)`, `test.Near(got, want,
  within)`. `panic` takes only a literal message, so a failed check first writes `check failed: <what>` on standard
  error, then panics; the runner reads that line, or else the `panic:` line, and the first stack-trace frame in the test
  file for the line and column. Under `--release`, where small calls are inlined, the frames still name the check's line
  (checked by the release case of the tests).
- **Doc comments:** the `///` lines right above a declaration's first line, attribute lines allowed between, read from
  the source text (the lexer drops comments; no lexer change). The file is checked as `check --emit obj` first, and a
  constant's value and a variable's type come from the checker's `ConstInfo` / `GlobalInfo`. One Markdown page per
  module (CLAUDE.md rule 5: internal pages, no website), to standard output or `-o <folder>/<module>.md`.

### 114.3 Tests and results

`tests/testcmd/run_testcmd.sh` (in `build.sh --test`), 12 cases, all pass on Linux x86-64: `shapes_test.okay`'s 8 tests
(4 pass; failing `Equal`, `Near`, `True`; an integer overflow panic; a test after the panic still runs) against
`shapes_test.expected`, exit 1; the same with `--release` (the overflow wraps, so that test fails its check instead);
`--filter Near`; `okay.test` imported `as t`; refused files (`bad/`: a test with a parameter, a file with its own
`main`), exit 2; a filter matching nothing, exit 0; usage, exit 64; `doc` of `tests/doc/geometry.okay` (a module doc,
a struct with public and private fields and methods, an enum, an interface, typed, untyped and float constants, a
module variable, an attribute line between comment and function, a generic function with no doc) to standard output and
with `-o`, both equal to `geometry.expected.md`; a module with a mistake, exit 2. Unchanged: the language server's 89
checks, `fmt` (383 files), `commands.sh` (20), the linux-x64 native set, the wiki's examples (426), the benchmark check
(no benchmark above its baseline; the compiler's code generation was not touched).

### 114.4 Not done, unverified

Windows: the changed files compile with the MinGW release compiler (`-fsyntax-only`), but `okayscript test` has not run
there (`_spawnv` with redirected descriptors: unverified). No time limit for a test that never ends; tests run one
after another; no `--target` (only this machine). `doc`: no pages for methods added by `extend`, no links between
pages, a `///` inside a multi-line string just above a declaration would be read as a comment.

### 114.5 Written from, and IP

Our own design and code, from the POSIX descriptions of `fork`, `execv`, `dup2` and `waitpid` and Microsoft's public C
runtime documentation of `_dup`, `_dup2`, `_spawnv` and `_mkdir`. The `@test` mark, the check names and the report
format are our own words. **Possible IP conflicts:** none found.

## 113. Standard library growth: ordered collections, a priority queue, List helpers, number prefixes (2026-12-08)

Owner, 2026-12-08: "Just focus on expanding okayscript we will port once it's done". Library work only: no compiler
change (another branch works in `okayscript/native/src/`). Each addition was written test-first (the `run/` program
failed to compile before the library had it).

**113.1 SortedMap<K, V> and SortedSet<K>** (`okay/collections.okay`). Keys in order by their `Compare` (`K:
Ordered`), in an AA tree (A. Andersson, "Balanced search trees made simple", 1993: a level per node, leaves at 1, a
left child one level down, a right child at most one level down and never two right steps on one level; skew and split
repair it). Nodes are slots in three arrays (keys, values, links of left, right, parent and level as 32-bit numbers);
slot 0 is the "no node" sentinel at level 0, so an all-zero SortedMap is empty and needs no constructor; removed slots
are chained for reuse. Our own choices on top of the paper: parent links, so `Next`/`Prev` walk in amortized O(1) with
no stack; insertion and removal are loops that walk back up through the parent links; and removal **relinks** the
node before the doomed one (always a leaf in an AA tree) into its place instead of moving keys, so no key is compared
after it is found (a key passed by reference into the map itself, as `m.Remove(m.KeyAt(p))`, stays safe) and every
other position stays good. The walk is by positions (`First`, `Next`, `End` = 0, `KeyAt`, `ValueAt`) like `Map`'s
slots; range queries `AtOrAfter`, `After`, `AtOrBefore`, `Before`. `SortedSet` is a `SortedMap<K, bool>` with set
names (one copy of the tree code). `CheckShape()` checks every rule; `run/sorted_map` runs 10,000 random inserts and
removes against a sorted List and checks the shape every 2,000 steps.

**113.2 PriorityQueue<T> and PriorityQueueBy<T>.** A binary heap in a `List` (J. W. J. Williams, 1964), smallest
first by `<`, or in the order of a stored function value (`order(a, b)`: a comes out first). Two types because one
type with a default order would instantiate `a < b` for item types that have no `Compare` (OS2012 in the
constructor's default lambda), and a stored function value has no zero, so `PriorityQueueBy` is made by its
constructor (a struct field of that type gets one where the struct is made; OS2054 says so). The sift steps are
generic over the sort's own `NaturalOrder` and `OrderByFunction`, so nothing is duplicated.

**113.3 List helpers.** `List.Resize(n, fill)`, `List.Fill(value)` and `ListOf(n, value)`; each new item is its
own `Copy()`. `fill`/`value` may be one of the List's own items: it is copied before the List grows (a Realloc would
move it) or the item is cleaned up.

**113.4 Number prefixes** (`okay/text.okay`). `ReadF32Prefix` is C's `strtof`: `ReadF64Prefix`'s scanner (note 94)
now reads into the bits of either width (`ReadFloatPrefix`), a decimal number goes through `ParseF32Status` (one
rounding from the exact value) and a hexadecimal one through `HexBits`, now written for any IEEE 754 binary format
(precision 24 or 53, its exponent range), so a float is never a double rounded again. `ReadI64Prefix` and
`ReadU64Prefix` are C23's `strtoll`/`strtoull` (7.24.1.7): bases 2 to 36 and 0, `0x` in base 16, `0b` in base 2 (new in
C23; glibc 2.39 follows it), clamping with status 2 on overflow, status 1 for a bad base, and `-` negating in unsigned
arithmetic for the unsigned one as C says. `interop/strtod_prefix` now also compares them with the C library: 300,000
strtof texts and 200,000 strtoll/strtoull texts. One reference fix: glibc 2.39's `strtof` rounds a hexadecimal text
whose result is subnormal as if the bits past the float's last place were not there (`0x1.cd4e11p-130` gives
`0x1.cd4ep-130`; the decimal text of the same value gives the nearest, `0x1.cd4e2p-130`), so there the reference is
`strtold`'s value rounded once to a float.

**113.5 Already there.** Float and double bit casts are `math.Bits`/`math.FromBits` (either width) and
round-half-to-even is `math.RoundEven` (note 82); nothing was added for them.

**113.6 Not done.** Buffered readers and writers (`okay.io`): the open branch `claude2/okayscript-stdlib-gaps` has an
`okay/io.okay` with buffered reads and writes and its test (`run/io_buffered`); writing another here would be a second
copy (CLAUDE.md rule 19d), so it waits for that branch.

**113.7 Language gaps found** (not fixed here: the compiler is another branch's): (1) a `List<T>` is not taken where a
`T[]` is wanted (OS2002, "expected long[], found List<long>"): `Items()` is the way; (2) `foreach` cannot walk a
SortedMap: a walker struct would have to lend each key (`ref` items from `Next()`) or hold a view of the map, which
the view rule allows only for slices and strings; (3) a struct cannot have a static function (`List<T>.Filled(n, v)`),
so `ListOf` is a free function; (4) a constructor parameter cannot share a field's name (OS2004 says it is already a
field). None blocked the work.

**Speed** (rule 2b): the benchmark check (`tests/bench/bench_check.py`) after these changes: see the PR's Speed line;
no benchmark uses the new types, and `ReadF64Prefix` (moved behind `ReadFloatPrefix`) is in none of them.

**Written from** A. Andersson's 1993 paper (AA tree rules), the textbook binary heap (Williams 1964), IEEE 754-2019
(binary32 and binary64 formats, rounding to nearest with ties to even), and the C standard's descriptions of strtod,
strtof, strtol and strtoull (C23 7.24.1.5 to 7.24.1.7). Our own code; no other project's code. **Possible IP
conflicts:** none found.
## 119. Standard library gaps of stages 7 and 10 (2026-12-06)

### 119.1 Stage 7: buffered `okay.io`, seek, environment changes, a working folder

- `okay.io` (new, `okayscript/okay/io.okay`): `Reader` (`ReadLine`, `ReadBytes`, `ReadAll`, `Close`) and `Writer`
  (`Write`, `WriteLine`, `Flush`, `Close`) with a 64 KiB buffer, over a file (`OpenReader`, `CreateWriter`,
  `AppendWriter`, `ReaderOf`, `WriterOf`) or standard input, output and error (`Stdin`, `Stdout`, `Stderr`, which are
  left open). `ReadLine` drops "\n" and a "\r" just before it; a last line without "\n" is a line. A Writer flushes at
  `Flush`, when full, at `Close` and when it ends (errors in the destructor are lost). Errors are `os.IoError`.
- `okay.fs`: `OpenReadWrite`, `File.Seek(offset, SeekFrom)`, `Position`, `ReadAt` and `WriteAt` (at an offset, the
  position unchanged). Linux: lseek, pread64, pwrite64 (new rows in the system call table: x86-64 8, 17, 18; arm64 62,
  67, 68). Windows: SetFilePointerEx; ReadAt/WriteAt seek, read or write, and seek back, so they are not atomic
  against another thread using the same File (Linux's are).
- `okay.os`: `SetEnv`, `UnsetEnv` (`Env` and `Environment` see them; started programs get them), `RunIn` and
  `RunCaptureIn` (a working folder for the started program; NotFound or NotAFolder before starting). Linux keeps its
  own copy of the environment once it is changed (behind a small lock) and builds `envp` from it; the child does
  chdir (x86-64 80, arm64 49) before execve and reports a failure through the existing pipe. Windows:
  SetEnvironmentVariableW and CreateProcessW's lpCurrentDirectory.
- Test stand-ins (`kernel32_standins.okay`): SetEnvironmentVariableW, SetFilePointerEx, GetStdHandle (the hand-coded
  one mishandled a zero-extended DWORD, so `io.Stdout()` failed on the stand-ins) and CreateProcessW's folder.
- Found on the way, not fixed (compiler): a struct field of a type with a destructor starts as zero bytes and is
  cleaned when first assigned, so an `fs.File` field would close handle 0 (standard input on Linux). `okay.io` keeps
  the handle as a number for this reason.
- Tests: `run/io_buffered`, `run/fs_seek`, `run/os_env_change` (same output on linux-x64, linux-arm64 in the simulator
  and windows-x64 on the stand-ins) and a standard-input reader in `commands.sh`.
- Written from: the man pages of read, write, lseek, pread64, pwrite64, chdir, execve and environ(7); Microsoft
  Learn's pages of SetEnvironmentVariableW, SetFilePointerEx, GetStdHandle, ReadFile, WriteFile and CreateProcessW.
  Our own code; no code from any C library or other project. Unverified on a real Windows machine and a real ARM64
  machine.

### 119.2 Stage 10: Once, WaitGroup, Condition, RwLock, timed waits, a thread pool

- `okay.sync`: `Mutex.LockFor(ms)` and `TryLock()` give a Guard whose `Held()` says whether the lock was got (`At` and
  `Get` panic when not); `Condition` (`Wait`, `WaitFor(ms)`, `NotifyAll`, `NotifyOne`; a counter of notices, as the
  Channel's waits); `Once` (one word: not run, running, running with waiters, done); `WaitGroup` (`Add`, `Done`,
  `Wait`, `WaitFor(ms)`, `Count`; `Done` past zero panics); `RwLock<T>` with `Read`/`ReadFor` (a `ReadGuard<T>`) and
  `Write`/`WriteFor` (a Guard). A writer takes the lock word, so new readers wait behind it, then waits for the readers
  inside to leave (the last one notifies it); readers cannot starve a writer.
- Timed waits measure a deadline on the monotonic clock: clock_gettime(CLOCK_MONOTONIC) on Linux; on windows-x64 a new
  `__okay_os_clock_gettime` in the thread part of the OS layer answers it from QueryPerformanceCounter and
  QueryPerformanceFrequency (CLOCK_MONOTONIC only). futex(FUTEX_WAIT) gets the time left as a relative timespec and
  answers ETIMEDOUT (-110); the Windows layer's futex now honours that timeout through SleepConditionVariableSRW's
  milliseconds (rounded up) and returns -110 when it fails with the time out.
- `okay.thread.Pool(count)`: `count` worker threads (at least 1) that take jobs from a `sync.Channel`. `pool.Gather`
  and `pool.Each` (and their `..Throwing` twins: every job ends, then the first error in job order) send one job per
  index or range and wait on a `WaitGroup`; the checker treats them as `thread.Gather` and `thread.Each` (the same
  lambda rules), because it knows these names in `okay.thread`. A worker knows no types: a job carries the code of a
  capture-free lambda that calls the generic job function for the call's types. When the Pool ends its queue closes
  and its workers are joined.
- Checker: `RwLock<T>` needs T Transferable (OS2082) and Shareable (OS2083); a `ReadGuard` cannot leave the function
  that took it (OS2088, as a Guard); `RwLock`, `Once`, `WaitGroup` and `Condition` module variables are synchronized
  (no OS2084).
- Test stand-ins: SleepConditionVariableSRW with a timeout (futex with a timespec; ERROR_TIMEOUT 1460); every
  stand-in program with threads gets the OkayScript stand-ins (Driver.cpp). The AArch64 simulator's futex takes a
  timeout: a timed wait ends with ETIMEDOUT when every thread is waiting (the simulator has no real clock between
  threads; the earliest deadline expires first), so timed waits are tested there for their result, not their length.
- Found on the way, not fixed (compiler): a Mutex or RwLock passed as a plain parameter is copied, so the callee locks
  its own copy. The tests and the wiki use module variables, `Shared`, or lambdas of Gather, Each, Scope and Pool.
- Tests: `run/thread_once_waitgroup`, `run/thread_rwlock`, `run/thread_timed_waits`, `run/thread_pool` (same output
  on linux-x64, linux-arm64 in the simulator and windows-x64 on the stand-ins; also in `thread_stress.sh`), and
  `bad/thread_readguard_return`, `bad/thread_rwlock_pointer`, `bad/thread_rwlock_class`.
- Written from: the futex(2), clock_gettime(2) man pages; Microsoft Learn's SleepConditionVariableSRW,
  QueryPerformanceCounter and QueryPerformanceFrequency pages; the general ideas of a once flag, a counting wait group
  and a writer-preferring read-write lock, in our own words and structure. No code from any other project.
  Unverified on a real Windows machine and a real ARM64 machine.

## 118. Standard library gaps, part 3: characters, random numbers, Set, Deque, stable sort, temp files, paths, channel time limits (2026-12-08)

Work order step 10 of `okayscript/LANGUAGE_COMPLETENESS.md` (the L rows), on top of section 113 and of Claude 2's
unmerged branch `claude2/okayscript-stdlib-gaps` (section 119), which this work merged first: its buffered `okay.io`,
`File.Seek`/`Position`/`ReadAt`/`WriteAt`, `os.SetEnv`/`UnsetEnv`, `os.RunIn`, `sync.Once`, `WaitGroup`, `Condition`,
`RwLock`, timed and try locks and `thread.Pool` cover rows L-3, L-20 (seek), L-21, L-73 and L-76, so none of them was
written again (rule 19d). Main's visibility rule (section 75) needed `internal` on four of its fields.

### 118.1 What was added

- **okay.text, characters**: `CharCount`, `IsValidUtf8`, `Chars` (all through okay.core's one decoder, `Utf8Decode`,
  so a broken piece is one U+FFFD as `foreach` reads it); ASCII classes `IsDigit`, `IsLetter`, `IsLetterOrDigit`,
  `IsUpper`, `IsLower`, `IsHexDigit`, `IsSpace`, `IsControl`, `IsPunctuation`, `IsAscii`, and `UpperChar`, `LowerChar`,
  `DigitOf`, `HexDigitOf`. The classes are the "C" locale's `<ctype.h>` sets (C23 7.4.1); nothing above 127 is in any
  of them (Unicode tables stay out, rule 19a). Trim's private byte test was renamed `SpaceByte` so the public `IsSpace`
  takes a `char`.
- **okay.random** (new module): `engine.core.rng`'s PCG32 `Rng` moved into the library as the one copy (rule 19c);
  `engine.core.rng` keeps the C interface as one-line functions over it. Added: `Below64`, `RangeI64`, `Between`
  (inclusive, the whole 64-bit range), `RangeF64`, a generic `Shuffle<T>` and `ShuffleList<T>` (the old `ShuffleI32`
  is `Shuffle`, the same draws), `Pick<T>`. Ranges reject the low `2^k mod n` values and draw again (no modulo bias).
  okay.random does not import okay.os: a module's C object carries every function of what it imports, and the
  Windows OS layer in `rng_compare`'s object made it fail to link on the stand-ins; seeding from a clock is
  `random.Rng(os.UnixTimeNs() as unsigned long)` at the caller.
- **okay.collections**: `Set<T>` (on `Map<T, bool>`), `Deque<T>` (a ring buffer of a power-of-two room), `SwapItems`,
  `LowerBound`, `UpperBound`, `BinarySearch` on sorted slices, and `List.StableSort`/`StableSortBy` (runs of 16 by
  insertion, then bottom-up merges through one buffer of n items, back and forth). The introsort's insertion pass
  became `InsertionSortItems`, which both sorts use (one copy).
- **okay.fs**: `Copy` (64 KiB steps), `TempDir`, `MakeTempDir`, `CreateTemp` (a new layer open mode 4: `O_RDWR |
  O_CREAT | O_EXCL` on Linux, `CREATE_NEW` on Windows), `IsAbsolute`, `Normalize`, `Absolute`, `Relative`, and `Walk`
  with `WalkEntry`. Temporary names are a prefix and 12 letters and digits from okay.random, seeded from both clocks and
  the caller's stack address; a name that is taken is drawn again (100 times). The layers gained `TempFolder`: Linux
  `$TMPDIR` then `/tmp`; Windows `TMP`, `TEMP`, `USERPROFILE`, `SystemRoot`, then `C:\Windows` (GetTempPath2W's order,
  read with the existing `GetEnvironmentVariableW`, so no new kernel32 import and no new stand-in).
- **okay.sync**: `Channel.TrySend`, `SendFor`, `TryReceive`, `ReceiveFor`, `Closed`, `Length`; the time limits use the
  timed futex wait of section 119.2 (`WaitWordUntil`); `Send` and `Receive` share `PutLocked` and `TakeLocked` with
  them. A send that fails cleans its value up, as `Send` after `Close` always did (an `own` parameter cannot be handed
  back).
- **okay.io**: `PrintError<T>(value)`: the value's text and a line end on standard error, written at once.

### 118.2 Tests

Each `run/` program failed to compile before its code was written. New: `run/text_chars`, `run/random_basic` (O'Neill's
published pcg32 output for seed 42 on stream 54; bias checks that a remainder would fail), `run/set_deque_search` (the
stable sort against a stable insertion sort of 2,000 records), `run/fs_paths_temp`, `run/thread_channel_try`;
`panic/deque_empty`, `panic/random_pick_empty`; `bad/text_class_of_byte`, `bad/fs_walk_without_try`; in `commands.sh`,
`io.Stdin().ReadAll` and `io.PrintError` on each target. `interop/rng_compare` (every C function of the generator against
the engine's C++) passes on linux-x64, the stand-ins and as a shared library after the move. `panic/priority_queue_empty`,
`sorted_map_position` and `map_missing_key` name collections.okay lines, which moved by 6.

### 118.3 Gaps found (compiler, not library)

- An `export "C"` list cannot name a method of a type from another module (`random.Rng.Seed`: OS2180), hence
  `engine.core.rng`'s one-line functions.
- `File.Truncate` and `File.Sync` need `ftruncate` (77 / 46) and `fsync` (74 / 82) in the system-call table
  (`okayscript/native/src/Target.cpp`) and `SetEndOfFile` / `FlushFileBuffers` stand-ins; left for the compiler's owner.
- A `List` where a slice is wanted gives the unhelpful OS2053 ("cannot tell what T is") for a generic function
  (`r.Pick(list)`); write `list.Items()`.
- A parameter named like a module alias hides the module (`text` in `SetState(unsigned char[] text)` hid okay.text):
  okay.random imports okay.text as `chars`.

### 118.4 Limits

Path functions are text only (no symbolic links resolved); Windows `C:a` is joined to the current folder as written.
`Walk` and `RemoveAll` follow symbolic links (Stat follows them); Walk stops past 64 levels. `Relative` compares names
without ASCII case on Windows only. Timed channel waits are not timed in the ARM64 simulator (its time passes only while
every thread waits), so the test checks only their results. Nothing here was run on real Windows or real ARM64.

**Written from** RFC 3629 (UTF-8) and the Unicode Standard's chapter 3 (U+FFFD substitution); C23 7.4.1 (character
classes); M. E. O'Neill, "PCG: A Family of Simple Fast Space-Efficient Statistically Good Algorithms for Random Number
Generation" (2014), and its published reference output as test data; D. E. Knuth, The Art of Computer Programming,
volume 2, 3.4.2 (Fisher-Yates) and volume 3, 5.2.4 and 6.2.1 (merge sort, binary search); POSIX XBD 4.13 (path
resolution) and 8.3 (TMPDIR); the Filesystem Hierarchy Standard 3.0 (/tmp); Linux man pages open(2) (O_EXCL) and
futex(2); Microsoft's pages "File path formats on Windows systems", GetTempPath2W and CreateFileW (CREATE_NEW). Our own
code; no other project's code. **Possible IP conflicts:** none found. PCG32 is a published algorithm (we know of no patent on it;
unverified); its reference numbers are used only as test data.

### 118.5 Follow-up after the merges of main (2026-12-09)

- **Threaded stand-in objects link again.** Section 119.2's timed waits made `__okay_os_clock_gettime` (which calls
  `QueryPerformanceCounter` and `QueryPerformanceFrequency`) a part of every Windows object with threads. A stand-in
  *program* gets the OkayScript stand-ins of both (`kernel32_standins.okay`); a stand-in *object* has only OkayCodegen's
  machine-code ones (`x64/windows_pe.cpp`, `standIn`), which had neither, so `interop/threads_obj` and
  `interop/panic_thread_obj` did not link on `windows-stand-ins` (undefined `__okay_win_QueryPerformanceCounter`).
  Both now have a machine-code stand-in: the counter is `clock_gettime(CLOCK_MONOTONIC)` in nanoseconds with the
  timespec in the shadow space, the frequency is 10^9. Test code only: a real COFF object imports both from kernel32.
  Limit: in a stand-in object `SleepConditionVariableSRW`'s machine-code stand-in still waits without a time limit, so
  a timed wait there ends only when it is woken; the stand-in programs (the `run/` tests) time out as Windows does.
- **Negative tests added**: `bad/set_of_struct_without_hash` (a Set's value needs `Hash`, as a Map's key does), and in
  `commands.sh` standard input that is empty (no line, no bytes; three targets) and closed (`IoError.NotOpen`;
  linux-x64 and the stand-ins: the simulator hands its programs an empty input instead).
- `run/io_buffered` and `run/text_chars` no longer import a module they never name (the compiler's warning OS3003, section 117).
- `File.Truncate` and `File.Sync`, still open here as 118.3 said, were added on 2026-12-09 (section 121). (An `fs.File`
  writes straight through, so it has nothing of its own to flush: `io.Writer.Flush` is the buffered one.)

Written from Microsoft's pages of QueryPerformanceCounter and QueryPerformanceFrequency, the Linux man page
clock_gettime(2) and the Intel SDM volume 2 (encodings). Our own code. **Possible IP conflicts:** none found.

## 112. Language gaps from the ports, part 3: `~` on vectors, `\xHH`, `repeat`, views of a sibling field, float literals, `1.2.3`, polymorphic recursion (2026-12-08)

Owner, 2026-12-08: "Just focus on expanding okayscript we will port once it's done". The gaps the recent ports wrote
down (notes 101, 106, 109) and the syntax tracker's point 6, closed in the native compiler (`okayscript/native/`).
The script VM is not changed. Native programs on linux-x64, linux-arm64 and windows-x64.

Two of the five asked for were already closed by note 82 (2026-12-06), and nothing more was needed there: `~x` on every
integer type with folded constants (`run/bit_not`), and the `for i in 0..fx.LINES {` head
(`run/for_range_qualified/`, `bad/for_head_struct_literal*`). `if`, `while`, `switch`, `match` and `foreach` keep
their condition in parentheses, so the clash cannot happen there. What was left of `~` is below.

- **`~` on integer SIMD vectors.** The integer vector types have `&`, `|` and `^` (note 61), and `~v` was OS2012
  pointing to `v.Not()`. Now `~v` is `v.Not()`: every bit of every lane turned around, the result of `v`'s type, the same
  vector instruction (the checker marks the unary node as the vector operation `kVNot`, which the lowering already
  had). A float vector stays OS2012 (its message points to `T.FromBits`). Vectors are not constants, so nothing folds.
- **`\xHH` escapes.** In a string (normal or interpolated) `\x` and exactly two hex digits (either case) put that one
  byte in the text. `\x00` to `\x7F` are the ASCII characters, as `\u{0}` to `\u{7F}`. `\x80` to `\xFF` are single
  bytes, not characters: `"\xFF"` is one byte, `"\u{FF}"` is two (UTF-8 of U+00FF). So a string with them is UTF-8
  only when its bytes form whole sequences (`"caf\xC3\xA9" == "café"`); the compiler does not check that, as C does
  not, because the use is binary data written as text (a file signature, `"\x89PNG\r\n\x1a\n"`; note 106's and 109's
  ports wrote these with `PushByte`). A `char` holds a Unicode scalar value, so in a character literal only `\x00` to
  `\x7F` are allowed; `'\xE9'` is OS1001 and says to write `'\u{E9}'`. Fewer than two hex digits is OS1001 ("`\x`
  needs two hex digits, as in \x41"), at the literal's position as the other escape errors are (inside an interpolated
  string, at the escape). Rust's rule is the same for characters; for strings Rust refuses `\x80` and up, which would
  leave binary text no way in, so the byte is kept as in C. The escape is read in `ReadEscape` (`ModuleParser.cpp`),
  which now says whether the value is a raw byte; the shared lexer (`okayscript/src/Lexer.cpp`) is not changed (it
  reads `\x` as `x` and the native compiler reads the literal again from the source, as for `\u{..}`). The OkayScript
  lexer (`selfhost/lexer.okay`, note 27) got the same rule, and the self-hosting comparison's random pieces
  (`tests/selfhost/lexdump.cpp`) gained `\x` strings and characters, good and bad, so the two lexers are compared on
  them.
- **`repeat N { }` and `repeat { } until (c)`** (owner point 6). The tracker named the two forms without a shape; the
  shape chosen: the count form takes any whole-number expression, worked out once before the first round, and zero or a
  negative count runs the block no time; the `until` form runs the block, then stops once the condition is true (so at
  least once), the condition in parentheses as `while (c)` and `do .. while (c)` have it. Both need a block. The parser
  makes them into loops the checker already has, so they add no new code below it and cost what those cost:
  `repeat N { B }` is `for $repeatK in 0..N { B }` (a hidden name with `$`, which no program name has; the range's
  type rules, so `N` may be any integer type), and `repeat { B } until (C)` is `do { B } while (!(C))` (`continue`
  goes to the condition, `break` leaves). The count is read with note 82's head rule (`noStructAt_`): a `{` after it
  starts the block, and a struct literal goes in parentheses (OS1002 says so). Messages name the form: a count that
  is not a whole number is OS2002 "`repeat` needs a whole number of times, found double", a condition that is not a
  bool OS2012 "`until` needs a bool condition, found int", a missing `until` OS1002. `repeat` and `until` are not
  reserved: `repeat` starts a loop only at the start of a statement followed on its line by `{`, a number, a name, `-`,
  `~`, or `( .. )` that a `{` follows (so `int repeat`, `repeat += 1`, `repeat++`, `e.repeat`, `repeat(x)` are as
  before; the engine ports use `repeat` as a field and a local). The language server offers both words. The script VM
  still refuses `repeat` (since 2026-12-04, "not in OkayScript yet"); its parser's comment guessed `repeat until (c)
  { }`, and the VM should take the native shape when it gets the loop (point 13, one syntax), so point 6 stays
  **Incomplete**.
- **A method on one field given a view of a sibling field** (OS2049, OS2155). `r.dec.Open(r.bytes.Items())` was
  refused: `r.dec` is lent to be changed (`ref this`), and the argument names `r`, so the call check (note 98's
  `ExclusiveCheck`) said "`r` is lent to be changed in this call, so it cannot be used again in it", and the view check
  (`ViewCallCheck`) said the view "looks into `r`, which the same call may change". Both now ask whether the argument
  reaches the variable only through places apart from the lent one (`UsesOnlyApart`): every use of `r` inside the
  argument is a chain of struct fields and array items (no class object crossed, a method's receiver counted as the
  place it is called on) that note 98's `Compare` finds apart from the lent place (different fields, array items at
  different constant indexes). Then nothing the call changes can move the bytes the view looks at, nor change what the
  argument reads, and the call is allowed. The lent place must itself be in the variable's own storage (`OwnRoot`,
  not a `ref` local, not through a List item or a class object). Refused as before: the same field or one inside the
  other (`r.dec.Open(r.dec.buf.Items())`), array items at indexes not known while compiling, anything through a class
  object (two fields can refer to one object), a lambda or a `match` value that names the variable, and a view taken
  first into a local (`var v = r.bytes.Items()` then `r.dec.Open(v)`, OS2155). That last one is the design left: a
  view local keeps the variables it looks into (`VarInfo::viewRoots`, whole variables), so the checker cannot tell
  that `v` looks only into `r.bytes`. The step is to keep, per root, the place it was taken from (a `Loc`, note 98)
  and to end the view only on a change of a place that is not apart from it (both the "changed in this call" check and
  the "changed, then used" check at `ExprKind::Name`); a place that is not known stays the whole variable, so nothing
  that is refused now becomes allowed by accident. It touches every place that adds a view root (assignments, calls,
  `ref` results, lambdas), so it was left for its own change.
- **A float literal beside a whole number** (found by the language audit; silent wrong answers). In `+ - * / % & | ^`
  with a literal on one side, the checker checked the literal as the other side's type and took that type, without
  looking at what the check gave: `7.5 % 2` printed 1, `9.9 % 4` 1, `long a = 2; 7.5 % a` 0, `7.5 & 2` 1, and
  `7.5 + a` printed 4620130267728707586 (the double's bits added as a long). (`7.5 + 2` was right: arithmetic on
  literals alone is folded as a float constant.) Now (`FloatLiteralSide` in `Check.cpp`): beside an integer variable
  it is the mix two variables give, OS2012 "`%` mixes long and double: convert one side with `as`"; beside a
  whole-number literal the operation is a double one, so `%` and the bit operators give OS2012 "`%` needs integers,
  found double", the rule `7.5 % 2.0` and `double % double` already had (refused, not computed: there is no `%` on
  floats in the language; the remainder of floats is `math.Fmod`).
- **Numbers with more than one `.`** (the same audit). The shared lexer reads digits and dots as one number, so
  `print(1.2.3.4)` printed 1.2 and `double x = 1.2.3` was 1.2 in compiled programs (the script VM already refused
  them). `SplitRanges` (`ModuleParser.cpp`), after it has split the ranges (`0..3`), refuses a number text with more
  than one `.` with OS1001 "'1.2.3' is not a number (more than one '.')", the VM's words, at the number. A text that
  starts with `.` follows a value (`t.0.1`, a tuple's items) and is left to the parser. `0...3` and `1.2..3` (a float
  range) are refused the same way. `selfhost/lexer.okay` has the same rule (the self-hosting comparison checks it).
- **Polymorphic recursion in generics** (tracker rows T-50, C-17). A generic function that calls itself with a type one
  level bigger each time (`Deep<T>` calling `Deep(W<T> { inner = value }, n - 1)`) needs a new instance per depth, and
  `okayscript check` (and the language server, which runs the same checker) never ended. Before each call instantiates
  a generic function, `InstanceDepthCheck` measures how deeply its type arguments nest (type arguments of struct and
  enum instances, element types of pointers, arrays and slices, function parameter and result types); more than 32
  levels (`kMaxInstanceDepth`) is OS2240 at the call, naming the function and the first three instances made
  (`Deep<int> -> Deep<W<int>> -> Deep<W<W<int>>> -> ...`). It stops in about 0.1 s, also through `okayscript lsp`
  (checked by hand with a didOpen request). Real code nests a few levels; a recursion whose type does not grow makes
  one instance and is not affected. A generic struct whose field names a bigger instance of itself
  (`struct W<T> { Box<W<W<T>>>? next }`) does not hang: it is OS2018 "struct W<int> contains itself" (tried by hand,
  not made a test). Not added: a cap on the total number of instances was not added
  (the depth is what grows in this shape).
- **Tests** (written before the code; not run against an unchanged compiler, since no build of main was at hand and
  the disk is tight): `run/bit_not_vector` (every integer vector type against `Not()`, lanes worked out by hand, `~~v`,
  `~m & v`); `run/hex_escape` (ASCII and high bytes, upper and lower case digits, the bytes of `é`, `\xFF` one byte
  against `\u{FF}` two, a file signature, characters `\x00`/`\x41`/`\x7F`, one compared with an `unsigned char`, an
  interpolated string); `run/repeat_loops` (counts from a literal, a call read once, `unsigned long`, a constant, zero,
  a negative number, a field, a struct literal in parentheses; `break`, `continue`, nesting; `until` with a body that
  runs once, `continue` to the condition, `break`; `repeat` still a function and a local's name);
  `run/field_view_apart` (a method on a field with a List view and a string view of siblings, `ref` to a field in a
  plain call, array items at different constant indexes). Bad programs: `bit_not_vector` (now a float vector),
  `hex_escape_short`, `_not_hex`, `_char_high`, `_interp`, `repeat_count_float`, `repeat_until_not_bool`,
  `repeat_no_until`, `repeat_count_struct_literal`, `field_view_same_field`, `field_view_unknown_index`,
  `field_view_apart_then_same` (OS2049) and `field_view_local` (OS2155). `run/float_literal_mix` (the mixes that stay: a literal with
  a float variable either side, `7.5 + 2`, `10.0 / 4`, whole numbers), `bad/float_literal_mod_int`, `_and_int`,
  `_mod_var`, `_plus_var`, `_or_var`, `bad/number_two_dots`, `_decl`. `bad/generic_deep_recursion` (OS2240; before the change
  `check` ran until a 10 s timeout stopped it). `tests/fmt/cases/statements` has both loops
  (`okayscript fmt` keeps the space written between `repeat`/`until` and `(`, as either may be a name). RUNRESULTS
- **Not done.** The VM side of `repeat` and `\x`; the view-local case above. Other gaps the ports noted and this note
  did not take: an `export "C"` function of an imported module used as a C function pointer on windows-x64, `in` as a
  parameter name, `[0; N]` array repeats, `.Copy()` of a struct with a `string` field, `ref var` through `(*p).`, and
  `List.Set` (note 109's list).
- **Written from** our own compiler code and these rules: the hexadecimal escape of C11 6.4.4.4 (one byte), fixed at
  two digits, and the Unicode standard's definition of a scalar value for characters; the loops from the owner's point 6. Our own code; no
  other project's code. **Possible IP conflicts:** none found.

## 115. Compile time and memory: the inlining budget, unreachable functions left out, `-O` (2026-12-08)

Work order step 13 of `okayscript/LANGUAGE_COMPLETENESS.md` (rows O-5, O-25, O-2, D-20, D-22; O-27 for the wiki).

**The problem.** The audit of main 2877ea1ca: a 14,000-line file that is a chain of 2,000 functions, each calling the
next, took 354 s, 1.1 GB and made a 14.8 MB program with `--release`; a one-line program took 1.9 s with `--release`
(0.22 s by default) and the 52-line json_bench 6.4 s. On this machine the same shapes measured 10.65 s, 925 MB and
12.3 MB (the chain), 0.94 s (hello world) and 2.92 s (json_bench): the size and memory match the audit, the time does
not (a busier machine then; the chain file of the audit was a scratch file and is not in the repository, ours is
`tests/compile_time/gen_stress.py chain 2000`). `OKAYCODEGEN_TIME=1` (new, `PhaseClock` in `ir/ir.hpp`) printed each
phase's time and peak memory and showed four causes.

**1. Inlining had no total.** `opt/inline.cpp` limits what one pass adds to one caller (1,200 instructions), and
`opt/opt.cpp` runs up to four passes. In a chain each function inlines the next, the next's callee and so on until
its 1,200 are used, so every function of the program grows by that much. Now `InlineBudget` (`opt/opt.hpp`) is one
total for the whole optimization: three times the module's instructions (outside cold blocks) when the first pass
starts, at least 40,000; every inlined copy draws on it, and a call whose copy no longer fits stays a call. The
numbers came from the 19 benchmarks: the most any used was json_typed's 17,372 instructions added to a module of 8,306
(2.1x), string_bench 2.9x of a small module; 40,000 or 3x leaves all of them untouched (their `--release --ir` is the
same), while the chain stops at 40,000 added instructions instead of 2.4 million. Callers take the budget in module
order; that only matters for a program that reaches the total, which none of the benchmarks or tests does. A per-caller
cap across passes was considered and not taken: it changes the benchmarks' code for nothing the total does not
already bound. test_opt's 400-function chain failed first (2,396 -> 132,296 instructions) and now passes (14,704).

**2. The standard library went through the optimizer every build.** Lowering emits every function of every module
imported (187 functions for hello world), and nothing removed the unused ones before the optimizer and the writer.
`PruneExecutable` (`SharedRuntime.cpp`, beside `PruneRuntime`, using the same `KeepReachable`) keeps, for an
executable, the functions reached from `main` and the compiler's own `__okay*` functions (the start code's
initializers and finalizers, the Windows layer and stand-ins, which program writers call by name), through calls,
symbol addresses and every data item's relocations; every data item stays (the writer fills some by name). Hello
world goes to 16 functions. This replaces the cache the work order named (D-20 stays Missing): with the unused library
gone, hello world's `--release` build is 0.09 s, so a cache would save little and would need invalidation. Objects
(`--emit obj`, `--emit runtime`) are not pruned this way: their functions are called from outside.

**3. Constant propagation on big functions.** `propagate` (`opt/scalar.cpp`) repeats rounds over every block, each
walk copying and joining a state of every register; json_bench's `main` after inlining has 363 blocks, 1,751 registers
and needs 17 rounds. A block is now walked again only when a predecessor's facts (state, reachable successors) changed
after its last walk: its walk would give the same result, so the rounds, their count (the round budget) and the code
are unchanged. `Cell` went from 24 to 16 bytes (field order).

**4. Quadratic memory.** The redundancy pass (`opt/cse.cpp`) copied its table into each dominator-tree child; a long
chain of blocks (overflow checks: each splits the block) held one growing copy per level. The last child now gets the
parent's table moved in (the parent needs only its marks afterwards). `splice` in `opt/inline.cpp` cut a block at each
inlined call and kept the old capacity each time (46 MB per caller with 300 inlined calls); it now gives it back.

All four are checked to change no code: the `--ir` of every function kept, compared against main's compiler for the
19 benchmarks and 414 test programs (`run/`, `run/*/main.okay`, `panic/`), default and `--release`: no difference. The
ARM64 instruction counts of `bench_check.py` equal main's (json_bench +0.63% and json_typed_bench +0.83% against the
stored baseline are main's too, under the 2% limit); `run_compare.sh` (3 runs) all 19 outputs the same bytes, every
benchmark within 2x, geometric mean 0.98 (main 1.04 in the same session: noise).

**Results** (best of 3, wall clock, peak memory, program size; shared machine): hello world `--release` 0.94 s ->
0.09 s, 0.35 -> 0.05 MB; json_bench `--release` 2.92 s -> 1.21 s; chain 250 `--release` 1.80 s -> 0.23 s; chain 500
2.97 s, 241 MB -> 0.23 s, 48 MB; chain 2,000 10.65 s, 925 MB, 12.31 MB -> 0.32 s, 67 MB, 0.80 MB; fan-out 300 default
2.42 s, 263 MB -> 1.14 s, 159 MB, `--release` 2.74 s, 369 MB -> 1.02 s, 114 MB.

**`-O`.** `--release` was the only way to get level 2 and also made overflow wrap. `-O` (also `--optimize`) is level 2
with every check of a debug build (overflow panics, the leak report, `debug` true for `when`); `--release` is unchanged.
Only `Driver.cpp`'s choice of level reads it, so the shared runtime's mark (which names `--release`) is the same as a
debug build's. Fan-out 300 with `-O` takes 3.2 s and 160 MB: its four big functions keep their overflow blocks, and
the scalar passes' state is per block per register.

**Test.** `tests/compile_time/run_compile_time.py` (in `build.sh --test`) builds the 2,000-deep chain and the
300-wide fan-out with `--no-opt`, `-O` and `--release`, runs them (the printed number is worked out by the generator),
and fails a build over 30 s, over 300 MB, or an optimized program over 3 times the `--no-opt` one. Main's compiler fails
it on the chain's memory (925 MB) and size (9.5x); today's builds take at most 3.4 s and 160 MB, so the limits leave
room for a loaded machine while still catching the old growth.

**Not done.** Several errors per run, warnings, "did you mean" and the language-server requests of step 13; a cache
or incremental build (D-20); the scalar passes' dense per-block state (big single functions still cost seconds).

**Written from** our own compiler's code and measurements; the inlining budget is the general idea of a unit growth
limit (any optimizing compiler textbook's size-limited inlining; Aho, Lam, Sethi, Ullman, "Compilers", procedure
calls), reachability is a plain graph walk. No other compiler's code or tool was read or run. Our own code.
**Possible IP conflicts:** none found.

## 116. Language and systems gaps, part 4: bit assignments, loop names, type aliases, static checks, checked arithmetic, opaque pointers, bit functions (2026-12-09)

Owner, 2026-12-09: "keep going full force on expanding okayscript". Work order steps 11 and 12 of
`okayscript/LANGUAGE_COMPLETENESS.md`, native compiler only (the script VM has none of these yet, so the tracker rows
say "native only"). Each part has its tests on linux-x64, the windows-x64 stand-ins and the linux-arm64 simulator.

### 116.1 Bit assignments `<<= >>= &= |= ^=` (tracker row S-39)

- **What.** `a <<= n` is `a = a << n` with the place `a` worked out once (`arr[Index()] |= 1` calls `Index` once), and
  the same for `>>=`, `&=`, `|=`, `^=`. Locals, fields, elements, class fields, places behind pointers; in generics
  (`T: math.Integer`) and while compiling.
- **Reading.** The shared lexer has no tokens for them and is not changed (another branch is moving literal reading
  there). The parser reads the pairs the lexer already gives, side by side with nothing between: `<` `<=`, `>` `>=`,
  and `&`, `|` or `^` then `=` (`BitAssign` in `ModuleParser.cpp`, the way `+%=` is read). No expression has those
  pairs, so the binary operator loops stop before them. `a & = b` (a space inside) stays OS1002.
- **Checking.** The place must be a whole number (OS2012 on a float). `&= |= ^=` take a value of the place's type
  (OS2002 otherwise, as `+=`). The shifts take a count of any integer type; a constant count below zero or not below
  the width is OS2015, the words of `<<`. A constant place is OS2022.
- **Code.** Nothing new: the statement reaches `Arith` in `Lower.cpp` with the operator without its `=`, which already
  had the shift panic ("shift past the width of long (count 64)"), the cut to the place's width after `<<` and the
  arithmetic `>>` of signed values. The compile-time evaluator's `Arith` is shared the same way.
- **Formatter.** `okayscript fmt` knows the five operators (one piece each, a space either side).
- **Tests.** `run/bit_assign`; `bad/bit_assign_float`, `_shift_wide`, `_shift_float`, `_const`, `_width`, `_spaced`;
  `panic/bit_assign_shift`; `tests/fmt/cases/statements`. The first build of this branch already had the change, so
  the run test was not seen failing first; before, the tracker's audit recorded the parse error.

### 116.2 Named loops: `name: loop`, `break name`, `continue name` (tracker row S-61)

- **Syntax chosen.** `rows: for y in 0..4 { .. }`: a plain name and a `:` on one line, then the loop (on that line
  or the next); `break rows` and `continue rows` with the name on the keyword's line. Other forms were weighed: a
  word after the loop head (`for .. named rows {`: more to type, and `x in list as rows` already means a
  conversion), a count (`break 2`: breaks silently when a loop is added in between), and the loop variable as the
  name (`break y`: `while` and `repeat` have none). A name and a colon is the least to learn and is the common shape
  of labels in many languages, not one language's; there is no `goto` and a name goes only on a loop.
- **Reading.** `AtLoopName` (a name, then `:` on its line, at the start of a statement; `case` and `default` are
  left to the switch) reads the name, checks that a loop follows (OS2260 otherwise) and puts it on the loop's
  statement (`Stmt::label`). `LeaveName` reads the name after `break`/`continue`, also in `F(x) catch break rows`.
  `repeat` loops are made into `for`/`do` loops by the parser and keep the name.
- **Checking.** `LoopCtx` has the name. A loop whose name an enclosing loop has is OS2260. `break name` finds the
  innermost loop of that name on the checker's loop stack and adds its flow to that loop's breaks (or continues), so
  the move, view and "set on every path" rules see the jump as they see a plain one (`bad/loop_label_moved`: a value
  moved before `continue rows` is OS2059, the plain rule). The stack is emptied for a lambda and for a `defer`'s
  statement, so a name outside them is not found (OS2260; OS2184 in a `defer`, the plain rule's words). The loops
  the checker makes in place of the written one (`for i in a..b`, a walk with `Next()`, a query's loop) take the
  name over (`NameFrom`).
- **Code.** `LoopLabels` in `Lower.cpp` has the name. `break`/`continue` picks the loop by name, runs `CleanTo` down
  to that loop's mark and jumps to its label. `owned_` already holds, in order, every value and `defer` of the blocks
  in between, so they end innermost first with no new mechanism. No new IR: the same code as leaving through flags
  and `if`s, less the flags.
- **Compile time.** The evaluator keeps the name of a `break`/`continue` on its way out (`leave_`); a loop passes it
  on unless it is its own (`Passes`), and a `switch` ends on a plain `break` only.
- **Tools.** `okayscript fmt` writes `name: loop` (no space before the `:`, one after) and now checks that the pairs
  of 116.1 stay side by side. The language server: hover on a loop's name, and definition from the name in `break` /
  `continue` to the loop (`Hit::LoopName`); `tests/lsp/newsyntax.okay`.
- **Tests** (seen failing first with OS1002 at the `:`): `run/loop_labels` (C-style `for`, ranges, `while`, `do`,
  `foreach` over an array literal, a List of Lists, `text.Split`, a string, a query; `repeat` both ways; a `switch`
  inside; `catch break name`; destructors and `defer`s on two levels with the order worked out by hand; a name used
  twice in a row; a value moved before `break name`; a constant made at compile time), also with `--release` and
  `--no-opt` by hand; eight `bad/loop_label_*`.
- **Not done.** `break` with a value and a `loop` keyword (the other halves of row S-61): not planned, `while (true)`
  with a variable does the same. The VM side.

### 116.2a A check asked for by the coordinator: a float literal right of a whole-number variable

`var x = 5; print(x / 2.0)` (printed 0 on main) and `int i = 3; print(i * 1.5)` (an overflow panic on main) were
tried on this branch, with every arithmetic and comparison operator and the compound assignments: all are refused
(OS2012 "mixes int and double: convert one side with `as`", "compares int and double"; OS2002 "expected int, found
double" for `i *= 1.5`), since note 112's fix handles the literal on either side. No code change. Twelve refusal
tests keep it so: `bad/float_literal_right_*`.

### 116.3 Type aliases: `type Name = Existing` (tracker row T-55)

- **What.** `type Id = unsigned long`, `public type Words = c.List<int>`, `type Handler = (int) => int`,
  `type Row = int[3]`, and with parameters `type Many<T> = c.List<T>`. Module level only. A pure alias: `Resolve`
  returns the very `Type` object the target resolves to, so nothing else in the checker, the lowering or the debug
  information knows an alias was written (messages and debuggers show the type's own name).
- **Reading.** `type` is not reserved: it starts an alias only when a name and then `=` or `<` follow on its line
  (`AtTypeAlias`), so `type = 1` and a field named `type` stay. The parser's first pass over the tokens (the one that
  collects struct names, so `Name {` can be read as a struct literal and `Name<` as a type) also takes alias names.
  `AliasDecl` in `ModuleAst.hpp`; `ModuleFile::aliases`.
- **Checking.** `DeclareAliases` registers each alias in its module's scope after structs, enums and interfaces (a
  second declaration of a name is OS2004; the name of a type of the language is OS2261). `Resolve` asks `FindAlias`
  after type parameters and the built-in types and before interfaces, structs and enums: the module's own alias, a
  public one of an imported module (`names.Meters`; a private one is OS2030), a public one of the prelude.
  `AliasOf` resolves the target in the alias's own module scope and file (`InFile`), once for an alias without
  parameters (`state` 0, 1, 2), each time with the arguments bound for a generic one (`bind`, as a generic struct's
  fields are resolved). Aliases without parameters are all resolved once after the declarations, so a wrong target
  is an error where the alias is written even when nothing uses it.
- **Cycles.** An alias met again while it is being resolved is OS2261 with the chain (`A -> B -> C -> A`), also
  through a type argument (`type Nest = c.List<Nest>`). A generic alias that names a bigger instance of itself each
  time (`type Wrap<T> = Wrap<ptr<T>>`) is stopped when 32 aliases are being resolved at once, the same message. A
  struct whose field names an alias of a type that holds the struct by value is the existing OS2018.
- **Names used as values.** `FindNamed` (what `Point { .. }`, `Scores()`, `Shade.Green`, `x is Pet`, `extend Pet`
  and constraints `T: Speaker` look names up with) asks `AliasNamed` first: an alias without parameters whose type is
  a struct, enum or interface stands for that one. `TypeCallee` knows alias names, so `Many<int>()` and
  `names.Words()` make the value. Programs with no alias anywhere skip the lookups (`aliasInfos_.empty()`).
- **Tools.** The language server: hover (`type Many<T> = c.List<T>`) and definition on an alias of the file, and
  aliases in the outline. `okayscript fmt`: nothing new needed (`tests/fmt/cases/layout`).
- **Tests** (seen failing first with OS2001 "unknown type `type`"): `run/type_alias` (two modules), eleven
  `bad/type_alias_*`. By hand: `extend` through an alias, an alias of an interface as a constraint and as a value's
  type, `is` and `as` with aliases, a program file.
- **Not done.** An alias inside a function; an alias that makes a new distinct type; the VM side. A generic alias
  cannot be used without its arguments (`Many()` does not work out `T`).

### 116.4 Checks while compiling: `const assert(condition, "message")` (tracker row C-7)

- **Syntax chosen.** `const assert(LIMIT % 8 == 0, "LIMIT must be a multiple of 8")`. `const` is the language's word
  for "known while compiling", and a constant is `const [Type] name = value`, so `const assert (` starts nothing
  else and no word is reserved (`assert` stays a usable name). The message is a plain text literal and may be left
  out.
- **Where.** In a module (`AssertDecl`, `ModuleFile::asserts`; checked once all declarations are known, before the
  bodies), in a function (`StmtKind::ConstAssert`), and in generics.
- **How it is worked out** (`ConstAssert` in `Check.cpp`). The condition is checked as a `bool` (OS2012 otherwise).
  If the checker has not folded it already (literals, constants, `SizeOf<T>()`, operators on those), the existing
  compile-time evaluator runs it (`ConstFromCall`, the path a constant's value takes; it now gets any expression,
  not only a call at the top, so `Later() == 7` works here). A panic or something the evaluator does not do is its
  OS2020 at that place. A condition that reads a local or module variable is refused before the evaluator sees it
  (OS2262, naming the variable). False is OS2262 "const assert failed: message", with " (in Small<Big>)" in a
  generic instance. The statement then becomes an empty block: no code, no data.
- **Generics.** Bodies are checked per instance on their own copy, so the condition is worked out with the real
  types. The one check of a constrained generic against its constraints (type arguments that are the parameters
  themselves, where `SizeOf<T>()` has no meaning) type-checks the condition and stops there. Inside
  `when T == double { } else { }` only the chosen block's assertion is reached.
- **Tools.** The language server walks module-level conditions (hover on a constant in one) and shows a failing
  assertion as a diagnostic; `okayscript fmt` needs nothing new.
- **Tests** (seen failing first: OS1002 "expected '='"): `run/const_assert`; nine `bad/const_assert_*`.
- **Not done.** A message built from values (interpolation); the VM side.

- **With note 117 (several mistakes per run), after the merge of 2026-12-09:** each module-level `const assert` is
  one item of the report, so every one that fails is listed in one run (`bad/const_assert_two`, the whole report);
  the alias pass of 116.3 is an item pass too.

### 116.5 Checked and saturating whole-number arithmetic (tracker rows T-13, T-14, M-22, L-49)

- **Shape chosen.** One shape, an Optional: `math.CheckedAdd(a, b) -> T?` (`CheckedSub`, `CheckedMul`,
  `CheckedDiv`) is None when the exact result is no value of `T`; it goes with `??`, `match` and `if (x is Has(v))`
  like every other `T?`. The saturating ones give a `T` (`SaturatingAdd`, `SaturatingSub`, `SaturatingMul`). Under
  both are four tests that give only the `bool` (`math.AddOverflows(a, b)`, `SubOverflows`, `MulOverflows`,
  `DivOverflows`) and the limits `math.MinValue<T>()`, `math.MaxValue<T>()`. `math.Narrow<To>(x) -> To?` is the
  checked conversion between integer types. All for every integer type; none panics or wraps, in any build.
- **Library** (`okay/math.okay`, one block at the end of the file): the seven generic functions are a test and a
  wrapping operator (`if (AddOverflows(a, b)) { return None } return a +% b`); saturation picks the end from the
  signs (a sum can only pass the end `b` points to; a product that does not fit is the largest value when the signs
  agree). `NarrowFrom<To, From>` is `Narrow`'s body: `x as To` kept when converting back gives `x` and the sign did
  not change (that pair of tests is right for every pair of widths and signs, tried by hand on each kind of pair and
  in the test). `math.Narrow<To>(x)` is rewritten by the checker to `NarrowFrom<To, From>(x)` with `From` the
  argument's type, since a call gives either all type arguments or none.
- **Compiler** (`MathIntrinsic` in `Check.cpp`): the tests take two whole numbers of one type (a literal takes the
  other side's type; OS2002 otherwise; OS2124 on a type parameter without `math.Integer`) and fold when both are
  constants (`IntIntrinsicValue` in `Check.hpp`, exact 128-bit arithmetic, shared with the compile-time evaluator,
  so `const assert(!math.AddOverflows(LIMIT, 1))` works). `MinValue`/`MaxValue` are constants.
- **Code** (`IntOverflows` in `Lower.cpp`). Under 8 bytes both operands are exact in a 64-bit register, so the
  operation is done once in 64 bits and the result fits when cutting it back to the type changes nothing (three
  instructions, no branch). For 8 bytes the new IR instruction `Op::Bit` with `AddOv`, `SubOv` or `MulOv` reads the
  flags of the operation itself: x86-64 `add`/`sub` then `seto` (signed) or `setc` (unsigned: a carry out or a
  borrow), `imul` then `seto`, `mul` then `seto` (the high half is not zero); AArch64 `adds`/`subs` then `cset vs`,
  `cs` or `cc`, `smulh` compared with the low half's sign, `umulh` compared with 0. `DivOverflows` is two compares.
  The debug build's own overflow panics (`Checked` in `Lower.cpp`) were left as they are, so no benchmark changes.
- **`Op::Bit` in OkayCodegen** (`tools/okaycodegen/ir/ir.hpp`): one new IR operation for bit counts, byte order,
  rotates and the three overflow tests; which one is kept with the width in `extra` (`makeBitExtra`), so the passes
  that compare instructions by their fields tell them apart with no change. It is pure (`pureOp`), so dead ones go,
  equal ones are shared and invariant ones leave loops; `foldBit` gives its value for constant operands
  (`opt/scalar.cpp` and `opt/ctfe.cpp`); `opt/select.cpp` does not count it as cheap. Selection: `emitBit` in
  `x64/select.cpp`, a case in `arm64/select.cpp`; new encoders `rbit`, `rev`, `clz`, `rorv`, `cnt16b`, `addv16b`;
  the AArch64 simulator learned RBIT, REV, CLZ and CNT. The bit kinds are used by 116.7.
- **Tests** (seen failing first: OS2001 "`math.SaturatingAdd` is not in okay.math"): `run/checked_math`, 274 lines:
  every function at the edges of all eight integer types, then every pair from lists of run-time values (module
  variables, so nothing folds) for `long`, `unsigned long`, `int` and `unsigned char` through the tests, the checked
  and the saturating functions, then signed corners, division and 17 conversions. The expected lines were worked out
  with exact integers by a script outside the repository, not by the compiler. The same output with `--release`
  and `--no-opt`, on linux-x64, the windows-x64 stand-ins and the linux-arm64 simulator (both build modes each).
  Six refusal tests.
- **Written from** the two's complement rules of the language (section 2), the Intel SDM vol. 2 (ADD, SUB, IMUL,
  MUL, SETcc and their flags) and the Arm ARM C6.2 (ADDS, SUBS, SMULH, UMULH, CSET). Our own code.
- **Not done.** Checked shift, negate and remainder; a checked float to integer conversion; the debug build's
  overflow panics through the flags (it would shorten them; kept for a change of its own with the benchmarks); the
  VM side.

### 116.6 Pointer gaps: `ptr<void>`, pointer minus pointer, comparisons (tracker rows Y-2, Y-3)

- **`ptr<void>`.** A pointer to memory of no known type, C's `void*`: `Resolve` makes it `PtrTo(voidT)` (`void`
  stays no type of value anywhere else). It is held, passed, returned, kept in fields, compared, and cast to and
  from `ptr<T>` and whole numbers with `as` in `unsafe` (the existing pointer casts). No conversion happens by
  itself in either direction (`ptr<void> w = p` is OS2002): the cast is the place the reader sees the type change.
  What needs the pointed-at type is OS2263 through `NotThroughVoid`: `*p`, `p[i]`, `p[a..b]`, `p + n`, `p += n`,
  `q - p`. Nothing changes in the lowering (a pointer is 8 bytes whatever it points at) or in the debug
  information checks (`check_dwarf`, `check_pdb` pass on the test program).
- **`q - p`.** Two pointers of one type, in `unsafe` (it is pointer arithmetic): how many elements `q` is after `p`,
  a `long`, negative when `q` is first. `kPtrDiff` on the Binary; `Lower.cpp` subtracts the addresses and divides
  by the element's size (signed; the optimizer makes it a shift for a power of two; no division for one byte).
  Two pointer types are OS2002, two pointers added OS2012, an element type of no bytes OS2012. That both point into
  one array is the unsafe code's promise, as for every pointer use. Not run by the compile-time evaluator.
- **Comparisons.** `== != < <= > >=` on two pointers of one type were already accepted (the audit's row said not);
  they compare addresses as unsigned numbers and need no `unsafe` (nothing is read). Now tested; two pointer types
  are OS2012.
- **Tests** (the `ptr<void>` ones seen failing first with OS2011 "not in the language yet"): `run/pointer_gaps`
  (distances in `int`, `long`, 3-byte struct and byte elements; every comparison; `ptr<void>` as a parameter, a
  field, a result of casts, through the allocator; `ptr<ptr<void>>`), fifteen refusal tests. By hand: an object with
  `ptr<void>` in `extern "C"` and `export "C"` signatures compiles.
- **Not done.** A `null` word; comparing a pointer with a literal 0; the library's raw-memory functions still take
  `ptr<unsigned char>`.

### 116.7 Bit functions: `math.CountOnes`, `LeadingZeros`, `TrailingZeros`, `RotateLeft`, `RotateRight`, `SwapBytes` (tracker row Y-8)

- **Names.** Plain words for what each gives: the count of 1 bits, the zeros above and below, the bits turned
  round, the bytes swapped. For every integer type, in the value's own width. The counts give an `int`; the others
  the operand's type. `LeadingZeros` and `TrailingZeros` of 0 are the width; a rotate's count is any whole number,
  taken modulo the width (so a negative one turns the other way, and no count panics).
- **Compiler.** `MathIntrinsic` (OS2002 for a float or `bool`; OS2124 on a type parameter without `math.Integer`);
  constants fold in the checker and the compile-time evaluator runs them, both through `IntIntrinsicValue`.
- **Code** (`BitFunction` in `Lower.cpp`, `Op::Bit` of 116.5). `Op::Bit` counts and swaps 64 bits and rotates 64 or
  32; a narrower value is zero-extended first and the answer corrected: leading zeros less the `64 - w` gained,
  trailing zeros of the value with bit `w` set (so 0 gives `w`), the 64-bit byte swap moved down from the top, 8 and
  16 bit rotates as two shifts and an OR.
  - AArch64 (base instruction set, Arm ARM C6.2 and C7.2): `clz`; `rbit` + `clz`; `rev`; `rorv` (left is right by
    the negated count); the count of ones is `fmov` to a vector register, `cnt` per byte, `addv`, `fmov` back.
  - x86-64 (Intel SDM vol. 2): `bswap`, `rol`/`ror` by `cl` or a constant (the 32-bit forms for `int`); `bsr`/`bsf`
    with `cmovz` for the 0 case (their result is undefined for 0) and `xor 63` to turn an index into a count. The
    target baseline decides the rest: `popcnt`, `lzcnt` and `tzcnt` are CPUID feature bits that the first x86-64
    processors lack, the compiler has no CPU feature switch, and every other instruction it emits is in the
    baseline (SSE2 at most, note 61), so the count of ones is the in-word parallel sum: pairs, fours, bytes, then
    one multiply adds the bytes (20 instructions, no branch, no table). A `popcnt` path behind a feature switch
    is listed as not done.
  - The optimizer folds constant operands (`foldBit`), shares equal ones and moves invariant ones out of loops.
- **Tests.** `run/bit_functions`: every function on 11 to 14 values of each of the eight integer types (edges, bit
  patterns), each value rotated both ways by 14 counts (0, in range, the width, past it, negative): 3,207 lines
  against exact integers from a script outside the repository; the values come from module variables so the
  instructions run. Then constants (`const`, seven `const assert`s), a function run by the compile-time evaluator
  and again at run time, a hash step. The same output with `--release` and `--no-opt` on linux-x64 and with
  `--release` in the simulator and the stand-ins. Five refusal tests. The run test was written before the code but
  first run after it (one build for 116.6 and 116.7, the build queue being long), so it was not seen failing.
- **A second run test, added when the work was checked (2026-12-09):** `run/bit_functions_mixed`, the paths the
  first one leaves out: rotates by a count written in the program on run-time values (the x86-64 `rol`/`ror`
  immediate forms, 31 of them over all eight types), the overflow tests with one side written in the program (the
  `imul` immediate form, powers of two), eight values alive across each bit function, a loop with invariant and
  changing operands, the functions on `T: math.Integer`, and the bit assignments of 116.1 with them. 95 lines
  against exact integers from a script outside the repository. It passed when first run (it found no bug), in the
  debug build, `--release` and `--no-opt`, on linux-x64, the simulator and the stand-ins.
- **Written from** the definitions of the operations, the Intel SDM vol. 2 and the Arm ARM instruction pages named
  above, and the parallel bit count as a general method (Warren, "Hacker's Delight", chapter 5; no code taken).
- **Possible IP conflicts for 116 as a whole:** none found. No data tables, no other project's code or names.
- **Not done.** `popcnt`/`lzcnt`/`tzcnt` behind a CPU feature switch; a bit reverse; one-instruction 8 and 16 bit
  rotates; runs on real Windows and ARM64 hardware (the simulator and the stand-ins only); the VM side.

## 117. Compiler reports: several mistakes per run, warnings, "did you mean", and the language server's missing requests (2026-12-09)

Work order step 13 of `okayscript/LANGUAGE_COMPLETENESS.md` (rows D-9, D-12, D-16, D-17, D-18, D-19). Before: the
compiler stopped at the first mistake, had no warnings, said only "unknown name" for a misspelt word, and the language
server sent one diagnostic and refused references, highlights, signature help, workspace symbols and code actions.

- **Mistakes stay thrown; some places catch.** Inside the parser and the checker a mistake is still a thrown
  `CompileError` (`Diag.hpp`), so the 13,000 lines that find mistakes did not change. What changed is who catches:
  - *Parser* (`ModuleParser.cpp`, `Recovering`): one top-level declaration (or top-level statement of a program file)
    at a time. After a mistake the parser's small state is cleared and reading goes on at the next token in the first
    column that starts a declaration (a program file: any token there that does not close something). The first column
    is used, not brace counting, because the usual syntax mistake is a missing or extra brace. `ParseModule` still
    throws the first mistake; the later ones are in an optional list. A file with a syntax mistake is not checked.
  - *Checker* (`Check.cpp`), with a `CheckReport`: `Item` wraps one item of a pass (a file's declarations, a struct's
    layout, a function's signature, a constant, a function body), `BlockStmts` wraps each statement. `Record` keeps
    the mistake; `StatementFailed` puts the checker's per-function state back to where the statement began (scope,
    loop, try, defer and lambda stacks by their sizes; the flow facts become "everything is set, nothing moved, this
    place is reached", so nothing after the statement is refused for what it might have done).
  - A declaration pass that found mistakes ends the run (`PassEnd`): the next pass builds on what it made. Function
    bodies, constants and module variables are the passes whose mistakes are all reported together.
- **No follow-on mistakes** ("poison"). What depends on something that failed ends quietly, with a `CompileError`
  marked `silent` that is counted but never printed: a use of a variable whose declaration failed (`poisoned_`, asked
  only where "unknown name" would be said); a struct, enum, interface, constant or module variable left "in progress"
  by a mistake (state 3); a function body with a failed statement (its end-of-body checks, "can reach its end
  without returning", are skipped, and a body asked for in the middle of another one, for a compile-time call, is not
  used); a lambda with a failed statement (the statement it is in ends). A `try` block with a failed statement is not
  told "nothing in it can fail". Values worked out by running code and the thread race check run only when no
  statement failed. One mistake per place, and per message inside copies of generics, is kept.
- **Order and cap.** The first mistake found is printed first: it is exactly the one mistake the compiler gave
  before, so the first line of every older `bad/` test is unchanged (the 688 of them pass unedited). The rest follow
  in file order. 20 are printed, then `... and N more errors`; the checker stops looking after 100. Not chosen:
  sorting all of them, which would have put a later-found mistake of an earlier line first and changed what existing
  tests and users see first.
- **Inside copies made for a field or a case** (`when foreach`, design note 67) the statement level does not catch:
  the mistake must pass `FieldLoop`, which adds which copy it was.
- **Warnings** (`Warn.hpp`, `Warn.cpp`): codes OS3001 to OS3006, printed after the mistakes with the word `warning`;
  exit code unchanged (0 for a correct program). `--warnings-as-errors` (exit 2) and `--no-warnings`. OS3001 to
  OS3005 are found on the syntax tree as the parser made it, before the checker rewrites it: one walk per file of the
  program's own files, with a scope stack (no name hides another in OkayScript, so a use is the innermost
  declaration of that name). The checker adds what needs types: it marks the unused variables it met and drops the
  ones whose type has cleanup (`NoteWarnVars`), and finds OS3006 (`AlwaysCompare`). A name starting with `_` and a
  line with `// allow(CODE)` are the two ways to silence one. Choices that keep warnings true: a parameter is only
  reported where nothing else fixes the function's shape; an import is used when `alias.` is written anywhere after
  the import lines (comments and strings count: a warning that is wrong is worse than one that is missing), and
  `okay.thread`, `okay.async` and modules that add `extend` methods, attributes or C functions are never reported;
  unreachable code is only what follows a `return`, `break`, `continue`, `throw` or `panic(..)` in the same block;
  OS3006 is only an unsigned value against a literal 0, outside generics.
- **"Did you mean"** (`Diag.cpp`, `ClosestName`): the edit distance with swaps of neighbours over the names that
  could have been meant (locals, the module's names, the prelude's public functions, imports; a type's fields and
  methods; an enum's cases; a call's parameter names; an imported module's names; the library's modules). Allowed
  distance 1 for words up to 4 letters, 2 up to 8, else 3; a suggestion only when one name is strictly the closest.
  It is a second line (`note`), so first lines do not change. The names are gathered only when a mistake is made.
- **Language server** (`Lsp.cpp`): all diagnostics of the run (severity 1 and 2); a module file without `main`
  checked as a module; the Program of a run whose only mistakes are in bodies (`FrontendResult::partial`) is used for
  hover, definition and completion, so they work in a file with a mistake; `textDocument/references` and
  `documentHighlight` over rename's `PlacesOf`; `signatureHelp` from the text before the cursor (the open parenthesis,
  the name before it), because a call being typed does not check; `workspace/symbol` over the parsed trees of the
  open documents' folders; `codeAction` for a "did you mean"; incremental `didChange` (TextDocumentSyncKind 2).
  The message shapes are the Language Server Protocol 3.17 specification's (interface facts); the code is ours.
- **Speed** (rule 2b): `okayscript check` of an 18,107-line file, best of 15 runs, measured twice: 0.136 and 0.139 s before, 0.133 and 0.147 s after (the same within this shared machine's noise). A statement costs one
  small state copy more; the warning walk is one pass over the program's own files.
- **Tests.** `bad/multi_*` and `bad/meant_*` with the whole report in `NAME.errs` (`run_tests.sh` compares it when the
  file is there); `warn/` (a new folder: everything `okayscript check` prints, and the exit code);
  `tests/lsp/test_lsp.py`; `scripts/wiki_examples.py` has a `warning=CODE` block and refuses an example that is meant
  to compile and warns. Seen passing on linux-x64 on 2026-12-09: native 343, panic 77, bad 697, warn 9, zero cost 2, same code 7; `test_lsp.py` 123 checks; `commands.sh` 29; `run_fmt.sh`; `wiki_examples.py` 436 of 436; `bench_check.py` unchanged counts; and a scratch run of 35,205 hover, definition, highlight, signature-help and completion requests at every word of 236 `bad/` programs, all answered (it found one crash, hover on a field of a generic struct's own declaration, fixed and now a `test_lsp.py` check). linux-arm64 and windows-x64 suites were not run for this change (unverified).
- **Not done.** Semantic tokens and inlay hints in the language server; `--explain CODE`; a JSON report; more than
  one syntax mistake inside one declaration; going on after a mistake in a declaration pass; warnings for unused
  functions, fields and constants, for code unreachable for other reasons, and for comparisons against other
  constants; the script VM has none of this (it reports as before).
- **Written from** our own compiler code; the textbook dynamic-programming definition of edit distance (with
  neighbour swaps); the Language Server Protocol 3.17 specification for the message shapes. Our own code; no other
  compiler's or language server's code. **Possible IP conflicts:** none found.

## 120. Select over channels, UTC dates, Base64 and CRC-32 in the standard library (2026-12-09)

**Select (okay.sync, `sync.Select`).** Waiting on several channels at once, receiving from whichever has an item first,
with a time limit or none, and a "default" branch (a limit of 0 only looks once).

- **A library type, not syntax.** A case is a call, `sel.Receive(channel, ref out)`, inside `while (sel.Next())`; the
  first case of a round that receives ends the select (`Which()`), and the `if` / `else if` chain the user writes is the
  case list. Why a library call: `Channel<T>` is a library type, every case only needs its `TryReceive` and `Closed`,
  and a generic method takes channels of any item type, so a select needs no grammar, checker or lowering work, runs on
  every target the library runs on, and the thread checker sees ordinary method calls (it already knows a Channel is
  Shareable). Syntax (`select { case x = <-a: .. }` in other languages) would have needed a new statement in the
  parser, the checker, the lowering, the formatter and the language server for the same behaviour.
- **Waiting.** A futex waits on one word, so all channels share one notice word, `selectNotice`. A Channel bumps it
  (and wakes its sleepers) after an item goes in or it closes, only while a select is counted in `selectWaiting`; a
  Send with no select waiting pays one atomic load. A select that found nothing counts itself in, reads the notice,
  tries its cases again, and only then sleeps while the notice is unchanged. The Channel's lock release (an exchange)
  comes before its load of `selectWaiting`, and the select's add to `selectWaiting` before its load of the notice and
  its look at the channels (each a lock exchange), all sequentially consistent: either the Channel sees the waiter and
  bumps the notice (the sleep returns at once or is woken), or the select's look finds the item. Changes on channels
  the select does not watch wake it too; it looks again and sleeps again. On Windows the futex calls go through the OS
  layer's emulation (WindowsOs.cpp) as every okay.sync wait does.
- **Closed channels.** A case reads `Closed()` before `TryReceive`; a channel closed before the look and still empty
  after it can never get another item, so it does not count as open. When no case of a full round is open, the select
  ends with `AllClosed()`.
- **Order.** The cases are tried in the order written: when several have items, the first wins (no rotation; the
  safe, predictable default, written down in the wiki). Sending cases are not done.
- **Tests.** `run/thread_channel_select` (a ready case, two ready cases, the default branch, a 30 ms limit, closed
  channels with an item left, and a consumer that selects over two producers' channels until both close: 1..3000 and
  1,000 words), run by `run_tests.sh` on the three targets and by `thread_stress.sh`; 300 runs on linux-x64 and three
  simulator seeds on linux-arm64 by hand. Benchmarks: no count more than 2% above its baseline (the benchmarks use no
  Channel).
- **Written from** the futex(2) manual page and our own okay.sync code. **Possible IP conflicts:** none found.

**Dates (okay.time).** UTC calendar dates and times: `time.DateTime` (year, month, day, hour, minute, second,
nanosecond), `FromUnix`, `FromUnixNs`, `FromDays`, `UnixSeconds`, `UnixNs`, `Weekday` (ISO: 1 Monday), `DayOfYear`,
`Valid`, `IsLeapYear`, `DaysInMonth`, `DaysFromCivil`, `Iso()` and `ParseIso`.

- **UTC only.** No time-zone database (rule 19a forbids adding one): a parsed offset (`+01:00`) is turned into UTC; a
  date and time with neither `Z` nor an offset is refused instead of guessed. A date alone is midnight UTC.
- **Calendar.** The proleptic Gregorian calendar counted in 400-year cycles of 146097 days, each year started on
  1 March so the leap day is the year's last day. engine.okayguard.backend had the same day counting (a port of the
  engine's AntiCheatBackend.hpp); it moved here and the backend calls it (one copy; `okayguard_backend_compare`
  still gives the C++'s answers, 1 of 1 on linux-x64). Years are ISO 8601's (year 0 is 1 BC); outside 0000 to 9999
  `Iso()` writes ISO's expanded form with a sign (`+10000`, `-0001`); `ParseIso` reads a sign and 4 to 12 digits.
- **Text.** `Iso()` writes `YYYY-MM-DDTHH:MM:SSZ`, and a fraction of 3, 6 or 9 digits when the nanoseconds are not 0.
  `ParseIso` takes RFC 3339's profile: `T`, `t` or a space; `Z` or `z`; `+HH:MM`/`-HH:MM`; a fraction of any length
  (9 digits kept). Second 60 is refused (Unix time has no leap seconds); hour 24 too.
- **Why not in okay.os:** okay.time imports nothing, so a C object of it carries no operating system layer (as
  okay.random); the time now is `time.FromUnixNs(os.UnixTimeNs())`.
- **Tests.** `run/time_dates` (hand-worked values: 1970, 1969, 2000-02-29, 2023, 9999-12-31, +10000, 0001, -0001,
  -0002; nanoseconds; leap years; 25 texts read, 11 of them refused; every day of 4,000 years turned into a date and
  back, and each the next day of the one before).
- **Written from** the Gregorian calendar's rules (Pope Gregory XIII's reform: leap years every 4 years, not every
  100, but every 400), ISO 8601 and RFC 3339's descriptions of the text, and our own engine port. **Possible IP
  conflicts:** none found.

**Base64 and CRC-32 (okay.base64, okay.checksum).** The engine ports already had both, our own and checked against
the C++ (`engine.core.base64`, `engine.core.checksum`, design notes 23.3, 58, 59). Rules 19c and 19d: the code moved
into the library, as okay.random did from engine.core.rng (design note 118), and the engine modules keep only their C
interfaces (one-line functions calling the library's, since an export list names functions of its own module); every
engine caller (`engine.core.inflate`, `engine.okayguard.server_checks`) imports the library module.

- **okay.base64**: everything engine.core.base64 had (`Encode`, `EncodedLength`, `DecodeLenient`, `DecodePadded`,
  `DecodeUnpadded`, `DecodedLimit`, `Value`, `Chars`, the two alphabets), and for programs `EncodeText` (a string) and
  `DecodeText` (strict: the padded or unpadded decoder's rules; `out` unchanged on broken text), which write straight
  into the string's block (the library is one module for `internal`).
- **okay.checksum**: CRC-32 (`Crc32`, `Crc32Str`) and Adler-32 (`Adler32`, `Adler32Str`). Not okay.hash: the prelude
  loads okay.hash into every program, and the CRC table made a one-line program 1,264 bytes bigger (90,592 to 91,856;
  `--release` 47,376 to 48,520). In a module of its own it costs only the programs that import it (90,592 again). The
  FLAC CRC-8 and CRC-16 stay in engine.core.checksum (only the FLAC decoder uses them).
- **Tests.** `run/base64_crc32` (RFC 4648 section 10's vectors padded and unpadded, the URL alphabet, eight broken
  texts refused; CRC-32's check value CBF43926 of "123456789", a running CRC, the empty input, 414FA339; Adler-32 of
  "Wikipedia" 11E60398, worked out by hand); the interop comparisons with the C++ that use the moved code:
  `base64_compare`, `checksum_compare`, `inflate_compare`, `flac_compare`, `okayguard_backend_compare`,
  `okayguard_server_compare`.
- **Written from** RFC 4648, ISO 3309 / ITU-T V.42 and RFC 1950 section 8.2 (through the ports, which were). **Possible
  IP conflicts:** none found.

## 121. `File.Truncate` and `File.Sync`; regular expressions (okay.regex) (2026-12-09)

**Truncate and Sync (okay.fs).** The two calls 118.3 left open.

- **System calls.** `FTRUNCATE` (x86-64 77, arm64 46) and `FSYNC` (74, 82) in the table
  (`okayscript/native/src/Target.cpp`), so `okay.arch.linux_x64` has them; okay.os.layer's Linux file calls them
  (`Truncate`, `Sync`; a signal before the call was done is retried, as `Read` and `Write` do).
- **Windows.** `SetFileInformationByHandle` with FileEndOfFileInfo (6) rather than `SetFilePointerEx` +
  `SetEndOfFile` (which 118.3 named): one call that leaves the position alone, as `ftruncate` does, so nothing has to
  be put back and no other thread can see the moved position. `FlushFileBuffers` for `Sync`. The kernel32 stand-ins
  model both with `ftruncate` and `fsync` (only class 6 of SetFileInformationByHandle; another class panics).
- **Meaning.** `File.Truncate(size)` cuts the file or makes it longer with zero bytes; the position does not move.
  A size above 2^63 - 1 is `InvalidArgument` before any call (Linux takes a signed length). A file not opened to
  write is `InvalidArgument` on Linux (EINVAL, ftruncate(2)) and `NotAllowed` on Windows (ERROR_ACCESS_DENIED); the
  two are left as each system says, and the test does not use that case. `File.Sync` is `fsync`, not `fdatasync`:
  the size and times go to the disk too, which is what a program that cut or grew a file wants.
- **Tests.** `run/fs_truncate_sync` (shorter with the position past the new end, a write there, longer, to nothing,
  written again and synced; a size of 2^63; a File that is not open), the same output on linux-x64, linux-arm64 and
  the stand-ins. The wiki's `OpenReadWrite` example cuts its record with `Truncate` and calls `Sync`.
- **Written from** the Linux man pages ftruncate(2) and fsync(2), the kernel's system-call tables (syscall_64.tbl and
  asm-generic/unistd.h) and Microsoft's pages of SetFileInformationByHandle, FILE_END_OF_FILE_INFO and
  FlushFileBuffers. **Possible IP conflicts:** none found.

**Regular expressions (okay.regex).** `regex.Compile(pattern) -> Regex throws PatternError`; `Match` (the whole text),
`MatchCaptures`, `Contains`, `Find`, `FindFrom`, `FindAll`, `Replace`, `ReplaceFirst`; `Captures` (`Count`, `Found`,
`Start`, `End`, `Text`). The wiki's Standard Library Reference has the syntax.

- **Existing code (rules 19c, 19d).** The engine has `engine/src/JavaScript/JsRegExp.cpp` (ECMA-262 regular
  expressions for the JavaScript runtime: a backtracking machine with a step budget, back-references and
  look-arounds) and the Script IDE's find with regex (`editor/ScriptIde.hpp`). Neither can be called from an OkayScript
  program (no C++ in the library), and both have JavaScript's backtracking meaning, which this module does not want:
  okay.regex is the library's one regular expression module, and a later port of the JavaScript runtime's could sit on
  it only for patterns without back-references or look-arounds.
- **Linear time, as the brief asked.** Thompson's construction (CACM 11(6), 1968: a regular expression made into an
  automaton whose states are run all at once, one character at a time), with each thread carrying its group positions:
  the pattern is parsed into a tree, then written out as a small program of steps (a character, any character, a
  class, a two-way split whose first way is preferred, a jump, a group mark, `^`, `$`, `\b`, `\B`, the end). The run
  keeps the live threads in order of preference; following splits and jumps from a thread adds the steps that take a
  character, and a step already reached at this character is not added again (the earlier, preferred thread keeps
  it). That one rule bounds the threads by the program's size, so a run is text length times program size, and it
  also ends empty loops (`(a*)*`): a loop that comes back to its split without taking a character finds the split
  already reached. A thread that reaches the end records its marks and drops every less preferred thread after it, so
  the answer is the one a backtracking matcher would give first (leftmost-first), without its exponential time.
  Unanchored search adds a new thread at each character after the others, until a match is found.
- **Checked against a backtracking reference.** In a scratch program (not kept: it needs the module's internal
  program), a backtracking matcher over the same program that tries every (step, byte) once was compared with the
  threads on 223,435 random patterns (characters, `.`, classes, groups, `|`, anchors, `\b`, all six quantifiers, counts)
  and texts: the same answer, group positions included, every time. A backtracker that never tries a (step, byte)
  twice prunes exactly the paths the thread rule drops, so they must agree; the comparison checks the run, and the
  hand-worked cases of `run/regex_basic` check the parser and the program.
- **Characters.** A run steps one character at a time, not one byte, so `.` and a negated class take a whole UTF-8
  character and a match never ends inside one (`Captures.Text` cuts the text, which must fall on a character
  boundary). A character is its UTF-8 bytes as one number; a byte that does not start a whole character is a character
  of its own. Classes and `\w` are ASCII only: no Unicode tables (rule 19a). `$` is the end of the text only (there is
  no multi-line flag), `.` does not take `\n`.
- **Refused patterns.** A mistake throws `PatternError.Invalid(at, reason)`, the byte (from 0) where it is: a quantifier
  with nothing before it or after another one, an anchor repeated, an open `(` or `[` with no close, a stray `)`, a
  range whose end is below its start, a class with a character outside ASCII, a bad count (`{`, `{2`, `{,2}`, m below n,
  above 1000), back-references, `(?` other than `(?:`, unknown escapes, `\x` without two hex digits or above 7F, a `\`
  at the end. Limits: 16,384 bytes of pattern, counts up to 1,000, groups nested 256 deep, 1,000 groups, and 20,000
  program steps once counts are written out: the size of each repeat is worked out before anything is written, and the
  first repeat that goes over is named (`(a{1000}){1000}` at its outer `{`).
- **FindAll and Replace.** Matches do not overlap; an empty match right where the one before ended is passed over and
  the search goes one character on (`a*` in "baaac": 0..0, 1..4, 5..5; Replace with "-" on "baac" gives "-b-c-").
  Templates: `$0`..`$9`, `${n}`, `$$`; a group that took no part or does not exist gives nothing, any other `$` is
  itself (no error: Replace cannot fail).
- **Speed.** One pass whatever the pattern: `(a*)*b`, `(a|aa)+b` and `(?:a?){30}a{30}b` on 250,000 to 1,000,000 a's took
  19 to 91 ms, 44 to 189 ms and 311 to 1,269 ms with `--release` (each twice the time for twice the text). A plain
  literal is about 29 ns a character: no literal-prefix scan or one-pass fast path yet (not done; a later step).
- **Prelude.** A module of its own, imported only by programs that use it (as okay.checksum, section 120): a one-line
  program's size is unchanged.
- **Tests.** `run/regex_basic` (49 finds, 6 whole matches, 4 FindAll, 5 Replace/ReplaceFirst with hand-worked answers;
  `(a*)*b`, `(a|aa)+$`, `(a+)+b` on 20,000 a's and `(?:a?){30}a{30}` on 30, which take a backtracking matcher exponential time when they fail or nearly fail; 25 refused
  patterns with their byte and reason), the same output on linux-x64, linux-arm64 and the stand-ins.
- **Written from** the general theory of regular languages and finite automata (Thompson 1968; the leftmost-first
  preference of backtracking matchers, as described in general terms in textbooks) in our own words and structure; no
  other project's code was read or followed. **Possible IP conflicts:** none found (Thompson's construction is a
  published algorithm from 1968; no patent applies).

## 122. `const` type parameters, constraints on an interface's own type parameters, `@c_layout` (2026-12-10)

Three items of the roadmap's "Planned and not started" list, in the order the brief gave, each through the parser,
the checker, the lowering (nothing new there: what the checker gives it is ordinary), the formatter (`okayscript fmt`),
the language server's hover and the documentation pages (`DeclText`).

### 122.1 What was there

- **Generics** (sections 2.2, 22, 29, 47; round E6): every generic is copied per list of type arguments
  (`structInst`, `enumInst`, `ifaceInst`, `funcInst` in Check.cpp, keyed by the template and a vector of `const
  Type*`); a copy's declaration is a clone read with `tbind`, a map from a parameter's name to its argument. The
  parser refused `const` in `<..>` (OS2011), and refused any constraint on an interface's own type parameter (OS2011).
- **Constants** while compiling: `SizeConst` (array sizes: literals, `const`s, arithmetic), `Eval` and the typed
  constants of `localConsts` / `P.consts`; an expression the checker marks `isConst` is lowered as a number.
- **Layout** (`Layout`): fields in the order written, each at the next offset its alignment allows, the size a multiple
  of the largest alignment; `@packed` and `@align(n)` (round E3) are the compiler's attributes, resolved by
  `FindAttribute` / `ResolveAttribute`. Section 6.7 said `@c_layout` would come "with the first change that reorders
  fields"; none has, so every struct already had C's layout.

All three items extend that code (rules 19c, 19d): no second instance table, constant evaluator or layout pass.

### 122.2 `const` type parameters

- **Syntax** (the gparam of section 1.4): `const T N` in any `<..>` of a struct, class, enum, interface, function or
  method; `T` is a whole-number type. A type argument is a type, or a number: a whole-number literal, `-` and a number,
  or `+ - * / %` (and brackets after an operator) on literals and constant names, read by the parser's new `TypeArg`
  (`TypeRef::Kind::Value` holds the expression). A single name stays a type reference; the checker reads it as a
  constant where the parameter is `const`. `<` and `>` never belong to the number. The statement scanner that decides
  "declaration or expression" (`StartsDeclaration`) accepts `+ - * / %` inside a generic's `<..>`.
- **The argument as a type.** A number given for a `const` parameter is a `Type` of the new kind `Value` (`cvalue` and
  the parameter's type in `elem`), made once per type and number (`ConstArgOf`), so it sits in the instance keys and in
  `tbind` like any type argument: `Fixed<int, 2 + 2>` and `Fixed<int, 4>` are one instance, named `Fixed<int, 4>`.
- **Inside the generic** `N` is a typed constant: a name lookup that finds a `Value` in `tbind` (after locals) is
  `isConst` with its number and the parameter's type; `SizeConst` reads it (so `T[N]`, `Fixed<T, N * 2>`); assigning
  to it is OS2022; using it as a type is OS2002.
- **Worked out at a call** (`Unify`): an array pattern `T[N]` given an array of 5 makes N 5 (not a SIMD vector or an
  enum-indexed array); `Fixed<T, N>` given `Fixed<int, 4>` makes N 4; a number from another generic's parameter of a
  different type is re-made with this parameter's type and checked to fit. A sum (`Fixed<T, N * 2>`) is not solved
  backwards.
- **Checked** where the generic is declared (a whole-number type, OS2056) and at each use (a type for a number or a
  number for a type, a name that is not a constant: OS2056; a variable inside a sum: OS2020; out of range: OS2003).
- **Copies only.** A generic with a `const` parameter is never checked once against its constraints alone (its array
  sizes need the number): each copy is checked, as for a generic without constraints.
- **A struct that names a bigger copy of itself** (`function Doubled(this) -> Fixed<T, N * 2>`): each copy's methods are
  declared, with their signatures, when the copy is made, so this makes copies without end (the same is true of
  `-> W<W<T>>` with types). `InstStruct` now counts how many copies of one template are being made inside each other
  and stops at 16 with OS2240, which says to make the method a generic function (whose copies are made only when
  called). Before, a type-only case would have recursed until the stack ran out; the `const` case hit the 1 GiB array
  limit with a misleading message.
- Not added: `const` parameters of other types (bool, char, text), defaults, `when N == 4` (a `when` compares types),
  a const parameter written in brackets as the first thing of an argument (`Fixed<int, (N)>`, read as a tuple type).

### 122.3 A constraint on an interface's own type parameter

`interface Ranked<T: Ordered>`: the parser keeps the constraints, and `InstIface` checks each instance's arguments
against them with the existing `NeedConstraints` (OS2062 at the constraint, with where the instance was named). A
default body is checked in each struct's copy, so it may use what the constraint gives (compare T values). A generic
that names `Ranked<T>` needs the constraint on its own T: when its constraints are checked once, `T` is a type
parameter whose interfaces are its bounds; `ParamTypes` now gives every parameter its constraints without type
arguments first, so `<R: Ranked<T>, T: Ordered>` works in either order.

### 122.4 `@c_layout`

A checked marker, as the brief asked: it changes no layout (every struct already has C's), it checks the struct.

- The compiler's own attribute (`kAttrCLayout`; a module cannot declare one of that name), before a struct only, no
  arguments (OS2130 otherwise; before a class it says a struct).
- Each field must have a C type of the same layout: the number types, `bool`, `char` (32 bits), plain enums (their
  number type), `ptr<T>`, C function pointers, arrays of those (not SIMD vectors) and other `@c_layout` structs.
  Everything else is OS2130 at the field, naming what to use instead: `string`, `string_view`, slices, library types
  (`List`, ...), classes and `weak`, function values, interface values, enums with data and `T?`, SIMD vectors, a struct
  without `@c_layout`.
- Refused with it: `@packed` (C has none), no fields (C has no empty struct), a destructor (C copies the bytes and
  never calls one). `@align(n)` may go with it (C's `_Alignas` on the first field gives the same layout).
- `export "C"` and `extern "C"` do not require it yet (requiring it would refuse every existing program that passes a
  struct to C); that rule still waits for a change that reorders fields.
- The C interop test's structs (`tests/interop/abi.okay`, every System V class) carry it now, and the C++ side reads
  them field by field on every target, so the marked layout is checked against a C compiler's.

### 122.5 Tests and results

Each test was written first and failed with the compiler before the change (the parser's OS1002 at `const`, OS2011
for the interface constraint, OS2130 "unknown attribute" for `@c_layout`).

- `run/const_generic` (a struct over its length with methods reading N, the same instance written two ways, a module
  constant and arithmetic as arguments, N worked out from `long[N]` and from `Fixed<T, N>`, a written and a negative
  number, a `const` parameter given on to another generic, a generic enum), `run/iface_param_constraint` (a default
  body comparing T, a struct, a generic struct passing its own constrained T on, a constraint naming the interface, an
  interface value), `run/c_layout` (sizes of five structs worked out by hand with C's rules: padding, a plain enum,
  pointers, a nested `@c_layout` struct, `char`, a C function pointer, `@align(16)`).
- 29 refusal tests: 13 `const_generic_*`, 2 `iface_param_constraint_*`, 14 `c_layout_*`; `bad/attr_unknown.err`
  names the compiler's four attributes now.
- The `okayscript fmt` case `const_generics`; the language server's hover of a `const` generic's local and declaration
  (`tests/lsp`, 137 checks).
- Results (2026-12-10): run / panic / bad / warn programs 375 / 82 / 805 / 9 on linux-x64, 373 / 78 / 805 / 9 in the
  ARM64 simulator, 376 / 78 / 805 / 9 on the windows-x64 stand-ins, all passed; `run_fmt.sh` (430 files); the interop
  programs (108 linux-x64, 105 through the stand-ins); commands, `test`/`doc`, run-and-script, shipped examples,
  compile time, selfhost; the language server's 137 checks; the wiki's 474 examples; the benchmark check (no count
  above its baseline: every one +0.00% or lower).

### 122.6 Written from, and IP

Written from our own design notes (sections 1.4, 2.2, 6.7) and general compiler ideas (type arguments that are values
in a copying generic; type argument inference by matching), and, for `@c_layout`, the general C struct layout rule as
the System V AMD64 ABI and Microsoft's x64 conventions describe it. No other compiler's code was read or followed.
**Possible IP conflicts:** none found.

## 123. `const` type parameters, part 2 (bool and char, defaults, `when`, a bracket first), hover on a copy; `--freestanding` builds (2026-12-10)

Two items, in the order the brief gave: what section 122.2 listed as not done for `const` type parameters, and the
`--freestanding` builds of section 6.5 (the roadmap's "Planned and not started").

### 123.1 What was there

- `const` type parameters (122.2): a whole-number parameter, a number argument as a `Type` of kind `Value`
  (`ConstArgOf`, one per type and number), `N` as a typed constant inside each copy, `SizeConst` for the numbers. The
  parser's `TypeArg` read a number, `-` and a number, or arithmetic after a name; `(N)` started a function or tuple
  type. A generic's arity was checked as "exactly as many arguments as parameters" in five places.
- `when T == float` (round E2): `ChoiceHolds` decides each condition per copy; the parser's `TypeScope` knew only the
  type parameters (a `const` one was left out, so `when N == 4` was read as a build constant: OS2099).
- Hover (`Lsp.cpp`): a generic's name written with type arguments hit the template, which shows its declaration.
- Runtime (6.5): every program links okay.core's panic routine (standard error, `exit_group`), the allocator (mmap)
  and `_start` (OkayCodegen's start code: `main(argc, argv)`, then `exit_group`). `--emit obj` (section 21) has no
  main of its own and no trace table; `PruneExecutable` (note 115) keeps what `main` reaches.

All of it is extended in place (rules 19c, 19d): no second instance table, start code, prune pass or prelude.

### 123.2 `bool` and `char` parameters

- `const bool B`, `const char C`: `ConstParamType` takes them besides the whole-number types. An argument is `true`,
  `false`, a character literal, a constant of that type (`DEBUG`, `lib.SEP`), a `const` parameter of the generic
  around it, and for bool `!`, `&&`, `||` (`ConstScalar`); a number for one is OS2056 ("give true, false or a bool
  constant, not the number 1"). The parser's `TypeArg` reads `true`, `false` and a character as a value argument;
  `StartsDeclaration` lets them through inside `<..>`.
- The `Value` type's name is the value as written (`Checked<true>`, `Mark<'x'>`; a quote, a backslash or a character
  outside printable ASCII as `'\u{..}'`), so instance names stay plain symbols.
- Inside the copy, `B` reads as a `bool` constant and `C` as a `char` constant (the existing Name path gives the
  parameter's type). A bool or char parameter as an array size is OS2020.
- A number worked out at a call from another generic's parameter of another kind (a bool for an int) is OS2056.
- **Text is not added.** A `Value` holds one 128-bit number, and instance keys compare arguments by address; text
  would need a string store in the key, string constants inside each copy, and a symbol name for any text. Passing text
  as an ordinary argument does the same job without a copy per value. The message for `const string_view` says so.

### 123.3 Default values

- `const int N = 4` (only a `const` parameter: on a type parameter it is OS2056). Every parameter after one with a
  default needs one (OS2056 at the parser), so a use leaves out the last arguments only.
- `ArityFits` / `ArityText` replace the five "exactly N" checks ("takes 2 to 3 type arguments"). `TypeArgList` fills
  the missing ones with `DefaultTypeArg`: the default is read as a `Value` argument in the generic's own module and
  file (`EnterModule`, `InFile`), with the parameters before it bound to the arguments given, so `const int H = W`
  works. A call whose arguments do not tell a parameter that has a default takes the default (`TypeArgsOf`).
- The instance key holds every argument, so `Grid<int, 3>` and `Grid<int, 3, 3>` are one copy.

### 123.4 `when` on a `const` parameter

- The parser's `TypeScope` keeps the `const` parameter names too (`constScope_`); `WhenTestsType` sees them, and
  `ConstChoice` reads `N op value` (`== != < > <= >=`, the left side may be arithmetic: `N % 2 == 1`) or a bool
  parameter alone (`when Strict`, kept as `Strict == true`); `&&`, `||`, `!`, brackets and build constants mix in as
  before.
- `ConstChoiceHolds` decides it per copy: whole numbers through `SizeConst`, bools and chars through `ConstScalar`;
  a bool compares only with `==` and `!=` (OS2012), and an int parameter alone or against `true` is OS2012.

### 123.5 A `const` argument that starts with a bracket

`TypeArg` at `(` looks ahead (`BracketIsType`): a comma at the brackets' own level, nothing inside, or `=>` after them
is a tuple or function type as before; anything else is a number (`Fixed<int, (N)>`, `Mark<'x', (WIDTH + 1) * 2>`).

### 123.6 Hover on a copy

`Finder::TypeAt` takes the type the checker gave the declaration (a variable, a parameter, a result): when a generic's
name written with type arguments hits the template and that type is a copy of it, the hover is the copy as laid out
(`CopyText`): `struct Ring<long, 4> {   // a copy of Ring<T, const unsigned long N>`, each field with its type, offset
and size, then the struct's size (or the object's, for a class). Hover on the declaration itself is unchanged.

### 123.7 `--freestanding`

`okayscript build|check <file> --freestanding [--entry NAME] [--target linux-x64|linux-arm64] [--emit obj]`.

- **No operating system layer.** The program is checked as an object (no `main`; `Program::freestanding`) with the
  new build constant `freestanding` (`when freestanding { }`), and `object` off (okay.mem's C-library path is not
  taken). Lowered as an object (no trace table, no main block). `PruneFreestanding` keeps only what the entry, the
  global initializers and finalizers and the `export "C"` functions reach, and the data they name.
- **Refused uses of the OS** (`FreestandingOsUses`, OS2241): on the pruned IR, before optimizing, a function uses the
  OS when it calls the `syscall` intrinsic, starts a thread or returns from a signal handler (the selectors' only
  intrinsics that enter the kernel), or, in the standard library, a C function nothing defines; callers inherit it.
  Each call in the program's own code (not okay.*) that reaches one is reported at its line and column, naming the
  path and the system call: "this reaches `okay.core.PrintI64`, then `okay.core.WriteAll`, which makes the `write`
  system call". So `print`, files, `List`/`string` growth (the heap), threads and clocks are refused with their
  places, every one of them in one run; numbers, structs, arrays, generics, enums, `match`, lambdas that capture
  nothing and module variables work.
- **The entry point.** An executable needs `--entry NAME`, a function of the file built with no parameters, no result
  and no error (OS2242 otherwise; top-level statements are OS2113). OkayCodegen's start code gains
  `ExecutableOptions::entry`: x86-64 `xor ebp, ebp; and rsp, -16`, the initializers, `call NAME`, the finalizers,
  `jmp .`; AArch64 `mov x29, xzr`, the same calls, `b .`. No system call, and since nothing can end the process, a
  return from the entry loops for ever. An object (`--emit obj`) may name no entry; the code it is linked with calls
  its `export "C"` functions. `extern "C"` is refused in an executable (OS2040; nothing links it) and allowed in an
  object.
- **The panic handler.** okay.core under `when freestanding` has `struct PanicInfo { message, file, line, column }`,
  `SetPanicHandler((PanicInfo) => void)` and its own `PanicSite`, which calls the handler and then loops for ever (no
  handler set: the loop at once). A program brings its handler by setting it, usually first thing in its entry.
- **Targets.** linux-x64 and linux-arm64 (ELF executables and objects). windows-x64 is refused at the command line: a PE
  image needs the Windows loader and kernel32, which are the OS layer. `--shared-runtime`, `--emit runtime` and
  `--panic-hook` are refused with it; `--entry` without it is a usage error.
- `arm64_run` gains `OKAY_ARM64_MAX_STEPS`, `OKAY_ARM64_NO_SYSCALLS` (count system calls instead of doing them) and
  `OKAY_ARM64_READ=sym,..` (print symbols' values at the end), so a program that never ends can be checked.

### 123.8 Not done

- Text `const` parameters (123.2). A freestanding heap: the program has no allocator unless the OS gives memory; a
  hook for the program's own allocator is the next step. Threads, atomics' waiting (futex) and time need the OS.
- A freestanding windows-x64 or bare-metal image format (a flat binary, a linker script's addresses): the output is an
  ELF a loader or a boot step places; its load address is OkayCodegen's usual one.
- The entry point gets no stack set up by us: the loader or boot code that jumps to it must give one (as `_start`
  gets one from Linux).

### 123.9 Tests and results

The tests were written before the code, but the build lock was held by another job then, so they were not run against
the old compiler first; what they test did not exist before (the parser refused `const bool`, `= 4` in `<..>` and
`--freestanding`).

- `run/const_generic_more` (a bool parameter and `when Strict`, the same copy through a bool constant, a char parameter
  with two defaults, a default reading the parameter before it, `Grid<int, 3>` and `Grid<int, 3, 3>` as one type, an
  argument starting with a bracket, `when` with `==`, `<`, `%`, `>=`, `!=` and `!B`, N worked out from `int[N]`).
- 11 refusal tests `const_generic_*` (bool or char given a number, text, a default on a type parameter, a default
  before a parameter without one, a default of the wrong kind, too few arguments, `when N` alone, `when N == int`, a
  bool as an array size); `const_generic_float.err` names bool and char now.
- 8 refusal tests `freestanding_*` (print through the program's own function, `List.Push` reaching mmap, `spawn` and
  `Join` with the whole report in `.errs`, no entry, a missing entry, an entry with parameters, `extern "C"` in an
  executable, top-level statements); `when_unknown_constant.err` names `freestanding`.
- `tests/freestanding/run_freestanding.sh` (10 checks, in `build.sh --test`): the executable and the object for
  linux-x64 and linux-arm64 searched for system call instructions (x86-64 with the build's own `--asm` listing to tell
  where instructions are), the entry's start code, no interpreter or dynamic section, no outside symbol but the host's;
  an ordinary object fails the same check on both targets; the linux-arm64 executable run in the simulator for 2
  million steps with system calls counted (0) and its results read from simulated device memory (3438, then the panic
  handler's count, line 60, column 17 and message length 19); the linux-x64 object linked into `host.cpp` and run
  (3438, 1038, 6, then the handler's "index out of bounds at 23:17").
- `fmt` case `const_generics_more`; the language server: hover on the declaration of a const generic, on a copy
  (`Ring<long, 4>`: field, offset, size) and on a copy with a default bool and padding (`Pair<int, 3, true>`).
- Results (2026-12-10): run / panic / bad / warn programs 376 / 82 / 823 / 9 on linux-x64, 374 / 78 / 823 / 9 in the
  ARM64 simulator, 377 / 78 / 823 / 9 on the windows-x64 stand-ins, all passed; interop 108 (linux-x64) and 105 (the
  stand-ins) passed (the linux-arm64 okay-cc interop was not run: no okay-cc build here); commands 52, `test`/`doc` 12,
  run and script agree 312, selfhost, `run_fmt.sh` (431 files), the language server's 139 checks, the wiki's 477
  examples, freestanding 10 checks. The benchmark check: no count above 2%; json_bench +0.63%, json_typed_bench +0.83%,
  derive_bench +0.16% and list_bench +0.04%, the same with this branch's compiler sources put back to before this
  change (so they come from the merge of main before it, not from this work); crc_bench -4.09%, text_bench -3.45%.

### 123.10 Written from, and IP

Written from our own design notes (sections 1.4, 2.2, 6.5, 21, 48, 66, 115, 122), general compiler ideas (value
arguments of a copying generic, default arguments, compile-time choice, call-graph reachability), the ELF gABI, the
System V AMD64 and AAPCS64 stack rules for an entry point, the Intel SDM's encodings of `syscall`, `sysenter` and
`int 0x80`, and the Arm ARM's exception-generating instructions (`svc`, `hvc`, `smc`) for the test's check. No other
compiler's code was read or followed. **Possible IP conflicts:** none found.

## 124. HTTP/1.1 in the standard library (okay.http) (2026-12-10)

The brief asked for the next standard-library step after design notes 122 and 123, preferring a plain HTTP/1.1 client
and server on the existing networking. `okay.http` is that: a client (`Get`, `Post`, `Send`), a server (`Serve`,
`ServeConnection`), and `Connection` for both sides by hand; `time.DateTime.HttpDate` writes the date it needs. The
wiki's Standard Library Reference has the whole API.

### 124.1 Existing code (rules 19c, 19d)

- **okay.net** (#1584): TCP streams and listeners, timeouts, `ConnectHost` (lookup, then each address in turn). The
  module is built only on it: no new socket code, no new system calls.
- **okay.time** (section 120): the calendar. IMF-fixdate is one more way of writing a `DateTime`, so it went there as
  `HttpDate`, beside `Iso`, rather than into okay.http.
- **engine.platform.http** (`okayscript/engine/platform/http.okay`, design note 109): the comparative port of the
  engine's C++ HTTP client (`okay::ownhttp`). It is not a library module: the library cannot import engine modules,
  it keeps the C++'s integer error codes, reads from a list of chunks so it sees the C++'s bytes cut in the same
  places, and exists to be compared with the C++ until the engine moves over. Its job and okay.http's differ (a client
  that must match a C++ one bit for bit, against a client and server for programs with typed errors), so neither was
  folded into the other now; when porting starts again (rule 19i), the engine's HTTP should be put on okay.http's
  message reader and keep only what the engine adds (the cookie jar, gzip through Inflate, Range, the redirect loop).
  Until then the two share no code, and that overlap is named here so it is not forgotten.
- No other HTTP code exists in `okayscript/` (`python3 scripts/find_existing.py http socket net okayscript`, and a
  search of `okayscript/okay/`).

### 124.2 What it does

- **Reading** (RFC 9112 2 to 7): one `Connection` keeps the bytes read and not used yet, so pipelined requests and a
  response that came with the next one are kept. Lines end with CRLF or a bare LF (2.2); a CR elsewhere is refused.
  Start lines are parsed strictly: one space between the parts (3), `HTTP/` in capitals and one digit each side of the
  dot (2.3); a major number other than 1 is `BadVersion` (505), a later 1.x is read as 1.1. Field lines (5): the name
  is a token with the colon right after it (white space before the colon is refused, 5.1), the value has its OWS
  trimmed and may not hold a control character but the tab (RFC 9110 5.5). Line folding (5.2) is refused in a
  request and joined with one space in a response; a line starting with white space right after the start line is
  refused in both (2.2 allows that).
- **Body length** (6.3), in the RFC's order: no body for a response to HEAD or with 1xx, 204, 304; Transfer-Encoding
  (only `chunked`, once; any other coding is `Unsupported`, 501, as 6.1 says a server answers an unknown coding; a
  coding on HTTP/1.0 is refused, 6.1); then Content-Length (one or more lines and list members, all the same value,
  digits only, at most 18 of them); then a request has no body and a response runs to the end of the connection (which
  marks it `Connection: close`). A request with both Transfer-Encoding and Content-Length is refused (6.3 point 3
  allows that, and it is the shape request smuggling uses); a response with both keeps the coding, drops the length
  and is not kept.
- **Chunked** (7.1): the size in hex (at most 15 digits, checked against `maxBody` before any byte is taken),
  extensions after `;` skipped, the data, CRLF; after the 0 chunk the trailer fields are read with the head's limits
  and dropped (7.1.2 lets a recipient drop them).
- **Requests**: empty lines before the request line skipped (2.2); an HTTP/1.1 request needs exactly one Host (3.2),
  and more than one is refused in any version. "Expect: 100-continue" with a body gets `100 Continue` before the body
  is read (RFC 9110 10.1.1).
- **Responses**: 1xx are read and passed over by the client (RFC 9110 15.2), except 101 (the connection is then the
  new protocol's). The status must be three digits from 100 to 599 and the reason phrase may be empty or missing.
- **Writing**: `WriteRequest` sets Content-Length from the body when it is not empty or the method is POST, PUT or
  PATCH (RFC 9110 8.6), takes out a Transfer-Encoding of its own (bodies go whole) and checks method, target and
  fields; `WriteResponse` adds Date when there is none (6.6.1), sets Content-Length from the body except for 1xx and 204
  (and leaves a 304's as it is), keeps it for HEAD without the body (9.3.2), and refuses a field value with a control
  character, so a CR LF cannot be slipped into a header by a program that copies text into one.
- **Persistence** (9.3): HTTP/1.1 keeps the connection unless "close" is in Connection; HTTP/1.0 only with
  "keep-alive". `ServeConnection` answers requests until one side says close, the client ends, a read times out, or a
  request cannot be read; then it sends `StatusFor`'s status (400, 431, 413, 505, 501, 408 for a timeout) with
  "Connection: close", and closes.
- **URLs** (RFC 9110 4.2.1, RFC 3986 3): `http://host[:port][/path][?query][#fragment]`; an `[IPv6]` host; an empty
  port is 80; user information is refused (RFC 9110 4.2.4); bytes outside 33 to 126 are refused (they must be
  percent-encoded). The authority as written is the Host field's value.
- **Errors**: `HttpError` wraps `net.NetError` (`Net(e)`) and adds `BadUrl`, `BadMessage` (with the reason),
  `HeadTooLarge`, `BodyTooLarge`, `BadVersion`, `Unsupported`.
- **Limits**: 8,192 bytes a line, 65,536 a head, 100 fields, `maxBody` bytes a body (16 MiB to start); the read
  buffer is compacted when more than 64 KiB of it is used.

### 124.3 Not done

TLS and so https (rule 18: no cryptography of our own, and no TLS library is linked; `https://` is `Unsupported`),
HTTP/2 and HTTP/3, gzip or deflate bodies (Inflate is an engine module, not a library one), following redirects,
cookies, proxies and CONNECT, sending a body in chunks, a client that keeps connections by itself, a server that
serves several connections at once in one thread (use `ServeConnection` on threads), async versions of the calls,
and a request target longer than a line given 414 rather than 431.

### 124.4 Tests

- `run/http_messages` (all three targets: linux-x64, the ARM64 simulator, the windows-x64 stand-ins; and the real .exe
  checked by check_pe and check_pdb): 13 URLs, fields, reason phrases, two dates (RFC 9110's own example and a leap
  day), 30 request streams over loopback in one thread (6 read, 24 refused, each with its status), 12 responses (8 read, 4
  refused), the exact bytes `WriteRequest` and `WriteResponse` send for six messages, two refused writes, https, and a
  refused connection. Every expected line was worked out by hand from the RFC text before the output was compared.
- `run/http_server` (linux-x64 and the windows-x64 stand-ins, as `run/net_threads`: the simulator runs threads in
  turns, so a thread blocked in Accept would stop the others): `Serve` on a thread with `Get`, `Post`, a 404, one
  connection kept for three requests (the third answer closes it), HEAD, and a request with no Host (400).
- The wiki's okay.http example (a request and its answer through `Connection` in one thread).

### 124.5 Written from, and IP

Written from RFC 9112 (HTTP/1.1), RFC 9110 (HTTP semantics, sections 4.2, 5, 6, 7.2, 8.6, 9.3.2, 10.1.1, 15), RFC 6585
section 5 and RFC 3986 section 3, in our own words and structure; the reason phrases are the RFCs' own names for the
status codes. No other project's code was read or followed. **Possible IP conflicts:** none found (the protocol texts
are open IETF standards; no patent applies).

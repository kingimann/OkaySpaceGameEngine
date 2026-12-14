# OkayScript bytecode files and the instruction set

> **What this is:** the guide to OkayScript's bytecode: the instruction set (the "OkayScript IR" that the JIT and AOT
> rounds will read), the `.okbc` file format, the verifier that checks a file before it runs, and the run limits.
> Rounds VM1 and VM2 of [infrastructure_plan.md](../engine/infrastructure_plan.md) section 1.
>
> **Status:** on branch `claude2/infra-vm` (2026-11-29), not merged or released. The okayscript tests, the CLI cases
> (from source and from bytecode) and the fuzz test pass on Linux; the Windows release steps are unverified. Precompiled
> scripts in exported games are round VM4 and are **not** built (the owner's default: off).
>
> **Last checked:** 2026-11-29.

Written for this project from general compiler and VM knowledge (stack machines, abstract interpretation for
verification, tagged-section file formats). No code, instruction set or file layout was taken from another VM (rule
19a). The CRC-32 is the standard IEEE 802.3 polynomial, written from its definition.

## What changed in VM1 and VM2

- **Self-contained bytecode.** Before, many instructions held a pointer into the syntax tree (`Instr::p`), so bytecode
  lived only in memory next to the parsed source. Now every operand is a number: small integers (`a`, `b`, `c`, `d`), a
  float (`f`), a token (`tok`) and `k`, an index into one of the chunk's own pools: `strings` (names and text),
  `ints` (64-bit whole numbers), `lists` (map keys, argument names) and `lambdas` (`LambdaProto`: parameters, compiled
  defaults and body). A lambda is compiled together with the code that makes it.
- **One compiler, one instruction set, one meaning.** A script run from source and the same script run from a file
  run the same chunks through the same machine. `test_okayscript_lang_vm` runs all 109 recorded programs three ways
  (source, `.okbc`, `.okbc` saved again from the loaded program) and every CLI case also runs from bytecode.
- **A file format** (`okayscript/include/okayscript/BytecodeFile.hpp`): `WriteBytecode`, `ReadBytecode`,
  `LoadProgram` (source or bytecode, told apart by the first bytes). `Interpreter::Run`, `import` and the engine's
  `OkayScriptVM::Load` all accept either.
- **A verifier** (`Verify.hpp`): every chunk read from a file is checked before anything runs.
- **Limits** (`Runtime.hpp`): an instruction budget and a memory cap next to the existing call depth, loop and step
  limits; each is a `LimitError` (a `RuntimeError` with the old messages, a `kind` and a line). Errors also carry the
  script's file (`ScriptError::file`).
- **The CLI** (`okayscript`, shipped as `Tools\okayscript.exe`): `--compile`, `--verify`, `--disasm`, runs `.okbc`,
  and `--max-instructions`, `--max-memory`, `--max-depth`.

## Files

| File | What |
|---|---|
| `okayscript/include/okayscript/Bytecode.hpp` | `Op`, `Instr`, `Chunk` (code, pools, slots), `LambdaProto`, `CompileProgram`, `Disassemble`, `OpName` |
| `okayscript/src/Compile.cpp` | the compiler (syntax tree to chunks) and the listing |
| `okayscript/include/okayscript/detail/Vm.ipp` | the machine (`RunChunk`, `RunChunkLoop<Counted>`) |
| `okayscript/include/okayscript/Verify.hpp`, `src/Verify.cpp` | the verifier |
| `okayscript/include/okayscript/BytecodeFile.hpp`, `src/BytecodeFile.cpp` | the `.okbc` writer and the checked reader |
| `okayscript/cli/main.cpp` | the command line, with the memory meter for `--max-memory` |
| `okayscript/tests/test_bytecode.cpp` | format, refusals, verifier cases, limits |
| `okayscript/tests/test_fuzz.cpp` | damaged and random files |
| `examples/okayscript_bytecode/` | the demo the try-it steps use |

## The instruction set

A chunk is one body: a program's top level, a function, method or constructor, a lambda, or one expression (a default
argument, a field's starting value). Its fields: `code`, `maxStack` (operand slots), the pools above, `slotNames` and
`paramSlot` (locals in frame slots), `boxNames` (locals a lambda captures, kept by name in the frame's box), `loops`
and `iterators` (counter and foreach state counts), `generator`, and two run-time cache tables (`caches` for by-name
variables, `calls` for call sites) whose sizes are saved but whose contents are not.

Notation: `S[k]` is `strings[k]`; "pop n, push m" is the stack effect; "→ a" means the instruction may jump to `a`.
The op numbers are the order below (0 = `line`); they are the file encoding, so a new op goes at the end and the
format version goes up.

| # | Op | Operands | Stack | Meaning |
|---|---|---|---|---|
| 0 | `line` | a = line, b = column | | the statement's line and column, for errors and the debugger (`BasicDebugHook::AtLine` runs here while a debugger is active) |
| 1 | `push_num` | f | push 1 | a number |
| 2 | `push_int` | k → ints, a = type | push 1 | a 64-bit whole number (a float on the engine's value); a: its type in the typed number model (`IntKind`: 0 the engine-compatible whole number, 1-8 signed char ... unsigned long, 9 char, 10 a literal with no type yet) |
| 3 | `push_bool` | a | push 1 | true when a ≠ 0 |
| 4 | `push_str` | k → S | push 1 (text) | a text constant |
| 5 | `push_null` | | push 1 | 0 |
| 6 | `push_default` | a = kind | push 1 | a typed variable's starting value |
| 7 | `pop` | | pop 1 | |
| 8 | `load` | k → S name, b = cache | push 1 | a variable by name |
| 9 | `store` | k, b | keep 1 | assign by name, value stays |
| 10 | `store_pop` | k, b | pop 1 | assign by name |
| 11 | `load_slot` | a = slot, k, b | push 1 | a local slot (by name until declared) |
| 12 | `store_slot` | a, k, b | keep 1 | assign a slot (type rule applies) |
| 13 | `store_slot_pop` | a, k, b | pop 1 | |
| 14 | `define` | k | pop 1 | `var` by name in the current scope |
| 15 | `define_slot` | a, k | pop 1 | declare a slot |
| 16 | `define_typed` | a = slot or -1, k, b = kind | pop 1 | typed / const declaration |
| 17 | `static_set_jump` | k, a | → a | skip a `static` initializer that already ran |
| 18 | `define_static` | k, b = kind | pop 1 | `static` declaration |
| 19 | `load_qualified` | k | push 1 | dotted or `this.` name |
| 20 | `assign_qualified` | k | keep 1 | |
| 21 | `get_name` | k | push 1 | name read for `??=` |
| 22 | `assign_name` | k | keep 1 | |
| 23 | `binary` | tok | pop 2, push 1 | arithmetic, comparison, text join |
| 24 | `binary_k` | tok, f | pop 1, push 1 | the same with a number constant on the right |
| 25 | `compare_jump` | tok, a | pop 2, → a | a fused comparison and test (jump when false) |
| 26 | `compare_jump_k` | tok, f, a | pop 1, → a | |
| 27 | `unary` | tok | pop 1, push 1 | `-x`, `!x` |
| 28 | `to_bool` | | pop 1, push 1 | |
| 29 | `jump` | a | → a | |
| 30 | `jump_if_false` | a | pop 1, → a | |
| 31 | `jump_if_true` | a | pop 1, → a | |
| 32 | `jump_if_false_keep` | a | → a keeping it, else pop 1 | `&&` |
| 33 | `jump_if_true_keep` | a | → a keeping it, else pop 1 | `\|\|` |
| 34 | `jump_if_nullish_null` | a | top becomes 0, → a | `?.` |
| 35 | `jump_unless_nullish_keep` | a | → a keeping it, else pop 1 | `??` |
| 36 | `skip_unless_indexable` | a, b = depth, c = keep | → a: pop b, push 1 | an index is only worked out on a list or map |
| 37 | `index` | | pop 2, push 1 | `a[i]` |
| 38 | `index_store` | | pop 3, push 1 | `a[i] = v` |
| 39 | `index_compound` | tok | pop 3, push 1 | `a[i] op= v` |
| 40 | `member` | k, d = line | pop 1, push 1 | `value.name` |
| 41 | `member_set` | k, d | pop 2, push 1 | `target.name = value` |
| 42 | `cast` | k = type word | pop 1, push 1 | `(int)x` |
| 43 | `method_call` | k, a = argc, d | pop a+1, push 1 | `value.Name(args)` |
| 44 | `call` | k, a = argc, b = call cache, d | pop a, push 1 | `name(args)` |
| 45 | `call_named` | k, a, b → lists (names), d | pop a, push 1 | `name(p: v)` |
| 46 | `make_list` | a | pop a, push 1 | |
| 47 | `make_map` | a, k → lists (keys) | pop a, push 1 | |
| 48 | `make_lambda` | k → lambdas | push 1 | |
| 49 | `new` | k = class, a | pop a, push 1 | |
| 50 | `append_lit` | k | top must be text | `$"..."` literal part |
| 51 | `append_text` | | pop 1, new top must be text | `$"..."` value part |
| 52 | `event_var` | k = event, b → S (function name), c = remove, a | → a: push 1 | `Event += Handler` |
| 53 | `subscribe` | k, c = remove | keep 1 | `Event += (x) => ...` |
| 54 | `compound_cur` | k | push 1 | current value for `name op= rhs` |
| 55 | `compound_store` | k | keep 1 | |
| 56 | `switch_case` | a | pop 1; → a: pop 2 | |
| 57 | `throw` | a = line, b = has value | pop b, ends | |
| 58 | `try_begin` | a = handler, b = catch mode 0..3 | handlers +1 | the handler starts at this height (+1 for modes 1, 2) |
| 59 | `rethrow` | | | the error a `finally` kept |
| 60 | `try_end` | | handlers −1 | |
| 61 | `try_pop` | a | handlers −a | a `break` / `continue` leaving try bodies |
| 62 | `yield` | a = line | pop 1 | the host's coroutine wait |
| 63 | `gen_yield` | a = line | pop 1 | a generator's `yield value` |
| 64 | `unpack` | a = index, k = key or -1 | push 1 | destructuring |
| 65 | `import` | k = path, a = line | push 1 | |
| 66 | `return` | | pop 1, ends | |
| 67 | `return_none` | | ends | |
| 68 | `end_flow` | a = flow (0..3) | ends | a stray `break` / `continue` |
| 69 | `foreach_start` | a = iterator, c = slot or -1, k = variable | pop 1 | |
| 70 | `foreach_next` | a, b = exit, c, k, d = pairs | → b | |
| 71 | `loop_init` | a = counter | | |
| 72 | `loop_count` | a, k = loop name | | one loop turn (limits) |
| 73 | `end` | | ends | the end of the body |
| 74 | `await` | a = line | keep 1 | the task on top replaced by its result (design note 73) |
| 75 | `emit` | a = arguments, b = line | pop a + 1, push 1 | call the event's handlers in order |
| 76 | `push_real` | k → ints (the double's 64 bits), a = type | push 1 | a float of the typed number model (`RealKind`: 0 double, 1 float, 2 a literal with no type yet; a float on the engine's value), 2026-12-08 |
| 77 | `range_start` | a = 1 for `repeat` | pop 2, push 2 | the end (under) and the start (top) of `for i in a..b` or `repeat n`: both must be whole numbers; in the typed number model they get one type (two literals: `int` when both fit, else `long`; a literal takes the other end's type; two different types are an error, as natively), 2026-12-10 (design note 125) |
| 78 | `copy_value` | - | pop 1, push 1 | the top value, when it is an object of a `struct`, becomes a copy of it (its struct fields copied too); anything else is left as it is. Compiled only with the typed number model, after a value read from a place (a name, a field, an item, a method's result) that an assignment, a declaration, an argument, a `return` or a list or map item keeps, 2026-12-10 (design note 129) |
| 79 | `place_guard` | a = mode (1 start, 2 step, 4 end, 8 end of a method call), b = 0 a parameter, 1 a `foreach` name, 2 a read `this`; k = the dotted name, c = the method; d = line | start: nothing; others: look at the top value | a place written through a name the body can only read (design note 134, typed number model only): a start walks the dotted name, on while every value walked is a struct object; a step turns it off at a class object; an end with it on, on a struct, list or map (a method call: a `ref this` method of the struct) is the error OS2006 |

## The `.okbc` file

All numbers little-endian. A fixed 32-byte header, then tagged sections (4-letter tag, 32-bit length, data).

| Bytes | Field |
|---|---|
| 0-7 | magic `89 4F 4B 42 43 0D 0A 1A` (`\x89OKBC\r\n\x1A`: not text, and a text-mode copy damages it visibly) |
| 8-9, 10-11 | format version major, minor (now 1.8; 1.8, 2026-12-10: a function's flags byte may have 2, a `Get` method's `-> ref T` result (design note 197); 1.7, 2026-12-10: type parameters of functions (name, constraint, line, column; a byte per parameter and one for the result), of structs and of their fields, and a class's interfaces (design notes 153, 156); 1.6, 2026-12-10: a `List<T?>`'s or `Map<K, V?>`'s item byte may have 0x10, its items a `T?` (design note 192); 1.5, 2026-12-10: a `T?` parameter's or field's item byte, 0x80 plus the kind of T (design note 138); 1.4, 2026-12-10: `place_guard`; 1.3, 2026-12-10: `copy_value` and a class's struct byte; 1.2, 2026-12-10: `range_start`; 1.1, 2026-12-08: value kind 2, `push_real`, `push_int`'s type, the exact number kinds 5-15 of declarations, parameters, results and fields): another major is refused; a newer minor loads if it has no section this reader must know |
| 12-13 | language version (now 3; 2026-11-30: `line` carries the column, the tokens `~ << >> is` in `binary` / `unary`; 2026-12-05: a member's visibility byte is 0 private, 1 public or 2 internal, and `new` names its arguments with a name list in `c`): another is refused ("compile the script again from its source") |
| 14 | value kind: 0 = the same on any value type, 1 = has 64-bit whole numbers (`123L`; the engine runs them as floats, as it runs the source), 2 = compiled for the typed number model (`okayscript --compile`; Limits::nativeNumbers) |
| 15 | reserved, 0 |
| 16-19 | flags: none defined; any set flag is refused |
| 20-23 | section count |
| 24-27 | bytes after the header (must match the file) |
| 28-31 | CRC-32 of the whole file with these 4 bytes as zero |

Sections (each must appear once; a tag starting with a lower-case letter is optional and skipped when unknown):

| Tag | Holds |
|---|---|
| `META` | the source name (for messages), the top-level chunk, "had top-level statements" |
| `STRS` | the file's string table; everything else names strings by index |
| `CHNK` | the chunks: sizes, cache counts, generator flag, slot and box names, parameter slots, pools, instructions (22 bytes each: op, tok, a, b, c, d, k, f) |
| `LAMB` | lambdas: id, parameters, default chunks, body chunk |
| `FUNC` | functions: name, parameters, parameter kinds, default chunks, return kind, line, body chunk; (1.3) item types; (1.4) a flags byte, 1 `ref this`, (1.8) 2 a `Get` method's `ref` result; (1.5) `ref` parameters; (1.7) type parameters and each parameter's and the result's (0xFF none, 0x40 its items), each parameter's interface |
| `CLAS` | classes: name, base, (format 1.3) one byte, 1 when written `struct`, fields (kind, public, starting-value chunk), methods, constructors (by argument count), static methods, static fields; (1.7) each field's type parameter (0xFF none), the type parameters, the interfaces, 1 for an `interface` |
| `LOCL` | the names that can be locals (the lookup shortcut) |

Rules the reader enforces besides the verifier: every count fits in the bytes left; every index is in its table; each
chunk is used exactly once and in one role; a lambda's chunks are numbered after the chunk that makes it (so no chunk
can reach itself); names are not repeated. Lambda ids are taken fresh from the process's counter in the saved order
(with the same gaps), so a program run from a file in a new process numbers its lambdas as the source run does.
`static` variables are shared by runs of the same file bytes, as they are by runs of the same source text.

The same program always gives the same bytes, except for lambda ids (they count per process).

## The verifier

`VerifyChunk(chunk, role, params)` follows every path through the code (a worklist; each instruction keeps the one
abstract state all paths into it must share: stack height, open try handlers, and which stack positions are known to
hold text). It refuses, with the instruction number and a plain reason:

- an unknown op or token; a pool, slot, cache, call-site, loop-counter or iterator index out of range;
- a jump or handler target outside the code, or a path that runs off the end;
- a stack height below what an instruction pops, above `maxStack`, or different on two paths into one instruction;
- a try depth that differs between paths, or a `try_end` / `try_pop` with too few handlers open;
- `append_lit` / `append_text` on a value not known to be text (the only place the machine assumes a type);
- shape: top-level and expression chunks have no slots; a function's parameter slots match its parameters, and a
  parameter without a slot is in the closure box.

Every chunk the compiler makes passes it (all recorded programs load through it in `test_vm`).

## Limits (VM2)

| Limit | Where | Error |
|---|---|---|
| call depth | `Limits::maxCallDepth` (200) | `f() calls itself too deeply (endless recursion?)` |
| one loop's turns | `Limits::maxLoopIterations` | `while loop exceeded iteration limit` |
| steps (loop turns and calls) | `StepBudget()`, per thread | `the script used up its step budget...` |
| instructions | `Limits::maxInstructions`, per `Run` / `Call` (`LimitScope`) | `the script ran out of its instruction budget...` |
| memory | `Limits::maxMemoryBytes` + `memoryMeter`, per run, from the meter's value at the start | `the script used more than N bytes of memory...` |

All are `LimitError` (`kind`: CallDepth, LoopIterations, Steps, Instructions, Memory), with the line. A `catch` cannot
keep a stopped script going: the budget stays used up, so the handler's first instruction stops it again.

How they cost nothing when off: the machine is compiled twice (`RunChunkLoop<false>` and `<true>`); only a run with an
instruction budget uses the counting one. The memory check is one pointer test at each loop turn and call. The memory
meter is the host's: the CLI counts every allocation of its process (its own `operator new`); the engine sets none yet,
so the cap is off there. A single builtin call (a large `range`) can go over before the next check sees it.

## Speed (the okayscript_bench)

The counts below were taken with valgrind's callgrind. The test no longer runs valgrind (a third-party program,
CLAUDE.md rule 19a): `bench_okayscript --count` reads the CPU's own instruction counter around `Load`
(`okayscript/native/tests/bench/instruction_counter.hpp`, shared with `count_insns`). Its counts are close to
callgrind's but not equal, so the test is skipped until the baseline is re-taken on a machine with a hardware counter
(`counter perf` in `tests/okayscript_bench_baseline.txt`).

Callgrind instruction counts inside `OkayScriptVM::Load` (`tests/bench_okayscript.cpp`, the engine's value, Release,
GCC 13, Linux; 2026-11-29), the branch base before and VM1/VM2 after, same build tree:

| Case | Before | After | Change | Baseline limit (+10%) |
|---|---|---|---|---|
| arith | 57,653,825 | 58,158,038 | +0.9% | 61,770,241 |
| calls | 72,918,780 | 74,424,725 | +2.1% | 75,205,020 |
| deep | 9,317,221 | 9,508,982 | +2.1% | 9,951,890 |
| list | 82,936,092 | 82,944,769 | +0.0% | 88,391,191 |
| text | 816,177,456 | 816,192,191 | +0.0% | 896,567,730 |

The `okayscript_bench` test passes. The cost is per call (the instruction-budget check on entering a chunk, the memory
check per step): about 30 machine instructions per script call. `calls` is close to its limit because the stored
baseline is already 6.7% under what this machine measures for the base; the next speed work should start there.

## How to try it

`docs/try_it/vm1-okayscript-bytecode.md` (in the release: `Tools\okayscript.exe` and `examples\okayscript_bytecode`).

## Not done (later rounds)

- VM3: step debugger hooks and the Script Editor debugger. VM4: exported games carrying `.okbc` (off by default),
  the player loading them with source as the fallback. VM5: cycle collector.
- Native calls are still found by name (with the per-site cache); the plan's "native calls resolved to table indexes at
  load" is not done.
- The engine has no memory meter and no instruction budget setting yet (only the CLI and embedders that set `Limits`).
- An imported module is compiled separately (`--compile` per file); `import "x.okay"` loads whatever file that path
  names, source or bytecode.

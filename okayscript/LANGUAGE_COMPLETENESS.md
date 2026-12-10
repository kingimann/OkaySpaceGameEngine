# OkayScript language completeness

The one tracker of what OkayScript has and lacks as a general-purpose systems language, measured against what C++,
Rust, C# and Go offer, not only what the engine needs. Owner's request, 2026-12-08: inspect the real compiler, parser,
checker, optimizer, code generators, VM, runtime, standard library and tests; list every missing, incomplete,
experimental or inconsistent feature; prioritize making the native compiler and the VM one consistent language; work
through the gaps in dependency order; update this file and the wiki as each feature is really finished.

This page is the detailed record. The wiki's
[Language-Development-Roadmap](../docs/wiki/okayscript/Language-Development-Roadmap.md) keeps the short summary and
links here; the two must not disagree.

## How a status is given

A feature is never marked Complete because a declaration, a source file or a doc page exists.

| Status | Meaning |
|---|---|
| **Complete** | Works, and a positive test and a negative test were seen to pass; on both the native compiler and the VM where both claim it; on the real platform where the feature is platform-specific. |
| **Incomplete** | Part of it works, or only one side (native or VM) has it. |
| **Inconsistent** | Both sides have it but spell it or behave differently. |
| **Experimental** | Works here, but was never run on its real target (real Windows, real ARM64 hardware), or is flagged. |
| **Missing** | Neither side has it. "(Planned)" means a design exists; "(by design)" or "(decision)" means it was left out on purpose. |
| **Unsound** / **Bug** | A safety hole or wrong code that a real program shows. These come first (CLAUDE.md rule 2b). |

Words used in the tables: **N** or "native" = the native compiler (`okayscript build/run`); **V** or "VM" = the script
VM (`okayscript script`; `okayscript::Value`); **SI** = a windows-x64 program run on Linux through the kernel32 stand-ins;
**sim** = our own AArch64 simulator; **real Win/ARM64** = the `okaycodegen-run` CI workflow's real Windows and ARM64
runners; NT = `okayscript/native/tests`; VT = `okayscript/tests/test_*.cpp`; CLI = `tests/okayscript_cli`. Paths
without a folder in the test columns are under `okayscript/native/tests/`. Source paths are under
`okayscript/native/src/` unless they name another folder (`okay/` = `okayscript/okay/`, `src/` = `okayscript/src/`).

## Updating this file

- Every PR that changes the compiler, the VM or the library updates the rows it touches here, in the same PR, with
  the test that proves the new status (the same rule as the wiki, CLAUDE.md rule 5b).
- A row moves to Complete only with the positive and negative tests named in the row and seen to pass.
- New gaps found later get a new ID at the end of their section; IDs are never reused.
- The audit of 2026-12-08 (main at 2877ea1ca) is the starting point: six auditors, each running real programs through
  both sides and the existing test suites. Their probe programs were scratch files and are not in the repository.

## What the audit found, in short

548 rows on 2026-12-08: 165 Complete (most of them native only, which the row says), 114 Incomplete, 137 Inconsistent
(native and VM differ), 23 Experimental, 96 Missing, 4 Unsound, 4 Bug (wrong code or a hang), 3 in progress, and 2
that point to another row. Counting is by the first status word in each row.


- **Safety holes (Unsound), fixed 2026-12-08** (branch `claude/okayscript-safety-holes`): a `string_view` or slice
  argument taken from a class field can be used after the field is freed (M-14); a Mutex `Guard` can outlive its
  Mutex (Q-10, Q-11); the race check misses calls through interfaces and destructors (Q-6); the compiler crashes on
  any interface type passed to another thread (Q-3).
- **Wrong code or hangs in the native compiler**: `7.5 % 2` prints 1 (S-32); `1.2.3.4` is read as 1.2 (S-8); generic
  polymorphic recursion makes the compiler run forever (T-50, C-17). All three fixed 2026-12-08
  (`claude/okayscript-lang-gaps`).
- **The native compiler and the VM are two different languages that share some spelling** (section U): no program
  that makes an object runs on both (`P(3)` vs `new P(3)`); the VM does arithmetic in float32 even for `long`; the VM
  reads unknown names as 0, which hides misparses (`return try F()` returns 0 without calling F); `switch` falls
  through on one side only; there is no test that runs one program through both and compares.
- **Native is strong**: the full native suite passes (335 run, 74 panic, 651 bad on linux-x64); compiled code is at
  0.95x of `g++ -O2` on the geometric mean; ownership, borrowing, threads and C interop are well tested, and core
  programs, threads, files and processes run on real Windows and ARM64.
- **Biggest gaps beyond unification**: calling C libraries from a Linux program (I-4); buffered and stdin I/O,
  file seek, random numbers, sets, deques, dates and regular expressions in the library; several errors per run,
  warnings and suggestions; the missing language-server requests; release compile time (no cap on inlining growth:
  354 s for a 14k-line call chain); self-hosting is the lexer only (about 2% of the compiler).

## Work order (dependency order)

Each step needs the ones above it. Unification of native and VM comes before new surface features, except safety
and wrong-code fixes, which come before everything (rule 2b).

| Step | Work | Rows | State |
|---|---|---|---|
| 1 | Close the safety holes and the compiler crash | M-14, Q-3, Q-6, Q-10, Q-11, M-40, Q-8 | done (branch `claude/okayscript-safety-holes`) |
| 2 | Stop silent wrong answers: native float-literal `%`/`&` and `1.2.3`; the compiler hang on polymorphic recursion (an instantiation limit); VM unknown names as 0, unknown escapes, ignored `ref` | S-32, S-8, T-50, C-17, U-5, S-12, S-80 | S-32, S-8, T-50, C-17 done natively (`claude/okayscript-lang-gaps`); U-5, S-12, S-80 done in the VM (`claude/okayscript-vm-unify-1`) |
| 3 | A cross-side test harness: one folder of programs that `run` and `script` must run with identical output, plus a list of expected refusals; grows with every later step | U-18 | started: `okayscript/native/tests/both/` (166 programs after design note 125) |
| 4 | All number, escape and character reading in the shared lexer | U-2, U-3, S-2, S-6, S-11 | done (reading): `claude/okayscript-vm-unify-2` |
| 5 | The VM number model: typed integers and float64, declared types enforced, the native division, overflow and divide-by-zero rules (what the engine's own `VsValue` does is an owner decision: scenes store floats) | U-1, S-1, S-5, S-17, S-24, S-25, S-28, S-30, S-31, S-33, S-35, L-42, L-43, T-1, T-2, T-10 | done for `okayscript script` (`Limits::nativeNumbers`): `claude/okayscript-vm-unify-2`; the engine VM unchanged (owner decision) |
| 6 | One parser for both sides, with one spelling for each split: `P(..)` construction, no switch fallthrough, one operator spelling, the `try` expression plus `finally`, `import name`; `okayscript migrate` rewrites old scripts | U-8, U-7, U-9, U-11, U-13, U-15 | started 2026-12-10 (design note 125): `P(..)` construction, `for i in a..b` and `repeat` read the same on both sides; the one parser itself not started |
| 7 | One checker for scripts too | U-4, U-10, U-12, U-14 | not started |
| 8 | VM runtime parity: value structs, `T?`, typed errors, `defer`, `match` and data enums, generics, interfaces, panics with exit 70; then rounds E1-E8 | U-6, S-64, S-96, S-99..S-105, T-25..T-30, T-38..T-49 | not started |
| 9 | One library surface: the same names and behaviour on both sides | U-16, L-1..L-60 (Inconsistent rows), L-109 | not started |
| 10 | Library gaps, in this order: stdin and buffered I/O; file seek, flush, copy, temp files, paths; safe UTF-8 functions and ASCII character classes; random numbers; Set, Deque, priority queue, sorted map/set, binary search, stable sort; sync primitives (Condvar, RwLock, Once, WaitGroup, try/timed locks, channel select); checked and saturating arithmetic; dates (OS zone files at run time only); Base64/hex/URL, CRC and compression moved into `okay.*`; HTTP client; regular expressions | L-3, L-20..L-24, L-28, L-29, L-35, L-94, L-54..L-59, L-76, Q-17, T-13, T-14, M-22, L-11, L-12, L-93, L-96, L-97, L-84, L-95 | sorted map/set, priority queue, List fill/resize, number prefixes done (design note 113); stdin and buffered `okay.io`, seek, Once, WaitGroup, Condition, RwLock, try and timed locks done (design note 119); characters, UTF-8 checks, random numbers, Set, Deque, binary search, stable sort, copy, temp files, paths, channel time limits done (design note 118), all on `claude/okayscript-stdlib-3`. Checked and saturating arithmetic done (design note 116.5). File Truncate/Sync and regular expressions done (design note 121, branch `claude/okayscript-regex`). Left: channel select, Semaphore/Barrier, dates, Base64/hex/URL and CRC in `okay.*`, HTTP client |
| 11 | Language gaps both sides lack: `~` (done on lang-gaps), `\x` escapes, `<<= >>= &= \|= ^=`, loop labels, digit separators, octal, raw strings, `repeat`, type aliases, const generics, static assertions, associated types | S-3, S-4, S-39, S-61, S-62, T-51, T-53, T-55, C-7 | partly in progress: `claude/okayscript-lang-gaps` |
| 12 | Systems and interop: calling C from programs (`extern "C"` in executables), `ptr<void>`, pointer difference, bit intrinsics, `volatile`, inline assembly, static and shared library output, C header generation, debug info in objects, signals, memory-mapped files | I-4, Y-2, Y-3, Y-5, Y-8, Y-13, Y-18, Y-19, I-18, I-9, Y-23, Y-24 | not started |
| 13 | Compiler speed and diagnostics: a total cap on inlining growth; a cached standard library; an `-O` level with overflow checks kept; several errors per run; warnings; "did you mean"; the missing language-server requests | O-5, O-25, O-2, D-17, D-18, D-19, D-12, D-9 | done 2026-12-09 except two items: speed (design note 115: inlining budget, unreachable functions left out instead of a cache, `-O`) and diagnostics (several errors per run, warnings, "did you mean", the language-server requests); left: semantic tokens and inlay hints (D-12), a real cache (D-20) |
| 14 | Optimizer: merge or finish the open branches (PGO/LTO, vectorizing, Windows debugging); tail calls; live-range splitting; ARM64 gaps | O-18..O-21, O-19, O-14, O-16, D-25 | not started |
| 15 | Platforms: real-hardware runs for SIMD, net, async and dylib programs; the full native test run in CI; stack-overflow panics on every target; then new targets (windows-arm64, Android, macOS/iOS when the owner un-parks them, WebAssembly) | P-1..P-17, Y-9, Y-29, Y-30, M-28 | not started |
| 16 | Self-hosting: parser, checker, lowering, back end, then the stage0-stage3 bootstrap | H-2..H-6 | not started |

## Sections

- [Core syntax and semantics (S), native vs VM (U)](#core-syntax-and-semantics-s-and-native-compiler-vs-vm-u)
- [Type system and generics (T), compile-time programming (C)](#type-system-and-generics-t-compile-time-programming-c)
- [Memory safety and ownership (M), concurrency and async (Q)](#memory-safety-and-ownership-m-concurrency-and-async-q)
- [Systems programming (Y), native interoperability (I), platforms (P)](#systems-programming-y-native-interoperability-i-platforms-p)
- [Standard library (L)](#standard-library-l)
- [Compiler optimization (O), developer tooling (D), self-hosting (H)](#compiler-optimization-o-developer-tooling-d-self-hosting-h)

## Core syntax and semantics (S), and native compiler vs VM (U)

Audited 2026-12-08 on main 2877ea1ca. N = the native compiler (`okayscript run`, linux-x64). V = the CLI script VM (`okayscript script`; `okayscript::Value`: float32 numbers plus opt-in `Int64`). The engine's VM (`vs::VsValue`, no integers at all) is a third dialect and was not run (unverified; `okayscript/include/okayscript/Value.hpp:7-12`, `detail/Eval.ipp:78`). Each case was run through both N and V and the outputs compared. NT = `okayscript/native/tests`; VT = `okayscript/tests/test_*.cpp`; CLI = `tests/okayscript_cli`.

**Headline:** N and V are two languages that share some surface syntax. No program that makes an object runs on both (N writes `P(3)` and refuses `new`; V needs `new P(3)`). V does maths in float32 even for `long` and `double`, reads any unknown name as 0, lacks `match`, interfaces, generics, `throws`, `try` expressions, `T?`, `as`, `defer`, hex and exponents, and silently misparses several native constructs.

| ID | Feature | Status | Native | VM | Positive tests | Negative tests | Evidence | Known limitations | Source | Depends on |
|---|---|---|---|---|---|---|---|---|---|---|
| S-1 | Decimal integer literals | Complete (2026-12-08: the typed number model of `okayscript script`) | `int` by default | the same: a literal takes the type beside it, an untyped variable makes it an `int` (it must fit); exact to 64 bits | NT `run/ints_*`; `both/agree/int_big_exact`, `long_big`, `literal_fold_long`, `int_literal`; VT test_errors (typed numbers) | NT bad (OS2003); VT test_errors (`var x = 3000000000`: does not fit in int) | the engine VM keeps 32-bit floats (setting off) | the VM refuses an out-of-range literal while running, the native compiler while compiling | `src/Compile.cpp` (TypedLiteral); `detail/TypedNumbers.hpp` | U-1 |
| S-2 | Hex and binary literals | Complete (reading, 2026-12-08: one lexer); V values above 2^24 are inexact until U-1 | yes | yes, read by the shared lexer | NT `run/byte_literals`; `both/agree/hex_literal`; VT test_lexer | NT `bad/hex_bad_digit`, `hex_literal_too_big`; `both/refuse/hex_bad_digit`, `binary_bad_digit`, `hex_too_big` | - | - | `Lexer.cpp` (Number) | U-2 |
| S-3 | Octal literals | Missing | OS1002 | refused | - | - | - | - | - | - |
| S-4 | Digit separators `1_000` | Missing | OS1002 | refused | - | - | - | - | wiki Language-Reference:302 | - |
| S-5 | Float literals | Complete (2026-12-08, `okayscript script`) | double | double (a `Real`), float where declared | NT `run/float_*`; `both/agree/double_print_round_trip`, `float_print_f32`, `var_double` | NT bad | - | engine VM: float32 (setting off) | `detail/TypedNumbers.hpp` | U-1 |
| S-6 | Exponent literals `1e3` | Complete (reading, 2026-12-08: one lexer); printing differs until L-38 | yes | yes, read by the shared lexer | NT `run/float_print_shortest`; `both/agree/exponent_compare`; VT test_lexer | `both/refuse/number_out_of_range`; VT test_lexer (`1e309`) | - | V prints `1e3` as `1000`, N as `1000.0` (L-38) | `Lexer.cpp` (Number) | U-2 |
| S-7 | Number suffixes `42L`, `3.0f` | Inconsistent | refused (OS2011) | accepted: `42L` is a `long`, `3.0f` a float literal | NT bad | - | - | the VM still accepts them (the script checker, U-4) | `src/Compile.cpp` | U-4 |
| S-8 | Malformed number `1.2.3` | Complete (2026-12-08: the shared lexer refuses it for both; also `12abc`, `1_000`, `0x`, `5fo`) | OS1001 "is not a number (more than one '.')" | refused, the same message | VT test_lexer (well-formed numbers beside them) | NT `bad/number_two_dots`, `number_two_dots_decl`; `both/refuse/number_two_dots`, `number_glued_letters`; VT test_lexer, test_parser | - | tuple access `t.0.1` unaffected | `Lexer.cpp` (Number) | U-2 |
| S-9 | Char literals | Complete for `okayscript script` (2026-12-08); the engine VM keeps text | 32-bit code point | the same (typed number model); reading is one (the shared lexer) | NT `run/char_basic`, `char_encoding`; `both/agree/char_utf8`, `char_order`, `char_escapes`, `char_code_point`; VT test_lexer, test_errors | NT `bad/char_*`; `both/refuse/char_empty`, `char_two_chars`, `char_bad_escape`, `char_surrogate` | - | the engine VM: one-character text | `Lexer.cpp` (CharLiteral); `src/Compile.cpp` | U-3 |
| S-10 | Escapes `\t \" \\ \n` | Complete | yes | yes | NT `run/strings`; VT test_lexer | NT bad (OS1001); VT | identical | - | `Lexer.cpp` | - |
| S-11 | Escapes `\u{263A}`, `\0`, `\r`, `\'` | Complete | yes | yes | NT `run/char_encoding`; `both/agree/string_escapes`, `interp_escapes`, `char_escapes`, `char_utf8`; VT test_lexer | `both/refuse/escape_surrogate`, `char_surrogate`, `char_bad_escape`; VT test_lexer, test_errors | one reader (`ReadEscape` in `Lexer.cpp`) for strings, interpolated strings and characters, on both sides | - | `Lexer.cpp` (ReadEscape) | - |
| S-12 | Unknown escape `\q`; `\xHH` | Complete (2026-12-09: `\xHH` is read by the one `ReadEscape` for both) | `\q` OS1001; `\xHH` one byte (strings), `\x00-\x7F` (chars) | the same: `\q`, `\{` in `$"..."`, a short `\x` and `'\xE9'` are refused at the same position with the same message | NT `run/hex_escape`; `both/agree/hex_escape`, `hex_escape_interp_char` | NT `bad/hex_escape_*`; `both/refuse/unknown_escape`, `hex_escape_short`, `hex_escape_char_high` | - | the engine front end's dialect (`LexOptions::engine`) has no `\x` | `Lexer.cpp` (ReadEscape) | U-2 |
| S-13 | Verbatim `@"..."` and `"""..."""` strings | Complete | yes | yes | NT `run/strings*`; VT | NT bad | identical | no `r"..."` | - | - |
| S-14 | Interpolation `$"..{x:x}.."` | Inconsistent | `x X + 0 width .N` | also `.2f`, `,`, `%`, `e` | NT `run/interp_*`; VT | NT bad OS2151 | 6/7 identical | `{d:.2f}` V only | `Check.cpp` (OS2151) | - |
| S-15 | Comments `//`, `/* */`, `///` | Complete | yes | yes | NT run; VT | - | identical | no nested block comments | - | - |
| S-16 | Identifiers | Inconsistent | ASCII | ASCII | - | - | - | keywords accepted as names on both (`long class = 1`) | `Lexer.cpp` | - |
| S-17 | Typed declarations `long x = 1` | Complete for numbers (2026-12-08, `okayscript script`): the declared type is kept exactly and checked | static type | the exact type (`long a = 7; a / 2` is 3); a value that does not fit is an error | NT run; `both/agree/long_declared_divide`, `double_from_int_literals`, `sized_types_keep_range`; VT test_errors | NT bad OS2002; VT test_errors (`unsigned char b = 256`) | - | the VM converts where the native compiler refuses (`int n = l` for a long: it checks the range instead of OS2002) | `detail/TypedNumbers.hpp` (TypedCoerce); `Instantiate.cpp` (TypeKind) | U-1 |
| S-18 | `var` inference | Inconsistent | inferred once | dynamic | NT run | NT bad | - | - | - | U-4 |
| S-19 | `let` | Inconsistent | unknown type | accepted | - | - | - | - | - | - |
| S-20 | `const` | Complete | OS2022 | runtime error | NT `run/const_basic`; VT | NT bad OS2022 | - | V finds it only when the line runs | - | - |
| S-21 | Use before set | Inconsistent | OS2007 | prints 0 | NT bad | none | - | - | - | U-5 |
| S-22 | Unknown name | Complete for the command-line VM | OS2001 | error at the same line and column | - | `both/refuse/unknown_name`, `misspelled_name` | - | engine VM lenient (U-5) | `Eval.ipp` | U-5 |
| S-23 | Redeclaration, shadowing | Inconsistent | OS2004 | second overwrites | NT bad | none | - | - | - | - |
| S-24 | Out-of-range literal | Complete (2026-12-08): both refuse | OS2003 | error while running: `3000000000 does not fit in int` | NT bad | VT test_errors | - | refused at run time, not before | `detail/TypedNumbers.hpp` | U-1 |
| S-25 | Sized integer types | Complete (2026-12-08, `okayscript script`) | real widths | real widths and ranges (`unsigned int u = 0; u - 1` is a panic) | NT `run/ints_*`; `both/agree/sized_types_keep_range`, `unsigned_bit_not`, `unsigned_long_max` | `both/panic/unsigned_subtract`, `unsigned_char_overflow`, `short_compound_overflow`, `signed_char_increment` | - | a mix of signs is not refused in the VM yet (U-4) | `detail/TypedNumbers.hpp` | U-1 |
| S-26 | `bool` conversions | Inconsistent | refused | truthy | NT bad | none | - | - | - | U-4 |
| S-27 | `+ - *` on integers in range | Complete | yes | yes | NT run; VT | NT bad | identical | - | - | - |
| S-28 | Integer `/` | Complete (2026-12-08) | truncates | truncates | NT run; `both/agree/int_divide_literals`, `int_division_declared`, `long_declared_divide`; `commands.sh` (run and script both print 3) | `both/panic/division_by_zero` | - | engine VM: float (setting off) | `detail/TypedNumbers.hpp` | U-1 |
| S-29 | Integer `%` | Complete | `-7 % 2` = -1 | -1 | NT run | NT bad OS2015 | - | - | - | - |
| S-30 | Division by zero | Complete (2026-12-08) | panic, exit 70 | panic `division by zero` / `remainder by zero`, exit 70; a script's `try` does not catch it | NT `panic/division_by_zero`; `both/panic/division_by_zero`, `remainder_by_zero`, `long_division_by_zero` | VT test_errors | - | engine VM: 0 (setting off) | `detail/TypedNumbers.hpp`; `cli/main.cpp` | U-1 |
| S-31 | Float division by zero | Complete (2026-12-08) | IEEE `inf` | IEEE `inf`, `-inf`, `nan` | NT `run/float_div_zero_ieee`; `both/agree/double_ieee_division` | VT test_errors | - | engine VM: 0 (setting off) | `detail/TypedNumbers.hpp` | U-1 |
| S-32 | `%` / bit ops / arithmetic with a float literal and an int | Complete (native, fixed 2026-12-08): refused (OS2012) | next to an integer variable: "mixes long and double"; next to a whole literal it is double, so `% & \| ^` are refused | fmod | `run/float_literal_mix` | `bad/float_literal_mod_int`, `float_literal_and_int`, `float_literal_mod_var`, `float_literal_plus_var`, `float_literal_or_var` | - | `math.Fmod` for remainders | `Check.cpp` | - |
| S-33 | Signed overflow | Complete (2026-12-08) | panic; `--release` wraps | panic with the native message (`integer overflow in int addition`), exit 70 | NT `panic/add_overflow`; `both/panic/int_add_overflow`, `var_int_overflow`, `long_multiply` | VT test_errors | - | no `--release` wrapping in the VM | `detail/TypedNumbers.hpp` | U-1 |
| S-34 | Wrapping operators `+% -% *%` | Incomplete | yes | parse error | NT run | - | - | - | - | U-6 |
| S-35 | `INT_MIN / -1`, `-INT_MIN` | Complete (2026-12-08) | panic | panic (`integer overflow in int division`, `... remainder`, `... long negation`) | NT panic; `both/panic/min_divided_by_minus_one`, `min_remainder_minus_one`, `long_negation` | VT test_errors | - | - | `detail/TypedNumbers.hpp` | U-1 |
| S-36 | Bitwise `& \| ^ ~` | Complete (2026-12-08) | yes; `~` also on integer vectors | yes, at the type's width (`~` on `unsigned int` is 4294967290) | NT `run/bitwise`, `bit_not`, `bit_not_vector`; `both/agree/bit_ops`, `unsigned_bit_not` | NT `bad/bit_not_vector` (float vector) | - | `~` on vectors is tested natively only | `detail/TypedNumbers.hpp` | U-1 |
| S-37 | Shifts `<< >>` | Complete (2026-12-08), no `>>>` | width-checked | width-checked: a count outside 0 to the width is a panic; bits shifted out are dropped; `>>` arithmetic on signed, logical on unsigned | NT run, bad, panic; `both/agree/shifts`, `shift_right_signed_unsigned`, `shift_left_drops_bits` | NT bad OS2015; `both/panic/shift_past_width`, `shift_negative_count` | - | a constant count past the width is a panic in the VM, OS2015 natively | `Check.cpp:6380-6392`; `detail/TypedNumbers.hpp` | U-1 |
| S-38 | `+= -= *= /= %=` | Complete (results differ for `/=`) | yes | yes | NT `run/compound_assign`; VT | NT panic | - | see S-28 | `ModuleParser.cpp:1823-1829` | - |
| S-39 | `<<= >>= &= \|= ^=` | Incomplete (native only, 2026-12-09) | yes: the place read once; the width and shift checks of the plain operators; in generics and at compile time | parse error | NT `run/bit_assign` (x64, sim, SI) | NT `bad/bit_assign_float`, `bit_assign_shift_wide`, `bit_assign_shift_float`, `bit_assign_const`, `bit_assign_width`, `bit_assign_spaced`; `panic/bit_assign_shift` | native suite | the VM has none; read from two tokens side by side (no lexer token) | `ModuleParser.cpp` (BitAssign); `Check.cpp` | U-8 |
| S-40 | Statement `x++` / `x--` | Complete | yes | yes | NT run; VT | - | - | - | - | - |
| S-41 | `++x` and `x++` inside expressions | Incomplete | refused | yes | VT | NT bad | - | - | - | - |
| S-42 | Ternary `c ? a : b` | Incomplete | refused | yes | VT | - | - | N uses `if` as a value | `Parser.cpp:1433` | S-56 |
| S-43 | Unary plus | Incomplete | OS1002 | yes | - | - | - | - | - | - |
| S-44 | Power `**` | Missing | read as pointer `*` (confusing message) | parse error | - | - | - | - | - | - |
| S-45 | Arithmetic precedence | Complete | yes | yes | NT run; VT test_parser | VT | identical | `as` binds tighter than `*` on N | - | - |
| S-46 | Chained comparisons | Inconsistent | OS2012 | true | NT bad | - | - | - | - | U-4 |
| S-47 | `1 == 1.0` | Inconsistent | OS2012 | true | NT bad | - | - | - | - | U-4 |
| S-48 | `&& \|\| !` | Complete | yes | yes | NT `run/bool_logic`; VT | NT bad | identical | - | - | - |
| S-49 | C casts `(long)x` | Complete | yes | yes | NT `run/casts` | NT bad OS2016 | - | - | - | - |
| S-50 | `x as T` | Incomplete | yes (float to int saturates) | parse error | NT `run/casts` | NT bad OS2016 | - | - | - | U-6 |
| S-51 | `int(3.9)` conversion calls | Inconsistent | OS2005 (zero value) | converts | - | NT bad | - | same text, different meaning | - | - |
| S-52 | `sizeof`, `typeof` | Missing (N) / V-only `typeof` | - | `typeof` | - | - | - | - | - | - |
| S-53 | `if` / `else if` / `else` | Complete | yes | yes | NT run; VT | NT bad | identical | - | - | - |
| S-54 | `while` | Complete | yes | yes | NT run; VT | - | identical | - | - | - |
| S-55 | C-style `for (;;)` | Complete | yes | yes | NT `run/for_basic`; VT | - | identical | - | - | - |
| S-56 | `if` as a value | Incomplete | yes | parse error | NT `run/if_expr` | NT bad | - | - | - | U-6 |
| S-57 | `do { } while` | Complete | yes | yes | NT `run/do_while`; VT | - | identical | - | - | - |
| S-58 | `for i in a..b` | Complete (both, 2026-12-10, design note 125) | yes (no `..=`, no step) | yes: the same head (`for i in a..b`, `foreach (i in a..b)`), b first and once, one whole-number type for both ends (`Op::RangeStart`), `i` read only (a const per turn); type mistakes found while running; a range elsewhere refused | NT `run/for_*`; `both/agree/for_range`; CLI `range_loop` | NT bad; `both/refuse/range_types_differ`, `range_float_end`, `range_var_assign` | - | queries on a range are native only | `ModuleParser.cpp`; `Parser.cpp` (ParseLoopSource), `Compile.cpp` (RangeLoop) | U-6 |
| S-59 | `for x in collection` / `foreach` | Inconsistent | `foreach (x in xs)` only | both | NT `run/foreach_forms`; VT | NT bad | - | - | - | - |
| S-60 | `break`, `continue` | Complete | yes | yes | NT run; VT | - | identical | - | - | - |
| S-61 | Loop labels, `break value`, `loop` | Incomplete (native only, 2026-12-09: named loops) | `name: for/foreach/while/do/repeat`, `break name`, `continue name` (also after `catch`, and at compile time); cleanup and `defer`s of the loops in between run | - | NT `run/loop_labels` (x64, sim, SI); `tests/lsp` (hover, definition); `tests/fmt/cases/statements` | NT `bad/loop_label_unknown`, `_continue_unknown`, `_twice`, `_not_loop`, `_lambda`, `_outside`, `_moved` (OS2260, OS2059), `_defer` (OS2184) | native suite | the VM has none; no `break value` and no `loop` keyword (not planned: `while (true)` and a variable do it) | `ModuleParser.cpp` (AtLoopName, LeaveName); `Check.cpp` (NameLoop); `Lower.cpp`; `CompileTime.cpp` | U-8 |
| S-62 | `repeat N { }` / `repeat { } until (c)` | Complete (both, 2026-12-10, design note 125) | yes; `repeat`/`until` not reserved | yes: the native rule for when `repeat` starts a loop; `repeat N` is the range loop from 0, `repeat..until` a do-while of `!c` | `run/repeat_loops`; fmt case; `both/agree/repeat_loops`; CLI `repeat_loop` | `bad/repeat_count_float`, `repeat_until_not_bool`, `repeat_no_until`, `repeat_count_struct_literal`; `both/refuse/repeat_no_until` | - | the VM checks the count's type while running | `ModuleParser.cpp`, `Parser.cpp` (AtRepeat, ParseRepeat) | - |
| S-63 | `switch` fallthrough | Inconsistent | no fallthrough | C fallthrough | NT `run/enum_match`; VT | - | - | same text, different control flow | `Compile.cpp:622` | U-7 |
| S-64 | `match`, guards, ranges | Incomplete | yes; no or/tuple/struct patterns | missing (misleading OS2101) | NT `run/match_expr`, `enum_match` | NT bad OS2050, OS2051 | - | - | `ModuleParser.cpp:1969, 2793` | U-8 |
| S-65 | `match` exhaustiveness | Incomplete | OS2050, OS2051 | none | NT bad | NT bad | - | - | `Check.cpp` | S-64 |
| S-66 | Functions `function F(T a) -> R` | Inconsistent | typed parameters | typed or untyped | NT `run/function_syntax`; VT | NT bad; CLI | - | V `long` results are floats | - | U-1 |
| S-67 | Untyped parameters | Incomplete | refused | yes | - | - | - | - | - | - |
| S-68 | Default parameters | Complete | yes | yes | NT `run/default_args`; VT | NT bad | identical | - | - | - |
| S-69 | Named arguments | Complete | yes | yes | NT `run/named_args`; VT | NT `bad/named_*` | identical | wiki table says N lacks them (stale) | - | - |
| S-70 | Variadic parameters | Missing | - | - | - | - | - | - | - | - |
| S-71 | Overloading | Inconsistent | refused (decision: no overloading) | last declaration silently wins | NT bad | - | - | - | - | - |
| S-72 | Recursion | Complete (V integer precision differs) | yes | yes | NT `run/fib`, `factorial` | - | - | - | - | U-1 |
| S-73 | Function as a value | Incomplete (VM safe now) | yes | refused with "is a function" | NT `run/err_func_value` | `both/vm_refuses/function_value` | - | - | `Eval.ipp` | U-5 |
| S-74 | Lambdas | Complete | yes | yes | NT `run/closures`; VT | - | identical | - | - | - |
| S-75 | Function types `(long) => long` | Incomplete | yes | parse error | NT `run/closures` | - | - | - | - | U-4 |
| S-76 | Closure capture | Complete | checked borrow/reference | reference box | NT `run/lambda_copies`; VT | NT bad (OS2171) | identical | V loop variable shared | - | - |
| S-77 | Escaping closures `own` | Inconsistent | `own (x) => ..` | plain lambda | NT run | - | - | - | - | S-75 |
| S-78 | Nested functions | Inconsistent | OS1002 | as lambdas | - | - | - | - | - | - |
| S-79 | Globals used in functions | Inconsistent | module variables only (OS2112) | globals | NT `run/globals_basic` | NT bad | - | - | `Check.cpp:2421-2431` | U-9 |
| S-80 | `ref` parameters | Inconsistent (VM safe now): the VM refuses `ref` on a parameter | checked (OS2048) | refused with a hint to return the value; `ref this` allowed | NT `run/methods_ref_params` | NT bad OS2048; `both/vm_refuses/ref_parameter` | - | real `ref` in the VM not done | `src/Parser.cpp` | U-10 |
| S-81 | Struct value semantics | Inconsistent | copy | reference | NT run | - | - | - | - | U-11 |
| S-82 | Object construction | Inconsistent (`P(..)` on both since 2026-12-10; `new` still read by the VM) | `P(3)`, `P(1, y: 2)` from the fields, `P { x = 1 }`; `new` refused | `P(3)` and `new P(3)`; with no constructor `P(1, y: 2)` from the fields (design note 125) | NT `run/class_basic`; CLI; `both/agree/class_without_new`; VT test_classes | `both/refuse/fields_*` | - | `P { x = 1 }` native only; `new` to be rewritten by `migrate` (step 6) | `Parser.cpp` (ParsePrimary); `Runtime.ipp` (FromFields) | U-11 |
| S-83 | Struct literal and `with` | Incomplete | yes | parse error | NT `run/make_from_fields` | NT bad OS2010 | - | - | - | U-11 |
| S-84 | Classes (reference counted), `weak` | Inconsistent | yes | dynamic | NT `run/class_*`; VT test_classes | NT bad | - | - | - | U-11 |
| S-85 | Constructors, destructors | Inconsistent | one constructor; destructor at scope end | overloads by arity; destructor at last reference | NT run; CLI | NT bad | - | - | - | U-11 |
| S-86 | Methods, `this` / `ref this` | Inconsistent | explicit | fields always mutate | NT `run/methods_basic`; VT | NT bad | - | - | - | - |
| S-87 | Visibility | Complete | compile time (OS2190, OS2030) | run time | NT run; VT | NT `bad/vis_*` | - | wiki table stale | - | - |
| S-88 | Static members | Incomplete | refused | yes | VT | - | - | - | - | - |
| S-89 | Inheritance | Incomplete (V only) | refused by design (OS2062) | yes, with `super` | VT | NT bad | - | - | - | U-12 |
| S-90 | Interfaces, default bodies, `is` | Incomplete | yes | refused | NT `run/interfaces` | NT bad OS2062 | - | - | `Parser.cpp:235` | U-12 |
| S-91 | Generics and constraints | Incomplete | yes | missing; `Box<long> { v = 5 }` misparses as a comparison | NT `run/generics_*` | NT bad | - | - | - | U-12 |
| S-92 | `extend` | Incomplete | struct and class only | none | NT `run/extend_*` | NT bad | - | - | - | - |
| S-93 | Operator methods | Inconsistent | `Plus`, `Compare`... | `static T operator +` | NT `run/operators`; VT | NT bad | - | no shared spelling | - | U-13 |
| S-94 | Properties | Complete (semantics) | yes | yes | NT `run/properties`; VT | NT `bad/prop_*` | - | no shared test because of S-82 | - | S-82 |
| S-95 | Plain enums | Inconsistent | prints the name | prints the number | NT `run/enum_*`; VT | NT bad | - | - | - | - |
| S-96 | Enums with data | Incomplete | yes | parse error | NT `run/enum_match` | NT bad | - | - | - | S-64 |
| S-97 | Tuples, destructuring | Inconsistent | `var (a, b) = ..` | `var [a, b]`, `var {x}`; no tuples | NT run | NT bad OS2162 | - | different syntax | - | - |
| S-98 | Optionals `T?`, `??`, `?.` | Inconsistent | `T?`, `None` | `null` | NT run | NT bad | - | no shared null model | - | U-14 |
| S-99 | Typed errors `throws E` | Incomplete | yes (OS2090 when ignored) | parse error; throws any value | NT `run/err_*` | NT bad OS2090, OS2091 | - | - | - | U-15 |
| S-100 | `try F()` propagation | Inconsistent (VM safe now) | yes | refused: "`try F(..)` is not in script files yet" | NT `run/err_basic` | NT bad OS2090; `both/vm_refuses/try_expression` | - | - | `src/Parser.cpp`; `Eval.ipp` | U-5, U-15 |
| S-101 | `try { } catch` | Inconsistent | type required | `catch (e)` | NT `run/err_*`; VT test_errors | NT bad | - | - | - | U-15 |
| S-102 | `catch` as a value | Incomplete | yes | none | NT `run/err_catch_value` | - | - | - | - | U-15 |
| S-103 | `finally` | Incomplete | none | yes | VT test_errors | - | - | - | `Parser.cpp:1064` | U-15 |
| S-104 | `defer` | Incomplete | yes | misparse (OS2101) | NT `run/defer_*` | NT bad OS2183-2186 | - | - | `ModuleParser.cpp:354` | - |
| S-105 | Panics, bounds checks | Inconsistent | panic, exit 70, stack trace | `a[5]` gives 0; no `panic()` | NT `panic/*` (73/73) | - | - | V has no memory-safety failure mode | - | U-5 |
| S-106 | Exit code | Inconsistent | `return n` at top level | `exit(n)` | NT `run/exit_code`; CLI | - | - | - | - | - |
| S-107 | `string` vs `string_view` | Inconsistent | two types; no `+` | one type; `+` joins | NT `run/strings*` | NT bad | - | - | - | U-16 |
| S-108 | String methods | Inconsistent | PascalCase | mostly lowercase | NT run; VT | - | - | about 3 shared names | - | U-16 |
| S-109 | String index `s[0]` | Inconsistent | byte as a number | one byte as text | - | - | - | - | - | U-16 |
| S-110 | String comparison | Complete | yes | yes | NT `run/string_eq_view`; VT | - | identical | - | - | - |
| S-111 | Float printing | Complete (2026-12-08) | shortest round trip | shortest round trip, the same layout (`1000.0`, `1e20`, `1e-7`, `-0.0`, f32 digits for a float) | NT `run/float_print_shortest`; `both/agree/double_print_round_trip`, `double_print_exponent`, `float_print_f32`, `double_negative_zero`; VT test_errors (`5e-324`, `1.7976931348623157e308`) | - | - | engine VM: `%g`-like (setting off) | `src/Value.cpp` (FormatReal) | U-1 |
| S-112 | `print` with several arguments | Inconsistent | OS2005 | joins with spaces | - | NT bad | - | - | - | - |
| S-113 | Arrays `T[N]` | Complete in bounds | yes | yes (a list) | NT `run/array_*`; VT | NT bad | - | out of bounds differs (S-105) | - | - |
| S-114 | List and map literals | Incomplete | none | `[1,2]`, `{"a":1}` | VT | - | - | roadmap point 5 | - | U-16 |
| S-115 | Modules and import | Inconsistent (VM safe now) | `module m` + `import m` | `import "file.okay" as n`; `import name` refused; `import okay.async` accepted | NT `run/m_*`; `both/agree/async_wait` | NT `bad/import_*`; `both/refuse/import_missing_module` | - | the engine VM has no import | `src/Parser.cpp` | U-9 |
| S-116 | Packages | Missing (Planned) | - | - | - | - | - | - | roadmap | - |
| S-117 | `async` / `await` | Inconsistent | needs `import okay.async` | implicit | NT `run/async_*`; CLI | NT `bad/async_*` | one shared program runs | - | - | - |
| S-118 | Events | Inconsistent | struct/class members | top level only | NT `run/events_*`; CLI | CLI | - | roadmap says both; no shared program | - | S-82 |
| S-119 | Generators `yield` | Incomplete (V only) | parse error | yes | VT | - | - | - | `Parser.cpp:1019` | - |
| S-120 | `when` blocks, attributes | Incomplete | yes | misparse | NT `run/attributes` | NT bad | - | - | `ModuleParser.cpp:115` | - |
| S-121 | `unsafe`, pointers | Incomplete | yes | parse error | NT `run/array_pointer` | NT bad OS2009 | - | - | `ModuleParser.cpp:348, 1153` | - |
| U-1 | Number model | Complete for the command-line VM (2026-12-08, `Limits::nativeNumbers`, on in `okayscript`; off by default and in the engine, whose `VsValue` stays float32: the owner's decision) | exact sized integers, IEEE double | typed whole numbers (`Int64::kind`) and `Real` doubles and floats; declared types kept; native division, overflow, divide-by-zero and shift panics (exit 70); native float printing; `as` | NT `run/ints_*`; `commands.sh` (7 / 2 is 3 both ways); `both/agree/` 26 number programs; VT test_errors (typed numbers, 30 checks) | `both/panic/` 16 programs; VT test_errors | - | the engine VM has no Int at all; mixes the native compiler refuses are not refused yet (U-4); library functions give engine floats (U-16) | `src/Value.hpp`; `detail/TypedNumbers.hpp`; `src/Compile.cpp` | root |
| U-2 | One lexer | Complete (2026-12-08) for the VM and the native compiler: numbers (decimal, exponent, hex, binary, ranges, the malformed-number errors), escapes and character literals are read once, in `Lexer.cpp`; `ModuleParser.cpp`'s SplitRanges, FixLiterals and ReadEscape and the VM parser's number checks are deleted | the shared tokens as they are | the same tokens | VT test_lexer (98 checks); `both/agree/hex_literal`, `exponent_compare`, `char_*`; the self-hosted lexer (`native/selfhost/lexer.okay`, ported to match) gives the same dump on 1,553 files and 2,000 random inputs | `both/refuse/number_*`, `hex_*`, `binary_bad_digit`, `char_*` | - | the engine front end's dialect (`LexOptions::engine`) keeps its own number reading | `Lexer.cpp` | - |
| U-3 | Char type | Complete for `okayscript script` (2026-12-08: a char is a code point, printed as its character, compared by code point, `as unsigned int` / `as char`); the engine VM keeps one-character text | 32-bit `char` | 32-bit `char` (`IntKind::Char`) | `both/agree/char_*`, `char_code_point`; VT test_errors | `both/refuse/char_*` | S-9 | the engine VM: text | `Lexer.cpp`; `src/Compile.cpp`; `detail/TypedNumbers.hpp` | U-1 |
| U-4 | Static checking for scripts | Incomplete | full checker | runtime only (`Verify.cpp` checks stack shape) | NT bad 599/599 | - | - | step 3 Planned | `Check.cpp`; `Verify.cpp` | U-1 |
| U-5 | Unknown names read as 0 (V) | Complete for the command-line VM; the engine VM stays lenient (setting off) | errors | error with line and column (`Limits::unknownNamesAreErrors`, on in `okayscript`); `null` handled explicitly | VT test_errors | `both/refuse/unknown_name`, `misspelled_name` | - | the engine VM keeps "unknown reads 0" until the engine scripts are checked | `okayscript/cli/main.cpp`; `Eval.ipp` | - |
| U-6 | Rounds E1-E8 in the VM | Incomplete | done | missing | NT | - | - | - | roadmap E1-E8 | U-8 |
| U-7 | Switch semantics | Inconsistent | no fallthrough | fallthrough | - | - | S-63 | - | `Compile.cpp:622` | - |
| U-8 | One parser | Missing (Planned) | `ModuleParser.cpp` (3,467 lines) | `Parser.cpp` (2,038 lines) | - | - | - | step 2 of 5 | design note 15.2 | U-2 |
| U-9 | Program/module structure | Inconsistent | OS2112; `import name` | globals; `import "path"`; refuses module files | `commands.sh` | - | - | - | `Check.cpp:2421` | U-8 |
| U-10 | `ref` passing | Inconsistent | checked | ignored | - | - | S-80 | - | - | U-4 |
| U-11 | Object model | Inconsistent | `P(..)`, value structs | `P(..)` (2026-12-10) and `new P(..)`, references | `both/agree/class_without_new` | `both/refuse/fields_*` | S-81..S-85 | construction is shared now; value copies (S-81) still differ | `Parser.cpp` | U-8 |
| U-12 | Abstraction | Inconsistent | interfaces + generics | inheritance | - | - | S-89..S-91 | - | - | U-4 |
| U-13 | Operator spelling | Inconsistent | `Plus` | `operator +` | - | - | S-93 | - | - | U-8 |
| U-14 | Null model | Inconsistent | `T?` / `None` | `null` / 0 | - | - | S-98 | - | - | U-4 |
| U-15 | Error model | Inconsistent | `throws`, `try` expression, no `finally` | any value, `finally`, no `try` expression | - | - | S-99..S-103 | - | - | U-5, U-8 |
| U-16 | Text and collection API names | Inconsistent | PascalCase; `string`/`string_view` | lowercase; one type; literals | - | - | S-107..S-114 | roadmap point 12 | - | U-1 |
| U-17 | Docs vs reality | Complete (fixed 2026-12-08) | - | - | - | - | wiki Scripts-and-Programs "What works where" corrected (named arguments, properties, visibility work natively) | - | `docs/wiki/okayscript/Scripts-and-Programs.md` | - |
| U-18 | Cross-side test harness | Incomplete (started 2026-12-08; grows with each step) | `okayscript run` | `okayscript script` | `native/tests/both/agree/` (111 programs, identical output) | `both/refuse/` (35, both refuse at the same line), `both/panic/` (16, both panic with the same message, exit 70), `both/vm_refuses/` (4 native-only features the VM must refuse clearly) | `run_both.sh` in `build.sh --test`: 332 passed (190 after step 1, 312 after step 5) | linux-x64 only | `okayscript/native/tests/both/` | - |

### Unification order (from this audit)

1. Stop silent wrong answers: N's float-literal `%`/`&` (S-32), N's `1.2.3` (S-8), V's unknown names as 0 (U-5), V's unknown escapes (S-12), V's ignored `ref` (S-80).
2. A cross-side harness: one folder of programs that `run` and `script` must run with identical output, plus a list of expected refusals (U-18).
3. All number, escape and char reading in the shared `Lexer.cpp` (U-2).
4. The VM number model: typed integers and float64, declared types enforced, N's division, overflow and divide-by-zero rules (U-1). What the engine's `VsValue` does is the owner's call (scenes store floats).
5. One parser (U-8), with one spelling for each split: `P(..)` construction, no fallthrough, one operator spelling, the `try` expression plus `finally`, `import name`; `okayscript migrate` rewrites scripts.
6. One checker for scripts (U-4).
7. VM runtime parity: value structs, `T?`, typed errors, `defer`, `match` and data enums, generics, interfaces, panics with exit 70; then rounds E1-E8.
8. Shared library names (U-16).
9. The gaps both sides lack (S-39, S-61, S-4, S-3, raw strings, S-70, S-43, S-44, or/struct patterns), then delete `ModuleParser.cpp`'s duplicate reading and the VM's separate checks.

## Type system and generics (T), compile-time programming (C)

Audited 2026-12-08 on main 2877ea1ca. Native evidence: positive and negative tests run on linux-x64, linux-arm64 (our simulator) and windows-x64 (stand-ins plus an `.exe` build); nothing on real Windows or ARM64 hardware for this area. "native solid" means that. A feature only the native side has is Incomplete. The VM is dynamically typed: every integer is one 64-bit kind (`okayscript/src/Instantiate.cpp:12`), `as` does not parse, `interface` is refused (`okayscript/src/Parser.cpp:235`), generic type arguments are erased, unknown type names are accepted; the VM has class inheritance, `static` and `null`, which native lacks.

| ID | Feature | Status | Native | VM | Positive tests | Negative tests | Evidence | Known limitations | Source | Depends on |
|---|---|---|---|---|---|---|---|---|---|---|
| T-1 | Fixed-width integers | Complete for `okayscript script` (2026-12-08); the engine VM has one float kind | 1/2/4/8 bytes on all targets | the same widths and ranges (typed number model) | `run/ints_i8`, `ints_u8`, `ints_16`, `ints_i32`, `ints_u32`, `ints_i64`, `ints_u64`, `type_names`; `both/agree/sized_types_keep_range`, `unsigned_long_max`, `hex_large` | `bad/old_type_int`, `type_long_long`, `type_signed_alone`; `both/panic/*` | 3 targets | the VM does not refuse a mix of signs (U-4) | `Check.cpp:657`; `src/Instantiate.cpp:12`; `detail/TypedNumbers.hpp` | - |
| T-2 | `float` / `double` | Complete for `okayscript script` (2026-12-08) | IEEE binary32/64 | binary64 `double`, `float` kept rounded to binary32 | `run/float_widen_narrow`, `float_f32_print`; `both/agree/float_print_f32`, `float_widen_double`, `float_plus_literal` | double to float without `as` (OS2002) | 3 targets | the VM does not refuse `float f = d` (U-4) | `Check.cpp:5446`; `detail/TypedNumbers.hpp` | T-1 |
| T-3 | `char`, `bool` | Inconsistent | char not arithmetic | char is text | `run/char_basic`, `char_cast_boundaries` | `bad/char_plus_int`, `char_cast_to_u8` | 3 targets | - | `Check.cpp:5270` | T-1 |
| T-4 | `string` vs `string_view` | Inconsistent | two types | one | `run/string_basic`, `str_values` | OS2002 probe | - | - | `Check.cpp:10128` | - |
| T-5 | `SizeOf<T>()`, `NeedsCleanup<T>()` | Incomplete | yes | no | audit probe | - | 3 targets | no `AlignOf`; `SizeOf` cannot size an array directly (OS2020) | `Check.cpp:8033, 8128` | T-1 |
| T-6 | Implicit widening | Inconsistent | same signedness only | anything | `run/widening` | narrowing OS2002 | 3 targets | - | `Check.cpp:657` | T-1 |
| T-7 | Mixed signed/unsigned and int/float refused | Inconsistent | OS2012 | accepted | - | `bad/mixed_signs` | - | - | `Check.cpp:4294` | T-1 |
| T-8 | `as` conversions | Inconsistent | low bits; float to int saturates; NaN to 0 | does not parse | `run/casts` | `bad/bad_cast`, `enum_from_integer` | 3 targets | - | `Check.cpp:5270, 8992` | T-1 |
| T-9 | C casts `(T)x` | Inconsistent | primitive words only | no truncation; parses text | `run/casts` | - | - | different meaning | `src/Instantiate.cpp:12` | T-8 |
| T-10 | Overflow checks (panic, exit 70) | Complete (2026-12-08) | yes | yes, the same messages, exit 70 | `both/panic/` (16 programs) | VT test_errors | - | - | `Lower.cpp`; `detail/TypedNumbers.hpp` | T-1 |
| T-11 | `--release` wraps | Incomplete | yes | n/a | `run/release_wrap` | - | - | behaviour changes with build mode | - | T-10 |
| T-12 | Wrapping operators `+% -% *%` | Incomplete | yes | parse error | `run/wrapping_ops` | none found | 3 targets | no wrapping shift or negate | `Check.cpp:12512` | T-10 |
| T-13 | Checked arithmetic (overflow flag or optional) | Incomplete (native only, 2026-12-09) | `math.CheckedAdd/Sub/Mul/Div(a, b) -> T?`, `math.AddOverflows/SubOverflows/MulOverflows/DivOverflows(a, b) -> bool`, `math.MinValue<T>()`, `math.MaxValue<T>()`; every integer type; the CPU's overflow and carry flags for 64-bit operands (x86-64, ARM64) | - | NT `run/checked_math`, `run/bit_functions_mixed` (one side written in the program) (x64, sim, SI; also `--release`, `--no-opt` by hand) | NT `bad/checked_math_float`, `checked_math_mixed`, `int_limit_float`, `narrow_float`, `narrow_no_type`, `narrow_to_float` | native suite | the VM has none; no checked shift, negate or remainder | `okay/math.okay`; `Check.cpp` (MathIntrinsic); `Lower.cpp` (IntOverflows); `tools/okaycodegen` (Op::Bit) | T-10 |
| T-14 | Saturating arithmetic | Incomplete (native only, 2026-12-09) | `math.SaturatingAdd/Sub/Mul(a, b)`, every integer type (and float to int `as`) | - | NT `run/checked_math` | NT `bad/checked_math_float` | native suite | the VM has none; no saturating division or shift | `okay/math.okay` | T-10 |
| T-15 | Literal typing, suffixes | Inconsistent | by context; suffix OS2011; too big OS2003 | `L`; no exponents, no hex | audit probe | OS2003 | - | - | `ModuleParser.cpp:2811` | T-1 |
| T-16 | `var` inference | Inconsistent | needs a starting value | dynamic | `run/var_inference` | audit probe | 3 targets | - | `Check.cpp` | - |
| T-17 | Generic argument inference | Incomplete | yes | no generic functions | `run/generics_basic`, `lambda_copies` | `bad/generic_cannot_infer` | 3 targets | not from the result type | `Check.cpp:8696` | T-30 |
| T-18 | Structs as values, `with`, field defaults | Inconsistent | value semantics | reference class; no literal | `run/structs_basic`, `with_copy`, `field_starting_values` | `bad/field_literal_missing`, `recursive_struct` | 3 targets | no static methods | `Check.cpp:1928` | - |
| T-19 | `@packed`, `@align(n)` | Incomplete | yes | no | `run/attributes`, `struct_layout` | `bad/attr_align_value`, `attr_unknown` | 3 targets | no `@c_layout`, `@section` | `Check.cpp:3335` | T-18 |
| T-20 | `class` (reference counted) | Inconsistent | no inheritance, static or virtual | `new`, inheritance, static, virtual | `run/class_basic`, `class_generic` | `bad/class_no_zero`, `class_field_unset` | - | two class models | `Check.cpp:3312`; `src/Parser.cpp:751` | - |
| T-21 | Class inheritance | Incomplete (VM only) | refused by design (OS2062) | yes | VM probe | audit probe; `bad/vis_protected` | - | - | `ModuleParser.cpp:574` | T-20 |
| T-22 | Static methods | Incomplete (VM only) | OS1002 | yes | VM probe | audit probe | - | - | `src/Parser.cpp:660` | T-18 |
| T-23 | `weak` | Incomplete | yes | no | `run/class_weak`, `class_shared_weak` | `bad/class_weak_not_class`, `class_weak_start` | 3 targets | no cycle collector (decision) | `ModuleParser.cpp:1546` | T-20, T-27 |
| T-24 | Plain enums | Inconsistent | `Name()`, `Count`, `FromValue`, `T[E]` | prints number; no `as` | `run/enum_layout`, `enum_reflect`, `enum_array` | `bad/enum_from_integer`, `enum_value_does_not_fit`, `extend_enum` | 3 targets | cannot be extended | `Check.cpp:4712` | - |
| T-25 | Enums with data, exhaustive `match` | Incomplete | yes | no | `run/enum_match`, `match_expr` | `bad/match_missing_case`, `match_expr_not_covered` | 3 targets | slice inside a case (OS2011) | `Check.cpp:4712, 3406` | T-24 |
| T-26 | Tuples (up to 4) | Incomplete | yes | no | `run/tuples` | `bad/tuple_item_name`, `tuple_too_long` | 3 targets | no `.0` access | `ModuleParser.cpp:706`; `Check.cpp:10821` | T-28 |
| T-27 | Optionals `T?`, `None`, `??`, `?.`, `is Has` | Incomplete | yes | `null` | `run/optional_sugar` | `bad/optional_unwrapped`, `none_without_type`, `coalesce_not_optional` | 3 targets | type-pattern `is` only on interface values | `Check.cpp:12512` | T-25, T-28 |
| T-28 | Generic enums and structs | Incomplete | yes | erased | `run/generics_nested` | `bad/generic_enum_needs_args`, `generic_type_arg_count` | 3 targets | - | `Check.cpp:1730, 1787` | T-30 |
| T-29 | Fixed arrays `T[N]`, `T[N][M]` | Inconsistent | checked | list; past end gives 0 | `run/array_basic` | `bad/constant_index_out_of_range`, `array_size_variable` | 3 targets | locals at most 1 MiB (OS2021) | `Check.cpp:6063` | C-5 |
| T-30 | Generic functions (one copy per type list) | Incomplete | yes | parse error | `run/generics_basic`, `generic_constraints` | `bad/generic_mismatch`, `generic_needs_type_args`, `generic_not_generic_args`, `generic_bad_instance` | 3 targets | not usable as a value (OS2011) | `Check.cpp:1690, 8696` | - |
| T-31 | Slices `T[]`, ranges `a[1..3]` | Incomplete | yes | no | `run/slice_basic`, `slice_views` | `bad/pointer_slice_safe`, `range_runs_backwards` | 3 targets | view rule for array slices not done | `Check.cpp:956, 6135` | T-29 |
| T-32 | `ptr<T>`, `unsafe`, pointer arithmetic | Incomplete | yes | no | `run/pointers`, `pointer_arith` | `bad/needs_unsafe` | 3 targets | `ptr<void>` (OS2011) | `Check.cpp:986, 2767` | - |
| T-33 | `ref` parameters, locals, results | Incomplete | yes, borrow-checked | no | `run/ref_locals`, `methods_ref_params` | `bad/ref_wrong_type`, `ref_after_change` | 3 targets | no partial moves | `Check.cpp:10734` | - |
| T-34 | Function types and values | Inconsistent | typed | untyped | `run/closures` | `bad/lambda_wrong_result`, `func_value_arg_count` | 3 targets | - | `Check.cpp:2435` | - |
| T-35 | Closures that capture | Inconsistent | borrowing, or `own` read-only copies; no stateful returned closure (OS2064/OS2006) | full mutable closures | audit probe | `bad/closure_escape_return` | - | no shared mutable environment natively | `Check.cpp:6821` | T-34 |
| T-36 | Function-typed type parameters (`F: (T)=>R`) | Incomplete | yes | no | `run/lambda_copies` | `bad/function_constraint_unmet` | 3 targets | - | `Check.cpp:765` | T-30, T-34 |
| T-37 | C function pointer types | Incomplete | in `unsafe` | no | interop tests | `bad/cfunc_needs_unsafe`, `cfunc_cast_needs_unsafe` | - | no pointer to a `...` function | `Check.cpp:2736` | T-32 |
| T-38 | Interfaces, dynamic dispatch | Incomplete | yes | refused | `run/interfaces`, `class_interfaces` | `bad/interface_method_missing`, `interface_not_implemented` | 3 targets | - | `Check.cpp:1162`; `Lower.cpp:498` | - |
| T-39 | Default interface methods | Incomplete | yes | no | `run/interface_default` | `bad/interface_default_other_method`, `interface_default_field` | 3 targets | sees only the interface's own methods | `Check.cpp:1162` | T-38 |
| T-40 | Interface inheritance | Incomplete | yes | no | `run/interface_extends` | `bad/interface_extends_cycle`, `interface_base_needed`, `iface_second_base_value` | 3 targets | passed on as its first base only (OS2160) | `Check.cpp:1377` | T-38 |
| T-41 | Static dispatch through constraints | Incomplete | yes, devirtualized | no | `run/generic_constraints` | `bad/constraint_not_met`, `constraint_unmet`, `constraint_method_missing`, `constraint_not_interface` | 3 targets | - | `Check.cpp:1182` | T-30, T-38 |
| T-42 | Generic interfaces | Incomplete | yes | no | `run/generic_interface`, `generic_implements` | `bad/generic_interface_args`, `generic_interface_wrong_type`, `generic_implements_missing` | 3 targets | - | `Check.cpp:1695` | T-38, T-30 |
| T-43 | Constraint on an interface's own type parameter | Missing (Planned) | OS2011 | - | - | audit probe | - | - | `ModuleParser.cpp:1335` | T-42 |
| T-44 | Generic interface methods | Missing (by design) | OS2160 | - | - | `bad/iface_method_type_params` | - | - | `Check.cpp:1416` | T-42 |
| T-45 | `Self` type | Incomplete | yes | no | `run/generic_math` | `bad/self_interface_value`, `self_outside` | 3 targets | refused at use, not at declaration | `Check.cpp:1087, 1358` | T-41 |
| T-46 | Built-in constraints `Ordered`, `math.Number`, `Integer`, `Floating` | Incomplete | yes | no | `run/generic_math` | `bad/constraint_float_literal`, `constraint_integer_op`, `constraint_literal`, `struct_lists_number`, `ordered_no_compare` | 3 targets | structs cannot list them (OS2125) | `Check.cpp:9037, 1328, 1479` | T-41 |
| T-47 | Generic structs and classes with methods | Inconsistent | yes | erased, unchecked | `run/class_generic` | `bad/generic_type_arg_count` | 3 targets | - | `Check.cpp:1730`; `src/Parser.cpp:253` | T-30 |
| T-48 | Methods with their own type parameters | Incomplete | yes | no | `run/method_type_params` | none specific | 3 targets | - | `Check.cpp:8696` | T-47 |
| T-49 | `extend` (also across modules, `extend List<T>`) | Incomplete | yes | no | `run/extend_generic`, `extend_local`, `extend_modules` | `bad/extend_generic_with_type`, `extend_enum`, `extend_missing_method`, `extend_duplicate` | 3 targets | not one instance, not enums | `Check.cpp:1400, 1443` | T-47 |
| T-50 | Monomorphization | Incomplete | one copy per type list; nesting deeper than 32 levels is OS2240 (stops in about 0.1 s, also in the language server) | erasure | `run/generics_nested` | `bad/generic_bad_instance`, `generic_deep_recursion` | - | no cap on the total number of instances | `Check.cpp:1690, 2797` | T-30 |
| T-51 | Const generic parameters | Missing (Planned) | gives OS1002, not the documented OS2011 (dead check) | - | - | audit probe | - | - | `ModuleParser.cpp:814` | T-30 |
| T-52 | Variadic functions / generics | Missing | `...` only on `extern "C"` | - | - | `bad/varargs_struct_arg` | - | - | `Check.cpp:8940` | T-30 |
| T-53 | Associated types | Missing | OS1002 | - | - | audit probe | - | - | - | T-43 |
| T-54 | Code chosen by type in generics (`when T == X`) | Incomplete | yes | no | `run/when_type_kinds` | `bad/when_type_outside_generic` | 3 targets | - | `Check.cpp:9101` | T-30 |
| T-55 | Type aliases | Incomplete (native only, 2026-12-09) | `type Name = Existing` at module level, `public`, generic (`type Many<T> = List<T>`); a pure alias (the same type): literals, constructors, cases, `extend`, constraints through it | any unknown name accepted | NT `run/type_alias` (two modules; x64, sim, SI); `tests/lsp` (hover, definition, outline); `tests/fmt/cases/layout` | NT `bad/type_alias_cycle`, `_self`, `_generic_cycle`, `_primitive`, `_in_function` (OS2261), `_unknown`, `_twice`, `_args`, `_arg_count`, `_private`, `_not_new` | native suite | the VM has none; no alias inside a function; no new distinct type (`Meters` vs `Feet`) | `ModuleParser.cpp` (TypeAlias); `Check.cpp` (AliasOf, FindAlias) | U-8 |
| T-56 | Newtypes | Incomplete | one-field struct wrapper only | no | audit probe | audit probe | - | operators not carried over | `Check.cpp` | T-18 |
| T-57 | `is` / `as` on interface values | Inconsistent | yes (`as` gives `S?`) | `is` on kinds; no `as` | `run/interfaces` | `bad/is_never_holds` | 3 targets | native `is` only on interface values | `Check.cpp:5270` | T-38 |
| T-58 | Run-time type information | Missing | `is`/`as`, enum `Name()`, `dynamic.Kind()` | kind checks | - | - | - | no `TypeOf(value)` | `Check.cpp:9917` | T-38 |
| T-59 | Attributes (declared, `@zeroable`) | Incomplete | yes | no | `run/attributes` | `bad/attr_unknown`, `attr_before_statement`, `attr_packed_field`, `json_attr_word` | 3 targets | only declared ones readable | `Check.cpp:3335, 9190` | - |
| T-60 | Equality, Hashing, Ordered, Copying, Text from fields | Incomplete | yes | no | `run/derive_basic`, `derive_map_key` | `bad/derive_field_without`, `hash_of_struct_without_method` | 3 targets | - | `Check.cpp:9170` | C-12 |
| T-61 | Operator methods (`Plus`, `Equals`, `Compare`...) | Incomplete | yes | not testable | `run/operators`, `operators_class` | `bad/operator_missing`, `operator_equals_shape` | 3 targets | no overloading (decision) | `Check.cpp:6431` | T-18 |
| T-62 | `dynamic` values | Incomplete | yes (wrong kind panics) | dynamic by nature; no `DynamicMap` | `run/dynamic_basic` | `bad/dynamic_from_struct`, `dynamic_as_char` | 3 targets | - | `Check.cpp:5204` | - |
| T-63 | SIMD vector types | Experimental | SSE2/NEON | no | `run/simd_float`, `simd_int` | `bad/simd_*` | never on real ARM64/Windows | 16 bytes only | `Check.cpp:7122` | T-1 |
| T-64 | Struct containing itself refused | Incomplete | OS2018 (use `Box`) | n/a | `run/heap_box_tree` | `bad/recursive_struct` | - | - | `Check.cpp` | T-28 |
| T-65 | Function overloading | Missing (decision) | - | - | - | `bad/duplicate_function` | - | defaults and named arguments instead | roadmap "Decisions" | - |
| T-66 | User-defined implicit conversions | Missing (by design) | - | - | - | - | - | - | - | T-8 |
| T-67 | Old type names refused with a hint | Complete | OS2100 | same table and message | `run/type_names`; CLI `type_names` | `bad/old_type_int`, `old_type_str`; CLI `old_type_name` | VM ran | - | `Check.cpp:1105`; `okayscript/TypeNames.hpp` | T-1 |
| C-1 | Scalar constants | Inconsistent | number, bool, char only | any value | `run/const_basic`, `compile_time_const` | `bad/const_assigned`, `const_defined_from_itself`, `local_hides_constant` | 3 targets | no text constants outside const arrays | `Check.cpp:881, 5378` | - |
| C-2 | Constant arrays | Inconsistent | write is OS2022 | write silently allowed | `run/const_arrays`, `const_array_size` | `bad/const_array_write`, `const_array_local`, `const_array_empty` | 3 targets | not inside functions (OS2011) | `ModuleParser.cpp:1854` | C-1 |
| C-3 | Constant folding | Incomplete | yes | not verified | `run/float_const_fold`, `compile_time_shift_count` | `bad/divide_by_zero` | - | - | `Check.cpp:5446` | C-1 |
| C-4 | Array sizes from constants | Incomplete | yes (`meta.Count` too) | `long[A]` has length 0 | `run/m_const_sizes` | `bad/array_size_variable`, `array_size_zero` | - | `SizeOf` needs a `const` in between | `Check.cpp:901` | C-1, T-5 |
| C-5 | Calling functions while compiling | Incomplete | loops, match, enums, List, string, structs, recursion | module files refused | `run/compile_time_table`, `globals_init` | `bad/ct_panic`, `ct_forever`, `ct_global`, `ct_heap_result`, `ct_list_out_of_bounds` | 3 targets | 20,000,000 steps; no classes; no built-in calls (`math.Sqrt`, OS); OS2060 for results needing cleanup | `CompileTime.cpp:35, 111`; `Check.cpp:2969, 3091` | C-1 |
| C-6 | Compile-time errors with a location | Incomplete | OS2020 | n/a | - | audit probe | - | - | `CompileTime.cpp:178` | C-5 |
| C-7 | Static assertions | Incomplete (native only, 2026-12-09) | `const assert(condition, "message")` at module level, in functions and in generics (per instance); constants, `SizeOf`, and calls run by the compile-time evaluator | - | NT `run/const_assert` (x64, sim, SI); `tests/lsp`; `tests/fmt/cases/layout` | NT `bad/const_assert_fails`, `_in_function`, `_generic`, `_no_message`, `_call` (OS2262), `_not_const` (OS2262), `_not_bool` (OS2012), `_message` (OS1002), `_panics` (OS2020), `_two` (two failing checks, both in one report) | native suite | the VM has none; the message is a plain text literal (no interpolation) | `ModuleParser.cpp` (ConstAssertParts); `Check.cpp` (ConstAssert) | C-5 |
| C-8 | `when os/arch/release/debug/panic_hook/object` | Incomplete | only the kept branch is checked | parse error | `run/when_build`, `when_release`, `toplevel_when` | `bad/when_unknown_constant`, `when_unknown_value`, `when_chosen_checked`, `when_branch_syntax`, `when_scoped` | 3 targets | no `-D` build flags; no `import` inside `when` (OS2099) | `ModuleParser.cpp:115, 152, 165` | - |
| C-9 | Code chosen by type while compiling | Incomplete | yes | no | `run/when_type_kinds` | `bad/when_type_outside_generic` | 3 targets | - | `Check.cpp:9101` | T-54 |
| C-10 | Compile-time reflection (`meta.Fields<T>()`, `meta.Cases<E>()`) | Incomplete | yes | no | `run/meta_fields`, `meta_cases` | `bad/meta_fields_of_enum`, `meta_loop_value`, `meta_fields_outside_loop`, `meta_case_get_unguarded` | 3 targets | fields and cases only | `Check.cpp:9819` | T-59 |
| C-11 | `meta.TypeName`, `Count`, `Has`, `Make`, `All` | Incomplete | yes | no | `run/make_from_fields` | `bad/make_from_fields_count`, `vis_meta_make` | 3 targets | - | `Check.cpp:9903` | C-10 |
| C-12 | Library code generation by reflection (json, binary, Fieldwise) | Incomplete | yes | no | `run/json_fields`, `binary_fields`, `fieldwise` | `bad/json_field_kind`, `binary_field_kind`, `fieldwise_mixed` | 3 targets | - | `Check.cpp:9170` | C-10 |
| C-13 | Library compile errors (`meta.Refuse`) | Incomplete | OS2140 | no | - | audit probe | - | - | `Check.cpp:9756` | C-9 |
| C-14 | Reflection over functions and methods | Missing | - | - | - | - | - | attributes on functions unreadable | - | C-10 |
| C-15 | Macros | Missing (by design: no preprocessor) | OS2101 | - | - | audit probe | - | - | - | - |
| C-16 | `comptime` declaration generation | Missing | OS1002 | - | - | audit probe | - | values only | - | C-5 |
| C-17 | Instantiation limit | Complete (native): depth 32 (OS2240) | yes | n/a | - | `bad/generic_deep_recursion` | - | depth only, no total count | `Check.cpp` | T-50 |
| C-18 | Build values (`os`, `arch`) as values | Incomplete | only through `when` | no | `run/when_build` | `bad/when_unknown_constant` | - | `os == "linux"` is OS1002 | `ModuleParser.cpp:152` | C-8 |

## Memory safety and ownership (M), concurrency and async (Q)

Audited 2026-12-08 on main 2877ea1ca. 289 existing tests in these areas pass on linux-x64; 12 key programs also pass on linux-arm64 (simulator) and windows-x64 (stand-ins); `tests/thread_stress.sh` 460 runs, 0 failed. Real Windows and ARM64 runners (`okaycodegen-run`) run every `run/thread_*` program and `panic/thread_panic`; `async_*`, `net_*` and `class_threads` are not on that list. The VM has no ownership system and no threads (values are C++ `shared_ptr`). **Five ways to break safety without `unsafe` and one compiler crash were found (UH-1..UH-5, CRASH-1); they are open security findings under rule 2b and are being fixed on branch `claude/okayscript-safety-holes`.** Probe programs: `scratchpad/audit/memconc/p/` and `q/` (session scratch).

| ID | Feature | Status | Native | VM | Positive tests | Negative tests | Evidence | Known limitations | Source | Depends on |
|---|---|---|---|---|---|---|---|---|---|---|
| M-1 | Single ownership, moves | Complete | yes | n/a | `run/own_moves`, `own_cleanup_order`, `push_literal_reads_own` | `bad/move_in_loop`, `move_out_of_*`, `use_after_move`, `use_after_maybe_move` | sim + SI | VM has no moves | `Check.cpp:4177, 4995` | - |
| M-2 | Conditional moves (drop flags) | Complete | yes | n/a | `run/own_moves` | `bad/use_after_maybe_move`, `do_while_moved` | sim + SI | - | `Lower.cpp:1363` | M-1 |
| M-3 | Destructors, cleanup order | Complete | yes | class destructors only | `run/own_cleanup_order`, `class_basic` | - | sim + SI | - | `Lower.cpp:2793` | M-1 |
| M-4 | `defer` | Complete (native only) | yes | parse error | `run/defer_basic`, `defer_compile_time`, `defer_handles` | `bad/defer_*` (14) | sim + SI | - | `Check.cpp:4051, 4088`; `Lower.cpp:3030` | M-3 |
| M-5 | Explicit copy | Complete | `.Copy()` | n/a | `run/thread_gather` | `bad/mutex_copy_*` | - | no user Copy trait | `okay/collections.okay:169` | M-1 |
| M-6 | Definite assignment | Inconsistent | OS2007 | reads 0 | - | `bad/used_before_set*` | - | - | `Check.cpp:4991, 5937` | - |
| M-7 | Class fields set by the constructor | Complete | yes | n/a | `run/class_fields` | `bad/class_field_unset`, `class_no_zero` | - | nested struct field holding a class not checked | `Lower.cpp` | M-12 |
| M-8 | Read / `ref` / `own` parameters | Complete | yes | n/a | `run/ref_parts`, `ref_locals`, `mutex_param_lent` | `bad/ref_not_a_ref_param`, `ref_read_only_place`, `move_out_of_param` | - | - | `Check.cpp:6837` | M-1 |
| M-9 | Exclusive change (OS2049) | Complete | yes | n/a | `run/ref_parts` | `bad/ref_twice`, `ref_same_field`, `ref_same_item_const`, `ref_same_item_index` | - | dynamic array indices refused conservatively | `Check.cpp:8341, 8386` | M-8 |
| M-10 | Two parts of one value at once | Complete | yes (List items at run time) | n/a | audit probe | run-time panic "the same List item is given twice" | - | no slice-splitting API | `Check.cpp:8341`; design note 98 | M-9 |
| M-11 | `ref` locals and results | Complete | yes | n/a | `run/ref_locals`, `ref_local_scope_loop`, `ref_place_in_place` | `bad/ref_local_*`, `ref_after_change`, `ref_result_local`, `ref_result_read_param` | - | - | `Check.cpp:6875` | M-8 |
| M-12 | Class reference counting | Complete | non-atomic | `shared_ptr` | `run/class_basic`, `class_collections`, `class_deep_chain`, `class_borrow` | `bad/class_own_this`, `class_lend_reach` | sim + SI | threads need `shareable` | `Lower.cpp`; design note 38 | M-1 |
| M-13 | Class busy check | Complete | ref, read, foreach and view/slice arguments | n/a | `run/class_view_args` | `panic/class_busy_call`, `class_busy_foreach`, `class_busy_match`, `class_busy_view_arg` | - | skipped for shareable classes | `Lower.cpp:2737-2762` | M-12 |
| M-14 | View/slice argument from a class field, field freed through an alias | Complete (fixed 2026-12-08): the class object is busy for reading during the call, so replacing or growing the field through another reference panics | yes | n/a | `run/class_view_args` | `panic/class_busy_view_arg`, `class_busy_slice_arg`, `class_busy_slice_grow` | linux-x64; new tests on sim + SI | run-time check, not compile time | `Lower.cpp` (`ViewPlaces`, `LendViews`) | M-13, M-16 |
| M-15 | `weak` fields | Complete (native) | yes | missing | `run/class_weak`, `class_shared_weak` | `bad/class_weak_*` | sim + SI | - | `Check.cpp:7540` | M-12 |
| M-16 | `string_view` view rule (OS2155-2158) | Complete for locals, results, module variables | yes | n/a | `run/view_rule_ok`, `string_eq_view` | `bad/view_*` (25) | - | hole in M-14 | `Check.cpp:5945, 10438-10566` | M-11 |
| M-17 | Slice lifetime and invalidation | Complete for locals | yes | n/a | `run/slice_views` | `bad/slice_after_list_change`, `slice_in_class`, `slice_return_local` | - | M-14; OS2156 wording says "string" for slices | `Check.cpp:10438-10486` | M-16 |
| M-18 | Borrowing lambdas cannot escape (OS2064) | Complete | yes | n/a | `run/class_lambdas` | `bad/closure_*` | - | - | `Check.cpp:6821` | M-8 |
| M-19 | Bounds checks | Inconsistent | panic, exit 70 | reads 0 | - | `panic/index_*`, `list_index`, `slice_index`, `str_*`, `ref_local_bounds`, `global_array_index` | real Win/ARM64 (`index_high`) | - | `Lower.cpp:2220` | - |
| M-20 | Integer overflow checks | Inconsistent | debug panics, `--release` wraps | becomes a float | - | `panic/*_overflow*`, `min_divided_by_minus_one` | real Win/ARM64 | release wraps silently | `Lower.cpp:3593, 3658, 3748` | - |
| M-21 | Wrapping operators | Complete (native) | yes | missing | `run/wrapping_ops` | `bad/wrapping_*` | - | - | `Check.cpp` | M-20 |
| M-22 | Checked/saturating arithmetic, checked narrowing | Incomplete (native only, 2026-12-09) | T-13 and T-14; `math.Narrow<To>(x) -> To?` between any two integer types | - | NT `run/checked_math` | NT `bad/narrow_float`, `narrow_no_type`, `narrow_to_float` | native suite | `as` still keeps low bits silently; no checked float to integer conversion; the VM has none | `okay/math.okay` (NarrowFrom) | M-20 |
| M-23 | Division by zero, shift past width | Inconsistent | panic | 0 | - | `panic/division_by_zero`, `shift_past_width` | - | - | `Lower.cpp:3658` | - |
| M-24 | Null safety (class refs never null, `C?`) | Complete (native) | yes | `null` | `run/optional_sugar`, `class_weak` | audit probe (OS2002) | - | raw `ptr` may be null in `unsafe` | - | M-12 |
| M-25 | Null check on C pointers into export lists | Complete (native) | yes | n/a | - | `panic/export_list_null*` | - | list/slice parameters only | - | M-27 |
| M-26 | `unsafe` gates (OS2009) | Complete (native) | yes | missing | `run/pointers`, `pointer_arith`, `pointer_struct`, `array_pointer`, `float_bits_unsafe` | `bad/unsafe_call`, `cfunc_needs_unsafe`, `cfunc_cast_needs_unsafe`, `cleanup_at_needs_unsafe`, `pointer_slice_safe` | - | no `--deny-unsafe`, no `volatile` | `Check.cpp:2767, 4968` | - |
| M-27 | Raw pointers | Complete (trusted by design) | yes | missing | `run/pointers`, `pointer_arith` | - | - | nothing checked; no debug allocator | - | M-26 |
| M-28 | Stack overflow detection | Experimental | linux-x64 panic; ARM64/Windows crash with no message | call-depth budget | - | `panic/stack_overflow`, `stack_overflow_thread` (linux-x64 only) | - | no stack probing | `Lower.cpp:604`; `okay/core.okay:1421` | - |
| M-29 | 1 MiB per-local limit (OS2021) | Complete | yes | n/a | - | audit probe | - | - | `Check.cpp:978` | M-28 |
| M-30 | Heap allocator | Complete (one global) | yes | n/a | `run/heap_box_tree`, `simd_memory` | - | sim + SI | spin-locked; out of memory panics | `okay/mem.okay:86-176` | - |
| M-31 | `Box<T>` | Complete | yes | n/a | `run/heap_box_tree` | OS2082 for `Box<C>` across threads | - | - | `okay/mem.okay:227-260` | M-30 |
| M-32 | Allocators as values, arenas | Missing (Planned) | - | - | - | - | - | - | - | M-30 |
| M-33 | Fallible allocation | Missing | - | - | - | - | - | - | - | M-30 |
| M-34 | Debug/poison allocator, run-time checking mode | Missing (Planned) | - | - | - | - | - | nothing would catch UH-1..UH-3 | - | M-30 |
| M-35 | Leak report for class cycles | Complete (native, classes only) | yes | cycles leak silently | `run/class_leak_sites`, `class_cycles` | - | - | - | `Lower.cpp:2238, 2464` | M-12 |
| M-36 | `LiveBlocks()` / `LiveObjects()` | Complete | yes | n/a | `run/own_moves` | - | - | - | `okay/mem.okay:221, 271` | M-30 |
| M-37 | No class/cleanup module variables in threaded programs | Complete | yes | globals | `run/class_module_var` | `bad/global_needs_cleanup`, `global_class_threads`, `global_class_not_optional` | - | - | `Check.cpp:3053` | Q-14 |
| M-38 | Top-level variables hidden from functions (OS2112) | Inconsistent | yes | visible | - | audit probe | - | documented difference | - | - |
| M-39 | Memory model for plain data | Incomplete | checker + C11 atomics | n/a | - | - | - | the UH-3..UH-5 holes are closed; no written model | `Check.cpp:7498-7604` | Q-* |
| M-40 | Compiler sanitizer/fuzz evidence | Incomplete | ASan/UBSan build and fuzzer exist | - | - | `tests/fuzz/regress.sh` (26 of 26 pass again) | - | fuzzing and sanitizer builds not in CI | `tests/fuzz/regress.sh` | - |
| Q-1 | `spawn`, `Join` | Complete (native) | yes | no threads | `run/thread_own_values`, `thread_thread_results`, `thread_many_threads`, `thread_spawn_lambda`, `toplevel_threads` | `bad/thread_spawn_*` | real Win/ARM64 | no spawn of methods or stored function values | `Check.cpp:7736-7772`; `okay/thread.okay:64-130` | M-1 |
| Q-2 | Dropped handle joins | Complete | yes | n/a | `run/thread_join_on_end` | - | real Win/ARM64 | `Detach` is unsafe | `okay/thread.okay:515` | Q-1 |
| Q-3 | Transferable check | Complete | yes, interfaces too: an interface value may cross only if every implementing type may (OS2082) | n/a | `run/thread_own_values`, `thread_iface_values` | `bad/thread_*`, `class_spawn_plain`, `class_channel_plain`, `thread_iface_spawn`, `thread_iface_struct_class`, `thread_iface_channel`, `thread_iface_gather`, `thread_iface_late` | - | - | `Check.cpp:7520-7604` | Q-1 |
| Q-4 | Shareable check | Complete | yes, interfaces too (OS2083) | n/a | `run/thread_shared_list`, `m_shared_state` | `bad/class_shared_plain`, `thread_iface_shared` | - | `Shared<List<I>>` refused by the view rule even when safe | `Check.cpp:7524, 7633` | Q-3 |
| Q-5 | No borrow to a thread (OS2081) | Complete | yes | n/a | `run/mutex_param_lent` | `bad/thread_spawn_mutex_param` | - | - | `Check.cpp:7736` | Q-1 |
| Q-6 | Race walk on module variables (OS2084) | Complete (fixed 2026-12-08) | direct calls, function values, interface calls (every implementer), destructors of thread variables and temporaries | n/a | `run/thread_race_allowed` | `bad/async_global_race`, `thread_race_*`, `thread_race_iface`, `thread_race_destructor`, `thread_race_destructor_list` | - | `unsafe` trusted | `Check.cpp:7979-8030` | Q-1 |
| Q-7 | `threadlocal` | Complete (executables) | yes | missing | `run/thread_threadlocal_basic` | `bad/thread_threadlocal_const`, `thread_threadlocal_string`, `big_threadlocal` | real Win/ARM64 | no values needing cleanup | `Check.cpp:3043` | Q-1 |
| Q-8 | `Atomic<T>`, orders, `Fence` | Complete | yes; a constant wrong order is a compile error (OS2086) | missing | `run/thread_atomic_*`, `thread_flag_handoff` | `bad/atomic_order_const`, `atomic_order_store_const` | real Win/ARM64 | read-modify-write always SeqCst | `okay/sync.okay:23-113` | Q-1 |
| Q-9 | `Mutex<T>`, `Guard` | Complete in the normal case | yes | missing | `run/thread_mutex_*`, `mutex_param_lent` | `bad/mutex_copy_*`, OS2088 | real Win/ARM64 | no try/timed/read-write/recursive locks | `okay/sync.okay:158-200`; `Check.cpp:876` | Q-3 |
| Q-10 | Guard from a temporary Mutex | Complete (fixed 2026-12-08): refused, OS2088 | yes | n/a | `run/guard_scoped_replace` | `bad/guard_temp_mutex`, `guard_class_mutex` | - | - | `Check.cpp` | Q-9 |
| Q-11 | Guard kept while its Mutex is replaced | Complete (fixed 2026-12-08): replacing, moving or lending the Mutex while a Guard lives is refused, OS2088 | yes | n/a | `run/guard_scoped_replace` | `bad/guard_mutex_replaced`, `guard_mutex_lent`, `guard_module_mutex_replaced` | - | stricter than needed: tied to whole variables | `Check.cpp` | Q-9 |
| Q-12 | `shareable class` | Complete | yes | missing | `run/class_threads`, `class_shared_weak` | `bad/class_shareable_*`, `class_threads_race` | sim + SI only | - | `Check.cpp:3329, 5044` | M-12 |
| Q-13 | `Channel<T>` | Complete | yes | missing | `run/thread_channel_pipeline`, `thread_channel_stages`, `thread_async_echo` | `bad/class_channel_plain` | real Win/ARM64 | no try/select/timeouts/unbounded | `okay/sync.okay:206-270` | Q-3 |
| Q-14 | `Shared<T>` | Complete | yes | missing | `run/thread_shared_list`, `m_shared_state` | OS2006 | real Win/ARM64 | - | `okay/sync.okay:293-305` | Q-12 |
| Q-15 | Structured threads (`Gather`, `Each`, `Scope`) | Complete | yes | missing | `run/thread_gather`, `thread_scope_borrow`, `thread_scope_stress`, `thread_parallel_sum`, `thread_parallel_histogram` | `bad/thread_*` OS2170-2175 | real Win/ARM64 | each task a new OS thread | `Check.cpp:8706-8803`; `okay/thread.okay:226-400` | Q-4 |
| Q-16 | Thread pool / jobs | Missing | - | - | - | - | - | - | - | Q-15 |
| Q-17 | Condvar, Once, WaitGroup, Barrier, Semaphore, RwLock | Missing | internal only | - | - | - | - | - | `okay/sync.okay:144` | Q-9 |
| Q-18 | Panic in a thread ends the process | Complete | yes | n/a | - | `panic/thread_panic`, `thread_gather_panic` | real Win/ARM64 | not catchable | - | Q-1 |
| Q-19 | Thread stress | Complete (linux-x64) | yes | n/a | `tests/thread_stress.sh` | - | not in CI | simulator uses seeded switching | `tests/thread_stress.sh` | Q-1 |
| Q-20 | Race checking inside `unsafe` | Missing (by design) | trusted | - | - | - | - | - | - | Q-6 |
| Q-21 | `async` / `await` / `Task` | Complete (linux-x64); Experimental elsewhere | yes | own scheduler, different semantics | `run/async_basic`, `async_tasks`, `async_values`, `async_errors`; CLI `async_*` | `bad/async_*` (18) | sim + SI only | no `await` inside larger expressions (OS2203); no async methods or lambdas | `Check.cpp:7829-7880`; `okay/async.okay` | Q-3 |
| Q-22 | Async arguments and results Transferable | Complete | yes | n/a | `run/async_values` | `bad/async_ref_param`, `async_view_param`, `async_borrow_param`, `async_class_result` | - | - | `Check.cpp:7829-7848` | Q-3 |
| Q-23 | Async errors | Complete | yes | yes | `run/async_errors` | `bad/async_error_discarded`, `async_error_ignored`, `async_try_call` | - | - | `Check.cpp:7860` | Q-21 |
| Q-24 | Executor (worker pool) | Complete (Linux) | yes | single thread | `run/async_tasks` | - | sim + SI | - | `okay/async.okay:200-350` | Q-21 |
| Q-25 | Timers (`async.Delay`) | Complete | yes | yes | `run/async_basic`; CLI `async_events` | - | - | - | `okay/async.okay:129` | Q-24 |
| Q-26 | Task cancellation | Missing | - | - | - | - | - | - | - | Q-21 |
| Q-27 | Task timeouts, WhenAll/WhenAny/select | Missing | - | - | - | - | - | - | - | Q-21 |
| Q-28 | Structured async scope | Missing | - | - | - | - | - | - | - | Q-15, Q-21 |
| Q-29 | Async sockets | Complete (linux-x64); Experimental Windows | yes | missing | `run/async_net`, `net_*` | - | SI only | no async UDP, no IOCP | `okay/net.okay:684-839, 1367-1472` | Q-24 |
| Q-30 | Async files and processes | Complete (blocking pool) | yes | missing | `run/async_files`, `async_process` | - | sim + SI | not real async I/O | `okay/async.okay:139-175` | Q-24 |
| Q-31 | io_uring / IOCP | Missing (Planned) | - | - | - | - | - | - | - | Q-29 |
| Q-32 | `net.Poller` | Complete | yes | missing | `run/net_poller` | - | - | - | `okay/net.okay:1006-1124` | - |
| Q-33 | Threads in objects / shared runtime from C++ threads | Experimental | per wiki | n/a | interop tests (not run in this audit) | OS2087 | ARM64 objects unverified | async threads never stopped in objects | `Check.cpp` OS2087 | Q-1 |
| Q-34 | VM threads | Missing (by design) | n/a | `spawn` not a word; `import okay.thread` silently accepted | - | - | - | - | - | - |
| Q-35 | Thread stacks and guard pages | Complete (Linux) | 1 MiB + guard | n/a | `panic/stack_overflow_thread` | - | - | - | `okay/thread.okay:108-130` | M-28 |
| Q-36 | Thread-safe heap | Complete | spin lock | n/a | `run/thread_mutex_list` | - | real Win/ARM64 | spins | `okay/mem.okay:74-158` | M-30 |
| Q-37 | Shareable class + weak across threads | Complete | yes | n/a | `run/class_shared_weak` | `bad/class_shareable_weak_plain` | sim + SI | - | `Check.cpp:7540` | Q-12 |
| Q-38 | Gather results Transferable (OS2175) | Complete | yes | n/a | `run/thread_gather` | `bad/thread_*` OS2175 | - | - | `Check.cpp:8796` | Q-15 |

## Systems programming (Y), native interoperability (I), platforms (P)

Audited 2026-12-08 on main 2877ea1ca. Real-platform evidence is CI's `okaycodegen-run` workflow (CGR) on main, run 48141198434: green on build, windows (windows-latest: 44 programs, 86 interop programs, `okayscript.exe` itself, a cdb session through the PDB) and arm64 (ubuntu-24.04-arm: 47 programs, 103 interop programs). SI = windows-x64 build run on Linux through the kernel32 stand-ins; sim = our own AArch64 simulator. The full native exit test (`okayscript/native/tests/run_tests.sh`: 690 run files, 1328 bad files) is not run by any CI job.

| ID | Feature | Status | Native | VM | Positive tests | Negative tests | Real-platform evidence | Known limitations | Source | Depends on |
|---|---|---|---|---|---|---|---|---|---|---|
| Y-1 | Raw pointers `ptr<T>`, `&x`, `*p`, `p[i]` | Complete (x64); Experimental elsewhere | yes | no: `unsafe {` is a parse error | `tests/run/float_bits_unsafe`, wiki Memory-Management examples | `bad/needs_unsafe`, `bad/cleanup_at_needs_unsafe` (OS2009) | indirect on Windows/ARM64 (the standard library) | no `null` keyword (`0 as ptr<T>`) | `native/src/Check.cpp:4968` | - |
| Y-2 | Pointer arithmetic and casts | Complete natively (x64, sim, SI), 2026-12-09; Experimental on real Windows and ARM64 (not run there); not in the VM | `p+n`, `p-n`, casts, `q - p` (elements, a `long`), `== != < <= > >=` on one pointer type (the comparisons were there before the audit said not; now tested) | no | NT `run/pointer_gaps` (x64, sim, SI) | NT `bad/ptr_diff_types`, `ptr_diff_safe`, `ptr_compare_types`, `ptr_plus_ptr`, `ptr_int_minus_ptr` | native suite | `q - p` is not run at compile time; no comparison with a literal 0 (cast to `unsigned long`) | `Check.cpp`; `Lower.cpp` (kPtrDiff) | Y-1 |
| Y-3 | `ptr<void>` / opaque pointer | Complete natively (x64, sim, SI), 2026-12-09; Experimental on real Windows and ARM64 (not run there); not in the VM | `ptr<void>`: fields, parameters, results, comparisons, casts to and from `ptr<T>` in `unsafe`; no `*p`, `p[i]`, slice or arithmetic (OS2263) | no | NT `run/pointer_gaps` (x64, sim, SI) | NT `bad/void_ptr_deref`, `_index`, `_slice`, `_add`, `_add_assign`, `_diff` (OS2263), `_implicit`, `_to_typed` (OS2002), `_safe` (OS2009), `bad/void_value` | native suite | the library still uses `ptr<unsigned char>` for raw memory; in `extern "C"` and `export "C"` signatures it compiles to an object (tried by hand), not linked with a C compiler's code | `Check.cpp` (NotThroughVoid) | Y-1 |
| Y-4 | `unsafe` blocks and `unsafe function` | Complete (x64) | yes | no (parse error) | run tests | `bad/unsafe_call`, `bad/needs_unsafe`, `bad/cfunc_needs_unsafe` | through the standard library | no `--deny-unsafe` | `Check.cpp:4968, 2767` | - |
| Y-5 | Inline assembly | Missing | OS2001 | no | - | - | - | - | - | - |
| Y-6 | CPU intrinsics (cpuid, rdtsc, prefetch, crc32, pause) | Missing | only `SpinHint` and okay.sync's atomics | no | - | - | - | `okay.arch` Planned | - | - |
| Y-7 | Bit operators and checked shifts | Complete (x64); Experimental elsewhere | yes; shift past width panics | yes (basic) | audit probe | shift panic, exit 70 | not checked on ARM64/Windows hardware | - | `Lower.cpp` | - |
| Y-8 | Bit-count intrinsics (popcount, clz, ctz, rotate, byteswap) | Incomplete (native only, 2026-12-09; x64, sim, SI: not run on real Windows or ARM64) | `math.CountOnes`, `LeadingZeros`, `TrailingZeros`, `RotateLeft`, `RotateRight`, `SwapBytes`, every integer width; ARM64 `cnt`/`clz`/`rbit`/`rev`/`ror`; x86-64 `bsr`/`bsf`/`bswap`/`rol`/`ror` and a branch-free count of ones (no `popcnt`: not in the x86-64 baseline); folded for constants and at compile time | no | NT `run/bit_functions` (3,207 lines against exact values), `run/bit_functions_mixed` (counts written in the program, many values alive, loops, `math.Integer` generics); both also `--release` and `--no-opt` on x64, sim and SI by hand | NT `bad/bit_function_float`, `_count_float`, `_args`, `_bool`, `_rotate_one` | native suite | no `popcnt`/`lzcnt`/`tzcnt` behind a CPU feature switch; 8 and 16 bit rotates are shifts; no bit reverse | `Check.cpp` (MathIntrinsic); `Lower.cpp` (BitFunction); `tools/okaycodegen` (Op::Bit) | - |
| Y-9 | SIMD types (10 types, 16 bytes) | Experimental | SSE2 / NEON | no | `tests/run/simd_float`, `simd_int`, `simd_memory` (x64, sim, SI) | `bad/simd_*` (16), `bad/bit_not_vector` | never run on real ARM64 or Windows | no 256-bit types; `print(v)` refused | `Check.cpp:7129`; `tools/okaycodegen/x64/vector.cpp`, `arm64/vector.cpp` | - |
| Y-10 | `@packed` structs | Complete (x64); Experimental elsewhere | yes | no | audit probe | `bad/attr_packed_field` | - | cannot hold okay.sync values | `Check.cpp:9189-9200` | - |
| Y-11 | `@align(n)`, 1..16 | Complete (x64); Experimental elsewhere | yes | no | audit probe | `bad/attr_align_value` (OS2130) | - | at most 16 | `Check.cpp:9189` | - |
| Y-12 | `@c_layout` | Missing (Planned; default layout is C's) | - | - | - | - | - | no explicit opt-in | wiki Language-Reference | - |
| Y-13 | `volatile` / memory-mapped I/O | Missing | OS1002 | no | - | audit probe | - | - | - | Y-1 |
| Y-14 | Sections, linker control, symbol visibility | Missing | OS2130 | no | - | audit probe | - | `--map` exists only | `ModuleParser.cpp:920-956` | - |
| Y-15 | Custom entry point | Missing | `_start` fixed | no | - | - | - | no `--entry`, no naked functions | `okay/core.okay` | - |
| Y-16 | `--freestanding` / no-OS builds | Experimental (native, design note 123, branch `claude/okayscript-more`) | `--freestanding --entry NAME`: no OS layer, start code with no system call, calls that need the OS refused (OS2241), `SetPanicHandler` | yes | - | `bad/freestanding_*`, `freestanding/run_freestanding.sh` | - | linux-x64 and linux-arm64 only; no heap; not run on real hardware | `Driver.cpp`, `SharedRuntime.cpp`, `obj/elf.hpp` | Y-14, Y-15 |
| Y-17 | Static executables, no C runtime | Complete | ELF static; PE kernel32 only | n/a | `check_exe`, `check_pe` | - | CGR Windows and ARM64 | - | `tools/okaycodegen/link/link.cpp`, `x64/windows_pe.cpp` | - |
| Y-18 | Static libraries (`.a`/`.lib`) | Missing | `.o` only | n/a | - | - | - | - | `Driver.cpp:83-88` | I-9 |
| Y-19 | Shared libraries | Incomplete | PIC objects; `.so` made by `g++ -shared` | n/a | audit probe (libabi2.so ran) | - | no DLL or ARM64 `.so` run | no `--emit shared` | design note 42 | I-9 |
| Y-20 | Startup and exit codes | Complete | Linux low 8 bits; Windows full value | yes | `tests/run/exit_code`, `exit_via_syscall`, `main_void_exit` | - | CGR Windows and ARM64 | no exit hooks | `okay/os.okay:59` | - |
| Y-21 | Command-line arguments | Complete | `os.Args`; Windows `GetCommandLineW` split | command line only | `tests/run/toplevel_args`, `os_cmdline` | `bad/process_args_on_windows` (OS2031) | CGR Windows | - | `okay/os.okay:17`, `okay/os/cmdline.okay` | - |
| Y-22 | Environment variables | Incomplete | `Env`, `EnvList` | no | audit probe | - | through os programs | no SetEnv / UnsetEnv | `okay/os.okay:30-36` | - |
| Y-23 | Signals (user handlers), Ctrl+C | Missing | internal only (stack overflow) | no | - | - | - | - | `okay/core.okay:1420-1467`, `Target.cpp:67-69` | - |
| Y-24 | Memory-mapped files | Missing | heap only | no | - | - | - | no MapViewOfFile | `okay/mem.okay` | Y-25 |
| Y-25 | Raw syscalls `sys.Syscall0-6` | Complete (x64); Incomplete (ARM64 table only, Windows 11 calls) | yes | no | `tests/run/syscall_direct`, `os_calls` (x64, sim, SI) | `bad/target_arm64_open`, `target_arm64_computed`, `target_unknown_number`, `target_windows_close`, `openat_on_windows` | CGR Windows and ARM64 | ARM64 number must be known at compile time | `Target.cpp:27-80`, `Check.cpp:5354-5372` | - |
| Y-26 | Heap primitives (`mem.Alloc/Free/Realloc/CopyBytes`) | Complete (x64) | yes | no | audit probe | needs-unsafe tests | indirect | one global allocator; no allocator values | `okay/mem.okay:86-193` | Y-1 |
| Y-27 | Files (`okay.fs`) | Incomplete | read, write, append, stat, folders, rename, list | command line only | `tests/run/fs_files` (3 targets) | - | CGR Windows and ARM64 | no seek, permissions, symlinks, Windows long paths | `okay/fs.okay:16-300` | - |
| Y-28 | Processes (`okay.process`, `os.Run`) | Complete | Start, pipes, Wait, Kill, async | no | `tests/run/os_process`, `async_process` | - | CGR Windows and ARM64 | - | `okay/process.okay:35-152` | - |
| Y-29 | Sockets (`okay.net`) | Experimental | TCP, UDP, poller, DNS | no | `tests/run/net_*` (x64, sim, SI) | - | objects only on real Windows; no net program in `target_programs.sh` | - | `okay/net.okay`, `okay/net/{linux,windows}.okay` | Y-25 |
| Y-30 | Stack overflow reported as a panic | Inconsistent across targets | x64 panic (70); ARM64 SIGSEGV; Windows system exception | n/a | panic test (linux-x64 only) | - | - | - | `okay/core.okay:1420` | Y-23 |
| Y-31 | Atomics, threads, thread-locals | Complete | yes | no | 16 `thread_*` programs | `bad/thread_shared_ptr` | CGR Windows and ARM64 | weak ordering not stress-tested on hardware | `okay/sync.okay`, `okay/thread.okay` | - |
| Y-32 | `when os/arch/release/debug` | Complete | yes | no | `tests/run/when_build`, `toplevel_when`, `when_release` | - | built per target | - | `Check.cpp` | - |
| I-1 | `export "C"` functions in objects | Complete | yes | no | `interop/abi`, `c_self`, `export_list` | `bad/export_on_struct`, `export_generic`, `export_str_param`, `func_value_export_c`, `err_export_c` | CGR Windows and ARM64 | no generic, `ref`/slice results, `string_view` | `Check.cpp:2055-2109` | I-9 |
| I-2 | `export "C"` in ARM64/Windows programs | Missing (refused, OS2040) | refused | - | - | `bad/export_on_arm64`, `export_in_windows_exe` | - | - | `Check.cpp:2060` | - |
| I-3 | `extern "C"` in objects | Complete | yes | no | `interop/cfunc`, `ctable`, `varargs` | `bad/extern_not_c`, `err_cfunc_throws` | CGR Windows and ARM64 | - | `Check.cpp:2109` | I-9 |
| I-4 | `extern "C"` in programs (libc, system libraries) | Missing (OS2040 on every target) | refused | - | - | `bad/extern_in_executable` | - | a Linux program cannot call any C library | `Check.cpp:2055` | Y-17 |
| I-5 | Struct pass/return, System V | Complete | yes | - | `interop/abi` | `bad/cfunc_struct_param`, `class_c_boundary` | x64 host | - | `Lower.cpp:182` | I-1 |
| I-6 | Struct pass/return, Win64 | Complete (objects) | yes | - | audit probe (SI + `ms_abi`) | same | CGR Windows `abi`, `export_list` | MSVC link.exe never tried | `Lower.cpp:138` | I-1 |
| I-7 | Struct pass/return, AAPCS64 | Complete (objects) | yes | - | `interop/abi`, `c_self` | same | CGR ARM64 103/103 | - | `Lower.cpp:274` | I-1 |
| I-8 | Varargs C calls | Complete (calls only) | yes | - | `interop/varargs` | `bad/varargs_not_extern`, `varargs_struct_arg`, `varargs_too_few` | CGR Windows and ARM64 | OkayScript functions cannot take `...` | `Check.cpp:7042` | I-3 |
| I-9 | `--emit obj` (ELF x64, ELF AArch64, COFF) | Complete | yes | - | audit probe | - | CGR real links (MinGW, g++ ARM64) | objects carry no debug info | `Driver.cpp:83, 325-336` | - |
| I-10 | C function pointers, callbacks C to OkayScript | Complete for scalars | yes | - | `interop/cfunc` | `bad/cfunc_from_plain`, `cfunc_cast_small_int`, `cfunc_cast_needs_unsafe`, `cfunc_needs_unsafe` | CGR Windows and ARM64 | no structs in signatures; no closures | `Check.cpp:2767` | I-1 |
| I-11 | COM-style tables (`mem.TableSlot`) | Complete (objects) | yes | - | `interop/ctable` | - | CGR Windows | no typed interfaces or IIDs | `okay/mem.okay:215` | I-10 |
| I-12 | Dynamic loading (`okay.dylib`) | Inconsistent across targets | Windows programs and objects; refused in Linux programs | no | `tests/run/dylib_windows` (SI), `interop/plugin` | `bad/dylib_linux_program`, `dylib_arm64_program` | CGR Windows | no typed `Symbol<T>` | `okay/dylib.okay:1-60` | I-4 |
| I-13 | `export "C"` lists (OS2180, OS2181) | Complete | yes | - | `interop/export_list` | `bad/export_list_*` (9 files) | CGR Windows and ARM64 | no `string_view` parameters | `Check.cpp:2129-2138` | I-1 |
| I-14 | One C name defined twice (OS2042) | Complete | yes | - | - | `bad/c_name_twice` | - | - | `Check.cpp` | I-1 |
| I-15 | C++ exceptions through OkayScript frames | Complete | yes | - | `interop/throw_through` | - | CGR Windows and ARM64 | - | `tools/okaycodegen/obj/eh_frame.cpp`, `coff.cpp:182-204` | I-9 |
| I-16 | Panics inside a host (`--panic-hook`) | Incomplete | report, then exit 70 | - | `interop/panic_hook`, `panic_in_host`, `panic_thread_obj` | - | CGR Windows | not recoverable; no stack trace in objects | `Driver.cpp` | I-9 |
| I-17 | One shared runtime for several objects | Complete (objects) | yes | - | `interop/shared_runtime`, `threads_rt` | `Driver.cpp:525-527` usage errors | CGR Windows | - | `SharedRuntime.cpp` | I-9 |
| I-18 | C header generation | Missing | - | - | - | - | - | headers written by hand | - | I-1 |
| I-19 | Reading C headers | Missing | - | - | - | - | - | `extern` written by hand | - | I-3 |
| I-20 | Text across the C boundary | Incomplete | pointer + length | - | `interop/float_text`, `strtod_prefix` | - | - | literals not 0-terminated; no C-string literal | wiki Native-Library-Interoperability | I-3 |
| I-21 | Linking with C++ through C boundaries (engine ports) | Complete | about 66 `*_compare` programs | - | `tests/okayscript_compare/interop/*.cpp` | - | CGR Windows 86, ARM64 103; windows-tests green | - | `cmake/OkayScriptSystems.cmake` | I-9 |
| I-22 | Engine use of OkayScript objects on MSVC, Android, iOS, macOS, Web | Missing | off there | - | - | - | - | C++ fallback used | `cmake/OkayScriptSystems.cmake:38-62` | P-8 |
| P-1 | linux-x64 programs | Complete | yes | yes | local run tests | 1328 bad files (local) | x64 host; full exit test not in CI | - | `Target.cpp` | - |
| P-2 | linux-arm64 programs | Experimental | yes | n/a | sim | `bad/target_arm64_*` | CGR ARM64: 47 programs | SIMD, net, dylib not on hardware; `--asm` empty; stack overflow SIGSEGV | `Target.cpp`, `tools/okaycodegen/arm64/*` | - |
| P-3 | windows-x64 programs (PE32+, kernel32 only) | Experimental | yes | n/a | SI | `bad/target_windows_close`, `openat_on_windows` | CGR Windows: 44 programs, 86 interop | console code page; paths over 260; SIMD and net not on real Windows | `WindowsOs.cpp`, `kernel32_standins.okay`, `x64/windows_pe.cpp` | - |
| P-4 | Windows stand-ins (test method) | Complete as a test tool | - | - | every run test on SI | - | - | not Windows | `kernel32_standins.okay` | - |
| P-5 | windows-arm64 | Missing | unknown target | - | - | - | - | no ARM64 COFF/PE | `Target.hpp:19` | - |
| P-6 | macOS (Mach-O) | Missing (parked, rule 14) | - | - | - | - | - | - | - | - |
| P-7 | iOS | Missing | - | engine VM build only | - | - | - | - | - | P-6 |
| P-8 | Android | Incomplete | ARM64 objects follow AAPCS64, avoid x18; no target | engine VM | - | - | no Android `.so` linked or run | - | - | P-2 |
| P-9 | WebAssembly | Missing | - | - | - | - | - | - | - | - |
| P-10 | VM platforms | Experimental | - | portable C++ | ctest `okayscript_next` | - | Linux CI (last green 2026-12-07); windows-tests green | Android/iOS/Web not verified | `okayscript/src/*` | - |
| P-11 | Cross-compiling (Linux host to ARM64/Windows) | Complete for building | yes | - | audit probe (3 targets) | - | binaries ran on real runners | `HostTarget()` knows only Windows / not Windows | `Target.hpp:26-32` | - |
| P-12 | Compiler on Windows (`okayscript.exe`, MinGW) | Experimental | build, run, `--release`, debug | - | - | - | CGR Windows: hello, primes, cdb | only that example checked | `build.sh --windows` | P-3 |
| P-13 | Compiler on a Linux ARM64 host | Missing (never built) | - | - | - | - | - | default target would be linux-x64 | `Target.hpp:26` | - |
| P-14 | DWARF in Linux executables | Complete | x64 and ARM64 | - | `check_dwarf` | - | gdb via `okayscript debug` | no DWARF in objects | `obj/elf.cpp:560-570`, `obj/debug_info.cpp` | - |
| P-15 | PDB for Windows executables | Complete | yes | - | `check_pdb` | - | CGR Windows cdb (breakpoint, locals, stack) | no CodeView in objects | `obj/pdb.cpp` | P-3 |
| P-16 | Unwind tables (`.eh_frame`, `.pdata`) | Complete | yes | - | `check_pe` | - | cdb stack walk | wiki wrongly says programs have no `.pdata` | `x64/windows_pe.cpp:544-770` | - |
| P-17 | `--asm` listing | Incomplete | x64 only; ARM64 prints nothing, exit 0 | - | - | - | - | silent empty output | `Driver.cpp` | - |

## Standard library (L)

Audited 2026-12-08 on main 2877ea1ca. Native: `okayscript/okay/*.okay` (about 15.9k lines) plus the query adaptors in the compiler. VM: `okayscript/include/okayscript/CoreBuiltins.hpp`, installed by `okayscript/src/Stdlib.cpp` (float32 numbers, snake_case free functions plus C#-shaped methods). Real Windows/ARM64 evidence exists only for the `target_programs.sh` set (float printing, os_cmdline, os_clock, fs_files, os_process, thread_*, dylib_windows); net, json, async, text and math ran only on the stand-ins and the simulator. Full native suite on linux-x64: 335 run, 74 panic, 651 bad, 0 failed. VM C++ tests: 41 + 105 + 563 + 81 + 59 checks, 0 failures. `run_math.sh --quick`: 62 functions pass.

| ID | Feature | Status | Native | VM | Positive tests | Negative tests | Evidence | Known limitations | Source | Depends on |
|---|---|---|---|---|---|---|---|---|---|---|
| L-1 | print to stdout | Inconsistent | `print(x)`, one argument | `print`, `println`, `write`, several arguments | `run/hello`, `print_text`, `large_output`; CLI `hello` | `bad/interp_not_text` | real Win/ARM64 | - | `core.okay:1627`; `src/Stdlib.cpp:66` | - |
| L-2 | stderr output | Experimental | `io.PrintError(x)` (design note 118), `io.Stderr()` Writer, `os.Write(2, s)` | none | `commands.sh` "io.PrintError" (3 targets) | `bad/interp_not_text` (shared print rules) | linux-x64; ARM64 simulator; Windows stand-ins | not run on real Windows/ARM64 | `okay/io.okay` | L-1 |
| L-3 | stdin reading | Experimental | `io.Stdin()` Reader: `ReadLine`, `ReadAll` (no `/dev/stdin`; `GetStdHandle` on Windows) | `input()` | `commands.sh` "io.Stdin lines", "io.Stdin ReadAll" (3 targets) | `commands.sh` "io.Stdin empty" (3 targets), "io.Stdin closed" (IoError NotOpen; linux-x64 and the stand-ins) | linux-x64; ARM64 simulator; Windows stand-ins | not run on real Windows/ARM64 | `okay/io.okay` | L-20 |
| L-4 | Exit code | Inconsistent | `os.Exit`, `main` return/throw | `exit(n)` (0..255) | `run/exit_code`, `main_throws*`; CLI | CLI `exit_clamp` | real Win/ARM64 | - | `os.okay:59`; `Stdlib.cpp:91` | - |
| L-5 | Command-line arguments | Inconsistent | `os.Args()` | global `args` | `run/toplevel_args`, `os_cmdline`; CLI `main_args` | `bad/process_args_on_windows` | real Win | different shapes | `os.okay:17` | - |
| L-6 | Argument parsing (flags) | Missing | - | - | - | - | - | - | `os/cmdline.okay` splits only | L-5 |
| L-7 | Windows command-line quoting | Complete (native only) | `cmdline.Split`, `Join` | - | `run/os_cmdline` | edge cases inside | real Win | - | `os/cmdline.okay:21` | - |
| L-8 | Environment read | Inconsistent | `os.Env`, `EnvList` | `env(name, default)` | `run/os_calls`; CLI `system` | unset variable | real Win (read); stand-ins and simulator (`os.SetEnv`, `UnsetEnv`, `run/os_env_change`, design note 119.1) | VM has no SetEnv | `os.okay:30,36`; `Stdlib.cpp:172` | - |
| L-9 | Monotonic clock | Inconsistent | `os.MonotonicNs()` | `clock()` float32 seconds | `run/os_clock`; VT lib_time | - | real Win/ARM64 | VM loses precision after hours | `os.okay:41` | - |
| L-10 | Wall clock | Inconsistent | `os.UnixTimeNs()` | `now()`, `now_ms()` | `run/os_clock` | - | real Win | - | `os.okay:46` | - |
| L-11 | Dates and calendar | Incomplete (VM only) | none | `date_text(sec)` only | VT lib_time | pre-1970 case | - | `okay.time` Planned | `CoreBuiltins.hpp:1106` | L-10 |
| L-12 | Time zones | Missing (no bundled tz data, rule 19a) | - | - | - | - | - | could read the OS zone files at run time | - | L-11 |
| L-13 | Sleep | Inconsistent | `os.SleepMs` | `sleep(seconds)` | `run/os_clock` | - | - | - | `os.okay:51` | - |
| L-14 | CPU count | Complete (native only) | `os.CpuCount()` | - | `run/os_calls` | - | - | - | `os.okay:87` | - |
| L-15 | Current folder | Incomplete | `os.CurrentDir()` | - | `run/os_calls` | - | - | no SetCurrentDir | `os.okay:80` | - |
| L-16 | Run a process and wait | Complete (native only) | `os.Run`, `RunCapture` | - | `run/os_process` | missing program gives IoError | real Win/ARM64 | - | `os.okay:69,75` | L-17 |
| L-17 | Processes with pipes | Complete (native only) | `process.Start`, Write/Read/Wait/WaitTimeout/Kill, async | - | `run/os_process`, `async_process` | error paths | real Win/ARM64 | no env/cwd for the child; only Kill | `process.okay:35,152` | - |
| L-18 | Signals | Missing | - | - | - | - | - | - | - | - |
| L-19 | Whole-file read/write/append | Inconsistent | `fs.ReadAll/WriteAll/Append` | `file_read/write/append` (CLI only) | `run/fs_files`; CLI `system` | NotFound etc. | real Win/ARM64 | VM never in the engine | `fs.okay:16,48,53` | - |
| L-20 | File handles | Incomplete | Open/Create/OpenAppend, Read/Write/Close | - | `run/fs_files`, `async_files` | `fs_files` | real Win | Seek/Position/ReadAt/WriteAt added (design note 119.1, `run/fs_seek`, stand-ins and simulator); std handles through `io.Stdin/Stdout/Stderr`; Truncate and Sync added 2026-12-09 (design note 121, `run/fs_truncate_sync`, three targets; branch `claude/okayscript-regex`); no permissions or locking | `fs.okay` | - |
| L-21 | Buffered I/O, ReadLine | Experimental | `okay.io` Reader/Writer (64 KiB buffers), from `claude2/okayscript-stdlib-gaps` (design note 119.1) | - | `run/io_buffered` | error cases inside (`NotOpen` after Close) | linux-x64; ARM64 simulator; Windows stand-ins | not run on real Windows/ARM64 | `okay/io.okay` | L-20 |
| L-22 | Stat, Exists, IsDir | Inconsistent | `fs.Stat`, `Exists`, `IsDir` | `file_exists`, `is_dir`, `file_size` | `run/fs_files` | Stat NotFound | real Win | no symlinks, permissions, other times | `fs.okay:154-167` | - |
| L-23 | Folders | Experimental (copy, temp, walk) | MakeDir(s), ListDir, Remove(All), Rename; `Copy`, `TempDir`, `MakeTempDir`, `CreateTemp`, `Walk` (design note 118) | no rename | `run/fs_files`, `run/fs_paths_temp`; CLI | AlreadyExists, NotEmpty; `bad/fs_walk_without_try`; Copy of a folder, Walk of a file | linux-x64; ARM64 simulator; Windows stand-ins (new parts) | no symlinks; Walk/RemoveAll follow links; new parts not run on real Windows/ARM64 | `fs.okay` | - |
| L-24 | Paths | Experimental | Join, FileName, Parent, Extension; `IsAbsolute`, `Normalize`, `Absolute`, `Relative` (design note 118) | - | `run/fs_files`, `run/fs_paths_temp` (Windows forms under the stand-ins) | different roots give the target back | linux-x64; ARM64 simulator; Windows stand-ins | text only (no Canonical: links not resolved); `C:a` joined as written | `fs.okay` | - |
| L-25 | IoError | Complete (native only) | enum + text | strings | `run/fs_files`, `run/err_*` | `fs_files` | real Win | - | `os.okay:100-156` | - |
| L-26 | `string` builder | Complete (native) | Append*, Reserve, Slice, Clear | values with `+` | `run/string_basic`, `str_values`, `text_tools` | `bad/str_assign_byte`, `str_unknown_method`, `view_*` | sim + SI | no insert/remove at a character | `text.okay:18-540` | - |
| L-27 | `string_view`, byte slicing | Complete (native) | `s[a..b]` | `substr` (bytes) | `run/str_slicing`, `slice_views`, `text_byte_cuts` | `panic/str_slice_boundary`, `str_index_high` | - | - | `text.okay:1326` | - |
| L-28 | Character-boundary slicing | Inconsistent (VM unsafe) | panics off a boundary | cuts by byte, can make broken UTF-8 | `run/str_slicing` | `panic/str_slice_boundary` | - | - | `CoreBuiltins.hpp:310,320` | L-29 |
| L-29 | UTF-8 decode/encode | Inconsistent | `Utf8Decode/Encode` (U+FFFD rules), `foreach` chars, `CharCount`, `IsValidUtf8`, `Chars` (design note 118) | `utf8_len`, `utf8_chars`, `ord`, `chr` | `run/str_utf8_decode`, `str_chars`, `char_encoding`, `text_chars` | `run/utf8_broken`, broken pieces in `text_chars` | sim + SI | VM differs (see L-28) | `core.okay:919,1087`; `text.okay` | - |
| L-30 | UTF-16 conversion | Complete (native only) | `AppendUtf16` | - | `run/json_rfc` | lone surrogates | real Win (paths) | - | `text.okay:75,1215` | L-29 |
| L-31 | Search (Find, Contains, StartsWith...) | Inconsistent | yes, byte offsets | different names | `run/str_search`, `text_tools`; VT | `text_tools` | sim + SI | - | `text.okay:1250-1281` | - |
| L-32 | Split, Lines, Join | Inconsistent | lazy `Split`, `Lines`, `List.Join` | eager `split` (empty separator splits bytes) | `text_tools`; VT | `text_tools` | - | no limit/any/whitespace splits | `text.okay:1342-1379` | - |
| L-33 | Replace, Repeat, Trim, Pad | Inconsistent | yes | yes | `text_tools`; VT | `text_tools` | - | ASCII whitespace only | `text.okay:1305-1405` | - |
| L-34 | Case conversion | Inconsistent (ASCII only by design) | ToUpper/ToLower | upper/lower/capitalize/title_case | `text_tools`; VT | - | - | no Unicode case mapping (rule 19a); no case-insensitive compare | `text.okay:1414,1427` | - |
| L-35 | Character classes (IsDigit, IsLetter, IsSpace) | Complete (native, ASCII) | `IsDigit`, `IsLetter`, `IsLetterOrDigit`, `IsUpper`, `IsLower`, `IsHexDigit`, `IsSpace`, `IsControl`, `IsPunctuation`, `IsAscii`, `UpperChar`, `LowerChar`, `DigitOf`, `HexDigitOf` (design note 118) | - | `run/text_chars` (all 128 ASCII code points counted per class) | `bad/text_class_of_byte` | 3 targets (sim, SI) | ASCII only: Unicode tables left out (rule 19a); VM has none | `text.okay` | - |
| L-36 | Text ordering, compare, hash | Complete (native) | byte order, Compare, Hash | `==` | `run/text_order`, `str_compare` | `bad/string_eq_number`, `math_min_string` | - | no locale collation (by design) | `core.okay:981` | - |
| L-37 | Format marks | Inconsistent | `{v:x8}`, `+`, `0`, width, `.N` | `.1f`, `format("{0:.2f}")` | `run/interp_basic`, `interp_formats`; VT | `bad/interp_not_text`, `interp_sign_text` | - | no run-time format strings natively; no `e` mark; VM `format("{5}")` gives "" silently | `text.okay:183-471` | L-38 |
| L-38 | Float to text | Complete for `print`, `$"{x}"` and `+` text in `okayscript script` (2026-12-08) | shortest round trip (300,000 random f64 + f32: 0 mismatches) | shortest round trip, the native layout | `run/float_print_shortest`, `float_shortest_scaled`, `float_text_f32`; `both/agree/double_print_*`, `float_print_f32` | - | real Win/ARM64 | the VM's library functions (`str`, `format`) still give engine floats | `core.okay:329,807,848`; `src/Value.cpp` (FormatReal) | - |
| L-39 | Text to float | Inconsistent | correctly rounded `ParseF64/F32/Status`, `ReadF64Prefix` | `to_num` (bad text is 0) | `run/parse_f64_exact`, `parse_f32` | audit probe (empty, `-`, `1.5x`, `nan`) | - | no nan/inf/hex-float input; ParseF64 true on overflow (Status says); `ReadF32Prefix` added (300,000 texts vs strtof, `interop/strtod_prefix`) | `text.okay:593-976` | - |
| L-40 | Text to integer | Inconsistent | `ParseI64`, `ParseLong`, `ParseHex` | `parse_int` (`12abc` is 12) | `run/text_tools`, `str_values` | range, bad digits | - | VM accepts trailing junk; native `ReadI64Prefix`/`ReadU64Prefix` (bases 0, 2-36; 200,000 texts vs strtoll/strtoull) | `text.okay:554,1441-1472` | - |
| L-41 | Integer to text | Inconsistent | Append U64/I64/Hex | `hex()` 32 bits only | `ints_*`, `interp_formats` | - | - | - | `text.okay:102-154` | - |
| L-42 | Number model | Complete for `okayscript script` (2026-12-08); the engine VM stays float32 (owner decision) | sized integers, f32/f64, overflow panics | the same (Limits::nativeNumbers) | `ints_*`, `wrapping_ops`, `float_*`; `both/agree/` (26 number programs) | `panic/add_overflow`, `division_by_zero`; `both/panic/` | real Win/ARM64 | library functions return engine floats (U-16) | `src/Value.hpp`; `detail/TypedNumbers.hpp` | - |
| L-43 | Bit operations | Inconsistent (operators done 2026-12-08) | operators, checked shifts | operators and checked shifts as native; the 32-bit library functions remain | `run/bitwise`, `shifts`; `both/agree/shifts`, `unsigned_bit_not` | `panic/shift_past_width`; `both/panic/shift_past_width` | - | the library's bit functions (U-16) | `CoreBuiltins.hpp:273-282` | L-42 |
| L-44 | Float bit casts | Complete (native) | `math.Bits` / `math.FromBits` (both widths) | - | `run/float_bits_unsafe` | - | - | VM has none | `math.okay:76-104` | - |
| L-45 | Basic maths | Inconsistent | exact (0 ulp vs `<cmath>`) | float32 | `run/std_math`, `math_intrinsics`, `generic_math`; `run_math.sh` | `bad/math_sqrt_of_int`, `math_old_name`, `math_min_string` | sim + SI | - | `math.okay:115-370` | - |
| L-46 | Transcendentals | Inconsistent | within 1 ulp (Log10 2 ulp); Payne-Hanek reduction | float32 | `run_math.sh` | special values: 0 mismatches | - | **`run_math.sh --bench` broken on main** (OS2190 in `tests/math/bench.okay:15`, then `t_debug: unbound variable`); okay.math's speed gap not re-measured | `math.okay:380-1500` | - |
| L-47 | Missing maths functions | Missing | no cbrt, hyperbolic, expm1, log1p, fma, erf, gamma, frexp/ldexp, nextafter | cbrt only | - | - | - | - | - | L-45 |
| L-48 | Round half to even | Complete (native) | `math.RoundEven` | - | `run/math_round_even` | - | - | VM `round` rounds half away from zero | `math.okay:271` | - |
| L-49 | Checked integer operations | Incomplete (native only, 2026-12-09) | okay.math: `CheckedAdd/Sub/Mul/Div`, `SaturatingAdd/Sub/Mul`, `Narrow<To>`, the `...Overflows` tests, `MinValue`/`MaxValue` (rows T-13, T-14, M-22) | - | NT `run/checked_math` | NT `bad/checked_math_*`, `narrow_*`, `int_limit_float` | native suite | the VM has none | `okay/math.okay` | L-42 |
| L-50 | Big integers, decimals | Missing | private helpers only | - | - | - | - | - | - | - |
| L-51 | Number constraints | Complete (native) | yes | n/a | `run/generic_math`, `generic_constraints` | `bad/constraint_*` (8) | - | - | `math.okay:40-44` | - |
| L-52 | `List<T>` | Inconsistent | Push/Pop/At/Insert/RemoveAt/Swap/Reserve/Items, Resize/Fill/`ListOf` (`run/list_fill`) | `push`/`.Add`/`.Count`; `l[10]` gives 0 | `run/list_basic`, `foreach_collections` | `panic/list_index`, `list_pop_empty`; `bad/push_item_of_same_list` | - | a List is not accepted where `T[]` is expected (OS2002) | `collections.okay:16-210` | L-55 |
| L-53 | `Map<K,V>` | Inconsistent | open addressing | `map()`, literals, `Dictionary` | `run/map_basic`, `derive_map_key`; VT | `panic/map_missing_key` | - | hash not randomized (hash flooding with untrusted keys); no entry API | `collections.okay:358-590` | L-61 |
| L-54 | Set | Inconsistent (both have one) | `Set<T>` on `Map<T, bool>` (design note 118) | list-based, O(n) | `run/set_deque_search`; VT | `bad/set_of_struct_without_hash` | 3 targets (sim, SI) | no set algebra (union, intersection) yet | `collections.okay`; `CoreBuiltins.hpp:797-840` | L-53 |
| L-55 | Sorting | Inconsistent | introsort (not stable); `StableSort`, `StableSortBy` merge sort (design note 118) | sort_num/str/fn | `run/sorting`, `queries`, `set_deque_search` (against a stable insertion sort of 2,000 records) | `panic/sort_comparator_panic` | 3 targets (sim, SI) | no partial sort | `collections.okay` | - |
| L-56 | Binary search | Complete (native) | `LowerBound`, `UpperBound`, `BinarySearch` on sorted slices (design note 118) | - | `run/set_deque_search` | missing values give -1 (same test) | 3 targets (sim, SI) | no `By` forms with an order function; VM has none | `collections.okay` | L-55 |
| L-57 | Deque / ring buffer | Complete (native) | `Deque<T>` (design note 118) | - | `run/set_deque_search` (10,000 wrapping pushes and pops, strings) | `panic/deque_empty` | 3 targets (sim, SI) | VM has none | `collections.okay` | - |
| L-58 | Priority queue | Complete (native, linux-x64; sim and SI) | `PriorityQueue<T>` (smallest first by `<`), `PriorityQueueBy<T>` (order function) | no | `run/priority_queue` | `panic/priority_queue_empty` | 3 targets (sim, SI) | VM has none | `okay/collections.okay` | L-55 |
| L-59 | Sorted map / sorted set | Complete (native, linux-x64; sim and SI) | `SortedMap<K,V>`, `SortedSet<K>` (AA tree): Set/Get/Has/Remove, First/Last/Next/Prev, AtOrAfter/After/AtOrBefore/Before | no | `run/sorted_map` (10,000 random steps against a sorted List) | `panic/sorted_map_position` | 3 targets (sim, SI) | `foreach` cannot walk them; VM has none | `okay/collections.okay` | L-55 |
| L-60 | Query adaptors | Inconsistent | Keep/Convert/Indexed/... | map_fn/filter_fn/... | `run/queries`, `same_code/queries` | `panic/query_lambda_panic`, `reversed_shrink` | - | no lazy zip, chain, take-while, windows, chunks | `native/src/Check.cpp:10914` | L-52 |
| L-61 | Non-crypto hashing | Complete (native) | FNV-1a, SplitMix64 | - | `run/hash_fnv` (published vectors) | `bad/hash_of_struct_without_method` | - | no seeded hash; CRC only in engine | `hash.okay:21-71` | - |
| L-62 | Equality/Hashing/Ordered/Copying/Text | Complete (native) | yes | n/a | `run/derive_basic`, `derive_map_key`, `print_text` | `bad/hash_of_struct_without_method`, `constraint_method_missing` | - | - | `core.okay:1559-1620` | - |
| L-63 | `Optional<T>` | Complete (native) | yes | `null` | `run/optional_sugar` | `panic/coalesce_branch` | - | - | `core.okay:1760` | - |
| L-64 | Tuples | Complete (native) | Tuple2..4 | - | `run/tuples` | - | - | 4 items | `core.okay:1807-1830` | - |
| L-65 | Events | Inconsistent | `Event<F>` | top-level `event` | `run/events_basic`, `events_order`; CLI | CLI `emit_not_event` | - | semantics differ | `core.okay:2135` | - |
| L-66 | Heap allocator | Complete (native) | size classes, 1 MiB chunks, one lock | C++ heap | `run/heap_box_tree`, `thread_*` | out of memory panics | real Win/ARM64 | chunks never returned; one global lock | `mem.okay:74-200` | - |
| L-67 | `Box<T>`, leak counters | Complete (native) | yes | - | `run/heap_box_tree`, `class_leak_sites` | `bad/own_*` | - | - | `mem.okay:221-271` | L-66 |
| L-68 | Custom allocators, arenas | Missing | - | - | - | - | - | collections take no allocator | - | L-66 |
| L-69 | Byte buffers with a cursor | Incomplete | `string`, `List<unsigned char>` | strings | `run/byte_range`, `binary_fields` | - | - | no endian read/write buffer type | `mem.okay:176-193` | L-52 |
| L-70 | Threads (spawn, Join, Gather, Each, Scope) | Complete (native only) | yes | single thread | `run/thread_*` (46) | `bad/thread_*` (about 50); `panic/thread_*` | real Win/ARM64 | no names, priority, affinity | `thread.okay:64-345` | L-66 |
| L-71 | Thread-locals | Complete (native only) | `threadlocal` | - | `run/thread_threadlocal_basic` | `bad/thread_threadlocal_*` | real Win/ARM64 | - | - | L-70 |
| L-72 | Atomics, fences | Complete (native only) | `Atomic<T>`, orders | - | `run/thread_atomic_*` | `bad/thread_atomic_*` | real Win/ARM64 | - | `sync.okay:23-117` | L-70 |
| L-73 | `Mutex<T>` | Complete (native only); try and timed locks Experimental | futex / SRW; `TryLock`, `LockFor` (design note 119.2) | - | `run/thread_mutex_*`, `thread_timed_waits` | `bad/mutex_copy_*`, `thread_guard_*` | real Win/ARM64 (Lock); stand-ins and simulator (TryLock, LockFor) | - | `sync.okay` | L-72 |
| L-74 | `Channel<T>` | Complete (native only); try and time limits Experimental | bounded; `TrySend`, `SendFor`, `TryReceive`, `ReceiveFor`, `Closed`, `Length` (design note 118) | - | `run/thread_channel_*`, `thread_channel_try` | `bad/thread_channel_slice` | real Win/ARM64 (Send/Receive); stand-ins and simulator (the rest) | no select over several channels; a failed TrySend cleans its value up | `sync.okay` | L-73 |
| L-75 | `Shared<T>` | Complete (native only) | yes | - | `run/thread_shared_list` | `bad/thread_shared_ptr` | real Win/ARM64 | - | `sync.okay:293` | L-72 |
| L-76 | Once, WaitGroup, Semaphore, Barrier, RwLock, Condvar | Experimental (Semaphore, Barrier missing) | `Once`, `WaitGroup`, `Condition`, `RwLock`/`ReadGuard`, timed waits, `thread.Pool` (design note 119.2) | - | `run/thread_once_waitgroup`, `thread_rwlock`, `thread_timed_waits`, `thread_pool` | `bad/thread_readguard_return`, `thread_rwlock_class`, `thread_rwlock_pointer` | stand-ins and simulator | no Semaphore or Barrier; not run on real Windows/ARM64 | `sync.okay`, `thread.okay` | L-73 |
| L-77 | async/await, scheduler | Inconsistent | worker pool, Task, Delay, Offload | one-thread scheduler, generators | `run/async_*` (7) | `bad/async_*` (18); CLI | sim + SI; not on real Windows | no cancellation, timeouts, select | `async.okay:38-530` | L-70 |
| L-78 | Async file I/O | Complete (native only) | Offload to threads | - | `run/async_files` | `async_errors` | SI only | not io_uring/IOCP | `async.okay:160` | L-77 |
| L-79 | TCP | Complete (native only) | streams, listeners, timeouts | - | `run/net_tcp`, `net_threads`, `async_net` | about 20 error checks | sim + SI only | - | `net.okay:604-880` | L-82 |
| L-80 | UDP | Complete (native only) | yes | - | `run/net_udp` | errors | sim + SI only | no multicast | `net.okay:884-1010` | L-82 |
| L-81 | Poller, Waker | Complete (native only) | epoll / WSAPoll | - | `run/net_poller` | errors | sim + SI only | - | `net.okay:1014-1130` | - |
| L-82 | IP addresses | Complete (native only) | parse and print | - | `run/net_address` | bad texts | - | - | `net.okay:125-600` | - |
| L-83 | DNS | Incomplete | hosts, resolv.conf, UDP query; Windows via OS | - | `run/net_lookup`, `net_dns_packets` | NotFound | - | no TCP fallback; A/AAAA only | `net/dns.okay:315,335` | L-80 |
| L-84 | HTTP | Missing in `okay.*` | engine port only (`okayscript/engine/platform/http.okay`) | - | engine compare tests | - | - | not importable | - | L-79 |
| L-85 | TLS | Missing (rule 18; libsodium has no TLS) | - | - | - | - | - | blocks HTTPS; owner decision | - | L-84 |
| L-86 | Cryptography | Missing in the library (rule 18) | - | - | - | - | - | - | - | - |
| L-87 | Typed JSON | Complete (native) | `json.Write/Read<T>`, line:col errors | n/a | `run/json_fields`, `json_rfc`, `json_wide`, `json_fuzz` | `json_rfc` invalid texts; `bad/json_*` | sim + SI | inf/nan written as `null` | `json.okay:58,285,426` | L-39 |
| L-88 | Dynamic JSON | Inconsistent | strict | lenient (`from_json("[1, 2")` is [1, 2], locked in by VT) | `run/dynamic_json`; VT | `panic/dynamic_*` | - | VM float32 numbers | `dynamic.okay:137,510,743` | L-38 |
| L-89 | `dynamic` values | Complete (native) | yes | dynamic by nature | `run/dynamic_basic`, `dynamic_ops` | `panic/dynamic_*`, `bad/dynamic_*` | - | - | `dynamic.okay:26-730` | - |
| L-90 | Binary serialization | Complete (native only) | `binary.Write/Read<T>` | - | `run/binary_fields` | ReadError cases | - | own format only | `binary.okay:36-344` | - |
| L-91 | Compile-time reflection | Complete (native only) | `meta.*` | `typeof` | `run/meta_fields`, `meta_cases` | `bad/meta_*` | - | no run-time reflection | `meta.okay:1-29` | - |
| L-92 | CSV, TOML, XML, INI | Missing | - | - | - | - | - | - | - | - |
| L-93 | Base64, hex, URL encoding | Inconsistent (VM only in the library) | engine module only | yes (lenient) | VT lib_text | - | - | - | `CoreBuiltins.hpp:492-506` | - |
| L-94 | Random numbers | Inconsistent | `okay.random.Rng` (PCG32; the engine's generator moved into the library, design note 118): Below/Below64, RangeI32/I64, Between, floats, Gaussian, Shuffle, Pick, Fork, state text | rand/randi/shuffle | `run/random_basic` (O'Neill's reference output; bias checks); `interop/rng_compare` vs the C++ | `panic/random_pick_empty` | 3 targets (sim, SI); interop linux-x64 and SI | VM `randi` has modulo bias; not for secrets (rule 18) | `okay/random.okay` | L-61 |
| L-95 | Regular expressions | Complete (2026-12-09) | `okay.regex`: classes, `\d \w \s`, anchors, `\b`, groups, `(?: )`, alternation, greedy and lazy `* + ? {n,m}`, captures; Match, Find, FindAll, Replace; linear time (no backtracking); ASCII classes | - | `run/regex_basic` (three targets) | - | real Win | design note 121; no back-references or look-arounds (not linear), no flags or named groups; branch `claude/okayscript-regex`, not merged | `regex.okay` | L-29 |
| L-96 | Compression | Experimental (engine ports only) | inflate, deflate, brotli | - | interop compare tests | - | engine | not `okay.compress` | `okayscript/engine/core/*.okay` | L-69 |
| L-97 | CRC, checksums | Experimental (engine only) | `engine.core.checksum` | - | interop compare tests | - | - | - | `okayscript/engine/core/checksum.okay` | - |
| L-98 | Dynamic libraries | Experimental | Windows programs; Linux objects only | - | `run/dylib_windows` | `bad/dylib_linux_program`, `dylib_arm64_program` | real Win | - | `dylib.okay:24-242` | - |
| L-99 | C interop | Complete (native) | see I-1..I-21 | no | interop tests | `bad/export_list_*` | real Win/ARM64 | - | - | - |
| L-100 | Panics, stack traces | Complete (native) | yes | runtime errors with line | `panic/*` (74) | same | real Win/ARM64 | - | `core.okay` | - |
| L-101 | Typed errors | Inconsistent | enums, `throws` | any value, `finally` | `run/err_*` (20) | `bad` OS2090 | - | see U-15 | - | - |
| L-102 | Logging | Missing | - | engine `Okay.log` only | - | - | - | - | - | L-2 |
| L-103 | Test helpers, test runner | Complete (linux-x64); Experimental on Windows | `okay.test`: `Equal`, `True`, `Near`; `@test` | no | `tests/testcmd/run_testcmd.sh` (12 cases) | failing checks, panics, refused files, bad options (same script) | not run on Windows | no time limit per test | `okayscript/okay/test.okay`; `native/src/Test.cpp` | D-27 |
| L-104 | `SizeOf`, `NeedsCleanup` | Complete (native) | yes | - | `run/struct_layout` | - | - | - | - | - |
| L-105 | SIMD | see Y-9 | - | - | `run/simd_*` | `panic/simd_*` | - | - | - | - |
| L-106 | Raw syscalls | see Y-25 | - | - | `run/syscall_direct` | - | real Win/ARM64 | - | - | - |
| L-107 | Engine API for scripts (`scripts/okay_api.json`, 348 entries) | Experimental (engine only) | - | `Okay.*` areas | engine tests | - | engine | game-focused | `scripts/okay_api.json` | - |
| L-108 | VM file/system functions | Incomplete | - | CLI only, never in the engine VM | CLI `system` | missing file | - | by design | `src/Stdlib.cpp:98` | L-19 |
| L-109 | VM method names (`.Add`, `.Count`, `Dictionary`) | Inconsistent | Push/Length | C#-shaped names (check against rule 19g) | VT | - | - | - | `include/okayscript/detail/Vm.ipp` | L-52 |
| L-110 | Library reference accuracy | Incomplete | "Not in the library" section correct | VM on Scripts-and-Programs | - | - | - | "all three targets" rests on stand-ins and the simulator for net/json/async/text | `docs/wiki/okayscript/Standard-Library-Reference.md:58,1514` | - |

## Compiler optimization (O), developer tooling (D), self-hosting (H)

Audited 2026-12-08 on main 2877ea1ca. Benchmarks (`tests/compare/run_compare.sh`, `--release` vs `g++ -O2`, loaded machine so rough): geometric mean 0.95x, every benchmark within 2x, all outputs the same bytes; worst matmul 1.57, thread_scope 1.52, list 1.47, raster 1.43. Instruction-count check (`tests/bench/bench_check.py`): ARM64 part 19/19 at or under baseline; the x64 hardware count cannot run here. OkayCodegen unit tests: test_opt 199/199, test_ir 4/4, test_arm64_programs 23/23 (simulator), test_eh_frame 74/74. Unmerged branches with work in these areas: `claude2/okayscript-pgo-lto`, `claude2/okayscript-vectorize-2`, `claude2/okayscript-debug` (PDB/WinDbg launch), `claude2/okayscript-stdlib-gaps` (all last touched 2026-12-06).

| ID | Feature | Status | Native | VM | Positive tests | Negative tests | Evidence | Known limitations | Source | Depends on |
|---|---|---|---|---|---|---|---|---|---|---|
| O-1 | OkayCodegen IR (non-SSA) | Complete | yes | own bytecode | `tools/okaycodegen/tests/test_ir.cpp`; `same_code/` | unknown opcodes left alone | every native build | not SSA | `tools/okaycodegen/ir/ir.hpp`; `opt/opt.hpp:18-20` | - |
| O-2 | Levels 0/1/2 (`--no-opt`, default, `-O` / `--release`) | Complete | yes | n/a | test_opt `levelTests`; `tests/compile_time/` builds with `-O` | - | - | no -O3/-Os; `-O` is level 2 with overflow checks kept, `--release` level 2 with wrapping (design note 115) | `opt/opt.hpp:24-27`; `Driver.cpp` (`fullOpt`) | O-1 |
| O-3 | Constant folding and propagation | Complete | yes | n/a | test_opt folding/algebra/flow/float tests | NaN / out-of-range not folded | benchmarks | - | `opt/scalar.cpp` | O-1 |
| O-4 | Dead code, CFG clean-up, dominators | Complete | yes | n/a | test_opt `deadCodeTests`, `switchTests` | - | benchmarks | - | `opt/dce.cpp`, `opt/cfg.cpp` | O-1 |
| O-5 | Inlining | Complete (total growth cap) | yes | n/a | test_opt `inlineTests` (a 400-function chain: growth capped, same results), `ipoTests`; `tests/compile_time/run_compile_time.py` | the chain test failed before the cap (2,396 -> 132,296 instructions) | 2,000-function chain `--release`: 10.65 s, 925 MB, 12.3 MB program before; 0.32 s, 67 MB, 0.80 MB after (this machine; the audit measured 354 s) | per-caller limit 1,200 per pass plus a module budget of 3x its size, at least 40,000 (`InlineBudget`); >4 register parameters never inlined; no `inline`/`noinline` | `opt/inline.cpp`, `opt/opt.hpp` (`InlineBudget`) | O-2 |
| O-6 | Loop-invariant code motion | Complete | yes | n/a | test_opt `licmTests` | - | benchmarks | - | `opt/licm.cpp` | O-4 |
| O-7 | Scalar replacement of stack slots | Complete | yes | n/a | test_opt `promoteTests` | - | vec3 0.68x | struct results return through memory | `opt/promote.cpp` | O-4 |
| O-8 | Common subexpressions, repeated loads | Complete | yes | n/a | test_opt `redundancyTests`, `rangeTests` | - | benchmarks | - | `opt/cse.cpp` | O-4 |
| O-9 | If-conversion to conditional moves | Complete | yes | n/a | test_opt `selectTests` | - | query 1.13x | integers only | `opt/select.cpp` | O-4 |
| O-10 | Loop versioning (bounds checks out of loops) | Complete | yes | n/a | test_opt `versionTests` | - | matmul 1.57x | innermost up-by-1 loops only | `opt/version.cpp` | O-6 |
| O-11 | Devirtualization | Incomplete | at most 2 targets | n/a | test_opt `ipoTests` | - | dispatch 0.64x | - | `opt/devirt.cpp` | O-5 |
| O-12 | Optimizer-time evaluation of calls | Complete (limited) | constant arguments | n/a | test_opt `ipoTests` | - | - | - | `opt/ctfe.cpp` | O-5 |
| O-13 | Escape analysis (heap to stack) | Complete (limited) | within one function | n/a | test_opt `ipoTests` | - | scene 0.82x | - | `opt/escape.cpp` | O-5 |
| O-14 | Register allocation (linear scan) | Incomplete | yes | n/a | test_opt `coalesceTests`; every run test | - | all programs | no live-range splitting; spills around calls; frame pointer always kept; large frames in leaf functions | `ir/ir.hpp:303-346`; `ir/ir.cpp:569-736` | O-1 |
| O-15 | x86-64 instruction selection (SysV, Win64) | Complete | yes | n/a | run tests (linux-x64, windows-x64) | panic tests | real Windows runner | no scheduling | `x64/select.cpp` | O-14 |
| O-16 | ARM64 instruction selection | Incomplete | yes | n/a | test_arm64_programs (simulator); ARM64 run tests | - | real ARM64 runner | no division by constant, addressing-mode folding, float literal pool | `arm64/select.cpp` | O-14 |
| O-17 | Explicit SIMD code generation | Incomplete | SSE2 / NEON | - | `x64/vector.cpp`, `arm64/vector.cpp` | - | - | no AVX, no `--cpu` (on vectorize-2 branch) | `x64/vector.hpp` | O-15 |
| O-18 | Automatic vectorizing | Missing (branch `claude2/okayscript-vectorize-2`) | no | no | - | audit probe: no packed adds | - | matmul 1.8x of g++ -O3 | - | O-17 |
| O-19 | Tail-call elimination | Missing | no | - | - | a 1e8-deep self tail call overflows the stack in `--release` | - | - | - | O-15 |
| O-20 | Profile-guided builds | Missing on main (branch `claude2/okayscript-pgo-lto`) | no | no | - | - | - | - | - | D-14 |
| O-21 | Whole-program dead-code removal | Missing on main (same branch) | partial | no | - | - | - | - | - | O-20 |
| O-22 | Benchmark speed target (rule 2b) | Complete | yes | n/a | `tests/compare/run_compare.sh` (19) | output bytes must match | geomean 0.95x | timings noisy | `tests/compare/` | O-2..O-16 |
| O-23 | Instruction-count check | Complete (ARM64); Incomplete (x64 cannot run here) | yes | n/a | `tests/bench/bench_check.py`, `baseline.txt` | fails above +2% | ARM64 19/19 | - | `bench_check.py` | O-22 |
| O-24 | okay.math speed vs glibc | Incomplete | yes | - | `tests/math/` | - | wiki: 2.06-2.10x (CLAUDE.md's "about 6x" is out of date); `run_math.sh --bench` broken on main (L-46) | Asin, Acos, Atan, Log 3-5x | wiki Performance-and-Benchmarks:174-200 | O-7 |
| O-25 | Release compile time and memory | Complete (measured) | yes | n/a | `tests/compile_time/run_compile_time.py` (30 s, 300 MB, 3x size limits) | - | hello world `--release` 0.94 s -> 0.09 s; json_bench (52 lines) 2.92 s -> 1.21 s; fan-out 300 2.74 s, 369 MB -> 1.02 s, 114 MB (design note 115) | functions `main` cannot reach are left out before optimizing (`PruneExecutable`), instead of a cached library; big functions still cost (fan-out `-O` 3.2 s); `OKAYCODEGEN_TIME=1` reports phases | `Driver.cpp`, `SharedRuntime.cpp`, `opt/scalar.cpp`, `opt/cse.cpp` | O-5, D-20 |
| O-26 | Strict float semantics (no fast-math) | Complete | yes | - | compare outputs bit for bit | - | - | no opt-in fast-math | - | - |
| O-27 | Performance wiki accuracy | Complete | - | - | - | - | - | the stale matmul bullet ("two bounds checks stay") removed; compile-time section added (design note 115) | wiki Performance-and-Benchmarks | - |
| D-1 | `okayscript build` | Complete | yes | - | `tests/commands.sh` (20); run tests | `bad/` (664) | test builds ship `okayscript.exe` | - | `Driver.cpp` | O-* |
| D-2 | `okayscript run` | Complete | yes | - | `commands.sh` | `commands.sh` | - | - | `Driver.cpp` | D-1 |
| D-3 | `okayscript check` | Complete | yes | - | `commands.sh` | `commands.sh` (OS2112) | 16k lines in 0.31 s | - | `Driver.cpp` | - |
| D-4 | `okayscript script` (VM) | Inconsistent | - | yes | `commands.sh` | "script refuses a module file" | - | `7/2` is 3 with `run`, 3.5 with `script` | `commands.sh:30-60` | - |
| D-5 | `--emit obj/runtime`, `--shared-runtime` | Complete | yes | n/a | interop tests | OS2113 | real Windows/ARM64 links | - | `Driver.cpp:543` | O-15 |
| D-6 | `--ir`, `--asm`, `--map` | Complete (x64); `--asm` empty on ARM64 (P-17) | yes | n/a | `same_code/`, fmt tests | - | - | - | `Driver.cpp:102` | - |
| D-7 | `okayscript fmt` | Complete | yes | - | `tests/fmt/run_fmt.sh` (382 files, IR compared) | `--check` exit 1; refused file exit 2 | - | one fixed style | `Format.cpp` | - |
| D-8 | `okayscript migrate` | Complete | yes | yes | `commands.sh` | `commands.sh` | - | the `public` step's branch unmerged | `okayscript/src/Migrate.cpp` | - |
| D-9 | Language server: sync and diagnostics | Complete (2026-12-09; Experimental in a real editor: never tried in one) | incremental and whole-text changes; every mistake (up to 20) and the warnings per file; a module file without `main` checked as a module | - | `tests/lsp/test_lsp.py` ("several diagnostics", "incremental change", "a module file without main: no diagnostics") | `test_lsp.py` ("a module file without main: its mistakes are still found", "a program file with nothing to run: OS2014") | VS Code extension still sends the whole text | - | `Lsp.cpp` (Analyse, OffsetOf) | D-17 |
| D-10 | Language server: hover, definition, completion, symbols | Complete | yes | - | `test_lsp.py` | hover on nothing | - | - | `Lsp.cpp:929-934` | D-9 |
| D-11 | Language server: rename, formatting | Complete | yes | - | `tests/lsp/rename/` | - | - | - | `Lsp.cpp:935-947` | D-9 |
| D-12 | Language server: references, signature help, code actions, semantic tokens, inlay hints, workspace symbols, highlights | Incomplete (2026-12-09: references, highlights, signature help, workspace symbols and the "did you mean" quick fix done; semantic tokens, inlay hints, code lenses missing) | yes | no | `test_lsp.py` ("references: ...", "highlights", "signature help: ...", "workspace symbols", "code action: change totl to total") | `test_lsp.py` ("references: nothing for a word that is no name", "signature help: none outside a call", "workspace symbols: none", "code action: none where nothing is suggested", "unknown method" for codeLens) | - | semantic tokens, inlay hints; references skip a file that has a mistake; signature help reads the text (a `(` inside a string can mislead it) | `Lsp.cpp` (PlacesAt, SignatureHelp, WorkspaceSymbols, CodeActions) | D-9 |
| D-13 | `okayscript debug` | Complete (Linux); Experimental (Windows) | gdb with printers | no | `tests/debug/run_debug.sh`, `tests/gdb/run_gdb.sh` | no debugger, exit 69 | Windows launch never run; cdb used by CI (P-15) | gdb printers only; no debug adapter for editors | `Debug.cpp` | D-24, D-25 |
| D-14 | `okayscript profile` | Incomplete | Linux x86-64, main thread | no | `tests/profile/run_profile.sh` | skips elsewhere | - | no call graph, threads, Windows, ARM64 | `Profile.cpp` | - |
| D-15 | VS Code extension | Experimental | - | - | none | none | packaged by dev-build | never tried in VS Code | `tools/okayscript-vscode/` | D-9 |
| D-16 | Error reports (file:line:col, codes) | Complete | yes | own | `bad/*.err` (697); `panic/` | same | - | corrected 2026-12-09: OS1003, OS2028, OS2029, OS2030, OS2042 do have tests (the folder tests `bad/import_no_module_line`, `import_cycle`, `import_name_mismatch`, `import_private_*`, `c_name_twice`, which the audit's count of `bad/*.err` missed); OS2229 is not a code the compiler gives (OS2220 to OS2224 exist; the wiki now lists OS2225 to OS2229 as not used) | `Check.cpp`, `ModuleParser.cpp` | - |
| D-17 | Several errors per run | Complete (2026-12-09; native only) | every independent mistake, up to 20, then a count; no follow-on mistakes | first error only | `bad/multi_statements`, `multi_parse`, `multi_const_poison`, `multi_generic_once`, `multi_cap` (whole report compared, `.errs`) | the 688 older `bad/` tests keep their first line; `warn/clean` prints nothing | - | a mistake in a declaration pass stops before the bodies; one syntax mistake per top-level declaration; no JSON report | `Check.cpp` (Record, Item, StatementFailed), `ModuleParser.cpp` (Recovering), `Frontend.cpp` | D-16 |
| D-18 | Warnings | Complete (2026-12-09; native only) | OS3001 to OS3006; `--warnings-as-errors`, `--no-warnings`, `_name`, `// allow(CODE)` | none | `warn/unused_variable`, `unused_parameter`, `unused_import`, `unreachable`, `always_compare`, `as_errors`, `with_error` | `warn/clean`, `warn/none_printed`, and the not-reported cases inside each test | the library, examples and tests compile without one | unreachable code only right after return/break/continue/throw/panic; range comparisons only unsigned against a literal 0; unused variables of types with cleanup are not reported | `Warn.cpp`, `Check.cpp` (NoteWarnVars, AlwaysCompare) | D-17 |
| D-19 | "Did you mean" suggestions | Complete (2026-12-09; native only) | names, types, fields, methods, enum cases, named arguments, names of an imported module, modules | ? | `bad/meant_name`, `meant_member`, `meant_type`, `meant_module` (whole report compared) | `bad/meant_name` (no suggestion when two names are as close, or none is) | - | no `--explain`, no JSON output | `Diag.cpp` (ClosestName), `Check.cpp` (FailMeant) | D-16 |
| D-20 | Incremental / cached compilation | Missing | no | - | - | - | - | everything re-checked and re-lowered every build; since design note 115 the unreached standard library is no longer optimized or written, which removed most of the small-program cost a cache was for | `Driver.cpp`, `Frontend.cpp` | - |
| D-21 | Parallel compilation | Missing | no | - | - | - | - | - | - | - |
| D-22 | Compile speed on large files | Incomplete | flat 16k lines: check 0.31 s, build 5.8 s (audit); 2,000-function chain `--release` 0.32 s | - | `tests/compile_time/` | chain file 354 s (O-5) before design note 115 | - | big single functions still slow in the scalar passes (dense per-block state) | `opt/scalar.cpp` | O-5, D-20 |
| D-23 | Reproducible builds | Incomplete | same folder and name: identical on 3 targets | n/a | audit probe | different folder or `-o` name differ | - | no path-remap option | - | - |
| D-24 | DWARF | Complete (Linux) | yes | n/a | `check_dwarf`; gdb test | - | release keeps location lists | language code says C99 | `obj/debug_info.cpp` | O-15 |
| D-25 | PDB | Experimental | yes | n/a | `tests/pdb/run_lldb_pdb.sh`; `check_pdb` | - | cdb in CI (P-15); never WinDbg/VS by hand | - | `obj/pdb.cpp` | O-15 |
| D-26 | Panic stack traces | Complete (debug builds) | yes | ? | `tests/panic/` | same | real Windows/ARM64 | `--release` panics show no frames | - | - |
| D-27 | `okayscript test` | Complete (linux-x64); Experimental on Windows | each test in its own process; `--filter`, `--release` | no | `tests/testcmd/run_testcmd.sh` (passing tests, `--release`, `--filter`, alias) | failing `Equal`/`True`/`Near`, a panic then the next test, a parameter on a test, a file with its own `main`, no match, exit 2 and 64 | Windows `_spawnv` path only syntax-checked | no time limit; tests run one by one; host target only | `native/src/Test.cpp`; `Driver.cpp` | L-103 |
| D-28 | `okayscript doc` | Complete (linux-x64) | Markdown pages from `///` comments with the checker's declarations | no | `tests/testcmd/run_testcmd.sh` (stdout and `-o` vs `tests/doc/geometry.expected.md`) | a module with a mistake (exit 2), usage errors (64) | - | no `extend` methods; no links between pages | `native/src/Doc.cpp`, `DeclText.cpp` | D-10 |
| D-29 | Packages and project manifest | Missing (Planned) | no | no | - | - | - | imports resolve by path | roadmap | - |
| D-30 | Engine Script Editor on the native checker | Experimental (branch `claude/script-editor-both`) | yes: programs and module files get `okayscript lsp` diagnostics, completion and hover | yes: game scripts keep the VM checker | `tests/test_script_ide_compiled.cpp` (kinds of the repo's files, client vs a stand-in server, real lsp with OKAY_TEST_OKAYSCRIPT) | stand-in server that dies; missing compiler | not run in the real editor window | server checks every file as a program (OS2014 on a good module, dropped by the editor); hover only for a file with no mistakes, none for std functions | `shared/ScriptIdeAppCompiled.cpp`, `shared/ScriptIdeLanguageServer.cpp`, `shared/ScriptIdeRunKinds.cpp` | D-9 |
| D-31 | Compiler fuzzing | Incomplete | yes | ? | `tests/fuzz/run_fuzz.sh` | `regress.sh` stale (M-40) | not in CI | - | `tests/fuzz/` | - |
| D-32 | Test suite wiring | Complete | - | - | `build.sh --test` runs lsp, gdb, debug, pdb, profile, fmt, commands, selfhost, bench_check | - | precheck and `okaycodegen-run` call `build.sh` | the full `run_tests.sh` is not in CI (P-1) | `okayscript/native/build.sh` | - |
| D-33 | Compiler on a Windows host | Experimental | `okayscript.exe` | - | - | - | CI ran hello, primes, cdb | only that example | `WindowsOs.cpp` | - |
| H-1 | Self-hosted lexer (`lexer.okay`) | Complete as a parallel copy | yes | no | `tests/selfhost/run_selfhost.sh` (1,456 files + 2,000 random inputs; same tokens) | error dumps compared | - | 11-23x slower; linux-x64 only; not used by the compiler | `okayscript/native/selfhost/lexer.okay` | - |
| H-2 | Self-hosted parser | Missing (step 2 of 5) | - | - | - | - | - | - | design note 9.2 | H-1 |
| H-3 | Self-hosted checker | Missing (step 3) | - | - | - | - | - | `Check.cpp` is 13,099 lines | - | H-2 |
| H-4 | Self-hosted lowering | Missing (step 4) | - | - | - | - | - | `Lower.cpp` is 5,250 lines | - | H-3 |
| H-5 | Self-hosted back end | Missing (step 5; owner decision, design note section 12) | - | - | - | - | - | about 24k lines of C++ | - | H-4 |
| H-6 | Bootstrap stage0 to stage3, fixed point | Missing | - | - | - | - | - | design only (note 9.3) | - | H-1..H-5 |
| H-7 | Share of the compiler in OkayScript | Incomplete | about 948 of 60,000 lines (2%), not in use | - | - | - | - | - | - | H-1..H-5 |
| H-8 | Features a compiler needs | Complete (linux-x64) | yes | - | the lexer uses them | - | - | `os.Args`, `fs.ReadAll` not done on windows-x64 for selfhost | - | - |

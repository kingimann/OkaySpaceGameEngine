# Performance and Benchmarks

This page gives the measured speed of compiled OkayScript against C++ (`g++ -O2`), the speed rule the project keeps
(CLAUDE.md rule 2b), how the benchmark set and the automatic benchmark check work, the numbers for `okay.math` against
the C library, and how to run every measurement yourself. Every number says when and how it was measured. Timings
come from one shared 4-core Linux x86-64 machine with other work running, so single timings move by up to 20%; the
instruction counts of the benchmark check do not move and are the real gate. The plan for beating C++ outright, with what
is done, is [Faster Than C++](Faster-Than-Cpp).

**Contents**

- [Summary](#summary)
- [The speed rule (CLAUDE.md rule 2b)](#the-speed-rule-claudemd-rule-2b)
- [The benchmark set](#the-benchmark-set)
- [Results against C++](#results-against-c)
- [The benchmark check: instruction counts](#the-benchmark-check-instruction-counts)
- [okay.math against the C library](#okaymath-against-the-c-library)
- [Other measurements](#other-measurements)
- [Debug builds and release builds](#debug-builds-and-release-builds)
- [Compile time](#compile-time)
- [Writing fast OkayScript](#writing-fast-okayscript)
- [WebAssembly (wasm32)](#webassembly-wasm32)
- [What is still slow, and why](#what-is-still-slow-and-why)
- [How to run the measurements](#how-to-run-the-measurements)
- [Sources](#sources)

## Summary

| Measure | Target | Result | Measured |
|---|---|---|---|
| Benchmark set, `--release` against `g++ -O2`, geometric mean | at most 1.3x | **1.05x** | 2026-12-04, best of 5, CPU seconds |
| Each benchmark | at most 2x | 11 of 12 within 2x in every run; **matmul** was 1.23x, 2.43x and 2.52x in three runs | 2026-12-04 |
| Output | the same bytes as C++ | the same on all 12 | 2026-12-04 |
| Instruction counts against the stored baseline | at most +2% | +0.00% on every benchmark | 2026-12-04 |
| okay.math against glibc `<cmath>`, geometric mean over 56 functions | 2x (rule 2b's "worked on alongside") | **about 2.1x** in wall clock (2.06 to 2.10 in three runs after the arctangent change; 2.04 to 2.34 in earlier runs) | 2026-12-04, see below |
| Native code against the script VM (fib(30)) | none | about 37x faster (debug build), 60x (`--release`) | 2026-12-04 |

The benchmark target was first met on 2026-12-03 (design note section 32). On the 2026-12-04 runs, matmul's C++ time
itself varied from 0.042 to 0.068 seconds between runs, which moves its ratio across the 2x line; its instruction
count is unchanged since the baseline. It was the benchmark closest to the limit; since round F1 (2026-12-05) its inner loop has no bounds checks
(see [What is still slow](#what-is-still-slow-and-why)).

## The speed rule (CLAUDE.md rule 2b)

The owner's rule (2026-12-03): while a system is below its speed target, no new features are added to it. For
OkayScript the target is: compiled OkayScript with `--release` within **2x** of `g++ -O2` on every benchmark and
**1.3x** on the geometric mean, the same output bit for bit (`okayscript/native/tests/bench/`). It was met on
2026-12-03 (geometric mean about 1.05x), so features continue, but **every change to the OkayScript compiler,
OkayCodegen or `okayscript/okay` runs the benchmark check, and a count above its stored baseline fails it.** If a
benchmark falls out of the target, features stop again until it is back. `okay.math` (outside the target) is worked on
alongside.

## The benchmark set

`okayscript/native/tests/compare/`: each `NAME.okay` has a C++ twin `NAME.cpp` that does the same work and prints the
same checksums (float results are printed as their bits, so "the same" means bit for bit). A twin that uses the
engine's own C++ (`json_bench`, `json_typed_bench`, `raster_bench`) is `tests/okayscript_compare/bench/NAME.cpp`
instead, because nothing under `okayscript/` includes an engine header; `run_compare.sh` looks in both places.
`json_typed_bench` (round E4, 2026-12-05) reads json_bench's 300 KB document 30 times into typed values with okay.json
and writes it back; its C++ twin reads with the engine's `Json.hpp` into a tree and fills the same structs by hand, as
the engine's CookieStore does. Measured here: 0.127 s against 0.090 s (1.40x), and 0.187 s for the same work through
`dynamic` (json_bench). Round M1 (2026-12-05) made `AppendF64`'s shortest digits fixed point (128-bit powers of ten
from a generated table, big integers only when that cannot decide), which had been about half of both: json_bench
0.180 s to 0.129 s (1.14x to 0.83x of g++ -O2), json_typed_bench 0.130 s to 0.091 s (1.37x to 0.86x); against -O3,
0.88x and 0.95x (g++), 0.83x and 0.71x (clang). Best of 7, machine loaded (load average 16), so the times are rough;
the executed instructions (arm64) fell 46.5% and 53.7%.

| Benchmark | What it does |
|---|---|
| `crc_bench` | CRC-32 over a buffer, table driven |
| `dispatch_bench` | calls through function values and a `switch` dispatch |
| `float_bench` | int-to-float, float-to-double and double-to-float conversions and a float square root in a hot loop (added 2026-12-12) |
| `lexer_bench` | the OkayScript lexer's byte classification over 2 MB of text |
| `list_bench` | `List<T>`: push, index, sort with a comparator |
| `map_bench` | `Map<K, V>`: one million inserts, lookups, removals |
| `matmul_bench` | dense matrix multiply with bounds-checked indexes |
| `noise_bench` | the engine's Noise functions (value, Perlin, simplex, Worley) |
| `particles_bench` | a struct-of-fields particle update loop |
| `query_bench` | round E6's queries (Keep, Convert, Total, CountOf, Any, Grouped) and a generic given a lambda, over 10,000,000 numbers |
| `scene_bench` | a 100,000-node scene graph of `class` objects (against `std::shared_ptr`) |
| `string_bench` | `string` building, number formatting, parsing |
| `thread_sum` | four threads hash 200,000,000 numbers (against `std::thread`) |
| `vec3_bench` | a `Vec3` struct with operators |

## Results against C++

`bash okayscript/native/tests/compare/run_compare.sh`, run on 2026-12-04 (load average about 3 on 4 cores): the
OkayScript program built with `okayscript build --release`, the C++ one with `g++ -std=c++17 -O2`; each run 5 times,
the best CPU time (user + system) kept. All 12 outputs were the same bytes.

| Benchmark | OkayScript (s) | C++ -O2 (s) | Ratio |
|---|---:|---:|---:|
| crc_bench | 0.0870 | 0.0973 | 0.89 |
| dispatch_bench | 0.0640 | 0.0524 | 1.22 |
| lexer_bench | 0.0758 | 0.0610 | 1.24 |
| list_bench | 0.0852 | 0.0788 | 1.08 |
| map_bench | 0.1645 | 0.3882 | 0.42 |
| matmul_bench | 0.1057 | 0.0420 | 2.52 |
| noise_bench | 0.0901 | 0.0822 | 1.10 |
| particles_bench | 0.0640 | 0.0538 | 1.19 |
| scene_bench | 0.0536 | 0.0646 | 0.83 |
| string_bench | 0.0192 | 0.0230 | 0.83 |
| thread_sum | 0.1806 | 0.1320 | 1.37 |
| vec3_bench | 0.0233 | 0.0239 | 0.97 |
| **geometric mean** | | | **1.05** |

Two more runs of matmul and vec3 the same day, best of 11: matmul 1.23 and 2.43, vec3 0.94 and 0.71. A ratio below 1
means OkayScript was faster: `map_bench` (our `Map` against `std::unordered_map`) and `scene_bench` (counted objects
against `shared_ptr`) are faster than the C++ versions in these runs.

After the language and arctangent changes of #1552 (2026-12-03/04), the same run gave a geometric mean of **1.06**,
every benchmark within 2x (matmul 1.72, noise 1.65, the rest at most 1.39), all 12 outputs the same bytes, and the
instruction-count check `+0.00%` on every benchmark (run for this page on 2026-12-04).

History (design note 32.2): on 2026-12-03, before the optimizer work of that day, the geometric mean was **2.52x**
(matmul 17.85x, vec3 8.27x); after it, three runs gave 1.04, 1.06 and 1.08.

Round E6 (2026-12-05, design note 70): the same run over 18 benchmarks gave a geometric mean of **1.07**, every one within
2x, all outputs the same bytes: crc 0.98, derive 0.79, dispatch 0.91 (1.22 before: a lambda given to a function now
gets a copy of it that calls the lambda directly), json 1.25, json_typed 1.31, lexer 1.05, list 1.31, map 0.52, matmul
1.45, noise 1.04, particles 1.25, **query_bench 1.32** (0.437 s against 0.331 s), raster 1.33, scene 0.80, string 0.85,
text 1.57, thread_sum 1.36, vec3 0.83. query_bench's queries take the time of the same loops written by hand (their IR
is the same, `tests/same_code/queries.okay`). Its numbers are a sawtooth: with random numbers every filter's branch is a
coin toss, which g++ turns into a conditional move and OkayCodegen does not yet, so a branchy loop is about 3x the C++
there, written as a query or by hand.

Round F1 (2026-12-05, [Faster Than C++](Faster-Than-Cpp)): conditional moves, bounds-check-free loop copies, wide
constants out of loops and two x86-64 peepholes. Over 19 benchmarks (thread_scope_bench came from main that day), best
of 5, on a very loaded machine: geometric mean **0.97 and 1.00** in two runs against `g++ -O2` (1.02 before), **1.06**
against `-O3` (1.05 before), 1.08 against `-O3 -march=native` (15 programs; the float ones print other checksums
there) and 1.04 against `clang++ -O3`. The benchmark check's AArch64 instruction counts fell on 17 of 19 benchmarks
and rose on none (matmul -26.3%, thread_scope -13.0%, thread_sum -9.7%, crc -9.2%, lexer -1.9%; noise and vec3
unchanged), and the stored baseline was lowered to match. The full table is on the Faster Than C++ page.

## The benchmark check: instruction counts

Wall-clock time is too noisy to fail a change on, so `okayscript/native/tests/bench/bench_check.py` counts executed
instructions, which do not depend on the machine's load:

- **AArch64 (the main gate):** every benchmark is built with `okayscript build --release --target linux-arm64` and run
  in OkayCodegen's AArch64 simulator (`build/arm64_run` with `OKAY_ARM64_STEPS=1`). The count is exact and the same on
  every machine.
- **x86-64:** the same benchmark built for linux-x64 and run by `tests/bench/count_insns.cpp` (our own: the CPU's
  retired-instructions counter through `perf_event_open`, user space only, the smallest of 3 runs). Where the counter
  cannot be opened (a virtual machine, `perf_event_paranoid` above 2) this part prints "skipped: no hardware counter"
  and never fails the check. The machine these pages were written on has no counter, so the x86-64 column of the
  baseline is empty (`-`).
- Each benchmark runs at a smaller size than its timed run (a table `SCALE` in the script lowers one or two loop
  bounds); a benchmark without an entry fails loudly.
- A count more than **2%** above `tests/bench/baseline.txt` fails the check. `--update-baseline` rewrites the file and
  may only be used in a change that says why.

It runs in about 35 seconds, from `okayscript/native/build.sh --test` and from `scripts/precheck.sh` (step 4c) when a
change touches `okayscript/native/`, `okayscript/okay/` or `tools/okaycodegen/`. Its output on 2026-12-04:

```text
bench_check: x64 skipped: no hardware counter (perf_event_open refused); arm64 counts only
| benchmark | arm64 baseline | arm64 now | change | x64 baseline | x64 now | change |
| crc_bench | 170613340 | 170613340 | +0.00% | - | - |  |
| dispatch_bench | 121315458 | 121315458 | +0.00% | - | - |  |
| lexer_bench | 68436555 | 68436555 | +0.00% | - | - |  |
| list_bench | 64847333 | 64847333 | +0.00% | - | - |  |
| map_bench | 159271885 | 159271885 | +0.00% | - | - |  |
| matmul_bench | 497499556 | 497499556 | +0.00% | - | - |  |
| noise_bench | 190901968 | 190901968 | +0.00% | - | - |  |
| particles_bench | 208428772 | 208428772 | +0.00% | - | - |  |
| scene_bench | 40086839 | 40086839 | +0.00% | - | - |  |
| string_bench | 91905404 | 91905404 | +0.00% | - | - |  |
| thread_sum | 292182275 | 292182275 | +0.00% | - | - |  |
| vec3_bench | 27684856 | 27684856 | +0.00% | - | - |  |
bench_check: no benchmark more than 2% above its baseline
```

The check was itself tested by turning one optimization off on purpose (the register hint of design note 32.1 step
12): vec3 +23.7% and particles +17.0% x86-64 instructions were reported.

## okay.math against the C library

**Status:** accuracy **Implemented** (every function within 1 ulp of glibc or closer to the true value, on 1,000,000
inputs per function, all three targets); speed **Incomplete** (above the 2x goal).

`okay.math` is written in OkayScript from the IEEE 754 definitions and published series (no C library code). How it
compares with glibc 2.39's `<cmath>`, wall clock, `--release`, geometric mean over the 56 functions (28 `double`, 28 `float`):

| Date | Ratio to `<cmath>` | What changed (design note section) |
|---|---:|---|
| 2026-12-02 | about 15x | first version (24) |
| 2026-12-03 | about 6x | floats in registers (26) |
| 2026-12-03 | 3.6x | the general optimizer work (32) |
| 2026-12-03 | 3.0x | float constant pool, value ranges, branch fixes (39) |
| 2026-12-03 | 2.34x | `float` functions computed in `float` precision (43) |
| 2026-12-03 | 2.04 to 2.29x | jump tables for `switch` (45; the change was smaller than the noise) |
| 2026-12-04 | 2.21x | no change; one run of `run_math.sh --bench --count 2000` for this page |
| **2026-12-04** | **2.06 to 2.10x** | one division in the arctangent core (46: Asin, Acos, Atan, Atan2 13-22% faster); three runs for this page |

Some functions from the first 2026-12-04 run (ns per call, `--release` / `<cmath>`): Sin 1.21x, Cos 1.44x, Exp 0.97x,
Pow 1.66x, Log 2.48x, Atan 3.81x, Asin 5.42x, LogF32 3.45x. After the arctangent change, over three runs: Atan 3.14 to
3.28x, Asin 3.77 to 4.94x, Acos 3.71 to 5.53x, Atan2 1.37 to 1.48x (single functions move a lot between runs on this
machine). Executed instructions per call give a steadier picture:
2.24x on the geometric mean with the 56-way dispatch of the timing harness counted in (39.2), 1.25x in a harness that
calls each function directly (43). What is left is mostly the double-double arithmetic Asin, Acos, Atan and Log use
for their last bit, and the copies of two-address SSE code.

## Other measurements

| What | Result | Source |
|---|---|---|
| fib(30), recursive, native against the script VM | native 0.0088 s (debug), 0.0053 s (`--release`); VM 0.32 s (the VM as built by `native/build.sh`, `-O1`) | measured 2026-12-04, best of 5, CPU seconds |
| The engine's Noise ported to OkayScript, against the C++ original | 1.1x to 2.4x (1.6x geometric mean); bit-identical on 100,000 inputs per function | design note 26.2, re-measured 2026-12-03 |
| okay.fs walk of the source tree, against C++ `<filesystem>` | about 4x (0.089 s against 0.022 s): the per-byte hashing loop | design note 28.4, 2026-12-03 |
| The self-hosted lexer against the C++ lexer | 11 to 23 times slower | design note 27, 2026-12-03 |
| A program with no threads, after threads were added | not slower (the thread support costs nothing until used) | design note 30.4 |
| Typed errors on the path that works | no measurable cost (the error comes back in a register) | design note 35.5 |
| Float conversions in a loop (2026-12-12, in review on `claude/okayscript-codegen-float`) | `float_bench`: 1.76x of `g++ -O2` before, 1.22x after (0.130 s to 0.090 s); a loop of `int` to `float`, `float` to `double`, a `double` product and back to `float`: 4.6 to 1.2 ns a step. The same output bits before and after | measured 2026-12-12, best of 5 (compare) and of 7, CPU seconds, machine loaded |

The float change (2026-12-12): CVTSS2SD, CVTSD2SS and SQRTSS/SQRTSD, like CVTSI2SS/SD, write only the low lanes of
their xmm register and keep the rest, so the CPU makes them wait for the register's previous value; in a loop that
chained each step's conversion onto the last step's sum. OkayCodegen now clears the destination first with XORPS of
the register with itself (the zeroing idiom, which waits on nothing), unless the operand is already in that register.
Only the unused upper lanes change, so every result is the same bits. Plain float loops (`acc = acc + x`, `x = x * k`)
and `math.Log` on a float were measured too and were already as fast as their `double` versions; earlier reports of
float loops 2.7x slower came from values near the float range's end, not from the code.

The fib program (it prints the 30th Fibonacci number):

```okayscript run flags=--release
function Fib(long n) -> long {
    if (n < 2) {
        return n
    }
    return Fib(n - 1) + Fib(n - 2)
}

print(Fib(30))
```

```output
832040
```

## Debug builds and release builds

The ratios above are for `--release`. A debug build (the default) is slower because:

- every `+ - *` on integers carries an overflow check and a branch;
- the optimizer runs at level 1: no inlining and no loop-invariant code motion, so small functions (`List.Get`,
  `okay.math`'s helpers) are real calls;
- every class object carries an extra word for the leak report.

The okay.math run of 2026-12-04 shows the gap: Pow 45 ns debug against 30 ns release, Hypot 44 against 20,
IsFinite 17 against 2. Measure with `--release`. `-O` (since 2026-12-08) gives the optimizer of `--release` with the
overflow checks of a debug build, so only the checks cost extra.

## Compile time

Measured 2026-12-08 on the shared machine (other builds running, so about 20% noise; best of 3 wall-clock runs, peak
memory of the compiler, size of the program written), main before the change against the branch
`claude/okayscript-compile-speed` (design note 115). The chain files are a function calling the next, 7 lines each;
the fan-out file is 300 small functions each called from 4 big ones (both written by
`okayscript/native/tests/compile_time/gen_stress.py`).

| Program | Build | Before | After |
|---|---|---|---|
| hello world (1 line) | default | 0.20 s, 0.32 MB program | 0.07 s, 0.09 MB |
| hello world | `--release` | 0.94 s, 0.35 MB | 0.09 s, 0.05 MB |
| json_bench (52 lines) | default | 0.31 s | 0.19 s |
| json_bench | `--release` | 2.92 s, 93 MB | 1.21 s, 67 MB |
| chain, 250 deep (1,750 lines) | `--release` | 1.80 s, 126 MB, 1.58 MB program | 0.23 s, 44 MB, 0.31 MB |
| chain, 500 deep | `--release` | 2.97 s, 241 MB, 3.11 MB | 0.23 s, 48 MB, 0.38 MB |
| chain, 2,000 deep (14,000 lines) | `--release` | 10.65 s, 925 MB, 12.31 MB | 0.32 s, 67 MB, 0.80 MB |
| fan-out, 300 (3,000 lines) | default | 2.42 s, 263 MB | 1.14 s, 159 MB |
| fan-out, 300 | `--release` | 2.74 s, 369 MB | 1.02 s, 114 MB |
| fan-out, 300 | `-O` | (no `-O` before) | 3.2 s, 160 MB |

The audit on main 2877ea1ca measured the 2,000-deep chain at 354 s and 1.1 GB on a busier machine; the size and
memory match these runs. What changed:

- **Unreachable functions are left out before optimizing.** Every program carried the whole standard library it
  imports through the optimizer and into the file; now only what `main` reaches is optimized and written. This is
  where a small program's `--release` time went.
- **Inlining has a total for the whole program**: three times the program's size, at least 40,000 instructions. The
  per-caller limit (1,200 per pass) stays; without a total, a program of many small functions calling each other grew
  by that much in every function. No benchmark comes near the total (json_typed uses 17,372 of 40,000).
- **The optimizer's slow parts on big functions**: the constant propagation walks a block again only when what flows
  into it changed; the redundancy pass moves its table to a block's last child instead of copying it; a cut block gives
  back its room after inlining. All three give exactly the same code (checked: the same `--ir`, function by function,
  for the 19 benchmarks and 414 test programs, default and `--release`).

`okayscript/native/tests/compile_time/run_compile_time.py` (in `build.sh --test`) builds the 2,000-deep chain and
the fan-out with `--no-opt`, `-O` and `--release` and fails a build that takes over 30 s, uses over 300 MB, or
writes a program over 3 times the `--no-opt` one. `OKAYCODEGEN_TIME=1` prints each phase's time and peak memory.

## Writing fast OkayScript

These follow from how the compiler works today ([Compiler Architecture](Compiler-Architecture#6-the-optimizer)):

- **Build with `--release` for measurements and shipping.** It also wraps integer overflow instead of panicking, so use
  the wrapping operators `+%`, `-%`, `*%` or `--release` deliberately where wrapping is the meaning.
- **Index with the loop variable you test.** `for (unsigned long i = 0; i < a.length; i++) { a[i] }` loses its bounds check (the
  loop test already decided it); `a[i * n + j]` keeps it.
- **Prefer arrays and structs held by value in hot loops.** Fields of a local struct are kept in registers when its
  address is only used for fixed offsets.
- **Keep hot functions small** (under about 80 IR instructions for a leaf called in a loop): they are inlined in
  `--release`. `return if (c) a else b` and an `if` with a `return` on each side compile to the same code (the
  compiler's tests check it, `okayscript/native/tests/same_code/`), so write whichever reads better. A leaf called in
  a loop is inlined only up to 24 blocks: `okay.core.Utf8Decode` checks each byte in turn without a loop for this
  reason.
- **Fewer values alive at once in the hottest loop.** Values that do not fit the 11 general registers wait in memory;
  `engine/core/base64.okay` joins four table values into one number as it reads them (a value outside the alphabet
  is -1, which keeps the sum negative) instead of keeping all four; its lenient decoder went from 1.6x to 0.85x the
  C++ time on its author's machine (re-measured on another, busier one on 2026-12-05: 1.2-1.3x after two groups a turn, so the engine keeps the
  C++ lenient decoder for now).
- **`switch` on close-together values** becomes a jump table (one compare and one jump).
- **Function values and interfaces:** a function value passed to a function that calls it is inlined when the callee is
  inlined (round I1), and an interface call with one or two implementations becomes a tested direct call. A call through
  an interface with three or more implementations, or a function value kept in a data structure, still pays a call.
- **`class` objects cost a count update per copy**; pass them as plain (read) parameters, which borrow without
  counting.

## Interprocedural optimizations (round I1)

**Status: Implemented** (2026-12-05) in OkayCodegen's optimizer (`tools/okaycodegen/opt/`), at level 2 (`--release`).
They run inside the inlining step, so every front end gets them. What each does, and its limits:

| Pass | File | What it does | Limits (honest) |
|---|---|---|---|
| Constant tables | `opt/devirt.cpp` | A load from a read-only global at a fixed offset becomes the constant, or the symbol stored there. A call through an interface whose table is known at the call site becomes a direct call. | Only fixed offsets; a 4-byte float load stays a load. |
| Known function values | `opt/devirt.cpp` | A call through a register that only ever holds one function's address becomes a direct call, which the inliner can copy in. | The address must reach the call through copies only. |
| Guarded devirtualization | `opt/devirt.cpp` | A call through a vtable (`fn = [[object] + k]`) whose possible targets (the functions the module's read-only tables hold at offset `k`, with the same argument registers) number at most 2 becomes "if fn == &F, call F directly", with the original call kept for any other value. One target is the "one implementation in the whole program" case; the test stays because the IR cannot prove no other table exists (two instructions, always predicted). | Measured: 3 targets cost more than the call (+4% instructions on arm64), so 3 or more are left alone. Only callees small enough to inline (48 instructions). |
| Inliner call-site context | `opt/inline.cpp` | Each instruction of the callee that a constant argument decides lets a dearer callee in (4 per instruction, up to 64). A callee given a function's address that it calls is inlined up to 120 (then the call is direct and inlined too). A callee called in a loop that has a path to its return without any call (`List.Push`: the call only when the list grows) is inlined up to 30. | No profile: "hot" means "inside a loop". Recursive callees are never copied into themselves; mutual recursion is copied a bounded number of times (two rounds, one copy per call per round). |
| Compile-time calls | `opt/ctfe.cpp` | A call with constant arguments (integers, or float bits since round M1) is run while compiling and replaced by its result when that run is pure: its own stack slots, read-only tables, other such calls; float operations through `foldFloatConstant` below. | Abandoned (the call stays) on any store elsewhere, writable global, float result `foldFloatConstant` refuses, division that would trap, panic path (an overflow or bounds check), uninitialised stack read, 24 nested calls or 200,000 steps. |
| Float constant folding | `opt/scalar.cpp` (`foldFloatConstant`) | Round M1: a float add, subtract, multiply, divide, square root, sign flip, compare or conversion whose operands are known constants (also through registers that hold one) becomes its result, one IEEE 754 operation at a time on the compiler's host, so the bits are what x86-64 (SSE2) and arm64 compute: round to nearest even, subnormals kept, -0 kept, 1/0 is inf. | Not folded: a NaN operand or result (x86-64 and arm64 write different NaN bits) and a float-to-integer conversion out of range (the two targets differ; the front end's own range check stays). No algebra on floats (x*1, x+0 are not removed: x+0 changes -0). Folded only in the pass's rewriting walk, with the settled facts: folding while the analysis runs was optimistic and cost noise_bench and raster_bench a few copies. particles_bench: -3.84% instructions (a `float` product of constants left in its loop); the other benchmarks do not move. |
| Heap blocks to the stack | `opt/escape.cpp` | A constant-size block from `okay.mem.Alloc` (at most 256 bytes) whose address never escapes the function, and that is freed on every path, becomes a stack slot (and then registers). | The benchmark set has almost no such blocks after inlining (checked by a scan of the IR), so it changes no benchmark today. Reference-count removal and reuse of temporaries in loops are **Planned**. |
| Wider scalar replacement | `opt/promote.cpp` | A 4-byte access inside an 8-byte field (an optional's tag, copied as whole words) no longer keeps the slot in memory: the read shifts and narrows, the write masks in the new bytes. | A partial write needs the field written before it. |

Written from: Dean, Grove and Chambers, "Optimization of Object-Oriented Programs Using Static Class Hierarchy Analysis"
(1995); Hölzle and Ungar on receiver class prediction (1994); Choi, Gupta, Serrano, Sreedhar and Midkiff, "Escape
Analysis for Java" (1999); Jones, Gomard and Sestoft, "Partial Evaluation and Automatic Program Generation" (1993);
Muchnick, "Advanced Compiler Design and Implementation" (scalar replacement). Our own code; nothing copied from LLVM,
GCC or another compiler.

Executed AArch64 instructions (the benchmark check's sizes, `bench_check.py`), before and after, 2026-12-05. Every output
was the same bytes:

| Benchmark | Before | After | Change |
|---|---:|---:|---:|
| crc_bench | 170613340 | 170613245 | -0.00% |
| derive_bench | 186620147 | 186619950 | -0.00% |
| dispatch_bench | 77065457 | 76905387 | -0.21% |
| json_bench | 585377162 | 582672410 | -0.46% |
| json_typed_bench | 507250214 | 507105794 | -0.03% |
| lexer_bench | 63314357 | 63314213 | -0.00% |
| list_bench | 64847333 | 64747118 | -0.15% |
| map_bench | 159271885 | 159271885 | +0.00% |
| matmul_bench | 497499556 | 497498758 | -0.00% |
| noise_bench | 190901968 | 188935922 | -1.03% |
| particles_bench | 208428772 | 208428632 | -0.00% |
| query_bench | 727968196 | 701965005 | -3.57% |
| raster_bench | 41882342 | 41882342 | +0.00% |
| scene_bench | 39872019 | 36155034 | -9.32% |
| string_bench | 89775997 | 89775997 | +0.00% |
| text_bench | 43791473 | 42543401 | -2.85% |
| thread_scope_bench | 387129362 | 387133350 | +0.00% |
| thread_sum | 248361760 | 248361767 | +0.00% |
| vec3_bench | 27684856 | 27684856 | +0.00% |

Wall-clock ratios (OkayScript time / C++ time, `run_compare.sh`, best of 5 CPU seconds, 2026-12-05) on the shared
4-core machine with a load average of 15 to 20 from other agents' builds. At that load single ratios move by 20% to 40%
between runs (the C++ side of map_bench measured 0.41 s and 0.73 s in two runs a few minutes apart; matmul's C++ time
0.029 s to 0.044 s), so these numbers do not show the change: the instruction counts above do. "before" is the compiler
of the branch point, "after" this round; all 19 outputs were the same bytes in every run.

| Benchmark | before / g++ -O2 | after / g++ -O2 | after / g++ -O3 | after / clang++ -O2 |
|---|---:|---:|---:|---:|
| crc_bench | 0.98 | 0.99 | 0.99 | 0.98 |
| derive_bench | 0.67 | 0.81 | 0.71 | 0.62 |
| dispatch_bench | 0.88 | 0.89 | 0.68 | 0.89 |
| json_bench | 1.23 | 1.39 | 1.28 | 1.16 |
| json_typed_bench | 1.27 | 1.22 | 1.49 | 1.33 |
| lexer_bench | 1.07 | 1.04 | 1.06 | 1.07 |
| list_bench | 1.30 | 1.33 | 1.33 | 1.28 |
| map_bench | 0.33 | 0.43 | 0.31 | 0.23 |
| matmul_bench | 1.55 | 1.54 | 2.20 | 2.35 |
| noise_bench | 1.03 | 1.05 | 1.02 | 1.20 |
| particles_bench | 1.22 | 1.23 | 1.22 | 1.30 |
| query_bench | 1.26 | 0.99 | 1.29 | 1.54 |
| raster_bench | 1.31 | 1.33 | 1.37 | 1.29 |
| scene_bench | 0.58 | 0.78 | 0.70 | 0.73 |
| string_bench | 0.91 | 0.88 | 0.84 | 0.82 |
| text_bench | 1.74 | 1.65 | 1.64 | 1.74 |
| thread_scope_bench | 1.38 | 1.37 | 1.57 | 1.13 |
| thread_sum | 0.99 | 1.05 | 1.06 | 1.33 |
| vec3_bench | 0.85 | 0.85 | 0.82 | 0.85 |
| **geometric mean** | **1.02** | **1.05** | **1.05** | **1.05** |

Two counts rose by a negligible amount: thread_scope_bench (+3,988 instructions, +0.001%) and thread_sum (+7): a
thread handle's destructor, which has a path without a call, is now inlined inside a loop where that path is the rare
one. The goal of 0.90x against fully optimized C++ is **not reached** by this round (geometric mean about 1.05 in
these runs); see [What is still slow](#what-is-still-slow-and-why).

## WebAssembly (wasm32)

The same benchmarks built with `okayscript build --release --target wasm32` and run in headless Chromium, against the
native linux-x64 program (`okayscript/native/tests/wasm/measure.sh`; 2026-12-12, one run each on the shared machine,
so single numbers move by 10 to 30%). Every output is byte for byte the native one. **Geometric mean: 1.27x native**
(was 2.06x the same day, before the two changes below). The native speed rule (rule 2b) is for native code; wasm32 has no
target of its own yet.

| Benchmark | wasm ms | native ms | wasm / native |
|---|---|---|---|
| crc_bench | 134 | 93 | 1.45 |
| derive_bench | 190 | 174 | 1.09 |
| dispatch_bench | 65 | 52 | 1.23 |
| float_bench | 110 | 97 | 1.13 |
| json_bench | 172 | 130 | 1.32 |
| json_typed_bench | 142 | 92 | 1.54 |
| lexer_bench | 90 | 71 | 1.27 |
| list_bench | 100 | 89 | 1.12 |
| map_bench | 213 | 194 | 1.10 |
| matmul_bench | 117 | 65 | 1.80 |
| noise_bench | 125 | 95 | 1.31 |
| particles_bench | 81 | 62 | 1.31 |
| query_bench | 786 | 672 | 1.17 |
| raster_bench | 1066 | 1050 | 1.02 |
| scene_bench | 90 | 68 | 1.32 |
| string_bench | 39 | 26 | 1.52 |
| text_bench | 134 | 100 | 1.34 |
| vec3_bench | 25 | 24 | 1.05 |

Why it was slower, and what changed: V8 runs a WebAssembly function first with its quick baseline compiler and uses
its optimizing compiler only from the function's next call; a loop that is already running keeps its code. The loops
of `main` (called once) therefore never ran optimized. Since 2026-12-12 the wasm32 back end moves the outer loops of
functions that run once into functions of their own that give control back now and then, so they are called again
and run optimized (matmul 326 to 129 ms, dispatch 143 to 71, map 498 to 268). Design and checks:
`docs/design/okayscript_wasm.md` section 7.1. Then a compare that only feeds the branch after it is tested by the branch directly, not widened to a
64-bit 0 or 1 and kept in a local (matmul about 117 to 90 ms in Node). Writing advice: hot work in a function that is called many times is
optimized soonest in a browser.

## What is still slow, and why

From design note 32.3, 34.4 and 39 and the [Faster Than C++](Faster-Than-Cpp) plan:

- **matmul**: since round F1 (2026-12-05) its inner loop has no bounds checks (loop versioning) and runs in about
  1.27x the C++ `-O2` time (best of 7; was 1.47x); the rest is addressing work (`base + (k*n + j) * 8` recomputed per
  element) and float loads that are not folded into the multiply. `g++ -O3` vectorizes the loop and is about 1.8x
  faster than us. See [Faster Than C++](Faster-Than-Cpp) M3, M5 and B1.
- **query**: since round F1 a small `if` in a loop is a conditional move (no mispredictions on random data), but on
  well-predicted data it does about 10% more instructions than the branch did; a quiet-machine timing is still due.
- **list, dispatch**: a call through a function value per element; specializing a generic function for a known
  function value would inline it.

- **dispatch**: three `Shape` implementations, so the interface calls stay indirect (round I1 tests at most two
  targets; three measured slower than the call).
- **lexer**: byte classification goes through `string.At` with its bounds check.
- **AArch64** gains less from the optimizer than x86-64: no division by a constant, no addressing-mode folding, no
  float literal pool yet.
- **Struct results** come back through memory, not registers (this keeps `okay.math`'s double-double values in memory).

## How to run the measurements

Build the compiler first (`JOBS=2 bash okayscript/native/build.sh`).

```text
bash okayscript/native/tests/compare/run_compare.sh                  # every benchmark against g++ -O2, best of 5
RUNS=11 ONLY="matmul_bench vec3_bench" bash okayscript/native/tests/compare/run_compare.sh
KEEP=/some/dir bash okayscript/native/tests/compare/run_compare.sh   # keep the built programs
python3 okayscript/native/tests/bench/bench_check.py                 # the instruction-count check (about 35 s)
python3 okayscript/native/tests/bench/bench_check.py --only vec3_bench --no-x64
bash okayscript/native/tests/math/run_math.sh --bench --count 2000   # okay.math accuracy and time per function
bash okayscript/native/tests/math/run_math.sh --quick                # accuracy only, 20,000 inputs (what --test runs)
```

`run_math.sh --bench` prints one `time` line per function (`okay.math ... ns (debug), ... ns (--release); <cmath> ...
ns per call`); it does not print a mean, so the geometric means on this page were computed from those lines. Use a
quiet machine, and repeat a run before believing a single ratio.

## Sources

- The rule: CLAUDE.md rule 2b.
- The benchmark set and its runner: `okayscript/native/tests/compare/` (`run_compare.sh`, `*_bench.okay`, `*_bench.cpp`), and
  `tests/okayscript_compare/bench/` for the C++ twins that use engine code.
- The check: `okayscript/native/tests/bench/bench_check.py`, `baseline.txt`, `count_insns.cpp`.
- okay.math: `okayscript/okay/math.okay`, `okayscript/native/tests/math/run_math.sh`, `math_ref.cpp`.
- History and analysis: `docs/scripting/okayscript_systems_design.md` sections 24, 26, 32 (the speed target), 34
  (standard library speed), 39 and 43 (okay.math), 45 (jump tables), 46 (arctangent); `STATUS.md` (the OkayScript row).
- Measurements dated 2026-12-04 were made for this page with the compiler of this wiki's base commit; the ones marked
  "after #1552" or "after the arctangent change" with main after #1552 (commit `4079e024f`).

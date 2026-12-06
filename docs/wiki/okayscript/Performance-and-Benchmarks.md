# Performance and Benchmarks

This page gives the measured speed of compiled OkayScript against C++ (`g++ -O2`), the speed rule the project keeps
(CLAUDE.md rule 2b), how the benchmark set and the automatic benchmark check work, the numbers for `okay.math` against
the C library, and how to run every measurement yourself. Every number says when and how it was measured. Timings
come from one shared 4-core Linux x86-64 machine with other work running, so single timings move by up to 20%; the
instruction counts of the benchmark check do not move and are the real gate.

**Contents**

- [Summary](#summary)
- [The speed rule (CLAUDE.md rule 2b)](#the-speed-rule-claudemd-rule-2b)
- [The benchmark set](#the-benchmark-set)
- [Results against C++](#results-against-c)
- [Profile-guided builds and the other C++ settings](#profile-guided-builds-and-the-other-c-settings)
- [The benchmark check: instruction counts](#the-benchmark-check-instruction-counts)
- [okay.math against the C library](#okaymath-against-the-c-library)
- [Other measurements](#other-measurements)
- [Debug builds and release builds](#debug-builds-and-release-builds)
- [Writing fast OkayScript](#writing-fast-okayscript)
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
| `--release` and `--profile-use` against `g++ -O2`, and the owner's 2026-12-05 goal of 0.90x of fully optimized C++ | 0.90x | **1.04x** and **1.03x**; g++ -O3 0.98x, g++ PGO 0.98x: goal not reached ([below](#profile-guided-builds-and-the-other-c-settings)) | 2026-12-05, interleaved best of 7 |
| Native code against the script VM (fib(30)) | none | about 37x faster (debug build), 60x (`--release`) | 2026-12-04 |

The benchmark target was first met on 2026-12-03 (design note section 32). On the 2026-12-04 runs, matmul's C++ time
itself varied from 0.042 to 0.068 seconds between runs, which moves its ratio across the 2x line; its instruction
count is unchanged since the baseline. It is the benchmark closest to the limit (its inner loop keeps two bounds checks,
see [What is still slow](#what-is-still-slow-and-why)).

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
`dynamic` (json_bench); most of the writing time on both sides of OkayScript is `AppendF64`'s shortest digits.

| Benchmark | What it does |
|---|---|
| `crc_bench` | CRC-32 over a buffer, table driven |
| `dispatch_bench` | calls through function values and a `switch` dispatch |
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

## Profile-guided builds and the other C++ settings

Design note P (branch `claude2/okayscript-pgo-lto`, 2026-12-05). `run_compare.sh` now also times `g++ -O3`,
`g++ -O2 -flto`, g++'s own profile-guided build (`-fprofile-generate`, one training run, `-fprofile-use`) and an
OkayScript profile-guided build (`--profile-generate`, one training run, `--profile-use`), and checks every one's
output against the C++ one. The programs of one benchmark take turns (one run of each, 7 rounds), so a change in the
machine's load falls on all of them alike. Run on 2026-12-05 with a load average of about 15 on 4 cores, so single
numbers still move by 5 to 10% ("spread" is how far the slowest `--release` run was from the best); all 19 outputs the
same bytes in every column.

| benchmark | OkayScript s | C++ -O2 s | ratio | spread | g++ -O3 s | g++ -O2 -flto s | g++ PGO s | OkayScript PGO s | PGO ratio | OkayScript PGO / g++ PGO |
|---|---|---|---|---|---|---|---|---|---|---|
| crc_bench | 0.0872 | 0.0878 | 0.99 | 15% | 0.0873 | 0.0875 | 0.0878 | 0.0869 | 0.99 | 0.99 |
| derive_bench | 0.1473 | 0.1866 | 0.79 | 43% | 0.1736 | 0.1968 | 0.1974 | 0.1510 | 0.81 | 0.76 |
| dispatch_bench | 0.0477 | 0.0527 | 0.91 | 3% | 0.0645 | 0.0621 | 0.0527 | 0.0484 | 0.92 | 0.92 |
| json_bench | 0.1782 | 0.1647 | 1.08 | 24% | 0.1446 | 0.1407 | 0.1451 | 0.1516 | 0.92 | 1.04 |
| json_typed_bench | 0.1366 | 0.0966 | 1.41 | 25% | 0.0919 | 0.0935 | 0.0930 | 0.1185 | 1.23 | 1.27 |
| lexer_bench | 0.0670 | 0.0638 | 1.05 | 6% | 0.0611 | 0.0643 | 0.0662 | 0.0685 | 1.07 | 1.03 |
| list_bench | 0.0923 | 0.0693 | 1.33 | 9% | 0.0715 | 0.0705 | 0.0709 | 0.0880 | 1.27 | 1.24 |
| map_bench | 0.1633 | 0.5021 | 0.33 | 31% | 0.5054 | 0.5104 | 0.5008 | 0.1700 | 0.34 | 0.34 |
| matmul_bench | 0.0691 | 0.0446 | 1.55 | 18% | 0.0304 | 0.0465 | 0.0311 | 0.0742 | 1.66 | 2.39 |
| noise_bench | 0.0953 | 0.0891 | 1.07 | 3% | 0.0911 | 0.0890 | 0.0888 | 0.0886 | 0.99 | 1.00 |
| particles_bench | 0.0612 | 0.0507 | 1.21 | 24% | 0.0516 | 0.0508 | 0.0494 | 0.0642 | 1.27 | 1.30 |
| query_bench | 0.5833 | 0.4696 | 1.24 | 36% | 0.4921 | 0.4570 | 0.4594 | 0.5839 | 1.24 | 1.27 |
| raster_bench | 1.0194 | 0.7885 | 1.29 | 12% | 0.7728 | 0.7658 | 0.8066 | 1.0146 | 1.29 | 1.26 |
| scene_bench | 0.0504 | 0.0692 | 0.73 | 60% | 0.0707 | 0.0762 | 0.0718 | 0.0534 | 0.77 | 0.74 |
| string_bench | 0.0213 | 0.0243 | 0.88 | 4% | 0.0242 | 0.0256 | 0.0255 | 0.0207 | 0.85 | 0.81 |
| text_bench | 0.0877 | 0.0550 | 1.59 | 11% | 0.0548 | 0.0544 | 0.0537 | 0.0839 | 1.53 | 1.56 |
| thread_scope_bench | 0.4948 | 0.3314 | 1.49 | 22% | 0.3177 | 0.3303 | 0.3300 | 0.5078 | 1.53 | 1.54 |
| thread_sum | 0.1293 | 0.1301 | 0.99 | 16% | 0.1374 | 0.1194 | 0.1336 | 0.1327 | 1.02 | 0.99 |
| vec3_bench | 0.0192 | 0.0233 | 0.82 | 6% | 0.0235 | 0.0231 | 0.0233 | 0.0194 | 0.83 | 0.83 |
| geometric mean (ratio to g++ -O2) | | | 1.04 | | 0.98 | 1.00 | 0.98 | | 1.03 | 1.05 |

What it means:

- **`--release` against `g++ -O2`: 1.04x** (geometric mean over 19). Against the best C++ setting here (`-O3` or g++'s
  PGO, both 0.98x of `-O2`) OkayScript is about 6% slower on average. The owner's goal (0.90x of fully optimized C++)
  is **not reached**.
- **OkayScript PGO: 1.03x of `g++ -O2`, 1.05x of g++ PGO.** Measured the other way, against the compiler before this
  branch (both interleaved, best of 9, all 19): `--release` 0.999 (no change), `--profile-use` **0.984** (1.6% faster).
  Wins that repeat in every run: json 0.87, json_typed 0.88, text 0.91, list 0.97, scene 0.97. Losses that repeat:
  particles 1.06 to 1.07 (its hot loop's blocks are reordered; the cause is not found yet). Others move either way
  within the noise (matmul 1.02 to 1.09, dispatch 1.02 to 1.06).
- **Whole-program removal** (`--release`) makes programs smaller, not faster: the benchmarks' instruction counts are
  `+0.00%`. The compiler already sees the whole program (every module and `okay.*` in one unit), so inlining across
  modules was already done; `-flto` gives g++ about what OkayScript always had (1.00x of `-O2` here).
- **Code alignment** (16 bytes for functions and, in `--release`, loop tops on x86-64) measured within noise
  (about 1%); it is kept because it takes away one cause of 5 to 10% swings between unrelated builds.
- **Not done**: struct field reordering, hot and cold splitting into another section, an internal calling convention
  and prefetching (design note P.5 says why).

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
IsFinite 17 against 2. Measure with `--release`.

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
  compiler's tests check it, `okayscript/native/tests/same_code/`), so write whichever reads better.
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
| Compile-time calls | `opt/ctfe.cpp` | A call with constant integer arguments is run while compiling and replaced by its result when that run is pure: integers only, its own stack slots, read-only tables, other such calls. | Abandoned (the call stays) on any store elsewhere, writable global, float operation, division that would trap, panic path (an overflow or bounds check), uninitialised stack read, 24 nested calls or 200,000 steps. Floats are not folded because the scalar passes do not fold them either. |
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

## What is still slow, and why

From design note 32.3, 34.4 and 39 (all **Planned** compiler work):

- **matmul**: two bounds checks stay in the inner loop (`c[i*n+j]`, `b[k*n+j]`). Loop versioning (one check of the
  whole range before the loop) would remove them.
- **dispatch**: three `Shape` implementations, so the interface calls stay indirect (round I1 tests at most two
  targets; three measured slower than the call).
- **lexer**: byte classification goes through `string.At` with its bounds check.
- **AArch64** gains less from the optimizer than x86-64: no division by a constant, no addressing-mode folding, no
  float literal pool yet.
- **Struct results** come back through memory, not registers (this keeps `okay.math`'s double-double values in memory).

## How to run the measurements

Build the compiler first (`JOBS=2 bash okayscript/native/build.sh`).

```text
bash okayscript/native/tests/compare/run_compare.sh                  # every benchmark: g++ -O2, -O3, -flto, PGO, OkayScript --release and PGO
QUICK=1 bash okayscript/native/tests/compare/run_compare.sh          # only OkayScript --release against g++ -O2 (faster)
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

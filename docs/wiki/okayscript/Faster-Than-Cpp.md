# Faster Than C++

The owner's goal (2026-12-05): "I want speed [to] be faster than C++. Look at how we can do that." This page is the
plan: where compiled OkayScript can honestly beat C++ because of what the language knows, where it must at least do
what a C++ compiler does, and the order of the work, with the expected gain, the benchmarks each item moves and its
risk. It also says what is done, with measurements. The measurements themselves, and how to repeat them, are on
[Performance and Benchmarks](Performance-and-Benchmarks).

**Contents**

- [The goal, exactly](#the-goal-exactly)
- [Where we stand](#where-we-stand)
- [Done in round F1](#done-in-round-f1)
- [Where OkayScript can beat C++](#where-okayscript-can-beat-c)
- [Where OkayScript must at least match C++](#where-okayscript-must-at-least-match-c)
- [The order of the work](#the-order-of-the-work)
- [Try it](#try-it)
- [Sources](#sources)

## The goal, exactly

- Compiled OkayScript (`okayscript build --release`) against the same program in C++ built with `g++ -std=c++17 -O2`,
  over the benchmark set of [Performance and Benchmarks](Performance-and-Benchmarks#the-benchmark-set) (18 programs):
  the **geometric mean of the time ratios below 1.0**.
- No benchmark slower than its ratio before the work started.
- The same comparison against `g++ -O3` is reported too, honestly, even where it is worse.
- No cheating: each C++ twin stays as a C++ programmer would write it, built at `-O2`, and both print the same bytes.

Timings come from one shared 4-core machine with other work on it (load average 8 to 11 during this round), so a
single ratio moves by up to 20%. The instruction counts of the benchmark check do not move, and they are the gate; the
time ratios are reported as measured, best of 5 runs.

## Where we stand

Time ratios (OkayScript time divided by C++ time; below 1.0 means OkayScript is faster) measured on 2026-12-05 before
round F1 with `run_compare.sh`, best of 5 CPU seconds per program, `CXXOPT=-O3` for the second column. Instruction
counts are the benchmark check's AArch64 counts (`bench_check.py`, our simulator) before and after round F1; they are
exact and repeatable.

| Benchmark | Before F1, vs -O2 | Before F1, vs -O3 | AArch64 instructions before | after F1 | change |
|---|---:|---:|---:|---:|---:|
| crc_bench | 0.97 | 0.98 | 170,613,340 | 154,874,991 | -9.22% |
| derive_bench | 0.83 | 0.75 | 186,620,147 | 186,143,237 | -0.26% |
| dispatch_bench | 0.89 | 0.74 | 77,065,457 | 77,065,254 | -0.00% |
| json_bench | 1.22 | 1.21 | 585,377,162 | 582,167,981 | -0.55% |
| json_typed_bench | 1.07 | 1.31 | 507,250,214 | 504,716,621 | -0.50% |
| lexer_bench | 1.05 | 1.09 | 63,314,357 | 62,104,071 | -1.91% |
| list_bench | 1.20 | 1.26 | 64,847,333 | 64,047,079 | -1.23% |
| map_bench | 0.36 | 0.37 | 159,271,885 | 158,537,405 | -0.46% |
| matmul_bench | 1.47 | 2.18 | 497,499,556 | 366,528,758 | -26.33% |
| noise_bench | 1.01 | 0.99 | 190,901,968 | 190,901,968 | +0.00% |
| particles_bench | 1.21 | 1.21 | 208,428,772 | 208,428,516 | -0.00% |
| query_bench | 1.05 | 1.20 | 727,968,196 | 716,640,978 | -1.56% |
| raster_bench | 1.31 | 1.36 | 41,882,342 | 41,752,835 | -0.31% |
| scene_bench | 0.82 | 0.79 | 39,872,019 | 39,650,102 | -0.56% |
| string_bench | 0.85 | 0.86 | 89,775,997 | 89,232,622 | -0.61% |
| text_bench | 1.76 | 1.60 | 43,791,473 | 43,536,856 | -0.58% |
| thread_sum | 1.34 | 1.35 | 292,172,121 | 236,171,683 | -19.17% |
| vec3_bench | 0.84 | 0.83 | 27,684,856 | 27,684,856 | +0.00% |
| **geometric mean** | **1.02** | **1.05** | | | |

**Time ratios after F1 were not measured for the whole set.** The machine's free disk fell below the 6 GB limit of the
project's rules while the work was being finished, so the timing run was stopped. What was timed after the change:
matmul_bench, best of 7 runs, 0.0688 s before and 0.0591 s after (C++ `-O2` 0.0466 s, `-O3` 0.0322 s), so about 1.27x
of `-O2` (was about 1.47x) and 1.84x of `-O3` (was 2.18x). One full run after select alone (before versioning and the
x86-64 peepholes) gave a geometric mean of 1.04 with query_bench at 1.43 on a loaded machine: valgrind's branch
simulator counts 9.86 million mispredicted branches before and 0.38 million after, but 10% more instructions on
query's sawtooth data, where the branches were well predicted. So the goal (geometric mean below 1.0 against `-O2`) is
**not reached yet**, and query_bench may be slower on predictable data; both need a quiet-machine run of
`run_compare.sh`.

## Done in round F1

Each item was written from the sources named, in our own words and code (CLAUDE.md rule 19a).

**F1.1 Branch-free choices (select).** A small `if` or `if`/`else` whose sides only compute integer values (at most
three cheap instructions a side, at most three values chosen) becomes straight-line code: both sides are computed into
new registers and a new IR operation, `select`, picks the results. x86-64 emits `CMOVcc`; when the compare is read
only by the selects right after it, its flags are used directly (`cmp; cmovg`). AArch64 emits `CSEL` the same way.
An `if` with a `return` on each side becomes one return of a select. `if (c) total += x` becomes "add x or 0", and
`if (c) n++` adds the compare's 0 or 1 itself, so the value carried from one loop turn to the next waits for one add,
not for an add and a select (g++ does the same). A condition that waits for a division or a remainder (other than by a
power of two) stays a branch: a predicted branch lets the loop run ahead, a select waits (measured on query_bench's
`x % 3` and `y % 7` filters, 10 to 17% slower as selects). On x86-64 a compare's 0 or 1 is now `mov r32, 0; setcc`
instead of `setcc; movzx`, so it no longer waits for the register's old value. Debug builds keep the branches. File:
`tools/okaycodegen/opt/select.cpp`, selection in `x64/select.cpp` and `arm64/select.cpp`. Written from Allen, Kennedy,
Porterfield and Warren, "Conversion of Control Dependence to Data Dependence" (1983), and the Intel and Arm manuals
(CMOVcc, CSEL). A filter over unpredictable data no longer pays a misprediction per element (query_bench: 9.9 million
mispredicted branches down to 0.4 million in valgrind's branch simulator).

**F1.2 Bounds checks out of counted loops (loop versioning).** A loop that counts `i` up by one to `N` and checks
`base + i` against a length gets a second copy without the checks, and one test in front of the loop picks the copy
when every check of every turn would pass: `i0 < N`, `base + N - 1` does not wrap, and it is below the length. If
the test fails, the loop as written runs and panics at the same turn with the same message, so the output never
changes. A check of an index whose range is known from how it is made (`x & m`, `x >> s`, `1 + (v >> 56)`) needs
only "its largest value is below the length". File: `tools/okaycodegen/opt/version.cpp`. Written from Bodik, Gupta and
Sarkar, "ABCD: Eliminating Array Bounds Checks on Demand" (2000), the induction variables of Aho, Lam, Sethi and Ullman
(9.8) and the loop versioning of Allen and Kennedy (2001). matmul's inner loop went from 2 checks per element to none;
thread_sum's bucket index lost its check.

**F1.3 Wide constants made once per loop.** A constant that does not fit a 32-bit immediate (a hash multiplier,
FNV-1a's prime) is put in a register in front of the innermost loop instead of a 10-byte move on every turn
(`tools/okaycodegen/opt/licm.cpp`, with the copies of read-only values; two loop copies behind one test share them).

**F1.4 Smaller x86-64 code.** `x = a + b` and `x = a + 5` into a register that holds neither is one `LEA` instead of
a copy and an add; `x & 0xFF`, `0xFFFF` and `0xFFFFFFFF` are one `MOVZX` or 32-bit `MOV` (`x64/select.cpp`, Intel SDM
vol. 2).

Tests: `tools/okaycodegen/tests/test_opt.cpp` (the shapes converted and refused, versioned loops whose checks fail at
every possible turn, all run in the IR interpreter before and after), `tests/select_programs.hpp` run natively on
x86-64 (System V and Windows x64 conventions, `test_win64_exec`) and in the AArch64 simulator
(`test_arm64_programs`), and the random-program differential test, which now produces selects too.

## Where OkayScript can beat C++

These are advantages a C++ compiler cannot take, because C++ does not promise what OkayScript promises. Each needs
work; none is done yet beyond what F1 lists.

| # | What the language knows | What it allows | Expected gain | Benchmarks it moves | Risk |
|---|---|---|---|---|---|
| B1 | Two different `List`s, arrays or slices never share their items: every value has one owner, and a `ref` borrow is exclusive ([Memory Management](Memory-Management#exclusive-change)) | vectorize and keep loads in registers without the run-time overlap test `g++ -O3` needs, and without the "may alias" give-up of `-O2` | 2x to 4x on dense float loops (`g++ -O3` already runs matmul in 0.032 s against 0.047 s at `-O2`) | matmul, particles, raster, noise, vec3 | high: a loop vectorizer (dependence test after Allen and Kennedy, SLP after Larsen and Amarasinghe 2000) is the largest item here |
| B2 | the whole program at once: every module is compiled together, and a generic function given a lambda gets its own copy (X12) | inline the comparator of `SortBy`, the lambdas of queries, small library functions across modules, without link-time optimization | list 1.20 to about 1.0; dispatch already 0.89 | list, query, json, text | medium: code size |
| B3 | no exceptions: errors are values in registers ([design note 35.5](Performance-and-Benchmarks#other-measurements)) | no unwind landing pads, nothing kept alive "in case" a call throws | already part of every ratio; keeps calls cheap | all | none |
| B4 | the compiler lays out values (`struct` fields have no address promise across modules) | struct-of-arrays for a `List` of small structs where no address escapes | 1.3x to 2x on field-wise loops | particles, vec3, raster | high: needs escape analysis |
| B5 | functions known pure (no `unsafe`, no `ref`, no I/O) | merge repeated calls and move them out of loops (`okay.math` calls in a loop) | noise and raster's math | noise, raster, particles | medium |
| B6 | `okayscript build --profile` can run the program it builds | profile-guided choices: which branches become selects (F1.1 guesses today), block order, inlining | 5 to 15% on branchy code | query, json, lexer, text | medium: needs the profile format and a run step |
| B7 | `Map` and `string` are ours, not `std::` | already faster: map 0.36, scene 0.82, string 0.85, derive 0.83 | kept | map, scene, string, derive | none |
| B8 | SIMD vector types are in the language (design note 61) | the library's byte searches (`StrFind`, `Split`, `Lines`) 16 bytes at a time, as glibc's `memchr` does for C++ | text 1.76 to about 1.1 | text, json, lexer | low |
| B9 | a bounds check fails only by panicking, and the panic message is fixed | versioning (F1.2) gives C++'s speed with OkayScript's safety | done for counted loops | matmul, thread_sum, raster | low |

## Where OkayScript must at least match C++

These are what `g++ -O2` does that OkayCodegen did not, or does only partly. Without them the language advantages
above are eaten by plain code quality.

| # | Item | Status | Expected gain | Benchmarks | Risk |
|---|---|---|---|---|---|
| M1 | select / conditional move lowering | **Done** (F1.1), x86-64 and AArch64 | branchy loops on random data from about 3x toward 1x (expected; not timed); on predictable data up to 10% more instructions | query, lexer, json | low |
| M2 | bounds-check removal by range analysis and loop versioning | **Done** (F1.2) for loops counting up by 1 and for indexes with a known range; not yet for loops counting down, by steps other than 1, or `while` loops | matmul 1.47 to about 1.27 (measured) | matmul, thread_sum, raster, crc | low |
| M3 | induction variables and strength reduction: `base + (k*n + j) * 8` as a pointer that steps by 8 | Planned | 2 instructions per access in matmul, raster | matmul, raster, particles | medium |
| M4 | constants and invariants out of loops | **Done** for wide constants (F1.3); loop-invariant code motion was already there | thread_sum's 2 moves per turn | thread_sum, crc, text, json (FNV-1a) | low |
| M5 | float operations reading memory directly (`addsd xmm, [mem]`) and read-modify-write (`add [mem], 1`) | Planned | 1 instruction per use | matmul, particles, thread_sum | low |
| M6 | register allocation: fewer two-address copies (`movaps` before `mulsd`), live-range splitting in big functions (`main` of a benchmark spills its list pointers) | Planned | 5 to 10% on float loops | particles, matmul, raster | medium |
| M7 | loop unrolling (by 2 or 4, with the remainder loop) | Planned, after M3 | 5 to 15% on short loop bodies | crc, query, lexer | low |
| M8 | `x % c == 0` without a division (the multiply-by-inverse test of Granlund and Montgomery, 1994) | Planned | about 4 instructions per test | query | low |
| M9 | AArch64 parity: compare fused with branch (`cmp; b.cond`), registers used in place instead of through x0-x2, addressing modes, division by a constant | Planned | AArch64 counts about 20 to 30% lower; no effect on the x86-64 times | all (AArch64) | low |
| M10 | auto-vectorization of simple loops (the `-O2` of GCC 12 and later vectorizes "very cheap" loops) | Planned, with B1 | see B1 | matmul, crc, query | high |

## The order of the work

1. **F1 (this round, done):** M1, M2, M4 and the x86-64 peepholes. They are small, safe and move the benchmarks that
   were furthest from C++.
2. **F2:** M3 (strength reduction) and M5 (memory operands): matmul, raster and particles, the float loops.
3. **F3:** B8 (the library's byte searches with the SIMD types) and M8: text, json, query.
4. **F4:** B2 (inlining a lambda through `SortBy` and the queries): list.
5. **F5:** M6 (allocation quality) and M7 (unrolling).
6. **F6:** B1 and M10 (vectorization without alias tests), then B4 and B5. These are the items that can put
   OkayScript clearly ahead of C++ at `-O2`, and they are the largest.
7. **Later:** B6 (profiles) and M9 (AArch64 parity, which moves the instruction counts but not the x86-64 times).

Every step keeps the rules of the benchmark check: the AArch64 instruction count of no benchmark may rise by more than
2%, every program prints the same bytes as its C++ twin, and the baseline is lowered (never raised) in the change that
earned it.

## Try it

A count of the values above a limit compiles to a compare and a conditional move in a `--release` build (see it with
`okayscript build file.okay --release --asm`; the debug build keeps the branch):

```okayscript run flags=--release
module main

function CountAbove(List<long> xs, long limit) -> long {
    long n = 0
    foreach (x in xs) {
        if (x > limit) {
            n +%= x
        }
    }
    return n
}

function main() {
    List<long> xs = List<long>()
    for (long i = 0; i < 100; i++) {
        xs.Push((i *% 7919) % 1000)
    }
    print(CountAbove(xs, 500))
}
```

```output
36675
```

In the `--asm` listing, the loop of `main.CountAbove` holds `cmovg` and no jump for the `if`. The benchmark comparison
of this page: `bash okayscript/native/tests/compare/run_compare.sh`, and `CXXOPT=-O3` before it for the `-O3` column.

## Sources

- The passes: `tools/okaycodegen/opt/select.cpp` (F1.1), `opt/version.cpp` (F1.2), `opt/licm.cpp` (F1.3),
  `x64/select.cpp` and `arm64/select.cpp` (selection), `x64/encode.cpp` (CMOVcc, LEA).
- Papers and books: Allen, Kennedy, Porterfield, Warren, "Conversion of Control Dependence to Data Dependence" (POPL
  1983); Bodik, Gupta, Sarkar, "ABCD: Eliminating Array Bounds Checks on Demand" (PLDI 2000); Allen and Kennedy,
  "Optimizing Compilers for Modern Architectures" (2001); Aho, Lam, Sethi, Ullman, "Compilers" (2nd ed.); Cousot and
  Cousot, "Abstract Interpretation" (POPL 1977); Larsen and Amarasinghe, "Exploiting Superword Level Parallelism with
  Multimedia Instruction Sets" (PLDI 2000); Granlund and Montgomery, "Division by Invariant Integers using
  Multiplication" (PLDI 1994); Intel 64 and IA-32 Architectures Software Developer's Manual vol. 2; Arm Architecture
  Reference Manual for A-profile.
- The measurements: [Performance and Benchmarks](Performance-and-Benchmarks).

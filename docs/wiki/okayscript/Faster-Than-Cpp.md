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
- [Done in round F2](#done-in-round-f2)
- [Where OkayScript can beat C++](#where-okayscript-can-beat-c)
- [Where OkayScript must at least match C++](#where-okayscript-must-at-least-match-c)
- [The order of the work](#the-order-of-the-work)
- [Try it](#try-it)
- [Sources](#sources)

## The goal, exactly

- Compiled OkayScript (`okayscript build --release`) against the same program in C++ built with `g++ -std=c++17 -O2`,
  over the benchmark set of [Performance and Benchmarks](Performance-and-Benchmarks#the-benchmark-set) (18 programs):
  the **geometric mean of the time ratios below 1.0**. The owner then raised it (2026-12-05): **0.90** against fully
  optimized C++ first, then **0.75** wherever it can be reached, with no benchmark-specific tricks and no loss of
  memory safety, type safety, correctness or platform support.
- No benchmark slower than its ratio before the work started.
- The same comparison against `g++ -O3`, `g++ -O3 -march=native` and `clang++ -O3` is reported too, honestly, even
  where it is worse.
- No cheating: each C++ twin stays as a C++ programmer would write it, built at `-O2`, and both print the same bytes.

Timings come from one shared 4-core machine with other work on it (load average 8 to 11 during this round), so a
single ratio moves by up to 20%. The instruction counts of the benchmark check do not move, and they are the gate; the
time ratios are reported as measured, best of 5 runs.

## Where we stand

Time ratios are OkayScript's CPU time divided by the C++ twin's (below 1.0: OkayScript is faster), `run_compare.sh`,
best of 5 runs per program; the C++ is built with `g++ -std=c++17` at the level named (GCC 13.3) or `clang++ -O3`.
"Before" is 2026-12-05 before round F1, on main; "after" is the head of round F1 the same day, two runs against `-O2`.
The machine was very loaded (load average 14 to 23 on 4 cores during the after runs), so a single ratio moves by 10 to
20% between runs (scene_bench went 0.79 then 1.05 in the two `-O2` runs). The instruction counts are the benchmark
check's AArch64 counts in our simulator, exact and repeatable; they are the gate. thread_scope_bench came from main
during the round and has no "before" timing. With `-march=native` g++ fuses multiplies and adds in the float programs,
so noise, particles, raster and vec3 print different checksums and are left out of that column (15 programs).

| Benchmark | Before, -O2 | After, -O2 (2 runs) | Before, -O3 | After, -O3 | After, -O3 -march=native | After, clang -O3 | AArch64 instructions before | after | change |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| crc_bench | 0.97 | 0.97 / 0.97 | 0.98 | 1.02 | 1.00 | 0.99 | 170,613,340 | 154,874,991 | -9.22% |
| derive_bench | 0.83 | 0.64 / 0.67 | 0.75 | 0.75 | 0.89 | 0.87 | 186,620,147 | 186,143,237 | -0.26% |
| dispatch_bench | 0.89 | 0.87 / 0.89 | 0.74 | 0.74 | 0.63 | 0.87 | 77,065,457 | 77,065,254 | -0.00% |
| json_bench | 1.22 | 1.23 / 1.20 | 1.21 | 1.29 | 1.31 | 1.15 | 585,377,162 | 582,364,005 | -0.51% |
| json_typed_bench | 1.07 | 1.34 / 1.41 | 1.31 | 1.45 | 1.53 | 1.37 | 507,250,214 | 504,832,629 | -0.48% |
| lexer_bench | 1.05 | 1.09 / 1.08 | 1.09 | 1.16 | 1.10 | 1.05 | 63,314,357 | 62,104,071 | -1.91% |
| list_bench | 1.20 | 1.19 / 1.19 | 1.26 | 1.24 | 1.22 | 1.16 | 64,847,333 | 64,047,079 | -1.23% |
| map_bench | 0.36 | 0.33 / 0.30 | 0.37 | 0.42 | 0.33 | 0.36 | 159,271,885 | 158,537,405 | -0.46% |
| matmul_bench | 1.47 | 1.27 / 1.28 | 2.18 | 1.91 | 2.57 | 2.08 | 497,499,556 | 366,528,758 | -26.33% |
| noise_bench | 1.01 | 1.06 / 1.03 | 0.99 | 1.04 | differs | 1.18 | 190,901,968 | 190,901,968 | +0.00% |
| particles_bench | 1.21 | 1.18 / 1.19 | 1.21 | 1.15 | differs | 1.25 | 208,428,772 | 208,428,516 | -0.00% |
| query_bench | 1.05 | 1.08 / 1.16 | 1.20 | 1.21 | 1.34 | 1.25 | 727,968,196 | 722,212,412 | -0.79% |
| raster_bench | 1.31 | 1.29 / 1.27 | 1.36 | 1.26 | differs | 1.32 | 41,882,342 | 41,794,260 | -0.21% |
| scene_bench | 0.82 | 0.79 / 1.05 | 0.79 | 1.20 | 0.78 | 0.91 | 39,872,019 | 39,650,102 | -0.56% |
| string_bench | 0.85 | 0.89 / 0.85 | 0.86 | 0.84 | 0.78 | 0.82 | 89,775,997 | 89,232,622 | -0.61% |
| text_bench | 1.76 | 1.60 / 1.70 | 1.60 | 1.62 | 1.63 | 1.63 | 43,791,473 | 43,552,056 | -0.55% |
| thread_sum | 1.34 | 0.73 / 0.79 | 1.35 | 0.76 | 0.95 | 0.97 | 248,361,760 | 224,361,806 | -9.66% |
| vec3_bench | 0.84 | 0.85 / 0.84 | 0.83 | 0.82 | differs | 0.85 | 27,684,856 | 27,684,856 | +0.00% |
| thread_scope_bench | new | 1.04 / 1.22 | new | 1.27 | 1.89 | 0.88 | 387,129,362 | 336,734,212 | -13.02% |
| **geometric mean** | **1.02** (18) | **0.97 / 1.00** | **1.05** (18) | **1.06** | 1.08 (15) | **1.04** | | | |

**What this says.** Against `g++ -O2` the geometric mean went from 1.02 to 0.97 and 1.00 in two runs: about even with
C++, not yet below it in a way the noise cannot explain, and far from the owner's 0.90 target. The clear gains are
matmul (1.47 to 1.27, no bounds checks in its inner loop), thread_sum (1.34 to about 0.75, its bucket index check and
wide constants gone) and crc (instruction count -9%). Against `-O3` (1.06) and `-O3 -march=native` (1.08) C++ is
still ahead, mostly from vectorizing matmul (1.91 and 2.57). Slowest still: text 1.60, json_typed 1.34 to 1.41, json
1.20, raster 1.27, matmul, list 1.19, particles 1.18; the plan below says what moves each one. query_bench, which the
first version of the selects made slower on its well-predicted data (1.43 in one run), is back to about the old
compiler's time in a side-by-side run (0.56 to 0.60 s against 0.57 to 0.61 s, 3 runs of best of 5), after the changes
F1.1 describes.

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

## Done in round F2

Round F2 (branch `claude2/okayscript-faster-2`, 2026-12-05 and 06), on top of round F1 and of round I1 (inlining,
devirtualization; merged from main). Each item was written from the sources named, in our own words and code (CLAUDE.md
rule 19a).

**F2.1 Addresses without the multiply (strength reduction, M3).** In an innermost loop, the address of a list item
`base + ((x + i) << s)` (base the list's items, x a row's start such as `k * n`, both unchanged in the loop) becomes
`p + (i << s)` with `p = base + (x << s)` made once in front of the loop. Exact in wrapping 64-bit arithmetic; done only
where the intermediate values have no other reader (liveness). x86-64 then folds `p + i*8` into the load or store
itself. File: `tools/okaycodegen/opt/strength.cpp`. Written from Aho, Lam, Sethi and Ullman, "Compilers" (2nd ed., 9.8
and 9.1.7) and Cocke and Kennedy, "An Algorithm for Reduction of Operator Strength" (CACM 1977).

**F2.2 Float operations that read memory (M5), and float invariants out of loops.** On x86-64 a float load read once,
by an add, subtract, multiply or divide later in the same block with nothing in between that stores, calls or changes
the address, is folded into that instruction (`mulsd xmm, [rbx + r12*8]`), with a base + index*scale operand (Intel SDM
vol. 2). Loop-invariant code motion now also moves float copies, adds, subtracts, multiplies, divides and sign flips
(IEEE 754 gives the same bits wherever they run, and nothing traps with exceptions masked). Files: `x64/select.cpp`
(`planFloatLoads`), `x64/encode.cpp`, `opt/licm.cpp`. matmul's inner loop went from 11 to 8 instructions.

**F2.3 Unrolling by two (M7).** A one-block loop that counts `i` up by 1 to `N` (the shape rotation and versioning
leave, so most counted loops once their checks are gone) gets a copy that runs two bodies per test. A guard in front
(`i < N` and `N - i >u 1`) picks the copy; its own test is one compare with `N - 1`; when one body is left, the loop as
written runs it. Every body runs with the same `i`, in the same order, as before (the guard's arithmetic is checked at
the largest and smallest values in the tests). Both bodies' turn-local registers get new names, so the address folding
and memory operands above still apply (without that, the first version was slower: thread_sum 3.5x). File:
`tools/okaycodegen/opt/unroll.cpp`. Written from Muchnick, "Advanced Compiler Design and Implementation" (17.4.3) and
Allen and Kennedy (2001, 8.4); the guard is ours.

**F2.4 `x % c == 0` without a division (M8).** `x % d == 0` (or `!= 0`) with a constant `d` becomes a multiply by
the inverse of `d`'s odd part (mod 2^64), a rotate by `d`'s power of two and one unsigned compare with
`(2^64 - 1) / d`; a signed `x` is tested through `|x|` (exact even for the smallest value), a power of two is a mask.
The remainder itself is left for dead-code removal. File: `tools/okaycodegen/opt/divisible.cpp`. Written from Granlund
and Montgomery, "Division by Invariant Integers using Multiplication" (PLDI 1994, section 9) and Warren, "Hacker's
Delight" (2nd ed., 10-17); tested against the division for 20 divisors (odd, even, negative, huge unsigned), signed and
unsigned, `==` and `!=`, on about 900 values each. query_bench (its `x % 7 == 0` filter): about 4% faster on x86-64
(0.586 to 0.564 s, best of 7, interleaved).

**F2.5 Versioning of more loop shapes (M2).** Loop versioning (F1.2) now also takes loops that step by a constant
from 2 to 2^20 and loops tested with `i <= N`; the test in front also asks that the last value plus the step does not
wrap. Loops that count down, and `while` loops whose test is not on a counter (lexer's `while (i < n && ...)`), are
not done; no benchmark has a count-down loop, and raster's loops reload the list's length inside the loop (a store
might change it), so this item moves no benchmark today. Tested for steps 1, 2, 3 and 7, signed and unsigned, near the
largest values, with the check failing at every turn.

**F2.6 AArch64 parity, first part (M9).** AArch64 code read every operand through x0 and x1 and wrote every result
back with a copy. Integer operations now read values in their home registers and write the result there; a compare
read only by the branch after it sets the flags for `b.cond`; a jump to the block that comes next is left out; a load
or store of `base + (i << log2(size))` uses `[base, i, lsl #s]` (rewritten on selection's copy of the function before
registers are assigned, as on x86-64). Written from the Arm Architecture Reference Manual (C6.2: LDR and STR
(register), B.cond, CBZ). Executed AArch64 instructions (the benchmark check's gate) fell 13% (vec3) to 83% (matmul)
on every benchmark; no effect on the x86-64 times.

Tests: `tools/okaycodegen/tests/test_opt.cpp` (strength reduction checked by results and by the loops no longer
reading base or x; unrolling for signed and unsigned loops over 19 start and end pairs, including the largest and
smallest values), `tests/test_win64_exec.cpp` (the float memory operands run natively, System V and Windows x64), and
the full `okayscript/native/build.sh --test` on all three targets.

Measured after F2.1 to F2.3, merged with main (round I1), 2026-12-06, `run_compare.sh`, best of 5, load average about
18 on 4 cores (single ratios move by 10 to 20%). AArch64 instruction counts against the baseline on main (which has I1
but not F1, so the change is F1 and F2 together): every benchmark down or equal.

| Benchmark | -O2 | -O3 | -O3 -march=native | clang -O3 | AArch64 instructions, main | F1 + F2 | change |
|---|---:|---:|---:|---:|---:|---:|---:|
| crc_bench | 0.97 | 0.98 | 0.98 | 1.03 | 170,613,245 | 145,961,794 | -14.45% |
| derive_bench | 0.71 | 0.62 | 0.86 | 0.66 | 186,619,950 | 184,567,471 | -1.10% |
| dispatch_bench | 0.88 | 0.72 | 0.60 | 0.89 | 76,905,387 | 70,122,696 | -8.82% |
| json_bench | 1.23 | 1.08 | 1.22 | 1.03 | 582,672,410 | 573,549,035 | -1.57% |
| json_typed_bench | 1.40 | 1.28 | 1.11 | 1.19 | 507,105,794 | 496,160,343 | -2.16% |
| lexer_bench | 1.04 | 1.09 | 1.06 | 1.02 | 63,314,213 | 62,038,698 | -2.01% |
| list_bench | 1.21 | 1.17 | 1.21 | 1.21 | 64,747,118 | 62,972,916 | -2.74% |
| map_bench | 0.34 | 0.30 | 0.33 | 0.40 | 159,271,885 | 155,129,959 | -2.60% |
| matmul_bench | 1.01 | 1.51 | 1.98 | 1.71 | 497,498,758 | 269,649,363 | -45.80% |
| noise_bench | 1.04 | 1.00 | differs | 1.19 | 188,935,922 | 188,935,922 | +0.00% |
| particles_bench | 1.20 | 1.20 | differs | 1.24 | 208,428,632 | 199,870,006 | -4.11% |
| query_bench | 1.04 | 1.05 | 1.46 | 1.22 | 701,965,005 | 683,576,403 | -2.62% |
| raster_bench | 1.29 | 1.29 | differs | 1.27 | 41,882,342 | 41,716,260 | -0.40% |
| scene_bench | 0.77 | 0.65 | 0.69 | 0.68 | 36,155,034 | 35,234,993 | -2.54% |
| string_bench | 0.83 | 0.77 | 0.80 | 0.77 | 89,775,997 | 86,237,347 | -3.94% |
| text_bench | 1.58 | 1.59 | 1.64 | 1.67 | 42,543,401 | 41,857,718 | -1.61% |
| thread_scope_bench | 1.25 | 1.27 | 1.67 | 0.95 | 387,133,350 | 303,150,235 | -21.69% |
| thread_sum | 0.77 | 0.75 | 0.90 | 0.94 | 248,361,767 | 208,315,217 | -16.12% |
| vec3_bench | 0.82 | 0.83 | differs | 0.87 | 27,684,856 | 27,684,856 | +0.00% |
| **geometric mean** | **0.97** | **0.95** | 1.01 (15) | **1.00** | | | |

**What this says.** matmul is now even with `g++ -O2` (1.01, was 1.27 after F1 and 1.47 before); against `-O3` and
clang it is still 1.5 to 2x behind because they vectorize it (the vectorize round's work). The geometric mean is 0.97
against `-O2` and 0.95 against `-O3`: still above the owner's 0.90. Side by side with the compiler before F2.3 (best of
7, interleaved), unrolling moved matmul 0.050 to 0.046 s and query 0.560 to 0.542 s and left the others within noise
(crc, thread_sum, string, particles, raster). The slowest are still text (1.6), json_typed (1.4), raster (1.3), list,
particles and thread_scope (1.2).

**After all of F2 (F2.1 to F2.6), 2026-12-06,** the same runs again (best of 5, load average 15 to 20): geometric mean
**0.94** against `g++ -O2`, **0.97** against `-O3`, 1.02 against `-O3 -march=native` (15 programs), **1.01** against
`clang++ -O3`; all outputs identical (the four float programs differ from `-march=native` as before). The -O3 figure is
0.95 in the run above and 0.97 here: the difference between the two runs is noise, not a change. Per benchmark against
`-O2`: crc 0.98, derive 0.46, dispatch 0.89, json 1.20, json_typed 1.24, lexer 1.06, list 1.26, map 0.24, matmul 1.05,
noise 1.00, particles 1.18, query 0.94, raster 1.26, scene 1.05, string 0.88, text 1.57, thread_scope 1.15, thread_sum
0.75, vec3 0.83. F2.4 to F2.6 change the x86-64 times little (query about 4%); F2.6 is AArch64 only. AArch64
instruction counts against main's baseline: crc -72.5%, derive -59.1%, dispatch -54.1%, json -61.6%, json_typed
-64.4%, lexer -68.2%, list -62.8%, map -63.0%, matmul -83.1%, noise -42.8%, particles -44.2%, query -63.9%, raster
-37.2%, scene -58.0%, string -64.3%, text -49.9%, thread_scope -74.9%, thread_sum -75.0%, vec3 -13.0%.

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
| M2 | bounds-check removal by range analysis and loop versioning | **Done** (F1.2) for loops counting up by 1 and for indexes with a known range; F2.5 adds steps above 1 and `i <= N`; not yet loops counting down or `while` loops not on a counter | matmul 1.47 to about 1.27 (measured) | matmul, thread_sum, raster, crc | low |
| M3 | induction variables and strength reduction: `base + (k*n + j) * 8` as a pointer that steps by 8 | **Done** (F2.1) for `base + ((x + i) << s)` in innermost loops | 2 instructions per access in matmul, raster | matmul, raster, particles | medium |
| M4 | constants and invariants out of loops | **Done** for wide constants (F1.3); loop-invariant code motion was already there | thread_sum's 2 moves per turn | thread_sum, crc, text, json (FNV-1a) | low |
| M5 | float operations reading memory directly (`addsd xmm, [mem]`) and read-modify-write (`add [mem], 1`) | **Done** (F2.2) for float loads on x86-64; read-modify-write not yet | 1 instruction per use | matmul, particles, thread_sum | low |
| M6 | register allocation: fewer two-address copies (`movaps` before `mulsd`), live-range splitting in big functions (`main` of a benchmark spills its list pointers) | Planned | 5 to 10% on float loops | particles, matmul, raster | medium |
| M7 | loop unrolling (by 2 or 4, with the remainder loop) | **Done** (F2.3) by 2 for one-block counted loops | 5 to 15% on short loop bodies | crc, query, lexer | low |
| M8 | `x % c == 0` without a division (the multiply-by-inverse test of Granlund and Montgomery, 1994) | **Done** (F2.4) | about 4 instructions per test | query | low |
| M9 | AArch64 parity: compare fused with branch (`cmp; b.cond`), registers used in place instead of through x0-x2, addressing modes, division by a constant | **Partly done** (F2.6): registers in place, `cmp; b.cond`, `[base, i, lsl #s]`; not yet: division by a constant, float operations in place | AArch64 counts about 20 to 30% lower; no effect on the x86-64 times | all (AArch64) | low |
| M10 | auto-vectorization of simple loops (the `-O2` of GCC 12 and later vectorizes "very cheap" loops) | Planned, with B1 | see B1 | matmul, crc, query | high |

## The order of the work

1. **F1 (this round, done):** M1, M2, M4 and the x86-64 peepholes. They are small, safe and move the benchmarks that
   were furthest from C++.
2. **F2 (done, see above):** M3 (strength reduction), M5 (memory operands) and M7 (unrolling): matmul, the float
   loops.
3. **F3:** B8 (the library's byte searches with the SIMD types) and M8: text, json, query.
4. **F4:** B2 (inlining a lambda through `SortBy` and the queries): list.
5. **F5:** M6 (allocation quality); M7 (unrolling) came early, in F2.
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
  `opt/strength.cpp` (F2.1), `opt/unroll.cpp` (F2.3), `x64/select.cpp` `planFloatLoads` (F2.2), `opt/divisible.cpp`
  (F2.4), `arm64/select.cpp` `foldAddressesArm` (F2.6),
  `x64/select.cpp` and `arm64/select.cpp` (selection), `x64/encode.cpp` (CMOVcc, LEA).
- Papers and books: Allen, Kennedy, Porterfield, Warren, "Conversion of Control Dependence to Data Dependence" (POPL
  1983); Bodik, Gupta, Sarkar, "ABCD: Eliminating Array Bounds Checks on Demand" (PLDI 2000); Allen and Kennedy,
  "Optimizing Compilers for Modern Architectures" (2001); Aho, Lam, Sethi, Ullman, "Compilers" (2nd ed.); Cousot and
  Cousot, "Abstract Interpretation" (POPL 1977); Larsen and Amarasinghe, "Exploiting Superword Level Parallelism with
  Multimedia Instruction Sets" (PLDI 2000); Granlund and Montgomery, "Division by Invariant Integers using
  Multiplication" (PLDI 1994); Cocke and Kennedy, "An Algorithm for Reduction of Operator Strength" (CACM 1977);
  Muchnick, "Advanced Compiler Design and Implementation" (1997); Warren, "Hacker's Delight" (2nd ed., 2012); Intel 64 and IA-32 Architectures Software Developer's Manual vol. 2; Arm Architecture
  Reference Manual for A-profile.
- The measurements: [Performance and Benchmarks](Performance-and-Benchmarks).

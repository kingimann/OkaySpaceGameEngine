#!/usr/bin/env bash
# C interop exit test (docs/scripting/okayscript_systems_design.md section 21): OkayScript compiled to ELF relocatable
# objects (`okayscript build --emit obj`) and linked into C++ programs by g++ and the system linker.
#   run_interop.sh <okayscript>
# interop/NAME.cpp     the C++ program (it owns main). The ports compared with the engine's own C++ are the same kind of
#                      program in tests/okayscript_compare/interop/ (they include engine headers, which nothing under
#                      okayscript/ may: okayscript/tests/check_no_engine.cmake); both folders run (interop_sources.sh).
#                      Its OkayScript side: interop/NAME.okay and interop/NAME_*.okay if
#                      there, and the files listed in interop/NAME.sources (paths from the repository root), each built
#                      to its own object. interop/NAME.flags: extra `okayscript build` options. interop/NAME.library:
#                      C++ source of a shared library built beside the program (lib<NAME>_lib.so), which it loads while
#                      it runs (okay.dylib, design note 60).
#                      interop/NAME.cxxflags: extra options for the C++ side's g++ (-funsigned-char makes an
#                      x86-64 run treat plain char as Linux AArch64 does).
# It is linked with `g++ -std=c++17 -O2 -ffp-contract=off` (engine/include and interop/ on the include path, linker warnings
# fatal: an object without .note.GNU-stack would make the stack executable and fail here), run, and its standard output and exit code
# must equal NAME.out and NAME.code (default 0); its standard error must equal NAME.err (default: empty).
# OKAYSCRIPT_BUILD_FLAGS adds options to every `okayscript build` (for example --no-opt or --release).
# OKAY_INTEROP_RUNS=N runs each linked program N times, every run checked (a race shows up as a wrong run).
# OKAY_INTEROP_NAMES="a b" runs only the programs of those names (while working on them; the full run has none).
# CXX=clang++ builds the C++ sides with clang instead of g++ (build.sh --test does this run too when clang++ is
# installed): clang evaluates the operands of `+` and a call's arguments left to right where g++ on x86-64 goes right to
# left (and g++ on AArch64 left to right), so a C++ side that draws two random numbers in one such expression gets other
# inputs and fails against its NAME.out here, on x86-64, before the ARM64 job finds it. Draw once per statement, in g++
# x86-64's order. interop/NAME.noclang (its first line the reason) leaves a program out of the clang run.
# OKAY_INTEROP_TARGET=windows-stand-ins runs the same programs with the windows-x64 objects' code (section 33): each
# object is built with `--target windows-x64 --windows-stand-ins` (the same code as the COFF object, written as an ELF
# object whose kernel32 functions are Linux stand-ins that check the Microsoft x64 convention), and the C++ side calls it
# and is called back with __attribute__((ms_abi)) (interop/c_abi.hpp, OKAY_C). interop/NAME.only lists the runs a
# program is for (linux-x64, windows-stand-ins, windows-x64, linux-arm64, linux-arm64-okaycc); without it, all.
# linux-arm64 objects (design note 37, AAPCS64 at their edge):
#   OKAY_INTEROP_TARGET=linux-arm64         each object built with `--target linux-arm64`, the C++ side compiled and
#                                           linked by an AArch64 g++ (OKAY_ARM64_CXX, default g++; only on an ARM64
#                                           machine, where the program then runs: okaycodegen-run's ARM64 job).
# interop/NAME.runtime: the program's objects share one OkayScript runtime (design note 78): each source is built with
# --shared-runtime and one more object, NAME_okayscript_runtime.o, with `--emit runtime` and every source.
#                                           Elsewhere, with OKAY_INTEROP_KEEP, it only builds and keeps the objects.
#   OKAY_INTEROP_TARGET=linux-arm64-okaycc  the C++ side compiled by okay-cc --target arm64 (OKAY_CC, default
#                                           tools/okaycc/build/okay-cc), linked with okay-cc's C library by OkayCodegen's
#                                           linker (okay-ld) and run in our ARM64 simulator (ARM64_RUN, default
#                                           ../build/arm64_run). Only for programs whose C++ side okay-cc compiles with
#                                           AAPCS64's own layout: okay-cc passes structs its own way on AArch64 (design
#                                           note 18.1), so the programs that pass structs leave this run out (.only).
#   OKAY_INTEROP_TARGET=linux-x64-shared    the linux-x64 objects linked into a shared library (g++ -shared, lib<NAME>.so)
#                                           that the C++ program is linked against and loads when it starts: the
#                                           objects are position-independent (design note 42), as an Android .so or a
#                                           plugin needs.
#   OKAY_INTEROP_OBJECTS=<dir>              use the objects in <dir> (NAME_<source>.o, written by an earlier run with
#                                           OKAY_INTEROP_KEEP=<dir>) instead of building them: the ARM64 machine has no
#                                           okayscript compiler.
set -u
cd "$(dirname "$0")"
ROOT="$(cd ../../.. && pwd)"
# The repository root, for the programs that read repository files as inputs (compare_util.hpp ReadRepoFile).
export OKAY_INTEROP_ROOT="$ROOT"
source ./interop_sources.sh
source ./expected_result.sh
OK="${1:-../build/okayscript}"
CXX="${CXX:-g++}"
OBJDIR="${OKAY_INTEROP_OBJECTS:-}"
KEEP="${OKAY_INTEROP_KEEP:-}"
if [[ -z "$OBJDIR" && ! -x "$OK" ]]; then
  echo "FAIL: no compiler at $OK"
  exit 1
fi
read -r -a EXTRA <<< "${OKAYSCRIPT_BUILD_FLAGS:-}"
RUN="${OKAY_INTEROP_TARGET:-linux-x64}"
# -ffp-contract=off: g++ fuses a*b+c into one fused multiply-add on AArch64 by default (one rounding instead of two),
# so its floats differ from the source as written in the last bit; OkayScript does what the source says.
CXXDEFS=()
RUNNER=()
BUILD_ONLY=0
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
[[ -n "$KEEP" ]] && mkdir -p "$KEEP"
if [[ "$RUN" == windows-stand-ins ]]; then
  EXTRA+=(--target windows-x64 --windows-stand-ins)
  CXXDEFS=("-DOKAY_C=__attribute__((ms_abi))" -DOKAY_MS_STANDINS)
elif [[ "$RUN" == linux-arm64 ]]; then
  EXTRA+=(--target linux-arm64)
  CXX="${OKAY_ARM64_CXX:-g++}"
  if [[ "$(uname -m)" != aarch64 && -n "$KEEP" ]]; then
    BUILD_ONLY=1
  elif [[ "$(uname -m)" != aarch64 ]]; then
    echo "interop programs ($RUN): not run (this machine is $(uname -m); okaycodegen-run's ARM64 job runs them)"
    exit 0
  fi
elif [[ "$RUN" == linux-arm64-okaycc ]]; then
  EXTRA+=(--target linux-arm64)
  OKCC="${OKAY_CC:-$ROOT/tools/okaycc/build/okay-cc}"
  OKLD="${OKAY_LD:-$(dirname "$OKCC")/okay-ld}"
  ARM64_RUN="${ARM64_RUN:-../build/arm64_run}"
  if [[ ! -x "$OKCC" || ! -x "$OKLD" || ! -x "$ARM64_RUN" ]]; then
    echo "interop programs ($RUN): not run (no okay-cc build at $OKCC, or no $ARM64_RUN)"
    exit 0
  fi
  RUNNER=("$ARM64_RUN")
  # okay-cc's C library for AArch64 (the files its own C++ programs link, tools/okaycc/tests/test_arm64.cpp).
  LIBC=()
  for c in write exit mem str printf extra alloc eh m stdio time signal net sys; do
    if ! "$OKCC" --target arm64 -I "$ROOT/tools/okaycc/include" --obj "$OUT/libc_$c.o" "$ROOT/tools/okaycc/lib/$c.c" \
         2> "$OUT/libc.err"; then
      echo "FAIL: okay-cc could not compile lib/$c.c for arm64: $(head -n 1 "$OUT/libc.err")"
      exit 1
    fi
    LIBC+=("$OUT/libc_$c.o")
  done
fi
pass=0
fail=0
interop_programs "$ROOT"
for cpp in "${programs[@]}"; do
  name="$(basename "$cpp" .cpp)"
  base="${cpp%.cpp}"
  if [[ -f "$base.only" ]] && ! grep -qE -- "(^|[[:space:]])$RUN([[:space:]]|\$)" "$base.only"; then continue; fi
  if [[ -n "${OKAY_INTEROP_NAMES:-}" && " $OKAY_INTEROP_NAMES " != *" $name "* ]]; then continue; fi
  if [[ "$(basename "$CXX")" == clang* && -f "$base.noclang" ]]; then
    echo "skipped ${cpp#"$ROOT"/} with $CXX: $(head -n 1 "$base.noclang")"
    continue
  fi
  problem=""
  interop_sources "$base" "$ROOT"
  CXXF=()
  [[ -f "$base.cxxflags" ]] && read -r -a CXXF < "$base.cxxflags"
  objs=()
  shared=()
  (( shared_runtime )) && shared=(--shared-runtime)
  for src in "${sources[@]}"; do
    obj="$OUT/${name}_$(basename "$src" .okay).o"
    if [[ -n "$OBJDIR" ]]; then
      cp "$OBJDIR/$(basename "$obj")" "$obj" 2> /dev/null || { problem="no object $OBJDIR/$(basename "$obj")"; break; }
    elif ! "$OK" build "$src" --emit obj "${shared[@]}" "${EXTRA[@]}" "${flags[@]}" -o "$obj" 2> "$OUT/$name.cerr"; then
      problem="$src did not compile: $(head -n 1 "$OUT/$name.cerr")"
      break
    fi
    [[ -n "$KEEP" ]] && cp "$obj" "$KEEP/"
    objs+=("$obj")
  done
  if [[ -z "$problem" ]] && (( shared_runtime )); then
    obj="$OUT/${name}_okayscript_runtime.o"
    if [[ -n "$OBJDIR" ]]; then
      cp "$OBJDIR/$(basename "$obj")" "$obj" 2> /dev/null || problem="no object $OBJDIR/$(basename "$obj")"
    elif ! "$OK" build --emit runtime "${sources[@]}" "${EXTRA[@]}" "${flags[@]}" -o "$obj" 2> "$OUT/$name.cerr"; then
      problem="its runtime did not compile: $(head -n 1 "$OUT/$name.cerr")"
    fi
    [[ -z "$problem" && -n "$KEEP" ]] && cp "$obj" "$KEEP/"
    objs+=("$obj")
  fi
  exe="$OUT/$name"
  if [[ -z "$problem" && "$BUILD_ONLY" == 1 ]]; then
    pass=$((pass + 1))
    continue
  fi
  # interop/NAME.library: C++ source of a shared library the program loads while it runs (okay.dylib, design note
  # 56), built beside it as lib<NAME>_lib.so; the program links the C library's loader (-ldl: a part of libc since
  # glibc 2.34, its own library before).
  LOADER=()
  if [[ -z "$problem" && -f "$base.library" ]]; then
    LOADER=(-ldl)
    if ! "$CXX" -std=c++17 -O2 -ffp-contract=off -Wall -fPIC -shared "${CXXDEFS[@]}" -Wl,--fatal-warnings \
         -o "$OUT/lib${name}_lib.so" -x c++ "$base.library" 2> "$OUT/$name.lerr"; then
      problem="its library did not build: $(grep -m 1 -E 'error|warning' "$OUT/$name.lerr")"
    fi
  fi
  if [[ -z "$problem" && "$RUN" == linux-arm64-okaycc ]]; then
    if ! "$OKCC" --target arm64 -I "$ROOT/tools/okaycc/include" "${INTEROP_INCLUDES[@]}" --obj "$OUT/$name.cc.o" "$cpp" \
         2> "$OUT/$name.lerr"; then
      problem="okay-cc did not compile it: $(head -n 1 "$OUT/$name.lerr")"
    elif ! "$OKLD" -o "$exe" "$OUT/$name.cc.o" "${objs[@]}" "${LIBC[@]}" 2> "$OUT/$name.lerr"; then
      problem="did not link: $(head -n 1 "$OUT/$name.lerr")"
    fi
  elif [[ -z "$problem" && "$RUN" == linux-x64-shared ]]; then
    if ! "$CXX" -shared -Wl,--fatal-warnings -o "$OUT/lib$name.so" "${objs[@]}" "${LOADER[@]}" 2> "$OUT/$name.lerr"; then
      problem="shared library did not link: $(grep -m 1 -E 'error|warning' "$OUT/$name.lerr")"
    elif ! "$CXX" -std=c++17 -O2 -ffp-contract=off -Wall "${INTEROP_INCLUDES[@]}" -Wl,--fatal-warnings "${CXXF[@]}" -o "$exe" "$cpp" \
         "-L$OUT" "-l$name" "-Wl,-rpath,$OUT" "${LOADER[@]}" 2> "$OUT/$name.lerr"; then
      problem="did not link: $(grep -m 1 -E 'error|warning' "$OUT/$name.lerr")"
    fi
  elif [[ -z "$problem" ]] && ! "$CXX" -std=c++17 -O2 -ffp-contract=off -Wall "${CXXDEFS[@]}" "${INTEROP_INCLUDES[@]}" "${CXXF[@]}" -Wl,--fatal-warnings -o "$exe" "$cpp" \
         "${objs[@]}" "${LOADER[@]}" 2> "$OUT/$name.lerr"; then
    problem="did not link: $(grep -m 1 -E 'error|warning' "$OUT/$name.lerr")"
  fi
  # OKAY_INTEROP_RUNS=N: run each program N times (the races of design note 96's thread programs), each run checked
  runs="${OKAY_INTEROP_RUNS:-1}"
  for (( run = 0; run < runs && ${#problem} == 0; run++ )); do
    "${RUNNER[@]}" "$exe" > "$exe.got" 2> "$exe.goterr"
    code=$?
    expected_result "$base" "$exe" "$code"
    (( runs > 1 )) && [[ -n "$problem" ]] && problem="run $((run + 1)) of $runs: $problem"
  done
  if [[ -n "$problem" ]]; then
    echo "FAIL ${cpp#"$ROOT"/}: $problem"
    fail=$((fail + 1))
  else
    pass=$((pass + 1))
  fi
done
if [[ "$BUILD_ONLY" == 1 ]]; then
  echo "interop programs ($RUN): objects of $pass programs written to $KEEP, $fail failed"
else
  echo "interop programs ($RUN): $pass passed, $fail failed"
fi
(( fail == 0 ))

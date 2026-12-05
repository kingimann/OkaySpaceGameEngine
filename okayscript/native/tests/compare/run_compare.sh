#!/usr/bin/env bash
# Comparative tests and the benchmark set (docs/scripting/okayscript_systems_design.md sections 22 and 32): each
# NAME.okay here and NAME.cpp do the same work. The OkayScript one is built with `okayscript build --release` (overflow
# wraps, as in C++), the C++ one with `g++ -std=c++17 -O2`; both run, and their standard output (the checksums, float
# results as their bits) must be equal byte for byte. A C++ side that uses the engine's own code (-I engine/include)
# is tests/okayscript_compare/bench/NAME.cpp instead: nothing under okayscript/ includes an engine header
# (okayscript/tests/check_no_engine.cmake). Then each is timed: the best of RUNS runs (default 5), CPU time of the program, and a table is
# printed with the ratio OkayScript / C++ and the geometric mean of the ratios. Timings depend on the machine and its
# load.
#   run_compare.sh [okayscript]          every benchmark
#   ONLY="vec3_bench noise_bench" run_compare.sh   some of them
#   KEEP=<dir> run_compare.sh            keep the programs (NAME.okay.bin, NAME.cpp.bin) in <dir>
#   OKFLAGS="--release" (default)        the okayscript build flags
#   CXXOPT="-O2" (default)               the C++ optimization flags, for example "-O3" or "-O3 -march=native" (compare
#                                        the last only with OKFLAGS="--release --cpu native"); CXX=clang++ for clang
set -u
cd "$(dirname "$0")"
OK="${1:-../../build/okayscript}"
CXX="${CXX:-g++}"
RUNS="${RUNS:-5}"
OKFLAGS="${OKFLAGS:---release}"
CXXOPT="${CXXOPT:--O2}"
if [[ -n "${KEEP:-}" ]]; then
  OUT="$KEEP"
  mkdir -p "$OUT"
else
  OUT="$(mktemp -d)"
  trap 'rm -rf "$OUT"' EXIT
fi
fail=0
best() {  # best CPU seconds (user + system) of RUNS runs of $1: less disturbed by other load than the wall clock
  python3 -c '
import os, subprocess, sys
best = None
for _ in range(int(sys.argv[2])):
    p = subprocess.Popen([sys.argv[1]], stdout=subprocess.DEVNULL)
    _, status, use = os.wait4(p.pid, 0)
    if status != 0: sys.exit("the program failed")
    d = use.ru_utime + use.ru_stime
    best = d if best is None or d < best else best
print("%.4f" % best)' "$1" "$RUNS"
}
names=()
if [[ -n "${ONLY:-}" ]]; then
  names=($ONLY)
else
  for okay in *.okay; do names+=("${okay%.okay}"); done
fi
rows=()
for name in "${names[@]}"; do
  # shellcheck disable=SC2086
  if ! "$OK" build "$name.okay" -o "$OUT/$name.okay.bin" $OKFLAGS; then
    echo "FAIL $name: okayscript build"; fail=$((fail + 1)); continue
  fi
  cpp="$name.cpp"
  [[ -f "$cpp" ]] || cpp="../../../../tests/okayscript_compare/bench/$name.cpp"
  if ! "$CXX" -std=c++17 $CXXOPT -I ../../../../engine/include -o "$OUT/$name.cpp.bin" "$cpp"; then
    echo "FAIL $name: $CXX"; fail=$((fail + 1)); continue
  fi
  "$OUT/$name.okay.bin" > "$OUT/$name.okay.out"
  "$OUT/$name.cpp.bin" > "$OUT/$name.cpp.out"
  if ! cmp -s "$OUT/$name.okay.out" "$OUT/$name.cpp.out"; then
    echo "FAIL $name: the checksums differ"; diff "$OUT/$name.okay.out" "$OUT/$name.cpp.out"; fail=$((fail + 1)); continue
  fi
  echo "same $name: $(tr '\n' ' ' < "$OUT/$name.okay.out")"
  rows+=("$name $(best "$OUT/$name.okay.bin") $(best "$OUT/$name.cpp.bin")")
done
printf '%s\n' "${rows[@]}" | python3 -c '
import math, sys
rows = [l.split() for l in sys.stdin if l.strip()]
if not rows: sys.exit(0)
print("| benchmark | OkayScript s | C++ %s s | ratio |" % sys.argv[2])
print("|---|---|---|---|")
logs = []
for name, o, c in rows:
    r = float(o) / max(float(c), 1e-9)
    logs.append(math.log(r))
    print("| %s | %s | %s | %.2f |" % (name, o, c, r))
print("| geometric mean | | | %.2f |" % math.exp(sum(logs) / len(logs)))
print("(best of %s runs each, CPU seconds)" % sys.argv[1])' "$RUNS" "$(basename "$CXX") $CXXOPT"
exit $(( fail > 0 ))

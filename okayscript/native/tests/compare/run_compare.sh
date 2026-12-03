#!/usr/bin/env bash
# Comparative test (docs/scripting/okayscript_systems_design.md section 22): each NAME.okay here and NAME.cpp do the
# same work. The OkayScript one is built with `okayscript build --release` (overflow wraps, as in C++), the C++ one
# with `g++ -std=c++17 -O2`; both run, and their standard output (the checksums) must be equal. Then each is timed:
# the best of RUNS runs (default 3), wall clock, printed side by side. Timings depend on the machine and its load.
#   run_compare.sh [okayscript]
set -u
cd "$(dirname "$0")"
OK="${1:-../../build/okayscript}"
CXX="${CXX:-g++}"
RUNS="${RUNS:-3}"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
fail=0
best() {  # best wall-clock seconds of RUNS runs of $1
  python3 -c '
import subprocess, sys, time
best = None
for _ in range(int(sys.argv[2])):
    t = time.perf_counter()
    subprocess.run([sys.argv[1]], stdout=subprocess.DEVNULL, check=True)
    d = time.perf_counter() - t
    best = d if best is None or d < best else best
print("%.3f" % best)' "$1" "$RUNS"
}
for okay in *.okay; do
  name="${okay%.okay}"
  if ! "$OK" build "$okay" -o "$OUT/$name.okay.bin" --release; then
    echo "FAIL $name: okayscript build"; fail=$((fail + 1)); continue
  fi
  if ! "$CXX" -std=c++17 -O2 -o "$OUT/$name.cpp.bin" "$name.cpp"; then
    echo "FAIL $name: g++"; fail=$((fail + 1)); continue
  fi
  "$OUT/$name.okay.bin" > "$OUT/$name.okay.out"
  "$OUT/$name.cpp.bin" > "$OUT/$name.cpp.out"
  if ! cmp -s "$OUT/$name.okay.out" "$OUT/$name.cpp.out"; then
    echo "FAIL $name: the checksums differ"; diff "$OUT/$name.okay.out" "$OUT/$name.cpp.out"; fail=$((fail + 1)); continue
  fi
  echo "same $name: $(tr '\n' ' ' < "$OUT/$name.okay.out")"
  echo "  OkayScript $(best "$OUT/$name.okay.bin") s, C++ -O2 $(best "$OUT/$name.cpp.bin") s (best of $RUNS)"
done
exit $(( fail > 0 ))

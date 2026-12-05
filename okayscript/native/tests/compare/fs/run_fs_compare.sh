#!/usr/bin/env bash
# The comparison of okay.fs and okay.os with C++ (design note 28): fs_walk.okay and fs_walk.cpp walk the same folder
# (default: the repository's okayscript/, without build folders), print every file's size, line and word counts and
# hash, the totals, and copy the largest file; the outputs must be equal byte for byte. The OkayScript program runs for
# every target: linux-x64 natively, linux-arm64 in the simulator (arm64_run), windows-x64 with the kernel32 stand-ins.
# Then the linux-x64 one and the C++ one are timed (best of RUNS, default 3; wall clock, machine-dependent).
#   run_fs_compare.sh <okayscript> <arm64_run> [ROOT]
set -u
cd "$(dirname "$0")"
OK="$1"
ARM64RUN="$2"
ROOT="${3:-$(cd ../../../.. && pwd)}"
CXX="${CXX:-g++}"
RUNS="${RUNS:-3}"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
fail=0
if ! "$CXX" -std=c++17 -O2 -I "$(cd ../../../../.. && pwd)/engine/include" -o "$OUT/walk_cpp" fs_walk.cpp; then echo "FAIL fs_walk: g++"; exit 1; fi
"$OUT/walk_cpp" "$ROOT" "$OUT" > "$OUT/cpp.out"
for t in ${TARGETS:-linux-x64 linux-arm64 windows-x64}; do
  flags=(--target "$t")
  [[ "$t" == windows-x64 ]] && flags+=(--windows-stand-ins)
  if ! "$OK" build fs_walk.okay --release "${flags[@]}" -o "$OUT/walk_$t"; then
    echo "FAIL fs_walk $t: okayscript build"; fail=1; continue
  fi
  if [[ "$t" == linux-arm64 ]]; then
    "$ARM64RUN" "$OUT/walk_$t" "$ROOT" "$OUT" > "$OUT/$t.out"
  else
    "$OUT/walk_$t" "$ROOT" "$OUT" > "$OUT/$t.out"
  fi
  if cmp -s "$OUT/$t.out" "$OUT/cpp.out"; then
    echo "same fs_walk $t: $(grep -E '^(files|copy)' "$OUT/$t.out" | tr '\n' ' ')"
  else
    echo "FAIL fs_walk $t: the output differs from C++"; diff "$OUT/$t.out" "$OUT/cpp.out" | head -n 10; fail=1
  fi
done
if [[ -n "${TIME:-}" ]]; then
  python3 -c '
import subprocess, sys, time
for name in ("walk_linux-x64", "walk_cpp"):
    best = None
    for _ in range(int(sys.argv[3])):
        t = time.perf_counter()
        subprocess.run([sys.argv[1] + "/" + name, sys.argv[2], sys.argv[1]], stdout=subprocess.DEVNULL, check=True)
        d = time.perf_counter() - t
        best = d if best is None or d < best else best
    print("  %s %.3f s (best of %s)" % (name, best, sys.argv[3]))' "$OUT" "$ROOT" "$RUNS"
fi
exit "$fail"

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
#   QUICK=1 run_compare.sh               only the two first columns (OkayScript --release, g++ -O2)
# Without QUICK the table has more columns, each checked for the same output (design note P):
#   g++ -O3, g++ -O2 -flto, g++ PGO (-O2 -fprofile-generate, one training run, -O2 -fprofile-use) and OkayScript PGO
#   (--profile-generate, one training run, --profile-use): both PGO builds train on the same run they are timed on.
# Each time is the best of RUNS runs, the programs of one benchmark taking turns; "spread" is (slowest - best) / best of the OkayScript --release runs.
set -u
cd "$(dirname "$0")"
OK="${1:-../../build/okayscript}"
CXX="${CXX:-g++}"
RUNS="${RUNS:-5}"
OKFLAGS="${OKFLAGS:---release}"
if [[ -n "${KEEP:-}" ]]; then
  OUT="$KEEP"
  mkdir -p "$OUT"
else
  OUT="$(mktemp -d)"
  trap 'rm -rf "$OUT"' EXIT
fi
fail=0
times() {  # the best and the worst CPU seconds (user + system) of RUNS runs of each program given, printed as
  # "best worst" pairs in order. The programs take turns (one run of each, RUNS rounds), so a change in the machine's
  # load during the measurement falls on all of them alike; CPU time is less disturbed by other load than the wall clock.
  python3 -c '
import os, subprocess, sys
bins = sys.argv[2:]
best = [None] * len(bins); worst = [None] * len(bins)
for _ in range(int(sys.argv[1])):
    for i, b in enumerate(bins):
        p = subprocess.Popen([b], stdout=subprocess.DEVNULL)
        _, status, use = os.wait4(p.pid, 0)
        if status != 0: sys.exit("the program failed: " + b)
        d = use.ru_utime + use.ru_stime
        best[i] = d if best[i] is None or d < best[i] else best[i]
        worst[i] = d if worst[i] is None or d > worst[i] else worst[i]
print(" ".join("%.4f %.4f" % (b, w) for b, w in zip(best, worst)))' "$RUNS" "$@"
}
names=()
if [[ -n "${ONLY:-}" ]]; then
  names=($ONLY)
else
  for okay in *.okay; do names+=("${okay%.okay}"); done
fi
rows=()
# same_output LABEL BIN: run the program once; its output must be the C++ one's (else 1)
same_output() {
  "$2" > "$OUT/$1.out" || { echo "FAIL $name: $1 did not run"; return 1; }
  if ! cmp -s "$OUT/$1.out" "$OUT/$name.cpp.out"; then
    echo "FAIL $name: $1 output differs from C++"; diff "$OUT/$1.out" "$OUT/$name.cpp.out" | head -5; return 1
  fi
}
for name in "${names[@]}"; do
  # shellcheck disable=SC2086
  if ! "$OK" build "$name.okay" -o "$OUT/$name.okay.bin" $OKFLAGS; then
    echo "FAIL $name: okayscript build"; fail=$((fail + 1)); continue
  fi
  cpp="$name.cpp"
  [[ -f "$cpp" ]] || cpp="../../../../tests/okayscript_compare/bench/$name.cpp"
  CXXI=("$CXX" -std=c++17 -I ../../../../engine/include)
  if ! "${CXXI[@]}" -O2 -o "$OUT/$name.cpp.bin" "$cpp"; then
    echo "FAIL $name: g++"; fail=$((fail + 1)); continue
  fi
  "$OUT/$name.okay.bin" > "$OUT/$name.okay.out"
  "$OUT/$name.cpp.bin" > "$OUT/$name.cpp.out"
  if ! cmp -s "$OUT/$name.okay.out" "$OUT/$name.cpp.out"; then
    echo "FAIL $name: the checksums differ"; diff "$OUT/$name.okay.out" "$OUT/$name.cpp.out"; fail=$((fail + 1)); continue
  fi
  echo "same $name: $(tr '\n' ' ' < "$OUT/$name.okay.out")"
  if [[ -n "${QUICK:-}" ]]; then
    rows+=("$name $(times "$OUT/$name.okay.bin" "$OUT/$name.cpp.bin")")
  else
    ok=1
    "${CXXI[@]}" -O3 -o "$OUT/$name.o3.bin" "$cpp" && same_output o3 "$OUT/$name.o3.bin" || ok=0
    "${CXXI[@]}" -O2 -flto -o "$OUT/$name.lto.bin" "$cpp" && same_output lto "$OUT/$name.lto.bin" || ok=0
    rm -rf "$OUT/$name.gcda"
    "${CXXI[@]}" -O2 -fprofile-generate="$OUT/$name.gcda" -o "$OUT/$name.gpg.bin" "$cpp" &&
      "$OUT/$name.gpg.bin" > /dev/null &&
      "${CXXI[@]}" -O2 -fprofile-use="$OUT/$name.gcda" -fprofile-correction -Wno-missing-profile -o "$OUT/$name.gpgo.bin" "$cpp" &&
      same_output gpgo "$OUT/$name.gpgo.bin" || ok=0
    # shellcheck disable=SC2086
    "$OK" build "$name.okay" -o "$OUT/$name.opg.bin" $OKFLAGS --profile-generate="$OUT/$name.okprof" &&
      same_output opg "$OUT/$name.opg.bin" &&
      "$OK" build "$name.okay" -o "$OUT/$name.opgo.bin" $OKFLAGS --profile-use "$OUT/$name.okprof" &&
      same_output opgo "$OUT/$name.opgo.bin" || ok=0
    if [[ "$ok" == 0 ]]; then fail=$((fail + 1)); continue; fi
    rows+=("$name $(times "$OUT/$name.okay.bin" "$OUT/$name.cpp.bin" "$OUT/$name.o3.bin" "$OUT/$name.lto.bin" \
      "$OUT/$name.gpgo.bin" "$OUT/$name.opgo.bin")")
  fi
done
printf '%s\n' "${rows[@]}" | python3 -c '
import math, sys
rows = [l.split() for l in sys.stdin if l.strip()]
if not rows: sys.exit(0)
full = len(rows[0]) > 5
def gm(xs): return math.exp(sum(math.log(x) for x in xs) / len(xs))
if not full:
    print("| benchmark | OkayScript s | C++ -O2 s | ratio | spread |")
    print("|---|---|---|---|---|")
else:
    print("| benchmark | OkayScript s | C++ -O2 s | ratio | spread | g++ -O3 s | g++ -O2 -flto s | g++ PGO s | OkayScript PGO s | PGO ratio | OkayScript PGO / g++ PGO |")
    print("|---|---|---|---|---|---|---|---|---|---|---|")
cols = {"r": [], "pr": [], "pp": [], "o3": [], "lto": [], "gp": []}
for row in rows:
    name = row[0]
    v = [float(x) for x in row[1:]]
    ok, okw, c = v[0], v[1], max(v[2], 1e-9)
    r = ok / c
    cols["r"].append(r)
    spread = "%.0f%%" % (100 * (okw - ok) / max(ok, 1e-9))
    if not full:
        print("| %s | %.4f | %.4f | %.2f | %s |" % (name, ok, c, r, spread))
        continue
    o3, lto, gp, op = v[4], v[6], max(v[8], 1e-9), v[10]
    cols["pr"].append(op / c); cols["pp"].append(op / gp)
    cols["o3"].append(o3 / c); cols["lto"].append(lto / c); cols["gp"].append(gp / c)
    print("| %s | %.4f | %.4f | %.2f | %s | %.4f | %.4f | %.4f | %.4f | %.2f | %.2f |" % (name, ok, c, r, spread, o3, lto, gp, op, op / c, op / gp))
if not full:
    print("| geometric mean | | | %.2f | |" % gm(cols["r"]))
else:
    print("| geometric mean (ratio to g++ -O2) | | | %.2f | | %.2f | %.2f | %.2f | | %.2f | %.2f |" % (
        gm(cols["r"]), gm(cols["o3"]), gm(cols["lto"]), gm(cols["gp"]), gm(cols["pr"]), gm(cols["pp"])))
print("(best of %s runs each, CPU seconds)" % sys.argv[1])' "$RUNS"
exit $(( fail > 0 ))

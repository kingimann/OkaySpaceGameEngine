#!/usr/bin/env bash
# The thread programs (run/thread_*.okay, design note 30) run many times: a thread bug that shows only in some
# interleavings of the threads must not hide behind one lucky run.
#   thread_stress.sh <okayscript> [<arm64_run>]   RUNS (default 1000) runs of each program per target
# TARGETS (default "linux-x64 windows-x64 linux-arm64") picks the targets: linux-x64 runs natively; windows-x64 runs
# the --windows-stand-ins build (the kernel32 stand-ins make real Linux threads); linux-arm64 runs in OkayCodegen's
# AArch64 simulator, whose scheduler switches threads after a seeded random number of instructions: run k uses seed k,
# so every run is a different interleaving and a failing one can be repeated (OKAY_ARM64_SEED=k arm64_run prog).
# FIRST (default 1) is the first run's number (and seed), so the simulator's 1,000 seeds can be split between processes.
# Every run's standard output and exit code must equal the program's .out and .code (default 0).
set -u
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
OK="$(abs "${1:-$(dirname "$0")/../build/okayscript}")"
ARM64RUN="$(abs "${2:-$(dirname "$0")/../build/arm64_run}")"
cd "$(dirname "$0")"
RUNS="${RUNS:-1000}"
FIRST="${FIRST:-1}"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
fail=0
for t in ${TARGETS:-linux-x64 windows-x64 linux-arm64}; do
  flags=(--target "$t")
  [[ "$t" == windows-x64 ]] && flags+=(--windows-stand-ins)
  runs=0
  for src in run/thread_*.okay; do
    name="$(basename "${src%.okay}")"
    exe="$OUT/$t.$name"
    if ! "$OK" build "$src" "${flags[@]}" -o "$exe" 2> "$exe.cerr"; then
      echo "FAIL $t $name: did not compile: $(head -n 1 "$exe.cerr")"; fail=$((fail + 1)); continue
    fi
    want_code=0
    [[ -f "run/$name.code" ]] && want_code="$(tr -d '[:space:]' < "run/$name.code")"
    for ((k = FIRST; k < FIRST + RUNS; k++)); do
      if [[ "$t" == linux-arm64 ]]; then
        OKAY_ARM64_SEED="$k" "$ARM64RUN" "$exe" > "$exe.got" 2>&1
      else
        "$exe" > "$exe.got" 2>&1
      fi
      code=$?
      runs=$((runs + 1))
      if [[ "$code" != "$want_code" ]] || ! cmp -s "$exe.got" "run/$name.out"; then
        echo "FAIL $t $name: run $k: exit code $code; $(diff "$exe.got" "run/$name.out" | head -n 4 | tr '\n' '|')"
        fail=$((fail + 1))
        break
      fi
    done
  done
  echo "thread stress ($t): $runs runs"
done
echo "thread stress: $fail failed"
[[ $fail -eq 0 ]]

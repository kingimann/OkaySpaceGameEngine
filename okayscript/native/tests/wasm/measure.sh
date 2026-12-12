#!/usr/bin/env bash
# Size and speed of the wasm32 target against native linux-x64 (docs/design/okayscript_wasm.md section 7): every
# benchmark of tests/compare built with --release for both, the native program timed here (best of 3, wall clock), the
# module run in headless Chromium (browser_run.js: the time of the run itself, after the module is compiled), and the
# two outputs compared byte for byte. Prints a Markdown table. Threads are left out (not on wasm32 yet).
#   measure.sh <okayscript>
# Our own code.
set -u
OK="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
HERE="$(cd "$(dirname "$0")" && pwd)"
CMP="$(cd "$HERE/../compare" && pwd)"
W="$(mktemp -d)"
trap 'rm -rf "$W"' EXIT
names=()
for src in "$CMP"/*_bench.okay; do
  n="$(basename "$src" .okay)"
  [[ "$n" == thread_* ]] && continue
  (cd "$CMP" && "$OK" build --release "$n.okay" -o "$W/$n.native" > /dev/null 2>&1) || { echo "native build failed: $n"; continue; }
  (cd "$CMP" && "$OK" build --release --target wasm32 "$n.okay" -o "$W/$n.wasm" > /dev/null 2>&1) || { echo "wasm32 build failed: $n"; continue; }
  names+=("$n")
done
node "$HERE/browser_run.js" "$W/${names[0]}.js" $(for n in "${names[@]}"; do echo "$W/$n.wasm"; done) > /dev/null
echo "| Benchmark | native bytes | wasm bytes | native ms | wasm ms | wasm / native | same output |"
echo "|---|---|---|---|---|---|---|"
for n in "${names[@]}"; do
  best=""
  for r in 1 2 3; do
    s=$(date +%s%N); (cd "$CMP" && "$W/$n.native" > "$W/$n.nout" 2>&1); e=$(date +%s%N)
    t=$(( (e - s) / 1000 ))
    [[ -z "$best" || "$t" -lt "$best" ]] && best=$t
  done
  nms=$(awk -v t="$best" 'BEGIN { printf "%.1f", t / 1000 }')
  wms=$(cat "$W/$n.wasm.ms")
  ratio=$(awk -v a="$wms" -v b="$nms" 'BEGIN { if (b > 0) printf "%.2f", a / b; else print "-" }')
  same=no; cmp -s "$W/$n.nout" "$W/$n.wasm.out" && same=yes
  echo "| $n | $(stat -c %s "$W/$n.native") | $(stat -c %s "$W/$n.wasm") | $nms | $wms | $ratio | $same |"
done

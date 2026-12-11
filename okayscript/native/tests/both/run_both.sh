#!/usr/bin/env bash
# One language on both sides (audit row U-18): every program here runs through the native compiler (`okayscript run`)
# and the script VM (`okayscript script`), and the two must agree.
#   run_both.sh <okayscript>
# agree/<name>.okay       both run it: exit 0, and both outputs (stdout and stderr) byte for byte equal to <name>.out
# refuse/<name>.okay      both refuse it: an exit code from 1 to 127 (no crash), and both name the same line
#                         ("<name>.okay:<line>:<column>:", the line the same on both sides)
# panic/<name>.okay      both stop with a panic (exit code 70) and print the same: their output with the "  at ..."
#                         lines of the trace left out (the trace names functions and columns each side's own way) is
#                         byte for byte <name>.out, which ends with the "panic: <message>" line
# vm_refuses/<name>.okay  a native feature the VM does not have yet: natively it prints <name>.out (exit 0); the VM
#                         must refuse it with a line and column, never run it into a different answer (as `return
#                         try Div(a, 0)` once returned 0 without calling Div). When the VM gains the feature, the
#                         case moves to agree/.
# The expected outputs were worked out by hand and checked against both sides. Our own code.
set -u
OK="${1:-$(dirname "$0")/../../build/okayscript}"
OK="$(cd "$(dirname "$OK")" && pwd)/$(basename "$OK")"
HERE="$(cd "$(dirname "$0")" && pwd)"
W="$(mktemp -d)"
trap 'rm -rf "$W"' EXIT
pass=0
fail=0
bad() { echo "FAIL both $1"; fail=$((fail + 1)); }
# <dir>/<name>.flags, if there, holds options given to both commands before the file (`-D NAME=VALUE`, design note 195)
# run <command> <dir> <file>: output (stdout and stderr) to $W/out, exit code to rc
run() {
  local flags=()
  [[ -f "$HERE/$2/${3%.okay}.flags" ]] && read -r -a flags < "$HERE/$2/${3%.okay}.flags"
  (cd "$HERE/$2" && timeout 60 "$OK" "$1" "${flags[@]}" "$3" > "$W/out" 2>&1); rc=$?
}
# the line of the first "<file>:<line>:<column>:" in $W/out ("" when there is none)
where() { grep -o -m1 -E "^$1:[0-9]+:[0-9]+:" "$W/out" | cut -d: -f2; }

for src in "$HERE"/agree/*.okay; do
  f="$(basename "$src")"; name="${f%.okay}"
  for cmd in run script; do
    run "$cmd" agree "$f"
    if [[ "$rc" != 0 ]] || ! cmp -s "$W/out" "$HERE/agree/$name.out"; then
      bad "agree/$name ($cmd): exit $rc, output:"; head -n 5 "$W/out"
    else pass=$((pass + 1)); fi
  done
done
for src in "$HERE"/refuse/*.okay; do
  f="$(basename "$src")"; name="${f%.okay}"
  lines=()
  for cmd in run script; do
    run "$cmd" refuse "$f"
    line="$(where "$f")"
    if [[ "$rc" == 0 || "$rc" -ge 128 || -z "$line" ]]; then
      bad "refuse/$name ($cmd): exit $rc, output:"; head -n 3 "$W/out"
    else pass=$((pass + 1)); lines+=("$line"); fi
  done
  if [[ "${#lines[@]}" == 2 && "${lines[0]}" != "${lines[1]}" ]]; then
    bad "refuse/$name: run names line ${lines[0]}, script line ${lines[1]}"
  fi
done
for src in "$HERE"/panic/*.okay; do
  f="$(basename "$src")"; name="${f%.okay}"
  for cmd in run script; do
    run "$cmd" panic "$f"
    grep -v '^  at ' "$W/out" > "$W/notrace"
    if [[ "$rc" != 70 ]] || ! cmp -s "$W/notrace" "$HERE/panic/$name.out"; then
      bad "panic/$name ($cmd): exit $rc, output:"; head -n 5 "$W/out"
    else pass=$((pass + 1)); fi
  done
done
for src in "$HERE"/vm_refuses/*.okay; do
  f="$(basename "$src")"; name="${f%.okay}"
  run run vm_refuses "$f"
  if [[ "$rc" != 0 ]] || ! cmp -s "$W/out" "$HERE/vm_refuses/$name.out"; then
    bad "vm_refuses/$name (run): exit $rc, output:"; head -n 5 "$W/out"
  else pass=$((pass + 1)); fi
  run script vm_refuses "$f"
  if [[ "$rc" == 0 || "$rc" -ge 128 || -z "$(where "$f")" ]]; then
    bad "vm_refuses/$name (script): exit $rc, output:"; head -n 3 "$W/out"
  else pass=$((pass + 1)); fi
done
echo "okayscript run and script agree: $pass passed, $fail failed"
[[ "$fail" == 0 ]]

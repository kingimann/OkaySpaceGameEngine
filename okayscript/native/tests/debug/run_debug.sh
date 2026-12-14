#!/usr/bin/env bash
# `okayscript debug` (stage 12): bash tests/debug/run_debug.sh <okayscript>
#  - --no-launch: the program and the gdb printers file are written beside the source and the plan printed (exe,
#    printers, debugger, command);
#  - with no debugger to be found (an empty PATH): exit code 69 and the instructions;
#  - when gdb is installed: a session through `okayscript debug` itself (commands on standard input) stops at the
#    `print` line of tests/debug/values.okay and prints a List, a Map, a string and a string_view through the printers;
#    and `--mi` answers in gdb's machine interface.
# The Windows side (WinDbg, Visual Studio) cannot run here; tests/pdb/run_lldb_pdb.sh reads a Windows program's PDB with
# LLDB instead. Our own code.
set -uo pipefail
OK="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
HERE="$(cd "$(dirname "$0")" && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cp "$HERE/values.okay" "$tmp/"
cd "$tmp" || exit 1
fail=0
plan="$("$OK" debug --no-launch values.okay one two 2>&1)" || { echo "FAIL: debug --no-launch: $plan"; exit 1; }
for key in exe printers debugger; do
  grep -q "^$key " <<< "$plan" || { echo "FAIL: debug --no-launch: no '$key' line"; fail=1; }
done
[[ -x "$tmp/values-debug" ]] || { echo "FAIL: debug: no executable values-debug"; fail=1; }
[[ -f "$tmp/values-debug.printers.py" ]] || { echo "FAIL: debug: no printers file"; fail=1; }
if command -v gdb > /dev/null; then
  grep -q "^command .*gdb -q -x .*values-debug.printers.py .*--args .*values-debug one two$" <<< "$plan" ||
    { echo "FAIL: debug --no-launch: the command line"; echo "$plan"; fail=1; }
fi
# no debugger anywhere: 69 and how to get one
empty="$(mktemp -d)"
out="$(PATH="$empty" OKAYSCRIPT_DEBUGGER= "$OK" debug values.okay 2>&1)"
code=$?
rmdir "$empty"
[[ $code == 69 ]] || { echo "FAIL: debug without a debugger: exit code $code, not 69"; fail=1; }
grep -q "gdb is not installed" <<< "$out" || { echo "FAIL: debug without a debugger: no instructions"; fail=1; }
if ! command -v gdb > /dev/null; then
  [[ $fail == 0 ]] && echo "debug: ok (--no-launch, no debugger; the gdb session skipped: no gdb on this machine)"
  exit $fail
fi
line="$(grep -n 'print(names' values.okay | cut -d: -f1)"
line2="$(grep -n 'print(r)' values.okay | cut -d: -f1)"
out="$(printf 'break values.okay:%s\nbreak values.okay:%s\nrun\ninfo locals\nprint names\nprint ages\nprint s\nprint view\nbt\ncontinue\ninfo args\nkill\nquit\n' "$line" "$line2" |
       timeout 120 "$OK" debug values.okay 2>&1)"
expect() {
  if ! grep -qE "$1" <<< "$out"; then
    echo "FAIL: debug: no line matching '$1'"
    fail=1
  fi
}
expect 'OkayScript printers loaded'
expect "Breakpoint 1, main \\(\\) at .*values\\.okay:$line"
expect 'names = List<int>, 2 items = \{10, 20\}'
expect 'ages = Map<string_view, int>, 1 items = \{\["ann"\] = 31\}'
expect '^s = "hello"|[^$]s = "hello"'
expect 'view = "hi"'
expect '\$1 = List<int>, 2 items = \{10, 20\}'
expect '\$3 = "hello"'
expect '\$4 = "hi"'
expect '#0  main \(\) at .*values\.okay:'
expect "Breakpoint 2, Scaled \\(n=6, by=7\\) at .*values\\.okay:$line2"  # parameters after their last use
expect '^by = 7'
if grep -q 'auto-load safe-path' <<< "$out"; then echo "FAIL: debug: gdb warned about auto-loading"; fail=1; fi
# the machine interface, for a front end
mi="$(printf -- '-gdb-version\n-gdb-exit\n' | timeout 60 "$OK" debug --mi values.okay 2>&1)"
grep -q '^\^done' <<< "$mi" && grep -q '^\^exit' <<< "$mi" || { echo "FAIL: debug --mi: no MI answers"; echo "$mi"; fail=1; }
if [[ $fail != 0 ]]; then
  echo "--- the gdb session:"
  echo "$out"
  exit 1
fi
echo "debug: ok (--no-launch, no debugger, a gdb session with List, Map, string and string_view printed, --mi)"

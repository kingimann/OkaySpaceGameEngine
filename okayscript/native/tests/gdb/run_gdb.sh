#!/usr/bin/env bash
# A scripted gdb session over an OkayScript program (stage 12: DWARF types and variables):
#   bash tests/gdb/run_gdb.sh <okayscript>
# builds tests/run/debug_info.okay for linux-x64 with --no-opt (so the optimizer keeps every variable), stops gdb at the `print` line of Area, and checks what `info args`, `info locals`, `print` of a struct, an array,
# an enum, an enum with data, a string_view and a double, and `bt` show. Skipped (exit 0, with a line saying so) when
# gdb is not installed. Our own code.
set -uo pipefail
OK="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
HERE="$(cd "$(dirname "$0")" && pwd)"
if ! command -v gdb > /dev/null; then
  echo "gdb: skipped (no gdb on this machine)"
  exit 0
fi
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cp "$HERE/../run/debug_info.okay" "$tmp/"
cd "$tmp" || exit 1
"$OK" build --no-opt debug_info.okay -o prog || { echo "FAIL: gdb: the program does not build"; exit 1; }
# two stops: at `long total = ...`, where the parameters are still in use (a parameter lives in a register only up to
# its last use; after that gdb says <optimized out>, as the location list says), then at the `print` line
first="$(grep -n 'long total = ' debug_info.okay | cut -d: -f1)"
line="$(grep -n 'print(\$"{label}' debug_info.okay | cut -d: -f1)"
out="$(gdb -batch -nx -q \
  -ex "break debug_info.okay:$first" -ex "break debug_info.okay:$line" -ex run \
  -ex "info args" -ex "print p" -ex "print p.y" -ex "print scale" -ex continue \
  -ex "info locals" \
  -ex "print weights" -ex "print weights[2]" -ex "print color" -ex "print shape" \
  -ex "print label" -ex "print half" -ex "print total" -ex "bt" -ex kill \
  ./prog 2>&1)"
fail=0
expect() {
  if ! grep -qE "$1" <<< "$out"; then
    echo "FAIL: gdb: no line matching '$1'"
    fail=1
  fi
}
expect '^Breakpoint 1, Area \(p=\.\.\., scale=2\) at .*debug_info\.okay:'"$first"
expect '^p = \{x = 3, y = 4\}'
expect '^scale = 2'
expect '^\$1 = \{x = 3, y = 4\}'
expect '^\$2 = 4'
expect '^\$3 = 2'
expect '^Breakpoint 2, Area \(p=.*\) at .*debug_info\.okay:'"$line"
expect '^weights = \{1, 2, 3\}'
expect '^color = Green'
expect '^shape = \{tag = Box, Box = \{w = 3, h = 4\}\}'
expect '^label = \{data = 0x[0-9a-f]+ "area.*, length = 4\}'
expect '^half = 0\.5'
expect '^total = 26'
expect '^\$4 = \{1, 2, 3\}'
expect '^\$5 = 3'
expect '^\$6 = Green'
expect '^\$7 = \{tag = Box, Box = \{w = 3, h = 4\}\}'
expect '^\$8 = \{data = 0x[0-9a-f]+ "area.*, length = 4\}'
expect '^\$9 = 0\.5'
expect '^\$10 = 26'
# never a wrong value: past its last use a parameter's register belongs to other values, and gdb must say so
expect '^#0  Area \(p=\.\.\., scale=(2|<optimized out>)\) at .*debug_info\.okay:'"$line"
expect '^#1  0x[0-9a-f]+ in main \(\) at .*debug_info\.okay:'
if [[ $fail != 0 ]]; then
  echo "--- the gdb session:"
  echo "$out"
  exit 1
fi
echo "gdb: ok (args, locals, a struct, an array, enums, a string_view, a double and the stack; two stops)"

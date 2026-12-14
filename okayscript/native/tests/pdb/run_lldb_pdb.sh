#!/usr/bin/env bash
# A Windows program's PDB read by a real debugger: bash tests/pdb/run_lldb_pdb.sh <okayscript>
# builds tests/run/debug_info.okay for windows-x64 with --no-opt (prog.exe and prog.pdb), loads them into LLDB (its
# own PDB reader, the same format WinDbg and Visual Studio read) without running anything, and checks that a breakpoint
# at a source line finds its address, the function, the line, the variables with their types and places at that
# address, a structure's layout and a function by name. Skipped (exit 0, with a line saying so) when lldb is not
# installed. Running the program under WinDbg or Visual Studio needs Windows: not done here. Our own code.
set -uo pipefail
OK="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
HERE="$(cd "$(dirname "$0")" && pwd)"
if ! command -v lldb > /dev/null; then
  echo "lldb pdb: skipped (no lldb on this machine)"
  exit 0
fi
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cp "$HERE/../run/debug_info.okay" "$tmp/"
cd "$tmp" || exit 1
"$OK" build --no-opt --target windows-x64 debug_info.okay -o prog.exe || { echo "FAIL: lldb pdb: the program does not build"; exit 1; }
[[ -f prog.pdb ]] || { echo "FAIL: lldb pdb: no prog.pdb beside prog.exe"; exit 1; }
line="$(grep -n 'print(\$"{label}' debug_info.okay | cut -d: -f1)"
bp="$(timeout 120 lldb -b -o "target create prog.exe" -o "breakpoint set -f debug_info.okay -l $line" 2>&1)"
addr="$(grep -oE 'address = 0x[0-9a-f]+' <<< "$bp" | head -1 | cut -d' ' -f3)"
if [[ -z "$addr" ]]; then
  echo "FAIL: lldb pdb: the breakpoint at debug_info.okay:$line found no address"
  echo "$bp"
  exit 1
fi
out="$(timeout 120 lldb -b -o "target create prog.exe" -o "image lookup -a $addr -v" -o "image lookup -t Point" \
  -o "image lookup -t Color" -o "image lookup -n main" 2>&1)"
fail=0
expect() {
  if ! grep -qE "$1" <<< "$out"; then
    echo "FAIL: lldb pdb: no line matching '$1'"
    fail=1
  fi
}
expect 'Function: .*name = "Area"'
expect 'FuncType: .*compiler_type = "long long \(struct Point, int\)"'
expect "LineEntry: .*debug_info\\.okay:$line"
expect 'Variable: .*name = "weights", type = "int\[3\]".*DW_OP_breg6 RBP-'
expect 'Variable: .*name = "shape", type = "Shape"'
expect 'Variable: .*name = "label", type = "string_view"'
expect 'Variable: .*name = "total", type = "int64_t".*DW_OP_reg'
expect 'Variable: .*name = "half", type = "double".*DW_OP_regx'
expect 'name = "Point", byte-size = 8'
expect 'int x;'
expect 'int y;'
expect 'name = "Color", byte-size = 4'
expect '^    Green,'  # LLDB prints the names only; the values (Green = 5) are checked by check_pdb and llvm-pdbutil
expect 'Summary: prog\.exe`main at debug_info\.okay:'
if [[ $fail != 0 ]]; then
  echo "--- lldb:"
  echo "$out"
  exit 1
fi
echo "lldb pdb: ok (a breakpoint at a line, the function, its line, variables, a struct, an enum, main by name)"

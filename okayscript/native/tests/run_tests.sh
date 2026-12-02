#!/usr/bin/env bash
# The native compiler's exit test (docs/scripting/okayscript_systems_design.md, stages 2, 3a and 3b).
#   run_tests.sh <okayscript> <check_exe> <check_dwarf>
# run/NAME.okay    is compiled with `okayscript build`, the program runs as a real process, and its standard output and
#                  exit code must equal run/NAME.out and run/NAME.code (default 0); its standard error must be empty; its
#                  executable must pass check_exe (static ELF, no interpreter, no dynamic section, no C library, only our
#                  own code in the map). run/NAME.flags, if there, holds extra `okayscript build` options (the programs
#                  that wrap on purpose use --release).
# panic/NAME.okay  is built and run the same way, but must end with exit code 70; its standard error must equal
#                  panic/NAME.err exactly ("panic: message", then one "  at function (file:line:col)" line per frame,
#                  innermost first), and its standard output (what it printed before the panic) panic/NAME.out (a missing
#                  file means nothing printed).
# bad/NAME.okay    must be refused with exit code 2, and the first line of standard error must equal bad/NAME.err
#                  (file:line:column: error CODE: message).
# A program may also be a folder NAME/ with NAME/main.okay and its other module files (imports), in run/, panic/ and bad/;
# its expected files are NAME/main.out, main.code, main.err and main.flags. The files beside main.okay are only read when
# main.okay imports them.
# Every executable is also read by check_dwarf: its .debug_line section and the trace table the panic routine walks must
# agree. A program with a NAME.rows file must have the rows that file lists (a function and line:col per line) inside
# that function's address range.
# OKAYSCRIPT_BUILD_FLAGS adds options to every `okayscript build` (for example --no-opt: the same results without
# OkayCodegen's optimizer).
# Expected outputs were worked out by hand (the comments in the programs say how where it is not obvious).
set -u
cd "$(dirname "$0")"
OK="${1:-../build/okayscript}"
CHECK="${2:-../build/check_exe}"
DWARF="${3:-../build/check_dwarf}"
for tool in "$OK" "$CHECK" "$DWARF"; do
  if [[ ! -x "$tool" ]]; then
    echo "FAIL: no tool at $tool"
    exit 1
  fi
done
read -r -a EXTRA <<< "${OKAYSCRIPT_BUILD_FLAGS:-}"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
failed=()

# The programs of one kind: NAME.okay files, and NAME/main.okay folders. Prints the path without ".okay".
programs() {
  local dir="$1" f
  for f in "$dir"/*.okay "$dir"/*/main.okay; do
    [[ -e "$f" ]] && echo "${f%.okay}"
  done
}

# Build $base.okay and run it; leaves the exit code in $code, and a problem text in $problem.
build_and_run() {
  local base="$1"
  local src="$base.okay" exe="$OUT/$(echo "$base" | tr / _)"
  problem=""
  code=-1
  local flags=()
  [[ -f "$base.flags" ]] && read -r -a flags < "$base.flags"
  if ! "$OK" build "$src" "${EXTRA[@]}" "${flags[@]}" -o "$exe" --map "$exe.map" 2> "$exe.cerr"; then
    problem="did not compile: $(head -n 1 "$exe.cerr")"
    return 1
  fi
  "$exe" > "$exe.got" 2> "$exe.goterr"
  code=$?
  if ! check_out="$("$CHECK" "$exe" "$exe.map" 2>&1)"; then problem="executable check: $check_out"; fi
  local rows=()
  [[ -f "$base.rows" ]] && rows=("$base.rows")
  if ! dwarf_out="$("$DWARF" "$exe" "${rows[@]}" 2>&1)"; then problem="$problem; line table check: $dwarf_out"; fi
  return 0
}

pass=0
fail=0
for base in $(programs run); do
  name="${base#run/}"
  if ! build_and_run "$base"; then
    echo "FAIL run/$name: $problem"
    fail=$((fail + 1)); failed+=("run/$name"); continue
  fi
  exe="$OUT/$(echo "$base" | tr / _)"
  want_code=0
  [[ -f "$base.code" ]] && want_code="$(tr -d '[:space:]' < "$base.code")"
  if [[ "$code" != "$want_code" ]]; then problem="$problem; exit code $code, expected $want_code"; fi
  if ! cmp -s "$exe.got" "$base.out"; then
    problem="$problem; stdout differs: $(diff "$exe.got" "$base.out" | head -n 6 | tr '\n' '|')"
  fi
  if [[ -s "$exe.goterr" ]]; then problem="$problem; stderr not empty: $(head -n 1 "$exe.goterr")"; fi
  if [[ -n "$problem" ]]; then
    echo "FAIL run/$name: $problem"
    fail=$((fail + 1)); failed+=("run/$name")
  else
    pass=$((pass + 1))
  fi
done
run_pass=$pass
run_fail=$fail

pass=0
fail=0
for base in $(programs panic); do
  name="${base#panic/}"
  if ! build_and_run "$base"; then
    echo "FAIL panic/$name: $problem"
    fail=$((fail + 1)); failed+=("panic/$name"); continue
  fi
  exe="$OUT/$(echo "$base" | tr / _)"
  if [[ "$code" != 70 ]]; then problem="$problem; exit code $code, expected 70"; fi
  if ! cmp -s "$exe.goterr" "$base.err"; then
    problem="$problem; stderr differs: $(diff "$exe.goterr" "$base.err" | head -n 6 | tr '\n' '|')"
  fi
  if [[ -f "$base.out" ]]; then
    cmp -s "$exe.got" "$base.out" || problem="$problem; stdout differs: $(diff "$exe.got" "$base.out" | head -n 6 | tr '\n' '|')"
  elif [[ -s "$exe.got" ]]; then
    problem="$problem; stdout not empty: $(head -n 1 "$exe.got")"
  fi
  if [[ -n "$problem" ]]; then
    echo "FAIL panic/$name: $problem"
    fail=$((fail + 1)); failed+=("panic/$name")
  else
    pass=$((pass + 1))
  fi
done
panic_pass=$pass
panic_fail=$fail

pass=0
fail=0
for base in $(programs bad); do
  name="${base#bad/}"
  src="$base.okay"
  exe="$OUT/bad_$(echo "$base" | tr / _)"
  "$OK" build "$src" -o "$exe" > /dev/null 2> "$exe.err"
  code=$?
  got="$(head -n 1 "$exe.err")"
  want="$(head -n 1 "$base.err")"
  if [[ "$code" != 2 ]]; then
    echo "FAIL bad/$name: exit code $code, expected 2 ($got)"
    fail=$((fail + 1)); failed+=("bad/$name")
  elif [[ "$got" != "$want" ]]; then
    echo "FAIL bad/$name: got '$got', expected '$want'"
    fail=$((fail + 1)); failed+=("bad/$name")
  elif [[ -e "$exe" ]]; then
    echo "FAIL bad/$name: an executable was written"
    fail=$((fail + 1)); failed+=("bad/$name")
  else
    pass=$((pass + 1))
  fi
done
echo "native programs: $run_pass passed, $run_fail failed"
echo "panic programs: $panic_pass passed, $panic_fail failed"
echo "bad programs: $pass passed, $fail failed"
if (( run_fail + panic_fail + fail > 0 )); then
  exit 1
fi
exit 0

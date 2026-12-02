#!/usr/bin/env bash
# The native compiler's exit test (docs/scripting/okayscript_systems_design.md, stages 2 and 3a).
#   run_tests.sh <okayscript> <check_exe>
# run/NAME.okay    is compiled with `okayscript build`, the program runs as a real process, and its standard output and
#                  exit code must equal run/NAME.out and run/NAME.code (default 0); its standard error must be empty; its
#                  executable must pass check_exe (static ELF, no interpreter, no dynamic section, no C library, only our
#                  own code in the map). run/NAME.flags, if there, holds extra `okayscript build` options (the programs
#                  that wrap on purpose use --release).
# panic/NAME.okay  is built and run the same way, but must end with exit code 70; its standard error must equal
#                  panic/NAME.err exactly ("panic: message", then "  at file:line:col"), and its standard output
#                  (what it printed before the panic) panic/NAME.out (a missing file means nothing printed).
# bad/NAME.okay    must be refused with exit code 2, and the first line of standard error must equal bad/NAME.err
#                  (file:line:column: error CODE: message).
# OKAYSCRIPT_BUILD_FLAGS adds options to every `okayscript build` (for example --no-opt: the same results without
# OkayCodegen's optimizer).
# Expected outputs were worked out by hand (the comments in the programs say how where it is not obvious).
set -u
cd "$(dirname "$0")"
OK="${1:-../build/okayscript}"
CHECK="${2:-../build/check_exe}"
if [[ ! -x "$OK" ]]; then
  echo "FAIL: no compiler at $OK"
  exit 1
fi
if [[ ! -x "$CHECK" ]]; then
  echo "FAIL: no executable checker at $CHECK"
  exit 1
fi
read -r -a EXTRA <<< "${OKAYSCRIPT_BUILD_FLAGS:-}"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
failed=()

# Build $dir/$name.okay and run it; leaves the exit code in $code, and a problem text in $problem.
build_and_run() {
  local dir="$1" name="$2"
  local src="$dir/$name.okay" exe="$OUT/$dir.$name"
  problem=""
  code=-1
  local flags=()
  [[ -f "$dir/$name.flags" ]] && read -r -a flags < "$dir/$name.flags"
  if ! "$OK" build "$src" "${EXTRA[@]}" "${flags[@]}" -o "$exe" --map "$exe.map" 2> "$exe.cerr"; then
    problem="did not compile: $(head -n 1 "$exe.cerr")"
    return 1
  fi
  "$exe" > "$exe.got" 2> "$exe.goterr"
  code=$?
  if ! check_out="$("$CHECK" "$exe" "$exe.map" 2>&1)"; then problem="executable check: $check_out"; fi
  return 0
}

pass=0
fail=0
for src in run/*.okay; do
  name="$(basename "$src" .okay)"
  if ! build_and_run run "$name"; then
    echo "FAIL run/$name: $problem"
    fail=$((fail + 1)); failed+=("run/$name"); continue
  fi
  exe="$OUT/run.$name"
  want_code=0
  [[ -f "run/$name.code" ]] && want_code="$(tr -d '[:space:]' < "run/$name.code")"
  if [[ "$code" != "$want_code" ]]; then problem="$problem; exit code $code, expected $want_code"; fi
  if ! cmp -s "$exe.got" "run/$name.out"; then
    problem="$problem; stdout differs: $(diff "$exe.got" "run/$name.out" | head -n 6 | tr '\n' '|')"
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
for src in panic/*.okay; do
  [[ -e "$src" ]] || continue
  name="$(basename "$src" .okay)"
  if ! build_and_run panic "$name"; then
    echo "FAIL panic/$name: $problem"
    fail=$((fail + 1)); failed+=("panic/$name"); continue
  fi
  exe="$OUT/panic.$name"
  if [[ "$code" != 70 ]]; then problem="$problem; exit code $code, expected 70"; fi
  if ! cmp -s "$exe.goterr" "panic/$name.err"; then
    problem="$problem; stderr differs: $(diff "$exe.goterr" "panic/$name.err" | head -n 6 | tr '\n' '|')"
  fi
  if [[ -f "panic/$name.out" ]]; then
    cmp -s "$exe.got" "panic/$name.out" || problem="$problem; stdout differs: $(diff "$exe.got" "panic/$name.out" | head -n 6 | tr '\n' '|')"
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
for src in bad/*.okay; do
  name="$(basename "$src" .okay)"
  "$OK" build "$src" -o "$OUT/bad_$name" > /dev/null 2> "$OUT/$name.err"
  code=$?
  got="$(head -n 1 "$OUT/$name.err")"
  want="$(head -n 1 "bad/$name.err")"
  if [[ "$code" != 2 ]]; then
    echo "FAIL bad/$name: exit code $code, expected 2 ($got)"
    fail=$((fail + 1)); failed+=("bad/$name")
  elif [[ "$got" != "$want" ]]; then
    echo "FAIL bad/$name: got '$got', expected '$want'"
    fail=$((fail + 1)); failed+=("bad/$name")
  elif [[ -e "$OUT/bad_$name" ]]; then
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

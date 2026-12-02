#!/usr/bin/env bash
# The native compiler's exit test (docs/scripting/okayscript_systems_design.md, stage 2).
#   run_tests.sh <okayscript> <check_exe>
# run/NAME.okay  is compiled with `okayscript build`, the program runs as a real process, and its standard output and
#                exit code must equal run/NAME.out and run/NAME.code (default 0); its executable must pass check_exe
#                (static ELF, no interpreter, no dynamic section, no C library, only our own code in the map).
# bad/NAME.okay  must be refused with exit code 2, and the first line of standard error must equal bad/NAME.err
#                (file:line:column: error CODE: message).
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
pass=0
fail=0
failed=()
for src in run/*.okay; do
  name="$(basename "$src" .okay)"
  exe="$OUT/$name"
  if ! "$OK" build "$src" "${EXTRA[@]}" -o "$exe" --map "$OUT/$name.map" 2> "$OUT/$name.cerr"; then
    echo "FAIL run/$name: did not compile: $(head -n 1 "$OUT/$name.cerr")"
    fail=$((fail + 1)); failed+=("run/$name"); continue
  fi
  "$exe" > "$OUT/$name.got" 2> "$OUT/$name.goterr"
  code=$?
  want_code=0
  [[ -f "run/$name.code" ]] && want_code="$(tr -d '[:space:]' < "run/$name.code")"
  problem=""
  if [[ "$code" != "$want_code" ]]; then problem="exit code $code, expected $want_code"; fi
  if ! cmp -s "$OUT/$name.got" "run/$name.out"; then
    problem="$problem; stdout differs: $(diff "$OUT/$name.got" "run/$name.out" | head -n 6 | tr '\n' '|')"
  fi
  if [[ -s "$OUT/$name.goterr" ]]; then problem="$problem; stderr not empty: $(head -n 1 "$OUT/$name.goterr")"; fi
  if ! check_out="$("$CHECK" "$exe" "$OUT/$name.map" 2>&1)"; then problem="$problem; executable check: $check_out"; fi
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
echo "bad programs: $pass passed, $fail failed"
if (( run_fail + fail > 0 )); then
  exit 1
fi
exit 0

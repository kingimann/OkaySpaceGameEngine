#!/usr/bin/env bash
# One shared check for the test runners (run_tests.sh, run_interop.sh): a program's run against its expected files.
#   expected_result <base> <exe> <code>
# <base>.out is the standard output it must print (compared with <exe>.got), <base>.code its exit code (default 0),
# <base>.err its standard error (compared with <exe>.goterr; without that file the standard error must be empty).
# Each difference is added to the caller's `problem` variable.
expected_result() {
  local base="$1" exe="$2" code="$3" want_code=0
  [[ -f "$base.code" ]] && want_code="$(tr -d '[:space:]' < "$base.code")"
  [[ "$code" != "$want_code" ]] && problem="$problem; exit code $code, expected $want_code"
  cmp -s "$exe.got" "$base.out" || problem="$problem; stdout differs: $(diff "$exe.got" "$base.out" | head -n 6 | tr '\n' '|')"
  if [[ -f "$base.err" ]]; then
    cmp -s "$exe.goterr" "$base.err" || problem="$problem; stderr differs: $(diff "$exe.goterr" "$base.err" | head -n 6 | tr '\n' '|')"
  elif [[ -s "$exe.goterr" ]]; then
    problem="$problem; stderr not empty: $(head -n 1 "$exe.goterr")"
  fi
  problem="${problem#; }"
  return 0
}

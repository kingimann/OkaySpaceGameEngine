#!/usr/bin/env bash
# `okayscript test` and `okayscript doc` tests (Test.hpp, Doc.hpp, design note 114):
#   bash tests/testcmd/run_testcmd.sh <okayscript>
#  1. test: shapes_test.okay's 8 tests (passing, failing Equal/True/Near checks, a panic, a test after the panic) give
#     shapes_test.expected exactly and exit 1; the same with --release gives shapes_test.release.expected (overflow wraps
#     there, so that test fails its check instead of panicking); --filter Near gives filter.expected; aliased_test.okay
#     (okay.test imported `as t`, `@t.test` and `@test`) passes with exit 0; errors_test.okay's tests that throw (an
#     error that leaves one fails it) give errors_test.expected; the files in bad/ (a test that takes a value,
#     a file with its own main) are refused with bad.expected and exit 2; a filter that matches nothing exits 0;
#  2. doc: ../doc/geometry.okay gives ../doc/geometry.expected.md on standard output, and the same page in <folder>/geometry.md
#     with -o; a file with a mistake exits 2; no file exits 64.
# Prints "test and doc: N passed, M failed" and exits 1 on a failure. Our own code.
set -uo pipefail
OK="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
HERE="$(cd "$(dirname "$0")" && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
pass=0
fail=0

# expect <name> <wanted exit code> <expected file or -> <command...>: runs it in this folder, compares the output
expect() {
  local name="$1" want="$2" file="$3"
  shift 3
  local out rc
  out="$(cd "$HERE" && "$@" 2>&1)"
  rc=$?
  if [[ "$rc" != "$want" ]]; then
    echo "FAIL test/doc $name: exit code $rc, want $want"
    echo "$out" | head -20
    fail=$((fail + 1))
    return
  fi
  if [[ "$file" != "-" ]] && [[ "$out" != "$(cat "$HERE/$file")" ]]; then
    echo "FAIL test/doc $name: not the expected output"
    diff <(echo "$out") "$HERE/$file" | head -20
    fail=$((fail + 1))
    return
  fi
  pass=$((pass + 1))
}

expect shapes 1 shapes_test.expected "$OK" test shapes_test.okay
expect shapes-release 1 shapes_test.release.expected "$OK" test shapes_test.okay --release
expect filter 1 filter.expected "$OK" test --filter Near shapes_test.okay
expect aliased 0 - "$OK" test aliased_test.okay
expect throwing 1 errors_test.expected "$OK" test errors_test.okay  # `@test .. throws E` (design note 211)
expect bad 2 bad.expected "$OK" test bad
expect no-match 0 - "$OK" test --filter NoSuchTest shapes_test.okay
expect test-usage 64 - "$OK" test --filter

expect doc-stdout 0 ../doc/geometry.expected.md "$OK" doc ../doc/geometry.okay
expect doc-folder 0 - "$OK" doc ../doc/geometry.okay -o "$tmp/pages"
if [[ -f "$tmp/pages/geometry.md" ]] && diff -q "$tmp/pages/geometry.md" "$HERE/../doc/geometry.expected.md" > /dev/null; then
  pass=$((pass + 1))
else
  echo "FAIL test/doc doc-folder: $tmp/pages/geometry.md is not the expected page"
  fail=$((fail + 1))
fi
printf 'module broken\npublic function F() -> int {\n    return true\n}\n' > "$tmp/broken.okay"
expect doc-mistake 2 - "$OK" doc "$tmp/broken.okay"
expect doc-usage 64 - "$OK" doc

echo "test and doc: $pass passed, $fail failed"
(( fail == 0 ))

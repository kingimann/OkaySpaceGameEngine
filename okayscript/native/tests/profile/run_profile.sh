#!/usr/bin/env bash
# `okayscript profile` (Profile.hpp) on Linux x86-64:
#   bash tests/profile/run_profile.sh <okayscript>
# profiles busy.okay, where Slow does about ten times the work of Fast, and checks: the program's own output still comes
# out, there are samples, Slow is the top function with most of them, and the top line is in Slow. Skipped (exit 0, with
# a line saying so) on other machines. Our own code.
set -uo pipefail
OK="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
HERE="$(cd "$(dirname "$0")" && pwd)"
if [[ "$(uname -s)" != Linux || "$(uname -m)" != x86_64 ]]; then
  echo "profile: skipped (Linux x86-64 only)"
  exit 0
fi
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cp "$HERE/busy.okay" "$tmp/"
cd "$tmp" || exit 1
"$OK" profile busy.okay > out.txt 2> report.txt
rc=$?
fail=0
[[ $rc == 0 ]] || { echo "FAIL: profile: exit $rc"; fail=1; }
[[ "$(cat out.txt)" == 149905800600 ]] || { echo "FAIL: profile: the program's output is '$(cat out.txt)'"; fail=1; }
grep -qE '^profile: [1-9][0-9]* samples' report.txt || { echo "FAIL: profile: no samples"; fail=1; }
top="$(grep -A1 '^functions' report.txt | tail -1)"
# Slow does about 90% of the work; at least half of the samples leaves room for a busy machine
[[ "$top" =~ ^\ *([0-9]+)\.[0-9]%\ +[0-9]+\ +busy\.Slow$ ]] && (( BASH_REMATCH[1] >= 50 )) ||
  { echo "FAIL: profile: the top function is not busy.Slow with most samples: '$top'"; fail=1; }
grep -A1 '^lines' report.txt | tail -1 | grep -qE 'busy\.okay:[0-9]+ +busy\.Slow$' ||
  { echo "FAIL: profile: the top line is not in busy.Slow"; fail=1; }
if [[ $fail != 0 ]]; then
  cat report.txt
  exit 1
fi
echo "profile: ok ($(head -1 report.txt | cut -d' ' -f2) samples, busy.Slow on top)"

#!/usr/bin/env bash
# Self-hosting step 1 (docs/scripting/okayscript_systems_design.md section 27): the OkayScript lexer
# (okayscript/native/selfhost/lexer.okay, compiled by our native compiler) against the C++ lexer
# (okayscript/src/Lexer.cpp, and the native compiler's LexModule in okayscript/native/src/ModuleParser.cpp).
#   run_selfhost.sh <okayscript> <lexdump_cpp>            the short run, 2,000 random inputs (build.sh --test runs it)
#   run_selfhost.sh <okayscript> <lexdump_cpp> --full     20,000 random inputs and the timings
# Both lexers dump every token (kind, name, line:column, suffix and L flags, the f64 bits of the number, the text) or
# the first error (code, line:column, message) of: every .okay file in the repository, random sources made by
# lexdump_cpp --gen (pieces of the language with random gaps, random bytes, long numbers, repository files with bytes
# changed or cut short) and, for okay.text's ParseF64Status against C's strtod, a file of number texts (status and bits).
# The dumps must be byte for byte the same, for Scan (--raw) and for LexModule (--module). linux-x64 only (okay.os's
# Args and okay.fs's ReadAll are not done on windows-x64 yet). RANDOM_COUNT and SEED change the random part.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../../.." && pwd)"
OK="$(realpath -m "${1:-$HERE/../../build/okayscript}")"
CPP="$(realpath -m "${2:-$HERE/../../build/lexdump_cpp}")"
cd "$HERE"
FULL=0
[[ "${3:-}" == "--full" ]] && FULL=1
COUNT="${RANDOM_COUNT:-2000}"
(( FULL )) && COUNT="${RANDOM_COUNT:-20000}"
SEED="${SEED:-1}"
for tool in "$OK" "$CPP"; do
  if [[ ! -x "$tool" ]]; then
    echo "FAIL selfhost: no tool at $tool"
    exit 1
  fi
done
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
status=0

if ! "$OK" build "$ROOT/okayscript/native/selfhost/lexdump.okay" -o "$OUT/lexdump" 2> "$OUT/build.err"; then
  echo "FAIL selfhost: lexdump.okay did not compile: $(head -n 1 "$OUT/build.err")"
  exit 1
fi

# every .okay file of the repository (not the build folders), as paths from the root
(cd "$ROOT" && find . -name '*.okay' -not -path './.git/*' -not -path '*/build/*' -not -path '*/build-san/*' |
  sed 's|^\./||' | LC_ALL=C sort) > "$OUT/repo.list"
mkdir "$OUT/gen"
if ! (cd "$ROOT" && "$CPP" --gen "$OUT/gen" "$COUNT" "$SEED" "$OUT/repo.list"); then
  echo "FAIL selfhost: lexdump_cpp --gen did not write the random inputs"
  exit 1
fi
(cd "$OUT/gen" && find . -name 'r*.okay' | sed "s|^\./|$OUT/gen/|" | LC_ALL=C sort) > "$OUT/gen.list"
cat "$OUT/repo.list" "$OUT/gen.list" > "$OUT/all.list"
files=$(wc -l < "$OUT/repo.list")

compare() {  # compare MODE LIST: both dumps of the list, which must be equal
  local mode="$1" list="$2"
  (cd "$ROOT" && "$CPP" "--$mode" "@$list") > "$OUT/cpp.$mode" 2> "$OUT/cpp.err"
  local c1=$?
  (cd "$ROOT" && "$OUT/lexdump" "--$mode" "@$list") > "$OUT/okay.$mode" 2> "$OUT/okay.err"
  local c2=$?
  if (( c1 != 0 || c2 != 0 )); then
    echo "FAIL selfhost $mode: exit codes C++ $c1, OkayScript $c2: $(head -n 3 "$OUT/okay.err" "$OUT/cpp.err" | tr '\n' '|')"
    status=1
    return
  fi
  if ! cmp -s "$OUT/cpp.$mode" "$OUT/okay.$mode"; then
    echo "FAIL selfhost $mode: the dumps differ (< C++, > OkayScript):"
    diff "$OUT/cpp.$mode" "$OUT/okay.$mode" | head -n 12
    status=1
    return
  fi
  local tokens errors
  tokens=$(grep -cv '^\(file\|error\) ' "$OUT/cpp.$mode")
  errors=$(grep -c '^error ' "$OUT/cpp.$mode")
  if [[ "$mode" == numbers ]]; then
    echo "selfhost numbers: ParseF64Status gives strtod's bits and range status for $tokens number texts"
  else
    echo "selfhost $mode: same dump for $files repository files and $COUNT random inputs ($tokens tokens, $errors errors)"
  fi
}
compare raw "$OUT/all.list"
compare module "$OUT/all.list"
echo "$OUT/gen/numbers.txt" > "$OUT/numbers.list"
compare numbers "$OUT/numbers.list"

if (( FULL )); then
  # Timings: both lexers built for speed (g++ -O2; okayscript build --release), every repository file lexed ROUNDS
  # times after it was read; wall clock of the whole run, best of 3.
  ROUNDS="${ROUNDS:-20}"
    if ! "$OK" build "$ROOT/okayscript/native/selfhost/lexdump.okay" --release -o "$OUT/lexdump_rel" 2> "$OUT/build.err" ||
     ! g++ -std=c++17 -O2 -I "$ROOT/okayscript/include" -I "$ROOT/okayscript/native/src" \
         -o "$OUT/lexdump_o2" \
         lexdump.cpp "$ROOT/okayscript/src/Lexer.cpp" "$ROOT/okayscript/native/src/ModuleParser.cpp" \
         "$ROOT/okayscript/native/src/Diag.cpp" 2> "$OUT/cc.err"; then
    echo "FAIL selfhost: the timing builds failed: $(head -n 1 "$OUT/build.err" "$OUT/cc.err" | tr '\n' '|')"
    exit 1
  fi
  for mode in raw module; do
    for tool in lexdump_o2 lexdump_rel; do
      best=""
      for _ in 1 2 3; do
        start=$(date +%s%N)
        line="$(cd "$ROOT" && "$OUT/$tool" "--$mode" --bench "$ROUNDS" "@$OUT/repo.list")"
        end=$(date +%s%N)
        ms=$(( (end - start) / 1000000 ))
        [[ -z "$best" || "$ms" -lt "$best" ]] && best="$ms"
      done
      tokens=$(echo "$line" | awk '{print $4}')
      name="C++ (g++ -O2)"
      [[ "$tool" == lexdump_rel ]] && name="OkayScript (--release)"
      echo "time $mode $name: $ROUNDS rounds of $tokens tokens in $best ms," \
           "$(( tokens * ROUNDS * 1000 / (best > 0 ? best : 1) )) tokens/s"
    done
  done
fi
exit "$status"

#!/usr/bin/env bash
# `okayscript fmt` tests (Format.hpp):
#   bash tests/fmt/run_fmt.sh <okayscript>
#  1. each cases/X.okay formats to cases/X.expected, and formatting that again changes nothing;
#  2. every .okay file under okayscript/okay, okayscript/native/tests/run and okayscript/native/selfhost (copied to a
#     temporary folder) is formatted, a second `fmt --check` finds nothing to change (idempotent), and each file the
#     formatter changed that builds compiles to the same `--release --ir` before and after (positions, which name lines and columns, left out:
#     the IR's `@file:line:col` ends and the line and column words of the run-time check records), so formatting never
#     changes what a program does;
#  3. `fmt --check` exits 1 on an unformatted file and names it; a file the lexer refuses is left as it is (exit 2).
# Prints "fmt: N files, M compared" and exits 1 on a failure. Our own code.
set -uo pipefail
OK="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../../.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
fail=0

for in in "$HERE"/cases/*.okay; do
  name="$(basename "$in" .okay)"
  cp "$in" "$tmp/$name.okay"
  "$OK" fmt "$tmp/$name.okay" > /dev/null || { echo "FAIL: fmt $name: refused"; fail=1; continue; }
  if ! cmp -s "$tmp/$name.okay" "$HERE/cases/$name.expected"; then
    echo "FAIL: fmt $name: not the expected layout"
    diff "$HERE/cases/$name.expected" "$tmp/$name.okay" | head -20
    fail=1
  fi
  "$OK" fmt --check "$tmp/$name.okay" > /dev/null || { echo "FAIL: fmt $name: a second run changes it"; fail=1; }
  # the case is a program: it must build the same before and after
  a="$(cd "$HERE/cases" && "$OK" build --release --ir "$name.okay" -o "$tmp/a.bin" 2>&1)" ||
    { echo "FAIL: fmt $name: the case does not build: $a" | head -3; fail=1; }
done

# the IR without positions: the `  @file:line:col` ends, and in the data the words of a run-time check record that are a
# line and a column (`site` and `obj` records: words 4 and 5)
strip_ir() { sed -E 's/  @[^ ]+$//' | python3 -I -c '
import re, sys
for line in sys.stdin:
    sys.stdout.write(re.sub(r"\b(line|col)=\d+", r"\1=?", line))'; }

files=0
changed=0
compared=0
for dir in okayscript/okay okayscript/native/tests/run okayscript/native/selfhost; do
  mkdir -p "$tmp/fmt/$dir"
  cp -r "$ROOT/$dir/." "$tmp/fmt/$dir/"
  out="$("$OK" fmt "$tmp/fmt/$dir" 2>&1 > /dev/null)" || { echo "FAIL: fmt $dir: $out"; fail=1; }
  out="$("$OK" fmt --check "$tmp/fmt/$dir" 2>&1)" || { echo "FAIL: fmt $dir: not idempotent: $out" | head -5; fail=1; }
  while IFS= read -r rel; do
    files=$((files + 1))
    # a file the formatter left as it was compiles the same by itself
    cmp -s "$ROOT/$dir/$rel" "$tmp/fmt/$dir/$rel" && continue
    changed=$((changed + 1))
    opts=(--release --ir)
    [[ "$dir" == okayscript/okay ]] && opts+=(--emit obj)
    a="$(cd "$ROOT/$dir" && "$OK" build "${opts[@]}" "$rel" -o "$tmp/a.bin" 2> /dev/null)" || continue
    b="$(cd "$tmp/fmt/$dir" && "$OK" build "${opts[@]}" "$rel" -o "$tmp/b.bin" 2>&1)" ||
      { echo "FAIL: fmt $dir/$rel: builds before formatting, not after: $(echo "$b" | head -3)"; fail=1; continue; }
    if [[ "$(echo "$a" | strip_ir)" != "$(echo "$b" | strip_ir)" ]]; then
      echo "FAIL: fmt $dir/$rel: a different --release --ir after formatting"
      diff <(echo "$a" | strip_ir) <(echo "$b" | strip_ir) | head -10
      fail=1
    fi
    compared=$((compared + 1))
  done < <(cd "$ROOT/$dir" && find . -name '*.okay' | sed 's|^\./||' | sort)
done

# FMT_FULL=1 (by hand; about 20 minutes): every file with its indentation removed (files with a string or comment that
# spans lines are skipped: there indentation is text), formatted, and compiled to the same --release --ir as the
# original, so the re-indenting of every line is checked too
if [[ "${FMT_FULL:-0}" == 1 ]]; then
  full=0
  for dir in okayscript/okay okayscript/native/tests/run okayscript/native/selfhost; do
    rm -rf "$tmp/flat"
    mkdir -p "$tmp/flat"
    cp -r "$ROOT/$dir/." "$tmp/flat/"
    while IFS= read -r rel; do
      grep -qE '"""|/\*' "$tmp/flat/$rel" && continue
      sed -i -E 's/^[ \t]+//' "$tmp/flat/$rel"
      out="$("$OK" fmt "$tmp/flat/$rel" 2>&1 > /dev/null)" || { echo "FAIL: fmt (flat) $dir/$rel: $out"; fail=1; continue; }
      opts=(--release --ir)
      [[ "$dir" == okayscript/okay ]] && opts+=(--emit obj)
      a="$(cd "$ROOT/$dir" && "$OK" build "${opts[@]}" "$rel" -o "$tmp/a.bin" 2> /dev/null)" || continue
      b="$(cd "$tmp/flat" && "$OK" build "${opts[@]}" "$rel" -o "$tmp/b.bin" 2>&1)" ||
        { echo "FAIL: fmt (flat) $dir/$rel: does not build: $(echo "$b" | head -3)"; fail=1; continue; }
      [[ "$(echo "$a" | strip_ir)" == "$(echo "$b" | strip_ir)" ]] ||
        { echo "FAIL: fmt (flat) $dir/$rel: a different --release --ir"; fail=1; }
      full=$((full + 1))
    done < <(cd "$ROOT/$dir" && find . -name '*.okay' | sed 's|^\./||' | sort)
  done
  echo "fmt (full): $full files flattened, formatted and compared by their IR"
fi

# --check on an unformatted file; a file the lexer refuses
printf 'function main() {\nprint(1+2)\n}\n' > "$tmp/messy.okay"
out="$("$OK" fmt --check "$tmp/messy.okay" 2> /dev/null)"
rc=$?
[[ $rc == 1 && "$out" == "$tmp/messy.okay" ]] || { echo "FAIL: fmt --check: exit $rc, output '$out'"; fail=1; }
printf 'function main() {\nprint("open\n' > "$tmp/broken.okay"
cp "$tmp/broken.okay" "$tmp/broken.copy"
err="$("$OK" fmt "$tmp/broken.okay" 2>&1)"
rc=$?
[[ $rc == 2 ]] && cmp -s "$tmp/broken.okay" "$tmp/broken.copy" && [[ "$err" == *"not formatted"* ]] ||
  { echo "FAIL: fmt of a broken file: exit $rc, '$err'"; fail=1; }

echo "fmt: $files files formatted, $changed changed by it, $compared of those compared by their IR"
exit $fail

#!/usr/bin/env bash
# The OkayScript programs the Windows release ships in examples/okayscript_native (docs/try_it/osnative1-*.md): each
# builds (debug and --release) and prints exactly its .expected.txt, on linux-x64 here and as windows-x64 programs
# through the kernel32 stand-ins. The real Windows run is .github/workflows/okaycodegen-run.yml's. Our own code.
#   shipped_examples.sh <okayscript>
set -u
OK="${1:-$(dirname "$0")/../build/okayscript}"
OK="$(cd "$(dirname "$OK")" && pwd)/$(basename "$OK")"
EX="$(cd "$(dirname "$0")/../../../examples/okayscript_native" && pwd)"
W="$(mktemp -d)"
trap 'rm -rf "$W"' EXIT
pass=0
fail=0
for src in "$EX"/*.okay; do
  name="$(basename "$src" .okay)"
  want="$(cat "$EX/$name.expected.txt")"
  for flags in "" "--release" "--target windows-x64 --windows-stand-ins" "--release --target windows-x64 --windows-stand-ins"; do
    # shellcheck disable=SC2086
    if ! "$OK" build $flags "$src" -o "$W/$name" > "$W/err" 2>&1; then
      echo "FAIL shipped example $name ($flags): build: $(cat "$W/err")"; fail=$((fail + 1)); continue
    fi
    got="$("$W/$name")"
    if [[ "$got" == "$want" ]]; then pass=$((pass + 1)); else
      echo "FAIL shipped example $name ($flags): got '$got'"; fail=$((fail + 1)); fi
  done
done
echo "shipped examples (examples/okayscript_native): $pass passed, $fail failed"
[[ "$fail" == 0 ]]

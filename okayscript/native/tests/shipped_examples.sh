#!/usr/bin/env bash
# The OkayScript programs the Windows release ships in examples/okayscript_native (docs/try_it/osnative1-*.md), and
# the async echo server of examples/okayscript_async: each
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
# The async echo server of examples/okayscript_async (design note 73.7), in its one-program demo form (server and
# twenty clients over loopback, on a port the system picks); the two-program form is the try_it steps.
AS="$(cd "$(dirname "$0")/../../../examples/okayscript_async" && pwd)"
want="$(cat "$AS/async_echo_server.expected.txt")"
for flags in "" "--release" "--target windows-x64 --windows-stand-ins" "--release --target windows-x64 --windows-stand-ins"; do
  # shellcheck disable=SC2086
  if ! "$OK" build $flags "$AS/async_echo_server.okay" -o "$W/async_echo_server" > "$W/err" 2>&1 ||
     ! "$OK" build $flags "$AS/async_echo_client.okay" -o "$W/async_echo_client" > "$W/err" 2>&1; then
    echo "FAIL shipped example async_echo ($flags): build: $(cat "$W/err")"; fail=$((fail + 1)); continue
  fi
  got="$(timeout 60 "$W/async_echo_server" demo)"
  if [[ "$got" == "$want" ]]; then pass=$((pass + 1)); else
    echo "FAIL shipped example async_echo_server demo ($flags): got '$got'"; fail=$((fail + 1)); fi
done
echo "shipped examples (examples/okayscript_native, okayscript_async echo): $pass passed, $fail failed"
[[ "$fail" == 0 ]]

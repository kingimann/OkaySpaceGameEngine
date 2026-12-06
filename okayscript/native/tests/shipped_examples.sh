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
# examples/okayscript_ai (docs/try_it/osai-*.md): the demo imports the engine's AI ports, which the release copies beside
# it (scripts/build-windows-dist.sh); laid out the same way here. It must print its .out exactly.
AI="$(cd "$EX/../okayscript_ai" && pwd)"
mkdir -p "$W/ai"
cp "$AI"/*.okay "$W/ai/"
for f in grid_path perception navmesh; do cp "$EX/../../okayscript/engine/ai/$f.okay" "$W/ai/"; done
ai_pass=0
for flags in "" "--release" "--target windows-x64 --windows-stand-ins"; do
  # shellcheck disable=SC2086
  if ! "$OK" build $flags "$W/ai/path_demo.okay" -o "$W/ai/path_demo" > "$W/err" 2>&1; then
    echo "FAIL shipped example okayscript_ai/path_demo ($flags): build: $(cat "$W/err")"; fail=$((fail + 1)); continue
  fi
  if "$W/ai/path_demo" | cmp -s - "$AI/path_demo.out"; then pass=$((pass + 1)); ai_pass=$((ai_pass + 1)); else
    echo "FAIL shipped example okayscript_ai/path_demo ($flags): output differs from path_demo.out"; fail=$((fail + 1)); fi
done
echo "shipped examples (examples/okayscript_ai): $ai_pass of 3 builds print path_demo.out"
# examples/okayscript_stream (docs/try_it.md, "osstream"): the demo imports the engine's streaming and optimization
# ports, which the release copies beside it the same way. It must print its .out exactly.
ST="$(cd "$EX/../okayscript_stream" && pwd)"
mkdir -p "$W/stream"
cp "$ST"/*.okay "$W/stream/"
for f in streaming_grid lod mip_budget; do cp "$EX/../../okayscript/engine/stream/$f.okay" "$W/stream/"; done
st_pass=0
for flags in "" "--release" "--target windows-x64 --windows-stand-ins"; do
  # shellcheck disable=SC2086
  if ! "$OK" build $flags "$W/stream/stream_demo.okay" -o "$W/stream/stream_demo" > "$W/err" 2>&1; then
    echo "FAIL shipped example okayscript_stream/stream_demo ($flags): build: $(cat "$W/err")"; fail=$((fail + 1)); continue
  fi
  if "$W/stream/stream_demo" | cmp -s - "$ST/stream_demo.out"; then pass=$((pass + 1)); st_pass=$((st_pass + 1)); else
    echo "FAIL shipped example okayscript_stream/stream_demo ($flags): output differs from stream_demo.out"; fail=$((fail + 1)); fi
done
echo "shipped examples (examples/okayscript_stream): $st_pass of 3 builds print stream_demo.out"
[[ "$fail" == 0 ]]

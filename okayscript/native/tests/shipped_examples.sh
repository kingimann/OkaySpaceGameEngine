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
# examples/okayscript_audio (docs/try_it/osaudio-*.md): the same for the audio ports (WAV decoder, spatial effects,
# mixer arithmetic), which the release copies beside the demo.
AU="$(cd "$EX/../okayscript_audio" && pwd)"
mkdir -p "$W/audio"
cp "$AU"/*.okay "$W/audio/"
for f in wav spatial_fx mixer_math; do cp "$EX/../../okayscript/engine/audio/$f.okay" "$W/audio/"; done
au_pass=0
for flags in "" "--release" "--target windows-x64 --windows-stand-ins"; do
  # shellcheck disable=SC2086
  if ! "$OK" build $flags "$W/audio/audio_demo.okay" -o "$W/audio/audio_demo" > "$W/err" 2>&1; then
    echo "FAIL shipped example okayscript_audio/audio_demo ($flags): build: $(cat "$W/err")"; fail=$((fail + 1)); continue
  fi
  if "$W/audio/audio_demo" | cmp -s - "$AU/audio_demo.out"; then pass=$((pass + 1)); au_pass=$((au_pass + 1)); else
    echo "FAIL shipped example okayscript_audio/audio_demo ($flags): output differs from audio_demo.out"; fail=$((fail + 1)); fi
done
echo "shipped examples (examples/okayscript_audio): $au_pass of 3 builds print audio_demo.out"
# examples/okayscript_core (docs/try_it/oscore-*.md): the demo imports the engine's Core ports (text_util, css_color),
# which the release copies into engine/core beside it (scripts/build-windows-dist.sh; `import engine.core.text_util`
# finds engine/core/text_util.okay there); laid out the same way here.
CORE="$(cd "$EX/../okayscript_core" && pwd)"
mkdir -p "$W/core/engine/core"
cp "$CORE"/*.okay "$W/core/"
for f in text_util css_color; do cp "$EX/../../okayscript/engine/core/$f.okay" "$W/core/engine/core/"; done
core_pass=0
for flags in "" "--release" "--target windows-x64 --windows-stand-ins"; do
  # shellcheck disable=SC2086
  if ! "$OK" build $flags "$W/core/text_demo.okay" -o "$W/core/text_demo" > "$W/err" 2>&1; then
    echo "FAIL shipped example okayscript_core/text_demo ($flags): build: $(cat "$W/err")"; fail=$((fail + 1)); continue
  fi
  if "$W/core/text_demo" | cmp -s - "$CORE/text_demo.out"; then pass=$((pass + 1)); core_pass=$((core_pass + 1)); else
    echo "FAIL shipped example okayscript_core/text_demo ($flags): output differs from text_demo.out"; fail=$((fail + 1)); fi
done
echo "shipped examples (examples/okayscript_core): $core_pass of 3 builds print text_demo.out"
[[ "$fail" == 0 ]]

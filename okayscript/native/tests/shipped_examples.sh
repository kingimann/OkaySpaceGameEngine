#!/usr/bin/env bash
# The OkayScript programs the Windows release ships in examples/okayscript_native (docs/try_it/osnative1-*.md), and
# the async echo server of examples/okayscript_async and the Notes web application of examples/okayscript_web: each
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
# The Notes web application of examples/okayscript_web/notes (docs/design/okayscript_web.md): its REST API, page and
# middleware, in its demo form (the server and the program started again as the client, over a port the system picks),
# run from its folder so the server finds site/.
NW="$(cd "$(dirname "$0")/../../../examples/okayscript_web/notes" && pwd)"
want="$(cat "$NW/server.expected.txt")"
for flags in "" "--release" "--target windows-x64 --windows-stand-ins"; do
  # shellcheck disable=SC2086
  if ! "$OK" build $flags "$NW/server.okay" -o "$W/notes_server" > "$W/err" 2>&1; then
    echo "FAIL shipped example okayscript_web/notes ($flags): build: $(cat "$W/err")"; fail=$((fail + 1)); continue
  fi
  # The write token is compared by okay.crypto (libsodium), which the Windows stand-ins cannot load (they load no
  # libraries): there the build is checked, the demo runs on linux-x64 only.
  if [[ "$flags" != *windows* ]]; then
    got="$(cd "$NW" && timeout 60 "$W/notes_server" demo)"
    if [[ "$got" == "$want" ]]; then pass=$((pass + 1)); else
      echo "FAIL shipped example okayscript_web/notes demo ($flags): got '$got'"; fail=$((fail + 1)); fi
  fi
  # the shared contract: site/contract.d.ts must be what the server's message types give now
  if "$W/notes_server" contract | cmp -s - "$NW/site/contract.d.ts"; then pass=$((pass + 1)); else
    echo "FAIL shipped example okayscript_web/notes ($flags): site/contract.d.ts is not what 'server contract' writes"; fail=$((fail + 1)); fi
done
echo "shipped examples (examples/okayscript_native, okayscript_async echo, okayscript_web notes): $pass passed, $fail failed"
# Demos that import engine ports, which the release copies next to them (scripts/build-windows-dist.sh): each is laid out
# the same way in a work folder and built three ways, and must print its .out exactly.
#   ported_demo <folder in examples/> <demo name> <folder beside the demo for the ports> <port files in the repository>
ported_demo() {
  local dir="$1" demo="$2" sub="$3"
  shift 3
  local src work="$W/$dir" built=0
  src="$(cd "$EX/../$dir" && pwd)"
  mkdir -p "$work/$sub"
  cp "$src"/*.okay "$work/"
  for f in "$@"; do cp "$EX/../../$f" "$work/$sub/"; done
  for flags in "" "--release" "--target windows-x64 --windows-stand-ins"; do
    # shellcheck disable=SC2086
    if ! "$OK" build $flags "$work/$demo.okay" -o "$work/$demo" > "$W/err" 2>&1; then
      echo "FAIL shipped example $dir/$demo ($flags): build: $(cat "$W/err")"; fail=$((fail + 1)); continue
    fi
    if "$work/$demo" | cmp -s - "$src/$demo.out"; then pass=$((pass + 1)); built=$((built + 1)); else
      echo "FAIL shipped example $dir/$demo ($flags): output differs from $demo.out"; fail=$((fail + 1)); fi
  done
  echo "shipped examples (examples/$dir): $built of 3 builds print $demo.out"
}
# examples/okayscript_ai (docs/try_it/osai-*.md): the AI ports beside the demo.
ported_demo okayscript_ai path_demo . okayscript/engine/ai/grid_path.okay okayscript/engine/ai/perception.okay \
  okayscript/engine/ai/navmesh.okay
# examples/okayscript_stream (docs/try_it.md, "osstream"): the streaming grid, LOD and mip budget ports beside the demo.
ported_demo okayscript_stream stream_demo . okayscript/engine/stream/streaming_grid.okay okayscript/engine/stream/lod.okay \
  okayscript/engine/stream/mip_budget.okay
# examples/okayscript_audio: the audio ports (the room and distance effects, the mixer maths) beside the demo; the WAV
# reader is okay.audio, in the standard library.
ported_demo okayscript_audio audio_demo . okayscript/engine/audio/spatial_fx.okay okayscript/engine/audio/mixer_math.okay
# examples/okayscript_core (docs/try_it/oscore-*.md, oscore2-*.md, oscore3-*.md): the Core ports in engine/core beside the demos (`import
# engine.core.text_util` finds engine/core/text_util.okay there): text_demo the text helpers and the CSS colour reader,
# config_demo JSON, the tolerant float reader and the command line, timers_demo the Countdown and Cooldown timers,
# assets_demo the save-file text, the import settings and data assets.
ported_demo okayscript_core text_demo engine/core okayscript/engine/core/text_util.okay okayscript/engine/core/css_color.okay
ported_demo okayscript_core config_demo engine/core okayscript/engine/core/json.okay \
  okayscript/engine/core/tolerant_numbers.okay okayscript/engine/core/command_line.okay
ported_demo okayscript_core timers_demo engine/core okayscript/engine/core/countdown.okay
ported_demo okayscript_core assets_demo engine/core okayscript/engine/core/save_text.okay \
  okayscript/engine/core/import_settings.okay okayscript/engine/core/cxx_stream.okay okayscript/engine/core/data_asset.okay
# examples/okayscript_scene (docs/try_it/osscene-*.md): the demos import the engine's transform and component-list ports
# and the vector maths they use, which the release copies beside it (scripts/build-windows-dist.sh); laid out the same way here.
SC="$(cd "$EX/../okayscript_scene" && pwd)"
mkdir -p "$W/scene"
cp "$SC"/*.okay "$W/scene/"
cp "$EX/../../okayscript/engine/scene/transform_tree.okay" "$EX/../../okayscript/engine/scene/component_lists.okay" "$W/scene/"
mkdir -p "$W/scene/engine/math"
cp "$EX/../../okayscript/engine/math/vec3.okay" "$W/scene/engine/math/"
scene_pass=0
for demo in transform_demo objects_demo; do
  for flags in "" "--release" "--target windows-x64 --windows-stand-ins"; do
    # shellcheck disable=SC2086
    if ! "$OK" build $flags "$W/scene/$demo.okay" -o "$W/scene/$demo" > "$W/err" 2>&1; then
      echo "FAIL shipped example okayscript_scene/$demo ($flags): build: $(cat "$W/err")"; fail=$((fail + 1)); continue
    fi
    if "$W/scene/$demo" | cmp -s - "$SC/$demo.out"; then pass=$((pass + 1)); scene_pass=$((scene_pass + 1)); else
      echo "FAIL shipped example okayscript_scene/$demo ($flags): output differs from $demo.out"; fail=$((fail + 1)); fi
  done
done
echo "shipped examples (examples/okayscript_scene): $scene_pass of 6 builds print their .out"
[[ "$fail" == 0 ]]

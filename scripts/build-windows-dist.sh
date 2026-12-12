#!/usr/bin/env bash
# Cross-compile the full Windows distribution — launcher, editor, player, and the
# multiplayer relay — from Linux with MinGW-w64. No third-party DLL is bundled (SDL2 left the programs on 2026-11-27:
# the window, input and audio are our own okay::platform). Output goes to
# build-win-dist/ laid out as: OkaySpace.exe at the top (double-click
# the launcher), with the rest in a Tools/ subfolder. See the "Distribution
# layout" section below and docs/release/packaging.md.
#
# This is what CI (.github/workflows/release.yml) runs to publish Windows builds,
# and you can run it locally too.
#
# Requirements:
#   * MinGW-w64:            sudo apt-get install -y mingw-w64 cmake ninja-build
set -euo pipefail
cd "$(dirname "$0")/.."

if ! command -v x86_64-w64-mingw32-g++ >/dev/null 2>&1; then
    echo "error: MinGW-w64 not found. Install it with: sudo apt-get install -y mingw-w64" >&2
    exit 1
fi

BUILD_DIR=build-win
OUT_DIR=build-win-dist

EXTRA=()
# Reuse compiled objects between release builds when ccache is installed (the
# release workflow caches its directory): only changed files recompile.
if command -v ccache >/dev/null 2>&1; then
    EXTRA+=("-DCMAKE_C_COMPILER_LAUNCHER=ccache" "-DCMAKE_CXX_COMPILER_LAUNCHER=ccache")
fi
# Bake a default account server into the binaries when provided (e.g. from a CI
# secret), so the release build is online with no key file on disk.
# The account server comes from config/public-account.json (CMake reads it itself); OKAY_DEFAULT_ACCOUNT_URL / _KEY in the
# environment (the optional GitHub repository variables) override it. Never print a value.
. "$(dirname "$0")/public-account.sh"
_ACCT_URL="${OKAY_DEFAULT_ACCOUNT_URL:-$(okay_public_account url)}"
_ACCT_KEY="${OKAY_DEFAULT_ACCOUNT_KEY:-$(okay_public_account key)}"
# Keep the key out of the logs (GitHub Actions only; a publishable key is public by design, but keep it out of sight).
[ -n "${GITHUB_ACTIONS:-}" ] && [ -n "$_ACCT_KEY" ] && echo "::add-mask::$_ACCT_KEY"
# CI release/test builds set OKAY_REQUIRE_ACCOUNT=1: stop if neither the override nor the file gives both values, so nothing ships offline.
if [ "${OKAY_REQUIRE_ACCOUNT:-}" = "1" ] && { [ -z "$_ACCT_URL" ] || [ -z "$_ACCT_KEY" ]; }; then
    echo "::error title=No account server for this build::config/public-account.json has no url/key and OKAY_DEFAULT_ACCOUNT_URL / _KEY are not set. See docs/online/accounts.md." >&2
    exit 1
fi
[ -n "${OKAY_DEFAULT_ACCOUNT_URL:-}" ] && EXTRA+=("-DOKAY_DEFAULT_ACCOUNT_URL=$OKAY_DEFAULT_ACCOUNT_URL")
[ -n "${OKAY_DEFAULT_ACCOUNT_KEY:-}" ] && EXTRA+=("-DOKAY_DEFAULT_ACCOUNT_KEY=$OKAY_DEFAULT_ACCOUNT_KEY")
# The launcher's trusted anti-cheat keys (public ed25519 keys, hex, comma-separated;
# docs/online/anticheat.md). It applies them to the official game only; the player gets none.
[ -n "${OKAY_AC_TRUSTED_KEYS:-}" ] && EXTRA+=("-DOKAY_AC_TRUSTED_KEYS=$OKAY_AC_TRUSTED_KEYS")
# The public keys that must have signed versions.json (docs/release/updater.md "Signed releases"). Empty = unsigned feeds still accepted.
[ -n "${OKAY_UPDATE_TRUSTED_KEYS:-}" ] && EXTRA+=("-DOKAY_UPDATE_TRUSTED_KEYS=$OKAY_UPDATE_TRUSTED_KEYS")
# OkayAntiCheat rule packs: the public keys a remotely updated rule pack must be signed with (docs/online/okay_anticheat.md 12.2).
[ -n "${OKAY_AC_RULES_KEYS:-}" ] && EXTRA+=("-DOKAY_AC_RULES_KEYS=$OKAY_AC_RULES_KEYS")
# Authenticated packet encryption (libsodium). Point OKAY_SODIUM_MINGW_PREFIX at the
# extracted libsodium-win64 prebuilt (contains include/sodium.h and lib/libsodium.a).
# It's statically linked, so no extra DLL ships. REQUIRED: a release never builds without libsodium (it would fall back to
# our own, unreviewed okay::crypto; CLAUDE.md rule 18), so a missing or wrong prefix stops here, and CMake gets
# -DOKAY_REQUIRE_SODIUM=ON as the second lock. scripts/fetch-libsodium-mingw.sh makes the pinned prefix.
: "${OKAY_SODIUM_MINGW_PREFIX:?Set OKAY_SODIUM_MINGW_PREFIX to the libsodium-win64 prefix (scripts/fetch-libsodium-mingw.sh <dir> prints it); a release must not build without libsodium}"
for f in lib/libsodium.a include/sodium.h; do
    [ -s "$OKAY_SODIUM_MINGW_PREFIX/$f" ] || { echo "error: $OKAY_SODIUM_MINGW_PREFIX/$f is missing: not a libsodium-win64 prefix; refusing to build a release without libsodium" >&2; exit 1; }
done
EXTRA+=("-DOKAY_SODIUM_PREFIX=$OKAY_SODIUM_MINGW_PREFIX" "-DOKAY_REQUIRE_SODIUM=ON")
# Bake the Steam App ID into the release build (defaults to OkaySpace's app, 1172560;
# override or set to 480 for a generic/dev build).
OKAY_STEAM_APP_ID="${OKAY_STEAM_APP_ID:-1172560}"
EXTRA+=("-DOKAY_STEAM_APP_ID=$OKAY_STEAM_APP_ID")
# Real Steamworks backend (achievements/cloud/etc.): set STEAMWORKS_SDK_PATH to the
# extracted SDK. Without it the simulation backend is used (still a valid release —
# it just doesn't talk to the live Steam client).
if [ -n "${STEAMWORKS_SDK_PATH:-}" ]; then
    EXTRA+=("-DOKAY_WITH_STEAM=ON" "-DSTEAMWORKS_SDK_PATH=$STEAMWORKS_SDK_PATH")
fi

# A release never carries our own unreviewed crypto or the own-stack dogfood switch (CLAUDE.md rule 18, docs/status/own_stack_rollout.md).
scripts/check_release_own_stack.sh -- "${EXTRA[@]}"

cmake -S . -B "$BUILD_DIR" \
      -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.toolchain.cmake \
      -DCMAKE_BUILD_TYPE=Release \
      -DOKAY_BUILD_TESTS=OFF -DOKAY_BUILD_SANDBOX=OFF \
      -DOKAY_BUILD_LAUNCHER=ON -DOKAY_BUILD_PLAYER=ON -DOKAY_BUILD_EDITOR=ON \
      -DOKAY_BUILD_XBOX_UWP=ON \
      -DCMAKE_FIND_ROOT_PATH="/usr/x86_64-w64-mingw32" \
      -DOKAY_MAIN_COUNT="${OKAY_MAIN_COUNT:-0}" \
      "${EXTRA[@]}"
# Every model reader is our own (Assimp was removed on 2026-11-24, ufbx on 2026-11-23). A tree configured before that may still
# carry OKAY_USE_ASSIMP in its cache; the option no longer exists, so it does nothing, but say so rather than leave it unexplained.
if grep -q '^OKAY_USE_ASSIMP:' "$BUILD_DIR/CMakeCache.txt"; then
    echo "note: $BUILD_DIR/CMakeCache.txt still names OKAY_USE_ASSIMP from an old configure; the option was removed and is ignored" >&2
fi
echo "Model readers: our own for every format (no Assimp, no ufbx)."
# The configured tree too (a stale cache keeps old -D values). This also checks the BUILT result: the cache must say libsodium
# is in the build (OKAY_SODIUM_IN_BUILD=ON) and the compiler flags must carry OKAY_HAVE_SODIUM and not OKAY_OWN_CRYPTO. The
# programs are Windows .exe files and cannot run on this Linux host, so the program's own startup line (--binary) is not
# asked here; the Linux server build in release.yml is checked that way.
scripts/check_release_own_stack.sh --cache "$BUILD_DIR"
# Jobs: one per core, capped by memory (scripts/ci_jobs.sh; MinGW -O2 needs about 6 GB for the biggest files).
JOBS="$(bash scripts/ci_jobs.sh 6)"
cmake --build "$BUILD_DIR" -j "$JOBS"

# ---- Distribution layout ------------------------------------------------------
# Keep the thing you double-click at the top and tuck the rest away:
#
#   OkaySpace.exe        <- the launcher (start here)
#   README.txt
#   Tools/
#     OkayEngine.exe         (the editor)
#     OkaySpacePlayer.exe    (standalone game runtime)
#     OkaySpaceScriptEditor.exe, OkaySpaceVisualScript.exe, OkaySpaceBrowser.exe, OkayConsole.exe   (the programs of their own)
#     okay.exe               (the engine's command line; the editor's "Connect to Claude" starts `okay mcp` from here)
#     okayspace-relay.exe    (multiplayer NAT relay, if built)
#     okayscript.exe         (the OkayScript command line: run scripts, and `okayscript build` makes .exe programs)
#     okay/                  (OkayScript's standard library files, for reading; the compiler carries its own copy)
#     VERSION.txt
rm -rf "$OUT_DIR"
mkdir -p "$OUT_DIR/Tools"

# Top level: the launcher.
cp "$BUILD_DIR/bin/OkaySpace.exe" "$OUT_DIR/"

# Tools/: the editor, the player, and the programs of their own the launcher's Create and Browser pages start: the Script Editor
# (scripteditor/), Visual Script (visualscript/), the Browser (browser/) and OkayConsole (console/, the launcher's Console mode), and okay.exe,
# the engine's command line (tools/okay-cli; the editor's "Connect to Claude" and Claude Code start `okay mcp` from it). All seven are
# REQUIRED: a missing one stops the build here, because test builds and releases publish them with their checksums (publish-supabase*.sh) and
# the launcher's updater installs them.
for f in OkayEngine.exe OkaySpacePlayer.exe OkaySpaceScriptEditor.exe OkaySpaceVisualScript.exe OkaySpaceBrowser.exe OkayConsole.exe okay.exe; do
    [ -s "$BUILD_DIR/bin/$f" ] || { echo "error: $BUILD_DIR/bin/$f was not built; the Windows package needs it (is OkayUI on? is OKAY_BUILD_CLI on?)" >&2; exit 1; }
    cp "$BUILD_DIR/bin/$f" "$OUT_DIR/Tools/"
done
[ -f "$BUILD_DIR/bin/okayspace-relay.exe" ] && cp "$BUILD_DIR/bin/okayspace-relay.exe" "$OUT_DIR/Tools/"
# Bytes of the player per engine module (made after the player links; the editor's Build report shows them).
[ -f "$BUILD_DIR/bin/module_sizes.txt" ] && cp "$BUILD_DIR/bin/module_sizes.txt" "$OUT_DIR/Tools/"
# okay-content: builds, signs, checks and fetches downloadable game content (docs/release/content_delivery.md); a small command-line tool.
[ -f "$BUILD_DIR/bin/okay-content.exe" ] && cp "$BUILD_DIR/bin/okay-content.exe" "$OUT_DIR/Tools/"
# okayac-rules: builds, signs and checks OkayAntiCheat rule packs (docs/online/okay_anticheat.md section 12.2).
[ -f "$BUILD_DIR/bin/okayac-rules.exe" ] && cp "$BUILD_DIR/bin/okayac-rules.exe" "$OUT_DIR/Tools/"
# (okay.exe, the engine's command line, is copied by the loop above: it sits beside the editor and the player so it finds them.)
# okayscript.exe: the OkayScript command line (okayscript/cli): runs a script without the editor, compiles it to a bytecode
# file (--compile) and runs that (docs/scripting/okayscript_bytecode.md; examples\okayscript_bytecode shows how).
[ -f "$BUILD_DIR/okayscript/okayscript.exe" ] && cp "$BUILD_DIR/okayscript/okayscript.exe" "$OUT_DIR/Tools/"
# Then the same okayscript.exe with OkayScript's native compiler in it replaces it (okayscript/native/build.sh --windows:
# the same command-line code for scripts, plus `build`, `run`, `check` and `lsp`; `okayscript build hello.okay` makes
# hello.exe, examples\okayscript_native shows how). Its standard library (okayscript/okay) is built into the program; the
# files are also copied to Tools\okay\ for reading and for the VS Code extension. If it cannot be built here, the script
# runner above stays and says plainly that `build` is not in it. OKAY_DIST_NATIVE_OKAYSCRIPT=0 skips it.
if [ "${OKAY_DIST_NATIVE_OKAYSCRIPT:-1}" != "0" ]; then
    # the host okayscript the CMake build made (cmake/OkayScriptSystems.cmake) writes okay.math's object (design note 235)
    host=""
    if [ -x "$BUILD_DIR/okayscript-native/okayscript" ]; then host="$(cd "$BUILD_DIR" && pwd)/okayscript-native/okayscript"; fi
    if OKAYSCRIPT_HOST="$host" OKAYSCRIPT_OUT="$(cd "$BUILD_DIR" && pwd)/okayscript-native" JOBS="$JOBS" bash okayscript/native/build.sh --windows &&
       [ "$(head -c2 "$BUILD_DIR/okayscript-native/okayscript.exe")" = "MZ" ]; then
        cp "$BUILD_DIR/okayscript-native/okayscript.exe" "$OUT_DIR/Tools/okayscript.exe"
        mkdir -p "$OUT_DIR/Tools/okay"
        cp -r okayscript/okay/. "$OUT_DIR/Tools/okay/"
        echo "Tools/okayscript.exe: with the native compiler (okayscript build)"
    else
        echo "::warning title=OkayScript compiler not shipped::OkayScript's native compiler did not build for Windows; Tools/okayscript.exe is the script runner only" >&2
    fi
fi
# okay-texture.exe: our texture tool (mips, atlas, compress to DDS); examples\texture shows how to use it.
[ -f "$BUILD_DIR/bin/okay-texture.exe" ] && cp "$BUILD_DIR/bin/okay-texture.exe" "$OUT_DIR/Tools/"
# okay-render-bench.exe: the renderer benchmark (docs/rendering/benchmarks.md): Tools\okay-render-bench.exe --renderer d3d11 --out bench-d3d11
[ -f "$BUILD_DIR/bin/okay-render-bench.exe" ] && cp "$BUILD_DIR/bin/okay-render-bench.exe" "$OUT_DIR/Tools/"
# OkayUI's standalone Direct3D 11 demo: a raw DX11 app rendering OkayUI.
[ -f "$BUILD_DIR/bin/okayui_d3d11_demo.exe" ] && cp "$BUILD_DIR/bin/okayui_d3d11_demo.exe" "$OUT_DIR/Tools/"
# OkayInstaller.exe beside the editor: the editor's File > Game Installer... builds a game's <Game>-Setup.exe on it (installer
# stage 4, docs/engine/okayinstaller_app.md section 10). The program alone, without a payload.
[ -f "$BUILD_DIR/bin/OkayInstaller.exe" ] && cp "$BUILD_DIR/bin/OkayInstaller.exe" "$OUT_DIR/Tools/"
# okay-input-cli: OkayInput's keyboard and mouse virtual output test tool (stage 6, docs/engine/input_plan.md section 13.5).
# Off unless started with --virtual-output; Ctrl+Alt+Pause turns it off. Not started by anything.
[ -f "$BUILD_DIR/bin/okay-input-cli.exe" ] && cp "$BUILD_DIR/bin/okay-input-cli.exe" "$OUT_DIR/Tools/"
# OkayInput.exe: the controller app (OkayInput stage 7, docs/engine/input_plan.md section 13.6): your controllers, their live
# state, remapping profiles, keyboard and mouse virtual output (off at every start; Ctrl+Alt+Pause turns it off) and a tray
# icon. Nothing starts it; "Start with Windows" is off until the person ticks it.
[ -f "$BUILD_DIR/bin/OkayInput.exe" ] && cp "$BUILD_DIR/bin/OkayInput.exe" "$OUT_DIR/Tools/"
# Own platform layer check (built only with -DOKAY_BUILD_PLATFORM_SELFTEST=ON; docs/try_it/11-*.md).
[ -f "$BUILD_DIR/bin/okay-platform-selftest.exe" ] && cp "$BUILD_DIR/bin/okay-platform-selftest.exe" "$OUT_DIR/Tools/"
# VERSION.txt is the single source of truth for the self-updater: the launcher
# compares its baked version against releases/latest/download/VERSION.txt and only
# updates when the published one is strictly newer. Derive it from CMakeLists so it
# is always in sync with the binaries (never a stale dist/VERSION.txt), and write it
# at BOTH the dist root (where the launcher lives + the release workflow reads it)
# and in Tools/ (beside the editor, whose in-app updater reads its own folder).
OKAY_VER="$(grep -m1 -oE 'VERSION[[:space:]]+[0-9]+\.[0-9]+\.[0-9]+' CMakeLists.txt | grep -oE '[0-9]+\.[0-9]+\.[0-9]+')"
: "${OKAY_VER:=0.0.0}"
printf '%s\n' "$OKAY_VER" > "$OUT_DIR/VERSION.txt"
printf '%s\n' "$OKAY_VER" > "$OUT_DIR/Tools/VERSION.txt"
# The licences of the parts written by others (GCC and MinGW-w64 runtimes, libsodium, fonts):
# beside the launcher and beside the editor, whose Build exports copy it into every game (editor/BuildGame.cpp).
cp dist/THIRD_PARTY_NOTICES.txt "$OUT_DIR/"
cp dist/THIRD_PARTY_NOTICES.txt "$OUT_DIR/Tools/"
# OkayRenderer's foundation (bgfx, bx, bimg and the parts they carry; third_party/bgfx/README.okay.md): their own licence
# files too, beside the notices (the notices quote them as items 11 and 12).
mkdir -p "$OUT_DIR/Licenses"
cp third_party/bgfx/bgfx/LICENSE "$OUT_DIR/Licenses/bgfx-LICENSE.txt"
cp third_party/bgfx/bx/LICENSE "$OUT_DIR/Licenses/bx-LICENSE.txt"
cp third_party/bgfx/bimg/LICENSE "$OUT_DIR/Licenses/bimg-LICENSE.txt"
cp third_party/bgfx/bimg/3rdparty/astc-encoder/LICENSE.txt "$OUT_DIR/Licenses/astc-encoder-LICENSE.txt"
cp third_party/bgfx/bgfx/3rdparty/directx-headers/LICENSE "$OUT_DIR/Licenses/DirectX-Headers-LICENSE.txt"
# (docs/online/accounts.md is no longer copied in: docs are internal, and it names the GitHub repository settings.)

# Starter texture pack (grass/dirt/stone/grid). Drop these into a project's Assets/
# folder, or point a MeshRenderer's Texture at them directly.
if [ -d assets/textures ]; then
    mkdir -p "$OUT_DIR/Assets/Textures"
    cp assets/textures/*.png "$OUT_DIR/Assets/Textures/" 2>/dev/null || true
fi
# Starter font (DejaVu Sans, permissive license). Set a Text/Button Font to this path.
if [ -d assets/fonts ]; then
    mkdir -p "$OUT_DIR/Assets/Fonts"
    cp assets/fonts/* "$OUT_DIR/Assets/Fonts/" 2>/dev/null || true
fi

# Example scenes and sample files to try in the editor (docs/try_it.md). A curated list: only folders whose
# scenes are self-contained (every file a scene names sits beside it, and scenes find their files relative to
# the scene file, so the folder works from any install path). About 1 MB. visual_script/playground is the folder
# File > Examples > Visual Script Node Playground opens its scenes from (tests/test_examples_work.cpp checks that every
# folder a File > Examples entry needs is listed here). Left out on purpose: account-server (a Python server), netdemo
# and physicsdemo (C++ sources), editor-plugins, and the loose graphs in visual_script itself (not scenes).
# One folder per line, sorted, so two branches that add a folder do not fight over one long line.
EXAMPLE_DIRS="
active_ragdoll
behavior_trees
boat
camera
csharp
cutscene
fp_hand
input
lighting
lua
modeling
modeling_tools
node_playground
obj_texture_paths
okayscript_ai
okayscript_async
okayscript_audio
okayscript_core
okayscript_bytecode
okayscript_native
okayscript_old_project
okayscript_stream
okayscript_net
okayscript_scene
old_project
own_readers
own_wav
perf
physics
physics_engine
physics_toys
physics_materials
physics2d
player
scripting/csharp
scripting/javascript
scripting/lua
scripting/mixed
scripting/okayscript
scripting/visual
security_paths
shaders
spatial_audio
texture
touch_controls
driving
ui_library
ui_quality
ui_text
vehicle
visual_script/playground
voxel
water
weapons
wind
"
for d in $EXAMPLE_DIRS; do
    [ -d "examples/$d" ] || { echo "error: examples/$d is missing (edit EXAMPLE_DIRS in $0)" >&2; exit 1; }
    mkdir -p "$OUT_DIR/examples/$d"
    for f in examples/$d/*; do
        case "$f" in *.py|*.cpp|*.hpp|*.txt|*.pyc|*/__pycache__) continue ;; esac
        [ -f "$f" ] && cp "$f" "$OUT_DIR/examples/$d/"
    done
done
# examples/okayscript_ai/path_demo.okay imports the engine's OkayScript ports of grid paths, perception and navmesh
# paths (`import grid_path`), found beside the program (docs/try_it/osai-*.md). Not their *_c.okay C interfaces: those
# are for objects linked into C++ only.
cp okayscript/engine/ai/grid_path.okay okayscript/engine/ai/perception.okay okayscript/engine/ai/navmesh.okay \
   "$OUT_DIR/examples/okayscript_ai/"
# examples/okayscript_audio/audio_demo.okay imports the audio ports (spatial effects, mixer arithmetic) the same way
# (docs/try_it/osaudio-*.md; the WAV decoder is okay.audio, in the standard library); again not their *_c.okay C interfaces.
cp okayscript/engine/audio/spatial_fx.okay okayscript/engine/audio/mixer_math.okay "$OUT_DIR/examples/okayscript_audio/"
# examples/okayscript_stream/stream_demo.okay imports the engine's OkayScript ports of the streaming grid, LOD choice and
# mip budget the same way (docs/try_it.md, "osstream"); not their *_c.okay C interfaces.
cp okayscript/engine/stream/streaming_grid.okay okayscript/engine/stream/lod.okay okayscript/engine/stream/mip_budget.okay \
   "$OUT_DIR/examples/okayscript_stream/"
# examples/okayscript_core imports the engine's OkayScript Core ports: text_demo.okay the text helpers and the CSS colour
# reader (`import engine.core.text_util`), config_demo.okay JSON, the tolerant float reader and the command line,
# timers_demo.okay the Countdown and Cooldown timers, assets_demo.okay the save-file text, the import settings and data assets
# (`import engine.core.save_text`), found in engine/core beside the programs (docs/try_it/oscore-*.md, oscore2-*.md, oscore3-*.md). Not their
# *_c.okay C interfaces: those are for objects linked into C++ only.
mkdir -p "$OUT_DIR/examples/okayscript_core/engine/core"
cp okayscript/engine/core/text_util.okay okayscript/engine/core/css_color.okay okayscript/engine/core/save_text.okay \
   okayscript/engine/core/import_settings.okay okayscript/engine/core/cxx_stream.okay okayscript/engine/core/data_asset.okay \
   okayscript/engine/core/json.okay okayscript/engine/core/tolerant_numbers.okay okayscript/engine/core/command_line.okay \
   okayscript/engine/core/countdown.okay "$OUT_DIR/examples/okayscript_core/engine/core/"
# examples/okayscript_scene/transform_demo.okay imports the engine's OkayScript transform port (`import transform_tree`),
# objects_demo.okay its object ids and component lists (`import component_lists`),
# and the vector maths it uses (`import engine.math.vec3`, found as engine/math/vec3.okay beside the importing file),
# docs/try_it/osscene-*.md.
cp okayscript/engine/scene/transform_tree.okay okayscript/engine/scene/component_lists.okay "$OUT_DIR/examples/okayscript_scene/"
mkdir -p "$OUT_DIR/examples/okayscript_scene/engine/math"
cp okayscript/engine/math/vec3.okay "$OUT_DIR/examples/okayscript_scene/engine/math/"
# The texture the obj_texture_paths cubes name (the same starter file that ships in Assets/Textures).
cp assets/textures/grid.png "$OUT_DIR/examples/obj_texture_paths/"

# EXPERIMENTAL Xbox (UWP) one-click build: the editor's "Xbox (exp.)" button needs these sources next to it (xbox-src): the UWP app,
# the helper tools, the PowerShell steps and the headers they include. docs/platform/xbox_uwp.md. Never built or run on Windows (unverified).
XBOX_SRC="$OUT_DIR/xbox-src"
mkdir -p "$XBOX_SRC/platform" "$XBOX_SRC/scripts" "$XBOX_SRC/engine"
cp -r platform/xbox_uwp "$XBOX_SRC/platform/"
rm -rf "$XBOX_SRC/platform/xbox_uwp/tests"
cp scripts/xbox-check-sdk.ps1 scripts/xbox-compile-shaders.ps1 scripts/xbox-sign.ps1 scripts/xbox-install-local.ps1 "$XBOX_SRC/scripts/"
cp -r engine/include "$XBOX_SRC/engine/"
mkdir -p "$XBOX_SRC/engine/src/Graphics" "$XBOX_SRC/engine/src/Core"   # okay-xbox-export (-MinimalTest) compiles the engine's image code for the placeholder PNGs
# Engine mode (-EngineMode) compiles the whole engine for UWP: it needs the engine sources, its CMake list (read at configure time) and shared/.
cp -r engine/src "$XBOX_SRC/engine/" && cp engine/CMakeLists.txt "$XBOX_SRC/engine/" && cp -r shared "$XBOX_SRC/"
# The UWP engine reads the root CMakeLists.txt at configure time for the ON defaults of the own model readers (engine/uwp_own_readers.cmake). There is no
# engine/third_party any more (ufbx was deleted; our own FBX reader is the only one).
cp CMakeLists.txt "$XBOX_SRC/"
cp engine/src/Graphics/Image.cpp "$XBOX_SRC/engine/src/Graphics/"
cp engine/src/Core/ImageDecode.cpp engine/src/Core/ImageDecodeJpeg.cpp engine/src/Core/ImageDecodeWebp.cpp engine/src/Core/ImageDecodeWebpTables.hpp engine/src/Core/ImageDecodeSvg.cpp engine/src/Core/ImageWrite.cpp engine/src/Core/ImageDecodeInternal.hpp "$XBOX_SRC/engine/src/Core/"
[ -f "$XBOX_SRC/CMakeLists.txt" ] && [ -f "$XBOX_SRC/platform/xbox_uwp/engine/uwp_own_readers.cmake" ] || { echo "error: xbox-src is missing the root CMakeLists.txt or uwp_own_readers.cmake (the UWP engine reads them)" >&2; exit 1; }
[ ! -e "$XBOX_SRC/engine/third_party" ] || { echo "error: xbox-src must not carry engine/third_party (no third-party code in the Xbox build)" >&2; exit 1; }
[ -f "$XBOX_SRC/platform/xbox_uwp/app/CMakeLists.txt" ] || { echo "error: xbox-src did not get the UWP app" >&2; exit 1; }
[ -s "$OUT_DIR/examples/vehicle/vehicle_test.okayscene" ] || { echo "error: examples/vehicle/vehicle_test.okayscene did not make it into the distribution" >&2; exit 1; }
[ -s "$OUT_DIR/examples/boat/boat_lake.okayscene" ] || { echo "error: examples/boat/boat_lake.okayscene did not make it into the distribution" >&2; exit 1; }
[ -s "$OUT_DIR/examples/water/lake.okayscene" ] || { echo "error: examples/water/lake.okayscene did not make it into the distribution" >&2; exit 1; }
[ -s "$OUT_DIR/examples/shaders/shader_demo.okayscene" ] || { echo "error: examples/shaders/shader_demo.okayscene did not make it into the distribution" >&2; exit 1; }
[ -s "$OUT_DIR/examples/active_ragdoll/active_ragdoll.okayscene" ] || { echo "error: examples/active_ragdoll/active_ragdoll.okayscene did not make it into the distribution" >&2; exit 1; }
[ -s "$OUT_DIR/examples/ui_text/ui_text.okayscene" ] || { echo "error: examples/ui_text/ui_text.okayscene did not make it into the distribution" >&2; exit 1; }
[ -s "$OUT_DIR/examples/physics_engine/physics_engine.okayscene" ] || { echo "error: examples/physics_engine/physics_engine.okayscene did not make it into the distribution" >&2; exit 1; }

# When built against the real Steamworks SDK, ship its redistributable DLL next to
# every exe that initializes Steam (the launcher at top, the tools in Tools/).
if [ -n "${STEAMWORKS_SDK_PATH:-}" ] && [ -f "$STEAMWORKS_SDK_PATH/redistributable_bin/win64/steam_api64.dll" ]; then
    cp "$STEAMWORKS_SDK_PATH/redistributable_bin/win64/steam_api64.dll" "$OUT_DIR/"
    cp "$STEAMWORKS_SDK_PATH/redistributable_bin/win64/steam_api64.dll" "$OUT_DIR/Tools/"
    echo "Bundled steam_api64.dll (Steamworks backend)."
fi

cat > "$OUT_DIR/README.txt" <<'EOF'
OkaySpace
=========

Double-click  OkaySpace.exe  to start (the launcher: sign in, create/play games).
THIRD_PARTY_NOTICES.txt lists the parts written by others and their licences.

Everything else lives in  Tools/:
  OkayEngine.exe        the editor (make games)
  OkaySpacePlayer.exe   the standalone runtime that plays an exported game
  OkaySpaceScriptEditor.exe  the Script Editor on its own: OkaySpaceScriptEditor.exe <project folder>
  OkaySpaceVisualScript.exe  the Visual Script editor on its own: OkaySpaceVisualScript.exe <project folder | graph.okayvs>
  OkayConsole.exe       the fullscreen home screen for a controller (the launcher's Console mode)
  OkayInput.exe         your controllers: maker, model, battery, live buttons; remapping profiles; keys and mouse
                        from a controller for other programs (off until you turn it on; Ctrl+Alt+Pause turns it off)
  okay.exe              the command line: okay new, okay open, okay play, okay vc save ...
  okayspace-relay.exe   optional multiplayer relay for NAT traversal
                        (run on a reachable host; see docs/online/relay.md)

examples/ example scenes to try: in the editor use File > Open and pick
                        examples\vehicle\vehicle_test.okayscene, then press Play
                        (get in the car with E), or
                        examples\boat\boat_lake.okayscene (a lake with waves: drive the
                        boat with W S A D, Space brakes), or
                        examples\water\lake.okayscene (also ocean, river and shore:
                        water that is never flat; select the Water and pick a
                        Preset or a Sea State), or
                        examples\ui_text\ui_text.okayscene (a nameplate over each of
                        two characters and a sign with rich text; keys 1 2 3 H), or
                        examples\ui_quality\ui_quality.okayscene (the same UI card at 1x, 1.5x
                        and 2x; UI Theme > Text in this scene > UI quality switches the old look back on).
                        examples\wind\wind.okayscene (trees, grass, a flag and leaves in the
                        wind, a box the gusts push, and a wind sound).
                        examples\active_ragdoll\active_ragdoll.okayscene (a character that
                        keeps its balance: J L push, O off the ledge, F shoot, E blast,
                        T trip, G get up; it gets up by itself).
                        examples\shaders\shader_demo.okayscene (custom .okayshader
                        surfaces: lava, dissolve, rim glow; edit a .okayshader
                        file and the object updates).
                        examples\physics_engine\physics_engine.okayscene (our own physics
                        engine: a tower, a pyramid, cone-twist limb chains, a powered
                        arm and fast shots at a thin wall; physics_engine_5k has 5,000).
                        examples\csharp\csharp_scripts.okayscene (C# scripts on the
                        engine's own C# interpreter: a spinner, a pulsing cube with a
                        coroutine, a ball you move with W A S D and jump with Space).
                        More in docs/try_it.md.
EOF

echo
echo "Built Windows distribution in $OUT_DIR/:"
find "$OUT_DIR" -type f | sort

# ---- No privileged secret ships (docs/online/okay_gateway.md): only the public URL and the publishable key may be in the
# programs; a service-role key, management token, gateway key or private key anywhere in the folder stops the build.
python3 -I scripts/check_shipped_secrets.py "$OUT_DIR" || { echo "ERROR: a privileged secret is in $OUT_DIR (see above); not shipping it." >&2; exit 1; }

# ---- Debug info: ship it separately -------------------------------------------
# The editor is built with -g so crash offsets resolve to source lines, but the
# DWARF is ~60 MB of an ~84 MB exe. Move it to Tools/../symbols/OkayEngine.debug
# (published as its own release asset, never downloaded by the launcher) and keep
# a debuglink in the exe; addr2line -e OkayEngine.debug resolves crash offsets.
SYMBOLS_DIR="${SYMBOLS_DIR:-build-win-symbols}"
mkdir -p "$SYMBOLS_DIR"
OBJCOPY="${OBJCOPY:-x86_64-w64-mingw32-objcopy}"
if command -v "$OBJCOPY" >/dev/null 2>&1 && [ -f "$OUT_DIR/Tools/OkayEngine.exe" ]; then
    "$OBJCOPY" --only-keep-debug "$OUT_DIR/Tools/OkayEngine.exe" "$SYMBOLS_DIR/OkayEngine.debug"
    ( cd "$SYMBOLS_DIR" && "$OBJCOPY" --strip-debug --add-gnu-debuglink=OkayEngine.debug "../$OUT_DIR/Tools/OkayEngine.exe" )
    echo "Split editor debug info -> $SYMBOLS_DIR/OkayEngine.debug"
    ls -la "$OUT_DIR/Tools/OkayEngine.exe" "$SYMBOLS_DIR/OkayEngine.debug"
fi

# ---- OkayInstaller (our own installer, docs/engine/okayinstaller_app.md): NEXT TO the NSIS Setup, not instead of it --------
# (After the editor's debug split, so its payload has the same bytes as the zip. release.yml signs the programs later; the
# offline installer's copies are the unsigned ones until signing moves before this step: unverified, see the doc.)
# The NSIS Setup (scripts/okayspace-installer.nsi, built by release.yml) stays the published Setup until the owner approves the
# switch (docs/engine/okayinstaller_plan.md section 7, docs/status/own_code_roadmap.md). This only makes the two OkayInstaller
# files in their own folder, so the zip, its install-manifest.json and the NSIS Setup are exactly as before:
#   build-win-installer/OkayInstaller.exe                    the program alone (maintenance, --payload, --source-url)
#   build-win-installer/OkaySpace-Offline-Installer.exe      the program with the release appended (an OKPK payload, deflated)
#   build-win-installer/install-manifest.json                the schema 2 manifest inside it (components: examples, assets, xbox)
# OKAY_OKAYINSTALLER=0 skips it. Unsigned (signing needs the owner's certificate); never run on a real Windows PC yet.
INSTALLER_DIR="${INSTALLER_DIR:-build-win-installer}"
if [ "${OKAY_OKAYINSTALLER:-1}" != "0" ]; then
    if [ -s "$BUILD_DIR/bin/OkayInstaller.exe" ]; then
        rm -rf "$INSTALLER_DIR"
        mkdir -p "$INSTALLER_DIR"
        cp "$BUILD_DIR/bin/OkayInstaller.exe" "$INSTALLER_DIR/"
        python3 -I scripts/okayinstaller_pack.py manifest --dist "$OUT_DIR" --version "$OKAY_VER" --out "$INSTALLER_DIR/install-manifest.json"
        python3 -I scripts/okayinstaller_pack.py offline --dist "$OUT_DIR" --manifest "$INSTALLER_DIR/install-manifest.json" \
            --installer "$INSTALLER_DIR/OkayInstaller.exe" --out "$INSTALLER_DIR/OkaySpace-Offline-Installer.exe" --deflate
        python3 -I scripts/okayinstaller_pack.py list "$INSTALLER_DIR/OkaySpace-Offline-Installer.exe" > /dev/null
        echo "Built OkayInstaller next to the NSIS Setup (not the default Setup yet):"
        ls -la "$INSTALLER_DIR"
    else
        echo "note: $BUILD_DIR/bin/OkayInstaller.exe was not built (is OkayUI on?); no OkayInstaller files made" >&2
    fi
fi


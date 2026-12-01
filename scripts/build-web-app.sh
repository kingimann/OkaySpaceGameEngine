#!/usr/bin/env bash
# Build the OkaySpace app's browser test version: the Engine C interface (okay_c), OkayUI and the engine for WebAssembly with
# Emscripten (OKAY_BUILD_WEB_APP), then the Rust app (rust/, the okay-launcher program) for wasm32-unknown-emscripten, and a
# folder ready to host: index.html (web/app/index.html with the file names filled in) and the app's .js and .wasm under
# content-hashed names (okay-app.<hash>.js / .wasm), so a browser never runs an old copy after an update.
#
# One-time setup: the Emscripten SDK on PATH (source emsdk_env.sh; CI uses the same version as the web player, 3.1.51) and
# Rust's wasm32-unknown-emscripten target (rustup target add wasm32-unknown-emscripten).
#
# Usage: scripts/build-web-app.sh [--out DIR]
#   --out DIR   where the hostable files go (default <build>/site)
# Environment: OKAY_WEB_APP_BUILD_DIR (default build-web-app), OKAY_WEB_JOBS (default: the number of processors).
# Serve the output over HTTP (browsers block file://): python3 -m http.server -d build-web-app/site
set -euo pipefail
cd "$(dirname "$0")/.."

BUILD="${OKAY_WEB_APP_BUILD_DIR:-build-web-app}"
OUT=""
while [ $# -gt 0 ]; do
    case "$1" in
        --out) OUT="$2"; shift 2 ;;
        -h|--help) sed -n '2,15p' "$0"; exit 0 ;;
        *) echo "error: unknown argument '$1' (see --help)" >&2; exit 2 ;;
    esac
done
command -v emcmake >/dev/null 2>&1 || { echo "error: Emscripten not found. Install emsdk and 'source emsdk_env.sh'." >&2; exit 1; }
command -v cargo >/dev/null 2>&1 || { echo "error: cargo not found (Rust)." >&2; exit 1; }
mkdir -p "$BUILD"
BUILD="$(cd "$BUILD" && pwd)"
OUT="${OUT:-$BUILD/site}"

LAUNCHER=()
if [ "${OKAY_WEB_CCACHE:-0}" = "1" ] && command -v ccache >/dev/null 2>&1; then
    LAUNCHER=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
fi
emcmake cmake -S . -B "$BUILD" -DCMAKE_BUILD_TYPE=Release ${LAUNCHER[@]+"${LAUNCHER[@]}"} \
    -DOKAY_BUILD_WEB_APP=ON -DOKAY_BUILD_PLAYER=OFF -DOKAY_BUILD_TESTS=OFF -DOKAY_BUILD_SANDBOX=OFF \
    -DOKAY_BUILD_LAUNCHER=OFF -DOKAY_BUILD_EDITOR=OFF -DOKAY_USE_SODIUM=OFF
cmake --build "$BUILD" --target okay_c -j "${OKAY_WEB_JOBS:-$(nproc 2>/dev/null || echo 2)}"

# The Rust app, linked by emcc with okay_c and everything it brings in (rust/build.rs reads <build>/okay_c_link.txt).
(cd rust && OKAY_BUILD_DIR="$BUILD" CARGO_TARGET_DIR="$BUILD/cargo" \
    cargo build --release --target wasm32-unknown-emscripten --bin okay-launcher)
BIN="$BUILD/cargo/wasm32-unknown-emscripten/release"
[ -f "$BIN/okay-launcher.js" ] && [ -f "$BIN/okay_launcher.wasm" ] || { echo "error: the build made no okay-launcher.js / okay_launcher.wasm in $BIN" >&2; exit 1; }

# Content-hashed names, and the page that names them.
hash12() { sha256sum "$1" | cut -c1-12; }
WASM="okay-app.$(hash12 "$BIN/okay_launcher.wasm").wasm"
JS="okay-app.$(hash12 "$BIN/okay-launcher.js").js"
rm -rf "$OUT"
mkdir -p "$OUT"
cp "$BIN/okay_launcher.wasm" "$OUT/$WASM"
cp "$BIN/okay-launcher.js" "$OUT/$JS"
sed -e "s/%APP_WASM%/$WASM/g" -e "s/%APP_JS%/$JS/g" web/app/index.html > "$OUT/index.html"
grep -q '%APP_' "$OUT/index.html" && { echo "error: index.html still has a placeholder" >&2; exit 1; }
echo
echo "The app's browser test version is in $OUT:"
ls -l "$OUT" | sed 1d

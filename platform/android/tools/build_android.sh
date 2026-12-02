#!/usr/bin/env bash
# Build the Android game library (libokayplayer.so) per ABI with the NDK's CMake toolchain file, the host APK tool
# (okay-apk), and package a game folder into a debug-signed APK. Used by CI (.github/workflows/ci.yml, android-build) and
# by hand. The SDK and NDK come from get_android_sdk.sh (never from the repository).
#
#   build_android.sh --sdk DIR [--abi arm64-v8a] [--abi x86_64] [--game DIR] [--out FILE.apk] [--build DIR] [--jobs N]
#   build_android.sh --app --sdk DIR [--abi ...] [--out FILE.apk] [--build DIR] [--jobs N]
#
# --game is a folder with game.okayscene / game.okayconfig (default: tests/web/webtest_game, the web job's test game).
# --app builds the OkaySpace app instead (the Rust app in rust/: Home, Games, Projects, Editor, Profile; package com.okayspace.app):
# cargo builds the crate as a static library per ABI (rustup target add aarch64-linux-android x86_64-linux-android), CMake links
# it into libokayapp.so (okay-android-app), and okay-apk packs it with no game.
# Environment (optional): OKAY_APP_VERSION (versionName, default 1.0.0) and OKAY_APP_BUILD (versionCode and the app's build number,
# which its update check compares; CI sets the run number), OKAY_UPDATE_TRUSTED_KEYS (the public update key the app's versions list and
# content must be signed with).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
SDK="${ANDROID_SDK_ROOT:-}"
ABIS=()
GAME="$ROOT/tests/web/webtest_game"
BUILD="$ROOT/build-android"
OUT=""
JOBS=2
APP=0
while [ $# -gt 0 ]; do
  case "$1" in
    --sdk) SDK="$2"; shift 2 ;;
    --abi) ABIS+=("$2"); shift 2 ;;
    --game) GAME="$2"; shift 2 ;;
    --out) OUT="$2"; shift 2 ;;
    --build) BUILD="$2"; shift 2 ;;
    --jobs) JOBS="$2"; shift 2 ;;
    --app) APP=1; shift ;;
    *) echo "build_android: unknown option $1" >&2; exit 2 ;;
  esac
done
[ ${#ABIS[@]} -eq 0 ] && ABIS=(arm64-v8a)
[ -n "$SDK" ] || { echo "build_android: --sdk DIR (or ANDROID_SDK_ROOT) is needed; get_android_sdk.sh makes one" >&2; exit 2; }
NDK="$SDK/ndk/27.3.13750724"
[ -f "$NDK/build/cmake/android.toolchain.cmake" ] || { echo "build_android: no NDK at $NDK" >&2; exit 2; }
if [ "$APP" = 1 ]; then [ -n "$OUT" ] || OUT="$BUILD/okayspace-app-debug.apk"; else [ -n "$OUT" ] || OUT="$BUILD/okayspace-test-debug.apk"; fi
GEN=(); command -v ninja >/dev/null && GEN=(-G Ninja)
LAUNCH=(); command -v ccache >/dev/null && LAUNCH=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)

LIBS=()
for abi in "${ABIS[@]}"; do
  b="$BUILD/$abi"
  target=okay-android-player; so="$b/platform/android/libokayplayer.so"; extra=()
  if [ "$APP" = 1 ]; then
    command -v cargo >/dev/null || { echo "build_android: --app needs Rust (rustup, with the Android targets)" >&2; exit 2; }
    case "$abi" in arm64-v8a) rtarget=aarch64-linux-android ;; x86_64) rtarget=x86_64-linux-android ;; *) echo "build_android: no Rust target for $abi" >&2; exit 2 ;; esac
    # The crate as a static library (rust/build.rs links nothing for Android; the NDK's clang links the .so below).
    CARGO_TARGET_DIR="$b/rust" cargo rustc --manifest-path "$ROOT/rust/Cargo.toml" --release --lib --target "$rtarget" --crate-type staticlib
    target=okay-android-app; so="$b/platform/android/libokayapp.so"; extra=(-DOKAY_ANDROID_RUST_LIB="$b/rust/$rtarget/release/libokay.a")
  fi
  cmake -S "$ROOT" -B "$b" "${GEN[@]}" "${LAUNCH[@]}" -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI="$abi" -DANDROID_PLATFORM=android-26 -DCMAKE_BUILD_TYPE=Release -DOKAY_USE_SODIUM=OFF ${extra[@]+"${extra[@]}"} \
        ${OKAY_UPDATE_TRUSTED_KEYS:+-DOKAY_UPDATE_TRUSTED_KEYS="$OKAY_UPDATE_TRUSTED_KEYS"}
  cmake --build "$b" --target "$target" -j "$JOBS"
  ls -l "$so"
  LIBS+=(--abi "$abi" --lib "$abi=$so")
done

host="$BUILD/host"
cmake -S "$ROOT" -B "$host" "${GEN[@]}" "${LAUNCH[@]}" -DCMAKE_BUILD_TYPE=Release -DOKAY_BUILD_ANDROID=ON -DOKAY_BUILD_TESTS=OFF \
      -DOKAY_BUILD_LAUNCHER=OFF -DOKAY_BUILD_SANDBOX=OFF -DOKAY_USE_SODIUM=OFF
cmake --build "$host" --target okay-apk -j "$JOBS"

# The export layout the editor writes: <dir>/assets/ with the game.
exp="$BUILD/export"
rm -rf "$exp"; mkdir -p "$exp/assets"
if [ "$APP" = 1 ]; then
  # REQUEST_INSTALL_PACKAGES: the app hands its own checked new version to Android's installer (Settings > Updates; the person
  # confirms there). Only the app asks for it, never a game.
  ID=(--no-game --package com.okayspace.app --label "OkaySpace" --orientation portrait --permission REQUEST_INSTALL_PACKAGES)
else
  cp -R "$GAME"/. "$exp/assets/"
  ID=(--package com.okayspace.testgame --label "OkaySpace Test")
fi
"$host/bin/okay-apk" build --sdk "$SDK" --export "$exp" --work "$BUILD/apk-work" --out "$OUT" "${ID[@]}" \
    --version "${OKAY_APP_VERSION:-1.0.0}" ${OKAY_APP_BUILD:+--version-code "$OKAY_APP_BUILD"} --permission VIBRATE --permission INTERNET --permission POST_NOTIFICATIONS "${LIBS[@]}" --debuggable
echo "build_android: $OUT"

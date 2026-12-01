#!/usr/bin/env bash
# Build the Android game library (libokayplayer.so) per ABI with the NDK's CMake toolchain file, the host APK tool
# (okay-apk), and package a game folder into a debug-signed APK. Used by CI (.github/workflows/ci.yml, android-build) and
# by hand. The SDK and NDK come from get_android_sdk.sh (never from the repository).
#
#   build_android.sh --sdk DIR [--abi arm64-v8a] [--abi x86_64] [--game DIR] [--out FILE.apk] [--build DIR] [--jobs N]
#
# --game is a folder with game.okayscene / game.okayconfig (default: tests/web/webtest_game, the web job's test game).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
SDK="${ANDROID_SDK_ROOT:-}"
ABIS=()
GAME="$ROOT/tests/web/webtest_game"
BUILD="$ROOT/build-android"
OUT=""
JOBS=2
while [ $# -gt 0 ]; do
  case "$1" in
    --sdk) SDK="$2"; shift 2 ;;
    --abi) ABIS+=("$2"); shift 2 ;;
    --game) GAME="$2"; shift 2 ;;
    --out) OUT="$2"; shift 2 ;;
    --build) BUILD="$2"; shift 2 ;;
    --jobs) JOBS="$2"; shift 2 ;;
    *) echo "build_android: unknown option $1" >&2; exit 2 ;;
  esac
done
[ ${#ABIS[@]} -eq 0 ] && ABIS=(arm64-v8a)
[ -n "$SDK" ] || { echo "build_android: --sdk DIR (or ANDROID_SDK_ROOT) is needed; get_android_sdk.sh makes one" >&2; exit 2; }
NDK="$SDK/ndk/27.3.13750724"
[ -f "$NDK/build/cmake/android.toolchain.cmake" ] || { echo "build_android: no NDK at $NDK" >&2; exit 2; }
[ -n "$OUT" ] || OUT="$BUILD/okayspace-test-debug.apk"
GEN=(); command -v ninja >/dev/null && GEN=(-G Ninja)
LAUNCH=(); command -v ccache >/dev/null && LAUNCH=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)

LIBS=()
for abi in "${ABIS[@]}"; do
  b="$BUILD/$abi"
  cmake -S "$ROOT" -B "$b" "${GEN[@]}" "${LAUNCH[@]}" -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI="$abi" -DANDROID_PLATFORM=android-26 -DCMAKE_BUILD_TYPE=Release -DOKAY_USE_SODIUM=OFF
  cmake --build "$b" --target okay-android-player -j "$JOBS"
  so="$b/platform/android/libokayplayer.so"
  ls -l "$so"
  LIBS+=(--abi "$abi" --lib "$abi=$so")
done

host="$BUILD/host"
cmake -S "$ROOT" -B "$host" "${GEN[@]}" "${LAUNCH[@]}" -DCMAKE_BUILD_TYPE=Release -DOKAY_BUILD_ANDROID=ON -DOKAY_BUILD_TESTS=OFF \
      -DOKAY_BUILD_LAUNCHER=OFF -DOKAY_BUILD_SANDBOX=OFF -DOKAY_USE_SODIUM=OFF
cmake --build "$host" --target okay-apk -j "$JOBS"

# The export layout the editor writes: <dir>/assets/ with the game.
exp="$BUILD/export"
rm -rf "$exp"; mkdir -p "$exp/assets"; cp -R "$GAME"/. "$exp/assets/"
"$host/bin/okay-apk" build --sdk "$SDK" --export "$exp" --work "$BUILD/apk-work" --out "$OUT" --package com.okayspace.testgame \
    --label "OkaySpace Test" --version 1.0.0 --permission VIBRATE --permission INTERNET --permission POST_NOTIFICATIONS "${LIBS[@]}" --debuggable
echo "build_android: $OUT"

#!/usr/bin/env bash
# The iOS app, in two steps (docs/platform/ios.md; .github/workflows/ios-build.yml runs both):
#
#   build_ios.sh player --sdk iphonesimulator|iphoneos [--build DIR] [--jobs N] [--min-os 17.0]
#       On a Mac with Xcode (a GitHub macOS runner): the player as an iOS executable for arm64, with CMake's own iOS support
#       (CMAKE_SYSTEM_NAME iOS, CMAKE_OSX_SYSROOT, CMAKE_OSX_ARCHITECTURES). Writes <build>/bin/OkaySpacePlayer.
#
#   build_ios.sh pack --exe FILE --out FILE.ipa [--simulator] [--game DIR] [--build DIR] [--jobs N] [okay-ipa options...]
#       On any host where the engine builds (Linux, Windows, a Mac): builds okay-ipa and packs the game (default the web job's
#       test game, tests/web/webtest_game) into an unsigned .ipa, bundle id com.okayspace.testgame.
#
# Nothing from Xcode or the iOS SDK is copied into the repository; the SDK is the one Xcode installed.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
MODE="${1:-}"; [ $# -gt 0 ] && shift
SDK=""; BUILD=""; JOBS=2; MINOS=17.0; EXE=""; OUT=""; SIM=0; GAME="$ROOT/tests/web/webtest_game"; EXTRA=()
while [ $# -gt 0 ]; do
  case "$1" in
    --sdk) SDK="$2"; shift 2 ;;
    --build) BUILD="$2"; shift 2 ;;
    --jobs) JOBS="$2"; shift 2 ;;
    --min-os) MINOS="$2"; EXTRA+=(--min-os "$2"); shift 2 ;;
    --exe) EXE="$2"; shift 2 ;;
    --out) OUT="$2"; shift 2 ;;
    --simulator) SIM=1; shift ;;
    --game) GAME="$2"; shift 2 ;;
    *) EXTRA+=("$1"); shift ;;
  esac
done
GEN=(); command -v ninja >/dev/null && GEN=(-G Ninja)

case "$MODE" in
  player)
    [ "$SDK" = iphonesimulator ] || [ "$SDK" = iphoneos ] || { echo "build_ios: --sdk iphonesimulator or iphoneos" >&2; exit 2; }
    command -v xcrun >/dev/null || { echo "build_ios: player needs Xcode (a Mac)" >&2; exit 2; }
    [ -n "$BUILD" ] || BUILD="$ROOT/build-ios-$SDK"
    echo "build_ios: $(xcodebuild -version | tr '\n' ' ') SDK $(xcrun --sdk "$SDK" --show-sdk-version)"
    cmake -S "$ROOT" -B "$BUILD" "${GEN[@]}" -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT="$SDK" -DCMAKE_OSX_ARCHITECTURES=arm64 \
          -DCMAKE_OSX_DEPLOYMENT_TARGET="$MINOS" -DCMAKE_BUILD_TYPE=Release -DOKAY_USE_SODIUM=OFF
    cmake --build "$BUILD" --target okay-ios-player -j "$JOBS" ${GEN:+-- -k 0}   # -k 0: report every compile error in one run
    exe="$BUILD/bin/OkaySpacePlayer"
    ls -l "$exe"
    file "$exe" || true
    otool -l "$exe" | grep -A4 LC_BUILD_VERSION || true   # the platform (2 = iOS, 7 = iOS Simulator) and the minimum OS
    echo "build_ios: $exe"
    ;;
  pack)
    [ -n "$EXE" ] && [ -n "$OUT" ] || { echo "build_ios: pack needs --exe FILE and --out FILE.ipa" >&2; exit 2; }
    [ -n "$BUILD" ] || BUILD="$ROOT/build-ios-host"
    cmake -S "$ROOT" -B "$BUILD" "${GEN[@]}" -DCMAKE_BUILD_TYPE=Release -DOKAY_BUILD_IOS=ON -DOKAY_BUILD_TESTS=OFF \
          -DOKAY_BUILD_LAUNCHER=OFF -DOKAY_BUILD_SANDBOX=OFF -DOKAY_BUILD_INSTALLER=OFF -DOKAY_USE_SODIUM=OFF
    cmake --build "$BUILD" --target okay-ipa -j "$JOBS"
    args=(ipa --exe "$EXE" --game "$GAME" --out "$OUT" --name "OkaySpace Test" --version 1.0.0 --build 1 --orientation landscape)
    [ "$SIM" = 1 ] && args+=(--simulator)
    "$BUILD/bin/okay-ipa" "${args[@]}" ${EXTRA[@]+"${EXTRA[@]}"}
    ;;
  *)
    echo "usage: build_ios.sh player --sdk iphonesimulator|iphoneos [--build DIR] [--jobs N]" >&2
    echo "       build_ios.sh pack --exe FILE --out FILE.ipa [--simulator] [--game DIR] [--build DIR]" >&2
    exit 2 ;;
esac

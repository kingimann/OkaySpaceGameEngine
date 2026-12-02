#!/usr/bin/env bash
# The iOS app, in two steps (docs/platform/ios.md; .github/workflows/ios-build.yml runs both):
#
#   build_ios.sh player --sdk iphonesimulator|iphoneos [--build DIR] [--jobs N] [--min-os 17.0]
#       On a Mac with Xcode (a GitHub macOS runner): the player as an iOS executable for arm64, with CMake's own iOS support
#       (CMAKE_SYSTEM_NAME iOS, CMAKE_OSX_SYSROOT, CMAKE_OSX_ARCHITECTURES). Writes <build>/bin/OkaySpacePlayer.
#
#   build_ios.sh app --sdk iphonesimulator|iphoneos [--build DIR] [--jobs N] [--min-os 17.0]
#       On a Mac with Xcode and Rust (rustup target add aarch64-apple-ios aarch64-apple-ios-sim): the OkaySpace app (the Rust app
#       in rust/: Home, Games, Projects, Editor, Profile). Cargo builds the crate as a static library for the SDK's target
#       (aarch64-apple-ios or aarch64-apple-ios-sim), then CMake links it into okay-ios-app. Writes <build>/bin/OkaySpace.
#
#   build_ios.sh pack --exe FILE --out FILE.ipa [--simulator] [--game DIR] [--build DIR] [--jobs N] [okay-ipa options...]
#       On any host where the engine builds (Linux, Windows, a Mac): builds okay-ipa and packs the game (default the web job's
#       test game, tests/web/webtest_game) into an unsigned .ipa, bundle id com.okayspace.testgame.
#
#   build_ios.sh pack --app --exe FILE --out FILE.ipa [--simulator] [--build DIR] [--jobs N]
#       The same for the OkaySpace app (the `app` executable): no game, bundle id com.okayspace.app, shown name "OkaySpace".
#
# Nothing from Xcode or the iOS SDK is copied into the repository; the SDK is the one Xcode installed.
# Environment (optional): OKAY_APP_VERSION and OKAY_APP_BUILD (the app's version and build number: CFBundleShortVersionString and
# CFBundleVersion, and what its update check compares; the Rust app reads the same two when cargo builds it), OKAY_UPDATE_TRUSTED_KEYS
# (the public update key the app's versions list and content must be signed with).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
MODE="${1:-}"; [ $# -gt 0 ] && shift
SDK=""; BUILD=""; JOBS=2; MINOS=17.0; EXE=""; OUT=""; SIM=0; APP=0; GAME="$ROOT/tests/web/webtest_game"; EXTRA=()
while [ $# -gt 0 ]; do
  case "$1" in
    --sdk) SDK="$2"; shift 2 ;;
    --build) BUILD="$2"; shift 2 ;;
    --jobs) JOBS="$2"; shift 2 ;;
    --min-os) MINOS="$2"; EXTRA+=(--min-os "$2"); shift 2 ;;
    --exe) EXE="$2"; shift 2 ;;
    --out) OUT="$2"; shift 2 ;;
    --simulator) SIM=1; shift ;;
    --app) APP=1; shift ;;
    --game) GAME="$2"; shift 2 ;;
    *) EXTRA+=("$1"); shift ;;
  esac
done
GEN=(); command -v ninja >/dev/null && GEN=(-G Ninja)

# One iOS executable target with CMake's iOS support: the player or the app (extra CMake arguments after the target name).
build_ios_target() {
  local target="$1" exe="$2"; shift 2
  cmake -S "$ROOT" -B "$BUILD" "${GEN[@]}" -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT="$SDK" -DCMAKE_OSX_ARCHITECTURES=arm64 \
        -DCMAKE_OSX_DEPLOYMENT_TARGET="$MINOS" -DCMAKE_BUILD_TYPE=Release -DOKAY_USE_SODIUM=OFF \
        ${OKAY_UPDATE_TRUSTED_KEYS:+-DOKAY_UPDATE_TRUSTED_KEYS="$OKAY_UPDATE_TRUSTED_KEYS"} "$@"
  cmake --build "$BUILD" --target "$target" -j "$JOBS" ${GEN:+-- -k 0}   # -k 0: report every compile error in one run
  exe="$BUILD/bin/$exe"
  ls -l "$exe"
  file "$exe" || true
  otool -l "$exe" | grep -A4 LC_BUILD_VERSION || true   # the platform (2 = iOS, 7 = iOS Simulator) and the minimum OS
  echo "build_ios: $exe"
}

case "$MODE" in
  player|app)
    [ "$SDK" = iphonesimulator ] || [ "$SDK" = iphoneos ] || { echo "build_ios: --sdk iphonesimulator or iphoneos" >&2; exit 2; }
    command -v xcrun >/dev/null || { echo "build_ios: $MODE needs Xcode (a Mac)" >&2; exit 2; }
    [ -n "$BUILD" ] || BUILD="$ROOT/build-ios-$SDK"
    echo "build_ios: $(xcodebuild -version | tr '\n' ' ') SDK $(xcrun --sdk "$SDK" --show-sdk-version)"
    if [ "$MODE" = player ]; then
      build_ios_target okay-ios-player OkaySpacePlayer
    else
      command -v cargo >/dev/null || { echo "build_ios: app needs Rust (rustup, with the iOS targets)" >&2; exit 2; }
      rtarget=aarch64-apple-ios; [ "$SDK" = iphonesimulator ] && rtarget=aarch64-apple-ios-sim
      echo "build_ios: $(cargo --version), target $rtarget"
      # The crate as a static library (no engine link here: rust/build.rs links nothing for iOS); the minimum OS as the app's.
      IPHONEOS_DEPLOYMENT_TARGET="$MINOS" CARGO_TARGET_DIR="$BUILD/rust" \
        cargo rustc --manifest-path "$ROOT/rust/Cargo.toml" --release --lib --target "$rtarget" --crate-type staticlib
      lib="$BUILD/rust/$rtarget/release/libokay.a"
      ls -l "$lib"
      build_ios_target okay-ios-app OkaySpace -DOKAY_IOS_RUST_LIB="$lib"
    fi
    ;;
  pack)
    [ -n "$EXE" ] && [ -n "$OUT" ] || { echo "build_ios: pack needs --exe FILE and --out FILE.ipa" >&2; exit 2; }
    [ -n "$BUILD" ] || BUILD="$ROOT/build-ios-host"
    cmake -S "$ROOT" -B "$BUILD" "${GEN[@]}" -DCMAKE_BUILD_TYPE=Release -DOKAY_BUILD_IOS=ON -DOKAY_BUILD_TESTS=OFF \
          -DOKAY_BUILD_LAUNCHER=OFF -DOKAY_BUILD_SANDBOX=OFF -DOKAY_BUILD_INSTALLER=OFF -DOKAY_USE_SODIUM=OFF
    cmake --build "$BUILD" --target okay-ipa -j "$JOBS"
    if [ "$APP" = 1 ]; then
      args=(ipa --exe "$EXE" --no-game --out "$OUT" --name "OkaySpace" --executable OkaySpace --bundle-id com.okayspace.app
            --version "${OKAY_APP_VERSION:-1.0.0}" --build "${OKAY_APP_BUILD:-1}" --orientation portrait)
    else
      args=(ipa --exe "$EXE" --game "$GAME" --out "$OUT" --name "OkaySpace Test" --version 1.0.0 --build 1 --orientation landscape)
    fi
    [ "$SIM" = 1 ] && args+=(--simulator)
    "$BUILD/bin/okay-ipa" "${args[@]}" ${EXTRA[@]+"${EXTRA[@]}"}
    ;;
  *)
    echo "usage: build_ios.sh player|app --sdk iphonesimulator|iphoneos [--build DIR] [--jobs N]" >&2
    echo "       build_ios.sh pack [--app] --exe FILE --out FILE.ipa [--simulator] [--game DIR] [--build DIR]" >&2
    exit 2 ;;
esac

#!/usr/bin/env bash
# Download the official Android SDK pieces and NDK from Google (dl.google.com) into a cache
# OUTSIDE the repository. Nothing here is committed or redistributed (owner decision 2026-11-30:
# the Android SDK and NDK are developer-installed build tools).
#
# Written by us from Google's SDK repository format (repository2-3.xml lists each archive with
# its size and SHA-1). We check the size and the SHA-1 from Google's XML, and also a SHA-256 we
# recorded from our own first download (below), so a changed file is refused either way.
#
# Licence: the SDK licence is accepted only (a) through the official `sdkmanager --licenses`
# prompt, or (b) by setting OKAY_ANDROID_ACCEPT_SDK_LICENSE=yes, which means the person running
# this has read https://developer.android.com/studio/terms and agrees to it.
#
# Usage: get_android_sdk.sh [cache-dir] [--accept-license]   (default: $OKAY_ANDROID_SDK_CACHE or ~/android-sdk-cache)
#   --accept-license is the same as OKAY_ANDROID_ACCEPT_SDK_LICENSE=yes (the editor passes it after the person pressed "I accept").
# Prints the SDK root at the end; the NDK is <root>/ndk/<version>.
set -euo pipefail

CACHE="${1:-${OKAY_ANDROID_SDK_CACHE:-$HOME/android-sdk-cache}}"
[ "${2:-}" = "--accept-license" ] && OKAY_ANDROID_ACCEPT_SDK_LICENSE=yes
BASE_URL="https://dl.google.com/android/repository"
SDK="$CACHE/sdk"
DL="$CACHE/downloads"
mkdir -p "$SDK" "$DL"

case "$(uname -s)" in
  Linux*) HOST=linux ;;
  MINGW*|MSYS*|CYGWIN*) HOST=windows ;;
  *) echo "get_android_sdk: only Linux and Windows hosts are set up (rule 14)" >&2; exit 2 ;;
esac

# name | archive | size | sha1 (Google's XML) | sha256 (recorded by us) | install dir (under SDK)
# Pinned versions: NDK r27d (27.3.13750724, LTS), command-line tools 16111833 (latest),
# platform-tools 37.0.3, build-tools 34.0.0, platform android-34 (ext7 r03).
PKGS_linux=(
"ndk|android-ndk-r27d-linux.zip|663956036|22105e410cf29afcf163760cc95522b9fb981121|601246087a682d1944e1e16dd85bc6e49560fe8b6d61255be2829178c8ed15d9|ndk/27.3.13750724"
"cmdline-tools|commandlinetools-linux-16111833_latest.zip|181052239|e025545c62a8e64c7559119566a569fb1dec5f60|0877a1d048fe4a24efe2eff536ca4223f7adeb58648bb81909d33c446918cfa8|cmdline-tools/latest"
"platform-tools|platform-tools_r37.0.3-linux.zip|9571024|e1579b288a7ae4e9bc28dedec6a154d78b3c04ed|214548146cadb2ca3508143d8a1d4be4c59de5bb837253e3ede89ed74cf450d1|platform-tools"
"build-tools|build-tools_r34-linux.zip|61224257|d6d58e0c6925a9e4d9a541e84cd1f405c2f9d2a9|e858c4b60069d0431051b225d384413b1643e1289b00a4825aed347f25bd510f|build-tools/34.0.0"
"platform|platform-34-ext7_r03.zip|63180081|1f2e9478d6a7601425ceaa553311dc43191f103d|16fdb74c55e59ae3ef52def135aec713508467bd56d7dabcd8c9be31fa8b20f3|platforms/android-34"
)
PKGS_windows=(
"ndk|android-ndk-r27d-windows.zip|781506724|56607cbccd3642d4a1991f6bb3114a00f884f426|-|ndk/27.3.13750724"
"cmdline-tools|commandlinetools-win-16111833_latest.zip|154957218|57d04f2d75eb8e8fffc5000a987e5de4b5a63e9d|-|cmdline-tools/latest"
"platform-tools|platform-tools_r37.0.3-win.zip|8188601|7fea85bc18d0480bc81d3603952d666f49496e5a|-|platform-tools"
"build-tools|build-tools_r34-windows.zip|58253258|62cfde1b6fcc3ad12a4d2ba1b537e752768bfd47|-|build-tools/34.0.0"
"platform|platform-34-ext7_r03.zip|63180081|1f2e9478d6a7601425ceaa553311dc43191f103d|16fdb74c55e59ae3ef52def135aec713508467bd56d7dabcd8c9be31fa8b20f3|platforms/android-34"
)

if [ "$HOST" = linux ]; then PKGS=("${PKGS_linux[@]}"); else PKGS=("${PKGS_windows[@]}"); fi

fetch() {  # archive size sha1 sha256
  local file="$1" size="$2" sha1="$3" sha256="$4" out="$DL/$1"
  if [ ! -f "$out" ]; then
    echo "get_android_sdk: downloading $file ($((size / 1048576)) MB)"
    curl -fL --retry 3 -o "$out.part" "$BASE_URL/$file"
    mv "$out.part" "$out"
  fi
  local got_size; got_size=$(stat -c %s "$out" 2>/dev/null || wc -c < "$out")
  [ "$got_size" = "$size" ] || { echo "get_android_sdk: $file size $got_size, expected $size" >&2; rm -f "$out"; exit 1; }
  echo "$sha1  $out" | sha1sum -c --quiet - || { echo "get_android_sdk: $file SHA-1 mismatch" >&2; rm -f "$out"; exit 1; }
  local got256; got256=$(sha256sum "$out" | cut -d' ' -f1)
  case "$sha256" in
    -|SHA256_*) echo "get_android_sdk: $file sha256 $got256 (not pinned yet: Windows archives are checked by size and SHA-1 only)" ;;
    *) [ "$got256" = "$sha256" ] || { echo "get_android_sdk: $file SHA-256 mismatch" >&2; rm -f "$out"; exit 1; } ;;
  esac
  echo "$file sha1=$sha1 sha256=$got256 size=$size" >> "$CACHE/downloaded.txt.new"
}

install_pkg() {  # archive destdir
  local file="$1" dest="$SDK/$2"
  [ -d "$dest" ] && return 0
  local tmp; tmp=$(mktemp -d "$CACHE/unpack.XXXXXX")
  unzip -q "$DL/$file" -d "$tmp"
  local top; top=$(find "$tmp" -mindepth 1 -maxdepth 1 -type d | head -1)
  mkdir -p "$(dirname "$dest")"
  mv "$top" "$dest"
  rm -rf "$tmp"
}

accept_licence() {
  if [ -f "$SDK/licenses/android-sdk-license" ] || [ -f "$SDK/licenses/okay-accepted.txt" ]; then return 0; fi
  if [ "${OKAY_ANDROID_ACCEPT_SDK_LICENSE:-}" = yes ]; then
    mkdir -p "$SDK/licenses"
    echo "Accepted through OKAY_ANDROID_ACCEPT_SDK_LICENSE=yes on $(date -u +%F)" > "$SDK/licenses/okay-accepted.txt"
    return 0
  fi
  local sdkm="$SDK/cmdline-tools/latest/bin/sdkmanager"
  [ "$HOST" = windows ] && sdkm="$sdkm.bat"
  if [ -t 0 ] && [ -x "$sdkm" ]; then
    "$sdkm" --sdk_root="$SDK" --licenses
    [ -f "$SDK/licenses/android-sdk-license" ] && return 0
  fi
  echo "get_android_sdk: the Android SDK licence is not accepted. Run this script in a terminal to see" >&2
  echo "  the official sdkmanager prompt, or set OKAY_ANDROID_ACCEPT_SDK_LICENSE=yes." >&2
  exit 3
}

rm -f "$CACHE/downloaded.txt.new"
# Command-line tools first: they carry the official licence prompt.
for p in "${PKGS[@]}"; do
  IFS='|' read -r name file size sha1 sha256 dest <<<"$p"
  [ "$name" = cmdline-tools ] || continue
  [ -d "$SDK/$dest" ] && { echo "$file installed" >> "$CACHE/downloaded.txt.new"; continue; }
  fetch "$file" "$size" "$sha1" "$sha256"; install_pkg "$file" "$dest"
done
accept_licence
for p in "${PKGS[@]}"; do
  IFS='|' read -r name file size sha1 sha256 dest <<<"$p"
  [ "$name" = cmdline-tools ] && continue
  [ -d "$SDK/$dest" ] && { echo "$file installed" >> "$CACHE/downloaded.txt.new"; continue; }
  fetch "$file" "$size" "$sha1" "$sha256"; install_pkg "$file" "$dest"
done
cat "$CACHE/downloaded.txt.new" >> "$CACHE/downloaded.txt"; rm -f "$CACHE/downloaded.txt.new"
# The archives are not needed once unpacked (OKAY_ANDROID_KEEP_ZIPS=1 keeps them).
[ "${OKAY_ANDROID_KEEP_ZIPS:-}" = 1 ] || rm -f "$DL"/*.zip
echo "ANDROID_SDK_ROOT=$SDK"
echo "ANDROID_NDK=$SDK/ndk/27.3.13750724"

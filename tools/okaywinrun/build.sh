#!/bin/sh
# Builds okay-winrun: its own files and our engine's platform layer (windows and OpenGL on X11, opened at run time).
# Usage: tools/okaywinrun/build.sh [output]   (default: tools/okaywinrun/build/okay-winrun)
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out=${1:-$here/build/okay-winrun}
mkdir -p "$(dirname "$out")"
p="$root/engine/src/Platform"
${CXX:-g++} -std=c++17 -O2 -Wall -Wextra -pthread \
  -DOKAY_PLATFORM_HAVE_OWN -DOKAY_PLATFORM_X11_HEADERS -I "$root/engine/include" -I "$p" \
  "$here"/*.cpp \
  "$p/Platform.cpp" "$p/BackendWait.cpp" "$p/OwnLinux.cpp" "$p/OwnLinuxX11.cpp" "$p/OwnLinuxEvdev.cpp" \
  "$p/OwnLinuxAudio.cpp" "$p/NullAudio.cpp" "$p/Hardware.cpp" "$p/HardwareModel.cpp" "$p/HardwareGpu.cpp" \
  "$root/engine/src/Browser/Encoding.cpp" \
  -o "$out" -ldl

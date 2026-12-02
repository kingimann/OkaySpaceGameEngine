#!/bin/sh
# Builds okayinstall_winprobe.exe with MinGW (x86_64-w64-mingw32-g++-win32, -Wall -Wextra): the installation core, the
# Windows backend (pure and Win32 files) and the probe, linked statically so it runs on Windows, under Wine, or under
# okay-winrun (tools/okaywinrun). Usage: installer/windows/probe/build_probe.sh <output folder>
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
out=${1:?usage: build_probe.sh <output folder>}
mkdir -p "$out"
cxx=${MINGW_CXX:-x86_64-w64-mingw32-g++-win32}
core="$root/installer/core/src"
win="$root/installer/windows/src"
$cxx -std=c++17 -O1 -Wall -Wextra -static -mconsole \
  -I "$root/installer/core/include" -I "$root/installer/windows/include" -I "$root/engine/include" -I "$root/shared" \
  "$core/Common.cpp" "$core/LongPath.cpp" "$core/Manifest.cpp" "$core/SafePath.cpp" "$core/Durable.cpp" "$core/Platform.cpp" \
  "$core/InstallLog.cpp" "$core/Transaction.cpp" "$core/Detect.cpp" "$core/Preflight.cpp" "$core/Download.cpp" \
  "$core/HttpTransfer.cpp" "$core/Operations.cpp" \
  "$win"/*.cpp "$here/okayinstall_winprobe.cpp" \
  -o "$out/okayinstall_winprobe.exe" \
  -lwinhttp -lrstrtmgr -lwintrust -lole32 -luuid -lshell32 -ladvapi32
echo "built $out/okayinstall_winprobe.exe"

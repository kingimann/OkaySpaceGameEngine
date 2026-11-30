#!/usr/bin/env bash
# OkayInput stage 6: build the Windows probe of virtual output (win32_virtual_output_probe.cpp) and the pure test
# (test_virtual_output_pure.cpp) with MinGW, then run both under Wine when it is installed.
#   bash okayinput/tests/run_win32_probe.sh <out dir>        (from the repository root)
# Wine runs with its own WINEPREFIX inside <out dir>, LANG=C.UTF-8, and only the programs built here. The probe sends real
# input to Wine's own desktop (F7, F9, Ctrl+Alt+Pause, a 1-pixel move); on a Windows PC run the .exe by hand instead.
set -euo pipefail
out="${1:?usage: run_win32_probe.sh <out dir>}"
mkdir -p "$out/obj"
cxx="${MINGW_CXX:-x86_64-w64-mingw32-g++-win32}"
command -v "$cxx" >/dev/null || cxx=x86_64-w64-mingw32-g++
flags=(-std=c++17 -O1 -Wall -Wextra -DNOMINMAX -Iokayinput/include -Iengine/include -Itests)
objs=()
for f in okayinput/src/*.cpp okayinput/os/win32/Win32VirtualOutput.cpp; do
  o="$out/obj/$(basename "$f" .cpp).o"
  [ "$o" -nt "$f" ] || "$cxx" "${flags[@]}" -c "$f" -o "$o"
  objs+=("$o")
done
"$cxx" "${flags[@]}" okayinput/tests/win32_virtual_output_probe.cpp "${objs[@]}" -static -o "$out/win32_virtual_output_probe.exe" -luser32
"$cxx" "${flags[@]}" okayinput/tests/test_virtual_output_pure.cpp "${objs[@]}" -static -o "$out/test_virtual_output_pure.exe" -luser32
echo "built $out/win32_virtual_output_probe.exe and $out/test_virtual_output_pure.exe"
wine="${WINE:-$(command -v wine64 || command -v wine || { [ -x /usr/lib/wine/wine64 ] && echo /usr/lib/wine/wine64; } || true)}"
if [ -z "$wine" ]; then echo "no Wine here: run the two .exe files on Windows"; exit 0; fi
export WINEPREFIX="$out/wineprefix" LANG=C.UTF-8 WINEDEBUG=-all
rc=0
"$wine" "$out/test_virtual_output_pure.exe" | tail -1 || rc=1
"$wine" "$out/win32_virtual_output_probe.exe" || rc=1
exit $rc

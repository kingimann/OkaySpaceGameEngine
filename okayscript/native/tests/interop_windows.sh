#!/usr/bin/env bash
# The C interop programs (interop/*.cpp and tests/okayscript_compare/interop/*.cpp, run_interop.sh) as Windows x64 programs (design note section 33): each
# OkayScript side built with `okayscript build --target windows-x64 --emit obj` (COFF objects, the Microsoft x64
# convention at their edge, unwind tables) and linked with its C++ side by MinGW's g++ (static, so the program needs no
# MinGW DLL), then checked with `check_pe --linked` (PE32+ for AMD64, kernel32 imports, a sorted exception directory).
# Nothing runs here: .github/workflows/okaycodegen-run.yml's Windows job runs them and compares.
#   interop_windows.sh <okayscript> <check_pe> <out dir>
# Writes <out dir>/NAME.exe (and NAME_lib.dll for a program with an interop/NAME.library), NAME.out, NAME.err and expect.txt, one "NAME exit-code text" line per program ("text": the
# C++ side writes through the C runtime, which ends lines with \r\n on Windows; the runner compares with \r\n made \n).
# A program whose interop/NAME.only does not name windows-x64 is left out. MINGW_CXX names the compiler
# (default x86_64-w64-mingw32-g++).
set -euo pipefail
OK="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
CHECK="$(cd "$(dirname "$2")" && pwd)/$(basename "$2")"
mkdir -p "$3"
OUT="$(cd "$3" && pwd)"
cd "$(dirname "$0")"
ROOT="$(cd ../../.. && pwd)"
source ./interop_sources.sh
CXX="${MINGW_CXX:-x86_64-w64-mingw32-g++}"
: > "$OUT/expect.txt"
count=0
interop_programs "$ROOT"
for cpp in "${programs[@]}"; do
  name="$(basename "$cpp" .cpp)"
  base="${cpp%.cpp}"
  if [[ -f "$base.only" ]] && ! grep -qw windows-x64 "$base.only"; then continue; fi
  interop_sources "$base" "$ROOT"
  objs=()
  shared=()
  (( shared_runtime )) && shared=(--shared-runtime)
  for src in "${sources[@]}"; do
    obj="$OUT/${name}_$(basename "$src" .okay).obj"
    "$OK" build "$src" --target windows-x64 --emit obj "${shared[@]}" "${flags[@]}" -o "$obj" --map "$obj.map"
    objs+=("$obj")
  done
  if (( shared_runtime )); then  # interop/NAME.runtime: one runtime object for them all (design note 78)
    obj="$OUT/${name}_okayscript_runtime.obj"
    "$OK" build --emit runtime "${sources[@]}" --target windows-x64 "${flags[@]}" -o "$obj" --map "$obj.map"
    objs+=("$obj")
  fi
  # -lws2_32: Winsock's import library, for the programs whose OkayScript side uses okay.net (net_obj); unused otherwise
  # -lwinhttp: WinHTTP's import library, for the C++ sides that include the engine's HTTP seam (platform_chat_compare:
  # HttpCache.hpp reaches NativeHttp.hpp's WinHTTP client); unused otherwise
  # interop/NAME.cxxflags: extra options for the C++ side, as run_interop.sh gives them (paths from this folder)
  CXXF=()
  [[ -f "$base.cxxflags" ]] && read -r -a CXXF < "$base.cxxflags"
  "$CXX" -std=c++17 -O2 -Wall -static "${INTEROP_INCLUDES[@]}" "${CXXF[@]}" -Wl,--fatal-warnings -o "$OUT/$name.exe" "$cpp" "${objs[@]}" \
    -lws2_32 -lwinhttp
  # interop/NAME.library: a DLL the program loads while it runs (okay.dylib, design note 60), beside it as NAME_lib.dll
  if [[ -f "$base.library" ]]; then
    "$CXX" -std=c++17 -O2 -Wall -shared -static -Wl,--fatal-warnings -o "$OUT/${name}_lib.dll" -x c++ "$base.library"
  fi
  for obj in "${objs[@]}"; do
    "$CHECK" --linked "$OUT/$name.exe" "$obj.map" || { echo "FAIL $name.exe: check_pe --linked ($obj.map)"; exit 1; }
    rm -f "$obj" "$obj.map"
  done
  code=0
  [[ -f "$base.code" ]] && code="$(tr -d '[:space:]' < "$base.code")"
  # NAME.windows-x64.out: what the program prints on the Windows runner when that differs (the programs that read
  # repository files find no checkout there, compare_util.hpp RepoHere).
  if [[ -f "$base.windows-x64.out" ]]; then cp "$base.windows-x64.out" "$OUT/$name.out"; else cp "$base.out" "$OUT/$name.out"; fi
  if [[ -f "$base.err" ]]; then cp "$base.err" "$OUT/$name.err"; else : > "$OUT/$name.err"; fi
  echo "$name $code text" >> "$OUT/expect.txt"
  count=$((count + 1))
done
echo "wrote $count interop programs for windows-x64 to $OUT"

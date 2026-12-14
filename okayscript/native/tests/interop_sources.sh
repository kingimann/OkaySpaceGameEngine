#!/usr/bin/env bash
# Sourced by run_interop.sh and interop_windows.sh (the C interop programs, design note sections 21 and 33).
# Run from okayscript/native/tests.
#
# interop_programs ROOT: the C++ side of every interop program, in the array `programs`: the language's own programs
# (interop/*.cpp here) and the ports compared with the engine's own C++ (ROOT/tests/okayscript_compare/interop/*.cpp:
# they include engine headers, so they live outside okayscript/, which includes none,
# okayscript/tests/check_no_engine.cmake). INTEROP_INCLUDES: the include folders of their C++ sides (the engine's
# headers, OkayInput's (okayinput/include, for the okayinput_*_compare ports), and interop/ here for c_abi.hpp).
interop_programs() {
  programs=(interop/*.cpp "$1"/tests/okayscript_compare/interop/*.cpp)
  INTEROP_INCLUDES=(-I "$1/engine/include" -I "$1/okayinput/include" -I "$1/okayscript/native/tests/interop")
}
# interop_sources BASE ROOT: the OkayScript side of BASE.cpp (BASE: the program's path without .cpp) in the array
# `sources` (BASE.okay and BASE_*.okay if there, then the files listed in BASE.sources, paths from the repository root
# ROOT, lines starting with # skipped) and its extra `okayscript build` options (BASE.flags) in the array `flags`.
# shared_runtime=1 when BASE.runtime is there: each source is built with --shared-runtime and the program also links
# the one runtime object `okayscript build --emit runtime <every source>` writes (design note 78).
interop_sources() {
  local base="$1" f line
  sources=()
  [[ -f "$base.okay" ]] && sources+=("$base.okay")
  for f in "$base"_*.okay; do [[ -e "$f" ]] && sources+=("$f"); done
  if [[ -f "$base.sources" ]]; then
    while read -r line; do [[ -n "$line" && "${line:0:1}" != "#" ]] && sources+=("$2/$line"); done < "$base.sources"
  fi
  flags=()
  if [[ -f "$base.flags" ]]; then read -r -a flags < "$base.flags"; fi
  shared_runtime=0
  [[ -f "$base.runtime" ]] && shared_runtime=1
  return 0
}

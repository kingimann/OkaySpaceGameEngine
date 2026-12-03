#!/usr/bin/env bash
# Sourced by run_interop.sh and interop_windows.sh (the C interop programs, design note sections 21 and 33).
# interop_sources NAME ROOT: the OkayScript side of interop/NAME.cpp in the array `sources` (interop/NAME.okay and
# interop/NAME_*.okay if there, then the files listed in interop/NAME.sources, paths from the repository root ROOT,
# lines starting with # skipped) and its extra `okayscript build` options (interop/NAME.flags) in the array `flags`.
# Run from okayscript/native/tests.
interop_sources() {
  local base="interop/$1" f line
  sources=()
  [[ -f "$base.okay" ]] && sources+=("$base.okay")
  for f in interop/"$1"_*.okay; do [[ -e "$f" ]] && sources+=("$f"); done
  if [[ -f "$base.sources" ]]; then
    while read -r line; do [[ -n "$line" && "${line:0:1}" != "#" ]] && sources+=("$2/$line"); done < "$base.sources"
  fi
  flags=()
  if [[ -f "$base.flags" ]]; then read -r -a flags < "$base.flags"; fi
  return 0
}

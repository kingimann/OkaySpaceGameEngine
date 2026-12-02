#!/usr/bin/env bash
# Build OkayCodegen (the shared compiler back end: IR, x86-64, object files, linker) by itself and
# run its unit tests. Not part of the engine CMake, CI, or releases (CLAUDE.md rule 24a).
# Usage: tools/okaycodegen/build.sh            build, then run the unit tests
#        tools/okaycodegen/build.sh --lib      only build the objects (okay-cc's build.sh uses this)
# The objects land in build/obj/; a front end links all of them (okay-cc: tools/okaycc/build.sh).
# The same-bytes check of stage 1 is tests/same_bytes.sh (it needs an okay-cc build).
set -euo pipefail
cd "$(dirname "$0")"

CXX="${CXX:-g++}"
FLAGS=(-std=c++17 -Wall -Wextra -Wpedantic -Wshadow -g -O0 -I .)
if [[ "${SAN:-}" == "1" ]]; then
  FLAGS+=(-fsanitize=address,undefined -fno-omit-frame-pointer)
fi

SOURCES=(ir/ir.cpp x64/encode.cpp x64/abi_sysv.cpp x64/select.cpp x64/linux_elf.cpp x64/listing.cpp
         obj/image.cpp obj/elf.cpp obj/coff.cpp link/link.cpp)

rm -rf build/obj
mkdir -p build/obj
objs=()
for src in "${SOURCES[@]}"; do
  obj="build/obj/$(echo "${src%.cpp}" | tr / _).o"
  "$CXX" "${FLAGS[@]}" -c "$src" -o "$obj"
  objs+=("$obj")
done

if [[ "${1:-}" == "--lib" ]]; then
  exit 0
fi

for t in test_encode test_objfile test_abi test_ir test_coff; do
  "$CXX" "${FLAGS[@]}" -o "build/$t" "tests/$t.cpp" "${objs[@]}"
done
for t in test_encode test_objfile test_abi test_ir test_coff; do
  "./build/$t"
done

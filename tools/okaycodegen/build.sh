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

SOURCES=(ir/ir.cpp opt/opt.cpp opt/cfg.cpp opt/scalar.cpp opt/dce.cpp opt/inline.cpp opt/licm.cpp opt/promote.cpp opt/cse.cpp opt/devirt.cpp opt/ctfe.cpp opt/escape.cpp opt/select.cpp opt/version.cpp x64/encode.cpp x64/abi_sysv.cpp x64/abi_win64.cpp x64/select.cpp x64/vector.cpp x64/linux_elf.cpp x64/listing.cpp
         x64/windows_coff.cpp arm64/encode.cpp arm64/abi_aapcs64.cpp arm64/select.cpp arm64/vector.cpp arm64/linux_elf.cpp
         arm64/c_edge.cpp obj/image.cpp obj/elf.cpp obj/debug_info.cpp obj/pdb.cpp obj/eh_frame.cpp obj/coff.cpp link/link.cpp
         wasm/module.cpp wasm/validate.cpp)
# The Windows programs (a PE file) are linked by okay-link's linker (tools/okayms/), so these files need its headers and its
# objects. They are built into build/obj_win, not build/obj: okay-cc links every build/obj/*.o and does not need okay-ms.
WIN_SOURCES=(obj/pe.cpp x64/windows_pe.cpp)
OKAYMS_SOURCES=(coff archive link link_amd64 link_delay link_gnu link_rsrc implib unwind)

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

TESTS=(test_encode test_objfile test_abi test_ir test_coff test_win64_abi test_arm64_encode test_arm64_abi test_arm64_elf
       test_arm64_programs test_arm64_link test_opt test_eh_frame)
WIN_TESTS=(test_win64_pe test_win64_programs test_win64_exec test_win64_object test_pdb)
for t in "${TESTS[@]}"; do
  "$CXX" "${FLAGS[@]}" -o "build/$t" "tests/$t.cpp" "${objs[@]}"
done

# okay-ms's linker, as its own build.sh compiles it (-O2 keeps the link of a small program fast).
rm -rf build/obj_win
mkdir -p build/obj_win
winobjs=()
for s in "${OKAYMS_SOURCES[@]}"; do
  "$CXX" -std=c++17 -Wall -Wextra -Werror -O1 -I ../okayms/include -c "../okayms/src/$s.cpp" -o "build/obj_win/ms_$s.o"
  winobjs+=("build/obj_win/ms_$s.o")
done
for src in "${WIN_SOURCES[@]}"; do
  obj="build/obj_win/$(echo "${src%.cpp}" | tr / _).o"
  "$CXX" "${FLAGS[@]}" -I ../okayms/include -c "$src" -o "$obj"
  winobjs+=("$obj")
done
for t in "${WIN_TESTS[@]}"; do
  "$CXX" "${FLAGS[@]}" -I ../okayms/include -o "build/$t" "tests/$t.cpp" "${winobjs[@]}" "${objs[@]}"
done

for t in "${TESTS[@]}" "${WIN_TESTS[@]}"; do
  "./build/$t"
done

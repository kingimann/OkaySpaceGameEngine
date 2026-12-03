#!/usr/bin/env bash
# Build okay-cc by itself. Not part of the engine CMake, CI, or releases.
# Usage: tools/okaycc/build.sh
set -euo pipefail
cd "$(dirname "$0")"

CXX="${CXX:-g++}"
# The back end (IR, x86-64, ELF, linker) is OkayCodegen, tools/okaycodegen/: built first, linked in.
FLAGS=(-std=c++17 -Wall -Wextra -Wpedantic -Wshadow -g -O0 -I src -I ../okaycodegen)
if [[ "${SAN:-}" == "1" ]]; then
  FLAGS+=(-fsanitize=address,undefined -fno-omit-frame-pointer)
fi

mkdir -p build
bash ../okaycodegen/build.sh --lib

objs=()
for src in src/diag.cpp src/token.cpp src/lexer.cpp src/files.cpp src/preproc.cpp src/ast.cpp src/mangle.cpp src/templates.cpp src/packs.cpp src/parser.cpp src/check.cpp src/lower.cpp src/compile.cpp; do
  obj="build/$(basename "${src%.cpp}").o"
  "$CXX" "${FLAGS[@]}" -c "$src" -o "$obj"
  objs+=("$obj")
done
objs+=(../okaycodegen/build/obj/*.o)

"$CXX" "${FLAGS[@]}" -o build/okay-cc src/main.cpp "${objs[@]}"
"$CXX" "${FLAGS[@]}" -o build/okay-ld src/ldmain.cpp "${objs[@]}"
if [[ "${OKAYCC_ONLY:-}" == "arm64" ]]; then
  # Only the ARM64 programs test (.github/workflows/okaycodegen-run.yml writes the executables with it; set
  # OKAY_ARM64_CC_OUT=<folder> to keep them).
  # -O2: the AArch64 interpreter runs every program; at -O0 it is several times slower.
  "$CXX" "${FLAGS[@]}" -O2 -o build/test_arm64 tests/test_arm64.cpp "${objs[@]}"
  ./build/test_arm64
  exit 0
fi
"$CXX" "${FLAGS[@]}" -o build/test_lexer tests/test_lexer.cpp "${objs[@]}"
"$CXX" "${FLAGS[@]}" -o build/test_preproc tests/test_preproc.cpp "${objs[@]}"
"$CXX" "${FLAGS[@]}" -o build/test_parser tests/test_parser.cpp "${objs[@]}"
"$CXX" "${FLAGS[@]}" -o build/test_typecheck tests/test_typecheck.cpp "${objs[@]}"
"$CXX" "${FLAGS[@]}" -o build/test_ir tests/test_ir.cpp "${objs[@]}"
"$CXX" "${FLAGS[@]}" -o build/test_codegen tests/test_codegen.cpp "${objs[@]}"
"$CXX" "${FLAGS[@]}" -o build/test_elf tests/test_elf.cpp "${objs[@]}"
"$CXX" "${FLAGS[@]}" -o build/test_diff tests/test_diff.cpp "${objs[@]}"
"$CXX" "${FLAGS[@]}" -o build/test_cppdiff tests/test_cppdiff.cpp "${objs[@]}"
"$CXX" "${FLAGS[@]}" -o build/test_link tests/test_link.cpp "${objs[@]}"
"$CXX" "${FLAGS[@]}" -o build/test_libc tests/test_libc.cpp "${objs[@]}"
"$CXX" "${FLAGS[@]}" -o build/test_var tests/test_var.cpp "${objs[@]}"
"$CXX" "${FLAGS[@]}" -O2 -o build/test_arm64 tests/test_arm64.cpp "${objs[@]}"

./build/test_lexer
./build/test_preproc
./build/test_parser
./build/test_typecheck
./build/test_ir
./build/test_codegen
./build/test_elf
./build/test_diff
./build/test_cppdiff
./build/test_link
./build/test_libc
./build/test_var
./build/test_arm64
tests/test_plan.sh

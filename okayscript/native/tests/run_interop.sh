#!/usr/bin/env bash
# C interop exit test (docs/scripting/okayscript_systems_design.md section 21): OkayScript compiled to ELF relocatable
# objects (`okayscript build --emit obj`) and linked into C++ programs by g++ and the system linker.
#   run_interop.sh <okayscript>
# interop/NAME.cpp     the C++ program (it owns main). Its OkayScript side: interop/NAME.okay and interop/NAME_*.okay if
#                      there, and the files listed in interop/NAME.sources (paths from the repository root), each built
#                      to its own object. interop/NAME.flags: extra `okayscript build` options.
# It is linked with `g++ -std=c++17 -O2` (the engine's include folder on the path, linker warnings fatal: an object
# without .note.GNU-stack would make the stack executable and fail here), run, and its standard output and exit code
# must equal NAME.out and NAME.code (default 0); its standard error must equal NAME.err (default: empty).
# OKAYSCRIPT_BUILD_FLAGS adds options to every `okayscript build` (for example --no-opt or --release).
# OKAY_INTEROP_TARGET=windows-stand-ins runs the same programs with the windows-x64 objects' code (section 33): each
# object is built with `--target windows-x64 --windows-stand-ins` (the same code as the COFF object, written as an ELF
# object whose kernel32 functions are Linux stand-ins that check the Microsoft x64 convention), and the C++ side calls it
# and is called back with __attribute__((ms_abi)) (interop/c_abi.hpp, OKAY_C). interop/NAME.only lists the runs a
# program is for (linux-x64, windows-stand-ins, windows-x64); without it, all.
set -u
cd "$(dirname "$0")"
ROOT="$(cd ../../.. && pwd)"
source ./interop_sources.sh
OK="${1:-../build/okayscript}"
CXX="${CXX:-g++}"
if [[ ! -x "$OK" ]]; then
  echo "FAIL: no compiler at $OK"
  exit 1
fi
read -r -a EXTRA <<< "${OKAYSCRIPT_BUILD_FLAGS:-}"
RUN="${OKAY_INTEROP_TARGET:-linux-x64}"
CXXDEFS=()
if [[ "$RUN" == windows-stand-ins ]]; then
  EXTRA+=(--target windows-x64 --windows-stand-ins)
  CXXDEFS=("-DOKAY_C=__attribute__((ms_abi))")
fi
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
pass=0
fail=0
for cpp in interop/*.cpp; do
  name="$(basename "$cpp" .cpp)"
  base="interop/$name"
  if [[ -f "$base.only" ]] && ! grep -qw -- "$RUN" "$base.only"; then continue; fi
  problem=""
  interop_sources "$name" "$ROOT"
  objs=()
  for src in "${sources[@]}"; do
    obj="$OUT/${name}_$(basename "$src" .okay).o"
    if ! "$OK" build "$src" --emit obj "${EXTRA[@]}" "${flags[@]}" -o "$obj" 2> "$OUT/$name.cerr"; then
      problem="$src did not compile: $(head -n 1 "$OUT/$name.cerr")"
      break
    fi
    objs+=("$obj")
  done
  exe="$OUT/$name"
  if [[ -z "$problem" ]] && ! "$CXX" -std=c++17 -O2 -Wall "${CXXDEFS[@]}" -I "$ROOT/engine/include" -Wl,--fatal-warnings -o "$exe" "$cpp" \
         "${objs[@]}" 2> "$OUT/$name.lerr"; then
    problem="did not link: $(grep -m 1 -E 'error|warning' "$OUT/$name.lerr")"
  fi
  if [[ -z "$problem" ]]; then
    "$exe" > "$exe.got" 2> "$exe.goterr"
    code=$?
    want_code=0
    [[ -f "$base.code" ]] && want_code="$(tr -d '[:space:]' < "$base.code")"
    [[ "$code" != "$want_code" ]] && problem="exit code $code, expected $want_code"
    cmp -s "$exe.got" "$base.out" || problem="$problem; stdout differs: $(diff "$exe.got" "$base.out" | head -n 6 | tr '\n' '|')"
    if [[ -f "$base.err" ]]; then
      cmp -s "$exe.goterr" "$base.err" || problem="$problem; stderr differs: $(diff "$exe.goterr" "$base.err" | head -n 6 | tr '\n' '|')"
    elif [[ -s "$exe.goterr" ]]; then
      problem="$problem; stderr not empty: $(head -n 1 "$exe.goterr")"
    fi
  fi
  if [[ -n "$problem" ]]; then
    echo "FAIL interop/$name: $problem"
    fail=$((fail + 1))
  else
    pass=$((pass + 1))
  fi
done
echo "interop programs ($RUN): $pass passed, $fail failed"
(( fail == 0 ))

#!/usr/bin/env bash
# The native compiler's exit test (docs/scripting/okayscript_systems_design.md, stages 2, 3a and 3b, and section 20).
#   run_tests.sh <okayscript> <check_exe> <check_dwarf> [<arm64_run> <check_pe> <check_pdb>]
# OKAYSCRIPT_TARGET picks the target every program is built for (default linux-x64):
#   linux-arm64  each program is built with --target linux-arm64 and run in OkayCodegen's AArch64 simulator
#                (arm64_run); check_exe checks an AArch64 ELF, check_dwarf its line table as on x86-64.
#   windows-x64  each program is built twice: with --windows-stand-ins (the Windows code, adapters and operating
#                system layer as a Linux ELF whose kernel32 functions are stand-ins, OkayCodegen x64/windows_pe.hpp),
#                which runs here and must give the same output, exit code and trace; and as the real .exe, which
#                check_pe checks (PE32+ console program, kernel32.dll imports, and ws2_32.dll for okay.net), and its PDB, which
#                check_pdb reads and checks against the .exe's trace table (and NAME.vars). The .exe files cannot run here;
#                with OKAYSCRIPT_EXE_DIR set they are kept there (the okaycodegen-run workflow runs some on Windows).
#                The stand-in ELF has no .debug_line, so check_dwarf is not run for it.
# run/NAME.okay    is compiled with `okayscript build`, the program runs as a real process, and its standard output and
#                  exit code must equal run/NAME.out and run/NAME.code (default 0); its standard error must be empty; its
#                  executable must pass check_exe (static ELF, no interpreter, no dynamic section, no C library, only our
#                  own code in the map). run/NAME.flags, if there, holds extra `okayscript build` options (the programs
#                  that wrap on purpose use --release). run/NAME.only, if there, lists the targets the program is for
#                  (okay.dylib in a linux-arm64 program is refused, design note 60); the others leave it out.
#                  run/NAME.strip, if there: on linux-x64 a `strip --strip-all` copy must give the same output and
#                  exit code.
#                  run/NAME.hosted, if there, marks a linux-x64 program that loads libraries: check_exe --hosted
#                  (dynamically linked to the C library) instead of the static check.
# panic/NAME.okay  is built and run the same way, but must end with exit code 70; its standard error must equal
#                  panic/NAME.err exactly ("panic: message", then one "  at function (file:line:col)" line per frame,
#                  innermost first), and its standard output (what it printed before the panic) panic/NAME.out (a missing
#                  file means nothing printed).
# bad/NAME.okay    must be refused with exit code 2, and the first line of standard error must equal bad/NAME.err
#                  (file:line:column: error CODE: message). bad/NAME.flags, if there, holds extra options (a target).
#                  bad/NAME.errs, if there, is the whole report (every mistake of the run with its source line, caret
#                  and note, design note 117), which standard error must equal exactly.
# warn/NAME.okay   is accepted by `okayscript check`, and what it prints must equal warn/NAME.warn (see below).
# zero_cost/NAME.okay and zero_cost/explicit/NAME.okay: a program file and the same program with module + main, which
#                  must compile to the same IR and (linux-x64) the same machine code (design note 65).
# same_code/NAME.okay and same_code/NAME.ref.okay: one program written two ways (an `if` value and a return on each
#                  side), which must compile to the same `--release --ir` on every target once registers and block labels
#                  are numbered in order of first use (an `if` value takes a result register of its own).
#                  same_code/NAME.flags, if there, holds extra options for both (`--emit obj`: `export "C"` functions).
# NAME.targets, if there, lists the targets a run/ or panic/ program is for (one per line); on any other target it is
# skipped (the stack overflow panic, which only linux-x64 has).
# A program may also be a folder NAME/ with NAME/main.okay and its other module files (imports), in run/, panic/ and bad/;
# its expected files are NAME/main.out, main.code, main.err and main.flags. The files beside main.okay are only read when
# main.okay imports them.
# Every executable is also read by check_dwarf: its .debug_line section and the trace table the panic routine walks must
# agree. A program with a NAME.rows file must have the rows that file lists (a function and line:col per line) inside
# that function's address range. On linux-x64 and linux-arm64 a NAME.vars file lists variables the .debug_info must
# describe, one `FUNCTION VARIABLE TYPE` per line (check_dwarf reads .debug_info and .debug_abbrev of every program anyway).
# Every program runs with OKAY_TEST_DIR set to an empty folder of its own (okay.fs tests make their files there).
# OKAYSCRIPT_BUILD_FLAGS adds options to every `okayscript build` (for example --no-opt: the same results without
# OkayCodegen's optimizer).
# Expected outputs were worked out by hand (the comments in the programs say how where it is not obvious).
set -u
cd "$(dirname "$0")"
source ./expected_result.sh
OK="${1:-../build/okayscript}"
CHECK="${2:-../build/check_exe}"
DWARF="${3:-../build/check_dwarf}"
ARM64RUN="${4:-../build/arm64_run}"
CHECKPE="${5:-../build/check_pe}"
CHECKPDB="${6:-../build/check_pdb}"
TARGET="${OKAYSCRIPT_TARGET:-linux-x64}"
TOOLS=("$OK" "$CHECK" "$DWARF")
case "$TARGET" in
  linux-x64) ;;
  linux-arm64) TOOLS+=("$ARM64RUN") ;;
  windows-x64) TOOLS+=("$CHECKPE" "$CHECKPDB") ;;
  *) echo "FAIL: unknown OKAYSCRIPT_TARGET $TARGET"; exit 1 ;;
esac
for tool in "${TOOLS[@]}"; do
  if [[ ! -x "$tool" ]]; then
    echo "FAIL: no tool at $tool"
    exit 1
  fi
done
read -r -a EXTRA <<< "${OKAYSCRIPT_BUILD_FLAGS:-}"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
failed=()

# The programs of one kind: NAME.okay files, and NAME/main.okay folders. Prints the path without ".okay".
programs() {
  local dir="$1" f
  for f in "$dir"/*.okay "$dir"/*/main.okay; do
    [[ -e "$f" ]] && echo "${f%.okay}"
  done
}

# Whether $1 is for this target (its .targets file lists it, or it has none).
for_target() {
  [[ ! -f "$1.targets" ]] || grep -qx "$TARGET" "$1.targets"
}

# Build $base.okay and run it; leaves the exit code in $code, and a problem text in $problem.
build_and_run() {
  local base="$1"
  local src="$base.okay" exe="$OUT/$(echo "$base" | tr / _)"
  problem=""
  code=-1
  local flags=()
  [[ -f "$base.flags" ]] && read -r -a flags < "$base.flags"
  local tflags=(--target "$TARGET") machine=()
  [[ "$TARGET" == windows-x64 ]] && tflags+=(--windows-stand-ins)
  [[ "$TARGET" == linux-arm64 ]] && machine=(--machine arm64)
  if ! "$OK" build "$src" "${EXTRA[@]}" "${flags[@]}" "${tflags[@]}" -o "$exe" --map "$exe.map" 2> "$exe.cerr"; then
    problem="did not compile: $(head -n 1 "$exe.cerr")"
    return 1
  fi
  # a fresh folder of its own for a program that makes files (okay.fs, design note 28), named by OKAY_TEST_DIR
  rm -rf "$exe.dir" && mkdir -p "$exe.dir"
  if [[ "$TARGET" == linux-arm64 ]]; then
    OKAY_TEST_DIR="$exe.dir" "$ARM64RUN" "$exe" > "$exe.got" 2> "$exe.goterr"
  else
    OKAY_TEST_DIR="$exe.dir" "$exe" > "$exe.got" 2> "$exe.goterr"
  fi
  code=$?
  # run/NAME.strip: a copy of the program stripped by `strip --strip-all` (binutils) must give the same output and exit
  # code (every loaded byte is in a section, design note 198; strip used to zero the code); skipped without strip
  if [[ "$TARGET" == linux-x64 && -f "$base.strip" ]] && command -v strip > /dev/null; then
    cp "$exe" "$exe.stripped" && strip --strip-all "$exe.stripped"
    rm -rf "$exe.dir" && mkdir -p "$exe.dir"
    OKAY_TEST_DIR="$exe.dir" "$exe.stripped" > "$exe.sgot" 2> /dev/null
    local scode=$?
    if [[ $scode -ne $code ]] || ! cmp -s "$exe.got" "$exe.sgot"; then problem="stripped copy: exit code $scode, output differs or not"; fi
  fi
  # a program that loads libraries (okay.dylib) on linux-x64 is hosted: dynamically linked to the C library (note 60)
  [[ "$TARGET" == linux-x64 && -f "$base.hosted" ]] && machine=(--hosted)
  if ! check_out="$("$CHECK" "$exe" "$exe.map" "${machine[@]}" 2>&1)"; then problem="executable check: $check_out"; fi
  if [[ "$TARGET" == windows-x64 ]]; then
    local pe="$exe.exe"
    [[ -n "${OKAYSCRIPT_EXE_DIR:-}" ]] && pe="$OKAYSCRIPT_EXE_DIR/$(echo "$base" | tr / _).exe"
    if ! "$OK" build "$src" "${EXTRA[@]}" "${flags[@]}" --target windows-x64 -o "$pe" --map "$exe.pemap" 2> "$exe.pecerr"; then
      problem="$problem; the .exe did not compile: $(head -n 1 "$exe.pecerr")"
    elif ! pe_out="$("$CHECKPE" "$pe" "$exe.pemap" 2>&1)"; then
      problem="$problem; PE check: $pe_out"
    else
      local vars=()
      [[ -f "$base.vars" ]] && vars=("$base.vars")
      if ! pdb_out="$("$CHECKPDB" "$pe" "${pe%.exe}.pdb" "${vars[@]}" 2>&1)"; then problem="$problem; PDB check: $pdb_out"; fi
    fi
    return 0
  fi
  local rows=()
  [[ -f "$base.rows" ]] && rows=("$base.rows")
  # a NAME.vars file lists variables .debug_info must describe (FUNCTION VARIABLE TYPE per line)
  [[ -f "$base.vars" ]] && rows+=("$base.vars")
  if ! dwarf_out="$("$DWARF" "$exe" "${rows[@]}" 2>&1)"; then problem="$problem; line table check: $dwarf_out"; fi
  return 0
}

pass=0
fail=0
skipped=0
for base in $(programs run); do
  name="${base#run/}"
  if ! for_target "$base"; then skipped=$((skipped + 1)); continue; fi
  if ! build_and_run "$base"; then
    echo "FAIL run/$name: $problem"
    fail=$((fail + 1)); failed+=("run/$name"); continue
  fi
  exe="$OUT/$(echo "$base" | tr / _)"
  expected_result "$base" "$exe" "$code"  # .err: a run program whose standard error is part of its result (the leak check)
  if [[ -n "$problem" ]]; then
    echo "FAIL run/$name: $problem"
    fail=$((fail + 1)); failed+=("run/$name")
  else
    pass=$((pass + 1))
  fi
done
run_pass=$pass
run_fail=$fail

pass=0
fail=0
for base in $(programs panic); do
  name="${base#panic/}"
  if ! for_target "$base"; then skipped=$((skipped + 1)); continue; fi
  if ! build_and_run "$base"; then
    echo "FAIL panic/$name: $problem"
    fail=$((fail + 1)); failed+=("panic/$name"); continue
  fi
  exe="$OUT/$(echo "$base" | tr / _)"
  if [[ "$code" != 70 ]]; then problem="$problem; exit code $code, expected 70"; fi
  if ! cmp -s "$exe.goterr" "$base.err"; then
    problem="$problem; stderr differs: $(diff "$exe.goterr" "$base.err" | head -n 6 | tr '\n' '|')"
  fi
  if [[ -f "$base.out" ]]; then
    cmp -s "$exe.got" "$base.out" || problem="$problem; stdout differs: $(diff "$exe.got" "$base.out" | head -n 6 | tr '\n' '|')"
  elif [[ -s "$exe.got" ]]; then
    problem="$problem; stdout not empty: $(head -n 1 "$exe.got")"
  fi
  if [[ -n "$problem" ]]; then
    echo "FAIL panic/$name: $problem"
    fail=$((fail + 1)); failed+=("panic/$name")
  else
    pass=$((pass + 1))
  fi
done
panic_pass=$pass
panic_fail=$fail

pass=0
fail=0
for base in $(programs bad); do
  name="${base#bad/}"
  src="$base.okay"
  exe="$OUT/bad_$(echo "$base" | tr / _)"
  bflags=()
  [[ -f "$base.flags" ]] && read -r -a bflags < "$base.flags"
  "$OK" build "$src" --target "$TARGET" "${bflags[@]}" -o "$exe" > /dev/null 2> "$exe.err"
  code=$?
  got="$(head -n 1 "$exe.err")"
  want="$(head -n 1 "$base.err")"
  if [[ "$code" != 2 ]]; then
    echo "FAIL bad/$name: exit code $code, expected 2 ($got)"
    fail=$((fail + 1)); failed+=("bad/$name")
  elif [[ "$got" != "$want" ]]; then
    echo "FAIL bad/$name: got '$got', expected '$want'"
    fail=$((fail + 1)); failed+=("bad/$name")
  elif [[ -e "$exe" ]]; then
    echo "FAIL bad/$name: an executable was written"
    fail=$((fail + 1)); failed+=("bad/$name")
  elif [[ -f "$base.errs" ]] && ! cmp -s "$exe.err" "$base.errs"; then
    echo "FAIL bad/$name: the whole report differs from $base.errs: $(diff "$exe.err" "$base.errs" | head -n 6 | tr '\n' '|')"
    fail=$((fail + 1)); failed+=("bad/$name")
  else
    pass=$((pass + 1))
  fi
done
bad_pass=$pass
bad_fail=$fail
# Warnings (design note 117): warn/NAME.okay is checked with `okayscript check`; it must be accepted (exit code 0, or
# the one in warn/NAME.code: 2 with --warnings-as-errors) and everything it prints must equal warn/NAME.warn (an empty
# file: no warning at all). warn/NAME.flags holds extra options.
pass=0
fail=0
for base in $(programs warn); do
  name="${base#warn/}"
  wflags=()
  [[ -f "$base.flags" ]] && read -r -a wflags < "$base.flags"
  wantcode=0
  [[ -f "$base.code" ]] && wantcode="$(cat "$base.code")"
  "$OK" check "$base.okay" --target "$TARGET" "${wflags[@]}" > "$OUT/warn.out" 2>&1
  code=$?
  if [[ "$code" != "$wantcode" ]]; then
    echo "FAIL warn/$name: exit code $code, expected $wantcode ($(head -n 1 "$OUT/warn.out"))"
    fail=$((fail + 1)); failed+=("warn/$name")
  elif ! cmp -s "$OUT/warn.out" "$base.warn"; then
    echo "FAIL warn/$name: the report differs from $base.warn: $(diff "$OUT/warn.out" "$base.warn" | head -n 6 | tr '\n' '|')"
    fail=$((fail + 1)); failed+=("warn/$name")
  else
    pass=$((pass + 1))
  fi
done
warn_pass=$pass
warn_fail=$fail
pass=$bad_pass
fail=$bad_fail
# Zero cost of top-level statements (design note 65): zero_cost/NAME.okay (a program file) and zero_cost/explicit/
# NAME.okay (the same program as `module NAME` + `function main()`) must give the same `--release --ir`, apart from the
# source positions after each instruction; on linux-x64 also the same `--release --asm` listing of .text (the machine code).
zc_pass=0
zc_fail=0
for top in zero_cost/*.okay; do
  name="$(basename "$top" .okay)"
  explicit="zero_cost/explicit/$name.okay"
  zproblem=""
  for mode in --ir --asm; do
    [[ "$mode" == --asm && "$TARGET" != linux-x64 ]] && continue
    # (the listing's .rodata and .data hold the source positions of panics and errors: only .text is compared)
    a="$("$OK" build "$top" --release --target "$TARGET" "$mode" -o /dev/null 2>&1 | sed -e 's/  @[^ ]*:[0-9]*:[0-9]*$//' -e '/^\.rodata$/,$d')"
    b="$("$OK" build "$explicit" --release --target "$TARGET" "$mode" -o /dev/null 2>&1 | sed -e 's/  @[^ ]*:[0-9]*:[0-9]*$//' -e '/^\.rodata$/,$d')"
    if [[ -z "$a" || "$a" != "$b" ]]; then
      zproblem="$zproblem; $mode differs: $(diff <(echo "$a") <(echo "$b") | head -n 4 | tr '\n' '|')"
    fi
  done
  if [[ -n "$zproblem" ]]; then
    echo "FAIL zero_cost/$name${zproblem}"
    zc_fail=$((zc_fail + 1)); failed+=("zero_cost/$name")
  else
    zc_pass=$((zc_pass + 1))
  fi
done
# Two ways of writing one program (same_code/NAME.okay and NAME.ref.okay): the same IR after optimisation, so the
# optimizer and the inliner treat both the same. Registers (vN) and labels (@N, inlN.@N, inlN.after) are renumbered per
# function in order of first appearance, string literals (.str.N, numbered in the order the compiler first meets each
# text) and panic sites (.site.N) in order of first use in the whole program, and the source positions dropped; the
# functions are put in name order first.
normalized_ir() {
  local ir flags=()
  # same_code/NAME.flags (both files): extra options, such as --emit obj for `export "C"` functions on every target
  [[ -f "same_code/$(basename "$1" .okay | sed 's/[.]ref$//').flags" ]] && read -r -a flags < "same_code/$(basename "$1" .okay | sed 's/[.]ref$//').flags"
  if ! ir="$("$OK" build "$1" --release --target "$TARGET" "${flags[@]}" --ir -o /dev/null 2>&1)"; then
    echo "not built: $ir"
    return
  fi
  # functions in name order first (round E8: an `export "C"` list's functions are made after the module's own, so they
  # come later in the file than the same functions written by hand; the order of functions changes no code)
  printf '%s\n' "$ir" | awk '{ if ($0 ~ /^func /) f = $2; printf "%s\t%09d\t%s\n", f, NR, $0 }' |
    LC_ALL=C sort -t "$(printf '\t')" -k1,1 -k2,2n | cut -f 3- | awk '
    function renum(line, re, map, prefix,    out, tok) {
      out = ""
      while (match(line, re)) {
        tok = substr(line, RSTART, RLENGTH)
        if (!(tok in map)) map[tok] = prefix (n[prefix]++)
        out = out substr(line, 1, RSTART - 1) map[tok]
        line = substr(line, RSTART + RLENGTH)
      }
      return out line
    }
    {
      sub(/  @[^ ]*:[0-9]+:[0-9]+$/, "")
      if ($0 ~ /^func /) { delete regs; delete labs; n["r"] = 0; n["L"] = 0; print; next }
      line = renum($0, "[.]str[.][0-9]+", strs, ".s")
      line = renum(line, "[.]site[.][0-9]+", sites, ".p")
      line = renum(line, "(inl[0-9]+[.])*@[0-9]+\047*|(inl[0-9]+[.])+after\047*", labs, "L")
      print renum(line, "v[0-9]+", regs, "r")
    }'
}
sc_pass=0
sc_fail=0
for one in same_code/*.okay; do
  [[ "$one" == *.ref.okay ]] && continue
  name="$(basename "$one" .okay)"
  a="$(normalized_ir "$one")"
  b="$(normalized_ir "same_code/$name.ref.okay")"
  if [[ -z "$a" || "$a" != "$b" || "$a" == "not built: "* ]]; then
    echo "FAIL same_code/$name: --ir differs: $(diff <(echo "$a") <(echo "$b") | head -n 6 | tr '\n' '|')"
    sc_fail=$((sc_fail + 1)); failed+=("same_code/$name")
  else
    sc_pass=$((sc_pass + 1))
  fi
done
echo "native programs ($TARGET): $run_pass passed, $run_fail failed"
echo "panic programs ($TARGET): $panic_pass passed, $panic_fail failed"
echo "bad programs ($TARGET): $pass passed, $fail failed"
echo "warnings (warn/) ($TARGET): $warn_pass passed, $warn_fail failed"
echo "zero cost, top-level code against module + main ($TARGET): $zc_pass the same, $zc_fail different"
echo "same code, one program written two ways (an if value, interpolation, queries, export lists, safe forms, named arguments, properties; same_code/) ($TARGET): $sc_pass the same, $sc_fail different"
(( skipped > 0 )) && echo "skipped on $TARGET (their .targets files name other targets): $skipped"
if (( run_fail + panic_fail + fail + warn_fail + zc_fail + sc_fail > 0 )); then
  exit 1
fi
exit 0

#!/usr/bin/env bash
# The okay.math comparison with g++'s <cmath> (docs/scripting/okayscript_systems_design.md section 24).
#   run_math.sh [--quick] [--bench] [--target linux-x64|linux-arm64|windows-x64] [--count N] [--only "ids"]
# For each function (f64 ids 0..48, f32 ids 64..112; the table below) it writes cfg.okay, builds acc.okay with
# `okayscript build` (imports fns.okay and okay.math), runs it, and pipes its records (argument bits and result bits) into
# math_ref, which computes <cmath>'s answer for every record and prints: records, max and mean difference in ulps,
# how many differ, how many differ by more than 1 ulp, special-value mismatches (NaN, infinities, zeros: must be 0),
# and the largest true error of each side against long double (f64) or double (f32) functions. A function fails when
# a special value differs, or a record is more than 1 ulp from <cmath> while okay.math is not the closer of the two to
# the true value (glibc's log10, log10f and atan2f are themselves more than 1 ulp off in places).
# linux-arm64 programs run in the AArch64 simulator (arm64_run); windows-x64 runs the --windows-stand-ins build here
# and checks the real .exe with check_pe. --bench (linux-x64) also times each function against <cmath>.
# Default: 1,000,000 records per function; --quick 20,000 (what `okayscript/native/build.sh --test` runs).
# Environment: OKAYSCRIPT (the compiler), NATIVE_BUILD (folder with arm64_run and check_pe), CXX.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
NB="${NATIVE_BUILD:-$HERE/../../build}"
OK="${OKAYSCRIPT:-$NB/okayscript}"
CXX="${CXX:-g++}"
COUNT=1000000
TARGET=linux-x64
BENCH=0
ONLY=""
while [[ $# -gt 0 ]]; do
  case "$1" in
    --quick) COUNT=20000 ;;
    --bench) BENCH=1 ;;
    --target) TARGET="$2"; shift ;;
    --count) COUNT="$2"; shift ;;
    --only) ONLY="$2"; shift ;;
    *) echo "run_math.sh: unknown option $1"; exit 64 ;;
  esac
  shift
done

# id  name  lo  hi  emin  emax   (uniform inputs in [lo, hi]; log-uniform magnitudes 2^emin .. 2^emax)
TABLE="
0 Sqrt 0 1e6 -1074 1023
1 Abs -10 10 -1074 1023
2 Floor -100 100 -5 60
3 Ceil -100 100 -5 60
4 Trunc -100 100 -5 60
5 Round -100 100 -5 60
6 Sin -10 10 -30 1023
7 Cos -10 10 -30 1023
8 Tan -10 10 -30 1023
9 Asin -1 1 -60 0
10 Acos -1 1 -60 0
11 Atan -100 100 -60 1023
12 Exp -745 710 -60 10
13 Exp2 -1080 1030 -60 11
14 Log 0 100 -1074 1023
15 Log2 0 100 -1074 1023
16 Log10 0 100 -1074 1023
17 Min -10 10 -1074 1023
18 Max -10 10 -1074 1023
19 Fmod -100 100 -1074 1023
20 Atan2 -10 10 -1074 1023
21 Pow -10 10 -20 10
22 Hypot -10 10 -1074 1023
23 CopySign -10 10 -1074 1023
24 Clamp -10 10 -1074 1023
25 IsNan -10 10 -1074 1023
26 IsInf -10 10 -1074 1023
27 IsFinite -10 10 -1074 1023
28 RoundEven -100 100 -5 60
29 MinOrFirst -10 10 -1074 1023
30 MaxOrFirst -10 10 -1074 1023
31 Cbrt -1000 1000 -1074 1023
32 Expm1 -40 40 -60 10
33 Log1p -1 100 -60 1023
34 Sinh -30 30 -30 10
35 Cosh -30 30 -30 10
36 Tanh -25 25 -30 5
37 Asinh -100 100 -30 1023
38 Acosh 1 100 0 1023
39 Atanh -1 1 -30 0
40 Ldexp -10 10 -1074 1023
41 NextAfter -10 10 -1074 1023
42 Frexp -100 100 -1074 1023
43 FmaError -10 10 -1074 1023
44 Fma -10 10 -1074 1023
45 Erf -6 6 -60 3
46 Erfc -6 28 -60 5
47 Gamma -20 172 -60 8
48 LogGamma -40 200 -60 1023
"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
"$CXX" -std=c++17 -O2 -ffp-contract=off -o "$WORK/math_ref" "$HERE/math_ref.cpp" || { echo "FAIL: math_ref did not build"; exit 1; }
cp "$HERE/fns.okay" "$HERE/acc.okay" "$HERE/bench.okay" "$WORK/"

fail=0
total=0
echo "okay.math against <cmath> ($TARGET, $COUNT records per function)"
while read -r id name lo hi emin emax; do
  [[ -z "$id" ]] && continue
  for v in "$id" "$((id + 64))"; do
    if [[ -n "$ONLY" && " $ONLY " != *" $v "* ]]; then continue; fi
    total=$((total + 1))
    cat > "$WORK/cfg.okay" <<CFG
module cfg
public const long FUNC = $v
public const long COUNT = $COUNT
public const long SEED = $((v + 7))
public const double LO = $lo.0
public const double HI = $hi.0
public const long EMIN = $emin
public const long EMAX = $emax
public const long REPS = 200
CFG
    sed -i 's/\([0-9]\)e\([0-9]*\)\.0$/\1.0e\2/; s/= \(-\?[0-9]*\)\.0\.0/= \1.0/' "$WORK/cfg.okay"
    exe="$WORK/acc_$v"
    flags=(--target "$TARGET")
    [[ "$TARGET" == windows-x64 ]] && flags+=(--windows-stand-ins)
    if ! "$OK" build "$WORK/acc.okay" "${flags[@]}" -o "$exe" 2> "$WORK/err"; then
      echo "FAIL $name ($v): did not compile: $(head -n 3 "$WORK/err")"; fail=1; continue
    fi
    case "$TARGET" in
      linux-arm64) "$NB/arm64_run" "$exe" | "$WORK/math_ref" "$v" ;;
      *) "$exe" | "$WORK/math_ref" "$v" ;;
    esac
    st=("${PIPESTATUS[@]}")
    if [[ "${st[0]}" != 0 || "${st[1]}" != 0 ]]; then
      echo "FAIL $name ($v): program exit ${st[0]}, comparison exit ${st[1]}"; fail=1
    fi
    if [[ "$TARGET" == windows-x64 ]]; then
      if ! "$OK" build "$WORK/acc.okay" --target windows-x64 -o "$exe.exe" --map "$exe.map" 2> "$WORK/err" ||
         ! "$NB/check_pe" "$exe.exe" "$exe.map" > /dev/null 2>&1; then
        echo "FAIL $name ($v): the real .exe did not build or check: $(head -n 1 "$WORK/err")"; fail=1
      fi
    fi
    if [[ "$BENCH" == 1 && "$TARGET" == linux-x64 ]]; then
      t_debug="-"
      t_release="-"
      for mode in debug release; do
        bflags=()
        [[ "$mode" == release ]] && bflags=(--release)
        "$OK" build "$WORK/bench.okay" "${bflags[@]}" -o "$WORK/bench_$v" 2> "$WORK/err" || { echo "FAIL bench $name: $(head -n 1 "$WORK/err")"; fail=1; continue; }
        ours="$("$WORK/bench_$v" | head -n 1)"
        eval "t_$mode=\$ours"
      done
      theirs="$("$WORK/math_ref" --bench "$v" "$lo" "$hi" 200 "$((v + 7))" | cut -d' ' -f1)"
      printf '  time %-12s okay.math %s ns (debug), %s ns (--release); <cmath> %s ns per call\n' \
        "$name$([[ $v -ge 64 ]] && echo F32)" "$t_debug" "$t_release" "$theirs"
    fi
  done
done <<< "$TABLE"
if [[ "$fail" == 0 ]]; then echo "PASS: okay.math, $total functions on $TARGET"; else echo "FAIL: okay.math on $TARGET"; fi
exit "$fail"

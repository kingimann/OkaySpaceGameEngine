#!/usr/bin/env bash
# Fuzz OkayScript's native compiler and its language server under AddressSanitizer and UBSan (hand-over task 1 on
# issue 422). Outside CMake, CI and releases, like build.sh.
#   tests/fuzz/run_fuzz.sh                 build build-san/okayscript (SAN=1 build.sh) and the fuzzer, then fuzz both
#   FUZZ_ROUNDS=5000 FUZZ_SEED=7 tests/fuzz/run_fuzz.sh   more rounds, another random sequence
#   OKAYSCRIPT=path tests/fuzz/run_fuzz.sh  fuzz an okayscript built elsewhere (no build)
#   FUZZ_MODE=compile|lsp                    only one of the two
# Findings go to build-san/fuzz-findings/ (the input that failed and what happened); replay one with
#   build-san/fuzz_okayscript replay --okayscript build-san/okayscript build-san/fuzz-findings/compile-1.okay
# The language server part is skipped (not failed) when the okayscript has no `lsp` command.
set -euo pipefail
cd "$(dirname "$0")/../.."
HERE="$(pwd)"
CXX="${CXX:-g++}"
if [[ -z "${OKAYSCRIPT:-}" ]]; then
  SAN=1 bash build.sh
  OKAYSCRIPT="$HERE/build-san/okayscript"
fi
mkdir -p build-san
"$CXX" -std=c++17 -Wall -Wextra -O1 -g -o build-san/fuzz_okayscript tests/fuzz/fuzz_okayscript.cpp
# Sanitizer reports end the run with exit code 99, which the fuzzer reports as a finding; a crash in a deep recursion
# is a finding too, so the stack limit stays the default.
export ASAN_OPTIONS="${ASAN_OPTIONS:-exitcode=99:detect_leaks=0:allocator_may_return_null=1}"
export UBSAN_OPTIONS="${UBSAN_OPTIONS:-halt_on_error=1:exitcode=99:print_stacktrace=1}"
ROUNDS="${FUZZ_ROUNDS:-1000}"
SEED="${FUZZ_SEED:-1}"
OUT="$HERE/build-san/fuzz-findings"
rc=0
if [[ "${FUZZ_MODE:-compile}" == "compile" || -z "${FUZZ_MODE:-}" ]]; then
  build-san/fuzz_okayscript compile --okayscript "$OKAYSCRIPT" --seeds tests/run --seeds tests/bad --seeds ../okay \
    --rounds "$ROUNDS" --seed "$SEED" --out "$OUT" --timeout-ms "${FUZZ_TIMEOUT_MS:-20000}" || rc=1
fi
if [[ "${FUZZ_MODE:-lsp}" == "lsp" || -z "${FUZZ_MODE:-}" ]]; then
  build-san/fuzz_okayscript lsp --okayscript "$OKAYSCRIPT" --seeds tests/run --seeds tests/bad --seeds ../okay \
    --rounds "$(( (ROUNDS + 4) / 5 ))" --seed "$SEED" --out "$OUT" --timeout-ms "${FUZZ_TIMEOUT_MS:-20000}" || rc=1
fi
exit $rc

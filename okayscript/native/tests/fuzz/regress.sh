#!/usr/bin/env bash
# The fuzzer's crash shapes, made at full size (too big to keep as files): each must be refused with exit code 2 and
# an OS1002 "nested too deeply" message, never crash or overflow the stack. Run it on a SAN=1 build to see memory
# errors too.
#   tests/fuzz/regress.sh [okayscript]     (default build-san/okayscript, else build/okayscript)
set -u
cd "$(dirname "$0")/../.."
OK="${1:-}"
if [[ -z "$OK" ]]; then
  if [[ -x build-san/okayscript ]]; then OK=build-san/okayscript; else OK=build/okayscript; fi
fi
[[ -x "$OK" ]] || { echo "FAIL: no compiler at $OK"; exit 1; }
export ASAN_OPTIONS="${ASAN_OPTIONS:-exitcode=99:detect_leaks=0}"
export UBSAN_OPTIONS="${UBSAN_OPTIONS:-halt_on_error=1:exitcode=99}"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
python3 - "$T" <<'PY'
import sys
d = sys.argv[1]
# `function main()`: the old `void main()` form is refused (OS2101) before the body is read, which hid every shape.
def w(name, body): open(f"{d}/{name}.okay", "w").write("module deep\n\nfunction main() {\n" + body + "\n}\n")
n = 100000
w("parens", "    long x = " + "(" * n + "1" + ")" * n)
w("parens_unclosed", "    long x = " + "(" * n + "1")
w("chain", "    long x = 1" + " + 1 * 2 - x" * 50000)
w("unary", "    long x = " + "- " * n + "1")
w("not", "    bool b = " + "!" * n + "true")
w("blocks", "{" * 30000 + "print(1)" + "}" * 30000)
w("ifs", "if (true) {" * 20000 + "print(1)" + "}" * 20000)
w("calls", "    f" + "()" * 50000)
w("index", "    long x = a" + "[0]" * 50000)
w("fields", "    long x = a" + ".b" * 50000)
w("casts", "    long x = 1" + " as long" * 50000)
w("types", "    " + "ptr<" * 50000 + "long" + ">" * 50000 + " p")
w("calls_nested", "    long x = " + "f(" * 50000 + "1" + ")" * 50000)
PY
pass=0; fail=0
for f in "$T"/*.okay; do
  name="$(basename "$f" .okay)"
  for cmd in check build; do
    if [[ $cmd == build ]]; then "$OK" build "$f" -o "$T/out" > /dev/null 2> "$T/err"; else "$OK" check "$f" > /dev/null 2> "$T/err"; fi
    code=$?
    if [[ $code == 2 ]] && grep -q "error OS1002: nested too deeply" "$T/err"; then
      pass=$((pass + 1))
    else
      echo "FAIL $name ($cmd): exit $code: $(grep -m1 -E 'error|ERROR|runtime error' "$T/err" | head -c 200)"
      fail=$((fail + 1))
    fi
  done
done
echo "deep-nesting regressions: $pass passed, $fail failed"
(( fail == 0 ))

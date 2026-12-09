#!/usr/bin/env bash
# The `okayscript` commands (design note 65): the command, not the file, says how a file runs.
#   commands.sh <okayscript>
# build, run and check compile natively; script (and the bare `okayscript file.okay`) runs the script VM, with its
# limits and arguments passed on unchanged; a program file needs no `main` and no `module`. The same text gives the
# same answer both ways (7 / 2 is 3: integer division; before 2026-12-08 the VM gave 3.5, LANGUAGE_COMPLETENESS U-1).
# Expected values worked out by hand. Our own code.
set -u
OK="${1:-$(dirname "$0")/../build/okayscript}"
OK="$(cd "$(dirname "$OK")" && pwd)/$(basename "$OK")"
W="$(mktemp -d)"
trap 'rm -rf "$W"' EXIT
pass=0
fail=0
expect() {  # expect <name> <want exit code> <want output (stdout and stderr)> <command...>
  local name="$1" code="$2" want="$3"
  shift 3
  local got rc
  got="$(cd "$W" && "$@" 2>&1)"
  rc=$?
  if [[ "$rc" == "$code" && "$got" == "$want" ]]; then
    pass=$((pass + 1))
  else
    echo "FAIL commands $name: exit $rc (want $code), output:"
    echo "$got" | head -n 5
    echo "--- want:"
    echo "$want" | head -n 5
    fail=$((fail + 1))
  fi
}
printf 'print("Hello World")\n' > "$W/hello.okay"
printf 'int a = 7\nint b = 2\nprint(a / b)\n' > "$W/div.okay"
printf 'module m\nfunction main() {\n    print(1)\n}\n' > "$W/mod.okay"
printf 'print(args)\n' > "$W/args.okay"
printf 'var n = 0\nwhile (true) { n = n + 1 }\n' > "$W/loop.okay"
printf 'int x = 1\nfunction F() -> int {\n    return x\n}\nprint(F())\n' > "$W/bad.okay"

expect "run a program file" 0 "Hello World" "$OK" run hello.okay
expect "build a program file" 0 "" "$OK" build hello.okay -o hello
expect "the built program" 0 "Hello World" "$W/hello"
# -o to a device writes through it and leaves the device as it is (the build once replaced /dev/null with a plain file,
# which broke every later `> /dev/null` on the machine; run_tests.sh builds with -o /dev/null).
if [[ -c /dev/null ]]; then
  expect "build to /dev/null" 0 "" "$OK" build hello.okay -o /dev/null
  if [[ -c /dev/null ]]; then pass=$((pass + 1)); else echo "FAIL commands: build -o /dev/null replaced the device"; fail=$((fail + 1)); fi
fi
expect "check a program file" 0 "" "$OK" check hello.okay
expect "check a mistake" 2 "bad.okay:3:12: error OS2112: \`x\` is a variable of the program's top-level code; a function cannot use it: pass it as a parameter, or make it a \`const\`
        return x
               ^" "$OK" check bad.okay
expect "run: native integer division" 0 "3" "$OK" run div.okay
expect "script: the VM agrees" 0 "3" "$OK" script div.okay
expect "no command: the VM, as script" 0 "3" "$OK" div.okay
expect "script passes the arguments" 0 "[x, y]" "$OK" script args.okay x y
expect "script passes the limits" 1 "loop.okay:2:16: the script ran out of its instruction budget and was stopped (an endless loop?)" \
  "$OK" script --max-instructions 1000 loop.okay
expect "run a module file with main" 0 "1" "$OK" run mod.okay
expect "script refuses a module file" 2 "mod.okay:1:1: this is a module file (\`module m\`): the script runner can't run it; compile it with \`okayscript run <file>\` or \`okayscript build <file>\`" \
  "$OK" script mod.okay
# Design note 117: every mistake of a run with a "did you mean"; warnings do not change the exit code (check, build and
# run), --warnings-as-errors makes them stop the build, --no-warnings prints none.
printf 'function Add(int count) -> int {\n    return coutn + 1\n}\nbool b = 5\nprint(Add(1))\n' > "$W/two.okay"
printf 'int spare = 3\nprint("ran")\n' > "$W/warn.okay"
expect "check: two mistakes and a suggestion" 2 "two.okay:2:12: error OS2001: unknown name \`coutn\`
        return coutn + 1
               ^
    did you mean \`count\`?
two.okay:4:10: error OS2002: expected bool, found int
    bool b = 5
             ^
two.okay:1:18: warning OS3002: the parameter \`count\` is never used (name it \`_count\` if that is meant)
    function Add(int count) -> int {
                     ^" "$OK" check two.okay
warning="warn.okay:1:5: warning OS3001: the variable \`spare\` is never used (remove it, or name it \`_spare\`)
    int spare = 3
        ^"
expect "check: a warning is not a mistake" 0 "$warning" "$OK" check warn.okay
expect "run: the warning, then the program" 0 "$warning
ran" "$OK" run warn.okay
expect "build: a warning still builds" 0 "$warning" "$OK" build warn.okay -o warned
expect "the program built with a warning" 0 "ran" "$W/warned"
expect "check --no-warnings" 0 "" "$OK" check --no-warnings warn.okay
expect "check --warnings-as-errors" 2 "$warning
okayscript: 1 warning, and --warnings-as-errors makes a warning stop the build" "$OK" check --warnings-as-errors warn.okay
rm -f "$W/strict"
expect "build --warnings-as-errors writes nothing" 2 "$warning
okayscript: 1 warning, and --warnings-as-errors makes a warning stop the build" "$OK" build --warnings-as-errors warn.okay -o strict
if [[ ! -e "$W/strict" ]]; then pass=$((pass + 1)); else echo "FAIL commands: --warnings-as-errors wrote an executable"; fail=$((fail + 1)); fi
help="$("$OK" --help)"
if [[ "$help" == *"  script <file.okay>"* && "$help" == *"needs no \`main\` and no \`module\`"* ]]; then pass=$((pass + 1)); else
  echo "FAIL commands --help: $help"; fail=$((fail + 1)); fi
# (the upgraded file keeps `import okay.math`, which nothing names once WrappingAdd is `+%`: a warning, OS3003, on
# standard error since design note 117; the program's own output is what is compared)
# migrate (okayscript/src/Migrate.cpp): an old module file is upgraded, checked by this compiler, and then runs; a
# second run changes nothing; a module whose upgrade the compiler would refuse is left as it is.
mkdir -p "$W/mig" "$W/migbad"
printf 'module m\nimport std.math\ni64 Twice(i64 x) { return x * 2 }\nvoid main() {\n    print(Twice(math.WrappingAdd(1, 2)))\n}\n' > "$W/mig/m.okay"
out="$(cd "$W" && "$OK" migrate mig --apply 2>&1)"
rc=$?
if [[ "$rc" == 0 && "$out" == *"the native compiler checks the result"* && "$(cd "$W/mig" && "$OK" run m.okay 2>/dev/null)" == "6" &&
      "$(cd "$W" && "$OK" migrate mig --check 2>&1)" == *"0 to upgrade"* ]]; then pass=$((pass + 1)); else
  echo "FAIL commands migrate: exit $rc: $out"; fail=$((fail + 1)); fi
printf 'module m\ni64 F() { return undefined_name }\n' > "$W/migbad/m.okay"
out="$(cd "$W" && "$OK" migrate migbad 2>&1)"
if [[ "$out" == *"does not accept it before or after"* ]]; then pass=$((pass + 1)); else
  echo "FAIL commands migrate (a module the compiler refuses before and after): $out"; fail=$((fail + 1)); fi
# migrate step 9 (visibility, design note 75): members used outside their type get `public` where this compiler's list
# says; the program then runs, a second run changes nothing, and the script's --visibility step writes the same text.
mkdir -p "$W/migvis"
printf 'module shapes\npublic struct Point {\n    long x\n    long y\n    internal long z\n    constructor(long a, long b) { x = a; y = b; z = 0 }\n    function Sum() -> long { return x + y }\n}\n' > "$W/migvis/shapes.okay"
printf 'module app\nimport shapes\nfunction main() -> int {\n    shapes.Point p = shapes.Point(1, 2)\n    return (p.x + p.Sum() + p.z) as int\n}\n' > "$W/migvis/main.okay"
cp -r "$W/migvis" "$W/migvis_py"
out="$(cd "$W" && "$OK" migrate migvis --apply 2>&1)"
rc=$?
python3 -I "$(dirname "$0")/../../../scripts/okayscript_migrate_types.py" --visibility --okayscript "$OK" "$W/migvis_py/main.okay" > /dev/null 2>&1
(cd "$W/migvis" && "$OK" run main.okay > /dev/null 2>&1)
ran=$?
if [[ "$rc" == 0 && "$ran" == 4 && "$(cat "$W/migvis/shapes.okay")" == *"    public long x"*"    long y"*"    public long z"*"    public constructor"*"    public function Sum"* &&
      "$(cd "$W" && "$OK" migrate migvis --check 2>&1)" == *"0 to upgrade"* ]] &&
   cmp -s "$W/migvis/shapes.okay" "$W/migvis_py/shapes.okay"; then pass=$((pass + 1)); else
  echo "FAIL commands migrate visibility: exit $rc, run $ran: $out"; fail=$((fail + 1)); fi
out="$(cd "$W" && "$OK" migrate migvis_py --no-visibility --check 2>&1)"
if [[ "$out" == *"0 to upgrade"* ]]; then pass=$((pass + 1)); else
  echo "FAIL commands migrate --no-visibility: $out"; fail=$((fail + 1)); fi
"$OK" > /dev/null 2>&1
rc=$?
if [[ "$rc" == 64 ]]; then pass=$((pass + 1)); else echo "FAIL commands: no arguments gave exit $rc (want 64)"; fail=$((fail + 1)); fi
echo "okayscript commands: $pass passed, $fail failed"
(( fail == 0 ))

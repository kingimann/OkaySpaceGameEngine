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
# Design note 191: `return n` at the top level is the exit code on both sides (the VM ended with 0), a bare `return` 0.
printf 'print("a")\nif (true) {\n    return 3\n}\nprint("b")\n' > "$W/exit.okay"
printf 'print("a")\nreturn\n' > "$W/exit0.okay"
expect "run: return n is the exit code" 3 "a" "$OK" run exit.okay
expect "script: return n is the exit code" 3 "a" "$OK" script exit.okay
expect "run: a bare return" 0 "a" "$OK" run exit0.okay
expect "script: a bare return" 0 "a" "$OK" script exit0.okay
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
# Step 13: --report json, one JSON object per mistake and warning (for editors and tools); any other format is refused
expect "check --report json" 2 '{"file":"two.okay","line":2,"column":12,"severity":"error","code":"OS2001","message":"unknown name `coutn`","note":"did you mean `count`?","replace":"coutn","with":"count"}
{"file":"two.okay","line":4,"column":10,"severity":"error","code":"OS2002","message":"expected bool, found int"}
{"file":"two.okay","line":1,"column":18,"severity":"warning","code":"OS3002","message":"the parameter `count` is never used (name it `_count` if that is meant)"}' "$OK" check --report json two.okay
expect "check --report json --warnings-as-errors" 2 '{"file":"warn.okay","line":1,"column":5,"severity":"warning","code":"OS3001","message":"the variable `spare` is never used (remove it, or name it `_spare`)"}' \
  "$OK" check --report json --warnings-as-errors warn.okay
if "$OK" check --report xml "$W/two.okay" > /dev/null 2>&1; then echo "FAIL commands: --report xml was taken"; fail=$((fail + 1))
elif [[ "$("$OK" check --report xml "$W/two.okay" 2>&1 | head -n 1)" == "okayscript: --report takes \`json\`" ]]; then
  pass=$((pass + 1)); else echo "FAIL commands: --report xml: wrong message"; fail=$((fail + 1)); fi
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
# okay.io's Reader of standard input (2026-12-05) on every target: lines with "\r\n" and "\n" ends and a last line
# without one, piped in (the run/ programs cannot give a program standard input). linux-arm64 runs in the simulator
# beside this okayscript (arm64_run), windows-x64 with the kernel32 stand-ins.
printf 'module stdin_lines\nimport okay.io\nfunction main() {\n    io.Reader r = io.Stdin()\n    string line = string("")\n    long n = 0\n    while (r.ReadLine(ref line) catch false) {\n        n++\n        print($"{n}: [{line.AsStr()}]")\n    }\n}\n' > "$W/stdin_lines.okay"
ARM64RUN="$(dirname "$OK")/arm64_run"
lines=$'1: [first]\n2: []\n3: [third line]\n4: [last]'
# io.Stdin().ReadAll and io.PrintError (design note 118): all of standard input at once, and a line on standard error
# only (the second expect keeps standard error alone).
cat > "$W/stdin_all.okay" <<'OKAY'
module stdin_all
import okay.io

function main() {
    io.Reader r = io.Stdin()
    string all = string("")
    unsigned long n = r.ReadAll(ref all) catch 0
    print($"read {n} bytes")
    io.PrintError($"error line, {all.Length()}")
    io.PrintError(42)
}
OKAY
# Standard input with nothing in it, and closed: no line and no bytes, then IoError NotOpen (read(2) EBADF; ReadFile
# on a handle that is not there). The simulator gives its programs an empty input for a closed one, so the closed case
# is not run there.
cat > "$W/stdin_edge.okay" <<'OKAY'
module stdin_edge
import okay.io
import okay.os

function main() {
    io.Reader r = io.Stdin()
    string line = string("")
    try {
        bool got = try r.ReadLine(ref line)
        print($"line: {got}")
        string all = string("")
        unsigned long n = try r.ReadAll(ref all)
        print($"rest: {n}")
    } catch (os.IoError e) {
        print($"error: {e}")
    }
}
OKAY
for t in linux-x64 linux-arm64 windows-x64; do
  flags=(--target "$t")
  [[ "$t" == windows-x64 ]] && flags+=(--windows-stand-ins)
  run=("$W/stdin_$t")
  [[ "$t" == linux-arm64 ]] && run=("$ARM64RUN" "$W/stdin_$t")
  [[ "$t" == linux-arm64 && ! -x "$ARM64RUN" ]] && continue
  expect "build the stdin reader ($t)" 0 "" "$OK" build stdin_lines.okay "${flags[@]}" -o "stdin_$t"
  expect "io.Stdin lines ($t)" 0 "$lines" bash -c 'printf "first\r\n\nthird line\nlast" | "$@"' _ "${run[@]}"
  run2=("$W/stdin_all_$t")
  [[ "$t" == linux-arm64 ]] && run2=("$ARM64RUN" "$W/stdin_all_$t")
  expect "build the stdin_all program ($t)" 0 "" "$OK" build stdin_all.okay "${flags[@]}" -o "stdin_all_$t"
  expect "io.Stdin ReadAll ($t)" 0 "read 27 bytes" bash -c 'printf "first\r\n\nthird line\nlast\n\n\n\n" | "$@" 2>/dev/null' _ "${run2[@]}"
  expect "io.PrintError ($t)" 0 $'error line, 27\n42' bash -c 'printf "first\r\n\nthird line\nlast\n\n\n\n" | "$@" 2>&1 >/dev/null' _ "${run2[@]}"
  run3=("$W/stdin_edge_$t")
  [[ "$t" == linux-arm64 ]] && run3=("$ARM64RUN" "$W/stdin_edge_$t")
  expect "build the stdin_edge program ($t)" 0 "" "$OK" build stdin_edge.okay "${flags[@]}" -o "stdin_edge_$t"
  expect "io.Stdin empty ($t)" 0 $'line: false\nrest: 0' bash -c '"$@" < /dev/null' _ "${run3[@]}"
  [[ "$t" != linux-arm64 ]] && expect "io.Stdin closed ($t)" 0 "error: NotOpen" bash -c '"$@" <&-' _ "${run3[@]}"
done
echo "okayscript commands: $pass passed, $fail failed"
(( fail == 0 ))

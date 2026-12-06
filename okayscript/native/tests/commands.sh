#!/usr/bin/env bash
# The `okayscript` commands (design note 65): the command, not the file, says how a file runs.
#   commands.sh <okayscript>
# build, run and check compile natively; script (and the bare `okayscript file.okay`) runs the script VM, with its
# limits and arguments passed on unchanged; a program file needs no `main` and no `module`. The same text gives the
# native answer with run (7 / 2 is 3: integer division) and the VM's with script (3.5). Expected values worked out by
# hand. Our own code.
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
expect "check a program file" 0 "" "$OK" check hello.okay
expect "check a mistake" 2 "bad.okay:3:12: error OS2112: \`x\` is a variable of the program's top-level code; a function cannot use it: pass it as a parameter, or make it a \`const\`
        return x
               ^" "$OK" check bad.okay
expect "run: native integer division" 0 "3" "$OK" run div.okay
expect "script: the VM" 0 "3.5" "$OK" script div.okay
expect "no command: the VM, as script" 0 "3.5" "$OK" div.okay
expect "script passes the arguments" 0 "[x, y]" "$OK" script args.okay x y
expect "script passes the limits" 1 "loop.okay:2:16: the script ran out of its instruction budget and was stopped (an endless loop?)" \
  "$OK" script --max-instructions 1000 loop.okay
expect "run a module file with main" 0 "1" "$OK" run mod.okay
expect "script refuses a module file" 2 "mod.okay:1:1: this is a module file (\`module m\`): the script runner can't run it; compile it with \`okayscript run <file>\` or \`okayscript build <file>\`" \
  "$OK" script mod.okay
help="$("$OK" --help)"
if [[ "$help" == *"  script <file.okay>"* && "$help" == *"needs no \`main\` and no \`module\`"* ]]; then pass=$((pass + 1)); else
  echo "FAIL commands --help: $help"; fail=$((fail + 1)); fi
# migrate (okayscript/src/Migrate.cpp): an old module file is upgraded, checked by this compiler, and then runs; a
# second run changes nothing; a module whose upgrade the compiler would refuse is left as it is.
mkdir -p "$W/mig" "$W/migbad"
printf 'module m\nimport std.math\ni64 Twice(i64 x) { return x * 2 }\nvoid main() {\n    print(Twice(math.WrappingAdd(1, 2)))\n}\n' > "$W/mig/m.okay"
out="$(cd "$W" && "$OK" migrate mig --apply 2>&1)"
rc=$?
if [[ "$rc" == 0 && "$out" == *"the native compiler checks the result"* && "$(cd "$W/mig" && "$OK" run m.okay 2>&1)" == "6" &&
      "$(cd "$W" && "$OK" migrate mig --check 2>&1)" == *"0 to upgrade"* ]]; then pass=$((pass + 1)); else
  echo "FAIL commands migrate: exit $rc: $out"; fail=$((fail + 1)); fi
printf 'module m\ni64 F() { return undefined_name }\n' > "$W/migbad/m.okay"
out="$(cd "$W" && "$OK" migrate migbad 2>&1)"
if [[ "$out" == *"does not accept it before or after"* ]]; then pass=$((pass + 1)); else
  echo "FAIL commands migrate (a module the compiler refuses before and after): $out"; fail=$((fail + 1)); fi
"$OK" > /dev/null 2>&1
rc=$?
if [[ "$rc" == 64 ]]; then pass=$((pass + 1)); else echo "FAIL commands: no arguments gave exit $rc (want 64)"; fail=$((fail + 1)); fi
# okay.io's Reader of standard input (2026-12-05) on every target: lines with "\r\n" and "\n" ends and a last line
# without one, piped in (the run/ programs cannot give a program standard input). linux-arm64 runs in the simulator
# beside this okayscript (arm64_run), windows-x64 with the kernel32 stand-ins.
printf 'module stdin_lines\nimport okay.io\nfunction main() {\n    io.Reader r = io.Stdin()\n    string line = string("")\n    long n = 0\n    while (r.ReadLine(ref line) catch false) {\n        n++\n        print($"{n}: [{line.AsStr()}]")\n    }\n}\n' > "$W/stdin_lines.okay"
ARM64RUN="$(dirname "$OK")/arm64_run"
lines=$'1: [first]\n2: []\n3: [third line]\n4: [last]'
for t in linux-x64 linux-arm64 windows-x64; do
  flags=(--target "$t")
  [[ "$t" == windows-x64 ]] && flags+=(--windows-stand-ins)
  run=("$W/stdin_$t")
  [[ "$t" == linux-arm64 ]] && run=("$ARM64RUN" "$W/stdin_$t")
  [[ "$t" == linux-arm64 && ! -x "$ARM64RUN" ]] && continue
  expect "build the stdin reader ($t)" 0 "" "$OK" build stdin_lines.okay "${flags[@]}" -o "stdin_$t"
  expect "io.Stdin lines ($t)" 0 "$lines" bash -c 'printf "first\r\n\nthird line\nlast" | "$@"' _ "${run[@]}"
done
echo "okayscript commands: $pass passed, $fail failed"
(( fail == 0 ))

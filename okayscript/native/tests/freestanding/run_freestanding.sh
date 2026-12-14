#!/usr/bin/env bash
# --freestanding builds (design note 123): programs with no operating system layer.
#   bash tests/freestanding/run_freestanding.sh <okayscript> <arm64_run>
# 1. kernel.okay as an executable that starts at Start, for linux-x64 and linux-arm64, and hosted.okay (which imports
#    it) as an object for each: check_freestanding.py finds no system call instruction in their code, no interpreter or
#    dynamic section, the freestanding start code at the entry point, and no symbol the objects need from outside but
#    the host's two (on x86-64 with the build's own listing, --asm, to tell where instructions start); the listing has
#    no `syscall` or `sysenter` either.
#    An ordinary object (print) built for each target must fail that check, naming a system call.
# 2. The linux-arm64 executable runs in the AArch64 simulator until the step limit (it never ends by itself): it makes
#    no system call, and what it wrote to its "device" (memory the simulator maps) is its result, 3438 (worked out in
#    kernel.okay), then what its panic handler saw of a failed bounds check.
# 3. The linux-x64 object is linked into host.cpp and run: the results, and a failed bounds check that reaches the
#    program's own panic handler (host_panic, which ends the process).
# Prints "freestanding: N checks" and exits 1 on a failure. Our own code.
set -uo pipefail
OK="$1"
ARM="$2"
HERE="$(cd "$(dirname "$0")" && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
fail=0
checks=0
ok() { checks=$((checks + 1)); }
bad() { echo "FAIL freestanding: $*"; fail=1; }

for t in linux-x64 linux-arm64; do
  for kind in kernel hosted; do
    out="$tmp/$kind.$t"
    opts=(--entry Start)
    allow=()
    if [[ "$kind" == hosted ]]; then out="$out.o"; opts=(--emit obj); allow=(host_report host_panic); fi
    listing=()
    if [[ "$t" == linux-x64 ]]; then  # the same build's listing: where each instruction starts (check_freestanding.py)
      "$OK" build "$HERE/$kind.okay" --freestanding "${opts[@]}" --asm -o /dev/null > "$tmp/$kind.asm" 2>&1
      listing=(--listing "$tmp/$kind.asm")
      if grep -qwE "syscall|sysenter" "$tmp/$kind.asm" || ! grep -q "ret" "$tmp/$kind.asm"; then
        bad "the x86-64 listing of $kind: $(grep -wE "syscall|sysenter" "$tmp/$kind.asm" | head -n 3)"
      else ok; fi
    fi
    if "$OK" build "$HERE/$kind.okay" --freestanding "${opts[@]}" --target "$t" -o "$out" 2> "$tmp/err"; then
      python3 -I "$HERE/check_freestanding.py" "$out" "${listing[@]}" "${allow[@]}" > "$tmp/out" && ok || bad "$(cat "$tmp/out")"
    else
      bad "$kind.okay for $t: $(cat "$tmp/err")"
    fi
  done
done

# the check itself finds system calls: hosted.okay's code built as an ordinary object (print, the heap)
for t in linux-x64 linux-arm64; do
  printf 'module plain\nexport "C" function shown(long a) -> long {\n    print(a)\n    return a\n}\n' > "$tmp/plain.okay"
  "$OK" build "$tmp/plain.okay" --emit obj --target "$t" -o "$tmp/plain.o" 2> "$tmp/err" || bad "plain.okay: $(cat "$tmp/err")"
  listing=()
  if [[ "$t" == linux-x64 ]]; then
    "$OK" build "$tmp/plain.okay" --emit obj --asm -o /dev/null > "$tmp/plain.asm" 2>&1
    listing=(--listing "$tmp/plain.asm")
  fi
  if python3 -I "$HERE/check_freestanding.py" "$tmp/plain.o" "${listing[@]}" > "$tmp/out"; then
    bad "an ordinary $t object passed the check"
  elif grep -qE ": (syscall|svc #0)$" "$tmp/out"; then ok; else bad "plain $t: $(head -n 2 "$tmp/out")"; fi
done

# 2. in the simulator
if [[ -f "$tmp/kernel.linux-arm64" ]]; then
  OKAY_ARM64_MAX_STEPS=2000000 OKAY_ARM64_NO_SYSCALLS=1 OKAY_ARM64_DEVICE=9000000:6 \
    "$ARM" "$tmp/kernel.linux-arm64" > "$tmp/simout" 2> "$tmp/simerr"
  code=$?
  # result 3438, no panic yet, then the failed check of kernel.okay:60:17 reaches the handler once
  want="$(printf 'arm64_run: 0 system calls\ndevice[0] = 3438\ndevice[1] = 0\ndevice[2] = 1\ndevice[3] = 60\ndevice[4] = 17\ndevice[5] = 19')"
  got="$(grep -v '^arm64_run: step limit' "$tmp/simerr")"
  if [[ "$code" == 125 && "$got" == "$want" && ! -s "$tmp/simout" ]]; then ok; else bad "simulator: exit $code, $(tr '\n' '|' < "$tmp/simerr")"; fi
fi

# 3. the object in a C++ program
CXX="${CXX:-g++}"
if [[ -f "$tmp/hosted.linux-x64.o" ]] && command -v "$CXX" > /dev/null; then
  if "$CXX" -o "$tmp/host" "$HERE/host.cpp" "$tmp/hosted.linux-x64.o" 2> "$tmp/err"; then
    "$tmp/host" > "$tmp/hostout" 2>&1
    code=$?
    if [[ "$code" == 0 ]] && diff -q "$tmp/hostout" "$HERE/host.out" > /dev/null; then ok
    else bad "host program: exit $code, $(diff "$tmp/hostout" "$HERE/host.out" | tr '\n' '|')"; fi
  else
    bad "linking host.cpp: $(head -n 5 "$tmp/err")"
  fi
fi
echo "freestanding: $checks checks"
exit $fail

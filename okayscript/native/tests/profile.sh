#!/usr/bin/env bash
# Profile-guided builds and whole-program removal (design note P).
#   profile.sh <okayscript> [<arm64_run>]
# Checked: a profile round trip (the instrumented program writes its profile, a --profile-use build reads it); the
# program's output is the same with and without the profile, on linux-x64, on windows-x64 through the kernel32
# stand-ins and on linux-arm64 in the simulator; a stale profile (the source changed), a damaged one and a missing one
# are each reported and ignored, and the output is still right; --release leaves out a function nothing calls, keeps
# an `export "C"` function in an object, and keeps everything in a debug build. Expected values worked out by hand
# (the sums below) or by the build without a profile. Our own code.
set -u
OK="${1:-$(dirname "$0")/../build/okayscript}"
OK="$(cd "$(dirname "$OK")" && pwd)/$(basename "$OK")"
A64="${2:-$(dirname "$0")/../build/arm64_run}"
[[ -x "$A64" ]] && A64="$(cd "$(dirname "$A64")" && pwd)/$(basename "$A64")"
W="$(mktemp -d)"
trap 'rm -rf "$W"' EXIT
cd "$W" || exit 1
pass=0
fail=0
ok() { pass=$((pass + 1)); }
bad() { echo "FAIL profile: $*"; fail=$((fail + 1)); }
# same <name> <want> <got>
same() { if [[ "$2" == "$3" ]]; then ok; else bad "$1: got '$3', want '$2'"; fi; }

# Classify: i % 7 == 0 gives 3 (14286 of 0..99999), other even i give 1 (42857), other odd i 2 (42857): 42857 +
# 85714 + 42858 = 171429. The branch that never runs calls a function nothing else calls.
cat > p.okay <<'EOF'
function Classify(long x) -> long {
    if (x % 7 == 0) {
        return 3
    }
    if (x % 2 == 0) {
        return 1
    }
    return 2
}
function Rare(long x) -> long {
    return x * 31 + 7
}
long total = 0
for (long i = 0; i < 100000; i++) {
    total = total + Classify(i)
    if (i < 0) {
        total = total + Rare(i)
    }
}
print(total)
EOF
want=171429
# the same program with Classify changed (i % 5 instead of i % 7): 20000 * 3 + 40000 * 1 + 40000 * 2 = 180000. The
# same file name (the module's name is the file's), in another folder.
mkdir -p changed
sed 's/x % 7/x % 5/' p.okay > changed/p.okay
wantq=180000

"$OK" build --release p.okay -o plain > /dev/null 2>&1 || bad "plain build"
same "without a profile" "$want" "$(./plain)"
"$OK" build --release --profile-generate=p.profile p.okay -o gen > gen.err 2>&1 || bad "--profile-generate build: $(cat gen.err)"
same "the instrumented program" "$want" "$(./gen)"
if [[ -f p.profile && "$(head -c 10 p.profile)" == "okayprof 1" ]]; then ok; else bad "the run wrote no profile"; fi
# a block that ran 100000 times is counted: the loop's test ran 100001 times, Classify's entry 100000 times
if python3 -I - p.profile <<'EOF'
import struct, sys
b = open(sys.argv[1], "rb").read()
off = int(b[11:21])
n = (len(b) - off) // 8
c = struct.unpack("<%dq" % n, b[off:])
sys.exit(0 if 100000 in c and 100001 in c else 1)
EOF
then ok; else bad "the profile has no count of 100000 and 100001"; fi
"$OK" build --release --profile-use p.profile p.okay -o use > use.err 2>&1 || bad "--profile-use build"
same "--profile-use: no warning" "" "$(cat use.err)"
same "with the profile" "$want" "$(./use)"
# the default file name: the program's with .profile added
"$OK" build --release --profile-generate p.okay -o gen2 > /dev/null 2>&1 && ./gen2 > /dev/null
if [[ -f gen2.profile ]]; then ok; else bad "no gen2.profile (the default name)"; fi

# a stale profile: changed/p.okay's Classify is not the one the profile counted
"$OK" build --release --profile-use p.profile changed/p.okay -o stale > stale.err 2>&1 || bad "stale build failed"
if grep -q "changed since the training run" stale.err && grep -q "p.Classify" stale.err; then ok; else
  bad "stale profile not reported: $(cat stale.err)"; fi
same "with a stale profile" "$wantq" "$(./stale)"
# a damaged profile and a missing one
head -c 40 p.profile > cut.profile
"$OK" build --release --profile-use cut.profile p.okay -o cut > cut.err 2>&1 || bad "damaged profile: build failed"
if grep -q "is not used" cut.err; then ok; else bad "damaged profile not reported: $(cat cut.err)"; fi
same "with a damaged profile" "$want" "$(./cut)"
"$OK" build --release --profile-use nothing.profile p.okay -o none > none.err 2>&1 || bad "missing profile: build failed"
if grep -q "is not used" none.err; then ok; else bad "missing profile not reported: $(cat none.err)"; fi
same "with a missing profile" "$want" "$(./none)"
# --profile-generate needs a program
"$OK" build --emit obj --profile-generate p.okay -o p.o > /dev/null 2>&1
same "--profile-generate with --emit obj is refused" 64 "$?"

# windows-x64 through the kernel32 stand-ins: CreateFileW, WriteFile, CloseHandle write the profile
"$OK" build --release --target windows-x64 --windows-stand-ins --profile-generate=w.profile p.okay -o wgen > w.err 2>&1 ||
  bad "windows-x64 --profile-generate: $(cat w.err)"
same "windows-x64 instrumented" "$want" "$(./wgen)"
if [[ -f w.profile && "$(head -c 10 w.profile)" == "okayprof 1" ]]; then ok; else bad "windows-x64: no profile written"; fi
"$OK" build --release --target windows-x64 --windows-stand-ins --profile-use w.profile p.okay -o wuse > wuse.err 2>&1 ||
  bad "windows-x64 --profile-use"
same "windows-x64 --profile-use: no warning" "" "$(cat wuse.err)"
same "windows-x64 with the profile" "$want" "$(./wuse)"

# linux-arm64 in the simulator: it has no files, so the instrumented program cannot write its profile (the writer
# gives up quietly); the program's own functions have the same IR on every target, so linux-x64's profile is used
if [[ -x "$A64" ]]; then
  "$OK" build --release --target linux-arm64 --profile-generate=a.profile p.okay -o agen > /dev/null 2>&1 || bad "arm64 generate"
  same "linux-arm64 instrumented" "$want" "$("$A64" agen)"
  "$OK" build --release --target linux-arm64 --profile-use p.profile p.okay -o ause > /dev/null 2>&1 || bad "arm64 use"
  same "linux-arm64 with the profile" "$want" "$("$A64" ause)"
else
  echo "profile: linux-arm64 left out (no arm64_run)"
fi

# whole-program removal: Rare is inlined or never called in --release, so it is gone; a debug build keeps it
cat > r.okay <<'EOF'
function UnusedHelperZq(long x) -> long {
    return x * 3
}
print(5)
EOF
"$OK" build --release r.okay -o rrel > /dev/null 2>&1
"$OK" build r.okay -o rdbg > /dev/null 2>&1
same "the --release program" "5" "$(./rrel)"
if grep -q UnusedHelperZq rrel; then bad "--release kept a function nothing calls"; else ok; fi
if grep -q UnusedHelperZq rdbg; then ok; else bad "a debug build lost a function"; fi
# an object keeps its `export "C"` functions, even ones it never calls itself
cat > lib.okay <<'EOF'
module lib

export "C" function okay_exported_zq(long x) -> long {
    return x + 1
}
function InternalUnusedZq(long x) -> long {
    return x * 7
}
EOF
"$OK" build --release --emit obj lib.okay -o lib.o > lib.err 2>&1 || bad "object build: $(cat lib.err)"
if grep -q okay_exported_zq lib.o; then ok; else bad "--release removed an exported function"; fi
if grep -q InternalUnusedZq lib.o; then bad "--release kept an unexported function nothing calls in an object"; else ok; fi
# a windows-x64 object: each `export "C"` entry calls its body (__okay_cbody.<name>, local), which must stay
"$OK" build --release --target windows-x64 --emit obj --ir lib.okay -o lib.obj > lib.ir 2> lib.err || bad "windows object: $(cat lib.err)"
if grep -q "^func __okay_cbody.okay_exported_zq" lib.ir; then ok; else bad "--release removed a windows-x64 export's body"; fi
echo "okayscript profile: $pass passed, $fail failed"
[[ "$fail" == 0 ]]

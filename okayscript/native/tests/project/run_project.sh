#!/usr/bin/env bash
# Projects, templates, benchmarks, packages and the REPL (src/Project.cpp, src/Test.cpp's bench mode, okay.bench;
# docs/design/okayscript_workflow.md):
#   bash tests/project/run_project.sh <okayscript>
#  1. `new`: --list; every template is made, its tests pass and it builds; cli and website run; the server answers
#     two requests over TCP and the game server sends its state over UDP (both with bash's /dev/tcp and /dev/udp);
#     the embedded project builds a freestanding ELF and `run` refuses it; a waiting template, a bad name, an unknown
#     template and a folder that is not empty are refused.
#  2. `bench`: the library's benchmark runs and reports a time per call; a file outside a project; a failing benchmark.
#  3. `doc` and `pack`: pages in build/doc; the same files always pack to the same bytes; a non-library is refused.
#  4. packages: a path dependency; publish (twice is refused); a registry requirement picks the highest allowed version
#     and the lock keeps it until --update; pre-release versions; a dependency of a dependency; requirements no version meets; an archive
#     that changed since the lock (refused); an archive dependency; `add` leaving okayscript.toml unchanged when the
#     dependency is bad; `remove` (and the lock emptied); an archive naming a file outside its folder (refused).
#  5. `repl`: a session's values, definitions, a mistake it goes on after, exit(n); :reset and :quit.
#  7. workspaces: commands across the members, libraries by name, refusals.
#  6. a library outside the program's folder: OKAYSCRIPT_PATH (folders and name=folder) and [build] library_paths, for
#     the native compiler and the script VM.
# Prints "projects: N passed, M failed" and exits 1 on a failure. Our own code.
set -uo pipefail
OK="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"; [[ -n "${srv:-}" ]] && kill "$srv" 2>/dev/null' EXIT
pass=0
fail=0

ok() { pass=$((pass + 1)); }
bad() {
  echo "FAIL projects $1"
  [[ -n "${2:-}" ]] && echo "$2" | head -20
  fail=$((fail + 1))
}
# run <name> <wanted exit code> <text the output must contain or -> <command...>: in the folder $here (under $tmp)
here=.
run() {
  local name="$1" want="$2" has="$3"
  shift 3
  local out rc
  out="$(cd "$tmp/$here" && "$@" 2>&1)"
  rc=$?
  if [[ "$rc" != "$want" ]]; then bad "$name: exit code $rc, want $want" "$out"; return; fi
  if [[ "$has" != "-" && "$out" != *"$has"* ]]; then bad "$name: the output has no \"$has\"" "$out"; return; fi
  ok
}

cd "$tmp"
run "new --list" 0 "game-server" "$OK" new --list
for t in cli library server game-server website embedded; do
  run "new $t" 0 "made p_${t//-/_}" "$OK" new "$t" "p_${t//-/_}"
  here="p_${t//-/_}"
  run "$t: test" 0 " 0 failed" "$OK" test
  run "$t: build" 0 "built build/" "$OK" build
  here=.
  grep -q "template_project" -r "p_${t//-/_}" && bad "$t: the template's placeholder name is left in a file"
done
here=p_cli
run "cli: run with an argument" 0 "Hello, Ada!" "$OK" run Ada
here=.
here=p_cli
run "cli: the built program" 0 "Hello, world!" ./build/p_cli
here=.
here=p_website
run "website: run writes the pages" 0 "wrote public/index.html" "$OK" run
run "website: the page" 0 "<title>About - p_website</title>" cat public/about.html
here=.
here=p_embedded
run "embedded: a freestanding ELF" 0 "ELF" head -c 4 build/p_embedded
run "embedded: run is refused" 64 "freestanding" "$OK" run
here=.

# the TCP server: two connections, then it stops
(cd p_server && ./build/p_server 0 --count 2 > "$tmp/server.out" 2>&1) &
srv=$!
for _ in $(seq 50); do grep -q "listening on" "$tmp/server.out" 2>/dev/null && break; sleep 0.1; done
port="$(sed -n 's/^listening on 127\.0\.0\.1:\([0-9]*\)$/\1/p' "$tmp/server.out")"
if [[ -z "$port" ]]; then
  bad "server: did not start" "$(cat "$tmp/server.out")"
else
  reply1="$(exec 3<>"/dev/tcp/127.0.0.1/$port"; echo "upper hello" >&3; timeout 5 cat <&3)"
  reply2="$(exec 3<>"/dev/tcp/127.0.0.1/$port"; echo "ping" >&3; timeout 5 cat <&3)"
  [[ "$reply1" == "HELLO" && "$reply2" == "pong" ]] && ok || bad "server: replies" "$reply1 / $reply2"
  wait "$srv" && ok || bad "server: did not stop after two connections"
fi
srv=""

# the UDP game server: join, move, read a state line
(cd p_game_server && ./build/p_game_server 0 --ticks 40 > "$tmp/game.out" 2>&1) &
srv=$!
for _ in $(seq 50); do grep -q "game server on" "$tmp/game.out" 2>/dev/null && break; sleep 0.1; done
port="$(sed -n 's/^game server on 127\.0\.0\.1:\([0-9]*\),.*/\1/p' "$tmp/game.out")"
if [[ -z "$port" ]]; then
  bad "game-server: did not start" "$(cat "$tmp/game.out")"
else
  state="$(exec 3<>"/dev/udp/127.0.0.1/$port"; echo "join ada" >&3; echo "move 1 -1" >&3; timeout 3 head -c 200 <&3 | head -1)"
  [[ "$state" =~ ^tick\ [0-9]+\ ada@1,-1$ ]] && ok || bad "game-server: state line" "$state"
  wait "$srv" && grep -q "stopped after 40 ticks" "$tmp/game.out" && ok || bad "game-server: stop" "$(cat "$tmp/game.out")"
fi
srv=""

run "new: a waiting template" 64 "waits on" "$OK" new desktop d1
run "new: an unknown template" 64 "no template" "$OK" new nothing d2
run "new: a bad name" 64 "project name" "$OK" new cli Bad-Name
run "new: a folder in use" 73 "not empty" "$OK" new cli p_cli

# 2. bench
here=p_library
run "bench: the library's benchmark" 0 "per call" "$OK" bench --time 5 --runs 2
here=.
mkdir -p loose
cat > loose/b.okay <<'EOF'
module b
import okay.bench

@bench
function Adds() {
    long s = 0
    for i in 0..100 {
        s += i
    }
    bench.Keep(s)
}

@bench
function Breaks() {
    List<int> xs = []
    bench.Keep(xs[3] as long)
}
EOF
run "bench: a file outside a project" 1 "bench  Adds" "$OK" bench loose/b.okay --time 5 --runs 1
run "bench: a failing benchmark" 1 "FAIL  Breaks" "$OK" bench loose/b.okay --time 5 --runs 1 --filter Breaks
run "bench: a bad --runs" 64 "whole number" "$OK" bench loose/b.okay --runs 0

# 3. doc and pack
here=p_library
run "doc: pages" 0 "wrote build/doc/p_library.md" "$OK" doc
run "doc: the doc comment" 0 "The mean of the numbers" cat build/doc/p_library.md
here=.
(cd p_library && "$OK" pack -o ../a.tar > /dev/null && "$OK" pack -o ../b.tar > /dev/null && cmp -s ../a.tar ../b.tar) && ok || \
  bad "pack: the same files gave different bytes"
here=p_cli
run "pack: not a library" 64 "only a library" "$OK" pack
here=.

# 4. packages
mkdir reg
here=p_library
run "publish 0.1.0" 0 "published p_library 0.1.0" "$OK" publish --registry ../reg
run "publish again is refused" 73 "never changes" "$OK" publish --registry ../reg
sed -i 's/^version = "0.1.0"/version = "0.2.0"/' p_library/okayscript.toml
run "publish 0.2.0" 0 "published p_library 0.2.0" "$OK" publish --registry ../reg
here=.
"$OK" new cli app > /dev/null
cat > app/src/main.okay <<'EOF'
import p_library

function main() {
    List<double> v = [2.0, 4.0]
    print(p_library.Mean(v))
}
EOF
here=app
run "add --path" 0 "added p_library = { path = \"../p_library\" }" "$OK" add p_library --path ../p_library
run "a path dependency runs" 0 "3.0" "$OK" run
run "the lock names it by its relative path" 0 'source = "path:../p_library"' cat okayscript.lock
here=.
printf '\n[registry]\nfolder = "../reg"\n' >> app/okayscript.toml
here=app
run "add --version ^0.1" 0 'added p_library = "^0.1"' "$OK" add p_library --version "^0.1"
run "the registry's 0.1.0" 0 'version = "0.1.0"' cat okayscript.lock
run "a registry dependency runs" 0 "3.0" "$OK" run
run "the lock has a SHA-256 (libsodium)" 0 'sha256 = "' cat okayscript.lock
grep -Eq '^sha256 = "[0-9a-f]{64}"$' "$tmp/app/okayscript.lock" && ok || bad "the lock's sha256 is not 64 hex digits"
run "add --version >=0.1 keeps the locked 0.1.0" 0 "added" "$OK" add p_library --version ">=0.1"
run "still 0.1.0" 0 'version = "0.1.0"' cat okayscript.lock
run "fetch --update takes 0.2.0" 0 "p_library 0.2.0" "$OK" fetch --update
run "unpacked" 0 "p_library.okay" ls .okayscript/packages/p_library-0.2.0/src
here=.
# pre-release versions (Semantic Versioning 2.0.0): published, never picked by a release requirement, picked when asked
# for, ordered beta.2 < beta.11 < the release
for v in 0.3.0-beta.2 0.3.0-beta.11; do
  sed -i "s/^version = .*/version = \"$v\"/" p_library/okayscript.toml
  here=p_library
  run "publish $v" 0 "published p_library $v" "$OK" publish --registry ../reg
  here=.
done
sed -i 's/^version = .*/version = "1.0.0-01"/' p_library/okayscript.toml
here=p_library
run "a pre-release number with a leading zero is refused" 2 "is not MAJOR.MINOR.PATCH" "$OK" pack
here=app
run "a release requirement skips pre-releases" 0 "p_library 0.2.0" "$OK" fetch --update
run "a pre-release requirement picks the newest beta" 0 'added p_library = ">=0.3.0-beta.1"' "$OK" add p_library --version ">=0.3.0-beta.1"
run "beta.11 is above beta.2" 0 'version = "0.3.0-beta.11"' cat okayscript.lock
here=.
sed -i 's/^version = .*/version = "0.3.0"/' p_library/okayscript.toml
here=p_library
run "publish 0.3.0" 0 "published p_library 0.3.0" "$OK" publish --registry ../reg
here=app
run "the release is above its betas" 0 "p_library 0.3.0 " "$OK" fetch --update
run "back to ^0.2" 0 "added" "$OK" add p_library --version "^0.2"
here=.
sed -i 's/^version = .*/version = "0.2.0"/' p_library/okayscript.toml
# an archive that changed since the lock
cp reg/p_library/p_library-0.2.0.tar saved.tar
printf 'x' >> reg/p_library/p_library-0.2.0.tar
here=app
run "a changed archive is refused" 2 "is not the archive okayscript.lock recorded" "$OK" build
run "it is refused by its SHA-256" 2 ", sha256 " "$OK" build
here=.
cp saved.tar reg/p_library/p_library-0.2.0.tar
# a dependency of a dependency, through the registry; and requirements no version meets
"$OK" new library p_mid > /dev/null
cat > p_mid/src/p_mid.okay <<'EOF'
module p_mid
import p_library

public function Twice(List<double> values) -> double {
    return 2.0 * p_library.Mean(values)
}
EOF
printf 'p_library = "^0.2"\n' >> p_mid/okayscript.toml
here=p_mid
run "a library with a registry dependency publishes" 0 "published p_mid" env OKAYSCRIPT_REGISTRY=../reg "$OK" publish
here=.
cat > app/src/main.okay <<'EOF'
import p_mid

function main() {
    List<double> v = [2.0, 4.0]
    print(p_mid.Twice(v))
}
EOF
here=app
run "add p_mid" 0 "added" "$OK" add p_mid --version "^0.1"
run "a dependency of a dependency" 0 "6.0" "$OK" run
run "the lock lists both" 0 'dependencies = ["p_library"]' cat okayscript.lock
here=.
cp app/okayscript.toml app.toml.saved
here=app
run "requirements no version meets" 2 "no version of package p_library" "$OK" add p_library --version "=0.1.0"
run "add left okayscript.toml as it was" 0 "-" cmp okayscript.toml ../app.toml.saved
here=.
here=app
run "add a library that does not exist" 2 "can't read" "$OK" add nothing_here --path ../nothing_here
run "okayscript.toml still as it was" 0 "-" cmp okayscript.toml ../app.toml.saved
here=.
# an archive dependency
"$OK" new cli app2 > /dev/null
cp saved.tar app2/lib.tar
cat > app2/src/main.okay <<'EOF'
import p_library.stats

function main() {
    List<double> v = [1.0, 2.0]
    print(stats.Sum(v))
}
EOF
here=app2
run "an archive dependency" 0 "added" "$OK" add p_library --archive lib.tar
run "it runs" 0 "3.0" "$OK" run
run "remove" 0 "removed p_library" "$OK" remove p_library
run "the lock is emptied" 1 "-" grep -q "p_library" okayscript.lock
run "remove again" 64 "has no dependency p_library" "$OK" remove p_library
here=.
# an archive that names a file outside its folder
python3 - "$tmp/evil.tar" <<'EOF'
import sys
def header(name, size):
    h = bytearray(512)
    h[0:len(name)] = name.encode()
    for off, width, val in ((100, 8, 0o644), (108, 8, 0), (116, 8, 0), (124, 12, size), (136, 12, 0)):
        h[off:off + width - 1] = format(val, "0%do" % (width - 1)).encode()
    h[156:157] = b"0"
    h[257:263] = b"ustar\0"
    h[263:265] = b"00"
    h[148:156] = b" " * 8
    h[148:154] = format(sum(h), "06o").encode()
    h[154] = 0
    return bytes(h)
manifest = b'[project]\nname = "evil"\nversion = "1.0.0"\nkind = "library"\n'
out = header("okayscript.toml", len(manifest)) + manifest + b"\0" * (512 - len(manifest))
out += header("../outside.txt", 2) + b"hi" + b"\0" * 510 + b"\0" * 1024
open(sys.argv[1], "wb").write(out)
EOF
"$OK" new cli app3 > /dev/null
here=app3
run "an archive naming ../ is refused" 2 "outside its folder" "$OK" add evil --archive ../evil.tar
here=.
[[ -e "$tmp/outside.txt" || -e "$tmp/app3/.okayscript/outside.txt" ]] && bad "the ../ file was written"

# 5. repl: values printed, definitions kept, a mistake reported and the session going on, a block over lines, exit(n)
got="$(printf 'var x = 6 * 7\nx + 1\n"hi"\nfunction Twice(int n) -> int {\n    return n * 2\n}\nTwice(x)\nnope\nprint("still here")\nexit(3)\nprint("not reached")\n' | "$OK" repl 2>&1)"
rc=$?
want="$(printf '43\n"hi"\n84\nerror: unknown name `nope`: nothing called that is declared here (declare it first, such as `var nope = 0`)\nstill here')"
[[ "$rc" == 3 && "$got" == "$want" ]] && ok || bad "repl: a session (exit code $rc)" "$got"
got="$(printf ':reset\nimport okay.math\nmath.Sqrt(16.0)\n:quit\n1\n' | "$OK" repl 2>&1)"
[[ "$got" == "4.0" ]] && ok || bad "repl: import, :reset, :quit" "$got"
here=.
run "repl: a file is refused" 64 "takes no file" "$OK" script --repl x.okay

# 6. libraries outside the program's folder (a game's server/lib shared by its programs): OKAYSCRIPT_PATH and
#    [build] library_paths, for the native compiler and the script VM
mkdir -p shared/lib shared/vmlib game/server
cat > shared/lib/mathy.okay <<'EOF'
module mathy

public function Triple(long x) -> long {
    return 3 * x
}
EOF
cat > game/server/main.okay <<'EOF'
import mathy

function main() {
    print(mathy.Triple(14))
}
EOF
cat > shared/vmlib/util.okay <<'EOF'
function Shout(text) {
    return text + "!"
}
EOF
cat > game/server/tool.okay <<'EOF'
import "util.okay" as util
print(util.Shout("shared"))
EOF
cat > game/server/tool2.okay <<'EOF'
import "vmlib/util.okay" as u
print(u.Shout("named"))
EOF
here=.
run "native: a library outside the folder is not found without a path" 2 "cannot find module \`mathy\`" "$OK" run game/server/main.okay
run "native: OKAYSCRIPT_PATH" 0 "42" env "OKAYSCRIPT_PATH=$tmp/shared/lib" "$OK" run game/server/main.okay
run "native: OKAYSCRIPT_PATH name=folder" 0 "42" env "OKAYSCRIPT_PATH=mathy=$tmp/shared/lib" "$OK" run game/server/main.okay
run "vm: a library outside the folder is not found without a path" 1 "can't read" "$OK" script game/server/tool.okay
run "vm: OKAYSCRIPT_PATH" 0 "shared!" env "OKAYSCRIPT_PATH=$tmp/shared/vmlib" "$OK" script game/server/tool.okay
run "vm: OKAYSCRIPT_PATH name=folder" 0 "named!" env "OKAYSCRIPT_PATH=vmlib=$tmp/shared/vmlib" "$OK" script game/server/tool2.okay
printf '[project]\nname = "game"\nkind = "server"\nmain = "server/main.okay"\n\n[build]\nlibrary_paths = ["../shared/lib", "../shared/vmlib"]\n' > game/okayscript.toml
here=game
run "project: library_paths, native run" 0 "42" "$OK" run
run "project: library_paths, the VM" 0 "shared!" "$OK" script server/tool.okay
here=.
printf '[project]\nname = "game2"\n\n[build]\nlibrary_paths = ["nowhere"]\n' > game/okayscript.toml
here=game
run "project: a library path that is not a folder" 2 "is not a folder" "$OK" run server/main.okay
here=.

# 7. a workspace: a root okayscript.toml listing member projects; commands at the root run in each member; a member
#    imports the workspace's libraries by name
mkdir ws
here=ws
run "workspace: a library member" 0 "made" "$OK" new library wslib --path server/lib
run "workspace: a server member" 0 "made" "$OK" new server wsserver --path server/app
run "workspace: a tool member" 0 "made" "$OK" new cli wstool --path tools
here=.
printf '[workspace]\nmembers = ["server/lib", "server/app", "tools"]\n' > ws/okayscript.toml
cat > ws/tools/src/main.okay <<'EOF'
import wslib

function main() {
    List<double> v = [1.0, 5.0]
    print(wslib.Mean(v))
}
EOF
here=ws
run "workspace: test runs every member" 0 "workspace: 3 members, 0 failed" "$OK" test
run "workspace: build runs every member" 0 "built build/wstool" "$OK" build
run "workspace: run at the root is refused" 64 "run a program inside its member" "$OK" run
run "workspace: add at the root is refused" 64 "inside the member" "$OK" add x --path y
here=ws/tools
run "workspace: a member imports a workspace library by name" 0 "3.0" "$OK" run
here=.
printf '[workspace]\nmembers = ["server/lib", "nowhere"]\n' > ws/okayscript.toml
here=ws
run "workspace: a member that is not a project" 2 "is not a folder with an okayscript.toml" "$OK" test
here=.

echo "projects: $pass passed, $fail failed"
[[ $fail == 0 ]]

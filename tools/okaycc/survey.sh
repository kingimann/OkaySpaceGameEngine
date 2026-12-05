#!/usr/bin/env bash
# Survey: compile every engine/src/**/*.cpp and okayinput/src/**/*.cpp alone with okay-cc --obj and record
# the first error of each file. Not part of CI. Needs tools/okaycc/build.sh first.
# Usage: tools/okaycc/survey.sh [result-file]      (default build/survey/result.txt)
#        SURVEY_KEEP=dir tools/okaycc/survey.sh   (also keep the objects, for enginetests.sh)
#        tools/okaycc/survey.sh --needs             (which missing headers each file needs)
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
S="$HERE/build/survey"
CC="${OKAYCC:-$HERE/build/okay-cc}"     # OKAYCC=path picks another build of okay-cc
INC="${OKAYINC:-tools/okaycc/include}"  # and OKAYINC its headers
# The include folders CMake gives okay_engine: its own, and okayscript_lang's PUBLIC one
# (engine/CMakeLists.txt links okayscript_lang; okayscript/CMakeLists.txt).
ENGINC=(-I engine/include -I okayinput/include -I okayscript/include)
mkdir -p "$S"
cd "$ROOT"

if [[ "${1:-}" == "--needs" ]]; then
  # Stub every missing header (one line naming it), so preprocessing goes on,
  # and count how many files need each header we lack.
  python3 - "$ROOT" "$S" "$CC" "$INC" <<'EOF'
import collections, json, os, re, subprocess, sys
root, s, cc, inc = sys.argv[1:5]
stub = os.path.join(s, 'stub')
os.makedirs(stub, exist_ok=True)
files = sorted(subprocess.check_output(['find', 'engine/src', 'okayinput/src', '-name', '*.cpp'], cwd=root, text=True).split())
needs = {}
for f in files:
    for _ in range(120):
        p = subprocess.run([cc, '--pp', '-I', 'engine/include', '-I', 'okayinput/include', '-I', 'okayscript/include', '-I', inc, '-I', stub, f],
                           cwd=root, capture_output=True, text=True)
        m = re.search(r'cannot find header "([^"]+)"', p.stderr)
        if not m:
            break
        d = os.path.join(stub, m.group(1))
        os.makedirs(os.path.dirname(d), exist_ok=True)
        open(d, 'w').write('OKAYSTUB "%s"\n' % m.group(1))
    needs[f] = sorted(set(re.findall(r'OKAYSTUB "([^"]+)"', p.stdout)))
    if p.returncode != 0:
        needs[f].append('PPERR:' + (p.stderr.splitlines()[0] if p.stderr else ''))
json.dump(needs, open(os.path.join(s, 'needs.json'), 'w'), indent=0)
c = collections.Counter(h for v in needs.values() for h in v)
for h, n in c.most_common():
    print(n, h)
print('zero-need files', sum(1 for v in needs.values() if not v))
EOF
  exit 0
fi

OUT="${1:-$S/result.txt}"
[[ "$OUT" = /* ]] || OUT="$OLDPWD/$OUT"
# Each file gets SURVEY_CPU CPU seconds (default 30) and SURVEY_MEM kilobytes of address space
# (default 3 GB), and SURVEY_JOBS files run at a time (default 1). CPU time, not wall time, so a
# busy machine does not turn files into timeouts.
CPU="${SURVEY_CPU:-30}"; MEM="${SURVEY_MEM:-3000000}"; JOBS="${SURVEY_JOBS:-1}"
one() {
  local f=$1 o
  o=$(mktemp "$S/o.XXXXXX")
  err=$( (ulimit -t "$CPU" -v "$MEM"; exec "$CC" --obj "$o" "${ENGINC[@]}" -I "$INC" "$f") 2>&1 >/dev/null; echo "rc=$?")
  rc=${err##*rc=}; err=$(echo "$err" | grep -v '^rc=' | head -1)
  # SURVEY_KEEP=dir keeps each object that compiled as dir/<path with / as _>.o (enginetests.sh links them)
  if [[ -n "${SURVEY_KEEP:-}" && $rc == 0 ]]; then mv "$o" "$SURVEY_KEEP/${f//\//_}.o"; else rm -f "$o"; fi
  if [[ $rc != 0 && -z "$err" ]]; then err="exit $rc (timeout or crash)"; fi
  if [[ -z "$err" ]]; then echo "OK|$f"; else echo "ERR|$f|$err"; fi
}
# The files CMake also gives shared/ (set_source_files_properties(.. INCLUDE_DIRECTORIES
# ${CMAKE_CURRENT_SOURCE_DIR}/../shared) in engine/CMakeLists.txt: OfficialGame.hpp, EmbeddedFonts.hpp).
SHARED_FILES=$(python3 - "$ROOT/engine/CMakeLists.txt" <<'PY'
import re, sys
text = open(sys.argv[1]).read()
for m in re.finditer(r'set_source_files_properties\(([^)]*?)PROPERTIES\s+INCLUDE_DIRECTORIES\s+\$\{CMAKE_CURRENT_SOURCE_DIR\}/\.\./shared\)', text, re.S):
    for f in m.group(1).split():
        if f.endswith('.cpp'): print('engine/' + f)
PY
)
one_shared() {
  local f=$1
  if grep -qxF "$f" <<< "$SHARED_FILES"; then ENGINC+=(-I shared); fi
  one "$f"
}
[[ -n "${SURVEY_KEEP:-}" ]] && mkdir -p "$SURVEY_KEEP" && export SURVEY_KEEP
export -f one one_shared; export CC INC CPU MEM S SHARED_FILES; export ENGINC_S="${ENGINC[*]}"
# okayinput/src: the input library moved out of engine/ (#1494); okay_engine links it, so its files count too.
find engine/src okayinput/src -name '*.cpp' | sort | xargs -P "$JOBS" -I{} bash -c 'ENGINC=($ENGINC_S); one_shared "$1"' _ {} | sort -t'|' -k2,2 > "$OUT"
echo "total $(wc -l < "$OUT") ok $(grep -c '^OK' "$OUT")"
echo "first missing headers:"
grep '^ERR' "$OUT" | grep -o 'cannot find header "[^"]*"' | sort | uniq -c | sort -rn | head -15
echo "language errors: $(grep '^ERR' "$OUT" | grep -vc 'cannot find header')"

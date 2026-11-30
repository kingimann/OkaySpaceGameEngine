#!/bin/sh
# Builds some of the engine's own unit tests for Windows with MinGW (each test with only the engine source files it
# needs, not the whole engine library) and runs each under okay-winrun, and under Wine when it is installed, comparing
# exit code and stdout. A developer check of okay-winrun (docs/platform/okay_winrun.md, "Engine unit tests").
#
# Usage, from anywhere: tools/okaywinrun/engine_tests.sh [work folder]   (default: /tmp/okay-winrun-engine-tests)
# Needs x86_64-w64-mingw32-g++. Builds two tests at a time; the work folder (about 100 MB) is deleted at the end unless
# KEEP=1. Exit code: the number of tests that failed under okay-winrun or differed from Wine.
set -u
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
work=${1:-/tmp/okay-winrun-engine-tests}
rm -rf "$work"
mkdir -p "$work"
sh "$here/build.sh" "$work/okay-winrun" || exit 1
wine=""
for w in /usr/lib/wine/wine64 /usr/lib/x86_64-linux-gnu/wine/wine64 /usr/bin/wine64; do [ -x "$w" ] && wine=$w && break; done

img="engine/src/Core/ImageDecode.cpp engine/src/Core/ImageDecodeJpeg.cpp engine/src/Core/ImageDecodeSvg.cpp engine/src/Core/ImageDecodeWebp.cpp"
# test name, then the engine sources it needs besides its headers.
cat >"$work/list" <<EOF
math
base64
lightmap
inventory_arbiter
net_packet_layout
decimal_to_double
account_data
raw_reader engine/src/Render/RawReader.cpp
sib_reader engine/src/Render/SibReader.cpp
iqm_reader engine/src/Render/IqmReader.cpp
ogre_reader engine/src/Render/OgreXmlReader.cpp
xgl_reader engine/src/Render/XglReader.cpp $img
own_readers_sweep engine/src/Render/CobReader.cpp engine/src/Render/Gltf1Reader.cpp engine/src/Render/IqmReader.cpp engine/src/Render/MdlReader.cpp engine/src/Render/OgexReader.cpp engine/src/Render/Q3BspReader.cpp $img
core_log_profiler engine/src/Core/Jobs.cpp
profiler_export engine/src/Core/Jobs.cpp
log engine/src/Core/Jobs.cpp
platform_xdnd
file_copy
camera_math
mdc_reader engine/src/Render/MdcReader.cpp
csm_reader engine/src/Render/CsmReader.cpp
image_svg $img
tick_pacer engine/src/Core/Time.cpp
EOF

cat >"$work/build-one.sh" <<'EOF'
#!/bin/sh
work=$1; root=$2; t=$3; shift 3
cd "$root" || exit 1
if x86_64-w64-mingw32-g++ -std=c++17 -O1 -DNOMINMAX -I engine/include -I engine/src -I . "tests/test_$t.cpp" "$@" \
     -o "$work/test_$t.exe" -static 2>"$work/$t.build.log"; then echo "built $t"; else echo "BUILD FAILED $t (see $work/$t.build.log)"; fi
EOF
sed "s|^|$work $root |" "$work/list" | xargs -P 2 -L 1 sh "$work/build-one.sh"

failed=0
passed=0
cd "$root" || exit 1
while read -r t rest; do
    exe="$work/test_$t.exe"
    if [ ! -f "$exe" ]; then failed=$((failed + 1)); continue; fi
    timeout 600 "$work/okay-winrun" "$exe" >"$work/$t.own" 2>"$work/$t.own.err"
    own=$?
    line="$t: okay-winrun exit $own, $(tail -n 1 "$work/$t.own")"
    bad=0
    [ "$own" -eq 0 ] || bad=1
    if [ -n "$wine" ]; then
        env -u TMPDIR WINEDEBUG=-all timeout 600 "$wine" "$exe" >"$work/$t.wine" 2>"$work/$t.wine.err"
        ref=$?
        # Timings ("0.95 s") are not compared.
        sed -E 's/[0-9]+\.[0-9]+ s/T s/g' "$work/$t.own" >"$work/$t.own.cmp"
        sed -E 's/[0-9]+\.[0-9]+ s/T s/g' "$work/$t.wine" >"$work/$t.wine.cmp"
        if [ "$ref" -eq "$own" ] && cmp -s "$work/$t.own.cmp" "$work/$t.wine.cmp"; then line="$line; same as Wine"
        elif [ "$own" -eq 0 ] && [ "$ref" -ne 0 ]; then line="$line; Wine fails here (exit $ref: $(grep -m1 FAIL "$work/$t.wine.err"))"
        else line="$line; DIFFERS from Wine (exit $ref)"; bad=1; fi
    fi
    echo "$line"
    if [ "$bad" -eq 0 ]; then passed=$((passed + 1)); else failed=$((failed + 1)); fi
done <"$work/list"
echo "$passed passed, $failed failed"
[ "${KEEP:-0}" = "1" ] || rm -rf "$work"
exit "$failed"

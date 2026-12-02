#!/bin/sh
# okay-winrun's own C runtime checks (round 6): each program in tools/okaywinrun/tests is built with MinGW (C programs
# twice: against msvcrt's own functions, and fully static), run under okay-winrun and, when it is installed, under Wine,
# and the stdout and exit code of the two runs must be the same, byte for byte. Without Wine only okay-winrun's exit
# code (0) is checked. documented.c (round 7) checks what Wine does differently from Microsoft's documentation, so it is only
# run under okay-winrun and must exit 0. Our own script; the okay-ms suite's test_winrun_crt does the same for its
# programs.
#
# Usage: tools/okaywinrun/crt_tests.sh [work folder]   (default: /tmp/okay-winrun-crt-tests; deleted unless KEEP=1)
# Exit code: the number of runs that failed or differed from Wine.
set -u
here=$(cd "$(dirname "$0")" && pwd)
work=${1:-/tmp/okay-winrun-crt-tests}
rm -rf "$work"
mkdir -p "$work"
command -v x86_64-w64-mingw32-gcc >/dev/null || { echo "skipping: MinGW is not installed"; exit 0; }
runner=${OKAY_WINRUN:-}
if [ -z "$runner" ]; then sh "$here/build.sh" "$work/okay-winrun" || exit 1; runner=$work/okay-winrun; fi
wine=""
for w in /usr/lib/wine/wine64 /usr/lib/x86_64-linux-gnu/wine/wine64 /usr/bin/wine64; do [ -x "$w" ] && wine=$w && break; done
export WINEDEBUG=-all
[ -n "$wine" ] && export WINEPREFIX=${WINEPREFIX:-$work/wine-prefix}
failed=0; passed=0
# program, then what its standard input gets (and, after a second "|", the libraries it links)
for entry in "wscan.c|12 stdin-word" "kernel.c|" "process.c|" "files.c||-lrstrtmgr -lwintrust -lshell32" \
             "documented.c||-lrstrtmgr -lshell32"; do
    src=${entry%%|*}; rest=${entry#*|}; input=${rest%%|*}; libs=""
    case "$rest" in *"|"*) libs=${rest#*|} ;; esac
    for build in msvcrt static; do
        flags="-D__USE_MINGW_ANSI_STDIO=0"; [ "$build" = static ] && flags="$flags -static"
        exe="$work/${src%.c}-$build.exe"
        if ! x86_64-w64-mingw32-gcc $flags -w -o "$exe" "$here/tests/$src" $libs 2>"$exe.log"; then
            echo "$src ($build): BUILD FAILED (see $exe.log)"; failed=$((failed + 1)); continue
        fi
        (cd "$work" && printf '%s\n' "$input" | env -u TMPDIR timeout 60 "$runner" "$exe" >"$exe.own" 2>"$exe.own.err"); own=$?
        if [ "$src" = documented.c ]; then
            if [ "$own" -eq 0 ]; then echo "$src ($build): okay-winrun exit 0, $(tail -n 1 "$exe.own")"; passed=$((passed + 1))
            else echo "$src ($build): okay-winrun exit $own; see $exe.own"; failed=$((failed + 1)); fi
        elif [ -n "$wine" ]; then
            (cd "$work" && printf '%s\n' "$input" | env -u TMPDIR timeout 60 "$wine" "$exe" >"$exe.wine" 2>"$exe.wine.err"); ref=$?
            if [ "$own" -eq 0 ] && [ "$ref" -eq 0 ] && cmp -s "$exe.own" "$exe.wine"; then
                echo "$src ($build): okay-winrun exit 0; same as Wine"; passed=$((passed + 1))
            else
                echo "$src ($build): okay-winrun exit $own, Wine exit $ref; diff $exe.wine $exe.own"; failed=$((failed + 1))
            fi
        elif [ "$own" -eq 0 ]; then
            echo "$src ($build): okay-winrun exit 0 (Wine not installed)"; passed=$((passed + 1))
        else
            echo "$src ($build): okay-winrun exit $own"; failed=$((failed + 1))
        fi
    done
done
echo "$passed passed, $failed failed"
[ "${KEEP:-0}" = 1 ] || rm -rf "$work"
exit $failed

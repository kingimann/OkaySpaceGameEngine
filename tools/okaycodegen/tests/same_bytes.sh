#!/usr/bin/env bash
# OkayCodegen stage 1 check: compile every okay-cc test program to a relocatable object and to an
# executable and list each one's SHA-256. Moving the back end out of okay-cc must not change one byte,
# so the list made before the move and the list made after it must be identical:
#   tools/okaycodegen/tests/same_bytes.sh <okay-cc build folder> > before.txt   (old okay-cc)
#   tools/okaycodegen/tests/same_bytes.sh <okay-cc build folder> > after.txt    (new okay-cc)
#   diff before.txt after.txt
# Uses only okay-cc's own command line (okay-cc --obj/--elf, okay-ld) and sha256sum. The programs are
# compiled the way okay-cc's tests compile them (the same include folders). A program okay-cc refuses
# is listed as "refused" (two engine tests are known to be refused today, see the design note).
# Runs two compiles at a time (JOBS=n to change).
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
cc_dir="$(cd "$here/../../okaycc" && pwd)"
build="$(cd "${1:-$cc_dir/build}" && pwd)"
jobs="${JOBS:-2}"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
cd "$cc_dir"

ENGINE_INC="-I ../../engine/include -I ../../okayinput/include -I ../../okayscript/include -I include"
LIBS_ALL="lib/write.c lib/exit.c lib/mem.c lib/str.c lib/printf.c lib/extra.c lib/alloc.c lib/eh.c lib/m.c lib/stdio.c lib/time.c lib/signal.c lib/net.c lib/sys.c"

# The C library objects (with our include folder, as the tests' loadLibc compiles them), once.
mkdir -p "$work/lib"
libobjs=()
for f in $LIBS_ALL; do
  o="$work/lib/$(basename "$f" .c).o"
  "$build/okay-cc" --obj "$o" -I include "$f"
  libobjs+=("$o")
done
echo "${libobjs[*]}" > "$work/libobjs"

# One line per program: "<flags>|<source>". The flags are the include folders its test uses.
list="$work/list"
: > "$list"
for f in tests/progs/*.c tests/progs/multi/*.c tests/progs/five/*.c tests/progs/libc/*.c tests/progs_cpp/*.cpp; do
  echo "|$f" >> "$list"
done
# A program that reads the compile time (__DATE__, __TIME__: C 6.10.8.1) is compiled from a copy with
# fixed strings in their place (below), or its bytes would change every second.
CLOCK_PROGS="tests/progs_cpp_std/datetime42.cpp"
for f in tests/progs/var/*.c tests/progs_cpp_std/*.cpp tests/progs_cpp_err/*.cpp $LIBS_ALL; do
  [[ " $CLOCK_PROGS " == *" $f "* ]] && continue
  echo "-I include|$f" >> "$list"
done
for f in lib/write.c lib/exit.c lib/mem.c lib/str.c; do echo "|$f" >> "$list"; done  # test_libc: no include folder
engine_files="tests/progs_cpp_engine/*.cpp tests/progs_cpp_multi/*.cpp
  ../../engine/src/Graphics/Font.cpp ../../engine/src/UI/FocusGraph.cpp ../../engine/src/Texture/Mip.cpp
  ../../engine/src/Texture/Texture.cpp ../../engine/src/Core/BuildInfo.cpp ../../engine/src/Optimize/MipBudget.cpp
  ../../engine/src/Physics/Core/DynamicTree.cpp ../../engine/src/Audio/SpatialFx.cpp
  ../../okayinput/src/GestureRecognizer.cpp ../../engine/src/Texture/Bc.cpp ../../engine/src/Audio/WavDecoder.cpp
  ../../engine/src/Modules/ModuleManifest.cpp ../../tests/test_base64.cpp ../../tests/test_brotli.cpp
  ../../engine/src/Core/Brotli.cpp ../../tests/test_backup.cpp ../../engine/src/Core/SaveFile.cpp
  ../../engine/src/Core/Backup.cpp ../../tests/test_browser_css.cpp ../../engine/src/Browser/Html.cpp
  ../../engine/src/Browser/Encoding.cpp ../../engine/src/Browser/Layout.cpp ../../engine/src/Browser/Css.cpp
  ../../tests/test_chat_json.cpp ../../tests/test_blocks_privacy.cpp"
for f in $engine_files; do echo "$ENGINE_INC|$f" >> "$list"; done

# Worker: the object, then the executable (okay-cc --elf; if that refuses, the object linked with our
# C library by okay-ld, as the tests do). Prints "obj <file> <sha>" and "exe <file> <sha>".
one() {
  local line="$1" flags="${1%%|*}" src="${1#*|}"
  local key; key="$(echo "$line" | sha256sum | cut -c1-16)"
  local o="$WORK/$key.o" e="$WORK/$key.exe" tag
  tag="$src${flags:+ [$flags]}"
  # shellcheck disable=SC2086
  if "$BUILD/okay-cc" --obj "$o" $flags "$src" >/dev/null 2>&1; then
    echo "obj $tag $(sha256sum < "$o" | cut -c1-64)"
  else
    echo "obj $tag refused"
  fi
  # shellcheck disable=SC2086
  if "$BUILD/okay-cc" --elf "$e" $flags "$src" >/dev/null 2>&1; then
    echo "exe $tag $(sha256sum < "$e" | cut -c1-64)"
  elif [[ -f "$o" ]] && "$BUILD/okay-ld" -o "$e" "$o" $(cat "$WORK/libobjs") >/dev/null 2>&1; then
    echo "exe+libc $tag $(sha256sum < "$e" | cut -c1-64)"
  else
    echo "exe $tag none"
  fi
  rm -f "$o" "$e"
}
export -f one
export WORK="$work" BUILD="$build"
tr '\n' '\0' < "$list" | xargs -0 -P "$jobs" -I{} bash -c 'one "$1"' _ {} > "$work/out"

# Programs of more than one file, linked as the tests link them.
link_group() {
  local name="$1" flags="$2"; shift 2
  local objs=() i=0
  for f in "$@"; do
    if [[ "$f" == "+libc" ]]; then
      # shellcheck disable=SC2207
      objs+=($(cat "$work/libobjs"))
      continue
    fi
    i=$((i + 1))
    # shellcheck disable=SC2086
    "$build/okay-cc" --obj "$work/g$i.o" $flags "$f" >/dev/null 2>&1 || { echo "link $name refused"; return; }
    objs+=("$work/g$i.o")
  done
  if "$build/okay-ld" -o "$work/g.exe" "${objs[@]}" >/dev/null 2>&1; then
    echo "link $name $(sha256sum < "$work/g.exe" | cut -c1-64)"
  else
    echo "link $name none"
  fi
  rm -f "$work"/g*.o "$work/g.exe"
}
{
  link_group multi "" tests/progs/multi/a.c tests/progs/multi/b.c tests/progs/multi/main.c
  link_group five "" tests/progs/five/a.c tests/progs/five/b.c tests/progs/five/c.c tests/progs/five/d.c tests/progs/five/main.c
  link_group libc "" tests/progs/libc/use.c lib/write.c lib/exit.c lib/mem.c lib/str.c
  link_group var "-I include" tests/progs/var/main.c lib/write.c lib/exit.c lib/printf.c
  link_group cpp_multi "" tests/progs_cpp_multi/b.cpp tests/progs_cpp_multi/a.cpp +libc
  link_group mip "$ENGINE_INC" tests/progs_cpp_engine/mip_main.cpp ../../engine/src/Texture/Mip.cpp ../../engine/src/Texture/Texture.cpp +libc
  link_group later25 "$ENGINE_INC" tests/progs_cpp_multi/later25_main.cpp tests/progs_cpp_multi/later25_def.cpp +libc
  link_group statics40 "$ENGINE_INC" tests/progs_cpp_multi/statics40_main.cpp tests/progs_cpp_multi/statics40_b.cpp +libc
  link_group link41 "$ENGINE_INC" tests/progs_cpp_multi/link41_main.cpp tests/progs_cpp_multi/link41_b.cpp +libc
  link_group anon41 "$ENGINE_INC" tests/progs_cpp_multi/anon41_main.cpp tests/progs_cpp_multi/anon41_b.cpp +libc
  link_group inl42 "$ENGINE_INC" tests/progs_cpp_multi/inl42_main.cpp tests/progs_cpp_multi/inl42_b.cpp +libc
  link_group font "$ENGINE_INC" tests/progs_cpp_engine/font_main.cpp ../../engine/src/Graphics/Font.cpp +libc
  link_group brotli "$ENGINE_INC" ../../tests/test_brotli.cpp ../../engine/src/Core/Brotli.cpp +libc
  link_group backup "$ENGINE_INC" ../../tests/test_backup.cpp ../../engine/src/Core/SaveFile.cpp ../../engine/src/Core/Backup.cpp +libc
  link_group browser_css "$ENGINE_INC" ../../tests/test_browser_css.cpp ../../engine/src/Browser/Html.cpp ../../engine/src/Browser/Encoding.cpp ../../engine/src/Browser/Layout.cpp ../../engine/src/Browser/Css.cpp +libc
} >> "$work/out"
for f in $CLOCK_PROGS; do
  sed '/^[[:space:]]*#/!s/__DATE__/"Jan  1 2000"/g; /^[[:space:]]*#/!s/__TIME__/"00:00:00"/g' "$f" > "$work/clock.cpp"
  tag="$f [-I include, fixed __DATE__ __TIME__, from standard input]"
  if "$build/okay-cc" --obj "$work/clock.o" -I include < "$work/clock.cpp" >/dev/null 2>&1; then
    echo "obj $tag $(sha256sum < "$work/clock.o" | cut -c1-64)"
    # shellcheck disable=SC2046
    if "$build/okay-ld" -o "$work/clock.exe" "$work/clock.o" $(cat "$work/libobjs") >/dev/null 2>&1; then
      echo "exe+libc $tag $(sha256sum < "$work/clock.exe" | cut -c1-64)"
    else
      echo "exe $tag none"
    fi
  else
    echo "obj $tag refused"
  fi
done >> "$work/out"
LC_ALL=C sort "$work/out"

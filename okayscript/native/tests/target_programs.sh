#!/usr/bin/env bash
# Write a selection of the exit test's programs for windows-x64 and linux-arm64 (design note 20), with what each must
# print and end with, so a real Windows x64 machine and a real ARM64 Linux machine can run them
# (.github/workflows/okaycodegen-run.yml). Here they only run as the stand-in and simulator builds of run_tests.sh.
#   target_programs.sh <okayscript> <out dir>
# Writes <out dir>/<target>/NAME(.exe), NAME.out (standard output), NAME.err (standard error) and expect.txt, one
# "NAME exit-code" line per program. The programs: hello, float printing, an exit code from main and from a system
# call, a raw write, imports (a program of two files), long output, deep recursion, and panics with their stack traces
# (also across files) and exit code 70, and okay.os/okay.fs (design note 28: the Windows command-line rules, clocks and
# the environment, files and folders made in the current folder (no OKAY_TEST_DIR there) and removed, the program
# starting itself with arguments that need quoting; okay.io's buffered files, File.Seek/ReadAt/WriteAt, SetEnv and a
# started program's working folder; fs.Copy, temporary files and folders, the path helpers and Walk), and the thread
# programs (with Channel's try and timed calls), okay.window's Windows back end, and okay.tls through SChannel. Their expected files are the exit
# test's own (run/, panic/), or NAME.real.out where the stand-ins cannot print what a real machine does.
set -euo pipefail
OK="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
mkdir -p "$2"
OUT="$(cd "$2" && pwd)"
cd "$(dirname "$0")"
PROGRAMS=(run/hello run/float_print_shortest run/float_basic run/float_functions run/exit_code run/exit_via_syscall
          run/syscall_direct run/m_basic/main run/large_output run/deep_recursion run/factorial
          panic/index_high panic/add_overflow panic/frames_three_deep panic/frames_across_files/main
          run/os_cmdline run/os_clock run/fs_files run/os_process run/io_buffered run/fs_seek run/os_env_change
          run/fs_paths_temp)
# Threads (design note 30): every run/thread_* program and the panic on another thread, so the real machines run the
# real clone/futex (ARM64 Linux) and CreateThread/SRW lock (Windows) paths the simulator and stand-ins only model.
for f in run/thread_*.okay; do PROGRAMS+=("${f%.okay}"); done
PROGRAMS+=(panic/thread_panic)
# okay.dylib in a Windows program (design note 60): kernel32.dll loaded and called through pointers (Windows only, .targets).
PROGRAMS+=(run/dylib_windows)
# okay.window's Windows back end (user32, gdi32): a window shown, read back, sized and closed. The stand-ins have no
# user32, so its .out is the stand-ins' (an error at Open); NAME.real.out, when there, is what a real machine prints.
PROGRAMS+=(run/window_windows)
# okay.tls through SChannel (Windows only, .targets): a server and a client on the machine, with the test certificate the
# workflow makes (OKAY_TLS_PFX, OKAY_TLS_PASSWORD); the stand-ins load no libraries (NAME.out), NAME.real.out is Windows'.
PROGRAMS+=(run/tls_windows)
for t in windows-x64 linux-arm64; do
  mkdir -p "$OUT/$t"
  : > "$OUT/$t/expect.txt"
  for base in "${PROGRAMS[@]}"; do
    if [[ -f "$base.targets" ]] && ! grep -qx -- "$t" "$base.targets"; then continue; fi
    name="$(echo "$base" | tr / _)"
    exe="$OUT/$t/$name"
    [[ "$t" == windows-x64 ]] && exe="$exe.exe"
    flags=()
    [[ -f "$base.flags" ]] && read -r -a flags < "$base.flags"
    "$OK" build "$base.okay" "${flags[@]}" --target "$t" -o "$exe"
    code=0
    [[ "$base" == panic/* ]] && code=70
    [[ -f "$base.code" ]] && code="$(tr -d '[:space:]' < "$base.code")"
    if [[ -f "$base.real.out" ]]; then cp "$base.real.out" "$OUT/$t/$name.out"
    elif [[ -f "$base.out" ]]; then cp "$base.out" "$OUT/$t/$name.out"; else : > "$OUT/$t/$name.out"; fi
    if [[ -f "$base.err" ]]; then cp "$base.err" "$OUT/$t/$name.err"; else : > "$OUT/$t/$name.err"; fi
    echo "$name $code" >> "$OUT/$t/expect.txt"
  done
done
echo "wrote $(wc -l < "$OUT/windows-x64/expect.txt") programs per target to $OUT"

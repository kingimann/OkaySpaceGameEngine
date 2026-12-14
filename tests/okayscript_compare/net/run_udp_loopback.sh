#!/usr/bin/env bash
# The engine's UdpSocket against its OkayScript port over loopback (udp_loopback.cpp and udp_peer.okay say what is
# checked). The C++ side includes engine sources, so it lives here, outside okayscript/ (check_no_engine.cmake). The
# OkayScript peer runs as a linux-x64 program (debug and --release), as the windows-x64 code through the kernel32
# stand-ins (Winsock calls answered by Linux), and as linux-arm64 in our AArch64 simulator when <arm64_run> is given.
# Loopback (127.0.0.1) only. TIME=1 also times echo round trips (linux-x64 --release peer).
#   run_udp_loopback.sh <okayscript> [<arm64_run>]
# Our own code.
set -u
cd "$(dirname "$0")"
ROOT="$(cd ../../.. && pwd)"
OK="$1"
ARM64RUN="${2:-}"
CXX="${CXX:-g++}"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
fail=0
if ! "$CXX" -std=c++17 -O2 -Wall -I "$ROOT/engine/include" -o "$OUT/udp_loopback" udp_loopback.cpp 2> "$OUT/cxx.err"; then
  echo "FAIL udp_loopback: g++: $(head -n 3 "$OUT/cxx.err")"
  exit 1
fi
run() {  # name, runner (or empty), then the okayscript build options
  local name="$1" runner="$2"
  shift 2
  if ! "$OK" build "$PWD/udp_peer.okay" "$@" -o "$OUT/peer_$name" 2> "$OUT/build.err"; then
    echo "FAIL udp_loopback $name: okayscript build: $(head -n 1 "$OUT/build.err")"; fail=1; return
  fi
  if TIME= timeout 300 "$OUT/udp_loopback" "$OUT/peer_$name" $runner > "$OUT/$name.out" 2>&1 && grep -qx identical "$OUT/$name.out"; then
    echo "same udp_loopback $name: $(grep -E '^(datagrams|channel)' "$OUT/$name.out" | tr '\n' ' ')"
  else
    echo "FAIL udp_loopback $name:"; sed 's/^/  /' "$OUT/$name.out" | head -n 30; fail=1
  fi
}
run linux-x64 ""
run linux-x64-release "" --release
run windows-stand-ins "" --target windows-x64 --windows-stand-ins
if [[ -n "$ARM64RUN" && -x "$ARM64RUN" ]]; then
  run linux-arm64 "$ARM64RUN" --target linux-arm64
fi
if [[ -n "${TIME:-}" ]]; then
  TIME=1 timeout 300 "$OUT/udp_loopback" "$OUT/peer_linux-x64-release" 2>&1 >/dev/null | grep round
fi
exit "$fail"

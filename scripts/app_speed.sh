#!/usr/bin/env bash
# Times the OkaySpace app (Rust, rust/tests/app_speed.rs) at iPhone size, three pixels a point (1170 x 2532), signed in, against a
# fake server: every page opened in its own run (first frame, usual frame, slowest frame, frames over 50 ms, requests asked, when
# the last answer was on screen, memory), then the touch editor (scene still, orbiting, Play). The fake server waits
# OKAY_PERF_LATENCY_MS before each answer (0 and 300 by default: a phone on mobile data feels the 300).
# Usage: scripts/app_speed.sh <engine build folder> [latency ms ...]     e.g. scripts/app_speed.sh build 0 300
# Needs the engine C library built (okay_c), cargo and Xvfb. Say the machine's load when you quote the numbers (uptime).
set -euo pipefail
build="${1:?the engine build folder (with okay_c built)}"
shift || true
latencies=("$@")
[ ${#latencies[@]} -gt 0 ] || latencies=(0 300)
root="$(cd "$(dirname "$0")/.." && pwd)"
uptime
for ms in "${latencies[@]}"; do
  OKAY_PERF=1 OKAY_PERF_LATENCY_MS="$ms" OKAY_UI_SCALE=3 OKAY_OWN_PAINTER=software OKAY_BUILD_DIR="$(cd "$build" && pwd)" \
    xvfb-run -a -s "-screen 0 1280x1024x24" \
    cargo test --release -j 2 --manifest-path "$root/rust/Cargo.toml" --test app_speed -- --nocapture --test-threads=1 2>&1 |
    grep -E "^(==|page|home|games|create|messages|profile|marketplace|community|forums|servers|settings|friends|notifications|saved|edit|storage|about|peak|what|project|orbiting|Play|test )"
done

#!/usr/bin/env bash
# okay.http.dev's Backend (stage W6 of docs/design/okayscript_web.md): supervise.okay builds a small back end with the
# compiler, asks it for its answer, changes its source (it is rebuilt and restarted), then breaks it (the build fails and
# the old one keeps running). Its output must equal supervise.out.
#   run_dev.sh <okayscript>
set -u
cd "$(dirname "$0")"
OK="$(cd "$(dirname "${1:-../../build/okayscript}")" && pwd)/$(basename "${1:-../../build/okayscript}")"
D="$(mktemp -d)"
trap 'rm -rf "$D"' EXIT
"$OK" build supervise.okay -o "$D/supervise" 2> "$D/cerr" || { echo "FAIL web_dev: did not compile: $(head -n 3 "$D/cerr")"; exit 1; }
mkdir -p "$D/work"
if ! OKAYSCRIPT="$OK" OKAY_DEV_DIR="$D/work" timeout 300 "$D/supervise" > "$D/got" 2> "$D/goterr"; then
  echo "FAIL web_dev: the program failed: $(head -n 3 "$D/goterr")"; diff "$D/got" supervise.out | head -20; exit 1
fi
if ! diff "$D/got" supervise.out > "$D/diff"; then echo "FAIL web_dev: output differs:"; head -20 "$D/diff"; exit 1; fi
echo "web_dev: passed ($(wc -l < supervise.out) lines)"
# `okayscript serve` (W6): a site folder and an /api back end, from the outside (serve_check.okay)
mkdir -p "$D/serve/site" "$D/serve/api"
printf '<html><body>hello</body></html>' > "$D/serve/site/index.html"
"$OK" build serve_check.okay -o "$D/serve_check" 2> "$D/cerr" || { echo "FAIL web_dev serve: did not compile: $(head -n 3 "$D/cerr")"; exit 1; }
"$D/serve_check" write "$D/serve/api/server.okay"
PORT=$(( 20000 + RANDOM % 20000 ))
# in a process group of its own, so the server it starts and the back end stop with it
( cd "$D/serve" && exec setsid "$OK" serve site --port "$PORT" --api api/server.okay ) > "$D/serve.log" 2>&1 &
SERVE=$!
trap 'kill -- -"$SERVE" 2> /dev/null; rm -rf "$D"' EXIT
if ! timeout 120 "$D/serve_check" "$PORT" "$D/serve/api/server.okay" > "$D/got" 2> "$D/goterr"; then
  echo "FAIL web_dev serve: the check failed: $(head -n 3 "$D/goterr")"; cat "$D/serve.log" | head -20; exit 1
fi
if ! diff "$D/got" serve_check.out > "$D/diff"; then echo "FAIL web_dev serve: output differs:"; head -20 "$D/diff"; head -20 "$D/serve.log"; exit 1; fi
echo "web_dev serve: passed ($(wc -l < serve_check.out) lines)"

#!/usr/bin/env bash
# okay.db.redis against a real Redis server: starts the installed redis-server on a free loopback port with its files
# in a temp folder (no saving, no append-only file), builds and runs live_redis.okay against it, compares what it
# prints with live_redis.out, then stops the server and deletes the folder. Skips (exit 0) when redis-server is not
# installed. Usage: okayscript/native/tests/db/live_redis.sh [path to okayscript]
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
OK="${1:-$HERE/../../build/okayscript}"
SERVER="$(command -v redis-server || true)"
if [[ -z "$SERVER" ]]; then
  echo "live_redis: skipped: no server (redis-server is not installed)"
  exit 0
fi
if [[ ! -x "$OK" ]]; then
  echo "live_redis: FAIL: no okayscript at $OK"
  exit 1
fi

DIR="$(mktemp -d)"
PIDFILE="$DIR/redis.pid"
stop() {
  if [[ -f "$PIDFILE" ]]; then
    kill "$(cat "$PIDFILE")" 2>/dev/null
    for _ in $(seq 50); do
      [[ -f "$PIDFILE" ]] && kill -0 "$(cat "$PIDFILE")" 2>/dev/null || break
      sleep 0.1
    done
  fi
  rm -rf "$DIR"
}
trap stop EXIT

# whether something answers on 127.0.0.1:$1
listening() { (exec 3<>"/dev/tcp/127.0.0.1/$1") 2>/dev/null; }

PORT=""
for try in $(seq 20); do
  p=$(( 20000 + (RANDOM % 20000) ))
  listening "$p" && continue
  "$SERVER" --port "$p" --bind 127.0.0.1 --save '' --appendonly no --daemonize yes --dir "$DIR" \
    --pidfile "$PIDFILE" --logfile "$DIR/redis.log" > /dev/null 2>&1
  for _ in $(seq 50); do
    listening "$p" && break
    sleep 0.1
  done
  if listening "$p" && [[ -f "$PIDFILE" ]]; then
    PORT="$p"
    break
  fi
done
if [[ -z "$PORT" ]]; then
  echo "live_redis: FAIL: redis-server did not start"
  cat "$DIR/redis.log" 2>/dev/null | tail -5
  exit 1
fi

if ! "$OK" build "$HERE/live_redis.okay" -o "$DIR/live_redis" 2> "$DIR/build.err"; then
  echo "live_redis: FAIL: did not compile"
  head -5 "$DIR/build.err"
  exit 1
fi
REDIS_PORT="$PORT" "$DIR/live_redis" > "$DIR/got" 2> "$DIR/goterr"
code=$?
if [[ $code -ne 0 || -s "$DIR/goterr" ]] || ! diff -u "$HERE/live_redis.out" "$DIR/got"; then
  echo "live_redis: FAIL (exit $code)"
  head -5 "$DIR/goterr"
  exit 1
fi
echo "live_redis: PASS ($(redis-server --version | cut -d' ' -f3), port $PORT)"

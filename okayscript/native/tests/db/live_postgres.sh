#!/usr/bin/env bash
# okay.db.postgres against a real PostgreSQL server: starts the installed server (initdb in a temp folder, a free port
# on 127.0.0.1, trust for the user postgres, a clear-text password for okay_pw, SCRAM for okay_scram), builds
# live_postgres.okay with the native compiler, runs it, compares its output with live_postgres.out, then stops the
# server and deletes the folder. A test of our client only: the server is the only outside program run.
# Exits 0 with "skipped: no server" when PostgreSQL is not installed (PG_BIN=<its bin folder> to choose one).
#   live_postgres.sh [okayscript]      (default: okayscript/native/build/okayscript, built when missing)
set -u
cd "$(dirname "$0")"
HERE="$(pwd)"
NATIVE="$(cd ../.. && pwd)"
OK="${1:-$NATIVE/build/okayscript}"

BIN="${PG_BIN:-}"
if [[ -z "$BIN" ]]; then
  for d in /usr/lib/postgresql/*/bin /usr/local/pgsql/bin; do
    if [[ -x "$d/initdb" && -x "$d/pg_ctl" ]]; then BIN="$d"; fi
  done
fi
if [[ -z "$BIN" || ! -x "$BIN/initdb" ]]; then
  echo "skipped: no server (PostgreSQL's initdb and pg_ctl not found)"
  exit 0
fi
# initdb and the server refuse to run as root: run them as the postgres user then
AS=()
if [[ "$(id -u)" == 0 ]]; then
  if ! id postgres > /dev/null 2>&1; then
    echo "skipped: no server (running as root and there is no postgres user to run it as)"
    exit 0
  fi
  AS=(runuser -u postgres --)
fi
if [[ ! -x "$OK" ]]; then
  bash "$NATIVE/build.sh" --compiler-only > /dev/null || { echo "FAIL live_postgres: building okayscript"; exit 1; }
fi

TMP="$(mktemp -d)"
chmod 755 "$TMP"
DATA="$TMP/data"
mkdir "$DATA"
[[ ${#AS[@]} -gt 0 ]] && chown postgres "$DATA" "$TMP"
stop() {
  "${AS[@]}" "$BIN/pg_ctl" -D "$DATA" -m immediate stop > /dev/null 2>&1
  rm -rf "$TMP"
}
trap stop EXIT

# a free port: bind port 0, read what the system gave, let it go
PORT="$(python3 -c 'import socket; s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])' 2>/dev/null)"
PORT="${PORT:-$((50000 + RANDOM % 10000))}"

if ! "${AS[@]}" "$BIN/initdb" -D "$DATA" -U postgres -A trust -E UTF8 --no-locale > "$TMP/initdb.log" 2>&1; then
  echo "FAIL live_postgres: initdb"; cat "$TMP/initdb.log"; exit 1
fi
# who signs in how (the first line that fits is used)
cat > "$TMP/hba" <<EOF
host all okay_pw    127.0.0.1/32 password
host all okay_scram 127.0.0.1/32 scram-sha-256
host all all        127.0.0.1/32 trust
local all all trust
EOF
cp "$TMP/hba" "$DATA/pg_hba.conf"
[[ ${#AS[@]} -gt 0 ]] && chown postgres "$DATA/pg_hba.conf"
if ! "${AS[@]}" "$BIN/pg_ctl" -D "$DATA" -l "$TMP/server.log" -w -t 30 \
    -o "-p $PORT -k $TMP -c listen_addresses=127.0.0.1" start > /dev/null 2>&1; then
  echo "FAIL live_postgres: the server did not start"; cat "$TMP/server.log"; exit 1
fi

if ! "$OK" build "$HERE/live_postgres.okay" -o "$TMP/live" > "$TMP/build.log" 2>&1; then
  echo "FAIL live_postgres: okayscript build"; cat "$TMP/build.log"; exit 1
fi
"$TMP/live" "$PORT" > "$TMP/live.out" 2> "$TMP/live.err"
code=$?
if [[ $code -ne 0 ]] || ! diff -u "$HERE/live_postgres.out" "$TMP/live.out"; then
  echo "FAIL live_postgres (exit $code)"
  cat "$TMP/live.err"
  exit 1
fi
echo "ok live_postgres (PostgreSQL $("$BIN/postgres" --version | awk '{print $3}'), port $PORT)"

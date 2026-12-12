#!/usr/bin/env bash
# okay.db.postgres against a real PostgreSQL server: starts the installed server (initdb in a temp folder, a free port
# on 127.0.0.1, trust for the user postgres, a clear-text password for okay_pw, SCRAM for okay_scram, SCRAM over TLS
# only for okay_tls with a test CA made here by the openssl program, peer sign-in for root over the Unix socket), builds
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
# a test CA and a server certificate for localhost and 127.0.0.1 (as tests/tls/run_tls.sh makes them)
command -v openssl > /dev/null || { echo "skipped: no server (the openssl program is not installed to make the test CA)"; exit 0; }
cat > "$TMP/ext.cnf" <<'CNF'
subjectAltName = DNS:localhost, IP:127.0.0.1
basicConstraints = CA:FALSE
keyUsage = digitalSignature, keyEncipherment
extendedKeyUsage = serverAuth
CNF
mk() { openssl "$@" > /dev/null 2>&1 || { echo "FAIL live_postgres: openssl could not make the test certificates"; exit 1; }; }
mk req -x509 -newkey rsa:2048 -nodes -days 2 -subj "/CN=OkayScript PG Test CA" -keyout "$TMP/ca.key" -out "$TMP/ca.pem"
mk req -newkey rsa:2048 -nodes -subj "/CN=localhost" -keyout "$TMP/server.key" -out "$TMP/server.csr"
mk x509 -req -in "$TMP/server.csr" -CA "$TMP/ca.pem" -CAkey "$TMP/ca.key" -CAcreateserial -days 2 -extfile "$TMP/ext.cnf" -out "$TMP/server.pem"
cp "$TMP/server.pem" "$TMP/server.key" "$DATA/"
chmod 600 "$DATA/server.key"
[[ ${#AS[@]} -gt 0 ]] && chown postgres "$DATA/server.pem" "$DATA/server.key"
chmod 644 "$TMP/ca.pem"
cat > "$TMP/hba" <<EOF
hostssl all okay_tls 127.0.0.1/32 scram-sha-256
host    all okay_tls 127.0.0.1/32 reject
local   all root     peer
host all okay_pw    127.0.0.1/32 password
host all okay_scram 127.0.0.1/32 scram-sha-256
host all all        127.0.0.1/32 trust
local all all trust
EOF
cp "$TMP/hba" "$DATA/pg_hba.conf"
[[ ${#AS[@]} -gt 0 ]] && chown postgres "$DATA/pg_hba.conf"
if ! "${AS[@]}" "$BIN/pg_ctl" -D "$DATA" -l "$TMP/server.log" -w -t 30 \
    -o "-p $PORT -k $TMP -c listen_addresses=127.0.0.1 -c ssl=on -c ssl_cert_file=server.pem -c ssl_key_file=server.key" start > /dev/null 2>&1; then
  echo "FAIL live_postgres: the server did not start"; cat "$TMP/server.log"; exit 1
fi

if ! "$OK" build "$HERE/live_postgres.okay" -o "$TMP/live" > "$TMP/build.log" 2>&1; then
  echo "FAIL live_postgres: okayscript build"; cat "$TMP/build.log"; exit 1
fi
"$TMP/live" "$PORT" "$TMP/ca.pem" "$TMP" > "$TMP/live.out" 2> "$TMP/live.err"
code=$?
if [[ $code -ne 0 ]] || ! diff -u "$HERE/live_postgres.out" "$TMP/live.out"; then
  echo "FAIL live_postgres (exit $code)"
  cat "$TMP/live.err"
  exit 1
fi
echo "ok live_postgres (PostgreSQL $("$BIN/postgres" --version | awk '{print $3}'), port $PORT)"

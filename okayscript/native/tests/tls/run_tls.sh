#!/usr/bin/env bash
# okay.tls and okay.https (design note 198) against real TLS: a test CA, a server certificate for "localhost" and
# 127.0.0.1 signed by it, and a second CA nothing trusts, made here with the openssl program (OpenSSL is the TLS library
# okay.tls loads, the owner's one allowed kind of third-party code, 2026-12-12); then tls_client_server.okay, whose
# output must equal tls_client_server.out. It runs its own OkayScript TLS servers and also talks to `openssl s_server
# -WWW` (an independent TLS server) started here. linux-x64 only (hosted programs; Windows TLS is not done).
#   run_tls.sh <okayscript>
# Skipped (exit 0, "SKIP") when the openssl program or libssl is not installed, unless OKAY_REQUIRE_TLS_TESTS is set.
set -u
cd "$(dirname "$0")"
OK="${1:-../../build/okayscript}"
skip() {
  echo "SKIP tls: $1"
  [[ -n "${OKAY_REQUIRE_TLS_TESTS:-}" ]] && exit 1
  exit 0
}
command -v openssl > /dev/null || skip "the openssl program is not installed"
D="$(mktemp -d)"
trap 'kill "${SERVER:-0}" 2> /dev/null; rm -rf "$D"' EXIT
cat > "$D/ext.cnf" <<'CNF'
subjectAltName = DNS:localhost, IP:127.0.0.1
basicConstraints = CA:FALSE
keyUsage = digitalSignature, keyEncipherment
extendedKeyUsage = serverAuth
CNF
mk() { openssl "$@" > /dev/null 2>&1 || skip "openssl could not make the test certificates"; }
mk req -x509 -newkey rsa:2048 -nodes -days 2 -subj "/CN=OkayScript Test CA" -keyout "$D/ca.key" -out "$D/ca.pem"
mk req -x509 -newkey rsa:2048 -nodes -days 2 -subj "/CN=Untrusted CA" -keyout "$D/other.key" -out "$D/other_ca.pem"
mk req -newkey rsa:2048 -nodes -subj "/CN=localhost" -keyout "$D/server.key" -out "$D/server.csr"
mk x509 -req -in "$D/server.csr" -CA "$D/ca.pem" -CAkey "$D/ca.key" -CAcreateserial -days 2 -extfile "$D/ext.cnf" -out "$D/server.pem"
mk req -newkey rsa:2048 -nodes -subj "/CN=localhost" -keyout "$D/wrong.key" -out "$D/wrong.csr"
printf 'hello over TLS from openssl\n' > "$D/hello.txt"
# an independent TLS server: openssl s_server -WWW serves files of its working folder
PORT=$(( 20000 + RANDOM % 20000 ))
( cd "$D" && exec openssl s_server -accept "$PORT" -cert server.pem -key server.key -WWW -quiet ) > /dev/null 2>&1 &
SERVER=$!
for _ in $(seq 1 50); do
  (exec 3<>"/dev/tcp/127.0.0.1/$PORT") 2> /dev/null && break
  sleep 0.1
done
"$OK" build tls_client_server.okay -o "$D/prog" 2> "$D/cerr" || { echo "FAIL tls: did not compile: $(head -n 3 "$D/cerr")"; exit 1; }
if ! OKAY_TLS_DIR="$D" OKAY_TLS_PORT="$PORT" timeout 120 "$D/prog" > "$D/got" 2> "$D/goterr"; then
  echo "FAIL tls: exit code $? $(head -n 3 "$D/goterr")"
  diff "$D/got" tls_client_server.out | head -20
  exit 1
fi
if ! diff "$D/got" tls_client_server.out > "$D/diff"; then
  echo "FAIL tls: output differs:"
  head -40 "$D/diff"
  exit 1
fi
echo "tls: passed ($(wc -l < tls_client_server.out) lines)"

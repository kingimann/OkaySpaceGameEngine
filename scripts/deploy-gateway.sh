#!/usr/bin/env bash
# Deploy OkayGateway (docs/online/okay_gateway.md) to the Supabase project, one rollout step at a time, through the Supabase
# Management API (https://api.supabase.com, its public HTTP routes; no Supabase CLI or SDK needed). Nothing happens without
# --apply: by default each step prints what it would do.
#
#   SUPABASE_ACCESS_TOKEN=... bash scripts/deploy-gateway.sh <step> [--apply]
#
# Steps, in the order that keeps every released launcher working (the doc's "Rollout order"):
#   sql       1a. run docs/sql/gateway.sql (new tables and functions, storage rules current clients already follow)
#   secrets   1b. set the function's secrets from this shell's environment: OKAY_GATEWAY_KEY_PEPPER (required),
#                 OKAY_GATEWAY_CALLERS, OKAY_GATEWAY_ADMIN_IPS, OKAY_GATEWAY_ADMIN_MFA, OKAY_GATEWAY_CLIENT_IP (optional)
#   function  1c. deploy supabase/functions/okay-gateway (with session-ticket/bans.ts and ticket.ts, which it shares) with verify_jwt off
#   check     1d. call the public status route and print the answer
#   lockdown  3.  run docs/sql/gateway_lockdown.sql: ONLY after a launcher that sends admin actions to the gateway has been
#                 released and players have updated (step 2 is that release; nothing to run here)
#   audit         run gw_rls_audit() and print what it finds (an empty list is the goal)
#
# Settings: SUPABASE_ACCESS_TOKEN (a personal access token; from the environment only, never an argument, never printed),
# SUPABASE_PROJECT_REF (default: the project in config/public-account.json). The token goes to curl through a private temp
# file, so it is not on any command line. Secret values are read from the environment and sent in a private temp file too.
# Written for OkaySpace from the Supabase Management API documentation; no outside code.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
API="https://api.supabase.com/v1"
step="${1:-}"; apply=0
[ "${2:-}" = "--apply" ] && apply=1
die() { echo "deploy-gateway: $*" >&2; exit 1; }
case "$step" in sql|secrets|function|check|lockdown|audit) ;; *) sed -n '2,24p' "$0"; exit 2 ;; esac

REF="${SUPABASE_PROJECT_REF:-$(python3 -I -c 'import json,re,sys; u=json.load(open(sys.argv[1])).get("url",""); m=re.match(r"https://([a-z0-9]+)\.supabase\.co/?$", u); print(m.group(1) if m else "")' "$ROOT/config/public-account.json")}"
[[ "$REF" =~ ^[a-z0-9]{10,40}$ ]] || die "no project: set SUPABASE_PROJECT_REF"
PUBLIC="https://$REF.supabase.co"

TMP="$(mktemp -d)"; chmod 700 "$TMP"; trap 'rm -rf "$TMP"' EXIT
auth_config() {
    [ -n "${SUPABASE_ACCESS_TOKEN:-}" ] || die "set SUPABASE_ACCESS_TOKEN (a Supabase personal access token) in the environment"
    ( umask 077; printf 'header = "Authorization: Bearer %s"\n' "$SUPABASE_ACCESS_TOKEN" > "$TMP/auth.cfg" )
}
# curl with the token from the private file; prints the HTTP status, keeps the answer in $TMP/out
api() {   # method path [extra curl args...]
    local m="$1" p="$2"; shift 2
    curl -sS -o "$TMP/out" -w '%{http_code}' -K "$TMP/auth.cfg" -X "$m" "$API$p" "$@"
}
run_sql() {   # file
    local f="$1" code
    python3 -I -c 'import json,sys; print(json.dumps({"query": open(sys.argv[1]).read()}))' "$f" > "$TMP/q.json"
    if [ "$apply" -ne 1 ]; then echo "would run $(basename "$f") ($(wc -l < "$f") lines) on project $REF"; return 0; fi
    auth_config
    code=$(api POST "/projects/$REF/database/query" -H "Content-Type: application/json" --data-binary "@$TMP/q.json")
    [ "$code" = 200 ] || [ "$code" = 201 ] || die "running $(basename "$f") failed (HTTP $code): $(head -c 400 "$TMP/out")"
    echo "ran $(basename "$f") on project $REF"
}

case "$step" in
sql)      run_sql "$ROOT/docs/sql/gateway.sql" ;;
lockdown) run_sql "$ROOT/docs/sql/gateway_lockdown.sql" ;;
audit)
    printf 'set role service_role;\nselect * from public.gw_rls_audit();\n' > "$TMP/audit.sql"
    run_sql "$TMP/audit.sql"
    [ "$apply" -eq 1 ] && { python3 -I -c 'import json,sys; rows=json.load(open(sys.argv[1])); print(f"{len(rows)} finding(s)"); [print(" ", r) for r in rows]' "$TMP/out"; }
    ;;
secrets)
    [ -n "${OKAY_GATEWAY_KEY_PEPPER:-}" ] || die "set OKAY_GATEWAY_KEY_PEPPER (32+ random characters, e.g. from: python3 -c 'import secrets; print(secrets.token_urlsafe(32))')"
    [ "${#OKAY_GATEWAY_KEY_PEPPER}" -ge 32 ] || die "OKAY_GATEWAY_KEY_PEPPER is shorter than 32 characters"
    # names only are printed; values go into a private file
    python3 -I - "$TMP/secrets.json" <<'PY'
import json, os, sys
names = ["OKAY_GATEWAY_KEY_PEPPER", "OKAY_GATEWAY_CALLERS", "OKAY_GATEWAY_ADMIN_IPS", "OKAY_GATEWAY_ADMIN_MFA", "OKAY_GATEWAY_CLIENT_IP"]
out = [{"name": n, "value": os.environ[n]} for n in names if os.environ.get(n)]
if os.environ.get("OKAY_GATEWAY_CALLERS"):
    json.loads(os.environ["OKAY_GATEWAY_CALLERS"])   # must be JSON (the function ignores it otherwise)
fd = os.open(sys.argv[1], os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
with os.fdopen(fd, "w") as f: json.dump(out, f)
print("secrets to set: " + ", ".join(s["name"] for s in out))
PY
    if [ "$apply" -ne 1 ]; then echo "would set them on project $REF"; exit 0; fi
    auth_config
    code=$(api POST "/projects/$REF/secrets" -H "Content-Type: application/json" --data-binary "@$TMP/secrets.json")
    [ "$code" = 200 ] || [ "$code" = 201 ] || die "setting secrets failed (HTTP $code)"
    echo "secrets set on project $REF (values not shown)"
    ;;
function)
    F="$ROOT/supabase/functions"
    files=(okay-gateway/index.ts okay-gateway/gateway.ts okay-gateway/gwcrypto.ts okay-gateway/routes.ts okay-gateway/validate.ts
           session-ticket/bans.ts session-ticket/ticket.ts)
    for f in "${files[@]}"; do [ -f "$F/$f" ] || die "missing $f"; done
    python3 -I scripts/check_shipped_secrets.py "${files[@]/#/$F/}" >/dev/null || die "a secret-looking value is in the function's files"
    meta='{"entrypoint_path":"okay-gateway/index.ts","name":"okay-gateway","verify_jwt":false}'
    if [ "$apply" -ne 1 ]; then echo "would deploy okay-gateway to project $REF (verify_jwt off): ${files[*]}"; exit 0; fi
    auth_config
    args=(-F "metadata=$meta;type=application/json")
    for f in "${files[@]}"; do args+=(-F "file=@$F/$f;filename=$f;type=application/typescript"); done
    code=$(api POST "/projects/$REF/functions/deploy?slug=okay-gateway" "${args[@]}")
    [ "$code" = 200 ] || [ "$code" = 201 ] || die "deploy failed (HTTP $code): $(head -c 400 "$TMP/out")
If the Management API does not take this file layout, deploy with the Supabase command-line tool instead:
  supabase functions deploy okay-gateway --no-verify-jwt --project-ref $REF"
    echo "deployed okay-gateway to project $REF"
    ;;
check)
    url="$PUBLIC/functions/v1/okay-gateway/v1/public/status"
    if [ "$apply" -ne 1 ]; then echo "would GET $url"; exit 0; fi
    code=$(curl -sS -o "$TMP/out" -w '%{http_code}' "$url")
    echo "GET $url -> HTTP $code: $(head -c 300 "$TMP/out")"
    [ "$code" = 200 ] || exit 1
    ;;
esac

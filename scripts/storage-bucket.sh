# Source me: the bucket settings the release publishers share (scripts/publish-supabase.sh, publish-supabase-dev.sh,
# publish-supabase-downloads.sh). Never prints a key. Written from Supabase Storage's public API reference ("Update bucket":
# PUT /storage/v1/bucket/<id> with the bucket's settings as JSON); no SDK.
#
#   okay_raise_bucket_limit <project url> <bucket> <bytes> <service key>
#       sets the bucket's own file size limit (and keeps it public). 0 = the server took it; 1 = it did not (the caller warns and goes on:
#       the project-wide upload limit, set in Supabase > Settings > Storage, may still be lower, and only the owner can change that).
okay_raise_bucket_limit() {
    local code
    code=$(curl -sS -o /dev/null -w '%{http_code}' --max-time 60 -X PUT "$1/storage/v1/bucket/$2" \
        -H "Authorization: Bearer $4" -H "apikey: $4" -H "Content-Type: application/json" \
        -d "{\"id\":\"$2\",\"name\":\"$2\",\"public\":true,\"file_size_limit\":$3}" 2>/dev/null) || code=000
    [ "$code" = 200 ]
}
# okay_get_public <public bucket url> <path in bucket> <out file> [pause seconds, default 2] : 0 = read, 4 = the object is not there,
#   1 = could not be read (after 3 tries). (Supabase answers a missing object with HTTP 400 and "not_found" in the body, or 404.) The query
#   string and header keep a CDN copy out of it. publish-supabase-dev.sh and publish-app-build.sh read with it.
okay_get_public() {
    local code i
    for i in 1 2 3; do
        code="$(curl -sS -o "$3" -w '%{http_code}' --max-time 120 -H 'Cache-Control: no-cache' "$1/$2?nocache=$(date +%s)$RANDOM" 2>/dev/null || true)"
        case "$code" in
            200) return 0 ;;
            404) return 4 ;;
            400) if grep -qiE 'not.?found|does not exist' "$3" 2>/dev/null; then return 4; fi ;;
        esac
        [ "$i" = 3 ] || sleep "${4:-2}"
    done
    return 1
}
# okay_storage_post <storage api url> <bucket> <path> <file> <content-type> <cache seconds> <replace: 1 = may replace, 0 = must be new>
#   <response file> : uploads one object with the key in the caller's AUTH array and prints the HTTP status (000 = not reached).
okay_storage_post() {
    local up=()
    if [ "$7" = 1 ]; then up=(-H "x-upsert: true"); fi
    curl -sS -o "$8" -w '%{http_code}' --retry 3 --retry-all-errors -X POST "$1/object/$2/$3" "${AUTH[@]}" \
        ${up[@]+"${up[@]}"} -H "Content-Type: $5" -H "cache-control: max-age=$6" --data-binary @"$4" || echo 000
}
# okay_signing_seed_problem : why OKAY_UPDATE_SIGNING_SEED cannot be used (prints nothing when it can, or when it is unset and
#   REQUIRE_SIGNED is not 1). Never prints the seed.
okay_signing_seed_problem() {
    if [ -n "${OKAY_UPDATE_SIGNING_SEED:-}" ]; then
        [[ "$OKAY_UPDATE_SIGNING_SEED" =~ ^[0-9a-fA-F]{64}$ ]] || echo "OKAY_UPDATE_SIGNING_SEED is not 64 hex digits"
    elif [ "${REQUIRE_SIGNED:-0}" = 1 ]; then
        echo "REQUIRE_SIGNED=1 but OKAY_UPDATE_SIGNING_SEED is not set"
    fi
}

# okay_installer_refused_note <installer name> <size in bytes> : the one warning every publisher prints when the server refuses the installer
okay_installer_refused_note() {
    echo "WARNING: the server refused $1 ($(( $2 / 1048576 )) MB): raise the project's upload limit in Supabase > Settings > Storage, or the launcher offers Repair. Published without it." >&2
}

# ---- The S3 copy (the move to AWS, docs/platform/okay_backend.md section 20) -----------------------------------------------------------------
# While the move is on, every file a publisher uploads to Supabase is copied to Amazon S3 under "<bucket>/<path>" (scripts/s3_storage.py signs
# with our own SigV4 code, standard library only). It runs only when AWS_ACCESS_KEY_ID and AWS_SECRET_ACCESS_KEY are in the environment (GitHub
# secrets) and a region and bucket are known (config/backend.json "aws", or OKAY_S3_REGION / OKAY_S3_BUCKET); otherwise nothing changes.
# Supabase stays the record: a failed copy is a warning (the publish goes on; `okay backend migrate storage` fills it in later), unless
# S3_REQUIRED=1, which stops the publish. Never prints a key.
_okay_s3_py="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/s3_storage.py"
OKAY_S3_STATE=""; OKAY_S3_COPIED=0; OKAY_S3_FAILED=0
# okay_s3_on : 0 when the copy to S3 is set up (says so once), 1 when it is not (says nothing)
okay_s3_on() {
    if [ -z "$OKAY_S3_STATE" ]; then
        OKAY_S3_STATE=off
        if [ -n "${AWS_ACCESS_KEY_ID:-}" ] && [ -n "${AWS_SECRET_ACCESS_KEY:-}" ] && python3 -I "$_okay_s3_py" ready; then
            OKAY_S3_STATE=on
            echo "  (also copying every upload to Amazon S3: $(python3 -I "$_okay_s3_py" where))"
        fi
    fi
    [ "$OKAY_S3_STATE" = on ]
}
_okay_s3_fail() {   # _okay_s3_fail <what>
    OKAY_S3_FAILED=$((OKAY_S3_FAILED + 1))
    if [ "${S3_REQUIRED:-0}" = 1 ]; then echo "S3: $1 failed and S3_REQUIRED=1: stopping" >&2; exit 1; fi
    echo "WARNING: S3: $1 failed; Supabase has the file (copy it later with: okay backend migrate storage --from supabase --to aws)" >&2
}
# okay_s3_mirror <file> <key: bucket/path> <content-type> <cache seconds> : copy one uploaded file to S3 (nothing when the copy is not set up)
okay_s3_mirror() {
    okay_s3_on || return 0
    if python3 -I "$_okay_s3_py" put --file "$1" --key "$2" --type "$3" --cache "$4"; then OKAY_S3_COPIED=$((OKAY_S3_COPIED + 1)); else _okay_s3_fail "the copy of $2"; fi
}
# okay_s3_remove <key> ... : remove objects from S3 as they are removed from Supabase (nothing when the copy is not set up)
okay_s3_remove() {
    [ "$#" -gt 0 ] || return 0
    okay_s3_on || return 0
    local args=() k
    for k in "$@"; do args+=(--key "$k"); done
    python3 -I "$_okay_s3_py" delete "${args[@]}" || _okay_s3_fail "removing $# old file(s)"
}
# okay_s3_summary : one line at the end of a publish (nothing when the copy is not set up)
okay_s3_summary() {
    [ "$OKAY_S3_STATE" = on ] || return 0
    echo "S3 copy: $OKAY_S3_COPIED file(s) copied, $OKAY_S3_FAILED problem(s)"
}

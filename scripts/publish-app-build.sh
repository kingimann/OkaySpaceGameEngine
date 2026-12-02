#!/usr/bin/env bash
# Publish one build of the OkaySpace app (the Rust app: an iPhone .ipa or an Android .apk) to our own Supabase project, and list it in the
# app versions list the app checks at start (engine/src/CApi/Updates.cpp; docs/design/live_updates.md "The app's own updates"). Run by
# .github/workflows/ios-build.yml and ci.yml's android-build job when they are started BY HAND on main with "publish" ticked; never on a branch.
#
#   SUPABASE_SERVICE_KEY=...  scripts/publish-app-build.sh --platform android --file OkaySpace.apk --version 1.0.0 --build 42 [--notes-file F]
#                                                          [--minimum 1.0.0 --minimum-build 30]
#
# What it writes (public bucket "releases", which the release publisher already made; nothing else is ever written, read assert_app):
#   app/<platform>/<build>/<file name>   the build. Uploaded WITHOUT x-upsert: the storage service refuses to replace a file that is there, so a
#                                        published build never changes (CLAUDE.md rule 12). Read back and its SHA-256 compared before it is listed.
#   app/versions.json                    the list (scripts/versions_index.py app): this platform's entry replaced by this build with its size and
#                                        SHA-256, the other platforms kept. Written LAST, so the app never sees a build whose file is not there.
#                                        A build number that is not above the listed one is refused (nothing is written).
#   app/versions.json.sig                its ed25519 signature (scripts/sign_index.py, the same key and format as the launcher's list), when
#                                        OKAY_UPDATE_SIGNING_SEED is set. Apps built with OKAY_UPDATE_TRUSTED_KEYS refuse an unsigned list.
# It never touches the launcher's files (versions.json, VERSION.txt, v<ver>/, dev/). Keys come from the environment only; never trace this
# script (it refuses `set -x` while a key is set). Written for this repository from Supabase Storage's public REST API reference.
#
# Options (environment): SUPABASE_URL (default: OKAY_DEFAULT_ACCOUNT_URL, then config/public-account.json), SUPABASE_SERVICE_KEY,
# OKAY_UPDATE_SIGNING_SEED (optional), REQUIRE_SIGNED=1 (stop instead of publishing unsigned), MAX_MB (default 200), DRY_RUN=1 (check, upload nothing).
set -euo pipefail
cd "$(dirname "$0")/.."

die() { echo "publish-app-build: $*" >&2; exit 1; }
note() { echo "publish-app-build: $*" >&2; }
case "$-" in *x*)
    if [ -v SUPABASE_SERVICE_KEY ] || [ -v OKAY_UPDATE_SIGNING_SEED ]; then die "refusing to run with 'set -x' while a key is set (the trace would print it)"; fi;;
esac

PLATFORM=""; FILE=""; VERSION=""; BUILD=""; NOTES_FILE=""; MINIMUM=""; MINIMUM_BUILD=""
while [ $# -gt 0 ]; do
    case "$1" in
        --platform) PLATFORM="${2:-}"; shift 2 ;;
        --file) FILE="${2:-}"; shift 2 ;;
        --version) VERSION="${2:-}"; shift 2 ;;
        --build) BUILD="${2:-}"; shift 2 ;;
        --notes-file) NOTES_FILE="${2:-}"; shift 2 ;;
        --minimum) MINIMUM="${2:-}"; shift 2 ;;
        --minimum-build) MINIMUM_BUILD="${2:-}"; shift 2 ;;
        *) die "unknown option $1" ;;
    esac
done
case "$PLATFORM" in ios-test|android|web) ;; *) die "--platform must be ios-test, android or web" ;; esac
[ -f "$FILE" ] && [ -s "$FILE" ] || die "--file must be the built .ipa / .apk"
[[ "$VERSION" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || die "--version must be three numbers (1.0.0)"
[[ "$BUILD" =~ ^[1-9][0-9]{0,9}$ ]] || die "--build must be a whole number above 0"
[ -z "$MINIMUM_BUILD" ] || [[ "$MINIMUM_BUILD" =~ ^[0-9]{1,10}$ ]] || die "--minimum-build must be a whole number"
NAME="$(basename "$FILE")"
[[ "$NAME" =~ ^[A-Za-z0-9._-]+\.(ipa|apk|zip)$ ]] || die "the file name '$NAME' must be letters, digits, . _ - and end in .ipa, .apk or .zip"
case "$PLATFORM:$NAME" in ios-test:*.ipa|android:*.apk|web:*) ;; *) die "a $PLATFORM build cannot be '$NAME'" ;; esac
. scripts/storage-bucket.sh
seed_problem="$(okay_signing_seed_problem)"
[ -z "$seed_problem" ] || die "$seed_problem"

# Our project: SUPABASE_URL, else OKAY_DEFAULT_ACCOUNT_URL, else config/public-account.json (http only for a test server on this machine).
. scripts/public-account.sh
SUPABASE_URL="$(okay_publish_url)"
[[ "$SUPABASE_URL" =~ ^(https://[a-z0-9]+\.supabase\.co|http://127\.0\.0\.1:[0-9]+)$ ]] || die "SUPABASE_URL must be https://<project>.supabase.co"
BUCKET=releases
API="$SUPABASE_URL/storage/v1"
PUBLIC="$API/object/public/$BUCKET"
MAX_MB="${MAX_MB:-200}"
SIZE=$(stat -c %s "$FILE")
[ "$SIZE" -le $((MAX_MB * 1024 * 1024)) ] || die "$NAME is $((SIZE / 1048576)) MB, over the $MAX_MB MB limit"
SHA="$(sha256sum "$FILE" | cut -d' ' -f1)"
OBJ="app/$PLATFORM/$BUILD/$NAME"
URL="$PUBLIC/$OBJ"

assert_app() {   # nothing outside app/ is ever written
    case "$1" in
        app/versions.json|app/versions.json.sig) ;;
        app/*/*/*) [[ "$1" =~ ^app/(ios-test|android|web)/[1-9][0-9]{0,9}/[A-Za-z0-9._-]+$ ]] || die "internal error: refusing the path '$1'" ;;
        *) die "internal error: refusing to write outside app/ ('$1')" ;;
    esac
}

T="$(mktemp -d)"; RESP="$T/resp"; trap 'rm -rf "$T"' EXIT
# get_public <path> <out>: 0 = read, 4 = not there, 1 = could not be read (storage-bucket.sh okay_get_public)
get_public() { okay_get_public "$PUBLIC" "$1" "$2"; }

# The list as it is now, and the new one (every refusal happens here, before anything is written).
set +e; get_public app/versions.json "$T/old.json"; rc=$?; set -e
case "$rc" in
    0) EXISTING=(--existing "$T/old.json") ;;
    4) EXISTING=(); note "no app/versions.json yet: this is the first app build listed" ;;
    *) die "app/versions.json could not be read from $SUPABASE_URL; nothing was written" ;;
esac
NOTES=()
[ -n "$NOTES_FILE" ] && NOTES=(--notes-file "$NOTES_FILE")
python3 -I scripts/versions_index.py app ${EXISTING[@]+"${EXISTING[@]}"} --platform "$PLATFORM" --version "$VERSION" --build "$BUILD" \
    --file "$FILE" --url "$URL" --date "$(date -u +%F)" ${NOTES[@]+"${NOTES[@]}"} --minimum "$MINIMUM" --minimum-build "$MINIMUM_BUILD" \
    --out "$T/new.json" || die "the app versions list refused this build (see above); nothing was written"
set +e; get_public "$OBJ" "$T/there"; rc=$?; set -e
[ "$rc" = 4 ] || die "$OBJ is already on the server (or could not be checked): a published build is never replaced. Start a new build"
echo "Publishing the $PLATFORM app, version $VERSION build $BUILD ($((SIZE / 1024)) KB, SHA-256 ${SHA:0:16}...) to $SUPABASE_URL"
if [ "${DRY_RUN:-0}" = 1 ]; then echo "DRY_RUN: everything checks out; nothing uploaded."; cat "$T/new.json"; exit 0; fi

KEY="${SUPABASE_SERVICE_KEY:-}"
[ -n "$KEY" ] || die "set SUPABASE_SERVICE_KEY: app builds are uploaded with a key from the environment"
AUTH=(-H "Authorization: Bearer $KEY" -H "apikey: $KEY")
upload() {   # upload <file> <path> <content-type> <cache seconds> <replace: 1 = may replace, 0 = must be new>
    assert_app "$2"
    local code
    code="$(okay_storage_post "$API" "$BUCKET" "$2" "$1" "$3" "$4" "$5" "$RESP")"
    [ "$code" != 000 ] || die "upload of $2 failed (the server could not be reached)"
    [ "$code" = 200 ] || die "upload of $2 failed ($code): $(head -c 400 "$RESP")"
    echo "  uploaded $2"
    okay_s3_mirror "$1" "$BUCKET/$2" "$3" "$4"   # (the move to AWS: the same file to S3 when its keys are set; storage-bucket.sh)
}

# 1. the build (never replacing one), read back and compared
if [ "$SIZE" -gt $((100 * 1024 * 1024)) ]; then
    okay_raise_bucket_limit "$SUPABASE_URL" "$BUCKET" $((MAX_MB * 1024 * 1024)) "$KEY" || note "WARNING: could not raise the bucket's file size limit; going on"
fi
upload "$FILE" "$OBJ" application/octet-stream 31536000 0
get_public "$OBJ" "$T/back.bin" || die "$OBJ cannot be read back from the bucket; the list was NOT changed"
[ "$(sha256sum "$T/back.bin" | cut -d' ' -f1)" = "$SHA" ] || die "the published $OBJ is not the file that was uploaded; the list was NOT changed"
# 2. the list LAST, then its signature; both read back and checked
upload "$T/new.json" app/versions.json application/json 30 1
if [ -n "${OKAY_UPDATE_SIGNING_SEED:-}" ]; then
    python3 -I scripts/sign_index.py sign --file "$T/new.json" --out "$T/new.json.sig" >/dev/null || die "could not sign app/versions.json"
    upload "$T/new.json.sig" app/versions.json.sig text/plain 30 1
    PUB="$(python3 -I scripts/sign_index.py pubkey)" || die "could not derive the public key"
    get_public app/versions.json "$T/lb.json" && get_public app/versions.json.sig "$T/lb.sig" || die "the published list cannot be read back"
    python3 -I scripts/sign_index.py verify --file "$T/lb.json" --sig "$T/lb.sig" --pub "$PUB" >/dev/null ||
        die "the published app/versions.json does not verify against its published signature"
    echo "  signed app/versions.json (public key ${PUB:0:16}...)"
else
    note "WARNING: app/versions.json is published UNSIGNED (OKAY_UPDATE_SIGNING_SEED is not set): apps built with OKAY_UPDATE_TRUSTED_KEYS will refuse it"
fi
okay_s3_summary
echo "Done: the $PLATFORM app build $BUILD is listed at $PUBLIC/app/versions.json"
[ -z "${GITHUB_STEP_SUMMARY:-}" ] || printf '**The %s app (version %s, build %s) is published.** Apps on this platform will offer it at their next start.\n' \
    "$PLATFORM" "$VERSION" "$BUILD" >> "$GITHUB_STEP_SUMMARY"

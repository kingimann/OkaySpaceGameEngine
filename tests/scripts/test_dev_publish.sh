#!/usr/bin/env bash
# scripts/publish-supabase-dev.sh (the test builds' publisher) against a FAKE storage server (tests/scripts/fake_storage.py, loopback only), and
# the real release publisher's refusals of what it must never publish. Nothing here touches the network or a real key: the key below is a made-up
# string, and the signing key is made fresh by scripts/sign_index.py genkey.
#
# What it proves (the rules of docs/release/release_channels.md "Test builds"):
#   * a test build writes ONLY under dev/ (every request is in the fake's log), never VERSION.txt, NOTES.txt, LTS.txt, versions.json or anything else at
#     the bucket root, never touches the bucket itself; the real release files are byte for byte what they were;
#   * the list goes up before DEV.txt, DEV.txt is last, an unsigned list is a warning and a signed one verifies;
#   * a version that exists, a version whose folder has leftovers, a damaged list, a stale base release, a three-number version, a missing file,
#     a missing Browser / Script Editor / Visual Script program, a bad branch / commit / key / setting are refused with NOTHING written;
#   * only the newest DEV_KEEP builds stay; old ones and leftovers of a half publish are deleted, only under dev/v<ver>/, and stay listed as gone;
#   * the key and the signing seed never appear in any output, log or object;
#   * scripts/publish-supabase.sh refuses CHANNEL=dev and a four-number version;
#   * the installer and the per-file list (dev-build.yml makes both) go up under dev/v<ver>/ and into dev/versions.json with their checksums; a
#     build without them is listed without them (so the launcher never offers an installer that is not there); a bad one is refused.
#   * the move to AWS: with AWS keys set (made-up ones, a loopback fake S3: tests/scripts/fake_s3.py), every uploaded file is also copied to S3
#     under releases/<path>, signed, the same bytes, and old builds are removed there too; a refused copy is a warning (Supabase stays the
#     record) unless S3_REQUIRED=1; with no keys nothing is sent to S3; the secret key never appears in any output.
export OKAY_DEFAULT_ACCOUNT_URL=https://abcdefghij.supabase.co   # (an override; without it the scripts read config/public-account.json)
set -uo pipefail
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
# Whatever the machine that runs this has in its environment (a real key on the publisher's machine!) must never reach these scripts.
unset AWS_ACCESS_KEY_ID AWS_SECRET_ACCESS_KEY AWS_SESSION_TOKEN AWS_REGION OKAY_S3_REGION OKAY_S3_BUCKET OKAY_S3_ENDPOINT S3_REQUIRED
unset SUPABASE_SERVICE_KEY SUPABASE_ACCESS_TOKEN OKAY_UPDATE_SIGNING_SEED REQUIRE_SIGNED DRY_RUN DEV_KEEP DEV_BRANCH DEV_SHA DEV_NOTE DIST_DIR BUCKET MAX_MB INSTALLER_MAX_MB CHANNEL KEEP NOTES_FILE WHATS_NEW
T="$(mktemp -d)"
KEY="test-key-not-real"
SERVER_PID=""
fail=0
bad() { echo "FAIL: $*"; fail=1; }
S3_PID=""
cleanup() { [ -n "$SERVER_PID" ] && kill "$SERVER_PID" 2>/dev/null; [ -n "$S3_PID" ] && kill "$S3_PID" 2>/dev/null; rm -rf "$T"; }
trap cleanup EXIT

python3 -I "$REPO/tests/scripts/fake_storage.py" --root "$T/store" --log "$T/requests.log" --key "$KEY" --port-file "$T/port" --control "$T/control.json" &
SERVER_PID=$!
for _ in $(seq 1 100); do [ -s "$T/port" ] && break; sleep 0.1; done
[ -s "$T/port" ] || { echo "FAIL: the fake storage server did not start"; exit 1; }
export SUPABASE_URL="http://127.0.0.1:$(cat "$T/port")"

REL="$T/store/releases"
# The programs of their own every build ships in Tools/ and publishes with a checksum (launcher/UpdaterCore.hpp PlanTools installs them).
# okay.exe (the engine's command line) since 2026-12-01: the editor's "Connect to Claude" starts `okay mcp` from Tools/.
TOOLS="OkaySpaceBrowser.exe OkaySpaceScriptEditor.exe OkaySpaceVisualScript.exe OkayConsole.exe okay.exe"
SHA=0123456789abcdef0123456789abcdef01234567

# ---- helpers -------------------------------------------------------------------------------------------------------------------------
reset_store() {   # an empty bucket that holds a published release: 2.876.0 with its files and the real list
    rm -rf "$T/store"; mkdir -p "$REL/v2.876.0"
    printf '2.876.0\n' > "$REL/VERSION.txt"
    printf -- '- the release notes\n' > "$REL/NOTES.txt"
    printf '2.850.1\n' > "$REL/LTS.txt"
    printf '{"schema": 1, "latest": "2.876.0", "versions": []}\n' > "$REL/versions.json"
    printf 'okay-sig1 %s\n' "$(printf '0%.0s' $(seq 1 128))" > "$REL/versions.json.sig"
    for n in OkaySpace.exe OkayEngine.exe OkaySpacePlayer.exe; do printf 'MZ release %s' "$n" > "$REL/v2.876.0/$n"; done
    : > "$T/requests.log"
    rm -f "$T/control.json"   # (no refusals, no upload limit: the fake's defaults)
}
mkdist() {   # mkdist <version> : a fake build output
    rm -rf "$T/dist"; mkdir -p "$T/dist/Tools"
    printf 'MZ launcher %s' "$1" > "$T/dist/OkaySpace.exe"
    printf 'MZ editor %s %s' "$1" "$(head -c 300 /dev/zero | tr '\0' x)" > "$T/dist/Tools/OkayEngine.exe"
    printf 'MZ player %s' "$1" > "$T/dist/Tools/OkaySpacePlayer.exe"
    for n in $TOOLS; do printf 'MZ tool %s %s' "$n" "$1" > "$T/dist/Tools/$n"; done
    printf '%s\n' "$1" > "$T/dist/VERSION.txt"
}
fp_all()    { ( cd "$T/store" && find . -type f | LC_ALL=C sort | xargs -r sha256sum | sha256sum | cut -c1-64 ); }
fp_stable() { ( cd "$T/store" && find . -path ./releases/dev -prune -o -type f -print | LC_ALL=C sort | xargs -r sha256sum | sha256sum | cut -c1-64 ); }
writes()    { grep -E '^(POST /storage/v1/(object/releases/|bucket)|DELETE )' "$T/requests.log" || true; }
publish() {   # publish [-u NAME ...] [ENV=VALUE ...] : runs the dev publisher (-u leaves a default out), output in $T/out.txt, prints the exit code
    local defaults=(DIST_DIR="$T/dist" DEV_BRANCH=claude/walk-vs-run DEV_SHA="$SHA" DEV_NOTE="try the new run speed" SUPABASE_SERVICE_KEY="$KEY" READ_RETRY_SECONDS=0)
    local drop=() use=() e d skip
    while [ "${1:-}" = "-u" ]; do drop+=("$2"); shift 2; done
    for e in "${defaults[@]}"; do
        skip=0
        for d in ${drop[@]+"${drop[@]}"}; do [ "${e%%=*}" = "$d" ] && skip=1; done
        [ "$skip" = 1 ] || use+=("$e")
    done
    env "${use[@]}" "$@" bash "$REPO/scripts/publish-supabase-dev.sh" > "$T/out.txt" 2>&1
    echo $?
}
out() { cat "$T/out.txt"; }
expect_refused() {   # expect_refused <what> <exit code> <text the message must contain> : nothing may have been written
    local what="$1" code="$2" text="$3"
    [ "$code" -ne 0 ] || bad "$what: expected a refusal, got exit 0"
    out | grep -qF -- "$text" || bad "$what: the message does not say '$text' (output: $(out | tr '\n' '|' | cut -c1-300))"
    [ -z "$(writes)" ] || bad "$what: something was written: $(writes | head -3 | tr '\n' '|')"
}

# ---- 1. a dry run needs no key and writes nothing ---------------------------------------------------------------------------------------
reset_store; mkdist 2.876.0.17
before="$(fp_all)"
code="$(publish -u SUPABASE_SERVICE_KEY DRY_RUN=1)"
[ "$code" = 0 ] || bad "dry run: exit $code ($(out | tail -3 | tr '\n' '|'))"
out | grep -qF "DRY_RUN would write, and only these:" || bad "dry run: no list of what would be written"
for want in "dev/v2.876.0.17/OkaySpace.exe" "dev/v2.876.0.17/OkayEngine.exe" "dev/v2.876.0.17/OkaySpacePlayer.exe" "dev/versions.json" "dev/NOTES-DEV.txt" "dev/DEV.txt" \
            "dev/v2.876.0.17/OkaySpaceBrowser.exe" "dev/v2.876.0.17/OkaySpaceScriptEditor.exe" "dev/v2.876.0.17/OkaySpaceVisualScript.exe" \
            "dev/v2.876.0.17/OkayConsole.exe" "dev/v2.876.0.17/okay.exe"; do
    out | grep -qF "  $want" || bad "dry run: '$want' is not in the list"
done
out | sed -n '/would write/,$p' | grep -E '^  ' | grep -vE '^  (dev/|\(delete\) dev/)' && bad "dry run: it lists a path outside dev/"
[ -z "$(writes)" ] || bad "dry run: it wrote ($(writes | head -2 | tr '\n' '|'))"
[ "$(fp_all)" = "$before" ] || bad "dry run: the store changed"

# ---- 2. a first publish: only dev/, in order, the real release untouched ------------------------------------------------------------------
reset_store; mkdist 2.876.0.17
stable_before="$(fp_stable)"
# What changed since the release (fast_release.py gather writes this in dev-build.yml): only those PRs, grouped (owner, 2026-12-01).
printf '%s' '{"changes": [{"pr": 31, "title": "Add rope physics (#31)", "files": ["engine/rope.cpp"]}, {"pr": 32, "title": "Lint: tidy (#32)", "files": ["scripts/lint.py"]}]}' > "$T/changes.json"
code="$(publish WHATS_NEW="$T/changes.json")"
[ "$code" = 0 ] || bad "first publish: exit $code ($(out | tail -4 | tr '\n' '|'))"
sed -n '4,6p' "$REL/dev/NOTES-DEV.txt" | tr '\n' '|' | grep -qxF 'New:|- Add rope physics|Plus 1 behind-the-scenes change.|' ||
    bad "first publish: NOTES-DEV.txt does not list the changes grouped: $(tr '\n' '|' < "$REL/dev/NOTES-DEV.txt")"
grep -qF "What's in this build" "$REL/dev/NOTES-DEV.txt" && bad "first publish: NOTES-DEV.txt still lists the whole release"
out | grep -qF "UNSIGNED" || bad "first publish: no warning that the list is unsigned"
out | grep -qF "Test build of walk-vs-run (0123456)" || bad "first publish: the title is not said"
[ "$(fp_stable)" = "$stable_before" ] || bad "first publish: a REAL release file changed"
for f in dev/v2.876.0.17/OkaySpace.exe dev/v2.876.0.17/OkayEngine.exe dev/v2.876.0.17/OkaySpacePlayer.exe dev/versions.json dev/NOTES-DEV.txt dev/DEV.txt \
         dev/v2.876.0.17/OkaySpaceBrowser.exe dev/v2.876.0.17/OkaySpaceScriptEditor.exe dev/v2.876.0.17/OkaySpaceVisualScript.exe \
         dev/v2.876.0.17/OkayConsole.exe dev/v2.876.0.17/okay.exe; do
    [ -s "$REL/$f" ] || bad "first publish: $f was not written"
done
[ "$(cat "$REL/dev/DEV.txt" 2>/dev/null)" = "2.876.0.17" ] || bad "first publish: DEV.txt does not say 2.876.0.17"
[ -f "$REL/dev/versions.json.sig" ] && bad "first publish: a signature appeared with no signing key"
w="$(writes)"
[ -n "$w" ] || bad "first publish: nothing was written?"
echo "$w" | grep -vE '^POST /storage/v1/object/releases/dev/[A-Za-z0-9._/-]+ 200$' && bad "first publish: a write outside dev/ (or a failed one)"
echo "$w" | grep -qE '/bucket' && bad "first publish: it touched the bucket itself"
echo "$w" | grep -E 'VERSION\.txt|NOTES\.txt|LTS\.txt|NOTES-LTS' | grep -v 'dev/' && bad "first publish: it wrote a release-feed name"
first_idx="$(echo "$w" | grep -n 'dev/versions.json ' | head -1 | cut -d: -f1)"; notes_idx="$(echo "$w" | grep -n 'NOTES-DEV.txt' | head -1 | cut -d: -f1)"
head_idx="$(echo "$w" | grep -n 'dev/DEV.txt' | head -1 | cut -d: -f1)"; last_idx="$(echo "$w" | wc -l)"
[ -n "$first_idx" ] && [ -n "$notes_idx" ] && [ -n "$head_idx" ] && [ "$first_idx" -lt "$notes_idx" ] && [ "$notes_idx" -lt "$head_idx" ] || bad "first publish: the order is not list, notes, DEV.txt"
[ "$head_idx" = "$last_idx" ] || bad "first publish: DEV.txt is not the last write"
echo "$w" | head -3 | grep -qE 'dev/v2\.876\.0\.17/' || bad "first publish: the build's files are not uploaded first"
python3 -I - "$REL/dev/versions.json" "$T/dist" <<'PY' || bad "first publish: the list is not what the launcher reads"
import json, sys, hashlib, os
j = json.load(open(sys.argv[1])); d = sys.argv[2]
assert j["schema"] == 1 and j["dev"] == "2.876.0.17" and "latest" not in j and "lts" not in j and "archive" not in j, j
e = j["versions"][0]
assert e["version"] == "2.876.0.17" and e["channel"] == "dev" and e["inBucket"] is True and e["branch"] == "claude/walk-vs-run" and e["sha"] == "0123456789abcdef0123456789abcdef01234567", e
for name, rel in (("OkaySpace.exe", "OkaySpace.exe"), ("OkayEngine.exe", "Tools/OkayEngine.exe"), ("OkaySpacePlayer.exe", "Tools/OkaySpacePlayer.exe"),
                  ("OkaySpaceBrowser.exe", "Tools/OkaySpaceBrowser.exe"), ("OkaySpaceScriptEditor.exe", "Tools/OkaySpaceScriptEditor.exe"),
                  ("OkaySpaceVisualScript.exe", "Tools/OkaySpaceVisualScript.exe"), ("OkayConsole.exe", "Tools/OkayConsole.exe"),
                  ("okay.exe", "Tools/okay.exe")):
    data = open(os.path.join(d, rel), "rb").read()
    assert e["files"][name] == {"size": len(data), "sha256": hashlib.sha256(data).hexdigest()}, name
assert "OkaySpace-Setup.exe" not in e["files"] and "install-manifest.json" not in e["files"], "a build without an installer must not list one"
PY
head -1 "$REL/dev/NOTES-DEV.txt" | grep -qxF "Test build of walk-vs-run (0123456)" || bad "first publish: NOTES-DEV.txt does not start with the title"
grep -q "$KEY" "$T/out.txt" && bad "first publish: the key is in the output"
grep -rqF "$KEY" "$T/store" && bad "first publish: the key is stored in an object"
grep -qF "$KEY" "$T/requests.log" && bad "first publish: the key is in the request log"
snap_one="$(fp_all)"

# ---- 2b. a dry run refuses a version that is already listed too (it reads the public list), and writes nothing -------------------------------------
: > "$T/requests.log"
code="$(publish -u SUPABASE_SERVICE_KEY DRY_RUN=1)"
expect_refused "a dry run of a version that is already listed" "$code" "already"

# ---- 3. the same version again: refused, nothing written ------------------------------------------------------------------------------------
: > "$T/requests.log"
code="$(publish)"
expect_refused "the same version again" "$code" "already"
[ "$(fp_all)" = "$snap_one" ] || bad "the same version again: the store changed"

# ---- 4. the next build with room for one: the old one goes, only under dev/, and stays listed as gone ---------------------------------------------
mkdist 2.876.0.18; : > "$T/requests.log"
code="$(publish DEV_KEEP=1)"
[ "$code" = 0 ] || bad "second publish: exit $code ($(out | tail -4 | tr '\n' '|'))"
[ ! -e "$REL/dev/v2.876.0.17" ] || bad "second publish: the old build was not removed"
[ -s "$REL/dev/v2.876.0.18/OkayEngine.exe" ] || bad "second publish: the new build is missing"
[ "$(fp_stable)" = "$stable_before" ] || bad "second publish: a REAL release file changed"
grep -E '^DELETE ' "$T/requests.log" | grep -qv '^DELETE /storage/v1/object/releases 200$' && bad "second publish: a delete was not the expected one"
python3 -I - "$REL/dev/versions.json" <<'PY' || bad "second publish: the list does not say which builds are gone"
import json, sys
j = json.load(open(sys.argv[1]))
by = {e["version"]: e for e in j["versions"]}
assert j["dev"] == "2.876.0.18" and by["2.876.0.18"]["inBucket"] is True and by["2.876.0.17"]["inBucket"] is False, by
assert list(by) == ["2.876.0.18", "2.876.0.17"], list(by)
PY
echo "$(cat "$REL/dev/DEV.txt")" | grep -qx "2.876.0.18" || bad "second publish: DEV.txt is not the newest"
# the number of a removed build is never used again
mkdist 2.876.0.17; : > "$T/requests.log"; snap_two="$(fp_all)"
code="$(publish)"
expect_refused "a removed build's number again" "$code" "already"
[ "$(fp_all)" = "$snap_two" ] || bad "a removed build's number again: the store changed"

# ---- 5. leftovers of a publish that stopped half way are cleaned up ------------------------------------------------------------------------------
mkdist 2.876.0.19; mkdir -p "$REL/dev/v2.876.0.5"; printf 'MZ leftover' > "$REL/dev/v2.876.0.5/OkaySpace.exe"; : > "$T/requests.log"
code="$(publish)"
[ "$code" = 0 ] || bad "leftover clean-up: exit $code ($(out | tail -3 | tr '\n' '|'))"
[ ! -e "$REL/dev/v2.876.0.5" ] || bad "leftover clean-up: the leftover folder stayed"
[ -s "$REL/dev/v2.876.0.18/OkaySpace.exe" ] && [ -s "$REL/dev/v2.876.0.19/OkaySpace.exe" ] || bad "leftover clean-up: a kept build was removed"
[ "$(fp_stable)" = "$stable_before" ] || bad "leftover clean-up: a REAL release file changed"

# ---- 6. what must be refused, with nothing written ----------------------------------------------------------------------------------------------
refuse_case() {   # refuse_case <label> <text the message must contain> [ENV=VALUE ...]  (the store and the build are set up by the caller)
    local label="$1" text="$2"; shift 2
    : > "$T/requests.log"; local fp; fp="$(fp_all)"
    local code; code="$(publish "$@")"
    expect_refused "$label" "$code" "$text"
    [ "$(fp_all)" = "$fp" ] || bad "$label: the store changed"
}
reset_store
for badver in 2.876.0 2.876.0.0 2.876.0.5.1 v2.876.0.5 2.876.0.030; do
    mkdist "$badver"; refuse_case "the version $badver" "FOUR numbers"
done
mkdist 2.876.0.30;  rm "$T/dist/Tools/OkayEngine.exe"; refuse_case "a missing program (no checksum)" "missing"
for n in $TOOLS; do   # a build without the Browser, Script Editor or Visual Script program never goes out (the launcher would say "not installed")
    mkdist 2.876.0.30; rm "$T/dist/Tools/$n"; refuse_case "a missing $n" "missing $T/dist/Tools/$n"
done
mkdist 2.876.0.30;  printf 'not a program' > "$T/dist/Tools/OkaySpaceBrowser.exe"; refuse_case "a tool that is not a Windows program" "isn't a Windows program"
mkdist 2.876.0.30;  printf 'not a program' > "$T/dist/OkaySpace.exe"; refuse_case "a file that is not a Windows program" "isn't a Windows program"
mkdist 2.876.0.30;  refuse_case "a bad branch" "refused" DEV_BRANCH='a b;rm -rf /'
refuse_case "an empty branch" "refused" DEV_BRANCH=
refuse_case "a bad commit" "refused" DEV_SHA=xyz
refuse_case "a branch that climbs out of its place" "refused" DEV_BRANCH='../../etc'
refuse_case "a branch that looks like an option" "refused" DEV_BRANCH='--evil'
refuse_case "a keep of 0" "DEV_KEEP" DEV_KEEP=0
refuse_case "a keep of 11" "DEV_KEEP" DEV_KEEP=11
refuse_case "a signature that is required but cannot be made" "REQUIRE_SIGNED" REQUIRE_SIGNED=1
refuse_case "a bad signing key" "64 hex digits" OKAY_UPDATE_SIGNING_SEED=not-a-seed
refuse_case "no key" "SUPABASE_SERVICE_KEY" -u SUPABASE_SERVICE_KEY
refuse_case "a wrong key" "could not list" SUPABASE_SERVICE_KEY=another-key-not-real
reset_store; printf '2.877.0\n' > "$REL/VERSION.txt"; mkdist 2.876.0.30
refuse_case "a base release that is no longer the newest" "Start a new test build"
reset_store; rm "$REL/VERSION.txt"
refuse_case "no release published yet" "no release is published yet"
reset_store; mkdir -p "$REL/dev/v2.876.0.30"; printf 'MZ half' > "$REL/dev/v2.876.0.30/OkaySpace.exe"
refuse_case "leftover files of this very version" "already has files"
reset_store; mkdir -p "$REL/dev"; printf '{ nope' > "$REL/dev/versions.json"
refuse_case "a damaged list on the server" "nothing was changed"
reset_store
# a trace would print the key: refused when a key is set
: > "$T/requests.log"
env DIST_DIR="$T/dist" DEV_BRANCH=main DEV_SHA="$SHA" SUPABASE_SERVICE_KEY="$KEY" bash -x "$REPO/scripts/publish-supabase-dev.sh" > "$T/out.txt" 2>&1
[ $? -ne 0 ] || bad "bash -x with a key set was not refused"
grep -qF "refusing to run with 'set -x'" "$T/out.txt" || bad "bash -x: the refusal is not explained"
grep -qF "$KEY" "$T/out.txt" && bad "bash -x: the key is in the trace"
[ -z "$(writes)" ] || bad "bash -x: something was written"

# ---- 6b. a note that looks like an option is only text (and is cleaned like any other) ---------------------------------------------------------------
reset_store; mkdist 2.876.0.40
code="$(publish DEV_NOTE='--rf -x try [this] now')"
[ "$code" = 0 ] || bad "a note that starts with dashes: exit $code ($(out | tail -3 | tr '\n' '|'))"
sed -n 2p "$REL/dev/NOTES-DEV.txt" | grep -qxF -- "--rf -x try [this] now" || bad "a note that starts with dashes is not kept as text: $(sed -n 2p "$REL/dev/NOTES-DEV.txt" 2>/dev/null)"

# ---- 7. a signed publish: the signature verifies, the seed never shows ---------------------------------------------------------------------------------
reset_store; mkdist 2.876.0.31; stable_seven="$(fp_stable)"
keys="$(python3 -I "$REPO/scripts/sign_index.py" genkey)"
SEED="$(printf '%s\n' "$keys" | sed -n 's/^OKAY_UPDATE_SIGNING_SEED=//p')"; PUB="$(printf '%s\n' "$keys" | sed -n 's/^OKAY_UPDATE_TRUSTED_KEYS=//p')"
[ ${#SEED} = 64 ] && [ ${#PUB} = 64 ] || bad "signing: could not make a throwaway key"
code="$(publish OKAY_UPDATE_SIGNING_SEED="$SEED" GITHUB_STEP_SUMMARY="$T/summary.md" DEV_NOTE='see [x](http://evil.invalid) <b>hi</b>')"
[ "$code" = 0 ] || bad "signed publish: exit $code ($(out | tail -4 | tr '\n' '|'))"
grep -qF "Get test builds" "$T/summary.md" && grep -qF "v2.876.0.31" "$T/summary.md" && grep -qF "walk-vs-run" "$T/summary.md" || bad "the job summary does not say what to do ($(head -c 200 "$T/summary.md" 2>/dev/null | tr '\n' '|'))"
grep -qF "<b>" "$T/summary.md" && bad "the job summary lets the note's markup through"
grep -qF "[x](" "$T/summary.md" && bad "the job summary lets the note's link through"
out | grep -qF "UNSIGNED" && bad "signed publish: it says the list is unsigned"
out | grep -qF "signed dev/versions.json" || bad "signed publish: it does not say it signed"
[ -s "$REL/dev/versions.json.sig" ] || bad "signed publish: no signature file"
python3 -I "$REPO/scripts/sign_index.py" verify --file "$REL/dev/versions.json" --sig "$REL/dev/versions.json.sig" --pub "$PUB" > /dev/null 2>&1 || bad "signed publish: the signature does not verify"
w="$(writes)"; echo "$w" | grep -vE '^POST /storage/v1/object/releases/dev/[A-Za-z0-9._/-]+ 200$' && bad "signed publish: a write outside dev/"
echo "$w" | grep -n 'versions.json.sig' | head -1 | grep -q . || bad "signed publish: the signature was not uploaded"
[ "$(echo "$w" | tail -1 | grep -c 'dev/DEV.txt')" = 1 ] || bad "signed publish: DEV.txt is not last"
grep -qF "$SEED" "$T/out.txt" && bad "signed publish: the seed is in the output"
grep -rqF "$SEED" "$T/store" && bad "signed publish: the seed is stored in an object"
grep -qF "$SEED" "$T/requests.log" && bad "signed publish: the seed is in the request log"
grep -qF "$KEY" "$T/out.txt" && bad "signed publish: the key is in the output"
[ "$(fp_stable)" = "$stable_seven" ] || bad "signed publish: the real release files changed"

# ---- 7b. the installer and the per-file list: uploaded under dev/v<ver>/, listed with their checksums -------------------------------------------------
mkextras() {   # mkextras <version> : the per-file list (the real scripts/install_manifest.py) and a fake installer in the build output
    python3 -I "$REPO/scripts/install_manifest.py" make --dist "$T/dist" --version "$1" --out "$T/dist/install-manifest.json" > /dev/null
    printf 'MZ setup %s' "$1" > "$T/dist/OkaySpace-Setup.exe"
}
reset_store; mkdist 2.876.0.33; mkextras 2.876.0.33
code="$(publish -u SUPABASE_SERVICE_KEY DRY_RUN=1)"
[ "$code" = 0 ] || bad "dry run with an installer: exit $code ($(out | tail -3 | tr '\n' '|'))"
for want in dev/v2.876.0.33/OkaySpace-Setup.exe dev/v2.876.0.33/install-manifest.json; do out | grep -qF "  $want" || bad "dry run: '$want' is not in the list"; done
code="$(publish)"
[ "$code" = 0 ] || bad "publish with an installer: exit $code ($(out | tail -4 | tr '\n' '|'))"
cmp -s "$REL/dev/v2.876.0.33/OkaySpace-Setup.exe" "$T/dist/OkaySpace-Setup.exe" || bad "publish with an installer: the installer was not uploaded as it is"
cmp -s "$REL/dev/v2.876.0.33/install-manifest.json" "$T/dist/install-manifest.json" || bad "publish with an installer: the file list was not uploaded as it is"
python3 -I - "$REL/dev/versions.json" "$T/dist" <<'PY' || bad "publish with an installer: the list does not carry the installer's and the file list's checksums"
import json, sys, hashlib, os
j = json.load(open(sys.argv[1])); d = sys.argv[2]
e = j["versions"][0]
assert e["version"] == "2.876.0.33", e
for name in ("OkaySpace-Setup.exe", "install-manifest.json"):
    data = open(os.path.join(d, name), "rb").read()
    assert e["files"][name] == {"size": len(data), "sha256": hashlib.sha256(data).hexdigest()}, name
PY
w="$(writes)"; echo "$w" | grep -vE '^POST /storage/v1/object/releases/dev/[A-Za-z0-9._/-]+ 200$' && bad "publish with an installer: a write outside dev/"
inst_idx="$(echo "$w" | grep -n 'OkaySpace-Setup.exe' | head -1 | cut -d: -f1)"; list_idx="$(echo "$w" | grep -n 'dev/versions.json ' | head -1 | cut -d: -f1)"
[ -n "$inst_idx" ] && [ -n "$list_idx" ] && [ "$inst_idx" -lt "$list_idx" ] || bad "publish with an installer: the installer is not uploaded before the list"
# refused, with nothing written: a file list for another version, an installer that is not a Windows program
reset_store; mkdist 2.876.0.34; mkextras 2.876.0.99
refuse_case "a file list for another version" "not a schema-1 file list for v2.876.0.34"
mkdist 2.876.0.34; mkextras 2.876.0.34; printf 'not a program' > "$T/dist/OkaySpace-Setup.exe"
refuse_case "an installer that is not a Windows program" "OkaySpace-Setup.exe isn't a Windows program"
# the installer has its own, larger limit (INSTALLER_MAX_MB): a 2 MB installer with MAX_MB=1 and INSTALLER_MAX_MB=5 is uploaded FIRST and listed,
# and the bucket's own file size limit is raised to 5 MB before it goes up
listed() {   # listed <name> : 0 when the newest entry of dev/versions.json lists the file
    python3 -I -c 'import json, sys; e = json.load(open(sys.argv[1]))["versions"][0]; sys.exit(0 if sys.argv[2] in e["files"] else 1)' "$REL/dev/versions.json" "$1"
}
bigsetup() { { printf 'MZ'; head -c $((2 * 1024 * 1024)) /dev/zero; } > "$T/dist/OkaySpace-Setup.exe"; }
reset_store; mkdist 2.876.0.35; mkextras 2.876.0.35; bigsetup
code="$(publish MAX_MB=1 INSTALLER_MAX_MB=5)"
[ "$code" = 0 ] || bad "an installer over MAX_MB but under INSTALLER_MAX_MB: exit $code ($(out | tail -3 | tr '\n' '|'))"
cmp -s "$REL/dev/v2.876.0.35/OkaySpace-Setup.exe" "$T/dist/OkaySpace-Setup.exe" || bad "an installer under INSTALLER_MAX_MB was not uploaded"
listed OkaySpace-Setup.exe && listed install-manifest.json || bad "an installer under INSTALLER_MAX_MB is not in the list (or the file list was lost)"
grep -qxF "PUT /storage/v1/bucket/releases 200" "$T/requests.log" || bad "the bucket's file size limit was not raised for a big installer"
first_up="$(grep -E '^POST /storage/v1/object/releases/' "$T/requests.log" | head -1)"
[ "$first_up" = "POST /storage/v1/object/releases/dev/v2.876.0.35/OkaySpace-Setup.exe 200" ] || bad "the installer is not the first upload (first: $first_up)"
# a small installer: the bucket's limit is still set once, before any upload, so programs up to MAX_MB fit (since #1746, programs
# may be up to 250 MB, over the bucket's old 100 MB limit); nothing else is done to the bucket
reset_store; mkdist 2.876.0.36; mkextras 2.876.0.36
code="$(publish)"
[ "$code" = 0 ] || bad "a small installer: exit $code"
[ "$(grep '/bucket' "$T/requests.log")" = "PUT /storage/v1/bucket/releases 200" ] || bad "a small installer: the bucket was changed other than one limit raise ($(grep '/bucket' "$T/requests.log" | tr '\n' '|'))"
# the server refuses the installer (the project's upload limit is lower: 413): the build still goes out, without it, and the list does not name it
reset_store; mkdist 2.876.0.37; mkextras 2.876.0.37; bigsetup
printf '{"max_upload_bytes": %d}\n' $((1024 * 1024)) > "$T/control.json"
code="$(publish MAX_MB=1 INSTALLER_MAX_MB=5)"
[ "$code" = 0 ] || bad "an installer the server refuses: the publish stopped (exit $code: $(out | tail -3 | tr '\n' '|'))"
out | grep -qF "the server refused OkaySpace-Setup.exe (2 MB): raise the project's upload limit in Supabase > Settings > Storage, or the launcher offers Repair" ||
    bad "an installer the server refuses: no clear warning ($(out | tr '\n' '|' | cut -c1-300))"
grep -qxF "POST /storage/v1/object/releases/dev/v2.876.0.37/OkaySpace-Setup.exe 413" "$T/requests.log" || bad "the 413 case did not happen as set up"
[ -e "$REL/dev/v2.876.0.37/OkaySpace-Setup.exe" ] && bad "an installer the server refused is in the bucket?"
listed OkaySpace-Setup.exe && bad "an installer the server refused is in dev/versions.json"
listed install-manifest.json || bad "an installer the server refused: the file list was dropped too"
[ "$(cat "$REL/dev/DEV.txt" 2>/dev/null)" = "2.876.0.37" ] || bad "an installer the server refused: the build was not published (DEV.txt)"
grep -qE 'OkaySpace-Setup.exe' "$REL/dev/versions.json" && bad "an installer the server refused: its name is still in dev/versions.json"
# the bucket update itself is refused: only a warning, and the installer still goes up when the server takes it
reset_store; mkdist 2.876.0.38; mkextras 2.876.0.38; bigsetup
printf '{"bucket_update_status": 500}\n' > "$T/control.json"
code="$(publish MAX_MB=1 INSTALLER_MAX_MB=5)"
[ "$code" = 0 ] || bad "a refused bucket update stopped the publish (exit $code: $(out | tail -3 | tr '\n' '|'))"
grep -qxF "PUT /storage/v1/bucket/releases 500" "$T/requests.log" || bad "the refused bucket update was not tried"
out | grep -qF "could not raise the bucket's file size limit" || bad "a refused bucket update is not warned about"
listed OkaySpace-Setup.exe || bad "a refused bucket update: the installer the server took is not listed"
# an installer over INSTALLER_MAX_MB is left out (and so never offered); the build still goes out
reset_store; mkdist 2.876.0.39; mkextras 2.876.0.39; bigsetup
code="$(publish MAX_MB=1 INSTALLER_MAX_MB=1)"
[ "$code" = 0 ] || bad "an installer over the limit: exit $code ($(out | tail -3 | tr '\n' '|'))"
out | grep -qF "over the 1 MB installer limit: published without it" || bad "an installer over the limit: not said"
[ -e "$REL/dev/v2.876.0.39/OkaySpace-Setup.exe" ] && bad "an installer over the limit was uploaded"
listed OkaySpace-Setup.exe && bad "an installer over the limit: the list names it anyway"
listed install-manifest.json || bad "an installer over the limit: the file list was lost"
grep -qF "$KEY" "$T/out.txt" && bad "installer cases: the key is in the output"

# ---- 8. the REAL release publisher refuses what must not go out as a release -------------------------------------------------------------------------
reset_store; mkdist 2.876.0.32; : > "$T/requests.log"; fp="$(fp_all)"
env DIST_DIR="$T/dist" CHANNEL=dev SUPABASE_SERVICE_KEY="$KEY" DRY_RUN=1 bash "$REPO/scripts/publish-supabase.sh" > "$T/out.txt" 2>&1
[ $? -ne 0 ] || bad "publish-supabase.sh accepted CHANNEL=dev"
out | grep -qF "CHANNEL must be" || bad "publish-supabase.sh: CHANNEL=dev is refused without saying why ($(out | tail -2 | tr '\n' '|'))"
env DIST_DIR="$T/dist" CHANNEL=latest SUPABASE_SERVICE_KEY="$KEY" DRY_RUN=1 bash "$REPO/scripts/publish-supabase.sh" > "$T/out.txt" 2>&1
[ $? -ne 0 ] || bad "publish-supabase.sh accepted a four-number version as a release"
out | grep -qE "bad version|cannot compute|checksum" || bad "publish-supabase.sh: the four-number version is refused without saying why ($(out | tail -2 | tr '\n' '|'))"
env DIST_DIR="$T/dist" CHANNEL=lts SUPABASE_SERVICE_KEY="$KEY" DRY_RUN=1 bash "$REPO/scripts/publish-supabase.sh" > "$T/out.txt" 2>&1
[ $? -ne 0 ] || bad "publish-supabase.sh accepted a four-number version as an LTS patch"
[ -z "$(writes)" ] && [ "$(fp_all)" = "$fp" ] || bad "the release publisher wrote something while refusing"
# The release publisher needs the three tool programs too (a dry run: nothing is written either way).
mkdist 2.877.0
env DIST_DIR="$T/dist" CHANNEL=latest SUPABASE_SERVICE_KEY="$KEY" DRY_RUN=1 bash "$REPO/scripts/publish-supabase.sh" > "$T/out.txt" 2>&1
[ $? -eq 0 ] || bad "publish-supabase.sh: a full release build is refused in a dry run ($(out | tail -2 | tr '\n' '|'))"
for n in $TOOLS; do
    mkdist 2.877.0; rm "$T/dist/Tools/$n"
    env DIST_DIR="$T/dist" CHANNEL=latest SUPABASE_SERVICE_KEY="$KEY" DRY_RUN=1 bash "$REPO/scripts/publish-supabase.sh" > "$T/out.txt" 2>&1
    [ $? -ne 0 ] || bad "publish-supabase.sh accepted a release without $n"
    out | grep -qF "missing $T/dist/Tools/$n" || bad "publish-supabase.sh: a release without $n is refused without saying why ($(out | tail -2 | tr '\n' '|'))"
done
# The release's installer is listed in versions.json when it is there (the launcher offers it only then); a bad one is refused.
mkdist 2.877.0; printf 'not a program' > "$T/setup.exe"
env DIST_DIR="$T/dist" CHANNEL=latest SUPABASE_SERVICE_KEY="$KEY" DRY_RUN=1 INSTALLER="$T/setup.exe" bash "$REPO/scripts/publish-supabase.sh" > "$T/out.txt" 2>&1
[ $? -ne 0 ] || bad "publish-supabase.sh accepted an installer that is not a Windows program"
printf 'MZ setup' > "$T/setup.exe"
env DIST_DIR="$T/dist" CHANNEL=latest SUPABASE_SERVICE_KEY="$KEY" DRY_RUN=1 INSTALLER="$T/setup.exe" bash "$REPO/scripts/publish-supabase.sh" > "$T/out.txt" 2>&1
[ $? -eq 0 ] || bad "publish-supabase.sh: a release with its installer is refused in a dry run ($(out | tail -2 | tr '\n' '|'))"
env DIST_DIR="$T/dist" CHANNEL=latest SUPABASE_SERVICE_KEY="$KEY" DRY_RUN=1 INSTALLER="$T/none.exe" bash "$REPO/scripts/publish-supabase.sh" > "$T/out.txt" 2>&1
[ $? -eq 0 ] && out | grep -qF "will not offer an installer" || bad "publish-supabase.sh: a release without an installer is not published with a note"
[ -z "$(writes)" ] && [ "$(fp_all)" = "$fp" ] || bad "the release publisher wrote something in a dry run"

# ---- 9. the REAL release publisher with a big installer, against the fake server (a throwaway store, never a real one) ---------------------------
# The installer goes up FIRST with its own limit; the bucket's limit is raised; if the server refuses the installer (413), the release still
# goes out (VERSION.txt is written) and versions.json does not list it.
release() {   # release [ENV=VALUE ...] : a real (not dry) publish of 2.877.0 to the fake server
    env DIST_DIR="$T/dist" CHANNEL=latest SUPABASE_SERVICE_KEY="$KEY" INSTALL_MANIFEST="$T/none.json" NOTES_FILE="$T/notes.txt" \
        INSTALLER="$T/dist/OkaySpace-Setup.exe" MAX_MB=1 INSTALLER_MAX_MB=5 "$@" bash "$REPO/scripts/publish-supabase.sh" > "$T/out.txt" 2>&1
    echo $?
}
rel_listed() { python3 -I -c 'import json, sys; j = json.load(open(sys.argv[1])); e = [v for v in j["versions"] if v["version"] == "2.877.0"][0]; sys.exit(0 if sys.argv[2] in e["files"] else 1)' "$REL/versions.json" "$1"; }
printf -- '- notes\n' > "$T/notes.txt"
reset_store; mkdist 2.877.0; bigsetup
code="$(release)"
[ "$code" = 0 ] || bad "release with a big installer: exit $code ($(out | tail -3 | tr '\n' '|'))"
cmp -s "$REL/v2.877.0/OkaySpace-Setup.exe" "$T/dist/OkaySpace-Setup.exe" || bad "release: the installer under INSTALLER_MAX_MB was not uploaded"
rel_listed OkaySpace-Setup.exe || bad "release: the uploaded installer is not in versions.json"
grep -qxF "PUT /storage/v1/bucket/releases 200" "$T/requests.log" || bad "release: the bucket's file size limit was not raised"
first_up="$(grep -E '^POST /storage/v1/object/releases/' "$T/requests.log" | head -1)"
[ "$first_up" = "POST /storage/v1/object/releases/v2.877.0/OkaySpace-Setup.exe 200" ] || bad "release: the installer is not the first upload (first: $first_up)"
reset_store; mkdist 2.877.0; bigsetup
printf '{"max_upload_bytes": %d, "bucket_update_status": 500}\n' $((1024 * 1024)) > "$T/control.json"
code="$(release)"
[ "$code" = 0 ] || bad "release with a refused installer: the release stopped (exit $code: $(out | tail -3 | tr '\n' '|'))"
out | grep -qF "the server refused OkaySpace-Setup.exe (2 MB): raise the project's upload limit in Supabase > Settings > Storage, or the launcher offers Repair" ||
    bad "release with a refused installer: no clear warning ($(out | tr '\n' '|' | cut -c1-300))"
out | grep -qF "could not raise the bucket's file size limit" || bad "release: a refused bucket update is not warned about"
[ "$(cat "$REL/VERSION.txt")" = 2.877.0 ] || bad "release with a refused installer: VERSION.txt was not written"
rel_listed OkaySpace.exe || bad "release with a refused installer: the programs are not listed"
rel_listed OkaySpace-Setup.exe && bad "release with a refused installer: versions.json lists the installer that is not in the bucket"
grep -qF "$KEY" "$T/out.txt" && bad "release: the key is in the output"
rm -f "$T/control.json"

# ---- 9. the S3 copy (the move to AWS): every upload also goes to a fake S3, signed, the same bytes --------------------------------------------------
S3ID="AKIDMADEUPFORTESTS"; S3SECRET="made-up-secret-for-the-fake-s3"
python3 -I "$REPO/tests/scripts/fake_s3.py" --root "$T/s3" --log "$T/s3.log" --key-id "$S3ID" --port-file "$T/s3port" --control "$T/s3control.json" &
S3_PID=$!
for _ in $(seq 1 100); do [ -s "$T/s3port" ] && break; sleep 0.1; done
[ -s "$T/s3port" ] || bad "the fake S3 server did not start"
S3ENV=(AWS_ACCESS_KEY_ID="$S3ID" AWS_SECRET_ACCESS_KEY="$S3SECRET" OKAY_S3_REGION=eu-west-1 OKAY_S3_BUCKET=okay-public
       OKAY_S3_ENDPOINT="http://127.0.0.1:$(cat "$T/s3port")" no_proxy="127.0.0.1,localhost" NO_PROXY="127.0.0.1,localhost")
S3B="$T/s3/okay-public/releases"
reset_store; mkdist 2.876.0.30; rm -rf "$T/s3"; : > "$T/s3.log"; rm -f "$T/s3control.json"
code="$(publish "${S3ENV[@]}")"
[ "$code" = 0 ] || bad "S3 copy: the test build was not published (exit $code: $(out | tail -4 | tr '\n' '|'))"
out | grep -qF "also copying every upload to Amazon S3: s3://okay-public (eu-west-1)" || bad "S3 copy: the publish does not say it copies to S3"
out | grep -qF "S3 copy: 11 file(s) copied, 0 problem(s)" || bad "S3 copy: no summary of 11 copies ($(out | grep 'S3' | tr '\n' '|'))"
for f in $(cd "$REL" && find dev -type f | LC_ALL=C sort); do
    cmp -s "$REL/$f" "$S3B/$f" || bad "S3 copy: $f is not on S3 with the same bytes"
done
[ "$(grep -c '^PUT /okay-public/releases/dev/' "$T/s3.log")" = 11 ] || bad "S3 copy: expected 11 signed PUTs ($(tr '\n' '|' < "$T/s3.log" | cut -c1-300))"
grep -vE '^PUT /okay-public/releases/dev/[A-Za-z0-9._/-]+ 200$' "$T/s3.log" && bad "S3 copy: a request outside releases/dev/ or one that was refused"
grep -qF "$S3SECRET" "$T/out.txt" && bad "S3 copy: the secret key is in the output"
# The next build with room for one: the old build goes from S3 too.
mkdist 2.876.0.31; : > "$T/s3.log"
code="$(publish DEV_KEEP=1 "${S3ENV[@]}")"
[ "$code" = 0 ] || bad "S3 copy, second build: exit $code ($(out | tail -4 | tr '\n' '|'))"
[ -z "$(find "$S3B/dev/v2.876.0.30" -type f 2>/dev/null)" ] || bad "S3 copy: the old build was not removed from S3"
[ -s "$S3B/dev/v2.876.0.31/OkayEngine.exe" ] || bad "S3 copy: the new build is not on S3"
grep -q '^DELETE /okay-public/releases/dev/v2.876.0.30/OkaySpace.exe 204$' "$T/s3.log" || bad "S3 copy: no signed delete of the old build"
# S3 refuses: Supabase stays the record, the publish goes on with a warning; with S3_REQUIRED=1 it stops.
reset_store; mkdist 2.876.0.32; rm -rf "$T/s3"; printf '{"put_status": 500}\n' > "$T/s3control.json"
code="$(publish "${S3ENV[@]}")"
[ "$code" = 0 ] || bad "S3 refusing: the test build did not go out on Supabase (exit $code)"
[ "$(cat "$REL/dev/DEV.txt" 2>/dev/null)" = 2.876.0.32 ] || bad "S3 refusing: DEV.txt was not written on Supabase"
out | grep -qF "WARNING: S3: the copy of releases/dev/" || bad "S3 refusing: no warning ($(out | tail -3 | tr '\n' '|'))"
reset_store; mkdist 2.876.0.33
code="$(publish S3_REQUIRED=1 "${S3ENV[@]}")"
[ "$code" != 0 ] || bad "S3 refusing with S3_REQUIRED=1: the publish did not stop"
out | grep -qF "S3_REQUIRED=1: stopping" || bad "S3 refusing with S3_REQUIRED=1: the reason is not said"
rm -f "$T/s3control.json"
# No keys (every run before this section): nothing goes to S3.
reset_store; mkdist 2.876.0.34; : > "$T/s3.log"
code="$(publish OKAY_S3_REGION=eu-west-1 OKAY_S3_BUCKET=okay-public OKAY_S3_ENDPOINT="http://127.0.0.1:$(cat "$T/s3port")")"
[ "$code" = 0 ] || bad "no AWS keys: exit $code"
[ -s "$T/s3.log" ] && bad "no AWS keys: something was sent to S3"
out | grep -qF "Amazon S3" && bad "no AWS keys: it talks about S3"
# A release (scripts/publish-supabase.sh) is copied too: its programs, versions.json and VERSION.txt.
reset_store; mkdist 2.877.0; rm -rf "$T/s3"; : > "$T/s3.log"
code="$(release INSTALLER="$T/none.exe" "${S3ENV[@]}")"
[ "$code" = 0 ] || bad "S3 copy of a release: exit $code ($(out | tail -3 | tr '\n' '|'))"
for f in v2.877.0/OkaySpace.exe v2.877.0/OkayEngine.exe v2.877.0/okay.exe versions.json VERSION.txt NOTES.txt; do
    cmp -s "$REL/$f" "$S3B/$f" || bad "S3 copy of a release: $f is not on S3 with the same bytes"
done
grep -qF "$S3SECRET" "$T/out.txt" && bad "S3 copy of a release: the secret key is in the output"

[ "$fail" = 0 ] && echo "dev_publish: ok"
exit "$fail"

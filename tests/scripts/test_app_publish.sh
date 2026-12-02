#!/usr/bin/env bash
# scripts/publish-app-build.sh (the OkaySpace app's build publisher) against the FAKE storage server (tests/scripts/fake_storage.py,
# loopback only). Nothing here touches the network or a real key: the key is a made-up string and the signing seed is made fresh.
# What it proves: the build goes to releases/app/<platform>/<build>/ and is never replaced; the list app/versions.json is written after
# the file, carries its size and SHA-256 and keeps the other platforms; a signed list verifies; a build number at or below the listed
# one, a damaged list, a wrong file type and a file already on the server are refused with NOTHING written; nothing outside app/ is
# written; the key and the seed never appear in any output.
export OKAY_DEFAULT_ACCOUNT_URL=https://abcdefghij.supabase.co
set -uo pipefail
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
unset AWS_ACCESS_KEY_ID AWS_SECRET_ACCESS_KEY SUPABASE_SERVICE_KEY OKAY_UPDATE_SIGNING_SEED REQUIRE_SIGNED DRY_RUN MAX_MB
T="$(mktemp -d)"
KEY="test-key-not-real"
SERVER_PID=""
fail=0
bad() { echo "FAIL: $*"; fail=1; }
cleanup() { [ -n "$SERVER_PID" ] && kill "$SERVER_PID" 2>/dev/null; rm -rf "$T"; }
trap cleanup EXIT

python3 -I "$REPO/tests/scripts/fake_storage.py" --root "$T/store" --log "$T/requests.log" --key "$KEY" --port-file "$T/port" &
SERVER_PID=$!
for _ in $(seq 1 100); do [ -s "$T/port" ] && break; sleep 0.1; done
[ -s "$T/port" ] || { echo "FAIL: the fake storage server did not start"; exit 1; }
export SUPABASE_URL="http://127.0.0.1:$(cat "$T/port")"
mkdir -p "$T/store/releases"
echo "launcher list" > "$T/store/releases/versions.json"   # the launcher's own list: never touched

printf 'PK\003\004 android app 1' > "$T/OkaySpace.apk"
printf 'PK\003\004 iphone app 1' > "$T/OkaySpace.ipa"
printf 'A new look\n' > "$T/notes.txt"
run() { SUPABASE_SERVICE_KEY="$KEY" bash "$REPO/scripts/publish-app-build.sh" "$@" > "$T/out.log" 2>&1; }
SEED="$(python3 -I "$REPO/scripts/sign_index.py" genkey | sed -n 's/^OKAY_UPDATE_SIGNING_SEED=//p' | head -n1)"
[ ${#SEED} = 64 ] || { bad "could not make a test seed"; }

# 1. the first Android build, signed
OKAY_UPDATE_SIGNING_SEED="$SEED" run --platform android --file "$T/OkaySpace.apk" --version 1.0.0 --build 40 --notes-file "$T/notes.txt" --minimum-build 30 ||
    { bad "the first publish failed"; cat "$T/out.log"; }
L="$T/store/releases/app/versions.json"
[ -f "$T/store/releases/app/android/40/OkaySpace.apk" ] || bad "the .apk is not at app/android/40/"
cmp -s "$T/OkaySpace.apk" "$T/store/releases/app/android/40/OkaySpace.apk" || bad "the published .apk differs"
python3 -I - "$L" "$(sha256sum "$T/OkaySpace.apk" | cut -d' ' -f1)" "$(stat -c %s "$T/OkaySpace.apk")" <<'EOF' || bad "the list is not right"
import json, sys
d = json.load(open(sys.argv[1])); e = d["app"]["android"]
assert d["schema"] == 1 and e["build"] == 40 and e["version"] == "1.0.0" and e["notes"] == "A new look", e
assert e["sha256"] == sys.argv[2] and e["size"] == int(sys.argv[3]) and e["minimumBuild"] == 30, e
assert e["url"].endswith("/storage/v1/object/public/releases/app/android/40/OkaySpace.apk"), e["url"]
EOF
PUB="$(OKAY_UPDATE_SIGNING_SEED="$SEED" python3 -I "$REPO/scripts/sign_index.py" pubkey)"
python3 -I "$REPO/scripts/sign_index.py" verify --file "$L" --sig "$L.sig" --pub "$PUB" >/dev/null || bad "the published list does not verify"
# the file went up before the list
f_line=$(grep -n "POST /storage/v1/object/releases/app/android/40/OkaySpace.apk 200" "$T/requests.log" | head -n1 | cut -d: -f1)
l_line=$(grep -n "POST /storage/v1/object/releases/app/versions.json 200" "$T/requests.log" | head -n1 | cut -d: -f1)
[ -n "$f_line" ] && [ -n "$l_line" ] && [ "$f_line" -lt "$l_line" ] || bad "the list was not written after the file"

# 2. an iPhone build keeps the Android entry (unsigned: a warning)
run --platform ios-test --file "$T/OkaySpace.ipa" --version 1.0.0 --build 7 || { bad "the iPhone publish failed"; cat "$T/out.log"; }
grep -q "UNSIGNED" "$T/out.log" || bad "an unsigned list is not warned about"
python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); assert set(d["app"]) == {"android", "ios-test"} and d["app"]["android"]["build"] == 40' "$L" ||
    bad "the other platform was not kept"

# 3. refusals, with nothing written
before="$(find "$T/store" -type f | sort | xargs sha256sum)"
posts="$(grep -c '^POST' "$T/requests.log")"
run --platform android --file "$T/OkaySpace.apk" --version 1.0.0 --build 40 && bad "the same build was published again"
run --platform android --file "$T/OkaySpace.apk" --version 1.0.0 --build 39 && bad "an older build was published"
run --platform android --file "$T/OkaySpace.ipa" --version 1.0.0 --build 41 && bad "an .ipa was published as the Android app"
run --platform desktop --file "$T/OkaySpace.apk" --version 1.0.0 --build 41 && bad "an unknown platform was accepted"
mkdir -p "$T/store/releases/app/android/41"; echo x > "$T/store/releases/app/android/41/OkaySpace.apk"
run --platform android --file "$T/OkaySpace.apk" --version 1.0.0 --build 41 && bad "a file already on the server was replaced"
rm -rf "$T/store/releases/app/android/41"
cp "$L" "$T/good.json"; echo "{oops" > "$L"
run --platform android --file "$T/OkaySpace.apk" --version 1.0.0 --build 42 && bad "a damaged list was replaced"
cp "$T/good.json" "$L"
OKAY_UPDATE_SIGNING_SEED=nothex run --platform android --file "$T/OkaySpace.apk" --version 1.0.0 --build 42 && bad "a bad seed was accepted"
REQUIRE_SIGNED=1 run --platform android --file "$T/OkaySpace.apk" --version 1.0.0 --build 42 && bad "REQUIRE_SIGNED without a seed was accepted"
[ "$(find "$T/store" -type f | sort | xargs sha256sum)" = "$before" ] || bad "a refused publish changed the bucket"
[ "$(grep -c '^POST' "$T/requests.log")" = "$posts" ] || bad "a refused publish uploaded something"

# 4. nothing outside app/ (and the launcher's list untouched); no key or seed in any output
grep '^POST' "$T/requests.log" | grep -v ' /storage/v1/object/releases/app/' && bad "something was written outside app/"
[ "$(cat "$T/store/releases/versions.json")" = "launcher list" ] || bad "the launcher's list was touched"
grep -rqF "$KEY" "$T/out.log" "$T/requests.log" && bad "the key appeared in an output"
grep -rqF "$SEED" "$T/out.log" "$T/requests.log" "$T/store" && bad "the seed appeared in an output"

if [ "$fail" = 0 ]; then echo "test_app_publish: ok"; else echo "test_app_publish: FAILED"; fi
exit "$fail"

#!/usr/bin/env bash
# scripts/publish-supabase.sh stops before any network use when the build is
# missing, and says why (it used to exit 1 with no message under set -e).
export OKAY_DEFAULT_ACCOUNT_URL=https://abcdefghij.supabase.co   # (an override; without it the scripts read config/public-account.json)
set -uo pipefail
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT

out="$(env -u SUPABASE_SERVICE_KEY -u SUPABASE_ACCESS_TOKEN DIST_DIR="$T/no-such-dist" \
       bash "$REPO/scripts/publish-supabase.sh" 2>&1)"
code=$?
fail=0
[ "$code" -ne 0 ] || { echo "FAIL: exit code 0 without a build"; fail=1; }
case "$out" in
    *"no version in $T/no-such-dist/VERSION.txt"*) ;;
    *) echo "FAIL: no reason given (output: '$out')"; fail=1 ;;
esac

# A build with a version but no exes: the next check names the missing file.
mkdir -p "$T/dist"; printf '1.2.3\n' > "$T/dist/VERSION.txt"
out="$(env -u SUPABASE_SERVICE_KEY -u SUPABASE_ACCESS_TOKEN DIST_DIR="$T/dist" bash "$REPO/scripts/publish-supabase.sh" 2>&1)"
case "$out" in
    *"missing $T/dist/OkaySpace.exe"*) ;;
    *) echo "FAIL: missing exe not reported (output: '$out')"; fail=1 ;;
esac
# A per-file list for another version ("Verify files", scripts/install_manifest.py) is refused before anything else.
printf '{"schema": 1, "version": "9.9.9", "files": [{"path": "a", "size": 1, "sha256": "%064d"}]}\n' 0 > "$T/manifest.json"
out="$(env -u SUPABASE_SERVICE_KEY -u SUPABASE_ACCESS_TOKEN DIST_DIR="$T/dist" INSTALL_MANIFEST="$T/manifest.json" bash "$REPO/scripts/publish-supabase.sh" 2>&1)"
case "$out" in
    *"is not a schema-1 file list for v1.2.3"*) ;;
    *) echo "FAIL: a file list for another version was not refused (output: '$out')"; fail=1 ;;
esac
# No server address anywhere (no override and no config/public-account.json): refuse and name the variable.
out="$(env -u SUPABASE_URL -u OKAY_DEFAULT_ACCOUNT_URL -u SUPABASE_SERVICE_KEY -u SUPABASE_ACCESS_TOKEN OKAY_PUBLIC_ACCOUNT_FILE="$T/no-such-file.json" DIST_DIR="$T/dist" bash "$REPO/scripts/publish-supabase.sh" 2>&1)"; code=$?
[ "$code" -ne 0 ] || { echo "FAIL: ran without a server address"; fail=1; }
case "$out" in
    *"no SUPABASE_URL (or OKAY_DEFAULT_ACCOUNT_URL)"*) ;;
    *) echo "FAIL: missing address not reported (output: '$out')"; fail=1 ;;
esac
# okay.exe (the engine's command line; the editor's "Connect to Claude" starts `okay mcp` from Tools/) is required like the other programs:
# a build without it is refused and the message names it (owner's v2.904.0.588: "okay program: (not found)").
for n in OkaySpace.exe Tools/OkayEngine.exe Tools/OkaySpacePlayer.exe Tools/OkaySpaceBrowser.exe Tools/OkaySpaceScriptEditor.exe \
         Tools/OkaySpaceVisualScript.exe Tools/OkayConsole.exe; do mkdir -p "$(dirname "$T/dist/$n")"; printf 'MZ %s' "$n" > "$T/dist/$n"; done
out="$(env -u SUPABASE_SERVICE_KEY -u SUPABASE_ACCESS_TOKEN DIST_DIR="$T/dist" INSTALL_MANIFEST="$T/none.json" INSTALLER="$T/none.exe" \
       bash "$REPO/scripts/publish-supabase.sh" 2>&1)"; code=$?
[ "$code" -ne 0 ] || { echo "FAIL: a build without okay.exe was published"; fail=1; }
case "$out" in
    *"missing $T/dist/Tools/okay.exe"*) ;;
    *) echo "FAIL: a build without okay.exe was not refused by name (output: '$out')"; fail=1 ;;
esac
# scripts/publish-supabase-downloads.sh: a file over the size limit (the installer passed 100 MB once OkayConsole.exe was added)
# is skipped with a warning, like a missing one; the release's other downloads still go out.
{ printf 'MZ'; head -c $((2 * 1024 * 1024)) /dev/zero; } > "$T/big-setup.exe"; printf 'PK small' > "$T/small.zip"
out="$(env -u SUPABASE_SERVICE_KEY -u SUPABASE_ACCESS_TOKEN DRY_RUN=1 MAX_MB=1 INSTALLER_MAX_MB=1 VER=1.2.3 \
       FILES="OkaySpace-Setup.exe=$T/big-setup.exe
OkaySpace-windows-v1.2.3.zip=$T/small.zip" bash "$REPO/scripts/publish-supabase-downloads.sh" 2>&1)"; code=$?
[ "$code" -eq 0 ] || { echo "FAIL: an installer over the limit stopped the downloads publish (output: '$out')"; fail=1; }
case "$out" in
    *"skipped OkaySpace-Setup.exe: over the 1 MB limit"*"OkaySpace-windows-v1.2.3.zip"*) ;;
    *) echo "FAIL: the big installer was not skipped with a warning, or the zip was dropped (output: '$out')"; fail=1 ;;
esac
# The installer has its own, larger limit (INSTALLER_MAX_MB, default 500): over MAX_MB but under it, it is kept (and goes first); a zip over
# MAX_MB is still skipped.
{ printf 'PK'; head -c $((2 * 1024 * 1024)) /dev/zero; } > "$T/big.zip"
out="$(env -u SUPABASE_SERVICE_KEY -u SUPABASE_ACCESS_TOKEN DRY_RUN=1 MAX_MB=1 INSTALLER_MAX_MB=5 VER=1.2.3 \
       FILES="OkaySpace-windows-v1.2.3.zip=$T/big.zip
OkaySpace-Setup.exe=$T/big-setup.exe" bash "$REPO/scripts/publish-supabase-downloads.sh" 2>&1)"; code=$?
[ "$code" -eq 0 ] || { echo "FAIL: an installer under INSTALLER_MAX_MB stopped the downloads publish (output: '$out')"; fail=1; }
case "$out" in
    *"skipped OkaySpace-windows-v1.2.3.zip: over the 1 MB limit"*"Public downloads for v1.2.3: OkaySpace-Setup.exe"*) ;;
    *) echo "FAIL: the installer under its own limit was not kept, or the big zip was not skipped (output: '$out')"; fail=1 ;;
esac
# A real (not dry) downloads publish with a stub `curl` on PATH (nothing leaves the machine; the script only accepts a https supabase.co
# address, so the loopback fake server cannot be used). The stub keeps uploads under $T/bucket and refuses the installer with 413 when
# $T/refuse exists. The installer goes first; refused, the other downloads still go out with a clear warning; the bucket update is tried.
mkdir -p "$T/bin" "$T/bucket"
cat > "$T/bin/curl" <<'EOF'
#!/usr/bin/env bash
. "$CURL_STUB_ARGS"; curl_stub_parse "$@"
echo "$method ${url#*/storage/v1}" >> "$STUB_DIR/log"
status=200 body='{}'
case "$method $url" in
    "PUT "*/storage/v1/bucket/*) ;;
    "POST "*/storage/v1/object/*)
        rel="${url#*/storage/v1/object/}"
        if [ -e "$STUB_DIR/refuse" ] && [[ "$rel" == *OkaySpace-Setup.exe ]]; then status=413 body='{"statusCode":"413","error":"Payload too large"}'
        else mkdir -p "$STUB_DIR/bucket/$(dirname "$rel")"; cp "${data#@}" "$STUB_DIR/bucket/$rel"; fi ;;
    "GET "*/object/public/*/VERSION.txt) printf '1.2.3\n'; exit 0 ;;
    "GET "*/object/public/*) cat "$STUB_DIR/bucket/${url#*/object/public/}"; exit 0 ;;
esac
if [ -n "$out" ]; then printf '%s' "$body" > "$out"; fi
[ -n "$fmt" ] && printf '%s' "$status"
exit 0
EOF
chmod +x "$T/bin/curl"
dl() { env PATH="$T/bin:$PATH" CURL_STUB_ARGS="$REPO/tests/scripts/curl_stub_args.sh" STUB_DIR="$T" SUPABASE_SERVICE_KEY=test-key-not-real MAX_MB=1 INSTALLER_MAX_MB=5 VER=1.2.3 \
       FILES="OkaySpace-windows-v1.2.3.zip=$T/small.zip
OkaySpace-Setup.exe=$T/big-setup.exe" bash "$REPO/scripts/publish-supabase-downloads.sh" 2>&1; }
: > "$T/log"; out="$(dl)"; code=$?
[ "$code" -eq 0 ] || { echo "FAIL: downloads publish with a big installer (output: '$out')"; fail=1; }
cmp -s "$T/bucket/releases/v1.2.3/OkaySpace-Setup.exe" "$T/big-setup.exe" || { echo "FAIL: the installer under INSTALLER_MAX_MB was not uploaded"; fail=1; }
grep -qx "PUT /bucket/releases" "$T/log" || { echo "FAIL: downloads: the bucket's limit was not raised for a big installer"; fail=1; }
[ "$(grep '^POST /object/releases/' "$T/log" | head -1)" = "POST /object/releases/v1.2.3/OkaySpace-Setup.exe" ] || { echo "FAIL: downloads: the installer is not the first upload"; fail=1; }
rm -rf "$T/bucket"; mkdir -p "$T/bucket"; : > "$T/refuse"; : > "$T/log"; out="$(dl)"; code=$?
[ "$code" -eq 0 ] || { echo "FAIL: a refused installer stopped the downloads publish (output: '$out')"; fail=1; }
case "$out" in
    *"the server refused OkaySpace-Setup.exe (2 MB): raise the project's upload limit in Supabase > Settings > Storage, or the launcher offers Repair"*) ;;
    *) echo "FAIL: downloads: a refused installer has no clear warning (output: '$out')"; fail=1 ;;
esac
[ -s "$T/bucket/releases/v1.2.3/OkaySpace-windows-v1.2.3.zip" ] && [ -s "$T/bucket/releases/latest/OkaySpace-windows.zip" ] || { echo "FAIL: downloads: the zip did not go out after the installer was refused"; fail=1; }
[ -e "$T/bucket/releases/latest/OkaySpace-Setup.exe" ] && { echo "FAIL: downloads: a refused installer was copied to latest/"; fail=1; }
[ "$fail" = 0 ] && echo "publish_supabase_checks: ok"
exit "$fail"

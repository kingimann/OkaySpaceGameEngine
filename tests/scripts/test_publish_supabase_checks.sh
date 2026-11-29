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
# No server address anywhere (no override and no config/public-account.json): refuse and name the variable.
out="$(env -u SUPABASE_URL -u OKAY_DEFAULT_ACCOUNT_URL -u SUPABASE_SERVICE_KEY -u SUPABASE_ACCESS_TOKEN OKAY_PUBLIC_ACCOUNT_FILE="$T/no-such-file.json" DIST_DIR="$T/dist" bash "$REPO/scripts/publish-supabase.sh" 2>&1)"; code=$?
[ "$code" -ne 0 ] || { echo "FAIL: ran without a server address"; fail=1; }
case "$out" in
    *"no SUPABASE_URL (or OKAY_DEFAULT_ACCOUNT_URL)"*) ;;
    *) echo "FAIL: missing address not reported (output: '$out')"; fail=1 ;;
esac
# The Linux game server (listed in versions.json so the editor's server export can check its SHA-256): a file that is not a Linux program is
# refused; a missing one is a note, not an error; a real one passes. CHANNEL=bogus stops each run at the next check, before any network use.
mkdir -p "$T/dist/Tools"
for n in OkaySpace.exe Tools/OkayEngine.exe Tools/OkaySpacePlayer.exe Tools/OkaySpaceBrowser.exe Tools/OkaySpaceScriptEditor.exe Tools/OkaySpaceVisualScript.exe; do
    printf 'MZfake' > "$T/dist/$n"
done
printf 'MZnot-linux' > "$T/server-bad"; printf '\177ELFfake' > "$T/server-ok"
run_server() { env -u SUPABASE_SERVICE_KEY -u SUPABASE_ACCESS_TOKEN DIST_DIR="$T/dist" CHANNEL=bogus SERVER_FILE="$1" bash "$REPO/scripts/publish-supabase.sh" 2>&1; }
out="$(run_server "$T/server-bad")"
case "$out" in *"isn't a Linux program"*) ;; *) echo "FAIL: a non-Linux server file was not refused (output: '$out')"; fail=1 ;; esac
out="$(run_server "$T/no-such-server")"
case "$out" in *"lists no Linux game server"*"CHANNEL must be latest or lts"*) ;; *) echo "FAIL: a missing server file was not a note (output: '$out')"; fail=1 ;; esac
out="$(run_server "$T/server-ok")"
case "$out" in *"Linux"*) echo "FAIL: a good server file was questioned (output: '$out')"; fail=1 ;; *"CHANNEL must be latest or lts"*) ;; *) echo "FAIL: (output: '$out')"; fail=1 ;; esac
[ "$fail" = 0 ] && echo "publish_supabase_checks: ok"
exit "$fail"

#!/usr/bin/env bash
# Run a simulator .ipa (okay-ipa --simulator) in the iOS Simulator on a Mac with Xcode: unpack it, sign it ad hoc (the Simulator
# runs only signed arm64 code), boot an iPhone, install, launch, wait, take a screenshot, and fail when the app is no longer
# running (a crash or an early exit). Used by .github/workflows/ios-build.yml.
#
#   run_simulator.sh FILE.ipa OUT_DIR [BUNDLE_ID] [SECONDS] [MIN_COLOURS]
#
# MIN_COLOURS (optional): the screenshot must not be blank, with at least that many colours and no colour over 97% of it
# (check_screenshot.py); the OkaySpace app's run uses it so a plain screen fails the run.
# OUT_DIR gets simulator.png, app_stdout.log, app_stderr.log, app_os_log.txt and any crash report. The picture is a CI
# artifact only: never commit it (CLAUDE.md rule 4b). Uses only Xcode's own tools (xcrun simctl, codesign) and Python's
# standard library to read simctl's JSON.
set -euo pipefail
IPA="${1:?usage: run_simulator.sh FILE.ipa OUT_DIR [BUNDLE_ID] [SECONDS] [MIN_COLOURS]}"
OUT="${2:?usage: run_simulator.sh FILE.ipa OUT_DIR [BUNDLE_ID] [SECONDS] [MIN_COLOURS]}"
ID="${3:-com.okayspace.testgame}"
WAIT="${4:-30}"
COLOURS="${5:-0}"
mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"
work="$(mktemp -d)"
unzip -q "$IPA" -d "$work"
app="$(ls -d "$work"/Payload/*.app | head -n 1)"
exe="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$app/Info.plist")"
ls -l "$app" "$app/$exe"
codesign --force --sign - --timestamp=none "$app"
codesign --verify --verbose=2 "$app"

udid="$(xcrun simctl list devices available -j | python3 -I -c '
import json, sys
d = json.load(sys.stdin)["devices"]
runtimes = sorted((r for r in d if "iOS" in r), key=lambda r: [int(x) for x in r.rsplit("iOS-", 1)[-1].split("-") if x.isdigit()])
for r in reversed(runtimes):
    for dev in d[r]:
        if dev.get("isAvailable") and dev["name"].startswith("iPhone"):
            print(dev["udid"]); sys.exit(0)
sys.exit(1)')"
echo "run_simulator: device $udid"
xcrun simctl boot "$udid" 2>/dev/null || true
xcrun simctl bootstatus "$udid" -b
xcrun simctl install "$udid" "$app"
launched="$(xcrun simctl launch --stdout="$OUT/app_stdout.log" --stderr="$OUT/app_stderr.log" "$udid" "$ID")"
echo "run_simulator: $launched"
pid="${launched##*: }"
sleep "$WAIT"
alive=0
if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then alive=1; fi
xcrun simctl io "$udid" screenshot "$OUT/simulator.png" || true
xcrun simctl spawn "$udid" log show --last 10m --style compact --predicate "process == \"$exe\"" > "$OUT/app_os_log.txt" 2>&1 || true
cp "$HOME"/Library/Logs/DiagnosticReports/"$exe"* "$OUT"/ 2>/dev/null || true
echo "---- app stdout"; tail -n 80 "$OUT/app_stdout.log" || true
echo "---- app stderr"; tail -n 80 "$OUT/app_stderr.log" || true
echo "---- os log"; tail -n 80 "$OUT/app_os_log.txt" || true
if [ "$alive" != 1 ]; then
  echo "run_simulator: FAIL: the app is not running ${WAIT}s after launch (crashed or quit; see the logs and crash reports above)" >&2
  exit 1
fi
echo "run_simulator: the app is still running after ${WAIT}s"
if [ "$COLOURS" != 0 ]; then
  python3 -I "$(dirname "${BASH_SOURCE[0]}")/check_screenshot.py" "$OUT/simulator.png" "$COLOURS" || {
    xcrun simctl terminate "$udid" "$ID" || true; exit 1; }
fi
xcrun simctl terminate "$udid" "$ID" || true

#!/usr/bin/env bash
# Sign an .ipa from okay-ipa on a Mac with Apple's codesign, for when the owner has an Apple developer account (TestFlight, the
# App Store, or installing without a sideloading tool). Not needed for testing: Sideloadly signs the unsigned .ipa itself.
#
#   sign_ipa.sh IN.ipa OUT.ipa            ad hoc (codesign -s -): runs in the Simulator, not on a phone
#   OKAY_IOS_SIGN_IDENTITY="Apple Distribution: ..." OKAY_IOS_PROFILE=/path/app.mobileprovision sign_ipa.sh IN.ipa OUT.ipa
#
# The certificate must already be in a keychain (the workflow imports it from a GitHub secret into a temporary keychain); the
# profile's entitlements are used. Nothing secret is stored in the repository or printed (CLAUDE.md rule 15).
# Written from the codesign(1) and security(1) manual pages and Apple's "Distributing your app" documentation.
set -euo pipefail
IN="${1:?usage: sign_ipa.sh IN.ipa OUT.ipa}"
OUT="${2:?usage: sign_ipa.sh IN.ipa OUT.ipa}"
IDENTITY="${OKAY_IOS_SIGN_IDENTITY:--}"
PROFILE="${OKAY_IOS_PROFILE:-}"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
unzip -q "$IN" -d "$work"
app="$(ls -d "$work"/Payload/*.app | head -n 1)"
args=(--force --sign "$IDENTITY" --timestamp=none)
if [ "$IDENTITY" != "-" ]; then
  [ -f "$PROFILE" ] || { echo "sign_ipa: OKAY_IOS_PROFILE must name the provisioning profile for a real identity" >&2; exit 2; }
  cp "$PROFILE" "$app/embedded.mobileprovision"
  security cms -D -i "$PROFILE" > "$work/profile.plist"
  /usr/libexec/PlistBuddy -x -c 'Print :Entitlements' "$work/profile.plist" > "$work/entitlements.plist"
  args=(--force --sign "$IDENTITY" --entitlements "$work/entitlements.plist")
fi
codesign "${args[@]}" "$app"
codesign --verify --strict --verbose=2 "$app"
rm -f "$OUT"
out_abs="$(cd "$(dirname "$OUT")" && pwd)/$(basename "$OUT")"
(cd "$work" && zip -qry "$out_abs" Payload)
echo "sign_ipa: $OUT ($([ "$IDENTITY" = "-" ] && echo "ad hoc" || echo "signed"))"

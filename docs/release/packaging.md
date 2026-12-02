# Packaging & distribution layout

> **What this is:** The Windows distribution is laid out so a user double-clicks one thing at the top and everything else is tucked away.
>
> **Status:** Reference page for this feature. Kept as written; not extended (rule 5).
>
> **Last checked:** 2026-11-29 (layout against `scripts/build-windows-dist.sh`; SDL2.dll gone; game export against `editor/BuildGame.cpp`).

The Windows distribution is laid out so a user double-clicks one thing at the top
and everything else is tucked away. This is the **canonical layout** — builds
(and the `scripts/build-windows-dist.sh` script) follow it.

```
OkaySpace.exe        ← the launcher: start here (sign in, create/play games)
README.txt           ← short "what do I run" note
THIRD_PARTY_NOTICES.txt
Tools/
  OkayEngine.exe        the editor (make games)
  OkaySpacePlayer.exe   standalone runtime that plays an exported game
  OkaySpaceScriptEditor.exe, OkaySpaceVisualScript.exe, OkaySpaceBrowser.exe, OkayConsole.exe, okay.exe   programs of their own and the command line (required)
  okayspace-relay.exe   optional multiplayer NAT relay (see relay.md)
  VERSION.txt
  THIRD_PARTY_NOTICES.txt
```

(Plus `Assets/` and `examples/`, and optional tools such as `okay-content.exe` when they were built: see the script.)

## No DLLs any more (history: "Why SDL2.dll appears twice")

SDL2 left every program on 2026-11-27 (`docs/platform/sdl_removal_plan.md`), so no `SDL2.dll` ships, beside the launcher or in `Tools/`.
The C/C++ runtime is linked statically (`cmake/mingw-w64-x86_64.toolchain.cmake`); `-DOKAY_STATIC_SDL=ON` keeps its old name and now
links everything with `-static`. Until then every `.exe` was linked against SDL2 and needed `SDL2.dll` in its own folder, which is why
the old layout had two copies. The only DLL the script can add is `steam_api64.dll`, and only when `STEAMWORKS_SDK_PATH` is set.

## Building it

```bash
./scripts/build-windows-dist.sh        # -> build-win-dist/ in the layout above
```

The script builds the launcher, editor, player, the three programs of their own and the relay, then arranges them as
shown and writes `README.txt`. Zip `build-win-dist/` for release. (`SDL2_MINGW_PREFIX` is no longer needed.)

## Code signing (Authenticode)

Unsigned programs make Windows SmartScreen show "unknown publisher" the first time someone runs them. The release
workflow can sign OkaySpace.exe, OkayEngine.exe, OkaySpacePlayer.exe and OkaySpace-Setup.exe. It uses `scripts/sign-windows.sh` (osslsigncode, runs on the Linux runner) and signs **before** the zip, the
installer and the checksums are made, so every file a user can download carries the same signed bytes and the checksums in
`versions.json` match them.

**Without a certificate nothing changes:** the step prints a warning and the release stays unsigned, as before. **With one,
any failure fails the release**: it never ships half-signed or silently unsigned.

What you need to do (once):

1. Get a **code-signing certificate** (OV or EV) from a certificate authority, as a `.pfx` / `.p12` file with its private
   key. An EV certificate builds SmartScreen reputation faster. Include the intermediate certificates in the file.
2. Base64-encode it: `base64 -w0 mycert.pfx` (on macOS: `base64 -i mycert.pfx`).
3. In the GitHub repository: Settings > Secrets and variables > Actions > New repository secret. Add:
   - `WINDOWS_SIGN_PFX_BASE64`: the base64 text from step 2;
   - `WINDOWS_SIGN_PFX_PASSWORD`: the certificate's password (the secret may be empty if the file has none).
4. Run the next release. The log of "Sign the Windows programs" lists each file as `signed ...`.

The certificate and password only travel through environment variables and private temp files that are deleted at the end;
they are never printed and never put on a command line. Signatures are timestamped (DigiCert, then Sectigo, then
GlobalSign as fallbacks; `WINDOWS_SIGN_TIMESTAMP_URLS` overrides the list), so they stay valid after the certificate
expires; signing without a timestamp is refused outside of tests. After signing, the script verifies each signature against
the certificate's own chain; a chain problem (a self-signed test certificate, or an intermediate missing from the `.pfx`)
is reported as a warning because Windows may not trust it.

`scripts/release-local.sh` runs the same script when `WINDOWS_SIGN_PFX_BASE64` is set in your environment. The test
`sign_windows` (tests/scripts/test_sign_windows.sh) signs a small program with a throwaway certificate and covers the
refusals; it is skipped when osslsigncode, openssl or MinGW is missing.

Not covered: kernel drivers (the anti-cheat does not use one), macOS notarization, and Azure Trusted Signing or other
cloud signing services (they need a different tool than a `.pfx` file).

## Shipping a single *game* (not the toolset)

When you export a game from the editor (**File → Build Settings…**), that output is its
own self-contained folder — `<YourGame>.exe` (a copy of the player runtime) +
`<YourGame>_Data/` (no `SDL2.dll` since 2026-11-27; Build Game removes one an older export left) (your scenes, only the assets they use, StreamingAssets and `build.json`).
See [build_pipeline.md](build_pipeline.md) for the layouts and options. For Steam auto-updates, upload that folder as your depot
(see [steam_release.md](steam_release.md)).

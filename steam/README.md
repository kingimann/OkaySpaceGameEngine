# Releasing OkaySpace on Steam (SteamPipe) — App 1172560

These scripts publish the **whole OkaySpace application** (launcher + editor +
player + relay) to Steam so installed copies **auto-update**: upload a new build,
set it live, and every player's Steam client patches itself on next launch.

## Files
- `app_build_1172560.vdf` — build script (app + depot + auto-publish branch)
- `depot_build_1172561.vdf` — depot 1172561 contents (everything in the dist)
- `upload.sh` / `upload.bat` — wrappers that run `steamcmd`

The depot content is the Windows distribution in `../build-win-dist/`
(`OkaySpace.exe`, the other programs and `Tools/`; no third-party DLL since SDL2 left on 2026-11-27), produced by
[`scripts/build-windows-dist.sh`](../scripts/build-windows-dist.sh) — see the
layout in [../docs/release/packaging.md](../docs/release/packaging.md). `upload.sh` builds it if
it's missing.

## One-time setup
1. Install [SteamCMD](https://developer.valvesoftware.com/wiki/SteamCMD) on PATH.
2. Steamworks account with **builder** access to App 1172560, with Depot 1172561
   attached to the app's build/package in the dashboard.
3. On the Steamworks **Store/App** pages, set up the store listing, then the app
   has to pass Valve review before the first public release (a one-time gate;
   updates after launch don't need re-review).

## Each release
```bash
# Optional — real Steam achievements/cloud (bundles steam_api64.dll automatically):
# export STEAMWORKS_SDK_PATH=/path/to/steamworks_sdk
STEAM_USER=your-builder-account ./upload.sh
```
- `upload.sh` builds `../build-win-dist/` (if absent) and uploads it. The build
  **bakes in App ID 1172560** automatically (`OKAY_STEAM_APP_ID`), so the shipped
  exes report as this app — no `steam_appid.txt` needed in the depot (Steam injects
  the id at launch).
- Without `STEAMWORKS_SDK_PATH` the build uses the simulation backend: a valid
  release that runs fine, it just doesn't talk to the live Steam client. Set it to
  light up real achievements/stats/cloud (and ship `steam_api64.dll`).
- First login prompts for password + Steam Guard; SteamCMD caches the session
  afterward (good for a CI builder account).
- **Go live:** by default the build uploads but isn't published — open the
  Steamworks **Builds** page, pick the new build, set it live on `default`.
  Players auto-update from there.

## Auto-publish (skip the manual "set live")
Steam does not let an upload set the `default` branch live by itself (Valve: "the default branch cannot be set live
automatically"; it is done in the App Admin panel, or through the Steamworks Web API with a Steam Mobile confirmation).
`"setlive" "beta"` (or any other beta branch) does work: test on that branch, then set the build live on `default` on the
Builds page. The launcher's Publishing Manager (`docs/release/publishing_manager.md`) writes these scripts from a product,
refuses `default` in SetLive, and sets `default` live through the Web API with a typed confirmation.

## Notes
- `"preview" "1"` in the app-build VDF = dry run (validate, no upload).
- SteamPipe ships only changed chunks, so updates are small/fast.
- Bump the `desc` field per release — it's the label on the Builds page.
- Cross-compiling the dist from Linux is fine for upload; Steam stores the bytes
  regardless of where they were built. (A native Windows build works too.)

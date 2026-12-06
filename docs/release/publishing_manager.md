# Publishing Manager (design note)

> **What this is:** The internal record of the launcher's Publishing Manager core: how it is built, what it does itself and
> what it leaves to each store's website, and which Steamworks facts are confirmed or unverified.
>
> **Status:** Internal record. The core (no UI) was built on 2026-12-06 on the owner's request and CLAUDE.md rule 24f. It has
> been tested on Linux only and never run against a real Steam account.

Feature map: [18.23](../feature_map/18-build-export-release.md). Code: `launcher/Publishing/` (entry `Publishing.hpp`, namespace
`okaypub`). Test: `publishing` (`tests/test_publishing*.cpp`, `tests/fake_steamcmd.cpp`).

## 1. What the owner asked for

A Publishing Manager in the launcher's admin section, starting with Steamworks. The owner's points:
- It must work for real: no placeholder screens, no faked answers, no buttons that do nothing.
- Where a store has no official API for a step, the admin gets guided manual steps instead.
- Each store has its own adapter (Steam, Epic, GOG, itch.io, Microsoft Store, Apple App Store, Google Play, OkayStore), all behind one publishing interface.
- Credentials are stored securely.
- Every action goes into an audit log.
- Production changes need a confirmation first.
- Existing systems are reused, not copied.

## 2. Layout

| File | What it does |
|---|---|
| `PublishingModel.hpp/.cpp` | The catalog of products: kind, parent for DLC, version, platforms, release status, Steam settings (app id, build account, SteamID, depots with OS / arch / content folder / exclusions, branches), other stores' id fields, the store page draft, build history, and the ticked website steps. It is saved with `okay/Core/Json.hpp` to `<config>/publishing/products.json` (`okay::account::DefaultConfigDir`). 64-bit ids are stored as text. It holds no secrets. |
| `Storefronts.hpp/.cpp` | `StoreAdapter`: each store lists a `Capability` per `Operation`, one of **Direct**, **Guided** or **NotAvailable**, with a plain sentence, the official link and the steps. |
| `SteamPipe.hpp/.cpp` | Writes the app_build and depot_build VDF files, builds the steamcmd argument list and the masked command line, and reads steamcmd's output with `OutputReader`. |
| `SteamCmd.hpp/.cpp`, `SteamCmdDownload.cpp` | Finds steamcmd; downloads it from Valve when the admin asks (through the launcher's `okaydl::DefaultFetch` and `ExtractZip`); runs the `+quit` check; runs uploads as a `Job` through `okaycli::Child` (polled once a frame, cancel, Steam Guard code on standard input, masked log file); runs the diagnostics. |
| `SteamWebApi.hpp/.cpp` | The Steamworks Web API over `okay::backend::Transport`. Also the go-live and rollback plans and their confirmations. |
| `StorePage.hpp/.cpp` | The artwork table, file checks (`okay::GetImageFileInfo`), text checks and the preview layout. |
| `PublishingWizard.hpp/.cpp` | The ten guided steps. Each step's state is worked out from the model and the ticked steps; it is never stored. |
| `SteamFeatures.hpp/.cpp` | The Steam features catalogue, Auto-Cloud lines, the Steam Input actions file skeleton, the achievements CSV and missing ids, and the Steam Deck checklist. |
| `PublishingSecrets.hpp` | The publisher key and build password, each in its own file under `<config>/publishing/secrets/`, through `shared/SavedSecret.hpp` (DPAPI on Windows, a 0600 file elsewhere). |
| `PublishingAudit.hpp/.cpp` | `AuditSink`. `RpcAuditSink` sends to `log_publishing_action` through the admin's session (the path `OfficialAdmin.hpp`'s `OaLog` uses). `FileAuditSink` is an append-only `<config>/publishing/audit.log` and the fallback. `CanDo` calls `publishing_can`. |
| `PublishingExport.hpp/.cpp` | Runs the editor's headless export (`OkayEngine --build-game SCENE OUT_DIR --layout --version --build-number --report`) as a depot's content, or checks an existing folder such as `build-win-dist/`. |
| `Publishing.hpp/.cpp` | The entry file. `SteamUpload` runs one upload: it writes the scripts, runs steamcmd, logs to `<config>/publishing/logs/<product>/upload-<time>.log`, records `upload_start` and `upload_done` (or `upload_failed`), and returns the build history line. |

`tools/okay-cli/Process.hpp` gains `Child::StartWithInput`, `WriteInput` and `CloseInput`: a standard input pipe, with no SIGPIPE on POSIX. No `<mutex>` or `<thread>` is used anywhere (rule 21a). Everything is polled.

### For the UI
- **Upload:** call `SteamUpload::Start(configDir, product, UploadRequest, FindSteamCmd(...), &auditSink, err)`. Then each frame:
  - call `Poll()`;
  - read `State()` (phase, percent, bytes, speed, build id, error and fix text);
  - read `TakeLines()` for the log view.
- **Steam Guard:** when the phase is `WaitingForGuardCode`, call `SupplyGuardCode(code)`. If that returns false, run again with `UploadRequest::login.guardCode`.
- **Cancel:** call `Cancel()`.
- **After the upload:** call `Finished(record)`, add the record to the product's history, then `SaveCatalog`.
- **Go live:**
  - Beta branch: `WebApi::SetBuildLiveBeta`.
  - Default branch: `PlanGoLive`, show `plan.summary` and `plan.phrase`, the admin types the phrase, then `SetBuildLiveConfirmed(plan, Confirmation{app, branch, build, typed}, steamId, desc)`. A 201 answer is `pendingMobileConfirmation`: show "waiting for mobile confirmation".
  - Rollback: `PlanRollback` (it checks the build against `GetBuilds` and the history), then the same confirmation.
- **Permissions:** ask `CanDo(AccountPoster(account), Permission::Upload / GoLive / Secrets)` before showing those controls. The server still enforces them.
- **Action names:** `connect`, `config_change`, `diagnostics`, `tool_install`, `upload_start`, `upload_done`, `upload_failed`, `golive_beta`, `golive_default`, `golive_rollback`, `secrets_save`, `secrets_forget`.
- **Audit detail keys:** never put passw, secret, token, key, credential, authorization or cookie in a detail key name. `CheckEvent` refuses them before sending.

## 3. Direct or guided, per store

**Steam (built):**
- **Direct:**
  - list apps;
  - upload a build (steamcmd);
  - set a build live on a beta branch;
  - set a build live on the default branch (Web API with the account's SteamID; Steam asks for approval in the Steam Mobile app; an upload's SetLive can never do it);
  - roll back;
  - build history;
  - branches;
  - read achievements and stats;
  - read Workshop items;
  - read sales rows.
- **Guided (Steamworks site, with Valve's link and steps):**
  - create an app (Steam Direct fee) or DLC;
  - store page text;
  - artwork, screenshots and trailers (checked here first);
  - pricing;
  - review;
  - the Release button;
  - defining achievements;
  - Auto-Cloud roots;
  - Steam Input official configs;
  - the Deck review.

**Epic, GOG, itch.io, Microsoft Store, Apple App Store, Google Play:** registered with the status "not built yet". Every operation is NotAvailable and names the store's own tool: BuildPatchTool, GOG Galaxy Pipeline Builder, butler, Partner Center, Xcode / Transporter with App Store Connect, and Play Console. These tool names and links are from memory and unverified.

**OkayStore:**
- Only the official game is published today, from the existing Admin > Official game tab (`launcher/OfficialAdmin.hpp`, `shared/OfficialGame.hpp`).
- The adapter points there (Guided) for upload, go-live, history and rollback, and does not copy it.
- Wrapping that path directly was not done: it publishes the one official game to the `releases` bucket, not arbitrary products.

## 4. Where each fact comes from

All facts were found by search of Valve's pages on 2026-12-06; direct page fetches were blocked. **[C]** means confirmed in the search text. **[U]** means from memory: unverified, and marked so in the code.

### SteamPipe ([partner.steamgames.com/doc/sdk/uploading](https://partner.steamgames.com/doc/sdk/uploading))
- [C] AppBuild keys AppID, Desc, ContentRoot (relative to the script), BuildOutput, Preview and Depots.
- [C] SetLive works for a beta branch only. Valve: "the default branch cannot be set live automatically".
- [C] DepotBuild keys DepotID, FileMapping (LocalPath, DepotPath, Recursive) and FileExclusion.
- [C] A depot may override ContentRoot. [U] That the override goes inside the depot_build file.
- [C] The command is `+login <account> <password> +run_app_build <file>`.
- [C] Errors: "status = 6" (permission, a wrong AppID, or missing or empty content), "Failed to get application info", and "Account Login Denied" (Steam Guard).
- [C] config.vdf keeps the sign-in.
- [U] The success line "Successfully finished AppID ... (BuildID ...)", the progress lines, "Invalid Password", "Rate Limit Exceeded", the Steam Guard prompt texts, "Two-factor code mismatch", and exit code 7 after a self-update.

### SteamCMD downloads (Valve Developer Community wiki)
- [C] `https://steamcdn-a.akamaihd.net/client/installer/steamcmd.zip` for Windows.
- [U] The exact Linux and macOS paths (same host and file names).

### Web API ([webapi_overview](https://partner.steamgames.com/doc/webapi_overview), [isteamapps](https://partner.steamgames.com/doc/webapi/isteamapps))
- [C] The host partner.steam-api.com, HTTPS only, with the publisher key as `key`. A missing key gives 403.
- [C] GetPartnerAppListForWebAPIKey v2, GetAppBuilds v1, GetAppBetas v1 and GetAppDepotVersions v1.
- [C] SetAppBuildLive takes steamid, and the steamid is required when betakey is "public" on a released app. A 201 answer means the Steam Mobile app must confirm.
- [C] GetSchemaForGame v2.
- [C] IPublishedFileService/QueryFiles with input_json and a cursor.
- [C] IPartnerFinancialsService GetChangedDatesForPartner (dates, result_highwatermark) and GetDetailedSales (highwatermark_id, max_id), which need the Financial permission.
- [U] SetAppBuildLive's version (v2) and verb (POST).
- [U] "public" as the betakey sent for the default branch.
- [U] v1 for the two financial methods.
- [U] The shape of every answer. The readers accept field names in any case and an object or an array of entries.

### Store assets ([store/assets](https://partner.steamgames.com/doc/store/assets))
- [C] Header capsule 920x430, small capsule 462x174, main capsule 1232x706 and vertical capsule 748x896 (all required).
- [C] Page background 1438x810, library capsule 600x900, library hero 3840x1240, library logo 1280 wide and/or 720 tall (PNG) and library header 920x430.
- [C] Community icon 184x184 JPG and shortcut icon 256 or 512 (PNG or ICO).
- [C] Achievement icons are square, 64 to 256.
- [C] Screenshots are at least 1920x1080, 16:9.
- [U] At least 5 screenshots, and PNG or JPG for capsules.
- Text limits are not confirmed, so the text checks only give advice.

### Review and release ([review_process](https://partner.steamgames.com/doc/store/review_process), [releasing](https://partner.steamgames.com/doc/store/releasing), [appfee](https://partner.steamgames.com/doc/gettingstarted/appfee))
- [C] 3 to 5 business days per review; submit at least 7 business days before the date; the store page before the build; two weeks of Coming Soon.
- [C] Steam Direct is USD 100, recouped after USD 1,000, not payable from the Steam Wallet. Identity and tax checks take about 15 to 30 days.
- [C] Release is a manual button.

### Features
- [C] Auto-Cloud limits (260 characters, 100 MiB per write, 200 MiB per file).
- [C] The Steam Input actions file name and folder.
- [C] Achievements live only after Publish.
- [C] DLC "Add New DLC".
- [C] Deck badges, and the Input, Display and Proton criteria.
- [U] The Auto-Cloud root names, the Steam Input VDF layout, and the Deck "Seamlessness" items.

## 5. Security
- The steamcmd password goes only into the program's argument list. It is never written to products.json, a log, the audit or chat. While the program runs, another program on the same PC could see the argument list. Valve's own command form does the same; leaving the password empty uses steamcmd's saved sign-in.
- Every logged line and the logged command line are masked with the password and any Steam Guard code (`MaskSecrets`). A test runs a whole upload with a steamcmd stand-in that prints the password back, then searches every file written for the password and the key.
- The publisher key goes in the request as `key` (Valve's form). `LastRequest()` and `RedactKey` hide it. The key never appears in an error text.
- The default branch and every rollback need a `Confirmation` naming the same app, branch and build, plus the typed phrase. A mismatch sends nothing.
- The audit refuses detail keys that look like secrets, and values that look like Bearer, Basic or JWT credentials, before sending.

## 6. Limits and what is next
- No admin page yet: the UI is the next piece.
- Never run against a real Steam account. Everything in section 4 marked [U] needs a real run to confirm.
- On Windows, steamcmd may read the Steam Guard prompt from the console rather than standard input (unverified). The fallback is `LoginInfo::guardCode` (`+set_steam_guard_code`).
- The other stores' adapters are not built.
- No sales report UI or analysis: only the raw row count and the next highwatermark are read.
- `steam/` (app 1172560) keeps its hand-written VDFs and `upload.sh`. A product with the same app and depot gives the same upload from the Publishing Manager.

## 7. Sources of the code
- All of it is our own, written from the pages above.
- The VDF writing (`VdfText`, and the shape of the two files) was brought over from the Store Kit on `origin/claude2/archive` (c691622b2, `engine/src/Platform/StoreExport.cpp`), which was written from the same Valve page. It was extended to several depots, Preview and the refused default branch.
- The Store Kit's `SteamWebApi.cpp` was not brought over: it had its own JSON reader, so `okay/Core/Json.hpp` is used instead.
- IP check: Steam, Steamworks, SteamCMD, Epic, GOG, itch.io, Microsoft, Apple and Google appear only as names of the stores and tools we connect to. No logo, artwork or code of theirs is used. SteamCMD is downloaded from Valve on the admin's request and never shipped (rule 24f).

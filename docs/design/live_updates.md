# Live Updates: design note (foundations and the running game, 2026-11-28)

Internal record. Owner request 2026-11-28: a native Live Update System, integrated with OkayBackend, with a replaceable storage
provider. This round builds the foundations only. Feature map: 18.11 (system "Live Updates"); remote config: 49.4.

## Decision: grow out of content delivery, not a new system

Content delivery (`shared/Content*.hpp`, 18.11) already had most of the core: a signed manifest of data and scripts (never code),
a sync state machine over an abstract `Transport`, resume by byte range, SHA-256 checks before a file is visible, the previous version
kept, a commit record written last, a replay floor, `Rollback`, and an overlay that serves downloaded files first and keeps the last
good version when offline. A second system beside it would be a copy (rules 19c, 19d). So Live Updates IS content delivery, extended
in place, and gets the one name "Live Updates" (rule 19e; the old names are aliases).

What was extended:

| Existing | Extended with |
|---|---|
| `ContentManifest.hpp` | kind `config`; headers `min-game` (the exported game's own version) and `apply` (when to make it visible); headers in any order; `Diff` (added, changed, removed) |
| `ContentTransport.hpp` `Transport` | is now the storage provider: `List` and `Put` (default "not supported"), `GetWhole`; `FileTransport` lists and puts (temp file + rename) |
| `ContentSync.hpp` | `gameVersion`; `stageOnly` -> `Status::Staged`; `ApplyStaged` (no network; signature and every hash checked again); `rolled-back.txt`; start-up guard `BeginLaunch` / `MarkLaunchGood` |
| `tools/okay-content` | file-kind table and folder scan moved to `ContentPublish.hpp`; `publish <folder> <dest-folder>`; `--min-game`, `--apply` |
| `GameContentValidators.hpp` | `.okaylive` checked before it is visible |
| Cvars (`Core/Cvar`, 49.4) | the remote source they lacked: `LiveConfig::ApplyTo` |

What is new (no older code did these): `ContentPublish.hpp` (publish only what changed), `ContentPolicy.hpp` (`CheckCompat`,
`DecideApply`), `ContentLiveConfig.hpp` (`LiveConfig`), `ContentBackendStorage.hpp` (`StorageTransport` over the existing
`okay::backend::Storage` interface). Nothing in the core names a storage service; the Supabase provider stays behind
`okay::backend::Storage`.

## How the pieces fit

* **Content separate from programs.** The exported game ships its programs; content versions come from the signed manifest and are
  read through the overlay. A content version needs no rebuild. `min-app` (engine) and `min-game` (the game) say what it needs.
* **Storage provider.** `Get` (whole or from a byte offset), `List`, `Put`. Local folder: full (tests, offline, LAN). OkayBackend
  Storage: whole-object reads (no range, so a cut download restarts that file), listing through folders, upload with replace.
* **Publish.** Check everything first (manifest, signature against the game's key, every local file's size and hash, version goes up),
  send new and changed files, re-send unchanged files the server lost, then the signature, then the manifest last. Between the last
  two a client can see a new signature with the old manifest and refuses it for one run (safe, keeps its content). Removed files stay
  on the server (a client still finishing the previous version may need them).
* **Delta download.** Unchanged files are linked from the previous version; only changed files are fetched (`Sync`, unchanged).
* **Staged apply.** `stageOnly` downloads and verifies into `trees/<n>.tmp` and writes `staged.txt` last. `ApplyStaged` makes it
  visible when `DecideApply` says so: start-up always; `Immediately`; `AtLoadingScreen` when one is up; `BetweenMatches` when no match
  runs; `NextLaunch` only at start-up. The manifest's `apply` beats the game's default; neither means next launch.
* **Rollback.** `Rollback` (a failed hot-apply, or by hand) puts the kept previous version back and records the bad one in
  `rolled-back.txt`, so it is never downloaded again; only a newer version is taken. The start-up guard counts starts that never reach
  `MarkLaunchGood`; at 2 the version is rolled back. A version that started fine once is not blamed later.
* **Signing.** Only the existing code: `CheckSignature` / `MakeSignatureFile` (`okayac::ed25519`, libsodium where it is built in;
  rule 18). A live config is a file in the signed manifest, so its hash is signed; it needs no key or signature of its own.
* **Compatibility.** `CheckCompat(server, client, rules)`: protocol ranges must meet; game version exact, same major.minor, or any;
  content equal by default, a client may be N versions behind; a client ahead is refused unless allowed. Says who has to update.

## In the running game (round 2)

`okaycontent::LiveUpdates` (`shared/GameContent.hpp`) is the exported game's part; `player/main.cpp` owns one (`Global()`). It is the
existing start-up wiring extended, not a second one: `StartGameContent` stays as its optional blocking sync (`sync-at-start=1`).

* **Start** (game thread, before content loads): `BeginLaunch`; a version staged last time is applied (`ApplyStaged`, full re-hash: the
  files sat on disk); the overlay and the live config are loaded; the config goes to the Cvars (again after the standard cvars are
  registered). If the version changed, `BeginLaunch` runs again so this start counts for the version it really runs.
* **Background check**: one `okay::thr` thread runs `Sync` with `stageOnly` and nothing else. It writes only `trees/<n>.tmp`, `staging/`
  and `staged.txt`, uses the Transport alone, and queues its log lines (the game thread writes them). The game thread never applies while
  a check runs; an apply asked for meanwhile waits for it. Every `check-minutes` (default 10; 0 = once at start).
* **Validation on the game thread**: the engine's graph and script parsers are not made for other threads, so the thread stages without
  the validator and `ApplyStaged` runs it at apply time. A refused version is recorded in `rolled-back.txt` (never downloaded again).
  A version staged by this same process is applied without the SHA-256 pass (sizes and signature still checked), so an apply between
  frames does not hash gigabytes on the game thread.
* **When it applies** (`DecideApply`): `Immediately` in the next `Tick`; `AtLoadingScreen` at the next scene load (`Scene::BeforeFileLoad`,
  a hook run just before a requested load replaces the scene; the scene then comes from the new version); `BetweenMatches` when the game
  said a match ended (`LiveUpdate.SetInMatch(false)`) or calls `LiveUpdate.ApplyPending()`; `NextLaunch` only at start. A game that never
  reports matches gets `BetweenMatches` versions only from its own `ApplyPending` call.
* **What reloads**: the live config at once (and again when a scheduled value starts or ends); the scene build list is re-pointed at the
  new version (`SceneManager::SetScenePath`). Scenes, graphs, models, textures and sounds that changed are read from the new version at the
  next scene load. Nothing is reloaded in place yet (no texture or mesh hot swap, the running scene is not reloaded).
* **Start-up guard after a hot apply**: `BeginLaunch` runs for the new version, so a crash right after it counts against it; the start is
  marked good after 5 s of play.
* **Scripts**: `LiveUpdate.*` / `live_update_*` in the shared script table (one binding for every language and the Visual Script Engine
  API nodes) over hooks in `okay/Core/LiveUpdates.hpp` that the game fills; the engine never includes the shared/ Live Updates code.
* **Multiplayer**: `NetworkManager::LiveVersions` (off by default; the exported game turns it on with Live Updates and keeps the content
  version current). The client sends a version line after its resume token (0 when it has none, so an older server reads the same
  fields); the server refuses with `CheckCompat`'s words and sends its own line and rules in the Welcome (flag bit 7), so the client
  judges it with the same rules. A checking server refuses a client that sends nothing.
* **Dedicated server**: no frame loop, so no background checks: it takes the newest content with one sync before it opens
  (`syncAtStart`), reports that content version at every join, and counts its start as good when it stops cleanly (`MarkGood`).
* **Build Game**: Build Settings > Game > Live Updates writes `content.okayconfig` (address, game id, public key, apply default, check
  interval; `WriteConfigText`, read back by `ParseConfigText`) into the data folder; problems that would make every update fail are
  build-report warnings. Content is downloaded into the save folder, never into the game folder.

## The app's own updates (2026-12-02)

The OkaySpace app (the Rust app, 17.1.15) uses Live Updates unchanged for its own content, and one small list for its program
(`engine/src/CApi/Updates.cpp`, `okay_updates_*`; feature map 18.11.14). Decision: no second updater. The content is a game like any
other (game id `okayspace-app`, bucket `game-content`, `rust/app-content/`, published by `.github/workflows/app-content.yml` through
`scripts/publish-content.sh`); the program's list is the launcher's `versions.json` format (schema 1) with an `app` section, in its own
file `releases/app/versions.json` so the phone jobs never rewrite the launcher's list (whose checksums players depend on, CLAUDE.md
rule 13). Both are signed with the update key (`OKAY_UPDATE_SIGNING_SEED` / `OKAY_UPDATE_TRUSTED_KEYS`); the two signature domains
differ, so one can never pass as the other.

* **What may be updated where.** iOS: content and data only; the program is replaced only by installing a new `.ipa` (Apple App
  Review guideline 2.5.2; iOS code signing refuses anything else), so the app opens the file's link in Safari and Sideloadly installs
  it until TestFlight. Android outside Google Play: the app downloads the `.apk` from our server, checks size and SHA-256 against
  the signed list, and hands it to Android's installer (MediaStore Downloads and `ACTION_VIEW`, API 29+, `REQUEST_INSTALL_PACKAGES`
  in the app build only); the person confirms. On Google Play updates would go through Play. The browser version replaces itself.
* **Safety.** A link is used only when it is a public file of our own `releases` bucket; no checksum, no download; a mismatch is
  thrown away; the file is checked again just before it is handed over. A build number at or below the listed one is never
  published, and a published file is never replaced (uploaded without upsert); the list goes up last.
* **Required update.** `minimum` / `minimumBuild` in the list: an older build shows only the update screen.
* **Content timing.** The app's default is the loading-screen moment: a pull to refresh applies a waiting version, otherwise the
  next start does; a version the app does not start with twice is rolled back and never taken again.

## Not done yet (next rounds)

1. Editor Live Updates window: publish, schedule, monitor, pause, roll back (on top of `ScanFolder`, `PublishVersion`, `Diff`).
2. OkayBackend: tables for versions, schedules and the pause switch; publishing from the editor through `StorageTransport` with the
   signed-in account; server-side scheduling.
3. Store files under their SHA-256 on CDN storage, so a cache can never serve old bytes under a changed file's name (today the sync
   refuses such bytes and the update waits).
4. A progress display in the game (the numbers are there: `LiveUpdate.progress`, `status`).
5. Hot-apply in place: textures and meshes reloaded from the new version, the running scene reloaded when the publisher asks; a failed
   reload calls `Rollback`. The loaders still listed as "not wired" in `docs/release/content_delivery.md`.
6. The player reading from an OkayBackend Storage provider directly (it reads http(s):// and file:// addresses today).
7. Cleaning removed files off the server after every client has moved on.

Unverified: everything on Windows (rename over an existing file, hard links, file locking, the background thread) and against a real
storage bucket; the OkayBackend provider was tested with an in-memory Storage only; the player was not run on screen with Live Updates.

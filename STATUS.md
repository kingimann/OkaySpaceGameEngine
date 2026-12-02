# OkaySpace status: what needs work

Last updated: 2026-12-02 (after #1525) - the OkaySpace app has a touch editor, round 1 (branch `claude/app-editor`, not merged): make a project from a template on the phone, see the scene and turn, slide and zoom it with your fingers, tap to pick, drag move / rotate / size handles, Objects and Object Settings (a tablet shows them beside the scene), add shapes, lights, a camera, sprites and Object Templates, Undo, Redo, Save, autosave, and Play in the app with on-screen arrows and Jump (tested on Linux at phone and tablet size, not on a phone); the planet icon goes into the OkaySpace app's iPhone and Android packages at every size (#1525, tested on Linux, not on a phone); the OkaySpace app has Messages (chats with friends and groups, unread counts), the game server list (search, Join on a PC) and the forums (sections, posts, replies, a new post), with report and block on everything; the app's navigation: each tab keeps its own pages, Back from a phone's back button or Escape, tap a tab again to go to its first page or the top, a count of new notifications on Profile, and the app opens where you left it; the app's on-screen keyboard fix (#1523, tested on Linux and the iPhone simulator, not on a phone); the app drawn at the phone's real pixels, sharp on the iPhone (#1524); the move to AWS, round 1 (#1522): one switch per service in `config/backend.json`, files on Amazon S3, your AWS steps are item 11; the OkaySpace app's look is redone (branch `claude/app-ui-1`): icons in the tab bar, a large title under the notch, cards and grouped rows, sheets, toasts, page motion and swipe back; its icon is the OkaySpace planet, drawn at every phone size; the OkaySpace app (the Rust app) runs as an iPhone app: built on GitHub's macOS runners, Home shown in the iPhone simulator, OkaySpace.ipa for Sideloadly; an Android APK of it too; OkayUI works with fingers on phones (tap, drag scroll with momentum, long press, pinch, safe area, keyboard, sharp text at 3x); the editor model is one library (`okay_editor_core`), autosave is out of `editor/main.cpp`, and the player runs as a function with stats and an on-screen error list; okay.exe ships with test builds and updates (#1519); the app's browser test version is on GitHub Pages (#1518); the iPhone app builds and runs in the iPhone simulator (#1516); the mobile app's server side merged (your SQL step is item 9, #1511)

This is the one short page. It says what needs you, what works, what is being built and what is broken. Each line
links to the long page with the details. Keep it short: `scripts/check_status_page.py` fails if it grows past 200 lines.
Whoever merges a PR that changes a line here updates this page in the same PR. Systems are called by their Okay names
(OkayRender, OkayGuard, ...) with a plain word next to each; the list is [okay_names.md](docs/engine/okay_names.md).

## Waiting on you (the owner)

We cannot check the GitHub variables or Supabase from here, so items 1 to 3 are "not done as far as we know". Tell us
when one is done and we take it off.

1. **Update signing key** (makes the launcher refuse a fake update list). On your PC: `python3 scripts/sign_index.py
   genkey`. Put the public key in the repository variable `OKAY_UPDATE_TRUSTED_KEYS` (GitHub > Settings > Secrets and
   variables > Actions > Variables). Keep the private seed in your password manager. Steps:
   [updater.md "Owner steps"](docs/release/updater.md#signed-releases).
2. **OkayGuard (anti-cheat) keys.**
   - Rule-pack key (signs the cheat-detection rules games download): make it with the three `openssl` lines, set the
     variable `OKAY_AC_RULES_KEYS` (public key) and, only if CI should sign, the secret `OKAY_AC_RULES_SIGNING_KEY`.
     Steps: [okay_anticheat.md 12.8](docs/online/okay_anticheat.md#128-the-owners-steps).
   - Game-file key (proves a shipped game was not edited): set the variable `OKAY_AC_TRUSTED_KEYS`. Until then the
     check only reports. Steps: [anticheat.md "Keys: setup for the owner"](docs/online/anticheat.md#keys-setup-for-the-owner).
3. **Deploy the join-ticket function** (so banned players cannot join): `deno run
   supabase/functions/session-ticket/make_key.ts`, then `supabase secrets set OKAY_TICKET_SEED=... OKAY_TICKET_PUBLIC_KEY=...`,
   then `supabase functions deploy session-ticket`. Steps: [anticheat.md](docs/online/anticheat.md) "Nothing is deployed. To go live".
4. **Smaller server steps, if not done yet** (each one switches on a launcher feature that is already built):
   - chat invites and blocking: run `docs/sql/chat_invites.sql`, then run `docs/sql/blocks.sql` again;
   - crash reports into GitHub issues: run `docs/sql/crash_reports.sql`, set the variable `CRASH_ISSUES_ENABLED` to
     `true` ([try it 7f](docs/try_it/7f-crash-reports-detailed-report-sending-gi.md));
   - voice calls: run the voice relay on a public machine and type its address in Settings > Chat
     ([voice-server.md](docs/audio/voice-server.md));
   - nightly clean-up of old anti-cheat records: turn on the `pg_cron` extension in Supabase (until then run
     `select public.ac_purge_old();` by hand).
5. **Try the next test build on Windows.** Since SDL2 and Dear ImGui were removed (2026-11-27), the editor and the
   launcher run on our own window layer and our own UI. We have only run them on Linux. Please open the launcher and
   the editor and tell us what is wrong ([try it 7v](docs/try_it/7v-test-builds-try-a-branch-before-it-is-re.md)).
6. **Decisions still open.** We use the default until you say otherwise:
   - OkayWinRun (`okay-winrun`) replaces Wine as OkayMS's test runner (`OKAYMS_RUNNER=own`)? Default: **no**, Wine stays.
   - The 15 infrastructure choices (script JIT off, plugins not sandboxed, named pipes, ...): defaults in
     [infrastructure_plan.md](docs/engine/infrastructure_plan.md#decisions-the-owner-is-asked-for-with-the-default-used-until-told-otherwise).
   - OkayGuard (anti-cheat) D2 to D9 and D11 (ban scope per game, retention 90 days, children's mode on, ...): defaults in
     [okay_anticheat.md section 9](docs/online/okay_anticheat.md#9-owner-decisions).
   - Later, yours: Windows code signing, a privacy text check by a lawyer, a patent check before anti-cheat goes wide.
7. **Deploy OkayGateway** (our own API gateway: checked admin actions, developer API keys, rate limits, a security log;
   branch `claude2/okay-gateway-1`, not merged). Three steps in order, so released launchers keep working: run the SQL and
   deploy the function, release the launcher that uses it, then the lock-down SQL. A token from your environment, never
   chat: [okay_gateway.md "Rollout order"](docs/online/okay_gateway.md#12-rollout-order-keeps-every-released-launcher-working).
8. **Later: an Apple developer account** (paid) for TestFlight and the App Store. Not needed for testing: the iOS test
   .ipa is unsigned and Sideloadly signs it with your free Apple ID ([ios.md](docs/platform/ios.md)).

9. **Run the mobile app's SQL** (#1511; or give me a working Supabase access token and I run it), in the Supabase SQL editor, in this
   order: `docs/sql/project_sync.sql`, `docs/sql/test_sessions.sql`, `docs/sql/notifications.sql` (run it again after the
   other two if you ran it first), `docs/sql/avatars.sql`, `docs/sql/workshop_platforms.sql`, then `docs/sql/gateway.sql`
   again if OkayGateway is deployed (its audit knows the two new buckets). Then deploy `supabase/functions/delete-account`
   again (it now also removes cloud projects, test sessions, notifications and the two new buckets' files). Push
   notifications to a sleeping phone need Apple and Google push keys; not asked for yet.
10. **Turn on GitHub Pages for the app's test link** (one time): repository Settings > Pages > Build and deployment >
   Source: **GitHub Actions**. Then every change to main publishes the app to https://kingimann.github.io/OkaySpaceGameEngine/
   (workflow `mobile-web`). It stays free while the repository is public.
11. **The move to AWS, step 1 (files)** (branch `claude/backend-aws-1`, not merged; nothing changes until you do this): make an
   AWS account, deploy `deploy/aws/okayspace.yaml` in CloudFormation, paste its `BackendJson` output to Claude, and put the
   `okayspace-publish` user's two keys in the GitHub secrets `AWS_ACCESS_KEY_ID` and `AWS_SECRET_ACCESS_KEY` (never in chat).
   Then every release and test build also goes to S3. Steps: [deploy/aws/README.md](deploy/aws/README.md).

## Works today (try it)

Status words: "tested" means automated tests pass on Linux. **Windows unverified** means nobody has run it on a
Windows PC yet; you would be the first. The full list is [docs/try_it.md](docs/try_it.md).

| Area | Where in the Windows release | Try it |
|---|---|---|
| OkayLauncher (the launcher): sign in, projects, Versions, chat | `OkaySpace.exe` (Windows unverified since the UI change) | [okayui-round10](docs/try_it/okayui-round10.md), [7g](docs/try_it/7g-install-uninstall-and-versions-look-at-t.md) |
| OkayEditor (the editor) basics: menus, Objects, Object Settings, plain part names | `Tools\OkayEngine.exe` (Windows unverified) | [16](docs/try_it/16-main-menu-bar-cleaned-up.md), [names1](docs/try_it/names1-plain-part-names.md) |
| Templates and example scenes | New Project; the `examples` folder (File > Open Scene) | [7e](docs/try_it/7e-every-template-is-tested-and-what-was-fi.md) |
| OkayPackage: build a game (Build Settings) | Editor: File > Build Settings (Ctrl+B) (Windows unverified) | [bs2](docs/try_it/bs2-build-settings-search-game-and-advanced-.md) |
| OkayVisual (Visual Script) | Editor: View > Editors & Tools > Visual Script | [vsclarity](docs/try_it/vsclarity-visual-script-nodes-explain-themselves.md) |
| OkayScript and C# scripts | A script on an object; C# on our own interpreter: Add Component > Scripts > New C# Script..., `examples\csharp\csharp_scripts.okayscene` (branch `claude2/csharp-own-1`, Windows unverified) | [oscript](docs/try_it/oscript-one-table-of-script-functions.md), [csharp.md](docs/scripting/csharp.md) |
| OkayPhysics (physics), materials, toys | `examples\physics\...`, `examples\physics_toys\...` | [pe1](docs/try_it/pe1-physics-engine-quality-our-own-engine-core.md), [pt1](docs/try_it/pt1-physics-toys-conveyor-force-field-gravit.md) |
| Player controller, OkayInput (input) | New Project > First / Third Person; `examples\input\input_playground` | [one-controller](docs/try_it/one-controller-one-player-controller-for-first-and-thir.md), [one-input](docs/try_it/one-input-one-input-system.md) |
| Cars and boats | New Project > Driving World; `examples\boat\boat_lake` | [vehicle-1](docs/try_it/vehicle-1-open-world-driving-cars-presets-driving-.md), [boat1](docs/try_it/boat1-water-waves-floating-things-and-a-boat-t.md) |
| OkayRender and OkayWorld: cameras, lighting, water, wind | `examples\camera`, View > Lighting, `examples\water`, `examples\wind` | [cam-up](docs/try_it/cam-up-camera-rigs-and-effects.md), [7lit](docs/try_it/7lit-lighting-upgrade-presets-soft-shadows-ma.md), [water1](docs/try_it/water1-water-that-is-never-flat-presets-sea-sta.md) |
| OkayModel (modeling), guided: fences, buildings, cars, characters | Modeling window > Guided | [7zg](docs/try_it/7zg-guided-modeling-a-fence-from-designs-the.md) |
| OkayAssets model import (our own readers, Assimp gone) | Drag a model file into the Project panel | [8](docs/try_it/8-own-model-readers.md) |
| OkayAudio (sound) | Any scene with sound; low frame rates no longer stutter | [audio-slow-frames](docs/try_it/audio-slow-frames-no-gaps.md) |
| OkayGuard (anti-cheat): bans, rule packs, cheat simulator | `Tools\OkaySpacePlayer.exe --server --cheat-sim` | [ac-cheat-sim](docs/try_it/ac-cheat-sim-anti-cheat-watch-the-server-catch-a-chea.md), [ac-bans](docs/try_it/ac-bans-anti-cheat-account-address-and-device-bans.md), [ac-detect](docs/try_it/ac-detect-okayac-rules-detectors-enforcement.md) |
| Device simulator (phones and tablets): rotate, Home, Lock, sensors, location, network, interruptions, recording | Editor: View > Simulator, or the Game view's Device menu (branch `claude2/device-simulator`, not merged; never run in a window yet) | [in_game_ui.md](docs/ui/in_game_ui.md) (Phones and tablets) |
| OkayHardware (hardware detection) | Editor: Help > System Information; player: F3 (Windows unverified) | [hw](docs/try_it/hw-hardware-detection.md) |
| Test builds of a branch; What's New lists only what changed since the release, under New, Improved and Fixed | Launcher: Settings > Behavior > Get test builds; What's New | [7v](docs/try_it/7v-test-builds-try-a-branch-before-it-is-re.md) |
| Verify files (launcher and editor): check every installed file, repair the bad ones | Launcher: Versions > Verify files (this install, or a row under Installed); editor: Help > Verify Files... Every file from the next release on; older versions and test builds: only the programs (then "Download the programs again", never "reinstall"). Since 2026-11-30: progress bar with file counts, missing / changed counted apart with what Repair does for each, one Repair that checks again after; the Versions page shows disk use and free space, last used, projects per version, Open folder, What's new, and warns before an install that will not fit (#1504; Windows unverified). Since OkayInstaller stage 6 the check and the repair are OkayInstaller's core: a repair cut off by a crash is put back, and editor versions installed from now on are checked against their own install record (Windows unverified) | [updater.md "Verify files"](docs/release/updater.md#verify-files) |

## Being worked on now

| What | How far | Next |
|---|---|---|
| OkayMS (`okay-ms`, our own Microsoft-style C++ compiler) | round 47 (branch `claude/compilers-1`): 533 of 536 engine files compile (the input code moved out of engine/); 54 engine unit tests linked and run with output equal to g++'s, test_project_version again after main's new long-path header; the whole okay-ms suite passes (96 programs, 7,954 checks); three silent or blocking bugs fixed | test_jobs still needs a bigger stack than 1 MB; ten more engine tests link but differ ([own_msvc_plan.md](docs/platform/own_msvc_plan.md)) |
| OkayCC (`okay-cc`, our own GCC-style C++ compiler) | round 43 (branch `claude/compilers-1`): 532 of 533 engine files compile (the input code moved out of engine/); of 277 pure-logic engine unit tests, 42 do not compile (was 44, measured the same day; the full run against g++ was only partly re-done: test_browser_game and test_vehicle_controls now match); correctly rounded `strtod`, string moves and three more silent wrong-code fixes; not in the build | replacing the global `operator new` (19 tests stop there), `<regex>`, `<pthread.h>`; the tests that run differently (most time out or crash) ([own_compiler_plan.md](docs/platform/own_compiler_plan.md)) |
| OkayLink (our own linker) | round 2: the player links and runs the same as with GNU ld; off, releases refuse it | link the launcher and editor; run the link.exe CI job ([okaylink.md](docs/platform/okaylink.md)) |
| OkayWinRun (`okay-winrun`, our own Wine replacement, a developer tool) | round 7 (branch `claude2/okay-winrun-7`, not merged): file sharing, locks, links and the Restart Manager; OkayInstaller's tests give Wine's output; the editor runs (round 6); 495 of 1,094 engine tests run (round 6; round 7 ran 40 more and stopped early) | the launcher, Direct3D 11, about 560 engine tests, sharing between processes ([okay_winrun.md](docs/platform/okay_winrun.md)) |
| OkayVM (the script VM: OkayScript saved as bytecode files) | rounds 1-2 of 5 in PR #1443 (not merged) | debugger, precompiled scripts in games ([infrastructure_plan.md](docs/engine/infrastructure_plan.md)) |
| OkayInput (input: keyboard, mouse, controllers) | stages 1, 2, 3 and 5's engine side merged (#1461, #1462, #1466, #1474): keys no longer read while the game is in the background; controllers recognised like Steam does (maker, model, USB / Bluetooth, battery, toasts, launcher Settings > Controllers and editor Project Settings > Input with a live test, menu navigation with a controller); capture and replay (`--pad-capture` / `--pad-replay`); remapping profiles and "Remap this controller", a pad pressing the game's own keys or moving its mouse. Stage 4 on branch `claude2/okayinput-5` (not merged): the input code is its own library (`okayinput/`, no engine link), nothing changes for players. Stage 6 on branch `claude2/okayinput-6` (not merged): keyboard and mouse output to other programs through `SendInput`, off by default, tried with `Tools\okay-input-cli.exe --map <profile> --virtual-output`, Ctrl+Alt+Pause turns it off; ran under Wine only. Tested on Linux with fake pads only, no real controller tried | stage 7, the OkayInput app ([input_plan.md](docs/engine/input_plan.md) sections 13.1 to 13.5) |
| OkayHardware (hardware detection) | rounds 1-2 of 4 merged (#1444) | round 3 being built: apply the recommended quality on a game's first run (you said yes, 2026-11-29), then other systems read it |
| OkayGuard (anti-cheat; was OkayAntiCheat) | detection rounds D1-D7 merged (#1446) | the Anti-cheat section in Build Settings, the C SDK, your key steps ([okay_anticheat.md](docs/online/okay_anticheat.md)) |
| OkayEditor redesign (simpler editor) | plan done (#1416), plain part names done (#1425) | the six build steps: menus, icons, layout, ... ([editor_redesign.md](docs/design/editor_redesign.md) section 8) |
| OkayEditor on OkayUI (our own UI) | the only UI; tested on Linux only | panels in their own windows; a Windows run (item 5) |
| OkayUI on phones (touch, safe area, on-screen keyboard, sharp text on 2x / 3x screens) | built and tested headless on Linux (branch `claude/okayui-touch`, not merged): a tap clicks, a drag scrolls a list with momentum and does not click, long press, pinch, touch targets, the notch and home bar kept clear, the keyboard callback and the field scrolled above it, text baked at 3x | run it in the mobile app on a real phone; tables and menus scrolled by finger ([feature map 40.13](docs/feature_map/40-okayui-library.md)) |
| OkayInstaller (our own installer; will replace the NSIS Setup) | stages 1 to 3 merged (#1475, #1477, #1478): the installation core, the Windows backend and `OkayInstaller.exe` (window, `--quiet` command line, offline and online installs); stage 4 (File > Game Installer... in the editor: branded Setups for exported games) merged (#1480). Stage 5 merged (#1482): a Development tools page and `--sdks` that show, for the platforms you pick, whether the Windows SDK, Visual Studio's C++ tools, MinGW-w64, Emscripten and (detected only) the GDK are there and new enough; "Get it" only opens the vendor's page; Android reads the mobile tools' `sdks.json` (format pending Agree). Stage 6 merged (#1485): the launcher's Verify files and its Versions page install through the core (one repair, journaled, crash recovery); fuzzing, a soak test with random crashes, everything under ASan and UBSan; four bugs fixed. Stage 7 merged (#1490): paths over 260 characters (the core's own `\\?\` form, `longPathAware`), "Set the damaged journal aside and check all files" for a journal that cannot be read, and cut-off version installs recovered at launcher start. Stage 8 merged (#1490): Apps & features, the installer program, Verify files, the Versions page and the self-updater also work past 260 characters without any Windows setting (no shortcut is made to a program that deep; the log says so), and a stage 7 bug is fixed (folder walks past 260 characters listed the wrong folder under Wine). Tested on Linux, `--sdks` run under Wine, never on Windows ([okayinstaller_app.md](docs/engine/okayinstaller_app.md)) | a Windows PC run of stages 2, 3, 5, 6, 7 and 8 (including a path over 260 characters); starting programs from such a folder; the owner's approval to replace NSIS and for anything GDK; `claude/mobile-1` agreeing the `sdks.json` format; the release publishing files for online installs |
| OkaySpace mobile app foundations (editor model library, autosave model, the player as a function) | built and tested on Linux on branch `claude/editor-core` (not merged): `okay_editor_core`, `editor/AutosaveModel.hpp`, `okay::player::Run` with headless runs of a project folder, F3 numbers, toggles without F keys and an on-screen error list | the C interface and the Rust app (other branches); an Android, iOS and web build of the library ([UNFINISHED.md](docs/status/UNFINISHED.md)) |
| Splitting `editor/main.cpp` into files | about 58.8k lines left | next move ([modularization_plan.md](docs/engine/modularization_plan.md)) |
| OkayUpdate Live Updates (games update their content while running) | rounds 1-2 done | the editor's Live Updates window ([live_updates.md](docs/design/live_updates.md)) |
| OkayLive (livestream overlay games; `okay::stream` in code) | planned; round 1 in progress in PR #1453 (not merged) | the plan `docs/engine/okaylive_plan.md` arrives with that PR |
| Project versions (no backup on every editor update) | step 1 done | next steps in [project_upgrade.md](docs/editor/project_upgrade.md) |
| OkayGateway (our own API gateway in front of Supabase) | built and tested on Linux against a local Postgres (branch `claude2/okay-gateway-1`): five route groups, API keys, signed service calls, rate limits with backoff, a security log with incidents, storage and admin lock-down SQL; the launcher's admin writes use it. Not deployed | your deploy steps (item 7); a launcher page for developer keys; the relay and dedicated server calling the internal routes ([okay_gateway.md](docs/online/okay_gateway.md)) |
| Mobile app server side: project cloud sync, private test sessions, server notifications, avatars, text filter | built and tested on Linux (fake server, local Postgres; #1511); no screen uses it yet; nothing deployed | your SQL step (item 8); the mobile app's screens; push needs APNs / FCM keys ([UNFINISHED.md](docs/status/UNFINISHED.md)) |
| OkayBackend (one layer over Supabase, plus a local backend) | round 6 of 17; no open branch seen | round 7 ([okay_backend.md](docs/platform/okay_backend.md)) |
| The move to AWS (OkayBackend: one switch per service, `supabase` / `both` / `aws`) | round 1 built and tested on Linux with fakes (branch `claude/backend-aws-1`, not merged): the switch file, files on S3 with CloudFront, the publishers' S3 copy, `okay backend status` and `okay backend migrate storage`, the AWS set-up template; no real AWS account used | your AWS steps (item 11); then the presign function, Functions, database, sign-in ([okay_backend.md section 20](docs/platform/okay_backend.md#20-the-move-to-aws)) |
| OkayBrowser (our own browser) | step 1: our pages open from chat links | [browser_plan.md](docs/platform/browser_plan.md) |
| Modular engine (OkayEngine modules, part of OkayPlugins) | stage 0 (module list, report-only check) | [modular_status.md](docs/design/modular_status.md) |
| Automation, MCP and the AI Agent (Claude works in the editor) | round 3 merged (#1506): View > Automation Link > AI Agent tab (type a task; runs on your Claude plan through your Claude Code, or with an API key; approve each step or Auto; Undo this run), `okay agent`, long commands with progress and cancel, MCP resources and prompts; run in the real editor on Linux against a fake API and a fake Claude Code only | a real Claude Code run, a real API call, a Windows run ([automation.md](docs/engine/automation.md)) |
| OkayConsole (TV / controller home) with the launcher | on main, with (#1505): one copy of each program and the hand-off both ways, an Exit button and "Exit OkayConsole", one download queue, one notifications list, a lock on the shared files, the launcher's news; tested on Linux only | a run on Windows: Console mode, Exit, Alt+F4, a Get in one program seen in the other |
| OkaySpace app (Rust on the engine: the Engine C interface, a Rust library, one app for phones, the browser and PCs) | round 1 merged (#1510); round 2 on branch `claude/rust-app-2` (not merged): five sections (Home, Games, Projects, Editor, Profile); signing in, the profile and editing it, friends with Accept and Decline, game invites, notifications and deleting the account, all through the launcher's own account code; the Editor section is a touch editor (round 1, branch `claude/app-editor`, not merged): New project from a template, the scene drawn in the app with finger camera controls, tap to select, move / rotate / size handles, Objects and Object Settings (every Part's values, Add Part), Add (shapes, lights, camera, sprites, Object Templates), Undo / Redo / Save, autosave with the unsaved work offered back, Play in the app with on-screen controls; every edit is the editor's own command and undo step; a browser test version (WebAssembly) builds; tested on Linux against a fake server, the window seen under Xvfb. New look on branch `claude/app-ui-1` (not merged): one design system (colours from your design, spacing, type sizes), icons everywhere (the editor's drawn icon set, extended), a large title under the notch, grouped rows, a games grid with search, sheets for sign-in, new scene, add object and deleting the account, toasts, page slides, swipe back, pull to refresh, loading placeholders, a light buzz on phones; navigation (#1523): each tab keeps its own pages, Back from a phone's back button or Escape, a count of new things on Profile, the app reopens where it was left; Messages, servers and forums (#1523): direct and group chats with unread counts (Home's speech bubble, Profile, a friend's row), the game server list in Games (Join on a PC), the forums from Home, report and block on every message, post and server, all through the launcher's own code; tested against a fake server, not yet against the live tables; the app icon and launch screen drawn from the OkaySpace planet at every iOS and Android size | publishing the browser version needs your choice: Supabase shows HTML as plain text on its own address (a custom domain fixes it); the touch editor round 2 (Visual Script on touch, pictures and models from Files / Photos, cloud sync of projects, Export Game); the native phone apps; not run on Windows, a phone or Safari ([feature map 17.1.15](docs/feature_map/17-launcher-platform.md)) |
| Phone services (Android and iOS: HTTPS, saved sign-in, notifications, links, a GET cache) | built (branch `claude/mobile-services`, not merged): Android HTTPS through the phone's own HttpURLConnection, the saved sign-in sealed with an AndroidKeyStore key, notifications now / cancel, links; iOS on NSURLSession, the Keychain and UNUserNotificationCenter (also scheduled); a GET cache with ETag / 304 and a size cap. Tested on Linux with fakes; Android compiled and linked with the NDK and packed into a debug APK; iOS not compiled here | a run on a real phone (no emulator here); Android scheduled notifications need Java code (the app has none); the iOS compile on `claude/ios-pipeline` ([android.md](docs/platform/android.md), [ios.md](docs/platform/ios.md)) |
| Rust on the engine (the Engine C interface, a Rust library, a Rust launcher app) | round 1 on branch `claude/rust-app-1` (not merged): a C interface over the engine, its Automation commands, OkayUI and the launcher's data; the Rust library `okay` (standard library only); the Rust launcher app (Home, Library with Play, Projects with Open, Versions with Verify files) on the C++ launcher's own code, not a second launcher; tested on Linux, the window seen under Xvfb | round 2: a Rust editor through the Automation commands; the phone apps (Android and iOS, native) build on it next; not run on Windows ([feature map 41.17](docs/feature_map/41-build-tools-infra.md)) |
| Phone services (Android and iOS: HTTPS, saved sign-in, notifications, links, a GET cache) | merged (#1512): Android HTTPS through the phone's own HttpURLConnection, the saved sign-in sealed with an AndroidKeyStore key, notifications now / cancel, links; iOS on NSURLSession, the Keychain and UNUserNotificationCenter (also scheduled); a GET cache with ETag / 304 and a size cap. Tested on Linux with fakes; Android compiled and linked with the NDK and packed into a debug APK; iOS not compiled here | a run on a real phone (no emulator here); Android scheduled notifications need Java code (the app has none); the iOS compile on `claude/ios-pipeline` ([android.md](docs/platform/android.md), [ios.md](docs/platform/ios.md)) |
| iOS app (a real installable iPhone app, your 2026-12-01 decision) | merged (#1516): the player builds as an iOS app on GitHub's macOS runners (workflow `ios-build`, by hand or on `claude/ios-*` pushes, not a required check), `okay-ipa` packs the test game into an unsigned .ipa, the Simulator runs it (green). Branch `claude/ios-rust-app`: the OkaySpace app (the Rust app: Home, Games, Projects, Editor, Profile) as a second iPhone app, `OkaySpace.ipa` (bundle id `com.okayspace.app`), built, packed and run in the Simulator by the same workflow; its Rust part builds for the iPhone here, the iOS compile and link are unverified until that workflow is green | a green `ios-build` run of the app; then you install `OkaySpace.ipa` (artifact `OkaySpace-app-ipa`) with Sideloadly; sharp text (drawn at the screen's pixels) is on branch `claude/app-sharp`, unverified on an iPhone; never run on a real iPhone ([ios.md](docs/platform/ios.md)) |
| OkayCode (script editor IDE), JavaScript, Lua, web export, Xbox (experimental) | first rounds built, tested on Linux | see [UNFINISHED.md](docs/status/UNFINISHED.md) |

Everything else that is partly built (141 feature-map areas) is listed in [UNFINISHED.md](docs/status/UNFINISHED.md).

## Not started yet

- Infrastructure: OkayJIT and OkayAOT (scripts to machine code), OkaySandbox (process sandbox), OkayBridge (IPC between
  our programs), distributed builds, OkaySim (engine-wide deterministic replay), hot reload of models and sounds ([infrastructure_plan.md](docs/engine/infrastructure_plan.md)).
- Direct3D 12 post-processing (plan written).
- OkayInput Driver (virtual controllers): designed and its plug-in point tested; the driver itself is not built and
  waits on your signing steps ([okayinput_driver.md](docs/engine/okayinput_driver.md)). Everything else in OkayInput works without it.
- Replay files and killcam, mod support, photo mode and video, cloth and soft bodies, large worlds, C++ plugins,
  visual shader graphs, performance budgets in CI (feature map areas 24 to 58, rows marked Planned in
  [UNFINISHED.md](docs/status/UNFINISHED.md)).
- OkayLive: stream overlay games played through Twitch and YouTube chat. Round 1 of 7 built (events, simulator,
  chat commands, cooldowns, viewer table; tested, no network, nothing to try yet)
  ([okaylive_plan.md](docs/engine/okaylive_plan.md)).
- Linux and macOS releases (parked by you).

## Third-party code still in the engine

| What | Replaced by | How close |
|---|---|---|
| libsodium (encryption) | OkayCrypto (`okay::crypto`) | Written and tested, but **stays off**: your decision (no outside review, rule 18) |
| MinGW GCC, its runtime and GNU ld (build the Windows programs) | OkayMS, OkayCC, OkayLink | Far: compilers compile most engine files; the linker links the player only |
| CMake and Ninja (build tools) | OkayBuild (`okay-build`) | Built, kept out of the build and CI for now |
| Wine (CI test runner) | OkayWinRun (`okay-winrun`) | okay-ms's tests pass on it; 495 of the engine's 1,094 Windows tests run on it |
| Emscripten (web player only) | none planned yet | - |

SDL2, Dear ImGui, Assimp, ufbx, stb and curl are gone. Details: [own_code_roadmap.md](docs/status/own_code_roadmap.md).

## Known problems

- **Main CI red since #1503:** the account server check (a key-shaped test value), and two optional Windows jobs (OkayLink vs link.exe, the Visual Studio build). Fixed in the "main's full run" PR; green again once it merges.
- No release since 2.904.0: 2.904.1 is on main but waits for a green main.
- The editor and launcher have not been run on a Windows PC since the UI change (item 5).
- The OkaySpace app showed no on-screen keyboard for a text field on the iPhone or in the browser test version ("Keyboard still doesn't work"). Fixed (#1523): the frame loop opens the phone keyboard for a focused field (email keyboard, secure entry for a password), its height scrolls the field into view, and the browser version focuses a hidden text field inside the tap. Not yet tried on a real iPhone or in Safari.
- Open bugs and checklists: the "Verify:" issues #892 to #904 on GitHub.
- The editor's Connect to Claude said "okay program: (not found)" on installs the launcher made or updated (v2.904.0.588): okay.exe was never published or installed by the updater. Fixed in the "ship okay.exe" PR; it shows up from the first test build after it merges, after an update or a Repair. Not yet tried on Windows.

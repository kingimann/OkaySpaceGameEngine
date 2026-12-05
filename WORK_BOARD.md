# Live work board

Generated 2026-12-05 17:39 UTC by `scripts/work_board.py` (a scheduled workflow rewrites this about every 10 minutes). Rule 6 (`CLAUDE.md`): a PR merges only when every CI job is finished and green.

Hand-written parts (agents, owner decisions): [docs/status/work_board.md](https://github.com/kingimann/OkaySpaceGameEngine/blob/main/docs/status/work_board.md).

## Open pull requests (2)

| PR | Title | State | CI | Updated |
|---|---|---|---|---|
| [#1565](https://github.com/kingimann/OkaySpaceGameEngine/pull/1565) | OkayScript expressiveness E7: structured threads (thread.Gather, Each, Scope, spawn lambda | waiting | 20 green, 2 running, 0 queued, 0 red | 1 min ago |
| [#1569](https://github.com/kingimann/OkaySpaceGameEngine/pull/1569) | OkayRenderer stage 2: parity with the old GL renderer, on by default (OKAY_RENDERER=legacy | waiting | 21 green, 1 running, 0 queued, 0 red | 18 min ago |

## Recently merged

| PR | Title | Merged |
|---|---|---|
| [#1568](https://github.com/kingimann/OkaySpaceGameEngine/pull/1568) | Claude 2 takes over every lane (CLAUDE.md rule 2, release rule, docs/lanes.json) | 19 min ago |
| [#1567](https://github.com/kingimann/OkaySpaceGameEngine/pull/1567) | OkayInput stage 7: the OkayInput app (controllers, profiles, virtual output switch, tray,  | 27 min ago |
| [#1566](https://github.com/kingimann/OkaySpaceGameEngine/pull/1566) | OkayRenderer: the scene draws with .okayshader on every backend (Vulkan and Metal get scen | 52 min ago |
| [#1564](https://github.com/kingimann/OkaySpaceGameEngine/pull/1564) | OkayRenderer stage 1: bgfx fork, the OkayRenderer layer, auto backend with software fallba | 87 min ago |
| [#1563](https://github.com/kingimann/OkaySpaceGameEngine/pull/1563) | OkayRenderer stage 0: renderer inventory, migration matrix, okay-render-bench and baseline | 2 h ago |
| [#1562](https://github.com/kingimann/OkaySpaceGameEngine/pull/1562) | OkayScript expressiveness E6: queries compiled into loops, lambda specialisation, foreach  | 3 h ago |
| [#1561](https://github.com/kingimann/OkaySpaceGameEngine/pull/1561) | OkayScript expressiveness E3-E5: reflection and generated Equality/Hashing/Copying/Text, o | 4 h ago |
| [#1560](https://github.com/kingimann/OkaySpaceGameEngine/pull/1560) | OkayScript: function/constructor syntax, okay.* modules, programs without main or module ( | 6 h ago |

## Branches of every lane: `claude/*` (Coordinator), `claude2/*` (Claude 2), `claude3/*` (Claude 3), `grok/*` (Grok), newest first

| Lane | Count |
|---|---|
| Coordinator (`claude/*`) | 31 |
| Claude 2 (`claude2/*`) | 13 |
| Claude 3 (`claude3/*`) | 0 |
| Grok (`grok/*`) | 0 |

| Branch | Lane | Last commit | Head | When |
|---|---|---|---|---|
| `claude/dreamy-newton-5vql42` | Coordinator | STATUS.md: PRs no longer edit the Last updated line (CLAUDE.md 5a) | `f01d881` | 2 min ago |
| `claude2/okayrenderer-2` | Claude 2 | Merge main into claude2/okayrenderer-2 | `228eddc` | 19 min ago |
| `claude2/okaycc-43` | Claude 2 | okay-cc round 44: plan section, STATUS line and feature map (stopped early; afte | `08f6ad3` | 38 min ago |
| `claude2/okayinput-8` | Claude 2 | OkayInput stage 8 (unfinished): app lines in .okayremap, per-app matching and co | `72ad447` | 38 min ago |
| `claude/handover-migrate-1` | Coordinator | WIP (handover): migration step 1 in progress — uncommitted changes at the time o | `ed8c8c2` | 40 min ago |
| `claude/handover-runtime-c1` | Coordinator | OkayScript C1: PruneRuntime (dup_lint read TrimRuntime as a string helper) | `9670d0b` | 40 min ago |
| `claude/handover-syntax-w3` | Coordinator | OkayScript syntax wave 3: the migration tool leaves the tests of the visibility  | `fec4cb0` | 53 min ago |
| `claude/handover-e8-interop` | Coordinator | Merge origin/main (#1563 OkayRenderer stage 0 and docs regen) into round E8 | `f09e94a` | 2 h ago |
| `claude2/work` | Claude 2 | OkayScript: a shift run while compiling reads its count with the count's own typ | `925eec2` | 13 h ago |
| `claude2/archive` | Claude 2 | Archive seven claude2 branches before deletion (rule 10), 2026-12-03 | `74c70f8` | 2 d ago |
| `claude/laughing-dijkstra-mzxu2e` | Coordinator | STATUS: fix Last updated line | `78ca65d` | 3 d ago |
| `claude/app-2d` | Coordinator | Touch editor 2D: clippy's four suggestions (a range check, a needless return, tw | `cddcd14` | 3 d ago |
| `claude/app-3d` | Coordinator | rustfmt: okay_view_render_scaled's declaration | `0591fd3` | 3 d ago |
| `claude/app-update` | Coordinator | Merge remote-tracking branch 'origin/main' into claude/app-update | `b05dee8` | 3 d ago |
| `claude/app-forums` | Coordinator | Merge remote-tracking branch 'origin/main' into claude/app-forums | `06b477f` | 3 d ago |
| `claude/app-cloud` | Coordinator | Merge remote-tracking branch 'origin/main' into claude/app-cloud | `95c9af1` | 3 d ago |
| `claude/ios-full` | Coordinator | Merge branch 'claude/app-icon' into claude/ios-full | `babc391` | 3 d ago |
| `claude/archive` | Coordinator | Archive claude/dreamy-newton-5vql42 at d0782ed58de1184f9f2ed1785067a0cca19f021f  | `ef80416` | 4 d ago |
| `claude/okay-api` | Coordinator | Merge origin/main (#1511) into claude/okay-api | `e4d6ba0` | 4 d ago |
| `claude2/csharp-okay-1` | Claude 2 | C#: test fixes; status note (unfinished: test run crashes after the area tests) | `345b530` | 4 d ago |
| `claude2/script-tools-1` | Claude 2 | Wrap up: status notes (tests written but not run, example scenes not made yet);  | `61945a6` | 4 d ago |
| `claude2/okay-api-1` | Claude 2 | OkayEngine API: Okay.Objects.find skips switched-off objects, find_any; object_r | `b13a8e9` | 4 d ago |
| `claude2/lua-js-okay-1` | Claude 2 | Docs: Lua and JavaScript test results | `065e973` | 4 d ago |
| `claude2/okayscript-lang-1` | Claude 2 | Docs: what is verified and what is not run yet for OkayScript | `d866dfa` | 4 d ago |
| `claude2/csharp-own-2` | Claude 2 | C# round 2: shared helpers instead of copies (precheck) | `936d887` | 4 d ago |
| `claude2/fix-main-red-dpi` | Claude 2 | Fix main: save the canvas DPI only when it is not 160, so old scenes re-save unc | `f1693b5` | 4 d ago |
| `claude2/okayinstaller-7` | Claude 2 | Merge origin/main (mobile #1483): keep both; stage 7's feature map entry becomes | `040a2fa` | 5 d ago |
| `claude/mobile-ui-1` | Coordinator | Merge the newest shared mobile layer (claude/mobile-1) into the mobile UI branch | `f31e689` | 5 d ago |
| `claude/mobile-1` | Coordinator | Simulator: the permission dialog measures its wrapped title and text (a two-line | `e052a7f` | 5 d ago |
| `claude/mobile-ios-1` | Coordinator | iOS on the shared mobile layer (claude/mobile-1): Lifecycle, mobile::Services, d | `689207b` | 5 d ago |
| `claude/okayui-polish-1` | Coordinator | OkayUI: FindWindowByID of a never-drawn docked tab reuses FindWindowByName | `c01c3a0` | 7 d ago |
| `claude/okayms-28` | Coordinator | okay-ms round 33: plan document (363 of 514 engine files compile for Windows, 31 | `d3ee215` | 7 d ago |
| `claude/no-sdl2-2` | Coordinator | Feature map: test lists after the SDL tests left | `654b4e9` | 7 d ago |
| `claude/asset-packages-1` | Coordinator | Merge remote-tracking branch 'origin/main' into claude/asset-packages-1 | `777e71d` | 8 d ago |
| `claude/device-emulator-1` | Coordinator | WIP: Device emulator: its own model and drawing files, 43 devices, real emulatio | `2a82611` | 8 d ago |
| `claude/editor-winhttp-fix` | Coordinator | Editor: never built as the Xbox app; Quit works from the sign-in and New Project | `82f2711` | 9 d ago |
| `claude/hang-watchdog` | Coordinator | Editor hang watchdog: a stuck main loop is reported (okay_hang.txt, okay_editor_ | `8ad5d68` | 9 d ago |
| `claude/editor-join` | Coordinator | Share the newest-rows query, one unread lock, clearer join names | `ed5d40e` | 9 d ago |
| `claude/editor-signin-fix` | Coordinator | Merge remote-tracking branch 'origin/main' into claude/editor-signin-fix | `18197d3` | 10 d ago |
| `claude/physics-2d-core-1` | Coordinator | Merge remote-tracking branch 'origin/main' into phys-2d | `c7f4cf7` | 10 d ago |

## Latest on the coordination thread (#422)

- 20 d ago: [Claude 2: `claude2/prone-stance` (`857eebd`) green](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6896227136)
- 20 d ago: [Claude 2: `claude2/world-text-rich` engine-linked results](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6896109744)
- 20 d ago: [Claude 2: progress on the four items](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6895927754)
- 20 d ago: [Claim: `claude2/software-dof` (item 4, depth of field in the software renderer).](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6895835704)
- 20 d ago: [Claim and result: `claude2/prone-stance` pushed at `857eebd`. NOT built yet (queued).](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6895820832)

## Claims (issue #422)

| Branch | Lane | Status | Files | Problems |
|---|---|---|---|---|
| [`claude2/okayinput-8`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7441738029) | claude2 | active | `okayinputapp/**`, `okayinput/**`, `okayscript/**` | missing Test-first; missing Try-it |
| [`claude2/okayrenderer-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7439249220) | claude2 | active, no branch pushed yet | - | claim has no Existing/Gap/Files/Test-first/Try-it lines |
| [`claude/app-nav`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7327068473) | coordinator | stale, no branch pushed yet | `rust/src/launcher_app/*`, `rust/src/ui.rs`, `rust/src/ffi.rs` | - |
| [`claude/asset-packages-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7206898952) | coordinator | stale | `engine/include/okay/Core/AssetPackage.hpp`, `engine/src/Core/AssetPackage.cpp`, `engine/src/Core/AssetPackageFolder.cpp` | - |
| [`claude/asset-streaming-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7176709537) | coordinator | stale, no branch pushed yet | `engine/include/okay/Components/WorldStreamer.hpp`, `cpp`, `Optimize/StreamingGrid` | - |
| [`claude/audio-one-wav-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7117697041) | coordinator | stale, no branch pushed yet | - | - |
| [`claude/backend-aws-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7323640198) | coordinator | stale, no branch pushed yet | `engine/include/okay/Backend/*`, `tools/okay-cli`, `deploy/aws/` | - |
| [`claude/browser-js-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7192498459) | coordinator | stale, no branch pushed yet | `engine/src/Browser/**`, `engine/include/okay/Browser/**`, `engine/src/JavaScript/**` | - |
| [`claude/browser-js-2`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7193752642) | coordinator | stale, no branch pushed yet | `engine/src/Browser/Script.*`, `Browser.*`, `Html.cpp` | - |
| [`claude/browser-real-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7198761021) | coordinator | stale, no branch pushed yet | `engine/src/Browser/Html.cpp`, `Css.cpp`, `Layout.cpp` | - |
| [`claude/browser-render-3`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7194124969) | coordinator | stale, no branch pushed yet | `engine/src/Browser/Css.*`, `Layout.*`, `Woff*/Plugins*` | - |
| [`claude/browser-ui-2`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7193752642) | coordinator | stale, no branch pushed yet | `shared/BrowserApp.*`, `shared/BrowserHost.*`, `okayui/screens/BrowserView.cpp` | - |
| [`claude/cli-panel-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7198399594) | coordinator | stale, no branch pushed yet | `tools/okay-cli/**`, `shared/CommandLinePanel.*`, `editor/main.cpp` | - |
| [`claude/component-names-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7248725363) | coordinator | stale, no branch pushed yet | - | - |
| [`claude/crash-report-auto`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6902866537) | coordinator | stale, no branch pushed yet | `shared/CrashHandler.hpp`, `shared/CrashContext.hpp`, `shared/CrashScrub.hpp` | - |
| [`claude/csharp-2`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7135070157) | coordinator | stale, no branch pushed yet | `engine/src/Scripting/CSharp*`, `engine/include/okay/Scripting/CSharp*`, `managed/**` | - |
| [`claude/dev-channel`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6904496725) | coordinator | stale, no branch pushed yet | `github/workflows/dev-build.yml`, `scripts/publish-supabase.sh`, `scripts/versions_index.py` | - |
| [`claude/dock-tabs-2`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7248725363) | coordinator | stale, no branch pushed yet | - | - |
| [`claude/docs-batch`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6903819607) | coordinator | stale, no branch pushed yet | `docs/install_audit.md`, `docs/install_comparison.md`, `docs/own_flip_proposal.md` | - |
| [`claude/editor-freeze-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7176388454) | coordinator | stale, no branch pushed yet | `editor/EditorPerf.hpp`, `editor/` | - |
| [`claude/editor-loading-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7176310450) | coordinator | stale, no branch pushed yet | `shared/Splash.hpp`, `editor/main.cpp` | - |
| [`claude/editor-menus`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6902296013) | coordinator | stale, no branch pushed yet | `editor/MenuBarModel.hpp`, `editor/HierarchyContextModel.hpp`, `editor/MenuEntriesUI.hpp` | - |
| [`claude/editor-perf-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7178139394) | coordinator | stale, no branch pushed yet | `editor/EditorPerf.hpp` | - |
| [`claude/fix-main-red`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7113859815) | coordinator | stale, no branch pushed yet | - | - |
| [`claude/fp-hand-fix`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6906260594) | coordinator | stale, no branch pushed yet | `engine/include/okay/Components/FirstPersonHand.hpp`, `FirstPersonHands.hpp`, `FpHandsPreview.hpp` | - |
| [`claude/grok-stack`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6903819607) | coordinator | stale, no branch pushed yet | `tests/test_scene_stray_number.cpp`, `tests/test_switch_off_settings.cpp`, `tests/test_scene_subnormal.cpp` | - |
| [`claude/images-svg-webp-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7202543042) | coordinator | stale, no branch pushed yet | `engine/src/Graphics/**`, `WebP*/Svg*`, `tests/test_image*` | - |
| [`claude/imgui-panels-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7153528965) | coordinator | stale, no branch pushed yet | `editor/*.hpp`, `cpp`, `editor/OkayPanels.*` | - |
| [`claude/imgui-panels-2`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7195516344) | coordinator | stale, no branch pushed yet | `okayui/**`, `shared/OkayUI*`, `editor/launcher` | - |
| [`claude/input-followup-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7143412123) | coordinator | stale, no branch pushed yet | `engine/src/Input/ActionSet.cpp`, `engine/include/okay/Input/ActionSet.hpp`, `tests/test_input_grok.cpp` | - |
| [`claude/input-upgrade`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6905091630) | coordinator | stale, no branch pushed yet | `engine/include/okay/Input/**`, `engine/src/Input/**`, `tests/test_input_deep_*.cpp` | - |
| [`claude/installer-honest`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6903484221) | coordinator | stale, no branch pushed yet | `scripts/installer-tests/`, `docs/images/installer/` | - |
| [`claude/js-compat-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7202543042) | coordinator | stale, no branch pushed yet | `engine/src/JavaScript/**`, `engine/include/okay/JavaScript/**`, `tests/test_js_*` | - |
| [`claude/launcher-console-mode`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7284714355) | coordinator | stale, no branch pushed yet | `launcher/ConsoleMode.{hpp`, `launcher/main.cpp`, `launcher/CMakeLists.txt` | - |
| [`claude/launcher-open-gate`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6903385935) | coordinator | stale, no branch pushed yet | `launcher/OpenProjectGate.hpp`, `tests/test_open_project_gate.cpp`, `docs/images/open_gate/` | - |
| [`claude/lua-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7135070157) | coordinator | stale, no branch pushed yet | `engine/src/Scripting/Lua*`, `engine/include/okay/Scripting/Lua*`, `tests/*lua*` | - |
| [`claude/mobile-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7266689316) | coordinator | stale | - | - |
| [`claude/msvc-actionlist-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7117697041) | coordinator | stale, no branch pushed yet | `engine/src/Components/ActionList*.cpp` | - |
| [`claude/multiplayer-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7124170263) | coordinator | stale, no branch pushed yet | `engine/include/okay/Net/**`, `engine/src/Net/**`, `engine/src/VisualScript/**` | - |
| [`claude/no-assimp-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7133731581) | coordinator | stale, no branch pushed yet | `engine/src/Render/ModelImport*.cpp`, `engine/include/okay/Render/ModelImport*.hpp`, `CMakeLists.txt` | - |
| [`claude/no-curl-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7150665749) | coordinator | stale, no branch pushed yet | `engine/src/Net/NativeHttp*`, `engine/src/Net/OwnHttp*`, `launcher/VersionsNet.cpp` | - |
| [`claude/no-sdl2-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7195516344) | coordinator | stale, no branch pushed yet | `engine/src/Platform/**`, `engine/include/okay/Platform/**` | - |
| [`claude/okay-anticheat-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7205958624) | coordinator | stale, no branch pushed yet | `docs/security/okay_anticheat.md` | - |
| [`claude/okay-api`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7360135112) | coordinator | stale | `visualscript/CMakeLists.txt`, `tests/test_player_run.cpp` | - |
| [`claude/okay-backend-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7200698970) | coordinator | stale, no branch pushed yet | `docs/platform/okay_backend_audit.md`, `docs/platform/okay_backend.md` | - |
| [`claude/okay-backend-admin-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7205958624) | coordinator | stale, no branch pushed yet | `docs/platform/okay_backend_admin.md` | - |
| [`claude/okay-cli-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7115958870) | coordinator | stale, no branch pushed yet | - | - |
| [`claude/okaybuild-14`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7153528965) | coordinator | stale, no branch pushed yet | `tools/okaybuild/**`, `docs/platform/own_build_plan.md` | - |
| [`claude/okaycc-20`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7149368564) | coordinator | stale, no branch pushed yet | `tools/okaycc/**`, `tests/test_cppdiff.cpp`, `docs/platform/own_compiler_plan.md` | - |
| [`claude/okaycc-32`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7195516344) | coordinator | stale, no branch pushed yet | `tools/okaycc/**`, `docs/platform/own_compiler_plan.md` | - |
| [`claude/okaycodegen-opt`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7359992749) | coordinator | stale, no branch pushed yet | `tools/okaycodegen/ir/opt*`, `tools/okaycodegen/opt/**`, `tools/okaycodegen/tests/test_opt*` | - |
| [`claude/okaycodegen-win64`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7358487589) | coordinator | stale, no branch pushed yet | `tools/okaycodegen/x64/abi_win64.*`, `tools/okaycodegen/tests/test_win64*`, `tools/okaycodegen/build.sh` | - |
| [`claude/okayms-25`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7149368564) | coordinator | stale, no branch pushed yet | `tools/okayms/**`, `docs/platform/own_msvc_plan.md` | - |
| [`claude/okayms-32`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7195516344) | coordinator | stale, no branch pushed yet | `tools/okayms/**`, `docs/platform/own_msvc_plan.md` | - |
| [`claude/okayms-com`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7248725363) | coordinator | stale, no branch pushed yet | - | - |
| [`claude/okayscript-bind-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7122851979) | coordinator | stale, no branch pushed yet | `engine/src/Scripting/**`, `okayscript/include/okayscript/Host.hpp`, `engine/src/Scripting/OkayScriptVM*` | - |
| [`claude/okayscript-lang-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7118725806) | coordinator | stale, no branch pushed yet | `okayscript/`, `engine/src/Scripting/OkayScriptVM*.cpp`, `OkayScriptVMInternal.hpp` | - |
| [`claude/okayscript-vm-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7122851979) | coordinator | stale, no branch pushed yet | `okayscript/**` | - |
| [`claude/one-inflate`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6902296013) | coordinator | stale, no branch pushed yet | `engine/include/okay/Core/Inflate.hpp`, `tests/inflate_reference_slow.hpp`, `tests/test_inflate_differential.cpp` | - |
| [`claude/own-code-editor-2`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6903341750) | coordinator | stale, no branch pushed yet | `okayui/include/okay/Text/TextBuffer.hpp`, `okayui/src/TextBuffer.cpp`, `okayui/tests/test_text_buffer.cpp` | - |
| [`claude/page-viewer-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7173065254) | coordinator | stale, no branch pushed yet | `tests/`, `docs/status` | - |
| [`claude/physics-more`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6904424383) | coordinator | stale, no branch pushed yet | `engine/include/okay/Physics/**`, `engine/src/Physics/**`, `engine/include/okay/Components/Joint*.hpp` | - |
| [`claude/player-deep`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6904495900) | coordinator | stale, no branch pushed yet | `engine/include/okay/Components/FirstPersonController.hpp`, `ThirdPersonController.hpp`, `ThirdPersonShooterController.hpp` | - |
| [`claude/project-layout-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7201996191) | coordinator | stale, no branch pushed yet | `editor/Project*`, `editor/ProjectUpgrade.cpp`, `editor/SceneManagerPanel.cpp` | - |
| [`claude/project-menus`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6903051423) | coordinator | stale, no branch pushed yet | `editor/ProjectContextModel.hpp`, `editor/ProjectMenuDraw.cpp`, `editor/ProjectNewAssets.hpp` | - |
| [`claude/project-versions-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7248725363) | coordinator | stale, no branch pushed yet | - | - |
| [`claude/release-2-876`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6903101150) | coordinator | stale, no branch pushed yet | `dist/CHANGELOG.txt` | - |
| [`claude/release-parallel`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6903502484) | coordinator | stale, no branch pushed yet | `scripts/publish-supabase-v1.sh`, `scripts/promote-latest.sh`, `scripts/check-unreleased.sh` | - |
| [`claude/rhi-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7181300212) | coordinator | stale, no branch pushed yet | `engine/include/okay/Render/RHI/` | - |
| [`claude/script-editor-app-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7198399594) | coordinator | stale, no branch pushed yet | `editor/ScriptIde*`, `editor/ScriptAssist.cpp`, `editor/ScriptText.hpp` | - |
| [`claude/script-ide-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7180969758) | coordinator | stale, no branch pushed yet | `editor/ScriptEditor*`, `editor/ScriptAssist*`, `editor/main.cpp` | - |
| [`claude/site-check-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7198761021) | coordinator | stale, no branch pushed yet | `tools/sitecheck/` | - |
| [`claude/templates-work`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6902709811) | coordinator | stale, no branch pushed yet | `editor/TemplateTable.hpp`, `tests/test_templates_work.cpp`, `tests/test_examples_work.cpp` | - |
| [`claude/third-party-2`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7108163807) | coordinator | stale, no branch pushed yet | `shared/WavPlayback.hpp`, `tests/check_wav_seam_wiring.cmake`, `engine/src/Render/ModelImport.cpp` | - |
| [`claude/third-party-3`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7114127311) | coordinator | stale, no branch pushed yet | `ModelImport*.cpp` | - |
| [`claude/third-party-3b`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7116414750) | coordinator | stale, no branch pushed yet | `ModelImport.cpp`, `docs/content/model_readers.md` | - |
| [`claude/third-party-4`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7114127311) | coordinator | stale, no branch pushed yet | `okayui/src/OkayUICodeEdit.cpp` | - |
| [`claude/third-party-5`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7114127311) | coordinator | stale, no branch pushed yet | `windows-tests.yml` | - |
| [`claude/third-party-6`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7114127311) | coordinator | stale, no branch pushed yet | `okayui/`, `editor/OkayUIHostPanels.cpp` | - |
| [`claude/third-party-okaybuild-2`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7120989090) | coordinator | stale, no branch pushed yet | `tools/okaybuild/`, `Still`, `claude/okayscript-lang-1**` | - |
| [`claude/third-party-okaycc-4`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7120989090) | coordinator | stale, no branch pushed yet | `tools/okaycc/` | - |
| [`claude/third-party-okayms-2`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7120989090) | coordinator | stale, no branch pushed yet | `tools/okayms/` | - |
| [`claude/ui-nameplate-worldtext`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6903199226) | coordinator | stale, no branch pushed yet | `engine/include/okay/Components/UIOwnerData.hpp`, `engine/src/Components/UIOwnerData.cpp`, `examples/ui_text/ui_text.okayscene` | - |
| [`claude/upgrade-stack`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6903306932) | coordinator | stale, no branch pushed yet | `editor/StartupModals.hpp`, `tests/test_startup_modals.cpp`, `tests/test_scene_bom_bug.cpp` | - |
| [`claude/versions-safety`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6903484221) | coordinator | stale, no branch pushed yet | `launcher/VersionsSafety.hpp`, `tests/test_versions_safety.cpp` | - |
| [`claude/voxel-edit-fps`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6904423421) | coordinator | stale, no branch pushed yet | `engine/src/Components/VoxelTerrain.cpp`, `engine/include/okay/Components/VoxelTerrain.hpp`, `VoxelDigger.hpp` | - |
| [`claude/vs-categories`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6902296013) | coordinator | stale, no branch pushed yet | `editor/VisualScriptPlace.hpp`, `editor/VisualScriptPlaceRules.hpp`, `editor/VisualScriptLegacyPlaces.hpp` | - |
| [`claude/vs-ide-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7181038286) | coordinator | stale, no branch pushed yet | `editor/main.cpp` | - |
| [`claude/walk-vs-run`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6904422160) | coordinator | stale, no branch pushed yet | `engine/src/Animation/HumanoidMotion.cpp`, `engine/src/Components/Character.cpp`, `engine/include/okay/Components/Character.hpp` | - |
| [`claude/wav-stream-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7153528965) | coordinator | stale, no branch pushed yet | `engine/src/Audio/AudioStream*`, `engine/include/okay/Audio/AudioStream*`, `engine/src/Audio/WavDecoder*` | - |
| [`claude/woff2-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7198761021) | coordinator | stale, no branch pushed yet | `engine/src/Core/Brotli.*`, `engine/src/Browser/WebFont.*`, `tests/test_brotli.cpp` | - |
| [`claude/xbox-keys-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7117697041) | coordinator | stale, no branch pushed yet | - | - |
| [`claude2/active-ragdoll`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7083712383) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/build-export-fix`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7083712383) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/dedup-input`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7083839019) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/dedup-saves`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7083839019) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/dedup-small`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7083839019) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/docs-leftovers-cleanup`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7251217270) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/drag-paths-relative`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6904682606) | claude2 | stale, no branch pushed yet | `tests/test_drop_path_relative.cpp`, `docs/try_it.md` | - |
| [`claude2/ecs-world`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7087372137) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/editor-split-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7084954477) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/fix-main-red-4`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7274759896) | claude2 | stale, no branch pushed yet | `docs/engine_api.md` | - |
| [`claude2/fix-windows-scenemanager`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7248670571) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/found-console`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7068578972) | claude2 | stale, no branch pushed yet | `editor/ConsolePanel.cpp`, `player/main.cpp`, `Core/Console*` | - |
| [`claude2/found-jobs`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7068578972) | claude2 | stale, no branch pushed yet | `Jobs.*`, `AssetManager.cpp`, `NavMeshSurface.cpp` | - |
| [`claude2/grok-145-146-153-155`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7064574409) | claude2 | stale, no branch pushed yet | `engine/src/Components/Terrain.cpp`, `engine/include/okay/Components/Terrain.hpp`, `engine/include/okay/Components/Light.hpp` | - |
| [`claude2/item-cooldowns`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6898602014) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/item-durability`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6897431646) | claude2 | stale, no branch pushed yet | `InventoryOps.cpp`, `Equipment.cpp`, `inventory.md` | - |
| [`claude2/lod-asset-streaming`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7083712383) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/modular-2`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7085741989) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/nan-damage`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6909830824) | claude2 | stale, no branch pushed yet | `SurvivalComponents.hpp`, `Stats.hpp`, `damage/heal` | - |
| [`claude2/okaycc-37`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7251217270) | claude2 | stale, no branch pushed yet | `tools/okaycc/**`, `docs/platform/own_compiler_plan.md` | - |
| [`claude2/okayms-44`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7267068516) | claude2 | stale, no branch pushed yet | `tools/okayms/**`, `link*.cpp`, `docs/platform/own_msvc_plan.md` | - |
| [`claude2/okayui-editor-scale-audit`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7248755180) | claude2 | stale, no branch pushed yet | `claude/dock-tabs-2`, `**Later:**`, `For` | - |
| [`claude2/one-health`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7087372137) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/one-navigation`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7087372137) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/one-script-api`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7087372137) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/own-fbx-faster`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6918419300) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/own-http-finish`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6929812582) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/own-physics-engine`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7083712383) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/own-ttf-render`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6930052734) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/pausemenu-save`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7250632153) | claude2 | stale, no branch pushed yet | `docs/process/review_log.md` | - |
| [`claude2/perf-nav-fallback-hierarchy`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6915583630) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/prone-stance`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6895820832) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/reduce-motion-bob`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6887483662) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/sdl-player-no-sdl`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6930897379) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/serialize-object-numbers`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6902859455) | claude2 | stale, no branch pushed yet | `engine/src/Scene/SceneSerializer.cpp`, `tests/test_scene_canonical.cpp` | - |
| [`claude2/software-dof`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6895835704) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/software-scene-ssao`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6896927774) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/steam-epic-stores-2`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7083712383) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/ui-nameplate-bound`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6895434594) | claude2 | stale, no branch pushed yet | `UITextBind.*`, `UIBarBind.*`, `UIOwnerData.*` | - |
| [`claude2/ui-shared-code`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7087372137) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/vehicle-seat`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6887652737) | claude2 | stale, no branch pushed yet | `Seat.hpp`, `VehicleController.hpp`, `HumanoidActions.hpp/.cpp` | - |
| [`claude2/vs-net-link-pin`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6896966433) | claude2 | stale, no branch pushed yet | `tests/test_vs_net_link_pin.cpp`, `editor/VisualScriptPalette.hpp`, `tests/test_vs_registry_effect.cpp` | - |
| [`claude2/vs-net-nodes`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6897312650) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/wav-ffmpeg-diff`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6896454520) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/world-streaming`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7083712383) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/world-text-rich`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6895661261) | claude2 | stale, no branch pushed yet | - | - |

## Collision report

19 lane branches (`claude/*`, `claude2/*`, `claude3/*`, `grok/*`) with changes against `origin/main`. 139 branch pairs touch the same files (14 serious). Generated by `scripts/collision_check.py`; plain rules in `docs/process/collaboration.md`.

### File and line overlaps between branches

| Branches | Same files (not shared files) | Same lines | Lanes |
|---|---|---|---|
| `claude/app-cloud` + `claude/app-update` | `STATUS.md`, `CApi/okay.h`, `CApi/Account.cpp`, `CApi/CMakeLists.txt` +5 | `STATUS.md` 3-3; `CApi/Account.cpp` 51-51; `CApi/CMakeLists.txt` 24-24 | same lane |
| `claude/app-cloud` + `claude/app-forums` | `STATUS.md`, `CApi/okay.h`, `CApi/AccountState.hpp`, `CApi/CMakeLists.txt` +5 | `STATUS.md` 3-3; `CApi/AccountState.hpp` 133-133; `CApi/CMakeLists.txt` 24-24 | same lane |
| `claude/handover-migrate-1` + `claude/handover-runtime-c1` | `STATUS.md`, `status/okayscript_migration.md`, `okayscript/Standard-Library-Reference.md`, `core/base64.okay` +5 | `STATUS.md` 3-3; `okayscript/Standard-Library-Reference.md` 165-165; `core/base64.okay` 95-98 | same lane |
| `claude/app-2d` + `claude/app-3d` | `STATUS.md`, `CApi/okay.h`, `CApi/Editor.cpp`, `src/engine.rs` +4 | `STATUS.md` 3-3; `CApi/okay.h` 36-36; `CApi/Editor.cpp` 172-172 | same lane |
| `claude/handover-e8-interop` + `claude/handover-migrate-1` | `STATUS.md`, `okayscript/Standard-Library-Reference.md`, `core/base64.okay`, `bench/baseline.txt` +3 | `STATUS.md` 3-3; `okayscript/Standard-Library-Reference.md` 165-165; `core/base64.okay` 95-98 | same lane |
| `claude/app-2d` + `claude/app-cloud` | `STATUS.md`, `CApi/okay.h`, `CApi/CMakeLists.txt`, `src/ffi.rs` +3 | `STATUS.md` 3-3; `CApi/okay.h` 36-36; `src/ffi.rs` 9-9 | same lane |
| `claude/app-forums` + `claude/app-update` | `STATUS.md`, `CApi/okay.h`, `CApi/CMakeLists.txt`, `launcher_app/chrome.rs` +2 | `STATUS.md` 3-3; `CApi/CMakeLists.txt` 24-24; `tests/test_capi.cpp` 1544-1544 | same lane |
| `claude/app-3d` + `claude/app-cloud` | `STATUS.md`, `CApi/okay.h`, `src/ffi.rs`, `editor/screen.rs` +1 | `STATUS.md` 3-3; `CApi/okay.h` 36-36; `src/ffi.rs` 9-9 | same lane |
| `claude/handover-migrate-1` + `claude2/work` | `STATUS.md`, `status/okayscript_migration.md`, `okayscript/Compiler-Architecture.md`, `okayscript/Standard-Library-Reference.md` +5 | `STATUS.md` 3-3 (approx) | CROSS-LANE |
| `claude/app-2d` + `claude2/okayrenderer-2` | `STATUS.md`, `player/PlayerRun.cpp` | `STATUS.md` 3-3 (approx) | CROSS-LANE |
| `claude/ios-full` + `claude2/okayinput-8` | `STATUS.md`, `shared/OkayUIFrameLoop.hpp` | `STATUS.md` 3-3 (approx) | CROSS-LANE |
| `claude/okay-api` + `claude2/okayinput-8` | `STATUS.md`, `scripts/build-windows-dist.sh` | `STATUS.md` 3-3 (approx) | CROSS-LANE |

... and 127 more pairs (run the script for all).

### Shared and generated files touched by several branches (handshake needed)

| File | Branches |
|---|---|
| `tests/CMakeLists.txt` (lanes: claude2, coordinator) | 8: `claude/app-2d`, `claude/app-forums`, `claude/app-update`, `claude/asset-packages-1`, `claude/mobile-1` ... |
| `docs/feature_map/17-launcher-platform.md` (lanes: claude2, coordinator) | 7: `claude/app-2d`, `claude/app-3d`, `claude/app-cloud`, `claude/app-forums`, `claude/app-update` ... |
| `engine/CMakeLists.txt` (lanes: claude2, coordinator) | 7: `claude/asset-packages-1`, `claude/handover-migrate-1`, `claude/handover-runtime-c1`, `claude/mobile-1`, `claude/okay-api` ... |
| `docs/status/UNFINISHED.md` (lanes: claude2, coordinator) | 6: `claude/app-3d`, `claude/app-cloud`, `claude/mobile-1`, `claude/okay-api`, `claude2/okayinput-8` ... |
| `docs/feature_map/41-build-tools-infra.md` (lanes: claude2, coordinator) | 4: `claude/app-2d`, `claude/app-3d`, `claude/app-cloud`, `claude2/okaycc-43` |
| `docs/feature_map/18-build-export-release.md` | 4: `claude/app-update`, `claude/ios-full`, `claude/mobile-1`, `claude/okay-api` |
| `docs/feature_map/38-render-backends.md` (lanes: claude2, coordinator) | 2: `claude/app-3d`, `claude2/okayrenderer-2` |
| `CLAUDE.md` | 2: `claude/dreamy-newton-5vql42`, `claude/mobile-1` |
| `engine/src/Scripting/OkayScriptVM.cpp` | 2: `claude/mobile-1`, `claude/okay-api` |
| `CMakeLists.txt` | 2: `claude2/okayinput-8`, `claude2/work` |

### Same test name, test file or CMake target in more than one place

- test `forum_edits_sql`: `claude/app-forums`, `main`
- test `app_publish_script`: `claude/app-update`, `main`
- test `okayui_frameloop`: `claude/ios-full`, `main`
- test `device_emulator`: `claude/mobile-1`, `main`
- test `mobile`: `claude/mobile-1`, `main`
- test `device_events`: `claude/mobile-1`, `main`
- test `okayscript_engine_lang`: `claude/okay-api`, `main`
- test `okayui_script_ide_work`: `claude/okay-api`, `main`
- test `scripting_examples`: `claude/okay-api`, `main`
- test `script_debug_reload`: `claude/okay-api`, `main`
- test `okay_api`: `claude/okay-api`, `main`
- test `lua_js_debug`: `claude/okay-api`, `main`
- test `okayui_visual_script_work`: `claude/okay-api`, `main`
- test `okayinput_app_model`: `claude2/okayinput-8`, `main`
- test `okayinput_watchdog_process`: `claude2/okayinput-8`, `main`

### Similar new names on two open branches

- `claude/app-cloud` phone_pictures (`rust/tests/cloud.rs:395`) ~ `claude/ios-full` phone_pictures (`rust/tests/social.rs:499`): same name
- `claude/app-update` IsHex64 (`engine/src/CApi/Updates.cpp:76`) ~ `claude/asset-packages-1` Hex64 (`engine/include/okay/Core/AssetPackage.hpp:83`): same words
- `claude/app-update` platform_name (`rust/src/launcher_app/updates.rs:103`) ~ `claude/mobile-1` PlatformName (`editor/DeviceEmulatorModel.hpp:110`): same name ignoring case and _
- `claude/asset-packages-1` IdOf (`engine/include/okay/Core/AssetPackage.hpp:81`) ~ `claude2/okayinput-8` FindId (`okayinputapp/tests/test_okayinput_app_tray.cpp:32`): same words
- `claude/ios-full` ShowKeyboard (`engine/src/Platform/Mobile.cpp:274`) ~ `claude/mobile-1` ShowKeyboard (`engine/include/okay/Platform/Mobile.hpp:218`): same name
- `claude/mobile-1` SetServices (`engine/include/okay/Platform/Mobile.hpp:172`) ~ `claude/okay-api` ResetServices (`engine/include/okay/Scripting/OkayApi.hpp:131`): spelled almost the same
- `claude/mobile-1` ReadInt (`editor/DeviceEmulatorModel.cpp:1054`) ~ `claude2/work` ReadInt (`okayscript/native/src/CompileTime.cpp:40`): same name
- `claude/mobile-1` ReadFloat (`editor/DeviceEmulatorModel.cpp:1046`) ~ `claude2/work` ReadFloat (`okayscript/native/src/CompileTime.cpp:62`): same name
- `claude/okay-api` ReadText (`tests/test_scripting_examples.cpp:123`) ~ `claude2/okayinput-8` ReadText (`okayinputapp/AppModel.cpp:19`): same name

### Branches changing files that another branch's open claim covers

- `claude/dreamy-newton-5vql42` changes `src/Check.cpp`, `src/Check.hpp`, `src/Lower.cpp` covered by the claim of `claude2/okayinput-8` (**another lane**)
- `claude/handover-e8-interop` changes `core/base64.okay`, `core/checksum.okay`, `core/inflate.okay` covered by the claim of `claude2/okayinput-8` (**another lane**)
- `claude/handover-migrate-1` changes `core/base64.okay`, `bench/baseline.txt`, `okay/core.okay` covered by the claim of `claude2/okayinput-8` (**another lane**)
- `claude/handover-runtime-c1` changes `core/base64.okay`, `core/checksum.okay`, `core/inflate.okay` covered by the claim of `claude2/okayinput-8` (**another lane**)
- `claude/handover-syntax-w3` changes `core/brotli.okay`, `core/deflate.okay`, `core/inflate.okay` covered by the claim of `claude2/okayinput-8` (**another lane**)
- `claude/okay-api` changes `okayscript/CMakeLists.txt`, `cli/main.cpp`, `okayscript/Ast.hpp` covered by the claim of `claude2/okayinput-8` (**another lane**)
- `claude2/work` changes `core/base64.okay`, `core/brotli.okay`, `core/checksum.okay` covered by the claim of `claude2/okayinput-8` (same lane)

### Branches touching files outside their lane

- `claude/app-2d` (coordinator): 12 files, e.g. `engine/include/okay/Components/CameraFollow.hpp`, `engine/include/okay/Components/SpriteAnimator.hpp`, `engine/include/okay/Components/Tilemap.hpp`
- `claude/app-3d` (coordinator): 5 files, e.g. `editor/SceneViewCore.hpp`, `engine/include/okay/Render/SoftwareRenderer.hpp`, `okayui/tests/test_okayui_sceneview.cpp`
- `claude/app-cloud` (coordinator): 6 files, e.g. `engine/include/okay/Platform/Account/AccountService.hpp`, `engine/include/okay/Platform/ProjectSync.hpp`, `engine/include/okay/Platform/TestSessions.hpp`
- `claude/app-forums` (coordinator): 9 files, e.g. `engine/include/okay/Net/ServerQuery.hpp`, `engine/include/okay/Platform/Forums.hpp`, `engine/src/Net/ServerQuery.cpp`
- `claude/app-update` (coordinator): 15 files, e.g. `.github/workflows/app-content.yml`, `.github/workflows/ci.yml`, `.github/workflows/ios-build.yml`
- `claude/asset-packages-1` (coordinator): 6 files, e.g. `editor/BuildGame.cpp`, `editor/BuildGame.hpp`, `player/main.cpp`
- `claude/dreamy-newton-5vql42` (coordinator): 2 files, e.g. `.github/workflows/ci.yml`, `scripts/dup_lint.py`
- `claude/handover-e8-interop` (coordinator): 3 files, e.g. `tests/okayscript_compare/interop/base64_compare.cpp`, `tests/okayscript_compare/interop/rng_compare.cpp`, `tests/okayscript_compare/interop/utf8_compare.cpp`
- `claude/handover-migrate-1` (coordinator): 8 files, e.g. `.github/workflows/windows-tests.yml`, `tests/okayscript_compare/interop/base64_compare.cpp`, `tests/okayscript_compare/interop/utf8_compare.cpp`
- `claude/handover-runtime-c1` (coordinator): 13 files, e.g. `cmake/OkayScriptSystems.cmake`, `tests/okayscript_compare/interop/base64_compare.cpp`, `tests/okayscript_compare/interop/brotli_compare.runtime`
- `claude/handover-syntax-w3` (coordinator): 8 files, e.g. `examples/okayscript_bytecode/bytecode_demo.okay`, `scripts/dup_lint.py`, `scripts/okayscript_migrate_types.py`
- `claude/ios-full` (coordinator): 15 files, e.g. `engine/include/okay/Net/Matchmaking.hpp`, `engine/include/okay/Platform/Mobile.hpp`, `engine/src/Platform/Mobile.cpp`
- `claude/mobile-1` (coordinator): 72 files, e.g. `editor/BuildGame.cpp`, `editor/CMakeLists.txt`, `editor/DeviceEmulator.cpp`
- `claude/okay-api` (coordinator): 264 files, e.g. `editor/ActionExport.hpp`, `editor/CMakeLists.txt`, `editor/ScriptAssist.cpp`

### Branches with no claim and no PR (pushed in the last 7 days)

`claude/app-2d`, `claude/app-3d`, `claude/app-cloud`, `claude/app-forums`, `claude/app-update`, `claude/handover-e8-interop`, `claude/handover-migrate-1`, `claude/handover-runtime-c1`, `claude/handover-syntax-w3`, `claude/ios-full`, `claude/laughing-dijkstra-mzxu2e`, `claude2/okaycc-43`, `claude2/work`


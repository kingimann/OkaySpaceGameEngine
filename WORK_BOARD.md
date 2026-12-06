# Live work board

Generated 2026-12-06 13:34 UTC by `scripts/work_board.py` (a scheduled workflow rewrites this about every 10 minutes). Rule 6 (`CLAUDE.md`): a PR merges only when every CI job is finished and green.

Hand-written parts (agents, owner decisions): [docs/status/work_board.md](https://github.com/kingimann/OkaySpaceGameEngine/blob/main/docs/status/work_board.md).

## Open pull requests (8)

| PR | Title | State | CI | Updated |
|---|---|---|---|---|
| [#1598](https://github.com/kingimann/OkaySpaceGameEngine/pull/1598) | OkayScript port: inventory and combat rules, checked equal to the C++ | red | 48 green, 0 running, 0 queued, 1 red (Scripting and robustness tests (ASan + UBSan)) | 46 min ago |
| [#1603](https://github.com/kingimann/OkaySpaceGameEngine/pull/1603) | OkayScript port: the animation math (off by default) | waiting | 47 green, 1 running, 0 queued, 0 red | 2 h ago |
| [#1604](https://github.com/kingimann/OkaySpaceGameEngine/pull/1604) | OkayScript debugging: PDB on Windows, arm64 DWARF and okayscript debug | waiting | 29 green, 5 running, 14 queued, 0 red | 38 min ago |
| [#1607](https://github.com/kingimann/OkaySpaceGameEngine/pull/1607) | OkayScript: one shared runtime per program, and systems can import each other | waiting | 37 green, 5 running, 0 queued, 0 red | 63 min ago |
| [#1608](https://github.com/kingimann/OkaySpaceGameEngine/pull/1608) | OkayScript one front end: Okay.Story for dialogue, story values and quests | waiting | 27 green, 4 running, 13 queued, 0 red | 39 min ago |
| [#1609](https://github.com/kingimann/OkaySpaceGameEngine/pull/1609) | Fix a crash when a visual script tab closes mid-frame; test builds keep the editor's debug | waiting | 24 green, 3 running, 14 queued, 0 red | 30 min ago |
| [#1610](https://github.com/kingimann/OkaySpaceGameEngine/pull/1610) | CI: give the ASan + UBSan job 110 minutes | waiting | 31 green, 2 running, 8 queued, 0 red | 46 min ago |
| [#1611](https://github.com/kingimann/OkaySpaceGameEngine/pull/1611) | Copies over existing files use CopyFileOver everywhere; Visual Script Frame All stays cent | waiting | 24 green, 5 running, 15 queued, 0 red | 31 min ago |

## Recently merged

| PR | Title | Merged |
|---|---|---|
| [#1600](https://github.com/kingimann/OkaySpaceGameEngine/pull/1600) | Editor: Connect to Claude is a real chat (saved chats, approval cards, tool search, cost l | 58 min ago |
| [#1606](https://github.com/kingimann/OkaySpaceGameEngine/pull/1606) | Streaming stress test: the heavy world also flies slower on a slower machine | 64 min ago |
| [#1605](https://github.com/kingimann/OkaySpaceGameEngine/pull/1605) | OkayScript one front end: music, particles and UI widgets join the shared Okay API | 1 h ago |
| [#1592](https://github.com/kingimann/OkaySpaceGameEngine/pull/1592) | OkayScript syntax wave 3 | 2 h ago |
| [#1602](https://github.com/kingimann/OkaySpaceGameEngine/pull/1602) | Updates download only the programs that changed (launcher, editor check, OkayInstaller) | 2 h ago |
| [#1601](https://github.com/kingimann/OkaySpaceGameEngine/pull/1601) | OkayScript AI round 2: kept navmesh, Finalize and raycast ports, C handle API | 4 h ago |
| [#1596](https://github.com/kingimann/OkaySpaceGameEngine/pull/1596) | OkayScript one front end: objects, UI, animation, transform, physics and audio built-ins r | 4 h ago |
| [#1599](https://github.com/kingimann/OkaySpaceGameEngine/pull/1599) | Editor: light and camera gizmos (frustums, light shapes, drag handles) | 5 h ago |

## Branches of every lane: `claude/*` (Coordinator), `claude2/*` (Claude 2), `claude3/*` (Claude 3), `grok/*` (Grok), newest first

| Lane | Count |
|---|---|
| Coordinator (`claude/*`) | 32 |
| Claude 2 (`claude2/*`) | 32 |
| Claude 3 (`claude3/*`) | 0 |
| Grok (`grok/*`) | 0 |

| Branch | Lane | Last commit | Head | When |
|---|---|---|---|---|
| `claude/handover-migrate-1` | Coordinator | Merge main into claude/handover-migrate-1 | `0dec0a3` | 13 min ago |
| `claude2/okayscript-port-animation-2` | Claude 2 | Merge main into okayscript-port-animation-2; make animation.okay's shared declar | `1d8c8eb` | 15 min ago |
| `claude/grok-fixes` | Coordinator | WIP: failing-first tests for open #888 findings (not fixed yet; stopped by the o | `50769dd` | 16 min ago |
| `claude/crash-fixes` | Coordinator | Merge remote-tracking branch 'origin/main' into local/crashes | `844aef8` | 30 min ago |
| `claude/cleanup-copy-frame` | Coordinator | Merge remote-tracking branch 'origin/main' into local/cleanup | `a00f05c` | 32 min ago |
| `claude2/okayscript-one-front-6` | Claude 2 | Merge branch 'claude2/okayscript-one-front-5' into claude2/okayscript-one-front- | `92656fa` | 39 min ago |
| `claude2/okayscript-debug` | Claude 2 | Merge main into claude2/okayscript-debug | `9c77855` | 42 min ago |
| `claude2/ci-asan-timeout` | Claude 2 | CI: give the ASan + UBSan job 110 minutes | `f1c50c5` | 47 min ago |
| `claude/handover-runtime-c1` | Coordinator | Merge remote-tracking branch 'origin/main' into HEAD | `e394de8` | 63 min ago |
| `claude2/okayscript-one-front-5` | Claude 2 | Merge origin/main into claude2/okayscript-one-front-5 | `7d839f7` | 1 h ago |
| `claude2/okayscript-port-animation` | Claude 2 | Merge main (syntax wave 3, #1592): make the animation port's members public | `1e29399` | 2 h ago |
| `claude2/okayscript-port-gameplay` | Claude 2 | Merge main (syntax wave 3, #1592): make the gameplay port's members public | `903b4a2` | 2 h ago |
| `claude/light-camera-gizmos` | Coordinator | Merge remote-tracking branch 'origin/main' into local/gizmos | `ef46514` | 7 h ago |
| `claude2/okayscript-async-io` | Claude 2 | Merge origin/main into claude2/okayscript-async-io (keep 73.7 and the stage 12 t | `a545fa1` | 7 h ago |
| `claude2/ai-assistant` | Claude 2 | WIP AI agent token round: request size for tool search not measured yet | `e1c7891` | 10 h ago |
| `claude2/okayscript-vectorize-2` | Claude 2 | Benchmark baseline: vectorizer, register compaction and I1 together | `6c6fb80` | 10 h ago |
| `claude2/okayscript-faster-2` | Claude 2 | Merge remote-tracking branch 'origin/main' into claude2/okayscript-faster-2 | `920fe96` | 10 h ago |
| `claude2/okayscript-pgo-lto` | Claude 2 | Merge remote-tracking branch 'origin/main' into claude2/okayscript-pgo-lto | `f6962f5` | 10 h ago |
| `claude2/okayscript-visibility` | Claude 2 | Merge remote-tracking branch 'origin/main' into claude2/okayscript-visibility | `5590adb` | 10 h ago |
| `claude2/okayscript-stdlib-gaps` | Claude 2 | Merge remote-tracking branch 'origin/main' into claude2/okayscript-stdlib-gaps | `2f56ac1` | 10 h ago |
| `claude2/okayscript-lang-points` | Claude 2 | Merge remote-tracking branch 'origin/main' into claude2/okayscript-lang-points | `d5a172e` | 10 h ago |
| `claude2/okayscript-vectorize` | Claude 2 | Benchmark baseline: lower to the vectorizer's counts | `c88b253` | 14 h ago |
| `claude2/light-camera-gizmos` | Claude 2 | WIP: light and camera gizmos (paused by owner; editor not yet built end to end o | `b1307b1` | 16 h ago |
| `claude2/dedup-2` | Claude 2 | Mesh: one grid shell walk and one clamped-barycentric lambda in the attribute tr | `813b0b0` | 16 h ago |
| `claude2/update-only-engine-changes` | Claude 2 | Merge remote-tracking branch 'origin/main' into claude2/update-only-engine-chang | `162a118` | 17 h ago |
| `claude2/okayrenderer-4` | Claude 2 | WIP OkayRenderer: Windows CI job on WARP (Direct3D 11 / 12), paused by the owner | `b625fdd` | 18 h ago |
| `claude2/okaycc-43` | Claude 2 | okay-cc round 44: plan section, STATUS line and feature map (stopped early; afte | `08f6ad3` | 20 h ago |
| `claude2/okayinput-8` | Claude 2 | OkayInput stage 8 (unfinished): app lines in .okayremap, per-app matching and co | `72ad447` | 20 h ago |
| `claude2/work` | Claude 2 | OkayScript: a shift run while compiling reads its count with the count's own typ | `925eec2` | 33 h ago |
| `claude2/archive` | Claude 2 | Archive seven claude2 branches before deletion (rule 10), 2026-12-03 | `74c70f8` | 3 d ago |
| `claude/laughing-dijkstra-mzxu2e` | Coordinator | STATUS: fix Last updated line | `78ca65d` | 3 d ago |
| `claude/app-2d` | Coordinator | Touch editor 2D: clippy's four suggestions (a range check, a needless return, tw | `cddcd14` | 4 d ago |
| `claude/app-3d` | Coordinator | rustfmt: okay_view_render_scaled's declaration | `0591fd3` | 4 d ago |
| `claude/app-update` | Coordinator | Merge remote-tracking branch 'origin/main' into claude/app-update | `b05dee8` | 4 d ago |
| `claude/app-forums` | Coordinator | Merge remote-tracking branch 'origin/main' into claude/app-forums | `06b477f` | 4 d ago |
| `claude/app-cloud` | Coordinator | Merge remote-tracking branch 'origin/main' into claude/app-cloud | `95c9af1` | 4 d ago |
| `claude/ios-full` | Coordinator | Merge branch 'claude/app-icon' into claude/ios-full | `babc391` | 4 d ago |
| `claude/archive` | Coordinator | Archive claude/dreamy-newton-5vql42 at d0782ed58de1184f9f2ed1785067a0cca19f021f  | `ef80416` | 4 d ago |
| `claude/okay-api` | Coordinator | Merge origin/main (#1511) into claude/okay-api | `e4d6ba0` | 4 d ago |
| `claude2/csharp-okay-1` | Claude 2 | C#: test fixes; status note (unfinished: test run crashes after the area tests) | `345b530` | 5 d ago |

## Latest on the coordination thread (#422)

- 20 d ago: [Claude 2: `claude2/prone-stance` (`857eebd`) green](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6896227136)
- 20 d ago: [Claude 2: `claude2/world-text-rich` engine-linked results](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6896109744)
- 20 d ago: [Claude 2: progress on the four items](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6895927754)
- 20 d ago: [Claim: `claude2/software-dof` (item 4, depth of field in the software renderer).](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6895835704)
- 20 d ago: [Claim and result: `claude2/prone-stance` pushed at `857eebd`. NOT built yet (queued).](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6895820832)

## Claims (issue #422)

| Branch | Lane | Status | Files | Problems |
|---|---|---|---|---|
| [`claude/cleanup-copy-frame`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7457073644) | coordinator | active | - | missing Gap; missing Files; missing Test-first; missing Try-it |
| [`claude/dreamy-newton-5vql42`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7450668871) | coordinator | active, no branch pushed yet | - | missing Gap; missing Files; missing Test-first; missing Try-it |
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

32 lane branches (`claude/*`, `claude2/*`, `claude3/*`, `grok/*`) with changes against `origin/main`. 200 branch pairs touch the same files (53 serious). Generated by `scripts/collision_check.py`; plain rules in `docs/process/collaboration.md`.

### File and line overlaps between branches

| Branches | Same files (not shared files) | Same lines | Lanes |
|---|---|---|---|
| `claude2/okayscript-pgo-lto` + `claude2/okayscript-vectorize-2` | `scripting/okayscript_systems_design.md`, `okayscript/Compiler-Commands-and-Options.md`, `okayscript/Performance-and-Benchmarks.md`, `src/Driver.cpp` +4 | `scripting/okayscript_systems_design.md` 6018-6018; `okayscript/Compiler-Commands-and-Options.md` 106-106; `okayscript/Performance-and-Benchmarks.md` 118-118 | same lane |
| `claude2/okayscript-faster-2` + `claude2/okayscript-vectorize-2` | `okayscript/Performance-and-Benchmarks.md`, `bench/baseline.txt`, `compare/run_compare.sh`, `arm64/encode.cpp` +7 | `okayscript/Performance-and-Benchmarks.md` 118-118 (approx); `bench/baseline.txt` 4-22 (approx); `compare/run_compare.sh` 13-13 (approx) | same lane |
| `claude2/okayscript-faster-2` + `claude2/okayscript-vectorize` | `okayscript/Performance-and-Benchmarks.md`, `bench/baseline.txt`, `compare/run_compare.sh`, `okaycodegen/build.sh` +2 | `okayscript/Performance-and-Benchmarks.md` 118-118 (approx); `bench/baseline.txt` 4-12 (approx); `compare/run_compare.sh` 13-13 (approx) | same lane |
| `claude2/okayscript-faster-2` + `claude2/work` | `STATUS.md`, `okayscript/Compiler-Architecture.md`, `bench/baseline.txt`, `compare/run_compare.sh` +11 | `bench/baseline.txt` 5-5 (approx); `arm64/select.cpp` 656-656 (approx); `okaycodegen/build.sh` 17-17 (approx) | same lane |
| `claude2/okayscript-faster-2` + `claude2/okayscript-pgo-lto` | `STATUS.md`, `okayscript/Performance-and-Benchmarks.md`, `compare/run_compare.sh`, `okaycodegen/build.sh` +4 | `STATUS.md` 104-104 (approx); `okayscript/Performance-and-Benchmarks.md` 118-118 (approx); `compare/run_compare.sh` 13-13 (approx) | same lane |
| `claude2/okayscript-pgo-lto` + `claude2/okayscript-vectorize` | `scripting/okayscript_systems_design.md`, `okayscript/Compiler-Commands-and-Options.md`, `okayscript/Performance-and-Benchmarks.md`, `src/Driver.cpp` +4 | `okayscript/Performance-and-Benchmarks.md` 118-118 (approx); `src/Driver.cpp` 76-76 (approx); `compare/run_compare.sh` 13-13 (approx) | same lane |
| `claude2/okayscript-lang-points` + `claude2/okayscript-visibility` | `scripting/okayscript_systems_design.md`, `okayscript/Arrays-and-Collections.md`, `okayscript/Common-Errors-and-Solutions.md`, `okayscript/Functions-and-Control-Flow.md` +15 | `okayscript/Functions-and-Control-Flow.md` 13-13; `src/Check.cpp` 3588-3588; `src/ModuleParser.cpp` 1388-1388 | same lane |
| `claude2/okayscript-pgo-lto` + `claude2/work` | `STATUS.md`, `scripting/okayscript_systems_design.md`, `okayscript/Compiler-Commands-and-Options.md`, `native/build.sh` +6 | `native/build.sh` 15-15 (approx); `okaycodegen/build.sh` 17-17 (approx) | same lane |
| `claude2/okayscript-vectorize-2` + `claude2/work` | `scripting/okayscript_systems_design.md`, `okayscript/Compiler-Commands-and-Options.md`, `src/Driver.cpp`, `bench/baseline.txt` +6 | `bench/baseline.txt` 5-5 (approx); `okaycodegen/build.sh` 17-17 (approx) | same lane |
| `claude2/okayscript-vectorize` + `claude2/work` | `scripting/okayscript_systems_design.md`, `okayscript/Compiler-Commands-and-Options.md`, `src/Driver.cpp`, `bench/baseline.txt` +4 | `bench/baseline.txt` 5-5 (approx); `okaycodegen/build.sh` 17-17 (approx) | same lane |
| `claude2/okayscript-pgo-lto` + `claude2/okayscript-visibility` | `STATUS.md`, `scripting/okayscript_systems_design.md`, `okayscript/Compiler-Commands-and-Options.md`, `src/Driver.cpp` | `STATUS.md` 104-104 (approx); `src/Driver.cpp` 76-76 (approx) | same lane |
| `claude2/okayscript-async-io` + `claude2/okayscript-stdlib-gaps` | `scripting/okayscript_systems_design.md`, `okayscript/Language-Development-Roadmap.md`, `okayscript/Multithreading-and-Async.md`, `okayscript/Standard-Library-Reference.md` +7 | `os/windows.okay` 46-46 (approx) | same lane |

... and 188 more pairs (run the script for all).

### Shared and generated files touched by several branches (handshake needed)

| File | Branches |
|---|---|
| `engine/CMakeLists.txt` (lanes: claude2, coordinator) | 11: `claude/asset-packages-1`, `claude/handover-migrate-1`, `claude/handover-runtime-c1`, `claude/mobile-1`, `claude/okay-api` ... |
| `docs/status/UNFINISHED.md` (lanes: claude2, coordinator) | 10: `claude/cleanup-copy-frame`, `claude/handover-migrate-1`, `claude/mobile-1`, `claude/okay-api`, `claude2/ai-assistant` ... |
| `tests/CMakeLists.txt` (lanes: claude2, coordinator) | 9: `claude/asset-packages-1`, `claude/mobile-1`, `claude/okay-api`, `claude2/ai-assistant`, `claude2/dedup-2` ... |
| `CLAUDE.md` (lanes: claude2, coordinator) | 3: `claude/mobile-1`, `claude2/dedup-2`, `claude2/okayrenderer-4` |
| `docs/engine_api.md` (lanes: claude2, coordinator) | 3: `claude/okay-api`, `claude2/okayscript-one-front-5`, `claude2/okayscript-one-front-6` |
| `examples/visual_script/playground/coverage.okayvs` (lanes: claude2, coordinator) | 3: `claude/okay-api`, `claude2/okayscript-one-front-5`, `claude2/okayscript-one-front-6` |
| `docs/feature_map/18-build-export-release.md` | 2: `claude/mobile-1`, `claude/okay-api` |
| `engine/src/Scripting/OkayScriptVM.cpp` | 2: `claude/mobile-1`, `claude/okay-api` |
| `docs/feature_map/41-build-tools-infra.md` | 2: `claude2/ai-assistant`, `claude2/okaycc-43` |
| `docs/feature_map/38-render-backends.md` | 2: `claude2/dedup-2`, `claude2/okayrenderer-4` |

### Same test name, test file or CMake target in more than one place

- test `mobile`: `claude/mobile-1`, `main`
- test `device_events`: `claude/mobile-1`, `main`
- test `device_emulator`: `claude/mobile-1`, `main`
- test `okayui_script_ide_work`: `claude/okay-api`, `main`
- test `scripting_examples`: `claude/okay-api`, `main`
- test `script_debug_reload`: `claude/okay-api`, `main`
- test `okayui_visual_script_work`: `claude/okay-api`, `main`
- test `okayscript_engine_lang`: `claude/okay-api`, `main`
- test `lua_js_debug`: `claude/okay-api`, `main`
- test `okay_api`: `claude/okay-api`, `main`
- test `ai_chat`: `claude2/ai-assistant`, `main`
- test `scene_gizmos`: `claude2/light-camera-gizmos`, `main`
- test `okayinput_program_window_starts`: `claude2/okayinput-8`, `main`
- test `okayinput_watchdog`: `claude2/okayinput-8`, `main`
- test `okayinput_app_tray`: `claude2/okayinput-8`, `main`

### Similar new names on two open branches

- `claude/asset-packages-1` IdOf (`engine/include/okay/Core/AssetPackage.hpp:81`) ~ `claude2/okayinput-8` FindId (`okayinputapp/tests/test_okayinput_app_tray.cpp:32`): same words
- `claude/asset-packages-1` ReadFile (`tests/test_asset_package.cpp:120`) ~ `claude2/okayscript-debug` readFile (`okayscript/native/tests/check_pdb.cpp:41`): same name ignoring case and _
- `claude/mobile-1` SetServices (`engine/include/okay/Platform/Mobile.hpp:172`) ~ `claude/okay-api` ResetServices (`engine/include/okay/Scripting/OkayApi.hpp:131`): spelled almost the same
- `claude/mobile-1` FitText (`editor/DeviceFrameDraw.cpp:67`) ~ `claude2/ai-assistant` FitText (`editor/AutomationPanel.cpp:150`): same name
- `claude/mobile-1` Put32 (`editor/DeviceEmulatorModel.cpp:1341`) ~ `claude2/okayscript-debug` put32 (`tools/okaycodegen/obj/pdb.cpp:20`): same name ignoring case and _
- `claude/mobile-1` ReadInt (`editor/DeviceEmulatorModel.cpp:1054`) ~ `claude2/work` ReadInt (`okayscript/native/src/CompileTime.cpp:40`): same name
- `claude/mobile-1` ReadFloat (`editor/DeviceEmulatorModel.cpp:1046`) ~ `claude2/work` ReadFloat (`okayscript/native/src/CompileTime.cpp:62`): same name
- `claude/okay-api` ReadText (`tests/test_scripting_examples.cpp:123`) ~ `claude2/okayinput-8` ReadText (`okayinputapp/AppModel.cpp:19`): same name
- `claude2/ai-assistant` ReadAll (`tests/test_ai_chat.cpp:24`) ~ `claude2/okayinput-8` ReadAll (`okayinputapp/tests/test_okayinput_app_model.cpp:99`): same name
- `claude2/ai-assistant` DrawMessage (`editor/AutomationPanel.cpp:254`) ~ `claude2/okayinput-8` RawMessages (`okayinputapp/tests/test_okayinput_app_tray.cpp:204`): spelled almost the same
- `claude2/okayscript-faster-2` explicitJumps (`tools/okaycodegen/opt/version.cpp:44`) ~ `claude2/okayscript-pgo-lto` explicitJumps (`tools/okaycodegen/opt/profile.cpp:70`): same name
- `claude2/okayscript-faster-2` sseMem (`tools/okaycodegen/x64/encode.hpp:112`) ~ `claude2/work` sseMem (`tools/okaycodegen/x64/encode.cpp:555`): same name
- `claude2/okayscript-port-animation-2` SameInt (`tests/okayscript_compare/interop/clipgraph_compare.cpp:75`) ~ `claude2/okayscript-port-gameplay` SameInt (`tests/okayscript_compare/interop/inventory_compare.cpp:253`): same name

### Branches touching files outside their lane

- `claude/asset-packages-1` (coordinator): 6 files, e.g. `editor/BuildGame.cpp`, `editor/BuildGame.hpp`, `player/main.cpp`
- `claude/cleanup-copy-frame` (coordinator): 3 files, e.g. `okayui/tests/test_okayui_visual_script_app.cpp`, `shared/VisualScriptAppCanvas.cpp`, `shared/VisualScriptAppImpl.hpp`
- `claude/crash-fixes` (coordinator): 3 files, e.g. `.github/workflows/dev-build.yml`, `okayui/tests/test_okayui_visual_script_app.cpp`, `shared/VisualScriptApp.cpp`
- `claude/grok-fixes` (coordinator): 8 files, e.g. `tests/test_asset_database.cpp`, `tests/test_controller_actions.cpp`, `tests/test_loc_prefs_time.cpp`
- `claude/handover-migrate-1` (coordinator): 17 files, e.g. `.github/workflows/windows-tests.yml`, `cmake/OkayScriptSystems.cmake`, `tests/okayscript_compare/interop/base64_compare.cpp`
- `claude/handover-runtime-c1` (coordinator): 10 files, e.g. `cmake/OkayScriptSystems.cmake`, `tests/okayscript_compare/interop/brotli_compare.runtime`, `tests/okayscript_compare/interop/checksum_compare.runtime`
- `claude/mobile-1` (coordinator): 72 files, e.g. `editor/BuildGame.cpp`, `editor/CMakeLists.txt`, `editor/DeviceEmulator.cpp`
- `claude/okay-api` (coordinator): 264 files, e.g. `editor/ActionExport.hpp`, `editor/CMakeLists.txt`, `editor/ScriptAssist.cpp`

### Branches with no claim and no PR (pushed in the last 7 days)

`claude/grok-fixes`, `claude/handover-migrate-1`, `claude/laughing-dijkstra-mzxu2e`, `claude2/ai-assistant`, `claude2/dedup-2`, `claude2/light-camera-gizmos`, `claude2/okaycc-43`, `claude2/okayinput-8`, `claude2/okayrenderer-4`, `claude2/okayscript-async-io`, `claude2/okayscript-faster-2`, `claude2/okayscript-lang-points`, `claude2/okayscript-one-front-6`, `claude2/okayscript-pgo-lto`, `claude2/okayscript-port-animation-2`, `claude2/okayscript-stdlib-gaps`, `claude2/okayscript-vectorize`, `claude2/okayscript-vectorize-2`, `claude2/okayscript-visibility`, `claude2/update-only-engine-changes`, `claude2/work`


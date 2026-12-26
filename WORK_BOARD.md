# Live work board

Generated 2026-12-26 15:55 UTC by `scripts/work_board.py` (a scheduled workflow rewrites this about every 10 minutes). Rule 6 (`CLAUDE.md`): a PR merges only when every CI job is finished and green.

Hand-written parts (agents, owner decisions): [docs/status/work_board.md](https://github.com/kingimann/OkaySpaceGameEngine/blob/main/docs/status/work_board.md).

## Open pull requests (2)

| PR | Title | State | CI | Updated |
|---|---|---|---|---|
| [#1801](https://github.com/kingimann/OkaySpaceGameEngine/pull/1801) | Editor: owner's words instead of Unity's, Inspector buttons fit, Roughness shows Auto | ready to merge | 24 green, 0 running, 0 queued, 0 red | 10 d ago |
| [#1802](https://github.com/kingimann/OkaySpaceGameEngine/pull/1802) | Unity import: editor menu, and settings that were being lost | ready to merge | 25 green, 0 running, 0 queued, 0 red | 2 d ago |

## Recently merged

| PR | Title | Merged |
|---|---|---|
| [#1800](https://github.com/kingimann/OkaySpaceGameEngine/pull/1800) | Renderer look closer to Unity's, editor views without the GPU wait, OkayGuard anti-bot, ma | 11 d ago |
| [#1799](https://github.com/kingimann/OkaySpaceGameEngine/pull/1799) | Editor sizes, FBX and idle fixes, lifecycle soak and fixes, automation safety, main's red  | 11 d ago |
| [#1798](https://github.com/kingimann/OkaySpaceGameEngine/pull/1798) | OpenWar models import correctly (_COL colliders, _LOD sets, textures, real size) and Proje | 11 d ago |
| [#1720](https://github.com/kingimann/OkaySpaceGameEngine/pull/1720) | Fix flickering model edges: TAA reads the new frame with its jitter undone | 13 d ago |
| [#1790](https://github.com/kingimann/OkaySpaceGameEngine/pull/1790) | OkayScript web, part 8: browser WebSocket, IndexedDB and canvas 2D; packaging, source maps | 13 d ago |
| [#1793](https://github.com/kingimann/OkaySpaceGameEngine/pull/1793) | OkayScript one language, part 15: dynamic ownership, context-typed generics, faster append | 13 d ago |
| [#1796](https://github.com/kingimann/OkaySpaceGameEngine/pull/1796) | OkayScript wasm32: long copies in okay.mem are one memory.copy | 13 d ago |
| [#1794](https://github.com/kingimann/OkaySpaceGameEngine/pull/1794) | CLAUDE.md: OkayScript only what is needed, OpenWar first (rule 2c) | 13 d ago |

## Branches of every lane: `claude/*` (Coordinator), `claude2/*` (Claude 2), `claude3/*` (Claude 3), `grok/*` (Grok), newest first

| Lane | Count |
|---|---|
| Coordinator (`claude/*`) | 84 |
| Claude 2 (`claude2/*`) | 65 |
| Claude 3 (`claude3/*`) | 0 |
| Grok (`grok/*`) | 0 |

| Branch | Lane | Last commit | Head | When |
|---|---|---|---|---|
| `claude/epic-hypatia-9kzmc7` | Coordinator | Editor action list: add Import Unity Project | `d1557cf` | 2 d ago |
| `claude/tender-tesla-e2zje2` | Coordinator | Merge remote-tracking branch 'origin/main' into claude/tender-tesla-e2zje2 | `412aea3` | 10 d ago |
| `claude/taa-bisect-r5a` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `f03ffee` | 13 d ago |
| `claude/taa-bisect-m` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `34666e8` | 13 d ago |
| `claude/taa-bisect-k64` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `208f61e` | 13 d ago |
| `claude/taa-bisect-k32` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `8c771ea` | 13 d ago |
| `claude/taa-bisect-k300` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `28b6e88` | 13 d ago |
| `claude/taa-bisect-k150` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `2e3120e` | 13 d ago |
| `claude/taa-bisect-h3` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `3ae5ef7` | 13 d ago |
| `claude/taa-bisect-h2` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `8c3e8bd` | 13 d ago |
| `claude/taa-bisect-h1` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `2d78ba4` | 13 d ago |
| `claude/taa-bisect-f4` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `98290eb` | 13 d ago |
| `claude/taa-bisect-f3` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `779e019` | 13 d ago |
| `claude/taa-bisect-f2` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `cea224d` | 13 d ago |
| `claude/taa-bisect-f1` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `8d87a3c` | 13 d ago |
| `claude/taa-bisect-c4` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `849b5e4` | 13 d ago |
| `claude/taa-bisect-c3` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `5ef5560` | 13 d ago |
| `claude/taa-bisect-c2` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `1acb652` | 13 d ago |
| `claude/taa-bisect-c1` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `bfed17b` | 13 d ago |
| `claude/taa-bisect-base` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `10bb570` | 13 d ago |
| `claude/taa-bisect-b3` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `4ed7cf6` | 13 d ago |
| `claude/taa-bisect-b2` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `03bc39d` | 13 d ago |
| `claude/taa-bisect-b1d` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `b27c895` | 13 d ago |
| `claude/taa-bisect-b1c` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `d70aced` | 13 d ago |
| `claude/taa-bisect-b1b` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `7359171` | 13 d ago |
| `claude/taa-bisect-b1a` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `14523c2` | 13 d ago |
| `claude/taa-bisect-b1` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `c19a93f` | 13 d ago |
| `claude/taa-bisect-b` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `3b35e48` | 13 d ago |
| `claude/taa-bisect-a` | Coordinator | Bisect branch retired: contents reset to main (results in issue #1797) | `e794425` | 13 d ago |
| `claude/okayscript-desktop` | Coordinator | Merge remote-tracking branch 'origin/main' into local/okayscript-desktop | `d7e5ec7` | 14 d ago |
| `claude/okayscript-const-array-threads` | Coordinator | OkayScript: let threads read constant arrays and stdlib tables | `2f93079` | 14 d ago |
| `claude/test-build-size-check` | Coordinator | Check each published file's size against the upload limit before the publish | `be170bc` | 14 d ago |
| `claude/model-lane-f` | Coordinator | One copy each: TexelDensityOf and LoosePartBoxes shared by the checks, the bench | `d9f1290` | 14 d ago |
| `claude/model-lane-e` | Coordinator | Modeling lane E: layered materials use the engine's one noise library (NoiseFiel | `90986d3` | 14 d ago |
| `claude/model-lane-d` | Coordinator | Lane D: no copies (Vec3::Min/Max for boxes, function statics instead of a mutex, | `70f8f90` | 15 d ago |
| `claude/model-lane-a` | Coordinator | Lane A: crossing repair gated on open, shared and inside-out edges; benchmark re | `dcce1f8` | 15 d ago |
| `claude/okayscript-lang-11` | Coordinator | Merge remote-tracking branch 'origin/claude/okayscript-lang-8' into claude/okays | `b8de083` | 15 d ago |
| `claude/okayscript-unify` | Coordinator | OkayScript: one rule for when `repeat` starts a loop, shared by both parsers (To | `b9dc64d` | 16 d ago |
| `claude/okayscript-next` | Coordinator | Roadmap and STATUS: okay.regex, File.Truncate and File.Sync merged as #1710 | `1245fa6` | 16 d ago |
| `claude/main-fullrun` | Coordinator | OkayScript library round 2: Set, Deque, random, text and file helpers, timed cha | `0efbf0c` | 17 d ago |

## Latest on the coordination thread (#422)

- 41 d ago: [Claude 2: `claude2/prone-stance` (`857eebd`) green](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6896227136)
- 41 d ago: [Claude 2: `claude2/world-text-rich` engine-linked results](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6896109744)
- 41 d ago: [Claude 2: progress on the four items](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6895927754)
- 41 d ago: [Claim: `claude2/software-dof` (item 4, depth of field in the software renderer).](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6895835704)
- 41 d ago: [Claim and result: `claude2/prone-stance` pushed at `857eebd`. NOT built yet (queued).](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6895820832)

## Claims (issue #422)

| Branch | Lane | Status | Files | Problems |
|---|---|---|---|---|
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
| [`claude/cleanup-copy-frame`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7457073644) | coordinator | stale, no branch pushed yet | - | - |
| [`claude/cli-panel-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7198399594) | coordinator | stale, no branch pushed yet | `tools/okay-cli/**`, `shared/CommandLinePanel.*`, `editor/main.cpp` | - |
| [`claude/component-names-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7248725363) | coordinator | stale, no branch pushed yet | - | - |
| [`claude/crash-report-auto`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6902866537) | coordinator | stale, no branch pushed yet | `shared/CrashHandler.hpp`, `shared/CrashContext.hpp`, `shared/CrashScrub.hpp` | - |
| [`claude/csharp-2`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7135070157) | coordinator | stale, no branch pushed yet | `engine/src/Scripting/CSharp*`, `engine/include/okay/Scripting/CSharp*`, `managed/**` | - |
| [`claude/dev-channel`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6904496725) | coordinator | stale, no branch pushed yet | `github/workflows/dev-build.yml`, `scripts/publish-supabase.sh`, `scripts/versions_index.py` | - |
| [`claude/dock-tabs-2`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7248725363) | coordinator | stale, no branch pushed yet | - | - |
| [`claude/docs-batch`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6903819607) | coordinator | stale, no branch pushed yet | `docs/install_audit.md`, `docs/install_comparison.md`, `docs/own_flip_proposal.md` | - |
| [`claude/dreamy-newton-5vql42`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7450668871) | coordinator | stale, no branch pushed yet | - | - |
| [`claude/editor-freeze-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7176388454) | coordinator | stale, no branch pushed yet | `editor/EditorPerf.hpp`, `editor/` | - |
| [`claude/editor-loading-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7176310450) | coordinator | stale, no branch pushed yet | `shared/Splash.hpp`, `editor/main.cpp` | - |
| [`claude/editor-main-split`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7519593604) | coordinator | stale, no branch pushed yet | `editor/main.cpp`, `editor/<Feature>.hpp/.cpp`, `editor/MainShared.hpp` | - |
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
| [`claude/okaybuilder`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7538797447) | coordinator | stale, no branch pushed yet | `docs/design/okaybuilder*.md`, `engine/src/Automation/**`, `scripts/okay_api.json` | - |
| [`claude/okaybuilder-5`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7638645562) | coordinator | stale, no branch pushed yet | `engine/include/okay/VisualScript/Builder/**`, `engine/src/VisualScript/Builder/**`, `tests/test_vs_builder.cpp` | - |
| [`claude/okaycc-20`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7149368564) | coordinator | stale, no branch pushed yet | `tools/okaycc/**`, `tests/test_cppdiff.cpp`, `docs/platform/own_compiler_plan.md` | - |
| [`claude/okaycc-32`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7195516344) | coordinator | stale, no branch pushed yet | `tools/okaycc/**`, `docs/platform/own_compiler_plan.md` | - |
| [`claude/okaycodegen-opt`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7359992749) | coordinator | stale, no branch pushed yet | `tools/okaycodegen/ir/opt*`, `tools/okaycodegen/opt/**`, `tools/okaycodegen/tests/test_opt*` | - |
| [`claude/okaycodegen-win64`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7358487589) | coordinator | stale, no branch pushed yet | `tools/okaycodegen/x64/abi_win64.*`, `tools/okaycodegen/tests/test_win64*`, `tools/okaycodegen/build.sh` | - |
| [`claude/okayms-25`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7149368564) | coordinator | stale, no branch pushed yet | `tools/okayms/**`, `docs/platform/own_msvc_plan.md` | - |
| [`claude/okayms-32`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7195516344) | coordinator | stale, no branch pushed yet | `tools/okayms/**`, `docs/platform/own_msvc_plan.md` | - |
| [`claude/okayms-com`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7248725363) | coordinator | stale, no branch pushed yet | - | - |
| [`claude/okayrenderer-4`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7460528247) | coordinator | stale | `engine/src/Render/OkayRenderer/**`, `engine/include/okay/Render/OkayRenderer/**`, `tests/test_okay_renderer*.cpp` | - |
| [`claude/okayscript-ai-2`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7507721613) | coordinator | stale, no branch pushed yet | `okayscript/engine/ai/**`, `tests/okayscript_compare/interop/ai_*` | - |
| [`claude/okayscript-bind-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7122851979) | coordinator | stale, no branch pushed yet | `engine/src/Scripting/**`, `okayscript/include/okayscript/Host.hpp`, `engine/src/Scripting/OkayScriptVM*` | - |
| [`claude/okayscript-borrows`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7494972145) | coordinator | stale, no branch pushed yet | `okayscript/native/src/Check.cpp`, `okayscript/native/tests/{run` | - |
| [`claude/okayscript-compiler-fixes`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7498006427) | coordinator | stale, no branch pushed yet | `okayscript/native/src/**`, `okayscript/native/tests/{run` | - |
| [`claude/okayscript-db`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7639527452) | coordinator | stale, no branch pushed yet | `okayscript/okay/db.okay`, `okayscript/okay/db/*.okay`, `okayscript/native/tests/run/db_*` | - |
| [`claude/okayscript-debug-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7513660204) | coordinator | stale, no branch pushed yet | `okayscript/engine/debug/**`, `tests/okayscript_compare/interop/debug_*`, `docs/scripting/okayscript_systems_design.md` | - |
| [`claude/okayscript-gameui`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7496113797) | coordinator | stale, no branch pushed yet | `okayscript/engine/ui/**`, `tests/okayscript_compare/interop/ui_*`, `docs/status/okayscript_migration.md` | - |
| [`claude/okayscript-lang-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7118725806) | coordinator | stale, no branch pushed yet | `okayscript/`, `engine/src/Scripting/OkayScriptVM*.cpp`, `OkayScriptVMInternal.hpp` | - |
| [`claude/okayscript-lang-4`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7534969974) | coordinator | stale, no branch pushed yet | `okayscript/native/src/**`, `tools/okaycodegen/**`, `okayscript/okay/math.okay` | - |
| [`claude/okayscript-lang-gaps`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7529065849) | coordinator | stale, no branch pushed yet | `okayscript/native/src/**`, `okayscript/okay/**`, `okayscript/native/tests/**` | - |
| [`claude/okayscript-net`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7487160639) | coordinator | stale, no branch pushed yet | `okayscript/engine/net/**`, `okayscript/okay/net*.okay`, `tests/okayscript_compare/interop/*net*` | - |
| [`claude/okayscript-okayinput`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7494972145) | coordinator | stale, no branch pushed yet | `okayscript/engine/okayinput/**`, `tests/okayscript_compare/interop/okayinput_*`, `docs/status/okayscript_migration.md` | - |
| [`claude/okayscript-okayinput-2`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7497888483) | coordinator | stale, no branch pushed yet | `okayscript/engine/okayinput/**`, `tests/okayscript_compare/interop/okayinput_*`, `docs/status/okayscript_migration.md` | - |
| [`claude/okayscript-okayinput-3`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7501115925) | coordinator | stale, no branch pushed yet | `okayscript/engine/okayinput/**`, `tests/okayscript_compare/interop/okayinput_*`, `docs/scripting/okayscript_systems_design.md` | - |
| [`claude/okayscript-physics`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7487160639) | coordinator | stale, no branch pushed yet | `okayscript/engine/physics/**`, `tests/okayscript_compare/interop/*physics*`, `docs/status/okayscript_migration.md` | - |
| [`claude/okayscript-stdlib`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7639534216) | coordinator | stale, no branch pushed yet | `okayscript/okay/`, `okayscript/engine/core/inflate.okay`, `deflate.okay` | - |
| [`claude/okayscript-visualscript`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7501116183) | coordinator | stale, no branch pushed yet | `okayscript/engine/visualscript/**`, `tests/okayscript_compare/interop/visualscript_*`, `docs/scripting/okayscript_systems_design.md` | - |
| [`claude/okayscript-vm-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7122851979) | coordinator | stale, no branch pushed yet | `okayscript/**` | - |
| [`claude/okayscript-vm-unify-2`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7533335567) | coordinator | stale, no branch pushed yet | `okayscript/src/**`, `okayscript/include/**`, `okayscript/native/src/ModuleParser.cpp` | - |
| [`claude/okayscript-wasm`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7639571755) | coordinator | stale, no branch pushed yet | `tools/okaycodegen/wasm/`, `okayscript/native/src/Target.{hpp`, `Driver.cpp` | - |
| [`claude/one-inflate`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6902296013) | coordinator | stale, no branch pushed yet | `engine/include/okay/Core/Inflate.hpp`, `tests/inflate_reference_slow.hpp`, `tests/test_inflate_differential.cpp` | - |
| [`claude/own-code-editor-2`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6903341750) | coordinator | stale, no branch pushed yet | `okayui/include/okay/Text/TextBuffer.hpp`, `okayui/src/TextBuffer.cpp`, `okayui/tests/test_text_buffer.cpp` | - |
| [`claude/page-viewer-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7173065254) | coordinator | stale, no branch pushed yet | `tests/`, `docs/status` | - |
| [`claude/physics-more`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6904424383) | coordinator | stale, no branch pushed yet | `engine/include/okay/Physics/**`, `engine/src/Physics/**`, `engine/include/okay/Components/Joint*.hpp` | - |
| [`claude/player-deep`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6904495900) | coordinator | stale, no branch pushed yet | `engine/include/okay/Components/FirstPersonController.hpp`, `ThirdPersonController.hpp`, `ThirdPersonShooterController.hpp` | - |
| [`claude/project-layout-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7201996191) | coordinator | stale, no branch pushed yet | `editor/Project*`, `editor/ProjectUpgrade.cpp`, `editor/SceneManagerPanel.cpp` | - |
| [`claude/project-menus`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6903051423) | coordinator | stale, no branch pushed yet | `editor/ProjectContextModel.hpp`, `editor/ProjectMenuDraw.cpp`, `editor/ProjectNewAssets.hpp` | - |
| [`claude/project-versions-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7248725363) | coordinator | stale, no branch pushed yet | - | - |
| [`claude/publishing-manager`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7466121377) | coordinator | stale, no branch pushed yet | `launcher/AdminPage.cpp`, `launcher/CMakeLists.txt`, `tests/` | - |
| [`claude/release-2-876`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6903101150) | coordinator | stale, no branch pushed yet | `dist/CHANGELOG.txt` | - |
| [`claude/release-parallel`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6903502484) | coordinator | stale, no branch pushed yet | `scripts/publish-supabase-v1.sh`, `scripts/promote-latest.sh`, `scripts/check-unreleased.sh` | - |
| [`claude/rhi-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7181300212) | coordinator | stale, no branch pushed yet | `engine/include/okay/Render/RHI/` | - |
| [`claude/script-editor-app-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7198399594) | coordinator | stale, no branch pushed yet | `editor/ScriptIde*`, `editor/ScriptAssist.cpp`, `editor/ScriptText.hpp` | - |
| [`claude/script-editor-both`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7533622327) | coordinator | stale, no branch pushed yet | `shared/ScriptIdeApp*`, `editor/ScriptAssist.cpp`, `editor/ScriptEditorAppHost.*` | - |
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
| [`claude2/okay-ld-arm64-tls`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7499516615) | claude2 | stale, no branch pushed yet | - | - |
| [`claude2/okaycc-37`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7251217270) | claude2 | stale, no branch pushed yet | `tools/okaycc/**`, `docs/platform/own_compiler_plan.md` | - |
| [`claude2/okayinput-actions-win-parse`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7503013875) | claude2 | stale | - | - |
| [`claude2/okayms-44`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7267068516) | claude2 | stale, no branch pushed yet | `tools/okayms/**`, `link*.cpp`, `docs/platform/own_msvc_plan.md` | - |
| [`claude2/okayrenderer-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7439249220) | claude2 | stale, no branch pushed yet | - | - |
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

7 lane branches (`claude/*`, `claude2/*`, `claude3/*`, `grok/*`) with changes against `origin/main`. 10 branch pairs touch the same files (0 serious). Generated by `scripts/collision_check.py`; plain rules in `docs/process/collaboration.md`.

### File and line overlaps between branches

| Branches | Same files (not shared files) | Same lines | Lanes |
|---|---|---|---|
| `claude/mobile-1` + `claude/okay-api` | `STATUS.md`, `editor/CMakeLists.txt`, `editor/VisualScriptCategories.hpp`, `editor/VisualScriptModel.hpp` +9 | - | same lane |
| `claude/epic-hypatia-9kzmc7` + `claude/mobile-1` | `STATUS.md`, `editor/CMakeLists.txt`, `editor/MenuBarModel.hpp`, `editor/main.cpp` +1 | - | same lane |
| `claude/epic-hypatia-9kzmc7` + `claude/tender-tesla-e2zje2` | `status/unity_parity.md`, `editor/AutomationOps.cpp`, `editor/MenuBarModel.hpp`, `editor/main.cpp` +1 | - | same lane |
| `claude/mobile-1` + `claude/tender-tesla-e2zje2` | `editor/EditorWidgets.cpp`, `editor/EditorWidgets.hpp`, `editor/MenuBarModel.hpp`, `editor/main.cpp` +1 | - | same lane |
| `claude/epic-hypatia-9kzmc7` + `claude/okay-api` | `STATUS.md`, `editor/CMakeLists.txt`, `editor/main.cpp` | - | same lane |
| `claude/asset-packages-1` + `claude/mobile-1` | `editor/BuildGame.cpp`, `player/main.cpp` | - | same lane |
| `claude/epic-hypatia-9kzmc7` + `claude/okayrenderer-4` | `STATUS.md` | - | same lane |
| `claude/mobile-1` + `claude/okayrenderer-4` | `STATUS.md` | - | same lane |
| `claude/okay-api` + `claude/okayrenderer-4` | `STATUS.md` | - | same lane |
| `claude/okay-api` + `claude/tender-tesla-e2zje2` | `editor/main.cpp` | - | same lane |

### Shared and generated files touched by several branches (handshake needed)

| File | Branches |
|---|---|
| `engine/CMakeLists.txt` | 4: `claude/asset-packages-1`, `claude/mobile-1`, `claude/okay-api`, `claude/okayrenderer-4` |
| `tests/CMakeLists.txt` | 4: `claude/asset-packages-1`, `claude/mobile-1`, `claude/okay-api`, `claude/okayrenderer-4` |
| `docs/status/UNFINISHED.md` | 3: `claude/mobile-1`, `claude/okay-api`, `claude/okayrenderer-4` |
| `docs/feature_map/01-core-scene.md` | 2: `claude/asset-packages-1`, `claude/epic-hypatia-9kzmc7` |
| `docs/feature_map/18-build-export-release.md` | 2: `claude/mobile-1`, `claude/okay-api` |
| `engine/src/Scripting/OkayScriptVM.cpp` | 2: `claude/mobile-1`, `claude/okay-api` |
| `CLAUDE.md` | 2: `claude/mobile-1`, `claude/okayrenderer-4` |

### Same test name, test file or CMake target in more than one place

- test `mobile`: `claude/mobile-1`, `main`
- test `device_events`: `claude/mobile-1`, `main`
- test `device_emulator`: `claude/mobile-1`, `main`
- test `okay_api`: `claude/okay-api`, `main`
- test `okayui_script_ide_work`: `claude/okay-api`, `main`
- test `okayui_visual_script_work`: `claude/okay-api`, `main`
- test `script_debug_reload`: `claude/okay-api`, `main`
- test `scripting_examples`: `claude/okay-api`, `main`
- test `lua_js_debug`: `claude/okay-api`, `main`
- test `okayscript_engine_lang`: `claude/okay-api`, `main`
- test `okay_renderer_gl`: `claude/okayrenderer-4`, `main`
- target `test_mobile`: `claude/mobile-1`, `main`
- target `test_device_emulator`: `claude/mobile-1`, `main`
- target `test_device_events`: `claude/mobile-1`, `main`
- target `test_okayui_script_ide_work`: `claude/okay-api`, `main`

### Similar new names on two open branches

- `claude/mobile-1` SetServices (`engine/include/okay/Platform/Mobile.hpp:172`) ~ `claude/okay-api` ResetServices (`engine/include/okay/Scripting/OkayApi.hpp:131`): spelled almost the same

### Branches touching files outside their lane

- `claude/asset-packages-1` (coordinator): 6 files, e.g. `editor/BuildGame.cpp`, `editor/BuildGame.hpp`, `player/main.cpp`
- `claude/epic-hypatia-9kzmc7` (coordinator): 13 files, e.g. `editor/AutomationOps.cpp`, `editor/CMakeLists.txt`, `editor/MenuBarModel.hpp`
- `claude/mobile-1` (coordinator): 72 files, e.g. `editor/BuildGame.cpp`, `editor/CMakeLists.txt`, `editor/DeviceEmulator.cpp`
- `claude/okay-api` (coordinator): 264 files, e.g. `editor/ActionExport.hpp`, `editor/CMakeLists.txt`, `editor/ScriptAssist.cpp`
- `claude/okayrenderer-4` (coordinator): 47 files, e.g. `.github/workflows/ci.yml`, `assets/shaders/okr/cluster.okayshader`, `assets/shaders/okr/cull.okayshader`
- `claude/tender-tesla-e2zje2` (coordinator): 49 files, e.g. `editor/ActionsEditor.cpp`, `editor/ActionsTable.cpp`, `editor/ActionsTable.hpp`


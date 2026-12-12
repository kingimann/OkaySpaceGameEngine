# Live work board

Generated 2026-12-12 11:10 UTC by `scripts/work_board.py` (a scheduled workflow rewrites this about every 10 minutes). Rule 6 (`CLAUDE.md`): a PR merges only when every CI job is finished and green.

Hand-written parts (agents, owner decisions): [docs/status/work_board.md](https://github.com/kingimann/OkaySpaceGameEngine/blob/main/docs/status/work_board.md).

## Open pull requests (5)

| PR | Title | State | CI | Updated |
|---|---|---|---|---|
| [#1720](https://github.com/kingimann/OkaySpaceGameEngine/pull/1720) | Fix flickering model edges: TAA reads the new frame with its jitter undone | red | 47 green, 1 running, 0 queued, 1 red (windows) | 1 h ago |
| [#1749](https://github.com/kingimann/OkaySpaceGameEngine/pull/1749) | OkayScript web back end: router, threaded server, forms, cookies, sessions, auth, rate lim | waiting | 20 green, 3 running, 1 queued, 0 red | 15 min ago |
| [#1750](https://github.com/kingimann/OkaySpaceGameEngine/pull/1750) | OkayScript standard library: audit; compression, ZIP/tar, images, audio, PDF, e-mail, date | waiting | 19 green, 0 running, 5 queued, 0 red | 8 min ago |
| [#1771](https://github.com/kingimann/OkaySpaceGameEngine/pull/1771) | OkayScript wasm32 on servers: Supabase Edge Functions (Deno) with sockets, DNS, TLS, Web C | waiting | 19 green, 0 running, 6 queued, 0 red | 7 min ago |
| [#1772](https://github.com/kingimann/OkaySpaceGameEngine/pull/1772) | OkayScript scripts: okay.os, format marks, string appends, 24 okay.text functions, text sl | waiting | 21 green, 2 running, 1 queued, 0 red | 21 min ago |

## Recently merged

| PR | Title | Merged |
|---|---|---|
| [#1770](https://github.com/kingimann/OkaySpaceGameEngine/pull/1770) | OkayScript scripts: s[i] gives the byte, s.Hash(), m[k] += v on a missing key, and tuples, | 26 min ago |
| [#1758](https://github.com/kingimann/OkaySpaceGameEngine/pull/1758) | okay.db.postgres: SCRAM-SHA-256, TLS and Unix-socket peer sign-in (after #1752 and #1757) | 32 min ago |
| [#1761](https://github.com/kingimann/OkaySpaceGameEngine/pull/1761) | OkayScript diagnostics: several syntax errors per function, keyword suggestions, two new w | 37 min ago |
| [#1769](https://github.com/kingimann/OkaySpaceGameEngine/pull/1769) | okay.net on Windows: start Winsock before a name lookup (fixes thread_stdlib_shared on rea | 56 min ago |
| [#1768](https://github.com/kingimann/OkaySpaceGameEngine/pull/1768) | OkayScript: maps and text behave the same in scripts and compiled programs (text keys, m[k | 1 h ago |
| [#1753](https://github.com/kingimann/OkaySpaceGameEngine/pull/1753) | OkayScript in the browser: --target wasm32, JavaScript interop, SIMD, threads, okay.web an | 1 h ago |
| [#1767](https://github.com/kingimann/OkaySpaceGameEngine/pull/1767) | OkayScript: stripped programs run; okay.process.Start passes the current environment | 2 h ago |
| [#1766](https://github.com/kingimann/OkaySpaceGameEngine/pull/1766) | OkayRenderer: level of detail by screen size, smooth detail changes, a far-detail setting, | 2 h ago |

## Branches of every lane: `claude/*` (Coordinator), `claude2/*` (Claude 2), `claude3/*` (Claude 3), `grok/*` (Grok), newest first

| Lane | Count |
|---|---|
| Coordinator (`claude/*`) | 61 |
| Claude 2 (`claude2/*`) | 65 |
| Claude 3 (`claude3/*`) | 0 |
| Grok (`grok/*`) | 0 |

| Branch | Lane | Last commit | Head | When |
|---|---|---|---|---|
| `claude/okayscript-wasm` | Coordinator | wasm32: counts after main's #1761, #1768, #1769 (646 of 678 programs) | `db1d4cf` | 11 min ago |
| `claude/okayscript-stdlib` | Coordinator | Merge origin/main (#1758, #1761, #1769, #1770) | `2f82a0e` | 19 min ago |
| `claude/okayscript-web` | Coordinator | Merge origin/main (after #1758, #1761, #1770) | `d19ea22` | 19 min ago |
| `claude/okayscript-unify-8` | Coordinator | Merge origin/main (after #1770) | `2dbbf26` | 26 min ago |
| `claude/project-thread-t1i86w` | Coordinator | okay_renderer: print what the instancing frame's device draws are made of, befor | `16f7ea5` | 1 h ago |
| `claude/okayscript-desktop` | Coordinator | Merge remote-tracking branch 'origin/main' into local/okayscript-desktop | `d7e5ec7` | 3 h ago |
| `claude/okayscript-const-array-threads` | Coordinator | OkayScript: let threads read constant arrays and stdlib tables | `2f93079` | 11 h ago |
| `claude/test-build-size-check` | Coordinator | Check each published file's size against the upload limit before the publish | `be170bc` | 11 h ago |
| `claude/model-lane-f` | Coordinator | One copy each: TexelDensityOf and LoosePartBoxes shared by the checks, the bench | `d9f1290` | 17 h ago |
| `claude/model-lane-e` | Coordinator | Modeling lane E: layered materials use the engine's one noise library (NoiseFiel | `90986d3` | 18 h ago |
| `claude/model-lane-d` | Coordinator | Lane D: no copies (Vec3::Min/Max for boxes, function statics instead of a mutex, | `70f8f90` | 22 h ago |
| `claude/model-lane-a` | Coordinator | Lane A: crossing repair gated on open, shared and inside-out edges; benchmark re | `dcce1f8` | 23 h ago |
| `claude/okayscript-lang-11` | Coordinator | Merge remote-tracking branch 'origin/claude/okayscript-lang-8' into claude/okays | `b8de083` | 1 d ago |
| `claude/okayscript-unify` | Coordinator | OkayScript: one rule for when `repeat` starts a loop, shared by both parsers (To | `b9dc64d` | 2 d ago |
| `claude/okayscript-next` | Coordinator | Roadmap and STATUS: okay.regex, File.Truncate and File.Sync merged as #1710 | `1245fa6` | 2 d ago |
| `claude/main-fullrun` | Coordinator | OkayScript library round 2: Set, Deque, random, text and file helpers, timed cha | `0efbf0c` | 2 d ago |
| `claude/okayrenderer-d3d12` | Coordinator | OkayRenderer on Direct3D 12 (WARP): clear the whole shadow atlas, show the not-r | `b28e0eb` | 3 d ago |
| `claude2/editor-ui-22` | Claude 2 | Editor UI round 22 (WIP): Project panel in a narrow or short dock | `0b0419a` | 3 d ago |
| `claude2/editor-ui-21` | Claude 2 | Docs: keep main's generated docs/try_it.md (rebuilt on main by regen-docs.yml) | `cd46192` | 3 d ago |
| `claude/okayscript-stdlib-grow` | Coordinator | Merge origin/main into claude/okayscript-stdlib-grow | `27285d4` | 3 d ago |
| `claude/okayscript-tools-test-doc` | Coordinator | Merge origin/main into claude/okayscript-tools-test-doc | `8148f29` | 3 d ago |
| `claude/okayscript-vm-unify-1` | Coordinator | LANGUAGE_COMPLETENESS: work order step 2 state | `62db5c9` | 3 d ago |
| `claude2/editor-ui-20` | Claude 2 | Editor UI round 20: long form labels show whole, a top bar that fits a small win | `610e18e` | 3 d ago |
| `claude2/editor-ui-19` | Claude 2 | Editor UI round 19: last forms in the one look, Loot table and toolbars fit a sm | `5896769` | 3 d ago |
| `claude2/editor-ui-18` | Claude 2 | Merge branch 'claude2/editor-ui-17' of https://github.com/kingimann/OkaySpaceGam | `32940d4` | 3 d ago |
| `claude2/editor-ui-7` | Claude 2 | Merge branch 'main' of https://github.com/kingimann/OkaySpaceGameEngine into cla | `7790fac` | 3 d ago |
| `claude/okayrenderer-water` | Coordinator | Water: the underwater pass makes the frame opaque where water is in front (the w | `28e1132` | 3 d ago |
| `claude/okayguard-windows-fix` | Coordinator | STATUS: OkayGuard Windows fixes | `67c0ff1` | 3 d ago |
| `claude/okayrenderer-shadows` | Coordinator | okay_renderer_gl: two counting steps and the contact step run with the shadow ca | `46d877f` | 3 d ago |
| `claude2/editor-ui-16` | Claude 2 | Editor UI round 16: docs (audit batch 16, items 62-65, open 66; try_it/editor-ui | `a947f51` | 4 d ago |
| `claude/okayrenderer-upscale` | Coordinator | Merge remote-tracking branch 'origin/main' into local/okr-upscale | `835e196` | 4 d ago |
| `claude/okayrenderer-post` | Coordinator | Merge origin/main into local/okr-post | `f4b6262` | 4 d ago |
| `claude2/editor-ui-15` | Claude 2 | Editor UI round 15: docs (audit batch 15, items 58-61 and 8; try_it/editor-ui-15 | `06a496b` | 4 d ago |
| `claude2/editor-ui-14` | Claude 2 | Editor UI round 14: docs (audit batch 14, items 55-57; try_it/editor-ui-14.md; c | `4372c5d` | 4 d ago |
| `claude2/okayinput-actions-win-parse` | Claude 2 | OkayInput: GText inline in ActionSet.hpp | `bcc9c59` | 4 d ago |
| `claude2/editor-ui-13` | Claude 2 | Editor UI round 13: docs (audit batch 13, items 48-54; try_it/editor-ui-13.md; c | `0cf592b` | 4 d ago |
| `claude/okayrenderer-7mix` | Coordinator | OkayRenderer: everything at once (the courtyard test and showcase), and five fix | `6c4fbd0` | 4 d ago |
| `claude2/editor-ui-12` | Claude 2 | Editor UI round 12: docs (audit batch 12, items 44-47; try_it/editor-ui-12.md; c | `175e961` | 4 d ago |
| `claude2/arm64-compare-fixes` | Claude 2 | Fix the two linux-arm64 compare failures (physics collide, pad remap) | `3537058` | 4 d ago |
| `claude2/editor-ui-11` | Claude 2 | Editor UI round 11: leave docs/try_it.md to main's regen (generated) | `0cbbe3d` | 4 d ago |

## Latest on the coordination thread (#422)

- 26 d ago: [Claude 2: `claude2/prone-stance` (`857eebd`) green](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6896227136)
- 26 d ago: [Claude 2: `claude2/world-text-rich` engine-linked results](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6896109744)
- 26 d ago: [Claude 2: progress on the four items](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6895927754)
- 26 d ago: [Claim: `claude2/software-dof` (item 4, depth of field in the software renderer).](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6895835704)
- 26 d ago: [Claim and result: `claude2/prone-stance` pushed at `857eebd`. NOT built yet (queued).](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-6895820832)

## Claims (issue #422)

| Branch | Lane | Status | Files | Problems |
|---|---|---|---|---|
| [`claude/okaybuilder-5`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7638645562) | coordinator | active, no branch pushed yet | `engine/include/okay/VisualScript/Builder/**`, `engine/src/VisualScript/Builder/**`, `tests/test_vs_builder.cpp` | missing Try-it; engine/include/okay/VisualScript/Builder/** is in the claude2 lane (needs 'Agree: claude/okaybuilder-5' from Claude 2); engi |
| [`claude/okayscript-db`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7639527452) | coordinator | active, no branch pushed yet | `okayscript/okay/db.okay`, `okayscript/okay/db/*.okay`, `okayscript/native/tests/run/db_*` | docs/design/okayscript_db.md is in the claude2 lane (needs 'Agree: claude/okayscript-db' from Claude 2); docs/wiki/okayscript/Databases.md i |
| [`claude/okayscript-stdlib`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7639534216) | coordinator | active | `okayscript/okay/`, `okayscript/engine/core/inflate.okay`, `deflate.okay` | docs/design/okayscript_stdlib.md is in the claude2 lane (needs 'Agree: claude/okayscript-stdlib' from Claude 2); docs/wiki/okayscript/Standa |
| [`claude/okayscript-wasm`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7639571755) | coordinator | active | `tools/okaycodegen/wasm/`, `okayscript/native/src/Target.{hpp`, `Driver.cpp` | tools/okaycodegen/wasm/ is in the claude2 lane (needs 'Agree: claude/okayscript-wasm' from Claude 2); docs/design/okayscript_wasm.md is in t |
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
| [`claude/okayscript-visualscript`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7501116183) | coordinator | stale, no branch pushed yet | `okayscript/engine/visualscript/**`, `tests/okayscript_compare/interop/visualscript_*`, `docs/scripting/okayscript_systems_design.md` | - |
| [`claude/okayscript-vm-1`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7122851979) | coordinator | stale, no branch pushed yet | `okayscript/**` | - |
| [`claude/okayscript-vm-unify-2`](https://github.com/kingimann/OkaySpaceGameEngine/issues/422#issuecomment-7533335567) | coordinator | stale, no branch pushed yet | `okayscript/src/**`, `okayscript/include/**`, `okayscript/native/src/ModuleParser.cpp` | - |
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

32 lane branches (`claude/*`, `claude2/*`, `claude3/*`, `grok/*`) with changes against `origin/main`. 263 branch pairs touch the same files (52 serious). Generated by `scripts/collision_check.py`; plain rules in `docs/process/collaboration.md`.

### File and line overlaps between branches

| Branches | Same files (not shared files) | Same lines | Lanes |
|---|---|---|---|
| `claude/okay-api` + `claude/okayscript-lang-11` | `scripting/okayscript_bytecode.md`, `Scripting/OkayScriptVM_Alias.cpp`, `cli/main.cpp`, `okayscript/Ast.hpp` +14 | `cli/main.cpp` 20-20 (approx); `okayscript/Runtime.hpp` 448-448 (approx); `detail/Runtime.ipp` 584-584 (approx) | same lane |
| `claude/okayscript-lang-11` + `claude/okayscript-unify-8` | `scripting/okayscript_systems_design.md`, `okayscript/Language-Development-Roadmap.md`, `okayscript/Language-Reference.md`, `okayscript/Scripts-and-Programs.md` +5 | `okayscript/Scripts-and-Programs.md` 138-138 (approx); `okayscript/LANGUAGE_COMPLETENESS.md` 295-295 (approx); `src/Parser.cpp` 8-8 (approx) | same lane |
| `claude/okayscript-tools-test-doc` + `claude/okayscript-vm-unify-1` | `STATUS.md`, `okayscript/Language-Development-Roadmap.md`, `okayscript/LANGUAGE_COMPLETENESS.md`, `native/build.sh` | `STATUS.md` 105-105; `native/build.sh` 15-15 | same lane |
| `claude/okay-api` + `claude/okayscript-unify-8` | `okayscript/CoreBuiltins.hpp`, `detail/Support.hpp`, `detail/Vm.ipp`, `src/Parser.cpp` | `src/Parser.cpp` 987-987 (approx) | same lane |
| `claude/mobile-1` + `claude2/editor-ui-7` | `editor/main.cpp` | `editor/main.cpp` 13468-13468 (approx) | CROSS-LANE |
| `claude/okay-api` + `claude2/editor-ui-18` | `editor/ScriptAssist.cpp`, `editor/ScriptEditorAppHost.cpp`, `editor/main.cpp`, `golden/script_ide_app_find_bar.png` +8 | - | CROSS-LANE |
| `claude/okay-api` + `claude2/editor-ui-19` | `editor/ScriptAssist.cpp`, `editor/ScriptEditorAppHost.cpp`, `editor/main.cpp`, `golden/script_ide_app_find_bar.png` +8 | - | CROSS-LANE |
| `claude/okay-api` + `claude2/editor-ui-20` | `editor/ScriptAssist.cpp`, `editor/ScriptEditorAppHost.cpp`, `editor/main.cpp`, `golden/script_ide_app_find_bar.png` +8 | - | CROSS-LANE |
| `claude/okay-api` + `claude2/editor-ui-21` | `editor/ScriptAssist.cpp`, `editor/ScriptEditorAppHost.cpp`, `editor/main.cpp`, `golden/script_ide_app_find_bar.png` +8 | - | CROSS-LANE |
| `claude/okay-api` + `claude2/editor-ui-22` | `editor/ScriptAssist.cpp`, `editor/ScriptEditorAppHost.cpp`, `editor/main.cpp`, `golden/script_ide_app_find_bar.png` +8 | - | CROSS-LANE |
| `claude/mobile-1` + `claude2/editor-ui-18` | `editor/DeviceEmulator.cpp`, `editor/DeviceEmulator.hpp`, `editor/EditorWidgets.cpp`, `editor/EditorWidgets.hpp` +2 | - | CROSS-LANE |
| `claude/mobile-1` + `claude2/editor-ui-19` | `editor/DeviceEmulator.cpp`, `editor/DeviceEmulator.hpp`, `editor/EditorWidgets.cpp`, `editor/EditorWidgets.hpp` +2 | - | CROSS-LANE |

... and 251 more pairs (run the script for all).

### Shared and generated files touched by several branches (handshake needed)

| File | Branches |
|---|---|
| `engine/CMakeLists.txt` | 10: `claude/asset-packages-1`, `claude/mobile-1`, `claude/model-lane-a`, `claude/model-lane-d`, `claude/model-lane-e` ... |
| `tests/CMakeLists.txt` | 9: `claude/asset-packages-1`, `claude/mobile-1`, `claude/model-lane-a`, `claude/model-lane-d`, `claude/model-lane-e` ... |
| `docs/status/UNFINISHED.md` | 6: `claude/mobile-1`, `claude/okay-api`, `claude/okayrenderer-4`, `claude/okayrenderer-d3d12`, `claude/okayrenderer-shadows` ... |
| `engine/src/Scene/SceneSerializer.cpp` | 5: `claude/model-lane-e`, `claude/model-lane-f`, `claude/okay-api`, `claude/okayrenderer-shadows`, `claude/okayrenderer-water` |
| `docs/feature_map/01-core-scene.md` | 3: `claude/asset-packages-1`, `claude/okayrenderer-shadows`, `claude/okayrenderer-water` |
| `docs/feature_map/18-build-export-release.md` | 2: `claude/mobile-1`, `claude/okay-api` |
| `engine/src/Scripting/OkayScriptVM.cpp` | 2: `claude/mobile-1`, `claude/okay-api` |
| `CLAUDE.md` | 2: `claude/mobile-1`, `claude/okayrenderer-4` |
| `docs/feature_map/13-scripting.md` | 2: `claude/okay-api`, `claude/okayscript-wasm` |

### Same test name, test file or CMake target in more than one place

- test `mobile`: `claude/mobile-1`, `main`
- test `device_emulator`: `claude/mobile-1`, `main`
- test `device_events`: `claude/mobile-1`, `main`
- test `model_boolean`: `claude/model-lane-a`, `claude/model-lane-e`, `claude/model-lane-f`, `main`
- test `model_volume`: `claude/model-lane-a`, `claude/model-lane-e`, `claude/model-lane-f`, `main`
- test `model_rig`: `claude/model-lane-d`, `claude/model-lane-e`, `claude/model-lane-f`, `main`
- test `model_morph`: `claude/model-lane-d`, `claude/model-lane-e`, `claude/model-lane-f`, `main`
- test `model_curves`: `claude/model-lane-e`, `claude/model-lane-f`, `main`
- test `model_constraints`: `claude/model-lane-e`, `claude/model-lane-f`, `main`
- test `model_material`: `claude/model-lane-e`, `main`
- test `model_inspect`: `claude/model-lane-f`, `main`
- test `okayscript_engine_lang`: `claude/okay-api`, `main`
- test `okay_api`: `claude/okay-api`, `main`
- test `okayui_script_ide_work`: `claude/okay-api`, `main`
- test `script_debug_reload`: `claude/okay-api`, `main`

### Similar new names on two open branches

- `claude/mobile-1` SetServices (`engine/include/okay/Platform/Mobile.hpp:172`) ~ `claude/okay-api` ResetServices (`engine/include/okay/Scripting/OkayApi.hpp:131`): spelled almost the same
- `claude/mobile-1` DevEmuToolbar (`editor/DeviceEmulator.hpp:38`) ~ `claude2/editor-ui-18` DevEmuToolbar (`editor/DeviceEmulator.cpp:1052`): same name
- `claude/mobile-1` SameLineIfFits (`editor/EditorWidgets.cpp:430`) ~ `claude2/editor-ui-18` SameLineIfFits (`okayui/screens/OkayUIEditorPanels.cpp:709`): same name
- `claude/mobile-1` DevEmuToolbar (`editor/DeviceEmulator.hpp:38`) ~ `claude2/editor-ui-19` DevEmuToolbar (`editor/DeviceEmulator.cpp:1053`): same name
- `claude/mobile-1` SameLineIfFits (`editor/EditorWidgets.hpp:43`) ~ `claude2/editor-ui-19` SameLineIfFits (`editor/EditorWidgets.cpp:477`): same name
- `claude/mobile-1` DevEmuToolbar (`editor/DeviceEmulator.hpp:38`) ~ `claude2/editor-ui-20` DevEmuToolbar (`editor/DeviceEmulator.cpp:1053`): same name
- `claude/mobile-1` SameLineIfFits (`editor/EditorWidgets.hpp:43`) ~ `claude2/editor-ui-20` SameLineIfFits (`editor/EditorWidgets.cpp:478`): same name
- `claude/mobile-1` DevEmuToolbar (`editor/DeviceEmulator.hpp:38`) ~ `claude2/editor-ui-21` DevEmuToolbar (`editor/DeviceEmulator.cpp:1053`): same name
- `claude/mobile-1` SameLineIfFits (`editor/EditorWidgets.hpp:43`) ~ `claude2/editor-ui-21` SameLineIfFits (`editor/EditorWidgets.cpp:481`): same name
- `claude/mobile-1` DevEmuToolbar (`editor/DeviceEmulator.hpp:38`) ~ `claude2/editor-ui-22` DevEmuToolbar (`editor/DeviceEmulator.cpp:1053`): same name
- `claude/mobile-1` SameLineIfFits (`editor/EditorWidgets.hpp:43`) ~ `claude2/editor-ui-22` SameLineIfFits (`editor/EditorWidgets.cpp:481`): same name
- `claude/okay-api` ValueText (`engine/include/okay/Scripting/ScriptDebug.hpp:198`) ~ `claude/okayscript-next` ValueText (`okayscript/native/src/DeclText.cpp:8`): same name
- `claude/okay-api` ReadText (`tests/test_scripting_examples.cpp:123`) ~ `claude/okayscript-tools-test-doc` ReadText (`okayscript/native/src/Test.cpp:58`): same name
- `claude/okayscript-stdlib-grow` WholeText (`okayscript/native/tests/interop/strtod_prefix.cpp:149`) ~ `claude/okayscript-tools-test-doc` WholeText (`okayscript/native/src/Doc.cpp:75`): same name

### Branches changing files that another branch's open claim covers

- `claude/mobile-1` changes `STATUS.md` covered by the claim of `claude/okayscript-wasm` (same lane)
- `claude/model-lane-a` changes `STATUS.md` covered by the claim of `claude/okayscript-wasm` (same lane)
- `claude/model-lane-d` changes `STATUS.md` covered by the claim of `claude/okayscript-wasm` (same lane)
- `claude/model-lane-e` changes `STATUS.md` covered by the claim of `claude/okayscript-wasm` (same lane)
- `claude/model-lane-f` changes `STATUS.md` covered by the claim of `claude/okayscript-wasm` (same lane)
- `claude/okay-api` changes `STATUS.md` covered by the claim of `claude/okayscript-wasm` (same lane)
- `claude/okayguard-windows-fix` changes `STATUS.md` covered by the claim of `claude/okayscript-wasm` (same lane)
- `claude/okayrenderer-4` changes `STATUS.md` covered by the claim of `claude/okayscript-wasm` (same lane)
- `claude/okayrenderer-d3d12` changes `STATUS.md` covered by the claim of `claude/okayscript-wasm` (same lane)
- `claude/okayrenderer-shadows` changes `STATUS.md` covered by the claim of `claude/okayscript-wasm` (same lane)
- `claude/okayrenderer-water` changes `STATUS.md` covered by the claim of `claude/okayscript-wasm` (same lane)
- `claude/okayscript-lang-11` changes `okayscript/LANGUAGE_COMPLETENESS.md` covered by the claim of `claude/okayscript-stdlib` (same lane)
- `claude/okayscript-next` changes `STATUS.md` covered by the claim of `claude/okayscript-wasm` (same lane)
- `claude/okayscript-stdlib` changes `STATUS.md` covered by the claim of `claude/okayscript-wasm` (same lane)
- `claude/okayscript-stdlib-grow` changes `okayscript/Standard-Library-Reference.md`, `okayscript/LANGUAGE_COMPLETENESS.md` covered by the claim of `claude/okayscript-stdlib` (same lane)

### Branches touching files outside their lane

- `claude/asset-packages-1` (coordinator): 6 files, e.g. `editor/BuildGame.cpp`, `editor/BuildGame.hpp`, `player/main.cpp`
- `claude/mobile-1` (coordinator): 72 files, e.g. `editor/BuildGame.cpp`, `editor/CMakeLists.txt`, `editor/DeviceEmulator.cpp`
- `claude/model-lane-a` (coordinator): 29 files, e.g. `editor/AutomationModelGeometry.cpp`, `editor/AutomationModelInspect.cpp`, `editor/AutomationModelKit.hpp`
- `claude/model-lane-d` (coordinator): 20 files, e.g. `editor/AutomationModelOrganic.cpp`, `engine/include/okay/Components/SkinnedMesh.hpp`, `engine/include/okay/Modeling/Guided.hpp`
- `claude/model-lane-e` (coordinator): 78 files, e.g. `editor/AutomationEditor.hpp`, `editor/AutomationModelCurves.cpp`, `editor/AutomationModelGeometry.cpp`
- `claude/model-lane-f` (coordinator): 80 files, e.g. `editor/AutomationEditor.hpp`, `editor/AutomationModelBuild.cpp`, `editor/AutomationModelCurves.cpp`
- `claude/okay-api` (coordinator): 264 files, e.g. `editor/ActionExport.hpp`, `editor/CMakeLists.txt`, `editor/ScriptAssist.cpp`
- `claude/okayguard-windows-fix` (coordinator): 5 files, e.g. `engine/include/okay/AntiCheat/AntiCheatAdminTools.hpp`, `engine/include/okay/AntiCheat/AntiCheatBackend.hpp`, `engine/include/okay/AntiCheat/ClientDetectors.hpp`
- `claude/okayrenderer-4` (coordinator): 47 files, e.g. `.github/workflows/ci.yml`, `assets/shaders/okr/cluster.okayshader`, `assets/shaders/okr/cull.okayshader`
- `claude/okayrenderer-d3d12` (coordinator): 37 files, e.g. `.github/workflows/ci.yml`, `assets/shaders/okr/caustics.okayshader`, `assets/shaders/okr/gtao.okayshader`
- `claude/okayrenderer-shadows` (coordinator): 37 files, e.g. `assets/shaders/okr/bloom.okayshader`, `assets/shaders/okr/bokeh.okayshader`, `assets/shaders/okr/exposure.okayshader`
- `claude/okayrenderer-water` (coordinator): 46 files, e.g. `assets/shaders/okr/bloom.okayshader`, `assets/shaders/okr/bokeh.okayshader`, `assets/shaders/okr/caustics.okayshader`
- `claude/okayscript-lang-11` (coordinator): 4 files, e.g. `engine/src/Scripting/OkayScriptVM_Alias.cpp`, `tests/okayscript_cli/limit_bad_value.err`, `tests/okayscript_cli/script_alone.err`
- `claude/okayscript-stdlib` (coordinator): 8 files, e.g. `dist/THIRD_PARTY_NOTICES.txt`, `examples/okayscript_audio/audio_demo.okay`, `scripts/build-windows-dist.sh`
- `claude/okayscript-unify` (coordinator): 8 files, e.g. `tests/okayscript_cli/range_loop.code`, `tests/okayscript_cli/range_loop.err`, `tests/okayscript_cli/range_loop.okay`

### Branches with no claim and no PR (pushed in the last 7 days)

`claude/model-lane-a`, `claude/model-lane-d`, `claude/model-lane-e`, `claude/model-lane-f`, `claude/okayguard-windows-fix`, `claude/okayrenderer-d3d12`, `claude/okayrenderer-shadows`, `claude/okayrenderer-water`, `claude/okayscript-const-array-threads`, `claude/okayscript-lang-11`, `claude/okayscript-next`, `claude/okayscript-stdlib-grow`, `claude/okayscript-tools-test-doc`, `claude/okayscript-unify`, `claude/okayscript-vm-unify-1`, `claude/test-build-size-check`, `claude2/editor-ui-18`, `claude2/editor-ui-19`, `claude2/editor-ui-20`, `claude2/editor-ui-21`, `claude2/editor-ui-22`, `claude2/editor-ui-7`


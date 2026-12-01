# 19. Docs, tests & code health (OkayTest)

The written docs (`docs/`, `README.md`, `ROADMAP.md`), the test suite (`tests/`: 407 test files and 415 `add_test` lines in one
`tests/CMakeLists.txt`), the developer and QA working loop, and the housekeeping that keeps the repository healthy (file sizes,
stray files, warnings, sanitizers). 19.1 holds the index of every docs file; 19.2 explains how the tests are organised and how to
run one. Since 2.848.0 the suite grew by about 65 `add_test` lines and 13 docs pages: #571 (core wave 4), #572 (undo, recovery, play-tests, save framework), #574, #575 and #578, the loop and time passes #579, #581 and #585 (`docs/engine/loop_and_time.md`), the scene graph wave #586 and the timers and tweens wave #587 are all merged. Nothing else is moving here.

## 19. Docs, tests & code health (OkayTest)

### 19.1 README and docs
- **System:** Documentation - Our written records (feature map, roadmap, plans and audits), the generated code reference, and the tips and help shown inside the editor.
  Home: `docs/`. Entry: `docs/README.md`. Also called: Docs, guides, tutorials, feature map.
- **What:** Our documentation, internal records only since 2026-11-17 (rule 5): `README.md` at the repo root, `ROADMAP.md`, and about 390 Markdown pages and 26 SQL files under `docs/` (counted 2026-11-29; no pictures, rule 4b). `docs/README.md` is the index (this feature map, `docs/FEATURE_MAP.md` and `docs/feature_map/` are not listed below; there is no `docs/archive/` any more).
- **Parts:**
  - 19.1.1 Root README - `README.md` - what OkaySpace is, how to download and build, the repo layout (checked against the code in 2.847.0, #544 and #546)
  - 19.1.2 Docs index - `docs/README.md` - links grouped by goal (get started, scripting, characters, gameplay, look and sound, game UI, multiplayer, engine work)
  - 19.1.3 Generated API page - `docs/engine_api.md` - generated from the engine binding table; `test_vs_types` fails if it is stale (`OKAY_WRITE_API_DOCS=1 ./tests/test_vs_types` rewrites it)
  - 19.1.4 SQL schema files - `docs/sql/*.sql` - the Supabase schema, run once in the SQL editor in the order given in each file header (mapped in 41.6)
  - 19.1.5 Screenshots - none in the repository since 2026-11-17 (`docs/images/` was deleted and is git-ignored; `branch_lint.py` refuses pictures under `docs/`)
  - 19.1.6 Systems list - `docs/SYSTEMS.md`, `scripts/gen_feature_map.py` - every named system (one official name, one plain line on what it does, status, main code, sub-areas) and the duplicates found, generated from the `System:` lines of the feature map pages; `--check` covers it
- **Code:** `README.md`, `docs/README.md`, `docs/engine_api.md`, `docs/SYSTEMS.md`, `scripts/gen_feature_map.py`, `scripts/tests/test_gen_feature_map.py`
- **API:** `OKAY_WRITE_API_DOCS=1`
- **Editor:** none
- **Docs:** `docs/README.md`
- **Tests:** `vs_types` (the engine API page must be current), `gen_feature_map_script` (`scripts/tests/test_gen_feature_map.py`: the systems list)
- **Status:** Works - docs exist for most areas; the index links the pages checked below
- **Open:** the ten pages once missing from `docs/README.md` are linked now, or were merged away (`core_audit_notes.md`, `layers_tags_cameras.md`, `ecs.md`, `localization_prefs_time.md` no longer exist); "README matches reality plus a component audit doc" (old map) is open; `ROADMAP.md` is stale on anti-cheat hardening (19.5); `asset_database.md` and `asset_manager.md` say nothing uses them yet (recheck)
- **Related:** 19.5, 41.9
- **Words:** docs, documentation, README, docs index, engine_api, markdown, screenshots, guides, how to, systems list, SYSTEMS.md, system names
- **Seen as:** a doc says a feature isn't built but it is; a doc page isn't linked from the index; the API page diverges from the engine
- **Ask me like:** "which doc explains the relay?", "add the missing pages to the docs index"

**Docs index: every file under `docs/` (except `archive/`, `FEATURE_MAP.md` and `feature_map/`)**

| File | What it covers | Area |
|---|---|---|
| `docs/README.md` | the index of the docs, grouped by goal | 19.1 |
| `docs/engine/accessibility.md` | accessibility settings, captions, colour vision, focus graph, remap model (engine side) | 32 |
| `docs/online/accounts.md` | player accounts: local, custom server, Supabase; cloud saves, leaderboards, script use | 17.2 |
| `docs/gameplay/animation.md` | custom keyframe clips, imported animation, the Animator, built-in animations | 5 |
| `docs/online/anticheat.md` | server rules, encryption, session tickets, client integrity, bans, keys, limits | 39 |
| `docs/engine/asset_database.md` | AssetDatabase data layer: GUIDs, dependencies, import settings, thumbnails, search | 20 |
| `docs/engine/asset_manager.md` | AssetManager: typed handles, refcounts, async load, hot reload | 20 |
| `docs/audio/audio.md` | AudioSource, mixer groups, music, volume settings, scripting | 7 |
| `docs/process/automated_testing.md` | play-test runner, scene validator, golden files, scene digest and golden images | 33 |
| `docs/gameplay/behavior_trees.md` | NPC behavior trees, blackboard, runner | 9.4 |
| `docs/gameplay/build_mode.md` | player build mode and logic links, saving creations | 11.5 |
| `docs/engine/core_runtime.md` | bug-hunt notes for area 1 (ECS, math, camera, layers, DataAsset, input) | 1 |
| `docs/engine/core_tools.md` | core helpers: quit handling, CommandLine, Paths, EventBus extras, Cvars and Console, Stopwatch, StateMachine | 1 |
| `docs/engine/core_logging_profiling.md` | Log categories and file sink, frame profiler, trace and CSV export | 1.10 |
| `docs/engine/core_runtime.md` | job system, arenas and pools, slot map handles, string ids, frame pacing | 1.18 |
| `docs/gameplay/cutscenes.md` | sequences (`.okayseq`) and the Timeline window | 10.1 |
| `docs/rendering/lighting.md` | the DayNightCycle component | 2.3 |
| `docs/engine/debug_tools.md` | profiling and debugging data layers: frame history, GPU timer, memory tracker, draw call recorder, console model | 23 |
| `docs/online/dedicated-server.md` | running and exporting dedicated servers, server.cfg, flags | 16.5 |
| `docs/gameplay/dialogue_quests.md` | dialogue graphs, story state, quests | 10.2 |
| `docs/editor/editor-plugins.md` | editor plugins written in OkayScript | 15.8 |
| `docs/editor/editor.md` | the editor, its panels and Build Game | 15 |
| `docs/editor/editor_undo.md` | the editor's scene undo on `UndoStack`, audit of which edits are covered | 15.9, 22.1 |
| `docs/engine_api.md` | generated engine API reference (do not edit by hand) | 13.6 |
| `docs/ui/in_game_ui.md` | game UI drawn in the launcher's look | 12.7 |
| `docs/gameplay/ik.md` | inverse kinematics: feet, hands, look-at, full body | 5.6 |
| `docs/engine/input.md` | input actions, keys, contexts, controllers (dead zones and curves), rebinding | 8.3 |
| `docs/online/multiplayer.md` | multiplayer from the launcher: join, invites, browser, matchmaking, tick, authority | 16, 17.15 |
| `docs/gameplay/cameras.md` | layer collision matrix and presets, tags, project tag list and layer names (`ProjectLists`, the editor hook), camera stack | 1.3 |
| `docs/rendering/lighting.md` | lights, shadows, lightmaps | 2.3 |
| `docs/engine/localization.md` | string tables, translators, fonts | 1.8 |
| `docs/engine/localization.md` | plural rules, number formats, typed Prefs, fixed timestep | 1.8 |
| `docs/engine/localization.md` | translation table model, checker, key scanner, previews | 31 |
| `docs/engine/loop_and_time.md` | GameLoop, clocks, hit stop, pause and quit reasons, random extras, frame stepping, recording, capture, frame statistics, Countdown and Cooldown, time snapshot, loop console, adopting GameLoop in the editor (three passes) | 1.1 |
| `docs/engine/math_geometry.md` | math additions: Mat3, bounds and shape tests, noise, curves, colour spaces, Rng | 1 |
| `docs/gameplay/making_a_game.md` | first game from an empty editor to a shipped one | 15 |
| `docs/editor/modeling.md` | the Modeling window (mesh editor) | 3 |
| `docs/gameplay/navigation.md` | navigation meshes and agents | 9.1 |
| `docs/gameplay/npcs_and_crafting.md` | NPC Controller and crafting components | 9.5 |
| `docs/engine/optimization_tools.md` | mesh simplifier, LOD selection, occlusion buffer, portal cells, batch planner, streaming grid, optimization report | 27 |
| `docs/release/packaging.md` | distribution layout of the Windows build | 18.1 |
| `docs/online/photon.md` | the opt-in Photon Realtime transport | 16.10 |
| `docs/engine/prefabs.md` | nested prefabs, variants, per-field apply and revert, unpack (`PrefabTools`) | 21 |
| `docs/engine/prefabs.md` | prefab instances, overrides, persistent object ids | 1.6 |
| `docs/engine/properties.md` | the property registry: values, paths, change hook, snapshots, builder | 1.19 |
| `docs/process/qa_workflow.md` | developer and QA sessions working together | 19.3 |
| `docs/physics/physics.md` | ragdoll death and hit reactions | 5.8 |
| `docs/online/relay.md` | the relay, NAT traversal, what it enforces | 16.14 |
| `docs/release/releasing.md` | publishing updates (Supabase, GitHub) and the official game | 18.4 |
| `docs/rendering/rendering.md` | post-processing, sky, fog, weather | 2.4 |
| `docs/engine/save_games.md` | saveable objects, checkpoints, slot headers, migrations, sync hooks | 35 |
| `docs/engine/save_games.md` | save slots, durable saves, what a save keeps | 1.7 |
| `docs/engine/scene_diff_merge.md` | scene canonical form, diff, three-way merge and migration libraries | 1.5, 28 |
| `docs/engine/scene_hierarchy_search.md` | hierarchy-aware active, FindByPath, validation, FixedUpdate, load errors; the scene graph audit (deep hierarchies, Transform and spawn API, Mover, Spinner, Lifetime) | 1.17, 1.3 |
| `docs/engine/scene_management.md` | loading scenes, spawning and destroying, pooling, RequireComponent | 1.4 |
| `docs/engine/scene_serializer.md` | what a scene round trip keeps (transient objects, NaN, layers, optional trailing fields), why component order is not saved, the component serializer registry | 1.5 |
| `docs/scripting/scripting.md` | the OkayScript language guide | 13.1 |
| `docs/scripting/scripting.md` | built-in functions area by area | 13.6 |
| `docs/gameplay/shooter_and_25d_controllers.md` | top-down shooter and 2.5D platformer controllers | 4.3 |
| `docs/engine/splines.md` | splines, followers, lines, trails | 2.7 |
| `docs/release/steam_release.md` | releasing on Steam, the Steam service | 17.10 |
| `docs/online/supabase-backend.md` | the Supabase tables and calls behind accounts, cloud saves, leaderboards, matchmaking | 17 |
| `docs/gameplay/survival_kit.md` | health, hunger, thirst, stamina, oxygen, temperature components | 11.4 |
| `docs/engine/timers_and_tweens.md` | Scheduler and TweenManager: clock channels, task owners, ease curves, tweening any property, springs, debug view | 1.2 |
| `docs/ui/in_game_ui.md` | menus and HUDs in an HTML and CSS subset | 12.5 |
| `docs/ui/in_game_ui.md` | in-world (3D) UI canvases and labels | 12.6 |
| `docs/editor/undo_recovery.md` | command undo stack, autosave and crash recovery, backups (engine side) | 22 |
| `docs/gameplay/vehicles.md` | the arcade vehicle controller | 4.5 |
| `docs/scripting/visual_scripting.md` | the OkayVS text format and Action Lists | 14 |
| `docs/audio/voice-server.md` | running the voice server (the relay) | 16.7 |
| `docs/platform/web_mobile.md` | web (WASM) and mobile builds | 18.2 |
| `docs/sql/admin.sql` | site roles, site bans, audit log | 17.9 |
| `docs/sql/anticheat.sql` | anti-cheat reports, bans, appeals, hardware-hash matching | 39.6 |
| `docs/sql/app_config.sql` | site-wide settings the launcher reads (default voice server) | 16.7 |
| `docs/sql/chat_extras.sql` | message edit history and shared pins | 17.4 |
| `docs/sql/chat_media.sql` | public Storage bucket for chat files and voice notes | 17.4 |
| `docs/sql/follows.sql` | one-way follows | 17.3 |
| `docs/sql/forum_sections.sql` | forum sections, members, bans | 17.5 |
| `docs/sql/game_servers.sql` | the `game_sessions` server-browser listing | 16.4 |
| `docs/sql/group_chats.sql` | group chats | 17.4 |
| `docs/sql/matches.sql` | match results, player stats, leaderboards | 16.9 |
| `docs/sql/matchmaking.sql` | matchmaking tickets and assignments | 16.4 |
| `docs/sql/official_game_admin.sql` | admin write access under `official/` in the releases bucket | 17.14 |
| `docs/sql/parties.sql` | parties and members | 17.3 |
| `docs/sql/profile_extras.sql` | playtime, social links, verified tag, staff badges | 17.7 |
| `docs/sql/profile_showcase.sql` | profile showcase picks and mirrored achievements | 17.7 |
| `docs/sql/social.sql` | profiles, friendships, messages, reactions, forums, workshop, community servers | 17 |
| a picture folder (pictures are no longer stored in the repository) | 21 screenshots for `docs/online/anticheat.md` (admin pages, launcher settings, player ban and appeal) | 39 |

### 19.2 Test suite
- **System:** Tests and Code Health - The automated tests run after every change, compiler warnings, memory checkers and splitting big files.
  Home: `tests/`. Entry: `tests/test_framework.hpp`. Also called: OkayTest, tests, ctest, test framework, sanitizers, PlayTest.
- **What:** Over a thousand tests (1,063 `add_test` lines on 2026-11-29, some inside loops that register several) in `tests/CMakeLists.txt`, plus a few in `okayui/`, `visualscript/`, `scripteditor/`, `editor/`, `tools/sitecheck/` and `platform/xbox_uwp/`; almost all of them a small program that prints `FAIL` lines and returns non-zero. Plus a few shell, SQL and CMake checks. This sub-area is how it is organised; each test belongs to the area it tests.
- **Parts:**
  - 19.2.1 Layout of `tests/CMakeLists.txt` - `tests/CMakeLists.txt` - about 5,700 lines, roughly in the order tests were added (no grouping by area): each test is `add_executable(test_x test_x.cpp)`, a link to `okay::engine` and `add_test(NAME x COMMAND test_x)` under a `#` comment. ctest names drop `test_` except `remove_component` (`test_remove`), `physics_layers` (`test_layers`), `physics_queries` (`test_queries`)
  - 19.2.2 Test harness - `tests/test_framework.hpp` - `CHECK`, `CHECK_NEAR`, `RUN_SUITE(name)`, `TEST_MAIN_RESULT()`; no framework dependency
  - 19.2.3 Conditional tests - `tests/CMakeLists.txt` - the `okayui_*` tests (need `OKAY_BUILD_OKAYUI_TESTS`, on by default), `ui_renderer_golden` (needs the `okay_ui_soft` target; SDL2 is no longer needed by any test), `core_audit_input` (UNIX only, uses a pty), `publish_*`, `anticheat_sql` and `reports_sql` (UNIX only, shell); `vs_editor_model` builds against OkayUI's Dear-ImGui-names headers (`OKAY_UI_COMPAT_INCLUDE`; Dear ImGui left on 2026-11-27)
  - 19.2.4 Slow and special tests - `tests/CMakeLists.txt` - `loaders_robust` has `TIMEOUT 120`; tests with real sockets sleep and wait, judged from `sleep_for` counts in the sources, not timed (`net`, `dedicated_server`, `net_rooms`, `launcher_join`, `net_spawn`, `net_auth`); `ui_render_bench` is a benchmark; `anticheat_sql` and `reports_sql` exit 77 (skipped) unless `OKAY_SQL_TEST_PGHOST` names a local Postgres; `anticheat_keys_bad_*` are `WILL_FAIL` on purpose
  - 19.2.5 ASan and UBSan job - `.github/workflows/ci.yml` - about 57 executables built and run directly, not through ctest (counted 2026-11-29): `visualscript`, `vs_nodes`, `vs_types`, `okayscript_next`, `scripting`, `vs_editor_model`, all 29 `script_*` (new ones join automatically), `anim_sm_realloc`, `prefs_misc`, `loaders_robust`, `scene_records`, `physics_callback_removal`, `physics_nan`, `parent_cycles`, `scheduler_reentry`, five model-reader hostile-input tests, `net_hardening`, `net_races`, four OkayUI fuzz tests and three Xbox UWP tests
  - 19.2.6 Test data and helpers - `tests/rig_harness.hpp`, `tests/ui_golden_scenes.hpp`, `tests/assets/rigs/` (generated by `tools/make_test_rigs.py`), `tests/golden/ui/` (golden PNGs), `tests/data/audio/`, `tests/export/` (export check), `tests/scripts/*.sh` and `tests/sql/*.sql` (shell and SQL tests), `tests/anticheat_keys_check.cmake` (CMake driver)
  - 19.2.7 Tests that read the source tree - `tests/CMakeLists.txt` - tests given `OKAY_SOURCE_DIR` read files from the repo (`audio_formats`, `scene_safe_load`, `vs_types` which reads `docs/engine_api.md`, `rig_sweep`, golden images), so run them with the source tree present
  - 19.2.8 How to run one - `tests/CMakeLists.txt` - configure with tests on (the default), build one target, run it: `cmake --build build --target test_net_predict`, then `ctest --test-dir build -R '^net_predict$' --output-on-failure` or `./build/tests/test_net_predict`
- **Code:** `tests/CMakeLists.txt`, `tests/test_framework.hpp`, `tests/rig_harness.hpp`, `tests/ui_golden_scenes.hpp`, `tests/anticheat_keys_check.cmake`, `tests/scripts/test_anticheat_sql.sh`, `tests/scripts/test_reports_sql.sh`, `tests/scripts/test_blocks_sql.sh`, `tests/scripts/test_publish_official_cleanup.sh`, `tests/scripts/test_publish_supabase_checks.sh`, `tests/sql/test_anticheat.sql`, `tests/sql/test_reports.sql`, `tests/sql/supabase_stub.sql`
- **API:** `ctest --test-dir build -R <name> --output-on-failure`, `ctest -j4`, `RUN_SUITE`, `CHECK`, `OKAY_SANITIZE`, `OKAY_BUILD_TESTS`, `OKAY_SQL_TEST_PGHOST`
- **Editor:** none (`OkayEngine --selftest` is the headless editor check, 18.3)
- **Docs:** `docs/process/qa_workflow.md`
- **Tests:** `anticheat_keys_ok`, `anticheat_keys_two_ok`, `anticheat_sql`, `reports_sql`, `blocks_sql`, `publish_official_cleanup`, `publish_supabase_checks`, `ui_renderer_golden`, `rig_sweep`, `qa_pr250`
- **Status:** Works - the suite runs in CI on every PR (ctest on Ubuntu plus the sanitizer subset)
- **Open:** possible gaps: nothing is grouped or labelled (`ctest -L` has no labels), no TSan job for `net_races`, tests that need a pty or a missing target silently disappear, six tests run on Windows; #572 added a play-mode, scene-validation and regression test runner (`okay-playtest`, area 33) that runs as ctests `playtest_runner` and `playtest_runner_list`
- **Related:** 18.3, 19.7, 33, 19.3
- **Words:** tests, ctest, add_test, test_framework, CHECK, ASan, sanitizer, golden image, test suite, run one test, RUN_SUITE, TIMEOUT, WILL_FAIL
- **Seen as:** CI red on one test; a test passes locally but fails in CI (missing libsodium); a test is skipped; a test needs files that only exist in the repo
- **Ask me like:** "run only the lag compensation test", "which tests does the sanitizer job run?"

**Test groups (approximate, by test name; the 414 `add_test` lines; the groups were counted at 349 and not recounted, so they add up to less)**

| Group | About | Examples |
|---|---|---|
| Networking, anti-cheat, relay, matchmaking, dedicated server, launcher join | 44 | `net_*`, `net_anticheat_*`, `relay_security`, `matchmaker`, `dedicated_server`, `launcher_join` |
| Core, scene, saves, math, events, time, assets, accounts, Steam | 60 | `scene_*`, `serialize`, `durable_saves`, `prefs`, `ecs`, `account`, `steam` |
| Animation, IK, characters, rigs | 53 | `anim_*`, `ik_*`, `char_*`, `humanoid_*`, `rig_sweep` |
| Gameplay: inventory, building, NPC, navigation, dialogue, cameras, controllers | 46 | `inventory_*`, `build_mode`, `navmesh`, `behavior_tree`, `cinemachine` |
| Modeling, rendering, terrain, particles | 34 | `polymesh`, `modifiers`, `shadows`, `terrain`, `gltf_import` |
| Scripting (OkayScript, typed C#-style) | 30 | `script_*`, `scripting`, `okayscript_next` |
| UI | 28 | `ui_*`, `okayui`, `uidocument`, `ui_renderer_golden` |
| Physics | 19 | `physics*`, `hinge*`, `angular*`, `destructible` |
| Visual scripting | 12 | `vs_*`, `visualscript`, `actionlist` |
| Audio | 6 | `audio*`, `wav`, `master_volume` |
| Engine tools data layers (undo, recovery, backup, `debug_*`, `optimize_*`, `playtest*`, `regression`, `save_framework`, `prefab_*`, `property_registry`, `scene_diff`/`scene_merge`, `loc_tools`, `accessibility`, `jobs`) | 46 | `undo`, `recovery`, `debug_overlay`, `optimize_batching`, `playtest`, `prefab_nested`, `property_registry`, `scene_merge` |
| Launcher helpers, publish scripts and a few leftovers | 16 | `chat_json`, `friends_json`, `official_game`, `crash_reports`, `project_delete`, `publish_*`, `qa_pr250`, `scriptapi`, `subtree` |

### 19.3 QA workflow, rig sweep test
- **System:** Tests and Code Health
- **What:** How a developer session and a QA session work on the same repository (PR comments as the channel, a bug and a verdict format), and the rig sweep test that runs every test rig through the same motions.
- **Parts:**
  - 19.3.1 The loop - `docs/process/qa_workflow.md` - developer opens a draft PR and messages QA; QA builds, tests for real (scripted probes, editor under Xvfb), posts one comment per bug and one verdict; merge only after a PASS on the latest commit and green CI
  - 19.3.2 Bug and verdict formats - `docs/process/qa_workflow.md` - what each comment must contain; QA never pushes to the developer's branch, merges, releases or touches keys
  - 19.3.3 Headless editor driving - `docs/process/qa_workflow.md` - Xvfb, `OKAY_DEV=1`, `xdotool`, `import -window root` screenshots, quick engine probes linked against `libokay_engine.a`
  - 19.3.4 Rig sweep - `tests/test_rig_sweep.cpp`, `tests/rig_harness.hpp` - every rig in `tests/assets/rigs/` idles, walks, runs, jumps, crouches and turns; skeletons must stay finite and not spike
  - 19.3.5 QA regression tests - `tests/test_qa_pr250.cpp` - one block per bug QA found on PR #250 (QA writes them on its own branch in a separate PR)
  - 19.3.6 Test rig generator - `tools/make_test_rigs.py` - deterministic pure-Python glTF rigs (one 25-joint humanoid under many naming and axis conventions, plus a non-humanoid quadruped)
- **Code:** `tests/rig_harness.hpp`, `tools/make_test_rigs.py`
- **API:** `python3 tools/make_test_rigs.py [out_dir]`, `OKAY_DEV=1`, `OkayEngine --selftest`
- **Editor:** none
- **Docs:** `docs/process/qa_workflow.md`
- **Tests:** `rig_sweep`, `qa_pr250`
- **Status:** Works - the doc is current for the process; the sweep test is one of the 418
- **Open:** the workflow needs two cloud sessions and a scheduled message each way (cloud sessions cannot message each other)
- **Related:** 19.2, 5.4, 33
- **Words:** QA, quality assurance, workflow, verdict, PASS, bug comment, rig sweep, Xvfb, regression, developer session
- **Seen as:** a PR waits for a verdict; a rig's skeleton spikes during a walk
- **Ask me like:** "write the QA verdict for PR 575", "add a rig to the sweep"

### 19.4 Splitting the largest files, subsystem boundaries and naming (engine-wide modularization)
- **System:** Tests and Code Health
- **What:** Breaking the big files into smaller files with one job each, grouped by subsystem, with clear layers (no include cycles, the engine never includes a program, platform code behind one interface) and descriptive names, without changing behaviour or any public name. The owner asked for it on 2026-11-23; the audit and the ranked plan come first. Largest files on 2026-11-22 (`bc5629ee8`): `editor/main.cpp` 58,835, `launcher/main.cpp` 27,261, `tools/okayms/src/compile.cpp` 15,052, `engine/src/Scripting/OkayScriptVM.cpp` 12,236, `engine/src/Scene/SceneSerializer.cpp` 11,126, `okayui/src/OkayUI.cpp` 7,809, `editor/VisualScriptEditor.hpp` 6,153, `engine/include/okay/Render/Mesh.hpp` 5,170, `engine/src/Net/NetworkManager.cpp` 4,291.
- **Parts:**
  - 19.4.1 Editor - `editor/main.cpp` - Part B of the plan; see 15.10
  - 19.4.2 Launcher - `launcher/main.cpp` - Part C of the plan: 24 sections measured, order L1-L8 (17.1)
  - 19.4.3 OkayScript VM - `engine/src/Scripting/OkayScriptVM.cpp` - `RegisterBuiltins` is one 8,078-line function: refactor per topic, then move (batch S2, after PR #1159); see 13.1
  - 19.4.4 Scene serializer - `engine/src/Scene/SceneSerializer.cpp` - records into `ComponentSerializerRegistry` entries per subsystem (batch S1, after #1160 and #1138); see 1.5
  - 19.4.5 Network manager - `engine/src/Net/NetworkManager*.cpp` - one class over five `.cpp` files (sessions, hits and life; sync and messages; server authority; server tick; client tick), header unchanged (batch N1, done 2026-11-23)
  - 19.4.6 Architecture - `docs/engine/architecture.md` - the layers, the nine subsystems and their folders, what may include what
  - 19.4.7 The plan and the audit - `docs/engine/modularization_plan.md` - largest files and functions, include graph and cycles, platform code in shared code, naming today, the frozen names (about 3,900 in 11 groups), open PRs, 23 ranked batches, the move procedure and checks, the naming rule, CI checks to add later, owner decisions
  - 19.4.8 Pure-move check - `scripts/check_pure_move.py` - used for every move batch (15.10.6)
- **Code:** `launcher/main.cpp`, `engine/src/Net/NetworkManager.cpp`, `scripts/check_pure_move.py`
- **API:** -
- **Editor:** none
- **Docs:** `docs/engine/modularization_plan.md`, `docs/engine/architecture.md`
- **Tests:** `tests/scripts/test_check_pure_move.py`
- **Status:** Partial - audit and plan written (2026-11-23); editor move 1 done; no other batch has moved yet
- **Open:** batches 1-5 next (editor self-updater, editor script completion, network manager, launcher chat text, base-layer cycle breakers); the CI checks of the plan's section 7 (include direction in `scripts/check_modules.py` from PR #1158, platform-code lint, file and function size warnings, frozen-name list) are described, not built; owner decisions listed in the plan's section 8 (`.hpp` kept, `m_` only on private members, frozen vague names, forwarding headers for one release); `player/PlayerRun.cpp` (`main` 1,936 lines) is batch X1
- **Related:** 15.10, 17.1, 13.1, 1.5, 16.2, 41
- **Words:** split, refactor, large file, main.cpp, file size, god file, OkayScriptVM, SceneSerializer, modularization, architecture, layers, subsystems, include cycle, circular dependency, naming convention, m_ prefix, frozen names, module boundaries
- **Seen as:** slow builds when one file changes; merge conflicts in `launcher/main.cpp` or `editor/main.cpp`; a change in one subsystem rebuilds everything; vague one-letter names
- **Ask me like:** "do batch 3 of the modularization plan"; "split the launcher chat code into its own file"; "which names must not change"

### 19.5 Roadmap and PR template
- **System:** Documentation
- **What:** The two files that steer day-to-day work: `ROADMAP.md` (releases table, current work, plans) and the pull-request template.
- **Parts:**
  - 19.5.1 Roadmap - `ROADMAP.md` - releases table (latest 2.851.0), "Now" table of sessions, plan checklists, "Waiting on the owner", "Later"
  - 19.5.2 PR template - `.github/PULL_REQUEST_TEMPLATE.md` - summary, changes, two verification ticks
- **Code:** `ROADMAP.md`, `.github/PULL_REQUEST_TEMPLATE.md`
- **API:** -
- **Editor:** none
- **Docs:** `ROADMAP.md`
- **Tests:** -
- **Status:** Partial - kept current by the coordinating session, but parts are stale
- **Open:** the anti-cheat hardening list is now ticked from the code (`docs/online/anticheat.md`); the "Now" table is dated 2026-10-26; rows up to 2.851.0 are in (each merged with its release PR); 2.852.0 (draft PR #588) will add its own
- **Related:** 18.4, 19.1
- **Words:** roadmap, ROADMAP.md, plan, release notes, pull request template, what is next
- **Seen as:** the roadmap disagrees with what is merged
- **Ask me like:** "update the roadmap's hardening list from the code"

### 19.6 Repository hygiene
- **System:** Tests and Code Health
- **What:** Files that should not be in the repository, or checks that are missing, found while mapping.
- **Parts:**
  - 19.6.1 Stray files at the repo root - the old prefs copies (`game.okayprefs`, `$who`, `1`, `arr`, `map`, `msg`, `target`, `v`, `x`) are gone; `okay_vs_tabs.txt` (the Visual Script editor's open-tabs list, `editor/VisualScriptModel.hpp`, pointing at the `/tmp` paths of the editor self-test `RunStaleGraphTest`) was deleted on 2026-11-29 and the four Visual Script state files are git-ignored at the root. It was not made by the docs regeneration job (that job commits only the generated paths; the shallow history only made it look so)
  - 19.6.2 Old files in `dist/` - the June 2026 exes and `SDL2.dll` are gone (`dist/*.exe` is git-ignored); `dist/VERSION.txt` (2.412.0, read by nothing) was deleted on 2026-11-29; `dist/CHANGELOG.txt` is live (the release attaches it)
  - 19.6.3 Compiled Python - fixed: the `.pyc` is gone and `__pycache__/` is in `.gitignore`
  - 19.6.4 Static-link switch - only `OKAY_STATIC_SDL` is left (read by the MinGW toolchain; it keeps its old name although SDL2 left); `OKAY_EDITOR_STATIC_SDL` is gone
- **Code:** `.gitignore`, `dist/CHANGELOG.txt`, `launch.sh`, `launch.bat`
- **API:** -
- **Editor:** none
- **Docs:** -
- **Tests:** -
- **Status:** Basic - nothing enforces it; listed so someone can clean up
- **Open:** nothing checks for new strays
- **Related:** 18.1, 41.9, 42.4
- **Words:** stray files, junk, dist, committed binaries, .gitignore, pycache, hygiene, cleanup
- **Seen as:** odd files named `x` or `map` at the repo root; a huge clone because of binaries
- **Ask me like:** "clean the repo root of generated files"

### 19.7 Compiler warnings and sanitizers
- **System:** Tests and Code Health
- **What:** The switches that catch bugs at build time: strict warnings everywhere, and an opt-in sanitizer build used by the CI job.
- **Parts:**
  - 19.7.1 Warnings - `CMakeLists.txt` - `-Wall -Wextra -Wpedantic` (`/W4 /permissive-` on MSVC); the PR template asks for a warning-clean build
  - 19.7.2 Sanitizer option - `CMakeLists.txt` - `-DOKAY_SANITIZE=address,undefined,float-cast-overflow` adds `-fsanitize` and `-fno-sanitize-recover=all` so findings abort
  - 19.7.3 Sanitizer CI job - `.github/workflows/ci.yml` - the subset in 19.2.5, with `detect_leaks=1` and `vm.mmap_rnd_bits=28` to keep ASan's address layout reliable
- **Code:** `CMakeLists.txt`, `.github/workflows/ci.yml`
- **API:** `OKAY_SANITIZE`, `ASAN_OPTIONS`, `UBSAN_OPTIONS`
- **Editor:** none
- **Docs:** `docs/process/qa_workflow.md`
- **Tests:** `net_races`, `loaders_robust`, `physics_nan`
- **Status:** Works - used by CI on every PR
- **Open:** no ThreadSanitizer job even though `net_races` is written for it; only a subset of tests run under sanitizers
- **Related:** 19.2, 18.3
- **Words:** warnings, Wall, Wextra, sanitizer, ASan, UBSan, TSan, memory error, leak, undefined behaviour
- **Seen as:** CI red with "AddressSanitizer" or "runtime error"; a warning in the build log
- **Ask me like:** "run this test under the sanitizers locally"

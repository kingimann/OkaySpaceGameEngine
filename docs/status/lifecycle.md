# Engine lifecycle: what we have, what works, what is missing

> **What this is:** Internal tracker (owner request 2026-12-14: one lifecycle architecture, Unity's observable workflows as
> the reference). Rows are numbered LC-n. Rule 19j: Unity is the baseline.
>
> **Last checked:** 2026-12-14 against main `952d9f0a`, by reading code and tests. The audit itself was not built or run.
> Rows LC-44, 45, 49, 56, 72, 78, 91 were then changed and checked by running `lifecycle_soak` and `game_loop` on Linux
> (headless, software paths); see "Soak test: results" below.
>
> **Status words.** Done = works, is reachable where it applies, and a test checks the real result. Partial = part of it
> works. Missing = not there. Broken = there but wrong. Unverified = needs Windows or a GPU to know.
>
> **Reused rows.** Scenes: `docs/status/unity_parity.md` SC-1..SC-25. Play: ED-57..ED-61. Scripts: SP-2, SP-19, SP-38,
> SP-93. Profiling: DB-10..DB-21. Assets: `docs/status/asset_pipeline.md` AP-1..AP-17 and its 8-step foundation plan.
> This page does not repeat their plans; it links to them.

## The main finding

There is no one lifecycle. Each phase exists, mostly working, but each program wires it by hand:

- **Start-up and shut-down are two long hand-ordered functions.** The player is one 2,500-line function
  (`player/PlayerRun.cpp:1232` `RunPlayer` to `:3765`); the editor is `editor/main.cpp:26656` `main` plus the
  `shutDown` lambda (`editor/main.cpp:27255`). No list of subsystems, no declared dependencies, no reverse-order teardown.
- **Six separate "is a file changed" watchers**: the asset database OS watch (`editor/ProjectBrowser.cpp:627-633`), the
  texture library's mtime poll (`engine/src/Render/TextureAsset.cpp:576-583`), the shader watch (`editor/main.cpp:28047`),
  each Script component (`engine/src/Components/ScriptComponent.cpp:166`), each Visual Script component
  (`engine/src/Components/VisualScriptComponent.cpp:119`), and `UIHotReload`.
- **Five ways to run background work with progress**: the job system (`Core/Jobs.hpp`), the automation `JobTable`
  (`Automation/Automation.hpp:145`), Scene async loads (`Scene.hpp:197`), the AssetManager queue (`AssetManager.hpp:164`),
  and a raw thread for the project index (`editor/ProjectBrowser.cpp:601`).
- **Fixed 2026-12-14: the job system's main-thread queue is now pumped.** `GameLoop::BeginFrame` runs the main-thread
  queue of the installed engine job system each frame; the editor and the player install one at start (`SetEngineJobs`),
  the editor pumps it every frame too, and both shut it down before the renderers go (LC-78, LC-91).
- **Fixed 2026-12-14: Play resets the script services.** `EditorState::Play/Stop` publish `PlaySession` on `EngineBus`;
  `okayapi::ResetServices` listens (Entering, Stopped). Found by the soak with three more leaks, all fixed (LC-49, LC-45).
- **The engine event bus is almost unused**: `EngineBus()` carries the pause and quit events and now `PlaySession`. No
  scene, project or asset events yet (plan step 3).
- **`lifecycle_soak` now cycles 100 times** (OKAY_SOAK_CYCLES for more) with exact counts and a heap-trend check.

What is good and should be extended, not copied: `GameLoop` (one loop for player and editor Play), `Scene` async and
additive loads with handles and DontDestroyOnLoad, `SceneManager`, `JobSystem` (deps, priorities, cancel), `AssetManager`
(handles, refcount, async, budget), `AssetDatabase` (GUIDs, watch, reimport events), script hot reload with state carry,
`SplashSteps` + `StartupMark` (named start-up steps and timings), `QueryProcessMemory` / `HeapInUseBytes` /
`MemoryTracker` (memory numbers), `Profiler` / `FrameHistory`, `ModuleRegistry::DependencyOrder` (a topological sort).

## 1. Engine start-up

| ID | Sub-item | Existing code | Status | Gap |
|---|---|---|---|---|
| LC-1 | Core systems in dependency order | Player: one hand-ordered function `player/PlayerRun.cpp:1232-2260` (platform `:1404`, config `:1443`, saves `:1583`, Live Updates `:1615`, scenes `:1668`, input `:1710`, prefs `:1758`, hardware `:1774`, renderer `:2134`, audio `:2256`). Editor: `editor/main.cpp:26656-27250` | Partial | Order is by line position, not declared; the two programs repeat the same steps in different code; no shared stage list |
| LC-2 | Hardware capability detection | `okay::hwstartup::Begin` / `NoteRenderer` (`Core/HardwareStartup.hpp:24`), player `PlayerRun.cpp:1774,2219`, editor `main.cpp:27145`; tests `hardware`, `display_settings` | Done | - |
| LC-3 | Rendering back-end start | If-chains in player (`PlayerRun.cpp:2134-2143`) and editor; OkayRenderer `okr::ShutdownShared` | Partial, Unverified | Chosen twice by hand (foundations_gap row 8); D3D paths need Windows, GPU paths need a GPU |
| LC-4 | Memory management at start | `Core/Memory.hpp` arenas and pools, `MemoryTracker::Global()` with texture producers only (`Render/TextureAsset.cpp:218`) | Partial | No per-system budgets set at start; producers for meshes, audio, scripts, physics missing (DB-15) |
| LC-5 | Physics, audio, input start | Physics per Scene (`Scene.hpp:287`); audio device `PlayerRun.cpp:2256`, editor `audioDev`; input `Input::BeginSession` (`Application.cpp:47`) | Partial | No order or failure policy between them; an audio failure is logged, not a stage result |
| LC-6 | Engine configuration | `game.okayconfig` (`PlayerRun.cpp:1443`), `--cvar` (`editor/main.cpp:27174` ConsoleAttachHost), Prefs, `ownswitches::Startup` (`main.cpp:26669`) | Partial | Read in three places in different orders; no one "config loaded" step that others wait for |
| LC-7 | Scripting environments | A VM per Script component, made lazily (`ScriptComponent.cpp:134` `CreateScriptVM`); script API tables are static | Partial | No start-up step that loads or checks scripts; C# runtime load is off by default and Windows only (Unverified) |
| LC-8 | Plugins and extensions | `ModuleRegistry` (`Modules/ModuleRegistry.hpp:52` `DependencyOrder`); editor plugins `pluginreg` | Partial | Modules are compile-time and register on first use; no init / shutdown calls per module in order |
| LC-9 | Real start-up progress | Editor: `SplashSteps` (`shared/SplashSteps.hpp:33`) with steps `main.cpp:26826-26831`; timings `StartupMark` (`Core/Memory.hpp:534`, `OKAY_STARTUP_REPORT`); test `splash` | Partial | Weights are guesses typed in the code, not measured; the player has no step list; the player splash holds for its configured time (`PlayerRun.cpp:3700-3714`, a brand splash, not a fake loader) |
| LC-10 | One start-up architecture | `Application` (`Core/Application.hpp`) is the console host only; player and editor do not use it | Missing | A shared stage table (Plan step 2) |

## 2. Project loading (editor)

| ID | Sub-item | Existing code | Status | Gap |
|---|---|---|---|---|
| LC-11 | Validate structure | `okayproj::SceneIn` (`shared/ProjectList.hpp:100`); "That isn't an OkaySpace project" (`main.cpp:8798`) | Partial | Only checks for a scene file; no check of ProjectSettings or Assets layout with a list of problems |
| LC-12 | Load project settings | `onProjectChanged` saves old, loads new (`main.cpp:27177-27188`); `LoadProjectSettingsFrom` (`main.cpp:2539`) | Done (by reading) | No test found that switches projects and checks nothing leaks; see LC-90 |
| LC-13 | Engine version check | `RunAfterProjectCheck` before any write (`main.cpp:9090`), `EditorState::beforeLoad` gate (`EditorState.hpp:186`), `ProjectUpgrade.*` | Done | - |
| LC-14 | Scan and asset database init | `Browser::Update` indexes on a worker (`ProjectBrowser.cpp:596-617`), `AssetDatabase::Scan` (`AssetDatabase.hpp:198`); tests `asset_database`, `asset_guid_stable` | Partial | Raw thread, not the job system; driven from the Files panel draw (LC-60) |
| LC-15 | Detect new / changed assets | `ReimportEvent` (`AssetDatabase.hpp:63`), scan rehash | Done (AP-1, AP-6) | - |
| LC-16 | Import missing / outdated | Models imported on the main thread when placed | Missing | AP-5, AP-7, AP-8; asset_pipeline steps 3-4 |
| LC-17 | Resolve dependencies | `DependenciesOf`, `UsedBy` (`AssetDatabaseDeps`) | Partial | AP-4: no edges from binary models; scenes store paths (AS-4) |
| LC-18 | Compile outdated scripts | Scripts compile when a component loads; checks only before Play for visual scripts (`EditorState.cpp:1214`) | Missing | No project-wide script check on open (SP-93) |
| LC-19 | Compile outdated shaders | OkayRenderer `ShaderCache` (`Render/OkayRenderer/ShaderCache.cpp`) compiles on use | Partial, Unverified | No "compile everything out of date" step at open; GPU needed to verify |
| LC-20 | Restore editor workspace | Dock layout `LoadDockLayout` (`main.cpp:27207`), Files panel folder (`ProjectPanel.cpp:1145-1155`), user settings | Partial | Selection, camera, open windows per project not restored |
| LC-21 | Load the last scene | Recent list stores scene paths (`AddRecent`, `main.cpp:9095`); Open Project Folder picks the project-named scene (`SceneIn`) | Partial | Opening a folder does not reopen the scene last edited in it |
| LC-22 | Project load off the main thread | `EditorState::Load` is synchronous (`EditorState.cpp:1076-1089`) | Missing | A big scene freezes the window; no progress |

## 3. Scenes

| ID | Sub-item | Existing code | Status | Gap |
|---|---|---|---|---|
| LC-23 | Synchronous (end-of-frame) load | `Scene::RequestLoad` (`Scene.hpp:166`), `SceneManager::LoadScene` (`SceneManager.cpp:64`); tests `scenemanager`, `scene_load` | Done (SC-10) | - |
| LC-24 | Async load with progress | `BeginAsyncLoad` (`Scene.hpp:225`), `LoadProgress`; tests `scene_load_pool`, `loading_screen_async` | Done (SC-6) | Progress counts objects made, not bytes read or assets decoded (streamed loads excepted) |
| LC-25 | Unload | `UnloadAdditive`, `UnloadAdditiveSpread` (`Scene.hpp:236-240`) | Done | - |
| LC-26 | Reload | `SceneManager::ReloadScene` (`SceneManager.cpp:136`) | Done | - |
| LC-27 | Additive load | `AsyncLoadOptions::additive`, `RequestMerge` (`Scene.hpp:187-200`) | Done (SC-5) | Additive content joins the one Scene: it is not a separate scene afterwards |
| LC-28 | Several scenes loaded at once, as scenes | One `Scene` object; loads are handles inside it | Missing (SC-1, SC-18, SC-23) | No per-scene identity, save, settings or physics world |
| LC-29 | Active scene | - | Missing (SC-2, SC-13) | - |
| LC-30 | Serialization | `SceneSerializer`, all-or-nothing load (`EditorState.cpp:1089`) | Done | Paths not GUIDs (AS-4) |
| LC-31 | Object init order | `Scene::Start` (`Scene.hpp:627`), lifecycle order tests `scene_lifecycle`, `scene_lifecycle_audit` | Done for C++ parts; Partial for scripts (SP-2: `on_create` and `on_start` in one call) | - |
| LC-32 | Reference resolution | `PropertyType::ObjectRef` by GUID (`Scene/Properties.hpp:22`) | Partial | Script object fields store the object's name (SP-38, Broken) |
| LC-33 | Persistent objects (DontDestroyOnLoad) | `Scene::DontDestroyOnLoad` (`Scene.hpp:152`); tests `scene_lifecycle`, `scene_lifecycle_audit` | Done (SC-11) | - |
| LC-34 | Activation control | `CompleteLoad` (`Scene.hpp`), priority | Partial (SC-7) | No "loaded but not yet active" |
| LC-35 | Scene events | Per-load `onDone` only | Partial (SC-8) | No `scene.loaded/unloaded` on `EngineBus`, no script hook |
| LC-36 | Scene dependencies | - | Missing | A scene cannot say it needs another loaded (shared UI, lighting) |

## 4. Script reload

| ID | Sub-item | Existing code | Status | Gap |
|---|---|---|---|---|
| LC-37 | Detect changed OkayScript files | Per component poll `ScriptComponent::PollHotReload` (`ScriptComponent.cpp:166`), on only during Play (`main.cpp:27893` `SetWatching(ed.isPlaying())`); test `script_debug_reload` | Partial | One poll per component; outside Play an external edit is not picked up (Inspector fields read the in-memory source, `main.cpp:15813`) |
| LC-38 | Incremental compile | `ReloadFile` (`ScriptHotReload.hpp:66`) compiles the file once per component that uses it | Partial | 50 objects with one script = 50 compiles; no per-file compiled cache |
| LC-39 | Reload script environments | `ScriptComponent::HotSwap` (`ScriptComponent.cpp:118`): fresh VM, Validate first, swap | Done (SP-19; tests `script_debug_reload`, `okayscript_engine_lang`, `csharp_script`, `lua_js_debug`) | - |
| LC-40 | Rebuild bindings | Bindings are static tables (`ScriptBindingsGenerated.cpp`) | Done (nothing to rebuild) | - |
| LC-41 | Keep serialized values | `CarryGlobals` + `CarryRuntimeStateFrom` (`OkayScriptVM.cpp:540-575`): names and kinds that match | Done | Renamed fields lose values (SP-66) |
| LC-42 | Reset runtime-only state | Coroutines and timers dropped and reported (`OkayScriptVM.cpp:572-573`) | Done | - |
| LC-43 | Compile failure handled | Old version keeps running, error logged (`ScriptComponent.cpp:141-146`); tested | Done | - |
| LC-44 | No duplicate subscriptions | `+=` listeners carried once (`OkayScriptVM.cpp:559-570`, `SameListener`); `Events.listen` dedups | Done | `lifecycle_soak`: 100 hot reloads during Play (25 of them broken), an announce is heard exactly once per object after each |
| LC-45 | No stale script instances | Old VM freed by `unique_ptr` swap; `Events.listen` drops entries of gone objects; a timer's record goes with its scheduler task | Done (soak) | Fixed 2026-12-14: every scene load with `Timer.every` left records for good (120 per Play in the soak) and listeners of gone objects stayed until announced |

## 5. Play mode (editor)

| ID | Sub-item | Existing code | Status | Gap |
|---|---|---|---|---|
| LC-46 | Snapshot of the edit state | Scene text kept in memory (`EditorState.cpp:1180` `m_snapshot = m_known`) | Done | Text, so Stop rebuilds every object (cost grows with scene size) |
| LC-47 | Isolated runtime world | Play runs in the same `Scene` object | Partial (ED-61) | Not a second world; globals shared with edit mode |
| LC-48 | Gameplay systems init | `Play()` sets input, remaps, clip folders, audio, graph checks (`EditorState.cpp:1175-1233`) | Partial (ED-59) | A hand list in one function; all on the click frame (`play_start_bench` measures it) |
| LC-49 | Runtime changes do not leak into edit mode or the next Play | `vs::ClearGlobalVariables`, `ActionList::ResetVars`, `InputRuntime::Reset`; `PlaySession` on `EngineBus` (Play/Stop) with `okayapi::ResetServices` listening; `Scene::Clear` drops the scene's `Okay.Store` values | Partial | Script services fixed and checked every cycle by `lifecycle_soak` (set_global value, scene Store value, listeners, timers gone after Stop). Other subsystem statics still unchecked (ED-61) |
| LC-50 | Script lifecycle callbacks | `on_create/on_start/on_update/on_destroy` via `ScriptComponent` | Partial (SP-2) | - |
| LC-51 | Physics start | `UseFixedStepPhysics(true)` (`EditorState.cpp:1183`) | Done (test `editor_hooks`) | - |
| LC-52 | Pause and frame step | `SetPaused`, `StepFrame`, `RunFrames` (`EditorState.cpp`); test `editor_hooks` | Done (ED-57) | - |
| LC-53 | Stop destroys the runtime world | `Deserialize(m_snapshot)` (`EditorState.cpp:1249`) | Done | - |
| LC-54 | Restore edit state | Scene and dirty flag restored | Partial | Selection cleared, not restored (`EditorState.cpp:1253` `Select(nullptr)`) |
| LC-55 | Enter Play options | - | Missing | No options (skip snapshot, keep globals, keep selection), unlike Unity's Enter Play Mode settings |
| LC-56 | Play/Stop repeated | `lifecycle_soak`: 100 Play/Stop cycles with a script change in each, exact counts, the scene text after Stop equal to before Play, heap trend | Done (headless) | - |

## 6. Asset refresh and hot reload

| ID | Sub-item | Existing code | Status | Gap |
|---|---|---|---|---|
| LC-57 | File watching | `AssetDatabase::StartWatch/PollWatch` (`AssetDatabase.hpp:250-254`, inotify / ReadDirectoryChangesW; test `dir_watch`) | Partial (AP-9) | Five other watchers poll on their own (main finding); macOS / web have none |
| LC-58 | Auto refresh of the asset database | `Browser::Poll` (`ProjectBrowser.cpp:622-641`) | Partial | Rescan on the main thread |
| LC-59 | Reimport | Files panel Reimport / Reimport All (`ProjectBrowser.cpp:984-1022`) | Partial (AS-16) | - |
| LC-60 | Changes reach the open scene | `TakeChangedFiles` handled inside `DrawProject` (`ProjectPanel.cpp:1115-1118`) | **Broken** | Runs only while the Files panel is drawn: with it closed, changed pictures are not reloaded by this path; only textures handled |
| LC-61 | Reload textures in place | `textures::Pump` + `InvalidateTextureCacheForFile`; tests `texture_asset`, `gl_texture_asset` | Done (CPU side); GPU re-upload Unverified | - |
| LC-62 | Reload meshes / models | - | Missing (AS-16, AP-6) | A changed model is not reloaded into the scene |
| LC-63 | Reload materials | - | Missing | `.okaymat` change not watched |
| LC-64 | Recompile shaders | `oshader::ShaderFileWatch` (`main.cpp:28047-28060`), test `okr_shaders` | Partial, Unverified | Own watcher; GPU compile needs a GPU |
| LC-65 | Reload audio | `AudioClip` cache, trimmed on Stop | Missing | Not watched (AS-16) |
| LC-66 | Update dependants | `UsedBy` exists | Missing | Nothing walks `UsedBy` on a change |
| LC-67 | Keep unaffected resources, no full reload | Per-file texture reload | Partial | Only textures and scripts are per-file |

## 7. Resources and memory

| ID | Sub-item | Existing code | Status | Gap |
|---|---|---|---|---|
| LC-68 | Ownership and ref counting | `AssetHandle<T>` shared ownership (`AssetManager.hpp:46-76`); `TextureHandle` | Partial (foundations_gap 6, 7) | Meshes, audio, prefabs outside handles (SC-17) |
| LC-69 | Unload unused | `TrimToBudget`, textures idle trim (`TextureAsset.cpp:588-607`), `AudioClip::TrimCache` on Stop | Partial | Budget-driven, not unload-driven |
| LC-70 | Release GPU resources safely | OkayRenderer mesh LRU over a budget (`SceneRenderer.cpp:2918` `EvictToBudget`); texture uploads tracked (`GLRendererResources.cpp:116-192`) | Partial, Unverified | GPU meshes of an unloaded scene stay until over budget |
| LC-71 | Cancel obsolete loads | `CancelStream` (`AssetManager.hpp:192`), `UnloadAdditiveSpread` cancels reads; `JobSystem::Cancel` | Done for streamed loads (test `asset_streaming`) | Not for editor imports (none queued) |
| LC-72 | No leaks / dangling references | `Scheduler::Options::object` drops tasks of dead objects; `onObjectsRebuilt` (#732); `alive(ed.selected())` check; `lifecycle_soak` checks every replaced, unloaded or stopped object looks up as gone and 11 counts return exactly | Partial | CPU side checked; GPU resources unverified (LC-70); no ASan run of the soak yet |
| LC-73 | Memory per scene | - | Missing | Nothing counts what one load brought in |
| LC-74 | Background streaming | `WorldStreamer`, streamed loads (`Scene.hpp:205-213`); tests `asset_streaming`, `asset_streaming_stress` | Done (SC-22) | - |

## 8. Loading system

| ID | Sub-item | Existing code | Status | Gap |
|---|---|---|---|---|
| LC-75 | One central scheduler | `JobSystem` (`Core/Jobs.hpp`), `EngineJobs()` (`:245`); tests `jobs`, `jobs_adoption` | Partial | Five parallel paths (main finding); `ProjectBrowser` uses a raw thread |
| LC-76 | Dependency-based execution | `Submit(fn, deps)` | Done (test `jobs`) | Loads do not use it |
| LC-77 | Background workers | Worker pool | Done | - |
| LC-78 | Main-thread coordination | `RunOnMainThread`, `PumpMainThread`; `GameLoop::BeginFrame` pumps the installed engine job system before the frame's updates; editor `main` and `RunPlayer` install one (`SetEngineJobs`); the editor pumps each frame | Done (loop, test `game_loop`) | Editor and player wiring compiled (syntax) only, not run; Windows unverified |
| LC-79 | Real progress | `AssetManager::Progress`, `Scene::LoadProgress`, automation `JobInfo::Report` | Partial | Three separate progress numbers; none combined |
| LC-80 | Priorities | `JobPriority`, streamed `priority` | Done | - |
| LC-81 | Cancel and recovery | `Cancel`, `CancelPending`, automation `job.cancel`; failed loads leave the scene as it was | Partial | No retry or "what failed" list for loads |
| LC-82 | Diagnostics | `JobStats`, `NoteRunningJobs` in the Profiler (`Profiler.hpp:137`; test `profiler_jobs`) | Partial | No "what is loading and why" |
| LC-83 | Responsive editor while loading | Index on a worker; automation jobs sliced between frames | Partial | Scene open, model import and Play start block the frame |

## 9. Editor refresh

| ID | Sub-item | Existing code | Status | Gap |
|---|---|---|---|---|
| LC-84 | Hierarchy, Inspector | Immediate-mode panels redraw from the scene each frame | Done (by design) | - |
| LC-85 | Asset browser | `Browser` revision counter, thumbnails `ForgetThumb` | Done (AP-12 limits apply) | - |
| LC-86 | Script metadata (Inspector fields) | `ScriptFieldsFor` from the component's source (`main.cpp:10880`) | Partial | Stale after an outside edit while not playing (LC-37) |
| LC-87 | Visual-script node registrations | `RegisterNodeType` (`VisualScript/VsNodeRegistry.hpp:62`), at start | Partial | Not refreshed when a module or plugin changes |
| LC-88 | Restore selection and state | Cleared on Play, Stop and Load | Missing | Restore by GUID |
| LC-89 | Safe invalidation of deleted objects | `onObjectsRebuilt`, `alive()` check, `Select(nullptr)` | Done (test `editor_hooks` #732) | - |

## 10. Shut-down

| ID | Sub-item | Existing code | Status | Gap |
|---|---|---|---|---|
| LC-90 | Prompt for unsaved changes | `QuitPromptState` (`editor/QuitPromptState.hpp`), `DrawQuitPrompt` (`main.cpp:7019`); test `fix_140_141_142_131` | Done | - |
| LC-91 | Cancel / finish background work | Editor `shutDown` and the player end call `Shutdown(true)` on their job system before the renderers go; project index thread still detached (`ProjectBrowser.cpp:585-591`) | Partial | Project index still a raw thread (plan step 1); not run in the real programs |
| LC-92 | Save editor prefs | `SaveDockLayout`, `SaveSettings`, `SyncProjectFiles` (`main.cpp:29069-29071`); player `Prefs::Save` (`PlayerRun.cpp:3736`) | Done (by reading) | - |
| LC-93 | Unload scenes, destroy scripting | The scene is a local (player) or `EditorState` member, freed at the end | Partial | Not an explicit step; script VMs die with components |
| LC-94 | Reverse-order subsystem shut-down | Hand order in `shutDown` (`main.cpp:27255-27290`) and player end (`PlayerRun.cpp:3722-3765`), with crash fixes (bgfx first) | Partial | Not derived from the start order |
| LC-95 | Leak report | `EmitMemoryReport` at exit with `OKAY_MEMORY_REPORT` (`main.cpp:29067`); `MemoryTracker::LeakSuspects` (`MemoryTracker.hpp:151`) | Partial | Report of totals, not what was not released |

## 11. Diagnostics

| ID | Sub-item | Existing code | Status | Gap |
|---|---|---|---|---|
| LC-96 | What is loading now and why | - | Missing | - |
| LC-97 | Time per init stage | `StartupMark` (ms and heap per milestone) | Partial | Editor only, coarse, file and stdout only |
| LC-98 | Import duration | `Browser::NoteScan` keeps the scan ms (`ProjectBrowser.cpp:535`) | Partial | Scan only; per-asset import not timed |
| LC-99 | Script compile duration | - | Missing | - |
| LC-100 | Scene load duration | `Scene::LastStreamFrame` for streamed loads | Partial | No timing for plain loads; no Profiler scope (`Scene.cpp` scopes are Scripts and Physics only) |
| LC-101 | Memory allocated / released | `QueryProcessMemory`, `HeapInUseBytes`, `MemoryTracker` snapshots and `Diff` | Partial (DB-15) | Not tied to operations |
| LC-102 | Failed operations | `Scene::LastLoadError`, `Diagnostics` rows, Console | Partial | Not one list |
| LC-103 | Dependency bottlenecks | - | Missing | - |
| LC-104 | Exposed to editor, OkayScript, visual scripting, automation | Scenes API in `okay_api.json` (`name, load, load_over_time, add, unload, progress, is_loaded, object_count`); VS scene nodes (`ActionListOps.cpp`); automation `scene.open`, `play.start/stop/step/state` (`editor/AutomationEditor.cpp:198,742-750`) | Partial | No lifecycle status, events or timings in any of them |

## Summary

| Area | Done | Partial | Missing | Broken |
|---|---|---|---|---|
| 1 Start-up (LC-1..10) | 1 | 8 | 1 | 0 |
| 2 Project loading (LC-11..22) | 3 | 6 | 3 | 0 |
| 3 Scenes (LC-23..36) | 7 | 4 | 3 | 0 |
| 4 Script reload (LC-37..45) | 7 | 2 | 0 | 0 |
| 5 Play mode (LC-46..56) | 5 | 5 | 1 | 0 |
| 6 Asset refresh (LC-57..67) | 1 | 5 | 4 | 1 |
| 7 Resources (LC-68..74) | 2 | 4 | 1 | 0 |
| 8 Loading system (LC-75..83) | 4 | 5 | 0 | 0 |
| 9 Editor refresh (LC-84..89) | 3 | 2 | 1 | 0 |
| 10 Shut-down (LC-90..95) | 2 | 4 | 0 | 0 |
| 11 Diagnostics (LC-96..104) | 0 | 6 | 3 | 0 |

Counted by hand from the tables; "Done (by reading)" counted as Done.

## Plan: the first 8 steps, in dependency order

Rules for every step: extend what is named; delete what it replaces in the same PR (19c, 19d); one name, one home (19e:
the system is **Lifecycle**, home `engine/include/okay/Core/Lifecycle.hpp`, registry entry in feature map 15.15 and 1.4 in
the same PR); script names from our own words in `scripts/okay_api.json` (19g). Every test is headless on Linux and links
`okay::engine` (and `okay_editor_core` where the editor model is needed, as `test_editor_hooks` does).

**Step 1. The job system is the one that runs.** In `engine/src/Core/GameLoop.cpp` `BeginFrame`, pump the engine job
system's main-thread queue once a frame (an option, on by default). Player (`PlayerRun.cpp`) and editor (`main.cpp`) create
the pool at start (`SetEngineJobs`) and call `Shutdown(true)` before the renderers go. Move the project index
(`editor/ProjectBrowser.cpp:601`, raw thread) onto `EngineJobs()`; delete the thread code. Fixes LC-78, LC-91, part of
LC-75. Test `lifecycle_jobs`: a worker posts with `RunOnMainThread`, it runs inside the next `GameLoop::BeginFrame`;
`Shutdown(true)` cancels a queued job, waits for a running one, and nothing runs afterwards; the index finishes through
the pool (`asset_database` still passes).

**Step 2. One stage list for start-up and shut-down.** Move `SplashSteps` (`shared/SplashSteps.hpp`) into
`Core/Lifecycle.hpp` and fold `StartupMark` into it: a stage is {name, needs, start(), stop(), measured ms, heap before /
after, result}. Order from the topological sort that `ModuleRegistry::DependencyOrder` already has (move that sort into
one shared helper, used by both). Shut-down runs `stop()` in reverse. Weights for the progress bar are the ms measured
last run (kept beside `startup_report.txt`), so progress is real; the first run uses equal weights. Player and editor
register their existing blocks as stages (the code moves, it is not rewritten). `shared/Splash.hpp` and OkayConsole read
the same object. Fixes LC-1, LC-9, LC-10, LC-94, LC-97. Test `lifecycle_stages`: stages run in dependency order; a
failing stage skips the stages that need it and reports which; stop() runs in exact reverse of what started; progress
never goes down and reaches 1; timings and heap deltas are recorded.

**Step 3. Lifecycle events on `EngineBus`.** Publish `scene.loading/loaded/unloaded` (from `Scene` `RequestLoad`,
`BeginAsyncLoad`, `UnloadAdditive`), `play.entering/entered/stopping/stopped` (`EditorState::Play/Stop`),
`project.closing/opened` (`setProjectDir`), `assets.changed`, `scripts.reloaded`. Through `RunOnMainThread` when raised
off the main thread (needs step 1). Then the hand lists in `Play()` / `Stop()` become subscribers, and
`okayapi::ResetServices` subscribes to `play.stopped` and `project.closing`. Fixes LC-49, LC-35 (SC-8), LC-45. Add the
script hooks for scene events (SC-8). Test `lifecycle_events`: Play, a script calls `Store.set_global` and
`Events.listen`, Stop, Play: the store and listeners are empty; the event order for load, play and project switch is
exactly as listed.

**Step 4. Play mode options and restore.** `EditorState::PlayOptions` {restore selection, reset script services,
validate graphs, load audio before the first frame or on a job}; selection kept by GUID and restored after Stop and Load;
the click-frame work runs as stage-like steps on the job system where it can (ED-59). Fixes LC-54, LC-55, LC-88, part of
LC-48. Test `lifecycle_play`: the scene text after Stop equals the text before Play byte for byte; the selected GUID is
selected again; with every option on, `play_start_bench` click-frame time is not worse (2b speed rule).

**Step 5. One file-change service.** The `AssetDatabase` OS watch is the only watcher. A per-kind reload table
(textures: `InvalidateTextureCacheForFile`; shaders: what `ShaderFileWatch` does; scripts: compile once per file, then
`HotSwap` each user with the compiled result; visual graphs; `.okayui`; data assets) is called from the editor frame,
not from `DrawProject`. Delete the per-component polls and `ShaderFileWatch`'s own poll. Outside Play a changed script
updates the components' source (LC-37, LC-86). Fixes LC-57, LC-60, LC-38, LC-67. Test `lifecycle_watch`: in a temp
project, change a `.png`, an `.okayshader`, a script used by 20 objects and a `.okaygraph`; each handler runs once per
file (the script compiles once); an untouched texture keeps its handle and version.

**Step 6. Scene-owned resources.** Each load (handle) keeps the asset handles it took; meshes and audio go through
`AssetManager` handles (asset_pipeline steps 3-4, SC-17); unloading drops them; `MemoryTracker` gets mesh, audio and
script producers. Fixes LC-68, LC-69, LC-73. Test `lifecycle_resources`: load scene A additively, then unload:
`AssetManager::CachedCount()` and `textures::GetStats().count` return to the counts before; memory per load is reported.
GPU release (LC-70) stays Unverified until a GPU run.

**Step 7. The lifecycle record and its exposure.** `Lifecycle` keeps a ring of operations {kind, name, why (who asked),
start, ms, heap before / after, result, error}: stages, scene loads, imports, script compiles, Play enter / stop, project
switches. Shown as rows in the Profiler window (DB-18), failures as `Diagnostics` rows; automation commands
`lifecycle.status` and `lifecycle.history` (`editor/AutomationEditor.cpp`, schema in the registry snapshot); OkayScript
`Okay.Lifecycle.loading()`, `progress()` and scene events through `okay_api.json` (every language and visual scripts
get them from the one table). Fixes LC-96..LC-104. Test `lifecycle_record`: after a load, a failed load, a script compile
and a Play/Stop, the record has those four kinds with ms > 0 and the failure's error; `lifecycle.status` returns the same
through the automation registry.

**Step 8. The soak test** (below). It needs steps 1-6 for its counters to be meaningful; its harness can land with
step 1 in report-only mode.

## Soak test design (`lifecycle_soak`)

**Where:** `tests/test_lifecycle_soak.cpp`, linked with `okay::engine` and `okay_editor_core` (as `test_editor_hooks`).
Headless, software paths only, no GPU, no window. Cycles from `OKAY_SOAK_CYCLES` (default 100; nightly 1000). Also
run in the nightly ASan job, which turns use-after-free and leaks into failures.

**Fixture**, made in a temp folder: two projects. Project 1: scene A (200 objects; 20 with a Script that calls
`Store.set_global`, `Events.listen`, `after`/`every` timers; small generated PNG and OBJ files; one WAV; one
DontDestroyOnLoad object) and scene B (50 objects for additive loads). Project 2: one small scene.

**Cycles** (each N times, a fresh baseline taken after the first 10 to let caches warm up):
1. Scene switch: `SceneManager::LoadScene` A to B to A, `Update` until done.
2. Additive: `LoadSceneAsync(additive)` B, wait, `UnloadScene`; and once in five, unload while still loading (cancel).
3. Play/Stop: `EditorState::Play`, 30 `PlayFrame(1/60)`, `Stop`.
4. Script change: during Play, rewrite a script file and `hotreload::ReloadFile`; once in four, a version that does not
   compile.
5. Asset change: rewrite a PNG, run the change path (step 5), `textures::Pump`.
6. Project switch: `EditorState::Load` of project 2's scene then project 1's (`setProjectDir` both ways).

**Measured each cycle:**
- Heap: `okay::HeapInUseBytes()` (glibc `mallinfo2`, `Core/Memory.hpp:496`).
- Process: `okay::QueryProcessMemory()` `privateBytes` (Linux `RssAnon` from `/proc/self/status`, `Core/Memory.hpp:491`)
  and `residentBytes` (`VmRSS`). Reported, not a pass/fail: glibc keeps freed pages.
- Counts that must return to the baseline **exactly** after each cycle: live GameObjects (the instance table already has
  `Count()`, `Scene/ComponentListLogic.hpp`; add a read-only `GameObject::LiveCount()`), `scene.Objects().size()`,
  `AssetManager::Instance().CachedCount()` after `Purge()`, `textures::GetStats().count`, script listeners and program
  store size (an `okayapi` count function), `EngineBus` subscriber count, `Scheduler::Global()` active tasks,
  `JobStats` pending, `hotreload::History()` capped at 64, `MemoryTracker::Global()` category counts.
- Stale references: the instance ids and asset handles of the last cycle: `GameObject::FromInstanceId` must give null
  for every destroyed one; the editor selection is null or alive.
- Duplicates: `AssetManager::Report()` has no two entries with the same normalized key; one texture per name.

**What counts as a leak:** any count above not back to its baseline after a cycle; heap growth with a least-squares slope
over cycles 11..N above 4 KB per cycle, or a total above 2 MB (allocator noise stays below both; the numbers are a
starting guess, to be tuned from the first runs and written down); any `MemoryTracker::LeakSuspects()` entry; an ASan
report. A crash or a thrown exception fails the test with the cycle number and kind. The test prints a table per kind:
cycles, ms per cycle (min / avg / max), heap slope, final counts.

**Unverified-only (needs Windows or a GPU):** D3D11/12 start-up and shut-down order (LC-3), GPU texture re-upload
(LC-61), shader recompile on a GPU (LC-64), GPU mesh release (LC-70), the C# runtime load (LC-7), `ReadDirectoryChangesW`
watching (LC-57 on Windows), Windows memory numbers (`K32GetProcessMemoryInfo`, HeapWalk). The soak runs on Linux
software paths; a Windows run is a separate, manual step until CI has one.

## Soak test: results (2026-12-14, Linux, Release, headless)

`tests/test_lifecycle_soak.cpp`, registered as `lifecycle_soak`. Differences from the design above: live objects are
counted by looking up every instance id (no `GameObject::LiveCount()`: adding it to `GameObject.hpp` rebuilds every engine
file); the scene-switch world is a player-style `Scene` that ends each cycle; no OBJ model or `MemoryTracker` count yet.

Before the fixes it failed from cycle 1: Store.set values survived loading another scene and Stop; Store.set_global
values, 20 listeners and 120 more timer records per cycle survived Stop; heap slope 7.8 KB per cycle. After the fixes,
100 cycles, 6796 checks, 0 failures:

| kind | cycles | min ms | avg ms | max ms |
|---|---|---|---|---|
| scene switch (A, B, A) | 100 | 232 | 252 | 335 |
| additive load / unload | 100 | 1.6 | 2.6 | 5.0 |
| Play / Stop (30 frames) | 100 | 199 | 259 | 377 |
| script change in Play | 100 | 55 | 108 | 173 |
| asset change | 100 | 0.3 | 0.8 | 2.9 |
| project switch | 100 | 121 | 132 | 181 |

Counts at the baseline (cycle 10) and the end were equal: live objects 200, editor objects 200, cached assets 1, textures
1, program store 0, listeners 0, timers 0, EngineBus subscribers 1 (the PlaySession reset), Scheduler::Global 0, pending
jobs 0, hot reload history 64 (its cap). Heap (mallinfo2): slope 0.35 KB per cycle over cycles 11..100, growth 37.5 KB;
the limits stay at the design's starting guess (4 KB per cycle, 2 MB). VmRSS 53.5 MB to 53.9 MB (reported only).
Times were measured on a loaded 4-core machine. Not run: ASan, Windows, a GPU renderer.

## Conflicts and IP

None found. This page compares with Unity's documented, observable behaviour only (Enter Play Mode options,
DontDestroyOnLoad, additive scenes, domain reload); no Unity code or text was read. The plan's names are our own
(rule 19g).

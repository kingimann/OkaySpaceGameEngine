# 1. Core & scene (OkayCore)

The engine's spine: the main loop and clock, timers and tweens, the scene graph (Scene, GameObject, Transform, Component), scene loading and saving, prefabs, save games and prefs, localization, events and ECS, logging and profiling, the asset manager and asset database, and the runtime utilities, property registry and scene text tools that merged in waves 4 and 5.
Covers `engine/include/okay/Core` (56 headers, 45 sources in `engine/src/Core`), `Scene` (26 headers, 20 sources; `SceneSerializer.cpp` alone is about 9.0k lines) and three editor files (`ECS` was removed on 2026-11-22). The data layers for undo, debugging, optimization and testing live in `Debug`, `Optimize` and `Testing` (areas 22, 23, 27, 33).
Everything is on main. 2.851.0 is live: it holds 2.850.0 (#574 tools wave 2, #575 scene hierarchy, #578 core wave 5, #579 loop and time pass 1) plus #581 (loop and time pass 2), #582 (scene text tools know `gravity3`), #577 (editor layout redesign) and the feature map (#576). Merged after it: the scene graph wave (#586, 1.3), timers and tweens (#587, 1.2) and the third loop and time pass (#585, 1.1). Release 2.852.0 (draft PR #588) is being cut and will contain #585, #586 and #587. Nothing else is open in this area.

## 1. Core & scene (OkayCore)

### 1.1 Loop and time
- **System:** Game Loop and Time - Runs the game frame by frame and keeps the clock: frame time, time speed, pause and quit.
  Home: `engine/include/okay/Core/`. Entry: `engine/include/okay/Core/GameLoop.hpp`. Also called: OkayCore, Application, game loop, Time, delta time, time scale.
- **What:** The game loop and the global clock: how a frame starts, how long it lasted, how fast time runs, whether the game is paused or asked to quit, plus the seedable random generator, UTF-8 helpers, timers you poll and the save snapshot of the clocks. Three passes are on main: #579 (one frame driver, `GameLoop`, named clocks, hit stop, pause and quit reasons, random extras), #581 (frame stepping, capture, recording, statistics) and #585 (the player on `GameLoop`, cooldowns, clock ramps, time snapshot, loop console).
- **Parts:**
  - 1.1.1 Main loop - `Core/Application` - `Application::Run` is a thin loop on `GameLoop`; the terminal is closed by a destructor so a throwing component no longer leaves it raw; `Config::maxDelta`, `fixedStep`, `maxFixedSteps`, `catchExceptions`, `app.loop()`, `ExitCode()`; `Config::pacing` is `Pacing::Sleep` (default) or `Pacing::Limiter` (uses `FrameLimiter`, 1.18.7); options set on `loop()` before `Run` (capture, frame budget, statistics window) now stand; defaults to the console renderer (`sandbox/main.cpp`); the player and the editor's Play mode each run their own `GameLoop` (1.1.6)
  - 1.1.2 Global clock - `Core/Time` - DeltaTime, UnscaledDeltaTime, ElapsedTime (also as double), FrameCount, TimeScale (capped at 100), Frozen, SmoothDelta, SmoothedFPS, `FixedTime`/`InFixedStep`; a NaN, infinite or negative frame time counts as a 0 s frame
  - 1.1.3 Pause and quit flags - `Core/Game` - `Game::Paused/SetPaused/TogglePause` freeze time without touching the scale; `RequestQuit/QuitRequested/Reset` are read by the player and editor Play each frame
  - 1.1.4 Random generator - `Core/Random` - seedable xorshift stream with a shared instance, Range, Value, Gaussian, Shuffle, weighted pick, save/restore of the whole state; `Chance`, `Fork`, `SeedFromString`, `ThreadLocal` (#579) and `Random::LockShared()` to draw from the shared stream on another thread (#585)
  - 1.1.5 UTF-8 helpers - `Core/Utf8` - decode with replacement characters for bad bytes, length, offset, append; `IsValid`, `Sanitize`, `Prev` (backwards walk for a text cursor), `Substr`, `Truncate`, `TruncateBytes` (never cuts a character), `ToUtf16/FromUtf16`, `ToUtf32/FromUtf32`, `ToWide/FromWide` (#585); used by text drawing and localization
  - 1.1.6 Frame driver - `Core/GameLoop` - `GameLoop::BeginFrame(realSeconds)` cleans and clamps the frame time (0.25 s; a clamp only ever shortens a frame), counts hitches, fires OnPause/OnResume, steps Time and the clocks, runs `OnFixedUpdate` (up to 5 steps, at most `kMaxFixedStepsPerFrame` = 10000; the surplus is dropped, not owed), then `OnUpdate`/`OnLateUpdate`; `Alpha()` for smooth drawing; `BeginSession()` is a clean Play; `player/PlayerRun.cpp` runs on it since #585 (`maxDelta` 0.1, smoothing, `OnUpdate` gated on focus, `loop.BeginSession()` instead of `Game::Reset()`)
  - 1.1.7 Named clocks - `Core/Clock` - `Clock::Get("game")`, `"ui"` (real time, ignores pause), `"cinematic"` (real time, holds on pause) and your own channels, each with its own scale, pause and `Delta()`; `ClockSet::Global()` is ticked once a frame by the loop (and now in a built game, since the player uses `GameLoop`)
  - 1.1.8 Hit stop, time-scale ramps, real time - `Core/Time` - `Time::HitStop(seconds, scale)` freezes or slows on real time and composes with the script's time scale (up to 8 at once); `RampTimeScale(target, seconds)`; `RealtimeSinceStartup`, `UnixSeconds`, `FormatDuration`, `FormatClock`; `SetClockSources` test clock hook; `EffectiveTimeScale`
  - 1.1.9 Pause reasons, focus pause, quit reasons - `Core/Game` - `PushPause("menu")`/`PopPause` so two systems cannot un-pause each other, `SetPauseOnFocusLoss` + `NotifyFocus`, `RequestQuit(reason, code)`, `SetQuitGuard` (a veto, for "unsaved changes?"), `ForceQuit`, `ExitCode`, `BeginSession` (Reset plus time scale 1)
  - 1.1.10 Random extras - `Core/RandomExtras` - `rnd::PointInCircle/PointOnCircle/PointInRing/PointInSphere/PointInBox/Direction2D/Direction3D`, `DirectionInCone/DirectionInCone2D` (weapon spread), `PointInTriangle`, `Sign`, `ShuffleBag`, `WeightedTable` (with and without replacement), dice notation (`RollDice("2d6+3")`, `ParseDice("4d6kh3")`); works with `Random` and with `Rng` (1.1/36.7)
  - 1.1.11 Frame stepping, debug time scale, capture mode - `Core/GameLoop` - (#581) `RequestStep(n, dt)` advances a paused game exactly n frames, `SetDebugTimeScale` for slow motion or fast forward while debugging, `SetCapture(fps, frames)` makes every frame exactly 1/fps for screenshots and golden tests, `frameBudget`
  - 1.1.12 Frame recording and replay - `Core/FrameRecord` - (#581) `FrameRecorder`/`FramePlayer` and the small text file `okayframes 1` (checksummed, strict loader); a replay through a `GameLoop` with the same options reproduces `Time` values bit for bit (per docs and test names)
  - 1.1.13 Frame statistics and server tick pacer - `Core/FrameStats`, `Core/TickPacer` - (#581) `GameLoop::Stats()` keeps a 240-frame window (fps, 1% low, worst frame, hitches) and can sync into `Debug/FrameHistory`; `TickPacer` is the pacing arithmetic `DedicatedServer` uses (`engine/src/Net/DedicatedServer.cpp` includes it)
  - 1.1.14 Poll timers and clock ramps - `Core/Countdown`, `Core/Clock`, `Core/Stopwatch` - (#585) `Countdown` (`Start/Tick/Consume/Extend/Overshoot/Progress`, e.g. a jump buffer or a fuse) and `Cooldown` (`TryUse/Trigger/Reduce/Progress`, held fire is frame-rate independent), both with `Save/Load` through the save framework; `Clock::RampScale/Ramping/RampTarget/RampSecondsLeft/CancelRamp` and `Clock::Restore`; `Stopwatch::OnClock(name)` follows a named clock
  - 1.1.15 Save snapshot of clocks and random - `Core/TimeSnapshot` - (#585) `TimeSnapshot::Capture().AddRandom("loot", rng).Write(writer)` and `Read`, `Apply`, `ApplyRandom` put every clock's scale, pause, elapsed time and ramp, the gameplay time scale and named random streams into a save document; `ElapsedTime`, `UnscaledTime` and `FrameCount` are deliberately not restored
  - 1.1.16 Frame-stat export and loop console - `Core/FrameStats`, `Core/LoopConsole` - (#585) `FrameStats::ToCsv/SaveCsv`; `LoopConsole(loop, prefix)` registers `time.stats`, `time.stats_csv`, `time.scale`, `time.debug_scale`, `time.pause`, `time.step` on the console (`Core/Console`, 1.18.1)
- **Code:** `Core/Application`, `Core/Game`, `Core/Time`, `Core/Random`, `Core/Utf8`, `Core/GameLoop`, `Core/Clock`, `Core/RandomExtras`, `Core/FrameRecord`, `Core/FrameStats`, `Core/TickPacer`, `Core/Countdown`, `Core/TimeSnapshot`, `Core/LoopConsole`, `Core/Stopwatch`
- **API:** `Application::Config`, `Application::Run`, `GameLoop::BeginFrame`, `GameLoop::Alpha`, `GameLoop::RequestStep`, `SetDebugTimeScale`, `SetCapture`, `Clock::Get`, `Clock::RampScale`, `Time::DeltaTime`, `Time::SetTimeScale`, `Time::HitStop`, `Time::RampTimeScale`, `Time::SmoothDelta`, `Game::SetPaused`, `Game::PushPause`, `Game::RequestQuit(reason, code)`, `Game::SetQuitGuard`, `Random::Shared`, `Random::LockShared`, `Random::Range`, `rnd::PointInCircle`, `rnd::DirectionInCone`, `ShuffleBag`, `WeightedTable`, `RollDice`, `utf8::Next`, `utf8::Sanitize`, `FrameRecorder`, `FramePlayer`, `FrameStats::ToCsv`, `TickPacer`, `Countdown`, `Cooldown`, `TimeSnapshot::Capture`, `LoopConsole`
- **Editor:** Play runs on `GameLoop` like the player (`EditorState::PlayFrame`, `editor/EditorFrameTick.hpp` `oked::StepSimulation`), so `Time.timeScale`, hit stops, ramps and the `Clock` channels work in editor Play; the toolbar has Pause (`Game::PushPause("editor")`), Step (`GameLoop::RequestStep`, 1/60 s), Run N frames, slower/faster debug time scale and the FPS label (`FrameOverlay::FpsLabel`)
- **Docs:** `docs/gameplay/making_a_game.md`, `docs/engine/core_runtime.md`, `docs/engine/loop_and_time.md`
- **Tests:** `timescale`, `time_pause`, `random`, `core_features`, `core_fixes`, `utf8`, `game_loop`, `clock`, `time_extras`, `game_state`, `random_extras`, `application_loop`, `loop_audit2`, `loop_audit3`, `frame_step`, `capture_mode`, `frame_record`, `frame_stats`, `tick_pacer`, `loop_player_style`, `frame_pacing`, `countdown`, `time_snapshot`, `editor_hooks`, `okayui_frametick`
- **Status:** Works - three passes merged (#579, #581, #585), covered by deterministic tests with fake frame times and, per the docs, a randomized comparison of `TickPacer` with the old server code; read `docs/engine/loop_and_time.md`, the `GameLoop`, `Clock`, `Countdown`, `TimeSnapshot`, `LoopConsole`, `Application` and `Utf8` headers and `player/PlayerRun.cpp`'s loop on main (the .cpp files were not read in depth); 11 + 13 + 4 bugs fixed across the passes (NaN time, hit stop, pause un-pausing, raw terminal after an exception, a clamp that lengthened a frame, options on `loop()` lost by `Run`, a tiny `fixedStep` that hung the loop)
- **Open:** `Game::TogglePause()` only flips its own manual reason, so it cannot release a pause another system holds (by design of pause reasons); `Random::Shared()` is not thread safe (use `LockShared()` or `ThreadLocal()`); `Application` sleeps for pacing unless `Config::pacing` is `Limiter`; rule: `Okay.hpp` must not expose `okay::Clock` (a program with its own `Clock` and `using namespace okay` broke `test_save_scene` once; `Stopwatch::OnClock` is defined in `Core/Clock.hpp` and `ClockCursor::Take` takes numbers for that reason). Re-checked 2026-11-21: editor Play on `GameLoop` with `BeginSession` in Play/Stop, and the dedicated server's `Game::BeginSession`, are on main (test `editor_hooks`)
- **Related:** 1.2, 1.7, 1.10, 1.18, 6.4, 8.1, 16.5, 36.7, 15.14
- **Words:** Application, Game, Time, GameLoop, Clock, deltaTime, time scale, slow motion, hit stop, freeze frame, pause, pause reason, quit, quit guard, frame rate, FPS, hitch, fixed timestep, frame step, capture mode, frame recorder, frame statistics, 1% low, TickPacer, Countdown, Cooldown, cooldown, jump buffer, coyote time, Stopwatch, clock ramp, TimeSnapshot, LoopConsole, time.scale, LockShared, Random, seed, shuffle bag, weighted table, dice, cone spread, UTF-8, Sanitize, game loop
- **Seen as:** movement judders although the frame rate looks steady; slow motion or pause does not stop something; slow motion and hit stop do nothing in the editor's Play mode; the game keeps running after Quit; the same "random" result every run; a menu freezes during pause; a pause menu and a cutscene un-pause each other; the game jumps ahead after a window drag; a weapon fires at a different rate at 30 and 144 fps; reloading a save re-rolls a chest
- **Ask me like:** "Pause freezes the timers but my menu animation should keep running, which time do I use?"; "Add a seeded random so the loot rolls are the same on every run"; "Freeze the game for 80 ms when the player is hit"; "Give the weapon a 0.25 s cooldown"; "Switch the editor's Play mode to GameLoop"

### 1.2 Timers and tweens
- **System:** Timers and Tweens - Does something after a delay or every few seconds, and slides a value smoothly from one number to another.
  Home: `engine/include/okay/Core/`. Entry: `engine/include/okay/Core/Tween.hpp`. Also called: Scheduler, Tween, TweenAnimation, Countdown, easing.
- **What:** Do something after a delay, every N seconds, or animate a value over time with easing, from C++, scripts or the Inspector; timers can follow a named clock and die with the object they act on, eases can be written as text, any property can be tweened and springs follow a moving target.
- **Parts:**
  - 1.2.1 Scene scheduler - `Core/Scheduler` - `Invoke`, `InvokeRepeating`, `Tween(duration, onUpdate, onComplete)`; options for unscaled time, tag, owner, clock and object; Cancel, CancelByTag/Owner/Object, SetPaused, SetPausedByTag/Owner, SetInterval, Remaining, CountByTag; safe to call from inside a callback; elapsed time kept in double; a backlog runs at most `kMaxCatchUp` (4096) times per update; a throwing callback drops only its own task (the first exception is rethrown after the update)
  - 1.2.2 Global scheduler - `Core/Scheduler` - `Scheduler::Global()` survives scene loads and Play restarts; ticked once per frame by `Scene::Update`; a callback that captures a scene object says so with `Options::object`
  - 1.2.3 Tween engine - `Core/Tween` - DOTween-style `Tweener`, `ValueTween`, `CustomTween`, `TweenSequence`; chainable SetEase/SetDelay/SetLoops (Restart, Yoyo, Incremental), callbacks, Play/Pause/Kill/Goto; NaN, infinite or negative times cannot poison a tween
  - 1.2.4 Tween shortcuts - `Core/Tween` - `TweenManager` Move, Scale, Rotate, Punch*, Shake*, Jump, Path, ColorTo, Fade, AnchorPos, SizeDelta, Text, Counter; killed when their target object is destroyed; a shortcut that cannot make a tween returns an inactive one
  - 1.2.5 No-code tween component - `Components/TweenAnimation` - a tween set up in the Inspector that plays at scene start or by id from a script; has `clock` and `easeCurve` fields (saved as an optional tail, old files unchanged); removing the component ends its tween
  - 1.2.6 Easing curves - `Math/Easing` - the `Ease` enum and `Easing::*` functions (see 36.3)
  - 1.2.7 Task owners - `Core/Scheduler` - `Options::object` (the `GameObject` a task acts on: dropped silently when it dies or its scene unloads) and `Options::alive` (any predicate), `CancelByObject`, `PurgeDeadOwners`; the visual-script `tween_move`, `tween_scale`, `shake`, `punch_scale`, `tween_rotate`, `tween_color`, `fade`, `flash` instructions use it
  - 1.2.8 Clock channels - `Core/Scheduler`, `Core/Tween`, `Core/ClockCursor` - `Options::clock`, `Tweener::SetClock`, `SetClockSet` make a task or tween follow `Clock::Get("ui")` or your own channel; `ClockCursor` reads what a clock advanced; the scheduler self-ticks the global `ClockSet` once per `Time::FrameCount()` when the host does not run `GameLoop`
  - 1.2.9 Debug view - `Core/Scheduler`, `Core/Tween` - `Scheduler::Tasks()`/`Dump()` and `TweenManager::Dump()` give a text list of live tasks for an overlay; the editor's Timers window (View > Panels > Timers, `editor/main.cpp`) shows it, drawn by OkayUI only (`okayui/screens/OkayUIEditorPanels.cpp` `DrawTimers`)
  - 1.2.10 Ease curves as data - `Math/Easing` - `Easing::ToName/FromName`, `CubicBezier`, `Steps`, `EaseCurve` (parses and writes `cubic-bezier(...)`, `steps(n)`, `ease-in-out`, preset names); `Tweener::SetEaseBezier/SetEaseSteps/SetEaseCurve/SetEaseSpec`
  - 1.2.11 Tween any property - `Core/Tween` - `DOTween::Property(go, "Light.intensity", PropertyValue, duration)` writes through the property registry (1.19); script `tween_prop(path, to, dur[, ease][, "done"])`, `tween_clock(id, channel)`, and `tween_ease` and the ease argument of `tween_*` accept curve text
  - 1.2.12 Springs - `Math/Spring` - `Spring::Step`, `StepCritical`, `StepVec2/3`, `StepCriticalVec2/3`, `StepAngle`, `StepQuat`, `StepQuatCritical` and a `Spring` state object; closed-form, so one big step equals many small ones
- **Code:** `Core/Scheduler`, `Core/Tween`, `Core/ClockCursor`, `Components/TweenAnimation`, `Math/Easing`, `Math/Spring`
- **API:** `Scene::scheduler()`, `Scene::tweens()`, `Scheduler::Global`, `Scheduler::Options`, `CancelByObject`, `Scheduler::Dump`, `Tweener::SetEase`, `SetEaseSpec`, `SetClock`, `TweenManager::Move`, `DOTween::Property`, `TweenSequence`, `EaseCurve::Parse`, `Spring::StepCritical`, script `tween_play_id`, `tween_prop`, `tween_clock`
- **Editor:** Tween Animation component in the Inspector (editor/main.cpp, with an ease preview for the preset eases); no inspector fields for `clock` or `easeCurve` yet
- **Docs:** `docs/engine/timers_and_tweens.md`
- **Tests:** `scheduler_reentry`, `scheduler_hardening`, `scheduler_owner_clock`, `timers_tweens`, `tween`, `tween_edges`, `tween_features`, `easing`, `spring`
- **Status:** Works - merged in #560 and hardened in #587 (15 bug fixes); read `Scheduler.hpp`, `Tween.hpp`, `ClockCursor.hpp`, `Easing.hpp`, `Spring.hpp`, `TweenAnimation.hpp` and `docs/engine/timers_and_tweens.md` on main (the .cpp files were not read in depth); tests cover re-entrancy, loops, big steps, time scale, lifetimes, owners, clock channels and edge numbers (per test names)
- **Open:** no inspector fields for `clock` and `easeCurve` (editor hook: a Clock combo from `ClockSet::Global().Names()` plus an ease-curve text field previewed with `EaseCurve::Parse/Evaluate`); no visual-script nodes for named or bezier eases or springs; no overlay for `scene.scheduler().Dump()` / `tweens().Dump()`; the editor's script autocomplete list does not know `tween_clock` and `tween_prop`; `Scheduler` handle lookups are a linear scan (cancel big groups by tag or owner); the tween's `float` time loses precision on endless tweens after many hours; the editor's Play loop does not tick the `ClockSet` (the player does since #585, and the scheduler's self-tick covers channel use in the meantime; ticking it belongs to 1.1); scene timers die with the scene by design; behaviour changes: negative, NaN and infinite frame times count as 0, a throwing callback ends its task, `SetEase` clears a custom ease curve
- **Related:** 1.1, 1.3, 1.19, 36.3, 12.4, 13.7
- **Words:** Invoke, InvokeRepeating, timer, delay, cooldown, Scheduler, Tween, DOTween, ease, yoyo, punch, shake, TweenAnimation, easing, coroutine alternative, cubic-bezier, steps, EaseCurve, spring, SmoothDamp, critical damping, tween_prop, tween_clock, DOTween::Property, CancelByObject, owner, ClockCursor
- **Seen as:** a delayed action never fires after a scene change; a tween keeps going after its object was deleted; an animation runs during pause when it should not (or the reverse); a timer fires on a destroyed object; a UI tween freezes with the game pause; a camera follow overshoots or lags
- **Ask me like:** "Make the door slide open over half a second with an ease-out"; "Cancel every timer tagged `wave` when the player dies"; "Tween this light's intensity by name"; "Make the menu slide ignore the pause"

### 1.3 Scene graph
- **System:** Scenes and Objects - Holds every object in a level with its position, parent and parts, runs their start and update steps, and checks a level for mistakes.
  Home: `engine/include/okay/Scene/`, `engine/src/Scene/`. Entry: `engine/include/okay/Scene/Scene.hpp`. Also called: scene graph, GameObject, Transform, Component, scene hierarchy.
- **What:** The object model: a Scene owns GameObjects, each with a Transform and components; layers and tags classify them and a layer matrix decides which colliders interact. Deep hierarchies (a 100000-deep parent chain), the Transform and spawn API, and the project tag and layer lists were hardened and extended in #586.
- **Parts:**
  - 1.3.1 Scene container - `Scene/Scene` - create, find, instantiate, destroy objects; sibling order; `FindObjectsOfType`; `Instantiate` overloads (position and rotation, parent, `worldPositionStays`), `Duplicate` (same parent and local pose, `UniqueName` "Cube (1)"), `DestroyImmediate`, `WorldBounds(go, includeChildren)`, `FindGameObjectsWithName/OnLayer`, `CountWithTag/OnLayer`, `UnlistedTags`, `ReplaceTag`; per-scene `renderSettings`, physics worlds, `fixedTimeStep`, `mainCamera`, scheduler and tween manager
  - 1.3.2 GameObject - `Scene/GameObject` - name, active (own switch; `ActiveInHierarchy()` is the effective one, 1.17), tag, layer, static flag, persistent `Guid()`, `InstanceId()`, Add/Get/RemoveComponent, `SetLayer(layer, includeChildren)`, `Path()`, `CompareTag`, first-person viewmodel flags, `transient` objects that are never saved (and neither is anything below them)
  - 1.3.3 Transform - `Scene/Transform` - local and world position/rotation/scale, cached world matrix, `SetParent` that keeps world pose, refuses cycles, destroyed and cross-scene parents; `GetChild`, `Find("A/B")`, `FindDeep`, `IsChildOf`, `Root`, `Depth`, `DetachChildren`, `SetAsFirstSibling/LastSibling`, `PlaceBefore/PlaceAfter`; `Space {Local, World, Self}` with `Translate`/`Rotate`, `RotateAround`, `TransformPoint/Direction/Vector`; world walks are loops, not recursion
  - 1.3.4 Component base - `Scene/Component` - Awake, Start, Update, LateUpdate, native `FixedUpdate` (#575), OnEnable/OnDisable, OnDestroy, 2D/3D collision and trigger messages, OnMouse*, `ExecutionOrder`, owned parts
  - 1.3.5 Layers and collision matrix - `Scene/Layers` - 32 layers with editable names (`SetName`, `ClearName`, `NameToLayer`, `ResetNames`, `Mask({...})`, `MaskToList`, `MaskFromList`); the 32x32 collision matrix lives on the Scene (`SetLayerCollision`, saved as `layermatrix`) with `ApplyLayerCollisionPreset(Everything | Nothing | SameLayerOnly)`, `SetLayerCollisionGroups`, `SetLayerCollisionByName`, `DisabledLayerPairs`; a saved layer outside 0-31 is stored modulo 32 with a warning; the matrix and raycast masks read each collider's own `layer`, and `GameObject::SetLayer` (the Inspector's Layer, script `set_layer`) moves the object's colliders that were on its old layer with it, while a collider set to another layer keeps it; a collider layer outside 0-31 in a scene file is stored modulo 32 with a warning
  - 1.3.6 Tags - `Scene/Tags` - `TagString` with a tag index for fast `FindWithTag` (every mutating string call counts as a change), project tag list (`Tags::Add`, `Remove`, `Rename`, `Strict`, `WhyInvalid`, `IsBuiltin`, `Index`, at most `kMaxCustom` = 1000), `GameObject::SetTag`
  - 1.3.7 Simple behaviours - `Components/Mover`, `Components/Spinner`, `Components/Lifetime` - constant movement (`space` Local by default), constant spin (`space` Self by default; one rotation about the velocity axis, so frame-rate independent), self-destroy timer (`SetElapsed`, `Restart`, saves the seconds already lived) without scripting; NaN velocity is ignored
  - 1.3.8 Project tag and layer lists - `Scene/ProjectLists` - (#586) `ProjectLists::Write/ApplyLine/Apply/Load/Save/Reset` read and write `tag=`, `strict_tags=` and `layer_name_N=` lines of `project.okayproj` and keep every other line; bad lines are skipped; included by `Okay.hpp`; the editor does not call it yet
- **Code:** `Scene/Scene`, `Scene/GameObject`, `Scene/Transform`, `Scene/Component`, `Scene/Layers`, `Scene/Tags`, `Scene/ProjectLists`, `Components/Mover`, `Components/Spinner`, `Components/Lifetime`
- **API:** `Scene::CreateGameObject`, `Scene::Find`, `Scene::FindWithTag`, `Scene::Instantiate`, `Scene::Duplicate`, `Scene::UniqueName`, `Scene::WorldBounds`, `GameObject::AddComponent<T>`, `GameObject::SetLayer`, `Transform::SetParent`, `Transform::GetChild`, `Transform::Find`, `Transform::Translate(delta, Space)`, `Transform::RotateAround`, `Layers::NameToLayer`, `Layers::SetName`, `Scene::SetLayerCollision`, `Scene::ApplyLayerCollisionPreset`, `Tags::Add`, `Tags::Rename`, `Scene::ReplaceTag`, `ProjectLists::ApplyLine`, `Mover::space`
- **Editor:** Hierarchy and Inspector (15.1, 15.2); layer picker on the Camera culling mask and object layer fields (editor/main.cpp)
- **Docs:** `docs/gameplay/making_a_game.md`, `docs/gameplay/cameras.md`, `docs/engine/core_runtime.md`, `docs/engine/scene_hierarchy_search.md`, `docs/engine/scene_serializer.md`, `docs/engine/scene_management.md`
- **Tests:** `scene`, `structure_version`, `transform_input`, `remove`, `parent_cycles`, `layers`, `layers_tags_cameras`, `subtree`, `scene_pointer`, `scene_defaults`, `gravity`, `gameplay`, `scene_hierarchy_search`, `deep_hierarchy`, `transform_graph`, `scene_graph_audit`, `layers_tags_project`, `scene_spawn`, `mover_spinner_lifetime`
- **Status:** Works - merged in #570, #575 and #586 (16 bug fixes); read `Transform.hpp`, `Scene.hpp`, `GameObject.hpp`, `Layers.hpp`, `Tags.hpp`, `ProjectLists.hpp`, `Mover.hpp`, `Spinner.hpp`, `Lifetime.hpp` and the docs on main (the .cpp files were not read in depth); fixed: a 60000-deep chain crashed, `ActiveInHierarchy` stopped at 4096 parents, `RemoveComponent` held an iterator across `OnDisable`, `tag.clear()` left a stale tag index, root reordering did not bump `StructureVersion()`, a scene saved with a NaN could not be opened
- **Open:** the editor still keeps its own tag list (`g_project.customTags`, a preset list) and does not call `Tags::*` or `ProjectLists` (editor hook in `docs/gameplay/cameras.md`: `LoadProjectSettings` calls `ProjectLists::ApplyLine`, `SaveProjectSettings` appends `ProjectLists::Write()`, a layer-name box uses `Layers::SetName`/`ClearName`, tag rename uses `Tags::Rename` + `Scene::ReplaceTag`); `EditorState::DuplicateSelected` should use `Scene::Duplicate` (a duplicate of a child becomes a root at the child's local pose today); component order is still not saved (evaluated, reasons in `docs/engine/scene_serializer.md`); `InverseTransformPoint` on a zero-scale object returns the world point (`Mat4::Inverse` returns identity for a singular matrix, per its comment); not verified, from the #586 notes: a 100000-deep chain costs O(n*depth) per frame in Update/Start (`ActiveInHierarchy` per component) and destroying one parent with hundreds of thousands of children is quadratic; calling `Clear()` or `LoadFromFile` from inside a component's `Update` frees the running object (`RequestLoad` is the safe call); behaviour changes: a multi-axis `Spinner` turns differently, `SetParent` refuses destroyed and cross-scene parents, anything under a transient object is no longer saved or cloned, `Lifetime` saves `elapsed`
- **Related:** 1.4, 1.5, 1.17, 2.10, 6.1, 6.2, 15.1
- **Words:** Scene, GameObject, Transform, Component, Behaviour, hierarchy, parent, child, layer, tag, FindWithTag, layer matrix, collision matrix, collision preset, layer name, project tags, strict tags, project.okayproj, ProjectLists, static, Mover, Spinner, Lifetime, Instantiate, Duplicate, UniqueName, DestroyImmediate, WorldBounds, Space.Self, RotateAround, deep hierarchy, scene graph
- **Seen as:** a child jumps when re-parented; two objects pass through each other (or collide) unexpectedly; "find by tag" returns the wrong object after a tag change; a parent cycle is refused; a very deep hierarchy crashed or hung; a duplicated child lands at the scene root; a scene file with a stray NaN would not open; a spinner turns differently at different frame rates; a custom tag or layer name is lost on restart
- **Ask me like:** "Stop layer 3 colliding with layer 4"; "Why does `SetParent` change the child's local position?"; "Name layer 8 Enemy and save it with the project"; "Duplicate the selected child under the same parent"

### 1.4 Scene lifecycle
- **System:** Scenes and Objects
- **What:** What happens when objects are created, switched on and off, destroyed and when scenes are loaded, replaced, added next to each other or streamed in over several frames.
- **Parts:**
  - 1.4.1 Start and enable events - `Scene/Scene`, `Scene/Component` - Start waits until a component is enabled on an active object; OnEnable/OnDisable alternate and are delivered at the start of the next frame
  - 1.4.2 Destroy - `Scene/Scene` - `Destroy` queues the whole subtree, `Destroy(go, seconds)` delays it (zero, negative and NaN destroy at once), `DestroyImmediate(go)` frees now (#586; from inside an Update or a callback it only queues, because freeing components under a running loop is not safe), `FlushDestroyed` runs at the end of the frame; `RemovalWatch` lets physics skip removed components
  - 1.4.3 Scene manager and build list - `Scene/SceneManager` - `AddScene`, `LoadScene`, `LoadSceneByName`, `LoadNextScene`, `ReloadScene`, `ActiveIndex`; loads are deferred to the end of the frame via `Scene::RequestLoad`
  - 1.4.4 Async and additive loads - `Scene/Scene`, `Scene/SceneSerializer` - `BeginAsyncLoad` builds N objects per frame (`SceneLoadJob`), progress callbacks, additive merge with offset, `UnloadAdditive`
  - 1.4.5 DontDestroyOnLoad - `Scene/Scene` - kept objects and children are taken out before a replacing load and put back with the same ids
  - 1.4.6 Component rules - `Scene/GameObject` - `RequireComponent<T, Req>()` and `DisallowMultipleComponent<T>()` applied inside `AddComponent`, the loader and the editor's Add Component
  - 1.4.7 Scene Manager window - `editor/SceneManagerPanel.*` - project scenes with Create, Open, Duplicate, Rename and Delete, build order and on/off, saved per project and published to the engine SceneManager
- **Code:** `Scene/SceneManager`, `Scene/Scene`, `Scene/Component`, `Scene/GameObject`, `editor/SceneManagerPanel.*`
- **API:** `SceneManager::LoadSceneAsyncByName`, `Scene::AsyncLoadOptions`, `Scene::RequestLoad`, `Scene::DontDestroyOnLoad`, `RequireComponent`, `Component::OnEnable`
- **Editor:** View > Panels > Scene Manager (`editor/SceneManagerPanel.*`); Build Settings edits the same list (15.7)
- **Docs:** `docs/engine/scene_management.md`, `docs/gameplay/making_a_game.md`
- **Tests:** `scene_lifecycle`, `scenemanager`, `scene_load`, `scene_load_pool`
- **Status:** Works - merged in #558 and #570; read `Scene.cpp` (Update order) and `SceneManager.hpp`; the Loading Screen component's `asyncLoad` calls `SceneManager::LoadSceneAsyncByName` (re-checked 2026-11-22, `Components/LoadingScreen.hpp`); the Spawner, `Lifetime`, `Projectile3D`, `DebrisPool` and the script `pool_*` calls use `ObjectPool` (1.13)
- **Open:** no editor or engine caller of `RequireComponent` outside tests (grep); since #575 unload runs OnDisable/OnDestroy for every awakened component, `Scene::LastLoadError()` keeps the reason a load failed and `ActiveIndex` moves only after a successful load (1.17)
- **Related:** 1.5, 1.13, 12.8, 15.7
- **Words:** SceneManager, LoadScene, build list, scenes in build, async load, additive, unload, DontDestroyOnLoad, Awake, Start, OnEnable, OnDisable, RequireComponent, loading screen, scene manager, object pool, object pooling, Scene Manager panel
- **Seen as:** loading a scene crashes or loses things; Start runs before the object is ready; the loading bar jumps from 0 to 100; an object survives (or does not survive) a scene change
- **Ask me like:** "Load Level2 in the background and show progress, then switch"; "Keep the music player alive across scenes"

### 1.5 Scene serializer
- **System:** Scene Files - Writes a level to a readable text file and reads it back, and copies or merges objects.
  Home: `engine/include/okay/Scene/`, `engine/src/Scene/`. Entry: `engine/include/okay/Scene/SceneSerializer.hpp`. Also called: SceneSerializer, scene serializer, .okayscene, scene text format.
- **What:** Reads and writes the human-readable `okayscene` text format (version 3), clones objects, merges scenes and records what a round trip keeps.
- **Parts:**
  - 1.5.1 Save and load - `Scene/SceneSerializer` - `Serialize`, `SaveToFile`, `Deserialize`, `LoadFromFile`; `kSceneFormatVersion = 3`; packed (obfuscated) files are unpacked on read
  - 1.5.2 Safe loading - `Scene/SceneSerializer` - all-or-nothing: a bad or cut-short file leaves the live scene untouched; counts are bounded; records from a newer build are skipped with warnings
  - 1.5.3 Merge and chunks - `Scene/SceneSerializer` - `MergeFromText/File` adds a scene next to the host, roots offset, objects tagged with `sourceScene`
  - 1.5.4 Stable ids and flags - `Scene/SceneSerializer` - `guid`, `sibling` order, `active`, per-component `compoff` records (see docs/engine/scene_serializer.md)
  - 1.5.5 Component serializer registry - `Scene/ComponentSerializer` - register a record name with a writer and reader instead of growing the long if/else chain; `trailrenderer` is the first user; `RegisterFromProperties(type)` saves a component from its `PropertyRegistry` entry as named `key=value` fields (reorder-safe, unknown keys skipped with a warning), so a new component needs no branch: `checkpointtrigger`, `timeddestroy`, `netavatarmotion` use it
  - 1.5.6 Asset path collection - `Scene/SceneSerializer` - `CollectAssetPaths` lists the textures, sounds and files a scene needs so Build Game can copy them
  - 1.5.7 Canonical text - `Scene/SceneText` - (#578) a tolerant parser of scene and prefab text that never builds a Scene; `SceneText::Canonicalize` gives equal scenes equal text (layout, number spelling, record order, object numbering) and leaves anything it does not understand alone; knows the `gravity3` record since #582; helper sources `engine/src/Scene/SceneTextDetail.*`
  - 1.5.8 Structural diff - `Scene/SceneDiff` - (#578) `SceneDiff::Compute/Apply`: added, removed, modified objects, renames, reparents, per-record and per-field changes, as text or JSON (see 28.2)
  - 1.5.9 Three-way merge - `Scene/SceneMerge` - (#578) `SceneMerge::Merge(base, ours, theirs)` with policies Mark, PreferOurs, PreferTheirs and a conflict report; the merged text always loads (see 28.4)
  - 1.5.10 Format migration - `Scene/SceneMigration` - (#578) `MigrateToCurrent`, a registry of `N -> N+1` steps, `MigrateThroughEngine` for upgrades that need component classes (see 25.3)
  - 1.5.11 Unity project import - `Scene/UnityFiles` - reads a Unity project's text scenes (`.unity`), templates (`.prefab`, with the scene's changes and stand-ins) and materials (`.mat`) and makes the same objects: names, on/off, tags, layers, parents, position / rotation / size (mirrored on Z: Unity's camera looks down +Z, ours down -Z), the built-in shapes, colour / texture and its repeat / normal map / metallic / smoothness / glow, the scene's fog and light from the sky, cameras, lights, 3D bodies, box / sphere / capsule / mesh colliders and sounds; meshes from model files through our own model readers (3.6; FBX, glTF, OBJ, STL ...), turned a half turn about Y because Unity mirrors X when it imports a model (unverified against a real Unity project), stored in the scene; a model placed as a template instance comes in as its tree of objects with the instance's name, position, rotation and size; `ImportProject` writes every scene as an `.okayscene` at the same path and copies the textures, sounds and models they use; `okay scene import-unity <folder> [--to FOLDER]`. In the editor: File > Import Unity Project... (`editor/UnityImportUI`), which asks before it replaces a scene. Lights are turned to shine the way Unity's do (ours shine along +Z, our cameras look along -Z; on a child object when the light's object has other parts), Unity's default sky becomes our default sky, and scenes keep full paths to their files. Switched-off parts stay off; a character controller becomes its capsule collider. Reads Unity 6's names for the body drags as well as the old ones. Not converted, and listed in its report: texture offsets, ambient light set by colour, sky materials, C# scripts (they use Unity's script API), changes to parts inside a placed model, which part of a many-part model a mesh means (the whole model is used), UI layout, binary-saved files and other components. Written from the YAML 1.1 spec and the files' text layout, no Unity code
- **Code:** `Scene/SceneSerializer`, `Scene/ComponentSerializer`, `Scene/SceneText`, `engine/src/Scene/SceneTextDetail.*`, `Scene/SceneDiff`, `Scene/SceneMerge`, `Scene/SceneMigration`, `Scene/UnityFiles`
- **API:** `SceneSerializer::Serialize`, `SceneSerializer::LoadFromFile`, `SceneSerializer::MergeFromFile`, `ComponentSerializerRegistry::Register`, `ComponentSerializerRegistry::RegisterFromProperties`, `SceneLoadJob`, `SceneText::Canonicalize`, `SceneDiff::Compute`, `SceneMerge::Merge`, `SceneMigration::MigrateToCurrent`
- **Editor:** File menu Save/Open (15.9); the same serializer feeds undo snapshots, copy/paste and prefab files; no window uses the text tools (1.5.7-1.5.10) yet
- **Docs:** `docs/engine/scene_serializer.md`, `docs/engine/prefabs.md`, `docs/engine/scene_diff_merge.md`
- **Tests:** `unity_files`, `serialize`, `registry_serializer`, `scene_safe_load`, `scene_records`, `scene_ids_prefabs`, `parent_cycles`, `assets`, `scene_canonical`, `scene_diff`, `scene_merge`, `scene_migration` (they share `tests/scene_text_testkit.hpp`, a seeded random scene generator)
- **Status:** Works - merged in #553 and #570; read `SceneSerializer.hpp` and `ComponentSerializer.*`; the long `SceneSerializer.cpp` still carries most components in one if/else chain; covered by the tests below; the text tools of #578 are library code with tests that include random-scene and fuzz cases (per docs and test names). Every component instance on an object is saved and loaded, in stored order (two colliders, two lights, two sprites, and the rest); a file with one of each is unchanged, and an older file still loads
- **Open:** file splitting (19.4); #575 added `ValidateFile`, shortest-round-trip floats and `gravity3` (1.17); no editor or command-line use of the diff, merge, canonical and migration tools (28)
- **Related:** 1.4, 1.6, 1.14, 15.9, 19.4, 28
- **Words:** Unity import, import Unity project, .unity, .prefab, .mat, UnityYAML, PrefabInstance, okayscene, serializer, SceneSerializer, save scene, load scene, merge, text format, guid, ComponentSerializerRegistry, CollectAssetPaths, gravity, scene file, canonical form, Canonicalize, scene diff, three-way merge, merge conflict, scene migration, SceneText
- **Seen as:** a scene file will not open or opens half-empty; a component's settings are lost after save and load; two scenes will not merge cleanly
- **Ask me like:** "Add my new component to the scene file without touching the big chain"; "Keep two colliders on one object through save and load"

### 1.6 Prefabs and templates
- **System:** Prefabs - Saves an object as a reusable file you can place many times; changing the file changes every copy.
  Home: `engine/include/okay/Scene/`. Entry: `engine/include/okay/Scene/SceneTemplates.hpp`. Also called: scene templates, prefab variants, nested prefabs.
- **What:** Reusable objects saved as `.okayprefab` files and the starter worlds, players and UI screens the editor creates from templates.
- **Parts:**
  - 1.6.1 Prefab files - `Scene/SceneSerializer` - `SaveObjectToFile`, `InstantiateFromFile`, `Instantiate`; an instance remembers `prefabSource`
  - 1.6.2 Prefab overrides - `Scene/SceneSerializer`, `Scene/GameObject` - `CapturePrefabOverrides`, `InstantiatePrefab`, `ReapplyPrefab`; overrides are whole records kept as data
  - 1.6.3 Starter worlds and players - `Scene/SceneTemplates` - `Templates::Platformer`, `ThirdPerson`, `FPS`, `TopDown`, `Vehicle3D`, `CoinCollector`, `Snake`, `BrickBreaker`, `TerrainSandbox`, `VoxelSandbox` and more, with player builders such as `AddThirdPersonPlayer`
  - 1.6.4 UI screens and styles - `Scene/UITemplates`, `Scene/UIStyles`, `Scene/UILayoutTools` - prebuilt menus, HUD, loading and shop screens in the launcher's Slate look; style presets and copy/paste style; wrap, fit, stack tools (12.7)
  - 1.6.5 Camera guarantee - `Scene/EnsureCamera` - every scene gets a main camera, 2D or 3D (see 2.10)
  - 1.6.6 Nested prefabs - `Scene/PrefabTools` - (#578) a prefab file may hold `nestedprefab "<file>"` objects with override, remove and unset lines and added objects; cycle detection, depth limit 16, a damaged nested file skips only that part; `SavePrefab` writes the structure back (21.2)
  - 1.6.7 Prefab variants - `Scene/PrefabTools` - (#578) a file with `variant "<base>"` stores only differences; a variant of a variant works; `SaveVariant(instance, path)` (21.3)
  - 1.6.8 Per-field overrides and unpack - `Scene/PrefabTools` - (#578) `Diff`, `RevertOverride`, `RevertAll`, `ApplyToSource`, `ApplyAllToSource`, `Unpack`, `ValidateAsset`, `ValidateInstance` (21.4)
  - 1.6.10 Editor prefab actions - `editor/PrefabEdit.*` - the editor's use of 1.6.6 to 1.6.8: instance info, per-field names, Revert / Apply with undo and with the other instances updated, Create Variant, Unpack, Update All (21.2 to 21.4)
  - 1.6.9 Prefab text cache - `Scene/SceneSerializer` - (#575) the decoded text of the last 32 prefab files is kept so repeated spawns skip the file read; `SceneSerializer::ClearPrefabCache()`
  - 1.6.11 Prefab mode - `editor/EditorState` - open a prefab on its own and edit, save, revert and nest it, then go Back and every instance is rebuilt with `PrefabTools::Reapply` (21.1.5); `Reapply` keeps a top-level instance's place in the scene's list
  - 1.6.12 Template table and checks - `editor/TemplateTable.hpp`, `tests/test_templates_work.cpp`, `tests/play_smoke.hpp` - the one table from a template's title to its `EditorState::New*` builder (`FindBuilder`, `BuilderOrDefault`: an unknown title still gives the 3D Scene but says so in the Console); `templates_work` runs every launcher template through the launcher's flow, a stable save, the Problems model, 120 Play frames and a family interaction with simulated keys and mouse, in the scene as built and as reopened; it also fails for an `EditorState` builder that is neither offered nor listed as not offered (`NewPlatformer3D` and `NewTerrainSandbox` are listed: nothing calls them) (`docs/process/templates_check.md`)
- **Code:** `Scene/SceneTemplates`, `Scene/UITemplates`, `Scene/UIStyles`, `Scene/UILayoutTools`, `Scene/EnsureCamera`, `Scene/SceneSerializer`, `Scene/PrefabTools`, `editor/TemplateTable.hpp`
- **API:** `SceneSerializer::InstantiateFromFile`, `SceneSerializer::ReapplyPrefab`, `GameObject::prefabOverrides`, `Templates::*`, `UITemplates::AddHUD`, `EnsureSceneCamera`, `PrefabTools::Diff`, `PrefabTools::SavePrefab`, `PrefabTools::SaveVariant`, `PrefabTools::Unpack`
- **Editor:** GameObject menu, Hierarchy prefab Apply/Revert/Reload (editor/main.cpp); override UI in the Inspector header, per property and in the Hierarchy (1.6.10, 21.4; `editor/PrefabEdit.*`, `editor/InspectorPanel.*`)
- **Docs:** `docs/engine/prefabs.md`, `docs/engine/prefabs.md`, `docs/engine/prefabs.md`, `docs/gameplay/making_a_game.md`, `docs/process/templates_check.md`
- **Tests:** `instantiate`, `templates`, `templates_work`, `scene_cameras`, `scene_defaults`, `prefab_nested`, `prefab_variants`, `prefab_apply_revert`, `prefab_editor`, `prefab_mode`
- **Status:** Partial - prefab files, override data, nested prefabs and variants work as library code and the editor shows and edits them (1.6.10; tests `prefab_editor`); prefab mode edits a prefab on its own and saves it to every instance (1.6.11; test `prefab_mode`)
- **Open:** the old override unit is a whole record, `PrefabTools::Diff` goes per field but falls back to whole records for unknown ones. Fixed 2026-11-22: `ReapplyPrefab` on a plain prefab file (no nested prefab, no variant) dropped the objects added under the instance; every file now goes through `PrefabTools::Reapply`, which keeps them (test `scene_ids_prefabs`, suite "re-apply keeps objects added under a plain prefab instance")
- **Related:** 1.5, 12.7, 15.2, 21
- **Words:** prefab, okayprefab, instantiate, override, template, starter, platformer template, player template, UI template, Slate, EnsureSceneCamera, nested prefab, prefab variant, PrefabTools, unpack, apply to prefab, revert override
- **Seen as:** prefab changes don't apply to instances; a template scene has no camera or starts dark; an instance lost its colour change after re-apply
- **Ask me like:** "Re-apply the prefab but keep this instance's colour"; "Add a Wave Shooter template next to Platformer"

### 1.7 Saves and prefs
- **System:**
  - Save Games - Saves a player's progress in named slots (with checkpoints, versions and checksums) and remembers settings between runs. Code: `Core/SaveFramework`, `Core/SaveFrameworkScene`, `Core/SaveFrameworkSync`, `Core/GameSaves`, `Core/SaveData`, `Core/Prefs`
    Home: `engine/include/okay/Core/`, `engine/src/Core/`. Entry: `engine/include/okay/Core/SaveFramework.hpp`. Also called: SaveFramework, save slots, GameSaves, Prefs, PlayerPrefs, checkpoints.
  - Whole-Scene Save - The older save slots that capture the whole scene into a `.okaygame` file - being merged into Save Games (PR #1132) Code: `Core/SaveGame`, `Components/AutoSave`
    Home: `engine/include/okay/Core/SaveGame.hpp`, `engine/include/okay/Components/AutoSave.hpp`. Entry: `engine/include/okay/Core/SaveGame.hpp`. Also called: SaveGame, AutoSave, .okaygame, old save system. Fix: After the merge, delete `Core/SaveGame.hpp` and `AutoSave`.
- **What:** Player progress and settings on disk: whole-game save slots, an Easy-Save-style typed key/value store, and a simple preferences bag.
- **Parts:**
  - 1.7.1 Save slots - `Core/SaveGame` - `SaveGame::Save/Load/LoadNow/List/Info/Delete`: the save framework's whole-scene mode, `<slot>.okayslot` in the framework's store (one store since 2026-11-22, Grok #422 item 1); older `<slot>.okaygame` files still load, list and count for Continue; `.bak` fallback, migration hook, size caps
  - 1.7.2 Typed save files - `Core/SaveData` - `SaveFile` and the `Save` facade: float, int, bool, string, Vec3 keys per file, `BaseDir`, safe relative paths, escaped on disk
  - 1.7.3 Prefs - `Core/Prefs` - global string-backed bag (`SetInt/GetInt`, floats, strings), typed `SetBool`, `SetVec3`, `SetColor` and change listeners (`AddListener`, #571), `Save(path)/Load(path)`; also holds audio, video and accessibility settings
  - 1.7.4 Autosave component - `Components/AutoSave` - saves a slot every N seconds and/or when the scene starts (a kind "auto" slot in the framework's store)
  - 1.7.5 Save framework - `Core/SaveFramework`, `Core/SaveFrameworkScene`, `Core/SaveFrameworkSync` - (#572) saveable objects and `SaveSystem::CaptureScene/ApplyScene`, `<slot>.okayslot` slots with headers, quick save, autosave ring, checkpoints, migrations, sync hooks and a slot menu model; `SaveGame` is its whole-scene capture mode (`SaveCaptureOptions::wholeScene`, see 35); `Countdown`/`Cooldown` and `TimeSnapshot` (1.1.14, 1.1.15) save through its `SaveWriter`/`SaveReader`
- **Code:** `Core/SaveGame`, `Core/SaveData`, `Core/Prefs`, `Components/AutoSave`, `Core/SaveFramework`, `Core/SaveFrameworkScene`, `Core/SaveFrameworkSync`
- **API:** `SaveGame::Save`, `SaveGame::List`, `Save::SetInt`, `Save::GetString`, `Prefs::SetInt`, `AutoSave`, script `save()` and `save_game`
- **Editor:** AutoSave component in the Inspector (editor/main.cpp); no save-slot UI components yet (12.8)
- **Docs:** `docs/engine/save_games.md`, `docs/engine/save_games.md`, `docs/engine/localization.md`
- **Tests:** `save_game`, `durable_saves`, `savedata`, `prefs`, `prefs_misc`, `save_framework`, `save_scene`, `save_merge`, `loc_prefs_time`
- **Status:** Works - atomic writes, escaping and checksums merged in #552 (read `SaveGame.hpp`); `Prefs` is a thin string bag read by the player at start and saved at exit (`player/PlayerRun.cpp`)
- **Open:** loading a whole-scene slot replaces the default Save file's keys (documented); no cloud backend behind the sync hooks; an older `.okaygame` slot is not exported by `SaveStore::ExportRaw` (sync) until it is saved, copied or renamed once
- **Related:** 1.14, 12.8, 35, 7.4
- **Words:** SaveGame, save slot, okaygame, SaveData, Save, Easy Save, Prefs, PlayerPrefs, autosave, checkpoint, load menu, backup, migration, save game, save file, SaveManager, checkpoint, quick save, Saveable, slot header, okayslot
- **Seen as:** progress lost; corrupt save refuses to load; a save from a newer version is rejected; settings reset on restart
- **Ask me like:** "Show a load menu listing every slot with its play time"; "Keep unlocks across slots"

### 1.8 Localization
- **System:** Localization - Shows the game's text in the player's language, with tools to edit, import and preview translations.
  Home: `engine/include/okay/Core/`. Entry: `engine/include/okay/Core/Localization.hpp`. Also called: translations, LocTable, i18n, languages.
- **What:** Player-facing text in several languages: a string table, language choice, fallbacks, `{0}`/`{name}` and plural formatting, and scene text that follows the language.
- **Parts:**
  - 1.8.1 String table - `Core/Localization` - `StringTable` keys by languages with translator notes, `.okayloc` and CSV formats, completion per language
  - 1.8.2 Language service - `Core/Localization` - `Localization::Get/TryGet/SetLanguage/PickLanguage/LoadSettings`, fallback to default language then the key, each miss reported once, `Version()` bump
  - 1.8.3 Formatting and plurals - `Core/Localization` - `Localize(key, args...)`, `LocArg`, `PluralForm`, `SetPluralRule`, `Pseudo` pseudo-localization
  - 1.8.4 Localized scene text - `Scene/SceneLocalization` - `LocalizeScene`, `LocalizeObject`, `CollectLocKeys`; `LocalizedText` option on text fields; scripts told on language change
  - 1.8.5 Font fallback - `Graphics/TtfFont` - per-language font and installed-font fallback when the pixel font lacks glyphs (see 2.9)
  - 1.8.6 Plural rules and formats - `Core/Localization` - (#571) CLDR plural categories for about 30 languages (`Plural(lang, n)`, `PluralText(key, count)` reading `key.one/few/other`), `FormatNumber/Currency/Percent/Date/Time`, region to base to default language fallback (`pt-BR` to `pt`)
- **Code:** `Core/Localization`, `Scene/SceneLocalization`
- **API:** `Localization::Get`, `Localize`, `Localization::SetLanguage`, `StringTable`, `LocalizedText`, `LocalizeScene`, script `set_language`
- **Editor:** Localization window (1.16, `editor/LocalizationWindow.*`)
- **Docs:** `docs/engine/localization.md`, `docs/engine/localization.md`
- **Tests:** `localization`, `loc_prefs_time`
- **Status:** Works - read `Localization.hpp` and `SceneLocalization.hpp`; the test is the largest in the area (678 lines, per test file)
- **Open:** right-to-left scripts draw left to right unshaped (docs); dialogue box and journal atlas covers ASCII and Latin-1 only (docs)
- **Related:** 1.16, 2.9, 10.2, 31
- **Words:** Localization, string table, okayloc, language, translation, plural, pseudo-localization, CSV, font fallback, LocalizedText, set_language, plural rules, FormatNumber, FormatCurrency, FormatDate, CLDR, region fallback
- **Seen as:** "1 item / 2 items" reads wrong; some letters show as boxes; text stays in the old language after switching; a key name shows instead of text
- **Ask me like:** "Add Polish plural rules"; "Why does the Japanese menu show squares?"

### 1.9 Event bus
- **System:**
  - Core Utilities Code: `Core/EventBus`
- **What:** A typed publish/subscribe event bus. (The second, data-only object store, the ECS World, was removed in #1156: nothing used it; the scene's GameObjects are the one object store.)
- **Parts:**
  - 1.9.1 Event bus - `Core/EventBus` - `Subscribe<E>`, `Publish`, scoped subscription handle; safe when handlers subscribe, unsubscribe or publish during a publish
  - 1.9.2 Event bus extras - `Core/EventBus` - (#571) priorities, `SubscribeOnce`, scoped `Listen`, `Queue` and `Flush`
- **Code:** `Core/EventBus`
- **API:** `EventBus::Subscribe`, `EventBus::Publish`
- **Editor:** none
- **Docs:** -
- **Tests:** `eventbus`, `core_audit`
- **Status:** Works - read `Core/EventBus.hpp`; the `eventbus` test is thorough, but it is opt-in library code: nothing in the engine, editor or player uses `EventBus` yet
- **Open:** no engine system publishes on it yet
- **Related:** 1.3
- **Words:** EventBus, event, publish, subscribe, event bus, SubscribeOnce, event priority, ECS (removed), entity component system (removed), NetWorld (removed), SceneBridge (removed)
- **Seen as:** a handler still runs after it unsubscribed
- **Ask me like:** "Send a 'player died' event to every listener"

### 1.10 Logging and profiling
- **System:**
  - Logging - Writes messages for developers (info, warnings, errors) to log files and shows them in the editor Console and diagnostics panels. Code: `Core/Log`, `editor/ConsolePanel.*`, `Debug/ConsoleModel`, `Debug/DebugUtil`, `Debug/Debug`
    Home: `engine/include/okay/Core/Log.hpp`. Entry: `engine/include/okay/Core/Log.hpp`. Also called: Log, console log, DevLog, diagnostics.
  - Profiler - Measures where each frame's time and memory go, on the CPU and the GPU, so slow parts can be found. Code: `Core/Profiler`, `Debug/FrameHistory`, `Debug/GpuTimer`, `Debug/RenderStats`, `Debug/MemoryTracker`, `Debug/MemoryHooks`, `Debug/DrawCallRecorder`, `Debug/DebugStatsOverlay`
    Home: `engine/include/okay/Debug/`. Entry: `engine/include/okay/Core/Profiler.hpp`. Also called: OkayProfiler, profiler markers, GpuTimer, MemoryTracker, frame debugger.
- **What:** Messages for developers (levels, categories, file output) and a frame profiler with a scrubbable history and trace export.
- **Parts:**
  - 1.10.1 Log - `Core/Log` - Trace/Info/Warning/Error, per-category levels, `Log::Configure("info,net=trace")` and `$OKAY_LOG`, timestamps, thread-safe lines, `Log::sink` hook
  - 1.10.2 Log file sink - `Core/Log` - `Log::OpenFile(path, maxBytes, keep)` with rotation, flushed on warnings and errors
  - 1.10.3 Frame profiler - `Core/Profiler` - `OKAY_PROFILE("name")` scopes, 240-frame ring, per-section min/avg/max, draw/triangle/particle counters, `Gpu()` time proxy
  - 1.10.4 Profiler export - `Core/Profiler` - Chrome trace JSON and CSV export of a frame range
  - 1.10.5 Editor Console - `editor/ConsolePanel.*` - `ConsoleLog` with info/warning/error levels, repeat counts, filters with counts, search, collapse, details
  - 1.10.6 Debug data layers - `Debug/FrameHistory`, `Debug/GpuTimer`, `Debug/RenderStats`, `Debug/MemoryTracker`, `Debug/DrawCallRecorder`, `Debug/ConsoleModel`, `Debug/DebugStatsOverlay` - (#574) long frame history with percentiles and spikes, GPU scopes, per-frame render counters, named memory categories, a one-frame draw list, a console view model and an overlay text builder; shared helpers in `Debug/DebugUtil`, umbrella `Debug/Debug`, opt-in heap counters in `Debug/MemoryHooks` (see 23)
- **Code:** `Core/Log`, `Core/Profiler`, `editor/ConsolePanel.*`, `Debug/FrameHistory`, `Debug/GpuTimer`, `Debug/RenderStats`, `Debug/MemoryTracker`, `Debug/MemoryHooks`, `Debug/DrawCallRecorder`, `Debug/ConsoleModel`, `Debug/DebugStatsOverlay`, `Debug/DebugUtil`, `Debug/Debug`
- **API:** `Log::Info`, `Log::Category`, `Log::Configure`, `Log::OpenFile`, `OKAY_PROFILE`, `Prof()`, `Profiler::ExportChromeTraceToFile`, `ConsoleLog`
- **Editor:** Console panel (`editor/ConsolePanel.*`); Profiler and Stats windows (editor/main.cpp, 23)
- **Docs:** `docs/engine/core_logging_profiling.md`, `docs/engine/debug_tools.md`
- **Tests:** `log`, `profiler`, `profiler_export`, `debug_frame_history`, `debug_gpu_stats`, `debug_memory`, `debug_memory_hooks`, `debug_draw_calls`, `debug_console`, `debug_overlay`
- **Status:** Works - merged in #559; read `Log.hpp` and `Profiler.hpp`; the profiler is off until the editor window turns it on
- **Open:** the "GPU" time is the synchronous render plus read-back time, not a GPU timer; #574 added frame history, GPU timer, render stats, memory tracking, a frame debugger, console model and a stats overlay as library code under `Debug/*` (docs `debug_tools.md`; nothing feeds them from the renderers yet, 23) and #571 added Cvar, Console and DebugOverlay (1.18)
- **Related:** 23, 38.11, 15.9
- **Words:** Log, logging, Console, Profiler, OKAY_PROFILE, trace, Chrome trace, CSV, frame time, category, log file, sink, frame history, GpuTimer, MemoryTracker, DrawCallRecorder, ConsoleModel, stats overlay
- **Seen as:** log spam from one system; no log file after a crash; the Console shows the same line many times; a hitch with no clue which system
- **Ask me like:** "Turn on trace logging for net only"; "Export the last 240 frames to chrome://tracing"

### 1.11 Asset manager
- **System:** Asset Manager - Loads each file from disk once, shares it, loads in the background and reloads it when the file changes.
  Home: `engine/include/okay/Core/AssetManager.hpp`. Entry: `engine/include/okay/Core/AssetManager.hpp`. Also called: OkayAssets, AssetManager, hot reload, asset loading, asset streaming, asset streamer, streaming budgets.
- **What:** A central registry for files loaded from disk: typed handles with reference counts, one cache key per file, background loading and hot reload.
- **Parts:**
  - 1.11.1 Handles and caching - `Core/AssetManager` - `AssetHandle<T>`, `Get<T>(path)`, weak cache freed with the last handle, failed loads never cached
  - 1.11.2 Path normalization - `Core/AssetManager` - `AssetManager::Normalize` makes one key per file (slashes, `.` and `..`, case folded on Windows only)
  - 1.11.3 Loaders - `Core/AssetManager` - `RegisterLoader<T>`; defaults for Image, AudioClip, Mesh, DataAsset and Material on `Instance()`
  - 1.11.4 Async loading - `Core/AssetManager` - `LoadAsync` on one worker thread, callbacks from `Pump()` on the main thread, `Progress()`, duplicate requests share one decode
  - 1.11.5 Hot reload - `Core/AssetManager` - `SetHotReload` compares mtime and size (`Core/FileStamp`, shared with the audio clip cache and the baked nav mesh check, #422 audit item 26) in `Pump()` and re-decodes in place so handles stay valid
  - 1.11.6 Report - `Core/AssetManager` - `Report()` lists every cached asset with type, bytes, refcount and reload count
  - 1.11.7 Asset streaming - `Core/AssetManager`, `Scene/Scene`, `Modeling/MeshAsset`, `Render/TextureAsset` - `Stream<T>(path, priority)` (priority queue, cache kept under a RAM budget, `CancelStream`, `FindFresh`), budgets from the machine (`StreamSettings`, Automatic by default), streamed scene loads (`AsyncLoadOptions::stream`: read and mesh/texture decodes on job threads, objects made under a per-frame time budget, `UnloadAdditiveSpread`, `CompleteLoad`, `GetLoadPhase`); design note `docs/engine/asset_streaming.md`
- **Code:** `Core/AssetManager`
- **API:** `AssetManager::Instance`, `AssetHandle<T>`, `AssetManager::LoadAsync`, `AssetManager::Stream`, `AssetManager::GetStreamStats`, `AssetManager::Pump`, `SetHotReload`, `Report`
- **Editor:** none yet (the editor's "Asset Manager" panel is the marketplace download tool, 17.6)
- **Docs:** `docs/engine/asset_manager.md`
- **Tests:** `assetmanager`, `asset_streaming`, `asset_streaming_stress`
- **Status:** Partial - the texture library, mesh files of streamed scenes and WorldStreamer cells go through it (asset streaming round 1, 2026-11-25); GPU textures are not tracked; no editor Streaming page yet
- **Open:** move existing loaders (`DataAsset::Cached`, `AudioClip::LoadCached`, the renderers' own loads) onto it; track GPU resources; an asset browser window on top (area 20)
- **Related:** 1.12, 20, 2.9, 7.2
- **Words:** AssetManager, asset handle, AssetHandle, hot reload, async load, resource cache, reference count, Pump
- **Seen as:** the same texture loaded twice; an edited file does not show until restart; a hitch when a big file loads
- **Ask me like:** "Load the boss music in the background and tell me when it is ready"; "Reload textures when I save them"

### 1.12 Asset database
- **System:** Asset Database - Gives every asset a permanent ID, remembers its import settings and what uses what, and makes its thumbnail.
  Home: `engine/include/okay/Core/`, `engine/src/Core/`. Entry: `engine/include/okay/Core/AssetDatabase.hpp`. Also called: AssetDatabase, GUIDs, import settings, thumbnails.
- **What:** The data layer an asset browser sits on: stable GUIDs in `.okaymeta` files (or in memory for an asset that has none yet), move tracking, a dependency graph, typed import settings, thumbnails and a search query. The Project panel is built on it.
- **Parts:**
  - 1.12.1 GUIDs and meta files - `Core/AssetDatabase` - `Scan`, `Guid`, `.okaymeta` sidecars, `MoveAsset`, rename and duplicate handling, orphan reports, labels; `ScanOptions::indexUnmetaed` (index assets that have no meta in memory, write nothing), `EnsureMeta`, `Folders()` (every folder walked, empty ones too), `Revision()` (moves only when the index changed)
  - 1.12.2 Dependency graph - `Core/AssetDatabaseDeps` - extractors for scenes, prefabs, materials and text assets; `DependenciesOf`, `UsedBy`, `BuildClosure`, `FindUnused`, `FindMissing`, `FixStaleReferences`
  - 1.12.3 Import settings - `Core/ImportSettings` - typed texture, model and audio settings with versions and migration; reimport signal
  - 1.12.4 Live picture reload - `Render/TextureCacheFiles`, `editor/ProjectBrowser` - `Browser::TakeChangedFiles` (files the scan saw change on disk, new import settings, every hand Reimport) and `InvalidateTextureCacheForFile` (every texture-cache key that names the file, relative or absolute): a picture repainted in another program or reimported is shown changed in the Scene view within one poll, with a Console line
  - 1.12.4 Thumbnails - see 1.20 (`Core/ThumbnailCache` is its own sub-area)
  - 1.12.5 Search and paging - `Core/AssetDatabaseSearch` - filter, sort and page query with per-type counts
  - 1.12.6 Shared helpers - `Core/AssetDatabaseInternal` - private utilities used by the three database sources
- **Code:** `Core/AssetDatabase`, `Core/AssetDatabaseDeps`, `Core/AssetDatabaseSearch`, `Core/AssetDatabaseInternal`, `Core/ImportSettings`, `Render/TextureCacheFiles`
- **API:** `AssetDatabase::Scan`, `AssetDatabase::BuildClosurePaths`, `AssetDatabase::Search`, `Guid`, `ImportSettings`
- **Editor:** Project panel (`editor/ProjectBrowser.*`: listing, search, filters, counts, folder tree, info strip, Find References, Show Dependencies, tags, broken-reference badge, Broken References list with Fix)
- **Docs:** `docs/engine/asset_database.md`, `docs/editor/project_panel.md`
- **Tests:** `asset_database`, `project_panel`, `project_panel_db`, `texture_reimport`
- **Status:** Partial - the Project panel reads the listing, search, dependency graph, labels and import settings from it; no importer reads `srgb`, `compress` or the audio settings, scenes still store paths, the build/export code does not call it
- **Open:** importers reading the remaining settings; GUID references inside scene files (the panel rewrites paths on rename and move); build/export closure wiring; binary formats such as `.fbx` have no dependency edges; no operating-system file watcher (the panel polls the incremental scan every 2 s or more, and a changed picture reloads on that poll); a changed model file is not reloaded into the open scene (only pictures are; audio was not checked); an asset has a `.okaymeta` only after it is given a tag or import settings, so its GUID is session-long until then
- **Related:** 1.11, 1.20, 20, 15.4, 18.1
- **Words:** AssetDatabase, GUID, meta file, okaymeta, dependency, import settings, unused assets, missing assets, asset browser, reference, closure
- **Seen as:** moving a file in the project loses its texture in scenes; the build ships unused files or misses one; a Project panel row without a type or a wrong Used By count
- **Ask me like:** "List every asset nothing references"; "Which scenes use `hero.png`?"

### 1.13 Object pooling
- **System:** Core Utilities
- **What:** Reuse spawned objects (bullets, sparks, pickups) instead of creating and destroying them each time.
- **Parts:**
  - 1.13.1 Pool source - `Scene/ObjectPool` - `SetPrefabFile` or `SetTemplate` captured once; the template can be destroyed afterwards
  - 1.13.2 Get and Release - `Scene/ObjectPool` - `Get`, `Get(position)`, `Release`, `Prewarm`, `maxSize`; an object released this frame is reused from the next frame because OnEnable/OnDisable are the reset points
  - 1.13.3 Pool statistics - `Scene/ObjectPool` - `IdleCount`, `ActiveCount`, `CreatedCount`, `ReuseCount` for tuning the pre-warm size
- **Code:** `Scene/ObjectPool`
- **API:** `ObjectPool`, `ObjectPool::Get`, `ObjectPool::Release`, `ObjectPool::Prewarm`
- **Editor:** Inspector > Spawner > **Use Pool** (with made / reused / waiting counts during Play)
- **Docs:** `docs/engine/scene_management.md`
- **Tests:** `scene_load_pool`, `object_pool_audit`
- **Status:** Works - merged in #570; the Spawner's `usePool` (Inspector **Use Pool**, added 2026-11-22: the field was saved but had no Inspector box), `Lifetime`, `Projectile3D` and `DebrisPool` use it, and scripts have `pool_get`, `pool_release`, `pool_prewarm` and `pool_idle`. Fixed 2026-11-22: the script `pool_*` calls skipped the file gate `spawn` uses, so a script could load a prefab from outside the game folder (test `object_pool_audit`, suite "script pool calls refuse prefab files outside the game folder")
- **Open:** resetting Rigidbody velocities is each component's job (`OnPoolReuse`); the visual-script Pool Get / Pool Release nodes (`VisualScript/NodesGameplay.hpp`) keep their own static list of released objects instead of `ObjectPool::ForPrefab` (#422 audit item 22, reviewed 2026-11-22, left as they are for now): moving them would change what a graph sees: Pool Release takes any object (not only pooled ones) and Pool Get hands it back the same frame, untouched, while `ObjectPool` reuses only its own objects, from the next frame, reset to the template and hidden from saves while idle. The list holds only instance ids (a stale one is skipped), so the cost of never clearing it is a few bytes per released object
- **Related:** 1.4, 11.6
- **Words:** ObjectPool, pool, pooling, Get, Release, Prewarm, bullet pool, reuse, object pool
- **Seen as:** a frame hitch when many bullets spawn; a reused bullet keeps its old speed or state
- **Ask me like:** "Pool 64 bullets and reset their velocity on reuse"

### 1.14 Data assets and data packs
- **System:** Data Assets - Small data files for game content (stats, tables), packed and lightly scrambled in shipped games.
  Home: `engine/include/okay/Core/DataAsset.hpp`, `engine/include/okay/Core/DataPack.hpp`. Entry: `engine/include/okay/Core/DataAsset.hpp`. Also called: DataAsset, DataPack, data packs, scriptable objects.
- **What:** Small data files for game content (`.okaydata` fields) and light obfuscation of shipped data so players cannot casually read or edit it.
- **Parts:**
  - 1.14.1 Data asset - `Core/DataAsset` - ordered key/value fields saved as `.okaydata`, cached load with `Reload/Invalidate`, read from OkayScript (`data_num`, `data_str`)
  - 1.14.2 Data pack - `Core/DataPack` - `OKP1` header, keystream XOR and a checksum; scenes and builds are unpacked transparently on load
- **Code:** `Core/DataAsset`, `Core/DataPack`
- **API:** `DataAsset::Cached`, `DataAsset::Load`, `DataPack::Pack`, `DataPack::Unpack`, `DataPack::IsPacked`
- **Editor:** Data asset editing in editor/main.cpp; Build Game packs files
- **Docs:** -
- **Tests:** `dataasset`, `datapack`, `core_data`
- **Status:** Works - read `DataPack.hpp`; the header itself says this is obfuscation, not DRM (the key ships in the game)
- **Open:** a cached asset does not follow later edits of its file until `Reload`/`Invalidate` (by design; no file-time check); an entry a script `Set()` into after a failed load keeps the script's values and does not load a file created later. Re-checked 2026-11-21: an untouched failed `Cached()` entry retries the file each call, and `Save` escapes newlines under a `# okaydata 2` header that `Load` reads back as one field, old files without the header still read as plain text (test `core_data`)
- **Related:** 1.5, 1.7, 1.11, 18.1
- **Words:** DataAsset, okaydata, ScriptableObject, data pack, DataPack, obfuscation, tamper, checksum
- **Seen as:** "tampered or unreadable" on load; a data file edit not showing in game
- **Ask me like:** "Store enemy stats in a data asset"; "Pack the scene so players can't edit it"

### 1.15 Display settings
- **System:** Display Settings - The window mode, monitor, resolution, refresh rate, vsync and quality preset a player can choose.
  Home: `engine/include/okay/Core/DisplaySettings.hpp`, `engine/include/okay/Core/DisplayModes.hpp`. Entry: `engine/include/okay/Core/DisplaySettings.hpp`. Also called: DisplaySettings, resolution, fullscreen, vsync, quality preset.
- **What:** The Settings screen's window mode, monitor, resolution, refresh rate, vsync and the Low/Medium/High/Ultra quality preset, with OkayRenderer's feature switches under it.
- **Parts:**
  - 1.15.1 Settings values - `Core/DisplaySettings` - window mode, resolution, refresh, monitor, VSync, Quality (0-2), `Generation()` bumps on every Set so hosts know to apply; stored in Prefs as `video.*`
  - 1.15.2 Quality preset - `Core/DisplaySettings` - `ApplyQuality` flips shadows, per-pixel lighting, bloom, SSAO and FXAA, and sets shadow resolution, cascade count and shadow distance
  - 1.15.3 Mode list and fallback - `Core/DisplayModes` - filter and sort modes, pick a connected monitor and a listed size and rate when the saved one is gone, the 10-second confirm clock, and the saved text
  - 1.15.4 Renderer features - `Core/DisplaySettings`, `Render/OkayRenderer/SceneRenderer`, `editor/RendererSettingsPanel`, `Components/SettingsScreen` - OkayRenderer's switches (smooth edges, reflections, light beams in fog, shading in corners, many lights, GPU culling, shadow quality, texture memory, ray-traced shadows, corner shading, reflections and bounced light (DDGI), the denoiser, decals, the atmosphere, volumetric clouds and their shadows; the camera effects: automatic brightness, glow, colour grading, camera lens blur, motion blur, film grain; render scale, sharpening, holding the frame rate; the water's six; detail of far objects, smooth detail changes (the LOD cross-fade), mesh memory; ray tracing only at Ultra, everything on while no level is chosen, each camera effect as the scene sets it and full render scale) set by the level, the player's own choices ("High (custom)", saved as `video.r.<key>`), environment overrides, greyed out with the reason where the device cannot run them; the renderer follows on the next frame; Lighting > Graphics features in the editor, the GRAPHICS rows of a game's Settings screen (every switch, one group at a time, three across in two rows, with combined Ray tracing and Realistic sky rows); both lists draw from one table, `DisplaySettings::SwitchRow` (group, the switch a row works with), so they cannot go out of step
- **Code:** `Core/DisplaySettings`, `Core/DisplayModes`
- **API:** `DisplaySettings::SetMode`, `SetResolution`, `SetRefreshHz`, `SetMonitorName`, `ResolveSaved`, `BeginTrial`, `FilterDisplayModes`, `ResolveDisplay`
- **Editor:** View > Rendering & Performance > Graphics features, and Lighting > Graphics features (the level and the renderer switches); the game's Settings screen component (12.8)
- **Docs:** `docs/engine/display_settings.md`
- **Tests:** `display_settings`, `visibility_lod`
- **Status:** Works - the choice, the fallback and the confirm clock are plain data with tests; a host applies them when Generation() moves. `FXAAEnabled()` and `PerPixelLighting()` are still read only by the software path
- **Open:** the editor calls `ApplyQuality()` when the generation moves (editor/main.cpp)
- **Related:** 12.8, 38.1, 2.3, 2.5
- **Words:** DisplaySettings, fullscreen, vsync, quality, graphics settings, Low Medium High, video settings
- **Seen as:** the quality setting changes nothing on a GPU machine; fullscreen is not remembered
- **Ask me like:** "Add a Ultra quality level with soft shadows"; "Turn off reflections for players on slow PCs"; "Why is Light beams in fog greyed out?"

### 1.16 Localization tools
- **System:** Localization
- **What:** The editor side of localization: the string-table grid, CSV import and export, language preview, pseudo-localization and finding where a key is used.
- **Parts:**
  - 1.16.1 Localization window - `editor/LocalizationWindow.*` - grid of keys by languages, inline edit with undo, completion bars, search and missing/unused filters, Find in Scene
  - 1.16.2 CSV, JSON and build copy - `editor/LocalizationWindow.*`, `editor/LocalizationTools` - **Import...** (CSV or JSON: the whole table or one language named by its file, `fr.json`) with an **Import Translations** confirm box listing what would be filled, changed, cleared and added before anything changes (`PlanLocImport`); **Export CSV...** and **Export JSON...**; Build Game copies the table and the fonts the languages name
  - 1.16.3 Preview language - `editor/LocalizationWindow.*` - toolbar language menu and pseudo-localize switch; the scene follows in Scene and Game views
  - 1.16.4 Inspector helpers - `editor/LocalizationWindow.*` - `LocalizedTextField`, `LocKeyInput`, `LocalizedSwitch` for Pause Menu, Hold Prompt and Loading Screen
  - 1.16.5 Table model, checker, scanner and previews - `Core/LocTable`, `Core/LocCheck`, `Core/LocScan`, `Core/LocPreview`, `editor/LocalizationTools` - (#574) cell states, CSV and JSON, placeholder and plural checks, a scan for used, unused and undefined keys, pseudo-localization and mirrored-text previews; the Localization window calls them (31.1, 31.3)
  - 1.16.6 Captions and accessibility settings - `Core/Subtitles`, `Core/AccessibilitySettings` - (#574) caption queue and settings; see 32.2 and 32.3
- **Code:** `editor/LocalizationWindow.*`, `Scene/SceneLocalization`, `Core/LocTable`, `Core/LocCheck`, `Core/LocScan`, `Core/LocPreview`, `Core/Subtitles`, `Core/AccessibilitySettings`
- **API:** `DrawLocalizationWindow`, `LocalizedTextField`, `LocKeyInput`, `CollectLocKeys`
- **Editor:** View > Editors & Tools > Localization; toolbar language menu next to Build
- **Docs:** `docs/engine/localization.md`, `docs/engine/localization.md`
- **Tests:** `localization`, `loc_tools`, `loc_window`
- **Status:** Partial - the window draws the `LocTable` grid, the `LocCheck` / `LocMissingReport` list, the `LocScanProject` unused and undefined keys, and a `LocPreview` line (pseudo-locale and mirrored right-to-left text); since 2026-11-22 it imports and exports JSON and shows what an import would change before applying it (test `loc_window`). The font coverage report is still out.
- **Open:** the font coverage report, and right-to-left layout (the window shows a mirrored preview of the selected key; the Scene view does not mirror). Accessibility text scaling is area 32.
- **Related:** 1.8, 31, 32, 15.6
- **Words:** Localization window, translation table, CSV import, pseudo-localize, language preview, Find in Scene, missing key, translators, LocTable, LocCheck, LocScan, LocPreview, placeholder check, caption manager
- **Seen as:** a translated text is cut off; unused keys pile up; a language shows empty cells
- **Ask me like:** "Export the table to CSV for the translator"; "Show me every key missing in French"

### 1.17 Scene hierarchy, search and validation
- **System:** Scenes and Objects
- **What:** Hierarchy-aware active state, finding objects by path or by component in children, a native fixed-step hook, load errors, and a validator that reports missing assets, unknown components and broken links. Merged in #575 (2.850.0). The scene diff, merge and migration libraries behind it are in 1.5.
- **Parts:**
  - 1.17.1 Hierarchy-aware active - `Scene/GameObject`, `Scene/Scene` - `GameObject::ActiveInHierarchy()` is true only when the object and every parent are active; Update, LateUpdate, Render, collider auto-fit, 2D picking, all four renderers and both physics worlds skip a child of an inactive parent, and OnDisable/OnEnable follow
  - 1.17.2 Search API and Transform helpers - `Scene/Scene`, `Scene/GameObject`, `Scene/Transform` - `FindByPath("A/B/C")`, `Roots()`, `FindGameObjectsWithTag`, `GetComponentInChildren/Parent`; Transform `LookAt`, `SetLossyScale`, Euler angle getters and setters, `GetSiblingIndex/SetSiblingIndex`
  - 1.17.3 Scene validation - `Scene/SceneValidation` - `scene.Validate("Assets")` and `SceneSerializer::ValidateFile` report MissingComponentType, UnknownField, MissingAsset, BrokenParentLink, DuplicateGuid, LoadError and, since #586, BadLayer (a `layer` outside 0-31) and UnknownTag (reported only when `Tags::Strict()` is on) as a `SceneValidationReport`
  - 1.17.4 Scene diff, merge, migration - see 1.5.7 to 1.5.10 (libraries on the scene text) and 28.2, 28.4, 25.3 (what is still missing around them)
  - 1.17.5 Semantic scene validator - `Testing/SceneValidator` (#572, area 33) - missing assets and prefabs, no camera, duplicate names, bad scripts, non-finite transforms, Rigidbody without Collider
  - 1.17.6 Native FixedUpdate, load errors and speed - `Scene/Component`, `Scene/Scene`, `Scene/SceneManager`, `Scene/SceneSerializer` - `Component::FixedUpdate(dt)` once per physics step; `Clear()` runs OnDisable/OnDestroy for awakened components; `Scene::LastLoadError()`; `ActiveIndex` moves only after a successful load; `gravity3` record; floats written in the shortest exact form; a cache of 32 decoded prefab files (`ClearPrefabCache`); linear-time mass `Destroy`
- **Code:** `Scene/SceneValidation`, `Scene/GameObject`, `Scene/Scene`, `Scene/Transform`, `Scene/Component`, `Scene/SceneManager`, `Scene/SceneSerializer`, `Testing/SceneValidator`
- **API:** `scene.Validate("Assets")`, `SceneValidationReport`, `SceneSerializer::ValidateFile`, `Scene::FindByPath`, `Scene::Roots`, `GameObject::ActiveInHierarchy`, `GetComponentInChildren<T>`, `Component::FixedUpdate`, `Scene::LastLoadError`, `Transform::LookAt`, `SceneSerializer::ClearPrefabCache`, `SceneValidator::Validate`
- **Editor:** Problems panel (15.11.8, 33.2) lists these checks in edit mode; Build blocks on errors
- **Docs:** `docs/engine/scene_hierarchy_search.md`, `docs/process/automated_testing.md`
- **Tests:** `scene_hierarchy_search`, `scene_validator`
- **Status:** Works - merged in #575 with tests; read `scene_hierarchy_search.md`, `Scene.hpp` and where `ActiveInHierarchy` is called (Scene, both physics worlds, GL, D3D11, D3D12 and the software renderer); `SceneValidation.cpp` itself was not read in depth
- **Open:** `Testing/SceneValidator` (semantic checks, area 33) and `Scene/SceneValidation` (format checks) both report missing assets; `CollectProjectDiagnostics` drops the duplicate missing-asset row and also reports `AssetDatabase::FindMissing` as `asset.db.missing`; unknown keys inside a known key=value record are skipped silently by the loader and not reported (docs)
- **Related:** 1.3, 1.4, 1.5, 33, 28
- **Words:** scene validation, validator, missing asset, broken link, FindByPath, hierarchy active, ActiveInHierarchy, FixedUpdate, GetComponentInChildren, LastLoadError, Roots, LookAt
- **Seen as:** a disabled parent does not disable its children's scripts; a scene opens with missing textures and no warning; a child still collides under a switched-off parent; a failed load leaves no reason
- **Ask me like:** "Validate this scene before the build"; "Find the object at Level/Arena/Enemy"

### 1.18 Core runtime utilities
- **System:** Core Utilities - Small shared helpers used everywhere: command line, console variables, paths, jobs on several threads, events, object pools and IDs.
  Home: `engine/include/okay/Core/`, `engine/src/Core/`. Entry: `engine/include/okay/Core/CommandLine.hpp`. Also called: OkayJobs, OkayMemory, Cvar, console variables, Jobs, EventBus, ObjectPool, StringUtil, Paths.
- **What:** Small building blocks the rest of the engine and a game's own code lean on, with no scene or renderer needed: command-line parsing, console variables and commands, paths, build info, stopwatch, state machine, a job system, memory arenas and pools, generational handles, hashed string ids and frame pacing helpers. Merged in #571 (2.849.0) and #578 (2.850.0).
- **Parts:**
  - 1.18.1 CLI, console and cvars - `Core/CommandLine`, `Core/Console`, `Core/Cvar`, `Core/DebugOverlay` - (#571) `CommandLine` flag and value parser (the player uses it, `player/PlayerRun.cpp`); typed console variables (`Cvars::Int/Bool`, range, persistence, `OnChange`) and a command registry (`Console::Register/Execute`, history, completion); `DebugOverlay` builds the FPS and object-count lines, switched by the `debug.overlay` cvar; `Core/ConsoleHost` (the typed line with history and Tab completion, `--cvar NAME=VALUE`, the standard cvars `game.speed`, `r.vsync`, `debug.show_fps`, `debug.profile` and the `prof.save` / `prof.sections` commands) is what the hosts call: the player's backquote console (development builds, `--console` or `OKAY_CONSOLE=1`; drawn over the frame, runs `LoopConsole` on the run's GameLoop; without it a shipped game ignores `--cvar` with one warning; `r.vsync` is for the run only, never saved) and the editor Console panel's command line (Dear ImGui panel only; the Play loop's `time.*` commands)
  - 1.18.2 Paths, build info, stopwatch, state machine - `Core/Paths`, `Core/BuildInfo`, `Core/Stopwatch`, `Core/StateMachine` - (#571) per-platform data, config, cache and log folders and an asset base folder with listeners; version, compiler and platform strings; a real-clock or game-clock stopwatch (`Stopwatch::OnClock(name)` follows a named `Clock`, 1.1.14); a small enter/update/exit state machine
  - 1.18.3 Job system - `Core/Jobs` - (#578) `JobSystem::Global()`, `Submit` with dependencies and priorities, `ParallelFor`/`ParallelReduce`, main-thread queue (`RunOnMainThread`, `PumpMainThread`), cancel and shutdown, counters; 0 workers runs everything inline (WebGL builds without threads); threads and locks sit behind `engine/src/Core/CoreThreads.hpp`
  - 1.18.4 Memory arenas and pools - `Core/Memory` - (#578) `FrameArena` (per-frame bump allocator with a limit, `Mark/Rewind`), `PoolAllocator<T>` with stable addresses, `AllocStats`; header only
  - 1.18.5 Handles and slot maps - `Core/SlotMap` - (#578) `Handle<T>` (index plus generation) and `SlotMap<T>` so a stale handle gives nullptr instead of a dangling pointer; header only
  - 1.18.6 String ids - `Core/StringId` - (#578) `StringId` 64-bit FNV-1a hashes, the `_sid` literal, `Intern` with collision reporting
  - 1.18.7 Frame pacing - `Core/FramePacing` - (#578) `ClampFrameDelta`, `FrameTimer`, `FrameLimiter` (sleeps out the rest of a frame, a steady grid); `Application::Config::pacing = Pacing::Limiter` uses `FrameLimiter` (#585; the default is still `Pacing::Sleep`); the player and the editor do not call it, and `GameLoop::maxDelta` (1.1) applies the same clamp rule
- **Code:** `Core/CommandLine`, `Core/Console`, `Core/Cvar`, `Core/ConsoleHost`, `Core/DebugOverlay`, `Core/Paths`, `Core/BuildInfo`, `Core/Stopwatch`, `Core/StateMachine`, `Core/Jobs`, `Core/Memory`, `Core/SlotMap`, `Core/StringId`, `Core/FramePacing`, `engine/src/Core/CoreThreads.hpp`
- **API:** `CommandLine`, `Cvars::Int`, `Console::Register`, `Console::Execute`, `ConsoleInput`, `consolehost::ApplyCvarArgs`, `DebugOverlay::BuildLines`, `Paths::UserDataDir`, `BuildInfo::Version`, `Stopwatch`, `StateMachine<S>`, `JobSystem::Global`, `JobSystem::Submit`, `ParallelFor`, `FrameArena`, `PoolAllocator<T>`, `SlotMap<T>`, `Handle<T>`, `StringId`, `_sid`, `FrameLimiter`
- **Editor:** none (the player parses its command line with `CommandLine`; `editor/main.cpp` has no console window on these)
- **Docs:** `docs/engine/core_tools.md`, `docs/engine/core_runtime.md`
- **Tests:** `core_cli`, `core_console`, `jobs`, `jobs_adoption`, `arena_handles`, `frame_pacing`, `core_audit`
- **Status:** Works - merged and tested (`jobs` repeats its threaded suites; read `docs/engine/core_runtime.md` and `docs/engine/core_tools.md`, the .cpp files were not read in depth); the job system runs the engine's own work through `EngineJobs()` (Global unless `SetEngineJobs` picks another): the 2D and 3D physics bounding-box pass (scenes of 256 colliders or more), CPU skinning across `SkinnedMesh` instances (batches of 8192 vertices or more; about 3x faster with 4 workers at 200 x 2,000 vertices), `AssetManager` background decodes and `NavMeshSurface::StartBake`; `jobs_adoption` checks 0 and 4 workers give bit-identical poses and vertices (Linux only; not run on Windows). `CommandLine`, `Console`, `Cvars` and `LoopConsole` have callers outside tests (`player/PlayerRun.cpp`, `editor/ConsolePanel.cpp`, test `console_host`; the player console and the editor command line were not run on Windows); arenas, handles and `StringId` are opt-in library code
- **Open:** the runtime branch's own second console-variable registry was deliberately dropped: `Core/Cvar` is the only one (read-only, cheat and restart-required flags are a follow-up for `Cvar`); no hook of `JobSystem` stats into the Profiler window; physics pair testing and solving, culling, the software rasteriser and the other raw `std::thread` uses (networking, audio, OkayScript coroutines) do not use the job system yet; the parallel bounding-box pass is about 1% of a physics step, so 4 workers gave no measurable gain at 2,000 or 8,000 bodies (the serial path costs the same as before); 3D Classic is not bit-for-bit repeatable from run to run (about 2% of process runs, also on main, so `jobs_adoption` can fail that check now and then); no work stealing (one shared queue, per docs); `SlotMap` and `FrameArena` are not thread safe by design; `Application` does not use `FrameLimiter` yet
- **Related:** 1.10, 1.1, 8, 18, 23
- **Words:** CommandLine, console command, cvar, console variable, Paths, BuildInfo, Stopwatch, StateMachine, job system, JobSystem, ParallelFor, thread pool, arena, FrameArena, PoolAllocator, SlotMap, Handle, generational handle, StringId, string hash, FrameLimiter, frame limiter, FPS cap
- **Seen as:** no way to pass options to the player; no in-game console; a stale handle crashes; a loop over thousands of items is slow on one thread; save folder differs per platform
- **Ask me like:** "Add a `--windowed` flag to the player"; "Run the particle update on all cores with ParallelFor"; "Cap the frame rate with the FrameLimiter"

### 1.19 Property reflection
- **System:** Property Registry - Lets tools read, change and watch any component setting by its name; undo, live editing and saving use it.
  Home: `engine/include/okay/Scene/`, `engine/src/Scene/`. Entry: `engine/include/okay/Scene/PropertyRegistry.hpp`. Also called: properties, reflection, PropertyBuilder.
- **What:** A property registry so tools, undo and live editing can read, write and watch a component's fields by name (`Light.intensity`) without knowing its C++ type. Merged in #578 (2.850.0).
- **Parts:**
  - 1.19.1 Values and descriptors - `Scene/Properties` - `PropertyValue` (Bool, Int, Float, String, Vec2, Vec3, Vec4, Quat, Color, Enum, AssetPath, ObjectRef) with an exact text round trip; `PropertyDesc` with range, enum options, tooltip, group and flags (ReadOnly, RuntimeOnly, Derived, Structural); a refused value leaves the component untouched
  - 1.19.2 Registry, paths and change hook - `Scene/PropertyRegistry` - `GetProperty/SetProperty` by path (`Camera#1.depth`, `Transform.position.x`), `SetPropertyFromText`, a hook that fires once per real change with old and new value, `ScopedHookSuppression` for undo
  - 1.19.3 Snapshot, diff, apply, copy - `Scene/PropertyRegistry` - `SnapshotProperties`, `DiffProperties`, `ApplyPropertyDiff` (revert or redo), `CopyProperties`
  - 1.19.4 Builder for your own components - `Scene/PropertyBuilder` - `PropertyBuilder<Torch>("Torch", "torch", "Gameplay").AddFloat(...).Commit()`
  - 1.19.5 Built-in registrations - `Scene/BuiltinProperties` - 334 properties on 26 types per docs, a few more since `space` was added to Mover and Spinner in #586 (GameObject, Transform, Camera, Light, SpriteRenderer, MeshRenderer, 2D and 3D rigidbodies and colliders, AudioSource, ParticleSystem, Mover, Spinner, Lifetime, CameraFollow, Canvas, UIPanel); `RegisterBuiltinProperties()`
  - 1.19.7 Display names - `Scene/DisplayNames` (rows in `engine/src/Scene/DisplayNamesTable.cpp`) - THE single table of the words the editor shows about parts: plain name, group, one-line description, example, old names ("also called"), Basic settings and plain setting labels and tooltips, plus the editor's own words (Part, Object Settings, Object Template ...); `PropertyRegistry::Register` copies the setting words into `PropertyDesc::label`, `tooltip` and `level` (Simple = Basic); type names, scene records and script names never change
  - 1.19.6 Consumers - first one is `DOTween::Property` (1.2.11, #587: tweens any registered float, int, vector, colour or quaternion property by path, and the script `tween_prop`); planned: Inspector fields, per-property undo (22), keep-changes-from-Play (34.1), per-field prefab overrides (21.4) and visual-script nodes reading the registry instead of hand-written code per component
- **Code:** `Scene/Properties`, `Scene/PropertyRegistry`, `Scene/PropertyBuilder`, `Scene/BuiltinProperties`, `Scene/DisplayNames`
- **API:** `PropertyRegistry::GetProperty`, `SetProperty`, `SetPropertyFromText`, `AddChangeHook`, `ScopedHookSuppression`, `SnapshotProperties`, `DiffProperties`, `PropertyBuilder<T>`, `PropertyValue`, `PropertyDesc`, `RegisterBuiltinProperties`
- **Editor:** none (nothing in the editor, the serializer, undo or prefab code calls it; the tween engine is the only caller)
- **Docs:** `docs/engine/properties.md`
- **Tests:** `property_registry`, `display_names` (every addable part and Add Part row has a table row; saves unchanged), `registry_serializer` (coverage gate: every component class in the engine headers is registered or listed in `tests/registry_known_gaps.inc`, which only shrinks)
- **Status:** Partial - the registry, builder and built-in registrations are on main (#578) with a cross-check against the scene serializer (per docs: all 325 stored properties pass); the tween engine (`DOTween::Property`) is the only consumer so far
- **Open:** 125 component classes are still not registered (the list is `tests/registry_known_gaps.inc`, checked by `registry_serializer`; scripts, inventory, survival, terrain, voxel, spline, tilemap, animation and IK among them); only three types save through the generic record so far, every other one keeps its hand-written record; mesh geometry, particle curves and collider point lists are deliberately not properties; possible doc inconsistency: `docs/engine/properties.md` says the scene writer prints six significant digits but #575 writes the shortest exact float (`SceneSerializer.cpp` uses `std::to_chars`); subclass components need their own registration (matching is by exact type)
- **Related:** 15.2, 22, 34, 21.4, 1.5, 14
- **Words:** reflection, property registry, PropertyRegistry, PropertyBuilder, PropertyValue, property path, change hook, serialize field, inspector fields, snapshot, diff, display names, plain names, DisplayNames, Basic settings, Advanced settings, PropertyLevel
- **Seen as:** each component needs hand-written Inspector and serializer code; a value edited in Play cannot be kept; undo cannot say what changed
- **Ask me like:** "Register my component's fields once and get an Inspector for free"; "Set Light.intensity by name from a script"

### 1.20 Asset thumbnails
- **System:** Asset Database
- **What:** A cache that returns a small picture for any asset, so an asset browser can show a grid; edited files never show a stale picture.
- **Parts:**
  - 1.20.1 Cache layers - `Core/ThumbnailCache` - least-recently-used memory layer (`maxEntries`, `maxBytes`) and an optional folder of PNGs keyed by GUID, content hash, size and a tag; `Invalidate`, `Clear`, `ClearDisk`, `GetStats`
  - 1.20.2 Generators - `Core/ThumbnailCache` - `ThumbnailGenerator` plug-ins (asked newest first); built-in `ImageThumbnailGenerator` for png, jpg, bmp, tga, gif, psd, hdr through `Image::Load` and `WaveformThumbnailGenerator` for wav, ogg, mp3 (a min/max waveform)
  - 1.20.3 Scaling and placeholders - `Core/ThumbnailCache` - `BoxDownscale` (area-weighted, alpha-aware, never enlarges) and `MakePlaceholderThumbnail` tiles with the extension; a failing generator gets a red tile and is not retried every frame
  - 1.20.4 Editor use - `editor/ProjectBrowser.*`, `editor/ProjectPanel.cpp`, `editor/main.cpp` - the Project panel and the Scene Manager draw their pictures from this cache through `Browser::Thumb`; prefab, scene, material, model and mesh generators are the editor's own renderers registered with `AddThumbGenerator`; a frame budget (`Browser::ThumbFrame`) spreads the work over frames
- **Code:** `Core/ThumbnailCache`
- **API:** `ThumbnailCache::Get`, `ThumbnailCache::AddGenerator`, `ThumbnailGenerator`, `BoxDownscale`, `MakePlaceholderThumbnail`
- **Editor:** Project panel tiles, rows and info strip; Scene Manager scene pictures
- **Docs:** `docs/engine/asset_database.md`, `docs/editor/project_panel.md`
- **Tests:** `asset_database`, `project_panel_db`
- **Status:** Works - used by the Project panel (textures, audio waveforms, models, mesh files, materials, prefabs, scenes), kept on disk under `<project>/.okay/thumbs`, made again when the content (or what a prefab, scene or material uses) changes
- **Open:** pictures are made on the main thread inside a per-frame time budget, not on a worker thread (the renderers need the editor's scene objects); one picture size (128 px) scaled to the tile size; no pictures for fonts or `.okaydata`; a scene picture loads the whole scene (files over 4 MB are skipped)
- **Related:** 1.12, 20, 15.4, 2.9
- **Words:** thumbnail, ThumbnailCache, preview, icon, asset preview, placeholder, BoxDownscale, asset browser
- **Seen as:** no preview pictures for models or scenes in the Project panel; a thumbnail shows an old version of a texture; a red tile for a broken image
- **Ask me like:** "Render a thumbnail for each `.okaymesh` in the asset browser"

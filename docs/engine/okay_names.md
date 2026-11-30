# Okay names: system registry and naming proposal

> **What this is:** an inventory of OkaySpace's major systems and a proposal to give each one an `Okay` name.
> **Approved by the owner on 2026-11-29: "approve all, use your suggestions".** Every name below and every recommended
> default in "Owner decisions" is accepted (OkayEngine = the engine, the editor shown as OkayEditor; OkayGuard;
> OkayProfiler; the 15 extra names; no exe renames yet). This page does not rename anything by itself: the names are
> rolled out in the staged plan below (docs, then UI, then logs and settings with aliases).
>
> **Rollout:** stage 1 (docs) **done 2026-11-29** on branch `claude2/okay-names-1`: the names are in the feature map's
> area headings and `System:` lines, STATUS.md, README.md, docs/README.md, docs/engine/README.md and ROADMAP.md headings.
> Stage 2 (editor and launcher UI strings) is next. OkayLive (2d) was added after the approval.
>
> **Based on:** the owner's list of names (2026-11-29), checked against the code on `origin/main` at `c95568ee8`.
> Sources read: [SYSTEMS.md](../SYSTEMS.md) (the existing plain-name registry, 150 systems), the feature map,
> `engine/modules/*/module.okaymodule` (39 modules), [infrastructure_plan.md](infrastructure_plan.md),
> [own_code_roadmap.md](../status/own_code_roadmap.md), [modularization_plan.md](modularization_plan.md) (section 1.9,
> frozen names; section 6, naming), [architecture.md](architecture.md#naming), the CMake targets and `OUTPUT_NAME`s,
> `scripts/build-windows-dist.sh`, `.github/workflows/`, `supabase/` and `docs/sql/`.
>
> **Last checked:** 2026-11-29. Read only; nothing was built or run for this page.

## 1. The rule

- **Who gets an Okay name:** a system a user or a developer can point at as one thing: a whole application, a
  language, a toolchain program, or an engine area with its own home folder and doc (rendering, physics, audio).
  Classes, functions, components, single files, editor windows and small helpers do **not** get one.
- **Form:** `Okay` + one clear word, written as one word with capitals: `OkayRender`, `OkayGuard`. Established short
  forms stay where they are already known (`OkayUI`, `OkayVM`, `OkayJIT`, `OkayAOT`, `OkayCC`, `OkayMS`).
- **Command-line form:** lower case with a hyphen: `okay-build`, `okay-link`, `okay-winrun`. The display name is
  used in the UI, docs and logs; the CLI form is what people type.
- **In code:** a namespace only where one already exists or where a system is big enough to be worth it, always
  under `okay::` and lower case (`okay::render`, `okay::guard`). No namespace changes in the first stages.
- **In the UI:** the display name in titles, menus, About boxes and log prefixes (`[OkayGuard] ...`).
- **Compatibility (always):** old names stay as aliases (in [SYSTEMS.md](../SYSTEMS.md) "Also called" and in the
  code where needed). File formats and extensions (`.okayscene`, `.okayvs`, `okayac-rules/1`), scene and prefab keys,
  script APIs, visual-script node tokens, CLI flags, environment variables (`OKAY_*`), saved settings keys, CMake
  options, SQL tables and network channel names (`__ac/...`) **never change** in a naming batch
  (modularization plan 1.9). Exe names change only with a migration plan (section 6).
- **SYSTEMS.md stays the one registry of plain names.** This page adds the Okay "family" name above them. Each Okay
  name is the official name or the first "Also called" name of exactly one system in the feature map's `System:` lines
  (the main one, for example OkayInput on Input; OkayGuard is the official name of the former OkayAntiCheat system), so
  `scripts/find_existing.py` finds it, and each area heading lists the Okay names of its systems in brackets
  (`## 8. Input (OkayInput)`; format in [feature_map/README.md](../feature_map/README.md)). A name never goes on two
  systems (the generator warns). Reserved names with no system yet (OkayJIT, OkayAOT, OkaySandbox, OkayBridge,
  OkaySim), the umbrella names OkayEngine and OkayGameplay, OkayWinRun and OkayLive have no `System:` alias.

## 2. Registry

Platforms: **W** Windows (shipped in the release, tested in CI by cross-compile and Windows tests), **L** Linux (built
and tested in CI; Linux releases parked, CLAUDE.md rule 14), **Web** (Emscripten build, CI job "WebGL build"),
**X** Xbox UWP (experimental, off, compiled in CI only, never run on a console). "Tool" means a developer tool that
is not shipped.

Status is taken from SYSTEMS.md and the feature map: **Done** (works and tested), **Partial** (works for part of
the job), **Basic**, **Reserved** (name kept for planned work; no system built yet).

Name status: **established** (the name is already used for this), **new** (no Okay name today), **rename** (an
Okay name exists and would change), **clash** (the name is already used for something else).

### 2a. The owner's names (36)

| Proposed name | Today's name(s) and paths | Category | App or subsystem | Purpose | Depends on | Platforms | Status | Name status |
|---|---|---|---|---|---|---|---|---|
| **OkayEngine** | the engine: `engine/` (`okay_engine`, `okay` libs), `engine/include/okay/`, `engine/modules/` | Core runtime | Subsystem (library) | The whole engine library every program links | OkayCore and all engine systems | W L Web X | Done | **clash**: `OkayEngine.exe` is the editor today (section 3) |
| **OkayCore** | Game Loop and Time, Scenes and Objects, Scene Files, Prefabs, Save Games, Logging, Core Utilities, Property Registry, Math, Localization, Modules: `engine/include/okay/Core/`, `Scene/`, `Math/`, `Modules/`; module `core` | Core runtime | Subsystem | The loop, scenes, saving, logging and the base helpers everything else uses | OkayPlatform | W L Web X | Done (Prefabs, Localization, Property Registry Partial) | new |
| **OkayRender** | Renderer, Materials and Textures, Lighting and Shadows, Post-Processing, Culling and LOD, Fonts and Images, Cameras, Particles, Sprites and Tilemaps, Render Backends, Shaders (OkayShader), Graphics Interface (RHI): `engine/include/okay/Render/`, `Graphics/`, `Texture/`, `Optimize/`, `Render/RHI/`; modules `render3d_effects`, `particles` | Rendering | Subsystem | Draws everything: meshes, materials, light, shadows, effects, through OpenGL, D3D11/12 and WebGL | OkayCore, OkayPlatform, OkayAssets | W L Web X | Done (RHI, culling, some texture parts Partial) | new |
| **OkayPhysics** | Physics, Destruction and Projectiles: `engine/include/okay/Physics/`, `engine/src/Physics/`, `okay_physcore` lib; modules `physics2d`, `physics3d` | Physics | Subsystem | 2D and 3D rigid bodies, collisions, queries, joints | OkayCore, OkayJobs | W L Web X | Done (2 parts Planned) | new |
| **OkayInput** | Input, Input Actions: the core library `okayinput/` (`okay_input`, no engine link) and the engine part `engine/include/okay/Input/`, `engine/src/Input/`; sub-part **OkayInput Driver** (virtual controller output, [okayinput_driver.md](okayinput_driver.md), feature map 8.8) | Input | Subsystem | Keyboard, mouse, touch and controllers, and rebindable actions; the optional driver (designed, not built, blocked on driver signing) would show virtual controllers to other programs | OkayPlatform | W L Web X | Done (1 part Partial) | new |
| **OkayAudio** | Audio: `engine/include/okay/Audio/`, `engine/src/Audio/`, own WAV decoder `okay::wav`; module `audio` | Audio | Subsystem | Plays and mixes sound, 3D sound, music, the mixer | OkayPlatform, OkayAssets | W L Web X | Done | new |
| **OkayHuman** | Character Creator: `engine/include/okay/Components/Character.hpp`; with Rigging (`Components/HumanoidRetarget.hpp`, `Animation/HumanoidLibrary.hpp`) | Characters | Subsystem | Makes a player character: body, colours, hair, clothes, accessories | OkayAnimate, OkayRender | W L Web | Partial (3 Partial, 1 Works). Today it is the **blocky** built-in character, not a realistic human | new (no "OkayHuman" anywhere in the code or docs today) |
| **OkayModel** | Modeling, Meshes: `engine/include/okay/Modeling/`, the editor's Modeling tab (`editor/`), `Render/Mesh.hpp`; module `modeling` | Assets & content | Subsystem + editor mode | Build and edit 3D meshes inside the editor | OkayCore, OkayRender | W L | Done (7 Works, 2 Partial) | new. There is **no separate modeler program**: modeling is a mode of the editor |
| **OkayAnimate** | Animation, Inverse Kinematics, Ragdolls: `engine/include/okay/Animation/`, `Components/Animator*`, `FootIK`, `FullBodyIK`, `Ragdoll`; modules `animation`, `ik`, `ragdoll` | Animation | Subsystem | Plays and blends animations, IK, ragdolls | OkayCore, OkayPhysics (ragdoll) | W L Web | Done (some Partial) | new |
| **OkayScript** | OkayScript, Typed OkayScript: `okayscript/` (compiler, VM, CLI `okayscript`), `engine/src/Scripting/` (OkayScriptVM, the engine command table), `engine/src/Script/` (typed API); module `scripting_okayscript` | Scripting | Subsystem (language) + CLI | Our own programming language for games and editor plugins | OkayVM, OkayCore | W L Web | Done/Partial (3 Works, 3 Partial, 1 Basic) | **established** |
| **OkayVisual** | Visual Scripting, Action Lists, Visual Script Editor: `engine/include/okay/VisualScript/`, `editor/VisualScriptModel.hpp`, `shared/VisualScriptApp.*`, `visualscript/` (`OkaySpaceVisualScript.exe`); module `scripting_visual` | Scripting | Subsystem + app | Node graphs instead of typed code (`.okayvs`) | OkayScript | W L Web (runtime) | Done (1 part Partial; the app Partial) | new (today "Visual Scripting"; the graph text header says "OkayVS", which is frozen) |
| **OkayVM** | OkayScript's compiler and stack VM in `okayscript/` (bytecode in memory only); `engine/include/okay/Scripting/NextScriptVM.hpp` (typed OkayScript) | Scripting | Subsystem | Runs compiled OkayScript | none | W L Web | Partial (no bytecode file, no verifier: infrastructure plan, system 1) | new |
| **OkayJIT** | none | Scripting | Subsystem | Compile scripts to machine code while running | OkayVM, OkayHardware | none | **Reserved, not built** (infrastructure plan, system 2) | new |
| **OkayAOT** | none (only OkayLink, which it would use) | Scripting | Subsystem | Compile scripts to machine code ahead of time | OkayVM, OkayLink | none | **Reserved, not built** (infrastructure plan, system 3) | new |
| **OkayBuild** | Build System (`cmake/`, the CMake files), Build Tool okay-build (`tools/okaybuild/`, `build.okay`) | Tools & compilers | Tool + infrastructure | Turns source code into programs; okay-build is meant to replace CMake and Ninja | none (OkayCC, OkayMS, OkayLink as its toolchain later) | Tool: L (okay-build); CMake: W L Web X | CMake Done; okay-build Partial, not in CI or releases | rename of "okay-build" display name (CLI `okay-build` stays) |
| **OkayNetwork** | Networking, Matchmaking and Lobbies, Dedicated Server, Relay Server (`okayspace-relay.exe`), Network Security, own HTTP client: `engine/include/okay/Net/`, `relay/`, `Platform/OwnHttp*.hpp`; modules `networking`, `relay_online` | Networking & online | Subsystem + server app | Multiplayer: connections, sync, rollback, lobbies, relay and dedicated servers | OkayCore, OkayCrypto/libsodium | W L | Done (2 Basic, 1 Partial part) | new |
| **OkayBackend** | OkayBackend: `engine/include/okay/Backend/`; Server Database and Functions: `supabase/functions/`, `docs/sql/` | Infrastructure | Subsystem + server | Accounts, database, storage and server functions behind one interface; Supabase is today's provider | OkayNetwork (HTTP) | W L (client); server hosted | Partial (Local backend not built) | **established** |
| **OkaySandbox** | seeds only: `tools/okay-cli/Process.hpp` (child process, job object), OkayScript/Lua/JS step budgets | Security | Subsystem | Run scripts, plugins and tools in a locked-down process | OkayBridge | none | **Reserved, not built** (infrastructure plan, system 4) | **clash**: `sandbox/` is a demo game program and `OKAY_BUILD_SANDBOX` its CMake option |
| **OkayBridge** | seeds: Automation Link (`engine/include/okay/Automation/Link.hpp`, loopback TCP + token), game-launcher file link (`engine/include/okay/Platform/GameIpc.hpp`) | Infrastructure | Subsystem | One way for our programs to talk to each other (IPC) | OkayCore | W L (seeds) | **Reserved**: the general library is not built; the two seeds work and would move under it (infrastructure plan, system 5) | new |
| **OkayStream** | World Streaming: `Components/WorldStreamer.hpp`, `Optimize/StreamingGrid`, `Texture/Stream`, `Audio/AudioStream`; AssetManager's background loading budgets | Assets & content | Subsystem | Loads and unloads world cells and big assets as the player moves | OkayAssets | W L | Partial (2 parts Planned) | new |
| **OkayAssets** | Asset Manager, Asset Database, Data Assets, Model Import (own readers, `ImportModelData`), hot reload, Texture tool `okay-texture`: `Core/AssetManager.hpp`, `Core/AssetDatabase.hpp`, `Core/DataAsset.hpp`, `Render/` readers, `tools/okaytexture/`; module `model_import` | Assets & content | Subsystem + tool | Loads, imports, identifies and reloads every game file | OkayCore | W L Web | Partial (Model Import Partial) | new |
| **OkayUI** | OkayUI: `okayui/` (`okay_ui`, `okay_ui_render`, ...), `shared/OkayUIHost*.hpp` | UI | Subsystem (library) | Our own UI toolkit for the editor, launcher and tools (replaced Dear ImGui) | OkayPlatform, OkayRender | W L | Done (4 parts Partial) | **established** |
| **OkayPlugins** | Editor Plugins (`EditorPlugins/` OkayScript files, `examples/editor-plugins/`), engine modules (`engine/include/okay/Modules/`, `module.okaymodule`), Mods (planned) | Tools | Subsystem | Add-ons: optional engine modules and editor plugins | OkayScript, OkayCore | W L | Partial (native plugins and mods Planned) | new |
| **OkayGuard** | OkayAntiCheat: `engine/include/okay/AntiCheat/`, `engine/src/AntiCheat/` (`okay_anticheat` lib, CheatSim), `tools/okayac-rules/`; module `anticheat` | Security | Subsystem + tool | Server-side cheat checks, rule packs, detectors, bans, evidence log | OkayNetwork, OkayBackend | W L | Done (5 Works, 4 Partial) | **rename** of OkayAntiCheat (section 3) |
| **OkayPackage** | Game Export (`editor/BuildGame.cpp`, `Core/BuildPipeline.hpp`), Windows Build and Installer (`scripts/build-windows-dist.sh`, `scripts/okayspace-installer.nsi` → `OkaySpace-Setup.exe`), Web, Mobile and Console Export (`platform/`, `okay-appx`, `okay-xbox-export`), Data packs, Release Pipeline (`release.yml`) | Infrastructure | Tools + scripts | Turns a built game or the engine into something shipped: zip, installer, web page, package | OkayBuild, OkayAssets | W (installer, zip); Web; X compiled-only | Done for Windows and export; web Basic; Xbox unverified | new |
| **OkayInstaller** | OkayInstaller (`installer/core/` and `installer/windows/`, libraries `okayinstall_core` and `okayinstall_windows`, namespace `okayinstall`; `docs/engine/okayinstaller_plan.md`) | Infrastructure | Library (an installer program in stage 3) | Installs, repairs, changes, updates and removes OkaySpace and exported games, with a journal that puts a failed or interrupted change back; will replace the NSIS Setup | OkayUpdate (signed release list), OkayHardware | L tested; W run under Wine, not on Windows | Stages 1 and 2 of 6 Basic | new |
| **OkayUpdate** | Launcher Updater (`shared/SelfUpdate.hpp`, `launcher/VersionsManager.cpp`, `launcher/UpdaterCore.hpp`, `shared/UpdateSignature.hpp`, `versions.json`), Live Updates (`shared/Content*.hpp`, `tools/okay-content/`) | Infrastructure | Subsystem + tool | Updates the programs (signed, checksummed) and a game's content | OkayBackend, OkayCrypto/libsodium | W | Updater Done; Live Updates Basic | new |
| **OkayLauncher** | Launcher: `launcher/` (exe `OkaySpace.exe`, target `okayspace-launcher`) | Applications | App | The program users open first: library, projects, account, social, updates | OkayUI, OkayUpdate, OkayBackend, OkaySocial | W L | Done | new (exe stays `OkaySpace.exe`) |
| **OkayStore** | Marketplace and Workshop: `engine/include/okay/Platform/Workshop.hpp` | Networking & online | Subsystem | Browse, share and download games, scenes and templates | OkayBackend | W L | Done (per feature map) | new |
| **OkayBrowser** | Browser (5 homes): `engine/include/okay/Browser/`, `browser/` (`OkaySpaceBrowser.exe`), `okayui/screens`, `shared/Browser*`, `launcher/`; Browser Site Checker `tools/sitecheck/` | Applications | App + subsystem | Our own web browser, inside the launcher and on its own | OkayUI, OkayNetwork | W L | Basic | new |
| **OkayDebug** | Debug Drawing and Console (`engine/include/okay/Debug/`, `Core/DebugOverlay.hpp`), diagnostics, Crash Reports and Telemetry (`shared/CrashHandler.hpp`, `CrashReports.hpp`); module `dev_diagnostics` | Tools | Subsystem | See what the game is doing: debug draw, dev console, overlays, crash reports | OkayCore | W L | Basic/Partial | new |
| **OkayProfiler** (owner's list said OkayProfile; decision 3) | Profiler (`Core/Profiler.hpp`, `Debug/GpuTimer.hpp`, `Debug/FrameHistory.hpp`, `Core/FrameStats.hpp`), Performance Checks (`Optimize/SceneOptimizationReport.hpp`) | Tools | Subsystem | Measures where frame time and memory go | OkayCore | W L | Partial | new (**clash** with player Profiles, see 7) |
| **OkayTest** | Tests and Code Health: `tests/`, `engine/include/okay/Testing/` (PlayTest, TestRegistry, Regression), `okay-playtest`, CI test jobs | Infrastructure | Subsystem + tool | Automated tests: unit, play-mode and CI | everything | L (CI), W (Windows tests job) | Partial (3 Works, 3 Partial, 1 Basic) | new |
| **OkayHardware** | Hardware Detection: `engine/include/okay/Platform/Hardware.hpp`, `engine/src/Platform/Hardware*.cpp` (`okay::hw`) | Core runtime | Subsystem | Finds the CPU, memory, GPU and OS limits and picks a quality profile | OkayPlatform | W L | Partial | new |
| **OkayMemory** | `engine/include/okay/Core/Memory.hpp` (frame arena, typed pool, memory report), object pools, `Debug/MemoryTracker.hpp`, `Debug/MemoryHooks.hpp` | Core runtime | Subsystem | Fast allocation and counting of memory | none | W L Web | Partial | new |
| **OkayJobs** | `engine/include/okay/Core/Jobs.hpp` (worker pool, task graph, ParallelFor), `shared/OkayThreads.hpp` | Core runtime | Subsystem | Runs work on several CPU cores | OkayPlatform | W L | Done | new |
| **OkaySim** | pieces: fixed-step loop (`Core/GameLoop.hpp`), named RNG streams (`Core/Rng.hpp`), deterministic physics core with state hash (`okay_physcore`), frame recorder (`Core/FrameRecord.hpp`), rollback netcode (`Net/`) | Core runtime | Subsystem | Same inputs give the same game, for replays, rollback and tests | OkayCore, OkayPhysics | W L | **Partial pieces**; no engine-wide contract yet (infrastructure plan, system 7) | new |

### 2b. Major systems not on the owner's list (proposed names, for approval)

| Proposed name | Today's name(s) and paths | Category | App or subsystem | Purpose | Depends on | Platforms | Status | Name status |
|---|---|---|---|---|---|---|---|---|
| **OkayEditor** | Editor: `editor/` (target `okay-editor`, exe `OkayEngine.exe`, window and dialogs say "OkaySpace Editor") | Applications | App | The game editor | OkayEngine, OkayUI | W L | Done | new (resolves the OkayEngine clash, section 3) |
| **OkayPlayer** | Game Player: `player/` (target `okay-player`, exe `OkaySpacePlayer.exe`) | Applications | App | Runs an exported game for players | OkayEngine | W L Web | Done | new (exe stays) |
| **OkayCode** | Script Editor: `scripteditor/` (`OkaySpaceScriptEditor.exe`), `shared/ScriptIdeApp.*`, `editor/ScriptIde.hpp` | Applications | App | The code editor for OkayScript | OkayScript, OkayUI | W L | Done | new |
| **OkayPlatform** | Platform Layer: `engine/include/okay/Platform/`, `engine/src/Platform/`, `okay_platform` lib, `cmake/OkayPlatform.cmake`; `shared/FileDialog*`, `PlatformClipboard`, `PlatformDisplays` | Core runtime | Subsystem | Windows, events, GL context, audio devices, controllers, clipboard (replaced SDL2) | none | W L (Web keeps Emscripten's SDL port) | Done | **established** in CMake (`OkayPlatform.cmake`); new as display name |
| **OkayCrypto** | Cryptography: `engine/include/okay/Crypto/`, `engine/src/Crypto/` (`okay_crypto`, `okay::crypto`) | Security | Subsystem | Our own ChaCha20-Poly1305, BLAKE2b, X25519, Ed25519 | none | W L (tested); **off in releases** (libsodium is the default, CLAUDE.md rule 18) | Done but not reviewed; stays off | new |
| **OkayCLI** | Okay Command Line: `tools/okay-cli/` (target `okay_cli`, exe `okay.exe`), incl. `okay vc` (Version Control) | Tools & compilers | Tool (shipped) | `okay new / open / play / build / test / doctor / vc / mcp` | OkayEngine, OkayAutomate | W L | Partial | new (CLI stays `okay`) |
| **OkayAutomate** | Automation Commands and MCP: `engine/include/okay/Automation/`, `engine/src/Automation/`, View > Automation Link | Tools | Subsystem | A command table that scripts and AI agents use to drive the editor (`okay mcp`) | OkayCore, OkayBridge (later) | W L | Partial | new |
| **OkayCC** | C and C++ Compiler okay-cc: `tools/okaycc/` | Tools & compilers | Tool | Our own C and C++ compiler (meant to replace GCC/Clang) | none | Tool (L) | Partial; not used for releases | established CLI `okay-cc`; display form new |
| **OkayMS** | Windows Compiler okay-ms: `tools/okayms/` (`okay-cl`, `okay-lib`, `okay-pedump`) | Tools & compilers | Tool | Our own MSVC-compatible compiler and librarian | OkayLink | Tool (L) | Partial | established CLI `okay-ms`; display form new |
| **OkayLink** | the linker `okay-link`: `tools/okayms/src/link*.cpp`, `tools/okayms/cmd/okay-link.cpp`; CI job "OkayLink vs link.exe" | Tools & compilers | Tool | Our own linker for Windows EXEs and DLLs | none | Tool (L); CI compare job optional | Partial; not in releases | **established** |
| **OkayWinRun** | okay-winrun: `tools/okaywinrun/` | Tools & compilers | Tool | Runs Windows programs on Linux with our own code in place of Windows DLLs (replaces Wine) | OkayPlatform (Linux backend) | Tool (L only) | Partial (round 4) | established CLI `okay-winrun`; display form new |
| **OkayAI** | Navigation, Grid Pathfinding, Behavior Trees, NPCs: `engine/include/okay/AI/`, `engine/src/AI/`, `Components/NPCController.hpp`; modules `ai_navigation`, `ai_behavior` | Gameplay | Subsystem | Nav meshes, path finding, behaviour trees, NPCs | OkayPhysics | W L Web | Done | new |
| **OkayWorld** | Terrain and Water, Sky, Weather and Time of Day, foliage: `Components/Terrain.hpp`, `Components/Water.hpp`, `engine/include/okay/Environment/`; modules `terrain_foliage`, `sky_weather` | Rendering | Subsystem | Outdoor worlds: terrain, water, foliage, sky and weather | OkayRender, OkayPhysics | W L | Done/Partial | new (debatable, section 7) |
| **OkaySocial** | Accounts, Community, Profiles and Achievements, Voice Chat: `engine/include/okay/Platform/Account/`, `Friends.hpp`, `Messages.hpp`, `Forums.hpp`, `Profiles.hpp`, `Achievements.hpp`, `launcher/VoiceChat.hpp` | Networking & online | Subsystem | Sign-in, friends, chat, forums, profiles, achievements | OkayBackend | W L | Done/Partial | new |
| **OkayGameplay** | the gameplay modules: inventory, crafting, building, survival, health_damage, rpg_stats, weapons, vehicles, interaction, character_controllers, controllers_2d, cutscenes, dialogue_quests, tilemap2d, splines (`engine/modules/`, `engine/include/okay/Components/`, `Inventory/`, `Combat/`) | Gameplay | Subsystem (family) | Ready-made game parts you switch on per project | OkayCore, OkayPhysics, OkayAnimate | W L Web | Done (most) | new (an umbrella; each module keeps its plain title) |

### 2c. Not named (minor, or part of a bigger system)

These keep their plain names from SYSTEMS.md and sit under the system shown:

- **Under OkayCore:** Localization (and its tools), Timers and Tweens, Display Settings, Accessibility, Volumes and Zones, Undo and Recovery, Project Templates and Upgrades.
- **Under OkayRender:** Particles, Cameras, Splines, Sprites and Tilemaps, OkayShader (keeps its name; it is the `.okayshader` language), the 2D Painter (`Platform/Painter.hpp`), Screenshots and Video.
- **Under OkayUI:** Game UI (in-game menus, `engine/include/okay/UI/`; kept separate on purpose, see 4).
- **Under OkayGameplay:** Vehicles, Weapons/Combat, Inventory and Items, Crafting, Health and Survival, Building, RPG Stats, Seats, Player Controller, Ready-Made Controllers, Cutscenes, Dialogue, Quests, No-Code Behaviours, Level Design Tools.
- **Under OkayScript:** Lua Scripting and JavaScript Scripting (other languages; they keep plain names).
- **Under OkayInput:** the OkayInput Driver (virtual controller output; [okayinput_driver.md](okayinput_driver.md)). It keeps the two-word name because it is a part of OkayInput, not a system of its own.
- **Under OkayGuard:** the cheat simulator (`AntiCheat/CheatSim`), rule packs (`okayac-rules`).
- **Under OkayNetwork:** Relay Server, Dedicated Server, own HTTP (`OwnHttp*`).
- **Under OkayPackage:** the installer (`OkaySpace-Setup.exe`), the Web Game Library (`web/okayjs`), Xbox tools (`okay-appx`, `okay-xbox-export`, `okay-shaders`, `OkaySpaceXbox`).
- **Under OkaySim (later):** Replays (planned).
- **Under OkayPlugins:** Mods (planned).
- **Development process, not product names:** Documentation and the feature map, Lanes and Claims, Duplicate Guard, Third-Party Replacement Switch (`shared/OwnStack.hpp`), Examples and `sandbox/`, Automatic Checks (CI) (its test jobs belong to OkayTest, `release.yml` to OkayPackage).
- **Not extended (third-party SDK hooks, CLAUDE.md rule 19a):** Steam Integration, Cloud Services (PlayFab), Photon.

### 2d. Added after the approval

| Proposed name | Today's name(s) and paths | Category | App or subsystem | Purpose | Depends on | Platforms | Status | Name status |
|---|---|---|---|---|---|---|---|---|
| **OkayLive** | none on `main` yet; plan `docs/engine/okaylive_plan.md` (PR #1453, not merged) | Networking & online | Subsystem | Livestream overlay games (what they do is in the plan) | OkayNetwork, OkayBackend | not built | **Planned, round 1 in progress** (PR #1453) | new. In code it is **`okay::stream`**, because Live Updates (OkayUpdate) already owns `.okaylive` files and `okay::liveupdates`; do not confuse it with OkayStream (world streaming), which has no namespace |

## 3. Established names and the renames the owner's list implies

| Name today | Where it is used | Keep or change | Display form / CLI form |
|---|---|---|---|
| OkayScript | ~790 uses, `okayscript/`, module title | keep | OkayScript / `okayscript` |
| OkayUI | ~4,600 uses, `okayui/` | keep | OkayUI / none |
| OkayBackend | ~200 uses, `engine/include/okay/Backend/` | keep | OkayBackend |
| OkayLink | ~110 uses, CI job name, `OKAY_USE_OKAYLINK` | keep | OkayLink / `okay-link` |
| OkayShader | ~75 uses, `.okayshader` | keep (subsystem of OkayRender) | OkayShader |
| OkayPlatform | `cmake/OkayPlatform.cmake` | keep, promote to display name | OkayPlatform |
| okay-winrun | `tools/okaywinrun/`, its doc | keep CLI; add display form | **OkayWinRun** / `okay-winrun` (folder `okaywinrun` stays) |
| okay-ms, okay-cc, okay-build | `tools/okayms`, `okaycc`, `okaybuild` | keep CLIs; add display forms | **OkayMS** / `okay-ms`, **OkayCC** / `okay-cc`, **OkayBuild** / `okay-build` |
| OkayAntiCheat | 33 code comments, 17 docs, `cmake/OkayAntiCheatKeys.cmake`, `okay_anticheat` lib, `okayac::` namespace, `docs/online/okay_anticheat.md` | **rename to OkayGuard** (owner's list) | OkayGuard; keep `okayac-rules` CLI, the `okayac-rules/1` file format, `__ac/` channels, `OKAY_AC_*` options and `anticheat*.sql` tables as frozen aliases |
| OkayEngine | `OkayEngine.exe` = **the editor** (`editor/CMakeLists.txt` "the name the launcher looks for"; launcher looks for it in about 20 places; window title "OkayEngine"; dialogs say "OkaySpace Editor") | **clash** with the owner's OkayEngine = main engine | see below |
| OkaySpace | the product and `OkaySpace.exe` (the launcher) | keep as the product name | OkaySpace |

**Spelling to settle:** `okay-winrun` vs `okaywinrun` (folder) vs "OkayWinRun"; `okay-ms`/`okayms`; `okayac` (anti-cheat
prefix) vs OkayGuard; editor called "OkaySpace Editor" in dialogs but "OkayEngine" in the window title and exe. Rule
proposed: **display = CamelCase (`OkayWinRun`), CLI and exe-for-tools = hyphenated lower case (`okay-winrun`),
folders keep what they have** (moving folders is not worth it).

**Resolving the OkayEngine clash (recommended default):** OkayEngine means the engine (library and runtime), as the
owner listed. The editor app gets its own display name **OkayEditor** in the UI and docs. The file `OkayEngine.exe`
**keeps its name for now** because the launcher, installer, shortcuts, `versions.json` checksums and the update feed
all find the editor by it; renaming the exe is a later, separate step with a migration plan (section 6, stage 4).
Alternative: OkayEngine = "engine plus editor" product, then no exe change is ever needed, but the engine library
has no name of its own.

## 4. Overlaps and boundaries

| Overlap | Where the line falls in today's code | Recommendation |
|---|---|---|
| OkayBuild vs OkayPackage vs the compilers | Build = source to programs (CMake today, okay-build later). Package = built programs to shipped things (`BuildGame.cpp`, `build-windows-dist.sh`, NSIS, web and Xbox export). Compilers (OkayCC, OkayMS, OkayLink) are tools okay-build would call | Three names. OkayCC/OkayMS/OkayLink/OkayWinRun are shown as "the OkayBuild toolchain" in docs |
| OkayStream vs OkayAssets | Assets = load once, IDs, import, hot reload (`AssetManager`, `AssetDatabase`). Stream = which cells and big assets are loaded as the player moves (`WorldStreamer`, `StreamingGrid`, `Texture/Stream`, `Audio/AudioStream`). AssetManager's background loading budgets are listed under both today | AssetManager's async load stays OkayAssets; budgets and world cells are OkayStream |
| OkayDebug vs OkayProfiler vs OkayMemory vs OkayTest | Debug = look (debug draw, console, overlays, crash reports). Profile = measure time (`Profiler`, `GpuTimer`, `FrameStats`). Memory = allocate (`Core/Memory.hpp`). `Debug/MemoryTracker.hpp` measures memory | MemoryTracker counts → OkayProfiler; allocators → OkayMemory. Logging stays OkayCore (everything uses it). Test = automated checks |
| OkayUpdate: two updaters | program updates (`SelfUpdate`, `UpdaterCore`, `VersionsManager`) and content updates (`Content*`, `okay-content`); program updater is split over `shared/` and `launcher/` (SYSTEMS.md "Still duplicated") | One name, two parts; the existing move of `UpdaterCore.hpp` next to `SelfUpdate.hpp` stands |
| OkayVM vs OkayScript | VM is `okayscript/`'s compiler and VM; `engine/src/Scripting/OkayScriptVM*.cpp` is the engine command table, not a VM; typed OkayScript has its own `NextScriptVM` | OkayVM names the VM only. "OkayScriptVM" file names stay (internal). Typed OkayScript's VM joining OkayVM is the infrastructure plan's question, not a naming one |
| OkayBridge vs OkayNetwork vs OkayAutomate | Bridge = programs on one machine (Automation Link, GameIpc files). Network = players over the internet. Automate = the commands sent over the link | Keep three; Automation Link becomes OkayBridge's first user when built |
| OkayPlugins: modules, editor plugins, mods | engine modules (`module.okaymodule`), OkayScript editor plugins, mods (planned, `DataPack`) | One name for "add-ons"; module names and `modules=` project key stay |
| OkayUI vs Game UI | OkayUI = tool UI (editor, launcher). Game UI = designed in-game menus (`engine/include/okay/UI/`) | Kept separate on purpose (SYSTEMS.md 40.5); no new name for Game UI |
| OkayHuman vs Character Creator vs Player Controller | Character Creator = the look; Rigging = the bones; Player Controller = moving | OkayHuman = Character Creator + Rigging; Player Controller stays in OkayGameplay |
| OkaySandbox vs `sandbox/` | `sandbox/` is a demo game program; `OKAY_BUILD_SANDBOX` builds it | Keep the frozen CMake option; describe `sandbox/` as "the demo sandbox game" in docs, or move it under `examples/` (already proposed in SYSTEMS.md) |
| OkayProfiler vs player Profiles | `Platform/Profiles.hpp` = player profiles shown in the launcher | See decision 3 |
| OkayHardware inside OkayPlatform | hardware detection lives in `Platform/Hardware*` | Separate name, same folder: fine |
| Browser code in 5 homes | `okay/Browser`, `browser/`, `okayui/screens`, `shared/`, `launcher/` | Already listed in SYSTEMS.md; the name does not fix it |

## 5. Categories

| Category | Systems |
|---|---|
| Core runtime | OkayEngine, OkayCore, OkayPlatform, OkayJobs, OkayMemory, OkayHardware, OkaySim |
| Rendering | OkayRender, OkayWorld |
| Physics | OkayPhysics |
| Animation and characters | OkayAnimate, OkayHuman |
| Audio | OkayAudio |
| Input | OkayInput |
| Scripting | OkayScript, OkayVM, OkayJIT (reserved), OkayAOT (reserved), OkayVisual |
| UI | OkayUI |
| Gameplay | OkayGameplay, OkayAI |
| Networking and online | OkayNetwork, OkaySocial, OkayStore, OkayLive (planned) |
| Security | OkayGuard, OkayCrypto, OkaySandbox (reserved) |
| Assets and content | OkayAssets, OkayStream, OkayModel |
| Tools and compilers | OkayBuild, OkayCC, OkayMS, OkayLink, OkayWinRun, OkayCLI, OkayAutomate, OkayDebug, OkayProfiler, OkayPlugins |
| Applications | OkayLauncher (`OkaySpace.exe`), OkayEditor (`OkayEngine.exe`), OkayPlayer (`OkaySpacePlayer.exe`), OkayCode (`OkaySpaceScriptEditor.exe`), OkayVisual app (`OkaySpaceVisualScript.exe`), OkayBrowser (`OkaySpaceBrowser.exe`), relay (`okayspace-relay.exe`) |
| Infrastructure | OkayBackend, OkayBridge (reserved), OkayPackage, OkayUpdate, OkayTest |

Count: 36 owner names (4 reserved, not built: OkayJIT, OkayAOT, OkaySandbox, OkayBridge) + 15 proposed = **51**, plus
OkayLive added after the approval (2d) = **52**.

## 6. What a rename touches, and the staged plan

**Per system, a rename would touch:**

| Kind | Systems where it matters | Risk |
|---|---|---|
| UI strings (titles, menus, About, settings labels) | apps; OkayGuard (admin pages), OkayUpdate (launcher messages), OkayVisual, OkayCode | low; screenshots in docs go stale |
| Docs (guides, feature map `System:` lines, SYSTEMS.md, try_it) | all | low; generated pages rebuild on main |
| Log prefixes | OkayGuard, OkayNetwork, OkayUpdate, OkayBackend | low, but scripts or tests that grep logs must change with them |
| Namespaces | OkayGuard (`okayac::`), OkayUpdate (`okaycontent::`); others have none to rename | medium; add new namespace as an alias first, never remove the old one in the same release |
| Folders | none recommended | high (about 10,700 include lines, every open branch) |
| Exe names | OkayEditor (`OkayEngine.exe`); others keep theirs | **high**: launcher lookup, installer, shortcuts, `versions.json` SHA-256 entries, the update feed, Steam depots |
| Settings keys, env vars, CMake options, file formats, SQL, network channels | none: frozen | would break old projects, saves, servers and players' settings |

**Staged plan (after approval):**

1. **Docs and registry:** add each approved name to the feature map `System:` line (official name or alias), so
   SYSTEMS.md and `find_existing.py` show it; update the docs indexes. No code. **Done 2026-11-29** (`claude2/okay-names-1`):
   40 Okay names on 38 systems' `System:` lines (OkayAntiCheat renamed to OkayGuard, old name kept as "Also called"),
   Okay names in 76 area headings, STATUS.md, README.md, docs/README.md, docs/engine/README.md, ROADMAP.md headings,
   [feature_map/README.md](../feature_map/README.md) and [architecture.md](architecture.md#naming). Guides were not
   rewritten (CLAUDE.md rule 5); they say the old plain names until they are next edited.
2. **UI:** About boxes, window titles, menu text and the editor's module list show the display names. Old names in
   tooltips where people know them. `docs/try_it.md` gets "where you see the new names".
3. **Logs and settings, with aliases:** log prefixes change; any new setting or option name is added beside the old
   one, which keeps working. New C++ namespaces only as aliases (`namespace okay::guard = okayac;`), and only where
   worth it (OkayGuard, OkayUpdate).
4. **Exe names, only if the owner asks:** for the editor, the launcher accepts both `OkayEngine.exe` and a new name
   for at least one release, the installer and update feed ship both checksums, then the old one is dropped one
   release later (same pattern as CLAUDE.md rule 17).
5. **Never:** frozen names (modularization plan 1.9), folder moves for naming alone, class and function renames.

## 7. Owner decisions

1. **OkayEngine clash.** Recommended: OkayEngine = the engine; editor shown as **OkayEditor**; `OkayEngine.exe` keeps its file name until a separate migration.
2. **Compilers under OkayBuild or own names?** Recommended: own display names **OkayCC, OkayMS, OkayLink, OkayWinRun**, grouped in docs as "the OkayBuild toolchain".
3. **OkayProfile vs player Profiles.** Recommended: **OkayProfiler**, so it is not read as player profiles. If you prefer OkayProfile, docs will say "OkayProfile (profiler)".
4. **OkayAntiCheat → OkayGuard.** Recommended: yes in UI and docs; `okayac` prefixes, the `okayac-rules` tool and its file format stay as frozen aliases.
5. **New names beyond your list** (section 2b). Recommended to approve: OkayEditor, OkayPlayer, OkayPlatform, OkayCrypto, OkayCLI, OkayLink, OkayAI. Most debatable: **OkayWorld** (or leave terrain/sky under OkayRender), **OkaySocial**, **OkayGameplay** (umbrella only), **OkayCode** (or "OkayScript Editor"), **OkayAutomate**.
6. **OkayHuman scope.** Today it covers only the blocky Character Creator and rigging. Recommended: use the name now for that, and grow it; do not describe it as a realistic-human system until one exists.
7. **Exe renames at all?** Recommended: no exe renames now; display names only.

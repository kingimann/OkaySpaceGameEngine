# Claude in the editor: audit, stage 1 and the plan

Internal record. Owner's request of 2026-12-09: find out why Claude builds better maps in Roblox than in OkayEngine,
improve the existing integration (no second one), give Claude a machine-readable registry of what the engine can do,
keep every world-building function usable without Claude, and stop the lag and crashes while it works.
This note has these parts: what exists (A), the registry (B), what stage 1 added (C), what stage 2 added (C2), coding
(C3), modeling (C4), the real picture (C5), and the plan for the rest (D).
The system itself is described in `docs/engine/automation.md`; feature map 41.15 (Automation Commands) and 2.14
(World Building).

Checked by reading the code and by running the tests named in each part. Nothing here was run in the real editor
window or against the real Anthropic API (no key on the build machine): those lines say "unverified".

## A. Audit

### A1. What Claude can call today

One table of commands (`okay::automation::Registry`, `Automation.hpp`) serves three callers: the in-editor AI
assistant (`Agent.cpp`, the Messages API over our own HTTPS client, or the person's Claude Code), outside Claude apps
through `okay mcp` (`Mcp.cpp`), and scripts and tests (`okay automation`). A tool name is the command name with `.`
written as `_`. Every command has a JSON Schema, a result shape and error codes; `registry.get` (new) or
`automation.describe` gives any one in full, so they are not repeated here. By group, before this stage:

| Group | Commands | Written in |
|---|---|---|
| Looking | `scene.info / hierarchy / find / validate / state`, `object.inspect`, `transform.get`, `component.get / types / describe`, `editor.selection`, `log.read` | `EngineCommands.cpp`, `editor/AutomationEditor.cpp` |
| Objects | `object.create` (one object: kind, name, parent, position) `/ kinds / delete / duplicate / rename / reparent / set_active`, `transform.set`, `component.add / remove / set / call`, `prefab.instantiate`, `editor.select` | `editor/AutomationEditor.cpp`, `EngineCommands.cpp` |
| Looks | `material.create / get / set / assign`, `light.bake / clear_bake` | `SystemCommands.cpp` |
| Land | `terrain.info`, `terrain.stroke` (brush along points) | `SystemCommands.cpp` |
| Physics | `physics.raycast / overlap / settings / bodies` | `EngineCommands.cpp` |
| Pictures | `viewport.screenshot` | `EngineCommands.cpp` |
| Scripts | `script.run` (OkayScript, Lua, JavaScript; `automation_call` reaches every command), `script.call`, `api.functions / classes` | `ScriptRun.cpp`, `EngineCommands.cpp` |
| Editor | `scene.new / open / save`, `undo.*`, `play.*`, `model.*`, `ui.*`, `vs.*`, `prefab.*` (prefab mode), `editor.tools`, `op.list / op.run` and one `op.<id>` per menu item | `editor/Automation*.cpp` |
| Project | `project.*`, `asset.list / find / uses / used_by / import`, `build.*`, `cli.run` (the okay command line's own output as text) | `tools/okay-cli/AutomationCli.cpp` |
| Other | `anim.*`, `animgraph.*`, `timeline.*`, `nav.bake`, `job.*`, `automation.*` | `EngineCommands.cpp`, `SystemCommands.cpp` |

The system prompt (`kSystemPrompt` in `Agent.cpp`) was four short paragraphs: you are the assistant in the editor;
use the tools; look before you change; plan, one undo step per change, summarise. It said nothing about the world:
no units, no axes, no list of shapes, no sizes, no way of working for a level. MCP clients got a similar short text
(`initialize` instructions) and the `build_level` prompt, which tells Claude to build "with object_create,
transform_set, component_add ..." one step at a time.

### A2. The owner's nine abilities

| Ability | Before | After stage 1 | Still missing (plan) |
|---|---|---|---|
| Know all engine and editor functions | Partial: command list and schemas at run time, components and the script API through four separate commands; nothing in one place, nothing checked in | The engine registry: one document, `registry.get`, a checked-in snapshot, and a test that fails when code has something the snapshot lacks | - |
| Find models, textures, materials, assets | Partial: `object.kinds` gave shape names with no sizes; `asset.list` gives the okay command line's text; no sizes of prefabs or models | Shapes with measured sizes in `object.kinds`, the registry and the system prompt | Prefab, model and texture sizes of the open project; a ready-made material set (the engine ships none) |
| Terrain, buildings, roads, vegetation | Partial: `terrain.stroke` only (and it cannot create a terrain: `object.create` does not offer terrain or water); a building is a ready-made House / Tower or shapes placed one by one; roads and vegetation only through `component.add` and guessing properties | `world.place` (many things, one step), `world.scatter` (forests on a terrain); the editor's Scatter button calls the same engine function. Stage 2: `world.terrain`, `world.water`, `world.road`, `world.building`, `world.street`, scatter keep-out, `world.build` (a whole plan, one step) | Density maps for plants; the project's own prefab and model sizes (`asset.sizes`) |
| Sizes, positions, spatial relations | Missing: positions only through `scene.hierarchy deep` (too long), no bounds, no ground height | `world.objects`, `world.bounds`, `world.ground`, `world.distance` | - |
| See the viewport | Partial: a picture only when asked with `inline: true`, drawn by the test renderer (meshes and light; no sky, water effects, post effects), only from a scene camera, the Scene view or a hand-given eye | The picture comes back by default; `frame` + `side` fit an object or the scene from the top, a corner, the front ... | The Scene view's own renderer as the source (needs the running editor's renderer: Windows, unverified here) |
| Move the editor camera | Missing | `view.get`, `view.set` | - |
| Lighting, shadows, environment | Partial: lights are objects (`component.set`), `light.bake`; no access to sky, fog or base light | `scene.environment` (sky colours, fog, base light, sun disc). Stage 2: `world.lighting` (the sun's height, direction, strength and shadows, the base light, how much of a picture is black or blown out, advice) | The report measures the software renderer's picture, not the Scene view's (stage 3) |
| Floating, overlapping, unnatural placement | Missing (`scene.validate` checks links and assets, not placement) | `world.check` and `world.fix`: floating, sunk, overlap, building on a steep slope, under water, no ground, far away. Stage 2: a tree or building on a road (`on_road`) | Spacing rules; things blocking doors |
| Improve without a person | Partial: the loop exists, but stops at 40 commands / 200,000 tokens / $1 and asks before every change unless "Auto" is ticked | The prompt tells the build - check - look - fix loop; batch commands make 40 steps go much further | The limits are the owner's cost choice and were left as they are (see A5) |

### A3. Why the maps come out worse than in Roblox

General idea of what the other environment gives a model (no names or code taken from it): it runs code inside the
editor, so one request places hundreds of parts with loops and arithmetic; every part has an explicit size, position,
colour and material in one call; there is a large library of ready assets; terrain and water are built in; and the
units and axes are well known to the model. Ours, ranked by how much each one hurt:

1. **Claude built blind.** No tool gave an object's size, the ground's height or whether two things overlap, and
   the shapes had no stated sizes, so it placed things by guessing: trees inside houses, things half in the ground or
   in the air. Fixed in stage 1 (sizes, `world.bounds / ground / distance / check`).
2. **One object per call, and each call is expensive.** `object.create` takes a kind, a name and a position; rotation,
   scale and colour are each another call. A town of 200 things was about 600 commands against a limit of 40. Each
   command is also one undo step, and the editor closes an undo step by writing the whole scene out as text and
   comparing it with the last one (`EditorState::SyncHistory`), so the cost of a step grows with the scene: about half
   a second per command in a 1,500-object scene (see "Measured"). Fixed for building: `world.place`.
3. **Everything was grey.** A new shape gets the neutral grey (`Color 200,200,205`); nothing told Claude to colour
   things and colouring was one more call per object. Fixed: `color` in `world.place`, and the prompt says so.
4. **No picture unless asked, and not the picture the person sees.** `viewport.screenshot` returned a file path;
   the image itself only with `inline: true`, which the prompt never mentioned. The picture is the test renderer's.
   Half fixed: the image now comes back by default and can frame the scene or an object from named sides; the
   renderer is the same one (plan, stage 3).
5. **Reading the scene back flooded the context.** `scene.hierarchy` gives a tree of objects with ids, paths and
   component lists; the assistant cuts every answer at 8,000 characters, so a scene of 44 objects (19,925 characters
   with transforms) already came back as broken JSON. Fixed: `world.objects` (rows, filters, paging).
6. **The prompt said nothing about the world.** No units, axes, pivots or way of working. Fixed: the world notes are
   built from the registry (`EngineRegistrySummary`) and sent to the assistant and to MCP clients.
7. **Terrain, roads and vegetation were out of reach in practice.** The engine has them (Terrain with brushes,
   generators and erosion; Spline and SplineMesh for roads and fences; Foliage with scatter) but only `terrain.stroke`
   was a command, and a terrain could not even be created. Fixed: `world.scatter` (stage 1); `world.terrain`,
   `world.water`, `world.road`, `world.building`, `world.street` (stage 2).
8. **No sky, fog or base light control.** Fixed: `scene.environment`.
9. **Scripts exist but are awkward for building.** `script.run` runs OkayScript, Lua or JavaScript with loops and
   maths and reaches every command through `automation_call`, but it asks the person every time unless "Allow scripts
   without asking" is ticked, and the Okay API had no world-building area (no ground height, bounds or placing).
   Fixed in stage 2: the Okay API's `World` area (16 calls).
   Stage 2 added the `World` area to `scripts/okay_api.json`.
10. **The limits end a build early.** 40 commands, 200,000 tokens, $1 (lowered by the owner on purpose). Not changed.

### A4. Lag and crashes

Found by reading the code; each fixed one has a test in `tests/test_automation.cpp` ("Regressions" and "AI agent
stability") or `tests/test_world_build.cpp`.

| Cause | Where | State |
|---|---|---|
| A whole turn's commands ran inside one frame: `FinishTool` called `RunNextTool`, which called `FinishTool` ... for every tool call of the turn, each one closing an undo step (the scene written out). A turn of 30 calls on a big scene froze the editor for seconds. | `Agent.cpp` | Fixed: a tick runs commands for a few milliseconds (`AgentSettings::tickBudgetMs`, default 6) and the rest wait for the next tick |
| A screenshot of 4096 x 4096 at supersample 4 is about a gigabyte of pixels drawn by the software renderer on the editor's thread: minutes of a frozen window, or out of memory. PNG and base64 were also made on that thread. | `EngineCommands.cpp` | Fixed: at most 2048 x 2048 drawn pixels (supersample lowered first, then refused); PNG, the file and base64 on an `EngineJobs` worker when the caller is the editor, MCP or the assistant. The drawing itself still runs on the editor's thread (plan, stage 3) |
| A number such as `1e39` is a fine double and an infinite float. `transform.set` and every other vector or number parameter took it: an object at infinity, then boxes, rays and the camera meet infinity and NaN. | `Automation.cpp` (`ReadVec3`, `Fits`) | Fixed: refused as `invalid_params` for every command |
| Every screenshot stayed in the conversation and was sent again with each later request, and a second copy stayed with each step. | `Agent.cpp` | Fixed: only the newest pictures stay (`keepImages`, default 4; older ones become a short note); the per-step copy is dropped |
| Each screenshot with no path wrote a new file in the temporary folder, for ever. | `EngineCommands.cpp` | Fixed: 32 names used in turn |
| One undo step per command costs a whole-scene write and compare. Building one object at a time is slow and gets slower as the scene grows. | `EditorState::SyncHistory` | Worked around for building (`world.place`, `world.scatter`, `world.fix` are one step each). The undo step itself is unchanged: plan, stage 5 |
| `scene.hierarchy` and `scene.find` build their whole answer however big the scene is; the assistant then cuts it. | `EngineCommands.cpp` | Not changed; `world.objects` is the bounded way to read a scene and the prompt says to use it |

Checked and not a cause: commands run on the editor's main thread between frames (`LinkFrame`), so a command never
changes the scene while the editor walks it; the HTTP request runs on a worker and is polled; a long command is a job
that is pumped in slices; C++ exceptions in a handler become an `internal` error (`Registry::Run`).

Unconfirmed (suspected from reading, not reproduced; needs the real editor on Windows):
- the chat window drawing a very long reply or step list every frame (`editor/AutomationPanel.cpp`; the layout is
  cached per revision, the step list was not measured);
- "Undo this reply" after more than 100 undo steps in one run (the history keeps 100: the undo is refused, not a crash);
- the Claude Code path: a second program (`okay mcp`) and the link on 127.0.0.1 answer each call; a slow or dead
  `claude` program was only tested with a fake one;
- the real Scene view redrawing a scene of thousands of separate objects that Claude placed one by one (a forest as
  2,000 objects instead of one Foliage layer).

### A5. Decisions taken (the safe default; the owner can change them)

- The limits (40 commands, 200,000 tokens, $1) were not raised. With batch commands a detailed map fits in far fewer
  commands; a long look-and-fix loop can still reach the token limit.
- `viewport.screenshot` now returns the picture unless `inline` is false (it was the other way round).
- No Roblox names, tool names or code were used anywhere; only the general ideas listed in A3.

### Measured

Printed by `test_automation` on 2026-12-09 (Linux, Release build, a shared and busy machine: read the sizes, not the
exact milliseconds):

- 44 objects read back: `world.objects` 3,008 characters; `scene.hierarchy` with transforms 19,925 characters (the
  assistant cuts an answer at 8,000, so that one arrived as broken JSON).
- 1,500 rocks in one `world.place`: about 0.4 s and one undo step. One `object.create` in that scene: about 0.49 s
  each (the whole scene is written out and compared for every undo step), so the same 1,500 one at a time would take
  about 12 minutes of frozen frames, and far more than the 40-command limit.

## B. The engine registry

- What it is: `okay/Automation/EngineRegistry.hpp`. One JSON document built from the live tables, never typed twice:
  `about` (units, axes, how objects and colours are written), `commands` (every command with its JSON Schema, result,
  errors, flags), `editorActions` (every menu item as `op.<id>`), `components` (every component with its properties:
  type, range, unit, options, default, and its methods; from `PropertyRegistry` and the script bindings, the tables
  the Inspector and the scene files use), `scriptApi` (the Okay API as bound in the build; the source stays
  `scripts/okay_api.json`), `kinds` (the ready-made shapes with sizes measured from their meshes, lights, empty),
  `environment` (sky, fog and light settings with ranges and defaults; the same table `scene.environment` runs on),
  `assetKinds` (the kinds of file a project holds, with extensions), `materials` (what a material file is; physics
  presets; the engine ships no ready-made visual materials).
- Loadable without Claude: `EngineRegistryJson(commands)` in C++, the `registry.get` command (a section, or one entry
  by name), and the checked-in file `scripts/okay_registry.json`.
- Generated and checked: `tests/test_engine_registry.cpp --write` writes the file from the same command table
  `okay mcp` serves (engine, editor and okay command line commands). The `engine_registry` test fails, naming each
  one, when a command, editor action, component, script API entry, shape, setting or asset kind exists in code but
  not in the file.
- The assistant's system prompt and the MCP `initialize` instructions are built from it (`EngineRegistrySummary`):
  units and axes, every shape with its size, the building commands, the build - check - look - fix loop, and
  "look things up with registry_get". It names a command only when the table has it.
- Project-specific things (which prefabs and textures this project has) are asked at run time (`object.kinds`,
  `asset.list`), not stored.

## C. Stage 1: engine functions first, commands as thin wrappers

Engine (no editor, no AI): `okay/Scene/WorldBuild.hpp`, namespace `okay::world`. The shape tables moved from
`editor/SceneAddMenu.hpp` to `okay/Scene/WorldKinds.hpp` (the editor's menus alias them).

| Engine function | Command | What it does |
|---|---|---|
| `Kinds`, `FindKind` | `object.kinds` (sizes added), registry `kinds` | The shapes with real sizes and where their lowest point is |
| `ListObjects`, `Describe` | `world.objects` | The scene as rows: path, kind, position, rotation, box size, children; filters and paging |
| `ObjectBounds`, `GroundAt`, `Distance`, `OverlapDepth`, `ObjectsInBox` | `world.bounds`, `world.ground`, `world.distance` (`physics.raycast` already casts rays) | Boxes, the ground's height, slope and water at points, gaps and overlaps |
| `Place`, `MakeShape`, `CheckItem` | `world.place` | Many objects (shapes, lights, empties, prefab files) with position, rotation, scale, colour, parent, on the ground: one undo step. `EditorState::CreateMesh` calls `MakeShape` too |
| `SnapToGround` | `world.snap_to_ground` | Rest objects on the ground |
| `Scatter`, `ScatterLayer` | `world.scatter` | A nature shape planted over a terrain into its Foliage layer; the Terrain inspector's Scatter button calls it |
| `Check`, `Fix` | `world.check`, `world.fix` | Floating, sunk, overlap, building on a steep slope, under water, no ground, far away; fix settles floating and sunk |
| `ViewAngles`, `FrameView`, `ViewFromEye` | `view.get`, `view.set`; `viewport.screenshot` `frame` / `side` | Where a camera stands to fit a box from a named side; the Scene view camera (`Host::SetEditorView`) |
| - (`Scene::RenderSettings`) | `scene.environment` | Sky colours, fog, base light, sun disc |

Scripts reach all of them through `automation_call` inside `script.run`, and since stage 2 through the Okay API's `World` area.

Tests: `world_build` (`tests/test_world_build.cpp`: the engine functions on real scenes), `automation`
(`tests/test_automation.cpp`: the commands on the editor's state with undo counts, the regressions, the agent with a
fake API), `engine_registry` (the snapshot).

## C2. Stage 2: world-building operations

Engine first again (`okay/Scene/WorldBuild.hpp`; the code is in `WorldBuild.cpp`, `WorldBuildLand.cpp`,
`WorldBuildStructures.cpp`), then one thin command each (`WorldCommands.cpp`) and one script call each
(`OkayApi_World.cpp`). Every command checks its numbers (finite, in a stated range, counts capped) and is one undo
step; `registry.get` lists them all.

| Engine function | Command | Script (`Okay.World.`) | What it does |
|---|---|---|---|
| `MakeTerrain`, `ShapeTerrain`, `CheckTerrainShape` | `world.terrain` (make, or reshape with `object`); `object.create` kind `terrain` | `make_terrain` | A terrain of a size and detail, generated from a seed (hills, mountains, plains, plateau, islands, ridges, canyons, flat), then erosion, slumping, smoothing, terraces and a height range; the Terrain class's own whole-map operations |
| `MakeWater` | `world.water`; `object.create` kind `water` | `make_water` | A water surface from one of Water's presets at a level, size and depth |
| `LandHeight` | (inside the others) | `ground_height`, `ground_slope`, `has_ground` (GroundAt) | The land's height for building: the highest terrain at the point, else the physics ground |
| `MakeRoad`, `OnRoad` | `world.road` | `make_road`, `on_road` | A road or path along points: sampled every few metres, the terrain levelled across its width (every grid point near the middle line pulled to the line's height, full across the road, a smoothstep shoulder outside), smoothed along it, a Catmull-Rom Spline through the samples and a SplineMesh sweeping the road profile. One object; ground for the check |
| `MakeBuilding`, `CheckBuilding` | `world.building` | `make_building` | Walls with a doorway and a door set into it, windows on every floor, a ceiling and a gable, hip or flat roof, under one parent turned so the door faces a side or a point; the terrain under it levelled (on a floor: a plinth down to the lowest corner). The parts touch and never overlap; the parent's trigger box makes it one thing for the check |
| `MakeStreet` | `world.street` | - | Lots along a road on a regular spacing, both sides or one, every door facing the road, set back from its edge; a lot that is taken, steeper than 20 degrees, off the ground or on a road is skipped |
| `Scatter` (keep-out added) | `world.scatter` `keepOut`, `avoidRoads`, `avoidBuildings`, `avoidWater` | `scatter` | Plants are taken out again where they landed on a road (plus a metre), in or beside a structure (a metre and a half), under water, or in a given area |
| `Check` (`on_road` added) | `world.check` | `problem_count`, `problems` | A plant or a building whose trunk or footprint is inside a road's width at the road's height |
| `Lighting` | `world.lighting` | - | The brightest directional light's height above the horizon, the way it comes from, strength and shadows; other lights; base light, fog, sky; from a 192 x 108 software picture of the scene the share of nearly black (luma below 0.08) and blown-out (above 0.96) pixels; plain advice |
| - | `world.build` | - | Up to 40 building commands in one call and ONE undo step (world.*, scene.environment, terrain.*, object.*, transform.*, component.*, material.*, model.*, prefab.instantiate); every step is checked before any runs; a 20 second budget |
| - | - | `size_of`, `center_of`, `gap_between`, `place`, `rest_on_ground` | Stage 1's functions for scripts |

Also: the system prompt and MCP instructions (`EngineRegistrySummary`) name the new commands. Two bugs found by the
new tests and fixed, both "a scene does not read back as the same text", which made the editor refuse Redo (undo and
redo replay the scene as text): a road's SplineMesh was saved as a cube placeholder until its next rebuild
(`SceneSerializerParse.cpp` now builds it when it is read, when its curve is on its own object), and the objects were
numbered with the scene's own positions, so the unsaved chunks of a plant layer (stage 1's `world.scatter`) left gaps
that a reloaded scene did not have (`SceneSerializer.cpp` now numbers only the written objects).

Tests: `world_build` (land heights against hand-worked values, the same seed gives the same land; roads on a floor
and over hills, measured against the ground every half metre and across their width; two roads meeting; the check's
`on_road`; buildings: footprint and height against hand-worked sizes, door side, no part inside another, on a
hillside; a street of 20 with every door facing the road and a clean check; a forest kept off the street; the street
saved and loaded reads back the same; the lighting report for no sun, a noon sun, a low sun and a test picture),
`automation` (the commands with undo counts, bad input refused, a whole plan in one `world.build` undone and redone
in one step), `okay_api` (the World area from an OkayScript script; every entry bound in OkayScript, the typed
language and visual scripts), `engine_registry` (the snapshot).

What stage 2 did not do (left in the plan): density maps for plants; `asset.sizes` (the project's prefab and model
sizes); the Scene view's own picture (stage 3: `viewport.screenshot` and `world.lighting` still draw with the software
renderer); the MCP `build_level` prompt still names the stage 1 commands (it has an OkayScript port that would have to
change with it; the instructions sent with every MCP session do name the new ones).

## C3. Coding, end to end (2026-12-10)

Owner, 2026-12-10: "How well is Claude integrated into the engine. I want it to work so well it can model stuff and
code." Branch `claude/claude-integration-4`.

The chat: the AI Agent tab as a chat was already on main (#1600, squash of `claude2/ai-assistant` up to 9a111e515).
The branch's one later commit (e1c789195, "WIP ... request size for tool search not measured yet") only put a
placeholder in `docs/editor/ai_assistant.md`; main already has the measured line (62,390 bytes sent, 1,283 read up
front, printed by `test_automation`). Nothing was left to merge.

Before: Claude could run throw-away code (`script.run`), check OkayScript files through the command line
(`script.check`, only in a project, only OkayScript), and press Play and step frames (`play.*`). It could not write a
script file, put it on an object, or see what the game did with it except by reading the whole log; nothing told it
the hooks or that a name it wrote did not exist until the game ran.

| Need | Command | What it does |
|---|---|---|
| Create, replace, change a script | `script.write`, `script.edit`, `script.read` | One undo step each (the file and the objects that run it); a line diff; the check in every answer; a starter script for a new file; exact-text or line-range edits, all or none, with a hint when the text to find is not there exactly |
| Know it compiles and calls real functions | `script.check` | Parser errors with line and column for every language the build runs; unknown `Okay.<Area>.<name>` with the nearest name; other engines' names; misspelt hooks (warning) |
| Put it on an object | `script.attach`, `script.detach` | A Script component running the file, with per-object settings |
| See it run | `play.test` | Play, N frames or seconds, keys, clicks on objects (at the object's middle on the game screen, so the scene's own pointer code sends `on_click`), errors / warnings / script output from the log, watched objects' position, turn and colour, Stop |
| Write calls that exist | registry `scriptApi` (now with the hooks) and the prompt | The summary names every hook and area and how to list an area's calls |

The prompt (`EngineRegistrySummary`, also MCP's instructions) now has a "Game scripts" paragraph: write - attach -
check - play.test - read - fix, the OkayScript shape, the events and the areas, and "only call functions that exist".

Tests (`test_automation`): "Coding: script.write / edit / read / check / attach / detach ..." (the file and diff, line
and column of a wrong name, all-or-nothing edits, one Undo per write, line edits, the check in Lua, JavaScript and
OkayScript, attach with settings, play.test with a click turning the cube red and turning it, a failing script
reported, a broken text never replacing a working one, bad input refused) and "AI agent writes a game script" (a fake
Messages API sends what a model would: a first version with a wrong name, the fix, attach, a test run; the run ends in
5 requests, the model sees `compiles:false` then `true` and a clean `play_test`; the whole run undoes as one).

Not done: C# was not built here (the commands call `CreateScriptVM("csharp")` where the build has it); the check does
not know an object's own variables or a script's types beyond what each language's parser reports; `play.test` reads
the log, so an error a language does not log is not seen.

## C4. Modeling things people recognise (2026-12-10)

Before: `model.shape` made one shape at a time (box, cylinder, sphere, cone, prism, stairs, lathe, outline, pipe),
`model.apply` ran the operations table, `model.template.*` made whole models from 25 guided templates, `model.info` and
`model.check` read one mesh back. What was missing for "make me a chair": a way to put many coloured parts together in
one step, a check of the result against the real thing, a look from several sides at once, and a way from the plain
word to the template that already makes it.

| Need | Command | What it does |
|---|---|---|
| Common props from a word | `model.template.make {template: "chair"}` (and "car", "tree", "house", "street lamp", ... 60 words) | The word's guided template and start design; a word with no template (table lamp, floor lamp, bench, stool, mug, bottle, vase, traffic cone) is built from a parts recipe; `model.template.list` lists the words |
| Many parts, one step | `model.build` | Parts with real sizes, placed by the middle (or bottom) of their box from the model's foot, turned, coloured, smooth-shaded when round (`Mesh::ComputeAutoSmoothNormals`), changed with `model.apply` steps, under one object; ONE undo step; every part checked before anything is placed |
| Sizes and proportions | `model.measure` (also the answer of `model.build`) | Overall size, each part's size, middle, bottom and top from the foot, parts that float or stand apart (groups of touching boxes), each part's mesh check, and with `as` the real thing's usual height, length and width (typed here from general knowledge, 36 kinds) with "too big / too small" |
| A picture from named sides | `viewport.screenshot {frame, sides: [front, right, top, corner]}` | Up to six framed views in one picture (a grid, left to right then top to bottom) |

The prompt (`EngineRegistrySummary`) teaches: try the word with `model.template.make`; otherwise block out with
`model.build` using real sizes; `model.measure` with `as`; look from four sides; refine.

Tests (`test_automation`, "Modeling props ..."): chair, table, lamp, car, tree, house, bench and mug made from their
words; each measured as plausible for the real thing, every mesh passes the check, a four-side picture drawn; a snowman
from parts is one undo step with the floating hat reported; a bad part changes nothing; a too-small "chair" is called
too small. Pictures: `OKAY_SHOT_DIR` (the owner's copies were written outside the repository).

Geometry the modeling system does not have yet (for the modeling agent; nothing was added to `engine/Modeling` here):
- an outline with dents pushed into depth (`model.shape` outline refuses a concave outline: an L, a C, a star);
- a profile swept along a path (a pipe is round only: a picture frame, a moulding, a rail);
- a loft between two or more outlines (a boat hull, a car body);
- a rounded box (a box with a bevel radius on every edge, as one shape: cushions, phones, furniture);
- a torus / ring (a tyre, a handle, a donut);
- an exact boolean (the `boolean` operation rebuilds the surface from blocks, so cut holes are blocky and colours go);
- bevel the edges of a whole part without picking them (`bevel_edges` needs edges picked).

## C5. Stage 3: the real picture (2026-12-10)

`viewport.screenshot` now asks the host first (`Host::CaptureView`). The running editor answers through
`oked::automation::ViewCaptureHook()`, which `editor/main.cpp` sets to `CaptureViewForAutomation`: OkayRenderer (the
renderer the Scene view uses: sky, water, post effects) draws the asked view at the asked size, at most 1280 x 720 a
view, with the same view maths as the software picture (`testing::SceneViewFor`, split out of `RenderSceneToImage` so
both use one copy). It runs when the command runs (between frames: the link, MCP and the AI agent run commands there),
not inside the views' own drawing; the GL contexts are released and restored as the camera-stack pass does. The software
renderer stays the fallback: headless hosts, a bigger picture, or a failure (the answer then has a note). The answer
names the renderer; `renderer: "software"` or `"editor"` asks for one.

Tests (`test_automation`, "viewport.screenshot through the host's renderer ..."): headless with no hook (software;
`editor` refused), a hook that draws with OkayRenderer's own software backend (the same call the editor makes; one view
and four sides), a picture too big for it (software), a hook that fails (software with a note; `editor` refused).
Unverified: the editor's own hook on a graphics card (main.cpp was only compiled for syntax here, not built or run;
Windows not run). `world.lighting` still measures the software picture (stage 4's rest).

## D. Plan

In dependency order. Each stage: what exists, the gap, how it is tested.

**Stage 2 - world-building operations.** Built (C2). Left: density maps for plants (exists: `Foliage` brushes and
`world.scatter` with keep-out; gap: a painted or generated map that sets how dense each place is; test: plant counts per
area follow the map); `asset.sizes` (gap: the project's prefab and model boxes and texture pixels, read once and cached;
test: a prefab of known size); the MCP `build_level` prompt and its OkayScript port naming the stage 2 commands.

**Stage 3 - seeing the real picture.** Built (C5): `Host::CaptureView`, the editor's OkayRenderer hook, the software
fallback. Left: run it in the editor on the owner's PC (unverified here); `world.lighting` on the captured picture.

**Stage 4 - lighting evaluation.** Built early, with stage 2 (`world.lighting`, C2). Left: measure the Scene view's
own picture once stage 3 gives one (sky, water and post effects change what is too dark or bright).

**Stage 5 - the loop without a person.** (2026-12-10: `automation.batch` all or nothing and `undo.checkpoint` /
`undo.rollback` were added for the Core lane, tracker C-3 to C-5; the per-object undo is still to do, C-10.) Exists: the agent loop, limits, approval, undo of a run. Gap: a build mode
that runs build - check - look - fix until `world.check` is clean and a picture budget is used, without asking at
every step (the owner chooses the limits); the undo step made cheaper for big scenes (a per-object delta instead of
writing the whole scene). Test: the agent with a fake API reaches a clean check in a bounded number of requests; undo
cost measured on a 5,000-object scene.

**Stage 6 - test maps, judged honestly.** No API key is on the build machine and none will be asked for there. So:
- *Here, with no AI:* `tests/test_world_maps.cpp` runs scripted plans (a village, a forest valley with a lake, a road
  town) through the same engine functions, then `world::Check` must be clean, and it draws four views of each (top,
  two corners, low) to `OKAY_SHOT_DIR` (a temporary folder, never the repository). The pictures are shown to the
  owner, who judges them; the score the test prints is the check's counts and how much of each picture is drawn.
- *On the owner's PC, with the owner's key or Claude plan:* the same three briefs typed into the AI chat, the same
  check and views, and the owner compares them with the scripted ones and with Roblox. That is the only real test of
  "Claude builds a good map", and it is unverified until then.
- The scripted plans are the first version of the rule-based generator the owner wants later: it calls
  `okay::world` directly.

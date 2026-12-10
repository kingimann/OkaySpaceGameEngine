# Automation capabilities: the tracker

Internal record. Owner's request of 2026-12-10: a native development automation system for OkayEngine that goes past a
basic MCP integration. It gives full access to our own modeling tools, scripting systems, world builder and editor, so
that an outside AI or our rule-based OkayBuilder can make complete, good games without Blender, Roblox Studio or any
other outside program.

This page is the one list of what exists, what is tested and what is missing. It does not describe how the system works:
that is `docs/engine/automation.md` (the Registry, hosts, jobs, MCP, the link), `docs/design/claude_integration_audit.md`
(Claude in the editor) and feature map 41.15 (Automation Commands), 2.14 (World Building), 3.14 (Modeling).

## What this builds on (it is not a new system)

One table of commands, `okay::automation::Registry` (`engine/include/okay/Automation/Automation.hpp`), already serves
every caller through one call path, `Registry::Run`: schemas for every command, structured errors, one undo step per
changing command, long commands as jobs with progress and cancelling. MCP (`Mcp.hpp`), the editor link (`Link.hpp`),
`okay automation`, the AI chat (`Agent.cpp`, `Chat.cpp`) and scripts (`script.run`'s `automation_call`) are interfaces
to that table. Every new capability is a command in that table (or an option of an existing one), calling the system
that already does the work: Modeling, Terrain, World (`okay::world`), Visual Scripting, OkayBuilder, OkayScript. MCP
stays an interface, never the place where the work is done.

## How a status is given

A capability is **never** marked Tested because its command exists.

| Status | Meaning |
|---|---|
| **Tested** | The command exists, an integration test runs it on the real system (the editor host, headless) and checks that the result is correct and usable (a mesh that passes the model check, a script that compiles and runs, a scene that loads after save), and a negative test checks its errors. |
| **Implemented** | The command exists and works by hand, but the integration test above is missing or partial. |
| **Incomplete** | Part of it works (say which part). |
| **Missing** | No command does it yet. |
| **Unverified** | Tested headless here, but never seen in the editor window on Windows or against a real AI client. Added to the status above, e.g. "Tested, Unverified (editor window)". |

Each row names its command(s) and its test. Rows are added, never renumbered. Every PR that adds or changes a command
updates its rows here in the same PR.

## Callers (part 6 of the request)

The same command must be reachable from every caller below. A row is Tested only when the caller's own test runs a
real command through it.

| ID | Caller | How it reaches the table | Status |
|---|---|---|---|
| X-1 | MCP clients (Claude Desktop, Claude Code, others) | `okay mcp` (stdio), `okay mcp --editor` through the link; in process `McpServer` | Tested (`automation_mcp` runs a real `okay mcp`; `automation` "MCP" suites in process); Unverified (a real Claude client) |
| X-2 | The in-editor AI chat | `Agent.cpp` (API key) and `editor/AutomationClaudeCode.cpp` (Claude Code) | Tested with a fake Messages API and a fake `claude` (`automation`: the agent suites, "AI agent writes a game script"); Unverified (real API, real Claude Code, the editor window) |
| X-3 | OkayScript, Lua, JavaScript scripts | `script.run`'s `automation_call` (the shared script table's `Automation.Call`) | Tested (`automation` "script.run": each language calls a command, one undo step); only inside a script that script.run runs |
| X-4 | Visual scripts | `Automation.Call` is in the shared script table, so the typed table may show it as an Engine API node, but it refuses outside script.run, and no node is made or tested for calling a command from a game's graph | Missing (no tested node; the call refuses in a running game by design) |
| X-5 | OkayBuilder | OkayBuilder resolves setups against the Visual Script registry and builds graphs directly (`docs/design/okaybuilder.md`); it does not call the command table | Missing |
| X-6 | Editor automation (menus, ops) | `op.list` / `op.run` / `op.<id>` | Tested (`automation` "Ops": every menu item listed, a greyed one refused, aliases) |
| X-7 | Outside programs | `okay automation`, the editor link (127.0.0.1 + token), the C interface (`okay_automation_run`) | Tested (`automation` "Link": the link with its token, refused without it); C interface: `capi` tests name it, not audited here |

Counted on 2026-12-10: of the 149 commands in the snapshot before this round, 132 are named in some test (`tests/*.cpp`,
`tests/scripts/*.py`); named is not the same as checked for a correct, usable result. Never tested by name:
anim.set_param, animgraph.remove_transition, asset.find / import / used_by / uses, build.targets, component.remove,
object.set_active, play.state, prefab.revert / state, project.settings, scene.check, scene.state, timeline.info, vs.list.

## Lanes

The work is split so no two lanes edit the same files. Each lane audits its part first, fills its section below with
what exists (Tested / Implemented / Incomplete) and what is missing, then builds in the order of its section.

| Lane | Parts of the request | Section here | Owns |
|---|---|---|---|
| Core | 5 (visual feedback), 6 (callers), 7 (reliability) | C, V, X | `engine/src/Automation/Automation.cpp`, `Mcp.cpp`, `Link.cpp`, `Agent.cpp`, `Chat*.cpp`, capture, the integration test harness |
| Modeling | 1, 2 | M, MV | `engine/*/Modeling/`, `editor/AutomationModeling.cpp`, the Modeling window |
| Scripting | 3 | S | `engine/src/Automation/ScriptRun.cpp`, `editor/AutomationVs.cpp`, `script.*`, `vs.*`, `api.*`, the Script Editor |
| World | 4 | W | `engine/src/Automation/WorldCommands.cpp`, `okay::world`, nav, NPC and objective commands |

## C. Reliability and performance (part 7)

| ID | Capability | Command(s) | Status | Test |
|---|---|---|---|---|
| C-1 | Structured errors (code, message, details) for every command | `Registry::Run` | Tested | `automation` "Registry" (unknown command with near names, bad parameters, play refusals, a C++ exception as `internal`) |
| C-2 | Long commands as jobs: progress, cancelling | `job.*`, `Call::StartJob` | Tested | `automation` "Jobs", "MCP progress and cancellation"; `automation_mcp` |
| C-3 | Batch: many commands in one call, one undo step | `automation.batch` (any commands), `world.build` (building commands, 40 steps), MCP JSON-RPC batches (several calls in one message; each its own undo step) | Tested | `automation` "Transactions" (four commands, one undo step, undone and redone together) |
| C-4 | Transactions: a group of commands that all apply or none do | `automation.batch` (atomic, the default) | Tested | `automation` "Transactions": a failing third step takes the first two back; an unknown command, bad parameters or a command that cannot be undone (scene.save, play.*) are refused before anything runs. Limits: refused while playing; after a rollback the undone partial batch stays on the Redo list |
| C-5 | Checkpoints and rollback across many commands | `undo.checkpoint`, `undo.rollback` | Tested | `automation` "Transactions": three separate commands taken back in one call; refused after a new scene. Limit: the history keeps 100 steps, so a checkpoint further back is refused, not half undone |
| C-6 | Undo and redo | `undo.*` | Tested | `automation` (every changing command's undo count; script files and Model Files ride on the step) |
| C-7 | Permission controls (which callers may run which commands) | The chat: Only chat / Look / Look and change, tool groups, Ask before every change (Allow / Allow all / Deny), script.run always asks unless allowed; the link: 127.0.0.1 and a per-session token, "Allow scripts from Automation" | Incomplete | The chat's and the link's own checks are tested (`automation`); there is no per-caller allow-list in the Registry itself: an MCP client through the link may run every command |
| C-8 | Asynchronous calls that do not block the editor's frame | jobs, the link pump, the agent's tick budget | Tested | `automation` "Jobs", "AI agent stability" |
| C-9 | An integration test for every command | | Incomplete | 132 of 149 commands are named in a test (see Callers); which of those check a usable result is not audited command by command |
| C-10 | Undo cost on big scenes (a per-object change instead of the whole scene) | `EditorState::SyncHistory` writes and compares the whole scene per step | Missing | Measured in the Claude audit: about 0.5 s per command on 1,500 objects; batch commands (`world.place`, `automation.batch`) work around it |

## V. Visual feedback (part 5)

| ID | Capability | Command(s) | Status | Test |
|---|---|---|---|---|
| V-1 | Viewport screenshot | `viewport.screenshot` | Tested (software renderer; OkayRenderer through `Host::CaptureView` with its software backend); Unverified (the editor's OkayRenderer on a graphics card, Windows) | `automation` "viewport.screenshot through the host's renderer", "Screenshots" |
| V-2 | A view from any camera position | `view.get` / `view.set`, `viewport.screenshot` camera / editor / eye and target / frame + side | Tested (frame and side, eye and target, view.set; `automation`); Unverified (the editor's Scene view camera in the window) | `automation` "World" |
| V-3 | One object against a neutral background | `viewport.screenshot` `frame` + `isolate` | Tested | `automation` "viewport.screenshot through the host's renderer" (the ground left out, every Mesh Renderer on again after) |
| V-4 | Depth, normal and object-id pictures | | Missing | |
| V-5 | Before and after comparison | `viewport.screenshot` `compareTo` (an earlier picture's path) | Tested | `automation` "viewport.screenshot through the host's renderer" (a moved cube: changed pixels, the changed box, a picture of the change; the same view twice: same) |
| V-6 | Runtime behaviour: play for N frames, read state and log | `play.test` (Play, frames or seconds, keys, clicks on objects, errors / warnings / output, watched objects, Stop), `play.*`, `log.read` | Tested | `automation` "Coding" (a click turns the cube red, it turns, a failing script is reported) |
| V-7 | Several sides of one object in one picture | `viewport.screenshot` `sides` | Tested | `automation` "Modeling props" (four sides of each prop) |

### Core lane: next, in order

1. C-10 the cheaper undo: a step that records only the objects a command touched (exists: `EditorState::SyncHistory`
   writes and compares the whole scene; test: undo cost on a 5,000-object scene, and the same scene text after undo).
2. C-7 per-caller permissions in `Registry::Run` (a caller name and an allow-list in `RunOptions`, set by MCP, the link,
   the chat and scripts; test: a look-only caller refused a change with `refused`). Mcp.cpp has an OkayScript port that
   must change with it.
3. X-4 / X-5: one engine call that runs a command from a visual-script node and from OkayBuilder's plan (exists:
   `Automation.Call` in the shared script table, refused outside script.run; OkayBuilder builds graphs directly).
4. V-4 depth, normal and object-id pictures (the software renderer keeps a depth buffer; object ids need a pass).

## M. Modeling (part 1) and MV. Modeling intelligence (part 2)

To be filled by the Modeling lane's audit (vertex / edge / face editing, extrude, bevel, subdivide, inset, loop cut,
booleans, sculpt and smooth, procedural and parametric shapes, symmetry, merge and separate, retopology and
optimizing, UV unwrap and pack, materials and textures, baking normal / displacement / AO, LODs, collision meshes,
skeletons, rigging and skin weights, modifiers; inspect from several sides, topology and sizes, holes, overlapping faces,
bad normals, non-manifold edges, UV stretch, polygon budgets, comparison with reference pictures, repair, refining
without starting over).

## S. Scripting (part 3)

To be filled by the Scripting lane's audit (project structure, API discovery with signatures, reading scripts and
graphs, writing whole gameplay systems, changing code safely, dependencies and references, syntax and type checks,
compiling and running in a controlled place, runtime failures, profiling, generated tests, reusable modules, visual
script graphs with connections, layout and checks; a call to an API that does not exist is always caught).

## W. World and scene generation (part 4)

To be filled by the World lane's audit (buildings and interiors, roads, bridges, settlements, terrain, rivers, plants,
lighting and effects, procedural placement, nav meshes, NPCs and behaviour, interactive objects, objectives, collision
and accessibility checks, spatial questions: distances, sizes, relations, intersections, reachability).

## Rule-based workflows (part 6)

Procedural generators, modeling recipes, gameplay templates and fixed rule workflows that work with no AI. Each lane
lists its own here as it builds them; OkayBuilder (`docs/design/okaybuilder.md`) is the guided front end for them.

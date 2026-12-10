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
| X-1 | MCP clients (Claude Desktop, Claude Code, others) | `okay mcp` (stdio), `okay mcp --editor` through the link | Tested (`automation_mcp`) |
| X-2 | The in-editor AI chat | `Agent.cpp` | Tested with a fake API; Unverified (real API, real Claude Code) |
| X-3 | OkayScript, Lua, JavaScript scripts | `script.run`'s `automation_call` | Implemented |
| X-4 | Visual scripts | (to audit) | (to audit) |
| X-5 | OkayBuilder | (to audit) | (to audit) |
| X-6 | Editor automation (menus, ops) | `op.list` / `op.run` / `op.<id>` | Implemented |
| X-7 | Outside programs | `okay automation`, the link, the C interface (mobile entry points) | Implemented |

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
| C-1 | Structured errors (code, message, details) for every command | `Registry::Run` | Tested | `automation` |
| C-2 | Long commands as jobs: progress, cancelling | `job.*`, `Call::StartJob` | Tested | `automation`, `automation_mcp` |
| C-3 | Batch: many commands in one call, one undo step | (to audit: MCP batch, `world.place`) | (to audit) | |
| C-4 | Transactions: a group of commands that all apply or none do | | Missing | |
| C-5 | Checkpoints and rollback across many commands | | Missing | |
| C-6 | Undo and redo | `undo.*` | Tested | `automation` |
| C-7 | Permission controls (which callers may run which commands) | (to audit: Allow / Deny in the chat, the link token) | Incomplete | |
| C-8 | Asynchronous calls that do not block the editor's frame | jobs, the link pump | Tested | `automation` |
| C-9 | An integration test for every command | | Incomplete | |
| C-10 | Undo cost on big scenes (a per-object change instead of the whole scene) | | Missing | |

## V. Visual feedback (part 5)

| ID | Capability | Command(s) | Status | Test |
|---|---|---|---|---|
| V-1 | Viewport screenshot | `viewport.screenshot` | Tested (software test renderer); Missing with OkayRenderer | `automation` |
| V-2 | A view from any camera position | `view.get` / `view.set`, screenshot eye | Implemented | |
| V-3 | One object against a neutral background | | Missing | |
| V-4 | Depth, normal and object-id pictures | | Missing | |
| V-5 | Before and after comparison | | Missing | |
| V-6 | Runtime behaviour: play for N frames, read state and log | `play.*`, `log.read` | Implemented | |

## M. Modeling (part 1) and MV. Modeling intelligence (part 2)

To be filled by the Modeling lane's audit (vertex / edge / face editing, extrude, bevel, subdivide, inset, loop cut,
booleans, sculpt and smooth, procedural and parametric shapes, symmetry, merge and separate, retopology and
optimizing, UV unwrap and pack, materials and textures, baking normal / displacement / AO, LODs, collision meshes,
skeletons, rigging and skin weights, modifiers; inspect from several sides, topology and sizes, holes, overlapping faces,
bad normals, non-manifold edges, UV stretch, polygon budgets, comparison with reference pictures, repair, refining
without starting over).

## S. Scripting (part 3)

Audit of 2026-12-10 (Scripting lane, branch `claude/automation-scripting`). What exists is named with its command and
test; "Core lane" marks what `claude/claude-integration-4` adds (script.write / edit / read / check / attach / detach,
play.test), which this lane does not write twice. The order of the build is the order of the rows marked Missing or
Incomplete below, most useful first.

| ID | Capability | Command(s) | Status | Test |
|---|---|---|---|---|
| S-1 | Understand the project's structure (scripts, graphs, which objects run them, what each defines and calls) | project.info, scene.list, asset.list, vs.list, registry.get (files and tables only) | Incomplete: nothing reads what a script or graph defines and calls | |
| S-2 | Discover engine APIs with their full signatures, in every script language's spelling | api.functions (names, parameter names and types, no defaults, OkayScript spelling only), api.classes (counts only), registry.get | Incomplete | `automation` (api.functions listed) |
| S-3 | Read existing scripts and graphs | vs.inspect (graphs, with the checker's problems); scripts: Core lane's script.read | Graphs Tested (`automation`); scripts Core lane | |
| S-4 | Write whole gameplay systems | script.run (an automation script), vs.add_node / connect / build / add_recipe; script files: Core lane's script.write | Incomplete: no whole graph in one call, no tested building blocks | |
| S-5 | Change existing code without breaking unrelated systems | Core lane's script.edit; what else uses a name: nothing | Missing (impact before a change) | |
| S-6 | Dependencies and references | asset.used_by / asset.uses (files only) | Incomplete: no API, event, store-key, function or graph-node references | |
| S-7 | Syntax and type checks | script.check (okay script check: OkayScript syntax and another engine's names), vs.check, vs.inspect | Incomplete: no argument counts, Lua / JavaScript only through the editor | |
| S-8 | A call to an engine API that does not exist is always caught | Lua and JavaScript lint (a warning, editor only); OkayScript: only when the line runs | Incomplete | |
| S-9 | Compile and run scripts in a controlled place | script.run (an automation script in the host's scene, step budget, one undo step) | Tested for automation scripts (`automation`); a game script on an object for N frames in a sandbox: Missing | |
| S-10 | Debug runtime failures | script.run's error with its line | Incomplete: no call stack, no variables, no frame | |
| S-11 | Profile scripts (time per function or node) | | Missing | |
| S-12 | Generate and run automated tests | (PlayTest is C++ only; `okayscript test` is for module files compiled natively) | Missing for game scripts | |
| S-13 | Reusable gameplay modules (health, inventory, doors, pickups, patrol, checkpoints, score, dialogue trigger) | vs.recipes / vs.add_recipe (graph recipes), vs.build (OkayBuilder rules), the Script Editor's templates (behaviour, trigger, mover, timer) | Incomplete: no tested script modules, no one list | |
| S-14 | Generate visual script graphs with proper connections | vs.add_node / vs.connect one at a time (types checked), vs.build | Incomplete: no whole graph in one checked call | `automation` |
| S-15 | Lay out a graph | (the editor's Arrange, VsArrange.hpp) | Missing as a command | |
| S-16 | Check a graph | vs.inspect, vs.check (the Problems button's checker) | Tested | `automation` |
| S-17 | Graph to script and script to graph | (CompileToOkayScript in the editor's model) | Missing as a command | |

## W. World and scene generation (part 4)

To be filled by the World lane's audit (buildings and interiors, roads, bridges, settlements, terrain, rivers, plants,
lighting and effects, procedural placement, nav meshes, NPCs and behaviour, interactive objects, objectives, collision
and accessibility checks, spatial questions: distances, sizes, relations, intersections, reachability).

## Rule-based workflows (part 6)

Procedural generators, modeling recipes, gameplay templates and fixed rule workflows that work with no AI. Each lane
lists its own here as it builds them; OkayBuilder (`docs/design/okaybuilder.md`) is the guided front end for them.

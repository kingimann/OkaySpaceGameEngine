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

## M. Modeling (part 1)

Audit of 2026-12-10 (Modeling lane), then built the same day. The engine side is `okay::modeling` (`engine/*/Modeling/`)
on the one mesh type `okay::Mesh` (`Render/Mesh.hpp`) and its polygon form `PolyMesh`; the commands are `model.*` in
`editor/AutomationModeling.cpp`. Every operation of `model.apply` is a row of the one table `ModelOps()`
(`Modeling/ModelOps.hpp`), so a row added there reaches every caller. "Audit:" says what the row was before this work.
Every status below is headless on Linux; none of it was seen in the editor window on Windows or driven by a real AI
client (Unverified (editor window, Windows, real client) for all rows). The test for every new row is
`automation_modeling` (`tests/test_automation_modeling.cpp`).

| ID | Capability | Command(s) | Status | Test |
|---|---|---|---|---|
| M-1 | Vertex editing: move, merge picked corners | `model.apply` ops `move_corners` (every copy of a corner, optional soft radius), `merge_corners`, `bevel_corners` | Tested (audit: Missing, engine only) | `automation_modeling`, `model_ops` |
| M-2 | Edge editing: split, collapse, bevel, loop cut | ops `split_edges`, `collapse_edges`, `bevel_edges`, `loop_cut` | Tested (audit: bevel and loop cut only) | `automation_modeling`, `model_ops`, `model_commands` |
| M-3 | Face editing: push out (extrude), inset, poke, delete, flip, hole | ops `push_out`, `inset`, `poke`, `make_hole`, `delete_faces`, `flip` | Tested (audit: no poke) | `automation_modeling`, `model_commands`, `automation` |
| M-4 | Subdivide (flat, smooth, Catmull-Clark) | ops `subdivide`, `subdivide_smooth`, `subdivide_surface` | Tested (audit: no Catmull-Clark row) | `automation_modeling`, `model_ops` |
| M-5 | Booleans (join, cut, overlap) | op `boolean` (block rebuild, `Mesh::Boolean`) | Tested: a 1-cube cut by a half-overlapping 1-cube is closed with volume 0.5 (within 0.03); exact booleans that keep the picture wrap are Missing | `automation_modeling` |
| M-6 | Sculpt and smooth | ops `sculpt` (grab, inflate, smooth, flatten, pinch, mirror), `smooth` | Tested (audit: whole-model smooth only) | `automation_modeling` |
| M-7 | Procedural and parametric shapes, prop recipes | `model.shape`, `model.template.*`: chair and table (furniture), crate and barrel (container), door, window, stairs, fence, tree, rock, street lamp, car, wall, building | Tested: each recipe's default is built and its height checked against real-world sizes and the health check (see the list printed by the test); procedural surface noise op `displace` | `automation_modeling`, `model_commands`, `automation` |
| M-8 | Symmetry and mirroring | op `mirror`; `sculpt` with mirror; `model.compare` symmetric | Tested | `model_ops`, `automation_modeling` |
| M-9 | Merge and separate | op `weld`, `merge_corners`; `model.separate` (picked faces or every loose part into objects of their own) | Tested (audit: no separate) | `automation_modeling` |
| M-10 | Retopology and mesh optimizing | ops `simplify` (alias `decimate`), `quad_remesh`, `voxel_remesh`, `bisect` | Tested: a sphere simplified to a quarter keeps its volume within 3% and stays closed (audit: Missing, engine only) | `automation_modeling` |
| M-11 | UV unwrap and pack, with a stretch measure | ops `unwrap`, `project_wrap`, `pack_uvs` (even texel density); `model.check` row `uv_stretch` | Tested (audit: unwrap only) | `automation_modeling`, `uv` |
| M-12 | Materials and textures | `model.material` (colour, built-in made-in-code textures, picture files, metallic, roughness, a wrap laid on when missing); ops `assign_slot`, `face_colour` | Tested; painting a texture by hand is not a command | `automation_modeling` |
| M-13 | Baking: normal, displacement and AO | `model.bake` (maps from a detailed model into Assets, set on the Mesh Renderer; AO into vertex colours) | Tested: a model baked from itself is flat, a bump shows in both maps with its real height, a box on a floor is darker at its foot | `automation_modeling` |
| M-14 | Automatic LODs | `model.lod` (an LOD Group from the caller's ratios, each level checked) | Tested (audit: engine only) | `automation_modeling` |
| M-15 | Collision meshes | `model.collision`: box, sphere, capsule, convex, mesh, parts (one box per loose part), with how tight it is | Tested (audit: box refit only) | `automation_modeling` |
| M-16 | Skeletons, rigging and skin weights | `model.rig`: a chain, the humanoid fitted to the model, or custom bones; weights checked | Tested (audit: guided human only); weights are by distance to the bones (no heat or geodesic weights) | `automation_modeling` |
| M-17 | Reusable modifiers and procedural steps | `model.apply` `steps` (a list of operations, one undo step, all or nothing) | Incomplete: step lists are reusable as JSON; the Modifiers component's stack has no command | `model_commands` |
| M-18 | Low to high poly: subdivision with control (edge creases 0..1, hard edges by angle, picture wrap and seams kept, up to 4,000,000 triangles) | ops `crease` (picked edges or by angle), `subdivide_surface` (levels 1 to 6, `hard_angle`); the high-detail budget `Mesh::kMaxDetailTriangles` | Tested: a box with every edge creased stays volume 1 and size 1 after 4 levels with each edge a straight line of 17 corners (a plain box: volume under 0.75, no corner on the line); a soft crease lands between; one creased edge reaches further than the edge across; UVs stay in the square; a seam doubles per level; a 24 x 48 sphere goes to 2,310,144 triangles in about 2 s (test build, -O1), and simplify brings it back to 20,000 (slow: about 36 s); 6 levels are refused over the budget | `automation_highpoly` |
| M-19 | Multiresolution: a low base, levels above it, sculpted detail kept per corner; edit at any level, apply, delete higher, off; saved with the scene | op `multires` (add, show, apply, delete_higher, off), `Modeling/Multires.hpp`, scene records `meshmultires`, `meshmask` | Tested: a 0.1 bump sculpted at level 3 stays 0.1 (within 10%) over the new smooth top after the base is made twice as tall at level 0; a level-1 edit moves the top near it and nothing far away; a face-changing tool makes the levels stale and the next step says so; a scene saved and read back has the same stack and steps down | `automation_highpoly` |
| M-20 | Sculpting at high density: strokes along paths, ten brushes, falloff curves, strength, symmetry on x, y or z, a mask | `model.sculpt` (a path of points), op `sculpt` (a point or a line, brushes grab, inflate, smooth, flatten, pinch, draw, clay, crease, layer, mask), op `sculpt_mask` (clear, invert, by facing) | Tested: each brush's number at a hand-worked point (draw, clay, crease, layer not adding up, grab, pinch), the six falloff curves, a mask holding corners, a mirrored stroke, 41 dabs on a 1-unit path; a stroke of 49 dabs on 1,015,808 triangles in 0.7 s (0.5 s building the grid, 0.02 s for the dabs; test build, -O1) | `automation_highpoly` |
| M-21 | Dynamic detail (dynamic topology) under the brush | `model.sculpt` / op `sculpt` with `detail` | Tested: a coarse ball gets triangles only under the stroke (edges there at most 1.6 x the detail size, far edges untouched), stays closed with no parts passing through each other; a detail far too small for the brush is refused | `automation_highpoly` |
| M-22 | High-poly detail generators: noise layers, a height picture, panel lines, bevel with segments and profile | op `displace` (layers, roughness, ridged), `model.detail_image`, op `panel_line`, op `bevel_edges` `profile` | Tested: one smooth layer is the old displace exactly, more layers and ridged differ and stay closed; a half-white picture raises and lowers by exactly amount / 2; a panel line is the depth deep on its line and nothing 0.2 away; a flatter bevel profile has less volume than a fuller one | `automation_highpoly` |
| M-23 | Back down to game-ready: retopology to a face count, decimate, bake from the high model, LODs, in one recipe | `model.to_game_ready` (object.duplicate, model.apply quad_remesh or simplify + unwrap + pack_uvs, model.bake, model.lod, model.check); `quad_remesh` now simplifies again when its count misses by more than 4% | Tested: a sculpted head of 196,608 triangles becomes 1,488 faces for 1500 asked (within 10%), with a normal map where 3,282 texels are tilted away from flat (the whole recipe takes about 64 s in the test build, mostly retopology and baking), four LODs, closed; simplify as the other way; Incomplete: the retopology follows the simplifier's triangle layout, not flow lines or a curvature field, and decimate weighs borders, seams and hard edges but not the outline (silhouette) on its own | `automation_highpoly` |

## MV. Modeling intelligence (part 2)

| ID | Capability | Command(s) | Status | Test |
|---|---|---|---|---|
| MV-1 | Inspect from several sides | `model.views` (front, back, right, left, top, bottom, corner as text outlines with sizes; PNG pictures with `folder`) | Tested | `automation_modeling` |
| MV-2 | Topology, sizes, vertex, edge and face counts | `model.info`, `model.faces`, `model.pick` | Tested | `model_commands`, `automation` |
| MV-3 | Holes (open edges) and non-manifold edges | `model.check` rows `open_edges`, `shared_edges` | Tested | `mesh_describe`, `model_commands` |
| MV-4 | Overlapping faces | `model.check` row `overlapping_faces` (same plane, same facing; back-to-back parts are fine) | Tested (audit: Missing) | `automation_modeling` |
| MV-5 | Bad normals | `model.check` rows `inside_out`, `flipped_neighbours`; op `face_out` | Tested (audit: inside-out closed parts only) | `automation_modeling`, `mesh_describe` |
| MV-6 | Distorted UVs and texture problems | `model.check` row `uv_stretch` (stretch one way against the other, density against its piece of the wrap, flat or folded triangles, mean angle error) | Tested (audit: Missing); a texture's own problems (missing file, wrong size) are not checked | `automation_modeling` |
| MV-7 | Polygon counts against budgets | `model.check` row `triangle_budget`, `model.compare` maxTriangles | Tested | `mesh_describe`, `automation_modeling` |
| MV-8 | Compare with reference pictures through measurable constraints | `model.compare`: sizes, proportions, budget, symmetry, outlines from a picture or text rows (overlap and aspect ratio) | Tested; colours and textures of a reference are not compared | `automation_modeling` |
| MV-9 | Repair what can be repaired | `model.repair` (before and after report, what is left); op `repair` | Tested (audit: one op, no report) | `automation_modeling` |
| MV-10 | Refine step by step without rebuilding | `model.apply` on the existing model, `model.template.set` keeps hand edits, `model.compare` after each step | Tested | `model_commands`, `automation` |
| MV-11 | High-detail checks: parts passing through each other after sculpting, very thin triangles, spikes, the budget of a sculpt | `model.check` with `limits.highDetail` (walked up to 4,000,000 triangles; rows `self_intersections`, `thin_triangles`, `spikes`) | Tested: two boxes pushed into each other are found and two apart are not; a pulled-out corner is a spike and a smooth ball has none; a sliver is thin; a 1,523,712 triangle model (checked in about 10 s) is walked with highDetail and not without it; a sculpted head and a dynamic-detail ball pass | `automation_highpoly` |
| MV-12 | Pictures before and after (low block, high sculpt, game model with its baked maps) | `model.views` with `folder` at each stage of the test | Tested (pictures saved when OKAY_SHOT_DIR is set; looked at by hand, see the report) | `automation_highpoly` |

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

Modeling (no AI needed): the guided templates are the prop recipes (`model.template.make`: furniture, container, door,
window, stairs, fence, tree, rock, street lamp, car, wall, building, with seeds for repeatable variation); a fixed check
loop for any model is `model.check` then `model.repair` then `model.compare` with the goals' sizes; `model.lod` and
`model.collision` finish a prop for a game.

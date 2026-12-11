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
| M-5 | Booleans (join, cut, overlap) | op `boolean` (`Mesh::Boolean`, exact since 2026-12-11: M-27) | Tested: a 1-cube cut by a half-overlapping 1-cube is closed with volume 0.5 (within 1e-5; the voxel version was within 0.03) | `automation_modeling`, `model_boolean` |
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
| M-17 | Reusable modifiers and procedural steps | `model.apply` `steps` (a list of operations, one undo step, all or nothing); `model.modifier.list / add / set / move / remove / apply` over the Modifiers stack | Tested (2026-12-11, lane B): the stack is driven by commands (add with settings, a setting it does not have refused by name, move, remove, apply one or all); order matters (a leaning lattice before a mirror gives a symmetric box, after it does not); the stack survives a scene save and load; apply bakes it (base triangles = the result) | `model_recipe`, `modifiers`, `model_commands` |
| M-18 | Low to high poly: subdivision with control (edge creases 0..1, hard edges by angle, picture wrap and seams kept, up to 4,000,000 triangles) | ops `crease` (picked edges or by angle), `subdivide_surface` (levels 1 to 6, `hard_angle`); the high-detail budget `Mesh::kMaxDetailTriangles` | Tested: a box with every edge creased stays volume 1 and size 1 after 4 levels with each edge a straight line of 17 corners (a plain box: volume under 0.75, no corner on the line); a soft crease lands between; one creased edge reaches further than the edge across; UVs stay in the square; a seam doubles per level; a 24 x 48 sphere goes to 2,310,144 triangles in about 2 s (test build, -O1), and simplify brings it back to 20,000 (about 29 s, was about 36 s before the simplifier stopped allocating per candidate edge); 6 levels are refused over the budget | `automation_highpoly` |
| M-19 | Multiresolution: a low base, levels above it, sculpted detail kept per corner; edit at any level, apply, delete higher, off; saved with the scene | op `multires` (add, show, apply, delete_higher, off), `Modeling/Multires.hpp`, scene records `meshmultires`, `meshmask` | Tested: a 0.1 bump sculpted at level 3 stays 0.1 (within 10%) over the new smooth top after the base is made twice as tall at level 0; a level-1 edit moves the top near it and nothing far away; a face-changing tool makes the levels stale and the next step says so; a scene saved and read back has the same stack and steps down | `automation_highpoly` |
| M-20 | Sculpting at high density: strokes along paths, ten brushes, falloff curves, strength, symmetry on x, y or z, a mask | `model.sculpt` (a path of points), op `sculpt` (a point or a line, brushes grab, inflate, smooth, flatten, pinch, draw, clay, crease, layer, mask), op `sculpt_mask` (clear, invert, by facing) | Tested: each brush's number at a hand-worked point (draw, clay, crease, layer not adding up, grab, pinch), the six falloff curves, a mask holding corners, a mirrored stroke, 41 dabs on a 1-unit path; a stroke of 49 dabs on 1,015,808 triangles in 0.7 s (0.5 s building the grid, 0.02 s for the dabs; test build, -O1) | `automation_highpoly` |
| M-21 | Dynamic detail (dynamic topology) under the brush | `model.sculpt` / op `sculpt` with `detail` | Tested: a coarse ball gets triangles only under the stroke (edges there at most 1.6 x the detail size, far edges untouched), stays closed with no parts passing through each other; a detail far too small for the brush is refused | `automation_highpoly` |
| M-22 | High-poly detail generators: noise layers, a height picture, panel lines, bevel with segments and profile | op `displace` (layers, roughness, ridged), `model.detail_image`, op `panel_line`, op `bevel_edges` `profile` | Tested: one smooth layer is the old displace exactly, more layers and ridged differ and stay closed; a half-white picture raises and lowers by exactly amount / 2; a panel line is the depth deep on its line and nothing 0.2 away; a flatter bevel profile has less volume than a fuller one | `automation_highpoly` |
| M-23 | Back down to game-ready: retopology to a face count, decimate, bake from the high model, LODs, in one recipe | `model.to_game_ready` (object.duplicate, model.apply quad_remesh or simplify + unwrap + pack_uvs, smooth facings (60 degrees), model.bake, model.lod, model.check) | Tested: a sculpted head of 196,608 triangles becomes 1,488 faces for 1500 asked (within 10%), with a normal map where 3,282 texels are tilted away from flat, four LODs, closed (round 3: 1,480 faces, 16,416 texels tilted, the whole recipe in about 31 s, was about 64 s); simplify as the other way; round 3: the sculpted head recipe (231,424 triangles) to a 3,000-face game model in about 9 s (test build, -O1), and the game model with its normal map reads within 0.004 mean brightness of the sculpt in pictures (0.010 without the map); Incomplete: the quads follow an even triangle surface, not flow lines drawn round eyes and mouth | `automation_highpoly`, `automation_model_quality` |
| M-24 | Retopology that follows the shape: even quads, curvature-sized, sharp edges kept, measured against the source | op `quad_remesh` (also `model.to_game_ready`); its message gives the largest and mean gap to the old surface, the mean smallest corner and the slivers | Tested against round 2's method on the same models at the same asked count (test build, -O1): bumpy ball 1500 faces: largest gap 0.0173 (round 2: 0.0173), mean gap 0.00177 (0.00266), mean smallest corner 75.0 degrees (72.7), no slivers (none); sculpted head 3000 faces: largest gap 0.0112 (0.0158), mean 0.00032 (0.00052), smallest corner 73.1 (68.6), 7 slivers (47), 2.9 s (6.4 s); a box keeps its edges exactly (gap 0; round 2 rounded it to a 24-face blob 40% off). Incomplete: no flow lines or edge loops round eyes and mouth; the points are fitted to straddle the source, so they are not exactly on it | `automation_model_quality` |
| M-25 | Sculpt recipes: recognisable organic shapes made through the commands, down to game models | `model.build` recipe `sculpt_head` ("head"), `sculpt_rock` ("layered rock"), `sculpt_stump` ("tree stump"), with `seed`, `gameReady`, `faces` | Tested: landmarks measured on the sculpt (the nose 0.11 in front of the cheek beside it, the eye under the brow, the lower lip over the groove below it, the ears 0.07 out from the skull above them, left and right the same; the stump 1.9 times as wide at its roots as its trunk); each game model reads closer to its sculpt with its normal map than without (head 0.004 / 0.010, rock 0.026 / 0.056, stump 0.023 / 0.032 mean brightness); head sculpt in about 4 s, rock 3 s, stump 7 s, each game model in 5 to 9 s. Looked at by hand: the head and the stump read clearly; the head is stylised (block brow, simple lips, ridged ears) and the rock is soft (a layered loaf more than broken stone) | `automation_model_quality` |
| M-26 | Sculpt strokes placed onto the surface | `model.sculpt` `snap`, op `sculpt` `snap` (nearest, along_x, along_y, along_z, toward_axis); points closer than a radius apart are snapped, so a line follows a curved or cornered surface | Tested through the recipes (every stroke is snapped) | `automation_model_quality` |
| M-27 | Exact mesh booleans that keep flat faces, UVs, slots and part ids (replaces the voxel boolean in place) | op `boolean` (`keep` all or shape), `model.cut` (a cutter object or a shape; `part` for the cut walls), `model.join`; `Mesh::Boolean`, the Boolean modifier, the Modeling window | Tested: boxes exact (union 13.375, minus 5.375, overlap 2.625 to 1e-6, every face on an axis, closed); spheres keep A = (A-B) + (A&B) and A+B = (A|B) + (A&B) to 1e-6; a cutter flush with a face makes a pocket (7.0) or a clean through hole (6.0, Euler number 0); identical boxes, touching boxes (side by side, half on top, at a corner) join or cut exactly; a 2-unit cube cut by 16 cylinders is closed with volume 6.5688341 (exact 6.5688343) in about 0.2 s, plus 3 cross holes through them still closed; 30 random placements of boxes, balls and cylinders: all closed in all three operations, volume identities within 3e-8; parts, slots and UVs carried; a box with its top missing still works (winding number); about 7 ms for 1,536 + 128 faces where the old grid sampling alone took about 2.5 s. Incomplete: crossing points are rounded to doubles (decisions are exact; about 4 in 1,000 cut lines can be dropped in near-touching cases, the result stays closed) | `model_boolean`, `model_ops`, `automation_modeling` |
| M-28 | Volume (signed distance) modeling: primitives with smooth blends, offset, a sharp or smooth surface out | `model.blob` (1 to 64 shapes: sphere, capsule, box, cylinder, cone, torus; add, subtract, intersect with a blend radius), op `offset`, op `voxel_remesh` mode sharp / smooth / blocks (`Modeling/Volume`) | Tested: sphere, capsule, torus volumes within 0.2%; a box comes out exact (0.48, corner at its place, sharp mode); two balls' sharp union matches the lens formula within 0.1% and a smooth blend adds material; an 8-shape creature is closed and two-manifold; a unit cube grown by 0.1 matches 1 + 6r + 3 pi r^2 + 4/3 pi r^3 within 0.03%, shrunk by 0.1 is 0.512; two boxes pushed into each other rebuild as one shell of the union's volume. `sdf_build` is the command model.blob (rows take numbers only) | `model_volume`, `automation_modeling` |
| M-29 | Hollowing a closed solid (inner wall at a set thickness, drain holes) | op `hollow_solid` (wall, 0 to 2 drain holes, hole radius) | Tested: a ball of radius 1 with a 0.1 wall: inner volume within 0.6% of a 0.9 ball, measured wall 0.0998 on average (thinnest 0.098), result volume = outer - inner; with a drain hole still closed; a plate thinner than two walls is refused unchanged | `model_volume` |
| M-30 | Repair of self-crossing faces and non-manifold edges; hole fill that follows the surface | `model.repair` (`crossings`, on by default), `RepairMesh`; `Mesh::FillHoles` (op `fill_holes`, `repair`) | Incomplete: parts that pass through each other are cut and the faces inside removed (ResolveSelfCrossings, M-27; two boxes and a tube through a wall come out closed with the exact union volume); holes are filled with rings bent to follow a smooth surface (a cap cut off a ball: new corners 0.048 off the ball on average, 0.13 at most, against 0.3 for a flat fill) and flat where the surface meets the hole at a sharp edge; the repair is kept only when no open, shared or inside-out edge comes out of it. On the benchmark with model.repair run first on every part (OKAY_BENCH_REPAIR=1, not scored): models failing the self-crossing check 32 -> 27 of 45 (furniture, the horse, the fish and others fixed; the template humans, cars and others are refused because their pieces are not closed and the cut would leave open edges); the average score with that repair falls 0.76 -> 0.73 because model.repair's existing corner weld spoils the picture wrap (materials 0.75 -> 0.25), which is not this row's work; non-manifold edges are not split yet | `model_boolean`, `model_volume`, `automation_modeling` |
| M-31 | Retopology along flow lines (loops around eyes, along limbs) | op `quad_remesh` | Incomplete (follows even triangles, not a direction field) | |
| M-32 | Recipes as data: a part graph with parameters, expressions, repeats, conditions, sub-recipes and seeded variation, stored with the asset | `model.recipe.make / run / edit / list / save / describe` (`okay/Modeling/Recipe.hpp`; model.build is the same builder, its parts table is the built-in recipes) | Tested (2026-12-11, lane B): a chair recipe with seat_h 0.5, width 0.5, back_h 0.4 gives a seat top at 0.500 and a model 0.500 wide and 0.900 high (within 2 mm); a table set is a table and four chairs (built-in from the furniture template; and as recipes using recipes: 5 groups, 49 parts); seeds 1 to 4 give four different chairs, every part a healthy mesh, sizes in range; the same seed gives the same mesh; 14 kinds of wrong recipe each answer with the path to the bad field and change nothing; the recipe survives a scene save and load and is edited after it; one recipe call of 1,824 bytes stands for 26 single commands of about 3,410 bytes (1.9x), answer 349 bytes; Incomplete: no stored recipe inside `.okaymesh` (it rides on the object in the scene), no recipe diff, no contact sheet of seeds (`vary`) | `model_recipe` |
| M-33 | Semantic parts on the mesh: a part id per face that every op carries | `model.part.list / name / select / edit`; `Mesh::triPart`; the pick rule `{"part": "seat"}` | Tested (2026-12-11): `Mesh::triPart` on every face, carried by the operations, the polygon form, scenes and `.okaymesh`; lane B: part commands on a recipe model and on a guided template (a template chair's back made 10% taller: the other 84 faces 100% unchanged), naming faces of a plain box, removing and replacing one part of a recipe model (kept in the recipe across later edits); Incomplete: no automatic segmentation of meshes that have no parts | `model_ops`, `model_recipe` |
| M-34 | Feature-level editing: change or remove one feature (a bevel, a hole) without rebuilding the rest | `model.feature.list / set / remove` (a recipe part's `ops` steps by id) | Tested (2026-12-11, lane B): removing one leg's taper rebuilds that leg only and it matches, face for face, the same chair made with no taper; changing the taper on "leg" rebuilds the three legs that have it; a recipe edit (back height 0.40 to 0.55) rebuilt 5 parts, moved 1 and left the other 60 faces 100% unchanged (the benchmark gate is 95%); Incomplete: features are per-part ops steps only (a hole cut by another part, a boolean feature, waits for the exact boolean) | `model_recipe` |
| M-35 | New modifier types: weld, smooth, remesh, shrink-wrap, lattice, real hollow, weighted normals, UV project, triangulate, edge split, recipe; a modifier limited to parts | `model.modifier.add` | Incomplete (2026-12-11, lane B): Weld, Smooth, Shrink Wrap, Lattice, Weighted Normals, UV Project, Triangulate and Edge Split added and tested (a box wrapped onto a ball lies within 0.02 of it; a lattice lifting the top corners by 0.5 makes a cube 1.5 high; smooth limited to the part "lid" moves no corner of the body); Smooth, Shrink Wrap and Lattice can be limited to parts; saved with the scene; Missing: remesh and real hollow (lane A's volumes), and a Recipe modifier (the part builder lives in the editor, so a game could not rebuild it) | `modifiers`, `model_recipe` |
| M-36 | Curves as commands: make, edit, fillet a corner, offset; rational arcs | `model.curve.make / edit / list` (`okay/Modeling/Curve.hpp`: RationalCurve, ArcCurve, ConicCurve, FilletCorner, OffsetPoints, MirrorPoints, EvenPoints) | Tested (2026-12-11, lane C): arcs of 90 to 360 degrees from rational quadratic pieces stay within 4.8e-7 of their radius (2.5); a conic with weight cos 45 degrees is the circle quarter within 1e-5; a parabola's middle is halfway to its apex; the Bezier curve as a rational cubic gives the same points within 1e-5; a rounded square corner lies on its arc within 1e-5, a radius that does not fit is cut down, a straight corner is refused; offset and even spacing exact; curve objects keep their definition through a scene save and load and are edited later (a second rounded corner shortens the path by 2r minus a quarter circle); Incomplete: no curve editing in the Modeling window (commands only), no knot insertion | `curve_formulas`, `model_curves` |
| M-37 | Loft through profiles, sweep with twist and scale, revolve, four-curve patch, skin a stick skeleton | `model.shape` kinds `loft`, `sweep`, `revolve`, `patch`, `skin` (also recipe part shapes) | Tested (2026-12-11, lane C): a lofted bottle of 96-point rings has the exact volume of its polygonal shape (0.592552, within 1e-4 relative); a swept tube keeps its radius within 4.8e-7 along a 3D curve; rotation-minimizing frames by double reflection turn at most 0.0497 per 0.05 step on a helix (no flips) and match at a closed loop's seam; the Coons patch passes through its four curves within 7.6e-7; a stick figure skins to 6 closed shells, one part each; every result passes model.check (a twisted, tapered square sweep, a torus, a part revolve with closed cut sides, a square-to-round loft); built as shapes, not ModelOps rows (a row takes numbers and works on a model that exists; a surface needs curves) | `curve_formulas`, `model_curves` |
| M-38 | Constraints kept true: distances, on top of, centred, symmetric, ratios, real-world ranges | `model.constrain` (add, list, remove, solve, clear); a recipe's `constraints` (`okay/Modeling/Constraints.hpp`) | Tested (2026-12-11, lane C): nine constraints over five parts (height, on top, centred, symmetric, distance, range, aligned) met to 1.5e-8 in 4 rounds, the lamp not slid where it did not need to be, 5 free directions reported; met again after a hand edit; a conflict reports each unmet constraint with how far off it is (0.625) and its label; an unknown part names the constraint's index; ratio and equal size met on resizable parts; a recipe's constraints keep a lamp and books on a desk of height 0.75 and 0.6, and a conflict refuses the recipe with constraints[0]; Incomplete: solves part placements and sizes, not recipe parameters; only a recipe's top-level parts | `model_constraints`, `model_curves` |
| M-39 | Shape-keeping deform: lattice, cage, handle edit that keeps detail | ops `lattice`, `cage_deform`, `handle_move` (`okay/Modeling/Deform.hpp`) | Tested (2026-12-11, lane C): mean value coordinates sum to 1 within 1.1e-15 and rebuild every point within 6.8e-8; a turned and moved cage moves a ball rigidly within 1.7e-7; the lattice row halves the top width exactly; a handle move with nothing held is rigid (edges stretch 1.3e-8 on average); bending a bumpy sheet stretches its edges 1.9% on average against 9.1% for a plain lift, and the bumps' local Laplacian keeps its size within 6.7%; results pass model.check except the carried picture wrap where a cage squeezes it | `model_constraints` |
| M-40 | Heat-diffusion skin weights and a deformation test (bend each joint, volume and crossing faces) | `model.rig` `weights: heat`, `model.rig.test` | Missing (weights by distance) | `rig_sweep` |
| M-41 | Rigs for quadrupeds, birds, wheels, doors and hinges; joints placed from the shape | `model.rig` `body` | Missing (chain, humanoid from bounds, custom) | |
| M-42 | Base meshes with clean loops and shape targets mixed by sliders (age, weight, muscle, height) | `model.character.make`, `model.target.make / mix` | Missing (lofted sections with size parameters) | planned `test_model_morph` |
| M-43 | Body plans for animals (quadruped, bird, fish) | `model.character.make` | Incomplete (one creature template: dog, horse) | `guided_characters` |
| M-44 | Plant growth by rule (space colonisation, branching) and fitted clothing with hems | `model.plant.make`; clothing designs | Incomplete (tree template; clothes as fitted shells) | `guided_environment` |
| M-45 | Seams by part and on hidden sides; packing that rotates and keeps a part's islands together | `model.uv.seams`, op `pack_uvs` | Incomplete (seams by angle and shortest paths, shelf packing) | `uv` |
| M-46 | Curvature, thickness and part-ID bakes | `model.bake` | Missing (normal, displacement, AO only) | |
| M-47 | Layered procedural materials (base, wear on edges, dirt in hollows, masks by height, facing or part) baked to the model's pictures | `model.material` `layers` | Missing (12 fixed `proc:` pictures) | planned `test_model_material` |

Rows M-27 to M-47 and MV-14 to MV-20 come from the expansion audit of 2026-12-11 (`docs/design/modeling_expansion.md`,
which gives the reasons, the published sources and the lanes). M-24 to M-26 and MV-13 are taken by the quality round on
`claude/automation-modeling-3`.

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
| MV-13 | Pictures that show what a game shows | `model.views` with `folder` and `look` (default true): smooth facings where edges are not sharp or creased, the Mesh Renderer's normal map (tangent frame as baked), AO map and colour picture, key, fill and rim lights, 3 x 3 samples per pixel; `look: false` gives the old flat pictures | Tested: a smooth ball without normals shows no facet edges (largest neighbour step 0.037, flat faces 0.116; mean 0.0034 against 0.0066), a box keeps even flat sides; a 160-face ball with a normal map baked from a bumpy ball changes by 0.040 and reads 0.012 from the bumpy ball (0.042 without the map); the outline is the plain view's | `automation_model_quality` |
| MV-14 | One-call inspection: a score card (integrity, proportions, topology, outlines, UVs, budgets, LODs, collision, pivot) with the worst problems and their fixes | `model.inspect` | Missing | planned `test_model_benchmark` |
| MV-15 | Fix and check again, choosing the fix for each failing row | `model.fix` | Missing (`model.repair` runs one fixed set) | |
| MV-16 | New checks: thin walls, tiny features, shading breaks, pivot, texel density across parts, LOD error | `model.check` rows | Missing | `mesh_describe` |
| MV-17 | Surface distance between two versions (both ways, largest and mean) | `model.compare` `surface` | Missing (the quality round measures it inside its test only) | |
| MV-18 | Proportion rules per part (seat height and depth, wheel to body, head to height) | `model.measure as` | Incomplete (overall size and a note for about 30 kinds) | `automation_modeling` |
| MV-19 | Benchmark of 45 models in nine categories, built only by commands, scored with pass thresholds | `tests/test_model_benchmark.cpp`, `tests/model_bench/` | Implemented (2026-12-11: harness and today's baseline, 1 of 45 pass, average score 0.76; `docs/design/modeling_benchmark.md`; no model.rig.test, model.inspect or answer-size gate yet) | `model_benchmark` |
| MV-20 | Few-token MCP use: a modeling prompt, recipe and part resources, `brief` answers | prompt `modeling`, `okay://model/<object>/recipe` | Missing | `automation_mcp` |

## S. Scripting (part 3)

Audit of 2026-12-10 (Scripting lane, branch `claude/automation-scripting`). What exists is named with its command and
test; "Core lane" marks what `claude/claude-integration-4` added (script.write / edit / read / check / attach / detach,
play.test, now merged with this lane), which this lane does not write twice. The order of the build is the order of the rows marked Missing or
Incomplete below, most useful first.

| ID | Capability | Command(s) | Status | Test |
|---|---|---|---|---|
| S-1 | Understand the project's structure (scripts, graphs, which objects run them, what each defines and calls) | script.project (with project.info, scene.list, asset.list, vs.list, registry.get) | Tested, Unverified (editor window) | `automation_scripting` |
| S-2 | Discover engine APIs with their full signatures, in every script language's spelling | api.describe (entry, area or hook; signatures in OkayScript, Lua, JavaScript, C#), api.functions with `language`, api.classes | Tested | `automation_scripting` |
| S-3 | Read existing scripts and graphs | vs.inspect (graphs), script.project (what a script defines and calls), script.read (the text with numbered lines, Core lane) | Tested | `automation_scripting`, `automation` |
| S-4 | Write whole gameplay systems | script.add_module (tested modules), vs.generate (a whole graph in one checked call), vs.build, vs.add_recipe; script.write (a whole file, one undo step, the diff and the check in the answer, Core lane) | Tested | `automation_scripting`, `automation` |
| S-5 | Change existing code without breaking unrelated systems | script.impact (every use of a name before a change), script.make_test + script.test (a change that alters behaviour is caught); script.edit (exact text or line ranges, all or none, one undo step, Core lane) | Tested | `automation_scripting`, `automation` |
| S-6 | Dependencies and references | script.impact, script.project (API functions, events, stored values, objects, tags, components, prefabs, scenes, files, block types); asset.used_by / uses for files | Tested | `automation_scripting` |
| S-7 | Syntax and type checks | api.check (the language's parser and every API call: argument counts, component types), vs.check, vs.inspect; script.check (Core lane; the same CheckOkayApiCalls, plus another engine's names and misspelt hooks) | Tested; Incomplete: argument kinds (number vs text) are not checked, only counts | `automation_scripting`, `automation` |
| S-8 | A call to an engine API that does not exist is always caught | api.check, and script.sandbox / script.make_test refuse to run a script with check errors (CheckOkayApiCalls: OkayScript, Lua, JavaScript, C#) | Tested (negative tests in every language; no false alarm on the 13 example game scripts); Incomplete: methods of a component handle (light.SetIntensity) and calls through a variable are not judged | `automation_scripting` |
| S-9 | Compile and run scripts in a controlled place | script.sandbox (a game script on its own object, empty scene or a copy of the open one, frames, keys, calls, step budget, time limit); script.run for automation scripts | Tested | `automation_scripting`, `automation` |
| S-10 | Debug runtime failures | script.sandbox: each error with frame, line, call stack and the variables where it happened (the script debugger) | Tested for OkayScript; Lua and JavaScript give frame and line (their stack through the debugger not checked) | `automation_scripting` |
| S-11 | Profile scripts (time per function or node) | script.sandbox `profile` (statements exact, time per function and line while stepping) | Tested for scripts; Missing for graph nodes | `automation_scripting` |
| S-12 | Generate and run automated tests | script.make_test (a test from a clean run), script.test (`.okaytest` files, inline tests, module tests; results as data) | Tested | `automation_scripting` |
| S-13 | Reusable gameplay modules (health, inventory, doors, pickups, patrol, checkpoints, score, dialogue trigger) | script.modules (8 tested script modules and OkayBuilder's rules in one list), script.add_module, vs.recipes | Tested (each module's own test, add and undo) | `automation_scripting` |
| S-14 | Generate visual script graphs with proper connections | vs.generate (blocks, values and wires by label, every wire checked as the canvas does, the graph checker after, all or nothing), vs.add_node / vs.connect, vs.build | Tested (the made graph runs in a game scene) | `automation_scripting`, `automation` |
| S-15 | Lay out a graph | vs.arrange, vs.generate's layout (VsArrangeBlocks) | Tested | `automation_scripting` |
| S-16 | Check a graph | vs.inspect, vs.check, vs.generate's check | Tested | `automation`, `automation_scripting` |
| S-17 | Graph to script and script to graph | vs.to_script (the editor's export, with its check and the blocks it cannot translate) | Graph to script Tested, Incomplete (the export does not translate every block, e.g. the move Quick block); script to graph Missing | `automation_scripting` |

Callers: X-3 (scripts) reach all of these through `automation_call`; X-5 (OkayBuilder) shares one list with the modules
(script.modules lists its rules; vs.build builds them). OkayBuilder's page does not offer the script modules yet.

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

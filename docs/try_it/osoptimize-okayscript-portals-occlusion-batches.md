---
id: osoptimize
row: | osoptimize | The engine's portal visibility, software occlusion buffer, draw call batch planner, scene optimization report, mesh simplifier with LOD chains, and static mesh merge written in OkayScript (ports; the engine still uses its C++) | `Tools\okayscript.exe run examples\okayscript_stream\optimize_demo.okay` | New on `claude2/okayscript-port-optimize-2` and `-optimize-3`, not merged or released; tested on Linux (Windows code through stand-ins only); the comparison with the C++ cannot be run from a release |
---
## osoptimize. OkayScript portal visibility, occlusion buffer, batch planner, scene report, mesh simplifier and mesh merge ports (comparative, not switched on)

**What it is.** Four more pieces of the engine's "Streaming and optimization" code were written again in OkayScript,
beside the C++: portal visibility (which rooms the camera can see through open doors, and through which narrowed part
of the view), the software occlusion buffer (a small depth picture of big walls drawn on the CPU, then asking "is this
box hidden behind them?") and the draw call batch planner (grouping things to draw so the graphics card gets fewer,
bigger draw calls: copies of one mesh drawn together, static meshes merged) and the scene optimization report (a
list of what makes a scene slow: too many tiny draw calls, huge textures on small objects, dense meshes without LOD,
copies of one material, piles of transparent quads), the mesh simplifier (fewer triangles that keep the shape: a chain
of LOD meshes with the distance each is used from, and the LOD group made from it), the static mesh merge (many
still meshes baked into one) and the occlusion buffer's camera (built from an eye, a target and a view angle). The
engine still runs the C++ copies. A
test program runs both copies on the same inputs and shows they give the same answers. Tracker row: "Streaming and
optimization" in `docs/status/okayscript_migration.md`; design notes 85, 86 and 87.

**Steps (Windows, release or test build from the first release after this is merged).**
1. Open a Command Prompt in the folder with `OkaySpace.exe`.
2. Run `Tools\okayscript.exe run examples\okayscript_stream\optimize_demo.okay`.
   It compiles the demo (with the port files the release puts beside it) and runs it.

**What you should see.** Exactly the lines in `examples\okayscript_stream\optimize_demo.out`:
- Portals: looking north from room 0 it `sees cells 0 1 2` (through two doors; the side door to room 3 is outside the
  view); a crate in room 2 straight behind the doors is visible (`true`), one in room 2's corner is not (`false`).
  With door 0-1 closed it `sees cells 0` only. Standing in the doorway it sees both sides. Outside every room it lists
  none (the eye is in no room, so a renderer draws everything).
- Occlusion: a picture of `#` (the wall, 10 x 6 characters) on `.`, `covered 7.8% of the pixels`; a box behind the
  wall is `occluded`, one beside it and one in front of it `visible`, one behind the camera `off screen`, one around
  the camera `at the near plane (kept)`.
- Batches: the four crates are one `instanced` batch (items 0 2 5 7), the three static rocks one `merged` batch (items
  1 3 6), the window a `single` batch; `draw calls 8 -> 3`, `cost 28.0 -> 13.0`.
- Scene report: `findings: 2 critical, 2 warning, 1 info`, then, worst first, `[CRITICAL] High-poly objects without
  LOD` (the statue), `[CRITICAL] Huge textures on small objects` (the coin, `wasting about 85.3 MB`), `[WARNING] 2
  identical materials` (`stone, stone copy`), `[WARNING] Overdraw risk ...` (the eight smoke quads), `[INFO] 60 tiny
  draw calls`, each with a `fix:` line.
- Mesh simplification: a bumpy 16 x 16 grid goes `512 -> 128 triangles` (`target reached: true`); the LOD chain lists
  `hill_LOD0` to `hill_LOD3` (512, 256, 128 and 50 triangles) with growing switch distances, and the LOD group's four
  levels. The merge prints `Merged: 154 vertices, 256 triangles`, `1 input skipped (no mesh)`, and the mirrored copy's
  first triangle turned around (`77 79 78`). The SetCamera line says the wall `covers 25.0% of the pixels` and the box
  behind it is `occluded`.

**The comparison with the C++ (not in the release).** It needs a C++ compiler, so a release cannot run it. It runs in
GitHub's `okaycodegen-run` workflow on a real Windows machine (job "Windows", the interop program
`optimize_compare.exe`, `scene_report_compare.exe` and `mesh_compare.exe`); every line must end in `0 differ` and the last line must say `identical`. On Linux:
`okayscript/native/build.sh`, then
`OKAY_INTEROP_NAMES="optimize_compare scene_report_compare mesh_compare" bash okayscript/native/tests/run_interop.sh okayscript/native/build/okayscript`.

**Status.** Verified here on Linux: the demo (debug, `--release`, and as Windows code through our stand-ins of the
Windows calls) and the comparison (30,000 region and clipping cases, 600 portal worlds x 25 views, 1,500 occlusion
rounds with 60,000 box tests, 6,000 batch plans and 12,000 draw orders, 2,000 scene reports; 40,000 matrix and camera
cases, 1,500 simplified meshes, 300 LOD chains, 1,200 merges: 0 differences). Unverified: a real Windows run
of the demo and of the comparison programs, and the release packaging step that copies the port files beside the
demo (not run end to end).

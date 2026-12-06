---
id: osai
row: | osai | The engine's grid pathfinding, NPC sight check and navmesh paths written in OkayScript (ports; the engine still uses its C++) | `Tools\okayscript.exe run examples\okayscript_ai\path_demo.okay` | New on `claude2/okayscript-port-ai` and `claude2/okayscript-port-ai-2`, not merged or released; tested on Linux (Windows code through stand-ins only); the comparison with the C++ cannot be run from a release |
---
## osai. OkayScript pathfinding, sight and navmesh ports (comparative, not switched on)

**What it is.** Three pieces of the engine's AI were written again in OkayScript, beside the C++: the 2D grid
pathfinding (A* search, the line-of-sight test and path smoothing that `GridPathAgent2D` and tilemap games use), the
NPC sight and hearing check (sight range, view cone, hearing radius) and the navmesh path query NPCs use in 3D scenes
(nearest polygon, A* over polygons with area costs and jumps, the path pulled tight), with the mesh setup step and the
straight-line check (raycast). The engine still runs the C++ copies. A test
program runs both copies on the same inputs and shows they give the same answers. Tracker row: "AI and navigation" in
`docs/status/okayscript_migration.md`.

**Steps (Windows, release or test build from the first release after this is merged).**
1. Open a Command Prompt in the folder with `OkaySpace.exe`.
2. Run `Tools\okayscript.exe run examples\okayscript_ai\path_demo.okay`.
   It compiles the demo (with the two port files the release puts beside it) and runs it.

**What you should see.** Exactly the lines in `examples\okayscript_ai\path_demo.out`: a small maze with the
four-direction path drawn as `*` (14 cells, down the left side and along the bottom), the eight-direction smoothed path
as 3 corners `(1, 1)`, `(1, 5)`, `(10, 5)`, then `With the corridor closed: 0 cells (no path)`, then the sight check:
`Target in front: sees true, hears false`, `Target close behind: sees false, hears true`,
`Target far ahead: sees false, noticed false`, then a navmesh path round an L-shaped corridor: pulled tight it is 3
corners `(0.5, 0.5)`, `(4.0, 1.0)`, `(4.5, 4.5)` (it turns at the inner corner), through the middle of each rectangle
`(0.5, 0.5)`, `(4.5, 0.5)`, `(4.5, 4.5)`. Last, the same corridor kept as a mesh (set up once, queried four times):
`Kept mesh, the same path: 3 corners`, then three straight-line checks:
`Line along A into B: blocked false, ends at (4.5, 0.5) in rectangle 1`,
`Line from B up C: blocked false, ends at (4.5, 4.5) in rectangle 2` and
`Line across the corner: blocked true, stops at (1.0, 1.0) in rectangle 0` (the wall of the corridor).

**The comparison with the C++ (not in the release).** It needs a C++ compiler, so it is not something a release can
run. It runs in GitHub's `okaycodegen-run` workflow on a real Windows machine (job "Windows", the interop programs
`grid_path_compare.exe`, `perception_compare.exe` and `navmesh_compare.exe`); every line must end in `0 differ` and the last line must say
`identical`. On Linux: `okayscript/native/build.sh`, then
`OKAY_INTEROP_NAMES="grid_path_compare perception_compare navmesh_compare" bash okayscript/native/tests/run_interop.sh okayscript/native/build/okayscript`.

**Status.** Verified here on Linux: the demo (debug, `--release`, and as Windows code through our stand-ins of the
Windows calls) and the three comparisons (6,000 grid searches, 50,000 line tests, 6,000 smoothings, 200,000 sight checks,
navmesh setup on 400 meshes, 10,000 navmesh paths through each interface, 20,000 nearest points, 40,000 raycasts: 0 differences). Unverified: a real Windows run of the demo and of the comparison programs (they were linked for Windows
here but not run), and the release packaging step that copies the three port files beside the demo (not run end to end).

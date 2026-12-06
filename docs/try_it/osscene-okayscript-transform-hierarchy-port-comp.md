---
id: osscene
row: | osscene | The engine's transform hierarchy (parents, children, local and world positions) and its object ids and component lists written in OkayScript (ports; the engine still uses its C++) | `Tools\okayscript.exe run examples\okayscript_scene\transform_demo.okay` and `objects_demo.okay` | New on `claude2/okayscript-port-scene-1` and `-scene-2`, not merged or released; tested on Linux (Windows code through stand-ins only); the comparison with the C++ cannot be run from a release |
---
## osscene. OkayScript transform hierarchy port (comparative, not switched on)

**What it is.** The engine's transform hierarchy, the part of the scene that says where each object is (its parent,
its children and their order, its position, rotation and scale, and the same values in the world), was written again in
OkayScript beside the C++. The engine still runs the C++ copy. A test program runs both copies on the same steps and
shows they give exactly the same numbers. Tracker row: "Scenes, objects and components" in
`docs/status/okayscript_migration.md`; design note 92 in `docs/scripting/okayscript_systems_design.md`.

**Steps (Windows, release or test build from the first release after this is merged).**
1. Open a Command Prompt in the folder with `OkaySpace.exe`.
2. Run `Tools\okayscript.exe run examples\okayscript_scene\transform_demo.okay`.
   It compiles the demo (with the port file the release puts beside it and the vector maths file it puts in `engine\math\` there) and runs it.

**What you should see.** Exactly the lines in `examples\okayscript_scene\transform_demo.out`: a car at (10, 0, 0),
turned 90 degrees and scaled 2x, with a wheel one unit along its own x axis, so
`Wheel in the world: (10.0, 0.0, -2.0)` and `A point 1 unit up from the wheel: (10.0, 2.0, -2.0)`; then
`Children of the car: wheel, driver, box` and, after the box is moved first, `box, wheel, driver`; then the wheel
falls off and keeps its place: `Wheel's own position now (a root): (10.0, 0.0, -2.0)`, scale `(2.0, 2.0, 2.0)`,
children `box, driver`; then the car moves 5 along z and only what is still under it follows:
`Driver after the car moved 5 along z: (10.0, 0.0, 5.0)`, `Wheel (not under the car any more): (10.0, 0.0, -2.0)`;
last, `Put the car under its driver: false` (a loop is refused) and `Driver is under the car: true, depth 1`.

**Second demo: object ids and component lists.** Run `Tools\okayscript.exe run examples\okayscript_scene\objects_demo.okay`.
You should see exactly `examples\okayscript_scene\objects_demo.out`: two new objects with ids 1 and 2, each with its
Transform; the crate gets `Collider#3 Rigidbody#4` (the rule "a Rigidbody needs a Collider" added the Collider first);
the lamp gets `BoxCollider#5 Rigidbody#6` (a BoxCollider counts as a Collider, so no extra one); `Crate's Collider is
needed by: #4` and `Lamp's BoxCollider is needed by: #0 (none)` (the C++ compares exact types there); two Lights asked
for give `#7 and #7` (only one allowed); the Light moved up two places, then the Rigidbody put first, with the
Transform always leading; `Remove the Transform: false`; the destroyed crate is `gone`; the next new object gets id 3.

**The comparison with the C++ (not in the release).** It needs a C++ compiler, so a release cannot run it. It runs in
GitHub's `okaycodegen-run` workflow on a real Windows machine (job "Windows", the interop program
`transform_tree_compare.exe` and `component_lists_compare.exe`); the first line of each must end in `0 differ` and the last line must say `identical`. On Linux:
`okayscript/native/build.sh`, then
`OKAY_INTEROP_NAMES="transform_tree_compare component_lists_compare" bash okayscript/native/tests/run_interop.sh okayscript/native/build/okayscript`.

**Status.** Verified here on Linux: the demo (debug, `--release`, and as Windows code through our stand-ins of the
Windows calls) and the comparisons (400 random forests, 100,000 steps and 2 fixed edge cases; 300 objects and 18,000 component-list steps: 0 differences). Unverified:
a real Windows run of the demos and of the comparison programs, and the release packaging step that copies the port files
beside the demo (not run end to end).

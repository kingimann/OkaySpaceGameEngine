---
id: osstream
row: | osstream | The engine's world streaming grid, LOD level choice and texture mip budget written in OkayScript (ports; the engine still uses its C++) | `Tools\okayscript.exe run examples\okayscript_stream\stream_demo.okay` | New on `claude2/okayscript-port-stream`, not merged or released; tested on Linux (Windows code through stand-ins only); the comparison with the C++ cannot be run from a release |
---
## osstream. OkayScript streaming grid, LOD and mip budget ports (comparative, not switched on)

**What it is.** Three pieces of the engine's "Streaming and optimization" code were written again in OkayScript, beside
the C++: the world streaming grid (which cells of a big world to load and unload around a moving player, nearest first,
within per-frame and memory budgets), the LOD level choice (which detail level an object uses at a distance, with
hysteresis and cross-fade) and the texture mip budget (which mip each texture keeps so all of them fit in memory). The
engine still runs the C++ copies. A test program runs both copies on the same inputs and shows they give the same
answers. Tracker row: "Streaming and optimization" in `docs/status/okayscript_migration.md`; design note 84.

**Steps (Windows, release or test build from the first release after this is merged).**
1. Open a Command Prompt in the folder with `OkaySpace.exe`.
2. Run `Tools\okayscript.exe run examples\okayscript_stream\stream_demo.okay`.
   It compiles the demo (with the three port files the release puts beside it) and runs it.

**What you should see.** Exactly the lines in `examples\okayscript_stream\stream_demo.out`:
- `registered 81 cells`, then three frames with the viewer at `(16.0, 16.0)` looking east: each frame asks for 3 cells
  (`load cell_0_0_0`, `load cell_1_0_0`, `load cell_0_0_-1` first: the cell it stands in, then the one ahead), with
  `6 waiting`, `3 waiting`, `0 waiting`; then `loaded: 9 cells, resident cost 9.0`.
- The viewer moves to `(112.0, 16.0)`: frame 4 unloads the four western cells (`unload cell_-1_0_-1` ...), frame 5 two
  more, and the cells around the new place load; `loaded: 12 cells, the cell under the viewer is (3, 0)` (the cells
  between 64 and 40 units away stay loaded: that gap stops a player on a border from loading and dropping a cell every
  frame).
- LOD: `LOD0` at 1, 2 and 3 units, `LOD1` at 5, `LOD2` at 20 and 60, `culled` at 200, with how much of the screen the
  object covers; `valid group: true; LOD0 is left at 3.46 units`.
- Distance mode walking out and back: levels `0 0 1 1 2 2 1 -1` (at 28 units it is still level 2, because coming back
  needs 30 / 1.1 = 27.3 units; at 26 it is level 1).
- Mips: texture 1 kept one mip lower than asked (`demoted true`) to fit 6 MB, texture 2 at mip 2 (it is only 200 pixels
  on screen), texture 3 pinned at full size; `total 3145725 of 6000000 bytes`.

**The comparison with the C++ (not in the release).** It needs a C++ compiler, so a release cannot run it. It runs in
GitHub's `okaycodegen-run` workflow on a real Windows machine (job "Windows", the interop program `stream_compare.exe`);
every line must end in `0 differ` and the last line must say `identical`. On Linux: `okayscript/native/build.sh`, then
`OKAY_INTEROP_NAMES="stream_compare" bash okayscript/native/tests/run_interop.sh okayscript/native/build/okayscript`.

**Status.** Verified here on Linux: the demo (debug, `--release`, and as Windows code through our stand-ins of the
Windows calls) and the comparison (200,000 grid distance cases, 400 worlds x 200 frames, 40,000 LOD groups, 2,000 LOD
walks, 60,000 distance-mode cases, 100,000 textures, 20,000 mip plans: 0 differences). Unverified: a real Windows run
of the demo and of the comparison program, and the release packaging step that copies the three port files beside the
demo (not run end to end).

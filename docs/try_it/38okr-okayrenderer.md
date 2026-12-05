---
id: 38okr
row: | 38okr | OkayRenderer: the one renderer (no fallback to the old renderers) | Editor Scene / Game views, the player, `Tools\okay-render-bench.exe` | Linux / OpenGL (Mesa, a CPU rasterizer) run; **Windows never run** |
---
## 38okr. OkayRenderer: the one renderer

**What it is.** OkayRenderer (`docs/rendering/okay_renderer.md`) draws the editor's 3D views and the player's frame, on bgfx
(Direct3D 11 first on Windows). The owner's rule (2026-12-05: "i just want our main renderer no fall back"): when no graphics
card API starts, **OkayRenderer's own software backend draws**, never the old OpenGL / Direct3D renderers.
`OKAY_RENDERER=legacy` brings the old renderers back, but only for now: it is removed when OkayRenderer is finished (the finish
line is in `docs/rendering/okay_renderer.md`, "Deleting the old backends").

**Steps: which renderer draws.**
1. Open the editor and any scene. Press **F3**: the overlay names the renderer. Expected: `OkayRenderer: Direct3D 11 (GPU)` on a
   normal Windows PC.
2. Close the editor. In a Command Prompt in the install folder: `set OKAY_RENDERER=vulkan` (or a name your PC cannot start, such
   as `metal`), then `OkayEngine.exe`. Expected: F3 says `OkayRenderer: software (CPU)`; the console's first OkayRenderer line
   says why the backend was refused. It is slow, but it is OkayRenderer, not the old renderer.
3. `set OKAY_RENDERER=legacy`, then `OkayEngine.exe`. Expected: the old renderer draws (F3 shows `Direct3D 11 (GPU)` without
   "OkayRenderer"), and the console / `player.log` shows the warning `OKAY_RENDERER=legacy: the old renderers draw. This switch is
   temporary...`.
4. `set OKAY_RENDERER=` to go back to the default.

**Steps: speed and draw counts (the benchmark).**
1. In a Command Prompt in the install folder: `Tools\okay-render-bench.exe --renderer okayrenderer --out bench-okr`.
   Expected: one line per scene with fps, draws and a second line `passes (mean ms, cpu / gpu): shadows ... colour ... post ...`
   (the time of each pass). `many_objects` draws far fewer than its 2000 objects: copies of one mesh with one material are
   one instanced draw. `bench-okr\results.json` has `instanced_draws`, `instances` and `pass_ms` per scene.
2. `Tools\okay-render-bench.exe --renderer okayrenderer --present window --out bench-okr-window`. Expected: a window shows the
   frames while they are measured (no read-back to the CPU). On a real graphics card the fps should be higher than step 1
   (here, on a CPU-only OpenGL, it was about the same). `results.json` says
   `"presented_to_window": true` per scene and `presents` counts them.
3. `Tools\okay-render-bench.exe --renderer d3d11 --out bench-d3d11` (the old Direct3D 11 renderer), then compare the two
   folders' pictures with `tools/render_bench/compare_runs.py bench-d3d11 bench-okr` from the source repository (Python
   needed; the script is not in the release). Expected: every scene "close" or "same".

**Steps: shaders reload while you edit (editor).**
1. Open a project, put a `.okayshader` file in its `Assets` (for example a copy of `examples\shaders\lava.okayshader`), and give a
   cube's Mesh Renderer the Custom shader with that file.
2. Edit the file in a text editor and save. Expected: within about a second the Console says `[shader] reloaded lava.okayshader`
   and the Scene view shows the change. Save a mistake (delete a `;`): the Console shows the error with its line and the cube is
   magenta; fix it and it comes back. `OKAY_SHADER_HOT_RELOAD=0` turns the watch off.

**Steps: the exported game compiles no shaders.**
1. File > Build Settings > Build for Windows. Expected: the build folder has `data\ShaderCache\` full of `.okrs` files, and the
   build report lists them as "precompiled OkayRenderer program".
2. Run the game; `player.log` has the line `OkayRenderer: precompiled programs from ...\ShaderCache`.

**Steps (trial, Windows only): the views with no read-back.**
1. `set OKAY_RENDERER_DIRECT=1`, then `OkayEngine.exe`. Expected: F3 says `OkayRenderer: Direct3D 11 (GPU), direct to the view`
   and the Scene / Game views look exactly as without it. If anything looks wrong, close it and `set OKAY_RENDERER_DIRECT=`;
   please report what you saw. The player takes the same variable (`player.log`: `OKAY_RENDERER_DIRECT=1: OkayRenderer draws
   the 3D frame straight into the painter's texture.`).

**Checked here:** the test `okay_renderer` ("a failed GPU start goes to OkayRenderer's software backend, never to the old
renderers"; instancing counts on the Noop device), `okr_shaders` (the file watch, the export precompile, the read-only runtime
cache), and the benchmark on Linux / Mesa (read-back and `--present window`). **Not checked:** nothing ran on Windows; the
Direct3D 11 no-read-back trial (`OKAY_RENDERER_DIRECT=1`) has never run anywhere.

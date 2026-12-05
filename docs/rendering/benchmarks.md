# Renderer benchmarks (okay-render-bench)

> **What this is:** how to measure any of our 3D renderers on the same scenes, and the baseline numbers of the current
> renderers, so OkayRenderer (the bgfx renderer, owner request 2026-12-05) can be compared with what it replaces.
>
> **Status:** first version, 2026-12-05. The harness runs the software and OpenGL renderers here (Linux, OpenGL is Mesa's
> llvmpipe under Xvfb, a CPU implementation of OpenGL). Direct3D 11 and 12 are in the program on Windows but were not run
> here (no Windows). OkayRenderer takes part as `--renderer okayrenderer` (or `okay`; `tools/render_bench/RenderBenchOkayRenderer.cpp`).
> The inventory of what each renderer draws is [renderer_inventory.md](renderer_inventory.md).
>
> **Last checked:** 2026-12-05.

## What it does

`okay-render-bench` draws a fixed set of scenes on one renderer, chosen by name, for a fixed number of frames at a fixed
size along a fixed camera path, and writes `results.json` and one picture per scene. Two runs (two renderers, or one
renderer before and after a change) are compared with `tools/render_bench/compare_runs.py`.

Code: `tools/render_bench/` (`main.cpp` the run loop and JSON, `RenderBenchScenes.cpp` the scenes,
`RenderBenchBackends.cpp` the renderers, `RenderBench.hpp` the interface, `compare_runs.py` the comparison). Shader build
counting: `ShaderBuildScope` in `engine/include/okay/Debug/RenderStats.hpp`, used by the OpenGL compile and link calls,
the Direct3D compile calls and the OkayShader compiler. Written for this repository; nothing copied (CLAUDE.md 19a).

### The scenes

| Scene | Source | What it stresses |
|---|---|---|
| `simple` | generated | a floor, five shapes, a sun: the fixed cost of a frame |
| `many_objects` | generated | 2000 separate objects in 16 colours, not static: draw calls and culling |
| `many_lights` | `examples/perf/many_lights.okayscene` | 65 lights, 400 meshes |
| `shadows` | generated | sun cascades plus two spot and two point lights casting shadows over 60 pillars |
| `terrain` | generated | a 160 x 160 cell heightmap terrain (mountains, snow, rock and grass colours) and 120 rocks |
| `water` | `examples/water/lake.okayscene` | terrain, an animated water surface, floating crates |
| `particles` | generated | 20 000 live particles in 10 systems |
| `post` | generated | every post effect (AO, bloom, filmic tonemap, grading, vignette, depth of field, edge smoothing) |
| `sky_fog` | `examples/lighting/sunset.okayscene` | procedural sky, height fog and its post look |

Generated scenes use a seeded generator, so every run builds the same objects. Loaded scenes are viewed from their own
main camera.

### One run

- **Camera path:** the eye turns about the vertical line through the scene's target, `orbit_degrees` in total (20 to 50
  degrees), centred on the authored view: measured frame 0 is one end, the last frame the other end. Warm-up frames use
  the start.
- **Scene time:** before every frame the scene steps 1/60 s (water, particles and physics move the same way on every
  renderer) and its lights are gathered. Neither is timed. Only the renderer's frame call is timed.
- **Defaults:** 640 x 360, 5 warm-up frames, 60 measured frames, no MSAA, clear colour transparent.

### What it records (per scene, in `results.json`)

| Field | What it is | Where it is "not available" |
|---|---|---|
| `fps` | 1000 / mean CPU frame ms | - |
| `cpu_frame_ms` | wall time of the renderer's frame call: mean, median, p95, min, max | - |
| `process_cpu_ms` | CPU time the whole process used during the frame call, all threads (getrusage / GetProcessTimes; counted in scheduler ticks, so coarse for short frames) | - |
| `gpu_frame_ms` + `gpu_timer` | GPU time from timestamp queries (GL 3.3 / `GL_ARB_timer_query`, Direct3D timestamps) | software (no GPU); a GL context without timer queries. `gpu_timer` says why |
| `first_frame_ms` | the first frame: shader builds and first uploads land here | - |
| `shader_builds` | how many shader compile / link calls ran during the scene and their total ms, and how many in the first frame | drivers may defer work to the first draw; `first_frame_ms` catches that |
| `memory` | process resident memory before and after, peak, and the renderer's own estimate of GPU texture and mesh memory | the GPU estimate on software |
| `draw_calls`, `triangles`, `state_changes` (shader, material, texture, render target, constants set), `uploads`, `upload_bytes`, `readbacks` | from `RenderStatsCollector`, fed by the GPU renderers | software (it has no draw calls; it reports `meshes_drawn` and `meshes_culled` instead) |
| `image`, `image_hash`, `image_mean_rgb`, `covered_fraction` | the last frame composited over one fixed background (26, 26, 31), as a PNG; FNV-1a hash of its bytes | `--no-images` |
| `instanced_draws`, `instances` | draws that drew many copies of one mesh, and how many copies they drew | backends without instancing (only OkayRenderer counts them) |
| `pass_ms` | mean time per pass (`shadows`, `colour`, `depth`, `post`, `present`, `readback`): CPU to submit, GPU from timer queries (`gpu_ms` null where the API did not answer) | backends without per-pass timing (only OkayRenderer: its device's profiler is on during the bench) |
| `presented_to_window`, `presents` | `--present window`: the measured frames went to a window, no read-back (`present_not_available` says why not) | read-back runs (the default) |
| `not_drawn_by_this_renderer` | what this renderer does not draw in this scene that another does (particles in-frame, procedural sky detail, ...) | - |

## How to run it

Linux (this machine), from a build folder:

```sh
cmake --build build --target okay_render_bench            # bin/okay-render-bench
build/bin/okay-render-bench --list                         # renderers in this build, scene names
build/bin/okay-render-bench --renderer software --out runs/software
sh tests/run_under_xvfb.sh build/bin/okay-render-bench --renderer gl --out runs/gl
python3 tools/render_bench/compare_runs.py runs/software runs/gl --diff-dir runs/diff
```

Options: `--scenes simple,post` (some scenes), `--frames N`, `--warmup N`, `--size WxH`, `--out DIR`,
`--examples DIR` (where the example scenes are; found next to the program or from the source tree otherwise),
`--no-images`, `--samples N` (MSAA asked of every renderer), `--present window|readback`: with `window` the measured frames
are drawn into a window with no read-back to the CPU (OkayRenderer only: a bgfx swap chain; one more frame, not timed, is
read back for the picture), so the times show what a game pays, not what the read-back costs. Exit 0 = every scene ran; 1 = a scene failed; 77 = the renderer cannot start here (the message says why).

### On the owner's Windows PC

The Windows build carries it as `Tools\okay-render-bench.exe` (from the first release built after this change;
`scripts/build-windows-dist.sh` copies it), next to the `examples` folder it loads. In a Command Prompt in the install
folder:

```bat
Tools\okay-render-bench.exe --list
Tools\okay-render-bench.exe --renderer d3d11 --out bench-d3d11
Tools\okay-render-bench.exe --renderer gl --out bench-gl
Tools\okay-render-bench.exe --renderer software --out bench-software
Tools\okay-render-bench.exe --renderer d3d12 --out bench-d3d12
```

Each prints one line per scene and writes `bench-<name>\results.json` and `bench-<name>\images\*.png`. To compare two
(needs Python 3): `python tools\render_bench\compare_runs.py bench-gl bench-d3d11` from a source checkout, or send the
folders back and the comparison is done here. What to expect: every scene prints a line with FPS; on a real graphics card
`gpu ms` shows a number for d3d11 and gl; d3d12 prints no post effects (its pictures of `post` and `sky_fog` differ, and
the comparison names why). **Not yet run on Windows by anyone: unverified.**

## Comparing two runs

```sh
python3 tools/render_bench/compare_runs.py RUN_A RUN_B [--tolerance 8] [--max-bad-fraction 0.01] [--diff-dir DIR] [--fail-on-image]
```

For every scene in both runs it prints the numbers side by side with the ratio B / A, and compares the pictures: mean and
largest channel difference, and the fraction of pixels where a channel differs by more than `--tolerance` (out of 255).
Verdict: `same` (identical), `close` (bad pixels at most `--max-bad-fraction`) or `DIFFERENT`; for a DIFFERENT scene it
prints each side's "does not draw" lines, so a missing effect is named as such. `--diff-dir` writes a grey difference
picture per scene. Times never fail a comparison (they depend on the machine).

## Adding a renderer (OkayRenderer)

Write one file in `tools/render_bench/` (for example `RenderBenchOkayRenderer.cpp`), add it to
`tools/render_bench/CMakeLists.txt`, and register it:

```cpp
#include "RenderBench.hpp"
class OkayRendererBackend : public renderbench::RenderBenchBackend {
    const char* Name() const override { return "okayrenderer"; }
    bool Init(int w, int h, std::string& why) override;        // start bgfx; false + why when it cannot
    const std::uint32_t* Render(const renderbench::BenchScene&, const okay::Mat4& vp, const okay::Vec3& eye,
                                int w, int h) override;          // RGBA8, top row first, transparent where empty
    renderbench::FrameCounters Counters() const override;        // draws, state changes ... (-1 = not counted)
    okay::GpuTimer* Timer(std::string& why) override;            // timestamp queries, or null + why
    std::vector<std::string> Limits(const renderbench::BenchScene&) const override;   // what it does not draw yet
    std::string Device() const override;
    void Shutdown() override;
};
OKAY_RENDER_BENCH_BACKEND("okayrenderer", "OkayRenderer (bgfx)", [] {
    return std::unique_ptr<renderbench::RenderBenchBackend>(new OkayRendererBackend()); });
```

If it feeds `RenderStatsCollector` (`RenderFrameMarks` around its frame, `DrawCall`, `BindShader`, ...) its counters are
`FromCollector()` like the GL adapter's; if it wraps its shader builds in `ShaderBuildScope` they are counted too. Then
`okay-render-bench --renderer okayrenderer --out runs/okr` and `compare_runs.py runs/gl runs/okr` give the parity check of
each row of the migration matrix ([renderer_inventory.md](renderer_inventory.md), section 4).

## Baselines (this machine)

Stored in `tests/render_bench/baseline/<renderer>/` (`results.json` and the pictures). They are taken at **320 x 180**
(small pictures, up to about 85 KB each, about 700 KB for both renderers), 5 warm-up + 60 measured frames. The ctest `render_bench_smoke` runs three
scenes on the software renderer and compares their pictures with `tests/render_bench/baseline/software` (it checks the
pictures, never the times). If a change to the software renderer is meant to change these pictures, refresh the baseline:

```sh
build/bin/okay-render-bench --renderer software --size 320x180 --out tests/render_bench/baseline/software
```

Taken 2026-12-05 on this machine (4 CPU threads, shared with other builds, so times are rough: about +-20 percent between runs). 320 x 180, 5 warm-up + 60 measured frames. Software = the CPU rasterizer. OpenGL = `GLRenderer` on Mesa llvmpipe 20.1.2 under Xvfb (OpenGL drawn on the CPU; run with `MESA_SHADER_CACHE_DISABLE=true` so shader builds are cold). Times are medians in ms.

| Scene | SW fps | SW ms | SW first frame ms | SW meshes drawn | GL fps | GL cpu ms | GL gpu ms | GL first frame ms | GL shader builds (ms) | GL draws | GL shader / material / texture switches | GL uploads | SW vs GL: pixels > 8/255 apart |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| `simple` | 62.8 | 16.3 | 36.2 | 6 | 25.1 | 38.7 | 38.7 | 650.9 | 6 (61.6) | 19 | 2 / 6 / 1 | 0 | 6 % |
| `many_objects` | 11.1 | 91.0 | 67.2 | 1877 | 3.4 | 299.2 | 290.7 | 235.6 | 0 (0) | 5979 | 2 / 17 / 1 | 0 | 55 % |
| `many_lights` | 78.5 | 11.9 | 15.8 | 396 | 32.8 | 28.0 | 28.1 | 28.1 | 0 (0) | 396 | 1 / 396 / 1 | 0 | 74 % |
| `shadows` | 27.0 | 35.2 | 47.2 | 61 | 17.0 | 59.7 | 59.6 | 432.0 | 0 (0) | 325 | 2 / 2 / 1 | 0 | 54 % |
| `terrain` | 24.6 | 40.1 | 30.1 | 120 | 7.5 | 135.1 | 131.8 | 157.5 | 0 (0) | 228 | 2 / 2 / 1 | 0 | 48 % |
| `water` | 12.3 | 80.5 | 56.6 | 24 | 13.1 | 77.0 | 76.0 | 452.2 | 0 (0) | 66 | 2 / 7 / 1 | 2 | 60 % |
| `particles` | 65.5 | 14.8 | 20.8 | 30 | 13.5 | 75.7 | 76.0 | 142.4 | 3 (10.7) | 85 | 3 / 2 / 1 | 1 | 57 % |
| `post` | 37.2 | 26.2 | 24.6 | 143 | 17.3 | 57.9 | 57.9 | 1126.3 | 44 (68.4) | 546 | 16 / 10 / 1 | 0 | 99 % |
| `sky_fog` | 31.0 | 30.9 | 24.6 | 24 | 19.8 | 50.2 | 50.7 | 54.3 | 0 (0) | 103 | 9 / 11 / 1 | 0 | 100 % |

Peak process memory over the whole run: software 43.2 MB, OpenGL 297.0 MB (llvmpipe keeps its "GPU" memory in the process). GPU texture memory (the renderer's own count): 0.33 MB on OpenGL once the textured scenes ran; GPU mesh memory is counted by no renderer yet (n/a).

How to read it:

- **GL "gpu ms" equals its CPU ms here** because llvmpipe is a CPU: these are not graphics-card numbers. On the owner's
  PC the GPU column is the real one.
- **Software process CPU ms** (in the JSON) is read with `getrusage`, which the kernel counts in scheduler ticks: coarse
  for frames this short.
- **First frame:** OpenGL pays its shader builds there (`simple` runs first: about 0.65 s; `post` builds 44 more
  programs for the post chain: about 1.1 s). The "shader builds (ms)" column is only the time inside the compile and link
  calls; llvmpipe compiles for real at the first draw, which is why the first frame is much longer.
- **Draw calls:** `many_objects` is 2000 objects but about 6000 draws on OpenGL (main pass plus shadow cascades): no
  instancing. That is the first thing OkayRenderer can win.
- **Pictures:** software and OpenGL differ in every scene (different lighting model, see
  [renderer_inventory.md](renderer_inventory.md)); the comparison is meant for OkayRenderer against OpenGL (and
  Direct3D 11), and for one renderer against itself before and after a change. The software pictures are bit-identical
  run to run (the smoke test checks it). Two OpenGL runs gave identical pictures in 8 of the 9 scenes; `sky_fog` differed by at most 5/255 in a few pixels (verdict "close").


## What could not run here, and why

- **Direct3D 11 and Direct3D 12:** Windows only. The adapters are compiled only on Windows (MinGW `-fsyntax-only`
  checked here). Run them on the owner's PC as above.
- **Metal:** needs a Mac; there is no Metal whole-scene renderer anyway (only an RHI device, never compiled).
- **Vulkan:** no whole-scene Vulkan renderer exists (only the RHI device, never run: no driver here), so there is nothing
  to put in the harness.
- **A real graphics card:** none here. The OpenGL numbers are Mesa llvmpipe, which draws on the CPU: its "GPU ms" are
  CPU time and say nothing about a graphics card.
- **The web player:** it uses the software renderer in the browser; not measured in a browser.

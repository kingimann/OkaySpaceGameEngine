#!/usr/bin/env python3
"""Run okay-render-bench on one OkayRenderer backend and check its pictures against a stored baseline.

    python3 tools/render_bench/check_backend.py --bench EXE --expect "Direct3D 11" --baseline tests/render_bench/baseline/gl
                                                --out DIR [--frames N] [--warmup N] [--scenes a,b]

Used by CI's "OkayRenderer on Windows (WARP)" job (.github/workflows/ci.yml): the caller sets OKAY_RENDERER (the backend)
and OKAY_RENDERER_ADAPTER=warp in the environment. The check fails (exit 1) when:
  - the bench exits non-zero or writes no results.json;
  - the run did not draw on the expected API (results.json "device" must name it; a software fallback fails);
  - a scene has an error;
  - compare_runs.py --fail-on-image finds a scene DIFFERENT from the baseline (the pictures must be "same" or "close").
On any backend but OpenGL (the baseline's API) the comparison is --edge-tolerant: a picture whose bad pixels are only on
edges is "close (edges only)". Direct3D and OpenGL may cover an edge pixel differently (each API's rasterisation rules,
the 4x multisample positions: Direct3D's standard pattern against Mesa's), and the shadow maps' edges move by a texel
with them, so a scene of many small objects has many such pixels (WARP run 47703580759: many_objects 12.5 % bad with a
mean difference of 2.2). A surface missing or lit wrongly still fails: its pixels are off the edges. OpenGL keeps the
strict check.
Timings are printed, never checked (they depend on the machine). Same settings as the GL baseline: 320x180, 4 samples
(docs/rendering/okay_renderer.md, "Benchmark against the old OpenGL renderer"), and by default the baseline's own warm-up
and frame counts: the water and particles scenes move with time, so a shorter run draws a different last picture (8
frames against the 60-frame GL baseline made both DIFFERENT on Linux OpenGL, 2026-12-06). Like for like: the baseline is
the old OpenGL renderer's pictures, which has neither temporal anti-aliasing, screen-space reflections, volumetric fog
nor the horizon-based ambient occlusion (OkayRenderer's defaults since stage 4 part 6), nor the physical atmosphere and
volumetric clouds of the Procedural sky, nor the camera effects' physically based bloom and bokeh depth of field (which
replace the old glow and blur when a scene has bloom or depth of field: the "post" scene was DIFFERENT with them on, on
Linux OpenGL as on Direct3D 11, 2026-12-08, and "close" with both off), so the check draws with OKAY_ANTIALIAS=host (the 4
samples asked for), OKAY_SSR=0, OKAY_VOLUMETRIC_FOG=0, OKAY_AO=legacy, OKAY_ATMOSPHERE=0, OKAY_CLOUDS=0,
OKAY_PHYSICAL_BLOOM=0, OKAY_BOKEH=0, OKAY_SOFT_SHADOWS=0 (soft shadows by distance made many_objects DIFFERENT
on Linux OpenGL, 3.68 % bad, and "close" off, 2026-12-08) OKAY_LENS_FLARE=0 (round 9: the old renderers never had a lens
flare; it starts the post chain where a scene's sun is in view) and OKAY_WATER_PATTERN_MOTION=0 (round 9: the foam's pattern
rides the waves; the old renderers' stands still: the water scene was DIFFERENT, 1.30 % bad, 2026-12-09),
OKAY_PARTICLE_LIGHTING=0 and OKAY_SOFT_PARTICLES=0 (round 10: the old renderers' particles shine by themselves and end in a
hard line where they meet a surface), OKAY_SEETHROUGH_SHADOWS=0 and OKAY_RELIEF=0 (round 11: the old renderers' see-through
objects cast no shadow, their glass a black one, and they know no height picture), OKAY_PARTICLE_SHADOWS=0 (round 12: their
particles cast no shadow), OKAY_TERRAIN_LAYERS=0 (round 13: they draw a terrain's baked ground picture), OKAY_SUBSURFACE_BLUR=0 (round 13:
they do not spread the light under a subsurface surface), OKAY_SCREEN_GI=0 (no bounced light) and
OKAY_BLENDED_TRANSPARENCY=0 (they sort see-through surfaces) unless the caller set them (their own pictures are checked by test_okay_renderer_gl), and with
OKAY_RAYTRACING=0 unless --raytracing is given (ray tracing, on by default, changes the shadowed scenes on purpose: 6 of 9
DIFFERENT on Linux OpenGL on 2026-12-07, all "close" with it off; its own pictures are checked by test_okay_renderer_gl).
Standard library only.
"""
import argparse
import json
import os
import subprocess
import sys


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bench", required=True, help="okay-render-bench executable")
    ap.add_argument("--expect", required=True, help="text the run's device must contain, e.g. 'Direct3D 11'")
    ap.add_argument("--baseline", required=True, help="baseline run folder (results.json + images/)")
    ap.add_argument("--out", required=True, help="output folder")
    ap.add_argument("--frames", type=int, default=0, help="measured frames (default: the baseline's)")
    ap.add_argument("--warmup", type=int, default=-1, help="warm-up frames (default: the baseline's)")
    ap.add_argument("--scenes", default="")
    ap.add_argument("--examples", default="", help="examples folder (default: the bench finds it)")
    ap.add_argument("--timeout", type=int, default=1200, help="seconds for the bench run")
    ap.add_argument("--raytracing", action="store_true", help="keep ray tracing on (the baseline has none: expect DIFFERENT)")
    a = ap.parse_args()
    with open(os.path.join(a.baseline, "results.json"), encoding="utf-8") as f:
        base = json.load(f)
    if a.frames <= 0:
        a.frames = int(base.get("frames", 60))
    if a.warmup < 0:
        a.warmup = int(base.get("warmup", 5))

    cmd = [a.bench, "--renderer", "okayrenderer", "--samples", "4", "--size", "320x180", "--frames", str(a.frames),
           "--warmup", str(a.warmup), "--out", a.out]
    if a.scenes:
        cmd += ["--scenes", a.scenes]
    if a.examples:
        cmd += ["--examples", a.examples]
    print("running: " + " ".join(cmd), flush=True)
    env = dict(os.environ)
    env.setdefault("OKAY_ANTIALIAS", "host")
    env.setdefault("OKAY_SSR", "0")
    env.setdefault("OKAY_VOLUMETRIC_FOG", "0")
    env.setdefault("OKAY_AO", "legacy")
    env.setdefault("OKAY_ATMOSPHERE", "0")
    env.setdefault("OKAY_CLOUDS", "0")
    env.setdefault("OKAY_PHYSICAL_BLOOM", "0")   # the camera effects that replace the old glow and depth of field
    env.setdefault("OKAY_BOKEH", "0")
    env.setdefault("OKAY_SOFT_SHADOWS", "0")   # shadows softened by the caster's distance (the old renderer's edge is fixed)
    env.setdefault("OKAY_LENS_FLARE", "0")     # round 9: the old renderers have no lens flare
    env.setdefault("OKAY_WATER_PATTERN_MOTION", "0")   # round 9: their foam stands still (ours rides the waves)
    env.setdefault("OKAY_PARTICLE_LIGHTING", "0")   # round 10: the old renderers' particles shine by themselves
    env.setdefault("OKAY_SOFT_PARTICLES", "0")      # ... and end in a hard line where they meet a surface
    env.setdefault("OKAY_SEETHROUGH_SHADOWS", "0")  # round 11: their see-through objects cast no shadow, their glass a black one
    env.setdefault("OKAY_RELIEF", "0")              # ... and they draw a surface with a height picture flat
    env.setdefault("OKAY_PARTICLE_SHADOWS", "0")    # round 12: their particles cast no shadow
    env.setdefault("OKAY_TERRAIN_LAYERS", "0")      # round 13: they draw a terrain's baked ground picture
    env.setdefault("OKAY_SUBSURFACE_BLUR", "0")     # ... and spread no light under subsurface surfaces
    env.setdefault("OKAY_SCREEN_GI", "0")           # ... bounce no light on the screen
    env.setdefault("OKAY_BLENDED_TRANSPARENCY", "0")  # ... and sort see-through surfaces back to front
    if not a.raytracing:
        env["OKAY_RAYTRACING"] = "0"
    print("anti-aliasing " + env["OKAY_ANTIALIAS"] + ", SSR " + env["OKAY_SSR"] + ", volumetric fog " + env["OKAY_VOLUMETRIC_FOG"] + ", AO " + env["OKAY_AO"] +
          ", atmosphere " + env["OKAY_ATMOSPHERE"] + ", clouds " + env["OKAY_CLOUDS"] + ", ray tracing " + env.get("OKAY_RAYTRACING", "on") +
          ", physical bloom " + env["OKAY_PHYSICAL_BLOOM"] + ", bokeh " + env["OKAY_BOKEH"] + ", soft shadows " + env["OKAY_SOFT_SHADOWS"] + ", lens flare " + env["OKAY_LENS_FLARE"] + ", water pattern motion " + env["OKAY_WATER_PATTERN_MOTION"] +
          ", particle lighting " + env["OKAY_PARTICLE_LIGHTING"] + ", soft particles " + env["OKAY_SOFT_PARTICLES"] +
          ", see-through shadows " + env["OKAY_SEETHROUGH_SHADOWS"] + ", relief " + env["OKAY_RELIEF"] + ", particle shadows " + env["OKAY_PARTICLE_SHADOWS"] +
          ", terrain layers " + env["OKAY_TERRAIN_LAYERS"] + ", subsurface blur " + env["OKAY_SUBSURFACE_BLUR"] +
          ", screen GI " + env["OKAY_SCREEN_GI"] + ", blended transparency " + env["OKAY_BLENDED_TRANSPARENCY"] +
          " (the old renderer's baseline has none of them)", flush=True)
    try:
        r = subprocess.run(cmd, timeout=a.timeout, env=env)
    except subprocess.TimeoutExpired:
        print(f"FAIL: okay-render-bench did not finish in {a.timeout} s")
        return 1
    if r.returncode != 0:
        print(f"FAIL: okay-render-bench exited {r.returncode}")
        return 1
    path = os.path.join(a.out, "results.json")
    if not os.path.isfile(path):
        print("FAIL: no results.json")
        return 1
    with open(path, encoding="utf-8") as f:
        run = json.load(f)
    device = run.get("device", "")
    print(f"device: {device}")
    if a.expect not in device or "software" in device:
        print(f"FAIL: the run did not draw on {a.expect} (device: {device!r})")
        return 1
    bad = [s.get("name") for s in run.get("scenes", []) if "error" in s]
    if bad:
        for s in run["scenes"]:
            if "error" in s:
                print(f"FAIL: {s.get('name')}: {s['error']}")
        return 1
    want = [s["name"] for s in base.get("scenes", [])]
    if a.scenes:
        want = [n for n in want if n in a.scenes.split(",")]
    got = {s.get("name"): s for s in run.get("scenes", [])}
    missing = [n for n in want if n not in got]
    if missing or not want:
        print(f"FAIL: scenes missing from the run: {missing or 'all'}")
        return 1
    for n in want:
        for line in got[n].get("not_drawn_by_this_renderer", []):
            print(f"FAIL: {n} does not draw: {line}")
            bad.append(n)
    if bad:
        return 1
    compare = os.path.join(os.path.dirname(os.path.abspath(__file__)), "compare_runs.py")
    cc = [sys.executable, "-I", compare, a.baseline, a.out, "--fail-on-image", "--diff-dir", os.path.join(a.out, "diff")]
    if "OpenGL" not in a.expect:
        cc.append("--edge-tolerant")
    if a.scenes:
        cc += ["--scenes", a.scenes]
    r = subprocess.run(cc)
    if r.returncode != 0:
        print(f"FAIL: pictures differ from {a.baseline} (diff pictures in {os.path.join(a.out, 'diff')})")
        return 1
    print(f"PASS: every scene on {a.expect} is close to {a.baseline}")
    return 0


if __name__ == "__main__":
    sys.exit(main())

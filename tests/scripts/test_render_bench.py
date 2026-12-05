#!/usr/bin/env python3
"""ctest render_bench_smoke: a short okay-render-bench run on the software renderer, checked for sane output.

    test_render_bench.py <okay-render-bench> <compare_runs.py> <baseline run folder> <work folder>

1. Runs three scenes (simple, shadows, post) for 3 measured frames at 320x180 on the software renderer.
2. Checks results.json: every scene ran, the numbers are positive where they must be, the software renderer says it has
   no GPU timer and no draw-call counters (it has neither), the picture exists, has the right size and is not empty.
3. Compares the pictures with the stored software baseline (tests/render_bench/baseline/software) through
   compare_runs.py --fail-on-image: a change to how the software renderer draws these scenes fails here. If the change
   was meant, refresh the baseline as docs/rendering/benchmarks.md says.
"""
import json
import os
import shutil
import subprocess
import sys


def fail(msg):
    print("FAIL: " + msg)
    sys.exit(1)


def main():
    if len(sys.argv) != 5:
        fail("usage: test_render_bench.py <okay-render-bench> <compare_runs.py> <baseline dir> <work dir>")
    exe, compare, baseline, work = sys.argv[1:]
    out = os.path.join(work, "render_bench_smoke")
    shutil.rmtree(out, ignore_errors=True)
    scenes = ["simple", "shadows", "post"]
    cmd = [exe, "--renderer", "software", "--scenes", ",".join(scenes), "--frames", "3", "--warmup", "1",
           "--size", "320x180", "--out", out]
    print("running: " + " ".join(cmd))
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=240)
    print(r.stdout)
    if r.returncode != 0:
        fail(f"okay-render-bench exited {r.returncode}")
    with open(os.path.join(out, "results.json"), encoding="utf-8") as f:
        run = json.load(f)
    if run.get("renderer") != "software" or run.get("width") != 320 or run.get("height") != 180:
        fail("results.json header does not match the run")
    got = [s.get("name") for s in run.get("scenes", [])]
    if got != scenes:
        fail(f"scenes {got}, expected {scenes}")
    sys.path.insert(0, os.path.dirname(compare))
    import compare_runs  # the same PNG reader the comparison uses
    for s in run["scenes"]:
        n = s["name"]
        if "error" in s:
            fail(f"{n}: {s['error']}")
        if not (s["fps"] > 0 and s["cpu_frame_ms"]["median"] > 0 and s["first_frame_ms"] > 0):
            fail(f"{n}: fps / cpu / first-frame numbers are not positive")
        if s["cpu_frame_ms"]["min"] > s["cpu_frame_ms"]["median"] or s["cpu_frame_ms"]["median"] > s["cpu_frame_ms"]["max"]:
            fail(f"{n}: min <= median <= max does not hold")
        if s["gpu_frame_ms"] is not None or not s["gpu_timer"].startswith("not available"):
            fail(f"{n}: the software renderer reported a GPU timer")
        if s["counters_available"] or s["draw_calls"] is not None:
            fail(f"{n}: the software renderer reported draw-call counters it does not have")
        if not s["meshes_drawn"] or s["meshes_drawn"] <= 0:
            fail(f"{n}: no meshes drawn")
        mem = s["memory"]
        if mem["peak_rss_mb"] is not None and mem["peak_rss_mb"] <= 0:
            fail(f"{n}: peak memory not positive")
        if not (0.2 < s["covered_fraction"] <= 1.0):
            fail(f"{n}: the picture covers {s['covered_fraction']} of the frame (empty or broken)")
        w, h, px = compare_runs.read_png(os.path.join(out, s["image"]))
        if (w, h) != (320, 180) or len(px) != 320 * 180 * 3:
            fail(f"{n}: picture is {w}x{h}")
        if len(set(px[::97])) < 8:
            fail(f"{n}: the picture is nearly one colour")
        print(f"ok   {n}: {s['fps']} fps, {s['meshes_drawn']} meshes, picture {s['image_hash']}")
    r = subprocess.run([sys.executable, "-I", compare, baseline, out, "--scenes", ",".join(scenes), "--fail-on-image"],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=240)
    print(r.stdout)
    if r.returncode != 0:
        fail("the pictures differ from the stored software baseline (tests/render_bench/baseline/software); "
             "if the change was meant, refresh it as docs/rendering/benchmarks.md says")
    print("PASS")


if __name__ == "__main__":
    main()

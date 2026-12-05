#!/usr/bin/env python3
"""Compare two okay-render-bench runs (docs/rendering/benchmarks.md).

    python3 tools/render_bench/compare_runs.py RUN_A RUN_B [--tolerance 8] [--max-bad-fraction 0.01]
                                               [--diff-dir DIR] [--fail-on-image] [--json OUT]

RUN_A and RUN_B are output folders of okay-render-bench (results.json and images/) or results.json files. For every scene
in both runs it prints the numbers side by side (FPS, CPU and GPU frame ms, first frame, shader builds, memory, draw calls,
state changes) with the ratio B / A, and compares the two pictures pixel by pixel:

  mean_abs   mean absolute difference per channel (0..255)
  max_abs    the largest channel difference
  bad        the fraction of pixels where some channel differs by more than --tolerance
  verdict    "same" (identical), "close" (bad <= --max-bad-fraction) or "DIFFERENT"

The scene's "not_drawn_by_this_renderer" lines are printed with a DIFFERENT verdict, so a missing effect is named as a
missing effect. --diff-dir writes a picture per scene: the difference, scaled so 32 levels show as white.
--fail-on-image exits 1 when a scene is DIFFERENT (the ctest uses it). Timings never fail the comparison: they depend on
the machine. Standard library only; the PNG reader below handles what the harness writes (8-bit RGB or RGBA,
not interlaced), from the PNG specification (W3C, second edition).
"""
import argparse
import json
import os
import struct
import sys
import zlib


# ---- PNG (8-bit RGB / RGBA, no interlace) ------------------------------------------------------------------------------

def read_png(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: not a PNG file")
    pos, idat, width = 8, [], None
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            width, height, depth, colour, _, _, interlace = struct.unpack(">IIBBBBB", body)
            if depth != 8 or colour not in (2, 6) or interlace:
                raise ValueError(f"{path}: only 8-bit RGB/RGBA without interlace is read here")
            channels = 4 if colour == 6 else 3
        elif kind == b"IDAT":
            idat.append(body)
        elif kind == b"IEND":
            break
    if width is None:
        raise ValueError(f"{path}: no IHDR")
    raw = zlib.decompress(b"".join(idat))
    stride = width * channels
    out = bytearray(width * height * 3)
    prev = bytearray(stride)
    p = 0
    for y in range(height):
        ftype = raw[p]
        line = bytearray(raw[p + 1:p + 1 + stride])
        p += 1 + stride
        if ftype == 1:      # Sub
            for i in range(channels, stride):
                line[i] = (line[i] + line[i - channels]) & 255
        elif ftype == 2:    # Up
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 255
        elif ftype == 3:    # Average
            for i in range(stride):
                left = line[i - channels] if i >= channels else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 255
        elif ftype == 4:    # Paeth
            for i in range(stride):
                a = line[i - channels] if i >= channels else 0
                b = prev[i]
                c = prev[i - channels] if i >= channels else 0
                est = a + b - c
                da, db, dc = abs(est - a), abs(est - b), abs(est - c)
                pred = a if (da <= db and da <= dc) else (b if db <= dc else c)
                line[i] = (line[i] + pred) & 255
        elif ftype != 0:
            raise ValueError(f"{path}: bad filter {ftype}")
        prev = line
        o = y * width * 3
        if channels == 3:
            out[o:o + width * 3] = line
        else:
            out[o:o + width * 3:3] = line[0::4]
            out[o + 1:o + width * 3:3] = line[1::4]
            out[o + 2:o + width * 3:3] = line[2::4]
    return width, height, bytes(out)


def write_png_gray(path, width, height, pixels):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)
    raw = b"".join(b"\x00" + pixels[y * width:(y + 1) * width] for y in range(height))
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 0, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


# ---- runs --------------------------------------------------------------------------------------------------------------

def load_run(arg):
    path = os.path.join(arg, "results.json") if os.path.isdir(arg) else arg
    with open(path, encoding="utf-8") as f:
        run = json.load(f)
    run["_dir"] = os.path.dirname(os.path.abspath(path))
    return run


def image_diff(a_path, b_path, tolerance):
    wa, ha, pa = read_png(a_path)
    wb, hb, pb = read_png(b_path)
    if (wa, ha) != (wb, hb):
        return {"error": f"sizes differ: {wa}x{ha} against {wb}x{hb}"}, None
    n = wa * ha
    total = 0
    worst = 0
    bad = 0
    diff = bytearray(n)
    for i in range(n):
        j = i * 3
        d0 = abs(pa[j] - pb[j])
        d1 = abs(pa[j + 1] - pb[j + 1])
        d2 = abs(pa[j + 2] - pb[j + 2])
        m = d0 if d0 > d1 else d1
        if d2 > m:
            m = d2
        total += d0 + d1 + d2
        if m > worst:
            worst = m
        if m > tolerance:
            bad += 1
        diff[i] = 255 if m >= 32 else m * 8
    return {"mean_abs": total / (3.0 * n), "max_abs": worst, "bad_fraction": bad / float(n)}, (wa, ha, bytes(diff))


def get(d, *keys):
    for k in keys:
        if not isinstance(d, dict) or d.get(k) is None:
            return None
        d = d[k]
    return d


ROWS = [
    ("fps", ("fps",)),
    ("cpu ms median", ("cpu_frame_ms", "median")),
    ("cpu ms p95", ("cpu_frame_ms", "p95")),
    ("process cpu ms", ("process_cpu_ms", "median")),
    ("gpu ms median", ("gpu_frame_ms", "median")),
    ("first frame ms", ("first_frame_ms",)),
    ("shader builds", ("shader_builds", "count")),
    ("shader build ms", ("shader_builds", "ms")),
    ("peak rss MB", ("memory", "peak_rss_mb")),
    ("gpu tex MB est", ("memory", "gpu_texture_mb_estimate")),
    ("gpu mesh MB est", ("memory", "gpu_mesh_mb_estimate")),
    ("draw calls", ("draw_calls",)),
    ("triangles", ("triangles",)),
    ("shader switches", ("state_changes", "shader")),
    ("material switches", ("state_changes", "material")),
    ("texture switches", ("state_changes", "texture")),
    ("uploads", ("uploads",)),
    ("meshes drawn", ("meshes_drawn",)),
]


def fmt(v):
    if v is None:
        return "n/a"
    if isinstance(v, float):
        return f"{v:.2f}"
    return str(v)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("run_a")
    ap.add_argument("run_b")
    ap.add_argument("--tolerance", type=int, default=8, help="per-channel difference that counts a pixel as bad (default 8)")
    ap.add_argument("--max-bad-fraction", type=float, default=0.01, help="bad pixels allowed for 'close' (default 0.01)")
    ap.add_argument("--diff-dir", help="write <scene>_diff.png pictures here")
    ap.add_argument("--fail-on-image", action="store_true", help="exit 1 when a picture is DIFFERENT")
    ap.add_argument("--json", help="also write the comparison as JSON")
    ap.add_argument("--scenes", help="only these scenes (comma separated)")
    args = ap.parse_args()

    a, b = load_run(args.run_a), load_run(args.run_b)
    print(f"A: {a.get('renderer')} ({a.get('device')}) {a.get('width')}x{a.get('height')}, {a.get('frames')} frames, {a.get('when_utc')}")
    print(f"B: {b.get('renderer')} ({b.get('device')}) {b.get('width')}x{b.get('height')}, {b.get('frames')} frames, {b.get('when_utc')}")
    scenes_b = {s["name"]: s for s in b.get("scenes", [])}
    only = set(args.scenes.split(",")) if args.scenes else None
    report, different, compared = [], 0, 0
    for sa in a.get("scenes", []):
        name = sa["name"]
        if only and name not in only:
            continue
        sb = scenes_b.get(name)
        if sb is None:
            print(f"\n== {name}: not in B")
            continue
        print(f"\n== {name}")
        if "error" in sa or "error" in sb:
            print(f"   A: {sa.get('error', 'ok')}   B: {sb.get('error', 'ok')}")
            continue
        entry = {"scene": name, "numbers": {}}
        print(f"   {'':20s} {'A':>12s} {'B':>12s} {'B/A':>8s}")
        for label, keys in ROWS:
            va, vb = get(sa, *keys), get(sb, *keys)
            ratio = (vb / va) if (isinstance(va, (int, float)) and isinstance(vb, (int, float)) and va) else None
            entry["numbers"][label] = {"a": va, "b": vb, "ratio": ratio}
            if va is None and vb is None:
                continue
            print(f"   {label:20s} {fmt(va):>12s} {fmt(vb):>12s} {fmt(ratio):>8s}")
        if sa.get("image") and sb.get("image"):
            compared += 1
            pa = os.path.join(a["_dir"], sa["image"])
            pb = os.path.join(b["_dir"], sb["image"])
            if sa.get("image_hash") == sb.get("image_hash"):
                res, pic = {"mean_abs": 0.0, "max_abs": 0, "bad_fraction": 0.0}, None
            else:
                res, pic = image_diff(pa, pb, args.tolerance)
            if "error" in res:
                verdict = "DIFFERENT"
                print(f"   picture: {res['error']}")
            else:
                verdict = ("same" if res["max_abs"] == 0 else
                           "close" if res["bad_fraction"] <= args.max_bad_fraction else "DIFFERENT")
                print(f"   picture: mean_abs {res['mean_abs']:.2f}  max_abs {res['max_abs']}  "
                      f"bad {100 * res['bad_fraction']:.2f}% (tolerance {args.tolerance})  -> {verdict}")
            if verdict == "DIFFERENT":
                different += 1
                for side, s in (("A", sa), ("B", sb)):
                    for line in s.get("not_drawn_by_this_renderer", []):
                        print(f"   {side} does not draw: {line}")
            if pic and args.diff_dir:
                os.makedirs(args.diff_dir, exist_ok=True)
                write_png_gray(os.path.join(args.diff_dir, f"{name}_diff.png"), *pic)
            entry["image"] = dict(res, verdict=verdict)
        report.append(entry)
    if args.json:
        with open(args.json, "w", encoding="utf-8") as f:
            json.dump(report, f, indent=1)
    print(f"\n{compared} picture(s) compared, {different} DIFFERENT")
    if args.fail_on_image and (different or compared == 0):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())

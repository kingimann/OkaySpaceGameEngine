#!/usr/bin/env python3
"""Fail when a screenshot is blank: fewer than MIN distinct colours, or one colour covering more than MAX_SHARE of it.

    check_screenshot.py FILE.png [MIN_COLOURS (default 16)] [MAX_SHARE (default 0.97)]

Used by .github/workflows/ios-build.yml on the iOS Simulator's screenshot of the OkaySpace app (run_simulator.sh), so a run
whose app drew nothing (a black or plain screen) is red, not green. Reads 8-bit, non-interlaced PNGs (greyscale, RGB, palette,
grey + alpha, RGBA: what `xcrun simctl io screenshot` writes) with Python's standard library only (zlib).
Written from the PNG specification (W3C PNG, second edition: chunks, IHDR, IDAT, the five filter types and the Paeth predictor).
"""
import struct
import sys
import zlib

CHANNELS = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}   # colour type -> samples per pixel


def read_png(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG file")
    pos, idat, ihdr = 8, [], None
    while pos + 8 <= len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        if kind == b"IHDR":
            ihdr = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat.append(body)
        elif kind == b"IEND":
            break
        pos += 12 + length
    if not ihdr:
        raise ValueError("no IHDR chunk")
    width, height, depth, ctype, _, _, interlace = ihdr
    if depth != 8 or interlace != 0 or ctype not in CHANNELS:
        raise ValueError(f"unsupported PNG (bit depth {depth}, colour type {ctype}, interlace {interlace})")
    bpp = CHANNELS[ctype]
    stride = width * bpp
    raw = zlib.decompress(b"".join(idat))
    rows, prev = [], bytearray(stride)
    for y in range(height):
        start = y * (stride + 1)
        ftype, line = raw[start], bytearray(raw[start + 1:start + 1 + stride])
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if ftype == 1:
                line[i] = (line[i] + a) & 255
            elif ftype == 2:
                line[i] = (line[i] + b) & 255
            elif ftype == 3:
                line[i] = (line[i] + ((a + b) >> 1)) & 255
            elif ftype == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(bytes(line))
        prev = line
    return width, height, bpp, rows


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    path = sys.argv[1]
    min_colours = int(sys.argv[2]) if len(sys.argv) > 2 else 16
    max_share = float(sys.argv[3]) if len(sys.argv) > 3 else 0.97
    width, height, bpp, rows = read_png(path)
    counts = {}
    for row in rows:
        for x in range(0, width * bpp, bpp):
            px = row[x:x + bpp]
            counts[px] = counts.get(px, 0) + 1
    total = width * height
    top = max(counts.values()) if counts else 0
    share = top / total if total else 1.0
    print(f"check_screenshot: {path}: {width} x {height}, {len(counts)} colours, the most common covers {share:.1%}")
    if len(counts) < min_colours or share > max_share:
        print(f"check_screenshot: FAIL: the screen looks blank (wanted at least {min_colours} colours and no colour over {max_share:.0%})",
              file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())

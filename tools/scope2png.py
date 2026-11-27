#!/usr/bin/env python3
"""Draw scope snapshots (from `lab scope`) the way the TOUCH pad will show them.

  tools/scope2png.py IN.txt OUT.png          # an engine's picture
  tools/scope2png.py IN.txt OUT.png --fx     # an effect's picture

Each snapshot becomes one panel, stacked vertically: 474x203 like the TOUCH
pad, behind which an engine's picture is drawn, or with --fx 468x186, the
shape of the box an effect's picture gets on its FX page.  In each panel the
heat map comes first, then the wave as a line across it, then the points
(dots, or a path if joined).  Colours follow the instrument's palette.
"""
import struct
import sys
import zlib

W, H, GAP = 474, 203, 6     # the TOUCH pad (kPadWidth, kPadHeight in src/audio/engine.h)
FX_W, FX_H = 468, 186       # the effects' box on the FX pages (src/app/touch_mode.cpp)
BG = (10, 9, 6)
GRID_HOT = (255, 176, 0)
WAVE = (155, 211, 90)
PTS = (255, 176, 0)
FRAME = (138, 96, 0)


def png(path, w, h, rgb):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    raw = b"".join(b"\x00" + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def parse(path):
    snaps = []
    cur = None
    for line in open(path):
        p = line.split()
        if not p:
            continue
        if p[0] == "snapshot":
            cur = {"t": float(p[1]), "wave": [], "pts": [], "joined": False, "gw": 0, "gh": 0, "grid": []}
            snaps.append(cur)
        elif p[0] == "wave":
            cur["wave"] = [float(v) for v in p[2:2 + int(p[1])]]
        elif p[0] == "pts":
            n, cur["joined"] = int(p[1]), p[2] == "1"
            vals = [float(v) for v in p[3:3 + 2 * n]]
            cur["pts"] = list(zip(vals[0::2], vals[1::2]))
        elif p[0] == "grid":
            cur["gw"], cur["gh"] = int(p[1]), int(p[2])
            cur["grid"] = [float(v) for v in p[3:3 + cur["gw"] * cur["gh"]]]
    return snaps


def main():
    global W, H
    args = sys.argv[1:]
    if "--fx" in args:
        args.remove("--fx")
        W, H = FX_W, FX_H
    if len(args) < 2:
        sys.exit(__doc__)
    snaps = parse(args[0])
    if not snaps:
        sys.exit("no snapshots in " + args[0])
    total_h = len(snaps) * (H + GAP)
    img = bytearray(W * total_h * 3)

    def put(x, y, c):
        if 0 <= x < W and 0 <= y < total_h:
            o = (y * W + x) * 3
            img[o:o + 3] = bytes(c)

    def line(x0, y0, x1, y1, c):
        dx, sx = abs(x1 - x0), 1 if x0 < x1 else -1
        dy, sy = -abs(y1 - y0), 1 if y0 < y1 else -1
        err = dx + dy
        while True:
            put(x0, y0, c)
            if x0 == x1 and y0 == y1:
                break
            e2 = 2 * err
            if e2 >= dy:
                err += dy
                x0 += sx
            if e2 <= dx:
                err += dx
                y0 += sy

    for i, s in enumerate(snaps):
        oy = i * (H + GAP)
        for y in range(H):
            for x in range(W):
                put(x, oy + y, BG)
        if s["gw"] and s["gh"]:
            cw, ch = W / s["gw"], H / s["gh"]
            for gy in range(s["gh"]):
                for gx in range(s["gw"]):
                    v = max(0.0, min(1.0, s["grid"][gy * s["gw"] + gx]))
                    c = tuple(int(BG[k] + (GRID_HOT[k] - BG[k]) * v * 0.6) for k in range(3))
                    for y in range(int(gy * ch), int((gy + 1) * ch)):
                        for x in range(int(gx * cw), int((gx + 1) * cw)):
                            put(x, oy + y, c)
        if s["wave"]:
            n = len(s["wave"])
            prev = None
            for k, v in enumerate(s["wave"]):
                x = int(k * (W - 1) / max(1, n - 1))
                y = oy + int((0.5 - 0.5 * max(-1.0, min(1.0, v))) * (H - 1))
                if prev:
                    line(prev[0], prev[1], x, y, WAVE)
                prev = (x, y)
        prev = None
        for (px, py) in s["pts"]:
            x = int(max(0.0, min(1.0, px)) * (W - 1))
            y = oy + int((1.0 - max(0.0, min(1.0, py))) * (H - 1))
            if s["joined"] and prev:
                line(prev[0], prev[1], x, y, PTS)
            else:
                for dx in (0, 1):
                    for dy in (0, 1):
                        put(x + dx, y + dy, PTS)
            prev = (x, y)
        for x in range(W):
            put(x, oy, FRAME)
            put(x, oy + H - 1, FRAME)
        for y in range(H):
            put(0, oy + y, FRAME)
            put(W - 1, oy + y, FRAME)
    png(args[1], W, total_h, img)
    print("%d snapshots -> %s" % (len(snaps), args[1]))


if __name__ == "__main__":
    main()

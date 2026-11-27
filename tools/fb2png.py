#!/usr/bin/env python3
"""Convert a raw framebuffer dump or a PPM screenshot to PNG (no dependencies).

  tools/fb2png.py dump.raw out.png [width height]   # 32-bit XRGB8888 dump of /dev/fb0
  tools/fb2png.py shot.ppm out.png                  # fragments --screenshot output
  optional trailing 'x2'/'x3' scales the image up for easier viewing
"""
import struct
import sys
import zlib


def png(path, w, h, rgb):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    raw = b"".join(b"\x00" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def main():
    args = sys.argv[1:]
    scale = 1
    if args and args[-1].startswith("x") and args[-1][1:].isdigit():
        scale = int(args.pop()[1:])
    if len(args) < 2:
        sys.exit(__doc__)
    data = open(args[0], "rb").read()
    if data[:2] == b"P6":
        parts = data.split(b"\n", 3)
        w, h = map(int, parts[1].split())
        rgb = parts[3]
    else:
        w, h = (int(args[2]), int(args[3])) if len(args) >= 4 else (480, 272)
        rgb = bytearray(w * h * 3)
        rgb[0::3] = data[2:w * h * 4:4]
        rgb[1::3] = data[1:w * h * 4:4]
        rgb[2::3] = data[0:w * h * 4:4]
        rgb = bytes(rgb)
    if scale > 1:
        out = bytearray()
        for y in range(h):
            row = rgb[y * w * 3:(y + 1) * w * 3]
            big = b"".join(row[i:i + 3] * scale for i in range(0, len(row), 3))
            out += big * scale
        rgb, w, h = bytes(out), w * scale, h * scale
    png(args[1], w, h, rgb)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Spectrogram of a WAV file as a PNG, plus a short numerical summary.
Pure Python (no numpy), for a development server with no ears.

  tools/spectrogram.py IN.wav OUT.png [--from S] [--to S] [--width PX] [--hop N]

The picture: a level strip on top (left channel amber, right green), then a
log-frequency spectrogram from 40 Hz to 11 kHz (dark = quiet, amber/white =
loud).  Faint horizontal lines mark A1..A8 (55, 110, ... 7040 Hz) and faint
vertical lines mark whole seconds.  The text summary gives, per second, the
level, the strongest frequency and the spectral centroid, so pitch tracking
and brightness can be checked without looking.
"""
import cmath
import math
import struct
import sys
import wave
import zlib

N = 1024           # FFT size at 22.05 kHz: 46 ms
ROWS = 240         # frequency rows in the picture
F_LO, F_HI = 40.0, 11000.0


def read_wav(path, t0, t1):
    w = wave.open(path, "rb")
    ch, width, rate, frames = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
    if width != 2:
        sys.exit("only 16-bit WAV files are supported")
    a = max(0, int(t0 * rate))
    b = frames if t1 is None else min(frames, int(t1 * rate))
    w.setpos(a)
    raw = w.readframes(b - a)
    data = struct.unpack("<%dh" % ((b - a) * ch), raw)
    left = [v / 32768.0 for v in data[0::ch]]
    right = [v / 32768.0 for v in data[1::ch]] if ch > 1 else left
    return left, right, rate


def fft(x):
    """Iterative radix-2 FFT of a list of complex numbers (in place)."""
    n = len(x)
    j = 0
    for i in range(1, n):
        bit = n >> 1
        while j & bit:
            j ^= bit
            bit >>= 1
        j |= bit
        if i < j:
            x[i], x[j] = x[j], x[i]
    size = 2
    while size <= n:
        half = size // 2
        w_step = cmath.exp(-2j * math.pi / size)
        for start in range(0, n, size):
            w = 1.0
            for k in range(start, start + half):
                t = w * x[k + half]
                x[k + half] = x[k] - t
                x[k] = x[k] + t
                w *= w_step
        size *= 2
    return x


def colour(v):
    """0..1 -> dark -> amber -> white."""
    v = max(0.0, min(1.0, v))
    if v < 0.5:
        u = v / 0.5
        return (int(10 + 245 * u), int(9 + 167 * u), int(6))
    u = (v - 0.5) / 0.5
    return (255, int(176 + 79 * u), int(6 + 249 * u))


def png(path, w, h, rgb):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    raw = b"".join(b"\x00" + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def main():
    args = sys.argv[1:]
    if len(args) < 2:
        sys.exit(__doc__)
    src, out = args[0], args[1]
    opts = {"--from": "0", "--to": None, "--width": "1000", "--hop": "512"}
    i = 2
    while i < len(args):
        opts[args[i]] = args[i + 1]
        i += 2
    t0 = float(opts["--from"])
    t1 = float(opts["--to"]) if opts["--to"] else None
    width, hop = int(opts["--width"]), int(opts["--hop"])

    left, right, rate = read_wav(src, t0, t1)
    # to mono at half rate (22.05 kHz): average pairs
    mono = [(left[k] + left[k + 1] + right[k] + right[k + 1]) * 0.25 for k in range(0, len(left) - 1, 2)]
    sr = rate / 2.0
    hann = [0.5 - 0.5 * math.cos(2 * math.pi * k / (N - 1)) for k in range(N)]
    frames = max(1, (len(mono) - N) // hop + 1)
    bin_hz = sr / N
    # rows -> FFT bin ranges on a log axis
    edges = [F_LO * (F_HI / F_LO) ** (r / ROWS) for r in range(ROWS + 1)]
    row_bins = []
    for r in range(ROWS):
        lo = max(1, int(edges[r] / bin_hz))
        hi = max(lo + 1, int(math.ceil(edges[r + 1] / bin_hz)))
        row_bins.append((lo, min(hi, N // 2)))

    cols = []
    summary = []
    for f in range(frames):
        seg = mono[f * hop:f * hop + N]
        if len(seg) < N:
            seg = seg + [0.0] * (N - len(seg))
        spec = fft([complex(seg[k] * hann[k], 0.0) for k in range(N)])
        mags = [abs(spec[k]) for k in range(N // 2)]
        col = []
        for lo, hi in row_bins:
            m = max(mags[lo:hi])
            col.append(20.0 * math.log10(m / (N / 4) + 1e-9))
        cols.append(col)
        tot = sum(mags[1:]) + 1e-12
        centroid = sum(k * bin_hz * mags[k] for k in range(1, N // 2)) / tot
        peak_bin = max(range(2, N // 2), key=lambda k: mags[k])
        rms = math.sqrt(sum(v * v for v in seg) / N)
        summary.append((f * hop / sr + t0, rms, peak_bin * bin_hz, centroid))

    spec_h = ROWS
    strip_h = 60
    h = strip_h + 4 + spec_h
    rgb = bytearray(width * h * 3)
    for y in range(h):
        for x in range(width):
            o = (y * width + x) * 3
            rgb[o:o + 3] = bytes((10, 9, 6))
    # level strip (peak per column)
    per_col = max(1, len(left) // width)
    for x in range(width):
        a = x * per_col
        pl = max((abs(v) for v in left[a:a + per_col]), default=0.0)
        pr = max((abs(v) for v in right[a:a + per_col]), default=0.0)
        for v, c, top in ((pl, (255, 176, 0), 0), (pr, (155, 211, 90), strip_h // 2)):
            bar = int(min(1.0, v) * (strip_h // 2 - 2))
            for y in range(top + strip_h // 2 - 1 - bar, top + strip_h // 2 - 1):
                o = (y * width + x) * 3
                rgb[o:o + 3] = bytes(c)
    # spectrogram
    for x in range(width):
        col = cols[min(len(cols) - 1, int(x * len(cols) / width))]
        for r in range(ROWS):
            v = (col[r] + 90.0) / 90.0          # -90 dB .. 0 dB
            y = strip_h + 4 + (ROWS - 1 - r)
            o = (y * width + x) * 3
            rgb[o:o + 3] = bytes(colour(v))
    # guides: A1..A8 and whole seconds
    for a_hz in (55, 110, 220, 440, 880, 1760, 3520, 7040):
        r = int(ROWS * math.log(a_hz / F_LO) / math.log(F_HI / F_LO))
        y = strip_h + 4 + (ROWS - 1 - r)
        for x in range(0, width, 3):
            o = (y * width + x) * 3
            rgb[o:o + 3] = bytes((60, 80, 120))
    dur = len(left) / rate
    for s in range(int(t0) + 1, int(t0 + dur) + 1):
        x = int((s - t0) / dur * width)
        if 0 <= x < width:
            for y in range(0, h, 3):
                o = (y * width + x) * 3
                rgb[o:o + 3] = bytes((60, 80, 120))
    png(out, width, h, rgb)

    print("%s: %.1f s, picture %s" % (src, dur, out))
    print("  time    level     strongest   centroid")
    step = max(1, int(sr / hop / 2))   # every half second
    for k in range(0, len(summary), step):
        t, rms, pk, cen = summary[k]
        db = 20 * math.log10(rms + 1e-9)
        print("  %5.1f s %6.1f dB %8.1f Hz %8.0f Hz" % (t, db, pk, cen))


if __name__ == "__main__":
    main()

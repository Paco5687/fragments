#!/usr/bin/env python3
"""Numerical sanity check of rendered audio (for a machine with no ears).

  tools/analyze_wav.py file.wav [...]

For each stereo 16-bit file written by `fragments --render` it reports peak
and RMS level, DC offset, how different left and right are, the pitch of the
first note (the phrase starts on D3 = 146.8 Hz), a brightness figure, and how
far the tail has decayed by the end.
"""
import math
import struct
import sys
import wave


def rms(xs):
    return math.sqrt(sum(x * x for x in xs) / max(1, len(xs)))


def db(x):
    return 20 * math.log10(x) if x > 1e-9 else -180.0


def pitch(xs, rate, lo=60.0, hi=600.0):
    """Autocorrelation pitch estimate of a short mono window."""
    n = len(xs)
    mean = sum(xs) / n
    xs = [x - mean for x in xs]
    best_lag, best = 0, 0.0
    lag_min, lag_max = int(rate / hi), int(rate / lo)
    e0 = sum(x * x for x in xs) or 1.0
    scores = {}
    for lag in range(lag_min, lag_max):
        s = 0.0
        for i in range(0, n - lag, 2):
            s += xs[i] * xs[i + lag]
        scores[lag] = s * 2 / e0
    peak = max(scores.values())
    # first lag that reaches 90 % of the best score = the fundamental period
    for lag in range(lag_min + 1, lag_max - 1):
        if scores[lag] >= 0.9 * peak and scores[lag] >= scores[lag - 1] and scores[lag] >= scores[lag + 1]:
            best_lag, best = lag, scores[lag]
            break
    return (rate / best_lag if best_lag else 0.0), best


def main():
    print("%-22s %6s %7s %7s %6s %8s %6s %7s %8s" %
          ("file", "peak%", "rmsdB", "DC%", "L!=R", "pitchHz", "conf", "bright", "tail dB"))
    for path in sys.argv[1:]:
        w = wave.open(path, "rb")
        rate, frames = w.getframerate(), w.getnframes()
        data = struct.unpack("<%dh" % (frames * 2), w.readframes(frames))
        left = [v / 32768.0 for v in data[0::2]]
        right = [v / 32768.0 for v in data[1::2]]
        mono = [(a + b) * 0.5 for a, b in zip(left, right)]
        peak = max(max(abs(v) for v in left), max(abs(v) for v in right))
        body = mono[:int(4.8 * rate)]
        dc = sum(body) / len(body)
        side = rms([a - b for a, b in zip(left[:len(body)], right[:len(body)])])
        width = side / (rms(body) or 1.0)
        # first note: skip the attack, analyse 4096 samples
        start = int(0.25 * rate)
        hz, conf = pitch(mono[start:start + 4096], rate)
        seg = mono[start:start + 8192]
        zc = sum(1 for i in range(1, len(seg)) if (seg[i - 1] < 0) != (seg[i] < 0)) * rate / (2.0 * len(seg))
        tail = rms(mono[-int(0.25 * rate):])
        print("%-22s %6.1f %7.1f %7.3f %6.2f %8.1f %6.2f %7.0f %8.1f" %
              (path.split("/")[-1][:22], peak * 100, db(rms(body)), dc * 100, width, hz, conf, zc, db(tail)))


if __name__ == "__main__":
    main()

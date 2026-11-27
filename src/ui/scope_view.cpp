#include "ui/scope_view.h"

namespace fr {

namespace {

const Color kHeatLo = 0x0a0906;   // the pad background
const Color kHeatHi = 0x6a4a0a;   // dim amber: a heat map must not drown the notes
const Color kHeatHiBright = 0xa06c0c;   // effects-page boxes: nothing on top, and small
const Color kWave = 0x7fae48;     // muted green
const Color kPoint = 0xd89400;    // amber, a little below the crosshair's

inline Color blend(Color a, Color b, float t) {
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    const int ar = (a >> 16) & 0xff, ag = (a >> 8) & 0xff, ab = a & 0xff;
    const int br = (b >> 16) & 0xff, bg = (b >> 8) & 0xff, bb = b & 0xff;
    return rgb(ar + (int)((float)(br - ar) * t), ag + (int)((float)(bg - ag) * t), ab + (int)((float)(bb - ab) * t));
}

inline float clamp01(float v) { return v != v ? 0.0f : (v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v)); }

}  // namespace

void draw_scope(Surface& s, const Rect& pad, const ScopeData& d, bool bright) {
    draw_scope_grid(s, pad, d, bright);
    draw_scope_marks(s, pad, d);
}

void draw_scope_grid(Surface& s, const Rect& pad, const ScopeData& d, bool bright) {
    const Color hi = bright ? kHeatHiBright : kHeatHi;
    if (d.gw > 0 && d.gh > 0 && d.gw * d.gh <= 512) {
        for (int gy = 0; gy < d.gh; ++gy) {
            const int y0 = pad.y + pad.h * gy / d.gh, y1 = pad.y + pad.h * (gy + 1) / d.gh;
            for (int gx = 0; gx < d.gw; ++gx) {
                const float v = clamp01(d.grid[gy * d.gw + gx]);
                if (v < 0.02f) continue;   // background already there
                const int x0 = pad.x + pad.w * gx / d.gw, x1 = pad.x + pad.w * (gx + 1) / d.gw;
                fill_rect(s, x0, y0, x1 - x0, y1 - y0, blend(kHeatLo, hi, v));
            }
        }
    }
}

void draw_scope_marks(Surface& s, const Rect& pad, const ScopeData& d) {
    // wave across the pad
    if (d.nwave > 1 && d.nwave <= 256) {
        int px = 0, py = 0;
        for (int i = 0; i < d.nwave; ++i) {
            float v = d.wave[i];
            if (v != v) v = 0.0f;
            if (v > 1.0f) v = 1.0f;
            if (v < -1.0f) v = -1.0f;
            const int x = pad.x + (pad.w - 1) * i / (d.nwave - 1);
            const int y = pad.y + (int)((0.5f - 0.5f * v) * (float)(pad.h - 1));
            if (i) line(s, px, py, x, y, kWave);
            px = x;
            py = y;
        }
    }
    // points, or a path through them
    if (d.npts > 0 && d.npts <= 256) {
        int px = 0, py = 0;
        for (int i = 0; i < d.npts; ++i) {
            const int x = pad.x + (int)(clamp01(d.pts[2 * i]) * (float)(pad.w - 1));
            const int y = pad.y + (int)((1.0f - clamp01(d.pts[2 * i + 1])) * (float)(pad.h - 1));
            if (d.joined) {
                if (i) line(s, px, py, x, y, kPoint);
            } else {
                fill_rect(s, x - 1, y - 1, 3, 3, kPoint);
            }
            px = x;
            py = y;
        }
    }
}

}  // namespace fr

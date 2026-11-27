#include "gfx/draw.h"

#include <stdlib.h>
#include <string.h>

namespace fr {

void Surface::mark_dirty(int x, int y, int ww, int hh) {
    if (ww <= 0 || hh <= 0) return;
    if (x < dx0) dx0 = x;
    if (y < dy0) dy0 = y;
    if (x + ww > dx1) dx1 = x + ww;
    if (y + hh > dy1) dy1 = y + hh;
}

// Clip a rectangle to the surface. Returns false if nothing is left.
static bool clip(const Surface& s, int& x, int& y, int& w, int& h) {
    if (!s.px) return false;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > s.w) w = s.w - x;
    if (y + h > s.h) h = s.h - y;
    return w > 0 && h > 0;
}

void fill_rect(Surface& s, int x, int y, int w, int h, Color c) {
    if (!clip(s, x, y, w, h)) return;
    for (int row = y; row < y + h; ++row) {
        uint32_t* p = s.px + (size_t)row * s.w + x;
        for (int i = 0; i < w; ++i) p[i] = c;
    }
    s.mark_dirty(x, y, w, h);
}

void hline(Surface& s, int x, int y, int w, Color c) { fill_rect(s, x, y, w, 1, c); }
void vline(Surface& s, int x, int y, int h, Color c) { fill_rect(s, x, y, 1, h, c); }

void frame_rect(Surface& s, int x, int y, int w, int h, Color c) {
    if (w <= 0 || h <= 0) return;
    hline(s, x, y, w, c);
    hline(s, x, y + h - 1, w, c);
    vline(s, x, y, h, c);
    vline(s, x + w - 1, y, h, c);
}

static inline void plot(Surface& s, int x, int y, Color c) {
    if (x >= 0 && y >= 0 && x < s.w && y < s.h) s.px[(size_t)y * s.w + x] = c;
}

void line(Surface& s, int x0, int y0, int x1, int y1, Color c) {
    if (!s.px) return;
    if (y0 == y1) { hline(s, x0 < x1 ? x0 : x1, y0, abs(x1 - x0) + 1, c); return; }
    if (x0 == x1) { vline(s, x0, y0 < y1 ? y0 : y1, abs(y1 - y0) + 1, c); return; }
    int bx = x0 < x1 ? x0 : x1, by = y0 < y1 ? y0 : y1;
    int bw = abs(x1 - x0) + 1, bh = abs(y1 - y0) + 1;
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        plot(s, x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
    if (clip(s, bx, by, bw, bh)) s.mark_dirty(bx, by, bw, bh);
}

int text_width(const Font& f, const char* str) { return (int)strlen(str) * f.w; }

void draw_text(Surface& s, const Font& f, int x, int y, const char* str, Color c) {
    if (!s.px) return;
    const int x_start = x;
    for (const unsigned char* p = (const unsigned char*)str; *p; ++p, x += f.w) {
        int ch = *p;
        if (ch < f.first || ch >= f.first + f.count) ch = '?';
        if (ch == ' ') continue;
        if (x + f.w <= 0 || x >= s.w) continue;
        const unsigned char* g = f.bits + (size_t)(ch - f.first) * f.stride * f.h;
        for (int row = 0; row < f.h; ++row) {
            int yy = y + row;
            if (yy < 0 || yy >= s.h) continue;
            const unsigned char* bits = g + (size_t)row * f.stride;
            uint32_t* dst = s.px + (size_t)yy * s.w;
            for (int col = 0; col < f.w; ++col) {
                if (bits[col >> 3] & (0x80 >> (col & 7))) {
                    int xx = x + col;
                    if (xx >= 0 && xx < s.w) dst[xx] = c;
                }
            }
        }
    }
    int bx = x_start, by = y, bw = x - x_start, bh = f.h;
    if (clip(s, bx, by, bw, bh)) s.mark_dirty(bx, by, bw, bh);
}

void draw_text_right(Surface& s, const Font& f, int right_x, int y, const char* str, Color c) {
    draw_text(s, f, right_x - text_width(f, str), y, str, c);
}

void draw_text_center(Surface& s, const Font& f, int center_x, int y, const char* str, Color c) {
    draw_text(s, f, center_x - text_width(f, str) / 2, y, str, c);
}

void draw_hbar(Surface& s, int x, int y, int w, int h, float frac, Color fg, Color track) {
    if (frac < 0.f) frac = 0.f;
    if (frac > 1.f) frac = 1.f;
    int fill = (int)(frac * (float)w + 0.5f);
    fill_rect(s, x, y, w, h, track);
    fill_rect(s, x, y, fill, h, fg);
}

void draw_crosshair(Surface& s, int cx, int cy, int clip_x, int clip_y, int clip_w, int clip_h,
                    Color c) {
    if (cx < clip_x || cy < clip_y || cx >= clip_x + clip_w || cy >= clip_y + clip_h) return;
    hline(s, clip_x, cy, clip_w, c);
    vline(s, cx, clip_y, clip_h, c);
    // Hollow box around the touch point, clipped to the pad.
    const int r = 7;
    int x0 = cx - r, y0 = cy - r, x1 = cx + r, y1 = cy + r;
    if (x0 < clip_x) x0 = clip_x;
    if (y0 < clip_y) y0 = clip_y;
    if (x1 > clip_x + clip_w - 1) x1 = clip_x + clip_w - 1;
    if (y1 > clip_y + clip_h - 1) y1 = clip_y + clip_h - 1;
    frame_rect(s, x0, y0, x1 - x0 + 1, y1 - y0 + 1, c);
    frame_rect(s, x0 + 1, y0 + 1, x1 - x0 - 1, y1 - y0 - 1, c);
}

}  // namespace fr

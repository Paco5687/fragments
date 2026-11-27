// Lightweight software drawing primitives on a 32-bit XRGB8888 surface.
//
// Every primitive clips to the surface and grows the surface's dirty
// rectangle, so callers only need to call Framebuffer::present().
#ifndef FRAGMENTS_GFX_DRAW_H
#define FRAGMENTS_GFX_DRAW_H

#include <stdint.h>

#include "gfx/font.h"

namespace fr {

typedef uint32_t Color;  // 0x00RRGGBB

inline Color rgb(int r, int g, int b) {
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

// FRAGMENTS palette: dark background, amber primary, warm green secondary.
namespace pal {
const Color bg        = 0x0a0906;
const Color panel     = 0x15120c;
const Color grid      = 0x2a2416;
const Color grid_hi   = 0x4a3c1c;
const Color amber     = 0xffb000;
const Color amber_dim = 0x8a6000;
const Color green     = 0x9bd35a;
const Color green_dim = 0x4d6b2c;
const Color text      = 0xf2e6c8;
const Color text_dim  = 0x8c8068;
const Color red       = 0xff4030;
const Color black     = 0x000000;
}

struct Surface {
    uint32_t* px;
    int w, h;
    int dx0, dy0, dx1, dy1;  // dirty rectangle, half-open; empty when dx0 >= dx1

    void reset_dirty() { dx0 = dy0 = 1 << 30; dx1 = dy1 = -(1 << 30); }
    bool has_dirty() const { return dx0 < dx1 && dy0 < dy1; }
    void mark_dirty(int x, int y, int ww, int hh);
};

void fill_rect(Surface& s, int x, int y, int w, int h, Color c);
void frame_rect(Surface& s, int x, int y, int w, int h, Color c);
void hline(Surface& s, int x, int y, int w, Color c);
void vline(Surface& s, int x, int y, int h, Color c);
void line(Surface& s, int x0, int y0, int x1, int y1, Color c);

// Text.  The glyph background is left untouched (transparent).
int text_width(const Font& f, const char* str);
void draw_text(Surface& s, const Font& f, int x, int y, const char* str, Color c);
void draw_text_right(Surface& s, const Font& f, int right_x, int y, const char* str, Color c);
void draw_text_center(Surface& s, const Font& f, int center_x, int y, const char* str, Color c);

// Horizontal value bar (slider / progress / meter): frac in 0..1.
void draw_hbar(Surface& s, int x, int y, int w, int h, float frac, Color fg, Color track);

// Crosshair marker used by XY surfaces.
void draw_crosshair(Surface& s, int cx, int cy, int clip_x, int clip_y, int clip_w, int clip_h,
                    Color c);

}  // namespace fr

#endif

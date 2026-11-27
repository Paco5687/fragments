// Reusable touch widgets drawn with the gfx primitives.
#ifndef FRAGMENTS_UI_WIDGETS_H
#define FRAGMENTS_UI_WIDGETS_H

#include "gfx/draw.h"

namespace fr {

struct Rect {
    int x, y, w, h;
    bool contains(int px, int py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};

inline Rect make_rect(int x, int y, int w, int h) { Rect r = {x, y, w, h}; return r; }

// Copy a rectangle between two surfaces of the same size (same coordinates).
void blit(Surface& dst, const Surface& src, const Rect& r);

// Cell of a cols x rows grid laid out inside area.
Rect grid_cell(const Rect& area, int cols, int rows, int index, int gap);
// Index of the cell under (x, y), or -1.
int grid_hit(const Rect& area, int cols, int rows, int x, int y);

// Two-line strip button: small dim label above a value.
void draw_button(Surface& s, const Rect& r, const char* label, const char* value, bool active);
// One option in a selection grid.
void draw_choice(Surface& s, const Rect& r, const char* text, const char* sub, bool selected);
// Horizontal slider row: label left, value right, bar underneath.
void draw_slider(Surface& s, const Rect& r, const char* label, const char* value, float frac);
// Fraction 0..1 for a touch at x on a slider row drawn by draw_slider.
float slider_value_at(const Rect& r, int x);
// A thin mark across a slider's bar at frac (e.g. the middle of a control
// whose middle means "still").
void draw_slider_mark(Surface& s, const Rect& r, float frac, Color c);

}  // namespace fr

#endif

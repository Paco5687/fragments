#include "ui/widgets.h"

#include <string.h>

namespace fr {

void blit(Surface& dst, const Surface& src, const Rect& r) {
    if (!dst.px || !src.px || dst.w != src.w || dst.h != src.h) return;
    int x = r.x, y = r.y, w = r.w, h = r.h;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > dst.w) w = dst.w - x;
    if (y + h > dst.h) h = dst.h - y;
    if (w <= 0 || h <= 0) return;
    for (int row = y; row < y + h; ++row)
        memcpy(dst.px + (size_t)row * dst.w + x, src.px + (size_t)row * src.w + x,
               (size_t)w * sizeof(uint32_t));
    dst.mark_dirty(x, y, w, h);
}

Rect grid_cell(const Rect& area, int cols, int rows, int index, int gap) {
    const int col = index % cols, row = index / cols;
    const int x0 = area.x + area.w * col / cols, x1 = area.x + area.w * (col + 1) / cols;
    const int y0 = area.y + area.h * row / rows, y1 = area.y + area.h * (row + 1) / rows;
    return make_rect(x0 + gap, y0 + gap, x1 - x0 - 2 * gap, y1 - y0 - 2 * gap);
}

int grid_hit(const Rect& area, int cols, int rows, int x, int y) {
    if (!area.contains(x, y)) return -1;
    int col = (x - area.x) * cols / area.w, row = (y - area.y) * rows / area.h;
    if (col >= cols) col = cols - 1;
    if (row >= rows) row = rows - 1;
    return row * cols + col;
}

static void draw_centered_fit(Surface& s, const Rect& r, int y, const char* text, Color c) {
    const Font& f = text_width(font_medium, text) <= r.w - 2 ? font_medium : font_small;
    draw_text_center(s, f, r.x + r.w / 2, y + (f.h == font_small.h ? 2 : 0), text, c);
}

void draw_button(Surface& s, const Rect& r, const char* label, const char* value, bool active) {
    fill_rect(s, r.x, r.y, r.w, r.h, active ? pal::grid_hi : pal::panel);
    frame_rect(s, r.x, r.y, r.w, r.h, active ? pal::amber : pal::grid_hi);
    draw_text_center(s, font_small, r.x + r.w / 2, r.y + 4, label, active ? pal::amber : pal::text_dim);
    draw_centered_fit(s, r, r.y + 20, value, pal::text);
}

void draw_choice(Surface& s, const Rect& r, const char* text, const char* sub, bool selected) {
    fill_rect(s, r.x, r.y, r.w, r.h, selected ? pal::amber : pal::panel);
    frame_rect(s, r.x, r.y, r.w, r.h, selected ? pal::amber : pal::grid_hi);
    const Color c = selected ? pal::black : pal::text;
    const bool has_sub = sub && *sub;
    const int ty = r.y + (r.h - font_medium.h) / 2 - (has_sub ? 7 : 0);
    draw_centered_fit(s, r, ty, text, c);
    if (has_sub)
        draw_text_center(s, font_small, r.x + r.w / 2, ty + 20, sub, selected ? pal::black : pal::text_dim);
}

static const int kSliderPad = 5;

void draw_slider(Surface& s, const Rect& r, const char* label, const char* value, float frac) {
    fill_rect(s, r.x, r.y, r.w, r.h, pal::panel);
    draw_text(s, font_small, r.x + kSliderPad, r.y + 2, label, pal::text_dim);
    draw_text_right(s, font_small, r.x + r.w - kSliderPad, r.y + 2, value, pal::text);
    draw_hbar(s, r.x + kSliderPad, r.y + 16, r.w - 2 * kSliderPad, r.h - 20, frac, pal::amber, pal::grid);
}

void draw_slider_mark(Surface& s, const Rect& r, float frac, Color c) {
    const int x = r.x + kSliderPad + (int)(frac * (float)(r.w - 2 * kSliderPad - 1) + 0.5f);
    fill_rect(s, x, r.y + 14, 1, r.h - 16, c);
}

float slider_value_at(const Rect& r, int x) {
    float v = (float)(x - (r.x + kSliderPad)) / (float)(r.w - 2 * kSliderPad - 1);
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

}  // namespace fr

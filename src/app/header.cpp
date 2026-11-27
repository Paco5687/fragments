#include "app/header.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "core/util.h"

namespace fr {

HeaderBar::HeaderBar(int screen_w)
    : w_(screen_w), dirty_(true), notice_warning_(false), notice_until_(0), fx_on_(false), fx_flash_until_(0.0),
      rec_(kRecOff), peak_(0.0f), shown_peak_(0.0f), xruns_(0), load_(0.0f), shown_load_(-1),
      audio_ok_(true) {
    mode_[0] = big_[0] = small_[0] = notice_[0] = 0;
    memset(&battery_, 0, sizeof(battery_));
}

void HeaderBar::set_mode(const char* name) {
    if (strcmp(mode_, name) != 0) { snprintf(mode_, sizeof(mode_), "%s", name); dirty_ = true; }
}

void HeaderBar::set_summary(const char* big, const char* small) {
    if (strcmp(big_, big) != 0 || strcmp(small_, small) != 0) {
        snprintf(big_, sizeof(big_), "%s", big);
        snprintf(small_, sizeof(small_), "%s", small);
        dirty_ = true;
    }
}

void HeaderBar::notice(const char* text, double now, bool warning) {
    snprintf(notice_, sizeof(notice_), "%s", text);
    notice_warning_ = warning;
    notice_until_ = now + (warning ? 4.0 : 2.0);
    dirty_ = true;
}

void HeaderBar::set_battery(const BatteryStatus& b) {
    if (b.valid != battery_.valid || b.percent != battery_.percent ||
        b.charging != battery_.charging || b.external_power != battery_.external_power)
        dirty_ = true;
    battery_ = b;
}

void HeaderBar::set_fx(bool on) {
    if (on != fx_on_) { fx_on_ = on; dirty_ = true; }
}

void HeaderBar::flash_fx(double now) {
    fx_flash_until_ = now + 0.15;
    dirty_ = true;
}

void HeaderBar::set_rec(RecLight light) {
    if (light != rec_) { rec_ = light; dirty_ = true; }
}

void HeaderBar::update(double now, float peak, const AudioStats& stats, bool audio_ok) {
    if (notice_[0] && now > notice_until_) { notice_[0] = 0; dirty_ = true; }
    if (fx_flash_until_ > 0.0 && now > fx_flash_until_) { fx_flash_until_ = 0.0; dirty_ = true; }
    peak_ = peak;
    load_ = stats.load_avg;
    if (fabsf(peak - shown_peak_) > 0.03f) dirty_ = true;
    if (stats.xruns != xruns_ || audio_ok != audio_ok_) dirty_ = true;
    // the load figure jitters by a point or two; only redraw for real changes
    const int load_pct = (int)(load_ * 100.0f + 0.5f);
    if ((load_pct > shown_load_ + 2 || load_pct < shown_load_ - 2) && !stats.xruns) dirty_ = true;
    xruns_ = stats.xruns;
    audio_ok_ = audio_ok;
}

void HeaderBar::draw_battery(Surface& s, int right_x) {
    if (!battery_.valid) return;
    char buf[8];
    snprintf(buf, sizeof(buf), "%d%%", battery_.percent);
    const bool low = battery_.percent <= 15 && !battery_.charging;
    const Color level = low ? pal::red : (battery_.percent <= 30 ? pal::amber : pal::green);
    draw_text_right(s, font_small, right_x, 4, buf, low ? pal::red : pal::text_dim);

    const int ix = right_x - text_width(font_small, buf) - 4 - 20;
    frame_rect(s, ix, 5, 18, 10, pal::text_dim);
    fill_rect(s, ix + 18, 8, 2, 4, pal::text_dim);
    const int fill = clampv(14 * battery_.percent / 100, battery_.percent > 0 ? 1 : 0, 14);
    fill_rect(s, ix + 2, 7, fill, 6, level);

    // lightning bolt: amber while charging, dim when on external power but not charging (normally full)
    if (battery_.charging || battery_.external_power) {
        static const unsigned char bolt[8] = {0x18, 0x30, 0x60, 0xf8, 0x30, 0x60, 0xc0, 0x80};
        const Color c = battery_.charging ? pal::amber : pal::text_dim;
        for (int row = 0; row < 8; ++row)
            for (int col = 0; col < 5; ++col)
                if (bolt[row] & (0x80 >> col)) fill_rect(s, ix - 8 + col, 6 + row, 1, 1, c);
    }
}

void HeaderBar::draw(Surface& s) {
    fill_rect(s, 0, 0, w_, kHeight, pal::panel);
    hline(s, 0, kHeight, w_, pal::amber_dim);
    draw_text(s, font_medium, 4, 2, "FRAGMENTS", pal::amber);

    // mode tag: looks like a button because it is one (tap = next mode)
    const int tag_w = text_width(font_small, mode_) + 8;
    fill_rect(s, 81, 3, tag_w, 14, pal::amber);
    draw_text(s, font_small, 85, 4, mode_, pal::black);

    // record light: hollow dim amber = armed, hollow dark = off, filled red = recording
    const int rx = 81 + tag_w + 7, ry = 6;
    if (rec_ == kRecAuto || rec_ == kRecManual) {
        fill_rect(s, rx + 1, ry, 6, 8, pal::red);
        fill_rect(s, rx, ry + 1, 8, 6, pal::red);
        draw_text(s, font_small, rx + 11, 4, rec_ == kRecManual ? "REC" : "AUTO", pal::red);
    } else {
        const Color c = rec_ == kRecArmed ? pal::amber_dim : pal::grid_hi;
        frame_rect(s, rx, ry, 8, 8, c);
    }

    const int text_x = rx + 40;   // after the record light, wherever the mode tag ends
    if (notice_[0]) {
        draw_text(s, font_small, text_x, 4, notice_, notice_warning_ ? pal::red : pal::green);
    } else {
        draw_text(s, font_medium, text_x, 2, big_, pal::text);
        draw_text(s, font_small, text_x + text_width(font_medium, big_) + 6, 4, small_, pal::text_dim);
    }

    draw_text(s, font_small, w_ - 160, 4, "FX", fx_flash_until_ > 0.0 ? pal::amber : (fx_on_ ? pal::green : pal::grid_hi));
    draw_hbar(s, w_ - 145, 7, 42, 6, peak_, peak_ > 0.95f ? pal::red : pal::green, pal::grid);
    const int status_right = battery_.valid ? w_ - 64 : w_ - 4;
    char buf[24];
    if (!audio_ok_) {
        draw_text_right(s, font_small, status_right, 4, "NO SND", pal::red);
    } else if (xruns_) {
        snprintf(buf, sizeof(buf), "XR%u", xruns_);
        draw_text_right(s, font_small, status_right, 4, buf, pal::red);
    } else {
        snprintf(buf, sizeof(buf), "%.0f%%", load_ * 100.0f);
        draw_text_right(s, font_small, status_right, 4, buf, pal::text_dim);
    }
    draw_battery(s, w_ - 4);
    shown_peak_ = peak_;
    shown_load_ = (int)(load_ * 100.0f + 0.5f);
    dirty_ = false;
}

}  // namespace fr

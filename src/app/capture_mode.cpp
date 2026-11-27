#include "app/capture_mode.h"

#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>

#include "core/util.h"

namespace fr {

namespace {

const int kStripH = 42;
const int kScrollW = 46;
enum { kBtnRec, kBtnAuto, kBtnPlay, kBtnFav, kBtnName, kBtnDelete, kBtnSetup, kBtnMode };
const char* const kStripLabels[CaptureMode::kStripButtons] = {"REC", "AUTO", "PLAY", "FAV",
                                                               "NAME", "DELETE", "SETUP", "MODE"};

void format_duration(float seconds, char* out, size_t len) {
    const int s = (int)(seconds + 0.5f);
    snprintf(out, len, "%d:%02d", s / 60, s % 60);
}

void draw_diamond(Surface& s, int cx, int cy, Color c) {
    for (int d = -4; d <= 4; ++d) {
        const int half = 4 - (d < 0 ? -d : d);
        hline(s, cx - half, cy + d, 2 * half + 1, c);
    }
}

}  // namespace

CaptureMode::CaptureMode(Settings& st, HeaderBar& header, Capture& capture, const char* recordings_dir,
                         int screen_w, int screen_h)
    : st_(st), header_(header), capture_(capture), w_(screen_w), h_(screen_h), overlay_(kNone),
      sel_(0), top_(0), slider_owner_(-1), seen_takes_(0), shown_play_px_(-1), shown_rec_sec_(-1),
      dirty_(true), switch_request_(false), settings_changed_(false) {
    name_buf_[0] = 0;
    playing_base_[0] = 0;
    memset(&status_, 0, sizeof(status_));
    lib_.set_dir(recordings_dir);
    const int strip_y = h_ - kStripH - 1;
    const int top = HeaderBar::kHeight + 3;
    list_ = make_rect(3, top, w_ - 6 - kScrollW, strip_y - top - 3);
    up_ = make_rect(list_.x + list_.w + 2, top, kScrollW - 2, list_.h / 2 - 1);
    down_ = make_rect(up_.x, top + list_.h / 2 + 1, kScrollW - 2, list_.h - list_.h / 2 - 1);
    for (int i = 0; i < kStripButtons; ++i) {
        const int x0 = 2 + (w_ - 4) * i / kStripButtons, x1 = 2 + (w_ - 4) * (i + 1) / kStripButtons;
        strip_[i] = make_rect(x0, strip_y, x1 - x0 - 1, kStripH);
    }
}

Rect CaptureMode::row_rect(int row) const {
    const int rh = list_.h / kRows;
    return make_rect(list_.x, list_.y + row * rh, list_.w, rh - 2);
}

Rect CaptureMode::setup_cell(int col, int row) const {
    const int rh = list_.h / 4;
    const int full_w = w_ - 6;
    return make_rect(3 + col * (full_w / 2) + 1, list_.y + row * rh + 1, full_w / 2 - 2, rh - 2);
}

void CaptureMode::rescan(const char* keep_base) {
    char keep[96];
    snprintf(keep, sizeof(keep), "%s", keep_base ? keep_base : "");
    lib_.scan();
    int i = keep[0] ? lib_.find(keep) : -1;
    sel_ = i >= 0 ? i : clampv(sel_, 0, lib_.count() > 0 ? lib_.count() - 1 : 0);
    select(sel_);
    dirty_ = true;
}

void CaptureMode::on_enter() {
    rescan(sel_ < lib_.count() ? lib_.get(sel_).base : NULL);
    dirty_ = true;
}

void CaptureMode::select(int index) {
    const int n = lib_.count();
    sel_ = clampv(index, 0, n > 0 ? n - 1 : 0);
    if (sel_ < top_) top_ = sel_;
    if (sel_ >= top_ + kRows) top_ = sel_ - kRows + 1;
    top_ = clampv(top_, 0, n > kRows ? n - kRows : 0);
    dirty_ = true;
}

void CaptureMode::open_overlay(Overlay o) {
    overlay_ = overlay_ == o ? kNone : o;
    dirty_ = true;
}

bool CaptureMode::take_mode_switch() {
    const bool r = switch_request_;
    switch_request_ = false;
    return r;
}

bool CaptureMode::take_settings_change() {
    const bool r = settings_changed_;
    settings_changed_ = false;
    return r;
}

void CaptureMode::toggle_play() {
    if (status_.playing) {
        capture_.stop_playback();
        playing_base_[0] = 0;
    } else if (sel_ < lib_.count()) {
        char path[320];
        lib_.wav_path(sel_, path, sizeof(path));
        capture_.play(path);
        snprintf(playing_base_, sizeof(playing_base_), "%s", lib_.get(sel_).base);
    }
    dirty_ = true;
}

void CaptureMode::strip_action(int index, double now) {
    const bool have = sel_ < lib_.count();
    switch (index) {
        case kBtnRec: capture_.manual_toggle(); break;
        case kBtnAuto:
            st_.auto_capture = !st_.auto_capture;
            settings_changed_ = true;
            break;
        case kBtnPlay: toggle_play(); break;
        case kBtnFav:
            if (have && !lib_.set_favorite(sel_, !lib_.get(sel_).meta.favorite))
                header_.notice("COULD NOT UPDATE", now, true);
            break;
        case kBtnName:
            if (have) {
                snprintf(name_buf_, sizeof(name_buf_), "%s", lib_.get(sel_).meta.title);
                overlay_ = kRename;
            }
            break;
        case kBtnDelete:
            if (have) overlay_ = overlay_ == kConfirm ? kNone : kConfirm;
            break;
        case kBtnSetup: open_overlay(kSetup); break;
        case kBtnMode: switch_request_ = true; break;
    }
    dirty_ = true;
}

void CaptureMode::set_setup_slider(int index, int x) {
    float* fields[4] = {&st_.cap_preroll, &st_.cap_timeout, &st_.cap_threshold, &st_.cap_min};
    *fields[index] = slider_value_at(setup_cell(index % 2, index / 2), x);
    settings_changed_ = true;
    dirty_ = true;
}

void CaptureMode::overlay_down(int x, int y, double now) {
    switch (overlay_) {
        case kSetup:
            for (int i = 0; i < 4; ++i) {
                if (setup_cell(i % 2, i / 2).contains(x, y)) { slider_owner_ = i; set_setup_slider(i, x); return; }
            }
            if (setup_cell(1, 3).contains(x, y)) overlay_ = kNone;
            break;
        case kRename: {
            const Rect g = make_rect(3, list_.y + 110, w_ - 6, 60);
            const int b = grid_hit(g, 3, 1, x, y);
            if (b == 0) {
                if (sel_ < lib_.count()) {
                    char keep[96];
                    const bool ok = lib_.rename(sel_, name_buf_);
                    snprintf(keep, sizeof(keep), "%s", lib_.get(sel_).base);
                    header_.notice(ok ? "RENAMED" : "COULD NOT RENAME", now, !ok);
                    rescan(keep);
                }
                overlay_ = kNone;
            } else if (b == 1) {
                name_buf_[0] = 0;
            } else if (b == 2) {
                overlay_ = kNone;
            }
            break;
        }
        case kConfirm: {
            const Rect g = make_rect(3, list_.y + 110, w_ - 6, 60);
            const int b = grid_hit(g, 2, 1, x, y);
            if (b == 0 && sel_ < lib_.count()) {
                if (!strcmp(playing_base_, lib_.get(sel_).base)) { capture_.stop_playback(); playing_base_[0] = 0; }
                const bool ok = lib_.remove(sel_);
                header_.notice(ok ? "DELETED" : "COULD NOT DELETE", now, !ok);
                select(sel_);
                overlay_ = kNone;
            } else if (b == 1) {
                overlay_ = kNone;
            }
            break;
        }
        default:
            break;
    }
    dirty_ = true;
}

void CaptureMode::touch(const InputEvent& e, double now) {
    if (e.type == InputEvent::TouchMove) {
        if (slider_owner_ >= 0) set_setup_slider(slider_owner_, e.x);
        return;
    }
    if (e.type == InputEvent::TouchUp) { slider_owner_ = -1; return; }
    if (e.type != InputEvent::TouchDown) return;

    for (int i = 0; i < kStripButtons; ++i) {
        if (strip_[i].contains(e.x, e.y)) { strip_action(i, now); return; }
    }
    if (e.y >= strip_[0].y - 2 || e.y <= HeaderBar::kHeight) return;
    if (overlay_ != kNone) { overlay_down(e.x, e.y, now); return; }

    if (up_.contains(e.x, e.y)) { top_ = clampv(top_ - kRows, 0, lib_.count()); select(clampv(sel_ - kRows, 0, lib_.count())); return; }
    if (down_.contains(e.x, e.y)) { select(sel_ + kRows); return; }
    for (int row = 0; row < kRows; ++row) {
        if (!row_rect(row).contains(e.x, e.y)) continue;
        const int index = top_ + row;
        if (index >= lib_.count()) break;
        if (index == sel_) toggle_play();    // tapping the selected take plays or stops it
        else select(index);
        break;
    }
}

void CaptureMode::key(int code, bool /*shift*/, double now) {
    if (overlay_ == kRename) {
        size_t n = strlen(name_buf_);
        if (code == KEY_ENTER) {
            if (sel_ < lib_.count()) {
                char keep[96];
                const bool ok = lib_.rename(sel_, name_buf_);
                snprintf(keep, sizeof(keep), "%s", lib_.get(sel_).base);
                header_.notice(ok ? "RENAMED" : "COULD NOT RENAME", now, !ok);
                rescan(keep);
            }
            overlay_ = kNone;
        } else if (code == KEY_BACKSPACE) {
            if (n > 0) name_buf_[n - 1] = 0;
        } else if (n + 1 < sizeof(name_buf_)) {
            const char* name = Input::key_name(code);
            char ch = 0;
            if (code == KEY_SPACE || code == KEY_MINUS || code == KEY_KPMINUS) ch = '-';
            else if (name[0] && !name[1]) {
                if (name[0] >= 'A' && name[0] <= 'Z') ch = (char)(name[0] - 'A' + 'a');
                else if (name[0] >= '0' && name[0] <= '9') ch = name[0];
            }
            if (ch) { name_buf_[n] = ch; name_buf_[n + 1] = 0; }
        }
        dirty_ = true;
        return;
    }
    if (overlay_ == kConfirm) {
        if (code == KEY_Y) overlay_down(3 + 10, list_.y + 120, now);      // same as pressing DELETE
        else overlay_ = kNone;
        dirty_ = true;
        return;
    }
    switch (code) {
        case KEY_UP: select(sel_ - 1); break;
        case KEY_DOWN: select(sel_ + 1); break;
        case KEY_ENTER:
        case KEY_SPACE: toggle_play(); break;
        case KEY_F: strip_action(kBtnFav, now); break;
        case KEY_N: strip_action(kBtnName, now); break;
        case KEY_BACKSPACE:
        case KEY_DELETE:
            if (overlay_ == kSetup) overlay_ = kNone;
            else strip_action(kBtnDelete, now);
            dirty_ = true;
            break;
        case KEY_S: open_overlay(kSetup); break;
        default: break;
    }
}

void CaptureMode::tick(double now) {
    const CaptureStatus st = capture_.status();
    if (st.takes_saved != seen_takes_) {
        // a take was finished while we were looking: show it at the top
        seen_takes_ = st.takes_saved;
        rescan(sel_ < lib_.count() ? lib_.get(sel_).base : NULL);
    }
    if (st.state != status_.state || st.playing != status_.playing) dirty_ = true;
    if (!st.playing && status_.playing) playing_base_[0] = 0;
    const int rec_sec = st.state != CaptureStatus::kIdle ? (int)st.take_seconds : -1;
    if (rec_sec != shown_rec_sec_) dirty_ = true;
    if (st.playing && st.play_len > 0.0f) {
        const int px = (int)(st.play_pos / st.play_len * (float)list_.w);
        if (px != shown_play_px_ && (px - shown_play_px_ > 3 || px < shown_play_px_)) dirty_ = true;
    }
    status_ = st;
    (void)now;
}

void CaptureMode::update_header() {
    char big[32], small[24];
    snprintf(big, sizeof(big), "%d TAKE%s", lib_.count(), lib_.count() == 1 ? "" : "S");
    snprintf(small, sizeof(small), "%.0f MB", (double)lib_.total_bytes() / 1048576.0);
    header_.set_mode("CAPTURE");
    header_.set_summary(big, small);
    header_.set_fx(st_.fx_on != 0);
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

void CaptureMode::draw_strip(Surface& s) {
    fill_rect(s, 0, strip_[0].y - 2, w_, h_ - (strip_[0].y - 2), pal::bg);
    const bool have = sel_ < lib_.count();
    char value[16];
    for (int i = 0; i < kStripButtons; ++i) {
        bool active = false;
        switch (i) {
            case kBtnRec:
                if (status_.state == CaptureStatus::kIdle) snprintf(value, sizeof(value), "START");
                else format_duration(status_.take_seconds, value, sizeof(value));
                active = status_.state != CaptureStatus::kIdle;
                break;
            case kBtnAuto: snprintf(value, sizeof(value), "%s", st_.auto_capture ? "ON" : "OFF"); active = st_.auto_capture != 0; break;
            case kBtnPlay: snprintf(value, sizeof(value), "%s", status_.playing ? "STOP" : "PLAY"); active = status_.playing; break;
            case kBtnFav: snprintf(value, sizeof(value), "%s", have && lib_.get(sel_).meta.favorite ? "YES" : "NO"); active = have && lib_.get(sel_).meta.favorite; break;
            case kBtnName: snprintf(value, sizeof(value), "EDIT"); active = overlay_ == kRename; break;
            case kBtnDelete: snprintf(value, sizeof(value), "..."); active = overlay_ == kConfirm; break;
            case kBtnSetup: snprintf(value, sizeof(value), "..."); active = overlay_ == kSetup; break;
            case kBtnMode: snprintf(value, sizeof(value), "TOUCH"); break;   // the next mode in the cycle
        }
        draw_button(s, strip_[i], kStripLabels[i], value, active);
    }
    shown_rec_sec_ = status_.state != CaptureStatus::kIdle ? (int)status_.take_seconds : -1;
}

void CaptureMode::draw_list(Surface& s) {
    char buf[96];
    const int n = lib_.count();
    if (n == 0) {
        draw_text_center(s, font_medium, list_.x + list_.w / 2, list_.y + 60, "NO RECORDINGS YET", pal::text_dim);
        draw_text_center(s, font_small, list_.x + list_.w / 2, list_.y + 86,
                         st_.auto_capture ? "PLAY SOMETHING IN TOUCH MODE: IT IS CAPTURED AUTOMATICALLY"
                                          : "AUTO-CAPTURE IS OFF: PRESS REC, OR TURN AUTO ON",
                         pal::text_dim);
    }
    shown_play_px_ = -1;
    for (int row = 0; row < kRows; ++row) {
        const int index = top_ + row;
        if (index >= n) break;
        const Recording& r = lib_.get(index);
        const Rect rr = row_rect(row);
        const bool selected = index == sel_;
        fill_rect(s, rr.x, rr.y, rr.w, rr.h, selected ? pal::grid : pal::panel);
        if (selected) frame_rect(s, rr.x, rr.y, rr.w, rr.h, pal::amber);
        if (r.meta.favorite) draw_diamond(s, rr.x + 11, rr.y + rr.h / 2, pal::amber);

        // first line: title (or the time it was made), and its length
        if (r.meta.title[0]) snprintf(buf, sizeof(buf), "%s", r.meta.title);
        else if (r.meta.created[0]) snprintf(buf, sizeof(buf), "%s", r.meta.created);
        else snprintf(buf, sizeof(buf), "%s", r.base);
        draw_text(s, font_medium, rr.x + 22, rr.y + 3, buf, selected ? pal::amber : pal::text);
        format_duration(r.meta.duration, buf, sizeof(buf));
        draw_text_right(s, font_medium, rr.x + rr.w - 6, rr.y + 3, buf, pal::text);

        // second line: when, and what was being played
        if (r.has_meta)
            snprintf(buf, sizeof(buf), "%s  %s  %s %s  %s", r.meta.title[0] ? r.meta.created : "", r.meta.engine,
                     r.meta.key, r.meta.scale, r.meta.source);
        else
            snprintf(buf, sizeof(buf), "(no details: the take was interrupted)");
        const char* line2 = buf;
        while (*line2 == ' ') ++line2;
        draw_text(s, font_small, rr.x + 22, rr.y + 22, line2, pal::text_dim);

        if (status_.playing && !strcmp(playing_base_, r.base) && status_.play_len > 0.0f) {
            const int px = clampv((int)(status_.play_pos / status_.play_len * (float)rr.w), 0, rr.w);
            fill_rect(s, rr.x, rr.y + rr.h - 3, px, 3, pal::green);
            shown_play_px_ = (int)(status_.play_pos / status_.play_len * (float)list_.w);
        }
    }
    // scroll buttons
    const bool can_up = top_ > 0, can_down = top_ + kRows < n;
    fill_rect(s, up_.x, up_.y, up_.w, up_.h, pal::panel);
    frame_rect(s, up_.x, up_.y, up_.w, up_.h, pal::grid_hi);
    draw_text_center(s, font_large, up_.x + up_.w / 2, up_.y + up_.h / 2 - 12, "^", can_up ? pal::amber : pal::grid_hi);
    fill_rect(s, down_.x, down_.y, down_.w, down_.h, pal::panel);
    frame_rect(s, down_.x, down_.y, down_.w, down_.h, pal::grid_hi);
    draw_text_center(s, font_large, down_.x + down_.w / 2, down_.y + down_.h / 2 - 12, "v", can_down ? pal::amber : pal::grid_hi);
    if (n > kRows) {
        snprintf(buf, sizeof(buf), "%d-%d", top_ + 1, top_ + kRows < n ? top_ + kRows : n);
        draw_text_center(s, font_small, up_.x + up_.w / 2, up_.y + up_.h - 14, buf, pal::text_dim);
    }
}

void CaptureMode::draw_overlay(Surface& s) {
    char buf[96];
    const int full_w = w_ - 6;
    frame_rect(s, 2, list_.y - 1, full_w + 2, list_.h + 2, pal::amber_dim);
    if (overlay_ == kSetup) {
        snprintf(buf, sizeof(buf), "%.1f s", (double)map_cap_preroll(st_.cap_preroll));
        draw_slider(s, setup_cell(0, 0), "KEEP FROM BEFORE THE FIRST NOTE", buf, st_.cap_preroll);
        snprintf(buf, sizeof(buf), "%.1f s", (double)map_cap_timeout(st_.cap_timeout));
        draw_slider(s, setup_cell(1, 0), "SILENCE THAT ENDS A TAKE", buf, st_.cap_timeout);
        snprintf(buf, sizeof(buf), "%.0f dB", (double)map_cap_threshold_db(st_.cap_threshold));
        draw_slider(s, setup_cell(0, 1), "QUIETER THAN THIS IS SILENCE", buf, st_.cap_threshold);
        snprintf(buf, sizeof(buf), "%.1f s", (double)map_cap_min(st_.cap_min));
        draw_slider(s, setup_cell(1, 1), "SHORTEST TAKE WORTH KEEPING", buf, st_.cap_min);

        struct statvfs sv;
        double free_mb = 0;
        if (statvfs(lib_.dir(), &sv) == 0) free_mb = (double)sv.f_bavail * (double)sv.f_frsize / 1048576.0;
        const Rect info = setup_cell(0, 2);
        snprintf(buf, sizeof(buf), "%d RECORDING%s, %.0f MB.  %.0f MB FREE = ABOUT %.0f MINUTES.", lib_.count(),
                 lib_.count() == 1 ? "" : "S",
                 (double)lib_.total_bytes() / 1048576.0, free_mb, free_mb / 10.6);
        draw_text(s, font_small, info.x + 4, info.y + 6, buf, pal::text);
        draw_text(s, font_small, info.x + 4, info.y + 24, "NOTHING IS EVER DELETED AUTOMATICALLY.", pal::text_dim);
        const Rect folder = setup_cell(0, 3);
        draw_text(s, font_small, folder.x + 4, folder.y + 8, "FILES: ~/.local/share/fragments/", pal::text_dim);
        draw_text(s, font_small, folder.x + 4, folder.y + 24, "       recordings/", pal::text_dim);
        draw_choice(s, setup_cell(1, 3), "CLOSE", NULL, false);
    } else if (overlay_ == kRename) {
        draw_text_center(s, font_medium, w_ / 2, list_.y + 14, "NAME THIS RECORDING", pal::amber);
        draw_text_center(s, font_small, w_ / 2, list_.y + 36, "TYPE ON THE KEYBOARD, THEN PRESS ENTER", pal::text_dim);
        const Rect box = make_rect(40, list_.y + 58, w_ - 80, 34);
        fill_rect(s, box.x, box.y, box.w, box.h, pal::panel);
        frame_rect(s, box.x, box.y, box.w, box.h, pal::amber);
        snprintf(buf, sizeof(buf), "%s_", name_buf_);
        draw_text(s, font_large, box.x + 8, box.y + 5, buf, pal::text);
        const Rect g = make_rect(3, list_.y + 110, full_w, 60);
        draw_choice(s, grid_cell(g, 3, 1, 0, 3), "OK", NULL, true);
        draw_choice(s, grid_cell(g, 3, 1, 1, 3), "CLEAR", NULL, false);
        draw_choice(s, grid_cell(g, 3, 1, 2, 3), "CANCEL", NULL, false);
    } else if (overlay_ == kConfirm && sel_ < lib_.count()) {
        const Recording& r = lib_.get(sel_);
        draw_text_center(s, font_medium, w_ / 2, list_.y + 16, "DELETE THIS RECORDING?", pal::red);
        format_duration(r.meta.duration, buf, sizeof(buf));
        char line[96];
        snprintf(line, sizeof(line), "%s   %s", r.meta.title[0] ? r.meta.title : r.meta.created, buf);
        draw_text_center(s, font_medium, w_ / 2, list_.y + 46, line, pal::text);
        draw_text_center(s, font_small, w_ / 2, list_.y + 74,
                         r.meta.favorite ? "IT IS MARKED AS A FAVOURITE.  THIS CANNOT BE UNDONE."
                                         : "THIS CANNOT BE UNDONE.",
                         r.meta.favorite ? pal::amber : pal::text_dim);
        const Rect g = make_rect(3, list_.y + 110, full_w, 60);
        draw_choice(s, grid_cell(g, 2, 1, 0, 3), "DELETE", "KEY: Y", false);
        draw_choice(s, grid_cell(g, 2, 1, 1, 3), "KEEP", "OTHER KEYS (ESC EXITS)", true);
    }
}

void CaptureMode::draw(Surface& s) {
    const int top = HeaderBar::kHeight + 1;
    fill_rect(s, 0, top, w_, strip_[0].y - 2 - top, pal::bg);
    if (overlay_ == kNone) draw_list(s);
    else draw_overlay(s);
    draw_strip(s);
    dirty_ = false;
}

}  // namespace fr

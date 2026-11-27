#include "app/generate_mode.h"

#include <linux/input.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "core/midi_file.h"
#include "core/phrase_store.h"
#include "core/scale.h"
#include "core/util.h"

namespace fr {

namespace {

const int kStripH = 42;
const double kLongPress = 0.7;
enum { kBtnPlay, kBtnNew, kBtnMutate, kBtnUndo, kBtnEvolve, kBtnShape, kBtnSave, kBtnMode };
const char* const kStripLabels[GenerateMode::kStripButtons] = {"PLAY", "NEW", "MUTATE", "UNDO",
                                                                "EVOLVE", "SHAPE", "SAVE", "MODE"};
const char* const kShapeLabels[6] = {"DENSITY", "LEAPS", "SYNCOPATION", "NOTE LENGTH", "REPETITION",
                                     "CHAOS (MUTATE / EVOLVE)"};
const int kLengths[3] = {8, 16, 32};

}  // namespace

GenerateMode::GenerateMode(Settings& st, HeaderBar& header, Sequencer& seq, TouchMode& touch,
                           const char* phrases_dir, const char* exports_dir, int screen_w, int screen_h)
    : st_(st), header_(header), seq_(seq), touch_(touch), w_(screen_w), h_(screen_h), nundo_(0),
      mutations_(0), seen_loops_(0), shown_step_(-2), overlay_(kNone), slider_owner_(-1),
      slot_owner_(-1), press_start_(0), press_done_(false), dirty_(true), switch_request_(false),
      settings_changed_(false), phrase_dirty_(false) {
    snprintf(dir_, sizeof(dir_), "%s", phrases_dir);
    snprintf(exports_, sizeof(exports_), "%s", exports_dir);
    const int strip_y = h_ - kStripH - 1;
    const int top = HeaderBar::kHeight + 3;
    body_ = make_rect(3, top, w_ - 6, strip_y - top - 3);
    roll_ = make_rect(body_.x + 24, body_.y, body_.w - 24, body_.h - 26);
    for (int i = 0; i < kStripButtons; ++i) {
        const int x0 = 2 + (w_ - 4) * i / kStripButtons, x1 = 2 + (w_ - 4) * (i + 1) / kStripButtons;
        strip_[i] = make_rect(x0, strip_y, x1 - x0 - 1, kStripH);
    }
    // Start with the phrase that was on screen last time, if there is one.
    // (Its saved settings are not applied: the instrument's own state wins.)
    Settings scratch = st_;
    if (!phrase_load(dir_, kPhraseCurrent, &cur_, &scratch)) regenerate();
    phrase_dirty_ = false;
}

GenParams GenerateMode::params() const {
    GenParams g;
    g.strategy = st_.gen_strategy;
    g.length = st_.gen_length;
    g.span = kScales[st_.scale].count * st_.span;
    g.density = st_.gen_density;
    g.complexity = st_.gen_complexity;
    g.repetition = st_.gen_repeat;
    g.range = st_.gen_range;
    g.note_len = st_.gen_notelen;
    g.chaos = st_.gen_chaos;
    return g;
}

void GenerateMode::push_undo() {
    if (nundo_ == kUndoDepth) {
        memmove(undo_, undo_ + 1, sizeof(Phrase) * (kUndoDepth - 1));
        --nundo_;
    }
    undo_[nundo_++] = cur_;
}

void GenerateMode::regenerate() {
    phrase_generate(&cur_, params(), (uint32_t)st_.gen_seed);
    phrase_dirty_ = true;
    dirty_ = true;
}

void GenerateMode::new_phrase(double now) {
    push_undo();
    // A fresh seed: the clock stirred with the last one.  It is stored, so the
    // phrase it leads to can always be made again.
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    Rng rng((uint32_t)ts.tv_nsec ^ ((uint32_t)ts.tv_sec * 2654435761u) ^ ((uint32_t)st_.gen_seed << 7));
    st_.gen_seed = (int)(rng.next() & 0xffffff);
    settings_changed_ = true;
    mutations_ = 0;
    regenerate();
    char msg[40];
    snprintf(msg, sizeof(msg), "NEW PHRASE  SEED %d", st_.gen_seed);
    header_.notice(msg, now);
}

void GenerateMode::mutate(double now) {
    push_undo();
    phrase_mutate(&cur_, params(), ++mutations_);
    phrase_dirty_ = true;
    dirty_ = true;
    (void)now;
}

void GenerateMode::undo(double now) {
    if (nundo_ == 0) { header_.notice("NOTHING TO UNDO", now); return; }
    cur_ = undo_[--nundo_];
    // keep the controls honest about what is now on screen
    st_.gen_seed = (int)(cur_.seed & 0xffffff);
    st_.gen_strategy = cur_.strategy;
    st_.gen_length = cur_.length;
    settings_changed_ = true;
    phrase_dirty_ = true;
    dirty_ = true;
}

void GenerateMode::transpose(int steps) {
    push_undo();
    phrase_transpose(&cur_, steps, params().span);
    phrase_dirty_ = true;
    dirty_ = true;
}

void GenerateMode::export_midi(double now) {
    time_t t = time(NULL);
    struct tm tmv;
    localtime_r(&t, &tmv);
    char stamp[32], path[320];
    strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tmv);
    snprintf(path, sizeof(path), "%s/phrase-%s.mid", exports_, stamp);
    const bool ok = midi_write_phrase(path, cur_, low_midi(), kScales[st_.scale], st_.tempo);
    header_.notice(ok ? "MIDI FILE WRITTEN TO EXPORTS" : "COULD NOT WRITE MIDI FILE", now, !ok);
}

void GenerateMode::set_playing(bool on) {
    seq_.set_playing(on);
    seen_loops_ = seq_.loops();
    dirty_ = true;
}

void GenerateMode::sync_sequencer() {
    seq_.set_phrase(cur_);
    seq_.set_tempo(st_.tempo);
    seq_.set_key(low_midi(), st_.scale);
}

bool GenerateMode::save_current() {
    const bool ok = phrase_save(dir_, kPhraseCurrent, cur_, st_);
    if (ok) phrase_dirty_ = false;
    return ok;
}

void GenerateMode::open_overlay(Overlay o) {
    overlay_ = overlay_ == o ? kNone : o;
    dirty_ = true;
}

bool GenerateMode::take_mode_switch() {
    const bool r = switch_request_;
    switch_request_ = false;
    return r;
}

bool GenerateMode::take_settings_change() {
    const bool r = settings_changed_;
    settings_changed_ = false;
    return r;
}

void GenerateMode::strip_action(int index, double now) {
    switch (index) {
        case kBtnPlay: set_playing(!seq_.playing()); break;
        case kBtnNew: new_phrase(now); break;
        case kBtnMutate: mutate(now); break;
        case kBtnUndo: undo(now); break;
        case kBtnEvolve:
            st_.gen_evolve = !st_.gen_evolve;
            settings_changed_ = true;
            break;
        case kBtnShape: open_overlay(kShape); break;
        case kBtnSave: open_overlay(kSave); break;
        case kBtnMode: switch_request_ = true; break;
    }
    dirty_ = true;
}

// SHAPE panel: 5 rows of 40 px.  Row 0 strategies, row 1 length + tempo,
// rows 2..4 six sliders in two columns.
Rect GenerateMode::shape_cell(int col, int row) const {
    const int rh = body_.h / 5;
    return make_rect(body_.x + col * (body_.w / 2) + 1, body_.y + row * rh + 1, body_.w / 2 - 2, rh - 2);
}

int GenerateMode::shape_slider_hit(int x, int y) const {
    if (shape_cell(1, 1).contains(x, y)) return 6;                    // tempo
    for (int i = 0; i < 6; ++i)
        if (shape_cell(i % 2, 2 + i / 2).contains(x, y)) return i;
    return -1;
}

void GenerateMode::set_shape_slider(int index, int x) {
    if (index == 6) {
        st_.tempo = 40 + (int)(slider_value_at(shape_cell(1, 1), x) * 200.0f + 0.5f);
    } else {
        float* fields[6] = {&st_.gen_density, &st_.gen_range, &st_.gen_complexity,
                            &st_.gen_notelen, &st_.gen_repeat, &st_.gen_chaos};
        *fields[index] = slider_value_at(shape_cell(index % 2, 2 + index / 2), x);
        if (index != 5) regenerate();     // chaos only affects mutation
    }
    settings_changed_ = true;
    dirty_ = true;
}

void GenerateMode::overlay_down(int x, int y, double now) {
    if (overlay_ == kShape) {
        const int rh = body_.h / 5;
        const Rect strat = make_rect(body_.x, body_.y, body_.w, rh);
        int i = grid_hit(strat, kNumStrategies, 1, x, y);
        if (i >= 0) {
            push_undo();
            st_.gen_strategy = i;
            settings_changed_ = true;
            regenerate();
            return;
        }
        i = grid_hit(shape_cell(0, 1), 3, 1, x, y);
        if (i >= 0) {
            push_undo();
            st_.gen_length = kLengths[i];
            settings_changed_ = true;
            regenerate();
            return;
        }
        i = shape_slider_hit(x, y);
        if (i >= 0) {
            if (i < 5) push_undo();       // one undo step per gesture, not per pixel
            slider_owner_ = i;
            set_shape_slider(i, x);
        }
    } else if (overlay_ == kSave) {
        const Rect slots = make_rect(body_.x, body_.y + 18, body_.w, 130);
        const int i = grid_hit(slots, 4, 2, x, y);
        if (i >= 0) {
            slot_owner_ = i;
            press_start_ = now;
            press_done_ = false;
            return;
        }
        const Rect buttons = make_rect(body_.x, body_.y + 152, body_.w, body_.h - 152);
        const int b = grid_hit(buttons, 2, 1, x, y);
        if (b == 0) export_midi(now);
        else if (b == 1) overlay_ = kNone;
    }
    dirty_ = true;
}

void GenerateMode::touch(const InputEvent& e, double now) {
    if (e.type == InputEvent::TouchMove) {
        if (slider_owner_ >= 0) set_shape_slider(slider_owner_, e.x);
        return;
    }
    if (e.type == InputEvent::TouchUp) {
        slider_owner_ = -1;
        if (slot_owner_ >= 0 && !press_done_) {
            // a tap loads the slot
            push_undo();
            if (phrase_load(dir_, slot_owner_, &cur_, &st_)) {
                settings_changed_ = true;
                phrase_dirty_ = true;
                touch_.settings_replaced();   // key, scale and range came with it
                char msg[40];
                snprintf(msg, sizeof(msg), "PHRASE %d LOADED", slot_owner_ + 1);
                header_.notice(msg, now);
                overlay_ = kNone;
            } else {
                --nundo_;
                header_.notice("THAT SLOT IS EMPTY: HOLD TO SAVE", now);
            }
            dirty_ = true;
        }
        slot_owner_ = -1;
        return;
    }
    if (e.type != InputEvent::TouchDown) return;

    for (int i = 0; i < kStripButtons; ++i) {
        if (strip_[i].contains(e.x, e.y)) { strip_action(i, now); return; }
    }
    if (e.y >= strip_[0].y - 2 || e.y <= HeaderBar::kHeight) return;
    if (overlay_ != kNone) { overlay_down(e.x, e.y, now); return; }
    // tapping the grid moves the whole phrase up or down one scale step
    if (roll_.contains(e.x, e.y)) transpose(e.y < roll_.y + roll_.h / 2 ? 1 : -1);
}

void GenerateMode::key(int code, bool shift, double now) {
    switch (code) {
        case KEY_SPACE: set_playing(!seq_.playing()); break;
        case KEY_N: new_phrase(now); break;
        case KEY_M: mutate(now); break;
        case KEY_U: undo(now); break;
        case KEY_V: strip_action(kBtnEvolve, now); break;
        case KEY_T: transpose(shift ? -1 : 1); break;
        case KEY_S: open_overlay(kShape); break;
        case KEY_W: open_overlay(kSave); break;
        case KEY_BACKSPACE:
        case KEY_ENTER:
            if (overlay_ != kNone) { overlay_ = kNone; dirty_ = true; }
            else if (code == KEY_BACKSPACE) undo(now);
            break;
        // Musical controls shared with TOUCH mode: key, octave, scale, volume,
        // effects, engine and sound presets all act on a playing phrase.
        case KEY_LEFT: case KEY_RIGHT: case KEY_UP: case KEY_DOWN: case KEY_COMMA: case KEY_DOT:
        case KEY_MINUS: case KEY_EQUAL: case KEY_KPMINUS: case KEY_KPPLUS: case KEY_F: case KEY_E:
        case KEY_1: case KEY_2: case KEY_3: case KEY_4: case KEY_5: case KEY_6: case KEY_7: case KEY_8:
            touch_.key(code, shift, now);
            dirty_ = true;
            break;
        default: break;
    }
}

void GenerateMode::tick(double now) {
    if (slot_owner_ >= 0 && !press_done_ && now - press_start_ >= kLongPress) {
        press_done_ = true;
        const bool ok = phrase_save(dir_, slot_owner_, cur_, st_);
        char msg[40];
        snprintf(msg, sizeof(msg), ok ? "SAVED AS PHRASE %d" : "COULD NOT SAVE PHRASE %d", slot_owner_ + 1);
        header_.notice(msg, now, !ok);
        dirty_ = true;
    }
    // EVOLVE: every second pass through the loop, change it a little
    const unsigned loops = seq_.loops();
    if (loops != seen_loops_) {
        if (st_.gen_evolve && seq_.playing() && (loops & 1) == 0) mutate(now);
        seen_loops_ = loops;
    }
    const int step = seq_.step();
    if (overlay_ == kNone && step != shown_step_) dirty_ = true;   // the playhead moved
}

void GenerateMode::update_header() {
    char big[32], small[24];
    snprintf(big, sizeof(big), "%s %s", pitch_class_name(st_.root), kScales[st_.scale].short_name);
    snprintf(small, sizeof(small), "%d BPM", st_.tempo);
    header_.set_mode("GENERATE");
    header_.set_summary(big, small);
    header_.set_fx(st_.fx_on != 0);
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

void GenerateMode::draw_strip(Surface& s) {
    fill_rect(s, 0, strip_[0].y - 2, w_, h_ - (strip_[0].y - 2), pal::bg);
    char value[16];
    for (int i = 0; i < kStripButtons; ++i) {
        bool active = false;
        switch (i) {
            case kBtnPlay: snprintf(value, sizeof(value), "%s", seq_.playing() ? "STOP" : "START"); active = seq_.playing(); break;
            case kBtnNew: snprintf(value, sizeof(value), "PHRASE"); break;
            case kBtnMutate: snprintf(value, sizeof(value), "CHANGE"); break;
            case kBtnUndo: snprintf(value, sizeof(value), "%d", nundo_); break;
            case kBtnEvolve: snprintf(value, sizeof(value), "%s", st_.gen_evolve ? "ON" : "OFF"); active = st_.gen_evolve != 0; break;
            case kBtnShape: snprintf(value, sizeof(value), "%s", kStrategyNames[st_.gen_strategy]); active = overlay_ == kShape; break;
            case kBtnSave: snprintf(value, sizeof(value), "..."); active = overlay_ == kSave; break;
            case kBtnMode: snprintf(value, sizeof(value), "CAPTURE"); break;
        }
        draw_button(s, strip_[i], kStripLabels[i], value, active);
    }
}

void GenerateMode::draw_roll(Surface& s) {
    const Scale& sc = kScales[st_.scale];
    const int span = sc.count * st_.span;             // highest scale index
    const int rows = span + 1;
    const int n = cur_.length;
    const int step = seq_.step();
    shown_step_ = step;
    char buf[64];

    // rows: one per scale step, roots shaded and named
    for (int d = 0; d <= span; ++d) {
        const int y0 = roll_.y + roll_.h - (d + 1) * roll_.h / rows;
        const int y1 = roll_.y + roll_.h - d * roll_.h / rows;
        const bool root = d % sc.count == 0;
        fill_rect(s, roll_.x, y0, roll_.w, y1 - y0, root ? pal::panel : pal::bg);
        if (root) {
            midi_note_name(low_midi() + scale_index_to_semitones(sc, d), buf, sizeof(buf));
            draw_text(s, font_small, body_.x, y0 + (y1 - y0) / 2 - 6, buf, pal::amber_dim);
        }
    }
    // columns: sixteenths, with beats and bars marked
    for (int i = 0; i <= n; ++i) {
        const int x = roll_.x + roll_.w * i / n;
        vline(s, x < roll_.x + roll_.w ? x : roll_.x + roll_.w - 1, roll_.y, roll_.h,
              i % 16 == 0 ? pal::amber_dim : (i % 4 == 0 ? pal::grid_hi : pal::grid));
    }
    if (step >= 0 && step < n) {
        const int x0 = roll_.x + roll_.w * step / n, x1 = roll_.x + roll_.w * (step + 1) / n;
        fill_rect(s, x0 + 1, roll_.y, x1 - x0 - 1, roll_.h, 0x2a2010);
    }
    // notes
    for (int i = 0; i < n; ++i) {
        const Step& st = cur_.steps[i];
        if (!st.len) continue;
        const int d = st.degree > span ? span : (st.degree < 0 ? 0 : st.degree);
        const int x0 = roll_.x + roll_.w * i / n, x1 = roll_.x + roll_.w * (i + st.len) / n;
        const int y0 = roll_.y + roll_.h - (d + 1) * roll_.h / rows;
        int hh = roll_.h / rows - 1;
        if (hh < 3) hh = 3;
        const bool sounding = step >= i && step < i + st.len;
        fill_rect(s, x0 + 2, y0 + 1, x1 - x0 - 3, hh, sounding ? pal::text : pal::amber);
    }
    frame_rect(s, roll_.x - 1, roll_.y - 1, roll_.w + 2, roll_.h + 2, seq_.playing() ? pal::amber : pal::amber_dim);

    // what made this phrase
    snprintf(buf, sizeof(buf), "%s   %d STEPS   %d NOTES   SEED %u%s", kStrategyNames[cur_.strategy], n,
             phrase_note_count(cur_), (unsigned)cur_.seed, mutations_ ? "  (CHANGED)" : "");
    draw_text(s, font_small, body_.x, body_.y + body_.h - 20, buf, pal::text);
    draw_text_right(s, font_small, body_.x + body_.w, body_.y + body_.h - 20, "TAP GRID: UP / DOWN A STEP", pal::text_dim);
}

void GenerateMode::draw_overlay(Surface& s) {
    char buf[48];
    frame_rect(s, body_.x - 1, body_.y - 1, body_.w + 2, body_.h + 2, pal::amber_dim);
    if (overlay_ == kShape) {
        const int rh = body_.h / 5;
        const Rect strat = make_rect(body_.x, body_.y, body_.w, rh);
        for (int i = 0; i < kNumStrategies; ++i)
            draw_choice(s, grid_cell(strat, kNumStrategies, 1, i, 1), kStrategyNames[i], NULL, i == st_.gen_strategy);
        for (int i = 0; i < 3; ++i) {
            snprintf(buf, sizeof(buf), "%d", kLengths[i]);
            draw_choice(s, grid_cell(shape_cell(0, 1), 3, 1, i, 1), buf, "STEPS", st_.gen_length == kLengths[i]);
        }
        snprintf(buf, sizeof(buf), "%d BPM", st_.tempo);
        draw_slider(s, shape_cell(1, 1), "TEMPO", buf, (float)(st_.tempo - 40) / 200.0f);
        const float values[6] = {st_.gen_density, st_.gen_range, st_.gen_complexity,
                                 st_.gen_notelen, st_.gen_repeat, st_.gen_chaos};
        for (int i = 0; i < 6; ++i) {
            snprintf(buf, sizeof(buf), "%.0f%%", values[i] * 100.0f);
            draw_slider(s, shape_cell(i % 2, 2 + i / 2), kShapeLabels[i], buf, values[i]);
        }
    } else if (overlay_ == kSave) {
        draw_text(s, font_small, body_.x + 4, body_.y + 3, "PHRASES  -  TAP TO LOAD, HOLD TO SAVE THIS ONE", pal::amber);
        const Rect slots = make_rect(body_.x, body_.y + 18, body_.w, 130);
        for (int i = 0; i < kNumPhraseSlots; ++i) {
            snprintf(buf, sizeof(buf), "%d", i + 1);
            draw_choice(s, grid_cell(slots, 4, 2, i, 2), buf, phrase_slot_exists(dir_, i) ? "SAVED" : "EMPTY", false);
        }
        const Rect buttons = make_rect(body_.x, body_.y + 152, body_.w, body_.h - 152);
        draw_choice(s, grid_cell(buttons, 2, 1, 0, 2), "EXPORT AS MIDI FILE", NULL, false);
        draw_choice(s, grid_cell(buttons, 2, 1, 1, 2), "CLOSE", NULL, false);
    }
}

void GenerateMode::draw(Surface& s) {
    const int top = HeaderBar::kHeight + 1;
    fill_rect(s, 0, top, w_, strip_[0].y - 2 - top, pal::bg);
    if (overlay_ == kNone) draw_roll(s);
    else { shown_step_ = seq_.step(); draw_overlay(s); }
    draw_strip(s);
    dirty_ = false;
}

}  // namespace fr

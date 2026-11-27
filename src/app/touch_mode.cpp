#include "app/touch_mode.h"

#include <linux/input.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio/fx.h"
#include "core/scale.h"
#include "core/util.h"
#include "ui/scope_view.h"

namespace fr {

namespace {

const int kHeaderH = 20;
const int kStripH = 42;
const int kEngineRowH = 46;          // engine selector at the top of the SOUND panel
const double kLongPress = 0.7;       // seconds to hold a preset slot to save
const double kSaveDelay = 5.0;       // settle time before settings are written
const Color kColumnTint = 0x3a2a08;
const Color kOffScaleLine = 0x1a160e;

enum { kBtnKey, kBtnScale, kBtnRange, kBtnY, kBtnHold, kBtnSound, kBtnFx, kBtnPreset };
const char* const kStripLabels[TouchMode::kStripButtons] = {"KEY", "SCALE", "RANGE", "Y AXIS",
                                                             "HOLD", "SOUND", "FX", "PRESET"};

void format_time(float seconds, char* out, size_t len) {
    if (seconds < 1.0f) snprintf(out, len, "%.0f ms", seconds * 1000.0f);
    else snprintf(out, len, "%.2f s", seconds);
}

int wrap(int v, int n) { return ((v % n) + n) % n; }

// CATMAP's iterate as the effect last published it (-1: none since its last
// reset), for the TWIST readout; poll_scope() keeps it current
int catmap_iterate_seen = -1;

}  // namespace

void apply_settings(const Settings& st, Synth& synth) {
    const int e = clampv(st.engine, 0, (int)kNumEngines - 1);
    synth.set(P_VOLUME, st.volume);
    synth.set(P_ENGINE, (float)e);
    synth.set(P_ENGINE_A, st.eng[e][0]);
    synth.set(P_ENGINE_B, st.eng[e][1]);
    synth.set(P_ENGINE_C, st.eng[e][2]);
    synth.set(P_ATTACK, st.attack);
    synth.set(P_RELEASE, st.release);
    synth.set(P_GLIDE, st.glide);
    synth.set(P_FX_ON, st.fx_on ? 1.0f : 0.0f);
    synth.set(P_CUTOFF, st.cutoff);
    synth.set(P_RESO, st.reso);
    synth.set(P_DRIVE, st.drive);
    synth.set(P_DELAY_TIME, st.delay_time);
    synth.set(P_DELAY_FB, st.delay_fb);
    synth.set(P_DELAY_MIX, st.delay_mix);
    synth.set(P_CHORUS, st.chorus);
    synth.set(P_REVERB, st.reverb);
    synth.set(P_FX1, st.fx1);
    synth.set(P_FX1_AUX, st.fx1_aux);
    synth.set(P_FX2, st.fx2);
    synth.set(P_FX2_AUX, st.fx2_aux);
    synth.set(P_FX3, st.fx3);
    synth.set(P_FX3_AUX, st.fx3_aux);
    synth.set(P_FX4, st.fx4);
    synth.set(P_FX4_AUX, st.fx4_aux);
    synth.set(P_FX5, st.fx5);
    synth.set(P_FX5_AUX, st.fx5_aux);
}

TouchMode::TouchMode(Settings& st, HeaderBar& header, int screen_w, int screen_h)
    : st_(st), header_(header), w_(screen_w), h_(screen_h), cache_valid_(false), overlay_(kNone), owner_(kOwnNone),
      owner_index_(0), press_start_(0), press_done_(false), touching_pad_(false), have_pos_(false),
      tx_(0), ty_(0), fx_(0.0f), fy_(0.0f), gate_(false), pitch_(60.0f), col_(0), ncols_(0),
      note_(60), note_id_(0), last_preset_(-1), scope_seq_(0), fx_focus_(kFxPage3First), scope_live_(false),
      dirty_all_(true), dirty_body_(true),
      dirty_strip_(true), settings_dirty_(false), settings_changed_at_(0), quit_(false) {
    const int strip_y = h_ - kStripH - 1;
    // 474 x 203 on the 480 x 272 screen: the engines draw their pictures for
    // that shape (kPadWidth, kPadHeight in audio/engine.h), so keep them equal
    pad_ = make_rect(3, kHeaderH + 3, w_ - 6, strip_y - (kHeaderH + 3) - 3);
    for (int i = 0; i < kStripButtons; ++i) {
        const int x0 = 2 + (w_ - 4) * i / kStripButtons, x1 = 2 + (w_ - 4) * (i + 1) / kStripButtons;
        strip_[i] = make_rect(x0, strip_y, x1 - x0 - 1, kStripH);
    }
    cache_.w = w_;
    cache_.h = h_;
    cache_.px = (uint32_t*)calloc((size_t)w_ * h_, sizeof(uint32_t));
    cache_.reset_dirty();
    memset(&scope_, 0, sizeof(scope_));
    memset(fx_scope_, 0, sizeof(fx_scope_));
    for (int k = 0; k < kNumFxSlots; ++k) fx_seq_[k] = 0;
    for (int k = 0; k < kNumFxSlots; ++k) {
        snprintf(fx_labels_[2 * k], sizeof(fx_labels_[0]), "%s  %s", kEffectInfo[k].name, kEffectInfo[k].amount_name);
        snprintf(fx_labels_[2 * k + 1], sizeof(fx_labels_[0]), "%s  %s", kEffectInfo[k].name, kEffectInfo[k].aux_name);
    }
    fy_ = *y_target_field(&st_, st_.y_target);
    compute_pitch();
}

void TouchMode::poll_scope(const Synth& synth) {
    // the TWIST readout names the iterate CATMAP plays: redraw when it changes
    const int ck = synth.catmap_iterate();
    if (ck != catmap_iterate_seen) {
        catmap_iterate_seen = ck;
        if (overlay_ == kFx3) dirty_body_ = true;
    }
    if (overlay_ == kFx2 || overlay_ == kFx3) {
        // page 2 shows both of its effects; page 3 the one touched last
        const int first = overlay_ == kFx2 ? 0 : fx_focus_, last = overlay_ == kFx2 ? kFxPage3First - 1 : fx_focus_;
        for (int k = first; k <= last; ++k) {
            const unsigned seq = synth.read_fx_scope(k, &fx_scope_[k]);
            if (seq && seq != fx_seq_[k]) { fx_seq_[k] = seq; dirty_body_ = true; }
        }
    }
    if (!synth.awake()) {
        if (scope_live_) { scope_live_ = false; dirty_body_ = true; }   // clear the last picture
        return;
    }
    const unsigned seq = synth.read_scope(&scope_);
    if (seq && seq != scope_seq_) {
        scope_seq_ = seq;
        scope_live_ = true;
        if (overlay_ == kNone) dirty_body_ = true;
    }
}

TouchMode::~TouchMode() { free(cache_.px); }

// ---------------------------------------------------------------------------
// Musical mapping
// ---------------------------------------------------------------------------

void TouchMode::compute_pitch() {
    const Scale& sc = kScales[st_.scale];
    const int low = 12 * (st_.octave + 1) + st_.root;
    if (st_.pitch_mode == kPitchFree) {
        ncols_ = 0;
        col_ = 0;
        pitch_ = (float)low + fx_ * 12.0f * (float)st_.span;
    } else {
        const int per_octave = st_.pitch_mode == kPitchScale ? sc.count : 12;
        ncols_ = per_octave * st_.span + 1;  // +1: the root on top
        col_ = clampv((int)(fx_ * (float)ncols_), 0, ncols_ - 1);
        const int semis = st_.pitch_mode == kPitchScale ? scale_index_to_semitones(sc, col_) : col_;
        pitch_ = (float)(low + semis);
    }
    note_ = (int)lrintf(pitch_);
}

void TouchMode::update_synth(Synth& synth, bool own_voice) const {
    apply_settings(st_, synth);
    if (!own_voice) return;
    // Only steer the pitch while the pad holds a note: a note still releasing
    // (the last one of a phrase that just stopped) keeps its own pitch.
    if (gate_) synth.set(P_PITCH, pitch_);
    synth.set(P_NOTE_ID, (float)(note_id_ & 0xffff));
    synth.set(P_GATE, gate_ ? 1.0f : 0.0f);
}

// ---------------------------------------------------------------------------
// State changes
// ---------------------------------------------------------------------------

void TouchMode::changed(bool rebuild_pad) {
    settings_dirty_ = true;
    settings_changed_at_ = now_seconds();
    if (rebuild_pad) cache_valid_ = false;
    compute_pitch();
    dirty_body_ = dirty_strip_ = true;
}

void TouchMode::notice(const char* text, double now) {
    header_.notice(text, now);
}

bool TouchMode::save_due(double now) {
    if (!settings_dirty_ || touching_pad_ || owner_ != kOwnNone) return false;
    if (now - settings_changed_at_ < kSaveDelay) return false;
    settings_dirty_ = false;
    return true;
}

void TouchMode::settings_replaced() {
    fy_ = *y_target_field(&st_, st_.y_target);
    ++note_id_;
    changed(true);
}

void TouchMode::mark_settings_changed() {
    settings_dirty_ = true;
    settings_changed_at_ = now_seconds();
}

void TouchMode::close_overlay() {
    overlay_ = kNone;
    dirty_body_ = dirty_strip_ = true;
}

void TouchMode::open_overlay(Overlay o) {
    overlay_ = overlay_ == o ? kNone : o;
    if (overlay_ != kNone && st_.hold == kHoldOff) gate_ = false;
    dirty_body_ = dirty_strip_ = true;
}

void TouchMode::set_engine(int engine) {
    st_.engine = wrap(engine, kNumEngines);
    fy_ = *y_target_field(&st_, st_.y_target);
    ++note_id_;
    changed(true);
}

void TouchMode::load_preset(int slot, double now) {
    char msg[48];
    bool factory = false;
    if (preset_load(slot, &st_, &factory)) {
        last_preset_ = slot;
        if (st_.hold == kHoldOff) gate_ = false;
        fy_ = *y_target_field(&st_, st_.y_target);
        ++note_id_;
        changed(true);
        if (factory) snprintf(msg, sizeof(msg), "PRESET %d: %s", slot + 1, factory_preset_name(slot));
        else snprintf(msg, sizeof(msg), "PRESET %d LOADED", slot + 1);
    } else {
        snprintf(msg, sizeof(msg), "PRESET %d UNREADABLE", slot + 1);
    }
    notice(msg, now);
}

void TouchMode::save_preset(int slot, double now) {
    char msg[48];
    if (preset_save(slot, st_)) {
        last_preset_ = slot;
        snprintf(msg, sizeof(msg), "SAVED AS PRESET %d", slot + 1);
    } else {
        snprintf(msg, sizeof(msg), "COULD NOT SAVE PRESET %d", slot + 1);
    }
    notice(msg, now);
    dirty_body_ = dirty_strip_ = true;
}

// ---------------------------------------------------------------------------
// Touch
// ---------------------------------------------------------------------------

void TouchMode::pad_touch(int x, int y, bool is_down) {
    const int old_col = col_;
    tx_ = clampv(x, pad_.x, pad_.x + pad_.w - 1);
    ty_ = clampv(y, pad_.y, pad_.y + pad_.h - 1);
    fx_ = (float)(tx_ - pad_.x) / (float)(pad_.w - 1);
    fy_ = 1.0f - (float)(ty_ - pad_.y) / (float)(pad_.h - 1);
    touching_pad_ = true;
    have_pos_ = true;
    gate_ = true;
    // The pad's Y axis is a live control for the chosen parameter.  It is a
    // performance gesture, so it does not schedule a settings write by itself.
    *y_target_field(&st_, st_.y_target) = fy_;
    compute_pitch();
    // A fresh touch, or stepping to another note, counts as a new note.
    if (is_down || (ncols_ > 0 && col_ != old_col)) ++note_id_;
    dirty_body_ = true;
}

void TouchMode::pad_release() {
    touching_pad_ = false;
    if (st_.hold == kHoldOff) gate_ = false;
    dirty_body_ = true;
}

void TouchMode::strip_action(int index) {
    switch (index) {
        case kBtnKey: open_overlay(kKey); break;
        case kBtnScale: open_overlay(kScale); break;
        case kBtnRange: open_overlay(kRange); break;
        case kBtnY: open_overlay(kYAxis); break;
        case kBtnSound: open_overlay(kSound); break;
        case kBtnFx: open_overlay(kFx); break;
        case kBtnPreset: open_overlay(kPreset); break;
        case kBtnHold:
            st_.hold = (st_.hold + 1) % kNumHoldModes;
            if (st_.hold == kHoldOff) gate_ = touching_pad_;
            if (st_.hold == kHoldDrone) { gate_ = true; ++note_id_; }   // a drone starts at once
            changed(false);
            break;
    }
}

Rect TouchMode::overlay_grid() const {
    return make_rect(pad_.x + 2, pad_.y + 18, pad_.w - 4, pad_.h - 20);
}

Rect TouchMode::fx_bottom(int index) const {
    const Rect a = panel_cell(0, 4), b = panel_cell(1, 4);
    const int x0 = a.x, w = b.x + b.w - a.x;
    return make_rect(x0 + w * index / 3, a.y, w / 3 - 2, a.h);
}

Rect TouchMode::panel_cell(int col, int row) const {
    const int top = overlay_ == kSound ? pad_.y + kEngineRowH : pad_.y;
    const int rows = overlay_ == kSound ? 4 : 5;
    const int row_h = (pad_.y + pad_.h - top) / rows;
    return make_rect(pad_.x + col * (pad_.w / 2) + 1, top + row * row_h + 1, pad_.w / 2 - 2, row_h - 2);
}

int TouchMode::sliders(SliderRef* out) {
    int n = 0;
#define SLIDER(col, row, text, ptr, k) \
    do { out[n].r = panel_cell(col, row); out[n].label = text; out[n].value = ptr; out[n].kind = k; ++n; } while (0)
    if (overlay_ == kSound) {
        const EngineInfo& info = kEngineInfo[st_.engine];
        float* e = st_.eng[st_.engine];
        for (int p = 0; p < kEngineParams; ++p)
            SLIDER(0, p, info.param[p], &e[p], engine_param_centred(st_.engine, p) ? kCentred : kPercent);
        SLIDER(0, 3, "VOLUME", &st_.volume, kPercent);
        SLIDER(1, 0, "ATTACK", &st_.attack, kAttack);
        SLIDER(1, 1, "RELEASE", &st_.release, kRelease);
        SLIDER(1, 2, "GLIDE", &st_.glide, kGlide);
    } else if (overlay_ == kFx) {
        SLIDER(0, 0, "DRIVE", &st_.drive, kPercent);
        SLIDER(0, 1, "FILTER CUTOFF", &st_.cutoff, kCutoff);
        SLIDER(0, 2, "RESONANCE", &st_.reso, kPercent);
        SLIDER(0, 3, "CHORUS", &st_.chorus, kPercent);
        SLIDER(1, 0, "DELAY TIME", &st_.delay_time, kDelayTime);
        SLIDER(1, 1, "DELAY FEEDBACK", &st_.delay_fb, kPercent);
        SLIDER(1, 2, "DELAY MIX", &st_.delay_mix, kPercent);
        SLIDER(1, 3, "REVERB", &st_.reverb, kPercent);
    } else if (overlay_ == kFx2) {
        SLIDER(0, 0, fx_labels_[0], &st_.fx1, kPercent);
        SLIDER(1, 0, fx_labels_[1], &st_.fx1_aux, kPercent);
        SLIDER(0, 1, fx_labels_[2], &st_.fx2, kPercent);
        SLIDER(1, 1, fx_labels_[3], &st_.fx2_aux, kPercent);
    } else if (overlay_ == kFx3) {
        // one row per effect: slider 2k is the amount and 2k+1 the aux of slot kFxPage3First + k
        SLIDER(0, 0, fx_labels_[4], &st_.fx3, kPercent);
        SLIDER(1, 0, fx_labels_[5], &st_.fx3_aux, kCatMap);
        SLIDER(0, 1, fx_labels_[6], &st_.fx4, kPercent);
        SLIDER(1, 1, fx_labels_[7], &st_.fx4_aux, kCentred);   // ZENO's RUSH: the middle holds still
        SLIDER(0, 2, fx_labels_[8], &st_.fx5, kPercent);
        SLIDER(1, 2, fx_labels_[9], &st_.fx5_aux, kBuffer);
    }
#undef SLIDER
    return n;
}

void TouchMode::slider_set(int index, int x) {
    SliderRef refs[kMaxSliders];
    const int n = sliders(refs);
    if (index < 0 || index >= n) return;
    *refs[index].value = slider_value_at(refs[index].r, x);
    if (overlay_ == kFx3 && fx_focus_ != kFxPage3First + index / 2) {
        fx_focus_ = kFxPage3First + index / 2;   // show the picture of the effect being played with
        fx_seq_[fx_focus_] = 0;
    }
    fy_ = *y_target_field(&st_, st_.y_target);  // in case this slider is the pad's Y target
    settings_dirty_ = true;
    settings_changed_at_ = now_seconds();
    dirty_body_ = true;
}

void TouchMode::overlay_down(int x, int y, double now) {
    owner_ = kOwnIgnore;
    const Rect g = overlay_grid();
    switch (overlay_) {
        case kKey: {
            const int i = grid_hit(g, 6, 2, x, y);
            if (i >= 0) { st_.root = i; overlay_ = kNone; changed(true); }
            break;
        }
        case kScale: {
            const int i = grid_hit(g, 5, 3, x, y);
            if (i >= 0 && i < kNumScales) { st_.scale = i; overlay_ = kNone; changed(true); }
            break;
        }
        case kYAxis: {
            const int i = grid_hit(g, 5, (kNumYTargets + 4) / 5, x, y);
            if (i >= 0 && i < kNumYTargets) {
                st_.y_target = i;
                fy_ = *y_target_field(&st_, i);
                overlay_ = kNone;
                changed(true);
            }
            break;
        }
        case kRange: {
            const int row_h = pad_.h / 3;
            for (int row = 0; row < 3; ++row) {
                const Rect r = make_rect(pad_.x + 2, pad_.y + row * row_h + 15, pad_.w - 4, row_h - 17);
                const int cols = row == 0 ? 3 : (row == 1 ? 6 : 4);
                const int i = grid_hit(r, cols, 1, x, y);
                if (i < 0) continue;
                if (row == 0) st_.pitch_mode = kPitchScale - i;   // shown as SCALE, CHROMATIC, FREE
                else if (row == 1) st_.octave = i + 1;
                else st_.span = i + 1;
                changed(true);
            }
            break;
        }
        case kSound:
        case kFx:
        case kFx2:
        case kFx3: {
            SliderRef refs[kMaxSliders];
            const int n = sliders(refs);
            for (int i = 0; i < n; ++i) {
                if (refs[i].r.contains(x, y)) {
                    owner_ = kOwnSlider;
                    owner_index_ = i;
                    slider_set(i, x);
                    return;
                }
            }
            if (overlay_ == kSound) {
                const Rect row = make_rect(pad_.x + 1, pad_.y + 1, pad_.w - 2, kEngineRowH - 3);
                if (row.contains(x, y)) { overlay_ = kEngine; dirty_body_ = dirty_strip_ = true; }
                else if (panel_cell(1, 3).contains(x, y)) close_overlay();
            } else {
                if (fx_bottom(0).contains(x, y)) { st_.fx_on = !st_.fx_on; changed(false); }
                else if (fx_bottom(1).contains(x, y)) {
                    // MORE FX > steps through the three pages
                    overlay_ = overlay_ == kFx ? kFx2 : (overlay_ == kFx2 ? kFx3 : kFx);
                    dirty_body_ = dirty_strip_ = true;
                }
                else if (fx_bottom(2).contains(x, y)) close_overlay();
            }
            break;
        }
        case kEngine: {
            const int cols = kNumEngines <= 9 ? 3 : 4;
            const int rows = (kNumEngines + cols - 1) / cols;
            const int i = grid_hit(g, cols, rows, x, y);
            if (i >= 0 && i < kNumEngines) { set_engine(i); overlay_ = kSound; dirty_body_ = dirty_strip_ = true; }
            break;
        }
        case kPreset: {
            const int i = grid_hit(g, 4, kNumPresets / 4, x, y);
            if (i >= 0 && i < kNumPresets) {
                owner_ = kOwnPreset;
                owner_index_ = i;
                press_start_ = now;
                press_done_ = false;
            }
            break;
        }
        case kHelp:
            close_overlay();
            break;
        default:
            break;
    }
}

void TouchMode::touch(const InputEvent& e, double now) {
    switch (e.type) {
        case InputEvent::TouchDown: {
            owner_ = kOwnIgnore;
            for (int i = 0; i < kStripButtons; ++i) {
                if (strip_[i].contains(e.x, e.y)) { strip_action(i); return; }
            }
            if (e.y >= strip_[0].y - 2) return;       // gap above the strip
            if (e.y <= kHeaderH) return;              // the title bar belongs to the app
            if (overlay_ != kNone) { overlay_down(e.x, e.y, now); return; }
            owner_ = kOwnPad;
            pad_touch(e.x, e.y, true);
            break;
        }
        case InputEvent::TouchMove:
            if (owner_ == kOwnPad) pad_touch(e.x, e.y, false);
            else if (owner_ == kOwnSlider) slider_set(owner_index_, e.x);
            break;
        case InputEvent::TouchUp:
            if (owner_ == kOwnPad) pad_release();
            else if (owner_ == kOwnPreset && !press_done_) load_preset(owner_index_, now);
            owner_ = kOwnNone;
            break;
        default:
            break;
    }
}

void TouchMode::cancel_touch(const InputEvent& up, double now) {
    (void)up; (void)now;
    if (owner_ == kOwnPad) pad_release();   // a held note ends as if the finger lifted
    owner_ = kOwnNone;                      // a preset being pressed is neither loaded nor saved
}

void TouchMode::tick(double now) {
    if (owner_ == kOwnPreset && !press_done_ && now - press_start_ >= kLongPress) {
        press_done_ = true;
        save_preset(owner_index_, now);
    }
}

void TouchMode::update_header() {
    char big[32], small[24], lo[8], hi[8];
    const int low = 12 * (st_.octave + 1) + st_.root;
    midi_note_name(low, lo, sizeof(lo));
    midi_note_name(low + 12 * st_.span, hi, sizeof(hi));
    snprintf(big, sizeof(big), "%s %s", pitch_class_name(st_.root),
             st_.pitch_mode == kPitchScale ? kScales[st_.scale].short_name : pitch_mode_name(st_.pitch_mode));
    snprintf(small, sizeof(small), "%s-%s", lo, hi);
    header_.set_mode("TOUCH");
    header_.set_summary(big, small);
    header_.set_fx(st_.fx_on != 0);
}

// ---------------------------------------------------------------------------
// Keyboard
// ---------------------------------------------------------------------------

void TouchMode::key(int code, bool shift, double now) {
    if (code == KEY_ESC) { quit_ = true; return; }
    if (overlay_ == kHelp) { close_overlay(); return; }
    if (code >= KEY_1 && code <= KEY_8) {
        if (shift) save_preset(code - KEY_1, now);
        else load_preset(code - KEY_1, now);
        return;
    }
    switch (code) {
        case KEY_BACKSPACE:
        case KEY_ENTER:
            if (overlay_ != kNone) close_overlay();
            break;
        case KEY_LEFT:  st_.root = wrap(st_.root - 1, 12); changed(true); break;
        case KEY_RIGHT: st_.root = wrap(st_.root + 1, 12); changed(true); break;
        case KEY_UP:    st_.octave = clampv(st_.octave + 1, 1, 6); changed(true); break;
        case KEY_DOWN:  st_.octave = clampv(st_.octave - 1, 1, 6); changed(true); break;
        case KEY_COMMA: st_.scale = wrap(st_.scale - 1, kNumScales); changed(true); break;
        case KEY_DOT:   st_.scale = wrap(st_.scale + 1, kNumScales); changed(true); break;
        case KEY_P:
            st_.pitch_mode = (st_.pitch_mode + 1) % kNumPitchModes;
            changed(true);
            break;
        case KEY_H: strip_action(kBtnHold); break;
        case KEY_Y:
            st_.y_target = (st_.y_target + 1) % kNumYTargets;
            fy_ = *y_target_field(&st_, st_.y_target);
            changed(true);
            break;
        case KEY_E: set_engine(st_.engine + 1); break;
        case KEY_F: st_.fx_on = !st_.fx_on; changed(false); break;
        case KEY_SPACE: gate_ = false; dirty_body_ = true; break;
        case KEY_MINUS:
        case KEY_KPMINUS: st_.volume = clampv(st_.volume - 0.05f, 0.0f, 1.0f); changed(false); break;
        case KEY_EQUAL:
        case KEY_KPPLUS:  st_.volume = clampv(st_.volume + 0.05f, 0.0f, 1.0f); changed(false); break;
        case KEY_K: open_overlay(kKey); break;
        case KEY_S: open_overlay(kScale); break;
        case KEY_R: open_overlay(kRange); break;
        case KEY_O: open_overlay(kSound); break;
        case KEY_X: open_overlay(kFx); break;
        case KEY_M: open_overlay(kPreset); break;
        case KEY_SLASH: open_overlay(kHelp); break;
        default: break;
    }
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

void TouchMode::draw_strip(Surface& s) {
    fill_rect(s, 0, strip_[0].y - 2, w_, h_ - (strip_[0].y - 2), pal::bg);
    char value[16];
    for (int i = 0; i < kStripButtons; ++i) {
        bool active = false;
        switch (i) {
            case kBtnKey: snprintf(value, sizeof(value), "%s", pitch_class_name(st_.root)); active = overlay_ == kKey; break;
            case kBtnScale: snprintf(value, sizeof(value), "%s", kScales[st_.scale].short_name); active = overlay_ == kScale; break;
            case kBtnRange: snprintf(value, sizeof(value), "%d +%d", st_.octave, st_.span); active = overlay_ == kRange; break;
            case kBtnY: snprintf(value, sizeof(value), "%s", y_target_name(st_.y_target, st_.engine)); active = overlay_ == kYAxis; break;
            case kBtnHold: snprintf(value, sizeof(value), "%s", hold_mode_name(st_.hold)); active = st_.hold != kHoldOff; break;
            case kBtnSound: snprintf(value, sizeof(value), "%s", kEngineInfo[st_.engine].name); active = overlay_ == kSound; break;
            case kBtnFx: snprintf(value, sizeof(value), "%s", st_.fx_on ? "ON" : "OFF"); active = is_fx_page(overlay_); break;
            case kBtnPreset:
                if (last_preset_ >= 0) snprintf(value, sizeof(value), "%d", last_preset_ + 1);
                else snprintf(value, sizeof(value), "--");
                active = overlay_ == kPreset;
                break;
        }
        draw_button(s, strip_[i], kStripLabels[i], value, active);
    }
}

void TouchMode::build_pad_cache() {
    Surface& c = cache_;
    const Scale& sc = kScales[st_.scale];
    const int low = 12 * (st_.octave + 1) + st_.root;
    fill_rect(c, 0, kHeaderH + 1, w_, strip_[0].y - 2 - (kHeaderH + 1), pal::bg);
    char label[8];

    if (st_.pitch_mode == kPitchFree) {
        const int total = 12 * st_.span;
        for (int semi = 0; semi <= total; ++semi) {
            const int x = pad_.x + semi * (pad_.w - 1) / total;
            const bool root = semi % 12 == 0;
            vline(c, x, pad_.y, pad_.h, root ? pal::grid_hi : (scale_contains(sc, semi) ? pal::grid : kOffScaleLine));
            if (root) {
                midi_note_name(low + semi, label, sizeof(label));
                int lx = x + 3;
                if (lx + text_width(font_small, label) > pad_.x + pad_.w - 2)
                    lx = x - 3 - text_width(font_small, label);
                fill_rect(c, lx - 1, pad_.y + pad_.h - 14, text_width(font_small, label) + 2, 12, pal::bg);
                draw_text(c, font_small, lx, pad_.y + pad_.h - 14, label, pal::amber_dim);
            }
        }
    } else {
        const int n = ncols_;
        for (int col = 0; col < n; ++col) {
            const int x0 = pad_.x + pad_.w * col / n, x1 = pad_.x + pad_.w * (col + 1) / n;
            const int semis = st_.pitch_mode == kPitchScale ? scale_index_to_semitones(sc, col) : col;
            const bool root = semis % 12 == 0;
            if (root) fill_rect(c, x0, pad_.y, x1 - x0, pad_.h, pal::panel);
            if (col > 0) vline(c, x0, pad_.y, pad_.h, pal::grid);
            if (root) midi_note_name(low + semis, label, sizeof(label));
            else snprintf(label, sizeof(label), "%s", pitch_class_name(low + semis));
            if (root || x1 - x0 >= 16)
                draw_text(c, font_small, x0 + 3, pad_.y + pad_.h - 14, label, root ? pal::amber : pal::text_dim);
        }
    }
    for (int q = 1; q < 4; ++q) hline(c, pad_.x, pad_.y + pad_.h * q / 4, pad_.w, pal::grid);

    char ylabel[24];
    snprintf(ylabel, sizeof(ylabel), "^ %s", y_target_name(st_.y_target, st_.engine));
    fill_rect(c, pad_.x + 3, pad_.y + 3, text_width(font_small, ylabel) + 2, 12, pal::bg);
    draw_text(c, font_small, pad_.x + 4, pad_.y + 3, ylabel, pal::text_dim);
    cache_valid_ = true;
}

// The playing column's note name, highlighted.
void TouchMode::draw_active_label(Surface& s) {
    const int x0 = pad_.x + pad_.w * col_ / ncols_, x1 = pad_.x + pad_.w * (col_ + 1) / ncols_;
    char label[8];
    const int semis = st_.pitch_mode == kPitchScale
                          ? scale_index_to_semitones(kScales[st_.scale], col_) : col_;
    const int low = 12 * (st_.octave + 1) + st_.root;
    if (semis % 12 == 0) midi_note_name(low + semis, label, sizeof(label));
    else snprintf(label, sizeof(label), "%s", pitch_class_name(low + semis));
    if (semis % 12 == 0 || x1 - x0 >= 16)
        draw_text(s, font_small, x0 + 3, pad_.y + pad_.h - 14, label, pal::amber);
}

// Copy the pad's grid lines, the note names along the bottom and the Y-axis
// label back from the cached pad (over an engine picture's heat map).
void TouchMode::restore_pad_marks(Surface& s) {
    if (st_.pitch_mode == kPitchFree) {
        const int total = 12 * st_.span;
        for (int semi = 0; semi <= total; ++semi)
            blit(s, cache_, make_rect(pad_.x + semi * (pad_.w - 1) / total, pad_.y, 1, pad_.h));
    } else {
        for (int col = 1; col < ncols_; ++col)
            blit(s, cache_, make_rect(pad_.x + pad_.w * col / ncols_, pad_.y, 1, pad_.h));
    }
    for (int q = 1; q < 4; ++q) blit(s, cache_, make_rect(pad_.x, pad_.y + pad_.h * q / 4, pad_.w, 1));
    blit(s, cache_, make_rect(pad_.x, pad_.y + pad_.h - 15, pad_.w, 14));
    char ylabel[24];
    snprintf(ylabel, sizeof(ylabel), "^ %s", y_target_name(st_.y_target, st_.engine));
    blit(s, cache_, make_rect(pad_.x + 3, pad_.y + 3, text_width(font_small, ylabel) + 2, 12));
}

void TouchMode::draw_pad(Surface& s) {
    if (!cache_valid_) build_pad_cache();
    const int top = kHeaderH + 1;
    blit(s, cache_, make_rect(0, top, w_, strip_[0].y - 2 - top));

    if (gate_ && ncols_ > 0) {
        const int x0 = pad_.x + pad_.w * col_ / ncols_, x1 = pad_.x + pad_.w * (col_ + 1) / ncols_;
        fill_rect(s, x0 + 1, pad_.y, x1 - x0 - 1, pad_.h, kColumnTint);
        draw_active_label(s);   // the tint covered this column's label: put it back, highlighted
    }
    // the engine's living picture, under the crosshair and the readouts; its
    // heat map is opaque, so the grid lines, note names and Y label are put
    // back over it before the wave and the points are drawn
    if (scope_live_) {
        draw_scope_grid(s, pad_, scope_);
        restore_pad_marks(s);
        if (gate_ && ncols_ > 0) draw_active_label(s);
        draw_scope_marks(s, pad_, scope_);
    }
    if (have_pos_)
        draw_crosshair(s, tx_, ty_, pad_.x, pad_.y, pad_.w, pad_.h, touching_pad_ ? pal::amber : pal::amber_dim);
    if (gate_) {
        char name[8];
        midi_note_name(note_, name, sizeof(name));
        // keep the readout away from the finger
        const bool left = have_pos_ && tx_ > pad_.x + pad_.w / 2 && ty_ < pad_.y + pad_.h / 2;
        const Rect box = make_rect(left ? pad_.x + 4 : pad_.x + pad_.w - 72, pad_.y + 18, 68, 36);
        fill_rect(s, box.x, box.y, box.w, box.h, pal::bg);
        frame_rect(s, box.x, box.y, box.w, box.h, pal::amber_dim);
        draw_text_center(s, font_huge, box.x + box.w / 2, box.y + 2, name, pal::amber);
    }
    frame_rect(s, pad_.x - 1, pad_.y - 1, pad_.w + 2, pad_.h + 2, gate_ ? pal::amber : pal::amber_dim);
}

// One effect's name and description on the left half of a panel row, and its
// live picture on the right half.
void TouchMode::draw_fx_info(Surface& s, int k, int row) {
    if (k < 0 || k >= kNumFxSlots) return;
    const Rect c = panel_cell(0, row);
    draw_text(s, font_medium, c.x + 4, c.y + 2, kEffectInfo[k].name, pal::amber);
    // the description, wrapped onto two lines of the left half
    const char* d = kEffectInfo[k].description;
    const int name_w = text_width(font_medium, kEffectInfo[k].name) + 8;
    const int per_line1 = (c.w - 8 - name_w) / font_small.w, per_line2 = (c.w - 8) / font_small.w;
    char line1[64], line2[64];
    const int len = (int)strlen(d);
    int cut = len <= per_line1 ? len : per_line1;
    if (cut < len) while (cut > 0 && d[cut] != ' ') --cut;
    snprintf(line1, sizeof(line1), "%.*s", cut, d);
    snprintf(line2, sizeof(line2), "%.*s", per_line2, d[cut] == ' ' ? d + cut + 1 : d + cut);
    draw_text(s, font_small, c.x + 4 + name_w, c.y + 4, line1, pal::text);
    draw_text(s, font_small, c.x + 4, c.y + 20, line2, pal::text);
    const Rect pic = panel_cell(1, row);
    fill_rect(s, pic.x, pic.y, pic.w, pic.h, pal::bg);
    frame_rect(s, pic.x, pic.y, pic.w, pic.h, pal::grid_hi);
    // the effects draw for a 468 x 186 pad (the prototype's; the TOUCH pad is 474 x 203):
    // keep that shape, so that round pictures (RUIN's reel, SWARM's ring, XRUN's buffer) stay round
    int bh = pic.h - 2, bw = bh * 468 / 186;
    if (bw > pic.w - 2) { bw = pic.w - 2; bh = bw * 186 / 468; }
    if (fx_seq_[k])
        draw_scope(s, make_rect(pic.x + (pic.w - bw) / 2, pic.y + (pic.h - bh) / 2, bw, bh), fx_scope_[k], true);
}

void TouchMode::draw_overlay(Surface& s) {
    const int top = kHeaderH + 1;
    fill_rect(s, 0, top, w_, strip_[0].y - 2 - top, pal::bg);
    frame_rect(s, pad_.x - 1, pad_.y - 1, pad_.w + 2, pad_.h + 2, pal::amber_dim);
    const Rect g = overlay_grid();
    char buf[64];

    switch (overlay_) {
        case kKey:
            draw_text(s, font_small, pad_.x + 5, pad_.y + 3, "KEY (ROOT NOTE)", pal::amber);
            for (int i = 0; i < 12; ++i)
                draw_choice(s, grid_cell(g, 6, 2, i, 2), pitch_class_name(i), NULL, i == st_.root);
            break;
        case kScale:
            snprintf(buf, sizeof(buf), "SCALE: %s", kScales[st_.scale].name);
            draw_text(s, font_small, pad_.x + 5, pad_.y + 3, buf, pal::amber);
            for (int i = 0; i < kNumScales; ++i)
                draw_choice(s, grid_cell(g, 5, 3, i, 2), kScales[i].short_name, NULL, i == st_.scale);
            break;
        case kYAxis:
            draw_text(s, font_small, pad_.x + 5, pad_.y + 3, "UP/DOWN ON THE PAD CONTROLS", pal::amber);
            for (int i = 0; i < kNumYTargets; ++i)
                draw_choice(s, grid_cell(g, 5, (kNumYTargets + 4) / 5, i, 2), y_target_name(i, st_.engine),
                            i <= kYEngC ? kEngineInfo[st_.engine].name
                                        : (i >= kYFx1 + kFxPage3First ? "FX PAGE 3" : (i >= kYFx1 ? "FX PAGE 2" : NULL)),
                            i == st_.y_target);
            break;
        case kRange: {
            static const char* const row_labels[3] = {"PITCH  -  TAP RANGE AGAIN TO CLOSE", "LOWEST OCTAVE",
                                                      "WIDTH IN OCTAVES"};
            static const char* const modes[3] = {"SCALE", "CHROMATIC", "FREE"};
            const int row_h = pad_.h / 3;
            for (int row = 0; row < 3; ++row) {
                const int y = pad_.y + row * row_h;
                draw_text(s, font_small, pad_.x + 5, y + 2, row_labels[row], row == 0 ? pal::amber : pal::text_dim);
                const Rect r = make_rect(pad_.x + 2, y + 15, pad_.w - 4, row_h - 17);
                const int cols = row == 0 ? 3 : (row == 1 ? 6 : 4);
                for (int i = 0; i < cols; ++i) {
                    bool sel;
                    if (row == 0) { snprintf(buf, sizeof(buf), "%s", modes[i]); sel = st_.pitch_mode == kPitchScale - i; }
                    else { snprintf(buf, sizeof(buf), "%d", i + 1); sel = (row == 1 ? st_.octave : st_.span) == i + 1; }
                    draw_choice(s, grid_cell(r, cols, 1, i, 2), buf, NULL, sel);
                }
            }
            break;
        }
        case kSound:
        case kFx:
        case kFx2:
        case kFx3: {
            if (overlay_ == kSound) {
                // one wide button: the engine, and a tap to choose another
                const Rect row = make_rect(pad_.x + 1, pad_.y + 1, pad_.w - 2, kEngineRowH - 3);
                fill_rect(s, row.x, row.y, row.w, row.h, pal::grid_hi);
                frame_rect(s, row.x, row.y, row.w, row.h, pal::amber);
                draw_text(s, font_small, row.x + 8, row.y + 5, "ENGINE", pal::text_dim);
                draw_text(s, font_large, row.x + 8, row.y + 16, kEngineInfo[st_.engine].name, pal::amber);
                draw_text(s, font_small, row.x + 8 + text_width(font_large, kEngineInfo[st_.engine].name) + 14,
                          row.y + 25, kEngineInfo[st_.engine].description, pal::text);
                draw_text_right(s, font_medium, row.x + row.w - 8, row.y + 13, "CHOOSE >", pal::amber);
            }
            SliderRef refs[kMaxSliders];
            const int n = sliders(refs);
            for (int i = 0; i < n; ++i) {
                const float v = *refs[i].value;
                switch (refs[i].kind) {
                    case kAttack: format_time(map_attack_seconds(v), buf, sizeof(buf)); break;
                    case kRelease: format_time(map_release_seconds(v), buf, sizeof(buf)); break;
                    case kGlide: format_time(map_glide_seconds(v), buf, sizeof(buf)); break;
                    case kDelayTime: format_time(map_delay_seconds(v), buf, sizeof(buf)); break;
                    case kCatMap: {
                        // the iterate CATMAP plays, by its own rule: the one it
                        // chose last, unless TWIST is more than 0.6 steps from
                        // it (its hysteresis) or it has none since a reset; then
                        // the one it takes next, round(10 TWIST), at most 9
                        const float kx = (v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f) * 10.0f;
                        int k = catmap_iterate_seen;
                        if (k < 0 || fabsf(kx - (float)k) > 0.6f) {
                            k = (int)(kx + 0.5f);
                            if (k > 9) k = 9;
                        }
                        if (k == 0) snprintf(buf, sizeof(buf), "ECHO");
                        else if (k == 5) snprintf(buf, sizeof(buf), "REVERSED");
                        else snprintf(buf, sizeof(buf), "MAP %d", k);
                        break;
                    }
                    case kBuffer:
                        // as XRUN computes it: a silent dropout below 0.03, then
                        // 64 * 2^(7 (v - 0.03) / 0.97) frames
                        if (v < 0.03f) snprintf(buf, sizeof(buf), "SILENT");
                        else snprintf(buf, sizeof(buf), "%d FRAMES",
                                      (int)(64.0f * powf(2.0f, 7.0f * (v - 0.03f) / 0.97f) + 0.5f));
                        break;
                    case kCutoff: {
                        const float hz = map_cutoff_hz(v);
                        if (hz < 1000.0f) snprintf(buf, sizeof(buf), "%.0f Hz", hz);
                        else snprintf(buf, sizeof(buf), "%.1f kHz", hz / 1000.0f);
                        break;
                    }
                    default: snprintf(buf, sizeof(buf), "%.0f%%", v * 100.0f); break;
                }
                draw_slider(s, refs[i].r, refs[i].label, buf, v);
                if (refs[i].kind == kCentred) draw_slider_mark(s, refs[i].r, 0.5f, pal::text);
            }
            if (overlay_ == kSound) {
                draw_choice(s, panel_cell(1, 3), "CLOSE", NULL, false);
            } else {
                if (overlay_ == kFx2) {
                    // what the two effects do, and what they are doing right now
                    for (int k = 0; k < kFxPage3First; ++k) draw_fx_info(s, k, 2 + k);
                } else if (overlay_ == kFx3) {
                    draw_fx_info(s, fx_focus_, 3);   // the effect touched last
                }
                draw_choice(s, fx_bottom(0), st_.fx_on ? "EFFECTS ON" : "EFFECTS OFF", NULL, st_.fx_on != 0);
                draw_choice(s, fx_bottom(1), overlay_ == kFx3 ? "< BACK" : "MORE FX >", NULL, false);
                draw_choice(s, fx_bottom(2), "CLOSE", NULL, false);
            }
            break;
        }
        case kEngine: {
            draw_text(s, font_small, pad_.x + 5, pad_.y + 3, "ENGINE  -  EACH REMEMBERS ITS OWN SETTINGS", pal::amber);
            const int cols = kNumEngines <= 9 ? 3 : 4;
            const int rows = (kNumEngines + cols - 1) / cols;
            for (int e = 0; e < kNumEngines; ++e)
                draw_choice(s, grid_cell(g, cols, rows, e, 2), kEngineInfo[e].name, kEngineInfo[e].tag, e == st_.engine);
            break;
        }
        case kPreset:
            draw_text(s, font_small, pad_.x + 5, pad_.y + 3, "PRESETS  -  TAP TO LOAD, HOLD TO SAVE YOUR OWN", pal::amber);
            for (int i = 0; i < kNumPresets; ++i) {
                const char* name = preset_exists(i) ? "YOUR SOUND" : factory_preset_name(i);
                snprintf(buf, sizeof(buf), "%d %s", i + 1, name[0] ? name : "EMPTY");
                draw_choice(s, grid_cell(g, 4, kNumPresets / 4, i, 2), buf, NULL, i == last_preset_);
            }
            break;
        case kHelp: {
            static const char* const lines[] = {
                "ESC         EXIT TO THE TERMINAL",    "1 - 8       LOAD PRESET",
                "LEFT RIGHT  KEY DOWN / UP",           "SHIFT 1 - 8 SAVE PRESET",
                "UP DOWN     OCTAVE UP / DOWN",        "K           KEY PANEL",
                ", .         SCALE BACK / NEXT",       "S           SCALE PANEL",
                "P           PITCH: FREE/CHROM/SCALE", "R           RANGE PANEL",
                "H           HOLD: OFF/LATCH/DRONE",   "O           SOUND PANEL",
                "Y           NEXT Y-AXIS TARGET",      "X           EFFECTS PANEL",
                "E           NEXT SOUND ENGINE",       "M           PRESET PANEL",
                "F           EFFECTS ON / OFF",        "BKSP ENTER  CLOSE PANEL",
                "SPACE       SILENCE",                 "/           THIS HELP",
                "- =         VOLUME DOWN / UP",        "TAB         NEXT MODE (GENERATE)",
                "C           RECORD START / STOP",     "A           AUTO-CAPTURE ON / OFF",
            };
            draw_text(s, font_small, pad_.x + 5, pad_.y + 3,
                      "KEYBOARD SHORTCUTS  -  A TAP OR ANY KEY CLOSES  (ESC QUITS FRAGMENTS)", pal::amber);
            for (int i = 0; i < 24; ++i)
                draw_text(s, font_small, pad_.x + 8 + (i % 2) * 250, pad_.y + 21 + (i / 2) * 15, lines[i],
                          pal::text);
            break;
        }
        default:
            break;
    }
}

void TouchMode::draw(Surface& s) {
    if (dirty_all_) {
        fill_rect(s, 0, kHeaderH + 1, w_, h_ - kHeaderH - 1, pal::bg);
        dirty_strip_ = dirty_body_ = true;
    }
    if (dirty_strip_) draw_strip(s);
    if (dirty_body_) {
        if (overlay_ == kNone) draw_pad(s);
        else draw_overlay(s);
    }
    dirty_all_ = dirty_strip_ = dirty_body_ = false;
}

}  // namespace fr

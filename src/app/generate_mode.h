// GENERATE mode: phrases made by the seeded generator, shown as a grid, that
// can be regenerated, reshaped, mutated, left to evolve, undone, saved and
// exported as MIDI.
#ifndef FRAGMENTS_APP_GENERATE_MODE_H
#define FRAGMENTS_APP_GENERATE_MODE_H

#include "app/header.h"
#include "app/screen.h"
#include "app/touch_mode.h"
#include "audio/sequencer.h"
#include "core/phrase.h"
#include "core/settings.h"
#include "ui/widgets.h"

namespace fr {

class GenerateMode : public Screen {
public:
    enum Overlay { kNone, kShape, kSave };
    enum { kStripButtons = 8, kUndoDepth = 16 };

    GenerateMode(Settings& st, HeaderBar& header, Sequencer& seq, TouchMode& touch,
                 const char* phrases_dir, const char* exports_dir, int screen_w, int screen_h);

    virtual void touch(const InputEvent& e, double now);
    virtual void cancel_touch(const InputEvent& up, double now) {
        (void)up; (void)now;
        slider_owner_ = -1;   // a phrase slot being pressed is neither loaded nor saved
        slot_owner_ = -1;
    }
    virtual void key(int code, bool shift, double now);
    virtual void tick(double now);
    virtual bool dirty() const { return dirty_; }
    virtual void invalidate() { dirty_ = true; }
    virtual void draw(Surface& s);
    virtual void update_header();

    void open_overlay(Overlay o);         // also used by the scripted demo
    void set_playing(bool on);
    bool playing() const { return seq_.playing(); }
    // Keep the sequencer's copy of the phrase, tempo and key current.  Called
    // every loop, whichever screen is showing: a running phrase follows key
    // and scale changes made anywhere.
    void sync_sequencer();
    bool take_mode_switch();
    bool take_settings_change();
    // Write the phrase on screen so that the next start shows it again.
    bool save_current();
    bool phrase_changed() const { return phrase_dirty_; }
    uint32_t seed() const { return cur_.seed; }
    const Phrase& phrase() const { return cur_; }

private:
    GenParams params() const;
    int low_midi() const { return 12 * (st_.octave + 1) + st_.root; }
    void regenerate();                    // same seed, current controls
    void new_phrase(double now);
    void mutate(double now);
    void undo(double now);
    void push_undo();
    void transpose(int steps);
    void export_midi(double now);
    void strip_action(int index, double now);
    void overlay_down(int x, int y, double now);
    Rect shape_cell(int col, int row) const;
    int shape_slider_hit(int x, int y) const;
    void set_shape_slider(int index, int x);
    void draw_roll(Surface& s);
    void draw_strip(Surface& s);
    void draw_overlay(Surface& s);

    Settings& st_;
    HeaderBar& header_;
    Sequencer& seq_;
    TouchMode& touch_;
    char dir_[200], exports_[200];
    int w_, h_;
    Rect body_, roll_;
    Rect strip_[kStripButtons];

    Phrase cur_;
    Phrase undo_[kUndoDepth];
    int nundo_;
    unsigned mutations_;
    unsigned seen_loops_;
    int shown_step_;

    Overlay overlay_;
    int slider_owner_;
    int slot_owner_;
    double press_start_;
    bool press_done_;
    bool dirty_, switch_request_, settings_changed_, phrase_dirty_;
};

}  // namespace fr

#endif

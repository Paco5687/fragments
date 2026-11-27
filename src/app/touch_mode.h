// TOUCH mode: the XY performance surface, its control strip and panels.
#ifndef FRAGMENTS_APP_TOUCH_MODE_H
#define FRAGMENTS_APP_TOUCH_MODE_H

#include "app/header.h"
#include "app/screen.h"
#include "audio/synth.h"
#include "core/settings.h"
#include "platform/audio.h"
#include "platform/input.h"
#include "ui/widgets.h"

namespace fr {

// Copy every sound-related setting to the synth (pitch and gate are separate).
void apply_settings(const Settings& st, Synth& synth);

class TouchMode : public Screen {
public:
    // The numbering is used by "--demo N" to open a panel for screenshots.
    enum Overlay { kNone, kKey, kScale, kRange, kYAxis, kSound, kFx, kPreset, kHelp, kEngine, kFx2, kFx3, kNumOverlays };
    enum { kStripButtons = 8 };

    TouchMode(Settings& st, HeaderBar& header, int screen_w, int screen_h);
    ~TouchMode();

    // --- input (UI thread) ---
    virtual void touch(const InputEvent& e, double now);
    virtual void cancel_touch(const InputEvent& up, double now);
    virtual void key(int code, bool shift, double now);
    virtual void tick(double now);   // long presses
    virtual void help() { open_overlay(kHelp); }
    void open_overlay(Overlay o);    // also used by the scripted demo

    // --- output ---
    // own_voice = false while the sequencer is playing: the sound controls are
    // still sent (so the pad's Y axis shapes a running phrase) but pitch and
    // gate are left to the sequencer.
    void update_synth(Synth& synth, bool own_voice) const;
    virtual bool dirty() const { return dirty_all_ || dirty_body_ || dirty_strip_; }
    virtual void invalidate() { dirty_all_ = true; }
    virtual void draw(Surface& s);
    // Keeps the title bar's summary, FX light and mode name current.
    virtual void update_header();
    int last_preset() const { return last_preset_; }
    // Fetch the sounding engine's latest picture; marks the pad for redrawing
    // when there is a new one (or when the sound has stopped).
    void poll_scope(const Synth& synth);

    // True once, a few seconds after the last settings change, while idle.
    bool save_due(double now);
    bool settings_changed() const { return settings_dirty_; }
    // Another screen changed a setting: schedule the same debounced save.
    void mark_settings_changed();
    // Another screen replaced key, scale, range or sound wholesale (a phrase
    // slot was loaded): redraw the pad and re-voice any held note.
    void settings_replaced();
    bool quit_requested() const { return quit_; }
    bool is_touching() const { return touching_pad_; }
    Rect pad_rect() const { return pad_; }

private:
    TouchMode(const TouchMode&);
    TouchMode& operator=(const TouchMode&);

    enum Owner { kOwnNone, kOwnPad, kOwnSlider, kOwnPreset, kOwnIgnore };
    enum SliderKind { kPercent, kAttack, kRelease, kGlide, kCutoff, kDelayTime,
                      kCentred,     // a percentage whose middle means "still": drawn with a centre mark
                      kCatMap,      // CATMAP's TWIST: which of the cat map's ten iterates
                      kBuffer };    // XRUN's BUFFER: the stuck buffer's size in frames
    struct SliderRef {
        Rect r;
        const char* label;
        float* value;
        SliderKind kind;
    };
    enum { kMaxSliders = 8 };

    void pad_touch(int x, int y, bool is_down);
    void pad_release();
    void compute_pitch();
    void strip_action(int index);
    void overlay_down(int x, int y, double now);
    int sliders(SliderRef* out);              // sliders of the open panel
    void slider_set(int index, int x);
    Rect panel_cell(int col, int row) const;  // SOUND / FX grid cell
    void changed(bool rebuild_pad);           // a setting changed
    void close_overlay();
    void notice(const char* text, double now);
    void load_preset(int slot, double now);
    void save_preset(int slot, double now);
    void set_engine(int engine);

    void draw_strip(Surface& s);
    void draw_pad(Surface& s);
    void build_pad_cache();
    void draw_active_label(Surface& s);
    void restore_pad_marks(Surface& s);
    void draw_overlay(Surface& s);
    Rect overlay_grid() const;
    Rect fx_bottom(int index) const;   // the three buttons under the effects pages
    void draw_fx_info(Surface& s, int slot, int row);   // name, description and picture of one effect
    static bool is_fx_page(Overlay o) { return o == kFx || o == kFx2 || o == kFx3; }

    Settings& st_;
    HeaderBar& header_;
    int w_, h_;
    Rect pad_;
    Rect strip_[kStripButtons];
    Surface cache_;
    bool cache_valid_;

    Overlay overlay_;
    Owner owner_;
    int owner_index_;
    double press_start_;
    bool press_done_;

    bool touching_pad_, have_pos_;
    int tx_, ty_;
    float fx_, fy_;
    bool gate_;
    float pitch_;
    int col_, ncols_, note_;
    unsigned note_id_;

    int last_preset_;
    ScopeData scope_;
    unsigned scope_seq_;
    ScopeData fx_scope_[kNumFxSlots];   // the effects' pictures, shown on their pages
    unsigned fx_seq_[kNumFxSlots];
    int fx_focus_;                      // the third page's effect whose picture is shown
    bool scope_live_;
    char fx_labels_[2 * kNumFxSlots][32];

    bool dirty_all_, dirty_body_, dirty_strip_;
    bool settings_dirty_;
    double settings_changed_at_;
    bool quit_;
};

}  // namespace fr

#endif

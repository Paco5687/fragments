// CAPTURE mode: the list of recordings and everything you can do with one.
#ifndef FRAGMENTS_APP_CAPTURE_MODE_H
#define FRAGMENTS_APP_CAPTURE_MODE_H

#include "app/header.h"
#include "app/screen.h"
#include "capture/library.h"
#include "capture/recorder.h"
#include "core/settings.h"
#include "ui/widgets.h"

namespace fr {

class CaptureMode : public Screen {
public:
    enum Overlay { kNone, kSetup, kRename, kConfirm };
    enum { kStripButtons = 8, kRows = 5 };

    CaptureMode(Settings& st, HeaderBar& header, Capture& capture, const char* recordings_dir,
                int screen_w, int screen_h);

    virtual void touch(const InputEvent& e, double now);
    virtual void key(int code, bool shift, double now);
    virtual void tick(double now);
    virtual bool dirty() const { return dirty_; }
    virtual void invalidate() { dirty_ = true; }
    virtual void draw(Surface& s);
    virtual void update_header();
    virtual bool wants_text() const { return overlay_ == kRename; }

    void on_enter();                       // re-read the folder
    void open_overlay(Overlay o);          // also used by the scripted demo
    bool take_mode_switch();               // the MODE button was pressed
    bool take_settings_change();           // a preference was changed
    int count() const { return lib_.count(); }

private:
    void strip_action(int index, double now);
    void overlay_down(int x, int y, double now);
    void select(int index);
    void toggle_play();
    void rescan(const char* keep_base);
    Rect row_rect(int row) const;
    Rect setup_cell(int col, int row) const;
    void set_setup_slider(int index, int x);
    void draw_list(Surface& s);
    void draw_strip(Surface& s);
    void draw_overlay(Surface& s);

    Settings& st_;
    HeaderBar& header_;
    Capture& capture_;
    Library lib_;
    int w_, h_;
    Rect list_, up_, down_;
    Rect strip_[kStripButtons];

    Overlay overlay_;
    int sel_, top_;
    int slider_owner_;
    char name_buf_[32];
    char playing_base_[96];
    CaptureStatus status_;
    unsigned seen_takes_;
    int shown_play_px_;
    int shown_rec_sec_;
    bool dirty_, switch_request_, settings_changed_;
};

}  // namespace fr

#endif

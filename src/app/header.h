// The title bar shared by every mode: mode tag, record light, a summary or a
// short notice, FX light, level meter, audio status and battery.
#ifndef FRAGMENTS_APP_HEADER_H
#define FRAGMENTS_APP_HEADER_H

#include "gfx/draw.h"
#include "platform/audio.h"
#include "platform/battery.h"

namespace fr {

class HeaderBar {
public:
    enum { kHeight = 20 };
    enum RecLight { kRecOff, kRecArmed, kRecAuto, kRecManual };

    explicit HeaderBar(int screen_w);

    void set_mode(const char* name);
    // Large text plus a smaller dim companion, e.g. "D DORIAN" and "D3-D5".
    void set_summary(const char* big, const char* small);
    // Replaces the summary for two seconds (a warning for four).
    void notice(const char* text, double now, bool warning = false);
    void set_battery(const BatteryStatus& b);
    void set_fx(bool on);
    // Flashes the FX light amber for a moment (XRUN played a deliberate stall).
    void flash_fx(double now);
    void set_rec(RecLight light);
    // Call every loop: handles notice expiry and marks the bar dirty when the
    // level or the audio status shown has changed.
    void update(double now, float peak, const AudioStats& stats, bool audio_ok);

    bool dirty() const { return dirty_; }
    void invalidate() { dirty_ = true; }
    void draw(Surface& s);

    // True if x lies on the mode tag (tap = next mode).
    bool hit_mode_tag(int x) const { return x >= 78 && x < 162; }

private:
    void draw_battery(Surface& s, int right_x);

    int w_;
    bool dirty_;
    char mode_[12], big_[32], small_[24], notice_[48];
    bool notice_warning_;
    double notice_until_;
    BatteryStatus battery_;
    bool fx_on_;
    double fx_flash_until_;   // > 0 while the FX light flashes
    RecLight rec_;
    float peak_, shown_peak_;
    unsigned xruns_;
    float load_;
    int shown_load_;
    bool audio_ok_;
};

}  // namespace fr

#endif

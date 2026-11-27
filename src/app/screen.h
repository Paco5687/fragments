// One full-screen mode (TOUCH, CAPTURE, ...).  The app owns the title bar and
// routes input to the current screen.
#ifndef FRAGMENTS_APP_SCREEN_H
#define FRAGMENTS_APP_SCREEN_H

#include "gfx/draw.h"
#include "platform/input.h"

namespace fr {

class Screen {
public:
    virtual ~Screen() {}
    virtual void touch(const InputEvent& e, double now) = 0;
    // The app is leaving this screen while a finger is still down: end the
    // gesture (a held note is released) without doing what lifting the finger
    // would do (a tap loads a preset or a phrase slot).  `up` is a TouchUp at
    // the last position.
    virtual void cancel_touch(const InputEvent& up, double now) { touch(up, now); }
    virtual void key(int code, bool shift, double now) = 0;
    virtual void tick(double now) = 0;
    virtual bool dirty() const = 0;
    virtual void invalidate() = 0;           // redraw everything (after a mode switch)
    virtual void draw(Surface& s) = 0;       // everything below the title bar
    virtual void update_header() = 0;
    virtual void help() {}
    // True while the screen is taking typed text (the app then leaves keys alone).
    virtual bool wants_text() const { return false; }
};

}  // namespace fr

#endif

// Linux evdev input: single-touch touchscreen + keyboards.
//
// Devices are discovered by capability (and reported by name), never by a
// fixed /dev/input/eventN number.
#ifndef FRAGMENTS_PLATFORM_INPUT_H
#define FRAGMENTS_PLATFORM_INPUT_H

#include <stddef.h>

struct pollfd;

namespace fr {

struct InputEvent {
    enum Type { TouchDown, TouchMove, TouchUp, KeyDown, KeyUp, KeyRepeat };
    Type type;
    int x, y;          // calibrated screen pixels (touch events)
    int raw_x, raw_y;  // raw device units (touch events)
    int key;           // linux KEY_* code (key events)
};

// Maps raw touchscreen units to screen pixels.  raw x0 -> pixel 0 and
// raw x1 -> pixel (width-1); x0 > x1 means the axis is inverted.
struct TouchCalibration {
    int x0, x1, y0, y1;
    bool swap_xy;
};

struct InputDeviceInfo {
    char path[32];
    char name[64];
    bool is_touch;
    bool is_keyboard;
    bool grabbed;
    int abs_x_min, abs_x_max, abs_y_min, abs_y_max;  // touch only
};

class Input {
public:
    enum { kMaxDevices = 6 };

    Input();
    ~Input();

    // Scan /dev/input for a touchscreen and keyboards.  With grab=true the
    // devices are grabbed exclusively (EVIOCGRAB) so that keystrokes do not
    // also reach the virtual terminal underneath.  Returns the number of
    // devices opened; never fails hard (an instrument without a keyboard is
    // still usable), check has_touch()/has_keyboard().
    int open(bool grab, int screen_w, int screen_h);
    void close();

    bool has_touch() const;
    bool has_keyboard() const;
    int device_count() const { return count_; }
    const InputDeviceInfo& device(int i) const { return dev_[i].info; }

    void set_calibration(const TouchCalibration& cal) { cal_ = cal; }
    const TouchCalibration& calibration() const { return cal_; }
    // Emit a TouchMove for every device report, not only when the calibrated
    // pixel changes (the calibration screen needs every raw sample).
    void set_report_all_moves(bool on) { all_moves_ = on; }

    // Fill pollfd entries (events = POLLIN); returns how many were written.
    int poll_fds(struct pollfd* fds, int max) const;

    // Drain all pending device events into out[]; returns the count.
    int read_events(InputEvent* out, int max);

    static const char* key_name(int code);

private:
    Input(const Input&);
    Input& operator=(const Input&);

    struct Device {
        int fd;
        InputDeviceInfo info;
        // touch accumulation between SYN_REPORTs
        int raw_x, raw_y;
        bool have_x, have_y;
        bool touching;      // BTN_TOUCH state as of the last event
        bool was_touching;  // state as of the last SYN_REPORT
        int last_px, last_py;
    };

    void to_screen(int raw_x, int raw_y, int* px, int* py) const;
    void close_device(int i);

    Device dev_[kMaxDevices];
    int count_;
    int screen_w_, screen_h_;
    TouchCalibration cal_;
    bool all_moves_;
};

}  // namespace fr

#endif

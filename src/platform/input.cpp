#include "platform/input.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace fr {

#define BITS_PER_LONG (sizeof(unsigned long) * 8)
#define NLONGS(n) (((n) + BITS_PER_LONG - 1) / BITS_PER_LONG)

static inline bool test_bit(const unsigned long* bits, unsigned bit) {
    return (bits[bit / BITS_PER_LONG] >> (bit % BITS_PER_LONG)) & 1UL;
}

Input::Input() : count_(0), screen_w_(480), screen_h_(272), all_moves_(false) {
    // Default taken from the X11 calibration that ships on this PocketCHIP
    // image (xorg.conf: Option "Calibration" "3980 226 3564 343").
    cal_.x0 = 3980; cal_.x1 = 226;
    cal_.y0 = 3564; cal_.y1 = 343;
    cal_.swap_xy = false;
}

Input::~Input() { close(); }

static int event_number(const char* name) {
    if (strncmp(name, "event", 5) != 0) return -1;
    return atoi(name + 5);
}

int Input::open(bool grab, int screen_w, int screen_h) {
    close();
    screen_w_ = screen_w;
    screen_h_ = screen_h;

    DIR* dir = opendir("/dev/input");
    if (!dir) return 0;

    // Collect and sort event numbers so discovery order is stable.
    int nums[64];
    int n = 0;
    struct dirent* de;
    while ((de = readdir(dir)) != NULL && n < 64) {
        int num = event_number(de->d_name);
        if (num >= 0) nums[n++] = num;
    }
    closedir(dir);
    for (int i = 1; i < n; ++i)
        for (int j = i; j > 0 && nums[j - 1] > nums[j]; --j) {
            int t = nums[j]; nums[j] = nums[j - 1]; nums[j - 1] = t;
        }

    bool have_touch = false;
    for (int i = 0; i < n && count_ < kMaxDevices; ++i) {
        char path[32];
        snprintf(path, sizeof(path), "/dev/input/event%d", nums[i]);
        int fd = ::open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;

        unsigned long ev[NLONGS(EV_MAX + 1)];
        unsigned long keys[NLONGS(KEY_MAX + 1)];
        unsigned long abs[NLONGS(ABS_MAX + 1)];
        memset(ev, 0, sizeof(ev));
        memset(keys, 0, sizeof(keys));
        memset(abs, 0, sizeof(abs));
        ioctl(fd, EVIOCGBIT(0, sizeof(ev)), ev);
        if (test_bit(ev, EV_KEY)) ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys);
        if (test_bit(ev, EV_ABS)) ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(abs)), abs);

        bool is_touch = !have_touch && test_bit(ev, EV_ABS) && test_bit(abs, ABS_X) &&
                        test_bit(abs, ABS_Y) && test_bit(keys, BTN_TOUCH);
        // A "keyboard" has ESC plus letter keys; this excludes the power button.
        bool is_kbd = test_bit(ev, EV_KEY) && test_bit(keys, KEY_ESC) && test_bit(keys, KEY_Q) &&
                      test_bit(keys, KEY_A);
        if (!is_touch && !is_kbd) {
            ::close(fd);
            continue;
        }

        Device& d = dev_[count_];
        memset(&d, 0, sizeof(d));
        d.fd = fd;
        snprintf(d.info.path, sizeof(d.info.path), "%s", path);
        if (ioctl(fd, EVIOCGNAME(sizeof(d.info.name) - 1), d.info.name) < 0)
            snprintf(d.info.name, sizeof(d.info.name), "unknown");
        d.info.is_touch = is_touch;
        d.info.is_keyboard = is_kbd;
        if (is_touch) {
            have_touch = true;
            struct input_absinfo ai;
            if (ioctl(fd, EVIOCGABS(ABS_X), &ai) == 0) {
                d.info.abs_x_min = ai.minimum; d.info.abs_x_max = ai.maximum;
                d.raw_x = ai.value;
            }
            if (ioctl(fd, EVIOCGABS(ABS_Y), &ai) == 0) {
                d.info.abs_y_min = ai.minimum; d.info.abs_y_max = ai.maximum;
                d.raw_y = ai.value;
            }
        }
        if (grab) d.info.grabbed = ioctl(fd, EVIOCGRAB, (void*)1) == 0;
        ++count_;
    }
    return count_;
}

void Input::close_device(int i) {
    if (dev_[i].fd >= 0) {
        if (dev_[i].info.grabbed) ioctl(dev_[i].fd, EVIOCGRAB, (void*)0);
        ::close(dev_[i].fd);
        dev_[i].fd = -1;
    }
}

void Input::close() {
    for (int i = 0; i < count_; ++i) close_device(i);
    count_ = 0;
}

bool Input::has_touch() const {
    for (int i = 0; i < count_; ++i)
        if (dev_[i].fd >= 0 && dev_[i].info.is_touch) return true;
    return false;
}

bool Input::has_keyboard() const {
    for (int i = 0; i < count_; ++i)
        if (dev_[i].fd >= 0 && dev_[i].info.is_keyboard) return true;
    return false;
}

int Input::poll_fds(struct pollfd* fds, int max) const {
    int n = 0;
    for (int i = 0; i < count_ && n < max; ++i) {
        if (dev_[i].fd < 0) continue;
        fds[n].fd = dev_[i].fd;
        fds[n].events = POLLIN;
        fds[n].revents = 0;
        ++n;
    }
    return n;
}

static int scale_axis(int raw, int r0, int r1, int size) {
    if (r0 == r1) return 0;
    // 64-bit intermediate: (raw - r0) * (size - 1) can exceed 32 bits for odd devices.
    long long v = (long long)(raw - r0) * (size - 1);
    long long d = r1 - r0;
    // In range, v and d share a sign, so this rounds v/d to nearest.
    int p = (int)((2 * v + d) / (2 * d));
    if (p < 0) p = 0;
    if (p > size - 1) p = size - 1;
    return p;
}

void Input::to_screen(int raw_x, int raw_y, int* px, int* py) const {
    if (cal_.swap_xy) { int t = raw_x; raw_x = raw_y; raw_y = t; }
    *px = scale_axis(raw_x, cal_.x0, cal_.x1, screen_w_);
    *py = scale_axis(raw_y, cal_.y0, cal_.y1, screen_h_);
}

int Input::read_events(InputEvent* out, int max) {
    int n = 0;
    for (int i = 0; i < count_; ++i) {
        Device& d = dev_[i];
        if (d.fd < 0) continue;
        for (;;) {
            struct input_event ev[32];
            ssize_t r = read(d.fd, ev, sizeof(ev));
            if (r < 0) {
                if (errno == EINTR) continue;
                if (errno != EAGAIN) close_device(i);  // unplugged (ENODEV) or broken
                break;
            }
            if (r == 0) break;
            int cnt = (int)(r / (ssize_t)sizeof(ev[0]));
            for (int k = 0; k < cnt; ++k) {
                const struct input_event& e = ev[k];
                if (e.type == EV_KEY && e.code == BTN_TOUCH && d.info.is_touch) {
                    d.touching = e.value != 0;
                } else if (e.type == EV_KEY && d.info.is_keyboard && e.code < BTN_MISC) {
                    if (n < max) {
                        InputEvent& o = out[n++];
                        memset(&o, 0, sizeof(o));
                        o.type = e.value == 0 ? InputEvent::KeyUp
                               : e.value == 2 ? InputEvent::KeyRepeat : InputEvent::KeyDown;
                        o.key = e.code;
                    }
                } else if (e.type == EV_ABS && d.info.is_touch) {
                    if (e.code == ABS_X) { d.raw_x = e.value; d.have_x = true; }
                    if (e.code == ABS_Y) { d.raw_y = e.value; d.have_y = true; }
                } else if (e.type == EV_SYN && e.code == SYN_REPORT && d.info.is_touch) {
                    int px, py;
                    to_screen(d.raw_x, d.raw_y, &px, &py);
                    InputEvent o;
                    memset(&o, 0, sizeof(o));
                    o.raw_x = d.raw_x; o.raw_y = d.raw_y;
                    bool emit = false;
                    if (d.touching && !d.was_touching) {
                        o.type = InputEvent::TouchDown; o.x = px; o.y = py; emit = true;
                    } else if (d.touching && d.was_touching) {
                        if (all_moves_ || px != d.last_px || py != d.last_py) {
                            o.type = InputEvent::TouchMove; o.x = px; o.y = py; emit = true;
                        }
                    } else if (!d.touching && d.was_touching) {
                        // The release report can carry a garbage coordinate on
                        // resistive panels: report the last good position.
                        o.type = InputEvent::TouchUp; o.x = d.last_px; o.y = d.last_py; emit = true;
                    }
                    if (d.touching) { d.last_px = px; d.last_py = py; }
                    d.was_touching = d.touching;
                    if (emit && n < max) out[n++] = o;
                }
            }
            if (r < (ssize_t)sizeof(ev)) break;
        }
    }
    return n;
}

const char* Input::key_name(int code) {
    switch (code) {
        case KEY_ESC: return "ESC";
        case KEY_1: return "1"; case KEY_2: return "2"; case KEY_3: return "3";
        case KEY_4: return "4"; case KEY_5: return "5"; case KEY_6: return "6";
        case KEY_7: return "7"; case KEY_8: return "8"; case KEY_9: return "9";
        case KEY_0: return "0";
        case KEY_MINUS: return "-"; case KEY_EQUAL: return "=";
        case KEY_BACKSPACE: return "BKSP"; case KEY_TAB: return "TAB";
        case KEY_Q: return "Q"; case KEY_W: return "W"; case KEY_E: return "E";
        case KEY_R: return "R"; case KEY_T: return "T"; case KEY_Y: return "Y";
        case KEY_U: return "U"; case KEY_I: return "I"; case KEY_O: return "O";
        case KEY_P: return "P";
        case KEY_LEFTBRACE: return "["; case KEY_RIGHTBRACE: return "]";
        case KEY_ENTER: return "ENTER";
        case KEY_LEFTCTRL: return "CTRL"; case KEY_RIGHTCTRL: return "RCTRL";
        case KEY_A: return "A"; case KEY_S: return "S"; case KEY_D: return "D";
        case KEY_F: return "F"; case KEY_G: return "G"; case KEY_H: return "H";
        case KEY_J: return "J"; case KEY_K: return "K"; case KEY_L: return "L";
        case KEY_SEMICOLON: return ";"; case KEY_APOSTROPHE: return "'";
        case KEY_GRAVE: return "`";
        case KEY_LEFTSHIFT: return "SHIFT"; case KEY_RIGHTSHIFT: return "RSHIFT";
        case KEY_BACKSLASH: return "BACKSLASH";
        case KEY_Z: return "Z"; case KEY_X: return "X"; case KEY_C: return "C";
        case KEY_V: return "V"; case KEY_B: return "B"; case KEY_N: return "N";
        case KEY_M: return "M";
        case KEY_COMMA: return ","; case KEY_DOT: return "."; case KEY_SLASH: return "/";
        case KEY_LEFTALT: return "ALT"; case KEY_RIGHTALT: return "FN/RALT";
        case KEY_SPACE: return "SPACE";
        case KEY_F1: return "F1"; case KEY_F2: return "F2"; case KEY_F3: return "F3";
        case KEY_F4: return "F4"; case KEY_F5: return "F5"; case KEY_F6: return "F6";
        case KEY_F7: return "F7"; case KEY_F8: return "F8"; case KEY_F9: return "F9";
        case KEY_F10: return "F10"; case KEY_F11: return "F11"; case KEY_F12: return "F12";
        case KEY_HOME: return "HOME"; case KEY_END: return "END";
        case KEY_UP: return "UP"; case KEY_DOWN: return "DOWN";
        case KEY_LEFT: return "LEFT"; case KEY_RIGHT: return "RIGHT";
        case KEY_PAGEUP: return "PGUP"; case KEY_PAGEDOWN: return "PGDN";
        case KEY_INSERT: return "INS"; case KEY_DELETE: return "DEL";
        case KEY_KPMINUS: return "KP-"; case KEY_KPPLUS: return "KP+";
        case KEY_LEFTMETA: return "META"; case KEY_POWER: return "POWER";
        default: return "?";
    }
}

}  // namespace fr

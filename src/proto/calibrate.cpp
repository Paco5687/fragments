#include "proto/calibrate.h"

#include <linux/input.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "gfx/draw.h"
#include "platform/console.h"
#include "platform/touchcal.h"

namespace fr {

namespace {

const int kInset = 40;            // target distance from the screen edges
const int kMaxSamples = 256;
const int kMinSamples = 4;        // shorter taps are too noisy to trust
const float kMaxFitErrorPx = 14;  // above this the taps did not match the targets
const int kSameSpotRaw = 150;     // two targets cannot be this close in raw units
const double kIdleCancelS = 60.0;

double now_s() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

int median(const int* v, int n) {
    int tmp[kMaxSamples];
    memcpy(tmp, v, (size_t)n * sizeof(int));
    for (int i = 1; i < n; ++i)
        for (int j = i; j > 0 && tmp[j - 1] > tmp[j]; --j) {
            int t = tmp[j]; tmp[j] = tmp[j - 1]; tmp[j - 1] = t;
        }
    return tmp[n / 2];
}

void draw_cal_screen(Surface& s, int index, int tx, int ty, bool touching, const char* note) {
    fill_rect(s, 0, 0, s.w, s.h, pal::bg);
    char buf[64];
    draw_text_center(s, font_medium, s.w / 2, 70, "PRESS THE CENTRE OF THE TARGET, THEN LIFT",
                     pal::text);
    snprintf(buf, sizeof(buf), "TOUCH CALIBRATION  -  TARGET %d OF %d", index + 1, (int)CalPoints::kCount);
    draw_text_center(s, font_small, s.w / 2, 92, buf, pal::amber);
    if (note && *note) draw_text_center(s, font_small, s.w / 2, 170, note, pal::red);
    draw_text_center(s, font_small, s.w / 2, 190, "ESC = CANCEL", pal::text_dim);

    const Color c = touching ? pal::green : pal::amber;
    hline(s, tx - 15, ty, 31, c);
    vline(s, tx, ty - 15, 31, c);
    frame_rect(s, tx - 8, ty - 8, 17, 17, c);
    fill_rect(s, tx - 1, ty - 1, 3, 3, pal::text);
}

}  // namespace

CalResult run_calibration(Framebuffer& fb, Input& input, TouchCalibration* out, CalPoints* pts) {
    Surface& s = fb.surface();
    const int W = s.w, H = s.h;
    memset(pts, 0, sizeof(*pts));
    const int tx[CalPoints::kCount] = {kInset, W - 1 - kInset, W - 1 - kInset, kInset, W / 2};
    const int ty[CalPoints::kCount] = {kInset, kInset, H - 1 - kInset, H - 1 - kInset, H / 2};
    for (int i = 0; i < CalPoints::kCount; ++i) { pts->px[i] = tx[i]; pts->py[i] = ty[i]; }

    int sx[kMaxSamples], sy[kMaxSamples];
    int ns = 0;
    bool touching = false, redraw = true, cancelled = false;
    const char* note = "";
    double t_idle = now_s(), t_accept_after = 0;

    input.set_report_all_moves(true);
    while (pts->n < CalPoints::kCount && !cancelled) {
        const double now = now_s();
        if (g_quit_signal || now - t_idle > kIdleCancelS) { cancelled = true; break; }
        if (redraw) {
            draw_cal_screen(s, pts->n, tx[pts->n], ty[pts->n], touching, note);
            fb.present();
            redraw = false;
        }

        struct pollfd pfd[Input::kMaxDevices];
        const int nfd = input.poll_fds(pfd, Input::kMaxDevices);
        poll(pfd, nfd, 100);

        InputEvent ev[64];
        const int n = input.read_events(ev, 64);
        for (int i = 0; i < n && !cancelled; ++i) {
            const InputEvent& e = ev[i];
            switch (e.type) {
                case InputEvent::KeyDown:
                    if (e.key == KEY_ESC) cancelled = true;
                    break;
                case InputEvent::TouchDown:
                    t_idle = now;
                    if (now < t_accept_after) break;  // ignore bounce right after a target
                    touching = true;
                    ns = 0;
                    sx[ns] = e.raw_x; sy[ns] = e.raw_y; ++ns;
                    redraw = true;
                    break;
                case InputEvent::TouchMove:
                    t_idle = now;
                    if (touching && ns < kMaxSamples) { sx[ns] = e.raw_x; sy[ns] = e.raw_y; ++ns; }
                    break;
                case InputEvent::TouchUp: {
                    t_idle = now;
                    if (!touching) break;
                    touching = false;
                    redraw = true;
                    if (ns < kMinSamples) { note = "TOO SHORT - PRESS A LITTLE LONGER"; break; }
                    // The first report of a press is the least reliable: skip it.
                    const int mx = median(sx + 1, ns - 1), my = median(sy + 1, ns - 1);
                    const int k = pts->n;
                    if (k > 0 && abs(mx - pts->rx[k - 1]) < kSameSpotRaw &&
                        abs(my - pts->ry[k - 1]) < kSameSpotRaw) {
                        note = "THAT WAS THE PREVIOUS SPOT - PRESS THE NEW TARGET";
                        break;
                    }
                    pts->rx[k] = mx; pts->ry[k] = my;
                    ++pts->n;
                    note = "";
                    t_accept_after = now + 0.35;
                    break;
                }
                default:
                    break;
            }
        }
    }
    input.set_report_all_moves(false);
    if (cancelled) return kCalCancelled;

    TouchCalibration cal;
    float err = 0;
    if (!fit_touch_calibration(pts->rx, pts->ry, pts->px, pts->py, pts->n, W, H, &cal, &err))
        return kCalRejected;
    pts->max_err_px = err;
    if (err > kMaxFitErrorPx) return kCalRejected;
    *out = cal;
    return kCalOk;
}

}  // namespace fr

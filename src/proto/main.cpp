// FRAGMENTS hardware validation prototype (spec section 30).
//
// Opens the framebuffer, touchscreen, keyboard and ALSA directly and turns the
// screen into a one-voice XY pad: X = pitch, Y = timbre.  ESC exits and puts
// the console back.  Everything the run observed (touch extremes, keys seen,
// audio underruns, DSP load) is written to a small log so the physical test
// can be reviewed afterwards from the development server.
#include <errno.h>
#include <math.h>
#include <poll.h>
#include <pwd.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#include <linux/input.h>

#include "gfx/draw.h"
#include "platform/audio.h"
#include "platform/console.h"
#include "platform/fb.h"
#include "platform/input.h"
#include "platform/touchcal.h"
#include "proto/calibrate.h"
#include "proto/testvoice.h"

#ifndef FRAGMENTS_VERSION
#define FRAGMENTS_VERSION "dev"
#endif

using namespace fr;

namespace {

// ---- layout (designed for 480x272) ----------------------------------------
const int kHeaderH = 22;
const int kPadX = 6, kPadY = 26, kPadW = 468, kPadH = 186;
const int kFooterY = 216;
// ---- musical range of the pad ---------------------------------------------
const float kNoteLo = 48.0f;  // C3
const float kNoteHi = 84.0f;  // C6

struct Options {
    bool info;
    bool calibrate;
    bool selftest;
    bool restore_tty;
    bool grab;
    bool demo;
    bool mute;
    double timeout;
    const char* screenshot;
    const char* fbdev;
    AudioConfig audio;
    bool have_cal;
    TouchCalibration cal;
    Options()
        : info(false), calibrate(false), selftest(false), restore_tty(false), grab(true), demo(false), mute(false), timeout(0),
          screenshot(NULL), fbdev("/dev/fb0"), have_cal(false) {}
};

struct RunLog {
    enum { kMaxTouches = 64, kMaxKeys = 64 };
    unsigned touch_downs, touch_moves, touch_ups;
    int raw_min_x, raw_max_x, raw_min_y, raw_max_y;
    struct { int raw_x, raw_y, x, y; } touches[kMaxTouches];
    unsigned key_events;
    int keys[kMaxKeys];
    unsigned nkeys;
    unsigned frames;
    double draw_total, draw_max;
    RunLog() { memset(this, 0, sizeof(*this)); raw_min_x = raw_min_y = 1 << 30; raw_max_x = raw_max_y = -1; }
};

double now_seconds() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

const char* home_dir() {
    const char* h = getenv("HOME");
    if (h && *h) return h;
    struct passwd* pw = getpwuid(getuid());
    return pw ? pw->pw_dir : "/tmp";
}

void mkdirs(const char* path) {
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char* p = tmp + 1; *p; ++p) {
        if (*p == '/') { *p = 0; mkdir(tmp, 0755); *p = '/'; }
    }
    mkdir(tmp, 0755);
}

const char* const kNoteNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

void note_label(float midi, char* out, size_t len, int* cents) {
    int nearest = (int)floorf(midi + 0.5f);
    if (cents) *cents = (int)floorf((midi - (float)nearest) * 100.0f + 0.5f);
    snprintf(out, len, "%s%d", kNoteNames[((nearest % 12) + 12) % 12], nearest / 12 - 1);
}

long mem_available_kb() {
    FILE* f = fopen("/proc/meminfo", "r");
    if (!f) return -1;
    char line[128];
    long avail = -1, free_kb = -1;
    while (fgets(line, sizeof(line), f)) {
        sscanf(line, "MemAvailable: %ld", &avail);
        sscanf(line, "MemFree: %ld", &free_kb);
    }
    fclose(f);
    return avail >= 0 ? avail : free_kb;
}

// ---- reporting --------------------------------------------------------------

const char* g_cal_source = "built-in default (from the X11 configuration)";

void print_fb(FILE* f, const FbInfo& fi) {
    fprintf(f, "framebuffer   : id='%s' visible %dx%d virtual %dx%d offset %d,%d\n", fi.id, fi.xres,
            fi.yres, fi.xres_virtual, fi.yres_virtual, fi.xoffset, fi.yoffset);
    fprintf(f, "                %d bpp, stride %d bytes, memory %u bytes\n", fi.bpp, fi.line_length,
            fi.smem_len);
    fprintf(f, "                R %d@%d  G %d@%d  B %d@%d  A %d@%d  -> %s\n", fi.r_len, fi.r_off,
            fi.g_len, fi.g_off, fi.b_len, fi.b_off, fi.a_len, fi.a_off,
            fi.fast_path ? "XRGB8888 fast path" : "per-pixel conversion");
}

void print_input(FILE* f, const Input& in) {
    if (in.device_count() == 0) fprintf(f, "input         : no usable devices (is the user in the 'input' group?)\n");
    for (int i = 0; i < in.device_count(); ++i) {
        const InputDeviceInfo& d = in.device(i);
        fprintf(f, "input         : %s '%s' %s%s%s\n", d.path, d.name, d.is_touch ? "[touch]" : "",
                d.is_keyboard ? "[keyboard]" : "", d.grabbed ? " grabbed" : "");
        if (d.is_touch)
            fprintf(f, "                raw range X %d..%d  Y %d..%d\n", d.abs_x_min, d.abs_x_max,
                    d.abs_y_min, d.abs_y_max);
    }
    const TouchCalibration& c = in.calibration();
    fprintf(f, "calibration   : x %d->%d  y %d->%d%s  [%s]\n", c.x0, c.x1, c.y0, c.y1,
            c.swap_xy ? "  (axes swapped)" : "", g_cal_source);
}

void print_audio(FILE* f, const AudioStats& a) {
    fprintf(f, "audio         : %s  %u Hz  %u ch  S16_LE  period %u x %u = %u frames (%.1f ms)\n",
            a.device, a.rate, a.channels, a.period, a.period ? a.buffer / a.period : 0, a.buffer,
            a.latency_ms);
    fprintf(f, "                scheduling: %s\n",
            a.realtime ? "SCHED_FIFO" : "normal priority (no rtprio rlimit)");
}

void print_audio_run(FILE* f, const AudioStats& a) {
    fprintf(f, "audio run     : %.1f s played, underruns %u, write errors %u\n",
            a.rate ? (double)a.frames / a.rate : 0.0, a.xruns, a.errors);
    if (a.xruns) {
        fprintf(f, "                underruns at t =");
        for (unsigned i = 0; i < a.xruns && i < (unsigned)AudioStats::kMaxXrunTimes; ++i)
            fprintf(f, " %.2f", a.xrun_times[i]);
        fprintf(f, " s%s\n", a.xruns > (unsigned)AudioStats::kMaxXrunTimes ? " ..." : "");
    }
    fprintf(f, "                render time avg %.1f%%  worst %.1f%% of one block (wall clock)\n", a.load_avg * 100.0f,
            a.load_peak * 100.0f);
}

void print_system(FILE* f) {
    struct utsname u;
    fprintf(f, "version       : fragments-proto %s\n", FRAGMENTS_VERSION);
    if (uname(&u) == 0) fprintf(f, "system        : %s %s %s\n", u.sysname, u.release, u.machine);
    fprintf(f, "memory        : %ld kB available\n", mem_available_kb());
    struct statvfs sv;
    if (statvfs(home_dir(), &sv) == 0)
        fprintf(f, "storage       : %.0f MB free in %s\n",
                (double)sv.f_bavail * (double)sv.f_frsize / 1048576.0, home_dir());
}

// ---- drawing ----------------------------------------------------------------

struct UiState {
    bool touching;
    bool have_touch;
    int tx, ty;            // last touch position (screen pixels)
    int raw_x, raw_y;
    float pitch, timbre, volume;
    int last_key;
    const char* last_key_state;
    char message[64];      // error / notice line shown in the pad
    bool message_is_notice;  // green, and cleared by the first touch
};

int pad_x_for_note(float note) {
    return kPadX + (int)((note - kNoteLo) / (kNoteHi - kNoteLo) * (float)(kPadW - 1) + 0.5f);
}

void draw_header(Surface& s, const AudioStats& a, bool audio_ok, double draw_ms) {
    fill_rect(s, 0, 0, s.w, kHeaderH, pal::panel);
    hline(s, 0, kHeaderH, s.w, pal::amber_dim);
    draw_text(s, font_medium, 6, 3, "FRAGMENTS", pal::amber);
    draw_text(s, font_small, 86, 6, "HW PROTO " FRAGMENTS_VERSION, pal::text_dim);
    char buf[96];
    if (audio_ok) {
        snprintf(buf, sizeof(buf), "%uHz %ux%u %.0fms XR%u DSP%2.0f%% UI%.1fms", a.rate, a.period,
                 a.period ? a.buffer / a.period : 0, a.latency_ms, a.xruns, a.load_avg * 100.0f,
                 draw_ms);
        draw_text_right(s, font_small, s.w - 6, 6, buf, a.xruns ? pal::red : pal::green);
    } else {
        draw_text_right(s, font_small, s.w - 6, 6, "NO AUDIO", pal::red);
    }
}

void draw_label(Surface& s, const Font& f, int x, int y, const char* str, Color c) {
    fill_rect(s, x - 1, y, text_width(f, str) + 2, f.h, pal::bg);
    draw_text(s, f, x, y, str, c);
}

void draw_target(Surface& s, int cx, int cy) {
    hline(s, cx - 5, cy, 11, pal::green_dim);
    vline(s, cx, cy - 5, 11, pal::green_dim);
}

void draw_pad(Surface& s, const UiState& ui) {
    fill_rect(s, kPadX, kPadY, kPadW, kPadH, pal::bg);
    // semitone grid, octave lines emphasised
    for (int n = (int)kNoteLo; n <= (int)kNoteHi; ++n) {
        int x = pad_x_for_note((float)n);
        bool is_c = n % 12 == 0;
        vline(s, x, kPadY, kPadH, is_c ? pal::grid_hi : pal::grid);
        if (is_c) {
            char lbl[8];
            snprintf(lbl, sizeof(lbl), "C%d", n / 12 - 1);
            int lx = x + 3;
            if (lx + text_width(font_small, lbl) > kPadX + kPadW - 2)
                lx = x - 3 - text_width(font_small, lbl);
            draw_label(s, font_small, lx, kPadY + kPadH - 14, lbl, pal::amber_dim);
        }
    }
    for (int q = 1; q < 4; ++q) hline(s, kPadX, kPadY + kPadH * q / 4, kPadW, pal::grid);
    // calibration targets: touch them and check the crosshair lands on them
    const int inset = 24;
    draw_target(s, kPadX + inset, kPadY + inset);
    draw_target(s, kPadX + kPadW - 1 - inset, kPadY + inset);
    draw_target(s, kPadX + inset, kPadY + kPadH - 1 - inset);
    draw_target(s, kPadX + kPadW - 1 - inset, kPadY + kPadH - 1 - inset);
    draw_target(s, kPadX + kPadW / 2, kPadY + kPadH / 2);
    draw_label(s, font_small, kPadX + 4, kPadY + 3, "TIMBRE ^", pal::text_dim);
    draw_label(s, font_small, kPadX + kPadW - 4 - text_width(font_small, "PITCH >"), kPadY + 3,
               "PITCH >", pal::text_dim);

    if (ui.message[0])
        draw_text_center(s, font_medium, kPadX + kPadW / 2, kPadY + 40, ui.message,
                         ui.message_is_notice ? pal::green : pal::red);
    else if (!ui.have_touch)
        draw_text_center(s, font_medium, kPadX + kPadW / 2, kPadY + 40, "TOUCH TO PLAY", pal::text_dim);

    if (ui.have_touch) {
        int cx = ui.tx, cy = ui.ty;
        if (cx < kPadX) cx = kPadX;
        if (cx > kPadX + kPadW - 1) cx = kPadX + kPadW - 1;
        if (cy < kPadY) cy = kPadY;
        if (cy > kPadY + kPadH - 1) cy = kPadY + kPadH - 1;
        draw_crosshair(s, cx, cy, kPadX, kPadY, kPadW, kPadH, ui.touching ? pal::amber : pal::amber_dim);
    }
    frame_rect(s, kPadX - 1, kPadY - 1, kPadW + 2, kPadH + 2, ui.touching ? pal::amber : pal::amber_dim);
}

void draw_footer(Surface& s, const UiState& ui) {
    fill_rect(s, 0, kFooterY, s.w, s.h - kFooterY, pal::bg);
    char buf[64];
    int cents = 0;
    note_label(ui.pitch, buf, sizeof(buf), &cents);
    draw_text(s, font_huge, 8, kFooterY + 2, buf, ui.touching ? pal::amber : pal::amber_dim);
    float hz = 440.0f * powf(2.0f, (ui.pitch - 69.0f) / 12.0f);
    snprintf(buf, sizeof(buf), "%.1f Hz", hz);
    draw_text(s, font_medium, 84, kFooterY + 4, buf, pal::text);
    snprintf(buf, sizeof(buf), "%+d ct", cents);
    draw_text(s, font_small, 84, kFooterY + 22, buf, pal::text_dim);

    snprintf(buf, sizeof(buf), "TIMBRE %3.0f%%", ui.timbre * 100.0f);
    draw_text(s, font_small, 176, kFooterY + 3, buf, pal::text_dim);
    draw_hbar(s, 176, kFooterY + 16, 110, 7, ui.timbre, pal::amber, pal::grid);
    snprintf(buf, sizeof(buf), "VOLUME %3.0f%%", ui.volume * 100.0f);
    draw_text(s, font_small, 176, kFooterY + 27, buf, pal::text_dim);
    draw_hbar(s, 176, kFooterY + 40, 110, 7, ui.volume, pal::green, pal::grid);

    const int rx = 300;
    if (ui.have_touch) {
        snprintf(buf, sizeof(buf), "TOUCH %3d,%3d %s", ui.tx, ui.ty, ui.touching ? "DOWN" : "UP");
        draw_text(s, font_small, rx, kFooterY + 3, buf, pal::text);
        snprintf(buf, sizeof(buf), "RAW   %4d,%4d", ui.raw_x, ui.raw_y);
        draw_text(s, font_small, rx, kFooterY + 16, buf, pal::text_dim);
    } else {
        draw_text(s, font_small, rx, kFooterY + 3, "TOUCH --", pal::text_dim);
    }
    if (ui.last_key >= 0) {
        snprintf(buf, sizeof(buf), "KEY   %s (%d) %s", Input::key_name(ui.last_key), ui.last_key,
                 ui.last_key_state);
        draw_text(s, font_small, rx, kFooterY + 29, buf, pal::text);
    } else {
        draw_text(s, font_small, rx, kFooterY + 29, "KEY   --", pal::text_dim);
    }
    draw_text(s, font_small, rx, kFooterY + 42, "ESC=EXIT  UP/DOWN=VOLUME", pal::green);
}

bool write_ppm(const char* path, const Surface& s) {
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    fprintf(f, "P6\n%d %d\n255\n", s.w, s.h);
    for (int i = 0; i < s.w * s.h; ++i) {
        unsigned char rgb3[3] = {(unsigned char)(s.px[i] >> 16), (unsigned char)(s.px[i] >> 8),
                                 (unsigned char)s.px[i]};
        fwrite(rgb3, 1, 3, f);
    }
    return fclose(f) == 0;
}

void usage() {
    printf(
        "fragments-proto " FRAGMENTS_VERSION " - FRAGMENTS hardware validation prototype\n"
        "\n"
        "  (no options)         run the XY-pad prototype; ESC exits\n"
        "  --info               print framebuffer / input / audio configuration and exit\n"
        "  --calibrate          calibrate the touchscreen (5 targets), save, then run\n"
        "  --selftest           check the calibration maths and file handling, then exit\n"
        "  --timeout SEC        exit automatically after SEC seconds\n"
        "  --demo               simulate a moving touch (remote smoke test)\n"
        "  --mute               compute the voice but output silence\n"
        "  --no-grab            do not grab the input devices exclusively\n"
        "  --device NAME        ALSA device (default hw:0,0)\n"
        "  --rate HZ            sample rate (default 44100)\n"
        "  --period FRAMES      ALSA period size (default 256)\n"
        "  --periods N          periods per buffer (default 4)\n"
        "  --cal X0,X1,Y0,Y1    touch calibration: raw value at left,right,top,bottom edge\n"
        "  --fb PATH            framebuffer device (default /dev/fb0)\n"
        "  --screenshot FILE    write the last frame as a PPM image on exit\n"
        "  --restore-tty        force the current virtual terminal back to text mode\n");
}

bool parse_args(int argc, char** argv, Options& o) {
    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        const char* v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--info")) o.info = true;
        else if (!strcmp(a, "--restore-tty")) o.restore_tty = true;
        else if (!strcmp(a, "--calibrate")) o.calibrate = true;
        else if (!strcmp(a, "--selftest")) o.selftest = true;
        else if (!strcmp(a, "--no-grab")) o.grab = false;
        else if (!strcmp(a, "--demo")) o.demo = true;
        else if (!strcmp(a, "--mute")) o.mute = true;
        else if (!strcmp(a, "--timeout") && v) { o.timeout = atof(v); ++i; }
        else if (!strcmp(a, "--device") && v) { o.audio.device = v; ++i; }
        else if (!strcmp(a, "--rate") && v) { o.audio.rate = (unsigned)atoi(v); ++i; }
        else if (!strcmp(a, "--period") && v) { o.audio.period = (unsigned)atoi(v); ++i; }
        else if (!strcmp(a, "--periods") && v) { o.audio.periods = (unsigned)atoi(v); ++i; }
        else if (!strcmp(a, "--fb") && v) { o.fbdev = v; ++i; }
        else if (!strcmp(a, "--screenshot") && v) { o.screenshot = v; ++i; }
        else if (!strcmp(a, "--cal") && v) {
            if (sscanf(v, "%d,%d,%d,%d", &o.cal.x0, &o.cal.x1, &o.cal.y0, &o.cal.y1) != 4) {
                fprintf(stderr, "--cal expects X0,X1,Y0,Y1\n");
                return false;
            }
            o.cal.swap_xy = false;
            o.have_cal = true;
            ++i;
        } else if (!strcmp(a, "--help") || !strcmp(a, "-h")) { usage(); exit(0); }
        else { fprintf(stderr, "unknown or incomplete option: %s\n\n", a); usage(); return false; }
    }
    if (o.audio.rate < 8000 || o.audio.rate > 192000 || o.audio.period < 32 ||
        o.audio.period > 8192 || o.audio.periods < 2 || o.audio.periods > 32) {
        fprintf(stderr, "audio parameters out of range\n");
        return false;
    }
    return true;
}

// Calibration precedence: --cal on the command line, then the saved file,
// then the built-in default.
void apply_calibration(Input& in, const Options& o) {
    char path[256];
    touch_calibration_path(path, sizeof(path));
    TouchCalibration c;
    if (o.have_cal) {
        in.set_calibration(o.cal);
        g_cal_source = "command line";
    } else if (load_touch_calibration(path, &c)) {
        in.set_calibration(c);
        g_cal_source = "saved calibration file";
    }
}

// No hardware needed: fit a known calibration back from synthetic taps, and
// round-trip it through the config file format.
int run_selftest() {
    int failures = 0;
    const int W = 480, H = 272;
    const TouchCalibration truth = {3980, 226, 3564, 343, false};
    const int px[5] = {40, 439, 439, 40, 240}, py[5] = {40, 40, 231, 231, 136};
    int rx[5], ry[5];
    for (int i = 0; i < 5; ++i) {
        rx[i] = truth.x0 + (int)lrint((double)px[i] * (truth.x1 - truth.x0) / (W - 1));
        ry[i] = truth.y0 + (int)lrint((double)py[i] * (truth.y1 - truth.y0) / (H - 1));
    }
    TouchCalibration fit;
    float err = 99;
    bool ok = fit_touch_calibration(rx, ry, px, py, 5, W, H, &fit, &err) &&
              abs(fit.x0 - truth.x0) <= 4 && abs(fit.x1 - truth.x1) <= 4 &&
              abs(fit.y0 - truth.y0) <= 6 && abs(fit.y1 - truth.y1) <= 6 && err < 1.0f;
    printf("  %s  fit recovers a known calibration (x %d->%d y %d->%d, residual %.2f px)\n",
           ok ? "PASS" : "FAIL", fit.x0, fit.x1, fit.y0, fit.y1, err);
    failures += !ok;

    // a constant 12 px finger offset must be absorbed completely
    for (int i = 0; i < 5; ++i) {
        rx[i] = truth.x0 + (int)lrint((double)(px[i] + 12) * (truth.x1 - truth.x0) / (W - 1));
        ry[i] = truth.y0 + (int)lrint((double)(py[i] - 12) * (truth.y1 - truth.y0) / (H - 1));
    }
    ok = fit_touch_calibration(rx, ry, px, py, 5, W, H, &fit, &err) && err < 1.0f &&
         fit.x0 != truth.x0 && fit.y0 != truth.y0;
    printf("  %s  fit absorbs a constant 12 px offset (residual %.2f px)\n", ok ? "PASS" : "FAIL", err);
    failures += !ok;

    const int same[5] = {1000, 1000, 1000, 1000, 1000};
    ok = !fit_touch_calibration(same, same, px, py, 5, W, H, &fit, &err);
    printf("  %s  degenerate taps are refused\n", ok ? "PASS" : "FAIL");
    failures += !ok;

    char path[256];
    snprintf(path, sizeof(path), "%s/.config/fragments/.selftest-touch.cal", home_dir());
    const TouchCalibration w = {3901, 310, 3477, 401, false};
    TouchCalibration r = {0, 0, 0, 0, true};
    ok = save_touch_calibration(path, w) && load_touch_calibration(path, &r) && r.x0 == w.x0 &&
         r.x1 == w.x1 && r.y0 == w.y0 && r.y1 == w.y1 && !r.swap_xy;
    printf("  %s  calibration file round-trips\n", ok ? "PASS" : "FAIL");
    failures += !ok;

    FILE* f = fopen(path, "w");
    if (f) { fprintf(f, "version 1\nx0 100\n"); fclose(f); }
    ok = !load_touch_calibration(path, &r);
    printf("  %s  truncated calibration file is rejected\n", ok ? "PASS" : "FAIL");
    failures += !ok;
    unlink(path);
    return failures ? 1 : 0;
}

int run_info(const Options& o) {
    char err[256];
    int rc = 0;
    print_system(stdout);

    Framebuffer fb;
    if (fb.open(o.fbdev, err, sizeof(err))) print_fb(stdout, fb.info());
    else { printf("framebuffer   : ERROR %s\n", err); rc = 1; }

    Input in;
    in.open(false, fb.is_open() ? fb.info().xres : 480, fb.is_open() ? fb.info().yres : 272);
    apply_calibration(in, o);
    print_input(stdout, in);
    if (!in.has_touch()) { printf("input         : WARNING no touchscreen found\n"); rc = 1; }
    if (!in.has_keyboard()) { printf("input         : WARNING no keyboard found\n"); rc = 1; }

    AudioOutput audio;
    TestVoice voice;
    if (audio.start(o.audio, &voice, err, sizeof(err))) {
        usleep(300000);  // a few blocks of silence, enough to see the scheduling class
        print_audio(stdout, audio.stats());
        audio.stop();
    } else {
        printf("audio         : ERROR %s\n", err);
        rc = 1;
    }
    printf("data dir      : %s/.local/share/fragments\n", home_dir());
    printf("config dir    : %s/.config/fragments\n", home_dir());
    return rc;
}

}  // namespace

int main(int argc, char** argv) {
    Options opt;
    if (!parse_args(argc, argv, opt)) return 2;
    if (opt.restore_tty) return Console::force_text_mode();
    if (opt.selftest) return run_selftest();
    if (opt.info) return run_info(opt);

    char err[256];
    Console console;
    console.install_signal_handlers();

    Framebuffer fb;
    if (!fb.open(opt.fbdev, err, sizeof(err))) {
        fprintf(stderr, "fragments-proto: %s\n", err);
        return 1;
    }
    Surface& s = fb.surface();

    const bool have_console = console.enter_graphics();

    Input input;
    input.open(opt.grab, s.w, s.h);
    apply_calibration(input, opt);

    UiState ui;
    memset(&ui, 0, sizeof(ui));
    ui.pitch = 60.0f;
    ui.volume = 0.30f;
    ui.last_key = -1;
    ui.last_key_state = "";

    // ---- optional touchscreen calibration, before any sound is running ----
    char cal_note[128] = "";
    CalPoints cal_points;
    memset(&cal_points, 0, sizeof(cal_points));
    if (opt.calibrate) {
        if (!input.has_touch()) {
            snprintf(cal_note, sizeof(cal_note), "no touchscreen found");
            snprintf(ui.message, sizeof(ui.message), "NO TOUCHSCREEN FOUND");
        } else {
            TouchCalibration nc;
            const CalResult r = run_calibration(fb, input, &nc, &cal_points);
            if (r == kCalOk) {
                char path[256];
                touch_calibration_path(path, sizeof(path));
                input.set_calibration(nc);
                if (save_touch_calibration(path, nc)) {
                    g_cal_source = "calibrated in this run, saved";
                    snprintf(cal_note, sizeof(cal_note), "saved to %s, fit residual %.1f px", path,
                             cal_points.max_err_px);
                    snprintf(ui.message, sizeof(ui.message), "CALIBRATION SAVED - TRY THE TARGETS");
                    ui.message_is_notice = true;
                } else {
                    g_cal_source = "calibrated in this run, NOT saved";
                    snprintf(cal_note, sizeof(cal_note), "fit ok (%.1f px) but could not write %s",
                             cal_points.max_err_px, path);
                    snprintf(ui.message, sizeof(ui.message), "CALIBRATED, BUT COULD NOT SAVE");
                }
            } else if (r == kCalRejected) {
                snprintf(cal_note, sizeof(cal_note),
                         "rejected: taps did not match the targets (residual %.1f px); old values kept",
                         cal_points.max_err_px);
                snprintf(ui.message, sizeof(ui.message), "CALIBRATION REJECTED - OLD VALUES KEPT");
            } else {
                snprintf(cal_note, sizeof(cal_note), "cancelled after %d of %d targets; old values kept",
                         cal_points.n, (int)CalPoints::kCount);
                snprintf(ui.message, sizeof(ui.message), "CALIBRATION CANCELLED");
                ui.message_is_notice = true;
            }
        }
    }

    AudioOutput audio;
    TestVoice voice;
    const bool audio_ok = audio.start(opt.audio, &voice, err, sizeof(err));
    char audio_err[256] = "";
    if (!audio_ok) {
        snprintf(audio_err, sizeof(audio_err), "%s", err);
        snprintf(ui.message, sizeof(ui.message), "AUDIO UNAVAILABLE - SEE LOG");
        ui.message_is_notice = false;
    }
    voice.set_volume(ui.volume);
    voice.set_mute(opt.mute);

    // Never trap the user: without a keyboard there is no ESC, so self-limit.
    double timeout = opt.timeout;
    if (!input.has_keyboard() && timeout <= 0 && !opt.demo) {
        timeout = 30;
        snprintf(ui.message, sizeof(ui.message), "NO KEYBOARD - EXITING IN 30 S");
        ui.message_is_notice = false;
    }
    if (opt.demo && timeout <= 0) timeout = 10;

    RunLog log;
    const double t_start = now_seconds();
    double t_last_present = 0, t_last_stats = 0, last_draw_ms = 0;
    bool dirty = true, header_dirty = true;
    const double frame_interval = 1.0 / 30.0;
    const char* exit_reason = "unknown";
    bool running = true;

    fill_rect(s, 0, 0, s.w, s.h, pal::bg);

    while (running) {
        const double now = now_seconds();
        if (g_quit_signal) { exit_reason = "signal"; break; }
        if (timeout > 0 && now - t_start >= timeout) { exit_reason = "timeout"; break; }

        // ---- demo: synthetic touch along a Lissajous path, gated on/off ----
        if (opt.demo) {
            const double t = now - t_start;
            const bool on = fmod(t, 2.0) < 1.6;
            ui.tx = kPadX + kPadW / 2 + (int)(0.45 * kPadW * sin(t * 1.3));
            ui.ty = kPadY + kPadH / 2 + (int)(0.45 * kPadH * sin(t * 2.1));
            ui.raw_x = ui.raw_y = 0;
            ui.have_touch = true;
            ui.touching = on;
            dirty = true;
        }

        // ---- input ----
        InputEvent ev[64];
        const int n = input.read_events(ev, 64);
        for (int i = 0; i < n; ++i) {
            const InputEvent& e = ev[i];
            switch (e.type) {
                case InputEvent::TouchDown:
                case InputEvent::TouchMove:
                    if (e.type == InputEvent::TouchDown) {
                        if (ui.message_is_notice) ui.message[0] = 0;
                        if (log.touch_downs < RunLog::kMaxTouches) {
                            log.touches[log.touch_downs].raw_x = e.raw_x;
                            log.touches[log.touch_downs].raw_y = e.raw_y;
                            log.touches[log.touch_downs].x = e.x;
                            log.touches[log.touch_downs].y = e.y;
                        }
                        ++log.touch_downs;
                    } else {
                        ++log.touch_moves;
                    }
                    if (e.raw_x < log.raw_min_x) log.raw_min_x = e.raw_x;
                    if (e.raw_x > log.raw_max_x) log.raw_max_x = e.raw_x;
                    if (e.raw_y < log.raw_min_y) log.raw_min_y = e.raw_y;
                    if (e.raw_y > log.raw_max_y) log.raw_max_y = e.raw_y;
                    ui.have_touch = true;
                    ui.touching = true;
                    ui.tx = e.x; ui.ty = e.y;
                    ui.raw_x = e.raw_x; ui.raw_y = e.raw_y;
                    dirty = true;
                    break;
                case InputEvent::TouchUp:
                    ++log.touch_ups;
                    ui.touching = false;
                    dirty = true;
                    break;
                case InputEvent::KeyDown:
                case InputEvent::KeyRepeat:
                case InputEvent::KeyUp:
                    ++log.key_events;
                    ui.last_key = e.key;
                    ui.last_key_state = e.type == InputEvent::KeyUp ? "UP"
                                      : e.type == InputEvent::KeyRepeat ? "REPEAT" : "DOWN";
                    if (e.type == InputEvent::KeyDown && log.nkeys < RunLog::kMaxKeys)
                        log.keys[log.nkeys++] = e.key;
                    if (e.type != InputEvent::KeyUp) {
                        if (e.key == KEY_ESC) { exit_reason = "ESC"; running = false; }
                        if (e.key == KEY_UP) ui.volume += 0.05f;
                        if (e.key == KEY_DOWN) ui.volume -= 0.05f;
                        if (ui.volume < 0.0f) ui.volume = 0.0f;
                        if (ui.volume > 1.0f) ui.volume = 1.0f;
                    }
                    dirty = true;
                    break;
            }
        }
        if (!running) break;

        // ---- map the touch to sound parameters ----
        if (ui.have_touch) {
            float fx = (float)(ui.tx - kPadX) / (float)(kPadW - 1);
            float fy = 1.0f - (float)(ui.ty - kPadY) / (float)(kPadH - 1);
            if (fx < 0.0f) fx = 0.0f;
            if (fx > 1.0f) fx = 1.0f;
            if (fy < 0.0f) fy = 0.0f;
            if (fy > 1.0f) fy = 1.0f;
            ui.pitch = kNoteLo + fx * (kNoteHi - kNoteLo);
            ui.timbre = fy;
        }
        voice.set_pitch(ui.pitch);
        voice.set_timbre(ui.timbre);
        voice.set_volume(ui.volume);
        voice.set_gate(ui.touching);

        // ---- draw (at most 30 fps, and only when something changed) ----
        if (now - t_last_stats >= 0.5) { header_dirty = true; t_last_stats = now; }
        if ((dirty || header_dirty) && now - t_last_present >= frame_interval) {
            const double d0 = now_seconds();
            if (header_dirty) draw_header(s, audio.stats(), audio_ok, last_draw_ms);
            if (dirty) { draw_pad(s, ui); draw_footer(s, ui); }
            fb.present();
            const double d = now_seconds() - d0;
            last_draw_ms = d * 1000.0;
            log.draw_total += d;
            if (d > log.draw_max) log.draw_max = d;
            ++log.frames;
            dirty = header_dirty = false;
            t_last_present = now;
        }

        // ---- wait for input or the next deadline ----
        struct pollfd pfd[Input::kMaxDevices];
        const int nfd = input.poll_fds(pfd, Input::kMaxDevices);
        int wait_ms = 100;
        if (dirty || header_dirty || opt.demo) {
            double remain = frame_interval - (now_seconds() - t_last_present);
            wait_ms = remain > 0 ? (int)(remain * 1000.0) + 1 : 0;
        }
        poll(pfd, nfd, wait_ms);
    }

    // ---- orderly shutdown: sound first, then screen, input, console ----
    if (opt.screenshot) write_ppm(opt.screenshot, s);
    const double run_seconds = now_seconds() - t_start;
    voice.set_gate(false);
    const AudioStats st = audio.stats();
    audio.stop();
    fb.clear_device();
    const FbInfo fbinfo = fb.info();

    char logpath[256];
    snprintf(logpath, sizeof(logpath), "%s/.local/share/fragments/logs", home_dir());
    mkdirs(logpath);
    snprintf(logpath, sizeof(logpath), "%s/.local/share/fragments/logs/proto-last.log", home_dir());
    FILE* out[2] = {fopen(logpath, "w"), NULL};

    // The summary is printed to the terminal only after the console is restored.
    for (int pass = 0; pass < 2; ++pass) {
        FILE* f = out[pass];
        if (pass == 1) {
            input.close();
            fb.close();
            console.restore();
            f = stdout;
        }
        if (!f) continue;
        time_t tt = time(NULL);
        char when[32];
        strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", localtime(&tt));
        fprintf(f, "FRAGMENTS hardware prototype run, %s\n", when);
        print_system(f);
        fprintf(f, "console       : %s%s\n", have_console ? console.tty_name() : "none (not on a virtual terminal)",
                have_console ? " (graphics mode while running)" : "");
        print_fb(f, fbinfo);
        if (pass == 0) print_input(f, input);
        if (cal_note[0]) fprintf(f, "calibrate     : %s\n", cal_note);
        if (pass == 0)
            for (int i = 0; i < cal_points.n; ++i)
                fprintf(f, "                target %d at px %d,%d  tapped raw %d,%d\n", i + 1,
                        cal_points.px[i], cal_points.py[i], cal_points.rx[i], cal_points.ry[i]);
        if (audio_ok) { print_audio(f, st); print_audio_run(f, st); }
        else fprintf(f, "audio         : ERROR %s\n", audio_err);
        fprintf(f, "ui            : %u frames in %.1f s, draw avg %.2f ms, max %.2f ms\n", log.frames,
                run_seconds, log.frames ? log.draw_total / log.frames * 1000.0 : 0.0,
                log.draw_max * 1000.0);
        fprintf(f, "touch         : %u down, %u move, %u up\n", log.touch_downs, log.touch_moves,
                log.touch_ups);
        if (log.raw_max_x >= 0)
            fprintf(f, "                raw extremes X %d..%d  Y %d..%d\n", log.raw_min_x,
                    log.raw_max_x, log.raw_min_y, log.raw_max_y);
        if (pass == 0) {
            unsigned nt = log.touch_downs;
            if (nt > (unsigned)RunLog::kMaxTouches) nt = RunLog::kMaxTouches;
            for (unsigned i = 0; i < nt; ++i)
                fprintf(f, "                down #%u raw %d,%d -> px %d,%d\n", i + 1,
                        log.touches[i].raw_x, log.touches[i].raw_y, log.touches[i].x, log.touches[i].y);
        }
        fprintf(f, "keys          : %u events;", log.key_events);
        for (unsigned i = 0; i < log.nkeys; ++i)
            fprintf(f, " %s(%d)", Input::key_name(log.keys[i]), log.keys[i]);
        fprintf(f, "\n");
        fprintf(f, "exit          : %s\n", exit_reason);
        if (pass == 0) fclose(f);
        else fprintf(f, "log           : %s\n", logpath);
    }
    return audio_ok ? 0 : 3;
}

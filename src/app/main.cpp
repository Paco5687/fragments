// FRAGMENTS -- the instrument.
//
// TOUCH, GENERATE and CAPTURE modes; sixteen engines, three pages of effects, presets.
#include <errno.h>
#include <linux/input.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "app/capture_mode.h"
#include "app/generate_mode.h"
#include "app/header.h"
#include "app/touch_mode.h"
#include "audio/sequencer.h"
#include "audio/synth.h"
#include "capture/library.h"
#include "capture/recorder.h"
#include "core/midi_file.h"
#include "core/phrase.h"
#include "core/phrase_store.h"
#include "core/scale.h"
#include "core/settings.h"
#include "core/util.h"
#include "gfx/draw.h"
#include "platform/audio.h"
#include "platform/battery.h"
#include "platform/console.h"
#include "platform/diag.h"
#include "platform/fb.h"
#include "platform/flash_daemon.h"
#include "platform/input.h"
#include "platform/touchcal.h"

#ifndef FRAGMENTS_VERSION
#define FRAGMENTS_VERSION "dev"
#endif

using namespace fr;

namespace {

struct Options {
    bool diagnostics, bench, selftest, restore_tty;
    const char* render_dir;
    const char* data_dir;   // overrides ~/.local/share/fragments (tests)
    bool grab, mute;
    bool old_limiter;       // the output soft clipper used until 2026-11-26, to compare by ear
    int demo;              // -1 off, 0 pad sweep, 1.. = open a panel (for screenshots)
    double timeout;
    const char* screenshot;
    const char* fbdev;
    AudioConfig audio;
    Options()
        : diagnostics(false), bench(false), selftest(false), restore_tty(false), render_dir(NULL),
          data_dir(NULL), grab(true),
          mute(false), old_limiter(false), demo(-1), timeout(0), screenshot(NULL), fbdev("/dev/fb0") {}
};

void usage() {
    printf(
        "fragments " FRAGMENTS_VERSION " - experimental musical instrument for the PocketCHIP\n"
        "\n"
        "  (no options)         run the instrument; ESC exits to the terminal\n"
        "  --diagnostics        report hardware, audio and path configuration, then exit\n"
        "  --bench              measure the CPU cost of the voice and each effect, then exit\n"
        "  --selftest           check scales, settings, presets and output limits, then exit\n"
        "  --timeout SEC        exit automatically after SEC seconds\n"
        "  --render DIR         write each factory sound as a WAV file (no sound card needed)\n"
        "  --demo [N]           self-running test: 0 plays the pad, 1-8 open a TOUCH panel,\n"
        "                       9-12 show the CAPTURE screens, 13-15 the GENERATE screens\n"
        "                       (13 plays a phrase), 16 the engine picker, 17 effects page 2,\n"
        "                       18 effects page 3.\n"
        "                       Nothing is saved but the run log, and nothing is\n"
        "                       recorded unless --data-dir is given\n"
        "  --data-dir DIR       keep recordings, phrases and MIDI exports under DIR\n"
        "                       instead of ~/.local/share/fragments\n"
        "  --mute               compute everything but output silence\n"
        "  --old-limiter        use the output soft clipper the instrument had until\n"
        "                       2026-11-26, which colours every sound, to compare it by\n"
        "                       ear (with --render too)\n"
        "  --no-grab            do not grab the input devices exclusively\n"
        "  --device NAME        ALSA device (default hw:0,0)\n"
        "  --rate HZ            sample rate (default 44100)\n"
        "  --period FRAMES      ALSA period size (default 256)\n"
        "  --periods N          periods per buffer (default 4)\n"
        "  --fb PATH            framebuffer device (default /dev/fb0)\n"
        "  --screenshot FILE    write the last frame as a PPM image on exit\n"
        "  --restore-tty        force the current virtual terminal back to text mode\n");
}

bool parse_args(int argc, char** argv, Options& o) {
    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        const char* v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--diagnostics")) o.diagnostics = true;
        else if (!strcmp(a, "--bench")) o.bench = true;
        else if (!strcmp(a, "--selftest")) o.selftest = true;
        else if (!strcmp(a, "--restore-tty")) o.restore_tty = true;
        else if (!strcmp(a, "--no-grab")) o.grab = false;
        else if (!strcmp(a, "--mute")) o.mute = true;
        else if (!strcmp(a, "--old-limiter")) o.old_limiter = true;
        else if (!strcmp(a, "--demo")) {
            o.demo = 0;
            if (v && v[0] >= '0' && v[0] <= '9') { o.demo = atoi(v); ++i; }
        }
        else if (!strcmp(a, "--render") && v) { o.render_dir = v; ++i; }
        else if (!strcmp(a, "--data-dir") && v) { o.data_dir = v; ++i; }
        else if (!strcmp(a, "--timeout") && v) { o.timeout = atof(v); ++i; }
        else if (!strcmp(a, "--device") && v) { o.audio.device = v; ++i; }
        else if (!strcmp(a, "--rate") && v) { o.audio.rate = (unsigned)atoi(v); ++i; }
        else if (!strcmp(a, "--period") && v) { o.audio.period = (unsigned)atoi(v); ++i; }
        else if (!strcmp(a, "--periods") && v) { o.audio.periods = (unsigned)atoi(v); ++i; }
        else if (!strcmp(a, "--fb") && v) { o.fbdev = v; ++i; }
        else if (!strcmp(a, "--screenshot") && v) { o.screenshot = v; ++i; }
        else if (!strcmp(a, "--version")) { printf("fragments %s\n", FRAGMENTS_VERSION); exit(0); }
        else if (!strcmp(a, "--help") || !strcmp(a, "-h")) { usage(); exit(0); }
        else { fprintf(stderr, "unknown or incomplete option: %s\n\n", a); usage(); return false; }
    }
    if (o.audio.rate < 8000 || o.audio.rate > 192000 || o.audio.period < 32 ||
        o.audio.period > 2048 || o.audio.periods < 2 || o.audio.periods > 32) {
        fprintf(stderr, "audio parameters out of range\n");
        return false;
    }
    return true;
}

const char* g_cal_source = "built-in default (from the X11 configuration)";

void apply_calibration(Input& in) {
    char path[256];
    touch_calibration_path(path, sizeof(path));
    TouchCalibration c;
    if (load_touch_calibration(path, &c)) {
        in.set_calibration(c);
        g_cal_source = "saved calibration file";
    }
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

void data_subdir(const Options& o, const char* name, char* buf, size_t len) {
    if (o.data_dir) snprintf(buf, len, "%s/%s", o.data_dir, name);
    else snprintf(buf, len, "%s/.local/share/fragments/%s", home_dir(), name);
}

void recordings_dir(const Options& o, char* buf, size_t len) { data_subdir(o, "recordings", buf, len); }

CaptureConfig capture_config(const Settings& st) {
    CaptureConfig c;
    c.auto_on = st.auto_capture != 0;
    c.preroll_s = map_cap_preroll(st.cap_preroll);
    c.timeout_s = map_cap_timeout(st.cap_timeout);
    c.threshold_db = map_cap_threshold_db(st.cap_threshold);
    c.min_s = map_cap_min(st.cap_min);
    return c;
}

bool same_config(const CaptureConfig& a, const CaptureConfig& b) {
    return a.auto_on == b.auto_on && a.preroll_s == b.preroll_s && a.timeout_s == b.timeout_s &&
           a.threshold_db == b.threshold_db && a.min_s == b.min_s;
}

// What is being played right now, to be stored beside a take.
void fill_take_info(const Settings& st, const char* mode, int preset, const char* seed, TakeInfo* t) {
    memset(t, 0, sizeof(*t));
    snprintf(t->mode, sizeof(t->mode), "%s", mode);
    snprintf(t->seed, sizeof(t->seed), "%s", seed);
    snprintf(t->engine, sizeof(t->engine), "%s", kEngineInfo[st.engine].name);
    snprintf(t->key, sizeof(t->key), "%s", pitch_class_name(st.root));
    snprintf(t->scale, sizeof(t->scale), "%s", kScales[st.scale].short_name);
    snprintf(t->pitch_mode, sizeof(t->pitch_mode), "%s", pitch_mode_name(st.pitch_mode));
    t->octave = st.octave;
    t->span = st.span;
    t->tempo = st.tempo;
    t->preset = preset + 1;
    settings_to_text(st, t->settings_text, sizeof(t->settings_text));
}

void print_battery(FILE* f, const BatteryStatus& b) {
    if (!b.valid) { fprintf(f, "battery       : no information available\n"); return; }
    fprintf(f, "battery       : %d%%, %s", b.percent,
            b.charging ? "charging" : (b.external_power ? "on external power, not charging" : "on battery"));
    if (b.volts > 0.0f) fprintf(f, ", %.2f V", b.volts);
    fprintf(f, "  [%s]\n", b.source);
}

// ---- --diagnostics ----------------------------------------------------------

int run_diagnostics(const Options& o) {
    char err[256];
    int rc = 0;
    diag_system(stdout, "fragments");

    Framebuffer fb;
    if (fb.open(o.fbdev, err, sizeof(err))) diag_fb(stdout, fb.info());
    else { printf("framebuffer   : ERROR %s\n", err); rc = 1; }

    Input in;
    in.open(false, fb.is_open() ? fb.info().xres : 480, fb.is_open() ? fb.info().yres : 272);
    apply_calibration(in);
    diag_input(stdout, in, g_cal_source);
    if (!in.has_touch()) { printf("input         : WARNING no touchscreen found\n"); rc = 1; }
    if (!in.has_keyboard()) { printf("input         : WARNING no keyboard found\n"); rc = 1; }

    AudioOutput audio;
    Synth synth;
    if (audio.start(o.audio, &synth, err, sizeof(err))) {
        usleep(500000);  // half a second of silence: enough for load and underrun figures
        const AudioStats st = audio.stats();
        audio.stop();
        diag_audio(stdout, st);
        diag_audio_run(stdout, st);
    } else if (audio.device_busy()) {
        // Not a fault: in appliance mode the installed instrument holds the
        // card for as long as it runs.  Reported, untested, without failing.
        printf("audio         : BUSY %s is in use by another program (normally the running "
               "instrument); not tested\n", o.audio.device);
    } else {
        printf("audio         : ERROR %s\n", err);
        rc = 1;
    }
    BatteryStatus batt;
    read_battery(&batt);
    print_battery(stdout, batt);
    const char hs = process_state("ubihealthd");
    printf("flash daemon  : ubihealthd is %s\n",
           hs == 'T' ? "PAUSED (the instrument is playing, or a session ended badly)"
           : hs ? "running normally" : "not found");
    printf("midi          : not implemented yet (phase 8)\n");

    char path[300];
    settings_path(path, sizeof(path));
    printf("settings      : %s%s\n", path, file_exists(path) ? "" : " (not written yet)");
    touch_calibration_path(path, sizeof(path));
    printf("calibration   : %s%s\n", path, file_exists(path) ? "" : " (not written yet)");
    printf("presets       : %s/.local/share/fragments/presets\n", home_dir());
    {
        char dir[300];
        recordings_dir(o, dir, sizeof(dir));
        Library lib;
        lib.set_dir(dir);
        const int n = lib.scan();
        printf("recordings    : %s  (%d takes, %.0f MB)\n", dir, n, (double)lib.total_bytes() / 1048576.0);
    }
    printf("log           : %s/.local/share/fragments/logs/fragments-last.log\n", home_dir());
    return rc;
}

// ---- --bench ----------------------------------------------------------------

int cmp_double(const void* a, const void* b) {
    const double x = *(const double*)a, y = *(const double*)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

void bench_case(const char* name, int engine, int fx_on, int stage_mask, bool gate) {
    enum { kFrames = 256, kBlocks = 860 };  // ~5 s of audio
    static int16_t out[kFrames * 2];
    static double times[kBlocks];
    Synth s;
    s.prepare(44100, kFrames);
    s.set_stage_mask(stage_mask);
    s.set(P_GATE, gate ? 1.0f : 0.0f);
    s.set(P_PITCH, 57.0f);
    s.set(P_VOLUME, 0.6f);
    s.set(P_ENGINE, (float)engine);
    s.set(P_ENGINE_A, 0.5f);
    s.set(P_ENGINE_B, 0.5f);
    s.set(P_ENGINE_C, 0.5f);
    s.set(P_ATTACK, 0.1f);
    s.set(P_RELEASE, 0.4f);
    s.set(P_GLIDE, 0.2f);
    s.set(P_FX_ON, (float)fx_on);
    s.set(P_CUTOFF, 0.55f);
    s.set(P_RESO, 0.5f);
    s.set(P_DRIVE, 0.5f);
    s.set(P_DELAY_TIME, 0.6f);
    s.set(P_DELAY_FB, 0.5f);
    s.set(P_DELAY_MIX, 0.5f);
    s.set(P_CHORUS, 0.5f);
    s.set(P_REVERB, 0.5f);
    s.set(P_FX1, 0.5f);
    s.set(P_FX1_AUX, 0.5f);
    s.set(P_FX2, 0.5f);
    s.set(P_FX2_AUX, 0.5f);
    s.set(P_FX3, 0.5f);
    s.set(P_FX3_AUX, 0.5f);
    s.set(P_FX4, 0.5f);
    s.set(P_FX4_AUX, 0.5f);
    s.set(P_FX5, 0.5f);
    s.set(P_FX5_AUX, 0.5f);
    for (int b = 0; b < kBlocks; ++b) {
        // keep the controls moving so that coefficient updates are included
        s.set(P_PITCH, 57.0f + 12.0f * (float)sin(b * 0.02));
        s.set(P_CUTOFF, 0.55f + 0.3f * (float)sin(b * 0.05));
        const double t0 = now_seconds();
        s.render(out, kFrames, 2);
        times[b] = now_seconds() - t0;
    }
    qsort(times, kBlocks, sizeof(double), cmp_double);
    const double block_s = kFrames / 44100.0;
    // The median ignores blocks that were interrupted by other processes.
    printf("  %-34s %5.2f %%   (worst block %5.1f %%)\n", name, times[kBlocks / 2] / block_s * 100.0,
           times[kBlocks - 1] / block_s * 100.0);
}

float g_bench_out[512];   // where the limiter benchmark writes, so that the work is not optimised away

// The output limiter on its own: both channels of 256-frame blocks, as a
// share of real time (mean of 8600 blocks).  peak 0.5 stays below the knee;
// peak 1.2 puts 60 % of the samples above it.
void bench_limiter(const char* name, float peak, bool old) {
    enum { kFrames = 256, kLen = 4096, kBlocks = 8600 };
    static float in[kLen];
    for (int i = 0; i < kLen; ++i) in[i] = peak * (float)sin(i * 0.0123);
    const double t0 = now_seconds();
    for (int b = 0; b < kBlocks; ++b) {
        const float* x = in + (b * 2 * kFrames) % kLen;
        if (old) for (int i = 0; i < 2 * kFrames; ++i) g_bench_out[i] = soft_clip(x[i]);
        else for (int i = 0; i < 2 * kFrames; ++i) g_bench_out[i] = output_limit(x[i]);
    }
    const double per_block = (now_seconds() - t0) / kBlocks;
    printf("  %-34s %5.2f %%\n", name, per_block / (kFrames / 44100.0) * 100.0);
}

int run_bench() {
    char name[64];
    printf("CPU cost per stage, as a share of real time (median of 860 blocks of 256 frames):\n");
    bench_case("DRIFT + all effects, default FPU", kEngineDrift, 1, Synth::kStageAll, true);
    enable_fast_float_mode();
    printf("with the FPU in RunFast mode (what the audio thread uses):\n");
    bench_limiter("output limiter, below the knee", 0.5f, false);
    bench_limiter("output limiter, 60 % over the knee", 1.2f, false);
    bench_limiter("old soft clipper (--old-limiter)", 1.2f, true);
    bench_case("idle (no note, asleep)", kEngineDrift, 1, Synth::kStageAll, false);
    for (int e = 0; e < kNumEngines; ++e) {
        snprintf(name, sizeof(name), "%s engine, effects off", kEngineInfo[e].name);
        bench_case(name, e, 0, 0, true);
    }
    bench_case("DRIFT + drive", kEngineDrift, 1, Synth::kStageDrive, true);
    bench_case("DRIFT + filter", kEngineDrift, 1, Synth::kStageFilter, true);
    bench_case("DRIFT + delay", kEngineDrift, 1, Synth::kStageDelay, true);
    bench_case("DRIFT + chorus", kEngineDrift, 1, Synth::kStageChorus, true);
    bench_case("DRIFT + reverb", kEngineDrift, 1, Synth::kStageReverb, true);
    static const int kFxStage[kNumFxSlots] = {Synth::kStageFx1, Synth::kStageFx2, Synth::kStageFx3,
                                              Synth::kStageFx4, Synth::kStageFx5};
    for (int k = 0; k < kNumFxSlots; ++k) {
        snprintf(name, sizeof(name), "DRIFT + %s (FX page %d)", kEffectInfo[k].name, k < kFxPage3First ? 2 : 3);
        bench_case(name, kEngineDrift, 1, kFxStage[k], true);
    }
    bench_case("DRIFT + every effect", kEngineDrift, 1, Synth::kStageAll, true);
    // the module's engines with every effect on: the realistic worst case
    for (int e = kEngineThroat; e < kNumEngines; ++e) {
        snprintf(name, sizeof(name), "%s + every effect", kEngineInfo[e].name);
        bench_case(name, e, 1, Synth::kStageAll, true);
    }
    return 0;
}

// ---- --render ---------------------------------------------------------------

void put_le(FILE* f, unsigned v, int bytes) {
    for (int i = 0; i < bytes; ++i) fputc((v >> (8 * i)) & 0xff, f);
}

// Plays a short phrase through each factory sound, entirely offline, and
// writes it as a WAV file.  Used to check levels and pitch on the development
// server, where nothing can be heard.
int run_render(const char* dir, bool old_limiter) {
    enum { kFrames = 256, kRate = 44100 };
    static int16_t out[kFrames * 2];
    static const int kSteps[8] = {0, 2, 4, 7, 4, 6, 9, 7};
    const double note_s = 0.6, gate_s = 0.45;
    make_dirs(dir);
    enable_fast_float_mode();
    for (int slot = 0; slot < kNumPresets; ++slot) {
        // The module's sounds grow, listen to the past and decay over time:
        // they play the phrase twice and get a longer tail.
        const int notes = slot >= 8 ? 16 : 8;
        const double total_s = slot >= 8 ? 14.0 : 8.0;
        const unsigned blocks = (unsigned)(total_s * kRate / kFrames);
        Settings st;
        settings_defaults(&st);
        factory_preset(slot, &st);
        char name[32], path[300];
        snprintf(name, sizeof(name), "%s", factory_preset_name(slot));
        for (char* c = name; *c; ++c) *c = *c == ' ' ? '-' : (char)(*c | 0x20);
        snprintf(path, sizeof(path), "%s/preset-%d-%s.wav", dir, slot + 1, name);
        FILE* f = fopen(path, "wb");
        if (!f) { fprintf(stderr, "cannot write %s\n", path); return 1; }
        const unsigned data_bytes = blocks * kFrames * 4;
        fwrite("RIFF", 1, 4, f); put_le(f, 36 + data_bytes, 4); fwrite("WAVEfmt ", 1, 8, f);
        put_le(f, 16, 4); put_le(f, 1, 2); put_le(f, 2, 2); put_le(f, kRate, 4);
        put_le(f, kRate * 4, 4); put_le(f, 4, 2); put_le(f, 16, 2);
        fwrite("data", 1, 4, f); put_le(f, data_bytes, 4);

        Synth synth;
        synth.set_old_limiter(old_limiter);
        synth.prepare(kRate, kFrames);
        const Scale& sc = kScales[st.scale];
        const int low = 12 * (st.octave + 1) + st.root;
        // Engines that listen to the instrument's own past (MORPHO, ROOM, NAND,
        // WIRES, FROST) are heard as they are played: after something else.
        // The phrase is played once on preset 1 first, and not written.
        if (st.engine == kEngineMorpho || st.engine == kEngineRoom || st.engine == kEngineNand ||
            st.engine == kEngineWires || st.engine == kEngineFrost) {
            Settings warm;
            settings_defaults(&warm);
            factory_preset(0, &warm);
            warm.root = st.root; warm.scale = st.scale; warm.octave = st.octave;
            apply_settings(warm, synth);
            const unsigned warm_blocks = (unsigned)(5.5 * kRate / kFrames);
            for (unsigned b = 0; b < warm_blocks; ++b) {
                const double t = (double)b * kFrames / kRate;
                const int idx = (int)(t / note_s);
                const bool playing = idx < 8;
                synth.set(P_PITCH, (float)(low + scale_index_to_semitones(sc, kSteps[playing ? idx : 7])));
                synth.set(P_NOTE_ID, (float)(1000 + idx));
                synth.set(P_GATE, playing && fmod(t, note_s) < gate_s ? 1.0f : 0.0f);
                synth.render(out, kFrames, 2);
            }
        }
        int peak = 0;
        for (unsigned b = 0; b < blocks; ++b) {
            const double t = (double)b * kFrames / kRate;
            const int idx = (int)(t / note_s);
            const bool playing = idx < notes;
            const bool gate = playing && fmod(t, note_s) < gate_s;
            // sweep the sound's own Y-axis parameter upwards through the phrase
            if (playing) *y_target_field(&st, st.y_target) = 0.2f + 0.7f * (float)(t / (notes * note_s));
            apply_settings(st, synth);
            synth.set(P_PITCH, (float)(low + scale_index_to_semitones(sc, kSteps[playing ? idx % 8 : 7])));
            synth.set(P_NOTE_ID, (float)idx);
            synth.set(P_GATE, gate ? 1.0f : 0.0f);
            synth.render(out, kFrames, 2);
            for (int i = 0; i < kFrames * 2; ++i) if (abs(out[i]) > peak) peak = abs(out[i]);
            fwrite(out, sizeof(int16_t), kFrames * 2, f);
        }
        fclose(f);
        printf("  %-44s peak %5.1f %% of full scale\n", path, peak / 327.67);
    }
    return 0;
}

// ---- --selftest -------------------------------------------------------------

int g_failures = 0;
void expect(bool ok, const char* what) {
    printf("  %s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_failures;
}

int run_selftest() {
    // scales
    bool ok = true;
    for (int i = 0; i < kNumScales; ++i) {
        const Scale& s = kScales[i];
        ok = ok && s.count >= 5 && s.count <= 12 && s.steps[0] == 0 && strlen(s.short_name) <= 7;
        for (int k = 1; k < s.count; ++k) ok = ok && s.steps[k] > s.steps[k - 1] && s.steps[k] < 12;
    }
    expect(ok, "all 15 scales are ascending, start on the root and fit their buttons");
    const Scale& dor = kScales[kScaleDorian];
    expect(scale_index_to_semitones(dor, 0) == 0 && scale_index_to_semitones(dor, 2) == 3 &&
           scale_index_to_semitones(dor, 7) == 12 && scale_index_to_semitones(dor, 9) == 15,
           "dorian degrees map to the right semitones across octaves");
    expect(scale_index_to_semitones(dor, -1) == -2 && scale_index_to_semitones(dor, -7) == -12 &&
           scale_index_to_semitones(dor, -8) == -14,
           "negative scale indices go down correctly");
    ok = true;
    for (int i = 0; i < kNumScales; ++i)
        for (int idx = -10; idx < 20; ++idx)
            ok = ok && semitones_to_scale_index(kScales[i], scale_index_to_semitones(kScales[i], idx)) == idx;
    expect(ok, "scale index <-> semitone conversion round-trips for every scale");
    char name[8];
    midi_note_name(60, name, sizeof(name));
    bool n1 = !strcmp(name, "C4");
    midi_note_name(61, name, sizeof(name));
    bool n2 = !strcmp(name, "C#4");
    midi_note_name(21, name, sizeof(name));
    expect(n1 && n2 && !strcmp(name, "A0") && fabsf(midi_to_hz(69.0f) - 440.0f) < 0.01f,
           "note names and tuning (C4 = 60, A4 = 440 Hz)");

    // settings
    char path[300];
    snprintf(path, sizeof(path), "%s/.config/fragments/.selftest-state.conf", home_dir());
    Settings a, b;
    settings_defaults(&a);
    a.root = 9; a.scale = kScaleLydian; a.octave = 5; a.span = 3; a.hold = kHoldLatch;
    a.cutoff = 0.375f; a.delay_fb = 0.8125f; a.fx_on = 0;
    a.engine = kEngineDust; a.eng[kEngineDrift][1] = 0.3125f; a.reverb = 0.875f;
    a.eng[kNumEngines - 1][kEngineParams - 1] = 0.6875f; a.fx1 = 0.25f; a.fx2_aux = 0.1875f;
    a.fx3 = 0.5625f; a.fx4_aux = 0.0625f; a.fx5_aux = 0.9375f; a.y_target = kYFx5;
    a.gen_seed = 16777213;
    settings_defaults(&b);
    expect(settings_save(path, a) && settings_load(path, &b) && b.root == 9 &&
           b.scale == kScaleLydian && b.octave == 5 && b.span == 3 && b.hold == kHoldLatch &&
           fabsf(b.cutoff - 0.375f) < 1e-3f && fabsf(b.delay_fb - 0.8125f) < 1e-3f && b.fx_on == 0 &&
           b.engine == kEngineDust && fabsf(b.eng[kEngineDrift][1] - 0.3125f) < 1e-3f &&
           fabsf(b.reverb - 0.875f) < 1e-3f,
           "settings file round-trips");
    expect(fabsf(b.eng[kNumEngines - 1][kEngineParams - 1] - 0.6875f) < 1e-3f && fabsf(b.fx1 - 0.25f) < 1e-3f &&
           fabsf(b.fx2_aux - 0.1875f) < 1e-3f && fabsf(b.fx3 - 0.5625f) < 1e-3f &&
           fabsf(b.fx4_aux - 0.0625f) < 1e-3f && fabsf(b.fx5_aux - 0.9375f) < 1e-3f && b.y_target == kYFx5 &&
           b.gen_seed == 16777213,
           "every engine's controls, effects pages 2 and 3 and the full seed are saved too");
    {
        static char text[kSettingsTextMax];
        const int len = settings_to_text(a, text, sizeof(text));
        int lines = 0;
        for (int i = 0; i < len; ++i) lines += text[i] == '\n';
        // two header lines, the shared fields, three per engine
        char what[128];
        snprintf(what, sizeof(what), "the settings text holds every field with room to spare (%d bytes, %d lines)", len, lines);
        expect(len > 0 && len < kSettingsTextMax / 2 && lines == 2 + 47 + 3 * kNumEngines, what);
        Synth probe;
        expect(probe.engine_count() == (int)kNumEngines && (int)kNumEngines <= (int)Synth::kMaxEngines,
               "the synth has exactly as many engines as the settings know");
    }
    FILE* f = fopen(path, "w");
    if (f) { fprintf(f, "version 1\nroot 99\noctave -4\ncutoff 7.5\nfuture_key 3\nscale 2\n"); fclose(f); }
    settings_defaults(&b);
    expect(settings_load(path, &b) && b.root == 11 && b.octave == 1 && b.cutoff == 1.0f &&
           b.scale == 2 && b.span == 2,
           "out-of-range values are clamped, unknown keys ignored, missing keys keep defaults");
    f = fopen(path, "w");
    if (f) { fprintf(f, "version 1\nshape 0.7\nharm 0.2\ny_target 2\nvolume 0.4\n"); fclose(f); }
    settings_defaults(&b);
    expect(settings_load(path, &b) && b.engine == kEnginePure &&
           fabsf(b.eng[kEnginePure][0] - 0.7f) < 1e-3f && fabsf(b.eng[kEnginePure][1] - 0.2f) < 1e-3f &&
           b.y_target == kYCutoff && fabsf(b.volume - 0.4f) < 1e-3f,
           "a version 1 file is migrated (shape/harm, Y-axis numbering, engine)");
    f = fopen(path, "w");
    if (f) { fprintf(f, "garbage\n"); fclose(f); }
    settings_defaults(&b);
    expect(!settings_load(path, &b) && b.root == 2, "a file without a version line is rejected");
    unlink(path);

    // presets, in a throw-away home directory so real presets are never touched
    {
        char real_home[256], tmp_home[64];
        snprintf(real_home, sizeof(real_home), "%s", home_dir());
        snprintf(tmp_home, sizeof(tmp_home), "/tmp/fragments-selftest-%d", (int)getpid());
        setenv("HOME", tmp_home, 1);
        Settings p1, p2, got;
        settings_defaults(&p1);
        p1.root = 7; p1.scale = kScaleBlues; p1.volume = 0.9f; p1.eng[p1.engine][1] = 0.75f;
        settings_defaults(&p2);
        p2.root = 4; p2.scale = kScaleWholeTone;
        settings_defaults(&got);
        got.volume = 0.25f;
        bool factory = false;
        const bool factory_ok = !preset_exists(2) && preset_load(2, &got, &factory) && factory &&
                                got.engine == kEnginePure && fabsf(got.volume - 0.25f) < 1e-3f &&
                                got.root == 2 && !preset_exists(2);
        expect(factory_ok, "an unsaved slot loads its factory sound, keeps key and volume, writes nothing");
        const bool saved = preset_save(2, p1) && preset_exists(2);
        const bool loaded = preset_load(2, &got, &factory) && !factory && got.root == 7 &&
                            got.scale == kScaleBlues && fabsf(got.eng[got.engine][1] - 0.75f) < 1e-3f;
        expect(saved && loaded, "a saved slot loads the player's own sound");
        expect(fabsf(got.volume - 0.25f) < 1e-3f, "loading a preset keeps the current volume");
        char bak[320];
        preset_path(2, bak, sizeof(bak));
        strncat(bak, ".bak", sizeof(bak) - strlen(bak) - 1);
        Settings old;
        settings_defaults(&old);
        const bool over = preset_save(2, p2) && preset_load(2, &got, &factory) && got.root == 4;
        expect(over && settings_load(bak, &old) && old.root == 7,
               "overwriting a preset keeps the previous version as .bak");
        char cmd[128];
        snprintf(cmd, sizeof(cmd), "rm -rf %s", tmp_home);
        if (system(cmd) != 0) { /* leftover in /tmp is harmless */ }
        setenv("HOME", real_home, 1);
    }

    // the output limiter: untouched below the knee, smooth, bounded, monotonic, NaN-safe
    {
        bool linear = true;
        for (int i = -70000; i <= 70000; ++i) {
            const float x = kLimitKnee * (float)i / 70000.0f;
            if (output_limit(x) != x) linear = false;
        }
        expect(linear, "the output limiter passes everything up to -3.1 dBFS through unchanged, bit for bit");
        bool bounded = true, monotonic = true;
        float last = -1.0f;
        for (int i = -400000; i <= 400000; ++i) {   // -40 .. +40, past the knee and full scale
            const float y = output_limit((float)i * 0.0001f);
            if (!(y >= -1.0f && y <= 1.0f)) bounded = false;
            // where the curve flattens out, single-precision rounding wobbles by one step (6e-8)
            if (y < last - 1e-6f) monotonic = false;
            if (y > last) last = y;
        }
        const bool specials = output_limit(HUGE_VALF) == 1.0f && output_limit(-HUGE_VALF) == -1.0f &&
                              output_limit(3.0e38f) == 1.0f && output_limit(-1.6f) == -1.0f &&
                              output_limit(nanf("")) == 0.0f && output_limit(-nanf("")) == 0.0f;
        expect(bounded && monotonic && specials,
               "it never goes beyond full scale or folds back; infinity is full scale and NaN silence");
        // continuous slope and curvature at the knee: 0.01 above it the curve
        // is 3.3e-6 from the straight line (a knee whose curvature jumped would
        // be about 100 times further off there, a hard knee 3000 times)
        float dev = 0.0f;
        for (int i = 1; i <= 100; ++i) {
            const float x = kLimitKnee + 0.0001f * (float)i;
            const float d = fabsf(output_limit(x) - x);
            if (d > dev) dev = d;
        }
        char what[128];
        snprintf(what, sizeof(what), "the knee is smooth: 0.01 above it the curve is %.1e from a straight line (limit 1e-5)",
                 (double)dev);
        expect(dev < 1e-5f, what);
        // a take playing back is added to the live sound: either alone passes
        // unchanged, a sum within the knee too, the sum never falls as an input
        // rises and never goes beyond full scale
        bool alone = true, exact = true, rising = true, within = true;
        for (int32_t a = -32000; a <= 32000; ++a)
            if (limit_mix16(a, 0) != a || limit_mix16(0, a) != a) alone = false;
        for (int32_t a = -32000; a <= 32000; a += 500) {
            int prev = -32768;
            for (int32_t b = -32000; b <= 32000; ++b) {
                const int32_t s = a + b;
                const int y = limit_mix16(a, b);
                if (s >= -22400 && s <= 22400 && y != s) exact = false;
                if (y < prev) rising = false;
                if (y < -32000 || y > 32000) within = false;
                prev = y;
            }
        }
        expect(alone && exact && rising && within,
               "a take mixed into the live sound: either alone unchanged, coinciding peaks bent over, never beyond full scale");
    }

    // synth sanity for every engine: bounded output, silence when idle
    static int16_t out[512];
    for (int e = 0; e < kNumEngines; ++e) {
        Synth s;
        s.prepare(44100, 256);
        s.set(P_ENGINE, (float)e);
        s.set(P_GATE, 1.0f); s.set(P_VOLUME, 1.0f); s.set(P_FX_ON, 1.0f); s.set(P_DRIVE, 1.0f);
        s.set(P_RESO, 1.0f); s.set(P_CUTOFF, 0.5f); s.set(P_DELAY_FB, 1.0f); s.set(P_DELAY_MIX, 1.0f);
        s.set(P_ENGINE_A, 1.0f); s.set(P_ENGINE_B, 1.0f); s.set(P_ENGINE_C, 1.0f); s.set(P_ATTACK, 0.0f);
        s.set(P_CHORUS, 1.0f); s.set(P_REVERB, 1.0f);
        s.set(P_FX1, 1.0f); s.set(P_FX1_AUX, 1.0f); s.set(P_FX2, 1.0f); s.set(P_FX2_AUX, 1.0f);
        s.set(P_FX3, 1.0f); s.set(P_FX3_AUX, 1.0f); s.set(P_FX4, 1.0f); s.set(P_FX4_AUX, 1.0f);
        s.set(P_FX5, 1.0f); s.set(P_FX5_AUX, 1.0f);
        int peak = 0;
        bool sound = false, differs = false;
        for (int blk = 0; blk < 1500; ++blk) {   // ~8.7 s, the controls set above at maximum (the filter half open, attack 0)
            s.set(P_PITCH, 40.0f + (float)(blk % 60));
            s.set(P_NOTE_ID, (float)(blk / 100));
            s.render(out, 256, 2);
            for (int i = 0; i < 512; i += 2) {
                const int l = abs(out[i]), r = abs(out[i + 1]);
                if (l > peak) peak = l;
                if (r > peak) peak = r;
                if (l > 1000) sound = true;
                if (out[i] != out[i + 1]) differs = true;
            }
        }
        char what[96];
        snprintf(what, sizeof(what), "%s: full drive, resonance, feedback and effects for 8 s stay within full scale, in stereo",
                 kEngineInfo[e].name);
        expect(sound && differs && peak <= 32000, what);
        s.set(P_GATE, 0.0f); s.set(P_DELAY_FB, 0.3f); s.set(P_RELEASE, 0.0f); s.set(P_REVERB, 0.3f);
        // every effect, including pages 2 and 3, must let go within a minute
        for (int blk = 0; blk < 12000; ++blk) {
            s.render(out, 256, 2);
            if (blk > 400 && !s.awake()) break;
        }
        int tail = 0;
        for (int i = 0; i < 512; ++i) if (abs(out[i]) > tail) tail = abs(out[i]);
        snprintf(what, sizeof(what), "%s: after release, echoes, reverb and FX pages 2-3 decay to exact silence",
                 kEngineInfo[e].name);
        expect(tail == 0, what);
    }
    // phrase generator: deterministic, in range, every strategy musical enough to keep
    {
        GenParams g;
        g.strategy = kStratMotif; g.length = 16; g.span = 14; g.density = 0.55f; g.complexity = 0.35f;
        g.repetition = 0.6f; g.range = 0.35f; g.note_len = 0.45f; g.chaos = 0.3f;
        Phrase a, b, c;
        phrase_generate(&a, g, 1977);
        phrase_generate(&b, g, 1977);
        phrase_generate(&c, g, 1978);
        expect(phrase_equal(a, b) && !phrase_equal(a, c), "the same seed gives the same phrase; another seed, another phrase");
        bool in_range = true, enough = true, starts = true, no_overlap = true;
        int distinct_total = 0;
        for (int strat = 0; strat < kNumStrategies; ++strat) {
            for (int len = 8; len <= 32; len *= 2) {
                for (uint32_t seed = 1; seed <= 40; ++seed) {
                    g.strategy = strat; g.length = len;
                    Phrase p;
                    phrase_generate(&p, g, seed * 7919u);
                    if (p.length != len || !p.steps[0].len) starts = false;
                    if (phrase_note_count(p) < 2) enough = false;
                    bool seen[64] = {false};
                    for (int i = 0; i < p.length; ++i) {
                        const Step& st = p.steps[i];
                        if (!st.len) continue;
                        if (st.degree < 0 || st.degree > g.span) in_range = false;
                        seen[st.degree & 63] = true;
                        for (int k = 1; k < st.len; ++k)
                            if (i + k >= p.length || p.steps[i + k].len) no_overlap = false;
                    }
                    for (int d = 0; d < 64; ++d) distinct_total += seen[d] ? 1 : 0;
                }
            }
        }
        expect(in_range, "600 phrases: every note is inside the chosen range");
        expect(starts && enough && no_overlap, "600 phrases: each starts on a note, has at least two, and no note overlaps the next");
        expect(distinct_total > 600 * 3, "phrases use more than a couple of pitches on average");

        g.strategy = kStratWalk; g.length = 16;
        phrase_generate(&a, g, 4242);
        b = a;
        phrase_mutate(&b, g, 1);
        c = a;
        phrase_mutate(&c, g, 1);
        Phrase d = a;
        phrase_mutate(&d, g, 2);
        int diff = 0;
        for (int i = 0; i < 16; ++i)
            diff += (a.steps[i].len != b.steps[i].len || (a.steps[i].len && a.steps[i].degree != b.steps[i].degree)) ? 1 : 0;
        expect(!phrase_equal(a, b) && phrase_equal(b, c) && diff <= 8 && phrase_note_count(b) >= 2,
               "mutation changes a little, repeatably, and keeps the phrase alive");
        expect(!phrase_equal(b, d), "a second mutation is different from the first");
        c = a;
        phrase_transpose(&c, 2, g.span);
        bool shifted = true;
        for (int i = 0; i < 16; ++i)
            if (a.steps[i].len && a.steps[i].degree + 2 <= g.span && c.steps[i].degree != a.steps[i].degree + 2) shifted = false;
        expect(shifted && phrase_note_count(c) == phrase_note_count(a), "transposing moves every note by scale steps");

        char text[2048];
        phrase_to_text(a, text, sizeof(text));
        expect(phrase_from_text(text, &c) && phrase_equal(a, c) && c.seed == a.seed && !phrase_from_text("junk\n", &c),
               "a phrase survives being written as text and read back");

        // the same indices in another mode: only the pitches change
        const int dor = 50 + scale_index_to_semitones(kScales[kScaleDorian], 2);
        const int lyd = 50 + scale_index_to_semitones(kScales[kScaleLydian], 2);
        expect(dor == 53 && lyd == 54, "one phrase, two modes: the third step is F in D Dorian and F# in D Lydian");

        // MIDI file
        unsigned char mid[1024];
        const size_t mlen = midi_build(a, 50, kScales[kScaleDorian], 120, mid, sizeof(mid));
        bool ok = mlen > 30 && !memcmp(mid, "MThd", 4) && !memcmp(mid + 14, "MTrk", 4) && mid[9] == 0 &&
                  mid[12] == 0 && mid[13] == 96;
        const size_t track_len = ok ? ((size_t)mid[18] << 24 | (size_t)mid[19] << 16 | (size_t)mid[20] << 8 | mid[21]) : 0;
        ok = ok && track_len + 22 == mlen;
        int ons = 0, offs = 0;
        unsigned ticks = 0, tempo_us = 0;
        bool ended = false;
        for (size_t at = 22; ok && at < mlen && !ended;) {
            unsigned delta = 0;
            while (at < mlen) { const unsigned char ch = mid[at++]; delta = (delta << 7) | (ch & 0x7f); if (!(ch & 0x80)) break; }
            ticks += delta;
            const unsigned char status = mid[at++];
            if (status == 0xff) {
                const unsigned char type = mid[at++];
                const unsigned char n = mid[at++];
                if (type == 0x51) tempo_us = (unsigned)mid[at] << 16 | (unsigned)mid[at + 1] << 8 | mid[at + 2];
                if (type == 0x2f) ended = true;
                at += n;
            } else if (status == 0x90) { ++ons; ok = ok && mid[at] >= 50 && mid[at] <= 50 + 24 && mid[at + 1] > 0; at += 2; }
            else if (status == 0x80) { ++offs; at += 2; }
            else ok = false;
        }
        expect(ok && ended && ons == phrase_note_count(a) && offs == ons && ticks == 16 * 24 && tempo_us == 500000,
               "MIDI export: valid file, one note per step note, right length and tempo");

        // sequencer timing, offline: 120 BPM = 5512.5 samples a step
        Synth syn;
        Sequencer seq(&syn);
        seq.prepare(44100, 256);
        seq.set_phrase(a);
        seq.set_tempo(120);
        seq.set_key(50, kScaleDorian);
        syn.set(P_VOLUME, 0.8f); syn.set(P_ATTACK, 0.0f); syn.set(P_RELEASE, 0.2f);
        static int16_t blk[512];
        seq.set_playing(true);
        bool steps_ok = true, heard = false;
        unsigned long total = 0;
        unsigned loops_before = 99;
        while (total < 88200 + 512) {
            seq.render(blk, 256, 2);
            total += 256;
            for (int i = 0; i < 512; ++i) if (abs(blk[i]) > 2000) heard = true;
            // The step containing the last sample rendered -- or, because the
            // sequencer never renders slivers shorter than 16 samples, the
            // one containing the sample 16 earlier.
            const int now_step = (int)((double)(total - 1) / 5512.5) % 16;
            const int late_step = (int)((double)(total - 17) / 5512.5) % 16;
            // ... or the next one, when a step boundary falls on a half sample
            // and is rounded down to start one sample early.
            const int early_step = (int)((double)total / 5512.5) % 16;
            if (seq.step() != now_step && seq.step() != late_step && seq.step() != early_step) {
                if (steps_ok) printf("        (first mismatch at sample %lu: step %d, expected %d or %d)\n", total, seq.step(), late_step, now_step);
                steps_ok = false;
            }
            if (total == 88064) loops_before = seq.loops();     // one block short of a full pass
        }
        if (!(heard && loops_before == 0 && seq.loops() == 1))
            printf("        (heard %d, loops one block before the wrap %u, loops after %u)\n", (int)heard, loops_before, seq.loops());
        expect(steps_ok && heard && loops_before == 0 && seq.loops() == 1,
               "sequencer: every step starts within -1..+16 samples of its time and the loop wraps on time");
        seq.set_playing(false);
        seq.render(blk, 256, 2);
        expect(seq.step() == -1 && syn.get(P_GATE) == 0.0f, "stopping the sequencer releases the note");

        // phrase slots
        char pdir[96];
        snprintf(pdir, sizeof(pdir), "/tmp/fragments-selftest-%d/phrases", (int)getpid());
        Settings s1, s2;
        settings_defaults(&s1);
        s1.root = 9; s1.scale = kScaleLydian; s1.tempo = 133; s1.volume = 0.9f;
        settings_defaults(&s2);
        s2.volume = 0.2f;
        const bool empty = !phrase_slot_exists(pdir, 3) && !phrase_load(pdir, 3, &c, &s2);
        const bool saved = phrase_save(pdir, 3, a, s1) && phrase_slot_exists(pdir, 3);
        const bool loaded = phrase_load(pdir, 3, &c, &s2) && phrase_equal(a, c) && s2.root == 9 &&
                            s2.scale == kScaleLydian && s2.tempo == 133 && fabsf(s2.volume - 0.2f) < 1e-3f;
        expect(empty && saved && loaded, "a phrase slot stores the notes with the key, scale and tempo, and keeps your volume");
    }

    // capture: automatic takes, pre-roll, short bursts ignored, manual takes, library, playback
    {
        char dir[96];
        snprintf(dir, sizeof(dir), "/tmp/fragments-selftest-%d/recordings", (int)getpid());
        Synth syn;
        Capture cap(&syn);
        cap.prepare(44100, 256);
        syn.set(P_ENGINE, 0.0f); syn.set(P_VOLUME, 0.8f); syn.set(P_FX_ON, 0.0f);
        syn.set(P_ATTACK, 0.0f); syn.set(P_RELEASE, 0.0f); syn.set(P_PITCH, 57.0f);
        CaptureConfig cfg;
        cfg.preroll_s = 1.0f; cfg.timeout_s = 2.0f; cfg.min_s = 1.0f; cfg.tail_s = 0.5f; cfg.threshold_db = -50.0f;
        cfg.quiet_s = 1.0f;
        cap.set_config(cfg);
        TakeInfo info;
        Settings sst;
        settings_defaults(&sst);
        fill_take_info(sst, "TOUCH", 2, "-", &info);
        cap.set_take_info(info);
        const bool started = cap.start(dir);
        // feed audio faster than real time, letting the disk thread keep pace
        struct Feed {
            static void run(Synth& sy, Capture& c, double seconds, bool gate) {
                static int16_t blk[512];
                sy.set(P_GATE, gate ? 1.0f : 0.0f);
                const int blocks = (int)(seconds * 44100.0 / 256.0);
                for (int b = 0; b < blocks; ++b) {
                    c.render(blk, 256, 2);
                    if (b % 40 == 39) c.wait_caught_up();
                }
                c.wait_caught_up();
            }
        };
        Feed::run(syn, cap, 0.5, false);
        Feed::run(syn, cap, 3.0, true);
        Feed::run(syn, cap, 3.0, false);                 // silence longer than the timeout
        const unsigned after_first = cap.status().takes_saved;
        Feed::run(syn, cap, 0.3, true);                  // a blip shorter than min_s
        Feed::run(syn, cap, 3.0, false);
        const unsigned after_blip = cap.status().takes_saved;
        cap.manual_toggle();
        Feed::run(syn, cap, 1.0, false);
        const bool manual_state = cap.status().state == CaptureStatus::kRecordingManual;
        Feed::run(syn, cap, 1.0, true);
        cap.manual_toggle();
        Feed::run(syn, cap, 2.0, false);                 // quiet long enough for it to be written out
        const unsigned after_manual = cap.status().takes_saved;

        Library lib;
        lib.set_dir(dir);
        const int n = lib.scan();
        expect(started && after_first == 1 && n >= 1, "playing for 3 s is captured automatically as one take");
        expect(after_blip == 1, "a 0.3 s blip is not kept");
        expect(manual_state && after_manual == 2 && n == 2, "REC records manually, including silence, until stopped");
        if (n == 2) {
            const Recording& man = lib.get(0);
            const Recording& aut = lib.get(1);
            // auto: 1.0 s pre-roll + 3.0 s playing + 0.5 s tail; manual: 1.0 s pre-roll + 2.0 s
            expect(fabsf(aut.meta.duration - 4.5f) < 0.15f && !strcmp(aut.meta.source, "auto"),
                   "automatic take has pre-roll, the playing and a short tail (4.5 s)");
            expect(fabsf(man.meta.duration - 3.0f) < 0.15f && !strcmp(man.meta.source, "manual"),
                   "manual take length is right (3.0 s)");
            expect(labs(aut.bytes - (44 + (long)(aut.meta.duration * 44100.0f + 0.5f) * 4)) < 2000,
                   "WAV size matches its length (16-bit stereo, 44.1 kHz)");
            expect(aut.has_meta && !strcmp(aut.meta.engine, "DRIFT") && !strcmp(aut.meta.key, "D") &&
                   !strcmp(aut.meta.scale, "DORIAN") && aut.meta.preset == 3 && !strcmp(aut.meta.mode, "TOUCH"),
                   "metadata records engine, key, scale, mode and preset");
            char wav[320], settings_text[3072];
            RecordingMeta mm;
            snprintf(wav, sizeof(wav), "%s/%s.meta", dir, aut.base);
            Settings back;
            settings_defaults(&back);
            back.root = 9;
            bool restored = meta_read(wav, &mm, settings_text, sizeof(settings_text));
            if (restored) {
                snprintf(wav, sizeof(wav), "%s/.settings-from-take", dir);
                write_file_atomic(wav, settings_text, strlen(settings_text));
                restored = settings_load(wav, &back) && back.root == 2 && back.engine == kEngineDrift;
                unlink(wav);
            }
            expect(restored, "the full sound settings can be read back from a take");

            // playback: the take is audible again and is not recorded a second time
            lib.wav_path(1, wav, sizeof(wav));
            cap.play(wav);
            static int16_t blk[512];
            int play_peak = 0;
            syn.set(P_GATE, 0.0f);
            for (int b = 0; b < 400 && play_peak < 1000; ++b) {
                cap.render(blk, 256, 2);
                for (int i = 0; i < 512; ++i) if (abs(blk[i]) > play_peak) play_peak = abs(blk[i]);
                usleep(3000);
            }
            const bool was_playing = cap.status().playing;
            cap.stop_playback();
            for (int b = 0; b < 200 && cap.status().playing; ++b) { cap.render(blk, 256, 2); usleep(3000); }
            Feed::run(syn, cap, 3.0, false);
            expect(play_peak >= 1000 && was_playing && !cap.status().playing && cap.status().takes_saved == 2,
                   "playback is heard, stops on request, and is not captured again");

            expect(lib.set_favorite(1, true) && lib.scan() == 2 && lib.get(1).meta.favorite, "favourite flag is stored");
            const bool renamed = lib.rename(1, "Dark Pad!");
            lib.wav_path(1, wav, sizeof(wav));
            expect(renamed && strstr(lib.get(1).base, "_dark-pad") && file_exists(wav) && lib.scan() == 2 &&
                   !strcmp(lib.get(1).meta.title, "dark-pad") && lib.get(1).meta.favorite,
                   "renaming keeps the timestamp, cleans the title and keeps the favourite flag");
            expect(lib.remove(0) && lib.scan() == 1, "deleting removes the take and its details");
        }
        cap.stop();
        char cmd[160];
        snprintf(cmd, sizeof(cmd), "rm -rf /tmp/fragments-selftest-%d", (int)getpid());
        if (system(cmd) != 0) { /* leftover in /tmp is harmless */ }
    }

    // capture across days: positions are 32-bit frame counters (27 h); a take
    // 20 h after the previous one, and another after the counter wrapped,
    // must both be kept whole
    {
        char dir[96];
        snprintf(dir, sizeof(dir), "/tmp/fragments-selftest-wrap-%d", (int)getpid());
        Synth syn;
        Capture cap(&syn);
        cap.prepare(44100, 256);
        syn.set(P_ENGINE, 0.0f); syn.set(P_VOLUME, 0.8f); syn.set(P_FX_ON, 0.0f);
        syn.set(P_ATTACK, 0.0f); syn.set(P_RELEASE, 0.0f); syn.set(P_PITCH, 57.0f);
        CaptureConfig cfg;
        cfg.preroll_s = 1.0f; cfg.timeout_s = 2.0f; cfg.min_s = 1.0f; cfg.tail_s = 0.5f; cfg.threshold_db = -50.0f;
        cfg.quiet_s = 1.0f;
        cap.set_config(cfg);
        TakeInfo info;
        Settings sst;
        settings_defaults(&sst);
        fill_take_info(sst, "TOUCH", 0, "-", &info);
        cap.set_take_info(info);
        bool ok = cap.start(dir);
        static int16_t blk[512];
        const uint32_t twenty_hours = (uint32_t)(20.0 * 3600.0 * 44100.0);
        for (int take = 0; take < 3 && ok; ++take) {
            if (take > 0) cap.test_skip(twenty_hours);   // the second skip wraps the counter
            for (int phase = 0; phase < 3; ++phase) {    // 0.5 s quiet, 3 s playing, 3 s quiet
                syn.set(P_GATE, phase == 1 ? 1.0f : 0.0f);
                const int blocks = (int)((phase == 0 ? 0.5 : 3.0) * 44100.0 / 256.0);
                for (int b = 0; b < blocks; ++b) {
                    cap.render(blk, 256, 2);
                    if (b % 40 == 39) cap.wait_caught_up();
                }
                cap.wait_caught_up();
            }
            ok = cap.status().takes_saved == (unsigned)(take + 1);
        }
        cap.stop();
        Library lib;
        lib.set_dir(dir);
        const int n = lib.scan();
        bool whole = n == 3;
        for (int i = 0; i < n && whole; ++i) whole = fabsf(lib.get(i).meta.duration - 4.5f) < 0.15f;
        expect(ok && whole, "takes 20 h apart, and after the 27 h position counter wraps, are kept whole");
        char cmd[160];
        snprintf(cmd, sizeof(cmd), "rm -rf %s", dir);
        if (system(cmd) != 0) { /* leftover in /tmp is harmless */ }
    }

    BatteryStatus batt;
    const bool have_batt = read_battery(&batt);
    expect(!have_batt || (batt.percent >= 0 && batt.percent <= 100),
           have_batt ? "battery reading is in range" : "battery: no information on this machine (skipped)");
    return g_failures ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    Options opt;
    if (!parse_args(argc, argv, opt)) return 2;
    if (opt.restore_tty) return Console::force_text_mode();
    if (opt.selftest) return run_selftest();
    if (opt.bench) return run_bench();
    if (opt.render_dir) return run_render(opt.render_dir, opt.old_limiter);
    if (opt.diagnostics) return run_diagnostics(opt);

    char err[256];
    Console console;
    console.install_signal_handlers();

    Framebuffer fb;
    if (!fb.open(opt.fbdev, err, sizeof(err))) {
        fprintf(stderr, "fragments: %s\n", err);
        return 1;
    }
    Surface& s = fb.surface();
    const bool have_console = console.enter_graphics();

    Input input;
    input.open(opt.grab, s.w, s.h);
    apply_calibration(input);

    Settings settings;
    settings_defaults(&settings);
    char settings_file[300];
    settings_path(settings_file, sizeof(settings_file));
    const bool had_settings = settings_load(settings_file, &settings);
    // Self-running test modes must never change what the player saved, and
    // only record when given their own folder.
    const bool persist = opt.demo < 0;
    const bool capture_wanted = opt.demo < 0 || opt.data_dir != NULL;

    // synth <- sequencer (plays phrases on it) <- capture (records and plays back)
    Synth synth;
    synth.set_old_limiter(opt.old_limiter);
    Sequencer sequencer(&synth);
    Capture capture(&sequencer);
    capture.set_mute(opt.mute);
    AudioOutput audio;
    const bool audio_ok = audio.start(opt.audio, &capture, err, sizeof(err));
    char audio_err[256] = "";
    if (!audio_ok) snprintf(audio_err, sizeof(audio_err), "%s", err);

    char rec_dir[300];
    recordings_dir(opt, rec_dir, sizeof(rec_dir));
    const bool capture_ok = audio_ok && capture_wanted && capture.start(rec_dir);

    HeaderBar header(s.w);
    TouchMode touch_mode(settings, header, s.w, s.h);
    CaptureMode capture_mode(settings, header, capture, rec_dir, s.w, s.h);
    char phrases_dir[300], exports_dir[300];
    data_subdir(opt, "phrases", phrases_dir, sizeof(phrases_dir));
    data_subdir(opt, "exports", exports_dir, sizeof(exports_dir));
    GenerateMode generate_mode(settings, header, sequencer, touch_mode, phrases_dir, exports_dir, s.w, s.h);
    // the modes, in the order the mode tag and TAB step through them
    enum { kModeTouch, kModeGenerate, kModeCapture, kNumModes };
    Screen* const screens[kNumModes] = {&touch_mode, &generate_mode, &capture_mode};
    int mode = kModeTouch;
    Screen* screen = screens[mode];

    // Never trap the user: without a keyboard there is no ESC, so self-limit.
    double timeout = opt.timeout;
    bool no_keyboard_limit = false;
    if (!input.has_keyboard() && timeout <= 0 && opt.demo < 0) { timeout = 60; no_keyboard_limit = true; }
    if (opt.demo >= 0 && timeout <= 0) timeout = 10;
    if (opt.demo >= 1 && opt.demo <= 8) {
        touch_mode.open_overlay((TouchMode::Overlay)opt.demo);
    } else if (opt.demo >= 16 && opt.demo <= 18) {
        touch_mode.open_overlay(opt.demo == 16 ? TouchMode::kEngine : (opt.demo == 17 ? TouchMode::kFx2 : TouchMode::kFx3));
    } else if (opt.demo >= 9 && opt.demo <= 12) {
        mode = kModeCapture;
        capture_mode.on_enter();
        if (opt.demo == 10) capture_mode.open_overlay(CaptureMode::kSetup);
        if (opt.demo == 11) capture_mode.open_overlay(CaptureMode::kRename);
        if (opt.demo == 12) capture_mode.open_overlay(CaptureMode::kConfirm);
    } else if (opt.demo >= 13) {
        mode = kModeGenerate;
        if (opt.demo == 13) generate_mode.set_playing(true);
        if (opt.demo == 14) generate_mode.open_overlay(GenerateMode::kShape);
        if (opt.demo == 15) generate_mode.open_overlay(GenerateMode::kSave);
    }
    screen = screens[mode];

    const double t_start = now_seconds();
    double t_last_present = 0, t_battery = -1000, t_take_info = -1000;
    const double frame_interval = 1.0 / 30.0;
    unsigned frames = 0, saves = 0;
    unsigned xrun_stalls_seen = synth.xrun_stalls();
    double draw_total = 0, draw_max = 0;
    const char* exit_reason = "unknown";
    bool shift = false, demo_down = false, header_touch = false, quit = false;
    bool finger_down = false;          // a touch gesture is open on the current screen
    InputEvent last_touch;
    memset(&last_touch, 0, sizeof(last_touch));
    BatteryStatus battery;
    memset(&battery, 0, sizeof(battery));
    CaptureConfig pushed_cfg;
    bool cfg_pushed = false;
    CaptureStatus cap_status;
    memset(&cap_status, 0, sizeof(cap_status));
    unsigned seen_takes = 0;
    bool warned_storage = false;
    // When someone last touched the instrument: an unattended drone is not a
    // performance, so it neither records forever nor keeps the flash daemon paused.
    double last_input = t_start, t_flash = -1000;
    const double kUnattended = 20.0 * 60.0;
    FlashDaemonControl flash;
    char seen_error[96] = "";

    while (!quit) {
        const double now = now_seconds();
        if (g_quit_signal) { exit_reason = "signal"; break; }
        if (timeout > 0 && now - t_start >= timeout) {
            exit_reason = no_keyboard_limit ? "no keyboard found (60 s safety limit)" : "timeout";
            break;
        }

        // ---- demo: a synthetic finger on the pad ----
        if (opt.demo == 0) {
            const double t = now - t_start;
            // six seconds of phrases, then eight of rest so that a take can end
            // and be written out while it is quiet
            const bool on = fmod(t, 14.0) < 6.0 && fmod(t, 2.0) < 1.6;
            const Rect pad = touch_mode.pad_rect();
            InputEvent e;
            memset(&e, 0, sizeof(e));
            e.x = pad.x + pad.w / 2 + (int)(0.45 * pad.w * sin(t * 1.3));
            e.y = pad.y + pad.h / 2 + (int)(0.45 * pad.h * sin(t * 2.1));
            if (on) {
                e.type = demo_down ? InputEvent::TouchMove : InputEvent::TouchDown;
                touch_mode.touch(e, now);
                demo_down = true;
            } else if (demo_down) {
                e.type = InputEvent::TouchUp;
                touch_mode.touch(e, now);
                demo_down = false;
            }
        }

        // ---- input ----
        bool switch_mode = false;
        InputEvent ev[64];
        const int n = input.read_events(ev, 64);
        if (n > 0 || opt.demo == 0) last_input = now;
        for (int i = 0; i < n; ++i) {
            const InputEvent& e = ev[i];
            switch (e.type) {
                case InputEvent::TouchDown:
                    if (e.y <= HeaderBar::kHeight) {
                        // the title bar belongs to the app: mode tag = next mode, the rest = help
                        header_touch = true;
                        if (header.hit_mode_tag(e.x)) switch_mode = true;
                        else screen->help();
                        break;
                    }
                    header_touch = false;
                    finger_down = true;
                    last_touch = e;
                    screen->touch(e, now);
                    break;
                case InputEvent::TouchMove:
                case InputEvent::TouchUp:
                    if (!header_touch) screen->touch(e, now);
                    if (e.type == InputEvent::TouchUp) { header_touch = false; finger_down = false; }
                    else last_touch = e;
                    break;
                case InputEvent::KeyDown:
                case InputEvent::KeyUp:
                    if (e.key == KEY_LEFTSHIFT || e.key == KEY_RIGHTSHIFT) {
                        shift = e.type == InputEvent::KeyDown;
                        break;
                    }
                    if (e.type != InputEvent::KeyDown) break;
                    if (e.key == KEY_ESC) { exit_reason = "ESC"; quit = true; break; }
                    if (screen->wants_text()) { screen->key(e.key, shift, now); break; }
                    if (e.key == KEY_TAB) {
                        switch_mode = true;
                    } else if (e.key == KEY_C) {
                        if (capture_ok) capture.manual_toggle();
                        else header.notice("RECORDING IS NOT AVAILABLE", now, true);
                    } else if (e.key == KEY_A) {
                        settings.auto_capture = !settings.auto_capture;
                        touch_mode.mark_settings_changed();
                        header.notice(settings.auto_capture ? "AUTO-CAPTURE ON" : "AUTO-CAPTURE OFF", now);
                        screen->invalidate();
                    } else {
                        screen->key(e.key, shift, now);
                    }
                    break;
                case InputEvent::KeyRepeat:
                    // only stepping controls auto-repeat; toggles would flicker
                    if (e.key == KEY_LEFT || e.key == KEY_RIGHT || e.key == KEY_MINUS ||
                        e.key == KEY_EQUAL || e.key == KEY_KPMINUS || e.key == KEY_KPPLUS ||
                        (mode == kModeCapture && (e.key == KEY_UP || e.key == KEY_DOWN || screen->wants_text())))
                        screen->key(e.key, shift, now);
                    break;
            }
        }
        if (quit) break;
        if (capture_mode.take_mode_switch() || generate_mode.take_mode_switch()) switch_mode = true;
        if (capture_mode.take_settings_change() || generate_mode.take_settings_change())
            touch_mode.mark_settings_changed();
        if (switch_mode) {
            // close a gesture still open on the screen we leave (a held note,
            // a slider, a preset being pressed) before the next screen gets input
            if (finger_down) {
                InputEvent up = last_touch;
                up.type = InputEvent::TouchUp;
                screen->cancel_touch(up, now);
                finger_down = false;
                header_touch = true;   // ignore the rest of this gesture
            }
            mode = (mode + 1) % kNumModes;
            screen = screens[mode];
            if (mode == kModeCapture) capture_mode.on_enter();
            screen->invalidate();
            header.invalidate();
        }

        // ---- battery: a millisecond-long read four times a minute ----
        if (now - t_battery >= 15.0) {
            read_battery(&battery);
            header.set_battery(battery);
            // about to die: get everything in memory onto the flash now
            const bool dying = battery.valid && !battery.charging && !battery.external_power && battery.percent <= 5;
            capture.set_urgent(dying);
            if (dying && capture_ok) header.notice("BATTERY ALMOST EMPTY: SAVING TAKES", now, true);
            t_battery = now;
        }

        // ---- capture: preferences, what is being played, and what it reports ----
        const bool unattended = now - last_input > kUnattended;
        if (capture_ok) {
            CaptureConfig cfg = capture_config(settings);
            if (unattended) cfg.auto_on = false;
            if (!cfg_pushed || !same_config(cfg, pushed_cfg)) {
                capture.set_config(cfg);
                pushed_cfg = cfg;
                cfg_pushed = true;
            }
            if (now - t_take_info >= 1.0) {
                TakeInfo info;
                char seed[12] = "-";
                if (sequencer.playing()) snprintf(seed, sizeof(seed), "%u", (unsigned)generate_mode.seed());
                fill_take_info(settings, sequencer.playing() ? "GENERATE" : "TOUCH", touch_mode.last_preset(),
                               seed, &info);
                capture.set_take_info(info);
                t_take_info = now;
            }
            cap_status = capture.status();
            if (cap_status.takes_saved != seen_takes) {
                seen_takes = cap_status.takes_saved;
                header.notice("TAKE SAVED", now);
            }
            if (cap_status.storage_low && !warned_storage) {
                header.notice("STORAGE LOW: AUTO-CAPTURE OFF", now, true);
                warned_storage = true;
            }
            if (cap_status.error[0] && strcmp(cap_status.error, seen_error) != 0) {
                header.notice("RECORDING PROBLEM - SEE LOG", now, true);
                snprintf(seen_error, sizeof(seen_error), "%s", cap_status.error);
            }
        }
        // ---- the flash health daemon: paused only while someone is playing ----
        if (now - t_flash >= 1.0) {
            const bool sounding = synth.awake() || sequencer.playing() || cap_status.playing;
            flash.update(now, sounding && !unattended);
            t_flash = now;
        }

        header.set_rec(cap_status.state == CaptureStatus::kRecordingManual ? HeaderBar::kRecManual
                       : cap_status.state == CaptureStatus::kRecordingAuto ? HeaderBar::kRecAuto
                       : (capture_ok && settings.auto_capture) ? HeaderBar::kRecArmed : HeaderBar::kRecOff);

        const AudioStats st = audio.stats();
        const float peak = synth.peak();
        // XRUN's deliberate stalls flash the FX light, never the underrun counter
        const unsigned stalls = synth.xrun_stalls();
        if (stalls != xrun_stalls_seen) { xrun_stalls_seen = stalls; header.flash_fx(now); }
        screen->tick(now);
        if (screen != &generate_mode) generate_mode.tick(now);   // a phrase keeps evolving off-screen
        screen->update_header();
        header.update(now, peak, st, audio_ok);
        generate_mode.sync_sequencer();
        touch_mode.update_synth(synth, !sequencer.playing());
        touch_mode.poll_scope(synth);

        // ---- draw (at most 30 fps, and only when something changed) ----
        if ((screen->dirty() || header.dirty()) && now - t_last_present >= frame_interval) {
            const double d0 = now_seconds();
            if (header.dirty()) header.draw(s);
            if (screen->dirty()) screen->draw(s);
            fb.present();
            const double d = now_seconds() - d0;
            draw_total += d;
            if (d > draw_max) draw_max = d;
            ++frames;
            t_last_present = now;
        }

        // ---- settings: written only after things have settled ----
        if (touch_mode.save_due(now) && persist) {
            settings_save(settings_file, settings);
            ++saves;
        }

        // ---- wait for input or the next deadline ----
        struct pollfd pfd[Input::kMaxDevices];
        const int nfd = input.poll_fds(pfd, Input::kMaxDevices);
        int wait_ms = 50;
        if (screen->dirty() || header.dirty() || opt.demo == 0) {
            const double remain = frame_interval - (now_seconds() - t_last_present);
            wait_ms = remain > 0 ? (int)(remain * 1000.0) + 1 : 0;
        }
        poll(pfd, nfd, wait_ms);
    }

    // ---- orderly shutdown: state, recording, sound, screen, input, console ----
    if (opt.screenshot) {
        screen->tick(now_seconds());
        header.draw(s);
        screen->invalidate();
        screen->draw(s);   // make sure the frame is current
        write_ppm(opt.screenshot, s);
    }
    bool saved_on_exit = false;
    if (persist && (touch_mode.settings_changed() || !had_settings)) {
        saved_on_exit = settings_save(settings_file, settings);
        ++saves;
    }
    const double run_seconds = now_seconds() - t_start;
    sequencer.set_playing(false);
    synth.set(P_GATE, 0.0f);
    // Sound first: the audio thread fades out and stops, and only then is
    // whatever is still held in memory written to the flash, where the
    // stalls that causes can no longer be heard.
    const AudioStats st = audio.stats();
    audio.stop();
    capture.stop();                       // finishes any take in progress and saves everything
    const CaptureStatus final_cap = capture.status();
    flash.release(now_seconds());
    // the phrase on screen comes back next time (written now, with the sound already off)
    if (persist && generate_mode.phrase_changed()) generate_mode.save_current();
    fb.clear_device();
    const FbInfo fbinfo = fb.info();

    char logpath[300];
    snprintf(logpath, sizeof(logpath), "%s/.local/share/fragments/logs", home_dir());
    make_dirs(logpath);
    snprintf(logpath, sizeof(logpath), "%s/.local/share/fragments/logs/fragments-last.log", home_dir());
    FILE* logf = fopen(logpath, "w");
    const char healthd_state = process_state("ubihealthd");

    // The summary reaches the terminal only after the console is restored.
    for (int pass = 0; pass < 2; ++pass) {
        FILE* f = pass == 0 ? logf : stdout;
        if (pass == 1) {
            input.close();
            fb.close();
            console.restore();
        }
        if (!f) continue;
        time_t tt = time(NULL);
        char when[32];
        strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", localtime(&tt));
        fprintf(f, "FRAGMENTS run, %s\n", when);
        diag_system(f, "fragments");
        if (pass == 0) {
            fprintf(f, "console       : %s%s\n",
                    have_console ? console.tty_name() : "none (not on a virtual terminal)",
                    have_console ? " (graphics mode while running)" : "");
            diag_fb(f, fbinfo);
            diag_input(f, input, g_cal_source);
        }
        if (audio_ok) { diag_audio(f, st); diag_audio_run(f, st); }
        else fprintf(f, "audio         : ERROR %s\n", audio_err);
        fprintf(f, "ui            : %u frames in %.1f s, draw avg %.2f ms, max %.2f ms\n", frames,
                run_seconds, frames ? draw_total / frames * 1000.0 : 0.0, draw_max * 1000.0);
        fprintf(f, "state         : %s, %s %s, %s, octave %d +%d, hold %s, Y=%s, fx %s\n",
                kEngineInfo[settings.engine].name, pitch_class_name(settings.root),
                kScales[settings.scale].name, pitch_mode_name(settings.pitch_mode), settings.octave,
                settings.span, hold_mode_name(settings.hold),
                y_target_name(settings.y_target, settings.engine), settings.fx_on ? "on" : "off");
        if (opt.old_limiter) fprintf(f, "limiter       : the old soft clipper (--old-limiter)\n");
        if (capture_ok)
            fprintf(f, "capture       : %u take%s saved this run (%u while running), auto-capture %s, %u frames dropped%s%s\n",
                    final_cap.takes_saved, final_cap.takes_saved == 1 ? "" : "s", seen_takes,
                    settings.auto_capture ? "on" : "off", final_cap.dropped_frames,
                    final_cap.error[0] ? ", last error: " : "", final_cap.error);
        else
            fprintf(f, "capture       : off (%s)\n",
                    !audio_ok ? "no audio" : !capture_wanted ? "test mode" : "could not start");
        if (pass == 0) fprintf(f, "recordings    : %s\n", rec_dir);
        print_battery(f, battery);
        if (flash.available())
            fprintf(f, "flash daemon  : paused %u time%s while playing, %.0f s of %.0f s; running otherwise\n",
                    flash.pauses(), flash.pauses() == 1 ? "" : "s", flash.paused_seconds(now_seconds()),
                    run_seconds);
        else
            fprintf(f, "flash daemon  : ubihealthd %s\n",
                    healthd_state == 'T' ? "was paused for the whole run (older launcher)"
                    : healthd_state ? "was running (no control pipe: expect a dropout every 42 s)"
                    : "not found");
        fprintf(f, "settings      : %s, %u write%s this run%s%s\n",
                had_settings ? "loaded" : "defaults (no file yet)", saves, saves == 1 ? "" : "s",
                saved_on_exit ? " (saved on exit)" : "", persist ? "" : " (test mode: never saved)");
        fprintf(f, "exit          : %s\n", exit_reason);
        if (pass == 0) fclose(f);
        else fprintf(f, "log           : %s\n", logpath);
    }
    return audio_ok ? 0 : 3;
}

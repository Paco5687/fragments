// FRAGMENTS DSP laboratory: one sound engine or one stereo effect, on its own,
// put through renders, robustness checks, a CPU benchmark and screen-scope
// snapshots.  Built and run on the PocketCHIP by scripts/lab.sh.
//
//   lab render out/NAME.wav [--mode tour|hold|phrase] [--note N] [--seconds S]
//                           [--a A] [--b B] [--c C] [--amount X] [--aux Y]
//   lab check
//   lab bench [--a A] [--b B] [--c C] [--amount X] [--aux Y]
//   lab scope out/NAME.txt [--a A] [--b B] [--c C] [--amount X] [--aux Y]
//
// Compile-time selection (tests/lab/Makefile):
//   -DLAB_ENGINE=ClassName  or  -DLAB_EFFECT=ClassName,  and  -DLAB_HEADER='"audio/x.h"'
//   Optional for engines: -DLAB_DEF_A=0.5 -DLAB_DEF_B=0.5 -DLAB_DEF_C=0.5 (default macros);
//   for effects: -DLAB_DEF_AMOUNT=0.5 -DLAB_DEF_AUX=0.5.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "audio/effect.h"
#include "audio/engine.h"
#include "audio/tables.h"
#include LAB_HEADER

#ifndef LAB_DEF_A
#define LAB_DEF_A 0.5f
#endif
#ifndef LAB_DEF_B
#define LAB_DEF_B 0.5f
#endif
#ifndef LAB_DEF_C
#define LAB_DEF_C 0.5f
#endif
#ifndef LAB_DEF_AMOUNT
#define LAB_DEF_AMOUNT 0.5f
#endif
#ifndef LAB_DEF_AUX
#define LAB_DEF_AUX 0.5f
#endif

using namespace fr;

namespace {

const float kRate = 44100.0f;
enum { kBlock = 256, kMemBits = 19 };

double now_s() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

// The audio thread runs with flush-to-zero and default-NaN; so does the lab.
void fast_float() {
#if defined(__arm__) && defined(__VFP_FP__)
    unsigned fpscr;
    __asm__ volatile("vmrs %0, fpscr" : "=r"(fpscr));
    fpscr |= (1u << 24) | (1u << 25);
    __asm__ volatile("vmsr fpscr, %0" : : "r"(fpscr));
#endif
}

float midi_hz(float m) { return 440.0f * powf(2.0f, (m - 69.0f) / 12.0f); }
// (engines only: an effect build does not use it)
__attribute__((unused)) uint32_t midi_inc(float m) {
    double v = (double)midi_hz(m) * 4294967296.0 / (double)kRate;
    if (v > 2.0e9) v = 2.0e9;
    if (v < 0.0) v = 0.0;
    return (uint32_t)v;
}
bool finite(float v) { return v == v && v < 1e30f && v > -1e30f; }

// ---------------------------------------------------------------------------
// WAV output (16-bit stereo)
// ---------------------------------------------------------------------------
struct Wav {
    FILE* f;
    unsigned frames;
};
void put_le(FILE* f, unsigned v, int bytes) {
    for (int i = 0; i < bytes; ++i) fputc((v >> (8 * i)) & 0xff, f);
}
bool wav_open(Wav* w, const char* path) {
    w->f = fopen(path, "wb");
    w->frames = 0;
    if (!w->f) { fprintf(stderr, "cannot write %s\n", path); return false; }
    fwrite("RIFF\0\0\0\0WAVEfmt ", 1, 16, w->f);
    put_le(w->f, 16, 4); put_le(w->f, 1, 2); put_le(w->f, 2, 2); put_le(w->f, 44100, 4);
    put_le(w->f, 44100 * 4, 4); put_le(w->f, 4, 2); put_le(w->f, 16, 2);
    fwrite("data\0\0\0\0", 1, 8, w->f);
    return true;
}
void wav_write(Wav* w, const float* l, const float* r, unsigned n) {
    int16_t buf[2 * kBlock];
    for (unsigned i = 0; i < n; ++i) {
        float a = l[i], b = r[i];
        if (!finite(a)) a = 0.0f;
        if (!finite(b)) b = 0.0f;
        a = output_limit(a); b = output_limit(b);   // the synth's limiter
        buf[2 * i] = (int16_t)(a * 32000.0f);
        buf[2 * i + 1] = (int16_t)(b * 32000.0f);
    }
    fwrite(buf, sizeof(int16_t), 2 * n, w->f);
    w->frames += n;
}
void wav_close(Wav* w) {
    if (!w->f) return;
    fseek(w->f, 4, SEEK_SET); put_le(w->f, 36 + w->frames * 4, 4);
    fseek(w->f, 40, SEEK_SET); put_le(w->f, w->frames * 4, 4);
    fclose(w->f);
    w->f = NULL;
}

// ---------------------------------------------------------------------------
// The instrument's memory: a mono ring of its own recent output
// ---------------------------------------------------------------------------
MemoryRing g_mem;
float* g_mem_data = NULL;

void mem_init() {
    g_mem_data = (float*)calloc(1u << kMemBits, sizeof(float));
    g_mem.data = g_mem_data;
    g_mem.mask = (1u << kMemBits) - 1;
    g_mem.write = 0;
    g_mem.filled = 0;
}
void mem_clear() {
    memset(g_mem_data, 0, sizeof(float) << kMemBits);
    g_mem.write = 0;
    g_mem.filled = 0;
}
void mem_push(const float* l, const float* r, unsigned n) {
    for (unsigned i = 0; i < n; ++i) {
        g_mem.data[g_mem.write] = 0.5f * (l[i] + r[i]);
        g_mem.write = (g_mem.write + 1) & g_mem.mask;
    }
    g_mem.filled = g_mem.filled + n > g_mem.mask + 1 ? g_mem.mask + 1 : g_mem.filled + n;
}

// A stand-in "previous performance" (also the effects' test input): two
// slightly detuned saws playing a phrase, with a few noise hits and gaps.
struct TestSource {
    float t1, t2, env, lp, note;
    uint32_t noise;
    unsigned pos;
    TestSource() : t1(0), t2(0), env(0), lp(0), note(50), noise(12345u), pos(0) {}
    // gate pattern: 0.5 s notes, 0.35 s sounding; a noise hit every 2 s; silent from `stop` on
    void render(float* l, float* r, unsigned n, double stop_at) {
        static const int kNotes[8] = {50, 57, 62, 60, 65, 64, 69, 57};
        for (unsigned i = 0; i < n; ++i, ++pos) {
            const double t = (double)pos / kRate;
            const bool live = t < stop_at;
            const double in_note = fmod(t, 0.5);
            const int idx = (int)(t / 0.5) % 8;
            const bool gate = live && in_note < 0.35;
            note = (float)kNotes[idx];
            const float f = midi_hz(note);
            t1 += f / kRate; if (t1 >= 1.0f) t1 -= 1.0f;
            t2 += f * 1.006f / kRate; if (t2 >= 1.0f) t2 -= 1.0f;
            env += ((gate ? 1.0f : 0.0f) - env) * (gate ? 0.01f : 0.0015f);
            float s = (2.0f * t1 - 1.0f) + (2.0f * t2 - 1.0f);
            lp += (s - lp) * 0.18f;
            float v = lp * env * 0.35f;
            const double in_hit = fmod(t, 2.0);
            if (live && in_hit < 0.06) {
                noise = noise * 1664525u + 1013904223u;
                v += (float)(int32_t)noise * (1.0f / 2147483648.0f) * 0.4f * (float)(1.0 - in_hit / 0.06);
            }
            l[i] = v;
            r[i] = v;
        }
    }
};

__attribute__((unused)) void mem_fill_with_past() {   // engines only, like midi_inc
    mem_clear();
    TestSource src;
    float l[kBlock], r[kBlock];
    const unsigned blocks = (unsigned)(11.0f * kRate / kBlock);
    for (unsigned b = 0; b < blocks; ++b) {
        src.render(l, r, kBlock, 9.5);
        mem_push(l, r, kBlock);
    }
}

// ---------------------------------------------------------------------------
// Command-line controls
// ---------------------------------------------------------------------------
struct Opts {
    const char* cmd;
    const char* out;
    const char* mode;
    float a, b, c, amount, aux, note, seconds;
};

Opts parse(int argc, char** argv) {
    Opts o;
    o.cmd = argc > 1 ? argv[1] : "help";
    o.out = NULL;
    o.mode = "tour";
    o.a = LAB_DEF_A; o.b = LAB_DEF_B; o.c = LAB_DEF_C;
    o.amount = LAB_DEF_AMOUNT; o.aux = LAB_DEF_AUX;
    o.note = 50.0f; o.seconds = 8.0f;
    int i = 2;
    if (i < argc && argv[i][0] != '-') o.out = argv[i++];
    for (; i < argc; ++i) {
        const char* k = argv[i];
        const char* v = i + 1 < argc ? argv[i + 1] : "0";
        if (!strcmp(k, "--a")) { o.a = (float)atof(v); ++i; }
        else if (!strcmp(k, "--b")) { o.b = (float)atof(v); ++i; }
        else if (!strcmp(k, "--c")) { o.c = (float)atof(v); ++i; }
        else if (!strcmp(k, "--amount")) { o.amount = (float)atof(v); ++i; }
        else if (!strcmp(k, "--aux")) { o.aux = (float)atof(v); ++i; }
        else if (!strcmp(k, "--note")) { o.note = (float)atof(v); ++i; }
        else if (!strcmp(k, "--seconds")) { o.seconds = (float)atof(v); ++i; }
        else if (!strcmp(k, "--mode")) { o.mode = v; ++i; }
        else { fprintf(stderr, "unknown option %s\n", k); exit(2); }
    }
    return o;
}

// Segment statistics for reports.
struct Stats {
    double sum2, sum, side2;
    float peak;
    unsigned n, bad;
    void clear() { sum2 = sum = side2 = 0; peak = 0; n = bad = 0; }
    void add(const float* l, const float* r, unsigned k) {
        for (unsigned i = 0; i < k; ++i) {
            if (!finite(l[i]) || !finite(r[i])) { ++bad; continue; }
            const float m = 0.5f * (l[i] + r[i]), s = 0.5f * (l[i] - r[i]);
            sum2 += (double)m * m; sum += m; side2 += (double)s * s;
            if (fabsf(l[i]) > peak) peak = fabsf(l[i]);
            if (fabsf(r[i]) > peak) peak = fabsf(r[i]);
            ++n;
        }
    }
    void print(const char* label) const {
        const double rms = n ? sqrt(sum2 / n) : 0.0;
        const double srms = n ? sqrt(side2 / n) : 0.0;
        printf("  %-28s peak %6.3f  rms %6.1f dB  dc %+7.4f  side/mid %5.2f%s\n", label, peak,
               rms > 1e-9 ? 20.0 * log10(rms) : -180.0, n ? sum / n : 0.0, rms > 1e-9 ? srms / rms : 0.0,
               bad ? "  NON-FINITE SAMPLES!" : "");
    }
};

bool scope_valid(const ScopeData& d, char* why, size_t len) {
    if (d.nwave < 0 || d.nwave > 256) { snprintf(why, len, "nwave %d out of range", d.nwave); return false; }
    if (d.npts < 0 || d.npts > 256) { snprintf(why, len, "npts %d out of range", d.npts); return false; }
    if (d.gw < 0 || d.gh < 0 || d.gw * d.gh > 512) { snprintf(why, len, "grid %dx%d too big", d.gw, d.gh); return false; }
    for (int i = 0; i < d.nwave; ++i)
        if (!finite(d.wave[i]) || d.wave[i] < -1.05f || d.wave[i] > 1.05f) { snprintf(why, len, "wave[%d] = %g", i, d.wave[i]); return false; }
    for (int i = 0; i < 2 * d.npts; ++i)
        if (!finite(d.pts[i]) || d.pts[i] < -0.05f || d.pts[i] > 1.05f) { snprintf(why, len, "pts[%d] = %g", i, d.pts[i]); return false; }
    for (int i = 0; i < d.gw * d.gh; ++i)
        if (!finite(d.grid[i]) || d.grid[i] < -0.05f || d.grid[i] > 1.05f) { snprintf(why, len, "grid[%d] = %g", i, d.grid[i]); return false; }
    return true;
}

void dump_scope(FILE* f, double t, const ScopeData& d) {
    fprintf(f, "snapshot %.3f\n", t);
    fprintf(f, "wave %d", d.nwave);
    for (int i = 0; i < d.nwave; ++i) fprintf(f, " %.4f", d.wave[i]);
    fprintf(f, "\npts %d %d", d.npts, d.joined ? 1 : 0);
    for (int i = 0; i < 2 * d.npts; ++i) fprintf(f, " %.4f", d.pts[i]);
    fprintf(f, "\ngrid %d %d", d.gw, d.gh);
    for (int i = 0; i < d.gw * d.gh; ++i) fprintf(f, " %.4f", d.grid[i]);
    fprintf(f, "\n");
}

int g_fail = 0, g_warn = 0;
void fail(const char* what) { printf("  FAIL  %s\n", what); ++g_fail; }
void pass(const char* what) { printf("  PASS  %s\n", what); }
void warn(const char* what) { printf("  WARN  %s\n", what); ++g_warn; }

}  // namespace

#ifdef LAB_ENGINE
// ===========================================================================
// Engines: a miniature of the synth's voice (glide, macro smoothing,
// envelope with the same 0.5 headroom, and the gain of volume 0.7)
// ===========================================================================
namespace {

struct Controls {
    float a, b, c, note;
    bool gate, trigger;
};

struct Voice {
    LAB_ENGINE eng;
    float env, pitch, ca, cb, cc;
    bool primed;
    float out[kBlock], side[kBlock];
    double render_time;
    float channel_peak;   // the last block's largest |mid| + |side|: what one ear gets

    Voice() : env(0), pitch(50), ca(0), cb(0), cc(0), primed(false), render_time(0), channel_peak(0) {}

    bool init() {
        if (!eng.init(kRate, kBlock)) return false;
        eng.set_memory(&g_mem);
        eng.reset(kRate);
        return true;
    }
    void reset() {
        eng.reset(kRate);
        env = 0.0f;
        primed = false;
    }
    // Returns false if the engine produced non-finite or wildly large values.
    bool render(float* l, float* r, unsigned n, const Controls& k, bool time_it, float* raw_peak) {
        const float block_s = (float)n / kRate;
        if (!primed || env < 1e-4f) {   // a note from silence starts where it is
            pitch = k.note; ca = k.a; cb = k.b; cc = k.c;
            primed = true;
        }
        EngineBlock b;
        b.inc0 = midi_inc(pitch); b.pitch0 = pitch;
        b.a0 = ca; b.b0 = cb; b.c0 = cc;
        const float kg = 1.0f - expf(-block_s / 0.015f), km = 1.0f - expf(-block_s / 0.020f);
        pitch += (k.note - pitch) * kg;
        ca += (k.a - ca) * km; cb += (k.b - cb) * km; cc += (k.c - cc) * km;
        b.inc1 = midi_inc(pitch); b.pitch1 = pitch;
        b.a1 = ca; b.b1 = cb; b.c1 = cc;
        b.trigger = k.trigger;
        b.gate = k.gate;
        memset(side, 0, sizeof(float) * n);
        const double t0 = time_it ? now_s() : 0.0;
        eng.render(out, side, n, b);
        if (time_it) render_time = now_s() - t0;
        bool ok = true;
        float pk = 0.0f, ch = 0.0f;
        const bool stereo = eng.has_side();
        for (unsigned i = 0; i < n; ++i) {
            if (!finite(out[i]) || (stereo && !finite(side[i]))) { ok = false; continue; }
            const float m = fabsf(out[i]), sd = stereo ? fabsf(side[i]) : 0.0f;
            const float a = m > sd ? m : sd;
            if (a > pk) pk = a;
            if (m + sd > ch) ch = m + sd;
        }
        if (raw_peak) *raw_peak = pk;
        channel_peak = ch;
        if (pk > 4.0f || ch > 4.0f) ok = false;
        // envelope: 5 ms attack, 250 ms release, ramped across the block
        const float target = k.gate ? 1.0f : 0.0f;
        const float ke = 1.0f - expf(-block_s / (k.gate ? 0.005f : 0.25f));
        const float e0 = env;
        env += (target - env) * ke;
        if (!k.gate && env < 1e-5f) env = 0.0f;
        const float de = (env - e0) / (float)n;
        float e = e0;
        // 0.5 headroom (as the synth) and volume 0.7's gain (2 * 0.7^2; the default volume is 0.6)
        const float gain = 0.5f * 0.98f;
        for (unsigned i = 0; i < n; ++i) {
            e += de;
            const float m = finite(out[i]) ? out[i] : 0.0f;
            const float s = stereo && finite(side[i]) ? side[i] : 0.0f;
            l[i] = (m + s) * e * gain;
            r[i] = (m - s) * e * gain;
        }
        return ok;
    }
};

// The standard tour: 24 seconds that show an engine off.
//   0.0-2.5 D3 at default macros, release to 3.0
//   3.0-5.5 A4, release to 6.0
//   6-10 D4 held, A swept 0->1 | 10-14 B swept | 14-18 C swept
//   18-22.4 a phrase of eight notes in D Dorian (0.55 s each, 0.4 s sounding)
//   22.4-24 release tail
Controls tour(double t, const Opts& o, bool* new_note, int* segment) {
    static const int kPhrase[8] = {62, 64, 65, 69, 67, 64, 62, 60};
    Controls k;
    k.a = o.a; k.b = o.b; k.c = o.c; k.gate = false; k.trigger = false; k.note = 50;
    if (t < 3.0) { *segment = 0; k.note = 50; k.gate = t < 2.5; }
    else if (t < 6.0) { *segment = 1; k.note = 69; k.gate = t < 5.5; }
    else if (t < 18.0) {
        k.note = 62; k.gate = true;
        const float f = (float)fmod(t - 6.0, 4.0) / 4.0f;
        if (t < 10.0) { *segment = 2; k.a = f; }
        else if (t < 14.0) { *segment = 3; k.b = f; }
        else { *segment = 4; k.c = f; }
    } else if (t < 22.4) {
        *segment = 5;
        const int idx = (int)((t - 18.0) / 0.55);
        k.note = (float)kPhrase[idx < 8 ? idx : 7];
        k.gate = fmod(t - 18.0, 0.55) < 0.4 && idx < 8;
    } else { *segment = 6; }
    static int last_key = -1;
    // a trigger at each new note-on
    const int key = (int)(t < 3.0 ? 0 : t < 6.0 ? 1 : t < 18.0 ? 2 : t < 22.4 ? 3 + (int)((t - 18.0) / 0.55) : 99);
    *new_note = k.gate && key != last_key;
    if (k.gate) last_key = key;
    if (*new_note) k.trigger = true;
    return k;
}

int cmd_render(const Opts& o) {
    if (!o.out) { fprintf(stderr, "render needs an output path under out/\n"); return 2; }
    fast_float();
    Voice v;
    if (!v.init()) { fprintf(stderr, "engine init failed\n"); return 1; }
    mem_fill_with_past();
    Wav w;
    if (!wav_open(&w, o.out)) return 1;
    float l[kBlock], r[kBlock];
    const bool is_tour = !strcmp(o.mode, "tour");
    const double total = is_tour ? 24.0 : (double)o.seconds;
    const unsigned blocks = (unsigned)(total * kRate / kBlock);
    static const char* const kLabels[7] = {"D3 defaults", "A4 defaults", "D4 sweep A", "D4 sweep B",
                                           "D4 sweep C", "phrase", "tail"};
    Stats st[7];
    for (int i = 0; i < 7; ++i) st[i].clear();
    Stats all; all.clear();
    bool ok = true;
    float worst_raw = 0.0f, worst_ch = 0.0f;
    for (unsigned blk = 0; blk < blocks; ++blk) {
        const double t = (double)blk * kBlock / kRate;
        Controls k;
        int seg = 0;
        bool nn = false;
        if (is_tour) {
            k = tour(t, o, &nn, &seg);
        } else if (!strcmp(o.mode, "phrase")) {
            static const int kPhrase[8] = {62, 64, 65, 69, 67, 64, 62, 60};
            const int idx = (int)(t / 0.55);
            k.a = o.a; k.b = o.b; k.c = o.c;
            k.note = (float)kPhrase[idx % 8] + (o.note - 50.0f);
            k.gate = fmod(t, 0.55) < 0.4 && t < total - 1.0;
            static int last = -1;
            k.trigger = k.gate && idx != last;
            if (k.gate) last = idx;
        } else {   // hold
            k.a = o.a; k.b = o.b; k.c = o.c; k.note = o.note;
            k.gate = t < total - 1.0;
            k.trigger = blk == 0;
        }
        float rp = 0.0f;
        if (!v.render(l, r, kBlock, k, false, &rp)) ok = false;
        if (rp > worst_raw) worst_raw = rp;
        if (v.channel_peak > worst_ch) worst_ch = v.channel_peak;
        mem_push(l, r, kBlock);
        wav_write(&w, l, r, kBlock);
        if (is_tour) st[seg].add(l, r, kBlock);
        all.add(l, r, kBlock);
    }
    wav_close(&w);
    printf("render %s (%s, %.1f s, a %.2f b %.2f c %.2f)\n", o.out, o.mode, total, o.a, o.b, o.c);
    if (is_tour) for (int i = 0; i < 7; ++i) st[i].print(kLabels[i]);
    all.print("whole render");
    printf("  raw engine peak %.3f (per channel %.3f)%s\n", worst_raw, worst_ch, ok ? "" : "  (NON-FINITE OR > 4 SEEN)");
    return ok ? 0 : 1;
}

int cmd_check() {
    fast_float();
    Voice v;
    if (!v.init()) { fail("init() returned false"); return 1; }
    float l[kBlock], r[kBlock];
    char msg[256];

    // 1. every combination of extreme macros at pitches across the range
    static const float kVals[3] = {0.0f, 0.5f, 1.0f};
    static const float kNotes[7] = {24, 36, 50, 69, 84, 96, 108};
    mem_fill_with_past();
    int bad = 0;
    float worst = 0.0f, worst_ch = 0.0f;
    for (int ia = 0; ia < 3; ++ia) for (int ib = 0; ib < 3; ++ib) for (int ic = 0; ic < 3; ++ic)
    for (int in = 0; in < 7; ++in) {
        v.reset();
        Controls k = {kVals[ia], kVals[ib], kVals[ic], kNotes[in], true, true};
        const unsigned on = (unsigned)(0.4f * kRate / kBlock), off = (unsigned)(0.15f * kRate / kBlock);
        for (unsigned b = 0; b < on + off; ++b) {
            k.gate = b < on;
            k.trigger = b == 0;
            float rp = 0.0f;
            if (!v.render(l, r, kBlock, k, false, &rp)) {
                if (bad < 5) printf("        bad output: a %.1f b %.1f c %.1f note %.0f block %u (raw peak %g)\n",
                                    k.a, k.b, k.c, k.note, b, rp);
                ++bad;
                break;
            }
            if (rp > worst) worst = rp;
            if (v.channel_peak > worst_ch) worst_ch = v.channel_peak;
            mem_push(l, r, kBlock);
        }
    }
    snprintf(msg, sizeof(msg), "189 extreme cases (macros 0/0.5/1, MIDI 24..108): finite, raw peak <= 4 (worst %.2f, per channel %.2f)",
             worst, worst_ch);
    if (bad) fail(msg); else pass(msg);
    if (worst > 2.0f && !bad) warn("raw output peaks above 2.0: expect level differences against the other engines");

    // 2. macros jumping between 0 and 1 every block
    v.reset();
    bad = 0;
    for (unsigned b = 0; b < (unsigned)(2.0f * kRate / kBlock); ++b) {
        const float x = (b & 1) ? 1.0f : 0.0f;
        Controls k = {x, 1.0f - x, x, 50.0f + (float)(b % 24), true, (b % 40) == 0};
        if (!v.render(l, r, kBlock, k, false, NULL)) ++bad;
    }
    if (bad) fail("macros jumping 0<->1 every block: non-finite or > 4"); else pass("macros jumping 0<->1 every block stay finite and bounded");

    // 3. partial blocks (the sequencer renders pieces as small as 16 samples).
    // Each pass gets a fresh engine: an engine may keep state across reset()
    // on purpose (a memory, a non-volatile page, a strike counter), and the
    // two passes must start from the same state to be comparable.
    double rms_a = 0, rms_b = 0;
    for (int pass_i = 0; pass_i < 2; ++pass_i) {
        Voice* pv = new Voice;
        if (!pv->init()) { fail("init() returned false for the block-size test"); delete pv; break; }
        mem_fill_with_past();
        double acc = 0;
        unsigned count = 0;
        bool okp = true;
        const unsigned total = (unsigned)(1.5f * kRate);
        unsigned done = 0, step = 0;
        while (done < total) {
            unsigned n = pass_i == 0 ? (unsigned)kBlock : (unsigned)(16 + (step * 37) % 200);
            if (n > total - done) n = total - done;
            Controls k = {0.5f, 0.5f, 0.5f, 57.0f, done < (unsigned)(1.2f * kRate), done == 0};
            if (!pv->render(l, r, n, k, false, NULL)) okp = false;
            for (unsigned i = 0; i < n; ++i) acc += (double)l[i] * l[i];
            count += n; done += n; ++step;
        }
        delete pv;
        if (!okp) { fail("partial blocks (16..215 samples) give non-finite or > 4 output"); break; }
        (pass_i == 0 ? rms_a : rms_b) = sqrt(acc / (count ? count : 1));
    }
    snprintf(msg, sizeof(msg), "block-size independence: rms with 256-sample blocks %.4f, with 16..215-sample blocks %.4f", rms_a, rms_b);
    if (rms_a > 1e-6 && (rms_b / rms_a > 1.5 || rms_b / rms_a < 0.67)) warn(msg); else pass(msg);

    // 4. reset in the middle of a note, then carry on
    v.reset();
    bad = 0;
    for (unsigned b = 0; b < 200; ++b) {
        if (b == 60 || b == 61 || b == 130) v.eng.reset(kRate);
        Controls k = {0.7f, 0.3f, 0.8f, 45.0f, true, b == 0 || b == 62};
        if (!v.render(l, r, kBlock, k, false, NULL)) ++bad;
    }
    if (bad) fail("reset() in the middle of a note breaks the output"); else pass("reset() in the middle of a note is safe");

    // 5. a long held note with slowly wandering macros: no runaway, no DC
    v.reset();
    mem_fill_with_past();
    double first = 0, last = 0, dc = 0;
    unsigned nfirst = 0, nlast = 0, ndc = 0;
    bad = 0;
    const unsigned blocks = (unsigned)(60.0f * kRate / kBlock);
    for (unsigned b = 0; b < blocks; ++b) {
        const float t = (float)b * kBlock / kRate;
        Controls k = {0.5f + 0.45f * sinf(t * 0.31f), 0.5f + 0.45f * sinf(t * 0.23f + 1.0f),
                      0.5f + 0.45f * sinf(t * 0.17f + 2.0f), 50.0f + 7.0f * (float)((b / 300) % 3), true, b == 0};
        if (!v.render(l, r, kBlock, k, false, NULL)) ++bad;
        mem_push(l, r, kBlock);
        for (unsigned i = 0; i < kBlock; ++i) {
            const double m = 0.5 * (l[i] + r[i]);
            if (t < 5.0f) { first += m * m; ++nfirst; }
            if (t > 55.0f) { last += m * m; ++nlast; }
            dc += m; ++ndc;
        }
    }
    const double rf = sqrt(first / (nfirst ? nfirst : 1)), rl = sqrt(last / (nlast ? nlast : 1));
    snprintf(msg, sizeof(msg), "60 s held with wandering macros: rms first 5 s %.4f, last 5 s %.4f, dc %+.5f", rf, rl, dc / (ndc ? ndc : 1));
    if (bad) fail("60 s held note: non-finite or > 4 output");
    else if (rl > 4.0 * rf + 0.05 || fabs(dc / (ndc ? ndc : 1)) > 0.05) warn(msg);
    else pass(msg);
    if (rl < 1e-4) warn("a held note fades to nothing within 60 s (intended?)");

    // 6. the memory ring empty (start-up) must be harmless
    mem_clear();
    v.reset();
    bad = 0;
    for (unsigned b = 0; b < 300; ++b) {
        Controls k = {0.5f, 0.5f, 0.5f, 60.0f, b < 250, b == 0};
        if (!v.render(l, r, kBlock, k, false, NULL)) ++bad;
    }
    if (bad) fail("an empty memory ring breaks the output"); else pass("an empty memory ring is harmless");

    // 7. the scope picture
    ScopeData d;
    const unsigned seq = v.eng.read_scope(&d);
    if (!seq) warn("the engine publishes no scope picture");
    else if (!scope_valid(d, msg, sizeof(msg))) fail(msg);
    else {
        snprintf(msg, sizeof(msg), "scope picture valid (wave %d, points %d%s, grid %dx%d)", d.nwave, d.npts,
                 d.joined ? " joined" : "", d.gw, d.gh);
        pass(msg);
    }
    printf("%s: %d failed, %d warnings\n", g_fail ? "CHECK FAILED" : "CHECK PASSED", g_fail, g_warn);
    return g_fail ? 1 : 0;
}

int cmd_bench(const Opts& o) {
    fast_float();
    Voice v;
    if (!v.init()) return 1;
    mem_fill_with_past();
    float l[kBlock], r[kBlock];
    const float block_s = (float)kBlock / kRate;
    struct Case { const char* name; float a, b, c, note; } cases[4] = {
        {"defaults, D3", o.a, o.b, o.c, 50.0f},
        {"defaults, A5", o.a, o.b, o.c, 81.0f},
        {"all macros at 1, D3", 1.0f, 1.0f, 1.0f, 50.0f},
        {"all macros at 0, C2", 0.0f, 0.0f, 0.0f, 36.0f},
    };
    printf("engine render time as a share of real time (median / 95th percentile / worst of 2000 blocks)\n");
    for (int c = 0; c < 4; ++c) {
        v.reset();
        static double times[2000];
        for (int b = 0; b < 2000; ++b) {
            const float t = (float)b * block_s;
            Controls k = {cases[c].a + 0.05f * sinf(t * 2.0f), cases[c].b + 0.05f * sinf(t * 1.3f),
                          cases[c].c + 0.05f * sinf(t * 0.7f), cases[c].note, true, b == 0};
            if (k.a > 1) k.a = 1; if (k.b > 1) k.b = 1; if (k.c > 1) k.c = 1;
            if (k.a < 0) k.a = 0; if (k.b < 0) k.b = 0; if (k.c < 0) k.c = 0;
            v.render(l, r, kBlock, k, true, NULL);
            mem_push(l, r, kBlock);
            times[b] = v.render_time;
        }
        // sort
        for (int i = 1; i < 2000; ++i) for (int j = i; j > 0 && times[j - 1] > times[j]; --j) { double x = times[j]; times[j] = times[j - 1]; times[j - 1] = x; }
        printf("  %-22s %6.2f %%  %6.2f %%  %6.1f %%\n", cases[c].name, times[1000] / block_s * 100.0,
               times[1900] / block_s * 100.0, times[1999] / block_s * 100.0);
    }
    return 0;
}

int cmd_scope(const Opts& o) {
    if (!o.out) { fprintf(stderr, "scope needs an output path under out/\n"); return 2; }
    fast_float();
    Voice v;
    if (!v.init()) return 1;
    mem_fill_with_past();
    FILE* f = fopen(o.out, "w");
    if (!f) return 1;
    float l[kBlock], r[kBlock];
    const double marks[6] = {0.25, 0.75, 1.25, 1.75, 2.25, 2.75};
    int next = 0;
    for (unsigned b = 0; b < (unsigned)(3.0f * kRate / kBlock); ++b) {
        const double t = (double)b * kBlock / kRate;
        Controls k = {o.a, o.b, (float)(t / 3.0), o.note > 0 ? o.note : 62.0f, true, b == 0 || b == 200};
        v.render(l, r, kBlock, k, false, NULL);
        mem_push(l, r, kBlock);
        if (next < 6 && t >= marks[next]) {
            ScopeData d;
            if (v.eng.read_scope(&d)) dump_scope(f, t, d);
            ++next;
        }
    }
    fclose(f);
    printf("scope snapshots written to %s\n", o.out);
    return 0;
}

}  // namespace
#endif  // LAB_ENGINE

#ifdef LAB_EFFECT
// ===========================================================================
// Effects: the test source through the effect
// ===========================================================================
namespace {

int cmd_render(const Opts& o) {
    if (!o.out) { fprintf(stderr, "render needs an output path under out/\n"); return 2; }
    fast_float();
    LAB_EFFECT fx;
    if (!fx.init(kRate, kBlock)) { fprintf(stderr, "effect init failed\n"); return 1; }
    fx.reset();
    TestSource src;
    Wav w;
    if (!wav_open(&w, o.out)) return 1;
    float l[kBlock], r[kBlock];
    // 0-4 s at the given settings; 4-8 amount 0->1; 8-12 aux 0->1; input stops at 12; tail to 30
    const double total = !strcmp(o.mode, "tour") ? 30.0 : (double)o.seconds;
    const unsigned blocks = (unsigned)(total * kRate / kBlock);
    static const char* const kLabels[4] = {"given settings", "sweep amount", "sweep aux", "tail (no input)"};
    Stats st[4];
    for (int i = 0; i < 4; ++i) st[i].clear();
    double tail_end = 0.0;
    for (unsigned b = 0; b < blocks; ++b) {
        const double t = (double)b * kBlock / kRate;
        src.render(l, r, kBlock, !strcmp(o.mode, "tour") ? 12.0 : total - 3.0);
        float amount = o.amount, aux = o.aux;
        int seg = 0;
        if (!strcmp(o.mode, "tour")) {
            if (t >= 4.0 && t < 8.0) { seg = 1; amount = (float)((t - 4.0) / 4.0); }
            else if (t >= 8.0 && t < 12.0) { seg = 2; aux = (float)((t - 8.0) / 4.0); }
            else if (t >= 12.0) seg = 3;
        }
        const bool gate = fmod(t, 0.5) < 0.35 && t < 12.0;
        fx.process(l, r, kBlock, amount, aux, gate);
        wav_write(&w, l, r, kBlock);
        st[seg].add(l, r, kBlock);
        float pk = 0.0f;
        for (unsigned i = 0; i < kBlock; ++i) { if (fabsf(l[i]) > pk) pk = fabsf(l[i]); if (fabsf(r[i]) > pk) pk = fabsf(r[i]); }
        if (t >= 12.0 && pk > 1e-4f) tail_end = t;
    }
    wav_close(&w);
    printf("render %s (%s, %.1f s, amount %.2f aux %.2f)\n", o.out, o.mode, total, o.amount, o.aux);
    for (int i = 0; i < 4; ++i) st[i].print(kLabels[i]);
    if (!strcmp(o.mode, "tour")) printf("  tail above -80 dB until %.2f s (input stopped at 12.0 s)\n", tail_end);
    return 0;
}

int cmd_check() {
    fast_float();
    char msg[256];
    float l[kBlock], r[kBlock], l0[kBlock], r0[kBlock];
    LAB_EFFECT fx;
    if (!fx.init(kRate, kBlock)) { fail("init() returned false"); return 1; }

    // 1. bypass
    fx.reset();
    TestSource src;
    double worst = 0.0;
    for (unsigned b = 0; b < (unsigned)(2.0f * kRate / kBlock); ++b) {
        src.render(l, r, kBlock, 100.0);
        memcpy(l0, l, sizeof(l)); memcpy(r0, r, sizeof(r));
        fx.process(l, r, kBlock, 0.0f, 0.5f, true);
        for (unsigned i = 0; i < kBlock; ++i) {
            const double d = fabs((double)l[i] - l0[i]) + fabs((double)r[i] - r0[i]);
            if (d > worst) worst = d;
        }
    }
    snprintf(msg, sizeof(msg), "amount 0 from reset is a clean bypass (largest difference %.2g)", worst);
    if (worst > 1e-6) fail(msg); else pass(msg);

    // 2. a grid of settings
    int bad = 0;
    float wpk = 0.0f;
    for (int ia = 0; ia <= 4; ++ia) for (int ix = 0; ix <= 4; ++ix) {
        fx.reset();
        TestSource s2;
        for (unsigned b = 0; b < (unsigned)(1.5f * kRate / kBlock); ++b) {
            s2.render(l, r, kBlock, 100.0);
            fx.process(l, r, kBlock, ia * 0.25f, ix * 0.25f, (b % 60) < 40);
            for (unsigned i = 0; i < kBlock; ++i) {
                if (!finite(l[i]) || !finite(r[i])) { ++bad; break; }
                if (fabsf(l[i]) > wpk) wpk = fabsf(l[i]);
                if (fabsf(r[i]) > wpk) wpk = fabsf(r[i]);
            }
        }
    }
    snprintf(msg, sizeof(msg), "25 settings (amount, aux in 0..1): finite, peak %.2f (input peak ~0.6)", wpk);
    if (bad || wpk > 4.0f) fail(msg); else pass(msg);
    if (wpk > 2.0f && !bad) warn("output peaks above 2.0 for a 0.6 input: too much gain somewhere");

    // 3. tails die away
    static const float kAux[3] = {0.0f, 0.5f, 1.0f};
    for (int a = 0; a < 3; ++a) {
        fx.reset();
        TestSource s3;
        double quiet_at = -1.0;
        for (unsigned b = 0; b < (unsigned)(45.0f * kRate / kBlock); ++b) {
            const double t = (double)b * kBlock / kRate;
            s3.render(l, r, kBlock, 3.0);
            fx.process(l, r, kBlock, 1.0f, kAux[a], t < 3.0 && fmod(t, 0.5) < 0.35);
            float pk = 0.0f;
            for (unsigned i = 0; i < kBlock; ++i) { if (fabsf(l[i]) > pk) pk = fabsf(l[i]); if (fabsf(r[i]) > pk) pk = fabsf(r[i]); }
            if (t > 3.0 && pk > 1e-4f) quiet_at = -1.0;
            else if (t > 3.0 && quiet_at < 0.0) quiet_at = t;
        }
        snprintf(msg, sizeof(msg), "amount 1, aux %.1f: after the input stops at 3 s the output falls below -80 dB at %.1f s", kAux[a], quiet_at);
        if (quiet_at < 0.0) { snprintf(msg, sizeof(msg), "amount 1, aux %.1f: the tail is still above -80 dB 42 s after the input stopped", kAux[a]); fail(msg); }
        else if (quiet_at > 33.0) warn(msg);
        else pass(msg);
    }

    // 4. controls jumping every block, and partial blocks
    fx.reset();
    TestSource s4;
    bad = 0;
    unsigned done = 0, step = 0;
    while (done < (unsigned)(3.0f * kRate)) {
        const unsigned n = (unsigned)(16 + (step * 37) % 200);
        s4.render(l, r, n, 100.0);
        fx.process(l, r, n, (step & 1) ? 1.0f : 0.0f, (step & 2) ? 1.0f : 0.0f, (step & 4) != 0);
        for (unsigned i = 0; i < n; ++i) if (!finite(l[i]) || !finite(r[i]) || fabsf(l[i]) > 4.0f || fabsf(r[i]) > 4.0f) { ++bad; break; }
        done += n; ++step;
    }
    if (bad) fail("controls jumping every block with partial blocks: non-finite or > 4"); else pass("controls jumping every block with 16..215-sample blocks stay finite and bounded");

    ScopeData d;
    if (fx.read_scope(&d)) {
        if (!scope_valid(d, msg, sizeof(msg))) fail(msg); else pass("scope picture valid");
    }
    printf("%s: %d failed, %d warnings\n", g_fail ? "CHECK FAILED" : "CHECK PASSED", g_fail, g_warn);
    return g_fail ? 1 : 0;
}

int cmd_bench(const Opts& o) {
    fast_float();
    LAB_EFFECT fx;
    if (!fx.init(kRate, kBlock)) return 1;
    TestSource src;
    float l[kBlock], r[kBlock];
    const float block_s = (float)kBlock / kRate;
    const float settings[3][2] = {{o.amount, o.aux}, {1.0f, 1.0f}, {1.0f, 0.0f}};
    printf("effect time as a share of real time (median / 95th percentile / worst of 2000 blocks)\n");
    for (int c = 0; c < 3; ++c) {
        fx.reset();
        static double times[2000];
        for (int b = 0; b < 2000; ++b) {
            src.render(l, r, kBlock, 100.0);
            const double t0 = now_s();
            fx.process(l, r, kBlock, settings[c][0], settings[c][1], (b % 60) < 40);
            times[b] = now_s() - t0;
        }
        for (int i = 1; i < 2000; ++i) for (int j = i; j > 0 && times[j - 1] > times[j]; --j) { double x = times[j]; times[j] = times[j - 1]; times[j - 1] = x; }
        printf("  amount %.2f aux %.2f   %6.2f %%  %6.2f %%  %6.1f %%\n", settings[c][0], settings[c][1],
               times[1000] / block_s * 100.0, times[1900] / block_s * 100.0, times[1999] / block_s * 100.0);
    }
    return 0;
}

int cmd_scope(const Opts& o) {
    if (!o.out) return 2;
    fast_float();
    LAB_EFFECT fx;
    if (!fx.init(kRate, kBlock)) return 1;
    fx.reset();
    TestSource src;
    FILE* f = fopen(o.out, "w");
    if (!f) return 1;
    float l[kBlock], r[kBlock];
    const double marks[6] = {0.5, 1.5, 2.5, 3.5, 4.5, 5.5};
    int next = 0;
    for (unsigned b = 0; b < (unsigned)(6.0f * kRate / kBlock); ++b) {
        const double t = (double)b * kBlock / kRate;
        src.render(l, r, kBlock, 4.0);
        fx.process(l, r, kBlock, o.amount, o.aux, t < 4.0 && fmod(t, 0.5) < 0.35);
        if (next < 6 && t >= marks[next]) {
            ScopeData d;
            if (fx.read_scope(&d)) dump_scope(f, t, d);
            ++next;
        }
    }
    fclose(f);
    printf("scope snapshots written to %s\n", o.out);
    return 0;
}

}  // namespace
#endif  // LAB_EFFECT

int main(int argc, char** argv) {
    init_tables();
    mem_init();
    const Opts o = parse(argc, argv);
    if (!strcmp(o.cmd, "render")) return cmd_render(o);
    if (!strcmp(o.cmd, "check")) return cmd_check();
    if (!strcmp(o.cmd, "bench")) return cmd_bench(o);
    if (!strcmp(o.cmd, "scope")) return cmd_scope(o);
    printf("usage: lab render out/NAME.wav [--mode tour|hold|phrase] [--note N] [--seconds S] [--a A --b B --c C | --amount X --aux Y]\n"
           "       lab check\n       lab bench [...]\n       lab scope out/NAME.txt [...]\n");
    return 2;
}

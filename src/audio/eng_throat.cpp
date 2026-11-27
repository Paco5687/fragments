#include "audio/eng_throat.h"

#include <math.h>

namespace fr {

namespace {

const float kPi = 3.14159265f;
const float kTwoTo32 = 4294967296.0f;
const float kInv2To32 = 1.0f / 4294967296.0f;
const float kOutGain = 2.0f;
const float kScopeLo = 30.0f, kScopeHi = 5000.0f;   // the picture's log frequency axis
// Peak control for the extreme corners (low FOCUS or chaos with full makeup).
// A block-rate trim (instant attack one block late, 0.3 s release) holds a
// sustained overshoot at kTrimAt; a soft knee from kTrimAt towards kKneeTop
// catches the few samples of a burst that arrive before the trim reacts.
// The clean voice and the default sygyt peak below kTrimAt and are untouched;
// strong growl at low FOCUS or in chaos is held down by at most about 2.6 dB.
const float kTrimAt = 1.35f, kKneeTop = 1.5f;

// NaN maps to 0 (every comparison with NaN is false), so a bad macro can never
// reach the (int) conversions below.
inline float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
// log2 to about 0.01 (plenty for a picture); -40 for zero or less.
inline float fast_log2(float x) {
    if (!(x > 1e-12f)) return -40.0f;
    union { float f; uint32_t i; } u;
    u.f = x;
    const float e = (float)(int)((u.i >> 23) & 255u) - 128.0f;
    u.i = (u.i & 0x007FFFFFu) | 0x3F800000u;
    const float m = u.f;
    return e + (-0.34484843f * m + 2.02466578f) * m - 0.67487759f;
}

inline bool sane(float v) { return v > -1.0e4f && v < 1.0e4f; }   // also false for NaN
inline bool differs(float x, float y) { return x < y || x > y; }    // never true for NaN

// Unity-peak 2-pole resonator design (the gain at fc is 1).
inline void design(float fc, float bw, float rate, float* a1, float* a2, float* b0) {
    const float th = 2.0f * kPi * fc / rate;
    const float r = expf(-kPi * bw / rate);
    const float c = cosf(th);
    *a1 = 2.0f * r * c;
    *a2 = r * r;
    const float c2 = 2.0f * c * c - 1.0f;   // cos(2 th)
    float q = 1.0f - 2.0f * r * c2 + r * r;
    if (q < 0.0f) q = 0.0f;
    *b0 = (1.0f - r) * sqrtf(q);
}

// GROWL -> logistic parameter: fixed point, period 2, period 4, cascade,
// chaos, the period-3 window (held across 0.84-0.90), chaos.
const float kGrowlC[9] = {0.0f, 0.15f, 0.45f, 0.60f, 0.70f, 0.80f, 0.84f, 0.90f, 1.0f};
const float kGrowlR[9] = {2.90f, 3.00f, 3.449f, 3.544f, 3.569f, 3.74f, 3.8284f, 3.8415f, 3.99f};

float growl_r(float c) {
    c = clamp01(c);
    for (int i = 0; i < 8; ++i)
        if (c <= kGrowlC[i + 1])
            return kGrowlR[i] + (kGrowlR[i + 1] - kGrowlR[i]) * (c - kGrowlC[i]) / (kGrowlC[i + 1] - kGrowlC[i]);
    return kGrowlR[8];
}

// Complex response of one resonator at z^-1 = (zr, zi), z^-2 = (z2r, z2i).
inline void res_resp(float a1, float a2, float b0, float zr, float zi, float z2r, float z2i,
                     float* hr, float* hi) {
    const float dr = 1.0f - a1 * zr + a2 * z2r;
    const float di = -a1 * zi + a2 * z2i;
    const float m = dr * dr + di * di;
    const float s = m > 1e-20f ? b0 / m : 0.0f;
    *hr = dr * s;
    *hi = -di * s;
}

}  // namespace

ThroatEngine::ThroatEngine()
    : rate_(44100.0f), table_rate_(0.0f), phase_(0), jit_(0), x_(0.5f), amp_t_(1.0f), g_(1.0f),
      abar_(0.9f), p2_(1.0f), amp_h1_(1.0f), amp_h2_(1.0f), cyc_(0), e2_(0.0f), e3r_(0.0f),
      e3i_(0.0f), e4r_(0.0f), e4i_(0.0f), lp_(0.0f), lp_k_(0.1f), h_cur_(8.0f), h_sel_(8),
      primed_(false), seen_(false), last_inc1_(0), last_a1_(0.0f), last_b1_(0.0f), last_c1_(0.0f),
      gd_(0.0f), g1_(0.0f), gw_(0.0f), g3_(0.0f), sg_(0.0f), side_lfo_(0),
      trim_(1.0f), trim_pk_(0.0f), scope_count_(0), scope_col_tick_(0), grid_col_(0),
      stage_(0), needle_col_(-1), peak_(1e-9f), vis_env_(0.0f) {
    memset(&f1_, 0, sizeof(f1_));
    memset(&w1_, 0, sizeof(w1_));
    memset(&w2_, 0, sizeof(w2_));
    memset(&f3_, 0, sizeof(f3_));
    memset(cos1_, 0, sizeof(cos1_));
    memset(sin1_, 0, sizeof(sin1_));
    memset(freq_, 0, sizeof(freq_));
    memset(mags_, 0, sizeof(mags_));
    memset(hist_, 0, sizeof(hist_));
    memset(&sd_, 0, sizeof(sd_));
    waver_lfo_[0] = 0x40000000u;   // start the three wavers out of step
    waver_lfo_[1] = 0xA0000000u;
    waver_lfo_[2] = 0x10000000u;
}

void ThroatEngine::prepare_tables(float rate) {
    const float lr = logf(kScopeHi / kScopeLo);
    for (int i = 0; i < kWave; ++i) {
        const float f = kScopeLo * expf(lr * (float)i / (float)(kWave - 1));
        freq_[i] = f;
        const float w = 2.0f * kPi * f / rate;
        cos1_[i] = cosf(w);
        sin1_[i] = sinf(w);
    }
    table_rate_ = rate;
}

bool ThroatEngine::init(float rate, unsigned /*max_frames*/) {
    prepare_tables(rate);
    reset(rate);
    return true;
}

void ThroatEngine::reset(float rate) {
    rate_ = rate > 1000.0f ? rate : 44100.0f;
    if (table_rate_ != rate_) prepare_tables(rate_);   // only if the rate ever changes
    phase_ = 0;
    jit_ = 0;
    x_ = 0.5f;
    amp_t_ = g_ = 1.0f;
    abar_ = 0.9f;
    p2_ = 1.0f;
    amp_h1_ = amp_h2_ = 1.0f;
    cyc_ = 0;
    e2_ = e3r_ = e3i_ = e4r_ = e4i_ = 0.0f;
    trim_ = 1.0f;
    trim_pk_ = 0.0f;
    lp_ = 0.0f;
    f1_.y1 = f1_.y2 = w1_.y1 = w1_.y2 = w2_.y1 = w2_.y2 = f3_.y1 = f3_.y2 = 0.0f;
    stage_ = 0;
    primed_ = false;   // the first block sets the harmonic and coefficients without ramps
    seen_ = false;
    vis_env_ = 0.0f;
}

void ThroatEngine::render(float* out, float* side, unsigned n, const EngineBlock& b) {
    if (n == 0) return;
    // A note after a pause that never reached sleep.  The synth snaps pitch
    // and macros to their targets while its envelope is below 1e-4 (-80 dB),
    // so a block's start values differ from the last block's end values then
    // and only then; but it calls reset() only on a wake from sleep, which
    // with the effects on comes 1.6 s (8 s) after the sound stopped.  Such a
    // note starts exactly as after a sleep: otherwise the whistle slid in from
    // the old note's harmonic (8 -> 12 took 150 ms) and the resonators started
    // from the old pitch.  A note struck in an audible release has continuous
    // start values and keeps its slide.  (NaN never counts as a change.)
    if (seen_ && (b.inc0 != last_inc1_ || differs(b.a0, last_a1_) || differs(b.b0, last_b1_) ||
                  differs(b.c0, last_c1_)))
        reset(rate_);
    seen_ = true;
    last_inc1_ = b.inc1;
    last_a1_ = b.a1;
    last_b1_ = b.b1;
    last_c1_ = b.c1;
    const float fs = rate_;
    const float inv_n = 1.0f / (float)n;

    // ---- pitch ------------------------------------------------------------
    // keep the increment in a range where the BLEP division and the
    // per-cycle jitter stay well defined (about 0.2 Hz .. 10 kHz)
    uint32_t inc_a = b.inc0, inc_b = b.inc1;
    if (inc_a < 20000u) inc_a = 20000u;
    if (inc_b < 20000u) inc_b = 20000u;
    if (inc_a > 1000000000u) inc_a = 1000000000u;
    if (inc_b > 1000000000u) inc_b = 1000000000u;
    const float f0 = (float)inc_b * fs * kInv2To32;

    const float A = clamp01(b.a1), B = clamp01(b.b1), C = clamp01(b.c1);

    // ---- OVERTON: harmonic quantiser with hysteresis, glide in time -------
    const float hc = 3.0f + 13.0f * A;
    if (!primed_) {
        h_sel_ = (int)(hc + 0.5f);
    } else if (fabsf(hc - (float)h_sel_) > 0.6f) {
        h_sel_ = (int)(hc + 0.5f);
    }
    int hmax = (int)(9000.0f / f0);
    if (hmax < 2) hmax = 2;
    const int h_tgt = h_sel_ < hmax ? h_sel_ : hmax;
    if (!primed_) {
        h_cur_ = (float)h_tgt;
    } else {
        const float kh = 1.0f - expf(-(float)n / (0.035f * fs));
        h_cur_ += ((float)h_tgt - h_cur_) * kh;
        if (fabsf((float)h_tgt - h_cur_) < 0.002f) h_cur_ = (float)h_tgt;
    }
    if (!(h_cur_ >= 1.0f && h_cur_ <= 64.0f)) h_cur_ = (float)h_tgt;   // also catches NaN

    // ---- FOCUS: the tract ---------------------------------------------------
    const float q = 6.0f + 64.0f * B * B;
    // The whistle's slow waver (sygyt is never perfectly still): the formant
    // centre moves +-0.15 % (+-2.6 cents, about a tenth of the whistle's
    // bandwidth at Q 70, so it stays on its harmonic) at 0.23 Hz, and the
    // whistle level moves +-0.5 dB from two incommensurate LFOs (0.31 and
    // 0.47 Hz) so that it never repeats like a tremolo.  Per block only.
    waver_lfo_[0] += (uint32_t)(0.23f * kTwoTo32 / fs) * n;
    waver_lfo_[1] += (uint32_t)(0.31f * kTwoTo32 / fs) * n;
    waver_lfo_[2] += (uint32_t)(0.47f * kTwoTo32 / fs) * n;
    const float kLfoRad = 2.0f * kPi * kInv2To32;
    const float wv_f = sinf((float)waver_lfo_[0] * kLfoRad);
    const float wv_a = 0.6f * sinf((float)waver_lfo_[1] * kLfoRad) + 0.4f * sinf((float)waver_lfo_[2] * kLfoRad);
    float fw = h_cur_ * f0 * (1.0f + 0.0015f * wv_f);
    fw = clampf(fw, 20.0f, 0.42f * fs);
    float bw = fw / q;
    if (bw < 3.0f) bw = 3.0f;
    float wa1, wa2, wb0;
    design(fw, bw, fs, &wa1, &wa2, &wb0);
    const float fc1 = 650.0f - 300.0f * B - 80.0f * A;
    design(fc1, 90.0f, fs, &f1_.a1, &f1_.a2, &f1_.b0);
    float fc3 = 2700.0f;
    if (fw < 2700.0f) fc3 = 2700.0f + (fw - 2700.0f) * 0.5f * B;
    design(fc3, 180.0f, fs, &f3_.a1, &f3_.a2, &f3_.b0);

    // Peak trim from the last block's untrimmed peak.  It is folded into the
    // output gains, which are ramped across the block anyway (no per-sample cost).
    const float tr0 = trim_;
    float tr1 = 1.0f;
    if (trim_pk_ > kTrimAt) tr1 = kTrimAt / trim_pk_;
    if (tr1 > tr0) tr1 = tr0 + (tr1 - tr0) * (1.0f - expf(-(float)n / (0.3f * fs)));
    const float og = kOutGain * (0.85f + 0.15f * B) * tr1;   // the open vowel is a little denser
    const float gd_end = og * (0.5f - 0.25f * B);
    const float g1_end = og * (0.6f - 0.25f * B);
    const float gw_end = og * 0.6f * (0.25f + 0.75f * B) * powf(h_cur_, 0.8f) * (1.0f + 0.058f * wv_a);
    const float g3_end = og * (0.3f - 0.25f * B);
    const float lp_k = 1.0f - expf(-2.0f * kPi * (4.0f * f0 < 2000.0f ? 4.0f * f0 : 2000.0f) / fs);

    // side LFO, 0.13 Hz
    side_lfo_ += (uint32_t)(0.13f * kTwoTo32 / fs) * n;
    const float sg_end = 0.3f * sinf((float)side_lfo_ * kInv2To32 * 2.0f * kPi);

    if (!primed_) {
        w1_.a1 = wa1; w1_.a2 = wa2; w1_.b0 = wb0;
        gd_ = gd_end; g1_ = g1_end; gw_ = gw_end; g3_ = g3_end; sg_ = sg_end;
        primed_ = true;
    }

    // ---- GROWL --------------------------------------------------------------
    const float r_log = growl_r(C);
    const float inv_r4 = 4.0f / r_log;
    const float depth = clamp01((C - 0.10f) * (1.0f / 0.35f));
    const float jit_k = 0.03f * depth;
    const float k18 = 1.8f * depth;
    // Period-4 emphasis.  In the period-4 window the logistic cycle's loud pair
    // (a = 1.0, 0.945) and quiet pair (0.57, 0.44) are nearly equal after the
    // amp map, so the two-octaves-down component sat about 22 dB under the
    // fundamental.  A cycle that is quieter than the one two cycles before gets
    // quieter still: that difference is zero at the fixed point and in period 2
    // (their levels are unchanged) and is pure period 4 in period 4.  Only the
    // downward side is used so that the loud pair keeps its full period-2 swing
    // (the symmetric form traded f0/2 away 1:1 against the clamps).
    const float k4 = 5.0f * depth;
    // Per-cycle loudness makeup.  The narrow whistle smooths the cycle-to-cycle
    // swings, the broad open-vowel formants pass them straight through, so the
    // makeup is gentler at low FOCUS (otherwise the loud cycles peak above 2).
    const float p2_floor = 0.16f + 0.24f * (1.0f - B);
    if (b.trigger) x_ = 0.5f;   // every note's growl starts from the same state

    // ---- ramps ----------------------------------------------------------------
    float ca1 = w1_.a1, ca2 = w1_.a2, cb0 = w1_.b0;
    const float da1 = (wa1 - ca1) * inv_n, da2 = (wa2 - ca2) * inv_n, db0 = (wb0 - cb0) * inv_n;
    float gd = gd_, g1 = g1_, gw = gw_, g3 = g3_;
    const float dgd = (gd_end - gd) * inv_n, dg1 = (g1_end - g1) * inv_n;
    const float dgw = (gw_end - gw) * inv_n, dg3 = (g3_end - g3) * inv_n;
    float sgw = sg_ * gw_;
    const float dsgw = (sg_end * gw_end - sgw) * inv_n;
    const int32_t dinc = (int32_t)(inc_b - inc_a) / (int32_t)n;

    // ---- state into locals ---------------------------------------------------
    uint32_t phase = phase_, inc = inc_a, lcg = breath_.state;
    int32_t jit = jit_;
    float x = x_, amp_t = amp_t_, g = g_, abar = abar_, p2 = p2_;
    float amp_h1 = amp_h1_, amp_h2 = amp_h2_;
    float lp = lp_;
    float f1y1 = f1_.y1, f1y2 = f1_.y2, f1a1 = f1_.a1, f1a2 = f1_.a2, f1b0 = f1_.b0;
    float f3y1 = f3_.y1, f3y2 = f3_.y2, f3a1 = f3_.a1, f3a2 = f3_.a2, f3b0 = f3_.b0;
    float w1y1 = w1_.y1, w1y2 = w1_.y2, w2y1 = w2_.y1, w2y2 = w2_.y2;
    unsigned cyc = cyc_;
    float pk = 0.0f;   // this block's output peak
    float e2 = e2_, e3r = e3r_, e3i = e3i_, e4r = e4r_, e4i = e4i_;

    for (unsigned i = 0; i < n; ++i) {
        inc += (uint32_t)dinc;
        const uint32_t step = inc + (uint32_t)jit;
        phase += step;
        const bool closed = phase < step;
        if (closed) {   // a glottal cycle just closed
            x = r_log * x * (1.0f - x);
            if (!(x > 1e-6f && x < 0.999999f)) x = 0.5003f;   // also rejects NaN
            const float a = x * inv_r4;
            float amp = 1.0f - k18 * (1.0f - a);
            amp = amp < 0.05f ? 0.05f : (amp > 1.0f ? 1.0f : amp);
            const float d2 = amp - amp_h2;   // against two cycles ago (pre-emphasis values)
            amp_h2 = amp_h1; amp_h1 = amp;
            if (d2 < 0.0f) {
                amp += k4 * d2;
                if (amp < 0.05f) amp = 0.05f;
            }
            abar += 0.1f * (a - abar);
            p2 += 0.1f * (amp * amp - p2);
            amp_t = amp / sqrtf(p2 > p2_floor ? p2 : p2_floor);   // makeup at most x2.5 (x1.6 at FOCUS 0)
            jit = (int32_t)((float)inc * jit_k * (a - abar));
            // period-2, -3 and -4 strength of the cycle amplitudes (for the picture)
            ++cyc;
            e2 += 0.02f * (((cyc & 1u) ? amp : -amp) - e2);
            const unsigned k3 = cyc % 3u;
            const float cr = k3 == 0 ? 1.0f : -0.5f;
            const float ci = k3 == 0 ? 0.0f : (k3 == 1 ? -0.8660254f : 0.8660254f);
            e3r += 0.02f * (amp * cr - e3r);
            e3i += 0.02f * (amp * ci - e3i);
            const unsigned k4i = cyc & 3u;   // e^{-j pi k / 2}: 1, -j, -1, j
            e4r += 0.02f * ((k4i == 0 ? amp : (k4i == 2 ? -amp : 0.0f)) - e4r);
            e4i += 0.02f * ((k4i == 1 ? -amp : (k4i == 3 ? amp : 0.0f)) - e4i);
        }
        float saw = (float)phase * (2.0f * kInv2To32) - 1.0f;
        if (closed) {
            const float u = (float)phase / (float)step;
            saw -= u + u - u * u - 1.0f;
        } else if (phase > 0u - step) {
            const float u = -(float)(0u - phase) / (float)step;
            saw -= u * u + u + u + 1.0f;
        }
        g += (amp_t - g) * 0.2f;
        float e = saw * g;
        if (phase < 0x9999999Au) {   // breath during the open 60 % of the cycle
            lcg = lcg * 1664525u + 1013904223u;
            e += (float)(int32_t)lcg * (0.04f / 2147483648.0f);
        }
        lp += (e - lp) * lp_k;

        ca1 += da1; ca2 += da2; cb0 += db0;
        const float w1 = cb0 * e + ca1 * w1y1 - ca2 * w1y2;
        w1y2 = w1y1; w1y1 = w1;
        const float w = cb0 * w1 + ca1 * w2y1 - ca2 * w2y2;
        w2y2 = w2y1; w2y1 = w;
        const float y1 = f1b0 * e + f1a1 * f1y1 - f1a2 * f1y2;
        f1y2 = f1y1; f1y1 = y1;
        const float y3 = f3b0 * e + f3a1 * f3y1 - f3a2 * f3y2;
        f3y2 = f3y1; f3y1 = y3;

        gd += dgd; g1 += dg1; gw += dgw; g3 += dg3; sgw += dsgw;
        const float o = gd * lp + g1 * y1 + gw * w + g3 * y3;
        const float ao = fabsf(o);
        pk = ao > pk ? ao : pk;
        out[i] = o;
        side[i] = sgw * w;
    }
    // the soft knee, only in a block whose (trimmed) peak passed kTrimAt (rare)
    if (pk > kTrimAt) {
        const float inv_room = 1.0f / (kKneeTop - kTrimAt);
        for (unsigned i = 0; i < n; ++i) {
            const float v = out[i], av = fabsf(v);
            if (av > kTrimAt) {
                const float ex = av - kTrimAt;
                const float y = kTrimAt + ex / (1.0f + ex * inv_room);
                out[i] = v < 0.0f ? -y : y;
            }
        }
    }
    trim_ = tr1;
    pk /= tr0 < tr1 ? tr0 : tr1;   // the untrimmed peak (a slight overestimate while the trim moves)
    trim_pk_ = pk < 1.0e4f ? pk : 1.0e4f;

    // ---- state back, with guards -------------------------------------------
    phase_ = phase;
    jit_ = jit;
    x_ = x; amp_t_ = amp_t; g_ = g; abar_ = abar; p2_ = p2;
    amp_h1_ = amp_h1; amp_h2_ = amp_h2;
    breath_.state = lcg;
    cyc_ = cyc % 12u;   // keeps the phase of the 2-, 3- and 4-cycle detectors
    e2_ = e2; e3r_ = e3r; e3i_ = e3i; e4r_ = e4r; e4i_ = e4i;
    lp_ = lp; lp_k_ = lp_k;
    f1_.y1 = f1y1; f1_.y2 = f1y2;
    f3_.y1 = f3y1; f3_.y2 = f3y2;
    w1_.y1 = w1y1; w1_.y2 = w1y2; w2_.y1 = w2y1; w2_.y2 = w2y2;
    w1_.a1 = wa1; w1_.a2 = wa2; w1_.b0 = wb0;
    gd_ = gd_end; g1_ = g1_end; gw_ = gw_end; g3_ = g3_end; sg_ = sg_end;
    if (!(sane(lp_) && sane(f1y1) && sane(f1y2) && sane(f3y1) && sane(f3y2) && sane(w1y1) &&
          sane(w1y2) && sane(w2y1) && sane(w2y2) && sane(g_) && sane(amp_t_) && sane(p2_) &&
          sane(abar_) && sane(e2_) && sane(e3r_) && sane(e3i_) && sane(e4r_) && sane(e4i_) &&
          sane(amp_h1_) && sane(amp_h2_))) {
        lp_ = 0.0f;
        f1_.y1 = f1_.y2 = f3_.y1 = f3_.y2 = w1_.y1 = w1_.y2 = w2_.y1 = w2_.y2 = 0.0f;
        g_ = amp_t_ = p2_ = 1.0f;
        abar_ = 0.9f;
        jit_ = 0;
        x_ = 0.5f;
        amp_h1_ = amp_h2_ = 1.0f;
        e2_ = e3r_ = e3i_ = e4r_ = e4i_ = 0.0f;
    }

    // ---- picture ---------------------------------------------------------------
    // About 30 pictures a second.  The work is spread over five consecutive
    // calls (four quarters of the tract curve, then the ladder and publish) so
    // that no single block pays for a whole picture.
    const float target = b.gate ? 1.0f : 0.0f;
    vis_env_ += (target - vis_env_) * (1.0f - expf(-(float)n / ((b.gate ? 0.01f : 0.25f) * fs)));
    scope_count_ += n;
    const unsigned period = (unsigned)(fs / 30.0f);
    if (stage_ == 0 && scope_count_ >= period) {
        scope_count_ -= period;
        if (scope_count_ >= period) scope_count_ = 0;
        stage_ = 1;
        peak_ = 1e-9f;
    }
    if (stage_ > 0) {
        if (stage_ <= 4) {
            scope_curve(f0, (stage_ - 1) * (kWave / 4), stage_ * (kWave / 4));
            ++stage_;
        } else {
            const float mean = sqrtf(p2_ > 0.01f ? p2_ : 0.01f);
            const float s2 = fabsf(e2_) / mean;
            const float s3 = 2.0f * sqrtf(e3r_ * e3r_ + e3i_ * e3i_) / mean;
            const float s4 = 2.0f * sqrtf(e4r_ * e4r_ + e4i_ * e4i_) / mean;
            publish_scope(f0, s2 < 1.0f ? s2 : 1.0f, s3 < 1.0f ? s3 : 1.0f, s4 < 1.0f ? s4 : 1.0f, C);
            stage_ = 0;
        }
    }
}

float ThroatEngine::tract_mag(float c, float s) const {
    const float zr = c, zi = -s;
    const float z2r = c * c - s * s, z2i = -2.0f * c * s;
    float hr, hi, tr, ti;
    {   // drone low-pass k / (1 - (1-k) z^-1)
        const float p = 1.0f - lp_k_;
        const float dr = 1.0f - p * zr, di = -p * zi;
        const float m = dr * dr + di * di;
        const float sc = m > 1e-20f ? lp_k_ / m : 0.0f;
        tr = gd_ * dr * sc;
        ti = -gd_ * di * sc;
    }
    res_resp(f1_.a1, f1_.a2, f1_.b0, zr, zi, z2r, z2i, &hr, &hi);
    tr += g1_ * hr; ti += g1_ * hi;
    res_resp(f3_.a1, f3_.a2, f3_.b0, zr, zi, z2r, z2i, &hr, &hi);
    tr += g3_ * hr; ti += g3_ * hi;
    res_resp(w1_.a1, w1_.a2, w1_.b0, zr, zi, z2r, z2i, &hr, &hi);
    tr += gw_ * (hr * hr - hi * hi);
    ti += gw_ * (2.0f * hr * hi);
    return sqrtf(tr * tr + ti * ti);
}

// Columns [i0, i1) of the tract curve: |T(f)| times the source's 1/h slope,
// so that the harmonic dots sit exactly on it (the whistled one on the needle).
void ThroatEngine::scope_curve(float f0, int i0, int i1) {
    const float fs = rate_;
    float fw = h_cur_ * f0;
    if (fw > 0.42f * fs) fw = 0.42f * fs;
    if (fw < kScopeLo) fw = kScopeLo;
    // the whistle's exact frequency takes the nearest column, so the needle is never missed
    const int jw = (int)((float)(kWave - 1) * logf(fw / kScopeLo) / logf(kScopeHi / kScopeLo) + 0.5f);
    needle_col_ = jw;
    for (int i = i0; i < i1; ++i) {
        float c = cos1_[i], s = sin1_[i], f = freq_[i];
        if (i == jw) {
            const float w = 2.0f * kPi * fw / fs;
            c = cosf(w); s = sinf(w);
            f = fw;
        }
        const float src = f > f0 ? f0 / f : 1.0f;
        const float m = tract_mag(c, s) * src;
        mags_[i] = m;
        if (m > peak_) peak_ = m;
    }
}

void ThroatEngine::publish_scope(float f0, float sub2, float sub3, float sub4, float growl) {
    const float fs = rate_;
    const float inv_lr = 1.0f / logf(kScopeHi / kScopeLo);
    const float log2_lo = fast_log2(kScopeLo);
    const float k_x = inv_lr * 0.69314718f;   // x = (log2 f - log2 lo) * ln2 / ln(hi/lo)

    // harmonics 1..32, by rotation (no trig per harmonic)
    float lad[kLadder];
    const float w0 = 2.0f * kPi * f0 / fs;
    const float c0 = cosf(w0), s0 = sinf(w0);
    float hc = 1.0f, hs = 0.0f;
    float peak = peak_;
    for (int h = 1; h <= kLadder; ++h) {
        const float nc = hc * c0 - hs * s0, ns = hs * c0 + hc * s0;
        hc = nc; hs = ns;
        const float f = (float)h * f0;
        if (f >= 0.45f * fs || f > kScopeHi * 1.5f) { lad[h - 1] = 0.0f; continue; }
        const float m = tract_mag(hc, hs) / (float)h;
        lad[h - 1] = m;
        if (m > peak) peak = m;
    }

    const float lp = fast_log2(peak);
    const float kdb = 6.0206f;   // dB per octave of amplitude
    for (int i = 0; i < kWave; ++i) {
        const float db = kdb * (fast_log2(mags_[i]) - lp);
        sd_.wave[i] = clampf(db * 0.05f + 1.0f, -1.0f, 1.0f);
    }
    sd_.nwave = kWave;

    int np = 0;
    const float floor_db = -40.0f;
    for (int h = 1; h <= kLadder; ++h) {
        const float f = (float)h * f0;
        if (f < kScopeLo || f > kScopeHi || lad[h - 1] <= 0.0f) continue;
        const float db = kdb * (fast_log2(lad[h - 1]) - lp);
        if (db < floor_db) continue;
        sd_.pts[2 * np] = clamp01((fast_log2(f) - log2_lo) * k_x);
        sd_.pts[2 * np + 1] = clamp01((db - floor_db) / -floor_db);
        ++np;
    }
    // sub-harmonic dots: the halves (period 2), the thirds (period 3) and the
    // quarters (period 4), as strong as the measured period-2 / -3 / -4 part of
    // the cycle amplitudes
    if (growl > 0.15f) {
        static const float kOff[5] = {0.5f, 1.0f / 3.0f, 2.0f / 3.0f, 0.25f, 0.75f};
        for (int pass = 0; pass < 5; ++pass) {
            const float off = kOff[pass];
            const float lvl = pass == 0 ? sub2 : (pass < 3 ? sub3 : sub4);
            if (lvl < (pass == 0 ? 0.05f : 0.12f)) continue;
            for (int h = 0; h < kLadder && np < 256; ++h) {
                const float f = ((float)h + off) * f0;
                if (f >= 0.45f * fs || f > kScopeHi) break;
                if (f < kScopeLo) continue;
                // the level after the tract, read off the curve that is already
                // there (it holds |T| times the source's slope); the needle's own
                // column is skipped, as no sub-harmonic sits on the whistle
                const float xf = (fast_log2(f) - log2_lo) * k_x;
                const float col = clampf(xf * (float)(kWave - 1), 0.0f, (float)(kWave - 1) - 0.001f);
                const int j = (int)col;
                float m0 = mags_[j], m1 = mags_[j + 1];
                if (j == needle_col_) m0 = m1;
                if (j + 1 == needle_col_) m1 = m0;
                const float m = (m0 + (m1 - m0) * (col - (float)j)) * lvl;
                const float db = kdb * (fast_log2(m) - lp);
                if (db < floor_db) continue;
                sd_.pts[2 * np] = clamp01(xf);
                sd_.pts[2 * np + 1] = clamp01((db - floor_db) / -floor_db);
                ++np;
            }
        }
    }
    sd_.npts = np;
    sd_.joined = false;

    // the harmonic piano roll: one column about every 0.1 s, newest on the right
    float* col = hist_ + grid_col_ * kGridH;
    for (int h = 1; h <= kGridH; ++h) {
        const float db = kdb * (fast_log2(lad[h - 1]) - lp);
        const float v = clamp01((db + 24.0f) * (1.0f / 24.0f));
        col[h - 1] = v * v * clamp01(vis_env_);
    }
    if (++scope_col_tick_ >= 3) {
        scope_col_tick_ = 0;
        grid_col_ = (grid_col_ + 1) % kGridW;
        float* nc = hist_ + grid_col_ * kGridH;
        for (int h = 0; h < kGridH; ++h) nc[h] = col[h];   // carried forward until refreshed
    }
    sd_.gw = kGridW;
    sd_.gh = kGridH;
    for (int gx = 0; gx < kGridW; ++gx) {
        const float* sc = hist_ + ((grid_col_ + 1 + gx) % kGridW) * kGridH;   // oldest on the left
        for (int gy = 0; gy < kGridH; ++gy) sd_.grid[gy * kGridW + gx] = sc[kGridH - 1 - gy];   // top row = h16
    }
    scope_.publish(sd_);
}

}  // namespace fr

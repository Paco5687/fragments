#include "audio/eng_spiral.h"

#include <math.h>
#include <string.h>

#if defined(__ARM_NEON__) || defined(__ARM_NEON)
#include <arm_neon.h>
#define SPIRAL_NEON 1
#endif

#include "audio/tables.h"

namespace fr {

namespace {

const float kTwoTo32 = 4294967296.0f;
const float kTwoTo31 = 2147483648.0f;

const float kCFix = 67.0f;         // the window's centre in circle mode (G4, 392 Hz)
const float kVMax = 12.0f;         // semitones per second at full CLIMB
const float kDead = 0.16f;         // CLIMB dead band: |2A - 1| < 0.16, the centre 16 % of the fader (A 0.42..0.58)
const float kRest = 0.15f;         // seconds CLIMB rests in the dead band before the ladder settles
const float kSettle = 0.3f;        // seconds: the glide back to a whole ladder step ...
const float kSettleMax = 6.0f;     // ... at most this many semitones per second (half of full CLIMB)
const float kGain = 0.64f;         // output level: RMS 0.45 at any setting
const float kSumFloor = 0.05f;     // floor of the summed squared weights (a lone partial peaks at kGain)
const float kPan = 0.6f;           // partials swing this far to each side as they climb
const float kSilent = 1e-5f;       // window weights below this are silence (-100 dB)
// The window's offset from the note moves at most half a spacing per 256
// samples.  A jump of the note, HELIX or STACK therefore slides the window
// (about 3 ms per spacing) while the partials stay on the note's ladder, and a
// sounding slot only ever crosses the window's edge from within half a spacing
// of it.
const float kPsiPerSample = 0.5f / 256.0f;

// sin(2 pi t) for t in [-1/4, 1/4]: odd minimax polynomial, max error 7e-7
// (the 2048-point table's is 1.2e-6).  The vector path uses it instead of
// the table, which would need a gather per lane.
const float kS1 = 6.28316404f, kS3 = -41.3371424f, kS5 = 81.3407689f, kS7 = -70.9934333f;

// picture
const float kAspect = kPadAspect;        // height / width of the TOUCH pad (engine.h): the circles stay round
const float kR = 0.72f;                  // radius scale: spiral + bump + spike stay inside the pad
const float kSpike = 0.18f;              // longest spike (before kR)
const float kGridLo = 24.0f;             // the spectrogram's rows: MIDI 24..120, 6 semitones each
const float kGridBand = 6.0f;
const int kColPictures = 4;              // pictures per spectrogram column: 32 columns = 4.3 s

// NaN maps to 0 (every comparison with NaN is false).
inline float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }
inline bool sane(float v) { return v > -1.0e4f && v < 1.0e4f; }   // also false for NaN
// true if a and b are different numbers; false if either is NaN
inline bool differs(float a, float b) { return a < b || a > b; }

// clamped smoothstep
inline float ss(float t) {
    t = clamp01(t);
    return t * t * (3.0f - 2.0f * t);
}

// Fades partials in between 21 and 41 Hz and out between 8.4 and 13.3 kHz:
// no subsonics, no aliasing.
inline float taper(float p) { return ss((p - 16.0f) * (1.0f / 12.0f)) * (1.0f - ss((p - 120.0f) * 0.125f)); }

// v wrapped into [0, n); anything non-finite becomes 0.
inline float wrap_n(float v, float n) {
    if (v >= n) v -= n;
    else if (v < 0.0f) v += n;
    if (!(v >= 0.0f && v < n)) {
        v = fmodf(v, n);
        if (v < 0.0f) v += n;
        if (!(v >= 0.0f && v < n)) v = 0.0f;   // NaN, or rounding up to n
    }
    return v;
}

// A float number of cycles as a 32-bit phase (any sign, any size).
inline uint32_t cycles_phase(float c) {
    float f = c - floorf(c);
    if (!(f >= 0.0f && f < 1.0f)) f = 0.0f;
    return (uint32_t)(int32_t)((f - 0.5f) * kTwoTo32) + 0x80000000u;
}

// log2 to about 0.01, for the picture only.
inline float fast_log2(float x) {
    if (!(x > 1e-30f)) return -100.0f;
    union { float f; uint32_t i; } u;
    u.f = x;
    const float e = (float)(int)((u.i >> 23) & 255u) - 128.0f;
    u.i = (u.i & 0x007FFFFFu) | 0x3F800000u;
    const float m = u.f;
    return e + (-0.34484843f * m + 2.02466578f) * m - 0.67487759f;
}
// The window's bump for the picture: sin^(2q) = exp(q ln sin^2), taken as
// (1 + y/32)^32 with y/32 = q ln(sin^2)/32 >= -1 (no conversions, no compares).
inline float bump(float q, float l32) {   // l32 = ln(sin^2) / 32, clamped to >= -1/7
    float b = 1.0f + q * l32;
    b *= b; b *= b; b *= b; b *= b; b *= b;
    return b;
}
inline float bump_l32(float s2) {
    const float l = fast_log2(s2) * (0.69314718f / 32.0f);
    return l > -1.0f / 7.0f ? l : -1.0f / 7.0f;
}

// The slots that sound in this block, packed into whole vectors (unused lanes
// are silent).
struct Active {
    uint32_t ph[SpiralEngine::kLanes], inc[SpiralEngine::kLanes];
    int32_t dinc[SpiralEngine::kLanes];
    float amp[SpiralEngine::kLanes], damp[SpiralEngine::kLanes];
    float samp[SpiralEngine::kLanes], dsamp[SpiralEngine::kLanes];
    int slot[SpiralEngine::kLanes];
    int n;
};

#ifdef SPIRAL_NEON
// Four slots per vector, one vector at a time over the samples; each vector's
// summed mid and side go to an interleaved scratch (one 64-bit store per
// sample), which is then split into out and side.
void partials_neon(Active& a, float* out, float* side, unsigned n, float* ms) {
    if (a.n == 0) {
        memset(out, 0, n * sizeof(float));
        memset(side, 0, n * sizeof(float));
        return;
    }
    const uint32_t kQuarter = 0x40000000u;
    const uint32x4_t quarter = vdupq_n_u32(kQuarter);
    const float32x4_t c1 = vdupq_n_f32(kS1), c3 = vdupq_n_f32(kS3), c5 = vdupq_n_f32(kS5),
                      c7 = vdupq_n_f32(kS7);
    for (unsigned i0 = 0; i0 < n; i0 += SpiralEngine::kChunk) {
        const unsigned m = n - i0 < (unsigned)SpiralEngine::kChunk ? n - i0 : (unsigned)SpiralEngine::kChunk;
        for (int g = 0; g < a.n; g += 4) {
            uint32x4_t ph = vld1q_u32(a.ph + g), inc = vld1q_u32(a.inc + g);
            const uint32x4_t dinc = vreinterpretq_u32_s32(vld1q_s32(a.dinc + g));
            float32x4_t amp = vld1q_f32(a.amp + g), samp = vld1q_f32(a.samp + g);
            const float32x4_t damp = vld1q_f32(a.damp + g), dsamp = vld1q_f32(a.dsamp + g);
            float* d = ms;
            for (unsigned i = 0; i < m; ++i, d += 2) {
                inc = vaddq_u32(inc, dinc);
                ph = vaddq_u32(ph, inc);
                // sin(2 pi ph) = sin(2 pi t), t in [-1/4, 1/4): the triangle of
                // x = ph + 1/4 (x, or ~x in its second half) minus 1/4.  (Not
                // 1/4 - |ph - 1/4|: GCC 4.9 fuses that subtract and vabs into a
                // vabd.s32, which does not wrap, and gets half of every cycle wrong.)
                const uint32x4_t x = vaddq_u32(ph, quarter);
                const uint32x4_t sg = vreinterpretq_u32_s32(vshrq_n_s32(vreinterpretq_s32_u32(x), 31));
                const float32x4_t t = vcvtq_n_f32_s32(vreinterpretq_s32_u32(vsubq_u32(veorq_u32(x, sg), quarter)), 32);
                const float32x4_t t2 = vmulq_f32(t, t);
                float32x4_t p = vmlaq_f32(c5, t2, c7);
                p = vmlaq_f32(c3, t2, p);
                p = vmlaq_f32(c1, t2, p);
                const float32x4_t s = vmulq_f32(p, t);
                amp = vaddq_f32(amp, damp);
                samp = vaddq_f32(samp, dsamp);
                const float32x4_t mo = vmulq_f32(amp, s), so = vmulq_f32(samp, s);
                float32x2_t r = vpadd_f32(vpadd_f32(vget_low_f32(mo), vget_high_f32(mo)),
                                          vpadd_f32(vget_low_f32(so), vget_high_f32(so)));
                if (g > 0) r = vadd_f32(r, vld1_f32(d));
                vst1_f32(d, r);
            }
            vst1q_u32(a.ph + g, ph);
            vst1q_u32(a.inc + g, inc);
            vst1q_f32(a.amp + g, amp);
            vst1q_f32(a.samp + g, samp);
        }
        unsigned i = 0;
        for (; i + 4 <= m; i += 4) {
            const float32x4x2_t v = vld2q_f32(ms + 2 * i);
            vst1q_f32(out + i0 + i, v.val[0]);
            vst1q_f32(side + i0 + i, v.val[1]);
        }
        for (; i < m; ++i) {
            out[i0 + i] = ms[2 * i];
            side[i0 + i] = ms[2 * i + 1];
        }
    }
}
#else
// One slot at a time over the samples, with the shared sine table.
void partials_scalar(Active& a, float* out, float* side, unsigned n) {
    memset(out, 0, n * sizeof(float));
    memset(side, 0, n * sizeof(float));
    for (int j = 0; j < a.n; ++j) {
        uint32_t ph = a.ph[j], inc = a.inc[j];
        const uint32_t di = (uint32_t)a.dinc[j];
        float am = a.amp[j], sa = a.samp[j];
        const float da = a.damp[j], ds = a.dsamp[j];
        for (unsigned i = 0; i < n; ++i) {
            inc += di;
            ph += inc;
            const float v = sine_lookup(ph);
            am += da;
            sa += ds;
            out[i] += am * v;
            side[i] += sa * v;
        }
        a.ph[j] = ph;
    }
}
#endif

// The pitch spiral: chroma is the angle (the played note at 12 o'clock),
// height the radius (only as far as HELIX opens it), plus a bump where the
// window lets partials sound.
struct SpiralGeom {
    float P, Cc, S, q, lo, helix, n;
};
inline void spiral_at(const SpiralGeom& g, float p, float* r, float* c, float* s) {
    const float x = (p - g.lo) / g.S;
    float wv = 0.0f;
    if (x > 0.0f && x < g.n) {
        const float s1 = sine_lookup((uint32_t)(x * (kTwoTo31 / g.n)));
        wv = bump(g.q, bump_l32(s1 * s1)) * taper(p);
    }
    *r = kR * (0.30f + g.helix * (p - g.Cc) + 0.07f * wv);
    const uint32_t ph = cycles_phase((p - g.P) * (1.0f / 12.0f) + 0.25f);
    *c = sine_lookup(ph + 0x40000000u);
    *s = sine_lookup(ph);
}

}  // namespace

SpiralEngine::SpiralEngine()
    : rate_(44100.0f), phi_(0.0f), psi_(0.0f), u_(0.0f), rest_(0), primed_(false), last_p1_(0.0f),
      last_a1_(0.0f), last_b1_(0.0f), last_c1_(0.0f), vis_env_(0.0f), scope_count_(0), grid_col_(0),
      grid_tick_(0) {
    for (int k = 0; k < kSlots; ++k) {
        ph_[k] = (uint32_t)k * 0x9E3779B9u;
        inc_[k] = 0;
        amp_[k] = samp_[k] = 0.0f;
        x_prev_[k] = 0.0f;
        slot_p_[k] = 0.0f;
    }
    memset(ms_, 0, sizeof(ms_));
    memset(hist_, 0, sizeof(hist_));
    memset(&sd_, 0, sizeof(sd_));
    // the window along the drawn spiral: point j sits at x = N j / (kSpiralPts - 1)
    for (int j = 0; j < kSpiralPts; ++j) {
        const double s = sin(M_PI * (double)j / (double)(kSpiralPts - 1));
        const double l32 = s > 1e-9 ? log(s * s) / 32.0 : -1.0;
        spiral_l32_[j] = l32 > -1.0 / 7.0 ? (float)l32 : (float)(-1.0 / 7.0);   // at most q = 7: >= 0
    }
}

bool SpiralEngine::init(float rate, unsigned /*max_frames*/) {
    init_tables();   // idempotent; the window, the pan and the picture use the shared sine table
    reset(rate);
    return true;
}

// The climb phase phi_ is kept: the synth calls reset() on every wake from
// sleep, which with the effects off is between staccato notes, and a climb
// held across them must carry on.  With CLIMB centred the first block snaps
// it to the nearest whole step (silently: every slot starts at amplitude 0).
void SpiralEngine::reset(float rate) {
    rate_ = rate > 1000.0f ? rate : 44100.0f;
    for (int k = 0; k < kSlots; ++k) {
        ph_[k] = (uint32_t)k * 0x9E3779B9u;   // decorrelated start phases (crest factor about 3.3)
        amp_[k] = samp_[k] = 0.0f;
    }
    phi_ = wrap_n(phi_, (float)kSlots);
    rest_ = 0;
    primed_ = false;
    vis_env_ = 0.0f;
}

void SpiralEngine::render(float* out, float* side, unsigned n, const EngineBlock& b) {
    if (n == 0) return;
    // A note from silence.  The synth snaps pitch and macros to their targets
    // (so this block's start values differ from the last block's end values)
    // only while its envelope is below -80 dB, but it resets the engine only
    // once it has gone to sleep, which with the effects on is 1.6 s (8 s)
    // later.  Start such a note as after reset(): no glide in from where the
    // last note ended, and in key if CLIMB is centred.  The amplitudes cut here
    // are 80 dB down.  Legato notes and re-strikes in a release tail have
    // continuous start values and keep their glide.  (NaN never counts as a
    // change, so a corrupt control cannot chop the sound every block.)
    if (primed_ && (differs(b.pitch0, last_p1_) || differs(b.a0, last_a1_) || differs(b.b0, last_b1_) ||
                    differs(b.c0, last_c1_))) {
        for (int k = 0; k < kSlots; ++k) amp_[k] = samp_[k] = 0.0f;
        primed_ = false;
    }
    last_p1_ = b.pitch1;
    last_a1_ = b.a1;
    last_b1_ = b.b1;
    last_c1_ = b.c1;
    const float fs = rate_;
    const float N = (float)kSlots;
    const float A = clamp01(b.a1), B = clamp01(b.b1), C = clamp01(b.c1);
    float P = b.pitch1;
    if (!(P >= 0.0f)) P = P < 0.0f ? 0.0f : 60.0f;   // NaN -> middle C
    if (P > 127.0f) P = 127.0f;

    // ---- STACK: 12 .. 3 semitones, soft detents on every integer -----------
    const float m = 9.0f * B;
    int si = (int)m;
    if (si > 8) si = 8;
    const float S = 12.0f - ((float)si + ss((m - (float)si - 0.3f) * 2.5f));

    // ---- CLIMB: endless in either direction, or back into key ---------------
    // In the dead band the ladder waits until CLIMB has rested there for
    // kRest (so a finger passing through the centre does not yank it), then
    // glides to the nearest whole step: tau kSettle, never faster than
    // kSettleMax.  A note from silence with CLIMB centred starts there at once.
    const float cx = 2.0f * A - 1.0f, ax = fabsf(cx);
    const unsigned rest_samples = (unsigned)(kRest * fs);
    if (ax < kDead) {
        const float home = floorf(phi_ + 0.5f);
        if (!primed_) {
            phi_ = home;
            rest_ = rest_samples;
        } else {
            if (rest_ < rest_samples) rest_ += n;
            if (rest_ >= rest_samples) {
                float d = (home - phi_) * (1.0f - expf(-(float)n / (kSettle * fs)));
                const float cap = kSettleMax * (float)n / (fs * S);   // spacings this block
                d = d > cap ? cap : (d < -cap ? -cap : d);
                phi_ += d;
                if (fabsf(home - phi_) < 1e-5f) phi_ = home;
            }
        }
    } else {
        rest_ = 0;
        const float u = (ax - kDead) * (1.0f / (1.0f - kDead));
        const float v = kVMax * u * u * (float)n / (fs * S);   // spacings this block
        phi_ += cx > 0.0f ? v : -v;
    }
    // wrapped by the number of slots, never by 1: that would relabel every slot at once
    phi_ = wrap_n(phi_, N);

    // ---- HELIX: the window's centre and width -------------------------------
    const float Cc = (1.0f - C) * kCFix + C * P;
    const float q = 1.0f + 6.0f * C;

    // ---- the window's offset from the note, rate-limited ----------------------
    // u_ is the note's distance from the window's centre, in spacings.  Slot k
    // sits at x = (k + psi) mod N in the window, psi = phi + u_ + N/2, and at
    // pitch P - S*(u_ + N/2) + S*x = P + S*(integer + phi): the partials are
    // always on the note's ladder.  When the note, HELIX or STACK jumps, it is
    // the window (centre P - S*u_) that lags behind Cc while u_ catches up.
    const float u_t = (P - Cc) / S;
    if (!primed_) {
        u_ = u_t;
    } else {
        float d = u_t - u_;
        const float lim = kPsiPerSample * (float)n;
        d = d > lim ? lim : (d < -lim ? -lim : d);
        u_ += d;
    }
    psi_ = wrap_n(phi_ + u_ + 0.5f * N, N);
    const float Cw = P - S * u_;   // the window's actual centre

    // ---- the slots' targets ----------------------------------------------------
    const float base = Cw - 0.5f * N * S;
    const float inc_scale = kTwoTo32 / fs, hz_max = 0.45f * fs;
    float w[kSlots], xs[kSlots], pan[kSlots];
    uint32_t inc_t[kSlots];
    float sum2 = 0.0f;
    for (int k = 0; k < kSlots; ++k) {
        float x = (float)k + psi_;
        if (x >= N) x -= N;
        xs[k] = x;
        const float p = base + S * x;
        slot_p_[k] = p;
        // sin(pi x / N) and sin(2 pi x / N) from the table
        const uint32_t half = (uint32_t)(x * (kTwoTo31 / N));   // x / N of half a cycle
        const float s1 = sine_lookup(half);
        const float s2 = s1 * s1;
        float wk = s2 > 1e-12f ? powf(s2, q) * taper(p) : 0.0f;
        if (wk < kSilent) wk = 0.0f;
        w[k] = wk;
        sum2 += wk * wk;
        pan[k] = kPan * sine_lookup(half * 2u);
        const float pc = p < -60.0f ? -60.0f : (p > 140.0f ? 140.0f : p);
        float hz = 440.0f * exp2f((pc - 69.0f) * (1.0f / 12.0f));
        if (hz > hz_max) hz = hz_max;
        inc_t[k] = (uint32_t)(hz * inc_scale);
    }
    // The Hann window alone is constant-power (the sum of sin^4 over the
    // slots is 3N/8 for any offset); the gain also absorbs the taper and the
    // narrower HELIX windows.
    const float g = kGain / sqrtf(sum2 > kSumFloor ? sum2 : kSumFloor);

    // ---- ramps, with the wrap rule ---------------------------------------------
    // A slot that crosses the window's edge while it sounds fades to exactly
    // zero at its old frequency in this block; its frequency jumps only at the
    // start of a block in which its amplitude is exactly zero.  (The design's
    // "pending" flag is that zero.)  A slot that fades to silence for any other
    // reason keeps its frequency too, so it never chirps on its way out.
    const float inv_n = 1.0f / (float)n;
    Active act;
    memset(&act, 0, sizeof(act));
    for (int k = 0; k < kSlots; ++k) {
        const float a0 = amp_[k], s0 = samp_[k];
        float a1 = g * w[k], s1 = a1 * pan[k];
        uint32_t i0 = inc_[k], i1 = inc_t[k];
        if (!primed_ || a0 == 0.0f) {
            i0 = i1;                                       // jump at zero amplitude
        } else if (fabsf(xs[k] - x_prev_[k]) > 0.5f * N) {
            i1 = i0;                                       // crossed the edge: fade out where it is
            a1 = s1 = 0.0f;
        } else if (a1 == 0.0f) {
            i1 = i0;                                       // fading to silence: no chirp on the way out
        }
        x_prev_[k] = xs[k];
        const int32_t di = (int32_t)(i1 - i0) / (int32_t)n;
        if (a0 == 0.0f && a1 == 0.0f) {
            ph_[k] += i0 * n;                              // silent: just keep the phase turning
            inc_[k] = i0;
            amp_[k] = samp_[k] = 0.0f;
            continue;
        }
        const int j = act.n++;
        act.slot[j] = k;
        act.ph[j] = ph_[k];
        act.inc[j] = i0;
        act.dinc[j] = di;
        act.amp[j] = a0;
        act.damp[j] = (a1 - a0) * inv_n;
        act.samp[j] = s0;
        act.dsamp[j] = (s1 - s0) * inv_n;
        inc_[k] = i0 + (uint32_t)di * n;
        amp_[k] = a1;
        samp_[k] = s1;
    }

    // ---- the partials ----------------------------------------------------------
#ifdef SPIRAL_NEON
    partials_neon(act, out, side, n, ms_);
#else
    partials_scalar(act, out, side, n);
#endif
    for (int j = 0; j < act.n; ++j) ph_[act.slot[j]] = act.ph[j];
    primed_ = true;

    // ---- guards ------------------------------------------------------------------
    bool ok = sane(phi_) && sane(psi_) && sane(u_);
    for (int k = 0; k < kSlots; ++k) ok = ok && sane(amp_[k]) && sane(samp_[k]) && sane(x_prev_[k]);
    if (!ok) {
        phi_ = psi_ = u_ = 0.0f;
        for (int k = 0; k < kSlots; ++k) amp_[k] = samp_[k] = x_prev_[k] = 0.0f;
        primed_ = false;
    }

    // ---- picture -------------------------------------------------------------------
    const float target = b.gate ? 1.0f : 0.0f;
    vis_env_ += (target - vis_env_) * (1.0f - expf(-(float)n / ((b.gate ? 0.01f : 0.25f) * fs)));
    scope_count_ += n;
    const unsigned period = (unsigned)(fs / 30.0f);
    if (scope_count_ >= period) {
        scope_count_ -= period;
        if (scope_count_ >= period) scope_count_ = 0;
        publish_scope(P, Cw, S, C, q);
    }
}

// The barber pole (a scrolling spectrogram of the slots) and the pitch spiral
// (chroma as the angle, height as the radius) with a spike per sounding slot.
// Cc is the window's actual centre (it lags its target after a jump).
void SpiralEngine::publish_scope(float P, float Cc, float S, float h, float q) {
    const float N = (float)kSlots;
    float amax = 0.0f;
    for (int k = 0; k < kSlots; ++k) amax = amp_[k] > amax ? amp_[k] : amax;
    const float env = clamp01(vis_env_);
    const float inv = amax > 1e-9f ? 1.0f / amax : 0.0f;

    // ---- spectrogram: the newest column (on the right) is live ----
    // Each slot lights its 6-semitone row, split between the two nearest row
    // centres; sqrt keeps the partials fading in and out at the window's
    // edges visible.
    float* col = hist_ + grid_col_ * kGridH;
    for (int r = 0; r < kGridH; ++r) col[r] = 0.0f;
    for (int k = 0; k < kSlots; ++k) {
        const float a = amp_[k] * inv;
        if (!(a > 0.0f)) continue;
        const float v = sqrtf(a) * env;
        const float rf = (slot_p_[k] - kGridLo - 0.5f * kGridBand) * (1.0f / kGridBand);
        if (!(rf > -1.0f && rf < (float)kGridH)) continue;
        const int r0 = rf < 0.0f ? -1 : (int)rf;
        const float f = rf - (float)r0;
        if (r0 >= 0) col[r0] += v * (1.0f - f);
        if (r0 + 1 < kGridH) col[r0 + 1] += v * f;
    }
    for (int r = 0; r < kGridH; ++r) col[r] = col[r] < 1.0f ? col[r] : 1.0f;
    sd_.gw = kGridW;
    sd_.gh = kGridH;
    for (int gx = 0; gx < kGridW; ++gx) {
        const float* c = hist_ + ((grid_col_ + 1 + gx) % kGridW) * kGridH;   // oldest on the left
        for (int gy = 0; gy < kGridH; ++gy) sd_.grid[gy * kGridW + gx] = c[kGridH - 1 - gy];   // top row first
    }
    if (++grid_tick_ >= kColPictures) {
        grid_tick_ = 0;
        grid_col_ = (grid_col_ + 1) % kGridW;
    }

    // ---- the spiral, a joined path ----
    // Every coordinate stays inside 0..1 by construction: the radius is at
    // most kR * (0.30 + 0.12 + 0.07 + kSpike) = 0.48.
    const float half = 0.5f * N * S, lo = Cc - half;
    const float step = 2.0f * half / (float)(kSpiralPts - 1);
    SpiralGeom geo;
    geo.P = P; geo.Cc = Cc; geo.S = S; geo.q = q; geo.lo = lo; geo.helix = 0.12f * h / half; geo.n = N;
    // the sounding slots in order of pitch, each with the spiral point just
    // below it.  The loop below tests only integers: on the A8 every float
    // compare that feeds a branch stalls the pipeline.
    int ord[kSlots], at[kSlots];
    int na = 0;
    for (int k = 0; k < kSlots; ++k) {
        if (!(amp_[k] > 0.0f)) continue;
        int j = na++;
        while (j > 0 && slot_p_[ord[j - 1]] > slot_p_[k]) {
            ord[j] = ord[j - 1];
            at[j] = at[j - 1];
            --j;
        }
        ord[j] = k;
        const float fj = (slot_p_[k] - lo) / step;
        at[j] = fj > 0.0f ? (fj < (float)(kSpiralPts - 1) ? (int)fj : kSpiralPts - 1) : 0;
    }
    // the taper is 1 from MIDI 28 to 120: only the points outside need it
    const float f_lo = (28.0f - lo) / step, f_hi = (120.0f - lo) / step;
    const int j_lo = f_lo > 0.0f ? (f_lo < (float)kSpiralPts ? (int)f_lo + 1 : kSpiralPts) : 0;
    const int j_hi = f_hi >= 0.0f ? (f_hi < (float)kSpiralPts ? (int)f_hi : kSpiralPts - 1) : -1;
    // the angle advances by the same step from point to point: rotate
    const uint32_t ph0 = cycles_phase((lo - P) * (1.0f / 12.0f) + 0.25f);
    const uint32_t dph = cycles_phase(step * (1.0f / 12.0f));
    float c = sine_lookup(ph0 + 0x40000000u), s = sine_lookup(ph0);
    const float dc = sine_lookup(dph + 0x40000000u), ds = sine_lookup(dph);
    const float r0 = kR * (0.30f - geo.helix * half), dr = kR * geo.helix * step, rb = kR * 0.07f;
    float* pts = sd_.pts;
    int np = 0, next = 0;
    for (int j = 0; j < kSpiralPts; ++j) {
        float wv = bump(q, spiral_l32_[j]);
        if (j < j_lo || j > j_hi) wv *= taper(lo + step * (float)j);
        const float r = r0 + dr * (float)j + rb * wv;
        pts[2 * np] = 0.5f + kAspect * r * c;
        pts[2 * np + 1] = 0.5f + r * s;
        ++np;
        const float nc = c * dc - s * ds;
        s = s * dc + c * ds;
        c = nc;
        // the spikes of the slots between this point and the next: out and back
        while (next < na && at[next] == j) {
            const int k = ord[next++];
            float rk, ck, sk;
            spiral_at(geo, slot_p_[k], &rk, &ck, &sk);
            // the spike's length in dB over 40 dB: quiet partials still draw the chord's shape
            const float len = clamp01(1.0f + 0.150515f * fast_log2(amp_[k] * inv)) * env;
            const float rt = rk + kR * kSpike * len;
            const float bx = 0.5f + kAspect * rk * ck, by = 0.5f + rk * sk;
            pts[2 * np] = bx;
            pts[2 * np + 1] = by;
            pts[2 * np + 2] = 0.5f + kAspect * rt * ck;
            pts[2 * np + 3] = 0.5f + rt * sk;
            pts[2 * np + 4] = bx;
            pts[2 * np + 5] = by;
            np += 3;
        }
    }
    sd_.npts = np;
    sd_.joined = true;
    sd_.nwave = 0;
    scope_.publish(sd_);
}

}  // namespace fr

#include "audio/engines.h"

#include <math.h>

#include "audio/tables.h"

namespace fr {

static inline float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
static const float kTwoTo32 = 4294967296.0f;
// Largest phase increment we allow after scaling (keeps float -> uint32 defined).
static inline uint32_t scale_inc(uint32_t inc, float factor) {
    float v = (float)inc * factor;
    if (v > 2.0e9f) v = 2.0e9f;
    if (v < 0.0f) v = 0.0f;
    return (uint32_t)v;
}

// ---------------------------------------------------------------------------
// PURE
// ---------------------------------------------------------------------------

PureEngine::PureEngine() : phase_(0), lfo_(0), lfo_inc_(0), vib_(0.0f) {}

void PureEngine::reset(float rate) {
    phase_ = 0;
    lfo_ = 0;
    vib_ = 0.0f;
    lfo_inc_ = (uint32_t)(5.2f * kTwoTo32 / rate);
}

void PureEngine::render(float* out, float* /*side*/, unsigned n, const EngineBlock& b) {
    // Vibrato is evaluated once per block and ramped: smooth enough for 5 Hz.
    lfo_ += lfo_inc_ * n;
    const float vib1 = sine_lookup(lfo_) * b.c1 * b.c1 * 0.014f;   // up to about +/-24 cents
    uint32_t inc = scale_inc(b.inc0, 1.0f + vib_);
    const uint32_t inc_end = scale_inc(b.inc1, 1.0f + vib1);
    vib_ = vib1;
    const int32_t dinc = (int32_t)(inc_end - inc) / (int32_t)n;

    const float inv_n = 1.0f / (float)n;
    // SHAPE drives the sine into a soft clipper; comp keeps the peak at 1.
    float gain = 1.0f + 7.0f * b.a0 * b.a0;
    const float gain_end = 1.0f + 7.0f * b.a1 * b.a1;
    float comp = 1.0f / soft_clip(gain);
    const float dgain = (gain_end - gain) * inv_n;
    const float dcomp = (1.0f / soft_clip(gain_end) - comp) * inv_n;
    float harm = b.b0;
    const float dharm = (b.b1 - b.b0) * inv_n;

    uint32_t phase = phase_;
    for (unsigned i = 0; i < n; ++i) {
        inc += (uint32_t)dinc;
        phase += inc;
        gain += dgain;
        comp += dcomp;
        harm += dharm;
        float v = soft_clip(sine_lookup(phase) * gain) * comp;
        // Harmonics come in one after the other: the octave first, then the twelfth.
        const float h2 = harm * 0.5f;
        const float h3 = harm * harm * 0.35f;
        v += h2 * sine_lookup(phase * 2u) + h3 * sine_lookup(phase * 3u);
        out[i] = v * (1.0f / (1.0f + 0.6f * (h2 + h3)));
    }
    phase_ = phase;
}

// ---------------------------------------------------------------------------
// GLASS
// ---------------------------------------------------------------------------

GlassEngine::GlassEngine()
    : rate_(44100.0f), phase_(0), phase2_(0), mod_phase_(0), strike_(0.0f), index_(0.0f),
      mix2_(0.0f), ratio_(2.0f), detune_(1.0f) {}

void GlassEngine::reset(float rate) {
    rate_ = rate;
    phase_ = phase2_ = mod_phase_ = 0;
    strike_ = 0.0f;
    index_ = 0.0f;
    mix2_ = 0.0f;
}

void GlassEngine::render(float* out, float* /*side*/, unsigned n, const EngineBlock& b) {
    // Modulator ratios from pure (1, 2) to bell-like (2.76, 5.41) and beyond;
    // RATIO slides smoothly through them.
    static const float kRatios[8] = {1.0f, 1.5f, 2.0f, 2.76f, 3.5f, 4.24f, 5.41f, 7.13f};
    const float pos = clamp01(b.a1) * 6.999f;
    const int ri = (int)pos;
    const float ratio = kRatios[ri] + (kRatios[ri + 1] - kRatios[ri]) * (pos - (float)ri);

    if (b.trigger) strike_ = 1.0f;
    const float block_s = (float)n / rate_;
    strike_ *= expf(-block_s / 0.55f);       // the bright "ping" fades in about half a second

    // Index in radians, kept under 3 so the phase offset fits in 31 bits.
    const float index_end = clamp01(b.b1) * (0.25f + 2.7f * strike_);
    const float mix2_end = clamp01(b.c1 * 2.0f);
    const float inv_n = 1.0f / (float)n;
    float index = index_, mix2 = mix2_;
    const float dindex = (index_end - index_) * inv_n;
    const float dmix2 = (mix2_end - mix2_) * inv_n;
    const float rad_to_phase = kTwoTo32 / (2.0f * (float)M_PI);

    // All three oscillators get their own ramped increment, computed once per
    // block: no float <-> integer conversions of the pitch inside the loop.
    const float detune = 1.0f + 0.0035f * clamp01(b.c1);
    uint32_t inc = b.inc0, inc2 = scale_inc(b.inc0, detune_), minc = scale_inc(b.inc0, ratio_);
    const int32_t dinc = (int32_t)(b.inc1 - b.inc0) / (int32_t)n;
    const int32_t dinc2 = (int32_t)(scale_inc(b.inc1, detune) - inc2) / (int32_t)n;
    const int32_t dminc = (int32_t)(scale_inc(b.inc1, ratio) - minc) / (int32_t)n;
    detune_ = detune;
    ratio_ = ratio;
    uint32_t phase = phase_, phase2 = phase2_, mod_phase = mod_phase_;
    for (unsigned i = 0; i < n; ++i) {
        inc += (uint32_t)dinc;
        inc2 += (uint32_t)dinc2;
        minc += (uint32_t)dminc;
        index += dindex;
        mix2 += dmix2;
        phase += inc;
        phase2 += inc2;
        mod_phase += minc;
        const uint32_t offset = (uint32_t)(int32_t)(sine_lookup(mod_phase) * index * rad_to_phase);
        const float s1 = sine_lookup(phase + offset);
        const float s2 = sine_lookup(phase2 + offset);
        out[i] = (s1 + mix2 * s2) * (1.0f / (1.0f + mix2));
    }
    phase_ = phase;
    phase2_ = phase2;
    mod_phase_ = mod_phase;
    index_ = index_end;
    mix2_ = mix2_end;
}

// ---------------------------------------------------------------------------
// DRIFT
// ---------------------------------------------------------------------------

// Polynomial band-limited step: removes most of the aliasing of a naive saw.
static inline float poly_blep(float t, float dt) {
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt) {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

DriftEngine::DriftEngine() : rate_(44100.0f), lp_(0.0f), lp_k_(1.0f) {
    for (int i = 0; i < 3; ++i) { t_[i] = 0.0f; ratio_[i] = 1.0f; wander_[i] = target_[i] = 0.0f; hold_[i] = 0; }
}

void DriftEngine::reset(float rate) {
    rate_ = rate;
    static const float start[3] = {0.0f, 0.37f, 0.71f};
    for (int i = 0; i < 3; ++i) { t_[i] = start[i]; ratio_[i] = 1.0f; }
    lp_ = 0.0f;
    lp_k_ = 1.0f;
}

void DriftEngine::render(float* out, float* /*side*/, unsigned n, const EngineBlock& b) {
    const float block_s = (float)n / rate_;
    const float inv_n = 1.0f / (float)n;
    const float dt0 = (float)b.inc0 * (1.0f / kTwoTo32), dt1 = (float)b.inc1 * (1.0f / kTwoTo32);

    // Each oscillator drifts towards a random target that changes every second or so.
    static const float kSpread[3] = {-1.0f, 0.09f, 1.0f};
    const float detune = b.a1 * b.a1 * 0.014f;          // up to about +/-24 cents
    const float depth = b.c1 * 0.007f;                  // wander of up to about +/-12 cents
    const float follow = 1.0f - expf(-block_s / 0.45f);
    float dt[3], ddt[3];
    for (int i = 0; i < 3; ++i) {
        // counted in samples: the sequencer renders pieces of any size
        hold_[i] -= (int)n;
        if (hold_[i] <= 0) {
            target_[i] = rng_.bipolar();
            hold_[i] = (int)((0.4f + 1.2f * (0.5f + 0.5f * rng_.bipolar())) * rate_);
        }
        wander_[i] += (target_[i] - wander_[i]) * follow;
        const float ratio_end = 1.0f + detune * kSpread[i] + depth * wander_[i];
        dt[i] = dt0 * ratio_[i];
        ddt[i] = (dt1 * ratio_end - dt[i]) * inv_n;
        ratio_[i] = ratio_end;
    }

    // COLOUR: a one-pole low-pass that tracks the note, from just above the
    // fundamental to wide open.
    float fc = dt1 * rate_ * (1.2f + b.b1 * b.b1 * 40.0f);
    if (fc > rate_ * 0.4f) fc = rate_ * 0.4f;
    const float k_end = 1.0f - expf(-2.0f * (float)M_PI * fc / rate_);
    float k = lp_k_;
    const float dk = (k_end - lp_k_) * inv_n;
    // dark settings lose level in the filter: make it up
    const float makeup = 0.55f * (1.0f + 1.4f * (1.0f - b.b1) * (1.0f - b.b1));

    float t0 = t_[0], t1 = t_[1], t2 = t_[2];
    float d0 = dt[0], d1 = dt[1], d2 = dt[2];
    float lp = lp_;
    for (unsigned i = 0; i < n; ++i) {
        d0 += ddt[0]; d1 += ddt[1]; d2 += ddt[2];
        t0 += d0; if (t0 >= 1.0f) t0 -= 1.0f;
        t1 += d1; if (t1 >= 1.0f) t1 -= 1.0f;
        t2 += d2; if (t2 >= 1.0f) t2 -= 1.0f;
        const float sum = (2.0f * t0 - 1.0f - poly_blep(t0, d0)) +
                          (2.0f * t1 - 1.0f - poly_blep(t1, d1)) +
                          (2.0f * t2 - 1.0f - poly_blep(t2, d2));
        k += dk;
        lp += (sum - lp) * k;
        out[i] = lp * makeup;
    }
    t_[0] = t0; t_[1] = t1; t_[2] = t2;
    lp_ = lp;
    lp_k_ = k_end;
}

// ---------------------------------------------------------------------------
// DUST
// ---------------------------------------------------------------------------

DustEngine::DustEngine()
    : rate_(44100.0f), t_(0.0f), pitch_mod_(1.0f), wow_(0.0f), jitter_(0.0f), wow_phase_(0),
      bp_low_(0.0f), bp_band_(0.0f), hold_acc_(1.0f), held_(0.0f) {}

void DustEngine::reset(float rate) {
    rate_ = rate;
    t_ = 0.0f;
    pitch_mod_ = 1.0f;
    bp_low_ = bp_band_ = 0.0f;
    hold_acc_ = 1.0f;
    held_ = 0.0f;
}

void DustEngine::render(float* out, float* /*side*/, unsigned n, const EngineBlock& b) {
    const float inv_n = 1.0f / (float)n;

    // FLUTTER: slow "wow" plus faster random wobble, like a tired tape transport.
    wow_phase_ += (uint32_t)(0.8f * kTwoTo32 / rate_) * n;
    jitter_ += (rng_.bipolar() - jitter_) * 0.25f;
    const float flutter = b.c1 * b.c1;
    const float mod_end = 1.0f + flutter * (0.025f * sine_lookup(wow_phase_) + 0.02f * jitter_);
    float dt = (float)b.inc0 * (1.0f / kTwoTo32) * pitch_mod_;
    const float dt_end = (float)b.inc1 * (1.0f / kTwoTo32) * mod_end;
    const float ddt = (dt_end - dt) * inv_n;
    pitch_mod_ = mod_end;

    // NOISE: white noise through a narrow band-pass at the note, so it still has pitch.
    float fc = dt_end * rate_;
    if (fc > 5000.0f) fc = 5000.0f;
    const float f = 2.0f * sinf((float)M_PI * fc / rate_);
    const float q = 0.06f;                          // 1/Q: quite resonant
    const float noise_mix = clamp01(b.b1), tone_mix = 1.0f - noise_mix;
    // a narrow filter passes less noise at low notes: even the level out
    float noise_gain = 1.7f * sqrtf(300.0f / (fc < 80.0f ? 80.0f : fc));
    if (noise_gain > 3.0f) noise_gain = 3.0f;

    // GRIT: hold samples (rate reduction) and round them to fewer levels.
    const float grit = clamp01(b.a1);
    const bool crush = grit > 0.01f;
    const float step = crush ? powf(0.035f, grit) : 1.0f;        // 44.1 kHz down to ~1.5 kHz
    const float levels = powf(2.0f, 15.0f - 11.5f * grit);       // 16 bits down to ~4.5

    float t = t_, low = bp_low_, band = bp_band_;
    float acc = hold_acc_, held = held_;
    for (unsigned i = 0; i < n; ++i) {
        dt += ddt;
        t += dt;
        if (t >= 1.0f) t -= 1.0f;
        // deliberately naive sawtooth: the aliasing is part of the sound
        const float tone = 2.0f * t - 1.0f;

        const float noise = rng_.bipolar();
        low += f * band;
        const float high = noise - low - q * band;
        band += f * high;

        const float x = tone_mix * tone + noise_mix * band * noise_gain;
        if (crush) {
            acc += step;
            if (acc >= 1.0f) {
                acc -= 1.0f;
                held = floorf(x * levels + 0.5f) / levels;
            }
            out[i] = held;
        } else {
            out[i] = x;
        }
    }
    t_ = t;
    bp_low_ = low;
    bp_band_ = band;
    hold_acc_ = acc;
    held_ = held;
}

}  // namespace fr

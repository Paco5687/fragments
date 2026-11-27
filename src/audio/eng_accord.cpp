#include "audio/eng_accord.h"

#include <math.h>

#include "audio/tables.h"

namespace fr {

namespace {

const float kTwoPi = 6.28318531f;
const float kTwoTo31 = 2147483648.0f;
const float kInv2To32 = 1.0f / 4294967296.0f;
const float kOutGain = 1.0f;             // tuned in the lab
const float kAspect = kPadAspect;        // the TOUCH pad is wider than it is tall (engine.h)
// Phase noise added to each map step, in cycles.  Integer phases are exact, so
// without it an unstable orbit (the fifth's {0, 1/2} beyond K = 1.41, for
// example) would be held forever from a symmetric start; with it the partner
// leaves such orbits within a few dozen cycles, as a physical oscillator does.
const float kJitter = 1.0e-5f;

// NaN-safe clamp to 0..1
inline float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }
inline bool differs(float x, float y) { return x < y || x > y; }   // never true for NaN
inline float clampf(float v, float lo, float hi) { return v > lo ? (v < hi ? v : hi) : lo; }

inline uint32_t scale_inc(uint32_t inc, float factor) {
    float v = (float)inc * factor;
    if (v > 2.0e9f) v = 2.0e9f;
    if (!(v > 0.0f)) v = 0.0f;
    return (uint32_t)v;
}

// PULL -> coupling K: a concave run to the complete staircase (K = 1 at 0.6),
// so that snapping starts early (the tongues of q >= 3 grow like K^q), then a
// steepening run into the chaotic zone (K = 3.5 at 1).
inline float pull(float B) {
    if (B <= 0.6f) {
        const float u = B * (1.0f / 0.6f);
        return u * (2.0f - u);
    }
    const float x = (B - 0.6f) * (1.0f / 0.4f);
    return 1.0f + 2.5f * x * sqrtf(x);
}

// Transparent up to 1, then a smooth knee (slope 1 at the knee) that never
// passes 1.5: chaotic unison flips through the DC blocker cannot spike.
inline float bound_peak(float y) {
    const float a = fabsf(y);
    if (a <= 1.0f) return y;
    const float o = 1.0f + 0.5f * soft_clip((a - 1.0f) * 2.0f);
    return y > 0.0f ? o : -o;
}

// A phase shift of |d| < 1 cycle as a uint32 (d * 2^32 does not fit an int32).
inline uint32_t cycles_to_phase(float d) { return ((uint32_t)(int32_t)(d * kTwoTo31)) << 1; }

// Shaping gain: soft_clip(2.2 x) is rich; above ~1.5 kHz (partner) it eases to
// 1.2 so that the ring product's doubled bandwidth stays clear of Nyquist.
inline float shaping_gain(float f_partner) {
    return 2.2f - clampf((f_partner - 1500.0f) * (1.0f / 1500.0f), 0.0f, 1.0f);
}

// The heard coupling: K above 1 is eased off for high notes.  Above a root of
// about 600 Hz such strong per-cycle FM stops sounding like slips and warble
// and becomes broadband noise (down to 35 % from 2 kHz), and for high partners
// (2.5-5 kHz) it would alias.  The locking range (K <= 1) is kept.
inline float heard_k(float K, float f_root, float f_partner) {
    if (K <= 1.0f) return K;
    const float hp = clampf((5000.0f - f_partner) * (1.0f / 2500.0f), 0.0f, 1.0f);
    const float hr = 0.35f + 0.65f * clampf((2000.0f - f_root) * (1.0f / 1400.0f), 0.0f, 1.0f);
    return 1.0f + (K - 1.0f) * (hp < hr ? hp : hr);
}

}  // namespace

AccordEngine::AccordEngine()
    : rate_(44100.0f), mem_(NULL), pa_(0), pb_(0), kick_(0), last_gate_(false), off_samples_(0x7fffffffu),
      fresh_(true), seen_(false), last_inc1_(0), last_a1_(0.0f), last_b1_(0.0f), last_c1_(0.0f), hp_x1_(0.0f),
      hp_y1_(0.0f), hp_r_(0.998f), th_w_(0), stair_k_(-1.0f), stair_pos_(0), stair_left_(0),
      stair_budget_(0), scope_count_(0) {
    memset(th_, 0, sizeof(th_));
    memset(tongue_, 0, sizeof(tongue_));
    for (int i = 0; i < kStair; ++i) stair_[i] = -1.0f + 2.0f * ((float)i + 0.5f) / (float)kStair;
    memset(&sd_, 0, sizeof(sd_));
}

bool AccordEngine::init(float rate, unsigned /*max_frames*/) {
    init_tables();   // idempotent; the maps below use the shared sine table
    rate_ = rate;
    build_tongues();
    // the staircase for K = 0 is the diagonal (set in the constructor); the
    // first render refreshes it for the real PULL
    stair_k_ = 0.0f;
    return true;
}

// The Arnold-tongue map, 32 RATIO columns by 16 PULL rows, from the same
// integer circle map the audio runs.  ~200k map steps, once at start-up.
void AccordEngine::build_tongues() {
    const uint32_t tol = 42950u;   // 1e-5 of a cycle
    for (int r = 0; r < kTongueH; ++r) {
        const float K = pull(((float)r + 0.5f) / (float)kTongueH);
        const float kc = K / kTwoPi;
        for (int j = 0; j < kTongueW; ++j) {
            const uint32_t om = (uint32_t)((((float)j + 0.5f) / (float)kTongueW) * 4294967296.0f);
            uint32_t th = 0x1999999Au;   // 0.1
            for (int it = 0; it < 200; ++it)
                th += om + cycles_to_phase(-kc * sine_lookup(th));
            uint32_t hist[16];
            float lyap = 0.0f;
            for (int it = 0; it < 200; ++it) {
                hist[it & 15] = th;
                const float d = fabsf(1.0f - K * sine_lookup(th + 0x40000000u));
                lyap += logf(d > 1e-9f ? d : 1e-9f);
                th += om + cycles_to_phase(-kc * sine_lookup(th));
            }
            // the last stored iterate is index 199 (slot 7); test minimal periods 1..8
            int q_found = 0;
            for (int q = 1; q <= 8 && !q_found; ++q) {
                const uint32_t d0 = hist[199 & 15] - hist[(199 - q) & 15];
                const uint32_t d1 = hist[198 & 15] - hist[(198 - q) & 15];
                const bool z0 = (uint32_t)(d0 + tol) <= 2u * tol, z1 = (uint32_t)(d1 + tol) <= 2u * tol;
                if (z0 && z1) q_found = q;
            }
            float v;
            if (q_found) {
                v = 1.15f - 0.15f * (float)q_found;
                if (v < 0.22f) v = 0.22f;
            } else if (lyap * (1.0f / 200.0f) > 0.02f) {
                v = 0.06f;   // chaos fog
            } else {
                v = 0.15f;   // quasi-periodic
            }
            tongue_[(kTongueH - 1 - r) * kTongueW + j] = v;
        }
    }
}

// One point of the devil's staircase: the mean advance of the map at this
// RATIO for coupling K, drawn as -1 (unison) .. 1 (octave).
void AccordEngine::stair_point(int i, float K) {
    const float frac = ((float)i + 0.5f) / (float)kStair;
    const uint32_t om = (uint32_t)(frac * 4294967296.0f);
    const float kc = K / kTwoPi;
    uint32_t th = 0x1999999Au;
    float sum = 0.0f;
    for (int it = 0; it < 150; ++it) {
        const float d = -kc * sine_lookup(th);
        if (it >= 50) sum += d;
        th += om + cycles_to_phase(d);
    }
    const float w = frac + sum * 0.01f;   // W - 1
    stair_[i] = clampf(2.0f * w - 1.0f, -1.0f, 1.0f);
}

void AccordEngine::reset(float rate) {
    rate_ = rate;
    pa_ = pb_ = 0;
    kick_ = 0;
    jitter_.state = 0x1234567u;
    last_gate_ = false;
    off_samples_ = 0x7fffffffu;
    fresh_ = true;
    seen_ = false;
    hp_x1_ = hp_y1_ = 0.0f;
    hp_r_ = 1.0f - kTwoPi * 12.0f / rate;
    th_w_ = 0;
    stair_budget_ = 0;
}

// True when a new note may restart the oscillators without a click: the
// instrument's own output has been (nearly) silent for the last 256 samples.
bool AccordEngine::recently_silent() const {
    if (!mem_ || !mem_->data) return off_samples_ >= (unsigned)rate_;
    const unsigned m = mem_->filled < 256u ? mem_->filled : 256u;
    for (unsigned k = 0; k < m; ++k) {
        const float v = mem_->data[(mem_->write - 1u - k) & mem_->mask];
        if (!(v < 0.002f && v > -0.002f)) return false;
    }
    return true;
}

void AccordEngine::render(float* out, float* side, unsigned n, const EngineBlock& b) {
    if (n == 0) return;

    // A silent voice the synth has re-aimed: it snaps pitch and macros to
    // their targets only while its envelope is below 1e-4 (-80 dB), so a
    // block's start values differ from the last block's end values then and
    // only then.  It calls reset() only on a wake from sleep, which with the
    // effects on comes 1.6 s (8 s) after the sound stopped, and meanwhile an
    // effect that replays the past (RUIN) keeps the memory ring from reading
    // as silent.  Such a voice is reset as after a sleep.  (NaN never counts
    // as a change.)
    if (seen_ && (b.inc0 != last_inc1_ || differs(b.a0, last_a1_) || differs(b.b0, last_b1_) ||
                  differs(b.c0, last_c1_)))
        reset(rate_);
    seen_ = true;
    last_inc1_ = b.inc1;
    last_a1_ = b.a1;
    last_b1_ = b.b1;
    last_c1_ = b.c1;

    // a note from silence starts from a known state, so attacks are repeatable
    // (above PULL 0.6 the interval depends on where the partner starts): after
    // reset() or a re-aim, or when the instrument's own output has been
    // (nearly) silent (the same note struck again: nothing was re-aimed)
    if (b.trigger && !last_gate_ && (fresh_ || recently_silent())) {
        pa_ = pb_ = 0;
        kick_ = 0;
        jitter_.state = 0x1234567u;
    }
    if (b.gate) fresh_ = false;

    const float A0 = clamp01(b.a0), A1 = clamp01(b.a1);
    const float B0 = clamp01(b.b0), B1 = clamp01(b.b1);
    const float C0 = clamp01(b.c0), C1 = clamp01(b.c1);
    const float inv_n = 1.0f / (float)n;

    // integer increments: the root is exactly the note, the partner the bare ratio
    const uint32_t incB0 = scale_inc(b.inc0, 1.0f + A0);
    const uint32_t incB1 = scale_inc(b.inc1, 1.0f + A1);
    const int32_t dA = (int32_t)(b.inc1 - b.inc0) / (int32_t)n;
    const int32_t dB = (int32_t)(incB1 - incB0) / (int32_t)n;

    const float fA0 = (float)b.inc0 * kInv2To32 * rate_, fA1 = (float)b.inc1 * kInv2To32 * rate_;
    const float fB0 = (float)incB0 * kInv2To32 * rate_, fB1 = (float)incB1 * kInv2To32 * rate_;
    const float kc0 = heard_k(pull(B0), fA0, fB0) * (1.0f / kTwoPi);
    const float kc1 = heard_k(pull(B1), fA1, fB1) * (1.0f / kTwoPi);
    const float dkc = (kc1 - kc0) * inv_n;
    const float gs0 = shaping_gain(fB0), gs1 = shaping_gain(fB1);
    const float dgs = (gs1 - gs0) * inv_n;
    const float dring = (C1 - C0) * inv_n;

    // a huge downward pitch jump with a kick from the old pitch could run the
    // partner backwards for a whole (now long) cycle: keep the kick in range
    {
        const float lim = 0.56f * (float)b.inc0;
        if ((float)kick_ > lim) kick_ = (int32_t)lim;
        if ((float)kick_ < -lim) kick_ = -(int32_t)lim;
    }

    uint32_t pa = pa_, pb = pb_, incA = b.inc0, incB = incB0;
    int32_t kick = kick_;
    float kc = kc0, gs = gs0, ring = C0;
    float hx = hp_x1_, hy = hp_y1_;
    const float hr = hp_r_;
    unsigned w = th_w_;
    for (unsigned i = 0; i < n; ++i) {
        incA += (uint32_t)dA;
        incB += (uint32_t)dB;
        kc += dkc;
        gs += dgs;
        ring += dring;
        const uint32_t old = pa;
        pa += incA;
        pb += incB + (uint32_t)kick;
        if (pa < old) {
            // the root passed its cycle start inside this sample: one exact
            // circle-map step at the wrap instant
            const float fr = (float)pa / (float)incA;              // part of the sample after the wrap
            float back = fr * ((float)incB + (float)kick);
            if (!(back > 0.0f)) back = 0.0f;
            const uint32_t t = pb - (uint32_t)back;                // theta_n
            float knf = (kJitter * jitter_.bipolar() - kc * sine_lookup(t)) * (float)incA;   // the map's kick, spread over the next cycle
            knf = clampf(knf, -2.0e9f, 2.0e9f);
            pb += (uint32_t)(int32_t)(fr * (knf - (float)kick));   // the post-wrap part already uses it
            kick = (int32_t)knf;
            th_[w++ & (kTh - 1)] = t;
        }
        const float a = soft_clip(gs * sine_lookup(pa));
        const float p = soft_clip(gs * sine_lookup(pb));
        const float dy = 0.55f * a + 0.45f * p;
        const float rg = 1.25f * a * p;
        const float x = dy + ring * (rg - dy);
        // DC blocker: a locked unison's ring product has DC
        const float y = x - hx + hr * hy;
        hx = x;
        hy = y;
        out[i] = kOutGain * bound_peak(y);
        side[i] = kOutGain * 0.2f * (p - a) * (1.0f - ring);
    }
    pa_ = pa;
    pb_ = pb;
    kick_ = kick;
    th_w_ = w;
    if (!(hy > -100.0f && hy < 100.0f) || !(hx > -100.0f && hx < 100.0f)) hx = hy = 0.0f;
    hp_x1_ = hx;
    hp_y1_ = hy;

    // note state
    if (b.gate) {
        off_samples_ = 0;
    } else if (off_samples_ < 0x7fffffffu - n) {
        off_samples_ += n;
    }
    last_gate_ = b.gate;

    // the devil's staircase for the coupling actually heard, a few points at a time
    const float Kshow = heard_k(pull(B1), fA1, fB1);
    if (stair_left_ == 0 && fabsf(Kshow - stair_k_) > 0.01f) {
        stair_k_ = Kshow;
        stair_left_ = kStair;
    }
    if (stair_left_ > 0) {
        stair_budget_ += n;
        while (stair_left_ > 0 && stair_budget_ >= 32u) {
            stair_point(stair_pos_, stair_k_);
            stair_pos_ = (stair_pos_ + 1) & (kStair - 1);
            --stair_left_;
            stair_budget_ -= 32u;
        }
    } else {
        stair_budget_ = 0;
    }

    // the picture, about 30 times a second
    scope_count_ += n;
    const unsigned period = (unsigned)(rate_ * (1.0f / 30.0f));
    if (scope_count_ >= period) {
        scope_count_ -= period;
        if (scope_count_ >= period) scope_count_ = 0;
        publish_scope(A1, B1);
    }
}

void AccordEngine::publish_scope(float a, float b) {
    ScopeData& d = sd_;
    // the tongue map, dimmed so the star reads over it, with the (RATIO, PULL) cursor lit
    d.gw = kTongueW;
    d.gh = kTongueH;
    for (int i = 0; i < kTongueW * kTongueH; ++i) d.grid[i] = 0.6f * tongue_[i];
    int cj = (int)(a * (float)kTongueW), cr = (int)(b * (float)kTongueH);
    if (cj > kTongueW - 1) cj = kTongueW - 1;
    if (cr > kTongueH - 1) cr = kTongueH - 1;
    d.grid[(kTongueH - 1 - cr) * kTongueW + cj] = 1.0f;

    // the staircase
    d.nwave = kStair;
    for (int i = 0; i < kStair; ++i) d.wave[i] = 0.92f * stair_[i];

    // the star: theta_n on a circle, joined in order
    const unsigned w = th_w_;
    const unsigned cnt = w < (unsigned)kStarPts ? w : (unsigned)kStarPts;
    for (unsigned k = 0; k < cnt; ++k) {
        const uint32_t t = th_[(w - cnt + k) & (kTh - 1)];
        d.pts[2 * k] = 0.5f + 0.42f * kAspect * sine_lookup(t + 0x40000000u);
        d.pts[2 * k + 1] = 0.5f + 0.42f * sine_lookup(t);
    }
    d.npts = (int)cnt;
    d.joined = true;
    scope_.publish(d);
}

}  // namespace fr

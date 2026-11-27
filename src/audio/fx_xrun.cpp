#include "audio/fx_xrun.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#if defined(__ARM_NEON__) || defined(__ARM_NEON)
#include <arm_neon.h>
#define XRUN_NEON 1
#endif

#include "audio/tables.h"

namespace fr {

namespace {

const float kTwoPi = 6.28318530718f;
const float kLoadMin = 0.02f;          // LOAD below this: no random stalls
const float kLambda0 = 1.0f / 42.3f;   // stalls per second just above it (the flash daemon's heartbeat)
const float kLambdaSpan = 5.6418958f;  // ln(42.3 / 0.15): one stall per 150 ms at LOAD 1
const float kBufMin = 0.03f;           // BUFFER below this: silent dropouts
const float kStallMin = 0.02f;         // s, the shortest stall ...
const float kStallSpan = 3.1135153f;   // ... times 22.5^(u^1.5) (ln 22.5): 0.45 s at most
const float kStallMax = 0.45f;         // s
const float kRefractory = 0.05f;       // s after a catch-up before the machine can stall again
const float kSmooth = 0.03f;           // s, BUFFER smoothing
const float kHuge = 1.0e6f;            // the history keeps nothing larger (and no NaN)
// Seeded by the constructor and init() only: reset() (every wake from sleep)
// lets the sequence run on, so phrases after a pause make fresh decisions.
// The seed was picked for a start that follows the design's distributions
// (the prototype's 0x0badc0de begins with 100 stalls 22 % shorter and 28 %
// more frequent than designed), which is what renders from init() hear.
const uint32_t kSeed = 0x5d8fa865u;
// the 2x catch-up's anti-alias filter: the half-band -1 0 9 16 9 0 -1 (/32)
const float kHb0 = 16.0f / 32.0f, kHb1 = 9.0f / 32.0f, kHb3 = 1.0f / 32.0f;

// the picture (pad coordinates, y up; x scaled so that the ring is round at 468 x 186, the shape the FX page keeps)
const float kCx = 0.20f, kCy = 0.50f, kAspect = 186.0f / 468.0f;
const float kRad0 = 0.17f;             // ring radius at R = 64 ...
const float kRadStep = 0.03f;          // ... growing by this per doubling (0.38 at R = 8192)
const float kBump = 0.06f;             // the audio wrapped round the ring
const float kNub = 0.075f;             // the write head: a nub on top of the ring
const uint32_t kRayStep = 178956971u;  // 1/24 cycle between the rays of the time-debt wedge
const float kWaveFloor = -0.97f;       // the time-debt line's baseline
const float kWaveSpan = 1.75f;         // and its height at the longest stall

inline float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }   // NaN -> 0
inline float sane(float v) { return fabsf(v) < kHuge ? v : 0.0f; }                     // NaN -> 0
inline unsigned sat_add(unsigned a, unsigned b) { return a < 0x40000000u ? a + b : a; }
#ifndef XRUN_NEON
// v held within the range of five values (the scalar half-band's clamp)
inline float lower(float a, float b) { return b < a ? b : a; }
inline float upper(float a, float b) { return b > a ? b : a; }
inline float held(float v, float x0, float x1, float x2, float x3, float x4) {
    const float lo = lower(lower(lower(x0, x1), lower(x2, x3)), x4);
    const float hi = upper(upper(upper(x0, x1), upper(x2, x3)), x4);
    return v < lo ? lo : (v > hi ? hi : v);
}
#endif

}  // namespace

XrunEffect::XrunEffect()
    : rate_(44100.0f), inv_rate_(1.0f / 44100.0f), hist_(NULL), w_(0), fresh_(0), state_(kRun), end_(0), pos_(0),
      lap_r_(kRingMin), next_r_(kRingMin), silent_(false), left_(0), stall_len_(0), rp_(0), xf_(0),
      xf_len_(kXfade), xf_inv_(1.0f / (float)(kXfade + 1)), run_age_(0),
      budget_(1.0), pending_(-1), prev_gate_(false), note_pending_(false), buf_(0.0f), primed_(false), ring_(0),
      refr_(2205), tmax_(19845), phase_ui_(kRun), stalls_ui_(0), scope_count_(0), scope_period_(1470),
      slot_count_(0), slot_period_(735), slot_debt_(0), slot_flags_(0), hist_pos_(0) {
    memset(&pic_, 0, sizeof(pic_));
    for (int k = 0; k < kRingDots; ++k) {
        ring_s_[k] = sinf(kTwoPi * (float)k / (float)kRingDots);
        ring_c_[k] = cosf(kTwoPi * (float)k / (float)kRingDots);
    }
    rng_.state = kSeed;
    reset();
}

XrunEffect::~XrunEffect() { free(hist_); }

bool XrunEffect::init(float rate, unsigned max_frames) {
    (void)max_frames;   // any block size: nothing depends on it
    if (!(rate > 8000.0f && rate < 200000.0f)) rate = 44100.0f;
    rate_ = rate;
    inv_rate_ = 1.0f / rate;
    scope_period_ = (unsigned)(rate / 30.0f);
    slot_period_ = (unsigned)(rate / 60.0f);
    refr_ = (unsigned)(kRefractory * rate);
    // the longest stall plus the ring and its seam behind it must fit in the
    // history (0.45 s up to ~54 kHz; shorter above)
    unsigned tmax = (unsigned)(kStallMax * rate);
    const unsigned room = (unsigned)kHistSize - (unsigned)kRingMax - (unsigned)kSeam - 4u * (unsigned)kXfade;
    if (tmax > room) tmax = room;
    tmax_ = tmax;
    if (!hist_) hist_ = (float*)calloc(2u * kHistSize, sizeof(float));
    if (!hist_) return false;
    // Blank it here, every time: this commits calloc's lazily mapped pages
    // before the audio thread exists (no page faults on the first stall).
    memset(hist_, 0, 2u * kHistSize * sizeof(float));
    rng_.state = kSeed;   // renders from init() reproduce
    reset();
    return true;
}

void XrunEffect::reset() {
    state_ = kRun;
    fresh_ = 0;                 // everything in the history is from before: it reads as silence
    end_ = pos_ = rp_ = w_;
    lap_r_ = next_r_ = kRingMin;
    silent_ = false;
    left_ = stall_len_ = 0;
    xf_ = 0;
    xf_len_ = kXfade;
    xf_inv_ = 1.0f / (float)(kXfade + 1);
    run_age_ = refr_;          // a stall may come at once: the first note after a rest is a load spike too
    budget_ = draw_budget();    // the generator runs on (seeded in init()): every phrase decides afresh
    pending_ = -1;
    prev_gate_ = false;
    note_pending_ = false;
    buf_ = 0.0f;
    primed_ = false;
    ring_ = 0;
    phase_ui_.store(kRun, std::memory_order_relaxed);
    // RUIN, SWARM, CATMAP, ZENO and XRUN all publish every 1/30 s from reset():
    // XRUN's counter starts 3/4 of the way through its period (CATMAP's at 1/4,
    // ZENO's at 1/2), so their pictures are not all built in the same block
    scope_count_ = 3u * scope_period_ / 4u;
    slot_count_ = 0;
    slot_debt_ = 0;
    slot_flags_ = 0;
    for (int k = 0; k < kDebtSlots; ++k) { debt_hist_[k] = 0.0f; flag_hist_[k] = 0; }
    hist_pos_ = 0;
}

// --- controls and random draws --------------------------------------------------
unsigned XrunEffect::ring_for(float b) const {
    if (!(b >= kBufMin)) return 0;   // the bottom detent: a stopped stream
    const float e = 7.0f * (b - kBufMin) * (1.0f / (1.0f - kBufMin));
    unsigned r = (unsigned)(64.0f * expf(0.69314718f * e) + 0.5f);   // 64 * 2^e
    if (r < (unsigned)kRingMin) r = kRingMin;
    if (r > (unsigned)kRingMax) r = kRingMax;
    return r;
}

double XrunEffect::draw_budget() {
    const float u = 1.0f - rng_.unit();   // (0, 1]
    return (double)-logf(u);
}

unsigned XrunEffect::draw_stall() {
    const float u = rng_.unit();
    unsigned f = (unsigned)(kStallMin * expf(kStallSpan * u * sqrtf(u)) * rate_);   // median ~60 ms
    if (f < 4u * (unsigned)kXfade) f = 4u * kXfade;   // the crossfades never overlap
    if (f > tmax_) f = tmax_;
    return f;
}

unsigned XrunEffect::debt() const {
    if (state_ == kStall) return w_ - end_;
    if (state_ == kCatch) {
        const int32_t lag = (int32_t)(w_ - 1u - rp_);
        return lag > 0 ? (unsigned)lag : 0u;
    }
    return 0;
}

// --- the history ---------------------------------------------------------------------
// RUN: the input goes into the history and the output is left alone (bit-exact).
void XrunEffect::write_history(const float* l, const float* r, unsigned m) {
    fresh_ = fresh_ + m < (uint32_t)kHistSize ? fresh_ + m : (uint32_t)kHistSize;
    while (m > 0) {
        const unsigned at = w_ & kHistMask;
        unsigned run = (unsigned)kHistSize - at;   // frames until the wrap
        if (run > m) run = m;
        float* h = hist_ + 2u * at;
        unsigned j = 0;
#ifdef XRUN_NEON
        const float32x4_t lim = vdupq_n_f32(kHuge);
        for (; j + 4 <= run; j += 4) {
            float32x4x2_t v;
            v.val[0] = vld1q_f32(l + j);
            v.val[1] = vld1q_f32(r + j);
            // keep nothing huge or NaN (|x| < kHuge is false for NaN)
            const uint32x4_t okl = vcltq_f32(vabsq_f32(v.val[0]), lim);
            const uint32x4_t okr = vcltq_f32(vabsq_f32(v.val[1]), lim);
            v.val[0] = vreinterpretq_f32_u32(vandq_u32(vreinterpretq_u32_f32(v.val[0]), okl));
            v.val[1] = vreinterpretq_f32_u32(vandq_u32(vreinterpretq_u32_f32(v.val[1]), okr));
            vst2q_f32(h + 2u * j, v);
        }
#endif
        for (; j < run; ++j) {
            h[2u * j] = sane(l[j]);
            h[2u * j + 1u] = sane(r[j]);
        }
        l += run;
        r += run;
        m -= run;
        w_ += run;
    }
}

// The DMA ring's next frame: the R frames before the stall, lap after lap.
// Over the last kSeam frames of each lap it blends towards the frames that
// led into the next lap's start, so that the lap joins seamlessly.  The next
// lap's length is taken from BUFFER when its seam begins (so moving BUFFER
// during a stall moves the buzz pitch, lap by lap, without a click).
inline void XrunEffect::ring_frame(float* a, float* b) {
    if (silent_) { *a = *b = 0.0f; return; }
    const float* const h = hist_;
    const float* p = h + 2u * (pos_ & kHistMask);
    float x = p[0], y = p[1];
    const uint32_t to_end = end_ - pos_;   // 1 .. lap length
    if (to_end <= (uint32_t)kSeam) {
        if (to_end == (uint32_t)kSeam) next_r_ = ring_ ? ring_ : lap_r_;
        const float g = (float)(kSeam + 1 - (int)to_end) * (1.0f / (float)(kSeam + 1));   // 1/25 .. 24/25
        const float* q = h + 2u * ((pos_ - next_r_) & kHistMask);
        x += (q[0] - x) * g;
        y += (q[1] - y) * g;
    }
    if (++pos_ == end_) {
        pos_ = end_ - next_r_;
        lap_r_ = next_r_;
    }
    *a = x;
    *b = y;
}

// --- the state changes --------------------------------------------------------------
void XrunEffect::begin_stall() {
    end_ = w_;   // this frame is not played: the ring is the R frames before it
    silent_ = ring_ == 0;
    const unsigned R = silent_ ? (unsigned)kRingMin : ring_;
    lap_r_ = next_r_ = R;
    pos_ = end_ - R;
    // the ring (any lap length) and its seam must not reach audio from before reset()
    const uint32_t need = (uint32_t)kRingMax + (uint32_t)kSeam + 1u;
    if (fresh_ < need) {
        uint32_t idx = end_ - need;
        unsigned cnt = need - fresh_;
        while (cnt > 0) {
            const unsigned at = idx & kHistMask;
            unsigned run = (unsigned)kHistSize - at;
            if (run > cnt) run = cnt;
            memset(hist_ + 2u * at, 0, 2u * run * sizeof(float));
            idx += run;
            cnt -= run;
        }
        fresh_ = need;
    }
    stall_len_ = left_ = draw_stall();
    // a silent dropout fades over 64 samples (6.6 dB less of a tick, and no
    // ring to blend against); a buzzing stall over 32, like its lap seams
    xf_len_ = silent_ ? (unsigned)kXfadeSilent : (unsigned)kXfade;
    xf_inv_ = 1.0f / (float)(xf_len_ + 1u);
    xf_ = xf_len_;
    state_ = kStall;
    pending_ = -1;
    slot_flags_ |= 1u;
    phase_ui_.store(kStall, std::memory_order_relaxed);
    stalls_ui_.store(stalls_ui_.load(std::memory_order_relaxed) + 1u, std::memory_order_relaxed);
}

void XrunEffect::begin_catch() {
    rp_ = end_ + 1u;   // the first frame the stall kept from being played
    xf_ = xf_len_;
    state_ = kCatch;
    if (stall_len_ > slot_debt_) slot_debt_ = stall_len_;   // the debt peaks here
    slot_flags_ |= 2u;
    phase_ui_.store(kCatch, std::memory_order_relaxed);
}

// --- STALL and CATCH, sample by sample, from sample i until the block ends or
// the machine runs again; returns the next sample to process -------------------------
unsigned XrunEffect::run_glitch(float* l, float* r, unsigned i, unsigned n) {
    float* const h = hist_;
    const float kx = xf_inv_;   // 1 / (crossfade length + 1)
    const unsigned i0 = i;
    if (state_ == kStall) {
        for (; i < n; ++i) {
            const float inl = sane(l[i]), inr = sane(r[i]);
            float* const wp = h + 2u * (w_ & kHistMask);
            wp[0] = inl;
            wp[1] = inr;
            ++w_;
            float a, b;
            ring_frame(&a, &b);
            if (xf_) {   // from the live input
                const float g = (float)xf_ * kx;
                a += (inl - a) * g;
                b += (inr - b) * g;
                --xf_;
            }
            l[i] = a;
            r[i] = b;
            if (--left_ == 0) {
                begin_catch();
                ++i;
                break;
            }
        }
    } else {
        for (; i < n; ++i) {
            float* const wp = h + 2u * (w_ & kHistMask);
            wp[0] = sane(l[i]);
            wp[1] = sane(r[i]);
            ++w_;
            // the missed audio at 2x, through the half-band -1 0 9 16 9 0 -1 (/32)
            // centred on the reader, held within the range of its five taps (so
            // that the output never exceeds the input: the negative taps could
            // ring 3 % past a step); the last sample of a catch-up, whose outer
            // tap is not written yet, takes the 2-tap average instead
            const uint32_t c = rp_;
            const float* p0 = h + 2u * (c & kHistMask);
            const float* p1 = h + 2u * ((c + 1u) & kHistMask);
            float a, b;
            if ((int32_t)((w_ - 1u) - (c + 3u)) >= 0) {
                const float* m1 = h + 2u * ((c - 1u) & kHistMask);
                const float* m3 = h + 2u * ((c - 3u) & kHistMask);
                const float* p3 = h + 2u * ((c + 3u) & kHistMask);
#ifdef XRUN_NEON
                const float32x2_t x0 = vld1_f32(p0), xa = vld1_f32(m1), xb = vld1_f32(p1);
                const float32x2_t xc = vld1_f32(m3), xd = vld1_f32(p3);
                float32x2_t v = vmul_n_f32(x0, kHb0);
                v = vmla_n_f32(v, vadd_f32(xa, xb), kHb1);
                v = vmls_n_f32(v, vadd_f32(xc, xd), kHb3);
                const float32x2_t lo = vmin_f32(vmin_f32(vmin_f32(x0, xa), vmin_f32(xb, xc)), xd);
                const float32x2_t hi = vmax_f32(vmax_f32(vmax_f32(x0, xa), vmax_f32(xb, xc)), xd);
                v = vmax_f32(vmin_f32(v, hi), lo);
                a = vget_lane_f32(v, 0);
                b = vget_lane_f32(v, 1);
#else
                a = kHb0 * p0[0] + kHb1 * (m1[0] + p1[0]) - kHb3 * (m3[0] + p3[0]);
                b = kHb0 * p0[1] + kHb1 * (m1[1] + p1[1]) - kHb3 * (m3[1] + p3[1]);
                a = held(a, p0[0], m1[0], p1[0], m3[0], p3[0]);
                b = held(b, p0[1], m1[1], p1[1], m3[1], p3[1]);
#endif
            } else {
                a = 0.5f * (p0[0] + p1[0]);
                b = 0.5f * (p0[1] + p1[1]);
            }
            rp_ += 2u;
            if (xf_) {   // from the ring
                float ra, rb;
                ring_frame(&ra, &rb);
                const float g = (float)xf_ * kx;
                a += (ra - a) * g;
                b += (rb - b) * g;
                --xf_;
            }
            l[i] = a;
            r[i] = b;
            if ((int32_t)(rp_ - (w_ - 1u)) >= 0) {
                // The reader has met the write head: the positions coincide, so
                // only the speed changes, and there is no crossfade (one would let
                // the 2x reader overtake the write head into stale history).
                state_ = kRun;
                run_age_ = 0;
                xf_ = 0;
                phase_ui_.store(kRun, std::memory_order_relaxed);
                ++i;
                break;
            }
        }
    }
    const unsigned done = i - i0;
    fresh_ = fresh_ + done < (uint32_t)kHistSize ? fresh_ + done : (uint32_t)kHistSize;
    return i;
}

// --- one block --------------------------------------------------------------------
void XrunEffect::process(float* l, float* r, unsigned n, float amount, float aux, bool gate) {
    if (n == 0) return;
    if (!hist_) return;   // init failed: a plain wire

    // ---- controls: LOAD is a probability (used as it comes), BUFFER is smoothed ----
    const float load = clamp01(amount);
    const float buf_t = clamp01(aux);
    if (!primed_) {
        buf_ = buf_t;
        primed_ = true;
    } else {
        buf_ += (buf_t - buf_) * (1.0f - expf(-(float)n * inv_rate_ * (1.0f / kSmooth)));
        if (!(buf_ >= 0.0f && buf_ <= 1.0f)) buf_ = buf_t;
    }
    ring_ = ring_for(buf_);

    // LOAD at 0 cancels a note's stall still waiting for its sample (the
    // sequencer can render pieces of 16 samples, so one can wait a few blocks)
    if (load <= 0.0f) pending_ = -1;

    // ---- note edges: note_start() and a rising gate are one note-on ----
    const bool note_on = (gate && !prev_gate_) || note_pending_;
    const bool note_off = !gate && prev_gate_;
    prev_gate_ = gate;
    note_pending_ = false;

    // ---- triggers: only while the machine runs, never within 50 ms of a catch-up ----
    int trig = -1;
    if (state_ == kRun) {
        const unsigned from = run_age_ >= refr_ ? 0u : (refr_ - run_age_ < n ? refr_ - run_age_ : n);
        if (from < n) {
            // a note-on is a load spike, a note-off a flash write: a stall within 5.8 ms
            if (from == 0 && pending_ < 0 && (note_on || note_off)) {
                const float p = load * sqrtf(load) * (note_on ? 1.0f : 0.5f);
                if (rng_.unit() < p) pending_ = (int)(rng_.unit() * (float)kSpread);
            }
            if (pending_ >= 0 && pending_ < (int)n) trig = pending_ < (int)from ? (int)from : pending_;
            // the background: a Poisson process of lambda stalls per second; the
            // hazard budget runs out at an exact sample, whatever the block size
            // (in double precision: a float budget drifts by tens of samples
            // between block sizes at low LOAD)
            if (load >= kLoadMin) {
                const double hz =
                    (double)(kLambda0 * expf(kLambdaSpan * (load - kLoadMin) * (1.0f / (1.0f - kLoadMin))) * inv_rate_);
                const unsigned stop = trig >= 0 ? (unsigned)trig : n;   // a note's stall comes first
                const double avail = hz * (double)(stop - from);
                if (budget_ < avail) {
                    unsigned at = from + (unsigned)(budget_ / hz);
                    if (at >= stop) at = stop - 1u;
                    trig = (int)at;
                    budget_ = draw_budget();
                } else {
                    budget_ -= avail;
                }
                if (!(budget_ >= 0.0 && budget_ < 100.0)) budget_ = 1.0;
            }
        }
    }

    // ---- the block ----
    const unsigned debt0 = debt();
    unsigned i = 0;
    while (i < n) {
        if (state_ == kRun) {
            const unsigned stop = trig >= (int)i ? (unsigned)trig : n;
            write_history(l + i, r + i, stop - i);
            run_age_ = sat_add(run_age_, stop - i);
            i = stop;
            if (i < n) {
                begin_stall();
                trig = -1;
            }
        } else {
            i = run_glitch(l, r, i, n);
        }
    }
    if (pending_ >= 0) pending_ -= (int)n;   // a note's stall still to come in a later block

    collect_history(n, debt0);
    update_scope(n);
}

// --- the picture -------------------------------------------------------------------
// The time-debt history: one slot per 1/60 s with the largest debt and what
// happened in it.
void XrunEffect::collect_history(unsigned n, unsigned debt0) {
    const unsigned d1 = debt();
    if (debt0 > slot_debt_) slot_debt_ = debt0;
    if (d1 > slot_debt_) slot_debt_ = d1;
    slot_count_ += n;
    for (int guard = 0; slot_count_ >= slot_period_ && guard < 8; ++guard) {
        slot_count_ -= slot_period_;
        float v = (float)slot_debt_ / (float)tmax_;
        v = v < 1.0f ? sqrtf(v) : 1.0f;
        debt_hist_[hist_pos_] = v;
        flag_hist_[hist_pos_] = (unsigned char)slot_flags_;
        hist_pos_ = hist_pos_ + 1 < (unsigned)kDebtSlots ? hist_pos_ + 1 : 0u;
        slot_debt_ = d1;   // the next slot starts where this one ended
        slot_flags_ = state_ == kStall ? 1u : (state_ == kCatch ? 2u : 0u);
    }
    if (slot_count_ >= slot_period_) slot_count_ = 0;
}

void XrunEffect::update_scope(unsigned n) {
    scope_count_ += n;
    if (scope_count_ < scope_period_) return;
    scope_count_ = 0;
    ScopeData& d = pic_;
    const float* const h = hist_;

    // ---- the ring: the one the stall cycles (frozen), or the one BUFFER would use ----
    // Its frames run clockwise from the top, oldest first, so the newest frame
    // sits just left of the top, where the write head (the nub) is.
    unsigned R = ring_;
    uint32_t first = w_ - R;
    if (state_ == kStall) {
        R = silent_ ? 0u : lap_r_;
        first = end_ - R;
    }
    const bool dead = R == 0;   // a stopped stream: an empty, dashed ring
    const float r0 = dead ? kRad0 : kRad0 + kRadStep * 1.4426950f * logf((float)R * (1.0f / (float)kRingMin));

    float* p = d.pts;
    int np = 0;
    for (int k = 0; k < kRingDots; ++k) {
        float v = 0.0f;
        if (dead) {
            if (k & 3) continue;
        } else {
            // this dot's place on the ring: the larger of two neighbouring frames,
            // with its sign (one cache line per dot: the picture's cost is mostly
            // memory, 64 KB of history at R 8192)
            const uint32_t idx = first + (unsigned)k * R / (unsigned)kRingDots;
            if ((uint32_t)(w_ - idx) <= fresh_) {   // older frames are from before reset(): silence
                const float* q = h + 2u * (idx & kHistMask);
                const float m0 = 0.5f * (q[0] + q[1]);
                v = m0;
                if (R > (unsigned)kRingDots && (idx & kHistMask) != (unsigned)kHistMask) {
                    const float m1 = 0.5f * (q[2] + q[3]);
                    if (m1 * m1 > m0 * m0) v = m1;
                }
            }
        }
        float b = 1.6f * v;
        b = b > 1.0f ? 1.0f : (b < -1.0f ? -1.0f : b);
        const float rad = r0 + kBump * b;
        p[2 * np] = kCx + kAspect * rad * ring_s_[k];
        p[2 * np + 1] = kCy + rad * ring_c_[k];
        ++np;
    }
    // the write head: a nub on top of the ring
    p[2 * np] = kCx;
    p[2 * np + 1] = kCy + r0 + kNub;
    ++np;
    // The time debt as a wedge that the play head sweeps, one lap per stall.  In
    // STALL the head runs clockwise from the top and the debt fills in behind
    // it; in CATCH it runs on and eats the wedge ahead of it until it meets the
    // write head at the top.  RUN: a hollow ring.  (The head's real lap phase
    // turns 5-689 times a second, which 30 pictures a second cannot show.)
    if (state_ != kRun && stall_len_ > 0) {
        float f = (float)debt() / (float)stall_len_;
        if (!(f > 0.0f)) f = 0.0f;
        if (f > 1.0f) f = 1.0f;
        const bool cw = state_ == kStall;   // STALL: the wedge lies clockwise of the top
        const int rays = (int)(f * 24.0f);
        for (int k = 0; k <= rays && k < 24; ++k) {
            const uint32_t ph = cw ? (uint32_t)k * kRayStep : 0u - (uint32_t)k * kRayStep;
            const float rs = sine_lookup(ph), rc = sine_lookup(ph + 0x40000000u);
            for (int j = 0; j < 3; ++j) {
                const float t = r0 * (0.30f + 0.25f * (float)j);
                p[2 * np] = kCx + kAspect * t * rs;
                p[2 * np + 1] = kCy + t * rc;
                ++np;
            }
        }
        // the play head: a spoke out to the ring at the wedge's moving edge
        const uint32_t hph0 = (uint32_t)(f * 4294967040.0f);
        const uint32_t hph = cw ? hph0 : 0u - hph0;
        const float hs = sine_lookup(hph), hc = sine_lookup(hph + 0x40000000u);
        for (int j = 0; j < 5; ++j) {
            const float t = r0 * (0.15f + 0.20f * (float)j);
            p[2 * np] = kCx + kAspect * t * hs;
            p[2 * np + 1] = kCy + t * hc;
            ++np;
        }
    }
    {
        int k = 0;
#ifdef XRUN_NEON
        const float32x4_t zero = vdupq_n_f32(0.0f), one = vdupq_n_f32(1.0f);
        for (; k + 4 <= 2 * np; k += 4) vst1q_f32(p + k, vmaxq_f32(vminq_f32(vld1q_f32(p + k), one), zero));
#endif
        for (; k < 2 * np; ++k) p[k] = clamp01(p[k]);
    }
    d.npts = np;
    d.joined = false;

    // ---- the last 2.5 s of time debt along the right, over bands that mark the stalls ----
    const int w0 = 256 - kDebtSlots;
    d.nwave = 256;
    for (int i = 0; i < w0; ++i) d.wave[i] = kWaveFloor;
    d.gw = kGridW;
    d.gh = 1;
    for (int c = 0; c < kGridW; ++c) d.grid[c] = 0.0f;
    for (int s = 0; s < kDebtSlots; ++s) {
        unsigned at = hist_pos_ + (unsigned)s;
        if (at >= (unsigned)kDebtSlots) at -= kDebtSlots;
        d.wave[w0 + s] = kWaveFloor + kWaveSpan * debt_hist_[at];
        const float band = (flag_hist_[at] & 1u) ? 0.55f : ((flag_hist_[at] & 2u) ? 0.28f : 0.0f);
        int c = (w0 + s) * kGridW / 255;
        if (c > kGridW - 1) c = kGridW - 1;
        if (band > d.grid[c]) d.grid[c] = band;
    }
    scope_.publish(d);
}

}  // namespace fr

#include "audio/eng_ghost.h"

#include <math.h>
#include <string.h>

#include "audio/tables.h"

namespace fr {

namespace {

const float kPi = 3.14159265f;
const float kTwoTo32 = 4294967296.0f;
const float kInv2To32 = 1.0f / 4294967296.0f;
const uint32_t kQuarter = 0x40000000u;   // a quarter cycle: sine_lookup(x + kQuarter) is the cosine

// LIFT: L = 1 + 15 A^1.3, never above 6 kHz / f0, so high notes stay audible
// instead of muting.
const float kMaxL = 16.0f;
const int kMaxNa = 16;
const float kLiftCapHz = 6000.0f;

// Level and anti-aliasing.  g = kGain sqrt(1 - a^2) gives the same RMS for
// any a (0.53 with 0.75; the design's 0.6 put the tour 2 dB under the other
// engines); a <= 0.85 keeps den >= (1 - a)^2 = 0.0225 (nothing can blow up).
const float kGain = 0.75f;
const float kAmax = 0.85f;
const float kAliasTop = 0.45f;     // of fs: the partial there is held at -40 dB or below
const float kLn100 = 4.6051702f;   // -ln(0.01)
// a = 0.82 - 0.12 A never exceeds 0.82, and exp(-ln 100 / room) only falls
// below 0.82 when there are fewer than 23.2 partials of room: with more room
// the limit cannot bind (and its expf is skipped)
const float kRoomFree = 23.3f;
const float kParkTime = 0.5f;      // on a SHIFT plateau the carrier settles into sine phase this slowly

// VANISH.  The design's 0.45 scaled with the tone gain (0.45 x 0.75 / 0.6),
// so the balance between tone and noise is the designer's.
const float kNoise = 0.5625f;
const float kHugLo = 150.0f, kHugHi = 1200.0f;   // the Huggins centre: f0 folded by octaves into this range
const float kHugTop = 1600.0f;                   // stages above this leave the chain
const float kHugBw = 0.12f;                      // all-pass bandwidth, a fraction of its centre
const float kHyst = 0.03f;                       // hysteresis on the octave fold and on kHugTop
const float kStageFade = 1.0f / 256.0f;          // a stage's weight moves this much per sample
// On a gliding pitch the stages are redesigned at most every kDesignEvery
// samples, and only once the centre has moved by kDesignTol (1.7 cents):
// three cosf and three tanf per 16-sample piece would cost more than the tone.
const unsigned kDesignEvery = 64;
const float kDesignTol = 0.001f;

inline float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }   // NaN -> 0
inline float ss(float t) { t = clamp01(t); return t * t * (3.0f - 2.0f * t); }
inline bool sane(float v) { return v > -1.0e4f && v < 1.0e4f; }   // false for NaN too

// SHIFT: plateaus at s = 0, 0.5 and 1, each 12 % of the travel, smooth in between.
float shift_map(float b) {
    if (b < 0.06f) return 0.0f;
    if (b < 0.44f) return 0.5f * ss((b - 0.06f) * (1.0f / 0.38f));
    if (b < 0.56f) return 0.5f;
    if (b < 0.94f) return 0.5f + 0.5f * ss((b - 0.56f) * (1.0f / 0.38f));
    return 1.0f;
}

// s * inc with s in 1/65536 steps: exact on the plateaus (s = 0.5 gives
// exactly inc / 2, so the phantom octave is exactly in tune).
inline uint32_t shift_inc(uint32_t inc, uint32_t s16) {
    return (uint32_t)(((uint64_t)inc * (uint64_t)s16) >> 16);
}

}  // namespace

GhostEngine::GhostEngine()
    : rate_(44100.0f), primed_(false), prev_inc_(0), prev_a_(0.0f), prev_b_(0.0f), prev_c_(0.0f), phi_(0),
      psi_(0), sinc_(0), na_(1), L_(1.0f), a_(0.8f), g_(0.0f), s_(0.0f), muted_(false), v_(0.0f), tm_(1.0f),
      ts_(0.0f), qm_(0.0f), qs_(0.0f), gA_(0.0f), gB_(0.0f), noisy_(false), oct_(0), fh_(-1.0f),
      since_design_(0), kn_(0), k_vis_att_(0.0f), k_vis_rel_(0.0f), k_park_(0.0f), lift_a_(0.0f), lift_l_(1.0f), hist_pos_(0),
      scope_count_(0), grid_col_(0), vis_env_(0.0f) {
    memset(ap_, 0, sizeof(ap_));
    memset(hist_, 0, sizeof(hist_));
    memset(ladder_, 0, sizeof(ladder_));
    memset(&sd_, 0, sizeof(sd_));
    scope_rng_.state = 0x9E3779B9u;
}

bool GhostEngine::init(float rate, unsigned /*max_frames*/) {
    reset(rate);
    return true;
}

void GhostEngine::reset(float rate) {
    rate_ = rate > 1000.0f ? rate : 44100.0f;
    primed_ = false;      // the first block takes every setting without a ramp
    prev_inc_ = 0;
    prev_a_ = prev_b_ = prev_c_ = 0.0f;
    phi_ = psi_ = 0;      // a note from silence starts in sine phase: a clean onset
    sinc_ = 0;
    na_ = 1;
    L_ = 1.0f;
    a_ = 0.8f;
    g_ = 0.0f;
    s_ = 0.0f;
    muted_ = false;
    v_ = 0.0f;
    tm_ = 1.0f;
    ts_ = qm_ = qs_ = gA_ = gB_ = 0.0f;
    noisy_ = false;
    rng_.state = 0x1234567u;
    for (int m = 0; m < kStages; ++m) {
        ap_[m].x1 = ap_[m].x2 = ap_[m].y1 = ap_[m].y2 = 0.0f;
        ap_[m].w = 0.0f;
    }
    fh_ = -1.0f;          // design the all-pass stages afresh
    since_design_ = 0;
    kn_ = 0;              // the rate may have changed: recompute the per-length constants
    vis_env_ = 0.0f;
}

// The Huggins network: all-pass stages at m * fH (m = 1..3), fH = f0 folded
// by octaves into 150..1200 Hz, bandwidth 0.12 x centre, so the interaural
// phase is about 180 degrees in narrow bands at fH, 2 fH and 3 fH.  A stage
// above 1.6 kHz leaves the chain (the ears cannot use phase up there); it
// fades out rather than being cut.  The coefficients follow the pitch: at
// once when the fold changes, otherwise at most every kDesignEvery samples.
void GhostEngine::design_stages(float f0, unsigned n, bool snap, float* w_end) {
    float fh = f0;
    int oct = 0;
    while (fh < kHugLo && oct < 16) { fh *= 2.0f; ++oct; }
    while (fh >= kHugHi && oct > -8) { fh *= 0.5f; --oct; }
    const int prev_oct = oct_;
    if (!snap && oct != prev_oct) {   // keep the last fold while it is within 3 % of the range
        const float keep = prev_oct >= 0 ? f0 * (float)(1u << prev_oct) : f0 / (float)(1u << -prev_oct);
        if (keep >= kHugLo * (1.0f - kHyst) && keep < kHugHi * (1.0f + kHyst)) {
            fh = keep;
            oct = prev_oct;
        }
    }
    oct_ = oct;
    if (since_design_ < 0x40000000u) since_design_ += n;
    if (snap || oct != prev_oct || !(fh_ > 0.0f) ||
        (since_design_ >= kDesignEvery && fabsf(fh - fh_) > kDesignTol * fh_)) {
        fh_ = fh;
        since_design_ = 0;
        for (int m = 0; m < kStages; ++m) {
            const float fm = (float)(m + 1) * fh;
            const float d = -cosf(2.0f * kPi * fm / rate_);
            const float w = tanf(kPi * kHugBw * fm / rate_);
            const float c = (w - 1.0f) / (w + 1.0f);
            ap_[m].a1 = d * (1.0f - c);
            ap_[m].a2 = -c;
        }
    }
    const float step = kStageFade * (float)n;
    for (int m = 0; m < kStages; ++m) {
        const float top = kHugTop * (ap_[m].w > 0.5f ? 1.0f + kHyst : 1.0f - kHyst);
        const float tgt = (float)(m + 1) * fh <= top ? 1.0f : 0.0f;
        float w = ap_[m].w;
        if (snap) w = tgt;
        else if (tgt > w) w = w + step < tgt ? w + step : tgt;
        else w = w - step > tgt ? w - step : tgt;
        w_end[m] = w;
    }
}

void GhostEngine::render(float* out, float* side, unsigned n, const EngineBlock& b) {
    if (n == 0) return;
    const float fs = rate_;
    const float inv_n = 1.0f / (float)n;
    if (n != kn_) {   // constants that depend only on the block length (which rarely changes)
        kn_ = n;
        k_vis_att_ = 1.0f - expf(-(float)n / (0.01f * fs));
        k_vis_rel_ = 1.0f - expf(-(float)n / (0.25f * fs));
        k_park_ = 1.0f - expf(-(float)n / (kParkTime * fs));
    }

    // ---- pitch: 1 Hz .. 0.48 fs keeps f0 positive and the phase work meaningful
    const uint32_t inc_lo = (uint32_t)(kTwoTo32 / fs), inc_hi = 0x7C000000u;
    uint32_t inc_a = b.inc0, inc_b = b.inc1;
    if (inc_a < inc_lo) inc_a = inc_lo;
    if (inc_b < inc_lo) inc_b = inc_lo;
    if (inc_a > inc_hi) inc_a = inc_hi;
    if (inc_b > inc_hi) inc_b = inc_hi;
    const float f0 = (float)inc_b * fs * kInv2To32;

    const float A = clamp01(b.a1), B = clamp01(b.b1), C = clamp01(b.c1);
    float v = C;
    if (v < 1.0e-4f) v = 0.0f;   // the smoothed macro only creeps towards 0; this is below -150 dB

    // The synth starts every block where the last one ended, and moves pitch
    // and macros only while the voice is silent (its envelope below 1e-4).  A
    // block that starts anywhere else is a silent voice the synth has
    // re-aimed: it takes every setting at once instead of sweeping from the
    // old ones, and the phases restart as after reset(), so a note from
    // silence always starts in sine phase (the band's lowest peak), slept or
    // not.  A note struck while the last one still sounds keeps every ramp.
    const bool jumped = primed_ && (b.inc0 != prev_inc_ || clamp01(b.a0) != prev_a_ ||
                                    clamp01(b.b0) != prev_b_ || clamp01(b.c0) != prev_c_);
    const bool snap = !primed_ || jumped;
    if (jumped) phi_ = psi_ = 0;
    primed_ = true;
    prev_inc_ = b.inc1;
    prev_a_ = A;
    prev_b_ = B;
    prev_c_ = C;

    // ---- 1. LIFT: the lowest harmonic, continuous ----------------------------
    if (A != lift_a_) {   // powf only when LIFT moves
        lift_a_ = A;
        lift_l_ = 1.0f + 15.0f * powf(A, 1.3f);
    }
    float Lt = lift_l_;
    float cap = kLiftCapHz / f0;
    if (cap < 1.0f) cap = 1.0f;
    if (Lt > cap) Lt = cap;
    if (Lt > kMaxL) Lt = kMaxL;
    if (snap) {
        L_ = Lt;
        na_ = (int)Lt;
    }
    const float L0 = L_;
    int na = na_ < 1 ? 1 : (na_ > kMaxNa ? kMaxNa : na_);
    float f = L0 - (float)na;   // the crossfade from DSF(na) to DSF(na + 1)
    while (f > 1.0f && na < kMaxNa) { ++na; f -= 1.0f; }
    while (f < 0.0f && na > 1) { --na; f += 1.0f; }
    const float dL = (Lt - L0) * inv_n;
    int na_lo = (int)(L0 < Lt ? L0 : Lt), na_hi = (int)(L0 > Lt ? L0 : Lt);
    if (na_lo < 1) na_lo = 1;
    if (na_hi > kMaxNa) na_hi = kMaxNa;

    // ---- 2. SHIFT ----------------------------------------------------------------
    const float s = shift_map(B);
    const uint32_t s16 = (uint32_t)(s * 65536.0f + 0.5f);
    const uint32_t sinc_b = shift_inc(inc_b, s16);
    const uint32_t sinc_a = snap ? shift_inc(inc_a, s16) : sinc_;
    // Parked on a plateau, the carrier phase under the band's envelope peak
    // (psi - s phi at phi = 0) is arbitrary: wherever SHIFT left it.  It is
    // inaudible, but it sets the peak: sine phase (0 mod pi) is the lowest,
    // 5 dB under the worst at LIFT 1 and 2 dB at LIFT 4.  Pull it there
    // slowly (every partial moves by at most 0.5 Hz while it settles).
    int32_t park = 0;
    if (!snap && s == s_ && (s == 0.0f || s == 0.5f || s == 1.0f)) {
        const int32_t e2 = (int32_t)((psi_ - shift_inc(phi_, s16)) << 1);   // twice the offset, wrapped
        park = (int32_t)(-0.5f * (float)e2 * k_park_ * inv_n);
    }

    // ---- 3. anti-aliasing, 4. level ------------------------------------------
    const float top = kAliasTop * fs;
    const bool muted = ((float)na_lo + s) * f0 > top;   // even the lowest partial is too high
    float a_t = 0.0f, g_t = 0.0f;
    if (!muted) {
        a_t = 0.82f - 0.12f * A;
        // partials of room between the upper band's first partial and 0.45 fs:
        // a^room <= 0.01 puts the partial there at -40 dB or below
        const float room = (top - ((float)na_hi + 1.0f + s) * f0) / f0;
        if (room < kRoomFree) {
            const float lim = room > 0.05f ? expf(-kLn100 / room) : 0.0f;
            if (a_t > lim) a_t = lim;
        }
        if (a_t > kAmax) a_t = kAmax;
        const float a2 = a_t * a_t;
        // the band's power centroid; loud() tames the ear's 2-5 kHz sensitivity
        const float fc = (Lt + s + a2 / (1.0f - a2)) * f0;
        const float loud = 1.0f / (1.0f + 0.8f * ss((fc - 1000.0f) * (1.0f / 3000.0f)));
        g_t = kGain * sqrtf(1.0f - a2) * loud;
    }
    if (snap) {
        a_ = a_t;
        g_ = g_t;
    }

    // ---- 5. VANISH ---------------------------------------------------------------
    // From 0 to 0.5 the right ear's tone turns in phase by p = pi t, t = ss(2v):
    // L = tone, R = cos(p) tone - sin(p) quad, where quad is the same band in
    // cosine phase.  Both ears keep the whole tone at every v, the interaural
    // phase rises smoothly from 0 to 180 degrees, and the turn ends exactly in
    // the design's N0 S-pi (L = tone, R = -tone, both in sine phase).  (The
    // design's mid -> side crossfade took the tone out of the right ear
    // completely on the way, -26 dB at v = 0.25, and swung the image left.)
    // From 0.5 to 1 the tone fades from both ears (h) and the right ear's
    // noise becomes the all-passed copy.  So, as mid and side:
    //   mid  = (1 - h) [(1 + cos p)/2 tone - sin(p)/2 quad] + gn ((1 - h/2) nz + (h/2) ap)
    //   side = (1 - h) [(1 - cos p)/2 tone + sin(p)/2 quad] + gn (h/2) (nz - ap)
    // The mono sum (a summing speaker) keeps cos(p/2) of the tone: it still
    // dissolves into wind.
    const float t = ss(v * 2.0f), h = ss((v - 0.5f) * 2.0f), gn = kNoise * ss(v * (1.0f / 0.6f));
    const uint32_t tp = (uint32_t)(t * 2147483648.0f);   // p as a phase (t = 1: half a cycle)
    const float sp = t < 1.0f ? sine_lookup(tp) : 0.0f, cp = t < 1.0f ? sine_lookup(tp + kQuarter) : -1.0f;
    const float keep = 1.0f - h;
    const float tm_t = 0.5f * (1.0f + cp) * keep, ts_t = 0.5f * (1.0f - cp) * keep;
    const float qm_t = -0.5f * sp * keep, qs_t = 0.5f * sp * keep;
    const float gA_t = gn * (1.0f - 0.5f * h), gB_t = gn * 0.5f * h;
    if (snap) {
        tm_ = tm_t; ts_ = ts_t; qm_ = qm_t; qs_ = qs_t; gA_ = gA_t; gB_ = gB_t;
        v_ = v;
    }
    const bool noisy = v > 0.0f || v_ > 0.0f;
    const bool turning = qs_t != 0.0f || qs_ != 0.0f;   // the quadrature band is needed (0 < v < 0.5)

    // ---- the tone ------------------------------------------------------------------
    // DSF(m) = sum a^k sin(theta + k phi) = (sin theta - a sin(theta - phi)) / den
    // with theta = m phi + psi.  DSF(na) and DSF(na + 1) share their phases and
    // the denominator, so the LIFT crossfade between them is coherent, and at
    // f = 1 / f = 0 both labels give the identical signal: the block is split
    // wherever L crosses an integer and relabelled there, without a seam.
    // The cosine band (cos theta - a cos(theta - phi)) / den, the same partials
    // turned by 90 degrees, is computed only while VANISH turns the right ear;
    // it waits in side[] (ours to write) until the VANISH pass below.
    uint32_t phi = phi_, psi = psi_, inc = inc_a, sinc = sinc_a + (uint32_t)park;
    const int32_t dinc = (int32_t)(inc_b - inc_a) / (int32_t)n;
    const int32_t dsinc = (int32_t)(sinc_b - sinc_a) / (int32_t)n;
    float a = a_, g = g_;
    const float da = (a_t - a) * inv_n, dg = (g_t - g) * inv_n;
    unsigned i = 0;
    int segs = 0;
    while (i < n) {
        // label the next sample so that its crossfade position stays in 0..1
        float fn = f + dL;
        while (fn > 1.0f && na < kMaxNa) { ++na; f -= 1.0f; fn -= 1.0f; }
        while (fn < 0.0f && na > 1) { --na; f += 1.0f; fn += 1.0f; }
        // samples until L crosses the next integer
        unsigned k = n - i;
        float m = (float)k;
        if (dL > 0.0f) m = (1.0f - f) / dL;
        else if (dL < 0.0f) m = f / -dL;
        if (m < (float)k) k = m > 1.0f ? (unsigned)m : 1u;
        if (++segs > 40) k = n - i;   // never expected: L moves at most 15 harmonics per block
        const uint32_t nm = (uint32_t)na;
        const unsigned end = i + k;
        for (; i < end; ++i) {
            inc += (uint32_t)dinc;
            sinc += (uint32_t)dsinc;
            phi += inc;
            psi += sinc;
            f += dL;
            a += da;
            g += dg;
            const uint32_t th = nm * phi + psi;   // exact harmonic multiples, free wrap-around
            const float sA = sine_lookup(th);
            const float sM = sine_lookup(th - phi);
            const float sB = sine_lookup(th + phi);
            const float cb = sine_lookup(phi + kQuarter);
            const float gd = g / (1.0f + a * (a - 2.0f * cb));   // den >= (1 - a)^2
            const float n0 = sA - a * sM, n1 = sB - a * sA;
            out[i] = gd * (n0 + f * (n1 - n0));
            if (turning) {
                const float cA = sine_lookup(th + kQuarter);
                const float cM = sine_lookup(th - phi + kQuarter);
                const float cB = sine_lookup(th + phi + kQuarter);
                const float q0 = cA - a * cM, q1 = cB - a * cA;
                side[i] = gd * (q0 + f * (q1 - q0));
            }
        }
    }

    // the tone's history, for the picture's wave
    {
        unsigned pos = hist_pos_, left = n;
        const float* src = out;
        while (left > 0) {
            unsigned run = kHist - pos;
            if (run > left) run = left;
            memcpy(hist_ + pos, src, run * sizeof(float));
            pos = (pos + run) & (kHist - 1);
            src += run;
            left -= run;
        }
        hist_pos_ = pos;
    }

    // ---- VANISH: the right ear's phase turn, then Huggins noise ------------------
    if (noisy) {
        float w_end[kStages];
        const bool restart = snap || !noisy_;
        design_stages(f0, n, restart, w_end);
        if (restart) {
            for (int m = 0; m < kStages; ++m) {
                ap_[m].x1 = ap_[m].x2 = ap_[m].y1 = ap_[m].y2 = 0.0f;
                ap_[m].w = w_end[m];
            }
        }
        float tm = tm_, ts = ts_, qm = qm_, qs = qs_, gA = gA_, gB = gB_;
        const float dtm = (tm_t - tm) * inv_n, dts = (ts_t - ts) * inv_n;
        const float dqm = (qm_t - qm) * inv_n, dqs = (qs_t - qs) * inv_n;
        const float dgA = (gA_t - gA) * inv_n, dgB = (gB_t - gB) * inv_n;
        AllPass p0 = ap_[0], p1 = ap_[1], p2 = ap_[2];
        const float dw0 = (w_end[0] - p0.w) * inv_n, dw1 = (w_end[1] - p1.w) * inv_n,
                    dw2 = (w_end[2] - p2.w) * inv_n;
        uint32_t r = rng_.state;
        for (unsigned j = 0; j < n; ++j) {
            tm += dtm; ts += dts; qm += dqm; qs += dqs; gA += dgA; gB += dgB;
            p0.w += dw0; p1.w += dw1; p2.w += dw2;
            r = r * 1664525u + 1013904223u;
            const float nz = (float)(int32_t)r * (1.0f / 2147483648.0f);
            float x = nz, y;
            y = p0.a2 * (x - p0.y2) + p0.a1 * (p0.x1 - p0.y1) + p0.x2;
            p0.x2 = p0.x1; p0.x1 = x; p0.y2 = p0.y1; p0.y1 = y;
            x += p0.w * (y - x);
            y = p1.a2 * (x - p1.y2) + p1.a1 * (p1.x1 - p1.y1) + p1.x2;
            p1.x2 = p1.x1; p1.x1 = x; p1.y2 = p1.y1; p1.y1 = y;
            x += p1.w * (y - x);
            y = p2.a2 * (x - p2.y2) + p2.a1 * (p2.x1 - p2.y1) + p2.x2;
            p2.x2 = p2.x1; p2.x1 = x; p2.y2 = p2.y1; p2.y1 = y;
            x += p2.w * (y - x);
            const float tone = out[j];
            const float quad = turning ? side[j] : 0.0f;
            out[j] = tm * tone + qm * quad + gA * nz + gB * x;
            side[j] = ts * tone + qs * quad + gB * (nz - x);
        }
        p0.w = w_end[0]; p1.w = w_end[1]; p2.w = w_end[2];
        ap_[0] = p0; ap_[1] = p1; ap_[2] = p2;
        rng_.state = r;
    } else if (noisy_) {
        for (int m = 0; m < kStages; ++m) ap_[m].x1 = ap_[m].x2 = ap_[m].y1 = ap_[m].y2 = 0.0f;
    }
    noisy_ = noisy;

    // ---- state back, with one guard ---------------------------------------------------
    phi_ = phi;
    psi_ = psi;
    sinc_ = sinc_b;
    na_ = na;
    L_ = Lt;
    a_ = a_t;
    g_ = g_t;
    s_ = s;
    muted_ = muted;
    v_ = v;
    tm_ = tm_t; ts_ = ts_t; qm_ = qm_t; qs_ = qs_t; gA_ = gA_t; gB_ = gB_t;
    // one sum of magnitudes catches a NaN, an Inf or a runaway anywhere in the state
    float mag = fabsf(L_) + fabsf(a_) + fabsf(g_);
    for (int m = 0; m < kStages; ++m)
        mag += fabsf(ap_[m].x1) + fabsf(ap_[m].x2) + fabsf(ap_[m].y1) + fabsf(ap_[m].y2) + fabsf(ap_[m].a1) +
               fabsf(ap_[m].a2) + fabsf(ap_[m].w);
    if (!sane(mag)) {   // never expected: start over cleanly with the next block
        for (int m = 0; m < kStages; ++m) {
            ap_[m].x1 = ap_[m].x2 = ap_[m].y1 = ap_[m].y2 = 0.0f;
            ap_[m].a1 = ap_[m].a2 = ap_[m].w = 0.0f;
        }
        fh_ = -1.0f;
        na_ = 1;
        L_ = 1.0f;
        a_ = 0.8f;
        g_ = 0.0f;
        primed_ = false;
    }

    // ---- the picture, about 30 times a second (counted in samples) --------------
    vis_env_ += ((b.gate ? 1.0f : 0.0f) - vis_env_) * (b.gate ? k_vis_att_ : k_vis_rel_);
    scope_count_ += n;
    const unsigned period = (unsigned)(fs * (1.0f / 30.0f));
    if (scope_count_ >= period) {
        scope_count_ -= period;
        if (scope_count_ >= period) scope_count_ = 0;
        publish_scope(inc_b);
    }
}

void GhostEngine::publish_scope(uint32_t inc) {
    const float vis = clamp01(vis_env_);
    const float v = v_;
    // the tone's share of the mid signal: cos(p/2) (1 - h) while VANISH turns the right ear
    const float share = muted_ ? 0.0f : clamp01(sqrtf(tm_ * tm_ + qm_ * qm_));

    // ---- the harmonic ladder: one new column, rows = harmonics 1..16 -----------
    // Partial k sits at harmonic na + k + s with weight (1 - f) a^k + f a^(k-1)
    // (the LIFT crossfade), split between two rows when SHIFT is off the grid,
    // scaled by the tone's share of the mid signal (VANISH fades the ladder).
    float* col = ladder_ + grid_col_ * kGridH;
    for (int r = 0; r < kGridH; ++r) col[r] = 0.0f;
    if (share * vis > 0.0f) {
        const float a = clamp01(a_);
        const float f = clamp01(L_ - (float)na_);
        const float w0 = 1.0f - f, w1 = (1.0f - f) * a + f;
        const float inv_wmax = 1.0f / (w0 > w1 ? w0 : w1);
        float ak = 1.0f, akm1 = 0.0f;   // a^k, a^(k-1)
        for (int k = 0; k <= kGridH; ++k) {
            const float p = (float)(na_ + k) + s_;
            if (p >= (float)(kGridH + 1)) break;
            const float w = (1.0f - f) * ak + f * akm1;
            akm1 = ak;
            ak *= a;
            const int r = (int)p;   // harmonic number of the row below (1-based)
            const float fr = p - (float)r;
            if (r < 1) continue;
            if (r <= kGridH) col[r - 1] += w * (1.0f - fr);
            if (r + 1 <= kGridH) col[r] += w * fr;
        }
        for (int r = 0; r < kGridH; ++r) col[r] = sqrtf(clamp01(col[r] * inv_wmax)) * share * vis;
    }
    // past VANISH 0.5 the noise takes over: sparse random speckle
    const float hn = ss((v - 0.5f) * 2.0f) * vis;
    if (hn > 0.0f) {
        for (int r = 0; r < kGridH; ++r) {
            if (scope_rng_.unit() < 0.3f * hn) {
                const float sp = hn * (0.25f + 0.5f * scope_rng_.unit());
                if (sp > col[r]) col[r] = sp;
            }
        }
    }
    grid_col_ = (grid_col_ + 1) % kGridW;   // now the oldest column
    sd_.gw = kGridW;
    sd_.gh = kGridH;
    for (int gx = 0; gx < kGridW; ++gx) {
        const float* c = ladder_ + ((grid_col_ + gx) % kGridW) * kGridH;
        for (int gy = 0; gy < kGridH; ++gy) sd_.grid[gy * kGridW + gx] = c[kGridH - 1 - gy];   // top row = h16
    }

    // ---- the ghost line: the note you hear, on the bottom row (harmonic 1),
    // drawn where LIFT leaves no energy.  At the SHIFT middle detent with low
    // LIFT it drops below the ladder (the phantom octave below); VANISH
    // scatters it.
    const float det = clamp01(1.0f - fabsf(s_ - 0.5f) * 4.0f);
    const float low = clamp01((7.0f - L_) * 0.2f);
    const float heard = 1.0f - 0.5f * det * low;   // the heard pitch, in harmonics of f0
    const float base = (heard - 0.5f) / (float)kGridH;
    const float scatter = 0.15f * v;
    if (vis > 0.05f) {
        for (int j = 0; j < kDots; ++j) {
            sd_.pts[2 * j] = ((float)j + 0.5f) * (1.0f / (float)kDots);
            sd_.pts[2 * j + 1] = clamp01(base + scatter * scope_rng_.bipolar());
        }
        sd_.npts = kDots;
    } else {
        sd_.npts = 0;
    }
    sd_.joined = false;

    // ---- the wave: the last two periods of f0 from the tone's history, aligned
    // on the note phase's wrap (the band's envelope peaks at phi = 0), so the
    // picture stands still: a fast carrier inside a once-per-period envelope.
    // The window reaches back + 2.5 periods (back < 1 period): two periods fit
    // the 4096-sample history down to 37.7 Hz, one period down to 26.9 Hz;
    // below that the whole history is shown, unaligned.
    const float P = kTwoTo32 / (float)inc;            // samples per period
    const float back = (float)phi_ / (float)inc;      // samples since phi wrapped
    const float zero = (float)hist_pos_ - 1.0f - back;
    const float room = (float)(kHist - 4);
    float start, span;
    if (3.5f * P < room) { start = zero - 2.5f * P; span = 2.0f * P; }
    else if (2.5f * P < room) { start = zero - 1.5f * P; span = P; }
    else { start = (float)hist_pos_ - room; span = room - 1.0f; }
    float mx = 0.0f;
    for (int j = 0; j < 256; ++j) {
        const float pos = start + span * (float)j * (1.0f / 255.0f);
        const float fl = floorf(pos);
        const int ip = (int)fl;
        const float fr = pos - fl;
        const float x0 = hist_[(unsigned)ip & (kHist - 1)], x1 = hist_[(unsigned)(ip + 1) & (kHist - 1)];
        float x = x0 + (x1 - x0) * fr;
        if (!sane(x)) x = 0.0f;
        sd_.wave[j] = x;
        const float ax = fabsf(x);
        if (ax > mx) mx = ax;
    }
    const float k = mx > 1.0e-4f ? 0.92f / mx * share * vis : 0.0f;
    for (int j = 0; j < 256; ++j) sd_.wave[j] *= k;
    sd_.nwave = 256;
    scope_.publish(sd_);
}

}  // namespace fr

#include "audio/eng_wires.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "audio/tables.h"

// The three wires run as lanes of one NEON vector (WIRES_SCALAR forces the
// portable loop, which computes the same operations in the same order).
#if (defined(__ARM_NEON__) || defined(__ARM_NEON)) && !defined(WIRES_SCALAR)
#include <arm_neon.h>
#define WIRES_NEON 1
#endif

namespace fr {

namespace {

const float kPi = 3.14159265f;
const float kTwoPi = 6.28318531f;
const float kTwoTo32 = 4294967296.0f;
const float kInv2To32 = 1.0f / 4294967296.0f;

// The wires, as validated in the designer's model (wires5.py, wires_engine.py).
const float kBeta[3] = {0.0731f, 0.0937f, 0.1173f};   // wake positions from the bridge (no shared nodes)
const float kBetaMin = 0.025f, kBetaMax = 0.35f;     // a wake point outside walks home
const float kQuietE = 1.0e-6f;    // smoothed vs^2 below which a wire counts as silent
const float kDetune[3] = {1.0f, 1.0017f, 0.9983f};    // 0, +2.9, -2.9 cents
const float kEps = 0.3f;          // van der Pol damping
const float kCouple = 0.6f;       // the wake is driven by the string's acceleration
const float kLiftG = 0.02f;       // lift (injection) gain
const float kInvVmax2 = 16.0f;    // lift saturation, vmax = 0.25
const float kLossA = 0.12f;       // loss low-pass pole: lpz += (x - lpz) * 0.88
const float kRhoK = -1.7269388f;  // ln(10^-3) / T60, T60 = 4 s: rho = exp(kRhoK / f0) per round trip
const float kEnergyTau = 500.0f;  // samples (11 ms): the lift's energy follower
// The discrete wake (semi-implicit Euler, damping clamped) runs sharp as its
// coefficient grows: +1.6 % at 1 kHz, +6.4 % at 3 kHz, +12 % at 5 kHz, and
// above about 6.5 kHz it snaps to fs/6 and then to fs/4 with q pinned at the
// clamp.  So the coefficient is pre-compensated (the free wake then runs
// within 0.5 % of its target from 100 Hz to 6 kHz) and shedding is capped
// at 0.13 fs (5.7 kHz) instead of 0.25 fs.
const float kShedMax = 0.13f;
const float kWarp1 = 0.10935f, kWarp2 = 0.06184f;
const float kGateFall = 0.05f;    // s: after release the wind stops and the wires ring on
const float kBurstTime = 0.012f;  // s of trigger noise (a gust that starts the singing)
const float kBurstAmp = 0.05f;
// Output: an instant-attack peak normaliser.  The design's 0.75 put the lab
// tour at -14.6..-15.9 dB; 0.95 puts it with the other engines.  The floor
// keeps the design's largest gain (x4.2), so unlocked wind stays as much
// quieter as designed.
const float kOutPeak = 0.95f;
const float kPkFloor = 0.228f;
const float kPkRelease = 0.5f;    // s
// The whistle takes over from MIDI 89 (1397 Hz), fully at MIDI 95.
const float kWhistleLo = 1396.913f;
// Memory pressure: the loudness 6 s ago against its long-term mean.
const float kMemDelay = 6.0f;
const float kMemTau = 0.03f;      // s, loudness follower
const float kMemMeanTau = 6.0f;   // s, long-term mean

inline float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }   // NaN -> 0
inline float clampf(float v, float lo, float hi) { return v > lo ? (v < hi ? v : hi) : lo; }
inline bool sane(float v) { return v > -1.0e4f && v < 1.0e4f; }   // false for NaN
inline bool differs(float x, float y) { return x < y || x > y; }   // never true for NaN

// Neck round trip (samples) as the loop wants it: Q16.16, minus 0.5, so that
// D = x >> 16 is the integer delay and the allpass covers the rest (0.5..1.5).
inline int32_t neck_fixed(float ln) {
    ln = clampf(ln, 2.0f, (float)(2048 - 8));
    return (int32_t)(ln * 65536.0f + 0.5f) - 32768;
}

// One wire over m samples: the bowed-string waveguide split at the wake, the
// wake oscillator, the lift.  out/qs/nz are interleaved by 4 (the wire's lane).
template <bool kNoisy>
void wire_pass(float* nb, float* bb, unsigned w, unsigned m, const float* eta_tab, float* st,
               int32_t* lnm_io, int32_t dln, unsigned lb, float c2, float epsc, float ac, float nrho,
               float dlift, const float* nz, float* xo, float* qo) {
    float apy = st[1], lpz = st[2], q = st[3], u = st[4], vprev = st[5], lift = st[6];
    float s2 = st[7];
    int32_t lnm = *lnm_io;
    for (unsigned i = 0; i < m; ++i) {
        lnm += dln;
        const unsigned d = (unsigned)(lnm >> 16);
        const float eta = eta_tab[(lnm >> 6) & 1023];
        // nut side: lossless fractional delay (first-order Thiran allpass).
        // Its previous input is re-read at the current integer delay, so a
        // change of D (a glide) neither repeats nor skips a sample of the
        // allpass input; while D holds it is the previous xn, as before.
        const float xn = nb[(w - d) & 2047u];
        const float xp = nb[(w - 1u - d) & 2047u];
        const float ap = eta * (xn - apy) + xp;
        apy = ap;
        // bridge side: loss low-pass and reflection
        const float xb = bb[(w - lb) & 2047u];
        lpz += (xb - lpz) * (1.0f - kLossA);
        const float bridge = nrho * lpz;
        // string velocity at the wake, and its change (the acceleration)
        const float vs = bridge - ap;
        const float acc = vs - vprev;
        vprev = vs;
        s2 += vs * vs;
        // the wake (van der Pol), damping and state clamped (stable to Nyquist)
        float dmp = epsc * (q * q - 1.0f);
        dmp = dmp < 1.0f ? (dmp > -0.3f ? dmp : -0.3f) : 1.0f;
        u += ac * acc - c2 * q - dmp * u;
        u = u < 8.0f ? (u > -8.0f ? u : -8.0f) : 8.0f;
        q += u;
        q = q < 4.0f ? (q > -4.0f ? q : -4.0f) : 4.0f;
        // the lift drives the string at the wake point
        lift += dlift;
        float inj = lift * q;
        if (kNoisy) inj += nz[4 * i];
        nb[w] = bridge + inj;
        bb[w] = inj - ap;
        w = (w + 1) & 2047u;
        xo[4 * i] = xb;
        qo[4 * i] = q;
    }
    st[1] = apy; st[2] = lpz; st[3] = q; st[4] = u; st[5] = vprev; st[6] = lift;
    st[7] = s2;
    *lnm_io = lnm;
}

// Band-pass with a 0 dB peak and zeros at DC and Nyquist (the whistle's
// breath): y = b0 (x - x2) + a1 y1 - a2 y2.  (A resonator without the zeros
// let the noise through at -16 dB all the way down, a broadband floor under
// the whistle.)
inline void design_bp(float fc, float bw, float rate, float* a1, float* a2, float* b0) {
    const float w0 = kTwoPi * fc / rate;
    const float alpha = sinf(w0) * 0.5f * bw / fc;   // sin(w0) / (2 Q), Q = fc / bw
    const float inv = 1.0f / (1.0f + alpha);
    *b0 = alpha * inv;
    *a1 = 2.0f * cosf(w0) * inv;
    *a2 = (1.0f - alpha) * inv;
}

}  // namespace

WiresEngine::WiresEngine()
    : rate_(44100.0f), mem_(NULL), lines_(NULL), w_(0), primed_(false), last_inc1_(0), last_a1_(0.0f), last_b1_(0.0f),
      last_c1_(0.0f), last_gate_(false), dirty_(false), burst_(0),
      gate_lvl_(0.0f), energy_k_(0.06f), gust_(0.0f), gust_tgt_(0.0f), gust_t0_(0), gust_next_(0), mem_pow_(0.0f),
      mem_mean_(-1.0f), mem_k_(0.00076f),
      pk_(0.0f), pk_rel_(0.99995f), bp_y1_(0.0f), bp_y2_(0.0f), bp_x1_(0.0f), bp_x2_(0.0f), xf_(0.0f), scope_count_(0), frame_pos_(0), clock_(0),
      strobe_x_(0.0f), strobe_ph_(0.0f), wave_pk_(0.0f), street_x_(0.0f), spin_(0.0f), vis_env_(0.0f), col_tick_(0),
      grid_col_(0) {
    for (int j = 0; j < 4; ++j) {
        apy_[j] = lpz_[j] = q_[j] = u_[j] = vprev_[j] = e_[j] = lift_[j] = 0.0f;
        c2_[j] = epsc_[j] = ac_[j] = nrho_[j] = dlift_[j] = s2_[j] = 0.0f;
        wind_[j] = 1.0f;
        nsamp_[j] = 300.0f;
        lnm_[j] = 0;
        lb_[j] = 1;
        walk_[j] = false;
        dln_[j] = 0;
    }
    for (int j = 0; j < 3; ++j) {
        wph_[j] = winc_[j] = 0;
        wk_[j] = 0;
        cross_n_[j] = 0;
        cross_first_[j] = cross_last_[j] = 0;
        qsign_[j] = 0;
        hrate_[j] = 0.0f;
        xb2_[j] = 0.0f;
    }
    rng_.state = 0x57495245u;   // "WIRE"
    noise_rng_.state = 0x41454F4Cu;
    memset(xb_, 0, sizeof(xb_));
    memset(noise_, 0, sizeof(noise_));
    memset(qs_, 0, sizeof(qs_));
    memset(hist_, 0, sizeof(hist_));
    memset(&sd_, 0, sizeof(sd_));
    for (int i = 0; i < kEta; ++i) {
        const float f = 0.5f + ((float)i + 0.5f) / (float)kEta;   // the fraction 0.5..1.5
        eta_tab_[i] = (1.0f - f) / (1.0f + f);
    }
}

WiresEngine::~WiresEngine() { free(lines_); }

bool WiresEngine::init(float rate, unsigned max_frames) {
    (void)max_frames;   // longer blocks are split into kChunk pieces
    if (!lines_) {
        lines_ = (float*)calloc((size_t)kWires * 2 * kLine, sizeof(float));
        if (!lines_) return false;
        dirty_ = true;   // reset() below writes every page now, not on the audio thread
    }
    reset(rate);
    return true;
}

void WiresEngine::reset(float rate) {
    rate_ = rate > 1000.0f ? rate : 44100.0f;
    // The strings may still ring internally after the synth went to sleep:
    // a new note must not resume an old one.  48 KB, only if anything played.
    if (lines_ && dirty_) memset(lines_, 0, sizeof(float) * kWires * 2 * kLine);
    dirty_ = false;
    w_ = 0;
    for (int j = 0; j < 4; ++j) {
        apy_[j] = lpz_[j] = q_[j] = u_[j] = vprev_[j] = e_[j] = lift_[j] = 0.0f;
        s2_[j] = dlift_[j] = 0.0f;
        dln_[j] = 0;
    }
    energy_k_ = 1.0f - expf(-(float)kLiftStep / kEnergyTau);
    mem_k_ = 1.0f - expf(-1.0f / (kMemTau * rate_));
    pk_rel_ = expf(-1.0f / (kPkRelease * rate_));
    for (int j = 0; j < 4; ++j) walk_[j] = false;
    for (int j = 0; j < 3; ++j) {
        wph_[j] = 0;
        winc_[j] = 0;
        wk_[j] = 0;
        // the last note's wake rates (they steer the whistle's partials and
        // the picture) and its crossing counters and levels
        hrate_[j] = 0.0f;
        cross_n_[j] = 0;
        cross_first_[j] = cross_last_[j] = clock_;
        qsign_[j] = 0;
        xb2_[j] = 0.0f;
    }
    frame_pos_ = 0;
    burst_ = 0;
    gate_lvl_ = 0.0f;
    pk_ = 0.0f;
    bp_y1_ = bp_y2_ = bp_x1_ = bp_x2_ = 0.0f;
    xf_ = 0.0f;
    primed_ = false;   // the first block places the wake points and starts the wakes
    vis_env_ = 0.0f;
    // The gusts and the memory follower are weather: they carry on.
}

float WiresEngine::memory_pressure(unsigned n) {
    const MemoryRing* m = mem_;
    const unsigned delay = (unsigned)(kMemDelay * rate_);
    if (!m || !m->data || m->filled < delay + n || m->mask + 1u < delay + n) return 0.0f;
    const float* d = m->data;
    const unsigned mask = m->mask;
    const unsigned start = (m->write - delay - n) & mask;
    // the loudness, followed per sample (so block sizes do not matter); the
    // first reading starts the follower at the window's mean power, or the
    // mean would be seeded low and m would sit near +1 for seconds
    const float k = mem_k_;
    float p = mem_pow_;
    if (mem_mean_ < 0.0f) {
        float acc = 0.0f;
        for (unsigned i = 0; i < n; ++i) {
            const float v = d[(start + i) & mask];
            acc += v * v;
        }
        p = acc / (float)n;
    }
    for (unsigned i = 0; i < n; ++i) {
        const float v = d[(start + i) & mask];
        p += (v * v - p) * k;
    }
    if (!(p < 100.0f && p >= 0.0f)) return 0.0f;   // garbage (or NaN) in the ring: ignore it
    mem_pow_ = p;
    const float r = sqrtf(p);
    if (mem_mean_ < 0.0f) mem_mean_ = r;   // the first reading starts the mean
    mem_mean_ += (r - mem_mean_) * (1.0f - expf(-(float)n / (kMemMeanTau * rate_)));
    if (!(mem_mean_ > 1.0e-4f)) return 0.0f;
    return clampf(r / mem_mean_ - 1.0f, -1.0f, 1.0f);
}

#ifdef WIRES_NEON
// The three wires as lanes 0-2 (lane 3 idles on zero coefficients).  The
// delay lines are read and written with single-lane loads and stores; the
// clamps are vmin/vmax, so nothing waits for a float compare.
void WiresEngine::run_wires(unsigned off, unsigned m, bool noisy) {
    float* const nb0 = lines_;
    float* const bb0 = lines_ + kLine;
    float* const nb1 = lines_ + 2 * kLine;
    float* const bb1 = lines_ + 3 * kLine;
    float* const nb2 = lines_ + 4 * kLine;
    float* const bb2 = lines_ + 5 * kLine;
    float32x4_t apy = vld1q_f32(apy_), lpz = vld1q_f32(lpz_);
    float32x4_t q = vld1q_f32(q_), u = vld1q_f32(u_), vprev = vld1q_f32(vprev_);
    float32x4_t lift = vld1q_f32(lift_), s2 = vld1q_f32(s2_);
    const float32x4_t c2 = vld1q_f32(c2_), epsc = vld1q_f32(epsc_), ac = vld1q_f32(ac_);
    const float32x4_t nrho = vld1q_f32(nrho_), dlift = vld1q_f32(dlift_);
    const float32x4_t klp = vdupq_n_f32(1.0f - kLossA), one = vdupq_n_f32(1.0f);
    const float32x4_t dlo = vdupq_n_f32(-0.3f), ulo = vdupq_n_f32(-8.0f), uhi = vdupq_n_f32(8.0f);
    const float32x4_t qlo = vdupq_n_f32(-4.0f), qhi = vdupq_n_f32(4.0f);
    int32_t l0 = lnm_[0], l1 = lnm_[1], l2 = lnm_[2];
    const int32_t dl0 = dln_[0], dl1 = dln_[1], dl2 = dln_[2];
    const unsigned lb0 = (unsigned)lb_[0], lb1 = (unsigned)lb_[1], lb2 = (unsigned)lb_[2];
    const float* const et = eta_tab_;
    unsigned w = w_;
    float32x4_t xn = vdupq_n_f32(0.0f), xp = xn, eta = xn, xb = xn;
    float* const xbo = xb_ + 4 * off;
    float* const qso = qs_ + 4 * off;
    const float* const nzo = noise_ + 4 * off;
    for (unsigned i = 0; i < m; ++i) {
        l0 += dl0;
        l1 += dl1;
        l2 += dl2;
        const unsigned r0 = w - (unsigned)(l0 >> 16), r1 = w - (unsigned)(l1 >> 16), r2 = w - (unsigned)(l2 >> 16);
        xn = vld1q_lane_f32(nb0 + (r0 & kMask), xn, 0);
        xn = vld1q_lane_f32(nb1 + (r1 & kMask), xn, 1);
        xn = vld1q_lane_f32(nb2 + (r2 & kMask), xn, 2);
        // the allpass's previous input, re-read at the current integer delay
        xp = vld1q_lane_f32(nb0 + ((r0 - 1u) & kMask), xp, 0);
        xp = vld1q_lane_f32(nb1 + ((r1 - 1u) & kMask), xp, 1);
        xp = vld1q_lane_f32(nb2 + ((r2 - 1u) & kMask), xp, 2);
        eta = vld1q_lane_f32(et + ((l0 >> 6) & 1023), eta, 0);
        eta = vld1q_lane_f32(et + ((l1 >> 6) & 1023), eta, 1);
        eta = vld1q_lane_f32(et + ((l2 >> 6) & 1023), eta, 2);
        xb = vld1q_lane_f32(bb0 + ((w - lb0) & kMask), xb, 0);
        xb = vld1q_lane_f32(bb1 + ((w - lb1) & kMask), xb, 1);
        xb = vld1q_lane_f32(bb2 + ((w - lb2) & kMask), xb, 2);
        const float32x4_t ap = vmlaq_f32(xp, eta, vsubq_f32(xn, apy));
        apy = ap;
        lpz = vmlaq_f32(lpz, vsubq_f32(xb, lpz), klp);
        const float32x4_t bridge = vmulq_f32(nrho, lpz);
        const float32x4_t vs = vsubq_f32(bridge, ap);
        const float32x4_t acc = vsubq_f32(vs, vprev);
        vprev = vs;
        s2 = vmlaq_f32(s2, vs, vs);
        float32x4_t dmp = vmulq_f32(epsc, vsubq_f32(vmulq_f32(q, q), one));
        dmp = vminq_f32(vmaxq_f32(dmp, dlo), one);
        float32x4_t t = vmlsq_f32(vmulq_f32(ac, acc), c2, q);
        t = vmlsq_f32(t, dmp, u);
        u = vminq_f32(vmaxq_f32(vaddq_f32(u, t), ulo), uhi);
        q = vminq_f32(vmaxq_f32(vaddq_f32(q, u), qlo), qhi);
        lift = vaddq_f32(lift, dlift);
        float32x4_t inj = vmulq_f32(lift, q);
        if (noisy) inj = vaddq_f32(inj, vld1q_f32(nzo + 4 * i));
        const float32x4_t tn = vaddq_f32(bridge, inj);
        const float32x4_t tb = vsubq_f32(inj, ap);
        vst1q_lane_f32(nb0 + w, tn, 0);
        vst1q_lane_f32(nb1 + w, tn, 1);
        vst1q_lane_f32(nb2 + w, tn, 2);
        vst1q_lane_f32(bb0 + w, tb, 0);
        vst1q_lane_f32(bb1 + w, tb, 1);
        vst1q_lane_f32(bb2 + w, tb, 2);
        vst1q_f32(xbo + 4 * i, xb);
        vst1q_f32(qso + 4 * i, q);
        w = (w + 1) & kMask;
    }
    vst1q_f32(apy_, apy);
    vst1q_f32(lpz_, lpz);
    vst1q_f32(q_, q);
    vst1q_f32(u_, u);
    vst1q_f32(vprev_, vprev);
    vst1q_f32(lift_, lift);
    vst1q_f32(s2_, s2);
    lnm_[0] = l0;
    lnm_[1] = l1;
    lnm_[2] = l2;
    w_ = w;
}
#else
void WiresEngine::run_wires(unsigned off, unsigned m, bool noisy) {
    for (int j = 0; j < kWires; ++j) {
        float* nb = lines_ + (size_t)(2 * j) * kLine;
        float* bb = nb + kLine;
        float st[8] = {0.0f, apy_[j], lpz_[j], q_[j], u_[j], vprev_[j], lift_[j], s2_[j]};
        if (noisy)
            wire_pass<true>(nb, bb, w_, m, eta_tab_, st, &lnm_[j], dln_[j], (unsigned)lb_[j], c2_[j], epsc_[j],
                            ac_[j], nrho_[j], dlift_[j], noise_ + 4 * off + j, xb_ + 4 * off + j, qs_ + 4 * off + j);
        else
            wire_pass<false>(nb, bb, w_, m, eta_tab_, st, &lnm_[j], dln_[j], (unsigned)lb_[j], c2_[j], epsc_[j],
                             ac_[j], nrho_[j], dlift_[j], noise_ + 4 * off + j, xb_ + 4 * off + j, qs_ + 4 * off + j);
        apy_[j] = st[1]; lpz_[j] = st[2]; q_[j] = st[3]; u_[j] = st[4];
        vprev_[j] = st[5]; lift_[j] = st[6]; s2_[j] = st[7];
    }
    w_ = (w_ + m) & kMask;
}
#endif

// Rising zero crossings of each wake, with the first and last one's time in
// its measuring window.  A Schmitt trigger (armed below -0.5, counted above +0.5; the
// limit cycle swings +-2) ignores the small wiggles the string's
// acceleration adds near zero.  Integer compares on the float bits: no VFP
// compare stalls.
void WiresEngine::count_crossings(unsigned m, uint32_t clock0) {
    for (int j = 0; j < kWires; ++j) {
        uint32_t armed = qsign_[j];
        int cn = cross_n_[j];
        uint32_t cf = cross_first_[j], cl = cross_last_[j];
        const float* qp = qs_ + j;
        for (unsigned i = 0; i < m; ++i) {
            uint32_t bits;
            memcpy(&bits, qp + 4 * i, sizeof(bits));
            const uint32_t neg = bits > 0xBF000000u ? 1u : 0u;            // q < -0.5
            const uint32_t pos = (int32_t)bits > 0x3F000000 ? 1u : 0u;    // q > +0.5
            if (armed & pos) {
                const uint32_t t = clock0 + i;
                if (cn == 0) cf = t;
                cl = t;
                ++cn;
            }
            armed = (armed & (pos ^ 1u)) | neg;
        }
        qsign_[j] = armed;
        cross_n_[j] = cn;
        cross_first_[j] = cf;
        cross_last_[j] = cl;
    }
}

// Every 32 samples of the clock, whatever the block sizes: the energy
// follower takes the step's mean vs^2, and the lift (saturating with it)
// gets a new target, reached by a ramp over the next 32 samples.  After
// release the wind stops within 50 ms.
void WiresEngine::lift_update(bool gate) {
    if (gate) {
        gate_lvl_ = 1.0f;
    } else {
        gate_lvl_ -= (float)kLiftStep / (kGateFall * rate_);
        if (gate_lvl_ < 0.0f) gate_lvl_ = 0.0f;
    }
    for (int j = 0; j < kWires; ++j) {
        e_[j] += (s2_[j] * (1.0f / (float)kLiftStep) - e_[j]) * energy_k_;
        s2_[j] = 0.0f;
        const float lt = kLiftG / (1.0f + e_[j] * kInvVmax2) * gate_lvl_;
        dlift_[j] = (lt - lift_[j]) * (1.0f / (float)kLiftStep);
    }
}

// The whistle for one chunk: one sine per wire at its harmonic, plus breath.
void WiresEngine::whistle(unsigned m, const Mix& p) {
    uint32_t p0 = wph_[0], p1 = wph_[1], p2 = wph_[2];
    const uint32_t i0 = winc_[0], i1 = winc_[1], i2 = winc_[2];
    float y1 = bp_y1_, y2 = bp_y2_, x1 = bp_x1_, x2 = bp_x2_;
    uint32_t lcg = noise_rng_.state;
    for (unsigned i = 0; i < m; ++i) {
        p0 += i0;
        p1 += i1;
        p2 += i2;
        const float s0 = sine_lookup(p0), s1 = sine_lookup(p1), s2 = sine_lookup(p2);
        lcg = lcg * 1664525u + 1013904223u;
        const float nz = (float)(int32_t)lcg * (1.0f / 2147483648.0f);
        const float bp = p.bb0 * (nz - x2) + p.ba1 * y1 - p.ba2 * y2;
        x2 = x1;
        x1 = nz;
        y2 = y1;
        y1 = bp;
        wm_[i] = (s0 + s1 + s2) * (1.0f / 3.0f) + p.breath * bp;
        ws_[i] = (p.pan1 * s1 + p.pan2 * s2) * (1.0f / 3.0f);
    }
    wph_[0] = p0;
    wph_[1] = p1;
    wph_[2] = p2;
    bp_y1_ = y1;
    bp_y2_ = y2;
    bp_x1_ = x1;
    bp_x2_ = x2;
    noise_rng_.state = lcg;
}

// One chunk of output: the wires' sum and spread, the crossfade to the
// whistle, and the instant-attack peak normaliser kOutPeak / max(pk, kPkFloor).
// Returns the last sample's gain.
float WiresEngine::mix(float* o, float* s, unsigned m, const Mix& p, float* xf_io, float* pk_io) {
    float xf = *xf_io, pk = *pk_io;
    float g = kOutPeak / (pk > kPkFloor ? pk : kPkFloor);
    float e0 = xb2_[0], e1 = xb2_[1], e2 = xb2_[2];
    unsigned i = 0;
#ifdef WIRES_NEON
    // Four samples at a time.  The follower pk[i] = max(|y[i]|, rel * pk[i-1])
    // unrolls into a prefix maximum with decay: two shifted maxima within the
    // group, then the carried peak times rel^1..4.  The gain's division is a
    // reciprocal estimate with two Newton steps (about 22 bits).
    {
        const float rel = p.rel, rel2 = rel * rel;
        const float relp[4] = {rel, rel2, rel2 * rel, rel2 * rel2};
        const float32x4_t vrel = vdupq_n_f32(rel), vrel2 = vdupq_n_f32(rel2), vrelp = vld1q_f32(relp);
        const float32x4_t zero = vdupq_n_f32(0.0f), vfloor = vdupq_n_f32(kPkFloor), vout = vdupq_n_f32(kOutPeak);
        const float32x4_t vp1 = vdupq_n_f32(p.pan1), vp2 = vdupq_n_f32(p.pan2);
        const float dx = p.dxf;
        const float xramp[4] = {dx, 2.0f * dx, 3.0f * dx, 4.0f * dx};
        const float32x4_t vxr = vld1q_f32(xramp);
        float32x4_t ve0 = zero, ve1 = zero, ve2 = zero;
        float32x4_t vpk = vdupq_n_f32(pk), vg = vdupq_n_f32(g);
        for (; i + 4 <= m; i += 4) {
            const float32x4x4_t x = vld4q_f32(xb_ + 4 * i);   // x.val[j]: wire j, samples i..i+3
            float32x4_t y = vaddq_f32(vaddq_f32(x.val[0], x.val[1]), x.val[2]);
            float32x4_t sd = vmlaq_f32(vmulq_f32(vp1, x.val[1]), vp2, x.val[2]);
            ve0 = vmlaq_f32(ve0, x.val[0], x.val[0]);
            ve1 = vmlaq_f32(ve1, x.val[1], x.val[1]);
            ve2 = vmlaq_f32(ve2, x.val[2], x.val[2]);
            if (p.whistle) {
                const float32x4_t vx = vaddq_f32(vdupq_n_f32(xf), vxr);
                y = vmlaq_f32(y, vsubq_f32(vld1q_f32(wm_ + i), y), vx);
                sd = vmlaq_f32(sd, vsubq_f32(vld1q_f32(ws_ + i), sd), vx);
                xf += 4.0f * dx;
            }
            const float32x4_t a = vabsq_f32(y);
            const float32x4_t b = vmaxq_f32(a, vmulq_f32(vextq_f32(zero, a, 3), vrel));
            const float32x4_t c = vmaxq_f32(b, vmulq_f32(vextq_f32(zero, b, 2), vrel2));
            const float32x4_t pv = vmaxq_f32(c, vmulq_f32(vpk, vrelp));
            vpk = vdupq_lane_f32(vget_high_f32(pv), 1);
            const float32x4_t den = vmaxq_f32(pv, vfloor);
            float32x4_t r = vrecpeq_f32(den);
            r = vmulq_f32(vrecpsq_f32(den, r), r);
            r = vmulq_f32(vrecpsq_f32(den, r), r);
            vg = vmulq_f32(r, vout);
            vst1q_f32(o + i, vmulq_f32(y, vg));
            vst1q_f32(s + i, vmulq_f32(sd, vg));
        }
        if (i > 0) {
            pk = vgetq_lane_f32(vpk, 0);
            g = vgetq_lane_f32(vg, 3);
            float32x2_t t = vadd_f32(vget_low_f32(ve0), vget_high_f32(ve0));
            e0 += vget_lane_f32(vpadd_f32(t, t), 0);
            t = vadd_f32(vget_low_f32(ve1), vget_high_f32(ve1));
            e1 += vget_lane_f32(vpadd_f32(t, t), 0);
            t = vadd_f32(vget_low_f32(ve2), vget_high_f32(ve2));
            e2 += vget_lane_f32(vpadd_f32(t, t), 0);
            if (!p.whistle) xf += (float)i * dx;
        }
    }
#endif
    for (; i < m; ++i) {
        const float* x = xb_ + 4 * i;
        float y = x[0] + x[1] + x[2];
        float sd = p.pan1 * x[1] + p.pan2 * x[2];
        e0 += x[0] * x[0];
        e1 += x[1] * x[1];
        e2 += x[2] * x[2];
        xf += p.dxf;
        if (p.whistle) {
            y += (wm_[i] - y) * xf;
            sd += (ws_[i] - sd) * xf;
        }
        const float a = fabsf(y);
        pk *= p.rel;
        if (a > pk) pk = a;
        g = kOutPeak / (pk > kPkFloor ? pk : kPkFloor);
        o[i] = y * g;
        s[i] = sd * g;
    }
    xb2_[0] = e0;
    xb2_[1] = e1;
    xb2_[2] = e2;
    *xf_io = xf;
    *pk_io = pk;
    return g;
}

void WiresEngine::render(float* out, float* side, unsigned n, const EngineBlock& b) {
    if (n == 0) return;
    if (!lines_) {   // init() failed: stay silent
        memset(out, 0, n * sizeof(float));
        return;
    }
    // A new note after a pause that did not put the synth to sleep (it calls
    // reset() only then) starts from silence here too, exactly as after a
    // sleep.  Either the synth re-aimed it (it snaps pitch and macros while
    // its envelope is below 1e-4, so the block's start values differ from the
    // last block's end values), or it follows a release and finds the wires
    // rung down to nothing while no whistle sounds (from MIDI 89 up the old
    // whistle rings on through the release, so a reset would cut an audible
    // tail; from MIDI 95 e_ also stands still).  Otherwise the old note rings on through the
    // coincident partials, the neck is dragged from the old delay within one
    // block, and the normaliser, which holds the old note's peak while the
    // gate is off, lifts the onset x0.5 instead of x4.2.  A note that finds
    // the wires still ringing keeps them.  (NaN never counts as a change.)
    bool quiet = true;
    for (int j = 0; j < kWires; ++j) quiet = quiet && e_[j] < kQuietE;
    if (primed_ && b.trigger &&
        (b.inc0 != last_inc1_ || differs(b.a0, last_a1_) || differs(b.b0, last_b1_) || differs(b.c0, last_c1_) ||
         (!last_gate_ && quiet && xf_ <= 0.0f)))
        reset(rate_);
    last_inc1_ = b.inc1;
    last_a1_ = b.a1;
    last_b1_ = b.b1;
    last_c1_ = b.c1;
    last_gate_ = b.gate;
    dirty_ = true;
    const float fs = rate_;
    const float inv_n = 1.0f / (float)n;

    // ---- pitch: the lines hold 2000 samples (22 Hz) ----
    const float fmin = fs / 2000.0f, fmax = 0.45f * fs;
    const float f0 = clampf((float)b.inc1 * fs * kInv2To32, fmin, fmax);
    const float f0s = clampf((float)b.inc0 * fs * kInv2To32, fmin, fmax);
    const float A = clamp01(b.a1), B = clamp01(b.b1), C = clamp01(b.c1);
    // Legato notes and re-strikes keep the singing wires as they are: only a
    // start from silence restarts the wakes and blows the trigger gust (a gust
    // into a singing string articulated a legato step almost as hard as a
    // detached note).  Wires that have rung down to nothing (quiet, above)
    // count as silence.
    const bool start = !primed_;

    // ---- WIND: harmonic numbers, squeezed below the shedding cap, soft staircase ----
    const float wcap = kShedMax * fs / f0;
    const float wl = 1.0f + 11.0f * A * sqrtf(A);
    const float squeeze = clamp01((wcap / (1.0f + 0.89f * C) - 1.0f) * (1.0f / 11.0f));
    const float wc = 1.0f + (wl - 1.0f) * squeeze;
    const float wn = floorf(wc), wt = wc - wn;
    const float wind = wn + wt - 0.8f * sinf(kTwoPi * wt) * (1.0f / kTwoPi);

    // ---- GUSTS: random targets every 0.3-1.5 s, slewed over 0.25 s; plus the memory ----
    // The gust is a function of the sample clock (targets change at exact
    // clock times, the slew is evaluated at the block's end), so it follows
    // the same path whatever the block sizes: the wires are multistable, and
    // a gust shifted by one block could flip one onto another harmonic.
    const uint32_t tend = clock_ + n;
    const float inv_tau = 1.0f / (0.25f * fs);
    for (int guard = 0; (int32_t)(tend - gust_next_) >= 0 && guard < 8; ++guard) {
        gust_ = gust_tgt_ + (gust_ - gust_tgt_) * expf(-(float)(gust_next_ - gust_t0_) * inv_tau);
        gust_t0_ = gust_next_;
        gust_tgt_ = rng_.bipolar();
        gust_next_ += (uint32_t)((0.3f + 1.2f * rng_.unit()) * fs);
    }
    if ((int32_t)(tend - gust_next_) >= 0) {   // (only after a clock jump) start over
        gust_t0_ = tend;
        gust_next_ = tend + (uint32_t)(0.3f * fs);
    }
    float age = (float)(tend - gust_t0_);
    if (age > 30.0f * fs) age = 30.0f * fs;
    const float gust = gust_tgt_ + (gust_ - gust_tgt_) * expf(-age * inv_tau);
    const float mp = memory_pressure(n);
    const float gmul = 1.0f + 0.35f * B * B * (0.7f * gust + 0.3f * mp);

    // ---- GAUGE and the per-wire coefficients ----
    const float ratio[3] = {1.0f, 1.0f + 0.41f * C, 1.0f + 0.89f * C};
    const float pan1 = -0.6f * C, pan2 = 0.6f * C;
    int32_t ln_end[3];
    for (int j = 0; j < kWires; ++j) {
        const float fj = f0 * kDetune[j];
        float wj = wind * ratio[j] * gmul;
        if (wj > wcap) wj = wcap;
        wind_[j] = wj;
        const float nj = fs / fj;
        nsamp_[j] = nj;
        // The wake point (the junction) never jumps while the wire rings: a
        // jump steps the waveform (a legato 50 -> 57 stepped the output by twice
        // the largest natural sample-to-sample change, 57 -> 45 by four times).
        // It is placed on a start from silence and otherwise stays put; only if
        // a leap or a long glide carries it outside 2.5-35 % of the string does
        // it walk back to its place, one sample per block (faster when far away)
        // while the neck gives up the same sample, so the loop keeps its
        // length.  (Walking after every legato step instead cost small ticks:
        // up to 5x the natural second difference within +-19 semitones.)  It
        // jumps only if the neck would otherwise fall below 2 samples.
        const float lbf = kBeta[j] * nj;
        int lbt = (int)(lbf + 0.5f);
        if (lbt < 1) lbt = 1;
        bool place = start;
        int dlb = 0;
        if (place) {
            lb_[j] = lbt;
            walk_[j] = false;
        } else {
            const float beta_now = (float)lb_[j] / nj;
            if (beta_now < kBetaMin || beta_now > kBetaMax) walk_[j] = true;
            if (walk_[j]) {
                const int diff = lbt - lb_[j];
                const int ad = diff > 0 ? diff : -diff;
                const int step = ad > 64 ? 4 : (ad > 32 ? 2 : 1);
                if (ad == 0) walk_[j] = false;
                else dlb = diff > 0 ? step : -step;
                lb_[j] += dlb;
            }
            if ((float)lb_[j] > nj - 2.5f) {   // no room left for the neck: jump
                lb_[j] = lbt;
                walk_[j] = false;
                place = true;
                dlb = 0;
            }
        }
        if (start) {
            q_[j] = 2.0f;   // the wake starts already shedding
            u_[j] = 0.0f;
        }
        const float x = 2.0f * sinf(kPi * wj * fj / fs);   // exact for the linear oscillator
        const float cw = x / (1.0f + kWarp1 * x + kWarp2 * x * x);   // and for this wake
        c2_[j] = cw * cw;
        epsc_[j] = kEps * cw;
        ac_[j] = kCouple * cw;
        nrho_[j] = -expf(kRhoK / fj);
        // tune the loop at the harmonic the wake sings: the loss filter's phase delay there
        int k = (int)(wj + 0.5f);
        if (k < 1) k = 1;
        const float wk = kTwoPi * (float)k * fj / fs;
        const float comp = atan2f(kLossA * sinf(wk), 1.0f - kLossA * cosf(wk)) / wk;
        const int32_t l1 = neck_fixed(nj - (float)lb_[j] - comp);
        int32_t l0 = place ? neck_fixed(fs / (f0s * kDetune[j]) - (float)lb_[j] - comp) : lnm_[j] - dlb * 65536;
        const int32_t lmin = neck_fixed(2.0f);
        if (l0 < lmin) l0 = lmin;
        lnm_[j] = l0;
        dln_[j] = (l1 - l0) / (int32_t)n;
        ln_end[j] = l1;
    }
    if (b.gate && (start || (b.trigger && quiet))) burst_ = (int)(kBurstTime * fs);

    // ---- the whistle (above MIDI 89): one sine per wire at its harmonic ----
    const float xf1 = clamp01(2.0f * log2f(f0 / kWhistleLo));
    if (!primed_) xf_ = xf1;
    const float xf0 = xf_;
    const bool wires_on = xf0 < 1.0f || xf1 < 1.0f;
    const bool whistle_on = xf0 > 0.0f || xf1 > 0.0f;
    float ba1 = 0.0f, ba2 = 0.0f, bb0 = 0.0f, breath = 0.0f;
    if (whistle_on) {
        int kmax = (int)wcap;
        if (kmax < 1) kmax = 1;
        const float kg = 1.0f - expf(-(float)n / (0.015f * fs));
        for (int j = 0; j < kWires; ++j) {
            // while the wires still sound, each partial continues the harmonic
            // its wire is locked on (hysteresis can hold a wire away from
            // round(W)); otherwise it follows the wind with a little hysteresis
            const float hr = hrate_[j];
            const int hk = (int)(hr + 0.5f);
            int k = wk_[j];
            if (wires_on && hk >= 1 && fabsf(hr - (float)hk) < 0.1f) k = hk;
            else if (k < 1 || fabsf(wind_[j] - (float)k) > 0.7f) k = (int)(wind_[j] + 0.5f);
            if (k < 1) k = 1;
            if (k > kmax) k = kmax;
            wk_[j] = k;
            const float tgt = (float)k * f0 * kDetune[j] * kTwoTo32 / fs;
            float cur = (float)winc_[j];
            cur = winc_[j] == 0u ? tgt : cur + (tgt - cur) * kg;
            winc_[j] = (uint32_t)cur;
        }
        const float fb = (float)wk_[0] * f0;
        design_bp(fb < 0.4f * fs ? fb : 0.4f * fs, fb * 0.15f + 20.0f, fs, &ba1, &ba2, &bb0);
        breath = 0.12f + 0.25f * B * B;
    } else {
        winc_[0] = winc_[1] = winc_[2] = 0u;   // the next entry starts on its harmonic
    }

    // ---- render, in chunks ----
    Mix mx;
    mx.pan1 = pan1;
    mx.pan2 = pan2;
    // After release the normaliser holds its gain, so the output follows the
    // wires as they ring down (it held the level flat for over a second).
    mx.rel = b.gate ? pk_rel_ : 1.0f;
    mx.dxf = (xf1 - xf0) * inv_n;
    mx.ba1 = ba1;
    mx.ba2 = ba2;
    mx.bb0 = bb0;
    mx.breath = breath;
    mx.whistle = whistle_on;
    float pk = pk_;
    float xf = xf0;
    float g = kOutPeak / (pk > kPkFloor ? pk : kPkFloor);
    unsigned done = 0;
    while (done < n) {
        const unsigned m = n - done < (unsigned)kChunk ? n - done : (unsigned)kChunk;
        if (wires_on) {
            const bool noisy = burst_ > 0;
            if (noisy) {
                for (unsigned i = 0; i < m; ++i) {
                    const bool on = (int)i < burst_;
                    for (int j = 0; j < kWires; ++j) noise_[4 * i + j] = on ? kBurstAmp * noise_rng_.bipolar() : 0.0f;
                }
                burst_ -= (int)m;
                if (burst_ < 0) burst_ = 0;
            }
            // in steps that end on the lift's 32-sample grid
            const uint32_t clock0 = clock_;
            unsigned off = 0;
            while (off < m) {
                const uint32_t ph = (clock0 + off) & (uint32_t)(kLiftStep - 1);
                if (ph == 0u) lift_update(b.gate);
                unsigned step = (unsigned)kLiftStep - ph;
                if (step > m - off) step = m - off;
                run_wires(off, step, noisy);
                off += step;
            }
            count_crossings(m, clock0);
        } else {
            memset(xb_, 0, sizeof(float) * 4 * m);
        }
        if (mx.whistle) whistle(m, mx);
        g = mix(out + done, side + done, m, mx, &xf, &pk);
        done += m;
        frame_pos_ += m;
        clock_ += m;
    }
    pk_ = pk;
    xf_ = xf1;

    // ---- per-block state: the end of the neck ramp, guards ----
    bool ok = sane(pk_) && sane(gust_) && sane(gust_tgt_) && sane(mem_pow_) && sane(mem_mean_) && sane(bp_y1_) &&
              sane(bp_y2_);
    for (int j = 0; j < kWires; ++j) {
        lnm_[j] = ln_end[j];
        ok = ok && sane(apy_[j]) && sane(lpz_[j]) && sane(q_[j]) && sane(u_[j]) &&
             sane(vprev_[j]) && sane(e_[j]) && sane(xb2_[j]) && sane(lift_[j]) && sane(s2_[j]);
    }
    if (!ok) {   // never expected: start the wires from silence
        memset(lines_, 0, sizeof(float) * kWires * 2 * kLine);
        for (int j = 0; j < 4; ++j) {
            apy_[j] = lpz_[j] = u_[j] = vprev_[j] = e_[j] = s2_[j] = lift_[j] = dlift_[j] = 0.0f;
            q_[j] = 2.0f;
        }
        for (int j = 0; j < kWires; ++j) xb2_[j] = 0.0f;
        pk_ = 0.0f;
        gust_ = gust_tgt_ = 0.0f;
        mem_pow_ = 0.0f;
        mem_mean_ = -1.0f;
        bp_y1_ = bp_y2_ = bp_x1_ = bp_x2_ = 0.0f;
    }
    primed_ = true;

    // ---- picture, about 30 a second ----
    const float target = b.gate ? 1.0f : 0.0f;
    vis_env_ += (target - vis_env_) * (1.0f - expf(-(float)n / ((b.gate ? 0.01f : 0.25f) * fs)));
    scope_count_ += n;
    const unsigned period = (unsigned)(fs / 30.0f);
    if (scope_count_ >= period) {
        scope_count_ -= period;
        if (scope_count_ >= period) scope_count_ = 0;
        publish_scope(f0, g, !wires_on);
    }
}

void WiresEngine::publish_scope(float f0, float gain, bool whistle_only) {
    const float fs = rate_;
    const float frame = frame_pos_ > 0 ? (float)frame_pos_ : 1.0f;

    // each wake's shedding rate (harmonic numbers) from its rising zero
    // crossings, and each wire's level after the output gain; above MIDI 95
    // the whistle's partials stand in for the (silent) wires
    // (a window spans pictures until it holds three crossings or is 0.15 s
    // old, so a low note's slow wake is still measured)
    float hrate[3], lvl[3];
    int loud = 0;
    const uint32_t old = (uint32_t)(0.15f * fs);
    for (int j = 0; j < kWires; ++j) {
        const int cn = cross_n_[j];
        if (cn >= 3 || (cn > 0 && clock_ - cross_first_[j] > old)) {
            hrate_[j] = cn >= 2 && cross_last_[j] != cross_first_[j]
                            ? (float)(cn - 1) * fs / ((float)(cross_last_[j] - cross_first_[j]) * f0)
                            : 0.0f;
            cross_n_[j] = 0;
        } else if (cn == 0 && clock_ - cross_last_[j] > old) {
            hrate_[j] = 0.0f;   // no crossing for a whole window: the wake is still
        }
        hrate[j] = whistle_only ? (float)wk_[j] : hrate_[j];
        lvl[j] = whistle_only ? 0.3f : sqrtf(xb2_[j] / frame) * gain;
        if (!sane(lvl[j])) lvl[j] = 0.0f;
        if (lvl[j] > lvl[loud]) loud = j;
        xb2_[j] = 0.0f;
    }
    frame_pos_ = 0;
    strobe_ph_ += 0.04f;
    strobe_ph_ -= floorf(strobe_ph_);

    // ---- wave: the loudest wire's standing wave, read stroboscopically ----
    if (whistle_only) {   // the whistle: its harmonic's k lobes, drawn
        const int h = wk_[0] > 0 ? wk_[0] : 1;
        const float amp = 0.8f * cosf(kTwoPi * strobe_ph_) * clamp01(vis_env_ * 1.5f);
        const uint32_t dph = (uint32_t)((float)h * (kTwoTo32 / (2.0f * (float)(kWave - 1))));   // h half-cycles
        uint32_t ph = 0;
        for (int i = 0; i < kWave; ++i, ph += dph) sd_.wave[i] = amp * sine_lookup(ph);
        sd_.nwave = kWave;
    } else {
        int h = (int)(hrate[loud] + 0.5f);
        if (h < 1) h = (int)(wind_[loud] + 0.5f);
        if (h < 1) h = 1;
        const float nsm = nsamp_[loud];
        const float per = nsm / (float)h;
        strobe_x_ = fmodf(strobe_x_ + frame - 0.04f * per, per);
        if (strobe_x_ < 0.0f) strobe_x_ += per;
        if (!(strobe_x_ >= 0.0f && strobe_x_ < 2048.0f)) strobe_x_ = 0.0f;
        float lag = strobe_x_;
        const float room = (float)(kLine - 8) - nsm;
        if (lag > room) lag = room > 0.0f ? room : 0.0f;
        const float* nb = lines_ + (size_t)(2 * loud) * kLine;
        const float* bb = nb + kLine;
        // positions in Q16.16 samples: integer arithmetic, no float -> int
        // conversions (each one stalls the A8 for about 20 cycles)
        const uint32_t lb = (uint32_t)lb_[loud] << 16;
        const uint32_t hb = lb >> 1;
        const uint32_t ln = (uint32_t)((nsm - (float)lb_[loud]) * 65536.0f);
        const uint32_t lagq = (uint32_t)(lag * 65536.0f);
        const uint32_t step = (uint32_t)(0.5f * nsm / (float)(kWave - 1) * 65536.0f);
        const unsigned w1 = w_ - 1u;
        const float kq = 1.0f / 65536.0f;
        uint32_t s = 0;   // one-way samples from the bridge
        for (int i = 0; i < kWave; ++i, s += step) {
            const float* line;
            uint32_t pa, pb;
            if (s < hb) { line = bb; pa = hb - s; pb = lb - pa; }
            else { line = nb; pa = s - hb; pb = pa < ln ? ln - pa : 0u; }
            // out- and returning waves, linearly interpolated
            const uint32_t aa = lagq + pa, ab = lagq + pb;
            const unsigned ia = aa >> 16, ib = ab >> 16;
            const float fa = (float)(aa & 0xFFFFu) * kq, fb = (float)(ab & 0xFFFFu) * kq;
            const float a0 = line[(w1 - ia) & kMask], a1 = line[(w1 - ia - 1u) & kMask];
            const float b0 = line[(w1 - ib) & kMask], b1 = line[(w1 - ib - 1u) & kMask];
            sd_.wave[i] = (a0 + (a1 - a0) * fa) - (b0 + (b1 - b0) * fb);
        }
        // the peak, from the stored bits (integer compares)
        uint32_t mxu = 0;
        for (int i = 0; i < kWave; ++i) {
            uint32_t u;
            memcpy(&u, &sd_.wave[i], sizeof(u));
            u &= 0x7FFFFFFFu;
            mxu = u > mxu ? u : mxu;
        }
        float mx;
        memcpy(&mx, &mxu, sizeof(mx));
        wave_pk_ = mx > wave_pk_ * 0.97f ? mx : wave_pk_ * 0.97f;
        // |v| <= wave_pk_, so the picture stays within +-0.8 without a clamp
        const float sc = wave_pk_ > 1.0e-6f && wave_pk_ < 1.0e4f ? 0.8f / wave_pk_ : 0.0f;
        for (int i = 0; i < kWave; ++i) sd_.wave[i] *= sc;
        sd_.nwave = kWave;
    }

    // ---- points: the vortex street behind the wires (top band) ----
    const float wmean = (wind_[0] + wind_[1] + wind_[2]) * (1.0f / 3.0f);
    const float fr30 = frame * 30.0f / fs;   // this frame's length in 30ths of a second
    // (at most a sixth of the vortex spacing and 20 degrees per picture, so
    // the street never seems to run or turn backwards)
    street_x_ += (0.002f + 0.0015f * wmean) * fr30 * clamp01(vis_env_ + 0.05f);
    street_x_ -= floorf(street_x_);
    spin_ += (0.05f + 0.025f * wmean) * fr30;
    if (spin_ > kTwoPi) spin_ -= kTwoPi * floorf(spin_ / kTwoPi);
    {
        int hl = (int)(hrate[loud] + 0.5f);
        float mis = hl >= 1 ? fabsf(hrate[loud] - (float)hl) : 0.5f;
        const float jit = clamp01(mis * 5.0f) * 0.03f;
        int np = 0;
        if (vis_env_ > 0.02f) {
            // six dots per vortex, 60 degrees apart, turning with the wind
            static const float kc[6] = {1.0f, 0.5f, -0.5f, -1.0f, -0.5f, 0.5f};
            static const float ks[6] = {0.0f, 0.8660254f, 0.8660254f, 0.0f, -0.8660254f, -0.8660254f};
            const float cs = cosf(spin_), sn = sinf(spin_);
            Lcg r;
            r.state = (uint32_t)(street_x_ * 1.0e6f) ^ 0x9E3779B9u;
            for (int row = 0; row < 2; ++row) {
                const float yc = row ? 0.90f : 0.80f;   // the top: clear of the staircase's low rows
                const float ss = row ? -sn : sn;   // the two rows turn opposite ways
                for (int v = 0; v < kVortices; ++v) {
                    float xc = street_x_ + ((float)v + 0.5f * (float)row) / (float)kVortices;
                    xc -= floorf(xc);
                    const float rad = 0.008f + 0.014f * xc;   // vortices grow downstream
                    const float jx = jit * r.bipolar(), jy = 2.5f * jit * r.bipolar();
                    for (int d = 0; d < kVortexDots; ++d) {
                        const float c = cs * kc[d] - ss * ks[d], si = ss * kc[d] + cs * ks[d];
                        sd_.pts[2 * np] = xc + jx + rad * c;
                        sd_.pts[2 * np + 1] = yc + jy + 2.5f * rad * si;
                        ++np;
                    }
                }
            }
            // keep every dot on the pad
#ifdef WIRES_NEON
            const float32x4_t lo = vdupq_n_f32(0.0f), hi = vdupq_n_f32(1.0f);
            for (int i = 0; i < 2 * np; i += 4)
                vst1q_f32(sd_.pts + i, vminq_f32(vmaxq_f32(vld1q_f32(sd_.pts + i), lo), hi));
#else
            for (int i = 0; i < 2 * np; ++i) sd_.pts[i] = clamp01(sd_.pts[i]);
#endif
        }
        sd_.npts = np;
        sd_.joined = false;
    }

    // ---- grid: the harmonic staircase, one column every third picture ----
    float* col = hist_ + grid_col_ * kGridH;
    for (int j = 0; j < kWires; ++j) {
        const int h = (int)(hrate[j] + 0.5f);
        if (h < 1 || h > kGridH) continue;
        const float v = clamp01(lvl[j] * 2.0f) * clamp01(vis_env_);
        if (v > col[h - 1]) col[h - 1] = v;
    }
    if (++col_tick_ >= 3) {
        col_tick_ = 0;
        grid_col_ = (grid_col_ + 1) % kGridW;
        float* nc = hist_ + grid_col_ * kGridH;
        for (int h = 0; h < kGridH; ++h) nc[h] = 0.0f;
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

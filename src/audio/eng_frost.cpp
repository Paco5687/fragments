#include "audio/eng_frost.h"

#include <math.h>
#include <string.h>

#include "audio/tables.h"

#if defined(__ARM_NEON__) || defined(__ARM_NEON)
#include <arm_neon.h>
#define FROST_NEON 1
#endif

namespace fr {

namespace {

const int N = FrostEngine::kCells;
const float kTwoPi = 6.2831853f;
const float kInv2To32 = 1.0f / 4294967296.0f;

// FOLD -> sine-map gain b, piecewise linear.  Below b = 1 the lattice decays
// to zero (the leash floor holds a sine); from 1 to 2.26 every cell settles
// on one of two fixed points +-x* (a square-like crystal); period 2 from 2.26
// (FOLD 0.49), period 4 from 2.62 (0.62), period 8 and the cascade from 2.69
// (0.67), chaos inside the domains from 2.72 (0.70, with periodic windows:
// period 3 near FOLD 0.76), and above b = pi (0.83) cells change sign: the
// domain walls multiply (turbulence).  The breakpoints at 0.60 and 0.70
// spread the period-4 cascade over the slider (it was 0.63-0.65).
const int kFoldPts = 10;
const float kFoldX[kFoldPts] = {0.0f, 0.12f, 0.25f, 0.45f, 0.55f, 0.60f, 0.70f, 0.78f, 0.90f, 1.0f};
const float kFoldB[kFoldPts] = {0.75f, 1.0f, 1.3f, 2.2f, 2.4f, 2.6f, 2.72f, 3.0f, 3.35f, 3.8f};

const float kMaxGenRate = 2500.0f;   // generations per second at most (skip 2, 4, 8.. cycles above)
const int kMaxPasses = 16;           // read-table band limit: at most this many [1 2 1]/4 passes
const float kLn01 = -2.3025851f;     //   ln(0.1): the table harmonic at Nyquist is 20 dB down
const float kTargetRms = 0.5f;       // AGC: output rms, gain limited to 0.5..3
const float kGainMin = 0.5f, kGainMax = 3.0f;
const float kGainSmooth = 0.002f;    // per sample (about 11 ms)
const float kPeakCap = 1.3f;         // AGC: neither channel (|mid| + |side|) peaks above this
const float kLevelRelease = 0.05f;   // AGC: the level estimate falls with this time constant (s)
const float kSideGain = 0.35f;       // side = this cycle minus the last
const int kSeamFade = 8;             // samples: each new cycle fades in from the old one
const unsigned kProbe = 1024u;       // the memory scan tests one sample in this many
const float kFreshGap = 0.25f;       // a trigger after this long without gate grows a new crystal
const float kSilent = 0.002f;        // the instrument's output below this (-54 dB) is silence...
const float kSilentSpan = 0.5f;      //   ...when it has been for this long (s)
const float kPerturb = 0.3f;         // legato: share of the memory added to the crystal
const int kPreGens = 4;              // silent generations that crystallize a new seed
const float kHalfPi = 1.5707963f;
const float kPi = 3.14159265f;
// sin(r) on [-pi/2, pi/2]: Taylor to r^11 (error below 1e-7)
const float kS3 = -1.0f / 6.0f, kS5 = 1.0f / 120.0f, kS7 = -1.0f / 5040.0f, kS9 = 1.0f / 362880.0f,
            kS11 = -1.0f / 39916800.0f;

// Scope: the return map in the middle of the pad, drawn square on the TOUCH pad (engine.h).
const float kMapY = 0.46f;
const float kMapX = kMapY * kPadAspect;
const float kWaveGain = 1.2f;

// NaN maps to 0 (every comparison with NaN is false), so a bad macro can
// never reach the float-to-int conversions below.
inline float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }
inline float clamp1(float v) { return v > -1.0f ? (v < 1.0f ? v : 1.0f) : -1.0f; }   // NaN -> -1
inline bool sane(float v) { return v > -1.0e4f && v < 1.0e4f; }                     // also false for NaN
inline bool differs(float x, float y) { return x < y || x > y; }                     // never true for NaN

float fold_gain(float a) {
    a = clamp01(a);
    int s = 0;
    while (s < kFoldPts - 2 && a > kFoldX[s + 1]) ++s;
    const float t = (a - kFoldX[s]) / (kFoldX[s + 1] - kFoldX[s]);
    return kFoldB[s] + (kFoldB[s + 1] - kFoldB[s]) * t;
}

// The memory scan tests loudness on the float bit patterns with integer
// compares: on the A8 every VFP compare that feeds a branch stalls.
inline uint32_t abs_bits(const float* p) {
    uint32_t u;
    memcpy(&u, p, sizeof(u));
    return u & 0x7FFFFFFFu;
}
inline uint32_t fbits(float x) {
    uint32_t u;
    memcpy(&u, &x, sizeof(u));
    return u;
}

inline int ring_prev(int c) { return c == 0 ? 2 : c - 1; }   // the read-table ring

#ifdef FROST_NEON
// One circular [1 2 1]/4 pass over the 64 cells, a -> t (distinct buffers),
// out = c + w*(0.25*(left + right) - 0.5*c): w = 1 is a whole pass, w < 1
// blends one in.  The neighbours come from vext on whole vectors, so there
// are no guard cells (no scalar stores between the NEON passes), and two
// vectors per step keep the NEON pipeline busy.
inline void smooth_pass(const float* a, float* t, float w) {
    const float32x4_t q = vdupq_n_f32(0.25f * w), cw = vdupq_n_f32(1.0f - 0.5f * w);
    float32x4_t prev = vld1q_f32(a + 60), cur = vld1q_f32(a);
    for (int i = 0; i < 64; i += 8) {
        const float32x4_t n1 = vld1q_f32(a + i + 4), n2 = vld1q_f32(a + ((i + 8) & 63));
        const float32x4_t lr0 = vaddq_f32(vextq_f32(prev, cur, 3), vextq_f32(cur, n1, 1));
        const float32x4_t lr1 = vaddq_f32(vextq_f32(cur, n1, 3), vextq_f32(n1, n2, 1));
        const float32x4_t o0 = vmlaq_f32(vmulq_f32(cur, cw), lr0, q);
        const float32x4_t o1 = vmlaq_f32(vmulq_f32(n1, cw), lr1, q);
        vst1q_f32(t + i, o0);
        vst1q_f32(t + i + 4, o1);
        prev = n1;
        cur = n2;
    }
}
#endif

inline uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

}  // namespace

FrostEngine::FrostEngine()
    : rate_(44100.0f), mem_(NULL), x_(xb_ + 1), cur_(0), phase_(0), g_(1.0f), g_t_(1.0f), var_s_(0.08f),
      k_rel_(0.1f), bl_passes_(0), bl_frac_(0.0f), wrapc_(0), xf_(0), xf_step_(1.0f), go_(1.0f), sg_(1.0f),
      sgo_(1.0f), sgn_(0), sg_arm_(false), need_seed_(true), gate_off_(1u << 30), reaimed_(false), seen_(false),
      last_inc1_(0), last_a1_(0.0f), last_b1_(0.0f), last_c1_(0.0f), row_head_(0), row_wait_(0), gs_(1), pub_acc_(0) {
    memset(xb_, 0, sizeof(xb_));
    memset(fx_, 0, sizeof(fx_));
    memset(sb_, 0, sizeof(sb_));
    for (int i = 0; i < N; ++i) {
        tmpl_[i] = sinf(kTwoPi * (float)i / (float)N);
        x_[i] = 0.4f * tmpl_[i];
    }
    for (int i = 0; i < N; ++i) tab_[0][i] = tab_[1][i] = tab_[2][i] = x_[i];
    tab_[0][N] = tab_[1][N] = tab_[2][N] = x_[0];
    memset(rows_, 0, sizeof(rows_));
    memset(map_, 0, sizeof(map_));
    memset(&sd_, 0, sizeof(sd_));
}

bool FrostEngine::init(float rate, unsigned max_frames) {
    (void)max_frames;
    rate_ = rate > 1000.0f ? rate : 44100.0f;
    return true;   // everything lives in members: nothing to allocate
}

// Cheap: the seeding itself (a memory scan) happens in the next render().
void FrostEngine::reset(float rate) {
    rate_ = rate > 1000.0f ? rate : 44100.0f;
    phase_ = 0;
    wrapc_ = 0;
    xf_ = 0;
    sg_ = sgo_ = 1.0f;
    sgn_ = 0;
    sg_arm_ = false;
    need_seed_ = true;
    reaimed_ = false;
    seen_ = false;
}

// ---------------------------------------------------------------------------
// Seeding: the fossil
// ---------------------------------------------------------------------------

// One period of the new note (64 samples, offsets round(j*L/64)), ending at
// the newest sample louder than 0.01 anywhere in the memory ring, mean
// removed, normalised to peak 1.  False if there is none.  The whole valid
// ring is probed, one sample in 1024 (about 500 probes for 11.5 s): with the
// effects on, the synth stays awake for 1.6 s (8 s after a page-2 or page-3
// effect) after the sound has died, writing silence, before it sleeps, and a
// long release puts the last loud sample 4-10 s back.
bool FrostEngine::memory_snippet(float f0, float* m) const {
    const MemoryRing* r = mem_;
    if (!r || !r->data) return false;
    const unsigned size = r->mask + 1;
    const unsigned avail = r->filled < size ? r->filled : size;
    float L = rate_ / f0;
    if (!(L > 1.0f)) L = 1.0f;
    if (L > 16384.0f) L = 16384.0f;
    const float step = L * (1.0f / (float)N);
    const unsigned span = (unsigned)((float)(N - 1) * step + 0.5f);   // the snippet starts this far before its end
    if (avail <= span) return false;
    const unsigned scan = avail - span;
    const float* d = r->data;
    const unsigned mask = r->mask, newest = r->write - 1u;
    const uint32_t loud = fbits(0.01f), huge = fbits(1.0e4f);
    unsigned back = 0;
    bool found = false;
    for (; back < scan; back += kProbe) {
        // every probe is a new page: ask for the ones ahead early
        __builtin_prefetch(d + ((newest - back - 8u * kProbe) & mask));
        const uint32_t a = abs_bits(d + ((newest - back) & mask));
        if (a > loud && a < huge) { found = true; break; }
    }
    if (!found) return false;
    const unsigned start = newest - back - span;
    float sum = 0.0f;
    for (int j = 0; j < N; ++j) {
        float v = d[(start + (unsigned)((float)j * step + 0.5f)) & mask];
        if (!sane(v)) v = 0.0f;
        m[j] = v;
        sum += v;
    }
    // Without its mean: a period of a high note is a short piece of a slower
    // sound, often all of one sign, and a one-signed seed crystallizes into a
    // single domain, which is silence once the table's mean is removed.
    const float mean = sum * (1.0f / (float)N);
    float pk = 0.0f;
    for (int j = 0; j < N; ++j) {
        m[j] -= mean;
        const float a = fabsf(m[j]);
        if (a > pk) pk = a;
    }
    if (!(pk > 1e-6f)) return false;
    const float k = 1.0f / pk;
    for (int j = 0; j < N; ++j) m[j] *= k;
    return true;
}

// True when the instrument's own output has been below kSilent for the last
// 0.5 s (the newest 256 samples, then one sample in 64), so that a snap
// cannot click.  The ring is what is heard of the voice (before the volume).
// The effects play the dry voice at once (SWARM a tenth of it, ZENO on every
// pulse), except during an XRUN dropout: exact silence for at most 0.45 s,
// then the voice it held back is replayed; 0.5 s reaches back past one,
// but not past one that hid a short note from its onset (frost.md known issue 10).
bool FrostEngine::recently_silent() const {
    const MemoryRing* r = mem_;
    if (!r || !r->data) return false;
    unsigned span = (unsigned)(kSilentSpan * rate_);
    if (span > r->filled) span = r->filled;
    const float* d = r->data;
    const unsigned mask = r->mask, newest = r->write - 1u;
    const uint32_t quiet = fbits(kSilent);
    for (unsigned k = 0; k < span; k += k < 256u ? 1u : 64u) {
        // past the newest 256 every probe is a new cache line: ask early
        __builtin_prefetch(d + ((newest - k - 512u) & mask));
        if (abs_bits(d + ((newest - k) & mask)) >= quiet) return false;   // also NaN and Inf
    }
    return true;
}

// The memory snippet, or (nothing in memory) hash noise seeded by the MIDI
// note, so that each key has its own crystal.
void FrostEngine::make_fossil(float pitch, float f0, float* m) const {
    if (memory_snippet(f0, m)) return;
    const int note = pitch > 0.0f && pitch < 255.0f ? (int)(pitch + 0.5f) : 0;   // NaN -> 0
    for (int j = 0; j < N; ++j)
        m[j] = (float)(int32_t)hash32((uint32_t)note * 64u + (uint32_t)j + 0x9E3779B9u) * (1.0f / 2147483648.0f);
}

// A new crystal: the template at less than half weight keeps the fundamental
// strongest.  It first crystallizes silently: kPreGens generations at a gain
// of at most pi/2 (where the fixed points +-1 are superstable) put every cell
// on its domain's level, so that past the first period doubling all cells of
// a domain fold in step and the octave-down sounds at once.  (Started raw,
// cells reach the attractor at different times, land in opposite phases of
// the 2-cycle and cancel each other's f0/2.)  snap (a note from silence or an
// engine switch): the read table and the gain jump straight to the crystal;
// otherwise the next cycle picks it up.
void FrostEngine::seed(float pitch, float f0, float bm, float eps, float kap, bool snap) {
    float m[N];
    make_fossil(pitch, f0, m);
    for (int i = 0; i < N; ++i) {
        float v = 0.4f * tmpl_[i] + 0.5f * m[i];
        if (!sane(v)) v = 0.0f;
        x_[i] = clamp1(v);
    }
    const float b_pre = bm < kHalfPi ? bm : kHalfPi;
    float sum = 0.0f;
    for (int k = 0; k < kPreGens; ++k) sum = lattice_step(b_pre, eps, kap);
    wrapc_ = 0;
    if (snap) {
        float pk;
        const float var = write_table(tab_[cur_], tab_[cur_], sum * (1.0f / (float)N), &pk);
        memcpy(tab_[ring_prev(cur_)], tab_[cur_], sizeof(tab_[0]));
        memcpy(tab_[ring_prev(ring_prev(cur_))], tab_[cur_], sizeof(tab_[0]));
        var_s_ = var;
        level(var, pk);
        g_ = go_ = g_t_;
        xf_ = 0;
        sg_ = sgo_ = 1.0f;
        sgn_ = 0;
        sg_arm_ = false;
        memset(rows_, 0, sizeof(rows_));
        memset(map_, 0, sizeof(map_));
        row_wait_ = 0;
    } else {
        // the read tables still hold the old note: the first new cycle's side
        // would be the new crystal minus the old note (a short wide spit)
        sg_arm_ = true;
    }
}

// Legato: the crystal absorbs the moment instead of starting over.
void FrostEngine::perturb(float pitch, float f0) {
    float m[N];
    make_fossil(pitch, f0, m);
    for (int i = 0; i < N; ++i) x_[i] = clamp1(x_[i] + kPerturb * m[i]);
}

// ---------------------------------------------------------------------------
// One generation (once per note cycle)
// ---------------------------------------------------------------------------

// The read table: the lattice minus its mean, band-limited for the pitch by
// bl_passes_ circular [1 2 1]/4 passes plus one pass blended in by bl_frac_
// (a steady crystal is exactly periodic, but its harmonics above Nyquist fold
// back to |k f0 - m fs|, between the harmonics).  Returns the variance of the
// waveform actually played, i.e. of the linear interpolation between the
// cells, (2*sum(r^2) + sum(r*r_next)) / 3N (a many-walled lattice
// interpolates to a much quieter wave than its cells), and in *peak the most
// one channel can get, max |r| + kSideGain*|r - prev| (the side is this cycle
// minus prev; prev == rd for no side).
float FrostEngine::write_table(float* rd, const float* prev, float mean, float* peak) {
    const float* x = x_;
    const int passes = bl_passes_;
    const float frac = bl_frac_;
    const bool smooth = passes > 0 || frac > 0.0f;
    float* a = sb_[0] + 1;   // the scalar path uses a[-1] and a[N] as wrap guards
    float* t = sb_[1] + 1;
    float* dst = smooth ? a : rd;
#ifdef FROST_NEON
    const float32x4_t vm = vdupq_n_f32(mean);
    for (int i = 0; i < N; i += 4) vst1q_f32(dst + i, vsubq_f32(vld1q_f32(x + i), vm));
    if (smooth) {
        for (int p = 0; p < passes; ++p) {
            smooth_pass(a, t, 1.0f);
            float* sw = a;
            a = t;
            t = sw;
        }
        smooth_pass(a, rd, frac);   // the last, partial pass
    }
    rd[N] = rd[0];
    const float32x4_t vs = vdupq_n_f32(kSideGain);
    float32x4_t s2 = vdupq_n_f32(0.0f), s11 = vdupq_n_f32(0.0f), pk = vdupq_n_f32(0.0f);
    for (int i = 0; i < N; i += 4) {
        const float32x4_t r = vld1q_f32(rd + i);
        s2 = vmlaq_f32(s2, r, r);
        s11 = vmlaq_f32(s11, r, vld1q_f32(rd + i + 1));
        pk = vmaxq_f32(pk, vmlaq_f32(vabsq_f32(r), vabsq_f32(vsubq_f32(r, vld1q_f32(prev + i))), vs));
    }
    const float32x4_t tot = vmlaq_f32(s11, s2, vdupq_n_f32(2.0f));
    float32x2_t a2 = vadd_f32(vget_low_f32(tot), vget_high_f32(tot));
    a2 = vpadd_f32(a2, a2);
    float32x2_t p2 = vmax_f32(vget_low_f32(pk), vget_high_f32(pk));
    p2 = vpmax_f32(p2, p2);
    *peak = vget_lane_f32(p2, 0);
    const float var = vget_lane_f32(a2, 0) * (1.0f / (3.0f * (float)N));
#else
    for (int i = 0; i < N; ++i) dst[i] = x[i] - mean;
    if (smooth) {
        for (int p = 0; p < passes; ++p) {
            a[-1] = a[N - 1];
            a[N] = a[0];
            for (int i = 0; i < N; ++i) t[i] = 0.5f * a[i] + 0.25f * (a[i - 1] + a[i + 1]);
            float* sw = a;
            a = t;
            t = sw;
        }
        a[-1] = a[N - 1];
        a[N] = a[0];
        for (int i = 0; i < N; ++i) rd[i] = a[i] + frac * (0.25f * (a[i - 1] + a[i + 1]) - 0.5f * a[i]);
    }
    rd[N] = rd[0];
    float s2 = 0.0f, s11 = 0.0f, pk = 0.0f;
    for (int i = 0; i < N; ++i) {
        s2 += rd[i] * rd[i];
        s11 += rd[i] * rd[i + 1];
        const float c = fabsf(rd[i]) + kSideGain * fabsf(rd[i] - prev[i]);
        pk = c > pk ? c : pk;
    }
    *peak = pk;
    const float var = (2.0f * s2 + s11) * (1.0f / (3.0f * (float)N));
#endif
    return var > 0.0f ? var : 0.0f;
}

// The gain target: kTargetRms over the (held) level, at most kPeakCap over
// the channel peak (a lopsided crystal, a narrow domain on a wide one, has a
// crest factor of 5 or more), limited to kGainMin..kGainMax.
void FrostEngine::level(float var, float pk) {
    const float rms = sqrtf(var > 0.0f ? var : 0.0f);
    float g = kTargetRms / (rms > 0.1f ? rms : 0.1f);
    if (pk * g > kPeakCap) g = kPeakCap / pk;
    g_t_ = g < kGainMin ? kGainMin : (g > kGainMax ? kGainMax : g);
}

// One lattice step (steps 1 and 2 of a generation); returns the sum of the cells.
float FrostEngine::lattice_step(float bm, float eps, float kap) {
    const float w0 = (1.0f - kap) * (1.0f - eps), w1 = (1.0f - kap) * 0.5f * eps;
    float* __restrict__ f = fx_ + 1;   // f[-1] and f[N] are the wrap guards
    float* __restrict__ x = x_;
#ifdef FROST_NEON
    // 1) the sine map, four cells at a time: u = b*x (|u| <= 3.8) is
    //    reflected into [-pi/2, pi/2] and fed to an odd polynomial
    const float32x4_t vb = vdupq_n_f32(bm);
    const float32x4_t hp = vdupq_n_f32(kHalfPi), nhp = vdupq_n_f32(-kHalfPi);
    const float32x4_t vpi = vdupq_n_f32(kPi), vnpi = vdupq_n_f32(-kPi);
    for (int i = 0; i < N; i += 4) {
        const float32x4_t u = vmulq_f32(vld1q_f32(x + i), vb);
        float32x4_t r = vbslq_f32(vcgtq_f32(u, hp), vsubq_f32(vpi, u), u);
        r = vbslq_f32(vcltq_f32(u, nhp), vsubq_f32(vnpi, u), r);
        const float32x4_t r2 = vmulq_f32(r, r);
        float32x4_t p = vmlaq_f32(vdupq_n_f32(kS9), vdupq_n_f32(kS11), r2);
        p = vmlaq_f32(vdupq_n_f32(kS7), p, r2);
        p = vmlaq_f32(vdupq_n_f32(kS5), p, r2);
        p = vmlaq_f32(vdupq_n_f32(kS3), p, r2);
        p = vmlaq_f32(vdupq_n_f32(1.0f), p, r2);
        vst1q_f32(f + i, vmulq_f32(p, r));
    }
    f[-1] = f[N - 1];
    f[N] = f[0];
    // 2) blur and leash (synchronous: f holds the whole old generation)
    const float32x4_t vw0 = vdupq_n_f32(w0), vw1 = vdupq_n_f32(w1), vk = vdupq_n_f32(kap);
    float32x4_t acc = vdupq_n_f32(0.0f);
    for (int i = 0; i < N; i += 4) {
        const float32x4_t lr = vaddq_f32(vld1q_f32(f + i - 1), vld1q_f32(f + i + 1));
        float32x4_t v = vmulq_f32(vld1q_f32(tmpl_ + i), vk);
        v = vmlaq_f32(v, vld1q_f32(f + i), vw0);
        v = vmlaq_f32(v, lr, vw1);
        vst1q_f32(x + i, v);
        acc = vaddq_f32(acc, v);
    }
    const float32x2_t a2 = vadd_f32(vget_low_f32(acc), vget_high_f32(acc));
    return vget_lane_f32(vpadd_f32(a2, a2), 0);
#else
    // 1) the sine map: sin(b*x) = sine_lookup(b*x/(2 pi) * 2^32).  |b*x/(2 pi)|
    //    <= 0.61, so (int32)(s*x) cannot overflow; << 1 restores the scale.
    const float s = bm * (2147483648.0f / kTwoPi);
    for (int i = 0; i < N; ++i) f[i] = sine_lookup((uint32_t)(int32_t)(s * x[i]) << 1);
    f[-1] = f[N - 1];
    f[N] = f[0];
    // 2) blur with the neighbours and leash toward the template.  A
    //    synchronous (Jacobi) update: f holds the whole old generation, so
    //    patterns cannot drift around the ring.
    const float* t = tmpl_;
    float sum = 0.0f;
    for (int i = 0; i < N; ++i) {
        const float v = w0 * f[i] + w1 * (f[i - 1] + f[i + 1]) + kap * t[i];
        x[i] = v;
        sum += v;
    }
    return sum;
#endif
}

// The macros -> sine-map gain, coupling and leash.
void FrostEngine::params(float a, float bl, float c, float* bm, float* eps, float* kap) {
    *bm = fold_gain(a);
    *eps = 0.03f + 0.42f * clamp01(bl);
    const float cc = clamp01(c);
    float k = 0.45f * cc * cc * cc;
    // the leash floor keeps the bottom of FOLD audible (b < 1 decays to zero)
    const float kfloor = 0.10f * clamp01((1.1f - *bm) * (1.0f / 0.35f));
    *kap = k < kfloor ? kfloor : k;
}

void FrostEngine::generation(float a, float bl, float c, bool push_row) {
    float bm, eps, kap;
    params(a, bl, c, &bm, &eps, &kap);
    float old[kMapCells];
    if (push_row)
        for (int j = 0; j < kMapCells; ++j) old[j] = x_[4 * j];
    const float sum = lattice_step(bm, eps, kap);
    const float* x = x_;

    // 3) the mean is removed exactly (4: the new cycle; the old one stays
    //    for the side signal), then the AGC sets the gain target
    const float mean = sum * (1.0f / (float)N);
    cur_ = cur_ == 2 ? 0 : cur_ + 1;
    float pk;
    const float var = write_table(tab_[cur_], tab_[ring_prev(cur_)], mean, &pk);
    // the level estimate jumps up at once and falls slowly, so a period-2
    // alternation or a chaotic flicker is not flattened by the gain
    if (var > var_s_) var_s_ = var;
    else var_s_ += (var - var_s_) * k_rel_;
    level(var_s_, pk);

    // 6) the picture: a row of the space-time diagram and 16 return-map pairs
    if (push_row) {
        row_head_ = (row_head_ + kRows - 1) % kRows;
        float* row = rows_[row_head_];
        for (int k = 0; k < kCols; ++k) row[k] = clamp01(0.5f * (x[2 * k] + 1.0f));
        float* mp = map_[row_head_];
        for (int j = 0; j < kMapCells; ++j) {
            mp[2 * j] = old[j];
            mp[2 * j + 1] = x[4 * j];
        }
    }
}

// ---------------------------------------------------------------------------
// Render
// ---------------------------------------------------------------------------

void FrostEngine::render(float* out, float* side, unsigned n, const EngineBlock& b) {
    if (n == 0) return;
    // A silent voice the synth has re-aimed: it snaps pitch and macros to
    // their targets only while its envelope is below 1e-4 (-80 dB), so a
    // block's start values differ from the last block's end values then and
    // only then.  It calls reset() only on a wake from sleep (with the effects
    // on, 1.6 s or 8 s after the sound stopped), so the next note after the
    // gap is told apart here (see the notes below).  NaN never counts.
    if (seen_ && (b.inc0 != last_inc1_ || differs(b.a0, last_a1_) || differs(b.b0, last_b1_) ||
                  differs(b.c0, last_c1_)))
        reaimed_ = true;
    seen_ = true;
    last_inc1_ = b.inc1;
    last_a1_ = b.a1;
    last_b1_ = b.b1;
    last_c1_ = b.c1;
    const float inv_n = 1.0f / (float)n;
    const float hz = rate_ * kInv2To32;
    float f0 = (float)b.inc1 * hz;
    if (!(f0 > 1.0f)) f0 = 1.0f;
    const uint32_t inc_hi = b.inc0 > b.inc1 ? b.inc0 : b.inc1;
    float f_hi = (float)inc_hi * hz;
    if (!(f_hi > 1.0f)) f_hi = 1.0f;

    // 5) at most about 2500 generations per second: above 2.5 kHz a
    //    generation lasts 2, 4 or 8 cycles, a power of two so that period 2
    //    stays octaves down (two octaves with skip 2; skip 3 made it f0/6)
    int skip = 1;
    const float ratio = f_hi * (1.0f / kMaxGenRate);
    while ((float)skip < ratio && skip < 64) skip <<= 1;
    // The read table's band limit.  Table harmonic k plays at k*f0; the one at
    // Nyquist is ka = fs/(2 f_hi).  P passes of [1 2 1]/4 scale harmonic k by
    // cos^2P(pi k/64); P puts harmonic ka 20 dB down (about 1.5 passes at
    // 1 kHz, 12 at 2.5 kHz, at most 16).  P is fractional, so a glide never
    // steps in brightness; below 689 Hz (ka >= 32) there is nothing to fold.
    float pf = 0.0f;
    const float ka = 0.5f * rate_ / f_hi;
    if (ka < 32.0f) {
        const float c = cosf(kPi * ka * (1.0f / 64.0f));
        if (c > 0.0f) {
            const float lc = logf(c);
            pf = lc < 0.0f ? kLn01 / (2.0f * lc) : (float)kMaxPasses;
        }
        if (!(pf > 0.0f)) pf = 0.0f;
        if (pf > (float)kMaxPasses) pf = (float)kMaxPasses;
    }
    bl_passes_ = (int)pf;
    bl_frac_ = pf - (float)bl_passes_;
    // the AGC level's release per generation (time-based)
    k_rel_ = 1.0f - expf(-(float)skip / (f0 * kLevelRelease));
    // one space-time row every gs generations: odd, about 120 rows per second
    // at most, so that period-2 alternation stays visible
    gs_ = 2 * (int)(f_hi / (float)skip * (1.0f / 240.0f) + 0.5f) + 1;

    // ---- notes: a new crystal, or the old one perturbed ----
    if (need_seed_ || b.trigger) {
        float bm, eps, kap;
        params(b.a1, b.b1, b.c1, &bm, &eps, &kap);
        if (need_seed_) {
            seed(b.pitch1, f0, bm, eps, kap, true);
        } else if (gate_off_ >= (unsigned)(kFreshGap * rate_)) {
            // A voice known to be silent starts exactly as after a sleep, from
            // phase 0 with a snap: one the synth re-aimed, or any note after
            // 0.5 s of silence (the same note struck again re-aims nothing).
            // A note struck in an audible release reseeds at the next seam.
            const bool snap = reaimed_ || recently_silent();
            if (snap) phase_ = 0;
            seed(b.pitch1, f0, bm, eps, kap, snap);
        } else {
            perturb(b.pitch1, f0);
        }
        need_seed_ = false;
    }
    if (b.gate) {
        gate_off_ = 0;
        reaimed_ = false;
    } else if (gate_off_ < (1u << 30)) {
        gate_off_ += n;
    }

    // macros ramp across the block; they are evaluated at each generation
    const float a0 = clamp01(b.a0), b0 = clamp01(b.b0), c0 = clamp01(b.c0);
    const float da = (clamp01(b.a1) - a0) * inv_n, db = (clamp01(b.b1) - b0) * inv_n,
                dc = (clamp01(b.c1) - c0) * inv_n;

    uint32_t inc = b.inc0, phase = phase_;
    const int32_t dinc = (int32_t)(b.inc1 - b.inc0) / (int32_t)n;
    int wrapc = wrapc_;
    float g = g_, gt = g_t_;
    const float* rd = tab_[cur_];
    const float* pv = tab_[ring_prev(cur_)];
    // The seam: in chaotic regimes every new cycle starts with a step (like
    // hard sync).  A short crossfade from the old cycle (mid and side, at the
    // old cycle's own gain) takes the click out at low notes.  It is at most an
    // eighth of a cycle, and it carries on across block boundaries.
    const float* p2 = tab_[ring_prev(ring_prev(cur_))];
    int xf = xf_;
    float xf_step = xf_step_, go = go_;
    int xf_len = (int)(rate_ / f_hi * 0.125f);
    if (xf_len > kSeamFade) xf_len = kSeamFade;
    // After a reseed without a snap, the side is muted for one generation and
    // faded in over the next (sg runs from -1 to 1, the gain is max(sg, 0)).
    float sg = sg_, sgo = sgo_;
    bool sg_arm = sg_arm_;
    float dsg = (float)b.inc1 * kInv2To32 / (float)skip;   // per sample: 1 per generation
    if (dsg < 10.0f / rate_) dsg = 10.0f / rate_;          // within 0.2 s however low the note
    // samples left in the ramp (an integer test per sample: on the A8 a float
    // compare that feeds a branch stalls the pipeline)
    int sgn = sgn_;
    for (unsigned i = 0; i < n; ++i) {
        const uint32_t old = phase;
        inc += (uint32_t)dinc;
        phase += inc;
        if (phase < old && ++wrapc >= skip) {
            wrapc = 0;
            const float t = (float)(i + 1);
            const bool push = --row_wait_ <= 0;
            if (push) row_wait_ = gs_;
            generation(a0 + da * t, b0 + db * t, c0 + dc * t, push);
            rd = tab_[cur_];
            pv = tab_[ring_prev(cur_)];
            p2 = tab_[ring_prev(ring_prev(cur_))];
            gt = g_t_;
            go = g;               // the old cycle fades out at its own gain (and side gain);
            sgo = sg > 0.0f ? (sg < 1.0f ? sg : 1.0f) : 0.0f;
            if (g > gt) g = gt;   // the new one starts at the safe gain (louder or peakier)
            xf = xf_len;
            xf_step = 1.0f / (float)(xf_len + 1);
            if (sg_arm) {
                sg = -1.0f;
                sgn = (int)(2.0f / dsg) + 1;
                sg_arm = false;
            }
        }
        const uint32_t k = phase >> 26;
        const float fr = (float)(phase & 0x03FFFFFFu) * (1.0f / 67108864.0f);
        const float r0 = rd[k], p0 = pv[k];
        const float y = r0 + (rd[k + 1] - r0) * fr;
        const float yp = p0 + (pv[k + 1] - p0) * fr;
        g += (gt - g) * kGainSmooth;
        float o = y * g;
        float s = (y - yp) * g;
        if (sgn > 0) {
            s *= sg > 0.0f ? (sg < 1.0f ? sg : 1.0f) : 0.0f;
            sg += dsg;
            if (--sgn == 0) sg = 1.0f;
        }
        if (xf > 0) {
            const float w = 1.0f - (float)xf * xf_step;
            const float q0 = p2[k];
            const float yo = yp * go;
            const float so = (yp - (q0 + (p2[k + 1] - q0) * fr)) * go * sgo;   // the old cycle's own side
            o = yo + (o - yo) * w;
            s = so + (s - so) * w;
            --xf;
        }
        out[i] = o;
        side[i] = kSideGain * s;
    }
    phase_ = phase;
    wrapc_ = wrapc;
    g_ = g;
    xf_ = xf;
    xf_step_ = xf_step;
    go_ = go;
    sg_ = sg;
    sgo_ = sgo;
    sgn_ = sgn;
    sg_arm_ = sg_arm;
    sanitize();

    // ---- picture, about 30 times a second ----
    pub_acc_ += n;
    if (pub_acc_ >= (unsigned)(rate_ * (1.0f / 30.0f))) {
        pub_acc_ = 0;
        publish_scope();
    }
}

// Nothing here can go non-finite by construction (sines and convex
// combinations keep |x| <= 1, the seed is sanitised), but a bad value must
// never stick: re-seed from a plain sine.
void FrostEngine::sanitize() {
    float sum = 0.0f;
    for (int i = 0; i < N; ++i) sum += x_[i] + tab_[0][i] + tab_[1][i] + tab_[2][i];
    if (sane(sum) && sane(g_) && sane(g_t_) && g_ >= 0.0f && sane(var_s_) && sane(go_) && sane(sg_) && sane(sgo_) &&
        sane(xf_step_))
        return;
    for (int i = 0; i < N; ++i) x_[i] = 0.4f * tmpl_[i];
    for (int i = 0; i < N; ++i) tab_[0][i] = tab_[1][i] = tab_[2][i] = x_[i];
    tab_[0][N] = tab_[1][N] = tab_[2][N] = x_[0];
    g_ = g_t_ = go_ = 1.0f;
    var_s_ = 0.08f;
    xf_ = 0;
    xf_step_ = 1.0f;
    sg_ = sgo_ = 1.0f;
    sgn_ = 0;
    sg_arm_ = false;
}

void FrostEngine::publish_scope() {
    ScopeData& d = sd_;
    // Kaneko's space-time diagram: one generation per row, newest on top
    d.gw = kCols;
    d.gh = kRows;
    for (int r = 0; r < kRows; ++r)
        memcpy(&d.grid[r * kCols], rows_[(row_head_ + r) % kRows], sizeof(float) * kCols);
    // the return map (x_t, x_t+1): 16 cells over the last 16 rows, as dots
    d.joined = false;
    int np = 0;
    for (int r = 0; r < kRows; ++r) {
        const float* mp = map_[r];
        for (int j = 0; j < kMapCells; ++j) {
            const float xo = mp[2 * j], xn = mp[2 * j + 1];
            if (xo == 0.0f && xn == 0.0f) continue;   // not written yet
            d.pts[2 * np] = 0.5f + kMapX * clamp1(xo);
            d.pts[2 * np + 1] = 0.5f + kMapY * clamp1(xn);
            ++np;
        }
    }
    d.npts = np;
    // the cycle being played
    const float* rd = tab_[cur_];
    const float gd = g_ * kWaveGain;
    d.nwave = 256;
    for (int i = 0; i < 256; ++i) {
        const int k = i >> 2;
        const float fr = (float)(i & 3) * 0.25f;
        d.wave[i] = clamp1((rd[k] + (rd[k + 1] - rd[k]) * fr) * gd);
    }
    scope_.publish(d);
}

}  // namespace fr

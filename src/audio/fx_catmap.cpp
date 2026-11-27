#include "audio/fx_catmap.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#if defined(__ARM_NEON__) || defined(__ARM_NEON)
#include <arm_neon.h>
#define CATMAP_NEON 1
#endif

namespace fr {

namespace {

const float kBypassBelow = 0.002f;   // MIX below this: nothing is read, the input passes untouched
const float kPassGain = 0.93f;       // -0.63 dB per dream pass
const float kDreamAfter = 0.50f;     // s after the gate fell: the dream begins (the design's 0.3 s
                                     // made dream fills of a few ms out of GENERATE's rests)
const float kDreamTail = 0.15f;      // s of release at the end of the frozen window
const float kCancel = 0.05f;         // s: a note fades a dream out this fast
const float kMixTime = 0.020f;       // s: MIX smoothing
const float kDreamPeak = 0.003f;     // a dream needs a window peak above -50 dBFS ...
const float kLoudSlice = 0.001f;     // ... and kMinLoud slices above -60 dBFS
const int kMinLoud = 8;
const float kInputLimit = 64.0f;     // anything beyond (or NaN) is garbage and never recorded
const float kRefractory = 1.5f;      // s: no new dream this soon after the last one began
const unsigned kRecMargin = 512;     // frames a recording dream keeps clear of its window, beyond a cancel
const unsigned kBlank = CatmapEffect::kWindow + CatmapEffect::kXf;   // frames blanked after a reset
const unsigned kBlankRate = 8;       // ... at this many frames per processed sample (done in 0.18 s)
const uint32_t kNever = 0x40000000u;

// the picture: a 30 x 12 heat map (square cells at 468 x 186, the shape the FX page keeps)
const int kGridW = 30, kGridH = 12;
const int kMosaicX = 17;             // first column of the 5 x 5 mosaic (blocks of 2 x 2 cells)
const float kPlotX = 0.12f;          // the permutation plot, as tall as the mosaic
const float kPlotY = 1.0f / 12.0f;
const float kPlotH = 10.0f / 12.0f;
const float kPlotW = kPlotH * (186.0f / 468.0f);

inline float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }   // NaN -> 0

// centred residue mod 5: -2..2
inline int cmod5(int v) {
    v %= 5;
    if (v < 0) v += 5;
    return v > 2 ? v - 5 : v;
}

// true if every sample is finite and below kInputLimit
bool input_ok(const float* l, const float* r, unsigned n) {
#ifdef CATMAP_NEON
    // NEON max propagates NaN (default NaN), so one comparison at the end catches it
    float32x4_t m = vdupq_n_f32(0.0f);
    unsigned i = 0;
    for (; i + 4 <= n; i += 4) {
        m = vmaxq_f32(m, vabsq_f32(vld1q_f32(l + i)));
        m = vmaxq_f32(m, vabsq_f32(vld1q_f32(r + i)));
    }
    float32x2_t h = vpmax_f32(vget_low_f32(m), vget_high_f32(m));
    h = vpmax_f32(h, h);
    if (!(vget_lane_f32(h, 0) < kInputLimit)) return false;
    for (; i < n; ++i)
        if (!(fabsf(l[i]) < kInputLimit) || !(fabsf(r[i]) < kInputLimit)) return false;
    return true;
#else
    for (unsigned i = 0; i < n; ++i)
        if (!(fabsf(l[i]) < kInputLimit) || !(fabsf(r[i]) < kInputLimit)) return false;
    return true;
#endif
}

inline float sane(float x) {
    if (x > -kInputLimit && x < kInputLimit) return x;
    return x > 0.0f ? kInputLimit : (x < 0.0f ? -kInputLimit : 0.0f);   // NaN -> 0
}

}  // namespace

CatmapEffect::CatmapEffect()
    : rate_(44100.0f), ring_(NULL), w_(0), fresh_(0), j_(0), o_(0), base_(0), src_(0), cont_(0), sp_(0),
      sw_(0.0f), cw_(0.0f), k_(0), kq_(0), kq_set_(false), k_ui_(-1), mode_(kEcho), valid_(false), k0_(0), pass_(0),
      cancel_left_(0), dream_ready_(false), dream_base_(0), rec_left_(0), rec_gap_(false), since_entry_(kNever),
      gate_prev_(false), note_pending_(false), fall_w_(0), rest_(kNever), armed_(false), dream_after_(22050),
      dream_tail_(6615), cancel_len_(2205), refractory_(66150), blank_at_(0), blank_left_(0), mix_(0.0f),
      kmix_(1.0f / (kMixTime * 44100.0f)), scope_count_(0), scope_period_(1470) {
    // The cat map's iterates as slice permutations.  Slice j sits at (x, y) =
    // (j % 5, j / 5), centred on the middle slice (12), so that the map's
    // half-period iterate -I becomes the exact reversal j -> 24 - j.
    for (int k = 0; k < kPerms; ++k) {
        for (int j = 0; j < kSlices; ++j) {
            int x = j % kSide - 2, y = j / kSide - 2;
            for (int i = 0; i < k; ++i) {
                const int nx = cmod5(2 * x + y), ny = cmod5(x + y);
                x = nx;
                y = ny;
            }
            perm_[k][j] = (uint8_t)((y + 2) * kSide + (x + 2));
        }
    }
    // slice crossfade: 6t^5 - 15t^4 + 10t^3, flat at both ends (a linear ramp
    // leaves -49 dBFS of clicks on a sine, this one less than -79 dBFS)
    for (int o = 0; o < kXf; ++o) {
        const float t = (float)o * (1.0f / (float)kXf);
        xf_[o] = t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
    }
    for (int p = 0; p < kPasses + 2; ++p) pg_[p] = powf(kPassGain, (float)p);
    memset(chunk_pk_, 0, sizeof(chunk_pk_));
    cpk_[0] = cpk_[1] = 0.0f;
    memset(visited_, 0, sizeof(visited_));
    memset(&pic_, 0, sizeof(pic_));
    reset();
}

CatmapEffect::~CatmapEffect() { free(ring_); }

bool CatmapEffect::init(float rate, unsigned max_frames) {
    (void)max_frames;   // everything happens in place: nothing per block to allocate
    if (!(rate > 8000.0f && rate < 200000.0f)) rate = 44100.0f;
    rate_ = rate;
    // the slice grid is fixed in samples (58 ms at 44.1 kHz); the timings follow the rate
    dream_after_ = (unsigned)(kDreamAfter * rate + 0.5f);
    if (dream_after_ > 40000u) dream_after_ = 40000u;            // the window must stay in the ring
    dream_tail_ = (unsigned)(kDreamTail * rate + 0.5f);
    if (dream_tail_ > dream_after_ / 2) dream_tail_ = dream_after_ / 2;
    cancel_len_ = (unsigned)(kCancel * rate + 0.5f);
    if (cancel_len_ < 1) cancel_len_ = 1;
    refractory_ = (unsigned)(kRefractory * rate + 0.5f);
    kmix_ = 1.0f / (kMixTime * rate);
    scope_period_ = (unsigned)(rate / 30.0f);
    if (!ring_) ring_ = (float*)calloc(2u * kRing, sizeof(float));
    if (!ring_) return false;
    // commit the pages now (calloc maps them lazily) so that the audio thread
    // never takes a page fault; a second init() starts from silence too
    memset(ring_, 0, 2u * kRing * sizeof(float));
    memset(chunk_pk_, 0, sizeof(chunk_pk_));
    reset();
    blank_left_ = 0;                      // the whole ring is silence already
    fresh_ = kBlank;
    return true;
}

// Counters only: the ring is not cleared here (1 MB is too much for the audio
// thread).  The window before this point is blanked over the next 0.18 s and
// then counts as recorded silence; nothing older is ever read again.
void CatmapEffect::reset() {
    mode_ = kEcho;
    fresh_ = 0;
    blank_at_ = w_ - kBlank;
    blank_left_ = kBlank;
    {   // its level: silence (cheap, 251 entries)
        const uint32_t first = blank_at_ >> kChunkBits;
        const unsigned count = (((blank_at_ & ((1u << kChunkBits) - 1)) + kBlank - 1) >> kChunkBits) + 1;
        for (unsigned c = 0; c < count; ++c) chunk_pk_[(first + c) & (kChunks - 1)] = 0.0f;
    }
    valid_ = false;
    j_ = 0;
    o_ = 0;
    base_ = w_ - (uint32_t)kWindow;
    k_ = kq_;
    sp_ = perm_[k_][0];
    src_ = base_ + (uint32_t)(sp_ * kSlice);
    cont_ = src_;
    sw_ = cw_ = 0.0f;
    k0_ = k_;
    // TWIST is taken afresh at the next block, with no hysteresis against the
    // last choice: the same TWIST always starts the same map (the first slice,
    // still on the old one, is silent)
    kq_set_ = false;
    k_ui_.store(-1, std::memory_order_relaxed);
    pass_ = 0;
    cancel_left_ = 0;
    dream_ready_ = false;
    rec_left_ = 0;
    rec_gap_ = false;
    since_entry_ = kNever;
    gate_prev_ = false;
    note_pending_ = false;
    rest_ = kNever;
    armed_ = false;
    mix_ = 0.0f;
    cpk_[0] = cpk_[1] = 0.0f;
    memset(visited_, 0, sizeof(visited_));
    // A quarter period in (ZENO starts at a half, XRUN at three quarters):
    // after the synth resets every effect at once, their pictures are still
    // built in different blocks.
    scope_count_ = scope_period_ / 4;
}

// --- time ------------------------------------------------------------------------
// The dream's gain at `d` samples from now (pass gain, last-pass fade, cancel
// fade), times mix.  Continuous everywhere: the pass gain falls linearly from
// 0.93^pass to 0.93^(pass + 1) across each pass instead of stepping.
float CatmapEffect::gain_at(unsigned d, float mix) const {
    if (mode_ != kDream) return mix;   // echo: the slice weights decide what plays
    const unsigned pos = j_ * (unsigned)kSlice + o_ + d;   // samples into this pass (<= kWindow)
    const float u = (float)pos * (1.0f / (float)kWindow);
    float g = pg_[pass_] + (pg_[pass_ + 1] - pg_[pass_]) * u;
    if (pass_ == kPasses) g *= 1.0f - u;                    // the tenth pass, back home, fades out
    if (cancel_left_ > 0) g *= (float)(cancel_left_ - d) / (float)cancel_len_;
    return g * mix;
}

// The next output slice.  It starts with a crossfade from the continuation of
// the previous slice's source.
void CatmapEffect::next_slice() {
    o_ = 0;
    const uint32_t prev_src = src_;
    float prev_sw = sw_;
    if (++j_ == (unsigned)kSlices) {
        j_ = 0;
        if (mode_ == kDream) {
            if (++pass_ > kPasses) {
                end_dream();
                prev_sw = 0.0f;           // faded to silence: nothing to continue
            } else {
                k_ = (k0_ + pass_) % kPerms;
                visited_[k_] = true;
            }
        } else {
            base_ = w_ - (uint32_t)kWindow;          // the window just recorded
            valid_ = fresh_ >= (uint32_t)kWindow;
            sw_ = (mode_ == kEcho && valid_) ? 1.0f : 0.0f;
        }
    }
    if (mode_ != kDream) k_ = kq_;        // TWIST changes only here
    sp_ = perm_[k_][j_];
    src_ = base_ + (uint32_t)(sp_ * kSlice);
    // The true continuation, also in a dream: after the window's last slice it
    // reads the first samples of the 0.15 s recorded past the window's end,
    // which stay intact through the dream (wrapping to the window's start
    // instead would be a hard jump).
    cont_ = prev_src + (uint32_t)kSlice;
    cw_ = prev_sw;                        // 0: this slice fades in from silence
}

// 0.5 s after the gate fell (or later, after the refractory period): is the
// window that ends 0.15 s after the fall worth dreaming?
void CatmapEffect::try_dream() {
    armed_ = false;
    if (mode_ != kEcho || blank_left_ > 0) return;
    const uint32_t b = fall_w_ + (uint32_t)dream_tail_ - (uint32_t)kWindow;
    if (w_ - b > fresh_) return;          // not all of it was recorded since the last start
    // too old to freeze safely (cannot happen with a 1.5 s refractory period)
    if (w_ - b + cancel_len_ + kRecMargin + kXf >= (uint32_t)kRing) return;
    float wpk = 0.0f;
    int loud = 0;
    for (int s = 0; s < kSlices; ++s) {
        const uint32_t a = b + (uint32_t)(s * kSlice);
        const uint32_t first = a >> kChunkBits;
        const unsigned count = (((a & ((1u << kChunkBits) - 1)) + kSlice - 1) >> kChunkBits) + 1;
        float p = 0.0f;
        for (unsigned c = 0; c < count; ++c) {
            const float v = chunk_pk_[(first + c) & (kChunks - 1)];
            if (v > p) p = v;
        }
        if (p > wpk) wpk = p;
        if (p >= kLoudSlice) ++loud;
    }
    if (!(wpk >= kDreamPeak) || loud < kMinLoud) return;
    dream_base_ = b;
    dream_ready_ = true;                  // begins as soon as the echo is not in a crossfade
}

void CatmapEffect::enter_dream() {
    dream_ready_ = false;
    mode_ = kDream;
    k0_ = kq_;
    k_ = k0_;
    pass_ = 0;
    memset(visited_, 0, sizeof(visited_));
    visited_[k_] = true;
    // the first slice crossfades out of the echo's stream (silence if it was muted)
    cont_ = src_ + o_;
    cw_ = sw_;
    base_ = dream_base_;
    j_ = 0;
    o_ = 0;
    sp_ = perm_[k_][0];
    src_ = base_ + (uint32_t)(sp_ * kSlice);
    sw_ = 1.0f;
    since_entry_ = 0;
    // Recording goes on until it would come within a cancel's length (plus a
    // margin) of the frozen window: about 1.1 s.  A dream that a note ends
    // before then leaves a gapless recording, and the echo goes on at once.
    const uint32_t room = (uint32_t)kRing - (w_ - dream_base_);
    rec_left_ = room > cancel_len_ + kRecMargin ? room - cancel_len_ - kRecMargin : 0u;
    rec_gap_ = rec_left_ == 0;
    if (rec_gap_) fresh_ = 0;
}

// A note during a dream: fade it out over 50 ms.  Recording goes on (or
// resumes, after a gap: then the ring is no longer fresh); room for these
// 50 ms of writes was kept when the dream began, so they never reach the
// frozen window while it still plays.
void CatmapEffect::start_cancel() {
    cancel_left_ = cancel_len_;
    if (rec_gap_) {
        fresh_ = 0;
        cpk_[0] = cpk_[1] = 0.0f;
    }
}

// The cancel fade is over: the echo starts a new window grid here.  It plays
// at once (fading in) if the recording has no gap, else once a fresh window
// exists.
void CatmapEffect::end_cancel() {
    mode_ = kEcho;
    rec_left_ = 0;
    rec_gap_ = false;
    j_ = 0;
    o_ = 0;
    base_ = w_ - (uint32_t)kWindow;
    valid_ = fresh_ >= (uint32_t)kWindow;
    k_ = kq_;
    sp_ = perm_[k_][0];
    src_ = base_ + (uint32_t)(sp_ * kSlice);
    cont_ = src_;
    cw_ = 0.0f;
    sw_ = valid_ ? 1.0f : 0.0f;
}

void CatmapEffect::end_dream() {
    if (cancel_left_ > 0) {
        cancel_left_ = 0;
        end_cancel();
        return;
    }
    mode_ = kIdle;                        // home, and silent until the next note
    valid_ = false;
    sw_ = cw_ = 0.0f;
    if (rec_gap_) {                       // recording resumes after the gap
        fresh_ = 0;
        cpk_[0] = cpk_[1] = 0.0f;
    }
    rec_left_ = 0;
    rec_gap_ = false;
}

// After a reset: blank the next piece of the window before the reset point.
// When all of it is blank it counts as recorded silence.
void CatmapEffect::blank_some(unsigned frames) {
    unsigned m = frames < blank_left_ ? frames : blank_left_;
    while (m > 0) {
        const uint32_t p = blank_at_ & ((uint32_t)kRing - 1u);
        unsigned run = (unsigned)kRing - p;
        if (run > m) run = m;
        memset(ring_ + 2u * p, 0, 2u * run * sizeof(float));
        blank_at_ += run;
        blank_left_ -= run;
        m -= run;
    }
    if (blank_left_ == 0) fresh_ = fresh_ + kBlank < kNever ? fresh_ + kBlank : kNever;
}

// --- per sample --------------------------------------------------------------------
// m samples within one slice and one stretch: record (kWrite), add the wet
// (kRead), with the slice crossfade (kCross).  The gain ramps from g0 to g1
// (the value at sample i is g0 + (g1 - g0) (i + 1) / m).
template <bool kWrite, bool kRead, bool kCross>
void CatmapEffect::run(float* l, float* r, unsigned m, float g0, float g1) {
    float* const ring = ring_;
    const uint32_t mask = (uint32_t)kRing - 1u;
    uint32_t wp = w_, sp = src_ + o_, cp = cont_ + o_;
    const float* const xf = xf_ + (o_ < (unsigned)kXf ? o_ : 0);
    const float dg = (g1 - g0) / (float)m;
#ifdef CATMAP_NEON
    float32x2_t pk = vld1_f32(cpk_);
    float32x2_t g = vdup_n_f32(g0);
    const float32x2_t vdg = vdup_n_f32(dg);
    const float32x2_t vsw = vdup_n_f32(sw_), vcw = vdup_n_f32(cw_);
    float32x2_t x = vdup_n_f32(0.0f);
    for (unsigned i = 0; i < m; ++i) {
        // the reads run 1.45-2.9 s behind the writes, far outside the caches:
        // ask for each 64-byte line 48 frames ahead (once per line)
        if (kRead && (sp & 7u) == 0) __builtin_prefetch(ring + 2u * ((sp + 48u) & mask));
        if (kRead && kCross && (cp & 7u) == 0) __builtin_prefetch(ring + 2u * ((cp + 48u) & mask));
        x = vld1_lane_f32(l + i, x, 0);
        x = vld1_lane_f32(r + i, x, 1);
        if (kWrite) {
            vst1_f32(ring + 2u * (wp & mask), x);
            ++wp;
            pk = vmax_f32(pk, vabs_f32(x));
        }
        if (kRead) {
            float32x2_t y = vld1_f32(ring + 2u * (sp & mask));
            ++sp;
            if (kCross) {
                const float32x2_t c = vmul_f32(vld1_f32(ring + 2u * (cp & mask)), vcw);
                ++cp;
                y = vmla_f32(c, vsub_f32(vmul_f32(y, vsw), c), vld1_dup_f32(xf + i));
            }
            g = vadd_f32(g, vdg);
            x = vmla_f32(x, y, g);
            vst1_lane_f32(l + i, x, 0);
            vst1_lane_f32(r + i, x, 1);
        }
    }
    if (kWrite) vst1_f32(cpk_, pk);
#else
    float pkl = cpk_[0], pkr = cpk_[1];
    const float sw = sw_, cw = cw_;
    float g = g0;
    for (unsigned i = 0; i < m; ++i) {
        const float xl = l[i], xr = r[i];
        if (kWrite) {
            float* q = ring + 2u * (wp & mask);
            q[0] = xl;
            q[1] = xr;
            ++wp;
            if (fabsf(xl) > pkl) pkl = fabsf(xl);
            if (fabsf(xr) > pkr) pkr = fabsf(xr);
        }
        if (kRead) {
            const float* s = ring + 2u * (sp & mask);
            ++sp;
            float yl = s[0], yr = s[1];
            if (kCross) {
                const float* c = ring + 2u * (cp & mask);
                ++cp;
                const float cl = c[0] * cw, cr = c[1] * cw;
                yl = cl + (yl * sw - cl) * xf[i];
                yr = cr + (yr * sw - cr) * xf[i];
            }
            g += dg;
            l[i] = xl + g * yl;
            r[i] = xr + g * yr;
        }
    }
    if (kWrite) { cpk_[0] = pkl; cpk_[1] = pkr; }
#endif
}

// --- one block ---------------------------------------------------------------------
void CatmapEffect::process(float* l, float* r, unsigned n, float amount, float aux, bool gate) {
    if (n == 0) return;
    if (!ring_) return;   // init failed: stay a bypass

    // TWIST: the iterate round(10 TWIST), with a little hysteresis against a trembling finger
    const float kx = clamp01(aux) * 10.0f;
    if (!kq_set_ || fabsf(kx - (float)kq_) > 0.6f) {
        int k = (int)(kx + 0.5f);
        kq_ = k > kPerms - 1 ? kPerms - 1 : k;
        kq_set_ = true;
        k_ui_.store(kq_, std::memory_order_relaxed);   // the TWIST readout applies this rule to it
    }

    // the gate: a note ends a dream; 0.5 s after the last release, one may begin
    const bool note = gate || note_pending_;
    note_pending_ = false;
    if (note) {
        if (mode_ == kDream && cancel_left_ == 0) start_cancel();
        else if (mode_ == kIdle) mode_ = kEcho;   // back at the next window, once it is fresh
        rest_ = kNever;
        armed_ = true;
        dream_ready_ = false;
    } else if (gate_prev_) {
        fall_w_ = w_;
        rest_ = 0;
    }
    gate_prev_ = gate;
    // the decision: 0.5 s into the rest, but not within 1.5 s of the last
    // dream's start (then it waits, if the rest goes on)
    unsigned event_at = n + 1;            // none in this block
    if (armed_ && rest_ < kNever) {       // a rest is going on (kNever: a note is held)
        unsigned need = rest_ < dream_after_ ? dream_after_ - rest_ : 0u;
        if (since_entry_ < refractory_ && refractory_ - since_entry_ > need) need = refractory_ - since_entry_;
        if (need <= n) event_at = need;
    }
    rest_ = rest_ + n < kNever ? rest_ + n : kNever;

    // MIX: squared taper, smoothed (exponential across blocks, linear inside one)
    float a = clamp01(amount);
    if (a < kBypassBelow) a = 0.0f;
    const float target = a * a;
    const float mix0 = mix_;
    float mix1 = target + (mix0 - target) * expf(-(float)n * kmix_);
    if (fabsf(mix1 - target) < 1.0e-5f || !(mix1 >= 0.0f && mix1 <= 1.0f)) mix1 = target;
    mix_ = mix1;

    // garbage (NaN, Inf, absurd levels) never reaches the ring
    if (!input_ok(l, r, n)) {
        for (unsigned i = 0; i < n; ++i) {
            l[i] = sane(l[i]);
            r[i] = sane(r[i]);
        }
    }
    if (blank_left_ > 0) blank_some(kBlankRate * n);

    const float inv_n = 1.0f / (float)n;
    unsigned i = 0;
    if (event_at == 0) {                  // due exactly at the block start
        try_dream();
        if (dream_ready_ && o_ >= (unsigned)kXf) enter_dream();
    }
    while (i < n) {
        // a dream records while it can (rec_left_), and again from a cancel on
        const bool dream_rec = mode_ == kDream && cancel_left_ == 0 && rec_left_ > 0;
        const bool writing = mode_ != kDream || cancel_left_ > 0 || dream_rec;
        unsigned m = n - i;
        const unsigned to_edge = (o_ < (unsigned)kXf ? (unsigned)kXf : (unsigned)kSlice) - o_;
        if (m > to_edge) m = to_edge;
        if (writing) {
            const unsigned to_chunk = (1u << kChunkBits) - (w_ & ((1u << kChunkBits) - 1));
            if (m > to_chunk) m = to_chunk;
        }
        if (cancel_left_ > 0 && m > cancel_left_) m = cancel_left_;
        if (dream_rec && m > rec_left_) m = rec_left_;
        if (event_at <= n && event_at > i && m > event_at - i) m = event_at - i;

        const float g0 = gain_at(0, mix0 + (mix1 - mix0) * ((float)i * inv_n));
        const float g1 = gain_at(m, mix0 + (mix1 - mix0) * ((float)(i + m) * inv_n));
        const bool cross = o_ < (unsigned)kXf;
        const bool reading = (g0 != 0.0f || g1 != 0.0f) && (sw_ != 0.0f || (cross && cw_ != 0.0f));
        float* const L = l + i;
        float* const R = r + i;
        if (writing) {
            if (reading) {
                if (cross) run<true, true, true>(L, R, m, g0, g1);
                else run<true, true, false>(L, R, m, g0, g1);
            } else {
                run<true, false, false>(L, R, m, g0, g1);
            }
            w_ += m;
            if (fresh_ < kNever) fresh_ += m;
            if ((w_ & ((1u << kChunkBits) - 1)) == 0) {   // a 256-sample stretch is complete
                chunk_pk_[((w_ - 1u) >> kChunkBits) & (kChunks - 1)] = cpk_[0] > cpk_[1] ? cpk_[0] : cpk_[1];
                cpk_[0] = cpk_[1] = 0.0f;
            }
        } else if (reading) {
            if (cross) run<false, true, true>(L, R, m, g0, g1);
            else run<false, true, false>(L, R, m, g0, g1);
        }
        if (dream_rec) {
            rec_left_ -= m;
            if (rec_left_ == 0) {         // any further write would reach the frozen window: stop
                rec_gap_ = true;
                fresh_ = 0;
            }
        }
        since_entry_ = since_entry_ + m < kNever ? since_entry_ + m : kNever;
        o_ += m;
        i += m;
        if (cancel_left_ > 0) {
            cancel_left_ -= m;
            if (cancel_left_ == 0) end_cancel();
        }
        if (o_ == (unsigned)kSlice) next_slice();
        if (i == event_at) try_dream();
        if (dream_ready_ && o_ >= (unsigned)kXf) enter_dream();
    }
    // nothing above can produce a non-finite value from sane input; be sure anyway
    if (!(cpk_[0] < kInputLimit + 1.0f) || !(cpk_[1] < kInputLimit + 1.0f)) cpk_[0] = cpk_[1] = 0.0f;
    update_scope(n);
}

// --- the picture -------------------------------------------------------------------
void CatmapEffect::update_scope(unsigned n) {
    scope_count_ += n;
    if (scope_count_ < scope_period_) return;
    scope_count_ = 0;
    ScopeData& d = pic_;
    d.nwave = 0;
    d.joined = false;
    const bool dreaming = mode_ == kDream;
    const bool live = dreaming || (sw_ > 0.0f && mix_ > 0.0f);
    const float dim = live ? 1.0f : 0.45f;
    const int k = k_ >= 0 && k_ < kPerms ? k_ : 0;
    const int now = (int)j_ < kSlices ? (int)j_ : 0;

    // the mosaic: output slices in playing order, row by row, shaded by source time
    d.gw = kGridW;
    d.gh = kGridH;
    memset(d.grid, 0, sizeof(float) * kGridW * kGridH);
    for (int s = 0; s < kSlices; ++s) {
        float v = (0.10f + 0.55f * (float)perm_[k][s] * (1.0f / 24.0f)) * dim;
        if (s == now && live) v = 1.0f;
        float* g = d.grid + (1 + 2 * (s / kSide)) * kGridW + kMosaicX + 2 * (s % kSide);
        g[0] = g[1] = g[kGridW] = g[kGridW + 1] = v;
    }
    // the ten iterates along the bottom: the one in use lit, a dream's visited ones glowing
    for (int q = 0; q < kPerms; ++q) {
        float v = dreaming && visited_[q] ? 0.40f : 0.14f;
        if (q == k) v = 1.0f;
        d.grid[(kGridH - 1) * kGridW + kMosaicX + q] = v;
    }

    // the permutation: x = output slice, y = the source slice it plays; each
    // dot is four points (about 4 x 4 px on the pad)
    float* p = d.pts;
    int np = 0;
    const float cx = kPlotW / (float)kSlices, cy = kPlotH / (float)kSlices;
    const float px = 1.0f / 468.0f, py = 1.0f / 186.0f;
    for (int s = 0; s < kSlices; ++s) {
        const float x0 = kPlotX + ((float)s + 0.5f) * cx, y0 = kPlotY + ((float)perm_[k][s] + 0.5f) * cy;
        for (int q = 0; q < 4; ++q) {
            p[2 * np] = x0 + ((q & 1) ? px : -px);
            p[2 * np + 1] = y0 + ((q & 2) ? py : -py);
            ++np;
        }
    }
    if (live) {   // a ring round the slice now playing
        const float x0 = kPlotX + ((float)now + 0.5f) * cx, y0 = kPlotY + ((float)perm_[k][now] + 0.5f) * cy;
        const float rx = 8.0f / 468.0f, ry = 8.0f / 186.0f;
        const float ox[4] = {rx, 0.0f, -rx, 0.0f}, oy[4] = {0.0f, ry, 0.0f, -ry};
        for (int q = 0; q < 4; ++q) {
            p[2 * np] = clamp01(x0 + ox[q]);
            p[2 * np + 1] = clamp01(y0 + oy[q]);
            ++np;
        }
    }
    // corner marks of the plot
    const float bx = 5.0f / 468.0f, by = 5.0f / 186.0f;
    for (int c = 0; c < 4; ++c) {
        const float x0 = kPlotX + ((c & 1) ? kPlotW : 0.0f), y0 = kPlotY + ((c & 2) ? kPlotH : 0.0f);
        const float sx = (c & 1) ? -1.0f : 1.0f, sy = (c & 2) ? -1.0f : 1.0f;
        p[2 * np] = x0;
        p[2 * np + 1] = y0;
        ++np;
        for (int t = 1; t <= 2; ++t) {
            p[2 * np] = x0 + sx * bx * (float)t;
            p[2 * np + 1] = y0;
            ++np;
            p[2 * np] = x0;
            p[2 * np + 1] = y0 + sy * by * (float)t;
            ++np;
        }
    }
    d.npts = np;
    scope_.publish(d);
}

}  // namespace fr

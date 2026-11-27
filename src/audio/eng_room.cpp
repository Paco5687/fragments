#include "audio/eng_room.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "audio/tables.h"

#if defined(__ARM_NEON__) || defined(__ARM_NEON)
#include <arm_neon.h>
#define ROOM_NEON 1
#endif

namespace fr {

namespace {

inline float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline bool finite_f(float v) { return v == v && v < 1e30f && v > -1e30f; }
inline bool differs(float x, float y) { return x < y || x > y; }   // never true for NaN

const float kTwoTo32 = 4294967296.0f;
const float kTwoPi = 6.283185307f;

// Mode ratio sets: string, pipe, membrane/room, bar/bell.
const float kSets[4][RoomEngine::kModes] = {
    {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f},
    {1.0f, 3.0f, 5.0f, 7.0f, 9.0f, 11.0f, 13.0f, 15.0f},
    {1.0f, 1.594f, 2.136f, 2.296f, 2.653f, 2.918f, 3.156f, 3.501f},
    {1.0f, 2.756f, 5.404f, 8.933f, 13.344f, 18.638f, 24.814f, 31.877f},
};

// Level targets of the two normalisers (RMS).
const float kInTarget = 0.55f;
const float kWetTarget = 0.65f;

}  // namespace

RoomEngine::RoomEngine()
    : rate_(44100.0f), mem_(NULL), noise_(NULL), hist_(NULL), ring_mask_(0), fb_(11), p_(0), p_old_(0),
      xf_pos_(-1), primed_(false), relisten_(false), seen_(false), last_inc1_(0), last_a1_(0), last_b1_(0),
      last_c1_(0), dcx_(0), dcy_(0), u1_(0), u2_(0), p_in_(0), in_gain_(1), pk_in_(0), burst_(0), bloom_(0),
      a2_(0), g_(0), share0_(1), anc_(0), anx_(0), any_(0), fi_(0), fq_(0), fp_(0), fs_(1), phase_(0), p_wet_(0), wet_gain_(1), wetmix_(0), gen_len_(44100), hist_pos_(0),
      pub_count_(0), gen_pos_(0), slice_(0), slice_end_(1), slice_e_(0), slice_n_(0), row_head_(0) {
    wofs_ = 0;
    for (int k = 0; k < kModes; ++k) {
        y1_[k] = y2_[k] = a1_[k] = on_[k] = amp2_[k] = es_[k] = 0.0f;
        cosw_[k] = 1.0f;
        ratio_[k] = kSets[0][k];
    }
    memset(row_, 0, sizeof(row_));
    memset(rows_, 0, sizeof(rows_));
    memset(&sd_, 0, sizeof(sd_));
}

RoomEngine::~RoomEngine() {
    free(noise_);
    free(hist_);
}

bool RoomEngine::init(float rate, unsigned max_frames) {
    (void)max_frames;   // longer blocks are split into kChunk pieces
    rate_ = rate;
    if (!noise_) noise_ = (float*)calloc(kNoise, sizeof(float));
    if (!hist_) hist_ = (float*)calloc(kHist, sizeof(float));
    if (!noise_ || !hist_) return false;
    Lcg rng;
    rng.state = 0x52304dU;
    for (int i = 0; i < kNoise; ++i) noise_[i] = rng.bipolar();
    reset(rate);
    return true;
}

void RoomEngine::reset(float rate) {
    rate_ = rate;
    p_ = p_old_ = 0;
    xf_pos_ = -1;
    primed_ = false;
    relisten_ = false;
    seen_ = false;
    dcx_ = dcy_ = u1_ = u2_ = 0.0f;
    p_in_ = 0.0f;
    in_gain_ = 1.0f;
    pk_in_ = 0.0f;
    burst_ = 0.0f;
    bloom_ = 0;
    for (int k = 0; k < kModes; ++k) {
        y1_[k] = y2_[k] = a1_[k] = on_[k] = amp2_[k] = es_[k] = 0.0f;
        cosw_[k] = 1.0f;
    }
    a2_ = g_ = 0.0f;
    share0_ = 1.0f;
    anc_ = anx_ = any_ = 0.0f;
    fi_ = fq_ = fp_ = 0.0f;
    fs_ = 1.0f;
    phase_ = 0;
    p_wet_ = 0.0f;
    wet_gain_ = 1.0f;
    wetmix_ = 0.0f;
    if (hist_) memset(hist_, 0, sizeof(float) * kHist);
    hist_pos_ = 0;
    pub_count_ = 0;
    gen_pos_ = 0;
    slice_ = 0;
    slice_end_ = 1;
    slice_e_ = 0.0f;
    slice_n_ = 0;
    memset(row_, 0, sizeof(row_));
    memset(rows_, 0, sizeof(rows_));
    row_head_ = 0;
}

void RoomEngine::render(float* out, float* side, unsigned n, const EngineBlock& b) {
    if (!noise_ || !hist_) {   // init() failed or was never called
        memset(out, 0, sizeof(float) * n);
        memset(side, 0, sizeof(float) * n);
        return;
    }
    // A silent voice the synth has re-aimed: it snaps pitch and macros to
    // their targets only while its envelope is below 1e-4 (-80 dB), so a
    // block's start values differ from the last block's end values then and
    // only then, but it calls reset() only on a wake from sleep (with the
    // effects on, 1.6 s or 8 s after the sound stopped).  The input level
    // followers are primed afresh from the past as it is now, as after a
    // sleep.  Their 2 s memory of the last phrase otherwise outlived a
    // silent past: the room tone stayed a faint hiss instead of the breath,
    // the knock was halved, and the next note faded out instead of blooming.
    // The room itself keeps ringing (when the past still sounds, as with
    // RUIN replaying it, it is still fed).  (NaN never counts as a change.)
    if (n && seen_ && (b.inc0 != last_inc1_ || differs(b.a0, last_a1_) || differs(b.b0, last_b1_) ||
                       differs(b.c0, last_c1_)))
        relisten_ = true;
    if (n) {
        seen_ = true;
        last_inc1_ = b.inc1;
        last_a1_ = b.a1;
        last_b1_ = b.b1;
        last_c1_ = b.c1;
    }
    if (n <= (unsigned)kChunk) {
        wofs_ = 0;
        render_chunk(out, side, n, b);
        return;
    }
    // A longer block: pieces with the controls interpolated across the whole.
    unsigned done = 0;
    while (done < n) {
        unsigned m = n - done;
        if (m > (unsigned)kChunk) m = kChunk;
        const float t0 = (float)done / (float)n, t1 = (float)(done + m) / (float)n;
        EngineBlock s = b;
        const float di = (float)b.inc1 - (float)b.inc0;
        s.inc0 = (uint32_t)((float)b.inc0 + di * t0);
        s.inc1 = (uint32_t)((float)b.inc0 + di * t1);
        s.pitch0 = b.pitch0 + (b.pitch1 - b.pitch0) * t0;
        s.pitch1 = b.pitch0 + (b.pitch1 - b.pitch0) * t1;
        s.a0 = b.a0 + (b.a1 - b.a0) * t0; s.a1 = b.a0 + (b.a1 - b.a0) * t1;
        s.b0 = b.b0 + (b.b1 - b.b0) * t0; s.b1 = b.b0 + (b.b1 - b.b0) * t1;
        s.c0 = b.c0 + (b.c1 - b.c0) * t0; s.c1 = b.c0 + (b.c1 - b.c0) * t1;
        s.trigger = b.trigger && done == 0;
        // the synth writes the memory only after the whole block: each piece
        // reads the past from where it starts, not all from the block start
        wofs_ = done;
        render_chunk(out + done, side + done, m, s);
        done += m;
    }
}

// ---------------------------------------------------------------------------
// The read head: AGO seconds behind the write position, slewed like tape for
// small moves and crossfaded for big ones.  Fills inb_[0..n).
// ---------------------------------------------------------------------------
void RoomEngine::read_memory(unsigned n, float ago) {
    const float d_sec = 0.125f * expf(6.5f * 0.693147f * clamp01(ago));
    const MemoryRing* m = mem_;
    unsigned bits = 0;
    if (m && m->data && m->mask) {
        while (bits < 32 && (m->mask >> bits)) ++bits;
        if (((m->mask + 1u) & m->mask) != 0 || bits > 24 || bits < 14) m = NULL;   // not a usable ring
    } else {
        m = NULL;
    }
    if (!m) {
        memset(inb_, 0, sizeof(float) * n);
        gen_len_ = (unsigned)(d_sec * rate_);
        return;
    }
    if (m->mask != ring_mask_) {
        ring_mask_ = m->mask;
        fb_ = 30 - (int)bits;
        if (fb_ > 11) fb_ = 11;
        primed_ = false;   // p_ was in other units
        xf_pos_ = -1;
    }
    const unsigned size = m->mask + 1u;
    const int fb = fb_;
    float d = d_sec * rate_;
    const float dmax = (float)(size - kChunk - 8u), dmin = 4096.0f < 0.5f * dmax ? 4096.0f : 0.5f * dmax;
    d = clampf(d, dmin, dmax);
    const int32_t target = (int32_t)(d + 0.5f) << fb;
    gen_len_ = (unsigned)(d + 0.5f);
    if (!primed_) { p_ = target; xf_pos_ = -1; }

    int32_t D = 0;
    if (xf_pos_ < 0) {
        const int32_t diff = target - p_;
        const int32_t jump = (int32_t)(0.5f * rate_) << fb;
        if (diff > jump || diff < -jump) {
            p_old_ = p_;
            p_ = target;
            xf_pos_ = 0;
        } else {
            const int32_t maxd = (int32_t)n << (fb - 1);   // read speed 0.5x .. 1.5x
            D = diff > maxd ? maxd : (diff < -maxd ? -maxd : diff);
        }
    }

    const float* data = m->data;
    const unsigned mask = m->mask;
    const uint32_t one = 1u << fb;
    const uint32_t fmask = one - 1u;
    const uint32_t fullmask = (mask << fb) | fmask;
    const float finv = 1.0f / (float)one;
    const uint32_t wfx = (uint32_t)(m->write + wofs_) << fb;

    if (xf_pos_ < 0) {
        uint32_t rp = (wfx - (uint32_t)p_) & fullmask;
        if (D == 0 && (rp & fmask) == 0) {
            // the common case: whole samples, no slewing
            unsigned idx = rp >> fb;
            for (unsigned i = 0; i < n; ++i) {
                inb_[i] = data[idx];
                idx = (idx + 1u) & mask;
            }
        } else {
            const int32_t q = D / (int32_t)n;
            const int32_t rem = D - q * (int32_t)n;
            const uint32_t step = one - (uint32_t)q;
            const uint32_t extra = rem > 0 ? 0xffffffffu : (rem < 0 ? 1u : 0u);   // -sgn(rem)
            const unsigned nrem = (unsigned)(rem < 0 ? -rem : rem);
            for (unsigned i = 0; i < n; ++i) {
                const unsigned idx = rp >> fb;
                const float fr = (float)(rp & fmask) * finv;
                const float a = data[idx], c = data[(idx + 1u) & mask];
                inb_[i] = a + (c - a) * fr;
                rp = (rp + step + (i < nrem ? extra : 0u)) & fullmask;
            }
            p_ += D;
        }
    } else {
        // crossfade (equal power, piecewise linear per block) from p_old_ to p_
        const float t0 = (float)xf_pos_ / (float)kXfade;
        int end = xf_pos_ + (int)n;
        if (end > kXfade) end = kXfade;
        const float t1 = (float)end / (float)kXfade;
        const float h = 0.5f * 3.14159265f;
        float gn = sinf(h * t0), go = cosf(h * t0);
        const float dgn = (sinf(h * t1) - gn) / (float)n, dgo = (cosf(h * t1) - go) / (float)n;
        uint32_t rn = (wfx - (uint32_t)p_) & fullmask, ro = (wfx - (uint32_t)p_old_) & fullmask;
        for (unsigned i = 0; i < n; ++i) {
            gn += dgn;
            go += dgo;
            unsigned idx = rn >> fb;
            float fr = (float)(rn & fmask) * finv;
            float a = data[idx], c = data[(idx + 1u) & mask];
            const float xn = a + (c - a) * fr;
            idx = ro >> fb;
            fr = (float)(ro & fmask) * finv;
            a = data[idx]; c = data[(idx + 1u) & mask];
            const float xo = a + (c - a) * fr;
            inb_[i] = gn * xn + go * xo;
            rn = (rn + one) & fullmask;
            ro = (ro + one) & fullmask;
        }
        xf_pos_ = end >= kXfade ? -1 : end;
    }
}

// ---------------------------------------------------------------------------
// One block
// ---------------------------------------------------------------------------
void RoomEngine::render_chunk(float* out, float* side, unsigned n, const EngineBlock& b) {
    const float R = rate_;
    const float inv_n = 1.0f / (float)n;
    float f0 = (float)b.inc1 * (R / kTwoTo32);
    if (f0 < 8.0f) f0 = 8.0f;
    const float ring = clamp01(b.b1), walls = clamp01(b.c1);

    // 1. the past
    read_memory(n, b.a1);

    // 3. input level (power of this block: the read is already done)
    float pw = 0.0f, bpk = 0.0f;
    for (unsigned i = 0; i < n; ++i) {
        pw += inb_[i] * inb_[i];
        const float ax = fabsf(inb_[i]);
        if (ax > bpk) bpk = ax;
    }
    pw *= inv_n;
    if (!(pw < 100.0f)) {   // NaN or absurd levels in the memory: ignore this block
        memset(inb_, 0, sizeof(float) * n);
        pw = 0.0f;
        bpk = 0.0f;
    }
    const float k2s = 1.0f - expf(-(float)n / (2.0f * R));
    if (relisten_) pk_in_ = 0.0f;
    if (!primed_ || relisten_) p_in_ = pw;
    else p_in_ += (pw - p_in_) * k2s;
    relisten_ = false;
    if (!(p_in_ < 100.0f)) p_in_ = 0.0f;
    // peak follower (2 s): the normaliser never lifts a peak above 0.9, so
    // a sparse sound (a lone knock looped at RING 0) cannot grow each pass
    pk_in_ *= 1.0f - k2s;
    if (bpk > pk_in_) pk_in_ = bpk;
    const float rms_in = sqrtf(p_in_);
    const float gate = clamp01((rms_in - 0.001f) * (1.0f / 0.003f));
    const float rms_norm = clampf(kInTarget / (rms_in + 1e-9f), 0.5f, 8.0f);
    float in_norm = rms_norm;
    const float pk_cap = 0.9f / (pk_in_ + 1e-6f);
    if (in_norm > pk_cap) in_norm = pk_cap;
    // what the peak cap took away, the wet AGC may give back (its ceiling),
    // so a spiky past does not starve the room
    const float cap_comp = clampf(gate * rms_norm / in_norm + (1.0f - gate), 1.0f, 2.5f);
    const float in_target = gate * in_norm + (1.0f - gate);

    // 4. knock
    if (b.trigger) {
        burst_ = (rms_in < 0.01f ? 0.6f : 0.3f) * (0.4f + 0.6f * ring);
        bloom_ = (unsigned)(0.3f * R);   // a new note blooms fast (see the wet AGC)
    }
    const float bdec = expf(-1.0f / (0.015f * R));

    // 6. the room's chord so far: each mode's squared amplitude from its two
    // states (with last block's coefficients), as smoothed shares
    {
        float e[kModes], sum = 1e-20f;
        for (int k = 0; k < kModes; ++k) {
            const float y = y1_[k], z = y2_[k], c = cosw_[k];
            float s2 = 1.0f - c * c;
            if (s2 < 1e-6f) s2 = 1e-6f;
            float v = (y * y - a2_ * z * z - a1_[k] * y * z) / s2;
            if (!(v > 0.0f) || !(v < 1e12f)) v = 0.0f;
            e[k] = v;
            sum += v;
        }
        const float ks = 1.0f - expf(-(float)n / (0.15f * R));
        const float inv = 1.0f / sum;
        for (int k = 0; k < kModes; ++k) es_[k] += (e[k] * inv - es_[k]) * ks;
    }

    // 2. the room's modes
    float cpos = 3.0f * walls;
    int seg = (int)cpos;
    if (seg > 2) seg = 2;
    // detents: each pure material holds over +/-0.04 of WALLS
    float ct = clamp01((cpos - (float)seg - 0.12f) * (1.0f / 0.76f));
    ct = ct * ct * (3.0f - 2.0f * ct);
    const float t60 = 0.03f * powf(200.0f, ring);
    const float r = expf(-6.9077553f / (t60 * R));
    const float a2n = -r * r;
    const float gn = (1.0f - r * r) * 0.5f;
    float a1n[kModes], onn[kModes], fade[kModes];
    for (int k = 0; k < kModes; ++k) {
        const float ratio = kSets[seg][k] + (kSets[seg + 1][k] - kSets[seg][k]) * ct;
        ratio_[k] = ratio;
        float fk = f0 * ratio;
        fade[k] = clamp01((0.42f * R - fk) / (0.04f * R));
        if (fk > 0.45f * R) fk = 0.45f * R;   // a silent mode parks below Nyquist
        const float c = cosf(kTwoPi * fk / R);
        cosw_[k] = c;
        a1n[k] = 2.0f * r * c;
    }

    // The chord keeper.  With fixed mode weights the loop is a power
    // iteration: the mode with the highest loop gain wins and every take
    // collapses to a sine within a few generations.  Instead each mode's
    // output weight pulls the heard chord part of the way (kKeep) towards the
    // material's chord: output share ~ state share^(1-kKeep) * profile^kKeep.
    // Over the generations this contracts to the profile, offset by whatever
    // the effects chain does to each mode (divided by kKeep / (1 - kKeep)),
    // so the filter and the reverb still shape the room.
    {
        static const float kProfile[kModes] = {1.0f, 0.39f, 0.21f, 0.13f, 0.09f, 0.063f, 0.048f, 0.037f};
        const float kKeep = 0.6f;
        float tsum = 1e-20f, esum = 0.0f;
        for (int k = 0; k < kModes; ++k) { tsum += kProfile[k] * fade[k]; esum += es_[k]; }
        if (esum > 1e-4f) {
            float w2e = 0.0f;
            for (int k = 0; k < kModes; ++k) {
                const float t = kProfile[k] * fade[k] / tsum;
                const float es = es_[k] > 1e-5f ? es_[k] : 1e-5f;
                const float w = t > 0.0f ? expf(0.5f * kKeep * logf(t / es)) : 0.0f;
                onn[k] = w;
                w2e += w * w * es_[k];
            }
            const float norm = 1.0f / sqrtf(w2e / esum + 1e-20f);
            for (int k = 0; k < kModes; ++k) onn[k] = clampf(onn[k] * norm, 0.0f, 3.0f) * fade[k];
        } else {
            static const float kWeight[kModes] = {1.0f / 1.00f, 1.0f / 1.12f, 1.0f / 1.24f, 1.0f / 1.36f,
                                                  1.0f / 1.48f, 1.0f / 1.60f, 1.0f / 1.72f, 1.0f / 1.84f};
            for (int k = 0; k < kModes; ++k) onn[k] = kWeight[k] * fade[k];
        }
        // the chord as heard: shares of the output (anchor and scope)
        float osum = 1e-20f;
        for (int k = 0; k < kModes; ++k) osum += onn[k] * onn[k] * es_[k];
        for (int k = 0; k < kModes; ++k) amp2_[k] = onn[k] * onn[k] * es_[k] / osum;
        share0_ = amp2_[0];
    }
    if (!primed_) {
        for (int k = 0; k < kModes; ++k) { a1_[k] = a1n[k]; on_[k] = onn[k]; }
    }
    float da1[kModes], don[kModes];
    for (int k = 0; k < kModes; ++k) {
        da1[k] = (a1n[k] - a1_[k]) * inv_n;
        don[k] = (onn[k] - on_[k]) * inv_n;
    }

    // pass 1: DC blocker, input gain, room tone, knock, the shared zero pair
    {
        float dcx = dcx_, dcy = dcy_, u1 = u1_, u2 = u2_, ig = in_gain_, burst = burst_;
        const float dig = (in_target - in_gain_) * inv_n;
        unsigned j = rng_.next() >> 20, j2 = rng_.next() >> 20;
        // room tone: a faint hiss, a breath when the memory has been silent
        // for a while.  None at low RING: there the room is a looper, and a
        // looper of silence would turn the hiss into a loop of noise.
        const float tone = (0.004f + 0.08f * (1.0f - gate)) * clamp01(2.0f * ring - 0.2f);
        const float* nz = noise_;
        for (unsigned i = 0; i < n; ++i) {
            const float x = inb_[i];
            const float h = x - dcx + 0.995f * dcy;
            dcx = x;
            dcy = h;
            ig += dig;
            const float xin = h * ig;
            dryb_[i] = xin;
            const float u = xin + tone * nz[j] + burst * nz[j2];
            burst *= bdec;
            j = (j + 1u) & (kNoise - 1);
            j2 = (j2 + 1u) & (kNoise - 1);
            gvb_[i] = gn * (u - u2);
            u2 = u1;
            u1 = u;
        }
        if (!finite_f(dcy) || !finite_f(u1) || !finite_f(u2)) { dcx = dcy = u1 = u2 = 0.0f; }
        dcx_ = dcx; dcy_ = dcy; u1_ = u1; u2_ = u2;
        in_gain_ = in_target;
        burst_ = burst < 1e-6f ? 0.0f : burst;
    }

    // pass 2: eight resonators; eo_ gets (even modes, odd modes) per sample
#ifdef ROOM_NEON
    {
        float32x4_t y1a = vld1q_f32(y1_), y1b = vld1q_f32(y1_ + 4);
        float32x4_t y2a = vld1q_f32(y2_), y2b = vld1q_f32(y2_ + 4);
        float32x4_t a1a = vld1q_f32(a1_), a1b = vld1q_f32(a1_ + 4);
        const float32x4_t da1a = vld1q_f32(da1), da1b = vld1q_f32(da1 + 4);
        float32x4_t ona = vld1q_f32(on_), onb = vld1q_f32(on_ + 4);
        const float32x4_t dona = vld1q_f32(don), donb = vld1q_f32(don + 4);
        const float32x4_t a2v = vdupq_n_f32(a2n);
        const float* gv = gvb_;
        float* eo = eo_;
        for (unsigned i = 0; i < n; ++i) {
            const float32x4_t x = vld1q_dup_f32(gv + i);
            a1a = vaddq_f32(a1a, da1a);
            a1b = vaddq_f32(a1b, da1b);
            const float32x4_t ta = vmlaq_f32(x, a2v, y2a);
            const float32x4_t tb = vmlaq_f32(x, a2v, y2b);
            y2a = y1a;
            y2b = y1b;
            y1a = vmlaq_f32(ta, a1a, y2a);
            y1b = vmlaq_f32(tb, a1b, y2b);
            ona = vaddq_f32(ona, dona);
            onb = vaddq_f32(onb, donb);
            float32x4_t s = vmulq_f32(ona, y1a);
            s = vmlaq_f32(s, onb, y1b);
            // lanes 0, 2 hold even modes (0+4, 2+6), lanes 1, 3 odd (1+5, 3+7)
            vst1_f32(eo + 2 * i, vadd_f32(vget_low_f32(s), vget_high_f32(s)));
        }
        vst1q_f32(y1_, y1a); vst1q_f32(y1_ + 4, y1b);
        vst1q_f32(y2_, y2a); vst1q_f32(y2_ + 4, y2b);
    }
#else
    {
        float a1[kModes], on[kModes];
        for (int k = 0; k < kModes; ++k) { a1[k] = a1_[k]; on[k] = on_[k]; }
        for (unsigned i = 0; i < n; ++i) {
            const float x = gvb_[i];
            float se = 0.0f, so = 0.0f;
            for (int k = 0; k < kModes; ++k) {
                a1[k] += da1[k];
                on[k] += don[k];
                const float y = x + a1[k] * y1_[k] + a2n * y2_[k];
                y2_[k] = y1_[k];
                y1_[k] = y;
                if (k & 1) so += on[k] * y; else se += on[k] * y;
            }
            eo_[2 * i] = se;
            eo_[2 * i + 1] = so;
        }
    }
#endif
    for (int k = 0; k < kModes; ++k) { a1_[k] = a1n[k]; on_[k] = onn[k]; }
    a2_ = a2n;
    g_ = gn;

    // high-Q guard: a mode that has gone wild is silenced
    bool wild = false;
    for (int k = 0; k < kModes; ++k) {
        const float y = y1_[k], z = y2_[k];
        if (!finite_f(y) || !finite_f(z) || fabsf(y) > 1e3f || fabsf(z) > 1e3f) {
            y1_[k] = y2_[k] = 0.0f;
            wild = true;
        }
    }

    // pass 3: wet and side, the wet power
    float pwet = 0.0f;
    for (unsigned i = 0; i < n; ++i) {
        const float e = eo_[2 * i], o = eo_[2 * i + 1];
        const float w = e + o;
        wetb_[i] = w;
        sideb_[i] = e - o;
        pwet += w * w;
    }
    if (wild || !(pwet < 1e8f)) {
        memset(wetb_, 0, sizeof(float) * n);
        memset(sideb_, 0, sizeof(float) * n);
        pwet = 0.0f;
    }
    pwet *= inv_n;

    // 7. fundamental anchor, phase-locked to the note.  The note's
    // fundamental is measured in the wet signal itself (a complex
    // demodulator at the note's phase, smoothed over 40 ms: about 4 Hz wide,
    // so a loud past a semitone away does not read as the note).  The
    // resonator states cannot tell: their energy includes the forced
    // response to the past at the old pitch.  When the note's own
    // fundamental is under 35 % of the wet power, a phase-locked sine at the
    // note fills in; it also goes into the memory, so the next generation is
    // excited at the played note.
    {
        const float rms_w = sqrtf(pwet);
        uint32_t ph = phase_, inc = b.inc0;
        const int32_t dinc = (int32_t)(b.inc1 - b.inc0) / (int32_t)n;
        uint32_t phm = ph, incm = inc;
        float si = 0.0f, sq = 0.0f;
        for (unsigned i = 0; i < n; ++i) {
            incm += (uint32_t)dinc;
            phm += incm;
            const float w = wetb_[i];
            si += w * sine_lookup(phm);
            sq += w * sine_lookup(phm + 0x40000000u);
        }
        const float kf = 1.0f - expf(-(float)n / (0.04f * R));
        fi_ += (si * inv_n - fi_) * kf;
        fq_ += (sq * inv_n - fq_) * kf;
        fp_ += (pwet - fp_) * kf;
        if (!finite_f(fi_) || !finite_f(fq_) || !(fp_ < 1e8f)) { fi_ = fq_ = fp_ = 0.0f; }
        // a sine of amplitude A gives |I + jQ| = A/2 and power A^2/2
        fs_ = fp_ > 1e-12f ? clamp01(2.0f * (fi_ * fi_ + fq_ * fq_) / fp_) : 1.0f;
        const float anc_t = rms_w * clamp01((0.35f - fs_) * (1.0f / 0.35f)) * (bloom_ > 0 ? 1.2f : 0.9f);
        // in phase with whatever of the note's fundamental is already there
        // (never cancelling it); with none, the sine phase (bias e)
        const float e = 0.2f * sqrtf(fp_) + 1e-9f;
        const float ux = fi_ + e, uy = fq_;
        const float um = 1.0f / sqrtf(ux * ux + uy * uy);
        const float ax_t = anc_t * ux * um, ay_t = anc_t * uy * um;
        if (anc_ > 1e-6f || anc_t > 1e-6f) {
            float ax = anx_, ay = any_;
            const float dax = (ax_t - anx_) * inv_n, day = (ay_t - any_) * inv_n;
            float pa = 0.0f;
            for (unsigned i = 0; i < n; ++i) {
                inc += (uint32_t)dinc;
                ph += inc;
                ax += dax;
                ay += day;
                const float w = wetb_[i] + ax * sine_lookup(ph) + ay * sine_lookup(ph + 0x40000000u);
                wetb_[i] = w;
                pa += w * w;
            }
            pwet = pa * inv_n;
        }
        phase_ = phm;
        anc_ = anc_t;
        anx_ = ax_t;
        any_ = ay_t;
    }

    // 8. wet AGC (measured on this very block: no overshoot)
    {
        // 5 ms attack, 250 ms release; for 0.3 s after a note starts the
        // release is 40 ms, so that a note the past does not feed (a distant
        // melodic step) still blooms within its own length
        const float rel = bloom_ > 0 ? 0.04f : 0.25f;
        bloom_ = bloom_ > n ? bloom_ - n : 0;
        const float k = pwet > p_wet_ ? 1.0f - expf(-(float)n / (0.005f * R))
                                      : 1.0f - expf(-(float)n / (rel * R));
        p_wet_ += (pwet - p_wet_) * k;
        if (!(p_wet_ < 1e8f)) p_wet_ = 0.0f;
    }
    // (at low RING the room only colours the looping past: a modest ceiling
    // keeps the AGC from lifting the tails of what loops and smearing it)
    const float wet_target = clampf(kWetTarget / sqrtf(p_wet_ + 1e-12f), 0.25f, (8.0f + 56.0f * ring) * cap_comp);
    const float wm_target = 0.15f + 0.85f * (1.0f - (1.0f - ring) * (1.0f - ring));
    if (!primed_) { wet_gain_ = wet_target; wetmix_ = wm_target; }

    // 9. out
    {
        float wg = wet_gain_, wm = wetmix_;
        const float dwg = (wet_target - wet_gain_) * inv_n, dwm = (wm_target - wetmix_) * inv_n;
        for (unsigned i = 0; i < n; ++i) {
            wg += dwg;
            wm += dwm;
            const float w = wm * wg;
            out[i] = soft_clip(1.2f * ((1.0f - wm) * dryb_[i] + w * wetb_[i]));
            side[i] = 0.5f * soft_clip(1.2f * w * sideb_[i]);
        }
        wet_gain_ = wet_target;
        wetmix_ = wm_target;
    }

    update_scope(out, n, f0);
    primed_ = true;
}

// ---------------------------------------------------------------------------
// Scope: the Lucier waterfall, the room's chord, a phase-locked trace
// ---------------------------------------------------------------------------
void RoomEngine::update_scope(const float* out, unsigned n, float f0) {
    // history for the trace
    for (unsigned i = 0; i < n; ++i) {
        hist_[hist_pos_] = out[i];
        hist_pos_ = (hist_pos_ + 1u) & (kHist - 1);
    }
    // waterfall: 32 slices of one generation
    unsigned len = gen_len_ < (unsigned)(2 * kGridW) ? (unsigned)(2 * kGridW) : gen_len_;
    for (unsigned i = 0; i < n; ++i) {
        slice_e_ += out[i] * out[i];
        ++slice_n_;
        if (++gen_pos_ >= slice_end_) {
            row_[slice_] = sqrtf(slice_e_ / (float)(slice_n_ ? slice_n_ : 1));
            slice_e_ = 0.0f;
            slice_n_ = 0;
            if (++slice_ >= kGridW) {
                float mx = 0.05f;
                for (int c = 0; c < kGridW; ++c) if (row_[c] > mx) mx = row_[c];
                row_head_ = (row_head_ + 1) % kGridH;
                for (int c = 0; c < kGridW; ++c) { rows_[row_head_][c] = row_[c] / mx; row_[c] = 0.0f; }
                slice_ = 0;
                gen_pos_ = 0;
            }
            slice_end_ = (unsigned)(((uint64_t)(slice_ + 1) * len) / kGridW);
            if (slice_end_ <= gen_pos_) slice_end_ = gen_pos_ + 1;
        }
    }
    pub_count_ += n;
    if (pub_count_ >= (unsigned)(rate_ / 30.0f)) {
        pub_count_ = 0;
        publish_scope(f0);
    }
}

void RoomEngine::publish_scope(float f0) {
    ScopeData& d = sd_;
    // grid: the generation being recorded on top, older ones below
    d.gw = kGridW;
    d.gh = kGridH;
    {
        float cur[kGridW];
        float mx = 0.05f;
        for (int c = 0; c < kGridW; ++c) {
            cur[c] = c < slice_ ? row_[c] : 0.0f;
            if (c == slice_ && slice_n_) cur[c] = sqrtf(slice_e_ / (float)slice_n_);
            if (cur[c] > mx) mx = cur[c];
        }
        for (int c = 0; c < kGridW; ++c) d.grid[c] = clamp01(cur[c] / mx);
        for (int rr = 1; rr < kGridH; ++rr) {
            const float* src = rows_[(row_head_ - (rr - 1) + kGridH) % kGridH];
            for (int c = 0; c < kGridW; ++c) d.grid[rr * kGridW + c] = clamp01(src[c]);
        }
    }
    // points: the room's chord
    d.npts = kModes;
    d.joined = false;
    for (int k = 0; k < kModes; ++k) {
        const float x = 0.06f + 0.88f * (logf(ratio_[k]) * 1.442695f) / 5.0f;
        const float y = 0.08f + 0.84f * sqrtf(clamp01(amp2_[k]));
        d.pts[2 * k] = clamp01(x);
        d.pts[2 * k + 1] = clamp01(y);
    }
    // wave: two periods ending at the note's last phase zero
    {
        float per = rate_ / f0;
        const float maxper = (float)(kHist - 4) / 3.0f;
        if (per > maxper) per = maxper;
        const float frac = (float)phase_ * (1.0f / kTwoTo32);
        // position (in samples back from the newest one) of the start
        const float back0 = frac * per + 2.0f * per;
        const float step = 2.0f * per / 256.0f;
        float pk = 0.1f;
        for (int j = 0; j < 256; ++j) {
            const float back = back0 - (float)j * step;
            const int ib = (int)back;
            const float fr = back - (float)ib;
            const unsigned i0 = (hist_pos_ - 1u - (unsigned)ib) & (kHist - 1);
            const unsigned i1 = (i0 - 1u) & (kHist - 1);
            const float v = hist_[i0] + (hist_[i1] - hist_[i0]) * fr;
            d.wave[j] = v;
            if (fabsf(v) > pk) pk = fabsf(v);
        }
        const float g = 0.9f / pk;
        for (int j = 0; j < 256; ++j) d.wave[j] = clampf(d.wave[j] * g, -1.0f, 1.0f);
        d.nwave = 256;
    }
    scope_.publish(d);
}

}  // namespace fr

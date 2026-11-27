#include "audio/fx_swarm.h"

#include <math.h>
#include <string.h>

#if defined(__ARM_NEON__) || defined(__ARM_NEON)
#include <arm_neon.h>
#define SWARM_NEON 1
#endif

#include "audio/tables.h"

namespace fr {

namespace {

const float kTwoTo32 = 4294967296.0f;
const float kInvTwoTo32 = 1.0f / 4294967296.0f;
const float kTwoPi = 6.28318530718f;

// creatures: bass, low-mid, high-mid, treble
const float kCentre[SwarmEffect::kCreatures] = {160.0f, 520.0f, 1700.0f, 5200.0f};
const float kDetune[SwarmEffect::kCreatures] = {-1.5f * 0.04f, -0.5f * 0.04f, 0.5f * 0.04f, 1.5f * 0.04f};
// evenly spread, bass first: from reset the hocket walks bass -> low-mid -> high-mid -> treble
const uint32_t kStartPhase[SwarmEffect::kCreatures] = {
    (uint32_t)(0.80 * 4294967296.0), (uint32_t)(0.55 * 4294967296.0),
    (uint32_t)(0.30 * 4294967296.0), (uint32_t)(0.05 * 4294967296.0)};
// each call is sung as a train of syllables (a croak, a trill), slower for bigger creatures
const float kSyllHz[SwarmEffect::kCreatures] = {16.0f, 23.0f, 31.0f, 43.0f};
const float kSyllDepth = 0.65f;
const uint32_t kSyllStart = 0x4ccccccdu;   // 0.3 of a syllable: the first one peaks soon after the attack

const float kRestRate = 1.2f;     // Hz: 72 calls per minute
const float kTau = 0.10f;         // call decay, in cycles
const float kChirp = 0.30f;       // how far a call croaks down
const float kRestQ = 0.80f;       // 1/Q at rest (Q 1.25)
const float kCallQ = 0.55f;       // 1/Q falls by this much at the top of a call (Q 4)
const float kMakeup = 2.8f;       // wet makeup at low SWARM ...
const float kMakeupTop = 0.8f;    // ... rising by this * SWARM^2 (x1.8 at SWARM 1, where the dry is gone)
const float kClipC = 1.5f;        // the wet sum is soft-clipped to +-kClipC
const uint32_t kFireAt = 0xe6666666u;   // 0.9 cycle: a note-on makes a creature this close to calling call now
const uint32_t kDubAtU = 0x47ae147au;   // 0.28 cycle: the heartbeat's 'dub' follows each call by this much
const float kStartleBias = 0.02f;  // cycles: the startle also nudges everyone forwards (0.5 is no rest point)
const float kDetuneShrink = 2.4f;  // attraction K shrinks the detune: x0.16 at SYNC 1, one tight heartbeat
const float kBypassBelow = 0.002f;

inline float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }   // NaN -> 0
inline float sin_cycles(uint32_t ph) { return sine_lookup(ph); }
inline float cos_cycles(uint32_t ph) { return sine_lookup(ph + 0x40000000u); }

// soft saturation of the wet sum: transparent below about 0.5, never above kClipC
inline float wet_clip(float x) {
    float u = x * (1.0f / kClipC);
    if (u > 3.0f) u = 3.0f;
    if (u < -3.0f) u = -3.0f;
    const float u2 = u * u;
    return kClipC * u * (27.0f + u2) / (27.0f + 9.0f * u2);
}
#ifdef SWARM_NEON
inline float32x4_t wet_clip4(float32x4_t x) {
    float32x4_t u = vmulq_n_f32(x, 1.0f / kClipC);
    u = vmaxq_f32(vminq_f32(u, vdupq_n_f32(3.0f)), vdupq_n_f32(-3.0f));
    const float32x4_t u2 = vmulq_f32(u, u);
    const float32x4_t num = vmulq_f32(u, vaddq_f32(vdupq_n_f32(27.0f), u2));
    const float32x4_t den = vmlaq_n_f32(vdupq_n_f32(27.0f), u2, 9.0f);
    float32x4_t rcp = vrecpeq_f32(den);
    rcp = vmulq_f32(rcp, vrecpsq_f32(den, rcp));
    rcp = vmulq_f32(rcp, vrecpsq_f32(den, rcp));
    return vmulq_n_f32(vmulq_f32(num, rcp), kClipC);
}
#endif

}  // namespace

SwarmEffect::SwarmEffect()
    : rate_(44100.0f), inv_rate_(1.0f / 44100.0f), w0_(kRestRate), since_note_(0), gate_prev_(false), note_pending_(false),
      side3_(false), dub_(0.0f), c1_(0.0f), s1_(0.0f), dry_(1.0f), active_(false),
      scope_count_(0), scope_period_(1470), hist_pos_(0) {
    memset(&pic_, 0, sizeof(pic_));
    reset();
}

bool SwarmEffect::init(float rate, unsigned max_frames) {
    (void)max_frames;   // processed in chunks of kChunk: nothing to allocate
    if (!(rate > 1000.0f)) rate = 44100.0f;
    rate_ = rate;
    inv_rate_ = 1.0f / rate;
    scope_period_ = (unsigned)(rate / 30.0f);
    reset();
    return true;
}

void SwarmEffect::clear_filters() {
    for (int i = 0; i < kCreatures; ++i) {
        low_[i] = band_[i] = 0.0f;
        wl_[i] = wr_[i] = 0.0f;
        f_[i] = 2.0f * sin_cycles((uint32_t)(kCentre[i] * inv_rate_ * 0.5f * kTwoTo32));
        q_[i] = kRestQ;
    }
    dry_ = 1.0f;
}

void SwarmEffect::reset() {
    for (int i = 0; i < kCreatures; ++i) {
        th_[i] = kStartPhase[i];
        syl_[i] = kSyllStart;
        var_[i] = 0.0f;
        env_[i] = 0.0f;
        callenv_[i] = expf(-(float)kStartPhase[i] * kInvTwoTo32 * (1.0f / kTau));
        dubenv_[i] = 0.0f;
        dubbed_[i] = kStartPhase[i] >= kDubAtU;
        peak_[i] = 0.0f;
        for (int k = 0; k < kHistory; ++k) hist_[i][k] = 0.0f;
    }
    lcg_ = Lcg();
    w0_ = kRestRate;
    since_note_ = 0xffffffffu;
    gate_prev_ = false;
    note_pending_ = false;
    side3_ = false;
    dub_ = 0.0f;
    c1_ = s1_ = 0.0f;
    active_ = false;
    scope_count_ = 0;
    hist_pos_ = 0;
    clear_filters();
}

// --- the swarm: Kuramoto call clocks, tempo learning, startle ---------------
void SwarmEffect::advance_swarm(unsigned n, float k, bool note_on) {
    const float dt = (float)n * inv_rate_;

    // tempo learning and startle
    if (note_on) {
        if (since_note_ != 0xffffffffu) {
            const float ioi = (float)since_note_ * inv_rate_;
            if (ioi > 0.06f && ioi < 2.5f) {
                float r = 1.0f / ioi;
                while (r >= 2.4f) r *= 0.5f;
                while (r < 0.6f) r *= 2.0f;
                w0_ += 0.35f * (r - w0_);
            }
        }
        since_note_ = 0;
        for (int i = 0; i < kCreatures; ++i) {
            if (th_[i] > kFireAt) {               // about to call: the note makes it call now
                th_[i] = 0;
                start_call(i, 0.0f);
            } else {                              // pulled towards calling (never across the wrap)
                const float pull = -0.6f / kTwoPi * sin_cycles(th_[i]) + kStartleBias;
                th_[i] += (uint32_t)(int32_t)(pull * kTwoTo32);
            }
        }
    }
    {
        const uint32_t cap = (uint32_t)(30.0f * rate_);
        if (since_note_ < cap) since_note_ += n;
        if (since_note_ >= cap && since_note_ != 0xffffffffu) since_note_ = cap;
    }
    if (since_note_ > (uint32_t)(8.0f * rate_)) {
        float a = dt * 0.25f;
        if (a > 1.0f) a = 1.0f;
        w0_ += (kRestRate - w0_) * a;
    }
    if (!(w0_ > 0.3f && w0_ < 5.0f)) w0_ = kRestRate;

    // mean fields of the first and second harmonics
    float c1 = 0.0f, s1 = 0.0f, c2 = 0.0f, s2 = 0.0f;
    for (int i = 0; i < kCreatures; ++i) {
        c1 += cos_cycles(th_[i]);
        s1 += sin_cycles(th_[i]);
        c2 += cos_cycles(th_[i] * 2u);
        s2 += sin_cycles(th_[i] * 2u);
    }
    c1 *= 0.25f; s1 *= 0.25f; c2 *= 0.25f; s2 *= 0.25f;
    c1_ = c1; s1_ = s1;

    const float k1 = k * w0_;
    const float k2 = (k < 0.0f ? k : 0.0f) * 0.5f * w0_;
    const float detune = 1.0f - kDetuneShrink * (k > 0.0f ? k : 0.0f);
    for (int i = 0; i < kCreatures; ++i) {
        const uint32_t p = th_[i];
        float rate = w0_ * (1.0f + kDetune[i] * detune)
                   + k1 * (s1 * cos_cycles(p) - c1 * sin_cycles(p))
                   + k2 * (s2 * cos_cycles(p * 2u) - c2 * sin_cycles(p * 2u));
        if (rate < 0.1f * w0_) rate = 0.1f * w0_;
        float step = rate * dt;
        if (step > 0.45f) step = 0.45f;
        const uint32_t np = p + (uint32_t)(step * kTwoTo32);
        const float dec = expf(-step * (1.0f / kTau));   // the envelopes decay with the creature's own phase
        callenv_[i] *= dec;
        dubenv_[i] *= dec;
        if (np < p) start_call(i, (float)np * kInvTwoTo32);   // a new call
        if (!dubbed_[i] && np >= kDubAtU) {                  // the 'dub', once per call
            dubbed_[i] = true;
            dubenv_[i] = expf(-(float)(np - kDubAtU) * kInvTwoTo32 * (1.0f / kTau));
        }
        th_[i] = np;
        if (!(callenv_[i] <= 1.0f)) callenv_[i] = 0.0f;      // cannot happen; NaN-proof anyway
        if (!(dubenv_[i] <= 1.0f)) dubenv_[i] = 0.0f;
    }
}

void SwarmEffect::start_call(int i, float frac) {
    callenv_[i] = expf(-frac * (1.0f / kTau));
    dubenv_[i] = 0.0f;
    dubbed_[i] = false;
    syl_[i] = kSyllStart;
    var_[i] = lcg_.bipolar();
    if (i == 3) side3_ = !side3_;                 // the treble creature flies
}

// --- per-sample band-passes -----------------------------------------------
void SwarmEffect::render_audio(float* l, float* r, unsigned n, float amt1) {
    const float inv_n = 1.0f / (float)n;
    float f1[kCreatures], q1[kCreatures], wl1[kCreatures], wr1[kCreatures];
    for (int i = 0; i < kCreatures; ++i) {
        const float call = callenv_[i];
        float e = call + dub_ * dubenv_[i];
        // rate limits: every attack lasts >= 5.8 ms (11.6 ms for the bass), every fall >= 12 ms
        // (25 ms for the bass).  Natural decays fall at most 25/s and are never touched.
        const float rise = (float)n * inv_rate_ * (i == 0 ? 0.5f / 0.0058f : 1.0f / 0.0058f);
        const float fall = (float)n * inv_rate_ * (i == 0 ? 1.0f / 0.025f : 1.0f / 0.012f);
        const float prev = env_[i];
        if (e > prev + rise) e = prev + rise;
        if (e < prev - fall) e = prev - fall;
        env_[i] = e;

        float fc = kCentre[i] * (1.0f + 0.08f * var_[i]) * (1.0f - kChirp * (1.0f - call));
        if (fc > 0.2f * rate_) fc = 0.2f * rate_;
        f1[i] = 2.0f * sin_cycles((uint32_t)(fc * inv_rate_ * 0.5f * kTwoTo32));
        float q = kRestQ - kCallQ * e;
        if (i == 0 && q < 0.5f) q = 0.5f;
        if (q < 0.25f) q = 0.25f;
        q1[i] = q;
        const float wet = e * q * amt1 * kMakeup * (1.0f + kMakeupTop * amt1 * amt1);
        const bool left = (i == 0 || i == 1 || (i == 3 && !side3_));
        const bool right = (i == 0 || i == 2 || (i == 3 && side3_));
        wl1[i] = left ? wet : 0.0f;
        wr1[i] = right ? wet : 0.0f;
    }
    const float dry1 = 1.0f - 0.9f * amt1 * amt1;   // the dry stays up at low SWARM: calls ride on top

#ifdef SWARM_NEON
    float32x4_t vlow = vld1q_f32(low_), vband = vld1q_f32(band_);
    float32x4_t vf = vld1q_f32(f_), vq = vld1q_f32(q_), vwl = vld1q_f32(wl_), vwr = vld1q_f32(wr_);
    const float32x4_t vinv = vdupq_n_f32(inv_n);
    const float32x4_t vdf = vmulq_f32(vsubq_f32(vld1q_f32(f1), vf), vinv);
    const float32x4_t vdq = vmulq_f32(vsubq_f32(vld1q_f32(q1), vq), vinv);
    const float32x4_t vdwl = vmulq_f32(vsubq_f32(vld1q_f32(wl1), vwl), vinv);
    const float32x4_t vdwr = vmulq_f32(vsubq_f32(vld1q_f32(wr1), vwr), vinv);
    const float ddry = (dry1 - dry_) * inv_n;
    float dry = dry_;
    float mid[kChunk] __attribute__((aligned(16)));
    float wet[2 * kChunk] __attribute__((aligned(16)));
    const float32x4_t vhalf = vdupq_n_f32(0.5f);
    uint32x4_t vsyl = vld1q_u32(syl_);
    uint32_t dsyl[kCreatures];
    for (int i = 0; i < kCreatures; ++i) dsyl[i] = (uint32_t)(kSyllHz[i] * (1.0f + 0.12f * var_[i]) * inv_rate_ * kTwoTo32);
    const uint32x4_t vdsyl = vld1q_u32(dsyl);
    const float32x4_t vone = vdupq_n_f32(1.0f), vscale = vdupq_n_f32(1.0f / 2147483648.0f);
    const float32x4_t vsbase = vdupq_n_f32(1.0f - kSyllDepth), vsdepth = vdupq_n_f32(kSyllDepth);
    for (unsigned base = 0; base < n; base += kChunk) {
        const unsigned m = (n - base < (unsigned)kChunk) ? n - base : (unsigned)kChunk;
        float* L = l + base;
        float* R = r + base;
        unsigned j = 0;
        for (; j + 4 <= m; j += 4)
            vst1q_f32(mid + j, vmulq_f32(vaddq_f32(vld1q_f32(L + j), vld1q_f32(R + j)), vhalf));
        for (; j < m; ++j) mid[j] = 0.5f * (L[j] + R[j]);
        for (unsigned i = 0; i < m; ++i) {
            const float32x4_t x = vld1q_dup_f32(mid + i);
            vf = vaddq_f32(vf, vdf);
            vq = vaddq_f32(vq, vdq);
            vwl = vaddq_f32(vwl, vdwl);
            vwr = vaddq_f32(vwr, vdwr);
            vlow = vmlaq_f32(vlow, vf, vband);
            const float32x4_t hp = vmlsq_f32(vsubq_f32(x, vlow), vq, vband);
            vband = vmlaq_f32(vband, vf, hp);
            // syllables: a smooth bump (1 - x^2)^2 per syllable, x = -1..1
            vsyl = vaddq_u32(vsyl, vdsyl);
            const float32x4_t sx = vsubq_f32(vmulq_f32(vcvtq_f32_u32(vsyl), vscale), vone);
            const float32x4_t sb = vmlsq_f32(vone, sx, sx);
            const float32x4_t sung = vmulq_f32(vband, vmlaq_f32(vsbase, vsdepth, vmulq_f32(sb, sb)));
            const float32x4_t pl = vmulq_f32(sung, vwl);
            const float32x4_t pr = vmulq_f32(sung, vwr);
            const float32x2_t sl = vpadd_f32(vget_low_f32(pl), vget_high_f32(pl));
            const float32x2_t sr = vpadd_f32(vget_low_f32(pr), vget_high_f32(pr));
            vst1_f32(wet + 2 * i, vpadd_f32(sl, sr));
        }
        // dry ramp and mix, four samples at a time
        j = 0;
        if (m >= 4) {
            const float d4[4] = {dry + ddry, dry + 2.0f * ddry, dry + 3.0f * ddry, dry + 4.0f * ddry};
            float32x4_t vdry = vld1q_f32(d4);
            const float32x4_t vstep = vdupq_n_f32(4.0f * ddry);
            for (; j + 4 <= m; j += 4) {
                const float32x4x2_t w = vld2q_f32(wet + 2 * j);
                vst1q_f32(L + j, vmlaq_f32(wet_clip4(w.val[0]), vld1q_f32(L + j), vdry));
                vst1q_f32(R + j, vmlaq_f32(wet_clip4(w.val[1]), vld1q_f32(R + j), vdry));
                vdry = vaddq_f32(vdry, vstep);
            }
            dry += ddry * (float)j;
        }
        for (; j < m; ++j) {
            dry += ddry;
            L[j] = dry * L[j] + wet_clip(wet[2 * j]);
            R[j] = dry * R[j] + wet_clip(wet[2 * j + 1]);
        }
    }
    vst1q_f32(low_, vlow);
    vst1q_f32(band_, vband);
    vst1q_u32(syl_, vsyl);
#else
    float df[kCreatures], dq[kCreatures], dwl[kCreatures], dwr[kCreatures];
    float f[kCreatures], q[kCreatures], wl[kCreatures], wr[kCreatures], lo[kCreatures], bd[kCreatures];
    uint32_t dsyl[kCreatures];
    for (int i = 0; i < kCreatures; ++i) {
        dsyl[i] = (uint32_t)(kSyllHz[i] * (1.0f + 0.12f * var_[i]) * inv_rate_ * kTwoTo32);
        f[i] = f_[i]; q[i] = q_[i]; wl[i] = wl_[i]; wr[i] = wr_[i]; lo[i] = low_[i]; bd[i] = band_[i];
        df[i] = (f1[i] - f[i]) * inv_n; dq[i] = (q1[i] - q[i]) * inv_n;
        dwl[i] = (wl1[i] - wl[i]) * inv_n; dwr[i] = (wr1[i] - wr[i]) * inv_n;
    }
    const float ddry = (dry1 - dry_) * inv_n;
    float dry = dry_;
    for (unsigned s = 0; s < n; ++s) {
        const float x = 0.5f * (l[s] + r[s]);
        float sl = 0.0f, sr = 0.0f;
        for (int i = 0; i < kCreatures; ++i) {
            f[i] += df[i]; q[i] += dq[i]; wl[i] += dwl[i]; wr[i] += dwr[i];
            lo[i] += f[i] * bd[i];
            const float hp = x - lo[i] - q[i] * bd[i];
            bd[i] += f[i] * hp;
            syl_[i] += dsyl[i];
            const float sx = (float)syl_[i] * (1.0f / 2147483648.0f) - 1.0f;
            const float sb = 1.0f - sx * sx;
            const float sung = bd[i] * ((1.0f - kSyllDepth) + kSyllDepth * sb * sb);
            sl += sung * wl[i];
            sr += sung * wr[i];
        }
        dry += ddry;
        l[s] = dry * l[s] + wet_clip(sl);
        r[s] = dry * r[s] + wet_clip(sr);
    }
    for (int i = 0; i < kCreatures; ++i) { low_[i] = lo[i]; band_[i] = bd[i]; }
#endif
    for (int i = 0; i < kCreatures; ++i) { f_[i] = f1[i]; q_[i] = q1[i]; wl_[i] = wl1[i]; wr_[i] = wr1[i]; }
    dry_ = dry1;

    // a blown-up or poisoned filter starts again from silence
    float s = 0.0f;
    for (int i = 0; i < kCreatures; ++i) s += fabsf(low_[i]) + fabsf(band_[i]);
    if (!(s < 1.0e4f)) {
        for (int i = 0; i < kCreatures; ++i) low_[i] = band_[i] = 0.0f;
    }
}

// --- the picture -------------------------------------------------------------
void SwarmEffect::update_scope(unsigned n) {
    for (int i = 0; i < kCreatures; ++i) if (env_[i] > peak_[i]) peak_[i] = env_[i];
    scope_count_ += n;
    if (scope_count_ < scope_period_) return;
    scope_count_ = 0;
    for (int i = 0; i < kCreatures; ++i) { hist_[i][hist_pos_] = peak_[i]; peak_[i] = 0.0f; }
    hist_pos_ = (hist_pos_ + 1) % kHistory;

    ScopeData& d = pic_;
    d.nwave = 0;
    d.joined = false;
    // heat map: blank under the ring, then two seconds of calls, newest on the right
    d.gw = kGridW;
    d.gh = kGridH;
    const int first = kGridW - kHistory;
    for (int row = 0; row < kGridH; ++row) {
        const int c = kCreatures - 1 - row;     // treble on top
        float* g = d.grid + row * kGridW;
        for (int x = 0; x < first; ++x) g[x] = 0.0f;
        for (int k = 0; k < kHistory; ++k) {
            const float v = hist_[c][(hist_pos_ + k) % kHistory];
            g[first + k] = clamp01(v) * 0.7f;
        }
    }
    // the ring: phase 0 (the call) at the top, running clockwise
    const float cx = 0.19f, cy = 0.5f, ry = 0.40f, rx = ry * (186.0f / 468.0f);
    int np = 0;
    float* p = d.pts;
    for (int k = 0; k < 24; ++k) {
        const uint32_t ph = (uint32_t)k * (0xffffffffu / 24u);
        p[2 * np] = cx + rx * sin_cycles(ph);
        p[2 * np + 1] = cy + ry * cos_cycles(ph);
        ++np;
    }
    for (int k = 1; k <= 3; ++k) {                      // the call point
        p[2 * np] = cx;
        p[2 * np + 1] = cy + ry * (1.0f + 0.07f * (float)k);
        ++np;
    }
    for (int k = 1; k <= 7; ++k) {                      // the mean field, length R
        const float t = (float)k / 7.0f;
        p[2 * np] = cx + rx * s1_ * t;
        p[2 * np + 1] = cy + ry * c1_ * t;
        ++np;
    }
    for (int i = 0; i < kCreatures; ++i) {             // the creatures: a burst that flashes on each call
        const float x0 = cx + rx * sin_cycles(th_[i]);
        const float y0 = cy + ry * cos_cycles(th_[i]);
        p[2 * np] = x0;
        p[2 * np + 1] = y0;
        ++np;
        const float rad = 0.022f + 0.008f * (float)(kCreatures - 1 - i) + 0.09f * clamp01(env_[i]);
        for (int k = 0; k < 8; ++k) {
            const uint32_t ph = (uint32_t)k * 0x20000000u;
            p[2 * np] = x0 + rad * (186.0f / 468.0f) * sin_cycles(ph);
            p[2 * np + 1] = y0 + rad * cos_cycles(ph);
            ++np;
        }
    }
    for (int k = 0; k < 2 * np; ++k) p[k] = clamp01(p[k]);
    d.npts = np;
    scope_.publish(d);
}

// --- one block ------------------------------------------------------------------
void SwarmEffect::process(float* l, float* r, unsigned n, float amount, float aux, bool gate) {
    if (n == 0) return;
    // the synth reports every note start (note_start()); a rising gate is
    // also one, for hosts that only pass the gate (the lab)
    const bool note_on = (gate && !gate_prev_) || note_pending_;
    gate_prev_ = gate;
    note_pending_ = false;

    float k = 0.7f * (clamp01(aux) - 0.5f);   // repulsive below the middle, attractive above
    if (fabsf(k) < 0.02f) k = 0.0f;
    dub_ = 0.6f * (k > 0.0f ? k : 0.0f) / 0.35f;
    advance_swarm(n, k, note_on);

    float amt1 = clamp01(amount);
    if (!(amt1 >= kBypassBelow)) amt1 = 0.0f;   // also catches NaN
    if (!active_) {
        if (amt1 == 0.0f) {
            // exact bypass; the swarm keeps living so that it is in step when it comes in
            for (int i = 0; i < kCreatures; ++i) env_[i] = callenv_[i] + dub_ * dubenv_[i];
            update_scope(n);
            return;
        }
        clear_filters();
        active_ = true;
    }
    render_audio(l, r, n, amt1);
    if (amt1 == 0.0f) active_ = false;   // faded out: exact bypass from the next block
    update_scope(n);
}

}  // namespace fr

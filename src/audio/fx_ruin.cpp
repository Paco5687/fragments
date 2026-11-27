#include "audio/fx_ruin.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#if defined(__ARM_NEON__) || defined(__ARM_NEON)
#include <arm_neon.h>
#define RUIN_NEON 1
#endif

#include "audio/tables.h"

namespace fr {

namespace {

const float kTwoPi = 6.28318530718f;
const float kLoopSeconds = 4.8f;
const float kBypassBelow = 0.002f;
const float kHealBelow = 0.04f;      // ROT below this: the oxide regrows
const float kBaseLag = 60.0f;        // samples the read head runs ahead of the write head
const float kRecGain = 0.6f;         // input level onto the tape
const float kWowDepth = 16.0f;       // samples (x (0.3 + 1.7 ROT))
const float kFlutterDepth = 4.0f;    // samples (x (0.3 + 1.7 ROT))
const float kHeardAbove = 3.0e-4f;   // input peak that counts as playing (-70 dB)
const float kGrace = 8.0f;           // s of silence before abandoned tape starts to rot
const float kCollapse = 16.0f;       // s from then to exact silence
const float kDoomClock = 10.0f;      // extra tape clock at the end of the collapse
const int kOldFlakes = 6;            // loose flakes on a newly threaded reel
const float kOldFlakeRho = 0.25f;
const uint32_t kSeed = 0x5eed2001u;

inline float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }   // NaN -> 0

// exp(-x) for 0 <= x <= ~3 (Pade 2/2; 5 % low at x = 2, always positive and falling)
inline float exp_neg(float x) {
    const float a = x * (1.0f / 12.0f) * x;
    return (1.0f - 0.5f * x + a) / (1.0f + 0.5f * x + a);
}

}  // namespace

RuinEffect::RuinEffect()
    : rate_(44100.0f), inv_rate_(1.0f / 44100.0f), buf_(NULL), D_(0), cells_per_sample_(0.0f), idx_(0),
      clock_(0), stale_count_(0), alive_(kCells), zero_cursor_(0), erode_cursor_(0), wet_(0.0f), fb_(0.0f),
      h_(0.0f), lag_(kBaseLag), life_(1.0f), wow_ph_(0.0f), flut_v_(0.0f), flut_(0.0f), drop_g_(1.0f),
      drop_target_(1.0f), drop_left_(0), loop_pow_(0.0f), quiet_run_(0), abandon_(0.0f), off_run_(0),
      spliced_(true), empty_(true), collapsed_(false), active_(false), acc_pow_(0.0f), acc_n_(0),
      acc_cell_(0), klp_(0.5f), klp_rot_(-1.0f), khp_(0.0085f), kdrop_(0.032f), scope_count_(0),
      scope_period_(1470), scope_stage_(0), scope_np_(0), scope_sh_(0.0f), scope_ch_(1.0f) {
    memset(&pic_, 0, sizeof(pic_));
    memset(stale_, 0, sizeof(stale_));
    memset(lvl_, 0, sizeof(lvl_));
    for (int c = 0; c < kCells; ++c) { health_[c] = 1.0f; rho_[c] = 0.0f; hard_[c] = 1.0f; upd_[c] = 0; }
    for (int k = 0; k < kCells / 2; ++k) {
        reel_s_[k] = sinf(kTwoPi * (float)k / (float)(kCells / 2));
        reel_c_[k] = cosf(kTwoPi * (float)k / (float)(kCells / 2));
    }
    for (int i = 0; i < 256 - kWave0; ++i) wave_cell_[i] = (unsigned char)(i * kCells / (256 - kWave0));
    lp_[0] = lp_[1] = hp_[0] = hp_[1] = 0.0f;
    D_ = (unsigned)(kLoopSeconds * rate_ + 0.5f);
    for (int c = 0; c <= kCells; ++c) cstart_[c] = (unsigned)(((uint64_t)c * D_ + kCells - 1) / kCells);
    cells_per_sample_ = (float)kCells / (float)D_;
}

RuinEffect::~RuinEffect() { free(buf_); }

bool RuinEffect::init(float rate, unsigned max_frames) {
    (void)max_frames;   // processed in chunks of kChunk
    if (!(rate > 8000.0f && rate < 200000.0f)) rate = 44100.0f;
    rate_ = rate;
    inv_rate_ = 1.0f / rate;
    unsigned d = (unsigned)(kLoopSeconds * rate + 0.5f);
    if (d > (unsigned)kTapeSize - 2u * kMaxLag) d = (unsigned)kTapeSize - 2u * kMaxLag;   // above ~54 kHz: shorter loop
    D_ = d;
    for (int c = 0; c <= kCells; ++c) cstart_[c] = (unsigned)(((uint64_t)c * D_ + kCells - 1) / kCells);
    cells_per_sample_ = (float)kCells / (float)D_;
    scope_period_ = (unsigned)(rate / 30.0f);
    khp_ = 1.0f - expf(-kTwoPi * 60.0f * inv_rate_);
    for (int i = 0; i < 256 - kWave0; ++i) wave_cell_[i] = (unsigned char)(i * kCells / (256 - kWave0));
    kdrop_ = 1.0f - expf(-1.0f / (0.0007f * rate_));   // dropouts ramp over ~1 ms
    klp_rot_ = -1.0f;
    // two tracks interleaved, plus the mirror pair, plus slack for a 16-byte load at the end
    if (!buf_) buf_ = (float*)calloc(2u * kTapeSize + 8u, sizeof(float));
    if (!buf_) return false;
    // Blank the whole tape here, every time: this commits calloc's lazily mapped
    // pages before the audio thread exists (no page faults in the first pass),
    // and a second init() cannot replay an old tape as ruins.
    memset(buf_, 0, (2u * kTapeSize + 8u) * sizeof(float));
    reset();
    memset(stale_, 0, sizeof(stale_));   // the tape is blank already
    stale_count_ = 0;
    return true;
}

// --- the tape ------------------------------------------------------------------
int RuinEffect::cell_of(unsigned pos) const {
    const unsigned c = (pos * (unsigned)kCells) / D_;   // pos < 2^18: no overflow
    return c < (unsigned)kCells ? (int)c : kCells - 1;
}

void RuinEffect::new_reel() {
    for (int c = 0; c < kCells; ++c) {
        const float u = rng_.unit();
        hard_[c] = 0.15f + 1.6f * u * u;   // most oxide is soft-ish, a few cells very hard
        health_[c] = 1.0f;
        rho_[c] = 0.0f;
        upd_[c] = clock_;
    }
    // old stock: a few flakes are already loose when the reel is threaded
    for (int k = 0; k < kOldFlakes; ++k) {
        const int c = (int)(rng_.next() >> 24);
        rho_[c] += kOldFlakeRho * (0.5f + rng_.unit());
    }
    alive_ = kCells;
}

void RuinEffect::clear_tape() {
    memset(stale_, 1, sizeof(stale_));
    stale_count_ = kCells;
    zero_cursor_ = cell_of(idx_ < D_ ? idx_ : 0);
    lp_[0] = lp_[1] = hp_[0] = hp_[1] = 0.0f;
    memset(lvl_, 0, sizeof(lvl_));
    acc_pow_ = 0.0f;
    acc_n_ = 0;
    loop_pow_ = 0.0f;
    quiet_run_ = 0;
    empty_ = true;
}

void RuinEffect::zero_cell(int c) {
    if (!stale_[c]) return;
    const unsigned a = cstart_[c], b = cstart_[c + 1];
    memset(buf_ + 2u * a, 0, 2u * (b - a) * sizeof(float));
    if (c == 0) { buf_[2u * D_] = 0.0f; buf_[2u * D_ + 1u] = 0.0f; }   // the mirror of pair 0
    stale_[c] = 0;
    --stale_count_;
}

void RuinEffect::zero_ahead(unsigned span) {
    if (stale_count_ <= 0) return;
    int c = cell_of(idx_);
    const int last = cell_of((idx_ + span) % D_);
    for (int k = 0; k < 8; ++k) {   // a span of a few cells at most
        zero_cell(c);
        if (c == last) break;
        c = (c + 1) & (kCells - 1);
    }
}

void RuinEffect::zero_background(int max_cells) {
    for (int k = 0; k < kCells && stale_count_ > 0 && max_cells > 0; ++k) {
        if (stale_[zero_cursor_]) { zero_cell(zero_cursor_); --max_cells; }
        zero_cursor_ = (zero_cursor_ + 1) & (kCells - 1);
    }
}

float RuinEffect::health_at(float pos) const {
    float x = pos * cells_per_sample_ - 0.5f;
    if (x < 0.0f) x += (float)kCells;
    int c0 = (int)x;
    const float fr = x - (float)c0;
    c0 &= kCells - 1;
    const int c1 = (c0 + 1) & (kCells - 1);
    return health_[c0] + (health_[c1] - health_[c0]) * fr;
}

// --- erosion: one cell per 8 samples, in rotation ------------------------------------
void RuinEffect::erode(unsigned n, float rot, float doom) {
    unsigned m = (n + 7) / 8;
    if (m > 64) m = 64;
    const bool heal = rot < kHealBelow && doom <= 0.0f;
    const float S = (rot < kHealBelow ? 0.0f : 2.0f * rot * rot) + doom;   // the tape clock
    for (unsigned j = 0; j < m; ++j) {
        const int c = erode_cursor_;
        erode_cursor_ = (erode_cursor_ + 1) & (kCells - 1);
        float dt = (float)(uint32_t)(clock_ - upd_[c]) * inv_rate_;
        upd_[c] = clock_;
        if (!(dt < 1.0f)) dt = 1.0f;
        const float h_old = health_[c];
        float h = h_old, r = rho_[c];
        if (heal) {
            h += (1.0f - h) * 0.08f * dt;
            r *= (1.0f - dt);
            if (r < 0.0f) r = 0.0f;
        } else if (S > 0.0f) {
            const float sdt = S * dt;
            if (rng_.unit() < 4.2e-3f * sdt) r += 0.12f * (0.5f + rng_.unit());   // a flake starts
            const float nb = 0.5f * (rho_[(c - 1) & (kCells - 1)] + rho_[(c + 1) & (kCells - 1)]);
            r += (0.10f * nb + 0.15f * r * (1.0f - h)) * sdt;
            if (r > 2.0f) r = 2.0f;
            float e = r * hard_[c] * sdt;
            if (e > 3.0f) e = 3.0f;
            h *= exp_neg(e);
            if (h < 1.0e-3f) h = 0.0f;
        }
        if (!(h >= 0.0f && h <= 1.0f)) h = h > 1.0f ? 1.0f : 0.0f;   // also NaN
        if (!(r >= 0.0f && r <= 2.0f)) r = 0.0f;
        alive_ += (h > 0.0f ? 1 : 0) - (h_old > 0.0f ? 1 : 0);
        health_[c] = h;
        rho_[c] = r;
    }
}

// --- per sample ---------------------------------------------------------------------
// One chunk of at most kChunk samples with the per-sample controls in c_*.
// Both tracks run side by side (NEON: one 2-lane vector).
void RuinEffect::run_chunk(float* l, float* r, unsigned m, float klp, float khp, float* pw_out, float* ww_out) {
    float* const buf = buf_;
    const unsigned D = D_;
    unsigned idx = idx_;
#ifdef RUIN_NEON
    float32x2_t lp = vld1_f32(lp_), hp = vld1_f32(hp_);
    const float32x2_t vklp = vdup_n_f32(klp), vkhp = vdup_n_f32(khp);
    const float32x2_t lim = vdup_n_f32(1.5f), nlim = vdup_n_f32(-1.5f);
    const float32x2_t one = vdup_n_f32(1.0f), k3 = vdup_n_f32(0.148f);
    float32x2_t pw = vdup_n_f32(0.0f), ww = vdup_n_f32(0.0f);
    float32x2_t in = vdup_n_f32(0.0f);
    for (unsigned j = 0; j < m; ++j) {
        unsigned i0 = idx + (unsigned)c_li_[j];
        if (i0 >= D) i0 -= D;
        const float32x4_t q = vld1q_f32(buf + 2u * i0);          // L0 R0 L1 R1 (pair D mirrors pair 0)
        const float32x2_t a = vget_low_f32(q), b = vget_high_f32(q);
        const float32x2_t y = vmla_f32(a, vsub_f32(b, a), vld1_dup_f32(c_fr_ + j));   // playback
        // each pass loses top and bottom
        lp = vmla_f32(lp, vsub_f32(y, lp), vklp);
        hp = vmla_f32(hp, vsub_f32(lp, hp), vkhp);
        in = vld1_lane_f32(l + j, in, 0);
        in = vld1_lane_f32(r + j, in, 1);
        // missing oxide records nothing and keeps nothing; cubic tape saturation, |w| <= 1
        float32x2_t w = vmla_f32(vmul_f32(in, vld1_dup_f32(c_hg_ + j)), vsub_f32(lp, hp), vld1_dup_f32(c_fg_ + j));
        w = vmax_f32(vmin_f32(w, lim), nlim);
        w = vmul_f32(w, vmls_f32(one, vmul_f32(w, w), k3));
        vst1_f32(buf + 2u * idx, w);
        if (idx == 0) vst1_f32(buf + 2u * D, w);
        const float32x2_t o = vmla_f32(in, y, vld1_dup_f32(c_wg_ + j));
        vst1_lane_f32(l + j, o, 0);
        vst1_lane_f32(r + j, o, 1);
        pw = vmla_f32(pw, y, y);
        ww = vmla_f32(ww, w, w);
        if (++idx == D) idx = 0;
    }
    vst1_f32(lp_, lp);
    vst1_f32(hp_, hp);
    *pw_out += vget_lane_f32(pw, 0) + vget_lane_f32(pw, 1);
    *ww_out += vget_lane_f32(ww, 0) + vget_lane_f32(ww, 1);
#else
    float lpl = lp_[0], lpr = lp_[1], hpl = hp_[0], hpr = hp_[1];
    float pw = 0.0f, ww = 0.0f;
    for (unsigned j = 0; j < m; ++j) {
        unsigned i0 = idx + (unsigned)c_li_[j];
        if (i0 >= D) i0 -= D;
        const float* q = buf + 2u * i0;
        const float fr = c_fr_[j];
        const float yl = q[0] + (q[2] - q[0]) * fr;
        const float yr = q[1] + (q[3] - q[1]) * fr;
        lpl += (yl - lpl) * klp;  hpl += (lpl - hpl) * khp;
        lpr += (yr - lpr) * klp;  hpr += (lpr - hpr) * khp;
        const float inl = l[j], inr = r[j];
        float wl = inl * c_hg_[j] + (lpl - hpl) * c_fg_[j];
        float wr = inr * c_hg_[j] + (lpr - hpr) * c_fg_[j];
        wl = wl > 1.5f ? 1.5f : (wl < -1.5f ? -1.5f : wl);
        wr = wr > 1.5f ? 1.5f : (wr < -1.5f ? -1.5f : wr);
        wl *= 1.0f - 0.148f * wl * wl;
        wr *= 1.0f - 0.148f * wr * wr;
        buf[2u * idx] = wl;
        buf[2u * idx + 1u] = wr;
        if (idx == 0) { buf[2u * D] = wl; buf[2u * D + 1u] = wr; }
        l[j] = inl + c_wg_[j] * yl;
        r[j] = inr + c_wg_[j] * yr;
        pw += yl * yl + yr * yr;
        ww += wl * wl + wr * wr;
        if (++idx == D) idx = 0;
    }
    lp_[0] = lpl; lp_[1] = lpr; hp_[0] = hpl; hp_[1] = hpr;
    *pw_out += pw;
    *ww_out += ww;
#endif
    idx_ = idx;
}

void RuinEffect::run_tape(float* l, float* r, unsigned n, float wet1, float fb1, float h1, float lag1,
                          float klp, float khp) {
    const float inv_n = 1.0f / (float)n;
    const float dwet = (wet1 - wet_) * inv_n, dfb = (fb1 - fb_) * inv_n;
    const float dh = (h1 - h_) * inv_n, dlag = (lag1 - lag_) * inv_n;
    const float wet0 = wet_, fb0 = fb_, h0 = h_, lag0 = lag_;
    float pw = 0.0f, ww = 0.0f;
    for (unsigned base = 0; base < n; base += kChunk) {
        const unsigned m = n - base < (unsigned)kChunk ? n - base : (unsigned)kChunk;
        // per-sample controls: linear ramps (value at sample i = start + d * (i + 1))
        const bool dropping = drop_left_ > 0 || drop_g_ < 0.9999f;
        unsigned j = 0;
#ifdef RUIN_NEON
        if (!dropping) {
            const float k0 = (float)(base + 1);
            const float32x4_t step = {0.0f, 1.0f, 2.0f, 3.0f};
            float32x4_t kk = vaddq_f32(vdupq_n_f32(k0), step);
            const float32x4_t four = vdupq_n_f32(4.0f), half = vdupq_n_f32(kRecGain);
            for (; j + 4 <= m; j += 4) {
                const float32x4_t lg = vmlaq_n_f32(vdupq_n_f32(lag0), kk, dlag);
                const float32x4_t g = vmlaq_n_f32(vdupq_n_f32(h0), kk, dh);
                const float32x4_t fb = vmlaq_n_f32(vdupq_n_f32(fb0), kk, dfb);
                const float32x4_t wt = vmlaq_n_f32(vdupq_n_f32(wet0), kk, dwet);
                const int32x4_t li = vcvtq_s32_f32(lg);
                vst1q_s32(c_li_ + j, li);
                vst1q_f32(c_fr_ + j, vsubq_f32(lg, vcvtq_f32_s32(li)));
                vst1q_f32(c_hg_ + j, vmulq_f32(g, half));
                vst1q_f32(c_fg_ + j, vmulq_f32(g, fb));
                vst1q_f32(c_wg_ + j, vmulq_f32(g, wt));
                kk = vaddq_f32(kk, four);
            }
        }
#endif
        float dg = drop_g_;
        for (; j < m; ++j) {
            const float kf = (float)(base + j + 1);
            const float lag = lag0 + dlag * kf;
            float g = h0 + dh * kf;
            if (dropping) {
                float tgt = 1.0f;
                if (drop_left_) { --drop_left_; tgt = drop_target_; }
                dg += (tgt - dg) * kdrop_;
                g *= dg;
            }
            const int li = (int)lag;
            c_li_[j] = li;
            c_fr_[j] = lag - (float)li;
            c_hg_[j] = kRecGain * g;
            c_fg_[j] = (fb0 + dfb * kf) * g;
            c_wg_[j] = (wet0 + dwet * kf) * g;
        }
        drop_g_ = dropping ? (dg > 0.9999f && drop_left_ == 0 ? 1.0f : dg) : 1.0f;
        run_chunk(l + base, r + base, m, klp, khp, &pw, &ww);
    }
    wet_ = wet1; fb_ = fb1; h_ = h1; lag_ = lag1;

    // a poisoned tape or filter starts again from silence
    if (!(fabsf(lp_[0]) + fabsf(lp_[1]) + fabsf(hp_[0]) + fabsf(hp_[1]) < 100.0f) || !(pw < 1.0e6f) ||
        !(ww < 1.0e6f)) {
        clear_tape();
        pw = ww = 0.0f;
    }
    const float pb = pw * 0.5f * inv_n;   // mean square of the playback
    const float kx = (float)n * inv_rate_ * (1.0f / 0.3f);
    loop_pow_ += (pb - loop_pow_) * (kx / (1.0f + kx));
    // the picture's per-cell level: what was just recorded there
    acc_pow_ += ww * 0.5f;
    acc_n_ += n;
}

// --- one block ---------------------------------------------------------------------
void RuinEffect::process(float* l, float* r, unsigned n, float amount, float aux, bool gate) {
    if (n == 0) return;
    if (!buf_) return;   // init failed: stay a bypass
    float keep = clamp01(amount);
    if (keep < kBypassBelow) keep = 0.0f;
    const float rot = clamp01(aux);
    const float dt = (float)n * inv_rate_;

    zero_background(4);

    // ---- bypass (KEEP at 0): the tape stops; after 1 s, fresh tape is spliced in ----
    if (keep == 0.0f && wet_ < 1.0e-5f) {
        wet_ = 0.0f;
        if (off_run_ < 0x7fffffffu) off_run_ += n;
        if (!spliced_ && (float)off_run_ * inv_rate_ >= 1.0f) {
            clear_tape();
            new_reel();
            spliced_ = true;
            abandon_ = 0.0f;
            collapsed_ = false;
            life_ = 1.0f;
        }
        active_ = false;
        update_scope(n);
        return;
    }
    off_run_ = 0;
    spliced_ = false;
    active_ = true;

    // ---- is anyone playing? ----
    float in_pk = 0.0f, in_sum = 0.0f;
    for (unsigned i = 0; i < n; ++i) {
        const float a = fabsf(l[i]), b = fabsf(r[i]);
        in_sum += a + b;
        if (a > in_pk) in_pk = a;
        if (b > in_pk) in_pk = b;
    }
    if (!(in_sum < 1.0e9f)) { update_scope(n); return; }   // garbage in: keep it off the tape
    if (gate || in_pk > kHeardAbove) { abandon_ = 0.0f; collapsed_ = false; }
    else if (abandon_ < 1.0e4f) abandon_ += dt;

    // ---- abandoned tape rots: a fast collapse, then exact silence and a new reel ----
    float doom = 0.0f, life_t = 1.0f;
    const float x = (abandon_ - kGrace) * (1.0f / kCollapse);
    if (x > 0.0f) {
        if (x >= 1.0f) { life_t = 0.0f; doom = kDoomClock; }
        else { const float x2 = x * x; life_t = 1.0f - x2 * x2; doom = kDoomClock * x; }
        if (collapsed_ || empty_) doom = 0.0f;   // nothing left to rot (or a fresh reel)
    }
    float life1;
    if (life_t <= life_) life1 = life_t;
    else { life1 = life_ + dt * 4.0f; if (life1 > life_t) life1 = life_t; }   // back to life over 0.25 s
    life_ = life1;

    erode(n, rot, doom);
    clock_ += n;

    if (life1 == 0.0f && h_ == 0.0f && x >= 1.0f && !collapsed_) {
        clear_tape();     // the collapse is complete: thread a new reel for the next phrase
        new_reel();
        collapsed_ = true;
    } else if (alive_ <= 0 && h_ == 0.0f) {
        new_reel();       // nothing left of this reel while playing on: thread a new one, fading in
        life_ = life1 = 0.0f;
    }

    // ---- nothing on the tape and nothing coming in: the tape just rolls ----
    if (empty_ && !(in_pk > 1.0e-7f)) {
        idx_ = (idx_ + n) % D_;
        wet_ = 0.9f * sqrtf(keep);
        fb_ = 0.0f;
        h_ = 0.0f;           // fades back in when something arrives
        lp_[0] = lp_[1] = hp_[0] = hp_[1] = 0.0f;
        if (acc_cell_ != cell_of(idx_)) { acc_cell_ = cell_of(idx_); acc_pow_ = 0.0f; acc_n_ = 0; }
        update_scope(n);
        return;
    }
    empty_ = false;

    // ---- controls ----
    const float wet1 = 0.9f * sqrtf(keep);
    const float erase = gate ? 0.85f : 1.0f;            // playing erases what is under the head
    const float rms = sqrtf(loop_pow_);
    const float trim = rms > 0.3f ? sqrtf(0.3f / rms) : 1.0f;   // a crowded loop erases itself
    const float fb1 = (0.60f + 0.385f * sqrtf(keep)) * erase * trim;

    float h1 = health_at((float)((idx_ + n) % D_)) * life1;
    const float hstep = dt * (1.0f / 0.012f);           // no oxide edge sharper than 12 ms
    if (h1 > h_ + hstep) h1 = h_ + hstep;
    if (h1 < h_ - hstep) h1 = h_ - hstep;
    if (!(h1 >= 0.0f)) h1 = 0.0f;
    if (h1 > 1.0f) h1 = 1.0f;

    // wow (0.33 Hz) and flutter (a smoothed random walk); the lag ramps across the block
    wow_ph_ += 0.33f * dt;
    if (wow_ph_ >= 1.0f) wow_ph_ -= 1.0f;
    {
        const float a = 1.0f / (1.0f + dt * 18.0f);
        flut_v_ = a * flut_v_ + 1.2f * sqrtf(1.0f - a * a) * rng_.bipolar();
        float k6 = dt * kTwoPi * 6.0f;
        if (k6 > 1.0f) k6 = 1.0f;
        flut_ += (flut_v_ - flut_) * k6;
        if (!(flut_ > -2.0f && flut_ < 2.0f)) flut_ = 0.0f;
        if (!(flut_v_ > -3.0f && flut_v_ < 3.0f)) flut_v_ = 0.0f;
    }
    float wph = wow_ph_;
    if (!(wph >= 0.0f && wph < 1.0f)) wph = wow_ph_ = 0.0f;
    const float wow = sine_lookup((uint32_t)(wph * 4294967040.0f));
    float lag1 = kBaseLag + (0.3f + 1.7f * rot) * (kWowDepth * wow + kFlutterDepth * flut_);
    if (lag1 < 4.0f) lag1 = 4.0f;
    if (lag1 > (float)(kMaxLag - 4)) lag1 = (float)(kMaxLag - 4);

    // generation loss per pass
    if (rot != klp_rot_) {
        klp_rot_ = rot;
        klp_ = 1.0f - expf(-kTwoPi * (9000.0f - 5000.0f * rot) * inv_rate_);
    }
    const float klp = klp_, khp = khp_;

    // shedding oxide at the edges of the damage: short dropouts, printed on the tape
    if (drop_left_ == 0) {
        const float hd = health_at((float)idx_);
        float rate = 14.0f * rho_[cell_of(idx_)] * 4.0f * hd * (1.0f - hd);
        if (rate > 18.0f) rate = 18.0f;
        if (rng_.unit() < rate * dt) {
            drop_target_ = 0.05f + 0.55f * rng_.unit();
            drop_left_ = (unsigned)((0.002f + 0.010f * rng_.unit()) * rate_);
        }
    }

    // the cells the heads touch in this block must hold blank or real tape
    zero_ahead(n + kMaxLag + 2);

    const int cell_before = cell_of(idx_);
    if (cell_before != acc_cell_) {
        if (acc_n_ > 0) lvl_[acc_cell_] = sqrtf(acc_pow_ / (float)acc_n_);
        acc_pow_ = 0.0f;
        acc_n_ = 0;
        acc_cell_ = cell_before;
    }
    run_tape(l, r, n, wet1, fb1, h1, lag1, klp, khp);

    // ---- exact silence: a whole pass of nothing on the tape and nothing coming in ----
    if (loop_pow_ < 1.0e-10f && !(in_pk > 1.0e-7f)) {
        quiet_run_ += n;
        if (quiet_run_ >= D_) clear_tape();
    } else {
        quiet_run_ = 0;
    }
    update_scope(n);
}

void RuinEffect::reset() {
    rng_.state = kSeed;
    idx_ = 0;
    clear_tape();
    new_reel();
    erode_cursor_ = 0;
    wet_ = 0.0f;
    fb_ = 0.0f;
    h_ = 0.0f;
    lag_ = kBaseLag;
    life_ = 1.0f;
    wow_ph_ = 0.0f;
    flut_v_ = flut_ = 0.0f;
    drop_g_ = 1.0f;
    drop_target_ = 1.0f;
    drop_left_ = 0;
    abandon_ = 0.0f;
    off_run_ = 0;
    spliced_ = true;
    collapsed_ = false;
    active_ = false;
    acc_cell_ = 0;
    scope_count_ = 0;
    scope_stage_ = 0;
    scope_np_ = 0;
}

// --- the picture -------------------------------------------------------------------
void RuinEffect::update_scope(unsigned n) {
    // The picture is built over three consecutive blocks (the grid, the wave
    // and half the reel, the rest of the reel) so that no block pays for all
    // of it; it is published when complete.
    scope_count_ += n;
    if (scope_stage_ == 0 && scope_count_ < scope_period_) return;
    ScopeData& d = pic_;
    if (scope_stage_ == 0) {
        scope_count_ = 0;
        const int head = cell_of(idx_ < D_ ? idx_ : 0);
        // the tape: eight lines of 32 cells on the right, the reel's space blank on
        // the left; three blank rows at the bottom keep the tape lines clear of
        // the level wave (gh 11: the lines end 27 % above the bottom, the wave
        // stays below 26 %)
        const int gw = 46, gh = 11, rows = 8, left = gw - 32;
        d.gw = gw;
        d.gh = gh;
        memset(d.grid + rows * gw, 0, (gh - rows) * gw * sizeof(float));
        for (int row = 0; row < rows; ++row) {
            float* g = d.grid + row * gw;
            for (int x = 0; x < left; ++x) g[x] = 0.0f;
#ifdef RUIN_NEON
            const float32x4_t zero = vdupq_n_f32(0.0f), one = vdupq_n_f32(1.0f);
            for (int x = 0; x < 32; x += 4) {
                const int c = row * 32 + x;
                const float32x4_t hv = vld1q_f32(health_ + c);
                const float32x4_t lv = vminq_f32(vmulq_n_f32(vld1q_f32(lvl_ + c), 4.0f), one);
                const float32x4_t v = vmlaq_f32(vdupq_n_f32(0.15f), vmulq_n_f32(hv, 0.85f), lv);
                vst1q_f32(g + left + x, vbslq_f32(vcgtq_f32(hv, zero), v, zero));
            }
#else
            for (int x = 0; x < 32; ++x) {
                const int c = row * 32 + x;
                float lv = 4.0f * lvl_[c];
                if (!(lv < 1.0f)) lv = 1.0f;
                g[left + x] = health_[c] > 0.0f ? 0.15f + 0.85f * health_[c] * lv : 0.0f;
            }
#endif
        }
        d.grid[(head >> 5) * gw + left + (head & 31)] = 1.0f;
        scope_stage_ = 1;
        return;
    }
    const float cx = 0.152f, cy = 0.5f, ry = 0.36f, rx = ry * (186.0f / 468.0f);
    int k0 = kCells / 4, k1 = kCells / 2;
    if (scope_stage_ == 1) {
        // the unrolled tape's level along the bottom, starting under the reel
        // (-0.94..-0.48 = 3 %..26 % of the pad height, under the tape lines)
        d.nwave = 256;
        for (int i = 0; i < kWave0; ++i) d.wave[i] = -0.94f;
        for (int i = kWave0; i < 256; ++i) {
            const float v = 3.0f * lvl_[wave_cell_[i - kWave0]];   // >= 0 by construction
            d.wave[i] = -0.94f + 0.46f * (v < 1.0f ? v : 1.0f);
        }
        // the reel turns with the tape: the head is at the top
        float head_frac = (float)idx_ * cells_per_sample_ * (1.0f / (float)kCells);
        if (!(head_frac >= 0.0f && head_frac < 1.0f)) head_frac = 0.0f;
        const uint32_t hph = (uint32_t)(head_frac * 4294967040.0f);
        scope_sh_ = sine_lookup(hph);
        scope_ch_ = sine_lookup(hph + 0x40000000u);
        scope_np_ = 0;
        k0 = 0;
        k1 = kCells / 4;
    }
    const float sh = scope_sh_, ch = scope_ch_;
    float* p = d.pts;
    int np = scope_np_;
    // the reel: one dot per pair of cells, a gap where the oxide is gone
#ifdef RUIN_NEON
    {
        const float32x4_t one = vdupq_n_f32(1.0f), zero = vdupq_n_f32(0.0f);
        float xs[4] __attribute__((aligned(16))), ys[4] __attribute__((aligned(16)));
        uint32_t keep[4] __attribute__((aligned(16)));
        for (int k = k0; k < k1; k += 4) {
            const float32x4x2_t hh = vld2q_f32(health_ + 2 * k);   // cells 2k, 2k+1, ...
            const float32x4x2_t ll = vld2q_f32(lvl_ + 2 * k);
            const float32x4_t hmin = vminq_f32(hh.val[0], hh.val[1]);
            const float32x4_t lv = vminq_f32(vmulq_n_f32(vaddq_f32(ll.val[0], ll.val[1]), 2.0f), one);
            const float32x4_t rad = vmlaq_n_f32(vdupq_n_f32(0.90f), lv, 0.18f);
            const float32x4_t rs = vld1q_f32(reel_s_ + k), rc = vld1q_f32(reel_c_ + k);
            // clockwise from the top: where this stretch of tape is relative to the head
            const float32x4_t sa = vmlsq_n_f32(vmulq_n_f32(rs, ch), rc, sh);
            const float32x4_t ca = vmlaq_n_f32(vmulq_n_f32(rc, ch), rs, sh);
            const float32x4_t x = vmlaq_f32(vdupq_n_f32(cx), vmulq_n_f32(rad, rx), sa);
            const float32x4_t y = vmlaq_f32(vdupq_n_f32(cy), vmulq_n_f32(rad, ry), ca);
            vst1q_f32(xs, vmaxq_f32(vminq_f32(x, one), zero));
            vst1q_f32(ys, vmaxq_f32(vminq_f32(y, one), zero));
            vst1q_u32(keep, vcgeq_f32(hmin, vdupq_n_f32(0.05f)));
            for (int j = 0; j < 4; ++j) {
                if (!keep[j]) continue;
                p[2 * np] = xs[j];
                p[2 * np + 1] = ys[j];
                ++np;
            }
        }
    }
#else
    for (int k = k0; k < k1; ++k) {
        const int c = 2 * k;
        const float hmin = health_[c] < health_[c + 1] ? health_[c] : health_[c + 1];
        if (hmin < 0.05f) continue;
        float lv = 2.0f * (lvl_[c] + lvl_[c + 1]);
        if (!(lv < 1.0f)) lv = 1.0f;
        const float rad = 0.90f + 0.18f * lv;
        // clockwise from the top: where this stretch of tape is relative to the head
        const float sa = reel_s_[k] * ch - reel_c_[k] * sh;
        const float ca = reel_c_[k] * ch + reel_s_[k] * sh;
        p[2 * np] = clamp01(cx + rx * rad * sa);
        p[2 * np + 1] = clamp01(cy + ry * rad * ca);
        ++np;
    }
#endif
    scope_np_ = np;
    if (scope_stage_ == 1) { scope_stage_ = 2; return; }

    // three spokes turning with the tape, and the head fixed at the top
    for (int s = 0; s < 3; ++s) {
        const int k = s * 43;   // a third of the way round
        const float sa = reel_s_[k] * ch - reel_c_[k] * sh;
        const float ca = reel_c_[k] * ch + reel_s_[k] * sh;
        for (int j = 1; j <= 3; ++j) {
            const float t = 0.18f * (float)j;
            p[2 * np] = clamp01(cx + rx * t * sa);
            p[2 * np + 1] = clamp01(cy + ry * t * ca);
            ++np;
        }
    }
    for (int k = 0; k < 2; ++k) {
        p[2 * np] = cx;
        p[2 * np + 1] = clamp01(cy + ry * 1.12f + 0.04f * (float)k);
        ++np;
    }
    d.npts = np;
    d.joined = false;
    scope_.publish(d);
    scope_stage_ = 0;
}

}  // namespace fr

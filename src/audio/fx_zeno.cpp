#include "audio/fx_zeno.h"

#include <math.h>
#include <string.h>

#if defined(__ARM_NEON__) || defined(__ARM_NEON)
#include <arm_neon.h>
#define ZENO_NEON 1
#endif

#include "audio/tables.h"

namespace fr {

namespace {

const float kRateLo = 0.5f;          // Hz: the slowest layer at phi = 0 (the layers: 0.5 .. 8 Hz)
const float kMaxRush = 0.3f;         // tempo octaves per second at either end of RUSH
const float kStill = 0.06f;          // |2 RUSH - 1| up to this holds still: the centre 12 %
const float kMu = 0.3125f;           // mean of the composite pulse (5/16 exactly)
const float kM2 = 0.1565f;           // its mean square (0.1563 analytically; 0.155..0.163 per channel)
const float kMakeupCap = 2.0f;       // +6 dB: the gain never exceeds twice the input
const float kBypassBelow = 0.002f;
const float kSmoothSec = 0.001f;     // each of the gain smoother's two stages
const float kDepthSec = 0.020f;      // DEPTH smoothing
const float kRushSec = 0.050f;       // RUSH smoothing
const float kDownbeatRest = 0.5f;    // s without a gate before a note gets the downbeat
const int kLadderRows = 12;          // picture: the top 12 rows hold the ladder (2.4 rows per octave) ...
const float kBandHalf = 1.0f;        // ... a layer's band is 1-2 rows high, with dark rows between
const float kWaveLo = -0.97f;        // ... and the gain wave runs below it: silence at -0.97,
const float kWaveSpan = 0.22f;       //     unity at -0.75, +6 dB at -0.53
const float kPicGain = 2.0f;         // the ladder's contrast stretch (it is shown small, in a dim palette)
const float kSettled = 2.0e-5f;      // the gains count as unity: a 1 ms one-pole stops 1.3e-6..2.7e-6
                                     // short of its target (half an ulp), so 1e-6 was never reached
const float kTwoTo32 = 4294967296.0f;
const float kInvTwoTo32 = 1.0f / 4294967296.0f;

inline float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }   // NaN -> 0

// 2^x for 0 <= x <= 1: Taylor terms, the last one adjusted so that 2^1 = 2
// exactly (within 1e-5 inside), so the tempo is continuous through the re-indexing.
inline float exp2_01(float x) {
    return 1.0f + x * (0.69314718f + x * (0.24022651f + x * (0.05550411f + x * (0.00961813f + x * 0.00150407f))));
}

// RUSH -> tempo octaves per second
inline float rush_speed(float aux) {
    const float x = 2.0f * aux - 1.0f;
    const float ax = fabsf(x);
    if (!(ax > kStill)) return 0.0f;
    const float u = (ax - kStill) * (1.0f / (1.0f - kStill));
    const float s = kMaxRush * u * sqrtf(u);
    return x > 0.0f ? s : -s;
}

// The exact constant-loudness gain for depth D: 1 / sqrt(E[(1 - D + D P)^2]), capped.
inline float makeup_for(float d) {
    const float e = (1.0f - d) * (1.0f - d) + 2.0f * d * (1.0f - d) * kMu + d * d * kM2;
    const float m = 1.0f / sqrtf(e);
    return m < kMakeupCap ? m : kMakeupCap;
}

}  // namespace

ZenoEffect::ZenoEffect()
    : rate_(44100.0f), th_(0), b_(0), phi_(0), inc_(0), inc_base_(0.0f), phi_scale_(0.0f), v_(0.0f),
      v_target_(0.0f), kv_(0.0f), tick_pos_(0), weights_stale_(false), d_(0.0f), d_target_(0.0f), kd_(0.0f),
      makeup_(1.0f),
      gtl_(1.0f), gtr_(1.0f), dgl_(0.0f), dgr_(0.0f), tl1_(1.0f), tr1_(1.0f), s1l_(1.0f), s1r_(1.0f), gl_(1.0f),
      gr_(1.0f), ks_(0.0f),
      active_(false), was_gate_(false), rest_(0), rest_need_(0), tick_count_(0), wave_ticks_(0),
      col_points_(0), pub_ticks_(0), publish_due_(false), acc_n_(0.0f), hist_head_(0), wave_head_(0) {
    memset(&pic_, 0, sizeof(pic_));
    set_rate(44100.0f);
    reset();
}

bool ZenoEffect::init(float rate, unsigned max_frames) {
    (void)max_frames;   // nothing to allocate: the state is a few hundred bytes plus the picture
    set_rate(rate);
    reset();
    return true;
}

void ZenoEffect::set_rate(float rate) {
    if (!(rate > 8000.0f && rate < 200000.0f)) rate = 44100.0f;
    rate_ = rate;
    const float tick_s = (float)kTick / rate;
    inc_base_ = kRateLo * tick_s * kTwoTo32;
    phi_scale_ = tick_s * kTwoTo32;
    ks_ = 1.0f - expf(-1.0f / (kSmoothSec * rate));
    kd_ = 1.0f - expf(-tick_s / kDepthSec);
    kv_ = 1.0f - expf(-tick_s / kRushSec);
    rest_need_ = (unsigned)(kDownbeatRest * rate);
}

void ZenoEffect::reset() {
    th_ = 0;
    b_ = 0;
    phi_ = 0;
    v_ = v_target_ = 0.0f;
    tick_pos_ = 0;
    update_inc();
    update_weights();
    for (int k = 0; k < kLayers; ++k) { p_[k] = 1.0f; acc_[k] = 0.0f; }
    d_ = d_target_ = 0.0f;
    makeup_ = 1.0f;
    gtl_ = gtr_ = tl1_ = tr1_ = s1l_ = s1r_ = gl_ = gr_ = 1.0f;
    dgl_ = dgr_ = 0.0f;
    active_ = false;
    was_gate_ = false;
    rest_ = rest_need_;   // the first note counts as one after a rest (the pattern is at its downbeat anyway)
    tick_count_ = 0;
    wave_ticks_ = col_points_ = 0;
    // The synth resets every effect of the chain at once (clear_effects()): the
    // first picture comes half a period later, so that the effects' picture work
    // does not land in the same block (CATMAP starts at 1/4, XRUN at 3/4).
    pub_ticks_ = kTicksPerPublish / 2;
    publish_due_ = false;
    acc_n_ = 0.0f;
    memset(hist_, 0, sizeof(hist_));
    hist_head_ = 0;
    for (int i = 0; i < kWave; ++i) wave_[i] = kWaveLo + kWaveSpan;   // unity gain
    wave_head_ = 0;
}

// --- the rhythm -------------------------------------------------------------------
void ZenoEffect::update_inc() {
    const float ph = (float)phi_ * kInvTwoTo32;
    inc_ = (uint32_t)(inc_base_ * exp2_01(ph));
}

void ZenoEffect::window(float* w) const {
    const float ph = (float)phi_ * kInvTwoTo32;
    for (int k = 0; k < kLayers; ++k) {
        const float s = sine_lookup((uint32_t)(((float)k + ph) * (0.1f * kTwoTo32)));   // sin(pi (k + phi) / 5)
        w[k] = s * s;
    }
}

void ZenoEffect::update_weights() {
    weights_stale_ = false;
    // lambda_k = 0.5 + 0.25 cos(pi (k + phi)) = 0.5 +- 0.25 cos(pi phi): even layers lean
    // left at phi = 0 and cross to the right as they climb an octave
    const float cp = sine_lookup((phi_ >> 1) + 0x40000000u);
    float wl[kLayers], wr[kLayers];
    window(wl);
    float sl = 0.0f, sr = 0.0f;
    for (int k = 0; k < kLayers; ++k) {
        const float w = wl[k];
        const float lam = (k & 1) ? 0.5f - 0.25f * cp : 0.5f + 0.25f * cp;
        wl[k] = w * lam;
        wr[k] = w - wl[k];
        sl += wl[k];
        sr += wr[k];
    }
    // sum w = 5/2 and 1/4 <= lambda <= 3/4: both sums are at least 0.6 -- unless the
    // sine table is still empty (an effect constructed before init_tables()): then
    // equal weights, never a division by zero (init() computes the real ones)
    if (!(sl > 0.1f && sr > 0.1f)) {
        for (int k = 0; k < kLayers; ++k) al_[k] = ar_[k] = 1.0f / (float)kLayers;
        return;
    }
    const float il = 1.0f / sl, ir = 1.0f / sr;
    for (int k = 0; k < kLayers; ++k) {
        al_[k] = wl[k] * il;
        ar_[k] = wr[k] * ir;
    }
}

void ZenoEffect::clock_tick() {
    ++tick_count_;
    // controls, smoothed per tick
    v_ += (v_target_ - v_) * kv_;
    if (fabsf(v_target_ - v_) < 1.0e-6f) v_ = v_target_;
    float d = d_ + (d_target_ - d_) * kd_;
    if (fabsf(d_target_ - d) < 1.0e-5f) d = d_target_;
    if (d != d_) {
        d_ = d;
        makeup_ = makeup_for(d);
    }

    // the master phase; b_ counts its cycles
    const uint32_t t0 = th_;
    th_ += inc_;
    if (th_ < t0) ++b_;

    // the tempo ladder
    const int32_t dphi = (int32_t)(v_ * phi_scale_);
    if (dphi == 0) return;
    const uint32_t p0 = phi_;
    phi_ += (uint32_t)dphi;
    if (dphi > 0 && phi_ < p0) {
        // past the top octave: old layer k becomes layer k + 1 at the same rate, phase,
        // weight and pan; the new slowest layer (half the old master, its phase
        // completed by the parity of the cycle count) enters at weight 0, and the
        // old fastest one, which had faded out, leaves
        th_ = (th_ >> 1) | ((b_ & 1u) << 31);
        b_ >>= 1;
        for (int k = kLayers - 1; k > 0; --k) acc_[k] = acc_[k - 1];
        acc_[0] = 0.0f;
    } else if (dphi < 0 && phi_ > p0) {
        // below the bottom: old layer k becomes layer k - 1; a new fastest layer enters at weight 0
        b_ = (b_ << 1) | (th_ >> 31);
        th_ <<= 1;
        for (int k = 0; k < kLayers - 1; ++k) acc_[k] = acc_[k + 1];
        acc_[kLayers - 1] = 0.0f;
    }
    update_inc();
    // the weights matter only to the audio: while bypassed they are brought up to date
    // once, when DEPTH comes back (the picture computes its own window per column)
    if (active_) update_weights();
    else weights_stale_ = true;
}

void ZenoEffect::pulses(float weight) {
    for (int k = 0; k < kLayers; ++k) {
        // layer k's phase is the master's shifted left by k: its beats nest exactly
        const float c = sine_lookup((th_ << k) + 0x40000000u);   // cos: 1 on the beat
        const float h = 0.5f + 0.5f * c;
        const float p = h * h * h;                               // ~30 % duty
        p_[k] = p;
        acc_[k] += weight * p;
    }
    acc_n_ += weight;
}

void ZenoEffect::tick() {
    clock_tick();
    pulses(1.0f);
    float pl = 0.0f, pr = 0.0f;
    for (int k = 0; k < kLayers; ++k) {
        pl += al_[k] * p_[k];
        pr += ar_[k] * p_[k];
    }
    const float a = makeup_ * (1.0f - d_), b = makeup_ * d_;
    tl1_ = a + b * pl;
    tr1_ = a + b * pr;
    dgl_ = (tl1_ - gtl_) * (1.0f / (float)kTick);
    dgr_ = (tr1_ - gtr_) * (1.0f / (float)kTick);
    scope_tick();
}

void ZenoEffect::downbeat() {
    th_ = 0;
    b_ = 0;
    tick_pos_ = 0;   // a tick right now: the gains head for the downbeat (the smoother rounds it off)
}

// --- one block -------------------------------------------------------------------------
void ZenoEffect::process(float* l, float* r, unsigned n, float amount, float aux, bool gate) {
    if (n == 0) return;

    // The downbeat rule: only a note after a real rest (no gate for 0.5 s)
    // restarts the pattern.  Sequencer steps (a breath of at most 20 ms),
    // legato and quick re-touches keep it running, so the acceleration is
    // never hidden.  Every note after a rest has a gate edge, so note_start()
    // is not needed.
    if (gate) {
        if (!was_gate_ && rest_ >= rest_need_) downbeat();
        rest_ = 0;
    } else if (rest_ < rest_need_) {
        rest_ += n;
    }
    was_gate_ = gate;

    float amt = clamp01(amount);
    if (amt < kBypassBelow) amt = 0.0f;
    d_target_ = amt > 0.0f ? powf(amt, 0.7f) : 0.0f;
    v_target_ = rush_speed(clamp01(aux));

    if (!active_ && d_target_ == 0.0f) {
        // exact bypass: the audio is not touched, but the rhythm keeps running
        // (cheaply), so RUSH and the picture still move
        unsigned left = n;
        while (left > 0) {
            if (tick_pos_ == 0) {
                clock_tick();
                if ((tick_count_ & 3u) == 0) pulses(4.0f);
                scope_tick();
            }
            unsigned m = kTick - tick_pos_;
            if (m > left) m = left;
            tick_pos_ = (tick_pos_ + m) & (kTick - 1);
            left -= m;
        }
        if (publish_due_) { publish_due_ = false; publish_scope(); }
        return;
    }
    if (weights_stale_) update_weights();
    active_ = true;

    unsigned i = 0;
    while (i < n) {
        if (tick_pos_ == 0) tick();
        unsigned m = kTick - tick_pos_;
        if (m > n - i) m = n - i;
        run_gains(l + i, r + i, m);
        tick_pos_ = (tick_pos_ + m) & (kTick - 1);
        if (tick_pos_ == 0) { gtl_ = tl1_; gtr_ = tr1_; }   // exactly on the targets at each tick
        i += m;
    }

    // a poisoned state starts again from unity (cannot happen; NaN-proof anyway)
    if (!(gl_ > -1.0f && gl_ < 4.0f && gr_ > -1.0f && gr_ < 4.0f && s1l_ > -1.0f && s1l_ < 4.0f &&
          s1r_ > -1.0f && s1r_ < 4.0f && gtl_ > -1.0f && gtl_ < 4.0f && gtr_ > -1.0f && gtr_ < 4.0f)) {
        gl_ = gr_ = s1l_ = s1r_ = gtl_ = gtr_ = tl1_ = tr1_ = 1.0f;
        dgl_ = dgr_ = 0.0f;
    }
    if (!(d_ >= 0.0f && d_ <= 1.0f)) d_ = 0.0f;
    if (!(makeup_ >= 1.0f && makeup_ <= kMakeupCap)) makeup_ = makeup_for(d_);
    if (!(v_ >= -1.0f && v_ <= 1.0f)) v_ = 0.0f;

    // DEPTH gone and the gains settled at unity: an exact bypass from the next block on
    if (d_target_ == 0.0f && d_ == 0.0f && fabsf(gl_ - 1.0f) < kSettled && fabsf(gr_ - 1.0f) < kSettled &&
        fabsf(s1l_ - 1.0f) < kSettled && fabsf(s1r_ - 1.0f) < kSettled && fabsf(gtl_ - 1.0f) < kSettled &&
        fabsf(gtr_ - 1.0f) < kSettled) {
        gl_ = gr_ = s1l_ = s1r_ = gtl_ = gtr_ = tl1_ = tr1_ = 1.0f;
        dgl_ = dgr_ = 0.0f;
        active_ = false;
    }
    if (publish_due_) { publish_due_ = false; publish_scope(); }
}

// The gains for m samples inside one tick: the targets ramp linearly towards
// the next tick's, then pass the smoother's two stages; both channels side by
// side (NEON: one 2-lane vector).
void ZenoEffect::run_gains(float* l, float* r, unsigned m) {
#ifdef ZENO_NEON
    float32x2_t gt = vset_lane_f32(gtr_, vdup_n_f32(gtl_), 1);
    float32x2_t s1 = vset_lane_f32(s1r_, vdup_n_f32(s1l_), 1);
    float32x2_t g = vset_lane_f32(gr_, vdup_n_f32(gl_), 1);
    const float32x2_t dg = vset_lane_f32(dgr_, vdup_n_f32(dgl_), 1);
    const float32x2_t k = vdup_n_f32(ks_);
    float32x2_t x = vdup_n_f32(0.0f);
    for (unsigned j = 0; j < m; ++j) {
        gt = vadd_f32(gt, dg);
        s1 = vmla_f32(s1, vsub_f32(gt, s1), k);
        g = vmla_f32(g, vsub_f32(s1, g), k);
        x = vld1_lane_f32(l + j, x, 0);
        x = vld1_lane_f32(r + j, x, 1);
        x = vmul_f32(x, g);
        vst1_lane_f32(l + j, x, 0);
        vst1_lane_f32(r + j, x, 1);
    }
    gtl_ = vget_lane_f32(gt, 0);
    gtr_ = vget_lane_f32(gt, 1);
    s1l_ = vget_lane_f32(s1, 0);
    s1r_ = vget_lane_f32(s1, 1);
    gl_ = vget_lane_f32(g, 0);
    gr_ = vget_lane_f32(g, 1);
#else
    float gtl = gtl_, gtr = gtr_, s1l = s1l_, s1r = s1r_, gl = gl_, gr = gr_;
    const float dgl = dgl_, dgr = dgr_, k = ks_;
    for (unsigned j = 0; j < m; ++j) {
        gtl += dgl;
        gtr += dgr;
        s1l += (gtl - s1l) * k;
        s1r += (gtr - s1r) * k;
        gl += (s1l - gl) * k;
        gr += (s1r - gr) * k;
        l[j] *= gl;
        r[j] *= gr;
    }
    gtl_ = gtl; gtr_ = gtr; s1l_ = s1l; s1r_ = s1r; gl_ = gl; gr_ = gr;
#endif
}

// --- the picture -----------------------------------------------------------------------
// Its clock runs in ticks: a wave point every 22, a column every 176 (8 points),
// a picture every 88.
void ZenoEffect::scope_tick() {
    if (++wave_ticks_ >= (unsigned)kTicksPerPoint) {
        wave_ticks_ = 0;
        float g = 0.5f * (gl_ + gr_);          // the applied gain, 0..2
        if (!(g > 0.0f)) g = 0.0f;             // also NaN
        if (g > 2.0f) g = 2.0f;
        wave_[wave_head_] = kWaveLo + kWaveSpan * g;
        wave_head_ = (wave_head_ + 1) & (kWave - 1);
        if (++col_points_ >= (unsigned)kPointsPerCol) {
            col_points_ = 0;
            paint_column(hist_[hist_head_], acc_, acc_n_);
            hist_head_ = (hist_head_ + 1) & (kGridW - 1);
            for (int k = 0; k < kLayers; ++k) acc_[k] = 0.0f;
            acc_n_ = 0.0f;
        }
    }
    if (++pub_ticks_ >= (unsigned)kTicksPerPublish) {
        pub_ticks_ = 0;
        publish_due_ = true;
    }
}

// One column of the rhythm spectrogram: each layer's mean pulse over the
// column, times its window weight, as a band centred at the height of its
// tempo (rows from the bottom of the ladder: (k + phi) * 12 / 5).  Stretched
// (x2, then the square root) so that it reads in the effects page's small box
// and dim palette: the strongest layer's beats saturate, the faint and the
// fast layers still show.  The rows under the ladder stay dark for the wave.
void ZenoEffect::paint_column(float* col, const float* acc, float acc_n) const {
    for (int r = 0; r < kGridH; ++r) col[r] = 0.0f;
    if (!(acc_n > 0.0f)) return;
    const float inv = kPicGain / acc_n;
    const float ph = (float)phi_ * kInvTwoTo32;
    float w[kLayers];
    window(w);
    for (int k = 0; k < kLayers; ++k) {
        const float v = w[k] * acc[k] * inv;
        if (!(v > 1.0e-4f)) continue;
        const float y = ((float)k + ph) * ((float)kLadderRows / (float)kLayers);
        int r0 = (int)(y - kBandHalf - 0.5f);
        int r1 = (int)(y + kBandHalf);
        if (r0 < 0) r0 = 0;
        if (r1 > kLadderRows - 1) r1 = kLadderRows - 1;
        for (int rb = r0; rb <= r1; ++rb) {
            const float t = 1.0f - fabsf((float)rb + 0.5f - y) * (1.0f / kBandHalf);
            if (t > 0.0f) col[kLadderRows - 1 - rb] += v * t;
        }
    }
    for (int r = 0; r < kGridH; ++r) {
        const float v = clamp01(col[r]);
        col[r] = v > 0.0f ? sqrtf(v) : 0.0f;
    }
}

void ZenoEffect::publish_scope() {
    ScopeData& d = pic_;
    d.npts = 0;
    d.joined = false;
    d.gw = kGridW;
    d.gh = kGridH;
    // the finished columns, oldest first, and the column being gathered now on the right
    // (just after a column closes: 32 finished ones)
    const bool fresh = !(acc_n_ > 0.0f);
    const int closed = fresh ? kGridW : kGridW - 1;
    for (int c = 0; c < closed; ++c) {
        const float* src = hist_[(hist_head_ + (unsigned)(kGridW - closed + c)) & (kGridW - 1)];
        for (int r = 0; r < kGridH; ++r) d.grid[r * kGridW + c] = src[r];
    }
    if (!fresh) {
        float part[kGridH];
        paint_column(part, acc_, acc_n_);
        for (int r = 0; r < kGridH; ++r) d.grid[r * kGridW + kGridW - 1] = part[r];
    }
    // the applied gain over the last 2 s, up to now, under the ladder (between
    // column closes it runs up to half a column ahead of the grid)
    d.nwave = kWave;
    for (unsigned i = 0; i < (unsigned)kWave; ++i) d.wave[i] = wave_[(wave_head_ + i) & (kWave - 1)];
    scope_.publish(d);
}

}  // namespace fr

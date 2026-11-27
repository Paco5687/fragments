#include "audio/eng_hive.h"

#include <math.h>
#include <string.h>

#if (defined(__ARM_NEON__) || defined(__ARM_NEON)) && !defined(HIVE_NO_NEON)
#include <arm_neon.h>
#define HIVE_NEON 1
#endif

#include "audio/tables.h"

namespace fr {

namespace {

const float kTwoTo32 = 4294967296.0f;

// The flock (docs/module/hive.md, validated in the designer's Python model
// at this 256-sample step).  Distances in semitones, velocities in st/s.
const float kSepPush = 300.0f;                // separation push at zero distance
const float kSepR0 = 0.6f, kSepR1 = 2.4f;     // radius 0.6 + 2.4 (1 - SWARM)
const float kAltScale = 4.0f;                 // altitude counts 4x: birds separate mostly along pitch
const float kNeighbour = 6.0f;                // alignment radius
const float kAlign = 6.0f, kCohere = 40.0f;   // times SWARM
const float kWellK = 900.0f;                  // spring at full depth and HUNGER (about 4.8 Hz)
const float kCatch = 2.5f;                    // a well's catchment
const float kWellBias = 0.3f;                 // the nearest well is argmin |x - w| - 0.3 depth
const float kNoise = 400.0f;                  // temperature, times (1 - HUNGER)^2
const float kDrag0 = 8.0f, kDrag1 = 30.0f;    // drag 8 + 30 HUNGER (1/s)
const float kWall = 200.0f;
const float kVxMax = 60.0f, kVyMax = 3.0f;
const float kBelow = 12.0f, kAbove = 44.0f;   // the flock's range around the note (harmonics 1..12 fit)
const float kChase = 7.0f;                    // a legato note: the birds chase the first fifth of the move
const float kFold = 1.5f;                     // a bird this far outside the range moves by octaves back into it
const float kFlutter = 0.12f;                 // a flying bird's wobble
const float kPerch = 0.3f;                    // a bird this close to a well sings at full voice
const float kTopFade = 6.0f;                  // voices fade out over the last 6 st below 0.42 fs
const float kSideW = 0.8f;                    // pan from altitude
const float kLevel = 0.35f;                   // the design's normalisation ...
const float kOutGain = 1.6f;                  // ... times this (see the As built notes)
const float kScentTau = 5.0f;                 // evaporation time constant (s)
const float kScentHold = 1.0f;                // the scent still ages this long after the gate closes (s)
const float kScentFloor = 1.0e-3f;
const float kScentFull = 0.5f;                // seconds of scent for SCENT to act in full
const float kNoteScent = 0.5f;                // one note lays at most this much (s): a held note
                                              // must not drown the phrase before it
const float kMinDepth = 0.02f;                // shallower wells are ignored
const float kRowSeconds = 0.75f;              // the picture's scent history: one row per 0.75 s
const float kViewTau = 0.15f;                 // the picture's window glides to a new note in about this (s)

// sin(pi/2 z) on [-1, 1], odd minimax polynomial: max error 6e-7 (-124 dB),
// as clean as the shared interpolated table and cheaper on NEON
const float kS1 = 1.57079101f, kS3 = -0.64589285f, kS5 = 0.0794343446f, kS7 = -0.00433309529f;

inline float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }   // NaN -> 0
inline float clampf(float v, float lo, float hi) { return v > lo ? (v < hi ? v : hi) : lo; }   // NaN -> lo
inline bool sane(float v) { return v > -1.0e4f && v < 1.0e4f; }   // also false for NaN
inline float sane_pitch(float p) { return p > -12.0f && p < 140.0f ? p : 60.0f; }

#ifdef HIVE_NEON
// Four sines at once.  The phase is moved a quarter cycle, folded by its
// ones' complement magnitude and moved back, which gives z in [-1, 1] with
// sin(2 pi phase) = sin(pi/2 z); then the polynomial.
inline float32x4_t sine4(uint32x4_t ph) {
    const int32x4_t r = vreinterpretq_s32_u32(vaddq_u32(ph, vdupq_n_u32(0x40000000u)));
    const int32x4_t a = veorq_s32(r, vshrq_n_s32(r, 31));
    const float32x4_t z = vcvtq_n_f32_s32(vsubq_s32(a, vdupq_n_s32(0x40000000)), 30);
    const float32x4_t z2 = vmulq_f32(z, z);
    float32x4_t q = vmlaq_n_f32(vdupq_n_f32(kS5), z2, kS7);
    q = vmlaq_f32(vdupq_n_f32(kS3), z2, q);
    q = vmlaq_f32(vdupq_n_f32(kS1), z2, q);
    return vmulq_f32(z, q);
}
#endif

}  // namespace

HiveEngine::HiveEngine()
    : rate_(0.0f), dt_(kStep / 44100.0f), evap_(1.0f), pmax_(133.0f), inc_scale_(0.0f), row_period_(129),
      hold_period_(172), nwells_(0), nactive_(0), scent_sum_(0.0f), ntop_(0), note_age_(0.0f), hold_left_(0),
      last_note_(60.0f), last_dn_(0.0f), phys_pos_(0),
      prev_gate_(false), need_place_(true), last_p1_(-1000.0f), carry_(false), carry_from_(60.0f), carry_note_(60.0f),
      carry_free_(0.0f), carry_steps_(0),
      row_head_(0), row_steps_(0), trail_head_(0), scope_count_(0), frame_(0), scope_stage_(0), scope_note_(60.0f),
      view_note_(60.0f) {
    memset(phase_, 0, sizeof(phase_));
    memset(inc_, 0, sizeof(inc_));
    memset(dinc_, 0, sizeof(dinc_));
    memset(am_, 0, sizeof(am_));
    memset(as_, 0, sizeof(as_));
    memset(dam_, 0, sizeof(dam_));
    memset(das_, 0, sizeof(das_));
    memset(x_, 0, sizeof(x_));
    memset(y_, 0, sizeof(y_));
    memset(vx_, 0, sizeof(vx_));
    memset(vy_, 0, sizeof(vy_));
    memset(flut_, 0, sizeof(flut_));
    memset(flut_inc_, 0, sizeof(flut_inc_));
    memset(fold_, 0, sizeof(fold_));
    memset(wx_, 0, sizeof(wx_));
    memset(wd_, 0, sizeof(wd_));
    memset(scent_, 0, sizeof(scent_));
    memset(active_, 0, sizeof(active_));
    memset(top_s_, 0, sizeof(top_s_));
    memset(top_b_, 0, sizeof(top_b_));
    memset(rows_, 0, sizeof(rows_));
    memset(trail_x_, 0, sizeof(trail_x_));
    memset(trail_y_, 0, sizeof(trail_y_));
    memset(land_, 0, sizeof(land_));
    memset(&sd_, 0, sizeof(sd_));
    for (int k = 0; k < kHarm; ++k) {
        harm_[k] = 12.0f * log2f((float)(k + 1));      // just intonation: note + 12 log2(k)
        hdep_[k] = 1.0f / (1.0f + 0.08f * (float)k);
    }
    for (int k = 0; k < kGauss; ++k) {
        const float u = ((float)k / 32.0f) / 0.8f;
        gauss_[k] = expf(-u * u);
    }
    for (int r = 0; r < kGridH; ++r) row_w_[r] = expf(-((float)r + 0.5f) * kRowSeconds / kScentTau);
    set_rate(44100.0f);
    reset(44100.0f);
}

void HiveEngine::set_rate(float rate) {
    rate_ = rate > 1000.0f ? rate : 44100.0f;
    dt_ = (float)kStep / rate_;
    evap_ = expf(-dt_ / kScentTau);
    pmax_ = 69.0f + 12.0f * log2f(0.42f * rate_ / 440.0f);   // 133.75 at 44.1 kHz
    inc_scale_ = 440.0f * kTwoTo32 / rate_;
    row_period_ = (unsigned)(kRowSeconds * rate_ / (float)kStep + 0.5f);
    if (row_period_ < 1) row_period_ = 1;
    hold_period_ = (unsigned)(kScentHold * rate_ / (float)kStep + 0.5f);
    // every bird flutters at its own rate between 4 and 7 Hz
    for (int i = 0; i < kBirds; ++i) {
        float g = (float)i * 0.618034f;
        g -= floorf(g);
        flut_inc_[i] = (uint32_t)((4.0f + 3.0f * g) * (float)kStep / rate_ * kTwoTo32);
    }
}

bool HiveEngine::init(float rate, unsigned /*max_frames*/) {
    init_tables();   // idempotent; the flutter (and the scalar path) use the shared sine table
    set_rate(rate);
    memset(scent_, 0, sizeof(scent_));
    nactive_ = 0;
    scent_sum_ = 0.0f;
    ntop_ = 0;
    memset(rows_, 0, sizeof(rows_));
    row_head_ = 0;
    row_steps_ = 0;
    reset(rate);
    return true;
}

// The oscillators and the birds start again; the scent map and its picture
// do not: the synth calls reset() on every wake from sleep, which with
// effects off happens 23 ms after a note ends.
void HiveEngine::reset(float rate) {
    if (rate != rate_) set_rate(rate);
    for (int i = 0; i < kBirds; ++i) {
        phase_[i] = rng_.next();   // never all in phase: no coherent onset
        inc_[i] = 0;
        dinc_[i] = 0;
        am_[i] = as_[i] = dam_[i] = das_[i] = 0.0f;
        vx_[i] = vy_[i] = 0.0f;
        flut_[i] = rng_.next();
    }
    need_place_ = true;   // the next render places the flock around its note
    prev_gate_ = false;
    note_age_ = 0.0f;
    hold_left_ = 0;       // an engine switch: the time away does not count (a wake comes with the gate on)
    carry_ = false;
    memset(fold_, 0, sizeof(fold_));
    phys_pos_ = 0;
    scope_count_ = 0;
    frame_ = 0;
    scope_stage_ = 0;
}

// A note after the previous one ended: the birds start spread over harmonics
// 2..12, with a little scatter (for a high note, the harmonics beyond the
// range are folded down by octaves).
//   From silence (keep_order false) they take random altitudes 0.15..0.85,
// drawn one per stratum (eleven strata, shuffled), so that every note starts
// with a balanced stereo image: eleven independent pans tilt it by 1-2 dB,
// and at high HUNGER the birds keep their altitude for the whole note.
//   While the previous note still sounds (keep_order true) the oscillators
// ramp instead of jumping: every bird takes the target of its own rank in
// pitch and keeps its altitude, so the flock re-forms with small moves.
void HiveEngine::place(float note, bool keep_order) {
    const float hi = note + kAbove < pmax_ ? note + kAbove : pmax_;
    x_[0] = note;
    y_[0] = 0.5f;
    float tx[kBirds - 1];
    for (int k = 0; k < kBirds - 1; ++k) {
        float x = note + harm_[k + 1] + 1.5f * rng_.bipolar();
        if (x > hi + kFold) x -= 12.0f * ceilf((x - hi) * (1.0f / 12.0f));
        tx[k] = x;
    }
    if (keep_order) {
        int order[kBirds - 1];
        for (int k = 0; k < kBirds - 1; ++k) order[k] = k + 1;
        for (int a = 1; a < kBirds - 1; ++a) {   // birds by pitch, targets by pitch (11 each)
            for (int c = a; c > 0 && x_[order[c - 1]] > x_[order[c]]; --c) {
                const int t = order[c]; order[c] = order[c - 1]; order[c - 1] = t;
            }
            for (int c = a; c > 0 && tx[c - 1] > tx[c]; --c) {
                const float t = tx[c]; tx[c] = tx[c - 1]; tx[c - 1] = t;
            }
        }
        for (int k = 0; k < kBirds - 1; ++k) x_[order[k]] = tx[k];
    } else {
        int slot[kBirds - 1];
        for (int k = 0; k < kBirds - 1; ++k) slot[k] = k;
        for (int k = kBirds - 2; k > 0; --k) {
            int j = (int)(rng_.unit() * (float)(k + 1));
            j = j > k ? k : j;
            const int t = slot[k];
            slot[k] = slot[j];
            slot[j] = t;
        }
        for (int i = 1; i < kBirds; ++i) {
            x_[i] = tx[i - 1];
            y_[i] = 0.15f + 0.7f * ((float)slot[i - 1] + rng_.unit()) * (1.0f / (float)(kBirds - 1));
        }
        for (int t = 0; t < kTrail; ++t)
            for (int i = 0; i < kBirds; ++i) { trail_x_[t][i] = x_[i]; trail_y_[t][i] = y_[i]; }
    }
    for (int i = 0; i < kBirds; ++i) {
        vx_[i] = vy_[i] = 0.0f;
        fold_[i] = 0;
    }
}

// From now on the flock moves along with the note's glide, except for the
// first free_st semitones of the move (which the birds chase).
void HiveEngine::start_carry(float from, float free_st) {
    carry_ = true;
    carry_from_ = carry_note_ = from;
    carry_free_ = free_st;
    carry_steps_ = 0;
}

// A new note while one is held (legato, re-strike): scatter the flock.
void HiveEngine::startle() {
    for (int i = 1; i < kBirds; ++i) {
        vx_[i] += 40.0f * rng_.bipolar();
        vy_[i] += 1.5f * rng_.bipolar();
    }
}

// Deposit while the gate is held and the note is not gliding (for the first
// kNoteScent seconds of deposits), evaporate every active bin while the scent
// ages (see physics()), and keep the kTop strongest bins (sorted, strongest
// first).
void HiveEngine::scent_step(float note, bool deposit, bool age) {
    if (deposit && note_age_ < kNoteScent) {
        note_age_ += dt_;
        int bin = (int)(note * 4.0f + 0.5f);
        bin = bin < 0 ? 0 : (bin >= kBins ? kBins - 1 : bin);
        if (!(scent_[bin] > 0.0f)) {   // a new bin (an active bin is always > 0)
            scent_[bin] = 0.0f;
            active_[nactive_++] = (uint16_t)bin;
        }
        scent_[bin] += dt_;
        int m = (int)(note + 0.5f);
        m = m < 0 ? 0 : (m >= kRowBins ? kRowBins - 1 : m);
        rows_[row_head_][m] += dt_;
    }
    const float ev = age ? evap_ : 1.0f;
    float sum = 0.0f;
    int nt = 0;
    for (int k = 0; k < nactive_;) {
        const int bin = active_[k];
        const float s = scent_[bin] * ev;
        if (!(s >= kScentFloor && s < 1.0e4f)) {   // evaporated (or garbage): drop it
            scent_[bin] = 0.0f;
            active_[k] = active_[--nactive_];
            continue;
        }
        scent_[bin] = s;
        sum += s;
        if (nt < kTop || s > top_s_[nt - 1]) {
            int j = nt < kTop ? nt++ : kTop - 1;
            while (j > 0 && top_s_[j - 1] < s) {
                top_s_[j] = top_s_[j - 1];
                top_b_[j] = top_b_[j - 1];
                --j;
            }
            top_s_[j] = s;
            top_b_[j] = bin;
        }
        ++k;
    }
    ntop_ = nt;
    scent_sum_ = sum;
    // the picture's history moves on with the scent's clock: its rows are
    // weighted by the evaporation since they were laid
    if (age && ++row_steps_ >= row_period_) {
        row_steps_ = 0;
        row_head_ = (row_head_ + 1) % kGridH;
        memset(rows_[row_head_], 0, sizeof(rows_[0]));
    }
}

// Perches: the note's harmonics with depth (1 - S)/(1 + 0.08 (k - 1)), and
// the strongest scent bins with every octave of them inside the flock's
// range, with depth S s/s_max.  Nothing at or above the top of the range
// (note + 44, or 0.42 fs): a perch there would hold birds against the wall.
void HiveEngine::build_wells(float note, float strength) {
    int nw = 0;
    const float hd = 1.0f - strength;
    const float top = note + kAbove < pmax_ ? note + kAbove : pmax_;
    for (int k = 0; k < kHarm; ++k) {
        const float w = note + harm_[k];
        if (w >= top) break;
        const float d = hd * hdep_[k];
        if (d > kMinDepth) { wx_[nw] = w; wd_[nw] = d; ++nw; }
    }
    if (strength > 0.0f && ntop_ > 0) {
        const float lo = note - kBelow;
        float hi = note + kAbove;
        if (hi > pmax_) hi = pmax_;
        const float inv_max = 1.0f / top_s_[0];
        for (int t = 0; t < ntop_; ++t) {
            const float d = strength * top_s_[t] * inv_max;
            if (!(d > kMinDepth)) break;   // sorted: the rest are shallower
            const float p = (float)top_b_[t] * 0.25f;
            float w = p + 12.0f * ceilf((lo - p) * (1.0f / 12.0f));
            if (w <= lo) w += 12.0f;
            for (; w < hi && nw < kMaxWells; w += 12.0f) { wx_[nw] = w; wd_[nw] = d; ++nw; }
        }
    }
    nwells_ = nw;
}

// One physics step (every kStep samples).  snap: a note from silence, so the
// oscillators jump to the new targets instead of ramping.
void HiveEngine::physics(float note, bool gate, float swarm, float hunger, float scent, bool snap) {
    // The glide: the synth's is exponential, so the rest of it is dn r/(1 - r)
    // with r the ratio of the last two steps.  Scent is laid only once a glide
    // is within half a scent bin of its end, so that a slow GLIDE does not
    // spend a note's allowance along the way.
    if (snap) { last_note_ = note; last_dn_ = 0.0f; }
    const float dn = note - last_note_;
    bool steady = true;
    if (fabsf(dn) > 1.0e-5f) {
        const float r = last_dn_ != 0.0f ? dn / last_dn_ : 1.0f;
        steady = r > 0.0f && r < 0.999f && fabsf(dn * r / (1.0f - r)) < 0.125f;
    }
    last_dn_ = dn;
    last_note_ = note;
    // The scent ages only while you play: while the gate is held and for
    // kScentHold after it closes, so the gaps within a phrase count, but not
    // the silence the synth keeps rendering while it stays awake (seconds
    // with the effects on) nor the quiet end of a long release.
    bool age = true;
    if (gate) hold_left_ = hold_period_;
    else if (hold_left_ > 0) --hold_left_;
    else age = false;
    scent_step(note, gate && steady, age);
    float fill = scent_sum_ * (1.0f / kScentFull);
    if (fill > 1.0f) fill = 1.0f;
    build_wells(note, scent * fill);   // an empty memory falls back to the harmonics

    // the carry: the flock moves along with the part of the glide beyond carry_free_
    if (carry_) {
        const float m0 = carry_note_ - carry_from_, m1 = note - carry_from_, f = carry_free_;
        const float e0 = m0 > f ? m0 - f : (m0 < -f ? m0 + f : 0.0f);
        const float e1 = m1 > f ? m1 - f : (m1 < -f ? m1 + f : 0.0f);
        const float shift = e1 - e0;
        if (shift != 0.0f)
            for (int i = 1; i < kBirds; ++i) x_[i] += shift;
        const float step = note - carry_note_;
        carry_note_ = note;
        if (++carry_steps_ > 2 && fabsf(step) < 0.002f) carry_ = false;   // the glide has settled
    }

    const float dt = dt_;
    x_[0] = note;
    y_[0] = 0.5f;
    vx_[0] = vy_[0] = 0.0f;
    float cx = 0.0f, cy = 0.0f;
    for (int i = 0; i < kBirds; ++i) { cx += x_[i]; cy += y_[i]; }
    cx *= 1.0f / (float)kBirds;
    cy *= 1.0f / (float)kBirds;
    const float r = kSepR0 + kSepR1 * (1.0f - swarm);
    const float r2 = r * r, inv_r = 1.0f / r;
    const float noise = kNoise * (1.0f - hunger) * (1.0f - hunger);
    const float drag = kDrag0 + kDrag1 * hunger;
    const float lo = note - kBelow;
    const float hi = note + kAbove < pmax_ ? note + kAbove : pmax_;   // the top wall starts here, not 2 st inside
    const float kw = kWellK * hunger;
    const float al = kAlign * swarm, co = kCohere * swarm;
    for (int i = 1; i < kBirds; ++i) {
        const float xi = x_[i], yi = y_[i];
        float ax = 0.0f, ay = 0.0f, mvx = 0.0f, mvy = 0.0f;
        int cnt = 0;
        for (int j = 0; j < kBirds; ++j) {
            if (j == i) continue;
            const float dx = xi - x_[j], dy = (yi - y_[j]) * kAltScale;
            const float d2 = dx * dx + dy * dy;
            if (d2 < kNeighbour * kNeighbour) {
                mvx += vx_[j];
                mvy += vy_[j];
                ++cnt;
                if (d2 < r2) {   // separation, mostly along pitch
                    const float d = sqrtf(d2) + 1e-6f;
                    const float push = kSepPush * (1.0f - d * inv_r) / d;
                    ax += dx * push;
                    ay += dy * push * (1.0f / 24.0f);
                }
            }
        }
        if (cnt) {
            const float ic = 1.0f / (float)cnt;
            ax += (mvx * ic - vx_[i]) * al;
            ay += (mvy * ic - vy_[i]) * al;
        }
        ax += (cx - xi) * co;
        ay += (cy - yi) * co;
        if (nwells_ > 0) {   // the nearest perch pulls (deeper ones win ties)
            float best = 1.0e9f, bw = xi, bd = 0.0f;
            for (int k = 0; k < nwells_; ++k) {
                const float key = fabsf(xi - wx_[k]) - kWellBias * wd_[k];
                if (key < best) { best = key; bw = wx_[k]; bd = wd_[k]; }
            }
            const float d = xi - bw, u = d * (1.0f / kCatch);
            ax -= kw * bd * d * expf(-u * u);
        }
        // temperature: about N(0, 1) from three uniforms
        ax += (rng_.bipolar() + rng_.bipolar() + rng_.bipolar()) * noise;
        ay += (rng_.bipolar() + rng_.bipolar() + rng_.bipolar()) * noise * (1.0f / 24.0f);
        if (xi < lo + 2.0f) ax += (lo + 2.0f - xi) * kWall;
        if (xi > hi) ax -= (xi - hi) * kWall;
        if (yi < 0.05f) ay += (0.05f - yi) * kWall;
        if (yi > 0.95f) ay -= (yi - 0.95f) * kWall;
        vx_[i] = clampf(vx_[i] + (ax - drag * vx_[i]) * dt, -kVxMax, kVxMax);
        vy_[i] = clampf(vy_[i] + (ay - drag * vy_[i]) * dt, -kVyMax, kVyMax);
    }
    for (int i = 1; i < kBirds; ++i) {
        x_[i] += vx_[i] * dt;
        y_[i] = clamp01(y_[i] + vy_[i] * dt);
    }

    // A bird driven far outside the range (a leap of the note) fades out over
    // one period, moves while silent to the octave of its pitch inside the
    // range that is farthest from the other birds (and at least a fourth
    // above the queen, where the range allows), and fades in again: no
    // pile-up against a wall, and no pairs with birds already there.
    const float fold_lo = note + 5.0f + 12.0f <= hi ? note + 5.0f : lo;
    for (int i = 1; i < kBirds; ++i) {
        if (fold_[i] == 1) {
            if (fabsf(am_[i]) < 1.0e-6f) {
                float x = x_[i];
                if (!(fabsf(x - note) < 1000.0f)) x = note + 12.0f;
                float best = x, best_d = -1.0f;
                for (float c = x - 12.0f * floorf((x - fold_lo) * (1.0f / 12.0f)); c <= hi; c += 12.0f) {
                    float d = 1.0e9f;
                    for (int j = 0; j < kBirds; ++j) {
                        if (j == i) continue;
                        const float e = fabsf(c - x_[j]);
                        d = e < d ? e : d;
                    }
                    if (d > best_d) { best_d = d; best = c; }
                }
                x_[i] = best;
                vx_[i] = 0.0f;
                fold_[i] = 2;
            }
        } else if (x_[i] > hi + kFold || x_[i] < lo - kFold) {
            fold_[i] = 1;
        }
    }

    // voices: perched birds sing at full voice, high ones softer, the queen at 1
    float a[kBirds];
    uint32_t inc_t[kBirds];
    float sum2 = 1.0f;
    a[0] = 1.0f;
    inc_t[0] = 0;
    for (int i = 1; i < kBirds; ++i) {
        flut_[i] += flut_inc_[i];
        const float sp = fabsf(vx_[i]) * (1.0f / 20.0f);
        const float xe = x_[i] + kFlutter * (sp < 1.0f ? sp : 1.0f) * sine_lookup(flut_[i]);
        float near = 1.0e9f;
        for (int k = 0; k < nwells_; ++k) {
            const float e = fabsf(x_[i] - wx_[k]);
            near = e < near ? e : near;
        }
        const float u = near * (1.0f / kPerch);
        const float p = u < 6.0f ? expf(-u * u) : 0.0f;
        const float up = x_[i] - note;
        float ai = (0.35f + 0.65f * p) / (1.0f + (up > 0.0f ? up : 0.0f) * (1.0f / 24.0f));
        // muted at 0.42 fs and above, and faded in below it: the walls hold the
        // birds that find no perch of a high note just under 0.42 fs, and there
        // they would sing as a cluster at 16-18 kHz
        const float edge = (pmax_ - xe) * (1.0f / kTopFade);
        if (!(edge >= 1.0f)) ai *= edge > 0.0f ? edge : 0.0f;
        if (fold_[i] == 1) ai = 0.0f;   // fading out before an octave move
        a[i] = ai;
        sum2 += ai * ai;
        const float xc = clampf(xe, -24.0f, pmax_ + 2.0f);
        inc_t[i] = (uint32_t)(exp2f((xc - 69.0f) * (1.0f / 12.0f)) * inc_scale_);
    }
    const float norm = kLevel * kOutGain / sqrtf(sum2);
    for (int i = 0; i < kBirds; ++i) {
        const float m = a[i] * norm;
        const float s = i == 0 ? 0.0f : m * (2.0f * y_[i] - 1.0f) * kSideW;
        if (snap) {
            am_[i] = m;
            as_[i] = s;
            dam_[i] = das_[i] = 0.0f;
            if (i > 0) { inc_[i] = inc_t[i]; dinc_[i] = 0; }
            if (fold_[i] == 2) fold_[i] = 0;
        } else {
            dam_[i] = (m - am_[i]) * (1.0f / (float)(kStep / kSub));
            das_[i] = (s - as_[i]) * (1.0f / (float)(kStep / kSub));
            if (i > 0) {
                if (fold_[i] == 2) {   // silent: its frequency jumps to the new octave
                    inc_[i] = inc_t[i];
                    dinc_[i] = 0;
                    fold_[i] = 0;
                } else {
                    dinc_[i] = (int32_t)(inc_t[i] - inc_[i]) / (int32_t)kStep;   // a linear ramp over the period
                }
            }
        }
    }
}

// len samples (at most kSub) of the twelve oscillators, amplitudes held.
void HiveEngine::run(float* out, float* side, unsigned len) {
#ifdef HIVE_NEON
    uint32x4_t p0 = vld1q_u32(phase_), p1 = vld1q_u32(phase_ + 4), p2 = vld1q_u32(phase_ + 8);
    uint32x4_t i0 = vld1q_u32(inc_), i1 = vld1q_u32(inc_ + 4), i2 = vld1q_u32(inc_ + 8);
    const uint32x4_t d0 = vreinterpretq_u32_s32(vld1q_s32(dinc_));
    const uint32x4_t d1 = vreinterpretq_u32_s32(vld1q_s32(dinc_ + 4));
    const uint32x4_t d2 = vreinterpretq_u32_s32(vld1q_s32(dinc_ + 8));
    const float32x4_t m0 = vld1q_f32(am_), m1 = vld1q_f32(am_ + 4), m2 = vld1q_f32(am_ + 8);
    const float32x4_t s0 = vld1q_f32(as_), s1 = vld1q_f32(as_ + 4), s2 = vld1q_f32(as_ + 8);
    for (unsigned k = 0; k < len; ++k) {
        i0 = vaddq_u32(i0, d0);
        i1 = vaddq_u32(i1, d1);
        i2 = vaddq_u32(i2, d2);
        p0 = vaddq_u32(p0, i0);
        p1 = vaddq_u32(p1, i1);
        p2 = vaddq_u32(p2, i2);
        const float32x4_t w0 = sine4(p0), w1 = sine4(p1), w2 = sine4(p2);
        float32x4_t mid = vmulq_f32(m0, w0);
        mid = vmlaq_f32(mid, m1, w1);
        mid = vmlaq_f32(mid, m2, w2);
        float32x4_t sd = vmulq_f32(s0, w0);
        sd = vmlaq_f32(sd, s1, w1);
        sd = vmlaq_f32(sd, s2, w2);
        const float32x2_t r = vpadd_f32(vadd_f32(vget_low_f32(mid), vget_high_f32(mid)),
                                        vadd_f32(vget_low_f32(sd), vget_high_f32(sd)));
        vst1_lane_f32(out + k, r, 0);
        vst1_lane_f32(side + k, r, 1);
    }
    vst1q_u32(phase_, p0); vst1q_u32(phase_ + 4, p1); vst1q_u32(phase_ + 8, p2);
    vst1q_u32(inc_, i0); vst1q_u32(inc_ + 4, i1); vst1q_u32(inc_ + 8, i2);
#else
    // the shared interpolated table (bench: see the As built notes)
    uint32_t ph[kBirds], in[kBirds];
    float m[kBirds], s[kBirds];
    for (int i = 0; i < kBirds; ++i) { ph[i] = phase_[i]; in[i] = inc_[i]; m[i] = am_[i]; s[i] = as_[i]; }
    for (unsigned k = 0; k < len; ++k) {
        float mid = 0.0f, sd = 0.0f;
        for (int i = 0; i < kBirds; ++i) {
            in[i] += (uint32_t)dinc_[i];
            ph[i] += in[i];
            const float w = sine_lookup(ph[i]);
            mid += m[i] * w;
            sd += s[i] * w;
        }
        out[k] = mid;
        side[k] = sd;
    }
    for (int i = 0; i < kBirds; ++i) { phase_[i] = ph[i]; inc_[i] = in[i]; }
#endif
}

void HiveEngine::render(float* out, float* side, unsigned n, const EngineBlock& b) {
    if (n == 0) return;
    const float p0 = sane_pitch(b.pitch0), p1 = sane_pitch(b.pitch1);

    // the queen sits exactly on the note, ramped across the block like every engine
    uint32_t q0 = b.inc0, q1 = b.inc1;
    if (q0 > 0x7FFFFFFFu) q0 = 0x7FFFFFFFu;
    if (q1 > 0x7FFFFFFFu) q1 = 0x7FFFFFFFu;
    inc_[0] = q0;
    dinc_[0] = (int32_t)(q1 - q0) / (int32_t)n;

    // A new note.  The physics clock starts again with it.
    //  - From silence (after reset(), or the synth jumped the pitch, which it
    //    does only while its envelope is below 1e-4): a fresh placement, and
    //    the oscillators jump to it.
    //  - After a note that still sounds (its release): a fresh placement that
    //    keeps the birds' order, ramped, carried along the glide from the old
    //    pitch.  (Jumping there clicked, and placed the flock round the old note.)
    //  - Legato or a re-strike while held: the flock is startled and chases
    //    its moving perches for the first fifth of the move; beyond that it
    //    is carried, so after a leap the birds swoop at most a fifth to their
    //    new perches instead of piling up against a wall.
    bool snap = false;
    if (need_place_ || b.trigger) {
        if (need_place_ || (!prev_gate_ && fabsf(p0 - last_p1_) > 1.0e-3f)) {
            place(p0, false);
            snap = true;
            carry_ = false;
        } else if (!prev_gate_) {
            place(p0, true);
            start_carry(p0, 0.0f);
        } else {
            startle();
            start_carry(p0, kChase);
        }
        need_place_ = false;
        phys_pos_ = 0;
        note_age_ = 0.0f;   // every note lays its own scent
    }

    const float inv_n = 1.0f / (float)n;
    unsigned pos = 0;
    while (pos < n) {
        if (phys_pos_ == 0) {   // the physics, every kStep samples counted across blocks
            const float f = (float)pos * inv_n;
            physics(p0 + (p1 - p0) * f, b.gate, clamp01(b.a0 + (b.a1 - b.a0) * f),
                    clamp01(b.b0 + (b.b1 - b.b0) * f), clamp01(b.c0 + (b.c1 - b.c0) * f), snap);
            snap = false;
        }
        if ((phys_pos_ & (kSub - 1)) == 0) {   // amplitudes step every kSub samples
            for (int i = 0; i < kBirds; ++i) { am_[i] += dam_[i]; as_[i] += das_[i]; }
        }
        unsigned len = kSub - (phys_pos_ & (kSub - 1));
        if (len > n - pos) len = n - pos;
        run(out + pos, side + pos, len);
        pos += len;
        phys_pos_ = (phys_pos_ + len) & (kStep - 1);
    }
    prev_gate_ = b.gate;
    last_p1_ = p1;

    // ---- guards: no bad value may stick ----
    bool ok = true;
    for (int i = 0; i < kBirds; ++i) {
        if (!(sane(x_[i]) && sane(vx_[i]) && sane(vy_[i]) && y_[i] >= 0.0f && y_[i] <= 1.0f && sane(am_[i]) &&
              sane(as_[i]) && sane(dam_[i]) && sane(das_[i])))
            ok = false;
    }
    if (!ok) {
        place(p1, false);
        for (int i = 0; i < kBirds; ++i) { am_[i] = as_[i] = dam_[i] = das_[i] = 0.0f; dinc_[i] = 0; }
        phys_pos_ = 0;
        need_place_ = true;
        carry_ = false;
    }
    if (!(scent_sum_ < 1.0e4f)) {
        memset(scent_, 0, sizeof(scent_));
        nactive_ = ntop_ = 0;
        scent_sum_ = 0.0f;
    }

    // ---- picture, about 30 times a second, its work split over two blocks ----
    if (scope_stage_ == 1) {
        scope_grid_publish(scope_note_);
        scope_stage_ = 0;
    }
    scope_count_ += n;
    const unsigned period = (unsigned)(rate_ * (1.0f / 30.0f));
    if (scope_stage_ == 0 && scope_count_ >= period) {
        scope_count_ -= period;
        if (scope_count_ >= period) scope_count_ = 0;
        if (++frame_ & 1u) push_trail();   // trail positions every other frame
        // The window is note-relative (engines are not told the pad's pitch
        // range), so it glides to a new note instead of jumping with it.
        view_note_ += (p1 - view_note_) * (1.0f - expf(-1.0f / (30.0f * kViewTau)));
        if (!sane(view_note_)) view_note_ = p1;
        scope_birds(view_note_, clamp01(b.b1));
        scope_note_ = view_note_;
        scope_stage_ = 1;
    }
}

void HiveEngine::push_trail() {
    for (int i = 0; i < kBirds; ++i) {
        trail_x_[trail_head_][i] = x_[i];
        trail_y_[trail_head_][i] = y_[i];
    }
    trail_head_ = (trail_head_ + 1) % kTrail;
}

// The picture, first half.  pts: the birds and their trails on a
// note-relative window from an octave below the note to 44 semitones above
// (altitudes drawn within 0.04..0.96, off the pad's frame).  wave: the perch
// landscape (where the birds want to land).
void HiveEngine::scope_birds(float note, float hunger) {
    const float x0 = note - kBelow;
    const float kx = 1.0f / (kBelow + kAbove);
    int np = 0;
    for (int i = 0; i < kBirds; ++i) {
        for (int t = 0; t < kTrail; ++t) {
            sd_.pts[2 * np] = clamp01((trail_x_[t][i] - x0) * kx);
            sd_.pts[2 * np + 1] = clampf(trail_y_[t][i], 0.04f, 0.96f);
            ++np;
        }
        sd_.pts[2 * np] = clamp01((x_[i] - x0) * kx);
        sd_.pts[2 * np + 1] = clampf(y_[i], 0.04f, 0.96f);
        ++np;
    }
    sd_.npts = np;
    sd_.joined = false;

    // the landscape: -0.9 + sum(depth HUNGER exp(-((p - w)/0.8)^2)), from a table
    for (int c = 0; c < kWave; ++c) land_[c] = 0.0f;
    const float cols = (float)(kWave - 1) / (kBelow + kAbove);   // columns per semitone
    const float reach = (float)(kGauss - 1) / 32.0f;            // semitones
    for (int k = 0; k < nwells_; ++k) {
        const float cc = (wx_[k] - x0) * cols;
        int c0 = (int)ceilf(cc - reach * cols), c1 = (int)floorf(cc + reach * cols);
        if (c0 < 0) c0 = 0;
        if (c1 > kWave - 1) c1 = kWave - 1;
        const float d = wd_[k];
        for (int c = c0; c <= c1; ++c) {
            const int g = (int)(fabsf((float)c - cc) * (32.0f / cols) + 0.5f);
            if (g < kGauss) land_[c] += d * gauss_[g];
        }
    }
    for (int c = 0; c < kWave; ++c) sd_.wave[c] = clampf(-0.9f + hunger * land_[c], -1.0f, 1.0f);
    sd_.nwave = kWave;
}

// The picture, second half, one block later.  grid: the scent memory on the
// same window, newest at the top, one row per 0.75 s, so your phrase sinks
// down the pad as it fades.
void HiveEngine::scope_grid_publish(float note) {
    const float x0 = note - kBelow;
    const float kx = 1.0f / (kBelow + kAbove);
    sd_.gw = kGridW;
    sd_.gh = kGridH;
    for (int c = 0; c < kGridW * kGridH; ++c) sd_.grid[c] = 0.0f;
    int m0 = (int)ceilf(x0), m1 = (int)ceilf(note + kAbove) - 1;
    if (m0 < 0) m0 = 0;
    if (m1 > kRowBins - 1) m1 = kRowBins - 1;
    const float gcols = (float)kGridW * kx;
    for (int r = 0; r < kGridH; ++r) {
        const float* row = rows_[(row_head_ - r + kGridH) % kGridH];
        float* g = sd_.grid + r * kGridW;
        const float w = row_w_[r] * (1.0f / 0.4f);   // a fresh 0.4 s note is full brightness
        for (int m = m0; m <= m1; ++m) {
            if (row[m] <= 0.0f) continue;
            int c = (int)(((float)m - x0) * gcols);
            c = c < 0 ? 0 : (c > kGridW - 1 ? kGridW - 1 : c);
            g[c] += row[m] * w;
        }
        for (int c = 0; c < kGridW; ++c) g[c] = clamp01(g[c]);
    }
    scope_.publish(sd_);
}

}  // namespace fr

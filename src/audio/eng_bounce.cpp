#include "audio/eng_bounce.h"

#include <math.h>

#include "audio/tables.h"

namespace fr {

namespace {

const float kTwoPi = 6.28318531f;
const float kInv2To32 = 1.0f / 4294967296.0f;
const float kRadPerPhase = 6.28318531f / 4294967296.0f;   // table radians per phase unit
const double kInv2To32d = 1.0 / 4294967296.0;
const uint32_t kQuarter = 0x40000000u;                     // cos(p) = sine_lookup(p + kQuarter)
const float kLn14_3 = 2.66025954f;                         // ln 14.3

// ---- physics ----
const float kDropHeight = 3.0f;    // a new ball starts at rest 3 table amplitudes above the table
const float kStickV = 1.0e-3f;     // e * |w| below this: the ball comes to rest (end of a Zeno chatter)
// Phase increments: about 1 Hz .. 13.3 kHz (MIDI 127 is 12.5 kHz; keeps dtau and its reciprocal defined).
const uint32_t kIncMin = 100000u, kIncMax = 1300000000u;
// A new ball joins at once the flight of a ball released at the last passage
// of its drop phase if that ball would still be at least this high above the
// table at every check (checks at most 0.1 rad apart: the gap cannot dip by
// more than 0.003 between them).
const float kAirMargin = 0.05f;

// ---- impulses: amp = min(1.5, 0.5 * (I / Ibar) * sqrt(cycles since the last impact)) ----
const float kImpBase = 0.5f, kImpCap = 1.5f;

// ---- voices (each one is bounded by its normaliser: |v| < T) ----
const float kRelease = 0.3f;                   // peak followers: instant attack, 0.3 s release
const float kFeltT = 0.7f, kFeltF = 0.02f;     // felt: the gap, in table amplitudes
const float kWoodT = 0.72f, kWoodF = 0.1f;     // wood: clicks in impulse units (a lone impulse peaks at its size)
const float kSteelT = 0.5f, kSteelF = 0.5f;    // steel: ring in impulse units (mode 1 rings at the impulse size)
const float kOutHpHz = 25.0f;                  // the output's high-pass (2nd-order Butterworth)
const float kOutGain = 1.6f;                   // without it the lab tour sat at about -20.8 dB (the hum alone)
const float kHum = 0.4f, kHumShake = 0.6f;     // the table's own tone: 0.4 * (1 - 0.6 * SHAKE)
// Sub-audio rumble: the felt voice is scaled by (thr / interval)^2 once the
// impacts are sparser than thr = min(12 table cycles, 50 ms).
const float kSparseCycles = 12.0f, kSparseTime = 0.05f, kSparseSmooth = 0.02f;
const float kModeRatio[3] = {1.0f, 2.76f, 5.40f};

// NaN maps to 0 (every comparison with NaN is false).
inline float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }
inline bool sane(float v) { return v > -1.0e4f && v < 1.0e4f; }   // also false for NaN

// log2 to about 0.01 (plenty for a picture); -40 for zero or less.
inline float fast_log2(float x) {
    if (!(x > 1e-12f)) return -40.0f;
    union { float f; uint32_t i; } u;
    u.f = x;
    const float e = (float)(int)((u.i >> 23) & 255u) - 128.0f;
    u.i = (u.i & 0x007FFFFFu) | 0x3F800000u;
    const float m = u.f;
    return e + (-0.34484843f * m + 2.02466578f) * m - 0.67487759f;
}

}  // namespace

BounceEngine::BounceEngine()
    : rate_(44100.0f), prev_inc1_(0), phase_(0), cycles_(0), stuck_(true), y_(0.0f), v_(0.0f), h_(0.0f),
      drop_pending_(false), drop_now_(false), drop_phase_(0), last_note_(-1000), strikes_(0), ibar_(1.0f),
      t_last_(0.0),
      ivl_(1.0f), pend_(0.0f), hq_(0.0f), hp_(0.0f), pkf_(0.0f), gsp_(1.0f), lp1_(0.0f), lp2_(0.0f),
      dcb_(0.0f), pkw_(0.0f), pks_(0.0f), ox1_(0.0f), ox2_(0.0f), oy1_(0.0f), oy2_(0.0f), hb0_(1.0f),
      hb1_(0.0f), ha1_(0.0f), ha2_(0.0f), felt_on_(false),
      wood_on_(false), steel_on_(false), hpos_(0),
      imp_n_(0), scope_count_(0), shown_p_(0), cand_p_(0), cand_n_(0) {
    for (int j = 0; j < kModes; ++j) { ry1_[j] = ry2_[j] = 0.0f; r_[j] = 0.0f; g_[j] = 0.0f; }
    memset(hist_, 0, sizeof(hist_));
    memset(imp_t_, 0, sizeof(imp_t_));
    memset(imp_i_, 0, sizeof(imp_i_));
    memset(hits_, 0, sizeof(hits_));
    memset(glow_, 0, sizeof(glow_));
    memset(&sd_, 0, sizeof(sd_));
}

bool BounceEngine::init(float rate, unsigned /*max_frames*/) {
    reset(rate);
    return true;
}

void BounceEngine::clear_voices() {
    hq_ = hp_ = pkf_ = 0.0f;
    lp1_ = lp2_ = dcb_ = pkw_ = 0.0f;
    for (int j = 0; j < kModes; ++j) ry1_[j] = ry2_[j] = 0.0f;
    pks_ = 0.0f;
    pend_ = 0.0f;
    ox1_ = ox2_ = oy1_ = oy2_ = 0.0f;
}

void BounceEngine::reset(float rate) {
    rate_ = rate > 1000.0f ? rate : 44100.0f;
    // the steel modes: T60 = 0.6 / (1 + j) s, input gain (1 - r^2) / 2
    for (int j = 0; j < kModes; ++j) {
        const float t60 = 0.6f / (float)(1 + j);
        r_[j] = expf(-6.9077553f / (t60 * rate_));
        g_[j] = 0.5f * (1.0f - r_[j] * r_[j]);
    }
    // The output's high-pass: 2nd-order Butterworth at 25 Hz.  At C1 the
    // undertones are infrasound (f0/2 = 16 Hz); a DC blocker alone left 66 %
    // of the energy of C1 below 25 Hz.
    {
        const float w0 = kTwoPi * kOutHpHz / rate_;
        const float cw = cosf(w0), al = sinf(w0) * 0.70710678f;   // sin(w0) / (2 Q), Q = 1/sqrt(2)
        const float a0 = 1.0f + al;
        hb0_ = 0.5f * (1.0f + cw) / a0;
        hb1_ = -(1.0f + cw) / a0;
        ha1_ = -2.0f * cw / a0;
        ha2_ = (1.0f - al) / a0;
    }
    // The ball rests on the table.  last_note_ and strikes_ survive: the synth
    // resets between staccato notes, and re-strikes must still walk through
    // the drop sequence.
    prev_inc1_ = 0;
    phase_ = 0;
    cycles_ = 0;
    stuck_ = true;
    y_ = v_ = h_ = 0.0f;
    drop_pending_ = drop_now_ = false;
    ibar_ = 1.0f;
    t_last_ = 0.0;
    ivl_ = 1.0f;
    gsp_ = 1.0f;
    clear_voices();
    felt_on_ = wood_on_ = steel_on_ = false;
    // picture: entry 0 is the table's zero crossing at phase 0
    hist_[0] = 0.0f;
    hpos_ = 1;
    imp_n_ = 0;
    shown_p_ = cand_p_ = cand_n_ = 0;
    memset(hits_, 0, sizeof(hits_));
    memset(glow_, 0, sizeof(glow_));
    scope_count_ = 0;
}

// Bookkeeping of one impact of strength I (relative speed, table units) at
// time t (table cycles) and table phase p.  Returns the impulse's size.
float BounceEngine::impact(float I, double t, uint32_t p) {
    const float since = (float)(t - t_last_);
    t_last_ = t;
    float c = since > 0.25f ? since : 0.25f;
    if (c > 9.0f) c = 9.0f;
    float amp = kImpBase * (I / ibar_) * sqrtf(c);
    if (amp > kImpCap) amp = kImpCap;
    ibar_ += (I - ibar_) * 0.01f;
    if (!(ibar_ > 1.0e-6f)) ibar_ = 1.0e-6f;
    ivl_ += ((since < 64.0f ? since : 64.0f) - ivl_) * 0.3f;
    // the Poincare section: phase within the table cycle x log strength
    // (2^-7 .. 2^5, top row strongest)
    int row = (int)((fast_log2(I) + 7.0f) * (16.0f / 12.0f));
    if (row < 0) row = 0;
    if (row > kGridH - 1) row = kGridH - 1;
    hits_[(kGridH - 1 - row) * kGridW + (int)(p >> 27)] += 1.0f;
    // strong impacts for the period detector (the chatter tail is left out:
    // whether a sample resolves its last tiny bounces varies from cycle to cycle)
    if (I >= 0.3f * ibar_) {
        imp_t_[imp_n_ & (kImpRing - 1)] = t;
        imp_i_[imp_n_ & (kImpRing - 1)] = I;
        ++imp_n_;
    }
    return amp;
}

void BounceEngine::render(float* out, float* /*side*/, unsigned n, const EngineBlock& b) {
    if (n == 0) return;
    // A new note after a pause too short for the synth to sleep: the synth
    // snaps pitch and macros (inc0 jumps from the last block's inc1) without
    // calling reset(), and it does so only while its envelope is below 1e-4.
    // Start from the same clean state as after a sleep: otherwise the old
    // note's ball, the steel ring re-tuned to the new pitch, the filters and
    // the peak limiters would carry into the new note.
    if (prev_inc1_ != 0 && b.inc0 != prev_inc1_) reset(rate_);
    prev_inc1_ = b.inc1 != 0 ? b.inc1 : 1u;
    const float fs = rate_;
    const float inv_n = 1.0f / (float)n;

    // ---- pitch ------------------------------------------------------------------
    uint32_t inc_a = b.inc0, inc_b = b.inc1;
    if (inc_a < kIncMin) inc_a = kIncMin;
    if (inc_b < kIncMin) inc_b = kIncMin;
    if (inc_a > kIncMax) inc_a = kIncMax;
    if (inc_b > kIncMax) inc_b = kIncMax;
    const int32_t dinc = (int32_t)(inc_b - inc_a) / (int32_t)n;
    const float f0 = (float)inc_b * fs * kInv2To32;

    // ---- SHAKE and ELASTIC: the physics, per block ---------------------------------
    const float A = clamp01(b.a1), B = clamp01(b.b1);
    const float gam = 1.0f / (0.7f * expf(A * kLn14_3));   // gravity in table units: 1 / Gamma
    const float e = 0.2f + 0.72f * B;                        // restitution
    const float dt = 0.5f * ((float)inc_a + (float)inc_b) * kRadPerPhase;   // table radians per sample
    const float inv_dt = 1.0f / dt;
    const float g1 = -0.5f * gam * dt * dt, g2 = -gam * dt;
    // A resting ball leaves the table where the table accelerates downwards
    // faster than gravity, sin(tau) = gamma (never when Gamma < 1).  The exact
    // crossing is found on the integer phase, so the launch does not jitter
    // with the sample grid (at high notes that jitter broke periodic orbits).
    const bool can_detach = gam < 1.0f;
    uint32_t ph_d = 0;
    float cd = 0.0f;
    if (can_detach) {
        ph_d = (uint32_t)(asinf(gam) * (4294967296.0f / kTwoPi));
        cd = sqrtf(1.0f - gam * gam);
        // SHAKE turned up while the ball rests past the detach point: let go now
        if (stuck_ && sine_lookup(phase_) > gam) {
            stuck_ = false;
            y_ = sine_lookup(phase_);
            v_ = sine_lookup(phase_ + kQuarter);
            h_ = 0.0f;
        }
    }

    // ---- a new note drops a new ball -----------------------------------------------
    // Every ball is released at rest kDropHeight above the table as the table
    // passes drop_phase_: phase 0 for the first strike of a note, the next
    // value of a golden-ratio sequence for each re-strike of the same note.
    // So a note's ball never depends on when the finger landed (renders and
    // captures reproduce it), and re-striking tries the other attractors.  If
    // a ball released at the last passage of drop_phase_ would still be in the
    // air, the new ball joins its flight at once (the same flight relative to
    // the table); otherwise it waits for the next passage.  A re-strike is a
    // trigger on the note the last one ended on with no glide under way; the
    // count survives reset(), so the same note after any silence is a
    // re-strike, and only a note after a different note gets the first ball.
    const float pn = b.pitch1;
    const int note = (pn > -1000.0f && pn < 1000.0f) ? (int)floorf(pn + 0.5f) : 0;
    if (b.trigger) {
        if (note == last_note_ && fabsf(b.pitch1 - b.pitch0) < 1.0e-3f) ++strikes_;
        else strikes_ = 0;
        drop_phase_ = strikes_ * 0x9E3779B9u;
        drop_pending_ = true;
        drop_now_ = airborne(drop_phase_, phase_ + inc_a, gam);
    }
    if (b.gate) last_note_ = note;

    // ---- the voices' coefficients, per block -----------------------------------------
    const float rel = expf(-1.0f / (kRelease * fs));
    const float f_hp = f0 * 0.1f > 30.0f ? f0 * 0.1f : 30.0f;
    const float k_hp = 1.0f - expf(-kTwoPi * f_hp / fs);
    const float f_lp = 3.0f * f0 < 0.4f * fs ? 3.0f * f0 : 0.4f * fs;
    const float k_lp = 1.0f - expf(-kTwoPi * f_lp / fs);
    // two equal one-poles: a lone impulse peaks at about k * max(k, 1/e)
    const float wnorm = 1.0f / (k_lp * (k_lp > 0.36787944f ? k_lp : 0.36787944f));
    const float k_dc = 1.0f - expf(-kTwoPi * 14.0f / fs);
    float ra1[kModes], ra2[kModes], rg[kModes];
    {
        // A lone impulse of size x rings mode j at g_j x / sin w_j (the design's
        // balance); the input gains are scaled by sin w_1 / g_1 so that mode 1
        // rings at the impulse size at every pitch ("impulse units").
        const float fmax = 0.45f * fs;
        const float sw1 = sinf(kTwoPi * (f0 < fmax ? f0 : fmax) / fs);
        for (int j = 0; j < kModes; ++j) {
            float fj = f0 * kModeRatio[j];
            rg[j] = fj < fmax ? g_[j] * sw1 / g_[0] : 0.0f;   // a mode above 0.45 fs only rings out
            if (fj > fmax) fj = fmax;
            ra1[j] = 2.0f * r_[j] * cosf(kTwoPi * fj / fs);
            ra2[j] = -r_[j] * r_[j];
        }
    }

    // ---- felt gain against sub-audio rumble (impacts sparser than min(12 cycles, 50 ms)) ----
    const double t_start = (double)cycles_ + (double)phase_ * kInv2To32d;
    const float gsp0 = gsp_;
    {
        const float since = (float)(t_start - t_last_);
        const float x = ivl_ > since ? ivl_ : since;
        float thr = kSparseTime * f0;
        if (thr > kSparseCycles) thr = kSparseCycles;
        const float r = x > thr ? thr / x : 1.0f;
        gsp_ += (r * r - gsp_) * (1.0f - expf(-(float)n / (kSparseSmooth * fs)));
    }

    // ---- SKIN: triangular crossfade, ramped across the block, output gain folded in ----
    const float c0 = clamp01(b.c0), c1 = clamp01(b.c1);
    const float wg_0 = c0 < 0.5f ? 1.0f - 2.0f * c0 : 0.0f, wg_1 = c1 < 0.5f ? 1.0f - 2.0f * c1 : 0.0f;
    const float wr_0 = c0 > 0.5f ? 2.0f * c0 - 1.0f : 0.0f, wr_1 = c1 > 0.5f ? 2.0f * c1 - 1.0f : 0.0f;
    const float wb_0 = 1.0f - wg_0 - wr_0, wb_1 = 1.0f - wg_1 - wr_1;
    const bool felt_on = wg_0 > 0.0f || wg_1 > 0.0f;
    const bool wood_on = wb_0 > 0.0f || wb_1 > 0.0f;
    const bool steel_on = wr_0 > 0.0f || wr_1 > 0.0f;
    if (felt_on && !felt_on_) { hp_ = hq_; pkf_ = 0.0f; }   // a voice fading in starts clean
    if (wood_on && !wood_on_) { lp1_ = lp2_ = dcb_ = pkw_ = 0.0f; }
    if (steel_on && !steel_on_) {
        for (int j = 0; j < kModes; ++j) ry1_[j] = ry2_[j] = 0.0f;
        pks_ = 0.0f;
    }
    felt_on_ = felt_on; wood_on_ = wood_on; steel_on_ = steel_on;
    // The wood clicks are mixed inverted: the felt voice dips at every impact
    // while a click is positive, so with the same sign the two cancelled each
    // other in the SKIN crossfade (-22 dB at SKIN 0.3 instead of -15 dB).
    float wg = kOutGain * wg_0 * gsp0, wb = -kOutGain * wb_0, wr = kOutGain * wr_0;
    const float dwg = (kOutGain * wg_1 * gsp_ - wg) * inv_n;
    const float dwb = (-kOutGain * wb_1 - wb) * inv_n;
    const float dwr = (kOutGain * wr_1 - wr) * inv_n;
    float hum = kOutGain * kHum * (1.0f - kHumShake * clamp01(b.a0));
    const float dhum = (kOutGain * kHum * (1.0f - kHumShake * A) - hum) * inv_n;

    // ---- state into locals -----------------------------------------------------------
    uint32_t phase = phase_, inc = inc_a, cyc = cycles_, hpos = hpos_;
    bool stuck = stuck_, drop_pending = drop_pending_, drop_now = drop_now_;
    const uint32_t drop_ph = drop_phase_;
    float y = y_, v = v_, h = h_;
    float pend = pend_;
    float hq = hq_, hp = hp_, pkf = pkf_;
    float lp1 = lp1_, lp2 = lp2_, dcb = dcb_, pkw = pkw_;
    float q01 = ry1_[0], q02 = ry2_[0], q11 = ry1_[1], q12 = ry2_[1], q21 = ry1_[2], q22 = ry2_[2];
    float pks = pks_;
    float ox1 = ox1_, ox2 = ox2_, oy1 = oy1_, oy2 = oy2_;
    const float hb0 = hb0_, hb1 = hb1_, ha1 = ha1_, ha2 = ha2_;
    const float ra10 = ra1[0], ra20 = ra2[0], rg0 = rg[0];
    const float ra11 = ra1[1], ra21 = ra2[1], rg1 = rg[1];
    const float ra12 = ra1[2], ra22 = ra2[2], rg2 = rg[2];

    for (unsigned i = 0; i < n; ++i) {
        inc += (uint32_t)dinc;
        const uint32_t p0 = phase;
        phase = p0 + inc;
        const float s = sine_lookup(phase);   // the table
        float xin = pend;                      // impulses arriving in this sample
        pend = 0.0f;
        float cn = 0.0f;                       // polyBLAMP correction for this sample

        // ---- the ball ----
        if (stuck) {
            if (can_detach && (uint32_t)(phase - ph_d) < inc) {
                // the table passed the detach point inside this sample: launch from it
                const float rest = (float)(phase - ph_d) * kRadPerPhase;
                y = gam + (cd - 0.5f * gam * rest) * rest;
                v = cd - gam * rest;
                stuck = false;
                h = y - s;
                if (h < 0.0f) h = 0.0f;
            } else {
                h = 0.0f;
            }
        } else {
            const float y0 = y, v0 = v, h0 = h;
            y = y0 + v0 * dt + g1;
            v = v0 + g2;
            h = y - s;
            if (h < 0.0f) {
                // impact inside this sample: linear guess, then one Newton step on
                // y0 + v0 t - gamma t^2 / 2 - sin(tau0 + t) = 0
                float a = h0 > 0.0f ? h0 / (h0 - h) : 0.0f;
                float t = a * dt;
                float st = sine_lookup(p0 + (uint32_t)(a * (float)inc));
                float ct = sine_lookup(p0 + (uint32_t)(a * (float)inc) + kQuarter);
                const float fz = y0 + (v0 - 0.5f * gam * t) * t - st;
                const float fp = v0 - gam * t - ct;
                if (fp < -1.0e-4f) {
                    const float t2 = t - fz / fp;
                    if (t2 > 0.0f && t2 < dt) {
                        const float d = t2 - t;
                        const float sn = st + (ct - 0.5f * st * d) * d;
                        const float cs = ct - (st + 0.5f * ct * d) * d;
                        st = sn;
                        ct = cs;
                        t = t2;
                        a = t2 * inv_dt;
                    }
                }
                const float vc = v0 - gam * t;
                const float w = vc - ct;   // speed relative to the table (negative: approaching)
                const float rest = dt - t;
                float vn = vc, dsl = 0.0f, I = 0.0f;
                bool rests = false;
                if (w < 0.0f) {
                    I = -w;
                    vn = ct + e * I;
                    dsl = (1.0f + e) * I * dt;   // the gap's slope jump, per sample
                    // judged where the sample ends: a ball that came to rest past the
                    // detach point would wait a whole cycle (or for a block start)
                    rests = e * I < kStickV && s <= gam;
                    const uint32_t pi = p0 + (uint32_t)(a * (float)inc);
                    const double ti = (double)cyc + ((double)p0 + (double)a * (double)inc) * kInv2To32d;
                    const float amp = impact(I, ti, pi);
                    xin += amp * (1.0f - a);   // fractional placement (one sample late, like the felt voice)
                    pend = amp * a;
                }
                if (rests) {
                    stuck = true;
                    y = s;
                    h = 0.0f;
                    dsl = I * dt;   // approach -> rest
                } else {
                    y = st + (vn - 0.5f * gam * rest) * rest;
                    v = vn - gam * rest;
                    h = y - s;
                    if (h < 0.0f) {
                        // still under the table: chattering faster than a sample
                        h = 0.0f;
                        dsl = I * dt;
                        y = s;
                        if (s <= gam) stuck = true;
                        else v = sine_lookup(phase + kQuarter);   // carried along; it leaves next sample
                    }
                }
                // polyBLAMP: the gap's slope jumps by dsl at fraction a of this sample
                const float ab = 1.0f - a;
                hq += dsl * ab * ab * ab * (1.0f / 6.0f);
                cn = dsl * a * a * a * (1.0f / 6.0f);
            }
        }

        // ---- felt: the gap of the previous sample (with its corrections) ----
        float felt = 0.0f;
        if (felt_on) {
            hp += (hq - hp) * k_hp;
            const float gv = hq - hp;
            const float ag = fabsf(gv);
            pkf = ag > pkf ? ag : pkf * rel;
            felt = gv * (kFeltT / (pkf + kFeltF));
        }
        hq = h + cn;

        // ---- a new ball, released as the table passes drop_ph (or joining the
        //      flight of one released at its last passage) ----
        if (drop_pending && (drop_now || (uint32_t)(drop_ph - p0) < inc)) {
            const uint32_t since = phase - drop_ph;   // phase units since the release
            const float rest = (float)since * kRadPerPhase;
            y = sine_lookup(drop_ph) + kDropHeight - 0.5f * gam * rest * rest;
            v = -gam * rest;
            stuck = false;
            const float hn = y - s;
            hp += hn - hq;   // the high-pass absorbs the jump of the gap: no click
            hq = hn;
            h = hn;
            drop_pending = drop_now = false;
            t_last_ = (double)cyc + ((double)p0 + (double)inc - (double)since) * kInv2To32d;
            ivl_ = 1.0f;
        }

        // ---- wood: impulses through two one-poles at min(3 f0, 0.4 fs), DC-blocked ----
        float wood = 0.0f;
        if (wood_on) {
            lp1 += (xin * wnorm - lp1) * k_lp;
            lp2 += (lp1 - lp2) * k_lp;
            dcb += (lp2 - dcb) * k_dc;
            const float bz = lp2 - dcb;
            const float ab = fabsf(bz);
            pkw = ab > pkw ? ab : pkw * rel;
            wood = bz * (kWoodT / (pkw + kWoodF));
        }

        // ---- steel: three modes at f0 x {1, 2.76, 5.40} ----
        float steel = 0.0f;
        if (steel_on) {
            const float m0 = ra10 * q01 + ra20 * q02 + rg0 * xin;
            q02 = q01; q01 = m0;
            const float m1 = ra11 * q11 + ra21 * q12 + rg1 * xin;
            q12 = q11; q11 = m1;
            const float m2 = ra12 * q21 + ra22 * q22 + rg2 * xin;
            q22 = q21; q21 = m2;
            const float ring = m0 + m1 + m2;
            const float ar = fabsf(ring);
            pks = ar > pks ? ar : pks * rel;
            steel = ring * (kSteelT / (pks + kSteelF));
        }

        // ---- picture: the ball's height at every 1/32 of a table cycle ----
        {
            const uint32_t bnew = phase >> 27;
            if (((hpos - 1u) & 31u) != bnew) {
                const float yb = h + s;
                do {
                    hist_[hpos & (kHist - 1)] = yb;
                    ++hpos;
                } while (((hpos - 1u) & 31u) != bnew);
            }
        }
        cyc += phase < p0 ? 1u : 0u;

        hum += dhum; wg += dwg; wb += dwb; wr += dwr;
        // The output's 25 Hz high-pass also removes the DC: the impulses are all
        // positive (the steel modes pass a little of their mean) and the
        // instant-attack normalisers turn asymmetric peaks into a little DC.
        const float o = hum * s + wg * felt + wb * wood + wr * steel;
        const float yo = hb0 * (o + ox2) + hb1 * ox1 - ha1 * oy1 - ha2 * oy2;
        ox2 = ox1; ox1 = o;
        oy2 = oy1; oy1 = yo;
        out[i] = yo;
    }

    // ---- state back, with guards -------------------------------------------------------
    phase_ = phase;
    cycles_ = cyc;
    hpos_ = hpos;
    stuck_ = stuck;
    drop_pending_ = drop_pending;
    drop_now_ = drop_now;
    y_ = y; v_ = v; h_ = h;
    pend_ = pend;
    hq_ = hq; hp_ = hp; pkf_ = pkf;
    lp1_ = lp1; lp2_ = lp2; dcb_ = dcb; pkw_ = pkw;
    ry1_[0] = q01; ry2_[0] = q02; ry1_[1] = q11; ry2_[1] = q12; ry1_[2] = q21; ry2_[2] = q22;
    pks_ = pks;
    ox1_ = ox1; ox2_ = ox2; oy1_ = oy1; oy2_ = oy2;
    // the ball may fly high (thousands of table amplitudes at SHAKE and ELASTIC 1)
    if (!(y_ > -10.0f && y_ < 1.0e6f && v_ > -1.0e4f && v_ < 1.0e4f && h_ > -10.0f && h_ < 1.0e6f &&
          hq_ > -10.0f && hq_ < 1.0e6f && hp_ > -1.0e6f && hp_ < 1.0e6f)) {
        stuck_ = true;
        y_ = v_ = h_ = 0.0f;
        hq_ = hp_ = pkf_ = 0.0f;
    }
    if (!(sane(pend_) && sane(pkf_) && sane(lp1_) && sane(lp2_) && sane(dcb_) && sane(pkw_) && sane(q01) &&
          sane(q02) && sane(q11) && sane(q12) && sane(q21) && sane(q22) && sane(pks_) && sane(ibar_) &&
          sane(ox1_) && sane(ox2_) && sane(oy1_) && sane(oy2_) &&
          sane(ivl_) && sane(gsp_))) {
        clear_voices();
        ibar_ = 1.0f;
        ivl_ = 1.0f;
        gsp_ = 1.0f;
    }
    if (!(t_last_ <= (double)cycles_ + 1.0 && t_last_ > (double)cycles_ - 1.0e7)) t_last_ = (double)cycles_;

    // ---- picture, about 30 times a second ---------------------------------------------
    scope_count_ += n;
    const unsigned period = (unsigned)(fs / 30.0f);
    if (scope_count_ >= period) {
        scope_count_ -= period;
        if (scope_count_ >= period) scope_count_ = 0;
        publish_scope((double)cycles_ + (double)phase_ * kInv2To32d);
    }
}

// Would a ball released at rest kDropHeight above the table as the table
// passed ph0 still be in the air when the table reaches p_end (less than one
// cycle later)?  Checked at most 0.1 rad apart with a margin.
bool BounceEngine::airborne(uint32_t ph0, uint32_t p_end, float gam) const {
    const uint32_t span = p_end - ph0;
    const float T = (float)span * kRadPerPhase;
    const float y0 = sine_lookup(ph0) + kDropHeight;
    const int K = 1 + (int)(T * 10.0f);
    const float inv_k = 1.0f / (float)K;
    for (int k = 1; k <= K; ++k) {
        const float f = (float)k * inv_k;
        const float t = T * f;
        const uint32_t pk = k < K ? ph0 + (uint32_t)((float)span * f) : p_end;   // (float)span may round to 2^32
        if (!(y0 - 0.5f * gam * t * t - sine_lookup(pk) > kAirMargin)) return false;
    }
    return true;
}

// The period of the impact pattern in table cycles (1..16), or 0: the
// smallest m such that each of the last six strong impacts repeats the one m
// impacts before it, a whole number p of cycles earlier (within 0.02 cycles),
// with about the same strength (15 %: at high notes the rebound after the
// main impact wanders by about 6 % from period to period).
int BounceEngine::detect_period(double t_now) const {
    const unsigned avail = imp_n_ < (unsigned)kImpRing ? imp_n_ : (unsigned)kImpRing;
    if (avail < 12) return 0;
    const unsigned last = imp_n_ - 1;
    const double t_last = imp_t_[last & (kImpRing - 1)];
    for (unsigned m = 1; m <= 24 && m + 6 < avail; ++m) {
        int p0 = 0;
        bool ok = true;
        for (unsigned k = 0; k < 6 && ok; ++k) {
            const unsigned i = (last - k) & (kImpRing - 1), j = (last - k - m) & (kImpRing - 1);
            const double d = imp_t_[i] - imp_t_[j];
            const int p = (int)(d + 0.5);
            if (p < 1 || p > 16 || fabs(d - (double)p) > 0.02) ok = false;
            else if (k == 0) p0 = p;
            else if (p != p0) ok = false;
            if (ok && fabsf(imp_i_[i] - imp_i_[j]) > 0.15f * imp_i_[i] + 0.002f) ok = false;
        }
        // a pattern that stopped (the ball came to rest) is no longer shown
        if (ok) return t_now - t_last < 2.0 * (double)p0 + 2.0 ? p0 : 0;
    }
    return 0;
}

void BounceEngine::publish_scope(double t_now) {
    // the window: P whole table cycles from a zero crossing.  With a periodic
    // impact pattern it holds whole periods and ends on a fixed phase of the
    // orbit, so the picture stands still; otherwise it is the last 8 cycles.
    // The detector can flicker at high notes, where the sample grid resolves
    // the end of each chatter sequence differently from period to period: a
    // new verdict (another period, or none) replaces the one shown only after
    // it has held for 15 pictures in a row (0.5 s).
    const int found = detect_period(t_now);
    if (found == shown_p_) {
        cand_n_ = 0;
    } else if (found == cand_p_) {
        if (++cand_n_ >= 15) { shown_p_ = found; cand_n_ = 0; }
    } else {
        cand_p_ = found;
        cand_n_ = 1;
    }
    const int p = shown_p_;
    int P = 8;
    if (p > 0) P = p * ((8 + p - 1) / p);   // p = 3 -> 9, 5 -> 10, 6 -> 12, 7 -> 14, 9..16 -> p
    const uint32_t c_done = hpos_ >> 5;     // complete cycles in the history
    uint32_t c_end = c_done;
    if (p > 0) c_end = c_done - c_done % (uint32_t)p;
    const uint32_t lo = hpos_ > (uint32_t)kHist ? ((hpos_ - (uint32_t)kHist + 31u) & ~31u) : 0u;
    uint32_t e1 = c_end * (uint32_t)kHistPerCycle;
    uint32_t e0 = e1 > (uint32_t)(P * kHistPerCycle) ? e1 - (uint32_t)(P * kHistPerCycle) : 0u;
    if (e0 < lo) e0 = lo;
    if (e1 < e0) e1 = e0;
    const int pn = (int)((e1 - e0) / (uint32_t)kHistPerCycle);   // whole cycles actually shown
    const int pw = pn > 0 ? pn : P;

    // the table surface standing still in the lower part of the pad
    for (int j = 0; j < 256; ++j) sd_.wave[j] = -0.6f + 0.25f * sine_lookup((uint32_t)(j * pw) << 24);
    sd_.nwave = 256;

    // the ball's path over the same cycles, log-compressed above one amplitude
    int np = 0;
    if (pn > 0) {
        for (int j = 0; j < 256; ++j) {
            const float pos = (float)j * (float)pn * 0.125f;   // entries from e0 (32 per cycle, 256 points)
            const uint32_t k = e0 + (uint32_t)pos;
            const float fr = pos - (float)(uint32_t)pos;
            float yv = hist_[k & (kHist - 1)];
            if (k + 1u < hpos_) yv += (hist_[(k + 1u) & (kHist - 1)] - yv) * fr;
            float yd = yv;
            if (yv > 1.0f) yd = 1.0f + 0.6f * 0.69314718f * fast_log2(yv);
            if (!(yd > -1.5f)) yd = -1.5f;   // also NaN
            if (yd > 8.0f) yd = 8.0f;
            sd_.pts[2 * np] = (float)j * (1.0f / 255.0f);
            sd_.pts[2 * np + 1] = clamp01(0.2f + 0.125f * yd);
            ++np;
        }
    }
    sd_.npts = np;
    sd_.joined = true;

    // the Poincare section: impacts since the last picture, each frame
    // normalised to its busiest cell, glowing with x0.92 per picture
    float mx = 0.0f;
    for (int c = 0; c < kGridW * kGridH; ++c) mx = hits_[c] > mx ? hits_[c] : mx;
    const float k = mx > 0.0f ? 0.35f / mx : 0.0f;
    for (int c = 0; c < kGridW * kGridH; ++c) {
        float g = glow_[c] * 0.92f + hits_[c] * k;
        if (!(g < 1.0f)) g = g > 1.0f ? 1.0f : 0.0f;
        glow_[c] = g;
        hits_[c] = 0.0f;
        sd_.grid[c] = g;
    }
    sd_.gw = kGridW;
    sd_.gh = kGridH;
    scope_.publish(sd_);
}

}  // namespace fr

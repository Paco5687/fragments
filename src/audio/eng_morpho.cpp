#include "audio/eng_morpho.h"

#include <math.h>
#include <string.h>

#include "audio/tables.h"

namespace fr {

namespace {

const int N = MorphoEngine::kCells;

inline float clamp01(float v) { return v != v ? 0.0f : (v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v)); }
inline bool differs(float x, float y) { return x < y || x > y; }   // never true for NaN

// FEED path: (position, F, k).  Every anchor was verified alive in the
// designer's prototype; just off the path (lower F, higher k) the organism dies.
const float kPath[5][3] = {
    {0.00f, 0.040f, 0.0625f},   // CELL: one stable pulse
    {0.30f, 0.034f, 0.0580f},   // MITOSIS: 1 -> 2 -> 4 pulses
    {0.55f, 0.026f, 0.0520f},   // HEART: a throbbing lattice
    {0.80f, 0.018f, 0.0500f},   // BREATH: colliding travelling pulses
    {1.00f, 0.022f, 0.0490f},   // FEVER: spatiotemporal chaos
};

void feed_path(float x, float* F, float* k) {
    x = clamp01(x);
    int s = 0;
    while (s < 3 && x > kPath[s + 1][0]) ++s;
    const float t = (x - kPath[s][0]) / (kPath[s + 1][0] - kPath[s][0]);
    *F = kPath[s][1] + (kPath[s + 1][1] - kPath[s][1]) * t;
    *k = kPath[s][2] + (kPath[s + 1][2] - kPath[s][2]) * t;
}

// Gray-Scott, explicit Euler with dt = 2, Du = 0.2, Dv = 0.1 (Du*dt = 0.4 < 0.5).
const float kCu = 0.4f, kCv = 0.2f, kDt = 2.0f;

// Read-table shaping: v*(1 + kSharp*v) narrows the pulses (brighter, less hollow).
const float kSharp = 4.0f;
// Level: rms and peak targets for the read table, and the most gain allowed.
const float kTargetRms = 0.55f, kTargetPeak = 1.25f, kMaxGain = 14.0f;
// Warp depth at WARP = 1 (below 1/(2*pi), so the warped scan stays monotonic).
const float kMaxWarp = 0.155f;

const float kTwoPi = 6.2831853f;
const float kAspect = kPadAspect;        // the TOUCH pad is wider than it is tall (engine.h)

}  // namespace

MorphoEngine::MorphoEngine()
    : rate_(44100.0f), mem_(NULL), cur_(0), phase_(0), m_(0.0f), agc_(1.0f), step_acc_(0.0f), sum_v_(0.0f),
      dc_x_(0.0f), dc_y_(0.0f), dc_xs_(0.0f), dc_ys_(0.0f), need_seed_(true), alive_(false), gate_off_(0),
      cooldown_(0), feed_count_(0), birth_(0), dirty_(true), last_f_eff_(-1.0f), seen_(false), last_inc1_(0),
      last_a1_(0.0f), last_b1_(0.0f), last_c1_(0.0f), pub_acc_(0), pub_count_(0), kymo_head_(0) {
    memset(&scope_data_, 0, sizeof(scope_data_));
    for (int i = 0; i < N; ++i) {
        cos_[i] = cosf(kTwoPi * (float)i / (float)N);
        sin_[i] = -sinf(kTwoPi * (float)i / (float)N);   // = cos_[i + 3N/4]
    }
    memset(kymo_, 0, sizeof(kymo_));
    memset(tmp_, 0, sizeof(tmp_));
    clear_organism();
    memset(r_old_, 0, sizeof(r_old_));
    memset(r_new_, 0, sizeof(r_new_));
    memset(rd_, 0, sizeof(rd_));
}

bool MorphoEngine::init(float rate, unsigned max_frames) {
    (void)max_frames;
    rate_ = rate > 1000.0f ? rate : 44100.0f;
    return true;   // everything lives in members: nothing to allocate
}

void MorphoEngine::clear_organism() {
    for (int b = 0; b < 2; ++b)
        for (int i = 0; i < N; ++i) { u_[b][i] = 1.0f; v_[b][i] = 0.0f; }
    sum_v_ = 0.0f;
    dirty_ = true;
}

// The scan's state, as after reset(): the first block fades the read table
// in from silence, the warp from 0 and the gain from 1.  The organism is not
// touched.
void MorphoEngine::restart_playback() {
    memset(r_old_, 0, sizeof(r_old_));
    memset(r_new_, 0, sizeof(r_new_));
    memset(rd_, 0, sizeof(rd_));
    phase_ = 0;
    m_ = 0.0f;
    agc_ = 1.0f;
    dc_x_ = dc_y_ = dc_xs_ = dc_ys_ = 0.0f;
    dirty_ = true;
    last_f_eff_ = -1.0f;
}

void MorphoEngine::reset(float rate) {
    rate_ = rate > 1000.0f ? rate : 44100.0f;
    clear_organism();
    cur_ = 0;
    restart_playback();
    step_acc_ = 0.0f;
    rng_ = Lcg();
    need_seed_ = true;
    alive_ = false;
    gate_off_ = 0x40000000u;
    cooldown_ = 0;
    feed_count_ = 0;
    birth_ = 0;
    seen_ = false;
    pub_acc_ = 0;
    pub_count_ = 0;
    kymo_head_ = 0;
    memset(kymo_, 0, sizeof(kymo_));
}

// A blob of fresh "life": u = 0.5, v = 0.25 over 2*half_width + 1 cells.
void MorphoEngine::blob(int centre, int half_width) {
    float* u = u_[cur_];
    float* v = v_[cur_];
    for (int d = -half_width; d <= half_width; ++d) {
        const int i = (centre + d) & (N - 1);
        u[i] = 0.5f;
        v[i] = 0.25f;
    }
    dirty_ = true;
}

void MorphoEngine::seed_random(int spots) {
    for (int s = 0; s < spots; ++s) blob((int)(rng_.next() >> 26), 2);
}

// 64 samples of the memory from `back` samples ago on (stride 37, 54 ms in
// all), as magnitudes; returns the loudest.
float MorphoEngine::read_genome(unsigned back, unsigned filled, float* s) const {
    if (back > filled) back = filled;
    const unsigned start = mem_->write - back;
    const float* d = mem_->data;
    const unsigned mask = mem_->mask;
    float mx = 0.0f;
    for (int i = 0; i < N; ++i) {
        float x = fabsf(d[(start + (unsigned)i * 37u) & mask]);
        if (!(x < 1e6f)) x = 0.0f;   // NaN or absurd
        s[i] = x;
        if (x > mx) mx = x;
    }
    return mx;
}

// How long the memory has been silent (|x| <= 1e-3), to within 2048 samples:
// one cache line tested every 2048 samples, newest first, at most 256 tests
// (a full ring that is silent end to end).  The samples are tested as integer
// bit patterns, without a branch: on the Cortex-A8 a float compare that feeds
// a branch stalls the pipeline (see eng_nand.cpp).  NaN, Inf and absurd
// values (|x| >= 1e6) count as silence.
unsigned MorphoEngine::quiet_samples(unsigned filled) const {
    const float* d = mem_->data;
    const unsigned mask = mem_->mask, write = mem_->write;
    const float lo = 1e-3f, hi = 1e6f;
    uint32_t quiet, absurd;
    memcpy(&quiet, &lo, sizeof(quiet));
    memcpy(&absurd, &hi, sizeof(absurd));
    for (unsigned back = 0; back + 16u <= filled; back += 2048u) {
        const unsigned start = write - back - 16u;
        __builtin_prefetch(d + ((start - 4u * 2048u) & mask));
        unsigned loud = 0;
        for (unsigned k = 0; k < 16u; ++k) {
            uint32_t u;
            memcpy(&u, d + ((start + k) & mask), sizeof(u));
            u &= 0x7FFFFFFFu;
            loud |= (unsigned)(u > quiet) & (unsigned)(u < absurd);
        }
        if (loud) return back;
    }
    return filled;
}

// The genome: 64 samples of what the instrument played four seconds ago
// (stride 37 samples, 54 ms in all).  Every local peak of |x| above 0.6 of the
// loudest becomes a small nucleus.  Silent memory: one blob placed by the note.
// After a pause with the effects on, the synth keeps writing silence into the memory for 1.6 s
// (8 s after a page-2 or page-3 effect) before it sleeps, where it stops writing: if
// the window four seconds back is silent, the four seconds are counted from
// where the sound stopped, so a pause reads the same awake as asleep.
void MorphoEngine::seed_from_memory(float pitch) {
    clear_organism();
    float s[N];
    float mx = 0.0f;
    const unsigned span = (unsigned)(N - 1) * 37u + 1u;
    if (mem_ && mem_->data && mem_->filled > span) {
        const unsigned size = mem_->mask + 1u;
        const unsigned filled = mem_->filled < size ? mem_->filled : size;
        const unsigned four = (unsigned)(4.0f * rate_);
        mx = read_genome(four, filled, s);
        if (!(mx > 1e-3f)) {
            const unsigned quiet = quiet_samples(filled);
            if (quiet > 0 && quiet < filled) mx = read_genome(quiet + four, filled, s);
        }
    }
    if (mx > 1e-3f) {
        // Nuclei must be spaced: a ring seeded everywhere collapses at once
        // (found in the lab with a saw phrase in memory), so at most five
        // nuclei, at least 11 cells apart, three cells each.
        const float thr = 0.6f * mx;
        int first = -100, last = -100, count = 0;
        for (int i = 0; i < N && count < 5; ++i) {
            const float l = s[(i + N - 1) & (N - 1)], r = s[(i + 1) & (N - 1)];
            if (!(s[i] > thr && s[i] >= l && s[i] >= r)) continue;
            if (i - last < 11 || (count > 0 && first + N - i < 11)) continue;
            blob(i, 1);
            if (count == 0) first = i;
            last = i;
            ++count;
        }
    } else {
        const int p = (int)floorf(pitch + 0.5f);
        blob((7 * p) & (N - 1), 2);
    }
    need_seed_ = false;
    alive_ = true;
    birth_ = (unsigned)(0.35f * rate_);
}

// count Gray-Scott steps over the whole ring.  Neighbours wrap: cells 0 and 63
// are peeled out of the loop.
void MorphoEngine::steps(int count, float F, float k) {
    const float cF = F * kDt, cK = (F + k) * kDt;
    const float au = 1.0f - 2.0f * kCu - cF;   // u's own weight
    const float av = 1.0f - 2.0f * kCv - cK;
    for (int s = 0; s < count; ++s) {
        const float* __restrict__ u = u_[cur_];
        const float* __restrict__ v = v_[cur_];
        float* __restrict__ nu = u_[cur_ ^ 1];
        float* __restrict__ nv = v_[cur_ ^ 1];
        {
            const float ui = u[0], vi = v[0], q = kDt * ui * vi * vi;
            nu[0] = au * ui + kCu * (u[N - 1] + u[1]) + cF - q;
            nv[0] = av * vi + kCv * (v[N - 1] + v[1]) + q;
        }
        for (int i = 1; i < N - 1; ++i) {
            const float ui = u[i], vi = v[i], q = kDt * ui * vi * vi;
            nu[i] = au * ui + kCu * (u[i - 1] + u[i + 1]) + cF - q;
            nv[i] = av * vi + kCv * (v[i - 1] + v[i + 1]) + q;
        }
        {
            const float ui = u[N - 1], vi = v[N - 1], q = kDt * ui * vi * vi;
            nu[N - 1] = au * ui + kCu * (u[N - 2] + u[0]) + cF - q;
            nv[N - 1] = av * vi + kCv * (v[N - 2] + v[0]) + q;
        }
        cur_ ^= 1;
    }
    if (count > 0) dirty_ = true;
}

// Builds r_new_ from the organism, band-limited for the effective scan rate,
// and moves the previous one to r_old_.  Returns nothing; sets rd_.
void MorphoEngine::build_table(float f_eff) {
    memcpy(r_old_, r_new_, sizeof(r_old_));
    if (!dirty_ && f_eff == last_f_eff_) {
        // nothing changed (a frozen creature at a steady pitch): reuse the table
        memset(rd_, 0, sizeof(rd_));
        return;
    }
    dirty_ = false;
    last_f_eff_ = f_eff;
    const float* v = v_[cur_];
    float* r = r_new_;
    float sum = 0.0f;
    for (int i = 0; i < N; ++i) {
        const float x = v[i] * (1.0f + kSharp * v[i]);
        r[i] = x;
        sum += x;
    }
    const float mean = sum * (1.0f / (float)N);
    for (int i = 0; i < N; ++i) r[i] -= mean;

    // [1 2 1]/4 circular blur passes, by effective scan rate
    const int passes = f_eff < 300.0f ? 0 : (f_eff < 600.0f ? 1 : (f_eff < 1200.0f ? 2 : 3));
    for (int p = 0; p < passes; ++p) {
        float prev = r[N - 1];
        const float first = r[0];
        for (int i = 0; i < N - 1; ++i) {
            const float c = r[i];
            r[i] = 0.25f * (prev + r[i + 1]) + 0.5f * c;
            prev = c;
        }
        r[N - 1] = 0.25f * (prev + first) + 0.5f * r[N - 1];
    }
    // Top of the range: the 64-entry table is truncated to the harmonics that
    // the scan can carry (a short DFT, with a one-harmonic taper so glides do
    // not switch harmonics on and off).  The lab showed that the spec's 32- and
    // 16-cell mip copies alias by themselves: their linear-interpolation images
    // sit just above the content (-27 dB at D7); 64 knots keep them far away.
    if (f_eff > 17000.0f / 20.0f) {
        const float hc = 17000.0f / f_eff;   // highest harmonic that stays below 17 kHz
        int H = (int)hc;   // h = (int)hc is the tapered top harmonic (weight frac(hc))
        if (H < 1) H = 1;
        if (H > 20) H = 20;
        float a[20], s[20];
        for (int h = 1; h <= H; ++h) {
            float w = hc - (float)h;
            w = w > 1.0f ? 1.0f : (w < 0.0f ? 0.0f : w);
            if (h == 1 && w < 0.5f) w = 0.5f;     // the fundamental always sounds
            float re = 0.0f, im = 0.0f;
            int idx = 0;
            for (int i = 0; i < N; ++i) {
                re += r[i] * cos_[idx];
                im += r[i] * sin_[idx];
                idx = (idx + h) & (N - 1);
            }
            a[h - 1] = re * w * (2.0f / (float)N);
            s[h - 1] = im * w * (2.0f / (float)N);
        }
        for (int i = 0; i < N; ++i) {
            float y = 0.0f;
            int idx = 0;
            for (int h = 0; h < H; ++h) {
                idx = (idx + i) & (N - 1);       // (h + 1) * i
                y += a[h] * cos_[idx] + s[h] * sin_[idx];
            }
            tmp_[i] = y;
        }
        memcpy(r, tmp_, sizeof(float) * N);
    }
    r[N] = r[0];
    for (int i = 0; i <= N; ++i) rd_[i] = r_new_[i] - r_old_[i];
}

void MorphoEngine::render(float* out, float* side, unsigned n, const EngineBlock& b) {
    if (n == 0) return;
    const float inv_n = 1.0f / (float)n;
    const float feed = clamp01(b.a1), growth = clamp01(b.b1), warp = clamp01(b.c1);

    // A silent voice the synth has re-aimed: it snaps pitch and macros to
    // their targets only while its envelope is below 1e-4 (-80 dB), so a
    // block's start values differ from the last block's end values then and
    // only then, but it calls reset() only on a wake from sleep (with the
    // effects on, 1.6 s or 8 s after the sound stopped).  The scan restarts
    // as after a sleep instead of carrying the last note's gain, warp and
    // read table into the next one.  The creature itself lives on (a frozen
    // one is kept while the synth is awake; a note after a pause still grows
    // a new one).  (NaN never counts as a change.)
    if (seen_ && (b.inc0 != last_inc1_ || differs(b.a0, last_a1_) || differs(b.b0, last_b1_) ||
                  differs(b.c0, last_c1_)))
        restart_playback();
    seen_ = true;
    last_inc1_ = b.inc1;
    last_a1_ = b.a1;
    last_b1_ = b.b1;
    last_c1_ = b.c1;

    // ---- notes: birth from memory, or new cells fed in ----
    const bool fresh_gap = gate_off_ > (unsigned)(0.25f * rate_);
    if (need_seed_ && (b.trigger || b.gate)) {
        seed_from_memory(b.pitch1);
    } else if (b.trigger) {
        if (fresh_gap && growth > 0.05f) {
            // a note after a pause grows a new creature; at GROWTH 0 a note
            // neither replaces nor feeds it (frozen means exactly as it is)
            seed_from_memory(b.pitch1);
        } else if (growth > 0.05f && cooldown_ <= 0 && sum_v_ * (1.0f / (float)N) < 0.21f) {
            const int note = (int)floorf(b.pitch1 + 0.5f);
            blob((7 * note + 13 * (int)feed_count_) & (N - 1), 2);
            ++feed_count_;
            cooldown_ = (int)(0.15f * rate_);
        }
    }
    if (b.gate) gate_off_ = 0;
    else if (gate_off_ < 0x40000000u) gate_off_ += n;
    if (cooldown_ > 0) cooldown_ -= (int)n;

    // ---- life ----
    float F, k;
    feed_path(feed, &F, &k);
    if (alive_) {
        float rate_steps = 6.0f * growth * growth;          // steps per 256 samples
        if (birth_ > 0) {
            if (rate_steps < 4.0f) rate_steps = 4.0f;          // every creature is born quickly
            birth_ = birth_ > n ? birth_ - n : 0;
        }
        step_acc_ += rate_steps * (float)n * (1.0f / 256.0f);
        int count = (int)step_acc_;
        if (count > 8) { count = 8; step_acc_ = 0.0f; }
        step_acc_ -= (float)count;
        if (count > 0) steps(count, F, k);

        // health: NaN or blow-up re-initialises, extinction re-inoculates
        const float* u = u_[cur_];
        const float* v = v_[cur_];
        float sv = 0.0f, su = 0.0f;
        for (int i = 0; i < N; ++i) { sv += v[i]; su += u[i]; }
        if (!(sv == sv) || !(su == su) || sv > 40.0f || su > 200.0f || su < -40.0f) {
            clear_organism();
            seed_random(2);
            birth_ = (unsigned)(0.35f * rate_);   // never hold raw seed blobs
        } else if (sv < 0.003f * (float)N) {
            seed_random(2);   // extinct: deterministic rebirth (a gasp)
            birth_ = (unsigned)(0.35f * rate_);
        }
        sv = 0.0f;
        for (int i = 0; i < N; ++i) sv += v_[cur_][i];
        sum_v_ = sv;
    }

    // ---- the read table and its level ----
    const float m_end = kMaxWarp * warp;
    const float f0 = (float)b.inc1 * (rate_ / 4294967296.0f);
    build_table(f0 * (1.0f + kTwoPi * m_end));
    float s2 = 0.0f, pk = 0.0f;
    for (int i = 0; i < N; ++i) {
        const float x = r_new_[i];
        s2 += x * x;
        const float a = fabsf(x);
        if (a > pk) pk = a;
    }
    const float sd = sqrtf(s2 * (1.0f / (float)N));
    float target = kMaxGain;
    if (sd > 1e-9f && kTargetRms / sd < target) target = kTargetRms / sd;
    if (pk > 1e-9f && kTargetPeak / pk < target) target = kTargetPeak / pk;
    float agc_end;
    if (target < agc_) {
        agc_end = target;                                     // fast attack (ramped across the block)
    } else {
        float kk = (float)n / (0.06f * rate_);
        if (kk > 1.0f) kk = 1.0f;
        agc_end = agc_ + (target - agc_) * kk;
    }
    if (!(agc_end == agc_end)) agc_end = 1.0f;

    // ---- scan ----
    uint32_t inc = b.inc0;
    const int32_t dinc = (int32_t)(b.inc1 - b.inc0) / (int32_t)n;
    uint32_t phase = phase_;
    float m = m_, g = agc_, xf = 0.0f;
    const float dm = (m_end - m_) * inv_n, dg = (agc_end - agc_) * inv_n;
    const float R = 1.0f - kTwoPi * 8.0f / rate_;            // DC blockers at about 8 Hz
    float dcx = dc_x_, dcy = dc_y_, dcxs = dc_xs_, dcys = dc_ys_;
    const float* ro = r_old_;
    const float* rd = rd_;
    for (unsigned i = 0; i < n; ++i) {
        inc += (uint32_t)dinc;
        phase += inc;
        m += dm;
        g += dg;
        xf += inv_n;
        const float phi = (float)(phase >> 8) * (1.0f / 16777216.0f);
        const float pos = (phi + m * sine_lookup(phase)) * (float)N;
        int ip = (int)pos;
        const float fr = pos - (float)ip;
        ip &= N - 1;
        const float o0 = ro[ip], d0 = rd[ip];
        const float y = o0 + fr * (ro[ip + 1] - o0) + xf * (d0 + fr * (rd[ip + 1] - d0));
        // side: the ring seen a quarter turn ahead minus a quarter turn
        // behind.  Any lattice whose period divides 32 cells cancels exactly;
        // broken symmetry gives width that is uncorrelated with the mid.
        const int jp = (ip + N / 4) & (N - 1), kp = (ip + 3 * N / 4) & (N - 1);
        const float o1 = ro[jp], d1 = rd[jp];
        const float o2 = ro[kp], d2 = rd[kp];
        const float ya = o1 + fr * (ro[jp + 1] - o1) + xf * (d1 + fr * (rd[jp + 1] - d1));
        const float yb = o2 + fr * (ro[kp + 1] - o2) + xf * (d2 + fr * (rd[kp + 1] - d2));
        const float x = y * g;
        const float xs = 0.5f * (ya - yb) * g;
        dcy = x - dcx + R * dcy;
        dcx = x;
        dcys = xs - dcxs + R * dcys;
        dcxs = xs;
        out[i] = dcy;
        side[i] = dcys;
    }
    if (!(dcy == dcy) || !(dcys == dcys) || fabsf(dcy) > 1e3f || fabsf(dcys) > 1e3f) dcx = dcy = dcxs = dcys = 0.0f;
    phase_ = phase;
    m_ = m_end;
    agc_ = agc_end;
    dc_x_ = dcx; dc_y_ = dcy; dc_xs_ = dcxs; dc_ys_ = dcys;

    // ---- picture, about 30 times a second ----
    pub_acc_ += n;
    if (pub_acc_ >= (unsigned)(rate_ / 30.0f)) {
        pub_acc_ = 0;
        publish_scope(m_end);
    }
}

void MorphoEngine::publish_scope(float warp_m) {
    const float* v = v_[cur_];
    ScopeData& d = scope_data_;

    // kymograph: one row every 4 publishes (about 0.13 s), newest on top
    if ((pub_count_++ & 3) == 0) {
        kymo_head_ = (kymo_head_ + kKymoH - 1) % kKymoH;
        float* row = kymo_[kymo_head_];
        for (int x = 0; x < kKymoW; ++x) {
            const float c = (v[2 * x] + v[2 * x + 1]) * 0.5f * 2.4f;
            row[x] = clamp01(c);
        }
    }
    d.gw = kKymoW;
    d.gh = kKymoH;
    for (int y = 0; y < kKymoH; ++y)
        memcpy(&d.grid[y * kKymoW], kymo_[(kymo_head_ + y) % kKymoH], sizeof(float) * kKymoW);

    // the ring as a cell membrane
    d.npts = 129;
    d.joined = true;
    for (int p = 0; p <= 128; ++p) {
        const int c = (p >> 1) & (N - 1), c2 = (c + 1) & (N - 1);
        const float val = (p & 1) ? 0.5f * (v[c] + v[c2]) : v[c];
        float rad = 0.16f + 0.55f * clamp01(val);
        if (rad > 0.47f) rad = 0.47f;
        const uint32_t ph = (uint32_t)p << 25;
        d.pts[2 * p] = 0.5f + rad * kAspect * sine_lookup(ph + 0x40000000u);
        d.pts[2 * p + 1] = 0.5f + rad * sine_lookup(ph);
    }

    // the waveform: the body unrolled, or (WARP above half) the warped read
    const float mw = warp_m > 0.5f * kMaxWarp ? warp_m : 0.0f;
    d.nwave = 256;
    for (int i = 0; i < 256; ++i) {
        const uint32_t ph = (uint32_t)i << 24;
        const float phi = (float)i * (1.0f / 256.0f);
        const float pos = (phi + mw * sine_lookup(ph)) * (float)N;
        int ip = (int)pos;
        const float fr = pos - (float)ip;
        ip &= N - 1;
        float y = (r_new_[ip] + fr * (r_new_[ip + 1] - r_new_[ip])) * agc_ * 0.75f;
        if (!(y == y)) y = 0.0f;
        d.wave[i] = y > 1.0f ? 1.0f : (y < -1.0f ? -1.0f : y);
    }
    scope_.publish(d);
}

}  // namespace fr

#include "audio/eng_bitrot.h"

#include <math.h>
#include <string.h>

#if defined(__ARM_NEON__) || defined(__ARM_NEON)
#include <arm_neon.h>
#define BITROT_NEON 1
#endif

namespace fr {

namespace {

const float kInv2To32 = 1.0f / 4294967296.0f;

// ---- the flash ----------------------------------------------------------------
// Gray-coded MLC levels: L0 = 11 (erased), L1 = 10, L2 = 00, L3 = 01.
const uint8_t kBitsToLevel[4] = {2, 3, 1, 0};
const float kProgramSigma = 0.07f;   // programming spread around a level's centre
const float kFloor = -0.6f;          // the lowest a cell's charge can leak to
const float kLeakOffset = 0.6f;      // leakage ~ (v + 0.6): proportional to the stored charge
const float kDisturbTop = 1.2f;      // read disturb lifts the cells below this
// ROT: the physics runs at lambda = kLamTop * 10^(-kLamDecades * (1 - ROT))
// seconds of flash time per second, frozen below kRotOff.
const float kLamTop = 1.5f, kLamDecades = 3.5f, kRotOff = 0.02f;
const float kDisturb = 0.25f;        // read disturb rate at 440 Hz (proportional to the pitch)
const float kLeak = 0.35f;           // retention leakage rate (times each cell's leakiness)
const float kWearWrites = 4000.0f, kWearMax = 1.5f;   // leakage x (1 + min(1.5, writes / 4000))
// Random telegraph noise: each flickering cell flips sign 5.2 times a second
// (the prototype's 3 % per 256-sample block, made independent of block size).
const float kRtnRate = 0.03f * 44100.0f / 256.0f;
// ECC and the scrubber
const int kEccT = 10;                // correctable bit errors per page
const float kScrubOff = 0.03f, kFormatAt = 0.97f;
const float kScrubSlow = 4.0f;       // seconds between passes at SCRUB 0.03 ...
const float kScrubSpan = 64.0f;      // ... and 64 times more often (62 ms) at 0.97
// A block found uncorrectable is retired (remapped to the next spare) when it
// is dead: its page is flat (the design's test), it has lost its charge, or
// it is worn out.  With the randomizer an erased page decodes to the inverse
// of the write's PRBS, which is noise, not silence, so the flatness test
// alone never fires: an erased page is recognised by its raw (still
// randomized) bits being nearly all 1, as the kernel's NAND layer does.
const float kDeadRms = 0.08f;
const int kErasedZeros = 32;         // raw zero bits (of 256) at or below which a page reads erased
const float kEndurance = 3000.0f;    // writes an MLC block survives

// ---- the voice ----------------------------------------------------------------
const float kTargetRms = 0.5f, kPeakCap = 1.4f, kMaxGain = 4.0f;
// The coarsest levels average a quarter or a half of the cycle per step.  A
// half-cycle average nearly cancels a cosine-phase fundamental (the organ
// and triangle pages fell 8-10 dB at 4 x make-up), so levels 3 and 4 may make
// up to 16 x; the peak cap still bounds them.
const float kMaxGainTop = 16.0f;
const float kMorph = 0.003f;         // the played wave follows the page with this time constant
const float kReadSpan = 0.65f;       // READ moves the references -0.65 .. +0.65 levels
const int kMaxMip = 4;               // down to 2 steps per cycle (above 5.5 kHz)
// A table level holds at most half a step per sample.  Going up a level
// (fewer steps) happens exactly at that limit; coming back waits until the
// finer level is 6 % below it, so vibrato on a boundary does not flicker.
const uint64_t kMipLimit = 0x80000000ull;   // steps * inc <= 2^31
const uint64_t kMipBack = 2018634629ull;    // 0.94 * 2^31
const float kFlashTime = 0.12f;      // the erase flash fades with this time constant
const float kGridOne = 0.3f, kGridZero = 0.06f;   // a right 1 and a right 0 in the bit grid (a wrong bit is 1)

// The eight spare factory pages (inspired by PICO-8's waveforms): signed
// 8-bit samples, one cycle each.  A dead block is remapped to the next one,
// and FORMAT restores the current one.
const int8_t kFactory[8][32] = {
    // triangle
    {-127, -111, -95, -79, -64, -48, -32, -16, 0, 16, 32, 48, 64, 79, 95, 111,
     127, 111, 95, 79, 64, 48, 32, 16, 0, -16, -32, -48, -64, -79, -95, -111},
    // tilted saw
    {-127, -118, -109, -100, -91, -82, -73, -64, -54, -45, -36, -27, -18, -9, 0, 9,
     18, 27, 36, 45, 54, 64, 73, 82, 91, 100, 109, 118, 127, 64, 0, -64},
    // saw
    {-127, -119, -111, -103, -95, -87, -79, -71, -64, -56, -48, -40, -32, -24, -16, -8,
     0, 8, 16, 24, 32, 40, 48, 56, 64, 71, 79, 87, 95, 103, 111, 119},
    // square
    {102, 102, 102, 102, 102, 102, 102, 102, 102, 102, 102, 102, 102, 102, 102, 102,
     -102, -102, -102, -102, -102, -102, -102, -102, -102, -102, -102, -102, -102, -102, -102, -102},
    // 25 % pulse
    {102, 102, 102, 102, 102, 102, 102, 102, -102, -102, -102, -102, -102, -102, -102, -102,
     -102, -102, -102, -102, -102, -102, -102, -102, -102, -102, -102, -102, -102, -102, -102, -102},
    // organ: triangle plus the octave triangle
    {-127, -104, -81, -58, -35, -12, 11, 34, 57, 52, 46, 40, 35, 29, 24, 18,
     13, 18, 24, 29, 35, 40, 46, 52, 57, 34, 11, -12, -35, -58, -81, -104},
    // phaser: sine plus saw
    {-51, -33, -15, 1, 16, 28, 39, 46, 51, 53, 51, 47, 41, 33, 23, 12,
     0, -12, -23, -33, -41, -47, -51, -53, -51, -46, -39, -28, -16, -1, 15, 33},
    // periodic noise from a 7-bit LFSR
    {-2, -59, -88, -102, -109, -113, 0, -57, -86, -100, -107, -111, 2, 57, -29, -71,
     -93, -104, 5, -55, 29, -43, -79, -96, 9, 61, 88, 100, -7, -61, 27, -45},
};
const int kFirstSpare = 5;           // a fresh chip starts on the organ page

// NaN maps to 0 (every comparison with NaN is false).
inline float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }
inline bool sane(float x) { return x > -1.0e4f && x < 1.0e4f; }   // false for NaN too

inline int popcount8(unsigned x) {
    x = x - ((x >> 1) & 0x55u);
    x = (x & 0x33u) + ((x >> 2) & 0x33u);
    return (int)((x + (x >> 4)) & 0x0Fu);
}

// About N(0, 1): the sum of four uniforms, as in the prototype (same draws).
inline float gauss(Lcg& r) {
    const uint32_t s = (r.next() >> 2) + (r.next() >> 2) + (r.next() >> 2) + (r.next() >> 2);
    return ((float)s * (1.0f / 1073741824.0f) - 2.0f) * 1.732f;
}

// Remove the mean of t[0..n) and scale it to the target RMS (at most
// max_gain, peak at most kPeakCap).  A flat table stays silent.
void normalise(float* t, int n, float max_gain) {
    float mean = 0.0f;
    for (int j = 0; j < n; ++j) mean += t[j];
    mean /= (float)n;
    float e = 0.0f, pk = 0.0f;
    for (int j = 0; j < n; ++j) {
        const float d = t[j] - mean;
        t[j] = d;
        e += d * d;
        const float a = fabsf(d);
        if (a > pk) pk = a;
    }
    const float rms = sqrtf(e / (float)n);
    float g = max_gain;
    if (rms * g > kTargetRms) g = kTargetRms / rms;
    if (pk * g > kPeakCap) g = kPeakCap / pk;
    for (int j = 0; j < n; ++j) t[j] *= g;
}

// AC RMS of a page as signed samples (full scale 1).
float page_rms(const uint8_t* p) {
    float m = 0.0f;
    for (int k = 0; k < 32; ++k) m += (float)(int8_t)p[k];
    m *= 1.0f / 32.0f;
    float e = 0.0f;
    for (int k = 0; k < 32; ++k) {
        const float d = (float)(int8_t)p[k] - m;
        e += d * d;
    }
    return sqrtf(e * (1.0f / 32.0f)) * (1.0f / 128.0f);
}

// Copy a table of steps (32 >> from) to the finer level `to` (each value
// repeated), with guards: a coarser table played at a finer level is the
// same staircase.
void expand(const float* src, int from, int to, float* dst) {
    const int steps = 32 >> to, sh = from - to;
    for (int j = 0; j < steps; ++j) dst[1 + j] = src[1 + (j >> sh)];
    dst[0] = dst[steps];
    dst[steps + 1] = dst[1];
}

// The polyBLEP-corrected zero-order hold: one table step per (32 >> level)
// of the cycle, the table crossfading from tp to tp + dd across the block.
// tp and dd point at step 0 and have a guard at -1 and at steps.  Every test
// in the loop is an integer compare.  Above half a step per sample (a block
// that changes to a coarser level is played at the finer one, and the top
// level near the highest notes) the two residual windows overlap: both
// corrections are added.
void zoh_blep(float* out, unsigned n, const float* tp, const float* dd, int shift,
              uint32_t* phase_io, uint32_t inc0, uint32_t inc1) {
    const uint32_t step_len = 1u << shift;
    const uint32_t pmask = step_len - 1u;
    const uint32_t imax = inc0 > inc1 ? inc0 : inc1;
    // 1/inc of the faster end keeps the BLEP's t inside its window during a glide
    const float inv_inc = 1.0f / (float)imax;
    const int32_t dinc = (int32_t)(inc1 - inc0) / (int32_t)n;
    const float dx = 1.0f / (float)n;
    uint32_t phase = *phase_io, inc = inc0;
    float x = 0.0f;
    for (unsigned i = 0; i < n; ++i) {
        inc += (uint32_t)dinc;
        phase += inc;
        x += dx;
        const int idx = (int)(phase >> shift);
        const uint32_t pos = phase & pmask;
        const float cur = tp[idx] + dd[idx] * x;
        float y = cur;
        if (pos < inc) {                       // a step happened during this sample
            const float prv = tp[idx - 1] + dd[idx - 1] * x;
            const float u = 1.0f - (float)pos * inv_inc;
            y = cur - 0.5f * (cur - prv) * u * u;
        }
        if (pmask - pos < inc) {               // a step arrives before the next sample
            const float nxt = tp[idx + 1] + dd[idx + 1] * x;
            const float u = 1.0f - (float)(step_len - pos) * inv_inc;
            y += 0.5f * (nxt - cur) * u * u;
        }
        out[i] = y;
    }
    *phase_io = phase;
}

}  // namespace

BitrotEngine::BitrotEngine()
    : rate_(44100.0f), nrtn_(0), seed_(0), spare_(kFirstSpare), wear_(0.0f), scrub_t_(0.0f),
      formatting_(false), writes_(0), fixes_(0), mutations_(0), remaps_(0), formats_(0), phase_(0),
      last_mip_(0), mip_(0), prev_inc1_(0), snap_(true), flash_(0.0f), scope_acc_(0) {
    memset(page_, 0, sizeof(page_));
    memset(prbs_, 0, sizeof(prbs_));
    memset(sm_, 0, sizeof(sm_));
    memset(last_, 0, sizeof(last_));
    memset(rtn_cell_, 0, sizeof(rtn_cell_));
    memset(&sd_, 0, sizeof(sd_));
    // The page's personality, from a fixed seed (the same chip every time):
    // each cell's leakiness, and which cells flicker, how much and which way.
    rng_.state = 0xC0FFEEu;
    for (int i = 0; i < kCells; ++i) leak_[i] = expf(0.8f * gauss(rng_));
    float amp[kCells];
    for (int i = 0; i < kCells; ++i) {
        amp[i] = 0.0f;
        if (rng_.next() < 429496730u) amp[i] = 0.06f + 0.14f * (float)rng_.next() * kInv2To32;   // 10 %
    }
    for (int i = 0; i < kCells; ++i) {
        const bool up = rng_.next() < 0x80000000u;
        rtn_[i] = up ? amp[i] : -amp[i];
        if (amp[i] > 0.0f && nrtn_ < kMaxRtn) rtn_cell_[nrtn_++] = (uint8_t)i;
    }
    for (int k = 0; k < kBytes; ++k) golden_[k] = (uint8_t)kFactory[spare_][k];
    for (int i = 0; i < kCells; ++i) v_[i] = 0.0f;
    program(golden_);
}

bool BitrotEngine::init(float rate, unsigned max_frames) {
    (void)max_frames;
    reset(rate);
    return true;
}

// The page, the scrub clock, the wear and the flicker are the chip's own
// state and survive; only the playback starts afresh.
void BitrotEngine::reset(float rate) {
    rate_ = rate > 1000.0f ? rate : 44100.0f;
    phase_ = 0;
    snap_ = true;
    flash_ = 0.0f;
    scope_acc_ = 0;
}

// ---------------------------------------------------------------------------
// The flash
// ---------------------------------------------------------------------------

// A fresh write: a new randomizer sequence, then every cell programmed to its
// level with a little spread.
void BitrotEngine::program(const uint8_t* data) {
    ++seed_;
    uint32_t x = seed_ * 2654435761u + 0x9E3779B9u;
    if (x == 0) x = 1;
    for (int k = 0; k < kBytes; ++k) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        prbs_[k] = (uint8_t)(x & 0xFFu);
    }
    for (int k = 0; k < kBytes; ++k) {
        const unsigned byte = (unsigned)(data[k] ^ prbs_[k]);
        for (int c = 0; c < 4; ++c) {
            const unsigned bits = (byte >> (6 - 2 * c)) & 3u;
            v_[4 * k + c] = (float)kBitsToLevel[bits] + kProgramSigma * gauss(rng_);
        }
    }
    wear_ += 1.0f;
    ++writes_;
}

// Read the page with the three reference voltages at 0.5, 1.5 and 2.5 levels
// plus delta.  level = floor(v + rtn - delta + 0.5), computed as
// (int)(v + rtn - delta + 1.5) - 1 so that the argument stays positive and
// truncation is floor.  Four cells make a byte (bits 7-6 first); the levels
// are Gray-decoded and the randomizer is taken off.
void BitrotEngine::read_page(float delta, uint8_t* out) const {
    const float bias = 1.5f - delta;
    int32_t code[kBytes];   // the four levels of each byte, packed 2 bits each
#ifdef BITROT_NEON
    static const int32_t kShift[4] = {6, 4, 2, 0};
    const int32x4_t sh = vld1q_s32(kShift);
    const float32x4_t vb = vdupq_n_f32(bias), lo = vdupq_n_f32(0.0f), hi = vdupq_n_f32(4.0f);
    const int32x4_t one = vdupq_n_s32(1), zero = vdupq_n_s32(0);
    for (int k = 0; k < kBytes; ++k) {
        float32x4_t x = vaddq_f32(vaddq_f32(vld1q_f32(v_ + 4 * k), vld1q_f32(rtn_ + 4 * k)), vb);
        x = vminq_f32(vmaxq_f32(x, lo), hi);
        int32x4_t lvl = vmaxq_s32(vsubq_s32(vcvtq_s32_f32(x), one), zero);   // 0..3
        lvl = vshlq_s32(lvl, sh);
        int32x2_t s = vadd_s32(vget_low_s32(lvl), vget_high_s32(lvl));
        s = vpadd_s32(s, s);
        vst1_lane_s32(code + k, s, 0);
    }
#else
    for (int k = 0; k < kBytes; ++k) {
        int32_t p = 0;
        for (int c = 0; c < 4; ++c) {
            float x = v_[4 * k + c] + rtn_[4 * k + c] + bias;
            x = x > 0.0f ? (x < 4.0f ? x : 4.0f) : 0.0f;
            int lvl = (int)x - 1;
            if (lvl < 0) lvl = 0;
            p = (p << 2) | lvl;
        }
        code[k] = p;
    }
#endif
    for (int k = 0; k < kBytes; ++k) {
        // per 2-bit field: Gray g = L ^ (L >> 1), and the stored bits are 3 - g
        const unsigned p = (unsigned)code[k];
        const unsigned raw = (p ^ ((p >> 1) & 0x55u)) ^ 0xFFu;
        out[k] = (uint8_t)(raw ^ prbs_[k]);
    }
}

// Retention leakage (towards erased, proportional to the stored charge and
// to each cell's leakiness, faster as the block wears) and read disturb
// (lifts the low cells, proportional to how often the page is read: the
// pitch).  dt seconds of playing are lambda * dt seconds of flash time.
void BitrotEngine::age(float rot, float f0, float dt) {
    const float lambda = kLamTop * powf(10.0f, -kLamDecades * (1.0f - rot));
    float wf = wear_ / kWearWrites;
    if (wf > kWearMax) wf = kWearMax;
    const float h = lambda * dt;
    const float up = kDisturb * (f0 * (1.0f / 440.0f)) * h;
    const float dn = kLeak * (1.0f + wf) * h;
    float sum;
#ifdef BITROT_NEON
    const float32x4_t vup = vdupq_n_f32(up), vdn = vdupq_n_f32(dn);
    const float32x4_t top = vdupq_n_f32(kDisturbTop), off = vdupq_n_f32(kLeakOffset);
    const float32x4_t flo = vdupq_n_f32(kFloor), zero = vdupq_n_f32(0.0f);
    float32x4_t acc = zero;
    for (int i = 0; i < kCells; i += 4) {
        float32x4_t v = vld1q_f32(v_ + i);
        const float32x4_t lk = vld1q_f32(leak_ + i);
        const float32x4_t lift = vmulq_f32(vup, vmaxq_f32(vsubq_f32(top, v), zero));
        const float32x4_t drain = vmulq_f32(vmulq_f32(vdn, lk), vaddq_f32(v, off));
        v = vmaxq_f32(vaddq_f32(v, vsubq_f32(lift, drain)), flo);
        vst1q_f32(v_ + i, v);
        acc = vaddq_f32(acc, v);
    }
    float32x2_t s2 = vadd_f32(vget_low_f32(acc), vget_high_f32(acc));
    s2 = vpadd_f32(s2, s2);
    sum = vget_lane_f32(s2, 0);
#else
    sum = 0.0f;
    for (int i = 0; i < kCells; ++i) {
        const float v = v_[i];
        const float d = kDisturbTop - v;
        const float lift = d > 0.0f ? up * d : 0.0f;
        const float nv = v + (lift - dn * leak_[i] * (v + kLeakOffset));   // the NEON path's order
        v_[i] = nv > kFloor ? nv : kFloor;
        sum += v_[i];
    }
#endif
    // the charge cannot go wrong, but never let a bad value stick: a fresh
    // write puts every cell back (a NaN or Inf anywhere spoils the sum)
    if (!(sum > -1.0e4f && sum < 1.0e4f)) program(golden_);
}

// Random telegraph noise: a flickering cell's offset flips sign now and then.
void BitrotEngine::flicker(float dt) {
    float p = kRtnRate * dt;
    if (p > 1.0f) p = 1.0f;
    const uint32_t thr = (uint32_t)(p * 4294967040.0f);
    for (int q = 0; q < nrtn_; ++q)
        if (rng_.next() < thr) {
            const int i = rtn_cell_[q];
            rtn_[i] = -rtn_[i];
        }
}

void BitrotEngine::remap() {
    spare_ = (spare_ + 1) & (kSpares - 1);
    for (int k = 0; k < kBytes; ++k) golden_[k] = (uint8_t)kFactory[spare_][k];
    wear_ = 0.0f;
    ++remaps_;
    flash_ = 1.0f;   // a fresh block: erased, then programmed
}

// One ECC pass at the nominal references.
void BitrotEngine::scrub_pass() {
    uint8_t cur[kBytes];
    read_page(0.0f, cur);
    int e = 0;
    for (int k = 0; k < kBytes; ++k) e += popcount8((unsigned)(cur[k] ^ golden_[k]));
    if (e == 0) return;
    if (e <= kEccT) {                   // a fixable bit-flip: scrubbed
        program(golden_);
        ++fixes_;
        return;
    }
    int zeros = 0;                      // the raw page, still randomized
    for (int k = 0; k < kBytes; ++k) zeros += 8 - popcount8((unsigned)(cur[k] ^ prbs_[k]));
    if (zeros <= kErasedZeros || wear_ >= kEndurance || page_rms(cur) < kDeadRms) {
        remap();                        // a dead block: remapped to the next spare
    } else {
        memcpy(golden_, cur, sizeof(golden_));   // uncorrectable, kept: a mutation
        ++mutations_;
    }
    program(golden_);
}

// The scrubber (SCRUB): off, a pass every 4 s .. 62 ms, or FORMAT at the top.
void BitrotEngine::maintain(float scrub, float dt) {
    if (scrub >= kFormatAt) {
        if (!formatting_) {
            formatting_ = true;
            flash_ = 1.0f;
            ++formats_;
        }
        bool write = false;
        for (int k = 0; k < kBytes; ++k) {
            const uint8_t f = (uint8_t)kFactory[spare_][k];
            if (golden_[k] != f) { golden_[k] = f; write = true; }
        }
        if (!write) {   // keep the page pristine: rewrite it at its first bit error
            uint8_t cur[kBytes];
            read_page(0.0f, cur);
            write = memcmp(cur, golden_, sizeof(cur)) != 0;
        }
        if (write) program(golden_);
        return;
    }
    formatting_ = false;
    if (scrub <= kScrubOff) return;
    const float interval = kScrubSlow * powf(kScrubSpan, -(scrub - kScrubOff) * (1.0f / (kFormatAt - kScrubOff)));
    scrub_t_ += dt;
    if (scrub_t_ < interval) return;
    scrub_t_ -= interval;
    if (scrub_t_ >= interval) scrub_t_ = 0.0f;   // at most one pass per block
    scrub_pass();
}

// ---------------------------------------------------------------------------
// The voice
// ---------------------------------------------------------------------------

// The played wave at mip level m: groups of 2^m steps averaged, then
// normalised again (so that high notes keep their level), with guards.
void BitrotEngine::level_table(int m, float* dst) const {
    const int steps = kBytes >> m, group = 1 << m;
    float* t = dst + 1;
    const float inv = 1.0f / (float)group;
    for (int j = 0; j < steps; ++j) {
        float a = 0.0f;
        for (int q = 0; q < group; ++q) a += sm_[j * group + q];
        t[j] = a * inv;
    }
    normalise(t, steps, m >= 3 ? kMaxGainTop : kMaxGain);
    dst[0] = t[steps - 1];
    t[steps] = t[0];
}

void BitrotEngine::render(float* out, float* /*side*/, unsigned n, const EngineBlock& b) {
    if (n == 0) return;
    // A new note after a pause that never reached sleep: the synth sets the
    // new pitch before the block (inc0 differs from the last block's inc1,
    // which it never does otherwise) while its envelope is still at zero, but
    // does not call reset().  Start the playback afresh, as after reset():
    // the wave straight from the page, the level for the new pitch, no
    // crossfade (else the old table would play at a level far too fine for
    // the new pitch, up to 3.4 steps per sample, more than the BLEP corrects).
    if (b.inc0 != prev_inc1_) snap_ = true;
    prev_inc1_ = b.inc1;
    const float dt = (float)n / rate_;
    const float read = clamp01(b.a1), rot = clamp01(b.b1), scrub = clamp01(b.c1);
    // about 0.2 Hz .. 13.3 kHz keeps the BLEP's 1/inc and the ramp well
    // defined and every MIDI note in tune (MIDI 127 is 1.22e9: two steps at
    // 0.57 steps per sample, where the BLEP's windows overlap)
    uint32_t inc0 = b.inc0, inc1 = b.inc1;
    if (inc0 < 20000u) inc0 = 20000u;
    if (inc1 < 20000u) inc1 = 20000u;
    if (inc0 > 1300000000u) inc0 = 1300000000u;
    if (inc1 > 1300000000u) inc1 = 1300000000u;
    const float f0 = (float)inc1 * kInv2To32 * rate_;

    // 1. every note is a fresh write
    if (b.trigger) program(golden_);
    // 2. the charge leaks and is disturbed
    if (rot >= kRotOff) age(rot, f0, dt);
    // 3. a few cells flicker
    flicker(dt);
    // 4. ECC
    maintain(scrub, dt);

    // 5. read through READ's references: the wave you hear
    const float delta = kReadSpan * (2.0f * read - 1.0f);
    read_page(delta, page_);
    float tgt[kBytes];
    for (int k = 0; k < kBytes; ++k) tgt[k] = (float)(int8_t)page_[k] * (1.0f / 128.0f);
    normalise(tgt, kBytes, kMaxGain);
    if (snap_) {
        memcpy(sm_, tgt, sizeof(sm_));
    } else {
        // every flip, scrub or READ move becomes a ~3 ms morph, the same at any block size
        const float k = 1.0f - expf(-(float)n / (kMorph * rate_));
        float sum = 0.0f;
        for (int j = 0; j < kBytes; ++j) {
            sm_[j] += (tgt[j] - sm_[j]) * k;
            sum += sm_[j];
        }
        if (!sane(sum)) memcpy(sm_, tgt, sizeof(sm_));   // never let a bad value stick
    }

    // mip level: at most half a step per sample (hysteresis on the way back)
    const uint32_t imax = inc0 > inc1 ? inc0 : inc1;
    int m = snap_ ? 0 : mip_;
    while (m < kMaxMip && (uint64_t)(kBytes >> m) * imax > kMipLimit) ++m;
    if (!snap_)
        while (m > 0 && (uint64_t)(kBytes >> (m - 1)) * imax <= kMipBack) --m;
    mip_ = m;

    float cur[kTab];
    level_table(m, cur);
    if (snap_) {
        memcpy(last_, cur, sizeof(last_));
        last_mip_ = m;
        snap_ = false;
    }
    // the block crossfades from the last table to this one; across a change
    // of level both are played at the finer level (the coarser one repeated)
    const int r = m < last_mip_ ? m : last_mip_;
    const int steps = kBytes >> r;
    float tp[kTab], tn[kTab], dd[kTab];
    if (last_mip_ == r) memcpy(tp, last_, sizeof(tp)); else expand(last_, last_mip_, r, tp);
    if (m == r) memcpy(tn, cur, sizeof(tn)); else expand(cur, m, r, tn);
    for (int j = 0; j < steps + 2; ++j) dd[j] = tn[j] - tp[j];
    zoh_blep(out, n, tp + 1, dd + 1, 27 + r, &phase_, inc0, inc1);
    memcpy(last_, cur, sizeof(last_));
    last_mip_ = m;

    // the picture, about 30 times a second
    flash_ *= expf(-dt / kFlashTime);
    if (flash_ < 0.01f) flash_ = 0.0f;
    scope_acc_ += n;
    if (scope_acc_ >= (unsigned)(rate_ * (1.0f / 30.0f))) {
        scope_acc_ = 0;
        publish_scope(delta);
    }
}

// The threshold-voltage diagram: the cells as dots in their charge bands,
// the read references as dotted lines, the page's bits and the wave.
void BitrotEngine::publish_scope(float delta) {
    ScopeData& d = sd_;
    const float ky = 1.0f / 4.2f;   // charge -0.6 .. 3.6 levels over the pad's height
    int np = 0;
    for (int i = 0; i < kCells; ++i) {
        float y = (v_[i] + rtn_[i] - kFloor) * ky;
        y = y > 0.0f ? (y < 1.0f ? y : 1.0f) : 0.0f;
        d.pts[2 * np] = ((float)i + 0.5f) * (1.0f / (float)kCells);
        d.pts[2 * np + 1] = y;
        ++np;
    }
    for (int l = 1; l <= 3; ++l) {
        float y = ((float)l - 0.5f + delta - kFloor) * ky;
        y = y > 0.0f ? (y < 1.0f ? y : 1.0f) : 0.0f;
        for (int j = 0; j < 40; ++j) {
            d.pts[2 * np] = ((float)j + 0.5f) * (1.0f / 40.0f);
            d.pts[2 * np + 1] = y;
            ++np;
        }
    }
    d.npts = np;
    d.joined = false;

    // the page's bits: a column per sample (above its four cells), bit 7 on
    // top; a wrong bit is bright, a right 1 dim, a right 0 dark.  An erased
    // page (FORMAT, a remap) flashes the whole grid, then the new page shows
    // through.
    d.gw = kBytes;
    d.gh = 8;
    for (int r = 0; r < 8; ++r) {
        const int bit = 7 - r;
        for (int k = 0; k < kBytes; ++k) {
            float val;
            if (((page_[k] ^ golden_[k]) >> bit) & 1u) val = 1.0f;
            else if ((page_[k] >> bit) & 1u) val = kGridOne;
            else val = kGridZero;
            val += (1.0f - val) * flash_;
            d.grid[r * kBytes + k] = val;
        }
    }

    // the 32-step wave, 8 points per step (each step above its byte's column)
    d.nwave = 256;
    for (int i = 0; i < 256; ++i) {
        float w = sm_[i >> 3] * (1.0f / kPeakCap);
        w = w > -1.0f ? (w < 1.0f ? w : 1.0f) : -1.0f;
        d.wave[i] = w;
    }
    scope_.publish(d);
}

}  // namespace fr

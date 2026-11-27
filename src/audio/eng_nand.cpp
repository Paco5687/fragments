#include "audio/eng_nand.h"

#include <math.h>
#include <string.h>

namespace fr {

namespace {

const float kInvTwoTo32 = 1.0f / 4294967296.0f;

// Output level of the normalised table (RMS) and its peak cap.
const float kTargetRms = 0.6f;
const float kPeakCap = 1.4f;

// ECC: correctable flipped bits per 128-bit sector; read-retry rescue odds.
const int kEccT = 10;
const float kRetryRescue = 0.5f;

const float kMorphTime = 0.005f;      // every table change becomes a ~5 ms morph
const float kSweepTime = 0.06f;       // scrub-head display sweep
const float kNewPhraseGap = 0.75f;    // seconds without gate before a trigger burns a new page

// Page write: analysis windows tried before the ROM loads, and the gap
// between a failed window and the next one (seconds, further into the past).
const int kAttempts = 6;
const float kRetryGap = 0.15f;
// The scan for the last sound tests every 256-sample hop of the newest 4 s,
// and one hop in four further back.  After a pause with the effects on, the synth keeps writing
// silence into the memory for 1.6 s (8 s after a page-2 or page-3 effect) before it
// sleeps, so the last sound can lie anywhere in the ring.
const float kFineScan = 4.0f;
const unsigned kCoarseHop = 4u * 256u;

inline float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
inline bool sane(float x) { return x > -1.0e4f && x < 1.0e4f; }   // false for NaN too
inline bool differs(float x, float y) { return x < y || x > y; }  // never true for NaN

// Mip levels: 32 points below 690 Hz, 16 below 1380 Hz, else 8.  A level
// changes only 3 % past a threshold, so vibrato or a glide across one does
// not flip the brightness back and forth block by block.
const float kMipUp[2] = {690.0f, 1380.0f};
const float kMipHyst = 0.03f;

// The page write reads up to 4 s of the memory ring on the audio thread.  On
// the Cortex-A8 every VFP compare that feeds a branch stalls the pipeline
// (~20 cycles), so the scans below test the float bit patterns with integer
// compares and use the FPU only at zero crossings.
const uint32_t kSign = 0x80000000u;
const uint32_t kAbs = 0x7FFFFFFFu;
inline uint32_t fbits(float x) { uint32_t u; memcpy(&u, &x, sizeof(u)); return u; }
inline float bitsf(uint32_t u) { float x; memcpy(&x, &u, sizeof(x)); return x; }
inline uint32_t ring_bits(const float* d, unsigned i) { uint32_t u; memcpy(&u, d + i, sizeof(u)); return u; }

// Is there a sound in the 16 samples from start on (one cache line)?  |x| >
// 0.06 is a sound; |x| >= 1e4, Inf and NaN are garbage (read as silence).
inline bool hop_loud(const float* d, unsigned start, unsigned mask) {
    const uint32_t loud = fbits(0.06f), huge = fbits(1.0e4f);
    for (unsigned k = 0; k < 16; ++k) {
        const uint32_t a = ring_bits(d, (start + k) & mask) & kAbs;
        if (a > loud && a < huge) return true;
    }
    return false;
}

inline int popcount16(uint16_t v) {
    unsigned x = v;
    x = x - ((x >> 1) & 0x5555u);
    x = (x & 0x3333u) + ((x >> 2) & 0x3333u);
    x = (x + (x >> 4)) & 0x0F0Fu;
    return (int)((x + (x >> 8)) & 0x1Fu);
}

}  // namespace

NandEngine::NandEngine()
    : rate_(44100.0f), mem_(NULL), fallback_(0), page_count_(0), scrub_count_(0), uncorrectable_(0),
      phase_(0), cur_(0), mip_(0), need_page_(true), snap_(true), fresh_(true), seen_(false), last_inc1_(0),
      last_a1_(0.0f), last_b1_(0.0f), last_c1_(0.0f), silent_(0.0f), scrub_acc_(0.0f),
      sweep_t_(1.0f), scope_acc_(0) {
    memset(data_, 0, sizeof(data_));
    memset(mask_, 0, sizeof(mask_));
    memset(scar_, 0, sizeof(scar_));
    memset(weak_, 255, sizeof(weak_));
    memset(tgt_, 0, sizeof(tgt_));
    memset(tab_, 0, sizeof(tab_));
    memset(&sd_, 0, sizeof(sd_));
    memset(win_, 0, sizeof(win_));
    memset(cross_, 0, sizeof(cross_));
    for (int s = 0; s < kSectors; ++s) { age_[s] = 0.0f; glow_[s] = 0.0f; }
    level_[0] = level_[1] = 0;
    for (int j = 0; j < kWords; ++j) {
        const double w = 2.0 * M_PI * (double)j / (double)kWords;
        cos_[j] = (float)cos(w);
        sin_[j] = (float)sin(w);
    }
}

bool NandEngine::init(float rate, unsigned max_frames) {
    (void)max_frames;
    rate_ = rate;
    return true;
}

void NandEngine::reset(float rate) {
    rate_ = rate;
    phase_ = 0;
    need_page_ = true;     // the first render burns a page (from memory, or ROM)
    snap_ = true;
    fresh_ = true;         // silent until the next note: its tables need no morph
    seen_ = false;
    silent_ = 0.0f;
    scrub_acc_ = 0.0f;
    sweep_t_ = 1.0f;
    scope_acc_ = 0;
    fallback_ = 0;
    mip_ = 0;
    for (int s = 0; s < kSectors; ++s) glow_[s] = 0.0f;
}

// ---------------------------------------------------------------------------
// Page write
// ---------------------------------------------------------------------------

// The factory ROM: Game Boy triangle (4-bit wave RAM), PICO-8 tilted saw,
// square, 25 % pulse.  32 points, mean removed, peak 0.9.
void NandEngine::load_rom(int which) {
    float v[kWords];
    for (int j = 0; j < kWords; ++j) {
        const float p = (float)j / (float)kWords;
        switch (which & 3) {
        case 0: { const int q = j < 16 ? j : 31 - j; v[j] = (float)q - 7.5f; break; }
        case 1: v[j] = p < 0.875f ? -1.0f + 2.0f * p / 0.875f : 1.0f - 2.0f * (p - 0.875f) / 0.125f; break;
        case 2: v[j] = j < 16 ? 1.0f : -1.0f; break;
        default: v[j] = j < 8 ? 1.0f : -1.0f; break;
        }
    }
    float mean = 0.0f;
    for (int j = 0; j < kWords; ++j) mean += v[j];
    mean *= 1.0f / (float)kWords;
    float pk = 1e-6f;
    for (int j = 0; j < kWords; ++j) { v[j] -= mean; if (fabsf(v[j]) > pk) pk = fabsf(v[j]); }
    const float g = 0.9f / pk;
    for (int j = 0; j < kWords; ++j) data_[j] = (int16_t)lrintf(v[j] * g * 32767.0f);
}

// One window of kWin samples in win_ (peak pk): find a stable period from
// rising zero crossings (with hysteresis) and resample its last full cycle
// into dst.
bool NandEngine::analyse_window(int16_t* dst, float pk) {
    if (!(pk >= 0.06f)) return false;
    // integer tests on the bit patterns: x < -0.1 pk arms, x0 < 0 <= x1 crosses
    const uint32_t arm = kSign | fbits(0.1f * pk);
    // branch-free: on noise these tests are coin flips, and every mispredicted
    // branch costs the A8 13 cycles
    int nc = 0;
    unsigned armed = 0;
    int at[kMaxCross];   // sample index after each crossing (a ring: the newest are kept)
    uint32_t u0 = win_[0];
    for (int i = 1; i < kWin; ++i) {
        const uint32_t u1 = win_[i];
        armed |= (unsigned)(u1 > arm);
        const unsigned cross = armed & (unsigned)(u0 > kSign) & (unsigned)(u1 <= kSign);
        at[nc & (kMaxCross - 1)] = i;   // kept only when nc moves on
        nc += (int)cross;
        armed &= cross ^ 1u;
        u0 = u1;
    }
    // the exact (interpolated) positions, only for the crossings kept
    for (int q = 0; q < kMaxCross && q < nc; ++q) {
        const int r = (nc - 1 - q) & (kMaxCross - 1);
        const int i = at[r];
        const float x0 = bitsf(win_[i - 1]), x1 = bitsf(win_[i]);
        const float den = x0 - x1;
        cross_[r] = (float)(i - 1) + (den != 0.0f ? x0 / den : 0.0f);
    }
    // k crossings per cycle (a corrupted or harmonic-rich wave may cross
    // zero several times per period): spans of k intervals must agree.
    for (int k = 1; k <= 4; ++k) {
        // five spans of k intervals; a long period (a low note: only three or
        // four cycles fit in the window) may pass with three or four spans
        // that agree more tightly
        int ns = 5;
        float tol = k == 1 ? 1.2f : 1.06f;
        if (nc < 5 + k) {
            if (k != 1 || nc < 4) break;
            ns = nc - 1;
            tol = 1.1f;
        }
        float s[5];
        for (int q = 0; q < ns; ++q)
            s[q] = cross_[(nc - 1 - q) & (kMaxCross - 1)] - cross_[(nc - 1 - q - k) & (kMaxCross - 1)];
        for (int a = 1; a < ns; ++a) for (int c = a; c > 0 && s[c - 1] > s[c]; --c) { const float t = s[c]; s[c] = s[c - 1]; s[c - 1] = t; }
        const float lo = s[0], hi = s[ns - 1], med = s[ns / 2];
        if (med < 16.0f || med > 1500.0f || lo <= 0.0f || hi > lo * tol) continue;
        if (ns < 5 && med < 300.0f) continue;   // short periods always have five spans

        // the last full cycle, box-averaged into 32 points
        const float c0 = cross_[(nc - 1 - k) & (kMaxCross - 1)];
        const float P = cross_[(nc - 1) & (kMaxCross - 1)] - c0;
        int m = (int)ceilf(P / (float)kWords);
        if (m < 2) m = 2;
        if (m > 48) m = 48;
        float v[kWords];
        float mean = 0.0f;
        for (int j = 0; j < kWords; ++j) {
            float acc = 0.0f;
            for (int q = 0; q < m; ++q) {
                const float pos = c0 + ((float)j + ((float)q + 0.5f) / (float)m) * P / (float)kWords;
                int i0 = (int)pos;
                if (i0 < 0) i0 = 0;
                if (i0 > kWin - 2) i0 = kWin - 2;
                const float f = pos - (float)i0;
                const float w0 = bitsf(win_[i0]), w1 = bitsf(win_[i0 + 1]);
                acc += w0 + (w1 - w0) * f;
            }
            v[j] = acc / (float)m;
            mean += v[j];
        }
        mean *= 1.0f / (float)kWords;
        float vp = 0.0f;
        for (int j = 0; j < kWords; ++j) { v[j] -= mean; if (fabsf(v[j]) > vp) vp = fabsf(v[j]); }
        if (vp < 0.02f) return false;
        const float g = 0.9f / vp;
        for (int j = 0; j < kWords; ++j) dst[j] = (int16_t)lrintf(v[j] * g * 32767.0f);
        return true;
    }
    return false;
}

// Scan the memory ring backwards from the newest sample (256-sample hops,
// the first 16 samples of each tested; beyond 4 s one hop in four, a hit
// refined to the newest hop) for the last thing that sounded, and try to
// read one cycle of it.  If the newest sound is unreadable (noise, a chord,
// a reverb or delay wash), up to five earlier windows are tried, each
// starting 0.15 s before the previous one ended, so the six attempts reach
// about 1.45 s into the past: through an effect tail to the dry note itself.
// Cost on the PocketCHIP (lab, min of 300): a full 4 s scan of a silent ring
// 0.39 ms; silence for 2.5 s then six failed windows on noise (the worst
// case) about 0.9 ms, 16 % of a 256-frame block; a readable note 0.21 ms.
// The scan beyond 4 s adds at most about 340 probes: the whole block that
// writes a page took 0.73 ms with a full ring silent end to end and 1.06 ms
// for a last sound 10 s back (caches evicted; see docs/module/nand.md).
bool NandEngine::capture_from_memory() {
    const MemoryRing* m = mem_;
    if (!m || !m->data) return false;
    const unsigned size = m->mask + 1;
    unsigned avail = m->filled < size ? m->filled : size;
    if (avail < (unsigned)kWin + 256u) return false;
    const unsigned fine = (unsigned)(kFineScan * rate_);
    const unsigned gap = ((unsigned)(kRetryGap * rate_) + 255u) & ~255u;
    const float* d = m->data;
    const unsigned mask = m->mask, write = m->write;
    const uint32_t huge = fbits(1.0e4f);
    unsigned back = 0;      // samples between the hop's end and the newest sample
    unsigned skipped = 0;   // samples of untested hops just before (newer than) this one
    int attempts = 0;
    while (back + 256u <= avail && attempts < kAttempts) {
        const unsigned hop = back < fine ? 256u : kCoarseHop;
        const unsigned start = (write - back - 256u) & mask;
        // the scan is bound by memory latency (every hop is a new cache line
        // and often a new page): ask for the hops ahead early
        __builtin_prefetch(d + ((start - 4u * hop) & mask));
        if (!hop_loud(d, start, mask)) {
            skipped = hop - 256u;
            back += hop;
            continue;
        }
        // the sound may end in one of the hops skipped since the last test
        for (unsigned k = skipped; k > 0; k -= 256u) {
            if (hop_loud(d, (write - (back - k) - 256u) & mask, mask)) {
                back -= k;
                break;
            }
        }
        skipped = 0;
        // the kWin samples ending at the end of the tested samples
        const unsigned end_back = back + 256u - 16u;
        if (end_back + (unsigned)kWin > avail) return false;
        const unsigned first = (write - end_back - (unsigned)kWin) & mask;
        // copy (and sanitise) as at most two contiguous runs: no index masking per sample
        uint32_t pk = 0;
        unsigned pos = first;
        int i = 0;
        while (i < kWin) {
            int run = (int)(size - pos);
            if (run > kWin - i) run = kWin - i;
            const float* src = d + pos;
            for (int j = 0; j < run; ++j, ++i) {
                if ((j & 15) == 0) __builtin_prefetch(src + j + 64);
                uint32_t u = ring_bits(src, (unsigned)j);
                const uint32_t a = u & kAbs;
                if (a >= huge) u = 0;
                else if (a > pk) pk = a;
                win_[i] = u;
            }
            pos = 0;
        }
        int16_t page[kWords];
        if (analyse_window(page, bitsf(pk))) {
            memcpy(data_, page, sizeof(data_));
            return true;
        }
        ++attempts;
        back = end_back + (unsigned)kWin + gap;
        back = (back + 255u) & ~255u;
    }
    return false;
}

void NandEngine::regen_sector(int s) {
    for (int b = 0; b < kPlanes; ++b) {
        const float line = rng_.unit();
        for (int j = s * kSectorWords; j < (s + 1) * kSectorWords; ++j) {
            float w = 255.0f * (0.55f * line + 0.45f * rng_.unit());
            if (w > 255.0f) w = 255.0f;
            weak_[j][b] = (uint8_t)w;
        }
    }
}

void NandEngine::write_page() {
    if (!capture_from_memory()) load_rom((int)(fallback_++ & 3u));
    // the failure fingerprint is seeded by the page content: the same sound
    // burns the same fingerprint, so a glitch timbre can be found again
    uint32_t h = 2166136261u;
    for (int j = 0; j < kWords; ++j) { h ^= (uint16_t)data_[j]; h *= 16777619u; }
    rng_.state = h ^ 0x9E3779B9u;
    for (int s = 0; s < kSectors; ++s) { regen_sector(s); age_[s] = 0.0f; }
    memset(scar_, 0, sizeof(scar_));
    memset(mask_, 0, sizeof(mask_));
    scrub_acc_ = 0.0f;
    ++page_count_;
}

// ---------------------------------------------------------------------------
// Per block: rot, decode, normalise
// ---------------------------------------------------------------------------

void NandEngine::compute_target(float theta, float centre) {
    float v[kPlanes];
    for (int b = 0; b < kPlanes; ++b) {
        const float z = ((float)b - centre) * (1.0f / 1.6f);
        v[b] = expf(-z * z);
    }
    for (int s = 0; s < kSectors; ++s) {
        float d = 0.03f * age_[s];
        if (d > 0.25f) d = 0.25f;
        int thr[kPlanes];
        for (int b = 0; b < kPlanes; ++b) {
            float x = (theta + d) * v[b];
            if (x > 1.0f) x = 1.0f;
            thr[b] = (int)ceilf(255.0f * x);
        }
        for (int j = s * kSectorWords; j < (s + 1) * kSectorWords; ++j) {
            unsigned mk = 0;
            const uint8_t* w = weak_[j];
            for (int b = 0; b < kPlanes; ++b)
                if ((int)w[b] < thr[b]) mk |= 1u << b;
            mask_[j] = (uint16_t)mk;
        }
    }

    float t[kWords];
    float mean = 0.0f;
    for (int j = 0; j < kWords; ++j) {
        t[j] = (float)(int16_t)(data_[j] ^ mask_[j]) * (1.0f / 32768.0f);
        mean += t[j];
    }
    mean *= 1.0f / (float)kWords;
    float re = 0.0f, im = 0.0f, e = 0.0f;
    for (int j = 0; j < kWords; ++j) {
        t[j] -= mean;
        re += t[j] * cos_[j];
        im -= t[j] * sin_[j];
        e += t[j] * t[j];
    }
    float rms = sqrtf(e * (1.0f / (float)kWords));
    // Fundamental anchor: a sign-bit-wrecked table must not lose its pitch.
    const float mag = sqrtf(re * re + im * im);
    const float a1 = 2.0f * mag / (float)kWords;          // amplitude of the fundamental
    const float want = 0.35f * rms * 1.41421356f;          // 35 % of the RMS, as an amplitude
    if (a1 < want) {
        const float add = want - a1;
        float cp = 1.0f, sp = 0.0f;
        if (mag > 1e-6f) { cp = re / mag; sp = im / mag; }
        for (int j = 0; j < kWords; ++j) t[j] += add * (cos_[j] * cp - sin_[j] * sp);
    }
    e = 0.0f;
    float pk = 1e-6f;
    for (int j = 0; j < kWords; ++j) {
        e += t[j] * t[j];
        const float a = fabsf(t[j]);
        if (a > pk) pk = a;
    }
    rms = sqrtf(e * (1.0f / (float)kWords));
    float g = kTargetRms / (rms > 0.02f ? rms : 0.02f);
    if (g * pk > kPeakCap) g = kPeakCap / pk;
    for (int j = 0; j < kWords; ++j) tgt_[j] = t[j] * g;
}

void NandEngine::update_tables(unsigned n, bool snap) {
    const int nc = cur_ ^ 1;
    float* d0 = tab_[nc][0];
    const float* c0 = tab_[cur_][0];
    if (snap) {
        for (int j = 0; j < kWords; ++j) d0[j] = tgt_[j];
    } else {
        const float k = 1.0f - expf(-(float)n / (kMorphTime * rate_));
        for (int j = 0; j < kWords; ++j) {
            float x = c0[j] + (tgt_[j] - c0[j]) * k;
            if (!sane(x)) x = 0.0f;
            d0[j] = x;
        }
    }
    d0[kWords] = d0[0];
    // centred [1 2 1]/4 decimation keeps the levels in phase with each other
    float* d1 = tab_[nc][1];
    for (int i = 0; i < kWords / 2; ++i)
        d1[i] = 0.25f * d0[(2 * i + kWords - 1) & (kWords - 1)] + 0.5f * d0[2 * i] + 0.25f * d0[2 * i + 1];
    d1[kWords / 2] = d1[0];
    float* d2 = tab_[nc][2];
    for (int i = 0; i < kWords / 4; ++i)
        d2[i] = 0.25f * d1[(2 * i + kWords / 2 - 1) & (kWords / 2 - 1)] + 0.5f * d1[2 * i] + 0.25f * d1[2 * i + 1];
    d2[kWords / 4] = d2[0];
    // the decimation removes the bit spikes' energy: give some of it back
    // (up to +6 dB, within the peak cap) so high notes keep their level
    float e0 = 0.0f;
    for (int j = 0; j < kWords; ++j) e0 += d0[j] * d0[j];
    e0 *= 1.0f / (float)kWords;
    for (int l = 1; l < kLevels; ++l) {
        float* d = tab_[nc][l];
        const int sz = kWords >> l;
        float e = 0.0f, pk = 1e-6f;
        for (int i = 0; i < sz; ++i) {
            e += d[i] * d[i];
            const float a = fabsf(d[i]);
            if (a > pk) pk = a;
        }
        e *= 1.0f / (float)sz;
        float g = e > 1e-9f ? sqrtf(e0 / e) : 1.0f;
        if (g > 2.0f) g = 2.0f;
        if (g * pk > kPeakCap) g = kPeakCap / pk;
        if (g < 1.0f) g = 1.0f;
        for (int i = 0; i <= sz; ++i) d[i] *= g;
    }
    if (snap) memcpy(tab_[cur_], tab_[nc], sizeof(tab_[0]));
    cur_ = nc;
}

void NandEngine::scrub() {
    for (int s = 0; s < kSectors; ++s) {
        int cnt = 0;
        for (int j = s * kSectorWords; j < (s + 1) * kSectorWords; ++j) cnt += popcount16(mask_[j]);
        const bool corrected = cnt <= kEccT || rng_.unit() < kRetryRescue;
        if (!corrected) {   // uncorrectable: the loss is permanent
            for (int j = s * kSectorWords; j < (s + 1) * kSectorWords; ++j) {
                data_[j] = (int16_t)(data_[j] ^ mask_[j]);
                scar_[j] = (uint16_t)(scar_[j] | mask_[j]);
            }
            ++uncorrectable_;
        }
        // either way the data moves to a fresh block: a new failure pattern
        regen_sector(s);
        age_[s] = 0.0f;
    }
    sweep_t_ = 0.0f;
    ++scrub_count_;
}

// ---------------------------------------------------------------------------
// Render
// ---------------------------------------------------------------------------

void NandEngine::render(float* out, float* /*side*/, unsigned n, const EngineBlock& b) {
    if (n == 0) return;
    const float dt = (float)n / rate_;

    // A silent voice the synth has re-aimed: it snaps pitch and macros to
    // their targets only while its envelope is below 1e-4 (-80 dB), so a
    // block's start values differ from the last block's end values then and
    // only then, but it calls reset() only on a wake from sleep (with the
    // effects on, 1.6 s or 8 s after the sound stopped).  Until the next note
    // the voice is silent, so its tables snap instead of morphing: the new
    // phrase's page starts clean, as after a sleep, not 5 ms of the old page
    // fading out under the attack.  (NaN never counts as a change.)
    if (seen_ && (b.inc0 != last_inc1_ || differs(b.a0, last_a1_) || differs(b.b0, last_b1_) ||
                  differs(b.c0, last_c1_)))
        fresh_ = true;
    seen_ = true;
    last_inc1_ = b.inc1;
    last_a1_ = b.a1;
    last_b1_ = b.b1;
    last_c1_ = b.c1;
    if (fresh_) snap_ = true;

    // a new phrase (or the first block after reset) burns a new page
    if (need_page_ || (b.trigger && silent_ >= kNewPhraseGap)) {
        write_page();
        if (need_page_) snap_ = true;
        need_page_ = false;
    }
    if (b.trigger) scrub_acc_ = 0.0f;   // the scrub phase locks to the note
    if (b.gate) {
        silent_ = 0.0f;
        fresh_ = false;
    } else if (silent_ < 100.0f) {
        silent_ += dt;
    }

    // 1. retention drift
    for (int s = 0; s < kSectors; ++s) if (age_[s] < 100.0f) age_[s] += dt;

    // 2-6. rot the page and decode it
    const float a1 = clamp01(b.a1), b1 = clamp01(b.b1), c1 = clamp01(b.c1);
    const float theta = 0.92f * powf(a1, 1.3f);
    compute_target(theta, 9.0f + 6.0f * b1);

    // 8. mip level from the pitch at the end of the block, with hysteresis
    const float f0 = (float)b.inc1 * kInvTwoTo32 * rate_;
    int lvl = mip_;
    if (snap_) {
        lvl = f0 < kMipUp[0] ? 0 : (f0 < kMipUp[1] ? 1 : 2);
    } else {
        while (lvl < kLevels - 1 && f0 > kMipUp[lvl] * (1.0f + kMipHyst)) ++lvl;
        while (lvl > 0 && f0 < kMipUp[lvl - 1] * (1.0f - kMipHyst)) --lvl;
    }
    mip_ = lvl;
    update_tables(n, snap_);
    level_[cur_] = lvl;
    if (snap_) level_[cur_ ^ 1] = lvl;
    snap_ = false;

    // render: the previous table morphs into the current one across the block
    const int pa_l = level_[cur_ ^ 1], pb_l = level_[cur_];
    const float* pa = tab_[cur_ ^ 1][pa_l];
    const float* pb = tab_[cur_][pb_l];
    const int la = 5 - pa_l, lb = 5 - pb_l;
    const int sa = 32 - la, sb = 32 - lb;
    uint32_t inc = b.inc0, phase = phase_;
    const int32_t dinc = (int32_t)(b.inc1 - b.inc0) / (int32_t)n;
    const float dw = 1.0f / (float)n;
    float w = 0.0f;
    for (unsigned i = 0; i < n; ++i) {
        inc += (uint32_t)dinc;
        phase += inc;
        w += dw;
        const uint32_t ia = phase >> sa, ib = phase >> sb;
        const float fa = (float)(phase << la) * kInvTwoTo32;
        const float fb = (float)(phase << lb) * kInvTwoTo32;
        const float va = pa[ia] + (pa[ia + 1] - pa[ia]) * fa;
        const float vb = pb[ib] + (pb[ib + 1] - pb[ib]) * fb;
        out[i] = va + (vb - va) * w;
    }
    phase_ = phase;

    // 7. the ECC scrubber (affects the next block)
    if (c1 >= 0.05f) {
        const float interval = 3.0f * powf(0.02f, (c1 - 0.05f) / 0.95f);
        scrub_acc_ += dt;
        int guard = 0;
        while (scrub_acc_ >= interval && guard < 4) {
            scrub_acc_ -= interval;
            scrub();
            ++guard;
        }
        if (scrub_acc_ >= interval) scrub_acc_ = 0.0f;
    }

    // the picture, about 30 times a second
    if (sweep_t_ < 1.0f) sweep_t_ += dt;
    float sweep_x = -1.0f;
    if (sweep_t_ < kSweepTime) {
        sweep_x = sweep_t_ / kSweepTime;
        const int s = (int)(sweep_x * (float)kSectors);
        if (s >= 0 && s < kSectors) glow_[s] = 0.3f;
    }
    const float gk = expf(-dt / 0.08f);
    for (int s = 0; s < kSectors; ++s) glow_[s] *= gk;
    scope_acc_ += n;
    if (scope_acc_ >= (unsigned)(rate_ * (1.0f / 30.0f))) {
        scope_acc_ = 0;
        publish_scope(sweep_x);
    }
}

void NandEngine::publish_scope(float sweep_x) {
    ScopeData& d = sd_;
    // the flash page, one cell per bit, sign bit at the top
    d.gw = kWords;
    d.gh = kPlanes;
    for (int r = 0; r < kPlanes; ++r) {
        const int bit = kPlanes - 1 - r;
        for (int j = 0; j < kWords; ++j) {
            const unsigned m = 1u << bit;
            float v;
            if (mask_[j] & m) v = 1.0f;
            else if (scar_[j] & m) v = 0.55f;
            else if ((uint16_t)data_[j] & m) v = 0.2f;
            else v = 0.0f;
            v += glow_[j / kSectorWords];
            d.grid[r * kWords + j] = v > 1.0f ? 1.0f : v;
        }
    }
    // the corrupted single cycle you hear
    const float* t = tab_[cur_][0];
    d.nwave = 256;
    for (int i = 0; i < 256; ++i) {
        const float p = (float)i * ((float)kWords / 256.0f);
        const int k = (int)p;
        const float f = p - (float)k;
        float v = (t[k] + (t[k + 1] - t[k]) * f) * (1.0f / kPeakCap);
        if (v > 1.0f) v = 1.0f;
        if (v < -1.0f) v = -1.0f;
        if (!sane(v)) v = 0.0f;
        d.wave[i] = v;
    }
    // the scrub head
    if (sweep_x >= 0.0f) {
        d.npts = 2;
        d.joined = true;
        d.pts[0] = sweep_x; d.pts[1] = 0.0f;
        d.pts[2] = sweep_x; d.pts[3] = 1.0f;
    } else {
        d.npts = 0;
        d.joined = false;
    }
    scope_.publish(d);
}

}  // namespace fr

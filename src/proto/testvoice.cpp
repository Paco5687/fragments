#include "proto/testvoice.h"

#include <math.h>
#include <string.h>

namespace fr {

// Sine lookup: 2048-entry Q15 table with linear interpolation, indexed by a
// 32-bit phase accumulator.
enum { kSineBits = 11, kSineSize = 1 << kSineBits };
static int16_t g_sine[kSineSize + 1];
static bool g_sine_ready = false;

static void init_sine() {
    if (g_sine_ready) return;
    for (int i = 0; i <= kSineSize; ++i)
        g_sine[i] = (int16_t)lrintf(32767.0f * sinf((float)i * (2.0f * (float)M_PI / kSineSize)));
    g_sine_ready = true;
}

static inline int32_t sine_q15(uint32_t phase) {
    uint32_t idx = phase >> (32 - kSineBits);
    int32_t frac = (int32_t)((phase >> (32 - kSineBits - 15)) & 0x7fff);
    int32_t a = g_sine[idx], b = g_sine[idx + 1];
    return a + (((b - a) * frac) >> 15);
}

// Maximum phase-modulation index (radians) at timbre = 1.
static const float kMaxIndex = 2.4f;
// index (radians) -> phase units per Q15 modulator unit: I/(2*pi) * 2^32 / 2^15
static const float kIndexScale = 131072.0f / (2.0f * (float)M_PI);

TestVoice::TestVoice()
    : pitch_(60.0f), timbre_(0.0f), volume_(0.3f), gate_(false), mute_(false), rate_(44100),
      phase_(0), inc_(0), amp_q15_(0), index_q_(0), cur_pitch_(60.0f), cur_amp_(0.0f),
      cur_timbre_(0.0f), k_pitch_(1.0f), k_attack_(1.0f), k_release_(1.0f), k_timbre_(1.0f) {}

void TestVoice::prepare(unsigned rate, unsigned max_frames) {
    init_sine();
    rate_ = rate;
    // Control-rate smoothing coefficients (one update per block).
    const float block_seconds = (float)max_frames / (float)rate;
    k_pitch_   = 1.0f - expf(-block_seconds / 0.012f);
    k_attack_  = 1.0f - expf(-block_seconds / 0.006f);
    k_release_ = 1.0f - expf(-block_seconds / 0.090f);
    k_timbre_  = 1.0f - expf(-block_seconds / 0.025f);
    cur_amp_ = 0.0f;
    amp_q15_ = 0;
}

void TestVoice::render(int16_t* out, unsigned n, unsigned ch) {
    const bool gate = gate_.load(std::memory_order_relaxed);
    float volume = volume_.load(std::memory_order_relaxed);
    float target_pitch = pitch_.load(std::memory_order_relaxed);
    float target_timbre = timbre_.load(std::memory_order_relaxed);
    if (volume < 0.0f) volume = 0.0f;
    if (volume > 1.0f) volume = 1.0f;
    if (target_timbre < 0.0f) target_timbre = 0.0f;
    if (target_timbre > 1.0f) target_timbre = 1.0f;
    if (target_pitch < 12.0f) target_pitch = 12.0f;
    if (target_pitch > 108.0f) target_pitch = 108.0f;
    const float target_amp = gate ? volume : 0.0f;

    // Fully silent: skip the voice entirely.
    if (target_amp <= 0.0f && cur_amp_ < 1e-4f) {
        cur_amp_ = 0.0f;
        amp_q15_ = 0;
        memset(out, 0, (size_t)n * ch * sizeof(int16_t));
        return;
    }

    const float inv_rate_2_32 = 4294967296.0f / (float)rate_;
    // A new note starting from silence must not glide in from the stale position.
    if (cur_amp_ < 1e-4f) {
        cur_pitch_ = target_pitch;
        cur_timbre_ = target_timbre;
        inc_ = (uint32_t)(440.0f * exp2f((cur_pitch_ - 69.0f) * (1.0f / 12.0f)) * inv_rate_2_32);
        index_q_ = (int32_t)(kMaxIndex * cur_timbre_ * cur_timbre_ * kIndexScale * 256.0f);
    }

    cur_pitch_ += (target_pitch - cur_pitch_) * k_pitch_;
    cur_timbre_ += (target_timbre - cur_timbre_) * k_timbre_;
    cur_amp_ += (target_amp - cur_amp_) * (target_amp > cur_amp_ ? k_attack_ : k_release_);

    const uint32_t inc1 =
        (uint32_t)(440.0f * exp2f((cur_pitch_ - 69.0f) * (1.0f / 12.0f)) * inv_rate_2_32);
    const int32_t amp1 = (int32_t)(cur_amp_ * 32767.0f);
    const int32_t index1 = (int32_t)(kMaxIndex * cur_timbre_ * cur_timbre_ * kIndexScale * 256.0f);

    // Per-sample linear ramps between block endpoints.
    uint32_t phase = phase_;
    uint32_t inc = inc_;
    const int32_t dinc = (int32_t)(inc1 - inc_) / (int32_t)n;
    int32_t amp = amp_q15_ << 16;                         // Q15.16
    const int32_t damp = ((amp1 - amp_q15_) << 16) / (int32_t)n;
    int32_t index = index_q_;                             // Qx.8
    const int32_t dindex = (index1 - index_q_) / (int32_t)n;

    for (unsigned i = 0; i < n; ++i) {
        inc += (uint32_t)dinc;
        phase += inc;
        amp += damp;
        index += dindex;
        const int32_t mod = sine_q15(phase);
        const int32_t s = sine_q15(phase + (uint32_t)(mod * (index >> 8)));
        const int16_t v = (int16_t)((s * (amp >> 16)) >> 15);
        if (ch == 2) {
            out[2 * i] = v;
            out[2 * i + 1] = v;
        } else {
            out[i] = v;
        }
    }
    if (mute_.load(std::memory_order_relaxed)) memset(out, 0, (size_t)n * ch * sizeof(int16_t));

    phase_ = phase;
    inc_ = inc1;
    amp_q15_ = amp1;
    index_q_ = index1;
}

}  // namespace fr

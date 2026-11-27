// Shared lookup tables for the float synthesis path.
#ifndef FRAGMENTS_AUDIO_TABLES_H
#define FRAGMENTS_AUDIO_TABLES_H

#include <math.h>
#include <stdint.h>

namespace fr {

enum { kSineTableBits = 11, kSineTableSize = 1 << kSineTableBits };
extern float g_sine_table[kSineTableSize + 1];

void init_tables();  // idempotent; call before the audio thread starts

// Sine of a 32-bit phase (full scale = one cycle), linearly interpolated.
inline float sine_lookup(uint32_t phase) {
    const uint32_t idx = phase >> (32 - kSineTableBits);
    const float frac = (float)(phase & ((1u << (32 - kSineTableBits)) - 1)) *
                       (1.0f / (float)(1u << (32 - kSineTableBits)));
    const float a = g_sine_table[idx];
    return a + (g_sine_table[idx + 1] - a) * frac;
}

// Cheap tanh-like saturator, exactly +/-1 beyond |x| = 3.
inline float soft_clip(float x) {
    if (x > 3.0f) return 1.0f;
    if (x < -3.0f) return -1.0f;
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

// The output limiter: the last stage of Synth::render, and the lab's WAV
// writer.  Exactly linear up to kLimitKnee (-3.1 dBFS): a signal that stays
// below it comes out bit for bit as it went in, with no harmonics and no
// intermodulation.  Above the knee, soft_clip's curve scaled into the
// remaining headroom bends the signal over (slope and curvature are
// continuous at the knee) and reaches full scale, exactly and with zero
// slope, at 3 - 2 * kLimitKnee = 1.6 (+4.1 dBFS).  It is monotonic and never
// goes beyond +/-1; NaN becomes silence and +/-inf full scale.  It has no
// memory, so it cannot pump or click, and at normal levels it costs one
// comparison per sample.
const float kLimitKnee = 0.7f;

inline float output_limit(float x) {
    const float ax = fabsf(x);
    if (ax <= kLimitKnee) return x;
    if (ax != ax) return 0.0f;   // NaN
    const float w = 1.0f - kLimitKnee;
    float y = kLimitKnee + w * soft_clip((ax - kLimitKnee) * (1.0f / w));
    if (y > 1.0f) y = 1.0f;      // rounding just below the top of the curve
    return x < 0.0f ? -y : y;
}

// A take playing back is added to the live sound after both have been through
// the limiter (Capture::render), so each can reach the synth's full scale of
// 32000.  The sum is left exactly as it is unless it is louder than the
// louder of the two and than the knee (22400): only that overshoot, where
// peaks of the same sign coincide, is bent over with the limiter's curve into
// the room left below full scale.  So the live sound or the take alone passes
// bit for bit, nothing switches when a take starts or stops, the sum never
// falls as either input rises, and it never goes beyond +/-32000 (or beyond
// the louder input, if that is already further out).
inline int16_t limit_mix16(int32_t a, int32_t b) {
    const int32_t s = a + b;
    const int32_t as = s < 0 ? -s : s;
    int32_t t = (int32_t)(kLimitKnee * 32000.0f);   // 22400
    const int32_t aa = a < 0 ? -a : a, ab = b < 0 ? -b : b;
    if (aa > t) t = aa;
    if (ab > t) t = ab;
    if (as <= t) return (int16_t)s;   // opposite signs, or within the knee: exact
    if (t >= 32000) return (int16_t)(s < 0 ? -t : (t > 32767 ? 32767 : t));
    const float w = (float)(32000 - t);
    // Only the bent part is rounded (to nearest) in float, then t is added as
    // an integer: near 32000 a float's step is 1/256, and rounding the whole
    // sum there folded back by one LSB (once in 4 billion input pairs; this
    // form is monotonic over all of them, checked exhaustively on the device).
    int32_t y = t + (int32_t)(w * soft_clip((float)(as - t) / w) + 0.5f);
    if (y > 32000) y = 32000;
    return (int16_t)(s < 0 ? -y : y);
}

}  // namespace fr

#endif

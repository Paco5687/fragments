// Lightweight effects.  Each processes a mono float block in place and
// interpolates its coefficients across the block.
#ifndef FRAGMENTS_AUDIO_FX_H
#define FRAGMENTS_AUDIO_FX_H

#include <math.h>
#include <string.h>

#include "audio/tables.h"

namespace fr {

// --- parameter mappings (0..1 -> real units), shared with the UI readouts ----
inline float map_attack_seconds(float v) { return 0.001f * powf(2000.0f, v); }   // 1 ms .. 2 s
inline float map_release_seconds(float v) { return 0.005f * powf(800.0f, v); }   // 5 ms .. 4 s
inline float map_glide_seconds(float v) { return 0.010f * powf(50.0f, v); }      // 10 ms .. 0.5 s
inline float map_cutoff_hz(float v) { return 80.0f * powf(150.0f, v); }          // 80 Hz .. 12 kHz
inline float map_delay_seconds(float v) { return 0.030f * powf(33.333f, v); }    // 30 ms .. 1 s
inline float map_delay_feedback(float v) { return v * 0.9f; }                    // capped for safety
inline float map_drive_gain(float v) { return 1.0f + v * v * 24.0f; }            // 1 .. 25

// --- saturation --------------------------------------------------------------
class Drive {
public:
    Drive() : gain_(1.0f), wet_(0.0f), dx_(0.0f), dy_(0.0f) {}
    void reset() { gain_ = 1.0f; wet_ = 0.0f; dx_ = dy_ = 0.0f; }
    void process(float* x, unsigned n, float amount) {
        // The saturator is never switched in or out: below 5 % it is blended
        // in gradually, so DRIVE at 0 is exactly the dry signal and nothing
        // steps as it rises.
        const float target = map_drive_gain(amount);
        const float wet_target = amount >= 0.05f ? 1.0f : (amount <= 0.0f ? 0.0f : amount / 0.05f);
        if (wet_target == 0.0f && wet_ == 0.0f) { gain_ = target; dx_ = dy_ = 0.0f; return; }
        const float inv_n = 1.0f / (float)n;
        const float d = (target - gain_) * inv_n, dw = (wet_target - wet_) * inv_n;
        // Saturating an asymmetric wave (a pulse, a rotted NAND page) makes
        // DC, up to 3 % of full scale; a 5 Hz blocker (at 44.1 kHz) takes it
        // out here, before the delay's feedback could multiply it.
        const float r = 0.99929f;
        float g = gain_, w = wet_, dx = dx_, dy = dy_;
        for (unsigned i = 0; i < n; ++i) {
            g += d;
            w += dw;
            // makeup keeps the loudness roughly constant as drive rises
            const float y = soft_clip(x[i] * g) * (1.0f / sqrtf(g));
            const float yb = y - dx + r * dy;
            dx = y;
            dy = yb;
            x[i] += (yb - x[i]) * w;
        }
        if (!(fabsf(dy) < 1e6f) || !(fabsf(dx) < 1e6f)) dx = dy = 0.0f;
        gain_ = target;
        wet_ = wet_target;
        dx_ = dx;
        dy_ = dy;
    }
private:
    float gain_, wet_, dx_, dy_;
};

// --- resonant low-pass (state-variable, trapezoidal integration) ----------------
class LowPass {
public:
    LowPass() : ic1_(0), ic2_(0), a1_(0), a2_(0), a3_(0), primed_(false) {}
    void reset() { ic1_ = ic2_ = 0.0f; primed_ = false; }
    void process(float* x, unsigned n, float cutoff_hz, float reso, float rate) {
        if (cutoff_hz > rate * 0.45f) cutoff_hz = rate * 0.45f;
        const float g = tanf((float)M_PI * cutoff_hz / rate);
        const float k = 2.0f * (1.0f - 0.96f * reso);  // 1/Q, never quite self-oscillating
        const float a1 = 1.0f / (1.0f + g * (g + k));
        const float a2 = g * a1;
        const float a3 = g * a2;
        if (!primed_) { a1_ = a1; a2_ = a2; a3_ = a3; primed_ = true; }
        const float inv_n = 1.0f / (float)n;
        const float d1 = (a1 - a1_) * inv_n, d2 = (a2 - a2_) * inv_n, d3 = (a3 - a3_) * inv_n;
        float c1 = a1_, c2 = a2_, c3 = a3_;
        float ic1 = ic1_, ic2 = ic2_;
        for (unsigned i = 0; i < n; ++i) {
            c1 += d1; c2 += d2; c3 += d3;
            const float v3 = x[i] - ic2;
            const float v1 = c1 * ic1 + c2 * v3;
            const float v2 = ic2 + c2 * ic1 + c3 * v3;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;
            x[i] = v2;
        }
        ic1_ = ic1; ic2_ = ic2;
        a1_ = a1; a2_ = a2; a3_ = a3;
    }
private:
    float ic1_, ic2_;
    float a1_, a2_, a3_;
    bool primed_;
};

// --- feedback delay ----------------------------------------------------------
// The delay time glides (tape style) instead of jumping, and the feedback path
// is gently low-passed so repeats darken as they fade.
class Delay {
public:
    enum { kSize = 65536, kMask = kSize - 1 };  // 1.48 s at 44.1 kHz
    Delay() : buf_(NULL), w_(0), offset_(4410.0f), damp_(0.0f), fb_(0.0f), mix_(0.0f) {}
    void set_buffer(float* buf) { buf_ = buf; }   // kSize floats, owned by the caller
    void clear() { if (buf_) memset(buf_, 0, kSize * sizeof(float)); damp_ = 0.0f; }
    void process(float* x, unsigned n, float delay_samples, float feedback, float mix) {
        if (delay_samples < 16.0f) delay_samples = 16.0f;
        if (delay_samples > (float)(kSize - 8)) delay_samples = (float)(kSize - 8);
        const float inv_n = 1.0f / (float)n;
        const float dfb = (feedback - fb_) * inv_n, dmix = (mix - mix_) * inv_n;
        float fb = fb_, mx = mix_, off = offset_, damp = damp_;
        unsigned w = w_;
        for (unsigned i = 0; i < n; ++i) {
            fb += dfb; mx += dmix;
            off += (delay_samples - off) * 0.0004f;
            float pos = (float)w - off;
            if (pos < 0.0f) pos += (float)kSize;
            const unsigned ip = (unsigned)pos;
            const float frac = pos - (float)ip;
            const float a = buf_[ip & kMask], b = buf_[(ip + 1) & kMask];
            const float d = a + (b - a) * frac;
            damp += (d - damp) * 0.45f;
            const float in = x[i];
            buf_[w] = in + damp * fb;
            w = (w + 1) & kMask;
            x[i] = in + d * mx;
        }
        fb_ = feedback; mix_ = mix; offset_ = off; damp_ = damp; w_ = w;
    }
private:
    float* buf_;
    unsigned w_;
    float offset_, damp_, fb_, mix_;
};

// --- stereo chorus -----------------------------------------------------------
// One short delay line read by two slowly moving taps, a quarter cycle apart:
// this is what turns the mono voice into a stereo image.
class Chorus {
public:
    enum { kSize = 2048, kMask = kSize - 1 };
    Chorus() : buf_(NULL), w_(0), lfo_(0), dl_(480.0f), dr_(480.0f), mix_(0.0f) {}
    void set_buffer(float* buf) { buf_ = buf; }   // kSize floats
    void clear() { if (buf_) memset(buf_, 0, kSize * sizeof(float)); }
    void process(const float* in, float* left, float* right, unsigned n, float amount, float rate) {
        lfo_ += (uint32_t)(0.55f * 4294967296.0f / rate) * n;
        const float base = 0.011f * rate, depth = 0.0032f * rate * (0.35f + 0.65f * amount);
        const float tl = base + depth * sine_lookup(lfo_);
        const float tr = base + depth * sine_lookup(lfo_ + 0x40000000u);
        const float target_mix = amount * 0.9f;
        const float inv_n = 1.0f / (float)n;
        const float ddl = (tl - dl_) * inv_n, ddr = (tr - dr_) * inv_n, dmix = (target_mix - mix_) * inv_n;
        float dl = dl_, dr = dr_, mix = mix_;
        unsigned w = w_;
        for (unsigned i = 0; i < n; ++i) {
            dl += ddl; dr += ddr; mix += dmix;
            const float x = in[i];
            buf_[w] = x;
            float pl = (float)w - dl, pr = (float)w - dr;
            if (pl < 0.0f) pl += (float)kSize;
            if (pr < 0.0f) pr += (float)kSize;
            const unsigned il = (unsigned)pl, ir = (unsigned)pr;
            const float frac_l = pl - (float)il, frac_r = pr - (float)ir;
            const float cl = buf_[il & kMask] + (buf_[(il + 1) & kMask] - buf_[il & kMask]) * frac_l;
            const float cr = buf_[ir & kMask] + (buf_[(ir + 1) & kMask] - buf_[ir & kMask]) * frac_r;
            const float norm = 1.0f / (1.0f + 0.5f * mix);
            left[i] = (x + mix * cl) * norm;
            right[i] = (x + mix * cr) * norm;
            w = (w + 1) & kMask;
        }
        dl_ = tl; dr_ = tr; mix_ = target_mix; w_ = w;
    }
private:
    float* buf_;
    unsigned w_;
    uint32_t lfo_;
    float dl_, dr_, mix_;
};

// --- reverb ------------------------------------------------------------------
// A small feedback delay network: two input diffusers, then four delay lines
// that feed each other through a lossless mixing matrix, with a little
// high-frequency damping in each loop.  Stereo comes from tapping different
// lines for left and right.  Cheap, dense enough, and never unstable because
// every loop gain is below one.
class Reverb {
public:
    enum { kLines = 4, kLineSize = 4096, kLineMask = kLineSize - 1, kApSize = 512, kApMask = kApSize - 1 };
    Reverb() : w_(0), last_amount_(-1.0f), wet_(0.0f), wet_target_(0.0f) {
        for (int i = 0; i < kLines; ++i) { line_[i] = NULL; lp_[i] = 0.0f; g_[i] = 0.0f; }
        ap_[0] = ap_[1] = NULL;
    }
    // buf must hold kLines * kLineSize + 2 * kApSize floats
    void set_buffer(float* buf) {
        for (int i = 0; i < kLines; ++i) line_[i] = buf + i * kLineSize;
        ap_[0] = buf + kLines * kLineSize;
        ap_[1] = ap_[0] + kApSize;
    }
    static unsigned buffer_floats() { return kLines * kLineSize + 2 * kApSize; }
    void clear() {
        if (line_[0]) memset(line_[0], 0, buffer_floats() * sizeof(float));
        for (int i = 0; i < kLines; ++i) lp_[i] = 0.0f;
    }
    void process(float* left, float* right, unsigned n, float amount, float rate) {
        static const int kLen[kLines] = {1553, 2053, 2671, 3181};   // 35..72 ms, mutually prime
        static const int kApLen[2] = {149, 421};
        if (amount != last_amount_) {
            last_amount_ = amount;
            const float rt60 = 0.8f + 3.4f * amount;                // seconds
            for (int i = 0; i < kLines; ++i)
                g_[i] = powf(10.0f, -3.0f * (float)kLen[i] / (rt60 * rate));
            wet_target_ = amount * (0.25f + 0.45f * amount);
        }
        float wet = wet_;
        const float dwet = (wet_target_ - wet_) / (float)n;
        unsigned w = w_;
        float lp0 = lp_[0], lp1 = lp_[1], lp2 = lp_[2], lp3 = lp_[3];
        for (unsigned i = 0; i < n; ++i) {
            wet += dwet;
            float x = (left[i] + right[i]) * 0.25f;
            // two all-pass diffusers smear the input so echoes are not discrete
            for (int a = 0; a < 2; ++a) {
                const float d = ap_[a][(w - kApLen[a]) & kApMask];
                const float y = d - 0.6f * x;
                ap_[a][w & kApMask] = x + 0.6f * y;
                x = y;
            }
            const float o0 = line_[0][(w - kLen[0]) & kLineMask];
            const float o1 = line_[1][(w - kLen[1]) & kLineMask];
            const float o2 = line_[2][(w - kLen[2]) & kLineMask];
            const float o3 = line_[3][(w - kLen[3]) & kLineMask];
            lp0 += (o0 - lp0) * 0.55f; lp1 += (o1 - lp1) * 0.55f;
            lp2 += (o2 - lp2) * 0.55f; lp3 += (o3 - lp3) * 0.55f;
            const float f0 = lp0 * g_[0], f1 = lp1 * g_[1], f2 = lp2 * g_[2], f3 = lp3 * g_[3];
            const float s = 0.5f * (f0 + f1 + f2 + f3);     // Householder reflection
            line_[0][w & kLineMask] = x + f0 - s;
            line_[1][w & kLineMask] = x + f1 - s;
            line_[2][w & kLineMask] = x + f2 - s;
            line_[3][w & kLineMask] = x + f3 - s;
            left[i] += wet * (o0 + o2);
            right[i] += wet * (o1 + o3);
            ++w;
        }
        w_ = w;
        wet_ = wet_target_;
        lp_[0] = lp0; lp_[1] = lp1; lp_[2] = lp2; lp_[3] = lp3;
    }
private:
    float* line_[kLines];
    float* ap_[2];
    unsigned w_;
    float lp_[kLines], g_[kLines];
    float last_amount_, wet_, wet_target_;
};

}  // namespace fr

#endif

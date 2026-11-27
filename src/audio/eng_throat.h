// THROAT: overtone singing under one finger.
//
// A band-limited glottal sawtooth (the drone at the touched note) through a
// small vocal tract: a drone low-pass, a first formant, a third formant and a
// very narrow "whistle" formant locked onto an exact integer harmonic of the
// drone, so sweeping OVERTON plays the natural harmonic series in tune
// (Tuvan sygyt).  GROWL runs a logistic map once per glottal cycle and walks
// the vocal folds down the period-doubling route: the kargyraa octave drop,
// a second drop, chaos (vocal fry) and the period-3 window.
//
//   A OVERTON  which harmonic (3..16) the whistle sits on; a vowel glide at low FOCUS
//   B FOCUS    open vowel drone -> piercing, glassy whistle
//   C GROWL    clean -> rough -> octave down -> two octaves -> chaos -> period 3 -> chaos
//
// The whistle drifts slowly on the side signal (has_side() is true).
// Design: docs/module/throat.md.
#ifndef FRAGMENTS_AUDIO_ENG_THROAT_H
#define FRAGMENTS_AUDIO_ENG_THROAT_H

#include "audio/engine.h"

namespace fr {

class ThroatEngine : public SoundEngine {
public:
    ThroatEngine();
    virtual bool init(float rate, unsigned max_frames);
    virtual void reset(float rate);
    virtual void render(float* out, float* side, unsigned n, const EngineBlock& b);
    virtual bool has_side() const { return true; }

private:
    // 2-pole resonator, y = b0*x + a1*y1 - a2*y2, unity gain at its peak.
    struct Res {
        float y1, y2, a1, a2, b0;
    };
    enum { kWave = 256, kGridW = 32, kGridH = 16, kLadder = 32 };

    void prepare_tables(float rate);
    void scope_curve(float f0, int i0, int i1);
    void publish_scope(float f0, float sub2, float sub3, float sub4, float growl);
    float tract_mag(float c, float s) const;   // |tract| at z^-1 = c - js (end-of-block settings)

    float rate_, table_rate_;

    // glottal source
    uint32_t phase_;
    int32_t jit_;
    float x_;                 // logistic state
    float amp_t_, g_, abar_, p2_;
    float amp_h1_, amp_h2_;   // the last two cycles' amplitudes before the period-4 emphasis
    Lcg breath_;
    // period-2, -3 and -4 strength of the cycle amplitudes (for the scope)
    unsigned cyc_;
    float e2_, e3r_, e3i_, e4r_, e4i_;

    // tract
    float lp_, lp_k_;
    Res f1_, w1_, w2_, f3_;   // w1_ and w2_ share coefficients (cascade)
    float h_cur_;
    int h_sel_;
    bool primed_;
    // the last block's end values: a block that starts elsewhere is a silent
    // voice the synth has re-aimed (see render())
    bool seen_;
    uint32_t last_inc1_;
    float last_a1_, last_b1_, last_c1_;
    float gd_, g1_, gw_, g3_, sg_;
    uint32_t side_lfo_;
    uint32_t waver_lfo_[3];   // the whistle's slow formant and level waver
    float trim_, trim_pk_;    // output trim against the extreme corners' peaks (1 = none),
                              // and the last block's peak before the trim

    // scope
    unsigned scope_count_;
    int scope_col_tick_, grid_col_;
    int stage_;                         // 0 idle, 1..4 curve quarters, 5 publish
    int needle_col_;                    // the wave column that holds the whistle's peak
    float peak_;
    float vis_env_;
    float cos1_[kWave], sin1_[kWave];   // e^{-jw} for each wave column (log axis)
    float freq_[kWave], mags_[kWave];
    float hist_[kGridW * kGridH];       // piano roll, column-major ring
    ScopeData sd_;
};

}  // namespace fr

#endif

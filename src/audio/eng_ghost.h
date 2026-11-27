// GHOST: notes made of nothing.  The pitch you hear is never physically there.
//
// The tone is one closed-form band (Moorer's discrete summation formula, no
// oscillator bank): partials at (n + k + s) * f0 for k = 0, 1, 2 ..., each a
// times the one below it, and no energy at all below harmonic n.  The ear
// supplies the missing fundamental from the partials' spacing (the residue
// pitch), so the note keeps its pitch -- and a low note keeps its weight on a
// speaker that cannot play bass -- with nothing there.
//
//   A LIFT    the lowest harmonic present, 1 -> 16 (continuous, capped at 6 kHz / f0):
//             a full reedy tone -> the fundamental drains away -> nasal -> a whistling band
//   B SHIFT   every partial moved by s * f0, with plateaus at s = 0, 0.5 and 1:
//             harmonic -> bell (the pitch seems to bend) -> the phantom octave below
//             (odd harmonics of f0/2) -> bell -> harmonic again, one partial higher
//   C VANISH  0 -> 0.5: the right ear's tone turns in phase from 0 to 180 degrees
//             (both ears keep the whole tone) while diotic noise rises: N0 S-pi;
//             0.5 -> 1: the tone gives way to Huggins dichotic noise (white noise
//             left, the same noise all-passed right)
//
// VANISH lives in the side signal (has_side() is true): on a summing speaker
// the voice dissolves into wind, on headphones it moves inside the head and
// ends as a faint pitch in noise that is flat in both ears.  The pad shows a
// scrolling harmonic ladder with a dotted "ghost line" where the heard note
// is, and the residue waveform (a fast carrier inside a once-per-period
// envelope).  Design: docs/module/ghost.md.
#ifndef FRAGMENTS_AUDIO_ENG_GHOST_H
#define FRAGMENTS_AUDIO_ENG_GHOST_H

#include "audio/engine.h"

namespace fr {

class GhostEngine : public SoundEngine {
public:
    GhostEngine();
    virtual bool init(float rate, unsigned max_frames);
    virtual void reset(float rate);
    virtual void render(float* out, float* side, unsigned n, const EngineBlock& b);
    virtual bool has_side() const { return true; }

private:
    enum {
        kHist = 4096,         // the tone's recent history, for the picture's wave (two periods down to 38 Hz)
        kGridW = 32,          // ladder columns (one per picture, ~1 s of scroll)
        kGridH = 16,          // ladder rows: harmonics 1 (bottom) .. 16 (top)
        kDots = 24,           // the ghost line
        kStages = 3           // Huggins all-pass stages at fH, 2 fH, 3 fH
    };
    // Second-order all-pass, direct form I: y = a2*(x - y2) + a1*(x1 - y1) + x2.
    // w is its weight in the chain: a stage that leaves the band (above
    // 1.6 kHz) fades out over 256 samples instead of being cut.
    struct AllPass {
        float x1, x2, y1, y2, a1, a2, w;
    };

    void design_stages(float f0, unsigned n, bool snap, float* w_end);
    void publish_scope(uint32_t inc);

    float rate_;
    bool primed_;
    // The last block's end values.  The synth starts each block where the last
    // one ended, and jumps only while the voice is silent (below 1e-4), so a
    // block that starts elsewhere is a voice the synth re-aimed in silence.
    uint32_t prev_inc_;
    float prev_a_, prev_b_, prev_c_;

    // the tone
    uint32_t phi_;            // note phase
    uint32_t psi_;            // shift phase (advances at s * f0)
    uint32_t sinc_;           // shift increment at the end of the last block
    int na_;                  // first harmonic of the lower of the two crossfaded bands
    float L_;                 // LIFT position (lowest harmonic, continuous) at the end of the last block
    float a_, g_;             // decay ratio and gain at the end of the last block
    float s_;                 // SHIFT at the end of the last block (for the picture)
    bool muted_;              // the whole band is above the anti-aliasing limit

    // VANISH
    float v_;                 // VANISH at the end of the last block
    float tm_, ts_;           // gains: tone -> mid, tone -> side
    float qm_, qs_;           //        quadrature band -> mid, -> side (the right ear's phase turn)
    float gA_, gB_;           //        noise, all-passed noise
    bool noisy_;              // the noise path ran in the last block
    Lcg rng_;
    AllPass ap_[kStages];
    int oct_;                 // octave fold of the Huggins centre (with hysteresis)
    float fh_;                // the Huggins centre the coefficients were designed for
    unsigned since_design_;   // samples since the coefficients were last designed

    // per-block constants that depend only on the block length
    unsigned kn_;
    float k_vis_att_, k_vis_rel_, k_park_;
    float lift_a_, lift_l_;   // the last LIFT value and its 1 + 15 A^1.3 (powf only when LIFT moves)

    // the picture
    float hist_[kHist];
    unsigned hist_pos_;
    unsigned scope_count_;
    int grid_col_;
    float vis_env_;
    float ladder_[kGridW * kGridH];   // column-major ring of ladder columns
    Lcg scope_rng_;
    ScopeData sd_;
};

}  // namespace fr

#endif

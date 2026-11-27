// SPIRAL: a playable Shepard-Risset staircase.
//
// A ladder of ten sine partials a fixed interval apart (the STACK spacing)
// glides under a raised-cosine window over log frequency.  Partials enter
// silently at the bottom of the window and leave silently at the top, so the
// ladder can rise or fall forever (Shepard 1964, Risset's endless glissando,
// Tenney's 'For Ann (rising)').  The ladder always sits on the played pitch
// plus whole spacings plus the climb phase; with CLIMB centred the phase
// glides back to a whole step, which restores the played pitch class exactly,
// so every note stays in key.
//
//   A CLIMB  bipolar: the centre 16 % of the fader (0.42..0.58) is still;
//            above it the ladder rises forever, below it falls forever
//            (quadratic, up to an octave a second); rested in the centre, it
//            glides back into key
//   B STACK  the spacing, 12 down to 3 semitones, with soft detents on every
//            integer: octave, major 7th, minor 7th (whole-tone), major 6th
//            (diminished 7th), minor 6th (augmented), fifth, tritone, fourth,
//            major 3rd, minor 3rd; microtonal clouds in between
//   C HELIX  the window: wide and fixed on G4 (0, the pitch circle: every
//            octave of the pad sounds alike) -> narrow and on the played note
//            (1, an ordinary focused tone)
//
// Partials pan across the head as they climb (has_side() is true).  The pad
// shows the barber pole as a scrolling spectrogram and the pitch spiral with
// one spike per sounding partial.  Design: docs/module/spiral.md.
#ifndef FRAGMENTS_AUDIO_ENG_SPIRAL_H
#define FRAGMENTS_AUDIO_ENG_SPIRAL_H

#include "audio/engine.h"

namespace fr {

class SpiralEngine : public SoundEngine {
public:
    SpiralEngine();
    virtual bool init(float rate, unsigned max_frames);
    virtual void reset(float rate);
    virtual void render(float* out, float* side, unsigned n, const EngineBlock& b);
    virtual bool has_side() const { return true; }

    // (public: the helpers in eng_spiral.cpp size their arrays from these)
    enum {
        kSlots = 10,          // partials in the ladder
        kLanes = 12,          // kSlots rounded up to whole 4-lane vectors
        kChunk = 256,         // samples per pass of the vector path (its scratch size)
        kGridW = 32, kGridH = 16,
        kSpiralPts = 200      // points along the drawn spiral (plus 3 per spike)
    };

private:
    void publish_scope(float P, float Cc, float S, float h, float q);

    float rate_;

    // the ladder: slot k sits at window position x = (k + psi_) mod kSlots
    uint32_t ph_[kSlots], inc_[kSlots];
    float amp_[kSlots], samp_[kSlots];   // mid and side gains at the end of the last block
    float x_prev_[kSlots];               // window position at the end of the last block
    float slot_p_[kSlots];               // pitch (MIDI) at the end of the last block
    float phi_;                          // climb phase in spacings, [0, kSlots)
    float psi_;                          // the slots' offset in the window, phi_ + u_ + kSlots/2, [0, kSlots)
    float u_;                            // the note's distance from the window's centre, in spacings (rate-limited)
    unsigned rest_;                      // samples CLIMB has rested in its dead band (up to the settle delay)
    bool primed_;                        // false after reset() or a note from silence: nothing to ramp from
    float last_p1_, last_a1_, last_b1_, last_c1_;   // the last block's end values (a note from silence: see render)
    float ms_[2 * kChunk];               // vector path: summed mid and side, interleaved

    // picture
    float vis_env_;
    unsigned scope_count_;
    int grid_col_, grid_tick_;
    float hist_[kGridW * kGridH];        // spectrogram ring, column-major, bottom row first
    float spiral_l32_[kSpiralPts];       // ln(sin^2) / 32 of the window along the drawn spiral
    ScopeData sd_;
};

}  // namespace fr

#endif

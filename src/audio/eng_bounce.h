// BOUNCE: a ball bouncing on a table that vibrates at the note.
//
// The bouncing-ball map (Tufillaro, Holmes), the laboratory example of
// period doubling, run at audio rate.  The table moves as sin(table phase)
// at the played pitch; a ball falls under gravity onto it and bounces with
// restitution e.  Everything is dimensionless (heights in table amplitudes,
// time in table radians), so the behaviour is the same at every note.
// Impacts lock to the table's phase: periodic orbits give exact f0/n
// undertones, chaotic orbits a rough growl.  Every note drops a fresh ball
// (a 'tok-tok-tktk' settling attack), and the system is multistable.
//
//   A SHAKE    shaking strength Gamma = 0.7 * 14.3^A (0.7..10): resting hum,
//              chatter, undertone windows (an octave down, an octave and a
//              fifth down) between chaotic growl, wild at the top
//   B ELASTIC  restitution e = 0.2 + 0.72 * B: clay ball .. superball; long
//              flights, more chaos, a free bouncing rhythm on low notes
//   C SKIN     what you hear: felt (the ball's flight itself) -> wood (the
//              impacts as a low-passed click train) -> steel (the impacts
//              ringing three modes of a metal table at f0 x {1, 2.76, 5.40})
//
// A note that follows a different note gets the first ball (released at
// table phase 0), so it always lands the same way at the same settings;
// playing the same note again, even after a silence, drops the next ball of a
// fixed sequence, to try the other attractors.
//
// The pad shows the stroboscopic picture: the table surface standing still,
// the ball's trajectory over a window of whole table cycles (one period of
// the impact pattern when there is one), and the Poincare section of the
// impacts (phase x strength).  Mono (has_side() false).
// Design: docs/module/bounce.md.
#ifndef FRAGMENTS_AUDIO_ENG_BOUNCE_H
#define FRAGMENTS_AUDIO_ENG_BOUNCE_H

#include "audio/engine.h"

namespace fr {

class BounceEngine : public SoundEngine {
public:
    BounceEngine();
    virtual bool init(float rate, unsigned max_frames);
    virtual void reset(float rate);
    virtual void render(float* out, float* side, unsigned n, const EngineBlock& b);

private:
    enum {
        kModes = 3,
        kHistPerCycle = 32,     // ball heights recorded per table cycle (phase-locked)
        kHist = 1024,           // 32 table cycles of history
        kImpRing = 64,          // recent strong impacts (period detection)
        kGridW = 32, kGridH = 16
    };

    void clear_voices();
    float impact(float I, double t, uint32_t p);
    bool airborne(uint32_t ph0, uint32_t p_end, float gam) const;
    int detect_period(double t_now) const;
    void publish_scope(double t_now);

    float rate_;
    uint32_t prev_inc1_;        // the last block's end increment, as given (0 after reset)

    // the table and the ball
    uint32_t phase_;            // table phase, 2^32 = one cycle
    uint32_t cycles_;           // whole table cycles since reset (wraps)
    bool stuck_;                // resting on the table
    float y_, v_, h_;           // height and velocity (table amplitudes, per radian), gap above the table
    bool drop_pending_;         // a new ball waits for the table to pass drop_phase_
    bool drop_now_;             // ... or joins at once the flight of one released at its last passage
    uint32_t drop_phase_;
    int last_note_;             // survive reset(): re-strikes walk through the drop sequence
    uint32_t strikes_;

    // impacts
    float ibar_;                // running mean impact strength
    double t_last_;             // time of the last impact (table cycles)
    float ivl_;                 // smoothed impact interval (table cycles)
    float pend_;                // impulse share left for the next sample

    // felt voice: the gap, one sample late (room for the polyBLAMP), high-passed and peak-normalised
    float hq_, hp_, pkf_;
    float gsp_;                 // felt gain against sub-audio rumble when impacts are sparse
    // wood voice: impulses through a two-pole low-pass, DC-blocked, peak-limited
    float lp1_, lp2_, dcb_, pkw_;
    // steel voice: three resonators driven by the impulses, peak-limited
    float ry1_[kModes], ry2_[kModes], pks_;
    float ox1_, ox2_, oy1_, oy2_;       // the output's 25 Hz high-pass (2nd-order Butterworth)
    float hb0_, hb1_, ha1_, ha2_;       //   its coefficients (b2 = b0), set in reset()
    float r_[kModes], g_[kModes];   // pole radius and input gain of each mode (T60 0.6 / (1 + j) s)
    bool felt_on_, wood_on_, steel_on_;

    // picture
    float hist_[kHist];         // ball height at every 1/32 table cycle
    uint32_t hpos_;             // entries written (32 per cycle, phase-aligned)
    double imp_t_[kImpRing];    // strong impacts: time (cycles) and strength
    float imp_i_[kImpRing];
    unsigned imp_n_;
    float hits_[kGridW * kGridH];   // impacts since the last picture, per (phase, strength) cell
    float glow_[kGridW * kGridH];   // the Poincare section as shown (x0.92 per picture)
    unsigned scope_count_;
    int shown_p_, cand_p_, cand_n_;   // the period the picture shows, and a candidate waiting to replace it
    ScopeData sd_;
};

}  // namespace fr

#endif

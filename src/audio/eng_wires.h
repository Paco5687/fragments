// WIRES: an Aeolian harp under one finger.
//
// Three waveguide wires tuned to the note (+-2.9 cents apart) are blown by a
// simulated wind.  Each wire's wake is a van der Pol oscillator shedding
// vortices at the Strouhal frequency (WIND, in harmonic numbers of the note);
// it is driven by the string's acceleration at the wake point and drives the
// string back through the lift, so it locks onto one of the string's
// harmonics (lock-in), the standard wake-oscillator model of singing cables.
// The wires climb the overtone series in jumps as the wind rises, cling to a
// harmonic when it falls again (hysteresis), flip harmonics in gusts and
// sing harmonic chords when their gauges differ.  Above MIDI 89 the voice
// crossfades to a whistle, as the waveguide gets too short to be reliable.
// The three wires run as the lanes of one NEON vector (a scalar loop that
// computes the same operations in the same order is the portable fallback).
//
//   A WIND   shedding rate: harmonic 1 (your note) .. 12, soft staircase,
//            fewer harmonics at high notes (shedding stays below 5.7 kHz)
//   B GUSTS  random gusts, plus the instrument's own loudness 6 s ago
//            (from the memory ring, once it holds 6 s)
//   C GAUGE  shedding ratios 1:1:1 -> 1:1.41:1.89, stereo spread +-0.6
//
// The pad shows the loudest wire's standing wave (stroboscopic, so its k
// lobes vibrate slowly), the vortex street behind the wires (ragged when the
// wake is not locked) and the harmonic staircase of the last three seconds.
// Stereo (has_side() is true).  Design: docs/module/wires.md.
#ifndef FRAGMENTS_AUDIO_ENG_WIRES_H
#define FRAGMENTS_AUDIO_ENG_WIRES_H

#include "audio/engine.h"

namespace fr {

class WiresEngine : public SoundEngine {
public:
    WiresEngine();
    virtual ~WiresEngine();
    virtual bool init(float rate, unsigned max_frames);
    virtual void reset(float rate);
    virtual void render(float* out, float* side, unsigned n, const EngineBlock& b);
    virtual bool has_side() const { return true; }
    virtual void set_memory(const MemoryRing* m) { mem_ = m; }

private:
    enum {
        kWires = 3,
        kLineBits = 11, kLine = 1 << kLineBits, kMask = kLine - 1,   // 2048 floats: C1 needs 1349
        kChunk = 256,                 // samples per inner pass (longer blocks are split)
        kLiftStep = 32,               // the lift is updated every 32 samples of the clock
        kEtaBits = 10, kEta = 1 << kEtaBits,   // allpass coefficients over frac 0.5..1.5
        kWave = 256, kGridW = 32, kGridH = 16,
        kVortices = 8, kVortexDots = 6       // per row; two rows: 96 dots
    };

    WiresEngine(const WiresEngine&);
    WiresEngine& operator=(const WiresEngine&);

    struct Mix {             // one block's output-stage settings
        float pan1, pan2;    // the side gains of wires 1 and 2
        float rel;           // peak follower release per sample
        float dxf;           // wires -> whistle crossfade step per sample
        float ba1, ba2, bb0, breath;   // the whistle's breath band-pass and level
        bool whistle;
    };

    float memory_pressure(unsigned n);
    void lift_update(bool gate);
    void run_wires(unsigned off, unsigned m, bool noisy);
    void whistle(unsigned m, const Mix& p);
    float mix(float* o, float* s, unsigned m, const Mix& p, float* xf, float* pk);
    void count_crossings(unsigned m, uint32_t clock0);
    void publish_scope(float f0, float gain, bool whistle_only);

    float rate_;
    const MemoryRing* mem_;
    float* lines_;           // kWires x (neck, bridge) x kLine, from init()
    unsigned w_;             // write index, shared by all six lines
    bool primed_;            // false until the first block after reset()
    uint32_t last_inc1_;     // the last block's end pitch and macros (a snap means a new start)
    float last_a1_, last_b1_, last_c1_;
    bool last_gate_;         // the last block's gate (a note after a release may find the wires silent)
    bool dirty_;             // the lines hold something (reset() clears them)

    // ---- per wire (index 3 is padding) ----
    float apy_[4];           // Thiran allpass (nut side) output state (its input is re-read)
    float lpz_[4];           // loss low-pass (bridge side)
    float q_[4], u_[4];      // the wake: van der Pol oscillator
    float vprev_[4];         // string velocity at the wake, last sample
    float e_[4];             // smoothed vs^2 (lift saturation)
    float lift_[4];          // injection gain (ramped on the 32-sample lift grid)
    int32_t lnm_[4];         // neck round trip minus 0.5, Q16.16 (end of the last block)
    int32_t lb_[4];          // bridge round trip in samples (the wake point)
    bool walk_[4];           // the wake point is walking back to its place
    float wind_[4];          // each wake's shedding rate (harmonic numbers)
    float nsamp_[4];         // each wire's period in samples (for the picture)
    // per block (dlift_: per 32-sample lift step)
    float c2_[4], epsc_[4], ac_[4], nrho_[4], dlift_[4];
    int32_t dln_[4];
    float s2_[4];            // sum of vs^2 in the current 32-sample step

    // ---- engine ----
    int burst_;              // samples of trigger noise left
    float gate_lvl_;         // 1 while held, ramps to 0 over 50 ms after release
    float energy_k_;         // the energy follower's coefficient per lift step
    Lcg rng_;                // the gusts (their sequence never depends on block sizes)
    Lcg noise_rng_;          // trigger noise and the whistle's breath
    float gust_, gust_tgt_;  // the gust at its last target change, and the target
    uint32_t gust_t0_;       // clock time of the last target change
    uint32_t gust_next_;     // clock time of the next one
    float mem_pow_, mem_mean_;   // loudness 6 s ago (power, per sample) and its long-term mean (rms)
    float mem_k_;            // the loudness follower's coefficient per sample
    float pk_;               // output peak follower
    float pk_rel_;           // its release per sample (0.5 s)
    // whistle (above MIDI 89)
    uint32_t wph_[3], winc_[3];
    int wk_[3];              // each partial's harmonic, with hysteresis
    float bp_y1_, bp_y2_, bp_x1_, bp_x2_;   // breath band-pass
    float xf_;               // wires -> whistle crossfade reached

    // ---- scratch, one chunk ----
    float xb_[kChunk * 4];   // each wire's output, interleaved by 4
    float noise_[kChunk * 4];
    float qs_[kChunk * 4];   // the wakes, for the zero-crossing counter
    float wm_[kChunk], ws_[kChunk];   // the whistle's mid and side
    float eta_tab_[kEta];

    // ---- picture ----
    unsigned scope_count_;   // samples since the last picture
    unsigned frame_pos_;     // samples in the picture's current frame
    uint32_t clock_;         // the crossing counters' clock (samples, wraps)
    int cross_n_[3];         // rising crossings of each wake in its window
    uint32_t cross_first_[3], cross_last_[3];
    uint32_t qsign_[3];      // Schmitt trigger state (armed)
    float hrate_[3];         // each wake's last measured rate (harmonic numbers)
    float xb2_[3];           // sum of xb^2 over the frame
    float strobe_x_;         // stroboscopic read offset (samples)
    float strobe_ph_;        // the same as a phase, for the whistle's drawn wire
    float wave_pk_;
    float street_x_, spin_;
    float vis_env_;
    int col_tick_, grid_col_;
    float hist_[kGridW * kGridH];
    ScopeData sd_;
};

}  // namespace fr

#endif

// FROST: self-writing wave RAM.
//
// One cycle of the waveform is a 64-cell coupled map lattice (Kaneko 1984):
// once per note cycle every cell is folded through the sine map
// x -> sin(b*x), blurred with its two neighbours (a synchronous update) and
// pulled a little toward a sine template; the new lattice is the next cycle.
// The note crystallizes from a sine into a square, splits into octave-down
// growls (period doubling), frays into pitched chaos inside frozen domains
// and finally boils, while the phase accumulator keeps the pitch exact.
// Each note grows from the instrument's own memory: a note after a pause is
// seeded with one period (of the new note) of the last sound in the memory
// ring, so its domain pattern is a fossil of what was just played; notes
// played legato only perturb the crystal.  The side signal is the difference
// between this cycle and the last: crystals are mono, period doubling and
// chaos spread wide.
//
//   A FOLD   sine-map gain b 0.75..3.8: sine -> hollow square -> period 2 ->
//            period 4 -> chaos in domains -> turbulence
//   B BLUR   neighbour coupling eps 0.03..0.45: hard digital edges and
//            per-cell buzz -> rounded, synchronized, one coherent roar
//   C LEASH  pull toward a sine template (kappa 0.45*C^3): fossils erode,
//            then the note is pinned while the timbre still churns
//
// The pad shows Kaneko's space-time diagram (one lattice generation per row,
// newest on top), the cycle being played, and the return map
// (x_t, x_t+1) of 16 cells over 16 generations.
// Design: docs/module/frost.md.
#ifndef FRAGMENTS_AUDIO_ENG_FROST_H
#define FRAGMENTS_AUDIO_ENG_FROST_H

#include <stdint.h>

#include "audio/engine.h"

namespace fr {

class FrostEngine : public SoundEngine {
public:
    FrostEngine();
    virtual bool init(float rate, unsigned max_frames);
    virtual void reset(float rate);
    virtual void render(float* out, float* side, unsigned n, const EngineBlock& b);
    virtual bool has_side() const { return true; }
    virtual void set_memory(const MemoryRing* m) { mem_ = m; }

    enum {
        kCells = 64,       // one cycle of the waveform
        kRows = 16,        // space-time diagram: generations shown
        kCols = 32,        //   cells shown per generation (every other cell)
        kMapCells = 16     // return map: cells per generation (every fourth)
    };

private:
    bool memory_snippet(float f0, float* m) const;
    bool recently_silent() const;
    void make_fossil(float pitch, float f0, float* m) const;
    void seed(float pitch, float f0, float bm, float eps, float kap, bool snap);
    void perturb(float pitch, float f0);
    static void params(float a, float bl, float c, float* bm, float* eps, float* kap);
    float lattice_step(float bm, float eps, float kap);
    void generation(float a, float bl, float c, bool push_row);
    float write_table(float* rd, const float* prev, float mean, float* peak);
    void level(float var, float pk);
    void sanitize();
    void publish_scope();

    float rate_;
    const MemoryRing* mem_;

    // the lattice
    float xb_[kCells + 2];         // the lattice, x_ = xb_ + 1 (xb_[0], xb_[kCells + 1]: wrap guards)
    float* x_;
    float fx_[kCells + 2];         // scratch: the folded cells, with the same guards
    float sb_[2][kCells + 2];      // scratch: the read table's smoothing passes (guards for the scalar path)
    float tmpl_[kCells];           // sin(2 pi i / 64), the leash's template
    float tab_[3][kCells + 1];     // read tables (mean removed, guard cell), a ring: tab_[cur_]
    int cur_;                      //   is being played, then the previous two generations

    // playback
    uint32_t phase_;
    float g_, g_t_;                // output gain (smoothed per sample) and its target (AGC)
    float var_s_;                  // AGC level: variance of the played cycle, held (instant up, slow down)
    float k_rel_;                  // its release per generation
    int bl_passes_;                // read-table smoothing: whole [1 2 1]/4 passes (pitch-dependent)...
    float bl_frac_;                //   ...plus a pass blended in by this much (glides never step)
    int wrapc_;                    // cycles since the last generation (high notes skip cycles)
    int xf_;                       // samples left in the seam crossfade (it can span blocks)
    float xf_step_;                //   its step per sample
    float go_;                     //   the old cycle's gain while it fades out
    float sg_;                     // side gain after a reseed without a snap: -1 (muted) .. 1
    float sgo_;                    //   the old cycle's side gain while it fades out
    int sgn_;                      //   samples left in the ramp
    bool sg_arm_;                  //   mute the side at the next generation
    bool need_seed_;
    unsigned gate_off_;            // samples since the gate went off (saturating)
    bool reaimed_;                 // the synth re-aimed the silent voice since the gate was last on
    bool seen_;                    //   (see render()); the last block's end values below are valid
    uint32_t last_inc1_;
    float last_a1_, last_b1_, last_c1_;

    // scope: space-time rows (a ring, newest at row_head_) and return-map pairs
    float rows_[kRows][kCols];
    float map_[kRows][2 * kMapCells];
    int row_head_;
    int row_wait_;                 // generations until the next row is pushed
    int gs_;                       // a row every gs_ generations (odd)
    unsigned pub_acc_;
    ScopeData sd_;
};

}  // namespace fr

#endif

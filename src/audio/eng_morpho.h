// MORPHO: a living Turing pattern as the oscillator.
//
// A 64-cell Gray-Scott reaction-diffusion organism lives on a ring.  Each note
// that starts after a pause grows a new one, seeded from what the instrument
// played four seconds earlier (the memory ring); notes played legato feed it
// new cells.  The organism divides, throbs, breathes and boils, and the ring
// is scanned at the note's pitch through a CZ-style phase warp, so the timbre
// is the creature's own life cycle.  The side signal is the ring read a
// quarter turn ahead minus a quarter turn behind: a symmetric lattice is mono,
// broken symmetry is wide.
//
//   A FEED    the climate, along a curated (F, k) path:
//             CELL -> MITOSIS -> HEART -> BREATH -> FEVER
//   B GROWTH  the speed of life (0 freezes the creature: "keep this one")
//   C WARP    phase distortion of the scan: raw organism -> vocal -> nasal
#ifndef FRAGMENTS_AUDIO_ENG_MORPHO_H
#define FRAGMENTS_AUDIO_ENG_MORPHO_H

#include <stdint.h>

#include "audio/engine.h"

namespace fr {

class MorphoEngine : public SoundEngine {
public:
    MorphoEngine();
    virtual bool init(float rate, unsigned max_frames);
    virtual void reset(float rate);
    virtual void render(float* out, float* side, unsigned n, const EngineBlock& b);
    virtual bool has_side() const { return true; }
    virtual void set_memory(const MemoryRing* m) { mem_ = m; }

    enum { kCells = 64, kKymoW = 32, kKymoH = 16 };

private:
    void clear_organism();
    void restart_playback();
    void blob(int centre, int half_width);
    void seed_from_memory(float pitch);
    float read_genome(unsigned back, unsigned filled, float* s) const;
    unsigned quiet_samples(unsigned filled) const;
    void seed_random(int spots);
    void steps(int count, float F, float k);
    void build_table(float f_eff);
    void publish_scope(float warp_m);

    float rate_;
    const MemoryRing* mem_;

    // the organism (double-buffered)
    float u_[2][kCells];
    float v_[2][kCells];
    int cur_;

    // read tables: always 64 entries plus a guard cell; r_old_ is the table at
    // the start of the block, rd_ = r_new - r_old (crossfaded across the block)
    float r_old_[kCells + 1];
    float r_new_[kCells + 1];
    float rd_[kCells + 1];
    float tmp_[kCells];
    float cos_[kCells];  // one cycle of cosine over the ring
    float sin_[kCells];  // one cycle of sine over the ring

    uint32_t phase_;
    float m_;            // warp depth (ramped)
    float agc_;          // gain (ramped)
    float step_acc_;
    float sum_v_;        // sum of v after the last steps
    float dc_x_, dc_y_, dc_xs_, dc_ys_;   // DC blockers (mid, side)
    Lcg rng_;
    bool need_seed_;
    bool alive_;         // something has been seeded since reset()
    unsigned gate_off_;  // samples since the gate went off (saturating)
    int cooldown_;       // samples until another legato blob may be added
    unsigned feed_count_;
    unsigned birth_;     // samples of "birth" growth left after a seeding
    bool dirty_;         // the organism changed since the last read table
    float last_f_eff_;   // scan rate the last read table was built for
    // the last block's end values: a block that starts elsewhere is a silent
    // voice the synth has re-aimed (see render())
    bool seen_;
    uint32_t last_inc1_;
    float last_a1_, last_b1_, last_c1_;

    // scope
    unsigned pub_acc_;
    int pub_count_;
    int kymo_head_;
    float kymo_[kKymoH][kKymoW];
    ScopeData scope_data_;
};

}  // namespace fr

#endif

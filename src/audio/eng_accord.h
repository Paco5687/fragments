// ACCORD: one finger, two voices, coupled by the sine circle map.
//
// The root voice sits exactly on the note.  A partner voice glides above it
// at the bare ratio 1 + RATIO, but once per root cycle it receives a phase
// kick from the circle map
//     theta(n+1) = theta(n) + Omega - (K / 2 pi) sin(2 pi theta(n)),
// where theta is the partner's phase at the instant the root wraps.  The kick
// is spread evenly across the next root cycle, so the partner's phase stays
// continuous and the map is exact at any pitch.  The partner therefore locks
// onto just ratios p/q inside Arnold tongues (widest first: 1/1, 2/1, 3/2,
// 4/3, 5/3, 5/4, 7/4 ...), beats between them, and slips chaotically when the
// coupling passes K = 1.
//
//   A RATIO  bare ratio 1..2 (unison to octave), sticks on just intervals as PULL rises
//   B PULL   coupling K: free beating, magnetic snapping, complete staircase (0.6), chaos
//   C RING   dyad -> ring product (locked ratios become a hollow tone on f0/q)
//
// The side signal puts the root on the left and the partner on the right.
// Picture: the partner's phase at each root cycle joined on a circle (a lock
// at p/q draws a star polygon), the Arnold-tongue map with a cursor, and the
// devil's staircase for the current PULL.
// Design: docs/module/accord.md.
#ifndef FRAGMENTS_AUDIO_ENG_ACCORD_H
#define FRAGMENTS_AUDIO_ENG_ACCORD_H

#include "audio/engine.h"

namespace fr {

class AccordEngine : public SoundEngine {
public:
    AccordEngine();
    virtual bool init(float rate, unsigned max_frames);
    virtual void reset(float rate);
    virtual void render(float* out, float* side, unsigned n, const EngineBlock& b);
    virtual bool has_side() const { return true; }
    virtual void set_memory(const MemoryRing* m) { mem_ = m; }

private:
    enum { kTh = 128, kTongueW = 32, kTongueH = 16, kStair = 256, kStarPts = 96 };

    void build_tongues();
    void stair_point(int i, float K);
    bool recently_silent() const;
    void publish_scope(float a, float b);

    float rate_;
    const MemoryRing* mem_;

    // oscillators and the map
    uint32_t pa_, pb_;
    int32_t kick_;
    Lcg jitter_;           // a whisper of phase noise, so unstable orbits are left as in nature

    // note state (for "notes from silence")
    bool last_gate_;
    unsigned off_samples_;
    bool fresh_;           // the voice is known to be silent: reset(), or the synth re-aimed it
    bool seen_;            // the last block's end values below are valid
    uint32_t last_inc1_;
    float last_a1_, last_b1_, last_c1_;

    // DC blocker on the output (the ring product of a locked unison has DC)
    float hp_x1_, hp_y1_, hp_r_;

    // picture
    uint32_t th_[kTh];     // theta_n (the partner's phase at each root wrap), newest at th_w_ - 1
    unsigned th_w_;
    float tongue_[kTongueW * kTongueH];   // row-major, top row = highest PULL
    float stair_[kStair];
    float stair_k_;
    int stair_pos_, stair_left_;
    unsigned stair_budget_;
    unsigned scope_count_;
    ScopeData sd_;
};

}  // namespace fr

#endif

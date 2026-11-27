// CATMAP: Arnold's cat map applied to phrase time.
//
// Everything that passes through is recorded into a 2.97 s stereo ring.  The
// last 1.45 s (one window) is cut into 25 slices of 58 ms on a 5 x 5 grid and
// played back one window later in the order given by an iterate of the cat
// map (x, y) -> (2x + y, x + y) mod 5, with the slice coordinates centred on
// the middle slice: iterate 0 is the identity (a straight 1.45 s echo), 5 is
// the exact reversal of the slice order, 10 is the identity again, and the
// eight others are fully decorrelated scrambles.  Slices join through a
// smooth 128-sample crossfade (6t^5 - 15t^4 + 10t^3) from the continuation of
// the previous slice's source, in a dream too.
//
// When the last note has been released for 0.5 s, the window that ends 0.15 s
// after the release is frozen and DREAMS: it loops through the iterates k0,
// k0 + 1, ... k0 + 10 (mod 10), -0.63 dB per pass, the last pass (back on
// k0, sample for sample) fading to exact silence: 11 passes, 16 s that end
// where they began.  Any new note ends it with a 50 ms fade.  Recording goes
// on through the dream's first 1.1 s (as long as it cannot reach the frozen
// window), so after a dream ended within that time the echo goes on at once;
// after a longer one it waits until a fresh window has been recorded.  No
// dream starts within 1.5 s of the last one's start (the decision waits, if
// the rest goes on).  A dream needs a fully recorded window that is not too
// quiet (peak -50 dBFS, and 8 of its 25 slices above -60 dBFS); after reset()
// the window before it is blanked and counts as recorded silence.  A held
// note (LATCH, DRONE) never lets it dream.
//
//   AMOUNT  MIX    0 = exact bypass .. 1: the level of the echo and the dream
//                  (squared taper, smoothed over 20 ms)
//   AUX     TWIST  the iterate k = round(10 TWIST) (clamped to 9: k = 0 below
//                  0.05, k = 9 from 0.85), taken at slice boundaries: 0 =
//                  straight echo, 0.5 = reversed slices, others = scrambles;
//                  also where the dream starts
//   gate           0.5 s after it falls, the dream begins; any note ends it
//
// Picture: on the left the permutation itself, one dot per output slice
// (x = output slice, y = the source slice it plays; the identity is the
// diagonal, k = 5 the anti-diagonal) with the slice now playing ringed; on
// the right the 25 slices as a 5 x 5 mosaic in playing order, each shaded by
// the time it comes from (a gradient at k = 0, inverted at 5, scrambled
// otherwise), the slice now playing lit; under it the ten iterates, the one
// in use lit (in a dream, the ones already visited glow).
#ifndef FRAGMENTS_AUDIO_FX_CATMAP_H
#define FRAGMENTS_AUDIO_FX_CATMAP_H

#include <atomic>
#include <stdint.h>

#include "audio/effect.h"

namespace fr {

class CatmapEffect : public StereoEffect {
public:
    enum {
        kSide = 5,                          // the cat map's torus is kSide x kSide
        kSlices = kSide * kSide,            // 25 slices per window
        kPerms = 10,                        // the map's period on the 5 x 5 torus
        kPasses = 10,                       // a dream plays passes 0..10, the last one fading out
        kSlice = 2560,                      // samples per slice (58 ms at 44.1 kHz)
        kWindow = kSlices * kSlice,         // 64000 samples (1.451 s)
        kRingBits = 17,
        kRing = 1 << kRingBits,             // stereo frames in the ring (2.97 s)
        kXf = 128,                          // slice crossfade, samples
        kChunkBits = 8,                     // level is tracked per 256 recorded samples
        kChunks = kRing >> kChunkBits
    };

    CatmapEffect();
    virtual ~CatmapEffect();
    virtual bool init(float rate, unsigned max_frames);
    virtual void reset();
    virtual void process(float* l, float* r, unsigned n, float amount, float aux, bool gate);
    // a new note (also legato and re-strikes): like a raised gate, it ends a dream
    virtual void note_start() { note_pending_ = true; }

    // UI thread, for the TWIST readout: the iterate TWIST has chosen (0..9), or
    // -1 from reset() until the next block, which takes round(10 TWIST) afresh
    int iterate() const { return k_ui_.load(std::memory_order_relaxed); }

private:
    enum Mode { kEcho, kDream, kIdle };

    void next_slice();
    void try_dream();                     // the decision, 0.5 s after the gate fell
    void enter_dream();
    void start_cancel();
    void end_cancel();
    void end_dream();
    void blank_some(unsigned frames);
    float gain_at(unsigned d, float mix) const;   // the wet gain d samples from now
    template <bool kWrite, bool kRead, bool kCross>
    void run(float* l, float* r, unsigned m, float g0, float g1);
    void update_scope(unsigned n);

    float rate_;
    float* ring_;                 // kRing stereo frames, L R interleaved
    float chunk_pk_[kChunks];     // peak of each 256-sample stretch of the ring
    float cpk_[2];                // running peak of the stretch being recorded (L, R)
    uint8_t perm_[kPerms][kSlices];   // perm_[k][j]: the source slice that output slice j plays
    float xf_[kXf];               // crossfade weight of the new slice
    float pg_[kPasses + 2];       // 0.93^pass

    // time
    uint32_t w_;                  // write counter (advances only while recording)
    uint32_t fresh_;              // samples recorded since recording (re)started (saturating)
    unsigned j_, o_;              // output slice 0..24, offset in it 0..kSlice-1
    uint32_t base_;               // start of the window being replayed (in w_ time)
    uint32_t src_, cont_;         // start of this slice's source / of the previous slice's continuation
    int sp_;                      // this slice's source slice (0..24)
    float sw_, cw_;               // weight of this slice / of the continuation in the crossfade (0 or 1)
    int k_, kq_;                  // iterate in use / asked for by TWIST
    bool kq_set_;
    std::atomic<int> k_ui_;       // kq_ for the UI (-1: none since reset())

    // the dream
    Mode mode_;
    bool valid_;                  // ECHO: the window being replayed was fully recorded
    int k0_, pass_;
    unsigned cancel_left_;        // samples left in a cancel fade (0 = none)
    bool dream_ready_;            // decided: the dream begins once the echo is out of its crossfade
    uint32_t dream_base_;         // start of the window to freeze
    unsigned rec_left_;           // samples a dream may still record before it would reach its own window
    bool rec_gap_;                // this dream stopped recording: the echo waits for a fresh window
    unsigned since_entry_;        // samples since the last dream began (saturating)

    // gate
    bool gate_prev_, note_pending_;
    uint32_t fall_w_;             // w_ where the gate fell
    unsigned rest_;               // samples since the gate fell (saturating)
    bool armed_;                  // a fall since the last decision: a dream may start
    unsigned dream_after_, dream_tail_, cancel_len_, refractory_;

    // After reset() the window before the reset point is blanked, a piece per
    // block, and then counts as recorded silence: the first short gesture
    // after a wake-up can dream like any other.
    uint32_t blank_at_;           // next frame to blank
    unsigned blank_left_;         // frames left to blank

    // controls
    float mix_;                   // smoothed MIX^2
    float kmix_;                  // per-sample smoothing exponent (1 / 20 ms)

    // picture
    unsigned scope_count_, scope_period_;
    bool visited_[kPerms];
    ScopeData pic_;
};

}  // namespace fr

#endif

// ROOM: Alvin Lucier's "I am sitting in a room" as a playable voice.
//
// ROOM replays the instrument's own memory (its complete output, after the
// effects) from AGO seconds ago through a resonant room of 8 modes tuned to
// the note under the finger.  Its output goes back into that memory, so every
// AGO seconds the sound is re-recorded through the room again: whatever was
// played dissolves, generation by generation, into the room's chord, "with
// perhaps the exception of rhythm".  The effects chain is part of the room,
// because the memory is recorded after it: the filter becomes the room's
// absorption, the reverb its walls.
//
//   A AGO    how far back the room listens: 0.125 s .. 11.3 s (exponential).
//            Small moves scrub the past like tape, larger moves cut to
//            another moment.
//   B RING   the Lucier journey: raw past as a loop -> coloured by the room
//            -> a pure singing resonance at the note that keeps the rhythm.
//   C WALLS  what the room is made of: string -> pipe -> membrane/room -> bell
//            (each pure material has a small detent: 0, 0.33, 0.67, 1)
//
// Beyond docs/module/room.md: a "chord keeper" pulls each mode's output
// weight part of the way towards the material's chord, so the generations
// converge to the room's chord instead of collapsing to a bare sine (a plain
// power iteration); the effects chain still offsets that chord.  For 0.3 s
// after a trigger the wet AGC releases in 40 ms instead of 250 ms, so a note
// the past does not feed still blooms within its own length.  The breath
// (room tone) and the wet AGC ceiling scale with RING, so that a looper of
// silence (RING 0) does not turn hiss into a loop of noise.  The fundamental
// anchor is driven by the note's fundamental as measured in the wet signal (a
// 40 ms complex demodulator at the note's phase), not by the resonator
// states, whose energy includes the forced response to a past at another
// pitch; it is added in phase with that fundamental and feeds the memory, so
// a melody sings its own notes through the past's rhythm.  The input
// normaliser is also peak-aware (it never lifts a peak above 0.9), so a
// sparse knock looped at RING 0 cannot grow pass by pass.
//
// Even modes go left, odd modes right (has_side() is true); the mono memory
// cancels the side signal, so the stereo image never feeds the recursion.
// Every level in the loop is normalised (input x0.5..x8 with an expander,
// wet x0.25..x64 with a one-block look-ahead), so the loop cannot run away.
// Design: docs/module/room.md.
#ifndef FRAGMENTS_AUDIO_ENG_ROOM_H
#define FRAGMENTS_AUDIO_ENG_ROOM_H

#include <stdint.h>

#include "audio/engine.h"

namespace fr {

class RoomEngine : public SoundEngine {
public:
    RoomEngine();
    virtual ~RoomEngine();
    virtual bool init(float rate, unsigned max_frames);
    virtual void reset(float rate);
    virtual void render(float* out, float* side, unsigned n, const EngineBlock& b);
    virtual bool has_side() const { return true; }
    virtual void set_memory(const MemoryRing* m) { mem_ = m; }

    enum {
        kModes = 8,
        kChunk = 256,          // internal block (longer blocks are split)
        kNoise = 4096,         // noise table (power of two)
        kHist = 4096,          // output history for the phase-locked scope trace
        kGridW = 32, kGridH = 16,
        kXfade = 1024          // read-head crossfade when AGO jumps, samples
    };

private:
    RoomEngine(const RoomEngine&);
    RoomEngine& operator=(const RoomEngine&);

    void render_chunk(float* out, float* side, unsigned n, const EngineBlock& b);
    void read_memory(unsigned n, float a1);
    void update_scope(const float* out, unsigned n, float f0);
    void publish_scope(float f0);

    float rate_;
    const MemoryRing* mem_;
    float* noise_;             // kNoise floats (init)
    float* hist_;              // kHist floats (init)

    // read head: distances behind the write position, fixed point (fb_ fraction bits)
    unsigned ring_mask_;       // the mask the fixed-point setup below was made for
    int fb_;
    int32_t p_, p_old_;
    int xf_pos_;               // < 0: no crossfade running
    bool primed_;
    bool relisten_;            // prime the input followers afresh in the next block
    // the last block's end values: a block that starts elsewhere is a silent
    // voice the synth has re-aimed (see render())
    bool seen_;
    uint32_t last_inc1_;
    float last_a1_, last_b1_, last_c1_;

    // input
    float dcx_, dcy_, u1_, u2_;
    float p_in_, in_gain_;
    float pk_in_;              // input peak follower (2 s)
    float burst_;
    unsigned bloom_;           // samples of fast AGC release left after a trigger
    Lcg rng_;

    // the room
    float y1_[kModes], y2_[kModes];
    float a1_[kModes], on_[kModes];
    float cosw_[kModes];       // cos of each mode's angle (for the amplitude estimate)
    float ratio_[kModes];
    float a2_, g_;
    float es_[kModes];         // smoothed shares of the modes' squared amplitudes (states)
    float amp2_[kModes];       // shares of the output (the chord as heard)
    float share0_;

    // output stage
    float anc_, anx_, any_;    // anchor amplitude and its (sin, cos) components
    float fi_, fq_, fp_;       // note-fundamental demodulator (I, Q) and wet power, smoothed
    float fs_;                 // the note fundamental's share of the wet power
    uint32_t phase_;           // the note's own phase (anchor and scope lock)
    float p_wet_, wet_gain_;
    float wetmix_;

    // block buffers
    float inb_[kChunk];
    float wetb_[kChunk];
    float sideb_[kChunk];
    float dryb_[kChunk];
    float gvb_[kChunk];        // resonator input (gain and zero pair applied)
    float eo_[2 * kChunk];     // even-mode and odd-mode sums, interleaved

    // scope
    unsigned gen_len_;         // one generation in samples (AGO)
    unsigned hist_pos_;
    unsigned wofs_;            // where in the synth's block this piece starts (blocks over kChunk)
    unsigned pub_count_;
    unsigned gen_pos_;         // samples into the current generation
    int slice_;                // column being filled
    unsigned slice_end_;       // gen_pos_ at which it ends
    float slice_e_;            // energy of the slice so far
    unsigned slice_n_;
    float row_[kGridW];        // rms of each slice, current generation
    float rows_[kGridH][kGridW];   // finished generations, normalised (ring)
    int row_head_;
    ScopeData sd_;
};

}  // namespace fr

#endif

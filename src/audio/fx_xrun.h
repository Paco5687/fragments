// XRUN: the PocketCHIP's own audio dropouts, played on purpose.
//
// While the machine "runs", everything passes through untouched (bit-exact,
// no latency) and is kept in a 0.74 s stereo history.  Now and then it
// stalls the way this instrument's audio thread really does: the output
// freezes into the DMA ring, the last R frames that were played, cycling as a
// pitched buzz (rate/R: 43 Hz for FRAGMENTS' own 1024 frames, 172 Hz for 256).
// When the stall is over, the audio that arrived meanwhile rushes out at
// exactly double speed (an octave up) until the reader meets the live input,
// so no time is lost, only folded: every glitch ends in sync.  Stalls last
// 20-450 ms (median ~60 ms, the range measured on the device) and come at
// random (from one per 42.3 s, the flash health daemon's heartbeat, up to one
// per 150 ms), on note-ons (load spikes) and on note-offs (flash writes).
//
//   AMOUNT  LOAD    0 = never stalls (an exact bypass); just above 0 = one
//                   stall per 42.3 s; 0.3 = one per ~8 s plus 16 % of the
//                   note-ons; 0.6 = ~0.7 per second plus ~half the note-ons;
//                   1 = drowning (one due every ~150 ms of running time,
//                   every note-on and half the note-offs: ~2.3 stalls per
//                   second, glitching half the time).  Rates count running
//                   time: no stall starts during a glitch or within 50 ms
//                   after it.
//   AUX     BUFFER  the ring: below 0.03 a silent dropout (a stopped ALSA
//                   stream), then R = 64 .. 8192 frames, exponential, with
//                   powers of two at 0.03 + 0.97k/7 (0.5843 = 1024 frames).
//                   R is taken anew for every lap, so moving BUFFER during a
//                   stall plays the buzz pitch.
//   note starts     note_start() (also legato notes and re-strikes) and the
//                   gate's rising edge (hosts that only pass the gate, the
//                   lab) are one note-on per block; the falling edge is the
//                   note-off.
//
// Every change of source is crossfaded over 32 samples (64 into and out of a
// silent dropout) and every lap seam over 24, except the return from the
// catch-up to the live input: there the read and write positions coincide and
// only the speed changes.  The catch-up reads through a 5-tap half-band (the
// last sample, whose outer tap is not written yet, through a 2-tap average).
// There is no gain stage: the output never exceeds the input's peak (the
// half-band's output is held within the range of its five taps).  The random
// generator is seeded by init(), so renders reproduce, and reset() lets it
// run on, so every phrase after a pause decides afresh; stall timing is
// counted in samples (a Poisson process with an exponential hazard budget),
// so it does not depend on the block size.
//
// Picture: the DMA ring on the left, round on the pad, its size growing with
// log R, with the ring's audio wrapped around it (oldest frame just clockwise
// of the top) and a nub on top for the write head.  RUN: a hollow ring, the
// waveform scrolling through it.  STALL: the ring freezes and the play head
// sweeps it clockwise from the top, one lap per stall, the time debt filling
// in behind it as a wedge; CATCH: the head runs on and eats the wedge until it
// meets the write head.  So the wedge grows on the right in a stall and
// shrinks on the left in a catch-up, readable even in the effects page's
// ~90 x 36 px box.  On the right, the last 2.5 s of time debt as a line (each
// glitch a peak: up during the stall, down during the catch-up) over bands
// that mark stalls (brighter) and catch-ups.  (No Hz readout: digits made of
// dots cannot be read at the box's size; the ring's size shows R instead.)
#ifndef FRAGMENTS_AUDIO_FX_XRUN_H
#define FRAGMENTS_AUDIO_FX_XRUN_H

#include <atomic>
#include <stdint.h>

#include "audio/effect.h"

namespace fr {

class XrunEffect : public StereoEffect {
public:
    enum {
        kHistBits = 15, kHistSize = 1 << kHistBits, kHistMask = kHistSize - 1,   // frames (0.74 s)
        kXfade = 32, kXfadeSilent = 64, kSeam = 24,   // samples
        kRingMin = 64, kRingMax = 8192,                // frames
        kSpread = 256,                                 // a note's stall lands within this many samples
        kRingDots = 64, kDebtSlots = 148, kGridW = 128
    };
    enum Phase { kRun = 0, kStall = 1, kCatch = 2 };

    XrunEffect();
    virtual ~XrunEffect();
    virtual bool init(float rate, unsigned max_frames);
    virtual void reset();
    virtual void process(float* l, float* r, unsigned n, float amount, float aux, bool gate);
    // every note start, also legato notes and re-strikes that the gate cannot
    // show: a load spike that may stall the machine
    virtual void note_start() { note_pending_ = true; }

    // UI thread, for the FX light (amber on each deliberate stall; the real
    // underrun counter is never touched).  phase(): what the machine is doing
    // now (kRun, kStall, kCatch).  stall_count(): stalls played since start-up
    // (wraps, never reset); compare it with the last value seen, so that a
    // 20 ms stall between two frames is not missed.
    int phase() const { return phase_ui_.load(std::memory_order_relaxed); }
    unsigned stall_count() const { return stalls_ui_.load(std::memory_order_relaxed); }

private:
    void write_history(const float* l, const float* r, unsigned m);   // RUN: the output is the input
    unsigned run_glitch(float* l, float* r, unsigned i, unsigned n);  // STALL or CATCH from sample i
    inline void ring_frame(float* a, float* b);                       // the DMA ring's next frame
    void begin_stall();
    void begin_catch();
    unsigned draw_stall();                 // stall length in frames
    double draw_budget();                  // exponential, mean 1
    unsigned ring_for(float buffer) const; // BUFFER -> R (0 = silent)
    unsigned debt() const;                 // frames the output is behind the input
    void collect_history(unsigned n, unsigned debt0);
    void update_scope(unsigned n);

    float rate_, inv_rate_;
    float* hist_;              // stereo history, interleaved L R, kHistSize frames
    uint32_t w_;               // frames written (absolute, wraps)
    uint32_t fresh_;           // frames written since reset (saturating); older ones read as silence

    int state_;
    // the ring (STALL)
    uint32_t end_;             // the frame where the stall began: the ring is the R frames before it
    uint32_t pos_;             // the next frame the DMA plays
    unsigned lap_r_;           // this lap's length
    unsigned next_r_;          // the next lap's length (fixed when the seam starts)
    bool silent_;              // a silent dropout (BUFFER in the bottom detent)
    unsigned left_;            // stall frames still to play
    unsigned stall_len_;       // this stall's length
    // the catch-up (CATCH) and the transitions
    uint32_t rp_;              // the 2x reader
    unsigned xf_;              // crossfade samples left (from the live input, or from the ring)
    unsigned xf_len_;          // this stall's crossfade length (kXfade, kXfadeSilent for a silent one)
    float xf_inv_;             // 1 / (xf_len_ + 1)
    unsigned run_age_;         // frames since the machine ran again (saturating)

    // triggers
    Lcg rng_;
    double budget_;            // hazard left until the next random stall
    int pending_;              // a note's stall, in frames from this block's start (-1: none)
    bool prev_gate_;
    bool note_pending_;        // note_start() since the last block
    float buf_;                // smoothed BUFFER
    bool primed_;              // controls taken over without smoothing on the first block
    unsigned ring_;            // R for the current block (0 = silent)
    unsigned refr_;            // frames after a catch-up before the next stall may start (50 ms)
    unsigned tmax_;            // the longest stall, frames

    // UI
    std::atomic<int> phase_ui_;
    std::atomic<unsigned> stalls_ui_;

    // picture
    unsigned scope_count_, scope_period_;
    unsigned slot_count_, slot_period_;    // history slots of 1/60 s
    unsigned slot_debt_;                   // the largest debt in the slot being collected
    unsigned slot_flags_;                  // 1: stalled, 2: caught up, in that slot
    float debt_hist_[kDebtSlots];          // 0..1 (square root of debt / longest stall)
    unsigned char flag_hist_[kDebtSlots];
    unsigned hist_pos_;                    // the oldest slot
    float ring_s_[kRingDots], ring_c_[kRingDots];
    ScopeData pic_;
};

}  // namespace fr

#endif

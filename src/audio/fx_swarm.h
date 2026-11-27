// SWARM: four creatures live in the mix and call its bass, low-mid, high-mid
// and treble bands in a rhythm they invent themselves.
//
// Each creature is a band-pass (Chamberlin state-variable filter) on the mid
// signal that opens, sharpens and croaks downward whenever its call clock
// wraps.  The four call clocks are Kuramoto phase oscillators coupled through
// their mean field (first and second harmonic), so one control crosses from an
// even four-way hocket (repulsive coupling), through free-running polyrhythm,
// to one synchronised lub-dub heartbeat (attractive coupling).  The swarm's
// tempo is learned from the player's note-ons, and every note-on startles the
// creatures: any creature about to call calls at once, the others are pulled
// towards calling.  The call and its 'dub' are latched envelopes, so a startle
// that pulls a phase backwards never cuts a sound that is already ringing.
//
//   AMOUNT  SWARM  0 = exact bypass .. 1 = the mix exists only when a creature calls
//   AUX     SYNC   0 = rotating hocket, 0.5 = free, 1 = tight heartbeat
//
// Picture: the creature ring (four bursts on a circle at their call phases,
// the call point at the top, the mean-field arrow from the centre) on the
// left, and the last two seconds of the four call envelopes as a heat map on
// the right (treble on top, bass at the bottom).
#ifndef FRAGMENTS_AUDIO_FX_SWARM_H
#define FRAGMENTS_AUDIO_FX_SWARM_H

#include <stdint.h>

#include "audio/effect.h"

namespace fr {

class SwarmEffect : public StereoEffect {
public:
    enum { kCreatures = 4, kHistory = 60, kGridW = 96, kGridH = 4, kChunk = 64 };

    SwarmEffect();
    virtual bool init(float rate, unsigned max_frames);
    virtual void reset();
    virtual void process(float* l, float* r, unsigned n, float amount, float aux, bool gate);
    // every note start, also notes re-struck with the gate held (LATCH, DRONE,
    // slides): the colony learns its tempo from them and is startled by them
    virtual void note_start() { note_pending_ = true; }

private:
    void clear_filters();
    void advance_swarm(unsigned n, float k, bool note_on);
    void start_call(int i, float frac);   // creature i calls; frac = how far into the call it already is (cycles)
    void render_audio(float* l, float* r, unsigned n, float amt1);   // ramps from the last block's gains to amt1's
    void update_scope(unsigned n);

    float rate_, inv_rate_;

    // the swarm (control rate: once per block)
    uint32_t th_[kCreatures];     // call phase, 2^32 = one cycle
    float w0_;                    // learned call rate, Hz
    uint32_t since_note_;         // samples since the last note-on (saturating)
    bool gate_prev_;
    bool note_pending_;           // note_start() since the last block
    bool side3_;                  // creature 3 currently calls on the right
    float dub_;                   // 'dub' depth of the heartbeat
    float c1_, s1_;               // first-harmonic mean field (for the picture)

    // per-creature audio state, ramped across each block
    float env_[kCreatures];       // call envelope at the end of the last block (rate-limited)
    float callenv_[kCreatures];   // the call, latched on the wrap and decaying with the creature's own phase
    float dubenv_[kCreatures];    // the heartbeat's 'dub', latched when the phase passes kDubAtU (0.28 cycle)
    bool dubbed_[kCreatures];     // this call's dub has been latched (a backward startle cannot re-latch it)
    uint32_t syl_[kCreatures];    // syllable clock inside a call (2^32 = one syllable)
    float var_[kCreatures];       // this call's variation: no two calls are quite alike
    Lcg lcg_;                     // deterministic, restarted by reset()
    float low_[kCreatures], band_[kCreatures];
    float f_[kCreatures], q_[kCreatures];
    float wl_[kCreatures], wr_[kCreatures];   // gain of each band into left / right
    float dry_;
    bool active_;                 // false: exact bypass

    // picture
    unsigned scope_count_, scope_period_;
    float peak_[kCreatures];      // largest envelope since the last picture
    float hist_[kCreatures][kHistory];
    unsigned hist_pos_;
    ScopeData pic_;
};

}  // namespace fr

#endif

// Stereo effect interface for the second and third effects pages.  Effects
// sit after the reverb and before the volume control and the limiter.
#ifndef FRAGMENTS_AUDIO_EFFECT_H
#define FRAGMENTS_AUDIO_EFFECT_H

#include "audio/engine.h"

namespace fr {

class StereoEffect {
public:
    virtual ~StereoEffect() {}
    // Called once from Synth::prepare(), before the audio thread exists.  The
    // ONLY place an effect may allocate.  Return false if allocation failed.
    virtual bool init(float rate, unsigned max_frames) = 0;
    // Clear all state (tails, buffers).  Audio thread: no allocation.
    virtual void reset() = 0;
    // Process n stereo samples in place.  amount and aux are the control
    // targets for the end of this block, 0..1; smooth them internally.
    // gate: a note is held.  From reset() with amount held at 0, l and r must
    // come out unchanged (a clean bypass).  Any tail must die away to silence
    // on its own so that the synth can go to sleep.  Audio thread: no
    // allocation, locks or I/O.
    virtual void process(float* l, float* r, unsigned n, float amount, float aux, bool gate) = 0;
    // A new note starts in the block about to be processed: the first note
    // after a rest, and also every note that follows without a rest (LATCH,
    // DRONE, a slide to the next step), which `gate` alone cannot show.
    // Called just before process().  Optional; audio thread.
    virtual void note_start() {}
    // UI thread: the effect's latest picture, like engines (optional).
    unsigned read_scope(ScopeData* out) const { return scope_.read(out); }

protected:
    ScopeBox scope_;
};

}  // namespace fr

#endif

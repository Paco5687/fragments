// Plays a phrase on the synth with sample-accurate timing.
//
// It sits between the synth and the rest of the audio path.  When stopped it
// is transparent.  When playing it splits each block at step boundaries and
// note ends, so notes start where they should rather than at the next block.
// The UI thread hands over the phrase one step at a time through atomics; a
// phrase changed mid-loop is simply heard from the next step on.
#ifndef FRAGMENTS_AUDIO_SEQUENCER_H
#define FRAGMENTS_AUDIO_SEQUENCER_H

#include <atomic>

#include "audio/synth.h"
#include "core/phrase.h"
#include "platform/audio.h"

namespace fr {

class Sequencer : public AudioSource {
public:
    explicit Sequencer(Synth* synth);

    // --- UI thread ---
    void set_phrase(const Phrase& p);
    void set_tempo(int bpm) { tempo_.store(bpm, std::memory_order_relaxed); }
    // The pitch of scale index 0, and which scale the indices refer to.
    void set_key(int low_midi, int scale_id) {
        low_midi_.store(low_midi, std::memory_order_relaxed);
        scale_.store(scale_id, std::memory_order_relaxed);
    }
    void set_playing(bool on) { playing_.store(on, std::memory_order_release); }
    bool playing() const { return playing_.load(std::memory_order_acquire); }
    int step() const { return step_out_.load(std::memory_order_relaxed); }       // -1 when stopped
    unsigned loops() const { return loops_.load(std::memory_order_relaxed); }    // completed passes

    // --- audio thread ---
    virtual void prepare(unsigned rate, unsigned max_frames);
    virtual void render(int16_t* out, unsigned frames, unsigned channels);

private:
    void start_step();

    Synth* synth_;
    float rate_;
    std::atomic<uint32_t> steps_[kMaxSteps];   // degree | len << 8 | vel << 16
    std::atomic<int> length_, tempo_, low_midi_, scale_;
    std::atomic<bool> playing_;
    std::atomic<int> step_out_;
    std::atomic<unsigned> loops_;

    // audio thread only
    bool running_;
    int step_;
    float to_next_step_;     // samples until the next step starts
    float to_gate_off_;      // samples until the current note ends; < 0 = none pending
    unsigned note_id_;
};

}  // namespace fr

#endif

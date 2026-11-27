// The hardware prototype's single test voice: a phase-modulated sine with
// smoothed pitch, timbre and amplitude.  Integer-only per-sample path.
#ifndef FRAGMENTS_PROTO_TESTVOICE_H
#define FRAGMENTS_PROTO_TESTVOICE_H

#include <atomic>

#include "platform/audio.h"

namespace fr {

class TestVoice : public AudioSource {
public:
    TestVoice();

    // --- control surface (UI thread) ---
    void set_pitch(float midi_note) { pitch_.store(midi_note, std::memory_order_relaxed); }
    void set_timbre(float t01) { timbre_.store(t01, std::memory_order_relaxed); }
    void set_gate(bool on) { gate_.store(on, std::memory_order_relaxed); }
    void set_volume(float v01) { volume_.store(v01, std::memory_order_relaxed); }
    // Output mute for silent tests: the voice is still computed, so the DSP
    // load figures stay meaningful.
    void set_mute(bool on) { mute_.store(on, std::memory_order_relaxed); }

    virtual void prepare(unsigned rate, unsigned max_frames);
    virtual void render(int16_t* out, unsigned frames, unsigned channels);

private:
    std::atomic<float> pitch_, timbre_, volume_;
    std::atomic<bool> gate_, mute_;

    // voice state, audio thread only
    unsigned rate_;
    uint32_t phase_, inc_;
    int32_t amp_q15_, index_q_;
    float cur_pitch_, cur_amp_, cur_timbre_;
    float k_pitch_, k_attack_, k_release_, k_timbre_;
};

}  // namespace fr

#endif

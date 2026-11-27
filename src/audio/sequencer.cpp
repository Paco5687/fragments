#include "audio/sequencer.h"

#include "core/scale.h"

namespace fr {

Sequencer::Sequencer(Synth* synth)
    : synth_(synth), rate_(44100.0f), length_(16), tempo_(100), low_midi_(50), scale_(0),
      playing_(false), step_out_(-1), loops_(0), running_(false), step_(-1), to_next_step_(0.0f),
      to_gate_off_(-1.0f), note_id_(100000) {
    for (int i = 0; i < kMaxSteps; ++i) steps_[i].store(0);
}

void Sequencer::set_phrase(const Phrase& p) {
    for (int i = 0; i < kMaxSteps; ++i) {
        const Step& s = p.steps[i];
        const uint32_t packed = i < p.length
            ? ((uint32_t)(uint8_t)s.degree | ((uint32_t)s.len << 8) | ((uint32_t)s.vel << 16)) : 0u;
        steps_[i].store(packed, std::memory_order_relaxed);
    }
    length_.store(p.length, std::memory_order_relaxed);
}

void Sequencer::prepare(unsigned rate, unsigned max_frames) {
    rate_ = (float)rate;
    synth_->prepare(rate, max_frames);
}

void Sequencer::start_step() {
    int length = length_.load(std::memory_order_relaxed);
    if (length < 1) length = 1;
    if (length > kMaxSteps) length = kMaxSteps;
    ++step_;
    if (step_ >= length) {
        step_ = 0;
        loops_.fetch_add(1, std::memory_order_relaxed);
    }
    step_out_.store(step_, std::memory_order_relaxed);

    int bpm = tempo_.load(std::memory_order_relaxed);
    if (bpm < 20) bpm = 20;
    const float step_len = rate_ * 60.0f / ((float)bpm * 4.0f);   // one sixteenth
    to_next_step_ += step_len;

    const uint32_t packed = steps_[step_].load(std::memory_order_relaxed);
    const int len = (int)((packed >> 8) & 0xff);
    if (len == 0) return;                                          // a rest: let the last note ring out
    const int degree = (int)(int8_t)(packed & 0xff);
    int scale_id = scale_.load(std::memory_order_relaxed);
    if (scale_id < 0 || scale_id >= kNumScales) scale_id = 0;
    const int midi = low_midi_.load(std::memory_order_relaxed) +
                     scale_index_to_semitones(kScales[scale_id], degree);
    synth_->set(P_PITCH, (float)midi);
    synth_->set(P_NOTE_ID, (float)(++note_id_ & 0xffff));
    synth_->set(P_GATE, 1.0f);
    // leave a short breath before the next step so repeated notes re-articulate
    float gap = step_len * 0.12f;
    if (gap > rate_ * 0.020f) gap = rate_ * 0.020f;
    to_gate_off_ = (float)len * step_len - gap;
}

void Sequencer::render(int16_t* out, unsigned n, unsigned ch) {
    const bool want = playing_.load(std::memory_order_acquire);
    if (!want) {
        if (running_) {                 // just stopped: release the note and hand the voice back
            synth_->set(P_GATE, 0.0f);
            running_ = false;
            step_out_.store(-1, std::memory_order_relaxed);
        }
        synth_->render(out, n, ch);
        return;
    }
    if (!running_) {                    // just started: the first step begins now
        running_ = true;
        step_ = -1;
        to_next_step_ = 0.0f;
        to_gate_off_ = -1.0f;
    }

    unsigned done = 0;
    while (done < n) {
        if (to_gate_off_ >= 0.0f && to_gate_off_ < 1.0f) {
            synth_->set(P_GATE, 0.0f);
            to_gate_off_ = -1.0f;
        }
        if (to_next_step_ < 1.0f) start_step();

        // render up to whichever comes first: the end of the block, the next
        // step, or the end of the note -- but never a sliver of a few samples
        float until = to_next_step_;
        if (to_gate_off_ >= 0.0f && to_gate_off_ < until) until = to_gate_off_;
        unsigned chunk = n - done;
        unsigned want_chunk = until < 16.0f ? 16u : (unsigned)until;
        if (want_chunk < chunk) chunk = want_chunk;
        synth_->render(out + (size_t)done * ch, chunk, ch);
        done += chunk;
        to_next_step_ -= (float)chunk;
        if (to_gate_off_ >= 0.0f) {
            to_gate_off_ -= (float)chunk;
            if (to_gate_off_ < 0.0f) to_gate_off_ = 0.0f;   // due: handled at the top of the loop
        }
    }
}

}  // namespace fr

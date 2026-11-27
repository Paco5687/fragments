// Sound engine interface (version 2).
//
// An engine is one monophonic "sound personality" with three macro controls
// (A, B and C).  The synth owns pitch smoothing, the amplitude envelope,
// effects and output; an engine makes the raw tone, plus whatever internal
// movement belongs to its character.  Since version 2 an engine may also
//   - add a stereo image (a "side" signal),
//   - read the instrument's own recent output (the memory ring),
//   - publish a picture of its state for the screen (the scope).
#ifndef FRAGMENTS_AUDIO_ENGINE_H
#define FRAGMENTS_AUDIO_ENGINE_H

#include <atomic>
#include <stdint.h>
#include <string.h>

namespace fr {

// Control values at the start (0) and end (1) of the block; engines ramp
// linearly between them so that nothing steps at block boundaries.
//
// A note from silence: while the synth's envelope is below 1e-4 (inaudible)
// it snaps pitch and macros straight to their targets, so a block's start
// values (inc0, pitch0, a0, b0, c0) differ from the previous block's end
// values then, and only then.  reset() runs only on an engine switch or a
// wake from sleep, which with effects on can come seconds after the sound
// stopped, so several engines treat such a jump as a fresh start.
struct EngineBlock {
    uint32_t inc0, inc1;  // phase increment per sample (2^32 = one cycle)
    float pitch0, pitch1; // the same pitch as MIDI note numbers (fractional)
    float a0, a1;         // macro A, 0..1
    float b0, b1;         // macro B, 0..1
    float c0, c1;         // macro C, 0..1
    bool trigger;         // a new note starts in this block
    bool gate;            // a note is held (false while it releases)
};

// The instrument's own recent output, mono, written by the synth at the end
// of every block (after the effects, before the volume control).  Engines may
// read it on the audio thread; only the synth writes it.
struct MemoryRing {
    float* data;
    unsigned mask;        // size - 1; the size is a power of two
    unsigned write;       // index of the next sample to be written
    unsigned filled;      // samples written so far, saturating at the size
};

// A picture of an engine's state, drawn behind the TOUCH pad.  Every part is
// optional: set its count to 0 to leave it out.
struct ScopeData {
    int nwave;            // a line across the whole pad
    float wave[256];      //   values -1..1 (0 = the middle of the pad)
    int npts;             // points
    float pts[512];       //   x0, y0, x1, y1, ... each 0..1 (x left to right, y bottom to top)
    bool joined;          //   true: draw as a connected path; false: as dots
    int gw, gh;           // heat map, gw * gh <= 512, row-major, top row first
    float grid[512];      //   values 0..1
};

// The TOUCH pad the pictures are drawn on: 474 x 203 pixels on the
// PocketCHIP's 480 x 272 screen (app/touch_mode.cpp lays it out and must keep
// this size).  Points are in 0..1 pad coordinates, so a picture that should
// look round scales its x by kPadAspect.
const int kPadWidth = 474, kPadHeight = 203;
const float kPadAspect = (float)kPadHeight / (float)kPadWidth;

// One writer (the audio thread) and one reader (the UI thread) share the
// latest ScopeData through a sequence counter: the reader copies, then checks
// that no write happened meanwhile, and otherwise tries again.  Neither side
// ever waits.  (A torn copy can only produce a slightly wrong picture.)
class ScopeBox {
public:
    ScopeBox() : seq_(0) { memset(&data_, 0, sizeof(data_)); }

    // audio thread
    void publish(const ScopeData& d) {
        const unsigned s = seq_.load(std::memory_order_relaxed);
        seq_.store(s + 1, std::memory_order_relaxed);         // odd: writing
        std::atomic_thread_fence(std::memory_order_release);
        memcpy(&data_, &d, sizeof(data_));
        std::atomic_thread_fence(std::memory_order_release);
        seq_.store(s + 2, std::memory_order_release);
    }

    // UI thread.  Returns the sequence number of the copy (changes whenever
    // there is a new picture), or 0 if there is none or it could not be read.
    unsigned read(ScopeData* out) const {
        for (int attempt = 0; attempt < 4; ++attempt) {
            const unsigned s1 = seq_.load(std::memory_order_acquire);
            if (s1 == 0 || (s1 & 1u)) continue;
            memcpy(out, &data_, sizeof(data_));
            std::atomic_thread_fence(std::memory_order_acquire);
            if (seq_.load(std::memory_order_relaxed) == s1) return s1;
        }
        return 0;
    }
    unsigned sequence() const { return seq_.load(std::memory_order_acquire); }

private:
    ScopeBox(const ScopeBox&);
    ScopeBox& operator=(const ScopeBox&);
    std::atomic<unsigned> seq_;
    ScopeData data_;
};

class SoundEngine {
public:
    virtual ~SoundEngine() {}
    // Called once from Synth::prepare(), before the audio thread exists.  The
    // ONLY place an engine may allocate.  Return false if allocation failed.
    virtual bool init(float rate, unsigned max_frames) { (void)rate; (void)max_frames; return true; }
    // Back to a neutral state.  Called on the audio thread (engine switch,
    // waking from sleep): cheap, no allocation, no I/O.
    virtual void reset(float rate) = 0;
    // Write n mono samples, roughly -1..1, to out.  An engine with a stereo
    // image (has_side() == true) also writes n samples to side, which is added
    // to the left channel and subtracted from the right after the mono
    // effects; other engines must leave side alone.  Audio thread: no
    // allocation, locks or I/O.
    virtual void render(float* out, float* side, unsigned n, const EngineBlock& b) = 0;
    virtual bool has_side() const { return false; }
    // Read access to the instrument's own recent output (may be NULL).
    virtual void set_memory(const MemoryRing* m) { (void)m; }
    // UI thread: copy the engine's latest picture.  0 = none.
    unsigned read_scope(ScopeData* out) const { return scope_.read(out); }

protected:
    ScopeBox scope_;      // engines publish to it from render(), ~30 times a second
};

// Small deterministic noise source for engines (not for anything statistical).
struct Lcg {
    uint32_t state;
    Lcg() : state(0x1234567u) {}
    inline uint32_t next() { state = state * 1664525u + 1013904223u; return state; }
    inline float bipolar() { return (float)(int32_t)next() * (1.0f / 2147483648.0f); }  // -1..1
    inline float unit() { return (float)(next() >> 8) * (1.0f / 16777216.0f); }          // 0..1
};

}  // namespace fr

#endif

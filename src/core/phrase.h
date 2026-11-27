// Phrases and the generator that makes them.
//
// A phrase is a loop of sixteenth-note steps.  Each step holds a scale index
// (0 = the root at the bottom of the range, count = the root an octave up),
// a length in steps (0 = rest) and a velocity.  Because steps hold scale
// indices and not pitches, the same phrase can be heard in any key or mode,
// and transposed by scale steps, without being regenerated.
//
// Generation is deterministic: the same seed and settings always give the
// same phrase, so any accident can be found again.
#ifndef FRAGMENTS_CORE_PHRASE_H
#define FRAGMENTS_CORE_PHRASE_H

#include <stddef.h>
#include <stdint.h>

namespace fr {

enum { kMaxSteps = 32 };

struct Step {
    int8_t degree;   // scale index
    uint8_t len;     // gate length in steps; 0 = rest
    uint8_t vel;     // 1..127
};

enum Strategy {
    kStratWalk = 0,   // scale-aware random walk with small steps
    kStratMotif,      // a short motif repeated, shifted and varied
    kStratArp,        // chord tones in a rising / falling pattern
    kStratCall,       // call and response: an answer that mirrors the question
    kStratWeighted,   // each note chosen by probability, chord tones favoured
    kNumStrategies
};
extern const char* const kStrategyNames[kNumStrategies];

// All 0..1 except where noted.
struct GenParams {
    int strategy;
    int length;        // 8, 16 or 32 steps
    int span;          // highest scale index allowed (e.g. 14 = two octaves of a 7-note scale)
    float density;     // how many steps carry a note
    float complexity;  // rhythmic: 0 = on the beats, 1 = syncopated
    float repetition;  // how strongly later bars copy earlier ones
    float range;       // how large melodic leaps may be
    float note_len;    // short and detached -> long and tied
    float chaos;       // how much a mutation changes
};

struct Phrase {
    uint32_t seed;
    int strategy;
    int length;
    Step steps[kMaxSteps];
};

// Small deterministic generator (xorshift32); never returns to a zero state.
struct Rng {
    uint32_t s;
    explicit Rng(uint32_t seed) : s(seed ? seed : 0x9E3779B9u) { next(); next(); }
    inline uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    inline float unit() { return (float)(next() >> 8) * (1.0f / 16777216.0f); }   // 0 <= x < 1
    inline int below(int n) { return n > 0 ? (int)(next() % (uint32_t)n) : 0; }
    inline bool chance(float p) { return unit() < p; }
};

void phrase_generate(Phrase* p, const GenParams& g, uint32_t seed);
// Change some notes or rhythms in place; `step` makes each call different but repeatable.
void phrase_mutate(Phrase* p, const GenParams& g, uint32_t step);
// Shift every note by a number of scale steps, folding into 0..span.
void phrase_transpose(Phrase* p, int scale_steps, int span);
int phrase_note_count(const Phrase& p);
bool phrase_equal(const Phrase& a, const Phrase& b);

// Text form, for files:  header lines then "step <i> <degree> <len> <vel>".
int phrase_to_text(const Phrase& p, char* buf, size_t len);
bool phrase_from_text(const char* text, Phrase* p);

}  // namespace fr

#endif

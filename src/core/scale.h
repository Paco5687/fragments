// Scales, modes and the degree-based note model.
//
// Notes are addressed by a "scale index": 0 is the root, count is the root an
// octave up, negative values go down.  Because the index is independent of the
// scale, a phrase stored as indices can be replayed in any mode or key.
#ifndef FRAGMENTS_CORE_SCALE_H
#define FRAGMENTS_CORE_SCALE_H

namespace fr {

struct Scale {
    const char* name;        // full name for menus and documentation
    const char* short_name;  // <= 7 characters, for buttons
    int count;               // notes per octave
    int steps[12];           // semitones above the root, ascending
};

enum { kNumScales = 15 };
extern const Scale kScales[kNumScales];

enum ScaleId {
    kScaleChromatic = 0, kScaleIonian, kScaleDorian, kScalePhrygian, kScaleLydian,
    kScaleMixolydian, kScaleAeolian, kScaleLocrian, kScaleMajorPenta, kScaleMinorPenta,
    kScaleBlues, kScaleHarmonicMinor, kScaleMelodicMinor, kScaleWholeTone, kScaleDiminished
};

// "C", "C#", ... for a pitch class 0..11.
const char* pitch_class_name(int pc);
// "C#4" style label for a MIDI note (middle C = C4 = 60).
void midi_note_name(int midi, char* out, int outlen);

// Semitones above the root for a scale index (may be negative or beyond one octave).
int scale_index_to_semitones(const Scale& s, int index);
// Nearest scale index at or below the given semitone offset from the root.
int semitones_to_scale_index(const Scale& s, int semitones);
// True if the pitch class (relative to the root) belongs to the scale.
bool scale_contains(const Scale& s, int semitones);

inline float midi_to_hz(float midi);

}  // namespace fr

#include <math.h>
inline float fr::midi_to_hz(float midi) { return 440.0f * exp2f((midi - 69.0f) * (1.0f / 12.0f)); }

#endif

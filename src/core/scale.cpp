#include "core/scale.h"

#include <stdio.h>

namespace fr {

const Scale kScales[kNumScales] = {
    {"CHROMATIC",        "CHROM",   12, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}},
    {"IONIAN (MAJOR)",   "MAJOR",    7, {0, 2, 4, 5, 7, 9, 11}},
    {"DORIAN",           "DORIAN",   7, {0, 2, 3, 5, 7, 9, 10}},
    {"PHRYGIAN",         "PHRYG",    7, {0, 1, 3, 5, 7, 8, 10}},
    {"LYDIAN",           "LYDIAN",   7, {0, 2, 4, 6, 7, 9, 11}},
    {"MIXOLYDIAN",       "MIXO",     7, {0, 2, 4, 5, 7, 9, 10}},
    {"AEOLIAN (MINOR)",  "MINOR",    7, {0, 2, 3, 5, 7, 8, 10}},
    {"LOCRIAN",          "LOCRIAN",  7, {0, 1, 3, 5, 6, 8, 10}},
    {"MAJOR PENTATONIC", "MAJ PEN",  5, {0, 2, 4, 7, 9}},
    {"MINOR PENTATONIC", "MIN PEN",  5, {0, 3, 5, 7, 10}},
    {"BLUES",            "BLUES",    6, {0, 3, 5, 6, 7, 10}},
    {"HARMONIC MINOR",   "HARM MN",  7, {0, 2, 3, 5, 7, 8, 11}},
    {"MELODIC MINOR",    "MEL MN",   7, {0, 2, 3, 5, 7, 9, 11}},
    {"WHOLE TONE",       "WHOLE",    6, {0, 2, 4, 6, 8, 10}},
    {"DIMINISHED",       "DIMIN",    8, {0, 2, 3, 5, 6, 8, 9, 11}},
};

static const char* const kPitchNames[12] = {"C", "C#", "D", "D#", "E", "F",
                                            "F#", "G", "G#", "A", "A#", "B"};

const char* pitch_class_name(int pc) { return kPitchNames[((pc % 12) + 12) % 12]; }

void midi_note_name(int midi, char* out, int outlen) {
    // floor division so that negative notes still name correctly
    int octave = (midi >= 0 ? midi / 12 : -((11 - midi) / 12)) - 1;
    snprintf(out, (size_t)outlen, "%s%d", pitch_class_name(midi), octave);
}

int scale_index_to_semitones(const Scale& s, int index) {
    int octave = index >= 0 ? index / s.count : -((s.count - 1 - index) / s.count);
    int degree = index - octave * s.count;
    return octave * 12 + s.steps[degree];
}

int semitones_to_scale_index(const Scale& s, int semitones) {
    int octave = semitones >= 0 ? semitones / 12 : -((11 - semitones) / 12);
    int within = semitones - octave * 12;
    int degree = 0;
    for (int i = 0; i < s.count; ++i)
        if (s.steps[i] <= within) degree = i;
    return octave * s.count + degree;
}

bool scale_contains(const Scale& s, int semitones) {
    int within = ((semitones % 12) + 12) % 12;
    for (int i = 0; i < s.count; ++i)
        if (s.steps[i] == within) return true;
    return false;
}

}  // namespace fr

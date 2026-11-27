// Standard MIDI File export of a phrase (format 0, one pass through the loop).
#ifndef FRAGMENTS_CORE_MIDI_FILE_H
#define FRAGMENTS_CORE_MIDI_FILE_H

#include <stddef.h>

#include "core/phrase.h"
#include "core/scale.h"

namespace fr {

// Builds the file in memory; returns its size, or 0 if buf is too small.
// low_midi is the pitch of scale index 0.  96 ticks per quarter note.
size_t midi_build(const Phrase& p, int low_midi, const Scale& scale, int tempo_bpm,
                  unsigned char* buf, size_t len);
bool midi_write_phrase(const char* path, const Phrase& p, int low_midi, const Scale& scale, int tempo_bpm);

}  // namespace fr

#endif

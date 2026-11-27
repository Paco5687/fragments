// Saved phrases: eight slots plus "current" (what was on screen at exit).
// A phrase file holds the notes, the seed and settings that produced them,
// and the complete instrument settings, so a discovery comes back as it was.
#ifndef FRAGMENTS_CORE_PHRASE_STORE_H
#define FRAGMENTS_CORE_PHRASE_STORE_H

#include <stddef.h>

#include "core/phrase.h"
#include "core/settings.h"

namespace fr {

enum { kNumPhraseSlots = 8, kPhraseCurrent = -1 };

// dir is the phrases folder; slot is 0..7 or kPhraseCurrent.
void phrase_path(const char* dir, int slot, char* buf, size_t len);
bool phrase_slot_exists(const char* dir, int slot);
// Saving over a slot keeps the previous contents as <file>.bak.
bool phrase_save(const char* dir, int slot, const Phrase& p, const Settings& st);
// Restores the phrase and the settings saved with it; the current volume and
// recording preferences are kept.
bool phrase_load(const char* dir, int slot, Phrase* p, Settings* st);

}  // namespace fr

#endif

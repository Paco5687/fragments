// Persistent instrument state and presets.
//
// Stored as a versioned "key value" text file.  Unknown keys are ignored and
// missing keys keep their defaults, so older and newer versions can read each
// other's files; settings_load() migrates older versions forward.  All
// continuous controls are normalised 0..1; the audio code owns the mapping to
// real units.
#ifndef FRAGMENTS_CORE_SETTINGS_H
#define FRAGMENTS_CORE_SETTINGS_H

#include <stddef.h>

namespace fr {

// Version history:
//   1  first release: one engine (PURE) with keys "shape" and "harm"
//   2  four engines with three macros each ("pure_a" ...), chorus, reverb;
//      the Y-axis target list was renumbered
//   3  more engines, two effects on a second page (fx1, fx2 and their aux
//      controls), two more Y-axis targets appended; version 2 files load as is
//   4  seven more engines, three effects on a third page (fx3, fx4, fx5 and
//      their aux controls), three more Y-axis targets appended; older files
//      load with the third page off
enum { kSettingsVersion = 4 };

enum PitchMode { kPitchFree = 0, kPitchChromatic, kPitchScale, kNumPitchModes };
enum HoldMode { kHoldOff = 0, kHoldLatch, kHoldDrone, kNumHoldModes };
enum YTarget {
    kYEngA = 0, kYEngB, kYEngC, kYCutoff, kYReso, kYDrive, kYDelayMix, kYDelayFb,
    kYChorus, kYReverb, kYVolume,
    kYFx1, kYFx2,      // appended in version 3, so older files keep their meaning
    kYFx3, kYFx4, kYFx5,   // appended in version 4
    kNumYTargets
};

enum EngineId {
    kEnginePure = 0, kEngineGlass, kEngineDrift, kEngineDust,
    // the module (audio/module.h), in the same order
    kEngineThroat, kEngineMorpho, kEngineRoom, kEngineNand, kEngineAccord,
    kEngineWires, kEngineHive, kEngineSpiral, kEngineGhost, kEngineBounce, kEngineFrost, kEngineBitrot,
    kNumEngines
};
enum { kEngineParams = 3 };

struct EngineInfo {
    const char* name;
    const char* tag;                       // a few words for the engine picker
    const char* key;                       // settings-file prefix
    const char* param[kEngineParams];      // slider labels
    const char* param_short[kEngineParams];  // <= 7 characters, for buttons
    const char* description;
};
extern const EngineInfo kEngineInfo[kNumEngines];

// The effects of the second and third effects pages, in the order of the
// chain: RUIN and SWARM on page 2; CATMAP, ZENO and XRUN on page 3.
enum { kNumFxSlots = 5, kFxPage3First = 2 };
struct EffectInfo {
    const char* name;          // <= 6 characters
    const char* amount_name;   // slider labels
    const char* aux_name;
    const char* description;   // one line for the effects page
};
extern const EffectInfo kEffectInfo[kNumFxSlots];

struct Settings {
    // musical
    int root;         // pitch class 0..11
    int scale;        // index into kScales
    int pitch_mode;   // PitchMode
    int octave;       // lowest octave of the pad, 1..6 (C3 = octave 3)
    int span;         // pad width in octaves, 1..4
    int tempo;        // BPM (used from phase 5)
    // performance
    int y_target;     // YTarget
    int hold;         // HoldMode
    float volume;
    // sound: every engine remembers its own three macro controls
    int engine;       // EngineId
    float eng[kNumEngines][kEngineParams];
    float attack, release, glide;
    // effects
    int fx_on;
    float cutoff, reso, drive;
    float delay_time, delay_fb, delay_mix;
    float chorus, reverb;
    float fx1, fx1_aux, fx2, fx2_aux;   // the second effects page (RUIN, SWARM)
    float fx3, fx3_aux, fx4, fx4_aux, fx5, fx5_aux;   // the third (CATMAP, ZENO, XRUN)
    // capture (preferences, not part of a sound: presets do not change them)
    int auto_capture;      // record automatically when something is played
    float cap_preroll;     // 0..1 -> 0..10 s kept from before the first note
    float cap_timeout;     // 0..1 -> 1..10 s of silence that ends a take
    float cap_threshold;   // 0..1 -> -70..-30 dBFS: quieter than this is silence
    float cap_min;         // 0..1 -> 0..10 s: shorter bursts are not kept
    // generator (kept with the player, not with a sound)
    int gen_strategy;      // Strategy
    int gen_length;        // 8, 16 or 32 steps
    int gen_seed;          // 0..16777215
    int gen_evolve;        // the phrase mutates by itself every other pass
    float gen_density, gen_complexity, gen_repeat, gen_range, gen_notelen, gen_chaos;
};

void settings_defaults(Settings* s);

// Returns false if the file is missing or unreadable (s keeps its contents).
bool settings_load(const char* path, Settings* s);
bool settings_save(const char* path, const Settings& s);  // atomic
// The same text settings_save() writes; returns its length.  A settings file
// is at most kSettingsTextMax bytes (about 1.5 KB are used with 16 engines).
enum { kSettingsTextMax = 8192 };
int settings_to_text(const Settings& s, char* buf, size_t len);

void settings_path(char* buf, size_t len);              // ~/.config/fragments/state.conf
void preset_path(int slot, char* buf, size_t len);      // ~/.local/share/fragments/presets/preset-N.conf

// 24 slots: 1-8 the original sounds, 9-16 the module's first batch, 17-24 its second.
enum { kNumPresets = 24, kPresetsPerBank = 8 };
// True if the player has saved something in this slot.
bool preset_exists(int slot);
// Saving keeps the previous contents of the slot as preset-N.conf.bak.
bool preset_save(int slot, const Settings& s);
// Loads the player's preset if the slot has one, otherwise the built-in
// factory sound for that slot.  The current volume is always kept; factory
// sounds also keep the current key, scale, range and hold.
bool preset_load(int slot, Settings* s, bool* was_factory);
const char* factory_preset_name(int slot);
void factory_preset(int slot, Settings* s);

// Pointer to the Settings field a Y target controls (for the current engine).
float* y_target_field(Settings* s, int target);
const char* y_target_name(int target, int engine);
// True for an engine control whose middle means "still" (its slider gets a
// centre mark): SPIRAL's CLIMB.
bool engine_param_centred(int engine, int param);
const char* pitch_mode_name(int mode);
const char* hold_mode_name(int mode);

}  // namespace fr

#endif

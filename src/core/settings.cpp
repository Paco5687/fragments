#include "core/settings.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/scale.h"
#include "core/util.h"

namespace fr {

const EngineInfo kEngineInfo[kNumEngines] = {
    {"PURE", "CLEAN TONE", "pure", {"SHAPE", "HARMONICS", "VIBRATO"}, {"SHAPE", "HARM", "VIBRATO"},
     "clean sine that rounds into a soft square"},
    {"GLASS", "BELLS, METAL", "glass", {"RATIO", "BRIGHTNESS", "SHIMMER"}, {"RATIO", "BRIGHT", "SHIMMER"},
     "struck bells and metallic tones"},
    {"DRIFT", "WANDERING SAWS", "drift", {"DETUNE", "COLOUR", "DRIFT"}, {"DETUNE", "COLOUR", "DRIFT"},
     "three wandering oscillators, pads and swarms"},
    {"DUST", "LO-FI, NOISE", "dust", {"GRIT", "NOISE", "FLUTTER"}, {"GRIT", "NOISE", "FLUTTER"},
     "lo-fi, bit-crushed and noisy"},
    // the module (keep the order of ModuleEngines::engines in audio/module.h)
    {"THROAT", "OVERTONE SONG", "throat", {"OVERTON", "FOCUS", "GROWL"}, {"OVERTON", "FOCUS", "GROWL"},
     "a drone that whistles its own harmonics"},
    {"MORPHO", "LIVING TISSUE", "morpho", {"FEED", "GROWTH", "WARP"}, {"FEED", "GROWTH", "WARP"},
     "a living organism grown from your past"},
    {"ROOM", "LUCIER'S ROOM", "room", {"AGO", "RING", "WALLS"}, {"AGO", "RING", "WALLS"},
     "your past, re-sung through a room"},
    {"NAND", "ROTTING FLASH", "nand", {"WEAR", "BITS", "SCRUB"}, {"WEAR", "BITS", "SCRUB"},
     "chip waves in flash memory that rots"},
    {"ACCORD", "TWO VOICES", "accord", {"RATIO", "PULL", "RING"}, {"RATIO", "PULL", "RING"},
     "one finger, two voices that lock into chords"},
    // the module's second batch
    {"WIRES", "AEOLIAN HARP", "wires", {"WIND", "GUSTS", "GAUGE"}, {"WIND", "GUSTS", "GAUGE"},
     "wind locks three wires onto their overtones"},
    {"HIVE", "FLOCKING BIRDS", "hive", {"SWARM", "HUNGER", "SCENT"}, {"SWARM", "HUNGER", "SCENT"},
     "birds that flock to your notes and overtones"},
    {"SPIRAL", "ENDLESS STAIR", "spiral", {"CLIMB", "STACK", "HELIX"}, {"CLIMB", "STACK", "HELIX"},
     "a staircase that rises or falls forever"},
    {"GHOST", "PHANTOM PITCH", "ghost", {"LIFT", "SHIFT", "VANISH"}, {"LIFT", "SHIFT", "VANISH"},
     "the pitch you hear is never physically there"},
    {"BOUNCE", "BOUNCING BALL", "bounce", {"SHAKE", "ELASTIC", "SKIN"}, {"SHAKE", "ELASTIC", "SKIN"},
     "a ball on a shaking table grows undertones"},
    {"FROST", "FROZEN CHAOS", "frost", {"FOLD", "BLUR", "LEASH"}, {"FOLD", "BLUR", "LEASH"},
     "a waveform that rewrites itself every cycle"},
    {"BITROT", "LEAKING CELLS", "bitrot", {"READ", "ROT", "SCRUB"}, {"READ", "ROT", "SCRUB"},
     "a flash page that leaks, heals and mutates"},
};

const EffectInfo kEffectInfo[kNumFxSlots] = {
    {"RUIN", "KEEP", "ROT", "a tape loop of everything you play, slowly disintegrating"},
    {"SWARM", "SWARM", "SYNC", "four creatures call your mix in a rhythm of their own"},
    {"CATMAP", "MIX", "TWIST", "the cat map scrambles your last 1.45 s; let go and it dreams"},
    {"ZENO", "DEPTH", "RUSH", "a tremolo that speeds up forever and never gets faster"},
    {"XRUN", "LOAD", "BUFFER", "the machine's own dropouts, played on purpose"},
};

// Default macro values per engine: the sound you get when you first pick it.
const float kEngineDefaults[kNumEngines][kEngineParams] = {
    {0.25f, 0.30f, 0.30f},   // PURE:  shape, harmonics, vibrato
    {0.45f, 0.50f, 0.30f},   // GLASS: ratio, brightness, shimmer
    {0.50f, 0.50f, 0.45f},   // DRIFT: detune, colour, drift
    {0.40f, 0.35f, 0.35f},   // DUST:  grit, noise, flutter
    {0.40f, 0.80f, 0.00f},   // THROAT: overtone, focus, growl
    {0.50f, 0.60f, 0.60f},   // MORPHO: feed, growth, warp (below ~0.45 it settles into a still lattice)
    {0.45f, 0.68f, 0.33f},   // ROOM:   ago, ring, walls (0.33 = the pipe detent; 0.68: notes sing their own pitch)
    {0.50f, 0.55f, 0.30f},   // NAND:   wear, bits, scrub (audibly worn from the first touch)
    {0.48f, 0.50f, 0.00f},   // ACCORD: ratio, pull, ring (0.48 locks to an exact 3/2 that PULL can unlock)
    {0.44f, 0.40f, 0.50f},   // WIRES:  wind, gusts, gauge (harmonics 4:5:6, a major triad two octaves up)
    {0.25f, 0.85f, 0.50f},   // HIVE:   swarm, hunger, scent (birds settle on the overtones within a quarter tone)
    {0.50f, 0.00f, 0.35f},   // SPIRAL: climb (0.5 = still), stack (octaves), helix
    {0.30f, 0.00f, 0.00f},   // GHOST:  lift, shift, vanish (0.30: harmonics 4 and up, no fundamental)
    {0.72f, 0.14f, 0.20f},   // BOUNCE: shake, elastic, skin (the period-2 window: an octave down)
    {0.40f, 0.35f, 0.25f},   // FROST:  fold, blur, leash (a crystal: odd harmonics, a hollow square)
    {0.50f, 0.75f, 0.40f},   // BITROT: read, rot, scrub (rot 0.5 is nearly frozen; 0.75 fizzes within seconds)
};

namespace {

enum { kLoadOnly = 1 };

struct Field {
    char key[16];
    char type;      // 'i' or 'f'
    size_t offset;
    float lo, hi;
    int flags;
};

#define FI(name, lo, hi) {#name, 'i', offsetof(Settings, name), (float)(lo), (float)(hi), 0}
#define FF(name) {#name, 'f', offsetof(Settings, name), 0.0f, 1.0f, 0}
#define ENG_OFF(e, p) (offsetof(Settings, eng) + ((e) * kEngineParams + (p)) * sizeof(float))

// 47 shared fields + 3 per engine + 2 old names: 97 with sixteen engines.
// Room for more engines; add() refuses rather than writes past the end.
enum { kMaxFields = 160 };
Field g_fields[kMaxFields];
int g_num_fields = 0;

void add(const Field& f) {
    if (g_num_fields < kMaxFields) g_fields[g_num_fields++] = f;
    else fprintf(stderr, "settings: field table full, '%s' is not saved\n", f.key);
}

void build_fields() {
    if (g_num_fields) return;
    const Field base[] = {
        FI(root, 0, 11), FI(scale, 0, kNumScales - 1), FI(pitch_mode, 0, kNumPitchModes - 1),
        FI(octave, 1, 6), FI(span, 1, 4), FI(tempo, 40, 240),
        FI(y_target, 0, kNumYTargets - 1), FI(hold, 0, kNumHoldModes - 1), FF(volume),
        FI(engine, 0, kNumEngines - 1), FF(attack), FF(release), FF(glide),
        FI(fx_on, 0, 1), FF(cutoff), FF(reso), FF(drive),
        FF(delay_time), FF(delay_fb), FF(delay_mix), FF(chorus), FF(reverb),
        FF(fx1), FF(fx1_aux), FF(fx2), FF(fx2_aux),
        FF(fx3), FF(fx3_aux), FF(fx4), FF(fx4_aux), FF(fx5), FF(fx5_aux),
        FI(auto_capture, 0, 1), FF(cap_preroll), FF(cap_timeout), FF(cap_threshold), FF(cap_min),
        FI(gen_strategy, 0, 4), FI(gen_length, 8, 32), FI(gen_seed, 0, 16777215), FI(gen_evolve, 0, 1),
        FF(gen_density), FF(gen_complexity), FF(gen_repeat), FF(gen_range), FF(gen_notelen), FF(gen_chaos),
    };
    for (size_t i = 0; i < sizeof(base) / sizeof(base[0]); ++i) add(base[i]);
    for (int e = 0; e < kNumEngines; ++e) {
        for (int p = 0; p < kEngineParams; ++p) {
            Field f;
            memset(&f, 0, sizeof(f));
            snprintf(f.key, sizeof(f.key), "%s_%c", kEngineInfo[e].key, 'a' + p);
            f.type = 'f';
            f.offset = ENG_OFF(e, p);
            f.lo = 0.0f;
            f.hi = 1.0f;
            add(f);
        }
    }
    // version 1 names, read but never written
    const Field old_shape = {"shape", 'f', ENG_OFF(kEnginePure, 0), 0.0f, 1.0f, kLoadOnly};
    const Field old_harm = {"harm", 'f', ENG_OFF(kEnginePure, 1), 0.0f, 1.0f, kLoadOnly};
    add(old_shape);
    add(old_harm);
}

// Version 1 numbered the Y targets HARM, SHAPE, CUTOFF, RESO, DRIVE, DLY MIX, DLY FB, VOLUME.
void migrate_from_v1(Settings* s, int raw_y_target) {
    static const int map[8] = {kYEngB, kYEngA, kYCutoff, kYReso, kYDrive, kYDelayMix, kYDelayFb, kYVolume};
    if (raw_y_target >= 0 && raw_y_target < 8) s->y_target = map[raw_y_target];
}

}  // namespace

void settings_defaults(Settings* s) {
    memset(s, 0, sizeof(*s));
    s->root = 2;                 // D
    s->scale = kScaleDorian;
    s->pitch_mode = kPitchScale;
    s->octave = 3;
    s->span = 2;
    s->tempo = 100;
    s->y_target = kYEngB;
    s->hold = kHoldOff;
    s->volume = 0.6f;
    s->engine = kEngineDrift;
    for (int e = 0; e < kNumEngines; ++e)
        for (int p = 0; p < kEngineParams; ++p) s->eng[e][p] = kEngineDefaults[e][p];
    s->attack = 0.30f;
    s->release = 0.62f;
    s->glide = 0.15f;
    s->fx_on = 1;
    s->cutoff = 1.0f;
    s->reso = 0.15f;
    s->drive = 0.0f;
    s->delay_time = 0.62f;
    s->delay_fb = 0.35f;
    s->delay_mix = 0.22f;
    s->chorus = 0.35f;
    s->reverb = 0.40f;
    s->fx1 = 0.0f;
    s->fx1_aux = 0.3f;          // RUIN's ROT: holes within the first couple of minutes
    s->fx2 = 0.0f;
    s->fx2_aux = 0.2f;          // SWARM's SYNC: the creatures take turns (a rotating hocket)
    s->fx3 = 0.0f;
    s->fx3_aux = 0.0f;          // CATMAP's TWIST: a straight echo; the dream walks all ten maps and comes home
    s->fx4 = 0.0f;
    s->fx4_aux = 0.8f;          // ZENO's RUSH: 0.5 holds still; 0.8 rushes, an octave of tempo every 7.7 s
    s->fx5 = 0.0f;
    s->fx5_aux = 0.5843f;        // XRUN's BUFFER: 1024 frames, the instrument's own buffer (a 43 Hz motorboat)
    s->auto_capture = 1;
    s->cap_preroll = 0.30f;     // 3 s
    s->cap_timeout = 0.333f;    // 4 s
    s->cap_threshold = 0.50f;   // -50 dBFS
    s->cap_min = 0.20f;         // 2 s
    s->gen_strategy = 1;        // MOTIF
    s->gen_length = 16;
    s->gen_seed = 1977;
    s->gen_evolve = 0;
    s->gen_density = 0.55f;
    s->gen_complexity = 0.35f;
    s->gen_repeat = 0.60f;
    s->gen_range = 0.35f;
    s->gen_notelen = 0.45f;
    s->gen_chaos = 0.30f;
}

bool settings_load(const char* path, Settings* s) {
    build_fields();
    char buf[kSettingsTextMax];
    if (read_file(path, buf, sizeof(buf)) < 0) return false;
    int version = 0;
    int raw_y_target = -1;
    char* save = NULL;
    for (char* line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        if (line[0] == '#') continue;
        char key[32];
        double value;   // double: integers up to 2^24 (the generator seed) must come back exactly
        if (sscanf(line, "%31s %lf", key, &value) != 2) continue;
        if (!(value == value) || value > 1e9 || value < -1e9) continue;   // nan, inf, nonsense: keep the default
        if (!strcmp(key, "version")) { version = (int)value; continue; }
        if (!strcmp(key, "y_target")) raw_y_target = (int)value;
        for (int i = 0; i < g_num_fields; ++i) {
            const Field& f = g_fields[i];
            if (strcmp(key, f.key) != 0) continue;
            value = clampv(value, (double)f.lo, (double)f.hi);
            if (f.type == 'i') *(int*)((char*)s + f.offset) = (int)floor(value + 0.5);
            else *(float*)((char*)s + f.offset) = (float)value;
            break;
        }
    }
    if (version < 1) return false;   // not one of our files
    if (version == 1) {
        migrate_from_v1(s, raw_y_target);
        s->engine = kEnginePure;     // the only engine version 1 had
    }
    if (version < 4) {
        // An effects page that did not exist yet: a sound saved before it has
        // it off, whatever happens to be set when the file is loaded.
        Settings d;
        settings_defaults(&d);
        if (version < 3) {
            s->fx1 = d.fx1; s->fx1_aux = d.fx1_aux;
            s->fx2 = d.fx2; s->fx2_aux = d.fx2_aux;
        }
        s->fx3 = d.fx3; s->fx3_aux = d.fx3_aux;
        s->fx4 = d.fx4; s->fx4_aux = d.fx4_aux;
        s->fx5 = d.fx5; s->fx5_aux = d.fx5_aux;
    }
    // A newer file may contain keys we do not know: they were skipped above.
    return true;
}

int settings_to_text(const Settings& s, char* buf, size_t len) {
    build_fields();
    int n = snprintf(buf, len, "# FRAGMENTS settings\nversion %d\n", (int)kSettingsVersion);
    for (int i = 0; i < g_num_fields && n < (int)len - 64; ++i) {
        const Field& f = g_fields[i];
        if (f.flags & kLoadOnly) continue;
        if (f.type == 'i')
            n += snprintf(buf + n, len - n, "%s %d\n", f.key, *(const int*)((const char*)&s + f.offset));
        else
            n += snprintf(buf + n, len - n, "%s %.4f\n", f.key,
                          (double)*(const float*)((const char*)&s + f.offset));
    }
    return n;
}

bool settings_save(const char* path, const Settings& s) {
    char buf[kSettingsTextMax];
    const int n = settings_to_text(s, buf, sizeof(buf));
    return write_file_atomic(path, buf, (size_t)n);
}

void settings_path(char* buf, size_t len) {
    snprintf(buf, len, "%s/.config/fragments/state.conf", home_dir());
}

void preset_path(int slot, char* buf, size_t len) {
    snprintf(buf, len, "%s/.local/share/fragments/presets/preset-%d.conf", home_dir(), slot + 1);
}

bool preset_exists(int slot) {
    char path[300];
    preset_path(slot, path, sizeof(path));
    return file_exists(path);
}

bool preset_save(int slot, const Settings& s) {
    char path[300], bak[320];
    preset_path(slot, path, sizeof(path));
    if (file_exists(path)) {
        // keep the previous version so an accidental overwrite can be undone
        snprintf(bak, sizeof(bak), "%s.bak", path);
        char old[kSettingsTextMax];
        long n = read_file(path, old, sizeof(old));
        if (n > 0) write_file_atomic(bak, old, (size_t)n);
    }
    return settings_save(path, s);
}

// ---- factory sounds ---------------------------------------------------------

namespace {

struct Factory {
    const char* name;
    int engine;
    float a, b, c;
    float attack, release, glide;
    float cutoff, reso, drive;
    float delay_time, delay_fb, delay_mix;
    float chorus, reverb;
    int y_target;
    float fx1, fx1_aux, fx2, fx2_aux;
};

const Factory kFactory[] = {
    // name          engine        a      b      c     att    rel    gli    cut    res    drv    dtime  dfb    dmix   cho    rev   Y        fx1    aux    fx2    aux
    {"DRIFT PAD",   kEngineDrift, 0.50f, 0.45f, 0.50f, 0.70f, 0.78f, 0.25f, 0.72f, 0.20f, 0.00f, 0.70f, 0.40f, 0.20f, 0.50f, 0.60f, kYCutoff, 0.00f, 0.30f, 0.00f, 0.20f},
    {"GLASS BELL",  kEngineGlass, 0.45f, 0.55f, 0.30f, 0.00f, 0.80f, 0.05f, 1.00f, 0.00f, 0.00f, 0.66f, 0.45f, 0.28f, 0.20f, 0.55f, kYEngB, 0.00f, 0.30f, 0.00f, 0.20f},
    {"PURE LEAD",   kEnginePure,  0.55f, 0.25f, 0.45f, 0.18f, 0.50f, 0.45f, 0.80f, 0.35f, 0.10f, 0.60f, 0.40f, 0.30f, 0.25f, 0.30f, kYCutoff, 0.00f, 0.30f, 0.00f, 0.20f},
    {"DUST RADIO",  kEngineDust,  0.45f, 0.30f, 0.45f, 0.10f, 0.50f, 0.10f, 0.85f, 0.20f, 0.15f, 0.55f, 0.50f, 0.30f, 0.15f, 0.25f, kYEngA, 0.00f, 0.30f, 0.00f, 0.20f},
    {"SUPERSAW",    kEngineDrift, 0.65f, 0.90f, 0.20f, 0.20f, 0.55f, 0.15f, 0.82f, 0.25f, 0.20f, 0.50f, 0.30f, 0.18f, 0.60f, 0.35f, kYCutoff, 0.00f, 0.30f, 0.00f, 0.20f},
    {"FM METAL",    kEngineGlass, 0.85f, 0.75f, 0.10f, 0.00f, 0.60f, 0.05f, 1.00f, 0.00f, 0.25f, 0.45f, 0.35f, 0.20f, 0.10f, 0.35f, kYEngA, 0.00f, 0.30f, 0.00f, 0.20f},
    {"SINE CHOIR",  kEnginePure,  0.05f, 0.45f, 0.35f, 0.72f, 0.80f, 0.55f, 1.00f, 0.00f, 0.00f, 0.74f, 0.50f, 0.25f, 0.70f, 0.70f, kYEngB, 0.00f, 0.30f, 0.00f, 0.20f},
    {"NOISE WIND",  kEngineDust,  0.08f, 0.95f, 0.60f, 0.78f, 0.82f, 0.30f, 0.70f, 0.45f, 0.00f, 0.70f, 0.45f, 0.25f, 0.30f, 0.70f, kYEngB, 0.00f, 0.30f, 0.00f, 0.20f},
    // the module's first batch: slots 9-16 (fx1 = RUIN keep/rot, fx2 = SWARM swarm/sync)
    {"SYGYT",       kEngineThroat, 0.45f, 0.85f, 0.00f, 0.25f, 0.60f, 0.30f, 1.00f, 0.00f, 0.00f, 0.62f, 0.35f, 0.20f, 0.15f, 0.50f, kYEngA, 0.00f, 0.25f, 0.00f, 0.20f},
    {"KARGYRAA",    kEngineThroat, 0.35f, 0.90f, 0.45f, 0.30f, 0.70f, 0.20f, 1.00f, 0.00f, 0.10f, 0.70f, 0.30f, 0.15f, 0.10f, 0.60f, kYEngC, 0.00f, 0.25f, 0.00f, 0.20f},
    {"MITOSIS",     kEngineMorpho, 0.47f, 0.60f, 0.60f, 0.35f, 0.70f, 0.15f, 0.85f, 0.10f, 0.00f, 0.66f, 0.40f, 0.20f, 0.40f, 0.55f, kYEngA, 0.00f, 0.25f, 0.00f, 0.20f},
    {"HEARTBEAT",   kEngineMorpho, 0.55f, 0.80f, 0.50f, 0.20f, 0.60f, 0.10f, 0.80f, 0.15f, 0.10f, 0.55f, 0.30f, 0.15f, 0.30f, 0.45f, kYEngB, 0.00f, 0.25f, 0.50f, 0.90f},
    {"I AM ROOM",   kEngineRoom,   0.45f, 0.60f, 0.33f, 0.30f, 0.80f, 0.20f, 1.00f, 0.00f, 0.00f, 0.60f, 0.20f, 0.10f, 0.20f, 0.30f, kYEngB, 0.30f, 0.20f, 0.00f, 0.20f},
    {"BELL ROOM",   kEngineRoom,   0.30f, 0.75f, 1.00f, 0.10f, 0.75f, 0.10f, 1.00f, 0.00f, 0.00f, 0.66f, 0.35f, 0.20f, 0.20f, 0.50f, kYEngC, 0.00f, 0.25f, 0.00f, 0.20f},
    {"BIT ROT",     kEngineNand,   0.60f, 0.60f, 0.35f, 0.10f, 0.55f, 0.10f, 0.90f, 0.10f, 0.20f, 0.55f, 0.35f, 0.25f, 0.20f, 0.30f, kYEngA, 0.55f, 0.40f, 0.00f, 0.20f},
    {"FROG CHOIR",  kEngineAccord, 0.48f, 0.55f, 0.20f, 0.20f, 0.60f, 0.20f, 1.00f, 0.00f, 0.00f, 0.60f, 0.30f, 0.15f, 0.20f, 0.45f, kYFx2,  0.40f, 0.30f, 0.75f, 0.10f},
    // the module's second batch: slots 17-24 (their third-page effects are in kFactoryPage3 below)
    {"AEOLIAN",     kEngineWires,  0.44f, 0.40f, 0.50f, 0.35f, 0.75f, 0.20f, 1.00f, 0.00f, 0.00f, 0.66f, 0.35f, 0.15f, 0.15f, 0.60f, kYEngA, 0.20f, 0.30f, 0.00f, 0.20f},
    {"MURMURATION", kEngineHive,   0.75f, 0.40f, 0.35f, 0.45f, 0.75f, 0.50f, 1.00f, 0.00f, 0.00f, 0.66f, 0.35f, 0.15f, 0.00f, 0.60f, kYEngB, 0.00f, 0.30f, 0.00f, 0.20f},
    {"ENDLESS",     kEngineSpiral, 0.50f, 0.00f, 0.35f, 0.40f, 0.80f, 0.30f, 1.00f, 0.00f, 0.00f, 0.66f, 0.35f, 0.15f, 0.20f, 0.65f, kYEngA, 0.00f, 0.30f, 0.00f, 0.20f},
    {"SUB GHOST",   kEngineGhost,  0.15f, 0.50f, 0.00f, 0.10f, 0.40f, 0.15f, 1.00f, 0.00f, 0.00f, 0.55f, 0.30f, 0.00f, 0.00f, 0.12f, kYEngA, 0.00f, 0.30f, 0.00f, 0.20f},
    {"UNDERTONE",   kEngineBounce, 0.72f, 0.14f, 0.10f, 0.05f, 0.45f, 0.10f, 1.00f, 0.00f, 0.00f, 0.55f, 0.30f, 0.12f, 0.15f, 0.40f, kYEngA, 0.20f, 0.20f, 0.00f, 0.20f},
    {"BOILING ICE", kEngineFrost,  0.95f, 0.50f, 0.85f, 0.25f, 0.75f, 0.20f, 0.85f, 0.10f, 0.00f, 0.70f, 0.40f, 0.22f, 0.20f, 0.60f, kYEngC, 0.00f, 0.30f, 0.00f, 0.20f},
    {"LEAKY PAGE",  kEngineBitrot, 0.50f, 0.75f, 0.40f, 0.05f, 0.50f, 0.10f, 0.90f, 0.10f, 0.00f, 0.55f, 0.35f, 0.20f, 0.10f, 0.30f, kYEngA, 0.00f, 0.30f, 0.00f, 0.20f},
    {"CAT DREAM",   kEngineGlass,  0.45f, 0.50f, 0.30f, 0.02f, 0.35f, 0.00f, 1.00f, 0.00f, 0.00f, 0.62f, 0.35f, 0.00f, 0.15f, 0.25f, kYEngB, 0.00f, 0.30f, 0.00f, 0.20f},
};
const int kNumFactory = (int)(sizeof(kFactory) / sizeof(kFactory[0]));

// The third effects page of the factory sounds that use it (every other
// factory sound leaves it off, with its controls at their defaults).
struct FactoryPage3 {
    int slot;                         // 0-based preset slot
    float fx3, fx3_aux;               // CATMAP mix, twist
    float fx4, fx4_aux;               // ZENO depth, rush
    float fx5, fx5_aux;               // XRUN load, buffer
};
const FactoryPage3 kFactoryPage3[] = {
    // slot  catmap        zeno          xrun
    {17,     0.25f, 0.40f, 0.00f, 0.80f, 0.00f, 0.5843f},   // MURMURATION: the flock's past, re-cut
    {18,     0.00f, 0.00f, 0.45f, 0.80f, 0.00f, 0.5843f},   // ENDLESS: a stair that climbs over a pulse that rushes, forever
    {21,     0.25f, 0.40f, 0.00f, 0.80f, 0.00f, 0.5843f},   // BOILING ICE
    {22,     0.00f, 0.00f, 0.00f, 0.80f, 0.30f, 0.5843f},   // LEAKY PAGE: the machine's own buffer stutters under it
    {23,     0.70f, 0.00f, 0.00f, 0.80f, 0.00f, 0.5843f},   // CAT DREAM: play a phrase, let go, and it dreams
};

}  // namespace

const char* factory_preset_name(int slot) {
    return slot >= 0 && slot < kNumFactory ? kFactory[slot].name : "";
}

void factory_preset(int slot, Settings* s) {
    if (slot < 0 || slot >= kNumFactory) return;
    const Factory& f = kFactory[slot];
    s->engine = f.engine;
    s->eng[f.engine][0] = f.a;
    s->eng[f.engine][1] = f.b;
    s->eng[f.engine][2] = f.c;
    s->attack = f.attack; s->release = f.release; s->glide = f.glide;
    s->fx_on = 1;
    s->cutoff = f.cutoff; s->reso = f.reso; s->drive = f.drive;
    s->delay_time = f.delay_time; s->delay_fb = f.delay_fb; s->delay_mix = f.delay_mix;
    s->chorus = f.chorus; s->reverb = f.reverb;
    s->fx1 = f.fx1; s->fx1_aux = f.fx1_aux; s->fx2 = f.fx2; s->fx2_aux = f.fx2_aux;
    Settings d;
    settings_defaults(&d);
    s->fx3 = d.fx3; s->fx3_aux = d.fx3_aux;
    s->fx4 = d.fx4; s->fx4_aux = d.fx4_aux;
    s->fx5 = d.fx5; s->fx5_aux = d.fx5_aux;
    for (size_t i = 0; i < sizeof(kFactoryPage3) / sizeof(kFactoryPage3[0]); ++i) {
        const FactoryPage3& p = kFactoryPage3[i];
        if (p.slot != slot) continue;
        s->fx3 = p.fx3; s->fx3_aux = p.fx3_aux;
        s->fx4 = p.fx4; s->fx4_aux = p.fx4_aux;
        s->fx5 = p.fx5; s->fx5_aux = p.fx5_aux;
    }
    s->y_target = f.y_target;
}

bool preset_load(int slot, Settings* s, bool* was_factory) {
    if (slot < 0 || slot >= kNumPresets) return false;
    char path[300];
    preset_path(slot, path, sizeof(path));
    if (was_factory) *was_factory = false;
    if (file_exists(path)) {
        Settings tmp = *s;
        if (!settings_load(path, &tmp)) return false;
        // a sound does not carry the player's volume or recording preferences
        tmp.volume = s->volume;
        tmp.auto_capture = s->auto_capture;
        tmp.cap_preroll = s->cap_preroll;
        tmp.cap_timeout = s->cap_timeout;
        tmp.cap_threshold = s->cap_threshold;
        tmp.cap_min = s->cap_min;
        // ... nor the phrase generator's state
        tmp.gen_strategy = s->gen_strategy; tmp.gen_length = s->gen_length; tmp.gen_seed = s->gen_seed;
        tmp.gen_evolve = s->gen_evolve; tmp.gen_density = s->gen_density;
        tmp.gen_complexity = s->gen_complexity; tmp.gen_repeat = s->gen_repeat;
        tmp.gen_range = s->gen_range; tmp.gen_notelen = s->gen_notelen; tmp.gen_chaos = s->gen_chaos;
        *s = tmp;
        return true;
    }
    if (slot >= kNumFactory) return false;   // an empty slot with no factory sound
    factory_preset(slot, s);
    if (was_factory) *was_factory = true;
    return true;
}

float* y_target_field(Settings* s, int target) {
    switch (target) {
        case kYEngA: return &s->eng[s->engine][0];
        case kYEngB: return &s->eng[s->engine][1];
        case kYEngC: return &s->eng[s->engine][2];
        case kYCutoff: return &s->cutoff;
        case kYReso: return &s->reso;
        case kYDrive: return &s->drive;
        case kYDelayMix: return &s->delay_mix;
        case kYDelayFb: return &s->delay_fb;
        case kYChorus: return &s->chorus;
        case kYReverb: return &s->reverb;
        case kYVolume: return &s->volume;
        case kYFx1: return &s->fx1;
        case kYFx2: return &s->fx2;
        case kYFx3: return &s->fx3;
        case kYFx4: return &s->fx4;
        case kYFx5: return &s->fx5;
        default: return &s->eng[s->engine][1];
    }
}

const char* y_target_name(int target, int engine) {
    static const char* const names[kYFx1] = {"", "", "", "CUTOFF", "RESO", "DRIVE", "DLY MIX",
                                             "DLY FB", "CHORUS", "REVERB", "VOLUME"};
    if (target < 0 || target >= kNumYTargets) return "?";
    if (target <= kYEngC) return kEngineInfo[clampv(engine, 0, kNumEngines - 1)].param_short[target];
    if (target >= kYFx1) return kEffectInfo[target - kYFx1].name;
    return names[target];
}

bool engine_param_centred(int engine, int param) {
    return engine == kEngineSpiral && param == 0;
}

const char* pitch_mode_name(int mode) {
    static const char* const names[kNumPitchModes] = {"FREE", "CHROM", "SCALE"};
    return mode >= 0 && mode < kNumPitchModes ? names[mode] : "?";
}

const char* hold_mode_name(int mode) {
    static const char* const names[kNumHoldModes] = {"OFF", "LATCH", "DRONE"};
    return mode >= 0 && mode < kNumHoldModes ? names[mode] : "?";
}

}  // namespace fr

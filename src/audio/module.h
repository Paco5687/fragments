// The engines and effects beyond the original four.  This is the one place
// they are registered with the synth: include the header, add a member, and
// list it in engines() / effect() in the same order as kEngineInfo and
// kEffectInfo in core/settings.cpp.
//
//   engines: THROAT  overtone singing with a growl that walks into chaos
//            MORPHO  a living reaction-diffusion organism as the oscillator
//            ROOM    Lucier's "I am sitting in a room", played
//            NAND    chip-waves stored in flash that rots
//            ACCORD  one finger, two voices pulled into just intervals by a circle map
//            WIRES   an Aeolian harp: wind locks three wires onto their overtones
//            HIVE    twelve birds flock to your note's overtones and your recent notes
//            SPIRAL  a Shepard-Risset staircase that rises or falls forever
//            GHOST   notes whose pitch is never physically there
//            BOUNCE  a ball bouncing on a table that vibrates at your note
//            FROST   a waveform that writes itself: a coupled map lattice
//            BITROT  one page of MLC flash whose charge leaks, healed by ECC
//   effects, in the order of the chain:
//            RUIN    a disintegrating tape loop of everything you play
//            SWARM   four creatures that call your mix in their own rhythm
//            CATMAP  the last 1.45 s scrambled by Arnold's cat map; it dreams when you stop
//            ZENO    a tremolo that speeds up (or slows down) forever
//            XRUN    the machine's own dropouts, played on purpose
#ifndef FRAGMENTS_AUDIO_MODULE_H
#define FRAGMENTS_AUDIO_MODULE_H

#include <stddef.h>

#include "audio/effect.h"
#include "audio/engine.h"
#include "audio/eng_accord.h"
#include "audio/eng_bitrot.h"
#include "audio/eng_bounce.h"
#include "audio/eng_frost.h"
#include "audio/eng_ghost.h"
#include "audio/eng_hive.h"
#include "audio/eng_morpho.h"
#include "audio/eng_nand.h"
#include "audio/eng_room.h"
#include "audio/eng_spiral.h"
#include "audio/eng_throat.h"
#include "audio/eng_wires.h"
#include "audio/fx_catmap.h"
#include "audio/fx_ruin.h"
#include "audio/fx_swarm.h"
#include "audio/fx_xrun.h"
#include "audio/fx_zeno.h"

namespace fr {

struct ModuleEngines {
    ThroatEngine throat;
    MorphoEngine morpho;
    RoomEngine room;
    NandEngine nand;
    AccordEngine accord;
    WiresEngine wires;
    HiveEngine hive;
    SpiralEngine spiral;
    GhostEngine ghost;
    BounceEngine bounce;
    FrostEngine frost;
    BitrotEngine bitrot;
    RuinEffect ruin;
    SwarmEffect swarm;
    CatmapEffect catmap;
    ZenoEffect zeno;
    XrunEffect xrun;

    // Fills list with the module's engines in order; returns how many.
    int engines(SoundEngine** list, int max) {
        SoundEngine* const all[] = {&throat, &morpho, &room,  &nand,   &accord, &wires,
                                    &hive,   &spiral, &ghost, &bounce, &frost,  &bitrot};
        int n = 0;
        for (size_t i = 0; i < sizeof(all) / sizeof(all[0]) && n < max; ++i) list[n++] = all[i];
        return n;
    }
    // The effects of the second and third effects pages, in the order of the
    // chain (slot 0 runs first, right after the reverb).
    StereoEffect* effect(int slot) {
        StereoEffect* const all[] = {&ruin, &swarm, &catmap, &zeno, &xrun};
        return slot >= 0 && slot < (int)(sizeof(all) / sizeof(all[0])) ? all[slot] : NULL;
    }
};

}  // namespace fr

#endif

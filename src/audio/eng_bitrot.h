// BITROT: the voice is one 32-byte page of the PocketCHIP's MLC NAND flash.
//
// A chip wave (32 signed 8-bit samples, one cycle: the SCC / Game Boy
// wave-RAM heritage) is stored as charge in 128 two-bit MLC cells,
// Gray-coded (L0 = 11 erased, L1 = 10, L2 = 00, L3 = 01, so a drift of one
// level flips exactly one bit) behind a data randomizer, as in the sunxi NAND
// driver that made the CHIP's MLC usable.  The charge is physics, not bits:
// it leaks in proportion to what is stored (each cell with its own fixed
// leakiness, the page's personality), reading disturbs the low cells (the
// page is read once per period, so high notes disturb faster), and a few
// cells flicker with random telegraph noise.  The sound is the page read
// back through three reference voltages that READ shifts (read-retry).
//
// An ECC scrubber reads the page now and then.  Up to 10 bit errors are
// corrected and the page rewritten.  Beyond that the damage is kept as the
// new truth (a mutation: the timbre takes a permanent step), and a page that
// reads as erased is retired and remapped to the next of eight spare factory
// pages.  Every note rewrites the page with a fresh randomizer seed, so the
// rot takes a different path each time.
//
//   A READ   read reference offset, -0.65 .. +0.65 levels; nominal in the
//            middle, bits flip one by one towards the ends; on a rotted page
//            the clean spot moves down (you chase the wave through the rot)
//   B ROT    how fast time passes for the flash: frozen, a slow fizz
//            creeping into held notes, every note crumbling
//   C SCRUB  ECC scrub interval 4 s .. 62 ms; never below 0.03; the top 3 %
//            formats the page back to its factory wave
//
// The page is non-volatile: reset() keeps it, so grown waves survive notes
// and silences.  The pad shows the threshold-voltage diagram: the cells as
// dots in their four charge bands, the three read references as dotted
// lines that move with READ, the page's 256 bits (wrong ones bright; the
// grid flashes when the page is erased by a FORMAT or a remap) and the wave.
// Mono (has_side() false).  Design: docs/module/bitrot.md.
#ifndef FRAGMENTS_AUDIO_ENG_BITROT_H
#define FRAGMENTS_AUDIO_ENG_BITROT_H

#include "audio/engine.h"

namespace fr {

class BitrotEngine : public SoundEngine {
public:
    BitrotEngine();
    virtual bool init(float rate, unsigned max_frames);
    virtual void reset(float rate);
    virtual void render(float* out, float* side, unsigned n, const EngineBlock& b);

private:
    enum {
        kBytes = 32,       // samples per page: one cycle
        kCells = 128,      // two-bit cells, four per byte
        kSpares = 8,       // factory pages a dead block is remapped to
        kMaxRtn = 32,      // cells with random telegraph noise (13 with the factory seed)
        kTab = kBytes + 2  // a table with a guard point at each end
    };

    // the flash
    void program(const uint8_t* data);
    void read_page(float delta, uint8_t* out) const;
    void age(float rot, float f0, float dt);
    void flicker(float dt);
    void maintain(float scrub, float dt);
    void scrub_pass();
    void remap();

    // the voice
    void level_table(int m, float* dst) const;
    void publish_scope(float delta);

    float rate_;

    // the flash page
    float v_[kCells];               // cell charge in level units (L0 = 0 .. L3 = 3)
    float leak_[kCells];            // each cell's leakiness (fixed: the page's personality)
    float rtn_[kCells];             // each cell's random telegraph offset now (0 for most)
    uint8_t rtn_cell_[kMaxRtn];     // the cells that flicker
    int nrtn_;
    uint8_t golden_[kBytes];        // what ECC believes is true
    uint8_t prbs_[kBytes];          // the randomizer bytes of the current write
    uint8_t page_[kBytes];          // the page as read through READ's references (what you hear)
    uint32_t seed_;                 // write counter: seeds the randomizer
    int spare_;                     // the factory page the block was last mapped to
    float wear_;                    // writes since the block was mapped
    float scrub_t_;                 // seconds since the last scrub pass
    bool formatting_;               // SCRUB is in its top 3 %
    Lcg rng_;
    unsigned writes_, fixes_, mutations_, remaps_, formats_;   // event counts (lab, picture)

    // playback
    uint32_t phase_;
    float sm_[kBytes];              // the played wave at full resolution: follows the page (~3 ms)
    float last_[kTab];              // the last block's table at its mip level, with guards
    int last_mip_;
    int mip_;                       // the current mip level (32 >> mip steps), with hysteresis
    uint32_t prev_inc1_;            // the last block's end increment (a jump: a note from silence)
    bool snap_;                     // the next block starts from the page directly (after reset)

    // picture
    float flash_;                   // the erase flash (FORMAT, remap), 1 -> 0
    unsigned scope_acc_;
    ScopeData sd_;
};

}  // namespace fr

#endif

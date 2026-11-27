// NAND: the PocketCHIP's notorious MLC flash, as an instrument.
//
// Every new phrase burns the last sound you played into a 32-word x 16-bit
// chip-wave "flash page" (Game Boy wave-RAM size): one zero-crossing-aligned
// cycle read back from the memory ring, or a factory ROM wave (Game Boy
// triangle, PICO-8 tilted saw, square, 25 % pulse) when the memory holds
// nothing readable.  Then the page rots: every bit has its own seeded
// weakness (correlated along bitlines, so failures come in short runs like
// real NAND columns), weak bits flip as WEAR rises and as the held note
// ages (retention drift), a periodic ECC scrub with read-retry repairs and
// moves sectors, and uncorrectable sectors are baked in as permanent scars
// until the next phrase rewrites the page.
//
//   A WEAR   failure threshold over the page's fixed weakness map:
//            pristine -> ticks and grit -> splinters -> inverted planes
//   B BITS   which bit planes rot (9 -> 15): fizz -> crunchy steps -> sign folds
//   C SCRUB  ECC pass rate: off, then every 3 s .. 60 ms; past the ECC limit
//            every pass bakes damage into the page
//
// The pad shows all 512 bits of the page, the flipped ones bright, the scars
// dim, and the scrub head sweeping the four sectors.  Mono (has_side() false).
// Design: docs/module/nand.md.
#ifndef FRAGMENTS_AUDIO_ENG_NAND_H
#define FRAGMENTS_AUDIO_ENG_NAND_H

#include "audio/engine.h"

namespace fr {

class NandEngine : public SoundEngine {
public:
    NandEngine();
    virtual bool init(float rate, unsigned max_frames);
    virtual void reset(float rate);
    virtual void render(float* out, float* side, unsigned n, const EngineBlock& b);
    virtual void set_memory(const MemoryRing* m) { mem_ = m; }

private:
    enum {
        kWords = 32, kPlanes = 16, kSectors = 4, kSectorWords = 8,
        kWin = 4096,          // analysis window read from the memory ring (93 ms: reads notes down to ~40 Hz)
        kMaxCross = 16,       // newest rising zero crossings kept (a ring, power of two)
        kLevels = 3           // mip levels: 32, 16 and 8 points
    };

    void write_page();
    bool capture_from_memory();
    bool analyse_window(int16_t* dst, float pk);
    void load_rom(int which);
    void regen_sector(int s);
    void compute_target(float theta, float centre);
    void scrub();
    void update_tables(unsigned n, bool snap);
    void publish_scope(float sweep_x);

    float rate_;
    const MemoryRing* mem_;

    // the flash page
    int16_t data_[kWords];
    uint16_t mask_[kWords];          // bits flipped right now
    uint16_t scar_[kWords];          // bits baked in by uncorrectable scrubs (display)
    uint8_t weak_[kWords][kPlanes];  // the threshold at which each bit fails
    float age_[kSectors];            // seconds since the sector was written or moved
    Lcg rng_;
    unsigned fallback_;
    unsigned page_count_, scrub_count_;
    unsigned uncorrectable_;

    // playback
    uint32_t phase_;
    float tgt_[kWords];                    // normalised target table
    float tab_[2][kLevels][kWords + 1];    // [prev/cur][level][points + guard]
    int cur_;                              // which of tab_[] is current
    int level_[2];                         // the mip level used with each table
    int mip_;                              // the current mip level (with hysteresis)
    bool need_page_, snap_;
    bool fresh_;                           // the voice is known to be silent: reset(), or the synth re-aimed it
    bool seen_;                            // the last block's end values below are valid
    uint32_t last_inc1_;
    float last_a1_, last_b1_, last_c1_;
    float silent_;                         // seconds without gate
    float scrub_acc_;

    // scope
    float sweep_t_;                        // seconds since the last scrub (display head)
    float glow_[kSectors];
    unsigned scope_acc_;
    ScopeData sd_;

    float cos_[kWords], sin_[kWords];      // one DFT bin (the fundamental)
    uint32_t win_[kWin];                   // scratch for the page write: float bit patterns
    float cross_[kMaxCross];
};

}  // namespace fr

#endif

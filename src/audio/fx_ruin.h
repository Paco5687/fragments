// RUIN: a disintegrating tape loop of everything you play.
//
// Everything that passes through is overdubbed onto 4.8 s of virtual stereo
// tape (sound-on-sound with an erase head; no buttons, it always records).  The
// tape's oxide is a map of 256 cells (18.75 ms each): flakes start at fixed
// spots, spread to their neighbours and eat the oxide away pass after pass,
// while a few very hard cells hold out, so the loop crumbles into fragments
// with the same holes coming round every pass.  Missing oxide plays nothing,
// keeps nothing and refuses new recordings.  Each pass costs bandwidth, adds
// tape saturation and accumulates wow and flutter, and the edges of the damage
// shed oxide audibly (short dropouts that are printed onto the tape).  A new
// reel is "old stock": a few flakes are already loose.
//
//   AMOUNT  KEEP  0 = exact bypass (held at 0 for 1 s: fresh tape is spliced in)
//                 .. 1 = loud ruins that last ~65 passes (wet 0.9 sqrt(KEEP),
//                 feedback 0.60 + 0.385 sqrt(KEEP))
//   AUX     ROT   the tape's clock (S = 2 ROT^2): below 0.04 the oxide heals;
//                 time to dust 0.1 = ~1.5 h, 0.25 = ~13 min, 0.3 (default) =
//                 ~9-10 min (the old-stock flakes open the first holes within
//                 a minute, half the tape is gone by ~4 min), 0.5 = ~3.5 min,
//                 1 = ~50 s (half gone by ~20 s); also darkens each pass
//                 (9 -> 4 kHz) and deepens the wow
//   gate          while a note is held, the old layer under the head is erased
//                 gently (x0.85 per pass)
//
// Abandoned tape: once the input has been silent for 8 s the tape rots on its
// own, a fast collapse that leaves exact silence about 24 s after the input
// stopped, and a fresh reel is threaded for the next phrase.  A reel that has
// turned to dust while you play on is replaced too, fading in.
//
// Picture: the reel on the left (one dot per pair of oxide cells, turning past
// the head at the top; gaps where the oxide is gone, bumps where something is
// recorded), the 256 cells as eight lines of tape on the right (brightness =
// oxide x recorded level, black = no oxide, the cell under the head lit), and
// the unrolled tape's level envelope along the bottom.
#ifndef FRAGMENTS_AUDIO_FX_RUIN_H
#define FRAGMENTS_AUDIO_FX_RUIN_H

#include <stdint.h>

#include "audio/effect.h"

namespace fr {

class RuinEffect : public StereoEffect {
public:
    enum { kCells = 256, kTapeSize = 1 << 18, kMaxLag = 128, kChunk = 64, kWave0 = 78 };

    RuinEffect();
    virtual ~RuinEffect();
    virtual bool init(float rate, unsigned max_frames);
    virtual void reset();
    virtual void process(float* l, float* r, unsigned n, float amount, float aux, bool gate);

private:
    void new_reel();                       // fresh oxide (health 1, new hardness map)
    void clear_tape();                     // marks every cell for zeroing (cheap)
    void zero_cell(int c);
    void zero_ahead(unsigned span);        // cells the heads touch in the next span samples
    void zero_background(int max_cells);
    void erode(unsigned n, float rot, float doom);
    float health_at(float pos) const;      // interpolated between cell centres
    int cell_of(unsigned pos) const;
    void run_tape(float* l, float* r, unsigned n, float wet1, float fb1, float h1, float lag1,
                  float klp, float khp);
    void run_chunk(float* l, float* r, unsigned m, float klp, float khp, float* pw, float* ww);
    void update_scope(unsigned n);

    float rate_, inv_rate_;
    float* buf_;                           // the tape: L, R interleaved; pair D mirrors pair 0
    unsigned D_;                           // loop length in samples
    unsigned cstart_[kCells + 1];          // first sample of each cell
    float cells_per_sample_;

    // tape transport
    unsigned idx_;                         // write head
    uint32_t clock_;                       // samples processed (for erosion time steps)

    // oxide
    float health_[kCells];
    float rho_[kCells];
    float hard_[kCells];
    uint32_t upd_[kCells];                 // clock at the cell's last erosion update
    unsigned char stale_[kCells];          // waiting to be zeroed
    int stale_count_;
    int alive_;                            // cells with any oxide left
    int zero_cursor_;
    int erode_cursor_;

    // per-channel generation loss
    float lp_[2], hp_[2];

    // ramped controls (values at the end of the last block)
    float wet_, fb_, h_, lag_;
    float life_;                           // abandoned-tape fade, 1 = alive
    float wow_ph_;                         // cycles
    float flut_v_, flut_;

    // shedding oxide: short dropouts at the edges of the damage
    float drop_g_;                         // current dropout gain
    float drop_target_;
    unsigned drop_left_;                   // samples until the dropout recovers

    // levels and silence
    float loop_pow_;                       // smoothed mean square of the playback
    unsigned quiet_run_;                   // samples of silent loop and input
    float abandon_;                        // seconds since the input was last heard
    unsigned off_run_;                     // samples with KEEP at 0
    bool spliced_;                         // the KEEP-at-0 splice already happened
    bool empty_;                           // the tape holds exact silence
    bool collapsed_;                       // abandoned tape crumbled; a new reel waits
    bool active_;                          // false: exact bypass

    // per-cell recorded level for the picture
    float lvl_[kCells];
    float acc_pow_;
    unsigned acc_n_;
    int acc_cell_;

    Lcg rng_;
    float klp_, klp_rot_, khp_, kdrop_;   // filter and dropout coefficients

    // per-sample controls of the current chunk
    int32_t c_li_[kChunk];
    float c_fr_[kChunk];
    float c_hg_[kChunk];    // record gain x oxide
    float c_fg_[kChunk];    // feedback x oxide
    float c_wg_[kChunk];    // wet x oxide

    float reel_s_[kCells / 2];
    float reel_c_[kCells / 2];   // the reel's dots with the head at cell 0
    unsigned char wave_cell_[256 - kWave0];
    unsigned scope_count_, scope_period_;
    int scope_stage_, scope_np_;          // the picture is built over three blocks
    float scope_sh_, scope_ch_;
    ScopeData pic_;
};

}  // namespace fr

#endif

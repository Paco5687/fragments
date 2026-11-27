// HIVE: twelve singing birds flock in pitch space around your note.
//
// Each partial is a body in a boids simulation (separation, alignment,
// cohesion, drag and temperature) with spring "perches" at the note's
// just-intonation harmonics and at scent wells laid down by the notes you
// played in the last ~12 seconds.  Bird 0, the queen, sits exactly on the
// note.  The melody becomes a living chord that swoops, scatters on every
// attack and settles again; holding a note after a phrase assembles the
// phrase into a chord around it.
//
//   A SWARM   independent birds on many perches -> one tight, beating murmuration
//   B HUNGER  a free, swirling glissando cloud -> birds landing on a clean overtone chord
//   C SCENT   perches on the note's harmonics -> on your recent notes and their octaves
//
// Each note lays at most 0.5 s of scent.  The scent map survives reset()
// (the synth resets an engine on every wake from sleep, which with effects
// off happens between staccato notes); it evaporates only while you play:
// while the gate is held and for 1 s after it closes (the gaps within a
// phrase), not in the silence the synth keeps rendering while it stays awake
// nor at the quiet end of a long release.  The physics runs every 256 samples
// on a clock counted across blocks; the twelve sines run four at a time on
// NEON.  Birds pan by altitude (has_side() is true).  Design:
// docs/module/hive.md.
#ifndef FRAGMENTS_AUDIO_ENG_HIVE_H
#define FRAGMENTS_AUDIO_ENG_HIVE_H

#include "audio/engine.h"

namespace fr {

class HiveEngine : public SoundEngine {
public:
    HiveEngine();
    virtual bool init(float rate, unsigned max_frames);
    virtual void reset(float rate);
    virtual void render(float* out, float* side, unsigned n, const EngineBlock& b);
    virtual bool has_side() const { return true; }

private:
    enum {
        kBirds = 12,          // bird 0 is the queen; three NEON vectors of four
        kStep = 256,          // physics period in samples (5.8 ms)
        kSub = 16,            // amplitudes step every 16 samples
        kBins = 512,          // scent: quarter tones over MIDI 0..127.75
        kTop = 8,             // the strongest scent bins become wells
        kHarm = 16,           // harmonic wells 1..16
        kMaxWells = kHarm + kTop * 5,   // a scent bin has at most 5 octaves in the 56-semitone range
        kTrail = 15,          // past positions per bird in the picture
        kWave = 256,
        kGridW = 32, kGridH = 16,
        kRowBins = 128,       // the picture's scent history: semitone bins per row
        kGauss = 80           // exp(-(d/0.8)^2) for d = 0..2.47 semitones in 1/32 steps (picture)
    };

    void set_rate(float rate);
    void place(float note, bool keep_order);
    void startle();
    void start_carry(float from, float free_st);
    void scent_step(float note, bool deposit, bool age);
    void build_wells(float note, float strength);
    void physics(float note, bool gate, float swarm, float hunger, float scent, bool snap);
    void run(float* out, float* side, unsigned len);
    void push_trail();
    void scope_birds(float note, float hunger);
    void scope_grid_publish(float note);

    float rate_, dt_, evap_, pmax_, inc_scale_;
    unsigned row_period_, hold_period_;
    Lcg rng_;

    // oscillators, in lane order (bird i is lane i % 4 of vector i / 4)
    uint32_t phase_[kBirds], inc_[kBirds];
    int32_t dinc_[kBirds];
    float am_[kBirds], as_[kBirds];       // mid and side amplitude now
    float dam_[kBirds], das_[kBirds];     // their step every kSub samples

    // the flock: x = absolute pitch (MIDI), y = altitude 0..1 (the pan)
    float x_[kBirds], y_[kBirds], vx_[kBirds], vy_[kBirds];
    uint32_t flut_[kBirds], flut_inc_[kBirds];

    // perches
    float harm_[kHarm], hdep_[kHarm];
    float wx_[kMaxWells], wd_[kMaxWells];
    int nwells_;

    // the scent map (never cleared by reset())
    float scent_[kBins];
    uint16_t active_[kBins];
    int nactive_;
    float scent_sum_;
    float top_s_[kTop];
    int top_b_[kTop];
    int ntop_;

    float note_age_;          // seconds of scent the current note has laid (capped)
    unsigned hold_left_;      // physics steps the scent still ages after the gate closed
    float last_note_, last_dn_;   // the note at the last physics step and its last step (glide tracking)
    unsigned phys_pos_;       // samples into the current physics period
    bool prev_gate_, need_place_;
    float last_p1_;           // the pitch at the end of the last block: a jump means the synth snapped a silent voice

    // carry: while the synth glides to a new note, the flock moves along with
    // the part of the move beyond carry_free_ semitones (0 after a placement:
    // all of it; a fifth after a legato note: the birds chase the first)
    bool carry_;
    float carry_from_, carry_note_, carry_free_;
    int carry_steps_;
    uint8_t fold_[kBirds];    // 1: fading out to move by octaves back into the range, 2: moved (jump while silent)

    // picture
    float rows_[kGridH][kRowBins];   // deposits per 0.75 s on the scent's clock, a ring (never cleared by reset())
    int row_head_;
    unsigned row_steps_;
    float row_w_[kGridH];
    float trail_x_[kTrail][kBirds], trail_y_[kTrail][kBirds];
    int trail_head_;
    unsigned scope_count_, frame_;
    int scope_stage_;         // 1: the grid and the publish are due (the picture is split over two blocks)
    float scope_note_;
    float view_note_;         // the picture's window follows the note smoothly (it would jump with every new note)
    float gauss_[kGauss];
    float land_[kWave];
    ScopeData sd_;
};

}  // namespace fr

#endif

// The instrument's sound source: one voice (engine + envelope), the effects
// chain and the stereo output stage.  The UI thread sets normalised
// parameters through lock-free atomics; everything else happens on the audio
// thread.
//
//   engine (mono, + side) -> envelope -> drive -> filter -> delay
//       -> chorus (to stereo) + side -> reverb
//       -> FX 1 RUIN -> FX 2 SWARM -> FX 3 CATMAP -> FX 4 ZENO -> FX 5 XRUN
//       -> memory tap -> volume -> limiter
#ifndef FRAGMENTS_AUDIO_SYNTH_H
#define FRAGMENTS_AUDIO_SYNTH_H

#include <atomic>

#include "audio/effect.h"
#include "audio/engine.h"
#include "audio/engines.h"
#include "audio/fx.h"
#include "audio/module.h"
#include "platform/audio.h"

namespace fr {

enum ParamId {
    P_PITCH,       // MIDI note number, fractional
    P_GATE,        // > 0.5 = note on
    P_NOTE_ID,     // changes whenever a new note starts (re-strikes GLASS, etc.)
    P_VOLUME,
    P_ENGINE,      // 0 .. engine_count() - 1
    P_ENGINE_A, P_ENGINE_B, P_ENGINE_C,
    P_ATTACK, P_RELEASE, P_GLIDE,
    P_FX_ON,
    P_CUTOFF, P_RESO, P_DRIVE,
    P_DELAY_TIME, P_DELAY_FB, P_DELAY_MIX,
    P_CHORUS, P_REVERB,
    P_FX1, P_FX1_AUX,   // the five effects of the second and third pages,
    P_FX2, P_FX2_AUX,   // in the order of the chain
    P_FX3, P_FX3_AUX,
    P_FX4, P_FX4_AUX,
    P_FX5, P_FX5_AUX,
    P_MUTE,        // output mute for silent tests (the DSP still runs)
    P_COUNT
};

class Synth : public AudioSource {
public:
    enum { kMaxEngines = 20, kFxSlots = 5, kMemoryBits = 19 };

    Synth();
    virtual ~Synth();

    void set(ParamId id, float v) { params_[id].store(v, std::memory_order_relaxed); }
    float get(ParamId id) const { return params_[id].load(std::memory_order_relaxed); }

    // Output level of the most recent block, 0..1 (for a meter).
    float peak() const { return peak_.load(std::memory_order_relaxed); }
    int engine_count() const { return num_engines_; }
    // True while the synth is producing sound (a note or a tail).
    bool awake() const { return awake_.load(std::memory_order_relaxed); }
    // UI thread: the latest picture from the engine that is sounding.
    // Returns its sequence number (changes with every new picture), 0 = none.
    unsigned read_scope(ScopeData* out) const;
    // UI thread: the latest picture from the effect in slot 0 .. kFxSlots - 1 (0 = none).
    unsigned read_fx_scope(int slot, ScopeData* out) const;
    // UI thread: how many deliberate stalls XRUN has played since start-up.
    // The title bar flashes its FX light on each one; the real underrun
    // counter is never touched by an effect.
    unsigned xrun_stalls() const { return module_.xrun.stall_count(); }
    // UI thread: the iterate CATMAP's TWIST has chosen (0..9), -1 when it has
    // none since its last reset (it then takes round(10 TWIST) afresh).  The
    // TWIST readout applies the effect's hysteresis to it.
    int catmap_iterate() const { return module_.catmap.iterate(); }

    virtual void prepare(unsigned rate, unsigned max_frames);
    virtual void render(int16_t* out, unsigned frames, unsigned channels);

    // Which effect stages run; used by the benchmark to cost each one separately.
    enum {
        kStageDrive = 1, kStageFilter = 2, kStageDelay = 4, kStageChorus = 8, kStageReverb = 16,
        kStageFx1 = 32, kStageFx2 = 64, kStageFx3 = 128, kStageFx4 = 256, kStageFx5 = 512,
        kStageAll = 1023
    };
    void set_stage_mask(int mask) { stage_mask_ = mask; }

    // The output limiter: output_limit (audio/tables.h), linear up to -3.1 dBFS,
    // or, to compare by ear, the soft clipper the instrument used until
    // 2026-11-26, which bends every sample (`--old-limiter`).  Set it before
    // the audio thread starts.
    void set_old_limiter(bool on) { old_limiter_ = on; }

private:
    Synth(const Synth&);
    Synth& operator=(const Synth&);

    void add_engine(SoundEngine* e);
    void clear_effects();

    std::atomic<float> params_[P_COUNT];
    std::atomic<float> peak_;
    std::atomic<bool> awake_;
    std::atomic<int> scope_engine_;

    // --- audio thread state ---
    float rate_;
    unsigned max_frames_;
    float* buf_;        // mono voice / effects
    float* side_;       // the engine's stereo side signal
    float* left_;
    float* right_;
    float* dry_;        // the voice before the effects, for switching them on and off smoothly
    float* fx_mem_;     // delay + chorus + reverb storage
    float* memory_data_;
    MemoryRing memory_; // the instrument's own recent output, for engines that listen to it
    bool inited_;

    PureEngine pure_;
    GlassEngine glass_;
    DriftEngine drift_;
    DustEngine dust_;
    ModuleEngines module_;   // the engines and effects of the module (audio/module.h)
    SoundEngine* engines_[kMaxEngines];
    int num_engines_;
    int engine_;        // the one currently sounding
    StereoEffect* fx_[kFxSlots];
    unsigned fx_hot_[kFxSlots];   // blocks left to keep an effect running for its tail
    Drive drive_;
    LowPass filter_;
    Delay delay_;
    Chorus chorus_;
    Reverb reverb_;
    int stage_mask_;
    bool old_limiter_;

    uint32_t inc_;
    float pitch_, amp_, eng_a_, eng_b_, eng_c_, vol_;
    float last_note_id_;
    bool was_gate_;
    float fx_level_;    // 0 = effects off, 1 = on; crossfaded over 256 samples when it changes
    float dc_r_, dc_xl_, dc_yl_, dc_xr_, dc_yr_;   // output DC blocker (3 Hz)
    bool asleep_;
    unsigned quiet_blocks_;
    // cached envelope coefficients
    float last_attack_, last_release_, last_glide_;
    float k_attack_, k_release_, k_glide_, k_macro_, k_switch_;
    unsigned last_n_;   // block size the coefficients above were computed for
};

}  // namespace fr

#endif

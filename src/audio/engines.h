// The four sound engines.
#ifndef FRAGMENTS_AUDIO_ENGINES_H
#define FRAGMENTS_AUDIO_ENGINES_H

#include "audio/engine.h"

namespace fr {

// PURE: a clean tone.
//   A SHAPE      sine -> rounded square (odd harmonics)
//   B HARMONICS  adds the octave, then the twelfth
//   C VIBRATO    depth of a 5.2 Hz pitch vibrato
class PureEngine : public SoundEngine {
public:
    PureEngine();
    virtual void reset(float rate);
    virtual void render(float* out, float* side, unsigned n, const EngineBlock& b);
private:
    uint32_t phase_, lfo_, lfo_inc_;
    float vib_;
};

// GLASS: two-operator phase modulation with a struck-bell brightness envelope.
//   A RATIO       modulator ratio, harmonic through to clangorous
//   B BRIGHTNESS  modulation depth (and how hard the strike is)
//   C SHIMMER     a second, slightly detuned voice that beats against the first
class GlassEngine : public SoundEngine {
public:
    GlassEngine();
    virtual void reset(float rate);
    virtual void render(float* out, float* side, unsigned n, const EngineBlock& b);
private:
    float rate_;
    uint32_t phase_, phase2_, mod_phase_;
    float strike_, index_, mix2_, ratio_, detune_;
};

// DRIFT: three band-limited sawtooth oscillators that wander independently.
//   A DETUNE  spread between the oscillators
//   B COLOUR  dark and round -> bright and buzzy
//   C DRIFT   how far each oscillator wanders in pitch
class DriftEngine : public SoundEngine {
public:
    DriftEngine();
    virtual void reset(float rate);
    virtual void render(float* out, float* side, unsigned n, const EngineBlock& b);
private:
    float rate_;
    float t_[3], ratio_[3], wander_[3], target_[3];
    int hold_[3];
    float lp_, lp_k_;
    Lcg rng_;
};

// DUST: a rough digital tone and pitched noise through a sample-rate and
// bit-depth crusher.
//   A GRIT     sample-rate and bit reduction
//   B NOISE    tone -> noise tuned to the note
//   C FLUTTER  unsteady, worn-tape pitch
class DustEngine : public SoundEngine {
public:
    DustEngine();
    virtual void reset(float rate);
    virtual void render(float* out, float* side, unsigned n, const EngineBlock& b);
private:
    float rate_;
    float t_, pitch_mod_, wow_, jitter_;
    uint32_t wow_phase_;
    float bp_low_, bp_band_;
    float hold_acc_, held_;
    Lcg rng_;
};

}  // namespace fr

#endif

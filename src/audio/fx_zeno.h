// ZENO: a Risset eternal-accelerando tremolo.  Whatever you play pulses
// faster and faster forever (or slower and slower), and never actually gets
// any faster.
//
// Five pulse layers an octave of tempo apart (0.5, 1, 2, 4 and 8 Hz, times
// 2^phi) are all derived from ONE 32-bit master phase by bit shifts (layer k
// = master << k), so every beat of a layer lands exactly on a beat of each
// faster one.  The pulse is (0.5 + 0.5 cos)^3, about 30 % duty.  A window
// over log-tempo, w_k = sin^2(pi (k + phi) / 5) (always summing to 5/2),
// weights the layers, heaviest at 2-4 Hz.  RUSH moves phi; when it passes 1
// the layers are re-indexed (old layer k becomes layer k + 1 at the same
// rate, phase, weight and pan; a new slowest layer enters at weight 0, the
// fastest has faded out) and the master phase is halved, with a parity bit so
// that the beats stay nested.  Nothing jumps, and the climb never ends.
// Each layer leans left or right by lambda_k = 0.5 + 0.25 cos(pi (k + phi)), a
// pan law that is continuous through the re-indexing, so the layers drift
// across the stereo field as they speed up.  The composite is computed every
// 16 samples, interpolated, and smoothed by two 1 ms one-poles in a row (a
// downbeat reaches 90 % in 3.9 ms, about as fast as the design's single 1.5 ms
// pole, with about 12 dB less click above 1 kHz).
//
//   AMOUNT  DEPTH  0 = exact bypass .. 1 = the sound exists only on the beats.
//                  D = DEPTH^0.7; gain = makeup (1 - D + D P), with the
//                  exact constant-loudness makeup 1 / sqrt(E[(1 - D + D P)^2]),
//                  capped at 2 (+6 dB): the level holds to within 0.1 dB up to
//                  DEPTH 0.7 and falls to -2 dB at DEPTH 1
//   AUX     RUSH   centre (0.47..0.53) = still; right = rushing forever, left
//                  = slowing forever; tempo octaves per second = 0.3 ((|x| -
//                  0.06) / 0.94)^1.5 with x = 2 RUSH - 1: an octave every 3.3 s
//                  at either end, every ~60 s just off centre
//   gate           a note that starts after at least 0.5 s without a gate puts
//                  the pattern's downbeat on the note (the master phase restarts;
//                  the tempo stays).  Notes that follow sooner -- sequencer steps
//                  with their short breath, legato, LATCH, DRONE, quick taps --
//                  leave the pattern running, so dense playing never hides the
//                  endless acceleration.  note_start() is not needed for this.
//
// Picture: a rhythm spectrogram of the last 2 s in the top three quarters.
// Rows are tempo octaves (slow at the bottom, fast at the top), columns 64 ms
// of time (newest on the right).  Each layer's pulses are painted as a band at
// the height of its tempo at that moment, so while rushing the bands climb, a
// new faint band rises from the bottom and the top one fades out: the barber
// pole in time.  Underneath, the wave is the applied gain over the same 2 s
// (silence at the bottom of the pad, +6 dB a quarter of the way up).
#ifndef FRAGMENTS_AUDIO_FX_ZENO_H
#define FRAGMENTS_AUDIO_FX_ZENO_H

#include <stdint.h>

#include "audio/effect.h"

namespace fr {

class ZenoEffect : public StereoEffect {
public:
    enum {
        kLayers = 5,
        kTick = 16,                // samples per control tick
        kGridW = 32, kGridH = 16,  // the picture: 32 columns of history; 12 rows of tempo, 4 under them for the wave
        kTicksPerPoint = 22,       // one wave point per 352 samples
        kPointsPerCol = 8,         // one column per 2816 samples (64 ms): 32 columns = 2.04 s
        kTicksPerPublish = 88,     // a picture every 1408 samples (31 a second)
        kWave = 256
    };

    ZenoEffect();
    virtual bool init(float rate, unsigned max_frames);
    virtual void reset();
    virtual void process(float* l, float* r, unsigned n, float amount, float aux, bool gate);

private:
    void set_rate(float rate);
    void clock_tick();              // the rhythm: master phase, tempo ladder, re-indexing, smoothed controls
    void pulses(float weight);      // the five layer pulses at the current phase (and the picture's sums)
    void tick();                    // clock_tick + pulses + the gain targets for the next 16 samples
    void scope_tick();              // the picture's clock: wave points, columns, publishing
    void update_weights();          // per-layer weights and pans for the current phi (the audio's)
    void window(float* w) const;    // the window weights for the current phi (the picture's)
    void update_inc();              // master phase advance per tick for the current phi
    void downbeat();                // the pattern's downbeat now (the tempo stays)
    void run_gains(float* l, float* r, unsigned m);   // m samples inside one tick
    void paint_column(float* col, const float* acc, float acc_n) const;   // 16 rows, top first
    void publish_scope();

    float rate_;

    // the rhythm clock (all counted in ticks of 16 samples, across blocks)
    uint32_t th_;                   // master phase (the slowest layer), 2^32 = one cycle
    uint32_t b_;                    // completed master cycles (its parity feeds the re-indexing)
    uint32_t phi_;                  // position on the tempo ladder, 2^32 = one octave
    uint32_t inc_;                  // master phase advance per tick
    float inc_base_;                // the same at phi = 0, as a float
    float phi_scale_;               // octaves per second -> phi_ units per tick
    float v_, v_target_;            // RUSH: tempo octaves per second (smoothed per tick)
    float kv_;
    unsigned tick_pos_;             // samples into the current tick, 0..15

    // layer weights for the current phi
    float al_[kLayers], ar_[kLayers];   // normalised w_k lambda_k and w_k (1 - lambda_k)
    bool weights_stale_;            // phi moved while bypassed: recompute before the audio needs them
    float p_[kLayers];              // the layer pulses at the last tick

    // depth and gains
    float d_, d_target_;            // DEPTH^0.7, smoothed per tick
    float kd_;
    float makeup_;
    float gtl_, gtr_;               // gain targets, linearly interpolated between ticks
    float dgl_, dgr_;               // per-sample steps of the targets
    float tl1_, tr1_;               // the targets at the end of the current tick
    float s1l_, s1r_;               // the smoother's first stage
    float gl_, gr_;                 // applied gains, after the second stage
    float ks_;                      // each stage: a 1 ms one-pole
    bool active_;                   // false: exact bypass (DEPTH at 0 and the gains settled at 1)

    // the downbeat rule
    bool was_gate_;
    unsigned rest_;                 // samples without a gate (saturating at rest_need_)
    unsigned rest_need_;

    // picture
    unsigned tick_count_;
    unsigned wave_ticks_, col_points_, pub_ticks_;
    bool publish_due_;
    float acc_[kLayers];            // layer pulses summed over the current column
    float acc_n_;
    float hist_[kGridW][kGridH];    // painted columns (ring)
    unsigned hist_head_;            // the oldest column
    float wave_[kWave];             // the applied gain, one point per 352 samples (ring)
    unsigned wave_head_;            // where the next point goes
    ScopeData pic_;
};

}  // namespace fr

#endif

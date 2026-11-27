#include "audio/synth.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio/tables.h"
#include "core/scale.h"

namespace fr {

namespace {

// How long an effect of the second or third page keeps running after its amount went
// to zero, so that its tail can finish: 45 s worth of 256-frame blocks.
const unsigned kFxHotBlocks = (unsigned)(45.0f * 44100.0f / 256.0f);

inline float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

// calloc'd memory arrives as shared zero pages: write one byte per page now,
// so that the audio thread never takes page faults on its first pass.
// (volatile: a plain memset after calloc may legally be optimised away)
void prefault(void* p, size_t bytes) {
    volatile char* c = (volatile char*)p;
    for (size_t i = 0; i < bytes; i += 4096) c[i] = 0;
}

}  // namespace

Synth::Synth()
    : peak_(0.0f), awake_(false), scope_engine_(0), rate_(44100.0f), max_frames_(0), buf_(NULL),
      side_(NULL), left_(NULL), right_(NULL), dry_(NULL), fx_mem_(NULL), memory_data_(NULL), inited_(false),
      num_engines_(0), engine_(0), stage_mask_(kStageAll), old_limiter_(false), inc_(0), pitch_(60.0f), amp_(0.0f),
      eng_a_(0.0f), eng_b_(0.0f), eng_c_(0.0f), vol_(0.0f), last_note_id_(-1.0f), was_gate_(false),
      fx_level_(0.0f), dc_r_(0.9995f), dc_xl_(0.0f), dc_yl_(0.0f), dc_xr_(0.0f), dc_yr_(0.0f),
      asleep_(true), quiet_blocks_(0), last_attack_(-1.0f),
      last_release_(-1.0f), last_glide_(-1.0f), k_attack_(1.0f), k_release_(1.0f), k_glide_(1.0f),
      k_macro_(1.0f), k_switch_(1.0f), last_n_(0) {
    add_engine(&pure_);
    add_engine(&glass_);
    add_engine(&drift_);
    add_engine(&dust_);
    SoundEngine* more[kMaxEngines];
    const int n = module_.engines(more, kMaxEngines - num_engines_);
    for (int i = 0; i < n; ++i) add_engine(more[i]);
    for (int k = 0; k < kFxSlots; ++k) {
        fx_[k] = module_.effect(k);
        fx_hot_[k] = 0;
    }
    memset(&memory_, 0, sizeof(memory_));
    for (int i = 0; i < P_COUNT; ++i) params_[i].store(0.0f);
    params_[P_PITCH].store(60.0f);
    params_[P_VOLUME].store(0.5f);
    params_[P_CUTOFF].store(1.0f);
}

Synth::~Synth() {
    free(dry_);
    free(buf_);
    free(side_);
    free(left_);
    free(right_);
    free(fx_mem_);
    free(memory_data_);
}

void Synth::add_engine(SoundEngine* e) {
    if (e && num_engines_ < kMaxEngines) engines_[num_engines_++] = e;
}

unsigned Synth::read_scope(ScopeData* out) const {
    int e = scope_engine_.load(std::memory_order_relaxed);
    if (e < 0 || e >= num_engines_) return 0;
    return engines_[e]->read_scope(out);
}

unsigned Synth::read_fx_scope(int slot, ScopeData* out) const {
    if (slot < 0 || slot >= kFxSlots || !fx_[slot]) return 0;
    return fx_[slot]->read_scope(out);
}

void Synth::clear_effects() {
    delay_.clear();
    chorus_.clear();
    reverb_.clear();
    filter_.reset();
    drive_.reset();
    for (int k = 0; k < kFxSlots; ++k) {
        if (fx_[k]) fx_[k]->reset();
        fx_hot_[k] = 0;
    }
}

void Synth::prepare(unsigned rate, unsigned max_frames) {
    init_tables();
    rate_ = (float)rate;
    if (max_frames > max_frames_) {
        free(buf_); free(side_); free(left_); free(right_); free(dry_);
        buf_ = (float*)calloc(max_frames, sizeof(float));
        dry_ = (float*)calloc(max_frames, sizeof(float));
        side_ = (float*)calloc(max_frames, sizeof(float));
        left_ = (float*)calloc(max_frames, sizeof(float));
        right_ = (float*)calloc(max_frames, sizeof(float));
        max_frames_ = max_frames;
    }
    if (!fx_mem_) {
        const size_t nfx = Delay::kSize + Chorus::kSize + Reverb::buffer_floats();
        fx_mem_ = (float*)calloc(nfx, sizeof(float));
        if (fx_mem_) prefault(fx_mem_, nfx * sizeof(float));
        if (fx_mem_) {
            delay_.set_buffer(fx_mem_);
            chorus_.set_buffer(fx_mem_ + Delay::kSize);
            reverb_.set_buffer(fx_mem_ + Delay::kSize + Chorus::kSize);
        }
    }
    if (!memory_data_) {
        memory_data_ = (float*)calloc(1u << kMemoryBits, sizeof(float));
        if (memory_data_) prefault(memory_data_, (size_t)(1u << kMemoryBits) * sizeof(float));
        memory_.data = memory_data_;
        memory_.mask = memory_data_ ? (1u << kMemoryBits) - 1 : 0;
    }
    memory_.write = 0;
    memory_.filled = 0;
    if (!inited_) {
        // Engines and effects allocate here, once, before the audio thread
        // exists.  One that cannot get its memory is never run without it:
        // PURE stands in at its place, so the engine numbers saved in
        // settings and presets keep meaning the same engines.
        for (int i = 0; i < num_engines_; ++i) {
            if (!engines_[i]->init(rate_, max_frames) && engines_[i] != &pure_) {
                fprintf(stderr, "fragments: engine %d could not get its memory; PURE plays instead\n", i);
                engines_[i] = &pure_;
            }
        }
        for (int k = 0; k < kFxSlots; ++k)
            if (fx_[k] && !fx_[k]->init(rate_, max_frames)) fx_[k] = NULL;
        inited_ = true;
    }
    for (int i = 0; i < num_engines_; ++i) {
        engines_[i]->set_memory(memory_data_ ? &memory_ : NULL);
        engines_[i]->reset(rate_);
    }
    if (fx_mem_) clear_effects();
    amp_ = 0.0f;
    asleep_ = true;
    quiet_blocks_ = 0;
    was_gate_ = false;
    dc_r_ = 1.0f - 6.2831853f * 3.0f / rate_;
    dc_xl_ = dc_yl_ = dc_xr_ = dc_yr_ = 0.0f;
    last_attack_ = last_release_ = last_glide_ = -1.0f;
    const float block_s = (float)max_frames / rate_;
    k_macro_ = 1.0f - expf(-block_s / 0.020f);
    k_switch_ = 1.0f - expf(-block_s / 0.004f);   // fast fade used when the engine changes
}

void Synth::render(int16_t* out, unsigned n, unsigned ch) {
    if (n > max_frames_ || !buf_ || !side_ || !left_ || !right_ || !dry_ || !fx_mem_) {  // never expected; fail silent
        memset(out, 0, (size_t)n * ch * sizeof(int16_t));
        return;
    }
    float p[P_COUNT];
    for (int i = 0; i < P_COUNT; ++i) p[i] = params_[i].load(std::memory_order_relaxed);
    bool gate = p[P_GATE] > 0.5f;
    const bool fx_on = p[P_FX_ON] > 0.5f;
    const float block_s = (float)n / rate_;

    // ---- asleep: nothing sounding, nothing ringing ----
    if (!gate && asleep_) {
        memset(out, 0, (size_t)n * ch * sizeof(int16_t));
        peak_.store(0.0f, std::memory_order_relaxed);
        awake_.store(false, std::memory_order_relaxed);
        was_gate_ = false;
        return;
    }
    awake_.store(true, std::memory_order_relaxed);

    // ---- engine change: fade the old one out quickly, then swap ----
    int want = (int)(p[P_ENGINE] + 0.5f);
    if (want < 0) want = 0;
    if (want >= num_engines_) want = num_engines_ - 1;
    bool switching = want != engine_;
    if (switching && amp_ < 1e-3f) {
        engine_ = want;
        engines_[engine_]->reset(rate_);
        scope_engine_.store(engine_, std::memory_order_relaxed);
        amp_ = 0.0f;
        switching = false;
        was_gate_ = false;   // the new engine gets a proper note start
    }
    if (switching) gate = false;

    // The sequencer may ask for part of a block: time constants must follow
    // the number of samples actually rendered.
    if (n != last_n_) {
        last_n_ = n;
        last_attack_ = last_release_ = last_glide_ = -1.0f;
        k_macro_ = 1.0f - expf(-block_s / 0.020f);
        k_switch_ = 1.0f - expf(-block_s / 0.004f);
    }

    // ---- envelope and glide coefficients (recomputed only when a control moves) ----
    if (p[P_ATTACK] != last_attack_) {
        last_attack_ = p[P_ATTACK];
        k_attack_ = 1.0f - expf(-block_s / map_attack_seconds(clamp01(last_attack_)));
    }
    if (p[P_RELEASE] != last_release_) {
        last_release_ = p[P_RELEASE];
        k_release_ = 1.0f - expf(-block_s / map_release_seconds(clamp01(last_release_)));
    }
    if (p[P_GLIDE] != last_glide_) {
        last_glide_ = p[P_GLIDE];
        k_glide_ = 1.0f - expf(-block_s / map_glide_seconds(clamp01(last_glide_)));
    }

    const float target_pitch = p[P_PITCH] < 0.0f ? 0.0f : (p[P_PITCH] > 127.0f ? 127.0f : p[P_PITCH]);
    const float target_a = clamp01(p[P_ENGINE_A]), target_b = clamp01(p[P_ENGINE_B]),
                target_c = clamp01(p[P_ENGINE_C]);
    const float hz_to_inc = 4294967296.0f / rate_;

    // A note that starts from silence must not glide in from wherever the last one ended.
    // Engines rely on this being the only place where a block's start values differ
    // from the previous block's end values (see EngineBlock in audio/engine.h).
    if (amp_ < 1e-4f) {
        pitch_ = target_pitch;
        eng_a_ = target_a;
        eng_b_ = target_b;
        eng_c_ = target_c;
        inc_ = (uint32_t)(midi_to_hz(pitch_) * hz_to_inc);
        if (asleep_) {
            engines_[engine_]->reset(rate_);
            filter_.reset();
        }
    }
    asleep_ = false;

    EngineBlock blk;
    blk.gate = gate;
    blk.pitch0 = pitch_;
    blk.trigger = gate && (!was_gate_ || p[P_NOTE_ID] != last_note_id_);
    last_note_id_ = p[P_NOTE_ID];
    was_gate_ = gate;
    blk.inc0 = inc_;
    blk.a0 = eng_a_;
    blk.b0 = eng_b_;
    blk.c0 = eng_c_;
    pitch_ += (target_pitch - pitch_) * k_glide_;
    eng_a_ += (target_a - eng_a_) * k_macro_;
    eng_b_ += (target_b - eng_b_) * k_macro_;
    eng_c_ += (target_c - eng_c_) * k_macro_;
    blk.inc1 = (uint32_t)(midi_to_hz(pitch_) * hz_to_inc);
    blk.pitch1 = pitch_;
    blk.a1 = eng_a_;
    blk.b1 = eng_b_;
    blk.c1 = eng_c_;
    inc_ = blk.inc1;

    SoundEngine* eng = engines_[engine_];
    const bool has_side = eng->has_side();
    float* x = buf_;
    float* side = side_;
    if (has_side) memset(side, 0, n * sizeof(float));
    eng->render(x, side, n, blk);

    // ---- amplitude envelope: exponential segments, linear within the block ----
    const float amp_target = gate ? 1.0f : 0.0f;
    const float amp0 = amp_;
    const float k_amp = amp_target > amp_ ? k_attack_ : (switching ? k_switch_ : k_release_);
    amp_ += (amp_target - amp_) * k_amp;
    if (!gate && amp_ < 1e-5f) amp_ = 0.0f;
    {
        float a = amp0;
        const float da = (amp_ - amp0) / (float)n;
        // 0.5: headroom for resonance, delay build-up and the reverb
        if (has_side) {
            for (unsigned i = 0; i < n; ++i) { a += da; const float g = a * 0.5f; x[i] *= g; side[i] *= g; }
        } else {
            for (unsigned i = 0; i < n; ++i) { a += da; x[i] *= a * 0.5f; }
        }
    }

    // ---- effects ----
    // While the chain runs, every stage runs: a stage switched in or out on a
    // threshold would pop, and one left idle would replay stale audio when it
    // came back.  Turning the whole chain on or off crossfades over one block
    // between the dry voice and the processed one.
    float* left = left_;
    float* right = right_;
    bool stereo = false;
    bool fx_running = false;
    const float fx_target = fx_on ? 1.0f : 0.0f;
    const bool run_chain = fx_on || fx_level_ > 0.0f;
    if (run_chain) {
        if (fx_level_ == 0.0f) clear_effects();   // starting from off: begin clean
        if (fx_level_ != fx_target) memcpy(dry_, x, n * sizeof(float));   // for the crossfade

        if (stage_mask_ & kStageDrive) drive_.process(x, n, clamp01(p[P_DRIVE]));
        if (stage_mask_ & kStageFilter)
            filter_.process(x, n, map_cutoff_hz(clamp01(p[P_CUTOFF])), clamp01(p[P_RESO]), rate_);
        if (stage_mask_ & kStageDelay)
            delay_.process(x, n, map_delay_seconds(clamp01(p[P_DELAY_TIME])) * rate_,
                           map_delay_feedback(clamp01(p[P_DELAY_FB])), clamp01(p[P_DELAY_MIX]));
        if (stage_mask_ & kStageChorus) {
            chorus_.process(x, left, right, n, clamp01(p[P_CHORUS]), rate_);
        } else {
            memcpy(left, x, n * sizeof(float));
            memcpy(right, x, n * sizeof(float));
        }
        stereo = true;
        // the engine's own stereo image joins after the mono effects
        if (has_side)
            for (unsigned i = 0; i < n; ++i) { left[i] += side[i]; right[i] -= side[i]; }
        if (stage_mask_ & kStageReverb) reverb_.process(left, right, n, clamp01(p[P_REVERB]), rate_);

        // the second and third pages: each effect runs while turned up, and
        // afterwards until its tail is gone
        static const ParamId kAmount[kFxSlots] = {P_FX1, P_FX2, P_FX3, P_FX4, P_FX5};
        static const ParamId kAux[kFxSlots] = {P_FX1_AUX, P_FX2_AUX, P_FX3_AUX, P_FX4_AUX, P_FX5_AUX};
        static const int kStage[kFxSlots] = {kStageFx1, kStageFx2, kStageFx3, kStageFx4, kStageFx5};
        for (int k = 0; k < kFxSlots; ++k) {
            if (!fx_[k] || !(stage_mask_ & kStage[k])) continue;
            const float amount = clamp01(p[kAmount[k]]);
            if (amount > 0.0005f) {
                fx_hot_[k] = kFxHotBlocks;
            } else if (fx_hot_[k] > 0) {
                if (--fx_hot_[k] == 0) { fx_[k]->reset(); continue; }
            } else {
                continue;
            }
            if (blk.trigger) fx_[k]->note_start();   // also re-struck notes, which the gate cannot show
            fx_[k]->process(left, right, n, amount, clamp01(p[kAux[k]]), gate);
            fx_running = true;
        }

        // effects switched on or off: a crossfade of 256 samples (5.8 ms),
        // however the sequencer splits the blocks (a piece can be 16 samples)
        if (fx_level_ != fx_target) {
            const float step = fx_target > fx_level_ ? 1.0f / 256.0f : -1.0f / 256.0f;
            float m = fx_level_;
            for (unsigned i = 0; i < n; ++i) {
                m += step;
                if (m > 1.0f) m = 1.0f;
                if (m < 0.0f) m = 0.0f;
                const float s2 = has_side ? side[i] : 0.0f;
                left[i] = (dry_[i] + s2) + (left[i] - (dry_[i] + s2)) * m;
                right[i] = (dry_[i] - s2) + (right[i] - (dry_[i] - s2)) * m;
            }
            fx_level_ = m;
            if (fx_level_ == 0.0f) clear_effects();   // fully off: nothing left to ring
        }
    } else if (has_side) {
        memcpy(left, x, n * sizeof(float));
        memcpy(right, x, n * sizeof(float));
        for (unsigned i = 0; i < n; ++i) { left[i] += side[i]; right[i] -= side[i]; }
        stereo = true;
    }
    if (!stereo) { left = x; right = x; }

    // ---- output: memory tap, volume, limiter, convert ----
    const float v = clamp01(p[P_VOLUME]);
    const float vol_target = v * v * 2.0f;   // squared taper; x2 restores the envelope headroom
    float vol = vol_;
    const float dvol = (vol_target - vol_) / (float)n;
    const float scale = p[P_MUTE] > 0.5f ? 0.0f : 32000.0f;
    float peak = 0.0f, raw_peak = 0.0f;
    float* mem = memory_.data;
    const unsigned mmask = memory_.mask;
    unsigned mw = memory_.write;
    // A 3 Hz DC blocker first: no engine or effect (a rotted NAND page, a
    // ring product, a crumbling tape) can push an offset into the output, the
    // recordings, or the memory that the listening engines read.
    const float dcr = dc_r_;
    float dxl = dc_xl_, dyl = dc_yl_, dxr = dc_xr_, dyr = dc_yr_;
    const bool old_limiter = old_limiter_;
    for (unsigned i = 0; i < n; ++i) {
        vol += dvol;
        const float l = left[i] - dxl + dcr * dyl;
        const float r = right[i] - dxr + dcr * dyr;
        dxl = left[i]; dyl = l;
        dxr = right[i]; dyr = r;
        if (mem) { mem[mw] = 0.5f * (l + r); mw = (mw + 1) & mmask; }
        const float al = fabsf(l), ar = fabsf(r);
        if (al > raw_peak) raw_peak = al;
        if (ar > raw_peak) raw_peak = ar;
        // the limiter: untouched up to -3.1 dBFS, never beyond +/-1 (audio/tables.h)
        float yl, yr;
        if (!old_limiter) { yl = output_limit(l * vol); yr = output_limit(r * vol); }
        else { yl = soft_clip(l * vol); yr = soft_clip(r * vol); }
        const float ayl = fabsf(yl), ayr = fabsf(yr);
        if (ayl > peak) peak = ayl;
        if (ayr > peak) peak = ayr;
        if (ch == 2) {
            out[2 * i] = (int16_t)(yl * scale);
            out[2 * i + 1] = (int16_t)(yr * scale);
        } else {
            out[i] = (int16_t)((yl + yr) * 0.5f * scale);
        }
    }
    if (!(fabsf(dyl) < 1e6f) || !(fabsf(dyr) < 1e6f) || !(fabsf(dxl) < 1e6f) || !(fabsf(dxr) < 1e6f))
        dxl = dyl = dxr = dyr = 0.0f;   // never let one bad sample stick
    dc_xl_ = dxl; dc_yl_ = dyl; dc_xr_ = dxr; dc_yr_ = dyr;
    if (mem) {
        memory_.write = mw;
        memory_.filled = memory_.filled + n > mmask + 1 ? mmask + 1 : memory_.filled + n;
    }
    vol_ = vol_target;
    peak_.store(peak, std::memory_order_relaxed);

    // ---- go to sleep once the note and every echo have died away ----
    if (!gate && !switching && amp_ == 0.0f && raw_peak < 1e-4f) {
        // With effects running, the silence must outlast the longest delay
        // (or a quiet stretch inside a page-2 or page-3 effect's tail) before we
        // can be sure nothing is still on its way.
        const unsigned need = fx_on ? (unsigned)((fx_running ? 8.0f : 1.6f) / block_s) : 4u;
        if (++quiet_blocks_ >= need) {
            asleep_ = true;
            quiet_blocks_ = 0;
            dc_xl_ = dc_yl_ = dc_xr_ = dc_yr_ = 0.0f;
            clear_effects();
            fx_level_ = 0.0f;   // the next note starts the chain afresh (and crossfades in)
            awake_.store(false, std::memory_order_relaxed);
        }
    } else {
        quiet_blocks_ = 0;
    }
}

}  // namespace fr

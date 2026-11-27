#include "platform/audio.h"

#include <alsa/asoundlib.h>
#include <errno.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

namespace fr {

// Wall-clock time.  CLOCK_THREAD_CPUTIME_ID would be the natural choice for a
// DSP load figure, but on this kernel (4.4.13-ntc, jiffy-based sched_clock)
// it only advances in 5 ms steps, which is useless at block scale.  The cost
// is that a block interrupted by another thread reports the interruption too;
// that makes the peak a "worst render latency", which is what matters anyway.
static inline double mono_seconds() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

void enable_fast_float_mode() {
#if defined(__arm__) && defined(__VFP_FP__)
    unsigned fpscr;
    __asm__ volatile("vmrs %0, fpscr" : "=r"(fpscr));
    fpscr |= (1u << 24) | (1u << 25);  // FZ (flush to zero) | DN (default NaN)
    __asm__ volatile("vmsr fpscr, %0" : : "r"(fpscr));
#endif
}

AudioOutput::AudioOutput()
    : pcm_(NULL), source_(NULL), started_(false), busy_(false), rate_(0), period_(0), buffer_(0),
      channels_(0), block_seconds_(0.0f), block_(NULL), quit_(false), realtime_(false), xruns_(0),
      errors_(0), load_avg_(0.0f), load_peak_(0.0f), blocks_(0) {
    device_[0] = 0;
}

AudioOutput::~AudioOutput() { stop(); }

bool AudioOutput::start(const AudioConfig& cfg, AudioSource* source, char* err, size_t errlen) {
    if (started_) return true;

    snd_pcm_t* pcm = NULL;
    int rc = snd_pcm_open(&pcm, cfg.device, SND_PCM_STREAM_PLAYBACK, 0);
    busy_ = rc == -EBUSY;
    if (rc < 0) {
        snprintf(err, errlen, "cannot open ALSA device %s: %s%s", cfg.device, snd_strerror(rc),
                 busy_ ? " (another program is using the sound card)" : "");
        return false;
    }

    snd_pcm_hw_params_t* hw;
    snd_pcm_hw_params_alloca(&hw);
    unsigned rate = cfg.rate;
    unsigned channels = cfg.channels;
    snd_pcm_uframes_t period = cfg.period;
    snd_pcm_uframes_t buffer = (snd_pcm_uframes_t)cfg.period * cfg.periods;
    const char* step = "hw_params_any";
    rc = snd_pcm_hw_params_any(pcm, hw);
    if (rc >= 0) { step = "access RW_INTERLEAVED";
        rc = snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED); }
    if (rc >= 0) { step = "format S16_LE";
        rc = snd_pcm_hw_params_set_format(pcm, hw, SND_PCM_FORMAT_S16_LE); }
    if (rc >= 0) { step = "channels";
        rc = snd_pcm_hw_params_set_channels(pcm, hw, channels);
        if (rc < 0) {  // fall back to whatever the device supports
            channels = channels == 2 ? 1 : 2;
            rc = snd_pcm_hw_params_set_channels(pcm, hw, channels);
        } }
    if (rc >= 0) { step = "rate";
        rc = snd_pcm_hw_params_set_rate_near(pcm, hw, &rate, 0); }
    if (rc >= 0) { step = "period size";
        rc = snd_pcm_hw_params_set_period_size_near(pcm, hw, &period, 0); }
    if (rc >= 0) { step = "buffer size";
        rc = snd_pcm_hw_params_set_buffer_size_near(pcm, hw, &buffer); }
    if (rc >= 0) { step = "hw_params";
        rc = snd_pcm_hw_params(pcm, hw); }
    if (rc >= 0) {
        snd_pcm_hw_params_get_period_size(hw, &period, 0);
        snd_pcm_hw_params_get_buffer_size(hw, &buffer);
        snd_pcm_sw_params_t* sw;
        snd_pcm_sw_params_alloca(&sw);
        step = "sw_params";
        rc = snd_pcm_sw_params_current(pcm, sw);
        if (rc >= 0) rc = snd_pcm_sw_params_set_start_threshold(pcm, sw, buffer - period);
        if (rc >= 0) rc = snd_pcm_sw_params_set_avail_min(pcm, sw, period);
        if (rc >= 0) rc = snd_pcm_sw_params(pcm, sw);
    }
    if (rc < 0) {
        snprintf(err, errlen, "ALSA %s: cannot set %s: %s", cfg.device, step, snd_strerror(rc));
        snd_pcm_close(pcm);
        return false;
    }

    block_ = (int16_t*)calloc((size_t)period * channels, sizeof(int16_t));
    if (!block_) {
        snprintf(err, errlen, "out of memory for audio block");
        snd_pcm_close(pcm);
        return false;
    }

    pcm_ = pcm;
    source_ = source;
    snprintf(device_, sizeof(device_), "%s", cfg.device);
    rate_ = rate;
    period_ = (unsigned)period;
    buffer_ = (unsigned)buffer;
    channels_ = channels;
    block_seconds_ = (float)period_ / (float)rate_;

    source_->prepare(rate_, period_);

    quit_.store(false);
    xruns_.store(0);
    errors_.store(0);
    blocks_.store(0);
    load_avg_.store(0.0f);
    load_peak_.store(0.0f);

    rc = pthread_create(&thread_, NULL, &AudioOutput::thread_entry, this);
    if (rc != 0) {
        snprintf(err, errlen, "cannot create audio thread: %s", strerror(rc));
        snd_pcm_close(pcm);
        pcm_ = NULL;
        free(block_);
        block_ = NULL;
        return false;
    }
    started_ = true;
    return true;
}

void AudioOutput::stop() {
    if (!started_) return;
    quit_.store(true);
    pthread_join(thread_, NULL);
    snd_pcm_close((snd_pcm_t*)pcm_);
    pcm_ = NULL;
    free(block_);
    block_ = NULL;
    started_ = false;
}

void* AudioOutput::thread_entry(void* self) {
    ((AudioOutput*)self)->run();
    return NULL;
}

void AudioOutput::run() {
    snd_pcm_t* pcm = (snd_pcm_t*)pcm_;
    enable_fast_float_mode();

    // Real-time priority keeps UI redraws from starving audio on the single
    // core.  It needs an rtprio rlimit; without it we run at normal priority.
    struct sched_param sp;
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = 20;
    realtime_.store(pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) == 0);

    // The 'null' device accepts any amount at once and never waits: pace it
    // to real time ourselves, or a silent test run would render (and record)
    // audio as fast as the CPU allows.
    const bool pace = snd_pcm_type(pcm) == SND_PCM_TYPE_NULL;
    struct timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);
    const long block_ns = (long)((double)period_ * 1e9 / (double)rate_);

    float load_avg = 0.0f, load_peak = 0.0f;
    unsigned closing_blocks = 0;
    for (;;) {
        const bool quitting = quit_.load(std::memory_order_relaxed);

        const double t0 = mono_seconds();
        source_->render(block_, period_, channels_);
        const float load = (float)(mono_seconds() - t0) / block_seconds_;
        load_avg += (load - load_avg) * 0.05f;
        // Ignore the first blocks (page faults, cache warm-up) for the peak.
        if (load > load_peak && blocks_.load(std::memory_order_relaxed) >= 16) load_peak = load;
        load_avg_.store(load_avg, std::memory_order_relaxed);
        load_peak_.store(load_peak, std::memory_order_relaxed);

        if (quitting) {
            // Whatever the source is doing, leave without a click: ramp the
            // first closing block to zero, then send one block of silence.
            const unsigned total = period_ * channels_;
            if (closing_blocks == 0) {
                for (unsigned i = 0; i < period_; ++i) {
                    const int32_t g = (int32_t)(((period_ - i) << 15) / period_);  // Q15
                    for (unsigned c = 0; c < channels_; ++c) {
                        int16_t& v = block_[i * channels_ + c];
                        v = (int16_t)(((int32_t)v * g) >> 15);
                    }
                }
            } else {
                memset(block_, 0, total * sizeof(int16_t));
            }
        }

        const int16_t* p = block_;
        snd_pcm_uframes_t left = period_;
        while (left > 0) {
            snd_pcm_sframes_t w = snd_pcm_writei(pcm, p, left);
            if (w < 0) {
                if (w == -EPIPE) {
                    const unsigned k = xruns_.fetch_add(1, std::memory_order_relaxed);
                    if (k < (unsigned)AudioStats::kMaxXrunTimes)
                        xrun_block_[k].store(blocks_.load(std::memory_order_relaxed),
                                             std::memory_order_relaxed);
                } else {
                    errors_.fetch_add(1, std::memory_order_relaxed);
                }
                if (snd_pcm_recover(pcm, (int)w, 1) < 0) {
                    // Unrecoverable (device gone?): back off instead of spinning.
                    usleep(20000);
                }
                break;  // drop the rest of this block
            }
            p += (size_t)w * channels_;
            left -= (snd_pcm_uframes_t)w;
        }
        blocks_.fetch_add(1, std::memory_order_relaxed);

        if (pace) {
            next.tv_nsec += block_ns;
            while (next.tv_nsec >= 1000000000L) { next.tv_nsec -= 1000000000L; ++next.tv_sec; }
            clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
        }

        if (quitting && ++closing_blocks >= 2) break;
    }
    snd_pcm_drain(pcm);
}

AudioStats AudioOutput::stats() const {
    AudioStats s;
    memset(&s, 0, sizeof(s));
    snprintf(s.device, sizeof(s.device), "%s", device_);
    s.rate = rate_;
    s.period = period_;
    s.buffer = buffer_;
    s.channels = channels_;
    s.realtime = realtime_.load(std::memory_order_relaxed);
    s.xruns = xruns_.load(std::memory_order_relaxed);
    s.errors = errors_.load(std::memory_order_relaxed);
    s.load_avg = load_avg_.load(std::memory_order_relaxed);
    s.load_peak = load_peak_.load(std::memory_order_relaxed);
    s.frames = (uint64_t)blocks_.load(std::memory_order_relaxed) * period_;
    s.latency_ms = rate_ ? 1000.0f * (float)buffer_ / (float)rate_ : 0.0f;
    for (unsigned i = 0; i < (unsigned)AudioStats::kMaxXrunTimes && i < s.xruns; ++i)
        s.xrun_times[i] = (float)xrun_block_[i].load(std::memory_order_relaxed) * block_seconds_;
    return s;
}

}  // namespace fr

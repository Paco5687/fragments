// ALSA playback thread.  It owns the device and the real-time loop and asks
// an AudioSource for one period of audio at a time.
//
// The audio thread never allocates, never touches files and takes no locks;
// sources must follow the same rules inside render().
#ifndef FRAGMENTS_PLATFORM_AUDIO_H
#define FRAGMENTS_PLATFORM_AUDIO_H

#include <atomic>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

namespace fr {

class AudioSource {
public:
    virtual ~AudioSource() {}
    // Called from start(), before the audio thread exists: allocate here.
    virtual void prepare(unsigned rate, unsigned max_frames) = 0;
    // Called on the audio thread.  Fill frames * channels interleaved samples.
    virtual void render(int16_t* out, unsigned frames, unsigned channels) = 0;
};

struct AudioConfig {
    const char* device;   // e.g. "hw:0,0"
    unsigned rate;        // requested sample rate
    unsigned period;      // requested period size in frames
    unsigned periods;     // requested periods per buffer
    unsigned channels;    // requested channel count (falls back to what the device accepts)
    AudioConfig() : device("hw:0,0"), rate(44100), period(256), periods(4), channels(2) {}
};

struct AudioStats {
    char device[32];
    unsigned rate, period, buffer, channels;  // values actually negotiated
    bool realtime;        // SCHED_FIFO was granted
    unsigned xruns;       // underruns recovered
    unsigned errors;      // other write errors
    float load_avg;       // render wall time / block duration (smoothed), 0..1
    float load_peak;      // worst single block, including any preemption
    uint64_t frames;      // frames written
    float latency_ms;     // buffer length in milliseconds
    enum { kMaxXrunTimes = 12 };
    float xrun_times[kMaxXrunTimes];  // seconds since start of the first underruns
};

class AudioOutput {
public:
    AudioOutput();
    ~AudioOutput();

    bool start(const AudioConfig& cfg, AudioSource* source, char* err, size_t errlen);
    // Fades the last block out, drains and closes the device.  Safe to call twice.
    void stop();
    bool running() const { return started_; }
    // After a failed start(): the device exists but another program has it
    // open (EBUSY).  In appliance mode that is the installed instrument.
    bool device_busy() const { return busy_; }

    AudioStats stats() const;

private:
    AudioOutput(const AudioOutput&);
    AudioOutput& operator=(const AudioOutput&);

    static void* thread_entry(void* self);
    void run();

    void* pcm_;  // snd_pcm_t*
    AudioSource* source_;
    pthread_t thread_;
    bool started_;
    bool busy_;  // the last start() could not open the device: in use
    char device_[32];
    unsigned rate_, period_, buffer_, channels_;
    float block_seconds_;
    int16_t* block_;  // interleaved, period_ * channels_

    std::atomic<bool> quit_;
    std::atomic<bool> realtime_;
    std::atomic<unsigned> xruns_, errors_;
    std::atomic<float> load_avg_, load_peak_;
    std::atomic<unsigned> blocks_;
    std::atomic<unsigned> xrun_block_[AudioStats::kMaxXrunTimes];
};

// Put the calling thread's FPU into "RunFast" mode (flush-to-zero, default
// NaN).  On the Cortex-A8 this lets scalar float maths use the fast NEON
// pipeline and removes denormal slow-downs.  No-op on other CPUs.
void enable_fast_float_mode();

}  // namespace fr

#endif

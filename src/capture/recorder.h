// Capture: records what the instrument plays, and plays recordings back.
//
// It wraps the synth as an AudioSource.  On the audio thread it only copies
// each finished block into a history ring (and mixes in playback); a separate
// disk thread watches that history, decides when a take starts and ends, and
// does all file work.  The ring always holds the last ~12 seconds, so a take
// can begin *before* the note that triggered it (pre-roll) and nothing is
// kept until the playing has lasted long enough to be worth keeping.
//
// Takes are held in memory while music is sounding and written to the flash
// only in quiet moments (and on exit).  On this hardware any sizeable write
// to the NAND freezes every process for tens to hundreds of milliseconds --
// measured: 18 underruns a minute when writing as we went -- so the flash is
// simply left alone while there is something to hear.  The price is that a
// power cut loses whatever has not reached the flash yet.
#ifndef FRAGMENTS_CAPTURE_RECORDER_H
#define FRAGMENTS_CAPTURE_RECORDER_H

#include <atomic>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include "capture/ring.h"
#include "platform/audio.h"

namespace fr {

// Preference mappings (settings store 0..1).
inline float map_cap_preroll(float v) { return v * 10.0f; }                 // 0..10 s
inline float map_cap_timeout(float v) { return 1.0f + v * 9.0f; }           // 1..10 s
inline float map_cap_threshold_db(float v) { return -70.0f + v * 40.0f; }   // -70..-30 dBFS
inline float map_cap_min(float v) { return v * 10.0f; }                     // 0..10 s

struct CaptureConfig {
    bool auto_on;
    float preroll_s, timeout_s, threshold_db, min_s;
    float max_take_s;      // a longer take is split
    float tail_s;          // silence kept after the last sound
    float quiet_s;         // silence needed before anything is written to flash
    float max_memory_mb;   // unsaved audio beyond this is written even while playing
    CaptureConfig()
        : auto_on(true), preroll_s(3.0f), timeout_s(4.0f), threshold_db(-50.0f), min_s(2.0f),
          max_take_s(600.0f), tail_s(1.0f), quiet_s(1.5f), max_memory_mb(96.0f) {}
};

// What was being played, stored next to each take.
struct TakeInfo {
    char mode[12], engine[12], key[4], scale[24], pitch_mode[12];
    int octave, span, tempo, preset;
    char seed[12];
    char settings_text[3072];
};

struct CaptureStatus {
    enum State { kIdle, kRecordingAuto, kRecordingManual };
    State state;
    float take_seconds;        // length of the take being written
    unsigned takes_saved;      // completely written to flash since start
    float unsaved_seconds;     // audio still held in memory
    unsigned dropped_frames;   // audio lost because the disk could not keep up
    bool storage_low;          // automatic capture is held off
    char last_file[128];       // base name of the most recent finished take
    bool playing;
    float play_pos, play_len;  // seconds
    char error[96];            // last file error, empty if none
};

class Capture : public AudioSource {
public:
    explicit Capture(AudioSource* inner);
    virtual ~Capture();

    // Start the disk thread; takes go to `dir` (created if needed).
    bool start(const char* dir);
    // Finish the current take, stop playback and the thread.  Safe to call twice.
    void stop();

    // --- UI thread ---
    void set_config(const CaptureConfig& c);
    void set_take_info(const TakeInfo& info);
    void manual_toggle();                    // start or stop a manual recording
    void play(const char* wav_path);
    void stop_playback();
    void set_mute(bool on) { mute_.store(on); }   // silence the output only; capture still hears
    // The battery is about to die: write everything to the flash at once,
    // even while sound plays (dropouts are better than lost takes).
    void set_urgent(bool on) { urgent_.store(on); }
    CaptureStatus status();
    // Wait until the disk thread has examined everything written so far and
    // has put every finished take on the flash (tests).
    void wait_caught_up();
    // Self-test only: jump the history forward by `frames`, as if that much
    // time had passed (call from the thread that renders).
    void test_skip(uint32_t frames) { history_.skip(frames); }

    // --- AudioSource (audio thread) ---
    virtual void prepare(unsigned rate, unsigned max_frames);
    virtual void render(int16_t* out, unsigned frames, unsigned channels);

private:
    Capture(const Capture&);
    Capture& operator=(const Capture&);

    static void* thread_entry(void* self);
    void run();
    struct Take;
    void step_capture(uint32_t w, const CaptureConfig& cfg);
    bool open_take(uint32_t from, bool manual);
    void write_until(uint32_t limit);
    void close_take();
    // Write some of the oldest unsaved audio to flash.  Returns true if there
    // is more to do.
    bool commit_step(unsigned max_frames);
    void drop_take(int index);
    void discard_part(Take& t);
    void step_playback();
    void close_player();

    AudioSource* inner_;
    unsigned rate_, channels_, max_frames_;
    HistoryRing history_;
    PlayFifo play_fifo_;
    int16_t* play_tmp_;      // audio thread scratch
    std::atomic<bool> mute_;
    std::atomic<bool> play_active_;   // audio thread should pop the FIFO
    std::atomic<bool> play_stop_;     // UI asked to stop: fade out, then flush
    std::atomic<bool> play_eof_;      // disk thread reached the end of the file
    std::atomic<uint32_t> play_frames_out_;

    // --- disk thread ---
    pthread_t thread_;
    bool thread_running_;
    std::atomic<bool> quit_;
    pthread_mutex_t lock_;   // UI <-> disk thread only; never taken on the audio thread
    char dir_[200];
    CaptureConfig cfg_;
    TakeInfo info_;
    bool want_manual_toggle_;
    char want_play_[256];
    bool want_play_set_, want_play_stop_;
    CaptureStatus status_;

    int16_t* io_buf_;        // chunk buffer for scanning and writing
    uint32_t scan_pos_;      // next frame to examine
    std::atomic<uint32_t> scanned_;
    bool active_;            // a run of activity is in progress
    uint32_t act_start_, last_active_;
    enum { kMaxTakes = 8 };
    Take* takes_;            // queue: [0] is the oldest unsaved take
    int ntakes_;
    bool recording_;         // the newest take is still being added to
    bool manual_;
    uint32_t written_pos_, take_start_, prev_take_end_;
    bool have_prev_take_;
    uint64_t unsaved_frames_;
    bool storage_critical_;
    std::atomic<bool> urgent_;
    std::atomic<int> finished_pending_;   // finished takes not yet on the flash
    void* player_;           // SNDFILE* being played
    uint32_t play_total_;
    double last_space_check_;
};

}  // namespace fr

#endif

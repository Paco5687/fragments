#include "capture/recorder.h"

#include <math.h>
#include <sndfile.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#include "audio/tables.h"
#include "capture/library.h"
#include "core/util.h"

#ifndef FRAGMENTS_VERSION
#define FRAGMENTS_VERSION "dev"
#endif

namespace fr {

namespace {

const unsigned kHistoryFrames = 1u << 19;   // 11.9 s at 44.1 kHz, 2 MB
const unsigned kPlayFifoFrames = 1u << 14;  // 0.37 s
const unsigned kChunk = 1024;               // analysis granularity: 23 ms
const unsigned kIoFrames = 4096;
const unsigned kSafetyMargin = 16384;       // stay this far from being overwritten
// Recordings share the root filesystem with the operating system: automatic
// capture stops well before the system itself could run short, and below the
// critical level nothing more is written at all.
const long long kLowFreeBytes = 500LL * 1024 * 1024;
const long long kCriticalFreeBytes = 200LL * 1024 * 1024;
const unsigned kChunkFrames = 1u << 16;     // memory is taken 256 kB (1.5 s) at a time
const unsigned kMaxChunks = 512;            // 12.7 minutes: more than the longest take
const unsigned kCommitFrames = 16384;       // written to flash per step: 64 kB

inline int32_t ahead(uint32_t a, uint32_t b) { return (int32_t)(a - b); }   // a - b, wrap-safe

}  // namespace

// A take that has not completely reached the flash yet.
struct Capture::Take {
    char base[96];
    char created[24];
    TakeInfo info;
    bool manual;
    bool finished;           // no more audio will be added
    bool failed;             // the file could not be written
    void* sf;                // SNDFILE*, opened when the first audio is written
    uint32_t total;          // frames added
    uint32_t committed;      // frames written to flash
    int16_t* chunks[kMaxChunks];
};

Capture::Capture(AudioSource* inner)
    : inner_(inner), rate_(44100), channels_(2), max_frames_(0), play_tmp_(NULL), mute_(false),
      play_active_(false), play_stop_(false), play_eof_(false), play_frames_out_(0),
      thread_running_(false), quit_(false), want_manual_toggle_(false), want_play_set_(false),
      want_play_stop_(false), io_buf_(NULL), scan_pos_(0), scanned_(0), active_(false),
      act_start_(0), last_active_(0), takes_(NULL), ntakes_(0), recording_(false), manual_(false),
      written_pos_(0), take_start_(0), prev_take_end_(0), have_prev_take_(false),
      unsaved_frames_(0), storage_critical_(false), urgent_(false), finished_pending_(0), player_(NULL), play_total_(0), last_space_check_(-1000.0) {
    takes_ = (Take*)calloc(kMaxTakes, sizeof(Take));
    pthread_mutex_init(&lock_, NULL);
    dir_[0] = 0;
    want_play_[0] = 0;
    memset(&info_, 0, sizeof(info_));
    memset(&status_, 0, sizeof(status_));
}

Capture::~Capture() {
    stop();
    free(play_tmp_);
    free(io_buf_);
    while (ntakes_ > 0) drop_take(ntakes_ - 1);
    free(takes_);
    pthread_mutex_destroy(&lock_);
}

// ---------------------------------------------------------------------------
// Audio thread
// ---------------------------------------------------------------------------

void Capture::prepare(unsigned rate, unsigned max_frames) {
    inner_->prepare(rate, max_frames);
    rate_ = rate;
    if (max_frames > max_frames_) {
        free(play_tmp_);
        play_tmp_ = (int16_t*)calloc((size_t)max_frames * 2, sizeof(int16_t));
        max_frames_ = max_frames;
    }
    history_.init(kHistoryFrames, 2);
    play_fifo_.init(kPlayFifoFrames, 2);
    if (!io_buf_) io_buf_ = (int16_t*)calloc((size_t)kIoFrames * 2, sizeof(int16_t));
}

void Capture::render(int16_t* out, unsigned n, unsigned ch) {
    inner_->render(out, n, ch);
    if (n > max_frames_ || !play_tmp_) return;

    // History always holds stereo, whatever the device accepted.
    if (ch == 2) {
        history_.write(out, n);
    } else {
        for (unsigned i = 0; i < n; ++i) play_tmp_[2 * i] = play_tmp_[2 * i + 1] = out[i];
        history_.write(play_tmp_, n);
    }

    // Playback is mixed in after the tap, so playing a take back never
    // records it again.  The live sound and the take each reach full scale,
    // so where their peaks coincide the overshoot is bent over with the
    // limiter's curve (limit_mix16, audio/tables.h) instead of being cut flat
    // by a clamp.  Either alone passes unchanged, so nothing switches when a
    // take starts or stops.
    if (play_active_.load(std::memory_order_acquire)) {
        const bool stopping = play_stop_.load(std::memory_order_acquire);
        const unsigned got = play_fifo_.pop(play_tmp_, n);
        for (unsigned i = 0; i < got; ++i) {
            int32_t l = play_tmp_[2 * i], r = play_tmp_[2 * i + 1];
            if (stopping) {   // ramp to nothing over this block
                const int32_t g = (int32_t)(((got - i) << 15) / got);
                l = (l * g) >> 15;
                r = (r * g) >> 15;
            }
            if (ch == 2) {
                out[2 * i] = limit_mix16(out[2 * i], l);
                out[2 * i + 1] = limit_mix16(out[2 * i + 1], r);
            } else {
                out[i] = limit_mix16(out[i], (l + r) / 2);
            }
        }
        play_frames_out_.fetch_add(got, std::memory_order_relaxed);
        if (stopping) {
            play_fifo_.flush_from_consumer();
            play_stop_.store(false, std::memory_order_release);
            play_active_.store(false, std::memory_order_release);
        } else if (got < n && play_eof_.load(std::memory_order_acquire)) {
            play_active_.store(false, std::memory_order_release);
        }
    }

    if (mute_.load(std::memory_order_relaxed)) memset(out, 0, (size_t)n * ch * sizeof(int16_t));
}

// ---------------------------------------------------------------------------
// UI thread
// ---------------------------------------------------------------------------

// Takes interrupted by a power cut are left as <name>.wav.part with a header
// that was current at their last write: give them their proper name.
static void recover_parts(const char* dir) {
    DIR* d = opendir(dir);
    if (!d) return;
    struct dirent* de;
    int recovered = 0;
    while ((de = readdir(d)) != NULL) {
        const size_t n = strlen(de->d_name);
        if (n < 10 || n > 200 || strcmp(de->d_name + n - 9, ".wav.part") != 0) continue;
        char part[420], wav[420], meta[420];
        snprintf(part, sizeof(part), "%s/%s", dir, de->d_name);
        snprintf(wav, sizeof(wav), "%s/%.*s", dir, (int)(n - 5), de->d_name);   // drop ".part"
        snprintf(meta, sizeof(meta), "%s/%.*s.meta", dir, (int)(n - 9), de->d_name);
        if (file_exists(wav) || rename(part, wav) != 0) continue;
        if (!file_exists(meta)) {
            RecordingMeta m;
            meta_defaults(&m);
            snprintf(m.source, sizeof(m.source), "%s", "recov");
            snprintf(m.title, sizeof(m.title), "%s", "recovered");
            struct stat st;
            if (stat(wav, &st) == 0 && st.st_size > 44) m.duration = (float)(st.st_size - 44) / (44100.0f * 4.0f);
            meta_write(meta, m, NULL);
        }
        ++recovered;
    }
    closedir(d);
    if (recovered) sync_dir(dir);
}

bool Capture::start(const char* dir) {
    if (thread_running_) return true;
    snprintf(dir_, sizeof(dir_), "%s", dir);
    make_dirs(dir_);
    recover_parts(dir_);
    if (!io_buf_) return false;   // prepare() has not run
    quit_.store(false);
    scan_pos_ = history_.write_pos();
    scanned_.store(scan_pos_);
    if (pthread_create(&thread_, NULL, &Capture::thread_entry, this) != 0) return false;
    thread_running_ = true;
    return true;
}

void Capture::stop() {
    if (!thread_running_) return;
    quit_.store(true);
    pthread_join(thread_, NULL);
    thread_running_ = false;
}

void Capture::set_config(const CaptureConfig& c) {
    pthread_mutex_lock(&lock_);
    cfg_ = c;
    pthread_mutex_unlock(&lock_);
}

void Capture::set_take_info(const TakeInfo& info) {
    pthread_mutex_lock(&lock_);
    info_ = info;
    pthread_mutex_unlock(&lock_);
}

void Capture::manual_toggle() {
    pthread_mutex_lock(&lock_);
    want_manual_toggle_ = true;
    pthread_mutex_unlock(&lock_);
}

void Capture::play(const char* wav_path) {
    pthread_mutex_lock(&lock_);
    snprintf(want_play_, sizeof(want_play_), "%s", wav_path);
    want_play_set_ = true;
    want_play_stop_ = false;
    pthread_mutex_unlock(&lock_);
}

void Capture::stop_playback() {
    pthread_mutex_lock(&lock_);
    want_play_stop_ = true;
    want_play_set_ = false;
    pthread_mutex_unlock(&lock_);
}

CaptureStatus Capture::status() {
    pthread_mutex_lock(&lock_);
    CaptureStatus s = status_;
    pthread_mutex_unlock(&lock_);
    s.playing = play_active_.load(std::memory_order_acquire);
    s.play_pos = (float)play_frames_out_.load(std::memory_order_relaxed) / (float)rate_;
    return s;
}

void Capture::wait_caught_up() {
    for (int i = 0; i < 2000 && thread_running_; ++i) {
        if (scanned_.load(std::memory_order_acquire) == history_.write_pos()) break;
        usleep(2000);
    }
    // finished takes reach the flash a little later, once it has been quiet
    for (int i = 0; i < 2500 && thread_running_ && finished_pending_.load(std::memory_order_acquire) > 0; ++i)
        usleep(2000);
}

// ---------------------------------------------------------------------------
// Disk thread
// ---------------------------------------------------------------------------

void* Capture::thread_entry(void* self) {
    ((Capture*)self)->run();
    return NULL;
}

void Capture::drop_take(int index) {
    Take& t = takes_[index];
    if (t.sf) sf_close((SNDFILE*)t.sf);
    for (unsigned c = 0; c < kMaxChunks; ++c) free(t.chunks[c]);
    if (t.total > t.committed) unsaved_frames_ -= t.total - t.committed;
    memmove(takes_ + index, takes_ + index + 1, (size_t)(ntakes_ - index - 1) * sizeof(Take));
    --ntakes_;
    memset(&takes_[ntakes_], 0, sizeof(Take));
}

bool Capture::open_take(uint32_t from, bool manual) {
    if (ntakes_ >= kMaxTakes || !takes_) return false;   // the queue is drained first (see run())
    Take& t = takes_[ntakes_];
    memset(&t, 0, sizeof(t));

    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    char stamp[32];
    strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tmv);
    strftime(t.created, sizeof(t.created), "%Y-%m-%d %H:%M:%S", &tmv);
    snprintf(t.base, sizeof(t.base), "%s", stamp);
    for (int n = 2; n < 100; ++n) {
        char path[320], part[330];
        snprintf(path, sizeof(path), "%s/%s.wav", dir_, t.base);
        snprintf(part, sizeof(part), "%s/%s.wav.part", dir_, t.base);
        bool clash = file_exists(path) || file_exists(part);
        for (int k = 0; k < ntakes_ && !clash; ++k) clash = !strcmp(takes_[k].base, t.base);
        if (!clash) break;
        snprintf(t.base, sizeof(t.base), "%s-%d", stamp, n);   // two takes in one second
    }
    pthread_mutex_lock(&lock_);
    t.info = info_;
    pthread_mutex_unlock(&lock_);
    t.manual = manual;
    ++ntakes_;
    recording_ = true;
    manual_ = manual;
    written_pos_ = take_start_ = from;
    return true;
}

// Copy history into the current take's memory.  No file access here.
void Capture::write_until(uint32_t limit) {
    Take& t = takes_[ntakes_ - 1];
    while (ahead(limit, written_pos_) > 0) {
        if (!history_.still_valid(written_pos_, kSafetyMargin)) {
            // We fell hopelessly behind: skip what has been overwritten.
            const uint32_t resume = history_.write_pos() - history_.capacity() + 4 * kSafetyMargin;
            pthread_mutex_lock(&lock_);
            status_.dropped_frames += (unsigned)ahead(resume, written_pos_);
            pthread_mutex_unlock(&lock_);
            written_pos_ = resume;
            if (ahead(limit, written_pos_) <= 0) break;
        }
        const unsigned chunk = t.total / kChunkFrames, at = t.total % kChunkFrames;
        if (chunk >= kMaxChunks) break;                 // cannot happen below max_take_s
        if (!t.chunks[chunk]) {
            t.chunks[chunk] = (int16_t*)malloc((size_t)kChunkFrames * 2 * sizeof(int16_t));
            if (!t.chunks[chunk]) {
                pthread_mutex_lock(&lock_);
                snprintf(status_.error, sizeof(status_.error), "recording: out of memory");
                pthread_mutex_unlock(&lock_);
                written_pos_ = limit;                   // drop this stretch rather than stall
                break;
            }
        }
        unsigned n = (unsigned)ahead(limit, written_pos_);
        if (n > kChunkFrames - at) n = kChunkFrames - at;
        history_.read(written_pos_, t.chunks[chunk] + (size_t)at * 2, n);
        written_pos_ += n;
        t.total += n;
        unsaved_frames_ += n;
    }
}

void Capture::close_take() {
    if (!recording_) return;
    recording_ = false;
    prev_take_end_ = written_pos_;
    have_prev_take_ = true;
    Take& t = takes_[ntakes_ - 1];
    t.manual = manual_;
    t.finished = true;
    if (t.total < rate_ / 4) {   // nothing worth keeping (REC pressed twice)
        discard_part(t);          // or it would come back as a "recovered" take
        drop_take(ntakes_ - 1);
    }
}

// Close and delete the partial file of a take that is being thrown away.
void Capture::discard_part(Take& t) {
    if (!t.sf) return;
    sf_close((SNDFILE*)t.sf);
    t.sf = NULL;
    char part[330];
    snprintf(part, sizeof(part), "%s/%s.wav.part", dir_, t.base);
    unlink(part);
}

// Move up to max_frames of the oldest unsaved take from memory to the flash.
bool Capture::commit_step(unsigned max_frames) {
    if (ntakes_ == 0) return false;
    Take& t = takes_[0];
    char path[320];

    // Storage nearly full: keep what is already on the flash, write nothing
    // more.  A take with nothing on the flash yet is not saved at all (no
    // empty file, no "saved" count); one that is partly written is finished
    // where it stands.
    if (storage_critical_ && t.committed < t.total) {
        const bool nothing_written = t.committed == 0;
        if (recording_ && ntakes_ == 1) recording_ = false;   // this was the take being recorded
        pthread_mutex_lock(&lock_);
        snprintf(status_.error, sizeof(status_.error), "%s",
                 nothing_written ? "storage nearly full: take not saved" : "storage nearly full: take cut short");
        pthread_mutex_unlock(&lock_);
        if (nothing_written) {
            discard_part(t);
            drop_take(0);
            return ntakes_ > 0;
        }
        unsaved_frames_ -= t.total - t.committed;
        t.total = t.committed;
        t.finished = true;
    }

    if (!t.sf && !t.failed && t.total > t.committed) {
        SF_INFO sfi;
        memset(&sfi, 0, sizeof(sfi));
        sfi.samplerate = (int)rate_;
        sfi.channels = 2;
        sfi.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
        // Written under a temporary name: CAPTURE only lists finished takes,
        // so nothing can rename or delete a take while it is being written.
        snprintf(path, sizeof(path), "%s/%s.wav.part", dir_, t.base);
        t.sf = sf_open(path, SFM_WRITE, &sfi);
        if (!t.sf) {
            t.failed = true;
            pthread_mutex_lock(&lock_);
            snprintf(status_.error, sizeof(status_.error), "cannot record: %s", sf_strerror(NULL));
            pthread_mutex_unlock(&lock_);
        }
    }

    unsigned budget = max_frames;
    while (budget > 0 && t.committed < t.total) {
        const unsigned chunk = t.committed / kChunkFrames, at = t.committed % kChunkFrames;
        unsigned n = t.total - t.committed;
        if (n > kChunkFrames - at) n = kChunkFrames - at;
        if (n > budget) n = budget;
        if (t.sf && sf_writef_short((SNDFILE*)t.sf, t.chunks[chunk] + (size_t)at * 2, n) != (sf_count_t)n) {
            t.failed = true;
            pthread_mutex_lock(&lock_);
            snprintf(status_.error, sizeof(status_.error), "recording: write failed (disk full?)");
            pthread_mutex_unlock(&lock_);
        }
        t.committed += n;
        unsaved_frames_ -= n;
        budget -= n;
        if (t.committed % kChunkFrames == 0) {          // that block of memory is done with
            free(t.chunks[chunk]);
            t.chunks[chunk] = NULL;
        }
    }
    if (t.sf && budget < max_frames) {
        // Keep the header current and the data really on the flash, so a power
        // cut leaves a playable file up to here (recovered at the next start).
        sf_command((SNDFILE*)t.sf, SFC_UPDATE_HEADER_NOW, NULL, 0);
        sf_write_sync((SNDFILE*)t.sf);
    }

    if (t.finished && t.committed >= t.total) {
        const bool ok = t.sf && !t.failed;
        if (t.sf) {
            // Leave nothing for the kernel to write later: a deferred flush
            // would land seconds from now, possibly in the middle of a phrase.
            sf_command((SNDFILE*)t.sf, SFC_UPDATE_HEADER_NOW, NULL, 0);
            sf_write_sync((SNDFILE*)t.sf);
            sf_close((SNDFILE*)t.sf);
            t.sf = NULL;
            char part[330];
            snprintf(part, sizeof(part), "%s/%s.wav.part", dir_, t.base);
            snprintf(path, sizeof(path), "%s/%s.wav", dir_, t.base);
            if (ok && rename(part, path) != 0) {
                pthread_mutex_lock(&lock_);
                snprintf(status_.error, sizeof(status_.error), "recording: could not finish %s", t.base);
                pthread_mutex_unlock(&lock_);
            }
            sync_dir(dir_);
        }
        if (ok) {
            RecordingMeta m;
            meta_defaults(&m);
            snprintf(m.created, sizeof(m.created), "%s", t.created);
            snprintf(m.source, sizeof(m.source), "%s", t.manual ? "manual" : "auto");
            m.duration = (float)t.total / (float)rate_;
            m.rate = (int)rate_;
            m.channels = 2;
            snprintf(m.mode, sizeof(m.mode), "%s", t.info.mode);
            snprintf(m.engine, sizeof(m.engine), "%s", t.info.engine);
            snprintf(m.key, sizeof(m.key), "%s", t.info.key);
            snprintf(m.scale, sizeof(m.scale), "%s", t.info.scale);
            snprintf(m.pitch_mode, sizeof(m.pitch_mode), "%s", t.info.pitch_mode);
            m.octave = t.info.octave;
            m.span = t.info.span;
            m.tempo = t.info.tempo;
            m.preset = t.info.preset;
            snprintf(m.seed, sizeof(m.seed), "%s", t.info.seed);
            char settings[3200];
            snprintf(settings, sizeof(settings), "# app_version %s\n%s", FRAGMENTS_VERSION, t.info.settings_text);
            snprintf(path, sizeof(path), "%s/%s.meta", dir_, t.base);
            meta_write(path, m, settings);
            sync_dir(dir_);
            pthread_mutex_lock(&lock_);
            ++status_.takes_saved;
            snprintf(status_.last_file, sizeof(status_.last_file), "%s", t.base);
            pthread_mutex_unlock(&lock_);
        }
        drop_take(0);
    }
    return ntakes_ > 0 && (takes_[0].committed < takes_[0].total || takes_[0].finished);
}

void Capture::step_capture(uint32_t pos, const CaptureConfig& cfg) {
    const uint32_t preroll = (uint32_t)(cfg.preroll_s * rate_);
    const uint32_t timeout = (uint32_t)(cfg.timeout_s * rate_);
    const uint32_t min_len = (uint32_t)(cfg.min_s * rate_);
    const uint32_t tail = (uint32_t)(cfg.tail_s * rate_);
    const uint32_t max_take = (uint32_t)(cfg.max_take_s * rate_);

    pthread_mutex_lock(&lock_);
    bool toggle = want_manual_toggle_;
    want_manual_toggle_ = false;
    const bool storage_low = status_.storage_low;
    pthread_mutex_unlock(&lock_);

    // Positions are 32-bit frame counters that wrap after 27 hours and are
    // compared as signed differences, valid only within 13.5 hours.  Forget
    // anything that has dropped out of the history window long before that.
    if (have_prev_take_ && (uint32_t)(pos - prev_take_end_) > history_.capacity()) have_prev_take_ = false;
    if (active_ && !recording_ && (uint32_t)(pos - act_start_) > history_.capacity())
        act_start_ = pos - (history_.capacity() - 4 * kSafetyMargin);

    // Storage nearly full: no new takes, and the current one ends now.
    if (storage_critical_) {
        if (toggle && !recording_) {
            pthread_mutex_lock(&lock_);
            snprintf(status_.error, sizeof(status_.error), "storage nearly full: cannot record");
            pthread_mutex_unlock(&lock_);
        }
        toggle = false;
        if (recording_) { write_until(pos); close_take(); active_ = false; }
        return;
    }

    if (!recording_) {
        // How far back may a new take reach?  Not past what the ring still
        // holds, and not into the previous take.
        uint32_t earliest = pos - (history_.capacity() - 4 * kSafetyMargin);
        if (have_prev_take_ && ahead(prev_take_end_, earliest) > 0) earliest = prev_take_end_;
        if (toggle) {
            uint32_t from = pos - preroll;
            if (ahead(earliest, from) > 0) from = earliest;
            if (!open_take(from, true)) active_ = false;
        } else if (cfg.auto_on && !storage_low && active_ &&
                   (uint32_t)ahead(last_active_, act_start_) >= min_len) {
            uint32_t from = act_start_ - preroll;
            if (ahead(earliest, from) > 0) from = earliest;
            if (!open_take(from, false)) active_ = false;
        } else if (active_ && (uint32_t)ahead(pos, last_active_) > timeout) {
            active_ = false;   // it stopped before it was long enough to keep
        }
        return;
    }

    if (!manual_ && (!cfg.auto_on || storage_low) && !toggle) {
        // Automatic capture was switched off (or suspended because nobody is
        // playing) while an automatic take was running: finish it now.
        write_until(pos);
        close_take();
        active_ = false;
        return;
    }
    if (toggle && !manual_) {
        manual_ = true;        // REC during an automatic take: keep going until told to stop
    } else if (toggle) {
        write_until(pos);
        close_take();
        active_ = false;
        return;
    }

    if (manual_) {
        write_until(pos);
    } else {
        // Hold back silence beyond the tail.  If playing resumes within the
        // timeout the gap is written after all, because it is part of the idea.
        const bool silent_long = (uint32_t)ahead(pos, last_active_) > tail;
        write_until(silent_long ? last_active_ + tail : pos);
        if ((uint32_t)ahead(pos, last_active_) > timeout) {
            close_take();
            active_ = false;
            return;
        }
    }
    if (recording_ && (uint32_t)ahead(written_pos_, take_start_) >= max_take) {
        const bool was_manual = manual_;
        close_take();
        act_start_ = written_pos_;     // carry straight on in a new file
        if (was_manual) open_take(written_pos_, true);
    }
}

void Capture::close_player() {
    if (player_) {
        sf_close((SNDFILE*)player_);
        player_ = NULL;
    }
}

void Capture::step_playback() {
    pthread_mutex_lock(&lock_);
    const bool stop = want_play_stop_;
    const bool start = want_play_set_;
    char path[256];
    snprintf(path, sizeof(path), "%s", want_play_);
    want_play_stop_ = false;
    pthread_mutex_unlock(&lock_);

    if (stop || start) {
        close_player();
        if (play_active_.load(std::memory_order_acquire)) {
            // let the audio thread fade out and empty the queue first
            play_stop_.store(true, std::memory_order_release);
            if (start) return;         // the request stays pending; try again next round
        }
    }
    if (start && !play_active_.load(std::memory_order_acquire)) {
        pthread_mutex_lock(&lock_);
        want_play_set_ = false;
        pthread_mutex_unlock(&lock_);
        SF_INFO sfi;
        memset(&sfi, 0, sizeof(sfi));
        SNDFILE* f = sf_open(path, SFM_READ, &sfi);
        pthread_mutex_lock(&lock_);
        if (!f || sfi.channels < 1 || sfi.channels > 2) {
            snprintf(status_.error, sizeof(status_.error), "cannot play: %s",
                     f ? "unsupported channel count" : sf_strerror(NULL));
            pthread_mutex_unlock(&lock_);
            if (f) sf_close(f);
            return;
        }
        status_.error[0] = 0;
        status_.play_len = (float)sfi.frames / (float)(sfi.samplerate > 0 ? sfi.samplerate : 44100);
        pthread_mutex_unlock(&lock_);
        player_ = f;
        play_total_ = (uint32_t)sfi.channels;   // remembered channel count
        play_frames_out_.store(0);
        play_eof_.store(false);
        play_stop_.store(false);
    }

    if (player_) {
        SNDFILE* f = (SNDFILE*)player_;
        while (play_fifo_.space() >= 2048) {
            sf_count_t got;
            if (play_total_ == 2) {
                got = sf_readf_short(f, io_buf_, 2048);
            } else {   // mono file: read into the first half, then spread to stereo
                got = sf_readf_short(f, io_buf_, 2048);
                for (sf_count_t i = got - 1; i >= 0; --i) io_buf_[2 * i] = io_buf_[2 * i + 1] = io_buf_[i];
            }
            if (got > 0) play_fifo_.push(io_buf_, (unsigned)got);
            if (got < 2048) {
                play_eof_.store(true, std::memory_order_release);
                close_player();
                break;
            }
        }
        // start the audio side once there is something to play
        if (!play_active_.load(std::memory_order_acquire) && play_fifo_.available() > 0)
            play_active_.store(true, std::memory_order_release);
    }
}

void Capture::run() {
    while (!quit_.load(std::memory_order_acquire)) {
        pthread_mutex_lock(&lock_);
        const CaptureConfig cfg = cfg_;
        pthread_mutex_unlock(&lock_);
        const int32_t threshold = (int32_t)(32768.0f * powf(10.0f, cfg.threshold_db / 20.0f));

        // free space, a few times a minute
        const double now = now_seconds();
        if (now - last_space_check_ > 10.0) {
            last_space_check_ = now;
            struct statvfs sv;
            bool low = false, critical = false;
            if (statvfs(dir_, &sv) == 0) {
                const long long free_bytes = (long long)sv.f_bavail * (long long)sv.f_frsize;
                low = free_bytes < kLowFreeBytes;
                critical = free_bytes < kCriticalFreeBytes;
            }
            storage_critical_ = critical;
            pthread_mutex_lock(&lock_);
            status_.storage_low = low;
            pthread_mutex_unlock(&lock_);
        }

        // Examine new audio one chunk at a time so that starts and stops are
        // decided at the right moment even when we are catching up.
        const uint32_t w = history_.write_pos();
        if (!history_.still_valid(scan_pos_, kSafetyMargin)) scan_pos_ = w;   // hopelessly behind
        while (ahead(w, scan_pos_) > 0) {
            unsigned n = (unsigned)ahead(w, scan_pos_);
            if (n > kChunk) n = kChunk;
            history_.read(scan_pos_, io_buf_, n);
            int32_t peak = 0;
            for (unsigned i = 0; i < n * 2; ++i) {
                const int32_t v = io_buf_[i] < 0 ? -io_buf_[i] : io_buf_[i];
                if (v > peak) peak = v;
            }
            if (peak >= threshold) {
                if (!active_) { active_ = true; act_start_ = scan_pos_; }
                last_active_ = scan_pos_ + n;
            }
            scan_pos_ += n;
            step_capture(scan_pos_, cfg);
        }
        if (ahead(w, scan_pos_) == 0) step_capture(scan_pos_, cfg);   // manual start/stop while silent
        {
            int pending = 0;
            for (int k = 0; k < ntakes_; ++k) pending += takes_[k].finished ? 1 : 0;
            finished_pending_.store(pending, std::memory_order_release);
        }
        scanned_.store(scan_pos_, std::memory_order_release);

        // Write to the flash only when it cannot be heard: nothing has sounded
        // for a moment and nothing is being played back.  If memory runs
        // short, or the queue of takes is full, write regardless.
        const bool quiet = (!active_ || (uint32_t)ahead(scan_pos_, last_active_) > (uint32_t)(cfg.quiet_s * rate_)) &&
                           !play_active_.load(std::memory_order_acquire) && !player_;
        const bool pressed = (double)unsaved_frames_ * 4.0 > (double)cfg.max_memory_mb * 1048576.0 ||
                             ntakes_ >= kMaxTakes - 1 || urgent_.load(std::memory_order_relaxed);
        if (quiet || pressed) commit_step(kCommitFrames);
        {
            int pending = 0;
            for (int k = 0; k < ntakes_; ++k) pending += takes_[k].finished ? 1 : 0;
            finished_pending_.store(pending, std::memory_order_release);
        }

        pthread_mutex_lock(&lock_);
        status_.state = !recording_ ? CaptureStatus::kIdle
                      : (manual_ ? CaptureStatus::kRecordingManual : CaptureStatus::kRecordingAuto);
        status_.take_seconds = recording_ ? (float)ahead(scan_pos_, take_start_) / (float)rate_ : 0.0f;
        status_.unsaved_seconds = (float)unsaved_frames_ / (float)rate_;
        pthread_mutex_unlock(&lock_);

        step_playback();
        usleep(25000);
    }

    // Shutting down: finish the take with what has been played so far, then
    // put everything that is still in memory onto the flash.
    if (recording_) {
        const uint32_t w = history_.write_pos();
        const uint32_t tail = (uint32_t)(cfg_.tail_s * rate_);
        const bool trim = !manual_ && (uint32_t)ahead(w, last_active_) > tail;
        write_until(trim ? last_active_ + tail : w);
        close_take();
    }
    while (ntakes_ > 0) commit_step(kChunkFrames);
    finished_pending_.store(0);
    pthread_mutex_lock(&lock_);
    status_.unsaved_seconds = 0.0f;
    pthread_mutex_unlock(&lock_);
    close_player();
    play_stop_.store(true);
}

}  // namespace fr

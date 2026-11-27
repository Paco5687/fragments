// Lock-free audio buffers shared between the audio thread and the disk thread.
#ifndef FRAGMENTS_CAPTURE_RING_H
#define FRAGMENTS_CAPTURE_RING_H

#include <atomic>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

namespace fr {

// History ring: the audio thread writes every block it produces and never
// waits.  The reader copies any stretch of recent history by absolute frame
// position; that is what makes pre-roll possible.  Positions are 32-bit
// frame counters that wrap (27 hours at 44.1 kHz); only differences are used.
class HistoryRing {
public:
    HistoryRing() : buf_(NULL), frames_(0), mask_(0), ch_(0), wpos_(0) {}
    ~HistoryRing() { free(buf_); }
    bool init(unsigned frames_pow2, unsigned channels) {
        free(buf_);
        frames_ = frames_pow2;
        mask_ = frames_pow2 - 1;
        ch_ = channels;
        buf_ = (int16_t*)calloc((size_t)frames_ * ch_, sizeof(int16_t));
        // calloc'd memory arrives as shared zero pages: write one byte per page
        // now, so the audio thread never takes page faults filling the ring
        // (volatile: a memset after calloc may legally be optimised away)
        if (buf_) {
            volatile char* c = (volatile char*)buf_;
            const size_t bytes = (size_t)frames_ * ch_ * sizeof(int16_t);
            for (size_t i = 0; i < bytes; i += 4096) c[i] = 0;
        }
        wpos_.store(0);
        return buf_ != NULL;
    }
    unsigned capacity() const { return frames_; }
    unsigned channels() const { return ch_; }
    uint32_t write_pos() const { return wpos_.load(std::memory_order_acquire); }

    // audio thread
    void write(const int16_t* src, unsigned n) {
        const uint32_t w = wpos_.load(std::memory_order_relaxed);
        unsigned at = w & mask_;
        unsigned first = n < frames_ - at ? n : frames_ - at;
        memcpy(buf_ + (size_t)at * ch_, src, (size_t)first * ch_ * sizeof(int16_t));
        if (first < n)
            memcpy(buf_, src + (size_t)first * ch_, (size_t)(n - first) * ch_ * sizeof(int16_t));
        wpos_.store(w + n, std::memory_order_release);
    }

    // Self-test only: let `frames` pass without writing them, as if hours of
    // audio had gone by (exercises the 32-bit position arithmetic).
    void skip(uint32_t frames) { wpos_.store(wpos_.load(std::memory_order_relaxed) + frames, std::memory_order_release); }

    // reader: copy n frames starting at absolute position pos.  The caller
    // must keep pos within the last capacity() frames (see still_valid()).
    void read(uint32_t pos, int16_t* dst, unsigned n) const {
        unsigned at = pos & mask_;
        unsigned first = n < frames_ - at ? n : frames_ - at;
        memcpy(dst, buf_ + (size_t)at * ch_, (size_t)first * ch_ * sizeof(int16_t));
        if (first < n)
            memcpy(dst + (size_t)first * ch_, buf_, (size_t)(n - first) * ch_ * sizeof(int16_t));
    }
    // True if frames from pos onwards have not been overwritten (with a margin).
    bool still_valid(uint32_t pos, unsigned margin) const {
        return (uint32_t)(write_pos() - pos) + margin <= frames_;
    }

private:
    int16_t* buf_;
    unsigned frames_, mask_, ch_;
    std::atomic<uint32_t> wpos_;
};

// Playback FIFO: the disk thread pushes decoded file audio, the audio thread
// pops it.  Classic single-producer single-consumer queue.
class PlayFifo {
public:
    PlayFifo() : buf_(NULL), frames_(0), mask_(0), ch_(0), w_(0), r_(0) {}
    ~PlayFifo() { free(buf_); }
    bool init(unsigned frames_pow2, unsigned channels) {
        free(buf_);
        frames_ = frames_pow2;
        mask_ = frames_pow2 - 1;
        ch_ = channels;
        buf_ = (int16_t*)calloc((size_t)frames_ * ch_, sizeof(int16_t));
        w_.store(0);
        r_.store(0);
        return buf_ != NULL;
    }
    unsigned available() const { return w_.load(std::memory_order_acquire) - r_.load(std::memory_order_acquire); }
    unsigned space() const { return frames_ - available(); }
    // producer
    unsigned push(const int16_t* src, unsigned n) {
        const unsigned room = space();
        if (n > room) n = room;
        const uint32_t w = w_.load(std::memory_order_relaxed);
        for (unsigned i = 0; i < n; ++i)
            memcpy(buf_ + (size_t)((w + i) & mask_) * ch_, src + (size_t)i * ch_, ch_ * sizeof(int16_t));
        w_.store(w + n, std::memory_order_release);
        return n;
    }
    // consumer
    unsigned pop(int16_t* dst, unsigned n) {
        const unsigned have = available();
        if (n > have) n = have;
        const uint32_t r = r_.load(std::memory_order_relaxed);
        for (unsigned i = 0; i < n; ++i)
            memcpy(dst + (size_t)i * ch_, buf_ + (size_t)((r + i) & mask_) * ch_, ch_ * sizeof(int16_t));
        r_.store(r + n, std::memory_order_release);
        return n;
    }
    void flush_from_consumer() { r_.store(w_.load(std::memory_order_acquire), std::memory_order_release); }

private:
    int16_t* buf_;
    unsigned frames_, mask_, ch_;
    std::atomic<uint32_t> w_, r_;
};

}  // namespace fr

#endif

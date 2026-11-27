// Pauses the NAND health daemon only while the instrument is being played.
//
// ubihealthd reads one flash block every 42 seconds, and every read freezes
// the whole system for up to half a second -- an audible dropout.  But the
// daemon protects the MLC flash and the instrument now runs from boot for
// days, so it must not be paused for the whole session.  The root helper
// (fragments-vtrun -p ubihealthd) hands us a control pipe; we ask for a pause
// while sound is being made by someone who is actually playing, and release
// it after 20 seconds of quiet.
#ifndef FRAGMENTS_PLATFORM_FLASH_DAEMON_H
#define FRAGMENTS_PLATFORM_FLASH_DAEMON_H

namespace fr {

class FlashDaemonControl {
public:
    FlashDaemonControl();
    ~FlashDaemonControl();

    // True if the instrument was started through the helper with a control pipe.
    bool available() const { return fd_ >= 0; }
    // Call about once a second.  performing: sound is being made and someone
    // has touched the instrument recently.
    void update(double now, bool performing);
    // Let the daemon run again (also happens automatically when we exit).
    void release(double now);

    bool paused() const { return paused_; }
    unsigned pauses() const { return pauses_; }
    double paused_seconds(double now) const { return total_ + (paused_ ? now - since_ : 0.0); }

private:
    FlashDaemonControl(const FlashDaemonControl&);
    FlashDaemonControl& operator=(const FlashDaemonControl&);
    void send(char c);

    int fd_;
    bool paused_;
    double since_, quiet_since_, total_;
    unsigned pauses_;
};

}  // namespace fr

#endif

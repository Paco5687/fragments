#include "platform/flash_daemon.h"

#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fr {

namespace {
const double kQuietBeforeResume = 20.0;   // seconds of quiet before the daemon may run again
}

FlashDaemonControl::FlashDaemonControl()
    : fd_(-1), paused_(false), since_(0), quiet_since_(-1), total_(0), pauses_(0) {
    const char* env = getenv("FRAGMENTS_CONTROL_FD");
    if (!env || !*env) return;
    const int fd = atoi(env);
    struct stat st;
    if (fd <= 2 || fstat(fd, &st) != 0 || !S_ISFIFO(st.st_mode)) return;   // not what we expect
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);   // never block the UI on it
    fd_ = fd;
}

FlashDaemonControl::~FlashDaemonControl() {
    if (fd_ >= 0) close(fd_);   // the helper resumes the daemon when the pipe closes
}

void FlashDaemonControl::send(char c) {
    if (fd_ < 0) return;
    if (write(fd_, &c, 1) != 1) { /* the helper is gone; it resumed the daemon itself */ }
}

void FlashDaemonControl::update(double now, bool performing) {
    if (fd_ < 0) return;
    if (performing) {
        quiet_since_ = -1.0;
        if (!paused_) {
            send('P');
            paused_ = true;
            since_ = now;
            ++pauses_;
        }
        return;
    }
    if (quiet_since_ < 0.0) quiet_since_ = now;
    if (paused_ && now - quiet_since_ >= kQuietBeforeResume) release(now);
}

void FlashDaemonControl::release(double now) {
    if (!paused_) return;
    send('R');
    paused_ = false;
    total_ += now - since_;
}

}  // namespace fr

#include "platform/console.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/kd.h>
#include <linux/vt.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

namespace fr {

volatile sig_atomic_t g_quit_signal = 0;

// State needed by the async-signal-safe emergency path.
static int g_tty_fd = -1;
static int g_saved_kdmode = KD_TEXT;
static struct termios g_saved_termios;
static bool g_have_termios = false;

static bool is_vt(int fd) {
    int mode;
    return fd >= 0 && isatty(fd) && ioctl(fd, KDGETMODE, &mode) == 0;
}

Console::Console() : active_(false), fd_(-1), own_fd_(false) { tty_name_[0] = 0; }

Console::~Console() { restore(); }

bool Console::enter_graphics() {
    if (active_) return true;

    int fd = -1;
    bool own = false;
    if (is_vt(STDIN_FILENO)) {
        fd = STDIN_FILENO;
    } else {
        fd = open("/dev/tty", O_RDWR | O_CLOEXEC | O_NOCTTY);
        if (fd >= 0 && !is_vt(fd)) { close(fd); fd = -1; }
        own = fd >= 0;
    }
    if (fd < 0) return false;

    const char* name = ttyname(fd);
    snprintf(tty_name_, sizeof(tty_name_), "%s", name ? name : "vt");

    if (ioctl(fd, KDGETMODE, &g_saved_kdmode) < 0) g_saved_kdmode = KD_TEXT;
    // If a previous run died in graphics mode, do not "restore" to that.
    if (g_saved_kdmode != KD_TEXT) g_saved_kdmode = KD_TEXT;

    if (tcgetattr(fd, &g_saved_termios) == 0) {
        g_have_termios = true;
        struct termios t = g_saved_termios;
        t.c_lflag &= ~(ECHO | ICANON | ISIG);
        t.c_cc[VMIN] = 0;
        t.c_cc[VTIME] = 0;
        tcsetattr(fd, TCSANOW, &t);
    }

    fd_ = fd;
    own_fd_ = own;
    g_tty_fd = fd;
    if (ioctl(fd, KDSETMODE, KD_GRAPHICS) < 0) {
        // Not permitted (not our controlling tty): keep going in text mode.
        fprintf(stderr, "warning: cannot set KD_GRAPHICS on %s: %s\n", tty_name_, strerror(errno));
    }
    active_ = true;
    return true;
}

void Console::restore() {
    if (!active_) return;
    ioctl(fd_, KDSETMODE, g_saved_kdmode);
    if (g_have_termios) {
        tcflush(fd_, TCIFLUSH);  // drop anything typed while we were running
        tcsetattr(fd_, TCSANOW, &g_saved_termios);
    }
    g_tty_fd = -1;
    if (own_fd_) close(fd_);
    fd_ = -1;
    active_ = false;
}

static void on_quit_signal(int sig) { g_quit_signal = sig; }

static void on_fatal_signal(int sig) {
    // Async-signal-safe: ioctl, tcsetattr, signal and raise only.
    if (g_tty_fd >= 0) {
        ioctl(g_tty_fd, KDSETMODE, g_saved_kdmode);
        if (g_have_termios) tcsetattr(g_tty_fd, TCSANOW, &g_saved_termios);
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

void Console::install_signal_handlers() {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sigemptyset(&sa.sa_mask);
    sa.sa_handler = on_quit_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGQUIT, &sa, NULL);

    sa.sa_handler = on_fatal_signal;
    sa.sa_flags = SA_NODEFER;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGFPE, &sa, NULL);
    sigaction(SIGILL, &sa, NULL);
    sigaction(SIGABRT, &sa, NULL);

    signal(SIGPIPE, SIG_IGN);
}

int Console::force_text_mode() {
    int fd = STDIN_FILENO;
    bool own = false;
    if (!is_vt(fd)) {
        fd = open("/dev/tty", O_RDWR | O_CLOEXEC | O_NOCTTY);
        own = true;
        if (fd < 0 || !is_vt(fd)) {
            fprintf(stderr, "--restore-tty: not running on a virtual terminal\n");
            if (fd >= 0) close(fd);
            return 1;
        }
    }
    int rc = 0;
    if (ioctl(fd, KDSETMODE, KD_TEXT) < 0) {
        fprintf(stderr, "--restore-tty: KDSETMODE failed: %s\n", strerror(errno));
        rc = 1;
    }
    struct termios t;
    if (tcgetattr(fd, &t) == 0) {
        t.c_lflag |= ECHO | ICANON | ISIG | ECHOE | ECHOK;
        t.c_iflag |= ICRNL;
        t.c_oflag |= OPOST | ONLCR;
        tcsetattr(fd, TCSANOW, &t);
    }
    if (own) close(fd);
    return rc;
}

}  // namespace fr

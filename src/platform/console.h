// Virtual-terminal handling: put the console into graphics mode while the
// instrument owns the screen, and always put it back.
#ifndef FRAGMENTS_PLATFORM_CONSOLE_H
#define FRAGMENTS_PLATFORM_CONSOLE_H

#include <signal.h>

namespace fr {

// Set by SIGINT/SIGTERM/SIGHUP/SIGQUIT; the main loop polls it and exits cleanly.
extern volatile sig_atomic_t g_quit_signal;

class Console {
public:
    Console();
    ~Console();

    // Finds a VT we control (stdin, or the controlling tty), saves its state,
    // disables echo and switches it to KD_GRAPHICS so fbcon stops drawing and
    // blanking.  Returns false when no VT is available (e.g. started from SSH);
    // that is not fatal, the caller just has no console to manage.
    bool enter_graphics();
    // Restores everything enter_graphics() changed.  Safe to call repeatedly.
    void restore();
    bool active() const { return active_; }
    const char* tty_name() const { return tty_name_; }

    // Installs handlers: termination signals request a clean exit; fatal
    // signals (SEGV, BUS, FPE, ILL, ABRT) restore the console and then die normally.
    void install_signal_handlers();

    // "fragments-proto --restore-tty": force a VT back into text mode after an
    // unclean death (SIGKILL, power glitch while switching...).
    static int force_text_mode();

private:
    Console(const Console&);
    Console& operator=(const Console&);

    bool active_;
    int fd_;
    bool own_fd_;
    char tty_name_[32];
};

}  // namespace fr

#endif

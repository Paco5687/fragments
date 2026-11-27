/* fragments-vtrun: run a command on its own virtual terminal, then come back.
 *
 * The PocketCHIP image has no kbd package (no chvt/openvt) and its keyboard
 * cannot produce the Ctrl+Alt+Fn VT-switch chords, so this is the only way to
 * get from the X desktop (or an SSH session) to a text console and back
 * during development.
 *
 *   sudo fragments-vtrun [-c VT] [-u USER] [-p NAME] -- command [args...]
 *
 * -p NAME lets the command pause every process called NAME (SIGSTOP) and
 * resume it (SIGCONT) while it runs.  The command gets the write end of a
 * control pipe as file descriptor 9 (environment: FRAGMENTS_CONTROL_FD=9) and
 * writes 'P' to pause or 'R' to resume.  Nothing is paused until it asks.
 * FRAGMENTS uses this for ubihealthd, the NAND health daemon, whose block
 * reads freeze the whole system for up to half a second every 42 seconds
 * (docs/HARDWARE.md): it pauses the daemon only while sound is being made, so
 * that the flash still gets its health reads whenever the instrument is quiet
 * -- which matters now that the instrument runs from boot, for days.  The
 * daemon must always come back, so resuming does not depend on this process
 * surviving: a small guardian process waits on a pipe and sends SIGCONT as
 * soon as this one is gone, however it died.
 *
 * Because the appliance installs this program root-owned with a password-less
 * sudo rule, it is deliberately narrow:
 *   - the command always runs as the user who called sudo, never as root or
 *     as anybody else;
 *   - only the processes named in kPausable may be paused;
 *   - "--activate VT" (switch the display to a VT) and "--check" (do nothing,
 *     succeed) are the only other things it does.
 *
 * Needs root to open and activate the VT.  The command itself runs as USER
 * (default: $SUDO_USER) with the VT as its controlling terminal, so the
 * instrument never runs as root.  The root parent only waits, then forces the
 * VT back to text mode and re-activates the VT that was showing before --
 * even if the command crashed or was killed.
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <poll.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <linux/kd.h>
#include <linux/vt.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static pid_t g_child = -1;

static void forward_signal(int sig) {
    if (g_child > 0) kill(g_child, sig);
}

static const char* pausable_exe(const char* name);
static int is_target(pid_t pid, const char* exe);

#define MAX_PAUSED 8
static pid_t g_paused[MAX_PAUSED];
static int g_npaused = 0;
static int g_guard_fd = -1;   /* kept open for as long as we live */

/* PIDs of every process whose command name is exactly `name`. */
static int find_pids(const char* name, pid_t* out, int max) {
    int n = 0;
    DIR* d = opendir("/proc");
    if (!d) return 0;
    struct dirent* de;
    while ((de = readdir(d)) != NULL && n < max) {
        if (!isdigit((unsigned char)de->d_name[0])) continue;
        char path[64], comm[64];
        snprintf(path, sizeof(path), "/proc/%s/comm", de->d_name);
        FILE* f = fopen(path, "r");
        if (!f) continue;
        if (fgets(comm, sizeof(comm), f)) {
            comm[strcspn(comm, "\n")] = 0;
            const pid_t pid = (pid_t)atoi(de->d_name);
            const char* exe = pausable_exe(name);
            if (!strcmp(comm, name) && exe && is_target(pid, exe)) out[n++] = pid;
        }
        fclose(f);
    }
    closedir(d);
    return n;
}

static const char* g_pause_exe = NULL;

static void resume_paused(void) {
    /* SIGCONT to anything else is harmless, but check anyway */
    for (int k = 0; k < g_npaused; ++k)
        if (!g_pause_exe || is_target(g_paused[k], g_pause_exe)) kill(g_paused[k], SIGCONT);
}

/* The command's requests, through the control pipe. */
static int g_is_paused = 0;
static unsigned g_pause_requests = 0;

static void set_paused(int on) {
    if (on == g_is_paused) return;
    for (int k = 0; k < g_npaused; ++k)
        if (is_target(g_paused[k], g_pause_exe)) kill(g_paused[k], on ? SIGSTOP : SIGCONT);
    g_is_paused = on;
    if (on) ++g_pause_requests;
}

/* The fixed descriptor the command receives the control pipe on. */
#define CONTROL_FD 9

/* Fork the guardian.  It holds the read end of a pipe whose only write end is
 * ours; when we exit -- cleanly, by a crash or by SIGKILL -- its read returns
 * and it resumes the paused processes.  SIGCONT to a process that is not
 * stopped does nothing, so a duplicate is harmless. */
static void start_guardian(void) {
    int p[2];
    if (pipe2(p, O_CLOEXEC) < 0) return;
    pid_t g = fork();
    if (g < 0) { close(p[0]); close(p[1]); return; }
    if (g == 0) {
        setsid();
        signal(SIGHUP, SIG_IGN);
        signal(SIGINT, SIG_IGN);
        signal(SIGTERM, SIG_IGN);
        signal(SIGPIPE, SIG_IGN);
        close(p[1]);
        /* do not keep the caller's terminal or SSH session alive */
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) { dup2(devnull, 0); dup2(devnull, 1); dup2(devnull, 2); if (devnull > 2) close(devnull); }
        char c;
        for (;;) {
            ssize_t r = read(p[0], &c, 1);
            if (r == 0) break;                       /* writer gone */
            if (r < 0 && errno != EINTR) break;
        }
        resume_paused();
        _exit(0);
    }
    close(p[0]);
    g_guard_fd = p[1];
}

/* The only processes -p may pause: the name, and the program it must be. */
static const char* const kPausable[][2] = {{"ubihealthd", "/usr/sbin/ubihealthd"}, {NULL, NULL}};

static const char* pausable_exe(const char* name) {
    for (int k = 0; kPausable[k][0]; ++k)
        if (!strcmp(kPausable[k][0], name)) return kPausable[k][1];
    return NULL;
}

static int pausable(const char* name) { return pausable_exe(name) != NULL; }

/* True if pid is still the expected program, run by root.  Checked before
 * every signal: a process name can be set by anyone, and a PID can be
 * reused once the original process has gone. */
static int is_target(pid_t pid, const char* exe) {
    char path[64], link[256];
    struct stat st;
    snprintf(path, sizeof(path), "/proc/%d", (int)pid);
    if (stat(path, &st) != 0 || st.st_uid != 0) return 0;
    snprintf(path, sizeof(path), "/proc/%d/exe", (int)pid);
    const ssize_t n = readlink(path, link, sizeof(link) - 1);
    if (n <= 0) return 0;
    link[n] = 0;
    return strcmp(link, exe) == 0;
}

static void usage(void) {
    fprintf(stderr,
            "usage: sudo fragments-vtrun [-c VT] [-u USER] [-p NAME] -- command [args...]\n"
            "       sudo fragments-vtrun --activate VT\n"
            "       sudo fragments-vtrun --check\n");
    exit(2);
}

/* Switch the display to virtual terminal vt and wait (at most two seconds)
 * until it is showing.  VT_WAITACTIVE could wait forever if the switch is
 * refused, so poll instead.  Returns 0 when vt is active. */
static int switch_vt(int con, int vt) {
    if (ioctl(con, VT_ACTIVATE, vt) < 0) return -1;
    for (int i = 0; i < 40; ++i) {
        struct vt_stat st;
        if (ioctl(con, VT_GETSTATE, &st) == 0 && st.v_active == vt) return 0;
        usleep(50000);
    }
    return -1;
}

/* Switch the display to an existing virtual terminal. */
static int activate_vt(int vt) {
    int con = open("/dev/tty0", O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (con < 0) { perror("fragments-vtrun: /dev/tty0"); return 1; }
    const int rc = switch_vt(con, vt) == 0 ? 0 : 1;
    close(con);
    if (rc) fprintf(stderr, "fragments-vtrun: VT %d did not become active\n", vt);
    return rc;
}

int main(int argc, char** argv) {
    int vt = 8;
    const char* user = getenv("SUDO_USER");
    const char* pause_name = NULL;
    int i = 1;

    if (argc >= 2 && (!strcmp(argv[1], "--check") || !strcmp(argv[1], "--activate"))) {
        if (geteuid() != 0) {
            fprintf(stderr, "fragments-vtrun: must be run with sudo\n");
            return 2;
        }
        if (!strcmp(argv[1], "--check")) return 0;
        const int target = argc >= 3 ? atoi(argv[2]) : 0;
        if (target < 1 || target > 12) usage();
        return activate_vt(target);
    }

    for (; i < argc; ++i) {
        if (!strcmp(argv[i], "-c") && i + 1 < argc) vt = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-u") && i + 1 < argc) user = argv[++i];
        else if (!strcmp(argv[i], "-p") && i + 1 < argc) pause_name = argv[++i];
        else if (!strcmp(argv[i], "--")) { ++i; break; }
        else if (argv[i][0] == '-') usage();
        else break;
    }
    if (i >= argc || vt < 1 || vt > 12) usage();
    if (pause_name && !pausable(pause_name)) {
        fprintf(stderr, "fragments-vtrun: refusing to pause '%s'\n", pause_name);
        return 2;
    }

    /* Writing to a terminal or SSH session that has gone away must never kill
     * us before the display is put back. */
    signal(SIGPIPE, SIG_IGN);

    if (geteuid() != 0) {
        fprintf(stderr, "fragments-vtrun: must be run with sudo (needed to switch virtual terminals)\n");
        return 2;
    }
    /* Called through sudo, the command may only run as the caller. */
    const char* sudo_user = getenv("SUDO_USER");
    if (sudo_user && *sudo_user && user && strcmp(user, sudo_user) != 0) {
        fprintf(stderr, "fragments-vtrun: the command can only run as %s\n", sudo_user);
        return 2;
    }
    if (!user || !*user) {
        fprintf(stderr, "fragments-vtrun: no target user (use -u USER or run via sudo)\n");
        return 2;
    }
    struct passwd* pw = getpwnam(user);
    if (!pw) {
        fprintf(stderr, "fragments-vtrun: unknown user %s\n", user);
        return 2;
    }
    if (pw->pw_uid == 0) {
        fprintf(stderr, "fragments-vtrun: refusing to run the command as root\n");
        return 2;
    }

    /* Set up the pause before any other descriptor is open, so the guardian
     * inherits nothing that would keep the terminal busy. */
    if (pause_name) {
        g_pause_exe = pausable_exe(pause_name);
        g_npaused = find_pids(pause_name, g_paused, MAX_PAUSED);
        if (g_npaused == 0)
            fprintf(stderr, "fragments-vtrun: no process named %s to pause (continuing)\n", pause_name);
        else
            start_guardian();
        if (g_npaused > 0 && g_guard_fd < 0) {
            fprintf(stderr, "fragments-vtrun: cannot guarantee %s would be resumed; not pausing it\n", pause_name);
            g_npaused = 0;
        }
    }
    /* The control pipe through which the command asks for pause and resume. */
    int ctl_read = -1, ctl_write = -1;
    if (g_npaused > 0) {
        int ctl[2];
        if (pipe2(ctl, O_CLOEXEC) == 0) {
            ctl_read = ctl[0];
            ctl_write = ctl[1];
        } else {
            fprintf(stderr, "fragments-vtrun: no control pipe; %s will not be paused\n", pause_name);
            g_npaused = 0;
        }
    }

    int con = open("/dev/tty0", O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (con < 0) { perror("fragments-vtrun: /dev/tty0"); return 1; }
    struct vt_stat st;
    if (ioctl(con, VT_GETSTATE, &st) < 0) { perror("fragments-vtrun: VT_GETSTATE"); return 1; }
    int orig_vt = st.v_active;
    if (orig_vt == vt) {
        fprintf(stderr, "fragments-vtrun: VT %d is already the active terminal\n", vt);
        return 1;
    }
    if (st.v_state & (1 << vt)) {
        fprintf(stderr, "fragments-vtrun: VT %d is in use; pick another with -c\n", vt);
        return 1;
    }

    char ttypath[32];
    snprintf(ttypath, sizeof(ttypath), "/dev/tty%d", vt);
    int tty = open(ttypath, O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (tty < 0) { perror(ttypath); return 1; }
    struct stat tty_st;
    int have_st = fstat(tty, &tty_st) == 0;

    if (switch_vt(con, vt) != 0) {
        perror("fragments-vtrun: cannot activate VT");
        return 1;
    }

    g_child = fork();
    if (g_child < 0) { perror("fragments-vtrun: fork"); }
    if (g_child == 0) {
        /* Child: new session with the VT as controlling terminal, then drop root. */
        setsid();
        int fd = open(ttypath, O_RDWR);
        if (fd < 0) { perror(ttypath); _exit(126); }
        ioctl(fd, TIOCSCTTY, 1);
        if (fchown(fd, pw->pw_uid, (gid_t)-1) < 0) perror("fragments-vtrun: chown tty");
        dup2(fd, 0); dup2(fd, 1); dup2(fd, 2);
        if (fd > 2) close(fd);
        if (initgroups(pw->pw_name, pw->pw_gid) < 0 || setgid(pw->pw_gid) < 0 ||
            setuid(pw->pw_uid) < 0) {
            perror("fragments-vtrun: cannot drop privileges");
            _exit(126);
        }
        if (setuid(0) == 0) { fprintf(stderr, "fragments-vtrun: privileges not dropped\n"); _exit(126); }
        setenv("HOME", pw->pw_dir, 1);
        setenv("USER", pw->pw_name, 1);
        setenv("LOGNAME", pw->pw_name, 1);
        setenv("TERM", "linux", 1);
        unsetenv("DISPLAY");
        unsetenv("XAUTHORITY");
        if (chdir(pw->pw_dir) < 0) { /* not fatal */ }
        unsetenv("FRAGMENTS_CONTROL_FD");
        if (ctl_write >= 0) {
            /* hand the write end over on a fixed descriptor that survives exec */
            if (ctl_write == CONTROL_FD) fcntl(CONTROL_FD, F_SETFD, 0);
            else if (dup2(ctl_write, CONTROL_FD) < 0) ctl_write = -1;
            if (ctl_write >= 0) setenv("FRAGMENTS_CONTROL_FD", "9", 1);
        }
        execvp(argv[i], &argv[i]);
        perror(argv[i]);
        _exit(127);
    }

    int status = 0;
    if (ctl_write >= 0) close(ctl_write);
    if (g_child > 0) {
        signal(SIGINT, forward_signal);
        signal(SIGTERM, forward_signal);
        signal(SIGHUP, forward_signal);
        for (;;) {
            /* With a control pipe: wait for requests and for the end of the
             * command at the same time.  Without one: just wait. */
            const pid_t r = waitpid(g_child, &status, ctl_read >= 0 ? WNOHANG : 0);
            if (r == g_child) break;
            if (r < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (ctl_read < 0) continue;
            struct pollfd pfd;
            pfd.fd = ctl_read;
            pfd.events = POLLIN;
            pfd.revents = 0;
            if (poll(&pfd, 1, 1000) <= 0) continue;
            char buf[64];
            const ssize_t n = read(ctl_read, buf, sizeof(buf));
            if (n > 0) {
                for (ssize_t k = 0; k < n; ++k) {
                    if (buf[k] == 'P') set_paused(1);
                    else if (buf[k] == 'R') set_paused(0);
                }
            } else if (n == 0 || (errno != EINTR && errno != EAGAIN)) {
                /* the command closed its end: nothing more will be asked */
                close(ctl_read);
                ctl_read = -1;
                set_paused(0);
            }
        }
    }
    if (ctl_read >= 0) close(ctl_read);

    /* Always put things back, whatever happened to the child: the daemon and
     * the display first, any message afterwards. */
    resume_paused();
    g_is_paused = 0;
    ioctl(tty, KDSETMODE, KD_TEXT);
    if (have_st) {
        if (fchown(tty, tty_st.st_uid, tty_st.st_gid) < 0) { /* best effort */ }
    }
    switch_vt(con, orig_vt);
    close(tty);
    ioctl(con, VT_DISALLOCATE, vt);
    close(con);
    if (g_pause_requests > 0)
        fprintf(stderr, "fragments-vtrun: %s was paused %u time%s while sound played; it is running again\n",
                pause_name, g_pause_requests, g_pause_requests == 1 ? "" : "s");

    if (g_child < 0) return 1;
    if (WIFSIGNALED(status)) {
        fprintf(stderr, "fragments-vtrun: command killed by signal %d\n", WTERMSIG(status));
        return 128 + WTERMSIG(status);
    }
    return WEXITSTATUS(status);
}

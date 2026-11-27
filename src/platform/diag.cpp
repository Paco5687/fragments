#include "platform/diag.h"

#include <ctype.h>
#include <dirent.h>
#include <string.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>

#include "core/util.h"

#ifndef FRAGMENTS_VERSION
#define FRAGMENTS_VERSION "dev"
#endif

namespace fr {

static long mem_available_kb() {
    FILE* f = fopen("/proc/meminfo", "r");
    if (!f) return -1;
    char line[128];
    long avail = -1, free_kb = -1;
    while (fgets(line, sizeof(line), f)) {
        sscanf(line, "MemAvailable: %ld", &avail);
        sscanf(line, "MemFree: %ld", &free_kb);
    }
    fclose(f);
    return avail >= 0 ? avail : free_kb;
}

void diag_system(FILE* f, const char* program) {
    struct utsname u;
    fprintf(f, "version       : %s %s\n", program, FRAGMENTS_VERSION);
    if (uname(&u) == 0) fprintf(f, "system        : %s %s %s\n", u.sysname, u.release, u.machine);
    fprintf(f, "memory        : %ld kB available\n", mem_available_kb());
    struct statvfs sv;
    if (statvfs(home_dir(), &sv) == 0)
        fprintf(f, "storage       : %.0f MB free in %s\n",
                (double)sv.f_bavail * (double)sv.f_frsize / 1048576.0, home_dir());
}

void diag_fb(FILE* f, const FbInfo& fi) {
    fprintf(f, "framebuffer   : id='%s' visible %dx%d virtual %dx%d offset %d,%d\n", fi.id, fi.xres,
            fi.yres, fi.xres_virtual, fi.yres_virtual, fi.xoffset, fi.yoffset);
    fprintf(f, "                %d bpp, stride %d bytes, memory %u bytes\n", fi.bpp, fi.line_length,
            fi.smem_len);
    fprintf(f, "                R %d@%d  G %d@%d  B %d@%d  A %d@%d  -> %s\n", fi.r_len, fi.r_off,
            fi.g_len, fi.g_off, fi.b_len, fi.b_off, fi.a_len, fi.a_off,
            fi.fast_path ? "XRGB8888 fast path" : "per-pixel conversion");
}

void diag_input(FILE* f, const Input& in, const char* calibration_source) {
    if (in.device_count() == 0)
        fprintf(f, "input         : no usable devices (is the user in the 'input' group?)\n");
    for (int i = 0; i < in.device_count(); ++i) {
        const InputDeviceInfo& d = in.device(i);
        fprintf(f, "input         : %s '%s' %s%s%s\n", d.path, d.name, d.is_touch ? "[touch]" : "",
                d.is_keyboard ? "[keyboard]" : "", d.grabbed ? " grabbed" : "");
        if (d.is_touch)
            fprintf(f, "                raw range X %d..%d  Y %d..%d\n", d.abs_x_min, d.abs_x_max,
                    d.abs_y_min, d.abs_y_max);
    }
    const TouchCalibration& c = in.calibration();
    fprintf(f, "calibration   : x %d->%d  y %d->%d%s  [%s]\n", c.x0, c.x1, c.y0, c.y1,
            c.swap_xy ? "  (axes swapped)" : "", calibration_source);
}

void diag_audio(FILE* f, const AudioStats& a) {
    fprintf(f, "audio         : %s  %u Hz  %u ch  S16_LE  period %u x %u = %u frames (%.1f ms)\n",
            a.device, a.rate, a.channels, a.period, a.period ? a.buffer / a.period : 0, a.buffer,
            a.latency_ms);
    fprintf(f, "                scheduling: %s\n",
            a.realtime ? "SCHED_FIFO" : "normal priority (no rtprio rlimit)");
}

void diag_audio_run(FILE* f, const AudioStats& a) {
    fprintf(f, "audio run     : %.1f s played, underruns %u, write errors %u\n",
            a.rate ? (double)a.frames / a.rate : 0.0, a.xruns, a.errors);
    if (a.xruns) {
        fprintf(f, "                underruns at t =");
        for (unsigned i = 0; i < a.xruns && i < (unsigned)AudioStats::kMaxXrunTimes; ++i)
            fprintf(f, " %.2f", a.xrun_times[i]);
        fprintf(f, " s%s\n", a.xruns > (unsigned)AudioStats::kMaxXrunTimes ? " ..." : "");
    }
    fprintf(f, "                render time avg %.1f%%  worst %.1f%% of one block (wall clock)\n",
            a.load_avg * 100.0f, a.load_peak * 100.0f);
}

char process_state(const char* name) {
    DIR* d = opendir("/proc");
    if (!d) return 0;
    char result = 0;
    struct dirent* de;
    while ((de = readdir(d)) != NULL && !result) {
        if (!isdigit((unsigned char)de->d_name[0])) continue;
        char path[64], line[256];
        snprintf(path, sizeof(path), "/proc/%s/stat", de->d_name);
        FILE* f = fopen(path, "r");
        if (!f) continue;
        // format: pid (comm) state ...
        if (fgets(line, sizeof(line), f)) {
            char* open_paren = strchr(line, '(');
            char* close_paren = strrchr(line, ')');
            if (open_paren && close_paren && close_paren > open_paren) {
                *close_paren = 0;
                if (!strcmp(open_paren + 1, name) && close_paren[1] == ' ') result = close_paren[2];
            }
        }
        fclose(f);
    }
    closedir(d);
    return result;
}

}  // namespace fr

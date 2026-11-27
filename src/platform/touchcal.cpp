#include "platform/touchcal.h"

#include <errno.h>
#include <math.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fr {

static const char* home() {
    const char* h = getenv("HOME");
    if (h && *h) return h;
    struct passwd* pw = getpwuid(getuid());
    return pw ? pw->pw_dir : "/tmp";
}

void touch_calibration_path(char* buf, size_t len) {
    snprintf(buf, len, "%s/.config/fragments/touch.cal", home());
}

bool load_touch_calibration(const char* path, TouchCalibration* out) {
    FILE* f = fopen(path, "r");
    if (!f) return false;
    int version = 0, x0 = 0, x1 = 0, y0 = 0, y1 = 0, swap = 0;
    unsigned seen = 0;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        int v;
        if (sscanf(line, "version %d", &v) == 1) { version = v; seen |= 1; }
        else if (sscanf(line, "x0 %d", &v) == 1) { x0 = v; seen |= 2; }
        else if (sscanf(line, "x1 %d", &v) == 1) { x1 = v; seen |= 4; }
        else if (sscanf(line, "y0 %d", &v) == 1) { y0 = v; seen |= 8; }
        else if (sscanf(line, "y1 %d", &v) == 1) { y1 = v; seen |= 16; }
        else if (sscanf(line, "swap_xy %d", &v) == 1) { swap = v; }
    }
    fclose(f);
    // Reject incomplete, unknown-version or degenerate files rather than
    // letting a bad calibration make the screen unusable.
    if (seen != 31 || version != 1 || x0 == x1 || y0 == y1) return false;
    out->x0 = x0; out->x1 = x1; out->y0 = y0; out->y1 = y1;
    out->swap_xy = swap != 0;
    return true;
}

bool save_touch_calibration(const char* path, const TouchCalibration& cal) {
    // make sure the directory exists
    char dir[256];
    snprintf(dir, sizeof(dir), "%s", path);
    char* slash = strrchr(dir, '/');
    if (slash) {
        *slash = 0;
        for (char* p = dir + 1; *p; ++p)
            if (*p == '/') { *p = 0; mkdir(dir, 0755); *p = '/'; }
        mkdir(dir, 0755);
    }

    char tmp[280];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE* f = fopen(tmp, "w");
    if (!f) return false;
    fprintf(f, "# FRAGMENTS touch calibration: raw touchscreen value at each screen edge\n");
    fprintf(f, "version 1\nx0 %d\nx1 %d\ny0 %d\ny1 %d\nswap_xy %d\n", cal.x0, cal.x1, cal.y0, cal.y1,
            cal.swap_xy ? 1 : 0);
    bool ok = fflush(f) == 0 && fsync(fileno(f)) == 0;
    ok = fclose(f) == 0 && ok;
    if (ok) ok = rename(tmp, path) == 0;
    if (!ok) unlink(tmp);
    return ok;
}

static bool fit_axis(const int* raw, const int* px, int n, int size, int* r0, int* r1, double* a_out,
                     double* b_out) {
    double mr = 0, mp = 0;
    for (int i = 0; i < n; ++i) { mr += raw[i]; mp += px[i]; }
    mr /= n; mp /= n;
    double var = 0, cov = 0;
    for (int i = 0; i < n; ++i) {
        var += (raw[i] - mr) * (raw[i] - mr);
        cov += (raw[i] - mr) * (px[i] - mp);
    }
    if (var < 1.0) return false;
    const double a = cov / var;
    if (fabs(a) < 1e-4) return false;
    const double b = mp - a * mr;
    *r0 = (int)lrint(-b / a);
    *r1 = (int)lrint(((double)(size - 1) - b) / a);
    *a_out = a;
    *b_out = b;
    return *r0 != *r1;
}

bool fit_touch_calibration(const int* raw_x, const int* raw_y, const int* px, const int* py, int n,
                           int screen_w, int screen_h, TouchCalibration* out, float* max_err_px) {
    if (n < 2) return false;
    double ax, bx, ay, by;
    TouchCalibration c;
    c.swap_xy = false;
    if (!fit_axis(raw_x, px, n, screen_w, &c.x0, &c.x1, &ax, &bx)) return false;
    if (!fit_axis(raw_y, py, n, screen_h, &c.y0, &c.y1, &ay, &by)) return false;
    double worst = 0;
    for (int i = 0; i < n; ++i) {
        const double ex = ax * raw_x[i] + bx - px[i];
        const double ey = ay * raw_y[i] + by - py[i];
        const double e = sqrt(ex * ex + ey * ey);
        if (e > worst) worst = e;
    }
    *out = c;
    if (max_err_px) *max_err_px = (float)worst;
    return true;
}

}  // namespace fr

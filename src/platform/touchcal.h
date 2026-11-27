// Touch calibration: least-squares fit from tapped targets, and a small
// versioned config file written atomically.
#ifndef FRAGMENTS_PLATFORM_TOUCHCAL_H
#define FRAGMENTS_PLATFORM_TOUCHCAL_H

#include <stddef.h>

#include "platform/input.h"

namespace fr {

// ~/.config/fragments/touch.cal
void touch_calibration_path(char* buf, size_t len);

bool load_touch_calibration(const char* path, TouchCalibration* out);
// Writes path.tmp, fsyncs, then renames over path: a power cut leaves either
// the old file or the new one, never a partial one.
bool save_touch_calibration(const char* path, const TouchCalibration& cal);

// Fit each axis independently: pixel = a * raw + b over n points (n >= 2).
// Returns false if the points are degenerate.  max_err_px receives the worst
// distance between a target and where the fitted calibration puts its tap.
bool fit_touch_calibration(const int* raw_x, const int* raw_y, const int* px, const int* py, int n,
                           int screen_w, int screen_h, TouchCalibration* out, float* max_err_px);

}  // namespace fr

#endif

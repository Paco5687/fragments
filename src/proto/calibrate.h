// Five-target touchscreen calibration screen.
#ifndef FRAGMENTS_PROTO_CALIBRATE_H
#define FRAGMENTS_PROTO_CALIBRATE_H

#include "platform/fb.h"
#include "platform/input.h"

namespace fr {

enum CalResult { kCalOk, kCalCancelled, kCalRejected };

struct CalPoints {
    enum { kCount = 5 };
    int n;                          // targets completed
    int px[kCount], py[kCount];     // target position on screen
    int rx[kCount], ry[kCount];     // median raw reading for the tap
    float max_err_px;               // fit residual (valid when n == kCount)
};

// Shows one target at a time; the user presses it and lifts.  ESC, a
// termination signal or 60 s without a touch cancels.  A fit whose residual
// is implausibly large is rejected.  *out is written only for kCalOk.
CalResult run_calibration(Framebuffer& fb, Input& input, TouchCalibration* out, CalPoints* points);

}  // namespace fr

#endif

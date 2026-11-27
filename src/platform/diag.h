// Human-readable hardware / configuration reports shared by --diagnostics and
// the per-run log.
#ifndef FRAGMENTS_PLATFORM_DIAG_H
#define FRAGMENTS_PLATFORM_DIAG_H

#include <stdio.h>

#include "platform/audio.h"
#include "platform/fb.h"
#include "platform/input.h"

namespace fr {

void diag_system(FILE* f, const char* program);
void diag_fb(FILE* f, const FbInfo& fi);
void diag_input(FILE* f, const Input& in, const char* calibration_source);
void diag_audio(FILE* f, const AudioStats& a);
void diag_audio_run(FILE* f, const AudioStats& a);

// State of a process found by command name: 'T' = stopped (paused), 'S' or
// 'R' = running normally, 0 = no such process.
char process_state(const char* name);

}  // namespace fr

#endif

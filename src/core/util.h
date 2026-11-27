// Small shared helpers.
#ifndef FRAGMENTS_CORE_UTIL_H
#define FRAGMENTS_CORE_UTIL_H

#include <stddef.h>

namespace fr {

double now_seconds();                 // CLOCK_MONOTONIC
const char* home_dir();
void make_dirs(const char* path);     // mkdir -p
// Write a whole file atomically: temp file in the same directory, fsync,
// rename.  A power cut leaves the old file or the new one, never a mixture.
bool write_file_atomic(const char* path, const char* data, size_t len);
// Read a whole (small) text file into buf, NUL-terminated.  Returns length or -1.
long read_file(const char* path, char* buf, size_t buflen);
bool file_exists(const char* path);
// Flush a directory's own entries (new files, renames) to storage now.
void sync_dir(const char* dir);

template <typename T> inline T clampv(T v, T lo, T hi) { return v < lo ? lo : (v > hi ? hi : v); }

}  // namespace fr

#endif

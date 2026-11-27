// The recordings folder: listing, metadata, favourites, renaming, deleting.
//
// Each take is two files with the same base name:
//   20261125-184502.wav           16-bit stereo audio
//   20261125-184502.meta          what was being played, as "key value" text
// Renaming appends a title to the base name (20261125-184502_dark-pad), so
// files stay unique and sort by time everywhere, including in a DAW.
#ifndef FRAGMENTS_CAPTURE_LIBRARY_H
#define FRAGMENTS_CAPTURE_LIBRARY_H

#include <stddef.h>

namespace fr {

struct RecordingMeta {
    char title[40];
    char created[24];        // "2026-11-25 18:45:02"
    char source[8];          // "auto" or "manual"
    float duration;          // seconds
    int rate, channels;
    bool favorite;
    char mode[12], engine[12], key[4], scale[24], pitch_mode[12];
    int octave, span, tempo, preset;   // preset: 1..24, 0 = none
    char seed[12];           // generator seed, "-" when not generated
};

void meta_defaults(RecordingMeta* m);
// settings_text may be NULL.  Written atomically.
bool meta_write(const char* path, const RecordingMeta& m, const char* settings_text);
bool meta_read(const char* path, RecordingMeta* m, char* settings_text, size_t settings_len);

struct Recording {
    char base[96];           // file name without extension
    RecordingMeta meta;
    long bytes;              // size of the .wav
    bool has_meta;
};

class Library {
public:
    enum { kMax = 512 };
    Library();
    ~Library();

    void set_dir(const char* dir);
    const char* dir() const { return dir_; }
    // Re-read the folder; newest first.  Returns the number of recordings.
    int scan();
    int count() const { return count_; }
    const Recording& get(int i) const { return items_[i]; }
    int find(const char* base) const;      // -1 if absent
    long long total_bytes() const;
    void wav_path(int i, char* buf, size_t len) const;

    bool set_favorite(int i, bool on);
    // Title is reduced to a-z 0-9 - _ ; an empty title removes it.
    bool rename(int i, const char* title);
    bool remove(int i);

    static void sanitize_title(const char* in, char* out, size_t len);

private:
    Library(const Library&);
    Library& operator=(const Library&);
    void path(const char* base, const char* ext, char* buf, size_t len) const;

    char dir_[200];
    Recording* items_;
    int count_;
};

}  // namespace fr

#endif

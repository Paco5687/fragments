#include "capture/library.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "core/util.h"

namespace fr {

static const char kSettingsMarker[] = "--- settings ---";

void meta_defaults(RecordingMeta* m) {
    memset(m, 0, sizeof(*m));
    snprintf(m->source, sizeof(m->source), "auto");
    m->rate = 44100;
    m->channels = 2;
}

bool meta_write(const char* path, const RecordingMeta& m, const char* settings_text) {
    char buf[4608];
    int n = snprintf(buf, sizeof(buf),
                     "# FRAGMENTS recording\nversion 1\ntitle %s\ncreated %s\nsource %s\n"
                     "duration %.2f\nrate %d\nchannels %d\nfavorite %d\n"
                     "mode %s\nengine %s\nkey %s\nscale %s\npitch_mode %s\n"
                     "octave %d\nspan %d\ntempo %d\npreset %d\nseed %s\n",
                     m.title, m.created, m.source, (double)m.duration, m.rate, m.channels,
                     m.favorite ? 1 : 0, m.mode, m.engine, m.key, m.scale, m.pitch_mode, m.octave,
                     m.span, m.tempo, m.preset, m.seed[0] ? m.seed : "-");
    if (settings_text && *settings_text && n < (int)sizeof(buf) - 32)
        n += snprintf(buf + n, sizeof(buf) - n, "%s\n%s", kSettingsMarker, settings_text);
    if (n >= (int)sizeof(buf)) n = (int)sizeof(buf) - 1;
    return write_file_atomic(path, buf, (size_t)n);
}

static void copy_value(char* dst, size_t len, const char* value) {
    snprintf(dst, len, "%s", value);
    size_t n = strlen(dst);
    while (n > 0 && (dst[n - 1] == '\n' || dst[n - 1] == '\r' || dst[n - 1] == ' ')) dst[--n] = 0;
}

bool meta_read(const char* path, RecordingMeta* m, char* settings_text, size_t settings_len) {
    char buf[4608];
    if (read_file(path, buf, sizeof(buf)) < 0) return false;
    meta_defaults(m);
    if (settings_text && settings_len) settings_text[0] = 0;
    char* marker = strstr(buf, kSettingsMarker);
    if (marker) {
        if (settings_text && settings_len) {
            const char* body = strchr(marker, '\n');
            snprintf(settings_text, settings_len, "%s", body ? body + 1 : "");
        }
        *marker = 0;
    }
    bool versioned = false;
    char* save = NULL;
    for (char* line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        if (line[0] == '#') continue;
        char* sp = strchr(line, ' ');
        const char* value = sp ? sp + 1 : "";
        if (sp) *sp = 0;
        if (!strcmp(line, "version")) versioned = true;
        else if (!strcmp(line, "title")) copy_value(m->title, sizeof(m->title), value);
        else if (!strcmp(line, "created")) copy_value(m->created, sizeof(m->created), value);
        else if (!strcmp(line, "source")) copy_value(m->source, sizeof(m->source), value);
        else if (!strcmp(line, "duration")) m->duration = (float)atof(value);
        else if (!strcmp(line, "rate")) m->rate = atoi(value);
        else if (!strcmp(line, "channels")) m->channels = atoi(value);
        else if (!strcmp(line, "favorite")) m->favorite = atoi(value) != 0;
        else if (!strcmp(line, "mode")) copy_value(m->mode, sizeof(m->mode), value);
        else if (!strcmp(line, "engine")) copy_value(m->engine, sizeof(m->engine), value);
        else if (!strcmp(line, "key")) copy_value(m->key, sizeof(m->key), value);
        else if (!strcmp(line, "scale")) copy_value(m->scale, sizeof(m->scale), value);
        else if (!strcmp(line, "pitch_mode")) copy_value(m->pitch_mode, sizeof(m->pitch_mode), value);
        else if (!strcmp(line, "octave")) m->octave = atoi(value);
        else if (!strcmp(line, "span")) m->span = atoi(value);
        else if (!strcmp(line, "tempo")) m->tempo = atoi(value);
        else if (!strcmp(line, "preset")) m->preset = atoi(value);
        else if (!strcmp(line, "seed")) copy_value(m->seed, sizeof(m->seed), value);
    }
    return versioned;
}

Library::Library() : items_(NULL), count_(0) {
    dir_[0] = 0;
    items_ = (Recording*)calloc(kMax, sizeof(Recording));
}

Library::~Library() { free(items_); }

void Library::set_dir(const char* dir) { snprintf(dir_, sizeof(dir_), "%s", dir); }

void Library::path(const char* base, const char* ext, char* buf, size_t len) const {
    snprintf(buf, len, "%s/%s%s", dir_, base, ext);
}

void Library::wav_path(int i, char* buf, size_t len) const { path(items_[i].base, ".wav", buf, len); }

static int newest_first(const void* a, const void* b) {
    return strcmp(((const Recording*)b)->base, ((const Recording*)a)->base);
}

int Library::scan() {
    count_ = 0;
    if (!items_) return 0;
    DIR* d = opendir(dir_);
    if (!d) return 0;
    struct dirent* de;
    while ((de = readdir(d)) != NULL) {
        const size_t n = strlen(de->d_name);
        if (n < 5 || n >= sizeof(items_[0].base) + 4 || strcmp(de->d_name + n - 4, ".wav") != 0) continue;
        // More than kMax takes: keep the newest (names start with the time).
        int slot = count_;
        if (count_ >= kMax) {
            int oldest = 0;
            for (int i = 1; i < count_; ++i)
                if (strcmp(items_[i].base, items_[oldest].base) < 0) oldest = i;
            if (strncmp(de->d_name, items_[oldest].base, n - 4) <= 0) continue;
            slot = oldest;
        }
        // fill a scratch entry; it only replaces the slot once it is complete
        static Recording r;
        memset(&r, 0, sizeof(r));
        memcpy(r.base, de->d_name, n - 4);
        char p[320];
        path(r.base, ".wav", p, sizeof(p));
        struct stat st;
        if (stat(p, &st) != 0) continue;
        r.bytes = (long)st.st_size;
        path(r.base, ".meta", p, sizeof(p));
        r.has_meta = meta_read(p, &r.meta, NULL, 0);
        if (!r.has_meta) {
            // interrupted before the take was closed: estimate what we can
            meta_defaults(&r.meta);
            r.meta.duration = r.bytes > 44 ? (float)(r.bytes - 44) / (44100.0f * 4.0f) : 0.0f;
            snprintf(r.meta.source, sizeof(r.meta.source), "?");
        }
        items_[slot] = r;
        if (slot == count_) ++count_;
    }
    closedir(d);
    qsort(items_, (size_t)count_, sizeof(Recording), newest_first);
    return count_;
}

int Library::find(const char* base) const {
    for (int i = 0; i < count_; ++i)
        if (!strcmp(items_[i].base, base)) return i;
    return -1;
}

long long Library::total_bytes() const {
    long long t = 0;
    for (int i = 0; i < count_; ++i) t += items_[i].bytes;
    return t;
}

bool Library::set_favorite(int i, bool on) {
    if (i < 0 || i >= count_) return false;
    Recording& r = items_[i];
    char p[320], settings[3072];
    path(r.base, ".meta", p, sizeof(p));
    RecordingMeta m;
    if (!meta_read(p, &m, settings, sizeof(settings))) { m = r.meta; settings[0] = 0; }
    m.favorite = on;
    if (!meta_write(p, m, settings)) return false;
    r.meta.favorite = on;
    r.has_meta = true;
    return true;
}

void Library::sanitize_title(const char* in, char* out, size_t len) {
    size_t n = 0;
    for (const char* c = in; *c && n + 1 < len; ++c) {
        char ch = *c;
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
        if (ch == ' ') ch = '-';
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_') out[n++] = ch;
    }
    while (n > 0 && (out[n - 1] == '-' || out[n - 1] == '_')) --n;   // no trailing separators
    out[n] = 0;
}

bool Library::rename(int i, const char* title) {
    if (i < 0 || i >= count_) return false;
    Recording& r = items_[i];
    char clean[40];
    sanitize_title(title, clean, sizeof(clean));

    // keep the timestamp part (everything before the first underscore)
    char stamp[96];
    snprintf(stamp, sizeof(stamp), "%s", r.base);
    char* us = strchr(stamp, '_');
    if (us) *us = 0;
    char base[96];
    if (clean[0]) snprintf(base, sizeof(base), "%.40s_%s", stamp, clean);
    else snprintf(base, sizeof(base), "%s", stamp);

    char from[320], to[320], settings[3072];
    if (strcmp(base, r.base) != 0) {
        path(base, ".wav", to, sizeof(to));
        if (file_exists(to)) return false;
        path(r.base, ".wav", from, sizeof(from));
        if (::rename(from, to) != 0) return false;
        path(r.base, ".meta", from, sizeof(from));
        path(base, ".meta", to, sizeof(to));
        ::rename(from, to);   // may not exist; rewritten below either way
        snprintf(r.base, sizeof(r.base), "%s", base);
    }
    path(r.base, ".meta", to, sizeof(to));
    RecordingMeta m;
    if (!meta_read(to, &m, settings, sizeof(settings))) { m = r.meta; settings[0] = 0; }
    snprintf(m.title, sizeof(m.title), "%s", clean);
    const bool ok = meta_write(to, m, settings);
    snprintf(r.meta.title, sizeof(r.meta.title), "%s", clean);
    r.has_meta = ok;
    return ok;
}

bool Library::remove(int i) {
    if (i < 0 || i >= count_) return false;
    char p[320];
    path(items_[i].base, ".wav", p, sizeof(p));
    const bool ok = unlink(p) == 0;
    path(items_[i].base, ".meta", p, sizeof(p));
    unlink(p);
    if (ok) {
        memmove(items_ + i, items_ + i + 1, (size_t)(count_ - i - 1) * sizeof(Recording));
        --count_;
    }
    return ok;
}

}  // namespace fr

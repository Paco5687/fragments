#include "core/phrase_store.h"

#include <stdio.h>
#include <string.h>

#include "core/util.h"

namespace fr {

void phrase_path(const char* dir, int slot, char* buf, size_t len) {
    if (slot == kPhraseCurrent) snprintf(buf, len, "%s/current.phrase", dir);
    else snprintf(buf, len, "%s/phrase-%d.phrase", dir, slot + 1);
}

bool phrase_slot_exists(const char* dir, int slot) {
    char path[320];
    phrase_path(dir, slot, path, sizeof(path));
    return file_exists(path);
}

bool phrase_save(const char* dir, int slot, const Phrase& p, const Settings& st) {
    char path[320], text[5120];
    phrase_path(dir, slot, path, sizeof(path));
    if (slot != kPhraseCurrent && file_exists(path)) {
        char bak[340], old[5120];
        snprintf(bak, sizeof(bak), "%s.bak", path);
        const long n = read_file(path, old, sizeof(old));
        if (n > 0) write_file_atomic(bak, old, (size_t)n);
    }
    int n = phrase_to_text(p, text, sizeof(text));
    n += settings_to_text(st, text + n, sizeof(text) - (size_t)n);
    return write_file_atomic(path, text, (size_t)n);
}

bool phrase_load(const char* dir, int slot, Phrase* p, Settings* st) {
    char path[320], text[5120];
    phrase_path(dir, slot, path, sizeof(path));
    if (read_file(path, text, sizeof(text)) < 0) return false;
    Phrase loaded;
    if (!phrase_from_text(text, &loaded)) return false;
    Settings tmp = *st;
    if (settings_load(path, &tmp)) {
        tmp.volume = st->volume;
        tmp.auto_capture = st->auto_capture;
        tmp.cap_preroll = st->cap_preroll;
        tmp.cap_timeout = st->cap_timeout;
        tmp.cap_threshold = st->cap_threshold;
        tmp.cap_min = st->cap_min;
        *st = tmp;
    }
    *p = loaded;
    return true;
}

}  // namespace fr

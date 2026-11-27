#include "core/midi_file.h"

#include <string.h>

#include "core/util.h"

namespace fr {

namespace {

struct Writer {
    unsigned char* buf;
    size_t len, n;
    bool ok;
    void byte(unsigned v) { if (n < len) buf[n++] = (unsigned char)v; else ok = false; }
    void be16(unsigned v) { byte(v >> 8); byte(v); }
    void be32(unsigned v) { byte(v >> 24); byte(v >> 16); byte(v >> 8); byte(v); }
    void text(const char* s) { while (*s) byte((unsigned char)*s++); }
    void varlen(unsigned v) {             // MIDI variable-length quantity
        unsigned char tmp[5];
        int k = 0;
        tmp[k++] = v & 0x7f;
        while ((v >>= 7)) tmp[k++] = (unsigned char)((v & 0x7f) | 0x80);
        while (k > 0) byte(tmp[--k]);
    }
};

enum { kTicksPerQuarter = 96, kTicksPerStep = 24 };

}  // namespace

size_t midi_build(const Phrase& p, int low_midi, const Scale& scale, int tempo_bpm,
                  unsigned char* buf, size_t len) {
    Writer w = {buf, len, 0, true};
    w.text("MThd");
    w.be32(6);
    w.be16(0);                    // format 0
    w.be16(1);                    // one track
    w.be16(kTicksPerQuarter);
    w.text("MTrk");
    const size_t len_at = w.n;
    w.be32(0);                    // track length, filled in below
    const size_t start = w.n;

    if (tempo_bpm < 20) tempo_bpm = 20;
    const unsigned us_per_quarter = 60000000u / (unsigned)tempo_bpm;
    w.varlen(0); w.byte(0xff); w.byte(0x51); w.byte(3);
    w.byte(us_per_quarter >> 16); w.byte(us_per_quarter >> 8); w.byte(us_per_quarter);
    w.varlen(0); w.byte(0xff); w.byte(0x58); w.byte(4); w.byte(4); w.byte(2); w.byte(24); w.byte(8);   // 4/4
    const char* name = "FRAGMENTS phrase";
    w.varlen(0); w.byte(0xff); w.byte(0x03); w.byte((unsigned)strlen(name)); w.text(name);

    // Notes never overlap (the phrase is monophonic), so events are already
    // in time order: on, off, on, off ...
    unsigned now = 0;
    for (int i = 0; i < p.length; ++i) {
        const Step& s = p.steps[i];
        if (!s.len) continue;
        int note = low_midi + scale_index_to_semitones(scale, s.degree);
        if (note < 0) note = 0;
        if (note > 127) note = 127;
        const unsigned on = (unsigned)i * kTicksPerStep;
        const unsigned off = (unsigned)(i + s.len) * kTicksPerStep - 2;
        w.varlen(on - now); w.byte(0x90); w.byte((unsigned)note); w.byte(s.vel ? s.vel : 90);
        w.varlen(off - on); w.byte(0x80); w.byte((unsigned)note); w.byte(0);
        now = off;
    }
    const unsigned end = (unsigned)p.length * kTicksPerStep;
    w.varlen(end > now ? end - now : 0); w.byte(0xff); w.byte(0x2f); w.byte(0);   // end of track
    if (!w.ok) return 0;
    const unsigned track_len = (unsigned)(w.n - start);
    buf[len_at] = (unsigned char)(track_len >> 24);
    buf[len_at + 1] = (unsigned char)(track_len >> 16);
    buf[len_at + 2] = (unsigned char)(track_len >> 8);
    buf[len_at + 3] = (unsigned char)track_len;
    return w.n;
}

bool midi_write_phrase(const char* path, const Phrase& p, int low_midi, const Scale& scale, int tempo_bpm) {
    unsigned char buf[1024];
    const size_t n = midi_build(p, low_midi, scale, tempo_bpm, buf, sizeof(buf));
    return n > 0 && write_file_atomic(path, (const char*)buf, n);
}

}  // namespace fr

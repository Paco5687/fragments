#include "core/phrase.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace fr {

const char* const kStrategyNames[kNumStrategies] = {"WALK", "MOTIF", "ARP", "CALL", "WEIGHTED"};

namespace {

inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Reflect a scale index back into 0..span instead of sticking to the edge.
int fold(int degree, int span) {
    if (span <= 0) return 0;
    while (degree < 0 || degree > span) {
        if (degree < 0) degree = -degree;
        if (degree > span) degree = 2 * span - degree;
    }
    return degree;
}

// A melodic step: mostly neighbours, occasionally a leap, never zero.
int interval(Rng& rng, float range) {
    const int max_leap = 1 + (int)(range * 5.5f);          // 1..6 scale steps
    int size = 1;
    if (rng.chance(0.25f + 0.5f * range)) size = 1 + rng.below(max_leap);
    return rng.chance(0.5f) ? size : -size;
}

// How likely a note is on each sixteenth of a beat.  Simple rhythms sit on
// the beat and the off-beat eighth; complex ones spread to the sixteenths.
float step_weight(int step, float complexity) {
    switch (step & 3) {
        case 0: return 1.0f;
        case 2: return 0.55f + 0.35f * complexity;
        default: return 0.10f + 0.80f * complexity;
    }
}

// Decide which steps carry notes, and how long they last.
void make_rhythm(Phrase* p, const GenParams& g, Rng& rng) {
    const int n = p->length;
    bool on[kMaxSteps];
    for (int i = 0; i < n; ++i) {
        const float prob = (0.15f + 0.85f * g.density) * step_weight(i, g.complexity);
        on[i] = rng.chance(prob > 1.0f ? 1.0f : prob);
    }
    on[0] = true;   // a phrase starts with a note
    // Repetition: later bars reuse the rhythm of the first bar.
    for (int i = 8; i < n; ++i)
        if (rng.chance(g.repetition)) on[i] = on[i & 7];
    for (int i = 0; i < n; ++i) {
        p->steps[i].degree = 0;
        p->steps[i].vel = 0;
        p->steps[i].len = 0;
        if (!on[i]) continue;
        int gap = 1;                                  // steps until the next note
        while (i + gap < n && !on[i + gap]) ++gap;
        // short and detached at 0, filling the whole gap at 1
        int len = 1 + (int)(g.note_len * (float)(gap - 1) + 0.5f);
        if (rng.chance(0.15f) && len > 1) --len;
        p->steps[i].len = (uint8_t)clampi(len, 1, gap);
        // accent the beats a little
        p->steps[i].vel = (uint8_t)clampi(72 + ((i & 3) == 0 ? 24 : 0) + rng.below(20), 1, 127);
    }
}

void fill_walk(Phrase* p, const GenParams& g, Rng& rng) {
    int d = rng.below(g.span / 2 + 1);
    for (int i = 0; i < p->length; ++i) {
        if (!p->steps[i].len) continue;
        p->steps[i].degree = (int8_t)d;
        d = fold(d + interval(rng, g.range), g.span);
    }
}

void fill_motif(Phrase* p, const GenParams& g, Rng& rng) {
    // a motif of 3..5 notes, then restated at shifting levels
    int motif[5];
    const int mlen = 3 + rng.below(3);
    int d = 0;
    for (int k = 0; k < mlen; ++k) { motif[k] = d; d += interval(rng, g.range); }
    int shift = rng.below(g.span / 2 + 1), k = 0;
    for (int i = 0; i < p->length; ++i) {
        if (!p->steps[i].len) continue;
        int note = motif[k] + shift;
        if (!rng.chance(0.35f + 0.65f * g.repetition)) note += interval(rng, g.range);   // a variation
        p->steps[i].degree = (int8_t)fold(note, g.span);
        if (++k == mlen) {
            k = 0;
            if (!rng.chance(g.repetition * 0.7f)) shift = fold(shift + interval(rng, 0.4f + g.range * 0.6f), g.span);
        }
    }
}

void fill_arp(Phrase* p, const GenParams& g, Rng& rng) {
    // chord tones (every other scale step) across the range
    int tones[kMaxSteps];
    int nt = 0;
    for (int d = 0; d <= g.span && nt < kMaxSteps; d += 2) tones[nt++] = d;
    if (nt < 2) { tones[0] = 0; tones[1] = g.span; nt = 2; }
    const int width = clampi(3 + (int)(g.range * (float)(nt - 3) + 0.5f), 2, nt);
    const int pattern = rng.below(4);      // up, down, up-down, random
    int k = 0;
    for (int i = 0; i < p->length; ++i) {
        if (!p->steps[i].len) continue;
        int idx;
        switch (pattern) {
            case 0: idx = k % width; break;
            case 1: idx = width - 1 - (k % width); break;
            case 2: {
                const int period = width > 1 ? 2 * (width - 1) : 1;
                const int m = k % period;
                idx = m < width ? m : period - m;
                break;
            }
            default: idx = rng.below(width); break;
        }
        if (rng.chance((1.0f - g.repetition) * 0.25f)) idx = rng.below(width);   // an occasional surprise
        p->steps[i].degree = (int8_t)tones[idx];
        ++k;
    }
}

void fill_call(Phrase* p, const GenParams& g, Rng& rng) {
    // first half: a question that rises; second half: the same shape answered
    // downwards and coming to rest on the root
    const int half = p->length / 2;
    int d = rng.below(3), last_note = -1;
    for (int i = 0; i < half; ++i) {
        if (!p->steps[i].len) continue;
        p->steps[i].degree = (int8_t)d;
        d = fold(d + (rng.chance(0.65f) ? 1 : -1) * (1 + rng.below(1 + (int)(g.range * 3.0f))), g.span);
    }
    const int top = d;
    for (int i = half; i < p->length; ++i) {
        // the answer copies the question's rhythm
        p->steps[i].len = p->steps[i - half].len;
        p->steps[i].vel = p->steps[i - half].vel;
        if (!p->steps[i].len) continue;
        // mirror the contour around the note where the question stopped
        int note = top - (p->steps[i - half].degree - p->steps[0].degree);
        if (!rng.chance(0.5f + 0.5f * g.repetition)) note += interval(rng, g.range);
        p->steps[i].degree = (int8_t)fold(note, g.span);
        last_note = i;
    }
    if (last_note >= 0) p->steps[last_note].degree = 0;   // home
}

void fill_weighted(Phrase* p, const GenParams& g, Rng& rng) {
    // every note is drawn afresh: the root and chord tones are most likely,
    // and nearer notes are preferred over distant ones
    int prev = rng.below(3) * 2;
    for (int i = 0; i < p->length; ++i) {
        if (!p->steps[i].len) continue;
        float best = -1.0f;
        int pick = prev;
        for (int d = 0; d <= g.span; ++d) {
            const int in_octave = d % 7;   // close enough to "chord tone" for every scale size
            float w = (in_octave == 0) ? 3.0f : ((in_octave == 2 || in_octave == 4) ? 2.0f : 1.0f);
            const int dist = abs(d - prev);
            w /= 1.0f + (float)dist * (1.6f - 1.3f * g.range);
            if (d == prev) w *= 0.25f + 0.5f * g.repetition;
            w *= rng.unit();
            if (w > best) { best = w; pick = d; }
        }
        p->steps[i].degree = (int8_t)pick;
        prev = pick;
    }
}

// Whatever a strategy did, a note must end before the next one starts and
// before the loop does; and a phrase needs at least two notes to be one.
void tidy(Phrase* p) {
    if (phrase_note_count(*p) < 2) {
        Step& s = p->steps[p->length / 2];
        s.len = 1;
        s.vel = 84;
        s.degree = (int8_t)(p->steps[0].degree + 2);
        if (!p->steps[0].len) { p->steps[0].len = 1; p->steps[0].vel = 96; }
    }
    for (int i = 0; i < p->length; ++i) {
        if (!p->steps[i].len) continue;
        int gap = 1;
        while (i + gap < p->length && !p->steps[i + gap].len) ++gap;
        if (p->steps[i].len > gap) p->steps[i].len = (uint8_t)gap;
    }
}

}  // namespace

void phrase_generate(Phrase* p, const GenParams& g, uint32_t seed) {
    memset(p, 0, sizeof(*p));
    GenParams q = g;
    q.length = q.length <= 8 ? 8 : (q.length <= 16 ? 16 : 32);
    q.span = clampi(q.span, 2, 60);
    q.strategy = clampi(q.strategy, 0, kNumStrategies - 1);
    p->seed = seed;
    p->strategy = q.strategy;
    p->length = q.length;
    // The rhythm and the notes use separate streams so that changing a note
    // control does not reshuffle the rhythm, and the other way round.
    Rng rhythm(seed * 2654435761u + 1u);
    Rng notes(seed ^ 0xA5A5A5A5u);
    make_rhythm(p, q, rhythm);
    switch (q.strategy) {
        case kStratMotif: fill_motif(p, q, notes); break;
        case kStratArp: fill_arp(p, q, notes); break;
        case kStratCall: fill_call(p, q, notes); break;
        case kStratWeighted: fill_weighted(p, q, notes); break;
        default: fill_walk(p, q, notes); break;
    }
    tidy(p);
    for (int i = 0; i < p->length; ++i) p->steps[i].degree = (int8_t)fold(p->steps[i].degree, q.span);
}

void phrase_mutate(Phrase* p, const GenParams& g, uint32_t step) {
    Rng rng(p->seed * 40503u + step * 2246822519u + 7u);
    const int span = clampi(g.span, 2, 60);
    // one change at least; up to about a third of the phrase at full chaos
    const int changes = 1 + (int)(g.chaos * (float)p->length * 0.35f);
    for (int c = 0; c < changes; ++c) {
        // Choose what to do first, then where.  Adding and dropping notes are
        // equally likely, so repeated mutation (EVOLVE) keeps the phrase's
        // density instead of filling every rest.
        int notes[kMaxSteps], rests[kMaxSteps], nn = 0, nr = 0;
        for (int k = 0; k < p->length; ++k) {
            if (p->steps[k].len) notes[nn++] = k;
            else rests[nr++] = k;
        }
        const int roll = rng.below(16);        // 9 nudge, 3 length, 2 drop, 2 add
        int kind = roll < 9 ? 0 : roll < 12 ? 1 : roll < 14 ? 2 : 3;
        if (kind == 2 && nn <= 2) kind = 0;    // a phrase keeps at least two notes
        if (kind == 3 && nr == 0) kind = 0;
        if (nn == 0) kind = 3;
        if (kind == 3) {
            // add a note on a rest, near its neighbour
            const int i = rests[rng.below(nr)];
            Step& s = p->steps[i];
            int near = 0;
            for (int k = i - 1; k >= 0; --k) if (p->steps[k].len) { near = p->steps[k].degree; break; }
            s.degree = (int8_t)fold(near + interval(rng, g.range), span);
            s.len = 1;
            s.vel = (uint8_t)(70 + rng.below(30));
            // shorten the previous note if it ran over this step
            for (int k = i - 1; k >= 0; --k) {
                if (!p->steps[k].len) continue;
                if (k + p->steps[k].len > i) p->steps[k].len = (uint8_t)(i - k);
                break;
            }
            continue;
        }
        int i = notes[rng.below(nn)];
        if (kind == 2 && i == 0) i = notes[1 + rng.below(nn - 1)];   // the first note stays
        Step& s = p->steps[i];
        if (kind == 0) {
            s.degree = (int8_t)fold(s.degree + interval(rng, g.range), span);   // nudge the pitch
        } else if (kind == 1) {
            // change the length, without running into the next note
            int gap = 1;
            while (i + gap < p->length && !p->steps[i + gap].len) ++gap;
            s.len = (uint8_t)clampi(1 + rng.below(gap), 1, gap);
        } else {
            s.len = 0;                         // drop the note
        }
    }
    tidy(p);
    for (int i = 0; i < p->length; ++i) p->steps[i].degree = (int8_t)fold(p->steps[i].degree, span);
}

void phrase_transpose(Phrase* p, int scale_steps, int span) {
    for (int i = 0; i < p->length; ++i)
        if (p->steps[i].len) p->steps[i].degree = (int8_t)fold(p->steps[i].degree + scale_steps, clampi(span, 2, 60));
}

int phrase_note_count(const Phrase& p) {
    int n = 0;
    for (int i = 0; i < p.length; ++i) n += p.steps[i].len ? 1 : 0;
    return n;
}

bool phrase_equal(const Phrase& a, const Phrase& b) {
    if (a.length != b.length) return false;
    for (int i = 0; i < a.length; ++i) {
        if (a.steps[i].len != b.steps[i].len) return false;
        if (a.steps[i].len && (a.steps[i].degree != b.steps[i].degree || a.steps[i].vel != b.steps[i].vel))
            return false;
    }
    return true;
}

int phrase_to_text(const Phrase& p, char* buf, size_t len) {
    int n = snprintf(buf, len, "# FRAGMENTS phrase\nphrase_version 1\nseed %u\nstrategy %d\nlength %d\n",
                     (unsigned)p.seed, p.strategy, p.length);
    for (int i = 0; i < p.length && n < (int)len - 32; ++i)
        if (p.steps[i].len)
            n += snprintf(buf + n, len - n, "step %d %d %d %d\n", i, (int)p.steps[i].degree,
                          (int)p.steps[i].len, (int)p.steps[i].vel);
    return n;
}

bool phrase_from_text(const char* text, Phrase* p) {
    Phrase out;
    memset(&out, 0, sizeof(out));
    bool versioned = false;
    const char* line = text;
    while (line && *line) {
        unsigned u;
        int a, b, c, d;
        if (sscanf(line, "phrase_version %d", &a) == 1) versioned = a >= 1;
        else if (sscanf(line, "seed %u", &u) == 1) out.seed = u;
        else if (sscanf(line, "strategy %d", &a) == 1) out.strategy = clampi(a, 0, kNumStrategies - 1);
        else if (sscanf(line, "length %d", &a) == 1) out.length = a <= 8 ? 8 : (a <= 16 ? 16 : 32);
        else if (sscanf(line, "step %d %d %d %d", &a, &b, &c, &d) == 4 && a >= 0 && a < kMaxSteps) {
            out.steps[a].degree = (int8_t)clampi(b, 0, 60);
            out.steps[a].len = (uint8_t)clampi(c, 0, kMaxSteps);
            out.steps[a].vel = (uint8_t)clampi(d, 1, 127);
        }
        line = strchr(line, '\n');
        if (line) ++line;
    }
    if (!versioned || out.length == 0) return false;
    // a note may not run past the end of the loop or over the next note
    for (int i = 0; i < out.length; ++i) {
        if (!out.steps[i].len) continue;
        int gap = 1;
        while (i + gap < out.length && !out.steps[i + gap].len) ++gap;
        if (out.steps[i].len > gap) out.steps[i].len = (uint8_t)gap;
    }
    *p = out;
    return true;
}

}  // namespace fr

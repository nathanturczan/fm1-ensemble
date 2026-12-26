/* SPDX-License-Identifier: MPL-2.0 */
/* accomp: see accomp.h */
#include "accomp.h"

static int anchor_pc(const acc_harmony_t *h)   /* the pitch class the bass stands on */
{
    if (h->bass_pc != ACC_NO_BASS)
        return h->bass_pc % 12;
    return (h->chord ? h->chord_root : h->scale_root) % 12;   /* no chord: a drone on the scale's root (a policy) */
}

/* The set's pitch classes as semitones above `from`, ascending, `from` itself first whether or not it is in the set. */
static int rel_above(uint16_t mask, int from, int8_t *rel)
{
    int n = 0, d;
    rel[n++] = 0;
    for (d = 1; d < 12; d++)
        if (mask >> ((from + d) % 12) & 1u)
            rel[n++] = (int8_t)d;
    return n;
}

static int degree_note(uint16_t mask, int from_pc, int base, int deg)
{
    int8_t rel[12];
    int n = rel_above(mask, from_pc, rel), idx = ((deg % n) + n) % n, oct = (deg - idx) / n;
    return base + rel[idx] + 12 * oct;
}

static int clamp_note(int note)
{
    while (note < 0)
        note += 12;
    while (note > 127)
        note -= 12;
    return note;
}

int acc_bass_note(const acc_harmony_t *now, const acc_harmony_t *next, const acc_step_t *st, int chroma,
                  int bass_octave, int last_note)
{
    int a = anchor_pc(now), base = 12 * bass_octave + a, t, d, up;
    switch (st->role) {
    case ACC_CHORD:
        if (st->deg == 0 || !now->chord)
            return clamp_note(base);
        return clamp_note(degree_note(now->chord, a, base, st->deg));   /* counted from the bottom note */
    case ACC_SCALE:
        return clamp_note(degree_note(now->scale, a, base, st->deg));
    case ACC_APPROACH:
        t = 12 * bass_octave + anchor_pc(next ? next : now);            /* the target, near the last note */
        if (last_note >= 0) {
            while (t - last_note > 6)
                t -= 12;
            while (last_note - t > 6)
                t += 12;
        }
        up = st->deg > 0;
        if (chroma == ACC_CHROMA_FULL || (chroma == ACC_CHROMA_LIGHT && !up))
            return clamp_note(up ? t + 1 : t - 1);                      /* a semitone: a leading tone from below */
        for (d = 1; d < 12; d++)                                        /* the scale's own neighbour of the target */
            if (now->scale >> (((up ? t + d : t - d) % 12 + 12) % 12) & 1u)
                return clamp_note(up ? t + d : t - d);
        return clamp_note(t);
    default:
        return -1;
    }
}

int acc_voice_chord(const acc_harmony_t *h, const uint8_t *prev, int nprev, uint8_t *out, int max, int lo, int hi)
{
    int8_t rel[12];
    int root = h->chord_root % 12, n, i, j, k, count = 0;
    if (!h->chord || max < 1)
        return 0;
    if (max > ACC_MAX_CHORD)
        max = ACC_MAX_CHORD;
    if (h->bass_pc != ACC_NO_BASS) {     /* a bottom note: close position upward from it */
        int from = h->bass_pc % 12, note = lo + ((from - lo % 12) % 12 + 12) % 12;
        n = rel_above(h->chord, from, rel);
        for (i = h->chord >> from & 1u ? 0 : 1; i < n && count < max; i++) {
            int v = note + rel[i];
            while (v > hi && v - 12 >= lo)
                v -= 12;
            for (k = count; k > 0 && out[k - 1] > v; k--)
                out[k] = out[k - 1];
            out[k] = (uint8_t)v;
            count++;
        }
        return count;
    }
    n = rel_above(h->chord, root, rel);
    if (!(h->chord >> root & 1u)) {      /* a root outside the chord's notes is not sounded */
        for (i = 1; i < n; i++)
            rel[i - 1] = rel[i];
        n--;
    }
    if (n > max)
        n = max;                         /* too many notes: the ones nearest above the root are kept (a policy) */
    for (i = 0; i < n; i++) {
        int pc = (root + rel[i]) % 12, best = -1, best_d = 1000, note;
        if (nprev <= 0) {                /* nothing before: stacked upward from the bottom of the range */
            note = lo + ((pc - lo % 12) % 12 + 12) % 12;
            if (i > 0 && note < out[0])
                note += 12;
            best = note <= hi ? note : note - 12;
        } else {
            for (note = lo + ((pc - lo % 12) % 12 + 12) % 12; note <= hi; note += 12)
                for (j = 0; j < nprev; j++) {
                    int d = note > prev[j] ? note - prev[j] : prev[j] - note;
                    if (d < best_d) {
                        best_d = d;
                        best = note;
                    }
                }
        }
        if (best < 0)
            continue;
        for (k = count; k > 0 && out[k - 1] > best; k--)    /* kept ascending */
            out[k] = out[k - 1];
        out[k] = (uint8_t)best;
        count++;
    }
    return count;
}

/* ------------------------------------------------------------- engine --- */
static int hit(const char *pat, unsigned step)   /* 0 none, 1 a hit, 2 an accent */
{
    char c = pat ? pat[step] : 0;
    return c == '2' || c == 'X' ? 2 : c == '1' || c == 'x' ? 1 : 0;
}

static unsigned pat_len(const char *p)
{
    unsigned n = 0;
    while (p && p[n])
        n++;
    return n;
}

static void bass_off(acc_t *a)
{
    if (a->bass_note >= 0)
        a->emit(a->user, ACC_PART_BASS, (uint8_t)a->bass_note, 0, 0);
    a->bass_note = -1;
    a->bass_left = 0;
}

static void chord_off(acc_t *a)
{
    uint8_t i;
    for (i = 0; i < a->chord_n; i++)
        if (a->chord_on >> i & 1u)
            a->emit(a->user, ACC_PART_CHORD, a->chord_notes[i], 0, 0);
    a->chord_on = 0;                     /* chord_notes are kept: the next voicing leads from them */
    a->chord_left = 0;
}

static void drums_off(acc_t *a)
{
    uint8_t r;
    for (r = 0; r < ACC_DRUMS; r++)
        if (a->drum_on >> r & 1u)
            a->emit(a->user, ACC_PART_DRUM, r, 0, 0);
    a->drum_on = 0;
}

int acc_bottom_pc(const acc_t *a, const acc_harmony_t *h)
{
    if (a->bottom == ACC_BOTTOM_PC)
        return a->bottom_val % 12;
    if (a->bottom == ACC_BOTTOM_TONE && h->chord) {
        int8_t rel[12];
        int root = h->chord_root % 12, n = rel_above(h->chord, root, rel), first = h->chord >> root & 1u ? 0 : 1;
        if (n - first > 0)
            return (root + rel[first + a->bottom_val % (n - first)]) % 12;
    }
    return anchor_pc(h);
}

static acc_harmony_t with_bottom(const acc_t *a, const acc_harmony_t *h)   /* h as the chosen bottom note has it */
{
    acc_harmony_t e = *h;
    if (a->bottom != ACC_BOTTOM_NONE && (a->bottom == ACC_BOTTOM_PC || h->chord))
        e.bass_pc = (uint8_t)acc_bottom_pc(a, h);
    return e;
}

void acc_set_bottom(acc_t *a, int pc)
{
    const acc_harmony_t *h = &a->now;
    int8_t rel[12];
    int root = h->chord_root % 12, n, i, first;
    if (pc < 0) {
        a->bottom = ACC_BOTTOM_NONE;
        return;
    }
    pc %= 12;
    a->bottom = ACC_BOTTOM_PC;
    a->bottom_val = (uint8_t)pc;
    if (!h->chord || !(h->chord >> pc & 1u))
        return;
    n = rel_above(h->chord, root, rel);
    first = h->chord >> root & 1u ? 0 : 1;
    for (i = first; i < n; i++)
        if ((root + rel[i]) % 12 == pc) {
            a->bottom = ACC_BOTTOM_TONE;
            a->bottom_val = (uint8_t)(i - first);
        }
}

void acc_init(acc_t *a, const acc_style_t *style, acc_emit_fn emit, void *user)
{
    uint32_t i;
    for (i = 0; i < sizeof *a; i++)
        ((uint8_t *)a)[i] = 0;
    a->style = style;
    a->emit = emit;
    a->user = user;
    a->now.scale = 0xAB5u;               /* C diatonic, no chord, until told otherwise: as the FM-1 firmware */
    a->now.bass_pc = ACC_NO_BASS;
    a->chroma = style ? style->chroma : ACC_CHROMA_OFF;
    a->change = ACC_CHANGE_BEAT;
    a->chord_voices = 4;
    a->bass_octave = 3;                  /* C2..B2 */
    a->chord_lo = 48;
    a->chord_hi = 72;
    a->bass_note = a->last_bass = -1;
}

void acc_set_harmony(acc_t *a, const acc_harmony_t *h, const acc_harmony_t *next)
{
    a->pending = *h;
    a->has_pending = 1;
    a->has_next = next != 0;
    if (next)
        a->next = *next;
}

void acc_stop(acc_t *a)
{
    bass_off(a);
    chord_off(a);
    drums_off(a);
    a->step = 0;
    a->last_bass = -1;
}

void acc_set_style(acc_t *a, const acc_style_t *style)
{
    acc_stop(a);
    a->style = style;
    a->chroma = style->chroma;
}

static void harmony_took(acc_t *a)       /* a->now is new: what no longer belongs is let go */
{
    uint8_t i;
    if (a->bass_note >= 0 && !((a->now.chord | a->now.scale) >> (a->bass_note % 12) & 1u))
        bass_off(a);
    for (i = 0; i < a->chord_n; i++)
        if ((a->chord_on >> i & 1u) && !(a->now.chord >> (a->chord_notes[i] % 12) & 1u)) {
            a->emit(a->user, ACC_PART_CHORD, a->chord_notes[i], 0, 0);
            a->chord_on &= (uint8_t)~(1u << i);
        }
}

void acc_step(acc_t *a)
{
    const acc_style_t *s = a->style;
    const acc_step_t *b = &s->bass[a->step];
    const char *cp = a->chord_pat && pat_len(a->chord_pat) == s->steps ? a->chord_pat : s->chord;
    acc_harmony_t now, tgt;
    const acc_harmony_t *target = 0;
    uint8_t i;
    int h;
    if (a->has_pending && (a->change == ACC_CHANGE_NOW || a->step == 0 ||
                           (a->change == ACC_CHANGE_BEAT && a->step % s->steps_per_beat == 0))) {
        a->now = a->pending;
        a->has_pending = 0;
        harmony_took(a);
    }
    now = with_bottom(a, &a->now);
    /* what an approach note aims at: a harmony waiting to take effect, else the one announced after this, else this */
    if (a->has_pending || a->has_next) {
        tgt = with_bottom(a, a->has_pending ? &a->pending : &a->next);
        target = &tgt;
    }

    drums_off(a);
    if (a->bass_left && --a->bass_left == 0)
        bass_off(a);
    if (b->role != ACC_REST) {
        int note = acc_bass_note(&now, target, b, a->chroma, a->bass_octave, a->last_bass);
        bass_off(a);
        if (note >= 0) {
            a->bass_note = a->last_bass = (int16_t)note;
            a->bass_left = b->len ? b->len : 1;
            a->emit(a->user, ACC_PART_BASS, (uint8_t)note, b->vel, 1);
        }
    }

    if (a->chord_left && --a->chord_left == 0)
        chord_off(a);
    if ((h = hit(cp, a->step)) != 0) {
        uint8_t v[ACC_MAX_CHORD];
        int n, max = a->chord_voices > ACC_MAX_CHORD ? ACC_MAX_CHORD : a->chord_voices;
        n = acc_voice_chord(&now, a->chord_notes, a->chord_n, v, max, a->chord_lo, a->chord_hi);
        chord_off(a);
        if (n > 0) {
            a->chord_n = (uint8_t)n;
            for (i = 0; i < a->chord_n; i++) {
                a->chord_notes[i] = v[i];
                a->chord_on |= (uint8_t)(1u << i);
                a->emit(a->user, ACC_PART_CHORD, v[i], h > 1 ? 105 : 80, 1);
            }
            a->chord_left = s->chord_len;
        }
    }

    for (i = 0; i < ACC_DRUMS; i++)
        if ((h = hit(s->drum[i], a->step)) != 0) {
            a->emit(a->user, ACC_PART_DRUM, i, h > 1 ? 120 : 90, 1);
            a->drum_on |= (uint8_t)(1u << i);
        }

    a->step = (uint8_t)((a->step + 1u) % s->steps);
}

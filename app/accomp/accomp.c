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

static int mod12(int n) { return ((n % 12) + 12) % 12; }

static int near(int pc, int ref)         /* the note of pitch class pc nearest ref (a tritone away: above) */
{
    int n = ref + mod12(pc - ref);
    return n - ref > 6 ? n - 12 : n;
}

/* A role's note. base: where the bottom note of `now` sounds in the bass; tbase: the same for the harmony the bass
 * goes to next (moved to the octave nearest the last note). */
static int role_note(const acc_harmony_t *now, int role, int deg, int chroma, int base, int tbase, int last_note)
{
    int a = anchor_pc(now), t = tbase, d, up;
    switch (role) {
    case ACC_CHORD:
        if (deg == 0 || !now->chord)
            return base;
        return degree_note(now->chord, a, base, deg);                   /* counted from the bottom note */
    case ACC_SCALE:
        return degree_note(now->scale, a, base, deg);
    case ACC_APPROACH:
    case ACC_TARGET:
        if (last_note >= 0) {                                           /* the target, near the last note */
            while (t - last_note > 6)
                t -= 12;
            while (last_note - t > 6)
                t += 12;
        }
        if (role == ACC_TARGET)
            return t;
        up = deg > 0;
        if (chroma == ACC_CHROMA_FULL || (chroma == ACC_CHROMA_LIGHT && !up))
            return up ? t + 1 : t - 1;                                  /* a semitone: a leading tone from below */
        for (d = 1; d < 12; d++)                                        /* the scale's own neighbour of the target */
            if (now->scale >> mod12(up ? t + d : t - d) & 1u)
                return up ? t + d : t - d;
        return t;
    default:
        return -1;
    }
}

int acc_bass_note(const acc_harmony_t *now, const acc_harmony_t *next, const acc_step_t *st, int chroma,
                  int bass_octave, int last_note)
{
    int n = role_note(now, st->role, st->deg, chroma, 12 * bass_octave + anchor_pc(now),
                      12 * bass_octave + anchor_pc(next ? next : now), last_note);
    return n < 0 ? -1 : clamp_note(n);
}

int acc_voice_from(const acc_harmony_t *h, int bottom, uint8_t *out, int max)
{
    int8_t rel[12];
    int n, i, count = 0;
    if (!h->chord || max < 1)
        return 0;
    if (max > ACC_MAX_CHORD)
        max = ACC_MAX_CHORD;
    n = rel_above(h->chord, mod12(bottom), rel);
    for (i = h->chord >> mod12(bottom) & 1u ? 0 : 1; i < n && count < max; i++)   /* (a bottom note the chord does
                                                                                   * not have is the bass's alone) */
        out[count++] = (uint8_t)clamp_note(bottom + rel[i]);
    return count;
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
static int hit(const char *pat, unsigned step)   /* 0 none, 1 a hit, 2 an accent, 3 a ghost */
{
    char c = pat ? pat[step] : 0;
    return c == '2' || c == 'X' ? 2 : c == '1' || c == 'x' ? 1 : c == '3' ? 3 : 0;
}

static unsigned pat_len(const char *p)
{
    unsigned n = 0;
    while (p && p[n])
        n++;
    return n;
}

int acc_fit(const acc_style_t *s, int spb)
{
    int ss = s->steps_per_beat;
    if (spb < 1 || ss < 1)
        return 0;
    if (spb == ss)
        return 1;
    if (ss == 3 || spb == 3)
        return spb == 1 ? ss : 0;
    return spb > ss ? 1 : ss / spb;
}

/* the row's hit at tick t, a step of the row taking f of the style's steps */
static int row_hit(const char *pat, uint32_t t, int f)
{
    unsigned n = pat_len(pat);
    if (!n || f < 1 || t % (uint32_t)f)
        return 0;
    return hit(pat, (unsigned)(t / (uint32_t)f % n));
}

static unsigned gcd_of(unsigned x, unsigned y)
{
    while (y) {
        unsigned t = x % y;
        x = y;
        y = t;
    }
    return x;
}

unsigned acc_resultant(unsigned a, unsigned b, unsigned c, int fractioning, uint8_t *who, unsigned max)
{
    unsigned n, u, k, j;
    if (!a || !b || (fractioning && a <= b))
        return 0;
    if (fractioning) {
        n = a * a;
    } else {
        n = a / gcd_of(a, b) * b;
        if (c)
            n = n / gcd_of(n, c) * c;
    }
    if (n > max)
        return 0;
    for (u = 0; u < n; u++)
        who[u] = (uint8_t)(u % a == 0u);
    if (fractioning) {
        for (k = 0; k + b <= a; k++)
            for (j = 0; j < a; j++)
                who[k * a + j * b] |= 2u;
    } else {
        for (u = 0; u < n; u += b)
            who[u] |= 2u;
        for (u = 0; c && u < n; u += c)
            who[u] |= 4u;
    }
    return n;
}

static unsigned bar_of(const acc_t *a, unsigned layer);
/* the step a layer's rows are read at (a->rows) */
static uint32_t row_tick(const acc_t *a, unsigned layer)
{
    return a->rows == ACC_ROWS_RUN ? a->barno[layer] * bar_of(a, layer) + a->pos[layer]
           : a->rows == ACC_ROWS_FROM_BAR ? a->pos[layer] : a->cnt[layer];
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
    for (r = 0; r < ACC_UDRUMS; r++)
        if (a->drum_on >> r & 1u)
            a->emit(a->user, ACC_PART_DRUM, a->drum_note[r], 0, 0);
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

/* the hits as played that belong to step `at` of the two bars: those before it (early), or those on it and after */
static void feel_hits(acc_t *a, unsigned at, int early, unsigned base)
{
    unsigned i;
    for (i = 0; i < a->feel->n; i++) {
        const acc_feel_t *f = &a->feel->hit[i];
        if (f->step == at && (f->off < 0) == early)
            a->late(a->user, a->style->drum[f->row].sound, f->vel, (uint8_t)(early ? (base ? (int)base + f->off : 0) : f->off));
    }
}

/* .. and those of the drummer's fill at its step pl_at */
static void played_hits(acc_t *a, int early, unsigned base)
{
    const acc_played_t *p = a->played;
    unsigned i;
    for (i = 0; i < p->n; i++) {
        const acc_feel_t *f = &p->hit[i];
        if (f->step != a->pl_at)
            continue;
        if (!a->pl_grid) {
            if ((f->off < 0) == early)
                a->late(a->user, ACC_FILL_DRUM[f->row], f->vel, (uint8_t)(early ? (base ? (int)base + f->off : 0) : f->off));
        } else if (!early && !(i && f[-1].step == f->step && f[-1].row == f->row))   /* (a flam is one hit there) */
            a->late(a->user, ACC_FILL_DRUM[f->row], f->vel < 62 ? 45 : f->vel < 104 ? 90 : 120, 0);
    }
}

static int bottom_chosen(const acc_t *a, const acc_harmony_t *h)
{
    return a->bottom != ACC_BOTTOM_NONE && (a->bottom == ACC_BOTTOM_PC || h->chord);
}

static acc_harmony_t with_bottom(const acc_t *a, const acc_harmony_t *h)   /* h as the chosen bottom note has it */
{
    acc_harmony_t e = *h;
    if (bottom_chosen(a, h))
        e.bass_pc = (uint8_t)acc_bottom_pc(a, h);
    return e;
}

/* where the bottom note of h (as with_bottom has it) sounds in the bass */
static int bass_base(const acc_t *a, const acc_harmony_t *h)
{
    if (bottom_chosen(a, &a->now))
        return near(anchor_pc(h), a->bottom_note + a->bottom_bass);
    return a->bass_lo + mod12(anchor_pc(h) - a->bass_lo);
}

void acc_set_bottom(acc_t *a, int note)
{
    const acc_harmony_t *h = &a->now;
    int8_t rel[12];
    int root = h->chord_root % 12, n, i, first, pc;
    a->walk_dirty = 1;
    a->walk_next = -1;
    if (note < 0) {
        a->bottom = ACC_BOTTOM_NONE;
        return;
    }
    pc = note % 12;
    a->bottom = ACC_BOTTOM_PC;
    a->bottom_val = (uint8_t)pc;
    a->bottom_note = a->bottom_ref = (int16_t)note;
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

void acc_seed(acc_t *a, uint32_t seed) { a->rng = seed; }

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
    a->bass_lo = 36;                     /* C2..B2 */
    a->chord_lo = 48;
    a->chord_hi = 72;
    a->bottom_bass = -12;
    a->bass_note = a->last_bass = a->walk_next = -1;
    a->walk_dirty = 1;
    a->rng = 1;
}

void acc_set_harmony(acc_t *a, const acc_harmony_t *h, const acc_harmony_t *next)
{
    a->pending = *h;
    a->has_pending = 1;
    a->has_next = next != 0;
    if (next)
        a->next = *next;
}

void acc_set_next(acc_t *a, const acc_harmony_t *next)
{
    a->has_next = next != 0;
    if (next)
        a->next = *next;
    a->walk_dirty = 1;                   /* (a walk aims again from where it is) */
}

void acc_stop(acc_t *a)
{
    bass_off(a);
    chord_off(a);
    drums_off(a);
    a->pos[0] = a->pos[1] = a->pos[2] = 0;
    a->cnt[0] = a->cnt[1] = a->cnt[2] = 0;
    a->barno[0] = a->barno[1] = a->barno[2] = 0;
    a->fill = 0;
    a->played = 0;
    a->lfill[0] = a->lfill[1] = 0;
    a->bass_hits = 0;
    a->contour_i = 0;
    a->last_bass = a->walk_next = -1;
    a->walk_dirty = 1;
    a->pgo = a->pon = a->plast = a->placed = a->fed = 0;
}

void acc_set_style(acc_t *a, const acc_style_t *style)
{
    acc_stop(a);
    a->style = style;
    a->chroma = style->chroma;
}

static unsigned bar_of(const acc_t *a, unsigned layer);

unsigned acc_step_in(unsigned step, unsigned from_spb, unsigned to_spb)
{
    if (!from_spb || !to_spb)
        return step;
    return step / from_spb * to_spb + (step % from_spb * to_spb + from_spb - 1u) / from_spb;
}

void acc_change_style(acc_t *a, const acc_style_t *style)
{
    const acc_style_t *o = a->style;
    unsigned l, i, os, ns;
    if (!style || !o || style == o)
        return;
    os = o->steps_per_beat;
    ns = style->steps_per_beat;
    bass_off(a);
    chord_off(a);
    drums_off(a);
    a->bass_left = a->chord_left = 0;
    a->g_bass = a->g_chord = 0;          /* (in a group: what its earlier steps began is the old style's) */
    for (i = 0; i < ACC_UDRUMS; i++)
        a->g_drum[i] = 0;
    for (l = 0; l < 3u; l++)             /* a bar given in whole beats stays that many beats; one with a half beat
                                          * at its end (7/8) keeps it where the new grid has a step there */
        if (a->bar[l] && (a->bar[l] % os == 0u || (2u * a->bar[l] % os == 0u && ns % 2u == 0u))) {
            unsigned nb = a->bar[l] * ns / os;
            a->bar[l] = (uint8_t)(nb > ACC_MAX_STEPS ? ACC_MAX_STEPS : nb);
        }
    a->style = style;
    a->fed = 0;
    for (l = 0; l < 3u; l++) {
        const unsigned own = bar_of(a, l);
        a->pos[l] = (uint8_t)(acc_step_in(a->pos[l], os, ns) % own);
        a->pbase[l] = (uint8_t)(acc_step_in(a->pbase[l], os, ns) % own);
        a->cnt[l] = a->barno[l] * style->steps + a->pos[l] % style->steps;
    }
    a->chroma = style->chroma;
    a->walk_dirty = 1;
    a->walk_next = -1;
    a->bass_was = 0;                     /* (the roles' list is found again by the hit's place) */
}

/* a->now is new (it was `was`): what no longer belongs is let go. A chord held then, between its rhythm's hits, is
 * struck again as the new chord on the chords' next step, for the time the old one had left, so the change is heard
 * at once and not at the pattern's next hit; a bass note let go because the new harmony does not have it is taken
 * again as the new bottom note on the bass's next step (a->restrike). A hit written on that step is played as
 * written, once. */
static void harmony_took(acc_t *a, const acc_harmony_t *was)
{
    uint8_t i;
    if (a->chord_on && a->now.chord && (was->chord != a->now.chord || was->chord_root != a->now.chord_root
                                        || was->bass_pc != a->now.bass_pc))
        a->restrike |= 2u;
    if (a->bottom == ACC_BOTTOM_TONE && a->now.chord)    /* the same tone on the bottom, as near the note chosen as it can be */
        a->bottom_note = (int16_t)clamp_note(near(acc_bottom_pc(a, &a->now), a->bottom_ref));
    a->walk_dirty = 1;
    if (a->bass_note >= 0 && !((a->now.chord | a->now.scale) >> (a->bass_note % 12) & 1u)) {
        a->restrike |= 1u;
        a->rs_left = a->bass_left;
        bass_off(a);
    }
    for (i = 0; i < a->chord_n; i++)
        if ((a->chord_on >> i & 1u) && !(a->now.chord >> (a->chord_notes[i] % 12) & 1u)) {
            a->emit(a->user, ACC_PART_CHORD, a->chord_notes[i], 0, 0);
            a->chord_on &= (uint8_t)~(1u << i);
        }
}

/* ------------------------------------------------------- the walking bass --- */
static uint32_t rnd(acc_t *a)
{
    a->rng = a->rng * 1664525u + 1013904223u;
    return a->rng >> 16;
}

static int mask_step(uint16_t mask, int from, int up)   /* the set's next note above (below) `from`; none: a semitone */
{
    int d;
    for (d = 1; d <= 12; d++)
        if (mask >> mod12(up ? from + d : from - d) & 1u)
            return up ? from + d : from - d;
    return up ? from + 1 : from - 1;
}

int acc_recipe(int recipe, int t, uint16_t scale, int *out)
{
    int ls = mask_step(scale, t, 0), us = mask_step(scale, t, 1);
    switch (recipe) {
    case ACC_R_LOWER_CHROMATIC: out[0] = t - 1; return 1;
    case ACC_R_UPPER_CHROMATIC: out[0] = t + 1; return 1;
    case ACC_R_LOWER_DOMINANT: out[0] = t - 5; return 1;
    case ACC_R_UPPER_DOMINANT: out[0] = t + 7; return 1;
    case ACC_R_LOWER_SCALAR: out[0] = ls; return scale ? 1 : 0;
    case ACC_R_UPPER_SCALAR: out[0] = us; return scale ? 1 : 0;
    case ACC_R_DOUBLE_LOWER_CHROMATIC: out[0] = t - 2; out[1] = t - 1; return 2;
    case ACC_R_DOUBLE_UPPER_CHROMATIC: out[0] = t + 2; out[1] = t + 1; return 2;
    case ACC_R_LOWER_CHROMATIC_UPPER_SCALAR: out[0] = t - 1; out[1] = us; return scale ? 2 : 0;
    case ACC_R_UPPER_SCALAR_LOWER_CHROMATIC: out[0] = us; out[1] = t - 1; return scale ? 2 : 0;
    case ACC_R_LOWER_SCALAR_UPPER_CHROMATIC: out[0] = ls; out[1] = t + 1; return scale ? 2 : 0;
    case ACC_R_LOWER_CHROMATIC_UPPER_CHROMATIC: out[0] = t - 1; out[1] = t + 1; return 2;
    case ACC_R_UPPER_CHROMATIC_LOWER_CHROMATIC: out[0] = t + 1; out[1] = t - 1; return 2;
    default: return 0;
    }
}

int acc_recipe_allowed(int recipe, int chroma, int target, const acc_harmony_t *h)
{
    uint16_t in = (uint16_t)(h->scale | h->chord);
    if (recipe < 0 || recipe >= ACC_NRECIPES)
        return 0;
    if (chroma == ACC_CHROMA_FULL)
        return 1;
    switch (recipe) {
    case ACC_R_LOWER_SCALAR:
    case ACC_R_UPPER_SCALAR:
        return 1;
    case ACC_R_LOWER_DOMINANT:
    case ACC_R_UPPER_DOMINANT:
        return in >> mod12(target + 7) & 1u;
    case ACC_R_LOWER_CHROMATIC:
    case ACC_R_DOUBLE_LOWER_CHROMATIC:
    case ACC_R_LOWER_CHROMATIC_UPPER_SCALAR:
    case ACC_R_UPPER_SCALAR_LOWER_CHROMATIC:
        return chroma == ACC_CHROMA_LIGHT;
    default:
        return 0;                        /* a semitone from above: FULL only */
    }
}

/* A layer's bar in steps: the style's, or the length it was given (acc_set_bar) */
static unsigned bar_of(const acc_t *a, unsigned layer)
{
    return a->bar[layer] ? a->bar[layer] : a->style->steps;
}

/* A layer's next step. Its count, which the rows are read by, is the step of the style's bar it stands for: bar
 * after bar of the style's length as written, so a row longer than a bar (a clave over two, a line over four) takes
 * a bar of it at a time. In a bar cut short the end of the style's bar is never reached; in a longer one the steps
 * past the style's bar go round to the bar's own start (step % the style's steps), so beat 1 always starts it. */
static void advance(acc_t *a, unsigned layer)
{
    const unsigned s = a->style->steps;
    a->pos[layer] = (uint8_t)((a->pos[layer] + 1u) % bar_of(a, layer));
    if (!a->pos[layer])
        a->barno[layer]++;
    a->cnt[layer] = a->barno[layer] * s + a->pos[layer] % s;
}

void acc_set_bar(acc_t *a, unsigned layers, unsigned steps)
{
    unsigned l;
    steps = steps > ACC_MAX_STEPS ? ACC_MAX_STEPS : steps;
    for (l = 0; l < 3u; l++)
        if (layers >> l & 1u) {
            a->bar[l] = (uint8_t)steps;
            a->pos[l] = (uint8_t)(a->pos[l] % bar_of(a, l));   /* (a bar made shorter in its middle: within it) */
        }
    a->walk_dirty = 1;
}

static int walk_hit(const acc_t *a, unsigned step)   /* the walk's rhythm on the bar's step: 0, 1, or 2 */
{
    const acc_style_t *s = a->style;
    const char *r = s->bass ? s->bass->rhythm : 0;
    unsigned n = pat_len(r), i, hits = 0;
    for (i = 0; n && i < s->steps; i++)
        hits += hit(r, i % n) != 0;
    if (hits < (unsigned)(s->steps / s->steps_per_beat))     /* fewer than a note a beat: it walks in beats */
        return step % s->steps_per_beat ? 0 : step ? 1 : 2;
    return hit(r, step % s->steps % n);  /* (a bar longer than the style's goes on from the rhythm's start) */
}

/* The rhythm the walk's notes go on, on the bar's step: its own (walk_hit), or with ACC_MOVE_WALK the rhythm of the
 * line chosen (a->walk_for), which then says when and how long while the walk says what. */
static int walk_on(const acc_t *a, unsigned step)
{
    const acc_style_t *s = a->style;
    if (!a->walk_for)
        return walk_hit(a, step);
    return row_hit(a->walk_for->rhythm, a->barno[0] * s->steps + step % s->steps, a->walk_f);
}

static int fold(int n, int lo, int hi)
{
    while (n > hi)
        n -= 12;
    while (n < lo)
        n += 12;
    return n;
}

int acc_contour_note(const acc_harmony_t *h, int c, int last, int base, int move, int on_beat)
{
    uint16_t all = (uint16_t)(h->scale | h->chord), set;
    int n;
    if (last < 0)
        return clamp_note(base);
    if (c == 's') {                      /* the note before, or its nearest neighbour in a harmony that left it out */
        int up, dn;
        n = last;
        if (all && !(all >> mod12(n) & 1u)) {
            up = mask_step(all, n, 1);
            dn = mask_step(all, n, 0);
            n = up - n <= n - dn ? up : dn;
        }
    } else {
        set = move == ACC_MOVE_CHORD || (move == ACC_MOVE_MIXED && on_beat) ? h->chord : all;
        if (!set)
            set = all;
        n = mask_step(set, last, c == 'u');
    }
    if (n > base + 12)                   /* (the fold: within an octave of the bottom note, either side) */
        n -= 12;
    else if (n < base - 12)
        n += 12;
    return clamp_note(n);
}

/* the bar's line from step `from` on, into a->walk: see accomp.h */
static void walk_plan(acc_t *a, unsigned from, const acc_harmony_t *now, const acc_harmony_t *tgt)
{
    const acc_style_t *s = a->style;
    uint8_t hs[ACC_MAX_STEPS];
    uint16_t in = (uint16_t)(now->scale | now->chord);
    int n = 0, i, i0, m = -1, k = 0, ap[2] = {0, 0}, entry = 1;
    int base = bass_base(a, now), lo = base - 5, hi = base + 16, pc0 = anchor_pc(now);
    int cur = a->last_bass >= 0 ? a->last_bass : base, t0, tm = -1, tend;
    const unsigned bar = bar_of(a, 0);   /* (the bass's bar: the style's, or the length it was given) */
    int beats = (int)bar / s->steps_per_beat;
    unsigned st;
    for (st = 0; st < bar; st++) {
        if (st >= from)
            a->walk[st] = 0xFF;
        if (walk_on(a, st))
            hs[n++] = (uint8_t)st;
    }
    for (i0 = 0; i0 < n && hs[i0] < from; i0++)
        ;
    if (i0 >= n)
        return;
    t0 = a->walk_next >= 0 && a->walk_next % 12 == pc0 ? a->walk_next : fold(near(pc0, cur), lo, hi);
    if (beats >= 4 && beats % 2 == 0 && n >= 4) {            /* the strong beat in the middle: another chord tone */
        int8_t rel[12];
        int c = rel_above(now->chord ? now->chord : now->scale, pc0, rel), pick, ref = i0 == 0 ? t0 : cur;
        for (m = 0; m < n && hs[m] < bar / 2u; m++)
            ;
        if (m >= n || m == 0 || c < 2)
            m = -1;
        else {
            pick = now->chord ? 1 + (int)(rnd(a) % (uint32_t)(c - 1)) : c > 4 ? (rnd(a) & 1u ? 2 : 4) : 1;
            tm = fold(near(pc0 + rel[pick], ref), lo, hi);
        }
    }
    tend = near(anchor_pc(tgt ? tgt : now), m >= i0 && m >= 0 ? tm : i0 == 0 ? t0 : cur);
    if (tend - base > 9)                                     /* back toward the middle of the register */
        tend -= 12;
    else if (base - tend > 9)
        tend += 12;
    a->walk_next = (int16_t)tend;
    for (i = i0; i < n; i++) {
        int note;
        if (i == 0) {
            note = t0;
            entry = 1;
        } else if (i == m) {
            note = tm;
            entry = 1;
        } else {
            int j = m > i ? m : n, T = j == m ? tm : tend, r = j - i;
            if (entry) {                                     /* the approach to T: a recipe that fits the notes left */
                int tries;
                entry = 0;
                k = 0;
                for (tries = 0; tries < 12 && !k; tries++) {
                    int rc = (int)(rnd(a) % ACC_NRECIPES), got[2], c = acc_recipe(rc, T, in, got);
                    if (!c || c > r || !acc_recipe_allowed(rc, a->chroma, T, now) || got[0] == cur ||
                        (tries < 4 && r >= 2 && c < 2 && (a->rng >> 8 & 1u)))
                        continue;
                    k = c;
                    ap[0] = got[0];
                    ap[1] = got[1];
                }
            }
            if (r <= k) {
                note = ap[k - r];
            } else {                                         /* walking toward the approach, or the target */
                int goal = k ? ap[0] : T, up = goal > cur || (goal == cur && (rnd(a) & 1u)), gap = goal > cur ? goal - cur : cur - goal;
                note = now->chord && rnd(a) % 4u == 0 ? mask_step(now->chord, cur, up) : mask_step(in, cur, up);
                if (gap && (note > cur ? note - cur : cur - note) >= gap)   /* it would arrive early: a turn */
                    note = mask_step(in, cur, !up);
            }
        }
        note = clamp_note(note);
        a->walk[hs[i]] = (uint8_t)note;
        cur = note;
    }
    /* the rhythm's figures (accomp.h, ACC_WALK_*): in the gaps between the notes just chosen */
    for (st = from; st < bar; st++)
        a->walk_soft[st >> 3] &= (uint8_t)~(1u << (st & 7u));
    if (!a->walk_rhythm || a->walk_for)
        return;
    for (i = i0; i < n; i++) {
        const unsigned at = hs[i], nx = i + 1 < n ? hs[i + 1] : bar, gap = nx - at;
        const int ni = a->walk[at], nn = i + 1 < n ? a->walk[hs[i + 1]] : tend;
        const uint32_t roll = rnd(a) % 16u, kind = rnd(a) % 8u;
        const uint16_t tones = now->chord ? now->chord : in;
        int x, y;
        if (gap < 2u || roll >= (a->walk_rhythm >= ACC_WALK_BUSY ? 8u : 4u) || ni == 0xFF)
            continue;
        if (kind < 3u) {                                     /* a skip */
            if (in >> mod12(ni) & 1u) {
                a->walk[nx - 1u] = (uint8_t)ni;
                a->walk_soft[(nx - 1u) >> 3] |= (uint8_t)(1u << ((nx - 1u) & 7u));
            }
        } else if (kind < 5u) {                              /* two for one */
            x = mask_step(in, ni, nn >= ni);
            if (x == nn)
                x = mask_step(in, ni, nn < ni);
            if (in)
                a->walk[s->steps_per_beat == 3 ? nx - 1u : at + gap / 2u] = (uint8_t)clamp_note(x);
        } else if (kind < 6u && s->steps_per_beat == 3 && gap == 3u) {   /* a triplet drop */
            x = mask_step(tones, ni, 0);
            y = mask_step(tones, x, 0);
            if (y < lo - 7) {                                /* (no room under it: up through the chord) */
                x = mask_step(tones, ni, 1);
                y = mask_step(tones, x, 1);
            }
            if (tones) {
                a->walk[at + 1u] = (uint8_t)clamp_note(x);
                a->walk[at + 2u] = (uint8_t)clamp_note(y);
            }
        } else if (i + 2 < n && i + 1 != m) {                /* a long note */
            a->walk[hs[i + 1]] = 0xFF;
            i++;
        }
    }
}

void acc_step(acc_t *a) { acc_step_layers(a, ACC_L_ALL); }

int acc_fill_played(acc_t *a, const acc_played_t *p, int grid, int join)
{
    const unsigned bar = bar_of(a, 2), len = (unsigned)p->beats * p->steps_per_beat;
    unsigned to = bar - a->pos[2];       /* steps to the bar line */
    if (p->steps_per_beat != a->style->steps_per_beat || !a->late || a->pon & ACC_L_DRUM)
        return -1;
    while (to < len)
        to += bar;
    a->fill = 0;
    a->lfill[0] = a->lfill[1] = 0;
    a->played = p;
    a->pl_wait = (uint8_t)(to - len);
    a->pl_at = a->pl_fed = 0;
    a->pl_grid = (uint8_t)(grid != 0);
    if (join && len == bar && a->style->fillp[join - 1].bass) {
        a->lfill_i = (uint8_t)(join - 1);
        a->lfill[0] = a->lfill[1] = 2;
    }
    return a->pl_wait;
}

void acc_fill(acc_t *a)
{
    const acc_style_t *s = a->style;
    if (!s->fill[0][0].rhythm)
        return;
    if (a->pon & ACC_L_DRUM)             /* placed by beats (acc_poly_step): the bar's last beat is the new grid's */
        a->fill = (uint8_t)(a->plast ? 2 : 1);
    else
        a->fill = (uint8_t)(a->pos[2] == 0 || a->pos[2] + s->steps_per_beat >= bar_of(a, 2) ? 2 : 1);
    a->lfill_i = (uint8_t)(s->fill[a->fill_i % ACC_FILLS][0].rhythm ? a->fill_i % ACC_FILLS : 0);
    a->lfill[0] = a->lfill[1] = a->fill; /* the bass and the chords with the drums; a layer at its bar's start waits */
    if (a->fill == 1 && a->pos[0] == 0)  /* (for its first step to begin it) */
        a->lfill[0] = 2;
    if (a->fill == 1 && a->pos[1] == 0)
        a->lfill[1] = 2;
}

/* the bass's note for the fill figure's hit h on its bar's step: accomp.h, acc_fillpart_t. *len: the steps it lasts
 * (to the figure's next hit, or the bar's end) */
static int fill_bass(const acc_t *a, const acc_fillpart_t *fp, unsigned step, int h, const acc_harmony_t *now,
                     const acc_harmony_t *tgt, int *len)
{
    const unsigned bar = bar_of(a, 0), n = pat_len(fp->bass);
    const uint16_t in = (uint16_t)(now->scale | now->chord);
    int base = bass_base(a, now), r = 0, to_accent = 0, T, note, k, card = 0, up = fp->fig == ACC_FIG_UP;
    unsigned st;
    *len = 0;
    for (st = step + 1u; st < bar; st++) {
        int x = hit(fp->bass, st % n);
        if (x && !*len)
            *len = (int)(st - step);
        if (x > 1) {
            to_accent = 1;
            break;
        }
        r += x != 0;                     /* the run's notes after this one */
    }
    if (!*len)
        *len = (int)(bar - step);
    if (h > 1 || fp->fig == ACC_FIG_HITS)
        return clamp_note(base);
    if (fp->fig == ACC_FIG_OCTAVES)
        return clamp_note(base + 12);
    T = to_accent ? base : near(anchor_pc(tgt ? tgt : now), base);
    if (r == 0 && (a->chroma == ACC_CHROMA_FULL || (a->chroma == ACC_CHROMA_LIGHT && up)))
        return clamp_note(up ? T - 1 : T + 1);
    for (k = 0; k < 12; k++)
        card += in >> k & 1u;
    for (note = T, k = card ? r % card : r; k >= 0; k--)   /* (a run longer than the scale begins again an octave off) */
        note = mask_step(in, note, !up);
    return clamp_note(note);
}

static const acc_fillpart_t *fill_part(acc_t *a, unsigned layer)   /* the layer's figure, when a fill has it now */
{
    const acc_fillpart_t *fp = &a->style->fillp[a->lfill_i % ACC_FILLS];
    if (a->pos[layer] == 0 && a->lfill[layer])           /* its bar begins: the one waiting starts, the one playing is over */
        a->lfill[layer] = (uint8_t)(a->lfill[layer] == 2 ? 1 : 0);
    if (a->lfill[layer] != 1 || !(layer ? fp->chord : fp->bass)) {
        if (a->lfill[layer] == 1)
            a->lfill[layer] = 0;
        return 0;
    }
    return fp;
}

void acc_take_harmony(acc_t *a, unsigned strike)
{
    acc_harmony_t now;
    uint8_t i;
    if (!a->has_pending)
        return;
    {
        const acc_harmony_t was = a->now;
        a->now = a->pending;
        a->has_pending = 0;
        a->takes++;
        harmony_took(a, &was);
    }
    now = with_bottom(a, &a->now);
    if ((a->restrike & 1u) && (strike & ACC_L_BASS) && a->lfill[0] != 1) {
        const int note = clamp_note(bass_base(a, &now));
        a->bass_note = a->last_bass = (int16_t)note;    /* (harmony_took let the old one go) */
        a->bass_left = a->rs_left;       /* for what it had left: the steps still count it down */
        a->emit(a->user, ACC_PART_BASS, (uint8_t)note, 90, 1);
        a->restrike &= (uint8_t)~1u;
    }
    if ((a->restrike & 2u) && (strike & ACC_L_CHORD) && a->lfill[1] != 1) {
        uint8_t v[ACC_MAX_CHORD];
        const uint8_t left = a->chord_left;
        int n, max = a->chord_voices > ACC_MAX_CHORD ? ACC_MAX_CHORD : a->chord_voices;
        if (bottom_chosen(a, &a->now))
            n = acc_voice_from(&now, a->bottom_note, v, max);
        else
            n = acc_voice_chord(&now, a->chord_notes, a->chord_n, v, max, a->chord_lo, a->chord_hi);
        chord_off(a);
        if (n > 0) {
            a->chord_n = (uint8_t)n;
            for (i = 0; i < a->chord_n; i++) {
                a->chord_notes[i] = v[i];
                a->chord_on |= (uint8_t)(1u << i);
                a->emit(a->user, ACC_PART_CHORD, v[i], 80, 1);
            }
            a->chord_left = left;
        }
        a->restrike &= (uint8_t)~2u;
    }
}

void acc_step_layers(acc_t *a, unsigned layers)
{
    const acc_style_t *s = a->style;
    const acc_bass_t *b = a->bass && (a->bass->walk || acc_fit(s, a->bass->steps_per_beat)) ? a->bass : s->bass;
    const acc_pat_t *cpat = a->chord_pat && a->chord_pat->rhythm && acc_fit(s, a->chord_pat->steps_per_beat)
                            ? a->chord_pat : 0;
    acc_harmony_t now, tgt;
    const acc_harmony_t *target = 0;
    uint8_t i;
    int h, f, note = -1, blen = -1, rs_chord = -1, bvel = 0;
    const acc_fillpart_t *fp;
    const unsigned lead = layers & ACC_L_BASS ? 0 : layers & ACC_L_CHORD ? 1 : 2;
    const uint8_t step = a->pos[0];          /* the bass's place: its steps and its rows */
    const uint32_t tick = row_tick(a, 0);
    if (!(layers & ACC_L_ALL))
        return;
    if (a->has_pending && (a->change == ACC_CHANGE_STEP || a->pos[lead] == 0 ||
                           (a->change == ACC_CHANGE_BEAT && a->pos[lead] % s->steps_per_beat == 0))) {
        const acc_harmony_t was = a->now;
        a->now = a->pending;
        a->has_pending = 0;
        a->takes++;
        harmony_took(a, &was);
    }
    now = with_bottom(a, &a->now);
    /* what an approach note aims at: a harmony waiting to take effect, else the one announced after this, else this */
    if (a->has_pending || a->has_next) {
        tgt = with_bottom(a, a->has_pending ? &a->pending : &a->next);
        target = &tgt;
    }

    if (!(layers & ACC_L_BASS))
        goto chords;
    if (a->bass_left && !a->g_bass && --a->bass_left == 0)   /* (a note begun in this group lasts past it) */
        bass_off(a);
    if ((a->restrike & 1u) && a->rs_left && --a->rs_left == 0)   /* (the note let go would have ended here) */
        a->restrike &= (uint8_t)~1u;
    if ((fp = fill_part(a, 0u)) != 0) {  /* a fill-in: its figure in place of the line */
        f = 1;
        h = row_hit(fp->bass, step, 1);
        if (h)
            note = fill_bass(a, fp, step, h, &now, target, &blen);
        a->walk_dirty = 1;               /* (a walk takes up again from where the figure leaves it) */
    } else if (b && (b->walk || a->move == ACC_MOVE_WALK)) {
        /* the walk, on its own rhythm or (ACC_MOVE_WALK) on the rhythm of the line chosen */
        const acc_bass_t *on = b->walk ? 0 : b;
        f = !on || b == s->bass ? 1 : acc_fit(s, b->steps_per_beat);
        if (on != a->walk_for || (on && f != a->walk_f) || a->move != a->move_was) {
            a->walk_for = on;
            a->walk_f = (uint8_t)f;
            a->move_was = a->move;
            a->walk_dirty = 1;
        }
        if (step == 0 || a->walk_dirty) {
            walk_plan(a, step, &now, target);
            a->walk_dirty = 0;
        }
        h = walk_on(a, step);
        if (a->walk[step] != 0xFF) {     /* (a figure's note may fall between the rhythm's hits, and a hit may be
                                          * passed over for a long note) */
            note = a->walk[step];
            if (!h)
                h = 1;
            if (a->walk_soft[step >> 3] >> (step & 7u) & 1u)
                bvel = 58;
            else if (a->walk_rhythm && !on && h == 1 && bar_of(a, 0) == 4u * s->steps_per_beat
                     && step % (2u * s->steps_per_beat) == s->steps_per_beat)
                bvel = 98;               /* (the second and fourth beats lean) */
        } else
            h = 0;
    } else if (b) {
        f = b == s->bass ? 1 : acc_fit(s, b->steps_per_beat);
        h = row_hit(b->rhythm, tick, f);
        if (h && b->contour) {
            /* its letter is the hit's own: the hits of the rhythm before this one, counted (so the shape stays on
             * its rhythm when a bar is cut short, or goes round to its start) */
            unsigned n = pat_len(b->contour), at = (unsigned)(tick / (uint32_t)f % pat_len(b->rhythm)), k = 0, q;
            for (q = 0; q < at; q++)
                k += hit(b->rhythm, q) != 0;
            k = n ? k % n : 0;
            note = acc_contour_note(&now, b->contour[k], k ? a->last_bass : -1, bass_base(a, &now), a->move,
                                    step % s->steps_per_beat == 0);
            a->contour_i = (uint16_t)(k + 1u);
        } else if (h && b->nroles) {
            const acc_role_t *r;
            if (a->placed || b != a->bass_was) {   /* placed by beats, or another line (or style) since the last
                                                    * hit: the role is the hit's own, by its place in the rhythm */
                unsigned n = pat_len(b->rhythm), at = (unsigned)(tick / (uint32_t)f % n), k = 0, per = 0, q;
                for (q = 0; q < n; q++) {
                    per += hit(b->rhythm, q) != 0;
                    k += q < at && hit(b->rhythm, q) != 0;
                }
                a->bass_hits = (uint32_t)(tick / (uint32_t)f / n) * per + k;
            }
            a->bass_was = b;
            r = b->len & ACC_PER_STEP ? &b->roles[tick / (uint32_t)f % pat_len(b->rhythm) % b->nroles]
                            : &b->roles[a->bass_hits++ % b->nroles];
            int base = bass_base(a, &now);
            note = role_note(&now, r->role, r->deg, a->chroma, base, near(anchor_pc(target ? target : &now), base),
                             a->last_bass);
            if (note >= 0)
                note = clamp_note(note + 12 * r->oct);
            else
                bass_off(a);             /* a rest in the list: silence from here */
        }
    } else {
        h = f = 0;
    }
    if ((a->restrike & 1u) && !fp && !(h && note >= 0) && !a->g_bass) {   /* the note the new harmony let go:
                                                                           * its bottom note, for what was left */
        h = 1;
        note = clamp_note(bass_base(a, &now));
        blen = a->rs_left;
    }
    a->restrike &= (uint8_t)~1u;
    if (h && note >= 0 && a->g_bass) {       /* a group has its bass note: this one is passed over */
        a->last_bass = (int16_t)note;
        if (h > 1)
            a->g_bass = 108;
    } else if (h && note >= 0) {
        bass_off(a);
        if (a->turn)
            chord_off(a);
        a->bass_note = a->last_bass = (int16_t)note;
        a->bass_left = (uint8_t)(blen >= 0 ? blen : !b || b->walk ? 0 : (b->len & 0x7F) * f);
        if (a->grp)
            a->g_bass = (uint8_t)(h > 1 ? 108 : bvel ? bvel : 90);   /* (sounded when the group is whole) */
        else
            a->emit(a->user, ACC_PART_BASS, (uint8_t)note, (uint8_t)(h > 1 ? 108 : bvel ? bvel : 90), 1);
    }

    advance(a, 0u);

chords:
    if (!(layers & ACC_L_CHORD))
        goto drums;
    {
        int left = -1;                   /* a chord to strike again: the steps the one held had left (0: to the next hit) */
        if (a->chord_left && !a->g_chord && --a->chord_left == 0) {
            chord_off(a);
            a->restrike &= (uint8_t)~2u; /* (it ends here anyway) */
        }
        if (a->restrike & 2u)
            left = a->chord_left;
        a->restrike &= (uint8_t)~2u;
        rs_chord = left;
    }
    if ((fp = fill_part(a, 1u)) != 0) {  /* a fill-in: its figure in place of the rhythm */
        h = row_hit(fp->chord, a->pos[1], 1);
        if (!h && a->pos[1] == 0)
            chord_off(a);                /* (a figure that begins with a rest) */
    } else {
        h = cpat ? row_hit(cpat->rhythm, row_tick(a, 1), acc_fit(s, cpat->steps_per_beat))
                 : row_hit(s->chord, row_tick(a, 1), 1);
        if (h)
            rs_chord = -1;               /* (a written hit: played as written) */
        else if (rs_chord >= 0 && !a->g_chord)
            h = 1;
    }
    if (h && a->g_chord) {
        if (h > 1)
            a->g_chord = 105;
    } else if (h) {
        uint8_t v[ACC_MAX_CHORD];
        int n, max = a->chord_voices > ACC_MAX_CHORD ? ACC_MAX_CHORD : a->chord_voices;
        if (bottom_chosen(a, &a->now))
            n = acc_voice_from(&now, a->bottom_note, v, max);
        else
            n = acc_voice_chord(&now, a->chord_notes, a->chord_n, v, max, a->chord_lo, a->chord_hi);
        chord_off(a);
        if (a->turn && n > 0)
            bass_off(a);
        if (n > 0) {
            a->chord_n = (uint8_t)n;
            for (i = 0; i < a->chord_n; i++) {
                a->chord_notes[i] = v[i];
                a->chord_on |= (uint8_t)(1u << i);
                if (!a->grp)
                    a->emit(a->user, ACC_PART_CHORD, v[i], h > 1 ? 105 : 80, 1);
            }
            if (a->grp)
                a->g_chord = (uint8_t)(h > 1 ? 105 : 80);
            a->chord_left = (uint8_t)(rs_chord >= 0 && !fp ? rs_chord : fp ? fp->chord_len : s->chord_len);
        }
    }

    advance(a, 1u);

drums:
    if (!(layers & ACC_L_DRUM))
        return;
    drums_off(a);
    if (a->pos[2] == 0 && a->fill) {     /* a bar begins: the fill waiting starts, the one playing is over */
        if (a->fill == 1)
            a->fill_i++;
        a->fill = (uint8_t)(a->fill == 2 ? 1 : 0);
    }
    {
        const acc_drum_t *rows = s->drum;
        uint8_t nrows = ACC_DRUMS;
        int uf = 1, own, asplayed, filled;
        if (a->played && (a->grp || a->placed || a->played->steps_per_beat != s->steps_per_beat))
            a->played = 0;               /* (the grid is no longer its own) */
        filled = a->played && !a->pl_wait;
        own = a->udrum && acc_fit(s, a->udrum_spb) != 0;
        asplayed = a->feel && a->late && !a->grp && !own;
        if (filled) {
            if (!a->pl_fed)              /* (it begins now: nothing was given on the step before) */
                played_hits(a, 1, 0);
            played_hits(a, 0, 0);
        }
        if (asplayed && a->fill != 1 && !filled) {
            const unsigned at = row_tick(a, 2) % (2u * s->steps);
            if (a->fed != at + 1u)       /* (the start, or a change: there was no step before to give them on) */
                feel_hits(a, at, 1, 0);
            feel_hits(a, at, 0, 0);
        }
        if (a->fill == 1)
            rows = s->fill[a->fill_i % ACC_FILLS][0].rhythm ? s->fill[a->fill_i % ACC_FILLS] : s->fill[0];
        else if (a->udrum && (uf = acc_fit(s, a->udrum_spb)) != 0) {   /* the player's own pattern */
            rows = a->udrum;
            nrows = a->udrum_n > ACC_UDRUMS ? ACC_UDRUMS : a->udrum_n;
        } else
            uf = 1;
        if (filled || (asplayed && a->fill != 1))
            nrows = 0;
        for (i = 0; i < nrows; i++)
            if ((h = row_hit(rows[i].rhythm, a->fill == 1 ? a->pos[2] : row_tick(a, 2), uf)) != 0) {
                uint8_t v = h == 3 ? 45 : h == 2 ? 120 : 90;
                if (!a->grp)
                    a->emit(a->user, ACC_PART_DRUM, rows[i].sound, v, 1);
                else if (a->g_drum[i] < v)
                    a->g_drum[i] = v;
                a->drum_on |= (uint16_t)(1u << i);
                a->drum_note[i] = rows[i].sound;
            }
        advance(a, 2u);
        a->fed = 0;
        if (a->played) {
            if (a->pl_wait)
                a->pl_wait--;
            else if (++a->pl_at == a->played->beats * a->played->steps_per_beat)
                a->played = 0;
            a->pl_fed = a->played && !a->pl_wait;
            if (a->pl_fed)
                played_hits(a, 1, 128);
        }
        if (asplayed && !a->placed && !(a->played && !a->pl_wait) && (a->pos[2] ? a->fill != 1 : a->fill != 2)) {   /* the next step's early hits */
            const unsigned at = row_tick(a, 2) % (2u * s->steps);
            feel_hits(a, at, 1, 128);
            a->fed = (uint8_t)(at + 1u);
        }
    }
}

unsigned acc_poly_beat(unsigned j, unsigned n, unsigned m, unsigned beats)
{
    unsigned o;
    if (!n || !m || !beats || n % m == 0u)
        return j;                        /* k times as fast (or as it is): the pattern goes on */
    o = m % n == 0u ? j : (2u * j * m + n - 1u) / (2u * n);
    return o < beats ? o : beats - 1u;
}

void acc_poly_step(acc_t *a, unsigned layers, unsigned s, unsigned n, unsigned m, unsigned bar)
{
    const acc_style_t *st = a->style;
    const acc_bass_t *b = a->bass && (a->bass->walk || acc_fit(st, a->bass->steps_per_beat)) ? a->bass : st->bass;
    const unsigned spb = st->steps_per_beat;
    unsigned l, whole, total;
    layers &= ACC_L_ALL;
    if (!layers || !n || !m || !bar)
        return;
    whole = n % m == 0u;
    total = (bar * n + m - 1u) / m;      /* the bar's steps on the new grid, a part of one counted */
    for (l = 0; l < 3u; l++) {
        const unsigned own = bar_of(a, l);
        unsigned p;
        if (!(layers >> l & 1u))
            continue;
        if (!(a->pgo >> l & 1u)) {       /* its first: from where it stands */
            a->pgo |= (uint8_t)(1u << l);
            a->pbase[l] = a->pos[l];
            a->pbarno[l] = a->barno[l];
        } else if (s == 0u) {            /* a bar begins: on by the bar before */
            p = a->pbase[l] + (whole ? bar * (n / m) : bar);
            a->pbarno[l] += p / own;
            a->pbase[l] = (uint8_t)(p % own);
        }
        /* a walking bass with no fill figure on now: the new grid's steps as they come, a bar of them */
        if (l == 0u && b && b->walk && !whole && total <= ACC_MAX_STEPS
            && !(s == 0u ? a->lfill[0] == 2 : a->lfill[0] == 1)) {
            const uint8_t keep = a->bar[0];
            a->bar[0] = (uint8_t)total;
            a->pos[0] = (uint8_t)(s % total);
            a->barno[0] = a->pbarno[0];
            a->cnt[0] = a->barno[0] * st->steps + a->pos[0] % st->steps;
            a->placed = 1;
            acc_step_layers(a, ACC_L_BASS);
            a->placed = 0;
            a->bar[0] = keep;
            continue;
        }
        p = a->pbase[l] + acc_poly_beat(s / spb, n, m, bar / spb) * spb + s % spb;
        a->pos[l] = (uint8_t)(p % own);
        a->barno[l] = a->pbarno[l] + p / own;
        a->cnt[l] = a->barno[l] * st->steps + a->pos[l] % st->steps;
        a->placed = 1;
        acc_step_layers(a, 1u << l);
        a->placed = 0;
    }
    if (whole) {
        a->pon &= (uint8_t)~layers;
    } else {
        a->pon |= (uint8_t)layers;
        a->plast = (uint8_t)(s + 1u + spb >= total);
    }
}

unsigned acc_regrid(unsigned i, unsigned n, unsigned m)
{
    return m ? (2u * i * n + m - 1u) / (2u * m) : i;   /* i * n / m to the nearest, a half down */
}

void acc_step_group(acc_t *a, unsigned layers, unsigned count)
{
    unsigned k, i;
    if (count < 2u) {
        if (count)
            acc_step_layers(a, layers);
        return;
    }
    a->grp = 1;
    a->g_bass = a->g_chord = 0;
    for (i = 0; i < ACC_UDRUMS; i++)
        a->g_drum[i] = 0;
    for (k = 0; k < count; k++)
        acc_step_layers(a, layers);
    /* what the group began, now that it is whole (a note a later step of it let go is not sounded) */
    if (a->g_bass && a->bass_note >= 0)
        a->emit(a->user, ACC_PART_BASS, (uint8_t)a->bass_note, a->g_bass, 1);
    if (a->g_chord)
        for (i = 0; i < a->chord_n; i++)
            if (a->chord_on >> i & 1u)
                a->emit(a->user, ACC_PART_CHORD, a->chord_notes[i], a->g_chord, 1);
    for (i = 0; i < ACC_UDRUMS; i++)
        if (a->g_drum[i]) {
            a->emit(a->user, ACC_PART_DRUM, a->drum_note[i], a->g_drum[i], 1);
            a->drum_on |= (uint16_t)(1u << i);
        }
    a->grp = a->g_bass = a->g_chord = 0;
    for (i = 0; i < ACC_UDRUMS; i++)
        a->g_drum[i] = 0;
}

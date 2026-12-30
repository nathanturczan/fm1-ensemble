/* SPDX-License-Identifier: MPL-2.0 */
/* accomp: auto-accompaniment from a scale and a chord. Portable C99, no allocation, no platform calls.
 *
 * Lifted from concertmate600/accomp on 2026-12-26 (the scaffold written there for the FM-1 and, later, an ESP32)
 * and extended here: a chosen bottom note (the inversion), chord and drum patterns as text on a grid, notes
 * released when the harmony leaves them. The ideas are in concertmate600/IDEAS_AND_DECISIONS.md section 7 and
 * fm1-ensemble issue #31.
 *
 * Harmony uses the FM-1 firmware's conventions: a pitch-class set is 12 bits, bit 0 = C; a root is 0..11.
 * A bass step names a ROLE (chord tone, scale tone, approach note), not a pitch. The roles are resolved against the
 * harmony when the step sounds, so one pattern fits any chord and scale.
 * Timing is the caller's: call acc_step() once per pattern step, at the rate the tempo gives (a beat is
 * style->steps_per_beat steps). */
#ifndef ACCOMP_H
#define ACCOMP_H
#include <stdint.h>

#define ACC_NO_BASS 0xFFu                /* acc_harmony_t.bass_pc: the bass takes the chord's root */
#define ACC_MAX_CHORD 6                  /* the most chord voices sounded at once */
#define ACC_DRUMS 6                      /* drum rows in a style */
#define ACC_UDRUMS 12                    /* .. and the most in a pattern given in place of a style's (a->udrum) */
#define ACC_FILLS 2                      /* fill-ins a style may have */
#define ACC_MAX_STEPS 64                 /* the longest bar: nine beats of four steps (36), and that bar's steps on
                                          * the grid of a polyrhythm that is not a whole multiple (at 7/4: 63) */

typedef struct {
    uint16_t scale;                      /* pitch classes of the scale */
    uint8_t scale_root;                  /* 0..11; used only when there is no chord */
    uint16_t chord;                      /* pitch classes of the chord; 0: no chord */
    uint8_t chord_root;                  /* 0..11 */
    uint8_t bass_pc;                     /* the bottom note (a slash chord's bass, or the one chosen), or ACC_NO_BASS */
} acc_harmony_t;

enum { ACC_REST, ACC_CHORD, ACC_SCALE, ACC_APPROACH, ACC_TARGET };   /* a note's role */
enum { ACC_CHROMA_OFF, ACC_CHROMA_LIGHT, ACC_CHROMA_FULL };     /* how chromatic approach notes may be */
enum { ACC_CHANGE_STEP, ACC_CHANGE_BEAT, ACC_CHANGE_BAR };      /* when a new harmony takes effect: on the next
                                                                 * step, beat, or bar (sooner: acc_take_harmony) */
enum { ACC_PART_BASS, ACC_PART_CHORD, ACC_PART_DRUM };          /* (a drum's note is the sound its row names) */
enum { ACC_L_BASS = 1, ACC_L_CHORD = 2, ACC_L_DRUM = 4, ACC_L_ALL = 7 };   /* the layers (acc_step_layers) */
enum { ACC_MOVE_MIXED, ACC_MOVE_CHORD, ACC_MOVE_SCALE, ACC_MOVE_WALK };          /* what a contour's step up or down is (below) */
enum { ACC_BOTTOM_NONE, ACC_BOTTOM_TONE, ACC_BOTTOM_PC };       /* the chosen bottom note: none; the n-th chord tone
                                                                 * above the root; a pitch class outside the chord */

 /* One bass note's role.
 * ACC_CHORD:    deg counts chord tones upward from the bottom note (the chord's root unless another is the bass or
 *               was chosen), wrapping round the chord: 0 the bottom note, -1 the chord tone below it.
 * ACC_SCALE:    deg counts scale steps from the bottom note.
 * ACC_APPROACH: a neighbour of the NEXT bottom note (this one if none is known): deg < 0 from below, > 0 from above.
 * ACC_TARGET:   the NEXT bottom note itself (this one if none is known): an anticipation. */
typedef struct {
    uint8_t role;
    int8_t deg;
    uint8_t len;                         /* (acc_bass_note does not read it) */
    uint8_t vel;
} acc_step_t;
typedef struct {
    uint8_t role;
    int8_t deg;
    int8_t oct;                          /* octaves above (below) where the role lands */
} acc_role_t;

/* A rhythm is text, a character a step, read left to right: '0' or '.' no hit, '1' or 'x' a hit, '2' or 'X' an
 * accented one; in a drum row '3' is a ghost note (soft). It is as long as it is written and goes round at that length, whatever the bar's.
 *
 * A bass pattern: WHEN (a rhythm on a grid of steps_per_beat steps a beat) and WHAT (a list of roles), apart. Each
 * hit takes the next role, and the list goes round at its own length: sixteen steps of rhythm against five roles
 * drift against each other (an isorhythm) with nothing more said. */
#define ACC_PER_STEP 0x80u
typedef struct {
    const char *name;
    uint8_t steps_per_beat;              /* the grid the rhythm is written on: 1 beats, 2 eighths, 3 triplets, 4 16ths */
    const char *rhythm;                  /* null with walk: the style's own bass rhythm */
    const acc_role_t *roles;
    uint8_t nroles;
    uint8_t len;                         /* steps of its grid a note lasts; 0: until the next hit. With
                                          * ACC_PER_STEP added the roles are the steps' own: a hit on step k of
                                          * the rhythm takes roles[k] (as many roles as the rhythm is long): a
                                          * pattern the player writes step by step */
    uint8_t walk;                        /* the pitches are worked out as it goes (acc_walk, below), not listed */
    const char *contour;                 /* in place of roles: a letter a hit, 's' the note before again, 'u' a note
                                          * higher, 'd' a note lower (below). As many letters as the rhythm has hits */
} acc_bass_t;

/* A contour bass keeps a line's rhythm and its shape and nothing else: no pitch, no interval, no key. The harmony of
 * the moment decides the notes. The first hit of the rhythm's round is the bottom note. After it, 's' is the note
 * before (moved to the nearest note of the scale or chord if a change of harmony left it outside), and 'u' and 'd'
 * go to the next note above or below the note before: the next chord tone (ACC_MOVE_CHORD), the next step of the
 * scale (ACC_MOVE_SCALE), or, mixed, a chord tone on a hit that falls on a beat and a scale step between beats.
 * The line does not wander: a note more than an octave from the bottom note, either side, is folded an octave back
 * toward it. A contour never asks for a note outside the scale and the chord, whatever the chromatic setting. */

typedef struct {                         /* a chord pattern: a rhythm on a grid */
    const char *name;
    uint8_t steps_per_beat;
    const char *rhythm;
} acc_pat_t;

/* A drum row: a sound (a number the caller gives meaning: it comes back as the note of ACC_PART_DRUM) and its
 * rhythm. */
typedef struct {
    uint8_t sound;
    const char *rhythm;                  /* or null: no row */
} acc_drum_t;

/* What the bass and the chords play during a fill-in, in place of their patterns (and of a line or a rhythm the
 * player chose): a figure a bar long on the style's grid, read by the step of the bar as the drums' fill is.
 * The bass's notes are worked out from the harmony. An accent ('2') is the bottom note of the harmony of the
 * moment. The plain hits ('1') are, by `fig`: a run up (ACC_FIG_UP) or down (ACC_FIG_DOWN) the scale that arrives a
 * step from where it is going, which is the accent after it in the bar, or else the next bar's bottom note (that of
 * the harmony announced, when one is); the bottom note again (ACC_FIG_HITS); or its octave (ACC_FIG_OCTAVES). Where
 * the chromatic setting allows it the run's last note is a semitone from where it is going: under it at LIGHT and
 * FULL, over it at FULL only (as the approach recipes). The chords are voiced as ever, on the figure's rhythm, each
 * lasting chord_len steps (0: until the next hit); a figure that begins a bar with no hit lets the chord before go
 * (a rest, then a push). A null row leaves that layer on its pattern. Each layer's figure ends at its own bar line,
 * where its pattern comes back. */
enum { ACC_FIG_HITS, ACC_FIG_UP, ACC_FIG_DOWN, ACC_FIG_OCTAVES };
typedef struct {
    const char *bass;
    uint8_t fig;                         /* ACC_FIG_* */
    const char *chord;
    uint8_t chord_len;
} acc_fillpart_t;

/* A style: a bar of `steps` steps, steps_per_beat to a beat; its rows are rhythms on that grid, each going round at
 * its own length. A fill-in is drum rows for one bar, read by the step of the bar (fill[1] may be empty). */
typedef struct {
    const char *name;
    uint8_t steps;                       /* steps in the bar, at most ACC_MAX_STEPS */
    uint8_t steps_per_beat;
    const acc_bass_t *bass;              /* the style's own bass (on the style's grid) */
    const char *chord;
    uint8_t chord_len;                   /* steps a chord lasts; 0: until the next hit */
    uint8_t chroma;                      /* ACC_CHROMA_*: what the style's approach notes are written for */
    acc_drum_t drum[ACC_DRUMS];
    acc_drum_t fill[ACC_FILLS][ACC_DRUMS];
    acc_fillpart_t fillp[ACC_FILLS];     /* the bass and the chords during each fill */
} acc_style_t;

/* How many of the style's steps one step of a pattern written on `steps_per_beat` takes; 0: the pattern does not
 * fit the style (the style's own is played). The same grid: one. A triplet style takes patterns written in beats
 * and in triplets only, and a triplet pattern goes on a triplet style only. Between the grids of two and four, a
 * coarser pattern is spread over the style's steps, and a finer one is read step for step (so sixteenths written
 * for one bar become the eighths of two: the son clave on a bossa nova). */
int acc_fit(const acc_style_t *s, int steps_per_beat);

typedef void (*acc_emit_fn)(void *user, uint8_t part, uint8_t note, uint8_t vel, uint8_t on);

/* A style's drums as a drummer played them, beside its rows (acc_t.feel): every hit of two bars with its place before
 * or after the step it belongs to and its own velocity, in the order of the steps. */
typedef struct {
    uint8_t step;                        /* 0 .. two bars of the style's steps */
    uint8_t row;                         /* the style's drum row */
    int8_t off;                          /* 128ths of a step after it; under 0: before it (at most half a step) */
    uint8_t vel;
} acc_feel_t;
typedef struct {
    const acc_feel_t *hit;
    uint16_t n;
} acc_feels_t;
/* a fill as a drummer played it (fills.inc): from the beat its first hit is in to the bar line it leads to. A hit's row
 * is an index of ACC_FILL_DRUM. */
enum { ACC_FAM_ROCK, ACC_FAM_PUNK, ACC_FAM_POP, ACC_FAM_COUNTRY, ACC_FAM_FUNK, ACC_FAM_SOUL, ACC_FAM_GOSPEL, ACC_FAM_NEWORLEANS,
       ACC_FAM_HIPHOP, ACC_FAM_JAZZ, ACC_FAM_REGGAE, ACC_FAM_LATIN, ACC_FAM_AFROCUBAN, ACC_NFAM };
typedef struct {
    const acc_feel_t *hit;
    uint8_t n, steps_per_beat, beats, fam;
} acc_played_t;
extern const acc_played_t ACC_PLAYED[];
extern const unsigned ACC_NPLAYED;
extern const uint8_t ACC_FILL_DRUM[];
/* a hit to be struck `after` 128ths of a step from the step being sounded (0: now) */
typedef void (*acc_late_fn)(void *user, uint8_t note, uint8_t vel, uint8_t after);

typedef struct {
    const acc_style_t *style;
    const acc_pat_t *chord_pat;          /* a chord pattern in place of the style's, when it fits (acc_fit); null or
                                          * its rhythm null: the style's own */
    const acc_bass_t *bass;              /* a bass in place of the style's, when it fits; null: the style's own */
    acc_emit_fn emit;
    void *user;
    acc_harmony_t now, next, pending;
    uint8_t has_next, has_pending;
    uint8_t chroma, change, chord_voices;    /* settings: ACC_CHROMA_*, ACC_CHANGE_*, 1..ACC_MAX_CHORD */
    uint8_t move;                            /* setting: ACC_MOVE_*, a contour bass's steps */
    uint16_t contour_i;                      /* the contour's letter for the next hit */
    uint8_t bass_lo;                         /* the bass's register: its bottom note is the lowest of its pitch
                                              * class at or above this (36: C2..B2) */
    uint8_t chord_lo, chord_hi;              /* the range chords are voiced in */
    uint8_t bottom, bottom_val;              /* ACC_BOTTOM_*, and the tone's position or the pitch class */
    int16_t bottom_note;                     /* where the bottom note sounds in the chord */
    int16_t bottom_ref;                      /* the note that chose it: a new chord's bottom note is placed near it */
    int8_t bottom_bass;                      /* semitones from there to the bass's bottom note (-12: an octave under) */
    uint8_t pos[3];                          /* each layer's step in the bar (bass, chords, drums) */
    uint32_t cnt[3];                         /* .. and the step its rows are read at: the rows' own lengths count from it */
    uint8_t bar[3];                          /* each layer's bar in steps (acc_set_bar); 0: the style's */
    uint32_t barno[3];                       /* .. and its bars since the start */
    uint8_t fill;                            /* a fill-in: 0 none, 1 playing, 2 waiting for the next bar */
    uint8_t fill_i;                          /* which of the style's fills is next */
    uint8_t lfill[2];                        /* the bass's and the chords' figure in a fill: 0, 1, 2 as `fill`, each
                                              * by its own bar line */
    uint8_t lfill_i;                         /* .. and which fill's */
    uint32_t bass_hits;                      /* bass notes since the start: the roles' list counts from it */
    const acc_bass_t *bass_was;              /* .. and the line it was counting for (another: counted again by place) */
    uint32_t rng;                            /* acc_seed */
    uint8_t walk[ACC_MAX_STEPS];             /* the walking line planned for this bar, a note a step; 0xFF none */
    uint8_t walk_dirty;                      /* the plan is to be made again from this step on */
    const acc_bass_t *walk_for;              /* the line whose rhythm the plan was made on (null: the walk's own) */
    uint8_t walk_f;                          /* .. and the style's steps to a step of it */
    uint8_t move_was;                        /* a->move when the plan was made */
    int16_t walk_next;                       /* the note the bar's last approach was aimed at, or -1 */
    const acc_drum_t *udrum;                 /* drum rows played in place of the style's (not of its fill-ins): the
                                              * player's own pattern. Null: the style's. Each row's rhythm goes
                                              * round at its own length, as a style's does */
    uint8_t udrum_n, udrum_spb;              /* .. how many rows (at most ACC_UDRUMS), and the grid they are written
                                              * on (steps a beat); a grid that does not fit the style (acc_fit)
                                              * leaves the style's own drums playing */
    uint8_t walk_rhythm;                     /* setting: ACC_WALK_*, how much the walk's own rhythm is varied */
    uint8_t walk_soft[ACC_MAX_STEPS / 8];    /* bit per step of the plan: that note is a ghost (played softly) */
    int16_t bass_note;                       /* sounding bass note, or -1 */
    int16_t last_bass;                       /* the last bass note sounded, or -1 */
    uint8_t bass_left;
    uint8_t restrike;                        /* a harmony took effect: bit 0 the bass note it let go, bit 1 the
                                              * chord held then, is to be sounded again on that layer's next step */
    uint32_t takes;                          /* harmonies that have taken effect (the tests, and the caller's count) */
    uint8_t rs_left;                         /* .. the steps the bass note had left (0: to the next hit) */
    uint8_t chord_notes[ACC_MAX_CHORD], chord_n, chord_left;   /* the last voicing (the next leads from it) */
    uint8_t chord_on;                        /* bit i: chord_notes[i] is sounding */
    uint16_t drum_on;                        /* bit r: drum r was struck on the last step (let go on this one) */
    uint8_t drum_note[ACC_UDRUMS];            /* .. and as what */
    uint8_t grp;                             /* acc_step_group: its steps sound as one */
    uint8_t g_bass, g_chord;                 /* .. the bass (the chord) begun in it, as its velocity; 0 none */
    uint8_t g_drum[ACC_UDRUMS];               /* .. and each drum row's */
    uint8_t pgo, pon, plast, placed;         /* acc_poly_step: the layers it has begun a bar of; those it places by
                                              * beats; the next step is in the bar's last beat; it is stepping now */
    uint8_t pbase[3];                        /* .. each layer's step at the start of the bar it is given */
    uint32_t pbarno[3];                      /* .. and its bar there */
    uint8_t rows;                            /* setting: ACC_ROWS_*, how the rows go round (not a fill-in's) */
    const acc_feels_t *feel;                 /* setting: the style's drums as played, in place of its rows, given to
                                              * `late`; null: the rows. A hit before its step is given on the step
                                              * before. A fill-in, the player's own pattern (udrum), and steps
                                              * sounded as one (acc_step_group) are on the grid as ever; under
                                              * acc_poly_step a hit before its step is struck on it */
    acc_late_fn late;
    uint8_t fed;                             /* .. the step (+ 1) whose early hits are given already; 0 none */
    const acc_played_t *played;              /* a drummer's fill (acc_fill_played), waiting or playing; null: none */
    uint8_t pl_wait, pl_at, pl_fed;          /* .. the steps until it begins; its next step; that step's early hits given */
    uint8_t pl_grid;                         /* .. on the grid, at three levels */
    uint8_t turn;                            /* setting: the bass and the chords take turns: a bass note ends the
                                              * chord sounding, and a chord the bass note (acc_resultant's form) */
} acc_t;

/* How a layer's rows are read. BAR (the default): by the style's bar, as written above. RUN: by the layer's steps
 * since the start, its bars as they are (acc_set_bar), so a row of any length goes round against any bar (a
 * polymetre with the bar) and comes back to its start with the bar only after the least common multiple of the
 * two. FROM_BAR: by the step of the bar alone, so a row starts again at every bar line and one longer than the bar
 * is cut off there. */
enum { ACC_ROWS_BAR, ACC_ROWS_RUN, ACC_ROWS_FROM_BAR };

/* The resultant of two or three generators (fm1-ensemble issue #56; the arithmetic of Joseph Schillinger's
 * interference of periodicities, worked out here from the rule alone). Generator g attacks on every g-th unit.
 *   plain (fractioning 0): the attacks of a, b, and c (0: no third) together, over the units until all meet again:
 *     their least common multiple, which for generators with no common factor is a * b (* c). With a common factor
 *     the pattern is the same one a * b units would repeat (6:4 is 3:2 on units twice as long; 4:2 is b's pulse
 *     with every other attack a's as well).
 *   with fractioning: over a * a units, a's attacks, and b's group of a attacks, b apart, begun again at 0, a,
 *     2a .. (a - b) * a. c is not used; a must be over b.
 * who[u], for each unit: bit 0 an attack of a, bit 1 of b, bit 2 of c (0: none). Returns the units, or 0 when the
 * generators are not 1 or more, a is not over b with fractioning, or the units are more than max. */
unsigned acc_resultant(unsigned a, unsigned b, unsigned c, int fractioning, uint8_t *who, unsigned max);

void acc_init(acc_t *a, const acc_style_t *style, acc_emit_fn emit, void *user);
void acc_set_style(acc_t *a, const acc_style_t *style);   /* silences, returns to the first step, keeps the harmony */
/* Another style while it plays, with the beat kept: call it between steps, on a beat. The notes sounding are let go
 * and the next step is the new style's. Each layer stays on the beat of its bar that it had reached, counted in
 * beats: beat 3 of the old bar is beat 3 of the new, and where the new bar has fewer beats the count goes round in
 * it (beat 4 of four into a bar of three: its beat 1). A step inside a beat goes to the new style's step at or
 * after the same place in the beat (acc_step_in), so what has sounded in the beat is not sounded again. The bars
 * counted since the start, a fill-in under way or waiting, the harmony, and the bottom note are kept; a bar length
 * given in whole beats (acc_set_bar) stays that many beats. A bass line's list of roles is taken up at the hit's
 * own place in its rhythm. The chromatic setting becomes the new style's. */
void acc_change_style(acc_t *a, const acc_style_t *style);
/* A step of a bar on a grid of from_spb steps a beat, on a grid of to_spb: the same beat, and in it the step at or
 * after the same place (a half of a beat of four is step 2; of a beat of three, step 2, the next after it). */
unsigned acc_step_in(unsigned step, unsigned from_spb, unsigned to_spb);
/* The harmony to play, and the one after it if known (null if not). Takes effect as a->change says. When it does,
 * a sounding chord note that the new chord does not have is let go, and so is a bass note in neither the new chord
 * nor the new scale. A chord that was held is struck again as the new chord on the chords' next step (the step the
 * harmony took effect on, when the chords are stepped with it), for as long as the old one had left; a bass note
 * let go is taken again as the new bottom note on the bass's next step. Where the pattern has a hit on that step it
 * is played as written, once. A chord that was not sounding waits for the pattern's next hit. */
void acc_set_harmony(acc_t *a, const acc_harmony_t *h, const acc_harmony_t *next);
/* The harmony after this one alone, as it becomes known or stops being (null): the one playing is left as it is,
 * nothing is struck again, and approach notes and a walk aim at it from here. */
void acc_set_next(acc_t *a, const acc_harmony_t *next);
/* The harmony waiting takes effect now, between steps (the caller's clock chooses the moment: at once, or half a
 * step on). What no longer belongs is let go as on a step. For each layer in `strike` (ACC_L_BASS, ACC_L_CHORD) what
 * a step would strike again is struck now: a chord that was held, as the new chord for the steps the old one had
 * left; a bass note the new harmony let go, as its bottom note. A layer left out of `strike` is struck again on its
 * own next step, as if the harmony had taken effect there, so the caller leaves out a layer whose next step is
 * only an instant away and nothing sounds twice in that instant. A layer playing a fill-in's figure is left to its
 * figure. Nothing waiting: nothing happens. */
void acc_take_harmony(acc_t *a, unsigned strike);
/* The bottom note (the inversion), as a note: the chord is voiced upward from that very note, so of two notes the
 * higher gives the higher chord, and the bass stands a->bottom_bass semitones from it (one octave under: it rises
 * with the note chosen too, with no wrap). A chord tone is remembered by its position above the root, so a new
 * chord keeps "the third on the bottom", placed as near the note first chosen as it can be (so it cannot wander
 * off over many chords); any other note is
 * remembered as itself. note < 0: none (the root, in the bass's and the chords' own registers). */
void acc_set_bottom(acc_t *a, int note);
/* A bar of another length (a metre: seven beats, five) for some layers (ACC_L_*), in steps of the style's grid; 0:
 * the style's own again. A shorter bar is the style's bar with its end left off; a longer one goes on from the
 * bar's own start (4/4 at five beats: the bar and its first beat again), and so do the fill and each bar of a row
 * written over several. Beat 1 always starts the pattern. Layers with bars of different lengths go round against
 * each other (a polymetre) and meet again after the least common multiple of the lengths. Takes effect at once:
 * call acc_stop first for every layer to start its bar together. acc_set_style keeps the lengths in steps;
 * acc_change_style keeps them in beats. */
void acc_set_bar(acc_t *a, unsigned layers, unsigned steps);
void acc_seed(acc_t *a, uint32_t seed);  /* the walking bass's choices follow from it */
int acc_bottom_pc(const acc_t *a, const acc_harmony_t *h);   /* the bottom note in h, 0..11 */
void acc_step(acc_t *a);                 /* sound one step and advance: every layer */
/* The same for some layers only (ACC_L_*): each layer keeps its own place, so the caller may step them at different
 * rates (a polyrhythm: the drums five steps in the time of the bass's four). A layer stepped at another rate keeps
 * its own pattern. A harmony waiting takes effect on a beat (or a bar: a->change) of the first layer stepped. */
void acc_step_layers(acc_t *a, unsigned layers);

/* The bar on another grid (a polyrhythm: n of the new grid's steps in the time of m of the pattern's). Step i of the
 * bar sounds on the new grid's step nearest where it was, acc_regrid(i, n, m): the nearest whole j to i * n / m, the
 * earlier of two equally near. Step 0 stays step 0. With n over m some new steps take nothing; with n under m some
 * take two or more of the pattern's steps, and acc_step_group sounds those as one: `count` steps advanced at one
 * instant, a layer sounding once. Of two hits of a drum the louder is kept; of two chords the first voicing at the
 * louder's velocity; of two bass notes the first sounds (at the louder's velocity) and the others are passed over,
 * though a contour still moves by them, so the line keeps its shape, and the roles' list still counts them. A note
 * begun in the group does not end in it. count 1 is acc_step_layers. */
unsigned acc_regrid(unsigned i, unsigned n, unsigned m);
void acc_step_group(acc_t *a, unsigned layers, unsigned count);
/* The same bar on another grid, evenly: re-gridded by beats. At n over m a bar of B beats has B * n / m beats, all
 * of one length, each with the style's own steps, evenly spaced. New beat j plays the whole of one beat of the
 * pattern, acc_poly_beat(j, n, m, B):
 *   n / m a whole number k: beat j itself, going on past the bar, so the pattern is played k times in the bar (each
 *     time a bar of it: a row written over two bars goes through both, and a fill lasts one of them);
 *   m / n a whole number k: beat j, so the first 1 / k of the pattern fills the bar;
 *   otherwise the beat nearest in position: j * m / n to the nearest, a half down, the bar's last beat at most.
 * Beat 0 is always beat 0. Where B * n / m is not whole the last beat is a part of one, and plays the first part of
 * its beat. The caller counts the steps: acc_poly_step sounds step s (0 .. , steps_per_beat to a new beat) of a bar
 * of `bar` steps of the style's grid, for those layers. s 0 begins a bar. A layer whose own bar is another length
 * (acc_set_bar) is carried on by the bar's length each time, so a polymetre meets where it would. A bass's roles go
 * by the hit's place in its rhythm, as a contour does. A walking bass is not mapped: it walks the new beats one by
 * one to the bar's end and aims its approach there (except k times as fast, where it walks the bar k times). */
unsigned acc_poly_beat(unsigned j, unsigned n, unsigned m, unsigned beats);
void acc_poly_step(acc_t *a, unsigned layers, unsigned s, unsigned n, unsigned m, unsigned bar);
/* A fill-in: the style's fill takes the drums' place for the rest of this bar, and the drums' own rows come back on
 * the next bar's first step. Asked for in a bar's last beat (or before its first step), it takes the whole of the
 * next bar. A style with two fills gives them in turn. The bass and the chords play on. */
void acc_fill(acc_t *a);
/* A drummer's fill, whole: it begins at the first beat from which it ends on a bar line (now, or within a bar), and
 * takes the drums' place until then. The bass and the chords play on, or with `join` (1, 2: the style's first or second
 * figure) and a fill of just the bar play that. grid: its hits on their steps, at three levels. Returns the steps until
 * it begins, or -1: it does not fit the style's grid, or the drums are placed by a polyrhythm. Needs a->late. */
int acc_fill_played(acc_t *a, const acc_played_t *p, int grid, int join);
void acc_stop(acc_t *a);                 /* silence everything and return to the first step */

/* The pieces, usable alone (and by the tests). */
int acc_bass_note(const acc_harmony_t *now, const acc_harmony_t *next, const acc_step_t *st, int chroma,
                  int bass_octave, int last_note);
/* Voices h's chord in lo..hi. With a bottom note (h->bass_pc), upward from it in close position: the bottom note
 * itself when the chord has it, then the chord's other notes in turn. Without one, each note as near as it can be
 * to the previous voicing (common tones stay). Returns how many notes were written to out, ascending. */
int acc_voice_chord(const acc_harmony_t *h, const uint8_t *prev, int nprev, uint8_t *out, int max, int lo, int hi);
/* The same from the note `bottom` exactly (its pitch class is h->bass_pc), whatever lo is. */
int acc_voice_from(const acc_harmony_t *h, int bottom, uint8_t *out, int max);
/* A contour's note: letter c ('s', 'u', 'd') from the note `last` in h, the bottom note sounding at `base`; on_beat
 * and move (ACC_MOVE_*) choose between the chord's tones and the scale's steps. last < 0: the bottom note. */
int acc_contour_note(const acc_harmony_t *h, int c, int last, int base, int move, int on_beat);

/* With a->move ACC_MOVE_WALK the walking bass below chooses the notes of whichever line is chosen, written or
 * contour: that line's rhythm says when a note falls and its length how long it lasts; its roles or shape are not
 * read. A bar's first hit is the bottom note when it falls on the bar's first step.
 * (issue #49) */
/* The walking bass (acc_bass_t.walk): a line worked out as it goes, by the method of Ed Friedland's "Building
 * Walking Bass Lines" (the method only; none of the book's examples is here). Targets first: the bar's first note
 * is the bottom note, a strong beat in the middle of a bar of four or more beats is another chord tone, and the
 * next bar's first note is where the harmony goes (the harmony after this when it is known, else this one). Then
 * the approach: the one or two notes before a target are one of thirteen recipes, each a relation to the target.
 * The notes before those walk by step (now and then by a chord tone) toward it. a->chroma gates the recipes: OFF,
 * the scale's neighbours and the dominant approach when it lies in the scale or chord; LIGHT, also the semitone
 * from below (alone, doubled, or with a scale neighbour); FULL, all thirteen. */
/* The walk's rhythm (a->walk_rhythm; the walk on its own rhythm only, not on a line's with ACC_MOVE_WALK). PLAIN: a
 * note on every hit of its rhythm, as it was. SOME and BUSY: after the notes are chosen, some of the gaps between
 * two of them (of two steps or more) get one of the figures a walking bassist plays, drawn by chance, about one gap
 * in four (SOME) or one in two (BUSY):
 *   a skip          the note again, softly, on the last step before the next (the swung pickup in triplets);
 *   two for one     a second note halfway (in triplets, on the last triplet): the scale's or chord's next note on
 *                   the way to the note after;
 *   a triplet drop  in a triplet style only: the beat's three triplets, falling through the chord's tones;
 *   a long note     the next hit is passed over and this note lasts through it (never the bar's first note, the
 *                   strong beat's chord tone, or the last note before the bar line).
 * The second and fourth beats of a bar of four lean a little (velocity), and a skip is soft. Every figure's notes
 * are in the scale or the chord whatever the chromatic setting, and a skip is not hung on a note outside them, so an
 * approach note still arrives. */
enum { ACC_WALK_PLAIN, ACC_WALK_SOME, ACC_WALK_BUSY };
enum { ACC_R_LOWER_CHROMATIC, ACC_R_UPPER_CHROMATIC, ACC_R_LOWER_DOMINANT, ACC_R_UPPER_DOMINANT, ACC_R_LOWER_SCALAR,
       ACC_R_UPPER_SCALAR, ACC_R_DOUBLE_LOWER_CHROMATIC, ACC_R_DOUBLE_UPPER_CHROMATIC,
       ACC_R_LOWER_CHROMATIC_UPPER_SCALAR, ACC_R_UPPER_SCALAR_LOWER_CHROMATIC, ACC_R_LOWER_SCALAR_UPPER_CHROMATIC,
       ACC_R_LOWER_CHROMATIC_UPPER_CHROMATIC, ACC_R_UPPER_CHROMATIC_LOWER_CHROMATIC, ACC_NRECIPES };
/* The recipe's notes before `target`, in order, into out[2]; returns how many (1 or 2), or 0 when the scale gives
 * no neighbour it needs. */
int acc_recipe(int recipe, int target, uint16_t scale, int *out);
/* Whether the chromatic setting lets the recipe be used toward `target` in h. */
int acc_recipe_allowed(int recipe, int chroma, int target, const acc_harmony_t *h);

#endif

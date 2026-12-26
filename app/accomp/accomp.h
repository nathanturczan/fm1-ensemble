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
#define ACC_DRUMS 4                      /* drum rows in a style */
#define ACC_MAX_STEPS 32

typedef struct {
    uint16_t scale;                      /* pitch classes of the scale */
    uint8_t scale_root;                  /* 0..11; used only when there is no chord */
    uint16_t chord;                      /* pitch classes of the chord; 0: no chord */
    uint8_t chord_root;                  /* 0..11 */
    uint8_t bass_pc;                     /* the bottom note (a slash chord's bass, or the one chosen), or ACC_NO_BASS */
} acc_harmony_t;

enum { ACC_REST, ACC_CHORD, ACC_SCALE, ACC_APPROACH };          /* a step's role */
enum { ACC_CHROMA_OFF, ACC_CHROMA_LIGHT, ACC_CHROMA_FULL };     /* how chromatic approach notes may be */
enum { ACC_CHANGE_NOW, ACC_CHANGE_BEAT, ACC_CHANGE_BAR };       /* when a new harmony takes effect */
enum { ACC_PART_BASS, ACC_PART_CHORD, ACC_PART_DRUM };          /* (a drum's note is its row, 0..ACC_DRUMS-1) */
enum { ACC_BOTTOM_NONE, ACC_BOTTOM_TONE, ACC_BOTTOM_PC };       /* the chosen bottom note: none; the n-th chord tone
                                                                 * above the root; a pitch class outside the chord */

/* One bass step.
 * ACC_CHORD:    deg counts chord tones upward from the bottom note (the chord's root unless another is the bass or
 *               was chosen), wrapping round the chord: 0 the bottom note, -1 the chord tone below it.
 * ACC_SCALE:    deg counts scale steps from the bottom note.
 * ACC_APPROACH: a neighbour of the NEXT bottom note (this one if none is known): deg < 0 from below, > 0 from above. */
typedef struct {
    uint8_t role;
    int8_t deg;
    uint8_t len;                         /* steps the note lasts, at least 1 */
    uint8_t vel;                         /* 1..127 */
} acc_step_t;

/* A style: one bar. The chord and drum patterns are text, a character a step, read left to right: '0' or '.' no
 * hit, '1' or 'x' a hit, '2' or 'X' an accented one. */
typedef struct {
    const char *name;
    uint8_t steps;                       /* steps in the bar, at most ACC_MAX_STEPS */
    uint8_t steps_per_beat;
    const acc_step_t *bass;              /* [steps] */
    const char *chord;                   /* [steps] */
    uint8_t chord_len;                   /* steps a chord lasts; 0: until the next hit */
    const char *drum[ACC_DRUMS];         /* [steps] each, or null */
    uint8_t chroma;                      /* ACC_CHROMA_*: what the style's approach notes are written for */
} acc_style_t;

typedef void (*acc_emit_fn)(void *user, uint8_t part, uint8_t note, uint8_t vel, uint8_t on);

typedef struct {
    const acc_style_t *style;
    const char *chord_pat;               /* a chord pattern in place of the style's, used when it is as long as the
                                          * style's bar; null: the style's own */
    acc_emit_fn emit;
    void *user;
    acc_harmony_t now, next, pending;
    uint8_t has_next, has_pending;
    uint8_t chroma, change, chord_voices;    /* settings: ACC_CHROMA_*, ACC_CHANGE_*, 1..ACC_MAX_CHORD */
    uint8_t bass_octave;                     /* the bass's octave: note = 12 * bass_octave + pitch class */
    uint8_t chord_lo, chord_hi;              /* the range chords are voiced in */
    uint8_t bottom, bottom_val;              /* ACC_BOTTOM_*, and the tone's position or the pitch class */
    uint8_t step;
    int16_t bass_note;                       /* sounding bass note, or -1 */
    int16_t last_bass;                       /* the last bass note sounded, or -1 */
    uint8_t bass_left;
    uint8_t chord_notes[ACC_MAX_CHORD], chord_n, chord_left;   /* the last voicing (the next leads from it) */
    uint8_t chord_on;                        /* bit i: chord_notes[i] is sounding */
    uint8_t drum_on;                         /* bit r: drum r was struck on the last step (let go on this one) */
} acc_t;

void acc_init(acc_t *a, const acc_style_t *style, acc_emit_fn emit, void *user);
void acc_set_style(acc_t *a, const acc_style_t *style);   /* silences, returns to the first step, keeps the harmony */
/* The harmony to play, and the one after it if known (null if not). Takes effect as a->change says. When it does,
 * a sounding chord note that the new chord does not have is let go, and so is a bass note in neither the new chord
 * nor the new scale; the rest ring on, and the chord is struck again at the pattern's next hit. */
void acc_set_harmony(acc_t *a, const acc_harmony_t *h, const acc_harmony_t *next);
/* The bottom note, by pitch class (the inversion): a chord tone is remembered by its position above the root, so a
 * new chord keeps "the third on the bottom"; any other note is remembered as itself. pc < 0: none (the root). */
void acc_set_bottom(acc_t *a, int pc);
int acc_bottom_pc(const acc_t *a, const acc_harmony_t *h);   /* the bottom note in h, 0..11 */
void acc_step(acc_t *a);                 /* sound one step and advance */
void acc_stop(acc_t *a);                 /* silence everything and return to the first step */

/* The pieces, usable alone (and by the tests). */
int acc_bass_note(const acc_harmony_t *now, const acc_harmony_t *next, const acc_step_t *st, int chroma,
                  int bass_octave, int last_note);
/* Voices h's chord in lo..hi. With a bottom note (h->bass_pc), upward from it in close position: the bottom note
 * itself when the chord has it, then the chord's other notes in turn. Without one, each note as near as it can be
 * to the previous voicing (common tones stay). Returns how many notes were written to out, ascending. */
int acc_voice_chord(const acc_harmony_t *h, const uint8_t *prev, int nprev, uint8_t *out, int max, int lo, int hi);

#endif

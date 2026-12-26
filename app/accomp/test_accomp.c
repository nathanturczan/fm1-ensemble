/* SPDX-License-Identifier: MPL-2.0 */
/* Host checks for accomp (from concertmate600/accomp/test_accomp.c, extended). Run: ./test.sh, or
 * cc -std=c99 -Wall -Wextra -Werror -pedantic accomp.c styles.c test_accomp.c && ./a.out */
#include <stdio.h>
#include "accomp.h"

extern const acc_style_t ACC_STYLES[];
extern const unsigned ACC_NSTYLES;
static int fails;
#define CHECK(what, got, want)                                                                    \
    do {                                                                                          \
        int g_ = (got), w_ = (want);                                                              \
        if (g_ != w_) {                                                                           \
            printf("FAIL %s: got %d, want %d (line %d)\n", what, g_, w_, __LINE__);               \
            fails++;                                                                              \
        }                                                                                         \
    } while (0)

/* the scaffold's example: an eight-step bar, two steps a beat */
static const acc_step_t BASIC_BASS[8] = {
    {ACC_CHORD, 0, 2, 100}, {ACC_REST, 0, 0, 0}, {ACC_CHORD, 2, 2, 90}, {ACC_REST, 0, 0, 0},
    {ACC_CHORD, 1, 2, 95}, {ACC_REST, 0, 0, 0}, {ACC_APPROACH, -1, 2, 85}, {ACC_REST, 0, 0, 0}};
static const acc_style_t BASIC = {"BASIC", 8, 2, BASIC_BASS, "00100010", 1, {"10001000", "00100010", "11111111", 0},
                                  ACC_CHROMA_OFF};
static const acc_style_t HELD = {"HELD", 8, 2, BASIC_BASS, "10000000", 0, {0, 0, 0, 0}, ACC_CHROMA_OFF};

#define C_DIATONIC 0xAB5u
static const acc_harmony_t C_MAJ = {C_DIATONIC, 0, 0x091u, 0, ACC_NO_BASS};      /* C E G */
static const acc_harmony_t G_MAJ = {C_DIATONIC, 0, 0x884u, 7, ACC_NO_BASS};      /* G B D */
static const acc_harmony_t A_MIN = {C_DIATONIC, 0, 0x211u, 9, ACC_NO_BASS};      /* A C E */
static const acc_harmony_t F_MAJ = {C_DIATONIC, 0, 0x221u, 5, ACC_NO_BASS};      /* F A C */
static const acc_harmony_t C_OVER_E = {C_DIATONIC, 0, 0x091u, 0, 4};             /* C/E */
static const acc_harmony_t SCALE_ONLY = {C_DIATONIC, 2, 0, 0, ACC_NO_BASS};      /* no chord, root D */

typedef struct { uint8_t part, note, vel, on; } ev_t;
static ev_t log_[1024];
static int nlog;
static void emit(void *user, uint8_t part, uint8_t note, uint8_t vel, uint8_t on)
{
    (void)user;
    if (nlog < 1024) {
        ev_t e = {part, note, vel, on};
        log_[nlog++] = e;
    }
}

static int on_at(int part, int k)   /* the k-th note-on of a part in the log, or -1 */
{
    int i;
    for (i = 0; i < nlog; i++)
        if (log_[i].part == part && log_[i].on && k-- == 0)
            return log_[i].note;
    return -1;
}
#define bass_on_at(k) on_at(ACC_PART_BASS, k)

static int held(int part, int note)   /* is the note sounding at the end of the log (note < 0: how many are) */
{
    int i, n = 0, one = 0;
    for (i = 0; i < nlog; i++)
        if (log_[i].part == part) {
            n += log_[i].on ? 1 : -1;
            if (log_[i].note == note)
                one += log_[i].on ? 1 : -1;
        }
    return note < 0 ? n : one;
}

int main(void)
{
    acc_step_t st = {ACC_CHORD, 0, 1, 100};
    uint8_t v1[ACC_MAX_CHORD], v2[ACC_MAX_CHORD];
    acc_t a;
    int n, i, bad;
    unsigned k;

    /* chord tones by position */
    CHECK("root", acc_bass_note(&C_MAJ, 0, &st, 0, 3, -1), 36);
    st.deg = 1;  CHECK("chord tone 1", acc_bass_note(&C_MAJ, 0, &st, 0, 3, -1), 40);
    st.deg = 2;  CHECK("chord tone 2", acc_bass_note(&C_MAJ, 0, &st, 0, 3, -1), 43);
    st.deg = 3;  CHECK("chord tone 3 (octave)", acc_bass_note(&C_MAJ, 0, &st, 0, 3, -1), 48);
    st.deg = -1; CHECK("chord tone -1", acc_bass_note(&C_MAJ, 0, &st, 0, 3, -1), 31);
    /* scale steps */
    st.role = ACC_SCALE;
    st.deg = 1;  CHECK("scale step up", acc_bass_note(&C_MAJ, 0, &st, 0, 3, -1), 38);
    st.deg = -1; CHECK("scale step down", acc_bass_note(&C_MAJ, 0, &st, 0, 3, -1), 35);
    /* approach notes aim at the next root (G = 43), and the chromatic setting chooses the neighbour */
    st.role = ACC_APPROACH;
    st.deg = -1;
    CHECK("approach below, off", acc_bass_note(&C_MAJ, &G_MAJ, &st, ACC_CHROMA_OFF, 3, 40), 41);
    CHECK("approach below, light", acc_bass_note(&C_MAJ, &G_MAJ, &st, ACC_CHROMA_LIGHT, 3, 40), 42);
    CHECK("approach below, full", acc_bass_note(&C_MAJ, &G_MAJ, &st, ACC_CHROMA_FULL, 3, 40), 42);
    st.deg = 1;
    CHECK("approach above, off", acc_bass_note(&C_MAJ, &G_MAJ, &st, ACC_CHROMA_OFF, 3, 40), 45);
    CHECK("approach above, light", acc_bass_note(&C_MAJ, &G_MAJ, &st, ACC_CHROMA_LIGHT, 3, 40), 45);
    CHECK("approach above, full", acc_bass_note(&C_MAJ, &G_MAJ, &st, ACC_CHROMA_FULL, 3, 40), 44);
    /* a bottom note other than the root: the bass stands on it and counts the chord's tones from it, round the chord */
    st.role = ACC_CHORD;
    st.deg = 0;  CHECK("slash bass", acc_bass_note(&C_OVER_E, 0, &st, 0, 3, -1), 40);
    st.deg = 1;  CHECK("C/E: the tone above E is G", acc_bass_note(&C_OVER_E, 0, &st, 0, 3, -1), 43);
    st.deg = 2;  CHECK("C/E: then C", acc_bass_note(&C_OVER_E, 0, &st, 0, 3, -1), 48);
    st.deg = 3;  CHECK("C/E: then E again", acc_bass_note(&C_OVER_E, 0, &st, 0, 3, -1), 52);
    st.deg = 0;  CHECK("no chord: scale root", acc_bass_note(&SCALE_ONLY, 0, &st, 0, 3, -1), 38);

    /* chords: the first is stacked from the bottom; the next keeps the common tones */
    n = acc_voice_chord(&C_MAJ, 0, 0, v1, 4, 48, 72);
    CHECK("C voices", n, 3);
    CHECK("C voicing 0", v1[0], 48);
    CHECK("C voicing 1", v1[1], 52);
    CHECK("C voicing 2", v1[2], 55);
    n = acc_voice_chord(&A_MIN, v1, 3, v2, 4, 48, 72);
    CHECK("Am voices", n, 3);
    CHECK("Am keeps C", v2[0], 48);
    CHECK("Am keeps E", v2[1], 52);
    CHECK("Am moves G to A", v2[2], 57);
    CHECK("no chord: no voices", acc_voice_chord(&SCALE_ONLY, 0, 0, v1, 4, 48, 72), 0);
    /* with a bottom note the chord is built up from it */
    n = acc_voice_chord(&C_OVER_E, v1, 3, v2, 4, 48, 72);
    CHECK("C/E voices", n, 3);
    CHECK("C/E: E on the bottom", v2[0], 52);
    CHECK("C/E: G", v2[1], 55);
    CHECK("C/E: C on top", v2[2], 60);

    /* the engine: one bar of C, with G asked for mid-bar under the bar policy */
    acc_init(&a, &BASIC, emit, 0);
    a.change = ACC_CHANGE_BAR;
    a.chroma = ACC_CHROMA_FULL;
    acc_set_harmony(&a, &C_MAJ, 0);
    for (i = 0; i < 3; i++)
        acc_step(&a);
    acc_set_harmony(&a, &G_MAJ, 0);
    for (i = 3; i < 9; i++)
        acc_step(&a);
    CHECK("bar 1 beat 1", bass_on_at(0), 36);
    CHECK("bar 1 beat 2", bass_on_at(1), 43);
    CHECK("bar 1 beat 3: still C", bass_on_at(2), 40);
    CHECK("bar 1 beat 4: leads to G", bass_on_at(3), 42);
    CHECK("bar 2 beat 1: G", bass_on_at(4), 43);
    CHECK("the chord pattern's first hit is the third step", on_at(ACC_PART_CHORD, 0), 48);
    CHECK("drum rows: the kick first", on_at(ACC_PART_DRUM, 0), 0);
    acc_stop(&a);
    CHECK("every bass note released after stop", held(ACC_PART_BASS, -1), 0);
    CHECK("every chord note released after stop", held(ACC_PART_CHORD, -1), 0);
    CHECK("every drum released after stop", held(ACC_PART_DRUM, -1), 0);

    /* with chromatic approach off, every bass note is in the scale or the chord */
    nlog = 0;
    acc_init(&a, &BASIC, emit, 0);
    acc_set_harmony(&a, &C_MAJ, &A_MIN);
    for (i = 0; i < 8; i++)
        acc_step(&a);
    acc_set_harmony(&a, &A_MIN, &G_MAJ);
    for (i = 0; i < 8; i++)
        acc_step(&a);
    for (bad = 0, i = 0; i < nlog; i++)
        if (log_[i].part == ACC_PART_BASS && log_[i].on && !(C_DIATONIC >> (log_[i].note % 12) & 1u))
            bad++;
    CHECK("bass stays in the scale", bad, 0);

    /* the chosen bottom note: E under C is the third on the bottom; under F the third is A; a note outside the
     * chord (D) stays D */
    nlog = 0;
    acc_init(&a, &BASIC, emit, 0);
    a.change = ACC_CHANGE_NOW;
    acc_set_harmony(&a, &C_MAJ, 0);
    acc_step(&a);
    CHECK("no choice: C", bass_on_at(0), 36);
    acc_set_bottom(&a, 4);
    CHECK("E is a chord tone: kept by position", a.bottom, ACC_BOTTOM_TONE);
    for (i = 1; i < 8; i++)
        acc_step(&a);
    CHECK("beat 2 from E: two tones up is C", bass_on_at(1), 48);
    CHECK("beat 3 from E: one tone up is G", bass_on_at(2), 43);
    acc_step(&a);
    CHECK("next bar: E on the bottom", bass_on_at(4), 40);
    acc_set_harmony(&a, &F_MAJ, 0);
    for (i = 1; i < 8; i++)
        acc_step(&a);
    acc_step(&a);
    CHECK("F: the third, A, on the bottom", bass_on_at(8), 45);
    CHECK("the bottom note in F", acc_bottom_pc(&a, &F_MAJ), 9);
    acc_set_bottom(&a, 2);
    CHECK("D is not in F: kept as itself", a.bottom, ACC_BOTTOM_PC);
    for (i = 1; i < 8; i++)
        acc_step(&a);
    acc_step(&a);
    CHECK("F over D", bass_on_at(12), 38);
    acc_set_bottom(&a, -1);
    for (i = 1; i < 8; i++)
        acc_step(&a);
    acc_step(&a);
    CHECK("no choice again: F", bass_on_at(16), 41);
    acc_stop(&a);

    /* a held chord when the harmony changes: C E G under A minor keeps C and E, lets G go, and nothing new is
     * struck until the pattern's next hit */
    nlog = 0;
    acc_init(&a, &HELD, emit, 0);
    a.change = ACC_CHANGE_NOW;
    acc_set_harmony(&a, &C_MAJ, 0);
    acc_step(&a);
    CHECK("C held", held(ACC_PART_CHORD, -1), 3);
    acc_set_harmony(&a, &A_MIN, 0);
    acc_step(&a);
    CHECK("G let go", held(ACC_PART_CHORD, 55), 0);
    CHECK("C rings on", held(ACC_PART_CHORD, 48), 1);
    CHECK("E rings on", held(ACC_PART_CHORD, 52), 1);
    for (i = 2; i < 9; i++)
        acc_step(&a);
    CHECK("struck again at the next hit: A C E", held(ACC_PART_CHORD, -1), 3);
    CHECK("with A", held(ACC_PART_CHORD, 57), 1);
    acc_stop(&a);
    CHECK("released", held(ACC_PART_CHORD, -1), 0);

    /* a chord pattern in place of the style's, when it fits the bar */
    nlog = 0;
    acc_init(&a, &BASIC, emit, 0);
    acc_set_harmony(&a, &C_MAJ, 0);
    a.chord_pat = "10000000";
    acc_step(&a);
    CHECK("the other pattern: a chord on the first step", held(ACC_PART_CHORD, -1), 3);
    acc_stop(&a);
    nlog = 0;
    a.chord_pat = "1000";                /* (not the bar's length: the style's own) */
    acc_step(&a);
    CHECK("a pattern that does not fit is not used", held(ACC_PART_CHORD, -1), 0);
    acc_stop(&a);

    /* every style: its rows are as long as its bar, and two bars of it leave nothing sounding after stop */
    for (k = 0; k < ACC_NSTYLES; k++) {
        const acc_style_t *s = &ACC_STYLES[k];
        unsigned r, len;
        for (len = 0; s->chord[len]; len++)
            ;
        CHECK(s->name, (int)len, s->steps);
        for (r = 0; r < ACC_DRUMS; r++)
            if (s->drum[r]) {
                for (len = 0; s->drum[r][len]; len++)
                    ;
                CHECK(s->name, (int)len, s->steps);
            }
        CHECK("whole beats", s->steps % s->steps_per_beat, 0);
        nlog = 0;
        acc_init(&a, s, emit, 0);
        acc_set_harmony(&a, &C_MAJ, &G_MAJ);
        for (i = 0; i < 2 * s->steps; i++)
            acc_step(&a);
        CHECK("it plays a bass", bass_on_at(0) >= 0, 1);
        acc_stop(&a);
        CHECK(s->name, held(ACC_PART_BASS, -1) + held(ACC_PART_CHORD, -1) + held(ACC_PART_DRUM, -1), 0);
    }

    printf(fails ? "accomp: %d check(s) failed\n" : "accomp: all checks passed\n", fails);
    return fails != 0;
}

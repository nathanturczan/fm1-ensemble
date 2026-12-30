/* SPDX-License-Identifier: MPL-2.0 */
/* Host checks for accomp (from concertmate600/accomp/test_accomp.c, extended). Run: ./test.sh, or
 * cc -std=c99 -Wall -Wextra -Werror -pedantic accomp.c styles.c test_accomp.c && ./a.out */
#include <stdio.h>
#include "accomp.h"
#include "../clock.h"
#include <string.h>

extern const acc_style_t ACC_STYLES[];
extern const unsigned ACC_NSTYLES;
extern const acc_style_t ACC_GROOVES[];
extern const acc_feels_t ACC_GROOVE_FEEL[];
extern const unsigned ACC_NGROOVES;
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
static const acc_role_t BASIC_ROLES[4] = {{ACC_CHORD, 0, 0}, {ACC_CHORD, 2, 0}, {ACC_CHORD, 1, 0}, {ACC_APPROACH, -1, 0}};
static const acc_bass_t BASIC_BASS = {"BASIC", 2, "20101010", BASIC_ROLES, 4, 0, 0, 0};
static const acc_style_t BASIC = {"BASIC", 8, 2, &BASIC_BASS, "00100010", 1, ACC_CHROMA_OFF,
                                  {{0, "10001000"}, {1, "00100010"}, {2, "11111111"}},
                                  {{{7, "22220000"}, {8, "00001111"}}, {{9, "10101010"}}},
                                  {{"20001111", ACC_FIG_UP, "00000020", 1}, {"20002000", ACC_FIG_HITS, "20000000", 0}}};
static const acc_style_t HELD = {"HELD", 8, 2, &BASIC_BASS, "10000000", 0, ACC_CHROMA_OFF, {{0, 0}}, {{{0, 0}}}, {{0, 0, 0, 0}}};
/* a bar of four beats in sixteenths, a bass of four hits a bar against five roles; one in triplets */
static const acc_role_t FIVE[5] = {{ACC_CHORD, 0, 0}, {ACC_CHORD, 1, 0}, {ACC_CHORD, 2, 0}, {ACC_CHORD, 1, 0}, {ACC_SCALE, 1, 0}};
static const acc_bass_t FIVE_BASS = {"FIVE", 1, "1111", FIVE, 5, 0, 0, 0};
static const acc_bass_t ROOTS = {"ROOTS", 4, "2000100010001000", BASIC_ROLES, 1, 0, 0, 0};
static const acc_style_t SIXTEEN = {"SIXTEEN", 16, 4, &ROOTS, "1000000000000000", 0, ACC_CHROMA_OFF, {{0, "100"}}, {{{0, 0}}}, {{0, 0, 0, 0}}};
static const acc_bass_t TRIP_ROOTS = {"TRIP", 3, "200100100100", BASIC_ROLES, 1, 0, 0, 0};
static const acc_style_t TRIPLETS = {"TRIPLETS", 12, 3, &TRIP_ROOTS, "100000000000", 0, ACC_CHROMA_OFF, {{0, 0}}, {{{0, 0}}}, {{0, 0, 0, 0}}};
static const acc_bass_t WALK = {"WALK", 0, 0, 0, 0, 0, 1, 0};
static const acc_pat_t PAT8 = {"8", 2, "10000000"}, PAT16 = {"16", 4, "1001001000101000"}, PAT3 = {"3", 3, "100"},
                       PATB = {"B", 1, "01"};
extern const acc_bass_t ACC_BASSES[];
extern const unsigned ACC_NBASSES;
extern const acc_pat_t ACC_CHORD_PATS[];
extern const unsigned ACC_NCHORD_PATS;

#define C_DIATONIC 0xAB5u
static const acc_harmony_t C_MAJ = {C_DIATONIC, 0, 0x091u, 0, ACC_NO_BASS};      /* C E G */
static const acc_harmony_t G_MAJ = {C_DIATONIC, 0, 0x884u, 7, ACC_NO_BASS};      /* G B D */
static const acc_harmony_t A_MIN = {C_DIATONIC, 0, 0x211u, 9, ACC_NO_BASS};      /* A C E */
static const acc_harmony_t F_MAJ = {C_DIATONIC, 0, 0x221u, 5, ACC_NO_BASS};      /* F A C */
static const acc_harmony_t C_OVER_E = {C_DIATONIC, 0, 0x091u, 0, 4};             /* C/E */
static const acc_harmony_t SCALE_ONLY = {C_DIATONIC, 2, 0, 0, ACC_NO_BASS};      /* no chord, root D */

typedef struct { uint8_t part, note, vel, on; } ev_t;
static ev_t log_[8192];
static int nlog;
static int bal_[4];                       /* each part's notes begun less its notes ended, whatever the log holds */
static struct { int at; uint8_t note, vel; } late_[4096];   /* hits as played: 128ths of a step from the start */
static int nlate, late_step;
static void late(void *user, uint8_t note, uint8_t vel, uint8_t after)
{
    (void)user;
    if (nlate < 4096) {
        late_[nlate].at = late_step * 128 + after;
        late_[nlate].note = note;
        late_[nlate++].vel = vel;
    }
}

static void emit(void *user, uint8_t part, uint8_t note, uint8_t vel, uint8_t on)
{
    bal_[part & 3] += on ? 1 : -1;
    (void)user;
    if (nlog < 8192) {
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

static int mod12i(int n) { return ((n % 12) + 12) % 12; }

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
    a.change = ACC_CHANGE_STEP;
    acc_set_harmony(&a, &C_MAJ, 0);
    acc_step(&a);
    CHECK("no choice: C", bass_on_at(0), 36);
    acc_set_bottom(&a, 52);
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
    acc_set_bottom(&a, 50);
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
    a.change = ACC_CHANGE_STEP;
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

    /* a chord pattern in place of the style's, when its grid fits the style's (acc_fit) */
    nlog = 0;
    acc_init(&a, &BASIC, emit, 0);
    acc_set_harmony(&a, &C_MAJ, 0);
    a.chord_pat = &PAT8;
    acc_step(&a);
    CHECK("the other pattern: a chord on the first step", held(ACC_PART_CHORD, -1), 3);
    acc_stop(&a);
    nlog = 0;
    a.chord_pat = &PAT3;                 /* (triplets on a grid of two: the style's own) */
    acc_step(&a);
    CHECK("a pattern that does not fit is not used", held(ACC_PART_CHORD, -1), 0);
    acc_stop(&a);
    nlog = 0;
    a.chord_pat = &PAT16;                /* (sixteenths on eighths: read step for step) */
    for (i = 0; i < 4; i++)
        acc_step(&a);
    CHECK("sixteenths read as eighths: hits on steps 0 and 3", on_at(ACC_PART_CHORD, 3) >= 0, 1);
    acc_stop(&a);
    CHECK("the same grid", acc_fit(&BASIC, 2), 1);
    CHECK("beats on eighths", acc_fit(&BASIC, 1), 2);
    CHECK("sixteenths on eighths: step for step", acc_fit(&BASIC, 4), 1);
    CHECK("triplets on eighths", acc_fit(&BASIC, 3), 0);
    CHECK("beats on triplets", acc_fit(&TRIPLETS, 1), 3);
    CHECK("eighths on triplets", acc_fit(&TRIPLETS, 2), 0);
    CHECK("eighths on sixteenths", acc_fit(&SIXTEEN, 2), 2);
    /* written in beats ("01": beats 2 and 4) on sixteenths: a chord on steps 4 and 12 only */
    nlog = 0;
    acc_init(&a, &SIXTEEN, emit, 0);
    acc_set_harmony(&a, &C_MAJ, 0);
    a.chord_pat = &PATB;
    for (i = 0; i < 16; i++) {
        int before = nlog, struck = 0, j;
        acc_step(&a);
        for (j = before; j < nlog; j++)
            struck |= log_[j].part == ACC_PART_CHORD && log_[j].on;
        CHECK("beats 2 and 4", struck, i == 4 || i == 12);
    }
    acc_stop(&a);

    /* the rows go round at their own lengths: a drum row of three steps under a bar of sixteen hits on every third
     * step, across the bar line */
    nlog = 0;
    acc_init(&a, &SIXTEEN, emit, 0);
    acc_set_harmony(&a, &C_MAJ, 0);
    for (i = 0; i < 32; i++) {
        int before = nlog, struck = 0, j;
        acc_step(&a);
        for (j = before; j < nlog; j++)
            struck |= log_[j].part == ACC_PART_DRUM && log_[j].on;
        CHECK("a row of three", struck, i % 3 == 0);
    }
    acc_stop(&a);

    /* rhythm and roles apart: four hits a bar against five roles drift, and meet again after five bars */
    nlog = 0;
    acc_init(&a, &SIXTEEN, emit, 0);
    acc_set_harmony(&a, &C_MAJ, 0);
    a.bass = &FIVE_BASS;
    for (i = 0; i < 16 * 6; i++)
        acc_step(&a);
    {
        static const int WANT[5] = {36, 40, 43, 40, 38};
        for (i = 0; i < 24; i++)
            CHECK("five roles round four beats", bass_on_at(i), WANT[i % 5]);
        CHECK("bar 2 starts on the fifth role", bass_on_at(4), 38);
        CHECK("bar 6 starts on the first again", bass_on_at(20), 36);
    }
    acc_stop(&a);

    /* the approach recipes, each against a target of G (55) in C diatonic */
    {
        static const int WANT[ACC_NRECIPES][3] = {
            {1, 54, 0}, {1, 56, 0}, {1, 50, 0}, {1, 62, 0}, {1, 53, 0}, {1, 57, 0}, {2, 53, 54}, {2, 57, 56},
            {2, 54, 57}, {2, 57, 54}, {2, 53, 56}, {2, 54, 56}, {2, 56, 54}};
        /* which the chromatic setting lets through: off, light, full */
        static const char GATE[3][ACC_NRECIPES + 1] = {"0011110000000", "1011111011000", "1111111111111"};
        int r, c, out[2];
        for (r = 0; r < ACC_NRECIPES; r++) {
            out[0] = out[1] = 0;
            CHECK("recipe: how many notes", acc_recipe(r, 55, C_DIATONIC, out), WANT[r][0]);
            CHECK("recipe: first note", out[0], WANT[r][1]);
            if (WANT[r][0] == 2)
                CHECK("recipe: second note", out[1], WANT[r][2]);
            for (c = 0; c < 3; c++)
                CHECK("recipe: the chromatic gate", acc_recipe_allowed(r, c, 55, &C_MAJ), GATE[c][r] == '1');
        }
        /* the dominant approach to B is F sharp, outside C diatonic: not with the setting off or light */
        CHECK("dominant outside the scale: off", acc_recipe_allowed(ACC_R_LOWER_DOMINANT, ACC_CHROMA_OFF, 59, &C_MAJ), 0);
        CHECK("dominant outside the scale: full", acc_recipe_allowed(ACC_R_LOWER_DOMINANT, ACC_CHROMA_FULL, 59, &C_MAJ), 1);
        CHECK("a scale neighbour with no scale", acc_recipe(ACC_R_LOWER_SCALAR, 55, 0, out), 0);
    }

    /* WALK: a note a beat; every bar starts on the bottom note; with the chromatic setting off every note is in the
     * scale or the chord; no note is played twice running; the same seed gives the same line, another seed another */
    {
        int seed, first[64], same = 1, differ = 0;
        for (seed = 1; seed <= 3; seed++) {
            int bad = 0, rep = 0, nb = 0, wrong_start = 0, lo = 127, hi = 0;
            nlog = 0;
            acc_init(&a, &SIXTEEN, emit, 0);
            acc_seed(&a, (uint32_t)(seed == 3 ? 1 : seed));
            a.bass = &WALK;
            a.chroma = ACC_CHROMA_OFF;
            acc_set_harmony(&a, &C_MAJ, 0);
            for (i = 0; i < 16 * 8; i++) {
                if (i == 16 * 4)
                    acc_set_harmony(&a, &A_MIN, 0);
                acc_step(&a);
            }
            for (i = 0; i < nlog; i++)
                if (log_[i].part == ACC_PART_BASS && log_[i].on) {
                    int note = log_[i].note, bar = nb / 4;
                    if (!((C_DIATONIC | 0x091u | 0x211u) >> (note % 12) & 1u))
                        bad++;
                    if (nb && note == first[63])
                        rep++;
                    if (nb % 4 == 0 && note % 12 != (bar < 4 ? 0 : 9))
                        wrong_start++;
                    if (nb < 32) {
                        if (seed == 1)
                            first[nb] = note;
                        else if (seed == 2)
                            differ |= first[nb] != note;
                        else
                            same &= first[nb] == note;
                    }
                    first[63] = note;
                    lo = note < lo ? note : lo;
                    hi = note > hi ? note : hi;
                    nb++;
                }
            CHECK("walk: a note a beat", nb, 32);
            CHECK("walk: in the scale or the chord", bad, 0);
            CHECK("walk: no note twice running", rep, 0);
            CHECK("walk: each bar starts on the bottom note", wrong_start, 0);
            CHECK("walk: stays in its register", lo >= 24 && hi <= 60, 1);
            acc_stop(&a);
            CHECK("walk: released", held(ACC_PART_BASS, -1), 0);
        }
        CHECK("walk: the same seed, the same line", same, 1);
        CHECK("walk: another seed, another line", differ, 1);
    }
    /* WALK with the setting full: the note before each bar's first is one of the recipes' last notes (a semitone
     * or a scale step from it, or the dominant approach) */
    nlog = 0;
    acc_init(&a, &SIXTEEN, emit, 0);
    acc_seed(&a, 7);
    a.bass = &WALK;
    a.chroma = ACC_CHROMA_FULL;
    acc_set_harmony(&a, &C_MAJ, 0);
    for (i = 0; i < 16 * 8; i++)
        acc_step(&a);
    for (i = 4; i < 32; i += 4) {
        int d = bass_on_at(i) - bass_on_at(i - 1);
        CHECK("walk: an approach into the bar", d == 1 || d == -1 || d == 2 || d == -2 || d == 5 || d == -7, 1);
    }
    acc_stop(&a);
    /* WALK when the next harmony is known: the bar's last note approaches the next bottom note (G), not this one */
    nlog = 0;
    acc_init(&a, &SIXTEEN, emit, 0);
    acc_seed(&a, 3);
    a.bass = &WALK;
    a.chroma = ACC_CHROMA_LIGHT;
    acc_set_harmony(&a, &C_MAJ, &G_MAJ);
    for (i = 0; i < 16; i++)
        acc_step(&a);
    {
        int d = mod12i(7 - bass_on_at(3));
        CHECK("walk: aimed at the next harmony", d == 1 || d == 2 || d == 11 || d == 10 || d == 5, 1);
    }
    acc_stop(&a);
    /* WALK on triplets and on a style whose own bass has one note a bar: still a note a beat */
    nlog = 0;
    acc_init(&a, &TRIPLETS, emit, 0);
    a.bass = &WALK;
    acc_set_harmony(&a, &C_MAJ, 0);
    for (i = 0; i < 24; i++)
        acc_step(&a);
    CHECK("walk on triplets: a note a beat", bass_on_at(7) >= 0 && bass_on_at(8) < 0, 1);
    acc_stop(&a);
    /* the walk's rhythm (issue #49), SOME and BUSY, in sixteenths and in triplets, over seeds: notes fall off the
     * beat and beats are passed over (BUSY more than SOME), each bar still starts on the bottom note, every note is
     * in the scale or the chord with the chromatic setting off, a skip is soft, and with the setting full a note
     * outside the harmony is followed by one inside it within a tone */
    {
        static const acc_style_t *const ST[2] = {&SIXTEEN, &TRIPLETS};
        int w, sty, seed, counts[3] = {0, 0, 0};
        for (w = ACC_WALK_PLAIN; w <= ACC_WALK_BUSY; w++)
            for (sty = 0; sty < 2; sty++)
                for (seed = 1; seed <= 6; seed++) {
                    const int spb = ST[sty]->steps_per_beat, steps = ST[sty]->steps;
                    int off = 0, passed = 0, wrong_start = 0, soft_on_beat = 0, unresolved = 0, last_out = -1, chroma;
                    for (chroma = ACC_CHROMA_OFF; chroma <= ACC_CHROMA_FULL; chroma += 2) {
                        bad = 0;
                        bal_[ACC_PART_BASS] = 0;
                        acc_init(&a, ST[sty], emit, 0);
                        acc_seed(&a, (uint32_t)seed * 77u);
                        a.bass = &WALK;
                        a.walk_rhythm = (uint8_t)w;
                        a.chroma = (uint8_t)chroma;
                        acc_set_harmony(&a, &C_MAJ, 0);
                        for (i = 0; i < steps * 16; i++) {
                            int j, got = -1, vel = 0;
                            nlog = 0;
                            acc_step(&a);
                            for (j = 0; j < nlog; j++)
                                if (log_[j].part == ACC_PART_BASS && log_[j].on)
                                    got = log_[j].note, vel = log_[j].vel;
                            if (got < 0) {
                                passed += i % spb == 0;
                                continue;
                            }
                            off += i % spb != 0;
                            if (i % steps == 0 && got % 12 != 0)
                                wrong_start++;
                            if (vel < 70 && i % spb == 0)
                                soft_on_beat++;
                            if (!((C_DIATONIC | 0x091u) >> (got % 12) & 1u)) {
                                bad++;
                                if (last_out >= 0)
                                    unresolved++;        /* (two outside running: the double approaches) */
                                last_out = got;
                            } else {
                                if (last_out >= 0 && (got - last_out > 2 || last_out - got > 2))
                                    unresolved += 2;
                                last_out = -1;
                            }
                        }
                        acc_stop(&a);
                        CHECK("walk rhythm: nothing left sounding", bal_[ACC_PART_BASS], 0);
                        if (chroma == ACC_CHROMA_OFF)
                            CHECK("walk rhythm: in the scale or the chord with the setting off", bad, 0);
                        else
                            CHECK("walk rhythm: an approach note still arrives", unresolved > 16 * 2, 0);
                        last_out = -1;
                        unresolved = 0;
                    }
                    CHECK("walk rhythm: each bar starts on the bottom note", wrong_start, 0);
                    CHECK("walk rhythm: a soft note is never on the beat", soft_on_beat, 0);
                    if (w == ACC_WALK_PLAIN)
                        CHECK("walk rhythm: PLAIN is a note a beat and no more", off + passed, 0);
                    counts[w] += off + passed;
                }
        CHECK("walk rhythm: SOME varies it", counts[ACC_WALK_SOME] > 40, 1);
        CHECK("walk rhythm: BUSY varies it more", counts[ACC_WALK_BUSY] > counts[ACC_WALK_SOME] * 3 / 2, 1);
    }

    /* a bass pattern written step by step (issue #33): a hit takes the role of its own step, whatever was played
     * before it, so taking a hit away moves no other note */
    {
        static const acc_role_t R[8] = {{ACC_CHORD, 0, 0}, {ACC_REST, 0, 0}, {ACC_CHORD, 1, 0}, {ACC_REST, 0, 0},
                                        {ACC_CHORD, 2, 0}, {ACC_REST, 0, 0}, {ACC_CHORD, 0, 1}, {ACC_REST, 0, 0}};
        static const acc_bass_t ALL = {"MINE", 4, "10101010", R, 8, ACC_PER_STEP, 0, 0};
        static const acc_bass_t LESS = {"MINE", 4, "10001010", R, 8, ACC_PER_STEP, 0, 0};
        int k;
        for (k = 0; k < 2; k++) {
            int got[8], n = 0;
            acc_init(&a, &SIXTEEN, emit, 0);
            a.bass = k ? &LESS : &ALL;
            acc_set_harmony(&a, &C_MAJ, 0);
            for (i = 0; i < 8; i++) {
                int j;
                nlog = 0;
                acc_step(&a);
                for (j = 0; j < nlog; j++)
                    if (log_[j].part == ACC_PART_BASS && log_[j].on && n < 8)
                        got[n++] = log_[j].note;
            }
            if (!k)
                CHECK("own bass: bottom, tone 2, tone 3, octave", n == 4 && got[1] == got[0] + 4 && got[2] == got[0] + 7
                      && got[3] == got[0] + 12 && got[0] % 12 == 0, 1);
            else
                CHECK("own bass: a hit taken away moves no other", n == 3 && got[1] == got[0] + 7
                      && got[2] == got[0] + 12, 1);
            acc_stop(&a);
        }
    }

    /* a pattern of the player's own in place of the style's drums (issue #33): its rows are played, each going round
     * at its own length (twelve steps against a bar of sixteen drift), the style's rows are not, a fill-in is still
     * the style's, and a grid that does not fit the style (sixteenths on triplets) leaves the style's drums */
    {
        static const acc_drum_t MINE[3] = {{20, "2000100000000000"}, {21, "100000000000"}, {22, 0}};
        int c20 = 0, c21 = 0, c0 = 0, first21 = -1, second21 = -1, acc20 = 0;
        acc_init(&a, &SIXTEEN, emit, 0);
        a.udrum = MINE;
        a.udrum_n = 3;
        a.udrum_spb = 4;
        acc_set_harmony(&a, &C_MAJ, 0);
        for (i = 0; i < 48; i++) {
            int j;
            nlog = 0;
            acc_step(&a);
            for (j = 0; j < nlog; j++)
                if (log_[j].part == ACC_PART_DRUM && log_[j].on) {
                    c20 += log_[j].note == 20;
                    acc20 += log_[j].note == 20 && log_[j].vel > 100;
                    c0 += log_[j].note == 0;
                    if (log_[j].note == 21) {
                        if (c21 == 1)
                            second21 = i;
                        if (c21 == 0)
                            first21 = i;
                        c21++;
                    }
                }
        }
        CHECK("own drums: the row of sixteen, twice a bar for three bars", c20, 6);
        CHECK("own drums: its accents", acc20, 3);
        CHECK("own drums: the row of twelve goes round at twelve", first21 == 0 && second21 == 12 && c21 == 4, 1);
        CHECK("own drums: the style's own row is not played", c0, 0);
        acc_stop(&a);
        acc_init(&a, &TRIPLETS, emit, 0);
        a.udrum = MINE;
        a.udrum_n = 3;
        a.udrum_spb = 4;
        nlog = 0;
        for (i = 0; i < 12; i++)
            acc_step(&a);
        c20 = 0;
        for (i = 0; i < nlog; i++)
            c20 += log_[i].part == ACC_PART_DRUM && log_[i].on && log_[i].note == 20;
        CHECK("own drums: no fit, the style's drums", c20, 0);
        acc_stop(&a);
    }
    /* the bottom note as a note: of the twelve keys of the lowest octave (53..64), a higher one never gives a lower
     * chord or a lower bass, in any chord here; and a chord tone on the bottom stays the same tone, as near as it
     * can be, when the chord changes */
    {
        static const acc_harmony_t *const H[4] = {&C_MAJ, &G_MAJ, &A_MIN, &F_MAJ};
        int c, key;
        for (c = 0; c < 4; c++) {
            int last_chord = -1, last_bass = -1;
            for (key = 53; key <= 64; key++) {
                int j, chord_lo = 128, bass = -1;
                nlog = 0;
                acc_init(&a, &BASIC, emit, 0);
                a.bass_lo = 48;
                a.chord_lo = 55;
                a.chord_hi = 79;
                a.change = ACC_CHANGE_STEP;
                acc_set_harmony(&a, H[c], 0);
                acc_step(&a);
                acc_stop(&a);
                nlog = 0;
                acc_set_bottom(&a, key);
                for (i = 0; i < 8; i++)
                    acc_step(&a);
                for (j = 0; j < nlog; j++) {
                    if (log_[j].part == ACC_PART_CHORD && log_[j].on && log_[j].note < chord_lo)
                        chord_lo = log_[j].note;
                    if (log_[j].part == ACC_PART_BASS && log_[j].on && bass < 0)
                        bass = log_[j].note;
                }
                CHECK("a higher key, no lower chord", chord_lo >= last_chord, 1);
                CHECK("a higher key, no lower bass", bass >= last_bass, 1);
                CHECK("the bass is an octave under the key", bass, key - 12);
                if (H[c]->chord >> (key % 12) & 1u)
                    CHECK("a chord tone chosen is the chord's lowest note", chord_lo, key);
                last_chord = chord_lo;
                last_bass = bass;
                acc_stop(&a);
            }
        }
        nlog = 0;
        acc_init(&a, &HELD, emit, 0);
        a.change = ACC_CHANGE_STEP;
        acc_set_harmony(&a, &C_MAJ, 0);
        acc_step(&a);
        acc_set_bottom(&a, 64);              /* E4: the third */
        acc_set_harmony(&a, &F_MAJ, 0);
        for (i = 1; i < 9; i++)
            acc_step(&a);
        CHECK("the third stays on the bottom, near where it was: A", a.bottom_note, 69);
        CHECK("and the chord stands on it", a.chord_notes[0], 69);
        acc_stop(&a);
    }

    /* every style: whole beats; its own bass is on its grid; two bars of it, with each bass line and each chord
     * rhythm of the bank, leave nothing sounding after stop */
    for (k = 0; k < ACC_NSTYLES; k++) {
        const acc_style_t *s = &ACC_STYLES[k];
        unsigned bk, pk;
        CHECK("whole beats", s->steps % s->steps_per_beat, 0);
        CHECK("its own bass on its own grid", s->bass->steps_per_beat, s->steps_per_beat);
        for (bk = 0; bk < ACC_NBASSES; bk++)
            for (pk = 0; pk < ACC_NCHORD_PATS; pk += bk ? ACC_NCHORD_PATS : 1) {
                nlog = 0;
                acc_init(&a, s, emit, 0);
                a.bass = bk ? &ACC_BASSES[bk] : 0;
                a.chord_pat = &ACC_CHORD_PATS[pk];
                acc_set_harmony(&a, &C_MAJ, &G_MAJ);
                for (i = 0; i < 2 * s->steps; i++)
                    acc_step(&a);
                CHECK("it plays a bass", bass_on_at(0) >= 0, 1);
                acc_stop(&a);
                CHECK(s->name, held(ACC_PART_BASS, -1) + held(ACC_PART_CHORD, -1) + held(ACC_PART_DRUM, -1), 0);
            }
    }
    /* the drummers' beats (grooves.inc): each is a bar of four with a bass, chords, and figures for its fills; its rows
     * are one or two bars long, every hit written is struck (the second bar's too, then the first again), at its own
     * loudness, and nothing is left sounding */
    CHECK("there are drummers' beats", ACC_NGROOVES >= 50, 1);
    for (k = 0; k < ACC_NGROOVES; k++) {
        const acc_style_t *s = &ACC_GROOVES[k];
        unsigned r, n, len, bad = 0, st;
        CHECK("a bar of four", s->steps, 4 * s->steps_per_beat);
        CHECK("its bass on its grid", s->bass->steps_per_beat, s->steps_per_beat);
        CHECK("its name fits the screen", strlen(s->name) <= 14, 1);
        CHECK("its fills have figures", s->fill[0][0].rhythm && s->fillp[0].bass && s->fillp[0].chord && s->fill[1][0].rhythm
              && s->fillp[1].bass && s->fillp[1].chord, 1);
        for (n = 0; n < ACC_NSTYLES + ACC_NGROOVES; n++)
            if (n != ACC_NSTYLES + k)
                bad += !strcmp(s->name, n < ACC_NSTYLES ? ACC_STYLES[n].name : ACC_GROOVES[n - ACC_NSTYLES].name);
        CHECK("its name is its own", bad, 0);
        for (r = 0; r < ACC_DRUMS && s->drum[r].rhythm; r++) {
            len = (unsigned)strlen(s->drum[r].rhythm);
            CHECK("one bar or two", len == s->steps || len == 2u * s->steps, 1);
            CHECK("written in 0 to 3", strspn(s->drum[r].rhythm, "0123"), len);
        }
        CHECK("it has drums", r > 0, 1);
        acc_init(&a, s, emit, 0);
        acc_set_harmony(&a, &C_MAJ, &G_MAJ);
        for (st = 0; st < 4u * s->steps; st++) {
            nlog = 0;
            acc_step(&a);
            for (r = 0; r < ACC_DRUMS && s->drum[r].rhythm; r++) {
                char c = s->drum[r].rhythm[st % strlen(s->drum[r].rhythm)];
                int want = c == '3' ? 45 : c == '2' ? 120 : c == '1' ? 90 : 0, got = 0;
                for (i = 0; i < nlog; i++)
                    if (log_[i].on && log_[i].part == ACC_PART_DRUM && log_[i].note == s->drum[r].sound)
                        got = log_[i].vel;
                bad += got != want;
            }
        }
        CHECK(s->name, bad, 0);
        acc_stop(&a);
    }
    /* the drummers' fills (issue #66): each is whole, wherever it is asked for: it ends on a bar line, begins less than a
     * bar after it is asked for, every hit is at its own place, the style's drums are out while it plays and back after,
     * and a figure for the bass and the chords comes only with a fill of just the bar */
    CHECK("there are drummers' fills", ACC_NPLAYED > 600, 1);
    {
        unsigned bad = 0, notend = 0, long_wait = 0, own = 0, back = 0, badfig = 0, lens = 0, q;
        for (q = 0; q < ACC_NPLAYED; q++) {
            const acc_played_t *p = &ACC_PLAYED[q];
            const acc_style_t *s = &ACC_STYLES[p->steps_per_beat == 4 ? 0 : 3];
            const unsigned at = q * 7u % s->steps, len = (unsigned)p->beats * p->steps_per_beat;
            unsigned st, j, end;
            int w;
            lens |= 1u << p->beats;
            for (j = 0; j < p->n; j++)
                bad += p->hit[j].step >= len || p->hit[j].row > 10 || !p->hit[j].vel || p->hit[j].off < -64 || p->hit[j].off > 63
                       || (j && p->hit[j].step < p->hit[j - 1].step);
            acc_init(&a, s, emit, 0);
            a.late = late;
            acc_set_harmony(&a, &C_MAJ, 0);
            for (st = 0; st < s->steps + at; st++)
                acc_step(&a);
            nlate = 0;
            w = acc_fill_played(&a, p, q % 5u == 0, 1);
            long_wait += w < 0 || w >= (int)s->steps;
            badfig += (a.lfill[0] != 0) != (len == s->steps);
            end = st + (unsigned)w + len;
            notend += end % s->steps != 0;
            for (; st < end; st++) {
                const int before = nlog = 0;
                late_step = (int)st;
                acc_step(&a);
                for (i = before; i < nlog; i++)
                    own += log_[i].part == ACC_PART_DRUM && log_[i].on && st >= end - len;
            }
            notend += a.played != 0;
            for (j = 0; j < p->n; j++) {
                const acc_feel_t *h = &p->hit[j];
                const int t = (int)(end - len + h->step) * 128 + (q % 5u ? h->off : 0);
                int got = 0;
                for (i = 0; i < nlate; i++)
                    got += late_[i].note == ACC_FILL_DRUM[h->row]
                           && (late_[i].at == t || (!w && !h->step && h->off < 0 && late_[i].at == t - h->off));
                bad += !got;
            }
            bad += q % 5u ? nlate != p->n : nlate > p->n;
            nlog = 0;
            acc_step(&a);
            for (i = 0, j = 0; i < nlog; i++)
                j += log_[i].part == ACC_PART_DRUM && log_[i].on;
            back += !j;
        }
        CHECK("every hit of every fill at its own place", bad, 0);
        CHECK("every fill ends on a bar line", notend, 0);
        CHECK("none begins a bar late or more", long_wait, 0);
        CHECK("the style's drums are out while it plays", own, 0);
        CHECK("and back on the 1", back, 0);
        CHECK("a figure only with a fill of the bar", badfig, 0);
        CHECK("lengths from one beat to four bars", (lens >> 1 & 1u) && (lens >> 8 & 1u) && (lens >> 16 & 1u), 1);
        acc_init(&a, &ACC_STYLES[0], emit, 0);
        CHECK("not without a way to place it", acc_fill_played(&a, &ACC_PLAYED[0], 0, 0), -1);
    }
    /* .. and the same beats as they were played (issue #62): over the fifth to the eighth bar every hit is given once,
     * at its own place and loudness; from the start the first ones that come early are on the 1; a fill-in has the
     * drums to itself; and the rows strike nothing */
    for (k = 0; k < ACC_NGROOVES; k++) {
        const acc_style_t *s = &ACC_GROOVES[k];
        const acc_feels_t *f = &ACC_GROOVE_FEEL[k];
        unsigned st, j, c = 2u * s->steps, bad = 0, off_grid = 0, early = 0;
        CHECK("it has its hits as played", f->n > 8, 1);
        for (j = 0; j < f->n; j++) {
            const acc_feel_t *h = &f->hit[j];
            bad += h->step >= c || h->row >= ACC_DRUMS || !s->drum[h->row].rhythm || h->off < -64 || h->off > 64
                   || !h->vel || h->vel > 127 || (j && h->step < f->hit[j - 1].step);
            if (!bad)
                bad += s->drum[h->row].rhythm[h->step % strlen(s->drum[h->row].rhythm)] == '0';
            off_grid += h->off != 0;
            early += h->step == 0 && h->off < 0;
        }
        CHECK("its hits are in order, each on a step the rows have", bad, 0);
        CHECK("it is off the grid", off_grid > f->n / 4u, 1);
        acc_init(&a, s, emit, 0);
        a.feel = f;
        a.late = late;
        acc_set_harmony(&a, &C_MAJ, &G_MAJ);
        nlate = nlog = 0;
        for (st = 0; st < 4u * c; st++) {
            late_step = (int)st;
            acc_step(&a);
            if (st == 0) {
                for (j = 0, i = 0; i < nlate; i++)
                    j += late_[i].at == 0;
                CHECK("the early ones of the first step are on it", j >= early, 1);
            }
        }
        for (i = 0, bad = 0; i < nlog; i++)
            bad += log_[i].part == ACC_PART_DRUM;
        CHECK("the rows are not struck", bad, 0);
        for (j = 0; j < f->n; j++) {
            const acc_feel_t *h = &f->hit[j];
            int at = (int)(2u * c + h->step) * 128 + h->off, got = 0, same = 0;
            unsigned q;
            for (i = 0; i < nlate; i++)
                got += late_[i].at == at && late_[i].vel == h->vel && late_[i].note == s->drum[h->row].sound;
            for (q = 0; q < f->n; q++)
                same += f->hit[q].step == h->step && f->hit[q].off == h->off && f->hit[q].vel == h->vel
                        && s->drum[f->hit[q].row].sound == s->drum[h->row].sound;
            bad += got != same;
        }
        CHECK(s->name, bad, 0);
        CHECK("four times round", (unsigned)nlate >= 4u * f->n && (unsigned)nlate <= 4u * f->n + early, 1);
        acc_stop(&a);
        acc_step(&a);
        acc_fill(&a);                    /* (in the bar's first beat: the fill is the rest of this bar) */
        nlate = 0;
        for (st = 1; st + 1u < s->steps; st++)
            acc_step(&a);
        CHECK("a fill has the drums to itself", nlate, 0);
        acc_step(&a);                    /* its last step: the early hits of the bar after it, and no more */
        for (j = 0, bad = 0; j < f->n; j++)
            bad += f->hit[j].step == s->steps && f->hit[j].off < 0;
        CHECK("the bar after a fill has its early hits", nlate, (int)bad);
        a.feel = 0;
        nlate = 0;
        acc_step(&a);
        CHECK("on the grid again", nlate, 0);
        acc_stop(&a);
    }
    /* every bass line of the bank goes on at least one style, and the ones in beats on all of them */
    {
        unsigned bk;
        for (bk = 2; bk < ACC_NBASSES; bk++) {
            int fits = 0;
            for (k = 0; k < ACC_NSTYLES; k++)
                fits += acc_fit(&ACC_STYLES[k], ACC_BASSES[bk].steps_per_beat) != 0;
            CHECK(ACC_BASSES[bk].name, fits >= 1 && (ACC_BASSES[bk].steps_per_beat != 1 || fits == (int)ACC_NSTYLES), 1);
        }
    }

    /* ---- a contour bass ---- */
    {
        static const acc_harmony_t F_IN_F = {0x6B5u, 5, 0x221u, 5, ACC_NO_BASS};   /* F A C in the scale of F */
        /* four bars of sixteenths over a style of one bar: a hit at the head of each bar, and one more in the last */
        static const acc_bass_t FOUR = {"FOUR", 4,
            "2000000000000000" "1000000000000000" "1000000000000000" "1000000000001000", 0, 0, 0, 0, "suuud"};
        /* the first of the loop */
        CHECK("contour: the bottom note first", acc_contour_note(&C_MAJ, 'u', -1, 48, ACC_MOVE_CHORD, 1), 48);
        CHECK("contour: the same", acc_contour_note(&C_MAJ, 's', 52, 48, ACC_MOVE_SCALE, 0), 52);
        CHECK("contour: up a chord tone", acc_contour_note(&C_MAJ, 'u', 48, 48, ACC_MOVE_CHORD, 0), 52);
        CHECK("contour: down a chord tone", acc_contour_note(&C_MAJ, 'd', 48, 48, ACC_MOVE_CHORD, 0), 43);
        CHECK("contour: up a scale step", acc_contour_note(&C_MAJ, 'u', 48, 48, ACC_MOVE_SCALE, 1), 50);
        CHECK("contour: down a scale step", acc_contour_note(&C_MAJ, 'd', 48, 48, ACC_MOVE_SCALE, 1), 47);
        CHECK("contour: mixed, on a beat: a chord tone", acc_contour_note(&C_MAJ, 'u', 48, 48, ACC_MOVE_MIXED, 1), 52);
        CHECK("contour: mixed, between beats: a scale step", acc_contour_note(&C_MAJ, 'u', 48, 48, ACC_MOVE_MIXED, 0), 50);
        CHECK("contour: no chord, the scale", acc_contour_note(&SCALE_ONLY, 'u', 50, 50, ACC_MOVE_CHORD, 1), 52);
        /* the fold: more than an octave from the bottom note comes an octave back */
        CHECK("contour: folded down", acc_contour_note(&C_MAJ, 'u', 60, 48, ACC_MOVE_CHORD, 1), 52);
        CHECK("contour: folded up", acc_contour_note(&C_MAJ, 'd', 36, 48, ACC_MOVE_SCALE, 1), 47);
        CHECK("contour: an octave off stays", acc_contour_note(&C_MAJ, 'u', 55, 48, ACC_MOVE_CHORD, 1), 60);
        /* the same note in a harmony that has not got it: its nearest neighbour there */
        CHECK("contour: the same, moved into the harmony", acc_contour_note(&F_IN_F, 's', 59, 53, ACC_MOVE_MIXED, 1), 60);
        CHECK("contour: the same, still in the harmony", acc_contour_note(&F_IN_F, 's', 52, 53, ACC_MOVE_MIXED, 1), 52);

        /* four bars against one: the line goes round once in four of the style's bars, and begins again */
        nlog = 0;
        acc_init(&a, &SIXTEEN, emit, 0);
        a.bass = &FOUR;
        a.move = ACC_MOVE_CHORD;
        acc_set_harmony(&a, &C_MAJ, 0);
        for (i = 0; i < 64; i++)
            acc_step(&a);
        CHECK("four bars: five notes", held(ACC_PART_BASS, -1) >= 0 && bass_on_at(4) >= 0 && bass_on_at(5) < 0, 1);
        CHECK("four bars: 1", bass_on_at(0), 36);
        CHECK("four bars: 2", bass_on_at(1), 40);
        CHECK("four bars: 3", bass_on_at(2), 43);
        CHECK("four bars: 4", bass_on_at(3), 48);
        CHECK("four bars: 5", bass_on_at(4), 43);
        CHECK("four bars: the style went round four times", a.pos[0], 0);
        acc_step(&a);
        CHECK("four bars: round again from the bottom note", bass_on_at(5), 36);
        /* stopped in the middle and started: from the first note */
        for (i = 0; i < 20; i++)
            acc_step(&a);
        acc_stop(&a);
        nlog = 0;
        for (i = 0; i < 17; i++)
            acc_step(&a);
        CHECK("four bars: started again at its head", bass_on_at(0), 36);
        CHECK("four bars: and its second note", bass_on_at(1), 40);
        /* the harmony changes in the middle: the next note is found in the new one, from the last sounded */
        a.change = ACC_CHANGE_STEP;
        acc_set_harmony(&a, &G_MAJ, 0);
        for (i = 0; i < 16; i++)
            acc_step(&a);
        CHECK("contour: up from E into G major", bass_on_at(2), 43);
        for (i = 0; i < 16; i++)
            acc_step(&a);
        CHECK("contour: and on", bass_on_at(3), 47);
        acc_stop(&a);
        CHECK("contour: nothing left sounding", held(ACC_PART_BASS, -1), 0);
    }
    /* the bank's contour lines: a letter for every hit; and through four bars and a change of harmony, with the
     * chromatic setting off or full, in every way of moving, no note outside the scale and the chord, and none
     * more than an octave from the bottom note */
    {
        unsigned bk, sk, mv;
        int ncont = 0;
        for (bk = 0; bk < ACC_NBASSES; bk++) {
            const acc_bass_t *b = &ACC_BASSES[bk];
            int hits = 0, letters = 0;
            if (!b->contour)
                continue;
            ncont++;
            for (i = 0; b->rhythm[i]; i++)
                hits += b->rhythm[i] != '0';
            while (b->contour[letters])
                letters++;
            CHECK(b->name, letters, hits);
            CHECK("four bars long", i == 16 * b->steps_per_beat, 1);
            for (sk = 0; sk < ACC_NSTYLES; sk++)
                for (mv = 0; mv < 3 && acc_fit(&ACC_STYLES[sk], b->steps_per_beat); mv++) {
                    int j, base = 36, bad_notes = 0, n_on = 0;
                    nlog = 0;
                    acc_init(&a, &ACC_STYLES[sk], emit, 0);
                    a.bass = b;
                    a.move = (uint8_t)mv;
                    a.chroma = mv ? ACC_CHROMA_FULL : ACC_CHROMA_OFF;
                    acc_set_harmony(&a, &C_MAJ, 0);
                    for (j = 0; j < 8 * ACC_STYLES[sk].steps; j++) {
                        if (j == 3 * ACC_STYLES[sk].steps + 2) {
                            acc_set_harmony(&a, &A_MIN, 0);
                            base = 45;
                        }
                        acc_step(&a);
                    }
                    for (j = 0; j < nlog; j++)
                        if (log_[j].part == ACC_PART_BASS && log_[j].on) {
                            n_on++;
                            bad_notes += !(C_DIATONIC >> log_[j].note % 12 & 1u);
                            bad_notes += log_[j].note < 36 - 12 || log_[j].note > base + 12;
                        }
                    CHECK(b->name, bad_notes, 0);
                    CHECK("it plays", n_on > 4, 1);
                }
        }
        CHECK("the SHAPE lines", ncont, 20);
    }

    /* the layers apart: each keeps its own place, and all of them together is acc_step */
    {
        int drums = 0, basses = 0;
        nlog = 0;
        acc_init(&a, &BASIC, emit, 0);
        acc_set_harmony(&a, &C_MAJ, 0);
        for (i = 0; i < 40; i++) {       /* five bars of the drums in the time of four of the rest */
            acc_step_layers(&a, ACC_L_DRUM);
            if (i < 32)
                acc_step_layers(&a, ACC_L_BASS | ACC_L_CHORD);
        }
        for (i = 0; i < nlog; i++) {
            drums += log_[i].part == ACC_PART_DRUM && log_[i].on && log_[i].note == 0;
            basses += log_[i].part == ACC_PART_BASS && log_[i].on;
        }
        CHECK("drums: five bars of kicks", drums, 10);
        CHECK("drums: back at the bar's first step", a.pos[2], 0);
        CHECK("bass: four bars", a.cnt[0], 32);
        CHECK("bass: its own notes", basses > 0, 1);
        CHECK("chords: four bars", a.cnt[1], 32);
        acc_stop(&a);
        CHECK("stop: every layer at the start", a.cnt[0] + a.cnt[1] + a.cnt[2] + a.pos[2], 0);
    }

    /* a fill-in: the rest of this bar; in the bar's last beat, the whole of the next; the two fills in turn */
    {
        int f7 = 0, f8 = 0, own = 0, f9 = 0, bass = 0;
        nlog = 0;
        acc_init(&a, &BASIC, emit, 0);
        acc_set_harmony(&a, &C_MAJ, 0);
        acc_step(&a);
        acc_step(&a);                    /* two steps of the bar are played */
        acc_fill(&a);
        nlog = 0;
        for (i = 2; i < 8; i++)
            acc_step(&a);
        for (i = 0; i < nlog; i++) {
            f7 += log_[i].part == ACC_PART_DRUM && log_[i].on && log_[i].note == 7;
            f8 += log_[i].part == ACC_PART_DRUM && log_[i].on && log_[i].note == 8;
            own += log_[i].part == ACC_PART_DRUM && log_[i].on && log_[i].note < 3;
            bass += log_[i].part == ACC_PART_BASS && log_[i].on;
        }
        CHECK("fill: the rest of its first row", f7, 2);
        CHECK("fill: its second row", f8, 4);
        CHECK("fill: the style's own drums wait", own, 0);
        CHECK("fill: the bass plays on", bass > 0, 1);
        nlog = 0;
        acc_step(&a);                    /* the next bar's first step: the drums' own again */
        CHECK("fill: over at the bar line", on_at(ACC_PART_DRUM, 0), 0);
        CHECK("fill: none now", a.fill, 0);
        for (i = 1; i < 7; i++)
            acc_step(&a);
        acc_fill(&a);                    /* in the last beat (step 6 of 8, two steps a beat) */
        nlog = 0;
        acc_step(&a);
        for (i = 0; i < nlog; i++)
            f9 += log_[i].part == ACC_PART_DRUM && log_[i].on && log_[i].note >= 7;
        CHECK("fill in the last beat: this bar ends as it was", f9, 0);
        nlog = 0;
        for (i = 0; i < 8; i++)
            acc_step(&a);
        for (f9 = own = i = 0; i < nlog; i++) {
            f9 += log_[i].part == ACC_PART_DRUM && log_[i].on && log_[i].note == 9;
            own += log_[i].part == ACC_PART_DRUM && log_[i].on && log_[i].note < 9;
        }
        CHECK("fill in the last beat: the whole next bar, the second fill", f9, 4);
        CHECK("fill in the last beat: nothing else", own, 0);
        nlog = 0;
        acc_step(&a);
        CHECK("then the drums' own", on_at(ACC_PART_DRUM, 0), 0);
        acc_stop(&a);
        nlog = 0;
        acc_init(&a, &HELD, emit, 0);    /* a style with no fill: nothing happens */
        acc_fill(&a);
        CHECK("no fill to play", a.fill, 0);
    }

    /* every style: its fills are a bar long on its grid, and every drum row is as long as the bar divides */
    for (k = 0; k < ACC_NSTYLES; k++) {
        const acc_style_t *s = &ACC_STYLES[k];
        int r, f, ok = 1, rows = 0;
        for (f = 0; f < ACC_FILLS; f++)
            for (r = 0; r < ACC_DRUMS; r++)
                if (s->fill[f][r].rhythm) {
                    ok &= strlen(s->fill[f][r].rhythm) == s->steps;
                    rows++;
                }
        for (r = 0; r < ACC_DRUMS; r++)
            if (s->drum[r].rhythm)
                ok &= s->steps % strlen(s->drum[r].rhythm) == 0;
        CHECK(s->name, ok && rows > 0 && s->fill[0][0].rhythm != 0, 1);
    }

    /* the clock at a ratio: fed the same frames, the second count has n beats to the clock's m, and their bars'
     * first ticks fall in the same block, however long it runs and whatever the tempo and the block */
    {
        static const uint8_t RATIO[][2] = {{1, 2}, {2, 3}, {3, 4}, {4, 5}, {7, 8}, {1, 1}, {8, 7}, {5, 4}, {4, 3},
                                           {3, 2}, {5, 3}, {7, 4}, {2, 1}};
        static const uint16_t BPM[] = {600, 1200, 1337, 2999};
        static const uint16_t BLOCK[] = {256, 64, 97};
        unsigned q, bi, ki;
        for (q = 0; q < sizeof RATIO / sizeof RATIO[0]; q++)
            for (bi = 0; bi < 4; bi++)
                for (ki = 0; ki < 3; ki++) {
                    clk_t c;
                    clk_rate_t r;
                    uint32_t n = RATIO[q][0], m = RATIO[q][1], t, tp, meets = 0, apart = 0;
                    clk_start(&c);
                    clk_rate_start(&r, n, m);
                    while (c.tick < 24u * m * 40u + 1u) {
                        uint32_t fb = BLOCK[ki], fp = BLOCK[ki];
                        int base = -1, poly = -1;
                        while (clk_advance(&c, fb, BPM[bi], &t)) {
                            fb = 0;
                            if (t % (24u * m) == 0)
                                base = (int)(t / (24u * m));
                        }
                        while (clk_rate_advance(&r, fp, BPM[bi], &tp)) {
                            fp = 0;
                            if (tp % (24u * n) == 0)
                                poly = (int)(tp / (24u * n));
                        }
                        meets += base >= 0 && base == poly;
                        apart += base != poly;
                    }
                    CHECK("ratio: they meet every m beats", meets, 41);
                    CHECK("ratio: and never apart", apart, 0);
                }
        {   /* set together in the middle of a run: the same from there */
            clk_t c;
            clk_rate_t r;
            uint32_t t, tp, fb, fp, apart = 0, meets = 0;
            clk_start(&c);
            clk_rate_start(&r, 1, 1);
            for (i = 0; i < 20000; i++) {
                int base = -1, poly = -1;
                fb = fp = 256;
                while (clk_advance(&c, fb, 1234, &t)) {
                    fb = 0;
                    if (t == 96) {
                        clk_rate_sync(&r, &c, 5, 4);
                        fp = 0;
                    }
                    if (t >= 96 && (t - 96) % 96 == 0)
                        base = (int)((t - 96) / 96);
                }
                while (clk_rate_advance(&r, fp, 1234, &tp)) {
                    fp = 0;
                    if (c.tick > 96 && tp % 120 == 0)
                        poly = (int)(tp / 120);
                }
                if (c.tick > 96) {
                    meets += base >= 0 && base == poly;
                    apart += base != poly;
                }
            }
            CHECK("ratio set in the middle: they meet", meets > 20, 1);
            CHECK("ratio set in the middle: never apart", apart, 0);
        }
    }

    /* a polyrhythm: the bar on another grid. acc_regrid is the nearest step of the new grid (the earlier of two as
     * near), step 0 stays, and no step lands at or past the bar's end; acc_step_group sounds steps that meet as one */
    {
        static const uint8_t R[][2] = {{1, 2}, {2, 3}, {3, 4}, {4, 5}, {7, 8}, {1, 1}, {8, 7}, {5, 4}, {4, 3}, {3, 2},
                                       {5, 3}, {7, 4}, {2, 1}};
        static const uint8_t STEPS[3] = {16, 12, 6};
        unsigned ri, si, i;
        for (ri = 0; ri < sizeof R / sizeof R[0]; ri++)
            for (si = 0; si < 3; si++) {
                unsigned n = R[ri][0], m = R[ri][1], far = 0, late = 0, back = 0, prev = 0;
                for (i = 0; i < STEPS[si]; i++) {
                    int j = (int)acc_regrid(i, n, m), d = j * (int)m - (int)i * (int)n, k;   /* its distance, times n */
                    d = d < 0 ? -d : d;
                    for (k = j - 1; k <= j + 1; k += 2) {
                        int e = k * (int)m - (int)i * (int)n;
                        e = e < 0 ? -e : e;
                        far += k >= 0 && (e < d || (e == d && k < j));   /* a nearer step, or an earlier one as near */
                    }
                    late += (unsigned)j * m >= STEPS[si] * n;            /* at or past the bar's end */
                    back += i && (unsigned)j < prev;
                    prev = (unsigned)j;
                }
                CHECK("regrid: every step on the nearest new step, ties earlier", (int)far, 0);
                CHECK("regrid: every step inside the bar", (int)late, 0);
                CHECK("regrid: in order", (int)back, 0);
                CHECK("regrid: the bar's first step stays", (int)acc_regrid(0, n, m), 0);
                if (n == m)
                    CHECK("regrid: 1/1 changes nothing", (int)acc_regrid(STEPS[si] - 1u, n, m), STEPS[si] - 1);
            }
    }
    {
        /* two steps as one: a drum hit on both sounds once, at the louder; a drum on either sounds once */
        static const acc_bass_t B2 = {"B2", 2, "21111111", BASIC_ROLES, 4, 1, 0, 0};
        static const acc_style_t MEET = {"MEET", 8, 2, &B2, "12000000", 1, ACC_CHROMA_OFF,
                                         {{0, "12000000"}, {1, "01000000"}, {2, "00100000"}}, {{{0, 0}}},
                                         {{0, 0, 0, 0}}};
        static const acc_bass_t CB = {"CB", 2, "11111111", 0, 0, 0, 0, "suuuuuuu"};
        acc_t a, b;
        int i, d0 = 0, d1 = 0, d2 = 0, v0 = 0, bass = 0, bassv = 0, bassnote = -1, chords = 0, chordv = 0, offs = 0;
        acc_init(&a, &MEET, emit, 0);
        acc_set_harmony(&a, &C_MAJ, 0);
        nlog = 0;
        acc_step_group(&a, ACC_L_ALL, 2);
        for (i = 0; i < nlog; i++) {
            if (log_[i].part == ACC_PART_DRUM && log_[i].on) {
                d0 += log_[i].note == 0;
                d1 += log_[i].note == 1;
                d2 += log_[i].note == 2;
                if (log_[i].note == 0)
                    v0 = log_[i].vel;
            }
            if (log_[i].part == ACC_PART_BASS && log_[i].on) {
                bass++;
                bassv = log_[i].vel;
                bassnote = log_[i].note;
            }
            if (log_[i].part == ACC_PART_BASS && !log_[i].on)
                offs++;
            if (log_[i].part == ACC_PART_CHORD && log_[i].on) {
                chords++;
                chordv = log_[i].vel;
            }
        }
        CHECK("group: a drum hit twice sounds once", d0, 1);
        CHECK("group: at the louder", v0, 120);
        CHECK("group: a drum of the second step sounds", d1, 1);
        CHECK("group: a drum of neither does not", d2, 0);
        CHECK("group: the bass sounds once", bass, 1);
        CHECK("group: the first of its notes (the root)", bassnote % 12, 0);
        CHECK("group: at the louder", bassv, 108);
        CHECK("group: a note begun in it does not end in it", offs, 0);
        CHECK("group: the roles' list counted both", (int)a.bass_hits, 2);
        CHECK("group: one chord, its three notes once", chords, 3);
        CHECK("group: at the louder", chordv, 105);
        CHECK("group: both steps advanced", a.pos[0] == 2 && a.pos[1] == 2 && a.pos[2] == 2, 1);
        nlog = 0;
        acc_step_group(&a, ACC_L_ALL, 1);
        for (offs = 0, d2 = 0, i = 0; i < nlog; i++) {
            offs += log_[i].part == ACC_PART_BASS && !log_[i].on;
            d2 += log_[i].part == ACC_PART_DRUM && log_[i].on && log_[i].note == 2;
        }
        CHECK("group: the note ends on the next step", offs, 1);
        CHECK("group: one step is a plain step", d2, 1);
        /* a contour passed over still moves: after two steps as one, the line is where two steps leave it */
        acc_init(&a, &MEET, emit, 0);
        acc_init(&b, &MEET, emit, 0);
        a.bass = b.bass = &CB;
        acc_set_harmony(&a, &C_MAJ, 0);
        acc_set_harmony(&b, &C_MAJ, 0);
        for (i = 0; i < 4; i++)
            acc_step_layers(&a, ACC_L_BASS);
        acc_step_group(&b, ACC_L_BASS, 2);
        acc_step_group(&b, ACC_L_BASS, 2);
        CHECK("group: a contour keeps its shape", b.last_bass, a.last_bass);
        CHECK("group: and its place", b.contour_i, a.contour_i);
    }
    {
        /* a bar on the new grid, every style: all of a bar's steps are sounded inside it, a layer's steps stay in
         * step with the plain grid's bar after bar, and at 1/1 the events are the plain steps' own */
        static const uint8_t R[][2] = {{3, 2}, {5, 4}, {7, 8}, {1, 2}, {2, 1}, {1, 1}};
        unsigned sk, ri;
        for (sk = 0; sk < ACC_NSTYLES; sk++)
            for (ri = 0; ri < 6; ri++) {
                const acc_style_t *st = &ACC_STYLES[sk];
                unsigned n = R[ri][0], m = R[ri][1], bar, j, next, late = 0, same = 1;
                int plain;
                acc_t a, b;
                acc_init(&a, st, emit, 0);
                acc_init(&b, st, emit, 0);
                acc_set_harmony(&a, &C_MAJ, 0);
                acc_set_harmony(&b, &C_MAJ, 0);
                for (bar = 0; bar < 8; bar++) {
                    nlog = 0;
                    for (j = 0; j < st->steps; j++)
                        acc_step(&b);
                    plain = nlog;
                    for (next = 0, j = 0; (unsigned)j * m < st->steps * n; j++) {   /* the new grid's steps in the bar */
                        unsigned c = 0;
                        while (next + c < st->steps && acc_regrid(next + c, n, m) <= j) {
                            late += acc_regrid(next + c, n, m) < j;
                            c++;
                        }
                        acc_step_group(&a, ACC_L_ALL, c);
                        next += c;
                    }
                    late += next != st->steps;
                    if (n == m && nlog - plain != plain)
                        same = 0;
                    if (n == m && memcmp(&log_[0], &log_[plain], (size_t)plain * sizeof log_[0]))
                        same = 0;
                }
                CHECK("new grid: every step sounded on its own new step, inside the bar", (int)late, 0);
                CHECK("new grid: the layers end the bars together with the plain grid's", a.cnt[0] == b.cnt[0]
                      && a.cnt[1] == b.cnt[1] && a.cnt[2] == b.cnt[2] && a.pos[0] == 0 && a.pos[2] == 0, 1);
                CHECK("new grid: 1/1 is the plain steps", (int)same, 1);
            }
    }


    /* A bar of another length (acc_set_bar): the style's bar cut short, or going on from its own start */
    {
        static const char FOUR_R[] = "2000100010001000" "2010000010100000" "2000001000001000" "2010101000000010";
        static const char FOUR_C[] = "suudsudssududsuds";   /* a letter a hit: 4 + 4 + 3 + 5 + one over */
        static const acc_bass_t FOUR = {"FOUR", 4, FOUR_R, 0, 0, 0, 0, FOUR_C};
        const acc_style_t *sty[3] = {&SIXTEEN, &TRIPLETS, 0};
        acc_t a;
        unsigned si, len, i, k, bar;
        for (i = 0; i < ACC_NSTYLES; i++)
            if (!strcmp(ACC_STYLES[i].name, "WALTZ"))
                sty[2] = &ACC_STYLES[i];
        CHECK("there is a waltz, three beats to the bar", sty[2] && sty[2]->steps / sty[2]->steps_per_beat == 3, 1);
        /* two to nine beats, on sixteenths, triplets, and the waltz: every layer's bar is that long, and the first
         * drum row sounds what the style's bar has at that step, the steps past its end being its start again */
        for (si = 0; si < 3u && sty[si]; si++)
            for (len = 2; len <= 9u; len++) {
                const acc_style_t *st = sty[si];
                const char *row = st->drum[0].rhythm;
                unsigned steps = len * st->steps_per_beat, n = 0, wrong = 0, wrap = 0;
                while (row && row[n])
                    n++;
                acc_init(&a, st, emit, 0);
                acc_set_harmony(&a, &C_MAJ, 0);
                acc_set_bar(&a, ACC_L_ALL, steps);
                for (bar = 0; bar < 5u; bar++)
                    for (k = 0; k < steps; k++) {
                        int want = 0, got = 0, j;
                        wrap += (a.pos[0] == 0) != (k == 0) || a.pos[1] != a.pos[0] || a.pos[2] != a.pos[0];
                        if (n) {
                            char c = row[(bar * st->steps + k % st->steps) % n];
                            want = c == '1' || c == '2' || c == 'x' || c == 'X';
                        }
                        nlog = 0;
                        acc_step(&a);
                        for (j = 0; j < nlog; j++)
                            got |= log_[j].part == ACC_PART_DRUM && log_[j].on && log_[j].note == st->drum[0].sound;
                        wrong += got != want;
                    }
                CHECK("bar length: every layer's bar is the length asked", (int)wrap, 0);
                CHECK("bar length: the drums are the style's bar, cut short or gone round to its start", (int)wrong, 0);
                CHECK("bar length: the bars end together", a.pos[0] == 0 && a.pos[1] == 0 && a.pos[2] == 0, 1);
            }
        /* what is in a shorter and a longer bar: BASIC's kick is on steps 0 and 4 of its eight. Three beats (six
         * steps): 0 and 4 of every six. Five beats (ten steps): 0, 4, and 8, the bar's first step again */
        for (len = 3; len <= 5u; len += 2) {
            unsigned steps = len * 2u, bad = 0;
            acc_init(&a, &BASIC, emit, 0);
            acc_set_harmony(&a, &C_MAJ, 0);
            acc_set_bar(&a, ACC_L_ALL, steps);
            for (k = 0; k < steps * 3u; k++) {
                unsigned at = k % steps, want = at == 0u || at == 4u || at == 8u;
                int got = 0, j, bass = 0;
                nlog = 0;
                acc_step(&a);
                for (j = 0; j < nlog; j++) {
                    got |= log_[j].part == ACC_PART_DRUM && log_[j].on && log_[j].note == 0;
                    bass |= log_[j].part == ACC_PART_BASS && log_[j].on;
                }
                bad += (unsigned)got != want;
                bad += (unsigned)bass != (at % 2u == 0u);        /* the bass's "20101010", gone round the same way */
            }
            CHECK("bar length: three beats leave off the end, five take the first beat again", (int)bad, 0);
        }
        /* a polymetre: the drums in seven against the rest in four meet again after twenty-eight beats and not
         * before, and the second round is the first again */
        {
            unsigned early = 0, first = 0;
            acc_init(&a, &SIXTEEN, emit, 0);
            acc_set_harmony(&a, &C_MAJ, 0);
            acc_set_bar(&a, ACC_L_DRUM, 28);
            nlog = 0;
            for (k = 0; k < 112u; k++) {
                early += k && a.pos[0] == 0 && a.pos[2] == 0;
                acc_step(&a);
            }
            CHECK("polymetre: 7 against 4 do not meet inside 28 beats", (int)early, 0);
            CHECK("polymetre: and meet at 28", a.pos[0] == 0 && a.pos[1] == 0 && a.pos[2] == 0, 1);
            CHECK("polymetre: the rest kept its own bar", a.bar[0] == 0 && a.bar[2] == 28, 1);
            {
                unsigned char hit1[56];
                int j;
                acc_init(&a, &BASIC, emit, 0);
                acc_set_harmony(&a, &C_MAJ, 0);
                acc_set_bar(&a, ACC_L_DRUM, 14);
                for (first = 0, k = 0; k < 112u; k++) {      /* two rounds: where the drums strike, step by step */
                    unsigned char h = 0;
                    nlog = 0;
                    acc_step(&a);
                    for (j = 0; j < nlog; j++)
                        h |= log_[j].part == ACC_PART_DRUM && log_[j].on;
                    if (k < 56u)
                        hit1[k] = h;
                    else
                        first += hit1[k - 56u] != h;
                }
                CHECK("polymetre: the second round's drums are the first round's", (int)first, 0);
            }
        }
        /* with a polyrhythm: a bar of seven beats on another grid ends where the plain one does, with no step late;
         * and the drums in seven, on another grid a style's bar at a time, still meet the rest at 28 beats */
        {
            static const unsigned char R[4][2] = {{3, 2}, {5, 4}, {7, 8}, {1, 2}};
            unsigned r, j, next, late;
            for (r = 0; r < 4u; r++) {
                unsigned n = R[r][0], m = R[r][1], cyc;
                acc_init(&a, &SIXTEEN, emit, 0);
                acc_set_harmony(&a, &C_MAJ, 0);
                acc_set_bar(&a, ACC_L_ALL, 28);
                late = 0;
                for (bar = 0; bar < 6u; bar++) {
                    for (next = 0, j = 0; j * m < 28u * n; j++) {
                        unsigned c = 0;
                        while (next + c < 28u && acc_regrid(next + c, n, m) <= j) {
                            late += acc_regrid(next + c, n, m) < j;
                            c++;
                        }
                        acc_step_group(&a, ACC_L_ALL, c);
                        next += c;
                    }
                    if (next < 28u)                          /* (the bar line takes what a cut last step left) */
                        acc_step_group(&a, ACC_L_ALL, 28u - next);
                    late += a.pos[0] != 0 || a.pos[1] != 0 || a.pos[2] != 0;
                }
                CHECK("bar length with a polyrhythm: no step late, the bars whole", (int)late, 0);
                acc_init(&a, &SIXTEEN, emit, 0);
                acc_set_harmony(&a, &C_MAJ, 0);
                acc_set_bar(&a, ACC_L_DRUM, 28);
                late = 0;
                for (cyc = 0; cyc < 7u; cyc++) {             /* seven of the style's bars: the drums on the new grid */
                    late += cyc && a.pos[0] == 0 && a.pos[2] == 0;
                    for (k = 0; k < 16u; k++)
                        acc_step_layers(&a, ACC_L_BASS | ACC_L_CHORD);
                    for (next = 0, j = 0; j * m < 16u * n; j++) {
                        unsigned c = 0;
                        while (next + c < 16u && acc_regrid(next + c, n, m) <= j)
                            c++;
                        acc_step_group(&a, ACC_L_DRUM, c);
                        next += c;
                    }
                    if (next < 16u)
                        acc_step_group(&a, ACC_L_DRUM, 16u - next);
                }
                CHECK("polymetre with a polyrhythm: they do not meet early", (int)late, 0);
                CHECK("polymetre with a polyrhythm: and meet at 28 beats", a.pos[0] == 0 && a.pos[2] == 0, 1);
            }
        }
        /* a line written over four bars takes a bar of it at a time: in five beats, each bar of the line and its
         * own first beat again; in three, each bar without its last beat. Its first hit is the bottom note */
        for (len = 3; len <= 5u; len += 2) {
            unsigned steps = len * 4u, bad = 0;
            acc_init(&a, &SIXTEEN, emit, 0);
            a.bass = &FOUR;
            a.bass_lo = 36;
            acc_set_harmony(&a, &C_MAJ, 0);
            acc_set_bar(&a, ACC_L_ALL, steps);
            for (bar = 0; bar < 8u; bar++)
                for (k = 0; k < steps; k++) {
                    char c = FOUR_R[(bar % 4u) * 16u + k % 16u];
                    int got = 0, note = -1, j;
                    nlog = 0;
                    acc_step(&a);
                    for (j = 0; j < nlog; j++)
                        if (log_[j].part == ACC_PART_BASS && log_[j].on) {
                            got = 1;
                            note = log_[j].note;
                        }
                    bad += got != (c != '0');
                    if (bar % 4u == 0u && k % 16u == 0u)     /* the line's first hit, and its return in a long bar */
                        bad += note != 36;
                }
            CHECK("bar length: a four-bar line goes a bar at a time", (int)bad, 0);
        }
        /* a fill-in in a short bar ends at that bar's end; in a long one it goes round with the bar */
        acc_init(&a, &BASIC, emit, 0);
        acc_set_harmony(&a, &C_MAJ, 0);
        acc_set_bar(&a, ACC_L_ALL, 6);
        acc_step(&a);
        acc_fill(&a);
        nlog = 0;
        for (k = 1; k < 6u; k++)
            acc_step(&a);
        CHECK("bar length: the fill plays in the short bar", on_at(ACC_PART_DRUM, 0), 7);
        nlog = 0;
        acc_step(&a);
        CHECK("bar length: and the style's drums are back on the next bar's first step", on_at(ACC_PART_DRUM, 0), 0);
        acc_init(&a, &BASIC, emit, 0);
        acc_set_harmony(&a, &C_MAJ, 0);
        acc_set_bar(&a, ACC_L_ALL, 10);
        acc_fill(&a);                                        /* before the first step: the whole bar */
        for (k = 0; k < 8u; k++)
            acc_step(&a);
        nlog = 0;
        acc_step(&a);
        CHECK("bar length: a fill in a long bar goes round to its start", on_at(ACC_PART_DRUM, 0), 7);
        acc_step(&a);
        nlog = 0;
        acc_step(&a);
        CHECK("bar length: and ends with the bar", on_at(ACC_PART_DRUM, 0), 0);
    }


    /* A fill-in for the bass and the chords: figures of their own in place of the patterns, in the harmony, the
     * patterns back on the next bar's first step */
    {
        acc_t a, p;
        unsigned si, fi, k, ch;
        for (si = 0; si < ACC_NSTYLES; si++) {
            const acc_style_t *st = &ACC_STYLES[si];
            CHECK("fill: every style's first fill has a bass and a chord figure", st->fillp[0].bass && st->fillp[0].chord, 1);
            for (fi = 0; fi < ACC_FILLS; fi++) {
                CHECK("fill: a drum fill has figures, and only a drum fill", (st->fill[fi][0].rhythm != 0),
                      (st->fillp[fi].bass != 0 && st->fillp[fi].chord != 0));
                if (!st->fill[fi][0].rhythm)
                    continue;
                for (ch = 0; ch < 3u; ch++) {            /* the chromatic setting: OFF, LIGHT, FULL */
                    static const uint8_t CHR[3] = {ACC_CHROMA_OFF, ACC_CHROMA_LIGHT, ACC_CHROMA_FULL};
                    unsigned differ_b = 0, differ_c = 0, out_b = 0, out_c = 0, fb = 0, fc = 0, late = 0, back = 0;
                    int last = -1;
                    acc_init(&a, st, emit, 0);
                    acc_init(&p, st, emit, 0);
                    a.chroma = p.chroma = CHR[ch];
                    a.bass_lo = p.bass_lo = 36;
                    acc_set_harmony(&a, &C_MAJ, &G_MAJ);
                    acc_set_harmony(&p, &C_MAJ, &G_MAJ);
                    for (k = 0; k < st->steps; k++) {        /* a bar of the patterns first */
                        acc_step(&a);
                        acc_step(&p);
                    }
                    a.fill_i = (uint8_t)fi;
                    acc_fill(&a);                            /* at a bar's start: the whole of the next bar */
                    CHECK("fill: the figures wait for the bar with the drums", a.lfill[0] == 2 && a.lfill[1] == 2, 1);
                    for (k = 0; k < st->steps; k++) {
                        int j, nb, nc, pb, pc;
                        int bn[8], cn[8], qb[8], qc[8];
                        nlog = 0;
                        acc_step(&a);
                        for (nb = nc = j = 0; j < nlog; j++)
                            if (log_[j].on && log_[j].part == ACC_PART_BASS && nb < 8)
                                bn[nb++] = log_[j].note;
                            else if (log_[j].on && log_[j].part == ACC_PART_CHORD && nc < 8)
                                cn[nc++] = log_[j].note;
                        nlog = 0;
                        acc_step(&p);
                        for (pb = pc = j = 0; j < nlog; j++)
                            if (log_[j].on && log_[j].part == ACC_PART_BASS && pb < 8)
                                qb[pb++] = log_[j].note;
                            else if (log_[j].on && log_[j].part == ACC_PART_CHORD && pc < 8)
                                qc[pc++] = log_[j].note;
                        differ_b += nb != pb || (nb && bn[0] != qb[0]);
                        differ_c += (nc != 0) != (pc != 0);
                        (void)qc;
                        fb += (unsigned)nb;
                        fc += nc != 0;
                        for (j = 0; j < nc; j++)
                            out_c += !(C_MAJ.chord >> (cn[j] % 12) & 1u);
                        for (j = 0; j < nb; j++) {
                            int in = (C_DIATONIC | C_MAJ.chord) >> (bn[j] % 12) & 1u;
                            last = bn[j];
                            if (!in)
                                out_b++, late += k + st->steps_per_beat < st->steps;
                        }
                    }
                    CHECK("fill: the bass plays a figure", fb > 0, 1);
                    CHECK("fill: the chords play a figure", fc > 0, 1);
                    CHECK("fill: the bass's is not its pattern", differ_b > 0, 1);
                    CHECK("fill: the chords' is not their rhythm", differ_c > 0, 1);
                    CHECK("fill: the chords are the chord", (int)out_c, 0);
                    if (CHR[ch] == ACC_CHROMA_OFF)
                        CHECK("fill: the bass is in the harmony", (int)out_b, 0);
                    CHECK("fill: a chromatic note is the bass's last only", out_b <= 1u && late == 0u, 1);
                    if (out_b)                               /* .. and a semitone from the next bar's bottom note (G) */
                        CHECK("fill: and leads by a semitone to the next bottom note", (last + 1) % 12 == 7 || (last + 11) % 12 == 7, 1);
                    CHECK("fill: the figures are over at the bar line", a.fill == 1 || a.fill == 0, 1);
                    /* the next bar: the patterns again, hit for hit */
                    for (k = 0; k < st->steps; k++) {
                        int j, nb = 0, nc = 0, pb = 0, pc = 0;
                        nlog = 0;
                        acc_step(&a);
                        for (j = 0; j < nlog; j++) {
                            nb += log_[j].on && log_[j].part == ACC_PART_BASS;
                            nc += log_[j].on && log_[j].part == ACC_PART_CHORD;
                        }
                        nlog = 0;
                        acc_step(&p);
                        for (j = 0; j < nlog; j++) {
                            pb += log_[j].on && log_[j].part == ACC_PART_BASS;
                            pc += log_[j].on && log_[j].part == ACC_PART_CHORD;
                        }
                        back += nb != pb || nc != pc;
                    }
                    CHECK("fill: the patterns are back on the next bar, hit for hit", (int)back, 0);
                    CHECK("fill: and nothing of it is left", a.lfill[0] == 0 && a.lfill[1] == 0 && a.fill == 0, 1);
                }
            }
        }
        /* the run arrives: BASIC's bass figure "20001111" runs up to the next bar's bottom note. C major going to G:
         * the bottom note, then C D E F under G (four scale steps arriving a step below) */
        acc_init(&a, &BASIC, emit, 0);
        a.bass_lo = 36;
        acc_set_harmony(&a, &C_MAJ, &G_MAJ);
        acc_fill(&a);
        nlog = 0;
        for (k = 0; k < 8u; k++)
            acc_step(&a);
        CHECK("fill run: the bottom note first", bass_on_at(0), 36);
        CHECK("fill run: four steps under the next bottom note", bass_on_at(1) % 12, 0);
        CHECK("fill run: then up the scale", bass_on_at(2) % 12, 2);
        CHECK("fill run: and up", bass_on_at(3) % 12, 4);
        CHECK("fill run: to a step under it", bass_on_at(4) % 12, 5);
        CHECK("fill run: rising", bass_on_at(1) < bass_on_at(2) && bass_on_at(2) < bass_on_at(3) && bass_on_at(3) < bass_on_at(4), 1);
        CHECK("fill: the chords rested, then pushed once", on_at(ACC_PART_CHORD, 0) >= 0, 1);
        /* a line and a rhythm the player chose give way to the fill too, and come back */
        acc_init(&a, &SIXTEEN, emit, 0);
        CHECK("fill: a style with no fill has none for the bass", (acc_fill(&a), a.lfill[0]), 0);
        acc_init(&a, &BASIC, emit, 0);
        a.bass = &WALK;
        a.chord_pat = &PAT8;
        a.bass_lo = 36;
        acc_set_harmony(&a, &C_MAJ, 0);
        for (k = 0; k < 8u; k++)
            acc_step(&a);
        acc_fill(&a);
        nlog = 0;
        for (k = 0; k < 8u; k++)
            acc_step(&a);
        for (k = 0, ch = 0; (int)k < nlog; k++)
            ch += log_[k].on && log_[k].part == ACC_PART_BASS;
        CHECK("fill: a walking bass gives way to the figure's five notes", (int)ch, 5);
        for (k = 0, ch = 0; (int)k < nlog; k++)
            ch += log_[k].on && log_[k].part == ACC_PART_CHORD && log_[k].note == on_at(ACC_PART_CHORD, 0);
        CHECK("fill: the chosen chord rhythm gives way to the figure's one push", (int)ch, 1);
        nlog = 0;
        for (k = 0; k < 8u; k++)
            acc_step(&a);
        for (k = 0, ch = 0; (int)k < nlog; k++)
            ch += log_[k].on && log_[k].part == ACC_PART_BASS;
        CHECK("fill: and the walk is back, a note a beat", (int)ch, 4);
        /* on another grid and in a bar of another length: the figure ends with its layer's bar */
        acc_init(&a, &BASIC, emit, 0);
        acc_set_harmony(&a, &C_MAJ, 0);
        acc_set_bar(&a, ACC_L_ALL, 6);
        acc_fill(&a);
        for (k = 0; k < 3u; k++)
            acc_step_group(&a, ACC_L_ALL, 2);
        CHECK("fill: in a short bar on a coarser grid, over at the bar line", (acc_step(&a), a.lfill[0] == 0 && a.lfill[1] == 0), 1);
    }

    /* a polyrhythm, EVEN: the bar re-gridded by beats (acc_poly_beat, acc_poly_step) */
    {
        static const uint8_t RATIO[13][2] = {{1, 2}, {2, 3}, {3, 4}, {4, 5}, {7, 8}, {1, 1}, {8, 7}, {5, 4}, {4, 3},
                                             {3, 2}, {5, 3}, {7, 4}, {2, 1}};
        /* which beat of a bar of four each new beat plays */
        static const char *const FOUR[13] = {"01", "013", "013", "0123", "0123", "0123", "01233", "01223", "011233",
                                             "011233", "0112233", "0112233", "01234567"};
        unsigned q, si, j;
        for (q = 0; q < 13u; q++) {
            unsigned n = RATIO[q][0], m = RATIO[q][1], nb = (4u * n + m - 1u) / m, bad2 = 0;
            CHECK("poly beat: the new beats of a bar of four", (int)strlen(FOUR[q]), (int)nb);
            for (j = 0; j < nb && FOUR[q][j]; j++)
                bad2 += acc_poly_beat(j, n, m, 4) != (unsigned)(FOUR[q][j] - '0');
            CHECK("poly beat: each new beat's beat of the pattern", (int)bad2, 0);
            CHECK("poly beat: beat 0 is beat 0", (int)acc_poly_beat(0, n, m, 3), 0);
        }
        /* every style at every ratio, the clock fed a frame at a time: each step of the new grid falls on the frame
         * its place gives it (bar b, step s: the first frame F with F * tempo * 24 * n at or past
         * (b * the bar's ticks * n + s * a step's ticks * m) * CLK_FULL), so the bar keeps its length, a beat's
         * steps are even to the frame, and nothing drifts from bar to bar; the bar has its steps (a last one of
         * which less than half is left is not sounded); and each new beat's drums are its beat of the pattern's */
        for (si = 0; si < ACC_NSTYLES; si++)
            for (q = 0; q < 13u; q++) {
                const acc_style_t *sty = &ACC_STYLES[si];
                const uint32_t n = RATIO[q][0], m = RATIO[q][1], bpm = si & 1u ? 1337u : 1200u;
                const uint32_t spb = sty->steps_per_beat, per = CLK_PPQ / spb, bar = sty->steps, bart = bar * per;
                static uint32_t ref[8 * ACC_MAX_STEPS], refn[8 * ACC_MAX_STEPS][2];
                uint32_t F = 0, t, tp, b = 0, off = 0, count = 0, wrong = 0, wrongn = 0, lastF = 0,
                         cnt0 = 0, first = 1, gmin = 0xFFFFFFFFu, gmax = 0;
                clk_t c;
                clk_rate_t r;
                acc_init(&a, sty, emit, 0);           /* the pattern as written, bar after bar */
                acc_set_harmony(&a, &C_MAJ, 0);
                for (k = 0; k < 8u * bar; k++) {
                    nlog = 0;
                    acc_step(&a);
                    ref[k] = refn[k][0] = refn[k][1] = 0;
                    for (i = 0; i < nlog; i++)
                        if (log_[i].on && log_[i].part == ACC_PART_DRUM)
                            ref[k] = ref[k] * 131u + log_[i].note * 2u + (log_[i].vel > 100);
                        else if (log_[i].on)
                            refn[k][log_[i].part == ACC_PART_CHORD] = 1;
                }
                acc_init(&a, sty, emit, 0);
                acc_set_harmony(&a, &C_MAJ, 0);
                clk_start(&c);
                clk_rate_start(&r, n, m);
                while (b < 5u) {
                    uint32_t fb = first ? 0u : 1u, fp = fb;
                    F += fb;
                    first = 0;
                    while (clk_advance(&c, fb, bpm, &t)) {
                        fb = 0;
                        if (t % bart == 0) {
                            if (t) {
                                if (b == 0)
                                    cnt0 = count;
                                b++;
                                clk_rate_sync(&r, &c, n, m);
                                fp = 0;
                            }
                        }
                    }
                    while (b < 5u && clk_rate_advance(&r, fp, bpm, &tp)) {
                        uint32_t sx = tp / per, h = 0, o;
                        unsigned long long want;
                        fp = 0;
                        if (tp % per || (2u * sx + 1u) * m > 2u * bar * n)
                            continue;
                        want = ((unsigned long long)b * bart * n + (unsigned long long)sx * per * m) * CLK_FULL;
                        off += (unsigned long long)F * bpm * CLK_PPQ * n < want
                               || (F && (unsigned long long)(F - 1u) * bpm * CLK_PPQ * n >= want);
                        if (sx) {            /* the steps: all of one length, to the frame */
                            uint32_t g = F - lastF;
                            gmin = g < gmin ? g : gmin;
                            gmax = g > gmax ? g : gmax;
                        }
                        lastF = F;
                        nlog = 0;
                        acc_poly_step(&a, ACC_L_ALL, sx, n, m, bar);
                        count++;
                        if (b)
                            continue;
                        o = acc_poly_beat(sx / spb, n, m, bar / spb) * spb + sx % spb;
                        for (i = 0; i < nlog; i++)
                            if (log_[i].on && log_[i].part == ACC_PART_DRUM)
                                h = h * 131u + log_[i].note * 2u + (log_[i].vel > 100);
                            else if (log_[i].on && !(log_[i].part == ACC_PART_BASS && sty->bass && sty->bass->walk))
                                wrongn += !refn[o][log_[i].part == ACC_PART_CHORD];
                        wrong += h != ref[o];
                    }
                }
                CHECK("poly even: every step on its frame, bar after bar", (int)off, 0);
                CHECK("poly even: the steps evenly spaced, to a frame", gmax >= gmin && gmax - gmin <= 1u, 1);
                CHECK("poly even: the bar's steps", (int)cnt0, (int)((2u * bar * n + m) / (2u * m)));
                CHECK("poly even: five bars of them", (int)count, (int)(5u * cnt0));
                CHECK("poly even: each new beat's drums are its beat's", (int)wrong, 0);
                CHECK("poly even: a bass note or a chord only where its beat has one", (int)wrongn, 0);
            }
        /* a bass's roles go with their hits: BASIC's four (root, fifth, third, approach), a beat each, at 3/2 are
         * root, fifth, fifth, third */
        acc_init(&a, &BASIC, emit, 0);
        acc_set_harmony(&a, &C_MAJ, 0);
        nlog = 0;
        for (k = 0; k < 8u; k++)
            acc_poly_step(&a, ACC_L_ALL, k, 3, 2, 8);
        CHECK("poly even: role of beat 0", mod12i(bass_on_at(0)), 0);
        CHECK("poly even: role of beat 1", mod12i(bass_on_at(1)), 7);
        CHECK("poly even: beat 1 again, its role again", mod12i(bass_on_at(2)), 7);
        CHECK("poly even: role of beat 2", mod12i(bass_on_at(3)), 4);
        /* with a bar of another length: seven beats at 5/4 are nine new beats (8.75), 35 steps of four */
        acc_init(&a, &ACC_STYLES[0], emit, 0);
        acc_set_harmony(&a, &C_MAJ, 0);
        acc_set_bar(&a, ACC_L_ALL, 28);
        for (k = 0; k < 35u; k++) {
            acc_poly_step(&a, ACC_L_ALL, k, 5, 4, 28);
            bad = k == 34u ? a.pos[2] : 0;
        }
        CHECK("poly even with a bar length: the last step sounded is the third of the bar's last beat", bad, 27);
        CHECK("poly even with a bar length: its new beats' last is the pattern's seventh", (int)acc_poly_beat(8, 5, 4, 7), 6);
        /* a polymetre under it: the drums in seven against a bar of four, at 3/2 over everything, begin their bar
         * with the rest again after seven bars and not before */
        acc_init(&a, &ACC_STYLES[0], emit, 0);
        acc_set_harmony(&a, &C_MAJ, 0);
        acc_set_bar(&a, ACC_L_DRUM, 28);
        bad = 0;
        for (i = 0; i < 8; i++)
            for (k = 0; k < 24u; k++) {
                acc_poly_step(&a, ACC_L_ALL, k, 3, 2, 16);
                if (k == 0u && i > 0 && i < 7)
                    bad += a.pbase[2] == 0;
                if (k == 0u && i == 7)
                    CHECK("polymetre with a polyrhythm, even: they meet after seven bars", a.pbase[2], 0);
            }
        CHECK("polymetre with a polyrhythm, even: and not before", bad, 0);
        CHECK("polymetre with a polyrhythm, even: the bass kept its own bar", a.pbase[0] == 0 && a.bar[0] == 0, 1);
        /* a walking bass walks the new beats: five notes in a bar of four at 5/4, and its bar is put back */
        acc_init(&a, &BASIC, emit, 0);
        a.bass = &WALK;
        acc_set_harmony(&a, &C_MAJ, &G_MAJ);
        for (i = 0; i < 2; i++) {
            nlog = 0;
            for (k = 0; k < 10u; k++)
                acc_poly_step(&a, ACC_L_ALL, k, 5, 4, 8);
        }
        for (n = 0, i = 0; i < nlog; i++)
            n += log_[i].on && log_[i].part == ACC_PART_BASS;
        CHECK("poly even: the walk has a note for each new beat", n, 5);
        CHECK("poly even: the walk leaves the bar's length alone", a.bar[0], 0);
        /* a fill-in asked for in the bar's last new beat takes the next bar: at 1/2 a bar of four has two */
        acc_init(&a, &BASIC, emit, 0);
        acc_set_harmony(&a, &C_MAJ, 0);
        acc_poly_step(&a, ACC_L_ALL, 0, 1, 2, 8);
        acc_fill(&a);
        CHECK("poly even: a fill asked in the first beat plays now", a.fill, 1);
        acc_stop(&a);
        for (k = 0; k < 2u; k++)
            acc_poly_step(&a, ACC_L_ALL, k, 1, 2, 8);
        acc_fill(&a);
        CHECK("poly even: asked in the last new beat, it waits for the bar", a.fill, 2);
    }

    /* another style while it plays, the beat kept (acc_change_style): for pairs of the real styles and every beat of
     * the bar. Each layer is on the same beat of the new bar (gone round where that is shorter), nothing is left
     * sounding, and the next step is what the new style has there: the same drums as it gives when played from its
     * start to that place. ROCK 16 steps in 4s, BOSSA NOVA 16 in 2s (eight beats), WALTZ 6 in 2s (three beats),
     * SWING and SLOW ROCK 12 in 3s. */
    {
        static const uint8_t PAIR[][2] = {{0, 3}, {3, 0}, {0, 2}, {2, 0}, {0, 1}, {1, 0}, {8, 2}, {2, 8}, {3, 8},
                                          {1, 2}, {0, 4}, {5, 9}};
        unsigned q, k, l, i, j;
        acc_t a, r;
        CHECK("step in: a beat's first step is a beat's first step", (int)acc_step_in(8, 4, 3), 6);
        CHECK("step in: half a beat of four, in threes: the step after", (int)acc_step_in(10, 4, 3), 8);
        CHECK("step in: and in twos, the half", (int)acc_step_in(10, 4, 2), 5);
        CHECK("step in: a third of a beat, in fours: the step after", (int)acc_step_in(4, 3, 4), 6);
        CHECK("step in: the last step of a beat of four, in twos: the next beat", (int)acc_step_in(3, 4, 2), 2);
        for (q = 0; q < sizeof PAIR / sizeof PAIR[0]; q++) {
            const acc_style_t *o = &ACC_STYLES[PAIR[q][0]], *n = &ACC_STYLES[PAIR[q][1]];
            const unsigned ob = o->steps / o->steps_per_beat, nb = n->steps / n->steps_per_beat;
            for (k = 0; k <= 2u * ob; k++) {             /* k beats played: into the second bar and its end */
                const unsigned beat = k % ob % nb;
                int got[ACC_DRUMS + 1], want[ACC_DRUMS + 1], ng = 0, nw = 0;
                acc_init(&a, o, emit, 0);
                acc_set_harmony(&a, &C_MAJ, 0);
                for (i = 0; i < k * o->steps_per_beat; i++)
                    acc_step(&a);
                acc_change_style(&a, n);
                CHECK("change style: the style is the new one", a.style == n, 1);
                CHECK("change style: nothing is left sounding", held(-1, -1), 0);
                CHECK("change style: no bass note is held", a.bass_note, -1);
                for (l = 0; l < 3u; l++) {
                    CHECK("change style: the layer is on the same beat", a.pos[l], (int)(beat * n->steps_per_beat));
                    CHECK("change style: the bars counted are kept", (int)a.barno[l], (int)(k / ob));
                }
                nlog = 0;
                acc_step(&a);
                for (j = 0; j < (unsigned)nlog; j++)
                    if (log_[j].on && log_[j].part == ACC_PART_DRUM && ng < ACC_DRUMS)
                        got[ng++] = log_[j].note << 8 | log_[j].vel;
                /* the same place of the new style played from its start (as many bars on, for a row over several) */
                acc_init(&r, n, emit, 0);
                acc_set_harmony(&r, &C_MAJ, 0);
                for (i = 0; i < (k / ob) * n->steps + beat * n->steps_per_beat; i++)
                    acc_step(&r);
                nlog = 0;
                acc_step(&r);
                for (j = 0; j < (unsigned)nlog; j++)
                    if (log_[j].on && log_[j].part == ACC_PART_DRUM && nw < ACC_DRUMS)
                        want[nw++] = log_[j].note << 8 | log_[j].vel;
                CHECK("change style: the new style's drums of that beat, as many", ng, nw);
                for (j = 0; j < (unsigned)(ng < nw ? ng : nw); j++)
                    CHECK("change style: the new style's drums of that beat", got[j], want[j]);
                /* and it goes on in step: a bar later the layers are together at the same place */
                for (i = 0; i < n->steps; i++)
                    acc_step(&a);
                CHECK("change style: a bar on, the same place", a.pos[2], (int)((beat * n->steps_per_beat + 1u) % n->steps));
                CHECK("change style: .. every layer", a.pos[0] == a.pos[1] && a.pos[1] == a.pos[2], 1);
            }
        }
        /* a bar length given in beats stays that many beats: five beats of ROCK (20 steps) are five of SWING (15),
         * and the beat reached is kept; a polymetre's layers each keep their own */
        acc_init(&a, &ACC_STYLES[0], emit, 0);
        acc_set_harmony(&a, &C_MAJ, 0);
        acc_set_bar(&a, ACC_L_ALL, 20);
        for (i = 0; i < 16; i++)
            acc_step(&a);
        acc_change_style(&a, &ACC_STYLES[3]);
        CHECK("change style: a bar of five beats stays five", a.bar[0], 15);
        CHECK("change style: .. and its fifth beat is its fifth", a.pos[0], 12);
        for (i = 0; i < 3; i++)
            acc_step(&a);
        CHECK("change style: .. and the bar line is where it was", a.pos[2], 0);
        acc_init(&a, &ACC_STYLES[0], emit, 0);
        acc_set_harmony(&a, &C_MAJ, 0);
        acc_set_bar(&a, ACC_L_DRUM, 12);                 /* the drums in three against the rest in four */
        for (i = 0; i < 20; i++)
            acc_step(&a);
        CHECK("polymetre: the drums are on their third beat", a.pos[2], 8);
        CHECK("polymetre: the bass on its second", a.pos[0], 4);
        acc_change_style(&a, &ACC_STYLES[8]);
        CHECK("change style: the drums' bar of three beats, in threes", a.bar[2], 9);
        CHECK("change style: the drums on their third beat still", a.pos[2], 6);
        CHECK("change style: the bass on its second", a.pos[0], 3);
        /* a fill-in waiting is kept, and is the new style's */
        acc_init(&a, &ACC_STYLES[0], emit, 0);
        acc_set_harmony(&a, &C_MAJ, 0);
        for (i = 0; i < 12; i++)
            acc_step(&a);
        acc_fill(&a);
        CHECK("fill: asked in the last beat, it waits", a.fill, 2);
        acc_change_style(&a, &ACC_STYLES[3]);
        CHECK("change style: the fill still waits", a.fill, 2);
        for (i = 0; i < 4; i++)
            acc_step(&a);
        CHECK("change style: and plays in the new style's bar", a.fill, 1);
        /* EVEN (acc_poly_step) at 5/4 and 3/2: taken on a beat of the new grid, the layers are where the new style
         * played from the bar's start on that grid would be */
        {
            static const uint8_t RAT[][2] = {{5, 4}, {3, 2}, {7, 8}, {1, 2}, {2, 1}};
            unsigned x, sb;
            for (x = 0; x < sizeof RAT / sizeof RAT[0]; x++)
                for (sb = 1; sb < 4; sb++) {             /* on new beat sb: ROCK into SWING and back */
                    for (q = 0; q < 2; q++) {
                        const acc_style_t *o = &ACC_STYLES[q ? 3 : 0], *n = &ACC_STYLES[q ? 0 : 3];
                        const unsigned so = sb * o->steps_per_beat, sn = sb * n->steps_per_beat;
                        if ((2u * so + 1u) * RAT[x][1] > 2u * o->steps * RAT[x][0])
                            continue;                    /* (the bar has no such beat on this grid) */
                        acc_init(&a, o, emit, 0);
                        acc_set_harmony(&a, &C_MAJ, 0);
                        for (i = 0; i < so; i++)
                            acc_poly_step(&a, ACC_L_ALL, i, RAT[x][0], RAT[x][1], o->steps);
                        acc_change_style(&a, n);
                        CHECK("change style, even: nothing is left sounding", held(-1, -1), 0);
                        acc_poly_step(&a, ACC_L_ALL, sn, RAT[x][0], RAT[x][1], n->steps);
                        acc_init(&r, n, emit, 0);
                        acc_set_harmony(&r, &C_MAJ, 0);
                        for (i = 0; i <= sn; i++)
                            acc_poly_step(&r, ACC_L_ALL, i, RAT[x][0], RAT[x][1], n->steps);
                        for (l = 0; l < 3u; l++)
                            CHECK("change style, even: the layer is where the new style would be", a.pos[l], r.pos[l]);
                        /* and the next bar begins as the new style's does */
                        acc_poly_step(&a, ACC_L_ALL, 0, RAT[x][0], RAT[x][1], n->steps);
                        acc_poly_step(&r, ACC_L_ALL, 0, RAT[x][0], RAT[x][1], n->steps);
                        for (l = 0; l < 3u; l++)
                            CHECK("change style, even: the next bar line", a.pos[l], r.pos[l]);
                    }
                }
        }
        /* SNAPPED (acc_step_group): the steps go one after another, so a style taken after some steps of a beat goes
         * on from the step at or after the same place in it, and a group stepped then is the new style's alone */
        acc_init(&a, &ACC_STYLES[0], emit, 0);
        acc_set_harmony(&a, &C_MAJ, 0);
        acc_step_group(&a, ACC_L_ALL, 2);
        acc_step_group(&a, ACC_L_ALL, 3);
        acc_change_style(&a, &ACC_STYLES[3]);            /* five of ROCK's steps: a beat and a quarter of one */
        CHECK("change style, snapped: the step at or after the same place", a.pos[0], 4);
        CHECK("change style, snapped: nothing is left sounding", held(-1, -1), 0);
        nlog = 0;
        acc_step_group(&a, ACC_L_ALL, 2);
        CHECK("change style, snapped: the group goes on", a.pos[2], 6);
        /* a bass line with a list of roles: taken up at the hit's own place in its rhythm, so the root is on beat 1
         * whatever the line before had counted. ROOT FIFTH ("2010": the root, the fifth) after three hits of ROOTS */
        {
            const acc_bass_t *rf = 0;
            for (i = 0; i < ACC_NBASSES; i++)
                if (ACC_BASSES[i].name && !strcmp(ACC_BASSES[i].name, "ROOT FIFTH"))
                    rf = &ACC_BASSES[i];
            CHECK("the bass bank has ROOT FIFTH", rf != 0, 1);
            if (rf) {
                acc_init(&a, &SIXTEEN, emit, 0);
                acc_set_harmony(&a, &C_MAJ, 0);
                a.bass = &FIVE_BASS;
                for (i = 0; i < 12; i++)                 /* three beats: three of FIVE's roles */
                    acc_step(&a);
                a.bass = rf;
                nlog = 0;
                for (i = 0; i < 4 + 16; i++)
                    acc_step(&a);
                CHECK("another line: its first hit is the next bar's first, the root", mod12i(on_at(ACC_PART_BASS, 0)), 0);
                CHECK("another line: the fifth on beat 3", mod12i(on_at(ACC_PART_BASS, 1)), 7);
                /* and over a change of style the same */
                a.bass = 0;
                acc_change_style(&a, &BASIC);
                a.bass = rf;
                nlog = 0;
                for (i = 0; i < 8 - 2 + 8; i++)
                    acc_step(&a);
                CHECK("another style: the line's root on beat 1 again", mod12i(on_at(ACC_PART_BASS, nlog ? 1 : 0)) == 0
                      || mod12i(on_at(ACC_PART_BASS, 0)) == 0, 1);
            }
        }
    }

    /* a harmony taking effect while a chord is held: the chord is struck again as the new one on that step, for the
     * time the old one had left; a chord that had ended waits for its next hit; a hit written on the step is played
     * once; a bass note the new harmony does not have is taken again as its bottom note */
    {
        static const acc_harmony_t D_MAJ = {0xAD6u, 2, 0x244u, 2, ACC_NO_BASS};   /* D F# A in D diatonic: no C */
        static const acc_style_t LEN4 = {"LEN4", 8, 2, &BASIC_BASS, "10000000", 4, ACC_CHROMA_OFF, {{0, 0}}, {{{0, 0}}},
                                         {{0, 0, 0, 0}}};
        static const acc_bass_t LONG = {"LONG", 2, "20000000", BASIC_ROLES, 1, 0, 0, 0};
        acc_t a;
        unsigned i, j;
        int ons, offs;
        acc_init(&a, &HELD, emit, 0);                    /* one chord a bar, held to the next */
        a.change = ACC_CHANGE_STEP;
        a.bass = &LONG;
        acc_set_harmony(&a, &C_MAJ, 0);
        for (i = 0; i < 3; i++)
            acc_step(&a);
        CHECK("restrike: the chord is held", held(ACC_PART_CHORD, -1) > 0, 1);
        acc_set_harmony(&a, &G_MAJ, 0);
        nlog = 0;
        acc_step(&a);
        for (ons = 0, j = 0; j < (unsigned)nlog; j++)
            if (log_[j].part == ACC_PART_CHORD && log_[j].on) {
                ons++;
                CHECK("restrike: the new chord's notes", G_MAJ.chord >> (log_[j].note % 12) & 1, 1);
            }
        CHECK("restrike: the new chord is struck on the step the harmony took", ons, a.chord_n);
        CHECK("restrike: it has notes", ons > 0, 1);
        for (j = 0; j < a.chord_n; j++)
            CHECK("restrike: and they are sounding", a.chord_on >> j & 1, 1);
        CHECK("restrike: the bass note C stays, being in the scale", a.bass_note % 12, 0);
        nlog = 0;
        for (i = 0; i < 3; i++)
            acc_step(&a);
        for (ons = 0, j = 0; j < (unsigned)nlog; j++)
            ons += log_[j].part == ACC_PART_CHORD && log_[j].on;
        CHECK("restrike: once only, and held to the next hit", ons, 0);
        /* the same harmony again, or only another scale under the same chord: nothing is struck */
        acc_set_harmony(&a, &G_MAJ, 0);
        nlog = 0;
        acc_step(&a);
        for (ons = 0, j = 0; j < (unsigned)nlog; j++)
            ons += log_[j].part == ACC_PART_CHORD && log_[j].on;
        CHECK("restrike: the same chord is not struck again", ons, 0);
        /* a change that lands on the written hit: the chord once */
        acc_set_harmony(&a, &F_MAJ, 0);
        for (i = 0; a.pos[1] != 0 && i < 8; i++)
            acc_step(&a);
        acc_set_harmony(&a, &C_MAJ, 0);
        nlog = 0;
        acc_step(&a);
        for (ons = 0, j = 0; j < (unsigned)nlog; j++)
            ons += log_[j].part == ACC_PART_CHORD && log_[j].on;
        CHECK("restrike: on a written hit the chord sounds once", ons, a.chord_n);
        /* a bass note the new harmony does not have: its bottom note at once, and the chord with it */
        acc_step(&a);
        CHECK("restrike: the bass holds C", a.bass_note % 12, 0);
        acc_set_harmony(&a, &D_MAJ, 0);
        nlog = 0;
        acc_step(&a);
        CHECK("restrike: the bass takes the new bottom note on that step", a.bass_note % 12, 2);
        for (ons = offs = 0, j = 0; j < (unsigned)nlog; j++)
            if (log_[j].part == ACC_PART_BASS) {
                ons += log_[j].on;
                offs += !log_[j].on;
            }
        CHECK("restrike: the bass, one note begun", ons, 1);
        CHECK("restrike: .. and the old one let go", offs, 1);
        /* a chord of four steps, changed after two: the new one lasts the two that were left */
        acc_init(&a, &LEN4, emit, 0);
        a.change = ACC_CHANGE_STEP;
        acc_set_harmony(&a, &C_MAJ, 0);
        for (i = 0; i < 2; i++)
            acc_step(&a);
        acc_set_harmony(&a, &F_MAJ, 0);
        acc_step(&a);
        CHECK("restrike: struck again", held(ACC_PART_CHORD, -1) > 0, 1);
        acc_step(&a);
        CHECK("restrike: still sounding a step on", a.chord_on != 0, 1);
        acc_step(&a);
        CHECK("restrike: and over when the old chord would have been", a.chord_on, 0);
        /* .. changed after it has ended: nothing until the next hit */
        acc_set_harmony(&a, &G_MAJ, 0);
        nlog = 0;
        for (i = 0; i < 3; i++)
            acc_step(&a);
        for (ons = 0, j = 0; j < (unsigned)nlog; j++)
            ons += log_[j].part == ACC_PART_CHORD && log_[j].on;
        CHECK("restrike: a chord that had ended is not struck", ons, 0);
        acc_step(&a);
        CHECK("restrike: .. it comes with its hit", a.chord_on != 0, 1);
        /* with the change waiting for a beat, the same on that beat */
        acc_init(&a, &HELD, emit, 0);
        acc_set_harmony(&a, &C_MAJ, 0);
        acc_step(&a);
        acc_set_harmony(&a, &G_MAJ, 0);
        nlog = 0;
        acc_step(&a);                                    /* step 1: inside the beat, nothing yet */
        for (ons = 0, j = 0; j < (unsigned)nlog; j++)
            ons += log_[j].part == ACC_PART_CHORD && log_[j].on;
        CHECK("restrike: a change waiting for the beat strikes nothing before it", ons, 0);
        acc_step(&a);
        for (ons = 0, j = 0; j < (unsigned)nlog; j++)
            ons += log_[j].part == ACC_PART_CHORD && log_[j].on;
        CHECK("restrike: and the chord on the beat", ons, a.chord_n);
    }

    /* a harmony taken between steps (acc_take_harmony: CHANGE ON at NOW or 32ND): what a step would strike again is
     * struck then, once, for the time that was left; a layer left out is struck on its own next step; a written hit
     * on the next step is still played, once; nothing is left sounding */
    {
        static const acc_harmony_t D_MAJ = {0xAD6u, 2, 0x244u, 2, ACC_NO_BASS};
        static const acc_style_t LEN4 = {"LEN4", 8, 2, &BASIC_BASS, "10000000", 4, ACC_CHROMA_OFF, {{0, 0}}, {{{0, 0}}},
                                         {{0, 0, 0, 0}}};
        static const acc_bass_t LONG = {"LONG", 2, "20000000", BASIC_ROLES, 1, 0, 0, 0};
        acc_t a;
        unsigned i, j, mode;
        int ons, offs;
#define CHORD_ONS() for (ons = 0, j = 0; j < (unsigned)nlog; j++) ons += log_[j].part == ACC_PART_CHORD && log_[j].on
        acc_init(&a, &HELD, emit, 0);
        bal_[ACC_PART_CHORD] = bal_[ACC_PART_BASS] = 0;
        a.change = ACC_CHANGE_STEP;
        a.bass = &LONG;
        acc_set_harmony(&a, &C_MAJ, 0);
        for (i = 0; i < 3; i++)
            acc_step(&a);
        nlog = 0;
        acc_take_harmony(&a, ACC_L_ALL);                 /* nothing waiting */
        CHECK("take: nothing waiting, nothing done", nlog, 0);
        acc_set_harmony(&a, &G_MAJ, 0);
        nlog = 0;
        acc_take_harmony(&a, ACC_L_ALL);
        CHECK("take: the harmony is in effect", a.has_pending == 0 && a.now.chord == G_MAJ.chord, 1);
        CHECK("take: counted", a.takes > 0, 1);
        for (ons = 0, j = 0; j < (unsigned)nlog; j++)
            if (log_[j].part == ACC_PART_CHORD && log_[j].on) {
                ons++;
                CHECK("take: the new chord's notes", G_MAJ.chord >> (log_[j].note % 12) & 1, 1);
            }
        CHECK("take: the chord is struck at once", ons, a.chord_n);
        CHECK("take: it has notes", ons > 0, 1);
        for (j = 0; j < a.chord_n; j++)
            CHECK("take: and they are sounding", a.chord_on >> j & 1, 1);
        nlog = 0;
        for (i = 0; i < 2; i++)
            acc_step(&a);
        CHORD_ONS();
        CHECK("take: not struck again on the steps after", ons, 0);
        CHECK("take: held to the next hit", a.chord_on != 0, 1);
        /* a layer left out: let go now, struck on its next step */
        acc_set_harmony(&a, &F_MAJ, 0);
        nlog = 0;
        acc_take_harmony(&a, 0);
        CHORD_ONS();
        CHECK("take, the chords left out: nothing struck now", ons, 0);
        for (j = 0; j < a.chord_n; j++)
            if (a.chord_on >> j & 1)
                CHECK("take, the chords left out: what stays belongs", F_MAJ.chord >> (a.chord_notes[j] % 12) & 1, 1);
        nlog = 0;
        acc_step(&a);
        CHORD_ONS();
        CHECK("take, the chords left out: struck on their next step", ons, a.chord_n);
        nlog = 0;
        acc_step(&a);
        CHORD_ONS();
        CHECK("take, the chords left out: once", ons, 0);
        /* the next step has a written hit: the chord taken now, and the hit as written, once each */
        for (i = 0; a.pos[1] != 7 && i < 16; i++)
            acc_step(&a);
        acc_step(&a);                                    /* (step 7 sounded: the next is the bar's first, the hit) */
        acc_set_harmony(&a, &C_MAJ, 0);
        nlog = 0;
        acc_take_harmony(&a, ACC_L_ALL);
        CHORD_ONS();
        CHECK("take before a written hit: struck now", ons, a.chord_n);
        nlog = 0;
        acc_step(&a);
        CHORD_ONS();
        CHECK("take before a written hit: the hit plays once", ons, a.chord_n);
        /* the bass: a note the new harmony does not have is its bottom note at once, and once */
        acc_step(&a);
        CHECK("take: the bass holds C", a.bass_note % 12, 0);
        acc_set_harmony(&a, &D_MAJ, 0);
        nlog = 0;
        acc_take_harmony(&a, ACC_L_ALL);
        CHECK("take: the bass takes the new bottom note at once", a.bass_note % 12, 2);
        for (ons = offs = 0, j = 0; j < (unsigned)nlog; j++)
            if (log_[j].part == ACC_PART_BASS) {
                ons += log_[j].on;
                offs += !log_[j].on;
            }
        CHECK("take: the bass, one note begun", ons, 1);
        CHECK("take: .. and the old one let go", offs, 1);
        nlog = 0;
        acc_step(&a);
        for (ons = 0, j = 0; j < (unsigned)nlog; j++)
            ons += log_[j].part == ACC_PART_BASS && log_[j].on;
        CHECK("take: the bass is not begun again on the next step", ons, 0);
        acc_stop(&a);
        CHECK("take: nothing left sounding (chords)", bal_[ACC_PART_CHORD], 0);
        CHECK("take: nothing left sounding (bass)", bal_[ACC_PART_BASS], 0);
        /* a chord of four steps, changed between its second and third: the new one lasts the two that were left */
        acc_init(&a, &LEN4, emit, 0);
        bal_[ACC_PART_CHORD] = bal_[ACC_PART_BASS] = 0;
        a.change = ACC_CHANGE_STEP;
        acc_set_harmony(&a, &C_MAJ, 0);
        for (i = 0; i < 2; i++)
            acc_step(&a);
        acc_set_harmony(&a, &F_MAJ, 0);
        nlog = 0;
        acc_take_harmony(&a, ACC_L_ALL);
        CHORD_ONS();
        CHECK("take: struck again", ons, a.chord_n);
        acc_step(&a);                                    /* (step 2, which the old chord would have sounded through) */
        acc_step(&a);
        CHECK("take: still sounding on step 3", a.chord_on != 0, 1);
        acc_step(&a);
        CHECK("take: and over when the old chord would have been", a.chord_on, 0);
        CHECK("take: with nothing left sounding", bal_[ACC_PART_CHORD], 0);
        /* .. after it has ended: nothing until its hit */
        acc_set_harmony(&a, &G_MAJ, 0);
        nlog = 0;
        acc_take_harmony(&a, ACC_L_ALL);
        CHORD_ONS();
        CHECK("take: a chord that had ended is not struck", ons, 0);
        /* on the grid: STEP the next step, BEAT the next beat, BAR the next bar, the chord once each */
        for (mode = ACC_CHANGE_STEP; mode <= ACC_CHANGE_BAR; mode++) {
            const unsigned want = mode == ACC_CHANGE_STEP ? 1 : mode == ACC_CHANGE_BEAT ? 2 : 8;
            unsigned at = 99, total = 0;
            acc_init(&a, &HELD, emit, 0);                /* eight steps, two to a beat, one chord a bar */
            bal_[ACC_PART_CHORD] = bal_[ACC_PART_BASS] = 0;
            a.change = (uint8_t)mode;
            acc_set_harmony(&a, &C_MAJ, 0);
            acc_step(&a);                                /* step 0 */
            acc_set_harmony(&a, &G_MAJ, 0);
            for (i = 1; i <= 8; i++) {
                nlog = 0;
                acc_step(&a);
                CHORD_ONS();
                if (ons && at == 99)
                    at = i;
                total += (unsigned)ons;
            }
            CHECK("on the grid: the step the new chord sounds on", at, want);
            CHECK("on the grid: struck once (and the bar's hit, where the bar is reached)", total,
                  (unsigned)a.chord_n * (mode == ACC_CHANGE_BAR ? 1u : 2u));
            acc_stop(&a);
            CHECK("on the grid: nothing left sounding", bal_[ACC_PART_CHORD] | bal_[ACC_PART_BASS], 0);
        }
#undef CHORD_ONS
    }

    /* ACC_MOVE_WALK (issue #49): the walking bass chooses the notes of any other line, whose rhythm says when.
     * Every line of the list that is not the walk itself, in the first style it fits. */
    {
        unsigned bk, k, tested = 0;
        for (bk = 2; bk < ACC_NBASSES; bk++) {
            const acc_bass_t *bl = &ACC_BASSES[bk];
            static uint8_t on_w[512], on_m[512];
            unsigned steps, st, pass, extra = 0, missing = 0, nw = 0, hits = 0, q, n;
            int bad = 0, unresolved = 0, firsts = 0, first_wrong = 0;
            if (bl->walk || !bl->rhythm)
                continue;
            for (k = 0; k < ACC_NSTYLES && !acc_fit(&ACC_STYLES[k], bl->steps_per_beat); k++)
                ;
            if (k >= ACC_NSTYLES)
                continue;
            tested++;
            steps = ACC_STYLES[k].steps * 8u;
            steps = steps > 512u ? 512u : steps;
            /* (a) one harmony, the setting off: on the line's own steps, and every note in the scale or the chord */
            for (pass = 0; pass < 2u; pass++) {
                acc_init(&a, &ACC_STYLES[k], emit, 0);
                acc_seed(&a, 5 + bk);
                a.bass = bl;
                a.chroma = ACC_CHROMA_OFF;
                a.move = pass ? ACC_MOVE_MIXED : ACC_MOVE_WALK;
                acc_set_harmony(&a, &C_MAJ, 0);
                for (st = 0; st < steps; st++) {
                    int was, j;
                    nlog = 0;
                    was = 0;
                    acc_step_layers(&a, ACC_L_BASS);
                    for (j = 0; j < nlog; j++)
                        if (log_[j].part == ACC_PART_BASS && log_[j].on) {
                            was = 1;
                            if (!pass) {
                                bad += !((C_DIATONIC | 0x091u) >> (log_[j].note % 12) & 1u);
                                if (st % ACC_STYLES[k].steps == 0) {
                                    firsts++;
                                    first_wrong += log_[j].note % 12 != 0;
                                }
                            }
                        }
                    (pass ? on_m : on_w)[st] = (uint8_t)was;
                }
                acc_stop(&a);
            }
            n = (unsigned)strlen(bl->rhythm);
            for (q = 0; q < n; q++)
                hits += bl->rhythm[q] != '0';
            for (st = 0; st < steps; st++) {
                nw += on_w[st];
                missing += on_m[st] && !on_w[st];
                /* (a hit of the rhythm: a step of its grid, its place in the row not a rest) */
                {
                    const unsigned f = (unsigned)acc_fit(&ACC_STYLES[k], bl->steps_per_beat);
                    extra += on_w[st] && (st % f || bl->rhythm[st / f % n] == '0');
                }
            }
            CHECK(bl->name, nw > 0, 1);
            CHECK("walk on a line: only on the line's hits", (int)extra, 0);
            CHECK("walk on a line: wherever the line itself sounds", (int)missing, 0);
            CHECK("walk on a line: in the scale or the chord with the setting off", bad, 0);
            CHECK("walk on a line: a bar's first step, when it sounds, is the bottom note", first_wrong, 0);
            (void)hits;
            (void)firsts;
            /* (b) the setting full, the harmony changing every bar, each announced a bar ahead: a note outside the harmony of its moment
             * has a note of the harmony within a tone of it among the next two (the approach arrives) */
            {
                static int nt[2048];
                static uint16_t in[2048];
                int m = 0, j, i2;
                acc_init(&a, &ACC_STYLES[k], emit, 0);
                acc_seed(&a, 11 + bk);
                a.bass = bl;
                a.chroma = ACC_CHROMA_FULL;
                a.move = ACC_MOVE_WALK;
                a.change = ACC_CHANGE_BAR;
                acc_set_harmony(&a, &C_MAJ, &F_MAJ);
                for (st = 0; st < steps; st++) {
                    const unsigned bar = st / ACC_STYLES[k].steps;
                    if (st % ACC_STYLES[k].steps == ACC_STYLES[k].steps - 1u)   /* (taken at the bar line) */
                        acc_set_harmony(&a, bar % 2u ? &C_MAJ : &F_MAJ, bar % 2u ? &F_MAJ : &C_MAJ);
                    nlog = 0;
                    acc_step_layers(&a, ACC_L_BASS);
                    for (j = 0; j < nlog; j++)
                        if (log_[j].part == ACC_PART_BASS && log_[j].on && m < 2048) {
                            nt[m] = log_[j].note;
                            in[m++] = (uint16_t)(a.now.scale | a.now.chord);
                        }
                }
                acc_stop(&a);
                CHECK("walk on a line: nothing left sounding", bal_[ACC_PART_BASS], 0);
                for (j = 0; j + 2 < m; j++) {
                    int ok = 0;
                    if (in[j] >> (nt[j] % 12) & 1u)
                        continue;
                    for (i2 = j + 1; i2 <= j + 2; i2++) {
                        int d = nt[i2] - nt[j];
                        ok |= (in[i2] >> (nt[i2] % 12) & 1u) && d >= -2 && d <= 2;
                    }
                    unresolved += !ok;
                }
                CHECK("walk on a line: an approach note arrives", unresolved, 0);
            }
        }
        CHECK("walk on a line: lines tried", tested >= 20u, 1);
    }

    printf(fails ? "accomp: %d check(s) failed\n" : "accomp: all checks passed\n", fails);
    return fails != 0;
}

/* SPDX-License-Identifier: MPL-2.0 */
/* The accompaniment's styles, bass lines, and chord rhythms. Each is written out here from common knowledge of how
 * the rhythm is played; none is copied or converted from a collection (not MMA, not Impro-Visor, not openstand, not
 * a drum-pattern book or dataset).
 *
 * A rhythm is text, a character a step: '0' no hit, '1' a hit, '2' an accent. The drum rows are, in order, the
 * kick, the snare, the hat, and the fourth sound (a clave or a tom: the firmware's ACC_SOUND). */
#include "accomp.h"

#define CT(d) {ACC_CHORD, d, 0}          /* the d-th chord tone above the bottom note */
#define CTO(d, o) {ACC_CHORD, d, o}      /* the same, o octaves up */
#define SC(d) {ACC_SCALE, d, 0}          /* d scale steps from the bottom note */
#define AP(d) {ACC_APPROACH, d, 0}       /* a neighbour of where the bass goes next */
#define TG {ACC_TARGET, 0, 0}            /* where the bass goes next, played early */
#define N(a) (sizeof a / sizeof a[0])

/* ---- the styles' own basses, on each style's grid ---- */
/* Rock: the bottom note pumped in eighths, the chord tone above it at the end of the bar. */
static const acc_role_t ROCK_R[] = {CT(0), CT(0), CT(0), CT(0), CT(0), CT(0), CT(0), CT(2)};
static const acc_bass_t ROCK_B = {"ROCK", 4, "2010101020101010", ROCK_R, N(ROCK_R), 0, 0};
/* Bossa nova: the bottom note and the chord tone two above it (the root and fifth of a triad), each anticipated by
 * an eighth. */
static const acc_role_t BOSSA_R[] = {CT(0), CT(2), CT(2), CT(0)};
static const acc_bass_t BOSSA_B = {"BOSSA NOVA", 2, "2001100120011001", BOSSA_R, N(BOSSA_R), 0, 0};
/* Waltz: the bass on 1 ("oom"). */
static const acc_role_t ROOT_R[] = {CT(0)};
static const acc_bass_t WALTZ_B = {"WALTZ", 2, "200000", ROOT_R, 1, 2, 0};
/* Swing: a walking bass written out, a note a beat: the bottom note, a scale step up, the chord tone above, and an
 * approach note into the next bar's harmony. (WALK, below, works one out afresh every bar.) */
static const acc_role_t SWING_R[] = {CT(0), SC(1), CT(1), AP(-1)};
static const acc_bass_t SWING_B = {"SWING", 3, "200100100100", SWING_R, N(SWING_R), 0, 0};

/* Rock: straight eighths on a grid of sixteenths. Kick on 1 and 3 (and the "and" of 3), snare on 2 and 4, hats on
 * every eighth; chords on 1 and the "and" of 2, held.
 * Bossa nova: sixteen eighths, two bars of four. The kick's "heartbeat" (each beat and the eighth before the next),
 * closed hats on every eighth, and the bossa clave (3-2) as the fourth sound; the chords comp on the clave, as the
 * guitar is commonly taught.
 * Waltz: three beats, two steps a beat. Chords on 2 and 3 ("pah-pah"), the kick on 1, a light snare on 2 and 3.
 * Swing: four beats of triplets (twelve steps). The ride pattern on the hat (1, 2, the last triplet of 2, 3, 4, the
 * last triplet of 4), a snare ghost on 2 and 4, a light kick on every beat (feathered); chords on the last triplet
 * of 1 and on 3, short. */
const acc_style_t ACC_STYLES[] = {
    {"ROCK", 16, 4, &ROCK_B, "2000001000000000", 0,
     {"2000000020200000", "0000200000002000", "1010101010101010", 0}, ACC_CHROMA_OFF},
    {"BOSSA NOVA", 16, 2, &BOSSA_B, "1001001000100100", 2,
     {"2001100120011001", 0, "1111111111111111", "1001001000100100"}, ACC_CHROMA_OFF},
    {"WALTZ", 6, 2, &WALTZ_B, "001010", 1,
     {"200000", "001010", 0, 0}, ACC_CHROMA_OFF},
    {"SWING", 12, 3, &SWING_B, "001000100000", 2,
     {"100100100100", "000100000100", "200201200201", 0}, ACC_CHROMA_LIGHT},
};
const unsigned ACC_NSTYLES = sizeof ACC_STYLES / sizeof ACC_STYLES[0];

/* ---- the bass lines to choose from, whatever the style (acc_fit says where each can go) ---- */
/* Written in beats (they go on every style): */
static const acc_role_t R5_R[] = {CT(0), CTO(2, -1)};                   /* the bottom note, the fifth under it */
static const acc_role_t R58_R[] = {CT(0), CT(2), CTO(0, 1), CT(2)};     /* root, fifth, octave, fifth */
/* Written in eighths (the styles of two or four steps a beat): */
static const acc_role_t BOSSA5_R[] = {CT(0), CTO(2, -1), CTO(2, -1), CT(0)};
static const acc_role_t TUMBAO_R[] = {CT(2), TG};
static const acc_role_t DROP_R[] = {CT(0), CT(0), CT(1), CT(2)};
static const acc_role_t BOOGIE_R[] = {CT(0), CT(0), CT(1), CT(1), CT(2), CT(2), SC(5), CT(2)};
static const acc_role_t FIVE_R[] = {CT(0), CT(1), CT(2), CT(1), SC(1)};

const acc_bass_t ACC_BASSES[] = {
    {"STYLE'S OWN", 0, 0, 0, 0, 0, 0},                                  /* (a place in the list: the style's own) */
    /* worked out as it goes, by rule: accomp.h, "the walking bass" */
    {"WALK", 0, 0, 0, 0, 0, 1},
    /* the bottom note once a bar of four, held */
    {"ROOT", 1, "2000", ROOT_R, 1, 0, 0},
    /* the bottom note on every beat */
    {"ROOT BEATS", 1, "2111", ROOT_R, 1, 0, 0},
    /* the bottom note and the fifth under it, a beat apart with a beat's rest after each: two-beat country and
     * polka bass */
    {"ROOT FIFTH", 1, "2010", R5_R, N(R5_R), 1, 0},
    /* root, fifth, octave, fifth in quarters */
    {"ROOT 5 OCTAVE", 1, "2111", R58_R, N(R58_R), 0, 0},
    /* the bottom note in straight eighths: rock and punk */
    {"EIGHTHS", 2, "21111111", ROOT_R, 1, 0, 0},
    /* the bossa nova bass with the fifth under the root, not over it: each note anticipated by an eighth */
    {"BOSSA 5 UNDER", 2, "20011001", BOSSA5_R, N(BOSSA5_R), 0, 0},
    /* the anticipated bass of son and salsa (a tumbao): the fifth on the "and" of 2, and on 4 the next bar's
     * bottom note, held over the bar line; nothing on 1 */
    {"TUMBAO", 2, "00010010", TUMBAO_R, N(TUMBAO_R), 0, 0},
    /* reggae, with the first beat left empty (as under a one-drop): a figure on the "and" of 2, 3, 4, and its "and" */
    {"ONE DROP", 2, "00012011", DROP_R, N(DROP_R), 1, 0},
    /* boogie-woogie in straight eighths: root, third, fifth, sixth, fifth, each twice but the last two */
    {"BOOGIE", 2, "21212121", BOOGIE_R, N(BOOGIE_R), 0, 0},
    /* the same line swung, on a triplet grid (the triplet styles only) */
    {"BOOGIE SHUFFLE", 3, "201201201201", BOOGIE_R, N(BOOGIE_R), 0, 0},
    /* three beats: the bottom note, then the fifth under it in the next bar (the roles alternate, a bar each) */
    {"WALTZ ROOT 5", 1, "200", R5_R, N(R5_R), 2, 0},
    /* five notes against four beats: the list goes round at its own length, so the line drifts against the bar
     * (an isorhythm) and comes back after five bars */
    {"FIVE ROUND", 1, "2111", FIVE_R, N(FIVE_R), 0, 0},
};
const unsigned ACC_NBASSES = sizeof ACC_BASSES / sizeof ACC_BASSES[0];

/* ---- the chords' rhythms to choose from ---- */
/* Written in sixteenths, named by where their hits fall (the steps of sixteen, counted from 1). The son clave and
 * the four after it are Nathan's (2026-12-26), as he wrote them: the son clave (3-2); the same without its third
 * hit; the Concertmate 600's Rock with chord variation III, by his ear; four hits a dotted eighth apart from the
 * third sixteenth (he gave it as two bars alike); three hits a dotted eighth apart from beat 2. */
const acc_pat_t ACC_CHORD_PATS[] = {
    {"STYLE'S OWN", 0, 0},
    {"SON CLAVE", 4, "1001001000101000"},
    {"1 4 11 13", 4, "1001000000101000"},
    {"CM600 ROCK 3", 4, "1101010111010101"},
    {"3 6 9 12", 4, "0010010010010000"},
    {"5 8 11", 4, "0000100100100000"},
    /* written in beats, for every style: */
    {"EVERY BEAT", 1, "1"},
    {"BEATS 2 AND 4", 1, "01"},
};
const unsigned ACC_NCHORD_PATS = sizeof ACC_CHORD_PATS / sizeof ACC_CHORD_PATS[0];

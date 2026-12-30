/* SPDX-License-Identifier: MPL-2.0 */
/* The accompaniment's styles, bass lines, and chord rhythms. Each but the SHAPE lines (below) is written out here from common knowledge of how
 * the rhythm is played; none is copied or converted from a collection (not MMA, not Impro-Visor, not openstand, not
 * a drum-pattern book or dataset).
 *
 * A rhythm is text, a character a step: '0' no hit, '1' a hit, '2' an accent. A drum row names its drum. */
#include "accomp.h"
#include "../drums.h"                 /* the drums' numbers (DR_*) */

#define CT(d) {ACC_CHORD, d, 0}          /* the d-th chord tone above the bottom note */
#define CTO(d, o) {ACC_CHORD, d, o}      /* the same, o octaves up */
#define SC(d) {ACC_SCALE, d, 0}          /* d scale steps from the bottom note */
#define AP(d) {ACC_APPROACH, d, 0}       /* a neighbour of where the bass goes next */
#define TG {ACC_TARGET, 0, 0}            /* where the bass goes next, played early */
#define N(a) (sizeof a / sizeof a[0])

/* ---- the styles' own basses, on each style's grid ---- */
/* Rock: the bottom note pumped in eighths, the chord tone above it at the end of the bar. */
static const acc_role_t ROCK_R[] = {CT(0), CT(0), CT(0), CT(0), CT(0), CT(0), CT(0), CT(2)};
static const acc_bass_t ROCK_B = {"ROCK", 4, "2010101020101010", ROCK_R, N(ROCK_R), 0, 0, 0};
/* Bossa nova: the bottom note and the chord tone two above it (the root and fifth of a triad), each anticipated by
 * an eighth. */
static const acc_role_t BOSSA_R[] = {CT(0), CT(2), CT(2), CT(0)};
static const acc_bass_t BOSSA_B = {"BOSSA NOVA", 2, "2001100120011001", BOSSA_R, N(BOSSA_R), 0, 0, 0};
/* Waltz: the bass on 1 ("oom"). */
static const acc_role_t ROOT_R[] = {CT(0)};
static const acc_bass_t WALTZ_B = {"WALTZ", 2, "200000", ROOT_R, 1, 2, 0, 0};
/* Swing: a walking bass written out, a note a beat: the bottom note, a scale step up, the chord tone above, and an
 * approach note into the next bar's harmony. (WALK, below, works one out afresh every bar.) */
static const acc_role_t SWING_R[] = {CT(0), SC(1), CT(1), AP(-1)};
static const acc_bass_t SWING_B = {"SWING", 3, "200100100100", SWING_R, N(SWING_R), 0, 0, 0};

/* Dance: the bottom note on the off-beat eighths, under a kick on every beat. */
static const acc_bass_t DANCE_B = {"DANCE", 4, "0010001000100010", ROOT_R, 1, 2, 0, 0};

/* Pops: the bottom note on 1, the "and" of 2 and 3, and the chord tone two above it before the bar turns. */
static const acc_role_t POPS_R[] = {CT(0), CT(0), CT(0), CT(2)};
static const acc_bass_t POPS_B = {"POPS", 4, "2000001010000010", POPS_R, N(POPS_R), 0, 0, 0};
/* Disco: octaves in eighths, the bottom note on the beat and its octave between. */
static const acc_role_t DISCO_R[] = {CT(0), CTO(0, 1)};
static const acc_bass_t DISCO_B = {"DISCO", 4, "2010101020101010", DISCO_R, N(DISCO_R), 1, 0, 0};
/* 16 beat: a sixteenth-note line that leaves 2 and 4 to the snare. */
static const acc_role_t B16_R[] = {CT(0), CT(0), CT(2), CT(0), CT(0), CTO(0, 1)};
static const acc_bass_t B16_B = {"16 BEAT", 4, "2001001010010010", B16_R, N(B16_R), 1, 0, 0};
/* Slow rock (12/8): the bottom note on 1 and 3, the chord tone two above it leading back in. */
static const acc_role_t SLOW_R[] = {CT(0), CT(0), CT(2)};
static const acc_bass_t SLOW_B = {"SLOW ROCK", 3, "200000100001", SLOW_R, N(SLOW_R), 0, 0, 0};
/* Samba: the bossa nova's bass at twice the pace, the fifth under the root. */
static const acc_role_t SAMBA_R[] = {CT(0), CTO(2, -1), CTO(2, -1), CT(0)};
static const acc_bass_t SAMBA_B = {"SAMBA", 4, "2001100120011001", SAMBA_R, N(SAMBA_R), 0, 0, 0};
/* Tango: four marked beats, the fifth on 3 and 4, and a step up into the next bar. */
static const acc_role_t TANGO_R[] = {CT(0), CT(0), CT(2), CT(2), AP(-1)};
static const acc_bass_t TANGO_B = {"TANGO", 4, "2000100010001010", TANGO_R, N(TANGO_R), 2, 0, 0};
/* Beguine: root, the fifth on the "and" of 2, root on 3, the fifth on the "and" of 4. */
static const acc_role_t BEGUINE_R[] = {CT(0), CT(2), CT(0), CT(2)};
static const acc_bass_t BEGUINE_B = {"BEGUINE", 4, "2000001010000010", BEGUINE_R, N(BEGUINE_R), 0, 0, 0};
/* Latin swing: an anticipated bass on a shuffle: the fifth on the last triplet of 2, the next bar's bottom note on
 * 4, held over the bar line. */
static const acc_role_t LSWING_R[] = {CT(0), CT(2), TG};
static const acc_bass_t LSWING_B = {"LATIN SWING", 3, "200002000100", LSWING_R, N(LSWING_R), 0, 0, 0};

/* The drums (the firmware's drum synth, drums.h). */
#define KICK(r) {DR_KICK, r}
#define SNARE(r) {DR_SNARE, r}
#define HAT(r) {DR_HAT, r}
#define OPEN(r) {DR_OPEN, r}
#define CLAP(r) {DR_CLAP, r}
#define TOM_LO(r) {DR_TOM_LO, r}
#define TOM_MID(r) {DR_TOM_MID, r}
#define TOM_HI(r) {DR_TOM_HI, r}
#define RIM(r) {DR_RIM, r}
#define CLAVE(r) {DR_CLAVE, r}
#define BELL(r) {DR_COWBELL, r}

/* Fill-ins, a bar each, read by the step of the bar (so one begun in the middle is its later part, where the weight
 * is). Written here as drummers commonly play them.
 * Sixteenths: the snare, then down the toms. A snare roll that grows, the kick under it. A syncopated figure on the
 * toms and the rim for the Latin styles. */
#define FILL_TOMS {SNARE("2011101100000000"), TOM_HI("0000000020110000"), TOM_MID("0000000000002100"), \
                   TOM_LO("0000000000000021"), KICK("2000000010000000")}
#define FILL_ROLL {SNARE("0000101010111122"), KICK("2000100010001000"), HAT("1010000000000000")}
#define FILL_LATIN {TOM_HI("2010010010000000"), TOM_MID("0000000000101000"), TOM_LO("0000000000000011"), \
                    RIM("0001001001000100"), KICK("2000000010000000")}
/* Claps and an open hat for the dance floor. */
#define FILL_CLAPS {KICK("2000200020002000"), CLAP("0000100010101111"), OPEN("0010001000100000")}
/* Triplets (twelve steps): the snare, then down the toms; and snare triplets that grow. */
#define FILL_TRIP_TOMS {SNARE("201101000000"), TOM_HI("000000211000"), TOM_MID("000000000210"), TOM_LO("000000000001"), \
                        KICK("200000100000")}
#define FILL_TRIP_ROLL {SNARE("000101111122"), KICK("200100100100")}
/* A bar of three (six eighths). */
#define FILL_WALTZ {SNARE("200111"), TOM_LO("000001"), KICK("200000")}
/* Sixteen eighths (the bossa nova's two bars): the second bar on the rim and the toms. */
#define FILL_BOSSA {KICK("2001100120011001"), HAT("1111111100000000"), RIM("1001001010110100"), \
                    TOM_HI("0000000000001000"), TOM_LO("0000000000000011")}

/* What the bass and the chords do in each fill (accomp.h, acc_fillpart_t), written here as rhythm sections commonly
 * play them: the bass's notes are worked out from the harmony.
 * With the toms: the bottom note on 1, then a run of sixteenths down through the last beat into the next bar, under
 * the low toms; the chords strike on 1 and hold. */
#define FP_TOMS {"2000000000001111", ACC_FIG_DOWN, "2000000000000000", 0}
/* With the snare roll: the bottom note on 1, then eighths climbing through beats 3 and 4 as the roll grows; the
 * chords rest and push on the last eighth. */
#define FP_ROLL {"2000000010101010", ACC_FIG_UP, "0000000000000020", 2}
/* The Latin figure: the bass on the bottom note with the high tom's accents and a pickup; the chords stab on the
 * rim's. */
#define FP_LATIN {"2010010010000010", ACC_FIG_HITS, "0001001001000100", 1}
/* The dance floor: the bass on the bottom note with the kick on 1, 2, and 3, then a run of sixteenths up through
 * beat 4; the chords stab with the claps. */
#define FP_CLAPS {"2000200020001111", ACC_FIG_UP, "0000200020002020", 1}
/* Triplets, with the toms: the bottom note on 1, a triplet run down through beat 4; the chords hold. */
#define FP_TRIP_TOMS {"200000000111", ACC_FIG_DOWN, "200000000000", 0}
/* Triplets, with the roll: the bass walks up a note a beat to the next bar; the chords rest, and push on the last
 * triplet. */
#define FP_TRIP_ROLL {"200100100100", ACC_FIG_UP, "000000000002", 1}
/* The waltz: the bass walks up through 2 and 3; the chord strikes on 1 and holds. */
#define FP_WALTZ {"201010", ACC_FIG_UP, "200000", 0}
/* The bossa nova's two bars: the bottom note at each bar, a run of eighths down through the last two beats; the
 * chords on each bar's 1, and a push on the last eighth. */
#define FP_BOSSA {"2000000020001111", ACC_FIG_DOWN, "2000000020000010", 2}

/* Rock: straight eighths on a grid of sixteenths. Kick on 1 and 3 (and the "and" of 3), snare on 2 and 4, hats on
 * every eighth; chords on 1 and the "and" of 2, held.
 * Pops: the eight-beat of a pop song. Kick on 1, the "and" of 2 and 3, snare on 2 and 4, hats in eighths with the
 * last one open; chords on 1 and 3, held.
 * Disco: four on the floor, snare and clap together on 2 and 4, the hat closed on the beat and open between; short
 * chords off the beat, as a rhythm guitar's.
 * 16 beat: hats in sixteenths, the eighths accented, a kick that pushes into 3, snare on 2 and 4.
 * Slow rock: 12/8, four beats of triplets (twelve steps). Hats on every triplet, the kick on 1 and 3 with a pickup,
 * snare on 2 and 4; the chords in triplets, as the piano of a slow ballad.
 * Bossa nova: sixteen eighths, two bars of four. The kick's "heartbeat" (each beat and the eighth before the next),
 * closed hats on every eighth, and the bossa clave (3-2) on the rim; the chords comp on the clave, as the guitar is
 * commonly taught.
 * Samba: in two, on sixteenths. The kick's heartbeat at twice the bossa's pace, hats in sixteenths with the first
 * and last of each beat accented, a tamborim's line on the rim, a high and a low tom as the surdo's answer.
 * Beguine: the beguine's figure (1, 2, the "and" of 2, 3, 4) on the rim and in the chords, hats in eighths, the
 * kick on 1 and 3.
 * Tango: four marked beats and a push into the next bar on the snare and in the chords, the kick on 1 and 3.
 * Latin swing: a shuffled Latin beat (the name is the home keyboards'). A cowbell on the beats, a clave folded onto
 * triplets on the rim, two toms as congas, the hat shuffling.
 * Waltz: three beats, two steps a beat. Chords on 2 and 3 ("pah-pah"), the kick on 1, a light snare on 2 and 3.
 * Swing: four beats of triplets (twelve steps). The ride pattern on the hat (1, 2, the last triplet of 2, 3, 4, the
 * last triplet of 4), a snare ghost on 2 and 4, a light kick on every beat (feathered); chords on the last triplet
 * of 1 and on 3, short.
 * Dance: four on the floor, as house has it. The kick on every beat, a clap on 2 and 4, the open hat on the
 * off-beat eighths with a closed one before it; short chords on the off-beats. */
const acc_style_t ACC_STYLES[] = {
    {"ROCK", 16, 4, &ROCK_B, "2000001000000000", 0, ACC_CHROMA_OFF,
     {KICK("2000000020200000"), SNARE("0000200000002000"), HAT("1010101010101010")}, {FILL_TOMS, FILL_ROLL},
     {FP_TOMS, FP_ROLL}},
    {"BOSSA NOVA", 16, 2, &BOSSA_B, "1001001000100100", 2, ACC_CHROMA_OFF,
     {KICK("2001100120011001"), HAT("1111111111111111"), RIM("1001001000100100")}, {FILL_BOSSA},
     {FP_BOSSA, {0, 0, 0, 0}}},
    {"WALTZ", 6, 2, &WALTZ_B, "001010", 1, ACC_CHROMA_OFF,
     {KICK("200000"), SNARE("001010"), HAT("101010")}, {FILL_WALTZ},
     {FP_WALTZ, {0, 0, 0, 0}}},
    {"SWING", 12, 3, &SWING_B, "001000100000", 2, ACC_CHROMA_LIGHT,
     {KICK("100100100100"), SNARE("000100000100"), HAT("200201200201")}, {FILL_TRIP_ROLL, FILL_TRIP_TOMS},
     {FP_TRIP_ROLL, FP_TRIP_TOMS}},
    {"DANCE", 16, 4, &DANCE_B, "0010001000100010", 1, ACC_CHROMA_OFF,
     {KICK("2000200020002000"), CLAP("0000200000002000"), HAT("1000100010001000"), OPEN("0010001000100010")},
     {FILL_CLAPS, FILL_ROLL},
     {FP_CLAPS, FP_ROLL}},
    {"POPS", 16, 4, &POPS_B, "2000000010000000", 0, ACC_CHROMA_OFF,
     {KICK("2000001020000000"), SNARE("0000200000002000"), HAT("1010101010101000"), OPEN("0000000000000010")},
     {FILL_TOMS, FILL_ROLL},
     {FP_TOMS, FP_ROLL}},
    {"DISCO", 16, 4, &DISCO_B, "0010101000101010", 1, ACC_CHROMA_OFF,
     {KICK("2000200020002000"), SNARE("0000200000002000"), CLAP("0000100000001000"), HAT("1000100010001000"),
      OPEN("0010001000100010")}, {FILL_CLAPS, FILL_TOMS},
     {FP_CLAPS, FP_TOMS}},
    {"16 BEAT", 16, 4, &B16_B, "1001000000100000", 0, ACC_CHROMA_OFF,
     {KICK("2001000010100000"), SNARE("0000200000002000"), HAT("2121212121212121")}, {FILL_ROLL, FILL_TOMS},
     {FP_ROLL, FP_TOMS}},
    {"SLOW ROCK", 12, 3, &SLOW_B, "211211211211", 1, ACC_CHROMA_OFF,
     {KICK("200001200000"), SNARE("000200000200"), HAT("211211211211")}, {FILL_TRIP_TOMS, FILL_TRIP_ROLL},
     {FP_TRIP_TOMS, FP_TRIP_ROLL}},
    {"SAMBA", 16, 4, &SAMBA_B, "1001001010010010", 1, ACC_CHROMA_OFF,
     {KICK("2001100120011001"), HAT("2112211221122112"), RIM("1010110101011010"), TOM_HI("0000100000000000"),
      TOM_LO("0000000000001000")}, {FILL_LATIN, FILL_ROLL},
     {FP_LATIN, FP_ROLL}},
    {"TANGO", 16, 4, &TANGO_B, "2000100010001010", 2, ACC_CHROMA_OFF,
     {KICK("2000000010000000"), SNARE("2000100010001011")}, {FILL_ROLL, FILL_TOMS},
     {FP_ROLL, FP_TOMS}},
    {"BEGUINE", 16, 4, &BEGUINE_B, "2000101010001000", 2, ACC_CHROMA_OFF,
     {KICK("2000000010000000"), RIM("2000101010001000"), HAT("1010101010101010"), TOM_LO("0000000000000010")},
     {FILL_LATIN, FILL_TOMS},
     {FP_LATIN, FP_TOMS}},
    {"LATIN SWING", 12, 3, &LSWING_B, "200002000200", 1, ACC_CHROMA_OFF,
     {KICK("200000100000"), BELL("200100200100"), RIM("200002000200"), TOM_HI("000000000201"), TOM_LO("000002000000"),
      HAT("101101101101")}, {FILL_TRIP_TOMS, FILL_TRIP_ROLL},
     {FP_TRIP_TOMS, FP_TRIP_ROLL}},
};
const unsigned ACC_NSTYLES = sizeof ACC_STYLES / sizeof ACC_STYLES[0];

/* ---- more beats: drummers' playing, from the Groove MIDI Dataset (Google LLC, CC BY 4.0: see grooves.inc) ---- */
/* The basses beside them that no style above has. A two-beat bass, the root and the fifth under it; the anticipated
 * bass of son and salsa; reggae's, with 1 left empty; and a shuffle's, long and short. */
static const acc_role_t TWO_R[] = {CT(0), CTO(2, -1)};
static const acc_bass_t R5_B = {"TWO BEAT", 4, "2000000010000000", TWO_R, N(TWO_R), 4, 0, 0};
static const acc_role_t TUMB_R[] = {CT(2), TG};
static const acc_bass_t TUMBAO_B = {"TUMBAO", 4, "0000001000001000", TUMB_R, N(TUMB_R), 0, 0, 0};
static const acc_role_t REGG_R[] = {CT(0), CT(0), CT(1), CT(2)};
static const acc_bass_t RDROP_B = {"REGGAE", 4, "0000001020001010", REGG_R, N(REGG_R), 2, 0, 0};
static const acc_role_t SHUF_R[] = {CT(0), CT(0), CT(2), CT(2)};
static const acc_bass_t SHUF_B = {"SHUFFLE", 3, "200001200001", SHUF_R, N(SHUF_R), 0, 0, 0};
const acc_style_t ACC_GROOVES[] = {
#include "grooves.inc"
};
const unsigned ACC_NGROOVES = sizeof ACC_GROOVES / sizeof ACC_GROOVES[0];
/* .. and the same bars as they were played (acc_t.feel), a list a beat, in the same order */
#include "grooves_feel.inc"
/* .. and fills as played (REC) */
#include "fills.inc"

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
    {"STYLE'S OWN", 0, 0, 0, 0, 0, 0, 0},                                  /* (a place in the list: the style's own) */
    /* worked out as it goes, by rule: accomp.h, "the walking bass" */
    {"WALK", 0, 0, 0, 0, 0, 1, 0},
    /* the bottom note once a bar of four, held */
    {"ROOT", 1, "2000", ROOT_R, 1, 0, 0, 0},
    /* the bottom note on every beat */
    {"ROOT BEATS", 1, "2111", ROOT_R, 1, 0, 0, 0},
    /* the bottom note and the fifth under it, a beat apart with a beat's rest after each: two-beat country and
     * polka bass */
    {"ROOT FIFTH", 1, "2010", R5_R, N(R5_R), 1, 0, 0},
    /* root, fifth, octave, fifth in quarters */
    {"ROOT 5 OCTAVE", 1, "2111", R58_R, N(R58_R), 0, 0, 0},
    /* the bottom note in straight eighths: rock and punk */
    {"EIGHTHS", 2, "21111111", ROOT_R, 1, 0, 0, 0},
    /* the bossa nova bass with the fifth under the root, not over it: each note anticipated by an eighth */
    {"BOSSA 5 UNDER", 2, "20011001", BOSSA5_R, N(BOSSA5_R), 0, 0, 0},
    /* the anticipated bass of son and salsa (a tumbao): the fifth on the "and" of 2, and on 4 the next bar's
     * bottom note, held over the bar line; nothing on 1 */
    {"TUMBAO", 2, "00010010", TUMBAO_R, N(TUMBAO_R), 0, 0, 0},
    /* reggae, with the first beat left empty (as under a one-drop): a figure on the "and" of 2, 3, 4, and its "and" */
    {"ONE DROP", 2, "00012011", DROP_R, N(DROP_R), 1, 0, 0},
    /* boogie-woogie in straight eighths: root, third, fifth, sixth, fifth, each twice but the last two */
    {"BOOGIE", 2, "21212121", BOOGIE_R, N(BOOGIE_R), 0, 0, 0},
    /* the same line swung, on a triplet grid (the triplet styles only) */
    {"BOOGIE SHUFFLE", 3, "201201201201", BOOGIE_R, N(BOOGIE_R), 0, 0, 0},
    /* three beats: the bottom note, then the fifth under it in the next bar (the roles alternate, a bar each) */
    {"WALTZ ROOT 5", 1, "200", R5_R, N(R5_R), 2, 0, 0},
    /* five notes against four beats: the list goes round at its own length, so the line drifts against the bar
     * (an isorhythm) and comes back after five bars */
    {"FIVE ROUND", 1, "2111", FIVE_R, N(FIVE_R), 0, 0, 0},
    /* The SHAPE lines: the rhythm and the contour of twenty four-bar bass lines in a commercial MIDI pack,
     * which Nathan picked out (2026-12-26). Only where each note starts, on its grid, and whether it is the same
     * as the note before, higher, or lower, were taken: no pitch, no interval, no key, no note length. The pack's
     * files are not in this repository. The notes come from the harmony of the moment (accomp.h, "a contour
     * bass"). Numbered in the order Nathan chose them (named DROP 1 to 20 until 2026-12-30; a saved
     * setting is the line's place in this list, which has not changed). Sixteenths, but SHAPE 8 and SHAPE 14, which
     * are in triplets (the triplet styles only). */
    {"SHAPE 1", 4, "2010010010010011001001001001001000100100100100110010010010010000", 0, 0, 0, 0,
     "sussssdussudsssssdussu"},
    {"SHAPE 2", 4, "2101001011010100001100101101011021010010110101000011001011010110", 0, 0, 0, 0,
     "sdussdudsussdudusdussdudsussdudu"},
    {"SHAPE 3", 4, "2111001100101011211100110010110121110011001010112111001100101010", 0, 0, 0, 0,
     "ssssssssddusssssssuudsssssssddusssssssd"},
    {"SHAPE 4", 4, "2010010010010010201101001010111000100100100100102011010010101110", 0, 0, 0, 0,
     "sssssdussssssddusssdussssssdu"},
    {"SHAPE 5", 4, "2111001011011010211100101101101121110010110110102111001011011011", 0, 0, 0, 0,
     "sdddssssssudddsssssududddssssssudddsssssuu"},
    {"SHAPE 6", 4, "2000101010000001001010101001001000101010100000010010101010001000", 0, 0, 0, 0,
     "ssuusuddudddsuusuddud"},
    {"SHAPE 7", 4, "2011001010101010201000101010101020110010101010102011001010101010", 0, 0, 0, 0,
     "ssdusdddusssdusssdusdddusussdus"},
    {"SHAPE 8", 3, "201010111111001111101111001110111111001111101111", 0, 0, 0, 0,
     "sdusssuuddssssssuddussssuuddssssssud"},
    {"SHAPE 9", 4, "2001010110001000000101011001001020100101100010000001010110010010", 0, 0, 0, 0,
     "ssssssssssssdusssssssssd"},
    {"SHAPE 10", 4, "2000100010010110001010101001010020001000100101100010101010010100", 0, 0, 0, 0,
     "sssduddsssdudssduddsssud"},
    {"SHAPE 11", 4, "2000100010101000001010001010101120001000101010000010100010101000", 0, 0, 0, 0,
     "ssuudduuudddusuudduuud"},
    {"SHAPE 12", 4, "2000010101001010001001010100101100100101010010100010010101001010", 0, 0, 0, 0,
     "ssududdsududdusududdsuddu"},
    {"SHAPE 13", 4, "2000100100101010001010001010101020001001001010100010100010101010", 0, 0, 0, 0,
     "sssuddussuddussuddussudu"},
    {"SHAPE 14", 3, "200111110111001111101111000111110111001111101111", 0, 0, 0, 0,
     "ssssssssdusssssduuussssssdusssssudd"},
    {"SHAPE 15", 4, "2010001001001010001101001010101020100010010010100010010010101010", 0, 0, 0, 0,
     "sssssdussssudussssdussudd"},
    {"SHAPE 16", 4, "2000100010001101001010001000110100101000100011010010100010001010", 0, 0, 0, 0,
     "ssssssdusudddsssssdusud"},
    {"SHAPE 17", 4, "2000110110010010001011011000101020101101100100100010110110001010", 0, 0, 0, 0,
     "ssssssssssssuddusssssssdussud"},
    {"SHAPE 18", 4, "2000110111001100000111011100111020001101110011000001110111101110", 0, 0, 0, 0,
     "sssssududssssududussssududssssudsud"},
    {"SHAPE 19", 4, "2000101010101010000010101010101000001010101010100000101010101010", 0, 0, 0, 0,
     "ssdsusuddsuududsusuddsdsu"},
    {"SHAPE 20", 4, "0010010101010010001101010101001000100101010100100011010101010110", 0, 0, 0, 0,
     "ssssssssssssdussssssssssssd"},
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

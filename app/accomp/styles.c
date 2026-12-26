/* SPDX-License-Identifier: MPL-2.0 */
/* The accompaniment's styles. Each is written out here from common knowledge of how the rhythm is played; none is
 * copied or converted from a collection (not MMA, not Impro-Visor, not a drum-pattern book or dataset).
 *
 * A bar's patterns are text, a character a step: '0' no hit, '1' a hit, '2' an accent. The drum rows are, in order,
 * the kick, the snare, the hat, and the fourth sound (a clave or a tom: the firmware's ACC_PERC). */
#include "accomp.h"

#define R {ACC_REST, 0, 0, 0}
#define CT(d, len, vel) {ACC_CHORD, d, len, vel}       /* the d-th chord tone above the bottom note */
#define SC(d, len, vel) {ACC_SCALE, d, len, vel}       /* d scale steps from the bottom note */
#define AP(d, len, vel) {ACC_APPROACH, d, len, vel}    /* a neighbour of where the bass goes next */

/* Rock: straight eighths. Kick on 1 and 3 (and the "and" of 3), snare on 2 and 4, hats on every eighth; the bass
 * pumps the bottom note in eighths with the chord tone above it at the end of the bar; chords on 1 and the "and"
 * of 2, held. Sixteen steps so that the sixteenth-note chord patterns fit it. */
static const acc_step_t ROCK_BASS[16] = {
    CT(0, 2, 110), R, CT(0, 2, 90), R, CT(0, 2, 100), R, CT(0, 2, 90), R,
    CT(0, 2, 110), R, CT(0, 2, 90), R, CT(0, 2, 100), R, CT(2, 2, 95), R};

/* Bossa nova: sixteen eighths, two bars of four. The kick's "heartbeat" (each beat and the eighth before the
 * next), closed hats on every eighth, and the bossa clave (3-2) as the fourth sound; the bass on the bottom note
 * and the chord tone two above it (the root and fifth of a triad), each anticipated by an eighth; the chords comp
 * on the clave, as the guitar is commonly taught. */
static const acc_step_t BOSSA_BASS[16] = {
    CT(0, 3, 105), R, R, CT(2, 1, 85), CT(2, 3, 100), R, R, CT(0, 1, 85),
    CT(0, 3, 105), R, R, CT(2, 1, 85), CT(2, 3, 100), R, R, CT(0, 1, 85)};

/* Waltz: three beats, two steps a beat. The bass on 1, chords on 2 and 3 ("oom-pah-pah"), the kick on 1, a light
 * snare on 2 and 3. */
static const acc_step_t WALTZ_BASS[6] = {CT(0, 2, 110), R, R, R, R, R};

/* Swing: four beats of triplets (twelve steps). The ride pattern on the hat (1, 2, the last triplet of 2, 3, 4, the
 * last triplet of 4), hat-foot feel as a snare ghost on 2 and 4, a light kick on every beat ("four on the floor",
 * feathered); a walking bass, a note a beat: the bottom note, a scale step up, the chord tone above, and an
 * approach note into the next bar's harmony; chords on the "and" of 1 (last triplet) and on 3, short. */
static const acc_step_t SWING_BASS[12] = {
    CT(0, 3, 105), R, R, SC(1, 3, 90), R, R, CT(1, 3, 100), R, R, AP(-1, 3, 95), R, R};

const acc_style_t ACC_STYLES[] = {
    {"ROCK", 16, 4, ROCK_BASS, "2000001000000000", 0,
     {"2000000020200000", "0000200000002000", "1010101010101010", 0}, ACC_CHROMA_OFF},
    {"BOSSA NOVA", 16, 2, BOSSA_BASS, "1001001000100100", 2,
     {"2001100120011001", 0, "1111111111111111", "1001001000100100"}, ACC_CHROMA_OFF},
    {"WALTZ", 6, 2, WALTZ_BASS, "001010", 1,
     {"200000", "001010", 0, 0}, ACC_CHROMA_OFF},
    {"SWING", 12, 3, SWING_BASS, "001000100000", 2,
     {"100100100100", "000100000100", "200201200201", 0}, ACC_CHROMA_LIGHT},
};
const unsigned ACC_NSTYLES = sizeof ACC_STYLES / sizeof ACC_STYLES[0];

/* Chord patterns that can replace a sixteen-step style's own. The last three are Nathan's (2026-12-26), as he
 * wrote them: the son clave (3-2); a four-hit figure he gave beside it; and the Concertmate 600's Rock with chord
 * variation III, by his ear. */
const char *const ACC_CHORD_PATS[] = {0, "1001001000101000", "1001000000101000", "1101010111010101"};
const char *const ACC_CHORD_PAT_NAMES[] = {"STYLE'S OWN", "SON CLAVE", "FOUR HITS", "CM600 ROCK 3"};
const unsigned ACC_NCHORD_PATS = sizeof ACC_CHORD_PATS / sizeof ACC_CHORD_PATS[0];

/* SPDX-License-Identifier: MPL-2.0 */
/* The accompaniment's drums: a small synth of its own beside the FM engine, a voice a drum, each made the way that
 * drum is usually made in a drum machine (docs/RESEARCH.md, "Drum synthesis"): a sine with a pitch envelope and an
 * FM click for the kick and the toms; two tones and filtered noise for the snare, the rim and the clave; six square
 * waves at inharmonic pitches with noise, high-passed, for the hats; bursts of band-passed noise for the clap; two
 * square waves through a band-pass for the cowbell. Whole numbers only, nothing from a C library, no division while
 * it renders. Written for this firmware; no code or sample is taken from another.
 *
 * Context: dr_hit and dr_render in one context (the audio render's). The levels and the parameters are single
 * values the next hit reads: the main loop may set them while the render runs. */
#ifndef DRUMS_H
#define DRUMS_H
#include <stdint.h>

enum { DR_KICK, DR_SNARE, DR_HAT, DR_OPEN, DR_CLAP, DR_TOM_LO, DR_TOM_MID, DR_TOM_HI, DR_RIM, DR_CLAVE, DR_COWBELL,
       DR_N };

/* A drum's parameters, the four a drum machine usually gives, and its level. A hit takes them as they are then.
 *            tune (Hz)                 decay (ms, to 37%)   tone (0..127)               snap (0..127)
 * kick, tom  the pitch it settles at   the body             how far the pitch falls     the click (an FM modulator)
 * snare      the lower of two tones    the noise            the noise's high-pass       how much noise
 * rim, clave the lower tone            the tones            the noise's high-pass       how much noise (a tick)
 * hats       the lowest of six squares the whole            the high-pass's corner      how much noise among them
 * clap       the band-pass's centre    the tail             the band's width            how sharp each burst is
 * cowbell    the lower of two squares  the tail             the band-pass's centre      how much of the first strike */
typedef struct {
    uint16_t tune, decay;
    uint8_t tone, snap, level;           /* level: 100 as made, 0..127 */
} dr_par_t;
extern dr_par_t dr_par[DR_N];            /* (a drum page would turn these: issue #33) */

void dr_init(void);                      /* silent, the parameters as made */
void dr_kit_level(uint32_t level);       /* every drum's: 100 as made, 0..127 */
void dr_hit(uint32_t drum, uint32_t vel);    /* vel 1..127: louder, and sharper (more click, more snap); each hit
                                              * differs a little from the last in level, as a played drum's does */
void dr_render(int32_t *out, uint32_t n);    /* adds n frames to out, on the FM engine's scale (Q23) */
uint32_t dr_sounding(void);              /* drums ringing */
uint32_t dr_hits(uint32_t drum);         /* hits of that drum since dr_init (the tests) */
const char *dr_name(uint32_t drum);
const dr_par_t *dr_made(uint32_t drum);  /* its parameters as made */
int dr_of_gm(uint32_t note);             /* the drum a General MIDI percussion note names, or -1 */
#endif

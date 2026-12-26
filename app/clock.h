/* SPDX-License-Identifier: MPL-2.0 */
/* The firmware's one beat clock: twenty-four ticks to a beat (a quarter note), counted in frames of audio from the
 * tempo. The accompaniment, the arpeggiator and PLAY's light all step from its ticks, so they cannot drift apart:
 * a quarter is 24 ticks, an eighth 12, a triplet eighth 8, a sixteenth 6, a thirty-second 3.
 *
 * It knows nothing of who listens. Its phase (which tick is next, and how far along it is) is set by clk_start;
 * a beat shared by the host (issue #5) would set it through clk_phase. Counted in whole numbers: a tick falls due
 * each time frames * tempo * 24 passes 44100 * 600 (the tempo in tenths of a beat a minute), with the remainder
 * carried, so nothing is lost to rounding however long it runs. */
#ifndef CLOCK_H
#define CLOCK_H
#include <stdint.h>

#define CLK_PPQ 24u
#define CLK_FULL (44100u * 600u)         /* a tick, in frames * tenths of a bpm * CLK_PPQ */

typedef struct {
    uint32_t acc;                        /* toward the next tick, of CLK_FULL */
    uint32_t tick;                       /* the next tick to fall due, counted from the start (tick 0: a bar's first) */
} clk_t;

/* the next tick is tick `tick`, `acc` of CLK_FULL on its way (CLK_FULL: due at once) */
static inline void clk_phase(clk_t *c, uint32_t tick, uint32_t acc)
{
    c->tick = tick;
    c->acc = acc > CLK_FULL ? CLK_FULL : acc;
}

static inline void clk_start(clk_t *c) { clk_phase(c, 0, CLK_FULL); }   /* tick 0 falls due now */

/* n frames more at the tempo (tenths of a bpm): 1 when a tick falls due (*tick is which), else 0. Called with a
 * block of audio at a time, far shorter than a tick, so one at most. */
static inline int clk_advance(clk_t *c, uint32_t n, uint32_t bpm10, uint32_t *tick)
{
    c->acc += n * bpm10 * CLK_PPQ;
    if (c->acc < CLK_FULL)
        return 0;
    c->acc -= CLK_FULL;
    if (c->acc >= CLK_FULL)
        c->acc = 0;
    *tick = c->tick++;
    return 1;
}
#endif

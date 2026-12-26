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
 * block of audio at a time; a block is nearly always shorter than a tick, and when it is not, call again with no
 * frames until it answers 0, so no tick is lost. (256 frames at 999 bpm, times 24, times a ratio's 8: inside 32
 * bits with room.) */
static inline int clk_advance(clk_t *c, uint32_t n, uint32_t bpm10, uint32_t *tick)
{
    c->acc += n * bpm10 * CLK_PPQ;
    if (c->acc < CLK_FULL)
        return 0;
    c->acc -= CLK_FULL;
    *tick = c->tick++;
    return 1;
}

/* A second count of the same beat at a ratio: n of its beats in the time of m of the clock's (5 over 4: five beats
 * while the clock has four). It is fed the same frames at the same tempo as the clock, and counts them times n
 * against a tick m times as long, in whole numbers with the remainder carried: so from the tick they were set
 * together, after every m beats of the clock it has had exactly n beats, and its tick 24 * n * k falls due in the
 * same block as the clock's tick 24 * m * k, for as long as it runs. n and m are 1..8. */
typedef struct {
    uint32_t acc;                        /* toward its next tick, of CLK_FULL * m */
    uint32_t tick;
    uint8_t n, m;
} clk_rate_t;

/* Its tick 0 falls due at the clock's tick that has just fallen due (clk_advance has just answered 1: c->acc is how
 * far the clock is past that tick). clk_rate_advance is then called with no frames for this block. */
static inline void clk_rate_sync(clk_rate_t *r, const clk_t *c, uint32_t n, uint32_t m)
{
    r->n = (uint8_t)(n ? n : 1u);
    r->m = (uint8_t)(m ? m : 1u);
    r->tick = 0;
    r->acc = CLK_FULL * r->m + c->acc * r->n;
}

/* .. or together with clk_start: both ticks 0 fall due now. */
static inline void clk_rate_start(clk_rate_t *r, uint32_t n, uint32_t m)
{
    r->n = (uint8_t)(n ? n : 1u);
    r->m = (uint8_t)(m ? m : 1u);
    r->tick = 0;
    r->acc = CLK_FULL * r->m;
}

/* As clk_advance, with the same frames and tempo as the clock was given (again with no frames until it answers 0). */
static inline int clk_rate_advance(clk_rate_t *r, uint32_t n, uint32_t bpm10, uint32_t *tick)
{
    r->acc += n * bpm10 * CLK_PPQ * r->n;
    if (r->acc < CLK_FULL * r->m)
        return 0;
    r->acc -= CLK_FULL * r->m;
    *tick = r->tick++;
    return 1;
}
#endif

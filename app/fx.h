/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 fm1-ensemble contributors */
/* The effects (issue #42): a chorus, a delay, and a reverb, one after the other, on a send. What is sent to them is
 * the player's part (after its filter) and as much of the accompaniment as the two sends say; what comes back is
 * added to the sound, which itself goes on untouched. So an effect that is off is out of the path, and with all
 * three off nothing here runs.
 *
 *   in --+--> chorus --+--> delay --+--> reverb --> out (the three's outputs, each at its mix)
 *        +-------------+------------+
 *
 * The chorus is one delay of about 7 ms swept by a slow triangle. The delay is one line of up to a second, its
 * repeats a little darker each time, its length either a note value at the tempo (fx_tempo) or a time; a change of
 * length is faded over, not jumped. The reverb is six damped combs in parallel and two all-passes after them
 * (Schroeder's arrangement as Freeverb has it, with fewer combs), run at half the sample rate; ROOM, HALL and PLATE
 * differ in the combs' lengths, the damping, and how long the decay can be. Single-precision floats, no C library.
 *
 * Context: fx_set from the main loop (it leaves a finished set of values for the render to take at its next block);
 * the rest with the render. fx.c is its own unit (fm1.toml o2). */
#pragma once
#include <stdint.h>

#define FX_BLOCK 256u                    /* fx_run's most frames a call */
enum { FX_ROOM, FX_HALL, FX_PLATE, FX_NTYPE };
/* the delay's lengths: note values at the tempo (a sixteenth, an eighth triplet, an eighth, a dotted eighth, a
 * quarter, a dotted quarter, a half), then times, 20 ms to a second in steps of 20 */
#define FX_NSYNC 7u
#define FX_NTIME (FX_NSYNC + 50u)

typedef struct {
    uint8_t cho_on, cho_rate, cho_depth, cho_mix;   /* on; 0..127: 0.1 to 8 Hz; the sweep, to 5 ms; how much */
    uint8_t dly_on, dly_time, dly_fb, dly_mix;      /* on; FX_NTIME lengths; 0..100 % fed back; 0..127 how much */
    uint8_t rev_on, rev_type, rev_decay, rev_mix;   /* on; FX_*; 0..127 short to long; 0..127 how much */
    uint8_t send_back, send_drums;                  /* 0..127: how much of the bass and chords, and of the drums,
                                                     * is sent (the caller's: fx_run is given the sum) */
} fx_par_t;

void fx_init(void);                      /* silent, everything off */
void fx_defaults(fx_par_t *p);           /* off, with values worth switching on */
int fx_valid(const fx_par_t *p);
void fx_set(const fx_par_t *p);
uint32_t fx_on(void);                    /* bit 0 the chorus, 1 the delay, 2 the reverb: as last set */
void fx_tempo(uint32_t bpm10);           /* tenths of a beat a minute, for the delay's note values */
/* n frames (even, FX_BLOCK at most) of the 24-bit scale: `wet` is what the effects add. 0 when they are at rest (the
 * input silent and their tails over: wet is all 0 and nothing was worked out), else 1. */
uint32_t fx_run(const int32_t *in, int32_t *wet, uint32_t n);
uint32_t fx_delay_frames(void);          /* the delay's length now, in frames */
uint32_t fx_time_ms(uint32_t time, uint32_t bpm10);   /* a length in ms, as it would be at that tempo */
const char *fx_time_name(uint32_t time); /* "1/8D" for a note value; 0 for a time (fx_time_ms gives it) */
const char *fx_type_name(uint32_t type);

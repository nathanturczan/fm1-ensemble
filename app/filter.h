/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 fm1-ensemble contributors */
/* The player's filter: a little drive, then a resonant low-pass of four poles, over the whole of the player's part
 * (every note of it through the one filter, as a string machine's or an organ's: paraphonic). The FM engine has
 * none. With the cutoff at FLT_OPEN and no drive it is out of the path and costs a call a block.
 *
 * Context: flt_set from the main loop (it writes bytes the render reads at its next block); flt_note and flt_run
 * with the render. filter.c is its own unit (fm1.toml o2). */
#pragma once
#include <stdint.h>

#define FLT_OPEN 127u                    /* the cutoff all the way up: no filter */
#define FLT_BLOCK 32u                    /* flt_run's frames a call (the engine's block): the coefficients move once */

typedef struct {
    uint8_t cutoff;                      /* 0..126: about 33 Hz to 18 kHz, a semitone under a step; FLT_OPEN: none */
    uint8_t res;                         /* 0..127: none to a ringing peak (it does not sing by itself) */
    int8_t env;                          /* -63..63: how far its envelope moves the cutoff, in semitones */
    uint8_t drive;                       /* 0..127: a soft saturation before the filter; 0: none */
    uint8_t key;                         /* 0..100: how much the cutoff follows the last note played, % (from C4) */
    uint8_t attack, decay;               /* 0..99: its envelope's rise (2 ms to 0.6 s) and fall (6 ms to 1.8 s to 37%) */
} flt_par_t;

void flt_init(void);                     /* open, no drive, silent */
void flt_set(const flt_par_t *p);
void flt_note(uint32_t note);            /* a note began: the envelope starts over, the cutoff follows the key */
void flt_run(int32_t *b, uint32_t n);    /* n frames (FLT_BLOCK at most) of the 24-bit scale, in place */
uint32_t flt_on(const flt_par_t *p);     /* 0: flt_run leaves the sound as it is */
uint32_t flt_hz(uint32_t cutoff);        /* the cutoff in Hz, as the page shows it (the key and the envelope aside) */

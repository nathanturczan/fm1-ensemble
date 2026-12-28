/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 fm1-ensemble contributors */
/* An analogue-style engine beside the FM one (issue #36): the oscillators of a string machine or a home keyboard of
 * the 1980s, to go through the filter and the chorus the firmware already has (filter.h is over the whole of the
 * player's part, as those instruments' filters were: paraphonic). A voice is a sawtooth, a pulse of a width that an
 * LFO can move, a second sawtooth a little out of tune with the first, and a square an octave down, mixed, under an
 * envelope of attack, decay, sustain, and release. The edges of the waves are rounded by the polynomial correction
 * usually called polyBLEP, so they do not fold back as false tones. Whole numbers only; nothing from a C library.
 * Written for this firmware; no code is taken from another.
 *
 * A PROTOTYPE: it is built and checked on the computer (tests/test_an.c) and is not yet in the firmware's sound.
 *
 * Context: an_note_on, an_note_off, an_pitch, and an_render in one context (the audio render's). an_set and an_tune
 * write single values the next block reads. */
#ifndef AN_H
#define AN_H
#include <stdint.h>

#define AN_VOICES 12u
#define AN_BLOCK 32u                     /* frames between the envelope's and the pitch's steps */

typedef struct {
    uint8_t saw, pulse, saw2, sub;       /* each wave's level in the mix, 0..127 */
    uint8_t width;                       /* the pulse's width, 0..127: half (a square) down to a twentieth */
    uint8_t pwm, pwm_rate;               /* how far an LFO moves the width, 0..127; its speed, tenths of a hertz */
    uint8_t detune;                      /* the second sawtooth's distance from the first, cents, 0..50 */
    uint8_t attack, decay, sustain, release;   /* 0..99: 1 ms to 4 s; the sustain a level */
} an_par_t;

void an_init(void);                      /* silent; a mix of the sawtooth and the pulse, an organ's envelope */
void an_set(const an_par_t *p);
void an_note_on(uint32_t note, uint32_t vel);    /* vel 1..127 */
void an_note_off(uint32_t note);
void an_all_off(void);                   /* every key released: the notes ring out */
void an_tune(uint32_t key, int32_t tenths);      /* key 0..11 (C = 0) bent by tenths of a cent, in every octave */
void an_pitch(int32_t q24);              /* every note's pitch moved by this, in octaves * 2^24 (bend, vibrato) */
void an_render(int32_t *out, uint32_t n);        /* adds n frames (a multiple of AN_BLOCK) to out, 24-bit scale */
uint32_t an_voices(void);                /* voices sounding */
#endif

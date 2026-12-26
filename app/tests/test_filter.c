/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 fm1-ensemble contributors */
/* The player's filter by itself (./test.sh): it stays inside its bounds at every cutoff with the resonance and the
 * drive all the way up, silence comes out of silence, open and clean it changes nothing, and it is a low-pass. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../filter.h"

#define UNIT 8388608
#define TEST_PI 3.14159265358979323846
static int fails;
static void check(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL %s\n", what);
        fails++;
    }
}

static uint32_t rng = 1;
static int32_t noise(void)
{
    rng = rng * 1664525u + 1013904223u;
    return (int32_t)(rng >> 8) - UNIT;   /* full scale either way */
}

static void set(uint32_t cutoff, uint32_t res, int env, uint32_t drive, uint32_t key)
{
    flt_par_t p = {(uint8_t)cutoff, (uint8_t)res, (int8_t)env, (uint8_t)drive, (uint8_t)key, 0, 48};
    flt_init();
    flt_set(&p);
}

/* a sine of that many Hz at half scale through the filter as set: its peak once it has settled, of full scale */
static double sine_peak(double hz)
{
    int32_t b[FLT_BLOCK];
    double peak = 0;
    uint32_t n, i;
    for (n = 0; n < 44100u / FLT_BLOCK; n++) {
        for (i = 0; i < FLT_BLOCK; i++)
            b[i] = (int32_t)(sin(2 * TEST_PI * hz * (n * FLT_BLOCK + i) / 44100.0) * UNIT / 2);
        flt_run(b, FLT_BLOCK);
        if (n > 22050u / FLT_BLOCK)
            for (i = 0; i < FLT_BLOCK; i++)
                if (fabs((double)b[i]) > peak)
                    peak = fabs((double)b[i]);
    }
    return peak / UNIT;
}

int main(void)
{
    int32_t b[FLT_BLOCK], ref[FLT_BLOCK];
    uint32_t c, r, d, n, i;
    /* every cutoff, with and without the resonance and the drive: full-scale noise, four voices' worth, then a
     * note with the envelope and the key at their furthest; then silence */
    for (c = 0; c <= 127u; c++)
        for (r = 0; r < 2u; r++)
            for (d = 0; d < 2u; d++) {
                long long worst = 0;
                int quiet = 0;
                set(c, r * 127u, c & 1u ? 63 : -63, d * 127u, 100);
                for (n = 0; n < 400u; n++) {
                    if (n % 97u == 0u)
                        flt_note(n % 128u);
                    for (i = 0; i < FLT_BLOCK; i++) {
                        long long v = (long long)noise() * 4;
                        b[i] = (int32_t)(v > 0x3FFFFFFF ? 0x3FFFFFFF : v < -0x3FFFFFFF ? -0x3FFFFFFF : v);
                    }
                    flt_run(b, FLT_BLOCK);
                    for (i = 0; i < FLT_BLOCK; i++)
                        if (llabs((long long)b[i]) > worst)
                            worst = llabs((long long)b[i]);
                }
                check(worst <= 8LL * UNIT, "the output stays inside eight times full scale");
                for (n = 0; n < 11000u; n++) {     /* eight seconds of nothing in */
                    memset(b, 0, sizeof b);
                    flt_run(b, FLT_BLOCK);
                    quiet = 1;
                    for (i = 0; i < FLT_BLOCK; i++)
                        quiet &= b[i] == 0;
                }
                check(quiet, "silence comes out once the ringing is over");
            }
    /* open and clean: not a sample changed, whatever the rest is set to */
    set(FLT_OPEN, 127, 63, 0, 100);
    flt_note(30);
    for (n = 0; n < 50u; n++) {
        for (i = 0; i < FLT_BLOCK; i++)
            ref[i] = b[i] = noise();
        flt_run(b, FLT_BLOCK);
        check(!memcmp(b, ref, sizeof b), "open and without drive, the sound is as it was");
    }
    {
        flt_par_t p = {FLT_OPEN, 0, 0, 0, 0, 0, 0}, q = {FLT_OPEN, 0, 0, 1, 0, 0, 0}, s = {126, 0, 0, 0, 0, 0, 0};
        check(!flt_on(&p) && flt_on(&q) && flt_on(&s), "on with a cutoff or a drive");
    }
    /* a low-pass: far under the cutoff a sine passes, two octaves over it it is 40 dB down or so (24 dB an octave) */
    set(60, 0, 0, 0, 0);
    {
        double hz = flt_hz(60), lo, hi;
        check(hz > 550 && hz < 760, "cutoff 60 is near 650 Hz");
        lo = sine_peak(hz / 8);
        set(60, 0, 0, 0, 0);
        hi = sine_peak(hz * 4);
        check(lo > 0.45 && lo < 0.55, "a sine far under the cutoff passes as it is");
        check(hi < lo / 60, "a sine two octaves over the cutoff is 36 dB down or more");
        set(60, 127, 0, 0, 0);
        check(sine_peak(hz) > 4 * lo * 0.6, "the resonance raises a sine at the cutoff");
    }
    check(flt_hz(0) >= 30 && flt_hz(0) <= 36 && flt_hz(126) > 16000 && flt_hz(126) < 19000, "the cutoff's range");
    /* the envelope opens the filter at a note and lets it close: a sine over the cutoff is louder just after */
    {
        flt_par_t p = {40, 0, 60, 0, 0, 0, 30};
        double first = 0, later = 0;
        flt_init();
        flt_set(&p);
        flt_note(60);
        for (n = 0; n < 3000u; n++) {
            for (i = 0; i < FLT_BLOCK; i++)
                b[i] = (int32_t)(sin(2 * TEST_PI * 3000.0 * (n * FLT_BLOCK + i) / 44100.0) * UNIT / 2);
            flt_run(b, FLT_BLOCK);
            for (i = 0; i < FLT_BLOCK; i++) {
                if (n >= 10u && n < 30u && fabs((double)b[i]) > first)
                    first = fabs((double)b[i]);
                if (n >= 2900u && fabs((double)b[i]) > later)
                    later = fabs((double)b[i]);
            }
        }
        check(first > 20 * later, "its envelope opens it at a note, and it closes again");
    }
    /* the key: a higher note, a higher cutoff */
    {
        flt_par_t p = {40, 0, 0, 0, 100, 0, 30};
        double low, high;
        flt_init();
        flt_set(&p);
        flt_note(36);
        low = sine_peak(1500);
        flt_init();
        flt_set(&p);
        flt_note(96);
        high = sine_peak(1500);
        check(high > 10 * low, "the cutoff follows the key");
    }
    /* the drive holds a loud sound at one voice's height and lifts a quiet one */
    set(FLT_OPEN, 0, 0, 127, 0);
    for (i = 0; i < FLT_BLOCK; i++)
        b[i] = (i & 1u ? 4 : -4) * UNIT;
    flt_run(b, FLT_BLOCK);
    check(abs(b[0]) <= UNIT && abs(b[0]) > UNIT * 9 / 10, "driven hard, four voices' worth comes out at one's");
    for (i = 0; i < FLT_BLOCK; i++)
        b[i] = UNIT / 100;
    flt_run(b, FLT_BLOCK);
    check(b[0] > 4 * (UNIT / 100), "driven hard, a quiet sound is louder");
    if (fails)
        return 1;
    printf("the filter's checks passed\n");
    return 0;
}

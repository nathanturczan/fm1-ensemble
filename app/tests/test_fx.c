/* SPDX-License-Identifier: MPL-2.0 */
/* The effects by themselves (fx.h): each one off adds nothing; on, what it adds is what it should be. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../fx.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define UNIT 8388608
static int32_t in[FX_BLOCK], wet[FX_BLOCK];
static int32_t out[44100 * 12 + FX_BLOCK];   /* (a run ends on a whole block) */

/* an impulse (or noise for `noise` frames) through the effects for `frames`: what they add, in out[] */
static void run(const fx_par_t *p, uint32_t frames, uint32_t noise, uint32_t bpm10)
{
    uint32_t at = 0, i, rng = 12345;
    fx_init();
    fx_set(p);
    fx_tempo(bpm10);
    while (at < frames) {
        for (i = 0; i < FX_BLOCK; i++) {
            uint32_t f = at + i;
            rng = rng * 1664525u + 1013904223u;
            in[i] = noise ? (f < noise ? (int32_t)(rng >> 10) - (1 << 21) : 0) : f == 0 ? UNIT / 2 : 0;
        }
        fx_run(in, wet, FX_BLOCK);
        memcpy(out + at, wet, sizeof wet);
        at += FX_BLOCK;
    }
}

static double rms(uint32_t a, uint32_t b)
{
    double s = 0;
    uint32_t i;
    for (i = a; i < b; i++)
        s += (double)out[i] * out[i];
    return b > a ? s / (b - a) : 0;
}

static uint32_t first(uint32_t from, uint32_t to, int32_t level)
{
    uint32_t i;
    for (i = from; i < to; i++)
        if (abs(out[i]) >= level)
            return i;
    return 0xFFFFFFFFu;
}

int main(void)
{
    fx_par_t p;
    uint32_t i, n = 0;
    fx_defaults(&p);
    CHECK(fx_valid(&p), "the defaults are valid");
    CHECK(!p.cho_on && !p.dly_on && !p.rev_on, "everything is off as made");
    /* off: nothing added, and nothing worked out */
    fx_init();
    fx_set(&p);
    CHECK(fx_on() == 0, "fx_on %u", fx_on());
    for (i = 0; i < FX_BLOCK; i++)
        in[i] = UNIT / 4;
    CHECK(fx_run(in, wet, FX_BLOCK) == 0, "off: at rest");
    for (i = 0; i < FX_BLOCK; i++)
        n += wet[i] != 0;
    CHECK(n == 0, "off adds nothing (%u frames)", n);
    /* on with the mix at 0 is off */
    p.dly_on = 1;
    p.dly_mix = 0;
    fx_set(&p);
    CHECK(fx_on() == 0, "a mix of 0 is off");

    /* the delay: a time of 200 ms; the first repeat is there, the second 200 ms on and quieter by the feedback */
    fx_defaults(&p);
    p.dly_on = 1;
    p.dly_time = FX_NSYNC + 9;           /* 200 ms */
    p.dly_fb = 50;
    p.dly_mix = 127;
    CHECK(fx_time_ms(p.dly_time, 1200) == 200, "200 ms is %u", fx_time_ms(p.dly_time, 1200));
    run(&p, 44100, 0, 1200);
    CHECK(fx_on() == 2, "fx_on %u", fx_on());
    CHECK(first(0, 44100, UNIT / 64) >= 8820 && first(0, 44100, UNIT / 64) <= 8822, "first repeat at %u", first(0, 44100, UNIT / 64));
    CHECK(rms(0, 8800) == 0, "nothing before the first repeat");
    {
        double a = rms(8810, 8900), b = rms(17630, 17720);
        CHECK(b > 0 && b < a * 0.3 && b > a * 0.05, "second repeat %.0f against %.0f", b, a);
    }
    /* .. a note value at the tempo: a dotted eighth at 120 is 375 ms, at 90 is 500 ms */
    p.dly_time = 3;
    CHECK(fx_time_ms(3, 1200) == 375 && fx_time_ms(3, 900) == 500, "dotted eighth %u %u", fx_time_ms(3, 1200), fx_time_ms(3, 900));
    run(&p, 44100, 0, 1200);
    CHECK(first(0, 44100, UNIT / 64) >= 16537 && first(0, 44100, UNIT / 64) <= 16539, "dotted eighth at %u", first(0, 44100, UNIT / 64));
    run(&p, 44100, 0, 900);
    CHECK(first(0, 44100, UNIT / 64) >= 22049 && first(0, 44100, UNIT / 64) <= 22051, "at 90: %u", first(0, 44100, UNIT / 64));
    /* .. one longer than the line is halved: a half note at 60 (2 s) is 1 s, then 0.5 s fits */
    CHECK(fx_time_ms(6, 600) == 1000, "half at 60: %u", fx_time_ms(6, 600));
    CHECK(fx_time_ms(6, 400) == 750, "half at 40: %u", fx_time_ms(6, 400));
    /* .. the tempo changing while it runs: no jump (the fade), and the new length after it */
    {
        uint32_t at = 0, rng = 1;
        int32_t big = 0;
        fx_init();
        fx_set(&p);
        fx_tempo(1200);
        while (at < 44100 * 3) {
            if (at >= 44100)
                fx_tempo(1500);
            for (i = 0; i < FX_BLOCK; i++) {
                rng = rng * 1664525u + 1013904223u;
                in[i] = (int32_t)(rng >> 12) - (1 << 19);
            }
            fx_run(in, wet, FX_BLOCK);
            for (i = 0; i < FX_BLOCK; i++)
                big = abs(wet[i]) > big ? abs(wet[i]) : big;
            at += FX_BLOCK;
        }
        CHECK(fx_delay_frames() == 13230, "after the tempo change %u", fx_delay_frames());
        CHECK(big < UNIT / 2, "no burst over the fade (%d)", big);
    }
    /* .. it never grows: full feedback, ten seconds of noise in, bounded, and it dies away */
    p.dly_fb = 100;
    p.dly_time = FX_NSYNC;
    run(&p, 44100 * 12, 44100 * 2, 1200);
    CHECK(rms(44100 * 2, 44100 * 3) < 4.0 * UNIT * (double)UNIT, "feedback bounded");
    CHECK(rms(44100 * 11, 44100 * 12) < rms(44100 * 2, 44100 * 3) * 0.5, "full feedback dies away");

    /* the chorus: what it adds is the sound a few ms late, moving: it starts 2 to 12 ms in */
    fx_defaults(&p);
    p.cho_on = 1;
    p.cho_mix = 127;
    p.cho_depth = 127;
    run(&p, 8192, 0, 1200);
    CHECK(fx_on() == 1, "fx_on %u", fx_on());
    CHECK(first(0, 8192, UNIT / 64) >= 80 && first(0, 8192, UNIT / 64) <= 540, "chorus at %u", first(0, 8192, UNIT / 64));
    CHECK(rms(600, 8192) == 0, "the chorus has no tail");

    /* the reverb: a tail that decays, longer with DECAY, and HALL longer than ROOM; no louder for being longer */
    fx_defaults(&p);
    p.rev_on = 1;
    p.rev_mix = 127;
    {
        double e[FX_NTYPE][2], late[2];
        uint32_t t, d;
        for (t = 0; t < FX_NTYPE; t++)
            for (d = 0; d < 2u; d++) {
                p.rev_type = (uint8_t)t;
                p.rev_decay = d ? 110 : 10;
                run(&p, 44100 * 4, 4410, 1200);
                e[t][d] = rms(0, 22050);
                late[d] = rms(44100 + 22050, 44100 * 2);
                CHECK(e[t][d] > 0, "type %u decay %u sounds", t, d);
                CHECK(rms(0, 8820) > rms(22050, 30870), "type %u decay %u decays", t, d);
                if (d)
                    CHECK(late[1] > late[0] * 4.0, "type %u: a longer decay rings longer (%.0f, %.0f)", t, late[1], late[0]);
            }
        for (t = 0; t < FX_NTYPE; t++)
            CHECK(e[t][1] < e[t][0] * 6.0 && e[t][1] > e[t][0] * 0.3, "type %u: as loud long as short (%.0f, %.0f)", t, e[t][1], e[t][0]);
    }
    /* .. and it comes to rest: silence in, and after its tail nothing is worked out */
    p.rev_type = FX_ROOM;
    p.rev_decay = 0;
    run(&p, 44100 * 4, 4410, 1200);
    memset(in, 0, sizeof in);
    CHECK(fx_run(in, wet, FX_BLOCK) == 0, "at rest after the tail");
    in[0] = UNIT / 4;
    CHECK(fx_run(in, wet, FX_BLOCK) == 1, "awake at a sound");
    /* all three, a loud chord's worth of noise: bounded */
    fx_defaults(&p);
    p.cho_on = p.dly_on = p.rev_on = 1;
    p.cho_mix = p.dly_mix = p.rev_mix = 127;
    p.dly_fb = 100;
    p.rev_decay = 127;
    run(&p, 44100 * 6, 44100 * 5, 1200);
    for (i = 0, n = 0; i < 44100 * 6; i++)
        n += abs(out[i]) > 64 * UNIT;
    CHECK(n == 0, "bounded with everything up (%u frames over)", n);
    /* how long a block takes here (a guide only: the FM-1's processor is another) */
    {
        clock_t t0 = clock();
        uint32_t b;
        for (b = 0; b < 20000; b++) {
            in[b % FX_BLOCK] = (int32_t)(b * 2654435761u) >> 10;
            fx_run(in, wet, FX_BLOCK);
        }
        printf("fx: all three on, %.2f us a block of %u frames (this computer)\n",
               (double)(clock() - t0) * 1e6 / CLOCKS_PER_SEC / 20000.0, FX_BLOCK);
    }
    printf("fx: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}

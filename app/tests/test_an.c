/* SPDX-License-Identifier: MPL-2.0 */
/* Host checks for the analogue-style engine's prototype (an.h; issue #36), and what a voice of it costs beside a
 * voice of the FM engine: ./test.sh, or cc -O2 -o t app/an.c app/tests/test_an.c && ./t */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "../an.h"

static int fails;
#define CHECK(what, ok)                                                \
    do {                                                               \
        if (!(ok)) {                                                   \
            printf("FAIL %s (line %d)\n", what, __LINE__);             \
            fails++;                                                   \
        }                                                              \
    } while (0)

static int32_t buf[44160];

static double hz(uint32_t n)             /* the pitch of buf's first n frames, from its rises through zero */
{
    uint32_t i, first = 0, last = 0, c = 0;
    for (i = 1; i < n; i++)
        if (buf[i - 1] < 0 && buf[i] >= 0) {
            if (!c)
                first = i;
            last = i;
            c++;
        }
    return c > 1 ? 44100.0 * (c - 1) / (last - first) : 0.0;
}

static int32_t peak(uint32_t from, uint32_t n)
{
    int32_t m = 0;
    uint32_t i;
    for (i = from; i < n; i++)
        m = buf[i] > m ? buf[i] : -buf[i] > m ? -buf[i] : m;
    return m;
}

static double level(double f, uint32_t from, uint32_t n)   /* how much of buf is at f */
{
    double re = 0, im = 0;
    uint32_t i;
    for (i = from; i < n; i++) {
        const double w = 0.5 - 0.5 * cos(6.283185307179586 * (i - from) / (n - from));
        re += w * buf[i] * cos(6.283185307179586 * f * i / 44100.0);
        im += w * buf[i] * sin(6.283185307179586 * f * i / 44100.0);
    }
    return sqrt(re * re + im * im);
}

int main(void)
{
    static const an_par_t SAW = {127, 0, 0, 0, 0, 0, 0, 0, 0, 0, 99, 10};
    static const an_par_t FULL = {90, 60, 70, 40, 60, 80, 30, 8, 5, 40, 80, 30};
    double f;
    uint32_t i;
    an_init();
    an_set(&SAW);
    /* A4 is 440 Hz; a quarter tone flat, 427.5; an octave's bend up, 880 */
    an_note_on(69, 100);
    memset(buf, 0, sizeof buf);
    an_render(buf, 44160);
    f = hz(44160);
    CHECK("A4 is 440 Hz", f > 439.5 && f < 440.5);
    CHECK("it sounds", peak(0, 44160) > 100000);
    CHECK("it leaves room for twelve", peak(0, 44160) < (1 << 23) / 4);
    an_tune(9, -500);
    memset(buf, 0, sizeof buf);
    an_render(buf, 44160);
    f = hz(44160);
    CHECK("a quarter tone flat is 427.5 Hz", f > 427.0 && f < 428.0);
    an_tune(9, 0);
    an_pitch(1 << 24);
    memset(buf, 0, sizeof buf);
    an_render(buf, 44160);
    f = hz(44160);
    CHECK("an octave up is 880 Hz", f > 879.0 && f < 881.0);
    an_pitch(0);
    /* let go: silent within the release, and the voice is free */
    an_note_off(69);
    memset(buf, 0, sizeof buf);
    an_render(buf, 44160);
    CHECK("released: silent by the end", peak(40000, 44160) == 0);
    CHECK("released: the voice is free", an_voices() == 0);
    /* the rounded edge: a sawtooth at 4978 Hz has its eighth partial above half the sampling rate, where it folds
     * back to 4276 Hz, under the note. Unrounded, that false tone is an eighth of the fundamental (18 dB under);
     * rounded, far less. */
    an_note_on(111, 127);                /* D#8 */
    memset(buf, 0, sizeof buf);
    an_render(buf, 44160);
    {
        const double f1 = 4978.0317, fa = 44100.0 - 8.0 * f1;
        const double a1 = level(f1, 4096, 44160), aa = level(fa, 4096, 44160);
        printf("an: a 4978 Hz sawtooth's false tone at %.0f Hz is %.1f dB under the fundamental\n", fa,
               20.0 * log10(a1 / (aa > 0 ? aa : 1e-9)));
        CHECK("a high sawtooth's false tone is 50 dB under", aa * 316.0 < a1);
    }
    an_note_off(111);
    memset(buf, 0, sizeof buf);
    an_render(buf, 44160);
    /* thirteen notes: twelve voices, and the oldest gives way */
    an_set(&FULL);
    for (i = 0; i < 13u; i++)
        an_note_on(48 + i, 100);
    CHECK("twelve voices at most", an_voices() == 12);
    memset(buf, 0, sizeof buf);
    an_render(buf, 44160);
    CHECK("twelve voices stay inside the scale", peak(0, 44160) < (1 << 23));
    /* what it costs: twelve voices of every wave for twenty seconds of sound */
    {
        clock_t t0 = clock();
        double s;
        for (i = 0; i < 20u; i++) {
            memset(buf, 0, sizeof buf);
            an_render(buf, 44160);
        }
        s = (double)(clock() - t0) / CLOCKS_PER_SEC;
        printf("an: twelve voices, every wave: %.2f%% of real time on this computer (%.1f ns a voice a frame)\n",
               s / 20.0 * 100.0, s * 1e9 / (20.0 * 44160 * 12));
    }
    an_all_off();
    for (i = 0; i < 10u; i++) {
        memset(buf, 0, sizeof buf);
        an_render(buf, 44160);
    }
    CHECK("all released: free", an_voices() == 0);
    if (fails)
        printf("an: %d check(s) failed\n", fails);
    else
        printf("an: all checks passed\n");
    return fails != 0;
}

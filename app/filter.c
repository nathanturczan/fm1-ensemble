/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 fm1-ensemble contributors */
/* The player's filter (filter.h). Two state-variable low-passes one after the other, each of the trapezoidal form
 * (Andrew Simper's, "Linear Trapezoidal Integrated SVF", 2013: stable for any cutoff and damping, and while they
 * move), the first with the resonance, the second flat (damping of the square root of 2): four poles, 24 dB an
 * octave, one peak. saadet's dsp.c uses the same form in fixed point; this is written apart from it, in the FM-1's
 * single-precision floats (no doubles, no C library: the tangent and the powers of two are worked out here).
 *
 * Before it, the drive: the sound times a gain into x - 4/27 x^3, which is straight in the middle, bends towards
 * 1 at 1.5, and is held at 1 past it. A quiet sound comes out louder by the gain, a loud one no louder than one
 * voice at full: several notes together press into each other, as in an amplifier turned up. */
#include "filter.h"

#define FS 44100.0f
#define PI 3.14159265f
#define UNIT 8388608.0f                  /* the engine's scale: one loud voice is near this */
#define TOP 133.0f                       /* the highest the cutoff goes, as a note (17.7 kHz: its tangent is 3.1) */
#define BLOCK_MS 0.7256f                 /* FLT_BLOCK frames */
#define TINY 1.0e-12f

static const float SEMI[13] = {1.0f, 1.059463f, 1.122462f, 1.189207f, 1.259921f, 1.334840f, 1.414214f, 1.498307f,
                               1.587401f, 1.681793f, 1.781797f, 1.887749f, 2.0f};

static struct {
    volatile flt_par_t p;
    float ic[4];                         /* the two stages' states */
    float pitch;                         /* the cutoff now, as a note (it follows its target over a few ms) */
    float env;                           /* the envelope, 0..1 */
    uint8_t stage;                       /* 0 at rest, 1 rising, 2 falling */
    uint8_t note;
    uint8_t live;                        /* it ran the last block (0: the next starts clean) */
} F;

static float pow2_12(uint32_t v)         /* 2^(v / 12) */
{
    return (float)(1u << (v / 12u)) * SEMI[v % 12u];
}

static float note_hz(float p)            /* a note (0..TOP, fractions between the semitones straight) in Hz */
{
    uint32_t i;
    float f;
    p = p < 0.0f ? 0.0f : p > TOP ? TOP : p;
    i = (uint32_t)p;
    f = p - (float)i;
    return 8.175799f * (float)(1u << (i / 12u)) * (SEMI[i % 12u] + (SEMI[i % 12u + 1u] - SEMI[i % 12u]) * f);
}

static float cut_note(uint32_t cutoff) { return 24.0f + (float)cutoff * 0.865f; }   /* 0: C1; 126: TOP */

static float tan_of(float x)             /* 0 .. 1.3: the sine's and cosine's series, to x^9 and x^10 */
{
    float q = x * x;
    float s = x * (1.0f - q * (1.0f / 6.0f) * (1.0f - q * (1.0f / 20.0f) * (1.0f - q * (1.0f / 42.0f) * (1.0f - q * (1.0f / 72.0f)))));
    float c = 1.0f - q * 0.5f * (1.0f - q * (1.0f / 12.0f) * (1.0f - q * (1.0f / 30.0f) * (1.0f - q * (1.0f / 56.0f) * (1.0f - q * (1.0f / 90.0f)))));
    return s / c;
}

void flt_init(void)
{
    uint32_t i;
    F.p.cutoff = FLT_OPEN;
    F.p.res = F.p.drive = F.p.key = F.p.attack = 0;
    F.p.env = 0;
    F.p.decay = 48;
    for (i = 0; i < 4u; i++)
        F.ic[i] = 0.0f;
    F.env = 0.0f;
    F.stage = 0;
    F.note = 60;
    F.live = 0;
}

void flt_set(const flt_par_t *p)
{
    F.p.cutoff = p->cutoff > FLT_OPEN ? FLT_OPEN : p->cutoff;
    F.p.res = p->res > 127u ? 127u : p->res;
    F.p.env = p->env < -63 ? -63 : p->env > 63 ? 63 : p->env;
    F.p.drive = p->drive > 127u ? 127u : p->drive;
    F.p.key = p->key > 100u ? 100u : p->key;
    F.p.attack = p->attack > 99u ? 99u : p->attack;
    F.p.decay = p->decay > 99u ? 99u : p->decay;
}

uint32_t flt_on(const flt_par_t *p) { return p->cutoff < FLT_OPEN || p->drive; }

uint32_t flt_hz(uint32_t cutoff) { return (uint32_t)note_hz(cut_note(cutoff > 126u ? 126u : cutoff)); }

void flt_note(uint32_t note)
{
    F.note = (uint8_t)(note > 127u ? 127u : note);
    F.stage = 1;
}

void flt_run(int32_t *b, uint32_t n)
{
    uint32_t cutoff = F.p.cutoff, res = F.p.res, drive = F.p.drive, i, any = 0;
    float a1, a2, a3, c1, c2, c3, k, g, q, in, pg = 1.0f, mk = 1.0f, i1, i2, i3, i4;
    /* its envelope goes on whether or not it is heard, so the filter can be brought in under a held note */
    if (F.stage == 1u) {
        F.env += BLOCK_MS / (2.0f * pow2_12(F.p.attack));
        if (F.env >= 1.0f) {
            F.env = 1.0f;
            F.stage = 2;
        }
    } else if (F.stage == 2u) {
        F.env *= 1.0f - BLOCK_MS / (6.0f * pow2_12(F.p.decay));
        if (F.env < 0.001f) {
            F.env = 0.0f;
            F.stage = 0;
        }
    }
    if (cutoff >= FLT_OPEN && !drive) {  /* open and clean: the sound as it is */
        F.live = 0;
        return;
    }
    if (!F.live) {                       /* it begins: from rest, at its cutoff */
        for (i = 0; i < 4u; i++)
            F.ic[i] = 0.0f;
        F.pitch = -1.0f;
    }
    F.live = 1;
    for (i = 0; i < n; i++)
        any |= (uint32_t)b[i];
    if (!any && F.ic[0] == 0.0f && F.ic[1] == 0.0f && F.ic[2] == 0.0f && F.ic[3] == 0.0f)
        return;                          /* nothing in, nothing ringing */
    if (drive) {
        pg = 0.6f + (float)drive * (5.4f / 127.0f);
        mk = pg < 1.0f ? 1.0f / pg : 1.0f;
    }
    if (cutoff >= FLT_OPEN) {            /* the drive alone */
        for (i = 0; i < n; i++) {
            float u = (float)b[i] * (pg / UNIT);
            u = u > 1.5f ? 1.5f : u < -1.5f ? -1.5f : u;
            b[i] = (int32_t)((u - u * u * u * (4.0f / 27.0f)) * (mk * UNIT));
        }
        return;
    }
    {
        float t = cut_note(cutoff) + F.env * (float)F.p.env + ((float)F.note - 60.0f) * (float)F.p.key * 0.01f;
        t = t < 12.0f ? 12.0f : t > TOP ? TOP : t;   /* (16 Hz at the lowest: under it nothing passes anyway) */
        F.pitch = F.pitch < 0.0f ? t : F.pitch + (t - F.pitch) * 0.35f;
    }
    g = tan_of(PI / FS * note_hz(F.pitch));
    q = (float)res * (1.0f / 127.0f);
    k = 1.414f * (1.0f - q) * (1.0f - q) + 0.06f;
    a1 = 1.0f / (1.0f + g * (g + k));
    a2 = g * a1;
    a3 = g * a2;
    c1 = 1.0f / (1.0f + g * (g + 1.414f));
    c2 = g * c1;
    c3 = g * c2;
    in = (1.0f - 0.4f * q) / UNIT;       /* (a little off the way in as the peak grows) */
    i1 = F.ic[0];
    i2 = F.ic[1];
    i3 = F.ic[2];
    i4 = F.ic[3];
    for (i = 0; i < n; i++) {
        float x = (float)b[i], v1, v2, v3;
        if (drive) {
            x *= pg / UNIT;
            x = x > 1.5f ? 1.5f : x < -1.5f ? -1.5f : x;
            x = (x - x * x * x * (4.0f / 27.0f)) * (mk * UNIT);
        }
        x *= in;
        v3 = x - i2;
        v1 = a1 * i1 + a2 * v3;
        v2 = i2 + a2 * i1 + a3 * v3;
        i1 = 2.0f * v1 - i1;
        i2 = 2.0f * v2 - i2;
        v3 = v2 - i4;
        v1 = c1 * i3 + c2 * v3;
        v2 = i4 + c2 * i3 + c3 * v3;
        i3 = 2.0f * v1 - i3;
        i4 = 2.0f * v2 - i4;
        v2 = v2 > 7.9f ? 7.9f : v2 < -7.9f ? -7.9f : v2;   /* (inside 32 bits, whatever the peak) */
        b[i] = (int32_t)(v2 * UNIT);
    }
    /* a state that has all but died is put at rest (no arithmetic on the smallest numbers, and silence comes out
     * as silence) */
    if (!any) {
        float m = (i1 < 0.0f ? -i1 : i1) + (i2 < 0.0f ? -i2 : i2) + (i3 < 0.0f ? -i3 : i3) + (i4 < 0.0f ? -i4 : i4);
        if (m < 1.0e-7f)
            i1 = i2 = i3 = i4 = 0.0f;
    }
    F.ic[0] = i1 > -TINY && i1 < TINY ? 0.0f : i1;
    F.ic[1] = i2 > -TINY && i2 < TINY ? 0.0f : i2;
    F.ic[2] = i3 > -TINY && i3 < TINY ? 0.0f : i3;
    F.ic[3] = i4 > -TINY && i4 < TINY ? 0.0f : i4;
}

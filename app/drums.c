/* SPDX-License-Identifier: MPL-2.0 */
/* The accompaniment's drum synth (drums.h). The methods are the common ones (docs/RESEARCH.md, "Drum synthesis");
 * the code is this firmware's own.
 *
 * Numbers: a phase is 32 bits a cycle; a sample is Q15; an envelope is Q24 and falls by a share of itself each
 * frame (DK: rate / 65536 of it, so to 37% in 65536 / rate frames); a filter's coefficient is Q14. Products stay
 * inside 32 bits (noted where it is close). */
#include "drums.h"

#define FULL (1u << 24)
#define QUIET 16384u                     /* an envelope under this (-60 dB) ends the drum */
#define HZ(f) ((uint32_t)(f) * 97391u)   /* a phase's step a frame: 2^32 / 44100 for each Hz (f under 44100) */
#define DK(e, r) ((e) -= (((e) >> 8) * (uint32_t)(r)) >> 8)

enum { K_BODY, K_TONE, K_METAL, K_CLAP, K_BELL };

/* What a drum is, beside its parameters: its kind; a second pitch as a ratio of the tune (Q6: the FM click's
 * modulator, the second tone, the second square); a time in ms (the pitch's fall; a body shorter than the noise;
 * 0: the decay parameter's); the noise's time in ms (0: the decay parameter's); the two tones' levels (Q6) */
typedef struct {
    uint8_t kind;
    uint16_t ratio;
    uint8_t ms, noise_ms, mix_a, mix_b;
} dr_def_t;
static const dr_def_t DEF[DR_N] = {
    {K_BODY, 320, 12, 0, 0, 0},          /* kick: the click's modulator at five times the pitch; it falls in 12 ms */
    {K_TONE, 114, 55, 0, 22, 13},        /* snare: tones at 1 and 1.78 (not a whole ratio), a body of 55 ms */
    {K_METAL, 0, 0, 0, 0, 0},            /* closed hat */
    {K_METAL, 0, 0, 0, 0, 0},            /* open hat */
    {K_CLAP, 0, 0, 0, 0, 0},
    {K_BODY, 140, 30, 0, 0, 0},          /* toms: a kick higher up, with less of a fall and a softer click */
    {K_BODY, 140, 26, 0, 0, 0},
    {K_BODY, 140, 22, 0, 0, 0},
    {K_TONE, 234, 0, 2, 26, 20},         /* rim: tones at 1 and 3.66, and a tick of noise 2 ms long */
    {K_TONE, 64, 0, 1, 44, 0},           /* clave: one tone */
    {K_BELL, 95, 12, 0, 0, 0},           /* cowbell: squares at 1 and 1.48; the first strike is 12 ms */
};
static const dr_par_t MADE[DR_N] = {
    /* tune, decay, tone, snap, level */
    {52, 120, 96, 70, 105},              /* kick: from about 208 Hz down to 52 */
    {185, 110, 64, 90, 85},              /* snare */
    {205, 40, 100, 40, 60},              /* closed hat */
    {205, 300, 100, 40, 60},             /* open hat */
    {1100, 110, 64, 100, 75},            /* clap */
    {98, 200, 20, 30, 85},               /* low tom */
    {147, 170, 20, 30, 85},              /* middle tom */
    {196, 140, 20, 30, 85},              /* high tom */
    {455, 9, 127, 60, 70},               /* rim */
    {2500, 28, 0, 0, 55},                /* clave */
    {540, 90, 64, 70, 55},               /* cowbell */
};
static const char *const NAME[DR_N] = {"KICK", "SNARE", "HAT", "OPEN HAT", "CLAP", "LOW TOM", "MID TOM", "HIGH TOM",
                                       "RIM", "CLAVE", "COWBELL"};
/* The hats' six squares, as ratios of the lowest (Q8): the pitches reported for the TR-808's six oscillators
 * (205.3, 304.4, 369.6, 522.7, 540 and 800 Hz), which share no harmonics. */
static const uint16_t METAL[6] = {256, 380, 461, 652, 673, 998};

typedef struct {
    uint8_t on, kind, bursts;
    uint16_t gain;                       /* Q12 */
    uint16_t r0, r1, rp, rt;             /* the envelopes' rates: env, env2, penv; the clap's tail */
    uint32_t age;
    uint32_t env, env2, penv;
    uint32_t ph[6], inc[6];
    uint32_t sw0, sw1;                   /* the pitch envelope's reach, as a phase step >> 16 */
    int32_t idx;                         /* the FM click's depth; the hats' and the cowbell's snap */
    int32_t f, q;                        /* the filter's coefficients */
    int32_t s0, s1;                      /* .. and its state */
    int16_t ma, mb, mn;                  /* the tones' and the noise's levels, Q12 */
} dv_t;

dr_par_t dr_par[DR_N];
static dv_t dv[DR_N];
static uint32_t dr_rng = 0x2545F491u, dr_count[DR_N];
static uint8_t dr_kit = 100;

static inline uint32_t rnd(void)
{
    uint32_t x = dr_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return dr_rng = x;
}
#define NOISE() ((int32_t)(rnd() >> 17) - 16384)   /* white, half of full scale */

/* A sine of a phase, Q15: a parabola and one correction (within a tenth of a percent of the peak). */
static inline int32_t dsin(uint32_t ph)
{
    int32_t x = (int32_t)ph >> 16, ax = x < 0 ? -x : x, y = (x * (32768 - ax)) >> 13, ay = y < 0 ? -y : y;
    return y + (((((y * ay) >> 15) - y) * 7373) >> 15);
}

static inline int32_t sat(int32_t x) { return x > 32767 ? 32767 : x < -32767 ? -32767 : x; }

static uint16_t rate(uint32_t ms)        /* an envelope's rate for a fall to 37% in that long */
{
    uint32_t r = 1486u / (ms ? ms : 1u);
    return (uint16_t)(r < 4u ? 4u : r);  /* (slower than this an envelope would stop short of QUIET) */
}

static int32_t pole(uint32_t hz)         /* a one-pole filter's coefficient for a corner there */
{
    uint32_t w = hz * 2334u / 1000u;     /* 2 pi hz / 44100, Q14 */
    return (int32_t)((w << 14) / (16384u + w));
}

static int32_t band(uint32_t hz)         /* the state-variable filter's, for a centre there */
{
    uint32_t w = hz * 2334u / 1000u;
    return (int32_t)(w > 12000u ? 12000u : w);
}

void dr_init(void)
{
    uint32_t i, j;
    for (i = 0; i < DR_N; i++) {
        dr_par[i] = MADE[i];
        dv[i].on = 0;
        dv[i].s0 = dv[i].s1 = 0;
        for (j = 0; j < 6; j++)
            dv[i].ph[j] = 0;
        dr_count[i] = 0;
    }
    dr_kit = 100;
}

void dr_kit_level(uint32_t level) { dr_kit = (uint8_t)(level > 127u ? 127u : level); }
uint32_t dr_hits(uint32_t d) { return d < DR_N ? dr_count[d] : 0; }
const dr_par_t *dr_made(uint32_t d) { return &MADE[d < DR_N ? d : 0]; }
const char *dr_name(uint32_t d) { return NAME[d % DR_N]; }

uint32_t dr_sounding(void)
{
    uint32_t i, n = 0;
    for (i = 0; i < DR_N; i++)
        n += dv[i].on;
    return n;
}

int dr_of_gm(uint32_t note)
{
    static const uint8_t GM[][2] = {{35, DR_KICK}, {36, DR_KICK}, {38, DR_SNARE}, {40, DR_SNARE}, {42, DR_HAT},
                                    {44, DR_HAT}, {46, DR_OPEN}, {39, DR_CLAP}, {41, DR_TOM_LO}, {43, DR_TOM_LO},
                                    {45, DR_TOM_MID}, {47, DR_TOM_MID}, {48, DR_TOM_HI}, {50, DR_TOM_HI},
                                    {37, DR_RIM}, {75, DR_CLAVE}, {56, DR_COWBELL}};
    uint32_t i;
    for (i = 0; i < sizeof GM / sizeof GM[0]; i++)
        if (GM[i][0] == note)
            return GM[i][1];
    return -1;
}

void dr_hit(uint32_t d, uint32_t vel)
{
    const dr_par_t *p;
    const dr_def_t *k;
    dv_t *v;
    uint32_t g, tune, snap, second, j;
    if (d >= DR_N || !vel)
        return;
    if (vel > 127u)
        vel = 127u;
    p = &dr_par[d];
    k = &DEF[d];
    v = &dv[d];
    dr_count[d]++;
    /* the level: the velocity, the drum's, the kit's, and a little chance (6% either way) so that no two hits are
     * the same; a harder hit has more snap as well */
    g = vel * p->level * dr_kit / 310u;
    g = (g * (240u + (rnd() & 31u))) >> 8;
    tune = p->tune ? p->tune : 1u;
    snap = p->snap * (64u + vel / 2u) / 127u;
    second = (tune * k->ratio) >> 6;
    if (!v->on) {                        /* (a drum still ringing goes on from where its waves are: no jump) */
        for (j = 0; j < 6; j++)
            v->ph[j] = 0;
        v->s0 = v->s1 = 0;
    }
    v->kind = k->kind;
    v->gain = (uint16_t)(g > 8191u ? 8191u : g);
    v->age = 0;
    v->env = v->env2 = v->penv = FULL;
    v->r0 = rate(p->decay);
    switch (k->kind) {
    case K_BODY:
        v->inc[0] = HZ(tune);
        v->inc[1] = HZ(second);
        v->sw0 = HZ(tune * p->tone / 32u) >> 16;
        v->rp = rate(k->ms);
        v->r1 = rate(8);                 /* the click: a modulator heard for its first 8 ms */
        v->idx = (int32_t)snap * 493;    /* up to 3 radians (x Q15 stays under 2^31) */
        break;
    case K_TONE:
        v->inc[0] = HZ(tune);
        v->inc[1] = HZ(second);
        v->sw0 = k->ms ? HZ(tune / 5u) >> 16 : 0;      /* a skin's tones start a fifth of the way up */
        v->sw1 = k->ms ? HZ(second / 5u) >> 16 : 0;
        v->rp = rate(10);
        if (k->ms)
            v->r0 = rate(k->ms);
        v->r1 = k->noise_ms ? rate(k->noise_ms) : rate(p->decay);
        v->ma = (int16_t)(k->mix_a * 64);
        v->mb = (int16_t)(k->mix_b * 64);
        v->mn = (int16_t)(snap * 32u);
        v->f = pole(600u + p->tone * 20u);
        v->q = pole(9000);
        break;
    case K_METAL:
        for (j = 0; j < 6; j++)
            v->inc[j] = (HZ(tune) >> 8) * METAL[j];
        v->f = pole(2000u + p->tone * 60u);
        v->idx = (int32_t)(p->snap > 127u ? 127u : p->snap);
        if (d == DR_HAT && dv[DR_OPEN].on)
            dv[DR_OPEN].r0 = rate(3);    /* the closed hat stops the open one */
        break;
    case K_CLAP:
        v->f = band(tune);
        v->q = (int32_t)(4000u + p->tone * 80u);
        v->bursts = 3;                   /* three claps 10 ms apart, then the tail */
        v->rt = v->r0;
        v->r0 = rate(2u + (127u - snap) / 16u);
        break;
    default:
        v->inc[0] = HZ(tune);
        v->inc[1] = HZ(second);
        v->f = band(1500u + p->tone * 18u);
        v->q = 9000;
        v->r1 = v->r0;
        v->r0 = rate(k->ms);
        v->idx = (int32_t)(p->snap > 127u ? 127u : p->snap);
        break;
    }
    v->on = 1;
}

void dr_render(int32_t *out, uint32_t n)
{
    uint32_t d, i;
    for (d = 0; d < DR_N; d++) {
        dv_t *v = &dv[d];
        const int32_t g = v->gain;
        uint32_t env = v->env, env2 = v->env2, penv = v->penv, ph0 = v->ph[0], ph1 = v->ph[1];
        uint32_t live = 0;
        int32_t s0 = v->s0, s1 = v->s1, y;
        if (!v->on)
            continue;
        switch (v->kind) {
        case K_BODY:
            for (i = 0; i < n; i++) {
                int32_t m;
                DK(env, v->r0);
                DK(env2, v->r1);
                DK(penv, v->rp);
                ph1 += v->inc[1];
                m = (dsin(ph1) * (int32_t)(env2 >> 9)) >> 15;
                ph0 += v->inc[0] + (penv >> 8) * v->sw0;
                y = (dsin(ph0 + (uint32_t)(m * v->idx)) * (int32_t)(env >> 9)) >> 15;
                out[i] += (y * g) >> 4;
            }
            break;
        case K_TONE:
            for (i = 0; i < n; i++) {
                int32_t x = NOISE(), h;
                DK(env, v->r0);
                DK(env2, v->r1);
                DK(penv, v->rp);
                ph0 += v->inc[0] + (penv >> 8) * v->sw0;
                ph1 += v->inc[1] + (penv >> 8) * v->sw1;
                s0 += ((x - s0) * v->f) >> 14;           /* the noise: high-passed, then its top taken off */
                h = x - s0;
                s1 += ((h - s1) * v->q) >> 14;
                y = (((dsin(ph0) * v->ma + dsin(ph1) * v->mb) >> 12) * (int32_t)(env >> 9)) >> 15;
                y += (((s1 * v->mn) >> 11) * (int32_t)(env2 >> 9)) >> 15;
                out[i] += (sat(y) * g) >> 4;
            }
            live = env2 > env ? env2 : env;              /* (it ends when both have) */
            break;
        case K_METAL:
            for (i = 0; i < n; i++) {
                int32_t sq = 0, x, h;
                uint32_t j;
                DK(env, v->r0);
                for (j = 0; j < 6; j++) {
                    v->ph[j] += v->inc[j];
                    sq += v->ph[j] >> 31 ? 10920 : -10920;
                }
                x = (sq * (128 - v->idx) + NOISE() * v->idx) >> 7;
                s0 += ((sat(x - s0)) * v->f) >> 14;      /* two high-passes: what is left is the squares' edges */
                h = x - s0;
                s1 += ((sat(h - s1)) * v->f) >> 14;
                y = (sat((h - s1) * 3) * (int32_t)(env >> 9)) >> 15;
                out[i] += (y * g) >> 4;
            }
            ph0 = v->ph[0];
            ph1 = v->ph[1];
            break;
        case K_CLAP:
            for (i = 0; i < n; i++) {
                int32_t x = NOISE(), hi;
                if (v->bursts && v->age == 441u) {       /* the next clap */
                    v->age = 0;
                    env = FULL;
                    if (--v->bursts == 1u) {
                        v->bursts = 0;
                        v->r0 = v->rt;   /* the last one rings: the tail */
                    }
                }
                v->age++;
                DK(env, v->r0);
                s0 += (v->f * s1) >> 14;                 /* band-pass (s0 the low, s1 the band) */
                hi = x - s0 - ((v->q * s1) >> 14);
                s1 = sat(s1 + ((v->f * hi) >> 14));
                y = (sat(s1 * 3) * (int32_t)(env >> 9)) >> 15;
                out[i] += (y * g) >> 4;
            }
            break;
        default:
            for (i = 0; i < n; i++) {
                int32_t x, hi, a;
                DK(env, v->r0);
                DK(env2, v->r1);
                ph0 += v->inc[0];
                ph1 += v->inc[1];
                x = (ph0 >> 31 ? 8000 : -8000) + (ph1 >> 31 ? 8000 : -8000);
                s0 += (v->f * s1) >> 14;
                hi = x - s0 - ((v->q * s1) >> 14);
                s1 = sat(s1 + ((v->f * hi) >> 14));
                a = (int32_t)(((env >> 9) * (uint32_t)v->idx + (env2 >> 9) * (uint32_t)(128 - v->idx)) >> 7);
                y = (sat(s1 * 2) * a) >> 15;
                out[i] += (y * g) >> 4;
            }
            live = env2 > env ? env2 : env;
            break;
        }
        v->env = env;
        v->env2 = env2;
        v->penv = penv;
        v->ph[0] = ph0;
        v->ph[1] = ph1;
        v->s0 = s0;
        v->s1 = s1;
        if (!live)
            live = env;
        if (live < QUIET && !(v->kind == K_CLAP && v->bursts))
            v->on = 0;
    }
}

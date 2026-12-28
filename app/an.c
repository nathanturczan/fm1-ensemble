/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 fm1-ensemble contributors */
/* The analogue-style engine's prototype: see an.h. */
#include "an.h"

#define FS 44100u
/* the twelve notes from C9 (MIDI 120) up, as phase steps of 2^32 a cycle at 44.1 kHz, and the C above for the last
 * step between two: round(f * 2^32 / 44100), f = 440 * 2^((n - 69) / 12) */
static const uint32_t TOP[13] = {815363807u, 863847862u, 915214929u, 969636441u, 1027294024u, 1088380105u, 1153098554u, 1221665363u, 1294309365u, 1371273005u, 1452813141u, 1539201906u, 1630727614u};

typedef struct {
    uint32_t ph1, ph2, inc1, inc2, rinc1, rinc2;   /* phases, their steps, and 2^44 / step (the edges' rounding) */
    int32_t env, env_to;                 /* the envelope now and at the block's end, Q23 */
    uint8_t note, vel, stage, on;        /* stage: 1 attack, 2 decay and sustain, 3 release */
    uint8_t sub;                         /* the square an octave down: which half it is in */
    uint32_t age;
} voice_t;

static voice_t v[AN_VOICES];
static an_par_t par;
static int32_t tune_q24[12], pitch_q24;
static uint32_t age, lfo_ph, pw_now;

static uint32_t step_of(int32_t q24)     /* a pitch in octaves * 2^24 above MIDI note 0 -> the phase step */
{
    int32_t semi_q8, s, oct;
    uint32_t f, a, b;
    if (q24 < 0)
        q24 = 0;
    semi_q8 = ((q24 >> 4) * 12) >> 12;   /* semitones, with eight bits under (no long multiply: q24 < 2^31) */
    s = semi_q8 >> 8;
    f = (uint32_t)semi_q8 & 255u;
    if (s > 131)
        s = 131, f = 0;
    oct = 10 - s / 12;                   /* octaves under the table's */
    a = TOP[s % 12];
    b = TOP[s % 12 + 1];
    a += ((b - a) >> 8) * f;
    return oct > 0 ? a >> oct : a;
}

static uint32_t rate_of(uint32_t t)      /* 0..99 -> a Q23 step a block: 1 ms .. 4 s for the whole way */
{
    /* blocks = ms * 44.1 / 32; ms = 1 * 4000^(t / 99), near enough by doubling every 8.3 steps */
    uint32_t ms16 = 16u << (t / 9u), blocks;   /* sixteenths of a millisecond, doubling every nine steps */
    ms16 += ms16 * (t % 9u) / 9u;
    blocks = ms16 * 44u / (32u * 16u) + 1u;
    return (1u << 23) / blocks;
}

void an_init(void)
{
    static const an_par_t MADE = {90, 60, 70, 40, 0, 40, 8, 8, 5, 40, 80, 30};
    uint32_t i;
    for (i = 0; i < AN_VOICES; i++) {
        v[i].on = 0;
        v[i].env = v[i].env_to = 0;
    }
    for (i = 0; i < 12u; i++)
        tune_q24[i] = 0;
    pitch_q24 = 0;
    age = lfo_ph = 0;
    par = MADE;
}

void an_set(const an_par_t *p) { par = *p; }
void an_tune(uint32_t key, int32_t tenths) { tune_q24[key % 12u] = tenths * 1398 + tenths / 10; }
void an_pitch(int32_t q24) { pitch_q24 = q24; }

void an_note_on(uint32_t note, uint32_t vel)
{
    uint32_t i, k = 0, best = 0xFFFFFFFFu;
    for (i = 0; i < AN_VOICES; i++) {    /* the same note again, else a silent voice, else the oldest released,
                                          * else the oldest */
        uint32_t score = !v[i].on ? 0u : (v[i].stage == 3u ? 0x40000000u : 0x80000000u) + (v[i].age & 0x3FFFFFFFu);
        if (v[i].on && v[i].note == note) {
            k = i;
            break;
        }
        if (score < best) {
            best = score;
            k = i;
        }
    }
    v[k].note = (uint8_t)note;
    v[k].vel = (uint8_t)(vel > 127u ? 127u : vel);
    v[k].stage = 1;
    if (!v[k].on)
        v[k].env = v[k].env_to = 0, v[k].ph1 = 0, v[k].ph2 = 0x55555555u;
    v[k].on = 1;
    v[k].age = ++age;
}

void an_note_off(uint32_t note)
{
    uint32_t i;
    for (i = 0; i < AN_VOICES; i++)
        if (v[i].on && v[i].note == note && v[i].stage != 3u)
            v[i].stage = 3;
}

void an_all_off(void)
{
    uint32_t i;
    for (i = 0; i < AN_VOICES; i++)
        if (v[i].on)
            v[i].stage = 3;
}

uint32_t an_voices(void)
{
    uint32_t i, n = 0;
    for (i = 0; i < AN_VOICES; i++)
        n += v[i].on;
    return n;
}

/* a sawtooth -2^15 .. 2^15 at phase p (step inc, rinc = 2^44 / inc), its edge rounded over a sample each side.
 * The long multiply is at an edge only: twice a cycle. */
static inline int32_t saw(uint32_t p, uint32_t inc, uint32_t rinc)
{
    int32_t s = (int32_t)(p >> 16) - 32768;
    if (p < inc) {                       /* just past the edge */
        int32_t x = (int32_t)(((uint64_t)p * rinc) >> 29);       /* 0 .. 2^15 */
        s -= ((x + x) - ((x * x) >> 15)) - 32768;
    } else if (p > 0u - inc) {           /* just before it */
        int32_t x = (int32_t)(((uint64_t)(0u - p) * rinc) >> 29);
        s += ((x + x) - ((x * x) >> 15)) - 32768;
    }
    return s;
}

void an_render(int32_t *out, uint32_t n)
{
    uint32_t i, k, at;
    for (at = 0; at + AN_BLOCK <= n; at += AN_BLOCK) {
        int32_t *o = out + at;
        /* the pulse's width: half a cycle down to a twentieth, moved by a triangle */
        uint32_t tri, w = 0x80000000u - (uint32_t)par.width * 15217765u;   /* 2^31 .. 2^32 / 20 */
        lfo_ph += (uint32_t)par.pwm_rate * 311653u;      /* 0.1 Hz: 2^32 * 32 / 44100 / 10 */
        tri = lfo_ph >> 16;
        tri = tri < 32768u ? tri : 65535u - tri;         /* 0 .. 32767 */
        w -= (uint32_t)(((uint64_t)(w - 214748365u) * par.pwm * tri) >> 22);
        pw_now = w;
        for (k = 0; k < AN_VOICES; k++) {
            voice_t *x = &v[k];
            int32_t g, dg, pitch;
            uint32_t ph1, ph2, inc1, inc2, r1, r2;
            if (!x->on)
                continue;
            /* the pitch, and what goes with it, once a block */
            pitch = (int32_t)x->note * 1398101 + (int32_t)x->note / 3 + tune_q24[x->note % 12u] + pitch_q24;   /* 2^24 / 12 a semitone */
            x->inc1 = step_of(pitch);
            x->inc2 = step_of(pitch + (int32_t)par.detune * 13981);          /* a cent: 2^24 / 1200 */
            x->rinc1 = 0xFFFFFFFFu / ((x->inc1 >> 12) + 1u);   /* (a 32-bit division: the step is 2^20 at least) */
            x->rinc2 = 0xFFFFFFFFu / ((x->inc2 >> 12) + 1u);
            /* the envelope's next level */
            x->env = x->env_to;
            if (x->stage == 1u) {
                x->env_to += (int32_t)rate_of(par.attack);
                if (x->env_to >= (1 << 23)) {
                    x->env_to = 1 << 23;
                    x->stage = 2;
                }
            } else {
                int32_t to = x->stage == 2u ? (int32_t)par.sustain * 84733 : 0;   /* 99 -> 2^23 */
                int32_t d = x->env_to - to;
                uint32_t r = rate_of(x->stage == 2u ? par.decay : par.release) << 2;
                /* toward the level by a part of what is left (an exponential: all but a fiftieth in the time set) */
                d -= ((d >> 8) * (int32_t)((r > (1u << 23) ? 1u << 23 : r) >> 8)) >> 7;
                if (d < 512 && d > -512)
                    d = 0;
                x->env_to = to + d;
                if (x->stage == 3u && x->env_to <= 0 && x->env <= 0) {
                    x->on = 0;
                    continue;
                }
            }
            g = (x->env >> 7) * x->vel;
            dg = ((x->env_to >> 7) * x->vel - g) / (int32_t)AN_BLOCK;
            ph1 = x->ph1, ph2 = x->ph2, inc1 = x->inc1, inc2 = x->inc2, r1 = x->rinc1, r2 = x->rinc2;
            for (i = 0; i < AN_BLOCK; i++) {
                int32_t a = saw(ph1, inc1, r1), s = 0;
                if (par.saw)
                    s += a * par.saw;
                if (par.pulse)           /* a pulse is a sawtooth less the same one a width on */
                    s += (a - saw(ph1 + w, inc1, r1)) * par.pulse;
                if (par.saw2)
                    s += saw(ph2, inc2, r2) * par.saw2;
                if (par.sub)             /* an octave down: a square that turns over at each of the sawtooth's edges */
                    s += (x->sub ? 16384 : -16384) * par.sub;
                /* s: up to 2^15 * 127 * 4 or so; the voice's level leaves room for twelve */
                o[i] += ((s >> 8) * (g >> 9)) >> 10;   /* (sixteen bits by fourteen: no long multiply a frame) */
                g += dg;
                if (ph1 + inc1 < ph1)
                    x->sub ^= 1u;
                ph1 += inc1;
                ph2 += inc2;
            }
            x->ph1 = ph1;
            x->ph2 = ph2;
        }
    }
}

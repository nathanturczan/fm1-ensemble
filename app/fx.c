/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 fm1-ensemble contributors */
/* The effects (fx.h). Written for this firmware. The reverb's arrangement and its delay lengths are Freeverb's
 * (Jezar at Dreampoint, 2000, public domain), halved for half the sample rate and with six of its eight combs. */
#include "fx.h"
#if __has_include("plat.h")
#include "plat.h"
#define FX_POOL PLAT_POOL
#else
#define FX_POOL
#endif

#define FS 44100u
#define DL 44160u                        /* the delay's line: a second and a little */
#define DL_MAX 44100u
#define DL_SCALE 1024.0f                 /* .. kept as 16 bits, one loud voice at an eighth of full: a chord has room */
#define XF 2048u                         /* frames a change of the delay's length is faded over */
#define CH 1024u                         /* the chorus's line (a power of two): 23 ms */
#define NCOMB 6u
#define NAP 2u
#define COMB_MAX 752u
#define AP_MAX 280u
#define REST_BLOCKS 512u                 /* 32 frames each: this long with silence in and next to nothing out, it rests */
#define REST_LEVEL 16.0f                 /* .. next to nothing: under this (114 dB under a loud voice) */

static const uint16_t COMB_LEN[NCOMB] = {558, 594, 638, 678, 711, 745};
static const uint16_t AP_LEN[NAP] = {278, 220};
/* a type: the lengths' scale (of 256), the damping, and the decay's range in tenths of a second (to 60 dB down) */
static const struct { uint16_t scale; float damp; uint16_t lo, hi; } TYPE[FX_NTYPE] = {
    {150, 0.40f, 3, 18}, {256, 0.30f, 8, 80}, {190, 0.12f, 4, 50}};
static const uint8_t SYNC_12[FX_NSYNC] = {3, 4, 6, 9, 12, 18, 24};   /* twelfths of a beat */
static const char *const SYNC_NAME[FX_NSYNC] = {"1/16", "1/8T", "1/8", "1/8D", "1/4", "1/4D", "1/2"};
static const char *const TYPE_NAME[FX_NTYPE] = {"ROOM", "HALL", "PLATE"};

typedef struct {                         /* what the render works with, made by fx_set */
    uint8_t on, dly_time;
    uint32_t cho_inc;                    /* the sweep's phase, a frame's step of 2^32 */
    float cho_base, cho_sweep, cho_mix;  /* frames; frames; gain */
    float dly_fb, dly_mix;
    uint16_t cl[NCOMB], al[NAP];
    float rv_g[NCOMB], rv_damp, rv_in, rv_mix;
    uint8_t rev_type;
} cfg_t;
static cfg_t cfg[2];
static volatile uint8_t cfg_cur;

static int16_t dl_buf[DL] FX_POOL;
static float ch_buf[CH] FX_POOL;
static float cb_buf[NCOMB][COMB_MAX] FX_POOL;
static float ap_buf[NAP][AP_MAX] FX_POOL;
static struct {
    uint8_t was;                         /* the effects on at the last block (one switched on starts clean) */
    uint8_t type;                        /* the reverb's type its lines hold */
    uint32_t dl_w, dl_fill;              /* where the delay writes; frames written since it was switched on */
    uint32_t dl_len, dl_to, dl_xf;       /* its length; the one it is fading to; frames of the fade left */
    float dl_lp;                         /* the repeats' low-pass */
    uint32_t ch_w, ch_ph;
    uint16_t ci[NCOMB], ai[NAP];
    float cf[NCOMB];                     /* the combs' damping filters */
    float rv0, rv1;                      /* the reverb's last two outputs (it is worked out every other frame) */
    uint32_t bpm10;
    uint32_t quiet;                      /* blocks with silence in and next to nothing out */
} S;

static float pow2f(float x)              /* 2^x, x from -126 to 30 */
{
    int32_t i = (int32_t)x;
    float f, r;
    if ((float)i > x)
        i--;
    f = x - (float)i;
    r = 1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * (0.0096181f + f * 0.0013333f))));
    while (i > 0) {
        r *= 2.0f;
        i--;
    }
    while (i < 0) {
        r *= 0.5f;
        i++;
    }
    return r;
}

static float sqrt_of(float x)            /* 0 .. 1 (Newton's steps from a start that is never far off) */
{
    float r = 0.5f + 0.5f * x;
    uint32_t i;
    if (x <= 0.0f)
        return 0.0f;
    for (i = 0; i < 5u; i++)
        r = 0.5f * (r + x / r);
    return r;
}

static float mix_of(uint32_t v) { return (float)(v * v) * (1.0f / (127.0f * 127.0f)); }

void fx_defaults(fx_par_t *p)
{
    p->cho_on = 0;
    p->cho_rate = 40;
    p->cho_depth = 64;
    p->cho_mix = 100;
    p->dly_on = 0;
    p->dly_time = 3;                     /* a dotted eighth */
    p->dly_fb = 40;
    p->dly_mix = 70;
    p->rev_on = 0;
    p->rev_type = FX_HALL;
    p->rev_decay = 50;
    p->rev_mix = 70;
    p->send_back = 0;
    p->send_drums = 0;
}

int fx_valid(const fx_par_t *p)
{
    return p->cho_on <= 1u && p->cho_rate <= 127u && p->cho_depth <= 127u && p->cho_mix <= 127u && p->dly_on <= 1u
        && p->dly_time < FX_NTIME && p->dly_fb <= 100u && p->dly_mix <= 127u && p->rev_on <= 1u
        && p->rev_type < FX_NTYPE && p->rev_decay <= 127u && p->rev_mix <= 127u && p->send_back <= 127u
        && p->send_drums <= 127u;
}

void fx_set(const fx_par_t *p)
{
    cfg_t *c = &cfg[!cfg_cur];
    uint32_t i, type = p->rev_type < FX_NTYPE ? p->rev_type : FX_HALL;
    float rt, g2 = 0.0f;
    c->on = (uint8_t)((p->cho_on && p->cho_mix ? 1u : 0u) | (p->dly_on && p->dly_mix ? 2u : 0u)
                      | (p->rev_on && p->rev_mix ? 4u : 0u));
    /* the chorus: 0.1 Hz to 8 Hz; the line read 7 ms back, swept by up to 5 ms either side */
    c->cho_inc = (uint32_t)(0.1f * pow2f((float)p->cho_rate * (6.33f / 127.0f)) * (4294967296.0f / (float)FS));
    c->cho_sweep = (float)p->cho_depth * (5.0f * 44.1f / 127.0f);
    c->cho_base = 7.0f * 44.1f;
    c->cho_mix = mix_of(p->cho_mix);
    c->dly_time = (uint8_t)(p->dly_time < FX_NTIME ? p->dly_time : 3u);
    c->dly_fb = (float)(p->dly_fb > 100u ? 100u : p->dly_fb) * 0.0095f;   /* to 0.95: it always dies away */
    c->dly_mix = mix_of(p->dly_mix);
    /* the reverb: each comb's feedback from the time to 60 dB down, 10^(-3 L / (fs T)) */
    rt = (float)TYPE[type].lo * 0.1f
        * pow2f((float)p->rev_decay * (1.0f / 127.0f) * 3.3219281f
                * (type == FX_ROOM ? 0.778151f : type == FX_HALL ? 1.0f : 1.09691f));   /* (log10 of hi / lo) */
    for (i = 0; i < NCOMB; i++) {
        c->cl[i] = (uint16_t)((COMB_LEN[i] * TYPE[type].scale / 256u) | 1u);
        c->rv_g[i] = pow2f(-9.9657843f * (float)c->cl[i] / (22050.0f * rt));
        g2 += c->rv_g[i] * c->rv_g[i];
    }
    for (i = 0; i < NAP; i++)
        c->al[i] = (uint16_t)((AP_LEN[i] * TYPE[type].scale / 256u) | 1u);
    c->rv_damp = TYPE[type].damp;
    c->rv_in = 0.3f * sqrt_of(1.0f - g2 * (1.0f / (float)NCOMB));   /* (a long decay is no louder than a short) */
    c->rv_mix = mix_of(p->rev_mix);
    c->rev_type = (uint8_t)type;
    cfg_cur = (uint8_t)!cfg_cur;
}

uint32_t fx_on(void) { return cfg[cfg_cur].on; }

void fx_init(void)
{
    fx_par_t p;
    uint32_t i, j;
    for (i = 0; i < DL; i++)
        dl_buf[i] = 0;
    for (i = 0; i < CH; i++)
        ch_buf[i] = 0.0f;
    for (i = 0; i < NCOMB; i++)
        for (j = 0; j < COMB_MAX; j++)
            cb_buf[i][j] = 0.0f;
    for (i = 0; i < NAP; i++)
        for (j = 0; j < AP_MAX; j++)
            ap_buf[i][j] = 0.0f;
    S.was = 0;
    S.type = 0xFF;
    S.dl_w = S.dl_fill = S.dl_len = S.dl_to = S.dl_xf = 0;
    S.dl_lp = 0.0f;
    S.ch_w = S.ch_ph = 0;
    for (i = 0; i < NCOMB; i++) {
        S.ci[i] = 0;
        S.cf[i] = 0.0f;
    }
    for (i = 0; i < NAP; i++)
        S.ai[i] = 0;
    S.rv0 = S.rv1 = 0.0f;
    S.bpm10 = 1200;
    S.quiet = 0;
    fx_defaults(&p);
    fx_set(&p);
    fx_set(&p);                          /* (both of the two sets) */
}

void fx_tempo(uint32_t bpm10) { S.bpm10 = bpm10 ? bpm10 : 1200u; }

static uint32_t time_frames(uint32_t time, uint32_t bpm10)
{
    uint32_t f;
    if (time >= FX_NSYNC) {
        f = (time - FX_NSYNC + 1u) * 882u;   /* 20 ms */
    } else {
        f = (FS * 600u / (bpm10 ? bpm10 : 1200u)) * SYNC_12[time] / 12u;
        while (f > DL_MAX)               /* longer than the line: half of it, still in time */
            f /= 2u;
    }
    return f < 32u ? 32u : f > DL_MAX ? DL_MAX : f;
}

uint32_t fx_time_ms(uint32_t time, uint32_t bpm10) { return (time_frames(time, bpm10) * 10u + 220u) / 441u; }
const char *fx_time_name(uint32_t time) { return time < FX_NSYNC ? SYNC_NAME[time] : 0; }
const char *fx_type_name(uint32_t type) { return TYPE_NAME[type < FX_NTYPE ? type : 0u]; }
uint32_t fx_delay_frames(void) { return S.dl_len; }

static void reverb_clear(void)
{
    uint32_t i, j;
    for (i = 0; i < NCOMB; i++) {
        for (j = 0; j < COMB_MAX; j++)
            cb_buf[i][j] = 0.0f;
        S.ci[i] = 0;
        S.cf[i] = 0.0f;
    }
    for (i = 0; i < NAP; i++) {
        for (j = 0; j < AP_MAX; j++)
            ap_buf[i][j] = 0.0f;
        S.ai[i] = 0;
    }
    S.rv0 = S.rv1 = 0.0f;
}

static inline float dl_read(uint32_t len)   /* the delay's line `len` frames back; 0 where nothing was written yet */
{
    uint32_t at;
    if (len > S.dl_fill)
        return 0.0f;
    at = S.dl_w >= len ? S.dl_w - len : S.dl_w + DL - len;
    return (float)dl_buf[at] * DL_SCALE;
}

uint32_t fx_run(const int32_t *in, int32_t *wet, uint32_t n)
{
    const cfg_t *c = &cfg[cfg_cur];
    const uint32_t on = c->on;
    uint32_t i, k, any = 0;
    float peak = 0.0f, rin = 0.0f;
    if (n > FX_BLOCK)
        n = FX_BLOCK;
    for (i = 0; i < n; i++)
        any |= (uint32_t)in[i];
    /* at rest: silence in, and next to nothing out for longer than the delay's line holds a sound */
    if (!on || (!any && S.quiet >= REST_BLOCKS + ((on & 2u) ? DL / 32u : 0u))) {
        for (i = 0; i < n; i++)
            wet[i] = 0;
        if (!on)
            S.was = 0;
        return 0;
    }
    /* an effect switched on starts with nothing in it */
    if ((on & 1u) && !(S.was & 1u)) {
        for (i = 0; i < CH; i++)
            ch_buf[i] = 0.0f;
    }
    if ((on & 2u) && !(S.was & 2u)) {
        S.dl_fill = 0;
        S.dl_lp = 0.0f;
        S.dl_len = S.dl_to = time_frames(c->dly_time, S.bpm10);
        S.dl_xf = 0;
    }
    if ((on & 4u) && (!(S.was & 4u) || S.type != c->rev_type)) {
        reverb_clear();
        S.type = c->rev_type;
    }
    S.was = (uint8_t)on;
    if ((on & 2u) && !S.dl_xf) {         /* the delay's length, as set and at the tempo now */
        uint32_t want = time_frames(c->dly_time, S.bpm10);
        if (want != S.dl_len) {
            S.dl_to = want;
            S.dl_xf = XF;
        }
    }
    for (i = 0; i < n; i++) {
        float x = (float)in[i], w = 0.0f;
        if (on & 1u) {                   /* the chorus */
            uint32_t ph = S.ch_ph >> 8;  /* 24 bits: a triangle from 0 up to 1 and back */
            float tri = (float)(ph < 0x800000u ? ph : 0x1000000u - ph) * (1.0f / 8388608.0f);
            float d = c->cho_base + c->cho_sweep * (2.0f * tri - 1.0f), f, y;
            uint32_t di;
            if (d < 1.0f)
                d = 1.0f;
            di = (uint32_t)d;
            f = d - (float)di;
            ch_buf[S.ch_w] = x;
            y = ch_buf[(S.ch_w - di) & (CH - 1u)] * (1.0f - f) + ch_buf[(S.ch_w - di - 1u) & (CH - 1u)] * f;
            S.ch_w = (S.ch_w + 1u) & (CH - 1u);
            S.ch_ph += c->cho_inc;
            y *= c->cho_mix;
            w += y;
            x += y;
        }
        if (on & 2u) {                   /* the delay */
            float y = dl_read(S.dl_len), s;
            int32_t q;
            if (S.dl_xf) {
                float a = (float)S.dl_xf * (1.0f / (float)XF);
                y = y * a + dl_read(S.dl_to) * (1.0f - a);
                if (!--S.dl_xf)
                    S.dl_len = S.dl_to;
            }
            S.dl_lp += 0.45f * (y - S.dl_lp);
            s = (x + S.dl_lp * c->dly_fb) * (1.0f / DL_SCALE);
            q = (int32_t)(s < 0.0f ? s - 0.5f : s + 0.5f);
            dl_buf[S.dl_w] = (int16_t)(q > 32767 ? 32767 : q < -32767 ? -32767 : q);
            if (++S.dl_w >= DL)
                S.dl_w = 0;
            if (S.dl_fill < DL)
                S.dl_fill++;
            y *= c->dly_mix;
            w += y;
            x += y;
        }
        if (on & 4u) {                   /* the reverb, every other frame, from the two frames' mean */
            if (!(i & 1u)) {
                rin = x;
                w += 0.5f * (S.rv0 + S.rv1) * c->rv_mix;   /* (between the last two it worked out) */
            } else {
                float xin = (rin + x) * 0.5f * c->rv_in, sum = 0.0f;
                for (k = 0; k < NCOMB; k++) {
                    float *b = cb_buf[k];
                    float y = b[S.ci[k]];
                    S.cf[k] = y + (S.cf[k] - y) * c->rv_damp;
                    b[S.ci[k]] = xin + S.cf[k] * c->rv_g[k];
                    if (++S.ci[k] >= c->cl[k])
                        S.ci[k] = 0;
                    sum += y;
                }
                for (k = 0; k < NAP; k++) {
                    float *b = ap_buf[k];
                    float y = b[S.ai[k]];
                    b[S.ai[k]] = sum + y * 0.5f;
                    if (++S.ai[k] >= c->al[k])
                        S.ai[k] = 0;
                    sum = y - sum;
                }
                w += S.rv1 * c->rv_mix;
                S.rv0 = S.rv1;
                S.rv1 = sum;
            }
        }
        wet[i] = (int32_t)w;
        if (w < 0.0f)
            w = -w;
        if (w > peak)
            peak = w;
    }
    S.quiet = any || peak >= REST_LEVEL ? 0u : S.quiet + (n + 31u) / 32u;   /* (counted in 32 frames) */
    return 1;
}

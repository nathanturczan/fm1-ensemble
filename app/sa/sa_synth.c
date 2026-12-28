/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 RemoteFM1 contributors */
/* Changed for the ensemble firmware, 2026: on the FM-1 the engine's RAM sections go to fm1-base's .app_ram; the
 * pool's section is named apart from them; saadet's own sixteen voices (eng_fm6_rom.h) are built in, with
 * sa_synth_rom_count, sa_synth_rom_name, and sa_synth_load_rom; saadet's macros and an algorithm's carriers are
 * reachable (sa_synth_macro, sa_synth_carriers); MONO (sa_synth_mono): one voice, the last key held, overlapping notes
 * joined without a new attack (FM6's fm6_legato); SA_PARTS parts, each with a voice, a level and a share of the
 * notes (sa_synth_part_*): part 0 renders as before, the others are added to it. */
/* The standalone instrument's DX7 (sa_synth.h): saadet's FM6, unchanged in its maths, on a small instrument of its
 * own. FM6 is eng_fm6.c (with fm6_core.c, fm6_msfa_ops.h, fm6_voice_policy.h: firmware/third_party/saadet-fm6),
 * compiled here against fm6_shim.h, the part of saadet's instrument it reads. This file is the rest of that
 * instrument, as saadet's voice.c is for an engine with its own envelopes: the POLY allocation, the gates, the
 * amplitude ramp at a voice's start and end, and per block: fm6_block (the patch, the controllers, the LFO, the voices
 * that rang out), fm6_render for each sounding voice, fm6_post (the DC filter). Played the same, it renders the same
 * samples as saadet (tests/fm6_parity.sh). */
#include <stdint.h>
#if __has_include(<string.h>)
#include <string.h>                      /* (before the section names go, below: the system's headers as they are) */
#endif

#ifdef PLAT_HOST
#define SA_POOL
#else
#define SA_POOL __attribute__((__section__(".pool")))   /* fm1-base's pool: RAM, zeroed at boot */
#endif
#if defined(RF_WIFI_O2) && !defined(PLAT_HOST)
#define FM6_SIN_ATTR __attribute__((section(".ram_bss")))   /* the Wi-Fi build (fm1-wifi.toml o2_cflags): RAMTEXT's
                                         * rest, as the pool before the Wi-Fi heap is full (app.h RF_LOW) */
#else
#define FM6_SIN_ATTR SA_POOL             /* the sine is read every sample: RAM (filled by fm6_tables_init) */
#endif
#if defined(__APPLE__)
/* saadet places its DSP code in sections of its own (".dsp_text", ".audio_text": fm1-base's app.ld, patched, puts
 * them in .text); a Mac's Mach-O wants "segment,section" names, so the simulator and the tests drop them */
#define section(name) unused
#elif !defined(PLAT_HOST)
/* fm1-base as it is has no .dsp_text or .audio_text: its place for an app's RAM code is .app_ram (plat.h
 * PLAT_RAM_CODE; tools/ramcode.py checks its calls, fm1.toml ram_code_allow names the ones through pointers) */
#define section(name) section(".app_ram")
#endif
#include "fm6_shim.h"

/* the DX7's INIT VOICE, packed (VMEM): every operator R 99 99 99 99, L 99 99 99 0, BREAK POINT C3 (39), no scaling,
 * ratio 1.00, detune 0, output 0 but OP1's 99; ALGORITHM 1, FEEDBACK 0, OSC KEY SYNC on; LFO speed 35, delay 0,
 * no depth, sync on, triangle, pitch sensitivity 3; pitch EG rates 99, levels 50; TRANSPOSE C3 (24) */
#define SA_INIT_OP(ol) 99, 99, 99, 99, 99, 99, 99, 0, 39, 0, 0, 0, 7 << 3, 0, ol, 1 << 1, 0
static const uint8_t FM6_INIT[SA_VMEM_LEN] = {
    SA_INIT_OP(0), SA_INIT_OP(0), SA_INIT_OP(0), SA_INIT_OP(0), SA_INIT_OP(0), SA_INIT_OP(99),   /* OP6 .. OP1 */
    99, 99, 99, 99, 50, 50, 50, 50, 0, 1 << 3, 35, 0, 0, 0, 3 << 4 | 0 << 1 | 1, 24,
    'I', 'N', 'I', 'T', ' ', 'V', 'O', 'I', 'C', 'E'};
#undef SA_INIT_OP

#define FM6_NO_FACTORY                   /* (saadet's factory voices and engine table: not here) */
/* FM6's memset inline: fm6_plan's (in fm6_control_ram, RAM code) must not call the C library's in the flash */
static inline __attribute__((always_inline)) void *sa_memset(void *d, int c, unsigned n)
{
    uint8_t *p = d;
    while (n--)
        *p++ = (uint8_t)c;
    return d;
}
#define memset sa_memset
#include "../third_party/saadet-fm6/eng_fm6.c"
#undef memset
#if defined(__APPLE__) || !defined(PLAT_HOST)
#undef section
#endif
#include "../third_party/saadet-fm6/eng_fm6_rom.h"   /* saadet's own voices (MPL-2.0) */
#define SA_NROM (sizeof FM6_ROM / sizeof FM6_ROM[0])
_Static_assert(SA_VCED_LEN == FP_SIZE && SA_VMEM_LEN == FM6_PACKED && SA_NFN == FN_ENGINE, "the API's sizes");

static fm6_part_t sa_part[NTRK] SA_POOL;   /* FM6's state of a part: its voices, LFO, controllers, DC filter */
static fm6_part_t *fm6_part(uint32_t part)
{
    return &sa_part[part % NTRK];
}

static struct {
    uint32_t age;                        /* the voices' starts, counted (the oldest is stolen first) */
    uint8_t rr[NTRK];                    /* round robin: where a part's search for a free voice starts */
    uint8_t pedal;                       /* the sustain pedal is down (part 0's) */
    uint8_t seen[NTRK], rest[NTRK];      /* a part with nothing sounding is not rendered: the voice's generation it
                                          * last ran with, and that it has run one block silent since */
    float level[NTRK];                   /* 1: as rendered */
} sa;
static const uint8_t SA_CAP[NTRK] = SA_PART_VOICES;

#define T (&trk[0])

/* MONO: the keys held, the last one sounding on the first voice */
static struct {
    uint8_t on, n;
    uint8_t note[16], vel[16];
} sa_mn;


/* the render's split (sa_synth_cores): 1, every voice at once on this core (FM6's serial path); 2, FM6's batch: the
 * voices queued as jobs, about half of them handed to the second core through the worker (sa_synth_worker), the rest
 * done here meanwhile. Without a worker, or when it does not take a job, this core does all of them */
static struct {
    uint8_t cores;
    int (*run)(void (*fn)(uint32_t), uint32_t arg);
    int (*wait)(void);
    uint32_t handed, kept, dropped;      /* blocks whose share the worker took; did not take; dropped (done here) */
} sa_mp = {1, 0, 0, 0, 0, 0};
static uint8_t sa_c1_list[NVOICE + 1u];  /* the jobs the second core runs, in order */

static void sa_jobs_run(const uint8_t *list, uint32_t n)
{
    uint32_t k;
    for (k = 0; k < n; k++) {
        sa_job_t *j = &sa_jobs[list[k]];
        j->kernel(j->data.b, j->pcm);
    }
}
static void sa_c1_job(uint32_t n) { sa_jobs_run(sa_c1_list, n); }   /* (on the second core) */

/* the block's queue: the voices split (the second core the first half of them in the queue's order, rounded up; the
 * voices that rang out stay here), run, then every job's buffer added to its output in the queue's order */
static void sa_batch_run(void)
{
    uint8_t c0[NVOICE + 1u];
    uint32_t i, n0 = 0, n1 = 0, voices = 0, posted = 0;
    for (i = 0; i < sa_njobs; i++)
        voices += !sa_jobs[i].cost;
    for (i = 0; i < sa_njobs; i++) {
        if (!sa_jobs[i].cost && n1 < (voices + 1u) / 2u && sa_mp.run && voices > 1u)
            sa_c1_list[n1++] = (uint8_t)i;
        else
            c0[n0++] = (uint8_t)i;
    }
    if (n1)
        posted = (uint32_t)sa_mp.run(sa_c1_job, n1);
    sa_jobs_run(c0, n0);
    if (n1) {
        if (!posted) {
            sa_mp.kept++;
            sa_jobs_run(sa_c1_list, n1);
        } else if (sa_mp.wait() < 0) {   /* given up (the fallback): its jobs dropped, done here */
            sa_mp.dropped++;
            sa_jobs_run(sa_c1_list, n1);
        } else {
            sa_mp.handed++;
        }
    }
    for (i = 0; i < sa_njobs; i++) {
        const sa_job_t *j = &sa_jobs[i];
        uint32_t k;
        for (k = 0; k < j->n; k++)
            j->out[k] += j->pcm[k];
    }
    sa_njobs = 0;
}

/* ------------------------------------------------------------------ the voices --- */
/* the voice for a new note (saadet's POLY allocation): the same note sounding retriggers its voice; else a free
 * voice, round robin; else the oldest released one; else the oldest held one, but never the lowest held note */
static voice_t *sa_alloc(track_t *t, uint32_t note)
{
    voice_t *v = t->v;
    uint32_t p = (uint32_t)(t - trk), cap = SA_CAP[p], i, best = cap, low = cap;
    /* The same note again (two keys mapped to one pitch, or a key struck twice): saadet takes the note's own voice,
     * but FM6 starts a note's envelopes from nothing, which on a voice still sounding is a click. So the sounding
     * one is let go into its release and the new note takes another voice, as a struck string would. With one
     * voice (the bass) there is no other, and it is taken as before. */
    for (i = 0; i < cap; i++)
        if (v[i].active && v[i].note == note) {
            if (cap == 1u)
                return &v[i];
            if (v[i].gate) {
                v[i].gate = v[i].sus = 0;
                v[i].stage = 3;
            }
        }
    for (i = 0; i < cap && best == cap; i++) {
        uint32_t k = (sa.rr[p] + i) % cap;
        if (!v[k].active)
            best = k;
    }
    sa.rr[p] = (uint8_t)(((best == cap ? sa.rr[p] : best) + 1u) % cap);
    if (best < cap)
        return &v[best];
    for (i = 0; i < cap; i++)
        if (v[i].gate && (low == cap || v[i].note < v[low].note))
            low = i;
    for (i = 0; i < cap; i++)
        if (!v[i].gate && v[i].stage != 4u && (best == cap || v[i].age < v[best].age))
            best = i;
    if (best == cap)
        for (i = 0; i < cap; i++)
            if ((i != low || cap == 1u) && (best == cap || v[i].age < v[best].age))
                best = i;
    return &v[best == cap ? 0 : best];
}

/* The voices of all the parts together (sa_synth_limit: SA_TOTAL unless the render ran short of time). Before part
 * p starts a note with that many sounding, one is given up (it fades out in a block): the oldest that was released,
 * of any part; else a held one, of the player's while the player has more than half of them (the oldest but the
 * lowest note held, which is the bottom of what is played), else of the chords, then the player's, then the bass.
 * So a player holding every voice gives way to the accompaniment's parts note by note, down to half, and the
 * accompaniment's parts are not taken for the player's notes until then. */
static uint8_t sa_lim = SA_TOTAL;
static uint32_t sa_sounding(uint32_t *lead)
{
    uint32_t q, i, total = 0;
    *lead = 0;
    for (q = 0; q < NTRK; q++)
        for (i = 0; i < SA_CAP[q]; i++)
            if (trk[q].v[i].active && trk[q].v[i].stage != 4u) {
                total++;
                *lead += q == SA_LEAD;
            }
    return total;
}
static void sa_give_up(uint32_t lead)
{
    static const uint8_t ORDER[NTRK + 1u] = {SA_LEAD, SA_CHORDS, SA_LEAD, SA_BASS};
    voice_t *best = 0;
    uint32_t q, i;
    for (q = 0; q < NTRK; q++)           /* the oldest that was released, of any part */
        for (i = 0; i < SA_CAP[q]; i++) {
            voice_t *v = &trk[q].v[i];
            if (v->active && v->stage != 4u && !v->gate && (!best || v->age < best->age))
                best = v;
        }
    for (q = lead > sa_lim / 2u ? 0u : 1u; q < NTRK + 1u && !best; q++) {
        uint32_t o = ORDER[q], low = SA_CAP[o], n = 0;
        if (o == SA_LEAD)                /* the player's lowest note is kept while there is another */
            for (i = 0; i < SA_CAP[o]; i++) {
                voice_t *v = &trk[o].v[i];
                if (v->active && v->stage != 4u) {
                    n++;
                    if (low == SA_CAP[o] || v->note < trk[o].v[low].note)
                        low = i;
                }
            }
        for (i = 0; i < SA_CAP[o]; i++) {
            voice_t *v = &trk[o].v[i];
            if (v->active && v->stage != 4u && (i != low || n < 2u) && (!best || v->age < best->age))
                best = v;
        }
    }
    if (best) {
        best->gate = best->sus = 0;
        best->stage = 4;
    }
}
static void sa_room(uint32_t p, uint32_t note)
{
    uint32_t i, total, lead;
    if (SA_CAP[p] == 1u)
        for (i = 0; i < SA_CAP[p]; i++)
            if (trk[p].v[i].active && trk[p].v[i].stage != 4u && trk[p].v[i].note == note)
                return;                  /* (the same note again on a part of one voice: its own voice) */
    total = sa_sounding(&lead);
    if (total >= sa_lim)
        sa_give_up(lead);
}
uint32_t sa_synth_limit(uint32_t n)
{
    uint32_t total, lead, k;
    sa_lim = (uint8_t)clamp((int32_t)n, (int32_t)SA_TOTAL_MIN, (int32_t)SA_TOTAL);
    for (k = 0; k < SA_TOTAL; k++) {     /* those over it go now */
        total = sa_sounding(&lead);
        if (total <= sa_lim)
            break;
        sa_give_up(lead);
    }
    return sa_lim;
}
uint32_t sa_synth_shed(void)
{
    uint32_t lead, total = sa_sounding(&lead);
    return sa_synth_limit(total ? total - 1u : SA_TOTAL_MIN);
}

/* Keys bent out of twelve-tone tuning (a scale with quarter tones: docs/PROTOCOL.md "Bent keys"). A key's tuning is
 * the same in every octave and for every part, so the table is by pitch class; a voice takes its key's when its note
 * starts, and afterwards moves to it over a few blocks (a held note retunes when the harmony changes, without a
 * click; a glide's own movement is the engine's, and this is added after it). Q24 octaves, as vmod_t.plog. */
static int32_t sa_tune[12];              /* what each key is bent by now */
static int32_t sa_bent[NTRK][NVOICE];    /* what each voice is bent by, on its way there */

/* A vibrato to play with (sa_synth_vibrato): part 0's pitch moved up and down by a sine of its own, whatever the
 * loaded voice's LFO does, added where a key's tuning is. The depth moves to what is asked over some blocks, so a
 * vibrato comes in and goes out without a step. */
#define SA_VIB_FULL 699050               /* the most, either way: 50 cents (Q24 octaves: 2^24 / 24) */
static uint32_t sa_vib_ph, sa_vib_inc = 17140913u;   /* 5.5 Hz: Hz * 2^32 * SA_CTL / SA_FS */
static int32_t sa_vib_want, sa_vib_depth;            /* 0..127 << 8 */
static int32_t sa_vib_now;                           /* what it adds in this block */
static int32_t sa_bend_more;                         /* pitch bend past the engine's twelve semitones (below) */

static void sa_vib_block(void)
{
    int32_t p, a, d = sa_vib_want - sa_vib_depth;
    sa_vib_depth += d > 64 || d < -64 ? d / 32 : d;       /* (most of the way in 70 ms) */
    if (!sa_vib_depth) {
        sa_vib_ph = 0;                       /* (the next one starts by going up from the note) */
        sa_vib_now = 0;
        return;
    }
    sa_vib_ph += sa_vib_inc;
    p = (int32_t)sa_vib_ph >> 16;            /* -32768..32767: a turn */
    a = p < 0 ? -p : p;
    p = p * (32768 - a) >> 13;               /* a sine near enough: -32768..32768 */
    sa_vib_now = (int32_t)((int64_t)p * sa_vib_depth * (SA_VIB_FULL / 127) >> 23);
}

/* a note starts on voice v (saadet's voice_start): a voice that was silent ramps up from 0 in its first block, one
 * that sounded goes on from its level (FM6 restarts its envelopes from where they are) */
static void sa_start(track_t *t, voice_t *v, uint32_t note, uint32_t vel)
{
    int sounding = v->active && v->stage != 0;
    voice_was = (uint8_t)(!v->active ? 0u : v->gate ? 2u : 1u);
    v->note = (uint8_t)note;
    v->vel = v->mvel = (uint8_t)vel;
    v->gate = v->active = 1;
    v->stage = 1;
    v->sus = 0;
    v->age = ++sa.age;
    if (!sounding)
        v->env_out = 0;
    sa_bent[t - trk][v - t->v] = sa_tune[note % 12u];
    fm6_note_on(t, v);
}

static void sa_release(voice_t *v)
{
    v->gate = 0;
    v->stage = 3;
    v->sus = 0;
}

/* one block of SA_CTL frames into out (saadet's track_render for FM6) */
static void sa_block(track_t *t, int32_t *out)
{
    uint32_t i, nr = 0, live = 0;
    for (i = 0; i < NVOICE; i++)
        live |= t->v[i].active;
    memset(out, 0, CTL * sizeof *out);
    audio_batch_active = sa_mp.cores > 1u;
    sa_njobs = 0;
    if (t == T)
        sa_vib_block();
    fm6_block(t);                        /* the patch, the controllers, the LFO, the voices rung out (Dexed's) */
    if (!live) {
        if (sa_njobs)
            sa_batch_run();
        fm6_post(t, out, CTL, 0);        /* (the DC filter starts afresh) */
        return;
    }
    for (i = 0; i < NVOICE; i++) {
        voice_t *v = &t->v[i];
        vmod_t m;
        int32_t env = 32767;
        if (!v->active)
            continue;
        if (v->stage == 4u || fm6_done(t, v)) {   /* given up (FM6's panic), or FM6's envelopes are over: this */
            v->active = v->gate = v->sus = 0;     /* block fades it to 0, and it is free */
            v->stage = 0;
            env = 0;
        }
        m.amp0 = v->env_out;
        m.amp1 = env;
        v->env_out = env;
        m.cutoff = 0;
        m.shape = 64 << 8;
        {
            int32_t *b = &sa_bent[t - trk][i], d = sa_tune[v->note % 12u] - *b;
            if (d)                           /* an eighth of the way a block (0.7 ms), the last 2 cents at once */
                *b += d > 32768 || d < -32768 ? d / 8 : d;
            m.plog = *b + (t == T ? sa_vib_now + sa_bend_more : 0);
        }
        fm6_render(t, v, out, CTL, &m);   /* (batch: queued) */
        nr++;
    }
    if (sa_njobs)
        sa_batch_run();
    fm6_post(t, out, CTL, nr);
}

/* ------------------------------------------------------------------ the API --- */
void sa_synth_init(void)
{
    fm6_tables_init();
    memset(trk, 0, sizeof trk);
    memset(sa_part, 0, sizeof sa_part);
    memset(fm6_eff, 0, sizeof fm6_eff);
    memset(&sa, 0, sizeof sa);
    memset(&sa_mn, 0, sizeof sa_mn);
    sa_lim = SA_TOTAL;
    fm6_init();                          /* Dexed's function settings; the INIT VOICE */
    {
        uint32_t p;
        for (p = 0; p < NTRK; p++) {
            trk[p].p[P_VOICE] = V_POLY;
            sa.level[p] = 1.0f;
        }
    }
}

void sa_synth_load_vced(const uint8_t *v) { fm6_put_patch(0, v, 1); }
void sa_synth_edit_vced(const uint8_t *v) { fm6_put_patch(0, v, 0); }

void sa_synth_vced_of_vmem(const uint8_t *b, uint8_t *v)
{
    uint8_t s[FP_SIZE + 1u];
    fm6_unpack(b, s);
    memcpy(v, s, FP_SIZE);
}

void sa_synth_load_vmem(const uint8_t *b)
{
    uint8_t s[FP_SIZE + 1u];
    fm6_unpack(b, s);
    fm6_put_patch(0, s, 1);
}

const uint8_t *sa_synth_init_vmem(void) { return FM6_INIT; }
void sa_synth_voice(uint8_t *v) { memcpy(v, fm6_patch[0], FP_SIZE); }
void sa_synth_function(uint32_t fn, int32_t value) { fm6_fn_set(0, fn, value); }

static void sa_mn_drop(uint32_t note)
{
    uint32_t i, k = 0;
    for (i = 0; i < sa_mn.n; i++)
        if (sa_mn.note[i] != note) {
            sa_mn.note[k] = sa_mn.note[i];
            sa_mn.vel[k++] = sa_mn.vel[i];
        }
    sa_mn.n = (uint8_t)k;
}

void sa_synth_mono(uint32_t on)          /* (the render's context, as the notes) */
{
    on = on != 0u;
    if (on == sa_mn.on)
        return;
    sa_synth_all_notes_off();
    sa_mn.n = 0;
    sa_mn.on = (uint8_t)on;
    T->p[P_VOICE] = on ? V_MONO : V_POLY;
}

void sa_synth_part_note_on(uint32_t p, uint32_t note, uint32_t vel)
{
    track_t *t = &trk[p %= NTRK];
    if (!vel) {
        sa_synth_part_note_off(p, note);
        return;
    }
    if (note > 127u)
        return;
    if (!p && sa_mn.on) {
        voice_t *v = &T->v[0];
        sa_mn_drop(note);
        if (sa_mn.n == sizeof sa_mn.note) {
            sa_mn_drop(sa_mn.note[0]);   /* (full: the oldest key goes) */
        }
        sa_mn.note[sa_mn.n] = (uint8_t)note;
        sa_mn.vel[sa_mn.n++] = (uint8_t)(vel > 127u ? 127u : vel);
        if (v->gate) {                   /* a key over a held one: the pitch moves, the envelopes go on */
            v->note = (uint8_t)note;
            fm6_legato(T, v);
        } else {
            sa_room(p, note);
            sa_start(t, v, note, vel > 127u ? 127u : vel);
        }
        return;
    }
    sa_room(p, note);
    sa_start(t, sa_alloc(t, note), note, vel > 127u ? 127u : vel);
}
void sa_synth_note_on(uint32_t note, uint32_t vel) { sa_synth_part_note_on(0, note, vel); }

void sa_synth_part_note_off(uint32_t p, uint32_t note)
{
    track_t *t = &trk[p %= NTRK];
    uint32_t i;
    if (!p && sa_mn.on) {
        voice_t *v = &T->v[0];
        sa_mn_drop(note);
        if (!v->gate || v->note != note)
            return;
        if (sa_mn.n) {                   /* back to the key still held */
            v->note = sa_mn.note[sa_mn.n - 1u];
            fm6_legato(T, v);
        } else if (sa.pedal) {
            v->sus = 1;
        } else {
            sa_release(v);
        }
        return;
    }
    for (i = 0; i < SA_CAP[p]; i++) {
        voice_t *v = &t->v[i];
        if (v->gate && v->note == note) {
            if (!p && sa.pedal)
                v->sus = 1;              /* held by the pedal */
            else
                sa_release(v);
        }
    }
}
void sa_synth_note_off(uint32_t note) { sa_synth_part_note_off(0, note); }

void sa_synth_part_all_notes_off(uint32_t p)
{
    uint32_t i;
    if (!(p %= NTRK)) {
        sa_synth_all_notes_off();
        return;
    }
    for (i = 0; i < SA_CAP[p]; i++)
        if (trk[p].v[i].gate)
            sa_release(&trk[p].v[i]);
}

void sa_synth_part_load_vced(uint32_t p, const uint8_t *v) { fm6_put_patch(p % NTRK, v, 1); }
void sa_synth_part_level(uint32_t p, uint32_t level)
{
    if (p % NTRK)
        sa.level[p % NTRK] = (float)(level > 127u ? 127u : level) * 0.01f;
}
uint32_t sa_synth_part_voices(uint32_t p)
{
    uint32_t i, n = 0;
    for (i = 0; i < SA_CAP[p % NTRK]; i++)
        n += trk[p % NTRK].v[i].active;
    return n;
}

static void sa_pedal(int down)
{
    uint32_t i;
    sa.pedal = (uint8_t)down;
    if (!down)
        for (i = 0; i < NVOICE; i++)
            if (T->v[i].gate && T->v[i].sus)
                sa_release(&T->v[i]);
}

void sa_synth_tune(uint32_t key, int32_t tenths)   /* a tenth of a cent is 2^24 / 12000 = 1398.1 */
{
    tenths = clamp(tenths, -8191, 8191);
    sa_tune[key % 12u] = tenths * 1398 + tenths / 10;
}
int32_t sa_synth_bent(uint32_t part, uint32_t note)
{
    const track_t *t = &trk[part % NTRK];
    uint32_t i;
    for (i = 0; i < NVOICE; i++)
        if (t->v[i].active && t->v[i].note == note)
            return sa_bent[part % NTRK][i];
    return 0;
}

/* Pitch bend past the engine's twelve semitones: the engine has the range up to twelve (its own function), and what
 * is over is added here to part 0's pitch with the keys' tuning (Q24 octaves, as the engine's own bend: all the
 * way at twelve semitones is 8191 * 2048). */
static uint8_t sa_bend_up = 2, sa_bend_dn = 2;
static void sa_bend_set(void)
{
    const int32_t raw = T->bend_raw, r = raw > 0 ? sa_bend_up : sa_bend_dn;
    sa_bend_more = r > 12 ? (int32_t)((int64_t)raw * 2048 * (r - 12) / 12) : 0;
}
void sa_synth_bend_range(uint32_t up, uint32_t down)
{
    sa_bend_up = (uint8_t)(up > 24u ? 24u : up);
    sa_bend_dn = (uint8_t)(down > 24u ? 24u : down);
    fm6_fn_set(0, FN_PBUP, sa_bend_up > 12u ? 12 : sa_bend_up);
    fm6_fn_set(0, FN_PBDN, sa_bend_dn > 12u ? 12 : sa_bend_dn);
    sa_bend_set();
}
void sa_synth_bend(int32_t bend)
{
    T->bend_raw = clamp(bend, -8192, 8191);
    sa_bend_set();
}
void sa_synth_vibrato(uint32_t depth, uint32_t tenths_hz)
{
    sa_vib_want = (int32_t)(depth > 127u ? 127u : depth) << 8;
    sa_vib_inc = (uint32_t)clamp((int32_t)tenths_hz, 10, 150) * 311653u;   /* 0.1 Hz: 2^32 * SA_CTL / SA_FS / 10 */
}
int32_t sa_synth_vibrato_now(void) { return sa_vib_now; }
void sa_synth_aftertouch(uint32_t value) { T->at = (uint8_t)(value & 127u); }

void sa_synth_cc(uint32_t cc, uint32_t value)
{
    value &= 127u;
    switch (cc) {
    case 1: T->mw = (uint8_t)value; break;
    case 2: T->breath = (uint8_t)value; break;
    case 4: T->foot = (uint8_t)value; break;
    case 5: fm6_fn_set(0, FN_PTIME, (int32_t)value); break;   /* portamento time (saadet's mod.c) */
    case 64: sa_pedal(value >= 64u); break;
    case 65: T->porta = (uint8_t)(value >= 64u); break;
    case 120: sa_synth_all_sound_off(); break;
    case 121:                                                 /* reset: the wheel, the controllers, bend, pedal */
        T->mw = T->breath = T->foot = T->at = T->porta = 0;
        T->bend_raw = 0;
        sa_bend_set();
        sa_pedal(0);
        break;
    case 123: sa_synth_all_notes_off(); break;
    default: break;
    }
}

void sa_synth_all_notes_off(void)
{
    uint32_t i;
    sa.pedal = 0;
    sa_mn.n = 0;
    for (i = 0; i < NVOICE; i++)
        if (T->v[i].gate)
            sa_release(&T->v[i]);
}

void sa_synth_all_sound_off(void)
{
    uint32_t i;
    sa.pedal = 0;
    sa_mn.n = 0;
    for (i = 0; i < NTRK * NVOICE; i++) {
        voice_t *v = &trk[i / NVOICE].v[i % NVOICE];
        if (v->active) {
            v->gate = v->sus = 0;
            v->stage = 4;                /* the next block fades it out */
        }
    }
}

/* a block of every part: part 0 as it is, the others at their levels over it. A part other than 0 with nothing
 * sounding is left out once it has run a block silent with the voice it has (its LFO then stands still) */
static void (*sa_lead_fx)(int32_t *b, uint32_t n);
void sa_synth_lead_fx(void (*fx)(int32_t *b, uint32_t n)) { sa_lead_fx = fx; }

static void sa_blocks(int32_t *out)
{
    int32_t b[CTL];
    uint32_t p, i;
    sa_block(&trk[0], out);
    if (sa_lead_fx)
        sa_lead_fx(out, CTL);            /* (the app's: the player's filter) */
    for (p = 1; p < NTRK; p++) {
        track_t *t = &trk[p];
        uint32_t live = 0;
        float g = sa.level[p];
        for (i = 0; i < SA_CAP[p]; i++)
            live |= t->v[i].active;
        if (!live && sa.rest[p] && sa.seen[p] == fm6_pgen[p])
            continue;
        sa.seen[p] = fm6_pgen[p];
        sa.rest[p] = (uint8_t)!live;
        sa_block(t, b);
        for (i = 0; i < (uint32_t)CTL; i++)
            out[i] += (int32_t)((float)b[i] * g);   /* (a float multiply: no 64-bit one beside the loads) */
    }
}

void sa_synth_render_mono(int32_t *out, uint32_t n)
{
    uint32_t k;
    for (k = 0; k + CTL <= n; k += CTL)
        sa_blocks(out + k);
    for (; k < n; k++)
        out[k] = 0;                      /* (n not a multiple of SA_CTL: the rest silent) */
}

void sa_synth_render(int32_t *lr, uint32_t n, uint32_t gain_q12)
{
    int32_t b[CTL];
    uint32_t k, i;
    float g = (float)gain_q12 * (1.0f / 4096.0f);   /* (a float multiply: no 64-bit one beside the loads) */
    for (k = 0; k < n; k += CTL) {
        uint32_t m = n - k < (uint32_t)CTL ? n - k : (uint32_t)CTL;
        if (m < (uint32_t)CTL)
            memset(b, 0, sizeof b);
        else
            sa_blocks(b);
        for (i = 0; i < m; i++) {
            float f = (float)b[i] * g;
            int32_t y = f > 8388607.0f ? 8388607 : f < -8388607.0f ? -8388607 : (int32_t)f;
            lr[2u * (k + i)] = lr[2u * (k + i) + 1u] = y;
        }
    }
}

void sa_synth_cores(uint32_t n) { sa_mp.cores = (uint8_t)(n > 1u ? 2u : 1u); }

void sa_synth_worker(int (*run)(void (*fn)(uint32_t), uint32_t arg), int (*wait)(void))
{
    sa_mp.run = run;
    sa_mp.wait = run ? wait : 0;
}

void sa_synth_worker_stats(uint32_t *handed, uint32_t *kept, uint32_t *dropped)
{
    *handed = sa_mp.handed;
    *kept = sa_mp.kept;
    *dropped = sa_mp.dropped;
}

uint32_t sa_synth_voices(void)
{
    uint32_t p, n = 0;
    for (p = 0; p < NTRK; p++)
        n += sa_synth_part_voices(p);
    return n;
}

/* saadet's built-in voices */
uint32_t sa_synth_rom_count(void) { return (uint32_t)SA_NROM; }

void sa_synth_rom_name(uint32_t k, char *name)   /* 11 bytes: ten characters, trailing spaces cut */
{
    uint32_t i, n = 0;
    for (i = 0; i < 10u; i++) {
        char c = FM6_ROM[k % SA_NROM].name[i];
        name[i] = c ? c : ' ';
        if (name[i] != ' ')
            n = i + 1u;
    }
    name[n] = 0;
}

void sa_synth_part_load_rom(uint32_t p, uint32_t k)
{
    uint8_t v[FP_SIZE + 1u];
    fm6_rom_patch(&FM6_ROM[k % SA_NROM], v);
    fm6_put_patch(p % NTRK, v, 1);
}
void sa_synth_load_rom(uint32_t k) { sa_synth_part_load_rom(0, k); }

/* saadet's macros over the loaded voice (eng_fm6.c fm6_eff_build; 0: the voice as it is): 1 feedback, 2 brightness
 * (the modulators' level, -64..63), 3 the modulators' ratio, 4 their envelopes' rates, 5 their velocity, 6 the
 * carriers' detune apart (0..127) */
void sa_synth_macro(uint32_t i, int32_t value)
{
    if (i >= 1u && i < 7u)
        T->p[P_E0 + i] = (int16_t)value;
}

uint32_t sa_synth_carriers(uint32_t alg) { return fm6_carriers(alg & 31u); }   /* bit k: the voice's k-th operator block */

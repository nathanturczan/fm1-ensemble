/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 RemoteFM1 contributors */
/* Changed for the ensemble firmware, 2026: sa_synth_vibrato; sa_synth_rom_count, sa_synth_rom_name, sa_synth_load_rom,
 * sa_synth_macro, sa_synth_carriers, sa_synth_mono; SA_PARTS parts (the sa_synth_part_* calls); sa_synth_lead_fx. */
/* The standalone instrument's DX7: saadet's FM6 (firmware/third_party/saadet-fm6) behind a small API. sa_synth.c is
 * its own unit (fm1.toml o2: -O2); everything else calls these.
 *
 * One part, SA_POLY voices (POLY: a new note takes a free voice round-robin, else the oldest released one, else the
 * oldest held one but the lowest; the same note again retriggers its voice), on FM6's own envelopes. Audio is
 * rendered in blocks of SA_CTL (32) frames; FM6's controls (envelopes, LFO, pitch) run every other block, at MSFA's
 * 64 samples.
 *
 * Context: the note, controller and render calls touch the voices: call them from one context (the render's), or
 * with the render locked out. sa_synth_load_* and sa_synth_edit_vced only publish the voice (FM6's own generation
 * counters): the render takes it at its next block, so the main loop may call them while the render runs. */
#pragma once
#include <stdint.h>
#if __has_include("sa_config.h")
#include "sa_config.h"                   /* the build's options (firmware/tools/gen_sa_config.py: build/gen) */
#endif

#ifndef SA_POLY
#define SA_POLY 12                       /* voices (sa_config.h: 16 in the bench build) */
#endif
#define SA_PARTS 3u                      /* parts: each a voice (a sound) of its own. The calls without a part are part 0's */
/* the player's; the accompaniment's bass and chords (its drums are not FM: app/drums.c) */
enum { SA_LEAD, SA_BASS, SA_CHORDS };
#define SA_PART_VOICES {SA_POLY, 1, 4}   /* the most notes a part sounds at once */
#define SA_TOTAL SA_POLY                 /* .. and all the parts together at most: past the limit in force
                                          * (sa_synth_limit) a voice is given up (sa_synth.c) */
#define SA_TOTAL_MIN 6u                  /* the least that limit goes down to */
#define SA_CTL 32u                       /* frames a block */
#define SA_FS 44100u
#define SA_VCED_LEN 155u                 /* a DX7 voice, unpacked (VCED: OP6 first, 21 bytes each, then the voice) */
#define SA_VMEM_LEN 128u                 /* a DX7 voice, packed (VMEM: one of a 32-voice bank's records) */

/* the DX7's function settings (saadet fm6_core.c FN_*; Dexed's defaults at sa_synth_init): bend range up and down
 * (0..24 semitones), bend step (0 smooth, else 12 / step semitones), portamento mode (1: always; else while CC 65 is
 * down), its time (0..127, CC 5), glissando, then range (0..99) and target (bit 0 pitch, 1 amplitude, 2 EG bias) of
 * the wheel, the foot, breath and aftertouch, velocity scaled to the DX7's range (0 / 1) */
enum { SA_FN_PBUP, SA_FN_PBDN, SA_FN_PBSTEP, SA_FN_PMODE, SA_FN_PTIME, SA_FN_GLISS, SA_FN_MWR, SA_FN_MWA, SA_FN_FCR,
       SA_FN_FCA, SA_FN_BCR, SA_FN_BCA, SA_FN_ATR, SA_FN_ATA, SA_FN_VNORM, SA_NFN };

void sa_synth_init(void);                              /* the tables, the voices silent, the INIT voice, Dexed's
                                                        * function settings */
void sa_synth_load_vced(const uint8_t *v);             /* a new voice (155 bytes): the notes stop, as on a DX7
                                                        * program change */
void sa_synth_load_vmem(const uint8_t *b);             /* the same from a packed record (128 bytes) */
void sa_synth_edit_vced(const uint8_t *v);             /* an edit of the voice: the sounding notes follow it */
void sa_synth_voice(uint8_t *v);                       /* the voice now (155 bytes, sanitized) */
void sa_synth_vced_of_vmem(const uint8_t *b, uint8_t *v);   /* unpack a record (VMEM 128 -> VCED 155) */
const uint8_t *sa_synth_init_vmem(void);               /* the DX7's INIT VOICE, packed (128 bytes) */
uint32_t sa_synth_rom_count(void);                     /* saadet's own built-in voices (eng_fm6_rom.h) */
void sa_synth_rom_name(uint32_t k, char *name);        /* 11 bytes */
void sa_synth_load_rom(uint32_t k);                    /* as sa_synth_load_vced */
void sa_synth_mono(uint32_t on);                       /* 1: one voice, last key, legato; with the notes' context */
void sa_synth_macro(uint32_t i, int32_t value);        /* saadet's macros 1..6 over the loaded voice (sa_synth.c) */
uint32_t sa_synth_carriers(uint32_t alg);              /* bit k: block k of the 155-byte voice is a carrier */
void sa_synth_function(uint32_t fn, int32_t value);    /* SA_FN_*, clamped to its range */

void sa_synth_note_on(uint32_t note, uint32_t vel);    /* vel 0: a note off */
void sa_synth_note_off(uint32_t note);
void sa_synth_tune(uint32_t key, int32_t tenths);      /* key 0..11 (C = 0) bent by tenths of a cent, in every octave and
                                                        * part; a sounding note moves there in a few blocks */
int32_t sa_synth_bent(uint32_t part, uint32_t note);   /* what a sounding note is bent by now, Q24 octaves (0: none) */
void sa_synth_bend(int32_t bend);                      /* -8192..8191 (the 14-bit value - 8192): part 0's, by the
                                                        * range of SA_FN_PBUP / PBDN, added to a key's tuning */
void sa_synth_bend_range(uint32_t up, uint32_t down);   /* .. and that range, in semitones each way, 0..24 (in place
                                                        * of SA_FN_PBUP / PBDN, which stop at twelve) */
void sa_synth_vibrato(uint32_t depth, uint32_t tenths_hz);   /* part 0's pitch up and down by a sine: depth 0..127
                                                        * (127: 50 cents either way; it comes in and goes out over
                                                        * some blocks), at tenths of a hertz (10..150). With the render */
int32_t sa_synth_vibrato_now(void);                    /* what it adds in this block, Q24 octaves */
void sa_synth_cc(uint32_t cc, uint32_t value);         /* 1 wheel, 2 breath, 4 foot, 5 portamento time,
                                                        * 64 sustain, 65 portamento, 120 all sound off,
                                                        * 121 reset controllers, 123 all notes off */
void sa_synth_aftertouch(uint32_t value);              /* channel pressure 0..127 */
void sa_synth_all_notes_off(void);                     /* every key released (the voices ring out), pedal up */
void sa_synth_all_sound_off(void);                     /* silent now: every voice of every part fades out in one block */

/* the other parts (0 is the one above: these with part 0 are those calls, but MONO, which is part 0's alone).
 * Context as above: notes with the render, loads from the main loop */
void sa_synth_part_note_on(uint32_t part, uint32_t note, uint32_t vel);
void sa_synth_part_note_off(uint32_t part, uint32_t note);
void sa_synth_part_all_notes_off(uint32_t part);
void sa_synth_part_load_rom(uint32_t part, uint32_t k);
void sa_synth_part_load_vced(uint32_t part, const uint8_t *v);
void sa_synth_part_level(uint32_t part, uint32_t level);   /* 100: as rendered (the default); 0..127. Part 0 has none */
uint32_t sa_synth_part_voices(uint32_t part);          /* its voices sounding */
void sa_synth_lead_fx(void (*fx)(int32_t *b, uint32_t n));   /* part 0's block (SA_CTL frames, as
                                                        * sa_synth_render_mono's) through fx before the other parts
                                                        * join it, with the render; 0: none */

void sa_synth_render_mono(int32_t *out, uint32_t n);   /* n frames (a multiple of SA_CTL), 24-bit scale (Q23):
                                                        * FM6's sum after its DC filter, before any gain */
void sa_synth_render(int32_t *lr, uint32_t n, uint32_t gain_q12);   /* fm1-base's app_render: n stereo frames,
                                                        * interleaved, 24-bit, x gain / 4096, clipped */
uint32_t sa_synth_voices(void);                        /* voices sounding (held or ringing out), every part's */
/* the voices all the parts may sound together: SA_TOTAL_MIN..SA_TOTAL (SA_TOTAL at sa_synth_init). Lowered, the
 * voices over it are given up at once (each fades out in a block), by the order a new note would take them in.
 * sa_synth_shed is one fewer than are sounding now: for a render that runs out of time. Both return the limit in
 * force. With the render */
uint32_t sa_synth_limit(uint32_t n);
uint32_t sa_synth_shed(void);

/* two cores: sa_synth_cores(2) renders FM6's voices as saadet's batch (each voice a job: its controls and operators,
 * into a buffer of its own), about half of them handed to the worker, which runs fn(arg) elsewhere (fm1-base's
 * plat_cpu2_run: 1 = taken, 0 = do it yourself) while the render does the rest, then waits for it (plat_cpu2_wait:
 * 0 = done, -1 = dropped: done here). The same samples either way (tests/fm6_parity.sh). sa_synth_cores(1), the
 * default: every voice at once, on the render's core. The worker's counts: blocks it took, did not take, dropped */
void sa_synth_cores(uint32_t n);
void sa_synth_worker(int (*run)(void (*fn)(uint32_t), uint32_t arg), int (*wait)(void));
void sa_synth_worker_stats(uint32_t *handed, uint32_t *kept, uint32_t *dropped);

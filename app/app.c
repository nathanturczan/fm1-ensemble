/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 fm1-ensemble contributors */
/* Ensemble follower for the M-VAVE FM-1, on fm1-base.
 *
 * The FM-1 follows a host's harmonic state (scale, chord, tempo) and maps its 27 keys onto it, so every key is a
 * note of the current harmony. The state arrives as MIDI on any input (USB, Bluetooth, the TRS jack): see
 * docs/PROTOCOL.md. Part of the unity build (device/unity.c, host/plat_host.c): gfx.c and announce.c are in scope. */
#include "fastmath.h"
#include "sa/sa_synth.h"
#include "accomp/accomp.h"
#include "clock.h"
#include "drums.h"
#include "filter.h"
/* The analogue measuring build (issue #36; ./build.sh --analog, which makes an_on.h for the time of the build): the
 * player's own notes are the analogue engine's twelve voices (an.h) in place of the FM engine's, through the same
 * filter and effects, so the FM-1's CPU reading with them can be taken. The accompaniment stays FM. Not in it: the
 * bend, the vibrato, MONO, and glide. The sound's number chooses what a voice is: an even number all four waves, an
 * odd one the sawtooth and the pulse alone. The plain build has none of this. */
#if __has_include("an_on.h")
#include "an.h"
#define EN_ANALOG 1
#else
#define EN_ANALOG 0
#endif
#include "fx.h"
#include "names.h"

/* ------------------------------------------------------- harmonic state --- */
/* Control changes on MIDI channel 16 (docs/PROTOCOL.md): eight values, then a commit carrying their checksum.
 * Pitch-class sets are 12-bit masks, bit 0 = C. */
#define HS_STATUS 0xBFu
#define HS_CC_FIRST 102u                 /* 102..109: the eight values; 110: commit */
#define HS_CC_NAME 111u                  /* a character of the chord's name, in order (optional) */
#define HS_NAME_MAX 20u
#define HS_CC_ROOM 112u                  /* a character of the ensemble's name, in order (optional) */
#define HS_CC_COMMIT 110u
/* keys bent out of twelve-tone tuning, and the scale's own name (docs/PROTOCOL.md "Bent keys"): sent before the
 * eight values, with a check of their own, so a firmware that does not know them still takes the state */
#define HS_CC_TUNE 20u                   /* 20..43: key k's tuning, 8192 + tenths of a cent: CC 20+2k high, 21+2k low */
#define HS_CC_SNAME 44u                  /* a character of the scale's name, in order */
#define HS_CC_EXT 45u                    /* XOR of every one of those values */
#define HS_HALF_FLAT NM_QT_FLAT                 /* a quarter tone flat and sharp as a name writes them in ASCII */
#define HS_HALF_SHARP NM_QT_SHARP
/* the ensembles a host can follow, so the player picks one on the FM-1 (docs/PROTOCOL.md "Choosing an ensemble") */
#define HS_CC_PICK 113u                  /* to the host: 0 = send the list; n = follow its entry n */
#define HS_CC_LIST 114u                  /* from the host: a list begins, of this many names */
#define HS_CC_LIST_CH 115u               /* a character of a name */
#define HS_CC_LIST_NAME 116u             /* the name ends; 1: the ensemble followed now */
#define HS_CC_LIST_END 117u              /* XOR of every value since the list began */
#define RL_MAX 12u
/* the host's beat (docs/PROTOCOL.md "The beat"; issue #5): where the host is in its bar, a few times a bar */
#define HS_CC_BEAT 46u                   /* 46..50: HB_*; 51 the commit */
#define HS_CC_BEAT_END 51u
#define HB_SALT 0x2Au
enum { HB_NUM, HB_DEN, HB_PLAY, HB_BEAT, HB_FRAC, HB_N };
/* what comes next (docs/PROTOCOL.md "What comes next"; issue #31): the harmony the host is about to move to */
#define HS_CC_NEXT 52u                   /* 52..57: scale low, high, root, chord low, high, root; 58 the commit */
#define HS_CC_NEXT_END 58u
#define NX_SALT 0x15u
#define NX_N 6u
/* presence (issue #8; docs/PROTOCOL.md "Who is there"): to the host that feeds it, the FM-1 says it is there */
#define HS_CC_HERE 61u                   /* 61..63: its four hex digits (plat_dev_id), 2 + 7 + 7 bits; 64: HERE_*;
                                          * 65: the XOR of the four, XOR HERE_SALT */
#define HERE_SALT 0x4Du
#define HERE_PLAY 1u                     /* the accompaniment runs */
#define HERE_ARP 2u                      /* the arp is on */
#define HERE_NO_ID 0x40u                 /* it has no ID to give (the digits are 0) */
#define HOST_LOST_MS 15000u              /* a host not heard for this long is gone */
#define HERE_MS 5000u                    /* said this often at most, while states arrive */
#define HS_CC_VOICE 59u                  /* a note of the chord's voicing as the host holds it (a MIDI note), repeated,
                                          * before the state's commit; 60: their check (docs/PROTOCOL.md) */
#define HS_CC_VOICE_END 60u
#define VC_SALT 0x33u
#define VC_MAX 10u
static uint8_t hb_rx[HB_N], hb_have, nx_rx[NX_N], nx_have;
static void hb_commit(uint32_t v);
static void nx_commit(uint32_t v);
#define TO_WIFI 0x40u                    /* hs_from: the state came over Wi-Fi (beside plat.h's TO_USB and TO_BLE) */
static uint32_t hb_late;                 /* how late the beat message being read arrived, in units of 1024 us */
enum { HS_SCALE_LO, HS_SCALE_HI, HS_SCALE_ROOT, HS_CHORD_LO, HS_CHORD_HI, HS_CHORD_ROOT, HS_BPM_HI, HS_BPM_LO, HS_N };

static volatile uint16_t hs_scale = 0xAB5u;   /* C diatonic until a host says otherwise */
static volatile uint16_t hs_chord;            /* 0: no chord */
static volatile uint8_t hs_sroot, hs_croot;
static volatile uint16_t hs_bpm10 = 1200u;    /* tenths of a beat a minute */
static volatile uint32_t hs_seq, hs_bad;      /* states that changed something; commits refused */
static volatile uint32_t hs_alive;            /* every good state, changed or not: the host is there */
static uint8_t hs_rx[HS_N], hs_have;
static uint8_t hs_tune_rx[24], hs_ext_sum, hs_ext_seen, hs_ext_ok;
static uint32_t hs_tune_have;
static char hs_sname_rx[HS_NAME_MAX + 1u];
static uint32_t hs_sname_n;
static volatile int16_t hs_tune[12];               /* each key's tuning in tenths of a cent (0: as the key is) */
static volatile uint8_t hs_tune_seq;               /* .. as sent again */
static volatile uint8_t hs_bent;                   /* some key is bent */
static volatile char hs_sname[HS_NAME_MAX + 1u];   /* the scale's name as the host writes it; empty: none sent */
static char hs_name_rx[HS_NAME_MAX + 1u];
static uint32_t hs_name_n;
static volatile char hs_cname[HS_NAME_MAX + 1u];   /* the chord's name as the host writes it; empty: none sent */
static char hs_room_rx[HS_NAME_MAX + 1u];
static uint32_t hs_room_n;
static volatile char hs_room[HS_NAME_MAX + 1u];    /* the ensemble's name; empty: none sent */
static uint8_t hs_rx_from;                         /* where the message being read came in (plat_midi_in_from) */
static uint32_t hs_deaf;                           /* harmony messages not listened to (the tests) */
static volatile uint8_t hs_from;                   /* where the last good state came in: TO_USB, TO_BLE's, 0 TRS */
static char rl_rx[RL_MAX][HS_NAME_MAX + 1u];
static uint8_t rl_rx_n, rl_rx_c, rl_rx_count, rl_rx_sum, rl_rx_cur, rl_rx_open;
static volatile char rl_name[RL_MAX][HS_NAME_MAX + 1u];   /* the list as last received whole */
static volatile uint8_t rl_n, rl_cur;              /* how many; the one followed (RL_MAX: none of them) */
static volatile uint32_t rl_seq;                   /* lists received */

/* The root a host names may not be the one the class's shape is written from (a hexatonic or octatonic scale has
 * several, and hosts differ): if the scale is not one of the seven classes on that root, the lowest root it is one on. */
static uint8_t hs_root_fit(uint32_t mask, uint32_t root)
{
    static const uint16_t CLASSES[7] = {0xAB5, 0x6D5, 0x9AD, 0x9B5, 0x6DB, 0x333, 0x555};
    uint32_t r, k, c;
    for (k = 0; k <= 12u; k++) {
        uint32_t rel;
        r = k ? k - 1u : root % 12u;
        rel = ((mask >> r) | (mask << (12u - r))) & 0xFFFu;
        for (c = 0; c < 7u; c++)
            if (CLASSES[c] == rel)
                return (uint8_t)r;
    }
    return (uint8_t)(root % 12u);
}

/* The chord's voicing (issue #3; docs/PROTOCOL.md "The chord's voicing"): the pitches the host holds the chord at,
 * lowest first. Sent before a state's commit with a check of its own, and taken with that state or not at all: a
 * state that comes without one has none. vc_n 0: none. */
static volatile uint8_t vc_note[VC_MAX], vc_n;
static uint8_t vc_rx[VC_MAX], vc_rx_n, vc_rx_state;   /* (state: 0 none sent, 1 checked, 2 refused) */
static uint32_t vc_bad;                  /* voicings refused: a bad check, too many notes, a note outside the chord */

static uint32_t vc_take(uint32_t chord)  /* audio interrupt, at a state's commit: 1 when the voicing changed */
{
    uint8_t v[VC_MAX];
    uint32_t i, j, n = vc_rx_state == 1u ? vc_rx_n : 0u, diff;
    for (i = 0; i < n; i++)
        if (!(chord >> (vc_rx[i] % 12u) & 1u))
            n = 0, vc_bad++;             /* (a note that is not the chord's: none of it is taken) */
    if (vc_rx_state == 2u)
        vc_bad++;
    for (i = 0; i < n; i++) {            /* lowest first */
        uint8_t x = vc_rx[i];
        for (j = i; j > 0 && v[j - 1u] > x; j--)
            v[j] = v[j - 1u];
        v[j] = x;
    }
    diff = n != vc_n;
    for (i = 0; i < n; i++) {
        diff |= vc_note[i] != v[i];
        vc_note[i] = v[i];
    }
    vc_n = (uint8_t)n;
    return diff;
}

static void hs_cc(uint32_t cc, uint32_t v)   /* audio interrupt */
{
    uint32_t i, sum = 0;
    if (cc == HS_CC_VOICE) {
        if (vc_rx_state)                 /* a note after the check: it was not checked, so none of it is taken */
            vc_rx_state = 2;
        else if (vc_rx_n < VC_MAX)
            vc_rx[vc_rx_n++] = (uint8_t)(v & 0x7Fu);
        else
            vc_rx_state = 2;
        return;
    }
    if (cc == HS_CC_VOICE_END) {
        sum = VC_SALT ^ vc_rx_n;
        for (i = 0; i < vc_rx_n; i++)
            sum ^= vc_rx[i];
        vc_rx_state = (uint8_t)(vc_rx_state != 2u && vc_rx_n && sum == v ? 1u : 2u);
        return;
    }
    if (cc >= HS_CC_FIRST && cc < HS_CC_FIRST + HS_N) {
        hs_rx[cc - HS_CC_FIRST] = (uint8_t)v;
        hs_have |= (uint8_t)(1u << (cc - HS_CC_FIRST));
        return;
    }
    if (cc >= HS_CC_TUNE && cc <= HS_CC_SNAME) {
        hs_ext_seen = 1;
        hs_ext_sum ^= (uint8_t)v;
        if (cc == HS_CC_SNAME) {
            if (hs_sname_n < HS_NAME_MAX && v >= 32u)
                hs_sname_rx[hs_sname_n++] = (char)v;
        } else {
            hs_tune_rx[cc - HS_CC_TUNE] = (uint8_t)v;
            hs_tune_have |= 1u << (cc - HS_CC_TUNE);
        }
        return;
    }
    if (cc == HS_CC_EXT) {                   /* all twelve keys or none, and the values as they were sent */
        hs_ext_ok = (uint8_t)(hs_ext_seen && v == (hs_ext_sum & 0x7Fu) && (!hs_tune_have || hs_tune_have == 0xFFFFFFu));
        hs_ext_seen = 2;
        return;
    }
    if (cc >= HS_CC_BEAT && cc < HS_CC_BEAT + HB_N) {
        hb_rx[cc - HS_CC_BEAT] = (uint8_t)v;
        hb_have |= (uint8_t)(1u << (cc - HS_CC_BEAT));
        return;
    }
    if (cc == HS_CC_BEAT_END) {
        hb_commit(v);
        return;
    }
    if (cc >= HS_CC_NEXT && cc < HS_CC_NEXT + NX_N) {
        nx_rx[cc - HS_CC_NEXT] = (uint8_t)v;
        nx_have |= (uint8_t)(1u << (cc - HS_CC_NEXT));
        return;
    }
    if (cc == HS_CC_NEXT_END) {
        nx_commit(v);
        return;
    }
    if (cc == HS_CC_NAME) {
        if (hs_name_n < HS_NAME_MAX && v >= 32u)
            hs_name_rx[hs_name_n++] = (char)v;
        return;
    }
    if (cc == HS_CC_ROOM) {
        if (hs_room_n < HS_NAME_MAX && v >= 32u)
            hs_room_rx[hs_room_n++] = (char)v;
        return;
    }
    if (cc == HS_CC_LIST) {
        rl_rx_n = rl_rx_c = 0;
        rl_rx_count = (uint8_t)v;
        rl_rx_sum = (uint8_t)v;
        rl_rx_cur = RL_MAX;
        rl_rx_open = 1;
        return;
    }
    if (cc == HS_CC_LIST_CH || cc == HS_CC_LIST_NAME) {
        rl_rx_sum ^= (uint8_t)v;
        if (cc == HS_CC_LIST_CH) {
            if (rl_rx_n < RL_MAX && rl_rx_c < HS_NAME_MAX && v >= 32u)
                rl_rx[rl_rx_n][rl_rx_c++] = (char)v;
        } else if (rl_rx_n < RL_MAX) {
            rl_rx[rl_rx_n][rl_rx_c] = 0;
            if (v & 1u)
                rl_rx_cur = rl_rx_n;
            rl_rx_n++;
            rl_rx_c = 0;
        }
        return;
    }
    if (cc == HS_CC_LIST_END) {
        if (rl_rx_open && v == (rl_rx_sum & 0x7Fu) && rl_rx_n == rl_rx_count) {
            uint32_t k;
            for (k = 0; k < rl_rx_n; k++)
                for (i = 0; i <= HS_NAME_MAX; i++)
                    rl_name[k][i] = rl_rx[k][i];
            rl_n = rl_rx_n;
            rl_cur = rl_rx_cur;
            rl_seq++;
        }
        rl_rx_open = 0;
        return;
    }
    if (cc != HS_CC_COMMIT)
        return;
    for (i = 0; i < HS_N; i++)
        sum ^= hs_rx[i];
    for (i = 0; i < hs_name_n; i++)
        sum ^= (uint8_t)hs_name_rx[i];
    for (i = 0; i < hs_room_n; i++)
        sum ^= (uint8_t)hs_room_rx[i];
    if (hs_have == 0xFFu && sum == v && hs_rx[HS_SCALE_HI] < 32u && hs_rx[HS_CHORD_HI] < 32u
        && hs_rx[HS_SCALE_ROOT] < 12u && (!hs_ext_seen || (hs_ext_seen == 2u && hs_ext_ok))) {
        uint32_t bpm = (uint32_t)hs_rx[HS_BPM_HI] << 7 | hs_rx[HS_BPM_LO], diff = 0, bent = 0;
        uint16_t scale = (uint16_t)(hs_rx[HS_SCALE_LO] | hs_rx[HS_SCALE_HI] << 7);
        uint16_t chord = (uint16_t)(hs_rx[HS_CHORD_LO] | hs_rx[HS_CHORD_HI] << 7);
        uint8_t croot = (uint8_t)(hs_rx[HS_CHORD_ROOT] < 12u ? hs_rx[HS_CHORD_ROOT] : 0u);
        hs_name_rx[hs_name_n] = 0;
        hs_room_rx[hs_room_n] = 0;
        hs_sname_rx[hs_sname_n] = 0;
        for (i = 0; i < 12u; i++) {          /* no tuning sent: every key as it is */
            int32_t t = hs_tune_have ? (int32_t)(hs_tune_rx[2u * i] << 7 | hs_tune_rx[2u * i + 1u]) - 8192 : 0;
            diff |= t != hs_tune[i];
            hs_tune[i] = (int16_t)t;
            bent |= t != 0;
        }
        hs_tune_seq++;                   /* (given to the engines by ry_tune, which may have the keys otherwise) */
        hs_bent = (uint8_t)bent;
        for (i = 0; i <= HS_NAME_MAX; i++) {
            diff |= hs_sname[i] != (i <= hs_sname_n ? hs_sname_rx[i] : 0);
            hs_sname[i] = i <= hs_sname_n ? hs_sname_rx[i] : 0;
        }
        diff |= scale != hs_scale || chord != hs_chord || hs_root_fit(scale, hs_rx[HS_SCALE_ROOT]) != hs_sroot || croot != hs_croot;
        diff |= vc_take(chord);
        diff |= bpm && bpm != hs_bpm10;      /* a host repeats its state so a follower knows it is there: only a */
        for (i = 0; i <= HS_NAME_MAX; i++)   /* state that changes something counts as a change */
            diff |= hs_cname[i] != (i <= hs_name_n ? hs_name_rx[i] : 0) || hs_room[i] != (i <= hs_room_n ? hs_room_rx[i] : 0);
        hs_scale = scale;
        hs_chord = chord;
        hs_sroot = hs_root_fit(scale, hs_rx[HS_SCALE_ROOT]);
        hs_croot = croot;
        if (bpm)                             /* 0: the tempo stays as it is */
            hs_bpm10 = (uint16_t)bpm;
        for (i = 0; i <= HS_NAME_MAX; i++) {
            hs_cname[i] = i <= hs_name_n ? hs_name_rx[i] : 0;
            hs_room[i] = i <= hs_room_n ? hs_room_rx[i] : 0;
        }
        if (diff || !hs_alive || hs_from != hs_rx_from)
            hs_seq++;
        hs_from = hs_rx_from;
        hs_alive++;
    } else {
        hs_bad++;
    }
    hs_have = 0;
    hs_name_n = 0;
    hs_room_n = 0;
    hs_sname_n = 0;
    hs_tune_have = 0;
    hs_ext_sum = hs_ext_seen = hs_ext_ok = 0;
    vc_rx_n = vc_rx_state = 0;
}

/* the 7 scale classes of the 57-scale network, as masks relative to the root (Ensemble Jammer's
 * pressing_scale_dict.json) */
static const struct { uint16_t mask; const char *name; } SCALE_CLASS[] = {
    {0xAB5u, "DIATONIC"}, {0x6D5u, "ACOUSTIC"}, {0x9ADu, "HARM MINOR"}, {0x9B5u, "HARM MAJOR"},
    {0x6DBu, "OCTATONIC"}, {0x333u, "HEXATONIC"}, {0x555u, "WHOLE TONE"},
};
/* Scale Navigator's spelling: flats for the black keys but F sharp */
static const char *const PC_NAME[12] = {"C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};

static const char *scale_class_name(uint32_t mask, uint32_t root)
{
    uint32_t i, rel = ((mask >> root) | (mask << (12u - root))) & 0xFFFu;
    for (i = 0; i < sizeof SCALE_CLASS / sizeof SCALE_CLASS[0]; i++)
        if (SCALE_CLASS[i].mask == rel)
            return SCALE_CLASS[i].name;
    return "CUSTOM";
}

static void text_cat(char *d, const char *s);
static void int_text(int32_t v, char *b);

/* ------------------------------------------------------------- settings --- */
/* Tonalign's three choices: where the notes come from, what is done with a note, and whether held notes move */
enum { SRC_SCALE, SRC_CHORD, SRC_N };
enum { FIX_CORRECTIVE, FIX_FILTER, FIX_STACK, FIX_DEGREES, FIX_THIRDS, FIX_VOICING, FIX_BLOCK, FIX_RHY, FIX_N };
/* Two of the modes have options (set.fix_opt), each on a control that has nothing else to do in that mode:
 *   STACK       WHITE KEYS ONLY: OCT- or OCT+ held, K2 (every other control at home has its own work there);
 *   RHYTHMICON  the pulses N A BAR or EVERY N UNITS: K3, which is the accompaniment's level elsewhere (a pulse takes the harmony
 *               of its moment, so there is nothing for INTERRUPT to choose); and the notes the root's HARMONICS:
 *               K1's third place there, after SCALE and CHORD.
 * Builds up to d168072 had these as modes of their own in K2's list, twelve in all: fix_old() is that numbering,
 * which the settings kept then are read by (settings_load) and the tests still name the modes by. */
enum { FO_WHITE = 1, FO_UNITS = 2, FO_HARM = 4 };
#define FIX_WHITE() (set.fix == FIX_STACK && (set.fix_opt & FO_WHITE))
#define RY_MODE() (set.fix == FIX_RHY)   /* (issue #56; below, at ry_block): a held key pulses by itself */
#define RY_HARM() (set.fix == FIX_RHY && (set.fix_opt & FO_HARM))
#define RY_UNITS() (set.fix == FIX_RHY && (set.fix_opt & FO_UNITS))
static const char *const SRC_NAME[SRC_N] = {"SCALE", "CHORD"};
static const char *const FIX_NAME[FIX_N] = {"CORRECTIVE", "FILTER", "STACK", "DEGREES", "THIRDS", "VOICING", "BLOCK",
                                            "RHYTHMICON"};

enum { CHF_STAYS, CHF_SCALE, CHF_CHORD, CHF_N };   /* a chant's final: by its sung note, with the scale's root, on the chord's */

#define SET_MAGIC 0x454E5337u            /* "ENS7" */
#define SET_MAGIC_6 0x454E5336u          /* "ENS6": the same without the drums, the parts' sounds counted from 1 */
#define SQ_NPAT 16u
#define SQ_NSTEP 16u
/* what PLAY runs: the accompaniment (as before there was a sequencer), the pattern with it, or the pattern alone */
enum { SQ_OFF, SQ_WITH, SQ_ALONE, SQ_NMODE };
#define ARP_OWN_MAX 16u
#define DP_NPAT 8u
#define DP_NSTEP 16u
typedef struct {
    uint32_t magic;
    int8_t octave;                       /* -2 .. +2 */
    uint8_t source;                      /* SRC_* */
    uint8_t fix;                         /* FIX_* */
    uint8_t interrupt;                   /* held notes are corrected when the harmony changes */
    uint8_t sound;                       /* the built-in voice (sound_load) */
    uint8_t ble_off;
    uint8_t chord_name;                  /* (not used: once K4's choice of the chord as its name or its notes; kept so
                                          * the record's layout stays) */
    uint8_t arp_rate;                    /* ARP_RATE[]: quarters .. thirty-seconds */
    uint8_t arp_oct;                     /* the arp's range, 1..3 octaves */
    uint8_t mono;                        /* one voice, the last key (EDIT with the keys MONO and POLY) */
    uint8_t glide;                       /* 0..99: the pitch slides to a new note (EDIT, PIT) */
    uint8_t acc_style;                   /* the accompaniment's style (SEQ) */
    uint8_t acc_pat;                     /* its chord pattern: 0 the style's own (SEQ's page, K1) */
    uint8_t acc_level;                   /* its level beside the player's, 0..127, 100 as made (PLAY held, K1) */
    uint8_t acc_bass;                    /* its bass line: 0 the style's own (SEQ's page, K2) */
    uint8_t acc_chroma;                  /* how chromatic the bass may be: 0 as the style has it, else ACC_CHROMA_* + 1 (K3) */
    uint8_t acc_bsound, acc_csound;      /* the bass's and the chords' sound, of all the sounds: a style change leaves
                                          * them (PRESET on the accompaniment's page) */
    uint8_t acc_boct;                    /* the bass's octave, 0..3 (PLAY held, K2): ACC_BASS_LO */
    uint8_t acc_move;                    /* a contour bass's steps, or WALK for any line: ACC_MOVE_* (SEQ's page, ALGO) */
    uint8_t acc_dlevel;                  /* the drums' level beside the rest of the accompaniment, 0..125, 100 as made */
    uint8_t acc_ratio;                   /* the polyrhythm: POLY[] (PLAY held, K3); POLY_ONE: none */
    uint8_t acc_ptgt;                    /* .. and what it is over: PT_* (PLAY held, K4) */
    dr_par_t drum[DR_N];                 /* the drums as shaped on their page (ENS6 ends before it) */
    uint8_t acc_meter;                   /* the bar's length (PLAY held, SELECT): 0 the style's own; 2..9 beats; then
                                          * METER_ODD_LO..METER_ODD_HI, a bar with a half beat at its end: 5/8, 7/8,
                                          * .. 17/8 (meter8_of) */
    uint8_t acc_mtgt;                    /* .. and what has it: PT_* (PLAY held, ALGO) */
    uint8_t acc_pfeel;                   /* how a polyrhythm is made: PF_* (PLAY held, PRESET) */
    int8_t transpose;                    /* -12 .. +12 semitones on what the player's part sounds (OCT held, ALGORITHM) */
    uint8_t arp_mode;                    /* the arp's pattern: ARP_* (ARP held, K1) */
    uint8_t acc_change;                  /* when the accompaniment takes a new harmony: 0 on the next step (as it was
                                          * before this was a setting), else CH_* + 1 (the settings' CHANGE ON) */
    uint8_t was_colour;                  /* (the note colours' depth, a setting until v0.7.0: its place is kept) */
    uint8_t arp_gate;                    /* the arp's note, % of its step: 20..100 (ARP held, K4) */
    uint8_t arp_swing;                   /* where a pair of the arp's steps has its second, %: 50..75 (ARP held, SELECT) */
    uint8_t listen;                      /* which input the harmony is taken from: LS_* (the settings' LISTEN TO) */
    uint8_t channel;                     /* the notes' MIDI channel, 1..16, sent on and listened to; 0: sent on 1,
                                          * every channel listened to that is not another part's (MIDI CHANNEL) */
    uint8_t bend_up, bend_dn;            /* pitch bend's range in semitones + 1, up and down: 1..25; 0: 2 semitones
                                          * (BEND UP, BEND DOWN) */
    uint8_t vib_depth;                   /* the played vibrato's depth, 1..127; 0: 64 (LFO held, K3) */
    uint8_t vib_rate;                    /* .. and its speed, tenths of a hertz, 30..90; 0: 5.5 Hz (LFO held, K1) */
    uint8_t pressure;                    /* 1: leaning on a held key is that vibrato (the settings' PRESSURE) */
    uint8_t gliss;                       /* a glissando between two keys: 0 off, else its speed 1..9 (EDIT, PIT, K3) */
    fx_par_t fx;                         /* the effects (FX's page; fx.h) */
    struct {                             /* the step sequencer (SEQ twice: its page; issue #43) */
        uint8_t mode;                    /* what PLAY runs: SQ_* (ALGO there) */
        uint8_t pat;                     /* the pattern, 0..15 (K1) */
        uint8_t rate;                    /* a step's length: ARP_RATE_NAME[], a quarter .. a thirty-second (K3) */
        uint8_t gate;                    /* a step's note, % of the step: 20..100 (K4) */
        uint8_t len[SQ_NPAT];            /* each pattern's length in steps, 1..16 (K2) */
        uint8_t note[SQ_NPAT][SQ_NSTEP]; /* each step: 0 a rest, else the key's note + 1, as the key gave it: it is
                                          * mapped to the harmony when it plays, as a key's is */
    } sq;
    uint8_t follow;                      /* how far the host's beat is followed: 0 its bar (also for what an earlier
                                          * build kept), else FH_* + 1 (the settings' FOLLOW HOST) */
    uint8_t dim;                         /* the screen dims when nothing is touched: 0 never (also for what an earlier
                                          * build kept), else DIM_MIN[] (the settings' DIM SCREEN) */
    uint8_t walk;                        /* how much the walking bass's rhythm is varied: 0 SOME (also for what an
                                          * earlier build kept), else ACC_WALK_* + 1 (the settings' WALK RHYTHM) */
    struct {                             /* drum patterns of the player's own (SEQ three times: their page; #33) */
        uint8_t use;                     /* the accompaniment's drums: 0 the style's own, else pattern 1..DP_NPAT (ALGO) */
        uint8_t pat;                     /* the pattern shown, 0..DP_NPAT - 1 (K1) */
        uint8_t len[DP_NPAT];            /* each pattern's length in steps, 1..16; 0: 16 (K2) */
        uint8_t grid[DP_NPAT];           /* the grid its steps are on: 0 sixteenths, 1 triplets (K3) */
        uint8_t step[DP_NPAT][DR_N][DP_NSTEP / 4];   /* each drum's steps, two bits a step from the low end: 0 none,
                                                      * 1 a hit, 2 an accent */
    } dp;
    struct {                             /* .. the pattern's bass line and chords (the same length and grid) */
        uint8_t use_bass, use_chord;     /* 0: the bass (the chords) chosen on the accompaniment's page; else on */
        uint8_t bass[DP_NPAT][DP_NSTEP]; /* a step: 0 none, else a note 1..DPB_N (DPB_NAME) */
        uint8_t chord[DP_NPAT][DP_NSTEP / 4];   /* two bits a step, as a drum's */
        uint8_t chain_on;                /* PLAY goes through the chain, a bar each */
        uint8_t chain[DP_NSTEP];         /* patterns 1..DP_NPAT; the first 0 ends it */
    } dq;
    uint8_t arp_own[ARP_OWN_MAX];        /* the arp's pattern of the player's own (ARP_OWN): a step 1..8 a place in
                                          * the held notes from the lowest, 9 a rest; the first 0 ends it */
    uint8_t arp_src;                     /* the notes the arp plays: ARPS_* (ARP held, ALGORITHM) */
    uint8_t res_a, res_b, res_c;         /* RESULTANT: its generators (res_gen: 0 is 3, 2, and none) */
    uint8_t res_unit;                    /* .. its unit: RES_U_* + 1 (0: eighths) */
    uint8_t res_form;                    /* .. bit 0 with fractioning, bit 1 begun again at every bar line */
    uint8_t fix_opt;                     /* the modes' options: FO_* */
    uint8_t layout;                      /* 0: kept by a build up to d168072 (K2's modes numbered as fix_old);
                                          * 1: as now */
    struct {                             /* MELODY MAKER: a chant (chants.inc; issue #59). All 0: as at a first start */
        uint8_t mode;                    /* what PLAY runs: SQ_* (ALGO there); not OFF: the sequencer's is */
        uint8_t tune;                    /* the chant, CHANT[] (SELECT) */
        uint8_t start;                   /* scale tones up from its own that its final is put on (K1) */
        uint8_t rate;                    /* a step's length: 0 an eighth, else ARP_RATE_NAME[] + 1 (K2) */
        int8_t oct;                      /* octaves from the middle, -2..2 (K3) */
        uint8_t gate;                    /* a note's last step, %: 0 for 90, else 20..100 (K4) */
        uint8_t follow;                  /* CHF_*: what the final does as the harmony changes (SEL) */
    } ch;
    uint8_t quant;                       /* QUANTIZE (issue #62): 0 the drummers' beats and the chants as they were
                                          * played and as they are sung; 1 every note on the grid's steps */
    uint8_t fills;                       /* FILLS: FL_*, what REC plays */
} settings_t;
enum { FL_STYLE, FL_ANY, FL_WRITTEN, FL_N };   /* a drummer's fill that suits the style; any drummer's; the style's two */
#define DIM_N 4u
static const uint8_t DIM_MIN[DIM_N] = {0, 1, 5, 15};   /* minutes */
#define VIB_RATE_LO 30u
#define VIB_RATE_HI 90u
#define GLISS_MAX 9
#define BEND_MAX 24                      /* (a DX7's most is 12: what is over is added beside the engine's, sa_synth.c) */
#define LFO_TAP_MS 300u                  /* LFO let go sooner is a tap (its page) */
#define LFO_HOLD_MS 150u                 /* .. and held this long, the vibrato begins */
#define PRESS_REST 24u                   /* a key's pressure up to here is a hand at rest: no vibrato */
#define METER_LO 2u
#define METER_HI 9u
#define METER_ODD_LO 10u                 /* 5/8 */
#define METER_ODD_HI 16u                 /* 17/8 */
static uint32_t meter8_of(uint32_t v)    /* a bar length as kept (settings_t.acc_meter), in eighths; 0: the style's own */
{
    return v >= METER_ODD_LO ? 2u * (v - METER_ODD_LO) + 5u : 2u * v;
}
#define TRANSPOSE_MAX 12
enum { ARP_UP, ARP_DOWN, ARP_UPDOWN, ARP_UPDOWN_ENDS, ARP_RANDOM, ARP_PLAYED, ARP_TWICE, ARP_IDX0, ARP_IDX1, ARP_IDX2,
       ARP_OWN, ARP_NMODE };                      /* (new ones go at the end: the number is kept with the settings) */
/* When the accompaniment takes a new harmony (issue #51), soonest first. NOW: in the block of audio it arrives in.
 * 32ND: half a step of the style's grid on (a thirty-second where the steps are sixteenths), or on the step if that
 * comes first. STEP, BEAT, BAR: on the grid's next. The keys and the arp always take it at once. */
enum { CH_NOW, CH_32ND, CH_STEP, CH_BEAT, CH_BAR, CH_N };
#define CH_GUARD 1024u                   /* frames (23 ms): NOW and 32ND strike nothing this near a step either side */
static settings_t set;
static uint32_t walk_mode(void)          /* ACC_WALK_*: SOME until it is set */
{
    return set.walk >= 1u && set.walk <= 3u ? set.walk - 1u : ACC_WALK_SOME;
}
#if FM1B_WIFI_OWN
enum { LS_ANY, LS_USB, LS_BLE, LS_TRS, LS_NONE, LS_WIFI, LS_N };   /* (last: a kept setting's number stays what it was) */
#else
enum { LS_ANY, LS_USB, LS_BLE, LS_TRS, LS_NONE, LS_N };
#endif
static uint32_t chg_mode(void) { return set.acc_change ? (uint32_t)(set.acc_change - 1u) % CH_N : CH_STEP; }
static uint8_t set_dirty;
static uint32_t set_dirty_at;
static volatile uint32_t map_seq;        /* source or correction changed: sounding notes are mapped again */

/* ---------------------------------------------------------- note mapping --- */
/* Tonalign's mapping (Tonalign/Source/PluginProcessor.cpp getRemappedMidiNote), from the two pitch-class sets.
 * Returns the note to sound, or -1 for none. */

/* Corrective, scale source: where each pitch class goes, relative to the scale's root, for the 7 scale classes in
 * SCALE_CLASS's order (Tonalign's ScalesData.json pitch_map: the same for every transposition of a class) */
static const uint8_t CLASS_MAP[7][12] = {
    {0, 0, 2, 2, 4, 5, 5, 7, 7, 9, 9, 11},      /* diatonic */
    {0, 0, 2, 2, 4, 4, 6, 7, 7, 9, 10, 10},     /* acoustic */
    {0, 0, 2, 3, 3, 5, 5, 7, 8, 8, 11, 11},     /* harmonic minor */
    {0, 0, 2, 4, 4, 5, 5, 7, 8, 8, 11, 11},     /* harmonic major */
    {0, 1, 3, 3, 4, 6, 6, 7, 9, 9, 10, 0},      /* octatonic */
    {0, 1, 1, 4, 4, 5, 5, 8, 8, 9, 9, 0},       /* hexatonic */
    {0, 0, 2, 2, 4, 4, 6, 6, 8, 8, 10, 10},     /* whole tone */
};

static int scale_class_index(uint32_t mask, uint32_t root)   /* 0..6, or -1 for a scale outside the 57 */
{
    uint32_t i, rel = ((mask >> root) | (mask << (12u - root))) & 0xFFFu;
    for (i = 0; i < 7u; i++)
        if (SCALE_CLASS[i].mask == rel)
            return (int)i;
    return -1;
}

static const char *fix_name(void)        /* the mode as shown and said, with its options */
{
    static const char *const RY[4] = {"RHYTHMICON", "RHYTHMICON UNITS", "RHYTHMICON", "RHYTHMICON UNITS"};
    return FIX_WHITE() ? "STACK WHITE" : set.fix == FIX_RHY ? RY[set.fix_opt >> 1 & 3u] : FIX_NAME[set.fix % FIX_N];
}
static const char *src_name(void)        /* .. and where the notes come from */
{
    return RY_HARM() ? "HARMONICS" : SRC_NAME[set.source % SRC_N];
}
static uint32_t fix_old(void)            /* the mode by the twelve of d168072 (the tests' `fix`) */
{
    static const uint8_t PLAIN[FIX_N] = {0, 1, 2, 4, 5, 6, 7, 8};
    return set.fix == FIX_RHY ? 8u + (set.fix_opt & FO_HARM ? 1u : 0u) + (set.fix_opt & FO_UNITS ? 2u : 0u)
           : FIX_WHITE() ? 3u : PLAIN[set.fix % FIX_N];
}

static uint32_t source_mask(void)        /* the chord when asked for and there is one, else the scale */
{
    uint32_t chord = hs_chord;
    return set.source == SRC_CHORD && chord ? chord : hs_scale;
}

static int32_t to_pitch_class(int32_t note, int32_t pc, int32_t to)   /* the nearest note of pitch class `to` */
{
    int32_t up = ((to - pc) % 12 + 12) % 12, r = note + (up < 12 - up ? up : up - 12);
    return r > 127 ? r - 12 : r < 0 ? r + 12 : r;
}

static int32_t stack_note(int32_t offset, uint32_t mask)   /* degree `offset` from middle C's octave */
{
    int32_t pcs[12], n = 0, pc, deg, oct, r;
    for (pc = 0; pc < 12; pc++)
        if (mask >> pc & 1u)
            pcs[n++] = pc;
    deg = (offset % n + n) % n;
    oct = (offset - deg) / n;
    r = (5 + oct) * 12 + pcs[deg];
    return r < 0 || r > 127 ? -1 : r;
}

/* The keys as degrees counted from a root (issue #3): middle C is the root, the keys above it go up the set and the
 * keys below it go down, below the root. `stride` 1: one degree a key (DEGREES). 2: every other degree, so the keys
 * stack thirds through the set (THIRDS: root, third, fifth, seventh, ninth ..). The root sounds within a tritone of
 * middle C. A root outside the set starts from the set's next note above it. */
static int32_t degree_note(int32_t offset, uint32_t mask, uint32_t root, int32_t stride)
{
    int32_t rel[12], n = 0, d, idx = offset * stride, deg, oct, r;
    for (d = 0; d < 12; d++)
        if (mask >> ((root + (uint32_t)d) % 12u) & 1u)
            rel[n++] = d;
    if (!n)
        return -1;
    deg = (idx % n + n) % n;
    oct = (idx - deg) / n;
    r = 60 + (int32_t)(root <= 6u ? root : root - 12u) + oct * 12 + rel[deg];
    return r < 0 || r > 127 ? -1 : r;
}

/* The keys as the host's voicing of the chord (issue #3): middle C is its lowest note at the pitch the host holds it,
 * the keys above go up through its notes, and past the top (and under middle C) the voicing comes again as many
 * octaves on as it is wide. */
static int32_t voicing_note(int32_t offset)
{
    const int32_t n = vc_n;
    int32_t deg, rep, span, r;
    if (!n)
        return -1;
    deg = (offset % n + n) % n;
    rep = (offset - deg) / n;
    span = ((int32_t)vc_note[n - 1] - (int32_t)vc_note[0]) / 12 * 12 + 12;
    r = (int32_t)vc_note[deg] + rep * span;
    return r < 0 || r > 127 ? -1 : r;
}

/* BLOCK (issue #54; strudel-scalenav's .block()): a key sounds a whole chord. With the source at CHORD it is the
 * chord: the host's voicing where one is carried (middle C the voicing as the host holds it, each key above it the
 * voicing begun a note higher: its inversions), else the chord closed from its root. With the source at SCALE, or
 * with no chord, it is four thirds stacked through the scale from the key's own degree, middle C the scale's root:
 * the scale's seventh chord on every degree. A key's notes are BLK_MAX at most, so that two keys held leave the
 * twelve voices room; the engine sheds its oldest notes past the limit VOICES sets.
 * The low root (strudel-scalenav's ens.chordRootNote): in VOICING and BLOCK, the two modes that play the chord as
 * it is, the F under middle C (the lowest key at octave 0) is the chord's root in the bass octave, C2 to B2, alone;
 * with no chord, the scale's. */
#define BLK_MAX 6u
#define LOW_ROOT_KEY 53
#define LOW_ROOT_OCT 36
static int32_t degree_note(int32_t offset, uint32_t mask, uint32_t root, int32_t stride);
static int32_t voicing_note(int32_t offset);
static uint32_t source_mask(void);
static int32_t low_root(void)
{
    return LOW_ROOT_OCT + (int32_t)((hs_chord ? hs_croot : hs_sroot) % 12u);
}
static uint32_t block_notes(int32_t note, int16_t *out)   /* the notes of a key's chord, lowest first */
{
    const uint32_t chord = set.source == SRC_CHORD ? hs_chord & 0xFFFu : 0u, scale = hs_scale & 0xFFFu;
    uint32_t n = 0, want, i, j;
    if (note < 0 || note > 127 || !(source_mask() & 0xFFFu))
        return 0;
    if (note == LOW_ROOT_KEY) {
        out[0] = (int16_t)low_root();
        return 1;
    }
    if (chord) {
        want = vc_n;
        if (!want)
            for (i = 0; i < 12u; i++)
                want += chord >> i & 1u;
    } else {
        want = 4;
    }
    if (want > BLK_MAX)
        want = BLK_MAX;
    for (i = 0; i < want; i++) {
        int32_t m = chord ? vc_n ? voicing_note(note - 60 + (int32_t)i)
                                 : degree_note(note - 60 + (int32_t)i, chord, hs_croot % 12u, 1)
                          : degree_note(note - 60 + 2 * (int32_t)i, scale, hs_sroot % 12u, 1);
        for (j = 0; j < n && out[j] != m; j++)
            ;
        if (m >= 0 && j == n)
            out[n++] = (int16_t)m;
    }
    return n;
}

/* The harmonic series over the root (issue #56), as Cowell and Theremin's Rhythmicon had it: middle C is the
 * fundamental, in the bass octave, and the keys above it its harmonics 2 to 16, each on the key nearest it. Where
 * a harmonic lies off its key the key is bent to it while one of these modes is chosen (ry_tune): RY_BENT, in
 * tenths of a cent by the key's distance above the root. The keys under middle C are the fundamental. */
static const uint8_t RY_HARMONIC[16] = {0, 12, 19, 24, 28, 31, 34, 36, 38, 40, 42, 43, 44, 46, 47, 48};
static const int16_t RY_BENT[12] = {0, 0, 39, 0, -137, 0, -487, 20, 405, 0, -312, -117};
static uint32_t ry_root(void)
{
    return (set.source == SRC_CHORD && hs_chord ? hs_croot : hs_sroot) % 12u;
}
static int32_t ry_harmonic(int32_t note)
{
    const int32_t n = note - 59, base = LOW_ROOT_OCT + (int32_t)ry_root();
    return n < 1 ? base : n > 16 ? -1 : base + RY_HARMONIC[n - 1];
}

static int32_t map_note(int32_t note)
{
    static const int8_t WHITE[12] = {0, -1, 1, -1, 2, 3, -1, 4, -1, 5, -1, 6};
    uint32_t mask = source_mask() & 0xFFFu, scale = hs_scale, root = hs_sroot % 12u;
    int32_t pc = note % 12, to, best = 12, c, d;
    if (note < 0 || note > 127)
        return -1;
    if (!mask)
        return note;
    if (note == LOW_ROOT_KEY && (set.fix == FIX_VOICING || set.fix == FIX_BLOCK))
        return low_root();
    switch (set.fix) {
    case FIX_RHY:                        /* the pulsing mode's notes: the root's harmonics; or the scale's degrees
                                          * from its root at middle C, or the chord as the host voices it (its
                                          * tones from its root, with none) */
        if (set.fix_opt & FO_HARM)
            return ry_harmonic(note);
        if (set.source == SRC_CHORD && hs_chord)
            return vc_n ? voicing_note(note - 60) : degree_note(note - 60, hs_chord & 0xFFFu, hs_croot % 12u, 1);
        return degree_note(note - 60, mask, root, 1);
    case FIX_FILTER:                     /* a note of the set passes, any other is silent */
        return mask >> pc & 1u ? note : -1;
    case FIX_STACK:                      /* every key is a note of the set: consecutive keys, consecutive degrees */
        if (!(set.fix_opt & FO_WHITE))
            return stack_note(note - 60, mask);
        if (WHITE[pc] < 0)               /* WHITE KEYS ONLY: the white keys are the degrees; the black are silent */
            return -1;
        return stack_note((note / 12) * 7 + WHITE[pc] - 35, mask);
    case FIX_DEGREES:                    /* degrees from the root at middle C, up and down */
        return degree_note(note - 60, mask, set.source == SRC_CHORD && hs_chord ? hs_croot % 12u : root, 1);
    case FIX_THIRDS:                     /* thirds stacked through the scale, from the chord's root (SOURCE at CHORD)
                                          * or the scale's */
        return degree_note(note - 60, scale & 0xFFFu ? scale & 0xFFFu : mask,
                           set.source == SRC_CHORD && hs_chord ? hs_croot % 12u : root, 2);
    case FIX_VOICING:                    /* the chord as the host voices it; none sent: the chord (or the set)
                                          * stacked from its root */
        if (vc_n)
            return voicing_note(note - 60);
        return degree_note(note - 60, hs_chord ? hs_chord & 0xFFFu : mask, hs_chord ? hs_croot % 12u : root, 1);
    case FIX_BLOCK: {                    /* a chord a key: this is its lowest note (block_notes) */
        int16_t b[BLK_MAX];
        return block_notes(note, b) ? b[0] : -1;
    }
    default:
        break;
    }
    if (mask >> pc & 1u)
        return note;
    if (mask == scale && (c = scale_class_index(scale, root)) >= 0)
        return to_pitch_class(note, pc, (int32_t)((CLASS_MAP[c][((uint32_t)pc + 12u - root) % 12u] + root) % 12u));
    to = pc;                             /* a chord, or a scale outside the 57: the nearest of the set, the lowest
                                          * pitch class when two are as near */
    for (c = 0; c < 12; c++)
        if (mask >> c & 1u) {
            d = ((c - pc) % 12 + 12) % 12;
            if (12 - d < d)
                d = 12 - d;
            if (d < best) {
                best = d;
                to = c;
            }
        }
    return to_pitch_class(note, pc, to);
}

#define ACC_BASS_SOUND 2u                /* (the parts' sounds until others are chosen: below) */
#define ACC_CHORD_SOUND 0u
static void acc_sounds(void);

/* --------------------------------------------------------------- sounds --- */
/* A DX7-compatible six-operator voice: saadet's FM6 behind sa/sa_synth.h (third_party/saadet-fm6). PRESET picks one
 * of the built-in voices, ALGO changes the algorithm of the one loaded. Notes go to the engine from the audio
 * interrupt; a voice is loaded from the main loop (the engine takes it at its next block). */
/* The sounds: 128 places, as a DX7's four banks of 32 (A 1 to 32, B 33 to 64, C 65 to 96, D 97 to 128). A place
 * holds what the player kept there (SAVE held: the voice as edited, its shaping and filter, and the effects) or what
 * a bank sent from a computer put there (the voice alone). A place nothing is kept in is as made: saadet's sixteen
 * voices in the first sixteen, the DX7's INIT VOICE in the rest; it is that again once restored (the settings'
 * FACTORY SOUNDS). PRESET's list is the places that hold something and the first that holds nothing (INIT VOICE: a
 * blank to start from). Kept sixteen to a stored object (app.h OBJ_SND0). */
#define SLOT_N 128u
#define SLOT_OBJ 16u                     /* the places in a stored object */
#define SLOT_TW 20u                      /* room for the shaping (TW_N of them now) */
#define BANK_N 32u                       /* a DX7 bank: 32 packed voices of 128 bytes */
enum { SLOT_MADE, SLOT_VOICE, SLOT_KEPT };   /* as made; a voice alone (a bank's); a sound as the player kept it */
typedef struct {
    uint8_t vmem[SA_VMEM_LEN];           /* the voice, packed as a bank has it */
    int8_t tw[SLOT_TW];                  /* the shaping over it (SLOT_KEPT) */
    fx_par_t fx;                         /* the effects as they were (SLOT_KEPT) */
    uint8_t state;                       /* SLOT_* */
    uint8_t rsv;
} slot_t;
_Static_assert(sizeof(slot_t) * SLOT_OBJ <= PLAT_STORE_MAX, "sixteen sounds fit one stored object");
static slot_t slot[SLOT_N] PLAT_POOL;
#define NROM sa_synth_rom_count()        /* saadet's voices: the first places as made */
static uint32_t snd_gate[4];             /* the notes held on the engine, a bit each */
static int32_t snd_mono[APP_BLOCK];
static uint8_t snd_alg;                  /* the algorithm now, 0..31 */

static uint32_t slot_holds(uint32_t k)   /* a sound is there: one kept, or one of the first as made */
{
    return k < SLOT_N && (slot[k].state != SLOT_MADE || k < NROM);
}

static uint32_t slot_blank(void)         /* the first place that holds nothing; SLOT_N: none */
{
    uint32_t k;
    for (k = 0; k < SLOT_N && slot_holds(k); k++)
        ;
    return k;
}

static uint32_t sound_listed(uint32_t k) /* PRESET reaches it */
{
    return slot_holds(k) || (k < SLOT_N && k == slot_blank());
}

static uint32_t sound_count(void)        /* how many PRESET reaches */
{
    uint32_t k, n = 0;
    for (k = 0; k < SLOT_N; k++)
        n += slot_holds(k);
    return n + (n < SLOT_N);
}

static uint32_t sound_step(uint32_t k, int32_t dir)   /* the next one PRESET reaches, round and round */
{
    uint32_t i;
    for (i = 0; i < SLOT_N; i++) {
        k = (k + (dir > 0 ? 1u : SLOT_N - 1u)) % SLOT_N;
        if (sound_listed(k))
            break;
    }
    return k;
}

static uint32_t sound_index(uint32_t k)  /* where place k is in PRESET's list */
{
    uint32_t i, n = 0;
    for (i = 0; i < k && i < SLOT_N; i++)
        n += sound_listed(i);
    return n;
}

static uint32_t sound_at(uint32_t i)     /* .. and the place that is i-th there */
{
    uint32_t k;
    for (k = 0; k < SLOT_N; k++)
        if (sound_listed(k) && !i--)
            return k;
    return 0;
}

static void sound_name(uint32_t k, char *name)   /* 11 bytes */
{
    if (k < SLOT_N && slot[k].state != SLOT_MADE) {
        const uint8_t *v = &slot[k].vmem[118];
        uint32_t i, n = 0;
        for (i = 0; i < 10u; i++) {
            name[i] = v[i] >= 32u && v[i] < 127u ? (char)v[i] : ' ';
            if (name[i] != ' ')
                n = i + 1u;
        }
        name[n] = 0;
    } else if (k < NROM) {
        sa_synth_rom_name(k, name);
    } else {
        memcpy(name, "INIT VOICE", 11);
    }
}

/* Shaping the loaded voice (ENV, LFO, and EDIT with K1 to K4): each is kept apart from the voice and laid over it,
 * so 0 is the voice as it was made, and PRESET starts afresh. The envelope's four move the carriers' envelopes
 * together (the loudness); the LFO's are the voice's own values; the tone's are saadet's macros. */
enum { TW_ATK, TW_DEC, TW_SUS, TW_REL, TW_LSPD, TW_LDLY, TW_LPIT, TW_LAMP, TW_BRI, TW_FB, TW_RATIO, TW_DET,
       TW_FCUT, TW_FRES, TW_FENV, TW_FDRV, TW_FKEY, TW_FATK, TW_FDEC,   /* the filter's (filter.h), as its page has them */
       TW_N };
_Static_assert(TW_N <= SLOT_TW, "a kept sound has room for the shaping");
#define FLT_DECAY_MADE 48                /* its envelope's fall as a sound starts with it: a quarter of a second or so */
static int16_t tw[TW_N];
static int16_t bri_now;                  /* what pressure adds to the brightness now (bri_run, below) */
static uint8_t snd_base[SA_VCED_LEN];    /* the voice as loaded, and as EDIT changes it */

static void sound_apply(void)            /* main loop: the loaded voice with the algorithm and the shaping over it */
{
    uint8_t v[SA_VCED_LEN];
    uint32_t k, car = sa_synth_carriers(snd_alg);
    memcpy(v, snd_base, sizeof v);
    v[134] = snd_alg;
    for (k = 0; k < 6u; k++) {
        uint8_t *op = v + k * 21u;       /* rates 0..3 (99 fastest), levels 4..7, 14 the LFO's reach into its level */
        if (!(car >> k & 1u))
            continue;
        op[0] = (uint8_t)clamp(op[0] - tw[TW_ATK], 0, 99);
        op[1] = (uint8_t)clamp(op[1] - tw[TW_DEC], 0, 99);
        op[2] = (uint8_t)clamp(op[2] - tw[TW_DEC], 0, 99);
        op[6] = (uint8_t)clamp(op[6] + tw[TW_SUS], 0, 99);
        op[3] = (uint8_t)clamp(op[3] - tw[TW_REL], 0, 99);
        if (tw[TW_LAMP] > 0 && !op[14])
            op[14] = 2;
    }
    v[137] = (uint8_t)tw[TW_LSPD];
    v[138] = (uint8_t)tw[TW_LDLY];
    v[139] = (uint8_t)tw[TW_LPIT];
    v[140] = (uint8_t)tw[TW_LAMP];
    if (tw[TW_LPIT] > 0 && !v[143])      /* a depth with no sensitivity would do nothing */
        v[143] = 3;
    sa_synth_edit_vced(v);
    sa_synth_macro(2, clamp(tw[TW_BRI] + bri_now, -64, 63));
    sa_synth_macro(1, tw[TW_FB]);
    sa_synth_macro(3, tw[TW_RATIO]);
    sa_synth_macro(6, tw[TW_DET]);
    {
        flt_par_t f;
        f.cutoff = (uint8_t)tw[TW_FCUT];
        f.res = (uint8_t)tw[TW_FRES];
        f.env = (int8_t)tw[TW_FENV];
        f.drive = (uint8_t)tw[TW_FDRV];
        f.key = (uint8_t)tw[TW_FKEY];
        f.attack = (uint8_t)tw[TW_FATK];
        f.decay = (uint8_t)tw[TW_FDEC];
        flt_set(&f);
    }
}

static void sound_loaded(void)           /* a voice was given to the engine: the shaping starts from it */
{
    uint32_t i;
    sa_synth_voice(snd_base);
    snd_alg = snd_base[134];
    memset(tw, 0, sizeof tw);
    for (i = 0; i < 4u; i++)
        tw[TW_LSPD + i] = snd_base[137u + i];
    for (i = 1; i < 7u; i++)
        sa_synth_macro(i, 0);
    tw[TW_FCUT] = (int16_t)FLT_OPEN;     /* the filter open, without drive: out of the path */
    tw[TW_FDEC] = FLT_DECAY_MADE;
    flt_init();
}

/* main loop: the sound of place k. One the player kept comes with its shaping and filter, and with its effects when
 * `fx` (PRESET's turn; at a start the effects are the settings') */
static void sound_load(uint32_t k, uint32_t fx)
{
    const slot_t *s = &slot[k < SLOT_N ? k : 0u];
    if (k < SLOT_N && s->state != SLOT_MADE)
        sa_synth_load_vmem(s->vmem);
    else if (k < NROM)
        sa_synth_load_rom(k);
    else
        sa_synth_load_vmem(sa_synth_init_vmem());
    sound_loaded();
    if (k < SLOT_N && s->state == SLOT_KEPT) {
        uint32_t i;
        for (i = 0; i < TW_N; i++)
            tw[i] = s->tw[i];
        if (fx && fx_valid(&s->fx)) {
            set.fx = s->fx;
            fx_set(&set.fx);
        }
        sound_apply();
    }
}

static void sound_algorithm(int32_t step)   /* main loop: the loaded voice with another algorithm */
{
    snd_alg = (uint8_t)((snd_alg + 32 + step) % 32);
    sound_apply();
}

static void vmem_of_vced(const uint8_t *v, uint8_t *b)   /* a voice packed as a bank has it (155 bytes -> 128) */
{
    uint32_t k;
    for (k = 0; k < 6u; k++) {
        const uint8_t *o = v + k * 21u;
        uint8_t *p = b + k * 17u;
        memcpy(p, o, 11);                /* the envelope's rates and levels, the break point, the two depths */
        p[11] = (uint8_t)((o[11] & 3u) | (o[12] & 3u) << 2);      /* the curves, left and right */
        p[12] = (uint8_t)((o[13] & 7u) | (o[20] & 15u) << 3);     /* rate scaling, detune */
        p[13] = (uint8_t)((o[14] & 3u) | (o[15] & 7u) << 2);      /* the LFO's reach, velocity */
        p[14] = o[16];                   /* level */
        p[15] = (uint8_t)((o[17] & 1u) | (o[18] & 31u) << 1);     /* fixed, coarse */
        p[16] = o[19];                   /* fine */
    }
    memcpy(b + 102, v + 126, 9);         /* the pitch envelope, the algorithm */
    b[111] = (uint8_t)((v[135] & 7u) | (v[136] & 1u) << 3);       /* feedback, oscillator sync */
    memcpy(b + 112, v + 137, 4);         /* the LFO's speed, delay, and two depths */
    b[116] = (uint8_t)((v[141] & 1u) | (v[142] & 7u) << 1 | (v[143] & 7u) << 4);   /* its sync, wave, pitch reach */
    b[117] = v[144];                     /* transpose */
    memcpy(b + 118, v + 145, 10);        /* the name */
}

static int slots_save(uint32_t obj)      /* a stored object's sixteen places: 0 kept (one that holds nothing is emptied) */
{
    uint32_t i, any = 0;
    for (i = 0; i < SLOT_OBJ; i++)
        any |= slot[obj * SLOT_OBJ + i].state;
    return plat_store_save(OBJ_SND0 + obj, &slot[obj * SLOT_OBJ], any ? sizeof(slot_t) * SLOT_OBJ : 1u);
}

static int sound_keep(uint32_t k)        /* main loop: the sound as it plays now into place k; 0 kept */
{
    uint8_t v[SA_VCED_LEN];
    slot_t was;
    uint32_t i;
    if (k >= SLOT_N)
        return -1;
    was = slot[k];
    memcpy(v, snd_base, sizeof v);
    v[134] = snd_alg;
    memset(&slot[k], 0, sizeof slot[k]);
    vmem_of_vced(v, slot[k].vmem);
    for (i = 0; i < TW_N; i++)
        slot[k].tw[i] = (int8_t)tw[i];
    slot[k].fx = set.fx;
    slot[k].state = SLOT_KEPT;
    if (slots_save(k / SLOT_OBJ)) {
        slot[k] = was;
        return -1;
    }
    return 0;
}

static void acc_sounds(void);
static void sounds_mend(uint32_t lo, uint32_t hi)   /* places lo .. hi - 1 changed: what plays from them plays the new */
{
    uint32_t was = set.sound;
    if (!sound_listed(set.sound))
        set.sound = 0;
    if (set.sound != was || (was >= lo && was < hi))
        sound_load(set.sound, 0);
    if (!sound_listed(set.acc_bsound))
        set.acc_bsound = ACC_BASS_SOUND;
    if (!sound_listed(set.acc_csound))
        set.acc_csound = ACC_CHORD_SOUND;
    acc_sounds();
}

static int sounds_made(uint32_t lo, uint32_t hi)   /* places lo .. hi - 1 as made again; 0 kept */
{
    uint32_t k, o;
    int bad = 0;
    for (k = lo; k < hi && k < SLOT_N; k++)
        memset(&slot[k], 0, sizeof slot[k]);
    for (o = lo / SLOT_OBJ; o * SLOT_OBJ < hi && o * SLOT_OBJ < SLOT_N; o++)
        bad |= slots_save(o);
    sounds_mend(lo, hi);
    return bad;
}

/* A DX7's SysEx: a bank of 32 voices (43 0n 09 20 00, 4096 bytes, a checksum) goes into one of the four banks of
 * places, asked for on the screen (a bank of zeros empties it); one voice (43 0n 00 01 1B, 155 bytes, a checksum)
 * is loaded to play now, and SAVE held keeps it; a parameter change (43 1n, as a DX7 editor sends while a knob is
 * turned) edits the loaded voice. A dump that is too long, too short, or fails its checksum is refused, and said.
 * From USB (its interrupt gives the bytes), and from Bluetooth and the TRS jack (the MIDI input's SysEx packets; the
 * jack's by patches/base-trs-sysex.patch); the main loop takes a whole frame. */
#define SX_BANK (5u + 4096u + 1u)
#define SX_VOICE (5u + 155u + 1u)
static uint8_t sx_buf[SX_BANK] PLAT_POOL;
static volatile uint32_t sx_n;
static volatile uint8_t sx_on, sx_ready, sx_src, sx_long;
static volatile uint32_t sx_heard_ms;          /* plat_ms() at the frame's last byte */
#define SX_STALE_MS 500u                 /* a frame with nothing more for this long was cut short: another input's
                                          * F0 takes over (a cable pulled in the middle of a dump at the jack would
                                          * else shut out USB and Bluetooth for good) */
static uint8_t bank_ask;                 /* a bank is in sx_buf, waiting to be told its place (the screen asks) */
static uint8_t bank_to = 1;              /* .. the bank under the cursor, 0..3 (A..D): B until another is chosen */
static uint8_t bank_pick;                /* tools/dx7_bank.py --bank: the next bank goes to bank_pick - 1, unasked */
static uint32_t bank_pick_at;
static uint32_t sx_refused;              /* (the tests) */
static void app_say_fwd(const char *a, const char *b);

#if FM1B_WIFI_OWN
/* Following over Wi-Fi (issue #53; docs/PROTOCOL.md "Over Wi-Fi"): the harmony's control changes in
 * UDP datagrams, broadcast by one host to every FM-1 on the network. fm1-base joins the network
 * (base/tools/fm1_remote.py wifi join) and gives a datagram in the main loop; its control changes are read in the
 * audio interrupt with the MIDI's (midi_in), by the same parser. */
#define WU_PORT 15700u
#define WU_HEAD 13u                      /* "SNE" 1, the sender (2 bytes), a number (2), its clock (4), how many pairs */
#define WU_RING 1024u                    /* control changes waiting: cc << 8 | value; with bit 15, how late what follows is */
#define WU_LATE_MAX 1000u
#define WU_HERE_MS 8000u                 /* "I am here" this often */
static uint8_t wifi_rec[PLAT_WIFI_STORE_SIZE] __attribute__((aligned(4)));
static uint8_t wifi_rec_dirty, wifi_rec_loaded;
static uint32_t wifi_rec_at;
/* The networks joined (each one's key, never its password) and whether the radio is on, kept in the place of the bank
 * of 32 voices an earlier build kept: that one is 2048 bytes, and app_init takes no other length for a bank. */
uint8_t *app_wifi_store(void)
{
    if (!wifi_rec_loaded) {
        wifi_rec_loaded = 1;
        if (plat_store_size(OBJ_BANK_A) != (int)sizeof wifi_rec
            || plat_store_load(OBJ_BANK_A, wifi_rec, sizeof wifi_rec) != (int)sizeof wifi_rec)
            memset(wifi_rec, 0, sizeof wifi_rec);
    }
    return wifi_rec;
}
void app_wifi_store_dirty(void) { wifi_rec_dirty = 1; wifi_rec_at = plat_ms(); }

static volatile uint16_t wu_ring[WU_RING];
static volatile uint32_t wu_w, wu_r;
static uint16_t wu_src, wu_seq;          /* the sender followed, and its last number */
static uint32_t wu_seen, wu_heard_at, wu_on;   /* the 32 numbers up to wu_seq that have come (bit 0: wu_seq) */
static uint32_t wu_ip, wu_off, wu_off_at;      /* its address; the least its datagrams took to come, on our clock */
static uint16_t wu_sport;
static uint32_t wu_taken, wu_again, wu_bad, wu_late;   /* (the tests, and the screen reader's line) */
static uint32_t wu_here_due, wu_heres;

static void wu_rx(void *ctx, uint32_t src_ip, uint16_t src_port, const uint8_t *p, uint32_t n, int64_t at_us)
{
    const uint32_t now = plat_ms(), at = (uint32_t)(at_us >> 10);   /* (units of 1024 us: no 64-bit division) */
    uint32_t i, w = wu_w, pairs, stamp, off, late;
    uint16_t src, seq;
    int32_t d;
    (void)ctx;
    if (n < WU_HEAD || p[0] != 'S' || p[1] != 'N' || p[2] != 'E' || p[3] != 1u || n != WU_HEAD + 2u * p[12]) {
        wu_bad++;
        return;
    }
    src = (uint16_t)(p[4] << 8 | p[5]);
    seq = (uint16_t)(p[6] << 8 | p[7]);
    stamp = (uint32_t)p[8] << 24 | (uint32_t)p[9] << 16 | (uint32_t)p[10] << 8 | p[11];
    pairs = p[12];
    off = at - stamp;
    if (!wu_on || src != wu_src) {       /* one host at a time: another only when this one has gone quiet */
        if (wu_on && now - wu_heard_at < HOST_LOST_MS) {
            wu_bad++;
            return;
        }
        wu_on = 1;
        wu_src = src;
        wu_seq = seq;
        wu_seen = 1;
        wu_off = off;
        wu_off_at = at;
    } else {                             /* each datagram is sent three times (nobody acknowledges a broadcast) */
        d = (int16_t)(uint16_t)(seq - wu_seq);
        if (d > 0) {
            wu_seen = d < 32 ? wu_seen << d | 1u : 1u;
            wu_seq = seq;
        } else if (d > -32) {
            if (wu_seen >> -d & 1u) {
                wu_again++;
                wu_heard_at = now;
                return;
            }
            wu_seen |= 1u << -d;
        } else {                         /* far behind: the host started again */
            wu_seen = 1;
            wu_seq = seq;
        }
    }
    wu_heard_at = now;
    wu_ip = src_ip;
    wu_sport = src_port;
    /* how late: past the quickest one so far. An access point holds broadcasts back while a phone on it sleeps, up to
     * some tenths of a second. The quickest is let grow by one unit (1 ms) in ten seconds, for the clocks' drift. */
    d = (int32_t)(off - wu_off);
    if (d < 0 || d > (int32_t)WU_LATE_MAX) {
        wu_off = off;
        wu_off_at = at;
        d = 0;
    } else if (at - wu_off_at >= 10240u) {
        wu_off++;
        wu_off_at = at;
    }
    late = (uint32_t)d;
    if (WU_RING - (w - wu_r) < pairs + 1u) {
        wu_bad++;
        return;
    }
    for (i = 0; i < pairs; i++)
        if ((p[WU_HEAD + 2u * i] | p[WU_HEAD + 2u * i + 1u]) & 0x80u) {
            wu_bad++;
            return;
        }
    wu_ring[w++ % WU_RING] = (uint16_t)(0x8000u | late);
    for (i = 0; i < pairs; i++)
        wu_ring[w++ % WU_RING] = (uint16_t)(p[WU_HEAD + 2u * i] << 8 | p[WU_HEAD + 2u * i + 1u]);
    __asm__ volatile("" ::: "memory");   /* (the datagram is given whole, once it is all there) */
    wu_w = w;
    wu_taken++;
    wu_late = late;
}

/* n control changes to the host heard over Wi-Fi, in a datagram of the same form: 0, or -1 with no host or no way */
static int wu_send(const uint8_t (*cv)[2], uint32_t n)
{
    static uint16_t seq;
    uint8_t b[WU_HEAD + 2u * 8u] = {'S', 'N', 'E', 1};
    const int id = plat_dev_id();
    const uint32_t v = id < 0 ? 0u : (uint32_t)id & 0xFFFFu;
    uint32_t i;
    if (!wu_on || n > 8u || plat_ms() - wu_heard_at >= HOST_LOST_MS)
        return -1;
    b[4] = (uint8_t)(v >> 8), b[5] = (uint8_t)v;
    b[6] = (uint8_t)(seq >> 8), b[7] = (uint8_t)seq;
    seq++;
    b[12] = (uint8_t)n;
    for (i = 0; i < n; i++) {
        b[WU_HEAD + 2u * i] = cv[i][0];
        b[WU_HEAD + 2u * i + 1u] = (uint8_t)(cv[i][1] & 0x7Fu);
    }
    return plat_net_udp_send(WU_PORT, wu_ip, wu_sport, b, WU_HEAD + 2u * n);
}

static void wu_run(uint32_t ls)          /* audio interrupt: what came, to the harmony's parser */
{
    while (wu_r != wu_w) {
        uint32_t e = wu_ring[wu_r % WU_RING], cc = e >> 8;
        wu_r++;
        if (e & 0x8000u) {
            hb_late = e & 0x7FFFu;
            continue;
        }
        if (ls != LS_ANY && ls != LS_WIFI) {
            hs_deaf++;
            continue;
        }
        if (cc >= HS_CC_HERE && cc < HS_CC_FIRST)   /* (nothing a host sends) */
            continue;
        hs_rx_from = TO_WIFI;
        hs_cc(cc, e & 0x7Fu);
    }
    hb_late = 0;
}
#endif

static void sx_byte(uint8_t b, uint8_t src)   /* a byte of a frame from one input; another's meanwhile is left out */
{
    if (b == 0xF0u) {
        if (sx_on && sx_src != src && plat_ms() - sx_heard_ms < SX_STALE_MS)
            return;
        sx_on = (uint8_t)!sx_ready;
        if (sx_on) {
            sx_n = 0;
            sx_src = src;
            sx_heard_ms = plat_ms();
        }
    } else if (!sx_on || sx_src != src) {
        return;
    } else if (b == 0xF7u) {
        sx_on = 0;
        /* Yamaha's, or the bank's place (7D 53 4E 42 n); anything else is someone else's */
        sx_ready = sx_n >= 5u && (sx_buf[0] == 0x43u || (sx_n == 5u && sx_buf[0] == 0x7Du && sx_buf[1] == 0x53u
                                                         && sx_buf[2] == 0x4Eu && sx_buf[3] == 0x42u));
    } else if (b & 0x80u) {
        sx_on = 0;
    } else if (sx_n < SX_BANK) {
        sx_buf[sx_n++] = b;
        sx_heard_ms = plat_ms();
    } else {
        sx_on = 0;
        if (sx_buf[0] == 0x43u && !(sx_buf[1] & 0x70u))
            sx_long = 1;
    }
}

void app_sysex_byte(uint8_t b)           /* USB interrupt */
{
    sx_byte(b, 0);
}

static void sx_packet(uint32_t pkt, uint8_t src)   /* audio interrupt: a SysEx packet of the MIDI input (src 1
                                                    * Bluetooth's, 2 the TRS jack's) */
{
    uint32_t cin = pkt & 15u, k = cin == 4u || cin == 7u ? 3u : cin - 4u, i;
    for (i = 0; i < k; i++)
        sx_byte((uint8_t)(pkt >> (8u + 8u * i)), src);
}

static void bank_take(uint32_t b)        /* main loop: the bank in sx_buf into bank b's 32 places */
{
    static const char *const NAME[4] = {"BANK A", "BANK B", "BANK C", "BANK D"};
    uint32_t i, any = 0, lo = (b & 3u) * BANK_N;
    int bad;
    for (i = 5; i < 5u + BANK_N * SA_VMEM_LEN; i++)
        any |= sx_buf[i];
    for (i = 0; i < BANK_N; i++) {
        memset(&slot[lo + i], 0, sizeof slot[0]);
        if (any) {
            memcpy(slot[lo + i].vmem, sx_buf + 5u + i * SA_VMEM_LEN, SA_VMEM_LEN);
            slot[lo + i].state = SLOT_VOICE;
        }
    }
    bad = slots_save(lo / SLOT_OBJ) | slots_save(lo / SLOT_OBJ + 1u);
    sounds_mend(lo, lo + BANK_N);
    app_say_fwd(NAME[b & 3u], bad ? "NOT KEPT" : any ? "LOADED" : "EMPTIED");
}

static void bank_answer(int keep)        /* main loop: the screen's answer; keep 0: the bank is dropped */
{
    if (!bank_ask)
        return;
    bank_ask = 0;
    if (keep)
        bank_take(bank_to);
    else
        app_say_fwd("BANK", "DROPPED");
    sx_ready = 0;
}

static void sx_refuse(const char *why)
{
    sx_refused++;
    app_say_fwd("DX7 DATA REFUSED", why);
}

static void sysex_take(void)             /* main loop */
{
    uint32_t i, n = sx_n, sum = 0, bulk, one;
    char name[11];
    if (sx_long) {
        sx_long = 0;
        sx_refuse("TOO LONG");
    }
    if (!sx_ready || bank_ask)
        return;
    if (sx_buf[0] == 0x7Du) {            /* the place of the bank that follows, within ten seconds */
        if (sx_buf[4] < 4u) {
            bank_pick = (uint8_t)(sx_buf[4] + 1u);
            bank_pick_at = plat_ms();
        }
    } else if ((sx_buf[1] & 0x70u) == 0x10u) {   /* a parameter change: 43 1n 0000 00pp 0ppppppp 0vvvvvvv */
        uint32_t par = (sx_buf[2] & 3u) << 7 | sx_buf[3];
        if (n == 5u && !(sx_buf[2] >> 2) && par < SA_VCED_LEN) {
            if (par == 134u)
                snd_alg = (uint8_t)(sx_buf[4] & 31u);
            else
                snd_base[par] = sx_buf[4];
            sound_apply();
        }
    } else if (!(sx_buf[1] & 0x70u)) {   /* a dump */
        bulk = sx_buf[2] == 9u && sx_buf[3] == 0x20u && sx_buf[4] == 0;
        one = sx_buf[2] == 0 && sx_buf[3] == 1u && sx_buf[4] == 0x1Bu;
        for (i = 5; i < n; i++)
            sum += sx_buf[i];
        if (!bulk && !one) {
            sx_refuse("NOT A DX7 VOICE");
        } else if (n != (bulk ? SX_BANK : SX_VOICE)) {
            sx_refuse(n < (bulk ? SX_BANK : SX_VOICE) ? "TOO SHORT" : "TOO LONG");
        } else if (sum & 0x7Fu) {
            sx_refuse("BAD CHECKSUM");
        } else if (bulk) {
            if (bank_pick && plat_ms() - bank_pick_at < 10000u) {
                bank_take(bank_pick - 1u);
            } else {
                bank_ask = 1;            /* the screen asks which bank; the frame waits in sx_buf (sx_ready stays) */
                bank_pick = 0;
                app_say_fwd("BANK RECEIVED", "CHOOSE A TO D");
                return;
            }
            bank_pick = 0;
        } else {
            const uint8_t *v = snd_base;
            sa_synth_load_vced(sx_buf + 5);
            sound_loaded();
            for (i = 0; i < 10u; i++)
                name[i] = v[145u + i] >= 32u && v[145u + i] < 127u ? (char)v[145u + i] : ' ';
            name[10] = 0;
            app_say_fwd("VOICE", name);
        }
    }
    sx_ready = 0;
}

static void sounds_boot(void)            /* at a start: the kept sounds; an earlier build's one bank moves in */
{
    uint32_t o, k, got = 0;
    for (o = 0; o < SLOT_N / SLOT_OBJ; o++) {
        if (plat_store_load(OBJ_SND0 + o, &slot[o * SLOT_OBJ], sizeof(slot_t) * SLOT_OBJ)
            == (int)(sizeof(slot_t) * SLOT_OBJ))
            got = 1;
        else
            memset(&slot[o * SLOT_OBJ], 0, sizeof(slot_t) * SLOT_OBJ);
    }
    for (k = 0; k < SLOT_N; k++)
        if (slot[k].state > SLOT_KEPT)
            memset(&slot[k], 0, sizeof slot[k]);
    /* the bank of the build before (PRESET had it after the sixteen): places 17 to 48, so a sound chosen from it,
     * for the player or a part, is the same sound still */
    if (!got && plat_store_load(OBJ_BANK_A, sx_buf, 2048) == 2048
        && plat_store_load(OBJ_BANK_B, sx_buf + 2048, 2048) == 2048) {
        for (k = 0; k < BANK_N; k++) {
            memcpy(slot[NROM + k].vmem, sx_buf + k * SA_VMEM_LEN, SA_VMEM_LEN);
            slot[NROM + k].state = SLOT_VOICE;
        }
        if (!(slots_save(NROM / SLOT_OBJ) | slots_save(NROM / SLOT_OBJ + 1u) | slots_save(NROM / SLOT_OBJ + 2u))) {
            plat_store_save(OBJ_BANK_A, sx_buf, 1);
            plat_store_save(OBJ_BANK_B, sx_buf, 1);
        }
    }
}

static volatile uint8_t mode_seq;        /* MONO or POLY changed: the render tells the engine (the notes' context) */
static uint8_t mode_done;

static int32_t bend_range(uint32_t down) /* semitones */
{
    uint32_t v = down ? set.bend_dn : set.bend_up;
    return v >= 1u && v <= BEND_MAX + 1u ? (int32_t)v - 1 : 2;
}

static void voice_mode(void)             /* main loop: MONO / POLY, the glide, and pitch bend's range, as the settings
                                          * have them */
{
    sa_synth_function(SA_FN_PTIME, set.glide * 127 / 99);
    sa_synth_function(SA_FN_PMODE, set.glide > 0u);
    sa_synth_bend_range((uint32_t)bend_range(0), (uint32_t)bend_range(1));
    mode_seq++;
}

static void voice_on(int32_t note, uint32_t vel)   /* audio interrupt */
{
    snd_gate[(note >> 5) & 3] |= 1u << (note & 31);
    if (vel)
        flt_note((uint32_t)note);
#if EN_ANALOG
    if (vel)
        an_note_on((uint32_t)note, vel);
    else
        an_note_off((uint32_t)note);
#else
    sa_synth_note_on((uint32_t)note, vel);
#endif
}

static void voice_off(int32_t note)
{
    snd_gate[(note >> 5) & 3] &= ~(1u << (note & 31));
#if EN_ANALOG
    an_note_off((uint32_t)note);
#else
    sa_synth_note_off((uint32_t)note);
#endif
}

/* ------------------------------------------------------------- the notes --- */
/* Every note coming in (a key, or MIDI in) is kept with the note it was mapped to, so its note off finds it and a
 * change of harmony can move it. All of this runs in the audio interrupt. */
#define NACT 32
typedef struct {
    int16_t orig, mapped;                /* orig -1: free; mapped -1: silent */
    int16_t snd;                         /* the note it sounds: mapped, moved by the transpose; -1: none */
    int16_t xm[BLK_MAX - 1u], xs[BLK_MAX - 1u];   /* BLOCK: the rest of its chord, mapped and sounding; -1: none */
    uint8_t vel, to, src;                /* to: where it is passed on (TO_*); src: 0 the keys, 1 MIDI in, 2 the
                                          * sequencer's steps */
    uint32_t at;                         /* fr_now when it started */
    uint8_t ry;                          /* its note was struck by a pulse (ry_block) */
    uint32_t ry_left;                    /* .. and the frames that pulse has left (0: until the next) */
} act_t;
/* The transpose (issue #45): semitones added to what the player's part sounds, after the mapping. The keys, the
 * arp and notes from MIDI in are mapped to the harmony as ever, and the note that results is moved: so in a mode
 * that follows the scale the FM-1 plays the ensemble's notes that far up or down, in parallel with it, as a
 * transposing instrument does, and what it sends on over MIDI is moved the same. The screen and the keys' lights
 * show the harmony's notes, not the moved ones. The accompaniment is not transposed. A note moved out of MIDI's
 * range is silent. */
static volatile int8_t tr_now;           /* main loop: set.transpose */
static act_t act[NACT];
/* The notes' MIDI channel (issue #44). Channel 16 is the harmony's, 10 the drums', 2 and 3 the accompaniment's bass
 * and chords, so the setting offers the others. Unset (ANY), the keys send on channel 1 and notes, pitch bend and
 * the controllers are taken from any of them. */
static uint32_t ch_out(void)
{
    return set.channel >= 1u && set.channel <= 16u ? set.channel - 1u : 0u;
}
static int ch_taken(uint32_t ch)         /* 0..15: another part's, or the harmony's */
{
    return ch == 1u || ch == 2u || ch == 9u || ch == 15u;
}
/* A vibrato from outside: the wheel (CC 1) and channel pressure, 0..127 each; the larger is its depth. */
static uint8_t vib_mw, vib_at;
/* .. and one played here (issue #38): LFO held, or a key leaned on (PRESSURE). Main loop: its depth 0..127 and its
 * speed in tenths of a hertz. */
static volatile uint8_t vib_ui, vib_rate_now = 55;
/* PRESSURE (a row of the settings; issue #11): what leaning on a held key does, and what channel pressure from MIDI
 * in does: the vibrato, the brightness (the FM modulators' level, so the index: saadet's macro 2, over what the
 * sound's own BRIGHTNESS is set to), or both. OFF: the keys' pressure does nothing, and MIDI's is the vibrato, as
 * it always was. */
enum { PRS_OFF, PRS_VIBRATO, PRS_BRIGHT, PRS_BOTH, PRS_N };
static const char *const PRS_NAME[PRS_N] = {"OFF", "VIBRATO", "BRIGHTNESS", "BOTH"};
#define PRS_BRIGHT_MAX 40                /* full pressure: this much brighter (the macro's units, -64..63) */
static volatile uint8_t bri_ui;          /* main loop: the keys' pressure for the brightness, 0..127 */
static uint8_t bri_wait;                 /* audio interrupt: blocks until it may move again */

static uint32_t vib_set_depth(void)
{
    return set.vib_depth >= 1u && set.vib_depth <= 127u ? set.vib_depth : 64u;
}
static uint32_t vib_set_rate(void)
{
    return set.vib_rate >= VIB_RATE_LO && set.vib_rate <= VIB_RATE_HI ? set.vib_rate : 55u;
}
static int16_t bend_in;                  /* pitch bend as it came in, -8192..8191 (the tests) */
static uint32_t thru_n;                  /* (the tests) bends, pressures, wheels, and pedals passed on */
/* The effects from outside, on the notes' channel: CC 93 the chorus's mix, 94 the delay's, 91 the reverb's (General
 * MIDI's numbers for the chorus and the reverb; 94 beside them). 0 switches the effect off, anything else switches it
 * on at that mix. The value + 1 waits here for the main loop, which owns the settings; they are not kept by this. */
static volatile uint8_t fx_cc_in[3];
static uint32_t act_hs_seq, act_map_seq;
static volatile uint32_t act_in_seq;     /* notes from MIDI in started or ended: the screen's arrows */

/* The player's notes on their way out over MIDI (the review of 240fabe, finding 11). The platform's out queues hold
 * 64 messages and drop what does not fit; six BLOCK keys moved by a change of harmony are seventy-two at once. So
 * a note's message goes out only while the queue it is for has room to spare, and no more than MO_BLOCK in a block
 * of audio; the rest wait here in order and follow in the next blocks (5.8 ms each), the note-offs having been made
 * first (in_remap). A queue with no room reads the same as one nobody listens on (plat_midi_out_room): it is taken
 * for full while room was seen lately, and after MO_STALL blocks with none what waits is handed over as it is, as
 * before, and messages go straight through until room shows again. */
#define MO_N 512u
#define MO_BLOCK 24u
#define MO_KEEP 8u                       /* room left for everything else that is sent */
#define MO_STALL 50u
static uint32_t nq_pkt[MO_N] PLAT_POOL;
static uint8_t nq_to[MO_N] PLAT_POOL;
static uint32_t nq_w, nq_r, nq_stall, nq_in_block;
static uint8_t nq_live;                  /* room was seen lately: someone listens */
static uint32_t nq_burst, nq_late;       /* (the tests) the most sent in one block, and messages that waited */

static void note_out(uint32_t pkt, uint32_t to)   /* audio interrupt */
{
    if (!to)
        return;
    if (nq_w == nq_r) {
        const uint32_t room = plat_midi_out_room(to);
        if (room)
            nq_live = 1;
        if ((room > MO_KEEP && nq_in_block < MO_BLOCK) || (!room && !nq_live)) {
            plat_midi_send(pkt, to);
            nq_burst = ++nq_in_block > nq_burst ? nq_in_block : nq_burst;
            return;
        }
    }
    if (nq_w - nq_r >= MO_N) {           /* (more waiting than can be: a note-off is never the one left out) */
        if ((pkt & 15u) == 8u)
            plat_midi_send(pkt, to);
        return;
    }
    nq_pkt[nq_w % MO_N] = pkt;
    nq_to[nq_w % MO_N] = (uint8_t)to;
    nq_w++;
    nq_late++;
}

static void note_out_run(void)           /* a block of audio begins: what waited goes on */
{
    nq_in_block = 0;
    while (nq_w != nq_r) {
        const uint32_t to = nq_to[nq_r % MO_N], room = plat_midi_out_room(to);
        if (room) {
            nq_live = 1;
            nq_stall = 0;
        } else if (++nq_stall >= MO_STALL) {   /* nobody listens (or a link that takes nothing): let go of it all */
            for (; nq_w != nq_r; nq_r++)
                plat_midi_send(nq_pkt[nq_r % MO_N], nq_to[nq_r % MO_N]);
            nq_live = 0;
            nq_stall = 0;
            return;
        }
        if (room <= MO_KEEP || nq_in_block >= MO_BLOCK)
            return;
        plat_midi_send(nq_pkt[nq_r % MO_N], to);
        nq_r++;
        nq_burst = ++nq_in_block > nq_burst ? nq_in_block : nq_burst;
    }
}

static uint32_t blk_struck;              /* (the tests) notes struck beside a key's own, in BLOCK */
static int act_shared(int32_t snd, const act_t *but)
{
    uint32_t i;
    for (i = 0; i < NACT; i++)
        if (&act[i] != but && act[i].orig >= 0) {
            uint32_t x;
            if (act[i].snd == snd)
                return 1;
            for (x = 0; x < BLK_MAX - 1u; x++)
                if (act[i].xs[x] == snd)
                    return 1;
        }
    return 0;
}

static void sound_on(act_t *a)
{
    int32_t n = a->mapped < 0 ? -1 : a->mapped + tr_now;
    uint32_t x;
    a->snd = (int16_t)(n < 0 || n > 127 ? -1 : n);
    if (a->snd >= 0) {
        voice_on(a->snd, a->vel);
        note_out(0x09u | (0x90u | ch_out()) << 8 | (uint32_t)a->snd << 16 | (uint32_t)a->vel << 24, a->to);
    }
    for (x = 0; x < BLK_MAX - 1u; x++) { /* BLOCK: the rest of the chord, struck with it */
        n = a->xm[x] < 0 ? -1 : a->xm[x] + tr_now;
        a->xs[x] = (int16_t)(n < 0 || n > 127 ? -1 : n);
        if (a->xs[x] < 0)
            continue;
        voice_on(a->xs[x], a->vel);
        note_out(0x09u | (0x90u | ch_out()) << 8 | (uint32_t)a->xs[x] << 16 | (uint32_t)a->vel << 24, a->to);
        blk_struck++;
    }
}

/* a->src: 0 the keys, 1 MIDI in, 2 the sequencer's steps, 3 a chant's (its orig is a degree, CH_ORIG its final) */
#define CH_ORIG 64
static int32_t ch_note(int32_t deg);
static void act_map(act_t *a)            /* the note a key gives now, and in BLOCK the rest of its chord */
{
    int16_t b[BLK_MAX];
    uint32_t x, n = set.fix == FIX_BLOCK && a->src != 3u ? block_notes(a->orig, b) : 0u;
    a->mapped = (int16_t)(a->src == 3u ? ch_note(a->orig - CH_ORIG) : map_note(a->orig));
    for (x = 0; x < BLK_MAX - 1u; x++)
        a->xm[x] = (int16_t)(x + 1u < n ? b[x + 1u] : -1);
}

static void sound_off(act_t *a)          /* unless another held note sounds the same one */
{
    int32_t n = a->snd;
    uint32_t x;
    a->snd = -1;
    if (n >= 0 && !act_shared(n, a)) {
        voice_off(n);
        note_out(0x08u | (0x80u | ch_out()) << 8 | (uint32_t)n << 16, a->to);
    }
    for (x = 0; x < BLK_MAX - 1u; x++) {
        n = a->xs[x];
        a->xs[x] = -1;
        if (n < 0 || act_shared(n, a))
            continue;
        voice_off(n);
        note_out(0x08u | (0x80u | ch_out()) << 8 | (uint32_t)n << 16, a->to);
    }
}

/* A glissando to play with (issue #38; EDIT, PIT, K3: off, or its speed). With it on, a key pressed while another
 * is held does not sound at once: the notes of the harmony that lie between the two are run through first, from the
 * held note to the new one, each struck in turn, and the new note sounds at the end of the run and is held. The
 * notes are the ones K1 on the harmony view chooses, the scale's or the chord's, so the run is always in the
 * harmony: a harp's glissando and not a slide. Keys struck together (within GL_CHORD frames) are a chord and sound
 * as ever; the new key let go ends the run. One run at a time: a third key runs on from where the second was going.
 * Run in the notes as mapped, before the transpose, which moves them with everything else. */
#define GL_MAX 24u
#define GL_CHORD 2646u                   /* frames: 60 ms */
static volatile uint8_t gl_speed;        /* main loop: set.gliss */
static uint32_t fr_now;                  /* frames rendered */
static struct {
    act_t *a;                            /* the note the run ends on (it sounds then); 0: no run */
    uint8_t note[GL_MAX], n, i, vel;
    int16_t cur;                         /* the run's note sounding, or -1 */
    uint32_t left;                       /* frames it has left */
} gl = {0, {0}, 0, 0, 0, -1, 0};
static uint32_t gl_struck;               /* (the tests) the run's notes struck */

static void gl_quiet(void)               /* the run's note sounding ends */
{
    if (gl.cur >= 0) {
        if (!act_shared(gl.cur, 0)) {
            voice_off(gl.cur);
            note_out(0x08u | (0x80u | ch_out()) << 8 | (uint32_t)gl.cur << 16, gl.a ? gl.a->to : 0u);
        }
        gl.cur = -1;
    }
}

static int gl_start(act_t *a)            /* a new note: 1 when a run to it has begun (it sounds at the run's end) */
{
    act_t *from = 0;
    uint32_t i, mask, n = 0, skip;
    int32_t f, t, k, dir;
    if (!gl_speed || a->mapped < 0 || a->src >= 2u || a->xm[0] >= 0)   /* (the sequencer's steps are struck as they
                                          * are, and a chord has no run to it) */
        return 0;
    if (gl.a) {                          /* a run under way: on from the note it was going to */
        from = gl.a;
        gl_quiet();
        gl.a = 0;
        if (from == a)
            return 0;
        sound_on(from);
    } else {
        for (i = 0; i < NACT; i++)
            if (&act[i] != a && act[i].orig >= 0 && act[i].snd >= 0 && act[i].src < 2u
                && (!from || act[i].at - from->at < 0x80000000u))
                from = &act[i];
        if (!from || fr_now - from->at < GL_CHORD)
            return 0;
    }
    f = from->mapped;
    t = a->mapped;
    if (f < 0 || f == t)
        return 0;
    dir = t > f ? 1 : -1;
    mask = source_mask() & 0xFFFu;
    for (k = f + dir; k != t; k += dir)
        n += (!mask || (mask >> ((uint32_t)k % 12u) & 1u)) && k + tr_now >= 0 && k + tr_now <= 127;
    if (!n)
        return 0;
    skip = n > GL_MAX ? n - GL_MAX : 0u; /* (a long way: the notes nearest the new one) */
    gl.n = 0;
    for (k = f + dir; k != t; k += dir)
        if ((!mask || (mask >> ((uint32_t)k % 12u) & 1u)) && k + tr_now >= 0 && k + tr_now <= 127) {
            if (skip)
                skip--;
            else
                gl.note[gl.n++] = (uint8_t)(k + tr_now);
        }
    gl.a = a;
    gl.i = 0;
    gl.left = 0;
    gl.vel = (uint8_t)(a->vel * 3u / 4u ? a->vel * 3u / 4u : 1u);
    a->snd = -1;
    return 1;
}

static void gl_run(uint32_t n)           /* with the render, n frames on */
{
    fr_now += n;
    if (!gl.a)
        return;
    if (gl.left > n) {
        gl.left -= n;
        return;
    }
    gl_quiet();
    if (gl.i < gl.n) {
        int32_t note = gl.note[gl.i++];
        if (!act_shared(note, 0)) {      /* (a note already held is not struck over) */
            voice_on(note, gl.vel);
            note_out(0x09u | (0x90u | ch_out()) << 8 | (uint32_t)note << 16 | (uint32_t)gl.vel << 24, gl.a->to);
            gl.cur = (int16_t)note;
            gl_struck++;
        }
        gl.left = (140u - 13u * (gl_speed > GLISS_MAX ? GLISS_MAX : gl_speed)) * 441u / 10u;   /* 127 .. 23 ms a note */
    } else {
        act_t *a = gl.a;
        gl.a = 0;
        sound_on(a);
    }
}

static void in_off(int32_t orig, uint32_t src)
{
    uint32_t i;
    act_in_seq += src;
    for (i = 0; i < NACT; i++)
        if (act[i].orig == orig && act[i].src == src) {
            if (gl.a == &act[i]) {       /* let go in its run: the run ends */
                gl_quiet();
                gl.a = 0;
            }
            sound_off(&act[i]);
            act[i].orig = -1;
        }
}

static void in_on(int32_t orig, uint32_t vel, uint32_t to, uint32_t src)
{
    uint32_t i;
    in_off(orig, src);
    for (i = 0; i < NACT; i++)
        if (act[i].orig < 0) {
            act[i].orig = (int16_t)orig;
            act[i].src = (uint8_t)src;   /* (act_map goes by it) */
            act[i].snd = -1;
            memset(act[i].xs, 0xFF, sizeof act[i].xs);
            act_map(&act[i]);
            act[i].vel = (uint8_t)vel;
            act[i].to = (uint8_t)to;
            act[i].at = fr_now;
            act[i].ry = 0;
            act[i].ry_left = 0;
            if (RY_MODE() && src < 2u)  /* (a pulsing mode: it sounds at its next pulse) */
                return;
            if (!gl_start(&act[i]))
                sound_on(&act[i]);
            return;
        }
}

static void in_remap(void)               /* the harmony or the mapping changed: held notes move (Interrupt) */
{
    uint32_t i, x, moved = 0;
    for (i = 0; i < NACT; i++) {         /* first every note that moves ends .. */
        act_t was, now;
        int same;
        if (act[i].orig < 0)
            continue;
        was = act[i];
        act_map(&act[i]);
        if (gl.a == &act[i])             /* (a run's end moves with the harmony; it sounds when the run gets there) */
            continue;
#define SND_OF(m) ((m) < 0 || (m) + tr_now < 0 || (m) + tr_now > 127 ? -1 : (m) + tr_now)
        if (RY_MODE() && act[i].src < 2u) {   /* a pulsing mode: a note held from another mode ends, and so does a
                                                * pulse whose note is another now; the next pulse is the new note */
            if (was.snd >= 0 && (!was.ry || was.snd != SND_OF(act[i].mapped))) {
                sound_off(&act[i]);
                act[i].ry = 0;
                act[i].ry_left = 0;
            }
            continue;
        }
        same = act[i].mapped == was.mapped && was.snd == SND_OF(act[i].mapped);
        for (x = 0; x < BLK_MAX - 1u; x++)
            same = same && act[i].xm[x] == was.xm[x] && was.xs[x] == SND_OF(act[i].xm[x]);
#undef SND_OF
        if (same)
            continue;                    /* (the same notes still: nothing to move) */
        now = act[i];
        act[i] = was;
        sound_off(&act[i]);
        now.snd = -1;
        memset(now.xs, 0xFF, sizeof now.xs);
        act[i] = now;
        moved |= 1u << i;
    }
    for (i = 0; i < NACT; i++)           /* .. then they begin where they are now: over MIDI the note-offs lead */
        if (moved >> i & 1u)
            sound_on(&act[i]);
}

/* RHYTHMICON and GENERATORS (issue #56; K2, after BLOCK). A held key does not sound steadily: it pulses by itself,
 * at a rate its place on the keyboard gives, and every key held pulses against the one cycle, whenever it was
 * pressed, so two keys are a resultant and more are a polyrhythm of as many generators as fingers.
 *   RHYTHMICON  (after Cowell and Theremin's instrument, its behaviour only): the cycle is the bar. Middle C sounds
 *               once in it, the key above twice, the n-th key from middle C n times, evenly. The keys under middle
 *               C divide: the first once every two bars, the next every three.
 *   GENERATORS  (Schillinger's word): a key sounds every n units, the unit the note value the arp's rate is set
 *               to; middle C on every unit, the key above on every second. The units are counted from the clock's
 *               start, so the keys held go round against the bar. The keys under middle C as above.
 * The notes are the harmony's (map_note) or, in the two HARMONICS modes, the root's harmonics. A pulse lasts the
 * arp's GATE of its own interval. The clock is the one everything goes by: PLAY's when it runs, and the same clock
 * at the tempo when it does not. Twelve pulses at most sound at once (RY_VOICES): a key past them waits. A key let
 * go ends its pulse; a change of mode or of harmony ends a pulse whose note is no longer the key's (in_remap).
 * Notes from MIDI in pulse as the keys do; the sequencer's steps sound as written. All in the audio interrupt. */
#define RY_VOICES 12u
#define RY_SUB 256u                      /* the clock's place is counted in this many parts of a tick (32-bit sums: the
                                          * device's toolchain has no 64-bit division) */
static uint32_t ry_prev;                 /* the clock's place in the cycle at the last block's end */
static uint32_t ry_cyc, ry_unit;         /* cycles and units since the clock's start */
static uint8_t ry_start = 1;             /* the clock was started: this block's place is a first */
static uint32_t ry_struck, ry_waited;    /* (the tests) pulses struck, and pulses left out for want of a voice */

static void ry_tune(void);
/* n frames; the clock's tick in the bar and how far it is toward the next (of CLK_FULL); the bar in ticks */
static void ry_block(uint32_t n, uint32_t tick, uint32_t acc, uint32_t bar, uint32_t bpm)
{
    const uint32_t sub = acc / (CLK_FULL / RY_SUB), place = tick * RY_SUB + (sub < RY_SUB ? sub : RY_SUB - 1u);
    const uint32_t cycle = bar * RY_SUB, unit = (CLK_PPQ >> (set.arp_rate & 3u)) * RY_SUB;
    const uint32_t tick_fr = bpm ? CLK_FULL / (bpm * CLK_PPQ) : 0u;   /* a tick in frames */
    const int wrap = ry_start || place < ry_prev;
    const int edge = wrap || place / unit != ry_prev / unit;
    uint32_t i, on = 0;
    ry_tune();
    if (ry_start)
        ry_cyc = ry_unit = 0;
    else {
        ry_cyc += (uint32_t)wrap;
        ry_unit += (uint32_t)edge;
    }
    ry_start = 0;
    for (i = 0; i < NACT; i++) {
        act_t *a = &act[i];
        if (a->orig < 0 || !a->ry)
            continue;
        if (!RY_MODE()) {                /* (another mode: the note is a held note from here, in_remap's) */
            a->ry = 0;
            a->ry_left = 0;
        } else if (a->ry_left && a->ry_left <= n) {
            sound_off(a);
            a->ry = 0;
            a->ry_left = 0;
        } else if (a->ry_left) {
            a->ry_left -= n;
        }
    }
    if (RY_MODE() && cycle && bpm) {
        for (i = 0; i < NACT; i++)
            on += act[i].orig >= 0 && act[i].snd >= 0;
        for (i = 0; i < NACT; i++) {
            act_t *a = &act[i];
            const int32_t k = a->orig - 59;      /* 1: middle C */
            uint32_t span;                       /* the pulse's interval, in parts of a tick */
            int fire;
            if (a->orig < 0 || a->src >= 2u)
                continue;
            if (k < 1) {                         /* under middle C: once in 2 - k cycles */
                fire = wrap && ry_cyc % (uint32_t)(2 - k) == 0u;
                span = cycle * (uint32_t)(2 - k);
            } else if (RY_UNITS()) {
                fire = edge && ry_unit % (uint32_t)k == 0u;
                span = unit * (uint32_t)k;
            } else {
                fire = wrap || place * (uint32_t)k / cycle != ry_prev * (uint32_t)k / cycle;
                span = cycle / (uint32_t)k;
            }
            if (!fire)
                continue;
            if (a->snd >= 0) {
                sound_off(a);
                on--;
            }
            a->ry = 0;
            a->ry_left = 0;
            act_map(a);
            if (a->mapped < 0)
                continue;
            if (on >= RY_VOICES) {
                ry_waited++;
                continue;
            }
            sound_on(a);
            if (a->snd < 0)
                continue;
            on++;
            ry_struck++;
            a->ry = 1;
            a->ry_left = set.arp_gate >= 100u ? 0u : span / RY_SUB * tick_fr / 100u * set.arp_gate
                                                     + span % RY_SUB * tick_fr / RY_SUB * set.arp_gate / 100u;
            if (set.arp_gate < 100u && a->ry_left < n)
                a->ry_left = n;                  /* (a block of audio at the least) */
        }
    }
    ry_prev = place;
}

/* .. and the keys' tuning: the host's bent keys as ever, or in a HARMONICS mode the root's harmonics (RY_BENT), for
 * every part. Given to the engines when it changes. */
static uint8_t ry_tuned = 0xFF;          /* 0: the host's; 1 + root: that root's harmonics */
static void ry_tune(void)
{
    const uint8_t want = (uint8_t)(RY_HARM() ? 1u + ry_root() : 0u);
    uint32_t i;
    static uint8_t seq;
    if (want == ry_tuned && seq == hs_tune_seq)
        return;
    seq = hs_tune_seq;
    ry_tuned = want;
    for (i = 0; i < 12u; i++) {
        const int32_t t = want ? RY_BENT[(i + 12u - (want - 1u)) % 12u] : hs_tune[i];
        sa_synth_tune(i, t);
#if EN_ANALOG
        an_tune(i, t);
#endif
    }
}

#define EVQ 32u
static volatile uint32_t ev_w, ev_r;
static uint16_t ev_q[EVQ];               /* the keys: the note before mapping | vel << 8; vel 0 = off */

static void ev_push(int32_t note, uint32_t vel)   /* main loop */
{
    if (note < 0 || note > 127 || ev_w - ev_r >= EVQ)
        return;
    ev_q[ev_w % EVQ] = (uint16_t)((uint32_t)note | vel << 8);
    ev_w++;
}

/* ----------------------------------------------------------- the beat --- */
/* One clock (clock.h) for everything that keeps time: the accompaniment, the arp, PLAY's light (beat_run, below). */
static clk_t clk;
static volatile uint32_t clk_beat_at;    /* plat_ms() at the last beat: PLAY's light */
/* A polyrhythm: the bar on another grid. The bar keeps its length and the patterns keep theirs; at n over m the
 * bar's beats become n for every m (4/4 at 3/2: six beats in the bar's time), each with the style's own steps, and
 * the patterns are put on them in one of two ways (PF_*). EVEN: by beats, each new beat playing the whole of one beat
 * of the pattern, its steps evenly spaced (accomp.h, acc_poly_step). SNAPPED: by steps, every hit moved to the step
 * of the new grid nearest where it was, which leaves even notes uneven (accomp.h, acc_regrid; hits that meet become
 * one). The new grid is counted by a second count of the clock (clock.h, clk_rate_t) set again at every bar line, so
 * the downbeat is exact and nothing drifts; where the bar does not hold a whole number of the new steps (4/4 at
 * 4/5) the last is cut short by the bar line. Slower to faster. What goes on the new grid: everything (the whole
 * accompaniment, the arp, PLAY's light), or only the drums, the drums and the chords, or the bass, the rest staying
 * on the plain grid. A change of either waits for the next bar, and every layer starts its pattern again there. */
static const uint8_t POLY[][2] = {{1, 2}, {2, 3}, {3, 4}, {4, 5}, {7, 8}, {1, 1}, {8, 7}, {5, 4}, {4, 3}, {3, 2},
                                  {5, 3}, {7, 4}, {2, 1}};
#define NPOLY (sizeof POLY / sizeof POLY[0])
#define POLY_ONE 5u                      /* 1/1 */
enum { PT_ALL, PT_DRUMS, PT_DRUMS_CHORDS, PT_BASS, PT_N };
enum { PF_EVEN, PF_SNAPPED, PF_N };
static clk_rate_t poly;
static volatile uint8_t poly_want = POLY_ONE, ptgt_want;   /* main loop: set.acc_ratio, set.acc_ptgt */
static uint8_t poly_now = POLY_ONE, ptgt_now;              /* in effect */
static volatile uint8_t pfeel_want;      /* main loop: set.acc_pfeel */
static uint8_t pfeel_now;
static uint32_t rg_off, rg_even, rg_r, rg_bpm, rg_blk, rg_cnt, rg_barcnt;   /* (the tests: EVEN's steps out of their block, and counted) */
static uint8_t rg_next;                  /* the bar's steps already sounded by the layers on the new grid */
static uint32_t rg_late, rg_short, rg_down, rg_steps, rg_bars;   /* (the tests, below) */
static uint32_t rg_frames, rg_bar_frames;

static const uint8_t PT_LAYERS[PT_N] = {ACC_L_ALL, ACC_L_DRUM, ACC_L_DRUM | ACC_L_CHORD, ACC_L_BASS};
static uint32_t poly_layers(void)        /* the accompaniment's layers that go on the new grid */
{
    return poly_now == POLY_ONE ? 0u : PT_LAYERS[ptgt_now % PT_N];
}
/* A bar of another length, in the style's beats (a metre: 7, 5). Over everything, the bar is simply that long: the
 * clock's bar, the patterns, PLAY's light. Over some layers only (the drums, the drums and chords, the bass), those
 * go round at that length against the rest at the style's own, and all meet again after the least common multiple
 * of the two (a polymetre); the clock's bar, where changes take effect and a polyrhythm's grid is set again, is then
 * the style's. A shorter bar leaves off the pattern's end, a longer one goes on from the bar's start (accomp.h,
 * acc_set_bar). A change waits for the next bar line, and every layer starts there together. With a polyrhythm as
 * well, the layers on the new grid are put on it as the polyrhythm is made (EVEN or SNAPPED), their own bar lines
 * among the rest. */
static volatile uint8_t meter_want, mtgt_want;   /* main loop: set.acc_meter in eighths (meter8_of), set.acc_mtgt */
static uint8_t meter_now, mtgt_now;              /* in effect: the bar in eighths (0: the style's own), and what has it */
static volatile uint32_t clk_bar_at;     /* plat_ms() at the last bar line: PLAY's light stays on longer for beat 1 */
static uint32_t arp_on_step, arp_off_step;   /* (the tests) */
static uint8_t acc_running;              /* the accompaniment sounds (below) */

/* ------------------------------------------------------------------ arp --- */
/* ARP: the held keys' notes one at a time through one to three octaves, a quarter to a thirty-second each at the
 * host's tempo (ARP held: K1 the pattern, K2 the octaves, K3 the rate). ARP again latches: the notes go on after
 * the keys are let go, and the next key pressed with none held starts a new set. The main loop keeps the notes
 * (mapped) in one of two lists and points at the finished one; the audio interrupt counts frames.
 * The pattern (issue #14) is the order the list's places are taken in, a place being a note in one of the octaves,
 * lowest first: UP, from the bottom to the top and round; DOWN, from the top; UP DOWN, up and back down with the
 * top and the bottom played once each; UP DOWN ENDS, the same with the top and the bottom played twice; RANDOM, any
 * place but the one just played; AS PLAYED, the notes in the order their keys went down (the list is kept in that
 * order), octave by octave. */
/* The arp's notes (issues #4, #54; strudel-scalenav's .arp() over the scale, the voicing, the closed chord, and the
 * thirds): the held keys', or the harmony's own, with nothing held: the SCALE from its root, the chord's VOICING as
 * the host holds it (none carried: the chord closed), the chord CLOSED from its root, or four THIRDS through the
 * scale from the chord's root (the scale's with no chord). The roots sound within a tritone of middle C, as in the
 * key modes. With the harmony's notes the arp runs from ARP on to ARP off, the list following the harmony as it
 * changes, and the keys play by hand over it. */
enum { ARPS_KEYS, ARPS_SCALE, ARPS_VOICING, ARPS_CLOSED, ARPS_THIRDS, ARPS_N };
static const char *const ARPS_NAME[ARPS_N] = {"KEYS", "SCALE", "VOICING", "CLOSED", "THIRDS"};
#define ARP_MAX NKEYS
static uint8_t arp_list[2][ARP_MAX], arp_len[2];
static volatile uint8_t arp_cur, arp_on;
static uint32_t arp_idx, arp_steps, arp_rng = 0x2545F491u, arp_last;
static int32_t arp_note = -1;
static const char *const ARP_MODE_NAME[ARP_NMODE] = {"UP", "DOWN", "UP DOWN", "UP DOWN ENDS", "RANDOM", "AS PLAYED",
                                                     "EACH TWICE", "0 2 1 3", "0 1 0 2", "0 3 1 2",
                                                     "YOUR OWN"};
/* The index patterns (issue #4): places in the list, lowest first, as the pattern's name spells them; a place past
 * the list's end wraps round it. */
#define ARP_IDX_LEN 4u
static const uint8_t ARP_IDX[3][ARP_IDX_LEN] = {{0, 2, 1, 3}, {0, 1, 0, 2}, {0, 3, 1, 2}};

/* YOUR OWN (issue #4): a string of places the player entered (ARP held, REC; the white keys 01 to 08; SEL a rest),
 * kept with the settings. Empty: as UP. */
#define ARP_REST 0xFFu
static uint32_t arp_own_len(void)
{
    uint32_t n = 0;
    while (n < ARP_OWN_MAX && set.arp_own[n] >= 1u && set.arp_own[n] <= 9u)
        n++;
    return n;
}
static uint32_t arp_period(uint32_t mode, uint32_t total)   /* the steps after which the pattern comes round */
{
    if (mode == ARP_OWN && arp_own_len())
        return arp_own_len();
    return total < 2u ? 1u : mode == ARP_UPDOWN ? 2u * total - 2u
        : mode == ARP_UPDOWN_ENDS || mode == ARP_TWICE ? 2u * total : mode >= ARP_IDX0 ? ARP_IDX_LEN : total;
}

/* the place of the arp's step idx in a list of `total` places, by the pattern (arp_idx counts the steps) */
static uint32_t arp_place(uint32_t mode, uint32_t idx, uint32_t total)
{
    uint32_t q, per;
    if (mode == ARP_OWN && (per = arp_own_len()) != 0u) {
        q = set.arp_own[idx % per];
        return q == 9u ? ARP_REST : (q - 1u) % (total ? total : 1u);
    }
    if (total < 2u)
        return 0;
    switch (mode) {
    case ARP_DOWN:
        return total - 1u - idx % total;
    case ARP_UPDOWN:
        per = 2u * total - 2u;
        q = idx % per;
        return q < total ? q : per - q;
    case ARP_UPDOWN_ENDS:
        q = idx % (2u * total);
        return q < total ? q : 2u * total - 1u - q;
    case ARP_RANDOM:
        arp_rng ^= arp_rng << 13;
        arp_rng ^= arp_rng >> 17;
        arp_rng ^= arp_rng << 5;
        q = arp_rng % (total - 1u);      /* one of the others */
        return q >= arp_last % total ? q + 1u : q;
    case ARP_TWICE:                      /* upward, each note twice (the stock FM-1's seventh pattern) */
        return idx % (2u * total) / 2u;
    case ARP_IDX0:
    case ARP_IDX1:
    case ARP_IDX2:
        return ARP_IDX[mode - ARP_IDX0][idx % ARP_IDX_LEN] % total;
    default:
        return idx % total;
    }
}
static uint8_t arp_going;                /* it has notes to play: the beat clock steps it */
static uint8_t arp_at;                   /* (the tests: the place last played) */

static void arp_set(const uint8_t *notes, uint32_t n)   /* main loop: ascending notes */
{
    uint32_t i, w = !arp_cur;
    for (i = 0; i < n && i < ARP_MAX; i++)
        arp_list[w][i] = notes[i];
    arp_len[w] = (uint8_t)i;
    arp_cur = (uint8_t)w;
}

static uint32_t arp_off_in, arp_late_in; /* frames of audio until the note ends (0: at the next), and until a step
                                          * the swing holds back is played (0: none waiting) */
static uint32_t arp_gate_fr, arp_late_fr;   /* (the tests: the last note's length and the last hold, in frames) */
static void arp_stop(void)
{
    arp_off_in = 0;
    if (arp_note >= 0) {
        if (!act_shared(arp_note, 0))
            voice_off(arp_note);
        note_out(0x08u | 0x80u << 8 | (uint32_t)arp_note << 16, TO_USB | TO_BLE);
        arp_note = -1;
    }
}

/* Before the clock is advanced: 1 when the arp starts now from nothing (with no accompaniment running the clock
 * then starts with it, so its first note sounds at once). */
static int arp_ready(void)
{
    if (!arp_on || !arp_len[arp_cur]) {
        arp_stop();
        arp_idx = 0;
        arp_going = 0;
        return 0;
    }
    if (arp_going)
        return 0;
    arp_going = 1;
    return 1;
}

/* A tick of the beat clock. A step is a quarter (24 ticks) to a thirty-second (3), on the clock's own grid: with the
 * accompaniment running an arp begun in the middle of a bar waits for the next step of its rate. The rates are
 * straight ones whatever the style: against a style in triplets (SWING, twelve steps a bar) the arp's eighths and
 * sixteenths meet the accompaniment on the beats and run straight between them.
 * The gate (ARP held, K4) is how much of its step a note lasts: 20 to 100 %, 50 as made; at 100 it lasts until the
 * next note. The swing (ARP held, SELECT) is where the second of each two steps falls between the first and the
 * next first: 50 % straight, 67 a triplet, to 75. Both are counted in frames of audio from the step (arp_frames),
 * a tick being too coarse for a thirty-second's. */
static void arp_strike(uint32_t step_fr)
{
    uint32_t cur = arp_cur, len = arp_len[cur], total = len * set.arp_oct;
    arp_stop();
    if (!len)
        return;
    {
        uint32_t mode = set.arp_mode, at, per = arp_period(mode, total);
        arp_idx %= per;                  /* (the list may have grown or shrunk: it goes on from where it is) */
        at = arp_place(mode, arp_idx, total);
        arp_idx = (arp_idx + 1u) % per;
        if (at == ARP_REST) {            /* a rest in a pattern of the player's own */
            arp_steps++;
            arp_note = -1;
            return;
        }
        arp_last = at;
        arp_note = arp_list[cur][at % len] + 12 * (int32_t)(at / len);
        if (arp_note > 127)
            arp_note = arp_list[cur][at % len];
        arp_note += tr_now;              /* (the transpose, as for a key: issue #45) */
        arp_at = (uint8_t)at;
    }
    arp_steps++;
    if (arp_note < 0 || arp_note > 127) {    /* moved out of range: a rest */
        arp_note = -1;
        return;
    }
    voice_on(arp_note, 100);
    note_out(0x09u | 0x90u << 8 | (uint32_t)arp_note << 16 | 100u << 24, TO_USB | TO_BLE);
    arp_gate_fr = set.arp_gate >= 100u ? 0u : step_fr * set.arp_gate / 100u;
    arp_off_in = arp_gate_fr;
}

static uint32_t arp_step_fr;             /* the step's length in frames, as the tick that began it had it */
static void arp_frames(uint32_t n)       /* a block of audio, before the clock's ticks in it */
{
    if (arp_off_in) {
        if (arp_off_in > n)
            arp_off_in -= n;
        else
            arp_stop();
    }
    if (arp_late_in) {
        if (arp_late_in > n) {
            arp_late_in -= n;
        } else {
            arp_late_in = 0;
            if (arp_going)
                arp_strike(arp_step_fr);
        }
    }
}

/* tick_fr: a tick's length in frames, by the clock the tick is of */
static void arp_tick(uint32_t t, int acc_stepped, uint32_t tick_fr)
{
    uint32_t step = CLK_PPQ >> set.arp_rate;
    if (!arp_going || !arp_len[arp_cur]) {
        arp_late_in = 0;
        return;
    }
    if (t % step == 0) {
        if (acc_stepped)
            arp_on_step++;
        else if (acc_running)
            arp_off_step++;
        arp_step_fr = step * tick_fr;
        if (set.arp_swing > 50u && t / step % 2u) {   /* the second of two: held back */
            arp_late_fr = arp_late_in = arp_step_fr * (set.arp_swing - 50u) / 50u;
            if (arp_late_in)
                return;
        }
        arp_late_in = 0;
        arp_strike(arp_step_fr);
    }
}

/* ------------------------------------------------------------ sequencer --- */
/* SEQ twice: sixteen patterns of up to sixteen steps (issue #43), each step a note or a rest, played on the player's
 * part while PLAY runs. A step keeps the note its key gave, before the mapping, and goes through the mapping when
 * it plays (in_on, as a key pressed then): so a pattern is always in the ensemble's harmony, and with INTERRUPT on
 * a step still sounding when the harmony changes moves with it. The steps are counted from the clock's start, the
 * bar's first beat, on the clock the arp goes by: a pattern starts with PLAY, in phase with the accompaniment, and
 * stays there; one of another length than the bar goes round against it. The main loop writes the steps (bytes
 * the render reads as they are). */
static uint32_t sq_pos;                  /* steps since the clock's start */
static int16_t sq_note = -1;             /* the step's note sounding (as kept: before the mapping), or -1 */
static uint32_t sq_off_in;               /* frames until it ends (0: at the next step) */
static volatile uint8_t sq_at;           /* the step last played (the page, the keys' lights) */
static uint32_t sq_struck;               /* (the tests) steps' notes struck */

static uint32_t sq_len(void)
{
    uint32_t n = set.sq.len[set.sq.pat % SQ_NPAT];
    return n >= 1u && n <= SQ_NSTEP ? n : SQ_NSTEP;
}

static void sq_quiet(void)
{
    if (sq_note >= 0) {
        in_off(sq_note, 2);
        sq_note = -1;
    }
    sq_off_in = 0;
}

static void sq_frames(uint32_t n)        /* a block of audio, before the clock's ticks in it */
{
    if (!acc_running || set.sq.mode == SQ_OFF) {
        sq_quiet();
    } else if (sq_off_in) {
        if (sq_off_in > n)
            sq_off_in -= n;
        else
            sq_quiet();
    }
}

static void sq_tick(uint32_t t, uint32_t tick_fr)   /* a tick of the clock the arp goes by */
{
    uint32_t step = CLK_PPQ >> (set.sq.rate & 3u), at, v;
    if (t % step)
        return;
    at = sq_pos++ % sq_len();
    if (!acc_running || set.sq.mode == SQ_OFF)
        return;
    sq_quiet();
    sq_at = (uint8_t)at;
    v = set.sq.note[set.sq.pat % SQ_NPAT][at];
    if (!v || v > 128u)
        return;                          /* a rest */
    sq_note = (int16_t)(v - 1u);
    in_on(sq_note, 100, TO_USB | TO_BLE, 2);
    sq_struck++;
    sq_off_in = set.sq.gate >= 100u ? 0u : step * tick_fr * set.sq.gate / 100u;
}

/* --------------------------------------------------------- melody maker --- */
/* A Gregorian chant on the player's part while PLAY runs (issue #59). The chants are scale degrees counted from the
 * final (chants.inc); the ensemble's scale, whichever it is, gives the notes: not through the keys' mapping, so the
 * contour is the chant's: a step of the melody is a step of the scale, whatever the scale, so no two notes of it are
 * ever made one and none turns round. In a scale of six notes seven steps are an octave and a tone more, and in one
 * of eight a tone less. The final is a scale tone near the one it is sung on and as many
 * scale tones over that as K1 says (ch_note has where it goes in another scale). A note sounding when the harmony changes moves with it as a held
 * key does; the next is of the new scale anyway. */
static const struct { const char *name; uint8_t own, mode; const char *tune, *sung; } CHANT[] = {
#include "chants.inc"
};
#define CHANT_N (sizeof CHANT / sizeof CHANT[0])
static uint8_t ch_now = 0xFF;            /* the chant playing (0xFF: none; it begins on a bar line) */
static uint32_t ch_pos;                  /* .. and its next step */
static volatile uint8_t ch_at = 0xFF;    /* the step last played (the page) */
static int16_t ch_deg = -1;              /* the note sounding, as its orig, or -1 */
static uint32_t ch_off_in;               /* frames until it ends (0: at the next note or rest) */
static uint32_t ch_struck;               /* (the tests) */
/* As it is sung: a note has the loudness, the tremble, and (QUANTIZE OFF) the length that the chant's signs and words
 * give it (chants.inc, `sung`), in quarters of a step; a phrase begins on a beat, whatever the one before came to. */
static const uint8_t CH_LEN[5] = {2, 3, 4, 6, 8}, CH_VEL[3] = {72, 94, 118};
static uint8_t ch_shake;                 /* a quilisma: the notes its tremble still has (the tone under it, and it again) */
static uint32_t ch_shake_in, ch_shake_fr, ch_shakes;   /* .. frames to the next, and each lasts; how many (the tests) */
static uint8_t ch_free, ch_breath;       /* playing so; a breath: the next note waits for a beat */
static uint32_t ch_tk, ch_due;           /* ticks since the phrase began, and quarters of a step to its next note */

static int ch_on_chord(void) { return set.ch.follow == CHF_CHORD && (hs_chord & 0xFFFu); }
static uint32_t ch_rate(void) { return set.ch.rate ? (set.ch.rate - 1u) & 3u : 1u; }
static uint32_t ch_gate(void) { return set.ch.gate ? set.ch.gate : 90u; }
static int lead_alone(void) { return set.sq.mode == SQ_ALONE || set.ch.mode == SQ_ALONE; }

static uint32_t ch_scale(uint32_t *n)    /* the scale's notes, and how many */
{
    uint32_t m = hs_scale & 0xFFFu, k = 0, i;
    if (!m)
        m = 0xAB5u;
    for (i = 0; i < 12u; i++)
        k += m >> i & 1u;
    *n = k;
    return m;
}

static int32_t ch_tone(int32_t white, int32_t n)   /* a degree of seven, from the root: which tone of a scale of n */
{
    const int32_t d = (white % 7 + 7) % 7;
    return (white - d) / 7 * n + (d * n * 2 + 7) / 14;
}

static int32_t ch_walk(uint32_t m, int32_t v, int32_t k)   /* k tones of the scale up (down) from v, one of them */
{
    const int32_t by = k < 0 ? -1 : 1;
    for (; k; k -= by)
        do
            v += by;
        while (v >= 0 && v < 128 && !(m >> (uint32_t)(v % 12) & 1u));
    return v;
}

static int ch_rootless(void)             /* a mode of limited transposition: the same notes from some other of its notes */
{
    uint32_t n, k;
    const uint32_t m = ch_scale(&n);
    for (k = 1; k < 12u; k++)
        if (((m << k | m >> (12u - k)) & 0xFFFu) == m)
            return 1;
    return 0;
}

/* How unlike itself the chant is with its final on v, of the scale: for each of its notes, the semitones its distance
 * from the final is out from what it is as sung (among the white notes, the final on `sung`), together. 0: exact. */
static uint32_t ch_unlike(uint32_t m, int32_t v, int32_t sung)
{
    const char *c = CHANT[set.ch.tune % CHANT_N].tune;
    uint8_t times[26] = {0};
    uint32_t i, sum = 0;
    for (; *c; c++)
        if (*c >= 'a')
            times[*c - 'a']++;
    for (i = 0; i < 26u; i++)
        if (times[i]) {
            const int32_t k = (int32_t)i - ('h' - 'a');
            const int32_t d = (ch_walk(m, v, k) - v) - (ch_walk(0xAB5u, sung, k) - sung);
            sum += times[i] * (uint32_t)(d < 0 ? -d : d);
        }
    return sum;
}

/* The final stays where it is sung, D 4, E 4, F 4, or G 4, or on the scale's nearest note to that (of two as near, the one
 * with which the chant is more like itself: ch_unlike),
 * and the melody goes up and down the scale from there: a new scale changes the notes it must and the melody does not
 * leap. With TRANSPOSE (SEL) the final keeps its place counted from the scale's root instead, and the chant moves with
 * the root; a mode of limited transposition has no root to go with, so there the final stays. With CHORD ROOT it is the
 * chord's root, the one nearest the sung note (of two, the lower), be it in the scale or not, and the melody is the
 * scale's tones from there; with no chord the final stays. K1 puts it on another tone of the scale in each of them. */
static int32_t ch_note(int32_t deg)      /* a degree from the final: its note now, or -1 */
{
    static const uint8_t HOME[5] = {60, 62, 64, 65, 67};
    uint32_t n;
    const uint32_t m = ch_scale(&n), root = hs_sroot % 12u;
    const int32_t own = CHANT[set.ch.tune % CHANT_N].own, up = (int32_t)(set.ch.start % n);
    int32_t fin, v, d = 0;
    if (set.ch.follow == CHF_SCALE && !ch_rootless()) {
        int32_t sh = 0;
        fin = degree_note(ch_tone(own, (int32_t)n) + up, m, root, 1);
        while (fin + sh > 67)            /* the final from G sharp 3 to G 4 */
            sh -= 12;
        v = degree_note(ch_tone(own, (int32_t)n) + up + deg, m, root, 1);
        v = v < 0 ? -1 : v + sh + 12 * set.ch.oct;
        return v < 0 || v > 127 ? -1 : v;
    }
    fin = HOME[own % 5];
    while (d < 6 && !(m >> (uint32_t)((fin - d) % 12) & 1u) && !(m >> (uint32_t)((fin + d) % 12) & 1u))
        d++;
    if (ch_on_chord())
        fin += (int32_t)((hs_croot % 12u + 18u - (uint32_t)fin % 12u) % 12u) - 6;
    else if (!(m >> (uint32_t)((fin - d) % 12) & 1u))
        fin += d;
    else if (d && m >> (uint32_t)((fin + d) % 12) & 1u && ch_unlike(m, fin + d, fin) < ch_unlike(m, fin - d, fin))
        fin += d;                        /* two as near: the one round which the melody is more like itself */
    else
        fin -= d;
    if (up)
        fin = ch_walk(m, fin, up);
    while (up && fin > 68)
        fin -= 12;
    v = ch_walk(m, fin, deg) + 12 * set.ch.oct;
    return v < 0 || v > 127 ? -1 : v;
}

static void ch_quiet(void)
{
    if (ch_deg >= 0) {
        in_off(ch_deg, 3);
        ch_deg = -1;
    }
    ch_off_in = 0;
    ch_shake = 0;
}

static uint32_t ch_sung(uint32_t pos)    /* what the note at that step of the tune has beside its pitch */
{
    uint32_t i, k = 0;
    for (i = 0; i < pos; i++)
        k += CHANT[ch_now].tune[i] >= 'a';
    return (uint32_t)(CHANT[ch_now].sung[k] - '0');
}

static void ch_strike(uint32_t pos, uint32_t how, uint32_t fr)   /* fr: the frames it has, for a tremble */
{
    ch_at = (uint8_t)pos;
    ch_deg = (int16_t)(CH_ORIG + CHANT[ch_now].tune[pos] - 'h');
    in_on(ch_deg, CH_VEL[how % 3u], TO_USB | TO_BLE, 3);
    ch_struck++;
    if (how >= 15u) {
        ch_shake = 2;
        ch_shake_in = ch_shake_fr = fr / 3u;
        ch_shakes++;
    }
}

static void ch_trembles(uint32_t n)
{
    if (!ch_shake || ch_deg < 0)
        return;
    if (ch_shake_in > n) {
        ch_shake_in -= n;
        return;
    }
    in_off(ch_deg, 3);
    ch_deg = (int16_t)(ch_deg + (ch_shake == 2u ? -1 : 1));
    in_on(ch_deg, CH_VEL[0], TO_USB | TO_BLE, 3);
    ch_shake--;
    ch_shake_in = ch_shake_fr;
}

static void ch_frames(uint32_t n)        /* a block of audio, before the clock's ticks in it */
{
    if (!acc_running || set.ch.mode == SQ_OFF) {
        ch_quiet();
        ch_now = ch_at = 0xFF;
    } else {
        ch_trembles(n);
        if (ch_off_in > n)
            ch_off_in -= n;
        else if (ch_off_in)
            ch_quiet();
    }
}

static void ch_sing(uint32_t t, uint32_t tick_fr)
{
    const uint32_t step = CLK_PPQ >> ch_rate();
    const char *const tn = CHANT[ch_now].tune;
    uint32_t k, len, pc;
    if (!ch_free) {                      /* from the grid: in on the next beat */
        ch_free = ch_breath = 1;
    }
    ch_tk++;
    if (ch_breath) {
        if (t % CLK_PPQ)
            return;
        ch_breath = 0;
        ch_tk = ch_due = 0;
    }
    if (ch_tk * 4u < ch_due * step)
        return;
    while (tn[ch_pos] == '-')
        ch_pos++;
    if (!tn[ch_pos])
        ch_pos = 0;
    ch_quiet();
    if (tn[ch_pos] == '.') {
        while (tn[ch_pos] == '.')
            ch_pos++;
        if (!tn[ch_pos])
            ch_pos = 0;
        ch_breath = 1;
        return;
    }
    k = ch_sung(ch_pos);
    len = CH_LEN[k % 15u / 3u];
    ch_strike(ch_pos, k, len * step * tick_fr / 4u);
    ch_pos++;
    ch_due += len;
    pc = len > 4u ? (len - 4u) * 25u + ch_gate() : ch_gate() * len / 4u;   /* (the gate is of the last step) */
    ch_off_in = ch_gate() >= 100u ? 0u : pc * step / 5u * tick_fr / 20u;
}

static void ch_tick(uint32_t t, uint32_t tick_fr)
{
    const uint32_t step = CLK_PPQ >> ch_rate();
    const char *c;
    uint32_t held = 0;
    if (!acc_running || set.ch.mode == SQ_OFF)
        return;
    if (ch_now == 0xFF ? t == 0u : ch_now != set.ch.tune && t % CLK_PPQ == 0u) {   /* begins on a bar line; another
                                                                                    * chosen while it plays, on a beat */
        ch_now = set.ch.tune;
        ch_pos = 0;
        ch_free = 0;
    }
    if (ch_now < CHANT_N && !set.quant) {
        ch_sing(t, tick_fr);
        return;
    }
    ch_free = 0;
    if (ch_now >= CHANT_N || t % step)
        return;
    c = &CHANT[ch_now].tune[ch_pos];
    ch_at = (uint8_t)ch_pos;
    ch_pos = c[1] ? ch_pos + 1u : 0u;
    if (*c == '-')
        return;
    ch_quiet();
    if (*c == '.')
        return;
    while (c[1u + held] == '-')
        held++;
    ch_strike(ch_at, ch_sung(ch_at), step * tick_fr);
    ch_off_in = ch_gate() >= 100u ? 0u : (held * 100u + ch_gate()) * step / 5u * tick_fr / 20u;
}

/* ---------------------------------------------------------- accompaniment --- */
/* PLAY: a bass, chords and drums in the ensemble's harmony (accomp/: the engine and the styles), on the engine's
 * other parts. Stepped in the audio interrupt, as the arp; the main loop asks through the *_want values. Its notes
 * are not mapped (they are made from the harmony) and not sent on. */
extern const acc_style_t ACC_STYLES[];
extern const unsigned ACC_NSTYLES;
extern const acc_style_t ACC_GROOVES[];
extern const unsigned ACC_NGROOVES;
extern const acc_feels_t ACC_GROOVE_FEEL[];
/* .. and one more, made here from two or three numbers: RESULTANT (issue #56; res_build, below); after it the
 * drummers' beats (grooves.inc), last, so that a style kept in the settings keeps its number */
#define NSTYLES (ACC_NSTYLES + 1u + ACC_NGROOVES)
#define STYLE_RES ACC_NSTYLES
static const acc_style_t *style_of(uint32_t i);
extern const acc_pat_t ACC_CHORD_PATS[];
extern const unsigned ACC_NCHORD_PATS;
extern const acc_bass_t ACC_BASSES[];    /* [0] stands for the style's own */
extern const unsigned ACC_NBASSES;
/* The bass's and the chords' sound until the player chooses others (saadet's voices: SOLID BASS, TINE EP). A style
 * has no sounds of its own: changing the style leaves both as they are. */
/* The parts beside each other, % of the level set: the bass in front (the FM-1's small speaker gives little of it),
 * the chords under it, the drums under the kick. By reckoning, not yet by ear. */
static const uint8_t ACC_TRIM[SA_PARTS] = {0, 125, 60};   /* (the drums' own levels: drums.c) */
/* The bass's register, by the octave set (settings acc_boct, PLAY held with K2): its bottom note is the lowest of its
 * pitch class at or above this. saadet's two bass voices (SOLID BASS, SAW BASS) have their carriers at half the
 * note's frequency: they sound an octave under the note played (no voice here has a transpose; measured: note 48
 * gives 65.8 Hz). So octave 1, the default, playing 55..66, sounds G2 to F sharp 3 (98 to 185 Hz) on them, which a
 * small speaker still gives; octave 0 is the octave under (49 to 92 Hz: for a line out), 2 and 3 above. With a
 * bottom note chosen by a key the bass follows the key instead (acc.bottom_bass). */
#define ACC_BASS_LO(o) (43u + 12u * (o))
#define ACC_NBOCT 4u
static acc_t acc;
static volatile uint8_t acc_want, acc_style_want, acc_pat_want;   /* main loop: running; the style; the chord pattern */
static volatile uint8_t acc_move_want;   /* a contour bass's steps */
static volatile uint8_t acc_walk_want;   /* the walking bass's rhythm: ACC_WALK_* */

/* A drum pattern of the player's own (issue #33): up to sixteen steps for each of the drums, kept with the settings
 * (settings_t.dp), eight of them. The one in use plays in place of the style's drums (the style's fill-ins stay):
 * the engine reads its rows as it reads a style's, as text (accomp.h, a->udrum), written out here by the main loop
 * whenever a step, the length, or the choice changes. A row goes round at the pattern's length whatever the bar's,
 * so a pattern of twelve steps drifts against a bar of sixteen. On a style whose grid the pattern's does not fit
 * (sixteenths on a triplet style, triplets on any other) the style's own drums play. */
#define DP_ROWS (DR_N + 3u)              /* the page's rows: the drums, then BASS, CHORDS, and CHAIN */
#define DP_BASS DR_N
#define DP_CHORD (DR_N + 1u)
#define DP_CHAIN (DR_N + 2u)
/* a step of the bass row: a note by what it is in the harmony of the moment, never a pitch */
#define DPB_N 8u
static const char *const DPB_NAME[DPB_N + 1u] = {"NONE", "BOTTOM", "TONE 2", "TONE 3", "TONE 4", "OCTAVE",
                                                 "TONE UNDER", "APPROACH", "NEXT"};
static const char DPB_MARK[DPB_N + 1u] = {' ', '1', '2', '3', '4', '8', 'U', 'A', 'N'};
static const acc_role_t DPB_ROLE[DPB_N + 1u] = {{ACC_REST, 0, 0},  {ACC_CHORD, 0, 0},  {ACC_CHORD, 1, 0},
                                                {ACC_CHORD, 2, 0}, {ACC_CHORD, 3, 0},  {ACC_CHORD, 0, 1},
                                                {ACC_CHORD, -1, 0}, {ACC_APPROACH, -1, 0}, {ACC_TARGET, 0, 0}};
/* every pattern written out as the engine reads it (text rows, and the bass's roles), so the audio interrupt can go
 * from one to the next at a bar line by itself (the chain) */
static char dp_text[DP_NPAT][DR_N + 2u][DP_NSTEP + 1u];   /* (row DR_N: the bass's rhythm; DR_N + 1: the chords') */
static acc_drum_t dp_rows[DP_NPAT][DR_N];
static acc_role_t dp_roles[DP_NPAT][DP_NSTEP];
static acc_bass_t dp_bass[DP_NPAT];
static acc_pat_t dp_chord[DP_NPAT];
static volatile uint8_t dp_use_want, dp_bass_want, dp_chord_want;   /* each: 0 not used, else the pattern + 1 */
static volatile uint8_t dp_chain_n;      /* the chain's length while it is on; 0: off */
static volatile uint8_t dp_chain[DP_NSTEP];
static volatile uint8_t dp_now;          /* audio interrupt: the pattern playing (the chain's, or the one shown) */
static uint32_t dp_len(uint32_t p)
{
    uint32_t l = set.dp.len[p % DP_NPAT];
    return l >= 1u && l <= DP_NSTEP ? l : DP_NSTEP;
}
static uint32_t dp_get(uint32_t p, uint32_t d, uint32_t st)   /* a drum's or the chords' step: 0 none, 1 a hit, 2 an
                                                               * accent; the bass's: 0 none, else its note 1..DPB_N;
                                                               * the chain's: 0 none, else a pattern 1.. */
{
    uint32_t v;
    p %= DP_NPAT;
    st %= DP_NSTEP;
    if (d == DP_CHAIN)
        return set.dq.chain[st] <= DP_NPAT ? set.dq.chain[st] : 0u;
    if (d == DP_BASS)
        return set.dq.bass[p][st] <= DPB_N ? set.dq.bass[p][st] : 0u;
    v = (d == DP_CHORD ? set.dq.chord[p][st >> 2] : set.dp.step[p][d % DR_N][st >> 2]) >> (2u * (st & 3u)) & 3u;
    return v > 2u ? 2u : v;
}
static void dp_put(uint32_t p, uint32_t d, uint32_t st, uint32_t v)
{
    uint8_t *b;
    p %= DP_NPAT;
    st %= DP_NSTEP;
    if (d == DP_CHAIN) {
        set.dq.chain[st] = (uint8_t)v;
        return;
    }
    if (d == DP_BASS) {
        set.dq.bass[p][st] = (uint8_t)v;
        return;
    }
    b = d == DP_CHORD ? &set.dq.chord[p][st >> 2] : &set.dp.step[p][d % DR_N][st >> 2];
    *b = (uint8_t)((*b & ~(3u << (2u * (st & 3u)))) | (v & 3u) << (2u * (st & 3u)));
}
static uint32_t dp_chain_len(void)       /* the chain's patterns, to the first empty place */
{
    uint32_t n = 0;
    while (n < DP_NSTEP && set.dq.chain[n] >= 1u && set.dq.chain[n] <= DP_NPAT)
        n++;
    return n;
}
/* RESULTANT (issue #56): a style made from two or three numbers. Each generator attacks on every so many units;
 * the rhythm is all their attacks together (acc_resultant: plain, or with fractioning). The bass and the chords
 * take the attacks strictly in turn, the bass first: a bass note, then the chord, each lasting until the other
 * (acc_t.turn); where the attacks are an odd number the turns come out even after two rounds, so the rows are
 * written two rounds long. The drums: the first generator on the kick, the second on the rim, a third on the
 * closed hat, an attack that two share accented in both. The unit is a note value. The rhythm goes round at its
 * own length against the bar, whatever the bar's (ACC_ROWS_RUN), or with FROM THE BAR begins again at every bar
 * line. A fill-in is a bar of snare, a stroke a step. Everything else is a style's: the bar's length, a host
 * followed, CHANGE ON, the polyrhythms, and a change to or from it on the beat.
 * The rows are text the engine reads in the audio interrupt, so there are two sets: the main loop writes the one
 * not in use and asks for it (res_want); the render takes it up as a change of style, in phase, and says which it
 * has (res_live), and the main loop writes again only when that is the one it asked for. */
enum { RES_U_QUARTER, RES_U_EIGHTH, RES_U_TRIPLET, RES_U_SIXTEENTH, RES_U_N };
static const char *const RES_U_NAME[RES_U_N] = {"QUARTERS", "EIGHTHS", "TRIPLETS", "SIXTEENTHS"};
static const char *const RES_FORM_NAME[4] = {"PLAIN", "FRACTIONING", "PLAIN FROM THE BAR", "FRACTIONING FROM THE BAR"};
#define RES_UNITS 504u                   /* the most units: 9, 8, and 7 */
#define RES_DRUM (RES_UNITS * 2u + 1u)   /* (quarters: two steps of the eighths' grid a unit) */
#define RES_LINE (RES_UNITS * 4u + 1u)   /* (.. and two rounds) */
static char res_line[2][2][RES_LINE] PLAT_POOL;   /* each set's bass and chords */
static char res_drum[2][3][RES_DRUM] PLAT_POOL;   /* .. and its drums */
static uint8_t res_who[RES_UNITS] PLAT_POOL;
static acc_style_t res_style[2];
static acc_bass_t res_bass[2];
static const acc_role_t RES_ROLE[1] = {{ACC_CHORD, 0, 0}};
static volatile uint8_t res_want, res_live, res_rows_want;
static uint8_t res_dirty = 1, res_made;
static uint32_t res_units, res_attacks;  /* (the tests, and the page) the rhythm's units and attacks */

static uint32_t res_gen(uint32_t g)      /* generator 0 (3..9), 1 (2..8, under the first), 2 (0 none, 2..9) */
{
    const uint32_t a = set.res_a >= 3u && set.res_a <= 9u ? set.res_a : 3u;
    const uint32_t b = set.res_b >= 2u && set.res_b <= 8u ? set.res_b : 2u;
    return g == 0u ? a : g == 1u ? (b < a ? b : a - 1u) : set.res_c >= 2u && set.res_c <= 9u ? set.res_c : 0u;
}
static uint32_t res_unit(void) { return set.res_unit >= 1u && set.res_unit <= RES_U_N ? set.res_unit - 1u : RES_U_EIGHTH; }

static const acc_style_t *style_of(uint32_t i)   /* main loop (the render: res_take) */
{
    i %= NSTYLES;
    return i == STYLE_RES ? &res_style[res_want] : i > STYLE_RES ? &ACC_GROOVES[i - STYLE_RES - 1u] : &ACC_STYLES[i];
}

static void res_write(uint32_t k)        /* set k, from the settings */
{
    static const uint8_t SPB[RES_U_N] = {2, 2, 3, 4};
    static const char *const FILL[5] = {0, 0, "21", "211", "2111"};
    const uint32_t a = res_gen(0), b = res_gen(1), frac = set.res_form & 1u, c = frac ? 0u : res_gen(2);
    const uint32_t per = res_unit() == RES_U_QUARTER ? 2u : 1u, spb = SPB[res_unit()];
    const uint32_t n = acc_resultant(a, b, c, (int)frac, res_who, RES_UNITS);
    uint32_t u, r, hits = 0, rounds, turn = 0, d;
    acc_style_t *st = &res_style[k];
    for (u = 0; u < n; u++)
        hits += res_who[u] != 0u;
    rounds = hits & 1u ? 2u : 1u;
    for (d = 0; d < 2u; d++) {
        memset(res_line[k][d], '0', n * per * rounds);
        res_line[k][d][n * per * rounds] = 0;
    }
    for (d = 0; d < 3u; d++) {
        memset(res_drum[k][d], '0', n * per);
        res_drum[k][d][n * per] = 0;
    }
    for (r = 0; r < rounds; r++)
        for (u = 0; u < n; u++) {
            const uint32_t w = res_who[u], shared = (w & (w - 1u)) != 0u;
            if (!w)
                continue;
            res_line[k][turn++ & 1u][(r * n + u) * per] = shared ? '2' : '1';
            for (d = 0; d < 3u && !r; d++)
                if (w >> d & 1u)
                    res_drum[k][d][u * per] = shared ? '2' : '1';
        }
    res_bass[k].name = "RESULTANT";
    res_bass[k].steps_per_beat = (uint8_t)spb;
    res_bass[k].rhythm = res_line[k][0];
    res_bass[k].roles = RES_ROLE;
    res_bass[k].nroles = 1;
    res_bass[k].len = 0;
    res_bass[k].walk = 0;
    res_bass[k].contour = 0;
    memset(st, 0, sizeof *st);
    st->name = "RESULTANT";
    st->steps = (uint8_t)(4u * spb);
    st->steps_per_beat = (uint8_t)spb;
    st->bass = &res_bass[k];
    st->chord = res_line[k][1];
    st->chroma = ACC_CHROMA_OFF;
    st->drum[0].sound = DR_KICK;
    st->drum[0].rhythm = res_drum[k][0];
    st->drum[1].sound = DR_RIM;
    st->drum[1].rhythm = res_drum[k][1];
    st->drum[2].sound = DR_HAT;
    st->drum[2].rhythm = c ? res_drum[k][2] : 0;
    st->fill[0][0].sound = DR_SNARE;
    st->fill[0][0].rhythm = FILL[spb];
    res_units = n;
    res_attacks = hits;
}

static void res_build(void)              /* main loop, every pass: the rhythm asked for, when its set is free */
{
    if (!res_made) {                     /* (a start: both sets hold a rhythm before the render looks at either) */
        res_write(0);
        res_write(1);
        res_made = 1;
    }
    if (!res_dirty || res_live != res_want)
        return;
    res_dirty = 0;
    res_write(res_want ^ 1u);
    res_rows_want = (uint8_t)(set.res_form & 2u ? ACC_ROWS_FROM_BAR : ACC_ROWS_RUN);
    res_want ^= 1u;
}

static void res_ratio_text(char *t)      /* 8 bytes: 3:2, 5:3:2 */
{
    char d[4];
    uint32_t g;
    t[0] = 0;
    for (g = 0; g < 3u; g++) {
        if (g == 2u && (!res_gen(2) || (set.res_form & 1u)))
            break;
        if (g)
            text_cat(t, ":");
        int_text((int32_t)res_gen(g), d);
        text_cat(t, d);
    }
}

static int res_is(const acc_style_t *s) { return s == &res_style[0] || s == &res_style[1]; }
static const acc_style_t *res_take(uint32_t style)   /* audio interrupt: the style to give the engine */
{
    if (style % NSTYLES != STYLE_RES)
        return style_of(style);
    res_live = res_want;
    return &res_style[res_live];
}

static void dp_build(void)               /* main loop: every pattern, and what PLAY uses */
{
    uint32_t d, j, p, n;
    for (p = 0; p < DP_NPAT; p++) {
        const uint32_t len = dp_len(p);
        for (d = 0; d < DR_N + 2u; d++) {
            for (j = 0; j < len; j++)
                dp_text[p][d][j] = (char)('0' + (d == DP_BASS ? dp_get(p, d, j) != 0u : dp_get(p, d, j)));
            dp_text[p][d][len] = 0;
            if (d < DR_N) {
                dp_rows[p][d].sound = (uint8_t)d;
                dp_rows[p][d].rhythm = dp_text[p][d];
            }
        }
        for (j = 0; j < DP_NSTEP; j++)
            dp_roles[p][j] = DPB_ROLE[dp_get(p, DP_BASS, j)];
        dp_bass[p].name = "PATTERN";
        dp_bass[p].steps_per_beat = dp_chord[p].steps_per_beat = (uint8_t)(set.dp.grid[p] ? 3u : 4u);
        dp_bass[p].rhythm = dp_text[p][DP_BASS];
        dp_bass[p].roles = dp_roles[p];
        dp_bass[p].nroles = (uint8_t)DP_NSTEP;
        dp_bass[p].len = ACC_PER_STEP;
        dp_chord[p].name = "PATTERN";
        dp_chord[p].rhythm = dp_text[p][DP_CHORD];
    }
    n = set.dq.chain_on ? dp_chain_len() : 0u;
    for (j = 0; j < n; j++)
        dp_chain[j] = (uint8_t)(set.dq.chain[j] - 1u);
    dp_chain_n = (uint8_t)n;
    p = set.dp.pat % DP_NPAT + 1u;
    dp_use_want = (uint8_t)(set.dp.use ? p : 0u);
    dp_bass_want = (uint8_t)(set.dq.use_bass ? p : 0u);
    dp_chord_want = (uint8_t)(set.dq.use_chord ? p : 0u);
}
static uint32_t dp_used(void) { return set.dp.use || set.dq.use_bass || set.dq.use_chord; }
static const char *dp_row_name(uint32_t r)
{
    return r == DP_BASS ? "BASS" : r == DP_CHORD ? "CHORDS" : r == DP_CHAIN ? "CHAIN" : dr_name(r);
}
static int32_t dp_at(void)               /* the step of the pattern shown that sounded last, or -1 (it is not playing) */
{
    const uint32_t p = set.dp.pat % DP_NPAT, c = acc.cnt[2];
    int f;
    if (!acc_running || !dp_used() || dp_now != p || !acc.style || !(f = acc_fit(acc.style, set.dp.grid[p] ? 3 : 4)))
        return -1;
    return (int32_t)((c ? c - 1u : 0u) / (uint32_t)f % dp_len(p));
}
static volatile uint8_t acc_bass_want, acc_chroma_want, acc_boct_want;   /* the bass line, the chromatic setting, the octave */
static volatile uint8_t acc_bottom_want, acc_bottom_seq;          /* the bottom note chosen: 0 none, else the note + 1 */
static uint32_t acc_bass_ons;            /* bass notes sounded (the tests) */
static int acc_rise[2], acc_bass_min = 128;   /* (the tests: accchordrise, accbassrise) */
static uint8_t acc_style_now = 0xFF, acc_bottom_done;
static volatile uint8_t acc_fill_seq;    /* main loop: REC asked for a fill-in */
static uint8_t acc_fill_done;
static volatile uint16_t fill_i;         /* the drummer's fill chosen, + 1; 0: the style's own (the message) */
static volatile uint8_t fill_seq;        /* .. counted, for the main loop to say it */
static uint16_t fill_had[8];             /* the last ones: not again so soon */
static const char *const FAM_NAME[ACC_NFAM] = {"ROCK", "PUNK", "POP", "COUNTRY", "FUNK", "SOUL", "GOSPEL", "NEW ORLEANS",
                                               "HIP HOP", "JAZZ", "REGGAE", "LATIN", "AFRO CUBAN"};
#define FM_(f) (1u << ACC_FAM_##f)
/* whose fills suit a style, by the start of its name (the first that is it); a style not here: the last row */
static const struct { const char *name; uint16_t fam; } FILL_FOR[] = {
    {"ROCK SHUFFLE", FM_(ROCK) | FM_(FUNK) | FM_(JAZZ)}, {"ROCK", FM_(ROCK) | FM_(POP)}, {"SLOW ROCK", FM_(ROCK) | FM_(FUNK)},
    {"HALF TIME", FM_(ROCK)}, {"PUNK", FM_(PUNK)}, {"POPS", FM_(POP) | FM_(ROCK) | FM_(SOUL)}, {"COUNTRY", FM_(COUNTRY)},
    {"BLUES", FM_(ROCK) | FM_(FUNK) | FM_(JAZZ)}, {"FUNK", FM_(FUNK)}, {"LATIN FUNK", FM_(FUNK) | FM_(LATIN)},
    {"PURDIE", FM_(FUNK)}, {"NEW ORLEANS", FM_(NEWORLEANS)}, {"SECOND LINE", FM_(NEWORLEANS)}, {"SOUL", FM_(SOUL) | FM_(GOSPEL)},
    {"MOTOWN", FM_(SOUL) | FM_(GOSPEL)}, {"HIP HOP", FM_(HIPHOP)}, {"BREAKBEAT", FM_(HIPHOP) | FM_(FUNK)},
    {"DISCO", FM_(FUNK) | FM_(SOUL) | FM_(POP)}, {"DANCE", FM_(FUNK) | FM_(SOUL) | FM_(POP)}, {"16 BEAT", FM_(FUNK) | FM_(SOUL) | FM_(POP)},
    {"SWING", FM_(JAZZ)}, {"JAZZ FUNK", FM_(JAZZ) | FM_(FUNK)}, {"REGGAETON", FM_(LATIN) | FM_(HIPHOP)}, {"REGGAE", FM_(REGGAE) | FM_(SOUL)},
    {"SLOW REGGAE", FM_(REGGAE) | FM_(SOUL)}, {"AFROBEAT", FM_(AFROCUBAN) | FM_(FUNK)}, {"AFRO CUBAN", FM_(AFROCUBAN)},
    {"BEMBE", FM_(AFROCUBAN)}, {"RUMBA", FM_(AFROCUBAN)}, {"LATIN SWING", FM_(AFROCUBAN) | FM_(JAZZ)},
    {"", FM_(LATIN) | FM_(AFROCUBAN)},
};
static volatile uint8_t dr_aud, dr_aud_seq;   /* main loop: a drum to be heard (its page) */
static uint8_t dr_aud_done;
static uint32_t acc_lsteps[3];           /* each layer's steps (the tests) */
static uint32_t acc_since[2];            /* frames since the bass's and the chords' last step (CHANGE ON's guard) */
static uint32_t chg_wait, chg_blocks, chg_takes, chg_off;   /* a harmony waiting: the blocks it has waited; and of the
                                          * last taken: the blocks it waited, how many were taken, and whether the
                                          * last was taken between steps (the tests) */
static uint8_t chg_took;                 /* this block: a harmony was taken between steps (2: being taken now) */
static uint32_t chg_struck;              /* chord notes struck between steps (the tests) */
static uint32_t acc_at, acc_on_at[2], acc_flam;   /* frames of audio; each part's last strike; strikes of one part
                                          * under CH_GUARD apart in different blocks (the tests) */
static uint32_t acc_hs_seq, acc_steps;
/* (the tests) styles taken while it played, and the beat of the bar the last was taken on; whether the first step
 * after it sounded in the same block of audio; the clock's starts, its beats since the last, and those that did not
 * fall due in the block of audio their place from the start falls in (beat_at: the clock's place past its beat 0,
 * in its own units, clock.h) */
static uint32_t style_n, clk_starts, beat_n, beat_off, beat_blk;
static uint8_t style_beat, style_first, style_same;
static uint64_t beat_at, style_units;
static void style_stepped(void)
{
    if (style_first)
        style_same = beat_at == style_units;
    style_first = 0;
}

#ifdef PLAT_HOST
static uint32_t fill_bass_n, fill_chord_n;   /* the simulator's count of notes begun in a fill's figures */
#endif
#ifdef PLAT_HOST
static uint32_t chord_strikes, chord_on_at = 0xFFFFFFFFu;   /* (the tests) chords struck, a strike counted once */
#endif
static void acc_emit(void *user, uint8_t part, uint8_t note, uint8_t vel, uint8_t on)
{
    uint32_t p = part == ACC_PART_BASS ? SA_BASS : SA_CHORDS;
    (void)user;
    if (on && lead_alone())                  /* the sequencer's pattern alone: the accompaniment keeps its place and
                                              * strikes nothing */
        return;
    if (part == ACC_PART_DRUM) {         /* the drums are the drum synth's (a style's row names its drum) */
        if (on)
            dr_hit(note, vel);
        return;
    }
#ifdef PLAT_HOST
    if (on && part == ACC_PART_CHORD && acc_at != chord_on_at) {
        chord_on_at = acc_at;
        chord_strikes++;
    }
    if (on && part == ACC_PART_BASS && acc.lfill[0] == 1)
        fill_bass_n++;
    if (on && part == ACC_PART_CHORD && acc.lfill[1] == 1)
        fill_chord_n++;
#endif
    if (on && chg_took == 2u && part == ACC_PART_CHORD)
        chg_struck++;
    if (on) {                            /* (the tests: no part is struck twice inside CH_GUARD) */
        uint32_t w = part == ACC_PART_BASS ? 0u : 1u;
        if (acc_on_at[w] && acc_at != acc_on_at[w] && acc_at - acc_on_at[w] < CH_GUARD)
            acc_flam++;
        acc_on_at[w] = acc_at ? acc_at : 1u;
    }
    if (on && part == ACC_PART_BASS) {
        acc_bass_ons++;
        if (note < acc_bass_min)
            acc_bass_min = note;
    }
    if (on)
        sa_synth_part_note_on(p, note, vel);
    else
        sa_synth_part_note_off(p, note);
}

/* The drummers' own timing (QUANTIZE OFF, issue #62): hits between steps wait here, in frames, and are struck at the
 * block of audio they fall in. */
#define LATE_N 32u
static struct { uint8_t drum, vel; int32_t in; } late_q[LATE_N];
static uint32_t late_n, late_struck;     /* waiting; struck so far, those on a step too (the tests) */

static void late_hit(uint8_t drum, uint8_t vel)
{
    late_struck++;
    if (!lead_alone())
        dr_hit(drum, vel);
}

static void acc_late(void *user, uint8_t note, uint8_t vel, uint8_t after)   /* audio interrupt */
{
    uint32_t bpm = hs_bpm10 ? hs_bpm10 : 1200u, fr;
    (void)user;
    fr = CLK_PPQ / acc.style->steps_per_beat * (CLK_FULL / (bpm * CLK_PPQ)) * after / 128u;
    if (poly_layers() & ACC_L_DRUM)
        fr = fr * POLY[poly_now][1] / POLY[poly_now][0];
    if (!fr || late_n == LATE_N) {
        late_hit(note, vel);
        return;
    }
    late_q[late_n].drum = note;
    late_q[late_n].vel = vel;
    late_q[late_n++].in = (int32_t)fr;
}

static void late_frames(uint32_t n)      /* a block of audio, before the clock's ticks in it */
{
    uint32_t i, k = 0;
    if (!acc_running)
        late_n = 0;
    for (i = 0; i < late_n; i++) {
        late_q[i].in -= (int32_t)n;
        if (late_q[i].in <= 0)
            late_hit(late_q[i].drum, late_q[i].vel);
        else
            late_q[k++] = late_q[i];
    }
    late_n = k;
}

static void feel_take(void)              /* audio interrupt: the style's drums as played, or its rows */
{
    const acc_style_t *s = acc.style;
    acc.late = acc_late;
    acc.feel = !set.quant && s >= ACC_GROOVES && s < ACC_GROOVES + ACC_NGROOVES ? &ACC_GROOVE_FEEL[s - ACC_GROOVES] : 0;
}

/* REC: a fill-in. The drummers' are of four beats a bar and a grid of sixteenths or triplets; elsewhere, and under a
 * polyrhythm of the drums, the style's own. */
static void fill_play(void)              /* audio interrupt */
{
    const acc_style_t *s = acc.style;
    const uint32_t spb = s->steps_per_beat, bar = acc.bar[2] ? acc.bar[2] : s->steps;
    static const uint8_t JOIN[4] = {0, 0, 1, 2};   /* the bass and the chords with it, every other time */
    static uint32_t rng;
    uint32_t fam = 0xFFFFu, i, n = 0, k, pass;
    fill_i = 0;
    if (set.fills % FL_N != FL_WRITTEN && bar == 4u * spb) {
        if (set.fills % FL_N == FL_STYLE) {
            for (i = 0;; i++) {          /* (the last row's name is empty: it is anyone's) */
                for (k = 0; FILL_FOR[i].name[k] && FILL_FOR[i].name[k] == s->name[k]; k++)
                    ;
                if (!FILL_FOR[i].name[k])
                    break;
            }
            fam = FILL_FOR[i].fam;
        }
        for (pass = 0; pass < 2u && n < 12u; pass++) {   /* (few for that style on this grid: any style's) */
            if (pass)
                fam = 0xFFFFu;
            for (i = n = 0; i < ACC_NPLAYED; i++)
                n += ACC_PLAYED[i].steps_per_beat == spb && fam >> ACC_PLAYED[i].fam & 1u;
        }
        for (pass = 0; n && pass < 16u; pass++) {
            rng = (rng ^ plat_ms() ^ clk.acc) * 1664525u + 1013904223u;
            k = (rng >> 12) % n;
            for (i = 0; i < ACC_NPLAYED; i++)
                if (ACC_PLAYED[i].steps_per_beat == spb && fam >> ACC_PLAYED[i].fam & 1u && !k--)
                    break;
            for (k = 0; k < 8u && fill_had[k] != i + 1u; k++)
                ;
            if (k == 8u)
                break;
        }
        if (n && acc_fill_played(&acc, &ACC_PLAYED[i], set.quant, JOIN[rng >> 8 & 3u]) >= 0) {
            for (k = 7; k; k--)
                fill_had[k] = fill_had[k - 1u];
            fill_had[0] = fill_i = (uint16_t)(i + 1u);
        }
    }
    if (!fill_i) {
        acc.played = 0;
        acc_fill(&acc);
    }
    fill_seq++;
}

static void part_sound(uint32_t part, uint32_t k)   /* main loop: a part's sound, of all the sounds PRESET has */
{
    uint8_t v[SA_VCED_LEN];
    if (k < SLOT_N && slot[k].state != SLOT_MADE) {   /* (a kept sound's voice: its shaping and effects are the player's) */
        sa_synth_vced_of_vmem(slot[k].vmem, v);
    } else if (k < NROM) {
        sa_synth_part_load_rom(part, k);
        return;
    } else {
        sa_synth_vced_of_vmem(sa_synth_init_vmem(), v);
    }
    sa_synth_part_load_vced(part, v);
}

static void acc_sounds(void)             /* main loop: the bass's and the chords' sounds (the render takes them up) */
{
    part_sound(SA_BASS, set.acc_bsound);
    part_sound(SA_CHORDS, set.acc_csound);
}

static void acc_levels(void)             /* main loop */
{
    uint32_t p;
    for (p = 1; p < SA_PARTS; p++)
        sa_synth_part_level(p, (uint32_t)set.acc_level * ACC_TRIM[p] / 100u);
    dr_kit_level((uint32_t)set.acc_level * set.acc_dlevel / 100u);
}

/* ---------------------------------------------------- the host's beat --- */
/* A host may say where it is in its bar a few times a bar (docs/PROTOCOL.md "The beat"; issue #5). The FM-1 keeps
 * its own clock and brings it into line: FOLLOW HOST (the settings) says how far.
 *   OFF   the clock is its own, as before.
 *   BEAT  the beat falls with the host's; the bar is the FM-1's own.
 *   BAR   .. and the bar line is the host's, with the host's number of beats in the bar unless the player has
 *         chosen a bar of their own (PLAY held, SELECT: then that stands, and only the beat is the host's).
 *   PLAY  .. and the host's start and stop are PLAY's.
 * BAR until it is set: an ensemble member's rhythm is in time with the host's, and they still choose when to play.
 *
 * hb_pos is the host's place in its bar as it is believed to be now, in the clock's units (CLK_FULL to a tick),
 * carried on by every block of audio at the tempo; a message corrects it (a quarter of the way when it is near,
 * since a message's arrival is uneven, wholly when it is far: the host has jumped). The clock is then brought to
 * it without a step sounded twice or left out:
 *   a little out (HB_NEAR ticks or half a step): the clock runs up to an eighth faster or slower until it is there;
 *   further, with nothing playing: the clock is put there;
 *   further, while something plays: the step of the FM-1's own that falls nearest the host's bar line (BEAT: its
 *     beat) becomes the first step of a bar, every layer from its start, as at a change of the bar's length; what
 *     is left, under half a step, is then run off as above.
 * PLAY pressed while a host is followed starts on the host's next bar line (BEAT: its next beat). After HB_STALE
 * without a message the clock is its own again. */
enum { FH_OFF, FH_BEAT, FH_BAR, FH_PLAY, FH_N };
#define HB_STALE (44100u * 8u)           /* frames */
#define HB_NEAR 3u                       /* ticks: an eighth of a beat */
static uint32_t follow_mode(void)        /* FH_*: BAR until it is set */
{
    return set.follow >= 1u && set.follow <= FH_N ? set.follow - 1u : FH_BAR;
}
#define HB_U 1000                        /* a place is counted in thousandths of a tick here (whole numbers of 32 bits) */
#define HB_UNIT (CLK_FULL / 1000u)
static uint32_t hb_tick, hb_acc;         /* the host's place in its bar: its tick, and how far toward the next (of CLK_FULL) */
static uint32_t hb_bar;                  /* the host's bar in ticks (bar not known: one beat) */
static uint32_t hb_age = HB_STALE, hb_seen = HB_STALE;   /* frames since a place was given; since any message */
static uint8_t hb_live;                  /* the host is giving its place (it plays, or does not say) */
static uint8_t hb_known;                 /* .. and its bar's length with it */
static uint8_t hb_play = 2;              /* its transport as last said: 0 stopped, 1 playing, 2 not said */
static volatile uint8_t hb_q;            /* its bar in eighths when that is a whole number of them, two to nine beats'
                                          * worth (7/8: 7; 4/4: 8), else 0 */
static volatile uint8_t hb_num, hb_den;  /* its time signature as said (0: not said) */
static uint8_t hb_at_bar, hb_at_beat;    /* this block of audio: the host's bar line, its beat, falls due */
static uint8_t hb_want;                  /* the clock is further out than it can be run in: wait for the host's line */
static uint8_t hb_put;                   /* a message has just put the host's place (not yet carried on) */
static uint32_t hb_msgs, hb_refused, hb_jumps, hb_lines, hb_puts;   /* (the tests) */
static int32_t hb_said;                  /* (the tests) the place as a message last gave it, its lateness added */
static int32_t hb_err;                   /* (the tests) the host's place past the clock's, in thousandths of a tick */

static int32_t hb_wrap(int32_t e, int32_t span)   /* e taken the short way round a span */
{
    e %= span;
    if (e < 0)
        e += span;
    return e > span / 2 ? e - span : e;
}

static int32_t hb_place(void)            /* the host's place in its bar, thousandths of a tick */
{
    return (int32_t)(hb_tick * HB_U + hb_acc / HB_UNIT);
}

static void hb_commit(uint32_t v)        /* audio interrupt: a beat message whole */
{
    uint32_t i, sum = HB_SALT, num = hb_rx[HB_NUM], den = hb_rx[HB_DEN], play = hb_rx[HB_PLAY], bt, bar;
    int32_t at, span, e;
    for (i = 0; i < HB_N; i++)
        sum ^= hb_rx[i];
    i = hb_have;
    hb_have = 0;
    if (i != (1u << HB_N) - 1u || sum != v || num > 32u || play > 2u || hb_rx[HB_BEAT] > 31u
        || (den != 0u && den != 2u && den != 4u && den != 8u && den != 16u) || (num && hb_rx[HB_BEAT] >= num)) {
        hb_refused++;
        return;
    }
    hb_msgs++;
    hb_seen = 0;
    bt = CLK_PPQ * 4u / (den ? den : 4u);
    bar = num ? num * bt : CLK_PPQ;
    hb_num = (uint8_t)num;
    hb_den = (uint8_t)(num ? (den ? den : 4u) : 0u);
    hb_q = (uint8_t)(num && bar % (CLK_PPQ / 2u) == 0u && bar >= METER_LO * CLK_PPQ && bar <= METER_HI * CLK_PPQ
                     ? bar / (CLK_PPQ / 2u) : 0u);
    if (follow_mode() == FH_PLAY) {          /* the host's start and stop are PLAY's */
        if (play == 1u && hb_play != 1u)
            acc_want = 1;
        else if (play == 0u && hb_play == 1u)
            acc_want = 0;
    }
    hb_play = (uint8_t)play;
    if (play == 0u || (num && bar % (CLK_PPQ / 2u))) {   /* stopped, or a bar that is not whole eighths (7/16): its
                                                          * place is not followed */
        hb_live = 0;
        return;
    }
    span = (int32_t)bar * HB_U;
    at = num ? (int32_t)(hb_rx[HB_BEAT] * bt) * HB_U : 0;
    at += (int32_t)(hb_rx[HB_FRAC] * bt) * HB_U / 128;
    /* (over Wi-Fi: carried on by how late it came, in units of 1.024 ms: 600 tenths of a beat a minute are a beat a
     * second, and 600 / 1.024 is 586) */
    at += (int32_t)(hb_late * (hs_bpm10 ? hs_bpm10 : 1200u) / 586u * CLK_PPQ);
    at %= span;
    hb_said = at;
    e = hb_wrap(at - hb_place(), span);
    if (!hb_live || bar != hb_bar || hb_known != (num != 0u) || e > (int32_t)HB_NEAR * HB_U
        || e < -(int32_t)HB_NEAR * HB_U) {
        hb_jumps++;                          /* the first, or the host has jumped */
        hb_put = 1;
    } else {
        at = (hb_place() + e / 4 + span) % span;   /* (a message's arrival is uneven: a quarter of the way) */
    }
    hb_tick = (uint32_t)(at / HB_U);
    hb_acc = (uint32_t)(at % HB_U) * HB_UNIT;
    hb_bar = bar;
    hb_known = (uint8_t)(num != 0u);
    hb_live = 1;
    hb_age = 0;
}

/* Before the clock is advanced: the host's place carried on by this block (inc: the block in the clock's units),
 * and whether its bar line and its beat fall due in it. A place a message has just put within HB_NEAR ticks past a
 * line counts as the line falling due (the host started, and said so a moment later). */
static void hb_run(uint32_t n, uint32_t inc)   /* audio interrupt */
{
    hb_at_bar = hb_at_beat = 0;
    hb_seen = hb_seen >= HB_STALE ? HB_STALE : hb_seen + n;
    hb_age = hb_age >= HB_STALE ? HB_STALE : hb_age + n;
    if (hb_seen >= HB_STALE)
        hb_q = hb_num = hb_den = 0;
    if (hb_age >= HB_STALE)
        hb_live = 0;
    if (!hb_live) {
        hb_put = 0;
        return;
    }
    if (hb_put) {                            /* put there by a message since the last block */
        hb_put = 0;
        if (hb_tick < HB_NEAR)
            hb_at_bar = hb_at_beat = 1;
        else if (hb_tick % CLK_PPQ < HB_NEAR)
            hb_at_beat = 1;
    }
    hb_acc += inc;
    while (hb_acc >= CLK_FULL) {
        hb_acc -= CLK_FULL;
        if (++hb_tick >= hb_bar) {
            hb_tick = 0;
            hb_at_bar = 1;
        }
        if (hb_tick % CLK_PPQ == 0u)
            hb_at_beat = 1;
    }
    if (!hb_known)
        hb_at_bar = 0;
}

static uint32_t hb_following(void)       /* FH_*: how far the host is followed now (FH_OFF: no host, or not asked) */
{
    return hb_live ? follow_mode() : FH_OFF;
}

/* The bar's length in eighths as it should be now, and what has it: the player's own choice, else the host's bar
 * while it is followed to the bar, else the style's own (0). A bar with a half beat at its end (7/8) is a whole
 * number of steps where the style has two or four steps to a beat. A triplet style has no step at the half beat's
 * end: there the bar's last half beat is one step, as long as an eighth (three swung beats and an eighth: bar_steps
 * counts it, bar_ticks is the true length, and acc_tick leaves out the step that would fall inside it). That needs
 * the clock's own bar, so where only some layers have the bar (not ALL) a triplet style's loses its half beat. */
static uint32_t meter_eff(uint32_t *tgt)
{
    const uint32_t odd = acc.style->steps_per_beat & 1u;
    *tgt = mtgt_want % PT_N;
    if (!meter_want && hb_q && follow_mode() >= FH_BAR) {
        *tgt = PT_ALL;
        return hb_q;
    }
    return (meter_want & 1u) && odd && *tgt != PT_ALL ? meter_want - 1u : meter_want;
}

/* What comes next (docs/PROTOCOL.md "What comes next"; issue #31): the harmony the host is about to move to, as
 * keys. The accompaniment's bass aims its approach notes and a fill-in's run at it (accomp.h). Nothing next: both
 * sets empty. */
static volatile uint16_t nx_scale, nx_chord;
static volatile uint8_t nx_sroot, nx_croot;
static volatile uint32_t nx_seq;         /* nexts that changed something */
static uint32_t nx_refused, acc_nx_seq;

static void nx_commit(uint32_t v)        /* audio interrupt */
{
    uint32_t i, sum = NX_SALT, have = nx_have;
    uint16_t scale = (uint16_t)(nx_rx[0] | nx_rx[1] << 7), chord = (uint16_t)(nx_rx[3] | nx_rx[4] << 7);
    for (i = 0; i < NX_N; i++)
        sum ^= nx_rx[i];
    nx_have = 0;
    if (have != (1u << NX_N) - 1u || sum != v || nx_rx[1] > 31u || nx_rx[4] > 31u || nx_rx[2] > 11u || nx_rx[5] > 11u) {
        nx_refused++;
        return;
    }
    if (scale != nx_scale || chord != nx_chord || nx_rx[2] != nx_sroot || nx_rx[5] != nx_croot)
        nx_seq++;
    nx_scale = scale;
    nx_chord = chord;
    nx_sroot = nx_rx[2];
    nx_croot = nx_rx[5];
}

static uint32_t half_lines;              /* bar lines of bars with a half beat (the clock counted again from each) */
static uint32_t bar_steps(void)          /* the clock's bar, in the style's steps (a half beat at the end of a
                                          * triplet style's: one step, rounded down here) */
{
    return meter_now && mtgt_now == PT_ALL ? (uint32_t)meter_now * acc.style->steps_per_beat / 2u : acc.style->steps;
}
static uint32_t bar_ticks(void)          /* .. and in the clock's ticks: its true length */
{
    return meter_now && mtgt_now == PT_ALL ? (uint32_t)meter_now * (CLK_PPQ / 2u)
                                           : CLK_PPQ * acc.style->steps / acc.style->steps_per_beat;
}

static void meter_bars(void)             /* the bar in effect, given to the engine in the style's steps */
{
    const uint32_t in = meter_now ? PT_LAYERS[mtgt_now] : 0u;   /* (each layer set once: it keeps its place) */
    acc_set_bar(&acc, ACC_L_ALL & ~in, 0);
    if (in)
        acc_set_bar(&acc, in, (uint32_t)meter_now * acc.style->steps_per_beat / 2u);
}

static void meter_take(void)             /* audio interrupt: what was asked for is in effect from here (a bar line) */
{
    uint32_t tgt;
    meter_now = (uint8_t)meter_eff(&tgt);
    mtgt_now = (uint8_t)tgt;
    meter_bars();
}

static void acc_harmony(void)            /* audio interrupt: the ensemble's harmony as the engine takes it */
{
    acc_harmony_t h;
    h.scale = hs_scale & 0xFFFu;
    h.scale_root = hs_sroot % 12u;
    h.chord = hs_chord & 0xFFFu;
    h.chord_root = hs_croot % 12u;
    h.bass_pc = ACC_NO_BASS;
    if (hs_bent)                         /* (keys bent: no chromatic approach notes, as acc_take has it) */
        acc.chroma = ACC_CHROMA_OFF;
    acc_set_harmony(&acc, &h, 0);
    acc_hs_seq = hs_seq;
    acc_nx_seq = nx_seq - 1u;            /* (the next, below, against this harmony) */
}

static void acc_next(void)               /* audio interrupt: what the host says comes next, for the engine to aim at */
{
    acc_harmony_t h;
    acc_nx_seq = nx_seq;
    h.scale = nx_scale & 0xFFFu;
    h.scale_root = nx_sroot % 12u;
    h.chord = nx_chord & 0xFFFu;
    h.chord_root = nx_croot % 12u;
    h.bass_pc = ACC_NO_BASS;
    if (!h.scale)                        /* a next chord alone: in the scale there is */
        h.scale = hs_scale & 0xFFFu, h.scale_root = hs_sroot % 12u;
    /* nothing next, or what is already here (the change has come and the host has not yet cleared it) */
    if ((!nx_scale && !nx_chord)
        || (h.scale == (hs_scale & 0xFFFu) && h.chord == (hs_chord & 0xFFFu) && h.chord_root == hs_croot % 12u))
        acc_set_next(&acc, 0);
    else
        acc_set_next(&acc, &h);
}

/* Before the clock is advanced: what the main loop asked for is taken up. 1 when a bar starts now (PLAY): the clock
 * then starts with it. */
static int acc_ready(int hold)           /* audio interrupt */
{
    uint32_t want = acc_want, style = acc_style_want % NSTYLES, boct = acc_boct_want % ACC_NBOCT, start = 0;
    const acc_bass_t *bass = acc_bass_want % ACC_NBASSES ? &ACC_BASSES[acc_bass_want % ACC_NBASSES] : 0;
    uint32_t dpn = dp_chain_n, dpp;
    if (!res_is(acc.style) || acc.style == &res_style[res_want])   /* (the set not asked for is the main loop's) */
        res_live = res_want;
    if ((acc_style_now != style || (style == STYLE_RES && acc.style != &res_style[res_want]))
        && (acc_style_now == 0xFF || !acc_running)) {   /* a style while it is stopped: from
                                                                                 * its first step. (While it plays:
                                                                                 * style_switch, on a beat) */
        if (acc_style_now == 0xFF)
            acc_init(&acc, res_take(style), acc_emit, 0);
        else
            acc_set_style(&acc, res_take(style));
        acc.chord_lo = 55;
        acc.chord_hi = 79;
        acc_style_now = (uint8_t)style;
        acc_harmony();
    }
    /* the player's own pattern: the one shown, or with the chain on the chain's for this bar (the drums' count of
     * bars: every layer changes with it) */
    dpp = dpn && acc_style_now != 0xFF ? dp_chain[acc.barno[2] % dpn] % DP_NPAT
                                       : (uint32_t)(dp_use_want | dp_bass_want | dp_chord_want ? (dp_use_want | dp_bass_want | dp_chord_want) - 1u : 0u) % DP_NPAT;
    dp_now = (uint8_t)dpp;
    if (res_is(acc.style))               /* RESULTANT: the rhythm is the bass line and the chords' pattern */
        bass = 0;
    if (dp_bass_want)
        bass = &dp_bass[dpp];
    acc.chord_pat = dp_chord_want ? &dp_chord[dpp] : res_is(acc.style) ? 0 : &ACC_CHORD_PATS[acc_pat_want % ACC_NCHORD_PATS];
    acc.turn = (uint8_t)res_is(acc.style);
    acc.rows = (uint8_t)(res_is(acc.style) ? res_rows_want : ACC_ROWS_BAR);
    acc.change = (uint8_t)(chg_mode() == CH_BEAT ? ACC_CHANGE_BEAT : chg_mode() == CH_BAR ? ACC_CHANGE_BAR
                           : ACC_CHANGE_STEP);   /* (NOW and 32ND: sooner than the step where they can, chg_take) */
    if (acc.bass != bass) {
        acc.bass = bass;
        acc.walk_dirty = 1;
    }
    acc.chroma = acc_chroma_want ? (uint8_t)((acc_chroma_want - 1u) % 3u) : acc.style->chroma;
    if (hs_bent)                         /* a scale with bent keys: an approach note outside it would be a plain
                                          * twelve-tone note among them, so the bass keeps to the scale and chord */
        acc.chroma = ACC_CHROMA_OFF;
    acc.move = (uint8_t)(res_is(acc.style) ? ACC_MOVE_MIXED : acc_move_want % 4u);
    if (acc.walk_rhythm != acc_walk_want % 3u) {
        acc.walk_rhythm = (uint8_t)(acc_walk_want % 3u);
        acc.walk_dirty = 1;
    }
    acc.udrum = dp_use_want ? dp_rows[dpp] : 0;   /* the player's own drum pattern, or the style's drums */
    acc.udrum_n = (uint8_t)DR_N;
    acc.udrum_spb = dp_bass[dpp].steps_per_beat ? dp_bass[dpp].steps_per_beat : 4u;
    acc.bass_lo = (uint8_t)ACC_BASS_LO(boct);
    acc.bottom_bass = (int8_t)(12 * ((int32_t)boct - 1));   /* by a key: the key's own note at octave 1 (as the
                                                             * bass voices sound, an octave under the chord's bottom) */
    if (!want) {
        if (acc_running) {
            acc_stop(&acc);
            acc_running = 0;
        }
        acc_fill_done = acc_fill_seq;
        return 0;
    }
    if (!acc_running) {                      /* PLAY: the bar starts now */
        if (hold)                            /* .. or on the host's next line (FOLLOW HOST) */
            return 0;
        acc_running = 1;
        acc_harmony();
        acc.has_pending = 0;
        acc.now = acc.pending;
        acc_seed(&acc, clk.acc ^ plat_ms() ^ 0x9E3779B9u);   /* the walking bass: another line each time */
        start = 1;
    }
    if (acc_hs_seq != hs_seq)
        acc_harmony();
    if (acc_nx_seq != nx_seq)
        acc_next();
    if (acc_bottom_done != acc_bottom_seq) {
        acc_bottom_done = acc_bottom_seq;
        acc_set_bottom(&acc, (int)acc_bottom_want - 1);
    }
    if (acc_fill_done != acc_fill_seq) {
        acc_fill_done = acc_fill_seq;
        fill_play();
    }
    return (int)start;
}

/* CHANGE ON at NOW or 32ND (issue #51): a harmony waiting is taken between steps, and what a step would strike
 * again is struck then (accomp.h, acc_take_harmony). So that nothing sounds twice inside an instant: it is not
 * taken until CH_GUARD frames after the bass's and the chords' last steps, and a layer whose own next step is
 * nearer than CH_GUARD is not struck now (that step strikes it, or plays its written hit, once); with every layer's
 * next step that near, the step takes the harmony as STEP does. */

static void chg_stepped(uint32_t layers) /* audio interrupt */
{
    if (layers & ACC_L_BASS)
        acc_since[0] = 0;
    if (layers & ACC_L_CHORD)
        acc_since[1] = 0;
}

/* the layer's next step is CH_GUARD frames away or more: by the clock it goes by (per: a step in its ticks), and
 * for a layer on a polyrhythm's grid by the bar line too, where that grid is set again and its first step sounds */
static int chg_far(uint32_t l, uint32_t bpm, uint32_t per, uint32_t bar)
{
    const uint64_t g = (uint64_t)CH_GUARD * bpm * CLK_PPQ;
    if (poly_layers() >> l & 1u) {
        if (poly.acc + g * poly.n >= (uint64_t)CLK_FULL * poly.m * (1u + (per - poly.tick % per) % per))
            return 0;
        return clk.acc + g < (uint64_t)CLK_FULL * (1u + (bar - clk.tick % bar) % bar);
    }
    return clk.acc + g < (uint64_t)CLK_FULL * (1u + (per - clk.tick % per) % per);
}

static void chg_take(uint32_t bpm, uint32_t per, uint32_t bar)   /* audio interrupt */
{
    uint32_t strike = 0, l;
    if (!acc_running || !acc.has_pending || !per || !bar || acc_since[0] < CH_GUARD || acc_since[1] < CH_GUARD)
        return;
    for (l = 0; l < 2u; l++)
        if (chg_far(l, bpm, per, bar))
            strike |= 1u << l;
    if (!strike)
        return;
    chg_took = 2;                        /* (2: in the call) */
    acc_take_harmony(&acc, strike);
    chg_took = 1;
}

/* A tick of the beat clock, or of its count at the ratio, for the layers that go by it: 1 when a step sounded. */
static int acc_tick(uint32_t t, uint32_t layers)   /* audio interrupt */
{
    if (!acc_running || !layers || t % (CLK_PPQ / acc.style->steps_per_beat))
        return 0;
    if (layers == ACC_L_ALL && t % bar_ticks() / (CLK_PPQ / acc.style->steps_per_beat) >= bar_steps())
        return 0;                        /* (inside the half beat that ends a triplet style's bar: no step) */
    acc_step_layers(&acc, layers);
    style_stepped();
    chg_stepped(layers);
    if (layers & ACC_L_BASS)
        acc_steps++;
    acc_lsteps[0] += layers & ACC_L_BASS ? 1u : 0u;
    acc_lsteps[1] += layers & ACC_L_CHORD ? 1u : 0u;
    acc_lsteps[2] += layers & ACC_L_DRUM ? 1u : 0u;
    return 1;
}

/* Step j of the bar's new grid: the pattern's steps that belong on it (none, one, or several as one), for the
 * layers that go on it. (The tests: a step sounded later than its place is counted, and there should be none.) */
static void acc_regrid_step(uint32_t j)  /* audio interrupt */
{
    uint32_t steps = bar_steps(), n = POLY[poly_now][0], m = POLY[poly_now][1], c = 0, layers = poly_layers();
    if (!acc_running || !layers)
        return;
    while (rg_next + c < steps && acc_regrid(rg_next + c, n, m) <= j) {
        rg_late += acc_regrid(rg_next + c, n, m) < j;
        c++;
    }
    if (!c)
        return;
    if (rg_next == 0u)
        rg_down += j != 0u;              /* the bar's first step is the new grid's first */
    acc_step_group(&acc, layers, c);
    style_stepped();
    chg_stepped(layers);
    rg_next = (uint8_t)(rg_next + c);
    rg_steps++;
    if (layers & ACC_L_BASS)
        acc_steps += c;
    acc_lsteps[0] += layers & ACC_L_BASS ? c : 0u;
    acc_lsteps[1] += layers & ACC_L_CHORD ? c : 0u;
    acc_lsteps[2] += layers & ACC_L_DRUM ? c : 0u;
}

/* Step s of the bar's new grid, EVEN: the layers that go on it are placed by beats. A last step of which less than
 * half is left before the bar line is not sounded (it would be a grace note to the downbeat). */
static void acc_even_step(uint32_t s)    /* audio interrupt */
{
    uint32_t bar = bar_steps(), n = POLY[poly_now][0], m = POLY[poly_now][1], layers = poly_layers();
    if (!acc_running || !layers || (2u * s + 1u) * m > 2u * bar * n)
        return;
#ifdef PLAT_HOST
    {   /* due in this block and not the one before: frames since the bar line, times the tempo, against the step's
         * place (clock.h), with what the clock was past the bar line carried */
        unsigned long long due = (unsigned long long)CLK_FULL * m * s * (CLK_PPQ / acc.style->steps_per_beat),
                           at = ((unsigned long long)rg_frames * rg_bpm * CLK_PPQ + rg_r) * n,
                           blk = (unsigned long long)rg_blk * rg_bpm * CLK_PPQ * n;
        if (rg_bpm == (hs_bpm10 ? hs_bpm10 : 1200u)) {
            rg_off += at < due || (s && at - blk >= due);
            rg_even++;
        }
    }
#endif
    acc_poly_step(&acc, layers, s, n, m, bar);
    style_stepped();
    chg_stepped(layers);
    rg_steps++;
    rg_cnt++;
    if (layers & ACC_L_BASS)
        acc_steps++;
    acc_lsteps[0] += layers & ACC_L_BASS ? 1u : 0u;
    acc_lsteps[1] += layers & ACC_L_CHORD ? 1u : 0u;
    acc_lsteps[2] += layers & ACC_L_DRUM ? 1u : 0u;
}

/* Another style while the accompaniment plays (issue #50): the beat is kept. The clock is never started again for
 * it. The style is taken on the next beat, and each layer goes on from the beat of the bar it had reached
 * (accomp.h, acc_change_style). Which beat that is:
 *   no polyrhythm: the clock's next beat. Where the new style's bar is another length (into WALTZ, three beats; into
 *     BOSSA NOVA, eight) the clock's place in the bar is carried the same way, the count going round in a shorter
 *     bar, so the bar line stays with the patterns;
 *   a polyrhythm made EVEN over everything: the new grid's next beat, which is the beat heard;
 *   a polyrhythm SNAPPED, or over some layers only: the clock's next beat (SNAPPED keeps the pattern's beats near
 *     the clock's; the layers on the new grid go on from the same place in the bar);
 *   a polyrhythm and a bar of another length together: the next bar line, where the new grid is set again anyway. */
static uint32_t style_bar(uint32_t style)   /* the clock's bar with that style, in ticks */
{
    const acc_style_t *s = style_of(style % NSTYLES);
    return meter_now && mtgt_now == PT_ALL ? (uint32_t)meter_now * (CLK_PPQ / 2u) : CLK_PPQ * s->steps / s->steps_per_beat;
}

static int style_waits(void)             /* audio interrupt: a style asked for while it plays */
{
    return acc_running && acc_style_now != 0xFF
           && (acc_style_now != acc_style_want % NSTYLES
               || (acc_style_now == STYLE_RES && acc.style != &res_style[res_want]));   /* (RESULTANT made again) */
}

static void style_switch(void)           /* audio interrupt, on a beat, before its step */
{
    uint32_t style = acc_style_want % NSTYLES, from = acc.style->steps_per_beat;
    acc_change_style(&acc, res_take(style));
    acc.turn = (uint8_t)res_is(acc.style);
    acc.rows = (uint8_t)(res_is(acc.style) ? res_rows_want : ACC_ROWS_BAR);
    feel_take();
    if (res_is(acc.style)) {
        acc.bass = 0;
        acc.chord_pat = 0;
        acc.move = ACC_MOVE_MIXED;
    }
    if (meter_now)                       /* a bar of the player's or the host's: the same bar on the new style's grid
                                          * (the engine carries over only what divides evenly; a half beat at the
                                          * end of a bar need not, between a style in fours and one in threes) */
        meter_bars();
    acc_style_now = (uint8_t)style;
    acc.chroma = acc_chroma_want ? (uint8_t)((acc_chroma_want - 1u) % 3u) : acc.style->chroma;
    if (hs_bent)
        acc.chroma = ACC_CHROMA_OFF;
    rg_next = (uint8_t)acc_step_in(rg_next, from, acc.style->steps_per_beat);   /* (SNAPPED: as the layers went) */
    style_n++;
    style_first = 1;
    style_same = 0;
    style_units = beat_at;
}

/* The beat: the clock is advanced by a block of audio, and what steps from it is stepped. Tick 0 is a bar's first:
 * PLAY starts the clock, and so does the arp when it starts with no accompaniment running. With
 * a polyrhythm the count of the new grid is fed the same frames and set again at each bar line; what goes on the new
 * grid is stepped from its ticks. */
static void beat_run(uint32_t n)         /* audio interrupt */
{
    uint32_t t, bpm = hs_bpm10 ? hs_bpm10 : 1200u, ck = bpm, fb = n, fp = n, bar, per, fh;
    int start, arp;
    const uint32_t takes0 = acc.takes;
    hb_run(n, n * bpm * CLK_PPQ);
    fh = hb_following();
    if (fh != FH_OFF && hb_known && hb_bar % CLK_PPQ) {   /* the host's bar has a half beat at its end (7/8): its
                                                           * place is followed only where the bar here is, or is
                                                           * about to be, that bar (its beat alone would be half a
                                                           * beat out every other bar) */
        uint32_t tg, m = meter_eff(&tg);
        if (fh < FH_BAR || !m || tg != PT_ALL || m * (CLK_PPQ / 2u) != hb_bar)
            fh = FH_OFF;
    }
    /* PLAY with a host followed: on its next bar line (its beat, where only the beat is followed or it says no bar) */
    start = acc_ready(fh != FH_OFF && !(fh >= FH_BAR && hb_known ? hb_at_bar : hb_at_beat));
    arp = arp_ready();
    acc_at += n;
    acc_since[0] = acc_since[0] > 0x7FFFFFFFu ? acc_since[0] : acc_since[0] + n;
    acc_since[1] = acc_since[1] > 0x7FFFFFFFu ? acc_since[1] : acc_since[1] + n;
    chg_took = 0;
    if (start || (arp && !acc_running && fh == FH_OFF)) {   /* (a host followed: the clock is in its time already,
                                                             * and the arp's first note waits for its step) */
        clk_start(&clk);
        clk_starts++;
        beat_n = 0;
        beat_at = 0;
        beat_off = 0;
        poly_now = (uint8_t)(poly_want % NPOLY);
        ptgt_now = (uint8_t)(ptgt_want % PT_N);
        pfeel_now = (uint8_t)(pfeel_want % PF_N);
        rg_r = 0;
        rg_bpm = bpm;
        clk_rate_start(&poly, POLY[poly_now][0], POLY[poly_now][1]);
        meter_take();
        rg_next = 0;
        rg_frames = 0;
        sq_pos = 0;
        ch_now = 0xFF;
        ry_start = 1;
    }
    bar = bar_ticks();
    per = CLK_PPQ / acc.style->steps_per_beat;
    hb_want = 0;
    hb_err = 0;
    if (fh != FH_OFF) {                      /* the clock against the host's place */
        const int barwise = fh >= FH_BAR && hb_known && hb_bar == bar;
        const int32_t span = (int32_t)(barwise ? bar : CLK_PPQ) * HB_U, inc = (int32_t)(n * bpm * CLK_PPQ / HB_UNIT);
        const int32_t mine = (int32_t)(clk.tick % bar) * HB_U + (int32_t)(clk.acc / HB_UNIT) - HB_U;
        const int32_t near = (int32_t)(per / 2u + 1u > HB_NEAR ? per / 2u + 1u : HB_NEAR) * HB_U;
        /* (the host's place is already a block on, and the clock is about to be: both as before this block) */
        int32_t e = hb_wrap(hb_place() - inc - mine, span);
        hb_err = e;
        if (start) {
            ;                                /* (started on the line: the clock is at its first tick, above) */
        } else if (e > near || e < -near) {
            if (acc_running || arp_going) {
                hb_want = (uint8_t)(barwise ? 2 : 1);
            } else {                         /* nothing plays: the clock is put there */
                int32_t all = (int32_t)bar * HB_U, to = ((mine + e) % all + all) % all;
                clk_phase(&clk, (uint32_t)(to / HB_U) + 1u, (uint32_t)(to % HB_U) * HB_UNIT);
                hb_puts++;
            }
        } else if (e > inc / 4 || e < -inc / 4) {   /* run in: up to an eighth faster or slower */
            uint32_t d = (uint32_t)(e < 0 ? -e : e) * HB_UNIT / (n * CLK_PPQ);
            if (d > bpm / 8u)
                d = bpm / 8u;
            ck = e < 0 ? bpm - d : bpm + d;
        }
    }
    rg_frames += n;
    rg_blk = n;
    beat_blk = n * ck * CLK_PPQ;
    arp_frames(n);
    sq_frames(n);
    ch_frames(n);
    late_frames(n);
    feel_take();
    beat_at += beat_blk;
    while (clk_advance(&clk, fb, ck, &t)) {
        int line = 0;
        fb = 0;
        if (bar % CLK_PPQ && t && t % bar == 0) {   /* a bar with a half beat: the clock counts from each bar line,
                                                    * so its beats are the bar's own and not half a beat off in
                                                    * every other bar */
            clk_phase(&clk, 1, clk.acc);
            t = 0;
            half_lines++;
        }
        if (hb_want && t % per == 0) {       /* the step of ours nearest the host's line: a bar's first from here */
            const int32_t d = hb_wrap(hb_place(), (int32_t)(hb_want == 2 ? bar : CLK_PPQ) * HB_U);
            if (d <= (int32_t)per * (HB_U / 2) && d > -(int32_t)per * (HB_U / 2)) {
                line = 1;
                hb_want = 0;
                hb_lines++;
            }
        }
        if (t % CLK_PPQ == 0) {              /* (the tests: the beat is where the start put it) */
            uint64_t due = (uint64_t)beat_n * CLK_PPQ * CLK_FULL;
            if (beat_at < due || (beat_n && beat_at - beat_blk >= due))
                beat_off++;
            beat_n++;
        }
        if (style_waits() && t % CLK_PPQ == 0) {
            uint32_t nbar = style_bar(acc_style_want), pl = poly_layers();
            if (nbar != bar ? !pl || t % bar == 0 : !(pl == ACC_L_ALL && pfeel_now == PF_EVEN)) {
                uint32_t beat = t % bar / CLK_PPQ % (nbar / CLK_PPQ);
                style_switch();
                if (nbar != bar) {           /* the clock's place in the new bar: the same beat, gone round */
                    t = beat * CLK_PPQ;
                    clk_phase(&clk, t + 1u, clk.acc);
                    if (pl)
                        rg_next = (uint8_t)bar_steps();   /* (a bar line: the old bar is over) */
                }
                bar = nbar;
                per = CLK_PPQ / acc.style->steps_per_beat;
                style_beat = (uint8_t)(t % bar / CLK_PPQ);
            }
        }
        if (t % CLK_PPQ == 0 && poly_layers() != ACC_L_ALL)
            clk_beat_at = plat_ms();
        if (t % bar == 0 || line) {
            uint32_t mt, mn = meter_eff(&mt);
            int change = poly_now != poly_want % NPOLY || ptgt_now != ptgt_want % PT_N || meter_now != mn
                         || mtgt_now != mt || pfeel_now != pfeel_want % PF_N || line;
            if (acc_running)
                clk_bar_at = plat_ms();
            rg_bar_frames = rg_frames;       /* (the tests: the bar's length, to a block) */
            rg_frames = 0;
            rg_r = clk.acc;
            rg_barcnt = rg_cnt;
            rg_cnt = 0;
            rg_bpm = bpm;
            rg_bars++;
            if (change) {
                /* another ratio, or over something else: from this bar line, every layer from its first step */
                poly_now = (uint8_t)(poly_want % NPOLY);
                ptgt_now = (uint8_t)(ptgt_want % PT_N);
                pfeel_now = (uint8_t)(pfeel_want % PF_N);
                if (acc_running)
                    acc_stop(&acc);
                meter_take();
                clk_phase(&clk, 1, clk.acc);     /* (this bar line is tick 0 of a bar that may be another length) */
                t = 0;
                sq_pos = 0;
                bar = bar_ticks();
                rg_next = 0;
            } else if (poly_layers() && acc_running && t && pfeel_now == PF_SNAPPED) {   /* the bar's steps are all
                                                                                         * sounded by now */
                rg_short += rg_next != bar_steps();
                acc_regrid_step(0xFFFFu);
            }
            if (change || poly_layers()) {   /* the new grid's first step is this bar line */
                clk_rate_sync(&poly, &clk, POLY[poly_now][0], POLY[poly_now][1]);
                fp = 0;
                rg_next = 0;
            }
        }
        {
            int stepped = acc_tick(t, ACC_L_ALL & ~poly_layers());
            if (poly_layers() != ACC_L_ALL) {
                arp_tick(t, stepped, CLK_FULL / (bpm * CLK_PPQ));
                sq_tick(t, CLK_FULL / (bpm * CLK_PPQ));
                ch_tick(t, CLK_FULL / (bpm * CLK_PPQ));
            }
        }
        if (chg_mode() == CH_32ND && per > 1u && t % per == per / 2u && !(poly_layers() & ACC_L_CHORD))
            chg_take(bpm, per, bar);     /* half a step on, by the clock the chords go by */
    }
    while (clk_rate_advance(&poly, fp, ck, &t)) {
        fp = 0;
        if (!poly_layers())
            continue;
        if (style_waits() && t % CLK_PPQ == 0 && poly_layers() == ACC_L_ALL && pfeel_now == PF_EVEN
            && style_bar(acc_style_want) == bar) {
            style_switch();
            per = CLK_PPQ / acc.style->steps_per_beat;
            style_beat = (uint8_t)(t / CLK_PPQ);
        }
        if (t % per == 0) {
            if (pfeel_now == PF_SNAPPED)
                acc_regrid_step(t / per);
            else
                acc_even_step(t / per);
        }
        if (chg_mode() == CH_32ND && per > 1u && t % per == per / 2u && (poly_layers() & ACC_L_CHORD))
            chg_take(bpm, per, bar);
        if (poly_layers() != ACC_L_ALL)      /* (narrower: the arp and PLAY's light stay on the plain beat) */
            continue;
        if (t % CLK_PPQ == 0)
            clk_beat_at = plat_ms();
        arp_tick(t, acc_running && t % per == 0, CLK_FULL / (bpm * CLK_PPQ) * poly.m / poly.n);
        sq_tick(t, CLK_FULL / (bpm * CLK_PPQ) * poly.m / poly.n);
        ch_tick(t, CLK_FULL / (bpm * CLK_PPQ) * poly.m / poly.n);
    }
    if (chg_mode() == CH_NOW)
        chg_take(bpm, per, bar);
    if (acc.takes != takes0) {
        chg_takes += acc.takes - takes0;
        chg_blocks = chg_wait;
        chg_off = chg_took;
    }
    chg_wait = acc_running && acc.has_pending ? chg_wait + 1u : 0u;
    ry_block(n, clk.tick % bar ? clk.tick % bar - 1u : bar - 1u, clk.acc, bar, bpm);
}

static void midi_in(void)                /* audio interrupt */
{
    uint32_t pkt;
    int port;
    note_out_run();
    while (ev_r != ev_w) {
        uint32_t e = ev_q[ev_r % EVQ];
        ev_r++;
        if (e >> 8)
            in_on((int32_t)(e & 0x7Fu), e >> 8, TO_USB | TO_BLE, 0);
        else
            in_off((int32_t)(e & 0x7Fu), 0);
    }
#if FM1B_WIFI_OWN
    wu_run(set.listen);
#endif
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = (pkt >> 24) & 0x7Fu;
        if ((pkt & 15u) >= 4u && (pkt & 15u) <= 7u) {   /* SysEx: a DX7's voices over Bluetooth (USB's come by its
                                                         * interrupt: app_sysex_byte) */
            if (plat_midi_in_from() & TO_BLE)
                sx_packet(pkt, 1);
            else if (port == PORT_TRS)
                sx_packet(pkt, 2);
            continue;
        }
        if (port == PORT_TRS && st < 0xF0u && sx_on && sx_src == 2u)
            sx_on = 0;                   /* the jack's SysEx was cut short by another message: let it go */
        if (st == HS_STATUS) {
            /* LISTEN TO: the harmony from one input only (or none: the last one stays). Notes still play. */
            uint32_t from = plat_midi_in_from(), ls = set.listen;
            if (ls == LS_ANY || (ls == LS_USB && (from & TO_USB)) || (ls == LS_BLE && (from & TO_BLE))
                || (ls == LS_TRS && !(from & (TO_USB | TO_BLE)))) {
                hs_rx_from = (uint8_t)from;
                hs_cc(d1, d2);
            } else {
                hs_deaf++;
            }
        }
        else if ((st & 0xEFu) == 0x89u) {    /* channel 10: the drum synth, by General MIDI's notes */
            if ((st & 0xF0u) == 0x90u && d2 && dr_of_gm(d1) >= 0)
                dr_hit((uint32_t)dr_of_gm(d1), d2);
        }
        else if ((st & 0x0Fu) >= 1u && (st & 0x0Fu) < SA_PARTS && ((st & 0xE0u) == 0x80u)) {
            /* channels 2 and 3: the bass and the chords, as sent (not mapped, not passed on) */
            if ((st & 0xF0u) == 0x90u && d2)
                sa_synth_part_note_on(st & 0x0Fu, d1, d2);
            else
                sa_synth_part_note_off(st & 0x0Fu, d1);
        }
        else if (set.channel ? (st & 0x0Fu) != ch_out() : ch_taken(st & 0x0Fu))
            ;                                /* not the notes' channel */
        else if ((st & 0xF0u) == 0x90u && d2)        /* a note from outside is mapped too, and passed on */
            in_on((int32_t)d1, d2, (TO_USB | TO_BLE) & ~plat_midi_in_from(), 1);
        else if ((st & 0xF0u) == 0x80u || (st & 0xF0u) == 0x90u)
            in_off((int32_t)d1, 1);
        else if ((st & 0xF0u) == 0xE0u) {    /* pitch bend: the player's part, by BEND UP and BEND DOWN, added to
                                              * what a key is tuned by */
            bend_in = (int16_t)((int32_t)(d2 << 7 | d1) - 8192);
            sa_synth_bend(bend_in);
            /* .. and passed on with the notes, to the outputs it did not come in at, on the notes' channel */
            plat_midi_send(0x0Eu | (0xE0u | ch_out()) << 8 | d1 << 16 | d2 << 24, (TO_USB | TO_BLE) & ~plat_midi_in_from());
            thru_n++;
        } else if ((st & 0xF0u) == 0xD0u) {  /* channel pressure: vibrato */
            vib_at = (uint8_t)d1;
            plat_midi_send(0x0Du | (0xD0u | ch_out()) << 8 | d1 << 16, (TO_USB | TO_BLE) & ~plat_midi_in_from());
            thru_n++;
        } else if ((st & 0xF0u) == 0xB0u) {  /* the controllers: the wheel (vibrato), the pedal, portamento, and
                                              * the three that silence */
            if (d1 == 1u || d1 == 64u) {     /* (the wheel and the pedal go on with the notes) */
                plat_midi_send(0x0Bu | (0xB0u | ch_out()) << 8 | d1 << 16 | d2 << 24, (TO_USB | TO_BLE) & ~plat_midi_in_from());
                thru_n++;
            }
            if (d1 == 1u)
                vib_mw = (uint8_t)d2;
            else if (d1 == 5u || d1 == 64u || d1 == 65u)
                sa_synth_cc(d1, d2);
            else if (d1 == 91u || d1 == 93u || d1 == 94u)
                fx_cc_in[d1 == 93u ? 0u : d1 == 94u ? 1u : 2u] = (uint8_t)(d2 + 1u);
            else if (d1 == 120u || d1 == 121u || d1 == 123u) {
                if (d1 != 121u) {            /* the notes from outside end (the keys held here stay) */
                    uint32_t i;
                    for (i = 0; i < NACT; i++)
                        if (act[i].orig >= 0 && act[i].src == 1u)
                            in_off(act[i].orig, 1);
                    sa_synth_cc(64, 0);
                } else {
                    vib_mw = vib_at = 0;
                    bend_in = 0;
                    sa_synth_cc(121, 0);
                }
            }
        }
    }
    if (dr_aud_done != dr_aud_seq) {
        dr_aud_done = dr_aud_seq;
        dr_hit(dr_aud, 100);
    }
    if (map_seq != act_map_seq || (hs_seq != act_hs_seq && set.interrupt))
        in_remap();
    act_map_seq = map_seq;
    act_hs_seq = hs_seq;
}

/* The player's part on its way to the rest: through the filter (with the render, a block of the engine's at a
 * time). The simulator measures it going in and coming out: how loud (the mean height) and how bright (the mean
 * step from one sample to the next). */
#ifdef PLAT_HOST
static uint32_t fx_in_abs, fx_out_abs, fx_in_dif, fx_out_dif, fx_same = 1;
static uint32_t fx_measure(const int32_t *b, uint32_t n, uint32_t *dif)
{
    uint32_t i, a = 0, d = 0;
    for (i = 0; i < n; i++) {
        a += (uint32_t)(b[i] < 0 ? -b[i] : b[i]) >> 12;
        if (i)
            d += (uint32_t)(b[i] - b[i - 1] < 0 ? b[i - 1] - b[i] : b[i] - b[i - 1]) >> 12;
    }
    *dif += d;
    return a;
}
#endif

static uint32_t vib_depth(void)          /* 0..127: the vibrato to play now */
{
    uint32_t at = set.pressure == PRS_BRIGHT ? 0u : vib_at;   /* (channel pressure is the brightness alone there) */
    uint32_t v = vib_mw > at ? vib_mw : at;
    return v > vib_ui ? v : vib_ui;
}

/* The brightness that pressure adds, a block of audio: it moves toward what is asked a step at a time and every
 * fourth block at most, so a lean is a swell of about a fifth of a second. On the computer the engine's block is
 * about 1.7 times as dear while any brightness is added, the sound's own BRIGHTNESS included (twelve voices, saadet's
 * first voice); what that is on the FM-1 is not measured. */
static void bri_run(void)                /* audio interrupt */
{
    int32_t at = set.pressure >= PRS_BRIGHT ? vib_at : 0, want = (int32_t)bri_ui > at ? (int32_t)bri_ui : at;
    want = want * PRS_BRIGHT_MAX / 127;
    if (bri_wait) {
        bri_wait--;
        return;
    }
    if (want == bri_now)
        return;
    bri_now = (int16_t)(bri_now + clamp(want - bri_now, -2, 2));
    bri_wait = 3;
    sa_synth_macro(2, clamp(tw[TW_BRI] + bri_now, -64, 63));
}

#ifdef PLAT_HOST
/* (the tests) the player's pitch, measured from what is rendered: the wave's upward crossings of 0, counted, with
 * the shortest and the longest time between two */
static uint32_t hz_n, hz_at, hz_first, hz_last, hz_lo, hz_hi;
static int32_t hz_was;
#endif

/* The effects (fx.h) are sent the player's part as it leaves the filter, kept here a block of the engine's at a
 * time, and as much of the rest as the two sends say. */
static int32_t fx_lead[APP_BLOCK] PLAT_POOL, fx_bus[APP_BLOCK] PLAT_POOL, fx_wet[APP_BLOCK] PLAT_POOL,
               fx_drum[APP_BLOCK] PLAT_POOL;
static uint32_t fx_lead_n;
static uint8_t fx_live;                  /* an effect is on: this block goes through them */
static uint32_t efx_ran, efx_rest, efx_wet, efx_in;   /* (the tests) blocks worked out, blocks at rest, and how much
                                          * went in and came back */

static void lead_fx(int32_t *b, uint32_t n)
{
#ifdef PLAT_HOST
    int32_t was[FLT_BLOCK];
    memcpy(was, b, (n < FLT_BLOCK ? n : FLT_BLOCK) * sizeof *b);
    fx_in_abs += fx_measure(b, n, &fx_in_dif);
#endif
    flt_run(b, n);
#ifdef PLAT_HOST
    fx_out_abs += fx_measure(b, n, &fx_out_dif);
    if (memcmp(was, b, (n < FLT_BLOCK ? n : FLT_BLOCK) * sizeof *b))
        fx_same = 0;
#endif
    if (fx_live && fx_lead_n + n <= APP_BLOCK) {
        memcpy(fx_lead + fx_lead_n, b, n * sizeof *b);
        fx_lead_n += n;
    }
}

/* The oscilloscope (the home screen's OSCILLOSCOPE, as the stock FM-1's home shows the output): the sound as a line.
 * The screen asks for a picture (scope.arm) and the render takes one: it waits for the wave to go up through nothing,
 * so the line stands still from one picture to the next (or for SCOPE_WAIT frames, with no wave to wait for), then
 * keeps every scope.dec-th frame until the line is full, and says so (scope.ready). Off the page nothing asks, and
 * the render's part is one test a block. */
#define SCOPE_N 232u                     /* points: the line's width */
#define SCOPE_WAIT 2048u
static struct {
    volatile uint8_t arm, ready;         /* the screen's; the render's */
    uint8_t go;                          /* the render: the picture has begun */
    uint8_t dec, k;                      /* a point every dec frames; frames to the next */
    uint16_t at, wait;
    int32_t was;
    int16_t y[SCOPE_N];                  /* the sum before MASTER, 1/512 of its 24-bit scale */
} scope;

static void scope_run(const int32_t *b, uint32_t n)   /* audio interrupt, while a picture is asked for */
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        int32_t v = b[i];
        if (!scope.go) {
            if ((scope.was < 0 && v >= 0) || ++scope.wait >= SCOPE_WAIT) {
                scope.go = 1;
                scope.at = 0;
                scope.k = 0;
            }
            scope.was = v;
            if (!scope.go)
                continue;
        }
        if (scope.k) {
            scope.k--;
            continue;
        }
        scope.k = (uint8_t)(scope.dec ? scope.dec - 1u : 0u);
        v >>= 9;
        scope.y[scope.at++] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        if (scope.at >= SCOPE_N) {
            scope.go = 0;
            scope.wait = 0;
            scope.arm = 0;
            scope.ready = 1;
            return;
        }
    }
}

/* The audio's time. Twelve voices with the accompaniment and the effects can ask for more than a block has; a block
 * that is late is a click and a gap, where a voice given up is one note fading out in 0.7 ms. So before the time
 * runs out a voice is given up (sa_synth_shed: a released one first, else by the engine's order) and the engine's
 * limit comes down to what was sounding less one: when the load averaged over the last blocks (plat_cpu_pct: about
 * sixteen) reaches OVL_HIGH, and at once when a single block takes over 90 % (app_overload, from the platform).
 * At most one voice every OVL_HOLD blocks, since the average takes that long to show what the last one saved. The
 * limit goes back up a voice at a time after OVL_CALM blocks under OVL_LOW. Between the two marks nothing changes,
 * so a load that sits there neither loses voices nor gets them back. The screen reader gives the load now, the
 * highest since it was last asked, the voices sounding, the limit when it is down, and the voices given up. */
#define OVL_HIGH 84u
#define OVL_LOW 70u
#define OVL_HOLD 12u                     /* 70 ms */
#define OVL_CALM 345u                    /* 2 s */
static uint8_t ovl_lim = SA_TOTAL, ovl_hold;
static uint16_t ovl_calm;
static volatile uint8_t cpu_peak;        /* the highest load since the screen reader last gave it */
static volatile uint32_t ovl_sheds;      /* voices given up for time, since the start */
#ifdef PLAT_HOST
static uint8_t ovl_fake;                 /* (the tests: a load to see in place of the simulator's own, 0: none) */
#endif

static void ovl_shed(void)
{
    if (ovl_hold)
        return;
    if (sa_synth_voices() > 1u) {
        uint32_t lim = sa_synth_shed();
        ovl_sheds += lim < ovl_lim;      /* (at the least it goes to, nothing more is given up) */
        ovl_lim = (uint8_t)lim;
    }
    ovl_hold = OVL_HOLD;
    ovl_calm = 0;
}
void app_overload(void) { ovl_shed(); }   /* audio interrupt, after the block */

static void ovl_run(void)                /* audio interrupt, each block */
{
    uint32_t c = plat_cpu_pct();
#ifdef PLAT_HOST
    c = ovl_fake ? ovl_fake : 0u;        /* (the simulator's own load is the computer's: not looked at) */
#endif
    if (c > cpu_peak)
        cpu_peak = (uint8_t)(c > 255u ? 255u : c);
    if (ovl_hold)
        ovl_hold--;
    if (c >= OVL_HIGH) {
        ovl_shed();
    } else if (c >= OVL_LOW || ovl_lim >= SA_TOTAL) {
        ovl_calm = 0;
    } else if (++ovl_calm >= OVL_CALM) {
        ovl_calm = 0;
        ovl_lim = (uint8_t)sa_synth_limit(ovl_lim + 1u);
    }
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    /* the engine's sum is Q23 with one loud voice near full scale: a third of it, so a chord has room, and a soft
     * knee over 0.8 for what is left */
    const float g = 0.33f / 8388608.0f, mg = (float)master_q12 * (8388607.0f / 4096.0f);
    uint32_t i;
    if (mode_done != mode_seq) {
        mode_done = mode_seq;
        sa_synth_mono(set.mono);
        memset(snd_gate, 0, sizeof snd_gate);
    }
    ovl_run();
    midi_in();
    gl_run(n);
    beat_run(n);
    if (n > APP_BLOCK)
        n = APP_BLOCK;
    sa_synth_vibrato(vib_depth(), vib_rate_now);
    bri_run();
    fx_live = fx_on() != 0u;
    fx_lead_n = 0;
    sa_synth_render_mono(snd_mono, n);
#if EN_ANALOG
    {
        static const an_par_t FOUR = {90, 60, 70, 40, 0, 40, 8, 8, 5, 40, 80, 30};
        static const an_par_t TWO = {90, 60, 0, 0, 0, 40, 8, 8, 5, 40, 80, 30};
        static int32_t an_buf[SA_CTL];
        static uint8_t waves;
        uint32_t a;
        if (waves != (set.sound & 1u) + 1u) {
            waves = (uint8_t)((set.sound & 1u) + 1u);
            an_set(waves == 1u ? &FOUR : &TWO);
        }
        for (a = 0; a + SA_CTL <= n; a += SA_CTL) {
            memset(an_buf, 0, sizeof an_buf);
            an_render(an_buf, SA_CTL);
            lead_fx(an_buf, SA_CTL);
            for (i = 0; i < SA_CTL; i++)
                snd_mono[a + i] += an_buf[i];
        }
    }
#endif
#ifdef PLAT_HOST
    for (i = 0; i < n; i++) {                /* the pitch that sounds: where the wave goes up through 0 */
        if (hz_was < 0 && snd_mono[i] >= 0) {
            if (hz_n) {
                uint32_t per = hz_at - hz_last;
                hz_lo = hz_n == 1u || per < hz_lo ? per : hz_lo;
                hz_hi = hz_n == 1u || per > hz_hi ? per : hz_hi;
            } else {
                hz_first = hz_at;
            }
            hz_last = hz_at;
            hz_n++;
        }
        hz_was = snd_mono[i];
        hz_at++;
    }
#endif
    if (!fx_live) {
        dr_render(snd_mono, n);
    } else {
        /* what the effects are sent: the player's part; the bass and chords (the engine's sum less the player's)
         * and the drums by their sends. What they add joins the sum, which is otherwise as it was */
        const int32_t sb = set.fx.send_back, sd = set.fx.send_drums;
        for (i = fx_lead_n; i < n; i++)
            fx_lead[i] = 0;
        for (i = 0; i < n; i++)
            fx_bus[i] = sb ? fx_lead[i] + ((snd_mono[i] - fx_lead[i]) >> 7) * sb : fx_lead[i];
        if (sd) {
            memset(fx_drum, 0, n * sizeof *fx_drum);
            dr_render(fx_drum, n);
            for (i = 0; i < n; i++) {
                fx_bus[i] += (fx_drum[i] >> 7) * sd;
                snd_mono[i] += fx_drum[i];
            }
        } else {
            dr_render(snd_mono, n);
        }
        fx_tempo(hs_bpm10 ? hs_bpm10 : 1200u);
        if (fx_run(fx_bus, fx_wet, n)) {
            for (i = 0; i < n; i++)
                snd_mono[i] += fx_wet[i];
#ifdef PLAT_HOST
            efx_ran++;
            for (i = 0; i < n; i++) {
                efx_wet += (uint32_t)(fx_wet[i] < 0 ? -fx_wet[i] : fx_wet[i]) >> 12;
                efx_in += (uint32_t)(fx_bus[i] < 0 ? -fx_bus[i] : fx_bus[i]) >> 12;
            }
        } else {
            efx_rest++;
#endif
        }
    }
    if (scope.arm)
        scope_run(snd_mono, n);
    for (i = 0; i < n; i++) {
        float y = (float)snd_mono[i] * g, a = y < 0.0f ? -y : y;
        if (a > 0.8f) {
            float t = (a - 0.8f) * 5.0f;
            a = 0.8f + 0.2f * t / (1.0f + t);
            y = y < 0.0f ? -a : a;
        }
        lr[2 * i] = lr[2 * i + 1] = (int32_t)(y * mg);
    }
}

void app_panic(void)
{
    sa_synth_all_sound_off();
#if EN_ANALOG
    an_all_off();
#endif
    memset(snd_gate, 0, sizeof snd_gate);
}

#define DRUM_TUNE_LO 20u                 /* a drum's page: how far its tune (Hz) and decay (ms) go */
#define DRUM_TUNE_HI 8000u
#define DRUM_DECAY_LO 4u
#define DRUM_DECAY_HI 2000u
_Static_assert(sizeof(settings_t) <= PLAT_STORE_MAX, "the settings fit one stored object");

static void sq_defaults(void)            /* no pattern plays; sixteen empty ones of sixteen steps, in sixteenths */
{
    memset(&set.sq, 0, sizeof set.sq);
    set.sq.rate = 2;
    set.sq.gate = 50;
    memset(set.sq.len, SQ_NSTEP, sizeof set.sq.len);
}

static int sq_valid(void)
{
    uint32_t i, j;
    if (set.sq.mode >= SQ_NMODE || set.sq.pat >= SQ_NPAT || set.sq.rate > 3u || set.sq.gate < 20u || set.sq.gate > 100u)
        return 0;
    for (i = 0; i < SQ_NPAT; i++) {
        if (set.sq.len[i] < 1u || set.sq.len[i] > SQ_NSTEP)
            return 0;
        for (j = 0; j < SQ_NSTEP; j++)
            if (set.sq.note[i][j] > 128u)
                return 0;
    }
    return 1;
}

static void settings_defaults(void)
{
    uint32_t i;
    set.magic = SET_MAGIC;
    set.octave = 0;
    set.source = SRC_SCALE;
    set.fix = FIX_CORRECTIVE;
    set.fix_opt = 0;
    set.layout = 1;
    set.interrupt = 1;
    set.sound = 0;
    set.ble_off = 0;
    set.chord_name = 0;
    set.arp_rate = 2;
    set.arp_oct = 1;
    set.arp_mode = 0;
    set.acc_change = 0;
    set.was_colour = 0;
    set.arp_gate = 50;
    set.arp_swing = 50;
    set.listen = LS_ANY;
    set.channel = 0;
    set.bend_up = set.bend_dn = 0;
    set.vib_depth = set.vib_rate = set.pressure = set.gliss = 0;
    set.follow = 0;
    set.dim = 0;
    set.walk = 0;
    memset(&set.dp, 0, sizeof set.dp);
    memset(&set.dq, 0, sizeof set.dq);
    memset(set.arp_own, 0, sizeof set.arp_own);
    set.arp_src = 0;
    set.res_a = set.res_b = set.res_c = set.res_unit = set.res_form = 0;
    set.transpose = 0;
    set.mono = 0;
    set.glide = 0;
    set.acc_style = 0;
    set.acc_pat = 0;
    set.acc_level = 100;
    set.acc_bass = 0;
    set.acc_chroma = 0;
    set.acc_bsound = ACC_BASS_SOUND;
    set.acc_csound = ACC_CHORD_SOUND;
    set.acc_boct = 1;
    set.acc_move = ACC_MOVE_MIXED;
    set.acc_dlevel = 100;
    set.acc_ratio = POLY_ONE;
    set.acc_ptgt = PT_ALL;
    for (i = 0; i < DR_N; i++)
        set.drum[i] = *dr_made(i);
    set.acc_meter = 0;
    set.acc_pfeel = PF_EVEN;
    set.acc_mtgt = 0;
    fx_defaults(&set.fx);
    sq_defaults();
    memset(&set.ch, 0, sizeof set.ch);
    set.quant = 0;
    set.fills = 0;
}

static void settings_apply(void)         /* main loop: the settings as they are, given to the synth and the accompaniment */
{
    uint32_t i;
    res_dirty = 1;                       /* (RESULTANT is made from them: again, after a reset or a load) */
    if (!sound_listed(set.sound))
        set.sound = 0;
    sound_load(set.sound, 0);            /* (as made, or as it was kept; the effects are the settings') */
    voice_mode();
    if (!sound_listed(set.acc_bsound))
        set.acc_bsound = ACC_BASS_SOUND;
    if (!sound_listed(set.acc_csound))
        set.acc_csound = ACC_CHORD_SOUND;
    for (i = 0; i < DR_N; i++)
        dr_par[i] = set.drum[i];
    tr_now = set.transpose;
    gl_speed = set.gliss;
    vib_rate_now = (uint8_t)vib_set_rate();
    acc_style_want = set.acc_style;
    acc_pat_want = set.acc_pat;
    acc_bass_want = set.acc_bass;
    acc_chroma_want = set.acc_chroma;
    acc_boct_want = set.acc_boct;
    acc_move_want = set.acc_move;
    acc_walk_want = (uint8_t)walk_mode();
    dp_build();
    poly_want = set.acc_ratio;
    ptgt_want = set.acc_ptgt;
    meter_want = (uint8_t)meter8_of(set.acc_meter);
    pfeel_want = set.acc_pfeel;
    mtgt_want = set.acc_mtgt;
    acc_sounds();
    acc_levels();
    fx_set(&set.fx);
}

#if FM1B_BT_AUDIO
static void phn_reset(void);
#endif
void app_init(void)
{
    uint32_t i;
    int n;
#if FM1B_BT_AUDIO
    phn_reset();
#endif
#if FM1B_WIFI_OWN
    wifi_rec_loaded = 0;
    (void)plat_net_udp_open(WU_PORT, wu_rx, 0);
#endif
    sa_synth_init();
#if EN_ANALOG
    an_init();
#endif
    flt_init();
    fx_init();
#if EN_ANALOG
    sa_synth_lead_fx(0);                 /* (the filter and the sends take the analogue voices: app_render) */
#else
    sa_synth_lead_fx(lead_fx);
#endif
    dr_init();
    for (i = 0; i < NACT; i++)
        act[i].orig = -1;
    n = plat_store_load(OBJ_SETTINGS, &set, sizeof set);
    if (n >= (int)__builtin_offsetof(settings_t, drum) && set.magic == SET_MAGIC_6) {   /* the layout before: all of it is kept */
        set.magic = SET_MAGIC;
        set.acc_bsound = set.acc_bsound ? (uint8_t)(set.acc_bsound - 1u) : ACC_BASS_SOUND;
        set.acc_csound = set.acc_csound ? (uint8_t)(set.acc_csound - 1u) : ACC_CHORD_SOUND;
        set.acc_ptgt = PT_ALL;           /* (a polyrhythm is over everything unless narrowed) */
        for (i = 0; i < DR_N; i++)
            set.drum[i] = *dr_made(i);
        n = (int)sizeof set;
        set_dirty = 1;
    }
    /* the settings as kept before the bar's length was one of them (a record that ends after the drums): the rest
     * is kept, and the bar is the style's own */
    if (n >= (int)__builtin_offsetof(settings_t, acc_meter) && n < (int)__builtin_offsetof(settings_t, acc_pfeel)
        && set.magic == SET_MAGIC) {
        n = (int)__builtin_offsetof(settings_t, transpose);
        set.acc_meter = set.acc_mtgt = 0;
        set.acc_pfeel = PF_EVEN;
        set_dirty = 1;
    }
    if ((set.acc_meter && (set.acc_meter < METER_LO || set.acc_meter > METER_ODD_HI)) || set.acc_mtgt >= 4u)
        set.acc_meter = set.acc_mtgt = 0;    /* (where the record was as long with nothing there) */
    /* .. and as kept before a polyrhythm had two ways: a record that ends before the choice, or has nothing that is
     * one there, is EVEN */
    if (n >= (int)__builtin_offsetof(settings_t, acc_pfeel) && n < (int)__builtin_offsetof(settings_t, transpose)
        && set.magic == SET_MAGIC) {
        n = (int)__builtin_offsetof(settings_t, transpose);
        set.acc_pfeel = PF_EVEN;
        set_dirty = 1;
    }
    if (set.acc_pfeel >= PF_N)
        set.acc_pfeel = PF_EVEN;
    /* .. and as kept before the transpose and the arp's pattern (release 0.4.0's record ends before them): the rest
     * is kept, with no transpose and the arp going up */
    if (n >= (int)__builtin_offsetof(settings_t, transpose) && n < (int)__builtin_offsetof(settings_t, acc_change)
        && set.magic == SET_MAGIC) {
        n = (int)__builtin_offsetof(settings_t, acc_change);
        set.transpose = 0;
        set.arp_mode = 0;
        set_dirty = 1;
    }
    /* .. and before the accompaniment's CHANGE ON, or before what came after it (the colours' depth, the arp's
     * gate and swing, LISTEN TO): what the record does not reach is as at a first start (CHANGE ON the next step,
     * as it was) */
    if (n >= (int)__builtin_offsetof(settings_t, acc_change) && n < (int)sizeof set && set.magic == SET_MAGIC) {
        for (i = (uint32_t)n; i < sizeof set; i++)
            ((uint8_t *)&set)[i] = 0;
        if (n < (int)(__builtin_offsetof(settings_t, fx) + sizeof set.fx))
            fx_defaults(&set.fx);        /* (before the effects: all off, their values as made) */
        if (n < (int)(__builtin_offsetof(settings_t, sq) + sizeof set.sq))
            sq_defaults();               /* (before the sequencer: no pattern plays, all sixteen empty) */
        n = (int)sizeof set;
        set_dirty = 1;
    }
    if (set.layout != 1u) {              /* kept by a build with twelve modes: the same mode, its options apart */
        static const uint8_t TO[12][2] = {{FIX_CORRECTIVE, 0}, {FIX_FILTER, 0}, {FIX_STACK, 0}, {FIX_STACK, FO_WHITE},
                                          {FIX_DEGREES, 0}, {FIX_THIRDS, 0}, {FIX_VOICING, 0}, {FIX_BLOCK, 0},
                                          {FIX_RHY, 0}, {FIX_RHY, FO_HARM}, {FIX_RHY, FO_UNITS},
                                          {FIX_RHY, FO_UNITS | FO_HARM}};
        const uint32_t was = set.fix < 12u ? set.fix : 0u;
        set.fix = TO[was][0];
        set.fix_opt = TO[was][1];
        set.layout = 1;
        set_dirty = 1;
    }
    if (set.fix_opt > 7u)
        set.fix_opt = 0;
    if (!fx_valid(&set.fx))
        fx_defaults(&set.fx);
    if (!sq_valid())
        sq_defaults();
    if (set.ch.mode >= SQ_NMODE || set.ch.tune >= CHANT_N || set.ch.start > 11u || set.ch.rate > 4u || set.ch.oct < -2
        || set.ch.oct > 2 || set.ch.gate > 100u || (set.ch.gate && set.ch.gate < 20u) || set.ch.follow >= CHF_N)
        memset(&set.ch, 0, sizeof set.ch);
    if (set.quant > 1u)
        set.quant = 0;
    if (set.fills >= FL_N)
        set.fills = 0;
    if (set.acc_change > CH_N)
        set.acc_change = 0;
    if (set.arp_gate < 20u || set.arp_gate > 100u)
        set.arp_gate = 50;
    if (set.arp_swing < 50u || set.arp_swing > 75u)
        set.arp_swing = 50;
    if (set.listen >= LS_N)
        set.listen = LS_ANY;
    if (set.channel > 16u || (set.channel && ch_taken(set.channel - 1u)))
        set.channel = 0;
    if (set.bend_up > BEND_MAX + 1u)
        set.bend_up = 0;
    if (set.bend_dn > BEND_MAX + 1u)
        set.bend_dn = 0;
    if (set.vib_depth > 127u)
        set.vib_depth = 0;
    if (set.vib_rate && (set.vib_rate < VIB_RATE_LO || set.vib_rate > VIB_RATE_HI))
        set.vib_rate = 0;
    if (set.pressure >= PRS_N)
        set.pressure = 0;
    if (set.follow > FH_N)
        set.follow = 0;
    if (set.dim >= DIM_N)
        set.dim = 0;
    if (set.walk > 3u)
        set.walk = 0;
    if (set.dp.use > DP_NPAT || set.dp.pat >= DP_NPAT)
        set.dp.use = set.dp.pat = 0;
    if (set.dq.use_bass > 1u || set.dq.use_chord > 1u || set.dq.chain_on > 1u)
        memset(&set.dq, 0, sizeof set.dq);
    for (i = 0; i < DP_NPAT; i++) {
        if (set.dp.len[i] > DP_NSTEP)
            set.dp.len[i] = 0;
        if (set.dp.grid[i] > 1u)
            set.dp.grid[i] = 0;
    }
    if (set.gliss > GLISS_MAX)
        set.gliss = 0;
    if (set.transpose < -TRANSPOSE_MAX || set.transpose > TRANSPOSE_MAX)
        set.transpose = 0;
    if (set.arp_mode >= ARP_NMODE)
        set.arp_mode = 0;
    if (set.arp_src >= ARPS_N)
        set.arp_src = 0;
    if (set.res_a > 9u || set.res_b > 9u || set.res_c > 9u || set.res_unit > RES_U_N || set.res_form > 3u)
        set.res_a = set.res_b = set.res_c = set.res_unit = set.res_form = 0;
    for (i = 0; i < DR_N; i++)
        if (set.drum[i].tune < DRUM_TUNE_LO || set.drum[i].tune > DRUM_TUNE_HI || set.drum[i].decay < DRUM_DECAY_LO
            || set.drum[i].decay > DRUM_DECAY_HI || set.drum[i].tone > 127u || set.drum[i].snap > 127u || set.drum[i].level > 127u)
            n = -1;
    if (n != (int)sizeof set || set.magic != SET_MAGIC
        || set.octave < -2 || set.octave > 2 || set.source >= SRC_N || set.fix >= FIX_N || set.interrupt > 1u
        || set.ble_off > 1u || set.chord_name > 1u || set.arp_rate > 3u || set.arp_oct < 1u || set.arp_oct > 3u || set.mono > 1u || set.glide > 99u
        || set.acc_style >= NSTYLES || set.acc_pat >= ACC_NCHORD_PATS || set.acc_level > 127u
        || set.acc_bass >= ACC_NBASSES || set.acc_chroma > 3u || set.acc_boct >= ACC_NBOCT || set.acc_move > 3u
        || set.acc_dlevel > 125u || set.acc_ratio >= NPOLY || set.acc_ptgt >= PT_N)
        settings_defaults();
    sounds_boot();
    clk_start(&clk);
    beat_n = 0;
    beat_at = 0;
    clk_rate_start(&poly, 1, 1);
    settings_apply();
}

int ens_ble_off(void) { return set.ble_off; }

/* --------------------------------------------------------------------- UI --- */
/* The pages. PG_HOME is the harmony view, where the FM-1 starts and HOME returns; PG_MENU is the home screen, the list
 * of all of them (HOME from the harmony view). */
enum { PG_HOME, PG_ROOMS, PG_ENV, PG_LFO, PG_EDIT, PG_STYLES, PG_MENU, PG_SOUNDS, PG_DRUMS, PG_SETUP, PG_FILTER,
       PG_DESIGN, PG_SEQ, PG_BANK, PG_SCOPE, PG_DPAT, PG_CHANT, PG_CREDITS };     /* (PG_DESIGN: the sound design's four pages, listed from the home screen;
                                          * PG_SEQ: the step sequencer, SEQ twice; PG_BANK: a bank came in from a
                                          * computer and the screen asks where it goes) */
#define PG_LIST(p) ((p) == PG_MENU || (p) == PG_SOUNDS || (p) == PG_DESIGN)
#define PG_OWN_KNOBS(p) ((p) >= PG_ENV && !PG_LIST(p) && (p) != PG_SCOPE && (p) != PG_CREDITS)   /* K1 to K4 are the page's there */
/* .. and here they have nothing to set, nor has ALGORITHM: the harmony view's K1 to K4 do not act out of sight */
#define PG_STILL(p) ((p) == PG_ROOMS || (p) == PG_MENU || (p) == PG_DESIGN || (p) == PG_SETUP || (p) == PG_CREDITS)
#define TITLE_MS 1800u                   /* the title at switch-on stays this long, unless something is touched */
#define TITLE_STEP_MS 70u                /* .. its pieces appearing this far apart */
#define PG_VOICE(p) (((p) >= PG_ENV && (p) <= PG_EDIT) || (p) == PG_FILTER)   /* the voice's pages */
#define ACC_KEYS 12u                     /* PLAY running: the lowest octave of keys chooses the bottom note */
/* EDIT, as the panel prints it over the black keys: OP1 .. OP6, PIT, GLO choose what K1 to K4 edit; MONO and POLY
 * switch the voices. SELECT moves through an operator's three rows. */
enum { SC_OP1, SC_PIT = 6, SC_GLO, SC_N };
static const uint8_t EDIT_KEY[10] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22};   /* the labelled black keys, left to right */
enum { PK_NONE, PK_TW, PK_OP, PK_VOICE, PK_GLIDE, PK_GLISS, PK_FX, PK_ALG };   /* (PK_FX: byte `at` of set.fx;
                                                                                * PK_ALG: the algorithm, as ALGO's) */
typedef struct {
    const char *name;
    uint8_t kind, at;                    /* PK_TW: tw[at]; PK_OP: byte `at` of the operator; PK_VOICE: of the voice */
    int16_t lo, hi, bias, step;          /* shown as the value - bias */
} par_t;
static const par_t PAR_ENV[4] = {{"ATTACK", PK_TW, TW_ATK, -60, 60, 0, 3}, {"DECAY", PK_TW, TW_DEC, -60, 60, 0, 3},
    {"SUSTAIN", PK_TW, TW_SUS, -60, 60, 0, 3}, {"RELEASE", PK_TW, TW_REL, -60, 60, 0, 3}};
/* LFO: the four that shape it; SELECT: its wave, whether a key starts it again, and how far it reaches the pitch */
#define LFO_ROWS 2u
static const par_t PAR_LFO[LFO_ROWS][4] = {
    {{"SPEED", PK_TW, TW_LSPD, 0, 99, 0, 3}, {"DELAY", PK_TW, TW_LDLY, 0, 99, 0, 3},
     {"PITCH", PK_TW, TW_LPIT, 0, 99, 0, 3}, {"AMP", PK_TW, TW_LAMP, 0, 99, 0, 3}},
    {{"WAVE", PK_VOICE, 142, 0, 5, 0, 1}, {"KEY SYNC", PK_VOICE, 141, 0, 1, 0, 1},
     {"PIT SENS", PK_VOICE, 143, 0, 7, 0, 1}, {0, PK_NONE, 0, 0, 0, 0, 0}}};
/* GLO: the tone's four, laid over the voice; SELECT: the voice's own algorithm, feedback, and oscillator sync */
#define GLO_ROWS 2u
static const par_t PAR_GLO[GLO_ROWS][4] = {
    {{"BRIGHT", PK_TW, TW_BRI, -64, 63, 0, 4}, {"FEEDBACK", PK_TW, TW_FB, -7, 7, 0, 1},
     {"RATIO", PK_TW, TW_RATIO, -8, 8, 0, 1}, {"DETUNE", PK_TW, TW_DET, 0, 126, 0, 6}},
    {{"ALGORITHM", PK_ALG, 0, 0, 31, -1, 1}, {"FB LEVEL", PK_VOICE, 135, 0, 7, 0, 1},
     {"OSC SYNC", PK_VOICE, 136, 0, 1, 0, 1}, {0, PK_NONE, 0, 0, 0, 0, 0}}};
static const par_t PAR_FLT[2][4] = {     /* the filter's page (FX): what is heard; then how it moves (SELECT) */
    {{"CUTOFF", PK_TW, TW_FCUT, 0, 127, 0, 2}, {"RESO", PK_TW, TW_FRES, 0, 127, 0, 4},
     {"ENV AMT", PK_TW, TW_FENV, -63, 63, 0, 3}, {"DRIVE", PK_TW, TW_FDRV, 0, 127, 0, 4}},
    {{"KEY TRACK", PK_TW, TW_FKEY, 0, 100, 0, 5}, {"ENV ATK", PK_TW, TW_FATK, 0, 99, 0, 3},
     {"ENV DEC", PK_TW, TW_FDEC, 0, 99, 0, 3}, {0, PK_NONE, 0, 0, 0, 0, 0}}};
/* .. and after the filter's two rows (SELECT goes round them all), the effects: a row each for the chorus, the
 * delay and the reverb, K4 switching it on or off as the FM-1's own firmware has it, and a row for the sends */
#define FXO(f) ((uint8_t)__builtin_offsetof(fx_par_t, f))
#define FX_ROWS 6u                       /* the page's rows: the filter's two, then these four */
static const par_t PAR_FX[FX_ROWS - 2u][4] = {
    {{"RATE", PK_FX, FXO(cho_rate), 0, 127, 0, 4}, {"DEPTH", PK_FX, FXO(cho_depth), 0, 127, 0, 4},
     {"MIX", PK_FX, FXO(cho_mix), 0, 127, 0, 4}, {"ON/OFF", PK_FX, FXO(cho_on), 0, 1, 0, 1}},
    {{"TIME", PK_FX, FXO(dly_time), 0, FX_NTIME - 1, 0, 1}, {"REPEATS", PK_FX, FXO(dly_fb), 0, 100, 0, 5},
     {"MIX", PK_FX, FXO(dly_mix), 0, 127, 0, 4}, {"ON/OFF", PK_FX, FXO(dly_on), 0, 1, 0, 1}},
    {{"TYPE", PK_FX, FXO(rev_type), 0, FX_NTYPE - 1, 0, 1}, {"DECAY", PK_FX, FXO(rev_decay), 0, 127, 0, 4},
     {"MIX", PK_FX, FXO(rev_mix), 0, 127, 0, 4}, {"ON/OFF", PK_FX, FXO(rev_on), 0, 1, 0, 1}},
    {{"BACKING", PK_FX, FXO(send_back), 0, 127, 0, 4}, {"DRUMS", PK_FX, FXO(send_drums), 0, 127, 0, 4},
     {0, PK_NONE, 0, 0, 0, 0, 0}, {0, PK_NONE, 0, 0, 0, 0, 0}}};
static const char *const FX_ROW_NAME[FX_ROWS] = {"CUTOFF AND DRIVE", "KEY AND ENVELOPE", "CHORUS", "DELAY", "REVERB",
                                                 "SENDS"};
/* PIT: the transpose and the glides; SELECT: the pitch envelope's four rates, then its four levels (50: no bend) */
#define PIT_ROWS 3u
static const par_t PAR_PIT[PIT_ROWS][4] = {
    {{"TRANSPOSE", PK_VOICE, 144, 0, 48, 24, 1}, {"GLIDE", PK_GLIDE, 0, 0, 99, 0, 3},
     {"GLISS", PK_GLISS, 0, 0, GLISS_MAX, 0, 1}, {0, PK_NONE, 0, 0, 0, 0, 0}},
    {{"RATE 1", PK_VOICE, 126, 0, 99, 0, 3}, {"RATE 2", PK_VOICE, 127, 0, 99, 0, 3},
     {"RATE 3", PK_VOICE, 128, 0, 99, 0, 3}, {"RATE 4", PK_VOICE, 129, 0, 99, 0, 3}},
    {{"LEVEL 1", PK_VOICE, 130, 0, 99, 50, 3}, {"LEVEL 2", PK_VOICE, 131, 0, 99, 50, 3},
     {"LEVEL 3", PK_VOICE, 132, 0, 99, 50, 3}, {"LEVEL 4", PK_VOICE, 133, 0, 99, 50, 3}}};
/* An operator's six rows, every value a DX7 has for it: its level and pitch; its envelope's four rates (99 the
 * fastest) and four levels; how velocity, the LFO, and the key's height reach it, and whether its pitch is fixed; its
 * level along the keyboard (the break point, and how deep to its left and right); the shapes of those two slopes */
#define OP_ROWS 6u
static const par_t PAR_OP[OP_ROWS][4] = {
    {{"LEVEL", PK_OP, 16, 0, 99, 0, 3}, {"RATIO", PK_OP, 18, 0, 31, 0, 1}, {"FINE", PK_OP, 19, 0, 99, 0, 3},
     {"DETUNE", PK_OP, 20, 0, 14, 7, 1}},
    {{"RATE 1", PK_OP, 0, 0, 99, 0, 3}, {"RATE 2", PK_OP, 1, 0, 99, 0, 3}, {"RATE 3", PK_OP, 2, 0, 99, 0, 3},
     {"RATE 4", PK_OP, 3, 0, 99, 0, 3}},
    {{"LEVEL 1", PK_OP, 4, 0, 99, 0, 3}, {"LEVEL 2", PK_OP, 5, 0, 99, 0, 3}, {"LEVEL 3", PK_OP, 6, 0, 99, 0, 3},
     {"LEVEL 4", PK_OP, 7, 0, 99, 0, 3}},
    {{"VELOCITY", PK_OP, 15, 0, 7, 0, 1}, {"KEY RATE", PK_OP, 13, 0, 7, 0, 1}, {"AMP MOD", PK_OP, 14, 0, 3, 0, 1},
     {"FIXED HZ", PK_OP, 17, 0, 1, 0, 1}},
    {{"BREAK PT", PK_OP, 8, 0, 99, 0, 1}, {"L DEPTH", PK_OP, 9, 0, 99, 0, 3}, {"R DEPTH", PK_OP, 10, 0, 99, 0, 3},
     {0, PK_NONE, 0, 0, 0, 0, 0}},
    {{"L CURVE", PK_OP, 11, 0, 3, 0, 1}, {"R CURVE", PK_OP, 12, 0, 3, 0, 1}, {0, PK_NONE, 0, 0, 0, 0, 0},
     {0, PK_NONE, 0, 0, 0, 0, 0}}};
static const char *const OP_ROW_NAME[OP_ROWS] = {"LEVEL AND PITCH", "ENVELOPE RATES", "ENVELOPE LEVELS",
                                                 "VELOCITY AND LFO", "KEY SCALING", "SCALING CURVES"};
static const char *const PIT_ROW_NAME[PIT_ROWS] = {"TRANSPOSE AND GLIDE", "ENVELOPE RATES", "ENVELOPE LEVELS"};
static const char *const GLO_ROW_NAME[GLO_ROWS] = {"TONE", "ALGORITHM"};
static const char *const LFO_ROW_NAME[LFO_ROWS] = {"SPEED AND DEPTH", "WAVE"};
static struct {
    char msg[2][24];
    uint32_t msg_until;
    uint32_t keys, btn;
    int8_t key_orig[NKEYS];              /* the note each held key sent in (before mapping): its note off */
    uint32_t rec_t;
    uint32_t home_t;                     /* HOME went down then */
    uint8_t home_dn;                     /* .. and is down still, its hold not yet acted */
    uint32_t low_at;                     /* LOW BATTERY was last said then */
    uint8_t low;                         /* the battery is at its lowest level, on the cell */
    uint32_t seq;                        /* the harmonic state drawn */
    uint32_t arp_seq, arp_map;           /* the harmony and mapping the arp's notes were taken in */
    uint32_t arp_keys, arp_keys_set;     /* the keys in the arp (held, or latched), and the ones its list was made of */
    uint8_t arp_order[NKEYS], arp_norder; /* .. in the order they went down (AS PLAYED) */
    uint8_t arp_mode_set;                /* .. and the pattern the list was made for */
    uint8_t arp_latch;
    uint8_t arp_src_set;                 /* set.arp_src as the arp's list was last made */
    uint8_t arp_held, arp_used;          /* ARP is down; a knob was turned under it (so letting go changes nothing) */
    uint8_t arp_rec;                     /* the arp's own pattern is being entered: the steps so far + 1; 0: not */
    uint8_t lfo_held, lfo_used;          /* LFO the same: held, it is the vibrato; K1 and K3 under it set it */
    uint32_t lfo_t;                      /* .. and when it went down */
    uint8_t advrow;                      /* ADVANCED's row when it was last left (SEL opens it there) */
    uint8_t oct_held;                    /* bit 0 OCT- is down, bit 1 OCT+; bit 2: it was used held (no octave step) */
    uint8_t play_held, play_used;        /* PLAY the same: K1 under it is the accompaniment's level */
    uint8_t acc_part;                    /* SEQ's page: what PRESET sets there: 0 the bass's sound, 1 the chords', 2 the
                                          * drums' level */
    int8_t bottom_key;                   /* the key that chose the bottom note, or -1 */
    uint32_t alive, alive_at;            /* hs_alive as last seen, and when it last moved */
    uint32_t here_at, here_n;            /* when it last said it is there (0: never), and how often it has */
    uint8_t here_to;                     /* .. and to which output */
    uint8_t lost;                        /* a host was there and has sent nothing for HOST_LOST_MS */
    uint8_t page;                        /* PG_*: the instrument; the ensembles (SEL); the voice's ENV, LFO, EDIT */
    uint8_t pick;                        /* the list's cursor */
    uint8_t sect, row;                   /* EDIT: SC_*, and the operator's row */
    uint8_t reset_arm;                   /* RESET EVERYTHING turned to YES: SEL does it (left by any other move) */
    uint8_t drum_arm;                    /* DRUMS, PRESET: the drum as it was made, once SEL says so */
    uint8_t fact_arm;                    /* FACTORY SOUNDS turned to THIS SOUND (1) or ALL SOUNDS (2): SEL does it */
    uint8_t save_dn, save_pick;          /* SAVE is down, its press not yet acted; held long enough, or PRESET turned
                                          * with it: letting go keeps the sound */
    uint8_t save_to;                     /* .. in this place */
    uint32_t save_t;                     /* .. since then */
    uint8_t bank_back;                   /* the page the bank's question took the place of */
    uint8_t boot_home;                   /* HOME held at switch-on: 1 watched, 2 over */
    uint32_t boot_at, boot_t0;
    uint8_t menu, drum, setrow;          /* the cursors of the home screen, the drums' page, and the settings' */
    uint8_t dprow, dpdeg;                /* a pattern's page: the row under the cursor (DP_ROWS), and the note K4
                                          * chose for the bass's steps (1..DPB_N; 0: the first) */
    uint8_t design, frow;                /* .. of the sound design's list, and the filter's row of knobs */
    uint8_t lrow;                        /* .. and the LFO's */
    uint8_t sq_cur, sq_rec;              /* the sequencer's page: the step under the cursor; REC is on (a key writes
                                          * its note there and the cursor moves on) */
    uint8_t sq_rec_dn;                   /* REC is down there, its hold not yet acted */
    uint32_t sq_rec_t;                   /* .. since then */
    uint8_t hot;                         /* a page of the voice: the knob turned last (1..4), while its message shows */
    uint8_t msg_name;                    /* the message's second part is a note's or an ensemble's name (name_draw) */
    uint8_t title, title_st;             /* the title is showing; how much of it is drawn */
    uint32_t title_at;
    uint32_t pick_seq, pick_at;          /* rl_seq when the list was asked for, and when */
    uint32_t touch_at;                   /* when a key, a button, a knob, or MASTER last moved (the screen's dimming) */
    uint8_t dimmed;
    uint16_t vol;                        /* MASTER as last shown, 0..4096; 0xFFFF: not read yet */
    uint32_t scope_at;                   /* when the oscilloscope last drew */
    uint8_t redraw;
} ui;

static const par_t *par_at(uint32_t j)   /* what K(j + 1) edits on the page shown */
{
    return ui.page == PG_ENV ? &PAR_ENV[j] : ui.page == PG_LFO ? &PAR_LFO[ui.lrow % LFO_ROWS][j]
        : ui.page == PG_FILTER ? (ui.frow < 2u ? &PAR_FLT[ui.frow][j] : &PAR_FX[(ui.frow - 2u) % (FX_ROWS - 2u)][j])
        : ui.sect == SC_GLO ? &PAR_GLO[ui.row % GLO_ROWS][j]
        : ui.sect == SC_PIT ? &PAR_PIT[ui.row % PIT_ROWS][j] : &PAR_OP[ui.row % OP_ROWS][j];
}

static uint32_t edit_rows(void)          /* EDIT: the rows SELECT goes through in the section chosen */
{
    return ui.sect == SC_GLO ? GLO_ROWS : ui.sect == SC_PIT ? PIT_ROWS : OP_ROWS;
}

static uint8_t *par_byte(const par_t *p)  /* the voice's byte (the operators are stored the sixth first) */
{
    return &snd_base[p->kind == PK_OP ? (5u - ui.sect) * 21u + p->at : p->at];
}

static int32_t par_get(const par_t *p)
{
    return p->kind == PK_TW ? tw[p->at] : p->kind == PK_GLIDE ? set.glide : p->kind == PK_GLISS ? set.gliss
        : p->kind == PK_FX ? ((const uint8_t *)&set.fx)[p->at] : p->kind == PK_ALG ? snd_alg : *par_byte(p);
}

static void changed(void);
static void par_set(const par_t *p, int32_t v)
{
    v = clamp(v, p->lo, p->hi);
    if (p->kind == PK_TW) {
        tw[p->at] = (int16_t)v;
    } else if (p->kind == PK_GLIDE) {
        set.glide = (uint8_t)v;
        voice_mode();
        changed();
        return;
    } else if (p->kind == PK_GLISS) {
        set.gliss = (uint8_t)v;
        gl_speed = set.gliss;
        changed();
        return;
    } else if (p->kind == PK_FX) {       /* an effect's: kept with the settings, whatever the sound */
        ((uint8_t *)&set.fx)[p->at] = (uint8_t)v;
        fx_set(&set.fx);
        changed();
        return;
    } else if (p->kind == PK_ALG) {
        snd_alg = (uint8_t)v;
    } else {
        *par_byte(p) = (uint8_t)v;
    }
    sound_apply();
}

static void par_text(const par_t *p, char *t)   /* its value as shown: signed where the range has a middle */
{
    int32_t v = par_get(p) - p->bias;
    t[0] = 0;
    if (p->kind == PK_TW && p->at == TW_FCUT && v >= (int32_t)FLT_OPEN) {
        text_cat(t, "OPEN");
        return;
    }
    if (p->kind == PK_GLISS && !v) {
        text_cat(t, "OFF");
        return;
    }
    if (p->kind == PK_FX && (p->at == FXO(cho_on) || p->at == FXO(dly_on) || p->at == FXO(rev_on))) {
        text_cat(t, v ? "ON" : "OFF");
        return;
    }
    if (p->kind == PK_FX && p->at == FXO(rev_type)) {
        text_cat(t, fx_type_name((uint32_t)v));
        return;
    }
    if (p->kind == PK_FX && p->at == FXO(dly_time)) {   /* a note value at the tempo, or a time: "1/8D", "240MS" */
        if (fx_time_name((uint32_t)v)) {
            text_cat(t, fx_time_name((uint32_t)v));
        } else {
            int_text((int32_t)fx_time_ms((uint32_t)v, 1200), t);
            text_cat(t, "MS");
        }
        return;
    }
    if ((p->kind == PK_OP && p->at == 17u) || (p->kind == PK_VOICE && (p->at == 136u || p->at == 141u))) {
        text_cat(t, v ? "ON" : "OFF");   /* a fixed pitch, the oscillators' sync, the LFO's */
        return;
    }
    if (p->kind == PK_OP && (p->at == 11u || p->at == 12u)) {   /* a scaling curve: down or up, straight or bent */
        static const char *const CURVE[4] = {"-LIN", "-EXP", "+EXP", "+LIN"};
        text_cat(t, CURVE[v & 3]);
        return;
    }
    if (p->kind == PK_VOICE && p->at == 142u) {
        static const char *const WAVE[6] = {"TRI", "SAW DN", "SAW UP", "SQUARE", "SINE", "S+HOLD"};
        text_cat(t, WAVE[v < 6 ? v : 0]);
        return;
    }
    if (p->kind == PK_OP && p->at == 8u) {   /* the break point as its key: 0 is A-1, 39 C3 (a DX7's C3: middle C) */
        static const char *const KEY[12] = {"A", "A#", "B", "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#"};
        text_cat(t, KEY[v % 12]);
        int_text((v + 9) / 12 - 1, t + (KEY[v % 12][1] ? 2 : 1));
        return;
    }
    if ((p->lo - p->bias) < 0 && v > 0)
        text_cat(t, "+");
    int_text(v, t + (t[0] != 0));
}

static void text_ncat(char *d, uint32_t cap, const char *s)   /* .. into d[cap], cut where it is full */
{
    uint32_t n = 0;
    while (n < cap && d[n])
        n++;
    while (*s && n + 1u < cap)
        d[n++] = *s++;
    if (n < cap)
        d[n] = 0;
}

static void text_cat(char *d, const char *s)
{
    while (*d)
        d++;
    while (*s)
        *d++ = *s++;
    *d = 0;
}

static void int_text(int32_t v, char *b)
{
    char t[12];
    int n = 0;
    uint32_t u = (uint32_t)(v < 0 ? -v : v);
    do
        t[n++] = (char)('0' + u % 10u);
    while ((u /= 10u) && n < 11);
    if (v < 0)
        *b++ = '-';
    while (n)
        *b++ = t[--n];
    *b = 0;
}

static void app_say_fwd(const char *a, const char *b) { app_say(a, b); }

void app_say(const char *a, const char *b)
{
    uint32_t i;
    char t[48];
    ui.hot = 0;                          /* (a knob of a voice's page marks itself after this) */
    ui.msg_name = 0;                     /* (and so does a message that ends in a name) */
    for (i = 0; i < 23u && a && a[i]; i++)
        ui.msg[0][i] = a[i];
    ui.msg[0][i] = 0;
    for (i = 0; i < 23u && b && b[i]; i++)
        ui.msg[1][i] = b[i];
    ui.msg[1][i] = 0;
    ui.msg_until = plat_ms() + 1300u;
    ui.redraw = 1;
    if (ann_on()) {
        t[0] = 0;
        text_cat(t, ui.msg[0]);
        if (ui.msg[1][0]) {
            text_cat(t, " ");
            text_cat(t, ui.msg[1]);
        }
        ann_say(t, 0, ANN_NOW);
    }
}

/* "C DIATONIC". The modes of limited transposition (octatonic, hexatonic, whole tone) have no root: they are told
 * apart by their first two pitch classes, "[0,1] OCTATONIC", as the Dashboard writes them */
static void scale_text(char *t)
{
    const char *cls = scale_class_name(hs_scale, hs_sroot % 12u);
    uint32_t mask = hs_scale, pc, n = 0;
    t[0] = 0;
    if (cls == SCALE_CLASS[4].name || cls == SCALE_CLASS[5].name || cls == SCALE_CLASS[6].name) {
        char d[4];
        text_cat(t, "[");
        for (pc = 0; pc < 12u && n < 2u; pc++)
            if (mask >> pc & 1u) {
                int_text((int32_t)pc, d);
                text_cat(t, d);
                text_cat(t, n++ ? "] " : ",");
            }
    } else {
        text_cat(t, PC_NAME[hs_sroot % 12u]);
        text_cat(t, " ");
    }
    text_cat(t, cls);
    if (hs_bent)                         /* (the stand-in's name, and that keys of it are bent) */
        text_cat(t, " BENT");
}

static void chord_name_text(char *t)     /* the chord's name as the host sent it ("G m7"), or empty */
{
    uint32_t i;
    for (i = 0; i < HS_NAME_MAX && hs_cname[i]; i++)
        t[i] = hs_cname[i];
    t[i] = 0;
}

/* Scale Navigator's root colours, C to B, the only colour on the screen, so colour always means a pitch class. They are
 * the Dashboard's own twelve (scale-navigator-dashboard#487), made to look on this screen as they do there: the FM-1's
 * panel shows mid-tones lighter than a phone or a laptop does, so each is deepened, its brightest channel as it is and
 * the other two taken down a power curve, max * (v / max) ^ 1.7. Three are also moved, by eye beside the Dashboard
 * (Nathan, 2026-12-30): G was too pink here, D too purple, and A too blue. Before the curve, G is 255, 126, 181 (the
 * Dashboard's 255, 126, 202), D 255, 136, 248 (221, 136, 255), and A 178, 117, 249 (134, 117, 249). */
static const uint16_t PC_COLOR[12] = {
    RGB(255, 58, 76), RGB(0, 216, 128), RGB(255, 88, 243), RGB(248, 226, 1),
    RGB(7, 76, 221), RGB(238, 76, 23), RGB(1, 227, 229), RGB(255, 77, 142),
    RGB(81, 252, 1), RGB(141, 69, 249), RGB(254, 133, 0), RGB(1, 146, 217),
};

/* What is written on a fill of some colour: black or white, whichever stands out more, by the fill's luminance as
 * the screen shows it (RGB565; the channels squared stand for the screen's gamma, and 108 of 255 is where black
 * and white are equally far from it). */
static uint16_t ink_on(uint16_t fill)
{
    uint32_t r = (fill >> 11 & 31u) * 255u / 31u, g = (fill >> 5 & 63u) * 255u / 63u, b = (fill & 31u) * 255u / 31u;
    return (r * r * 54u + g * g * 183u + b * b * 19u) / 256u >= 108u * 108u ? C_BLACK : C_WHITE;
}

/* ------------------------------------------------- note names on screen --- */
/* A note is a letter and an accidental drawn as a sign (the fonts hold ASCII only). Spelling follows the scale, as
 * Tonalign's ScaleSpellings.h does: in a seven-note scale each letter is used once, from the root's; the modes of
 * limited transposition have fixed spellings; a note outside the scale takes Scale Navigator's default name. */
static const int8_t NAT_PC[7] = {0, 2, 4, 5, 7, 9, 11};                       /* C D E F G A B */
static const int8_t DEF_LET[12] = {0, 1, 1, 2, 2, 3, 3, 4, 5, 5, 6, 6};       /* C Db D Eb E F F# G Ab A Bb B */
static const int8_t DEF_ACC[12] = {0, -1, 0, -1, 0, 0, 1, 0, -1, 0, -1, 0};
/* octatonic 1-3, hexatonic 1-4, whole tone 1-2: per pitch class, letter * 4 + accidental + 2 (0: not in it) */
#define SP(l, a) ((l) * 4 + (a) + 2)
static const struct {
    uint16_t mask;
    uint8_t sp[12];
} LIMITED_SPELL[9] = {
    {0x6DB, {SP(0, 0), SP(0, 1), 0, SP(1, 1), SP(2, 0), 0, SP(3, 1), SP(4, 0), 0, SP(5, 0), SP(6, -1), 0}},
    {0xDB6, {0, SP(0, 1), SP(1, 0), 0, SP(2, 0), SP(3, 0), 0, SP(4, 0), SP(4, 1), 0, SP(5, 1), SP(6, 0)}},
    {0xB6D, {SP(0, 0), 0, SP(1, 0), SP(2, -1), 0, SP(3, 0), SP(3, 1), 0, SP(4, 1), SP(5, 0), 0, SP(6, 0)}},
    {0x333, {SP(0, 0), SP(1, -1), 0, 0, SP(2, 0), SP(3, 0), 0, 0, SP(4, 1), SP(5, 0), 0, 0}},
    {0x666, {0, SP(0, 1), SP(1, 0), 0, 0, SP(3, 0), SP(4, -1), 0, 0, SP(5, 0), SP(6, -1), 0}},
    {0xCCC, {0, 0, SP(1, 0), SP(2, -1), 0, 0, SP(3, 1), SP(4, 0), 0, 0, SP(5, 1), SP(6, 0)}},
    {0x999, {SP(0, 0), 0, 0, SP(1, 1), SP(2, 0), 0, 0, SP(4, 0), SP(5, -1), 0, 0, SP(6, 0)}},
    {0x555, {SP(0, 0), 0, SP(1, 0), 0, SP(2, 0), 0, SP(3, 1), 0, SP(4, 1), 0, SP(5, 1), 0}},
    {0xAAA, {0, SP(1, -1), 0, SP(2, -1), 0, SP(3, 0), 0, SP(4, 0), 0, SP(5, 0), 0, SP(6, 0)}},
};

static void spell(uint32_t pc, int32_t *letter, int32_t *acc)
{
    uint32_t scale = hs_scale, root = hs_sroot % 12u, i, deg = 0;
    int c = scale_class_index(scale, root);
    pc %= 12u;
    *letter = DEF_LET[pc];
    *acc = DEF_ACC[pc];
    if (!(scale >> pc & 1u) || c < 0)
        return;
    if (c >= 4) {
        for (i = 0; i < 9u; i++)
            if (LIMITED_SPELL[i].mask == scale && LIMITED_SPELL[i].sp[pc]) {
                *letter = LIMITED_SPELL[i].sp[pc] / 4;
                *acc = LIMITED_SPELL[i].sp[pc] % 4 - 2;
            }
        return;
    }
    for (i = 0; i < 12u; i++) {              /* which degree from the root this pitch class is */
        uint32_t q = (root + i) % 12u;
        if (q == pc)
            break;
        deg += scale >> q & 1u;
    }
    *letter = (DEF_LET[root] + (int32_t)deg) % 7;
    *acc = (((int32_t)pc - NAT_PC[*letter]) % 12 + 18) % 12 - 6;
}

/* the signs, small (beside FONT_XS) and large (beside FONT_B); a row a string, '#' a lit pixel */
static const char *const FLAT_S[10] = {"#....", "#....", "#....", "#....", "#.##.", "##..#", "#...#", "#..#.", "#.#..", "##..."};
static const char *const SHARP_S[10] = {".....", ".#.#.", ".#.#.", "#####", ".#.#.", ".#.#.", "#####", ".#.#.", ".#.#.", "....."};
static const char *const FLAT_B[13] = {"##.....", "##.....", "##.....", "##.....", "##.....", "##.###.", "###..##",
                                       "##...##", "##...##", "##..##.", "##.##..", "####...", "##....."};
static const char *const SHARP_B[13] = {".......", ".##.##.", ".##.##.", "#######", "#######", ".##.##.", ".##.##.",
                                        "#######", "#######", ".##.##.", ".##.##.", ".......", "......."};

static int32_t sign_draw(int32_t x, int32_t y, uint32_t big, int32_t acc, uint16_t c, uint32_t draw)
{
    const char *const *art = acc < 0 ? (big ? FLAT_B : FLAT_S) : (big ? SHARP_B : SHARP_S);
    int32_t rows = big ? 13 : 10, w = big ? 7 : 5, n = acc < 0 ? -acc : acc, k, r, q;
    for (k = 0; k < n; k++) {
        for (r = 0; r < rows && draw; r++)
            for (q = 0; q < w; q++)
                if (art[r][q] == '#')
                    cv_pset(x + q, y + (big ? (acc < 0 ? 0 : 2) : 1) + r, c);   /* (a large flat's stem rises above
                                                                                 * the capitals; its bowl sits on the line) */
        x += w + 1;
    }
    return x;
}

/* The quarter-tone signs, the standard ones (Stein's sharps and Zimmermann's flats, SMuFL U+E280 to U+E283):
 *   a quarter tone flat          the flat turned round
 *   three quarter tones flat     the flat turned round and a flat, back to back as one sign
 *   a quarter tone sharp         a sharp with one upright
 *   three quarter tones sharp    a sharp with three uprights
 * An accidental is counted in quarter tones (-2 a flat, +2 a sharp), so a note has one sign: the bent key keeps the
 * letter the scale spells it with, and the bend is added to that letter's own accidental. A flat lowered a quarter
 * tone is three quarters flat on its letter (never a flat and then a quarter flat); a flat raised a quarter tone is
 * a quarter flat; a natural raised is a quarter sharp; a sharp lowered is a quarter sharp; a sharp raised is three
 * quarters sharp. That is the pitch the Dashboard's names say ("A flat, 1/2 flat"; "G, 1/2 sharp"; "E flat, 1/2
 * sharp"), written as an engraver writes it. */
static const char *const QSHARP_S[10] = {".....", "..#..", "..#..", "#####", "..#..", "..#..", "#####", "..#..", "..#..", "....."};
static const char *const QSHARP_B[13] = {".......", "..##...", "..##...", "######.", "######.", "..##...", "..##...",
                                         "######.", "######.", "..##...", "..##...", ".......", "......."};
static const char *const TSHARP_S[10] = {".......", ".#.#.#.", ".#.#.#.", "#######", ".#.#.#.", ".#.#.#.", "#######",
                                         ".#.#.#.", ".#.#.#.", "......."};
static const char *const TSHARP_B[13] = {"..........", ".##.##.##.", ".##.##.##.", "##########", "##########", ".##.##.##.",
                                         ".##.##.##.", "##########", "##########", ".##.##.##.", ".##.##.##.",
                                         "..........", ".........."};

static void art_put(int32_t x, int32_t y, const char *const *art, int32_t rows, int32_t w, uint32_t mirror, uint16_t c)
{
    int32_t r, q;
    for (r = 0; r < rows; r++)
        for (q = 0; q < w; q++)
            if (art[r][mirror ? w - 1 - q : q] == '#')
                cv_pset(x + q, y + r, c);
}

/* An accidental of `quarters` quarter tones at x: the whole flats or sharps beyond three quarters first (five
 * quarters flat is a flat and three quarters flat), then the one sign. Returns the x after it. */
static int32_t quarters_draw(int32_t x, int32_t y, uint32_t big, int32_t quarters, uint16_t c, uint32_t draw)
{
    int32_t rows = big ? 13 : 10, fw = big ? 7 : 5, fy = y + (big ? 0 : 1), sy = y + (big ? 2 : 1);
    if (!(quarters & 1))
        return quarters ? sign_draw(x, y, big, quarters / 2, c, draw) : x;
    for (; quarters < -3; quarters += 2)
        x = sign_draw(x, y, big, -1, c, draw);
    for (; quarters > 3; quarters -= 2)
        x = sign_draw(x, y, big, 1, c, draw);
    if (quarters == -1) {
        if (draw)
            art_put(x, fy, big ? FLAT_B : FLAT_S, rows, fw, 1, c);
        return x + fw + 1;
    }
    if (quarters == -3) {                /* the two stems touch (small) or share a column (large) */
        int32_t at = big ? fw - 1 : fw;
        if (draw) {
            art_put(x, fy, big ? FLAT_B : FLAT_S, rows, fw, 1, c);
            art_put(x + at, fy, big ? FLAT_B : FLAT_S, rows, fw, 0, c);
        }
        return x + at + fw + 1;
    }
    if (quarters == 1) {
        if (draw)
            art_put(x, sy, big ? QSHARP_B : QSHARP_S, rows, big ? 7 : 5, 0, c);
        return x + (big ? 6 : 5) + 1;
    }
    if (draw)
        art_put(x, sy, big ? TSHARP_B : TSHARP_S, rows, big ? 10 : 7, 0, c);
    return x + (big ? 10 : 7) + 1;
}

static int32_t note_draw_as(int32_t x, int32_t y, uint32_t big, int32_t letter, int32_t acc, uint16_t c, uint32_t draw)
{
    char t[2] = {"CDEFGAB"[letter % 7], 0};
    const felucca_font_t *f = big ? &FONT_B : &FONT_XS;
    x = draw ? cv_text(x, y, f, t, c) : x + text_w(f, t);
    return acc ? quarters_draw(x + 1, y, big, acc, c, draw) : x;   /* (acc in quarter tones) */
}

/* A key's name as it sounds: its letter as the scale spells the key, and one sign for that letter's accidental with
 * the key's bend of a quarter tone added (above); bent by anything else, its own name and a + or a -. */
static int32_t note_put(int32_t x, int32_t y, uint32_t big, uint32_t pc, uint16_t c, uint32_t draw)
{
    int32_t l, a, t = hs_tune[pc % 12u], q = t >= 400 && t <= 600 ? 1 : t <= -400 && t >= -600 ? -1 : 0;
    spell(pc, &l, &a);
    x = note_draw_as(x, y, big, l, 2 * a + q, c, draw);
    if (t && !q) {
        const felucca_font_t *f = big ? &FONT_B : &FONT_XS;
        const char *m = t > 0 ? "+" : "-";
        return draw ? cv_text(x, y, f, m, c) : x + text_w(f, m);
    }
    return x;
}

static int32_t note_draw(int32_t x, int32_t y, uint32_t big, uint32_t pc, uint16_t c)   /* returns the x after it */
{
    return note_put(x, y, big, pc, c, 1);
}

static int32_t note_w(uint32_t big, uint32_t pc)
{
    return note_put(0, 0, big, pc, 0, 0);
}

/* A name with its signs drawn: each b and # of it that names.h reads as a flat or a sharp (a chord's name as the
 * host wrote it, NM_CHORD; an ensemble's name or a message, NM_WORD), a quarter-tone mark joined with the flat or
 * sharp before it into the one sign (quarters_draw), the rest as it came. Returns the x after it. */
static int32_t name_put(int32_t x, int32_t y, uint32_t big, const char *s, uint32_t mode, uint16_t c, uint32_t draw)
{
    const felucca_font_t *f = big ? &FONT_B : &FONT_XS;
    char run[HS_NAME_MAX + 8u];
    uint32_t i, n = 0;
    int last = 0;
    for (i = 0;; i++) {
        unsigned len = 0;
        int q = s[i] ? nm_quarters(s, i, mode, &len) : 0;
        if (s[i] && !len && n < sizeof run - 1u) {
            run[n++] = s[i];
            last = 0;
            continue;
        }
        if (n) {
            run[n] = 0;
            x = draw ? cv_text(x, y, f, run, c) : x + text_w(f, run);
            n = 0;
        }
        if (!s[i])
            break;
        if (len) {                           /* (signs side by side stand a pixel apart) */
            x = quarters_draw(x + (last ? 0 : 1), y, big, q, c, draw);
            i += len - 1u;
            last = 1;
        }
    }
    return x;
}

static int32_t name_draw(int32_t x, int32_t y, uint32_t big, const char *s, uint32_t mode, uint16_t c)
{
    return name_put(x, y, big, s, mode, c, 1);
}

static int32_t name_w(const char *s)     /* a small name's width as name_draw draws it (a word's rule) */
{
    return name_put(0, 0, 0, s, NM_WORD, 0, 0);
}

/* The scale's colour: its root's, and for the modes of limited transposition (which have none) a grey by which
 * transposition it is, as Ensemble Jammer's scaleVisual.ts has it. */
static uint16_t scale_color(void)
{
    uint32_t root = hs_sroot % 12u, v;
    int c = scale_class_index(hs_scale, root);
    if (c < 0)
        return C_GRAY;
    if (c < 4)
        return PC_COLOR[root];
    v = c == 4 ? 200u - (root % 3u) * 67u / 2u : c == 5 ? 200u - ((root % 4u) * 100u + 1u) / 3u : 200u - (root % 2u) * 50u;
    return RGB(v, v, v);
}

/* ---------------------------------------------------- the scale's polygon --- */
/* Each scale class has a shape (the Dashboard's, and Tonalign's ScaleShape.cpp), filled with its root's colour.
 * Corners in 256ths of the box, clockwise. */
static const struct {
    uint8_t n;
    uint16_t v[12][2];
} SHAPE[8] = {
    {6, {{128, 0}, {239, 64}, {239, 192}, {128, 256}, {17, 192}, {17, 64}}},                 /* diatonic: hexagon */
    {4, {{0, 38}, {256, 38}, {256, 218}, {0, 218}}},                                          /* acoustic: wide */
    {4, {{0, 0}, {256, 77}, {256, 256}, {0, 179}}},                                           /* harmonic minor */
    {4, {{0, 77}, {256, 0}, {256, 179}, {0, 256}}},                                           /* harmonic major */
    {12, {{128, 0}, {192, 17}, {239, 64}, {256, 128}, {239, 192}, {192, 239}, {128, 256}, {64, 239}, {17, 192},
          {0, 128}, {17, 64}, {64, 17}}},                                                     /* octatonic: 12 sides */
    {3, {{128, 20}, {256, 242}, {0, 242}}},                                                   /* hexatonic: triangle */
    {4, {{38, 0}, {218, 0}, {218, 256}, {38, 256}}},                                          /* whole tone: tall */
    {4, {{0, 38}, {256, 38}, {256, 218}, {0, 218}}},                                          /* a scale outside the 57 */
};

static void shape_fill(uint32_t shape, int32_t x0, int32_t y0, int32_t w, int32_t h, uint16_t c)
{
    int32_t y, i, n = SHAPE[shape].n;
    for (y = 0; y < h; y++) {
        int32_t yy = (2 * y + 1) * 256, lo = 1 << 30, hi = -(1 << 30);   /* the row's middle, in 512ths of h */
        for (i = 0; i < n; i++) {
            int32_t ax = SHAPE[shape].v[i][0], ay = SHAPE[shape].v[i][1] * 2 * h;
            int32_t bx = SHAPE[shape].v[(i + 1) % n][0], by = SHAPE[shape].v[(i + 1) % n][1] * 2 * h, x;
            if ((ay <= yy) == (by <= yy))
                continue;
            x = ax + (bx - ax) * (yy - ay) / (by - ay);
            if (x < lo)
                lo = x;
            if (x > hi)
                hi = x;
        }
        if (hi >= lo)
            cv_rect(x0 + lo * w / 256, y0 + y, (hi - lo) * w / 256 + 1, 1, c);
    }
}

/* ------------------------------------------------- the Scale Navigator mark --- */
/* The Dashboard's logo (scale-navigator-dashboard/public/logo512.png), drawn flat as it is: a hexagon with a smaller
 * one above and below, and four of the scale classes' quadrilaterals around it. Corners on the logo's own 512 grid,
 * clockwise; the pieces in the order the title brings them in. */
#define LOGO_PINK RGB(255, 184, 255)
#define LOGO_LILAC RGB(221, 160, 255)
#define LOGO_CYAN RGB(92, 255, 232)
#define LOGO_BLUE RGB(150, 174, 255)
#define LOGO_N 7u
static const int16_t LOGO_V[][2] = {
    {256, 183}, {318, 218}, {318, 292}, {256, 327}, {194, 292}, {194, 218},     /* the hexagon */
    {256, 76}, {286, 93}, {286, 129}, {256, 146}, {226, 129}, {226, 93},        /* the one above */
    {256, 365}, {286, 382}, {286, 418}, {256, 435}, {226, 418}, {226, 382},     /* the one below */
    {83, 166}, {155, 166}, {155, 202}, {83, 202},                               /* upper left */
    {356, 176}, {428, 148}, {428, 193}, {356, 211},                             /* upper right, rising */
    {355, 310}, {428, 310}, {428, 346}, {355, 346},                             /* lower right */
    {82, 293}, {155, 319}, {155, 355}, {82, 337},                               /* lower left, falling */
};
static const struct { uint8_t at, n; uint16_t c; } LOGO_P[LOGO_N] = {
    {0, 6, LOGO_LILAC}, {6, 6, LOGO_PINK}, {12, 6, LOGO_BLUE}, {18, 4, LOGO_PINK}, {22, 4, LOGO_LILAC},
    {26, 4, LOGO_BLUE}, {30, 4, LOGO_CYAN}};

static void logo_draw(int32_t x0, int32_t y0, int32_t size, uint32_t pieces)   /* the first `pieces`, size px square */
{
    uint32_t p;
    for (p = 0; p < pieces && p < LOGO_N; p++) {
        const int16_t (*v)[2] = &LOGO_V[LOGO_P[p].at];
        int32_t n = LOGO_P[p].n, i, y, ya = 512, yb = 0;
        for (i = 0; i < n; i++) {
            if (v[i][1] < ya)
                ya = v[i][1];
            if (v[i][1] > yb)
                yb = v[i][1];
        }
        for (y = ya * size / 512; y <= yb * size / 512; y++) {
            int32_t yy = (2 * y + 1) * 512, lo = 1 << 30, hi = -(1 << 30);   /* the row's middle, in 1024ths of size */
            for (i = 0; i < n; i++) {
                int32_t ax = v[i][0], ay = v[i][1] * 2 * size, bx = v[(i + 1) % n][0], by = v[(i + 1) % n][1] * 2 * size, x;
                if ((ay <= yy) == (by <= yy))
                    continue;
                x = ax + (bx - ax) * (yy - ay) / (by - ay);
                if (x < lo)
                    lo = x;
                if (x > hi)
                    hi = x;
            }
            if (hi >= lo)
                cv_rect(x0 + lo * size / 512, y0 + y, (hi - lo) * size / 512 + 1, 1, LOGO_P[p].c);
        }
    }
}

static void chord_text(char *t)          /* the chord's notes from its root: "D F A C", or "-" */
{
    uint32_t i, mask = hs_chord, root = hs_croot % 12u;
    t[0] = 0;
    if (!mask) {
        text_cat(t, "-");
        return;
    }
    for (i = 0; i < 12u; i++) {
        uint32_t pc = (root + i) % 12u;
        if (mask >> pc & 1u) {
            if (t[0])
                text_cat(t, " ");
            text_cat(t, PC_NAME[pc]);
        }
    }
}

static void bpm_text(char *t)            /* "120.0" */
{
    char f[4];
    int_text(hs_bpm10 / 10, t);
    f[0] = '.';
    f[1] = (char)('0' + hs_bpm10 % 10u);
    f[2] = 0;
    text_cat(t, f);
}

static int32_t key_in(uint32_t k) { return 53 + (int32_t)k + 12 * set.octave; }   /* key 0 is F3 */

static void changed(void)                /* a setting changed: kept by itself a few seconds on (or by SAVE) */
{
    set_dirty = 1;
    set_dirty_at = plat_ms();
}

static void keys_release(void)           /* before the octave changes or ARP switches: held keys let go */
{
    uint32_t k;
    for (k = 0; k < NKEYS; k++)
        if ((ui.keys >> k & 1u) && ui.key_orig[k] >= 0) {
            if (!arp_on || set.arp_src)
                ev_push(ui.key_orig[k], 0);
            ui.key_orig[k] = -1;
        }
    ui.keys = 0;                         /* keys still down are taken up again in the new way */
}

static void lights(uint32_t btn, uint32_t keys)
{
    uint32_t k, dim = 0, mid = 0, lit = btn | (set_dirty ? 1u << B_SAVE : 0u) | (arp_on ? 1u << B_ARP : 0u)
        | (ui.page == PG_ROOMS ? 1u << B_SEL : 0u) | (ui.page == PG_ENV ? 1u << B_ENV : 0u)
        | (ui.page == PG_LFO ? 1u << B_LFO : 0u) | (ui.page == PG_EDIT ? 1u << B_EDIT : 0u)
        | (ui.page == PG_STYLES || ui.page == PG_SEQ || ui.page == PG_DPAT ? 1u << B_SEQ : 0u) | (acc_want ? 1u << B_PLAY : 0u)
        | (ui.sq_rec || ui.arp_rec ? 1u << B_REC : 0u)
        | (ui.page == PG_MENU || ui.page == PG_SCOPE ? 1u << B_HOME : 0u) | (ui.page == PG_MENU ? 1u << B_SEL : 0u) | (ui.page == PG_SETUP ? 1u << B_GLO : 0u)
        | (ui.page == PG_FILTER ? 1u << B_FX : 0u) | (ui.page == PG_DESIGN || ui.page == PG_CHANT ? 1u << B_SEL : 0u)
        | (ui.reset_arm || ui.drum_arm ? 1u << B_SEL : 0u);
    uint32_t stack = set.fix >= FIX_STACK;   /* (STACK, STACK WHITE, DEGREES, THIRDS) */
    uint32_t root = set.source == SRC_CHORD && hs_chord ? hs_croot : hs_sroot;
    for (k = 0; k < NKEYS; k++) {
        int32_t in = key_in(k), out = map_note(in);
        if (out < 0)
            continue;                        /* a silent key is dark */
        if (stack) {                         /* every lit key is in the set: the roots show where it is */
            dim |= 1u << k;
            if ((uint32_t)out % 12u == root)
                mid |= 1u << k;
        } else {                             /* the keys that play themselves glow; the chord's are brighter */
            if (out == in)
                dim |= 1u << k;
            if (hs_chord >> ((uint32_t)in % 12u) & 1u)
                mid |= 1u << k;
        }
    }
    if (ui.page == PG_EDIT)                  /* EDIT: the labelled keys glow, the section and MONO or POLY brighter */
        for (k = 0; k < 10u; k++) {
            dim |= 1u << EDIT_KEY[k];
            if (k == ui.sect || k == (set.mono ? 8u : 9u))
                mid |= 1u << EDIT_KEY[k];
            else
                mid &= ~(1u << EDIT_KEY[k]);
        }
    if (acc_want)                            /* PLAY running: the keys that choose the bottom note glow, the chosen one */
        for (k = 0; k < ACC_KEYS; k++) {     /* brighter */
            dim |= 1u << k;
            if ((int32_t)k == ui.bottom_key)
                mid |= 1u << k;
            else
                mid &= ~(1u << k);
        }
    if (ui.page == PG_SEQ) {                 /* the sequencer's page: the white keys are the steps, as they are printed
                                              * 01 to 16: those with a note glow, the step playing (or, stopped,
                                              * the one under the cursor) brighter */
        uint32_t w = 0, now = acc_want && set.sq.mode != SQ_OFF && !ui.sq_rec ? sq_at : ui.sq_cur;
        dim = mid = 0;
        for (k = 0; k < NKEYS && w < SQ_NSTEP; k++) {
            static const uint8_t WHITE[12] = {1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1};
            if (!WHITE[(53u + k) % 12u])
                continue;
            if (w < sq_len() && set.sq.note[set.sq.pat % SQ_NPAT][w])
                dim |= 1u << k;
            if (w == now)
                mid |= 1u << k;
            w++;
        }
    }
    if (ui.page == PG_DPAT) {                /* a pattern's page: the white keys are the steps of the row under the
                                              * cursor: a step that is set glows, an accent and the step playing
                                              * brighter (the chain's row: its places, and the one playing) */
        const uint32_t pt = set.dp.pat % DP_NPAT, row = ui.dprow % DP_ROWS;
        const uint32_t len = row == DP_CHAIN ? DP_NSTEP : dp_len(pt);
        const int32_t at = row == DP_CHAIN ? (acc_running && dp_chain_n ? (int32_t)(acc.barno[2] % dp_chain_n) : -1)
                                           : dp_at();
        uint32_t w = 0;
        dim = mid = 0;
        for (k = 0; k < NKEYS && w < DP_NSTEP; k++) {
            static const uint8_t WHITE[12] = {1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1};
            uint32_t v;
            if (!WHITE[(53u + k) % 12u])
                continue;
            v = w < len ? dp_get(pt, row, w) : 0u;
            if (row == DP_CHAIN && w >= dp_chain_len())
                v = 0;
            if (v)
                dim |= 1u << k;
            if ((v > 1u && row != DP_BASS && row != DP_CHAIN) || (int32_t)w == at)
                mid |= 1u << k;
            w++;
        }
    }
    /* PLAY's green light at the tempo: the accompaniment's own beats while it runs, else free-running */
    if (plat_ms() - clk_beat_at < 60u || plat_ms() - clk_bar_at < 150u)   /* (beat 1 of the bar: longer) */
        lit |= LED_PLAY_GREEN;
    plat_lights(lit, keys, 0, dim, 2);       /* the higher glow: the scale's keys read beside the chord's */
    plat_lights_mid(0, mid);
}

static void step_setting(uint8_t *v, int32_t e, uint32_t n, const char *what, const char *const *names)
{
    *v = (uint8_t)(((int32_t)*v + (e > 0 ? 1 : (int32_t)n - 1)) % (int32_t)n);
    changed();
    app_say(what, names[*v]);
}

static const char *const ACC_CHROMA_NAME[4] = {"STYLE'S OWN", "OFF", "LIGHT", "FULL"};
static const char *const ACC_MOVE_NAME[4] = {"MIXED", "CHORD", "SCALE", "WALK"};
static const char *const ACC_PART_NAME[4] = {"BASS SOUND", "CHORD SOUND", "DRUM LEVEL", "WALK RHYTHM"};
static const char *const POLY_NAME[NPOLY] = {"1/2", "2/3", "3/4", "4/5", "7/8", "1/1", "8/7", "5/4", "4/3", "3/2", "5/3",
                                             "7/4", "2/1"};
static const char *const PT_NAME[PT_N] = {"ALL+ARP", "DRUMS", "DRUMS+CHORDS", "BASS"};

static const char *const MT_NAME[PT_N] = {"ALL", "DRUMS", "DRUMS+CHORDS", "BASS"};

static void meter_text(char *t)          /* "7 BEATS", or the style's own */
{
    t[0] = 0;
    if (!set.acc_meter) {
        text_cat(t, "STYLE'S OWN");
        return;
    }
    if (set.acc_meter >= METER_ODD_LO) {
        int_text((int32_t)meter8_of(set.acc_meter), t);
        text_cat(t, "/8");
        return;
    }
    int_text(set.acc_meter, t);
    text_cat(t, " BEATS");
}

/* What the tempo is being played as, when not plainly: a polyrhythm and a bar of another length, and what each is
 * over when that is not everything. Empty when there is neither. `brief`: for beside the tempo's label ("x5/4",
 * "7 BEATS", "x5/4 7B"); else in words, as it is said. */
static void tempo_note(char *t, uint32_t brief)
{
    char v[12];
    t[0] = 0;
    if (set.acc_ratio != POLY_ONE) {
        text_cat(t, brief ? "x" : "POLY ");
        text_cat(t, POLY_NAME[set.acc_ratio % NPOLY]);
        if (!brief && set.acc_ptgt % PT_N != PT_ALL) {
            text_cat(t, " OF ");
            text_cat(t, PT_NAME[set.acc_ptgt % PT_N]);
        }
    }
    if (set.acc_meter) {
        if (t[0])
            text_cat(t, brief ? " " : "  ");
        if (set.acc_meter >= METER_ODD_LO) {
            int_text((int32_t)meter8_of(set.acc_meter), v);
            text_cat(t, v);
            text_cat(t, "/8");
        } else {
            int_text(set.acc_meter, v);
            text_cat(t, v);
            text_cat(t, brief && set.acc_ratio != POLY_ONE ? "B" : " BEATS");
        }
        if (!brief && set.acc_mtgt % PT_N != PT_ALL) {
            text_cat(t, " OF ");
            text_cat(t, MT_NAME[set.acc_mtgt % PT_N]);
        }
    } else if (hb_q && hb_num && follow_mode() >= FH_BAR && !(hb_q & 1u & acc.style->steps_per_beat)) {   /* the bar is
                                                             * the host's (FOLLOW HOST): its signature */
        if (t[0])
            text_cat(t, brief ? " " : "  ");
        if (!brief)
            text_cat(t, "HOST ");
        int_text(hb_num, v);
        text_cat(t, v);
        text_cat(t, "/");
        int_text(hb_den, v);
        text_cat(t, v);
    }
}

static uint32_t tempo_narrowed(void)     /* one of them is over less than everything */
{
    return (set.acc_ratio != POLY_ONE && set.acc_ptgt % PT_N != PT_ALL) || (set.acc_meter && set.acc_mtgt % PT_N != PT_ALL);
}


static int acc_bass_fits(uint32_t style)   /* the bass line chosen goes on that style (else the style's own plays) */
{
    const acc_bass_t *b = &ACC_BASSES[set.acc_bass % ACC_NBASSES];
    return !set.acc_bass || b->walk || acc_fit(style_of(style % NSTYLES), b->steps_per_beat);
}

/* Whether the chromatic setting (K3) changes the bass line that plays on that style: a walking bass, or a line with
 * an approach note among its roles (of the styles' own, SWING's and TANGO's). The other lines never ask for a note
 * outside the harmony; on them it acts on a fill-in's run only, and the page draws it dim with a dash. */
static int acc_chroma_used(uint32_t style)
{
    const acc_bass_t *b = set.acc_bass && acc_bass_fits(style) ? &ACC_BASSES[set.acc_bass % ACC_NBASSES]
                                                               : style_of(style % NSTYLES)->bass;
    uint32_t i;
    if (!b)
        return 0;
    if (b->walk || set.acc_move == ACC_MOVE_WALK)
        return 1;
    for (i = 0; b->roles && !b->contour && i < b->nroles; i++)
        if (b->roles[i].role == ACC_APPROACH)
            return 1;
    return 0;
}

static int acc_pat_fits(uint32_t style)
{
    return !set.acc_pat || acc_fit(style_of(style % NSTYLES), ACC_CHORD_PATS[set.acc_pat % ACC_NCHORD_PATS].steps_per_beat);
}

/* Whether the bass line on the style under the cursor is the walking bass (K2 at WALK; with ALGO at WALK another
 * line keeps its own rhythm, so not then). Its rhythm (PLAIN, SOME, BUSY) is then a fourth thing K4 chooses on the
 * accompaniment's page, for PRESET to set. */
static int acc_walks(uint32_t style)
{
    const acc_bass_t *b = set.acc_bass && acc_bass_fits(style) ? &ACC_BASSES[set.acc_bass % ACC_NBASSES]
                                                               : style_of(style % NSTYLES)->bass;
    if (style % NSTYLES == STYLE_RES)    /* (its bass is the resultant's) */
        return 0;
    return b && b->walk;
}
static uint32_t acc_part_now(void)       /* what PRESET sets on that page (the bass's sound, once it walks no more) */
{
    return ui.acc_part == 3u && !acc_walks(ui.pick) ? 0u : ui.acc_part;
}

static void transpose_text(char *t)      /* 4 bytes: +5, -12, 0 */
{
    int32_t v = set.transpose;
    t[0] = 0;
    if (v)
        text_cat(t, v < 0 ? "-" : "+");
    int_text(v < 0 ? -v : v, t + (v != 0));
}

static void acc_sound_name(uint32_t chords, char *name)   /* 11 bytes: the bass's sound, or the chords' */
{
    sound_name(chords ? set.acc_csound : set.acc_bsound, name);
}

static void style_take(uint32_t k)       /* the accompaniment's style, from its first step: its drums, and its chord
                                          * rhythm and bass line where the player has left those the style's own.
                                          * The parts' sounds, the bottom note, and the keys' mapping stay */
{
    k %= NSTYLES;
    set.acc_style = (uint8_t)k;
    acc_style_want = (uint8_t)k;
    changed();
    app_say("STYLE", style_of(k)->name);
}

/* ------------------------------------------------------- the home screen --- */
/* Every place the firmware has, in one list: SELECT moves, SEL opens. Beside each is the button printed on the panel
 * that goes straight there. */
static const struct { const char *name, *by; uint8_t page, there; } MENU[] = {
    {"HARMONY", "HOME", PG_HOME, 1},     /* the main view: the scale, the chord, the keys */
    {"ACCOMPANIMENT", "SEQ", PG_STYLES, 1},   /* (SEQ once; twice is the sequencer, the printed word's) */
    {"SOUNDS", "PRESET", PG_SOUNDS, 1},
    {"SOUND DESIGN", "EDIT ENV LFO FX", PG_DESIGN, 1},   /* (its four pages, listed: DESIGN below) */
    {"ENSEMBLES", "SEL", PG_ROOMS, 1},
    {"DRUMS", "", PG_DRUMS, 1},
    {"SETTINGS", "GLO", PG_SETUP, 1},
    {"SEQUENCER", "SEQ SEQ", PG_SEQ, 1},
    {"OSCILLOSCOPE", "", PG_SCOPE, 1},   /* the sound as a line (the stock FM-1's home screen) */
    {"PATTERNS", "SEQ SEQ SEQ", PG_DPAT, 1},   /* patterns of the player's own for the accompaniment: drums, bass, chords */
    {"MELODY MAKER", "", PG_CHANT, 1},   /* a chant in the ensemble's scale */
};
#define MENU_N (sizeof MENU / sizeof MENU[0])
static const struct { const char *name, *by; uint8_t page; } DESIGN[4] = {
    {"EDIT", "EDIT", PG_EDIT},           /* the operators, the pitch, the tone: the black keys choose */
    {"ENVELOPE", "ENV", PG_ENV},
    {"LFO", "LFO", PG_LFO},
    {"FILTER AND FX", "FX", PG_FILTER},  /* the filter's rows, then the effects' (SELECT) */
};
/* The settings (GLO): nine rows a player sets, and under the tenth, ADVANCED (SEL opens it, HOME goes back), the
 * nine that are set once or seldom. What has a place of its own is not here: the arp's pattern, octaves, and rate
 * are ARP held with K1, K2, and K3, the accompaniment's level is the harmony view's K3 and PLAY held with K1, and the walking bass's rhythm is on the accompaniment's page. */
enum { ST_BLE, ST_INT, ST_DRUMS, ST_VOICES, ST_FOLLOW, ST_LISTEN, ST_DIM, ST_QUANT, ST_FILLS, ST_ADVANCED,
       ST_CHANNEL, ST_BEND_UP, ST_BEND_DN, ST_PRESSURE, ST_CHANGE, ST_FACTORY, ST_RESET, ST_CREDITS, ST_PHONES, ST_N };
static const char *const ST_NAME[ST_N] = {"BLUETOOTH", "INTERRUPT", "DRUM LEVEL", "VOICES", "FOLLOW HOST", "LISTEN TO",
                                         "DIM SCREEN", "QUANTIZE", "FILLS", "ADVANCED", "MIDI CHANNEL", "BEND UP", "BEND DOWN", "PRESSURE",
                                         "CHANGE ON", "FACTORY SOUNDS", "RESET EVERYTHING", "CREDITS", "HEADPHONES"};
#define ST_MAIN_N (ST_ADVANCED + 1u)     /* the first list is rows 0 .. ST_ADVANCED, the second the rest */
#define ST_FIRST(row) ((row) > ST_ADVANCED ? ST_MAIN_N : 0u)
#define ST_COUNT(row) ((row) > ST_ADVANCED ? ST_N - ST_MAIN_N : ST_MAIN_N)
static const char *const FL_NAME[FL_N] = {"BY STYLE", "ALL STYLES", "WRITTEN"};
static const char *const FACT_NAME[3] = {"NO", "THIS SOUND", "ALL SOUNDS"};
static const char *const FH_NAME[FH_N] = {"OFF", "BEAT", "BAR", "PLAY"};
static const char *const WALK_NAME[3] = {"PLAIN", "SOME", "BUSY"};
static const char *const DIM_NAME[DIM_N] = {"NEVER", "1 MIN", "5 MIN", "15 MIN"};
static const char *const LS_NAME[] = {"ANY", "USB", "BLUETOOTH", "TRS", "NONE", "WI-FI"};   /* (LS_N of them in use) */
static const char *const CHF_NAME[CHF_N] = {"FINAL STAYS", "TRANSPOSE", "CHORD ROOT"};
static const char *const CH_NAME[CH_N] = {"NOW", "32ND", "STEP", "BEAT", "BAR"};
static const char *const BOCT_NAME[ACC_NBOCT] = {"LOW", "MIDDLE", "HIGH", "HIGHEST"};   /* the bass's octave, as drawn and said */
static const char *const ARP_RATE_NAME[4] = {"1/4", "1/8", "1/16", "1/32"};

static void pick_send(uint32_t v)        /* to the host: 0, send the list of ensembles; n, follow its entry n */
{
    plat_midi_send(0x0Bu | HS_STATUS << 8 | HS_CC_PICK << 16 | v << 24, TO_USB | TO_BLE);
#if FM1B_WIFI_OWN
    {
        const uint8_t cv[1][2] = {{HS_CC_PICK, (uint8_t)v}};
        (void)wu_send(cv, 1);
    }
#endif
}

static void rooms_open(void)             /* the list of ensembles, asked of the host */
{
    ui.page = PG_ROOMS;
    ui.pick_seq = rl_seq;
    ui.pick_at = plat_ms();
    pick_send(0);
}

/* The keys' notes end, the keys staying down as far as the panel knows: before the keys become something else
 * while they may be held (a pattern's steps, the places of the arp's own pattern), so that a key held across the
 * change is neither left sounding nor taken for a new press. */
static void keys_quiet(void)
{
    uint32_t k;
    for (k = 0; k < NKEYS; k++)
        if (ui.key_orig[k] >= 0) {
            if (!arp_on || set.arp_src)
                ev_push(ui.key_orig[k], 0);
            ui.key_orig[k] = -1;
        }
}

static void page_open(uint32_t pg)
{
    if (pg == PG_ROOMS) {
        rooms_open();
        return;
    }
    if (pg == PG_DRUMS)
        keys_release();                  /* the keys play the drums there */
    if (pg == PG_DPAT)
        keys_quiet();                    /* .. and are a pattern's steps there */
    if (pg == PG_STYLES)
        ui.pick = set.acc_style;
    if (pg == PG_DESIGN)
        ui.design = 0;
    if (pg == PG_SEQ)
        ui.sq_cur = 0;
    ui.page = (uint8_t)pg;
}

static void arp_own_end(void)            /* the entering is over: the pattern as it stands, said */
{
    char t[40] = "";
    uint32_t i, n = arp_own_len();
    for (i = 0; i < n && i < 12u; i++) {
        char d[3] = {(char)(set.arp_own[i] == 9u ? '-' : '0' + set.arp_own[i] - 1u), ' ', 0};
        text_cat(t, d);
    }
    ui.arp_rec = 0;
    app_say("ARP PATTERN", n ? t : "EMPTY");
}
static void arp_own_enter(uint32_t v)    /* a place 1..8, or 9 a rest, to the next step */
{
    const uint32_t at = ui.arp_rec - 1u;
    char a[16] = "ARP STEP ", n[8];
    if (!ui.arp_rec || at >= ARP_OWN_MAX)
        return;
    set.arp_own[at] = (uint8_t)v;
    ui.arp_rec++;
    changed();
    int_text((int32_t)at + 1, n);
    text_cat(a, n);
    if (v == 9u) {
        app_say(a, "REST");
    } else {
        char t[12] = "PLACE ";
        int_text((int32_t)v - 1, n);
        text_cat(t, n);
        app_say(a, t);
    }
    if (ui.arp_rec > ARP_OWN_MAX)
        arp_own_end();
}

static void drum_hear(void)              /* the drum under the cursor, once */
{
    dr_aud = ui.drum;
    dr_aud_seq++;
}

static void drum_edit(uint32_t what, int32_t e)   /* the drums' page: K1 to K4 and ALGO; 5: as made (PRESET, then SEL) */
{
    static const char *const WHAT[6] = {"TUNE", "DECAY", "TONE", "SNAP", "LEVEL", "AS MADE"};
    dr_par_t *d = &set.drum[ui.drum % DR_N];
    char t[24], v[8];
    int32_t now = 0;
    e = clamp(e, -4, 4);
    if (what == 0u)                      /* about 3% a click: the same step by ear from a kick to a clave */
        now = d->tune = (uint16_t)clamp((int32_t)d->tune + e * (1 + (int32_t)d->tune / 32), (int32_t)DRUM_TUNE_LO, (int32_t)DRUM_TUNE_HI);
    else if (what == 1u)
        now = d->decay = (uint16_t)clamp((int32_t)d->decay + e * (1 + (int32_t)d->decay / 16), (int32_t)DRUM_DECAY_LO, (int32_t)DRUM_DECAY_HI);
    else if (what == 2u)
        now = d->tone = (uint8_t)clamp((int32_t)d->tone + e * 4, 0, 127);
    else if (what == 3u)
        now = d->snap = (uint8_t)clamp((int32_t)d->snap + e * 4, 0, 127);
    else if (what == 4u)
        now = d->level = (uint8_t)clamp((int32_t)d->level + e * 4, 0, 127);
    else
        *d = *dr_made(ui.drum);
    dr_par[ui.drum % DR_N] = *d;         /* (the next hit takes it) */
    changed();
    drum_hear();
    t[0] = 0;
    text_cat(t, dr_name(ui.drum));
    text_cat(t, " ");
    text_cat(t, WHAT[what]);
    v[0] = 0;
    if (what < 5u)
        int_text(now, v);
    app_say(t, v);
}

/* HEADPHONES (ADVANCED's last row): Bluetooth audio to headphones or a speaker (fm1-base's bt_audio, A2DP). K1 turns
 * through OFF, SEARCH, the devices remembered (the last one first), then those the search found; SEL does what is
 * shown. While it plays to them the FM-1's own speaker and jack are muted. The last one is connected again at
 * power-on. Expect 150-300 ms from a key to the ear. */
#if FM1B_BT_AUDIO
static uint8_t phn_searched;             /* the last SEL was SEARCH: a list found is shown as found, whatever the state */
static uint8_t phn_ch, phn_up, phn_boot, phn_seen_n;   /* the row's choice; the audio side brought up; the power-on try's step;
                                                       * the devices last drawn */
static int phn_seen = -1;                /* the state last drawn */
static uint32_t phn_t0;                  /* app_init's time: the power-on try counts from it */
static void phn_reset(void)              /* app_init: from the start (a restart in the simulator keeps statics) */
{
    phn_ch = phn_up = phn_boot = phn_seen_n = 0;
    phn_seen = -1;
    phn_t0 = plat_ms();
}
static uint32_t phn_known_n(void)
{
    char n[17];
    uint32_t i = 0;
    while (i < 4u && plat_bta_known((int)i, n))
        i++;
    return i;
}
static uint32_t phn_found_n(void)
{
    char n[17];
    uint32_t i = 0;
    while (i < 16u && plat_bta_found((int)i, n))
        i++;
    return i;
}
static void phn_bring_up(void)
{
    if (!phn_up) {
        plat_bta_on(1);
        phn_up = 1;
    }
}
static int phn_playing(void) { return plat_bta_state() == PLAT_BTA_STREAMING; }
static void phn_choice(uint32_t c, char *t)   /* 16 bytes: choice c as shown */
{
    char n[17];
    uint32_t nk = phn_known_n(), i;
    int got;
    t[0] = 0;
    if (c == 0u) {
        text_cat(t, phn_playing() || plat_bta_state() == PLAT_BTA_PAGING || plat_bta_state() == PLAT_BTA_LINKED
                    || plat_bta_state() == PLAT_BTA_SETUP ? "DISCONNECT" : "OFF");
        return;
    }
    if (c == 1u) {
        text_cat(t, "SEARCH");
        return;
    }
    got = c - 2u < nk ? plat_bta_known((int)(c - 2u), n) : plat_bta_found((int)(c - 2u - nk), n);
    if (!got || !n[0]) {
        text_cat(t, "NO NAME");
        return;
    }
    for (i = 0; i < 15u && n[i]; i++)    /* (a name is up to 16: the value has room for 15) */
        t[i] = n[i] >= 'a' && n[i] <= 'z' ? (char)(n[i] - 32) : n[i];   /* (the fonts' capitals) */
    t[i] = 0;
}
static const char *phn_state_text(void)
{
    const int st = plat_bta_state();
    if (phn_searched && st != PLAT_BTA_SCANNING && (st == PLAT_BTA_FAILED || st == PLAT_BTA_NONE || st == PLAT_BTA_READY)
        && phn_found_n())               /* (the search may end FAILED with devices heard: they are listed) */
        return "FOUND: K1 TO CHOOSE";
    switch (st) {
    case PLAT_BTA_SCANNING: return "SEARCHING";
    case PLAT_BTA_FOUND: return "FOUND: K1 TO CHOOSE";
    case PLAT_BTA_NONE: return "NONE FOUND";
    case PLAT_BTA_PAGING: case PLAT_BTA_LINKED: case PLAT_BTA_SETUP: return "CONNECTING";
    case PLAT_BTA_STREAMING: return "PLAYING TO HEADPHONES";
    case PLAT_BTA_REFUSED: return plat_bta_timed_out() ? "NO ANSWER" : "REFUSED";
    case PLAT_BTA_FAILED: return "FAILED";
    default: return "NOT CONNECTED";
    }
}
static void phn_edit(int32_t e)           /* K1 on HEADPHONES: the next choice */
{
    char t[16];
    const uint32_t last = 1u + phn_known_n() + phn_found_n();
    phn_ch = (uint8_t)clamp((int32_t)phn_ch + (e > 0 ? 1 : -1), 0, (int32_t)last);
    ui.redraw = 1;
    phn_choice(phn_ch, t);
    app_say("HEADPHONES", t);
}
static void phn_do(void)                  /* SEL on HEADPHONES: what is shown */
{
    char t[16];
    const uint32_t nk = phn_known_n();
    phn_bring_up();
    phn_choice(phn_ch, t);
    phn_searched = 0;
    if (phn_ch == 0u) {
        plat_bta_scan(0);
        plat_bta_hangup();
        app_say("HEADPHONES", "OFF");
    } else if (phn_ch == 1u) {
        plat_bta_scan(1);
        phn_searched = 1;
        app_say("SEARCHING", "PUT THEM IN PAIRING MODE");
    } else if (phn_ch - 2u < nk) {
        (void)plat_bta_reconnect((int)(phn_ch - 2u));
        app_say("CONNECTING", t);
    } else {
        plat_bta_pick((int)(phn_ch - 2u - nk));
        phn_ch = 2u;                     /* (picked, it becomes the first remembered) */
        app_say("CONNECTING", t);
    }
    ui.redraw = 1;
}
static void phn_poll(uint32_t now)        /* app_frame: the last device again at power-on; what changed, shown */
{
    int s, w;
    uint32_t n;
    if (phn_boot == 0u && now - phn_t0 > 2000u) { /* (the radio up first, its record loaded: then the last one) */
        phn_boot = 1;
        if (!set.ble_off)
            phn_bring_up();
    } else if (phn_boot == 1u && now - phn_t0 > 4000u) {
        phn_boot = 2;
        if (phn_up && phn_known_n())
            (void)plat_bta_reconnect(0);
    }
    if (!phn_up)
        return;
    s = plat_bta_state();
    n = phn_found_n();
    if (s != phn_seen) {
        if (s == PLAT_BTA_STREAMING) {
            char t[16];
            phn_choice(2u, t);           /* (the one playing is the last one remembered) */
            app_say("HEADPHONES", t);
        } else if (phn_seen == PLAT_BTA_SCANNING && s != PLAT_BTA_SCANNING && ui.page == PG_SETUP && ui.setrow == ST_PHONES)
            app_say("HEADPHONES", phn_state_text());
        phn_seen = s;
        ui.redraw = 1;
    }
    if (n != phn_seen_n) {
        phn_seen_n = (uint8_t)n;
        ui.redraw = 1;
    }
    if ((w = plat_bta_lost()) != PLAT_BTA_LOST_NONE)
        app_say("HEADPHONES", w == PLAT_BTA_LOST_PAIRING ? "PAIRING FAILED" : "LOST");
}
#endif

static void setup_text(uint32_t row, char *t)   /* 16 bytes: a setting's value as shown (the longest: UP DOWN ENDS) */
{
    t[0] = 0;
    if (row == ST_PHONES) {
#if FM1B_BT_AUDIO
        phn_choice(phn_ch, t);
#else
        text_cat(t, "NONE");
#endif
    } else if (row == ST_BLE)
        text_cat(t, !FM1B_BLE ? "NONE" : set.ble_off ? "OFF" : "ON");
    else if (row == ST_INT)
        text_cat(t, set.interrupt ? "ON" : "OFF");
    else if (row == ST_DRUMS)
        int_text(set.acc_dlevel, t);
    else if (row == ST_VOICES)
        text_cat(t, set.mono ? "MONO" : "POLY");
    else if (row == ST_ADVANCED || row == ST_CREDITS)
        text_cat(t, "SEL OPENS");
    else if (row == ST_CHANGE)
        text_cat(t, CH_NAME[chg_mode()]);
    else if (row == ST_LISTEN)
        text_cat(t, LS_NAME[set.listen % LS_N]);
    else if (row == ST_CHANNEL) {
        if (set.channel)
            int_text(set.channel, t);
        else
            text_cat(t, "ANY");
    } else if (row == ST_BEND_UP || row == ST_BEND_DN)
        int_text(bend_range(row == ST_BEND_DN), t);
    else if (row == ST_PRESSURE)
        text_cat(t, PRS_NAME[set.pressure % PRS_N]);
    else if (row == ST_FOLLOW)
        text_cat(t, FH_NAME[follow_mode()]);
    else if (row == ST_DIM)
        text_cat(t, DIM_NAME[set.dim % DIM_N]);
    else if (row == ST_QUANT)
        text_cat(t, set.quant ? "ON" : "OFF");
    else if (row == ST_FILLS)
        text_cat(t, FL_NAME[set.fills % FL_N]);
    else if (row == ST_FACTORY)
        text_cat(t, FACT_NAME[ui.fact_arm % 3u]);
    else
        text_cat(t, ui.reset_arm ? "YES" : "NO");
}

/* RESET EVERYTHING (the settings' last row, K1 to YES and then SEL; or HOME held at switch-on): every setting as it
 * was at the first start: the keys' mapping, the sound and its shaping and filter, the accompaniment and its sounds,
 * the levels, the polyrhythm and the bar, the drums as made, the arp, Bluetooth on. The accompaniment and the arp
 * stop. The sounds kept in the 128 places stay (they are not settings: FACTORY SOUNDS, the row above, is theirs).
 * Kept at once. */
static void reset_everything(void)
{
    keys_release();
    arp_set(0, 0);
    ui.arp_keys = ui.arp_keys_set = 0;
    arp_on = 0;
    ui.arp_latch = 0;
    ui.arp_rec = 0;                      /* (what was being entered ends: the arp's pattern, the sequencer's steps) */
    ui.arp_src_set = 0xFFu;
    ui.sq_rec = ui.sq_rec_dn = 0;
    ui.sq_cur = 0;
    ui.dprow = ui.dpdeg = 0;
    ui.fact_arm = 0;
    acc_want = 0;
    ui.bottom_key = -1;
    settings_defaults();
    settings_apply();
    if (FM1B_BLE)
        plat_ble_enable(1);
    map_seq++;
    if (plat_store_save(OBJ_SETTINGS, &set, sizeof set) == 0)
        set_dirty = 0;
    else
        changed();
    ui.reset_arm = 0;
    ui.setrow = ST_BLE;
    ui.advrow = 0;
    ui.page = PG_HOME;
    ui.redraw = 1;
    app_say("RESET", "EVERYTHING");
}

/* FACTORY SOUNDS (the settings' row above the last; K1 to THIS SOUND or ALL SOUNDS, then SEL): the place of the sound
 * loaded now, or every place, as made again: saadet's voice in the first sixteen, nothing in the rest. What was
 * kept there is gone. */
static void factory_sounds(void)
{
    uint32_t all = ui.fact_arm == 2u;
    int bad;
    keys_release();
    bad = all ? sounds_made(0, SLOT_N) : sounds_made(set.sound, set.sound + 1u);
    changed();
    ui.fact_arm = 0;
    ui.redraw = 1;
    app_say(all ? "ALL SOUNDS" : "THIS SOUND", bad ? "NOT KEPT" : "AS MADE");
}

#define SAVE_HOLD_MS 700u                /* SAVE held this long keeps the sound (a press keeps the settings) */
static void save_say(void)               /* SAVE held: where the sound will be kept, and what is there now */
{
    char t[24] = "", name[11];
    int_text((int32_t)ui.save_to + 1, t);
    text_cat(t, " ");
    sound_name(ui.save_to, name);
    text_cat(t, slot_holds(ui.save_to) ? name : "EMPTY");
    app_say("LET GO: KEEP IN", t);
}

/* HOME: the harmony view; from there, the home screen (and back) */
static void home_go(void)
{
    if (ui.page == PG_CREDITS) {         /* back to the row it was opened from */
        ui.page = PG_SETUP;
        ui.redraw = 1;
        return;
    }
    if (ui.page == PG_SETUP && ui.setrow > ST_ADVANCED) {   /* out of ADVANCED: the settings' first list again */
        ui.advrow = ui.setrow;
        ui.setrow = ST_ADVANCED;
        ui.reset_arm = ui.fact_arm = 0;
        ui.redraw = 1;
        app_say("SETTINGS", ST_NAME[ST_ADVANCED]);
        return;
    }
    ui.page = ui.page == PG_HOME ? PG_MENU : PG_HOME;
    if (ui.page == PG_MENU) {
        ui.menu = 0;
        app_say("HOME", MENU[0].name);
    }
    ui.redraw = 1;
}

/* The battery as the platform gives it: 0 to 3 bars on the cell, 4 with a host powering it, -1 not read yet. Its
 * lowest level, 0, is all the warning the platform offers: the stock firmware's first threshold (the reading under
 * 531 of the converter's count; no voltage is given). */
static int8_t batt_fake = -2;            /* (the tests: a level in place of the platform's) */
static int batt_now(void)
{
    return batt_fake > -2 ? batt_fake : plat_battery();
}

static void setup_edit(uint32_t row, int32_t e)   /* the settings' page, K1 */
{
    char t[16];
    if (row == ST_PHONES) {              /* (a choice, then SEL: not a setting that is kept) */
#if FM1B_BT_AUDIO
        phn_edit(e);
#else
        app_say("HEADPHONES", "NOT IN THIS BUILD");
#endif
        return;
    }
    if (row == ST_FACTORY) {             /* armed only, as RESET EVERYTHING is */
        ui.fact_arm = (uint8_t)clamp((int32_t)ui.fact_arm + (e > 0 ? 1 : -1), 0, 2);
        ui.redraw = 1;
        app_say(ui.fact_arm == 1u ? "THIS SOUND AS MADE?" : ui.fact_arm ? "ALL SOUNDS AS MADE?" : "FACTORY SOUNDS",
                ui.fact_arm ? "SEL CONFIRMS" : "NO");
        return;
    }
    if (row == ST_RESET) {               /* armed only: SEL does it (nothing is changed or kept by the turn) */
        ui.reset_arm = (uint8_t)(e > 0);
        ui.redraw = 1;
        app_say("RESET EVERYTHING", ui.reset_arm ? "YES. SEL CONFIRMS" : "NO");
        return;
    }
    if (row == ST_ADVANCED || row == ST_CREDITS) {   /* (a list, a page: not a value) */
        app_say(ST_NAME[row], "SEL OPENS");
        return;
    }
    if (row == ST_BLE) {
        if (FM1B_BLE) {
            set.ble_off = (uint8_t)(e < 0);
            plat_ble_enable(!set.ble_off);
        }
    } else if (row == ST_INT) {          /* held notes move with the harmony, or stay */
        set.interrupt = (uint8_t)(e > 0);
    } else if (row == ST_DRUMS) {
        set.acc_dlevel = (uint8_t)clamp((int32_t)set.acc_dlevel + clamp(e, -4, 4) * 5, 0, 125);
        acc_levels();
    } else if (row == ST_VOICES) {
        if (set.mono != (e < 0)) {
            set.mono = (uint8_t)(e < 0);
            voice_mode();
        }
    } else if (row == ST_CHANGE) {
        set.acc_change = (uint8_t)(clamp((int32_t)chg_mode() + (e > 0 ? 1 : -1), 0, (int32_t)CH_N - 1) + 1);
    } else if (row == ST_LISTEN) {
        set.listen = (uint8_t)clamp((int32_t)set.listen + (e > 0 ? 1 : -1), 0, (int32_t)LS_N - 1);
    } else if (row == ST_CHANNEL) {      /* ANY, then the channels no other part has */
        int32_t v = set.channel;
        do
            v += e > 0 ? 1 : -1;
        while (v >= 1 && v <= 16 && ch_taken((uint32_t)v - 1u));
        if (v >= 0 && v <= 16 && v != set.channel) {
            keys_release();              /* (what sounds was sent on the channel it had) */
            set.channel = (uint8_t)v;
        }
    } else if (row == ST_BEND_UP || row == ST_BEND_DN) {
        uint8_t *b = row == ST_BEND_DN ? &set.bend_dn : &set.bend_up;
        *b = (uint8_t)(clamp(bend_range(row == ST_BEND_DN) + (e > 0 ? 1 : -1), 0, BEND_MAX) + 1);
        sa_synth_bend_range((uint32_t)bend_range(0), (uint32_t)bend_range(1));   /* (the notes sound on) */
    } else if (row == ST_PRESSURE) {
        set.pressure = (uint8_t)clamp((int32_t)set.pressure + (e > 0 ? 1 : -1), 0, (int32_t)PRS_N - 1);
    } else if (row == ST_FOLLOW) {
        set.follow = (uint8_t)(clamp((int32_t)follow_mode() + (e > 0 ? 1 : -1), 0, (int32_t)FH_N - 1) + 1);
    } else if (row == ST_DIM) {
        set.dim = (uint8_t)clamp((int32_t)set.dim + (e > 0 ? 1 : -1), 0, (int32_t)DIM_N - 1);
    } else if (row == ST_QUANT) {
        set.quant = (uint8_t)(e > 0);
    } else if (row == ST_FILLS) {
        set.fills = (uint8_t)clamp((int32_t)set.fills + (e > 0 ? 1 : -1), 0, (int32_t)FL_N - 1);
    }
    changed();
    setup_text(row, t);
    app_say(ST_NAME[row], t);
}

static void acc_level_turn(int32_t e)    /* the accompaniment's level: the harmony view's K3, and PLAY held with K1 */
{
    char t[8];
    set.acc_level = (uint8_t)clamp((int32_t)set.acc_level + clamp(e, -4, 4) * 5, 0, 125);
    acc_levels();
    changed();
    int_text(set.acc_level, t);
    app_say("BACKING LEVEL", t);
}

static void signed_text(int32_t v, char *t)   /* "+1", "0", "-2" */
{
    t[0] = 0;
    if (v)
        text_cat(t, v > 0 ? "+" : "-");
    int_text(v < 0 ? -v : v, t + (v != 0));
}

static void ch_start_text(char *t)       /* 12 bytes: the final by its place from the scale's root, "2 OF 7"; with no root, its name */
{
    char d[4];
    uint32_t n;
    const uint32_t m = ch_scale(&n), fin = (uint32_t)(ch_note(0) + 12) % 12u;
    uint32_t pc = hs_sroot % 12u;
    int32_t at = 1, let, acc;
    if (ch_on_chord()) {                 /* counted from the chord's root */
        if (!(set.ch.start % n)) {
            t[0] = 0;
            text_cat(t, "CHORD ROOT");
            return;
        }
        pc = hs_croot % 12u;
        at += !(m >> pc & 1u);
    } else if (ch_rootless()) {
        spell(fin, &let, &acc);
        t[0] = (char)('A' + (let + 2) % 7);
        t[1] = 0;
        for (; acc; acc += acc < 0 ? 1 : -1)
            text_cat(t, acc < 0 ? "b" : "#");
        return;
    }
    for (; pc != fin; pc = (pc + 1u) % 12u)
        at += m >> pc & 1u;
    int_text(at, t);
    text_cat(t, " OF ");
    int_text((int32_t)n, d);
    text_cat(t, d);
}

static const char *const SQ_MODE_NAME[SQ_NMODE] = {"OFF", "WITH BACKING", "ALONE"};

static void sq_step_text(uint32_t at, char *t)   /* 4 bytes: "1" .. "16" */
{
    int_text((int32_t)at + 1, t);
}

/* A step entered at the cursor (v: 0 a rest, else a note + 1), and the cursor on to the next; past the pattern's last
 * step the entering is over. */
static void sq_enter(uint32_t v)
{
    char t[4];
    uint32_t at = ui.sq_cur < sq_len() ? ui.sq_cur : 0u;
    set.sq.note[set.sq.pat % SQ_NPAT][at] = (uint8_t)v;
    changed();
    sq_step_text(at, t);
    if (at + 1u >= sq_len()) {
        ui.sq_rec = 0;
        ui.sq_cur = 0;
        app_say("RECORD DONE AT STEP", t);
    } else {
        ui.sq_cur = (uint8_t)(at + 1u);
        app_say(v ? "STEP" : "REST AT STEP", t);
    }
    ui.redraw = 1;
}

static void input(void)
{
    static const char *const ONOFF[2] = {"OFF", "ON"};
    uint32_t acted = 0;
    uint32_t keys, btn = plat_buttons(), k;
    int32_t e;
    if (ui.page != PG_SETUP)
        ui.reset_arm = 0;
    if (ui.page != PG_DRUMS)
        ui.drum_arm = 0;
    for (k = 0; k < 3u; k++)                 /* an effect's mix from MIDI in */
        if (fx_cc_in[k]) {
            uint8_t v = (uint8_t)(fx_cc_in[k] - 1u), *f = &set.fx.cho_on + 4u * k;
            fx_cc_in[k] = 0;
            f[0] = (uint8_t)(v != 0u);
            if (v)
                f[3] = v;
            fx_set(&set.fx);
            ui.redraw = 1;
        }
    /* HOME held while switching on, and for a second after: RESET EVERYTHING, for when the screen cannot be reached.
     * The button is not HOME meanwhile, nor until it is let go */
    if (!ui.boot_home) {                     /* (the panel's first readings come a moment after the start) */
        if (btn >> B_HOME & 1u) {
            ui.boot_home = 1;
            ui.boot_at = plat_ms();
            ui.home_dn = 0;              /* (it was down before the start: not a press of HOME) */
            btn &= ~(1u << B_HOME);
        } else if (plat_ms() - ui.boot_t0 >= 300u) {
            ui.boot_home = 2;
        }
    } else if (ui.boot_home != 2u) {
        if (!(btn >> B_HOME & 1u)) {
            ui.boot_home = 2;
        } else {
            if (ui.boot_home == 1u && plat_ms() - ui.boot_at >= 1000u) {
                ui.boot_home = 3;
                reset_everything();
            }
            btn &= ~(1u << B_HOME);
        }
    }
    touch_poll();
    keys = touch_keys();
    for (k = 0; k < NKEYS; k++) {
        uint32_t bit = 1u << k;
        uint32_t ek = 10;
        if (ui.page == PG_DRUMS) {           /* the drums' page: the white keys are the drums, from the left; a key
                                              * chooses its drum and plays it. The black keys are silent */
            static const uint8_t WHITE[12] = {1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1};
            uint32_t j, w = 0;
            if (!(keys & bit) || (ui.keys & bit))
                continue;
            for (j = 0; j < k; j++)
                w += WHITE[(53u + j) % 12u];
            if (WHITE[(53u + k) % 12u] && w < DR_N) {
                ui.drum = (uint8_t)w;
                ui.drum_arm = 0;
                drum_hear();
                app_say("DRUM", dr_name(w));
            }
            ui.redraw = 1;
            continue;
        }
        if (ui.arp_rec) {                    /* the arp's own pattern is entered: the white keys 01 to 08 are the
                                              * places, and no key sounds */
            static const uint8_t WHITE[12] = {1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1};
            if ((keys & bit) && !(ui.keys & bit) && WHITE[(53u + k) % 12u]) {
                uint32_t j, w = 0;
                for (j = 0; j < k; j++)
                    w += WHITE[(53u + j) % 12u];
                if (w < 8u)
                    arp_own_enter(w + 1u);
            }
            continue;
        }
        if (ui.page == PG_DPAT) {            /* a pattern's page: the white keys are the steps, 01 to 16 as they are
                                              * printed, of the row under the cursor. A drum's and the chords':
                                              * none, a hit, an accent, and round. The bass's: the note K4 chose,
                                              * and off again. The chain's: the pattern shown goes to that place
                                              * (the next free one at most), and the same again ends the chain
                                              * there. The black keys play as ever */
            static const uint8_t WHITE[12] = {1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1};
            if (WHITE[(53u + k) % 12u]) {
                const uint32_t pt = set.dp.pat % DP_NPAT, row = ui.dprow % DP_ROWS;
                uint32_t j, w = 0, v;
                char a[24] = "", n[8];
                if (!(keys & bit) || (ui.keys & bit))
                    continue;
                for (j = 0; j < k; j++)
                    w += WHITE[(53u + j) % 12u];
                int_text((int32_t)w + 1, n);
                if (row == DP_CHAIN) {
                    const uint32_t cl = dp_chain_len();
                    if (w <= cl) {
                        if (w < cl && set.dq.chain[w] == pt + 1u) {
                            for (j = w; j < DP_NSTEP; j++)
                                set.dq.chain[j] = 0;
                            app_say("CHAIN ENDS BEFORE", n);
                        } else {
                            char t2[16] = "PATTERN ", n2[8];
                            set.dq.chain[w] = (uint8_t)(pt + 1u);
                            int_text((int32_t)pt + 1, n2);
                            text_cat(t2, n2);
                            text_cat(a, "CHAIN ");
                            text_cat(a, n);
                            app_say(a, t2);
                        }
                        if (!dp_chain_len())
                            set.dq.chain_on = 0;
                        dp_build();
                        changed();
                    }
                } else if (w < dp_len(pt)) {
                    v = dp_get(pt, row, w);
                    if (row == DP_BASS)
                        v = v == (ui.dpdeg ? ui.dpdeg : 1u) ? 0u : (ui.dpdeg ? ui.dpdeg : 1u);
                    else
                        v = (v + 1u) % 3u;
                    dp_put(pt, row, w, v);
                    dp_build();
                    changed();
                    if (v && !acc_want && row < DR_N)
                        drum_hear();
                    text_cat(a, dp_row_name(row));
                    text_cat(a, " STEP ");
                    text_cat(a, n);
                    app_say(a, row == DP_BASS ? (v ? DPB_NAME[v] : "OFF") : v == 0u ? "OFF" : v == 1u ? "HIT" : "ACCENT");
                }
                ui.redraw = 1;
                continue;
            }
        }
        if (ui.page == PG_EDIT)
            for (ek = 0; ek < 10u && EDIT_KEY[ek] != k; ek++)
                ;
        if (ek < 10u) {                      /* EDIT: a labelled black key chooses, and does not sound */
            static const char *const SECT[SC_N] = {"OP1", "OP2", "OP3", "OP4", "OP5", "OP6", "PITCH", "GLOBAL"};
            if (!(keys & bit) || (ui.keys & bit))
                continue;
            if (ek < SC_N) {
                if ((ek >= SC_PIT) != (ui.sect >= SC_PIT) || ek >= SC_PIT)
                    ui.row = 0;          /* (from one operator to another the row stays: the same four of each) */
                ui.sect = (uint8_t)ek;
                app_say("EDIT", SECT[ek]);
            } else if (set.mono != (ek == 8u)) {
                set.mono = (uint8_t)(ek == 8u);
                voice_mode();
                changed();
                app_say("VOICES", set.mono ? "MONO" : "POLY");
            }
            ui.redraw = 1;
            continue;
        }
        if (ui.page == PG_SEQ && ui.sq_rec && (keys & bit) && !(ui.keys & bit))
            sq_enter((uint32_t)clamp(key_in(k), 0, 127) + 1u);   /* a step entered: the key's note (it sounds too) */
        if (acc_want && k < ACC_KEYS && !(ui.page == PG_SEQ && ui.sq_rec)) {   /* PLAY running: a key of the lowest octave is the bottom note (the */
            int32_t m;                       /* note it would play), and does not sound; the same key again: none */
            if (!(keys & bit) || (ui.keys & bit))
                continue;
            m = map_note(key_in(k));
            if (m < 0)
                m = key_in(k);
            m = clamp(m - 12 * set.octave, 0, 126);   /* in the key's own register whatever the octave set: of
                                                       * two keys the higher gives the higher bottom note */
            if (ui.bottom_key == (int32_t)k) {
                ui.bottom_key = -1;
                acc_bottom_want = 0;
                app_say("BOTTOM", "ROOT");
            } else {
                ui.bottom_key = (int8_t)k;
                acc_bottom_want = (uint8_t)(m + 1);
                app_say("BOTTOM", PC_NAME[(uint32_t)m % 12u]);
                ui.msg_name = 1;
            }
            acc_bottom_seq++;
            ui.redraw = 1;
            continue;
        }
        if ((keys & bit) && !(ui.keys & bit)) {
            uint32_t v = touch_vel(k);
            ui.key_orig[k] = (int8_t)clamp(key_in(k), 0, 127);
            if (!arp_on || set.arp_src)      /* (an arp over the harmony leaves the keys to the hands) */
                ev_push(ui.key_orig[k], v ? v : 1u);
        } else if (!(keys & bit) && (ui.keys & bit) && ui.key_orig[k] >= 0) {
            if (!arp_on || set.arp_src)
                ev_push(ui.key_orig[k], 0);
            ui.key_orig[k] = -1;
        }
    }
    {
        uint32_t ak = acc_want ? keys & ~((1u << ACC_KEYS) - 1u) : keys, was = acc_want ? ui.keys & ~((1u << ACC_KEYS) - 1u) : ui.keys;
        if (ui.arp_rec)                      /* the arp's own pattern is entered: its keys are places, and the
                                              * notes it has, latched or held, stay as they are */
            ;
        else if (!ui.arp_latch)
            ui.arp_keys = ak;
        else if (ak & ~was)                  /* latched: a key with none held starts a new set, more keys join it */
            ui.arp_keys = (was ? ui.arp_keys : 0u) | (ak & ~was);
    }
    {                                        /* the order the arp's keys went down: those let go leave it, new ones
                                              * join at its end (keys pressed together, lowest first) */
        uint32_t n = 0, j, have = 0;
        for (j = 0; j < ui.arp_norder; j++)
            if (ui.arp_keys >> ui.arp_order[j] & 1u) {
                have |= 1u << ui.arp_order[j];
                ui.arp_order[n++] = ui.arp_order[j];
            }
        for (k = 0; k < NKEYS; k++)
            if ((ui.arp_keys & ~have) >> k & 1u)
                ui.arp_order[n++] = (uint8_t)k;
        ui.arp_norder = (uint8_t)n;
    }
    if (arp_on && (ui.arp_keys != ui.arp_keys_set || hs_seq != ui.arp_seq || map_seq != ui.arp_map
                   || set.arp_mode != ui.arp_mode_set || set.arp_src != ui.arp_src_set)) {
        uint8_t held[NKEYS];                 /* the held keys' notes, as the harmony has them now */
        uint32_t n = 0, j, q;
        if (set.arp_src) {                   /* .. or the harmony's own */
            const uint32_t scale = hs_scale & 0xFFFu, chord = hs_chord & 0xFFFu ? hs_chord & 0xFFFu : scale,
                           croot = (hs_chord & 0xFFFu ? hs_croot : hs_sroot) % 12u;
            const uint32_t src = set.arp_src == ARPS_VOICING && !vc_n ? ARPS_CLOSED : set.arp_src;
            uint32_t mask = src == ARPS_SCALE ? scale : chord, want = 0;
            for (j = 0; j < 12u; j++)
                want += mask >> j & 1u;
            if (src == ARPS_VOICING)
                want = vc_n;
            else if (src == ARPS_THIRDS)
                want = scale ? 4u : 0u;
            for (j = 0; j < want && n < NKEYS; j++) {
                int32_t m = src == ARPS_VOICING ? (int32_t)vc_note[j]
                    : src == ARPS_THIRDS ? degree_note((int32_t)j, scale, croot, 2)
                    : degree_note((int32_t)j, mask, src == ARPS_SCALE ? hs_sroot % 12u : croot, 1);
                if (m >= 0 && m <= 127)
                    held[n++] = (uint8_t)m;
            }
        }
        for (q = 0; !set.arp_src && q < ui.arp_norder; q++) {
            int32_t m = map_note(key_in(ui.arp_order[q]));
            if (m < 0)
                continue;
            j = n;
            if (set.arp_mode != ARP_PLAYED)  /* lowest first (AS PLAYED: as they went down) */
                for (; j > 0 && held[j - 1] > (uint8_t)m; j--)
                    held[j] = held[j - 1];
            held[j] = (uint8_t)m;
            n++;
        }
        arp_set(held, n);
        ui.arp_mode_set = set.arp_mode;
        ui.arp_src_set = set.arp_src;
        ui.arp_keys_set = ui.arp_keys;
        ui.arp_seq = hs_seq;
        ui.arp_map = map_seq;
    }
    acted = keys & ~ui.keys;
    ui.keys = keys;
    for (k = 0; k < NB; k++) {
        uint32_t bit = 1u << k;
        if (!(btn & bit) || (ui.btn & bit))
            continue;
        acted = 1;
        if (bank_ask && (k == B_SEL || k == B_HOME)) {   /* the bank's question: SEL keeps it in the bank under the
                                                          * cursor, HOME drops it */
            bank_answer(k == B_SEL);
        } else if (k == B_OCTDN || k == B_OCTUP) {  /* acts when let go: held, ALGORITHM is the transpose; with the other
                                              * OCT button down too, the octave and the transpose go back to 0 */
            if (ui.oct_held & 3u) {
                ui.oct_held |= 4u;
                if (set.octave || set.transpose) {
                    keys_release();
                    set.octave = 0;
                    set.transpose = 0;
                    tr_now = 0;
                    map_seq++;
                    changed();
                }
                app_say("OCTAVE AND TRANSPOSE", "0");
            }
            ui.oct_held |= (uint8_t)(k == B_OCTUP ? 2u : 1u);
        } else if (k == B_ARP) {             /* acts when let go: held, K1 and K2 set its rate and range */
            ui.arp_held = 1;
            ui.arp_used = 0;
        } else if (k == B_PLAY) {            /* acts when let go: held, K1 sets the accompaniment's level */
            ui.play_held = 1;
            ui.play_used = 0;
        } else if (k == B_SEQ) {             /* SEQ: the accompaniment's page (SELECT there is the style); again: the
                                              * sequencer's; again: back */
            if (ui.page == PG_STYLES) {
                page_open(PG_SEQ);
                app_say("SEQUENCER", "");
            } else if (ui.page == PG_SEQ) {
                page_open(PG_DPAT);
                app_say("PATTERNS", "");
            } else if (ui.page == PG_DPAT) {
                ui.page = 0;
            } else {
                page_open(PG_STYLES);
            }
        } else if (k == B_REC && (ui.arp_held || ui.arp_rec)) {   /* ARP held, REC: the arp's own pattern is entered
                                                                 * from its start (the white keys 01 to 08 are places
                                                                 * in the held notes, SEL a rest); REC again ends it */
            if (ui.arp_rec) {
                arp_own_end();
            } else {
                ui.arp_used = 1;
                keys_quiet();            /* (the keys are places from here on, and none sounds) */
                ui.arp_rec = 1;
                memset(set.arp_own, 0, sizeof set.arp_own);
                set.arp_mode = ARP_OWN;
                changed();
                app_say("ARP PATTERN", "ENTER PLACES");
            }
        } else if (k == B_SEL && ui.arp_rec) {
            arp_own_enter(9);
        } else if (k == B_REC && ui.page == PG_SEQ) {   /* REC on the sequencer's page: acts when let go (steps are
                                                         * entered, or no longer); held a second, the pattern is cleared */
            ui.sq_rec_dn = 1;
            ui.sq_rec_t = plat_ms();
        } else if (k == B_SEL && ui.page == PG_SEQ && ui.sq_rec) {   /* SEL while steps are entered: a rest */
            sq_enter(0);
        } else if (k == B_SEL && ui.page == PG_CHANT) {   /* SEL on MELODY MAKER: what a new scale does to the final */
            set.ch.follow = (uint8_t)((set.ch.follow + 1u) % CHF_N);
            if (set.ch.follow == CHF_CHORD)
                set.ch.start = 0;        /* (on the root, wherever K1 had it) */
            changed();
            app_say(set.ch.follow == CHF_CHORD ? "FINAL" : "NEW SCALE",
                    set.ch.follow == CHF_SCALE ? "TRANSPOSES" : CHF_NAME[set.ch.follow]);
        } else if (k == B_SEL && ui.page == PG_DPAT) {   /* SEL on a pattern's page: the row under the cursor is cleared */
            const uint32_t pt = set.dp.pat % DP_NPAT, row = ui.dprow % DP_ROWS;
            if (row == DP_CHAIN) {
                memset(set.dq.chain, 0, sizeof set.dq.chain);
                set.dq.chain_on = 0;
            } else if (row == DP_BASS) {
                memset(set.dq.bass[pt], 0, DP_NSTEP);
            } else if (row == DP_CHORD) {
                memset(set.dq.chord[pt], 0, DP_NSTEP / 4u);
            } else {
                memset(set.dp.step[pt][row], 0, DP_NSTEP / 4u);
            }
            dp_build();
            changed();
            ui.redraw = 1;
            app_say(dp_row_name(row), "ROW CLEARED");
        } else if (k == B_REC && acc_want) { /* REC with the accompaniment playing: a fill-in */
            acc_fill_seq++;              /* (said when it is chosen: app_frame) */
        } else if (k == B_REC && FM1B_BLE) {
            ui.rec_t = plat_ms();
        } else if (k == B_SEL && ui.page == PG_MENU) {   /* SEL on the home screen: the place under the cursor */
            if (MENU[ui.menu].there)
                page_open(MENU[ui.menu].page);
            app_say(MENU[ui.menu].name, MENU[ui.menu].there ? "" : "NOT YET");
        } else if (k == B_SEL && ui.page == PG_DESIGN) {   /* .. and in the sound design's list */
            page_open(DESIGN[ui.design & 3u].page);
            app_say(DESIGN[ui.design & 3u].name, "");
        } else if (k == B_SEL && ui.page == PG_SETUP && ui.setrow == ST_ADVANCED) {   /* SEL on ADVANCED: its list */
            ui.setrow = ui.advrow > ST_ADVANCED && ui.advrow < ST_N ? ui.advrow : (uint8_t)ST_MAIN_N;
            ui.redraw = 1;
            app_say("ADVANCED", ST_NAME[ui.setrow]);
        } else if (k == B_SEL && ui.page == PG_SETUP && ui.setrow == ST_CREDITS) {   /* who made what; HOME: back */
            page_open(PG_CREDITS);
            app_say("CREDITS", "");
        } else if (k == B_SEL && ui.page == PG_SETUP && ui.setrow == ST_PHONES) {   /* HEADPHONES: the choice shown */
#if FM1B_BT_AUDIO
            phn_do();
#endif
        } else if (k == B_SEL && ui.page == PG_SETUP && ui.setrow == ST_FACTORY) {
            if (ui.fact_arm)
                factory_sounds();
            else
                app_say("FACTORY SOUNDS", "K1 TO CHOOSE FIRST");
        } else if (k == B_SEL && ui.page == PG_SETUP && ui.setrow == ST_RESET) {   /* RESET EVERYTHING: only once YES */
            if (ui.reset_arm)
                reset_everything();
            else
                app_say("RESET EVERYTHING", "K1 TO YES FIRST");
        } else if (k == B_SEL && ui.drum_arm) {   /* DRUMS: the drum as it was made */
            ui.drum_arm = 0;
            drum_edit(5u, 1);
            ui.redraw = 1;
        } else if (k == B_SEL) {             /* SEL: the ensembles; SEL again follows the one under the cursor */
            if (ui.page != PG_ROOMS) {
                rooms_open();
            } else {
                if (rl_seq != ui.pick_seq && ui.pick < rl_n) {
                    char name[HS_NAME_MAX + 1u];
                    uint32_t i;
                    for (i = 0; i <= HS_NAME_MAX; i++)
                        name[i] = rl_name[ui.pick][i];
                    pick_send(ui.pick + 1u);
                    app_say("JOIN", name);
                    ui.msg_name = 1;
                }
                ui.page = 0;
            }
        } else if (k == B_LFO) {             /* acts when let go: held, it is the vibrato (K1 its speed, K3 its depth) */
            ui.lfo_held = 1;
            ui.lfo_used = 0;
            ui.lfo_t = plat_ms();
        } else if (k == B_ENV || k == B_EDIT) {   /* the voice's pages; again: back */
            uint8_t pg = k == B_ENV ? PG_ENV : PG_EDIT;
            ui.page = ui.page == pg ? PG_HOME : pg;
        } else if (k == B_FX) {              /* FX: the filter's and the effects' page; again: back */
            ui.page = ui.page == PG_FILTER ? PG_HOME : PG_FILTER;
        } else if (k == B_HOME && ui.save_dn && ui.save_pick) {   /* HOME with SAVE held: not kept after all */
            ui.save_dn = 0;
            app_say("SOUND", "NOT KEPT");
        } else if (k == B_HOME && FM1B_BLE) {    /* acts when let go: held a second, it is Bluetooth's switch */
            ui.home_t = plat_ms();
            ui.home_dn = 1;
        } else if (k == B_HOME) {
            home_go();
        } else if (k == B_GLO && ui.page == PG_EDIT) {   /* GLO in EDIT: the section the black key GLO also chooses */
            ui.sect = SC_GLO;
            ui.row = 0;
            app_say("EDIT", "GLOBAL");
        } else if (k == B_GLO) {             /* GLO: the settings; again: back */
            ui.page = ui.page == PG_SETUP ? PG_HOME : PG_SETUP;
            if (ui.setrow > ST_ADVANCED) {   /* (GLO opens the first list, and leaves from either) */
                ui.advrow = ui.setrow;
                ui.setrow = ST_ADVANCED;
            }
        } else if (k == B_SAVE) {            /* acts when let go: the settings kept; held, or PRESET turned with
                                              * it: the sound kept in a place */
            ui.save_dn = 1;
            ui.save_pick = 0;
            ui.save_to = set.sound;
            ui.save_t = plat_ms();
        }
    }
    if (ui.save_dn) {
        if (!(btn >> B_SAVE & 1u)) {
            ui.save_dn = 0;
            if (!ui.save_pick) {             /* a press: the settings */
                if (plat_store_save(OBJ_SETTINGS, &set, sizeof set) == 0) {
                    set_dirty = 0;
                    app_say("SAVED", "");
                } else {
                    app_say("SAVE", "FAILED");
                }
            } else {                         /* the sound as it plays now, into its place: PRESET's from now on */
                char t[24] = "";
                int_text((int32_t)ui.save_to + 1, t);
                if (sound_keep(ui.save_to) == 0) {
                    char name[11];
                    set.sound = ui.save_to;
                    changed();
                    sound_name(set.sound, name);
                    text_cat(t, " ");
                    text_cat(t, name);
                    app_say("SOUND KEPT IN", t);
                } else {
                    app_say("SOUND NOT KEPT IN", t);
                }
                ui.redraw = 1;
            }
        } else if (!ui.save_pick && plat_ms() - ui.save_t >= SAVE_HOLD_MS) {
            ui.save_pick = 1;
            save_say();
        }
    }
    if (ui.play_held && !(btn >> B_PLAY & 1u)) {   /* PLAY let go: the accompaniment starts, or stops */
        ui.play_held = 0;
        if (!ui.play_used) {
            keys_release();
            ui.keys = keys = 0;              /* (keys still down are taken up again in the new way) */
            acc_want = (uint8_t)!acc_want;
            app_say(acc_want ? "PLAY" : "STOP", acc_want ? style_of(set.acc_style)->name : "");
        }
    }
    for (k = 0; k < 2u; k++) {               /* OCT- or OCT+ let go: the octave steps, unless it was held for something */
        uint32_t b = k ? B_OCTUP : B_OCTDN;
        if (!(ui.oct_held >> k & 1u) || (btn >> b & 1u))
            continue;
        ui.oct_held &= (uint8_t)~(1u << k);
        if (!(ui.oct_held & 4u)) {
            int32_t o = clamp(set.octave + (k ? 1 : -1), -2, 2);
            if (o != set.octave) {
                char t[4];
                keys_release();
                set.octave = (int8_t)o;
                changed();
                t[0] = o < 0 ? '-' : '+';
                t[1] = (char)('0' + (o < 0 ? -o : o));
                t[2] = 0;
                app_say("OCTAVE", t);
            }
        }
        if (!(ui.oct_held & 3u))
            ui.oct_held = 0;
    }
    if (ui.arp_held && !(btn >> B_ARP & 1u)) {   /* ARP let go: off, on, latched */
        ui.arp_held = 0;
        if (!ui.arp_used) {
            uint32_t st = arp_on ? ui.arp_latch || set.arp_src ? 0u : 2u : 1u;   /* (over the harmony: on, off) */
            keys_release();
            arp_set(0, 0);
            ui.arp_keys = ui.arp_keys_set = 0;
            arp_on = (uint8_t)(st != 0u);
            ui.arp_latch = (uint8_t)(st == 2u);
            ui.arp_src_set = 0xFFu;          /* (its list is made again) */
            app_say("ARP", st == 2u ? "LATCH" : arp_on && set.arp_src ? ARPS_NAME[set.arp_src] : ONOFF[arp_on]);
        }
    }
    if (ui.lfo_held && !(btn >> B_LFO & 1u)) {   /* LFO let go: a tap is its page (again: back); held, it was the
                                                  * vibrato, and nothing more */
        ui.lfo_held = 0;
        if (!ui.lfo_used && plat_ms() - ui.lfo_t < LFO_TAP_MS) {
            ui.page = ui.page == PG_LFO ? PG_HOME : PG_LFO;
            ui.redraw = 1;
        }
    }
    {                                        /* the vibrato to play: LFO held past a tap, at the depth set; a key
                                              * leaned on (PRESSURE), by how hard, up to that depth */
        uint32_t d = ui.lfo_held && (ui.lfo_used || plat_ms() - ui.lfo_t >= LFO_HOLD_MS) ? vib_set_depth() : 0u;
        uint32_t b = 0;
        if (set.pressure && !arp_on) {
            uint32_t pr = 0;
            for (k = 0; k < NKEYS; k++)
                if ((keys >> k & 1u) && touch_sensed(k) && touch_down(k) && touch_pressure(k) > pr)
                    pr = touch_pressure(k);
            if (set.pressure >= PRS_BRIGHT)
                b = pr > PRESS_REST ? (pr - PRESS_REST) * 127u / (127u - PRESS_REST) : 0u;
            pr = pr > PRESS_REST && set.pressure != PRS_BRIGHT ? (pr - PRESS_REST) * vib_set_depth() / (127u - PRESS_REST) : 0u;
            d = pr > d ? pr : d;
        }
        vib_ui = (uint8_t)d;
        bri_ui = (uint8_t)b;
    }
    if (ui.home_dn) {                        /* HOME let go: what HOME does; held a second: Bluetooth off or on */
        if (!(btn >> B_HOME & 1u)) {
            ui.home_dn = 0;
            home_go();
        } else if (plat_ms() - ui.home_t >= 1000u) {
            ui.home_dn = 0;
            set.ble_off = (uint8_t)!set.ble_off;
            changed();
            plat_ble_enable(!set.ble_off);
            app_say("BLUETOOTH", set.ble_off ? "OFF" : "ON");
        }
    }
    {                                        /* the battery at its lowest level with no host powering it: said once
                                              * as it gets there, and again each minute; the header shows it too */
        int low = batt_now() == 0;
        if (low && (!ui.low || plat_ms() - ui.low_at >= 60000u)) {
            ui.low_at = plat_ms();
            app_say("LOW BATTERY", "");
        }
        if (low != ui.low)
            ui.redraw = 1;
        ui.low = (uint8_t)low;
    }
    if (ui.page != PG_SEQ)                   /* (steps are entered on the sequencer's page only) */
        ui.sq_rec = ui.sq_rec_dn = 0;
    if (ui.sq_rec_dn) {                      /* REC on the sequencer's page, let go: steps are entered from the cursor
                                              * (or no longer); held a second: the pattern is emptied */
        if (!(btn >> B_REC & 1u)) {
            ui.sq_rec_dn = 0;
            ui.sq_rec = (uint8_t)!ui.sq_rec;
            if (ui.sq_rec)
                set.ch.mode = SQ_OFF;
            if (ui.sq_rec && set.sq.mode == SQ_OFF) {   /* (a pattern being made is one to hear: PLAY runs it too) */
                set.sq.mode = SQ_WITH;
                changed();
            }
            if (ui.sq_rec && ui.sq_cur >= sq_len())
                ui.sq_cur = 0;
            app_say("RECORD", ui.sq_rec ? "PLAY THE STEPS" : "DONE");
        } else if (plat_ms() - ui.sq_rec_t >= 1000u) {
            ui.sq_rec_dn = 0;
            ui.sq_rec = 0;
            ui.sq_cur = 0;
            memset(set.sq.note[set.sq.pat % SQ_NPAT], 0, SQ_NSTEP);
            changed();
            app_say("PATTERN", "CLEARED");
        }
        ui.redraw = 1;
    }
    if (FM1B_BLE && ui.rec_t) {              /* REC held a second: Bluetooth off or on */
        if (!(btn >> B_REC & 1u)) {
            ui.rec_t = 0;
        } else if (plat_ms() - ui.rec_t >= 1000u) {
            ui.rec_t = 0;
            set.ble_off = (uint8_t)!set.ble_off;
            changed();
            plat_ble_enable(!set.ble_off);
            app_say("BLUETOOTH", set.ble_off ? "OFF" : "ON");
        }
    }
    for (k = 0; k < NE; k++) {
        if ((e = plat_enc((int)k)) == 0)
            continue;
        acted = 1;
        if (bank_ask) {                      /* a bank waits for its place: any knob moves the cursor over A to D */
            static const char *const NAME[4] = {"A: 1 TO 32", "B: 33 TO 64", "C: 65 TO 96", "D: 97 TO 128"};
            bank_to = (uint8_t)clamp((int32_t)bank_to + (e > 0 ? 1 : -1), 0, 3);
            ui.redraw = 1;
            app_say("KEEP IN BANK", NAME[bank_to]);
        } else if (ui.save_dn && k == EN_PRESET) {   /* SAVE held, PRESET: the place the sound is kept in, of all 128 */
            ui.save_pick = 1;
            ui.save_to = (uint8_t)(((int32_t)ui.save_to + (int32_t)SLOT_N + clamp(e, -8, 8)) % (int32_t)SLOT_N);
            save_say();
        } else if ((ui.oct_held & 3u) && k == EN_K2 && set.fix == FIX_STACK) {   /* .. held, K2 in STACK: the white
                                                                                 * keys only, or every key */
            ui.oct_held |= 4u;               /* (letting go does not step the octave) */
            set.fix_opt = (uint8_t)(e > 0 ? set.fix_opt | FO_WHITE : set.fix_opt & ~FO_WHITE);
            changed();
            map_seq++;
            app_say("STACK", set.fix_opt & FO_WHITE ? "WHITE KEYS ONLY" : "EVERY KEY");
        } else if ((ui.oct_held & 3u) && k == EN_ALGO) {   /* OCT- or OCT+ held, ALGORITHM: the transpose */
            char t[8];
            int32_t v = clamp(set.transpose + (e > 0 ? 1 : -1), -TRANSPOSE_MAX, TRANSPOSE_MAX);
            ui.oct_held |= 4u;               /* (letting go does not step the octave) */
            if (v != set.transpose) {
                keys_release();
                set.transpose = (int8_t)v;
                tr_now = set.transpose;
                map_seq++;                   /* (notes held from MIDI in move with it) */
                changed();
            }
            transpose_text(t);
            app_say("TRANSPOSE", t);
        } else if (ui.arp_held && k == EN_ALGO) {   /* ARP held, ALGORITHM: the notes it plays */
            uint32_t to = (uint32_t)clamp((int32_t)set.arp_src + (e > 0 ? 1 : -1), 0, (int32_t)ARPS_N - 1);
            ui.arp_used = 1;
            if (!to != !set.arp_src) {       /* between the keys' notes and the harmony's: held keys let go (as
                                              * they were taken), and a latch ends */
                keys_release();
                set.arp_src = (uint8_t)to;
                arp_set(0, 0);
                ui.arp_keys = ui.arp_keys_set = 0;
                ui.arp_latch = 0;
            }
            set.arp_src = (uint8_t)to;
            app_say("ARP NOTES", ARPS_NAME[set.arp_src]);
            changed();
        } else if (ui.lfo_held && (k == EN_K1 || k == EN_K3)) {   /* LFO held: K3 the vibrato's depth, K1 its speed
                                                                   * (the knobs the LFO's page has them on) */
            char t[12];
            ui.lfo_used = 1;
            if (k == EN_K3) {
                set.vib_depth = (uint8_t)clamp((int32_t)vib_set_depth() + clamp(e, -4, 4) * 4, 1, 127);
                int_text(set.vib_depth, t);
                app_say("VIBRATO DEPTH", t);
            } else {
                uint32_t r;
                set.vib_rate = (uint8_t)clamp((int32_t)vib_set_rate() + clamp(e, -4, 4) * 5, (int32_t)VIB_RATE_LO,
                                              (int32_t)VIB_RATE_HI);
                vib_rate_now = set.vib_rate;
                r = set.vib_rate;
                int_text((int32_t)(r / 10u), t);
                text_cat(t, r % 10u ? ".5 HZ" : " HZ");
                app_say("VIBRATO SPEED", t);
            }
            changed();
        } else if (ui.arp_held && (k == EN_K4 || k == EN_SELECT)) {   /* ARP held: K4 its gate, SELECT its swing */
            char t[8];
            ui.arp_used = 1;
            if (k == EN_K4) {
                set.arp_gate = (uint8_t)clamp((int32_t)set.arp_gate + clamp(e, -4, 4) * 5, 20, 100);
                int_text(set.arp_gate, t);
                app_say("ARP GATE", t);
            } else {
                set.arp_swing = (uint8_t)clamp((int32_t)set.arp_swing + clamp(e, -4, 4), 50, 75);
                int_text(set.arp_swing, t);
                app_say("ARP SWING", t);
            }
            changed();
        } else if (ui.arp_held && k >= EN_K1 && k <= EN_K3) {   /* ARP held: K1 its pattern, K2 its range, K3 its rate */
            ui.arp_used = 1;
            if (k == EN_K3) {
                set.arp_rate = (uint8_t)clamp((int32_t)set.arp_rate + (e > 0 ? 1 : -1), 0, 3);
                app_say("ARP RATE", ARP_RATE_NAME[set.arp_rate]);
            } else if (k == EN_K2) {
                char t[4];
                set.arp_oct = (uint8_t)clamp((int32_t)set.arp_oct + (e > 0 ? 1 : -1), 1, 3);
                int_text(set.arp_oct, t);
                app_say("ARP OCTAVES", t);
            } else {
                set.arp_mode = (uint8_t)clamp((int32_t)set.arp_mode + (e > 0 ? 1 : -1), 0, (int32_t)ARP_NMODE - 1);
                app_say("ARP PATTERN", ARP_MODE_NAME[set.arp_mode]);
            }
            changed();
        } else if (ui.play_held && k == EN_K1) {    /* PLAY held, K1: the accompaniment's level */
            ui.play_used = 1;
            acc_level_turn(e);
        } else if (ui.play_held && k == EN_K2) {   /* PLAY held, K2: the bass's octave */
            ui.play_used = 1;
            set.acc_boct = (uint8_t)clamp((int32_t)set.acc_boct + (e > 0 ? 1 : -1), 0, (int32_t)ACC_NBOCT - 1);
            acc_boct_want = set.acc_boct;
            changed();
            app_say("BASS OCTAVE", BOCT_NAME[set.acc_boct]);
        } else if (ui.play_held && k == EN_K3) {   /* PLAY held, K3: the polyrhythm, slower to faster */
            ui.play_used = 1;
            set.acc_ratio = (uint8_t)clamp((int32_t)set.acc_ratio + (e > 0 ? 1 : -1), 0, (int32_t)NPOLY - 1);
            poly_want = set.acc_ratio;
            changed();
            app_say(PT_NAME[set.acc_ptgt % PT_N], POLY_NAME[set.acc_ratio]);
        } else if (ui.play_held && k == EN_K4) {   /* PLAY held, K4: what it is over */
            ui.play_used = 1;
            set.acc_ptgt = (uint8_t)((set.acc_ptgt + (e > 0 ? 1u : PT_N - 1u)) % PT_N);
            ptgt_want = set.acc_ptgt;
            changed();
            app_say("POLYRHYTHM OF", PT_NAME[set.acc_ptgt]);
        } else if (ui.play_held && k == EN_SELECT) {   /* PLAY held, SELECT: the bar's length in beats */
            char t[12];
            int32_t v = set.acc_meter ? set.acc_meter : (int32_t)METER_LO - 1;   /* (the style's own, then 2 .. 9) */
            ui.play_used = 1;
            v = clamp(v + (e > 0 ? 1 : -1), (int32_t)METER_LO - 1, (int32_t)METER_ODD_HI);   /* (.. then 5/8 to 17/8) */
            set.acc_meter = (uint8_t)(v < (int32_t)METER_LO ? 0 : v);
            meter_want = (uint8_t)meter8_of(set.acc_meter);
            changed();
            meter_text(t);
            app_say("BAR", t);
        } else if (ui.play_held && k == EN_PRESET) {   /* PLAY held, PRESET: how a polyrhythm is made */
            ui.play_used = 1;
            set.acc_pfeel = (uint8_t)(e > 0 ? PF_SNAPPED : PF_EVEN);
            pfeel_want = set.acc_pfeel;
            changed();
            app_say("POLYRHYTHM", set.acc_pfeel == PF_SNAPPED ? "SNAPPED" : "EVEN");
        } else if (ui.play_held && k == EN_ALGO) {   /* PLAY held, ALGO: what has that length */
            ui.play_used = 1;
            set.acc_mtgt = (uint8_t)((set.acc_mtgt + (e > 0 ? 1u : PT_N - 1u)) % PT_N);
            mtgt_want = set.acc_mtgt;
            changed();
            app_say("BAR LENGTH OF", MT_NAME[set.acc_mtgt]);
        } else if (ui.page == PG_STYLES && set.acc_style == STYLE_RES
                   && (k == EN_K1 || k == EN_K2 || k == EN_K3 || k == EN_ALGO)) {
            /* RESULTANT there: K1 the two generators (every pair from 3:2 to 9:8, in order), K2 a third or none,
             * K3 the unit, ALGO plain or with fractioning, and whether it begins again at the bar */
            char t[12];
            if (k == EN_K1) {
                uint32_t a = res_gen(0), b = res_gen(1);
                if (e > 0 && !(a == 9u && b == 8u)) {
                    if (++b >= a) {
                        a++;
                        b = 2;
                    }
                } else if (e < 0 && !(a == 3u && b == 2u)) {
                    if (--b < 2u) {
                        a--;
                        b = a - 1u;
                    }
                }
                set.res_a = (uint8_t)a;
                set.res_b = (uint8_t)b;
                res_ratio_text(t);
                app_say("RESULTANT", t);
            } else if (k == EN_K2) {
                int32_t c = (int32_t)res_gen(2);
                c = e > 0 ? (c ? c + 1 : 2) : c > 2 ? c - 1 : 0;
                set.res_c = (uint8_t)clamp(c, 0, 9);
                int_text(set.res_c, t);
                app_say("THIRD GENERATOR", set.res_c ? set.res_form & 1u ? "NOT WITH FRACTIONING" : t : "NONE");
            } else if (k == EN_K3) {
                set.res_unit = (uint8_t)(clamp((int32_t)res_unit() + (e > 0 ? 1 : -1), 0, (int32_t)RES_U_N - 1) + 1);
                app_say("UNIT", RES_U_NAME[res_unit()]);
            } else {
                set.res_form = (uint8_t)clamp((int32_t)(set.res_form & 3u) + (e > 0 ? 1 : -1), 0, 3);
                app_say("RESULTANT", RES_FORM_NAME[set.res_form & 3u]);
            }
            res_dirty = 1;
            changed();
        } else if (ui.page == PG_STYLES && k == EN_K1) {   /* the styles' page, K1: the chord pattern */
            set.acc_pat = (uint8_t)((set.acc_pat + (e > 0 ? 1u : ACC_NCHORD_PATS - 1u)) % ACC_NCHORD_PATS);
            acc_pat_want = set.acc_pat;
            changed();
            app_say("CHORDS", ACC_CHORD_PATS[set.acc_pat].name);
        } else if (ui.page == PG_STYLES && k == EN_K2) {   /* K2: the bass line */
            /* (a long list: a quick turn goes further, and it stops at its ends, the style's own and WALK first) */
            static uint32_t at;
            uint32_t ms = plat_ms();
            int32_t d = clamp(e, -6, 6) * (ms - at < 45u || e > 1 || e < -1 ? 3 : 1);   /* clicks close together */
            at = ms;
            set.acc_bass = (uint8_t)clamp((int32_t)set.acc_bass + d, 0, (int32_t)ACC_NBASSES - 1);
            acc_bass_want = set.acc_bass;
            changed();
            app_say(acc_bass_fits(ui.pick) ? "BASS" : "BASS: NO FIT", ACC_BASSES[set.acc_bass].name);
        } else if (ui.page == PG_STYLES && k == EN_K3) {   /* K3: how chromatic the bass may be */
            set.acc_chroma = (uint8_t)((set.acc_chroma + (e > 0 ? 1u : 3u)) % 4u);
            acc_chroma_want = set.acc_chroma;
            changed();
            app_say("CHROMATIC", ACC_CHROMA_NAME[set.acc_chroma]);
        } else if (ui.page == PG_STYLES && k == EN_ALGO) {   /* ALGO there: what a contour bass's step is */
            set.acc_move = (uint8_t)((set.acc_move + (e > 0 ? 1u : 3u)) % 4u);
            acc_move_want = set.acc_move;
            changed();
            if (set.acc_move == ACC_MOVE_WALK)   /* (any line: its rhythm, the walking bass's notes) */
                app_say("BASS NOTES", "WALK");
            else
                app_say("BASS MOVES BY", ACC_MOVE_NAME[set.acc_move]);
        } else if (ui.page == PG_STYLES && k == EN_K4) {   /* K4: the part PRESET sets the sound of */
            const uint32_t np = acc_walks(ui.pick) ? 4u : 3u;   /* (the walk's rhythm is a fourth, while the bass walks) */
            ui.acc_part = (uint8_t)((acc_part_now() % np + (e > 0 ? 1u : np - 1u)) % np);
            ui.redraw = 1;
            app_say("PRESET SETS", ACC_PART_NAME[acc_part_now()]);
        } else if (ui.page == PG_STYLES && k == EN_PRESET && acc_part_now() == 3u) {   /* the walk's rhythm */
            set.walk = (uint8_t)(clamp((int32_t)walk_mode() + (e > 0 ? 1 : -1), 0, 2) + 1);
            acc_walk_want = (uint8_t)walk_mode();
            changed();
            app_say("WALK RHYTHM", WALK_NAME[walk_mode()]);
        } else if (ui.page == PG_STYLES && k == EN_PRESET && acc_part_now() >= 2u) {   /* PRESET there: the drums' level */
            char t[8];
            set.acc_dlevel = (uint8_t)clamp((int32_t)set.acc_dlevel + clamp(e, -4, 4) * 5, 0, 125);
            acc_levels();
            changed();
            int_text(set.acc_dlevel, t);
            app_say("DRUM LEVEL", t);
        } else if (ui.page == PG_STYLES && k == EN_PRESET) {   /* .. or that part's sound (the player's stays) */
            uint8_t *v = acc_part_now() ? &set.acc_csound : &set.acc_bsound;
            char name[11];
            *v = (uint8_t)sound_step(*v, e);
            acc_sounds();
            changed();
            acc_sound_name(acc_part_now(), name);
            app_say(acc_part_now() ? "CHORD SOUND" : "BASS SOUND", name);
        } else if (ui.page == PG_MENU && k == EN_SELECT) {   /* the home screen: the cursor (it stops at the ends) */
            ui.menu = (uint8_t)clamp((int32_t)ui.menu + clamp(e, -4, 4), 0, (int32_t)MENU_N - 1);
            ui.redraw = 1;
            app_say("HOME", MENU[ui.menu].name);
        } else if (ui.page == PG_DESIGN && k == EN_SELECT) {   /* the sound design's list: the cursor */
            ui.design = (uint8_t)clamp((int32_t)ui.design + clamp(e, -3, 3), 0, 3);
            ui.redraw = 1;
            app_say("SOUND DESIGN", DESIGN[ui.design].name);
        } else if (ui.page == PG_FILTER && k == EN_SELECT) {   /* the filter: its other row of knobs */
            ui.frow = (uint8_t)((ui.frow + (e > 0 ? 1u : FX_ROWS - 1u)) % FX_ROWS);   /* .. and on to the effects */
            ui.hot = 0;
            ui.redraw = 1;
            app_say(ui.frow < 2u ? "FILTER" : "FX", FX_ROW_NAME[ui.frow]);
        } else if (ui.page == PG_SEQ && (k == EN_SELECT || (k >= EN_K1 && k <= EN_K4) || k == EN_ALGO)) {
            /* the sequencer's page: SELECT the step under the cursor; K1 the pattern, K2 its length, K3 a step's
             * length, K4 the gate; ALGO what PLAY runs */
            char t[8];
            uint32_t pat = set.sq.pat % SQ_NPAT;
            if (k == EN_SELECT) {
                ui.sq_cur = (uint8_t)clamp((int32_t)ui.sq_cur + clamp(e, -4, 4), 0, (int32_t)sq_len() - 1);
                sq_step_text(ui.sq_cur, t);
                app_say("STEP", t);
            } else if (k == EN_K1) {
                set.sq.pat = (uint8_t)clamp((int32_t)pat + (e > 0 ? 1 : -1), 0, (int32_t)SQ_NPAT - 1);
                if (ui.sq_cur >= sq_len())
                    ui.sq_cur = 0;
                int_text((int32_t)set.sq.pat + 1, t);
                app_say("PATTERN", t);
            } else if (k == EN_K2) {
                set.sq.len[pat] = (uint8_t)clamp((int32_t)sq_len() + (e > 0 ? 1 : -1), 1, (int32_t)SQ_NSTEP);
                if (ui.sq_cur >= sq_len())
                    ui.sq_cur = (uint8_t)(sq_len() - 1u);
                int_text((int32_t)sq_len(), t);
                app_say("LENGTH", t);
            } else if (k == EN_K3) {
                set.sq.rate = (uint8_t)clamp((int32_t)set.sq.rate + (e > 0 ? 1 : -1), 0, 3);
                app_say("STEP LENGTH", ARP_RATE_NAME[set.sq.rate]);
            } else if (k == EN_K4) {
                set.sq.gate = (uint8_t)clamp((int32_t)set.sq.gate + clamp(e, -4, 4) * 5, 20, 100);
                int_text(set.sq.gate, t);
                app_say("GATE", t);
            } else {
                set.sq.mode = (uint8_t)clamp((int32_t)set.sq.mode + (e > 0 ? 1 : -1), 0, (int32_t)SQ_NMODE - 1);
                if (set.sq.mode != SQ_OFF)
                    set.ch.mode = SQ_OFF;   /* (one melody at a time with PLAY) */
                app_say("PLAY RUNS", set.sq.mode == SQ_OFF ? "THE BACKING" : set.sq.mode == SQ_WITH
                        ? "THE PATTERN WITH IT" : "THE PATTERN ALONE");
            }
            changed();
            ui.redraw = 1;
        } else if (ui.page == PG_CHANT && (k == EN_SELECT || (k >= EN_K1 && k <= EN_K4) || k == EN_ALGO)) {
            /* the melody maker's page: SELECT the chant; K1 the scale tone its final is on, K2 the octave, K3 a
             * note's length, K4 the gate; ALGO what PLAY runs. A first chant chosen is one to hear: PLAY runs it too */
            char t[12] = "";
            const int32_t one = e > 0 ? 1 : -1;
            uint32_t n;
            (void)ch_scale(&n);
            if (k == EN_SELECT) {
                set.ch.tune = (uint8_t)(((int32_t)(set.ch.tune + 8u * CHANT_N) + clamp(e, -8, 8)) % (int32_t)CHANT_N);
                app_say("CHANT", CHANT[set.ch.tune].name);
            } else if (k == EN_K1) {
                set.ch.start = (uint8_t)((set.ch.start % n + (e > 0 ? 1u : n - 1u)) % n);
                ch_start_text(t);
                app_say("FINAL", t);
            } else if (k == EN_K2) {
                set.ch.oct = (int8_t)clamp(set.ch.oct + one, -2, 2);
                signed_text(set.ch.oct, t);
                app_say("OCTAVE", t);
            } else if (k == EN_K3) {
                set.ch.rate = (uint8_t)(clamp((int32_t)ch_rate() + one, 0, 3) + 1);
                app_say("NOTE LENGTH", ARP_RATE_NAME[ch_rate()]);
            } else if (k == EN_K4) {
                set.ch.gate = (uint8_t)clamp((int32_t)ch_gate() + clamp(e, -4, 4) * 5, 20, 100);
                int_text(set.ch.gate, t);
                app_say("GATE", t);
            }
            if (k == EN_ALGO)
                set.ch.mode = (uint8_t)clamp((int32_t)set.ch.mode + one, 0, (int32_t)SQ_NMODE - 1);
            else if (k == EN_SELECT && set.ch.mode == SQ_OFF)
                set.ch.mode = SQ_WITH;
            if (set.ch.mode != SQ_OFF)
                set.sq.mode = SQ_OFF;    /* (one melody at a time with PLAY) */
            if (k == EN_ALGO)
                app_say("PLAY RUNS", set.ch.mode == SQ_OFF ? "THE BACKING" : set.ch.mode == SQ_WITH
                        ? "THE CHANT WITH IT" : "THE CHANT ALONE");
            changed();
            ui.redraw = 1;
        } else if (ui.page == PG_DPAT && (k == EN_SELECT || (k >= EN_K1 && k <= EN_K4) || k == EN_ALGO)) {
            /* a pattern's page: SELECT the row (the drums, BASS, CHORDS, CHAIN); K1 the pattern, K2 its length, K3
             * its grid, K4 the note the bass's steps are given; ALGO whether PLAY uses the row's part of it (the
             * drums, the bass, the chords), or on the chain's row whether PLAY goes through the chain */
            const uint32_t pt = set.dp.pat % DP_NPAT, row = ui.dprow % DP_ROWS;
            char t[8];
            if (k == EN_SELECT) {
                ui.dprow = (uint8_t)clamp((int32_t)row + clamp(e, -4, 4), 0, (int32_t)DP_ROWS - 1);
                if (ui.dprow < DR_N) {
                    ui.drum = ui.dprow;
                    if (!acc_want)
                        drum_hear();
                    app_say("DRUM", dr_name(ui.drum));
                } else {
                    app_say("ROW", dp_row_name(ui.dprow));
                }
            } else if (k == EN_K4) {
                ui.dpdeg = (uint8_t)clamp((int32_t)(ui.dpdeg ? ui.dpdeg : 1u) + (e > 0 ? 1 : -1), 1, (int32_t)DPB_N);
                app_say("BASS NOTE", DPB_NAME[ui.dpdeg]);
            } else {
                if (k == EN_K1) {
                    set.dp.pat = (uint8_t)clamp((int32_t)pt + (e > 0 ? 1 : -1), 0, (int32_t)DP_NPAT - 1);
                    if (set.dp.use)          /* (in use: the one shown is the one heard) */
                        set.dp.use = (uint8_t)(set.dp.pat + 1u);
                    int_text((int32_t)set.dp.pat + 1, t);
                    app_say("PATTERN", t);
                } else if (k == EN_K2) {
                    set.dp.len[pt] = (uint8_t)clamp((int32_t)dp_len(pt) + (e > 0 ? 1 : -1), 1, (int32_t)DP_NSTEP);
                    int_text(set.dp.len[pt], t);
                    app_say("PATTERN LENGTH", t);
                } else if (k == EN_K3) {
                    set.dp.grid[pt] = (uint8_t)(e > 0);
                    app_say("PATTERN GRID", set.dp.grid[pt] ? "TRIPLETS" : "16THS");
                } else if (row == DP_CHAIN) {
                    set.dq.chain_on = (uint8_t)(e > 0 && dp_chain_len());
                    app_say("CHAIN", set.dq.chain_on ? "ON" : dp_chain_len() ? "OFF" : "EMPTY");
                } else if (row == DP_BASS) {
                    set.dq.use_bass = (uint8_t)(e > 0);
                    app_say("PLAY'S BASS", set.dq.use_bass ? "THIS PATTERN" : "AS CHOSEN");
                } else if (row == DP_CHORD) {
                    set.dq.use_chord = (uint8_t)(e > 0);
                    app_say("PLAY'S CHORDS", set.dq.use_chord ? "THIS PATTERN" : "AS CHOSEN");
                } else {
                    set.dp.use = (uint8_t)(e > 0 ? pt + 1u : 0u);
                    app_say("PLAY'S DRUMS", set.dp.use ? "THIS PATTERN" : "STYLE'S OWN");
                }
                changed();
                dp_build();
            }
            ui.redraw = 1;
        } else if (ui.page == PG_DRUMS && k == EN_SELECT) {   /* the drums' page: SELECT the drum; K1 to K4, ALGO */
            ui.drum = (uint8_t)(((int32_t)(ui.drum + 8u * DR_N) + clamp(e, -4, 4)) % (int32_t)DR_N);
            ui.drum_arm = 0;
            drum_hear();
            ui.redraw = 1;
            app_say("DRUM", dr_name(ui.drum));
        } else if (ui.page == PG_DRUMS && k >= EN_K1 && k <= EN_K4) {
            ui.drum_arm = 0;
            drum_edit(k - EN_K1, e);
        } else if (ui.page == PG_DRUMS && k == EN_ALGO) {
            ui.drum_arm = 0;
            drum_edit(4u, e);
        } else if (ui.page == PG_DRUMS && k == EN_PRESET) {   /* the drum as made: armed only, SEL does it */
            char t[24] = "";
            ui.drum_arm = (uint8_t)(e > 0);
            text_cat(t, dr_name(ui.drum));
            text_cat(t, " AS MADE?");
            app_say(t, ui.drum_arm ? "SEL CONFIRMS" : "NO");
            ui.redraw = 1;
        } else if (ui.page == PG_SETUP && k == EN_SELECT) {   /* the settings: SELECT the row, K1 its value */
            ui.setrow = (uint8_t)clamp((int32_t)ui.setrow + clamp(e, -4, 4), (int32_t)ST_FIRST(ui.setrow),
                                       (int32_t)(ST_FIRST(ui.setrow) + ST_COUNT(ui.setrow)) - 1);
            ui.reset_arm = 0;
            ui.fact_arm = 0;
            ui.redraw = 1;
            app_say(ui.setrow > ST_ADVANCED ? "ADVANCED" : "SETTING", ST_NAME[ui.setrow]);
        } else if (ui.page == PG_SETUP && k == EN_K1) {
            setup_edit(ui.setrow, e);
        } else if (PG_VOICE(ui.page) && k >= EN_K1 && k <= EN_K4) {   /* a page of the voice: its four */
            const par_t *p = par_at(k - EN_K1);
            char t[8];
            if (p->kind == PK_NONE)
                continue;
            par_set(p, par_get(p) + clamp(e, -4, 4) * p->step);
            par_text(p, t);
            if (p->kind == PK_FX) {          /* an effect's: said with the effect's name ("DELAY TIME", "DELAY" ON) */
                char nm[24] = "";
                text_cat(nm, FX_ROW_NAME[ui.frow % FX_ROWS]);
                if (p->hi != 1) {
                    text_cat(nm, " ");
                    text_cat(nm, p->name);
                }
                app_say(nm, t);
            } else
            app_say(p->name, t);
            ui.hot = (uint8_t)(k - EN_K1 + 1u);
        } else if (k == EN_SELECT && ui.page == PG_EDIT) {   /* SELECT: the section's rows */
            static const char *const SECT[SC_N] = {"OP1", "OP2", "OP3", "OP4", "OP5", "OP6", "PITCH", "GLOBAL"};
            char t[32] = "";
            uint32_t n = edit_rows();
            ui.row = (uint8_t)((ui.row % n + (e > 0 ? 1u : n - 1u)) % n);
            text_cat(t, ui.sect == SC_GLO ? GLO_ROW_NAME[ui.row] : ui.sect == SC_PIT ? PIT_ROW_NAME[ui.row]
                     : OP_ROW_NAME[ui.row]);
            app_say(SECT[ui.sect], t);
            ui.redraw = 1;
        } else if (k == EN_SELECT && ui.page == PG_LFO) {    /* .. and the LFO's two */
            ui.lrow = (uint8_t)((ui.lrow + 1u) % LFO_ROWS);
            app_say("LFO", LFO_ROW_NAME[ui.lrow]);
            ui.redraw = 1;
        } else if (k == EN_SELECT && ui.page != PG_SOUNDS) {   /* SELECT: the cursor in the list of ensembles */
            if (ui.page == PG_ROOMS && rl_n)
                ui.pick = (uint8_t)(((int32_t)(ui.pick + 8u * rl_n) + clamp(e, -8, 8)) % (int32_t)rl_n);
            else if (ui.page == PG_STYLES) {     /* the style, at once (it starts from its first bar) */
                ui.pick = (uint8_t)(((int32_t)(ui.pick + 8u * NSTYLES) + clamp(e, -8, 8)) % (int32_t)NSTYLES);
                style_take(ui.pick);
            }
            else if (ui.page == PG_HOME)     /* the harmony view: the accompaniment's style, as on its page */
                style_take((uint32_t)(((int32_t)(set.acc_style + 8u * NSTYLES) + clamp(e, -8, 8)) % (int32_t)NSTYLES));
            ui.redraw = 1;
        } else if (PG_STILL(ui.page) && (k == EN_ALGO || (k >= EN_K1 && k <= EN_K4))) {   /* (nothing there is theirs) */
        } else if (k == EN_K1 && set.fix == FIX_RHY) {   /* K1 in RHYTHMICON: scale, chord, or the root's harmonics */
            const uint32_t at = set.fix_opt & FO_HARM ? 2u : set.source, to = (at + (e > 0 ? 1u : 2u)) % 3u;
            set.fix_opt = (uint8_t)(to == 2u ? set.fix_opt | FO_HARM : set.fix_opt & ~FO_HARM);
            if (to < 2u)
                set.source = (uint8_t)to;
            changed();
            app_say("SOURCE", src_name());
            map_seq++;
        } else if (k == EN_K1) {             /* K1: scale or chord */
            step_setting(&set.source, e, SRC_N, "SOURCE", SRC_NAME);
            map_seq++;
        } else if (k == EN_K2) {             /* K2: what is done with a note */
            set.fix = (uint8_t)((set.fix + (e > 0 ? 1u : FIX_N - 1u)) % FIX_N);
            changed();
            app_say("MODE", fix_name());
            map_seq++;
        } else if (k == EN_K3 && set.fix == FIX_RHY) {   /* K3 in RHYTHMICON: n pulses a bar, or one every n units */
            set.fix_opt = (uint8_t)(e > 0 ? set.fix_opt | FO_UNITS : set.fix_opt & ~FO_UNITS);
            changed();
            app_say("PULSES", set.fix_opt & FO_UNITS ? "EVERY N UNITS" : "N A BAR");
            map_seq++;
        } else if (k == EN_K3) {             /* K3: the accompaniment's level */
            acc_level_turn(e);
        } else if (k == EN_K4) {             /* K4 on the harmony view: the filter's cutoff, as FX's K1 */
            const par_t *c = &PAR_FLT[0][0];
            char t[16];
            par_set(c, par_get(c) + clamp(e, -4, 4) * c->step);
            par_text(c, t);
            app_say("CUTOFF", t);
        } else if (k == EN_PRESET || (k == EN_SELECT && ui.page == PG_SOUNDS)) {   /* PRESET: the sound (and SELECT
                                                                                    * in the list of them) */
            char name[11];
            set.sound = (uint8_t)sound_step(set.sound, e);
            sound_load(set.sound, 1);
            changed();
            sound_name(set.sound, name);
            app_say("SOUND", name);
        } else if (k == EN_ALGO) {           /* ALGO: the loaded voice's algorithm, 1..32 */
            char t[12] = "";
            sound_algorithm(e > 0 ? 1 : -1);
            int_text(snd_alg + 1, t);
            app_say("ALGORITHM", t);
        }
    }
    if (acted && ui.title) {                 /* anything touched ends the title (and does what it does) */
        ui.title = 0;
        lcd_fill(0, 0, 240, 240, C_BLACK);
        ui.redraw = 1;
    }
    {
        static uint32_t keys_was;
        if (acted || btn != ui.btn || keys != keys_was)
            ui.touch_at = plat_ms();
        keys_was = keys;
    }
    if (btn != ui.btn)
        ui.redraw = 1;
    ui.btn = btn;
    lights(btn, keys);
}

void app_input_only(void) { input(); }

/* ------------------------------------------- the pictures of the voice's pages --- */
/* The envelope's, the LFO's, and the filter's pages draw what their knobs make, in a strip GR_H high over four
 * columns GR_COL wide, K1's to K4's. Each knob has a colour (the mark's four), and its part of the picture is in it. */
#define GR_X 8
#define GR_Y 19
#define GR_H 44
#define GR_COL 56
static const uint16_t KNOB_C[4] = {LOGO_PINK, LOGO_LILAC, LOGO_CYAN, LOGO_BLUE};

static void gr_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint16_t c, uint32_t heavy)
{
    int32_t k, n = heavy ? 4 : 2;
    for (k = 0; k < n; k++)
        cv_line(x0, y0 - k, x1, y1 - k, c);
}

/* The loudness over time. Each stage has its own column: the attack rises from the left of the first and holds;
 * the decay falls to the sustain's height and holds; the sustain is level; the release falls to the end. A faster
 * stage is steeper, so more of its column is the level it reaches. The shape is the loaded sound's own: its
 * loudest carrier's rates and levels (a DX7 envelope: the attack to level 1, the decays to level 3, the release to
 * level 4) with the page's values over them; `made`: without them (the thin line under it). */
static void env_shape(uint32_t made, int32_t *px, int32_t *py)   /* nine points */
{
    uint32_t k, car = sa_synth_carriers(snd_alg), best = 0, lev = 0;
    const uint8_t *op;
    int32_t r1, r2, r4, l1, l3, l4, x, c;
    for (k = 0; k < 6u; k++)
        if ((car >> k & 1u) && snd_base[k * 21u + 16u] >= lev) {
            lev = snd_base[k * 21u + 16u];
            best = k;
        }
    op = &snd_base[best * 21u];
    r1 = clamp(op[0] - (made ? 0 : tw[TW_ATK]), 0, 99);
    r2 = clamp((op[1] + op[2]) / 2 - (made ? 0 : tw[TW_DEC]), 0, 99);
    r4 = clamp(op[3] - (made ? 0 : tw[TW_REL]), 0, 99);
    l1 = op[4];
    l3 = clamp(op[6] + (made ? 0 : tw[TW_SUS]), 0, 99);
    l4 = op[7];
#define EY(l) (GR_Y + GR_H - (l) * GR_H / 99)
#define EW(r) (3 + (99 - (r)) * (GR_COL - 8) / 99)
    for (c = 0; c < 4; c++) {
        x = GR_X + c * GR_COL;
        px[2 * c] = x;
        px[2 * c + 1] = x + (c == 0 ? EW(r1) : c == 1 ? EW(r2) : c == 3 ? EW(r4) : 0);
        py[2 * c] = c == 0 ? EY(l4) : c == 1 ? EY(l1) : EY(l3);
        py[2 * c + 1] = c == 0 ? EY(l1) : c == 3 ? EY(l4) : EY(l3);
    }
    px[8] = GR_X + 4 * GR_COL - 2;
    py[8] = EY(l4);
#undef EY
#undef EW
}

static void env_graph(uint32_t hot)
{
    int32_t x[9], y[9], i;
    env_shape(1, x, y);
    for (i = 0; i < 8; i++)
        cv_line(x[i], y[i], x[i + 1], y[i + 1], C_DIM);
    env_shape(0, x, y);
    for (i = 0; i < 8; i++)
        gr_line(x[i], y[i], x[i + 1], y[i + 1], KNOB_C[i / 2], hot == (uint32_t)i / 2u + 1u);
    for (i = 1; i < 8; i += 2)           /* where a stage arrives */
        cv_rect(x[i] - 2, y[i] - 3, 5, 5, hot == (uint32_t)i / 2u + 1u ? C_WHITE : KNOB_C[i / 2]);
}

/* The LFO: its wave across the strip, closer together the faster it goes (K1), growing from nothing over the delay
 * (K2); at the right two bars, how far it bends the pitch (K3) and the loudness (K4). The wave is the sound's own
 * kind (a triangle, a saw, a square, a sine; the sample and hold as a square). */
static void lfo_graph(uint32_t hot)
{
    int32_t speed = tw[TW_LSPD], delay = tw[TW_LDLY], dp = tw[TW_LPIT], da = tw[TW_LAMP];
    int32_t w = GR_COL * 4 - 22, per = 96 - speed * 86 / 99, ramp = delay * (w - 20) / 99, mid = GR_Y + GR_H / 2;
    int32_t depth = dp > da ? dp : da, amp = 4 + depth * (GR_H / 2 - 5) / 99, x, py = mid, wave = snd_base[142];
    for (x = 0; x <= w; x++) {
        int32_t ph = (x - ramp) % per, a = x < ramp ? amp * x / (ramp ? ramp : 1) : amp, v, yy;
        if (ph < 0)
            ph += per;
        ph = ph * 256 / per;             /* 0..255 through a cycle */
        if (wave == 1)
            v = 128 - ph;                /* saw down */
        else if (wave == 2)
            v = ph - 128;                /* saw up */
        else if (wave == 3 || wave == 5)
            v = ph < 128 ? 128 : -128;
        else if (wave == 4) {            /* a sine, by two parabolas */
            int32_t q = ph < 128 ? ph : ph - 128;
            v = q * (128 - q) / 32;
            v = ph < 128 ? v : -v;
        } else {
            v = ph < 64 ? ph * 2 : ph < 192 ? 256 - ph * 2 : ph * 2 - 512;   /* a triangle */
        }
        yy = mid - v * a / 128;
        if (x)
            gr_line(GR_X + x - 1, py, GR_X + x, yy, x < ramp ? KNOB_C[1] : KNOB_C[0], hot == (x < ramp ? 2u : 1u));
        py = yy;
    }
    cv_rect(GR_X + w + 6, GR_Y + GR_H - dp * GR_H / 99, hot == 3u ? 6 : 4, dp * GR_H / 99 + 1, KNOB_C[2]);
    cv_rect(GR_X + w + 14, GR_Y + GR_H - da * GR_H / 99, hot == 4u ? 6 : 4, da * GR_H / 99 + 1, KNOB_C[3]);
}

static int32_t db_of(float p)            /* 10 log10 of a power, in tenths of a dB, to a tenth of an octave or so */
{
    union { float f; uint32_t u; } b;
    b.f = p;
    return ((int32_t)(b.u >> 23 & 255u) - 127) * 30 + (int32_t)((b.u & 0x7FFFFFu) >> 13) * 30 / 1024;
}

/* The filter: what it lets through, low notes at the left and high at the right, as a line that is level, rises to
 * the resonance's peak at the cutoff, and falls away past it (24 dB an octave). The cutoff is the mark under the
 * line (K1's colour); the peak is K2's; the envelope's reach is a bar from the cutoff to where a note takes it
 * (K3's); the drive is a bar at the left (K4's). Open, the line is level all the way. */
static void flt_graph(uint32_t hot)
{
    int32_t cut = tw[TW_FCUT], res = tw[TW_FRES], env = tw[TW_FENV], drive = tw[TW_FDRV];
    int32_t w = GR_COL * 4 - 12, x0 = GR_X + 10, zero = GR_Y + 16, floor_y = GR_Y + GR_H, xc, x, py = zero;
    float q = (float)res * (1.0f / 127.0f), k = 1.414f * (1.0f - q) * (1.0f - q) + 0.06f;
    uint32_t second = ui.frow == 1u;
    char t[12];
    cv_rect(GR_X, floor_y - drive * GR_H / 127, hot == 4u && !second ? 6 : 4, drive * GR_H / 127 + 1, KNOB_C[3]);
    if (cut >= (int32_t)FLT_OPEN) {
        gr_line(x0, zero, x0 + w, zero, C_WHITE, 0);
        cv_text(x0 + w - text_w(&FONT_XS, "OPEN: NO FILTER") - 2, zero + 8, &FONT_XS, "OPEN: NO FILTER", C_GRAY);
        return;
    }
    xc = x0 + cut * w * 865 / 109000;    /* the strip is the cutoff's whole range: 109 semitones */
    for (x = 0; x <= w; x++) {
        /* (the pitch at x, as the cutoff's ratio to it: 2^(semitones / 12), by octaves and a straight bit between) */
        int32_t st = (x0 + x - xc) * 109 * 16 / w, o = st >= 0 ? st / 192 : -((-st + 191) / 192), fr = st - o * 192, yy;
        float r = (o >= 0 ? (float)(1u << (o > 12 ? 12 : o)) : 1.0f / (float)(1u << (-o > 12 ? 12 : -o)))
                  * (1.0f + (float)fr * (1.0f / 192.0f)), r2 = r * r, a = (1.0f - r2) * (1.0f - r2);
        float pw = 1.0f / ((a + k * k * r2) * (a + 2.0f * r2));
        int32_t near = x0 + x - xc < 0 ? xc - x0 - x : x0 + x - xc;
        yy = clamp(zero - db_of(pw) * 2 / 30, GR_Y - 2, floor_y);   /* 1.5 dB a row: the peak, 24 dB, is 16 up */
        if (x)
            gr_line(x0 + x - 1, py, x0 + x, yy, near < 10 && res ? KNOB_C[1] : C_WHITE, hot == 2u && !second && near < 10);
        py = yy;
    }
    cv_rect(xc - (hot == 1u && !second ? 2 : 1), floor_y - 6, hot == 1u && !second ? 5 : 3, 7, KNOB_C[0]);
    if (env) {                           /* where its envelope takes the cutoff at a note */
        int32_t xe = clamp(xc + env * w / 109, x0, x0 + w);
        cv_rect(xe < xc ? xe : xc, floor_y + 3, (xe < xc ? xc - xe : xe - xc) + 1, hot == 3u && !second ? 3 : 2, KNOB_C[2]);
    }
    int_text((int32_t)flt_hz((uint32_t)cut), t);
    text_cat(t, " HZ");
    cv_text(96, 2, &FONT_XS, t, C_WHITE);
}

/* An effect's row: a picture of what its knobs make, in their colours, dim while it is off. The chorus: its sweep,
 * closer together the faster (K1), taller the deeper (K2). The delay: the note and its repeats, as far apart as its
 * time is of a second (K1), each lower by what is fed back (K2), as tall as its mix (K3). The reverb: its tail, as
 * long as its decay (K2) and as tall as its mix (K3). The sends: a bar each. */
static void fx_graph(uint32_t row, uint32_t hot)
{
    const fx_par_t *f = &set.fx;
    int32_t x0 = GR_X + 2, w = GR_COL * 4 - 8, floor_y = GR_Y + GR_H, x, py = 0;
    uint32_t on = row == 2u ? f->cho_on : row == 3u ? f->dly_on : row == 4u ? f->rev_on : 1u;
    char t[12];
    if (row < FX_ROWS - 1u)
        cv_text(232 - text_w(&FONT_XS, on ? "ON" : "OFF") - 46, 2, &FONT_XS, on ? "ON" : "OFF", on ? C_WHITE : C_GRAY);
    if (row == 2u) {
        int32_t per = 120 - f->cho_rate * 104 / 127, amp = 2 + f->cho_depth * (GR_H / 2 - 4) / 127, mid = GR_Y + GR_H / 2;
        for (x = 0; x <= w; x++) {
            int32_t ph = x % per * 256 / per, v = ph < 128 ? ph * 2 - 128 : 384 - ph * 2;   /* a triangle */
            int32_t yy = mid - v * amp / 128;
            if (x)
                gr_line(x0 + x - 1, py, x0 + x, yy, on ? KNOB_C[hot == 2u ? 1 : 0] : C_DIM, hot == 1u || hot == 2u);
            py = yy;
        }
        cv_rect(x0 + w + 2, floor_y - f->cho_mix * GR_H / 127, hot == 3u ? 5 : 3, f->cho_mix * GR_H / 127 + 1,
                on ? KNOB_C[2] : C_DIM);
    } else if (row == 3u) {
        int32_t ms = (int32_t)fx_time_ms(f->dly_time, hs_bpm10 ? hs_bpm10 : 1200u), gap = clamp(ms * w / 1000, 3, w),
                h = GR_H - 2, k = 0;
        cv_rect(x0, floor_y - (GR_H - 2), 3, GR_H - 1, C_WHITE);   /* the note itself */
        h = h * f->dly_mix / 127;
        for (x = gap; x <= w && h > 0 && k < 24; x += gap, k++) {
            cv_rect(x0 + x, floor_y - h, hot == 1u ? 3 : 2, h + 1, on ? KNOB_C[k ? 1 : 2] : C_DIM);
            h = h * f->dly_fb * 95 / 10000;
        }
        int_text(ms, t);
        text_cat(t, " MS");
        cv_text(96, 2, &FONT_XS, t, C_WHITE);
    } else if (row == 4u) {
        int32_t h0 = (GR_H - 2) * f->rev_mix / 127, len = 12 + f->rev_decay * (w - 12) / 127;
        cv_rect(x0, floor_y - (GR_H - 2), 3, GR_H - 1, C_WHITE);
        for (x = 4; x <= len; x++) {     /* a tail falling away, straight for the eye */
            int32_t h = h0 * (len - x) / len;
            cv_rect(x0 + x, floor_y - h, 1, h + 1, on ? KNOB_C[hot == 2u ? 1 : 2] : C_DIM);
        }
        cv_text(96, 2, &FONT_XS, fx_type_name(f->rev_type), C_WHITE);
    } else {
        cv_text(x0, GR_Y + 4, &FONT_XS, "BASS AND CHORDS", C_GRAY);
        cv_rect(x0 + 96, GR_Y + 5, 120, 5, C_DIM);
        cv_rect(x0 + 96, GR_Y + 5, f->send_back * 120 / 127 + 1, hot == 1u ? 7 : 5, KNOB_C[0]);
        cv_text(x0, GR_Y + 24, &FONT_XS, "DRUMS", C_GRAY);
        cv_rect(x0 + 96, GR_Y + 25, 120, 5, C_DIM);
        cv_rect(x0 + 96, GR_Y + 25, f->send_drums * 120 / 127 + 1, hot == 2u ? 7 : 5, KNOB_C[1]);
    }
}

/* The title, at switch-on: the mark (its hexagon is on the screen from the boot, app_splash; the rest comes in piece
 * by piece), then the name under it. */
static void title_draw(uint32_t stage)
{
    cv_begin(240, 132, C_BLACK);
    logo_draw(45, 2, 150, stage < LOGO_N ? stage + 1u : LOGO_N);
    cv_blit(0, 0);
    cv_begin(240, 108, C_BLACK);
    if (stage >= LOGO_N) {
        cv_text((240 - text_w(&FONT_B, "SCALE NAVIGATOR")) / 2, 14, &FONT_B, "SCALE NAVIGATOR", C_WHITE);
        cv_text((240 - text_w(&FONT_B, APP_NAME)) / 2, 38, &FONT_B, APP_NAME, LOGO_LILAC);
        cv_text((240 - text_w(&FONT_XS, "FIRMWARE " APP_VERSION)) / 2, 84, &FONT_XS, "FIRMWARE " APP_VERSION, C_DIM);
    }
    cv_blit(0, 132);
}

void app_splash(void)                    /* the boot's screen (fm1-base, before app_init): the hexagon alone */
{
    lcd_fill(0, 0, 240, 240, 0);
    cv_begin(240, 132, 0);
    logo_draw(45, 2, 150, 1);
    cv_blit(0, 0);
}

/* The oscilloscope's picture, on the page's canvas: a yellow line on grey, as the stock FM-1 draws its own. The
 * height is the picture's own loudest point, to the next power of two, so a soft note is not a flat line and a
 * chord is not cut off; under it the sound's name. Two and a half turns of the lowest note held fill the width
 * (scope_ask), so a low note and a high one are both a wave and not a blur. */
#define SCOPE_C RGB(248, 235, 5)
static uint32_t scope_n, scope_peak;     /* pictures drawn; the last one's loudest point (the tests') */
static void scope_body(void)
{
    char name[11];
    int32_t i, peak = 0, range = 1024, mid = 56, py = 0;
    for (i = 0; i < (int32_t)SCOPE_N; i++) {
        int32_t a = scope.y[i] < 0 ? -scope.y[i] : scope.y[i];
        if (a > peak)
            peak = a;
    }
    while (range < peak && range < 32768)
        range *= 2;
    scope_peak = (uint32_t)peak;
    cv_rect(4, 2, (int32_t)SCOPE_N, 110, C_LINE);
    for (i = 0; i < (int32_t)SCOPE_N; i++) {
        int32_t y = mid - scope.y[i] * 52 / range;
        y = clamp(y, 3, 110);
        if (i)
            gr_line(4 + i - 1, py, 4 + i, y, SCOPE_C, 0);
        py = y;
    }
    sound_name(set.sound, name);
    cv_text(10, 117, &FONT_XS, name, C_GRAY);
    cv_text(232 - text_w(&FONT_XS, "HOME back"), 117, &FONT_XS, "HOME back", C_GRAY);
}

static void scope_ask(void)              /* the next picture, please: at a pace the lowest held note sets */
{
    /* the frames of one turn of notes 0..11 (8.18 Hz up), halved for each octave above */
    static const uint16_t PER[12] = {5394, 5091, 4805, 4536, 4281, 4041, 3814, 3600, 3398, 3207, 3027, 2857};
    uint32_t n, dec = 4;
    for (n = 0; n < 128u; n++)
        if (snd_gate[n >> 5] >> (n & 31u) & 1u) {
            uint32_t per = PER[n % 12u] >> (n / 12u);
            dec = (per * 5u / 2u + SCOPE_N / 2u) / SCOPE_N;
            break;
        }
    scope.dec = (uint8_t)clamp((int32_t)dec, 1, 16);
    scope.ready = 0;
    scope.arm = 1;
}

static void scope_frame(uint32_t now)    /* the page is shown: a picture every 60 ms, the middle of the screen only */
{
    if (!scope.arm && !scope.ready)
        scope_ask();
    if (!scope.ready || now - ui.scope_at < 60u)
        return;
    ui.scope_at = now;
    cv_begin(240, 132, C_BLACK);
    scope_body();
    cv_blit(0, 36);
    scope_n++;
    scope_ask();
}

static void draw(void)
{
    char t[40];
    uint32_t i;
    if (ui.title) {
        title_draw(ui.title_st);
        return;
    }
    cv_begin(240, 32, C_BLACK);
    if (plat_ms() < ui.msg_until) {
        int32_t x = cv_text(10, 6, &FONT_B, ui.msg[0], C_WHITE);
        if (ui.msg_name)                     /* a note's or an ensemble's name: its signs drawn */
            name_draw(x + 8, 6, 1, ui.msg[1], NM_WORD, C_HI);
        else
            cv_text(x + 8, 6, &FONT_B, ui.msg[1], C_HI);
    } else {                             /* the ensemble's name once a host has sent it; then where the harmony comes from */
        char room[HS_NAME_MAX + 1u];
        uint32_t n;
        for (n = 0; n < HS_NAME_MAX && hs_room[n]; n++)
            room[n] = hs_room[n];
        room[n] = 0;
        /* at the right: how the harmony arrives (USB, BLE, the TRS jack), LOST once the host has gone quiet, SOLO
         * before any host; under it ARP, or BT while something is connected over Bluetooth */
        {
            int32_t x = 10;
            if (ui.page == PG_HOME && !n) {  /* no ensemble named yet: the mark before the firmware's name */
                logo_draw(2, 1, 30, LOGO_N);
                x = 38;
            }
            if (ui.page == PG_HOME && n)     /* the ensemble's name, a note's name in it with its sign */
                x = name_draw(x, 6, 1, room, NM_WORD, C_WHITE);
            else
            x = cv_text(x, 6, &FONT_B, ui.page == PG_ROOMS ? "ENSEMBLES" : ui.page == PG_ENV ? "ENVELOPE"
                    : ui.page == PG_LFO ? "LFO" : ui.page == PG_EDIT ? "EDIT" : ui.page == PG_STYLES ? "ACCOMPANIMENT"
                    : ui.page == PG_MENU ? "HOME" : ui.page == PG_SOUNDS ? "SOUNDS" : ui.page == PG_DRUMS ? "DRUMS"
                    : ui.page == PG_SETUP ? (ui.setrow > ST_ADVANCED ? "ADVANCED" : "SETTINGS") : ui.page == PG_FILTER ? (ui.frow < 2u ? "FILTER" : FX_ROW_NAME[ui.frow % FX_ROWS])
                    : ui.page == PG_DESIGN ? "SOUND DESIGN" : ui.page == PG_SEQ ? "SEQUENCER"
                    : ui.page == PG_SCOPE ? "OSCILLOSCOPE" : ui.page == PG_DPAT ? "PATTERN"
                    : ui.page == PG_CHANT ? "MELODY MAKER" : ui.page == PG_CREDITS ? "CREDITS" : APP_NAME, C_WHITE);
            if (acc_want && ui.page != PG_STYLES && x <= 124) {   /* PLAY running: the style, where the title leaves room, */
                x = cv_text(x + 8, 9, &FONT_XS, style_of(set.acc_style)->name, C_GRAY);   /* and a polyrhythm */
                if (set.acc_ratio != POLY_ONE && x <= 160)
                    cv_text(x + 6, 9, &FONT_XS, POLY_NAME[set.acc_ratio % NPOLY], C_GRAY);
            }
        }
        cv_text(200, 3, &FONT_XS, !hs_alive ? "SOLO" : ui.lost ? "LOST" : hs_from & TO_WIFI ? "WIFI" : hs_from & TO_USB ? "USB" : hs_from & TO_BLE ? "BLE" : "TRS",
                hs_alive && !ui.lost ? C_WHITE : C_DIM);
        if (ui.low && (plat_ms() >> 9 & 1u))     /* (in turn with what else is shown there) */
            cv_text(176, 17, &FONT_XS, "LOW BATT", C_HI);
        else if (acc_want)
            cv_text(200, 17, &FONT_XS, "PLAY", C_WHITE);
        else if (arp_on)
            cv_text(200, 17, &FONT_XS, ui.arp_latch ? "LATCH" : "ARP", C_WHITE);
        else if (FM1B_BLE && plat_ble_connected())
            cv_text(200, 17, &FONT_XS, "BT", C_GRAY);
    }
    cv_blit(0, 0);
    cv_begin(240, 132, C_BLACK);
    if (ui.page == PG_STYLES) {          /* the accompaniment: SELECT is the style, at once; SEQ or HOME leaves */
        /* the style in a bar across the top, with its place in the list; then a line for each control, named by
         * the knob that sets it: K1 to K3 and ALGO, K4 (what PRESET sets) over the three things it chooses among,
         * and what the knobs do with PLAY held */
        char name[11], t[24];
        int fits = acc_bass_fits(ui.pick), pfits = acc_pat_fits(ui.pick);
        uint8_t ch = set.acc_chroma ? (uint8_t)(set.acc_chroma - 1u) : style_of(ui.pick % NSTYLES)->chroma;
        cv_rect(4, 1, 232, 20, C_WHITE);
        cv_text(10, 3, &FONT_B, style_of(ui.pick % NSTYLES)->name, C_BLACK);
        t[0] = 0;
        text_cat(t, "SELECT ");
        int_text((int32_t)ui.pick + 1, name);
        text_cat(t, name);
        text_cat(t, "/");
        int_text((int32_t)NSTYLES, name);
        text_cat(t, name);
        cv_text(152, 6, &FONT_XS, t, C_BLACK);
        if (ui.pick % NSTYLES == STYLE_RES) {   /* RESULTANT: its numbers in place of a style's lines */
            char r[12];
            res_ratio_text(r);
            cv_text(10, 24, &FONT_XS, "K1", C_DIM);
            cv_text(28, 24, &FONT_XS, "RATIO", C_GRAY);
            cv_text(84, 24, &FONT_XS, r, C_WHITE);
            int_text((int32_t)res_units, t);
            text_cat(t, " UNITS");
            cv_text(138, 24, &FONT_XS, t, C_DIM);
            cv_text(10, 36, &FONT_XS, "K2", C_DIM);
            cv_text(28, 36, &FONT_XS, "THIRD", C_GRAY);
            int_text((int32_t)res_gen(2), t);
            cv_text(84, 36, &FONT_XS, res_gen(2) ? t : "NONE", res_gen(2) && !(set.res_form & 1u) ? C_WHITE : C_GRAY);
            cv_text(138, 36, &FONT_XS, "K3", C_DIM);
            cv_text(156, 36, &FONT_XS, RES_U_NAME[res_unit()], C_WHITE);
            cv_text(10, 48, &FONT_XS, "ALGO", C_DIM);
            cv_text(44, 48, &FONT_XS, RES_FORM_NAME[set.res_form & 3u], C_WHITE);
        } else {
            cv_text(10, 24, &FONT_XS, "K1", C_DIM);
            cv_text(28, 24, &FONT_XS, "CHORDS", C_GRAY);
            cv_text(84, 24, &FONT_XS, pfits ? ACC_CHORD_PATS[set.acc_pat].name : "(NO FIT) STYLE'S OWN", pfits ? C_WHITE : C_GRAY);
            cv_text(10, 36, &FONT_XS, "K2", C_DIM);
            cv_text(28, 36, &FONT_XS, "BASS", C_GRAY);
            cv_text(84, 36, &FONT_XS, fits ? ACC_BASSES[set.acc_bass].name : "(NO FIT) STYLE'S OWN", fits ? C_WHITE : C_GRAY);
            int_text((int32_t)set.acc_bass + 1, t);
            cv_text(214, 36, &FONT_XS, t, C_DIM);
            cv_text(10, 48, &FONT_XS, "K3", C_DIM);
            cv_text(28, 48, &FONT_XS, "CHROMA", C_GRAY);
            if (acc_chroma_used(ui.pick)) {
                cv_text(84, 48, &FONT_XS, ACC_CHROMA_NAME[ch + 1u], set.acc_chroma ? C_WHITE : C_GRAY);   /* gray: the style's own */
            } else {                         /* this bass line has no approach notes: dim, with a dash */
                t[0] = 0;
                text_cat(t, ACC_CHROMA_NAME[ch + 1u]);
                text_cat(t, " -");
                cv_text(84, 48, &FONT_XS, t, C_DIM);
            }
            cv_text(132, 48, &FONT_XS, "ALGO", C_DIM);   /* a contour bass (the SHAPE lines): what a step up or down is */
            cv_text(164, 48, &FONT_XS, set.acc_move == ACC_MOVE_WALK ? "BASS" : "SHAPE", C_GRAY);   /* (WALK: any line's) */
            cv_text(203, 48, &FONT_XS, ACC_MOVE_NAME[set.acc_move % 4u], C_WHITE);
        }
        /* K4 chooses among the bass's sound, the chords' sound, and the drums' level; PRESET sets the one marked */
        acc_sound_name(0, name);
        cv_text(10, 60, &FONT_XS, acc_part_now() == 0u ? ">" : " ", C_WHITE);
        cv_text(20, 60, &FONT_XS, "BASS", C_GRAY);
        cv_text(64, 60, &FONT_XS, name, acc_part_now() == 0u ? C_WHITE : C_GRAY);
        cv_text(138, 60, &FONT_XS, "K4", C_DIM);
        cv_text(156, 60, &FONT_XS, "CHOOSES", C_GRAY);
        acc_sound_name(1, name);
        cv_text(10, 72, &FONT_XS, acc_part_now() == 1u ? ">" : " ", C_WHITE);
        cv_text(20, 72, &FONT_XS, "CHORD", C_GRAY);
        cv_text(64, 72, &FONT_XS, name, acc_part_now() == 1u ? C_WHITE : C_GRAY);
        cv_text(138, 72, &FONT_XS, "PRESET", C_DIM);
        cv_text(184, 72, &FONT_XS, "SETS", C_GRAY);
        cv_text(10, 84, &FONT_XS, acc_part_now() == 2u ? ">" : " ", C_WHITE);
        cv_text(20, 84, &FONT_XS, "DRUMS", C_GRAY);
        int_text(set.acc_dlevel, t);
        cv_text(64, 84, &FONT_XS, t, acc_part_now() == 2u ? C_WHITE : C_GRAY);
        if (acc_walks(ui.pick)) {        /* the walking bass: its rhythm, K4's fourth choice (REC is the fill-in still) */
            cv_text(128, 84, &FONT_XS, acc_part_now() == 3u ? ">" : " ", C_WHITE);
            cv_text(138, 84, &FONT_XS, "WALK", C_GRAY);
            cv_text(176, 84, &FONT_XS, WALK_NAME[walk_mode()], acc_part_now() == 3u ? C_WHITE : C_GRAY);
        } else {
            cv_text(138, 84, &FONT_XS, "REC", C_DIM);
            cv_text(164, 84, &FONT_XS, "FILL-IN", C_GRAY);
        }
        cv_text(10, 96, &FONT_XS, "PLAY+", C_DIM);    /* PLAY held: K1 the level, K2 the bass's octave */
        cv_text(48, 96, &FONT_XS, "K1", C_DIM);
        cv_text(66, 96, &FONT_XS, "LEVEL", C_GRAY);
        int_text(set.acc_level, t);
        cv_text(106, 96, &FONT_XS, t, C_WHITE);
        cv_text(138, 96, &FONT_XS, "K2", C_DIM);
        cv_text(156, 96, &FONT_XS, "BASS", C_GRAY);
        cv_text(190, 96, &FONT_XS, BOCT_NAME[set.acc_boct % ACC_NBOCT], C_WHITE);
        cv_text(10, 108, &FONT_XS, "PLAY+", C_DIM);   /* .. K3 the polyrhythm, K4 what it is over */
        cv_text(48, 108, &FONT_XS, "K3", C_DIM);
        cv_text(66, 108, &FONT_XS, set.acc_pfeel == PF_SNAPPED ? "SNAP" : "POLY", C_GRAY);   /* (PLAY held, PRESET) */
        cv_text(106, 108, &FONT_XS, POLY_NAME[set.acc_ratio % NPOLY], set.acc_ratio == POLY_ONE ? C_GRAY : C_WHITE);
        cv_text(138, 108, &FONT_XS, "K4", C_DIM);
        cv_text(156, 108, &FONT_XS, PT_NAME[set.acc_ptgt % PT_N], set.acc_ratio == POLY_ONE ? C_GRAY : C_WHITE);
        cv_text(10, 120, &FONT_XS, "PLAY+", C_DIM);   /* .. SELECT the bar's length in beats, ALGO what has it */
        cv_text(48, 120, &FONT_XS, "SEL", C_DIM);
        cv_text(72, 120, &FONT_XS, "BAR", C_GRAY);
        if (set.acc_meter >= METER_ODD_LO) {
            int_text((int32_t)meter8_of(set.acc_meter), t);
            text_cat(t, "/8");
        } else if (set.acc_meter)
            int_text(set.acc_meter, t);
        else
            memcpy(t, "OWN", 4);
        cv_text(106, 120, &FONT_XS, t, set.acc_meter ? C_WHITE : C_GRAY);
        cv_text(138, 120, &FONT_XS, "ALGO", C_DIM);
        cv_text(170, 120, &FONT_XS, MT_NAME[set.acc_mtgt % PT_N], set.acc_meter ? C_WHITE : C_GRAY);
    } else if (PG_LIST(ui.page)) {       /* a list: the home screen's places, the sound design's pages, or the sounds */
        uint32_t menu = ui.page == PG_MENU, des = ui.page == PG_DESIGN;
        uint32_t n = menu ? (uint32_t)MENU_N : des ? 4u : sound_count();
        uint32_t at = menu ? ui.menu : des ? ui.design : sound_index(set.sound);
        uint32_t rows = 6, top = at < 3u || n <= rows ? 0u : at - 2u, r;
        if (n > rows && top > n - rows)
            top = n - rows;
        for (r = 0; r < rows && top + r < n; r++) {
            uint32_t k = top + r, dim = menu && !MENU[k].there;
            int32_t y = 3 + (int32_t)r * 19;
            char name[11], num[12];
            const char *by = num;
            if (menu)
                by = MENU[k].by;
            else if (des)
                by = DESIGN[k].by;
            else {                           /* a sound: its name, and its place of the 128 */
                uint32_t pl = sound_at(k);
                sound_name(pl, name);
                int_text((int32_t)pl + 1, num);
                if (slot[pl].state == SLOT_KEPT)
                    text_cat(num, " kept");
            }
            if (k == at)
                cv_rect(4, y - 2, 232, 19, dim ? C_DIM : C_WHITE);
            cv_text(10, y, &FONT_B, menu ? MENU[k].name : des ? DESIGN[k].name : name, k == at ? C_BLACK : dim ? C_DIM : C_WHITE);
            cv_text(232 - text_w(&FONT_XS, by), y + 3, &FONT_XS, by, k == at ? C_BLACK : dim ? C_DIM : C_GRAY);
        }
        if (des)
            cv_text(10, 103, &FONT_XS, "shaping the loaded sound: PRESET starts afresh", C_GRAY);
        cv_text(10, 117, &FONT_XS, menu || des ? "SELECT turn   SEL open   HOME back" : "SELECT or PRESET turn   HOME back", C_GRAY);
    } else if (ui.page == PG_SEQ) {
        /* the sequencer: the pattern in a bar across the top; its sixteen steps in two rows, each with the note it
         * plays in the harmony now (a dash: a rest), the steps past its length left out, the step under the cursor
         * framed, the one playing filled; then the knobs */
        uint32_t pat = set.sq.pat % SQ_NPAT, len = sq_len(), j, run = acc_want && set.sq.mode != SQ_OFF;
        char num[8];
        cv_rect(4, 1, 232, 20, C_WHITE);
        t[0] = 0;
        text_cat(t, "PATTERN ");
        int_text((int32_t)pat + 1, num);
        text_cat(t, num);
        cv_text(10, 3, &FONT_B, t, C_BLACK);
        {
            const char *v = ui.sq_rec ? "REC: PLAY THE STEPS" : set.sq.mode == SQ_OFF ? "PLAY: BACKING ONLY"
                            : set.sq.mode == SQ_WITH ? "PLAY: WITH BACKING" : "PLAY: PATTERN ALONE";
            cv_text(230 - text_w(&FONT_XS, v), 6, &FONT_XS, v, C_BLACK);
        }
        for (j = 0; j < SQ_NSTEP; j++) {
            int32_t x = 6 + (int32_t)(j % 8u) * 29, y = 25 + (int32_t)(j / 8u) * 21, m;
            uint32_t v = set.sq.note[pat][j], on = run && !ui.sq_rec && j == sq_at, cur = j == ui.sq_cur;
            uint16_t ink = on ? C_BLACK : C_WHITE;
            if (j >= len) {                  /* past the pattern's end */
                cv_rect(x + 12, y + 9, 3, 1, C_DIM);
                continue;
            }
            if (on) {
                cv_rect(x, y, 27, 19, C_WHITE);
            } else {                         /* a frame: the cursor's white and double */
                uint16_t c = cur ? C_WHITE : C_DIM;
                cv_rect(x, y, 27, cur ? 2 : 1, c);
                cv_rect(x, y + (cur ? 17 : 18), 27, cur ? 2 : 1, c);
                cv_rect(x, y, cur ? 2 : 1, 19, c);
                cv_rect(x + (cur ? 25 : 26), y, cur ? 2 : 1, 19, c);
            }
            m = v ? map_note((int32_t)v - 1) : -1;
            if (m >= 0)
                note_draw(x + (27 - note_w(0, (uint32_t)m % 12u)) / 2, y + 2, 0, (uint32_t)m % 12u, ink);
            else
                cv_rect(x + 10, y + 9, 7, 1, v ? ink : C_GRAY);   /* a rest (or a note the mapping silences) */
        }
        cv_text(10, 70, &FONT_XS, "K1", C_DIM);
        cv_text(30, 70, &FONT_XS, "PATTERN", C_GRAY);
        cv_text(90, 70, &FONT_XS, num, C_WHITE);
        cv_text(124, 70, &FONT_XS, "K2", C_DIM);
        cv_text(144, 70, &FONT_XS, "LENGTH", C_GRAY);
        int_text((int32_t)len, num);
        cv_text(200, 70, &FONT_XS, num, C_WHITE);
        cv_text(10, 84, &FONT_XS, "K3", C_DIM);
        cv_text(30, 84, &FONT_XS, "STEP", C_GRAY);
        cv_text(90, 84, &FONT_XS, ARP_RATE_NAME[set.sq.rate & 3u], C_WHITE);
        cv_text(124, 84, &FONT_XS, "K4", C_DIM);
        cv_text(144, 84, &FONT_XS, "GATE", C_GRAY);
        int_text(set.sq.gate, num);
        cv_text(200, 84, &FONT_XS, num, C_WHITE);
        cv_text(10, 98, &FONT_XS, "ALGO", C_DIM);
        cv_text(44, 98, &FONT_XS, "PLAY RUNS", C_GRAY);
        cv_text(124, 98, &FONT_XS, SQ_MODE_NAME[set.sq.mode % SQ_NMODE], C_WHITE);
        cv_text(10, 114, &FONT_XS, ui.sq_rec ? "a key: its note   SEL: a rest   REC: done"
                : "REC: enter steps (hold: clear)   SELECT: step", C_GRAY);
    } else if (ui.page == PG_DPAT) {
        /* a pattern: its number in a bar across the top, and whether PLAY uses the part of it under the cursor; six
         * of the rows at a time round that one (the drums, BASS, CHORDS, CHAIN), a mark a step (a hit grey and low,
         * an accent white and tall, a dot where there is none, larger on the beats; steps past the length left
         * out; the bass's steps by their notes' marks; the chain's places by their patterns' numbers), a line over
         * the step playing; then the knobs */
        const uint32_t pt = set.dp.pat % DP_NPAT, len = dp_len(pt), spb = set.dp.grid[pt] ? 3u : 4u;
        const uint32_t row = ui.dprow % DP_ROWS, cl = dp_chain_len();
        const uint32_t top = row < 3u ? 0u : row + 3u > DP_ROWS ? DP_ROWS - 6u : row - 3u;
        const uint32_t used = row == DP_CHAIN ? set.dq.chain_on : row == DP_BASS ? set.dq.use_bass
                              : row == DP_CHORD ? set.dq.use_chord : set.dp.use == pt + 1u;
        const int32_t at = dp_at();
        uint32_t j, r;
        char num[8];
        cv_rect(4, 1, 232, 20, C_WHITE);
        t[0] = 0;
        text_cat(t, "PATTERN ");
        int_text((int32_t)pt + 1, num);
        text_cat(t, num);
        cv_text(10, 3, &FONT_B, t, C_BLACK);
        {
            const char *v = row == DP_CHAIN ? (used ? "PLAY: THE CHAIN" : "PLAY: ONE PATTERN")
                            : row == DP_BASS ? (used ? "PLAY: THIS BASS" : "PLAY: BASS AS CHOSEN")
                            : row == DP_CHORD ? (used ? "PLAY: THESE CHORDS" : "PLAY: CHORDS AS CHOSEN")
                            : used ? "PLAY: THESE DRUMS" : "PLAY: STYLE'S DRUMS";
            cv_text(230 - text_w(&FONT_XS, v), 6, &FONT_XS, v, C_BLACK);
        }
        for (r = 0; r < 6u; r++) {
            const uint32_t d = top + r, n = d == DP_CHAIN ? DP_NSTEP : len;
            const int32_t y = 26 + (int32_t)r * 11;
            cv_text(4, y, &FONT_XS, dp_row_name(d), d == row ? C_WHITE : C_GRAY);
            if (d == row)
                cv_rect(0, y + 1, 2, 9, C_WHITE);
            for (j = 0; j < n; j++) {
                const int32_t x = 62 + (int32_t)j * 11;
                const uint32_t v = d == DP_CHAIN && j >= cl ? 0u : dp_get(pt, d, j);
                if (v && (d == DP_BASS || d == DP_CHAIN)) {
                    char m[2] = {d == DP_BASS ? DPB_MARK[v] : (char)('0' + v), 0};
                    cv_text(x + 1, y, &FONT_XS, m, C_WHITE);
                } else if (v) {
                    cv_rect(x, y + (v > 1u ? 0 : 4), 9, v > 1u ? 9 : 5, v > 1u ? C_WHITE : C_GRAY);
                } else if (d != DP_CHAIN && j % spb == 0u) {
                    cv_rect(x + 3, y + 6, 3, 2, d == row ? C_GRAY : C_DIM);
                } else {
                    cv_rect(x + 4, y + 7, 1, 1, d == row ? C_GRAY : C_DIM);
                }
            }
        }
        if (at >= 0)
            cv_rect(62 + at * 11, 22, 9, 2, C_WHITE);
        cv_text(4, 93, &FONT_XS, "K1", C_DIM);
        cv_text(22, 93, &FONT_XS, "PATTERN", C_GRAY);
        cv_text(76, 93, &FONT_XS, num, C_WHITE);
        cv_text(96, 93, &FONT_XS, "K2", C_DIM);
        cv_text(114, 93, &FONT_XS, "LENGTH", C_GRAY);
        int_text((int32_t)len, num);
        cv_text(160, 93, &FONT_XS, num, C_WHITE);
        cv_text(180, 93, &FONT_XS, "K3", C_DIM);
        cv_text(198, 93, &FONT_XS, set.dp.grid[pt] ? "TRIP" : "16THS", C_WHITE);
        cv_text(4, 104, &FONT_XS, "SELECT", C_DIM);
        cv_text(50, 104, &FONT_XS, "ROW", C_GRAY);
        cv_text(96, 104, &FONT_XS, "ALGO", C_DIM);
        cv_text(130, 104, &FONT_XS, row == DP_CHAIN ? "CHAIN" : "PLAY USES IT", C_GRAY);
        cv_text(214, 104, &FONT_XS, used ? "ON" : "OFF", C_WHITE);
        if (row == DP_BASS) {
            cv_text(4, 115, &FONT_XS, "K4", C_DIM);
            cv_text(22, 115, &FONT_XS, "NOTE", C_GRAY);
            cv_text(56, 115, &FONT_XS, DPB_NAME[ui.dpdeg ? ui.dpdeg : 1u], C_WHITE);
            cv_text(136, 115, &FONT_XS, "keys: steps", C_GRAY);
        } else {
            cv_text(4, 115, &FONT_XS, row == DP_CHAIN ? "keys 01-16: this pattern there   SEL: clear"
                                                      : "keys 01-16: steps   SEL: clear row", C_GRAY);
        }
    } else if (ui.page == PG_DRUMS) {    /* a drum: SELECT or a white key chooses it; K1 to K4 over its four values */
        static const char *const KN[4] = {"K1", "K2", "K3", "K4"}, *const PN[4] = {"TUNE HZ", "DECAY MS", "TONE", "SNAP"};
        const dr_par_t *d = &set.drum[ui.drum % DR_N];
        uint32_t j;
        char num[8];
        cv_rect(4, 1, 232, 20, C_WHITE);
        cv_text(10, 3, &FONT_B, dr_name(ui.drum), C_BLACK);
        t[0] = 0;
        text_cat(t, "SELECT ");
        int_text((int32_t)ui.drum + 1, num);
        text_cat(t, num);
        text_cat(t, "/");
        int_text((int32_t)DR_N, num);
        text_cat(t, num);
        cv_text(152, 6, &FONT_XS, t, C_BLACK);
        for (j = 0; j < 4u; j++) {
            int32_t x = 8 + (int32_t)j * 58, w = 50, v = j == 0u ? d->tune : j == 1u ? d->decay : j == 2u ? d->tone : d->snap, at;
            /* the tune and the decay go by ratio: their bars are by octaves, eight of them or so */
            if (j < 2u) {
                int32_t lo = j ? (int32_t)DRUM_DECAY_LO : (int32_t)DRUM_TUNE_LO, o = 0, q = v;
                for (; q >= 2 * lo; q /= 2)
                    o++;
                at = clamp((o * 8 + (q - lo) * 8 / lo) * w / 72, 0, w);
            } else {
                at = v * w / 127;
            }
            cv_text(x, 26, &FONT_XS, KN[j], C_DIM);
            cv_text(x, 38, &FONT_XS, PN[j], C_GRAY);
            int_text(v, num);
            cv_text(x, 52, &FONT_B, num, C_WHITE);
            cv_rect(x, 76, w, 3, C_DIM);
            cv_rect(x, 74, at + 2, 7, C_WHITE);
        }
        cv_text(10, 89, &FONT_XS, "ALGO", C_DIM);
        cv_text(44, 89, &FONT_XS, "LEVEL", C_GRAY);
        int_text(d->level, num);
        cv_text(84, 89, &FONT_XS, num, C_WHITE);
        cv_text(124, 89, &FONT_XS, "PRESET", C_DIM);
        cv_text(170, 89, &FONT_XS, "AS MADE", C_GRAY);
        cv_text(10, 103, &FONT_XS, "the white keys play the drums, from the left", C_GRAY);
        cv_text(10, 117, &FONT_XS, ui.drum_arm ? "SEL: this drum as made again" : "kept with the settings   HOME back", C_GRAY);
    } else if (ui.page == PG_CHANT) {
        /* the chant in a bar across the top; under it the melody as the scale of the moment has it, a line a note, as
         * high as it sounds, the one playing white, the final's height a thin line; then the knobs */
        const char *tn = CHANT[set.ch.tune % CHANT_N].tune;
        const int32_t fin = ch_note(0);
        const uint32_t at = acc_want && ch_now == set.ch.tune ? ch_at : 0xFFu;
        int32_t len = 0, i, j, y0;
        char num[12];
        while (tn[len])
            len++;
        cv_rect(4, 1, 232, 20, C_WHITE);
        cv_text(10, 3, &FONT_B, CHANT[set.ch.tune % CHANT_N].name, C_BLACK);
        t[0] = 0;                        /* its mode is the chant's own, whatever the scale and wherever K1 has the final */
        text_cat(t, "MODE ");
        int_text(CHANT[set.ch.tune % CHANT_N].mode, num);
        text_cat(t, num);
        cv_text(152, 6, &FONT_XS, t, C_BLACK);
        int_text((int32_t)set.ch.tune + 1, t);
        text_cat(t, "/");
        int_text((int32_t)CHANT_N, num);
        text_cat(t, num);
        cv_text(202, 6, &FONT_XS, t, C_BLACK);
        y0 = 54;
        cv_rect(6, y0 + 1, 228, 1, C_DIM);
        for (i = 0; i < len; i = j) {
            const int32_t v = ch_note(tn[i] - 'h');
            const int32_t x = 6 + i * 228 / len;
            for (j = i + 1; j < len && tn[j] == '-'; j++)
                ;
            if (tn[i] == '.' || v < 0)
                continue;
            cv_rect(x, y0 - (v - fin) * 2, clamp(6 + j * 228 / len - x - 1, 1, 228), 3,
                    at >= (uint32_t)i && at < (uint32_t)j ? C_WHITE : LOGO_CYAN);
        }
        cv_text(10, 70, &FONT_XS, "K1", C_DIM);
        cv_text(30, 70, &FONT_XS, "FINAL", C_GRAY);
        ch_start_text(num);
        if (!ch_rootless() || ch_on_chord())
            cv_text(134, 70, &FONT_XS, num, C_WHITE);
        if (fin >= 0)
            note_draw(82, 68, 0, (uint32_t)fin % 12u, C_WHITE);
        cv_text(10, 84, &FONT_XS, "K2", C_DIM);
        cv_text(30, 84, &FONT_XS, "OCTAVE", C_GRAY);
        signed_text(set.ch.oct, num);
        cv_text(82, 84, &FONT_XS, num, C_WHITE);
        cv_text(134, 84, &FONT_XS, "K3", C_DIM);
        cv_text(154, 84, &FONT_XS, "NOTE", C_GRAY);
        cv_text(210, 84, &FONT_XS, ARP_RATE_NAME[ch_rate()], C_WHITE);
        cv_text(10, 98, &FONT_XS, "K4", C_DIM);
        cv_text(30, 98, &FONT_XS, "GATE", C_GRAY);
        int_text((int32_t)ch_gate(), num);
        cv_text(82, 98, &FONT_XS, num, C_WHITE);
        cv_text(134, 98, &FONT_XS, "SEL", C_DIM);
        cv_text(158, 98, &FONT_XS, CHF_NAME[set.ch.follow],
                (set.ch.follow == CHF_SCALE && ch_rootless()) || (set.ch.follow == CHF_CHORD && !ch_on_chord()) ? C_DIM : C_WHITE);
        cv_text(10, 114, &FONT_XS, "ALGO", C_DIM);
        cv_text(44, 114, &FONT_XS, "PLAY RUNS THE CHANT", C_GRAY);
        cv_text(160, 114, &FONT_XS, SQ_MODE_NAME[set.ch.mode % SQ_NMODE], C_WHITE);
    } else if (ui.page == PG_CREDITS) {  /* who made what (issue #58): the engine and the sounds first */
        static const char *const LINE[][2] = {
            {"FM ENGINE", "Kerem Kilic (saadet)"}, {"ALL 16 SOUNDS", "Kerem Kilic (saadet)"},
            {"DX7 SYNTHESIS", "MSFA: Google, Dexed"}, {"INSTRUMENT", "RemoteFM1, Quixotic7"},
            {"PLATFORM", "fm1-base, Charles Vestal"}, {"DEVICE", "felucca-bsp, L. Kuroshita"},
            {"WIRELESS", "Optimist, Henri David"}, {"MORE BEATS", "Groove MIDI, Google"},
            {"CHANTS", "GregoBase"}, {"ENSEMBLE, KEYS", "Nathan Turczan"}};
        uint32_t i;
        for (i = 0; i < sizeof LINE / sizeof LINE[0]; i++) {
            cv_text(10, 1 + (int32_t)i * 11, &FONT_XS, LINE[i][0], i < 2u ? C_WHITE : C_GRAY);
            cv_text(100, 1 + (int32_t)i * 11, &FONT_XS, LINE[i][1], C_WHITE);
        }
        cv_text(10, 117, &FONT_XS, "full list: the manual, chapter 17   HOME back", C_GRAY);
    } else if (ui.page == PG_SCOPE) {
        scope_body();
    } else if (ui.page == PG_BANK) {     /* a bank from a computer: which of the four banks of places takes it */
        static const char *const RANGE[4] = {"1-32", "33-64", "65-96", "97-128"};
        uint32_t b, i, any = 0;
        char name[11], t[40] = "";
        for (i = 5; i < 5u + BANK_N * SA_VMEM_LEN; i++)
            any |= sx_buf[i];
        cv_text(10, 3, &FONT_B, "DX7 BANK RECEIVED", C_WHITE);
        if (any) {
            for (i = 0; i < 10u; i++)
                name[i] = sx_buf[5u + 118u + i] >= 32u && sx_buf[5u + 118u + i] < 127u ? (char)sx_buf[5u + 118u + i] : ' ';
            name[10] = 0;
            text_cat(t, "32 voices, the first: ");
            text_cat(t, name);
        } else {
            text_cat(t, "an empty bank: its places are emptied");
        }
        cv_text(10, 24, &FONT_XS, t, C_GRAY);
        cv_text(10, 40, &FONT_XS, "KEEP IN", C_DIM);
        for (b = 0; b < 4u; b++) {
            static const char *const LETTER[4] = {"A", "B", "C", "D"};
            int32_t x = 8 + (int32_t)b * 57;
            uint32_t held = 0, built = 0;    /* places with a sound kept there; with a built-in sound showing */
            char n[12] = "";
            for (i = 0; i < BANK_N; i++) {
                held += slot[b * BANK_N + i].state != SLOT_MADE;
                built += slot[b * BANK_N + i].state == SLOT_MADE && b * BANK_N + i < NROM;
            }
            if (b == bank_to)
                cv_rect(x - 2, 52, 53, 46, C_WHITE);
            cv_text(x + 4, 54, &FONT_B, LETTER[b], b == bank_to ? C_BLACK : C_WHITE);
            cv_text(x + 4, 74, &FONT_XS, RANGE[b], b == bank_to ? C_BLACK : C_GRAY);
            int_text((int32_t)(held ? held : built), n);
            text_cat(n, held ? " kept" : " built");
            cv_text(x + 4, 85, &FONT_XS, held || built ? n : "free", b == bank_to ? C_BLACK : C_DIM);
        }
        cv_text(10, 103, &FONT_XS, "what a bank's places kept is replaced", C_GRAY);
        cv_text(10, 117, &FONT_XS, "any knob: the bank   SEL keep   HOME drop", C_GRAY);
    } else if (ui.page == PG_SETUP) {    /* the settings without a page of their own: SELECT the row, K1 its value */
        uint32_t r;
        char v[16];
        /* the list the row chosen is in: ten rows at most, so each list is whole; the firmware's line is under ADVANCED's */
        const uint32_t first = ST_FIRST(ui.setrow), count = ST_COUNT(ui.setrow);
        for (r = first; r < first + count; r++) {
            int32_t y = 2 + (int32_t)(r - first) * 11;
            if (r == ui.setrow)
                cv_rect(4, y + 2, 232, 11, C_WHITE);
            cv_text(10, y, &FONT_XS, ST_NAME[r], r == ui.setrow ? C_BLACK : C_GRAY);
            setup_text(r, v);
            cv_text(150, y, &FONT_XS, r == ST_ADVANCED || r == ST_CREDITS ? ">" : v, r == ui.setrow ? C_BLACK : C_WHITE);
        }
        if (count < 10u && ui.setrow == ST_PHONES) {   /* HEADPHONES: how it stands, in the firmware's place */
#if FM1B_BT_AUDIO
            cv_text(10, 103, &FONT_XS, phn_up ? phn_state_text() : "OFF", C_WHITE);
#else
            cv_text(10, 103, &FONT_XS, "NOT IN THIS BUILD", C_DIM);
#endif
        } else if (count < 10u) {
            cv_text(10, 103, &FONT_XS, "FIRMWARE", C_DIM);
            cv_text(150, 103, &FONT_XS, APP_VERSION, C_DIM);
        }
        cv_text(10, 117, &FONT_XS, ui.setrow == ST_FACTORY ? (ui.fact_arm ? "SEL: as made again   K1 back to NO"
                                                                           : "K1 to choose, then SEL   HOME back")
                : ui.setrow == ST_ADVANCED ? "SEL opens ADVANCED   HOME back"
                : ui.setrow == ST_CREDITS ? "SEL: who made what   HOME back"
                : ui.setrow == ST_PHONES ? "K1 choose   SEL do it   HOME back"
                : ui.setrow != ST_RESET ? "SELECT turn   K1 change   HOME back"
                : ui.reset_arm ? "SEL resets everything   K1 back to NO" : "K1 to YES, then SEL   HOME back", C_GRAY);
    } else if (ui.page == PG_ENV || ui.page == PG_LFO || ui.page == PG_FILTER) {
        /* a page of the voice with a picture: the shape across the top, drawn from the values; under it K1 to K4
         * in four colours, each the colour of its part of the picture; the knob being turned is drawn heavier */
        static const char *const KN[4] = {"K1", "K2", "K3", "K4"};
        uint32_t j, hot = plat_ms() < ui.msg_until ? ui.hot : 0u;
        char name[11];
        sound_name(set.sound, name);
        cv_text(10, 2, &FONT_XS, name, C_GRAY);
        cv_text(190, 2, &FONT_XS, set.mono ? "MONO" : "POLY 8", C_GRAY);
        cv_rect(GR_X, GR_Y + GR_H + 1, GR_COL * 4, 1, C_DIM);
        if (ui.page == PG_ENV)
            env_graph(hot);
        else if (ui.page == PG_LFO)
            lfo_graph(hot);
        else if (ui.frow < 2u)
            flt_graph(hot);
        else
            fx_graph(ui.frow, hot);
        for (j = 0; j < 4u; j++) {
            const par_t *p = par_at(j);
            int32_t x = GR_X + (int32_t)j * GR_COL, v;
            if (p->kind == PK_NONE)
                continue;
            v = par_get(p) - p->bias;
            if (hot == j + 1u)
                cv_rect(x, 68, GR_COL - 4, 2, KNOB_C[j]);
            cv_text(x, 72, &FONT_XS, KN[j], KNOB_C[j]);
            cv_text(x, 83, &FONT_XS, p->name, hot == j + 1u ? C_WHITE : C_GRAY);
            par_text(p, t);
            /* (a value at 0 where 0 is the sound as made is grey: nothing is changed there) */
            cv_text(x, 95, &FONT_B, t, p->lo - p->bias < 0 && !v ? C_GRAY : C_WHITE);
        }
        cv_text(10, 118, &FONT_XS, ui.page == PG_ENV ? "0: as made (the thin line)   HOME back"
                : ui.page == PG_LFO ? (ui.lrow ? "SELECT: its speed and depth   HOME back"
                                               : "SELECT: its wave   hold LFO: a vibrato to play")
                : ui.frow == 0u ? "SELECT: key, envelope, effects   HOME back"
                : ui.frow == 1u ? "SELECT: chorus, delay, reverb   HOME back"
                : ui.frow == FX_ROWS - 1u ? "what else the effects are sent" : "K4: on or off   SELECT: the others", C_GRAY);
    } else if (PG_VOICE(ui.page)) {      /* EDIT: K1 to K4 over their four values */
        uint32_t j;
        char name[11];
        sound_name(set.sound, name);
        cv_text(10, 2, &FONT_XS, name, C_GRAY);
        {                                    /* (at the right edge, clear of the section's line) */
            const char *v = set.mono ? "MONO" : "POLY 12";
            cv_text(232 - text_w(&FONT_XS, v), 2, &FONT_XS, v, C_GRAY);
        }
        if (ui.page == PG_EDIT) {            /* the section, as the black key that chose it is labelled */
            static const char *const SECT[SC_N] = {"OP1", "OP2", "OP3", "OP4", "OP5", "OP6", "PIT", "GLO"};
            int32_t x = cv_text(84, 2, &FONT_XS, SECT[ui.sect], C_WHITE);
            {                                /* the row of the section's, "2/6" */
                char r[8] = "", n[4];
                int_text((int32_t)(ui.row % edit_rows()) + 1, r);
                text_cat(r, "/");
                int_text((int32_t)edit_rows(), n);
                text_cat(r, n);
                if (ui.sect < SC_PIT)
                    x = cv_text(x + 6, 2, &FONT_XS, sa_synth_carriers(snd_alg) >> (5u - ui.sect) & 1u ? "carrier" : "modulator", C_GRAY);
                cv_text(x + 5, 2, &FONT_XS, r, C_DIM);
            }
        }
        for (j = 0; j < 4u; j++) {
            static const char *const KN[4] = {"K1", "K2", "K3", "K4"};
            const par_t *p = par_at(j);
            int32_t x = 8 + (int32_t)j * 58, w = 50, zero, at;
            cv_text(x, 20, &FONT_XS, KN[j], C_DIM);
            if (p->kind == PK_NONE)
                continue;
            zero = p->lo - p->bias < 0 ? (0 - (p->lo - p->bias)) * w / (p->hi - p->lo) : 0;
            at = (par_get(p) - p->lo) * w / (p->hi - p->lo);
            cv_text(x, 34, &FONT_XS, p->name, C_GRAY);
            par_text(p, t);
            cv_text(x, 50, &FONT_B, t, C_WHITE);
            cv_rect(x, 74, w, 3, C_DIM);         /* the value along its range, from 0 where the range has one */
            if (at >= zero)
                cv_rect(x + zero, 72, at - zero + 2, 7, C_WHITE);
            else
                cv_rect(x + at, 72, zero - at + 2, 7, C_WHITE);
        }
        {                                    /* what the row is, then how to move */
            const char *rn = ui.sect == SC_GLO ? GLO_ROW_NAME[ui.row % GLO_ROWS]
                : ui.sect == SC_PIT ? PIT_ROW_NAME[ui.row % PIT_ROWS] : OP_ROW_NAME[ui.row % OP_ROWS];
            cv_text(10, 84, &FONT_XS, rn, C_GRAY);
        }
        cv_text(10, 100, &FONT_XS, "black keys choose   SELECT: more rows", C_GRAY);
        cv_text(10, 118, &FONT_XS, "PRESET starts afresh   HOME back", C_GRAY);
    } else if (ui.page == PG_ROOMS) {    /* the ensembles the bridge can follow: SELECT moves, SEL follows, HOME leaves */
        if (rl_seq == ui.pick_seq) {
            uint32_t late = plat_ms() - ui.pick_at >= 2000u;
            cv_text(10, 20, &FONT_B, late ? "NOT CONNECTED YET" : "ASKING...", C_WHITE);
            if (late) {
                cv_text(10, 48, &FONT_XS, "On a computer, open this in Chrome:", C_GRAY);
                cv_text(10, 64, &FONT_XS, "nathanturczan.com/fm1-ensemble/bridge", C_WHITE);
                cv_text(10, 80, &FONT_XS, "and press Follow. The list comes by itself.", C_GRAY);
            }
        } else if (!rl_n) {
            cv_text(10, 40, &FONT_B, "NO ENSEMBLES", C_WHITE);
        } else {
            uint32_t rows = 6, top = ui.pick < 3u || rl_n <= rows ? 0u : ui.pick - 2u, r;
            if (rl_n > rows && top > rl_n - rows)
                top = rl_n - rows;
            for (r = 0; r < rows && top + r < rl_n; r++) {
                uint32_t k = top + r, j;
                int32_t y = 4 + (int32_t)r * 20;
                char name[HS_NAME_MAX + 1u];
                for (j = 0; j <= HS_NAME_MAX; j++)
                    name[j] = rl_name[k][j];
                if (k == ui.pick)
                    cv_rect(4, y - 2, 232, 20, C_WHITE);
                name_draw(10, y, 1, name, NM_WORD, k == ui.pick ? C_BLACK : C_WHITE);
                if (k == rl_cur)
                    cv_text(206, y + 2, &FONT_XS, "NOW", k == ui.pick ? C_BLACK : C_GRAY);
            }
        }
        cv_text(10, 118, &FONT_XS, "SELECT turn   SEL join   HOME back", C_GRAY);
    } else {
    {                                    /* the scale: its polygon in its colour, the root and class inside */
        static const char *const CLS[8][2] = {{"diatonic", 0}, {"acoustic", 0}, {"harmonic", "minor"},
            {"harmonic", "major"}, {"octatonic", 0}, {"hex", 0}, {"whole", "tone"}, {"custom", 0}};
        uint32_t root = hs_sroot % 12u;
        int c = scale_class_index(hs_scale, root), sh = c < 0 ? 7 : c;
        int32_t bx = 6, by = 2, bw = 76, bh = 72, cx = bx + bw / 2, two = CLS[sh][1] != 0;
        int32_t ty = by + (sh == 5 ? 26 : two ? 10 : 16), w, named_scale = 0;
        shape_fill((uint32_t)sh, bx, by, bw, bh, scale_color());
        if (c >= 4) {                    /* a mode of limited transposition has no root: its first two pitch classes */
            uint32_t pc, n = 0;
            char d[4];
            t[0] = 0;
            text_cat(t, "[");
            for (pc = 0; pc < 12u && n < 2u; pc++)
                if (hs_scale >> pc & 1u) {
                    int_text((int32_t)pc, d);
                    text_cat(t, d);
                    text_cat(t, n++ ? "]" : ",");
                }
            cv_text(cx - text_w(&FONT_B, t) / 2, ty, &FONT_B, t, ink_on(scale_color()));
        } else if (c >= 0) {
            w = note_w(1, root);
            note_draw(cx - w / 2, ty, 1, root, ink_on(scale_color()));
        }
        if (hs_sname[0] && (hs_bent || c < 0)) {   /* a scale of the host's own: its name for it, in two lines at
                                                    * a bracket ("diatonic", "(A flat, quarter flat)") */
            char l1[HS_NAME_MAX + 1u], l2[HS_NAME_MAX + 1u];
            uint32_t k, n1 = 0, n2 = 0, cut = 0;
            for (k = 0; k < HS_NAME_MAX && hs_sname[k]; k++) {
                if (!cut && hs_sname[k] == ' ' && hs_sname[k + 1u] == '(')
                    cut = 1;
                else if (cut)
                    l2[n2++] = hs_sname[k];
                else
                    l1[n1++] = hs_sname[k];
            }
            l1[n1] = l2[n2] = 0;
            if (c < 0)
                ty -= 10;
            if (name_w(l1) <= bw - 8 && name_w(l2) <= bw - 8) {
                name_draw(cx - name_w(l1) / 2, ty + 20, 0, l1, NM_WORD, ink_on(scale_color()));
                name_draw(cx - name_w(l2) / 2, ty + 33, 0, l2, NM_WORD, ink_on(scale_color()));
                named_scale = 1;
            }
        }
        if (!named_scale) {
            cv_text(cx - text_w(&FONT_XS, CLS[sh][0]) / 2, ty + 20, &FONT_XS, CLS[sh][0], ink_on(scale_color()));
            if (two)
                cv_text(cx - text_w(&FONT_XS, CLS[sh][1]) / 2, ty + 31, &FONT_XS, CLS[sh][1], ink_on(scale_color()));
            else if (hs_bent)                /* keys bent and no name sent for it: say so */
                cv_text(cx - text_w(&FONT_XS, "bent") / 2, ty + 31, &FONT_XS, "bent", ink_on(scale_color()));
        }
    }
    cv_text(94, 4, &FONT_XS, "CHORD", C_GRAY);   /* large: its name, the notes small under it */
    chord_name_text(t);
    if (!hs_chord) {
        cv_text(94, 18, &FONT_B, "-", C_GRAY);
    } else {
        uint32_t named = t[0] != 0;      /* the host's name large, the notes small under it; no name: the notes large */
        int32_t x = 94;
        if (named)                       /* (the host's name in ASCII, its flats and sharps drawn as the signs) */
            name_draw(94, 18, 1, t, NM_CHORD, PC_COLOR[hs_croot % 12u]);
        for (i = 0; i < 12u; i++) {      /* each note in its own colour, from the root */
            uint32_t pc = (hs_croot + i) % 12u;
            if (hs_chord >> pc & 1u)
                x = note_draw(x, named ? 44 : 18, !named, pc, PC_COLOR[pc]) + (named ? 4 : 6);
        }
    }
    {                                    /* the tempo; beside its label a polyrhythm and a bar of another length when
                                          * there is one, and under it, in words, when one is not over everything */
        char pl[56];
        int32_t x = cv_text(10, 84, &FONT_XS, "BPM", C_GRAY);
        tempo_note(pl, 1);
        cv_text(x + 5, 84, &FONT_XS, pl, LOGO_CYAN);
        if (tempo_narrowed()) {
            tempo_note(pl, 0);
            cv_text(10, 117, &FONT_XS, pl, LOGO_CYAN);
        }
    }
    bpm_text(t);
    cv_text(10, 98, &FONT_B, t, C_WHITE);
    cv_text(90, 84, &FONT_XS, "SOUND", C_GRAY);
    {
        char name[11];
        sound_name(set.sound, name);
        cv_text(90, 98, &FONT_B, name, C_WHITE);
    }
    t[0] = set.octave < 0 ? '-' : '+';
    t[1] = (char)('0' + (set.octave < 0 ? -set.octave : set.octave));
    t[2] = 0;
    cv_text(196, 84, &FONT_XS, "OCT", C_GRAY);
    cv_text(196, 98, &FONT_B, t, C_WHITE);
    if (set.transpose) {                 /* the transpose, when there is one, beside the octave */
        transpose_text(t);
        cv_text(219, 84, &FONT_XS, t, C_WHITE);
    }
    }
    cv_blit(0, 36);
    /* Tonalign's keyboard (its MappingVisualizer): one octave, C to B. A key of the scale or chord is in the
     * scale's colour, any other is white, and each key is labelled with the note it sounds. A grey arrow above marks
     * a key being played, a coloured arrow below the key that sounds for it; an x above, a note that is silent; a white dot below, a
     * chant's final. */
    cv_begin(240, 72, C_BLACK);
    {
        static const uint8_t WPC[7] = {0, 2, 4, 5, 7, 9, 11}, BPC[5] = {1, 3, 6, 8, 10}, BAT[5] = {1, 2, 4, 5, 6};
        uint32_t mask = source_mask() & 0xFFFu, n = 0, pc, in_dots = 0, out_dots = 0, x_dots = 0;
        uint16_t hi = scale_color();
        int32_t cx[12], r;
        for (pc = 0; pc < 12u; pc++)
            n += mask >> pc & 1u;
        for (i = 0; i < 12u; i++) {          /* the white keys, then the black keys over them */
            uint32_t black = i >= 7u, white_i = 0, in_set;
            int32_t x, m, w = black ? 20 : 30, h = black ? 20 : 36;
            pc = black ? BPC[i - 7u] : WPC[i];
            x = black ? 8 + (int32_t)BAT[i - 7u] * 32 - 11 : 8 + (int32_t)i * 32;
            cx[pc] = x + w / 2;
            m = map_note(60 + (int32_t)pc);
            for (r = 0; r < 7; r++)
                if (WPC[r] == pc)
                    white_i = (uint32_t)r;
            in_set = FIX_WHITE() ? !black && white_i < n
                   : set.fix == FIX_STACK ? pc < n         /* stacked: the first keys carry the set */
                   : set.fix >= FIX_DEGREES ? m >= 0       /* degrees from a root: every key carries one */
                   : mask >> pc & 1u;
            if (black)
                cv_rect(x - 1, 8, w + 2, h + 1, C_BLACK);
            cv_rect(x, 8, w, h, in_set ? hi : C_WHITE);
            if (m >= 0)
                note_draw(x + (w - note_w(0, (uint32_t)m % 12u)) / 2, black ? 12 : 30, 0, (uint32_t)m % 12u,
                          in_set ? ink_on(hi) : C_BLACK);
        }
        for (i = 0; i < 27u; i++) {
            int32_t in = key_in(i), out;
            if (!(ui.keys >> i & 1u))
                continue;
            out = arp_on ? -2 : map_note(in);
            if (out == -1) {
                x_dots |= 1u << ((uint32_t)in % 12u);
                continue;
            }
            in_dots |= 1u << ((uint32_t)in % 12u);
            if (out >= 0)
                out_dots |= 1u << ((uint32_t)out % 12u);
        }
        if (arp_on && arp_note >= 0)
            out_dots |= 1u << ((uint32_t)arp_note % 12u);
        for (i = 0; i < NACT; i++) {         /* the notes held over MIDI in, as the keys' */
            int32_t o = act[i].orig, m = act[i].mapped;
            if (o < 0 || act[i].src != 1u)
                continue;
            if (m < 0) {
                x_dots |= 1u << ((uint32_t)o % 12u);
                continue;
            }
            in_dots |= 1u << ((uint32_t)o % 12u);
            out_dots |= 1u << ((uint32_t)m % 12u);
        }
        if (ui.page == PG_CHANT && ch_note(0) >= 0)   /* MELODY MAKER: a white dot under the final */
            cv_rect(cx[(uint32_t)ch_note(0) % 12u] - 2, 47, 5, 5, C_WHITE);
        for (pc = 0; pc < 12u; pc++) {
            if (x_dots >> pc & 1u)
                cv_text(cx[pc] - 3, -4, &FONT_XS, "x", C_GRAY);
            for (r = 0; r < 6; r++) {        /* Tonalign's arrows: triangles pointing down */
                if (in_dots >> pc & 1u)
                    cv_rect(cx[pc] - 5 + r, 1 + r, 11 - 2 * r, 1, C_GRAY);
                if (out_dots >> pc & 1u)
                    cv_rect(cx[pc] - 5 + r, 46 + r, 11 - 2 * r, 1, hi);
            }
        }
    }
    if (PG_OWN_KNOBS(ui.page) || PG_STILL(ui.page)) {         /* K1 to K4 are the page's there: what the keys do, without the knobs' names */
        cv_text(4, 58, &FONT_XS, src_name(), C_GRAY);
        cv_text(set.fix == FIX_RHY ? 72 : 54, 58, &FONT_XS, fix_name(), C_GRAY);
    } else {
        cv_text(4, 58, &FONT_XS, "K1", C_GRAY);
        if (set.fix == FIX_RHY) {        /* RHYTHMICON: K3 is how its pulses are counted (closer set: three names) */
            cv_text(19, 58, &FONT_XS, src_name(), C_WHITE);
            cv_text(80, 58, &FONT_XS, "K2", C_GRAY);
            cv_text(95, 58, &FONT_XS, FIX_NAME[FIX_RHY], C_WHITE);
            cv_text(161, 58, &FONT_XS, "K3", C_GRAY);
            cv_text(176, 58, &FONT_XS, set.fix_opt & FO_UNITS ? "UNITS" : "BAR", C_WHITE);
        } else {
            cv_text(22, 58, &FONT_XS, src_name(), C_WHITE);
            cv_text(72, 58, &FONT_XS, "K2", C_GRAY);
            cv_text(90, 58, &FONT_XS, fix_name(), C_WHITE);
            cv_text(166, 58, &FONT_XS, "K3", C_GRAY);
            cv_text(184, 58, &FONT_XS, "BAND", C_WHITE);
        }
    }
    {                                    /* the battery: three bars, or a dot when a host powers it */
        int b = batt_now();
        for (i = 0; i < 3u && b >= 0; i++)
            cv_rect(216 + (int32_t)i * 7, 60, 5, 9, b >= 4 || (int)i < b ? C_GRAY : b == 0 && i == 0u ? C_HI : C_LINE);
    }
    cv_blit(0, 168);
}

void app_ui_init(void)
{
    uint32_t k;
    for (k = 0; k < NKEYS; k++)
        ui.key_orig[k] = -1;
    ui.bottom_key = -1;
    touch_on(1);
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.boot_t0 = plat_ms();
    ui.boot_home = 0;
    ui.page = PG_HOME;                   /* (a start is on the harmony view: the simulator's restart keeps the rest) */
    ui.reset_arm = 0;
    ui.title = 1;                        /* the title first, a moment (app_frame) */
    ui.title_st = 0;
    ui.title_at = plat_ms();
    ui.touch_at = plat_ms();
    ui.dimmed = 0;
    ui.vol = 0xFFFFu;
    ui.redraw = 1;
}

void app_frame(void)
{
    static uint32_t last_ble, last_keys, last_map, last_in;
    static int32_t last_arp;
    uint32_t now = plat_ms(), ble = (uint32_t)plat_ble_connected();
    input();
#if FM1B_BT_AUDIO
    phn_poll(now);
#endif
    if (ui.title) {                          /* the title: its pieces in turn, then the harmony view */
        uint32_t dt = now - ui.title_at, st = dt / TITLE_STEP_MS > LOGO_N ? LOGO_N : dt / TITLE_STEP_MS;
        if (dt >= TITLE_MS) {
            ui.title = 0;
            lcd_fill(0, 0, 240, 240, C_BLACK);
            ui.redraw = 1;
        } else if (st != ui.title_st) {
            ui.title_st = (uint8_t)st;
            ui.redraw = 1;
        }
    }
    if (ann_on() && ann_where()) {           /* a screen reader asks: the whole screen (a page, and what its cursor is
                                              * on, before the harmony) */
        /* The line is put together with bounded appends, so it cannot run past t whatever is on. Its longest, with
         * every part there at its widest: 343 characters in the plain build, 366 in the analogue one, 360 in the
         * Wi-Fi one (the sequencer's page, a bar, the arp latched, the sequencer alone, a tempo's note, three effects,
         * a limit, voices shed). What is said is cut at ANN_MAX (240) by the announcer, at a word. */
        char t[400], s[56];
#define WCAT(x) text_ncat(t, sizeof t, x)
        t[0] = 0;
        WCAT(APP_NAME);
        if (ui.title)
            WCAT(". TITLE");
        if (ui.page) {
            static const char *const PAGE[] = {"", "ENSEMBLES", "ENVELOPE", "LFO", "EDIT", "ACCOMPANIMENT", "HOME", "SOUNDS",
                                               "DRUMS", "SETTINGS", "FILTER", "SOUND DESIGN", "SEQUENCER", "BANK RECEIVED",
                                               "OSCILLOSCOPE", "PATTERNS", "MELODY MAKER", "CREDITS"};
            WCAT(". PAGE ");
            WCAT(ui.page == PG_FILTER && ui.frow >= 2u ? "EFFECTS" : PAGE[ui.page]);
            s[0] = 0;
            if (ui.page == PG_MENU)
                text_cat(s, MENU[ui.menu].name);
            else if (ui.page == PG_DESIGN)
                text_cat(s, DESIGN[ui.design & 3u].name);
            else if (ui.page == PG_FILTER && ui.frow >= 2u) {   /* the effect's row: its name, and on or off */
                text_cat(s, FX_ROW_NAME[ui.frow % FX_ROWS]);
                if (ui.frow < FX_ROWS - 1u)
                    text_cat(s, fx_on() >> (ui.frow - 2u) & 1u ? " ON" : " OFF");
            }
            else if (ui.page == PG_FILTER) {
                char v[8];
                par_text(&PAR_FLT[0][0], v);
                text_cat(s, "CUTOFF ");
                text_cat(s, v);
            }
            else if (ui.page == PG_SOUNDS)
                sound_name(set.sound, s);
            else if (ui.page == PG_BANK) {
                static const char BANK[5] = "ABCD";
                char b[2] = {BANK[bank_to & 3u], 0};
                text_cat(s, "KEEP IN BANK ");
                text_cat(s, b);
            }
            else if (ui.page == PG_SEQ) {    /* the pattern, its length, the step under the cursor and what is there */
                char v[8];
                uint32_t nv = set.sq.note[set.sq.pat % SQ_NPAT][ui.sq_cur % SQ_NSTEP];
                text_cat(s, "PATTERN ");
                int_text((int32_t)set.sq.pat + 1, v);
                text_cat(s, v);
                text_cat(s, " LENGTH ");
                int_text((int32_t)sq_len(), v);
                text_cat(s, v);
                text_cat(s, " STEP ");
                sq_step_text(ui.sq_cur, v);
                text_cat(s, v);
                text_cat(s, nv ? " NOTE" : " REST");
                if (ui.sq_rec)
                    text_cat(s, " RECORD");
            }
            else if (ui.page == PG_CHANT) {
                char v[12];
                text_cat(s, CHANT[set.ch.tune % CHANT_N].name);
                text_cat(s, " MODE ");
                int_text(CHANT[set.ch.tune % CHANT_N].mode, v);
                text_cat(s, v);
                text_cat(s, " FINAL ");
                ch_start_text(v);
                text_cat(s, v);
            }
            else if (ui.page == PG_DRUMS)
                text_cat(s, dr_name(ui.drum));
            else if (ui.page == PG_DPAT) {   /* the pattern shown and the row under the cursor */
                char v[8];
                text_cat(s, "PATTERN ");
                int_text((int32_t)set.dp.pat % (int32_t)DP_NPAT + 1, v);
                text_cat(s, v);
                text_cat(s, " ROW ");
                text_cat(s, dp_row_name(ui.dprow));
            }
            else if (ui.page == PG_SETUP) {
                char v[16];
                if (ui.setrow > ST_ADVANCED)
                    text_cat(s, "ADVANCED ");
                text_cat(s, ST_NAME[ui.setrow]);
                text_cat(s, " ");
                setup_text(ui.setrow, v);
                text_cat(s, v);
            } else if (ui.page == PG_STYLES)
                text_cat(s, style_of(set.acc_style)->name);
            if (s[0]) {
                WCAT(": ");
                WCAT(s);
            }
        }
        WCAT(". SCALE ");
        scale_text(s);
        WCAT(s);
        WCAT(". CHORD ");
        chord_text(s);
        WCAT(s);
        WCAT(". ");
        WCAT(src_name());
        WCAT(" ");
        WCAT(fix_name());
        WCAT(!hs_alive ? ". SOLO" : ui.lost ? ". LOST" : hs_from & TO_WIFI ? ". VIA WIFI" : hs_from & TO_USB ? ". VIA USB" : hs_from & TO_BLE ? ". VIA BLE" : ". VIA TRS");
        if (acc_want) {
            WCAT(". PLAY ");
            WCAT(style_of(set.acc_style)->name);
            if (set.acc_style == STYLE_RES) {
                char r[12];
                res_ratio_text(r);
                WCAT(" ");
                WCAT(r);
                WCAT(set.res_form & 1u ? " FRACTIONING" : "");
            }
        }
        if (set.acc_meter) {             /* a bar of another length than the style's own */
            WCAT(". BAR ");
            meter_text(s);
            WCAT(s);
        }
        if (arp_on) {                    /* the arp, and the notes it plays */
            WCAT(ui.arp_latch ? ". ARP LATCH " : ". ARP ON ");
            WCAT(ARPS_NAME[set.arp_src % ARPS_N]);
        }
        if (set.sq.mode != SQ_OFF) {     /* the sequencer's pattern goes with PLAY (or alone) */
            WCAT(set.sq.mode == SQ_ALONE ? ". SEQ ALONE PATTERN " : ". SEQ PATTERN ");
            int_text((int32_t)set.sq.pat + 1, s);
            WCAT(s);
        }
        if (set.ch.mode != SQ_OFF) {
            WCAT(set.ch.mode == SQ_ALONE ? ". CHANT ALONE " : ". CHANT ");
            WCAT(CHANT[set.ch.tune % CHANT_N].name);
        }
        tempo_note(s, 0);
        if (s[0]) {                      /* the tempo is given when it is played as something else */
            char v[12];
            WCAT(". BPM ");
            bpm_text(v);
            WCAT(v);
            WCAT(" ");
            WCAT(s);
        }
        if (fx_on()) {                   /* the effects that are on */
            WCAT(". FX");
            if (fx_on() & 1u)
                WCAT(" CHORUS");
            if (fx_on() & 2u)
                WCAT(" DELAY");
            if (fx_on() & 4u)
                WCAT(" REVERB");
        }
        WCAT(". CPU ");           /* the audio's load, % of its budget, and the voices sounding */
        int_text((int32_t)plat_cpu_pct(), s);
        WCAT(s);
        WCAT(" PEAK ");           /* .. the highest since this was last asked */
        int_text((int32_t)cpu_peak, s);
        cpu_peak = 0;
        WCAT(s);
        WCAT(" VOICES ");
        int_text((int32_t)sa_synth_voices(), s);
        WCAT(s);
#if EN_ANALOG
        WCAT(" ANALOGUE ");       /* the measuring build: its voices, and what each is made of */
        int_text((int32_t)an_voices(), s);
        WCAT(s);
        WCAT(set.sound & 1u ? " OF 2 WAVES" : " OF 4 WAVES");
#endif
        if (ovl_lim < SA_TOTAL) {        /* the engine's limit, while the load has it down */
            WCAT(" OF ");
            int_text((int32_t)ovl_lim, s);
            WCAT(s);
        }
        if (ovl_sheds) {                 /* voices given up for time since the start, and blocks that were late */
            WCAT(" SHED ");
            int_text((int32_t)ovl_sheds, s);
            WCAT(s);
        }
#if FM1B_WIFI_OWN
        WCAT(" WIFI ");           /* the measuring build: the Wi-Fi manager's step (plat.h WIFI_STEP_*: 0 off,
                                          * 2 idle, 3 scanning, 8 joined), and the signal once joined */
        int_text((int32_t)plat_wifi_step(), s);
        WCAT(s);
        if (plat_wifi_addr()) {
            WCAT(" RSSI ");
            int_text((int32_t)plat_wifi_rssi(), s);
            WCAT(s);
            WCAT(" RX ");         /* datagrams taken, repeats of them, and how late the last was (ms, nearly) */
            int_text((int32_t)wu_taken, s);
            WCAT(s);
            WCAT("+");
            int_text((int32_t)wu_again, s);
            WCAT(s);
            WCAT(" LATE ");
            int_text((int32_t)wu_late, s);
            WCAT(s);
        }
#endif
        WCAT(". SOUND ");                /* last, so that a cut line loses it first: the place and the name */
        int_text((int32_t)set.sound + 1, s);
        WCAT(s);
        WCAT(" ");
        sound_name(set.sound, s);
        WCAT(s);
#undef WCAT
        ann_say(t, 0, ANN_NOW);
    }
    ann_tick(now);
    if (hs_alive != ui.alive) {              /* the host repeats its state every few seconds (docs/PROTOCOL.md) */
        const uint32_t to = hs_from & (TO_USB | TO_BLE);
        ui.alive = hs_alive;
        ui.alive_at = now;
        /* .. and is told that this FM-1 is there, by the way its state came: at once to a host new to it, then
         * every few seconds while states arrive */
        if (to && (!ui.here_at || to != ui.here_to || now - ui.here_at >= HERE_MS)) {
            const int id = plat_dev_id();
            uint32_t v[4], i, sum = HERE_SALT;
            v[0] = id < 0 ? 0u : (uint32_t)id >> 14 & 3u;
            v[1] = id < 0 ? 0u : (uint32_t)id >> 7 & 0x7Fu;
            v[2] = id < 0 ? 0u : (uint32_t)id & 0x7Fu;
            v[3] = (acc_want ? HERE_PLAY : 0u) | (arp_on ? HERE_ARP : 0u) | (id < 0 ? HERE_NO_ID : 0u);
            for (i = 0; i < 4u; i++) {
                sum ^= v[i];
                plat_midi_send(0x0Bu | HS_STATUS << 8 | (HS_CC_HERE + i) << 16 | v[i] << 24, to);
            }
            plat_midi_send(0x0Bu | HS_STATUS << 8 | (HS_CC_HERE + 4u) << 16 | sum << 24, to);
            ui.here_at = now ? now : 1u;
            ui.here_to = (uint8_t)to;
            ui.here_n++;
        }
        if (ui.lost)
            ui.redraw = 1;
        ui.lost = 0;
    } else if (hs_alive && !ui.lost && now - ui.alive_at >= HOST_LOST_MS) {
        ui.lost = 1;
        ui.redraw = 1;
    }
#if FM1B_WIFI_OWN
    /* "I am here" to a host heard over Wi-Fi: each FM-1 at a moment of its own, so a room of them do not all answer
     * one broadcast at once */
    if (hs_alive && !ui.lost && (hs_from & TO_WIFI)) {
        const int id = plat_dev_id();
        if (!wu_here_due) {
            wu_here_due = (now + (id < 0 ? 0u : (uint32_t)id) * 37u % 4000u) | 1u;
        } else if ((int32_t)(now - wu_here_due) >= 0) {
            const uint32_t v = id < 0 ? 0u : (uint32_t)id & 0xFFFFu;
            uint8_t cv[5][2];
            uint32_t i, sum = HERE_SALT;
            cv[0][1] = (uint8_t)(v >> 14 & 3u);
            cv[1][1] = (uint8_t)(v >> 7 & 0x7Fu);
            cv[2][1] = (uint8_t)(v & 0x7Fu);
            cv[3][1] = (uint8_t)((acc_want ? HERE_PLAY : 0u) | (arp_on ? HERE_ARP : 0u) | (id < 0 ? HERE_NO_ID : 0u));
            for (i = 0; i < 4u; i++)
                sum ^= cv[i][1];
            cv[4][1] = (uint8_t)sum;
            for (i = 0; i < 5u; i++)
                cv[i][0] = (uint8_t)(HS_CC_HERE + i);
            (void)wu_send((const uint8_t (*)[2])cv, 5);
            wu_heres++;
            wu_here_due = (now + WU_HERE_MS) | 1u;
        }
    } else {
        wu_here_due = 0;
    }
    if (wifi_rec_dirty && !ui.keys && now - wifi_rec_at >= 1000u) {   /* (a save writes the flash) */
        if (plat_store_save(OBJ_BANK_A, wifi_rec, sizeof wifi_rec) == 0)
            wifi_rec_dirty = 0;
        else
            wifi_rec_at = now;
    }
#endif
    /* a changed setting is kept once nothing has been touched for three seconds and no key is held (a save writes
     * the flash) */
    if (set_dirty && !ui.keys && now - set_dirty_at >= 3000u) {
        if (plat_store_save(OBJ_SETTINGS, &set, sizeof set) == 0)
            set_dirty = 0;
        else
            set_dirty_at = now;
        ui.redraw = 1;
    }
    sysex_take();
    res_build();
    {
        static uint8_t said;
        if (said != fill_seq) {          /* a fill-in was chosen: whose, and how long */
            const uint32_t i = fill_i;
            char t[28], d[4];
            said = fill_seq;
            t[0] = 0;
            text_cat(t, i ? FAM_NAME[ACC_PLAYED[i - 1u].fam] : style_of(set.acc_style)->name);
            if (i) {
                text_cat(t, " ");
                int_text(ACC_PLAYED[i - 1u].beats, d);
                text_cat(t, d);
                text_cat(t, ACC_PLAYED[i - 1u].beats == 1u ? " BEAT" : " BEATS");
            }
            app_say("FILL", t);
        }
    }
    if (bank_ask && ui.page != PG_BANK) {    /* a bank came in: the screen asks where it goes, whatever page it was */
        ui.bank_back = ui.page;
        ui.page = PG_BANK;
        ui.redraw = 1;
    } else if (!bank_ask && ui.page == PG_BANK) {
        ui.page = ui.bank_back;
        ui.redraw = 1;
    }
    if (hs_seq != ui.seq || ui.keys != last_keys || map_seq != last_map || arp_note != last_arp || act_in_seq != last_in) {
        last_in = act_in_seq;
        last_arp = arp_note;
        ui.seq = hs_seq;
        last_keys = ui.keys;
        last_map = map_seq;
        ui.redraw = 1;
    }
    if (ui.page == PG_ROOMS) {
        static uint32_t last_rl, last_late, asked;
        uint32_t late = now - ui.pick_at >= 2000u;
        if (rl_seq != ui.pick_seq || !late) {
            asked = rl_seq != ui.pick_seq ? now : ui.pick_at;
        } else if (now - asked >= 2000u) {   /* no answer yet: asked again, for a host that comes after the page */
            asked = now;
            pick_send(0);
        }
        if (rl_seq != last_rl && last_rl == ui.pick_seq)    /* (the first list to come: another leaves the cursor) */
            ui.pick = rl_cur < rl_n ? rl_cur : 0;
        if (rl_seq != last_rl || late != last_late)
            ui.redraw = 1;
        last_rl = rl_seq;
        last_late = late;
    }
    if (ble != last_ble || (ui.msg_until && now >= ui.msg_until)) {
        last_ble = ble;
        if (now >= ui.msg_until)
            ui.msg_until = 0;
        ui.redraw = 1;
    }
    {                                        /* MASTER moved: its place, 0 to 100, for a moment (as the stock FM-1) */
        uint32_t m = plat_master();
        int32_t d = (int32_t)m - (int32_t)ui.vol;
        if (ui.vol == 0xFFFFu) {
            ui.vol = (uint16_t)m;            /* (the first reading is where it stands, not a move) */
        } else if (d >= 48 || d <= -48 || (m != ui.vol && (m == 0u || m >= 4096u))) {
            char v[8];
            ui.vol = (uint16_t)m;
            ui.touch_at = now;
            if (!ui.title) {
                int_text((int32_t)((m * 100u + 2048u) / 4096u), v);
                app_say("VOLUME", v);
            }
        }
    }
    {                                        /* DIM SCREEN: a quarter of its light after that long untouched */
        uint32_t want = set.dim && now - ui.touch_at >= (uint32_t)DIM_MIN[set.dim % DIM_N] * 60000u;
        if (want != ui.dimmed) {
            ui.dimmed = (uint8_t)want;
            plat_backlight(want ? PLAT_BACKLIGHT_MIN : PLAT_BACKLIGHT_FULL);
        }
    }
    if (ui.page != PG_SCOPE || ui.title)
        scope.arm = 0;                       /* (off its page the render takes no pictures) */
    if (ui.page == PG_DPAT && !ui.title) {   /* a drum pattern's page: the line over the step playing moves */
        static int32_t shown = -1;
        const int32_t at = dp_at();
        if (at != shown) {
            shown = at;
            ui.redraw = 1;
        }
    }
    if (ui.redraw) {
        ui.redraw = 0;
        draw();
        ui.scope_at = now;
    } else if (ui.page == PG_SCOPE && !ui.title) {
        scope_frame(now);
    }
}

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    uint32_t i;
    if (!strcmp(what, "scale"))
        *got = hs_scale;
    else if (!strcmp(what, "sroot"))
        *got = hs_sroot;
    else if (!strcmp(what, "chord"))
        *got = hs_chord;
    else if (!strcmp(what, "croot"))
        *got = hs_croot;
    else if (!strcmp(what, "bpm10"))
        *got = hs_bpm10;
    else if (!strcmp(what, "lost"))
        *got = ui.lost;
    else if (!strcmp(what, "alive"))
        *got = (int)hs_alive;
    else if (!strcmp(what, "rxbad"))
        *got = (int)hs_bad;
    else if (!strcmp(what, "source"))
        *got = set.source;
    else if (!strcmp(what, "fix"))
        *got = (int)fix_old();           /* (by the twelve of d168072: 3 STACK WHITE, 8 to 11 RHYTHMICON's four) */
    else if (!strcmp(what, "mode"))      /* the mode as K2 has it, and the modes' options (FO_*) */
        *got = set.fix;
    else if (!strcmp(what, "fixopt"))
        *got = set.fix_opt;
    else if (!strcmp(what, "interrupt"))
        *got = set.interrupt;
    else if (!strcmp(what, "sound"))
        *got = set.sound;
    else if (!strcmp(what, "acc"))
        *got = acc_want;
    else if (!strcmp(what, "style"))
        *got = set.acc_style;
    else if (!strcmp(what, "chordpat"))
        *got = set.acc_pat;
    else if (!strcmp(what, "acclevel"))
        *got = set.acc_level;
    else if (!strcmp(what, "accsteps"))
        *got = (int)acc_steps;           /* steps sounded since the start */
    else if (!strcmp(what, "accbass"))
        *got = acc.last_bass;            /* the last bass note */
    else if (!strcmp(what, "accbottom"))
        *got = acc_bottom_want ? ((int)acc_bottom_want - 1) % 12 : -1;   /* the bottom note chosen (its pitch class), or -1 */
    else if (!strcmp(what, "accbottomnote"))
        *got = (int)acc_bottom_want - 1; /* the same as a note */
    else if (!strcmp(what, "bassline"))
        *got = set.acc_bass;
    else if (!strcmp(what, "bassfits"))
        *got = acc_bass_fits(set.acc_style);
    else if (!strcmp(what, "chroma"))
        *got = set.acc_chroma;
    else if (!strcmp(what, "chromaused")) /* K3 acts on the bass line that plays on the style shown */
        *got = acc_chroma_used(ui.page == PG_STYLES ? ui.pick : set.acc_style);
    else if (!strcmp(what, "accmove"))
        *got = set.acc_move;
    else if (!strcmp(what, "accpart"))
        *got = (int)acc_part_now();
    else if (!strcmp(what, "basssound"))
        *got = set.acc_bsound;
    else if (!strcmp(what, "chordsound"))
        *got = set.acc_csound;
    else if (!strcmp(what, "bassoct"))
        *got = set.acc_boct;
    else if (!strcmp(what, "accbasses"))
        *got = (int)acc_bass_ons;        /* bass notes sounded so far */
    else if (!strcmp(what, "accchords"))  /* chords struck so far */
        *got = (int)chord_strikes;
    else if (!strcmp(what, "accchords0")) {
        chord_strikes = 0;
        *got = 0;
    }
    else if (!strcmp(what, "accbasses0")) {   /* .. counted from here */
        acc_bass_ons = 0;
        *got = 0;
    }
    else if (!strcmp(what, "accwalk"))   /* the walking bass plays: it is chosen and the last note is one it planned */
        *got = acc.bass && acc.bass->walk && acc.last_bass >= 0;
    else if (!strcmp(what, "arplocked"))  /* arp notes began on the accompaniment's steps, and none between them */
        *got = arp_on_step > 0 && arp_off_step == 0;
    else if (!strcmp(what, "arpstep0"))   /* the two counts start over */
        *got = (int)(arp_on_step = arp_off_step = 0);
    else if (!strcmp(what, "stepsnear")) {  /* the drums' steps and the bass's are within one of each other */
        int d = (int)acc_lsteps[2] - (int)acc_lsteps[0];
        *got = d <= 1 && d >= -1;
    }
    else if (!strcmp(what, "arpoffstep"))    /* the arp's steps that fell between the accompaniment's */
        *got = (int)arp_off_step;
    else if (!strcmp(what, "arponstep"))
        *got = (int)arp_on_step;
    else if (!strcmp(what, "accbassin"))  /* the last bass note is in the scale or the chord */
        *got = acc.last_bass >= 0 && ((hs_scale | hs_chord) >> (acc.last_bass % 12) & 1u);
    else if (!strcmp(what, "accrise0"))   /* the two marks below start over */
        *got = acc_rise[0] = acc_rise[1] = 0, acc_bass_min = 128;
    else if (!strcmp(what, "accchordrise") || !strcmp(what, "accbassrise")) {
        /* the chord's lowest note (the lowest bass note since this was last asked) is no lower than the time before */
        int w = what[3] == 'b', now = w ? acc_bass_min : acc.chord_n ? acc.chord_notes[0] : -1;
        *got = now >= acc_rise[w];
        acc_rise[w] = now;
        if (w)
            acc_bass_min = 128;
    }
    else if (!strcmp(what, "accheld")) {  /* the engine's own notes sounding: the chord's and the bass */
        for (*got = acc.bass_note >= 0, i = 0; i < ACC_MAX_CHORD; i++)
            *got += acc.chord_on >> i & 1u;
    } else if (!strcmp(what, "accrun"))
        *got = acc_running;
    else if (!strcmp(what, "accchord"))
        *got = acc.chord_n ? acc.chord_notes[0] : -1;   /* the lowest note of the last chord voiced */
    else if (!strcmp(what, "bassfill"))  /* the bass's (the chords') fill figure: 0 none, 1 playing, 2 waiting */
        *got = acc.lfill[0];
    else if (!strcmp(what, "chordfill"))
        *got = acc.lfill[1];
    else if (!strcmp(what, "fillnotes")) /* bass notes begun while its figure played, since asked last */
        *got = (int)fill_bass_n, fill_bass_n = 0;
    else if (!strcmp(what, "fillchords"))
        *got = (int)fill_chord_n, fill_chord_n = 0;
    else if (!strcmp(what, "meter"))     /* the bar's length asked for, in beats; 0: the style's own */
        *got = set.acc_meter;
    else if (!strcmp(what, "meternow"))  /* .. in effect (a half beat at the bar's end not counted) */
        *got = meter_now / 2;
    else if (!strcmp(what, "meter8now")) /* .. in effect, in eighths */
        *got = meter_now;
    else if (!strcmp(what, "metertarget"))
        *got = set.acc_mtgt;
    else if (!strcmp(what, "stylenow"))  /* the style playing */
        *got = acc_style_now;
    else if (!strcmp(what, "styletaken")) /* styles taken while it played, since asked last */
        *got = (int)style_n, style_n = 0;
    else if (!strcmp(what, "stylebeat")) /* the beat of the bar the last was taken on, from 0 */
        *got = style_beat;
    else if (!strcmp(what, "stylesame")) /* the new style's first step sounded in the block of audio it was taken in */
        *got = style_same;
    else if (!strcmp(what, "clkstarts")) /* the clock started (PLAY, or the arp alone), since asked last */
        *got = (int)clk_starts, clk_starts = 0;
    else if (!strcmp(what, "beatoff"))   /* beats that did not fall due in the block of audio their place falls in */
        *got = (int)beat_off;
    else if (!strcmp(what, "beats"))     /* the clock's beats since it started */
        *got = (int)beat_n;
    else if (!strcmp(what, "barsteps"))  /* the clock's bar, in steps */
        *got = (int)bar_steps();
    else if (!strcmp(what, "bassbar") || !strcmp(what, "chordbar") || !strcmp(what, "drumbar")) {
        uint32_t l = what[0] == 'b' ? 0u : what[0] == 'c' ? 1u : 2u;   /* a layer's bar, in steps */
        *got = acc.bar[l] ? acc.bar[l] : acc.style->steps;
    } else if (!strcmp(what, "basspos") || !strcmp(what, "chordpos") || !strcmp(what, "drumpos"))
        *got = acc.pos[what[0] == 'b' ? 0 : what[0] == 'c' ? 1 : 2];   /* .. and its step in it */
    else if (!strcmp(what, "fltcut"))
        *got = tw[TW_FCUT];
    else if (!strcmp(what, "fltres"))
        *got = tw[TW_FRES];
    else if (!strcmp(what, "fltenv"))
        *got = tw[TW_FENV];
    else if (!strcmp(what, "fltdrive"))
        *got = tw[TW_FDRV];
    else if (!strcmp(what, "fltkey"))
        *got = tw[TW_FKEY];
    else if (!strcmp(what, "fltatk"))
        *got = tw[TW_FATK];
    else if (!strcmp(what, "fltdec"))
        *got = tw[TW_FDEC];
    else if (!strcmp(what, "frow"))
        *got = ui.frow;
    else if (!strcmp(what, "design"))
        *got = ui.design;
    else if (!strcmp(what, "hot"))       /* the knob of a voice's page drawn heavier now: 1..4, or 0 */
        *got = plat_ms() < ui.msg_until ? ui.hot : 0;
    else if (!strcmp(what, "chmode"))    /* the melody maker: what PLAY runs, the chant, the step last played, the */
        *got = set.ch.mode;              /* notes struck, and the one sounding (or -1) */
    else if (!strcmp(what, "chtune"))
        *got = set.ch.tune;
    else if (!strcmp(what, "chat"))
        *got = ch_at == 0xFF ? -1 : ch_at;
    else if (!strcmp(what, "late"))      /* the drummers' beats as played: hits struck, and those waiting */
        *got = (int)late_struck;
    else if (!strcmp(what, "latewait"))
        *got = (int)late_n;
    else if (!strcmp(what, "chfollow"))
        *got = set.ch.follow;
    else if (!strcmp(what, "chmodeno"))
        *got = CHANT[set.ch.tune].mode;
    else if (!strcmp(what, "chshakes"))
        *got = (int)ch_shakes;
    else if (!strcmp(what, "quant"))
        *got = set.quant;
    else if (!strcmp(what, "chstruck"))
        *got = (int)ch_struck;
    else if (!strcmp(what, "chsounds")) {
        *got = -1;
        for (i = 0; i < NACT; i++)
            if (act[i].orig >= 0 && act[i].src == 3u)
                *got = act[i].snd;
    } else if (!strncmp(what, "chnote", 6))   /* chnoteN: the note of the chant's step N now (-1: none) */
        *got = what[6] ? (CHANT[set.ch.tune].tune[atoi(what + 6)] >= 'a'
                          ? (int)ch_note(CHANT[set.ch.tune].tune[atoi(what + 6)] - 'h') : -1) : -1;
    else if (!strcmp(what, "sqmode"))    /* the sequencer: what PLAY runs */
        *got = set.sq.mode;
    else if (!strcmp(what, "sqpat"))
        *got = set.sq.pat;
    else if (!strcmp(what, "sqlen"))
        *got = (int)sq_len();
    else if (!strcmp(what, "sqrate"))
        *got = set.sq.rate;
    else if (!strcmp(what, "sqgate"))
        *got = set.sq.gate;
    else if (!strcmp(what, "sqcur"))     /* the step under the cursor, from 0 */
        *got = ui.sq_cur;
    else if (!strcmp(what, "sqrec"))
        *got = ui.sq_rec;
    else if (!strcmp(what, "sqnote"))    /* what is kept at the cursor: 0 a rest, else the key's note + 1 */
        *got = set.sq.note[set.sq.pat % SQ_NPAT][ui.sq_cur % SQ_NSTEP];
    else if (!strcmp(what, "sqfilled")) {/* the pattern's steps with a note */
        *got = 0;
        for (i = 0; i < sq_len(); i++)
            *got += set.sq.note[set.sq.pat % SQ_NPAT][i] != 0u;
    } else if (!strcmp(what, "sqstruck"))/* steps' notes struck since the start */
        *got = (int)sq_struck;
    else if (!strcmp(what, "sqat"))      /* the step last played, from 0 */
        *got = sq_at;
    else if (!strcmp(what, "sqpos"))     /* steps counted since the clock's start */
        *got = (int)sq_pos;
    else if (!strcmp(what, "sqsounds"))  /* the step's note sounding now, as mapped (or -1) */
        {
            *got = -1;
            for (i = 0; i < NACT; i++)
                if (act[i].orig >= 0 && act[i].src == 2u)
                    *got = act[i].snd;
        }
    else if (!strcmp(what, "efx"))       /* the effects on: bit 0 the chorus, 1 the delay, 2 the reverb */
        *got = (int)fx_on();
    else if (!strcmp(what, "efx0")) {    /* the measures of the effects start over */
        efx_ran = efx_rest = efx_wet = efx_in = 0;
        *got = 0;
    } else if (!strcmp(what, "efxran"))  /* blocks they worked out since efx0 */
        *got = (int)efx_ran;
    else if (!strcmp(what, "efxrest"))   /* blocks they were on and at rest */
        *got = (int)efx_rest;
    else if (!strcmp(what, "efxwet"))    /* how much they added */
        *got = (int)(efx_wet >> 8);
    else if (!strcmp(what, "efxin"))     /* how much they were sent */
        *got = (int)(efx_in >> 8);
    else if (!strcmp(what, "efxdelay"))  /* the delay's length, frames */
        *got = (int)fx_delay_frames();
    else if (!strcmp(what, "efxtime"))
        *got = set.fx.dly_time;
    else if (!strcmp(what, "efxtype"))
        *got = set.fx.rev_type;
    else if (!strcmp(what, "efxsend"))   /* the two sends */
        *got = set.fx.send_back * 256 + set.fx.send_drums;
    else if (!strcmp(what, "fx0")) {     /* the measures of the player's part through the filter start over */
        fx_in_abs = fx_out_abs = fx_in_dif = fx_out_dif = 0;
        fx_same = 1;
        *got = 0;
    } else if (!strcmp(what, "fxheard")) /* the player's part sounded, since fx0 */
        *got = fx_in_abs > 1000u;
    else if (!strcmp(what, "fxsame"))    /* .. and came out of the filter sample for sample as it went in */
        *got = (int)fx_same;
    else if (!strcmp(what, "fxquiet"))   /* .. came out under half as loud */
        *got = fx_out_abs * 2u < fx_in_abs;
    else if (!strcmp(what, "fxdark"))    /* .. came out darker: its steps from sample to sample under a quarter */
        *got = fx_out_dif * 4u < fx_in_dif;
    else if (!strcmp(what, "fxloud"))    /* .. came out louder */
        *got = fx_out_abs > fx_in_abs;
    else if (!strcmp(what, "sect"))
        *got = ui.sect;
    else if (!strcmp(what, "row"))
        *got = ui.row;
    else if (!strcmp(what, "mono"))
        *got = set.mono;
    else if (!strcmp(what, "glide"))
        *got = set.glide;
    else if (!strncmp(what, "vc", 2) && what[2] >= '0' && what[2] <= '9') {   /* vcN: byte N of the voice as edited */
        uint32_t n = 0;
        for (i = 2; what[i] >= '0' && what[i] <= '9'; i++)
            n = n * 10u + (uint32_t)(what[i] - '0');
        *got = n < SA_VCED_LEN ? snd_base[n] : -1;
    } else if (!strncmp(what, "tw", 2) && what[2] >= 'a' && what[2] < 'a' + (int)TW_N && !what[3])
        *got = tw[what[2] - 'a'];        /* twa .. twl: the shaping's values, in TW's order */
    else if (!strcmp(what, "page"))
        *got = ui.page;
    else if (!strcmp(what, "title"))
        *got = ui.title;
    else if (!strcmp(what, "titlestage"))
        *got = ui.title_st;
    else if (!strcmp(what, "menu"))
        *got = ui.menu;
    else if (!strcmp(what, "menus"))
        *got = (int)MENU_N;
    else if (!strcmp(what, "drum"))
        *got = ui.drum;
    else if (!strcmp(what, "drumtune"))
        *got = dr_par[ui.drum].tune;     /* the drum under the cursor, as the drum synth has it */
    else if (!strcmp(what, "drumdecay"))
        *got = dr_par[ui.drum].decay;
    else if (!strcmp(what, "drumtone"))
        *got = dr_par[ui.drum].tone;
    else if (!strcmp(what, "drumsnap"))
        *got = dr_par[ui.drum].snap;
    else if (!strcmp(what, "drumlev"))
        *got = dr_par[ui.drum].level;
    else if (!strcmp(what, "drummade"))  /* that drum is as it was made */
        *got = !memcmp(&dr_par[ui.drum], dr_made(ui.drum), sizeof(dr_par_t));
    else if (!strcmp(what, "setrow"))    /* the settings' row, counted in its list; setadv: that list is ADVANCED */
        *got = (int)(ui.setrow - ST_FIRST(ui.setrow));
    else if (!strcmp(what, "setadv"))
        *got = ui.setrow > ST_ADVANCED;
    else if (!strcmp(what, "resetarm"))
        *got = ui.reset_arm;
    else if (!strcmp(what, "bleoff"))
        *got = set.ble_off;
    else if (!strcmp(what, "pick"))
        *got = ui.pick;
    else if (!strcmp(what, "styles"))
        *got = (int)NSTYLES;
    else if (!strcmp(what, "ratio"))
        *got = set.acc_ratio;
    else if (!strcmp(what, "rationow"))
        *got = poly_now;                 /* the ratio in effect */
    else if (!strcmp(what, "polytarget"))
        *got = set.acc_ptgt;
    else if (!strcmp(what, "polyfeel"))
        *got = set.acc_pfeel;
    else if (!strcmp(what, "polyfeelnow"))
        *got = pfeel_now;
    else if (!strcmp(what, "rgoff"))     /* EVEN: steps that sounded in another block of audio than the one their place
                                          * in the bar falls in */
        *got = (int)rg_off;
    else if (!strcmp(what, "rgeven"))    /* EVEN: steps sounded and checked so, since asked last */
        *got = rg_even > 0, rg_even = 0;
    else if (!strcmp(what, "rgbar"))     /* EVEN: the steps sounded in the last whole bar */
        *got = (int)rg_barcnt;
    else if (!strcmp(what, "rglate"))    /* steps sounded on a later step of the new grid than their nearest */
        *got = (int)rg_late;
    else if (!strcmp(what, "rgshort"))   /* bars that ended with steps of theirs unsounded */
        *got = (int)rg_short;
    else if (!strcmp(what, "rgdown"))    /* bars whose first step was not on the new grid's first */
        *got = (int)rg_down;
    else if (!strcmp(what, "rgon"))      /* steps of the new grid that sounded something, since asked last */
        *got = rg_steps > 0, rg_steps = 0;
    else if (!strcmp(what, "bars"))      /* bar lines passed, since asked last */
        *got = (int)rg_bars, rg_bars = 0;
    else if (!strcmp(what, "barsame")) { /* the last bar was as long as the tempo makes it, to two blocks of audio */
        long long ideal = (long long)bar_ticks() * CLK_FULL
            / ((long long)(hs_bpm10 ? hs_bpm10 : 1200u) * CLK_PPQ), d = (long long)rg_bar_frames - ideal;
        *got = d <= 2 * (int)APP_BLOCK && d >= -2 * (int)APP_BLOCK;
    }
    else if (!strcmp(what, "basssteps"))
        *got = (int)acc_lsteps[0];
    else if (!strcmp(what, "chordsteps"))
        *got = (int)acc_lsteps[1];
    else if (!strcmp(what, "drumsteps"))
        *got = (int)acc_lsteps[2];
    else if (!strcmp(what, "stepsdiff"))
        *got = (int)acc_lsteps[2] - (int)acc_lsteps[0];   /* the drums' steps less the bass's */
    else if (!strcmp(what, "stepsreset"))
        *got = (int)(acc_lsteps[0] = acc_lsteps[1] = acc_lsteps[2] = 0);
    else if (!strcmp(what, "fill"))
        *got = acc.played ? 1 + (acc.pl_wait != 0) : acc.fill;
    else if (!strcmp(what, "fillbeats"))   /* the last drummer's fill: its beats, and its style (ACC_FAM_*) */
        *got = fill_i ? ACC_PLAYED[fill_i - 1u].beats : 0;
    else if (!strcmp(what, "fillfam"))
        *got = fill_i ? ACC_PLAYED[fill_i - 1u].fam : -1;
    else if (!strcmp(what, "fills"))
        *got = acc.fill_i;               /* fill-ins played */
    else if (!strcmp(what, "drumlevel"))
        *got = set.acc_dlevel;
    else if (!strcmp(what, "drums"))
        *got = (int)dr_sounding();
    else if (!strncmp(what, "hits", 4) && what[4] >= '0' && what[4] <= '9')
        *got = (int)dr_hits((uint32_t)(what[4] - '0') * (what[5] ? 10u : 1u) + (what[5] ? (uint32_t)(what[5] - '0') : 0u));
    else if (!strcmp(what, "ensembles"))
        *got = rl_n;
    else if (!strcmp(what, "from"))
        *got = hs_from;
#if FM1B_WIFI_OWN
    else if (!strncmp(what, "wufile:", 7)) {   /* datagrams from a file, a line each: when it comes (ms), then its bytes
                                                * in hex (tools/test_wifi.py writes them); how many were taken */
        FILE *f = fopen(what + 7, "r");
        char line[1400];
        uint32_t t0 = wu_taken;
        while (f && fgets(line, sizeof line, f)) {
            uint8_t b[600];
            uint32_t n = 0;
            char *q = line;
            long long ms = strtoll(q, &q, 10);
            while (*q == ' ')
                q++;
            while (n < sizeof b && sscanf(q, "%2hhx", &b[n]) == 1)
                n++, q += 2;
            wu_rx(0, 0xC0A83201u, 40000, b, n, ms * 1000);
        }
        *got = f ? (int)(wu_taken - t0) : -1;
        if (f)
            fclose(f);
    } else if (!strncmp(what, "wulisten", 8))   /* LISTEN TO put to N */
        *got = set.listen = (uint8_t)atoi(what + 8);
    else if (!strcmp(what, "wuagain"))
        *got = (int)wu_again;
    else if (!strcmp(what, "wubad"))
        *got = (int)wu_bad;
    else if (!strcmp(what, "wulate"))
        *got = (int)wu_late;
    else if (!strcmp(what, "wuheres"))
        *got = (int)wu_heres;
#endif
    else if (!strcmp(what, "algorithm"))
        *got = snd_alg + 1;
    else if (!strncmp(what, "part", 4) && what[4] >= '0' && what[4] < '0' + (int)SA_PARTS && !what[5])
        *got = (int)sa_synth_part_voices((uint32_t)(what[4] - '0'));   /* partN: the voices part N sounds */
    else if (!strcmp(what, "sounding"))
        *got = (int)sa_synth_voices();
    else if (!strncmp(what, "load", 4) && what[4] >= '0' && what[4] <= '9') {   /* loadN: the render sees a load of
                                                                                 * N % from now (0: none); the limit */
        ovl_fake = (uint8_t)atoi(what + 4);
        *got = ovl_lim;
    } else if (!strcmp(what, "scopes"))
        *got = (int)scope_n;             /* the oscilloscope's pictures drawn */
    else if (!strcmp(what, "scopes0"))
        *got = (int)(scope_n = 0);       /* .. counted from here */
    else if (!strcmp(what, "vol"))
        *got = ui.vol;                   /* MASTER as last shown */
    else if (!strcmp(what, "scopepeak"))
        *got = (int)scope_peak;          /* .. the last one's loudest point */
    else if (!strcmp(what, "scopearm"))
        *got = scope.arm;                /* .. and whether the render is asked for one */
    else if (!strcmp(what, "resunits"))  /* RESULTANT: the rhythm's units, and its attacks */
        *got = (int)res_units;
    else if (!strcmp(what, "resattacks"))
        *got = (int)res_attacks;
    else if (!strcmp(what, "resrows"))   /* .. how the engine reads its rows now (ACC_ROWS_*), and whose turn it keeps */
        *got = acc.rows;
    else if (!strcmp(what, "resturn"))
        *got = acc.turn;
    else if (!strcmp(what, "rystruck"))  /* the pulsing modes: pulses struck */
        *got = (int)ry_struck;
    else if (!strcmp(what, "rywaited"))  /* .. and left out, twelve sounding already */
        *got = (int)ry_waited;
    else if (!strcmp(what, "rytuned"))   /* .. and the keys' tuning: 0 the host's, 1 + root that root's harmonics */
        *got = ry_tuned;
    else if (!strcmp(what, "noteburst"))     /* the most of the player's notes sent over MIDI in one block of audio */
        *got = (int)nq_burst;
    else if (!strcmp(what, "notelate"))  /* .. those that waited for a later block */
        *got = (int)nq_late;
    else if (!strcmp(what, "notewait"))  /* .. and those waiting now */
        *got = (int)(nq_w - nq_r);
    else if (!strcmp(what, "blockstruck"))   /* notes struck beside a key's own, in BLOCK */
        *got = (int)blk_struck;
    else if (!strcmp(what, "gates")) {    /* the player's notes sounding, the keys' and MIDI in's, each once */
        uint32_t g, c = 0;
        for (g = 0; g < 4u; g++) {
            uint32_t v = snd_gate[g];
            for (; v; v &= v - 1u)
                c++;
        }
        *got = (int)c;
    } else if (!strcmp(what, "heres"))     /* times it has told a host it is there */
        *got = (int)ui.here_n;
    else if (!strcmp(what, "arpown"))    /* the steps of the arp's own pattern */
        *got = (int)arp_own_len();
    else if (!strcmp(what, "arprec"))
        *got = ui.arp_rec;
    else if (!strcmp(what, "voicing"))   /* the notes of the chord's voicing in force; 0: none */
        *got = vc_n;
    else if (!strcmp(what, "voicingbad"))
        *got = (int)vc_bad;
    else if (!strcmp(what, "dpuse"))     /* the drum pattern PLAY uses, 1..; 0: the style's drums */
        *got = set.dp.use;
    else if (!strcmp(what, "dppat"))
        *got = set.dp.pat;
    else if (!strcmp(what, "dplen"))
        *got = (int)dp_len(set.dp.pat);
    else if (!strcmp(what, "dpgrid"))
        *got = set.dp.grid[set.dp.pat % DP_NPAT];
    else if (!strncmp(what, "dpstep", 6) && what[6])   /* dpstep1..16: that step of the drum under the cursor */
        *got = (int)dp_get(set.dp.pat, ui.dprow, (uint32_t)atoi(what + 6) - 1u);
    else if (!strcmp(what, "dprow"))     /* the row under the cursor: the drums, then the bass, the chords, the chain */
        *got = ui.dprow;
    else if (!strcmp(what, "dpbass"))
        *got = set.dq.use_bass;
    else if (!strcmp(what, "dpchord"))
        *got = set.dq.use_chord;
    else if (!strcmp(what, "dpchain"))   /* the chain's length while it is on; 0: off */
        *got = set.dq.chain_on ? (int)dp_chain_len() : 0;
    else if (!strcmp(what, "dpnow"))     /* the pattern playing */
        *got = dp_now;
    else if (!strcmp(what, "dpat"))      /* the pattern's step that sounded last, or -1 */
        *got = (int)dp_at();
    else if (!strcmp(what, "walkrhythm"))   /* WALK RHYTHM: ACC_WALK_* */
        *got = (int)walk_mode();
    else if (!strcmp(what, "dim"))
        *got = set.dim;
    else if (!strcmp(what, "dimmed"))
        *got = ui.dimmed;
    else if (!strcmp(what, "vlimit"))
        *got = ovl_lim;                  /* the most voices the engine sounds now */
    else if (!strcmp(what, "sheds"))
        *got = (int)ovl_sheds;           /* voices given up for time */
    else if (!strcmp(what, "overload")) {   /* a block that took over 90 % of its time; the limit after it */
        app_overload();
        *got = ovl_lim;
    }
    else if (!strcmp(what, "bent"))
        *got = hs_bent;
    else if (!strncmp(what, "tune", 4) && what[4] >= '0' && what[4] <= '9')   /* tuneN: key N, tenths of a cent */
        *got = hs_tune[(uint32_t)((what[4] - '0') * (what[5] ? 10 : 1) + (what[5] ? what[5] - '0' : 0)) % 12u];
    else if (!strcmp(what, "bentnote")) {    /* what the lowest held note is bent by now, in tenths of a cent */
        *got = 0;
        for (i = 0; i < 128u; i++)
            if (snd_gate[i >> 5] >> (i & 31u) & 1u) {
                *got = sa_synth_bent(0, i) / 1398;
                break;
            }
    } else if (!strncmp(what, "bentpart", 8) && what[8] >= '1' && what[8] < '0' + (int)SA_PARTS) {
        uint32_t k;                          /* bentpartN: the largest bend among part N's sounding notes */
        *got = 0;
        for (k = 0; k < 128u; k++) {
            int b = (int)(sa_synth_bent((uint32_t)(what[8] - '0'), k) / 1398);
            if ((b < 0 ? -b : b) > (*got < 0 ? -*got : *got))
                *got = b;
        }
    } else if (!strcmp(what, "scalename"))
        *got = hs_sname[0] != 0;
    else if (!strcmp(what, "chordname"))
        *got = hs_chord && hs_cname[0];  /* the chord's name is on the screen (large, its notes under it) */
    else if (!strcmp(what, "dirty"))
        *got = set_dirty;
    else if (!strcmp(what, "octave"))
        *got = set.octave;
    else if (!strcmp(what, "arp"))
        *got = arp_on;
    else if (!strcmp(what, "arplen"))
        *got = arp_len[arp_cur];
    else if (!strcmp(what, "latch"))
        *got = ui.arp_latch;
    else if (!strcmp(what, "transpose"))
        *got = set.transpose;
    else if (!strncmp(what, "pccolour", 8))   /* pccolour0..11: a note colour as drawn (RGB565) */
        *got = (int)PC_COLOR[(uint32_t)atoi(what + 8) % 12u];
    else if (!strcmp(what, "arpgate"))
        *got = (int)set.arp_gate;
    else if (!strcmp(what, "arpswing"))
        *got = (int)set.arp_swing;
    else if (!strcmp(what, "arpgatems"))      /* the last arp note's length, ms (0: until the next) */
        *got = (int)(arp_gate_fr * 1000u / 44100u);
    else if (!strcmp(what, "arplatems"))      /* how long the last second-of-two step was held back, ms */
        *got = (int)(arp_late_fr * 1000u / 44100u);
    else if (!strcmp(what, "hz10")) {    /* the pitch sounding since asked last, tenths of a hertz (0: none) */
        *got = hz_n > 1u ? (int)((long long)(hz_n - 1u) * 441000 / (hz_last - hz_first)) : 0;
        hz_n = 0;
    } else if (!strcmp(what, "hzspread"))    /* .. and how far its period moved, frames (asked before hz10) */
        *got = hz_n > 2u ? (int)(hz_hi - hz_lo) : 0;
    else if (!strcmp(what, "gliss"))     /* the glissando: 0 off, else its speed */
        *got = (int)set.gliss;
    else if (!strcmp(what, "glrun"))     /* a run is under way */
        *got = gl.a != 0;
    else if (!strcmp(what, "glstruck"))  /* the notes runs struck, since asked last */
        *got = (int)gl_struck, gl_struck = 0;
#if EN_ANALOG
    else if (!strcmp(what, "analogue"))  /* (the measuring build) its voices sounding */
        *got = (int)an_voices();
#endif
    else if (!strcmp(what, "bright"))    /* what pressure adds to the brightness now */
        *got = bri_now;
    else if (!strcmp(what, "vibdepth"))  /* the played vibrato's depth and speed, as set */
        *got = (int)vib_set_depth();
    else if (!strcmp(what, "vibrate"))
        *got = (int)vib_set_rate();
    else if (!strcmp(what, "pressure"))
        *got = (int)set.pressure;
    else if (!strcmp(what, "channel"))   /* MIDI CHANNEL: 0 ANY */
        *got = (int)set.channel;
    else if (!strcmp(what, "bendup"))
        *got = (int)bend_range(0);
    else if (!strcmp(what, "benddown"))
        *got = (int)bend_range(1);
    else if (!strcmp(what, "bend"))      /* pitch bend as it came in */
        *got = (int)bend_in;
    else if (!strcmp(what, "vibrato"))   /* the vibrato's depth asked for, 0..127 */
        *got = (int)vib_depth();
    else if (!strcmp(what, "listen"))    /* LISTEN TO: LS_* */
        *got = (int)set.listen;
    else if (!strcmp(what, "thru"))      /* bends, pressures, wheels, and pedals passed on to MIDI out */
        *got = (int)thru_n, thru_n = 0;  /* (since the last asking) */
    else if (!strcmp(what, "follow"))    /* FOLLOW HOST: FH_* */
        *got = (int)follow_mode();
    else if (!strcmp(what, "hbmsgs"))    /* the host's beat: messages taken, refused; times its place was put anew */
        *got = (int)hb_msgs;
    else if (!strcmp(what, "hbrefused"))
        *got = (int)hb_refused;
    else if (!strcmp(what, "hbjumps"))
        *got = (int)hb_jumps;
    else if (!strcmp(what, "hblive"))
        *got = (int)hb_live;
    else if (!strcmp(what, "hblines"))   /* steps of ours made a bar's first to meet the host's line */
        *got = (int)hb_lines;
    else if (!strcmp(what, "hbputs"))    /* times the clock was put at the host's place with nothing playing */
        *got = (int)hb_puts;
    else if (!strcmp(what, "hberr"))     /* the host's place past the clock's, ms at the tempo (the last block) */
        *got = (int)((long long)hb_err * 600 / (int)(hs_bpm10 ? hs_bpm10 : 1200u) / (int)CLK_PPQ);
    else if (!strcmp(what, "hbin")) {    /* .. and within 3 ms */
        long long ms10 = (long long)hb_err * 6000 / (int)(hs_bpm10 ? hs_bpm10 : 1200u) / (int)CLK_PPQ;
        *got = ms10 <= 30 && ms10 >= -30;
    } else if (!strcmp(what, "hbsaid"))    /* .. in thousandths of a quarter note */
        *got = hb_said / (int32_t)CLK_PPQ;
    else if (!strcmp(what, "hbtick"))    /* the host's tick of its bar */
        *got = (int)hb_tick;
    else if (!strcmp(what, "clktick"))   /* the clock's next tick of its bar */
        *got = (int)(clk.tick % bar_ticks());
    else if (!strcmp(what, "nextseq"))   /* nexts that changed something; refused */
        *got = (int)nx_seq;
    else if (!strcmp(what, "nextrefused"))
        *got = (int)nx_refused;
    else if (!strcmp(what, "accnext"))   /* the engine has a harmony to aim at after this one */
        *got = (int)acc.has_next;
    else if (!strcmp(what, "hsdeaf")) {  /* harmony messages not listened to since the last asking */
        *got = (int)hs_deaf;
        hs_deaf = 0;
    } else if (!strncmp(what, "battfake", 8)) {   /* battfake0..4: the battery's level from here on (answers it) */
        batt_fake = (int8_t)atoi(what + 8);
        *got = batt_fake;
    } else if (!strcmp(what, "lowbatt"))
        *got = ui.low;
    else if (!strcmp(what, "bleoff"))
        *got = set.ble_off;
    else if (!strcmp(what, "change"))    /* CHANGE ON: CH_* */
        *got = (int)chg_mode();
    else if (!strcmp(what, "chgsince"))  /* milliseconds since the chords' last step */
        *got = (int)(acc_since[1] / 44u);
    else if (!strcmp(what, "chgtakes"))  /* harmonies the accompaniment took while it played, since asked last */
        *got = (int)chg_takes, chg_takes = 0;
    else if (!strcmp(what, "chgblocks")) /* the blocks of audio the last waited: 0 taken in the block it arrived in */
        *got = (int)chg_blocks;
    else if (!strcmp(what, "chgstruck")) /* chord notes struck between steps, since asked last */
        *got = (int)chg_struck, chg_struck = 0;
    else if (!strcmp(what, "chgoff"))    /* the last was taken between steps */
        *got = (int)chg_off;
    else if (!strcmp(what, "accflam"))   /* strikes of one part under CH_GUARD frames apart, since asked last */
        *got = (int)acc_flam, acc_flam = 0;
    else if (!strncmp(what, "arpl", 4) && what[4] >= '0' && what[4] <= '9' && !what[5])   /* a note of its list */
        *got = what[4] - '0' < arp_len[arp_cur] ? arp_list[arp_cur][what[4] - '0'] : -1;
    else if (!strcmp(what, "arpsrc"))    /* the notes the arp plays: ARPS_* */
        *got = set.arp_src;
    else if (!strcmp(what, "arpmode"))
        *got = set.arp_mode;
    else if (!strcmp(what, "arpat"))     /* the place of the arp's list last played */
        *got = arp_at;
    else if (!strcmp(what, "arpnote"))   /* the arp's note sounding, or -1 */
        *got = (int)arp_note;
    else if (!strcmp(what, "arprate"))
        *got = set.arp_rate;
    else if (!strcmp(what, "arpoct"))
        *got = set.arp_oct;
    else if (!strcmp(what, "sounds"))
        *got = (int)sound_count();
    else if (!strcmp(what, "place"))     /* the place of the sound loaded, 1..128 */
        *got = set.sound + 1;
    else if (!strcmp(what, "slotstate")) /* .. and what it holds: SLOT_* */
        *got = slot[set.sound % SLOT_N].state;
    else if (!strcmp(what, "kept")) {    /* the places that hold something kept (a bank's voice or the player's) */
        *got = 0;
        for (i = 0; i < SLOT_N; i++)
            *got += slot[i].state != SLOT_MADE;
    } else if (!strcmp(what, "bankask"))
        *got = bank_ask;
    else if (!strcmp(what, "bankto"))
        *got = bank_to;
    else if (!strcmp(what, "sxcut")) {   /* (does it, and answers 1) a DX7 dump begun at the TRS jack and cut short:
                                          * its first bytes, and nothing more */
        sx_byte(0xF0u, 2);
        sx_byte(0x43u, 2);
        sx_byte(0x00u, 2);
        *got = sx_on && sx_src == 2u;
    } else if (!strcmp(what, "sxrefused"))
        *got = (int)sx_refused;
    else if (!strcmp(what, "saveto"))    /* SAVE held: the place under it, 1..128; 0: SAVE is not held so */
        *got = ui.save_dn && ui.save_pick ? ui.save_to + 1 : 0;
    else if (!strcmp(what, "packok")) {  /* the voice as edited, packed as a bank has it and unpacked, is itself */
        uint8_t m[SA_VMEM_LEN], v[SA_VCED_LEN], w[SA_VCED_LEN];
        memcpy(w, snd_base, sizeof w);
        w[134] = snd_alg;
        vmem_of_vced(w, m);
        sa_synth_vced_of_vmem(m, v);
        *got = !memcmp(v, w, sizeof v);
    } else if (!strcmp(what, "oldbank")) {   /* the store as an earlier build left it: the bank now in sx_buf as that
                                              * build's one bank, and no sounds kept (answers 1 when written) */
        uint8_t none = 0;
        *got = !plat_store_save(OBJ_BANK_A, sx_buf + 5, 2048) && !plat_store_save(OBJ_BANK_B, sx_buf + 5 + 2048, 2048);
        for (i = 0; i < SLOT_N / SLOT_OBJ; i++)
            plat_store_save(OBJ_SND0 + i, &none, 1);
    } else if (!strncmp(what, "sxpkt", 5) || !strncmp(what, "sxtrs", 5)) {   /* sxpktCCB0B1B2: a SysEx packet as
                                                * Bluetooth's MIDI input gives it (CIN, then its three bytes, hex);
                                                * sxtrs: as the TRS jack's; answers 1 */
        uint32_t b[4] = {0, 0, 0, 0};
        for (i = 0; i < 8u && what[5u + i]; i++) {
            char c = what[5u + i];
            b[i / 2u] = b[i / 2u] << 4 | (uint32_t)(c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
        }
        sx_packet(b[0] | b[1] << 8 | b[2] << 16 | b[3] << 24, what[2] == 't' ? 2 : 1);
        *got = 1;
    }
    else if (!strcmp(what, "inheld")) {
        *got = 0;
        for (i = 0; i < NACT; i++)
            *got += act[i].orig >= 0 && act[i].src == 1u;
    } else if (!strcmp(what, "arpsteps"))
        *got = (int)arp_steps;
    else if (!strcmp(what, "arpnote"))
        *got = arp_note;
    else if (!strcmp(what, "note") || !strcmp(what, "high") || !strcmp(what, "voices")) {
        int low = -1, high = -1, n = 0;      /* the lowest and highest held note (-1 none); how many are held */
        for (i = 0; i < 128u; i++)
            if (snd_gate[i >> 5] >> (i & 31u) & 1u) {
                n++;
                if (low < 0)
                    low = (int)i;
                high = (int)i;
            }
        *got = !strcmp(what, "note") ? low : !strcmp(what, "high") ? high : n;
    } else
        return 0;
    return 1;
}
#endif

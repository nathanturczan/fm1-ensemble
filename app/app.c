/* Ensemble follower for the M-VAVE FM-1, on fm1-base.
 *
 * The FM-1 follows a host's harmonic state (scale, chord, tempo) and maps its 27 keys onto it, so every key is a
 * note of the current harmony. The state arrives as MIDI on any input (USB, Bluetooth, the TRS jack): see
 * docs/PROTOCOL.md. Part of the unity build (device/unity.c, host/plat_host.c): gfx.c and announce.c are in scope. */
#include "fastmath.h"

/* ------------------------------------------------------- harmonic state --- */
/* Control changes on MIDI channel 16 (docs/PROTOCOL.md): eight values, then a commit carrying their checksum.
 * Pitch-class sets are 12-bit masks, bit 0 = C. */
#define HS_STATUS 0xBFu
#define HS_CC_FIRST 102u                 /* 102..109: the eight values; 110: commit */
#define HS_CC_NAME 111u                  /* a character of the chord's name, in order (optional) */
#define HS_NAME_MAX 20u
#define HS_CC_COMMIT 110u
enum { HS_SCALE_LO, HS_SCALE_HI, HS_SCALE_ROOT, HS_CHORD_LO, HS_CHORD_HI, HS_CHORD_ROOT, HS_BPM_HI, HS_BPM_LO, HS_N };

static volatile uint16_t hs_scale = 0xAB5u;   /* C diatonic until a host says otherwise */
static volatile uint16_t hs_chord;            /* 0: no chord */
static volatile uint8_t hs_sroot, hs_croot;
static volatile uint16_t hs_bpm10 = 1200u;    /* tenths of a beat a minute */
static volatile uint32_t hs_seq, hs_bad;      /* states taken; commits refused */
static uint8_t hs_rx[HS_N], hs_have;
static char hs_name_rx[HS_NAME_MAX + 1u];
static uint32_t hs_name_n;
static volatile char hs_cname[HS_NAME_MAX + 1u];   /* the chord's name as the host writes it; empty: none sent */

static void hs_cc(uint32_t cc, uint32_t v)   /* audio interrupt */
{
    uint32_t i, sum = 0;
    if (cc >= HS_CC_FIRST && cc < HS_CC_FIRST + HS_N) {
        hs_rx[cc - HS_CC_FIRST] = (uint8_t)v;
        hs_have |= (uint8_t)(1u << (cc - HS_CC_FIRST));
        return;
    }
    if (cc == HS_CC_NAME) {
        if (hs_name_n < HS_NAME_MAX && v >= 32u)
            hs_name_rx[hs_name_n++] = (char)v;
        return;
    }
    if (cc != HS_CC_COMMIT)
        return;
    for (i = 0; i < HS_N; i++)
        sum ^= hs_rx[i];
    for (i = 0; i < hs_name_n; i++)
        sum ^= (uint8_t)hs_name_rx[i];
    if (hs_have == 0xFFu && sum == v && hs_rx[HS_SCALE_HI] < 32u && hs_rx[HS_CHORD_HI] < 32u
        && hs_rx[HS_SCALE_ROOT] < 12u) {
        uint32_t bpm = (uint32_t)hs_rx[HS_BPM_HI] << 7 | hs_rx[HS_BPM_LO];
        hs_scale = (uint16_t)(hs_rx[HS_SCALE_LO] | hs_rx[HS_SCALE_HI] << 7);
        hs_chord = (uint16_t)(hs_rx[HS_CHORD_LO] | hs_rx[HS_CHORD_HI] << 7);
        hs_sroot = hs_rx[HS_SCALE_ROOT];
        hs_croot = (uint8_t)(hs_rx[HS_CHORD_ROOT] < 12u ? hs_rx[HS_CHORD_ROOT] : 0u);
        if (bpm)                             /* 0: the tempo stays as it is */
            hs_bpm10 = (uint16_t)bpm;
        for (i = 0; i < hs_name_n; i++)
            hs_cname[i] = hs_name_rx[i];
        hs_cname[i] = 0;
        hs_seq++;
    } else {
        hs_bad++;
    }
    hs_have = 0;
    hs_name_n = 0;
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

/* ---------------------------------------------------------- key mapping --- */
enum { MODE_SNAP, MODE_SCALE, MODE_CHORD, MODE_N };
static const char *const MODE_NAME[MODE_N] = {"SNAP", "SCALE", "CHORD"};

static int32_t snap_note(int32_t n, uint32_t mask)   /* the nearest note of the set; a tie goes down */
{
    int32_t d;
    if (!(mask & 0xFFFu))
        return n;
    for (d = 0; d < 7; d++) {
        if (mask >> ((n - d) % 12) & 1u)
            return n - d;
        if (mask >> ((n + d) % 12) & 1u)
            return n + d;
    }
    return n;
}

static int32_t nth_note(int32_t base, uint32_t k, uint32_t mask)   /* the k-th note of the set at or above base */
{
    int32_t n = base;
    if (!(mask & 0xFFFu))
        return base + (int32_t)k;
    for (;;) {
        if (mask >> (n % 12) & 1u) {
            if (!k--)
                return n;
        }
        n++;
    }
}

/* --------------------------------------------------------------- voices --- */
/* FM pairs (a sine carrier, a sine modulator at the same pitch whose depth follows the level). Notes reach the audio
 * interrupt through a ring: the main loop (the keys) writes, the interrupt reads; MIDI in is already there. */
#define NVOICE 6
typedef struct {
    int32_t note;                        /* -1 free */
    uint8_t gate;
    uint32_t age;
    float inc, phase, mphase, level, vel;
} voice_t;
static voice_t voice[NVOICE];
static uint32_t voice_age;
static float gain_now;

#define EVQ 32u
static volatile uint32_t ev_w, ev_r;
static uint16_t ev_q[EVQ];               /* note | vel << 8; vel 0 = off */

static void ev_push(int32_t note, uint32_t vel)   /* main loop */
{
    if (note < 0 || note > 127 || ev_w - ev_r >= EVQ)
        return;
    ev_q[ev_w % EVQ] = (uint16_t)((uint32_t)note | vel << 8);
    ev_w++;
}

static void voice_on(int32_t note, uint32_t vel)   /* audio interrupt */
{
    uint32_t i, pick = 0, best = 0xFFFFFFFFu;
    for (i = 0; i < NVOICE; i++) {       /* the same note again, else a released voice, else the oldest */
        uint32_t score = voice[i].note == note ? 0u : !voice[i].gate ? 1u + (voice[i].age >> 1) : 0x80000000u + (voice[i].age >> 1);
        if (score < best) {
            best = score;
            pick = i;
        }
    }
    voice[pick].note = note;
    voice[pick].gate = 1;
    voice[pick].age = ++voice_age;
    voice[pick].vel = (float)vel / 127.0f;
    voice[pick].inc = 440.0f * fm_exp2f((float)(note - 69) / 12.0f) / 44100.0f;
}

static void voice_off(int32_t note)
{
    uint32_t i;
    for (i = 0; i < NVOICE; i++)
        if (voice[i].note == note)
            voice[i].gate = 0;
}

/* ------------------------------------------------------------------ arp --- */
/* ARP: the held keys' notes one at a time, upward, a sixteenth each at the host's tempo. The main loop keeps the
 * held notes in one of two lists and points at the finished one; the audio interrupt counts frames and steps. */
#define ARP_MAX NKEYS
static uint8_t arp_list[2][ARP_MAX], arp_len[2];
static volatile uint8_t arp_cur, arp_on;
static uint32_t arp_frames, arp_idx, arp_steps;
static int32_t arp_note = -1;                /* the step sounding now */

static void arp_set(const uint8_t *notes, uint32_t n)   /* main loop: ascending notes */
{
    uint32_t i, w = !arp_cur;
    for (i = 0; i < n && i < ARP_MAX; i++)
        arp_list[w][i] = notes[i];
    arp_len[w] = (uint8_t)i;
    arp_cur = (uint8_t)w;
}

static void arp_stop(void)                   /* audio interrupt */
{
    if (arp_note >= 0) {
        voice_off(arp_note);
        plat_midi_send(0x08u | 0x80u << 8 | (uint32_t)arp_note << 16, TO_USB | TO_BLE);
        arp_note = -1;
    }
}

static void arp_run(uint32_t n)              /* audio interrupt: n frames pass */
{
    uint32_t step = 44100u * 150u / (hs_bpm10 ? hs_bpm10 : 1200u);   /* frames a sixteenth: 60 s * 10 / (bpm10 * 4) */
    uint32_t cur = arp_cur, len = arp_len[cur];
    if (!arp_on || !len) {
        arp_stop();
        arp_frames = step;                   /* the next key held starts at once */
        arp_idx = 0;
        return;
    }
    arp_frames += n;
    if (arp_note >= 0 && arp_frames >= step / 2u)
        arp_stop();
    if (arp_frames >= step) {
        arp_frames -= step;
        if (arp_frames >= step)
            arp_frames = 0;
        arp_stop();
        arp_note = arp_list[cur][arp_idx % len];
        arp_idx = (arp_idx + 1u) % len;
        arp_steps++;
        voice_on(arp_note, 100);
        plat_midi_send(0x09u | 0x90u << 8 | (uint32_t)arp_note << 16 | 100u << 24, TO_USB | TO_BLE);
    }
}

static void midi_in(void)                /* audio interrupt */
{
    uint32_t pkt;
    int port;
    while (ev_r != ev_w) {
        uint32_t e = ev_q[ev_r % EVQ];
        ev_r++;
        if (e >> 8)
            voice_on((int32_t)(e & 0x7Fu), e >> 8);
        else
            voice_off((int32_t)(e & 0x7Fu));
    }
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = (pkt >> 24) & 0x7Fu;
        if (st == HS_STATUS)
            hs_cc(d1, d2);
        else if ((st & 0xF0u) == 0x90u && d2)
            voice_on((int32_t)d1, d2);
        else if ((st & 0xF0u) == 0x80u || (st & 0xF0u) == 0x90u)
            voice_off((int32_t)d1);
    }
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    uint32_t i, v;
    float gain = (float)master_q12 / 4096.0f * 8300000.0f;
    midi_in();
    arp_run(n);
    for (i = 0; i < n; i++) {
        float s = 0.0f;
        for (v = 0; v < NVOICE; v++) {
            voice_t *o = &voice[v];
            float target = o->gate ? 0.15f * o->vel : 0.0f;
            if (o->note < 0)
                continue;
            o->level += (target - o->level) * (o->gate ? 0.004f : 0.0003f);   /* ~6 ms on, ~75 ms off */
            o->phase += o->inc;
            if (o->phase >= 1.0f)
                o->phase -= 1.0f;
            o->mphase += o->inc;
            if (o->mphase >= 1.0f)
                o->mphase -= 1.0f;
            s += o->level * fm_sinf(o->phase * 6.2831853f + 9.0f * o->level * fm_sinf(o->mphase * 6.2831853f));
            if (!o->gate && o->level < 0.0001f) {
                o->note = -1;
                o->level = 0.0f;
            }
        }
        gain_now += (gain - gain_now) * 0.004f;
        s *= gain_now;
        lr[2 * i] = (int32_t)s;
        lr[2 * i + 1] = (int32_t)s;
    }
}

void app_panic(void)
{
    uint32_t i;
    for (i = 0; i < NVOICE; i++) {
        voice[i].note = -1;
        voice[i].gate = 0;
        voice[i].level = 0.0f;
    }
}

/* --------------------------------------------------------------- settings --- */
#define SET_MAGIC 0x454E5331u            /* "ENS1" */
typedef struct {
    uint32_t magic;
    int8_t octave;                       /* -2 .. +2 */
    uint8_t mode;                        /* MODE_* */
    uint8_t ble_off;
    uint8_t rsv[1];
} settings_t;
static settings_t set;
static uint8_t set_dirty;

static void settings_defaults(void)
{
    set.magic = SET_MAGIC;
    set.octave = 0;
    set.mode = MODE_SNAP;
    set.ble_off = 0;
}

void app_init(void)
{
    uint32_t i;
    for (i = 0; i < NVOICE; i++)
        voice[i].note = -1;
    if (plat_store_load(OBJ_SETTINGS, &set, sizeof set) != (int)sizeof set || set.magic != SET_MAGIC
        || set.octave < -2 || set.octave > 2 || set.mode >= MODE_N || set.ble_off > 1u)
        settings_defaults();
}

int ens_ble_off(void) { return set.ble_off; }

/* --------------------------------------------------------------------- UI --- */
static struct {
    char msg[2][24];
    uint32_t msg_until;
    uint32_t keys, btn;
    int8_t key_note[NKEYS];              /* the note each held key started: its note off */
    uint32_t rec_t;
    uint32_t seq;                        /* the harmonic state drawn */
    uint32_t arp_seq;                    /* the harmonic state the arp's notes were taken in */
    uint32_t held_seq;                   /* the harmonic state the held keys' notes were taken in */
    uint8_t key_vel[NKEYS];              /* the velocity each held key was struck with */
    uint8_t redraw;
} ui;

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

void app_say(const char *a, const char *b)
{
    uint32_t i;
    char t[48];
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
}

static void chord_name_text(char *t)     /* the chord's name as the host sent it ("G m7"), or empty */
{
    uint32_t i;
    for (i = 0; i < HS_NAME_MAX && hs_cname[i]; i++)
        t[i] = hs_cname[i];
    t[i] = 0;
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

static int32_t key_note(uint32_t k)      /* the note key k plays now (key 0 is F3, MIDI 53) */
{
    int32_t base = 53 + 12 * set.octave;
    uint32_t chord = hs_chord ? hs_chord : hs_scale;
    int32_t n = set.mode == MODE_SCALE ? nth_note(base, k, hs_scale)
              : set.mode == MODE_CHORD ? nth_note(base, k, chord)
              : snap_note(base + (int32_t)k, hs_scale);
    return clamp(n, 0, 127);
}

static void keys_release(void)           /* before the octave or the mode changes: every held key's note off */
{
    uint32_t k;
    for (k = 0; k < NKEYS; k++)
        if ((ui.keys >> k & 1u) && ui.key_note[k] >= 0) {
            if (!arp_on) {
                ev_push(ui.key_note[k], 0);
                plat_midi_send(0x08u | 0x80u << 8 | (uint32_t)ui.key_note[k] << 16, TO_USB | TO_BLE);
            }
            ui.key_note[k] = -1;
        }
}

static void lights(uint32_t btn, uint32_t keys)
{
    uint32_t k, dim = 0, mid = 0, lit = btn | (set_dirty ? 1u << B_SAVE : 0u) | (arp_on ? 1u << B_ARP : 0u);
    uint32_t beat_ms = 600000u / (hs_bpm10 ? hs_bpm10 : 1200u);
    for (k = 0; k < NKEYS; k++) {
        uint32_t pc = (uint32_t)key_note(k) % 12u;
        if (set.mode == MODE_SNAP) {         /* the keys of the scale glow; the chord's are brighter */
            if ((53u + k) % 12u == pc)
                dim |= 1u << k;
            if (hs_chord >> ((53u + k) % 12u) & 1u)
                mid |= 1u << k;
        } else if (pc == (set.mode == MODE_CHORD && hs_chord ? hs_croot : hs_sroot)) {
            mid |= 1u << k;                  /* every key is in the set: the roots show where it is */
        }
    }
    if (plat_ms() % beat_ms < 60u)           /* PLAY's green light on the beat (free-running: no sync yet) */
        lit |= LED_PLAY_GREEN;
    plat_lights(lit, keys, 0, dim, 1);
    plat_lights_mid(0, mid);
}

static void input(void)
{
    uint32_t keys, btn = plat_buttons(), k;
    int32_t e;
    touch_poll();
    keys = touch_keys();
    for (k = 0; k < NKEYS; k++) {
        uint32_t bit = 1u << k;
        if ((keys & bit) && !(ui.keys & bit)) {
            uint32_t v = touch_vel(k);
            int32_t note = key_note(k);
            if (!v)
                v = 1;
            ui.key_note[k] = (int8_t)note;
            ui.key_vel[k] = (uint8_t)v;
            if (!arp_on) {
                ev_push(note, v);
                plat_midi_send(0x09u | 0x90u << 8 | (uint32_t)note << 16 | v << 24, TO_USB | TO_BLE);
            }
        } else if (!(keys & bit) && (ui.keys & bit) && ui.key_note[k] >= 0) {
            if (!arp_on) {
                ev_push(ui.key_note[k], 0);
                plat_midi_send(0x08u | 0x80u << 8 | (uint32_t)ui.key_note[k] << 16, TO_USB | TO_BLE);
            }
            ui.key_note[k] = -1;
        }
    }
    if (hs_seq != ui.held_seq) {             /* the harmony moved under held keys: each one is corrected now, as
                                              * Tonalign does (its old note ends, the note it maps to begins) */
        ui.held_seq = hs_seq;
        for (k = 0; k < NKEYS && !arp_on; k++) {
            int32_t note;
            if (!(keys >> k & 1u) || ui.key_note[k] < 0 || (note = key_note(k)) == ui.key_note[k])
                continue;
            ev_push(ui.key_note[k], 0);
            plat_midi_send(0x08u | 0x80u << 8 | (uint32_t)ui.key_note[k] << 16, TO_USB | TO_BLE);
            ui.key_note[k] = (int8_t)note;
            ev_push(note, ui.key_vel[k]);
            plat_midi_send(0x09u | 0x90u << 8 | (uint32_t)note << 16 | (uint32_t)ui.key_vel[k] << 24, TO_USB | TO_BLE);
        }
    }
    if (arp_on && (keys != ui.keys || hs_seq != ui.arp_seq)) {   /* the held keys, as the harmony has them now */
        uint8_t held[NKEYS];
        uint32_t n = 0, j;
        for (k = 0; k < NKEYS; k++)
            if (keys >> k & 1u) {
                uint8_t note = (uint8_t)key_note(k);
                for (j = n; j > 0 && held[j - 1] > note; j--)
                    held[j] = held[j - 1];
                held[j] = note;
                n++;
            }
        arp_set(held, n);
        ui.arp_seq = hs_seq;
    }
    for (k = 0; k < NB; k++) {
        uint32_t bit = 1u << k;
        if (!(btn & bit) || (ui.btn & bit))
            continue;
        if (k == B_OCTDN || k == B_OCTUP) {
            int32_t o = clamp(set.octave + (k == B_OCTUP ? 1 : -1), -2, 2);
            if (o != set.octave) {
                char t[4];
                keys_release();
                set.octave = (int8_t)o;
                set_dirty = 1;
                t[0] = o < 0 ? '-' : '+';
                t[1] = (char)('0' + (o < 0 ? -o : o));
                t[2] = 0;
                app_say("OCTAVE", t);
            }
        } else if (k == B_ARP) {
            keys_release();
            arp_set(0, 0);
            arp_on = (uint8_t)!arp_on;
            ui.keys = 0;                     /* keys already held are taken up again in the new way */
            app_say("ARP", arp_on ? "ON" : "OFF");
        } else if (k == B_REC && FM1B_BLE) {
            ui.rec_t = plat_ms();
        } else if (k == B_SAVE) {
            if (plat_store_save(OBJ_SETTINGS, &set, sizeof set) == 0) {
                set_dirty = 0;
                app_say("SAVED", "");
            } else {
                app_say("SAVE", "FAILED");
            }
        }
    }
    if (FM1B_BLE && ui.rec_t) {              /* REC held a second: Bluetooth off or on */
        if (!(btn >> B_REC & 1u)) {
            ui.rec_t = 0;
        } else if (plat_ms() - ui.rec_t >= 1000u) {
            ui.rec_t = 0;
            set.ble_off = (uint8_t)!set.ble_off;
            set_dirty = 1;
            plat_ble_enable(!set.ble_off);
            app_say("BLUETOOTH", set.ble_off ? "OFF" : "ON");
        }
    }
    for (k = 0; k < NE; k++) {
        if ((e = plat_enc((int)k)) == 0)
            continue;
        if (k == EN_PRESET) {                /* PRESET: how the keys map onto the harmony */
            keys_release();
            set.mode = (uint8_t)(((int32_t)set.mode + (e > 0 ? 1 : MODE_N - 1)) % MODE_N);
            set_dirty = 1;
            app_say("KEYS", MODE_NAME[set.mode]);
        }
    }
    if (keys != ui.keys || btn != ui.btn)
        ui.redraw = 1;
    ui.keys = keys;
    ui.btn = btn;
    lights(btn, keys);
}

void app_input_only(void) { input(); }

static void draw(void)
{
    char t[40];
    uint32_t i;
    static const uint8_t WK[16] = PLAT_WHITE_KEYS, BK[11] = PLAT_BLACK_KEYS;
    static const uint8_t AT[11] = {0, 1, 2, 4, 5, 7, 8, 9, 11, 12, 14};   /* the white key each black key follows */
    cv_begin(240, 32, C_BLACK);
    if (plat_ms() < ui.msg_until) {
        int32_t x = cv_text(10, 6, &FONT_B, ui.msg[0], C_WHITE);
        cv_text(x + 8, 6, &FONT_B, ui.msg[1], C_HI);
    } else {
        int32_t x = cv_text(10, 6, &FONT_B, APP_NAME, C_WHITE);
        if (FM1B_BLE)
            cv_text(x + 8, 10, &FONT_XS, "BLE", plat_ble_connected() ? C_HI : C_DIM);
        cv_text(196, 10, &FONT_XS, hs_seq ? "HOST" : "SOLO", hs_seq ? C_HI : C_DIM);
    }
    cv_blit(0, 0);
    cv_begin(240, 144, C_BLACK);
    cv_text(10, 4, &FONT_XS, "SCALE", C_GRAY);
    scale_text(t);
    cv_text(10, 18, &FONT_B, t, C_HI);
    cv_text(10, 50, &FONT_XS, "CHORD", C_GRAY);
    chord_name_text(t);
    if (t[0]) {                              /* the name large, its notes small beside the label */
        cv_text(10, 64, &FONT_B, t, C_WHITE);
        chord_text(t);
        cv_text(60, 50, &FONT_XS, t, C_DIM);
    } else {
        chord_text(t);
        cv_text(10, 64, &FONT_B, t, C_WHITE);
    }
    cv_text(10, 96, &FONT_XS, "BPM", C_GRAY);
    bpm_text(t);
    cv_text(10, 110, &FONT_B, t, C_HI);
    cv_text(130, 96, &FONT_XS, "KEYS", C_GRAY);
    cv_text(130, 110, &FONT_B, MODE_NAME[set.mode], C_WHITE);
    cv_blit(0, 36);
    /* the keys: held ones lit, the scale's notes marked */
    cv_begin(240, 60, C_BLACK);
    for (i = 0; i < 27u; i++) {
        uint32_t white = 0, j, k = i;
        int32_t x = 0, y, w, h;
        uint32_t in = hs_scale >> ((53u + k) % 12u) & 1u;
        for (j = 0; j < 16u; j++)
            if (WK[j] == k) {
                white = 1;
                x = 4 + (int32_t)j * 14;
            }
        for (j = 0; j < 11u && !white; j++)
            if (BK[j] == k)
                x = 4 + (int32_t)AT[j] * 14 + 8;
        y = white ? 14 : 0;
        w = white ? 13 : 11;
        h = white ? 14 : 12;
        cv_rect(x, y, w, h, (ui.keys >> k & 1u) ? C_WHITE : in ? C_AMB : C_LINE);
    }
    t[0] = set.octave < 0 ? '-' : '+';
    t[1] = (char)('0' + (set.octave < 0 ? -set.octave : set.octave));
    t[2] = 0;
    cv_text(4, 40, &FONT_XS, "OCT", C_GRAY);
    cv_text(30, 40, &FONT_XS, t, C_HI);
    cv_blit(0, 180);
}

void app_ui_init(void)
{
    uint32_t k;
    for (k = 0; k < NKEYS; k++)
        ui.key_note[k] = -1;
    touch_on(1);
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.redraw = 1;
}

void app_frame(void)
{
    static uint32_t last_ble;
    uint32_t now = plat_ms(), ble = (uint32_t)plat_ble_connected();
    input();
    if (ann_on() && ann_where()) {           /* a screen reader asks: the whole screen */
        char t[96], s[40];
        t[0] = 0;
        text_cat(t, APP_NAME ". SCALE ");
        scale_text(s);
        text_cat(t, s);
        chord_name_text(s);
        if (s[0]) {
            text_cat(t, ". CHORD ");
            text_cat(t, s);
        }
        text_cat(t, ". KEYS ");
        text_cat(t, MODE_NAME[set.mode]);
        ann_say(t, 0, ANN_NOW);
    }
    ann_tick(now);
    if (hs_seq != ui.seq) {
        ui.seq = hs_seq;
        ui.redraw = 1;
    }
    if (ble != last_ble || (ui.msg_until && now >= ui.msg_until)) {
        last_ble = ble;
        if (now >= ui.msg_until)
            ui.msg_until = 0;
        ui.redraw = 1;
    }
    if (ui.redraw) {
        ui.redraw = 0;
        draw();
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
    else if (!strcmp(what, "rxbad"))
        *got = (int)hs_bad;
    else if (!strcmp(what, "mode"))
        *got = set.mode;
    else if (!strcmp(what, "octave"))
        *got = set.octave;
    else if (!strcmp(what, "arp"))
        *got = arp_on;
    else if (!strcmp(what, "arpsteps"))
        *got = (int)arp_steps;
    else if (!strcmp(what, "arpnote"))
        *got = arp_note;
    else if (!strcmp(what, "note") || !strcmp(what, "voices")) {   /* the lowest held note (-1 none); how many held */
        int low = -1, n = 0;
        for (i = 0; i < NVOICE; i++)
            if (voice[i].note >= 0 && voice[i].gate) {
                n++;
                if (low < 0 || voice[i].note < low)
                    low = voice[i].note;
            }
        *got = !strcmp(what, "note") ? low : n;
    } else
        return 0;
    return 1;
}
#endif

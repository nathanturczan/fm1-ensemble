/* SPDX-License-Identifier: MPL-2.0 */
/* Drum voices for the ensemble firmware's accompaniment, written for it in 2026 in the form of saadet's factory
 * voices (eng_fm6_rom.h: OP, OPX, VOICE). They are original: none is taken from a DX7 ROM or anyone's bank. FM has
 * no noise source: the snare's rattle and the hat are operators at inharmonic ratios driven hard with full
 * feedback, which is a metallic buzz and not white noise. Each is played at one note (SA_DRUM_NOTE). */
/* (saadet's macros, as in eng_fm6_rom.h, which undefines them at its end. Copyright (C) 2026 Kerem Kilic) */
#define OP(r1, r2, r3, r4, l1, l2, l3, l4, bp, ld, rd, lc, rc, rs, am, kv, ol, cr, fi, dt) \
    {r1, r2, r3, r4, l1, l2, l3, l4, bp, ld, rd, lc, rc, rs, am, kv, ol, 0, cr, fi, (dt) + 7}
#define OP_OFF OP(99, 99, 99, 99, 99, 99, 99, 0, 39, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0)
#define PEG(r1, r2, r3, r4, l1, l2, l3, l4) {r1, r2, r3, r4}, {l1, l2, l3, l4}
#define PEG_FLAT PEG(99, 99, 99, 99, 50, 50, 50, 50)
#define VOICE(o1, o2, o3, o4, o5, o6, peg, alg, fb, oks, lfo, name) \
    {{o1, o2, o3, o4, o5, o6}, peg, (alg) - 1, fb, oks, lfo, 24, name}
#define LFO(spd, dly, pmd, amd, sync, wave, pms) spd, dly, pmd, amd, sync, wave, pms
#define NO_LFO LFO(35, 0, 0, 0, 1, 0, 0)
static const uint8_t SA_DRUM_NOTE[SA_NDRUM] = {36, 55, 96, 87, 45};
static const fm6_rom_t SA_DRUM_ROM[SA_NDRUM] = {
    /* kick: a sine that falls about an octave and a half in its first moments (the pitch envelope), with a x1
     * modulator's click on the attack */
    VOICE(OP(99, 58, 99, 62, 99, 0, 0, 0, 39, 0, 0, 0, 0, 0, 0, 2, 99, 1, 0, 0),
          OP(99, 90, 99, 80, 99, 0, 0, 0, 39, 0, 0, 0, 0, 0, 0, 3, 76, 1, 0, 0),
          OP_OFF, OP_OFF, OP_OFF, OP_OFF,
          PEG(99, 80, 99, 99, 78, 50, 50, 50), 5, 0, 1, NO_LFO, "KICK      "),
    /* snare: a short drum tone that dips (OP1 under a x1.6 modulator), and two buzzing pairs over it: carriers at
     * x3.3 and x5.1 under modulators at x7.4 and x11.9, the last with full feedback */
    VOICE(OP(99, 70, 99, 70, 99, 0, 0, 0, 39, 0, 0, 0, 0, 0, 0, 3, 96, 1, 0, 0),
          OP(99, 84, 99, 80, 99, 0, 0, 0, 39, 0, 0, 0, 0, 0, 0, 2, 70, 1, 60, 0),
          OP(99, 64, 99, 64, 99, 0, 0, 0, 39, 0, 0, 0, 0, 0, 0, 3, 90, 3, 10, 0),
          OP(99, 60, 99, 64, 99, 0, 0, 0, 39, 0, 0, 0, 0, 0, 0, 1, 99, 7, 6, 5),
          OP(99, 66, 99, 66, 99, 0, 0, 0, 39, 0, 0, 0, 0, 0, 0, 3, 88, 5, 2, -4),
          OP(99, 60, 99, 66, 99, 0, 0, 0, 39, 0, 0, 0, 0, 0, 0, 1, 99, 11, 8, 7),
          PEG(99, 86, 99, 99, 62, 50, 50, 50), 5, 7, 1, NO_LFO, "SNARE     "),
    /* closed hat: three high inharmonic pairs, every modulator at full level, gone in a few hundredths of a second */
    VOICE(OP(99, 82, 99, 82, 99, 0, 0, 0, 39, 0, 0, 0, 0, 0, 0, 2, 92, 5, 17, 0),
          OP(99, 70, 99, 82, 99, 0, 0, 0, 39, 0, 0, 0, 0, 0, 0, 0, 99, 13, 41, 6),
          OP(99, 82, 99, 82, 99, 0, 0, 0, 39, 0, 0, 0, 0, 0, 0, 2, 90, 7, 9, -5),
          OP(99, 70, 99, 82, 99, 0, 0, 0, 39, 0, 0, 0, 0, 0, 0, 0, 99, 17, 23, -7),
          OP(99, 84, 99, 84, 99, 0, 0, 0, 39, 0, 0, 0, 0, 0, 0, 2, 88, 9, 31, 3),
          OP(99, 70, 99, 84, 99, 0, 0, 0, 39, 0, 0, 0, 0, 0, 0, 0, 99, 23, 7, 7),
          PEG_FLAT, 5, 7, 1, NO_LFO, "HAT       "),
    /* clave: one sine near 2.5 kHz with a x2.8 modulator's knock on the attack, short */
    VOICE(OP(99, 78, 99, 78, 99, 0, 0, 0, 39, 0, 0, 0, 0, 0, 0, 2, 99, 2, 0, 0),
          OP(99, 92, 99, 90, 99, 0, 0, 0, 39, 0, 0, 0, 0, 0, 0, 2, 66, 2, 40, 0),
          OP_OFF, OP_OFF, OP_OFF, OP_OFF,
          PEG_FLAT, 5, 0, 1, NO_LFO, "CLAVE     "),
    /* tom: the kick's shape higher and longer, a smaller fall */
    VOICE(OP(99, 50, 99, 56, 99, 0, 0, 0, 39, 0, 0, 0, 0, 0, 0, 2, 99, 1, 0, 0),
          OP(99, 86, 99, 80, 99, 0, 0, 0, 39, 0, 0, 0, 0, 0, 0, 3, 70, 1, 0, 0),
          OP_OFF, OP_OFF, OP_OFF, OP_OFF,
          PEG(99, 72, 99, 99, 64, 50, 50, 50), 5, 0, 1, NO_LFO, "TOM       "),
};
#undef OP
#undef OP_OFF
#undef PEG
#undef PEG_FLAT
#undef VOICE
#undef LFO
#undef NO_LFO

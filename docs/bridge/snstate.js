// SPDX-License-Identifier: MPL-2.0
// Copyright (C) 2026 fm1-ensemble contributors
//
// The harmonic state an FM-1 takes over MIDI (docs/PROTOCOL.md), in JavaScript: tools/snstate.py, tools/twelvekey.py,
// and the reading of a room in tools/room_bridge.py (state_of, next_of, slug, the list of ensembles), function for
// function. It must give the same bytes as the Python for the same room: docs/bridge/test/run_node.mjs runs both
// over the same rooms and compares. Change the Python and this together.
//
// Python's arithmetic is kept where it differs from JavaScript's: round() takes a half to the even number, % of a
// negative number is positive, and a value's truth is Python's (an empty list or object is false).

export const STATUS = 0xbf, CC_FIRST = 102, CC_COMMIT = 110, CC_NAME = 111, CC_ROOM = 112;
export const CC_PICK = 113, CC_LIST = 114, CC_LIST_CH = 115, CC_LIST_NAME = 116, CC_LIST_END = 117;
export const CC_TUNE = 20, CC_SCALE_NAME = 44, CC_EXT_CHECK = 45;     // keys bent, the scale's name, their check
export const CC_BEAT = 46, CC_BEAT_END = 51, BEAT_SALT = 0x2a;       // the host's beat: 46..50, its commit
export const CC_NEXT = 52, CC_NEXT_END = 58, NEXT_SALT = 0x15;       // what comes next: 52..57, its commit
export const CC_VOICE = 59, CC_VOICE_END = 60, VOICE_SALT = 0x33, VOICE_MAX = 10;   // the chord's voicing, its check
export const CC_HERE = 61, CC_HERE_END = 65, HERE_SALT = 0x4d;       // from the FM-1: it is there (61..64), its commit
export const HERE_PLAY = 1, HERE_ARP = 2, HERE_NO_ID = 0x40;
export const PLAY_STOPPED = 0, PLAY_PLAYING = 1, PLAY_UNKNOWN = 2;
export const TUNE_ZERO = 8192, TUNE_MAX = 8191;                      // a key's tuning in tenths of a cent, + 8192
export const HALF_FLAT = "<", HALF_SHARP = ">";                      // the quarter-tone signs in ASCII
export const NAME_MAX = 20, LIST_MAX = 12;
export const FEATURED = "la-laptop-orchestra";                       // first in the list, as in Ensemble Jammer
export const PC_NAMES = ["C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"];

const CLASS_PCS = { diatonic: [0, 2, 4, 5, 7, 9, 11], acoustic: [0, 2, 4, 6, 7, 9, 10],
                    harmonic_minor: [0, 2, 3, 5, 7, 8, 11], harmonic_major: [0, 2, 4, 5, 7, 8, 11] };
// The three classes of limited transposition: numbered, with no root.
const LIMITED = { octatonic: [[0, 1, 3, 4, 6, 7, 9, 10], 3], hexatonic: [[0, 1, 4, 5, 8, 9], 4],
                  whole_tone: [[0, 2, 4, 6, 8, 10], 2] };
const ROOT_PC = { c: 0, cs: 1, df: 1, d: 2, ds: 3, ef: 3, e: 4, f: 5, fs: 6, gf: 6, g: 7, gs: 8, af: 8, a: 9, as: 10,
                  bf: 10, b: 11 };

const has = (o, k) => Object.prototype.hasOwnProperty.call(o, k);
const mod = (a, n) => ((a % n) + n) % n;
// isinstance(v, (int, float)): a number, and (as Python has it) true and false too. A number that is not finite
// (NaN, an infinity: a room can hold them) is no number here. The Python never meets one as a number either: the
// room reaches it as JSON, where such a value is the text "NaN" or "Infinity", and text is not a number.
const isNum = (v) => (typeof v === "number" && Number.isFinite(v)) || typeof v === "boolean";
const isStr = (v) => typeof v === "string";

// Python's round(): a half goes to the even number.
export function pyround(x) {
  const f = Math.floor(x), d = x - f;
  if (d < 0.5) return f;
  if (d > 0.5) return f + 1;
  return f % 2 === 0 ? f : f + 1;
}

// Python's truth of a value.
function truthy(v) {
  if (v === null || v === undefined || v === false || v === 0 || v === "") return false;
  if (typeof v === "number" && isNaN(v)) return true;
  if (Array.isArray(v)) return v.length > 0;
  if (typeof v === "object") return Object.keys(v).length > 0;
  return true;
}

// A name in the characters the FM-1 draws: b and # for the accidentals.
export function asciiName(text) {
  let s = String(text);
  for (const [was, now] of [[" \u00bd\u266d", HALF_FLAT], ["\u00bd\u266d", HALF_FLAT], [" \u00bd\u266f", HALF_SHARP],
                            ["\u00bd\u266f", HALF_SHARP], ["\ue280", HALF_FLAT], ["\ue282", HALF_SHARP],
                            ["\ue281", "b" + HALF_FLAT], ["\ue283", "#" + HALF_SHARP], ["\u{1d133}", HALF_FLAT],
                            ["\u{1d132}", HALF_SHARP]])
    s = s.split(was).join(now);
  s = s.split("\u266d").join("b").split("\u266f").join("#");
  let out = "";
  for (const ch of s) {
    const c = ch.codePointAt(0);
    if (c >= 32 && c < 127) out += ch;
  }
  return out.slice(0, NAME_MAX);
}

// A name as a person reads it: the b and # that stand for a flat and a sharp written as the signs (the firmware's
// rule, app/names.h). What goes over the wire stays ASCII.
export function shown(text, chord = true) {
  const t = Array.from(String(text));
  const at = (i) => (i >= 0 && i < t.length ? t[i] : "");
  const inside = (c, set) => c !== "" && set.includes(c);
  const start = (i) => i === 0 || inside(t[i - 1], " /([,-|");
  const note = (i) => start(i) && (inside(t[i], "ABCDEFG") || (chord && inside(t[i], "abcdefg")));
  const out = [];
  t.forEach((c, i) => {
    const sign = c === "b" ? "\u266d" : c === "#" ? "\u266f" : null;
    if (!sign) { out.push(c); return; }
    let j = i;
    while (j > 0 && t[j - 1] === c && !start(j - 1)) j--;
    const after = j > 0 && note(j - 1) && i - j < 2;
    let k = i + 1, ok;
    if (!chord) {
      while (at(k) === c) k++;
      ok = after && k - j <= 2 && (at(k) === "" || inside(at(k), " ,.:;)]!?/-"));
    } else if (c === "#" || after) {
      ok = true;
    } else {
      if (at(k) === "b" && !start(i)) k++;
      const n = at(k);
      ok = n !== "" && (inside(n, "123456789") || inside(n, "IV"));
      if (!ok && n !== "" && inside(n, "iv") && start(i)) {
        while (at(k) !== "" && inside(at(k), "iv")) k++;
        ok = at(k) === "" || inside(at(k), " /)123456789");
      }
    }
    out.push(ok ? sign : c);
  });
  return out.join("");
}

// [pitch classes, root] of one of the 57 scales from its id alone ("ef_acoustic", "octatonic_2"), or null.
export function scaleFromId(id) {
  const s = id || "";
  const k = s.indexOf("_");
  const head = k < 0 ? s : s.slice(0, k), tail = k < 0 ? "" : s.slice(k + 1);
  if (has(ROOT_PC, head) && has(CLASS_PCS, tail))
    return [CLASS_PCS[tail].map((p) => (p + ROOT_PC[head]) % 12).sort((a, b) => a - b), ROOT_PC[head]];
  const r = s.lastIndexOf("_");
  const name = r < 0 ? "" : s.slice(0, r), num = r < 0 ? s : s.slice(r + 1);
  if (has(LIMITED, name) && /^[0-9]+$/.test(num) && +num >= 1 && +num <= LIMITED[name][1]) {
    const t = +num - 1;
    return [LIMITED[name][0].map((p) => (p + t) % 12).sort((a, b) => a - b), t];
  }
  return null;
}

export function maskOf(pcs) {
  let m = 0;
  for (const p of pcs) m |= 1 << mod(Math.trunc(p), 12);
  return m;
}

// ---- the 12-key rule (tools/twelvekey.py) ---------------------------------------------------------------------
// A scale with pitches between the keys still sits on twelve keys: each such pitch takes a key the scale leaves
// free, and that key is retuned by the difference. Pitches are semitones above C, decimals allowed.

const EPS = 1e-6;
const wrap = (x) => (x >= 0 && x < 12 ? x : mod(x, 12));
const roundHalfUp = (x) => Math.floor(x + 0.5);
const offGrid = (p) => Math.abs(p - roundHalfUp(p)) >= 0.01;
let byMask = null;

// The id of the one of the 57 scales whose keys are exactly `mask`, or null.
export function knownScale(mask) {
  if (!byMask) {
    byMask = new Map();
    const names = {};
    for (const k of Object.keys(ROOT_PC)) if (!["df", "ef", "gf", "af", "bf"].includes(k)) names[ROOT_PC[k]] = k;
    const put = (sid) => { const m = maskOf(scaleFromId(sid)[0]); if (!byMask.has(m)) byMask.set(m, sid); };
    for (const cls of Object.keys(CLASS_PCS)) for (let r = 0; r < 12; r++) put(names[r] + "_" + cls);
    for (const cls of Object.keys(LIMITED)) for (let n = 1; n <= LIMITED[cls][1]; n++) put(cls + "_" + n);
  }
  return byMask.has(mask) ? byMask.get(mask) : null;
}

// { mask, offsets[12] in semitones, standIn (a scale id or null), left }. A pitch on the grid keeps its key. Every
// other pitch takes a free key: the key above or below it, and of the choices the first whose keys make one of the
// 57 scales, the key above tried first; no neighbour free: the nearest free key; no free key at all: left out.
export function projection(pitchClasses) {
  const inScale = new Array(12).fill(false), bent = [];
  for (const raw of pitchClasses) {
    const pc = wrap(raw);
    if (!offGrid(pc)) inScale[mod(roundHalfUp(pc), 12)] = true;
    else bent.push(pc);
  }
  const options = bent.map((pc) => {
    const up = Math.ceil(pc), down = Math.floor(pc), opts = [];
    if (!inScale[mod(up, 12)]) opts.push(up);
    if (!inScale[Math.trunc(wrap(down))]) opts.push(down);
    for (let d = 1; d <= 6 && !opts.length; d++) {
      if (!inScale[mod(up + d, 12)]) opts.push(up + d);
      else if (!inScale[Math.trunc(wrap(down - d))]) opts.push(down - d);
    }
    return opts;
  });
  let base = 0;
  for (let k = 0; k < 12; k++) if (inScale[k]) base |= 1 << k;
  const chosen = new Array(bent.length).fill(null);
  let best = null;
  const search = (i, mask) => {
    if (i === bent.length) {
      if (best === null) best = chosen.slice();          // the first valid choice, if no scale fits
      return knownScale(mask) !== null;
    }
    for (const b of options[i]) {
      const key = Math.trunc(wrap(b));
      if (mask & (1 << key)) continue;                   // two bent pitches never share a key
      chosen[i] = b;
      if (search(i + 1, mask | (1 << key))) { best = chosen.slice(); return true; }
    }
    if (!options[i].length) { chosen[i] = null; return search(i + 1, mask); }
    return false;
  };
  search(0, base);
  let mask = base;
  const offsets = new Array(12).fill(0), left = [];
  bent.forEach((pc, i) => {
    const b = best ? best[i] : null;
    if (b === null || b === undefined) { left.push(pc); return; }
    const key = Math.trunc(wrap(b));
    mask |= 1 << key;
    offsets[key] = pc - b;                               // -0.5 / +0.5, or further on a borrowed key
  });
  return { mask, offsets, standIn: knownScale(mask), left };
}

const pcDist = (a, b) => { const d = Math.abs(wrap(a) - wrap(b)); return Math.min(d, 12 - d); };

// A pitch as it sounds in a scale that bends some keys: a pitch the scale does not have, while the scale has a
// pitch off the grid within a quarter tone of it, takes the scale's pitch.
export function fitToScale(pitch, scale) {
  if (scale.some((q) => pcDist(q, pitch) < EPS)) return pitch;
  let best = null;
  for (const q of scale) {
    if (!offGrid(q)) continue;
    const d = pcDist(q, pitch);
    if (d > 0.51) continue;
    if (best === null || d < pcDist(best, pitch) - EPS) best = q;
  }
  if (best === null) return pitch;
  const up = wrap(best - wrap(pitch));
  return pyround((pitch + (up <= 6 ? up : up - 12)) * 1e6) / 1e6;
}

// A chord's pitch classes and root as they sound in the scale: [pitch classes, root]. A scale on the grid changes
// nothing.
export function fitChord(pitchClasses, root, scale) {
  if (!scale.some((q) => offGrid(wrap(q)))) return [pitchClasses.slice(), root];
  const out = [];
  for (const p of pitchClasses.map((q) => wrap(fitToScale(q, scale))).sort((a, b) => a - b))
    if (!out.length || p - out[out.length - 1] > EPS) out.push(p);
  return [out, root !== null && root !== undefined ? wrap(fitToScale(root, scale)) : null];
}

// The key a pitch sounds on once the scale is projected: its own key if it is on the grid, else the key the scale
// bent to it, else null.
export function keyOf(pitch, offsets, mask) {
  const pc = wrap(pitch);
  if (!offGrid(pc)) return mod(roundHalfUp(pc), 12);
  for (let k = 0; k < 12; k++)
    if ((mask >> k) & 1 && offsets[k] && Math.abs(wrap(k + offsets[k]) - pc) < 0.01) return k;
  return null;
}

// A key's bend in tenths of a cent, from semitones (-0.5 is a quarter tone flat: -500).
export function tenths(semitones) {
  return Math.max(-TUNE_MAX, Math.min(TUNE_MAX, pyround(semitones * 1000)));
}

// ---- the messages (tools/snstate.py): each a list of [status, controller, value] --------------------------------

const codes = (s) => Array.from(s).map((c) => c.charCodeAt(0));

// What goes before a state's own when a key is bent or the scale has a name of its own.
export function encodeExt(tuning, scaleName) {
  const out = [];
  if (tuning && tuning.some((t) => t))
    for (let k = 0; k < 12; k++) {
      const v = TUNE_ZERO + tuning[k];
      out.push([STATUS, CC_TUNE + 2 * k, v >> 7], [STATUS, CC_TUNE + 2 * k + 1, v & 0x7f]);
    }
  for (const c of codes(asciiName(scaleName || ""))) out.push([STATUS, CC_SCALE_NAME, c]);
  if (!out.length) return [];
  let check = 0;
  for (const m of out) check ^= m[2];
  out.push([STATUS, CC_EXT_CHECK, check & 0x7f]);
  return out;
}

// A chord's voicing as it can be sent, lowest first, or null: one to VOICE_MAX whole MIDI notes, every one a key of
// the chord (so a voicing with a bent note, or of another chord, is not sent).
export function voicingOf(notes, chordMask) {
  if (!Array.isArray(notes) || !notes.length || notes.length > VOICE_MAX) return null;
  for (const n of notes)
    if (typeof n !== "number" || n !== Math.trunc(n) || n < 0 || n > 127 || !((chordMask >> (n % 12)) & 1)) return null;
  return notes.slice().sort((a, b) => a - b);
}

// What carries the chord's voicing, to go before the state's commit: a note each, then the XOR of the notes, of how
// many there are, and of VOICE_SALT.
export function encodeVoicing(voicing) {
  if (!voicing || !voicing.length) return [];
  let check = VOICE_SALT ^ voicing.length;
  for (const n of voicing) check ^= n;
  return voicing.map((n) => [STATUS, CC_VOICE, n]).concat([[STATUS, CC_VOICE_END, check & 0x7f]]);
}

// One state: the bent keys and the scale's name if there are any, the chord's voicing if there is one, the eight
// values, the chord's name, the ensemble's name, the commit.
export function encode(scaleMask, scaleRoot, chordMask = 0, chordRoot = 0, bpm = null, name = "", room = "",
                       tuning = null, scaleName = "", voicing = null) {
  const bpm10 = typeof bpm === "number" && bpm > 0 ? Math.max(1, Math.min(16383, pyround(Math.min(bpm, 2000) * 10))) : 0;
  const vals = [scaleMask & 0x7f, scaleMask >> 7, mod(scaleRoot, 12), chordMask & 0x7f, chordMask >> 7,
                mod(chordRoot, 12), bpm10 >> 7, bpm10 & 0x7f];
  const chars = codes(asciiName(name || "")), rchars = codes(asciiName(room || ""));
  let check = 0;
  for (const v of vals.concat(chars, rchars)) check ^= v;
  return encodeExt(tuning, scaleName).concat(encodeVoicing(voicingOf(voicing, chordMask)), vals.map((v, i) => [STATUS, CC_FIRST + i, v]),
    chars.map((c) => [STATUS, CC_NAME, c]), rchars.map((c) => [STATUS, CC_ROOM, c]), [[STATUS, CC_COMMIT, check]]);
}

// Where the host is in its bar, now: `beat` in beats of the time signature's lower number, from 0 at the bar line.
export function encodeBeat(num = 0, den = 0, play = PLAY_UNKNOWN, beat = 0) {
  num = Math.max(0, Math.min(32, Math.trunc(num)));
  den = [2, 4, 8, 16].includes(Math.trunc(den)) ? Math.trunc(den) : 0;
  const per = num || 1;
  beat = +beat % per;
  if (beat < 0) beat += per;                             // (Python's %: never negative)
  let whole = Math.trunc(beat), frac = pyround((beat - Math.trunc(beat)) * 128);
  if (frac === 128) { whole = num ? (whole + 1) % num : 0; frac = 0; }
  const vals = [num, num ? den : 0, [0, 1, 2].includes(Math.trunc(play)) ? Math.trunc(play) : PLAY_UNKNOWN, whole, frac];
  let check = BEAT_SALT;
  for (const v of vals) check ^= v;
  return vals.map((v, i) => [STATUS, CC_BEAT + i, v]).concat([[STATUS, CC_BEAT_END, check]]);
}

// What harmony comes next, as keys. Both sets empty: nothing is next.
export function encodeNext(scaleMask = 0, scaleRoot = 0, chordMask = 0, chordRoot = 0) {
  const vals = [scaleMask & 0x7f, scaleMask >> 7, mod(scaleRoot, 12), chordMask & 0x7f, chordMask >> 7, mod(chordRoot, 12)];
  let check = NEXT_SALT;
  for (const v of vals) check ^= v;
  return vals.map((v, i) => [STATUS, CC_NEXT + i, v]).concat([[STATUS, CC_NEXT_END, check]]);
}

// A list of ensembles to choose from (at most LIST_MAX), `current` the index of the one followed now.
export function encodeList(names, current = null) {
  const out = [[STATUS, CC_LIST, Math.min(names.length, LIST_MAX)]];
  names.slice(0, LIST_MAX).map(asciiName).forEach((n, i) => {
    for (const c of codes(n)) out.push([STATUS, CC_LIST_CH, c]);
    out.push([STATUS, CC_LIST_NAME, i === current ? 1 : 0]);
  });
  let check = 0;
  for (const m of out) check ^= m[2];
  out.push([STATUS, CC_LIST_END, check & 0x7f]);
  return out;
}

// What an FM-1 sends to say it is there (the tests make these; a host only reads them): its four hex digits as a
// number, or null for an FM-1 with no ID.
export function encodeHere(devId, flags = 0) {
  if (devId === null || devId === undefined) { devId = 0; flags |= HERE_NO_ID; }
  const vals = [(devId >> 14) & 3, (devId >> 7) & 0x7f, devId & 0x7f, flags & 0x7f];
  let check = HERE_SALT;
  for (const v of vals) check ^= v;
  return vals.map((v, i) => [STATUS, CC_HERE + i, v]).concat([[STATUS, CC_HERE_END, check]]);
}

// The FM-1s that say they are there, from the control changes they send back (docs/PROTOCOL.md "Who is there").
// feed() takes one control change with where it came from and the time in seconds; it and gone() return lines to
// show: an FM-1 seen for the first time, one that changed what it does, one not heard for `quiet` seconds.
export class Here {
  constructor() { this.rx = new Map(); this.seen = new Map(); this.quiet = 20; }   // seen: name -> [heard, flags, source]
  static doing(flags) {
    return [[HERE_PLAY, "PLAY running"], [HERE_ARP, "arp on"]].filter(([bit]) => flags & bit).map(([, w]) => w).join(", ");
  }
  feed(source, cc, value, now) {
    if (cc >= CC_HERE && cc < CC_HERE_END) {
      if (!this.rx.has(source)) this.rx.set(source, new Map());
      this.rx.get(source).set(cc - CC_HERE, value);
      return [];
    }
    if (cc !== CC_HERE_END) return [];
    const vals = this.rx.get(source) || new Map();
    this.rx.delete(source);
    let check = HERE_SALT;
    for (let i = 0; i < 4; i++) check ^= vals.get(i) || 0;
    if (vals.size !== 4 || check !== value || vals.get(0) > 3) return [];
    const flags = vals.get(3);
    const name = flags & HERE_NO_ID ? "an FM-1 with no ID"
      : "FM1-" + ((vals.get(0) << 14) | (vals.get(1) << 7) | vals.get(2)).toString(16).toUpperCase().padStart(4, "0");
    const was = this.seen.get(name);
    this.seen.set(name, [now, flags, source]);
    if (!was) return [`${name} is there (${source})${Here.doing(flags) ? ": " + Here.doing(flags) : ""}`];
    if (was[1] !== flags) return [`${name}: ${Here.doing(flags) || "playing by hand"}`];
    return [];
  }
  gone(now) {
    const out = [];
    for (const [name, [at]] of Array.from(this.seen))
      if (now - at >= this.quiet) { this.seen.delete(name); out.push(name + " went quiet"); }
    return out;
  }
  names() { return Array.from(this.seen.keys()).sort(); }
}

// ---- reading a room (tools/room_bridge.py) ---------------------------------------------------------------------

const numbers = (pcs) => (Array.isArray(pcs) ? pcs : []).filter((p) => typeof p === "number" && Number.isFinite(p));
const get = (o, k) => (o && typeof o === "object" && has(o, k) ? o[k] : undefined);
const gnum = (x) => String(+x.toPrecision(6));           // Python's "%g", for the numbers a room holds

// [scale mask, scale root, chord mask, chord root, bpm, chord name, tuning or null, scale name, words, voicing] from a
// room's fields, or null. The bridge in Python can also fill an older room that carries ids only from Ensemble
// Jammer's tables; this page has no tables, as the Python has none when that project is not beside it.
export function stateOf(data) {
  const sid = get(data, "scaleData"), cid = get(data, "chordData");
  const si = truthy(get(data, "scaleInfo")) ? data.scaleInfo : {}, ci = truthy(get(data, "chordInfo")) ? data.chordInfo : {};
  const known = isStr(sid) ? scaleFromId(sid) : null;
  let pcs, root, sname = "";
  if (truthy(get(si, "pitchClasses"))) {
    pcs = numbers(si.pitchClasses);
    root = truthy(get(si, "root")) ? si.root : 0;
  } else if (known) {
    [pcs, root] = known;
  } else {
    return null;
  }
  const pr = projection(pcs);
  const tuning = pr.offsets.map(tenths), bent = tuning.some((t) => t);
  let left = pr.left.slice();
  if (isStr(get(si, "name")) && (bent || pr.standIn === null)) sname = asciiName(si.name);   // the host's own scale
  root = isNum(root) ? keyOf(+root, pr.offsets, pr.mask) : 0;
  let cm = 0, cr = 0, name = "", voicing = null;
  if (truthy(get(ci, "pitchClasses")) || truthy(get(ci, "voicing"))) {
    const named = isNum(get(ci, "root"));
    const [cp, croot] = fitChord(numbers(truthy(get(ci, "pitchClasses")) ? ci.pitchClasses : ci.voicing),
                                 named ? +ci.root : null, pcs);
    const all = cp.map((p) => keyOf(p, pr.offsets, pr.mask));
    left = left.concat(cp.filter((p, i) => all[i] === null));
    const keys = all.filter((k) => k !== null);
    cm = maskOf(keys);
    cr = named ? keyOf(croot, pr.offsets, pr.mask) : null;
    if (cr === null) cr = keys.length ? keys[0] : 0;
    let n = get(ci, "name");
    if (isStr(n) && n.startsWith("_"))                   // "_m7-42": the type and a voicing's number, no root
      n = (named ? PC_NAMES[mod(cr, 12)] + " " : "") + n.slice(1).replace(/-\p{Nd}+(?=\n?$)/u, "");
    name = isStr(n) ? asciiName(n) : "";
    voicing = truthy(get(ci, "voicing")) ? ci.voicing : null;
  }
  // the chord's voicing: the pitches the host holds it at, sent only when every note is a whole key of the chord
  voicing = bent ? null : voicingOf(voicing, cm);
  const bpm = isNum(get(data, "bpm")) ? +data.bpm : null;
  let words = [sid === undefined ? null : sid, name ? shown(name) : (cid === undefined ? null : cid), bpm]
    .map((w) => (w === null ? "None" : String(w))).join(" | ") + " bpm";
  if (bent)
    words += " | bent keys " + tuning.map((t, k) => (t ? PC_NAMES[k] + (t > 0 ? "+" : "") + gnum(t / 10) : null))
      .filter((w) => w !== null).join(" ");
  if (left.length) words += " | left out (no key for them) " + left.map(gnum).join(" ");
  if (voicing) words += " | voicing " + voicing.join(" ");
  return [pr.mask, mod(root || 0, 12), cm, mod(cr, 12), bpm, name, bent ? tuning : null, sname, words, voicing];
}

// What the room says comes next, as [scale mask, scale root, chord mask, chord root], or null: the host's hover,
// else a prewritten piece's next change. A next chord alone is in the scale there is.
export function nextOf(data) {
  for (const [sk, ck] of [["hoverScale", "hoverChord"], ["nextScaleData", "nextChordData"]]) {
    let sid = get(data, sk), cid = get(data, ck);
    const hover = sk.startsWith("hover");
    const si = hover ? get(data, sk + "Info") : null, ci = hover ? get(data, ck + "Info") : null;
    if (!(truthy(sid) || truthy(cid) || truthy(si) || truthy(ci))) continue;
    if (!isStr(sid)) sid = null;
    if (!isStr(cid)) cid = null;
    const st = stateOf({ scaleData: truthy(sid) ? sid : get(data, "scaleData"), chordData: cid,
                         scaleInfo: truthy(si) || truthy(sid) ? si : get(data, "scaleInfo"), chordInfo: ci });
    if (st) return st.slice(0, 4);
  }
  return null;
}

// "LA Laptop Orchestra" -> "la-laptop-orchestra": the room id the Dashboard gives an ensemble's name.
export function slug(name) {
  return name.toLowerCase().replace(/[^a-z0-9]+/g, "-").replace(/^-+|-+$/g, "") || name;
}

// [[id, name]] of the ensembles anyone may join, from every room's id, roomName, and roomType (the newest first, as
// asked for): the house ensemble at the top, rehearsal rooms left out, at most LIST_MAX.
export function listedFrom(rooms) {
  const out = [];
  for (const r of rooms) {
    const name = isStr(r.roomName) ? r.roomName : r.id;
    if (r.roomType === "rehearsal" || r.id.startsWith("rehearse-") || name === "Private Rehearsal") continue;
    out.push([r.id, name]);
  }
  return out.filter((r) => r[0] === FEATURED).concat(out.filter((r) => r[0] !== FEATURED)).slice(0, LIST_MAX);
}

// The bar counted here, at the tempo the FM-1s are given, from the first look: one downbeat for every FM-1 on this
// page. Times in seconds.
export class OwnBeat {
  constructor(num, den) { this.num = num; this.den = den; this.at = null; this.beats = 0; this.said = -1; }
  // The place to say now, in beats of the bar, when a new beat has begun since the last one said; else null.
  poll(bpm, now) {
    if (this.at !== null) this.beats += (now - this.at) * (truthy(bpm) ? bpm : 120) / 60 * this.den / 4;
    this.at = now;
    if (Math.trunc(this.beats) === this.said) return null;
    this.said = Math.trunc(this.beats);
    return this.beats % this.num;
  }
}

// "3/4" -> [3, 4], or null: an upper number of 1 to 32, a lower of 2, 4, 8, or 16.
export function barOf(text) {
  const m = /^\s*(\d{1,2})\s*\/\s*(\d{1,2})\s*$/.exec(text || "");
  if (!m || +m[1] < 1 || +m[1] > 32 || ![2, 4, 8, 16].includes(+m[2])) return null;
  return [+m[1], +m[2]];
}

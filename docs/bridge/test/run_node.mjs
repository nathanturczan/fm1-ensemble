// SPDX-License-Identifier: MPL-2.0
// Copyright (C) 2026 fm1-ensemble contributors
// The browser bridge under node: no instrument, no browser, no network.
//   node docs/bridge/test/run_node.mjs
// 1. The same bytes as the Python. Every case goes through docs/bridge/snstate.js here and through tools/snstate.py
//    and tools/room_bridge.py in test/ref.py, and the answers are compared: the plugin's cases (plugin_cases.json:
//    the states, beats, and next harmonies Dashboard-Plugin's tests/fm1 holds against this firmware), the rooms of
//    tools/test_bridge.py, harmony-core's twelve-key vectors, and some thousands of rooms and messages made here.
// 2. The bridge's loop (bridge.js) against pretend FM-1s (fake_midi.js) that take messages as the firmware does.
import fs from "fs";
import path from "path";
import vm from "vm";
import { execFileSync } from "child_process";
import { fileURLToPath } from "url";

const HERE = path.dirname(fileURLToPath(import.meta.url));
const sn = await import(path.join(HERE, "..", "snstate.js"));
const { Bridge } = await import(path.join(HERE, "..", "bridge.js"));
vm.runInThisContext(fs.readFileSync(path.join(HERE, "fake_midi.js"), "utf8"));

let fails = 0;
const check = (ok, msg) => { if (!ok) { fails++; console.log("FAIL " + msg); } };
const J = JSON.stringify;

// ---- 1. the cases
let seed = 20261228;
const rnd = () => (seed = (seed * 1664525 + 1013904223) >>> 0) / 4294967296;
const pick = (a) => a[Math.floor(rnd() * a.length)];
const int = (n) => Math.floor(rnd() * n);
const cases = JSON.parse(fs.readFileSync(path.join(HERE, "plugin_cases.json"), "utf8"));
const nPlugin = cases.length;

// the rooms of tools/test_bridge.py
const cdia = { scaleData: "c_diatonic", chordData: null, scaleInfo: { pitchClasses: [0, 2, 4, 5, 7, 9, 11], root: 0, name: "c_diatonic" } };
const gdia = { hoverScale: "g_diatonic", hoverScaleInfo: { pitchClasses: [0, 2, 4, 6, 7, 9, 11], root: 7, name: "g_diatonic" } };
for (const data of [cdia, { ...cdia, hoverChord: "g_7-0", hoverChordInfo: { pitchClasses: [7, 11, 2, 5], root: 7, name: "_7-0" } },
                    { ...cdia, ...gdia }, { ...cdia, nextScaleData: "f_diatonic" }, { ...cdia, ...gdia, nextScaleData: "f_diatonic" }])
  cases.push({ k: "room", what: "test_bridge.py", data, title: "LA Laptop Orchestra" });

// harmony-core's twelve-key vectors (tools/test_twelvekey.py), each as a room with a chord of its own pitches
const VECTORS = [[0, 1.5, 3, 5, 6.5, 8, 10], [0, 1, 3, 5, 6.5, 8, 10], [0, 1, 3, 5, 6, 7.5, 10], [0, 1, 3, 5, 7.5, 8, 10],
  [0, 1.5, 4, 5, 7, 8.5, 10], [0, 2, 3, 5, 6.5, 8, 10], [0, 2, 3, 5, 7.5, 8, 10], [0, 1, 3, 5.5, 6, 8, 10], [0, 1, 3, 5, 7, 8, 10.5],
  [1, 3, 4, 6, 8, 9, 10.5], [0, 2, 4, 5, 7, 9, 10], [0, 2, 4, 6, 8, 9, 11], [0, 2, 3.5, 4.5, 5, 7, 9]];
for (const v of VECTORS)
  for (const chord of [null, [v[1], v[3], v[5]], [Math.round(v[1]), Math.round(v[4]), v[6]]])
    cases.push({ k: "room", what: "a twelve-key vector", title: "Vectors", data: { scaleData: "custom_v", bpm: 88.5,
      scaleInfo: { pitchClasses: v, root: v[1], name: "D\u266d dia (A\u266d \u00bd\u266d)" },
      chordInfo: chord ? { pitchClasses: chord, root: chord[0], name: "_m7-12" } : null } });

// rooms made here
const ROOTS = ["c", "cs", "df", "d", "ds", "ef", "e", "f", "fs", "gf", "g", "gs", "af", "a", "as", "bf", "b"];
const CLASSES = ["diatonic", "acoustic", "harmonic_minor", "harmonic_major"];
const scaleId = () => (rnd() < 0.75 ? pick(ROOTS) + "_" + pick(CLASSES)
  : pick(["octatonic_1", "octatonic_2", "octatonic_3", "octatonic_4", "hexatonic_1", "hexatonic_4", "whole_tone_2", "whole_tone_3", "custom_7", "", "c_lydian"]));
const NAMES = ["_m7-42", "_7\u266d9-62", "_M7-0", "F\u266f M9", "E\u266d 9", "B\u266d m7\u266d5", "G\u00bd\u266d sus", "my chord", "_dim", "", "Bbb aug \ue280", "_7#11-3\n"];
const SNAMES = ["c_diatonic", "D\u266d dia (A\u266d \u00bd\u266d)", "A\u266d dia (G \u00bd\u266f)", "a scale of mine with a long name", "\ud834\udd33 odd", ""];
const BPMS = [null, 60, 96, 120, 162, 96.25, 96.35, 100.05, 0.04, 1700, 33.3, "fast", 120.5, 0, -1, -120.5, 0.001, 0.05, 0.14,
              1e308];       // (0 or below: the tempo stays as it is, sent as 0; a tiny one is the least there is)
const scaleInfo = (id) => {
  const known = sn.scaleFromId(id);
  let pcs = known ? known[0].slice() : Array.from({ length: 5 + int(4) }, () => int(12));
  if (rnd() < 0.45) pcs = pcs.map((p) => (rnd() < 0.25 ? p + pick([0.5, -0.5, 0.5, 0.25, -0.33, 0.004, 0.31]) : p));
  if (rnd() < 0.1) pcs = pcs.map((p) => p + 12 * (int(3) - 1));
  if (rnd() < 0.05) pcs.push("x", null);
  const info = { pitchClasses: pcs, name: pick(SNAMES) };
  if (rnd() < 0.9) info.root = rnd() < 0.8 ? pick(pcs.filter((p) => typeof p === "number")) : pick([0, 7, 13, -2, 6.5, null, "c"]);
  return info;
};
const chordInfo = (si) => {
  const pool = si && si.pitchClasses ? si.pitchClasses.filter((p) => typeof p === "number") : [0, 3, 7, 10];
  let pcs = Array.from({ length: 2 + int(4) }, () => (rnd() < 0.8 ? pick(pool) : int(12)));
  if (rnd() < 0.3) pcs = pcs.map((p) => Math.round(p));         // a host sends a bent state's chord in 12-key terms
  const info = {};
  if (rnd() < 0.85) info.pitchClasses = pcs; else info.voicing = pcs.map((p) => 48 + p);
  if (info.pitchClasses && rnd() < 0.6)                       // the pitches the host holds it at
    info.voicing = rnd() < 0.8 ? pcs.map((p, i) => 48 + 12 * int(4) + p).sort(() => rnd() - 0.5)
      : pick([[60, 64, 67], [], [60.5], [200], ["c"], [60, null], "60,64", Array.from({ length: 11 }, (_, i) => 40 + i), [true, 60], 7]);
  if (rnd() < 0.8) info.name = pick(NAMES);
  if (rnd() < 0.7) info.root = rnd() < 0.85 ? pcs[0] : pick([null, 5.5, 14, "g"]);
  return info;
};
for (let i = 0; i < 3000; i++) {
  const id = scaleId(), data = { scaleData: rnd() < 0.95 ? id : null, bpm: pick(BPMS) };
  if (rnd() < 0.7) data.scaleInfo = scaleInfo(id); else if (rnd() < 0.2) data.scaleInfo = {};
  if (rnd() < 0.7) data.chordInfo = chordInfo(data.scaleInfo); else data.chordData = pick([null, "g_m7-1"]);
  if (rnd() < 0.3) { data.hoverChord = pick(["g_7-0", null, ""]); data.hoverChordInfo = rnd() < 0.8 ? chordInfo(data.scaleInfo) : null; }
  if (rnd() < 0.3) { const h = scaleId(); data.hoverScale = rnd() < 0.8 ? h : null; data.hoverScaleInfo = rnd() < 0.7 ? scaleInfo(h) : null; }
  if (rnd() < 0.15) data.nextScaleData = scaleId();
  if (rnd() < 0.1) data.nextChordData = "g_7-0";
  cases.push({ k: "room", what: "made here " + i, data, title: pick(["LA Laptop Orchestra", "Caf\u00e9 \u266d Band", "", "an ensemble whose name is too long to fit"]) });
}
// numbers that are not finite. A room can hold NaN and the infinities; they reach the Python as the texts "NaN",
// "Infinity", and "-Infinity" (Firestore's JSON), and this page as the numbers themselves. Each case is given to
// the Python with the texts and to the JavaScript with the numbers (`odd` marks them), and neither may take one for
// a number.
const ODD = ["NaN", "Infinity", "-Infinity"];
const revive = (v) => (ODD.includes(v) ? Number(v) : Array.isArray(v) ? v.map(revive)
  : v && typeof v === "object" ? Object.fromEntries(Object.entries(v).map(([k, x]) => [k, revive(x)])) : v);
for (let i = 0; i < 400; i++) {
  const id = scaleId(), si = scaleInfo(id), ci = chordInfo(si), data = { scaleData: id, scaleInfo: si, chordInfo: ci, bpm: pick(BPMS) };
  const spoil = (list) => { if (Array.isArray(list) && list.length) list[int(list.length)] = pick(ODD); };
  const where = int(7);
  if (where === 0) spoil(si.pitchClasses);
  if (where === 1) si.root = pick(ODD);
  if (where === 2) spoil(ci.pitchClasses || ci.voicing);
  if (where === 3) ci.root = pick(ODD);
  if (where === 4) data.bpm = pick(ODD);
  if (where === 5) ci.voicing = [60, pick(ODD), 67].slice(0, 1 + int(3));
  if (where === 6) { si.pitchClasses = [pick(ODD)]; ci.pitchClasses = [pick(ODD), pick(ODD)]; }
  if (rnd() < 0.3) { data.hoverChord = "x"; data.hoverChordInfo = { pitchClasses: [7, pick(ODD), 2], root: pick([7, pick(ODD)]), name: "_7-0" }; }
  cases.push({ k: "room", what: "not finite " + i, odd: true, data, title: "LA Laptop Orchestra" });
}
// the messages themselves
for (let i = 0; i < 600; i++) {
  const tuning = rnd() < 0.5 ? null : Array.from({ length: 12 }, () => (rnd() < 0.6 ? 0 : int(16383) - 8191));
  cases.push({ k: "encode", args: [int(4096), int(12), int(4096), int(12), pick(BPMS.filter((b) => typeof b !== "string")),
    pick(NAMES), pick(["LALORK", "LA Laptop Orchestra", ""]), tuning, pick(SNAMES),
    pick([null, null, [60, 64, 67], [48], [], [61.5], Array.from({ length: 3 + int(9) }, () => int(128)), [127, 0, 64]])] });
}
for (const [num, den] of [[4, 4], [3, 4], [6, 8], [7, 8], [5, 8], [17, 8], [12, 16], [2, 2], [0, 0], [4, 3], [40, 4], [1, 4]])
  for (const play of [0, 1, 2, 7])
    for (const beat of [0, 0.5, 1, 2.5, 3.999, 3.9961, 6.99, 7.25, 16.5, 31.998, 0.00390625, 0.01171875, 1 / 3, 100.75, -0.5])
      cases.push({ k: "beat", args: [num, den, play, beat] });
for (let i = 0; i < 200; i++) cases.push({ k: "next", args: [int(4096), int(12), int(4096), int(12)] });
cases.push({ k: "next", args: [] });
const ENS = ["LA Laptop Orchestra", "Caf\u00e9 \u266d Band", "Bb Trio", "x", "", "an ensemble whose name is too long to fit", "a", "b", "c", "d", "e", "f", "g", "h"];
for (let n = 0; n <= ENS.length; n++) for (const current of [null, 0, n - 1, 20]) cases.push({ k: "list", names: ENS.slice(0, n), current });
for (const text of NAMES.concat(SNAMES, ENS, ["Bb m7b5", "bVII", "F#m7b5/Bb", "C#7#11", "bass", "b9", "Abb", "the Bb blues", "F# and Bb.", "bvii", "A b", "Gbb7"])) {
  cases.push({ k: "ascii", text }, { k: "shown", text, chord: true }, { k: "shown", text, chord: false }, { k: "slug", text });
}
for (let i = 0; i < 80; i++) cases.push({ k: "scaleid", id: scaleId() });
for (const [num, den, bpm, step] of [[4, 4, 120, 0.03], [7, 8, 162, 0.02], [3, 4, null, 0.02], [6, 8, 96.5, 0.017]])
  cases.push({ k: "own", num, den, bpm, times: Array.from({ length: 400 }, (_, i) => i * step) });

// who is there: what an FM-1 sends, as the Python makes it, read here and there alike
const HERE_ARGS = [[0x3b9c, 0], [0x3b9c, 1], [0x3b9c, 3], [0, 0], [0xffff, 2], [null, 0], [null, 1], [0x0a01, 0x7f], [0x8000, 2], [0x1234]];
for (const args of HERE_ARGS) cases.push({ k: "hereenc", args });
const pyHere = JSON.parse(execFileSync("python3", [path.join(HERE, "ref.py")], { input: J(HERE_ARGS.map((args) => ({ k: "hereenc", args }))) }).toString("utf8"));
let hereMsgs = 0;
for (let i = 0; i < 300; i++) {
  const events = [];
  let now = 0;
  const open = { A: [], B: [], "ENSEMBLE FM-1": [] };          // each source's message in flight
  for (let n = 0; n < 60; n++) {
    now += pick([0, 0.01, 0.5, 5, 5, 9, 21]);
    if (rnd() < 0.15) { events.push(["gone", now]); continue; }
    const src = pick(Object.keys(open));
    if (!open[src].length) {
      let m = pick(pyHere).map((x) => x.slice());                // a message as the Python encodes it
      const r = rnd();
      if (r < 0.08) m[4][2] ^= 1 + int(127);                     // a wrong check
      else if (r < 0.14) m.splice(int(4), 1);                    // a value missing
      else if (r < 0.18) { m[0][2] = 4 + int(4); m[4][2] = m.slice(0, 4).reduce((a, x) => a ^ x[2], 0x4d); }   // no such ID
      else if (r < 0.22) m = m.slice(0, 4).concat([m[int(4)]], [m[4]]);   // a value twice
      else if (r < 0.26) m.splice(1 + int(3), 0, [0xbf, pick([7, 60, 66, 113]), int(128)]);   // another control change between
      else hereMsgs++;
      open[src] = m;
    }
    const m = open[src].shift();                                 // (sources interleave, as two FM-1s' messages may)
    events.push([src, m[1], m[2], now]);
  }
  events.push(["gone", now + 19.9], ["gone", now + 60]);
  cases.push({ k: "here", events });
}

const mine = (c) => {
  switch (c.k) {
    case "hereenc": return sn.encodeHere(...c.args);
    case "here": {
      const here = new sn.Here();
      const lines = c.events.map((e) => (e[0] === "gone" ? here.gone(e[1]) : here.feed(e[0], e[1], e[2], e[3])));
      return { lines, names: here.names(), flags: here.names().map((n) => here.seen.get(n)[1]) };
    }
    case "encode": return sn.encode(...c.args);
    case "beat": return sn.encodeBeat(...c.args);
    case "next": return sn.encodeNext(...c.args);
    case "list": return sn.encodeList(c.names, c.current);
    case "ascii": return sn.asciiName(c.text);
    case "shown": return sn.shown(c.text, c.chord);
    case "slug": return sn.slug(c.text);
    case "scaleid": return sn.scaleFromId(c.id);
    case "own": { const own = new sn.OwnBeat(c.num, c.den); return c.times.map((t) => own.poll(c.bpm, t)); }
    case "room": {
      const data = c.odd ? revive(c.data) : c.data;
      const st = sn.stateOf(data), nxt = sn.nextOf(data);
      if (!st) return { st: null, nxt };
      const bytes = sn.encode(st[0], st[1], st[2], st[3], st[4], st[5], c.title, st[6], st[7], st[9])
        .concat(sn.encodeNext(...(nxt && J(nxt) !== J(st.slice(0, 4)) ? nxt : [])));
      return { st: st.slice(0, 8).concat([st[9]]), words: st[8], nxt, bytes };
    }
  }
};
const ref = JSON.parse(execFileSync("python3", [path.join(HERE, "ref.py")], { input: J(cases), maxBuffer: 1 << 28 }).toString("utf8"));
const count = {};
let bytes = 0, withBytes = 0, bent = 0, voiced = 0, said = 0, odd = 0;
cases.forEach((c, i) => {
  const got = JSON.parse(J(mine(c)));
  count[c.k] = (count[c.k] || 0) + 1;
  if (c.k === "room" && ref[i].words !== undefined) {       // (the words are for people: a whole tempo prints as 96.0 there)
    if (ref[i].st[6]) bent++;
    if (ref[i].st[8]) voiced++;
    check(got.words === ref[i].words.replace(/(\d)\.0 bpm/, "$1 bpm"), `${c.what}: words "${got.words}" / "${ref[i].words}"`);
    delete got.words; delete ref[i].words;
  }
  if (c.odd) { odd++; check(!/undefined|NaN|Infinity/.test(J(got.st)), `${c.what}: a number that is not finite got through: ${J(got.st)}`); }
  if (c.k === "here") said += ref[i].lines.flat().length;
  const b = c.k === "room" ? got.bytes : Array.isArray(got) && Array.isArray(got[0]) ? got : null;
  if (b) { withBytes++; bytes += 3 * b.length; }
  check(J(got) === J(ref[i]), `${c.k} ${c.what || ""} ${J(c).slice(0, 300)}\n   here:   ${J(got).slice(0, 400)}\n   python: ${J(ref[i]).slice(0, 400)}`);
});
console.log(`the same as the Python: ${cases.length} cases (${nPlugin} the plugin's; ${Object.entries(count).map(([k, n]) => n + " " + k).join(", ")}), ` +
  `${withBytes} of them messages, ${bytes} bytes; ${bent} rooms with bent keys, ${voiced} with a voicing, ${odd} with a number that is not finite;\n   who is there: ${hereMsgs} whole messages begun among the spoiled ones, ${said} lines said alike`);

// the list of ensembles: the house ensemble first, rehearsal rooms left out, twelve at most
const rooms = [{ id: "newest", roomName: "Newest" }, { id: "rehearse-abc", roomName: "x" }, { id: "p", roomName: "Private Rehearsal" },
  { id: "r", roomName: "R", roomType: "rehearsal" }, { id: "noname" }, { id: "la-laptop-orchestra", roomName: "LA Laptop Orchestra" }]
  .concat(Array.from({ length: 14 }, (_, i) => ({ id: "e" + i, roomName: "E " + i })));
const listed = sn.listedFrom(rooms);
check(listed.length === 12 && J(listed.slice(0, 3)) === J([["la-laptop-orchestra", "LA Laptop Orchestra"], ["newest", "Newest"], ["noname", "noname"]]),
  "the list of ensembles: " + J(listed));
check(J(sn.barOf("7/8")) === "[7,8]" && sn.barOf("4/3") === null && sn.barOf("0/4") === null && sn.barOf("33/4") === null && J(sn.barOf(" 12 / 16 ")) === "[12,16]", "a bar as typed");

// ---- 2. the loop, against pretend FM-1s
const ROOM = { ...cdia, roomName: "LA Laptop Orchestra", bpm: 96, chordInfo: { pitchClasses: [7, 10, 2, 5], root: 7, name: "_m7-1" } };
{
  const fake = FakeMidi.make(["ENSEMBLE FM-1"]), a = fake.fm1s[0], sent = [];
  const br = new Bridge({ midi: fake.access, list: async () => [["la-laptop-orchestra", "LA Laptop Orchestra"], ["other", "Other \u266d"]],
    onSent: (s) => sent.push(s), onChoose: (id, name) => { chosen = [id, name]; } });
  let chosen = null;
  fake.access.onstatechange = () => br.listen();
  br.follow("la-laptop-orchestra");
  br.tick(0);
  check(a.raw.length === 0, "nothing is sent before the room is read");
  br.room(ROOM);
  br.tick(0.02);
  check(a.states.length === 1 && a.dropped === 0, "a state is taken whole by the FM-1");
  const s = a.states[0];
  check(s.scaleMask === 0xab5 && s.scaleRoot === 0 && s.chordRoot === 7 && s.bpm10 === 960 && s.chord === "G m7" && s.room === "LA Laptop Orchestra",
    "the state it took: " + J(s));
  check(a.nexts.length === 1 && a.nexts[0].scaleMask === 0, "with nothing next said");
  check(fake.other.got.length === 0, "a port that is not an FM-1 is sent nothing");
  check(sent.length === 1 && sent[0].changed && J(sent[0].to) === J(["ENSEMBLE FM-1"]), "the page is told what went and where");
  for (let t = 0.04; t < 4.9; t += 0.02) br.tick(t);
  check(a.states.length === 1, "an unchanged state is not sent again inside five seconds");
  for (let t = 4.9; t < 15.2; t += 0.02) br.tick(t);
  check(a.states.length === 4, `it is repeated every five seconds, so the FM-1 never says LOST (${a.states.length} in 15 s)`);
  // the chord's voicing goes with the state, and a change of voicing alone is a change
  br.room({ ...ROOM, chordInfo: { ...ROOM.chordInfo, voicing: [65, 55, 58, 62] } });
  br.tick(15.22);
  check(a.states.length === 5 && J(a.states[4].voicing) === J([55, 58, 62, 65]) && a.dropped === 0, "the chord's voicing is taken with the state: " + J(a.states[4]));
  br.room(ROOM);
  br.tick(15.24);
  check(a.states.length === 6 && a.states[5].voicing === null, "a voicing taken away is a change too");
  // the ensemble renamed: a change, sent at once
  br.room({ ...ROOM, roomName: "LALORK Tuesday" });
  br.tick(15.26);
  check(a.states.length === 7 && a.states[6].room === "LALORK Tuesday", "the ensemble's name changing alone is sent at once: " + J(a.states[6] && a.states[6].room));
  br.room(ROOM);
  br.tick(15.28);
  check(a.states.length === 8 && a.states[7].room === "LA Laptop Orchestra", "and back");
  // a hover: what comes next alone
  let n = a.raw.length;
  br.room({ ...ROOM, hoverChord: "g_7-0", hoverChordInfo: { pitchClasses: [7, 11, 2, 5], root: 7, name: "_7-0" } });
  br.tick(15.3);
  check(a.states.length === 8 && a.nexts.length === 9 && a.nexts[8].chordRoot === 7 && a.nexts[8].chordMask === sn.maskOf([7, 11, 2, 5]) && a.raw.length - n === 7,
    "a hover is sent as what comes next, alone");
  br.room(ROOM);
  br.tick(15.32);
  check(a.nexts.length === 10 && a.nexts[9].scaleMask === 0 && a.nexts[9].chordMask === 0, "the hover ending is said too");
  // a change of harmony goes at once
  br.room({ ...ROOM, ...{ scaleData: "g_diatonic", scaleInfo: gdia.hoverScaleInfo } });
  br.tick(15.34);
  check(a.states.length === 9 && a.states[8].scaleRoot === 7, "a change goes on the next tick");
  // a second FM-1 plugged in gets the state without waiting for the repeat
  const b = fake.plug("ENSEMBLE FM-1");
  br.tick(15.36);
  check(b.states.length === 1 && b.states[0].scaleRoot === 7 && a.states.length === 10, "an FM-1 plugged in later has the state at once");
  check(sent[sent.length - 1].to.length === 2, "both FM-1s are named to the page");
  // SEL: the list, then a choice
  await a.say([0xbf, 113, 0]);
  check(a.lists.length === 1 && b.lists.length === 1 && J(a.lists[0]) === J({ names: ["LA Laptop Orchestra", "Other b"], current: 0 }),
    "SEL is answered with the ensembles, the one followed marked: " + J(a.lists));
  await a.say([0xbf, 113, 3]);
  check(chosen === null, "a choice past the list is ignored");
  await a.say([0xbf, 113, 2]);
  check(J(chosen) === J(["other", "Other \u266d"]), "a choice is passed on: " + J(chosen));
  await a.say([0x90, 60, 100]);
  await a.say([0xbf, 7, 0]);
  check(a.lists.length === 1, "its other messages are left alone");
  br.follow("other", "Other \u266d");
  br.tick(15.4);
  n = a.states.length;
  br.tick(21);
  check(a.states.length === n, "after a choice nothing is sent until the new ensemble is read");
  br.room({ scaleData: "octatonic_2", roomName: "Other \u266d" });
  br.tick(21.02);
  check(a.states.length === n + 1 && a.states[n].room === "Other b" && a.states[n].scaleMask === sn.maskOf(sn.scaleFromId("octatonic_2")[0]) && a.states[n].bpm10 === 0,
    "the new ensemble's state, from its scale's id alone, no tempo");
  // an FM-1 unplugged: the other goes on
  fake.unplug(a);
  br.room({ scaleData: "octatonic_3", roomName: "Other \u266d" });
  br.tick(21.04);
  check(b.states[b.states.length - 1].scaleMask === sn.maskOf(sn.scaleFromId("octatonic_3")[0]) && a.states.length === n + 1, "an FM-1 unplugged: the other goes on");
  check(a.dropped === 0 && b.dropped === 0, "no message was dropped by a pretend FM-1");
}
{ // stopped, and an ensemble that is gone
  const fake = FakeMidi.make(["ENSEMBLE FM-1"]), a = fake.fm1s[0];
  let chosen = null, lists = 0;
  a.devId = 0x3b9c;
  const br = new Bridge({ midi: fake.access, list: async () => { lists++; return [["la-laptop-orchestra", "LA Laptop Orchestra"], ["other", "Other"]]; },
    onChoose: (id) => { chosen = id; } });
  br.follow("la-laptop-orchestra");
  br.room(ROOM);
  br.tick(0);
  await a.say([0xbf, 113, 0]);
  check(a.states.length === 1 && a.lists.length === 1, "running: a state, and SEL answered");
  br.run(false);
  let n = a.raw.length;
  for (let t = 0.02; t < 12; t += 0.02) br.tick(t);
  await a.say([0xbf, 113, 0]);
  await a.say([0xbf, 113, 2]);
  for (const m of a.here(0x0a01, 1)) await a.say(m);
  check(a.raw.length === n && lists === 1 && chosen === null && J(br.here.names()) === J(["FM1-3B9C"]),
    "stopped: nothing is sent, SEL is not answered, a choice is not taken, and no one new is listed");
  br.run(true);
  br.tick(12);
  check(a.states.length === 2, "started again: the state goes at once");
  br.gone();
  n = a.raw.length;
  for (let t = 12.02; t < 33; t += 0.02) br.tick(t);
  check(a.raw.length === n, "the ensemble gone: its last harmony is not repeated (the FM-1s say LOST after their 15 seconds)");
  check(br.here.names().length === 0, "and the FM-1s, hearing nothing, are dropped from who is there");
  br.room(ROOM);
  br.tick(33);
  check(a.states.length === 3, "the ensemble back: sent again at once");
}
{ // who is there
  const fake = FakeMidi.make(["ENSEMBLE FM-1", "ENSEMBLE FM-1", "ENSEMBLE FM-1"]), [a, b, c] = fake.fm1s, told = [];
  a.devId = 0x3b9c; b.devId = 0x0a01; b.flags = 3;                // c: older firmware, which says nothing
  const br = new Bridge({ midi: fake.access, list: async () => [], onHere: (l) => told.push(...l) });
  fake.access.onstatechange = () => br.listen();
  br.follow("la-laptop-orchestra");
  br.room(ROOM);
  br.tick(0);
  check(J(br.here.names()) === J(["FM1-0A01", "FM1-3B9C"]) && told.length === 2 && /^FM1-3B9C is there/.test(told[0]) && /PLAY running, arp on$/.test(told[1]),
    "each FM-1 that answers a state is listed by its ID, with what it is doing: " + J(told));
  check(c.states.length === 1, "an FM-1 that says nothing is still sent the state");
  b.flags = 0;
  for (let t = 0.02; t < 5.1; t += 0.02) br.tick(t);
  check(told.length === 3 && told[2] === "FM1-0A01: playing by hand" && br.here.seen.get("FM1-0A01")[1] === 0, "a change in what it does is taken: " + J(told.slice(2)));
  await a.say([0xbf, 61, 0]); await a.say([0xbf, 62, 1]); await a.say([0xbf, 63, 2]); await a.say([0xbf, 64, 0]); await a.say([0xbf, 65, 0]);
  await a.say([0xbf, 61, 7]); await a.say([0xbf, 65, 0x4d ^ 7]);
  check(br.here.names().length === 2, "a message with a wrong check, or cut short, lists no one");
  fake.unplug(a);
  for (let t = 5.1; t < 25.2; t += 0.02) br.tick(t);
  check(J(br.here.names()) === J(["FM1-0A01"]) && told[told.length - 1] === "FM1-3B9C went quiet", "an FM-1 not heard for 20 seconds is dropped: " + J(told.slice(3)));
  a.devId = null;
  const d = fake.plug("ENSEMBLE FM-1"); d.devId = null; d.flags = 1;
  br.tick(25.22);
  check(br.here.names().includes("an FM-1 with no ID") && br.here.seen.get("an FM-1 with no ID")[1] === 0x41, "an FM-1 with no ID is listed as one");
}
{ // bent keys, and a room without a scale
  const fake = FakeMidi.make(["ENSEMBLE FM-1"]), a = fake.fm1s[0];
  const br = new Bridge({ midi: fake.access, list: async () => [] });
  br.follow("q");
  br.room({ roomName: "Empty" });
  br.tick(0);
  check(a.raw.length === 0, "a room with no scale yet: nothing is sent");
  br.room({ scaleData: "custom_q1", scaleInfo: { pitchClasses: [0, 1, 3, 5, 6, 7.5, 10], root: 1, name: "D\u266d dia (A\u266d \u00bd\u266d)" } });
  br.tick(0.02);
  const s = a.states[0];
  check(s && s.tuning && s.tuning[8] === -500 && s.tuning.filter((t) => t).length === 1 && s.scaleName === "Db dia (Ab<)" && a.dropped === 0,
    "a quarter tone goes as a bent key with the scale's name: " + J(s));
}
{ // the bar counted here
  const fake = FakeMidi.make(["ENSEMBLE FM-1"]), a = fake.fm1s[0];
  const br = new Bridge({ midi: fake.access, list: async () => [] });
  br.follow("la-laptop-orchestra");
  br.room({ ...ROOM, bpm: 120 });
  br.ownBeat([7, 8]);
  for (let t = 0; t < 2.26; t += 0.02) br.tick(t);
  check(J(a.beats.map((x) => Math.floor(x.beat))) === J([0, 1, 2, 3, 4, 5, 6, 0, 1]) && a.beats.every((x) => x.num === 7 && x.den === 8 && x.play === 2 && x.beat % 1 < 0.1),
    "the bar counted here, 7/8 at 120: " + J(a.beats.map((x) => x.beat)));
  br.ownBeat(null);
  const n = a.beats.length;
  for (let t = 2.26; t < 4; t += 0.02) br.tick(t);
  check(a.beats.length === n && a.dropped === 0, "switched off, no beat is said");
}
console.log(fails ? `${fails} FAILED` : "bridge page: the bytes and the loop, 0 failures");
process.exit(fails ? 1 : 0);

// SPDX-License-Identifier: MPL-2.0
// A pretend Web MIDI with pretend FM-1s on it, for docs/bridge/test/ (node and a browser alike; a plain script).
// Each pretend FM-1 takes messages the way the firmware does (docs/PROTOCOL.md): a state whole at its commit and
// only if its eight values came and the check matches, the bent keys and the scale's name at their check, the
// beat and what comes next at theirs, a list of ensembles at its end. What it took, and what it dropped, is kept.
//   const fake = FakeMidi.make(["ENSEMBLE FM-1"]);   fake.access is a MIDIAccess; fake.fm1s[0].states ...
//   in a page: #fake=1 (or #fake=2 for two FM-1s) puts it in place of navigator.requestMIDIAccess, as window.__fake
(function (g) {
  function Fm1(name, id) {
    const f = { name, id, raw: [], states: [], beats: [], nexts: [], lists: [], dropped: 0, state: "connected" };
    let vals = {}, chord = "", room = "", ext = [], tune = {}, sname = "", tuning = null, scaleName = "";
    let beat = {}, next = {}, list = null, notes = [], voicing = null;
    f.take = (m) => {
      f.raw.push(Array.from(m));
      if (m.length !== 3 || m[0] !== 0xbf) return;
      const cc = m[1], v = m[2];
      if (cc >= 20 && cc <= 43) { tune[cc] = v; ext.push(v); }
      else if (cc === 44) { sname += String.fromCharCode(v); ext.push(v); }
      else if (cc === 45) {
        const ok = (ext.reduce((a, b) => a ^ b, 0) & 0x7f) === v && [0, 24].includes(Object.keys(tune).length);
        if (ok) {
          tuning = Object.keys(tune).length ? Array.from({ length: 12 }, (_, k) => ((tune[20 + 2 * k] << 7) | tune[21 + 2 * k]) - 8192) : null;
          scaleName = sname;
        } else f.dropped++;
        ext = []; tune = {}; sname = "";
      }
      else if (cc === 59) notes.push(v);
      else if (cc === 60) {
        if (notes.length >= 1 && notes.length <= 10 && ((notes.reduce((a, b) => a ^ b, 0x33 ^ notes.length)) & 0x7f) === v) voicing = notes;
        else f.dropped++;
        notes = [];
      }
      else if (cc >= 102 && cc <= 109) vals[cc] = v;
      else if (cc === 111) chord += String.fromCharCode(v);
      else if (cc === 112) room += String.fromCharCode(v);
      else if (cc === 110) {
        let check = 0;
        for (let i = 102; i <= 109; i++) check ^= vals[i] || 0;
        for (const c of chord + room) check ^= c.charCodeAt(0);
        if (Object.keys(vals).length === 8 && check === v) {
          f.answer();
          f.states.push({ scaleMask: vals[102] | (vals[103] << 7), scaleRoot: vals[104], chordMask: vals[105] | (vals[106] << 7),
                          chordRoot: vals[107], bpm10: (vals[108] << 7) | vals[109], chord, room, tuning, scaleName, voicing });
        } else f.dropped++;
        vals = {}; chord = ""; room = ""; tuning = null; scaleName = ""; voicing = null; notes = [];
      }
      else if (cc >= 46 && cc <= 50) beat[cc] = v;
      else if (cc === 51) {
        let check = 0x2a;
        for (let i = 46; i <= 50; i++) check ^= beat[i] || 0;
        if (Object.keys(beat).length === 5 && check === v)
          f.beats.push({ num: beat[46], den: beat[47], play: beat[48], beat: beat[49] + beat[50] / 128 });
        else f.dropped++;
        beat = {};
      }
      else if (cc >= 52 && cc <= 57) next[cc] = v;
      else if (cc === 58) {
        let check = 0x15;
        for (let i = 52; i <= 57; i++) check ^= next[i] || 0;
        if (Object.keys(next).length === 6 && check === v)
          f.nexts.push({ scaleMask: next[52] | (next[53] << 7), scaleRoot: next[54], chordMask: next[55] | (next[56] << 7), chordRoot: next[57] });
        else f.dropped++;
        next = {};
      }
      else if (cc === 114) list = { count: v, names: [], current: null, cur: "", check: v };
      else if (cc === 115 && list) { list.cur += String.fromCharCode(v); list.check ^= v; }
      else if (cc === 116 && list) { if (v) list.current = list.names.length; list.names.push(list.cur); list.cur = ""; list.check ^= v; }
      else if (cc === 117) {
        if (list && list.names.length === list.count && (list.check & 0x7f) === v) f.lists.push({ names: list.names, current: list.current });
        else f.dropped++;
        list = null;
      }
    };
    f.out = { id: id + "-out", name, state: "connected", type: "output", send(d) {
      if (f.out.state !== "connected") throw new Error("InvalidStateError");
      f.take(d);
    } };
    f.inp = { id: id + "-in", name, state: "connected", type: "input", onmidimessage: null };
    // "Who is there": a good state is answered with the FM-1's ID and what it is doing (the firmware answers at once
    // to a new host and then every five seconds at most; this one answers every state). devId undefined: an FM-1
    // with older firmware, which says nothing; null: one with no ID.
    f.here = (devId, flags) => {
      const noId = devId === null, id = noId ? 0 : devId, fl = (flags | (noId ? 0x40 : 0)) & 0x7f;
      const vals = [(id >> 14) & 3, (id >> 7) & 0x7f, id & 0x7f, fl];
      return vals.map((v, i) => [0xbf, 61 + i, v]).concat([[0xbf, 65, vals.reduce((a, b) => a ^ b, 0x4d)]]);
    };
    f.answer = () => { if (f.devId !== undefined) for (const m of f.here(f.devId, f.flags || 0)) f.say(m); };
    f.say = (bytes) => { if (f.inp.onmidimessage) return f.inp.onmidimessage({ data: Uint8Array.from(bytes) }); };
    return f;
  }

  function make(names) {
    const fake = { fm1s: [], n: 0 };
    const access = { inputs: new Map(), outputs: new Map(), onstatechange: null, sysexEnabled: false };
    const other = { id: "iac-out", name: "IAC Driver Bus 1", state: "connected", type: "output", got: [], send(d) { other.got.push(Array.from(d)); } };
    access.outputs.set(other.id, other);
    fake.other = other;
    fake.plug = (name) => {
      const f = Fm1(name, "fm" + ++fake.n);
      fake.fm1s.push(f);
      access.outputs.set(f.out.id, f.out); access.inputs.set(f.inp.id, f.inp);
      if (access.onstatechange) access.onstatechange({ port: f.out });
      return f;
    };
    fake.unplug = (f) => {
      f.out.state = f.inp.state = "disconnected";
      access.outputs.delete(f.out.id); access.inputs.delete(f.inp.id);
      if (access.onstatechange) access.onstatechange({ port: f.out });
    };
    for (const n of names) fake.plug(n);
    fake.access = access;
    return fake;
  }

  g.FakeMidi = { make };
  if (typeof location !== "undefined") {
    const m = /fake=(\d)/.exec(location.hash);
    if (m) {
      const fake = make(Array.from({ length: +m[1] }, () => "ENSEMBLE FM-1"));
      fake.fm1s.forEach((f, i) => { f.devId = [0x3b9c, 0x0a01, 0xffff][i]; f.flags = i === 1 ? 3 : 0; });
      g.__fake = fake;
      Object.defineProperty(navigator, "requestMIDIAccess", { configurable: true, value: async () => fake.access });
    }
  }
})(typeof window !== "undefined" ? window : globalThis);

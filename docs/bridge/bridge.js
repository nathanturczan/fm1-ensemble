// SPDX-License-Identifier: MPL-2.0
// Copyright (C) 2026 fm1-ensemble contributors
//
// The bridge itself, apart from the page and from where the room comes from: it is given a room's fields as they
// change and the time as it passes, and sends the harmonic state to every FM-1 on Web MIDI (docs/PROTOCOL.md), as
// the loop of tools/room_bridge.py does: a state when it changes and again every `repeat` seconds (an FM-1 that
// hears none for 15 says LOST), what comes next when that alone changes, the beat if the bar is counted here, and
// the list of ensembles when an FM-1 asks for it with SEL. docs/bridge/test/ runs it against a pretend FM-1.
import * as sn from "./snstate.js";

const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);

export class Bridge {
  // midi: a MIDIAccess. list(): a promise of [[id, name]]. onChoose(id, name): an FM-1 chose an ensemble.
  // onSent(info): something was sent (for the page to show).
  // onHere(lines): the FM-1s that say they are there changed (this.here has them).
  constructor({ midi, list, onChoose = () => {}, onSent = () => {}, onHere = () => {}, match = "FM-1", repeat = 5 }) {
    Object.assign(this, { midi, list, onChoose, onSent, onHere, match: match.toLowerCase(), repeat });
    this.here = new sn.Here(); this.now = 0; this.active = true;
    this.rid = ""; this.title = null; this.cur = null; this.nxt = null;
    this.last = null; this.nxtSent = null; this.sentAt = -Infinity; this.own = null; this.bar = [4, 4];
    this.offered = []; this.heard = new Map(); this.seen = "";
    this.listen();
  }

  named(ports) {
    return Array.from(ports.values()).filter((p) => (p.name || "").toLowerCase().includes(this.match) &&
      p.state !== "disconnected").sort((a, b) => (a.name + a.id < b.name + b.id ? -1 : 1));
  }

  outs() { return this.named(this.midi.outputs); }

  // Hear every FM-1's input (its SEL asks for the ensembles), and let a newly plugged FM-1 have the state at once.
  listen() {
    for (const p of this.named(this.midi.inputs))
      if (!this.heard.has(p.id)) {
        this.heard.set(p.id, p);
        p.onmidimessage = (e) => this.fromFm1(e.data, p.id);
      }
    for (const [id, p] of this.heard)
      if (!this.midi.inputs.has(id) || p.state === "disconnected") { p.onmidimessage = null; this.heard.delete(id); }
    const seen = this.outs().map((p) => p.id).join("|");
    if (seen !== this.seen) { this.seen = seen; this.last = null; }
  }

  send(msgs) {
    const outs = this.outs();
    for (const o of outs)
      try { for (const m of msgs) o.send(m); } catch (_) { /* unplugged since it was listed */ }
    return outs.map((o) => o.name);
  }

  // Follow another ensemble: nothing is sent until its fields arrive.
  follow(rid, title = null) {
    this.rid = rid; this.title = title; this.cur = null; this.nxt = null; this.last = null; this.nxtSent = null;
  }

  // The ensemble is gone (deleted, or its room closed): nothing more is sent, so the FM-1s say LOST after their 15
  // seconds, as they do when tools/room_bridge.py stops at a room that is not there. If it comes back, room() again.
  gone() { this.cur = null; this.nxt = null; this.last = null; this.nxtSent = null; }

  // Stopped (active false), the bridge sends nothing and answers nothing; started again, the state goes at once.
  run(on) { this.active = !!on; this.last = null; }

  // The room's fields, as they are now.
  room(data) {
    this.cur = sn.stateOf(data);
    this.nxt = sn.nextOf(data);
    this.title = typeof data.roomName === "string" ? data.roomName : this.rid;
  }

  // Count the bar here ([num, den]), or not (null).
  ownBeat(bar) {
    this.own = bar ? new sn.OwnBeat(bar[0], bar[1]) : null;
    if (bar) this.bar = bar;
  }

  nextArgs(st) { return this.nxt && !same(this.nxt, st.slice(0, 4)) ? this.nxt : []; }

  // Call often (every 20 ms or so) with the time in seconds.
  tick(now) {
    this.now = now;
    if (!this.active) return;
    const quiet = this.here.gone(now);
    if (quiet.length) this.onHere(quiet);
    const st = this.cur;
    if (!st) return;
    if (this.own) {
      const place = this.own.poll(st[4], now);
      if (place !== null) this.send(sn.encodeBeat(this.bar[0], this.bar[1], sn.PLAY_UNKNOWN, place));
    }
    const key = JSON.stringify(st.slice(0, 8).concat([st[9], this.title || this.rid]));   // (the ensemble renamed is a change too)
    if (key !== this.last || now - this.sentAt >= this.repeat) {
      const names = this.send(sn.encode(st[0], st[1], st[2], st[3], st[4], st[5], this.title || this.rid, st[6], st[7], st[9])
        .concat(sn.encodeNext(...this.nextArgs(st))));
      this.nxtSent = this.nxt;
      this.onSent({ state: st, next: this.nextArgs(st), to: names, title: this.title || this.rid,
                    changed: key !== this.last });
      this.last = key; this.sentAt = now;
    } else if (!same(this.nxt, this.nxtSent)) {            // what comes next changed, the harmony did not
      const names = this.send(sn.encodeNext(...this.nextArgs(st)));
      this.nxtSent = this.nxt;
      this.onSent({ state: st, next: this.nextArgs(st), to: names, title: this.title || this.rid, changed: false });
    }
  }

  // A message from an FM-1: that it is there (docs/PROTOCOL.md "Who is there"), or SEL: it asks for the list (0),
  // then names its choice (1 and up).
  async fromFm1(d, source = "") {
    if (!this.active || !d || d.length !== 3 || d[0] !== sn.STATUS) return;
    if (d[1] >= sn.CC_HERE && d[1] <= sn.CC_HERE_END) {
      const lines = this.here.feed(source, d[1], d[2], this.now);
      if (lines.length) this.onHere(lines);
      return;
    }
    if (d[1] !== sn.CC_PICK) return;
    const value = d[2];
    try {
      if (value === 0) {
        const offered = await this.list();
        if (!this.active) return;                          // (stopped while the list was fetched)
        this.offered = offered;
        const ids = this.offered.map((r) => r[0]);
        this.send(sn.encodeList(this.offered.map((r) => r[1]), ids.includes(this.rid) ? ids.indexOf(this.rid) : null));
      } else if (this.active && value <= this.offered.length) {
        const [id, name] = this.offered[value - 1];
        this.onChoose(id, name);
      }
    } catch (_) { /* no connection: no list */ }
  }
}

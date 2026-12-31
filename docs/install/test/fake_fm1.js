/* SPDX-License-Identifier: MPL-2.0
   A pretend FM-1 on a pretend Web MIDI, for testing the installer page without the instrument. It plays the FM-1's
   side of the update: it says who it is, and on the upgrade command it asks for parts of the package and checks
   every answer byte for byte, first as the running firmware (then it leaves and comes back as the update loader,
   under another port name), then as the loader (then it comes back as the new firmware). It is modelled on
   fm1-base's own pretend FM-1s (base/tests/install_test.py FakeFM1 and base/tests/installer_boot_test.mjs), not on
   the real loader's code: the real loader is tested in fm1-base (tests/installer_fast_test.mjs).

   A plain script, so a browser test can add it before the page's own (it then stands in for
   navigator.requestMIDIAccess when the address ends in #fake=MODE) and node can run it (test/run_node.mjs).

   new FakeFM1({ raw, mode, ... }).access is the MIDIAccess. Modes:
     ok        an FM-1 running this firmware: the whole install
     other     another instrument answers on an FM-1's port name (the page must refuse it)
     silent    a port with an FM-1's name that answers nothing
     stall     the running firmware stops asking part way through its check (nothing was written)
     unplug    the cable comes out while the loader writes
     again     the loader asks for one part twice (a read it did not take), then goes on
     nowifi    an older firmware, with no Wi-Fi commands
     loader    found already in update mode: an install that was cut off
     wrongback after the write it names itself something else */
(function (g) {
  const BLOCKS = 20, BLK = 0x30, KEEP = 0x2F;
  const HS_QUERY = [0xF0, 0x00, 0x32, 0x45, 0x00, 0x00, 0x00, 0x40, 0x7F, 0xF7];
  const HS_FULL = [0xF0, 0x00, 0x32, 0x45, 0x08, 0x00, 0x00, 0x40, 0x00, 0x7E, 0x01, 0xF7];
  const UPGRADE = [0xF0, 0x22, 0x24, 0x35, 0x7F, 0xF7];
  const CHECK_END = 0xE0000000, WRITE_END = 0xF0000000;

  function pack7(data) {
    const out = []; let acc = 0, nb = 0;
    for (const b of data) { acc |= b << nb; nb += 8; while (nb >= 7) { out.push(acc & 0x7F); acc >>>= 7; nb -= 7; } }
    if (nb) out.push(acc & 0x7F);
    return out;
  }
  function unpack7(s) {
    const out = []; let acc = 0, nb = 0;
    for (const b of s) { acc |= (b & 0x7F) << nb; nb += 7; while (nb >= 8) { out.push(acc & 0xFF); acc >>>= 8; nb -= 8; } }
    return out;
  }
  /* the bytes the FM-1 addresses: the package without the marker byte after each of its first 20 blocks */
  function logical(raw) {
    const out = [];
    for (let i = 0; i < raw.length; i++) if (!(i < BLOCKS * BLK && i % BLK === KEEP)) out.push(raw[i]);
    return Uint8Array.from(out);
  }

  class Port {
    constructor(dev, kind, name) {
      this.dev = dev; this.type = kind; this.name = name; this.id = kind + ":" + name; this.manufacturer = "";
      this.state = "disconnected"; this.connection = "closed"; this.onmidimessage = null; this.ears = new Set();
    }
    async open() { this.connection = "open"; return this; }
    async close() { this.connection = "closed"; return this; }
    addEventListener(t, f) { if (t === "midimessage") this.ears.add(f); }
    removeEventListener(t, f) { this.ears.delete(f); }
    send(bytes) {
      if (this.state !== "connected") throw new Error("InvalidStateError: the port is gone");
      this.dev.rx(this.name, Array.from(bytes));
    }
    deliver(bytes) {
      const ev = { data: Uint8Array.from(bytes) };
      if (this.onmidimessage) this.onmidimessage(ev);
      for (const f of this.ears) f(ev);
    }
  }

  class FakeFM1 {
    constructor(o = {}) {
      this.mode = o.mode || "ok";
      this.identity = o.identity || (this.mode === "other" ? "SMK-37_1000" : "FM-1_5700");
      this.after = o.after || (this.mode === "wrongback" ? "FM-1_6010" : "FM-1_5700");
      this.portName = o.port || "ENSEMBLE FM-1";
      this.loaderName = "Felucca Update";
      this.writeBytes = o.writeBytes || 0x10000;   /* how much of the package the loader reads */
      this.gap = o.gap == null ? 300 : o.gap;       /* ms off the bus at each restart */
      this.image = o.raw ? logical(o.raw) : null;
      this.fetchPkg = o.fetchPkg || null;           /* async () => Uint8Array, when raw is not given */
      this.stat = { upgrades: 0, served: 0, bad: 0, checked: false, written: false, restarts: 0, sent: 0 };
      const mk = (n) => ({ i: new Port(this, "input", n), o: new Port(this, "output", n) });
      this.app = mk(this.portName); this.ldr = mk(this.loaderName);
      this.access = { sysexEnabled: true, onstatechange: null,
        inputs: new Map([["a", this.app.i], ["l", this.ldr.i]]), outputs: new Map([["a", this.app.o], ["l", this.ldr.o]]) };
      this.waiting = null; this.queue = [];
      this.plug(this.mode === "loader" ? "loader" : "app");
    }
    plug(what) {                                    /* "app", "loader", or null: off the bus */
      this.running = what; this.waiting = null; this.queue = [];
      for (const [k, p] of [["app", this.app], ["loader", this.ldr]]) p.i.state = p.o.state = k === what ? "connected" : "disconnected";
      if (this.access.onstatechange) this.access.onstatechange({});
    }
    restart(as) { this.plug(null); this.stat.restarts++; setTimeout(() => { if (as === "app") this.identity = this.after; this.plug(as); }, this.gap); }
    tx(bytes) {
      const p = this.running === "loader" ? this.ldr.i : this.app.i;
      setTimeout(() => { if (p.state === "connected") p.deliver(bytes); }, 1);
    }
    ident(text) {
      const b = new Array(27).fill(0);
      [...text].forEach((c, k) => { b[k] = c.charCodeAt(0); });
      let s = 0; for (const x of b) s += x;
      this.tx([0xF0, ...pack7([0, 0x59, 0x11, 27, 0, 0, ...b, ~s & 0xFF]), 0xF7]);
    }
    ask(addr, len) {
      this.waiting = { addr, len };
      const u = [0, 0x59, 0x30, 8, 0, 0, 0, addr & 0xFF, (addr >>> 8) & 0xFF, (addr >>> 16) & 0xFF, (addr >>> 24) & 0xFF, len & 0xFF, (len >> 8) & 0xFF, 0];
      let s = 0; for (let i = 6; i < 14; i++) s += u[i];
      this.tx([0xF0, ...pack7([...u, ~s & 0xFF]), 0xF7]);
    }
    next() { if (this.queue.length) this.ask(...this.queue.shift()); }
    /* the Wi-Fi commands (device/main_fm1.c wifi_frame): two networks heard, the password "practice-only" */
    wifi(d) {
      const w = (this.w ||= { state: "off", net: "-", why: "", saved: [], nets: ["-71 1 ch11 Cafe Upstairs", "-44 1 ch6 HALL 5", "-50 0 ch1 Open Net", "-60 1 ch3 Nathan\x62\x00\x19s"] });
      const say = (t) => this.tx([0xF0, 0x7D, 0x4C, 0x57, 0x10, ...[...t].map((c) => c.charCodeAt(0) & 127), 0xF7]);
      const op = d[4], a = Array.from(d.slice(5, -1));
      if (op === 1 && w.state === "off") { w.state = "starting"; setTimeout(() => { w.state = "on"; }, 700); }
      if (op === 3) w.scanned = Date.now();
      if (op === 4) say(`${w.state} ${w.net} ${w.state === "connected" ? "192.168.1.20" : "0.0.0.0"} -47 rx 55/s 0 ${w.why}`);
      if (op === 5) w.saved.forEach(say);
      if (op === 6) w.saved.splice(a[0], 1);
      if (op === 7) {
        const [n, p] = String.fromCharCode(...a.reduce((o, x, i) => (i & 1 ? o[o.length - 1] |= x : o.push(x << 4), o), [])).split("\0");
        this.stat.joined = [n, p];
        w.state = "joining"; w.why = "";
        setTimeout(() => {
          const there = w.nets.some((x) => x.endsWith(" " + n));
          if (there && p === "practice-only") { w.state = "connected"; w.net = n; w.saved.unshift(n); }
          else { w.state = "failed"; w.why = there ? "wrong password?" : "not found"; }
        }, 1500);
      }
      if (op === 8 && w.scanned && Date.now() - w.scanned > 900) w.nets.forEach(say);
      this.tx([0xF0, 0x7D, 0x4C, 0x57, 0x11, 0xF7]);
    }
    async rx(port, d) {
      this.stat.sent++;
      const loader = this.running === "loader", same = (a) => d.length === a.length && d.every((x, i) => x === a[i]);
      if (this.mode === "silent") return;
      if (d[0] === 0xF0 && d[1] === 0x7D && d[2] === 0x4C && d[3] === 0x57) { if (!loader && this.mode !== "nowifi") this.wifi(d); return; }
      const short = this.identity.replace(/^([^_]+_\d{3}).*$/, "$1");
      if (same(HS_QUERY)) { this.ident(loader ? "ota-" + short : short); return; }
      if (same(HS_FULL)) { if (!loader) this.ident(this.identity); return; }
      if (same(UPGRADE)) {
        if (!this.image && this.fetchPkg) this.image = logical(await this.fetchPkg());
        this.stat.upgrades++;
        if (loader) {
          this.queue = [];
          for (let a = 0x400; a < 0x400 + this.writeBytes; a += 512) {
            this.queue.push([a, 512]);
            if (this.mode === "again" && a === 0x400 + 512 * 5) this.queue.push([a, 512]);
          }
          this.queue.push([WRITE_END, 8]);
        } else this.queue = [[0, 64], [0x40, 160], [0x1000, 512], [0x1200, 512], [CHECK_END, 8]];
        this.next();
        return;
      }
      if (!this.waiting || d[0] !== 0xF0) return;       /* (the fast install's hello: this loader says nothing) */
      const u = unpack7(d.slice(1, -1)), { addr, len } = this.waiting;
      if (u[2] !== 0x30) return;
      const end = addr >= CHECK_END;
      const want = end ? [..."success"].map((c) => c.charCodeAt(0)).concat(0) : Array.from(this.image.subarray(addr, addr + len));
      const got = u.slice(14, 14 + want.length);
      if (got.length !== want.length || got.some((x, i) => x !== want[i])) this.stat.bad++;
      this.waiting = null;
      this.stat.served++;
      if (this.mode === "stall" && !loader && this.stat.served >= 2) return;
      if (this.mode === "unplug" && loader && this.stat.served >= 30) { this.plug(null); return; }
      if (addr === CHECK_END) { this.stat.checked = true; this.restart("loader"); return; }
      if (addr === WRITE_END) { this.stat.written = true; this.restart("app"); return; }
      this.next();
    }
  }

  g.FakeFM1 = FakeFM1;
  /* in a browser test: #fake=MODE (and &pkg=PATH, the package to check the answers against) */
  if (g.location && g.navigator && /[#&]fake=/.test(g.location.hash)) {
    const q = new URLSearchParams(g.location.hash.slice(1));
    const dev = new FakeFM1({ mode: q.get("fake"), gap: 300,
      fetchPkg: async () => new Uint8Array(await (await fetch(q.get("pkg"))).arrayBuffer()) });
    g.__fake = dev;
    Object.defineProperty(g.navigator, "requestMIDIAccess", { configurable: true, value: async () => dev.access });
  }
})(typeof window !== "undefined" ? window : globalThis);

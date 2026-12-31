#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 fm1-ensemble contributors
"""Follow a Scale Navigator ensemble room and pass its scale, chord, and tempo to FM-1s (docs/PROTOCOL.md).

  tools/room_bridge.py                                the ensemble followed last time (the first time: LA Laptop
                                                      Orchestra), to every MIDI output whose name contains FM-1
  tools/room_bridge.py "LA Laptop Orchestra"          any ensemble, by its name in the Dashboard or by its id
  tools/room_bridge.py ROOM --port NAME --every 0.5

While it runs, SEL on an FM-1 lists the ensembles anyone may join (the ones Ensemble Jammer's lobby lists), and SEL
again follows the one chosen: every FM-1 on this computer then follows it.

  tools/room_bridge.py --ble                          without the cable: over Bluetooth MIDI to every FM-1 in range
                                                      (needs bleak; the FM-1 must not be connected to another host)
  tools/room_bridge.py --room-only                    the room alone, with the Dashboard plugin open on this computer

While the Dashboard plugin runs on this computer its scale and chord are taken straight from it (no internet in
between), and from the room again when it stops.

  tools/room_bridge.py --clock "IAC Driver Bus 1"     the beat too: MIDI clock from a DAW (Ableton: Preferences,
                                                      Link Tempo MIDI, Sync on for that output). The FM-1s' beat and
                                                      bar line are the DAW's, its tempo is theirs, and with FOLLOW
                                                      HOST at PLAY its start and stop are PLAY's. MIDI clock does not
                                                      say the time signature: --bar 3/4 (4/4 if not given)
  tools/room_bridge.py --own-beat                     no DAW: the bridge counts the bar itself at the room's tempo,
                                                      so every FM-1 on it has one downbeat

  tools/room_bridge.py --auto --udp                   whichever way there is: the cable, Bluetooth for an FM-1 taken
                                                      off it, and Wi-Fi

  tools/room_bridge.py --udp                          over Wi-Fi as well: to every FM-1 that has
                                                      joined this computer's network (docs/PROTOCOL.md "Over Wi-Fi")

The harmony the host is about to move to (the Dashboard's hover, or a prewritten piece's next change) is passed on
as it is seen in the room, so an FM-1's bass can lead into it.

Joins as an anonymous guest, the way strudel-scalenav does, and only reads the room. This first version asks the
room for its state every --every seconds (strudel-scalenav listens instead); a browser bridge is issue #1.
Pitches between the keys (quarter tones) go as bent keys: the 12-key rule, tools/twelvekey.py. Needs mido with python-rtmidi.
"""
import argparse, json, os, pathlib, re, secrets, struct, sys, time, urllib.error, urllib.parse, urllib.request

import snstate
import twelvekey

# Scale Navigator's public web client configuration (the same one strudel-scalenav ships).
API_KEY = "AIzaSyBiTTX24mBjypGdel2ARBx0UUvFQEaRDf4"
PROJECT = "scale-navigator-ensemble"
GUEST = pathlib.Path.home() / ".config" / "fm1-ensemble" / "guest.json"
CHOICE = GUEST.with_name("room.txt")            # the ensemble followed last
FEATURED = "la-laptop-orchestra"                # first in the list, as in Ensemble Jammer


def post(url, body):
    req = urllib.request.Request(url, json.dumps(body).encode(), {"Content-Type": "application/json"})
    return json.load(urllib.request.urlopen(req, timeout=10))


def guest_token():
    """An ID token for an anonymous guest, kept between runs so each run is the same guest."""
    saved = json.loads(GUEST.read_text()) if GUEST.exists() else {}
    if saved.get("expires", 0) > time.time() + 60:
        return saved["id"]
    if saved.get("refresh"):
        r = post("https://securetoken.googleapis.com/v1/token?key=" + API_KEY,
                 {"grant_type": "refresh_token", "refresh_token": saved["refresh"]})
        saved = {"id": r["id_token"], "refresh": r["refresh_token"], "expires": time.time() + int(r["expires_in"])}
    else:
        r = post("https://identitytoolkit.googleapis.com/v1/accounts:signUp?key=" + API_KEY,
                 {"returnSecureToken": True})
        saved = {"id": r["idToken"], "refresh": r["refreshToken"], "expires": time.time() + int(r["expiresIn"])}
    GUEST.parent.mkdir(parents=True, exist_ok=True)
    GUEST.write_text(json.dumps(saved))
    GUEST.chmod(0o600)
    return saved["id"]


def plain(v):
    """A Firestore REST value as a Python one."""
    if "mapValue" in v:
        return {k: plain(x) for k, x in v["mapValue"].get("fields", {}).items()}
    if "arrayValue" in v:
        return [plain(x) for x in v["arrayValue"].get("values", [])]
    if "integerValue" in v:
        return int(v["integerValue"])
    if "nullValue" in v:
        return None
    return next(iter(v.values()))


def room(room_id):
    url = "https://firestore.googleapis.com/v1/projects/%s/databases/(default)/documents/rooms/%s" % (PROJECT, urllib.parse.quote(room_id, safe=""))
    req = urllib.request.Request(url, headers={"Authorization": "Bearer " + guest_token()})
    doc = json.load(urllib.request.urlopen(req, timeout=10))
    return {k: plain(v) for k, v in doc.get("fields", {}).items()}


def listed():
    """[(id, name)] of the ensembles anyone may join, as Ensemble Jammer's lobby lists them: the newest first, the
    house ensemble at the top, rehearsal rooms left out (they are joined by their code only)."""
    url = ("https://firestore.googleapis.com/v1/projects/%s/databases/(default)/documents/rooms?pageSize=200"
           "&orderBy=createdAt%%20desc&mask.fieldPaths=roomName&mask.fieldPaths=roomType" % PROJECT)
    req = urllib.request.Request(url, headers={"Authorization": "Bearer " + guest_token()})
    out = []
    for d in json.load(urllib.request.urlopen(req, timeout=10)).get("documents", []):
        rid = d["name"].rsplit("/", 1)[1]
        f = {k: plain(v) for k, v in d.get("fields", {}).items()}
        name = f.get("roomName") if isinstance(f.get("roomName"), str) else rid
        if f.get("roomType") == "rehearsal" or rid.startswith("rehearse-") or name == "Private Rehearsal":
            continue
        out.append((rid, name))
    out.sort(key=lambda r: r[0] != FEATURED)
    return out[:snstate.LIST_MAX]


class Lead:
    """Who leads: the Dashboard plugin on this computer, or the room. The plugin's word comes sooner, but it is the
    ensemble's only while the plugin hosts it. When the room moves to a harmony the plugin has not said, someone else
    leads there, and the plugin is left alone until the room says after it again."""
    ECHO = 20.0                                 # seconds the room may take to repeat what the plugin said

    def __init__(self):
        self.said, self.room, self.hosts = [], None, True

    def plugin(self, key, now):
        self.said = [(t, k) for t, k in self.said if now - t < self.ECHO] + [(now, key)]

    def heard(self, key, now):
        """the room's harmony, each time it is read; -> whether the plugin leads"""
        if key is not None and key != self.room:
            if self.room is not None:
                last = self.said[-1:]           # (the plugin's present harmony may be an old one, still)
                self.hosts = any(k == key and (now - t < self.ECHO or (t, k) in last) for t, k in self.said)
            self.room = key
        return self.hosts


class Known:
    """The FM-1s that have been on this computer's cable, by their IDs: those Bluetooth goes looking for in --auto."""
    FILE = GUEST.with_name("fm1s.txt")

    def __init__(self):
        try:
            self.ids = set(self.FILE.read_text().split())
        except OSError:
            self.ids = set()
        self.cabled = set()                     # .. and those on it now

    def on_cable(self, ids):
        self.cabled = set(ids)
        new = self.cabled - self.ids
        if new:
            self.ids |= new
            tried(lambda: (self.FILE.parent.mkdir(parents=True, exist_ok=True),
                           self.FILE.write_text("\n".join(sorted(self.ids)) + "\n")), "the FM-1's ID was not kept")

    def missing(self):
        return self.ids - self.cabled

    def wants(self, name):
        return (name or "").split(" ")[-1].upper() in self.missing()


class Ble:
    """Bluetooth MIDI to every FM-1 advertising nearby, through bleak, on a thread of its own. send() takes
    (status, d1, d2) messages; pending() gives the control changes the FM-1s sent."""
    SERVICE = "03b80e5a-ede8-4b33-a751-6ce34ec4c700"
    CHAR = "7772e5db-3868-4112-a1a9-f2669d106bf3"
    GAP = 0.03                                  # seconds between a state's packets: writes without response are not
                                                # flow-controlled, and a state with tunings is five packets back to
                                                # back at the FM-1's 61-byte payload; one lost and the commit fails

    def __init__(self, name, known=None):
        import asyncio, threading
        self.known = known                   # (--auto: only these, and only while they are off the cable)
        self.name, self.links, self.inbox, self.asyncio = name.lower(), {}, [], asyncio
        self.loop = asyncio.new_event_loop()
        threading.Thread(target=self.loop.run_forever, daemon=True).start()
        asyncio.run_coroutine_threadsafe(self.watch(), self.loop)

    async def watch(self):
        from bleak import BleakClient, BleakScanner
        if self.known is not None:
            await self.watch_known(BleakClient, BleakScanner)
        while True:
            try:
                found = await BleakScanner.discover(timeout=4.0, service_uuids=[self.SERVICE])
                for d in found:
                    if d.address in self.links or self.name not in (d.name or "").lower():
                        continue
                    c = BleakClient(d, disconnected_callback=lambda c, a=d.address: self.links.pop(a, None))
                    await c.connect()
                    await c.start_notify(self.CHAR, self.heard)
                    self.links[d.address] = (c, d.name)
                    print(time.strftime("%H:%M:%S"), "Bluetooth:", d.name, "connected", flush=True)
            except Exception as e:           # the radio off, a link dropped while connecting: look again
                print("Bluetooth: %s" % e, file=sys.stderr, flush=True)
            await self.asyncio.sleep(3.0)

    async def watch_known(self, client, scanner):
        """--auto: an FM-1 of ours off the cable is looked for at once, and let go when it is back on it. One that is not
        found (switched off) is looked for less often after two minutes."""
        since, told = None, None
        await self.asyncio.sleep(8.0)            # (one on the cable has said so by then)
        while True:
            try:
                for a, (c, n) in list(self.links.items()):
                    if not self.known.wants(n):
                        self.links.pop(a, None)
                        await c.disconnect()
                        print(time.strftime("%H:%M:%S"), "Bluetooth:", n, "is on the cable again", flush=True)
                left = self.known.missing() - {n.split(" ")[-1].upper() for _, n in self.links.values()}
                if not left:
                    since = None
                    await self.asyncio.sleep(0.3)
                    continue
                since = since or time.monotonic()
                d = await scanner.find_device_by_filter(
                    lambda d, ad: self.known.wants(ad.local_name or d.name) and d.address not in self.links, timeout=6.0)
                if d and self.known.wants(d.name):
                    c = client(d, disconnected_callback=lambda c, a=d.address: self.links.pop(a, None))
                    await self.asyncio.wait_for(c.connect(), 12)
                    await c.start_notify(self.CHAR, self.heard)
                    self.links[d.address] = (c, d.name)
                    print(time.strftime("%H:%M:%S"), "Bluetooth:", d.name, "connected", flush=True)
                elif time.monotonic() - since > 120:
                    await self.asyncio.sleep(8.0)
                told = None
            except Exception as e:           # (the radio off, no permission, a link dropped while connecting)
                if told != str(e):
                    told = str(e)
                    print("Bluetooth: %s" % (e or type(e).__name__), file=sys.stderr, flush=True)
                await self.asyncio.sleep(2.0)

    def heard(self, _, data):
        """A Bluetooth MIDI packet: a header, then timestamped messages. The three-byte ones are kept."""
        self.inbox += ble_messages(data)

    def pending(self):
        got, self.inbox = self.inbox, []
        return got

    async def write(self, msgs):
        for c, _ in list(self.links.values()):
            room = max(20, c.mtu_size - 3)
            pkt, first = bytearray([0x80]), True
            for m in msgs:
                if len(pkt) + 4 > room:
                    await c.write_gatt_char(self.CHAR, bytes(pkt), response=False)
                    pkt, first = bytearray([0x80]), False
                    await self.asyncio.sleep(self.GAP)
                pkt += bytes([0x80, *m])
            if len(pkt) > 1:
                await c.write_gatt_char(self.CHAR, bytes(pkt), response=False)

    def send(self, msgs):
        try:
            self.asyncio.run_coroutine_threadsafe(self.write(msgs), self.loop).result(5)
        except Exception as e:
            print("Bluetooth: %s" % e, file=sys.stderr, flush=True)
        return sorted(n for _, n in self.links.values())


class Udp:
    """Over Wi-Fi: each message a UDP datagram broadcast to the network, sent three times, since nobody acknowledges a
    broadcast (docs/PROTOCOL.md "Over Wi-Fi"), and to each FM-1 that has said it is there by its own address too: an
    access point holds broadcasts back, by some tenths of a second, while a phone on it sleeps. A newer message of a kind takes the place of the older one's repeats.
    send() takes (status, d1, d2) messages; pending() gives the control changes the FM-1s sent back."""
    PORT, HEAD, AGAIN = 15700, b"SNE\x01", (0.0, 0.02, 0.06)
    DIRECT, QUIET = 40, 25.0                    # so many FM-1s by address at most (each costs air time); seconds
                                                # without a word from one until it is left to the broadcasts
    SENDER = GUEST.with_name("sender.txt")

    def __init__(self, to="255.255.255.255"):
        import socket, threading
        self.to, self.queue, self.wake, self.failed, self.asked = to, {}, threading.Condition(), None, set()
        self.there = {}                      # (address, port) -> when it was last heard
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        self.sock.bind(("", 0))
        self.sock.setblocking(False)
        self.seq = secrets.randbelow(65536)
        try:                                 # the same sender from run to run: an FM-1 follows one at a time
            self.sender = int(self.SENDER.read_text()) & 0xFFFF
        except (OSError, ValueError):
            self.sender = secrets.randbelow(65536)
            tried(lambda: (self.SENDER.parent.mkdir(parents=True, exist_ok=True),
                           self.SENDER.write_text("%d\n" % self.sender)), "the sender's number was not kept")
        threading.Thread(target=self.run, daemon=True).start()

    @staticmethod
    def kind(cc):
        """The message a control change belongs to, or None for one that is not broadcast (a list of ensembles goes
        to the FM-1s that asked: answer())."""
        if snstate.CC_BEAT <= cc <= snstate.CC_BEAT_END:
            return "beat"
        if snstate.CC_NEXT <= cc <= snstate.CC_NEXT_END:
            return "next"
        return None if cc >= snstate.CC_PICK or snstate.CC_HERE <= cc <= snstate.CC_HERE_END else "state"

    @classmethod
    def packet(cls, sender, seq, stamp, pairs):
        return (cls.HEAD + struct.pack(">HHIB", sender, seq & 0xFFFF, stamp & 0xFFFFFFFF, len(pairs))
                + bytes(b for p in pairs for b in p))

    @classmethod
    def split(cls, msgs):
        """[(kind, [(cc, value)])], in the order the kinds first come"""
        out = {}
        for _, c, v in msgs:
            if cls.kind(c):
                out.setdefault(cls.kind(c), []).append((c, v))
        return list(out.items())

    def send(self, msgs):
        now = time.monotonic()
        with self.wake:
            for kind, pairs in self.split(msgs):
                p = self.packet(self.sender, self.seq, int(now * 1e6) >> 10, pairs)
                self.seq += 1
                self.there = {a: at for a, at in self.there.items() if now - at < self.QUIET}
                to = [(ip, self.PORT) for ip, _ in list(self.there)[:self.DIRECT]] + [(self.to, self.PORT)]
                self.queue[kind] = [(now + t, p, ip, port) for t in self.AGAIN for ip, port in to]
            self.wake.notify()

    def answer(self, msgs):
        """To the FM-1s that asked something since the last answer, and to nobody else"""
        now, pairs = time.monotonic(), [(c, v) for _, c, v in msgs]
        with self.wake:
            for ip, port in self.asked:
                p = self.packet(self.sender, self.seq, int(now * 1e6) >> 10, pairs)
                self.seq += 1
                self.queue[ip] = [(now + t, p, ip, port) for t in self.AGAIN]
            self.asked = set()
            self.wake.notify()

    def run(self):
        while True:
            with self.wake:
                due = [q[0][0] for q in self.queue.values() if q]
                now = time.monotonic()
                if not due or min(due) > now:
                    self.wake.wait(min(due) - now if due else None)
                    continue
                kind = min((q[0][0], k) for k, q in self.queue.items() if q)[1]
                _, p, ip, port = self.queue[kind].pop(0)
            try:
                self.sock.sendto(p, (ip, port))
                self.failed = None
            except OSError as e:             # (no network, or a full buffer: said once, the next one is tried)
                if self.failed != str(e):
                    self.failed = str(e)
                    print("Wi-Fi: %s" % e, file=sys.stderr, flush=True)

    @classmethod
    def read(cls, p):
        """The control changes of a datagram, [] for one that is not ours"""
        if len(p) < 13 or p[:4] != cls.HEAD or len(p) != 13 + 2 * p[12] or any(b & 0x80 for b in p[13:]):
            return []
        return list(zip(p[13::2], p[14::2]))

    def pending(self):
        """[(from, cc, value)]"""
        out = []
        for _ in range(500):
            try:
                p, back = self.sock.recvfrom(600)
            except OSError:
                break
            with self.wake:
                if self.read(p):
                    self.there[back] = time.monotonic()
                if any(c == snstate.CC_PICK for c, _ in self.read(p)):
                    self.asked.add(back)
            out += [("Wi-Fi", c, v) for c, v in self.read(p)]
        return out


class Local:
    """The Dashboard plugin's scale message on this computer's shared memory (Dashboard-Plugin, ScaleMessageShm.h;
    spec: harmony-core#1): the scale and chord as decimal pitches, written the moment the plugin changes them. Read
    here it reaches an FM-1 in milliseconds, with no internet in between; the room is still read for the tempo."""
    NAME, MAGIC, SIZE = "ScaleNavigatorScaleMessage", 0x534E534D, 784

    def __init__(self):
        self.mem, self.seq, self.tried = None, None, 0.0

    def drop(self):
        """Let go of the memory (a plugin loaded again makes a new one), and read the next message as new."""
        if self.mem is not None:
            try:
                self.mem.close()
            except (OSError, BufferError):
                pass
        self.mem, self.seq = None, None

    def open(self):
        if self.mem is None and time.time() - self.tried >= 1.0:      # no plugin: look again once a second
            self.tried = time.time()
            try:
                from multiprocessing import shared_memory, resource_tracker
                m = shared_memory.SharedMemory(name=self.NAME)
                try:                          # (ours to read, never to remove)
                    resource_tracker.unregister(m._name, "shared_memory")
                except Exception:
                    pass
                if m.size >= self.SIZE and struct.unpack_from("<I", m.buf, 0)[0] == self.MAGIC:
                    self.mem = m
            except (OSError, ValueError):
                pass
        return self.mem is not None

    def alive(self):
        """The plugin wrote its clock within the last ten seconds."""
        if self.open() and abs(time.time() * 1000 - struct.unpack_from("<Q", self.mem.buf, 16)[0]) < 10000:
            return True
        self.drop()
        return False

    def changed(self):
        """The message as a room's fields when it is new since the last call, else None."""
        if not self.open():
            return None
        for _ in range(8):                    # a sequence lock: odd, or moved while we read: again
            a = struct.unpack_from("<Q", self.mem.buf, 8)[0]
            b = bytes(self.mem.buf[:self.SIZE])
            if a % 2 == 0 and struct.unpack_from("<Q", self.mem.buf, 8)[0] == a:
                break
        else:
            return None
        if a == self.seq:
            return None
        self.seq = a
        text = lambda lo, hi: b[lo:hi].split(b"\0")[0].decode("utf-8", "replace")
        sroot, _, n, _ = struct.unpack_from("<ddii", b, 24)
        croot, cn, _ = struct.unpack_from("<dii", b, 464)
        n, cn = max(0, min(n, 32)), max(0, min(cn, 16))
        if not n:
            return None
        cname = text(608, 672)
        chord = {"pitchClasses": list(struct.unpack_from("<%dd" % cn, b, 480)), "name": cname} if cn else {}
        if cn and re.search(r"-\d+$", cname):      # "_m7-42": a chord of the Dashboard's own, which has a root
            chord["root"] = croot
        return {"scaleData": text(400, 464), "chordData": None, "chordInfo": chord,
                "scaleInfo": {"pitchClasses": list(struct.unpack_from("<%dd" % n, b, 48)), "root": sroot,
                              "name": text(304, 400)}}


class Clock:
    """The beat from a DAW's MIDI clock (24 to a quarter note, with start, continue, stop, and the song position):
    where it is in the bar, whether it plays, and its tempo. `tell(num, den, play, beat)` is called on each beat of
    the bar, as its clock arrives, and at a stop. MIDI clock carries no time signature: it is given (num, den)."""

    def __init__(self, num, den, tell):
        self.num, self.den, self.tell = num, den, tell
        self.count, self.playing, self.times, self.bpm = 0, False, [], None

    def heard(self, m, now=None):
        now = time.monotonic() if now is None else now
        per = 24 * 4 // self.den                 # clocks to a beat of the signature
        if m.type == "start":
            self.count, self.playing, self.times = 0, True, []
        elif m.type == "continue":
            self.playing, self.times = True, []
        elif m.type == "stop":
            if self.playing:
                self.playing = False
                self.tell(self.num, self.den, snstate.PLAY_STOPPED, (self.count % (per * self.num)) / per)
        elif m.type == "songpos":
            self.count = m.pos * 6               # a MIDI beat is a sixteenth: six clocks
        elif m.type == "clock" and self.playing:
            self.times = (self.times + [now])[-97:]
            if len(self.times) >= 25:            # the tempo over the last beats heard (four at most)
                self.bpm = 60.0 * (len(self.times) - 1) / 24.0 / (self.times[-1] - self.times[0])
            if self.count % per == 0:
                self.tell(self.num, self.den, snstate.PLAY_PLAYING, (self.count % (per * self.num)) // per)
            self.count += 1


class OwnBeat:
    """The bar counted here, at the tempo the FM-1s are given, from the moment the bridge starts: one downbeat for
    every FM-1 on this bridge. The transport is not said (each player's PLAY is their own)."""

    def __init__(self, num, den):
        self.num, self.den, self.at, self.beats, self.said = num, den, None, 0.0, -1

    def poll(self, bpm, now=None):
        """The place to say now, in beats of the bar, when a new beat has begun since the last one said; else None."""
        now = time.monotonic() if now is None else now
        if self.at is not None:
            self.beats += (now - self.at) * (bpm or 120.0) / 60.0 * self.den / 4.0
        self.at = now
        if int(self.beats) == self.said:
            return None
        self.said = int(self.beats)
        return self.beats % self.num


def next_of(data, tables):
    """What the room says comes next, as (scale mask, scale root, chord mask, chord root), or None: the host's
    hover (the Dashboard writes hoverScale / hoverChord while its pointer is over a target), else a prewritten
    piece's next change (nextScaleData / nextChordData). A next chord alone is in the scale there is."""
    for sk, ck in (("hoverScale", "hoverChord"), ("nextScaleData", "nextChordData")):
        sid, cid = data.get(sk), data.get(ck)
        si = data.get(sk + "Info") if sk.startswith("hover") else None
        ci = data.get(ck + "Info") if ck.startswith("hover") else None
        if not (sid or cid or si or ci):
            continue
        if not isinstance(sid, str):
            sid = None
        if not isinstance(cid, str):
            cid = None
        st = state_of({"scaleData": sid or data.get("scaleData"), "chordData": cid,
                       "scaleInfo": si if (si or sid) else data.get("scaleInfo"), "chordInfo": ci}, tables)
        if st:
            return st[:4]
    return None


def ble_messages(data):
    """The three-byte messages of one Bluetooth MIDI packet: a header, then messages, each with a timestamp before it
    and its status, or with the status left out when it is the one before's (running status: the FM-1 sends its
    five control changes of "I am here" that way, with or without a timestamp between them)."""
    out, status, i = [], None, 1
    while i < len(data):
        if data[i] & 0x80:                   # a timestamp, and after it a status or the next message's data
            i += 1
            if i < len(data) and data[i] & 0x80:
                if data[i] < 0xF8:           # (real-time bytes come between messages and change nothing)
                    status = data[i] if data[i] < 0xF0 else None
                i += 1
                if i < len(data) and data[i] & 0x80:
                    continue
        if i >= len(data):
            break
        need = 0 if status is None else 1 if 0xC0 <= status < 0xE0 else 2
        if need and i + need <= len(data) and not any(b & 0x80 for b in data[i:i + need]):
            if need == 2:
                out.append((status, data[i], data[i + 1]))
            i += need
        else:
            i += 1
    return out


def doc_of(data, tables, rid):
    """(state, next, title, bpm) of a room document, or None for one that cannot be read (a field of another kind
    than it should be: a room is anyone's to write)."""
    try:
        if not isinstance(data, dict):
            raise TypeError("not a document")
        seen = data.get("bpm")
        seen = seen if isinstance(seen, (int, float)) and not isinstance(seen, bool) and seen == seen else None
        return (state_of(data, tables), next_of(data, tables),
                data.get("roomName") if isinstance(data.get("roomName"), str) else rid, seen)
    except Exception:
        return None


def tried(do, what):
    """do(), whatever goes wrong in it said and left behind: 1 if it went through"""
    try:
        do()
        return 1
    except Exception as e:
        print("%s: %s" % (what, e), file=sys.stderr, flush=True)
        return 0


def numbers(pcs):
    return [p for p in pcs if isinstance(p, (int, float)) and not isinstance(p, bool)]


def port_names(lister, kept, match=""):
    """The MIDI ports whose names contain `match`, from `lister` (mido's get_input_names or get_output_names). The
    system's list can change while it is being read (a port plugged or unplugged), and the reading then fails: the
    ports `kept` from the last time are the answer, and the next pass looks again."""
    try:
        return sorted({n for n in lister() if match.lower() in n.lower()})
    except Exception as e:                   # (rtmidi's InvalidPortError, or whatever a backend raises)
        print("the MIDI ports changed while they were read (%s): looking again" % e, file=sys.stderr, flush=True)
        return sorted(kept)


def slug(name):
    """ "LA Laptop Orchestra" -> "la-laptop-orchestra": the room id the Dashboard gives an ensemble's name."""
    return re.sub(r"[^a-z0-9]+", "-", name.lower()).strip("-") or name


def state_of(data, tables):
    """(scale mask, scale root, chord mask, chord root, bpm, chord name, tuning, scale name, words, voicing) from a room
    document, or None. The room's own scaleInfo and chordInfo are enough; Ensemble Jammer's tables, if there, fill
    in an older room that carries ids only.

    A scale with pitches between the keys goes through the 12-key rule (tools/twelvekey.py): the mask is the keys
    it sits on, `tuning` how far each key is bent in tenths of a cent (None: no key is), and the chord, which a
    host sends in 12-key terms, is fitted to the scale's bent pitches first."""
    scales, chords = tables
    sid, cid = data.get("scaleData"), data.get("chordData")
    si, ci = data.get("scaleInfo") or {}, data.get("chordInfo") or {}
    known = snstate.scale_from_id(sid) if isinstance(sid, str) else None
    left, sname = [], ""
    if si.get("pitchClasses"):
        pcs, root = numbers(si["pitchClasses"]), si.get("root") or 0
    elif known:
        pcs, root = known
    elif sid in scales:
        pcs, root = scales[sid]["pitch_classes"], scales[sid]["root"]
    else:
        return None
    mask, offsets, stand_in, left = twelvekey.projection(pcs)
    tuning = [snstate.tenths(o) for o in offsets]
    bent = any(tuning)
    if isinstance(si.get("name"), str) and (bent or stand_in is None):
        sname = snstate.ascii_name(si["name"])   # a scale of the host's own: its name for it
    root = twelvekey.key_of(root, offsets, mask) if isinstance(root, (int, float)) else 0
    cm = cr = 0
    name = ""
    voicing = None
    if ci.get("pitchClasses") or ci.get("voicing"):
        named = isinstance(ci.get("root"), (int, float))
        cp, croot = twelvekey.fit_chord(numbers(ci.get("pitchClasses") or ci["voicing"]),
                                        ci["root"] if named else None, pcs)
        keys = [twelvekey.key_of(p, offsets, mask) for p in cp]
        left += [p for p, k in zip(cp, keys) if k is None]
        keys = [k for k in keys if k is not None]
        cm = snstate.mask_of(keys)
        cr = twelvekey.key_of(croot, offsets, mask) if named else None
        if cr is None:
            cr = keys[0] if keys else 0
        n = ci.get("name")
        if isinstance(n, str) and n.startswith("_"):   # "_m7-42": the type and a voicing's number, no root
            n = (snstate.PC_NAMES[cr % 12] + " " if named else "") + re.sub(r"-\d+$", "", n[1:])
        name = snstate.ascii_name(n) if isinstance(n, str) else ""
        voicing = ci.get("voicing") or (chords[cid]["original_voicing"] if cid in chords else None)
    elif cid in chords:
        cm, cr = snstate.mask_of(chords[cid]["original_voicing"]), chords[cid]["root"]
        name = snstate.chord_name(cid)
        voicing = chords[cid]["original_voicing"]
    # the chord's voicing: the pitches the host holds it at (the room's chordInfo.voicing, else the chord table's),
    # sent only when every note is a whole key of the chord as it is sent
    voicing = snstate.voicing_of(voicing, cm) if not bent else None
    bpm = data.get("bpm") if isinstance(data.get("bpm"), (int, float)) else None
    words = "%s | %s | %s bpm" % (sid, snstate.shown(name) if name else cid, bpm)   # (said with the signs; sent in ASCII)
    if bent:
        words += " | bent keys " + " ".join("%s%+g" % (snstate.PC_NAMES[k], tuning[k] / 10) for k in range(12) if tuning[k])
    if left:
        words += " | left out (no key for them) " + " ".join("%g" % p for p in left)
    if voicing:
        words += " | voicing " + " ".join(str(n) for n in voicing)
    return (mask, (root or 0) % 12, cm, cr % 12, bpm, name, tuple(tuning) if bent else None, sname, words, voicing)


def plainly(st):
    """doc_of()'s state as a person reads it: "D diatonic, G M7, 88 bpm"."""
    root, _, kind = st[8].split(" | ")[0].partition("_")
    scale = st[7] or (snstate.ROOTS[root] + " " + kind.replace("_", " ") if root in snstate.ROOTS and kind else "")
    return ", ".join(w for w in (snstate.shown(scale), snstate.shown(st[5] or ""), "%g bpm" % st[4] if st[4] else "") if w)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("room", nargs="?", help="the ensemble's name or its id: \"LA Laptop Orchestra\" or "
                                            "la-laptop-orchestra (default: the one followed last time)")
    ap.add_argument("--port", default="FM-1")
    ap.add_argument("--every", type=float, default=1.0, help="seconds between looks at the room (default 1)")
    ap.add_argument("--repeat", type=float, default=5.0,
                    help="seconds between repeats of an unchanged state, so an FM-1 plugged in later catches up and "
                         "every FM-1 knows the host is there (default 5)")
    ap.add_argument("--data", type=pathlib.Path, default=snstate.DATA)
    ap.add_argument("--once", action="store_true", help="send the room's state once and stop")
    ap.add_argument("--ble", action="store_true", help="over Bluetooth MIDI and not the cable (needs bleak)")
    ap.add_argument("--auto", action="store_true",
                    help="the cable, and over Bluetooth each FM-1 that has been on this computer's cable and is off it "
                         "(needs bleak); with --udp, Wi-Fi as well")
    ap.add_argument("--udp", metavar="ADDRESS", nargs="?", const="255.255.255.255",
                    help="over Wi-Fi too, to every FM-1 on this network (ADDRESS: the network's "
                         "broadcast address, when this computer is on several)")
    ap.add_argument("--lock", action="store_true",
                    help="the ensemble stays the one given here: SEL on an FM-1 lists that one alone (for a room of "
                         "players, where one of them would otherwise change it for all)")
    ap.add_argument("--local", action="store_true",
                    help="kept for old command lines: this is what happens anyway. While the Dashboard plugin runs "
                         "on this computer, the scale and chord come from its shared memory, within milliseconds of "
                         "a change, and from the room when it does not; the room is still read for the tempo and name")
    ap.add_argument("--room-only", action="store_true",
                    help="never the plugin on this computer: follow the room alone (someone else leads it)")
    ap.add_argument("--clock", metavar="PORT",
                    help="the beat from a DAW's MIDI clock on the MIDI input whose name contains PORT: the bar's "
                         "place, start and stop, and the tempo (which then is the DAW's, not the room's)")
    ap.add_argument("--own-beat", action="store_true",
                    help="count the bar here at the room's tempo, so the FM-1s on this bridge share a downbeat")
    ap.add_argument("--bar", default="4/4", help="the time signature said with the beat (default 4/4)")
    ap.add_argument("--report", action="store_true", help=argparse.SUPPRESS)    # (lines for helper/fm1_helper.py)
    ap.add_argument("--list", action="store_true", help="print the ensembles an FM-1 is offered, and stop")
    a = ap.parse_args()
    if a.list:
        for rid, name in listed():
            print("%-28s %s" % (rid, name))
        return
    import mido
    tables = ({}, {})
    if (a.data / "chords_no_supersets.json").exists():
        tables = (json.loads((a.data / "pressing_scale_dict.json").read_text()),
                  json.loads((a.data / "chords_no_supersets.json").read_text()))
    rid = a.room or (CHOICE.read_text().strip() if CHOICE.exists() else "") or FEATURED
    last, sent_at, looked_at, told, st, title = None, 0.0, 0.0, None, None, None
    try:
        room(rid)
    except urllib.error.HTTPError as e:      # not an id as given: the id made from the name
        if e.code == 404:
            rid = slug(rid)
    except (urllib.error.URLError, TimeoutError):
        pass
    unread = 0
    ins, offered = {}, []                    # the FM-1s' inputs, open; the list they were last sent
    ble = Ble(a.port) if a.ble else None
    known = Known() if a.auto and not a.ble else None
    air = Ble(a.port, known) if known else None      # (beside the cable, where --ble is in place of it)
    import signal
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))    # (told to stop: not a failure to be started again after)
    udp = Udp(a.udp) if a.udp else None

    def outs():                              # (a reading that fails: the outputs as last found)
        outs.last = port_names(mido.get_output_names, outs.last, a.port)
        return list(outs.last)

    outs.last = []

    import threading
    opened, gate = {}, threading.Lock()      # the FM-1s' outputs, kept open (a beat is said as it falls)

    def send(msgs, names=None):
        if udp:
            udp.send(msgs)
        return wired(msgs, names) + (["Wi-Fi"] if udp else [])

    def wired(msgs, names=None):
        if ble:
            return ble.send(msgs)
        with gate:
            names = outs() if names is None else names
            for n in set(opened) - set(names):   # an FM-1 unplugged
                opened.pop(n).close()
            for n in names:
                try:
                    if n not in opened:
                        opened[n] = mido.open_output(n)
                    for m in msgs:
                        opened[n].send(mido.Message.from_bytes(list(m)))
                except Exception:            # (unplugged, or gone since it was listed)
                    port = opened.pop(n, None)
                    if port:
                        port.close()
            return names + (["%s (Bluetooth)" % n for n in air.send(msgs)] if air and air.links else [])

    try:
        num, den = (int(x) for x in a.bar.split("/"))
        assert 1 <= num <= 32 and den in (2, 4, 8, 16)
    except (ValueError, AssertionError):
        sys.exit("--bar is a time signature: 4/4, 3/4, 6/8 (a lower number of 2, 4, 8, or 16)")
    wires = []                               # the FM-1s' outputs as last looked for (looking is slow)

    def say_beat(n, d, play, beat):          # (from the clock's own thread: at once)
        send(snstate.encode_beat(n, d, play, beat), None if ble else list(wires))

    clock = own = None
    if a.clock:
        ports = []
        for _ in range(10):                  # (a reading that fails is tried again, for two seconds)
            ports = port_names(mido.get_input_names, [], a.clock)
            if ports:
                break
            time.sleep(0.2)
        if not ports:
            sys.exit("no MIDI input named like %r. The inputs: %s"
                     % (a.clock, ", ".join(port_names(mido.get_input_names, []))))
        clock = Clock(num, den, say_beat)
        clock_port = mido.open_input(ports[0], callback=clock.heard)
        print("the beat is %s's MIDI clock, %d/%d" % (ports[0], num, den), flush=True)
    elif a.own_beat:
        own = OwnBeat(num, den)
        print("the beat is counted here, %d/%d" % (num, den), flush=True)
    nxt = nxt_sent = None                    # what comes next in the room; as last sent
    local = None if a.room_only else Local()
    near = near_st = bpm_seen = told_local = tempo = None
    box, reader, cur = {}, None, None        # the room is read on its own thread: a slow or stalled connection must
                                             # not stop the repeats, or the FM-1s say LOST with the bridge running

    def read(r):
        try:
            box["got"] = (r, room(r), None)
        except Exception as e:
            box["got"] = (r, None, e)

    parent, reported = os.getppid(), {}

    def report(kind, *words):                # --report: what the helper app's menu says, a line when it changes
        if a.report and reported.get(kind) != words:
            reported[kind] = words
            print("REPORT", kind, *words, sep="\t", flush=True)

    here, lead, links, spoke, cable = snstate.Here(), Lead(), set(), {}, {}
    while True:
        now = time.time()
        if a.report and os.getppid() != parent:
            return                           # (the app is gone: nobody could stop this)
        due = now - looked_at >= a.every     # the room
        if due:
            looked_at = now
            if a.once:
                read(rid)
            elif reader is None or not reader.is_alive():
                reader = threading.Thread(target=read, args=(rid,), daemon=True)
                reader.start()
        if local:                            # the plugin on this computer: its harmony, at once
            if local.alive():
                fresh = local.changed()
                if fresh:
                    near = fresh
                    fresh_st = doc_of(dict(near, bpm=bpm_seen), tables, rid)
                    if fresh_st and fresh_st[0]:
                        lead.plugin(fresh_st[0][:4], now)
                    near_st = (doc_of(dict(near, bpm=bpm_seen), tables, rid) or (near_st,))[0]
                    if told_local != "on":
                        told_local = "on"
                        print(time.strftime("%H:%M:%S"), "the Dashboard plugin on this computer leads", flush=True)
            elif near is not None:
                near = near_st = None
                last = None
                if told_local != "off":
                    told_local = "off"
                    print(time.strftime("%H:%M:%S"), "the plugin went quiet: the room leads", flush=True)
        got = box.pop("got", None)
        if got and got[0] == rid:
            _, data, e = got
            report("online", "1" if e is None or isinstance(e, urllib.error.HTTPError) else "0")
            if isinstance(e, urllib.error.HTTPError):
                if e.code == 404:
                    sys.exit("no ensemble with the id %r. Use the name it has in the Dashboard, or the last part of "
                             "its link." % rid)
                print("room %r: HTTP %s" % (rid, e.code), file=sys.stderr, flush=True)
            elif e is not None:
                if told != "down":
                    told = "down"
                    print("no connection (%s); the FM-1s keep the last harmony" % e, file=sys.stderr, flush=True)
            elif doc_of(data, tables, rid) is None:
                if not unread:               # (the last harmony stays; said once until one can be read again)
                    unread = 1
                    print("the room's document cannot be read: the FM-1s keep the last harmony", file=sys.stderr,
                          flush=True)
            else:
                cur, nxt, title, seen = doc_of(data, tables, rid)
                unread = 0
                if seen != bpm_seen:
                    bpm_seen = seen
                    if near is not None:
                        near_st = (doc_of(dict(near, bpm=bpm_seen), tables, rid) or (near_st,))[0]
                led = lead.hosts
                if lead.heard(cur[:4] if cur else None, now) != led and near is not None:
                    print(time.strftime("%H:%M:%S"), "the plugin on this computer leads again" if lead.hosts else
                          "the ensemble went its own way: the room leads, not the plugin on this computer", flush=True)
                if cur is None and told != "empty":
                    told = "empty"
                    print("%r has no scale yet: waiting for its host" % title, file=sys.stderr, flush=True)
        st = (near_st if lead.hosts or cur is None else None) or cur
        if st:
            report("room", title or rid, plainly(st))
        report("there", *sorted("cable" if src in ins else src for _, _, src in here.seen.values()))
        if st and clock and clock.bpm:       # the DAW's tempo is the tempo (to a fifth of a beat a minute, so the
            if abs(clock.bpm - (tempo or 0)) >= 0.2:     # clock's unevenness does not send the state over and over)
                tempo = round(clock.bpm, 1)
            st = st[:4] + (tempo,) + st[5:]
        if st and own:
            place = own.poll(st[4])
            if place is not None:
                send(snstate.encode_beat(num, den, snstate.PLAY_UNKNOWN, place), None if ble else list(wires))
        if st and (st[:8] + st[9:] + (title or rid,) != last or now - sent_at >= a.repeat):
            wires[:] = [] if ble else outs()
            names = send(snstate.encode(st[0], st[1], st[2], st[3], bpm=st[4], name=st[5], room=title or rid, tuning=st[6],
                                        scale_name=st[7], voicing=st[9])
                         + snstate.encode_next(*(nxt if nxt and nxt != st[:4] else ())), None if ble else list(wires))
            nxt_sent = nxt
            if st[:8] + st[9:] + (title or rid,) != last or told != tuple(names):
                print(time.strftime("%H:%M:%S"), title or rid, "|", st[8], "->", ", ".join(names) or "no FM-1 found",
                      flush=True)
                told = tuple(names)
            last, sent_at = st[:8] + st[9:] + (title or rid,), now
        elif st and nxt != nxt_sent:         # what comes next changed, the harmony did not
            send(snstate.encode_next(*(nxt if nxt and nxt != st[:4] else ())), None if ble else list(wires))
            nxt_sent = nxt
        if due:
            if a.once:
                time.sleep(0.2 if udp else 0)    # (the repeats go out)
                return
            want = set() if ble else set(port_names(mido.get_input_names, ins, a.port))
            for n in set(ins) & want:        # one that spoke and has gone silent: unplugged and back between two looks,
                                             # and the port held is the old one's
                heard = here.seen.get("FM1-" + cable.get(n, ""), (0,))[0]    # (it answers one way at a time: heard
                if now - max(spoke.get(n, now), heard) > 17:     # over Wi-Fi, its cable is well)
                    print(time.strftime("%H:%M:%S"), n, "is silent: its port is opened again", flush=True)
                    with gate:
                        port = opened.pop(n, None)
                    if port:
                        port.close()
                    ins.pop(n).close()
                    spoke.pop(n)
            if want != set(ins):
                sent_at = 0.0                # (one came or went: the harmony at once, by whatever way there is)
            for n in set(ins) - want:        # an FM-1 unplugged
                ins.pop(n).close()
                spoke.pop(n, None)
            for n in want - set(ins):
                try:
                    ins[n] = mido.open_input(n)
                except Exception:            # (gone since it was listed: the next pass looks again)
                    pass
        back = [(name, m.control, m.value) for name, port in list(ins.items()) for m in port.iter_pending()
                if m.type == "control_change" and m.channel == 15]
        for radio in (ble, air):
            if radio:
                back += [("Bluetooth", m[1], m[2]) for m in radio.pending() if m[0] == snstate.STATUS]
        if air and set(air.links) != links:
            links = set(air.links)
            sent_at = 0.0
        if udp:
            back += [m for m in udp.pending() if snstate.CC_HERE <= m[1] <= snstate.CC_HERE_END or m[1] == snstate.CC_PICK]
        asked = list(dict.fromkeys(v for _, c, v in back if c == snstate.CC_PICK))   # (one asks by the cable and by Wi-Fi)
        for src, c, v in back:               # the FM-1s that say they are there (issue #8)
            if src in ins:
                spoke[src] = now
            for line in here.feed(src, c, v, now):
                print(time.strftime("%H:%M:%S"), line + "; %d there" % len(here.names()), flush=True)
        for line in here.gone(now):
            print(time.strftime("%H:%M:%S"), line + "; %d there" % len(here.names()), flush=True)
        if known:
            cable.update((src, n[4:]) for n, (_, _, src) in here.seen.items() if src in ins and n.startswith("FM1-"))
            cable = {src: n for src, n in cable.items() if src in ins}
            known.on_cable(cable.values())
        for value in asked:                  # what the FM-1s ask for (SEL)
            def pick(value=value):
                nonlocal offered, rid, last, cur, looked_at
                if value == 0:
                    offered = [(rid, title or rid)] if a.lock else listed()
                    ids = [r[0] for r in offered]
                    names = snstate.encode_list([r[1] for r in offered], ids.index(rid) if rid in ids else None)
                    wired(names)
                    if udp:
                        udp.answer(names)
                    print(time.strftime("%H:%M:%S"), "an FM-1 asked for the ensembles: %d sent" % len(offered),
                          flush=True)
                elif value <= len(offered):
                    chosen = offered[value - 1]
                    CHOICE.parent.mkdir(parents=True, exist_ok=True)
                    CHOICE.write_text(chosen[0] + "\n")
                    rid = chosen[0]
                    last, cur, looked_at = None, None, 0.0      # its state at once
                    print(time.strftime("%H:%M:%S"), "an FM-1 chose", chosen[1], flush=True)
            tried(pick, "an FM-1's choice did not go through")   # (no connection, a list of another shape, a file
                                                                # that cannot be written: the bridge goes on)
        time.sleep(0.002 if near is not None or own else 0.03)


if __name__ == "__main__":
    main()

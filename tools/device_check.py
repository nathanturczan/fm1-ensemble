#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""The check to run when an FM-1 is on USB: it walks the pages added since v0.5.1 by the printed buttons, takes the
CPU table, and writes one report. It drives the FM-1 with base/tools/fm1_remote.py's own commands (tap, press,
release, turn, key, listen, screen, log, crashes, release-all, wifi), a detent at a time with a read after each, and
puts every setting it touched back at the end, also after an error or Ctrl-C.

  tools/device_check.py [--out DIR] [--port NAME] [parts] [options]
  parts (none given: --pages and --cpu):
    --pages               walk the pages; a screen-reader line and a picture of each, flagged where the text is
                          not what the manual says
    --cpu                 the CPU table: POLY, chorus, delay, and reverb on, twelve keys held in STACK (twelve
                          notes), with the sound's place and name, because the load depends on the sound
    --clock-bug           the bridge with --clock and no clock arriving, 40 s, then without: the header every 2 s
  options:
    --install FILE.fwsc   first stop any running room_bridge.py (said), install with base/tools/fm1_install.py
                          --yes, wait for the restart, and stop if the crash history has a record
    --ssid NAME --password WORD   the Wi-Fi image only: join this network (neither is written anywhere)
    --room NAME           the ensemble for --clock-bug (default: the one the bridge remembers)
    --clock-port NAME     the MIDI port for --clock-bug (default "IAC Driver Bus 1")
    --dry-run             the same steps against a model of the FM-1 in this file: no device, no MIDI

The image is told from the screen reader's line: ANALOGUE (./build.sh --analog), WIFI (joined to, or looking for, a network), else the
plain one. Nothing is posted anywhere: the report is DIR/report.md, with the pictures and a log of every command
beside it. Needs mido with python-rtmidi, and pillow for the pictures.

What the firmware says, which this relies on (app/app.c app_frame): asked where it is, one line:
  ENSEMBLE[. PAGE name[: detail]]. SCALE x. CHORD x. SOURCE MODE. SOLO|LOST|VIA x[. PLAY style][. BAR x]
  [. ARP ON|LATCH notes][. SEQ ..][. BPM ..][. FX ..]. CPU n PEAK n VOICES n[ ANALOGUE n OF n WAVES][ OF n][ SHED n]
  [ WIFI n[ RSSI n]]. SOUND place name
A line longer than 240 characters is cut, so the CPU is read on the harmony view, where the line is short.
The settings are two lists: the detail is `ROW value` in the first, whose last row is ADVANCED (SEL opens it, HOME
goes back), and `ADVANCED ROW value` in the second. A row is found by reading, in whichever list has it.
The crash history is read from `log` (its lines that begin `crash`), since this firmware does not answer `crashes`.
"""
import argparse
import contextlib
import io
import os
import pathlib
import re
import signal
import subprocess
import sys
import threading
import time

HERE = pathlib.Path(__file__).resolve().parent
BASE_TOOLS = HERE.parent / "base" / "tools"
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(BASE_TOOLS))

FIX = ["CORRECTIVE", "FILTER", "STACK", "DEGREES", "THIRDS", "VOICING", "BLOCK", "RHYTHMICON"]   # K2's eight
# .. as the line names them with their options: STACK's white keys only, RHYTHMICON's pulses every n units
FIX_SHOWN = FIX + ["STACK WHITE", "RHYTHMICON UNITS"]
SRC = ["SCALE", "CHORD"]                 # (and HARMONICS, K1's third place in RHYTHMICON)
ARP_PATTERNS = ["UP", "DOWN", "UP DOWN", "UP DOWN ENDS", "RANDOM", "AS PLAYED", "EACH TWICE", "0 2 1 3", "0 1 0 2",
                "0 3 1 2", "YOUR OWN"]
MAIN_ROWS = ["BLUETOOTH", "BACKING LEVEL", "DRUM LEVEL", "VOICES", "FOLLOW HOST", "LISTEN TO", "DIM SCREEN", "QUANTIZE",
             "FILLS", "ADVANCED"]
ADV_ROWS = ["MIDI CHANNEL", "BEND UP", "BEND DOWN", "PRESSURE", "CHANGE ON", "FACTORY SOUNDS", "RESET EVERYTHING", "CREDITS"]
ARPS = ["KEYS", "SCALE", "VOICING", "CLOSED", "THIRDS"]
ROWS_KEPT = ["VOICES", "DIM SCREEN", "BEND UP", "BEND DOWN", "PRESSURE"]
MAX_ROWS = 90                            # more detents than any page has rows


# ------------------------------------------------------------------ the line --
def parse_where(line):
    """The screen reader's line as a dict: page, detail, source, fix, host, play, bar, arp, arp_notes, fx, cpu,
    peak, voices, limit, shed, analogue, wifi, cut (the CPU is missing: the line was cut)."""
    d = {"raw": line, "page": "", "detail": "", "source": None, "fix": None, "host": None, "play": None,
         "bar": None, "arp": None, "arp_notes": None, "fx": [], "cpu": None, "peak": None, "voices": None,
         "limit": None, "shed": 0, "analogue": None, "wifi": None, "sound": None}
    m = re.search(r"\. PAGE ([A-Z ]+?)(?:: (.*?))?\. SCALE ", line)
    if m:
        d["page"], d["detail"] = m.group(1), m.group(2) or ""
    m = re.search(r"\. (SCALE|CHORD|HARMONICS) (%s)\. (SOLO|LOST|VIA [A-Z]+)"
                  % "|".join(sorted(FIX_SHOWN, key=len, reverse=True)), line)
    if m:
        d["source"], d["fix"], d["host"] = m.group(1), m.group(2), m.group(3)
    m = re.search(r"\. PLAY ([^.]+)", line)
    d["play"] = m.group(1).strip() if m else None
    m = re.search(r"\. BAR ([^.]+)", line)
    d["bar"] = m.group(1).strip() if m else None
    m = re.search(r"\. ARP (ON|LATCH) ([A-Z]+)", line)
    if m:
        d["arp"], d["arp_notes"] = m.group(1), m.group(2)
    m = re.search(r"\. FX((?: (?:CHORUS|DELAY|REVERB))+)", line)
    d["fx"] = m.group(1).split() if m else []
    m = re.search(r"\. SOUND (\d+) ?(.*)$", line)   # (the line's last part: the place and the name)
    if m:
        d["sound"] = (int(m.group(1)), m.group(2).strip())
        line = line[:m.start()]
    m = re.search(r"\. CPU (\d+) PEAK (\d+) VOICES (\d+)(.*)$", line)
    d["cut"] = m is None
    if m:
        d["cpu"], d["peak"], d["voices"] = int(m.group(1)), int(m.group(2)), int(m.group(3))
        rest = m.group(4)
        a = re.search(r" ANALOGUE (\d+) OF (\d) WAVES", rest)
        d["analogue"] = (int(a.group(1)), int(a.group(2))) if a else None
        rest_no_an = rest.replace(a.group(0), "") if a else rest
        o = re.search(r" OF (\d+)", rest_no_an)
        d["limit"] = int(o.group(1)) if o else None
        s = re.search(r" SHED (\d+)", rest)
        d["shed"] = int(s.group(1)) if s else 0
        w = re.search(r" WIFI (\d+)(?: RSSI (-?\d+))?", rest)
        d["wifi"] = (int(w.group(1)), int(w.group(2)) if w.group(2) else None) if w else None
    return d


def image_of(w):
    return "analogue" if w["analogue"] is not None else "wifi" if w["wifi"] is not None else "plain"


# ---------------------------------------------------------------- the remote --
class Dev:
    """An FM-1 through base/tools/fm1_remote.py: cmd() runs its commands and returns what they printed."""

    def __init__(self, port=None):
        import fm1_remote
        self.fm = fm1_remote.FM1(port)
        self.name = self.fm.name

    def cmd(self, *args):
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            self.fm.run([str(a) for a in args])
        return buf.getvalue().splitlines()

    def midi(self, kind, **kw):          # a message to the FM-1's MIDI in (USB)
        self.fm.out.send(self.fm.mido.Message(kind, **kw))

    def shot(self, path):
        r = subprocess.run([sys.executable, str(BASE_TOOLS / "fm1_mirror.py"), str(path)], capture_output=True,
                           text=True, timeout=30)
        return r.returncode == 0, (r.stdout + r.stderr).strip()

    def close(self):
        for p in (self.fm.inp, self.fm.out):
            with contextlib.suppress(Exception):
                p.close()


class FakeDev:
    """A model of the firmware's panel, enough for the steps here: the settings' rows, the harmony view's K1 and
    K2, PLAY, the bar, the arp and its notes, the effects, SEQ's pages, the menu. For --dry-run and the tests.
    `drop`: every nth turn is lost, as a detent sometimes is."""
    VALS = {"BLUETOOTH": ["ON", "OFF"], "BACKING LEVEL": [str(v) for v in range(0, 130, 5)],
            "DRUM LEVEL": [str(v) for v in range(0, 130, 5)], "VOICES": ["MONO", "POLY"], "FOLLOW HOST": ["OFF", "PLAY"],
            "LISTEN TO": ["ANY", "USB", "BLUETOOTH", "TRS", "NONE"], "DIM SCREEN": ["NEVER", "1 MIN", "5 MIN", "15 MIN"],
            "QUANTIZE": ["OFF", "ON"], "FILLS": ["BY STYLE", "ALL STYLES", "WRITTEN"],
            "ADVANCED": ["SEL OPENS"], "MIDI CHANNEL": ["ANY", "1", "4"], "BEND UP": [str(v) for v in range(25)],
            "BEND DOWN": [str(v) for v in range(25)], "PRESSURE": ["OFF", "VIBRATO", "BRIGHTNESS", "BOTH"],
            "CHANGE ON": ["NOW", "32ND", "STEP", "BEAT", "BAR"], "FACTORY SOUNDS": ["NO"], "RESET EVERYTHING": ["NO"], "CREDITS": ["SEL OPENS"]}
    ROWS = list(VALS.items())            # the first list, then ADVANCED's (MAIN_ROWS + ADV_ROWS, in that order)
    MENU = ["HARMONY", "ACCOMPANIMENT", "SOUNDS", "SOUND DESIGN", "ENSEMBLES", "DRUMS", "SETTINGS", "SEQUENCER",
            "OSCILLOSCOPE", "PATTERNS", "MELODY MAKER"]
    STYLES = ["ROCK", "BOSSA NOVA", "SWING", "BALLAD", "RESULTANT"]
    MOVES = ["MIXED", "CHORD", "SCALE", "WALK"]
    BASSES = ["STYLE'S OWN", "WALK", "ROOT", "ROOT BEATS", "ROOT FIFTH", "EIGHTHS"]
    PARTS = ["BASS SOUND", "CHORD SOUND", "DRUM LEVEL", "WALK RHYTHM"]
    BARS = ["STYLE'S OWN"] + ["%d BEATS" % n for n in range(2, 10)] + ["%d/8" % n for n in range(5, 19, 2)]
    FXROWS = ["CUTOFF AND DRIVE", "KEY AND ENVELOPE", "CHORUS", "DELAY", "REVERB", "SENDS"]
    DPROWS = ["KICK", "SNARE", "RIM", "CLAP", "HAT", "OPEN HAT", "TOM 1", "TOM 2", "TOM 3", "RIDE", "CRASH", "BASS",
              "CHORDS", "CHAIN"]
    name = "a model (dry run)"

    def __init__(self, drop=0, image="plain", late=0, crash=False, old=False):
        self.val = {n: 1 if n == "VOICES" else 2 if n.startswith("BEND") else 0 for n, _ in self.ROWS}
        self.row = 5                     # (the cursor: an index in ROWS; past the first list it is in ADVANCED)
        self.white = self.units = self.harm = False
        self.pattern = self.move = self.part = self.bass = 0
        self.late, self.stale = late, None   # `late`: the read after GLO still has the page before, that many times
        self.crash, self.old = crash, old    # a crash record in the log; `old`: no answer to `crashes`, as ours
        self.page = ""
        self.menu = self.frow = self.dprow = 0
        self.source = self.fix = self.style = self.bar = self.arp_notes = 0
        self.play = False
        self.arp = 0                     # 0 off, 1 on, 2 latch
        self.fx = [False, False, False]
        self.held = set()
        self.used = set()
        self.keys = set()
        self.listening = False
        self.saidq = []
        self.drop, self.turns, self.image = drop, 0, image
        self.midi_log = []
        self.wifi = 0

    # what it would say
    def say(self, a, b=""):
        if self.listening:
            self.saidq.append(("%s %s" % (a, b)).strip())

    def fix_name(self):
        return FIX[self.fix] + (" WHITE" if FIX[self.fix] == "STACK" and self.white else
                                " UNITS" if FIX[self.fix] == "RHYTHMICON" and self.units else "")

    def src_name(self):
        return "HARMONICS" if FIX[self.fix] == "RHYTHMICON" and self.harm else SRC[self.source]

    def where(self):
        if self.stale is not None and self.late > 0:
            self.late -= 1
            return self.stale
        self.stale = None
        t = "ENSEMBLE"
        if self.page:
            row = self.ROWS[self.row][0]
            det = {"SETTINGS": "%s%s %s" % ("ADVANCED " if row in ADV_ROWS else "", row, self.VALS[row][self.val[row]]),
                   "HOME": self.MENU[self.menu], "ACCOMPANIMENT": self.STYLES[self.style],
                   "PATTERNS": "PATTERN 1 ROW %s" % self.DPROWS[self.dprow], "SEQUENCER": "PATTERN 1 LENGTH 16 STEP 1 REST",
                   "OSCILLOSCOPE": ""}.get(self.page, "")
            name = self.page
            if self.page == "FILTER":
                if self.frow >= 2:
                    name = "EFFECTS"
                    det = self.FXROWS[self.frow] + ("" if self.frow == 5 else " ON" if self.fx[self.frow - 2] else " OFF")
                else:
                    det = "CUTOFF 99"
            t += ". PAGE " + name + (": " + det if det else "")
        t += ". SCALE C DIATONIC. CHORD D F A. %s %s. VIA USB" % (self.src_name(), self.fix_name())
        if self.play:
            t += ". PLAY " + self.STYLES[self.style]
        if self.bar:
            t += ". BAR " + self.BARS[self.bar]
        if self.arp:
            t += ". ARP %s %s" % ("LATCH" if self.arp == 2 else "ON", ARPS[self.arp_notes])
        if any(self.fx):
            t += ". FX" + "".join(" " + n for n, on in zip(("CHORUS", "DELAY", "REVERB"), self.fx) if on)
        # (CORRECTIVE moves the keys onto the scale's seven notes; in STACK every key is a note of its own)
        n = min(7 if FIX[self.fix] in ("CORRECTIVE", "FILTER") else 12, len(self.keys))
        t += ". CPU %d PEAK %d VOICES %d" % (20 + 4 * n, 24 + 4 * n, n)
        if self.image == "analogue":
            t += " ANALOGUE %d OF 4 WAVES" % n
        if self.image == "wifi":
            t += " WIFI %d" % self.wifi
        return t + ". SOUND 1 TINE EP"

    def tap(self, b):
        adv0 = len(MAIN_ROWS)
        if b == "HOME" and self.page == "SETTINGS" and self.row >= adv0:
            self.row = adv0 - 1          # out of ADVANCED: the first list, on its row
        elif b == "HOME":
            self.page = "" if self.page else "HOME"
        elif b == "GLO":
            if self.page != "SETTINGS":
                self.stale = self.where()
            self.page = "" if self.page == "SETTINGS" else "SETTINGS"
            self.row = min(self.row, adv0 - 1)   # (GLO opens the first list)
        elif b == "SEL" and self.page == "SETTINGS" and self.ROWS[self.row][0] == "ADVANCED":
            self.row = adv0
        elif b == "FX":
            self.page = "" if self.page == "FILTER" else "FILTER"
        elif b == "SEQ":
            self.page = {"": "ACCOMPANIMENT", "ACCOMPANIMENT": "SEQUENCER", "SEQUENCER": "PATTERNS"}.get(self.page, "")
            self.say(self.page or "HARMONY")
        elif b == "SEL" and self.page == "HOME":
            self.page = {"HARMONY": "", "SETTINGS": "SETTINGS", "OSCILLOSCOPE": "OSCILLOSCOPE",
                         "PATTERNS": "PATTERNS"}.get(self.MENU[self.menu], "HOME")
        elif b == "PLAY":
            self.play = not self.play
            self.say("PLAY" if self.play else "STOP")
        elif b == "ARP":
            self.arp = (0 if self.arp else 1) if self.arp_notes else (self.arp + 1) % 3
            self.say("ARP", ["OFF", ARPS[self.arp_notes] if self.arp_notes else "ON", "LATCH"][self.arp])

    def turn(self, enc, n):
        self.turns += 1
        if self.drop and self.turns % self.drop == 0:
            return
        if abs(n) > 1:                   # (the device's way with more than a detent: unreliable; here, one)
            n = 1 if n > 0 else -1

        def step(v, size, wrap=False):
            return (v + n) % size if wrap else max(0, min(size - 1, v + n))
        if "ARP" in self.held:
            self.used.add("ARP")
            if enc == "ALGO":
                self.arp_notes = step(self.arp_notes, len(ARPS))
                self.say("ARP NOTES", ARPS[self.arp_notes])
            elif enc == "K3":
                self.pattern = step(self.pattern, len(ARP_PATTERNS))
                self.say("ARP PATTERN", ARP_PATTERNS[self.pattern])
        elif "PLAY" in self.held:
            self.used.add("PLAY")
            if enc == "SELECT":
                self.bar = step(self.bar, len(self.BARS))
                self.say("BAR", self.BARS[self.bar])
        elif self.page == "SETTINGS":
            if enc == "SELECT":          # (within the list the cursor is in)
                adv0 = len(MAIN_ROWS)
                lo, hi = (adv0, len(self.ROWS) - 1) if self.row >= adv0 else (0, adv0 - 1)
                self.row = max(lo, min(hi, self.row + n))
                self.say("ADVANCED" if self.row >= adv0 else "SETTING", self.ROWS[self.row][0])
            elif enc == "K1":
                name, vals = self.ROWS[self.row]
                self.val[name] = step(self.val[name], len(vals))
                self.say(name, vals[self.val[name]])
        elif self.page == "HOME" and enc == "SELECT":
            self.menu = step(self.menu, len(self.MENU), True)
        elif self.page == "ACCOMPANIMENT" and enc == "SELECT":
            self.style = step(self.style, len(self.STYLES), True)
        elif self.page == "ACCOMPANIMENT" and enc == "ALGO":
            self.move = step(self.move, 4, True)
            self.say(*(("BASS NOTES", "WALK") if self.move == 3 else ("BASS MOVES BY", self.MOVES[self.move])))
        elif self.page == "ACCOMPANIMENT" and enc == "K2":   # (the bass line: its list stops at its ends)
            self.bass = step(self.bass, len(self.BASSES))
            self.say("BASS", self.BASSES[self.bass])
        elif self.page == "ACCOMPANIMENT" and enc == "K4":   # (WALK RHYTHM is a fourth only with the walking bass)
            parts = 4 if self.bass == 1 else 3
            self.part = (self.part % parts + n) % parts
            self.say("PRESET SETS", self.PARTS[self.part])
        elif self.page == "PATTERNS" and enc == "SELECT":
            self.dprow = step(self.dprow, len(self.DPROWS), True)
        elif self.page == "FILTER":
            if enc == "SELECT":
                self.frow = step(self.frow, len(self.FXROWS), True)
            elif enc == "K4" and 2 <= self.frow <= 4:
                self.fx[self.frow - 2] = n > 0
        elif self.page == "":
            rhy = FIX[self.fix] == "RHYTHMICON"
            if enc == "K2" and "OCT+" in self.held and FIX[self.fix] == "STACK":
                self.white = n > 0
                self.say("STACK", "WHITE KEYS ONLY" if self.white else "EVERY KEY")
            elif enc == "K1" and rhy:    # scale, chord, the root's harmonics
                at = step(2 if self.harm else self.source, 3, True)
                self.harm = at == 2
                self.source = self.source if self.harm else at
                self.say("SOURCE", self.src_name())
            elif enc == "K1":
                self.source = step(self.source, 2, True)
                self.say("SOURCE", SRC[self.source])
            elif enc == "K2":
                self.fix = step(self.fix, len(FIX), True)
                self.say("MODE", self.fix_name())
            elif enc == "K3" and rhy:
                self.units = n > 0
                self.say("PULSES", "EVERY N UNITS" if self.units else "N A BAR")

    def cmd(self, *args):
        a = [str(x) for x in args]
        out, i = [], 0
        while i < len(a):
            c = a[i]
            if c in ("tap", "press", "release"):
                b = a[i + 1].upper()
                if c == "press":
                    self.held.add(b)
                    self.used.discard(b)
                elif c == "release":
                    was = b in self.held
                    self.held.discard(b)
                    if was and b in ("ARP", "PLAY") and b not in self.used:
                        self.tap(b)
                else:
                    self.tap(b)
                i += 2
            elif c == "turn":
                self.turn(a[i + 1].upper(), int(a[i + 2]))
                i += 3
            elif c == "key":
                (self.keys.add if a[i + 2] == "down" else self.keys.discard)(int(a[i + 1]))
                i += 3
            elif c == "tapkey":
                i += 2
            elif c == "master":
                if a[i + 1] != "pot":
                    self.say("VOLUME", str(int(a[i + 1]) * 100 // 4096))
                i += 2
            elif c == "wait":
                out += ["said: " + s for s in self.saidq]
                self.saidq = []
                i += 2
            elif c == "listen":
                self.listening = True
                i += 1
            elif c == "screen":
                out.append("screen: " + self.where())
                i += 1
            elif c == "log":             # (as the FM-1 answers: a crash's lines first if there are any, then the rest)
                if self.crash:
                    out += ["log: crash n 1 vec 0x5 pc 01E01234 rets 01E01200 sp 000FF000 ms 4200",
                            "log: crash 1/1 n 1 vec 0x5 pc 01E01234 rets 01E01200 sp 000FF000 ms 4200 build 1 seq 1"]
                out += ["log: rails 0x1f 0x3", "log: bt 0 boot"]
                i += 1
            elif c == "crashes":
                out.append("crashes: no answer (an older firmware?)" if self.old else "crashes: none saved")
                i += 1
            elif c == "release-all":
                self.held.clear()
                self.keys.clear()
                i += 1
            elif c == "wifi":
                self.wifi = {"on": 2, "off": 0, "scan": 3}.get(a[i + 1], self.wifi)
                out.append("wifi: " + a[i + 1])
                i += 4 if a[i + 1] == "join" and i + 3 < len(a) else 3 if a[i + 1] == "join" else 2
            else:
                raise SystemExit("the model has no %r" % c)
        return out

    def midi(self, kind, **kw):
        self.midi_log.append((kind, kw))

    def shot(self, path):
        return False, "a dry run has no screen"

    def close(self):
        pass


# ------------------------------------------------------------------ the check --
class Check:
    def __init__(self, dev, out, quick=False):
        self.dev, self.out, self.quick = dev, pathlib.Path(out), quick
        self.out.mkdir(parents=True, exist_ok=True)
        self.logf = open(self.out / "commands.log", "w")
        self.flags, self.pages, self.shots, self.table, self.notes = [], [], [], [], []
        self.kept, self.clock = {}, []
        self.image = "?"

    # the plumbing
    def log(self, text):
        self.logf.write("%s %s\n" % (time.strftime("%H:%M:%S"), text))
        self.logf.flush()

    def flag(self, text):
        self.flags.append(text)
        self.log("FLAG " + text)
        print("  FLAG", text, flush=True)

    def cmd(self, *args, secret=()):
        shown = " ".join("***" if str(a) in secret else str(a) for a in args)
        try:
            lines = self.dev.cmd(*args)
        except SystemExit as e:          # (fm1_remote's way of saying a command is wrong)
            lines = ["error: %s" % e]
        for word in secret:              # (a network's name and password: not in the log, nor in what comes back)
            if word:
                lines = [l.replace(word, "***") for l in lines]
        self.log("> " + shown)
        for l in lines:
            self.log("  " + l)
        return lines

    def pause(self, ms):
        if not self.quick:
            time.sleep(ms / 1000)

    def where(self):
        for _ in range(3):               # (an answer is sometimes lost: asked again)
            got = [l[8:] for l in self.cmd("screen") if l.startswith("screen: ")]
            if got:
                return parse_where(got[-1])
            self.pause(200)
        self.flag("the screen reader did not answer")
        return parse_where("")

    def said(self, *args, wait=350):
        """Commands with a screen reader listening (pop-ups and what a turn says come only then): what was said."""
        lines = self.cmd("listen", *args, "wait", 1 if self.quick else wait)
        return [l[6:] for l in lines if l.startswith("said: ")]

    def step(self, name, fn):
        print(name, flush=True)
        self.log("== " + name)
        try:
            return fn()
        except KeyboardInterrupt:
            raise
        except Exception as e:           # a step that fails is flagged, and the rest go on
            self.flag("%s: %s: %s" % (name, type(e).__name__, e))
            self.cmd("release-all")
            return None

    def shot(self, name):
        path = self.out / (name + ".png")
        try:
            ok, msg = self.dev.shot(path)
        except Exception as e:
            ok, msg = False, str(e)
        self.log("picture %s: %s" % (path.name, "saved" if ok else "none (%s)" % msg))
        if ok:
            self.shots.append(path.name)
        return path.name if ok else ""

    def page(self, name, expect, w=None, said=()):
        """A page seen: its line, a picture, and a flag for each text the manual says is there and is not."""
        w = w or self.where()
        text = w["raw"] + " | " + " | ".join(said)
        missing = [e for e in expect if e not in text]
        pic = self.shot(re.sub(r"[^a-z0-9]+", "_", name.lower()).strip("_"))
        self.pages.append((name, "ok" if not missing else "MISSING " + ", ".join(missing), w["raw"], "; ".join(said), pic))
        for e in missing:
            self.flag("%s: %r is not in what the FM-1 says" % (name, e))
        return w

    # moving about, a detent at a time, reading after each
    def home(self):
        for _ in range(4):
            w = self.where()
            if not w["page"]:
                return w
            self.cmd("tap", "HOME")
            self.pause(250)
        self.flag("could not get back to the harmony view")
        return w

    def settings(self):
        w = self.where()
        if w["page"] == "SETTINGS":
            return w
        self.home()
        for attempt in range(2):
            self.cmd("tap", "GLO")
            for _ in range(3):           # (the first read after the tap has come back with the page before it)
                self.pause(300)
                w = self.where()
                if w["page"] == "SETTINGS":
                    return w
            if w["page"]:                # (some other page: not a slow answer)
                break
        self.flag("GLO did not open the settings (the page is %r)" % w["page"])
        return w

    @staticmethod
    def row_of(w, names=None):
        """(row, value, in ADVANCED) of a settings line. In ADVANCED the line has ADVANCED before the row's name;
        the first list's last row is ADVANCED itself (its value: SEL OPENS)."""
        det, adv = w["detail"], False
        if det.startswith("ADVANCED ") and any(det[9:] == n or det[9:].startswith(n + " ") for n in ADV_ROWS):
            det, adv = det[9:], True
        for n in sorted(ADV_ROWS if adv else MAIN_ROWS, key=len, reverse=True):
            if det == n or det.startswith(n + " "):
                return n, det[len(n):].strip(), adv
        return None, det, adv

    def find_row(self, name):
        """The settings' cursor to the row `name`, found by reading: in the first list, or in ADVANCED (SEL on the
        row ADVANCED opens it, HOME goes back). Its value, or None."""
        want_adv = name in ADV_ROWS
        w = self.settings()
        for _ in range(3):
            row, val, adv = self.row_of(w)
            if adv == want_adv:
                break
            if adv:                      # in ADVANCED, and the row is in the first list: HOME
                self.cmd("tap", "HOME")
            elif self.find_in_list("ADVANCED", w) is not None:
                self.cmd("tap", "SEL")
            self.pause(300)
            w = self.where()
            if w["page"] != "SETTINGS":
                w = self.settings()
        else:
            self.flag("the settings' %s list could not be reached for %s" % ("ADVANCED" if want_adv else "first", name))
            return None
        val = self.find_in_list(name, w)
        if val is None:
            self.flag("the settings row %s was not found" % name)
        return val

    def find_in_list(self, name, w):
        """SELECT a detent at a time, a read after each, to the row `name` of the list the cursor is in."""
        for direction in (1, -1):
            same = 0
            for _ in range(MAX_ROWS):
                row, val, _adv = self.row_of(w)
                if row == name:
                    return val
                before = w["detail"]
                self.cmd("turn", "SELECT", direction)
                self.pause(120)
                w = self.where()
                same = same + 1 if w["detail"] == before else 0
                if same >= 3:            # the end of the list (or three detents lost): the other way
                    break
        return None

    def set_row(self, name, want):
        """The row `name` to the value `want` with K1, a detent and a read at a time: the value it ends on."""
        val = self.find_row(name)
        if val is None or val == want:
            return val
        numeric = want.lstrip("-").isdigit() and val.lstrip("-").isdigit()
        for direction in ((1, -1) if not numeric or int(want) > int(val) else (-1, 1)):
            same = 0
            for _ in range(MAX_ROWS):
                self.cmd("turn", "K1", direction)
                self.pause(120)
                row, now, _adv = self.row_of(self.where())
                if row != name:
                    self.flag("the cursor left %s while it was being set" % name)
                    return None
                if now == want:
                    return now
                same = same + 1 if now == val else 0
                val = now
                if same >= 3:
                    break
        self.flag("%s could not be set to %s (it is %s)" % (name, want, val))
        return val

    def knob(self, enc, key, want, steps=14):
        """On the harmony view: K1 (the source) or K2 (the key mode) turned until the line has `want`."""
        w = self.home()
        for _ in range(steps):
            if w[key] == want:
                return True
            self.cmd("turn", enc, 1)
            self.pause(150)
            w = self.where()
        if w[key] == want:
            return True
        self.flag("%s could not be turned to %s (it is %s)" % (enc, want, w[key]))
        return False

    def mode(self, fix, source=None):
        """The key mode as the line names it (K2's eight; STACK WHITE and RHYTHMICON UNITS are options: OCT+ held
        with K2 in STACK, K3 in RHYTHMICON), then the source if one is asked for (HARMONICS only in RHYTHMICON)."""
        base = "STACK" if fix.startswith("STACK") else "RHYTHMICON" if fix.startswith("RHYTHMICON") else fix
        w = self.home()
        for _ in range(len(FIX) + 6):
            if (w["fix"] or "").split(" ")[0] == base.split(" ")[0] and (w["fix"] or "").startswith(base):
                break
            self.cmd("turn", "K2", 1)
            self.pause(150)
            w = self.where()
        else:
            self.flag("K2 could not be turned to %s (it is %s)" % (base, w["fix"]))
            return False
        for _ in range(3):               # the option, a detent and a read at a time
            if w["fix"] == fix:
                break
            if base == "STACK":
                self.cmd("press", "OCT+", "turn", "K2", 1 if fix == "STACK WHITE" else -1, "release", "OCT+")
            elif base == "RHYTHMICON":
                self.cmd("turn", "K3", 1 if fix == "RHYTHMICON UNITS" else -1)
            self.pause(200)
            w = self.where()
        if w["fix"] != fix:
            self.flag("the key mode could not be set to %s (it is %s)" % (fix, w["fix"]))
            return False
        return source is None or self.knob("K1", "source", source, 5)

    def held_turn(self, button, enc, direction, word, want, steps=24):
        """`button` held and `enc` turned a detent at a time until what it says ends with `want`: the last said."""
        last = ""
        self.cmd("listen", "press", button)
        self.pause(150)
        try:
            for _ in range(steps):
                got = [s for s in self.said("turn", enc, direction) if s.startswith(word)]
                if got:
                    if got[-1] == last and want is not None and steps > 3:
                        break            # (at the end of its range)
                    last = got[-1]
                    if want is not None and last == ("%s %s" % (word, want)).strip():
                        break
                elif want is None:
                    break
        finally:
            self.cmd("release", button)
            self.pause(200)
        return last[len(word):].strip()

    def play(self, on):
        w = self.home()
        if (w["play"] is not None) != on:
            self.cmd("tap", "PLAY")
            self.pause(400)
            w = self.where()
            if (w["play"] is not None) != on:
                self.flag("PLAY did not turn %s" % ("on" if on else "off"))
        return w

    def arp(self, state):
        """The arp to None (off), "ON", or "LATCH", by taps of ARP with a read after each."""
        for _ in range(4):
            w = self.where()
            if w["arp"] == state:
                return w
            self.cmd("tap", "ARP")
            self.pause(300)
        w = self.where()
        if w["arp"] != state:
            self.flag("the arp could not be set to %s (it is %s)" % (state or "OFF", w["arp"] or "OFF"))
        return w

    def arp_notes(self, want):
        got = self.held_turn("ARP", "ALGO", -1 if ARPS.index(want) == 0 else 1, "ARP NOTES", want, steps=6)
        if got != want:                  # (overshot, or begun above it: back down)
            got = self.held_turn("ARP", "ALGO", -1, "ARP NOTES", want, steps=6)
        if got != want:
            self.flag("the arp's notes could not be set to %s (they are %s)" % (want, got or "unknown"))
        return got

    def style(self, want, stay=False):
        self.home()
        self.cmd("tap", "SEQ")
        self.pause(300)
        w = self.where()
        if w["page"] != "ACCOMPANIMENT":
            self.flag("SEQ did not open the accompaniment's page (the page is %r)" % w["page"])
            self.home()
            return None
        first, moved = w["detail"], False
        for _ in range(MAX_ROWS):
            if w["detail"] == want:
                break
            self.cmd("turn", "SELECT", 1)
            self.pause(150)
            w = self.where()
            moved = moved or w["detail"] != first
            if moved and w["detail"] == first:   # (round the whole list; a detent lost is not that)
                break
        got = w["detail"]
        if got != want:
            self.flag("the style %s was not found" % want)
        if not stay:
            self.home()
        return got

    def effects(self, want):
        """The three effects on or off as `want` ([chorus, delay, reverb]) on FX's page: K4 on an effect's row."""
        self.home()
        self.cmd("tap", "FX")
        self.pause(300)
        todo = {n: on for n, on in zip(("CHORUS", "DELAY", "REVERB"), want)}
        w = self.where()
        for _ in range(2 * len(FakeDev.FXROWS) + 2):
            name = w["detail"].rsplit(" ", 1)[0] if w["page"] == "EFFECTS" else ""
            if name in todo:
                for direction in (1, -1, 1) if todo[name] else (-1, 1, -1):
                    if w["detail"].endswith(" ON") == todo[name]:
                        break
                    self.cmd("turn", "K4", direction)
                    self.pause(150)
                    w = self.where()
                if w["detail"].endswith(" ON") != todo[name]:
                    self.flag("%s could not be switched %s" % (name, "on" if todo[name] else "off"))
                del todo[name]
                if not todo:
                    break
            self.cmd("turn", "SELECT", 1)
            self.pause(150)
            w = self.where()
        for name in todo:
            self.flag("the effects' row %s was not found" % name)
        return self.home()

    # ---- what it records, and puts back
    def record(self):
        w = self.home()
        k = self.kept
        k["source"], k["fix"], k["bar"], k["fx"] = w["source"], w["fix"], w["bar"] or "STYLE'S OWN", list(w["fx"])
        k["play"], k["arp"] = w["play"] is not None, w["arp"]
        if w["arp"]:
            k["arp_notes"] = w["arp_notes"]
        else:                            # (the line names the arp's notes only while it runs: on, read, off)
            on = self.arp("ON")
            k["arp_notes"] = on["arp_notes"]
            self.arp(None)
        self.cmd("tap", "SEQ")           # the style: on the accompaniment's page whether PLAY runs or not
        self.pause(300)
        s = self.where()
        k["style"] = s["detail"] if s["page"] == "ACCOMPANIMENT" else None
        self.home()
        k["rows"] = {}
        for name in ROWS_KEPT:
            k["rows"][name] = self.find_row(name)
        self.home()
        self.log("kept: %r" % (k,))
        for key in ("source", "fix", "arp_notes", "style"):
            if k.get(key) is None:
                self.flag("could not read the %s before starting: it will not be put back" % key.replace("_", " "))
        return k

    def restore(self):
        k = self.kept
        if not k:
            return
        print("putting the settings back", flush=True)
        self.log("== restore")
        self.cmd("release-all")
        with contextlib.suppress(Exception):
            self.dev.midi("aftertouch", value=0)
        todo = [("PLAY", lambda: self.play(False)), ("the arp off", lambda: self.arp(None))]
        if k.get("arp_notes"):
            todo.append(("the arp's notes", lambda: self.arp_notes(k["arp_notes"])))
        if k.get("bar"):
            todo.append(("the bar", lambda: self.bar(k["bar"])))
        if k.get("style"):
            todo.append(("the style", lambda: self.style(k["style"])))
        if "fx" in k:
            todo.append(("the effects", lambda: self.effects([n in k["fx"] for n in ("CHORUS", "DELAY", "REVERB")])))
        for name, val in (k.get("rows") or {}).items():
            if val is not None:
                todo.append(("the row " + name, lambda name=name, val=val: self.set_row(name, val)))
        if k.get("fix"):
            todo.append(("the key mode and the source", lambda: self.mode(k["fix"], k.get("source"))))
        elif k.get("source"):
            todo.append(("the source", lambda: self.knob("K1", "source", k["source"], 5)))
        todo.append(("the arp", lambda: self.arp(k.get("arp"))))
        todo.append(("PLAY", lambda: self.play(bool(k.get("play")))))
        for name, fn in todo:
            try:
                fn()
            except KeyboardInterrupt:
                self.flag("stopped while putting back %s: the rest was not put back" % name)
                break
            except Exception as e:
                self.flag("putting back %s: %s: %s" % (name, type(e).__name__, e))
        self.cmd("release-all")
        w = self.home()
        left = [n for n, a, b in (("source", w["source"], k.get("source")), ("key mode", w["fix"], k.get("fix")),
                                  ("bar", w["bar"] or "STYLE'S OWN", k.get("bar")), ("effects", w["fx"], k.get("fx")),
                                  ("PLAY", w["play"] is not None, k.get("play")), ("arp", w["arp"], k.get("arp")))
                if b is not None and a != b] if not w["cut"] or w["source"] else ["everything (no answer)"]
        for n in left:
            self.flag("NOT PUT BACK: the %s" % n)
        self.notes.append("Settings put back: " + ("all that were read" if not left else "all but " + ", ".join(left)))

    def bar(self, want):
        w = self.home()
        if (w["bar"] or "STYLE'S OWN") == want:
            return want
        for direction in (1, -1):
            got = self.held_turn("PLAY", "SELECT", direction, "BAR", want, steps=20)
            if got == want:
                break
        w = self.where()                 # (PLAY held and nothing turned would have switched PLAY: looked at below)
        if (w["bar"] or "STYLE'S OWN") != want:
            self.flag("the bar could not be set to %s (it is %s)" % (want, w["bar"] or "STYLE'S OWN"))
        return w["bar"] or "STYLE'S OWN"

    # ---- the parts
    def start(self):
        w = self.where()
        self.image = image_of(w)
        self.notes.append("FM-1: %s. Image: %s. Host: %s." % (self.dev.name, self.image, w["host"] or "no answer"))
        self.notes.append("First line: `%s`" % w["raw"])
        if w["sound"]:
            self.notes.append("Sound: %d %s (the CPU depends on the sound)." % w["sound"])
        answered, crashes = self.crashes()
        self.crash0 = crashes
        if not answered:
            self.flag("the crash history did not answer")
            return True
        if crashes:
            self.flag("the crash history has a record: " + " / ".join(crashes)[:300])
        return not crashes

    def crashes(self):
        """(answered, the crash records). From `log`, which this firmware answers: its lines that begin `crash` are
        the records (the last crash and the history kept in flash), and none of them is a clean history. `crashes`
        is asked first, for a firmware that answers it."""
        got = [l[9:].strip() for l in self.cmd("crashes") if l.startswith("crashes: ")]
        if got and not any("no answer" in l for l in got):
            return True, [l for l in got if "none saved" not in l]
        log = [l[5:].strip() for l in self.cmd("log") if l.startswith("log: ")]
        return bool(log), [l for l in log if l.startswith("crash ")]

    def walk(self):
        k = self.kept
        self.step("VOICES to POLY", lambda: self.set_row("VOICES", "POLY"))

        def walk_rhythm():
            """On the accompaniment's page: ALGORITHM to WALK, then K4 has a fourth thing to choose, WALK RHYTHM.
            Both are turned back by as many detents as they took (the value itself is not turned)."""
            parts = ["PRESET SETS " + n for n in FakeDev.PARTS]

            def k4(want, direction=1):
                """K4 a detent at a time until it says `want` or has gone round: what it said, in order."""
                heard = []
                for _ in range(2 * len(parts) + 2):
                    heard += [x for x in self.said("turn", "K4", direction) if x in parts]
                    if heard and (heard[-1] == want or (len(heard) > 1 and heard[-1] == heard[0])):
                        break
                return heard

            def k2(direction, stop, most=40):
                """K2 (the bass line; its list stops at both ends) a detent at a time until `stop` says so of what
                it has said: the names said, in order."""
                heard = []
                for _ in range(most):
                    heard += [x.split(" ", 1)[1] for x in self.said("turn", "K2", direction) if x.startswith("BASS ")]
                    if stop(heard):
                        break
                return heard
            self.home()
            self.cmd("tap", "SEQ")
            self.pause(300)
            # K4 goes round, so it can be read and put back: the first thing it says is the one after where it was
            was = k4(parts[3])
            down = None
            walking = was[-1:] == [parts[3]]
            at = (parts.index(was[0]) - 1) % (4 if walking else 3) if was else None
            if not walking:              # the bass is not the walking one: K2 down to the list's start, then WALK
                down = k2(-1, lambda h: h[-1:] == ["STYLE'S OWN"])
                k2(1, lambda h: h[-1:] == ["WALK"], most=3)
                was = k4(parts[3])
            self.page("Accompaniment: K4 at WALK RHYTHM", ["PAGE ACCOMPANIMENT", "PRESET SETS WALK RHYTHM"], said=was[-1:])
            if at is not None and at != 3 and was[-1:] == [parts[3]]:
                k4(parts[at], -1)
            if down is not None:         # K2 back: STYLE'S OWN if it said nothing else going down, else as far up again
                steps = len(down) if "WALK" in down else 0
                if steps:
                    k2(1, lambda h: len(h) >= steps - 1, most=steps + 6) if steps > 1 else None
                else:
                    k2(-1, lambda h: h[-1:] == ["STYLE'S OWN"], most=3)
            self.home()
        self.step("the walking bass's rhythm, on the accompaniment's page", walk_rhythm)

        def advanced():
            self.find_row("ADVANCED")
            self.page("Settings: the row ADVANCED", ["PAGE SETTINGS: ADVANCED SEL OPENS"])
            self.find_row("MIDI CHANNEL")
            self.page("Settings, ADVANCED: MIDI CHANNEL", ["PAGE SETTINGS: ADVANCED MIDI CHANNEL"])
            self.find_row("BLUETOOTH")
            self.page("Settings: HOME back to the first list", ["PAGE SETTINGS: BLUETOOTH"])
        self.step("the settings' two lists", advanced)

        def bends():
            for name in ("BEND UP", "BEND DOWN"):
                self.set_row(name, "24")
                self.page("Settings: %s at 24" % name, [name + " 24"])
        self.step("the bend rows to 24", bends)

        def pressure():
            v = self.find_row("PRESSURE")
            if v not in ("OFF", "VIBRATO", "BRIGHTNESS", "BOTH"):
                self.flag("PRESSURE is %r, not one of its four values" % v)
            for want in ("BRIGHTNESS", "BOTH"):
                self.set_row("PRESSURE", want)
                self.page("Settings: PRESSURE at " + want, ["PRESSURE " + want])
        self.step("the PRESSURE row", pressure)

        def dim():
            v = self.find_row("DIM SCREEN")
            self.page("Settings: DIM SCREEN", ["DIM SCREEN"])
            if v not in ("NEVER", "1 MIN", "5 MIN", "15 MIN"):
                self.flag("DIM SCREEN is %r, not NEVER or 1, 5, or 15 MIN" % v)
        self.step("the DIM SCREEN row", dim)

        def seven():
            self.bar("7/8")
            self.page("PLAY held, SELECT: the bar at 7/8", ["BAR 7/8"])
            self.bar(k.get("bar") or "STYLE'S OWN")
        self.step("a bar of 7/8", seven)

        def modes():
            for m in ("STACK", "STACK WHITE", "DEGREES", "THIRDS", "VOICING", "BLOCK"):
                if self.mode(m):
                    self.cmd("tapkey", 7)
                self.page("Key mode " + m, [" " + m + ". "])
            self.mode("STACK")           # (the option is left off)
        self.step("the key modes", modes)

        def rhythmicon():
            self.mode("RHYTHMICON", "SCALE")
            self.cmd("key", 9, "down")   # (the third pulse: it sounds at its own times)
            self.pause(1500)
            self.page("Key mode RHYTHMICON", ["SCALE RHYTHMICON. "])
            self.cmd("key", 9, "up")
            self.mode("RHYTHMICON UNITS")
            self.page("RHYTHMICON, K3: every n units", [" RHYTHMICON UNITS. "])
            self.mode("RHYTHMICON", "HARMONICS")
            self.page("RHYTHMICON, K1: the root's harmonics", ["HARMONICS RHYTHMICON. "])
            self.knob("K1", "source", "SCALE", 5)
        self.step("RHYTHMICON and its options", rhythmicon)

        def resultant():
            got = self.style("RESULTANT", stay=True)
            self.page("Accompaniment: RESULTANT", ["PAGE ACCOMPANIMENT: RESULTANT"])
            self.home()
            if k.get("style"):
                self.style(k["style"])
            return got
        self.step("the RESULTANT style", resultant)

        def patterns():
            w = self.home()
            for _ in range(4):
                self.cmd("tap", "SEQ")
                self.pause(300)
                w = self.where()
                if w["page"] == "PATTERNS":
                    break
            self.page("SEQ three times: PATTERNS", ["PAGE PATTERNS", "PATTERN "], w)
            for row in ("BASS", "CHORDS", "CHAIN"):
                for _ in range(MAX_ROWS):
                    if w["detail"].endswith("ROW " + row):
                        break
                    self.cmd("turn", "SELECT", 1)
                    self.pause(150)
                    w = self.where()
                self.page("PATTERNS: the row " + row, ["ROW " + row], w)
            self.home()
        self.step("the pattern pages", patterns)

        def arp_own():
            """ARP held, K3 up to YOUR OWN, each pattern said as it is reached: the first said is the one after the
            pattern it had, which is put back after (the settings have no row for it to be read from)."""
            seen = []
            self.cmd("listen", "press", "ARP")
            self.pause(150)
            try:
                for _ in range(len(ARP_PATTERNS) + 4):
                    got = [x[12:] for x in self.said("turn", "K3", 1) if x.startswith("ARP PATTERN ")]
                    seen += got[-1:]
                    if seen and seen[-1] == "YOUR OWN":
                        break
            finally:
                self.cmd("release", "ARP")
                self.pause(200)
            got = seen[-1] if seen else ""
            self.arp(k.get("arp"))       # (ARP held with a turn lost would have switched it)
            self.pages.append(("ARP held, K3: YOUR OWN", "ok" if got == "YOUR OWN" else "MISSING YOUR OWN", "",
                               "ARP PATTERN " + got, self.shot("arp_your_own")))
            if got != "YOUR OWN":
                self.flag("ARP held, K3 did not reach YOUR OWN (it said %r)" % got)
            first = seen[0] if seen else ""
            if first in ARP_PATTERNS[1:-1]:
                was = ARP_PATTERNS[ARP_PATTERNS.index(first) - 1]
                self.held_turn("ARP", "K3", -1, "ARP PATTERN", was, steps=len(ARP_PATTERNS) + 4)
                self.arp(k.get("arp"))
                self.notes.append("The arp's pattern was %s: put back." % was)
            elif first == "YOUR OWN":    # (it was the last or the one before: the first turn says YOUR OWN of both)
                self.notes.append("The arp's pattern was %s or YOUR OWN, which cannot be told apart from here: "
                                  "it is left at YOUR OWN." % ARP_PATTERNS[-2])
            return got
        self.step("the arp's pattern YOUR OWN", arp_own)

        def arp_sources():
            self.arp_notes("KEYS")
            for n in ARPS[1:]:
                got = self.arp_notes(n)
                w = self.arp("ON")
                self.page("ARP held, ALGORITHM: " + n, ["ARP ON " + n], w, ["ARP NOTES " + got])
                self.arp(None)
            self.arp_notes(k.get("arp_notes") or "KEYS")
        self.step("the arp's notes", arp_sources)

        def scope():
            self.home()
            self.cmd("tap", "HOME")
            self.pause(300)
            w = self.where()
            first, moved = w["detail"], False
            for _ in range(MAX_ROWS):
                if w["detail"] == "OSCILLOSCOPE":
                    break
                self.cmd("turn", "SELECT", 1)
                self.pause(150)
                w = self.where()
                moved = moved or w["detail"] != first
                if moved and w["detail"] == first:
                    break
            self.cmd("tap", "SEL")
            self.pause(400)
            self.cmd("key", 12, "down")
            self.pause(600)
            self.page("OSCILLOSCOPE", ["PAGE OSCILLOSCOPE"])
            self.cmd("key", 12, "up")
            self.home()
        self.step("the oscilloscope", scope)

        def volume():
            said = self.said("master", 2000, wait=500)
            self.page("The volume pop-up", ["VOLUME"], said=said)
            self.cmd("master", "pot")
        self.step("the volume pop-up", volume)
        self.cmd("release-all")

    def measure(self, label):
        self.where()                     # (asking sets PEAK to nothing: the next is of this stretch alone)
        self.pause(4000)
        w = self.where()
        if w["cut"]:
            self.flag("CPU, %s: the line has no CPU (cut, or no answer)" % label)
        self.table.append((label, w))
        return w

    def harmony(self):
        """C diatonic with the chord D F A C voiced 50 53 57 60, sent to the FM-1's MIDI in, so that BLOCK and the
        arp over VOICING have a chord and a voicing whatever host is there."""
        try:
            import snstate
            sm, sr, cm, cr, name, voicing = snstate.lookup(snstate.DATA, "c_diatonic", "50,53,57,60")
            for st, cc, v in snstate.encode(sm, sr, cm, cr, bpm=120, name=name, room="DEVICE CHECK", voicing=voicing):
                self.dev.midi("control_change", channel=st & 15, control=cc, value=v)
                time.sleep(0 if self.quick else 0.002)
            self.log("sent a harmony: C diatonic, D F A C voiced 50 53 57 60, 120")
            note = "The check sent a harmony of its own (C diatonic, D F A C): the FM-1 keeps it until a host sends another."
            if note not in self.notes:
                self.notes.append(note)
        except Exception as e:
            self.flag("the harmony could not be sent (%s): BLOCK and VOICING are measured on whatever is there" % e)

    def keys(self, ks, down):
        for key in ks:
            self.cmd("key", key, "down" if down else "up")

    def cpu(self, ssid=None, password=None):
        twelve = list(range(12, 24))     # (above the lowest octave, which chooses the bottom note while PLAY runs)
        self.step("VOICES to POLY", lambda: self.set_row("VOICES", "POLY"))
        self.step("PRESSURE to OFF", lambda: self.set_row("PRESSURE", "OFF"))
        self.step("chorus, delay, and reverb on", lambda: self.effects([True, True, True]))
        self.step("a harmony of its own", self.harmony)
        # STACK from the scale: every key a degree of its own, so twelve keys are twelve notes (CORRECTIVE moves
        # twelve keys onto a seven-note scale's seven)
        self.step("the key mode to STACK, the source to SCALE", lambda: self.mode("STACK", "SCALE"))
        self.play(False)
        self.arp(None)
        if self.image == "wifi":
            def wifi():
                for c in (("wifi", "on"), ("wifi", "status")):
                    self.cmd(*c)
                    self.pause(3000)
                self.measure("idle, Wi-Fi on")
                self.cmd("wifi", "scan")
                self.measure("idle, Wi-Fi scanning")
                self.pause(4000)
                self.cmd("wifi", "found")
                if ssid:
                    self.cmd("wifi", "join", ssid, *([password] if password else []), secret=(ssid, password or ""))
                    self.pause(12000)
                    self.cmd("wifi", "status", "wait", 1 if self.quick else 11000, "wifi", "status")
                    self.notes.append("Wi-Fi: a join was asked for (the network's name and password are not kept).")
            self.step("Wi-Fi on, a scan" + (", a join" if ssid else ""), wifi)
        self.step("CPU: idle", lambda: self.measure("idle"))

        def held():
            self.keys(twelve, True)
            w = self.measure("12 keys held")
            if w["voices"] is not None and w["voices"] != 12:
                self.flag("twelve keys held in STACK sound %d voices, not 12" % w["voices"])
        self.step("CPU: twelve keys", held)

        def bossa():
            self.cmd("release-all")
            self.style("BOSSA NOVA")
            self.play(True)
            self.keys(twelve, True)
            self.measure("12 keys + BOSSA NOVA")
            self.cmd("release-all")
            self.play(False)
        self.step("CPU: twelve keys and BOSSA NOVA", bossa)

        def bright():
            self.set_row("PRESSURE", "BRIGHTNESS")
            self.home()
            self.keys(twelve, True)
            for v in (32, 64, 96, 127):
                self.dev.midi("aftertouch", value=v)
                self.pause(150)
            self.measure("12 keys, PRESSURE BRIGHTNESS, channel pressure 127")
            self.dev.midi("aftertouch", value=0)
            self.cmd("release-all")
            self.set_row("PRESSURE", "OFF")
        self.step("CPU: twelve keys with pressure to brightness", bright)

        def block():
            self.harmony()
            self.mode("BLOCK", "CHORD")
            self.keys([7, 11, 15], True)
            self.measure("3 BLOCK keys held")
            self.cmd("release-all")
            self.mode("CORRECTIVE")
        self.step("CPU: three BLOCK keys", block)

        def arp_voicing():
            self.harmony()
            self.arp_notes("VOICING")
            self.play(True)
            self.arp("ON")
            self.measure("arp over VOICING + PLAY")
            self.arp(None)
            self.play(False)
        self.step("CPU: the arp over VOICING with PLAY", arp_voicing)
        if self.image == "wifi":
            self.step("Wi-Fi off", lambda: self.cmd("wifi", "off"))
        self.cmd("release-all")

    def clock_bug(self, room, port):
        """The open bug: the bridge run with --clock and no clock arriving leaves the FM-1 at LOST. Each way for 40
        s, the header read every 2 s beside what the bridge prints."""
        bridge = HERE / "room_bridge.py"
        for label, extra in (("with --clock and no clock", ["--clock", port]), ("without --clock", [])):
            rows = []
            args = [sys.executable, "-u", str(bridge)] + extra + ([room] if room else [])
            self.log("== bridge " + label + ": " + " ".join(args))
            print("the bridge " + label + ", 40 s", flush=True)
            said = []
            try:
                p = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            except Exception as e:
                self.flag("the bridge could not be started: %s" % e)
                continue
            t = threading.Thread(target=lambda: [said.append((time.time(), l.rstrip())) for l in p.stdout], daemon=True)
            t.start()
            t0, seen = time.time(), 0
            try:
                while time.time() - t0 < (0.2 if self.quick else 40):
                    w = self.where()
                    new, seen = said[seen:], len(said)
                    rows.append((round(time.time() - t0), w["host"] or "no answer", " / ".join(l for _, l in new)))
                    for _, l in new:
                        self.log("  bridge: " + l)
                    self.pause(800)      # (the read takes 1.2 s itself)
            finally:
                p.send_signal(signal.SIGINT)
                try:
                    p.wait(5)
                except subprocess.TimeoutExpired:
                    p.kill()
            self.clock.append((label, rows))
            self.pause(16000)            # (the FM-1 says LOST 15 s after the last state: a clean start for the next)

    # ---- the report
    def report(self, parts):
        o = ["# FM-1 device check", "", time.strftime("%Y-%m-%d %H:%M") + ". Parts: " + ", ".join(parts) + ".", ""]
        o += ["- " + n for n in self.notes] + [""]
        o += ["## Flags", ""] + (["- " + f for f in self.flags] if self.flags else ["None."]) + [""]
        if self.table:
            o += ["## CPU (%s image)" % self.image, "",
                  "POLY; chorus, delay, and reverb on; the sound: %s. Twelve keys are held in STACK (twelve notes). "
                  "PEAK is the highest in the four seconds before the reading."
                  % ("%d %s" % self.table[0][1]["sound"] if self.table[0][1]["sound"] else "not read"), "",
                  "| | CPU | PEAK | VOICES | limit | SHED" + (" | ANALOGUE" if self.image == "analogue" else "")
                  + (" | WIFI step, RSSI" if self.image == "wifi" else "") + " | FX on |",
                  "|---|---|---|---|---|---" + ("|---" if self.image != "plain" else "") + "|---|"]
            shed0 = None
            for label, w in self.table:
                c = lambda v: "?" if v is None else str(v)   # noqa: E731
                shed = "" if w["cut"] else str(w["shed"]) + ("" if shed0 is None else " (+%d)" % (w["shed"] - shed0))
                shed0 = w["shed"] if not w["cut"] else shed0
                row = [label, c(w["cpu"]), c(w["peak"]), c(w["voices"]), c(w["limit"]) if w["limit"] else "12", shed]
                if self.image == "analogue":
                    row.append("%d of %d waves" % w["analogue"] if w["analogue"] else "?")
                if self.image == "wifi":
                    row.append("%s, %s" % (w["wifi"][0], c(w["wifi"][1])) if w["wifi"] else "?")
                row.append(" ".join(w["fx"]) or "none")
                o.append("| " + " | ".join(row) + " |")
            o += ["", "SHED counts from the FM-1's start; (+n) is what the row added."]
            o.append("")
        if self.pages:
            o += ["## Pages", "", "| Page | Text | Said | Picture |", "|---|---|---|---|"]
            for name, verdict, raw, said, pic in self.pages:
                o.append("| %s | %s | %s | %s |" % (name, verdict, said.replace("|", "/"), pic or "none"))
            o += ["", "### The lines", ""] + ["- **%s**: `%s`" % (n, raw) for n, _, raw, _, _ in self.pages if raw] + [""]
        for label, rows in self.clock:
            o += ["## The bridge " + label, "", "| s | Header | The bridge printed |", "|---|---|---|"]
            o += ["| %d | %s | %s |" % (s, h, b.replace("|", "/")) for s, h, b in rows] + [""]
        o += ["## Pictures", ""] + (["- %s" % s for s in self.shots] if self.shots else ["None."]) + [""]
        o += ["Every command and answer: commands.log.", ""]
        path = self.out / "report.md"
        path.write_text("\n".join(o))
        return path


# -------------------------------------------------------------------- install --
def stop_bridge():
    """Any running room_bridge.py is stopped (it holds the FM-1's port and feeds it while it is written): said."""
    r = subprocess.run(["pgrep", "-f", "room_bridge.py"], capture_output=True, text=True)
    pids = [int(p) for p in r.stdout.split() if int(p) != os.getpid()]
    for pid in pids:
        with contextlib.suppress(ProcessLookupError):
            os.kill(pid, signal.SIGTERM)
    print("stopped a running room_bridge.py (%s): start it again yourself afterwards" % ", ".join(map(str, pids))
          if pids else "no room_bridge.py is running", flush=True)
    return pids


def install(package, port):
    stop_bridge()
    args = [sys.executable, str(BASE_TOOLS / "fm1_install.py"), str(package), "--yes"] + (["--port", port] if port else [])
    print("installing", package, flush=True)
    r = subprocess.run(args)
    if r.returncode:
        sys.exit("device_check: the install failed (fm1_install.py's exit code %d): nothing else was done" % r.returncode)
    print("waiting for the FM-1 to start again", flush=True)
    last = None
    for _ in range(30):
        time.sleep(2)
        try:
            return Dev(port)
        except SystemExit as e:
            last = e
    sys.exit("device_check: the FM-1 did not come back after the install (%s)" % last)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", type=pathlib.Path)
    ap.add_argument("--port")
    ap.add_argument("--install", metavar="FILE.fwsc", type=pathlib.Path)
    ap.add_argument("--pages", action="store_true")
    ap.add_argument("--cpu", action="store_true")
    ap.add_argument("--clock-bug", action="store_true")
    ap.add_argument("--ssid")
    ap.add_argument("--password")
    ap.add_argument("--room")
    ap.add_argument("--clock-port", default="IAC Driver Bus 1")
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--dry-image", choices=["plain", "analogue", "wifi"], default="plain", help=argparse.SUPPRESS)
    a = ap.parse_args(argv)
    if not (a.pages or a.cpu or a.clock_bug):
        a.pages = a.cpu = True
    if a.install and not a.install.is_file():
        sys.exit("device_check: no such package: %s" % a.install)
    out = a.out or pathlib.Path("device-check-" + time.strftime("%Y%m%d-%H%M%S"))
    if a.dry_run:
        dev = FakeDev(image=a.dry_image)
    elif a.install:
        dev = install(a.install, a.port)
    else:
        dev = Dev(a.port)
    chk = Check(dev, out, quick=a.dry_run)
    parts = [n for n, on in (("pages", a.pages), ("cpu", a.cpu), ("clock-bug", a.clock_bug)) if on]
    try:
        clean = chk.step("the crash history", chk.start)
        if a.install and not clean:
            chk.notes.append("STOPPED: a crash record after the install. Nothing was walked.")
            return 3
        chk.step("the settings as they are", chk.record)
        if a.pages:
            chk.walk()
        if a.cpu:
            chk.cpu(a.ssid, a.password)
        if a.clock_bug and not a.dry_run:
            chk.clock_bug(a.room, a.clock_port)
        return 0
    except KeyboardInterrupt:
        chk.flag("stopped by Ctrl-C")
        return 130
    finally:
        try:
            chk.restore()
            end = chk.crashes()[1]
            if end != getattr(chk, "crash0", end):
                chk.flag("the crash history changed during the check: " + " / ".join(end)[:300])
        except KeyboardInterrupt:
            chk.flag("stopped again while putting the settings back: look at the FM-1's settings by hand")
        finally:
            path = chk.report(parts)
            dev.close()
            print("%d flag%s. The report: %s" % (len(chk.flags), "" if len(chk.flags) == 1 else "s", path.resolve()))


if __name__ == "__main__":
    sys.exit(main())

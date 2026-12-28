#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""tools/device_check.py against its model of the panel: the line's reading, a row found by reading from wherever
the cursor is, a value set a detent at a time, detents lost on the way, and every setting put back after a whole
run, after a step that fails, and after Ctrl-C. No device and no MIDI."""
import pathlib
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import device_check as D  # noqa: E402

fails = 0


def check(ok, what):
    global fails
    if not ok:
        fails += 1
        print("FAIL", what)


def state(f):
    return (dict(f.val), f.source, f.fix, f.style, f.bar, f.arp_notes, f.play, f.arp, list(f.fx), sorted(f.keys),
            sorted(f.held))


def messy(drop=0, image="plain"):
    f = D.FakeDev(drop=drop, image=image)
    f.val.update({"VOICES": 0, "PRESSURE": 1, "BEND UP": 7, "BEND DOWN": 12, "WALK RHYTHM": 1, "DIM SCREEN": 2,
                  "ARP PATTERN": 4})
    f.source, f.fix, f.style, f.bar, f.arp_notes, f.play, f.arp, f.fx = 1, 5, 2, 10, 3, True, 1, [True, False, True]
    f.row, f.page = 16, "SETTINGS"
    return f


def run(f, parts=("pages", "cpu"), boom=None):
    with tempfile.TemporaryDirectory() as d:
        c = D.Check(f, d, quick=True)
        try:
            c.start()
            c.record()
            if boom:
                boom(c)
            if "pages" in parts:
                c.walk()
            if "cpu" in parts:
                c.cpu()
        except KeyboardInterrupt:
            c.flag("stopped by Ctrl-C")
        finally:
            c.restore()
            text = c.report(list(parts)).read_text()
        return c, text


# the line
w = D.parse_where("ENSEMBLE. PAGE SETTINGS: BEND UP 24. SCALE [0,1] OCTATONIC. CHORD G Bb D F. CHORD STACK WHITE. VIA USB"
                  ". PLAY BOSSA NOVA. BAR 7/8. ARP LATCH VOICING. SEQ PATTERN 2. BPM 96 HALF. FX CHORUS REVERB"
                  ". CPU 77 PEAK 81 VOICES 12 ANALOGUE 12 OF 4 WAVES OF 11 SHED 3 WIFI 8 RSSI -55")
check((w["page"], w["detail"]) == ("SETTINGS", "BEND UP 24"), "the page and its detail: %r" % ((w["page"], w["detail"]),))
check((w["source"], w["fix"], w["host"]) == ("CHORD", "STACK WHITE", "VIA USB"), "source, mode, host: %r" % (w,))
check((w["play"], w["bar"], w["arp"], w["arp_notes"]) == ("BOSSA NOVA", "7/8", "LATCH", "VOICING"), "play, bar, arp")
check(w["fx"] == ["CHORUS", "REVERB"], "the effects on")
check((w["cpu"], w["peak"], w["voices"], w["limit"], w["shed"]) == (77, 81, 12, 11, 3), "the CPU's numbers: %r" % (w,))
check(w["analogue"] == (12, 4) and w["wifi"] == (8, -55) and not w["cut"], "the measuring builds' fields")
check(D.image_of(w) == "analogue", "the image")
w = D.parse_where("ENSEMBLE. SCALE C DIATONIC. CHORD NONE. SCALE CORRECTIVE. SOLO. CPU 3 PEAK 4 VOICES 0")
check((w["page"], w["play"], w["arp"], w["bar"], w["fx"], w["limit"], w["wifi"]) == ("", None, None, None, [], None, None)
      and D.image_of(w) == "plain" and w["host"] == "SOLO", "a plain line: %r" % (w,))
w = D.parse_where("ENSEMBLE. PAGE PATTERNS: PATTERN 1 ROW BASS. SCALE C DIATONIC. CHORD D F A. CHORD BLOCK. LOST. PLAY ROCK. FX")
check(w["cut"] and w["detail"] == "PATTERN 1 ROW BASS" and w["fix"] == "BLOCK", "a line cut before the CPU")
check(D.parse_where("")["cut"], "no answer")
check(D.Check.row_of({"detail": "BEND DOWN 12"}, ["BEND UP", "BEND DOWN", "BEND"]) == ("BEND DOWN", "12"), "a row's name and value")

# a row found by reading, from any row, either way, with detents lost; a value set
with tempfile.TemporaryDirectory() as d:
    for start in (0, 5, 17):
        for drop in (0, 3):
            f = D.FakeDev(drop=drop)
            f.row = start
            c = D.Check(f, d, quick=True)
            for name in ("VOICES", "RESET EVERYTHING", "BLUETOOTH", "BEND DOWN"):
                c.find_row(name)
                check(f.ROWS[f.row][0] == name and f.page == "SETTINGS", "row %s from %d, drop %d" % (name, start, drop))
            check(c.set_row("BEND UP", "24") == "24" and f.val["BEND UP"] == 24, "BEND UP up to 24, drop %d" % drop)
            check(c.set_row("BEND UP", "0") == "0" and f.val["BEND UP"] == 0, "BEND UP down to 0")
            check(c.set_row("VOICES", "MONO") == "MONO" and c.set_row("VOICES", "POLY") == "POLY", "VOICES both ways")
            check(c.set_row("PRESSURE", "BOTH") == "BOTH" and c.set_row("PRESSURE", "OFF") == "OFF", "PRESSURE both ways")
            check(c.set_row("DIM SCREEN", "NEVER") == "NEVER", "a value it has already")
            check(not c.flags, "no flags: %r" % c.flags)
            check(c.find_row("NO SUCH ROW") is None and len(c.flags) == 1, "a row that is not there is flagged")
            check(c.set_row("PRESSURE", "LOUDER") != "LOUDER" and len(c.flags) == 2, "a value that is not there is flagged")

# a whole run puts everything back: from the settings as made, from other settings, with detents lost, each image
for make in (lambda: D.FakeDev(), messy, lambda: messy(drop=7), lambda: messy(image="analogue"), lambda: messy(image="wifi")):
    f = make()
    before = state(f)
    c, text = run(f)
    check(state(f) == before, "everything back after a run:\n  %r\n  %r" % (before, state(f)))
    check(f.page == "" and not any("NOT PUT BACK" in x for x in c.flags), "at the harmony view, nothing left: %r" % c.flags)
    check(len(c.table) >= 6 and all(not w["cut"] for _, w in c.table), "the CPU table's rows")
    check("| 12 keys held |" in text and "## Pages" in text and "Settings put back: all that were read" in text, "the report")
    check([m for m in f.midi_log if m[0] == "aftertouch"][-1][1]["value"] == 0, "the pressure sent ends at 0")
c, text = run(messy(), parts=("pages",))
check(all(v == "ok" for _, v, _, _, _ in c.pages) and len(c.pages) >= 20 and not c.flags, "every page as the manual says: %r" % c.flags)
c, text = run(D.FakeDev(image="wifi"), parts=("cpu",))
check("Wi-Fi scanning" in text and "WIFI step" in text, "the Wi-Fi image's rows")

# a page that does not say what it should is flagged
f = D.FakeDev()
f.DPROWS = [r for r in f.DPROWS if r != "CHAIN"]
c, text = run(f, parts=("pages",))
check(any("ROW CHAIN" in x for x in c.flags) and "MISSING ROW CHAIN" in text, "a missing row is flagged: %r" % c.flags)

# a step that fails, and Ctrl-C in the middle: the rest still put back
f = messy()
before = state(f)


def breaks(c):
    real, n = f.cmd, [0]

    def cmd(*a):
        n[0] += 1
        if n[0] == 40:
            raise RuntimeError("the cable")
        if n[0] == 400:
            raise KeyboardInterrupt
        return real(*a)
    f.cmd = cmd


c, text = run(f, boom=breaks)
check(state(f) == before, "everything back after an error and Ctrl-C:\n  %r\n  %r" % (before, state(f)))
check(any("the cable" in x for x in c.flags) and any("Ctrl-C" in x for x in c.flags), "both are in the flags: %r" % c.flags)

# the whole program, dry
with tempfile.TemporaryDirectory() as d:
    import contextlib
    import io
    with contextlib.redirect_stdout(io.StringIO()):
        code = D.main(["--dry-run", "--out", d])
    check(code == 0 and (pathlib.Path(d) / "report.md").is_file() and (pathlib.Path(d) / "commands.log").is_file(), "a dry run")

print("device check: the line, the rows, and the settings put back, %d failures" % fails)
sys.exit(1 if fails else 0)

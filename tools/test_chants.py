#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""MELODY MAKER's notes in the 57 scales, against a model written apart from the firmware (issue #59).

    python3 tools/test_chants.py HOST OUTDIR        HOST the simulator (./build.sh --host)

Every scale, with the final on two of its tones by turns so that all are met; the notes of two chants that go from
four degrees under the final to an octave over it. And of the model: a scale of seven notes or eight keeps the contour
exactly, a scale of six flattens one step in seven and never turns one round."""
import pathlib, re, subprocess, sys

ROOT = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))
import snstate

CLASSES = [([0, 2, 4, 5, 7, 9, 11], 12), ([0, 2, 4, 6, 7, 9, 10], 12), ([0, 2, 3, 5, 7, 8, 11], 12),
           ([0, 2, 4, 5, 7, 8, 11], 12), ([0, 1, 3, 4, 6, 7, 9, 10], 3), ([0, 1, 4, 5, 8, 9], 4), ([0, 2, 4, 6, 8, 10], 2)]
PLACE = {7: [0, 1, 2, 3, 4, 5, 6], 8: [0, 1, 2, 3, 5, 6, 7], 6: [0, 1, 2, 3, 3, 4, 5]}


def note(scale, root, own, start, deg):
    """the scale as an endless ladder of tones from its root; the final's rung, then the melody's"""
    n = len(scale)
    rung = lambda white: white // 7 * n + PLACE[n][white % 7] + start
    pitch = lambda k: 12 * (k // n) + scale[k % n] + root
    f = pitch(rung(own))
    lift = next(o for o in range(-120, 121, 12) if 56 <= f + o <= 67)
    return pitch(rung(own + deg)) + lift


chants = [(m[1], int(m[2]), m[3]) for m in re.finditer(r'\{"([^"]+)", (\d), "([^"]+)",\s+"[^"]+"\}', (ROOT.parent / "app/chants.inc").read_text())]
fails = 0
if len(chants) != 32 or any(not re.fullmatch(r"[a-z][a-z.\-]*", t) or len(t) % 8 or len(t) > 250 or len(n) > 16 for n, _, t in chants):
    fails += 1
    print("FAIL chants.inc: a chant is not as it should be")
sung = re.findall(r'\{"[^"]+", \d, "([^"]+)",\s+"([^"]+)"\}', (ROOT.parent / "app/chants.inc").read_text())
for (name, _, _), (tune, r) in zip(chants, sung):    # as sung: a character a note, and long where the grid is long
    k = [ord(c) - 48 for c in r]
    long = [m[0].endswith("-") for m in re.finditer(r"[a-z]-*", tune)]
    if len(sung) != 32 or len(k) != len(long) or any(not 0 <= x < 30 or (x % 15 // 3 > 2) != w for x, w in zip(k, long)) or not any(long):
        fails += 1
        print("FAIL %s: its sung rhythm" % name)
for scale, count in CLASSES:             # the contour, over every chant and start
    for name, own, tune in chants:
        for start in range(len(scale)):
            d = [ord(c) - 104 for c in tune if c.isalpha()]
            v = [note(scale, 0, own, start, x) for x in d]
            for i in range(1, len(d)):
                a, b = d[i] - d[i - 1], v[i] - v[i - 1]
                if a * b < 0 or (a == 0) != (b == 0) and (a == 0 or len(scale) > 6):
                    fails += 1
                    print("FAIL %s: the contour at %d" % (name, i))
lines, at, start, checks, k = ["wait 700", "tap HOME", "wait 60", "turn SELECT 8", "turn SELECT 8", "wait 60", "tap SEL",
                               "wait 60", "expect page 16"], 0, 0, 0, 0
for scale, count in CLASSES:
    for root in range(count):
        mask = snstate.mask_of([(root + x) % 12 for x in scale])
        lines += ["midi %02X %02X %02X" % m for m in snstate.encode(mask, root)] + ["wait 40"]
        for _ in range(2):
            want = k % len(scale)
            k += 1
            while start % len(scale) != want:
                start = (start % len(scale) + 1) % len(scale)
                lines.append("turn K1 1")
            pick = 0 if at else 2        # DIES IRAE and AVE MARIS STELLA, turn about
            lines += ["turn SELECT %d" % (pick - at), "wait 20"]
            at = pick
            name, own, tune = chants[at]
            for deg in sorted(set(tune) - set(".-")):
                lines.append("expect chnote%d %d" % (tune.index(deg), note(scale, root, own, start, ord(deg) - 104)))
                checks += 1
out = pathlib.Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
(out / "chants57.txt").write_text("\n".join(lines) + "\n")
p = subprocess.run([sys.argv[1], str(out / "chants57.txt"), str(out)], capture_output=True, text=True)
bad = [l for l in (p.stdout + p.stderr).splitlines() if "FAIL" in l]
print("\n".join(bad[:10]))
print("chants in the 57 scales: %d notes against the model, %d failures" % (checks, len(bad) + fails))
sys.exit(1 if bad or fails or p.returncode else 0)

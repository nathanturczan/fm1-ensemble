#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""MELODY MAKER's notes in the 57 scales, against a model written apart from the firmware (issue #59).

    python3 tools/test_chants.py HOST OUTDIR        HOST the simulator (./build.sh --host)

Every scale, with the final on two of its tones by turns so that all are met; the notes of two chants that go from
four degrees under the final to an octave over it. And of the model: every scale keeps the contour exactly:
up is up, down is down, and a note repeated is repeated."""
import collections, functools, pathlib, re, subprocess, sys

ROOT = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))
import snstate

CLASSES = [([0, 2, 4, 5, 7, 9, 11], 12), ([0, 2, 4, 6, 7, 9, 10], 12), ([0, 2, 3, 5, 7, 8, 11], 12),
           ([0, 2, 4, 5, 7, 8, 11], 12), ([0, 1, 3, 4, 6, 7, 9, 10], 3), ([0, 1, 4, 5, 8, 9], 4), ([0, 2, 4, 6, 8, 10], 2)]
PLACE = {7: [0, 1, 2, 3, 4, 5, 6], 8: [0, 1, 2, 3, 5, 6, 7], 6: [0, 1, 2, 3, 3, 4, 5]}


def note(scale, root, own, start, deg, follow=0, tune=(), croot=0):
    """the final by its sung note, the melody up and down the scale from it"""
    if follow == 2:
        return on_chord(scale, root, own, deg, croot)
    if follow and len(scale) == 7:       # (octatonic, hexatonic, and whole tone have no root to go with)
        return transposed(scale, root, own, start, deg)
    ladder, at = settled(tuple(scale), root, own, start, tuple(sorted(tune)))
    return ladder[at + deg]


@functools.lru_cache(None)
def settled(scale, root, own, start, tune):
    """-> the scale's notes, and which of them the final is on"""
    pcs, sung, n = {(root + x) % 12 for x in scale}, {1: 62, 2: 64, 3: 65, 4: 67}[own], len(scale)
    ladder = [x for x in range(-24, 160) if x % 12 in pcs]
    white = [x for x in range(-24, 160) if x % 12 in (0, 2, 4, 5, 7, 9, 11)]
    size = lambda l, x, g: l[l.index(x) + g] - x
    unlike = lambda x: sum(c * abs(size(ladder, x, g) - size(white, sung, g)) for g, c in collections.Counter(tune).items())
    near = [x for x in ladder if abs(x - sung) == min(abs(y - sung) for y in ladder)]    # of two as near, the more alike
    at = ladder.index(min(near, key=lambda x: (unlike(x), x))) + start
    while start and ladder[at] > 68:
        at -= n
    return ladder, at


def on_chord(scale, root, own, deg, croot):
    """the final the chord's root, the nearest to its sung note (of two, the lower); the melody the scale's tones round it"""
    sung = {1: 62, 2: 64, 3: 65, 4: 67}[own]
    f = min((x for x in range(40, 90) if x % 12 == croot), key=lambda x: (abs(x - sung), x))
    over = [x for x in range(f + 1, 160) if (x - root) % 12 in scale]
    under = [x for x in range(f - 1, -24, -1) if (x - root) % 12 in scale]
    return f if not deg else over[deg - 1] if deg > 0 else under[-deg - 1]


def transposed(scale, root, own, start, deg):
    """the scale as an endless ladder of tones from its root; the final's rung, then the melody's"""
    n = len(scale)
    rung = lambda white: white // 7 * n + PLACE[n][white % 7] + start
    pitch = lambda k: 12 * (k // n) + scale[k % n] + root
    f = pitch(rung(own))
    lift = next(o for o in range(-120, 121, 12) if 56 <= f + o <= 67)
    return pitch(rung(own) + deg) + lift


chants = [(m[1], int(m[2]), m[3]) for m in re.finditer(r'\{"([^"]+)", (\d), [1-8], "([^"]+)",\s+"[^"]+"\}', (ROOT.parent / "app/chants.inc").read_text())]
fails = 0
if len(chants) != 32 or any(not re.fullmatch(r"[a-z][a-z.\-]*", t) or len(t) % 8 or len(t) > 250 or len(n) > 16 for n, _, t in chants):
    fails += 1
    print("FAIL chants.inc: a chant is not as it should be")
sung = re.findall(r'\{"[^"]+", \d, [1-8], "([^"]+)",\s+"([^"]+)"\}', (ROOT.parent / "app/chants.inc").read_text())
if any((int(m) - 1) // 2 + 1 != int(o) for o, m in re.findall(r'", (\d), ([1-8]), "', (ROOT.parent / "app/chants.inc").read_text())):
    fails += 1                           # modes 1 and 2 on D, 3 and 4 on E, 5 and 6 on F, 7 and 8 on G
    print("FAIL chants.inc: a mode that is not its final's")
for (name, _, _), (tune, r) in zip(chants, sung):    # as sung: a character a note, and long where the grid is long
    k = [ord(c) - 48 for c in r]
    long = [m[0].endswith("-") for m in re.finditer(r"[a-z]-*", tune)]
    if len(sung) != 32 or len(k) != len(long) or any(not 0 <= x < 30 or (x % 15 // 3 > 2) != w for x, w in zip(k, long)) or not any(long):
        fails += 1
        print("FAIL %s: its sung rhythm" % name)
for scale, count in CLASSES:             # the contour, over every chant and start
    for name, own, tune in chants:
        for start in range(len(scale)):
          for follow in (0, 1):
            d = [ord(c) - 104 for c in tune if c.isalpha()]
            v = [note(scale, 0, own, start, x, follow, d) for x in d]
            for i in range(1, len(d)):
                a, b = d[i] - d[i - 1], v[i] - v[i - 1]
                if (a > 0) != (b > 0) or (a < 0) != (b < 0):
                    fails += 1
                    print("FAIL %s: the contour at %d" % (name, i))
for scale, _ in CLASSES:                 # .. and from every chord's root, of the scale or not
    for name, own, tune in chants:
        d = [ord(c) - 104 for c in tune if c.isalpha()]
        for croot in range(12):
            v = [note(scale, 0, own, 0, x, 2, d, croot) for x in d]
            if any((a < b) != (p < q) or (a > b) != (p > q) for a, b, p, q in zip(d, d[1:], v, v[1:])):
                fails += 1
                print("FAIL %s: the contour from the chord's root %d" % (name, croot))
every = [(s, r, frozenset((r + x) % 12 for x in s)) for s, c in CLASSES for r in range(c)]
melodies = [(own, [ord(c) - 104 for c in t if c.isalpha()]) for _, own, t in chants]
sung_in = {(own, tuple(d), r, tuple(s)): {g: note(s, r, own, 0, g, 0, d) for g in set(d)} for own, d in melodies for s, r, _ in every}
far = [abs(sung_in[own, tuple(d), r, tuple(s)][g] - sung_in[own, tuple(d), q, tuple(z)][g]) for s, r, a in every for z, q, b in every
       if a != b and len(a - b) < 2 and len(b - a) < 2 for own, d in melodies for g in set(d)]
if max(far) > 3 or sum(x > 1 for x in far) > len(far) * 0.15:    # a scale one note away does not make the melody leap
    fails += 1
    print("FAIL a neighbouring scale moves a note by %d" % max(far))
lines, at, start, checks, k = ["wait 700", "tap HOME", "wait 60", "turn SELECT 8", "turn SELECT 8", "wait 60", "tap SEL",
                               "wait 60", "expect page 16"], 0, 0, 0, 0
for scale, count in CLASSES:
    for root in range(count):
        mask = snstate.mask_of([(root + x) % 12 for x in scale])
        croot = k * 5 % 12               # (every root comes, in the scale or not)
        lines += ["midi %02X %02X %02X" % m for m in snstate.encode(mask, root, snstate.mask_of([croot, (croot + 4) % 12, (croot + 7) % 12]), croot)] + ["wait 40"]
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
            for follow in (0, 1, 2):
                lines.append("expect chfollow %d" % follow)
                for deg in sorted(set(tune) - set(".-")):
                    lines.append("expect chnote%d %d" % (tune.index(deg), note(scale, root, own, start, ord(deg) - 104, follow,
                                                                                    [ord(c) - 104 for c in tune if c.isalpha()], croot)))
                    checks += 1
                lines += ["tap SEL", "wait 20"]
                start = 0 if follow == 1 else start      # (CHORD ROOT begins on the root)
out = pathlib.Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
(out / "chants57.txt").write_text("\n".join(lines) + "\n")
p = subprocess.run([sys.argv[1], str(out / "chants57.txt"), str(out)], capture_output=True, text=True)
bad = [l for l in (p.stdout + p.stderr).splitlines() if "FAIL" in l]
print("\n".join(bad[:10]))
print("a scale one note away: %.0f%% of the notes move a semitone or not at all, the most %d semitones"
      % (100 * sum(x < 2 for x in far) / len(far), max(far)))
print("chants in the 57 scales: %d notes against the model, %d failures" % (checks, len(bad) + fails))
sys.exit(1 if bad or fails or p.returncode else 0)

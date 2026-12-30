#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Make app/chants.inc: Gregorian chants as scale degrees, for MELODY MAKER (issue #59).

    python3 tools/chants.py DIR         DIR holds GregoBaseCorpus's csv/ (v0.4, unpacked; CC0-1.0)

The corpus is https://github.com/bacor/gregobasecorpus, made from GregoBase (https://gregobase.selapa.net), CC0.
A chant is kept as its opening: whole phrases, to the first double bar with 24 notes or more before it, or to the last
bar before 100 notes. Each note is counted in scale steps from the chant's final. A B flat and a B are the same
degree (nearly every flat in the corpus is a B's, and there are no sharps). Chant has no written rhythm: every note is
one step, two where the source marks it lengthened (a dot), and a bar is a breath of one step (a full bar two)."""
import csv, os, re, sys

WANT = [
    (3441, "DIES IRAE"), (3431, "VENI CREATOR"), (2232, "AVE MARIS STELLA"), (1310, "PANGE LINGUA"),
    (2435, "SALVE REGINA"), (2290, "REGINA CAELI"), (1851, "ALMA REDEMPT."), (2153, "AVE REGINA"),
    (2539, "UT QUEANT LAXIS"), (3020, "ADORO TE"), (1718, "VICTIMAE"), (1402, "VENI SANCTE"),
    (1485, "LAUDA SION"), (2163, "STABAT MATER"), (3293, "VEXILLA REGIS"), (4146, "CONDITOR ALME"),
    (1843, "TE LUCIS"), (1911, "JESU DULCIS"), (3039, "PUER NATUS"), (72, "PUER NATUS EST"),
    (2486, "HODIE CHRISTUS"), (2169, "O SAPIENTIA"), (2719, "RORATE CAELI"), (1846, "LUMEN"),
    (1696, "UBI CARITAS"), (3038, "PARCE DOMINE"), (3021, "ATTENDE DOMINE"), (766, "REQUIEM"),
    (3541, "IN PARADISUM"), (36, "TE DEUM"), (168, "KYRIE"), (1745, "VIDERUNT OMNES"),
]
FINAL = {"1": 1, "2": 1, "3": 2, "4": 2, "5": 3, "6": 3, "7": 4, "8": 4}     # the mode's final: C 0, D 1 .. G 4


def notes_of(gabc):
    """-> [(place, steps)], place in white keys from C, or None for a breath; "::" at a double bar"""
    out, ref = [], 0
    for g in re.findall(r"\(([^)]*)\)", gabc):
        g = re.sub(r"\[[^\]]*\]", "", g)
        m = re.search(r"([cf])b?([1-4])", g)
        if m:
            ref = 3 + 2 * (int(m[2]) - 1) - (0 if m[1] == "c" else 3)
            g = g.replace(m[0], "")
        g = re.sub(r"[a-m][xy#]|[a-m]\+|z0?", "", g)          # accidentals, and the guide to the next line
        for t in re.finditer(r"([a-mA-M])([^a-mA-M,;:]*)|(::|[,;:])", g):
            if t[3]:
                out.append((None, "::" if t[3] == "::" else 2 if t[3] == ":" else 1))
            else:
                out.append((ord(t[1].lower()) - 97 - ref, 2 if "." in t[2] else 1))
    return out


def opening(seq):
    n, cut = 0, 0
    for i, (p, s) in enumerate(seq):
        if p is None:
            if n >= 24 and s == "::":
                return seq[:i]
            if n > 100:
                break
            cut = i if n else cut
        else:
            n += 1
    return seq if n <= 100 else seq[:cut]


def main(root):
    rows = {r["id"]: r for r in csv.DictReader(open(os.path.join(root, "csv", "chants.csv"), encoding="utf-8"))}
    here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "app", "chants.inc")
    with open(here, "w", encoding="utf-8") as f:
        f.write("/* Made by tools/chants.py from GregoBaseCorpus v0.4 (https://github.com/bacor/gregobasecorpus), CC0-1.0:\n"
                " * do not edit by hand. A letter a step: h is the final, g and i the degrees under and over it; '-' the note\n"
                " * held a step more, '.' a rest. The number is the final's place in a diatonic scale (C 0, D 1 .. G 4). */\n")
        for cid, name in WANT:
            r = rows[str(cid)]
            seq = opening(notes_of(r["gabc"].strip('"').replace("\\n", " ").replace("\\r", " ")))
            own = FINAL[r["mode"]]
            last = [p for p, _ in seq if p is not None][-1]
            mid = sum(p for p, _ in seq if p is not None) / sum(p is not None for p, _ in seq)
            fin = own + 7 * round((mid - 2 - own) / 7)       # (in the octave the chant moves in)
            t = ""
            for p, s in seq:
                if p is None:
                    t += "." * (2 if s == "::" else s) if t and t[-1] != "." else ""
                else:
                    t += chr(ord("h") + p - fin) + "-" * (s - 1)
            degs = [ord(c) - 104 for c in t if c.isalpha()]
            t = t.rstrip(".") + "."
            t += "." * (-len(t) % 8)
            print("%-16s mode %s %3d notes %3d steps, %3d to %2d, ends %+d" % (name, r["mode"], len(degs), len(t), min(degs), max(degs), last - fin))
            f.write('{"%s", %d, "%s"},   /* GregoBase %d: %s */\n' % (name, own, t, cid, r["incipit"]))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])

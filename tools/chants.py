#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Make app/chants.inc: Gregorian chants as scale degrees, for MELODY MAKER (issue #59).

    python3 tools/chants.py DIR         DIR holds GregoBaseCorpus's csv/ (v0.4, unpacked; CC0-1.0)

The corpus is https://github.com/bacor/gregobasecorpus, made from GregoBase (https://gregobase.selapa.net), CC0.
A chant is kept as its opening: whole phrases, to the first double bar with 24 notes or more before it, or to the last
bar before 100 notes. Each note is counted in scale steps from the chant's final. A B flat and a B are the same
degree (nearly every flat in the corpus is a B's, and there are no sharps). The rhythm is read from the source's signs,
its syllables, and its bars (notes_of), and kept twice: on the grid (QUANTIZE ON), a note one step or two and a bar a
breath of one step (a full bar two); and beside it a character a note, '0' + 15 if it trembles + 3 * length +
loudness, the length 0 to 4 for 0.5, 0.75, 1, 1.5, and 2 notes."""
import csv, json, os, re, sys

# of the corpus's editions of a chant, one that has the singers' signs
WANT = [
    (1198, "DIES IRAE"), (2923, "VENI CREATOR"), (7428, "AVE MARIS STELLA"), (1310, "PANGE LINGUA"),
    (2435, "SALVE REGINA"), (2290, "REGINA CAELI"), (1851, "ALMA REDEMPT."), (2153, "AVE REGINA"),
    (8942, "UT QUEANT LAXIS"), (7479, "ADORO TE"), (1086, "VICTIMAE"), (68, "VENI SANCTE"),
    (308, "LAUDA SION"), (2163, "STABAT MATER"), (2120, "VEXILLA REGIS"), (7424, "CONDITOR ALME"),
    (4681, "TE LUCIS"), (3968, "JESU DULCIS"), (3039, "PUER NATUS"), (72, "PUER NATUS EST"),
    (8335, "HODIE CHRISTUS"), (7450, "O SAPIENTIA"), (2719, "RORATE CAELI"), (2897, "LUMEN"),
    (3963, "UBI CARITAS"), (3038, "PARCE DOMINE"), (3021, "ATTENDE DOMINE"), (766, "REQUIEM"),
    (517, "IN PARADISUM"), (36, "TE DEUM"), (168, "KYRIE"), (1163, "VIDERUNT OMNES"),
]
FINAL = {"1": 1, "2": 1, "3": 2, "4": 2, "5": 3, "6": 3, "7": 4, "8": 4}     # the mode's final: C 0, D 1 .. G 4


ACUTE = "áéíóúýǽÁÉÍÓÚÝǼ\u0301"


def plain(field):
    """the corpus's field, which is a JSON string: its escapes undone"""
    try:
        field = json.loads(field)
    except ValueError:
        field = json.loads('"%s"' % field.strip('"'))
    return re.sub(r"[\n\r]+", " ", field)


def syllables(gabc):
    """-> [[text, whether it begins a word, its neumes]], a bar's own text among them"""
    out, fresh = [], True
    for text, g in re.findall(r"([^()]*)\(([^)]*)\)", gabc):
        text = re.sub(r"<sp>'(.*?)</sp>", "\\1\u0301", text)
        text = re.sub(r"<i>.*?</i>|<[^>]*>", "", text)
        fresh |= text[:1].isspace()
        if any(c.isalpha() for c in text) or not out:
            out.append([text, fresh, g])
            fresh = False
        else:
            out[-1][2] += "/" + g            # more notes, or a bar, with no syllable of their own
        fresh |= bool(re.search(r"[,;:]", g))
    return out


def accents(syl):
    """the syllables that carry their word's accent: the one marked, or the first of a word of two"""
    out, i = set(), 0
    while i < len(syl):
        j = i + 1
        while j < len(syl) and not syl[j][1]:
            j += 1
        marked = [k for k in range(i, j) if any(c in ACUTE for c in syl[k][0])]
        out.update(marked or ([i] if j - i == 2 else []))
        i = j
    return out


def notes_of(gabc):
    """-> [(place, length, loudness, trembles)], place in white keys from C, or None for a breath; "::" at a double bar

    The length is in notes, read thus. What the source marks: a dot is 2 (as many notes as it has dots), an episema
    1.5, the note before a quilisma 1.5. The last note before a bar is 2 where nothing is marked, before a comma 1.5
    (the mora of the voice, which editions often leave to the singer). A note with a syllable to itself is 1; the
    notes of a syllable sung on several go quicker, 0.75, but for the last of three or more and one before a break
    in the neume, which are 1. Loudness: 2 the first note of a word's accented syllable, 1 another syllable's first
    note and one with an ictus or an episema, 0 the others.
    The ornaments: a quilisma is quick, soft, and trembles (the ninth century's Aurelian has "a trembling voice"; the
    editions of today sing it lightly); a liquescent, a voice closing on a consonant, is half a note and soft; the
    notes of a strophicus are struck again on the one pitch, softer after the first."""
    out, ref = [], 0
    syl = syllables(gabc)
    acc = accents(syl)
    for si, (_, _, g) in enumerate(syl):
        g = re.sub(r"\[[^\]]*\]", "", g)
        for m in re.finditer(r"([cf])b?([1-4])", g):
            ref = 3 + 2 * (int(m[2]) - 1) - (0 if m[1] == "c" else 3)
        g = re.sub(r"[cf]b?[1-4]", "", g)
        g = re.sub(r"[a-m][xy#]|[a-m]\+|z0?", "", g)          # accidentals, and the guide to the next line
        got, bars = [], []
        for t in re.finditer(r"([a-mA-M])([^a-mA-M,;:]*)|(::|[,;:])", g):
            if t[3]:
                bars.append((len(got), t[3]))
                continue
            got.append([ord(t[1].lower()) - 97 - ref, 0.0, t[2]])
            for sign, v in ((".", 2), ("_", 1.5)):
                for k in range(1, min(t[2].count(sign), len(got)) + 1):
                    got[-k][1] = max(got[-k][1], v)
            if "w" in t[2] and len(got) > 1:
                got[-2][1] = max(got[-2][1], 1.5)
            if "/" in t[2] and not got[-1][1]:
                got[-1][1] = -1.0                              # a break after it
        n = len(got)
        for k, x in enumerate(got):
            if "w" in x[2]:
                x[1] = 0.75
            elif re.search("[~<>]", x[2]) and x[1] <= 0:
                x[1] = 0.5
            if x[1] <= 0:
                x[1] = 1 if n == 1 or x[1] < 0 or (n > 2 and k == n - 1) else 0.75
        for k in range(n + 1):
            for at, b in bars:
                if at == k:
                    if out and out[-1][0] is not None:
                        out[-1] = (out[-1][0], max(out[-1][1], 1.5 if b == "," else 2), out[-1][2], False)
                    out.append((None, "::" if b == "::" else 2 if b == ":" else 1, 0, False))
            if k < n:
                sign = got[k][2]
                loud = 0 if re.search("[w~<>]", sign) else (2 if si in acc else 1) if k == 0 else int("'" in sign or "_" in sign)
                out.append((got[k][0], got[k][1], loud, "w" in sign))
    return out


def opening(seq):
    n, cut = 0, 0
    for i, (p, s, _, _) in enumerate(seq):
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
                " * held a step more, '.' a rest. The numbers are the final's place in a diatonic scale (C 0, D 1 .. G 4) and\n"
                " * the chant's mode, 1 to 8, as its edition has it. Under the melody a\n"
                " * character a note, as it is sung: '0' + 15 if it trembles + 3 * length + loudness (2, 3, 4, 6, 8 quarters of a step). */\n")
        for cid, name in WANT:
            row = rows[str(cid)]
            seq = opening(notes_of(plain(row["gabc"])))
            own = FINAL[row["mode"]]
            last = [p for p, *_ in seq if p is not None][-1]
            mid = sum(p for p, *_ in seq if p is not None) / sum(p is not None for p, *_ in seq)
            fin = own + 7 * round((mid - 2 - own) / 7)       # (in the octave the chant moves in)
            t = r = ""
            for p, s, loud, shake in seq:
                if p is None:
                    t += "." * (2 if s == "::" else s) if t and t[-1] != "." else ""
                else:
                    t += chr(ord("h") + p - fin) + "-" * (s > 1)
                    r += chr(48 + 15 * shake + 3 * [0.5, 0.75, 1, 1.5, 2].index(s) + loud)
            degs = [ord(c) - 104 for c in t if c.isalpha()]
            t = t.rstrip(".") + "."
            t += "." * (-len(t) % 8)
            print("%-16s mode %s %3d notes %3d steps, %3d to %2d, ends %+d" % (name, row["mode"], len(degs), len(t), min(degs), max(degs), last - fin))
            f.write('{"%s", %d, %s, "%s",\n "%s"},   /* GregoBase %d: %s */\n' % (name, own, row["mode"], t, r, cid, row["incipit"]))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])

#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Make app/accomp/grooves.inc, grooves_feel.inc, and fills.inc: drum beats from the Groove MIDI Dataset (Google LLC, CC BY 4.0), as styles.

    python3 tools/grooves.py DIR        DIR holds the dataset's info.csv (groove-v1.0.0-midionly.zip, unpacked)

The dataset is 1,150 performances by ten drummers: https://magenta.withgoogle.com/datasets/groove
From a performance two bars are taken, as they were played: the pair most like all the performance's other pairs
(its most usual bars, not an average of them). What is changed: each hit goes to the nearest step of a grid (sixteenths,
or eighth triplets where the playing sits on those), its loudness to one of three levels ('3' a ghost note, '1', '2' an
accent), and each drum to the nearest the FM-1 has (it has no cymbals: a ride is the hat, its bell the cowbell, crashes
are left out, and so is the hat's pedal). grooves_feel.inc has the same bars as they were played (QUANTIZE OFF, issue
#62): each hit's place before or after its step, and its own loudness. The bass and chord rhythms beside the beats are not from the dataset.
fills.inc has the dataset's fills (REC), each whole and as played.

Needs mido."""
import cmath, collections, csv, math, os, sys
import mido

# the dataset's notes (a Roland TD-11's) -> the FM-1's drums; a note not here (crashes, the hat's pedal) is left out
DRUM = {36: "KICK", 35: "KICK", 38: "SNARE", 40: "SNARE", 37: "RIM", 48: "TOM_HI", 50: "TOM_HI", 45: "TOM_MID",
        47: "TOM_MID", 43: "TOM_LO", 58: "TOM_LO", 41: "TOM_LO", 46: "OPEN", 26: "OPEN", 42: "HAT", 22: "HAT",
        51: "HAT", 59: "HAT", 53: "BELL", 39: "CLAP", 56: "BELL", 54: "HAT", 75: "CLAVE"}
ORDER = ["KICK", "SNARE", "RIM", "CLAP", "HAT", "OPEN", "BELL", "CLAVE", "TOM_HI", "TOM_MID", "TOM_LO"]
ROWS = 6                                 # ACC_DRUMS
# the name on the screen, the number its first beat takes (0: one beat, no number; 2: a style written here has the plain
# name), the dataset's style labels and how many performances of each, what plays beside them (BESIDE), and whether
# the bars taken must have a hat, the kick on 1, and the snare on 2 and 4 (in triplets: the swing of the cymbal)
WANT = [
    ("ROCK", 2, [("rock/groove8", 1), ("rock", 3), ("rock/indie", 1)], "ROCK", 1),
    ("HALF TIME", 0, [("rock/halftime", 1)], "ROCK", 0),
    ("ROCK SHUFFLE", 0, [("rock/shuffle", 1)], "SHUFFLE", 0),
    ("PUNK", 0, [("punk", 1)], "ROCK", 0),
    ("POPS", 2, [("pop/groove7", 1), ("pop/soft", 1)], "ROCK", 1),
    ("COUNTRY", 0, [("country", 1)], "COUNTRY", 0),
    ("BLUES SHUFFLE", 0, [("blues/shuffle", 1)], "SHUFFLE", 0),
    ("FUNK", 1, [("funk/groove1", 1), ("funk/groove2", 1), ("funk/groove5", 1), ("funk", 3)], "FUNK", 1),
    ("LATIN FUNK", 0, [("funk/latin", 1)], "FUNK", 1),
    ("PURDIE SHUFFLE", 0, [("funk/purdieshuffle", 1)], "SHUFFLE", 0),
    ("NEW ORLEANS", 0, [("neworleans/funk", 1)], "FUNK", 0),
    ("SECOND LINE", 0, [("neworleans/secondline", 1)], "FUNK", 0),
    ("SOUL", 1, [("soul/groove3", 1), ("soul/groove4", 1), ("soul/groove9", 1), ("soul/groove10", 1)], "SOUL", 1),
    ("MOTOWN", 0, [("soul/motown", 1)], "SOUL", 0),
    ("HIP HOP", 1, [("hiphop/groove6", 1), ("hiphop", 3)], "HIPHOP", 1),
    ("BREAKBEAT", 0, [("dance/breakbeat", 1)], "FUNK", 0),
    ("DISCO", 2, [("dance/disco", 1)], "DISCO", 1),
    ("SWING", 2, [("jazz/swing", 2)], "SWING", 1),
    ("JAZZ FUNK", 0, [("jazz/funk", 1)], "FUNK", 0),
    ("REGGAE", 0, [("reggae", 1)], "REGGAE", 0),
    ("SLOW REGGAE", 0, [("reggae/slow", 1)], "REGGAE", 0),
    ("REGGAETON", 0, [("latin/reggaeton", 1)], "HIPHOP", 0),
    ("AFROBEAT", 1, [("afrobeat", 3)], "AFRO", 0),
    ("HIGHLIFE", 0, [("highlife", 1)], "AFRO", 0),
    ("AFRO CUBAN", 0, [("afrocuban", 1)], "TUMBAO", 0),
    ("BEMBE", 0, [("afrocuban/bembe", 1)], "LSWING", 0),
    ("CALYPSO", 0, [("afrocuban/calypso", 1)], "BRAZIL", 0),
    ("RUMBA", 0, [("afrocuban/rhumba", 1)], "TUMBAO", 0),
    ("SONGO", 0, [("latin/brazilian-songo", 1)], "TUMBAO", 0),
    ("CHA CHA", 0, [("neworleans/chacha", 1)], "TUMBAO", 0),
    ("MERENGUE", 0, [("latin/dominican-merengue", 1)], "TUMBAO", 0),
    ("BOMBA", 0, [("latin/bomba", 1)], "TUMBAO", 0),
    ("SAMBA", 2, [("latin/brazilian-samba", 1)], "BRAZIL", 0),
    ("SAMBA REGGAE", 0, [("latin/brazilian-sambareggae", 1)], "BRAZIL", 0),
    ("BOSSA NOVA", 2, [("latin/brazilian-bossa", 1)], "BRAZIL", 0),
    ("BAIAO", 0, [("latin/brazilian-baiao", 1)], "BRAZIL", 0),
    ("IJEXA", 0, [("latin/brazilian-ijexa", 1)], "BRAZIL", 0),
    ("MARACATU", 0, [("latin/brazilian-maracatu", 1)], "BRAZIL", 0),
    ("FREVO", 0, [("latin/brazilian-frevo", 1)], "BRAZIL", 0),
]
# beside a beat until the player chooses others: the grid, the bass, the chords' rhythm and length, the fills
BESIDE = {
    "FUNK": (4, "B16_B", "0000001000000010", 1, "FILL_ROLL, FILL_TOMS", "FP_ROLL, FP_TOMS"),
    "SOUL": (4, "POPS_B", "0000100000001000", 1, "FILL_TOMS, FILL_ROLL", "FP_TOMS, FP_ROLL"),
    "HIPHOP": (4, "POPS_B", "2000000000000000", 0, "FILL_ROLL, FILL_TOMS", "FP_ROLL, FP_TOMS"),
    "DISCO": (4, "DISCO_B", "0010101000101010", 1, "FILL_CLAPS, FILL_TOMS", "FP_CLAPS, FP_TOMS"),
    "ROCK": (4, "ROCK_B", "2000001000000000", 0, "FILL_TOMS, FILL_ROLL", "FP_TOMS, FP_ROLL"),
    "COUNTRY": (4, "R5_B", "0000100000001000", 1, "FILL_ROLL, FILL_TOMS", "FP_ROLL, FP_TOMS"),
    "REGGAE": (4, "RDROP_B", "0000100000001000", 1, "FILL_TOMS, FILL_ROLL", "FP_TOMS, FP_ROLL"),
    "AFRO": (4, "B16_B", "0010001000100010", 1, "FILL_LATIN, FILL_ROLL", "FP_LATIN, FP_ROLL"),
    "TUMBAO": (4, "TUMBAO_B", "1001001000101000", 1, "FILL_LATIN, FILL_ROLL", "FP_LATIN, FP_ROLL"),
    "BRAZIL": (4, "SAMBA_B", "1001001010010010", 1, "FILL_LATIN, FILL_ROLL", "FP_LATIN, FP_ROLL"),
    "SWING": (3, "SWING_B", "001000100000", 2, "FILL_TRIP_ROLL, FILL_TRIP_TOMS", "FP_TRIP_ROLL, FP_TRIP_TOMS"),
    "SHUFFLE": (3, "SHUF_B", "000100000100", 1, "FILL_TRIP_TOMS, FILL_TRIP_ROLL", "FP_TRIP_TOMS, FP_TRIP_ROLL"),
    "LSWING": (3, "LSWING_B", "200002000200", 1, "FILL_TRIP_TOMS, FILL_TRIP_ROLL", "FP_TRIP_TOMS, FP_TRIP_ROLL"),
}


def load(path):
    m = mido.MidiFile(path)
    ev = []
    for tr in m.tracks:
        t = 0
        for e in tr:
            t += e.time
            if e.type == "note_on" and e.velocity > 0 and e.note in DRUM:
                ev.append((t / m.ticks_per_beat, DRUM[e.note], e.velocity))
    return sorted(ev)


def lag_of(ev, n):
    """how far, in beats, the playing as a whole sits behind the click (less than 0: ahead of it), on a grid of n"""
    return cmath.phase(sum(cmath.exp(2j * math.pi * b * n) for b, _, _ in ev)) / (2 * math.pi * n)


def off(ev, n):
    lag = lag_of(ev, n)
    return sum(abs((b - lag) * n - round((b - lag) * n)) / n for b, _, _ in ev) / len(ev)


def tops(ev):
    """-> {drum: the velocity its loud hits have}"""
    top = {}
    for d in {d for _, d, _ in ev}:
        v = sorted(x for _, k, x in ev if k == d)
        top[d] = max(50, v[int(len(v) * 0.9)])
    return top


def played(ev, spb, at, keep):
    """-> [(step of the two bars, row, 128ths of a step from it, velocity)] for bars at and at + 1"""
    lag, top, n, out = lag_of(ev, spb), tops(ev), 4 * spb, []
    for b, d, v in ev:
        x = (b - lag) * spb
        s = max(0, round(x))
        if d in keep and at * n <= s < (at + 2) * n:
            out.append((s - at * n, keep.index(d), max(-64, min(64, round((x - s) * 128))),
                        max(1, min(127, round(v / top[d] * 120)))))
    return sorted(out)


def bars_of(ev, spb):
    """-> {bar: {(drum, step): level}}: the playing's own lead or lag is taken off first, then the nearest step"""
    lag = lag_of(ev, spb)
    top = tops(ev)
    out = collections.defaultdict(dict)
    n = 4 * spb
    for b, d, v in ev:
        s = max(0, round((b - lag) * spb))
        lev = v / top[d] * 120
        out[s // n][(d, s % n)] = max(out[s // n].get((d, s % n), 0), 1 if lev < 62 else 2 if lev < 104 else 3)
    return out


W = {"KICK": 3.0, "SNARE": 2.5, "RIM": 2.0, "HAT": 1.0, "OPEN": 1.0, "BELL": 1.5}


def far(a, b):
    """how unlike two bars are: 0 the same, 1 nothing shared; a kick or a loud snare weighs most"""
    d = t = 0.0
    for k in sorted(a.keys() | b.keys()):
        w = W.get(k[0], 1.2)
        x, y = a.get(k, 0), b.get(k, 0)
        w *= max(x, y) / 3
        t += w
        d += w * abs(x - y) / max(x, y)
    return d / t if t else 0.0


def plain(b, spb):
    if spb == 3:                         # swing: the cymbal's last triplet, twice in the bar or more
        return sum(b.get((d, k), 0) > 0 for d in ("HAT", "OPEN") for k in (2, 5, 8, 11)) > 1
    return any(d == "HAT" for d, _ in b) and b.get(("KICK", 0), 0) > 1 and all(b.get(("SNARE", k * spb), 0) > 1 for k in (1, 3))


def usual_pair(bars, spb, anchored):
    n = max(bars) + 1
    best = None
    pairs = [(bars.get(i, {}), bars.get(i + 1, {})) for i in range(0, n - 1)]
    good = [i for i, (x, y) in enumerate(pairs) if x and y and any(k[0] == "KICK" for k in list(x) + list(y))
            and (not anchored or plain(x, spb) and plain(y, spb))]
    look = good[:: max(1, len(good) // 60)]
    for i in good:
        s = sum(far(pairs[i][0], pairs[j][0]) + far(pairs[i][1], pairs[j][1]) for j in look) / (2 * len(look))
        key = (round(s, 9), -pairs[i][0].get(("KICK", 0), 0), i)     # (as usual as another: the one with its 1 plainer)
        if best is None or key < best:
            best = key
    return best and (best[0], best[2])


def main(root):
    rows = [r for r in csv.DictReader(open(os.path.join(root, "info.csv")))
            if r["beat_type"] == "beat" and r["time_signature"] == "4-4"]
    out = []
    for name, first, labels, beside, anchored in WANT:
        spb = BESIDE[beside][0]
        got = []
        for label, count in labels:
            cands = []
            for r in rows:
                if r["style"] != label:
                    continue
                ev = load(os.path.join(root, r["midi_filename"]))
                if len(ev) < 40 or ev[-1][0] < 31:
                    continue
                if spb == 4 and off(ev, 3) < off(ev, 4):
                    continue
                p = usual_pair(bars := bars_of(ev, spb), spb, anchored)
                if p:
                    cands.append((p[0] + 4 * off(ev, spb), r, bars[p[1]], bars[p[1] + 1], p[1], ev))
            cands.sort(key=lambda c: c[0])           # the steadiest first, passing over one much like another taken
            n = 0
            for c in cands:
                if n < count and all(far(c[2], g[2]) + far(c[3], g[3]) > 0.7 for g in got):
                    got.append(c)
                    n += 1
            if n < count:
                print("only %d of %d: %s" % (n, count, label), file=sys.stderr)
        for i, c in enumerate(got):
            out.append((name + (" %d" % (first + i) if first else ""), beside, c))
    write(out)
    write_fills(root)


def text(b1, b2, d, n):
    ch = "0312"
    t = "".join(ch[b.get((d, s), 0)] for b in (b1, b2) for s in range(n))
    return t[:n] if t[:n] == t[n:] else t


HEAD = """/* SPDX-License-Identifier: MPL-2.0 AND CC-BY-4.0
 * Made by tools/grooves.py: do not edit by hand. */
/* Drum beats played by drummers. The drum rows here are adapted from the Groove MIDI Dataset, Copyright (c) Google LLC,
 * CC BY 4.0 (https://creativecommons.org/licenses/by/4.0/): https://magenta.withgoogle.com/datasets/groove
 *   Jon Gillick, Adam Roberts, Jesse Engel, Douglas Eck, and David Bamman, "Learning to Groove with Inverse Sequence
 *   Transformations", International Conference on Machine Learning (ICML), 2019.
 * Changed: two bars were taken from each performance, each hit moved to the nearest step of a grid, its loudness to one
 * of three levels, and its drum to the nearest this firmware has (cymbals: the ride is the hat, crashes are left out).
 * Beside each is the performance it is from. The names, basses, chord rhythms, and fill-ins are not the dataset's. */
"""


def write(out):
    feel = []
    here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "app", "accomp", "grooves.inc")
    with open(here, "w") as f:
        f.write(HEAD)
        for name, beside, (_, r, b1, b2, at, ev) in out:
            spb, bass, chord, clen, fills, figs = BESIDE[beside]
            n = 4 * spb
            hits = collections.Counter(k[0] for b in (b1, b2) for k in b)
            keep = sorted(sorted(hits, key=lambda d: (d not in ("KICK", "SNARE"), -hits[d]))[:ROWS], key=ORDER.index)
            feel.append((name, played(ev, spb, at, keep)))
            f.write("    /* %s, bars %d and %d */\n" % (r["midi_filename"], at + 1, at + 2))
            f.write('    {"%s", %d, %d, &%s, "%s", %d, %s,\n     {' % (
                name, n, spb, bass, chord, clen, "ACC_CHROMA_LIGHT" if beside == "SWING" else "ACC_CHROMA_OFF"))
            f.write(",\n      ".join('%s("%s")' % (d, text(b1, b2, d, n)) for d in keep))
            f.write("},\n     {%s}, {%s}},\n" % (fills, figs))
    with open(here.replace("grooves.inc", "grooves_feel.inc"), "w") as f:
        f.write(HEAD.split("Changed:")[0].rstrip(" *\n") + "\n * Changed: two bars were taken from each performance and its drums put on the nearest this firmware has; the\n"
                " * playing's lead or lag as a whole was taken off, and the loudness is set against each drum's loud hits.\n"
                " * A hit: its step, its row in the beat of grooves.inc, 128ths of a step after (before) the step, velocity. */\n")
        for i, (name, hits) in enumerate(feel):
            f.write("static const acc_feel_t FEEL_%d[] = {   /* %s */" % (i, name))
            for j, h in enumerate(hits):
                f.write(("\n    " if j % 8 == 0 else " ") + "{%d,%d,%d,%d}," % h)
            f.write("\n};\n")
        f.write("const acc_feels_t ACC_GROOVE_FEEL[] = {\n")
        for i in range(len(feel)):
            f.write("    {FEEL_%d, N(FEEL_%d)},\n" % (i, i))
        f.write("};\n")
    print(len(out), "beats,", sum(len(h) for _, h in feel), "hits")


FAMILY = ["rock", "punk", "pop", "country", "funk", "soul", "gospel", "neworleans", "hiphop", "jazz", "reggae", "latin", "afrocuban"]


def fills_of(root):
    """-> [(file, family, grid, beats, [(step, drum, 128ths, velocity)])]: each fill whole, from the beat of its first hit to
    the downbeat it leads to; not those over four bars (solos), or of under four hits"""
    out, seen = [], set()
    for r in csv.DictReader(open(os.path.join(root, "info.csv"))):
        if r["beat_type"] != "fill" or r["time_signature"] != "4-4":
            continue
        ev = load(os.path.join(root, r["midi_filename"]))
        if len(ev) < 4:
            continue
        spb = 4 if off(ev, 4) <= off(ev, 3) else 3
        n, lag = 4 * spb, lag_of(ev, spb)
        v = sorted(x for _, _, x in ev)
        top = max(60, v[int(len(v) * 0.95)])     # (against the whole fill, so that one that grows still does)
        hits = []
        for b, d, x in ev:
            s = max(0, round((b - lag) * spb))
            hits.append((s, ORDER.index(d), max(-64, min(63, round(((b - lag) * spb - s) * 128))), max(1, min(127, round(x / top * 118)))))
        while hits and hits[-1][0] and hits[-1][0] % n == 0:     # the downbeat it arrives on is the beat's own
            hits.pop()
        if len(hits) < 4:
            continue
        first = min(h[0] for h in hits) // spb
        beats = (max(h[0] for h in hits) // n + 1) * 4 - first
        if beats > 16:
            continue
        hits = sorted((s - first * spb, d, o, x) for s, d, o, x in hits)
        key = (spb, beats, frozenset(h[:2] for h in hits))
        if key not in seen:
            seen.add(key)
            out.append((r["midi_filename"], FAMILY.index(r["style"].split("/")[0]), spb, beats, hits))
    return sorted(out, key=lambda f: (f[1], f[2], f[0]))


def write_fills(root):
    fills, at = fills_of(root), 0
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "app", "accomp", "fills.inc"), "w") as f:
        f.write(HEAD.split("Changed:")[0].replace("Drum beats", "Fills").rstrip(" *\n") + "\n * Changed: each fill is whole, without the downbeat it leads to; its drums are the nearest this firmware has (crashes\n"
                " * are left out); its lead or lag as a whole was taken off, and its loudness set against its loud hits. */\n")
        f.write("const uint8_t ACC_FILL_DRUM[] = {%s};\n" % ", ".join("DR_" + d.replace("BELL", "COWBELL") for d in ORDER))
        f.write("/* a hit: its step, its drum (above), 128ths of a step after (before) the step, velocity */\nstatic const acc_feel_t FILL_HIT[] = {\n")
        for name, _, _, _, hits in fills:
            f.write("    /* %s */\n" % name)
            for j in range(0, len(hits), 10):
                f.write("    " + " ".join("{%d,%d,%d,%d}," % h for h in hits[j:j + 10]) + "\n")
        f.write("};\n/* its hits, how many, steps a beat, beats, its style (ACC_FAM_*) */\nconst acc_played_t ACC_PLAYED[] = {\n")
        for name, fam, spb, beats, hits in fills:
            f.write("    {&FILL_HIT[%d], %d, %d, %d, %d},\n" % (at, len(hits), spb, beats, fam))
            at += len(hits)
        f.write("};\nconst unsigned ACC_NPLAYED = sizeof ACC_PLAYED / sizeof ACC_PLAYED[0];\n")
    print(len(fills), "fills,", at, "hits; beats:", sorted(collections.Counter(f[3] for f in fills).items()))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])

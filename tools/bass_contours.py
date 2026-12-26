#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Count the bass figures in a folder of MIDI files, reduced to a rhythm and a contour.

For every file with a bass track (General MIDI programs 32 to 39, not the drum channel), each bar of the bass becomes
  - a rhythm: where its notes start, on a grid of 16 steps a bar (12 if the bar's notes sit on triplets), and
  - a contour: for each of those notes, whether it is the same as the note before, higher, or lower (s, u, d).
No pitch, interval, key, or length is kept. The figures are counted across the whole folder, with the number of
different files each appears in, so that what comes out is what many pieces share and not any one piece's line.

    tools/bass_contours.py FOLDER --out figures.json [--min-files 5] [--top 400]

The firmware resolves a contour against the harmony of the moment (issue #31): the rhythm is kept, the notes are not.
"""
import argparse, collections, json, os, sys
from multiprocessing import Pool

try:
    import mido
except ImportError:
    sys.exit("needs mido: pip install mido")


def bars_of(path):
    """-> (genre, [(grid, rhythm, contour), ...]) for one file, or None."""
    try:
        m = mido.MidiFile(path, clip=True)
    except Exception:
        return None
    if m.type == 2 or m.ticks_per_beat <= 0:
        return None
    tpb = m.ticks_per_beat
    prog, notes, num, den = {}, collections.defaultdict(list), 4, 4
    for tr in m.tracks:
        t = 0
        for e in tr:
            t += e.time
            if e.type == "program_change":
                prog.setdefault(e.channel, e.program)
            elif e.type == "note_on" and e.velocity > 0:
                notes[e.channel].append((t, e.note))
            elif e.type == "time_signature" and t == 0:
                num, den = e.numerator, e.denominator
    if (num, den) not in ((4, 4), (3, 4)):
        return None
    cands = [c for c, p in prog.items() if 32 <= p <= 39 and c != 9 and len(notes[c]) >= 16]
    if not cands:
        return None
    ch = max(cands, key=lambda c: len(notes[c]))
    seq = sorted(notes[ch])
    bar = tpb * num
    out, prev, by_bar = [], None, collections.defaultdict(list)
    for t, n in seq:
        by_bar[t // bar].append((t % bar, n))
    for b in sorted(by_bar):
        hits = by_bar[b]
        best = None
        for per_beat in (4, 3):                      # sixteenths, or triplets
            steps = per_beat * num
            unit = bar / steps
            err = sum(abs(t / unit - round(t / unit)) for t, _ in hits) / len(hits)
            if best is None or err < best[0] - 0.02:
                best = (err, steps, unit)
        err, steps, unit = best
        if err > 0.2:
            prev = hits[-1][1]
            continue
        cells = {}
        for t, n in hits:                            # one note a step: the lowest, as a bass
            s = int(round(t / unit)) % steps
            cells[s] = min(n, cells.get(s, 127))
        if len(cells) < 2:
            prev = hits[-1][1]
            continue
        rhythm = "".join("1" if s in cells else "0" for s in range(steps))
        contour = ""
        for s in sorted(cells):
            n = cells[s]
            contour += "s" if prev is None or n == prev else "u" if n > prev else "d"
            prev = n
        out.append((steps, rhythm, contour))
    parts = os.path.normpath(path).split(os.sep)
    return parts, out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("folder")
    ap.add_argument("--out", required=True)
    ap.add_argument("--min-files", type=int, default=5, help="keep figures found in at least this many files")
    ap.add_argument("--top", type=int, default=400)
    a = ap.parse_args()
    root = os.path.abspath(a.folder)
    files = [os.path.join(d, f) for d, _, fs in os.walk(root) for f in fs if f.lower().endswith((".mid", ".midi"))]
    fig_files = collections.defaultdict(set)
    fig_bars = collections.Counter()
    fig_folder = collections.defaultdict(collections.Counter)
    rhythm_files = collections.defaultdict(set)
    used = 0
    with Pool() as pool:
        for i, r in enumerate(pool.imap_unordered(bars_of, files, chunksize=64)):
            if not r or not r[1]:
                continue
            used += 1
            parts, bars = r
            rel = os.path.relpath(os.sep.join(parts), root).split(os.sep)
            folder = rel[0] if len(rel) > 1 else "."
            for steps, rhythm, contour in bars:
                k = (steps, rhythm, contour)
                fig_files[k].add(i)
                fig_bars[k] += 1
                fig_folder[k][folder] += 1
                rhythm_files[(steps, rhythm)].add(i)
    figs = [k for k in fig_files if len(fig_files[k]) >= a.min_files]
    figs.sort(key=lambda k: -len(fig_files[k]))
    rhythms = sorted(rhythm_files, key=lambda k: -len(rhythm_files[k]))
    json.dump({
        "files_seen": len(files), "files_with_bass": used, "min_files": a.min_files,
        "figures": [{"steps": k[0], "rhythm": k[1], "contour": k[2], "files": len(fig_files[k]), "bars": fig_bars[k],
                     "folders": dict(fig_folder[k].most_common(4))} for k in figs[:a.top]],
        "rhythms": [{"steps": k[0], "rhythm": k[1], "files": len(rhythm_files[k])} for k in rhythms[:a.top]
                    if len(rhythm_files[k]) >= a.min_files],
    }, open(a.out, "w"), indent=1)
    print(f"{len(files)} files, {used} with a bass track, {len(figs)} figures in {a.min_files} files or more -> {a.out}")


if __name__ == "__main__":
    main()

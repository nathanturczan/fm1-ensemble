#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""docs/img/panel.svg and docs/img/mark.svg: the FM-1's panel as a diagram, and the Scale Navigator mark.

The layout is the one docs/FM1-NOTES.md records ("What the panel prints"): the positions from fm1-emulator's panel
(src/hw/pi32v2/fm1-panel.c, measured from the product photo), the words as printed. A diagram, not the product's
artwork. The mark's corners are the title screen's (app/app.c, LOGO_V).

  python3 docs/manual/panel.py
"""
import pathlib

OUT = pathlib.Path(__file__).resolve().parent.parent / "img"
FONT = "'Avenir Next Condensed','DIN Condensed','Arial Narrow','Helvetica Neue',Arial,sans-serif"
INK, MID, PALE, PAPER = "#111111", "#6b6b6b", "#c9c9c9", "#ffffff"
OX, OY = 305 - 30, 143 - 24          # the emulator's coordinates to the drawing's


def t(x, y, s, size=16, fill=INK, anchor="middle", weight=600, extra=""):
    return (f'<text x="{x:.0f}" y="{y:.0f}" font-size="{size}" fill="{fill}" text-anchor="{anchor}" '
            f'font-weight="{weight}" {extra}>{s}</text>')


def panel():
    o = []
    W, H = 1400, 1310
    o.append(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" font-family="{FONT}">')
    o.append(f'<rect width="{W}" height="{H}" fill="{PAPER}"/>')
    # the body
    o.append(f'<rect x="30" y="24" width="1340" height="797" rx="70" fill="#f4f4f2" stroke="{INK}" stroke-width="3"/>')
    # the screen
    sx, sy = 650 - OX, 201 - OY
    o.append(f'<rect x="{sx}" y="{sy}" width="319" height="318" rx="30" fill="{INK}"/>')
    o.append(t(sx + 160, sy + 150, "SCREEN", 22, "#ffffff"))
    o.append(t(sx + 160, sy + 178, "240 × 240", 16, "#9a9a9a", weight=500))
    # the knobs: MASTER, SELECT, PRESETS, ALGORITHM, KNOB1..4
    knobs = [("MASTER", 413, 268), ("SELECT", 556, 268), ("PRESETS", 413, 408), ("ALGORITHM", 556, 408),
             ("KNOB1", 1061, 268), ("KNOB2", 1212, 268), ("KNOB3", 1362, 268), ("KNOB4", 1514, 268)]
    for name, x, y in knobs:
        x, y = x - OX, y - OY
        o.append(f'<circle cx="{x}" cy="{y}" r="31" fill="{PAPER}" stroke="{INK}" stroke-width="3"/>')
        o.append(f'<line x1="{x}" y1="{y - 27}" x2="{x}" y2="{y - 12}" stroke="{INK}" stroke-width="3"/>')
        o.append(t(x, y - 46, name, 17))
    # the twelve buttons, and the two octave buttons
    btn = ["FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ", "PLAY", "REC"]
    for i, name in enumerate(btn):
        x, y = 1044 + (i % 6) * 84 - OX, 383 + (i // 6) * 84 - OY
        o.append(f'<rect x="{x}" y="{y}" width="70" height="66" rx="8" fill="{PAPER}" stroke="{INK}" stroke-width="3"/>')
        o.append(t(x + 35, y + 40, name, 19))
    for i, name in enumerate(["OCT−", "OCT+"]):
        x, y = 394 + i * 104 - OX, 497 - OY
        o.append(f'<rect x="{x}" y="{y}" width="82" height="44" rx="8" fill="{PAPER}" stroke="{INK}" stroke-width="3"/>')
        o.append(t(x + 41, y + 29, name, 18))
    # the keys: sixteen white, eleven black after white 1 2 3 5 6 8 9 10 12 13 15
    black_after = {1, 2, 3, 5, 6, 8, 9, 10, 12, 13, 15}
    labels = ["OP1", "OP2", "OP3", "OP4", "OP5", "OP6", "PIT", "GLO", "MONO", "POLY", ""]
    b = 0
    for w in range(1, 17):
        x, y = 372 + (w - 1) * 76 - OX, 748 - OY
        o.append(f'<rect x="{x}" y="{y}" width="66" height="124" rx="8" fill="{PAPER}" stroke="{INK}" stroke-width="3"/>')
        o.append(t(x + 33, y + 108, f"{w:02d}", 17, MID))
        if w in black_after:
            x, y = 410 + (w - 1) * 76 - OX, 620 - OY
            o.append(f'<rect x="{x}" y="{y}" width="66" height="122" rx="8" fill="{INK}"/>')
            if labels[b]:
                o.append(t(x + 33, y + 30, labels[b], 17, "#ffffff"))
            b += 1
    o.append(t(372 - OX - 18, 748 - OY + 70, "F3", 16, MID, "end", 500))
    o.append(t(372 + 15 * 76 + 66 - OX + 18, 748 - OY + 70, "G5", 16, MID, "start", 500))

    # the legend
    def col(x, y, title, rows, width):
        o.append(t(x, y, title, 22, INK, "start", 700, 'letter-spacing="1.5"'))
        o.append(f'<line x1="{x}" y1="{y + 10}" x2="{x + width}" y2="{y + 10}" stroke="{INK}" stroke-width="2"/>')
        y += 40
        for name, lines in rows:
            o.append(t(x, y, name, 21, INK, "start", 700))
            for ln in lines:
                o.append(t(x + 104, y, ln, 21, "#333333", "start", 500))
                y += 27
            y += 7

    col(30, 870, "BUTTONS", [
        ("FX", ["The filter's page"]),
        ("SEL", ["The ensembles to follow;", "in a list, opens the entry"]),
        ("ENV", ["The envelope's page"]),
        ("LFO", ["The LFO's page"]),
        ("EDIT", ["The sound's operators: the", "labelled black keys choose"]),
        ("GLO", ["The settings", "(in EDIT: the GLO section)"]),
        ("HOME", ["The harmony view; from", "there, the home screen"]),
    ], 420)
    col(490, 870, "", [
        ("SAVE", ["Keeps the settings now"]),
        ("ARP", ["Arpeggiator: on, latch, off.", "Held: K1 rate, K2 range"]),
        ("SEQ", ["The accompaniment's page"]),
        ("PLAY", ["Accompaniment on and off.", "Held: K1 level, K2 bass octave,", "K3 and K4 polyrhythm,",
                  "SELECT and ALGORITHM bar length"]),
        ("REC", ["A fill-in while it plays.", "Stopped, held a second:", "Bluetooth off or on"]),
        ("OCT− OCT+", ["", "The keys' octave, down and up"]),
    ], 420)
    col(950, 870, "KNOBS AND KEYS", [
        ("MASTER", ["Volume"]),
        ("SELECT", ["Moves through lists and rows"]),
        ("PRESETS", ["The sound"]),
        ("ALGORITHM", ["", "The loaded sound's FM algorithm"]),
        ("KNOB1–4", ["The four values of the page:", "on the harmony view K1 source,", "K2 mode, K3 interrupt,",
                     "K4 the chord as notes or name"]),
        ("KEYS", ["F3 to G5. The black keys' labels", "work in EDIT; the lowest twelve", "choose the bottom note while",
                  "the accompaniment plays"]),
    ], 420)
    o.append("</svg>")
    (OUT / "panel.svg").write_text("\n".join(o) + "\n")


def mark():
    v = [(256, 183), (318, 218), (318, 292), (256, 327), (194, 292), (194, 218),
         (256, 76), (286, 93), (286, 129), (256, 146), (226, 129), (226, 93),
         (256, 365), (286, 382), (286, 418), (256, 435), (226, 418), (226, 382),
         (83, 166), (155, 166), (155, 202), (83, 202),
         (356, 176), (428, 148), (428, 193), (356, 211),
         (355, 310), (428, 310), (428, 346), (355, 346),
         (82, 293), (155, 319), (155, 355), (82, 337)]
    pieces = [(0, 6, "#DDA0FF"), (6, 6, "#FFB8FF"), (12, 6, "#96AEFF"), (18, 4, "#FFB8FF"), (22, 4, "#DDA0FF"),
              (26, 4, "#96AEFF"), (30, 4, "#5CFFE8")]
    o = ['<svg xmlns="http://www.w3.org/2000/svg" viewBox="56 56 400 400">', '<rect x="56" y="56" width="400" height="400" fill="#000000"/>']
    for at, n, c in pieces:
        pts = " ".join(f"{x},{y}" for x, y in v[at:at + n])
        o.append(f'<polygon points="{pts}" fill="{c}"/>')
    o.append("</svg>")
    (OUT / "mark.svg").write_text("\n".join(o) + "\n")


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    panel()
    mark()

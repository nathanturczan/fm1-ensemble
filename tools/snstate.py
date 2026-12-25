#!/usr/bin/env python3
"""Send a harmonic state (scale, chord, tempo) to FM-1s running the ensemble firmware (docs/PROTOCOL.md).

  tools/snstate.py sim  c_diatonic [CHORD_ID] [--bpm 96]     the simulator's script lines ("midi BF ..")
  tools/snstate.py send c_diatonic [CHORD_ID] [--bpm 96]     to every MIDI output whose name contains --port
  tools/snstate.py ports                                     the MIDI outputs this computer sees

Scale and chord ids are Ensemble Jammer's (pressing_scale_dict.json, chords_no_supersets.json; --data DIR).
A chord may also be given as pitch classes with its root first: "2,5,9,0".
"""
import argparse, json, pathlib, sys

DATA = pathlib.Path(__file__).resolve().parents[2] / "Ensemble-Jammer" / "src" / "data"
STATUS, CC_FIRST, CC_COMMIT, CC_NAME = 0xBF, 102, 110, 111
NAME_MAX = 20
ROOTS = {"a": "A", "b": "B", "c": "C", "d": "D", "e": "E", "f": "F", "g": "G",
         "as": "Bb", "bs": "C", "cs": "Db", "ds": "Eb", "es": "F", "fs": "F#", "gs": "Ab"}
PC_NAMES = ["C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"]


def ascii_name(text):
    """A name in the characters the FM-1 draws: b and # for the accidentals."""
    text = text.replace("\u266d", "b").replace("\u266f", "#")
    return "".join(c for c in text if 32 <= ord(c) < 127)[:NAME_MAX]


def chord_name(chord_id):
    """ "gs_m7-42" -> "Ab m7": the root spelled as Scale Navigator spells it, the voicing's number dropped."""
    head = chord_id.rsplit("-", 1)[0] if "-" in chord_id else chord_id
    root, _, suffix = head.partition("_")
    return ascii_name((ROOTS.get(root, root.upper()) + " " + suffix).strip())


def mask_of(pcs):
    m = 0
    for p in pcs:
        m |= 1 << (int(p) % 12)
    return m


def encode(scale_mask, scale_root, chord_mask=0, chord_root=0, bpm=None, name=""):
    """The control changes of one state, as (status, cc, value): the eight values, the chord's name, the commit."""
    bpm10 = 0 if bpm is None else max(1, min(16383, round(bpm * 10)))
    vals = [scale_mask & 0x7F, scale_mask >> 7, scale_root % 12, chord_mask & 0x7F, chord_mask >> 7,
            chord_root % 12, bpm10 >> 7, bpm10 & 0x7F]
    chars = [ord(c) for c in ascii_name(name or "")]
    check = 0
    for v in vals + chars:
        check ^= v
    return ([(STATUS, CC_FIRST + i, v) for i, v in enumerate(vals)] + [(STATUS, CC_NAME, c) for c in chars]
            + [(STATUS, CC_COMMIT, check)])


def lookup(data, scale_id, chord):
    scales = json.loads((data / "pressing_scale_dict.json").read_text())
    s = scales[scale_id]
    cm = cr = 0
    name = ""
    if chord:
        if "," in chord:
            pcs = [int(p) for p in chord.split(",")]
            cm, cr = mask_of(pcs), pcs[0] % 12
        else:
            c = json.loads((data / "chords_no_supersets.json").read_text())[chord]
            cm, cr = mask_of(c["original_voicing"]), c["root"]
            name = chord_name(chord)
    return mask_of(s["pitch_classes"]), s["root"], cm, cr, name


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=["sim", "send", "ports"])
    ap.add_argument("scale", nargs="?")
    ap.add_argument("chord", nargs="?")
    ap.add_argument("--bpm", type=float)
    ap.add_argument("--port", default="FM-1", help="send: part of the MIDI output's name (default FM-1)")
    ap.add_argument("--data", type=pathlib.Path, default=DATA)
    a = ap.parse_args()
    if a.cmd == "ports":
        import mido
        print("\n".join(mido.get_output_names()))
        return
    if not a.scale:
        ap.error("a scale id is needed")
    sm, sr, cm, cr, name = lookup(a.data, a.scale, a.chord)
    msgs = encode(sm, sr, cm, cr, bpm=a.bpm, name=name)
    if a.cmd == "sim":
        for m in msgs:
            print("midi %02X %02X %02X" % m)
        return
    import mido
    names = [n for n in mido.get_output_names() if a.port.lower() in n.lower()]
    if not names:
        sys.exit("no MIDI output named like %r; see: tools/snstate.py ports" % a.port)
    for n in names:
        with mido.open_output(n) as out:
            for m in msgs:
                out.send(mido.Message.from_bytes(list(m)))
        print("sent to", n)


if __name__ == "__main__":
    main()

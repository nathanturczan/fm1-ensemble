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
STATUS, CC_FIRST, CC_COMMIT = 0xBF, 102, 110


def mask_of(pcs):
    m = 0
    for p in pcs:
        m |= 1 << (int(p) % 12)
    return m


def encode(scale_mask, scale_root, chord_mask=0, chord_root=0, bpm=None):
    """The nine control changes of one state, as (status, cc, value)."""
    bpm10 = 0 if bpm is None else max(1, min(16383, round(bpm * 10)))
    vals = [scale_mask & 0x7F, scale_mask >> 7, scale_root % 12, chord_mask & 0x7F, chord_mask >> 7,
            chord_root % 12, bpm10 >> 7, bpm10 & 0x7F]
    check = 0
    for v in vals:
        check ^= v
    return [(STATUS, CC_FIRST + i, v) for i, v in enumerate(vals)] + [(STATUS, CC_COMMIT, check)]


def lookup(data, scale_id, chord):
    scales = json.loads((data / "pressing_scale_dict.json").read_text())
    s = scales[scale_id]
    cm = cr = 0
    if chord:
        if "," in chord:
            pcs = [int(p) for p in chord.split(",")]
            cm, cr = mask_of(pcs), pcs[0] % 12
        else:
            c = json.loads((data / "chords_no_supersets.json").read_text())[chord]
            cm, cr = mask_of(c["original_voicing"]), c["root"]
    return mask_of(s["pitch_classes"]), s["root"], cm, cr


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
    msgs = encode(*lookup(a.data, a.scale, a.chord), bpm=a.bpm)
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

#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 fm1-ensemble contributors
"""Play a whole piece's harmony into the simulator and check that the FM-1 takes every state.

  tools/piece_check.py SKETCHPAD.json TIMELINE.json [--sim app/build/host/ensemble_host]

The piece is a Scale Navigator sketchpad (its nodes: one of the 57 scales by id, or a custom scale and chord with
their pitch classes, quarter tones included) and a timeline of which node sounds when. Each event is turned into
the room document a host would write, put through the bridge's state_of and the encoder, and sent; after each the
simulator must hold exactly that state, with nothing refused. Build the simulator first (./build.sh --host).
"""
import argparse, json, pathlib, subprocess, sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import room_bridge, snstate

ROOT = pathlib.Path(__file__).resolve().parents[1]


def doc_of(node, bpm):
    c = node.get("custom") or {}
    d = {"scaleData": node.get("scaleId"), "chordData": node.get("chordName"), "bpm": bpm}
    if c.get("scale"):
        d["scaleInfo"] = c["scale"]
    if c.get("chord"):
        d["chordInfo"] = c["chord"]
    return d


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("sketchpad", type=pathlib.Path)
    ap.add_argument("timeline", type=pathlib.Path)
    ap.add_argument("--sim", type=pathlib.Path, default=ROOT / "app" / "build" / "host" / "ensemble_host")
    ap.add_argument("--data", type=pathlib.Path, default=snstate.DATA)
    a = ap.parse_args()
    nodes = json.loads(a.sketchpad.read_text())["nodes"]
    tl = json.loads(a.timeline.read_text())
    tables = ({}, {})
    if (a.data / "chords_no_supersets.json").exists():
        tables = (json.loads((a.data / "pressing_scale_dict.json").read_text()),
                  json.loads((a.data / "chords_no_supersets.json").read_text()))
    out, bent, none, left = ["wait 2500", "expect rxbad 0"], 0, 0, 0
    for e in tl["events"]:
        node = nodes[e["node"] - 1]              # (a timeline counts its nodes from 1)
        st = room_bridge.state_of(doc_of(node, tl.get("tempo")), tables)
        if st is None:
            none += 1
            print("no state for node %d (%s)" % (e["node"], node.get("scaleId")))
            continue
        left += "left out" in st[8]
        bent += st[6] is not None
        out.append("# %.2f s, node %d: %s" % (e["time_sec"], e["node"], st[8]))
        out += ["midi %02X %02X %02X" % m for m in snstate.encode(st[0], st[1], st[2], st[3], bpm=st[4], name=st[5],
                                                                   room="Piece", tuning=st[6], scale_name=st[7],
                                                                   voicing=st[9])]
        out += ["wait 40", "expect rxbad 0", "expect scale %d" % st[0], "expect chord %d" % st[2],
                "expect croot %d" % st[3], "expect bent %d" % (st[6] is not None)]
        out += ["expect tune%d %d" % (k, t) for k, t in enumerate(st[6] or []) if t]
        out += ["key 14 down", "wait 30", "key 14 up", "wait 10"]   # and a key is played in it
    script = a.sim.parent / "piece.txt"
    script.write_text("\n".join(out) + "\n")
    r = subprocess.run([str(a.sim), str(script), str(a.sim.parent)], capture_output=True, text=True)
    fails = [l for l in (r.stdout + r.stderr).splitlines() if "FAIL" in l]
    print("\n".join(fails[:20]))
    print("%d events, %d with bent keys, %d with no state, %d with a pitch left out; %d failed checks"
          % (len(tl["events"]), bent, none, left, len(fails)))
    sys.exit(1 if fails or r.returncode or none else 0)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 fm1-ensemble contributors
"""Checks of tools/twelvekey.py: harmony-core's shared vectors (a copy of the ones this needs is below, so the
check runs anywhere), and, where the neighbouring repositories are present, the same answers as the JavaScript
(strudel-scalenav's scaleMessage.js) on every state of a piece given with --piece (a Scale Navigator sketchpad
file with custom scales).

  tools/test_twelvekey.py [--piece FILE.json]
"""
import argparse, json, pathlib, subprocess, sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import snstate, twelvekey

HERE = pathlib.Path(__file__).resolve()
SHARED = HERE.parents[2] / "harmony-core" / "test" / "fixtures" / "twelve-key-vectors.json"
JS = HERE.parents[2] / "strudel-scalenav" / "scaleMessage.js"
CLASS_INDEX = {"acoustic": 0, "diatonic": 1, "harmonic_major": 2, "harmonic_minor": 3, "octatonic": 4, "hexatonic": 5,
               "whole_tone": 6}
# harmony-core's test/fixtures/twelve-key-vectors.json, 2026-12-26: [pitch classes, keys in use, [key, offset]...]
VECTORS = [
    ([0, 1.5, 3, 5, 6.5, 8, 10], [0, 2, 3, 5, 7, 8, 10], [[2, -0.5], [7, -0.5]]),
    ([0, 1, 3, 5, 6.5, 8, 10], [0, 1, 3, 5, 7, 8, 10], [[7, -0.5]]),
    ([0, 1, 3, 5, 6, 7.5, 10], [0, 1, 3, 5, 6, 8, 10], [[8, -0.5]]),
    ([0, 1, 3, 5, 7.5, 8, 10], [0, 1, 3, 5, 7, 8, 10], [[7, 0.5]]),
    ([0, 1.5, 4, 5, 7, 8.5, 10], [0, 2, 4, 5, 7, 9, 10], [[2, -0.5], [9, -0.5]]),
    ([0, 2, 3, 5, 6.5, 8, 10], [0, 2, 3, 5, 7, 8, 10], [[7, -0.5]]),
    ([0, 2, 3, 5, 7.5, 8, 10], [0, 2, 3, 5, 7, 8, 10], [[7, 0.5]]),
    ([0, 1, 3, 5.5, 6, 8, 10], [0, 1, 3, 5, 6, 8, 10], [[5, 0.5]]),
    ([0, 1, 3, 5, 7, 8, 10.5], [0, 1, 3, 5, 7, 8, 10], [[10, 0.5]]),
    ([1, 3, 4, 6, 8, 9, 10.5], [1, 3, 4, 6, 8, 9, 11], [[11, -0.5]]),
    ([0, 2, 4, 5, 7, 9, 10], [0, 2, 4, 5, 7, 9, 10], []),
    ([0, 2, 4, 6, 8, 9, 11], [0, 2, 4, 6, 8, 9, 11], []),
    ([0, 2, 3.5, 4.5, 5, 7, 9], [0, 2, 3, 4, 5, 7, 9], [[3, 0.5], [4, 0.5]]),   # two bent pitches, two keys
]
fails = 0


def check(ok, what):
    global fails
    if not ok:
        fails += 1
        print("FAIL", what)


def one(pcs, keys, bent, what, stand_in=None):
    mask, offsets, sid, left = twelvekey.projection(pcs)
    check(mask == snstate.mask_of(keys), "%s: keys %s" % (what, [k for k in range(12) if mask >> k & 1]))
    check([[k, offsets[k]] for k in range(12) if offsets[k]] == [list(b) for b in bent], "%s: bent %s" % (what, offsets))
    check(not left, "%s: left out %s" % (what, left))
    if stand_in is not None and sid:
        pcs57, root = snstate.scale_from_id(sid)
        cls = sid.split("_", 1)[1] if sid.split("_")[0] in snstate.ROOT_PC else sid.rsplit("_", 1)[0]
        check(CLASS_INDEX[cls] == stand_in[1], "%s: stand-in %s" % (what, sid))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--piece", type=pathlib.Path)
    a = ap.parse_args()
    for pcs, keys, bent in VECTORS:
        one(pcs, keys, bent, str(pcs))
    n = len(VECTORS)
    if SHARED.exists():
        for v in json.loads(SHARED.read_text())["vectors"]:
            one(v["pitchClasses"], v["keysInUse"], v["bent"], v["name"], v["standIn"])
            n += 1
    # the chord fitted: a plain A flat under a scale whose A flat is a quarter tone flat takes that pitch
    cp, root = twelvekey.fit_chord([1, 5, 6, 8, 10], 6, [0, 1, 3, 5, 6, 7.5, 10])
    check(cp == [1, 5, 6, 7.5, 10] and root == 6, "fit_chord %s %s" % (cp, root))
    cp, root = twelvekey.fit_chord([2, 5, 7, 10], 7, [0, 2, 3, 5, 6.5, 8, 10])
    check(cp == [2, 5, 6.5, 10] and root == 6.5, "fit_chord, a bent root %s %s" % (cp, root))
    check(twelvekey.fit_chord([0, 4, 7], 0, [0, 2, 4, 5, 7, 9, 11]) == ([0, 4, 7], 0), "fit_chord, a plain scale")
    check(snstate.ascii_name("diatonic (A\u266d \u00bd\u266d)") == "diatonic (Ab<)", "a half-flat in ASCII")
    check(snstate.encode_ext(None, "") == [], "nothing bent, no name: nothing more is sent")
    ext = snstate.encode_ext([0] * 8 + [-500] + [0] * 3, "x")
    check(len(ext) == 26 and ext[16] == (0xBF, 36, 60) and ext[17] == (0xBF, 37, 12), "a key's tuning as two values")
    if a.piece and a.piece.exists():
        nodes = json.loads(a.piece.read_text())["nodes"]
        states = [x["custom"] for x in nodes if x.get("custom", {}).get("scale")]
        py = []
        for c in states:
            pcs = c["scale"]["pitchClasses"]
            mask, off, sid, left = twelvekey.projection(pcs)
            ch = c.get("chord") or {}
            cp, root = twelvekey.fit_chord(ch.get("pitchClasses", []), ch.get("root"), pcs)
            py.append({"mask": mask, "off": off, "sid": sid, "left": left, "chord": cp, "root": root})
            check(not left, "piece: %s leaves out %s" % (pcs, left))
            check(all(twelvekey.key_of(p, off, mask) is not None for p in cp), "piece: a chord pitch with no key %s" % cp)
        if JS.exists():
            prog = ("import {twelveKeyProjection as P, fitToScale as F} from %s; const S=%s; const w=x=>((x%%12)+12)%%12;"
                    "console.log(JSON.stringify(S.map(c=>{const s=c.scale.pitchClasses,p=P(s),ch=c.chord||{};"
                    "const cp=[...new Set((ch.pitchClasses||[]).map(x=>w(F(x,s))))].sort((a,b)=>a-b);"
                    "return {mask:p.keyMask,off:p.keyOffsets,sid:p.standInId,left:p.leftOut,chord:cp,"
                    "root:ch.root==null?null:w(F(ch.root,s))}})))" % (json.dumps(str(JS)), json.dumps(states)))
            r = subprocess.run(["node", "--input-type=module", "-e", prog], capture_output=True, text=True)
            if r.returncode:
                print("the JavaScript did not run:", r.stderr.strip()[:300])
                check(False, "JavaScript comparison")
            else:
                js = json.loads(r.stdout)
                for c, x, y in zip(states, py, js):
                    check(x == y, "piece, Python and JavaScript differ on %s:\n  %s\n  %s" % (c["scale"]["pitchClasses"], x, y))
                print("the JavaScript agrees on %d states" % len(js))
        print("%d states of the piece" % len(states))
    print("%d vectors, %d failures" % (n, fails))
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()

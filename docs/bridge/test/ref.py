#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 fm1-ensemble contributors
"""The Python side of docs/bridge/test/run_node.mjs: cases as JSON on stdin, what tools/snstate.py and
tools/room_bridge.py make of each as JSON on stdout. The JavaScript is held to these answers."""
import json, pathlib, sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[3] / "tools"))
import room_bridge as rb
import snstate

NONE = ({}, {})                              # no tables of Ensemble Jammer's: the page has none


def lists(msgs):
    return [list(m) for m in msgs]


def one(c):
    k = c["k"]
    if k == "encode":
        a = c["args"]
        return lists(snstate.encode(a[0], a[1], a[2], a[3], bpm=a[4], name=a[5], room=a[6], tuning=a[7], scale_name=a[8], voicing=a[9]))
    if k == "beat":
        return lists(snstate.encode_beat(*c["args"]))
    if k == "next":
        return lists(snstate.encode_next(*c["args"]))
    if k == "list":
        return lists(snstate.encode_list(c["names"], c["current"]))
    if k == "ascii":
        return snstate.ascii_name(c["text"])
    if k == "shown":
        return snstate.shown(c["text"], c["chord"])
    if k == "slug":
        return rb.slug(c["text"])
    if k == "scaleid":
        r = snstate.scale_from_id(c["id"])
        return [r[0], r[1]] if r else None
    if k == "own":
        own = rb.OwnBeat(c["num"], c["den"])
        return [own.poll(c["bpm"], t) for t in c["times"]]
    if k == "hereenc":
        return lists(snstate.encode_here(*c["args"]))
    if k == "here":                           # control changes from FM-1s, and looks at who went quiet
        here, out = snstate.Here(), []
        for e in c["events"]:
            out.append(here.gone(e[1]) if e[0] == "gone" else here.feed(e[0], e[1], e[2], e[3]))
        return {"lines": out, "names": here.names(), "flags": [here.seen[n][1] for n in here.names()]}
    if k == "room":
        st = rb.state_of(c["data"], NONE)
        nxt = rb.next_of(c["data"], NONE)
        if st is None:
            return {"st": None, "nxt": list(nxt) if nxt else None}
        msgs = (snstate.encode(st[0], st[1], st[2], st[3], bpm=st[4], name=st[5], room=c["title"], tuning=st[6],
                               scale_name=st[7], voicing=st[9])
                + snstate.encode_next(*(nxt if nxt and nxt != st[:4] else ())))     # (as the bridge's loop sends it)
        return {"st": [st[0], st[1], st[2], st[3], st[4], st[5], list(st[6]) if st[6] else None, st[7],
                       list(st[9]) if st[9] else None],
                "words": st[8], "nxt": list(nxt) if nxt else None, "bytes": lists(msgs)}
    raise ValueError(k)


json.dump([one(c) for c in json.load(sys.stdin)], sys.stdout)

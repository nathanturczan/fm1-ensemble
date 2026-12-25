#!/usr/bin/env python3
"""Follow a Scale Navigator ensemble room and pass its scale, chord, and tempo to FM-1s (docs/PROTOCOL.md).

  tools/room_bridge.py la-laptop-orchestra            every MIDI output whose name contains FM-1
  tools/room_bridge.py ROOM --port NAME --every 0.5

Joins as an anonymous guest, the way strudel-scalenav does, and only reads the room. This first version asks the
room for its state every --every seconds (strudel-scalenav listens instead); a browser bridge is issue #1.
Pitches between the keys are left out of what is sent (issue #2). Needs mido with python-rtmidi.
"""
import argparse, json, pathlib, sys, time, urllib.error, urllib.request

import snstate

# Scale Navigator's public web client configuration (the same one strudel-scalenav ships).
API_KEY = "AIzaSyBiTTX24mBjypGdel2ARBx0UUvFQEaRDf4"
PROJECT = "scale-navigator-ensemble"
GUEST = pathlib.Path.home() / ".config" / "fm1-ensemble" / "guest.json"


def post(url, body):
    req = urllib.request.Request(url, json.dumps(body).encode(), {"Content-Type": "application/json"})
    return json.load(urllib.request.urlopen(req, timeout=10))


def guest_token():
    """An ID token for an anonymous guest, kept between runs so each run is the same guest."""
    saved = json.loads(GUEST.read_text()) if GUEST.exists() else {}
    if saved.get("expires", 0) > time.time() + 60:
        return saved["id"]
    if saved.get("refresh"):
        r = post("https://securetoken.googleapis.com/v1/token?key=" + API_KEY,
                 {"grant_type": "refresh_token", "refresh_token": saved["refresh"]})
        saved = {"id": r["id_token"], "refresh": r["refresh_token"], "expires": time.time() + int(r["expires_in"])}
    else:
        r = post("https://identitytoolkit.googleapis.com/v1/accounts:signUp?key=" + API_KEY,
                 {"returnSecureToken": True})
        saved = {"id": r["idToken"], "refresh": r["refreshToken"], "expires": time.time() + int(r["expiresIn"])}
    GUEST.parent.mkdir(parents=True, exist_ok=True)
    GUEST.write_text(json.dumps(saved))
    GUEST.chmod(0o600)
    return saved["id"]


def plain(v):
    """A Firestore REST value as a Python one."""
    if "mapValue" in v:
        return {k: plain(x) for k, x in v["mapValue"].get("fields", {}).items()}
    if "arrayValue" in v:
        return [plain(x) for x in v["arrayValue"].get("values", [])]
    if "integerValue" in v:
        return int(v["integerValue"])
    if "nullValue" in v:
        return None
    return next(iter(v.values()))


def room(room_id):
    url = "https://firestore.googleapis.com/v1/projects/%s/databases/(default)/documents/rooms/%s" % (PROJECT, room_id)
    req = urllib.request.Request(url, headers={"Authorization": "Bearer " + guest_token()})
    doc = json.load(urllib.request.urlopen(req, timeout=10))
    return {k: plain(v) for k, v in doc.get("fields", {}).items()}


def on_grid(pcs):
    return [round(p) for p in pcs if isinstance(p, (int, float)) and abs(p - round(p)) < 0.01]


def state_of(data, tables):
    """(scale mask, scale root, chord mask, chord root, bpm, chord name, words) from a room document, or None."""
    scales, chords = tables
    sid, cid = data.get("scaleData"), data.get("chordData")
    si, ci = data.get("scaleInfo") or {}, data.get("chordInfo") or {}
    if sid in scales:
        pcs, root = scales[sid]["pitch_classes"], scales[sid]["root"]
    elif si.get("pitchClasses"):
        pcs, root = on_grid(si["pitchClasses"]), round(si.get("root") or 0)
    else:
        return None
    cm = cr = 0
    name = ""
    if cid in chords:
        cm, cr = snstate.mask_of(chords[cid]["original_voicing"]), chords[cid]["root"]
        name = snstate.chord_name(cid)
    elif ci.get("pitchClasses") or ci.get("voicing"):
        cp = on_grid(ci.get("pitchClasses") or ci["voicing"])
        cm = snstate.mask_of(cp)
        named = isinstance(ci.get("root"), (int, float))
        cr = round(ci["root"]) if named else (cp[0] if cp else 0)
        if isinstance(ci.get("name"), str):   # a host sends a custom chord's name without its root
            name = snstate.ascii_name(((snstate.PC_NAMES[cr % 12] + " ") if named else "") + ci["name"])
    bpm = data.get("bpm") if isinstance(data.get("bpm"), (int, float)) else None
    return snstate.mask_of(pcs), root % 12, cm, cr % 12, bpm, name, "%s | %s (%s) | %s bpm" % (sid, cid, name, bpm)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("room")
    ap.add_argument("--port", default="FM-1")
    ap.add_argument("--every", type=float, default=1.0, help="seconds between looks at the room (default 1)")
    ap.add_argument("--data", type=pathlib.Path, default=snstate.DATA)
    ap.add_argument("--once", action="store_true", help="send the room's state once and stop")
    a = ap.parse_args()
    import mido
    tables = (json.loads((a.data / "pressing_scale_dict.json").read_text()),
              json.loads((a.data / "chords_no_supersets.json").read_text()))
    last = None
    while True:
        try:
            st = state_of(room(a.room), tables)
        except urllib.error.HTTPError as e:
            print("room %r: HTTP %s" % (a.room, e.code), file=sys.stderr)
            st = None
        except (urllib.error.URLError, TimeoutError) as e:
            print("no connection (%s); the FM-1s keep the last harmony" % e, file=sys.stderr)
            st = None
        if st and st[:6] != last:
            names = sorted({n for n in mido.get_output_names() if a.port.lower() in n.lower()})
            for n in names:
                with mido.open_output(n) as out:
                    for m in snstate.encode(st[0], st[1], st[2], st[3], bpm=st[4], name=st[5]):
                        out.send(mido.Message.from_bytes(list(m)))
            print(time.strftime("%H:%M:%S"), st[6], "->", ", ".join(names) or "no FM-1 found")
            if names:
                last = st[:6]
        if a.once:
            return
        time.sleep(a.every)


if __name__ == "__main__":
    main()

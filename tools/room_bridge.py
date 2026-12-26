#!/usr/bin/env python3
"""Follow a Scale Navigator ensemble room and pass its scale, chord, and tempo to FM-1s (docs/PROTOCOL.md).

  tools/room_bridge.py "LA Laptop Orchestra"          any ensemble, by its name in the Dashboard or by its id
  tools/room_bridge.py la-laptop-orchestra            to every MIDI output whose name contains FM-1
  tools/room_bridge.py ROOM --port NAME --every 0.5

Joins as an anonymous guest, the way strudel-scalenav does, and only reads the room. This first version asks the
room for its state every --every seconds (strudel-scalenav listens instead); a browser bridge is issue #1.
Pitches between the keys are left out of what is sent (issue #2). Needs mido with python-rtmidi.
"""
import argparse, json, pathlib, re, sys, time, urllib.error, urllib.parse, urllib.request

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
    url = "https://firestore.googleapis.com/v1/projects/%s/databases/(default)/documents/rooms/%s" % (PROJECT, urllib.parse.quote(room_id, safe=""))
    req = urllib.request.Request(url, headers={"Authorization": "Bearer " + guest_token()})
    doc = json.load(urllib.request.urlopen(req, timeout=10))
    return {k: plain(v) for k, v in doc.get("fields", {}).items()}


def on_grid(pcs):
    return [round(p) for p in pcs if isinstance(p, (int, float)) and abs(p - round(p)) < 0.01]


def slug(name):
    """ "LA Laptop Orchestra" -> "la-laptop-orchestra": the room id the Dashboard gives an ensemble's name."""
    return re.sub(r"[^a-z0-9]+", "-", name.lower()).strip("-") or name


def state_of(data, tables):
    """(scale mask, scale root, chord mask, chord root, bpm, chord name, words) from a room document, or None.
    The room's own scaleInfo and chordInfo are enough; Ensemble Jammer's tables, if there, fill in an older room
    that carries ids only."""
    scales, chords = tables
    sid, cid = data.get("scaleData"), data.get("chordData")
    si, ci = data.get("scaleInfo") or {}, data.get("chordInfo") or {}
    known = snstate.scale_from_id(sid) if isinstance(sid, str) else None
    if si.get("pitchClasses"):
        pcs, root = on_grid(si["pitchClasses"]), round(si.get("root") or 0)
    elif known:
        pcs, root = known
    elif sid in scales:
        pcs, root = scales[sid]["pitch_classes"], scales[sid]["root"]
    else:
        return None
    cm = cr = 0
    name = ""
    if ci.get("pitchClasses") or ci.get("voicing"):
        cp = on_grid(ci.get("pitchClasses") or ci["voicing"])
        cm = snstate.mask_of(cp)
        named = isinstance(ci.get("root"), (int, float))
        cr = round(ci["root"]) if named else (cp[0] if cp else 0)
        n = ci.get("name")
        if isinstance(n, str) and n.startswith("_"):   # "_m7-42": the type and a voicing's number, no root
            n = (snstate.PC_NAMES[cr % 12] + " " if named else "") + re.sub(r"-\d+$", "", n[1:])
        name = snstate.ascii_name(n) if isinstance(n, str) else ""
    elif cid in chords:
        cm, cr = snstate.mask_of(chords[cid]["original_voicing"]), chords[cid]["root"]
        name = snstate.chord_name(cid)
    bpm = data.get("bpm") if isinstance(data.get("bpm"), (int, float)) else None
    return snstate.mask_of(pcs), root % 12, cm, cr % 12, bpm, name, "%s | %s | %s bpm" % (sid, name or cid, bpm)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("room", help="the ensemble's name or its id: \"LA Laptop Orchestra\" or la-laptop-orchestra")
    ap.add_argument("--port", default="FM-1")
    ap.add_argument("--every", type=float, default=1.0, help="seconds between looks at the room (default 1)")
    ap.add_argument("--repeat", type=float, default=5.0,
                    help="seconds between repeats of an unchanged state, so an FM-1 plugged in later catches up and "
                         "every FM-1 knows the host is there (default 5)")
    ap.add_argument("--data", type=pathlib.Path, default=snstate.DATA)
    ap.add_argument("--once", action="store_true", help="send the room's state once and stop")
    a = ap.parse_args()
    import mido
    tables = ({}, {})
    if (a.data / "chords_no_supersets.json").exists():
        tables = (json.loads((a.data / "pressing_scale_dict.json").read_text()),
                  json.loads((a.data / "chords_no_supersets.json").read_text()))
    rid, last, sent_at, told = a.room, None, 0.0, None
    try:
        room(rid)
    except urllib.error.HTTPError as e:      # not an id as given: the id made from the name
        if e.code == 404:
            rid = slug(a.room)
    except (urllib.error.URLError, TimeoutError):
        pass
    while True:
        st = title = None
        try:
            data = room(rid)
            st = state_of(data, tables)
            title = data.get("roomName") if isinstance(data.get("roomName"), str) else rid
            if st is None and told != "empty":
                told = "empty"
                print("%r has no scale yet: waiting for its host" % title, file=sys.stderr)
        except urllib.error.HTTPError as e:
            if e.code == 404:
                sys.exit("no ensemble with the id %r. Use the name it has in the Dashboard, or the last part of its "
                         "link." % rid)
            print("room %r: HTTP %s" % (rid, e.code), file=sys.stderr)
        except (urllib.error.URLError, TimeoutError) as e:
            print("no connection (%s); the FM-1s keep the last harmony" % e, file=sys.stderr)
        now = time.time()
        if st and (st[:6] != last or now - sent_at >= a.repeat):
            names = sorted({n for n in mido.get_output_names() if a.port.lower() in n.lower()})
            for n in names:
                with mido.open_output(n) as out:
                    for m in snstate.encode(st[0], st[1], st[2], st[3], bpm=st[4], name=st[5], room=title):
                        out.send(mido.Message.from_bytes(list(m)))
            if st[:6] != last or told != tuple(names):
                print(time.strftime("%H:%M:%S"), title, "|", st[6], "->", ", ".join(names) or "no FM-1 found")
                told = tuple(names)
            last, sent_at = st[:6], now
        if a.once:
            return
        time.sleep(a.every)


if __name__ == "__main__":
    main()

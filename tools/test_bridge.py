#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 fm1-ensemble contributors
"""Checks of the bridge's beat and of what comes next (docs/PROTOCOL.md "The beat", "What comes next"): the
messages' bytes, the place worked out from a DAW's MIDI clock, the bar the bridge counts itself, and the next
harmony read from a room's fields. No MIDI port and no network: the sources are made up here."""
import pathlib, sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import types

import room_bridge as rb
import snstate

fails = 0


def msg(kind, pos=0):                    # a MIDI message as mido gives one (its type, a song position's place)
    return types.SimpleNamespace(type=kind, pos=pos)


def check(ok, what):
    global fails
    if not ok:
        fails += 1
        print("FAIL", what)


def ways():
    """who leads, and which FM-1 Bluetooth looks for (--auto)"""
    a, b, c = (1,), (2,), (3,)
    w = rb.Lead()
    w.heard(a, 0)
    w.plugin(b, 1)
    check(w.heard(a, 2) and w.heard(b, 3), "the plugin leads while the room says after it")
    w.plugin(c, 4)
    w.plugin(a, 4.5)
    check(w.heard(c, 6) and w.heard(a, 7), "also when the room is a step behind")
    check(not w.heard(b, 40), "a harmony the plugin has not said: the room leads")
    w.plugin(c, 41)
    check(not w.heard(b, 42) and w.heard(c, 43), "until the room says after the plugin again")
    k = rb.Known.__new__(rb.Known)
    k.ids, k.cabled = {"A42D", "0001"}, set()
    k.on_cable(x for x in ["A42D"])
    check(not k.wants("FM-1 A42D") and k.wants("FM-1 0001") and not k.wants("FM-1 BEEF") and not k.wants(None),
          "Bluetooth looks for ours that are off the cable, and for nobody else's")
    k.on_cable([])
    check(k.wants("FM-1 A42D"), "and at once for one taken off it")


def main():
    ways()
    # the bytes (the firmware's own check, app/tests/beat.txt, sends these same ones)
    check(snstate.encode_beat(4, 4, 2, 0) == [(0xBF, 46, 4), (0xBF, 47, 4), (0xBF, 48, 2), (0xBF, 49, 0), (0xBF, 50, 0),
                                               (0xBF, 51, 0x28)], "a beat's bytes")
    check(snstate.encode_beat(4, 4, 1, 2.5)[3:5] == [(0xBF, 49, 2), (0xBF, 50, 64)], "half way through the third beat")
    check(snstate.encode_beat(4, 4, 1, 3.999)[3:5] == [(0xBF, 49, 0), (0xBF, 50, 0)], "a place rounded up to the bar line")
    check(snstate.encode_beat(0, 0, 2, 7.25)[:5] == [(0xBF, 46, 0), (0xBF, 47, 0), (0xBF, 48, 2), (0xBF, 49, 0),
                                                      (0xBF, 50, 32)], "no bar known: the place in the beat alone")
    check(snstate.encode_next() == [(0xBF, 52 + i, 0) for i in range(6)] + [(0xBF, 58, 0x15)], "nothing next")
    g7 = snstate.mask_of([2, 5, 7, 11])
    check(snstate.encode_next(0xAB5, 0, g7, 7)[-1] == (0xBF, 58, 0x15 ^ 0x35 ^ 0x15 ^ (g7 & 0x7F) ^ (g7 >> 7) ^ 7),
          "a next's check")

    # a DAW's MIDI clock, 4/4 at 120 (a clock every 1/48 s)
    said = []
    c = rb.Clock(4, 4, lambda n, d, play, beat: said.append((n, d, play, beat)))
    c.heard(msg("clock"), 0.0)
    check(said == [], "clocks before a start say nothing")
    c.heard(msg("start"), 0.0)
    for i in range(120):
        c.heard(msg("clock"), i / 48.0)
    check([s[3] for s in said] == [0, 1, 2, 3, 0], "a beat said on each beat of the bar: %r" % said)
    check(all(s[:3] == (4, 4, snstate.PLAY_PLAYING) for s in said), "playing, 4/4")
    check(c.bpm is not None and abs(c.bpm - 120.0) < 0.01, "the tempo from the clocks: %r" % c.bpm)
    c.heard(msg("stop"), 2.5)
    check(said[-1] == (4, 4, snstate.PLAY_STOPPED, 1.0), "a stop said with the place: %r" % (said[-1],))
    c.heard(msg("clock"), 2.6)
    check(len(said) == 6, "clocks while stopped say nothing")
    # taken up from the song position: bar 2, beat 3 (24 sixteenths in)
    del said[:]
    c.heard(msg("songpos", 24), 3.0)
    c.heard(msg("continue"), 3.0)
    c.heard(msg("clock"), 3.0)
    check(said == [(4, 4, snstate.PLAY_PLAYING, 2)], "continue from a song position: %r" % said)
    # 6/8: six beats of twelve clocks
    del said[:]
    c = rb.Clock(6, 8, lambda n, d, play, beat: said.append(beat))
    c.heard(msg("start"), 0.0)
    for i in range(73):
        c.heard(msg("clock"), i / 48.0)
    check(said == [0, 1, 2, 3, 4, 5, 0], "6/8: %r" % said)
    # 7/8: seven beats of twelve clocks, and the bar line after them
    del said[:]
    c = rb.Clock(7, 8, lambda n, d, play, beat: said.append(beat))
    c.heard(msg("start"), 0.0)
    for i in range(97):
        c.heard(msg("clock"), i / 48.0)
    check(said == [0, 1, 2, 3, 4, 5, 6, 0, 1], "7/8: %r" % said)
    check(snstate.encode_beat(7, 8, snstate.PLAY_PLAYING, 6)[:2] == [(0xBF, 46, 7), (0xBF, 47, 8)], "7/8 said")

    # the bar counted by the bridge: 4/4 at 120, looked at every 30 ms
    own, got = rb.OwnBeat(4, 4), []
    for i in range(0, 4200, 30):
        p = own.poll(120.0, i / 1000.0)
        if p is not None:
            got.append(p)
    check([int(p) for p in got] == [0, 1, 2, 3, 0, 1, 2, 3, 0], "the bridge's own bar: %r" % got)
    check(all(p - int(p) < 0.07 for p in got), "each said within 30 ms of its beat, with how far past it")

    # what comes next, from a room's fields
    room = {"scaleData": "c_diatonic", "chordData": None,
            "scaleInfo": {"pitchClasses": [0, 2, 4, 5, 7, 9, 11], "root": 0, "name": "c_diatonic"}}
    check(rb.next_of(room, ({}, {})) is None, "nothing next")
    hover = dict(room, hoverChord="g_7-0", hoverChordInfo={"pitchClasses": [7, 11, 2, 5], "root": 7, "name": "_7-0"})
    check(rb.next_of(hover, ({}, {})) == (0xAB5, 0, g7, 7), "a hovered chord, in the scale there is: %r" % (rb.next_of(hover, ({}, {})),))
    hover = dict(room, hoverScale="g_diatonic",
                 hoverScaleInfo={"pitchClasses": [0, 2, 4, 6, 7, 9, 11], "root": 7, "name": "g_diatonic"})
    check(rb.next_of(hover, ({}, {})) == (snstate.mask_of([0, 2, 4, 6, 7, 9, 11]), 7, 0, 0), "a hovered scale")
    planned = dict(room, nextScaleData="f_diatonic")
    check(rb.next_of(planned, ({}, {})) == (snstate.mask_of([0, 2, 4, 5, 7, 9, 10]), 5, 0, 0),
          "a prewritten piece's next scale, from its id")
    both = dict(hover, nextScaleData="f_diatonic")
    check(rb.next_of(both, ({}, {}))[1] == 7, "the hover comes before the planned next")
    # the system's list of MIDI ports changing while it is read (rtmidi raises): the ports kept, then a new reading
    class InvalidPortError(ValueError):
        pass

    def broken():
        raise InvalidPortError("MidiInCore::getPortName: the 'portNumber' argument (7) is invalid.")

    check(rb.port_names(broken, {"FM-1 a": 1, "FM-1 b": 2}, "fm-1") == ["FM-1 a", "FM-1 b"], "a failed reading keeps the ports")
    check(rb.port_names(broken, [], "fm-1") == [], "a failed reading with none kept: none")
    check(rb.port_names(lambda: ["IAC Bus 1", "FM-1 b", "FM-1 a", "FM-1 a"], ["old"], "fm-1") == ["FM-1 a", "FM-1 b"],
          "a good reading: the ports named like it, once each")

    def half():                              # the list fails part way through
        yield "FM-1 a"
        raise InvalidPortError("gone")

    check(rb.port_names(half, ["FM-1 kept"], "FM-1") == ["FM-1 kept"], "a reading that fails part way keeps the ports")
    # the chord's voicing (docs/PROTOCOL.md "The chord's voicing"): its bytes, and what a room's chord gives
    check(snstate.encode_voicing((54, 65, 70)) == [(0xBF, 59, 54), (0xBF, 59, 65), (0xBF, 59, 70),
                                                    (0xBF, 60, 0x33 ^ 3 ^ 54 ^ 65 ^ 70)], "a voicing's bytes")
    check(snstate.encode_voicing(None) == [], "no voicing: nothing sent")
    m9 = snstate.mask_of([1, 5, 6, 8, 10])
    check(snstate.voicing_of([80, 54, 65, 70, 73], m9) == (54, 65, 70, 73, 80), "lowest first")
    check(snstate.voicing_of([54, 66.5], m9) is None, "a bent note: not sent")
    check(snstate.voicing_of([54, 60], m9) is None, "a note outside the chord: not sent")
    check(snstate.voicing_of(list(range(54, 65)), 0xFFF) is None, "more than ten notes: not sent")
    doc = {"scaleInfo": {"pitchClasses": [1, 3, 5, 6, 8, 10, 0], "root": 1},
           "chordInfo": {"name": "M9", "root": 6, "pitchClasses": [1, 5, 6, 8, 10], "voicing": [54, 65, 70, 73, 80]}}
    st = rb.state_of(doc, ({}, {}))
    check(st is not None and st[9] == (54, 65, 70, 73, 80), "a room's chord with its voicing: %r" % (st and st[9],))
    check("voicing 54 65 70 73 80" in st[8], "the voicing is said")
    enc = snstate.encode(st[0], st[1], st[2], st[3], voicing=st[9])
    check([m[1] for m in enc][:6] == [59] * 5 + [60] and enc[-1][1] == 110, "the voicing goes before the commit")
    plain = snstate.encode(st[0], st[1], st[2], st[3])
    check(enc[-1] == plain[-1], "the state's own check is the same with a voicing or without")
    del doc["chordInfo"]["voicing"]
    check(rb.state_of(doc, ({}, {}))[9] is None, "no voicing in the room: none")
    # who is there (docs/PROTOCOL.md "Who is there"): what an FM-1 sends back, and what the bridge says of it
    check(snstate.encode_here(0x3B9C) == [(0xBF, 61, 0), (0xBF, 62, 0x77), (0xBF, 63, 0x1C), (0xBF, 64, 0),
                                          (0xBF, 65, 0x26)], "a presence's bytes (the firmware's own: app/tests/here.txt)")
    h = snstate.Here()
    said = [l for _, c, v in snstate.encode_here(0x3B9C) for l in h.feed("ENSEMBLE FM-1", c, v, 0.0)]
    check(said == ["FM1-3B9C is there (ENSEMBLE FM-1)"], "an FM-1 seen: %r" % said)
    said = [l for _, c, v in snstate.encode_here(0x3B9C) for l in h.feed("ENSEMBLE FM-1", c, v, 5.0)]
    check(said == [], "the same again says nothing")
    said = [l for _, c, v in snstate.encode_here(0x3B9C, snstate.HERE_PLAY) for l in h.feed("ENSEMBLE FM-1", c, v, 10.0)]
    check(said == ["FM1-3B9C: PLAY running"], "what it does changed: %r" % said)
    said = [l for _, c, v in snstate.encode_here(0xFFFF, snstate.HERE_ARP) for l in h.feed("Bluetooth", c, v, 11.0)]
    check(said == ["FM1-FFFF is there (Bluetooth): arp on"] and h.names() == ["FM1-3B9C", "FM1-FFFF"], "a second: %r" % said)
    bad = snstate.encode_here(0x1234)
    said = [l for _, c, v in bad[:4] + [(0xBF, 65, bad[4][2] ^ 1)] for l in h.feed("x", c, v, 12.0)]
    check(said == [] and len(h.names()) == 2, "a wrong check is not taken")
    said = [l for _, c, v in bad[1:] for l in h.feed("x", c, v, 12.0)]
    check(said == [], "a message with a value missing is not taken")
    check(h.gone(29.0) == [] and h.gone(30.5) == ["FM1-3B9C went quiet"] and h.names() == ["FM1-FFFF"], "not heard for 20 s: gone")
    said = [l for _, c, v in snstate.encode_here(None) for l in h.feed("x", c, v, 31.0)]
    check(said == ["an FM-1 with no ID is there (x)"], "one with no ID: %r" % said)
    # the review of 240fabe. Finding 5: the FM-1's "I am here" over Bluetooth, sent with running status
    here = snstate.encode_here(0x3B9C)
    pkt = bytes([0x80, 0x81, here[0][0], here[0][1], here[0][2]] + [b for m in here[1:] for b in m[1:]])
    check(rb.ble_messages(pkt) == [tuple(m) for m in here], "running status: %r" % (rb.ble_messages(pkt),))
    pkt = bytes([0x80, 0x81, here[0][0], here[0][1], here[0][2]] + [b for m in here[1:] for b in (0x82,) + tuple(m[1:])])
    check(rb.ble_messages(pkt) == [tuple(m) for m in here], "running status with timestamps between")
    pkt = bytes([0x80] + [b for m in here for b in (0x85,) + tuple(m)])
    check(rb.ble_messages(pkt) == [tuple(m) for m in here], "a status on every message, as before")
    pkt = bytes([0x80, 0x81, 0xBF, 61, 1, 0x81, 0xF8, 62, 2, 0x82, 0xC0, 5, 0x83, 0xBF, 63, 3, 64])
    check(rb.ble_messages(pkt) == [(0xBF, 61, 1), (0xBF, 62, 2), (0xBF, 63, 3)],
          "a clock tick between, a program change, a message cut short: %r" % (rb.ble_messages(pkt),))
    check(rb.ble_messages(b"") == [] and rb.ble_messages(bytes([0x80, 5, 6])) == [], "no status yet: nothing")
    # finding 6: a room document that cannot be read ends nothing
    good = {"scaleData": "c_diatonic", "bpm": 96, "roomName": "R"}
    d = rb.doc_of(good, ({}, {}), "id")
    check(d and d[0][:2] == (0xAB5, 0) and d[2] == "R" and d[3] == 96, "a room as it should be: %r" % (d,))
    for bad in ({"scaleInfo": "oops"}, {"scaleData": "c_diatonic", "chordInfo": {"pitchClasses": 5}},
                {"scaleData": {"id": "c_diatonic"}}, {"scaleData": "c_diatonic", "hoverScale": {"id": 1}},
                {"scaleData": "c_diatonic", "chordInfo": "G7"}, {"scaleData": ["c_diatonic"]}, "oops", None, [1]):
        try:
            d = rb.doc_of(bad, ({}, {}), "id")
            check(d is None or d[0] is None or d[0][0] == 0xAB5, "a malformed room %r: %r" % (bad, d))
        except Exception as e:
            check(False, "a malformed room %r raised %r" % (bad, e))
    for bad in ({"scaleData": "c_diatonic", "bpm": 1e308}, {"scaleData": "octatonic_\u00b2"},
                {"scaleData": "c_diatonic", "bpm": float("nan")}, {"scaleData": "c_diatonic", "bpm": float("inf")}):
        try:
            d = rb.doc_of(bad, ({}, {}), "id")
            if d and d[0]:
                snstate.encode(d[0][0], d[0][1], d[0][2], d[0][3], bpm=d[0][4], name=d[0][5], room=d[2])
            check(True, "")
        except Exception as e:
            check(False, "a room with %r raised %r" % (bad, e))
    check(snstate.scale_from_id("octatonic_\u00b2") is None and snstate.scale_from_id(5) is None, "an id that is none")
    # finding 12a: a tempo of 0 or below is "the tempo stays", not the slowest there is

    def bpm10(b):
        m = {c: v for _, c, v in snstate.encode(0xAB5, 0, bpm=b)}
        return m[snstate.CC_FIRST + 6] << 7 | m[snstate.CC_FIRST + 7]
    check([bpm10(b) for b in (None, 0, -1, -120.5, float("nan"))] == [0] * 5, "no tempo, 0 or below: unchanged")
    check([bpm10(b) for b in (0.001, 0.14, 96, 1e308, float("inf"))] == [1, 1, 960, 16383, 16383],
          "tiny, usual and huge: %r" % ([bpm10(b) for b in (0.001, 0.14, 96, 1e308, float("inf"))],))
    # finding 12c: whatever goes wrong in what an FM-1 asked for is said, and the bridge goes on
    import contextlib, io
    with contextlib.redirect_stderr(io.StringIO()) as err:
        check(rb.tried(lambda: [][1], "x") == 0 and rb.tried(lambda: None, "x") == 1 and "x: " in err.getvalue(),
              "an error of any kind is caught and said")
    print("bridge: the beat, what comes next, the voicing, who is there, and the ports, %d failures" % fails)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

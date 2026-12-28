#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 fm1-ensemble contributors
"""Send a harmonic state (scale, chord, tempo) to FM-1s running the ensemble firmware (docs/PROTOCOL.md).

  tools/snstate.py sim  c_diatonic [CHORD_ID] [--bpm 96]     the simulator's script lines ("midi BF ..")
  tools/snstate.py send c_diatonic [CHORD_ID] [--bpm 96]     to every MIDI output whose name contains --port
  tools/snstate.py ports                                     the MIDI outputs this computer sees

Scale and chord ids are Ensemble Jammer's (pressing_scale_dict.json, chords_no_supersets.json; --data DIR).
A chord may also be given as pitch classes with its root first: "2,5,9,0".
"""
import argparse, json, pathlib, sys

DATA = pathlib.Path(__file__).resolve().parents[2] / "Ensemble-Jammer" / "src" / "data"
STATUS, CC_FIRST, CC_COMMIT, CC_NAME, CC_ROOM = 0xBF, 102, 110, 111, 112
CC_PICK, CC_LIST, CC_LIST_CH, CC_LIST_NAME, CC_LIST_END = 113, 114, 115, 116, 117
CC_TUNE, CC_SCALE_NAME, CC_EXT_CHECK = 20, 44, 45     # keys bent: 20..43 (two a key), the scale's name, their check
CC_BEAT, CC_BEAT_END, BEAT_SALT = 46, 51, 0x2A       # the host's beat: 46..50, its commit
CC_NEXT, CC_NEXT_END, NEXT_SALT = 52, 58, 0x15       # what comes next: 52..57, its commit
CC_VOICE, CC_VOICE_END, VOICE_SALT, VOICE_MAX = 59, 60, 0x33, 10   # the chord's voicing: its notes, their check
CC_HERE, CC_HERE_END, HERE_SALT = 61, 65, 0x4D       # from the FM-1: it is there (61..64), its commit
HERE_PLAY, HERE_ARP, HERE_NO_ID = 1, 2, 0x40
PLAY_STOPPED, PLAY_PLAYING, PLAY_UNKNOWN = 0, 1, 2
TUNE_ZERO, TUNE_MAX = 8192, 8191                      # a key's tuning in tenths of a cent, as 8192 + tenths
HALF_FLAT, HALF_SHARP = "<", ">"                      # how a name writes the quarter-tone signs in ASCII
NAME_MAX, LIST_MAX = 20, 12
ROOTS = {"a": "A", "b": "B", "c": "C", "d": "D", "e": "E", "f": "F", "g": "G",
         "as": "Bb", "bs": "C", "cs": "Db", "ds": "Eb", "es": "F", "fs": "F#", "gs": "Ab"}
PC_NAMES = ["C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"]


def ascii_name(text):
    """A name in the characters the FM-1 draws: b and # for the accidentals."""
    for was, now in ((" \u00bd\u266d", HALF_FLAT), ("\u00bd\u266d", HALF_FLAT), (" \u00bd\u266f", HALF_SHARP),
                     ("\u00bd\u266f", HALF_SHARP), ("\ue280", HALF_FLAT), ("\ue282", HALF_SHARP),
                     ("\ue281", "b" + HALF_FLAT), ("\ue283", "#" + HALF_SHARP), ("\U0001d133", HALF_FLAT),
                     ("\U0001d132", HALF_SHARP)):   # a quarter tone: "G\u00bd\u266d", the SMuFL signs, the Unicode ones
        text = text.replace(was, now)
    text = text.replace("\u266d", "b").replace("\u266f", "#")
    return "".join(c for c in text if 32 <= ord(c) < 127)[:NAME_MAX]


def shown(text, chord=True):
    """A name as a person reads it: the b and # that stand for a flat and a sharp written as the signs. The rule is
    the firmware's (app/names.h): in a chord's name every # is a sharp, and a b is a flat after a note letter that
    starts a word or before a degree ("Bb m7b5", "bVII"); in other text (chord=False) only a word that is nothing
    but a note's name ("Bb", "F#"). What goes over the wire stays ASCII (docs/PROTOCOL.md)."""
    def start(i):
        return i == 0 or text[i - 1] in " /([,-|"

    def note(i):
        return start(i) and (text[i] in "ABCDEFG" or (chord and text[i] in "abcdefg"))

    def at(i):
        return text[i] if i < len(text) else ""

    out = []
    for i, c in enumerate(text):
        sign = {"b": "\u266d", "#": "\u266f"}.get(c)
        if not sign:
            out.append(c)
            continue
        j = i
        while j > 0 and text[j - 1] == c and not start(j - 1):
            j -= 1
        after = j > 0 and note(j - 1) and i - j < 2
        k = i + 1
        if not chord:
            while at(k) == c:
                k += 1
            ok = after and k - j <= 2 and (at(k) == "" or at(k) in " ,.:;)]!?/-")
        elif c == "#" or after:
            ok = True
        else:
            if at(k) == "b" and not start(i):
                k += 1
            n = at(k)
            ok = n != "" and (n in "123456789" or n in "IV")
            if not ok and n != "" and n in "iv" and start(i):
                while at(k) != "" and at(k) in "iv":
                    k += 1
                ok = at(k) == "" or at(k) in " /)123456789"
        out.append(sign if ok else c)
    return "".join(out)


def chord_name(chord_id):
    """ "gs_m7-42" -> "Ab m7": the root spelled as Scale Navigator spells it, the voicing's number dropped."""
    head = chord_id.rsplit("-", 1)[0] if "-" in chord_id else chord_id
    root, _, suffix = head.partition("_")
    return ascii_name((ROOTS.get(root, root.upper()) + " " + suffix).strip())


CLASS_PCS = {"diatonic": [0, 2, 4, 5, 7, 9, 11], "acoustic": [0, 2, 4, 6, 7, 9, 10],
             "harmonic_minor": [0, 2, 3, 5, 7, 8, 11], "harmonic_major": [0, 2, 4, 5, 7, 8, 11]}
LIMITED = {"octatonic": ([0, 1, 3, 4, 6, 7, 9, 10], 3), "hexatonic": ([0, 1, 4, 5, 8, 9], 4), "whole_tone": ([0, 2, 4, 6, 8, 10], 2)}
ROOT_PC = {"c": 0, "cs": 1, "df": 1, "d": 2, "ds": 3, "ef": 3, "e": 4, "f": 5, "fs": 6, "gf": 6, "g": 7, "gs": 8,
           "af": 8, "a": 9, "as": 10, "bf": 10, "b": 11}


def scale_from_id(scale_id):
    """(pitch classes, root) of one of the 57 scales from its id alone ("ef_acoustic", "octatonic_2"), or None."""
    if not isinstance(scale_id, str):
        return None
    head, _, tail = scale_id.partition("_")
    if head in ROOT_PC and tail in CLASS_PCS:
        return sorted((p + ROOT_PC[head]) % 12 for p in CLASS_PCS[tail]), ROOT_PC[head]
    name, _, num = (scale_id or "").rpartition("_")
    if name in LIMITED and num.isascii() and num.isdigit() and 1 <= int(num) <= LIMITED[name][1]:
        t = int(num) - 1
        return sorted((p + t) % 12 for p in LIMITED[name][0]), t
    return None


def mask_of(pcs):
    m = 0
    for p in pcs:
        m |= 1 << (int(p) % 12)
    return m


def tenths(semitones):
    """A key's bend in tenths of a cent, from semitones (-0.5 is a quarter tone flat: -500)."""
    return max(-TUNE_MAX, min(TUNE_MAX, int(round(semitones * 1000))))


def encode_ext(tuning=None, scale_name=""):
    """The control changes that go before a state's own when a key is bent or the scale has a name of its own: two
    for each key's tuning (all twelve, or none), the name's characters, and the XOR of every one of those values.
    Firmware that does not know them ignores them and takes the state on its twelve keys."""
    out = []
    if tuning and any(tuning):
        for k in range(12):
            v = TUNE_ZERO + tuning[k]
            out += [(STATUS, CC_TUNE + 2 * k, v >> 7), (STATUS, CC_TUNE + 2 * k + 1, v & 0x7F)]
    out += [(STATUS, CC_SCALE_NAME, ord(c)) for c in ascii_name(scale_name or "")]
    if not out:
        return []
    check = 0
    for _, _, v in out:
        check ^= v
    return out + [(STATUS, CC_EXT_CHECK, check & 0x7F)]


def voicing_of(notes, chord_mask):
    """A chord's voicing as it can be sent, lowest first, or None: one to VOICE_MAX whole MIDI notes, every one a
    key of the chord (so a voicing with a bent note, or of another chord, is not sent)."""
    if not notes or isinstance(notes, (str, bytes)):
        return None
    try:
        v = sorted(notes)
    except TypeError:
        return None
    if not 1 <= len(v) <= VOICE_MAX:
        return None
    for n in v:
        if isinstance(n, bool) or not isinstance(n, (int, float)) or n != int(n) or not 0 <= n <= 127:
            return None
        if not chord_mask >> (int(n) % 12) & 1:
            return None
    return tuple(int(n) for n in v)


def encode_voicing(voicing=None):
    """The control changes that carry the chord's voicing, to go before the state's commit: a note each, then the
    XOR of the notes, of how many there are, and of VOICE_SALT. Firmware that does not know them ignores them."""
    if not voicing:
        return []
    check = VOICE_SALT ^ len(voicing)
    for n in voicing:
        check ^= n
    return [(STATUS, CC_VOICE, n) for n in voicing] + [(STATUS, CC_VOICE_END, check & 0x7F)]


def encode(scale_mask, scale_root, chord_mask=0, chord_root=0, bpm=None, name="", room="", tuning=None,
           scale_name="", voicing=None):
    """The control changes of one state, as (status, cc, value): the bent keys and the scale's name if there are
    any, the chord's voicing if there is one, the eight values, the chord's name, the commit."""
    # (no tempo, or one of 0 or below, or no number at all: 0, "the tempo stays as it is")
    bpm10 = max(1, round(min(bpm, 2000.0) * 10)) if isinstance(bpm, (int, float)) and bpm > 0 else 0
    bpm10 = min(16383, bpm10)
    vals = [scale_mask & 0x7F, scale_mask >> 7, scale_root % 12, chord_mask & 0x7F, chord_mask >> 7,
            chord_root % 12, bpm10 >> 7, bpm10 & 0x7F]
    chars = [ord(c) for c in ascii_name(name or "")]
    rchars = [ord(c) for c in ascii_name(room or "")]
    check = 0
    for v in vals + chars + rchars:
        check ^= v
    return (encode_ext(tuning, scale_name) + encode_voicing(voicing_of(voicing, chord_mask))
            + [(STATUS, CC_FIRST + i, v) for i, v in enumerate(vals)] + [(STATUS, CC_NAME, c) for c in chars]
            + [(STATUS, CC_ROOM, c) for c in rchars] + [(STATUS, CC_COMMIT, check)])



def encode_here(dev_id, flags=0):
    """What an FM-1 sends to say it is there (the tests make these; a host only reads them): its four hex digits
    as a number, or None for an FM-1 with no ID."""
    if dev_id is None:
        dev_id, flags = 0, flags | HERE_NO_ID
    vals = [dev_id >> 14 & 3, dev_id >> 7 & 0x7F, dev_id & 0x7F, flags & 0x7F]
    check = HERE_SALT
    for v in vals:
        check ^= v
    return [(STATUS, CC_HERE + i, v) for i, v in enumerate(vals)] + [(STATUS, CC_HERE_END, check)]


class Here:
    """The FM-1s that say they are there, from the control changes they send back (docs/PROTOCOL.md "Who is
    there"). feed() takes one control change with where it came from (a port's name) and the time; it and gone()
    return lines to print: an FM-1 seen for the first time, one that changed what it does, one not heard for
    QUIET seconds."""
    QUIET = 20.0

    def __init__(self):
        self.rx = {}                         # source -> the values so far
        self.seen = {}                       # name -> (last heard, flags, source)

    @staticmethod
    def doing(flags):
        return ", ".join(w for bit, w in ((HERE_PLAY, "PLAY running"), (HERE_ARP, "arp on")) if flags & bit)

    def feed(self, source, cc, value, now):
        if CC_HERE <= cc < CC_HERE_END:
            self.rx.setdefault(source, {})[cc - CC_HERE] = value
            return []
        if cc != CC_HERE_END:
            return []
        vals = self.rx.pop(source, {})
        check = HERE_SALT
        for i in range(4):
            check ^= vals.get(i, 0)
        if len(vals) != 4 or check != value or vals[0] > 3:
            return []
        flags = vals[3]
        name = "an FM-1 with no ID" if flags & HERE_NO_ID else "FM1-%04X" % (vals[0] << 14 | vals[1] << 7 | vals[2])
        was = self.seen.get(name)
        self.seen[name] = (now, flags, source)
        if was is None:
            return ["%s is there (%s)%s" % (name, source, ": " + self.doing(flags) if self.doing(flags) else "")]
        if was[1] != flags:
            return ["%s: %s" % (name, self.doing(flags) or "playing by hand")]
        return []

    def gone(self, now):
        out = []
        for name, (at, _, _) in list(self.seen.items()):
            if now - at >= self.QUIET:
                del self.seen[name]
                out.append("%s went quiet" % name)
        return out

    def names(self):
        return sorted(self.seen)


def encode_beat(num=0, den=0, play=PLAY_UNKNOWN, beat=0.0):
    """The control changes that say where the host is in its bar, now: `beat` is the place in beats of the time
    signature's lower number, counted from 0 at the bar line (2.5: half way through the third). num 0: the bar's
    length is not known, and only the place within the beat is said. The receiver takes the place as the moment
    the last of these arrives, so they are sent together and at once."""
    num, den = max(0, min(32, int(num))), int(den) if int(den) in (2, 4, 8, 16) else 0
    beat = float(beat) % num if num else float(beat) % 1.0
    whole, frac = int(beat), int(round((beat - int(beat)) * 128))
    if frac == 128:
        whole, frac = (whole + 1) % num if num else 0, 0
    vals = [num, den if num else 0, int(play) if int(play) in (0, 1, 2) else PLAY_UNKNOWN, whole, frac]
    check = BEAT_SALT
    for v in vals:
        check ^= v
    return [(STATUS, CC_BEAT + i, v) for i, v in enumerate(vals)] + [(STATUS, CC_BEAT_END, check)]


def encode_next(scale_mask=0, scale_root=0, chord_mask=0, chord_root=0):
    """The control changes that say what harmony comes next, as keys (the same terms as the state's own). Both sets
    empty: nothing is next."""
    vals = [scale_mask & 0x7F, scale_mask >> 7, scale_root % 12, chord_mask & 0x7F, chord_mask >> 7, chord_root % 12]
    check = NEXT_SALT
    for v in vals:
        check ^= v
    return [(STATUS, CC_NEXT + i, v) for i, v in enumerate(vals)] + [(STATUS, CC_NEXT_END, check)]


def encode_list(names, current=None):
    """The control changes of a list of ensembles to choose from (at most LIST_MAX), `current` the index of the one
    followed now: begin with the count, each name's characters and its end, then the XOR of every value."""
    names = [ascii_name(n) for n in names[:LIST_MAX]]
    out = [(STATUS, CC_LIST, len(names))]
    for i, n in enumerate(names):
        out += [(STATUS, CC_LIST_CH, ord(c)) for c in n] + [(STATUS, CC_LIST_NAME, int(i == current))]
    check = 0
    for _, _, v in out:
        check ^= v
    return out + [(STATUS, CC_LIST_END, check & 0x7F)]


def lookup(data, scale_id, chord):
    scales = json.loads((data / "pressing_scale_dict.json").read_text())
    s = scales[scale_id]
    cm = cr = 0
    name = ""
    voicing = None
    if chord:
        if "," in chord:
            pcs = [int(p) for p in chord.split(",")]
            cm, cr = mask_of(pcs), pcs[0] % 12
            if any(p > 11 for p in pcs):     # written as notes, not pitch classes: they are the voicing
                voicing = pcs
        else:
            c = json.loads((data / "chords_no_supersets.json").read_text())[chord]
            cm, cr = mask_of(c["original_voicing"]), c["root"]
            name = chord_name(chord)
            voicing = c["original_voicing"]
    return mask_of(s["pitch_classes"]), s["root"], cm, cr, name, voicing


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=["sim", "send", "ports"])
    ap.add_argument("scale", nargs="?")
    ap.add_argument("chord", nargs="?")
    ap.add_argument("--bpm", type=float)
    ap.add_argument("--room", default="", help="the ensemble's name, shown at the top of the screen")
    ap.add_argument("--port", default="FM-1", help="send: part of the MIDI output's name (default FM-1)")
    ap.add_argument("--data", type=pathlib.Path, default=DATA)
    a = ap.parse_args()
    if a.cmd == "ports":
        import mido
        print("\n".join(mido.get_output_names()))
        return
    if not a.scale:
        ap.error("a scale id is needed")
    sm, sr, cm, cr, name, voicing = lookup(a.data, a.scale, a.chord)
    msgs = encode(sm, sr, cm, cr, bpm=a.bpm, name=name, room=a.room, voicing=voicing)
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

#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""The pictures of every screen, for the manual and the README: the host simulator driven through each page.

  ./build.sh --host          (or ./test.sh) builds app/build/host/ensemble_host
  tools/screens.py           writes docs/img/*.png, each the FM-1's 240 x 240 screen three times its size

The state is a believable one: an ensemble named LA Laptop Orchestra, A♭ diatonic, F A♭ C E♭ (F m7) over it,
120 beats a minute. Names are sent as the bridge sends them, in ASCII ("G13b9"); the screen draws the signs.
"""
import pathlib
import subprocess
import sys
import tempfile

from PIL import Image

sys.path.insert(0, str(pathlib.Path(__file__).parent))
import snstate  # noqa: E402

ROOT = pathlib.Path(__file__).resolve().parent.parent
HOST = ROOT / "app/build/host/ensemble_host"
OUT = ROOT / "docs/img"
SCALE = 3
CUT = {"quarter_signs.png": (92, 53, 204, 73)}   # a picture that is a part of the screen: its box

AB_DIATONIC = snstate.mask_of([8, 10, 0, 1, 3, 5, 7])
FM7 = snstate.mask_of([5, 8, 0, 3])
OCTATONIC = snstate.mask_of([1, 2, 4, 5, 7, 8, 10, 11])
G13B9 = snstate.mask_of([7, 11, 2, 5, 8, 4])


def midi(msgs):
    return [f"midi {s:02X} {c:02X} {v:02X}" for s, c, v in msgs]


def state(room="LA Laptop Orchestra", bpm=120):
    return midi(snstate.encode(AB_DIATONIC, 8, FM7, 5, bpm, "F m7", room)) + ["wait 60"]


def spin(enc, n):
    """n detents one at a time (the app takes at most a few from one reading)"""
    return [f"spin {enc} {1 if n > 0 else -1}", "wait 30"] * abs(n)


def held(button, *turns):
    """a knob or two turned with a button held"""
    out = [f"press {button}", "wait 300"]
    for enc, n in turns:
        out += spin(enc, n) + ["wait 80"]
    return out + [f"release {button}", "wait 80"]


def home(entry):
    """from the harmony view: the home screen's entry opened"""
    return ["tap HOME", "wait 200"] + spin("SELECT", entry) + ["wait 200", "tap SEL", "wait 300"]


def script():
    L = []

    def add(*items):
        for it in items:
            L.extend(it if isinstance(it, list) else [it])

    add("wait 1000", "shot title.png", "wait 1500")
    # the harmony view with nothing arriving, then following an ensemble, a key held
    add("shot harmony_solo.png", state())
    add("key 9 down", "wait 300", "shot harmony.png", "key 9 up", "wait 80")
    # .. and the same with the note colours at NORMAL (K4), beside the MORE VIVID they are drawn at as made
    add(spin("K4", -2), "wait 1800", "key 9 down", "wait 300", "shot harmony_normal.png", "key 9 up", "wait 80",
        spin("K4", 2), "wait 1800")
    # a chord whose name has a flat in it, as the host sends it ("G13b9"), over an octatonic scale
    add(midi(snstate.encode(OCTATONIC, 1, G13B9, 7, 120, "G13b9", "LA Laptop Orchestra")), "wait 300",
        "shot harmony_name.png", state())
    # a scale with a quarter tone: D flat diatonic with its A flat a quarter tone flat, F sharp M9 over it
    add(midi(snstate.encode(snstate.mask_of([0, 1, 3, 5, 6, 8, 10]), 1, snstate.mask_of([1, 5, 6, 8, 10]), 6, 120, "M9",
                            "LA Laptop Orchestra", tuning=[0] * 8 + [-500] + [0] * 3,
                            scale_name="diatonic (A\u266d \u00bd\u266d)")),
        "wait 100", "key 15 down", "wait 200", "shot harmony_bent.png", "key 15 up", "wait 60")
    # a natural bent: E flat diatonic with its G a quarter tone flat, G m7 over it (a quarter flat on G)
    add(midi(snstate.encode(snstate.mask_of([0, 2, 3, 5, 7, 8, 10]), 3, snstate.mask_of([2, 5, 7, 10]), 7, 120, "m7",
                            "LA Laptop Orchestra", tuning=[0] * 7 + [-500] + [0] * 4,
                            scale_name="diatonic (G \u00bd\u266d)")),
        "wait 300", "shot harmony_bent_natural.png")
    # sharps bent: D diatonic with its C sharp a quarter tone flat (a quarter sharp on C) and its F sharp a quarter
    # tone sharp (three quarters sharp on F), D M7 over it
    add(midi(snstate.encode(snstate.mask_of([1, 2, 4, 6, 7, 9, 11]), 2, snstate.mask_of([1, 2, 6, 9]), 2, 120, "M7",
                            "LA Laptop Orchestra", tuning=[0, -500, 0, 0, 0, 0, 500, 0, 0, 0, 0, 0],
                            scale_name="diatonic (C\u266f \u00bd\u266d, F\u266f \u00bd\u266f)")),
        "wait 300", "shot harmony_bent_sharp.png")
    # the four quarter-tone signs at the large size, in a chord's name (cut out of the screen below: CUT)
    add(midi(snstate.encode(snstate.mask_of([0, 2, 3, 5, 7, 8, 10]), 3, snstate.mask_of([2, 5, 7, 10]), 7, 120,
                            "G< Ab< F> C#>", "LA Laptop Orchestra")), "wait 300", "shot quarter_signs.png", state())
    # the home screen, on its second entry
    add("tap HOME", "wait 200", spin("SELECT", 1), "wait 1800", "shot home.png", spin("SELECT", -1), "tap HOME", "wait 200")
    # the ensembles a bridge offers (it answers when SEL asks)
    add(state(), "tap SEL", "wait 200")
    add(midi(snstate.encode_list(["LA Laptop Orchestra", "Tuesday Trio", "Open Jam", "Studio B"], 0)), "wait 200")
    add(spin("SELECT", 1), "wait 300", "shot ensembles.png", spin("SELECT", -1), "tap HOME", "wait 200")
    # the sounds
    add(state(), home(2), spin("SELECT", 1), "wait 1800", "shot sounds.png", spin("SELECT", -1), "wait 200", "tap HOME", "wait 200")
    # a bank of 32 voices arriving (made up here: plain voices named MY VOICE 01 to 32), asked about, and dropped
    bank = b"".join(bytes(118) + b"MY VOICE%02d" % (k + 1) for k in range(32))
    add("sysex F04300092000" + bank.hex().upper() + "%02X" % (-sum(bank) & 0x7F) + "F7", "wait 300",
        *spin("K1", 1), "wait 1800", "shot bank.png", "tap HOME", "wait 200")
    # sound design: its list, then each page with something turned
    add(home(3), "shot design.png", "tap HOME", "wait 200")
    add(state(), "tap EDIT", "wait 200", "key 3 down", "wait 60", "key 3 up", "wait 1800", "shot edit.png",
        *spin("SELECT", 4), *spin("K1", 9), *spin("K2", 6), *spin("K3", 14), "wait 1800", "shot edit_scaling.png",
        *spin("K1", -9), *spin("K2", -6), *spin("K3", -14), *spin("SELECT", -4), "tap HOME", "wait 200")
    add("tap ENV", "wait 200", spin("K1", 6), spin("K2", -4), spin("K4", 8), "wait 1800", "shot envelope.png",
        "tap HOME", "wait 200")
    add(state(), "tap LFO", "wait 200", spin("K1", 4), spin("K2", 6), spin("K3", 8), "wait 1800", "shot lfo.png",
        "tap HOME", "wait 200")
    add("tap FX", "wait 200", spin("K1", -22), spin("K2", 10), spin("K3", 6), spin("K4", 4), "wait 1800",
        "shot filter.png", spin("K1", 60), spin("K2", -10), spin("K3", -6), spin("K4", -4), "wait 200")
    # .. and on the same page the effects: the delay's row, switched on, then off again
    add(spin("SELECT", 3), "wait 100", spin("K4", 1), "wait 1800", "shot fx_delay.png", spin("K4", -1), "wait 100",
        spin("SELECT", -3), "wait 200", "tap HOME", "wait 200")
    # the drums and the settings
    add(state(), home(5), spin("SELECT", 1), "wait 1800", "shot drums.png", spin("SELECT", -1), "wait 400", "tap HOME",
        "wait 200")
    add("tap GLO", "wait 1800", "shot settings.png")
    # .. and under ADVANCED (SEL on the first list's last row), RESET EVERYTHING turned to YES; HOME goes back to the
    # first list, GLO leaves
    add(*spin("SELECT", 9), "wait 60", "tap SEL", "wait 60", *spin("SELECT", 6), "wait 60", *spin("K1", 1), "wait 1800",
        "shot settings_reset.png")
    add(*spin("K1", -1), "wait 60", *spin("SELECT", -6), "tap HOME", "wait 200", *spin("SELECT", -9), "tap GLO", "wait 200")
    # the oscilloscope, with a chord held
    add(state(), spin("PRESET", 1), "wait 1800", home(8), "key 9 down", "key 13 down", "key 16 down", "wait 400",
        "shot scope.png", "key 9 up", "key 13 up", "key 16 up", "wait 80", "tap HOME", "wait 200", spin("PRESET", -1),
        "wait 1800")
    # a chant in the melody maker, playing (then off again, and the first one chosen)
    add(state(), home(10), spin("SELECT", 2), "wait 100", "tap PLAY", "wait 3600", "shot melody.png", "tap PLAY", "wait 100",
        spin("ALGO", -1), spin("SELECT", -2), spin("ALGO", -1), "wait 100", "tap HOME", "wait 200")
    # the accompaniment: its page while it plays
    add(state(), "tap SEQ", "wait 200", spin("SELECT", 5), "wait 200", "tap PLAY", "wait 2300", "shot accompaniment.png")
    add("tap HOME", "wait 200", "key 16 down", "key 19 down", "wait 700", "shot harmony_play.png", "key 16 up",
        "key 19 up", "wait 80")
    # the sequencer: four steps entered, the third a rest, the length set to four (then emptied, and off again)
    add("tap PLAY", "wait 200", state(), "tap SEQ", "wait 100", "tap SEQ", "wait 200", "tap REC", "wait 100")
    add("key 12 down", "wait 80", "key 12 up", "wait 80", "key 15 down", "wait 80", "key 15 up", "wait 80",
        "tap SEL", "wait 80", "key 19 down", "wait 80", "key 19 up", "wait 80", "tap REC", "wait 100",
        spin("K2", -12), "wait 1800", "shot sequencer.png")
    add(spin("K2", 12), "press REC", "wait 1100", "release REC", "wait 100", spin("ALGO", -1), "wait 100",
        "tap HOME", "wait 200", "tap PLAY", "wait 200")
    # a drum pattern of the player's own: a kick on every beat, the first an accent, a snare on two and four, playing
    # (PLAY is running from the sequencer's picture; then emptied, and off again)
    def step(k):
        return ["key %d down" % k, "wait 60", "key %d up" % k, "wait 60"]
    add(state(), "tap SEQ", "wait 100", "tap SEQ", "wait 100", "tap SEQ", "wait 200", *step(0), *step(7), *step(14),
        *step(21), *step(0), spin("SELECT", 1), "wait 100", *step(7), *step(21), spin("ALGO", 1), "wait 100",
        "wait 2300", "shot drum_pattern.png", spin("ALGO", -1), "tap SEL",
        "wait 100", spin("SELECT", -1), "wait 100", "tap SEL", "wait 100", "tap HOME", "wait 200")
    # a polyrhythm and a bar of seven beats, beside the tempo
    add(state(), held("PLAY", ("K3", 2), ("SELECT", 6)))
    add("wait 4200", state(), "key 16 down", "wait 300", "shot harmony_poly.png", "key 16 up", "wait 80")
    add("tap SEQ", "wait 1800", "shot accompaniment_poly.png", "tap HOME", "wait 200", "tap PLAY", "wait 200")
    # the card (docs/card.png, for a catalogue's listing): the harmony view following the ensemble in F diatonic,
    # F major ninth held
    add(held("PLAY", ("K3", -2), ("SELECT", -6)), "wait 2000",
        midi(snstate.encode(snstate.mask_of([5, 7, 9, 10, 0, 2, 4]), 5, snstate.mask_of([5, 9, 0, 4, 7]), 5, 120, "F maj9",
                            "LA Laptop Orchestra")), "wait 300",
        "key 0 down", "key 4 down", "key 7 down", "key 11 down", "key 14 down", "wait 400", "shot card.png",
        "key 0 up", "key 4 up", "key 7 up", "key 11 up", "key 14 up", "wait 80")
    return "\n".join(L) + "\n"


def main():
    if not HOST.exists():
        sys.exit(f"{HOST} is not built: ./build.sh --host")
    OUT.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        tmp = pathlib.Path(tmp)
        (tmp / "screens.txt").write_text(script())
        r = subprocess.run([str(HOST), str(tmp / "screens.txt"), str(tmp)], capture_output=True, text=True)
        if r.returncode:
            sys.exit(r.stdout[-2000:] + r.stderr[-2000:])
        for png in sorted(tmp.glob("*.png")):
            im = Image.open(png).convert("RGB")
            if png.name in CUT:
                im = im.crop(CUT[png.name])
            im = im.resize((im.width * SCALE, im.height * SCALE), Image.NEAREST)
            to = (ROOT / "docs" if png.name == "card.png" else OUT) / png.name
            im.save(to, optimize=True)
            print(to)


if __name__ == "__main__":
    main()

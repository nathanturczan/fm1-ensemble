# Scale Navigator Ensemble: firmware for the M-VAVE FM-1

Made for the LA Laptop Orchestra. An FM-1 that follows a Scale Navigator ensemble: a host sends the scale, chord, and tempo, and the 27 keys map onto
them. Built on [fm1-base](https://github.com/charlesvestal/fm1-base) (`base/`, a submodule).

- `app/` the firmware (`app.c`, `app.h`, `fm1.toml`), its simulator checks in `app/tests/`
- `tools/snstate.py` sends a state from a computer (or prints it for the simulator); `tools/room_bridge.py`
  follows a Scale Navigator room and passes its state on
- `docs/PROTOCOL.md` the message; `docs/FM1-NOTES.md` what is known about the device; `docs/RESEARCH.md` sources
- Ideas and open work are [issues](https://github.com/nathanturczan/fm1-ensemble/issues)

## Install it on your FM-1 and follow your own ensemble

You need a computer with Python 3 and git, and a USB-C cable. Installing replaces the FM-1's firmware; M-VAVE's own
can be put back the same way (docs/RESEARCH.md has the recovery paths, and M-Flasher can read a backup first).

    git clone --recursive https://github.com/nathanturczan/fm1-ensemble
    cd fm1-ensemble
    python3 -m pip install -r requirements.txt

1. Download `ensemble.fwsc` from the [latest release](https://github.com/nathanturczan/fm1-ensemble/releases/latest).
2. Plug the FM-1 in and switch it on, then: `python3 base/tools/fm1_install.py ensemble.fwsc`
3. Make an ensemble in the Scale Navigator Dashboard (or use one that exists), then follow it by its name:
   `python3 tools/room_bridge.py "My Ensemble"`

The bridge reads the ensemble as a guest and passes its scale, chord, tempo, and name to every FM-1 plugged into
that computer, for as long as it runs. To follow a different ensemble, press SEL on the FM-1: it lists the
ensembles anyone may join (the ones Ensemble Jammer's lobby lists), SELECT moves through them, and SEL again follows
the one chosen. The bridge remembers it, so `python3 tools/room_bridge.py` alone follows it next time. The FM-1's
screen shows the ensemble's name at the top, and beside it how the harmony arrives (USB, BLE, or TRS); LOST means
nothing has arrived for 15 seconds; SOLO, nothing since it was switched on (it plays in C diatonic).

Without the cable: `python3 tools/room_bridge.py --ble` (needs `pip install bleak`) finds every FM-1 in Bluetooth
range and feeds it the same way, SEL's list included. The FM-1's Bluetooth must be on (REC held a second toggles
it) and not connected to another computer or phone.

## Working on it

    ./test.sh                 # build the host simulator and run the checks
    ./build.sh                # app/build/ensemble.fwsc (JieLi toolchain in a container: base/README.md)
    tools/snstate.py send a_acoustic 2,5,9,0 --bpm 96

Every push is built by GitHub Actions, which keeps the `.fwsc` as the run's artifact.

## On the FM-1

The keys go through Tonalign's mapping (ported from `Tonalign/Source/PluginProcessor.cpp`), and so do notes
arriving over MIDI, which are sounded and passed on to USB and Bluetooth.

| Control | What it does |
|---|---|
| K1 | Source: SCALE or CHORD (the chord when the host has sent one) |
| K2 | Mode: CORRECTIVE (a wrong note moves to the nearest right one), FILTER (wrong notes are silent), STACK (consecutive keys are consecutive notes of the set, from middle C), STACK WHITE (the white keys are the degrees, the black keys silent) |
| K3 | Interrupt: held notes move when the harmony changes, or stay until released |
| K4 | The chord shown as its notes, or as the host's name for it |
| PRESET | The sound: sixteen built-in voices (TINE EP, BRASS SECT, SOLID BASS, BELLS, ...), then your own DX7 bank if you sent one, then the DX7's INIT VOICE |
| ALGO | The loaded voice's algorithm, 1 to 32 (until the next PRESET) |
| SEL | The ensembles to choose from: SELECT moves, SEL follows, HOME leaves |
| ENV | A page for the loaded sound's loudness over time: K1 attack, K2 decay, K3 sustain, K4 release (0 is the sound as made) |
| LFO | K1 speed, K2 delay, K3 vibrato depth, K4 tremolo depth |
| EDIT | As the panel prints it over the black keys, which then choose and do not sound: OP1 to OP6 (K1 level, K2 ratio, K3 fine, K4 detune; SELECT turns to the operator's envelope, then its velocity, key rate, LFO reach, and fixed pitch), PIT (K1 transpose, K2 glide), GLO (K1 brightness, K2 feedback, K3 the modulators' ratio, K4 detune between the carriers), MONO (one voice, the last key, overlapping notes joined), POLY (eight voices) |
| HOME | Back to the instrument (or the page's button again). PRESET starts the shaping afresh: a shaped sound is not kept yet |
| ARP | The held keys one at a time at the host's tempo. Again: LATCH (the notes go on with the keys let go, and follow the harmony; a key with none held starts a new set). Again: off. Held: K1 the rate (1/4 to 1/32), K2 the range (1 to 3 octaves) |
| PLAY | The accompaniment starts and stops: a bass, chords, and drums in the ensemble's chord and scale, at its tempo, with sounds of their own. While it runs, a key of the lowest octave does not sound: it chooses the chord's bottom note (the inversion) where the key is, so a higher key gives a higher chord, and the bass stands on it; the same key again gives the root back. PLAY held + K1: its level beside your playing; PLAY held + K2: the bass's octave. The arp, the accompaniment, and PLAY's light keep one beat |
| SEQ | The accompaniment's page. SELECT moves through the styles (ROCK, BOSSA NOVA, WALTZ, SWING, DANCE) and SEQ takes one. K1: the chords' rhythm. K2: the bass line, chosen apart from the style: the style's own, WALK (a walking bass worked out as it goes), or one of a bank (ROOT, ROOT FIFTH, EIGHTHS, TUMBAO, ONE DROP, BOOGIE, and more, then twenty four-bar DROP lines, each a rhythm and a shape whose notes the harmony decides); a quick turn moves three at a time, and the list stops at its ends; one written for another grid does not fit, and the page says the style's own is playing. K3: how chromatic the bass may be (the style's own, OFF, LIGHT, FULL). K4: whether PRESET, on this page, sets the bass's sound or the chords', from all the sounds PRESET has; your own sound stays. ALGO, on this page: what a DROP line's step up or down is (MIXED: a chord tone on a beat and a scale step between beats; CHORD; SCALE) |
| OCT- / OCT+ | The octave |
| SAVE | Keeps the settings now (they also keep themselves three seconds after the last change) |
| REC, held a second | Bluetooth off or on |

The sound is a DX7-compatible six-operator FM voice, eight notes at once: saadet's FM6 (Kerem Kilic, Ellic
Studio; MSFA's synthesis by Google, Pascal Gauthier, and Jean Pierre Cimalando), as RemoteFM1 packaged it for
fm1-base. Sources, licences, and changes: `app/third_party/saadet-fm6/PROVENANCE.md`.

Your own DX7 voices: `python3 tools/dx7_bank.py BANK.syx` sends a 32-voice bank over USB, which the FM-1 keeps
(a new one replaces it); a single-voice file is loaded to play at once. No DX7 voices of Yamaha's are in this
repository.

The other buttons and knobs do nothing yet. The screen is greys and white; the only colour is Scale Navigator's
root colours: the scale is its polygon (the shape of its class, in its root's colour, the root and class inside)
and each note of the chord is in its own. Notes are spelled by the scale, with real flat and sharp signs. Along the bottom is Tonalign's keyboard: one octave, the keys of
the scale or chord coloured and the others white, each labelled with the note it sounds, a grey arrow above the key
you play and a coloured arrow below the key that sounds for it.

## Licence

[MPL-2.0](LICENSE). The FM engine and its wrapper are other people's work under MPL-2.0 and Apache-2.0
(`app/third_party/saadet-fm6/PROVENANCE.md`); fm1-base has its own licences in `base/`. Not made or endorsed by
M-VAVE.

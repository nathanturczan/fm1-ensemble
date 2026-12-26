# Ensemble firmware for the M-VAVE FM-1

An FM-1 that follows a Scale Navigator ensemble: a host sends the scale, chord, and tempo, and the 27 keys map onto
them. Built on [fm1-base](https://github.com/charlesvestal/fm1-base) (`base/`, a submodule).

- `app/` the firmware (`app.c`, `app.h`, `fm1.toml`), its simulator checks in `app/tests/`
- `tools/snstate.py` sends a state from a computer (or prints it for the simulator); `tools/room_bridge.py`
  follows a Scale Navigator room and passes its state on
- `docs/PROTOCOL.md` the message; `docs/FM1-NOTES.md` what is known about the device; `docs/RESEARCH.md` sources
- Ideas and open work are [issues](https://github.com/nathanturczan/fm1-ensemble/issues)

    ./test.sh                 # build the host simulator and run the checks
    ./build.sh                # app/build/ensemble.fwsc (JieLi toolchain in a container: base/README.md)
    python3 base/tools/fm1_install.py app/build/ensemble.fwsc
    tools/snstate.py send a_acoustic 2,5,9,0 --bpm 96
    tools/room_bridge.py la-laptop-orchestra     # follow a live Scale Navigator room

## On the FM-1

The keys go through Tonalign's mapping (ported from `Tonalign/Source/PluginProcessor.cpp`), and so do notes
arriving over MIDI, which are sounded and passed on to USB and Bluetooth.

| Control | What it does |
|---|---|
| K1 | Source: SCALE or CHORD (the chord when the host has sent one) |
| K2 | Mode: CORRECTIVE (a wrong note moves to the nearest right one), FILTER (wrong notes are silent), STACK (consecutive keys are consecutive notes of the set, from middle C), STACK WHITE (the white keys are the degrees, the black keys silent) |
| K3 | Interrupt: held notes move when the harmony changes, or stay until released |
| K4 | The chord shown as its notes, or as the host's name for it |
| PRESET | The sound: E PIANO, BELL, ORGAN, BRASS, BASS, SINE |
| ARP | The held keys one at a time, in sixteenths at the host's tempo |
| OCT- / OCT+ | The octave |
| SAVE | Keeps the settings now (they also keep themselves three seconds after the last change) |
| REC, held a second | Bluetooth off or on |

The other buttons and knobs do nothing yet. The screen is greys and white; the only colour is Scale Navigator's
root colours, on the scale's name and each note of the chord. Along the bottom is Tonalign's keyboard: one octave, the keys of
the scale or chord coloured and the others white, each labelled with the note it sounds, a grey arrow above the key
you play and a coloured arrow below the key that sounds for it.

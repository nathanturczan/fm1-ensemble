# Harmonic state over MIDI

How a host tells an FM-1 running this firmware the ensemble's scale, chord, and tempo. It carries the same three
things as Ensemble Jammer's `ensembleStateCodec` (scale, chord, BPM), but as pitch-class sets, so the FM-1 needs no
dictionary: the 12-tone view of the scale message (`harmony-core/docs/scale-message.md`).

It uses control changes only, because they pass every MIDI input the FM-1 has (USB, Bluetooth MIDI, the TRS jack).
fm1-base's Bluetooth MIDI input drops SysEx (`base/ble/midi/le_midi.c`).

## The message

Control changes on MIDI channel 16 (status `BF`): the eight values in any order, the chord's name if there is
one, the commit last:

| CC | Value |
|---|---|
| 102 | scale, pitch classes 0–6 (bit 0 = C) |
| 103 | scale, pitch classes 7–11 (bit 0 = G) |
| 104 | scale root, 0–11 |
| 105 | chord, pitch classes 0–6 |
| 106 | chord, pitch classes 7–11 (both 0: no chord) |
| 107 | chord root, 0–11 |
| 108 | tempo in tenths of a BPM, high 7 bits |
| 109 | tempo, low 7 bits (both 0: the tempo stays as it is) |
| 111 | optional, repeated: one character of the chord's name (ASCII 32–126, up to 20), in order: `G m7` |
| 112 | optional, repeated: one character of the ensemble's name (ASCII 32–126, up to 20), in order |
| 110 | commit: the XOR of the eight values and of every character sent (chord name, then ensemble name) |

The FM-1 takes the state whole at the commit, and only if all eight values arrived since the last commit and the
checksum matches. Anything else is dropped and the previous state stays.

Names are plain ASCII on the wire, so a flat is the letter `b` and a sharp is `#` (`Bb m7b5`, `F# 7#9`): a host
writes ♭ and ♯ that way (`snstate.ascii_name`). The FM-1 draws them as the signs again, B♭ m7♭5, by the rule in
`app/names.h`; `snstate.shown` does the same for what the tools print.

Example: A acoustic, D F A C, 96 BPM is `tools/snstate.py sim a_acoustic 2,5,9,0 --bpm 96`.

## Not carried yet

- Scale names and ids (the FM-1 names the 7 scale classes itself from the pitches and the root; octatonic,
  hexatonic, and whole tone have no root and show their first two pitch classes).
- Chord voicings.
- Quarter tones and other tunings: the 12-key rule's per-key offsets.
- Beat phase: the tempo is a number, the FM-1's beat light is not in time with the host.

## Choosing an ensemble

An FM-1 cannot reach a room itself, so it asks the host that feeds it. All on channel 16, as above.

| CC | Direction | Value |
|---|---|---|
| 113 | FM-1 to host | 0: send the list of ensembles; n: follow entry n of the list last sent |
| 114 | host to FM-1 | a list begins: how many names follow (at most 12) |
| 115 | host to FM-1 | repeated: one character of a name (ASCII 32–126, up to 20) |
| 116 | host to FM-1 | the name ends; 1 if it is the ensemble followed now, else 0 |
| 117 | host to FM-1 | the list ends: the XOR of every value since 114, low 7 bits |

A list whose count or check is wrong is dropped. `tools/room_bridge.py` offers the rooms Ensemble Jammer's lobby
lists (rehearsal rooms are left out), the house ensemble first, then the newest.

## Repeats

A host sends its state again every few seconds though nothing changed (`tools/room_bridge.py --repeat`, 5 by
default). An FM-1 that is switched on or plugged in later then catches up, and every FM-1 knows the host is
there: after 15 seconds without a good state the screen says LOST and the last harmony stays. A repeat that changes
nothing does not count as a change of harmony (held notes and the arp are left alone).

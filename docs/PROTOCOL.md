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

Example: A acoustic, D F A C, 96 BPM is `tools/snstate.py sim a_acoustic 2,5,9,0 --bpm 96`.

## Not carried yet

- Scale names and ids (the FM-1 names the 7 scale classes itself from the pitches and the root; octatonic,
  hexatonic, and whole tone have no root and show their first two pitch classes).
- Chord voicings.
- Quarter tones and other tunings: the 12-key rule's per-key offsets.
- Beat phase: the tempo is a number, the FM-1's beat light is not in time with the host.

## Repeats

A host sends its state again every few seconds though nothing changed (`tools/room_bridge.py --repeat`, 5 by
default). An FM-1 that is switched on or plugged in later then catches up, and every FM-1 knows the host is
there: after 15 seconds without a good state the screen says LOST and the last harmony stays. A repeat that changes
nothing does not count as a change of harmony (held notes and the arp are left alone).

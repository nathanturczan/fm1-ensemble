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

## Bent keys: quarter tones and other tunings

A scale with pitches between the keys still sits on twelve keys. The host puts it through Scale Navigator's 12-key
rule (`tools/twelvekey.py`, a port of `twelveKeyProjection` in strudel-scalenav and harmony-core, checked against
harmony-core's vectors): a pitch on the grid keeps its key, every other pitch takes a key the scale leaves free, and
that key is retuned by the difference. The eight values then describe the keys as always, and these say how far
each key is bent. They go before the eight values of the same state:

| CC | Value |
|---|---|
| 20–43 | key k's tuning (k = 0 for C to 11 for B): CC 20+2k the high 7 bits and CC 21+2k the low 7 bits of 8192 + the tuning in tenths of a cent. A quarter tone flat is 7692 (`3C 0C`), none is 8192 (`40 00`) |
| 44 | optional, repeated: one character of the scale's name as the host has it (ASCII 32–126, up to 20), in order |
| 45 | the XOR of every value sent in 20–44 for this state, low 7 bits |

- The twelve tunings are sent whole or not at all: all twelve when some key is bent, none when every key is plain.
  A state that arrives with no tuning puts every key back.
- The scale's name is sent when the scale is the host's own (a key is bent, or it is not one of the 57).
- The commit (110) is unchanged and does not count these values, so a firmware from before them takes the same
  state on its twelve plain keys. A firmware that knows them refuses the whole state if 45 is missing or wrong,
  or if only some of the twelve tunings came.
- The chord is sent as keys too. A host sends a bent state's chord in twelve-key terms (F sharp M9 beside a scale
  whose A flat is a quarter tone flat), so the sender first moves each chord pitch and the root to the scale's bent
  pitch within a quarter tone of it (`fitToScale`), then names the key that pitch sits on.
- A pitch with no key (more pitches than free keys) is left out; the bridge says so in its log.

On the FM-1 a key's tuning holds in every octave and for every part: the keys, notes arriving over MIDI, arpeggiator, and accompaniment's bass and chords. A note that is held while its key's tuning changes moves to
the new pitch over a few milliseconds. While any key is bent accompaniment's bass uses no chromatic approach
notes, since one would be a plain twelve-tone note among bent ones. Notes sent on to MIDI out are plain note
numbers: the tuning does not travel with them.

In a name a quarter tone flat is written `<` and a quarter tone sharp `>`, after the note's letter and its flat or
sharp (`snstate.ascii_name` turns the Dashboard's "A♭ ½♭" into `Ab<`, and "B♭ 1½♭" into `Bb 1<`). The FM-1 joins
the mark with the accidental before it into one of the four standard signs (Stein's sharps and Zimmermann's flats):

| Accidental, in quarter tones | Sign | Written in a name |
|---|---|---|
| −1 | a flat turned round | `G<`, `Eb>` |
| −3 | a flat turned round and a flat, back to back | `Ab<` |
| +1 | a sharp with one upright | `G>`, `C#<` |
| +3 | a sharp with three uprights | `F#>` |

A bent key keeps the letter the scale spells it with, and its sign is that letter's own accidental with the bend
added: key A flat 50 cents flat is A three quarters flat, key G 50 cents sharp is G a quarter sharp.

## The beat

The tempo is a number; this says where the beat is. A host that knows its place in the bar sends it a few times a
bar (each beat is plenty), and at once when it starts, stops, or jumps. It is a message of its own, apart from the
state, so it stays small and can be sent as its moment falls:

| CC | Value |
|---|---|
| 46 | the time signature's upper number: beats in a bar, 1–32; 0: the bar's length is not known |
| 47 | its lower number: the beat's note value, 2, 4, 8, or 16; 0 with 46 at 0 |
| 48 | transport: 0 stopped, 1 playing, 2 not said (a source with a beat and no start or stop) |
| 49 | the beat of the bar now, counted from 0 at the bar line (0 when the bar is not known) |
| 50 | how far through that beat, in 128ths (0–127) |
| 51 | commit: the XOR of the five values, XOR `2A` |

The place is where the host is at the moment the commit arrives, so the six go together and nothing is put between
them. All five values must have come since the last commit and the check must match, or the message is dropped.
The tempo is the state's (108, 109), in quarter notes a minute whatever the signature. Example: 4/4, playing, half
way through the third beat is `tools/snstate.py`'s `encode_beat(4, 4, 1, 2.5)`: `BF 2E 04`, `BF 2F 04`, `BF 30 01`,
`BF 31 02`, `BF 32 40`, `BF 33 69`.

It is not a stream of clock ticks: over Bluetooth those arrive in bursts. The FM-1 keeps its own clock and brings
it into line (`app/app.c`, "the host's beat"), as far as its FOLLOW HOST setting says:

- **OFF**: its clock is its own.
- **BEAT**: its beat falls with the host's; its bar is its own.
- **BAR** (as made): its bar line is the host's too, and its bar has the host's number of beats. A bar length the
  player has chosen (PLAY held, SELECT) stands against the host's; then only the beat is the host's. The bar may be any
  whole number of eighth notes from two to nine quarters' worth (3/4, 6/8, 7/8, 5/8, 9/4); in a style in triplets
  a half beat at the bar's end (7/8) is one step as long as an eighth. A signature outside that (12/4, 7/16) is not
  followed to the bar, and one with a half beat is followed only where its bar is taken: its beat alone would be
  half a beat out every other bar.
- **PLAY**: and the host's start and stop are PLAY's.

How the clock is brought in: a message's arrival is uneven, so one that says a place within an eighth of a beat of
where the host was thought to be moves that belief a quarter of the way; one further off is taken as it stands (the
host jumped). The FM-1's clock then runs up to an eighth faster or slower until it is there. When it is further out
than half a step while something plays, the step of its own nearest the host's bar line becomes the first step of a
bar, so no step is struck twice or left out, and the rest is run in. PLAY pressed while a host is followed starts on
the host's next bar line. After eight seconds without a message the clock is its own again. A stopped host's place
is not followed.

Sources today: `tools/room_bridge.py --clock PORT` (a DAW's MIDI clock: place, start and stop, tempo; the signature
from `--bar`), and `--own-beat` (the bridge counts the bar, so its FM-1s share a downbeat). The room, the Dashboard
plugin's shared memory, and the iPhone app carry no beat yet (Dashboard issues 485 and 488).

## What comes next

The harmony the host is about to move to, so a bass can lead into it. Also a message of its own, in the same
twelve-key terms as the state:

| CC | Value |
|---|---|
| 52 | next scale, pitch classes 0–6 |
| 53 | next scale, pitch classes 7–11 (both 0: the scale stays) |
| 54 | next scale root, 0–11 |
| 55 | next chord, pitch classes 0–6 |
| 56 | next chord, pitch classes 7–11 (both 0: no chord named) |
| 57 | next chord root, 0–11 |
| 58 | commit: the XOR of the six values, XOR `15` |

Both sets empty means nothing is next: a host sends that when a hover ends. A next that equals the harmony in
force is ignored, so the moment between the change arriving and the host clearing it does no harm. It is a guess,
not a promise: the FM-1 only aims at it (accompaniment's approach notes, a walking bass's line, the run of a
fill-in) and plays nothing from it. A next scale's bent keys are not carried: it is read on the twelve keys.

Sources today: `tools/room_bridge.py` passes on the room's `hoverScale` / `hoverChord` (the Dashboard's pointer over
a target) and `nextScaleData` / `nextChordData` (a prewritten piece), as often as it looks at the room, so a hover
shorter than that is missed. The plugin's shared memory and the iPhone app carry no next.

## The chord's voicing

The pitches the host holds the chord at, for the VOICING key mode. Optional, and sent **before** the state's commit
(CC 110), in the same burst as the state it belongs to:

| CC | Value |
|---|---|
| 59 | repeated, one to ten times: one note of the voicing, a MIDI note number 0–127 (60 is middle C) |
| 60 | the voicing's check: the XOR of every note sent, XOR the number of notes, XOR `0x33`, low 7 bits |

Rules, exactly:

- The notes may come in any order; the FM-1 sorts them lowest first. The same note twice counts twice.
- The check is `(0x33 ^ n ^ note[0] ^ … ^ note[n-1]) & 0x7F`. Example: 54, 65, 70 is
  `BF 3B 36`, `BF 3B 41`, `BF 3B 46`, `BF 3C 01` (`0x33 ^ 3 ^ 0x36 ^ 0x41 ^ 0x46 = 0x01`).
- The voicing is **not** part of the state's own check (CC 110), so a firmware that does not know CC 59 and 60
  ignores them and takes the state as before, and a state is the same bytes with a voicing or without.
- The FM-1 takes the voicing at the state's commit, together with the state, and only if: the check matched, one to
  ten notes came, and every note's pitch class (note mod 12) is a key of the chord in that same state (CC 105, 106).
  Otherwise the state is still taken and the chord has no voicing.
- A state that comes without CC 59 and 60 has no voicing: the one before is dropped. A host that repeats its state
  repeats the voicing with it.
- A voicing is only for whole keys. A host leaves it out when the scale has bent keys or when a note of the voicing
  is not a whole MIDI note (`snstate.voicing_of`).

Sources today: `tools/room_bridge.py` sends the room's `chordInfo.voicing` (a list of MIDI notes; the Dashboard
writes it when the host has voiced the chord), else the chord table's `original_voicing` for a chord id.
`tools/snstate.py sim SCALE 54,65,70` takes a chord written as notes above 11 as its voicing. The plugin's shared
memory and the iPhone app do not send one yet.

## Not carried yet

- Scale ids (the FM-1 names the 7 scale classes itself from the pitches and the root; octatonic, hexatonic, and
  whole tone have no root and show their first two pitch classes).
- When a change is meant to land (a beat to take it on), and when a next harmony is due.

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

## Who is there

An FM-1 tells the host that feeds it that it is there, so a host can list its players. From the FM-1 to the host,
on channel 16, by the way the state came (USB or Bluetooth; nothing at the MIDI jack):

| CC | Value |
|---|---|
| 61 | the FM-1's ID, bits 14–15 |
| 62 | the ID, bits 7–13 |
| 63 | the ID, bits 0–6 |
| 64 | what it is doing: bit 0 PLAY is running, bit 1 arp is on, bit 6 it has no ID (61 to 63 are then 0) |
| 65 | commit: the XOR of the four values, XOR `0x4D` |

The ID is the four hex digits of the FM-1's name, `FM1-3B9C` (the name it has on USB and Bluetooth). It is sent
at once when a state arrives from a host new to it, then every five seconds at most, and only in answer to states:
an FM-1 that hears nothing says nothing. A host counts an FM-1 as gone when it has not said so for 20 seconds.

`tools/room_bridge.py` prints who is there, who changes what they do, and who goes quiet (`snstate.Here`). It
does not write this anywhere: listing FM-1s in the ensemble itself (issue #8) is the Dashboard's side to design.

## Over Wi-Fi

An FM-1 joined to a Wi-Fi network also follows a harmony broadcast on it, so one host can feed a room of FM-1s with no cable and no Bluetooth link to any of them.

A UDP datagram to port 15700, numbers with their high byte first:

| Bytes | |
| --- | --- |
| 4 | `SNE` and the version, 1 |
| 2 | the sender: a number of its own, the same from run to run |
| 2 | the datagram's number, one more each time |
| 4 | the sender's clock when what it says was true, in units of 1024 microseconds |
| 1 | how many pairs follow |
| 2 each | a control change and its value, the ones above, on no channel |

- **One message to a datagram**, whole: a state (with its bent keys, names, and voicing), a beat, or what comes next.
- **Sent three times** (at once, 20 ms, and 60 ms later) with the same number and the same clock, since nobody
  acknowledges a broadcast. The FM-1 takes the first that comes. A newer message of a kind ends the older one's repeats.
- **To an FM-1's own address too**, once it has said it is there (the bridge: to forty at most), the same datagram
  with the same number: an access point does not hold those back. On a home network, broadcasts alone came 8 to 407 ms
  late.
- **How late it came** is known from the clock, past the quickest datagram so far: an access point may hold broadcasts
  back while a phone on it sleeps. The place in a beat message is carried on by that much.
- **One sender at a time**: another is followed only when the first has not been heard for 15 seconds.
- **Choosing an ensemble**: an FM-1 asks the sender (its address and port), and the list goes to that FM-1 alone. The
  choice moves everyone on that host; `--lock` on the bridge leaves only the one ensemble in the list.
- **Who is there** goes back to the sender's address and port in a datagram of the same form (the sender: the FM-1's
  own number), every eight seconds, each FM-1 at a moment of its own.

Nothing in a datagram is secret or signed: anyone on the network can send one. `tools/room_bridge.py --udp` sends them.
An FM-1 joins a network (2.4 GHz, WPA2) from the install page, or with `python3 base/tools/fm1_remote.py wifi on`, then
`wifi join NAME PASSWORD`, and joins it again by itself after that. Away from its networks it looks for them every 20
seconds for three minutes, then every three minutes.

## Repeats

A host sends its state again every few seconds though nothing changed (`tools/room_bridge.py --repeat`, 5 by
default). An FM-1 that is switched on or plugged in later then catches up, and every FM-1 knows the host is
there: after 15 seconds without a good state the screen says LOST and the last harmony stays. A repeat that changes
nothing does not count as a change of harmony (held notes and arp are left alone).

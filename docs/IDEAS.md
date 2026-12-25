# Ideas from strudel-scalenav

Read 2026-12-25: `strudel-scalenav` 0.10.0 (`index.js`, `scaleMessage.js`, `resolver.js`, `portal.js`, README).
These are ideas, none built. Ordered by how much each unlocks.

## What strudel-scalenav already solves

- Joining a room needs no account: anonymous sign-in, then one Firestore document (`rooms/{roomId}`) carrying
  `scaleData`, `chordData`, `scaleInfo`, `chordInfo`, `bpm`, `anticipationMs`, `hostName`, `roomName`.
- `scaleFromRoom` / `chordFromRoom` turn that document into pitch lists, quarter tones kept exactly.
- `twelveKeyProjection` gives the 12-key rule's result: which keys are in use and each key's offset.
- A vocabulary for playing a harmony: `scale.pitch / arp / block / degrees / thirds`, and
  `chord.voicing / closed / thirds`.
- The downbeat hold: a change is applied `anticipationMs` after it arrives so the ensemble lands together.

## 1. A room-to-FM-1 bridge in the browser

The FM-1 cannot reach Firestore itself (its own Wi-Fi stack is UDP only: no TCP, no TLS). A page in Chrome can:
join the room the way strudel-scalenav does, and on every update send `docs/PROTOCOL.md`'s nine control changes to
every MIDI output named FM-1 over Web MIDI, USB and Bluetooth alike. Two shapes:

- `ens.toMidi('FM-1')` inside strudel-scalenav, so any Strudel player's laptop feeds the FM-1s near it.
- A standalone page (or a mode of the Enter portal): type the room id, see the FM-1s found.

This reuses the rooms LALORK already runs, and needs no new Bluetooth room code.

## 2. Quarter tones on hardware

The firmware has its own synth, so a key can sound any pitch. Add twelve control changes carrying
`twelveKeyProjection`'s `keyOffsets` (cents per key), and the FM-1 plays a room's quarter-tone scale in tune, on
the keys the 12-key rule assigns.

## 3. The helper vocabulary as key modes

Today: SNAP, SCALE, CHORD (closed). From the package:

- THIRDS: the keys stack thirds from the chord root through the scale (root, 3rd, 5th, 7th, 9th...).
- VOICING: the keys are the host's voicing, octaves as sent, repeating upward. Needs the voicing in the message.
- DEGREES with negative steps: keys below a centre key go below the root, as `scaleStepToNote` does.

## 4. An arpeggiator that takes the package's patterns

`makeArp` accepts a count or an index string ("0 2 1 3") over any of the note sources above. The same thing on the
device, clocked by the room's BPM: hold nothing, pick a source and a pattern, and the FM-1 plays along and
reharmonises when the host moves. A table of FM-1s then works like a table of Strudel players.

## 5. The downbeat hold

Carry `anticipationMs` (or have the bridge hold before sending). With a beat phase added to the message, the FM-1
can apply a change on its next beat and blink in time.

## 6. The scale badge on the screen

`visual.js` draws each scale class as its own polygon in the root's colour. The FM-1's 240 x 240 screen can show
the same badge, so the hardware reads like the Dashboard and the portal at a glance.

## 7. Strudel and the FM-1 playing each other

- Strudel to FM-1: a pattern with `.midi('FM-1')` plays the FM-1's voices; the firmware already sounds incoming
  notes.
- FM-1 to Strudel: the keys already go out as MIDI, so Strudel's MIDI input can use them to steer a pattern.

## 8. Presence

The bridge can add each FM-1 it feeds to `rooms/{roomId}/activeUsers` with `clientType: 'fm1'`, so the host sees
the hardware players beside the Dashboard, Jammer, and Strudel ones.

## 9. No laptop on stage

The bridge on a phone, or one FM-1 as a Wi-Fi access point with the state sent as UDP multicast to the rest.
Further off; it depends on the Wi-Fi stack proving itself on real units.

## 10. Tonalign and the other harmony filters, on the device (Nathan, 2026-12-25)

Port the filters (Tonalign first) so they can be played with inside the FM-1. SNAP mode is already the smallest
form of this for the FM-1's own keys. The port would run the filter on MIDI coming in as well (a keyboard or a
sequencer plugged into the TRS jack, USB, or Bluetooth), sound the result, and pass it on out of USB and Bluetooth,
with Tonalign's choices (which way a wrong note moves, chord or scale as the target) on the encoders.

## 11. FM ideas from Spencer Salazar's post (Nathan, 2026-12-25)

"Frequency modulation synthesis: An exploration", 24 December 2026:
https://blog.spencersalazar.com/archive/frequency-modulation-synthesis/ . What it says that this firmware's voice
(one sine carrier, one sine modulator at the same pitch, phase modulation) can take:

- **Ratio as the main timbre control.** The modulator at an integer or small-integer ratio of the carrier gives one
  pitch; 1, 2, and 3 are rich, and past about 8 the low harmonics go missing. An encoder for the ratio, with a
  fine-tune beside it for inharmonic tones.
- **Index, not depth.** Hold the modulation index steady as the ratio changes, so brightness stays put. The voice
  already works in index.
- **A separate envelope on the modulator.** The carrier's envelope is loudness, the modulator's is brightness over
  time: a bright attack that settles. Today both follow one level.
- **Velocity to brightness.** Harder playing raises the index, as on the DX7's electric piano. The keys already
  report velocity and pressure; pressure could move the index while a note is held.
- **Feedback.** An operator modulating itself broadens the spectrum; one more control, little cost.
- **The E. PIANO shape.** DX7 algorithm 5: three carrier-modulator pairs summed, one modulator with feedback. Three
  pairs a voice is three times the cost of today's voice, so it waits on measuring the device.

The post gives no patch values or code. The tie to harmony is ours to try: ratios and fine-tune chosen from the
current scale or chord, so the partials of a note lean on the harmony the ensemble is in.

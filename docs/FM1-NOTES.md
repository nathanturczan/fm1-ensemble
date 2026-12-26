# How the FM-1 works: notes for this firmware

From fm1-base at the pinned commit (`base/README.md`, `base/include/plat.h`) and The Firmware Hub's knowledge base
(thefirmwarehub.com/kb), read 2026-12-25. First installed on a unit 2026-12-25 (stock V15, stock bootloader, flash chip 0xB36014): see issue #12.

## Hardware
- JieLi chip, CPU pi32v2, two cores, 360 MHz stock; no external RAM. M-VAVE publishes no part number; fm1-base
  builds against JieLi's AC79 SDK files.
- 1 MiB flash (two chip types in the field: Puya, and a newer one). App slot 581 KB; about 96 KB RAM plus a 336 KB
  pool.
- 27 keys, F3 to G5, each with an LED at several brightnesses; velocity and pressure are sensed (`lib/touch.h`).
- 14 buttons, 7 encoders (SELECT, ALGO, PRESET, K1–K4), a MASTER pot, a 240 x 240 colour screen.
- Speaker, headphone jack, battery. No audio input.
- MIDI in: USB, Bluetooth, TRS jack. MIDI out: USB and Bluetooth only.
- Audio is 44.1 kHz; the app renders blocks of stereo frames in the audio interrupt.

## What the panel prints

The firmware follows the printed labels (Nathan, 2026-12-26: they cannot be changed, so go with them).

- Over the black keys, left to right: OP1, OP2, OP3, OP4, OP5, OP6, PIT, GLO, MONO, POLY; the eleventh has no
  label. They are keys 1, 3, 5, 8, 10, 13, 15, 17, 20, 22 of 0..26.
- The white keys are numbered 01 to 16 (the sequencer's steps).
- In M-VAVE's own open firmware the black keys' labels belong to EDIT: on its page they choose the operator, pitch,
  global, mono, or poly, and do not sound.

Sources, which agree: M-VAVE's FM1 Open (`sdk/Simulator.js`, `app/screen.c`) and fm1-emulator
(`src/hw/pi32v2/fm1-panel.c`, drawn from the product photo). Not checked against a photo of this unit.

## Radio (what an ensemble can use)
- Bluetooth MIDI as a peripheral: a computer, phone, or tablet connects to the FM-1.
- Bluetooth MIDI as a central (`ble_central`): the FM-1 connects to one BLE MIDI device.
- On fm1-base's own stack, one Bluetooth MIDI link at a time.
- Wi-Fi on the own stack beside Bluetooth: WPA2 station or access point (up to four clients), UDP and multicast,
  and Ableton Link (tempo, beat, start/stop). Link makes the whole firmware GPL-3.0-only.
- Bluetooth audio out (A2DP) exists but is 150–300 ms late.

## Install and recovery
- Packages are `.fwsc`, installed over USB MIDI from Chrome or Edge, or `base/tools/fm1_install.py`.
- Hold OCT- at power-on to wait for an update over USB.
- The chip's ROM bootloader cannot be overwritten; M-VAVE's own `FM-1.fwsc` goes back on the same way.
  Recovery tools are listed at thefirmwarehub.com/tools/rescue.

## Open questions
- Joining the Dashboard's existing Bluetooth room (`Ensemble-Jammer/src/state/bleRoomSource.ts`: the Dashboard is
  the GATT peripheral, followers are centrals) needs a GATT client for that service on the FM-1; fm1-base's central
  only speaks Bluetooth MIDI.
- How many FM-1s one host can hold as Bluetooth MIDI peripherals at once. Wi-Fi multicast has no such limit.
- CPU cost of the 6-voice FM render on the device (the simulator does not measure it).

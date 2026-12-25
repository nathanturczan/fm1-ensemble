# Research prompts

Written 2026-12-25 for an outside research tool, on how this firmware fits LALORK with people bringing their own
FM-1s. Status: prompt 2 was run (its answer is in RESEARCH.md, "Wi-Fi for a room of 10 to 40 devices"); prompt 5
is covered by the survey in RESEARCH.md; the rest have not been run.

## 1. How many FM-1s can one host hold over Bluetooth

How many simultaneous Bluetooth LE MIDI peripheral connections can one central hold in practice on (a) macOS on
Apple silicon, (b) iPhone/iPad, (c) Android, (d) Chrome's Web MIDI/Web Bluetooth on each? Give documented limits
and measured reports, the connection-interval and latency cost as the count grows, and known failure modes with 8,
16, and 30 devices in one room. Include how BLE MIDI behaves in a crowded 2.4 GHz venue (audience phones, Wi-Fi),
and any workarounds: several hosts each holding a subset, BLE advertising/broadcast without connections, Bluetooth
Mesh, or LE Audio broadcast. Cite sources and separate vendor documentation from anecdote.

## 2. Wi-Fi instead of Bluetooth for a room of devices (run)

For 10 to 40 small embedded devices that only speak WPA2 and UDP (no TCP, no TLS, no DNS), compare ways to deliver
a small state message (under 64 bytes, a few times a minute) plus a shared tempo: UDP multicast on a venue router,
a dedicated travel router, one device acting as access point for the rest, and Ableton Link. Cover multicast
reliability on consumer and venue Wi-Fi (IGMP snooping, client isolation, multicast rate), how laptop orchestras
(PLOrk, SLOrk, L2Ork, LOrkAS) and networked music projects solved this, recommended router models and settings,
and what breaks on captive-portal or enterprise networks. Include Ableton Link's licence terms (GPL versus
proprietary licence) and what they require of firmware that embeds it.

## 3. Bring-your-own onboarding

Design research: best practices for getting a non-technical participant from "I bought a $70 M-VAVE FM-1" to "my
device is running a custom firmware and has joined tonight's ensemble" in under ten minutes. Study how The
Firmware Hub, Groove OS, fm1-base's web installer, M-Flasher, monome, Critter & Guitari Organelle, Teenage
Engineering, Daisy, and the Flipper Zero community handle browser-based flashing (Web MIDI, WebUSB, Web Serial),
pre-flight checks, backups, failure recovery, and going back to stock. What do their install pages say, what goes
wrong most often according to forums and issue trackers, and what would a one-page pre-event checklist for
participants contain? Include browser and OS support gaps (Safari, iOS, Android, ChromeOS, managed school
laptops).

## 4. FM-1 hardware variation and risk across other people's units

Survey every known hardware and firmware variation of the M-VAVE FM-1 and its rebrands (Fame MiniFM, Cuvave,
others): flash chip types and IDs, stock firmware versions (V14, V15, V16) and what changed, bootloader versions,
board revisions, units that custom firmware is reported not to work on, and whether stock presets, calibration,
and the Bluetooth address survive a custom install and a return to stock. Use the M-VAVE forum and community
site, The Firmware Hub knowledge base, M-Flasher's docs and issues, fm1-base and felucca-bsp issues, Reddit, and
Discord summaries. List reported bricks, what caused them, and whether each was recovered. I want to know what I
can and cannot promise someone whose device I am about to flash.

## 5. Existing FM-1 firmwares to reuse (covered)

Catalogue open-source custom firmwares for the M-VAVE FM-1 (start from thefirmwarehub.com/catalog.json,
fwradar.com, and classcompliant.com). For each that has source: licence as stated in its LICENSE file, what it is
built on (fm1-base, Felucca, M-VAVE fm1_open), and whether it contains any of: a multi-operator or DX7-compatible
FM engine, scale/chord/arpeggiator logic, MIDI clock or Ableton Link sync, Wi-Fi or multi-device features,
microtonal tuning, a MIDI filter or quantizer, a reusable menu or parameter-page system. Report measured
polyphony and CPU figures where authors give them. Flag GPL-3.0 code separately from MPL, MIT, and Apache.

## 6. Sound in a room: can a table of FM-1s be heard

What is the acoustic output of the M-VAVE FM-1's built-in speaker (SPL, frequency range, distortion at full
volume), its battery life at full volume, and its headphone/line output level and noise? How have laptop and
phone orchestras handled per-player sound (PLOrk's hemispherical speakers, SLOrk, MoPhO, Stanford and Princeton
papers), and what are cheap ways to give 10 to 30 players localized sound: small battery speakers, a shared
mixer, or the built-in speakers alone? Include any published reasoning on why per-player localized sound matters
for ensemble playing.

## 7. Timing: making many devices land together

For an ensemble of embedded synths receiving harmony changes and tempo over Bluetooth LE MIDI or Wi-Fi, what
timing accuracy is achievable and how? Cover BLE MIDI timestamps and connection-interval jitter, MIDI clock versus
Ableton Link versus NTP-style sync over UDP, scheduling a change ahead of time to land on a downbeat, and measured
results from networked music research (NIME, ICMC, the Link paper, Jamulus, Sonobus). What accuracy do audiences
and players perceive as "together" for chord changes versus rhythmic pulses?

## 8. Prior art: hardware instruments that follow a shared harmony

Find prior work where many instruments follow one shared harmonic state (scale, chord, key) set by a conductor or
host: commercial (Roli, Artiphon Orba, Playtronica, Ableton Push scale modes, Scaler, Suzuki Omnichord, Chordcat),
academic (NIME and ICMC papers on conducted or networked harmony, laptop orchestra pieces with shared pitch sets),
and educational (Orff, classroom ukulele systems, Skoog). For each: how the state is distributed, how players'
input is constrained, and what was learned about participants' sense of agency when "wrong notes are impossible".
I am looking for design lessons for an ensemble of pocket synths with 27 keys.

## 9. Licensing and distribution

I am publishing firmware built on an MPL-2.0 SDK (fm1-base) that can optionally link GPL-3.0 Ableton Link code,
for a device whose maker (M-VAVE) ships a binary SDK under its own terms. Explain what licences I may choose for
my own application code in each configuration, what MPL-2.0 file-level copyleft requires when I distribute a
compiled .fwsc, what linking GPL-3.0 Link changes, whether distributing M-VAVE's stock firmware file for restore
purposes is permitted, and what attribution and source-offer obligations apply when I flash participants' devices
at an event. Not legal advice; cite the licence texts and the projects' own LICENSING files.

## 10. Running it as a recurring event

How do community hardware ensembles and workshops run bring-your-own-device sessions: Algorave, laptop orchestra
open rehearsals, Synth Library and Patch Point workshops, Teenage Engineering and Bastl build nights, Music
Hackspace? Cover pre-event communication, what to have on hand (cables, hubs, spare units, a flashing station),
how long setup takes for N people, loaner devices, accessibility (the FM-1 community's screen reader support),
and how groups handle a participant's device failing mid-event.

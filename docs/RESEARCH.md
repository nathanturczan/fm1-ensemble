# FM-1 custom firmware: research

Gathered 2026-12-25 from the pages and repositories named below. What the device is and how this firmware uses it
is in [FM1-NOTES.md](FM1-NOTES.md); this file is the sources, tools, and open discrepancies. Items marked
(unverified) are a site's own claim that was not checked against the code or a device.

## The three sites first looked at

- **cuvave.com / m-vave.com** (the maker). The product page had no spec text when fetched. The download page lists
  stock firmware "FM-1 Version V16 · 2026_10_21" as a `.fwsc`:
  https://yms-file-store.oss-cn-hongkong.aliyuncs.com/software/firmware/FM-1.fwsc . Forums:
  https://forum.m-vave.com , https://community.m-vave.com/
- **thefirmwarehub.com** (run by zvenson). A catalogue of about 40 open FM-1 firmwares, installed from Chrome or
  Edge over Web MIDI. Also holds the knowledge base (`/kb/`), the rescue tools (`/tools/rescue/`), and a build
  guide (`/lab/docs/guide/`).
- **groove-os.com**. A commercial groovebox firmware for the FM-1, $29 once, not made or endorsed by M-VAVE.
  Installed from the browser in about 3 minutes; restore page at https://www.groove-os.com/restore . No source,
  SDK, or chip details published. Says Bluetooth MIDI works and phone audio can be sampled over Bluetooth.

## Source and SDKs

- **M-VAVE's own**: https://github.com/m-vave/fm1_open (README covers FM1 Open V14). App code GPLv3 with an SDK
  linking exception; the device engine is a binary SDK. Builds on Windows with JieLi toolchain 2.5.3.
- **fm1-base** (Charles Vestal, MPL-2.0): https://github.com/charlesvestal/fm1-base . What this repository builds
  on (`base/`). Host simulator, browser emulator, installer, Bluetooth MIDI, Wi-Fi, Ableton Link. Its proof
  points are CTL-1 (https://github.com/charlesvestal/fm1-ctl, a controller with scales and chords) and Radio
  (https://github.com/charlesvestal/fm1-radio, Wi-Fi).
- **felucca-bsp** (Leo Kuroshita / Hügelton, MPL-2.0): https://github.com/hugelton/felucca-bsp . Board support
  and the update loader under fm1-base.
- **Optimist** (Henri David): https://github.com/w0ts/optimist . Source of fm1-base's own Bluetooth and Wi-Fi
  stacks.
- **dinghy** (zvenson, GPL-3.0): https://github.com/zvenson/dinghy . A minimal starting point.
- **fm1-rust**: https://github.com/fm1-rust/fm1-rust . Rust, embedded-hal.
- **fm1-build**: https://github.com/zvenson/fm1-build . The shared GitHub build workflow that signs releases.
- **Emulators**: https://github.com/simonjohansson/fm1-emulator (QEMU, pi32v2),
  https://joakimeriksson.github.io/fm1-emu/ (browser).
- **Open compiler**: https://github.com/jvitkauskas/pi32v2-llvm . fm1-base can use it natively
  (`toolchain = "open"`), marked an experiment and not tried on an FM-1 as of 2026-11-26.
- Not the FM-1: https://github.com/Vibe-FM-SDK/vibe-fm-sdk is for the VIBE box (Cortex-A53, Linux).

## Flashing and file format

- `.fwsc` is M-VAVE's updater format and every custom firmware uses it: an update loader plus the firmware, with
  an identity string at the start (stock V15 is `FM-1_015`; ours is `FM-1_5700` for dev builds).
- Install paths: a web installer in Chrome or Edge over USB MIDI, or `base/tools/fm1_install.py PACKAGE.fwsc`.
- Update mode: hold OCT- while switching on. With Felucca-family firmware running, hold OCT- and OCT+ for 5
  seconds. m-bootloader: hold PLAY at power-on and choose MIDI MODE.

## Recovery

The hub says the chip's bootloader is in ROM and no firmware can overwrite it (unverified here). Tools it lists:

- M-Flasher (jvitkauskas, MIT; Windows, macOS, Linux): https://github.com/jvitkauskas/m-flasher . Backs up the
  whole 1 MiB flash before writing.
- m-bootloader: https://github.com/jvitkauskas/m-bootloader
- MvaveFM1Unbricker (Quixotic7, MIT; Windows, Linux): https://github.com/Quixotic7/MvaveFM1Unbricker
- FM1 Recovery (SikkenWorks, GPL-3.0): https://github.com/SikkenWorks/FM1recovery
- Melodee `fm1_recover.py` (keremimo, GPL-3.0): https://github.com/keremimo/melodee . Releases up to 1.6.1 refuse
  the newer flash chip.
- FM-1 Transporter (kurogedelic, MIT): https://github.com/kurogedelic/FM-1-transporter . A Seeed XIAO RP2040 wired
  to the USB lines, for when nothing enumerates.
- Bootloader protocol reference: https://github.com/kagaimiq/jl-uboot-tool
- Back to stock: the hub's "Back to official V15", or M-VAVE's V16 `.fwsc` above.

## Discrepancies not resolved

1. The newer flash chip is "UCUN" on Groove OS and "UC25HQ80, ID 0xB36014" on the hub (older: Puya, 0x856014).
2. The hub says V15 is in fm1_open under Apache-2.0; the README read covers V14 under GPLv3.
3. The hub says V16 is not hosted there and dates it 20 Oct 2026; cuvave.com lists it dated 2026_10_21.
4. Polyphony of stock firmware: the hub says V16 has "8 voices at once instead of one".
5. No Discord link was found, though the hub mentions "the FM-1 Discord".

## The scene (overview, December 2026)

- The FM-1 was a plain DX7-style pocket synth until hackers opened it; their work pushed M-VAVE to release an open
  SDK (Hackaday, 2026-11-17).
- Early reworks: "Baud Girl" (virtual analog voices, new UI), then Leo Kuroshita's Felucca (sequencer, several
  instruments, drums). Felucca, Sloop, and x0x disclose AI assistance (The Verge).
- Kinds of firmware: synth emulations (Fred Conte's DCO-2 after the Alpha Juno-2, and DWGS-8000), grooveboxes
  (Bubba Machine), controllers (CTL-1), generative machines (RedtailWorks' eight firmwares), ambient and themed
  pieces, and jokes.
- Porting kits: the SMK-37 port kit gives a board layer and a guide meant to be followed with a coding assistant.
- Scale: FW Radar listed 63 projects by mid-October 2026, up from one in late September; classcompliant.com's
  directory lists 201.
- Criticism: few people make music with them, and the UIs and AI-written text can be clunky.
- Directories: https://fwradar.com/p/m-vave-fm-1/custom-firmware ,
  https://classcompliant.com/firmware/device/m-vave-fm-1/ , https://thesynthsource.com/vibe-coded-firmware/

## Open firmwares with parts worth reusing (survey, 2026-12-25)

Licences were read from each repository's LICENSE file unless noted; the hub's licence field is wrong for several
(RemoteFM1, LOOM-8, ChordCompanion). All are fm1-base apps unless noted.

| What | Where | Licence | Parts |
|---|---|---|---|
| 4-op FM voice, 10 voices | github.com/NickCulbertson/FM1-Mighty-Arp | MPL-2.0 | `app/dsp/engine.c`: float, feedback, 8 algorithms, sine table, second-core split |
| Scale snap, key lights, clock follow | github.com/Quixotic7/RemoteFM1 `firmware/sa/` | MPL-2.0 (repo root is GPL-3.0) | `sa_scale.c` (`sa_snap`, key masks), `sa_arp.c` (24 PPQ, MIDI clock), `sa_bench.c` |
| DX7-compatible 6-op engine | github.com/keremimo/saadet | MPL-2.0 and Apache-2.0 | `fm6_core.c`, `fm6_store.c` (DX7 SysEx); also extracted in RemoteFM1 `third_party/saadet-fm6/` |
| MIDI effects | github.com/Quixotic7/FIZZ | MPL-2.0 | `core/seq/mfx.c` (arp, harmoniser, scaler, chord), `chord.c` |
| Shared beat over Wi-Fi | github.com/Element83-music/fm1-dj3000 | MPL-2.0 | `app/fm1jam.c`: leader/follower beat over UDP broadcast, tested on two units |
| Scales, chords, arp, Bluetooth | github.com/charlesvestal/fm1-ctl | MPL-2.0 | `app/ui.c` (`key_notes`, `scale_note`), `app/engine.c` (clock, arp, euclid) |
| Chord follower logic | github.com/Radio32/ChordCompanion | MIT (`conductor/`) | `cn_harmony.c`: 27 chord types, chord scales, voicings |
| UI framework | github.com/BridgeTech-Agent-Lab/foundation | MPL-2.0 | header-only pages, encoders, persistence, with host tests |
| Microtonal | saadet `microtonal.h`, `scales.h`; github.com/pfkellogg/fm1-classical (MIT) | MPL-2.0 / MIT | per-pitch-class tuning tables |
| Raw MIDI tap with SysEx | github.com/ignis32/midimonitor_fm1 | MPL-2.0 | a patch to fm1-base, not upstream |

CPU figures others measured (audio block 256 frames, 5,805 µs):
- RemoteFM1, float 6-op: 8 voices 47.5 % on one core, 28.3 % on two; 16 voices 93 % and 55 %. "The FPU, not flash,
  is the limit; two cores halve the cost."
- FIZZ, 4-op: 6 voices cost 2,849 µs of the block.
- FM Lab, fixed-point 6-op: 8 voices about 26 %.

Not reusable here: Ableton Link in fm1-base is GPL-3.0-only; DX747's engine is a closed binary; Melodee, dxsloop,
FM Lab, Jangada, JIANT, and Hortator are GPL-3.0. No firmware found implements MTS, Scala, or per-note tuning
SysEx.

## Wi-Fi for a room of 10 to 40 devices (research Nathan ran, 2026-12-25)

Saved as received from an outside research tool; its citation links did not come through, so each claim names its
source in words only. The question was how to deliver a small state message and a shared tempo to devices that
speak only WPA2 and UDP.

**Summary.** Use a dedicated travel router that we control. Send state as unicast or broadcast; use multicast only
if the router converts it to unicast. One device as access point tops out near 10 stations on an ESP32 (fm1-base's
own access point takes four). Ableton Link handles tempo but is dual-licensed, and the licence covers any firmware
that embeds it. No vetted router-model tests were found.

**Why multicast is the weak point.**
- Multicast over Wi-Fi has no per-receiver acknowledgement and goes out at the slowest rate of all connected
  devices. WatchGuard calls it "essentially unreliable"; H3C notes lost packets are never retransmitted.
- Professional access points convert multicast to unicast, using IGMP snooping to find receivers (RFC 9119, Cisco,
  Extreme, WatchGuard). It helps only up to a client count: Arista has a cutoff above which multicast is sent
  again, and Extreme warns of degraded performance with many clients.
- The devices must send IGMP joins or snooping can starve them. No source on how small embedded stacks behave.
- Client isolation, a router setting, stops stations talking to each other and defeats peer-to-peer UDP.

**The four approaches.**

| Approach | For | Against |
|---|---|---|
| Multicast on a venue router | no extra hardware | no control of snooping, rate, isolation, or conversion; guest Wi-Fi often blocks multicast |
| Dedicated travel router | every option is ours; GL.iNet firmware exposes IGMP snooping (v3 default, switchable) | one more thing to carry and to fail |
| One device as access point | no infrastructure | ESP32: up to 10 stations, default 4; a report of poor results sending fast from an AP-mode ESP8266 |
| Ableton Link | shared tempo and phase | needs multicast and UDP port 20808; not over Bluetooth; Ableton says many devices can drop sync |

At under 64 bytes a few times a minute, load is not the problem; per-packet reliability is. Send each state a few
times, or with a sequence number so repeats are ignored (the research tool's own suggestion, unsourced).

**What laptop orchestras did.**
- PLOrk and SLOrk built on local networks and OSC.
- L2Ork (2012): even an industrial Cisco wireless router on an isolated network, with TCP, left some machines
  getting time-critical cues up to a second late; they called wireless "inadequate for any kind of synchronized
  music production" and went wired. 2012 hardware and TCP, so it does not carry over directly to UDP.
- An Italian laptop-orchestra paper kept control data on wireless and audio on wire.
- Nothing found on LOrkAS.

**Router settings with some evidence.** IGMP snooping on (try another IGMP version if multicast misbehaves);
multicast-to-unicast on if offered; client isolation off; on GL.iNet, too high a multicast rate takes bandwidth
from other clients. GL.iNet travel routers (Beryl AX GL-MT3000, Slate AX GL-AXT1800, Mango GL-MT300N-V2) document
the snooping setting; no tests of them with 10 to 40 clients were found.

**Captive portals and enterprise networks.** Guest Wi-Fi often blocks multicast; Link peers behind a VPN are not
discoverable; a captive portal needs a browser login, which a device without TCP cannot do; WPA2-Enterprise needs
802.1X. Our own router avoids all of these.

**Ableton Link's licence.** GPLv2-or-later, or a proprietary licence from Ableton (link-devs@ableton.com). Under
the GPL a firmware that links Link is one combined work, so the source obligations cover the whole image (the
standard reading; Ableton's own wording on firmware was not found). Link needs a C++17 compiler; whether Ableton's
library builds for this chip was not checked. Note: fm1-base ships its own Link implementation, which it marks
GPL-3.0-only.

Two more prompts from the same batch (bring-your-own onboarding, and a catalogue of FM-1 firmwares) came back
unanswered; the catalogue is covered by the survey above.

## Scale Navigator's own pieces this firmware leans on (read 2026-12-25)

**The room (strudel-scalenav 0.10.0, `index.js`).** A room is one Firestore document, `rooms/{roomId}`, in the
`scale-navigator-ensemble` project; an anonymous guest can read it. Fields seen on `la-laptop-orchestra`:
`scaleData` and `chordData` (ids), `scaleInfo` and `chordInfo` (the same in full: root, pitch classes, name,
voicing), `bpm`, `anticipationMs`, `hostName`, `roomName`, `hostId`, `nextScaleData`, `nextChordData`,
`nextAutoChangeAt`, `lastAutoUpdate`, `autoConductorEnabled`, `direction`, `scoreDirection`, `formContour`,
`formGlyphs`, `formPosition`, `formSections`, `pieceName`, `hoverScale`, `hoverChord` and their `Info` twins,
`harmonyPayloadVersion`, `isPrivate`, `slug`, `createdAt`, `updatedAt`. Presence is
`rooms/{roomId}/activeUsers/{uid}` with a `clientType`.

**What strudel-scalenav already solves.** `scaleFromRoom` / `chordFromRoom` turn the document into pitch lists
with quarter tones kept exactly; `twelveKeyProjection` gives the 12-key rule's keys and per-key offsets; the
downbeat hold applies a change `anticipationMs` after it arrives (the first snapshot at once); the helper
vocabulary is `scale.pitch / arp / block / degrees / thirds` and `chord.voicing / closed / thirds`; names follow
`formatScaleName` (the modes of limited transposition show their first two pitch classes, not a root) and
`formatChordName` ("gs_m7-42" becomes "A♭ m7").

**Ensemble Jammer's Bluetooth room (`src/state/bleRoomSource.ts`, `ensembleStateCodec.ts`).** The Dashboard is a
GATT peripheral (service `255b629f-c8d7-40a6-8fa8-0e3136b7551a`, state characteristic
`3741db85-11e1-4ae1-b41f-4ad4c8de46f9`, room name `56230768-94d7-4be9-a989-fc814fde3a3a`); followers are
centrals. The payload is 7 bytes: version, sequence, flags, scale index, chord index (two bytes), BPM, the indices
into the sorted keys of `pressing_scale_dict.json` (57) and `chords_no_supersets.json` (1,368). fm1-base's
central speaks only Bluetooth MIDI, and its Bluetooth MIDI input drops SysEx, which is why this firmware's
message is control changes carrying pitch-class sets.

**Tonalign (`Source/PluginProcessor.cpp`, `ScalesData.json`).** Two sources (Scale, Chord), four corrections
(Corrective, Filter, Stack, Stack White), and Interrupt. Corrective with a scale uses a hand-set `pitch_map` per
scale; checked across all 57, the map is the same for every transposition of a class, so seven 12-entry tables
reproduce it (`CLASS_MAP` in `app/app.c`). "Nearest, ties go down" does not: it disagrees in 24 places, all where
Tonalign sends a note up. Corrective with a chord takes the nearest chord tone, the lowest pitch class on a tie.
Stack anchors at middle C. Tonalign's `research/hotz/PATENT_LESSONS.md` lists three variants not built anywhere
yet: black keys play the chord while white keys play the scale, chord-root anchoring for Stack, and reference
counts for notes that land on the same output (the last is done here).

## Spencer Salazar, "Frequency modulation synthesis: An exploration" (24 December 2026)

https://blog.spencersalazar.com/archive/frequency-modulation-synthesis/ . No code or patch values; the ideas:

- The DX7 computes phase modulation: `y = A sin(2π f t + I sin(2π f_m t))`.
- One pitch is heard when carrier and modulator are in a ratio of small integers; ratios 1 to 3 are rich, past
  about 8 the low harmonics go missing. A fine-tune beside the ratio gives inharmonic tones.
- Control the index, not the depth in Hz (I = depth / f_m), so brightness holds as the ratio changes.
- Every operator has an envelope: on a carrier it is loudness, on a modulator it is brightness over time. The DX7's
  envelopes are four rates and four levels.
- Feedback (an operator modulating itself) broadens the spectrum.
- The DX7 E. PIANO is algorithm 5: three carrier-modulator pairs summed, one modulator with feedback; velocity
  changes brightness.
- History: Chowning at Stanford, the GS1 (1981, four pairs a voice), the DX7 (1983, six operators, 32 algorithms).
- References it gives: Chowning's 1973 JAES paper; Ken Shirriff's DX7 chip reverse engineering (righto.com);
  Dexed (github.com/asb2m10/dexed); Chowning and Bristow, *FM Theory and Applications*; Nelson, *The Sound of
  Innovation*.

## This unit, and how it was first installed (2026-12-25)

- Stock firmware V15 (`FM-1_015`), stock bootloader, flash chip `0xB36014` (the newer part; fm1-base lists it).
- M-Flasher 0.13.0's command line (`find`, `download-mode`, `info`, `backup DIR`, `restart`) switched the stock
  unit into download mode over USB MIDI and read the whole flash with no password prompt on macOS.
- `base/tools/fm1_install.py PACKAGE.fwsc --yes` installed over stock in about a minute; `--info` reports what
  runs. `base/tools/fm1_remote.py` presses keys, turns knobs, and reads the screen and the crash log over USB.
- Build sizes: the image is 131 KB of the 581 KB slot; RAM 38 KB of 96 KB.
- Homebrew on the Mac is an Intel install with no bottles any more, so lima and Docker could not be installed;
  the device build runs in GitHub Actions.

Outside prompts for further research are in [RESEARCH-PROMPTS.md](RESEARCH-PROMPTS.md).

## Sources of rhythm, bass, and chord patterns (research Nathan ran with Perplexity, 2026-12-26)

For the accompaniment (issue #31). Saved as pasted. Nothing here has been checked: not the licences, not the counts,
not the links. Perplexity says it is not legal advice and that it has not read every licence. Nathan's requirement is
that patterns be attested: real rhythms that people play.

No single source covers all three layers per style. The best free fit is probably the MMA library, but it is GPL, which conflicts with MPL-2.0 firmware. The only CC0 sources I found cover drums only, and their provenance is self-declared. This is not legal advice. I have not read the license text of every repo below, and I mark where that matters.

### Free to reuse in MPL-2.0 firmware

These are permissive, with attribution at most. They are all drum-only.

| Source | Format and size | License | Origin |
|---|---|---|---|
| [GrooveSteps drum patterns](https://huggingface.co/datasets/Janady07/groovesteps-drum-patterns) | JSON, 16-step grids of one bar | CC0, self-declared as "standard public-domain grooves"  [huggingface](https://huggingface.co/datasets/Janady07/groovesteps-drum-patterns/raw/main/README.md) | Curated by the GrooveSteps site, not transcribed from a named source |
| [Stickflow drum patterns](https://github.com/jkobti/stickflow-drum-patterns) | MusicXML plus JSON sidecars, grooves, fills and rudiments | The README says both CC0-1.0 and CC BY 4.0, so confirm which applies  [github](https://github.com/jkobti/stickflow-drum-patterns) | Authored for the StickFlow app |
| [Groove MIDI Dataset](https://magenta.withgoogle.com/datasets/groove) | 1,150 MIDI files, 13.6 hours, 18 genres including afrobeat, afrocuban, highlife, latin, neworleans, reggae, funk  [magenta.withgoogle](https://magenta.withgoogle.com/datasets/groove) | CC BY 4.0  [magenta.withgoogle](https://magenta.withgoogle.com/datasets/groove) | Played by 10 drummers (80%+ professional) on a Roland TD-11, with genre labels given by the drummer  [huggingface](https://huggingface.co/datasets/schism-audio/groove-midi-dataset) |
| [El Bongosero](https://repositori-api.upf.edu/api/core/bitstreams/bedeb352-3108-46e7-ab66-fec3ce2bc947/content) | MIDI, 10 genres: Afrobeat, Afrocuban, Bossanova, Disco, Funk, Hiphop, Jazz, Rock, Soul, Electronic, with 100 patterns per genre (16 for Electronic)  [repositori-api.upf](https://repositori-api.upf.edu/api/core/bitstreams/bedeb352-3108-46e7-ab66-fec3ce2bc947/content) | CC BY 4.0  [repositori-api.upf](https://repositori-api.upf.edu/api/core/bitstreams/bedeb352-3108-46e7-ab66-fec3ce2bc947/content) | Crowd-sourced by users |

Groove MIDI is human, expressive playing with swing and velocity, and its genre labels are broad. It is not a clean step grid, so you would quantize it and pick representative bars. A JSON repackaging with 2-bar windows and hits as tick, pitch and velocity also exists, under CC BY 4.0. [github](https://github.com/ShokouP/open-music-engineering-data)

### Usable if you accept copyleft

- **MMA grooves.** Bob van der Poel's text-based library is the best match for your three layers. A pattern is a rhythm-and-chord-relative definition, and tracks are generated separately, covering drums, bass and chord parts. A TypeScript port bundles about 1,987 grooves from its libraries. The library is GPL-2.0-or-later, as stated by the author. Source: [mellowood.ca/mma](https://www.mellowood.ca/mma/) and the [GitHub mirror](https://github.com/infojunkie/mma). The grooves are authored by the MMA author and contributors, not transcribed from recordings. Pulling them into MPL-only firmware would be a problem. A separate GPL data repo, or your own re-expression of the ideas, avoids it. [mellowood](https://www.mellowood.ca/mma/online-docs/html/ref/node1.html)
- **sciurius/mma-grooves.** A small add-on set of grooves (fingerpicking, guitar and jazz ballads, neutral 3/4, 4/4 and 6/8), licensed under Artistic License 2.0 or GPL-2+ at your option. Artistic 2.0 is the friendlier route. [Link](https://github.com/sciurius/mma-grooves). [github](https://github.com/sciurius/mma-grooves)
- **Impro-Visor styles.** Styles are text `.sty` files with bass patterns, drum patterns and chord patterns, plus swing, voicing and bass range settings. The tool is GPL-2.0. Version 3.12 ships styles such as bossa, samba, ballad and rock-triplet, as well as tune-specific styles. Its Style Extractor builds styles from MIDI, and some shipped styles were extracted from ChordPulse output, so their provenance is mixed. Index: [Styles list](https://www.cs.hmc.edu/~keller/jazz/improvisor/Styles.htm). Source: [GitHub, `styles/` folder](https://github.com/Impro-Visor/Impro-Visor). This is the closest format to your design, and I did not count the styles. [cs.hmc](https://www.cs.hmc.edu/~keller/jazz/improvisor/StyleEditorTutorial.pdf)
- **Hydrogen.** Patterns are `.h2pattern` XML and songs are `.h2song`. Hydrogen is GPL-2+. The Song-and-pattern-repository holds community patterns, and the file metadata must carry a license. These are tied to a drumkit's instrument order, so a conversion step is needed. Repo: [Song-and-pattern-repository](https://github.com/hydrogen-music/Song-and-pattern-repository). [hydrogen-music](http://hydrogen-music.org/documentation/manual/manual_en.html)
- **Small GitHub repos.** [openstand](https://github.com/canbmaj7/openstand) has bass, piano and drum styles for swing, ballad, jazz waltz, bossa nova, samba, pop rock, funk, shuffle and reggae, and is AGPL-3.0-or-later, which is strong copyleft. [chordaloopa](https://github.com/mtplr/chordaloopa) has 21 styles with drums, bass and comping in JSON, including bossa nova, samba, reggae, country, latin son and waltz, but I did not see the code license. [github](https://github.com/canbmaj7/openstand)

### Reference only

- **Hal Leonard's 200 and 260 Drum Machine Patterns.** The 260 volume (by Rene-Pierre Bardet, 1987) has 96 pages of original patterns and breaks, many with flams. The contents include Afro-Cuban, blues, boogie, bossa nova and cha-cha. It uses grid notation, which suits your step-grid need. The book is copyrighted. A Hydrogen community member converted the 260 patterns and offered them as CC-BY-SA, and a JSON version exists on GitHub. Whether that conversion had the publisher's permission is unclear, so I would treat both as reference only. [github](https://github.com/hydrogen-music/hydrogen/discussions/2028)
- **Roland CR-78.** It has 34 presets: 17 buttons with an A/B switch. They are Rock 1–4, Disco 1–2, Waltz, Shuffle, Slow Rock, Swing, Fox Trot, Tango, Boogie, Enka, Bossa Nova, Samba, Mambo, Cha-cha, Beguine and Rhumba. Waltz, Shuffle, Slow Rock, Swing and Boogie are triplet-based, 24 steps per bar, rather than 16. Cherry Audio's emulation replicates all 34, but it is commercial. I found no published step-data tables, so you would listen and transcribe on your own. The [owner's manual](https://archive.org/download/RolandCR78ServiceManualEnh/Roland%20CR-78/Manuals/RolandCr-78OwnersManual_enh_text.pdf) lists the rhythm names and fill-in variations. [support.roland](https://support.roland.com/hc/en-us/articles/201934399-CR-78-Technical-Specifications)
- **Casio and Yamaha pattern tables.** Casio's CT-401 bass patterns are 16 ROM addresses per two-bar pattern, with a 5-bit note value and percussion bits, as in [US4184401A](https://patents.google.com/patent/US4184401) . Yamaha's style system uses NTR/NTT tables . These show structure. The CT-401 patent is old and the patents are useful as design references, but I haven't checked whether any pattern data is claimed. Yamaha style files and Band-in-a-Box styles are proprietary formats, and Impro-Visor's FAQ says BIAB's format is unpublished. [cs.hmc](https://www.cs.hmc.edu/~keller/jazz/improvisor/faq.html)
- **Wikipedia rhythm articles.** I did not search these. Wikipedia text is CC BY-SA, so copying notated patterns would bring share-alike obligations. Treat them as references and encode your own.
- **Another weak lead.** [drum-toolkit](https://github.com/caedmon5/drum-toolkit) has 44 MIDI patterns including reggae, bossa nova and samba. I did not see the license. [github](https://github.com/caedmon5/drum-toolkit)

### Clave and bell patterns

Godfried Toussaint's work is the standard reference. It gives clave son as `[x . . x . . x . . . x . x . . .]`, or intervals 3-3-4-2-4 and onsets {0, 3, 6, 10, 12} of 16. The six fundamental 4/4 clave and bell patterns appear in his 2002 analysis, and the Euclidean-algorithm paper covers over forty world-music timelines, such as the Afro-Cuban bell pattern 1221222. The Geometry of Musical Rhythm (2nd ed., Routledge, 2020) has chapters on the clave son, clave rumba, soukous, shiko and more. Gerhard Kubik's oral notation of West and Central African timelines is the main ethnomusicology source. The papers are copyrighted, but the timelines are traditional rhythms, so encoding onset lists yourself with citation is the practical route. Open copies: [Banff paper](https://cgm.cs.mcgill.ca/~godfried/publications/banff.pdf) and the [Distance Geometry paper](https://arxiv.org/pdf/0705.4085.pdf). [arxiv](https://arxiv.org/pdf/0705.4085.pdf)

### Gaps

- **Bass relative to the chord.** MMA and Impro-Visor are the only sources I found with bass written as chord-relative roles. The datasets above are drums only. Real transcribed bass lines per named style would need your own work.
- **Chord-comping rhythms.** Same story. Only MMA and Impro-Visor describe where chord hits fall, and no transcribed-from-recordings set turned up.
- **Named styles.** Of your list, I found nothing documenting merengue, cumbia, highlife (beyond the Groove MIDI genre tag), soca, baião, ska or polka patterns in a free data format. Only openstand names baião, and only as an instrument set, not as published pattern data. [github](https://github.com/canbmaj7/openstand)

## Sources of chord-relative bass patterns and transcribed bass lines (research Nathan ran with Perplexity, 2026-12-26)

A follow-up to the section above, for the accompaniment (issue #31). Saved as pasted. Unchecked: licences, counts, links.

Yes. My earlier "only MMA and Impro-Visor" claim was too narrow. There are a few more, but none is both idiomatic across your style list and clearly free to reuse in MPL-2.0 firmware.

### Chord-relative bass patterns

- **openstand** ([GitHub](https://github.com/canbmaj7/openstand)) is the best fit for your format. Its pattern bass is written as chord degrees: `R`, `3`, `5`, `6`, `5-` (fifth below), `7`, `8` (octave) and `app` (approach to the next chord). Its README lists sixty styles, including Bossa Nova, Samba, Baião, Partido Alto, Choro, Second Line, Latin Jazz, Reggae and Shuffle. It is AGPL-3.0-or-later , so it is reference only for MPL firmware. It is still a ready-made vocabulary: root-on-1, fifth-below on the "and" of 2, and so on. I haven't read the style files to see how well the patterns hold up. [github](https://github.com/canbmaj7/openstand/blob/main/README.md)
- **tonal's walking-bass app** ([page](https://tonaljs.github.io/tonal/apps/walking-bass/)) publishes statistics from FiloBass, not the lines. It gives how often a bass plays each note type, approach and figure, plus common four-note figures as degrees (like R-9-b3-3) and how often each is played before a chord change. That is data you can use as evidence for rules. No transcribed line is included. [tonaljs.github](https://tonaljs.github.io/tonal/apps/walking-bass/)
- **fm1-trio** ([credits](https://github.com/Reytian/fm1-trio/blob/main/CREDITS.md)) is an FM-1 custom-firmware project. Its bass network learned from FiloBass's 48 walking-bass lines, and the same statistics set the approach-note shares of its walking-bass model. It follows the usual teaching: chord tones on strong beats, approach notes into each change, and a pull back to mid-register. It is worth reading, since it targets your hardware. [github](https://github.com/Reytian/fm1-trio/blob/main/CREDITS.md)

### Real transcribed basslines

- **FiloBass.** 48 manually verified transcriptions of professional jazz bassists, over 50,000 note events, with MIDI, MusicXML, and beat, downbeat and chord annotations. The licensing is inconsistent. The arXiv page and the fm1-trio credits say CC BY 4.0. The companion site says it is only for non-commercial research and may not be redistributed, and Hugging Face lists MIT. Treat the data as non-reusable unless the authors clarify. Only jazz walking bass, and no latin, funk or rock. [github](https://github.com/Reytian/fm1-trio/blob/main/CREDITS.md)
- **Steve Gilmore and Ray Brown datasets.** MIDI, audio stems and scores for 17 and 9 tracks, labelled MIT on Hugging Face. They are transcriptions of copyrighted recordings, so the license label doesn't settle the rights. [huggingface](https://huggingface.co/datasets/xavriley/SteveGilmoreAlignedBasslines)
- **MPB Corpus.** CC BY 4.0, 500 Brazilian pieces (samba, choro, baião, bossa nova and others). It records each chord's root and bass pitch class and the chord type, plus melodic rhythm. It's useful for studying slash-bass and harmony habits in Brazilian styles, not for bass rhythms. [transactions.ismir](https://transactions.ismir.net/articles/10.5334/tismir.357)

### Not useful

- **IDMT-SMT-Bass:** 17 bass lines under CC BY-NC-ND 4.0, so no derivatives. [idmt.fraunhofer](https://www.idmt.fraunhofer.de/en/publications/datasets/bass_lines.html)
- **NeuralAcid:** 10,000 chord-conditioned basslines, CC BY 4.0, but generated by a rule-based sequencer. Its own README says it doesn't capture idiomatic genres such as Motown walking bass or reggae one-drop. [huggingface](https://huggingface.co/datasets/intrect/neuralacid-basslines?duplicate=true)
- **UMD-600MB:** a proprietary collection, unlabeled. [data.niaid.nih](https://data.niaid.nih.gov/resources?id=zenodo_14560335)
- **HelgeSverre/basslines:** MIT-licensed step patterns, but electronic genres only: trance, house, drum and bass, UK garage. [github](https://github.com/HelgeSverre/basslines)
- **bossa-nova studies:** four original MIDI studies; I didn't see the license. [github](https://github.com/mizcausevic-dev/bossa-nova)

### Practical conclusion

Your plan to write the bass patterns yourself still holds. The strongest evidence trail is openstand's chord-degree vocabulary for the pattern shapes, and the FiloBass statistics via tonal for walking-bass approach behaviour. I found nothing documenting merengue, cumbia, soca, ska or polka bass lines in a usable open format.

## A review of the pattern format (Perplexity, via Nathan, 2026-12-26)

Saved as pasted. Unchecked.

Keeping the accompaniment contained is the right call, and it makes the later screens cheap. The one thing to settle now is the data format, so the editor screens later only edit data the engine already plays.

### One format for everything

Your chord pattern, `0000100100100000`, is a 16-step rhythm mask. If the bank, the future editor and the isorhythm idea all use that, nothing needs converting later. Three choices keep it flexible:

- **Rhythm and pitch roles stay separate.** The mask says when to play. A second list says which role each hit plays: bottom, third, fifth, approach and so on. This is the same split I suggested for the engine earlier. It also lets one groove drive many harmonies.
- **Variable grid.** Casio's CT-401 stored bass patterns as 16 steps per two bars. The Roland CR-78 used 24-step, triplet-based patterns for its swung rhythms, while its other presets use 16 . Let a pattern declare 12, 16 or 24 steps per bar, or your swing and waltz styles will be awkward. [patents.google](https://patents.google.com/patent/US4184401)
- **Pattern length as data.** Don't hard-code one or two bars.

### Why isorhythm falls out for free

Isorhythm means a rhythm cycle (the talea) and a pitch cycle (the color) of different lengths that drift against each other. If rhythm masks and role lists are separate and each loops at its own length, a 16-step mask with a 5-role list gives you that with no extra machinery. World-music timelines work similarly, as repeating cycles of different lengths. The same source describes Euclidean rhythms, which spread onsets as evenly as possible and generate over forty traditional timelines. That is a cheap generator for the drum editor, so you can offer patterns without storing each one. [arxiv](https://arxiv.org/pdf/0705.4085.pdf)

### Screens

- **Accompaniment page first, as planned.** Style, bass mode, variation and inversion fit on one screen.
- **Drum editor and bass and chord editors later.** The FM-1's community firmware already has sequencer screens to study. One has a 128-step sequencer with probability and ratchets , and another has up to 6-note chords per step . They are UI references, since I haven't checked their code.
- **Your chord and bass patterns in the bank.** The five patterns you've given are already in this format, so the editor can load them.

### The open design question

The agent flagged that the host's message carries no next chord, so the computed bass can't lead into a change. I'd make that a decision early rather than a later patch. Walking-bass generators aim approach notes at the next chord , and Friedland's "target first, then approach" rule depends on it. If the host can send even a one-chord lookahead, the computed mode gets much better. Without it, the line can only wander within the current chord.

## Drum synthesis (2026-12-26)

Read for the accompaniment's drum synth (`app/drums.c`, issue #32). What the sources agree on, and what was taken:

- **A drum is its own small synth.** The classic machines give each drum a circuit of its own, and the FM drum
  tutorials end in the same place: a pitch envelope, a short click, and a real noise source. FM by itself has no
  noise (feedback driven hard is a buzz), which is what the first drums here were and why the snare was poor.
- **Kick.** A sine that falls in pitch over its first moments, with a fast volume decay; the click is a second
  operator modulating it for a few milliseconds ([FM8 kick tutorial](https://adsrsounds.com/fm8-tutorials/kick-synthesis-with-fm8),
  [MusicRadar on drums by other methods](https://www.musicradar.com/how-to/how-to-make-electronic-drum-sounds-using-alternative-synthesis-methods)).
  Taken: a sine at 52 Hz that starts about two octaves up and falls in 12 ms, and a modulator at five times the
  pitch heard for 8 ms.
- **Snare.** Roland's design is two decaying oscillators for the drum's two main modes, slightly out of a whole
  ratio and one bent by a pitch envelope, plus noise that is low-passed, then high-passed and given its own
  envelope, whose level is the "snappy" control ([Sound On Sound, Practical Snare Drum Synthesis](https://www.soundonsound.com/techniques/practical-snare-drum-synthesis);
  a Waldorf manual's account of the TR-909 snare, as the search returned it). Taken: tones at 185 Hz and 1.78 times that with a short
  fall, a body of 55 ms, and noise through a high-pass and a low-pass with a decay of 110 ms, louder than the tones.
- **Hi-hats.** The TR-808's hats, cymbal, and cowbell share six square-wave oscillators at pitches with no common
  harmonics, filtered and enveloped ([Werner, Abel, and Smith, a model of the TR-808 cymbal, ICMC 2014](https://speech.di.uoa.gr/ICMC-SMC-2014/images/VOL_2/1453.pdf);
  [Wikipedia, TR-808](https://en.wikipedia.org/wiki/Roland_TR-808)). The six pitches usually quoted for the 808
  (205.3, 304.4, 369.6, 522.7, 540, and 800 Hz) come from secondary sources and were not checked against the service
  manual; the set 245, 306, 365, 415, 437, and 619 Hz often seen is the TR-606's. Taken: six squares in the 808's
  reported proportions, some noise among them, two high-passes near 8 kHz, a decay of 40 ms closed and 300 ms open,
  and the closed hat stopping the open one.
- **Clap.** Band-passed white noise under an envelope that strikes several times about 10 ms apart, then rings
  ([KVR, the 909 and 808 clap in detail](https://www.kvraudio.com/forum/viewtopic.php?p=8606994);
  [iZotope, the electronic handclap](https://www.izotope.com/en/learn/music-technology-history-the-electronic-handclap)).
  No source gave the 808's band-pass centre; 1.1 kHz here is a choice. Taken: three bursts 10 ms apart and a tail.
- **Cowbell.** Two of the 808's squares (540 and 800 Hz in the usual account) through a band-pass, a sharp first
  strike over a longer tail. **Toms** are kicks higher up with less of a fall. **Rim** and **clave** are short tones
  (the rim's two, with a tick of noise).
- **Code read.** `reference/saadet/firmware/src/eng_noise.c` (MPL-2.0): its xorshift noise and its state-variable
  filter are the ordinary ones, and nothing was copied. `reference/fm1_open/third_party/synth/drum808.c` (MIT, from
  DaisySP and Plaits, inside a GPL-3.0 application): read for technique only; it also uses six square oscillators
  for the metal and resonant filters for the drums' bodies.

Not done here: the bridged-T resonators of the real kick and toms (a sine with envelopes stands in), the 808's
separate band-pass paths for the hats, a cymbal. Nothing has been judged by ear yet; every number above is a
starting point, kept in one table (`dr_par` in `app/drums.c`: tune, decay, tone, snap, level) so a drum page can
turn them (issue #33).

## FM drums (research Nathan ran with Perplexity, 2026-12-26)

Saved as pasted. Unchecked. Its "20 shared voices" is the stock firmware's count: this firmware has eight FM voices,
and its drums take none of them.

The best FM drums treat each drum as its own small synth: a pitch envelope, a short click, and a dedicated noise source. Plain FM patches rarely sound good for snares and hats. Most of the better FM-1 firmware also skips pure FM for hats and cymbals.

### Per-drum recipes

- **Kick.** Use one sine carrier at a low frequency with a fast volume decay and a pitch envelope with a very short decay and a large amount. Add a second operator as a modulator with its own very short envelope (5–20 ms). That modulator is the click, and low ratios thump while high ratios crack. A common starting point is a fixed frequency of 49–60 Hz and a pitch envelope of around +24 semitones over 35 ms. [edu.garnishmusicproduction](https://edu.garnishmusicproduction.com/ableton-advanced-fm-making-fm-drum-sounds/)
- **Snare.** It needs a body and a noise part. Detune the modulator off a whole-number ratio so the harmonics become inharmonic and metallic, then put noise underneath with a fast decay. In most snares the noise should be louder than the tone. [edu.garnishmusicproduction](https://edu.garnishmusicproduction.com/ableton-advanced-fm-making-fm-drum-sounds/)
- **Hi-hat.** It is mostly noise, so use a very short decay and a high-pass around 5 kHz, with decays of 35–90 ms. On a chip with feedback, max feedback on a modulator makes the noise. Closed hats are a short noise burst with filtering, open hats are the same with a longer decay. [theghostproduction](https://theghostproduction.com/fm-synthesis-operator-sound-thin/)
- **Toms, cowbell and bells.** Toms are kicks at higher pitches with a shorter pitch drop. A cowbell uses two modulators at inharmonic ratios and no pitch envelope. [edu.garnishmusicproduction](https://edu.garnishmusicproduction.com/ableton-advanced-fm-making-fm-drum-sounds/)

### Where pure FM falls short

Feedback is the FM way to get noise. It morphs a sine into a saw, and past a point it becomes noise. That noise is usable but unfiltered, which is why even FM-focused designs add a noise source. The FM-1 firmwares reflect this. Melodee's 909 kick, snare, toms, rim and clap use circuit models, while its hats, crash and ride are metallic oscillator and noise approximations. ReplicantFM1 uses sampled hats. Its own FM kit is two-operator FM drums with noise. [cs.uwaterloo](https://cs.uwaterloo.ca/~plragde/flane/TM8C/Dub_techno_with_the_FM_Synth.html)

### Recommendation for your engine

1. Build each drum as a dedicated voice type: a kick (sine, pitch envelope, click), a noise-plus-tone snare, and a filtered-noise hat. Use FM only for the parts it does well, which are the kick click, tonal bodies, toms and bells.
2. Give each drum a few exposed controls: tuning, decay, tone and snappy/attack. These match the controls in existing FM-1 firmware. [githot](https://githot.net/projects/keremimo/melodee)
3. Add small variations per hit through velocity, to avoid the machine-gun effect. Tempo-synced modulation and A/B kit morphing are two ideas existing firmware uses. [github](https://github.com/andrewrasta/GammaWave-FM1)
4. Reuse existing GPL code as a reference. Felucca has a DRUM engine, and 9W9 models the 909. The kick models KICK W and KICK P exist in other firmware. If your own firmware is MPL-2.0, check the license before copying anything, since these projects are GPL-3.0. [github](https://github.com/DanimanX/ReplicantFM1)

My own caution is about your voice budget. Each drum voice costs from the FM-1's 20 shared voices , so a dedicated noise-based hat is cheaper than layering several FM operators.

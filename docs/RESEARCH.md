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

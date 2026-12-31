# Scale Navigator Ensemble: firmware for the M-VAVE FM-1

<p>
  <img src="docs/img/title.png" width="240" alt="Title screen: the Scale Navigator mark">
  <img src="docs/img/harmony.png" width="240" alt="Harmony view, following an ensemble in A♭ diatonic">
  <img src="docs/img/harmony_poly.png" width="240" alt="Harmony view with accompaniment playing, a polyrhythm, and a bar of seven beats">
</p>

Made for the LA Laptop Orchestra. An FM-1 that follows a Scale Navigator ensemble: a host sends the scale, the
chord, and the tempo, and the 27 keys map onto them as they change. Underneath is a six-operator FM synth that plays
DX7 sounds, with an arpeggiator, a filter, effects, and pages for shaping a sound, and beside your playing an accompaniment of
bass, chords, and drums that works every note out from the ensemble's harmony at its tempo. Built on
[fm1-base](https://github.com/charlesvestal/fm1-base) (`base/`, a submodule).

> **The synth engine and the sounds are not Nathan Turczan's work.** The six-operator FM engine is **FM6, by Kerem Kilic
> (Ellic Studio)**, from [saadet](https://github.com/keremimo/saadet), and **all sixteen built-in sounds are Kerem Kilic's too**. Who made
> everything else is under [Who made what](#who-made-what).

**[The manual (PDF)](docs/Scale-Navigator-Ensemble-Manual.pdf)** has every screen, button, and knob. This page is
the short version, and the notes for working on the firmware.

The latest release is v0.6.0. Since v0.5.1 it adds pattern pages for your own drum, bass, and chord patterns and a
chain of them, the key modes DEGREES, THIRDS, VOICING (the chord as the host holds it), BLOCK, and RHYTHMICON, the
RESULTANT style (Schillinger's resultants, computed from a ratio), bars with a half beat (5/8 to 17/8), an arp
pattern of your own and an arp over the harmony with nothing held, pressure to brightness, bend to 24 semitones,
DX7 banks at the MIDI jack, a shorter settings list with ADVANCED, and a bridge that runs in the browser.

<p>
  <img src="docs/img/home.png" width="180" alt="Home screen">
  <img src="docs/img/accompaniment.png" width="180" alt="Accompaniment page">
  <img src="docs/img/envelope.png" width="180" alt="Envelope, drawn as its shape">
  <img src="docs/img/filter.png" width="180" alt="Filter page">
  <img src="docs/img/drums.png" width="180" alt="Drums page">
</p>

## Panel

The firmware follows the words printed on the FM-1 wherever it can.

<img src="docs/img/panel.svg" width="860" alt="A diagram of the FM-1's panel and what each control does in this firmware">

## Install it on your FM-1

Installing replaces the FM-1's firmware; M-VAVE's own can be put back the same way (the manual's chapter 3, and
`docs/RESEARCH.md` for the recovery paths).

**In a browser:** open the [install page](https://www.nathanturczan.com/fm1-ensemble/install/) in Chrome or Edge
on a computer, plug the FM-1 in with a USB-C cable, switch it on, and follow the page. Nothing else is needed.

**From a terminal:** you need Python 3 and git.

    git clone --recursive https://github.com/nathanturczan/fm1-ensemble
    cd fm1-ensemble
    python3 -m pip install -r requirements.txt

1. Download `ensemble.fwsc` from the [latest release](https://github.com/nathanturczan/fm1-ensemble/releases/latest).
2. Plug the FM-1 in and switch it on, then: `python3 base/tools/fm1_install.py ensemble.fwsc`

## Follow an ensemble

The FM-1 has no internet of its own, so the harmony is carried to it, in one of these ways.

**FM-1 Helper, on a Mac.** Download `FM-1-Helper.dmg` from the [latest release](https://github.com/nathanturczan/fm1-ensemble/releases/latest), open it, and choose an ensemble from its menu in the menu bar. It feeds every FM-1 plugged into the Mac, goes on over Bluetooth when one is unplugged, and over Wi-Fi to those on the same network (the [install page](https://www.nathanturczan.com/fm1-ensemble/install/#wifi) puts an FM-1 on it). The Mac has to stay on.

**In a browser:** open the [bridge page](https://www.nathanturczan.com/fm1-ensemble/bridge/) in Chrome or Edge on the computer the FM-1s are connected to, and press Follow. Nothing to install; keep the page open and in view while you play.

**The bridge, on a computer.** Make an ensemble in the Scale Navigator Dashboard (or use one that exists), then
follow it by its name:

    python3 tools/room_bridge.py "My Ensemble"           # every FM-1 plugged into this computer
    python3 tools/room_bridge.py --ble "My Ensemble"     # and every FM-1 in Bluetooth range (pip install bleak)
    python3 tools/room_bridge.py --auto --udp            # the cable, Bluetooth when one is taken off it, and Wi-Fi

The bridge reads the ensemble as a guest, once a second, and passes its scale, chord, tempo, and name on for as long
as it runs. It remembers the ensemble, and SEL on the FM-1 lists the others anyone may join. Whatever hosts the
ensemble leads this way: with the Dashboard's plugin hosting one inside Ableton Live, pressing play in Live has moved
an FM-1 through a piece's scales and chords, quarter tones included, about a second behind.

**The Dashboard's iPhone app, with no computer.** An FM-1 control on the app's Ensemble tab sends what the phone
shows straight to the FM-1s near it over Bluetooth, with no ensemble needed. It has driven an FM-1 from an iPhone,
and it is on the Dashboard's branch `fm1-bluetooth`
([scale-navigator-dashboard#486](https://github.com/nathanturczan/scale-navigator-dashboard/issues/486)), not in the
App Store's version yet. The app must stay in front with the screen on, and it does not answer SEL's list.

**Anything that sends the message.** It is MIDI on channel 16: [docs/PROTOCOL.md](docs/PROTOCOL.md).

One leader at a time: two senders overwrite each other every few seconds. LISTEN TO, in settings, takes
the harmony from USB, Bluetooth, or the TRS jack alone, or from none. The corner of the screen says how the harmony
is arriving (USB, BLE, or TRS), LOST when nothing has arrived for 15 seconds, and SOLO when nothing has since
switch-on (it then plays in C diatonic).

## A short tour

<img src="docs/img/harmony_name.png" width="200" align="right" alt="Harmony view with the chord G13♭9 over an octatonic scale">

- **Play in the harmony.** On harmony view K1 chooses the scale or the chord, K2 what happens to a key outside
  it (CORRECTIVE, FILTER, STACK, and five more), and K3 whether held notes move with the harmony. The chord's name is large, with its notes
  under it. The keyboard on the screen shows which note every key will sound.
- **Sounds.** PRESET chooses among sixteen FM sounds and your own, in 128 places: DX7 banks and voices sent as SysEx
  over USB or Bluetooth (`tools/dx7_bank.py BANK.syx`), and sounds kept with SAVE held. ENV, LFO, FX (a filter with
  drive), and EDIT (every value of the DX7 voice, on the labelled black keys, with MONO and POLY) shape the loaded
  one. FX also has a chorus, a delay that follows the tempo, and a reverb, each switched on by itself.
- **Accompaniment.** PLAY starts and stops it. SEQ opens its page: thirteen styles, RESULTANT (a rhythm made from two or three numbers), and 58 more beats taken from drummers' playing (Google's Groove MIDI Dataset), then chords' rhythm, and bass line, which may be the style's own, a walking bass worked out every bar, one of a bank, or one of twenty
  four-bar lines kept only as a rhythm and a shape. The lowest twelve keys choose the chord's bottom note. REC is a
  fill-in.
- **Step sequencer.** SEQ twice: sixteen patterns of up to sixteen steps on your own sound, entered with REC and
  the keys, run by PLAY in step with accompaniment. Each step is mapped to the harmony as it plays, so a pattern
  follows the ensemble.
- **Melody maker.** Home screen's last entry: the openings of thirty-two Gregorian chants, played with PLAY in whatever
  scale the ensemble is in. K1 moves the note the melody rests on, so one chant is heard from every note of a scale.
  Held notes, accents, and ornaments follow the singers' signs in the sources.
- **Quantize.** Off, drummers' beats keep the drummers' own timing and chants the rhythm they are sung in; on, every note
  is on the grid (settings).
- **Polyrhythm and bar length.** With PLAY held, K3 puts the bar on another grid (1/2 to 2/1): the bar keeps its length,
  its beats become more or fewer and stay even, and each plays the nearest beat of the pattern. PRESET with PLAY held
  chooses the older way instead, SNAPPED, which moves every hit to the nearest step and swings unevenly. SELECT
  changes the bar's length in beats. Each is over everything or over drums, drums and chords, or bass
  alone.
- **Everything else.** HOME, from harmony view, lists every place: the sounds by name, drums (eleven, each
  with its tune, decay, tone, and snap), and settings.
- **Quarter tones.** A host's scale with pitches between the keys sits on its twelve keys with those keys bent, for
  the keys, arp, and accompaniment; the screen names them with the four standard quarter-tone signs
  ([the message](docs/PROTOCOL.md#bent-keys-quarter-tones-and-other-tunings)). The bridge sends them, and so does
  the iPhone app on its branch; notes passed on to MIDI out stay plain.
- **Starting over.** RESET EVERYTHING is under ADVANCED in settings (GLO, SELECT to ADVANCED, SEL): K1 to YES, then SEL. HOME held while
  switching on does the same.

What is not there yet (a beat and a time signature from the ensemble itself, which today only the bridge's `--clock` and `--own-beat` supply; keeping a shaped sound) is the manual's chapter 15 and the [issues](https://github.com/nathanturczan/fm1-ensemble/issues).

<br clear="right">

## Working on it

    ./test.sh                 # build the host simulator and run the checks
    ./build.sh                # app/build/ensemble.fwsc (JieLi toolchain in a container: base/README.md)
    tools/snstate.py send a_acoustic 2,5,9,0 --bpm 96
    tools/screens.py          # docs/img/*.png: every screen, from the simulator
    python3 docs/manual/panel.py   # docs/img/panel.svg and mark.svg
    tools/manual.sh           # docs/Scale-Navigator-Ensemble-Manual.pdf, from docs/manual/

Every push is built by GitHub Actions, which keeps the `.fwsc` as the run's artifact.

- `app/` the firmware (`app.c`, `app.h`, `fm1.toml`), its simulator checks in `app/tests/`; `app/accomp/` accompaniment's engine, styles, and checks; `app/drums.c` its drum synth; `app/filter.c` the player's filter; `app/fx.c` effects;
  `app/clock.h` the beat; `app/sa/` and `app/third_party/` the FM voice
- `tools/snstate.py` sends a state from a computer (or prints it for the simulator); `tools/room_bridge.py`
  follows a Scale Navigator room and passes its state on; `tools/dx7_bank.py` sends DX7 voices;
  `tools/bass_contours.py` counts bass figures in a folder of MIDI files; `tools/grooves.py` makes the drummers' beats
  from the Groove MIDI Dataset, and `tools/chants.py` the chants from GregoBaseCorpus
- `docs/manual/` the manual's source; `docs/PROTOCOL.md` the message; `docs/FM1-NOTES.md` what is known about the
  device; `docs/RESEARCH.md` sources
- Ideas and open work are [issues](https://github.com/nathanturczan/fm1-ensemble/issues)

When a page of the firmware changes, run `tools/screens.py` and `tools/manual.sh` again, and change the manual's
text in `docs/manual/manual.html`: the manual is the one place the controls are written down.

## Who made what

Not Nathan Turczan's work, and used under its makers' licences:

| Part | Made by | Licence |
|---|---|---|
| The FM synth engine (FM6) | Kerem Kilic (Ellic Studio), in [saadet](https://github.com/keremimo/saadet), with portions by Leo Kuroshita (Hügelton Instruments) | MPL-2.0 |
| The DX7 synthesis inside it (MSFA) | Google (Raph Levien), Pascal Gauthier (Dexed), and Jean Pierre Cimalando | Apache-2.0 |
| The sixteen built-in sounds, TINE EP to TUBULAR | Kerem Kilic, unchanged from saadet | MPL-2.0 |
| The instrument around the engine (`app/sa/`): voices, mono and poly, the engine's fit to the FM-1 | [RemoteFM1](https://github.com/Quixotic7/RemoteFM1) by Quixotic7 and contributors, with changes made here | MPL-2.0 |
| The platform (`base/`): device support, installer, simulator | [fm1-base](https://github.com/charlesvestal/fm1-base) by Charles Vestal, on [felucca-bsp](https://github.com/hugelton/felucca-bsp) by Leo Kuroshita, whose Felucca it grew from | MPL-2.0 |
| Bluetooth and Wi-Fi (in `base/`) | Henri David, from [Optimist](https://github.com/w0ts/optimist) | MPL-2.0 |
| The 58 beats after RESULTANT, ROCK 2 to FREVO (drums only), and 634 fills | Adapted from the [Groove MIDI Dataset](https://magenta.withgoogle.com/datasets/groove), Google LLC: played by ten drummers; collected by Jon Gillick, Adam Roberts, Jesse Engel, Douglas Eck, and David Bamman. Changed: two bars taken from each beat, each fill whole, fewer drums; with QUANTIZE ON, on the grid at three loudness levels | [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) |
| The transcriptions of the thirty-two chants | [GregoBase](https://gregobase.selapa.net), by way of [GregoBaseCorpus](https://github.com/bacor/gregobasecorpus) by Bas Cornelissen | CC0-1.0 |
| The letters on the screen | Barlow (The Barlow Project Authors) and Terminus (Dimitar Toshkov Zhekov) | OFL-1.1 |
| The reverb's arrangement | Freeverb, by Jezar at Dreampoint | public domain |
| The filter's method | Andrew Simper's published design; the code is written here | |
| The bridge page's connection to an ensemble | Google's Firebase SDK | Apache-2.0 |

fm1-base's own list of everyone behind it is [`base/CREDITS.md`](https://github.com/charlesvestal/fm1-base/blob/main/CREDITS.md).
RHYTHMICON follows an instrument by Henry Cowell and Leon Theremin, and RESULTANT a method of Joseph Schillinger's.
The rhythm and shape of the twenty SHAPE bass lines come from a commercial MIDI pack; the notes are worked out here.

Made for this firmware: following an ensemble, the key modes and screens, the accompaniment and its drum synth, the
arpeggiator, the step sequencer, and the filter and effects code.

## The sound

A DX7-compatible six-operator FM voice, twelve notes at once (shared by your playing, bass, and chords when
accompaniment runs; a voice is given up before the processor runs out of time): saadet's FM6 (Kerem Kilic, Ellic Studio; MSFA's synthesis by Google, Pascal Gauthier, and
Jean Pierre Cimalando), as RemoteFM1 packaged it for fm1-base. Sources, licences, and changes:
`app/third_party/saadet-fm6/PROVENANCE.md`. Drums are a small synth of their own beside it
(`app/drums.c`; docs/RESEARCH.md, "Drum synthesis"), and filter over your part and effects are the firmware's
(`app/filter.c`, `app/fx.c`; reverb's arrangement is Freeverb's, which is public domain). No DX7 voices of Yamaha's are in this repository.

The screen is greys and white; the only colour is Scale Navigator's root colours and the four knobs'. The root
colours are the Dashboard's own twelve
([scale-navigator-dashboard#487](https://github.com/nathanturczan/scale-navigator-dashboard/issues/487)), and K4 on
harmony view deepens them for the FM-1's screen. The scale is
its polygon (the shape of its class, in its root's colour), each note of the chord is in its own colour, and notes
are spelled by the scale, with real flat and sharp signs: in the names a host sends too, which travel as plain
letters (`Bb m7b5`) and are drawn as B♭ m7♭5 (`app/names.h` has the rule).

## Licence

[MPL-2.0](LICENSE). The FM engine and its wrapper are other people's work under MPL-2.0 and Apache-2.0
(`app/third_party/saadet-fm6/PROVENANCE.md`); fm1-base has its own licences in `base/`. Every notice and licence text goes with each release as
[`LICENCES.txt`](docs/LICENCES.txt) (`tools/licences.py` writes it). Not made or endorsed by
M-VAVE.

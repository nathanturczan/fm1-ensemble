# Scale Navigator Ensemble: firmware for the M-VAVE FM-1

Made for the LA Laptop Orchestra. An FM-1 that follows a Scale Navigator ensemble: a host sends the scale, chord, and tempo, and the 27 keys map onto
them. Underneath is a six-operator FM synth with an arpeggiator, and an accompaniment (a bass, chords, and drums) that
plays in the ensemble's harmony at its tempo. Built on [fm1-base](https://github.com/charlesvestal/fm1-base) (`base/`, a submodule).

The accompaniment is on the branch `parts` and is not in a release yet: the latest release (v0.3.0) has the synth,
the arp, and the ensemble following without it. To try the branch, take `ensemble-fwsc` from one of its
[builds](https://github.com/nathanturczan/fm1-ensemble/actions) in place of the release's file.

- `app/` the firmware (`app.c`, `app.h`, `fm1.toml`), its simulator checks in `app/tests/`; `app/accomp/` the
  accompaniment's engine, styles, and checks; `app/drums.c` its drum synth; `app/filter.c` the player's filter; `app/clock.h` the beat
- `tools/snstate.py` sends a state from a computer (or prints it for the simulator); `tools/room_bridge.py`
  follows a Scale Navigator room and passes its state on
- `docs/PROTOCOL.md` the message; `docs/FM1-NOTES.md` what is known about the device; `docs/RESEARCH.md` sources
- Ideas and open work are [issues](https://github.com/nathanturczan/fm1-ensemble/issues)

## Install it on your FM-1 and follow your own ensemble

You need a computer with Python 3 and git, and a USB-C cable. Installing replaces the FM-1's firmware; M-VAVE's own
can be put back the same way (docs/RESEARCH.md has the recovery paths, and M-Flasher can read a backup first).

    git clone --recursive https://github.com/nathanturczan/fm1-ensemble
    cd fm1-ensemble
    python3 -m pip install -r requirements.txt

1. Download `ensemble.fwsc` from the [latest release](https://github.com/nathanturczan/fm1-ensemble/releases/latest).
2. Plug the FM-1 in and switch it on, then: `python3 base/tools/fm1_install.py ensemble.fwsc`
3. Make an ensemble in the Scale Navigator Dashboard (or use one that exists), then follow it by its name:
   `python3 tools/room_bridge.py "My Ensemble"`

The bridge reads the ensemble as a guest and passes its scale, chord, tempo, and name to every FM-1 plugged into
that computer, for as long as it runs. To follow a different ensemble, press SEL on the FM-1: it lists the
ensembles anyone may join (the ones Ensemble Jammer's lobby lists), SELECT moves through them, and SEL again follows
the one chosen. The bridge remembers it, so `python3 tools/room_bridge.py` alone follows it next time. The FM-1's
screen shows the ensemble's name at the top, and beside it how the harmony arrives (USB, BLE, or TRS); LOST means
nothing has arrived for 15 seconds; SOLO, nothing since it was switched on (it plays in C diatonic).

Without the cable: `python3 tools/room_bridge.py --ble` (needs `pip install bleak`) finds every FM-1 in Bluetooth
range and feeds it the same way, SEL's list included. The FM-1's Bluetooth must be on (REC held a second toggles
it) and not connected to another computer or phone.

## Working on it

    ./test.sh                 # build the host simulator and run the checks
    ./build.sh                # app/build/ensemble.fwsc (JieLi toolchain in a container: base/README.md)
    tools/snstate.py send a_acoustic 2,5,9,0 --bpm 96

Every push is built by GitHub Actions, which keeps the `.fwsc` as the run's artifact.

## On the FM-1

The keys go through Tonalign's mapping (ported from `Tonalign/Source/PluginProcessor.cpp`), and so do notes
arriving over MIDI, which are sounded and passed on to USB and Bluetooth.

| Control | What it does |
|---|---|
| K1 | Source: SCALE or CHORD (the chord when the host has sent one) |
| K2 | Mode: CORRECTIVE (a wrong note moves to the nearest right one), FILTER (wrong notes are silent), STACK (consecutive keys are consecutive notes of the set, from middle C), STACK WHITE (the white keys are the degrees, the black keys silent) |
| K3 | Interrupt: held notes move when the harmony changes, or stay until released |
| K4 | The chord shown as its notes, or as the host's name for it |
| PRESET | The sound: sixteen built-in voices (TINE EP, BRASS SECT, SOLID BASS, BELLS, ...), then your own DX7 bank if you sent one, then the DX7's INIT VOICE |
| ALGO | The loaded voice's algorithm, 1 to 32 (until the next PRESET) |
| SEL | The ensembles to choose from: SELECT moves, SEL follows, HOME leaves |
| ENV | A page for the loaded sound's loudness over time, drawn as its shape: K1 attack, K2 decay, K3 sustain, K4 release, each in its own colour (0 is the sound as made, the thin line under the shape) |
| LFO | K1 speed, K2 delay, K3 vibrato depth, K4 tremolo depth, drawn as the wave |
| FX | The filter's page, over your own sound: K1 cutoff (all the way up it is OPEN: no filter), K2 resonance, K3 how far the filter's envelope moves the cutoff at each note, K4 drive (a soft saturation before the filter). SELECT turns to K1 key tracking, and K2 and K3 the envelope's attack and decay. PRESET starts it afresh with the rest of the shaping. (FX is printed for effects: the page moves when there are some) |
| EDIT | As the panel prints it over the black keys, which then choose and do not sound: OP1 to OP6 (K1 level, K2 ratio, K3 fine, K4 detune; SELECT turns to the operator's envelope, then its velocity, key rate, LFO reach, and fixed pitch), PIT (K1 transpose, K2 glide), GLO (K1 brightness, K2 feedback, K3 the modulators' ratio, K4 detune between the carriers), MONO (one voice, the last key, overlapping notes joined), POLY (eight voices) |
| HOME | From any page: back to the harmony view (the page's own button again does the same). From the harmony view: the [home screen](#the-home-screen). PRESET starts a sound's shaping afresh: a shaped sound is not kept yet |
| GLO | The settings: SELECT the row, K1 its value (Bluetooth, the accompaniment's level, the drums' level, MONO or POLY, the arp's rate and range). In EDIT: the GLO section |
| ARP | The held keys one at a time at the host's tempo. Again: LATCH (the notes go on with the keys let go, and follow the harmony; a key with none held starts a new set). Again: off. Held: K1 the rate (1/4 to 1/32), K2 the range (1 to 3 octaves) |
| PLAY | The accompaniment starts and stops ([below](#the-accompaniment)). Held: K1 its level, K2 the bass's octave, K3 a polyrhythm, K4 what the polyrhythm is over, SELECT the bar's length in beats, ALGO what has that length |
| SEQ | The accompaniment's page: the style and everything else about it. SEQ again, or HOME, leaves. (SEQ is printed for a sequencer: the page moves when there is one) |
| REC | While the accompaniment plays: a fill-in. (REC will be the recorder's button when there is one, and the fill-in will move) |
| OCT- / OCT+ | The octave |
| SAVE | Keeps the settings now (they also keep themselves three seconds after the last change) |
| REC, held a second | Bluetooth off or on (while the accompaniment is stopped) |

## The home screen

HOME, from the harmony view, lists every place the firmware has, with the printed button that goes straight to each:
HARMONY (the view it starts in: the scale, the chord, and the keys), ACCOMPANIMENT, SOUNDS (every sound by name,
taken as SELECT reaches it), SOUND DESIGN (EDIT, ENVELOPE, LFO, and FILTER, listed), ENSEMBLES, DRUMS, and SETTINGS. SELECT moves, SEL opens, and HOME goes
back. SEQUENCER and MELODY MAKER are listed and do not open: they are not built.

On the DRUMS page SELECT, or a white key from the left, chooses a drum and plays it; K1 is its tune, K2 its decay,
K3 its tone, K4 its snap, ALGO its level, and PRESET makes it as it was made. The drums are kept with the settings.

At switch-on the Scale Navigator mark shows for a moment; anything touched ends it.

## The accompaniment

PLAY starts a bass, chords, and drums in the ensemble's chord and scale, at its tempo, and PLAY again stops them. The
bass and the chords have FM sounds of their own, which a change of style leaves alone; your own sound stays as it is. Nothing here is a recording: every
note is worked out from the harmony of the moment, so it follows the ensemble wherever it goes.

**The bottom note.** While it plays, the lowest octave of keys does not sound. A key there chooses the chord's
bottom note (the inversion) where the key is, so a higher key gives a higher chord, and the bass stands on it. The
same key again gives the root back.

**SEQ opens its page**, where each line is named by the knob that sets it:

| On SEQ's page | What it sets |
|---|---|
| SELECT | The style, at once, from its first bar (its drums, and its chord rhythm and bass line where those are left the style's own; the sounds, the bottom note, and the keys stay): ROCK, BOSSA NOVA, WALTZ, SWING, DANCE, POPS, DISCO, 16 BEAT, SLOW ROCK (12/8), SAMBA, TANGO, BEGUINE, LATIN SWING |
| K1 | The chords' rhythm: the style's own, or one of a few written on a grid (SON CLAVE, EVERY BEAT, BEATS 2 AND 4, and others) |
| K2 | The bass line, chosen apart from the style. The style's own; WALK, a walking bass worked out afresh every bar; a bank (ROOT, ROOT FIFTH, EIGHTHS, TUMBAO, ONE DROP, BOOGIE, and more); then twenty four-bar DROP lines, each a rhythm and a shape (same note, up, down) whose notes the harmony decides. A quick turn moves three at a time, and the list stops at its ends. A line written for another grid does not fit the style, and the page says the style's own is playing |
| K3 | How chromatic the bass may be: the style's own, OFF, LIGHT, FULL |
| ALGO | What a DROP line's step up or down is: MIXED (a chord tone on a beat, a scale step between beats), CHORD, SCALE |
| K4 | What PRESET sets on this page: the bass's sound, the chords' sound, or the drums' level |
| PRESET | That: a sound from all the sounds PRESET has, or the drums' level beside the bass and chords |

**With PLAY held**, on any page: K1 is the accompaniment's level beside your playing, and K2 the bass's octave.
K3 is a polyrhythm, and K4 what it is over. A polyrhythm puts the bar on another grid, slower to faster: 1/2, 2/3,
3/4, 4/5, 7/8, 1/1 (none), 8/7, 5/4, 4/3, 3/2, 5/3, 7/4, 2/1. The bar keeps its length and its downbeat; at 3/2 its
four beats become six, and every hit of the drums, the chords, and the bass moves to the nearest step of the new
grid (hits that meet on one step sound once). It is over everything unless K4 narrows it (ALL+ARP, where the arp and
PLAY's light go on the new beat too; or only the DRUMS, the DRUMS and CHORDS, or the BASS, the rest staying on the
plain grid). A change waits for the next bar, where everything starts its pattern again together. The harmony view
shows a polyrhythm beside the tempo (x5/4, and what it is over when that is not everything), playing or not.

**With PLAY held, SELECT is the bar's length** in beats: the style's own, then 2 to 9 (the style's beats, so a waltz
or a 12/8 style counts in its own). A shorter bar leaves off the end of the pattern; a longer one goes on from the
bar's start, so ROCK at 5 is its bar and its first beat again, and at 7 its bar and its first three beats. Beat 1
always starts the pattern, the fill-in and each bar of a four-bar bass line follow the same rule, and PLAY's light
stays on longer for beat 1. **ALGO, with PLAY held, is what has that length**: ALL (the metre simply changes), or
only the DRUMS, the DRUMS and CHORDS, or the BASS, which then go round at their own length against the rest at the
style's (a polymetre: drums in 7 against 4 meet again every 28 beats). A change waits for the next bar line, where
everything starts together; a style change keeps it; it goes with a polyrhythm, each layer's bar snapped to the new
grid; the arp is left alone. The harmony view shows it beside the tempo (7 BEATS), and it is kept with the settings.

**REC plays a fill-in** on the drums for the rest of the bar, and the style's own drums come back on the next
downbeat. Pressed in a bar's last beat, the fill takes the whole next bar. A style has one or two, in turn.
The bass and the chords play a fill of their own with it, in place of their patterns (and of a bass line or chord
rhythm you chose): under the toms the bass runs down the scale in sixteenths to the next bar's bottom note while the
chord holds; under a snare roll it climbs in eighths and the chords rest, then push on the last eighth; the Latin
styles hit with the toms and the rim; the dance styles stay on the kick and run up through beat 4; swing walks up a
note a beat; the waltz walks up through 2 and 3. The notes come from the harmony (the run's last note may be a
semitone from where it is going when the chromatic setting allows), they follow a polyrhythm's grid and the bar's
length, and the patterns come back on the downbeat. The arp is left alone.

The drums are a small synth of their own beside the FM voices: a sine with a falling pitch and a click for the kick
and toms, two tones and filtered noise for the snare, six square waves and noise for the hats, bursts of noise for
the clap, and a rim, a clave, and a cowbell (docs/RESEARCH.md, "Drum synthesis").

The arp, the accompaniment, and PLAY's light step from one clock, so they keep one beat.

Not there yet:

- FM-1s do not share a downbeat: each starts its bar when its own PLAY is pressed ([#5](https://github.com/nathanturczan/fm1-ensemble/issues/5)).
- The accompaniment does not know the next chord before it arrives, so the bass cannot lead into a change ([#31](https://github.com/nathanturczan/fm1-ensemble/issues/31)).
- No pattern editors and no sequencer ([#33](https://github.com/nathanturczan/fm1-ensemble/issues/33)); no melody maker; SAVE for sounds and REC as a recorder are not built ([#35](https://github.com/nathanturczan/fm1-ensemble/issues/35)).
- No effects but the filter and its drive, and a sound shaped with ENV, LFO, EDIT, or the filter is not kept ([#30](https://github.com/nathanturczan/fm1-ensemble/issues/30)).

## The sound

The sound is a DX7-compatible six-operator FM voice, eight notes at once (shared by your playing, the bass, and
the chords, when the accompaniment runs): saadet's FM6 (Kerem Kilic, Ellic
Studio; MSFA's synthesis by Google, Pascal Gauthier, and Jean Pierre Cimalando), as RemoteFM1 packaged it for
fm1-base. Sources, licences, and changes: `app/third_party/saadet-fm6/PROVENANCE.md`.

The FM voice has no filter of its own. The firmware adds one for your part: a little drive, then a resonant
low-pass of four poles, with every note of yours through the one filter (`app/filter.c`). Open and without drive it
is out of the path.

Your own DX7 voices: `python3 tools/dx7_bank.py BANK.syx` sends a 32-voice bank over USB, which the FM-1 keeps
(a new one replaces it); a single-voice file is loaded to play at once. No DX7 voices of Yamaha's are in this
repository.

The other buttons and knobs do nothing yet. The screen is greys and white; the only colour is Scale Navigator's
root colours: the scale is its polygon (the shape of its class, in its root's colour, the root and class inside)
and each note of the chord is in its own. Notes are spelled by the scale, with real flat and sharp signs. Along the bottom is Tonalign's keyboard: one octave, the keys of
the scale or chord coloured and the others white, each labelled with the note it sounds, a grey arrow above the key
you play and a coloured arrow below the key that sounds for it.

## Licence

[MPL-2.0](LICENSE). The FM engine and its wrapper are other people's work under MPL-2.0 and Apache-2.0
(`app/third_party/saadet-fm6/PROVENANCE.md`); fm1-base has its own licences in `base/`. Not made or endorsed by
M-VAVE.

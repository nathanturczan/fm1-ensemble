#!/bin/sh
# Build the host simulator and run the app's checks in it.
set -e
cd "$(dirname "$0")"
# ./test.sh --san: the same, the simulator and the C tests built with the address and undefined-behaviour sanitizers
# (slower; a finding stops the run). The simulator left in app/build/host is then the sanitizers' one: ./test.sh or
# ./build.sh --host makes the plain one again.
if [ "$1" = "--san" ]; then
    mkdir -p app/build/host
    printf '#!/bin/sh\nexec cc -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g -Wno-deprecated-declarations "$@"\n' \
        > app/build/host/cc-san
    chmod +x app/build/host/cc-san
    CC="$PWD/app/build/host/cc-san"
    ASAN_OPTIONS=detect_leaks=0:abort_on_error=0
    UBSAN_OPTIONS=print_stacktrace=1
    export CC ASAN_OPTIONS UBSAN_OPTIONS
fi
# the analogue measuring build's simulator first (issue #36), then the plain one, which the rest is run in
./build.sh --analog --host
rm -rf app/build/host/analog && mkdir -p app/build/host/analog
app/build/host/ensemble_host app/tests/analog.txt app/build/host/analog
./build.sh --host
# Wi-Fi (issue #53): the bridge's datagrams followed; then joining, on a simulated network
rm -rf app/build/host/wifi && mkdir -p app/build/host/wifi
python3 tools/test_wifi.py app/build/host/ensemble_host app/build/host/wifi
rm -rf app/build/host/wifijoin && mkdir -p app/build/host/wifijoin
app/build/host/ensemble_host app/tests/wifijoin.txt app/build/host/wifijoin
app/build/host/ensemble_host app/tests/wifikept.txt app/build/host/wifijoin
app/build/host/ensemble_host app/tests/wifirest.txt app/build/host/wifijoin
# the accompaniment's engine and styles, by themselves
"${CC:-cc}" -std=c99 -Wall -Wextra -Werror -pedantic -O1 -o app/build/host/test_accomp app/accomp/accomp.c app/accomp/styles.c \
    app/accomp/test_accomp.c
app/build/host/test_accomp
# the resultants' arithmetic against the thirty-nine computed vectors (issue #56)
"${CC:-cc}" -std=c99 -Wall -Wextra -Werror -pedantic -O1 -o app/build/host/test_resultant app/accomp/accomp.c app/accomp/styles.c \
    app/tests/test_resultant.c
app/build/host/test_resultant app/tests/resultants.txt
# which letters of a name are drawn as a flat or a sharp
"${CC:-cc}" -std=c99 -Wall -Wextra -Werror -pedantic -O1 -o app/build/host/test_names app/tests/test_names.c
app/build/host/test_names
# the 12-key rule that puts a scale with quarter tones on twelve keys, and the encoding of bent keys
python3 tools/test_twelvekey.py
# the player's filter, by itself
"${CC:-cc}" -std=c99 -Wall -Wextra -Werror -pedantic -O1 -o app/build/host/test_filter app/filter.c app/tests/test_filter.c -lm
app/build/host/test_filter
app/build/host/ensemble_host app/tests/basic.txt app/build/host
# when the accompaniment takes a new harmony (CHANGE ON), from a first start of its own
rm -rf app/build/host/change && mkdir -p app/build/host/change
app/build/host/ensemble_host app/tests/change.txt app/build/host/change
# the notices and licence texts that go with a release are the sources' own of today
python3 tools/licences.py --check
# the melody maker: a chant with PLAY, then its notes in every scale (issue #59); and the credits page
rm -rf app/build/host/chant && mkdir -p app/build/host/chant
app/build/host/ensemble_host app/tests/chant.txt app/build/host/chant
python3 tools/test_chants.py app/build/host/ensemble_host app/build/host/chant
# HEADPHONES: Bluetooth audio found, connected, ended, and connected again at power-on (fm1-base's stand-in)
rm -rf app/build/host/headphones && mkdir -p app/build/host/headphones
app/build/host/ensemble_host app/tests/headphones.txt app/build/host/headphones
# QUANTIZE: the drummers' beats and the chants in their own time, or on the grid (issue #62)
rm -rf app/build/host/quantize && mkdir -p app/build/host/quantize
app/build/host/ensemble_host app/tests/quantize.txt app/build/host/quantize
# the note colours' depth, the arp's gate and swing, LISTEN TO, HOME held, the low battery: from a first start too
rm -rf app/build/host/more && mkdir -p app/build/host/more
app/build/host/ensemble_host app/tests/more.txt app/build/host/more
# MIDI in: pitch bend and its range, the notes' channel, the wheel, channel pressure, the pedal
rm -rf app/build/host/midi && mkdir -p app/build/host/midi
app/build/host/ensemble_host app/tests/midi.txt app/build/host/midi
# a vibrato and a glissando to play with: LFO held, PRESSURE, the run between two keys
rm -rf app/build/host/play && mkdir -p app/build/host/play
app/build/host/ensemble_host app/tests/play.txt app/build/host/play
# the analogue-style engine's prototype (issue #36): not in the firmware's sound yet
"${CC:-cc}" -std=c99 -Wall -Wextra -Werror -pedantic -O2 -o app/build/host/test_an app/an.c app/tests/test_an.c -lm
app/build/host/test_an
# the effects, by themselves; then on FX's page (the chorus, the delay, the reverb, the sends), from a first start
"${CC:-cc}" -std=c99 -Wall -Wextra -Werror -pedantic -O1 -o app/build/host/test_fx app/fx.c app/tests/test_fx.c
app/build/host/test_fx
rm -rf app/build/host/fx && mkdir -p app/build/host/fx
app/build/host/ensemble_host app/tests/fx.txt app/build/host/fx
# the step sequencer: its page (SEQ twice), entering steps, playing with PLAY in the harmony, the patterns kept
rm -rf app/build/host/seq && mkdir -p app/build/host/seq
app/build/host/ensemble_host app/tests/seq.txt app/build/host/seq
# the host's beat: its place in the bar followed (FOLLOW HOST), its bar's length, its start and stop; what comes next
rm -rf app/build/host/beat && mkdir -p app/build/host/beat
app/build/host/ensemble_host app/tests/beat.txt app/build/host/beat
# bars with a half beat at their end: 7/8 and its kind, the player's own and a host's
rm -rf app/build/host/odd && mkdir -p app/build/host/odd
app/build/host/ensemble_host app/tests/odd.txt app/build/host/odd
# the arp's pattern of the player's own
rm -rf app/build/host/arpown && mkdir -p app/build/host/arpown
app/build/host/ensemble_host app/tests/arpown.txt app/build/host/arpown
# presence: the FM-1 tells its host it is there
rm -rf app/build/host/here && mkdir -p app/build/host/here
app/build/host/ensemble_host app/tests/here.txt app/build/host/here
grep -q "BF 41 26" app/build/host/here/midi_out.txt   # (its commit, as tools/test_bridge.py has it)
# the ensembles page opened before any host is there: it asks again until one answers
rm -rf app/build/host/ensembles_late && mkdir -p app/build/host/ensembles_late
app/build/host/ensemble_host app/tests/ensembles_late.txt app/build/host/ensembles_late
[ "$(grep -c "BF 71 00" app/build/host/ensembles_late/midi_out.txt)" = 4 ]   # (at 0, 2, 4, and 6 seconds)
# REC's fills: a drummer's, or the style's own
rm -rf app/build/host/fills && mkdir -p app/build/host/fills
app/build/host/ensemble_host app/tests/fills.txt app/build/host/fills
# THIRDS from the chord's root, through the scale
rm -rf app/build/host/thirds && mkdir -p app/build/host/thirds
app/build/host/ensemble_host app/tests/thirds.txt app/build/host/thirds
# the arp over the harmony's own notes, with nothing held
rm -rf app/build/host/arpsrc && mkdir -p app/build/host/arpsrc
app/build/host/ensemble_host app/tests/arpsrc.txt app/build/host/arpsrc
# BLOCK: a key a chord; the low root key
rm -rf app/build/host/block && mkdir -p app/build/host/block
app/build/host/ensemble_host app/tests/block.txt app/build/host/block
# the chord's voicing from the host, and the VOICING key mode
rm -rf app/build/host/voicing && mkdir -p app/build/host/voicing
app/build/host/ensemble_host app/tests/voicing.txt app/build/host/voicing
# drum patterns of the player's own: their page, the steps, PLAY using one, kept
rm -rf app/build/host/dpat && mkdir -p app/build/host/dpat
app/build/host/ensemble_host app/tests/dpat.txt app/build/host/dpat
# the 128 places for sounds, SAVE held, FACTORY SOUNDS, and DX7 banks and voices over MIDI
rm -rf app/build/host/sounds && mkdir -p app/build/host/sounds
app/build/host/ensemble_host app/tests/sounds.txt app/build/host/sounds
# the full DX7 voice on EDIT: every operator row, the pitch envelope, the voice's own under GLO, the LFO's wave
rm -rf app/build/host/edit && mkdir -p app/build/host/edit
app/build/host/ensemble_host app/tests/edit.txt app/build/host/edit
# SysEx at the TRS jack: fm1-base's reader with this project's patch, a bank and a voice in reads of every size
cc -std=gnu99 -O1 -w -Ibase/bsp/chip -Ibase/bsp/boards/fm1 -Ibase/device -o app/build/host/test_trs_sysex \
    app/tests/test_trs_sysex.c
app/build/host/test_trs_sysex
# twelve notes at once, the accompaniment's place among them, and the voice given up when the audio runs short
rm -rf app/build/host/voices && mkdir -p app/build/host/voices
app/build/host/ensemble_host app/tests/voices.txt app/build/host/voices
# the oscilloscope on the home screen, the volume shown when MASTER moves, DIM SCREEN
rm -rf app/build/host/home && mkdir -p app/build/host/home
app/build/host/ensemble_host app/tests/home.txt app/build/host/home
# the bridge's side of the beat and of what comes next: the messages, a DAW's MIDI clock, the room's next fields
python3 tools/test_bridge.py
# the review of 240fabe: its findings' cases, each from a first start of its own
for t in held_patterns held_arprec latch_arprec odd_style bar_style voicing_late sysex_cut reset_new block_change; do
    rm -rf app/build/host/$t && mkdir -p app/build/host/$t
    app/build/host/ensemble_host app/tests/$t.txt app/build/host/$t
done
# settings kept by build d168072 (twelve modes on K2) read by this build
rm -rf app/build/host/settings_old && mkdir -p app/build/host/settings_old
for f in app/tests/settings_d168072/*.bin.gz; do
    gunzip -c "$f" > "app/build/host/settings_old/$(basename "$f" .gz)"
done
app/build/host/ensemble_host app/tests/settings_old.txt app/build/host/settings_old
# RHYTHMICON, its pulses n a bar or every n units: keys that pulse (issue #56)
rm -rf app/build/host/rhythmicon && mkdir -p app/build/host/rhythmicon
app/build/host/ensemble_host app/tests/rhythmicon.txt app/build/host/rhythmicon
# RESULTANT: the style made from two or three generators (issue #56)
rm -rf app/build/host/resultant && mkdir -p app/build/host/resultant
app/build/host/ensemble_host app/tests/resultant.txt app/build/host/resultant
# the catalogue's listing (fmhub.json at the root): valid JSON with its fields, and a square card within the limits
python3 - <<'PY'
import json, os, sys
from PIL import Image
d = json.load(open("fmhub.json"))
want = {"what", "author", "kinds", "cheat", "image", "color", "sounds"}
im = Image.open(d["image"])
bad = [t for ok, t in (
    (want <= set(d), "a field is missing: %s" % sorted(want - set(d))),
    (20 <= len(d.get("what", "")) <= 300 and "http" not in d.get("what", ""), "`what` is not 20 to 300 characters without a link"),
    (im.format == "PNG" and im.width == im.height and 240 <= im.width <= 1024, "the card is not a square PNG of 240 to 1024"),
    (os.path.getsize(d["image"]) <= 300 * 1024, "the card is over 300 KB")) if not ok]
print("fmhub.json: %d fields, card %dx%d, %s" % (len(d), im.width, im.height, "ok" if not bad else "; ".join(bad)))
sys.exit(1 if bad else 0)
PY
# the device check's logic against its model of the panel (tools/device_check.py)
python3 tools/test_device_check.py > app/build/host/device_check.log 2>&1 || { grep '^FAIL' app/build/host/device_check.log; exit 1; }
tail -1 app/build/host/device_check.log
# the browser bridge's encoder (docs/bridge) against tools/snstate.py, byte for byte
node docs/bridge/test/run_node.mjs
node docs/install/test/run_node.mjs
python3 helper/test_helper.py

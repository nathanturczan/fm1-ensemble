#!/bin/sh
# Build the ensemble firmware: ./build.sh (app/build/ensemble.fwsc; needs JieLi's toolchain: base/README.md),
# ./build.sh --host (the simulator), ./build.sh --web (the browser emulator). Other arguments go to base/tools/build.py.
set -e
cd "$(dirname "$0")"
# this project's changes to fm1-base (patches/): put on its checkout before it is built, once
for p in patches/base-*.patch; do
    [ -f "$p" ] || continue
    if git -C base apply --reverse --check "../$p" 2>/dev/null; then :; else git -C base apply "../$p"; fi
done
# --wifi: the Wi-Fi build (issue #53): the same firmware with fm1-base's own Wi-Fi stack beside Bluetooth, as
# app/build/ensemble-wifi.fwsc. It follows a harmony broadcast on the network (tools/room_bridge.py --udp);
# base/tools/fm1_remote.py wifi join joins one. fm1.toml is put back as it was afterwards. With --host: its simulator.
if [ "$1" = "--wifi" ]; then
    shift
    cp app/fm1.toml app/fm1.toml.plain
    cp firmware.json app/build.firmware.json.plain 2>/dev/null || true
    trap 'mv app/fm1.toml.plain app/fm1.toml; [ -f app/build.firmware.json.plain ] && mv app/build.firmware.json.plain firmware.json' EXIT
    printf '\nwifi = true\nwifi_stack = "own"\n' >> app/fm1.toml
    python3 base/tools/build.py app "$@"
    for f in app/build/ensemble.fwsc app/build/ensemble.map; do
        [ -f "$f" ] && mv "$f" "$(echo "$f" | sed 's/ensemble\./ensemble-wifi./')"
    done
    exit 0
fi
# --analog: the analogue measuring build (issue #36): the player's notes are the analogue engine's twelve voices
# (app/an.c) in place of the FM engine's, as app/build/ensemble-analog.fwsc, to read the CPU on the FM-1 with them
# (the screen reader's line gains ANALOGUE). With --host: the simulator of it. fm1.toml is put back afterwards.
if [ "$1" = "--analog" ]; then
    shift
    cp app/fm1.toml app/fm1.toml.plain
    cp firmware.json app/build.firmware.json.plain 2>/dev/null || true
    trap 'mv app/fm1.toml.plain app/fm1.toml; rm -f app/an_on.h; [ -f app/build.firmware.json.plain ] && mv app/build.firmware.json.plain firmware.json' EXIT
    : > app/an_on.h
    sed -i.bak 's|"filter.c", "fx.c"\]|"filter.c", "fx.c", "an.c"]|' app/fm1.toml && rm -f app/fm1.toml.bak
    grep -q '"an.c"' app/fm1.toml || { echo "build: fm1.toml's o2 line has changed: --analog cannot add an.c" >&2; exit 1; }
    python3 base/tools/build.py app "$@"
    for f in app/build/ensemble.fwsc app/build/ensemble.map; do
        [ -f "$f" ] && mv "$f" "$(echo "$f" | sed 's/ensemble\./ensemble-analog./')"
    done
    exit 0
fi
exec python3 base/tools/build.py app "$@"

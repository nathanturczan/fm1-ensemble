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
# --wifi: the measuring build (issue #53): the same firmware with fm1-base's own Wi-Fi stack beside Bluetooth, as
# app/build/ensemble-wifi.fwsc. Nothing uses the network; base/tools/fm1_remote.py's wifi commands turn it on, scan,
# and join, and the screen reader's line gains WIFI. fm1.toml is put back as it was afterwards.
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
exec python3 base/tools/build.py app "$@"

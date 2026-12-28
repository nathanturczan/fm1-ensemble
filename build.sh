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
exec python3 base/tools/build.py app "$@"

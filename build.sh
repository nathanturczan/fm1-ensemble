#!/bin/sh
# Build the ensemble firmware: ./build.sh (app/build/ensemble.fwsc; needs JieLi's toolchain: base/README.md),
# ./build.sh --host (the simulator), ./build.sh --web (the browser emulator). Other arguments go to base/tools/build.py.
set -e
cd "$(dirname "$0")"
exec python3 base/tools/build.py app "$@"

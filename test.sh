#!/bin/sh
# Build the host simulator and run the app's checks in it.
set -e
cd "$(dirname "$0")"
./build.sh --host
app/build/host/ensemble_host app/tests/basic.txt app/build/host

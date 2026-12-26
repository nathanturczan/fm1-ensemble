#!/bin/sh
# Build the host simulator and run the app's checks in it.
set -e
cd "$(dirname "$0")"
./build.sh --host
# the accompaniment's engine and styles, by themselves
cc -std=c99 -Wall -Wextra -Werror -pedantic -O1 -o app/build/host/test_accomp app/accomp/accomp.c app/accomp/styles.c \
    app/accomp/test_accomp.c
app/build/host/test_accomp
app/build/host/ensemble_host app/tests/basic.txt app/build/host

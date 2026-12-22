#!/usr/bin/env bash
# Starts the program for a few seconds and fails if it exits or crashes meanwhile.
# Runs without a display (Qt's offscreen platform) unless QT_QPA_PLATFORM is already set,
# e.g. to xcb under xvfb-run.
# Usage: smoke-test.sh <seconds> <program> [args...]
set -u
SECONDS_ALIVE=$1
shift

export QT_QPA_PLATFORM="${QT_QPA_PLATFORM:-offscreen}"
"$@" &
pid=$!
sleep "$SECONDS_ALIVE"
if kill -0 "$pid" 2>/dev/null; then
    kill "$pid" 2>/dev/null
    wait "$pid" 2>/dev/null
    echo "OK: $1 stayed open for $SECONDS_ALIVE s"
    exit 0
fi
wait "$pid"
echo "FAILED: $1 exited with code $?" >&2
exit 1

#!/bin/bash
# Audible check of the chip bus on the Pi with an ISOLATED test daemon (own socket, no serial
# port, test base dir in /tmp). Plays one chip tune once through the headphone jack and waits
# for its CHIP_END event. Refuses to run if anything else has the PCM device open, unless
# ALLOW_SHARED=1 (bcm2835 has 8 hardware substreams, so sharing works but you hear both).
#   tools/play_test_tune.sh FILE [ALSA_DEV=plughw:0] [MAX_SECS=240]
set -u
cd "$(dirname "$0")/.."
F=$1; DEV=${2:-plughw:0}; MAX=${3:-240}
# /proc/asound shows every open substream (and its owner pid) even for other users' processes
BUSY=$(for s in /proc/asound/card0/pcm0p/sub*/status; do grep -q '^state' "$s" 2>/dev/null && \
       echo "$(dirname "$s" | xargs basename): $(sed -n 's/^state: //p;s/^owner_pid *: //p' "$s" | tr '\n' ' ')"; done)
if [ "${ALLOW_SHARED:-0}" != 1 ] && [ -n "$BUSY" ]; then
    echo "NOT PLAYING: the headphone PCM is in use:"; echo "$BUSY" | while read -r l; do
        pid=$(echo "$l" | awk '{print $NF}'); echo "  $l  ($(ps -o args= -p "$pid" 2>/dev/null | cut -c1-80))"; done
    echo "Stop that user first, or rerun with ALLOW_SHARED=1 to mix in on another substream."
    exit 3
fi
B=$(mktemp -d /tmp/avbplay-XXXXXX); mkdir -p "$B/chip" "$B/sfx" "$B/music" "$B/songs"
cp "$F" "$B/chip/001-$(basename "$F")"
S=$B/avb.sock
nice -n 19 ./avbangerd -n -s "$S" -D "$DEV" -M off -B "$B" -R 0 -S 30 > "$B/daemon.log" 2>&1 &
P=$!
for i in $(seq 50); do [ -S "$S" ] && break; sleep 0.1; done
./avbctl -s "$S" version; ./avbctl -s "$S" chipinfo 1
./avbctl -s "$S" chip 1 0
T0=$(date +%s); END=""
while [ $(( $(date +%s) - T0 )) -lt "$MAX" ]; do
    sleep 2
    E=$(./avbctl -s "$S" events 8)
    echo "$E" | grep -q CHIP_END && { END=1; echo "$E"; break; }
    ./avbctl -s "$S" chipstat | tail -1
done
./avbctl -s "$S" chipstop 0 >/dev/null
kill "$P"; wait "$P" 2>/dev/null
echo "played $(( $(date +%s) - T0 )) s, CHIP_END=${END:-no}"; grep -i "xrun\|underrun\|stats:" "$B/daemon.log" | tail -3
rm -rf "$B"

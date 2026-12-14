#!/bin/sh
# build_basic_dsk.sh [OUT.DSK] - rebuild the shipped BASIC demo disk from coco/basic/*.BAS (same 23 programs, same order).
# Default OUT = coco/AVBBASIC.DSK. GPL-2.0-or-later.
set -e
cd "$(dirname "$0")"
OUT=${1:-AVBBASIC.DSK}
FILES=""
for n in AVBHELLO AVBBASIC AVBFAST3 AVBVIDEO AVBSPRIT AVBSCROL AVBPATH AVBSOUND AVBPAN AVBMODEM AVBCLOCK AVBSAVE AVBHIT AVBJOY AVBFILE AVBPAIR AVBSAY AVBKEYB AVBMOUSE AVBREMOT AVBPRN AVBGET AVBBANK; do FILES="$FILES basic/$n.BAS"; done
python3 mkbasdsk.py "$OUT" $FILES

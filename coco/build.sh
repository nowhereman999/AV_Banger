#!/bin/bash
# Rebuilds avbdrv.asm, gmnames.inc, all demo binaries and AVBANGER.DSK
set -e
cd "$(dirname "$0")"
L=/usr/local/bin/lwasm; D=/usr/local/bin/decb
python3 gen_avbdrv.py > avbdrv.asm
python3 gen_gmnames.py > gmnames.inc
$L -9 -f decb -o AVBDEMO.BIN   --list=AVBDEMO.lst   avbdemo.asm
$L -9 -f decb -DFAST=1 -o AVBDEMOF.BIN  --list=AVBDEMOF.lst  avbdemo.asm
$L -9 -f decb -o MIDIDEMO.BIN --list=MIDIDEMO.lst mididemo.asm
$L -9 -f decb -DFAST=1 -o MIDIDEMF.BIN --list=MIDIDEMF.lst mididemo.asm
$L -9 -f decb -o SONGDEMO.BIN --list=SONGDEMO.lst songdemo.asm
$L -9 -f decb -DFAST=1 -o SONGDEMF.BIN --list=SONGDEMF.lst songdemo.asm
rm -f AVBANGER.DSK; $D dskini AVBANGER.DSK
for f in AVBDEMO AVBDEMOF MIDIDEMO MIDIDEMF SONGDEMO SONGDEMF MIXDEMO MIXDEMOF; do $D copy -2 -b $f.BIN AVBANGER.DSK,$f.BIN; done
$D dir AVBANGER.DSK
# Song-mode test player on its own disk (AVBSONGS.DSK)
$L -9 -f decb -o SONGPLAY.BIN --list=SONGPLAY.lst songplay.asm
$L -9 -f decb -DFAST=1 -o SONGPLYF.BIN --list=SONGPLYF.lst songplay.asm
rm -f AVBSONGS.DSK; $D dskini AVBSONGS.DSK
for f in SONGPLAY SONGPLYF; do $D copy -2 -b $f.BIN AVBSONGS.DSK,$f.BIN; done
$D dir AVBSONGS.DSK
# Game-driver demo on its own disk (AVBGAME.DSK)
$L -9 -f decb -o GAMEDEMO.BIN --list=GAMEDEMO.lst gamedemo.asm
$L -9 -f decb -DFAST=1 -o GAMEDEMF.BIN --list=GAMEDEMF.lst gamedemo.asm
rm -f AVBGAME.DSK; $D dskini AVBGAME.DSK
for f in GAMEDEMO GAMEDEMF; do $D copy -2 -b $f.BIN AVBGAME.DSK,$f.BIN; done
$D dir AVBGAME.DSK

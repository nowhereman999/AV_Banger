#!/bin/bash
# ~8 s audible demo on the headphone jack (daemon must be running).
M=$(dirname "$0")/../mixctl
$M master 200; $M mvol 140; $M music 1
sleep 1.5; for s in 1 8 1 8; do $M sfx $s 220 >/dev/null; sleep 0.25; done
$M sfx 4 200; sleep 0.7; $M sfx 5 200; sleep 0.7
$M sfx 3 255; sleep 0.4; $M sfx 7 255; sleep 0.5
for s in $(seq 9 16); do $M sfx $s 150 >/dev/null; sleep 0.12; done
$M sfx 6 200 1 15 >/dev/null; sleep 1; $M stop 15
$M pause; sleep 0.6; $M resume; sleep 1.2; $M panic

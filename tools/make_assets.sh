#!/bin/sh
# Generate test sfx (various formats/rates to exercise the loader) and test music.
set -e
B=${1:-$HOME/cocomixer}; mkdir -p "$B/sfx" "$B/music"; cd "$B/sfx"
sox -n -r 22050 -c 1 -b 16 001.wav synth 0.15 sine 880 fade 0 0.15 0.05
sox -n -r 44100 -c 1 -b 16 002.wav synth 0.20 square 440 vol 0.4 fade 0 0.2 0.05
sox -n -r 11025 -c 1 -b 8  003.wav synth 0.30 whitenoise vol 0.5 fade 0 0.3 0.25      # noise burst 8-bit
sox -n -r 44100 -c 2 -b 16 004.wav synth 0.6 sine 200:2000 vol 0.5                    # sweep up, stereo
sox -n -r 48000 -c 1 -b 16 005.wav synth 0.6 sine 2000:150 vol 0.5                    # sweep down 48k
sox -n -r 8000  -c 1 -b 8  006.wav synth 0.25 square 120 vol 0.5 fade 0 0.25 0.2      # 8k 8-bit buzz
sox -n -r 16000 -c 1 -b 16 007.wav synth 0.4 pinknoise vol 0.5 fade q 0.01 0.4 0.35   # explosion-ish
sox -n -r 22050 -c 2 -b 16 008.wav synth 0.12 sine 1320 sine 1760 fade 0 0.12 0.04    # stereo ping
for i in 9 10 11 12 13 14 15 16; do
  f=$((300 + i * 60)); sox -n -r 22050 -c 1 -b 16 $(printf %03d $i).wav synth 0.25 triangle $f vol 0.4 fade 0 0.25 0.1
done
cd "$B/music"; T=$(mktemp -d)
n=0; for note in C4 E4 G4 C5 G4 E4 A3 C4 E4 A4 E4 C4 F3 A3 C4 F4 C4 A3 G3 B3 D4 G4 D4 B3; do
  n=$((n+1)); sox -n -r 44100 -c 2 "$T/$(printf %03d $n).wav" synth 0.25 pluck $note vol 0.6
done
sox "$T"/*.wav "$T/bar.wav"
sox "$T/bar.wav" "$T/bar.wav" "$T/bar.wav" "$T/bar.wav" "$T/song.wav" reverb 30   # ~24 s
lame --quiet -b 128 "$T/song.wav" 001.mp3
sox -n -r 22050 -c 1 "$T/m2.wav" synth 12 sine 220 sine 330 tremolo 3 60 vol 0.4
lame --quiet -b 64 "$T/m2.wav" 002.mp3                                               # mono 22k mp3
sox -n -r 32000 -c 2 -b 16 003.wav synth 8 sine 261.6 sine 329.6 vol 0.3              # wav music track
rm -rf "$T"; ls -l "$B/sfx" "$B/music"

#!/usr/bin/env python3
"""Generate a tiny synthetic CoCo Musica II test tune (CC0, written from scratch for
AV_Banger's silent tests; no third-party music data):

  musica_scale.mus  Musica II file (DECB binary): one voice, C major scale C4..C5, then an
                    FE control block that switches to a faster tempo for a final C4.

Musica plays one 4-voice sample every 145 CPU cycles (0.894886 MHz / 145 = 6171.6 Hz);
a voice's 16-bit step per sample gives f = step * 6171.6 / 65536 (see src/cocomus.cpp).
Run: python3 testassets/src/gen_musica_scale.py  (writes next to this script)
"""
import math, os, struct
HERE = os.path.dirname(os.path.abspath(__file__))
RATE = 894886.25 / 145
SCALE = [261.63, 293.66, 329.63, 349.23, 392.00, 440.00, 493.88, 523.25]

def step(hz): return int(round(hz * 65536 / RATE))

def musica():
    m = bytearray()
    for t in range(4):                                   # four 256-entry tables (6-bit values)
        m += bytes(int(round(32 + 31 * math.sin(2 * math.pi * i / 256))) for i in range(256))
    m += bytes([192, 0x40, 0x40, 0x40, 0x40])           # default tempo 192, voices use table 1
    def note(ln, s1): return bytes([ln]) + struct.pack(">HHHH", s1, 0, 0, 0)
    for hz in SCALE:                                     # 8 x 192 samples = 0.249 s each
        m += note(8, step(hz))
    m += bytes([0xFF]) + bytes(8)                        # bar line
    m += bytes([0xFE, 0x40, 0x40, 0x40, 0x40, 96]) + bytes(3)   # control: tempo 96
    m += note(8, step(SCALE[0]))                         # 8 x 96 samples = 0.124 s
    m += bytes([0x00, 0x39, 0x83])                       # Musica II end block
    m += b"".join(b"%d 9:90000000" % (i + 1) + (b"\x82" if i < 3 else b"\x00") for i in range(4))
    m += b"SOUNDBANGER MUSICA SCALE".ljust(32) + b"CC0 TEST TUNE".ljust(32) + b"\x00"
    return b"\x00" + struct.pack(">HH", len(m), 0x4000) + bytes(m) + b"\xff\x00\x00\x40\x00"

if __name__ == "__main__":
    with open(os.path.join(HERE, "musica_scale.mus"), "wb") as f: f.write(musica())
    print("steps", [step(h) for h in SCALE], "-> Hz", [round(step(h) * RATE / 65536, 2) for h in SCALE])

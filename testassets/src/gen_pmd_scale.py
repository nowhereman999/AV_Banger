#!/usr/bin/env python3
"""Generate a tiny synthetic PC-98 test tune (CC0, written from scratch for
AV_Banger's silent tests; no third-party music data):

  pmd_scale.m    NEC PC-98 PMD (MC.EXE compiled layout, 98fmplayer): SSG square scale on
                 SSG part G, loop point before the scale, no FM tone data, no PCM.

Run: python3 testassets/src/gen_pmd_scale.py  (writes next to this script)
"""
import os, struct
HERE = os.path.dirname(os.path.abspath(__file__))

def pmd():
    # data[0] = OPM flag (0 = OPN); then 11 part pointers + rhythm table pointer, little endian,
    # relative to data+1. A first pointer of 0x18 means "no FM tone data".
    end = bytes([0x80])
    def note(o, semi): return (o << 4) | semi
    g = bytearray([0xfd, 15, 0xf6])                  # v15, L (loop point)
    for s in [0, 2, 4, 5, 7, 9, 11]:
        g += bytes([note(3, s), 24])
    g += bytes([note(4, 0), 24])
    g += end
    parts = [end] * 6 + [bytes(g), end, end, end, end]   # FM1-6, SSG G H I, ADPCM J, rhythm K
    off = 0x18; ptrs = []; blob = b""
    for p in parts:
        ptrs.append(off); blob += p; off += len(p)
    rtab = off; blob += struct.pack("<H", rtab - 0)   # rhythm pattern table (unused)
    data = b"".join(struct.pack("<H", p) for p in ptrs) + struct.pack("<H", rtab) + blob
    return bytes([0]) + data

for name, fn in (("pmd_scale.m", pmd),):
    with open(os.path.join(HERE, name), "wb") as f: f.write(fn())
    print(name)

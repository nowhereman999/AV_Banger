#!/usr/bin/env python3
"""Generate a tiny synthetic X68000 test tune (CC0, written from scratch for AV_Banger's
silent tests; no third-party music data):

  mdx_scale.mdx  Sharp X68000 MDX (mdxmini): one YM2151 FM voice, C major scale, loops,
                 no PDX bank.

Run: python3 testassets/src/gen_mdx_scale.py  (writes next to this script)
"""
import os, struct
HERE = os.path.dirname(os.path.abspath(__file__))

def mdx():
    title = b"SoundBanger MDX scale (CC0)"
    hdr = title + b"\r\n\x1a" + b"\x00"            # empty PDX name = no PCM bank
    # voice 0: CON 7 (four parallel carriers), only operator 4 audible, sine-ish organ
    voice = bytes([0, 0x07, 0x0f]) \
        + bytes([0x01] * 4) \
        + bytes([0x7f, 0x7f, 0x7f, 0x00]) \
        + bytes([0x1f] * 4) \
        + bytes([0x00] * 4) \
        + bytes([0x00] * 4) \
        + bytes([0x08] * 4)                          # D1L 0, RR 8
    assert len(voice) == 27
    # MDX notes: 0x80 = o0 D#, so o4 C = 0x80 + 3 + 12*4 - 0... computed: C of octave o = 0x80 + 12*o - 3
    def note(o, semi): return 0x80 + 12 * o - 3 + semi
    scale = [0, 2, 4, 5, 7, 9, 11, 12]
    trk = bytearray([0xff, 200, 0xfd, 0, 0xfc, 3, 0x8f + 0x00])   # tempo @t200, @0, p3
    trk[-1] = 0xfb; trk += bytes([15])               # v15
    loop_at = len(trk)
    for s in scale:
        trk += bytes([note(4, s), 47])               # 48 clocks per note
    here = len(trk)
    delta = here + 3 - loop_at                       # MXDRV L: jump back relative to the next command
    trk += bytes([0xf1]) + struct.pack(">H", (0x10000 - delta) & 0xffff)
    empty = bytes([0xf1, 0x00])
    # block at base: voice offset, 9 track offsets (all relative to base)
    tbl = 2 + 9 * 2
    off = tbl
    tracks = [bytes(trk)] + [empty] * 8
    offs = []
    for t in tracks:
        offs.append(off); off += len(t)
    voff = off
    body = struct.pack(">H", voff) + b"".join(struct.pack(">H", o) for o in offs) + b"".join(tracks) + voice
    return hdr + body

with open(os.path.join(HERE, "mdx_scale.mdx"), "wb") as f: f.write(mdx())
print("mdx_scale.mdx")

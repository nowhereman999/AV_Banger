#!/usr/bin/env python3
"""Generate tiny synthetic Orchestra-90 CC test files (CC0, written from scratch for
AV_Banger's silent tests; no third-party music data):

  orch_scale.orc   PC / CompuServe text form (CR LF): voice 1 plays the C major scale C4..C5 in
                   quarter notes at NQ=C0 (0.5568 s each with AV_Banger's time base), voice 2
                   holds a bass C3 whole note (register C, clarinet) under each measure, on the other
                   stereo channel (Z1).
  orch_scale_coco  the same tune as the CoCo editor buffer (first byte of each line has bit 7
                   set, no line ends, 0xFF fill), which is how it sits on a CoCo disk with no
                   extension.

Run: python3 testassets/src/gen_orch_scale.py  (writes next to this script)
"""
import os
HERE = os.path.dirname(os.path.abspath(__file__))
LINES = [
    " / SOUNDBANGER ORCHESTRA-90 SCALE",
    " / CC0 TEST TUNE",
    "NQ=C0Z1",
    "V1YDV2YC",
    "M01 Q0;1;2;3;",
    "V2@W-7",
    "M02 *Q4;5;6;7;",
    "V2@W-7",
]

if __name__ == "__main__":
    with open(os.path.join(HERE, "orch_scale.orc"), "wb") as f:
        f.write(("\r\n".join(LINES) + "\r\n").encode("ascii"))
    packed = b"".join(bytes([ord(l[0]) | 0x80]) + l[1:].encode("ascii") for l in LINES)
    with open(os.path.join(HERE, "orch_scale_coco"), "wb") as f:
        f.write(packed + b"\xff" * (256 - len(packed) % 256))

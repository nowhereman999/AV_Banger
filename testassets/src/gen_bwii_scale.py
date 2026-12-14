#!/usr/bin/env python3
"""Generate tiny synthetic Bells & Whistles II test tunes (CC0, written from scratch for
AV_Banger's silent tests; no third-party music, tables or code):

  bwii_scale.bw2     "Music+Config" save (loads at $2E00): its own tables (pitch table built
                     with the program's formula transposed +12 semitones, flat equalizer, a sine
                     in waveform 0, flat envelope 0), then a one-voice scale written as codes
                     C3..C5 (which sound C4..C5 because of the transposed table) and a linked
                     (odd-code) final note.
  bwii_music.bw2     "Music" save (loads at $4000): no tables, so the player must use the
                     program's cold-start tables (pitch formula, square waveform 0, flat
                     envelope 0). Exercises tempo, volume, E/W, label, NOP, sync, start/end
                     repeat, a forward music jump, links and rests.
  bwii_loop.bw2      "Music" save: one note and a backward music jump to block 0 (the original
                     loops forever there: one-shot ends at the jump, loop mode follows it).

Pitch codes: even 2..254 = word at $2E00 + code; MIDI note = code / 2 - 25 in the program's
own (A = 440 Hz, 288-cycle) design; the real driver loop is 295 cycles (see docs/BWII_FORMAT.md).
Run: python3 testassets/src/gen_bwii_scale.py  (writes next to this script)
"""
import math, os
HERE = os.path.dirname(os.path.abspath(__file__))
EXEC = 0xA027                                    # the editor's SAVEM exec address

def pitch_table(of=0.0):                         # BASIC line 75 of the listing
    qt = 31214.74003 * (1.0594631 ** of); t = [0] * 128
    for k in range(127, -1, -1):
        t[k] = int(min(qt, 32768)); qt /= 1.0594631
    return t

def code(midi): return (midi + 25) * 2

def decb(load, data): return bytes([0, len(data) >> 8, len(data) & 255, load >> 8, load & 255]) + bytes(data) + bytes([0xFF, 0, 0, EXEC >> 8, EXEC & 255])

def tempo(t): return bytes([0xFD, 32, t >> 8, t & 255, 0])
def vol(*v): return bytes([0xFE, *v])
def ew(*e): return bytes([0xFF, *e])
def note(n, *v): return bytes([n, *(list(v) + [0, 0, 0, 0])[:4]])
def fd(flag, b2=0, b3=0): return bytes([0xFD, flag, b2, b3, 0])
END = bytes(10)                                  # end block (control 0) + one spare, as the editor saves EB..EB+9

SCALE = [60, 62, 64, 65, 67, 69, 71, 72]         # C4..C5 as sounded

def scale():
    cfg = bytearray()
    for w in pitch_table(12): cfg += bytes([w >> 8, w & 255])
    cfg += bytes([255] * 256)                    # equalizer flat
    sine = bytes(max(0, min(255, int(round(127.5 + 127.5 * math.sin(2 * math.pi * i / 256))))) for i in range(256))
    cfg += sine + bytes(256 * 7)                 # waveforms 0-7
    cfg += bytes([255] * 256) + bytes(256 * 7)   # envelopes 0-7
    assert len(cfg) == 0x1200
    mus = tempo(100) + vol(64, 0, 0, 0) + ew(0, 0, 0, 0)
    for m in SCALE: mus += note(16, code(m - 12))        # 16 ticks x 100 samples
    mus += note(8, code(SCALE[0] - 12) + 1)              # linked C4 (envelope not restarted)
    return decb(0x2E00, cfg + mus + END)

def music():
    m = bytearray()
    m += tempo(80) + vol(64, 64, 0, 0) + ew(0, 0, 0, 0) + fd(1, ord('A')) + fd(128) + fd(2, 0x0F)
    m += fd(4)                                           # start repeat
    m += note(8, code(60), code(64))                     # C4 + E4
    m += note(8, code(60) + 1, 0)                        # linked C4, rest
    m += fd(8)                                           # end repeat: plays the two notes once more
    jmp_at = len(m); m += fd(64, 0, 0)                   # patched below: skip the next block
    m += note(16, code(62))                              # skipped D4
    target = 0x4000 + len(m)
    m[jmp_at + 2], m[jmp_at + 3] = target >> 8, target & 255
    m += note(16, code(67), code(71)) + tempo(200) + note(4, code(72)) + note(4, 0, 0)
    return decb(0x4000, bytes(m) + END)

def loop():
    m = ew(0, 0, 0, 0) + vol(64, 0, 0, 0) + tempo(200) + note(32, code(69)) + fd(64, 0x40, 0x00)   # ~1.05 s a pass
    return decb(0x4000, m + END)

if __name__ == "__main__":
    for fn, b in (("bwii_scale.bw2", scale()), ("bwii_music.bw2", music()), ("bwii_loop.bw2", loop())):
        with open(os.path.join(HERE, fn), "wb") as f: f.write(b)
        print(fn, len(b), "bytes")

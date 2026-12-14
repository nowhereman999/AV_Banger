#!/usr/bin/env python3
"""make_test_tunes.py OUTDIR - generate small, original (public-domain, CC0) test tunes for
every AV_Banger 1.0 chip-music backend: VGM for SN76489 / AY-3-8910 / OPL2 / OPL3 / OPL4-FM /
YM2413 / YM2612 / YM2151, a PSID (C64), an NSF (NES, via game-music-emu), an IMF (AdPlug) and a
4-channel ProTracker MOD (libopenmpt). Each plays an 8-note C-major scale and loops.
Written by Rev for the test AV_Banger, Nov 2026. No third-party data is included."""
import math, os, struct, sys, zlib, gzip

OUT = sys.argv[1] if len(sys.argv) > 1 else "testassets/gen"
os.makedirs(OUT, exist_ok=True)
SCALE = [261.63, 293.66, 329.63, 349.23, 392.00, 440.00, 493.88, 523.25]
NOTE = 11025  # samples per note at 44.1 kHz (0.25 s)

def vgm(name, clocks, setup, note, extra_hdr=None):
    body = bytearray(setup)
    loop_at = len(body)
    for f in SCALE:
        body += note(f)
        body += bytes([0x61]) + struct.pack('<H', NOTE)
    body.append(0x66)
    hdr = bytearray(0x100)
    hdr[0:4] = b'Vgm '
    struct.pack_into('<I', hdr, 0x08, 0x171)
    for off, val in clocks.items():
        if off in (0x78, 0x79, 0x2A, 0x2B): hdr[off] = val
        elif off == 0x28: struct.pack_into('<H', hdr, off, val)
        else: struct.pack_into('<I', hdr, off, val)
    total = NOTE * len(SCALE)
    struct.pack_into('<I', hdr, 0x18, total)
    struct.pack_into('<I', hdr, 0x1C, 0x100 + loop_at - 0x1C)
    struct.pack_into('<I', hdr, 0x20, total)
    struct.pack_into('<I', hdr, 0x34, 0x100 - 0x34)
    data = bytes(hdr) + bytes(body)
    struct.pack_into('<I', bytearray(data), 4, 0)
    data = bytearray(data); struct.pack_into('<I', data, 0x04, len(data) - 4)
    open(os.path.join(OUT, name), 'wb').write(data)

# --- SN76489 (3.579545 MHz)
def sn_note(f):
    n = min(1023, int(3579545 / (32 * f)))
    return bytes([0x50, 0x80 | (n & 15), 0x50, (n >> 4) & 63, 0x50, 0x90])
vgm('001-sn76489.vgm', {0x0C: 3579545, 0x28: 0x0003, 0x2A: 15},
    bytes([0x50, 0x9F, 0x50, 0xBF, 0x50, 0xDF, 0x50, 0xFF]), sn_note)
# --- AY-3-8910 (1.789773 MHz)
def ay_note(f):
    n = int(1789773 / (16 * f))
    return bytes([0xA0, 0, n & 255, 0xA0, 1, n >> 8, 0xA0, 8, 15])
vgm('002-ay8910.vgm', {0x74: 1789773, 0x78: 0x00, 0x79: 0x01}, bytes([0xA0, 7, 0x3E]), ay_note)
# --- OPL2 (YM3812 3.579545 MHz), command 0x5A
def opl_setup(cmd, opl3=False):
    s = bytearray()
    if opl3: s += bytes([0x5F, 0x05, 0x01])
    for r, v in ((0x01, 0x20), (0x20, 0x01), (0x23, 0x01), (0x40, 0x10), (0x43, 0x00), (0x60, 0xF2), (0x63, 0xF2),
                 (0x80, 0x55), (0x83, 0x55), (0xC0, 0x31)):
        s += bytes([cmd, r, v])
    return bytes(s)
def opl_note(cmd, fs):
    def n(f):
        block = 4; fn = int(f * (1 << (20 - block)) / fs)
        return bytes([cmd, 0xB0, 0x00, cmd, 0xA0, fn & 255, cmd, 0xB0, 0x20 | (block << 2) | (fn >> 8)])
    return n
vgm('003-opl2.vgm', {0x50: 3579545}, opl_setup(0x5A), opl_note(0x5A, 3579545 / 72))
vgm('004-opl3.vgm', {0x5C: 14318180}, opl_setup(0x5E, True), opl_note(0x5E, 14318180 / 288))
# --- OPL4 (YMF278B 33.8688 MHz) FM part: command D0 pp aa dd
def d0(port, r, v): return bytes([0xD0, port, r, v])
s4 = d0(1, 0x05, 0x03) + b''.join(d0(0, r, v) for r, v in ((0x20, 1), (0x23, 1), (0x40, 0x10), (0x43, 0), (0x60, 0xF2), (0x63, 0xF2), (0x80, 0x55), (0x83, 0x55), (0xC0, 0x31)))
def opl4_note(f):
    fs = 33868800 / 684; block = 4; fn = int(f * (1 << (20 - block)) / fs)
    return d0(0, 0xB0, 0) + d0(0, 0xA0, fn & 255) + d0(0, 0xB0, 0x20 | (block << 2) | (fn >> 8))
vgm('005-opl4fm.vgm', {0x60: 33868800}, s4, opl4_note)
# --- YM2413 OPLL (3.579545 MHz), instrument 3 piano
def opll_note(f):
    fs = 3579545 / 72; block = 4; fn = int(f * (1 << (19 - block)) / fs)
    return bytes([0x51, 0x20, 0x00, 0x51, 0x10, fn & 255, 0x51, 0x20, 0x10 | (block << 1) | (fn >> 8)])
vgm('006-ym2413.vgm', {0x10: 3579545}, bytes([0x51, 0x30, 0x30]), opll_note)
# --- YM2612 OPN2 (7.670453 MHz): algorithm 7, operator 4 only audible
s = bytearray()
def opn(r, v, p=0): s.extend([0x52 + p, r, v])
opn(0x22, 0); opn(0x27, 0); opn(0x28, 0); opn(0x2B, 0)
for op in (0x30, 0x34, 0x38, 0x3C): opn(op, 0x01)          # DT/MUL
for op, tl in ((0x40, 127), (0x44, 127), (0x48, 127), (0x4C, 0x08)): opn(op, tl)
for b in (0x50, 0x54, 0x58, 0x5C): opn(b, 0x1F)
for b in (0x60, 0x64, 0x68, 0x6C): opn(b, 0x00)
for b in (0x70, 0x74, 0x78, 0x7C): opn(b, 0x00)
for b in (0x80, 0x84, 0x88, 0x8C): opn(b, 0x0F)
opn(0xB0, 0x07); opn(0xB4, 0xC0)
def opn2_note(f):
    fs = 7670453 / 144; block = 4; fn = int(f * (1 << (21 - block)) / fs)
    return bytes([0x52, 0x28, 0x00, 0x52, 0xA4, (block << 3) | (fn >> 8), 0x52, 0xA0, fn & 255, 0x52, 0x28, 0xF0])
vgm('007-ym2612.vgm', {0x2C: 7670453}, bytes(s), opn2_note)
# --- YM2151 OPM (3.579545 MHz): connection 7, KC from note
s = bytearray()
def opm(r, v): s.extend([0x54, r, v])
opm(0x20, 0xC7)  # RL on, FB 0, CON 7
for i, tl in ((0, 127), (8, 127), (16, 127), (24, 0x08)):
    opm(0x40 + i, 0x01); opm(0x60 + i, tl); opm(0x80 + i, 0x1F); opm(0xA0 + i, 0); opm(0xC0 + i, 0); opm(0xE0 + i, 0x0F)
KC = {261.63: (4, 14), 293.66: (4, 1), 329.63: (4, 4), 349.23: (4, 5), 392.00: (4, 8), 440.00: (4, 10), 493.88: (4, 13), 523.25: (4, 14)}
def opm_note(f):
    # OPM note codes: C#=0 D=1 D#=2 E=4 F=5 F#=6 G=8 G#=9 A=10 A#=12 B=13 C(next oct)=14
    o, n = KC[f]
    if f == 261.63: o = 3
    return bytes([0x54, 0x08, 0x00, 0x54, 0x28, (o << 4) | n, 0x54, 0x08, 0x78])
vgm('008-ym2151.vgm', {0x30: 3579545}, bytes(s), opm_note)

# --- PSID v2 (C64), code at $1000, play at 50 Hz VBI
lo = []; hi = []
for f in SCALE:
    n = int(f * 16777216 / 985248); lo.append(n & 255); hi.append(n >> 8)
code = bytearray()
def a(*b): code.extend(b)
# init $1000
a(0xA9, 0x0F, 0x8D, 0x18, 0xD4, 0xA9, 0x09, 0x8D, 0x05, 0xD4, 0xA9, 0xA0, 0x8D, 0x06, 0xD4,
  0xA9, 0x08, 0x8D, 0x03, 0xD4, 0xA9, 0x00, 0x8D, 0x02, 0xD4, 0x8D, 0x80, 0x10, 0x8D, 0x81, 0x10, 0x60)
code.extend(b'\xEA' * (0x20 - len(code)))
# play $1020
a(0xCE, 0x80, 0x10,            # DEC cnt
  0x10, 0x1C,                  # BPL done (+28)
  0xA9, 0x0B, 0x8D, 0x80, 0x10, # cnt = 11 (12 frames = 0.24 s)
  0xA9, 0x40, 0x8D, 0x04, 0xD4, # gate off
  0xAE, 0x81, 0x10,            # LDX idx
  0xBD, 0x90, 0x10, 0x8D, 0x00, 0xD4,
  0xBD, 0x98, 0x10, 0x8D, 0x01, 0xD4,
  0xA9, 0x41, 0x8D, 0x04, 0xD4, # pulse + gate
  0xE8, 0x8A, 0x29, 0x07, 0x8D, 0x81, 0x10,
  0x60)
# fix branch: distance from after BPL (offset 0x25) to RTS
rts = len(code) - 1; bpl_next = 0x20 + 5
code[0x20 + 4] = rts - bpl_next
code.extend(b'\x00' * (0x90 - len(code)))
code.extend(bytes(lo)); code.extend(bytes(hi))
h = bytearray(0x7C)
h[0:4] = b'PSID'; struct.pack_into('>HHHHHHHI', h, 4, 2, 0x7C, 0, 0x1000, 0x1020, 3, 1, 0)   # 3 subtunes (identical; exercises subtune select)
h[0x16:0x16 + 20] = b'SoundBanger test'.ljust(20, b'\0'); h[0x36:0x36 + 3] = b'Rev'; h[0x56:0x56 + 4] = b'2026'
struct.pack_into('>H', h, 0x76, 0x0014)   # flags: PAL, 6581
open(os.path.join(OUT, '010-scale.sid'), 'wb').write(bytes(h) + struct.pack('<H', 0x1000) + bytes(code))

# --- NSF (NES APU pulse 1), code at $8000
nl = []; nh = []
for f in SCALE:
    t = int(1789773 / (16 * f) - 1); nl.append(t & 255); nh.append((t >> 8) | 0x08)
c = bytearray()
def b(*x): c.extend(x)
b(0xA9, 0x01, 0x8D, 0x15, 0x40, 0xA9, 0xBF, 0x8D, 0x00, 0x40, 0xA9, 0x08, 0x8D, 0x01, 0x40,
  0xA9, 0x00, 0x85, 0x00, 0x85, 0x01, 0x60)            # init $8000
c.extend(b'\xEA' * (0x20 - len(c)))
b(0xC6, 0x00, 0x10, 0x13,       # DEC $00 ; BPL done
  0xA9, 0x0E, 0x85, 0x00,       # 15 frames (0.25 s at 60 Hz)
  0xA6, 0x01, 0xBD, 0x80, 0x80, 0x8D, 0x02, 0x40, 0xBD, 0x88, 0x80, 0x8D, 0x03, 0x40,
  0xE8, 0x8A, 0x29, 0x07, 0x85, 0x01,
  0x60)
rts = len(c) - 1; c[0x20 + 3] = rts - (0x20 + 4)
c.extend(b'\x00' * (0x80 - len(c))); c.extend(bytes(nl)); c.extend(bytes(nh))
nh_ = bytearray(0x80)
nh_[0:5] = b'NESM\x1A'; nh_[5] = 1; nh_[6] = 2; nh_[7] = 1
struct.pack_into('<HHH', nh_, 8, 0x8000, 0x8000, 0x8020)
nh_[0x0E:0x0E + 16] = b'SoundBanger test'; nh_[0x2E:0x2E + 3] = b'Rev'; nh_[0x4E:0x4E + 4] = b'2026'
struct.pack_into('<H', nh_, 0x6E, 16639); struct.pack_into('<H', nh_, 0x78, 19997)
open(os.path.join(OUT, '011-scale.nsf'), 'wb').write(bytes(nh_) + bytes(c))

# --- IMF type 0 (AdPlug, 560 Hz ticks)
imf = bytearray()
imf.extend(b'\0\0\0\0')   # type-0 files start with a zero word
def w(r, v, d=0): imf.extend(struct.pack('<BBH', r, v, d))
for r, v in ((0x01, 0x20), (0x20, 1), (0x23, 1), (0x40, 0x10), (0x43, 0), (0x60, 0xF2), (0x63, 0xF2), (0x80, 0x55), (0x83, 0x55), (0xC0, 0x31)):
    w(r, v)
for f in SCALE:
    block = 4; fn = int(f * (1 << (20 - block)) / (3579545 / 72))
    w(0xB0, 0); w(0xA0, fn & 255); w(0xB0, 0x20 | (block << 2) | (fn >> 8), 140)  # 0.25 s
open(os.path.join(OUT, '012-scale.imf'), 'wb').write(bytes(imf))

# --- ProTracker M.K. MOD, 4 channels, 1 pattern
PER = {261.63: 428, 293.66: 381, 329.63: 339, 349.23: 320, 392.00: 285, 440.00: 254, 493.88: 226, 523.25: 214}
m = bytearray(b'SoundBanger test'.ljust(20, b'\0'))
smp = bytes([0x40] * 16 + [0xC0] * 16)        # square, 32 bytes, looped
for i in range(31):
    if i == 0: m += b'square'.ljust(22, b'\0') + struct.pack('>HBBHH', len(smp) // 2, 0, 48, 0, len(smp) // 2)
    else: m += b'\0' * 22 + struct.pack('>HBBHH', 0, 0, 0, 0, 1)
m += bytes([1, 127]) + bytes([0] + [0] * 127) + b'M.K.'
pat = bytearray(64 * 4 * 4)
for row in range(64):
    if row % 2 == 0:
        p = PER[SCALE[(row // 2) % 8]]
        pat[row * 16:row * 16 + 4] = bytes([(p >> 8) & 0x0F, p & 255, 0x10, 0x00])
m += pat + smp
open(os.path.join(OUT, '013-scale.mod'), 'wb').write(bytes(m))

# --- gzip'd VGM (VGZ) copy of the SN76489 tune
open(os.path.join(OUT, '014-sn76489.vgz'), 'wb').write(gzip.compress(open(os.path.join(OUT, '001-sn76489.vgm'), 'rb').read()))
print('wrote test tunes to', OUT)

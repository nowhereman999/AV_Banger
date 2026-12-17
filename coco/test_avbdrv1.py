#!/usr/bin/env python3
"""Emulator test of avbdrv1.asm (AV_Banger 1.x CoCo driver) against a real avbangerd.
Builds the driver both ways: default (AVB_PRESETS off: size + encodings) and AVB_PRESETS=1 (full test);
also AVB_WAKE=1 and AVB_OUTS=1 (1.3 output calls) builds.

Assembles avbdrv1.asm with lwasm, runs it on the MC6809 Python emulator (pip install MC6809,
GPL-3, test-only dependency), and models the CoCo bit-banger wires:
  * $FF20 writes: bit 1 is the TX line; start bit + 8 data bits + stop are decoded into bytes
  * $FF22 reads:  bit 0 is the RX line; reply bytes from the daemon are shifted in bit by bit
Decoded TX bytes go to a private, silent avbangerd (ALSA null, own socket); its replies
come back through the emulated RX line, so AVB_QUERY / AVB_DETECT / AVB_EVENT / AVB_CHIPSTAT
run end to end. Bit timing is NOT modelled here: the cycle schedules come from gen_avbdrv1.py
(same generator logic as avbdrv.asm, whose byte encodings - not bit timing - were checked in XRoar);
use coco/cycle_report.py for the static cycle schedule. This test checks logic and encodings.

  python3 coco/test_avbdrv1.py [--fast] [--lwasm PATH] [--bin ./avbangerd]
"""
import argparse, os, random, re, socket, subprocess, sys, tempfile, time
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import test_v1 as T
from MC6809.components.cpu6809 import CPU
from MC6809.components.memory import Memory
from MC6809.core.configs import BaseConfig

class Cfg(BaseConfig):
    RAM_START = 0x0000; RAM_END = 0x7FFF; ROM_START = 0x8000; ROM_END = 0xFFFF

RET = 0x7FF0
class CoCo:
    def __init__(self, image, org, syms, sock):
        self.cpu = CPU(Memory(Cfg({'verbosity': None, 'trace': None})), Cfg({'verbosity': None, 'trace': None}))
        self.mem = self.cpu.memory; self.mem.load(org, image); self.s = syms; self.sock = sock
        self.txw = []; self.tx = bytearray(); self.rxq = []; self.rx_bits = []; self.fetched = True
        self.mem.add_write_byte_callback(self.w_ff20, 0xFF20)
        self.mem.add_read_byte_callback(self.r_ff20, 0xFF20)
        self.mem.add_read_byte_callback(self.r_ff22, 0xFF22)
        self.ff20 = 0x02
    def r_ff20(self, cyc, op, addr): return self.ff20
    def w_ff20(self, cyc, op, addr, v):
        self.ff20 = v; bit = (v >> 1) & 1
        if not self.txw and bit == 1: return            # idle / AVB_SETDAC
        self.txw.append(bit)
        if len(self.txw) == 10:
            assert self.txw[0] == 0 and self.txw[9] == 1, f'framing {self.txw}'
            b = sum(self.txw[1 + i] << i for i in range(8)); self.txw = []
            self.tx.append(b); self.fetched = False
            if self.sock: self.sock.sendall(bytes([b]))
    def r_ff22(self, cyc, op, addr):
        if not self.rx_bits:
            if not self.fetched and self.sock:            # first poll after a request: get the reply
                self.fetched = True; time.sleep(0.03); data = b''
                self.sock.settimeout(0.4)
                try:
                    data = self.sock.recv(256)
                    self.sock.settimeout(0.05)
                    while True:
                        more = self.sock.recv(256)
                        if not more: break
                        data += more
                except socket.timeout: pass
                for b in data: self.rx_bits += [0] + [(b >> i) & 1 for i in range(8)]
            if not self.rx_bits: return 0xFF
        return 0xFE | self.rx_bits.pop(0)
    def call(self, name, a=0, b=0, x=0, y=0, u=0, limit=3_000_000):
        c = self.cpu
        c.accu_a.set(a); c.accu_b.set(b); c.index_x.set(x); c.index_y.set(y); c.user_stack_pointer.set(u)
        c.set_cc(0x00); sp = 0x7F00 - 2; self.mem.write_word(sp, RET); c.system_stack_pointer.set(sp)
        c.program_counter.set(self.s[name]); c0 = c.cycles; n = 0
        while c.program_counter.value != RET:
            c.get_and_call_next_op(); n += 1
            if n > limit: raise RuntimeError(f'{name}: runaway')
        assert c.system_stack_pointer.value == 0x7F00, f'{name}: stack imbalance'
        return dict(a=c.accu_a.value, b=c.accu_b.value, x=c.index_x.value, y=c.index_y.value, u=c.user_stack_pointer.value,
                    c=c.get_cc_value() & 1, ops=n)
    def peek(self, a, n=1): return bytes(self.mem.read_byte(a + i) for i in range(n))
    def queue(self):
        h = self.peek(self.s['AVB_HEAD'])[0]; t = self.peek(self.s['AVB_TAIL'])[0]; q = self.s['AVB_Q']; out = []
        while t != h: out.append(self.peek(q + t)[0]); t = (t + 1) & (QSIZE - 1)
        return bytes(out)

QSIZE = 128
def fr(cmd, *d): return T.frame(cmd, *d)
# expected encodings (mirror of docs/PROTOCOL_V1.md)
CASES = [
    ('AVB_PLAY',      dict(a=5),               bytes([0x85])),
    ('AVB_PLAY',      dict(a=200),             bytes([0x01, 200])),
    ('AVB_PLAYV',     dict(a=3, b=9),          bytes([0x02, 3, 9, 0xFF, 0])),
    ('AVB_LOOP',      dict(a=7),               bytes([0x02, 0xFF, 7, 0xFF, 1])),
    ('AVB_PLAYVOL',   dict(a=4, b=99),         bytes([0x07, 4, 99])),
    ('AVB_STOPV',     dict(a=2),               bytes([0x03, 2])),
    ('AVB_STOPSFX',   dict(),                  bytes([0x03, 0xFF])),
    ('AVB_VVOL',      dict(a=1, b=50),         bytes([0x04, 1, 50])),
    ('AVB_POOL',      dict(a=8),               bytes([0x05, 8])),
    ('AVB_SFXVOL',    dict(a=180),             bytes([0x06, 180])),
    ('AVB_BUSVOL',    dict(a=4, b=77),         bytes([0x08, 4, 77])),
    ('AVB_MASTER',    dict(a=200),             bytes([0x08, 0, 200])),
    ('AVB_MVOL',      dict(a=10),              bytes([0x08, 1, 10])),
    ('AVB_SONGVOL',   dict(a=11),              bytes([0x08, 2, 11])),
    ('AVB_MIDIVOL',   dict(a=12),              bytes([0x08, 3, 12])),
    ('AVB_CHIPVOL',   dict(a=13),              bytes([0x08, 4, 13])),
    ('AVB_LIVEVOL',   dict(a=14),              bytes([0x08, 5, 14])),
    ('AVB_DUCK',      dict(a=64, b=5),         bytes([0x09, 64, 5])),
    ('AVB_UNDUCK',    dict(a=3),               bytes([0x09, 0xFF, 3])),
    ('AVB_STOPALL',   dict(),                  bytes([0x0A])),
    ('AVB_PAUSEALL',  dict(),                  bytes([0x0B])),
    ('AVB_RESUMEALL', dict(),                  bytes([0x0C])),
    ('AVB_CHIP',      dict(a=13, b=1),         bytes([0x10, 13, 1])),
    ('AVB_CHIPSUB',   dict(a=10, b=2, x=1),    bytes([0x11, 10, 2, 1])),
    ('AVB_CHIPSTOP',  dict(a=20),              bytes([0x12, 20])),
    ('AVB_CHIPPAUSE', dict(),                  bytes([0x13])),
    ('AVB_CHIPRESUME', dict(),                 bytes([0x14])),
    ('AVB_CHIPSW',    dict(a=1, b=5, x=1),     bytes([0x15, 1, 0, 1, 5])),
    ('AVB_CHIPSEL',   dict(a=3),               bytes([0x16, 3])),
    ('AVB_CHIPTEMPO', dict(a=150),             bytes([0x17, 150])),
    ('AVB_SONG',      dict(a=2, b=1),          bytes([0x18, 2, 1])),
    ('AVB_SONGSTOP',  dict(a=10),              bytes([0x19, 10])),
    ('AVB_SONGPAUSE', dict(),                  bytes([0x1A])),
    ('AVB_SONGRESUME', dict(),                 bytes([0x1B])),
    ('AVB_SONGSW',    dict(a=3, b=8, x=1),     bytes([0x1C, 3, 1, 8])),
    ('AVB_SONGTEMPO', dict(a=90),              bytes([0x1D, 90])),
    ('AVB_MUSIC',     dict(a=4),               bytes([0x20, 4, 0])),
    ('AVB_MLOOP',     dict(a=4),               bytes([0x20, 4, 1])),
    ('AVB_MSTOP',     dict(),                  bytes([0x21])),
    ('AVB_MPAUSE',    dict(),                  bytes([0x22])),
    ('AVB_MRESUME',   dict(),                  bytes([0x23])),
    ('AVB_NOTEON',    dict(a=19, b=60, x=300), bytes([0x28, 3, 0x93, 60, 300 & 127])),
    ('AVB_NOTEOFF',   dict(a=3, b=60),         bytes([0x28, 3, 0x83, 60, 0x40])),
    ('AVB_PROG',      dict(a=9, b=33),         bytes([0x28, 2, 0xC9, 33])),
    ('AVB_CC',        dict(a=0, b=7, x=100),   bytes([0x28, 3, 0xB0, 7, 100])),
    ('AVB_BEND',      dict(a=1, x=8192),       bytes([0x28, 3, 0xE1, 0, 64])),
    ('AVB_MPANIC',    dict(),                  bytes([0x29])),
    ('AVB_LCATTACH',  dict(a=0, b=1),          bytes([0x30, 0, 1])),
    ('AVB_LCSEL',     dict(a=2),               bytes([0x38, 2])),
    ('AVB_LCW',       dict(a=7, b=0x3E),       bytes([0x37, 7, 0x3E])),
    ('AVB_LCD',       dict(a=0x9F),            bytes([0x39, 0x9F])),
    ('AVB_LCVOL',     dict(a=1, b=200, x=128), bytes([0x34, 1, 200, 128])),
    ('AVB_LCRESET',   dict(a=1),               bytes([0x35, 1])),
    ('AVB_TICK',      dict(),                  bytes([0x36])),
    ('AVB_CUE',       dict(a=1, x=1000),       fr(0x20, 1, 0, 0, 0x03, 0xE8)),
    ('AVB_CUEROW',    dict(a=2, b=0, x=16),    fr(0x20, 2, 1, 0, 16)),
    ('AVB_CUECLR',    dict(),                  fr(0x21)),
    ('AVB_MONO',      dict(a=1),               fr(0x26, 1)),
    ('AVB_TICKRATE',  dict(x=6000),            fr(0x24, 0x17, 0x70)),
    ('AVB_CHIP16',    dict(x=300, b=1),        fr(0x27, 1, 44, 0, 1)),
]
OUTREG = {'AVB_PENDING': 'a'}

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--fast', action='store_true')
    ap.add_argument('--lwasm', default=os.environ.get('LWASM', 'lwasm')); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd'))
    ap.add_argument('--offline',action='store_true',help='Run local assembly and encoding checks only')
    a = ap.parse_args()
    td = tempfile.mkdtemp(prefix='avbdrv1-')
    generated = subprocess.check_output([sys.executable, 'gen_avbdrv1.py'], cwd=HERE)
    with open(os.path.join(HERE, 'avbdrv1.asm'), 'rb') as source:
        assert generated == source.read(), 'Regenerate avbdrv1.asm'
    def assemble(presets, tag, extra=()):
        src = os.path.join(td, f't{tag}.asm')
        open(src, 'w').write(f' org $3000\nAVB_QSIZE equ {QSIZE}\n include {HERE}/avbdrv1.asm\nPOOL fcb 1,0,2,0\nREGS fcb 7,$3E,8,15\nDATA fcb $8E,$0D,$90\nSFX4 fcb 3,1,200,4\nPP8 fcb 2,0,3,1,1,0,$09,$C4\n end\n')
        cmd = [a.lwasm, '-9', '-r', '-DFAST=%d' % a.fast, '--symbol-dump=' + os.path.join(td, f's{tag}.txt'), '-o', os.path.join(td, f't{tag}.bin'), src]
        if presets is not None: cmd.insert(3, '-DAVB_PRESETS=%d' % presets)
        for e in extra: cmd.insert(3, e)
        subprocess.run(cmd, check=True)
        sy = {}
        for line in open(os.path.join(td, f's{tag}.txt')):
            mm = re.match(r'(\S+)\s+(?:EQU|equ)\s+\$([0-9A-Fa-f]+)', line)
            if mm: sy[mm.group(1)] = int(mm.group(2), 16)
        return open(os.path.join(td, f't{tag}.bin'), 'rb').read(), sy
    # --- presets OFF (default build, what games such as CoCoWar include)
    img0, sy0 = assemble(None, 'd'); img0b, _ = assemble(0, 'z')
    image, syms = assemble(1, 'p')
    n0 = sy0['POOL'] - 0x3000; n1 = syms['POOL'] - 0x3000
    print(f'avbdrv1 ({"FAST" if a.fast else "0.89 MHz"}): code+vars {n0} bytes (default, AVB_PRESETS off), {n1} bytes (AVB_PRESETS=1)')
    T.check('default build == AVB_PRESETS=0 build (byte-identical)', img0 == img0b)
    T.check('AVB_PRESETS off: no AVB_LCPRESET / AVB_PR / AVB_P_* / AVB_T_* symbols',
            not any(k == 'AVB_LCPRESET' or k == 'AVB_PR' or k == 'avb_prtab' or k.startswith(('AVB_P_', 'AVB_T_')) for k in sy0), [k for k in sy0 if 'PR' in k.upper()][:5])
    T.check('AVB_PRESETS=1 adds exactly 197 bytes (190 code/tables + 7 vars)', n1 - n0 == 197, n1 - n0)
    m0 = CoCo(img0, 0x3000, sy0, None); m0.call('AVB_INIT'); bad = []
    for name, regs, exp in CASES:
        m0.call(name, **regs); got = m0.queue(); m0.mem.write_byte(sy0['AVB_TAIL'], m0.peek(sy0['AVB_HEAD'])[0])
        if got != exp: bad.append(name)
    T.check(f'AVB_PRESETS off: all {len(CASES)} fixed-encoding calls unchanged', not bad, bad)
    # --- Pin the V1.2.0 low-origin build at ORG $0010, SETDP $3E
    import hashlib
    cw = os.path.join(td, 'cw.asm'); open(cw, 'w').write(f' ORG $0010\n SETDP $3E\nS:\n INCLUDE "{HERE}/avbdrv1.asm"\nE:\n END\n')
    subprocess.run([a.lwasm, '-9', '-f', 'raw', '-DFAST=%d' % a.fast, '-o', cw + '.bin', cw], check=True)
    cwb = open(cw + '.bin', 'rb').read(); h = hashlib.sha256(cwb).hexdigest()
    want = ('9a0f73d2138b58bf', 1905) if a.fast else ('f21a73d7f278eb90', 1827)
    T.check(f'default driver at ORG $0010 / SETDP $3E matches V1.2.0 ({want[1]} bytes, sha256 {want[0]}...)',
            h.startswith(want[0]) and len(cwb) == want[1], f'{len(cwb)} bytes {h[:16]}')
    # --- AVB_WAKE=1: AVB_HELLO = ~60 ms BREAK then ~100 ms idle, registers and IRQ mask kept
    imgw, syw = assemble(None, 'w', ['-DAVB_WAKE=1'])
    T.check('AVB_WAKE off: no AVB_HELLO symbol', 'AVB_HELLO' not in sy0)
    T.check('AVB_WAKE=1 adds 38 bytes', syw['POOL'] - 0x3000 - n0 == 38, syw['POOL'] - 0x3000 - n0)
    class Probe(CoCo):
        def w_ff20(self, cyc, op, addr, v): self.ff20 = v; self.edges.append((self.cpu.cycles, (v >> 1) & 1))
    pw = Probe(imgw, 0x3000, syw, None); pw.edges = []; pw.call('AVB_INIT'); pw.call('AVB_RAW', a=0x85)
    c0 = pw.cpu.cycles; r = pw.call('AVB_HELLO', a=0x12, x=0x3456, limit=500000); c1 = pw.cpu.cycles
    lows = [i for i, e in enumerate(pw.edges) if e[1] == 0]
    # The MC6809 emulator counts a 'leax -1,x / bne' pass as 11 cycles; the 6809 datasheet and
    # lwasm's cycle table say 5 + 3 = 8, so emulator cycles are scaled by 8/11 for real time.
    clk = 894886 * (2 if a.fast else 1) * 11 / 8
    # the queued 85 goes out first (start + 8 data bits + stop), then the BREAK
    br = [e for e in pw.edges if e[0] > c0]
    brk = [(i, e) for i, e in enumerate(br) if e[1] == 0]
    i0 = brk[-1][0] if brk else 0
    lo_ms = (br[i0 + 1][0] - br[i0][0]) / clk * 1000 if brk and i0 + 1 < len(br) else 0
    tot_ms = (c1 - br[i0][0]) / clk * 1000 if brk else 0
    T.check('AVB_HELLO: queue flushed first, BREAK ~60 ms', pw.queue() == b'' and 55 < lo_ms < 65, f'{lo_ms:.1f} ms low')
    T.check('AVB_HELLO: then idle ~100 ms (mark), returns', br[-1][1] == 1 and 150 < tot_ms < 170, f'{tot_ms:.1f} ms total')
    T.check('AVB_HELLO: registers preserved', r['a'] == 0x12 and r['x'] == 0x3456 and r['c'] == 0, r)
    # --- AVB_OUTS=1: 1.3 output calls (off by default)
    imgo, syo = assemble(None, 'o', ['-DAVB_OUTS=1'])
    OUTCALLS = ('AVB_PAN', 'AVB_PLAYAT', 'AVB_PLAYSPK', 'AVB_PLAYROOM', 'AVB_OUTVOL', 'AVB_SPKVOL', 'AVB_VOUT', 'AVB_ROUTE', 'AVB_ANGLE', 'AVB_OUTQ', 'AVB_ROUTEM', 'AVB_ROUTES', 'AVB_PLACE', 'AVB_PLACES')
    T.check('AVB_OUTS off: none of the 1.3 output symbols', not any(k in sy0 for k in OUTCALLS))
    no = syo['POOL'] - 0x3000 - n0
    T.check('AVB_OUTS=1 adds 136 bytes (code only, no vars; 100 + 24 multi-route + 12 bus placement)', no == 136, f'+{no} bytes')
    mo = CoCo(imgo, 0x3000, syo, None); mo.call('AVB_INIT'); rnd = random.Random(3)
    sx = syo['SFX4']                                   # 3,1,200,4
    OCASES = [
        ('AVB_PAN',      dict(a=2, b=0x00),  bytes([0x0D, 2, 0x00])),
        ('AVB_VOUT',     dict(a=2, b=1),     bytes([0x3A, 2, 1])),
        ('AVB_ROUTE',    dict(a=4, b=8),     bytes([0x3B, 4, 8])),
        ('AVB_ROUTEM',   dict(a=2, x=0x0103), bytes([0x24, 2, 0x01, 0x03])),
        ('AVB_ROUTEM',   dict(a=0, x=0x8020), bytes([0x24, 0, 0x80, 0x20])),
        ('AVB_PLACE',    dict(a=2, x=0x0180), bytes([0x25, 2, 0x01, 0x80])),
        ('AVB_PLACE',    dict(a=0, x=0x03FB), bytes([0x25, 0, 0x03, 0xFB])),
        ('AVB_PLACE',    dict(a=4, x=0x0000), bytes([0x25, 4, 0x00, 0x00])),
        ('AVB_ANGLE',    dict(a=1, b=0x80),  bytes([0x3F, 1, 0x80])),
        ('AVB_PLAYAT',   dict(x=sx),         bytes([0x0E, 3, 1, 200, 4])),
        ('AVB_PLAYSPK',  dict(x=sx),         bytes([0x3C, 3, 1, 200, 4])),
        ('AVB_PLAYROOM', dict(x=sx),         bytes([0x3D, 3, 1, 200, 4])),
        ('AVB_OUTVOL',   dict(x=sx),         bytes([0x0F, 3, 1, 200])),
        ('AVB_SPKVOL',   dict(x=sx),         bytes([0x3E, 3, 1, 200])),
    ]
    for name, regs, exp in OCASES:
        r0 = dict(a=0, b=0, x=rnd.randrange(65536), y=rnd.randrange(65536), u=rnd.randrange(65536)); r0.update(regs)
        r = mo.call(name, **r0); got = mo.queue(); mo.mem.write_byte(syo['AVB_TAIL'], mo.peek(syo['AVB_HEAD'])[0])
        keep = all(r[k] == r0[k] & (0xFF if k in 'ab' else 0xFFFF) for k in ('a', 'b', 'x', 'y', 'u'))
        T.check(f'AVB_OUTS {name:12s} -> {exp.hex(" ")}', got == exp and r['c'] == 0 and keep, '' if got == exp else f'got {got.hex(" ")}' + ('' if keep else ' REGS CHANGED'))
    bad = []
    for name, regs, exp in CASES:
        mo.call(name, **regs); got = mo.queue(); mo.mem.write_byte(syo['AVB_TAIL'], mo.peek(syo['AVB_HEAD'])[0])
        if got != exp: bad.append(name)
    T.check(f'AVB_OUTS=1: all {len(CASES)} existing calls unchanged', not bad, bad)
    # --- AVB_SEEKS=1: 1.4 position calls (off by default)
    imgs, sys_ = assemble(None, 's', ['-DAVB_SEEKS=1'])
    SEEKCALLS = ('AVB_SEEK', 'AVB_SEEKPC', 'AVB_PLAYPOS', 'AVB_POS')
    T.check('AVB_SEEKS off: none of the 1.4 position symbols', not any(k in sy0 for k in SEEKCALLS) and not any(k in syo for k in SEEKCALLS))
    ns = sys_['POOL'] - 0x3000 - n0
    T.check('AVB_SEEKS=1 adds 73 bytes (code only, no vars)', ns == 73, f'+{ns} bytes')
    ms = CoCo(imgs, 0x3000, sys_, None); ms.call('AVB_INIT')
    SCASES = [
        ('AVB_SEEK',    dict(a=1, b=0x02, x=0x49F0), bytes([0x26, 1, 0, 0x02, 0x49, 0xF0])),      # 150000 ms = 2:30
        ('AVB_SEEK',    dict(a=2, b=0x00, x=0x0000), bytes([0x26, 2, 0, 0, 0, 0])),
        ('AVB_SEEKPC',  dict(a=2, x=5000),           bytes([0x26, 2, 1, 0, 0x13, 0x88])),           # 50%
        ('AVB_PLAYPOS', dict(x=sys_['PP8']),         bytes([0x27, 2, 0, 3, 1, 1, 0, 0x09, 0xC4])),  # song 3 looped at 25%
    ]
    for name, regs, exp in SCASES:
        r0 = dict(a=0, b=0, x=rnd.randrange(65536), y=rnd.randrange(65536), u=rnd.randrange(65536)); r0.update(regs)
        r = ms.call(name, **r0); got = ms.queue(); ms.mem.write_byte(sys_['AVB_TAIL'], ms.peek(sys_['AVB_HEAD'])[0])
        keep = all(r[k] == r0[k] & (0xFF if k in 'ab' else 0xFFFF) for k in ('a', 'b', 'x', 'y', 'u'))
        T.check(f'AVB_SEEKS {name:12s} -> {exp.hex(" ")}', got == exp and r['c'] == 0 and keep, '' if got == exp else f'got {got.hex(" ")}' + ('' if keep else ' REGS CHANGED'))
    bad = []
    for name, regs, exp in CASES:
        ms.call(name, **regs); got = ms.queue(); ms.mem.write_byte(sys_['AVB_TAIL'], ms.peek(sys_['AVB_HEAD'])[0])
        if got != exp: bad.append(name)
    T.check(f'AVB_SEEKS=1: all {len(CASES)} existing calls unchanged', not bad, bad)
    if a.offline:
        print('Offline checks complete')
        sys.exit(0 if T.ok_all else 1)
    # --- presets ON: full test below
    base = os.path.join(td, 'base'); T.make_base(base, False); d = T.Daemon(a.bin, base)
    # raw byte link to the daemon socket (the emulated wire)
    wire = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); wire.connect(d.sock)
    m = CoCo(image, 0x3000, syms, None)
    try:
        m.call('AVB_INIT')
        # --- encodings + register preservation + queue
        rnd = random.Random(1)
        for name, regs, exp in CASES:
            r0 = dict(a=0, b=0, x=rnd.randrange(65536), y=rnd.randrange(65536), u=rnd.randrange(65536)); r0.update(regs)
            h0 = m.peek(syms['AVB_HEAD'])[0]
            r = m.call(name, **r0)
            got = m.queue(); m.mem.write_byte(syms['AVB_TAIL'], m.peek(syms['AVB_HEAD'])[0])    # drop
            keep = all(r[k] == r0[k] & (0xFF if k in 'ab' else 0xFFFF) for k in ('a', 'b', 'x', 'y', 'u'))
            T.check(f'{name:14s} -> {exp.hex(" ")}', got == exp and r['c'] == 0 and keep, '' if got == exp else f'got {got.hex(" ")}' + ('' if keep else ' REGS CHANGED'))
        # variable-length
        def var(name, regs, exp):
            r = m.call(name, **regs); got = m.queue(); m.mem.write_byte(syms['AVB_TAIL'], m.peek(syms['AVB_HEAD'])[0])
            T.check(f'{name:14s} -> {exp.hex(" ")}', got == exp and r['c'] == 0, f'got {got.hex(" ")}')
        var('AVB_LCREGS', dict(a=2, b=2, x=syms['REGS']), bytes([0x31, 2, 2, 7, 0x3E, 8, 15]))
        var('AVB_LCREGS1', dict(a=1, b=1, x=syms['REGS']), bytes([0x33, 1, 1, 7, 0x3E]))
        var('AVB_LCDATA', dict(a=0, b=3, x=syms['DATA']), bytes([0x32, 0, 3, 0x8E, 0x0D, 0x90]))
        var('AVB_MIDI', dict(b=3, x=syms['DATA']), bytes([0x28, 3, 0x8E, 0x0D, 0x90]))
        var('AVB_SFXX', dict(x=syms['SFX4']), bytes([0x02, 3, 1, 200, 4]))
        var('AVB_FRAME', dict(a=0x0B, b=3, x=syms['DATA']), fr(0x0B, 0x8E, 0x0D, 0x90))
        # CoCo hardware presets: LCCLOCK frame (23 slot type hz32) + LCVOL (34 slot 255 pan) per chip
        def pre(slot, typ, hz, pan): return fr(0x23, slot, typ, *hz.to_bytes(4, 'big')) + bytes([0x34, slot, 255, pan])
        var('AVB_LCPRESET', dict(a=0, b=1), pre(0, 5, 2000000, 128))                          # CoCo PSG
        var('AVB_LCPRESET', dict(a=3, b=2), pre(3, 1, 4000000, 128))                          # Game Master
        var('AVB_LCPRESET', dict(a=1, b=3), pre(1, 4, 1789773, 128))                          # Speech/Sound PSG
        var('AVB_LCPRESET', dict(a=0, b=4), b''.join(pre(i, 4, 894886, p) for i, p in enumerate((0, 0, 255, 255))))  # Symphony 12
        var('AVB_LCPRESET', dict(a=2, b=5), pre(2, 7, 1000000, 128))                          # X-SID
        var('AVB_LCPRESET', dict(a=0, b=6), pre(0, 9, 14318180, 128))                         # MEGA-mini OPL3
        var('AVB_LCPRESET', dict(a=2, b=7), pre(2, 5, 2000000, 128) + pre(3, 10, 3579545, 128))   # SuperSprite FM+
        var('AVB_LCPRESET', dict(a=1, b=8), pre(1, 1, 3579545, 128))                          # SirSound
        r0 = dict(a=0, b=4, x=0x1234, y=0x5678, u=0x9ABC); r = m.call('AVB_LCPRESET', **r0); m.queue(); m.mem.write_byte(syms['AVB_TAIL'], m.peek(syms['AVB_HEAD'])[0])
        T.check('AVB_LCPRESET preserves A B X Y U', all(r[k] == r0[k] for k in r0), r)
        for regs, nm in ((dict(a=0, b=0), 'preset 0'), (dict(a=0, b=9), 'preset 9'), (dict(a=1, b=4), 'Symphony 12 from slot 1'), (dict(a=3, b=7), 'SuperSprite from slot 3')):
            r = m.call('AVB_LCPRESET', **regs); got = m.queue()
            T.check(f'AVB_LCPRESET {nm} -> C=1, nothing queued', r['c'] == 1 and got == b'', got.hex(' '))
        # queue full -> C=1, nothing half-written
        for i in range(200): r = m.call('AVB_CHIPSW', a=1, b=2, x=0)
        full = m.queue(); T.check('queue full: C=1, only whole commands queued', r['c'] == 1 and len(full) % 5 == 0 and m.peek(syms['AVB_DROPS'])[0] > 0, f'{len(full)} bytes')
        m.mem.write_byte(syms['AVB_TAIL'], m.peek(syms['AVB_HEAD'])[0])
        r = m.call('AVB_PENDING'); T.check('AVB_PENDING = 0 after drain', r['a'] == 0)
        # --- TX through the emulated wire into the real daemon
        m.sock = wire
        r = m.call('AVB_DETECT')
        T.check('AVB_DETECT over the wire -> 1.4 + caps', r['c'] == 0 and r['a'] == 1 and r['b'] == 4 and r['x'] & 0x33F == 0x33F, f"A={r['a']} B={r['b']} X=${r['x']:04X} ({r['ops']} ops)")
        mo.sock = wire; r = mo.call('AVB_OUTQ', b=0x5A); oq = mo.peek(syo['AVB_RX'] + 3, 9)
        T.check('AVB_OUTQ (AVB_OUTS=1) over the wire -> 9 bytes, output 0 stereo', r['c'] == 0 and r['a'] == 9 and oq[0] == 2 and r['b'] == 0x5A, oq.hex())
        r = mo.call('AVB_ROUTEM', a=4, x=0x8001); r2 = mo.call('AVB_ROUTES', b=0x33); rq = mo.peek(syo['AVB_RX'] + 3, 10)
        T.check('AVB_ROUTEM + AVB_ROUTES over the wire -> bus 4 = $8001, others $0001', r2['c'] == 0 and r2['a'] == 10 and r2['b'] == 0x33 and rq == bytes([0, 1, 0, 1, 0, 1, 0x80, 1, 0, 1]), rq.hex())
        mo.call('AVB_ROUTEM', a=0, x=1)
        r = mo.call('AVB_PLACE', a=2, x=0x0180); mo.call('AVB_PLACE', a=4, x=0x0202); r2 = mo.call('AVB_PLACES', b=0x44); pq = mo.peek(syo['AVB_RX'] + 3, 10)
        T.check('AVB_PLACE + AVB_PLACES over the wire -> songs 01 80 (behind), chip 02 02 (sub)', r2['c'] == 0 and r2['a'] == 10 and r2['b'] == 0x44
                and pq == bytes([0, 0, 1, 0x80, 0, 0, 2, 2, 0, 0]), pq.hex())
        mo.call('AVB_PLACE', a=0, x=0)
        r = mo.call('AVB_DETECT'); T.check('AVB_DETECT caps has CAP_OUTPUTS $8000', r['c'] == 0 and r['x'] & 0x8000, f"X=${r['x']:04X}")
        ms.sock = wire; r = ms.call('AVB_QUERY', a=0x0D, b=0); c2 = ms.peek(sys_['AVB_RX'] + 3, 2)
        T.check('CAPS2 over the wire has the 1.4 seek bit $0100', r['c'] == 0 and c2[0] & 0x01, c2.hex())
        r = ms.call('AVB_POS', a=1, b=0x66, x=0x1234); pq = ms.peek(sys_['AVB_RX'] + 3, 10)
        T.check('AVB_POS (AVB_SEEKS=1) over the wire -> 10 bytes: bus 1 stopped at 0', r['c'] == 0 and r['a'] == 10 and r['b'] == 0x66 and r['x'] == 0x1234
                and pq == bytes([1, 0, 0, 0, 0, 0, 0, 0, 0, 0]), pq.hex())
        r = ms.call('AVB_SEEK', a=3, b=0, x=10)                # bus 3: refused with a log line, link stays in sync
        r = ms.call('AVB_POS', a=2); pq = ms.peek(sys_['AVB_RX'] + 3, 10)
        T.check('AVB_SEEK on bus 3 ignored, link in sync (AVB_POS bus 2 answers)', r['c'] == 0 and r['a'] == 10 and pq[0] == 2, pq.hex())
        m.call('AVB_CHIP', a=13, b=1); m.call('AVB_CUE', a=3, x=500)
        before = len(m.tx)
        sent = []
        for _ in range(4): m.call('AVB_SERVICE'); sent.append(len(m.tx) - before - sum(sent))   # 4 frames, budget 4
        T.check('AVB_SERVICE: budget 4 bytes per call (12 queued -> 4,4,4,0)', sent == [4, 4, 4, 0], sent)
        m.call('AVB_FLUSH'); time.sleep(1.2)
        r = m.call('AVB_CHIPSTAT')
        T.check('AVB_CHIPSTAT -> playing+loop, tune 13, order/row in X', r['c'] == 0 and r['a'] == 0x81 and r['b'] == 13, f"A=${r['a']:02X} B={r['b']} X=${r['x']:04X}")
        evs = []
        for _ in range(4):
            r = m.call('AVB_EVENT')
            if r['c'] or r['a'] == 0: break
            evs.append((r['a'], r['b'], r['x']))
        T.check('AVB_EVENT -> CUE id 3 (bus 4)', (6, 3, 0x0400) in evs, evs)
        r = m.call('AVB_EVENT'); T.check('AVB_EVENT empty -> A=0 C=0', r['c'] == 0 and r['a'] == 0)
        r = m.call('AVB_STATUS'); T.check('AVB_STATUS -> chip state 1', r['c'] == 0 and r['a'] == 1, r)
        m.call('AVB_LCATTACH', a=0, b=1); m.call('AVB_LCDATA', a=0, b=3, x=syms['DATA']); m.call('AVB_FLUSH'); time.sleep(0.2)
        r = m.call('AVB_QUERY', a=0x0A, b=0); lv = m.peek(syms['AVB_RX'] + 3, 8)
        T.check('AVB_QUERY LIVESTAT -> slot 0 SN76489, writes counted', r['c'] == 0 and r['a'] == 8 and lv[0] == 1 and lv[6] >= 3, lv.hex())
        m.call('AVB_LCPRESET', a=0, b=4); m.call('AVB_FLUSH'); time.sleep(0.2)
        r = m.call('AVB_QUERY', a=0x0A, b=0); lv = m.peek(syms['AVB_RX'] + 3, 8)
        T.check('AVB_LCPRESET Symphony 12 over the wire -> slots 0-3 AY-3-8910', r['c'] == 0 and list(lv[:4]) == [4, 4, 4, 4], lv.hex())
        m.call('AVB_LCPRESET', a=0, b=7); m.call('AVB_LCPRESET', a=2, b=6); m.call('AVB_FLUSH'); time.sleep(0.2)
        r = m.call('AVB_QUERY', a=0x0A, b=0); lv = m.peek(syms['AVB_RX'] + 3, 8)
        T.check('AVB_LCPRESET SuperSprite FM+ (0) + MEGA-mini (2) -> YM2149 YM2413 OPL3 AY', r['c'] == 0 and list(lv[:4]) == [5, 10, 9, 4], lv.hex())
        for i in range(4): m.call('AVB_LCRESET', a=i)
        r = m.call('AVB_QUERY', a=0x07, b=2, x=syms['POOL'] + 1)       # CHIPINFO 00 02? use DATA-less: tune 0x0002
        T.check('AVB_QUERY CHIPINFO (variable length reply)', r['c'] == 0 and r['a'] >= 3, m.peek(syms['AVB_RX'], 4 + r['a']).hex(' '))
        m.call('AVB_STOPALL'); m.call('AVB_FLUSH'); time.sleep(0.2)
        r = m.call('AVB_CHIPSTAT'); T.check('AVB_STOPALL -> chip stopped', r['c'] == 0 and r['a'] == 0)
        # no daemon answer -> timeout, C=1
        m.sock = None; m.fetched = True
        r = m.call('AVB_DETECT', limit=20_000_000); T.check('AVB_DETECT with no Pi -> C=1', r['c'] == 1 and r['a'] == 0, f"{r['ops']} ops")
    finally:
        wire.close(); d.stop()
    print('ALL PASS' if T.ok_all else 'SOME FAILED')
    sys.exit(0 if T.ok_all else 1)

if __name__ == '__main__':
    main()

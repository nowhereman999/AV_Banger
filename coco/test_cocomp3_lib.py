#!/usr/bin/env python3
"""test_cocomp3_lib.py - run the test CoCoMp3 library (not part of this tree) on the MC6809
emulator against AV_Banger's CoCoMp3 mode. GPL-2.0-or-later (this harness only).

The library's licence is not settled, so it is never copied here: pass the path of your own
copy of its LWASM source (the "compiler version" with SendToCoCoMP3). The harness assembles it
with lwasm at $1000, runs it cycle by cycle (0.894886 MHz) and wires the bit-banger to the
co-simulation of tools/test_cocomp3.py: $FF20 bit 1 drives the CoCo TX line seen by the Pi's
PL011 model (src/avbmode.c + src/dy.c with a fake player), $FF22 bit 0 reads the Pi TX line
(CoCoMp3 polarity: replies bit-banged inverted, BREAK while idle).

  python3 coco/test_cocomp3_lib.py --lib /path/to/CoCoMP3-library.asm [--lwasm PATH]
Skips (exit 0) without --lib, lwasm or the MC6809 package.
"""
import argparse, os, re, shutil, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, 'tools'))

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--lib'); ap.add_argument('--lwasm', default=os.environ.get('LWASM', 'lwasm'))
    a = ap.parse_args()
    lw = shutil.which(a.lwasm) or (a.lwasm if os.path.exists(a.lwasm) else None)
    try:
        from MC6809.components.cpu6809 import CPU
        from MC6809.components.memory import Memory
        from MC6809.core.configs import BaseConfig
    except ImportError: CPU = None
    if not a.lib or not lw or not CPU:
        print('SKIP  CoCoMp3 library emulator test (needs --lib, lwasm and MC6809)'); return 0
    import test_cocomp3 as T
    work = tempfile.mkdtemp(prefix='avbdylib-')
    src = os.path.join(work, 'run.asm')
    with open(src, 'w') as f:
        f.write(f'    OPT c\n    ORG $1000\n    INCLUDE "{os.path.abspath(a.lib)}"\nPATHSTR FCC "/FOLDER02/00001*MP3"\nPATHEND\n'
                '* the BASIC compiler runtime provides SetCPUSpeed; normal speed here\nSetCPUSpeed RTS\n')
    binf = os.path.join(work, 'run.bin'); symf = os.path.join(work, 'run.sym')
    lstf = os.path.join(work, 'run.lst')
    subprocess.check_call([lw, '--6809', '--raw', '-o', binf, '--list=' + lstf, '--symbol-dump=' + symf, src], stdout=subprocess.DEVNULL)
    # real 6809 cycle counts per instruction from the lwasm listing (the Python emulator's own
    # counts are not cycle exact); [n(m)] = long branch, m when taken
    cycles = {}
    for line in open(lstf):
        m = re.match(r'^([0-9A-F]{4}) [0-9A-F]+\s+\(.*?\):\d+ \[(\d+)(?:\((\d+)\))?\]', line)
        if m: cycles[int(m.group(1), 16)] = (int(m.group(2)), int(m.group(3) or m.group(2)))
    syms = {}
    for line in open(symf):
        p = line.replace('EQU', ' ').split()
        if len(p) >= 2 and p[1].startswith('$'): syms[p[0]] = int(p[1][1:], 16)
    image = open(binf, 'rb').read()

    class Cfg(BaseConfig):
        RAM_START = 0x0000; RAM_END = 0x7FFF; ROM_START = 0x8000; ROM_END = 0xFFFF
    CYC = T.CYC; RET = 0x7FF0

    class CoCo:
        def __init__(self, sim):
            cfg = Cfg({'verbosity': None, 'trace': None})
            self.cpu = CPU(Memory(cfg), cfg); self.mem = self.cpu.memory; self.mem.load(0x1000, image)
            self.sim = sim; self.t0 = sim.now; self.real = 0; self.late = 0; self.io = {}
            for adr in range(0xFF00, 0x10000):
                self.mem.add_read_byte_callback(self.rd, adr); self.mem.add_write_byte_callback(self.wr, adr)
        def t(self): return self.t0 + (self.real + self.late) * CYC
        def rd(self, cyc, op, adr):
            if adr == 0xFF22:
                t = self.t(); self.sim.run_to(t)
                return 0xFE | self.sim.pi.level(t)
            return self.io.get(adr, 0)
        def wr(self, cyc, op, adr, v):
            self.io[adr] = v
            if adr == 0xFF20 and (self.io.get(0xFF21, 0) & 4):
                t = self.t(); self.sim.run_to(t); self.sim.co.set(max(t, self.sim.now), (v >> 1) & 1)
        def call(self, a, b=0, x=0, limit=20_000_000):
            c = self.cpu
            c.accu_a.set(a); c.accu_b.set(b); c.index_x.set(x); c.set_cc(0x00)
            sp = 0x7F00 - 2; self.mem.write_word(sp, RET); c.system_stack_pointer.set(sp)
            c.program_counter.set(syms['SendToCoCoMP3']); self.t0 = self.sim.now; self.real = 0; n = 0
            while c.program_counter.value != RET:
                pc = c.program_counter.value; e0 = c.cycles
                nt = cycles.get(pc)
                self.late = (nt[0] - 1) if nt else 0          # the bus access is on the last cycle
                c.get_and_call_next_op(); n += 1
                if nt: self.real += nt[1] if (nt[0] != nt[1] and c.program_counter.value != pc + 4) else nt[0]
                elif self.mem.read_byte(pc) == 0x34: self.real += 5            # FCB $34,$00 = PSHS #0
                else: self.real += c.cycles - e0
                if n > limit: raise RuntimeError('runaway')
            self.sim.run_to(self.t())
            d = (c.accu_a.value << 8) | c.accu_b.value
            return d - 0x10000 if d & 0x8000 else d

    root = T.make_card(['00001.mp3', '00002.mp3', 'FOLDER02/00001.mp3'])
    def wait(sim, ms): sim.run(sim.now / 1000 + ms)
    for label, kw in (('cold AUTO', {}), ('-Y on', {'home': True})):
        sim = T.DySim(root, **kw); wait(sim, 30)
        cc = CoCo(sim)
        r = cc.call(0x80)
        T.check(f'library on the 6809, {label}: CoCoMp3_TEST ($80) = 0', r == 0 and sim.mode() == 'COCOMP3', f'{r} {sim.modes}')
        wait(sim, 2); r = cc.call(0x0C); T.check(f'{label}: GET_NUMBER_OF_TRACKS = 3', r == 3, f'{r}')
        wait(sim, 2); cc.call(0x07, x=2); wait(sim, 2)
        r = cc.call(0x0D); T.check(f'{label}: PLAY_TRACK_NUMBER 2, GET_CURRENT_TRACK = 2', r == 2 and sim.player.tag == 2, f'{r} {sim.player.plays}')
        r = cc.call(0x01); T.check(f'{label}: GET_PLAY_STATUS = 1 (playing)', r == 1, f'{r}')
        p = syms['PATHSTR']; cc.call(0x08, b=syms['PATHEND'] - p, x=p); wait(sim, 2)
        r = cc.call(0x0D); T.check(f'{label}: PLAY_TRACK "/FOLDER02/00001*MP3" -> track 3', r == 3, f'{r}')
        cc.call(0x13, x=12); wait(sim, 10); T.check(f'{label}: SET_VOL 12', T.lib.dy_volume(sim.player.d) == 12)
        cc.call(0x18, x=1); wait(sim, 10); T.check(f'{label}: CYCLE_MODE_SETTING 1', T.lib.dy_mode(sim.player.d) == 1)
        sim.player.pos = 4321; cc.call(0x16, x=1); wait(sim, 10)
        r = cc.call(0x0D); T.check(f'{label}: SET_TRACK_INTERLUDE 1 plays track 1', r == 1 and T.lib.dy_interlude(sim.player.d) == 1, f'{r}')
        sim.player.finish(); r = cc.call(0x0D)
        T.check(f'{label}: after the interlude track 3 resumes at 4321 ms', r == 3 and sim.player.start == 4321, f'{r} {sim.player.plays}')
        cc.call(0x04); wait(sim, 2); r = cc.call(0x01); T.check(f'{label}: STOP, status 0', r == 0, f'{r}')
    print('ALL PASS' if not T.FAILS else f'{len(T.FAILS)} FAILED: {T.FAILS}')
    return 1 if T.FAILS else 0

if __name__ == '__main__':
    sys.argv = sys.argv[:1] + [x for x in sys.argv[1:]]
    sys.exit(main())

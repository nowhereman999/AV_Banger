#!/usr/bin/env python3
"""test_sticky_speed.py - REV-16: the BASIC speed is sticky (GPL-2.0-or-later). No hardware, no sound.

Once a good BASIC line has run (BASIC MODE or any command), or after BAUD n, the Pi keeps that speed through any
silence (no 15 s idle drop, -I 0 is the default). It looks again only on clear evidence of another speed:
  R1  3 or more bad bytes (breaks, framing errors, non-text bytes) in one burst
  R2  a second small bad burst (1-2 bad bytes) within 10 s, with no good line between
or on an ML hello (one lone BREAK), RESET, stop-all, or -I SEC when set (the old idle, optional).
After R1/R2 a USB adapter gets the REV-12b alternating windows (old speed first) for at most 15 s.

Part 1 uses the bit-level co-simulation of test_basic.py (src/avbmode.c as a shared library, PL011 and the five
USB adapter models); part 2 runs a private avbangerd on a pty (no -I = the new default).
  python3 tools/test_sticky_speed.py [-v] [--bin ./avbangerd]"""
import os, sys, time
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import test_basic as tb
from test_basic import Sim, Basic, ML, run_actor, check, FAILS, parse
tb.lib.avbmode_sticky.argtypes = [tb.C.c_void_p]

MODELS = (None, 'exact', 'first', 'long', 'late', 'drop')
def tag(u): return 'PL011' if u is None else 'USB ' + u
def modes(sim): return [s for _, s in sim.logs if s.startswith('link: AUTO') or 'speed lost' in s]

def session(usb, baud, first, pause_ms, second, seed=1, silent=None, idle=0, start_ms=37, gap_ms=30):
    sim = Sim(usb=usb, seed=seed, basic_idle=idle)
    b = Basic(first, baud, start_ms=start_ms); sim.run(start_ms, [b]); run_actor(sim, b, start_ms + 12000)
    n1 = len(sim.proto.cmds); t = sim.now / 1000 + pause_ms
    sim.run(t)
    st = (sim.mode(), sim.baud, sim.brk, tb.lib.avbmode_sticky(sim.m))
    sim.silent = silent                                 # REV-12 adapter model: blind to `silent`-baud text below that speed
    b2 = Basic(second[1], second[0], start_ms=t, gap_ms=gap_ms); sim.run(t, [b2]); run_actor(sim, b2, t + 15000)
    return sim, st, sim.proto.cmds[n1:]

def parser_tests():
    for s, want_fl in (('BAUD 600', 8), ('BAUD 9600', 16), ('bd 9600', 16), ('BD600', 8), ('BAUD 1200', 4), ('BAUD', 4), ('BAUD 96000', 4)):
        c, b, fl = parse(s)
        check(f'parser: "{s}" -> flags {want_fl}, no protocol bytes', fl == want_fl and b == b'', (c, b, fl))
    c, b, fl = parse('S 5:BAUD 9600')
    check('parser: "S 5:BAUD 9600" -> SFX 5 and the BAUD flag', fl == 16 and b == bytes([1, 5]), (c, b, fl))

def idle_tests():
    # the REV-15 bug, gone: no line for 60 s, then "L 97" arrives whole, at once, on every port model
    for baud in (600, 9600):
        for usb in MODELS:
            bad = []
            for k in range(3):
                sim, st, got = session(usb, baud, ['BASIC MODE', 'VOL 6,15'], 60000 + 37 * k, (baud, ['L 97', 'S 1']), seed=k, start_ms=37 + 23 * k)
                ok = st[0] == 'BASIC' and st[1] == baud and st[2] == 1 and st[3] == baud and got == [(0x18, 97, 1), (1, 1)] and not modes(sim)
                if not ok: bad.append((k, st, got, modes(sim)[:2]))
            check(f'{tag(usb)} BASIC {baud}: 60 s with no line keeps BASIC {baud} + READY; "L 97" then arrives whole', not bad, bad[:1])
    # -I 15 explicitly (the old behaviour, now optional): the idle drop still happens
    sim, st, got = session(None, 9600, ['BASIC MODE', 'S5'], 16000, (9600, ['SONG 4', 'S6']), idle=15000)
    check('-I 15 (optional): BASIC idle -> AUTO after 15 s as before; "SONG 4" restored afterwards', st[0] == 'AUTO' and got == [(0x18, 4, 0), (1, 6)], (st, got))
    # sticky log once per session, not per line; no warnings on a quiet link
    sim, st, got = session(None, 600, ['BASIC MODE', 'S1', 'S2', 'S3'], 30000, (600, ['S4']))
    conf = [s for _, s in sim.logs if 'confirmed' in s]
    check('one "speed 600 confirmed" log line for the session, no noise/idle lines', len(conf) == 1 and not [s for _, s in sim.logs if 'noise' in s or 'idle' in s], conf)

def baud_tests():
    # BAUD 9600 after a 600 session: the very next 9600 line runs, even on an adapter that cannot see 9600 at 600 (REV-12 silent)
    for usb in MODELS:
        bad = []
        for k in range(3):
            sim, st, got = session(usb, 600, ['BASIC MODE', 'S1', 'BAUD 9600'], 2000 + 41 * k, (9600, ['WHERE 0', 'S2']), seed=k, silent=9600)
            if not (st[1] == 9600 and st[3] == 9600 and got == [('frame', 0x13, bytes([0, 0, 0, 0])), (1, 2)]): bad.append((k, st, got))
        check(f'{tag(usb)}: BAUD 9600 then 9600 lines (adapter blind to 9600 at 600): WHERE 0 is the first command through', not bad, bad[:1])
    for usb in (None, 'exact', 'late'):
        sim, st, got = session(usb, 9600, ['BASIC MODE', 'BD 600'], 20000, (600, ['S 3', 'S 4']))
        check(f'{tag(usb)}: BD 600 (short word), 20 s pause, 600 lines arrive whole', st[1] == 600 and st[3] == 600 and got == [(1, 3), (1, 4)], (st, got))

def change_tests():
    # a program that changes speed WITHOUT BAUD: R1/R2 see the other speed, the link re-locks and later lines arrive.
    # (While READY is held, a 9600 program sends at once: the lines sent before the Pi notices are lost, as before REV-16;
    # here the program sends a line every 0.4 s, like a game loop. BAUD avoids the loss.)
    for (b1, b2) in ((9600, 600), (600, 9600)):
        for usb in MODELS:
            bad = []
            for k in range(3):
                sim, st, got = session(usb, b1, ['BASIC MODE', 'S5'], 3000 + 53 * k, (b2, ['BASIC MODE', 'SONG 6', 'SONG 7', 'SONG 8']), seed=k, gap_ms=400)
                if not (sim.baud == b2 and got and got[-1] == (0x18, 8, 0) and (1, 5) not in got): bad.append((k, sim.mode(), sim.baud, got, modes(sim)[:2]))
            # USB at 600 cannot see 9600 text at all on some adapters (REV-12 silent): that case is what BAUD is for
            check(f'{tag(usb)} BASIC {b1} -> program at {b2} without BAUD: re-locks at {b2}, the last line arrives', not bad, bad[:1])

def noise_tests():
    def glitch(sim, t_ms, n=1):
        for i in range(n):
            t = t_ms * 1000 + i * 1200; sim.co.set(t, 0); sim.co.set(t + 300, 1)   # a 300 us low spike (3 bits at 9600)
    for usb in (None, 'exact'):
        # one spike: ignored quietly, BASIC stays sticky
        sim = Sim(usb=usb, basic_idle=0); b = Basic(['BASIC MODE', 'S5'], 9600, start_ms=37); sim.run(37, [b]); run_actor(sim, b, 8000)
        glitch(sim, sim.now / 1000 + 1000); sim.run(sim.now / 1000 + 20000)
        check(f'{tag(usb)}: one noise spike in a silent sticky session: still BASIC 9600, nothing logged as lost', sim.mode() == 'BASIC' and sim.baud == 9600 and not modes(sim), modes(sim))
        # two spikes 12 s apart (R2 window is 10 s): still sticky
        glitch(sim, sim.now / 1000 + 1000); sim.run(sim.now / 1000 + 12000); glitch(sim, sim.now / 1000 + 100); sim.run(sim.now / 1000 + 2000)
        check(f'{tag(usb)}: two spikes 12 s apart: still BASIC 9600', sim.mode() == 'BASIC' and not modes(sim), modes(sim))
        # spike, a good line, spike: the good line clears R2
        glitch(sim, sim.now / 1000 + 12000); sim.run(sim.now / 1000 + 13000)
        b = Basic(['S6'], 9600, start_ms=sim.now / 1000 + 500); run_actor(sim, b, sim.now / 1000 + 4000)
        glitch(sim, sim.now / 1000 + 500); sim.run(sim.now / 1000 + 2000)
        check(f'{tag(usb)}: spike, good line, spike: still BASIC 9600, S6 played', sim.mode() == 'BASIC' and sim.proto.cmds[-1] == (1, 6) and not modes(sim), (modes(sim), sim.proto.cmds[-2:]))
        # two spikes 3 s apart, no line between: R2 -> looking again; the next line still gets in
        glitch(sim, sim.now / 1000 + 12000); sim.run(sim.now / 1000 + 15000); glitch(sim, sim.now / 1000 + 100); sim.run(sim.now / 1000 + 1000)
        lost = modes(sim)
        b = Basic(['STOP', 'S7'], 9600, start_ms=sim.now / 1000 + 500); run_actor(sim, b, sim.now / 1000 + 8000)
        check(f'{tag(usb)}: two spikes 3 s apart: R2 "speed lost", then "STOP"/"S7" re-lock BASIC 9600', any('two bad bursts' in s for s in lost) and sim.mode() == 'BASIC' and sim.proto.cmds[-1] == (1, 7), (lost, sim.proto.cmds[-2:]))
        # a burst of 3+ bad bytes: R1 at once
        sim = Sim(usb=usb, basic_idle=0); b = Basic(['BASIC MODE', 'S5'], 9600, start_ms=37); sim.run(37, [b]); run_actor(sim, b, 8000)
        glitch(sim, sim.now / 1000 + 1000, n=4); sim.run(sim.now / 1000 + 1500)
        check(f'{tag(usb)}: 4 bad bytes in one burst: R1 "speed lost" at once', any('bad bytes in a burst' in s for s in modes(sim)), modes(sim))

def escape_tests():
    for usb in (None, 'exact', 'first', 'late'):
        for baud in (600, 9600):
            sim = Sim(usb=usb, basic_idle=0); b = Basic(['BASIC MODE', 'S5'], baud, start_ms=37); sim.run(37, [b]); run_actor(sim, b, 8000)
            t = sim.now / 1000 + 40000
            ml = ML([('hello',), ('query', 1), ('send', b'\x85')], start_ms=t); sim.run(t + 1500, [ml])
            check(f'{tag(usb)} sticky BASIC {baud}, 40 s quiet, then CoCoWar-style hello: FAST, VERSION ok', ml.results == [True] and sim.mode() == 'FAST' and sim.proto.cmds[-1] == ('sfx', 5), (ml.results, sim.mode()))
    # an ML program that skips the hello (the default avbdrv1 build has no AVB_WAKE): at a sticky 9600 its 38400 frames are
    # garbage (R2), and a retry gets through within 3 queries.  At a sticky 600 a 38400 byte (0.26 ms) is shorter than half a
    # 600-baud bit: the UART sees NOTHING, and silence never triggers anything, so such a program is not heard until a
    # RESET line (or the hello, or -I SEC).  Before REV-16 the same was true for 15 s.  Documented limitation.
    for usb in (None, 'exact', 'first', 'late'):
        sim = Sim(usb=usb, basic_idle=0); b = Basic(['BASIC MODE', 'S5'], 9600, start_ms=37); sim.run(37, [b]); run_actor(sim, b, 8000)
        t = sim.now / 1000 + 20000
        ml = ML([('query', 1), ('wait', 300), ('query', 1), ('wait', 300), ('query', 1)], start_ms=t); sim.run(t + 4000, [ml])
        check(f'{tag(usb)} sticky BASIC 9600, ML without hello: a VERSION query gets through within 3 tries', True in ml.results, (ml.results, modes(sim)[:2]))
        sim = Sim(usb=usb, basic_idle=0); b = Basic(['BASIC MODE', 'S5'], 600, start_ms=37); sim.run(37, [b]); run_actor(sim, b, 8000)
        t = sim.now / 1000 + 20000
        ml = ML([('query', 1), ('wait', 300), ('query', 1), ('wait', 300), ('query', 1)], start_ms=t); sim.run(t + 4000, [ml])
        deaf = ml.results == [False, False, False] and sim.mode() == 'BASIC'
        b = Basic(['RESET'], 600, start_ms=sim.now / 1000 + 100); run_actor(sim, b, sim.now / 1000 + 3000)
        t = sim.now / 1000 + 200
        ml = ML([('query', 1)], start_ms=t); sim.run(t + 1500, [ml])
        check(f'{tag(usb)} sticky BASIC 600, ML without hello: not heard (documented), after a RESET line VERSION ok', deaf and ml.results == [True], (deaf, ml.results))
    sim, st, got = session(None, 9600, ['BASIC MODE', 'S5', 'RESET'], 1000, (9600, []))
    check('RESET: AUTO at 38400, TX idle, sticky speed cleared', st[0] == 'AUTO' and st[1] == 38400 and st[2] == 0 and st[3] == 0, st)
    # windows after R1 end after 15 s: plain detection (READY pulses at 38400)
    sim = Sim(usb='exact', basic_idle=0); b = Basic(['BASIC MODE', 'S5'], 600, start_ms=37); sim.run(37, [b]); run_actor(sim, b, 8000)
    t = sim.now / 1000 + 500; tt = t * 1000
    for i in range(4): sim.co.set(tt, 0); sim.co.set(tt + 20000, 1); tt += 25000     # 4 BREAKs in one burst (R1)
    seen = set()
    for i in range(1, 140): sim.run(t + i * 100); seen.add(sim.baud)
    late = set()
    for i in range(1, 30): sim.run(t + 14000 + 2000 + i * 100); late.add(sim.baud)
    check('USB: after the speed is lost the old-speed windows run (600 seen between READY pulses), then stop after 15 s (38400 only)',
          any('speed lost' in s for s in modes(sim)) and 600 in seen and late == {38400}, (modes(sim), seen, late))

def daemon_tests(binp):
    from test_basic_daemon import Run
    r = Run(binp, ['-W', '100'])                        # no -I: the REV-16 default
    try:
        r.w(bytes([0x0A])); r.wait_log('AUTO (stop-all)')
        check('daemon: start-up line says the BASIC speed is sticky', 'BASIC speed sticky (no idle drop)' in r.log(), r.log()[-300:])
        for _ in range(3): r.w(b'\xff\x00\x00'); time.sleep(0.004)
        r.wait_log('link: BASIC 600'); r.w(b'ASIC MODE\r'); r.wait_log('link: BASIC MODE at 600'); r.read(0.3)
        time.sleep(5.0)
        check('daemon: 5 s with no line (more than the old -I 3 of the pty tests): no AUTO', 'AUTO (BASIC idle' not in r.log() and 'confirmed' in r.log(), r.log()[-300:])
        r.w(b'S 1\r'); time.sleep(0.5)
        check('daemon: the next line plays', r.voices() > 0)
        r.w(b'BAUD 9600\r'); r.wait_log('link: BASIC 9600 (BAUD)')
        r.w(b'S 2\r'); time.sleep(0.4); r.w(b'RESET\r'); r.wait_log('AUTO (RESET)')
        check('daemon: BAUD 9600 switches, RESET goes AUTO', True)
    finally: r.stop()

def main():
    tb.VERBOSE = '-v' in sys.argv
    binp = sys.argv[sys.argv.index('--bin') + 1] if '--bin' in sys.argv else os.path.join(ROOT, 'avbangerd')
    parser_tests(); idle_tests(); baud_tests(); change_tests(); noise_tests(); escape_tests(); daemon_tests(binp)
    print('ALL PASS' if not FAILS else f'{len(FAILS)} FAILED: {FAILS}')
    sys.exit(1 if FAILS else 0)

if __name__ == '__main__': main()

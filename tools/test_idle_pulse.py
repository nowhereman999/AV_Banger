#!/usr/bin/env python3
"""test_idle_pulse.py - REV-20: slower READY pulses when idle (GPL-2.0-or-later). No hardware, no sound.

In AUTO the Pi gives a READY pulse (a short BREAK) every 250 ms so a BASIC program waiting for READY can send.
On a USB adapter every pulse is two USB control transfers (~691k a day when idle). From REV-20 the daemon slows
the pulse to every 1000 ms after 30 s with nothing received (-W 250:1000); any received byte or mode change goes
back to 250 ms at once. The cost: a BASIC program started after a long silence waits up to 1 s for READY.

Part 1 uses the bit-level co-simulation of test_basic.py (src/avbmode.c as a shared library, PL011 and the five
USB adapter models); part 2 runs a private avbangerd on a pty (ALSA null) and reads the new ready_pulses stats
counter and the -W parsing; part 3 checks the REV-20 adapter notes (MosChip warning) against a fake sysfs.
  python3 tools/test_idle_pulse.py [-v] [--bin ./avbangerd] [--quick]"""
import os, sys, time, re, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import test_basic as tb
from test_basic import Sim, Basic, run_actor, check, FAILS
C = tb.C
tb.lib.avbmode_pulse_idle.argtypes = [C.c_void_p, C.c_uint, C.c_uint]
tb.lib.avbmode_pulse_period.argtypes = [C.c_void_p]; tb.lib.avbmode_pulse_period.restype = C.c_uint
QUICK = '--quick' in sys.argv
MODELS = (None, 'exact', 'first', 'long', 'late', 'drop')
def tag(u): return 'PL011' if u is None else 'USB ' + u
def gaps(p, t0, t1):
    s = [x / 1000 for x in p if t0 <= x / 1000 <= t1]
    return [round(b - a) for a, b in zip(s, s[1:])]
def period(sim): return tb.lib.avbmode_pulse_period(sim.m)

def sim_tests():
    sim = Sim(); sim.run(40000)
    g = gaps(sim.pulses, 1000, 40000)
    check('lib default: AUTO pulses every 250 ms through 40 s of silence (no slow-down unless configured)',
          g and all(245 <= x <= 255 for x in g), (min(g), max(g), len(g)))
    sim = Sim(); tb.lib.avbmode_pulse_idle(sim.m, 1000, 30000); sim.run(45000)
    g1 = gaps(sim.pulses, 1000, 29500); g2 = gaps(sim.pulses, 31500, 45000)
    check('250:1000: 250 ms pulses for the first 30 s without RX', g1 and all(245 <= x <= 255 for x in g1), (min(g1), max(g1)))
    check('250:1000: 1000 ms pulses after 30 s without RX', g2 and all(995 <= x <= 1005 for x in g2), (min(g2), max(g2)))
    check('250:1000: avbmode_pulse_period() = 1000 when idle', period(sim) == 1000, period(sim))
    n_new = len(sim.pulses); n_old = 45000 // 250
    check('250:1000: fewer pulses (USB control transfers) once idle', n_new < n_old * 0.85, f'{n_new} vs {n_old} in 45 s')
    for u in MODELS if not QUICK else (None, 'exact'):
        res = {}
        for idle in (0, 1000):                              # same program, same start, with and without the slow-down
            sim = Sim(usb=u, seed=3)
            if idle: tb.lib.avbmode_pulse_idle(sim.m, idle, 30000)
            start = 40437; sim.run(start)
            b = Basic(['BASIC MODE', 'S 1', 'S 2'], 600, start_ms=start); sim.run(start, [b]); run_actor(sim, b, start + 25000)
            res[idle] = (b.waits[0] / 1000 if b.waits else None, b.sent_lines, sim.mode(), len(sim.proto.cmds))
        w0, sent, md, nc = res[1000]
        check(f'{tag(u)}: BASIC 600 after 40 s idle gets its first READY within 1.0 s', w0 is not None and w0 <= 1005,
              f'first wait {w0} ms (250 ms always: {res[0][0]} ms)')
        check(f'{tag(u)}: all lines sent, BASIC mode, same commands as with 250 ms pulses', sent == res[0][1] and len(sent) == 3
              and md == 'BASIC' and nc == res[0][3] and nc >= 2, f'{md} cmds={nc} (250 ms: {res[0][2]} cmds={res[0][3]})')
    sim = Sim(usb='exact', seed=5); tb.lib.avbmode_pulse_idle(sim.m, 1000, 30000)
    sim.run(35000)
    check('USB exact: idle period is 1000 before any RX', period(sim) == 1000, period(sim))
    b = Basic(['S 3'], 9600, start_ms=35000); sim.run(35000, [b]); run_actor(sim, b, 50000)
    check('USB exact: back to 250 ms right after BASIC text', period(sim) == 250, period(sim))
    worst = 0
    for k in range(4 if QUICK else 10):
        sim = Sim(usb='exact', seed=10 + k); tb.lib.avbmode_pulse_idle(sim.m, 1000, 30000)
        start = 31000 + k * 97.3; sim.run(start)
        b = Basic(['S 4'], 9600, start_ms=start); sim.run(start, [b]); run_actor(sim, b, start + 8000)
        worst = max(worst, b.waits[0] / 1000) if b.waits else 1e9
    check('USB exact 9600: first READY wait over start phases <= 1.0 s (worst case)', worst <= 1005, f'worst {worst:.0f} ms')

def daemon_tests(binp):
    from test_basic_daemon import Run
    secs = 12 if QUICK else 38
    r = Run(binp, ['-S', '1'])
    try:
        time.sleep(secs); log = r.log()
    finally: r.stop()
    st = [(int(t), int(n)) for t, n in re.findall(r'\[(\d+)\] stats: .*ready_pulses=(\d+)', log)]
    check('daemon: stats line carries ready_pulses', len(st) >= 5, f'{len(st)} stats lines')
    check('daemon: start-up log names the slow-down (default -W 250:1000)', 'READY pulse every 250 ms, 1000 ms after 30 s without RX' in log,
          re.findall(r'READY pulse every[^;]*;', log))
    if len(st) >= 5:
        d = [(a[0] - st[0][0], b[1] - a[1]) for a, b in zip(st, st[1:])]
        early = [x for t, x in d if 2000 < t < 25000]
        check('daemon: ~4 pulses/s in the first 25 s', early and 3 <= sum(early) / len(early) <= 5, early[:8])
        if not QUICK:
            late = [x for t, x in d if t > 33000]
            check('daemon: ~1 pulse/s after 30 s without RX', late and all(0 <= x <= 2 for x in late), late)
    for extra, want in ((['-W', '250'], 'READY pulse every 250 ms;'), (['-W', '100:2000'], 'READY pulse every 100 ms, 2000 ms after 30 s without RX;')):
        r = Run(binp, extra)
        try: time.sleep(1.0); log = r.log()
        finally: r.stop()
        check(f'daemon: -W {extra[1]} -> "{want}"', want in log, re.findall(r'READY pulse every[^;]*;', log))

def adapter_tests(binp):
    """REV-20 D: MosChip warning and the kernel stall-recovery note on port open, against a fake sysfs (AVB_TEST_SYSFS).
    The pty is reached through a symlink named ttyUSB7 so uart_usb_ids() looks up /sys/class/tty/ttyUSB7."""
    import subprocess, pty
    for vid, pid, rec, want, bad, tty in (
            ('9710', '7715', False, 'WARNING: MosChip MCS7715 adapter (9710:7715)', 'recovered by the REV-20', 'ttyUSB7'),
            ('9710', '7720', True, 'recovered by the REV-20 mos7720 module', None, 'ttyUSB7'),
            ('067b', '2303', False, 'USB adapter 067b:2303; kernel bulk-in stall recovery off', 'MosChip', 'ttyUSB7'),
            ('067b', '2303', True, 'USB adapter 067b:2303; kernel bulk-in stall recovery on (REV-20 modules)', 'MosChip', 'ttyUSB7'),
            ('1a86', '55d4', False, 'USB adapter 1a86:55d4 (cdc_acm); kernel bulk-in stall recovery on (cdc_acm)', 'stock modules', 'ttyACM7')):
        d = tempfile.mkdtemp(prefix='avb-sys-'); sysd = os.path.join(d, 'sys')
        usbdev = os.path.join(sysd, 'devices', 'usb1', '1-1', '1-1.4'); intf = os.path.join(usbdev, '1-1.4:1.0')
        os.makedirs(os.path.join(intf, tty))
        open(os.path.join(usbdev, 'idVendor'), 'w').write(vid + '\n'); open(os.path.join(usbdev, 'idProduct'), 'w').write(pid + '\n')
        os.makedirs(os.path.join(sysd, 'class', 'tty', tty))
        os.symlink(os.path.join(intf, tty), os.path.join(sysd, 'class', 'tty', tty, 'device'))
        if rec:
            mp = os.path.join(sysd, 'module', 'mos7720' if vid == '9710' else 'usbserial', 'parameters'); os.makedirs(mp)
            open(os.path.join(mp, 'rx_stall_inject'), 'w').write('0\n')
        m, s = pty.openpty(); lnk = os.path.join(d, tty); os.symlink(os.ttyname(s), lnk)
        env = dict(os.environ, AVB_TEST_SYSFS=sysd)
        p = subprocess.Popen([binp, '-d', lnk, '-D', 'null', '-M', 'off', '-B', d, '-R', '0', '-g', '-1', '-s', os.path.join(d, 's.sock')],
                             env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        time.sleep(1.0); p.terminate()
        try: out = p.communicate(timeout=5)[0]
        except subprocess.TimeoutExpired: p.kill(); out = p.communicate()[0]
        os.close(m); os.close(s); log = out.decode(errors='replace')
        check(f'adapter note {tty} {vid}:{pid} (REV-20 module {"present" if rec else "absent"})', want in log and (bad is None or bad not in log),
              [l for l in log.splitlines() if 'USB adapter' in l or 'MosChip' in l])

if __name__ == '__main__':
    tb.VERBOSE = '-v' in sys.argv
    binp = sys.argv[sys.argv.index('--bin') + 1] if '--bin' in sys.argv else os.path.join(ROOT, 'avbangerd')
    t0 = time.time(); sim_tests(); daemon_tests(binp); adapter_tests(binp)
    print('ALL PASS' if not FAILS else f'{len(FAILS)} FAILED: {FAILS}', f'({time.time() - t0:.0f} s)')
    sys.exit(1 if FAILS else 0)

#!/usr/bin/env python3
"""test_keepalive.py - REV-15: BASIC programs that wait for the user must keep the BASIC session alive. GPL-2.0-or-later.

Field test (28 Nov 2026, 13:28): AVBPAN waited for a key at its first prompt for > 15 s; the daemon's BASIC idle (15 s)
put the link in AUTO (listening for BASIC at each READY pulse), and the next line, "L 97", reached the Pi without its
first letter (" 97"): L / M / S all fit, so the line is dropped, never played wrong (REV-12b rules). No song, SFX only.
The fix is in the programs: a key-wait loop sends a harmless line every few seconds. This test
  1. reads the wait loops of AVBPAN / AVBBASIC / AVBFAST3 and checks the period (counter, 250 passes = 4.5 s at
     0.89 MHz, measured in XRoar with the real ROM; the limit here is 400 = 8 s, half the daemon's 15 s) and the line;
  2. runs a private daemon (BASIC idle 3 s as the other pty tests): with no lines for 4.5 s the link goes AUTO
     (the precondition of the test bug); with the programs' keep-alive line every second for 7 s it never does, and the
     next command (S 1) arrives whole and plays.
  python3 tools/test_keepalive.py [--bin ./avbangerd]"""
import argparse, os, re, sys, time
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from test_basic_daemon import Run, check, FAILS

def wait_loop(path):
    """(passes, line) of the keep-alive in a program: `Z=Z+1:IF Z<N THEN ...` followed by PRINT #-2,"line" (sent every N passes)"""
    t = open(os.path.join(ROOT, 'coco/basic', path)).read()
    m = re.search(r'Z=Z\+1:IF Z<(\d+) THEN', t); k = re.search(r'Z=0:PRINT #-2,"([^"]*)"', t) or re.search(r'\n\d+ PRINT #-2,"([^"]*)":GOTO \d+', t[m.end():] if m else '')
    return (int(m.group(1)), k.group(1)) if m and k else (None, None)

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd')); a = ap.parse_args()
    lines = set()
    for prog in ('AVBPAN.BAS', 'AVBBASIC.BAS', 'AVBFAST3.BAS'):
        n, ln = wait_loop(prog)
        check(f'{prog}: key-wait loop sends a line every {n} passes (<= 400 = 8 s at 0.89 MHz, 4.5 s measured at 250)', n is not None and n <= 400, (n, ln))
        if ln: lines.add(ln)
    check('the keep-alive lines are volume lines the programs already set (VOL 6,15 / VOL 15): harmless', lines <= {'VOL 6,15', 'VOL 15'}, lines)
    ka = sorted(lines)[0] if lines else 'VOL 6,15'
    pan = open(os.path.join(ROOT, 'coco/basic/AVBPAN.BAS')).read()
    check('AVBPAN starts the song right after BASIC MODE and the volume line (before any key wait)',
          pan.index('"BASIC MODE"') < pan.index('"L 97"') < pan.index('GOSUB 900'))

    def session(keep):
        r = Run(a.bin, ['-W', '100', '-I', '3'])
        try:
            r.w(bytes([0x0A])); r.wait_log('AUTO (stop-all)')
            for _ in range(3): r.w(b'\xff\x00\x00'); time.sleep(0.004)
            r.wait_log('link: BASIC 600'); r.w(b'ASIC MODE\r'); r.wait_log('link: BASIC MODE at 600'); r.read(0.3)
            for _ in range(7 if keep else 0):
                r.w(ka.encode() + b'\r'); time.sleep(1.0)
            if not keep: time.sleep(4.5)
            idle = 'AUTO (BASIC idle' in r.log()
            if keep: r.w(b'S 1\r'); time.sleep(0.5)
            return idle, r.voices() if keep else 0
        finally: r.stop()
    idle, _ = session(False)
    check('no line for 4.5 s (idle 3 s here, 15 s on the Pi): the link goes AUTO, the lossy listening state', idle)
    idle, v = session(True)
    check('keep-alive line every second for 7 s: no AUTO, and the next line (S 1) arrives whole and plays', not idle and v > 0, (idle, v))
    print('ALL PASS' if not FAILS else f'{len(FAILS)} FAILED: {FAILS}')
    sys.exit(1 if FAILS else 0)

if __name__ == '__main__': main()

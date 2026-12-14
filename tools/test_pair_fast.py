#!/usr/bin/env python3
"""test_pair_fast.py - REV-21 (1 Dec 2026) pairing speed: the paired list is answered from memory even when
the backend is slow (AVB_PAIR_LOAD_DELAY_MS makes the fake backend as slow as bluetoothctl on the Pi 3),
PAIR FORGET answers at once and removes in the background, RESET does not wait for the pair thread and a
window that is still starting does not turn discovery on after RESET, and a BASIC answer that would go out
long after its line is dropped (D4) instead of being read as the answer to the next question.
GPL-2.0-or-later. Silent (ALSA null).

  python3 tools/test_pair_fast.py [--bin ./avbangerd]
"""
import argparse, os, struct, sys, tempfile, time
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from test_basic_daemon import Run, check, FAILS
from test_pair import ask, name_of, write_devs, discovery

DEVS = [('02:00:00:00:00:02', 'MX Master 3', 1),
        ('02:00:00:00:00:03', 'Magic Keyboard with Numeric Keypad', 0),
        ('02:00:00:00:00:01', 'NVIDIA SHIELD Remote', 1)]

def timed(r, *d):
    t0 = time.time(); x = ask(r, *d); return x, (time.time() - t0) * 1000

def basic_9600(r):
    r.w(b'\x80\xff\x00\x00\xf8')
    ok = r.wait_log('link: BASIC 9600')
    r.w(b'TOP\r'); time.sleep(0.2)            # first line loses its first character ("S" spent): STOP
    r.read(0.2)
    return ok

def rows(d):
    return [l for l in open(os.path.join(d, 'devices')).read().splitlines() if l.strip()]

def tests(bin_):
    fd = tempfile.mkdtemp(prefix='avbpairfast-')
    open(os.path.join(fd, 'ready'), 'w').write('1\n')
    write_devs(fd, DEVS)
    env = {'AVB_TTS': 'off', 'AVB_PAIR_FAKE': fd, 'AVB_PAIR_WINDOW': '10', 'AVB_PAIR_LOAD_DELAY_MS': '1500'}

    # 1. warm cache: PAIR 0 / PAIR i in milliseconds although one load takes 1.5 s
    r = Run(bin_, ['-W', '100', '-I', '3'], env)
    try:
        check('slow fake backend logged', r.wait_log('pair: fake backend'))
        time.sleep(2.5)                         # the pair thread's first load (1.5 s)
        s, ms = timed(r, 1, 0)
        check(f'PAIR 0 from the cache: 3 devices in {ms:.1f} ms (< 50 ms round trip; one load is 1500 ms)',
              s == (0, 3, 0, 0) and ms < 50, str(s))
        worst = 0; names = []
        for i in (1, 2, 3):
            e, ms = timed(r, 1, i); worst = max(worst, ms); names.append(name_of(e))
        check(f'PAIR 1-3 from the cache (worst {worst:.1f} ms), alphabetical, word 10 = i',
              worst < 50 and names == ['Magic Keyboard w', 'MX Master 3', 'NVIDIA SHIELD Re'], str(names))
        e, _ = timed(r, 1, 2)
        check('PAIR 2 = MX Master 3, connected, word 10 = 2, word 11 = 3', e and e[10] == 2 and e[11] == 3 and e[15] == 1, str(e))
        # 2. FORGET answers at once; the slow removal runs on the pair thread
        s, ms = timed(r, 2, 3)                  # NVIDIA SHIELD Remote (fake: never the real one)
        check(f'PAIR FORGET 3 answers in {ms:.1f} ms with 2 left', s == (0, 0, 2, 0) and ms < 50, str(s))
        s, ms = timed(r, 1, 0)
        check('PAIR 0 right after FORGET: 2 (cache updated at once)', s == (0, 2, 0, 0) and ms < 50, str(s))
        t0 = time.time()
        while time.time() - t0 < 6 and len(rows(fd)) != 2: time.sleep(0.1)
        check('background forget removed it from the backend', len(rows(fd)) == 2 and 'SHIELD' not in ''.join(rows(fd)), str(rows(fd)))
        check('forget logged', r.wait_log('pair: forget', 3))
    finally:
        r.stop()
    write_devs(fd, DEVS)

    # 3. RESET while a window is still starting (slow load before discovery): RESET is immediate and
    #    discovery never comes on afterwards (D2)
    r = Run(bin_, ['-W', '100', '-I', '3'], env)
    try:
        r.wait_log('pair: fake backend'); time.sleep(2.5)
        check('BASIC 9600', basic_9600(r))
        open(os.path.join(fd, 'discovery'), 'w').write('off\n')
        r.w(b'PAIR MOUSE\r'); rep = r.read(0.5)
        st = struct.unpack('>hhhh', rep[4:12]) if len(rep) >= 12 and rep[0] == 0xFF else None
        check('PAIR MOUSE answers at once (status 1, listening)', st is not None and st[0] == 1, rep.hex())
        t0 = time.time(); r.w(b'RESET\r')
        ok = r.wait_log('link: AUTO (RESET)', 2); dt = (time.time() - t0) * 1000
        check(f'RESET handled in {dt:.0f} ms (does not wait for the pair thread)', ok and dt < 300, '')
        on = False; t0 = time.time()
        while time.time() - t0 < 3.5:
            if discovery(fd) == 'on': on = True
            time.sleep(0.02)
        check('discovery never turned on after RESET', not on, discovery(fd))
        check('log: window closed before discovery started', 'before discovery started' in r.log(), r.log()[-600:])
    finally:
        r.stop()

    # 4. D4: an answer that would leave long after its line is dropped. Cold cache: the first PAIR 0
    #    waits for the first (slow) load, as on a daemon that just started.
    env4 = dict(env, AVB_PAIR_LOAD_DELAY_MS='3000')
    r = Run(bin_, ['-W', '100', '-I', '3'], env4)
    try:
        check('BASIC 9600 (cold cache)', basic_9600(r))
        r.w(b'PAIR 0\r'); rep = r.read(4.0)
        check('late PAIR 0 answer is not sent (it would answer the NEXT question)', rep == b'', rep.hex())
        check('log: answer dropped, ms after its line', r.wait_log('ms after its line', 3), r.log()[-500:])
        check('log: slow handler named', 'BASIC: slow handler: frame 2A' in r.log(), r.log()[-500:])
        basic_9600(r)                           # 3 s busy = BASIC idle: the link is back in AUTO
        t0 = time.time(); r.w(b'PAIR 0\r'); rep = r.read(1.0); ms = (time.time() - t0) * 1000
        st = struct.unpack('>hhhh', rep[4:12]) if len(rep) >= 12 and rep[0] == 0xFF else None
        check(f'next PAIR 0 is answered from the warm cache ({ms:.0f} ms incl. 9600 baud wire time)',
              st == (0, 3, 0, 0), rep.hex())
    finally:
        r.stop()

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd')); a = ap.parse_args()
    tests(a.bin)
    if FAILS: print('FAILED:', FAILS); sys.exit(1)
    print('ALL PASS')

if __name__ == '__main__':
    main()

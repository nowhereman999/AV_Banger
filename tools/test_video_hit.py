#!/usr/bin/env python3
"""test_video_hit.py - WHERE / HIT / HITTILE / TILEAT and SPRINFO through the real daemon and renderer.
GPL-2.0-or-later. Silent: avbangerd with ALSA null, avbvideo headless on a private shared-memory ring.
Uses the CC0 sample bank testassets/video/002 (16x16 hero sheet, 40x24 map: 0 grass, 1 water, 3 sand).
The questions go in as protocol frame 13 (SPRASK), exactly what BASIC's words become.
"""
import os, shutil, subprocess, sys, tempfile, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from test_v1 import Daemon, ROOT, frame

FAILS = []
def check(name, ok, info=''):
    print(f"{'PASS' if ok else 'FAIL'}  {name}  {info}", flush=True)
    if not ok: FAILS.append(name)
def w(v): v &= 0xFFFF; return (v >> 8, v & 0xFF)
def words(b): return None if b is None or len(b) != 8 else [int.from_bytes(b[i:i + 2], 'big', signed=True) for i in range(0, 8, 2)]

def main():
    subprocess.run(['make', '-s', 'avbvideo'], cwd=ROOT, check=True)
    name = f'/avbvhit-{os.getpid()}'
    with tempfile.TemporaryDirectory() as base:
        art = os.path.join(base, 'video'); os.makedirs(os.path.join(art, '002'))
        for f in ('tiles.png', 'map.csv', 'hero.png', 'bank.txt'):
            shutil.copy(os.path.join(ROOT, 'testassets/video/002', f), os.path.join(art, '002', f))
        d = Daemon(os.path.join(ROOT, 'avbangerd'), base, extra=('-v', name))
        cap = os.path.join(base, 'cap'); os.makedirs(cap)
        rlog = open(os.path.join(base, 'renderer.log'), 'w')
        r = subprocess.Popen([os.path.join(ROOT, 'build/avbvideo'), '--shm', name, '--bank', art, '--headless', cap,
                              '--ticks', '100000'], stdout=rlog, stderr=subprocess.STDOUT)
        try:
            ask = lambda kind, n, p=0: words(d.ask(0x13, kind, n, *w(p)))
            t0 = time.time()
            while time.time() - t0 < 5 and (d.ask(14) or b'\0' * 14)[0] not in (2, 3): time.sleep(0.05)
            caps2 = d.ask(13)
            check('CAPS2 has 0200 SPRASK (and 0001 renderer)', caps2 is not None and caps2[0] & 2 and caps2[1] & 1, caps2.hex() if caps2 else '')
            d.send(bytes([0x40, 0x78, 2, 0x40, 1, 2, 0x40, 0x30, 1, 0]))          # BANK 2:MODE 2:MAP 0
            t0 = time.time()
            while time.time() - t0 < 5 and (d.ask(14) or b'\0' * 14)[11:13] != bytes([2, 0]): time.sleep(0.05)
            def sprite(n, x, y, f=0): d.send(bytes([0x40, 0x10, n, 0, f, 0x40, 0x11, n, *w(x), *w(y)]))
            sprite(0, 40, 80); sprite(1, 50, 80); sprite(2, 54, 94); sprite(3, 200, 200); sprite(5, 40, 82)
            sprite(6, 310, 40); sprite(7, 456, 56)
            check('WHERE 0 = 40,80 frame 0, visible + sheet', ask(0, 0) == [40, 80, 0, 17], str(ask(0, 0)))
            check('HIT 0,1 pixels touch', ask(1, 0, 1) == [1, 1, 0, 0], str(ask(1, 0, 1)))
            check('HIT 1,0 the same both ways', ask(1, 1, 0) == [1, 1, 0, 0], str(ask(1, 1, 0)))
            check('HIT 0,2 boxes overlap, no pixels', ask(1, 0, 2) == [0, 1, 0, 0], str(ask(1, 0, 2)))
            check('HIT 0,3 apart', ask(1, 0, 3) == [0, 0, 0, 0], str(ask(1, 0, 3)))
            check('HIT 0,0 never', ask(1, 0, 0) == [0, 0, 0, 0], str(ask(1, 0, 0)))
            check('HIT 0 = lowest 1, 2 of them, highest 5', ask(2, 0) == [1, 2, 5, 0], str(ask(2, 0)))
            check('HIT 3 = nothing (-1, 0, -1)', ask(2, 3) == [-1, 0, -1, 0], str(ask(2, 3)))
            check('HIT 9 (never defined) = nothing', ask(2, 9) == [-1, 0, -1, 0], str(ask(2, 9)))
            check('TILEAT 0 = grass at column 3 row 5', ask(4, 0) == [0, 3, 5, 0], str(ask(4, 0)))
            check('TILEAT 7 = water at column 29 row 4', ask(4, 7) == [1, 29, 4, 0], str(ask(4, 7)))
            check('HITTILE 6,3 = sand under its pixels, grass in the middle', ask(3, 6, 3) == [1, 0, 19, 3], str(ask(3, 6, 3)))
            check('HITTILE 6,1 = no water', ask(3, 6, 1) == [0, 0, 19, 3], str(ask(3, 6, 1)))
            check('HITTILE 0,2 = no wall', ask(3, 0, 2)[0] == 0, str(ask(3, 0, 2)))
            sprite(8, 0, 40); check('HITTILE 8,2 = touches the brick border', ask(3, 8, 2)[0] == 1, str(ask(3, 8, 2)))
            d.send(bytes([0x48, 1, 0]))                                             # HIDE 1 (in order with the question)
            check('HIDE 1 then HIT 0,1 = no hit', ask(1, 0, 1) == [0, 0, 0, 0], str(ask(1, 0, 1)))
            check('HIDE 1 then HIT 0 = only 5', ask(2, 0) == [5, 1, 5, 0], str(ask(2, 0)))
            check('WHERE 1 hidden: flags 16 (sheet, not visible)', ask(0, 1) == [50, 80, 0, 16], str(ask(0, 1)))
            d.send(bytes([0x48, 6, 0]))
            check('hidden probe: HITTILE still works', ask(3, 6, 3)[0] == 1, str(ask(3, 6, 3)))
            d.send(bytes([0x40, 0x15, 5, 1]))                                       # FLIP 5,1 (mirror) keeps the touch
            check('FLIP does not lose the touch', ask(2, 0) == [5, 1, 5, 0], str(ask(2, 0)))
            d.send(bytes([0x40, 0x33, 1, *w(320), *w(0)]))                          # SCROLL 320,0: world sprites move with the map
            check('after SCROLL 320,0: still touching, same map tile', ask(2, 0) == [5, 1, 5, 0] and ask(4, 0) == [0, 3, 5, 0], f'{ask(2, 0)} {ask(4, 0)}')
            d.send(bytes([0x44, 0, 2]))                                             # FRAME 0,2
            check('WHERE after FRAME 0,2', ask(0, 0) == [40, 80, 2, 17], str(ask(0, 0)))
            d.send(bytes([0x40, 0x11, 0, *w(-8), *w(300)]))
            check('WHERE with a negative x', ask(0, 0)[:2] == [-8, 300], str(ask(0, 0)))
            time.sleep(0.1)
            info = d.ask(15, 0)
            check('SPRINFO 0 is live: visible, x -8, y 300, frame 2', info is not None and info[0] & 1 and info[1:6] == bytes([0xFF, 0xF8, 1, 0x2C, 2]),
                  info.hex() if info else '')
            check('bad kind = -32768', ask(9, 0) == [-32768, 0, 0, 0], str(ask(9, 0)))
            # PATH over the live bus (CAPS2 0400): PATHDEF 41 len 83 id pts + SPRPATH 40 14 n id speed mode
            check('CAPS2 has 0400 (path / fade / tint)', d.ask(13)[0] & 4, d.ask(13).hex())
            sprite(9, 0, 0)
            d.send(bytes([0x41, 10, 0x83, 9, *w(0), *w(0), *w(300), *w(0)]) + bytes([0x40, 0x14, 9, 9, 160, 0]))
            time.sleep(1.0)                                                         # 10 px a tick: 300 px in half a second
            check('PATH on the live bus: arrived, path done', ask(0, 9)[:2] == [300, 0] and not ask(0, 9)[3] & 32, str(ask(0, 9)))
            d.send(bytes([0x40, 0x0B, 0, 0, 0, 0, 0x40, 0x05, 0, 0]))                 # TINT OFF, FADE 0,0 framed (length 4 / 2)
            check('TINT / FADE keep the stream in step', ask(0, 9)[:2] == [300, 0], str(ask(0, 9)))
            d.ask(1)                                                                # drain, then time raw round trips
            t0 = time.time(); ok = 0
            for _ in range(30):
                d.send(frame(0x13, 2, 0, 0, 0)); r_ = b''
                while len(r_) < 12:
                    try: r_ += d.c.recv(64)
                    except OSError: break
                ok += r_[:3] == b'\x7e\x08\x13'
            dt = (time.time() - t0) * 1000 / 30
            check('an answer takes under 40 ms (one 60 Hz tick or less)', ok == 30 and dt < 40, f'{dt:.1f} ms average, {ok}/30')
        finally:
            r.terminate()
            try: r.wait(5)
            except subprocess.TimeoutExpired: r.kill(); r.wait()
            rlog.close()
        none = [-32768, 0, 0, 0]
        check('renderer gone: -32768 within ~100 ms', ask(0, 0) == none, str(ask(0, 0)))
        d.stop()
    print('ALL PASS' if not FAILS else f'FAILED: {FAILS}')
    return 1 if FAILS else 0

if __name__ == '__main__':
    sys.exit(main())

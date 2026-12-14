#!/usr/bin/env python3
"""test_video_grab.py - GRAB (frame 1B, renderer ask kind 5, CAPS2 4000): screenshots as GRABnnnn.PNG (silent).
GPL-2.0-or-later. Part 1: the scripted headless renderer (the PNG equals the frame it draws, numbering, the count
limit, an unwritable folder). Part 2: avbangerd + avbvideo on a private shared-memory ring (frame 1B, no renderer,
frame 13 can't reach kind 5). Part 3: BASIC GRAB / GB bytes and the answer after the line.
"""
import os, re, shutil, socket, subprocess, sys, tempfile, time
from PIL import Image, ImageChops
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from test_v1 import Daemon, ROOT, frame
from test_basic import parse

FAILS = []
def check(name, ok, info=''):
    print(f"{'PASS' if ok else 'FAIL'}  {name}  {info}", flush=True)
    if not ok: FAILS.append(name)
def words(b): return None if b is None or len(b) != 8 else [int.from_bytes(b[i:i + 2], 'big', signed=True) for i in range(0, 8, 2)]
def same(a, b):
    x, y = Image.open(a).convert('RGB'), Image.open(b).convert('RGB')
    return x.size == y.size and ImageChops.difference(x, y).getbbox() is None

def bank(base):
    art = os.path.join(base, 'video'); os.makedirs(os.path.join(art, '002'))
    for f in ('tiles.png', 'map.csv', 'hero.png', 'bank.txt'):
        shutil.copy(os.path.join(ROOT, 'testassets/video/002', f), os.path.join(art, '002', f))
    return art

def headless(base, art, grab, script, ticks, env=None, extra=()):
    out = tempfile.mkdtemp(dir=base); sc = os.path.join(out, 'commands'); open(sc, 'w').write(script)
    r = subprocess.run([os.path.join(ROOT, 'build/avbvideo'), '--bank', art, *extra, *(['--grab', grab] if grab else []),
                        '--headless', out, '--script', sc, '--ticks', str(ticks)], capture_output=True, text=True,
                       env=dict(os.environ, **(env or {})))
    ans = {int(m.group(1)): [int(m.group(k)) for k in range(3, 7)]
           for m in re.finditer(r'answer (\d+) tick (\d+): (-?\d+) (-?\d+) (-?\d+) (-?\d+)', r.stdout)}
    return r, out, ans

def main():
    subprocess.run(['make', '-s', 'avbvideo'], cwd=ROOT, check=True)
    with tempfile.TemporaryDirectory() as base:
        art = bank(base)
        # ---- part 1: headless renderer
        g = os.path.join(base, 'grab')                      # does not exist yet: made on the first GRAB
        script = '\n'.join(['0 40 78 02', '0 40 01 02', '1 40 10 00 00 00', '1 40 11 00 00 28 00 50',
                            '3 41 06 a0 01 05 00 00 00',                 # GRAB at tick 3
                            '4 40 11 00 00 64 00 50', '6 41 06 a0 02 05 00 00 00', '7 41 06 a0 03 05 00 00 00',
                            '8 41 06 a0 04 05 00 00 00', '9 41 06 a0 05 00 00 00 00'])
        r, out, ans = headless(base, art, g, script, 10, {'AVB_GRAB_MAX': '3'})
        check('headless run ok', r.returncode == 0, r.stderr[-300:])
        check('GRAB 1: saved as number 1, 1 file, 2 free', ans.get(1) == [0, 1, 1, 2], str(ans.get(1)))
        check('GRAB 2, 3: numbers 2, 3; then full', ans.get(2) == [0, 2, 2, 1] and ans.get(3) == [0, 3, 3, 0], f'{ans.get(2)} {ans.get(3)}')
        check('GRAB 4 over AVB_GRAB_MAX=3: status 3, nothing written', ans.get(4) == [3, 0, 3, 0] and sorted(os.listdir(g)) == ['GRAB0001.PNG', 'GRAB0002.PNG', 'GRAB0003.PNG'], f'{ans.get(4)} {sorted(os.listdir(g))}')
        check('WHERE still answers after GRAB (sprite 0 at 100,80)', ans.get(5) is not None and ans[5][:2] == [100, 80], str(ans.get(5)))
        check('GRAB0001.PNG = the frame drawn at tick 3 (the canvas, 320x180 in mode 2)', same(os.path.join(g, 'GRAB0001.PNG'), os.path.join(out, 'frame_0003.png'))
              and Image.open(os.path.join(g, 'GRAB0001.PNG')).size == (320, 180), str(Image.open(os.path.join(g, 'GRAB0001.PNG')).size))
        check('GRAB0002.PNG = tick 6 (sprite moved), differs from GRAB0001', same(os.path.join(g, 'GRAB0002.PNG'), os.path.join(out, 'frame_0006.png'))
              and not same(os.path.join(g, 'GRAB0001.PNG'), os.path.join(g, 'GRAB0002.PNG')))
        check('no .TMP left behind', not [f for f in os.listdir(g) if f.endswith('.TMP')])
        # numbering continues after the highest file; other files don't count
        g2 = os.path.join(base, 'grab2'); os.makedirs(g2)
        open(os.path.join(g2, 'GRAB0007.PNG'), 'wb').close(); open(os.path.join(g2, 'notes.txt'), 'w').close()
        r, out, ans = headless(base, art, None, '0 40 01 02\n1 41 06 a0 01 05 00 00 00\n', 2, {'AVB_GRAB_DIR': g2})
        check('AVB_GRAB_DIR, after GRAB0007: number 8, 2 files, 98 free (default 100)', ans.get(1) == [0, 8, 2, 98] and os.path.exists(os.path.join(g2, 'GRAB0008.PNG')), str(ans.get(1)))
        r, out, ans = headless(base, art, g, '0 40 01 02\n1 41 06 a0 01 05 00 00 00\n', 2, {'AVB_GRAB_DIR': g2, 'AVB_GRAB_MAX': '10'})
        check('--grab wins over AVB_GRAB_DIR (number 4 in the first folder)', ans.get(1) == [0, 4, 4, 6], str(ans.get(1)))
        open(os.path.join(base, 'afile'), 'w').close()
        r, out, ans = headless(base, art, os.path.join(base, 'afile', 'sub'), '0 40 01 02\n1 41 06 a0 01 05 00 00 00\n', 2)
        check('unwritable folder: status 4, renderer keeps going', r.returncode == 0 and ans.get(1) == [4, 0, 0, 0], f'{r.returncode} {ans.get(1)}')
        # ---- part 2: daemon + renderer on a private ring
        name = f'/avbvgrab-{os.getpid()}'
        d = Daemon(os.path.join(ROOT, 'avbangerd'), base, extra=('-v', name))
        try:
            check('frame 1B with no renderer: 8000 0 0 0', words(d.ask(0x1B)) == [-32768, 0, 0, 0], str(words(d.ask(0x1B))))
            cap = os.path.join(base, 'cap'); os.makedirs(cap); g3 = os.path.join(base, 'grab3')
            rlog = open(os.path.join(base, 'renderer.log'), 'w')
            rv = subprocess.Popen([os.path.join(ROOT, 'build/avbvideo'), '--shm', name, '--bank', art, '--grab', g3,
                                   '--headless', cap, '--ticks', '100000'], stdout=rlog, stderr=subprocess.STDOUT)
            try:
                t0 = time.time()
                while time.time() - t0 < 5 and (d.ask(14) or b'\0' * 14)[0] not in (2, 3): time.sleep(0.05)
                c2 = d.ask(13)
                check('CAPS2 has 4000 (sprite scale/rotate + GRAB)', c2 is not None and c2[0] & 0x40, c2.hex() if c2 else '')
                d.send(bytes([0x40, 0x78, 2, 0x40, 1, 2, 0x40, 0x30, 1, 0, 0x40, 0x10, 0, 0, 0, 0x40, 0x11, 0, 0, 40, 0, 80]))
                time.sleep(0.5)
                a = words(d.ask(0x1B)); check('frame 1B GRAB: 0 1 1 99, GRAB0001.PNG written', a == [0, 1, 1, 99] and os.path.exists(os.path.join(g3, 'GRAB0001.PNG')), str(a))
                im = Image.open(os.path.join(g3, 'GRAB0001.PNG')) if a else None
                check('live GRAB is the 320x180 mode-2 canvas with the map drawn', im is not None and im.size == (320, 180) and len(im.getcolors(1 << 20) or [0, 0]) > 4, str(im.size if im else None))
                check('frame 1B with data: no reply', d.ask(0x1B, 0) is None)
                check('frame 13 kind 5 does not grab: 8000, still 1 file', words(d.ask(0x13, 5, 0, 0, 0)) == [-32768, 0, 0, 0] and len(os.listdir(g3)) == 1, str(os.listdir(g3)))
                a = words(d.ask(0x1B)); check('second GRAB: number 2', a == [0, 2, 2, 98], str(a))
            finally:
                rv.terminate(); rv.wait(5); rlog.close()
        finally:
            d.stop()
    # ---- part 3: BASIC words
    for s_, want in (('GRAB', frame(0x1B)), ('gb', frame(0x1B)), ('S1:GRAB:S2', b'\x01\x01' + frame(0x1B) + b'\x01\x02'), ('GRAB ', frame(0x1B))):
        c, b_, fl = parse(s_); check(f'BASIC "{s_}"', b_ == want and not fl & 4, b_.hex())
    for bad in ('GRAB 1', 'GRAB,1', 'GRAB X'):
        c, b_, fl = parse(bad); check(f'BASIC "{bad}" ignored', b_ == b'' and fl & 4, f'{b_.hex()} {fl}')
    print('ALL PASS' if not FAILS else f'FAILED: {FAILS}')
    sys.exit(1 if FAILS else 0)

if __name__ == '__main__':
    main()

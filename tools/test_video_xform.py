#!/usr/bin/env python3
"""test_video_xform.py - SCALE / ROTATE (41 03 84 / 85, CAPS2 4000) in the renderer, drawn and asked (scripted,
headless, silent). GPL-2.0-or-later. Commands come from the BASIC parser, so words, bytes, drawing and the HIT /
HITTILE / WHERE answers are checked together. Uses the CC0 bank testassets/video/002 plus a 16x8 test arrow sheet
(left half red, right half blue) made here.
"""
import re, shutil, subprocess, sys, tempfile
from pathlib import Path
from PIL import Image
sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_basic import ROOT, parse
from test_video_fx import parts

root = Path(ROOT)
FAILS = []
def check(name, ok, info=''):
    print(f"{'PASS' if ok else 'FAIL'}  {name}  {info}", flush=True)
    if not ok: FAILS.append(name)
RED, BLUE, BLACK = (255, 0, 0), (0, 0, 255), (0, 0, 0)

def bank():
    b = Path(tempfile.mkdtemp(prefix='avbxf-'))
    shutil.copytree(root / 'testassets/video/002', b / 'bank' / '002')
    im = Image.new('RGBA', (16, 8))
    for y in range(8):
        for x in range(16): im.putpixel((x, y), (255, 0, 0, 255) if x < 8 else (0, 0, 255, 255))
    im.save(b / 'bank' / '002' / 'arrow.png')
    t = (b / 'bank' / '002' / 'bank.txt').read_text() + 'sheet 1 arrow.png 16x8\n'
    (b / 'bank' / '002' / 'bank.txt').write_text(t)
    return b

def run(b, rows, ticks):
    seq, lines, asks = 0, [], []
    for tick, cmd in sorted(rows, key=lambda r: r[0]):
        if cmd.startswith('?'):
            kind, n, p = (int(v) for v in cmd[1:].split(','))
            seq += 1; asks.append((tick, cmd)); lines.append(f'{tick} 41 06 a0 {seq:02x} {kind:02x} {n:02x} {p >> 8:02x} {p & 255:02x}')
        else: lines += [f'{tick} {p}' for p in parts(cmd)]
    out = b / f'out{ticks}'; out.mkdir()
    (out / 'commands').write_text('\n'.join(lines))
    r = subprocess.run([root / 'build/avbvideo', '--bank', b / 'bank', '--headless', out, '--script', out / 'commands',
                        '--ticks', str(ticks)], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    ans = {int(m.group(1)): [int(m.group(k)) for k in range(3, 7)]
           for m in re.finditer(r'answer (\d+) tick (\d+): (-?\d+) (-?\d+) (-?\d+) (-?\d+)', r.stdout)}
    return out, {asks[i][1] + f'@{asks[i][0]}': ans.get(i + 1) for i in range(len(asks))}

def main():
    subprocess.run(['make', '-s', 'avbvideo'], cwd=root, check=True)
    c, b_, f = parse('SCALE 0,200:SZ 1,50:ROTATE 2,90:RT 3,-90:ROTATE 4,45')
    check('BASIC SCALE / SZ / ROTATE / RT bytes', b_ == bytes.fromhex('41038400 20 41038401 08 41038502 40 41038503 c0 41038504 20'.replace(' ', '')), b_.hex(' '))
    for bad in ('SCALE 0,6', 'SCALE 0,1600', 'SCALE 0', 'ROTATE 1', 'SCALE 0,100,2', 'ROTATE 256,0'):
        check(f'BASIC bad: {bad}', parse(bad)[2] & 4 and not parse(bad)[1], parse(bad)[1].hex())
    b = bank()
    rows = [(0, 'BANK 2'), (0, 'MODE 2'), (0, 'CLS 0'),
            (1, 'SPRITE 0,100,100,0,1'), (1, 'SCALE 0,200'),            # 2x about the centre (108,104): 92..123 x 96..111
            (1, 'SPRITE 1,200,100,0,1'), (1, 'ROTATE 1,90'),            # quarter turn clockwise: 204..211 x 96..111, red on top
            (1, 'SPRITE 2,40,40,0,1'), (1, 'ROTATE 2,180'),             # half turn: red on the right
            (1, 'SPRITE 3,250,150,0,1'), (1, 'ROTATE 3,45'),
            (1, 'SPRITE 4,100,150,0,1'), (1, 'SCALE 4,50'),             # half size: 104..111 x 152..155
            (1, 'SPRITE 5,40,150,0,1'), (1, 'FLIP 5,1'), (1, 'ROTATE 5,90'),   # mirrored, then turned: red at the bottom
            (1, 'SPRITE 6,160,20,0,1'), (1, 'SCALE 6,400'), (1, 'ROTATE 6,270'),  # 4x and three quarters: 32 x 64, red at the bottom
            (1, 'SPRITE 7,300,20,0,1'), (1, 'SCALE 7,200'), (1, 'SCALE 7,100'),   # back to normal = drawn as before
            (1, '?0,0,0'), (1, '?0,7,0')]
    out, a = run(b, rows, 2)
    im = Image.open(out / 'frame_0002.png').convert('RGB')
    px = lambda x, y: im.getpixel((x, y))
    check('SCALE 2x: corners of the 32x16 box', px(92, 96) == RED and px(123, 111) == BLUE, f'{px(92, 96)} {px(123, 111)}')
    check('SCALE 2x: nothing just outside', all(px(x, y) == BLACK for x, y in ((91, 100), (124, 100), (108, 95), (108, 112))))
    check('SCALE 2x: halves meet at the centre', px(107, 104) == RED and px(108, 104) == BLUE)
    check('ROTATE 90: red on top, blue below', px(204, 96) == RED and px(211, 103) == RED and px(204, 104) == BLUE and px(211, 111) == BLUE,
          f'{px(204, 96)} {px(204, 104)}')
    check('ROTATE 90: 8 wide, 16 tall', all(px(x, y) == BLACK for x, y in ((203, 104), (212, 104), (207, 95), (207, 112))))
    check('ROTATE 180: red on the right', px(40, 40) == BLUE and px(55, 47) == RED, f'{px(40, 40)} {px(55, 47)}')
    check('ROTATE 45: centre drawn, two unturned corners empty', px(258, 154) != BLACK and px(250, 157) == BLACK and px(265, 150) == BLACK,
          f'{px(258, 154)} {px(250, 157)} {px(265, 150)}')
    check('SCALE 50%: 8x4', px(104, 152) == RED and px(111, 155) == BLUE and px(103, 152) == BLACK and px(112, 152) == BLACK
          and px(104, 151) == BLACK and px(104, 156) == BLACK)
    check('FLIP then ROTATE 90: red at the bottom', px(44, 147) == BLUE and px(44, 160) == RED, f'{px(44, 147)} {px(44, 160)}')
    check('SCALE 4x + ROTATE 270: 32 wide, 64 tall, red at the bottom', px(152, 0) == BLUE and px(183, 55) == RED
          and px(151, 30) == BLACK and px(184, 30) == BLACK, f'{px(152, 0)} {px(183, 55)}')
    check('SCALE back to 100: drawn as before', px(300, 20) == RED and px(315, 27) == BLUE and px(316, 27) == BLACK and px(299, 20) == BLACK)
    check('WHERE 0: x,y stay the unscaled top-left, flag 64 = scaled/turned', a['?0,0,0@1'] == [100, 100, 0, 1 | 16 | 64], str(a['?0,0,0@1']))
    check('WHERE 7 back at 100%: no flag 64', a['?0,7,0@1'] == [300, 20, 0, 1 | 16], str(a['?0,7,0@1']))
    # ---- collisions honour the transform
    rows = [(0, 'BANK 2'), (0, 'MODE 2'), (0, 'CLS 0'),
            (1, 'SPRITE 10,100,60,0,1'), (1, 'SPRITE 11,118,60,0,1'), (1, '?1,10,11'), (1, '?2,11,0'),
            (2, 'SCALE 10,200'), (2, '?1,10,11'), (2, '?1,11,10'), (2, '?2,11,0'),
            (3, 'SCALE 10,100'), (3, '?1,10,11'),
            (1, 'SPRITE 12,200,40,0,1'), (1, 'SPRITE 13,196,29,0,1'), (1, '?1,12,13'),
            (2, 'ROTATE 12,90'), (2, '?1,12,13'),
            (3, 'ROTATE 12,0'), (3, 'SPRITE 13,196,28,0,1'), (3, 'ROTATE 13,90'), (3, '?1,12,13'),
            (4, 'ROTATE 12,90'), (4, 'SPRITE 14,207,52,0,1'), (4, '?1,12,14'), (5, 'SPRITE 14,207,51,0,1'), (5, '?1,12,14'),
            # HITTILE: hero (sheet 0) at 24,40 is clear of the brick border (tile 2, column 0); 4x reaches it
            (1, 'MAP 0'), (1, 'SPRITE 20,24,40,0'), (1, '?3,20,2'), (2, 'SCALE 20,400'), (2, '?3,20,2'), (2, '?4,20,0'),
            (3, 'SCALE 20,100'), (3, 'ROTATE 20,90'), (3, '?3,20,2')]
    out, a = run(b, rows, 6)
    check('HIT 10,11 apart unscaled', a['?1,10,11@1'] == [0, 0, 0, 0], str(a['?1,10,11@1']))
    check('HIT 11 nothing unscaled', a['?2,11,0@1'] == [-1, 0, -1, 0], str(a['?2,11,0@1']))
    check('SCALE 10,200: HIT 10,11 pixels touch', a['?1,10,11@2'] == [1, 1, 0, 0], str(a['?1,10,11@2']))
    check('SCALE 10,200: HIT 11,10 the same both ways', a['?1,11,10@2'] == [1, 1, 0, 0], str(a['?1,11,10@2']))
    check('SCALE 10,200: HIT 11 = 10', a['?2,11,0@2'] == [10, 1, 10, 0], str(a['?2,11,0@2']))
    check('SCALE 10,100: apart again', a['?1,10,11@3'] == [0, 0, 0, 0], str(a['?1,10,11@3']))
    check('HIT 12,13 apart unturned', a['?1,12,13@1'] == [0, 0, 0, 0], str(a['?1,12,13@1']))
    check('ROTATE 12,90: the turned sprite reaches 13 above', a['?1,12,13@2'] == [1, 1, 0, 0], str(a['?1,12,13@2']))
    check('ROTATE 13,90 (8x16 at 200..207 x 24..39) and unturned 12 (y 40..47): one row apart',
          a['?1,12,13@3'] == [0, 0, 0, 0], str(a['?1,12,13@3']))
    check('turned 12 ends at y 51: 14 at y 52 apart', a['?1,12,14@4'][0] == 0, str(a['?1,12,14@4']))
    check('turned 12 ends at y 51: 14 at y 51 touches', a['?1,12,14@5'] == [1, 1, 0, 0], str(a['?1,12,14@5']))
    check('HITTILE 20,2 clear unscaled', a['?3,20,2@1'][0] == 0, str(a['?3,20,2@1']))
    check('SCALE 20,400: HITTILE 20,2 reaches the brick border', a['?3,20,2@2'][0] == 1, str(a['?3,20,2@2']))
    check('SCALE 20,400: TILEAT 20 = same centre tile', a['?4,20,0@2'][1:3] == a['?3,20,2@2'][2:4], f"{a['?4,20,0@2']} {a['?3,20,2@2']}")
    check('ROTATE 20,90 unscaled: clear again', a['?3,20,2@3'][0] == 0, str(a['?3,20,2@3']))
    shutil.rmtree(b, True)
    print('ALL PASS' if not FAILS else f'FAILED: {FAILS}')
    sys.exit(1 if FAILS else 0)

if __name__ == '__main__':
    main()

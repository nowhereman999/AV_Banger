#!/usr/bin/env python3
"""test_video_fx.py - PATH waypoints, STOP PATH, FADE and TINT in the renderer (scripted, headless, silent).
GPL-2.0-or-later. Commands come from the BASIC parser (tools/test_basic.py parse), so the BASIC words,
their bytes and the renderer are checked together. Positions are read back with the frame 13 question
(WHERE), which the scripted renderer prints as "answer <seq> tick <t>: x y frame flags".
"""
import re, subprocess, sys, tempfile
from pathlib import Path
from PIL import Image
sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_basic import ROOT, parse

root = Path(ROOT)
bank = root / 'testassets/video'
FAILS = []
def check(name, ok, info=''):
    print(f"{'PASS' if ok else 'FAIL'}  {name}  {info}", flush=True)
    if not ok: FAILS.append(name)

SUB = bytes([0,1,1,4,2,2,3,2,2,1,1,4,0,0,0,0, 3,5,3,6,4,2,3,2,2,2,5,2,1,5,3,3, 1,2,4,2,2,2,0,0,0,0,0,0,0,0,0,0,
             2,4,5,5,3,2,2,4,2,6,0,0,0,0,0,0, 1,2,2,1,5,5,3,1,0,0,0,0,0,0,0,0, 1,8,8,8,5,5,11,9,4,0,7,4,0,0,0,0,
             5,6,1,2,2,0,0,0,3,0,8,0,0,0,0,0, 0,0,1,1,0,0,0,0,1,3,5,2,0,0,0,0])
HDR = {0x40: 1, 0x41: 1, 0x42: 3, 0x43: 2, 0x44: 2, 0x45: 0, 0x46: 4, 0x47: 3, 0x48: 2, 0x4b: 2}
def parts(line):
    c, p, fl = parse(line)
    assert c >= 1 and not (fl & 4), (line, fl)
    i, out = 0, []
    while i < len(p):
        op = p[i]; body = p[i + 1] if op == 0x41 else (SUB[p[i + 1]] if op == 0x40 else 0)
        n = 1 + HDR[op] + body; out.append(p[i:i + n].hex(' ')); i += n
    return out
seq = [0]
def where(n):
    seq[0] += 1; return f'41 06 a0 {seq[0]:02x} 00 {n:02x} 00 00'

def run(rows, ticks):
    td = tempfile.mkdtemp(prefix='avbfx-'); folder = Path(td)
    lines = []
    for tick, cmd in rows:
        if cmd.startswith('?'): lines.append(f'{tick} {where(int(cmd[1:]))}')
        else: lines += [f'{tick} {p}' for p in parts(cmd)]
    (folder / 'commands').write_text('\n'.join(lines))
    r = subprocess.run([root / 'build/avbvideo', '--bank', bank, '--headless', folder, '--script', folder / 'commands',
                        '--ticks', str(ticks)], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    ans = {}
    for m in re.finditer(r'answer (\d+) tick (\d+): (-?\d+) (-?\d+) (-?\d+) (-?\d+)', r.stdout):
        ans[int(m.group(1))] = [int(m.group(k)) for k in range(3, 7)]
    return folder, ans

def main():
    subprocess.run(['make', '-s', 'avbvideo'], cwd=root, check=True)
    # ---- paths. Speed 16 = 1 px a tick, 32 = 2 px a tick.
    rows = [(0, 'BANK 1'), (0, 'MODE 2'), (0, 'CLS 0'),
            (0, 'SPRITE 0,10,80,0'), (0, 'PATH 0,10,80,74,80,74,120,16'),           # once: right 64 px, down 40 px
            (0, 'SPRITE 1,0,0,0'), (0, 'PATH 1,0,0,32,0,32,1'),                     # loop between two points
            (0, 'SPRITE 2,0,40,0'), (0, 'PATH 2,0,40,16,40,32,40,32,2'),            # ping-pong over three points
            (0, 'SPRITE 3,100,100,0'), (0, 'PATH 3,100,100,200,100,16,1'), (10, 'STOP PATH 3'),
            (0, 'SPRITE 4,50,50,0'), (0, 'PATH 4,50,50,150,50,16,1'), (5, 'SPRITE 4,60,60,0'),   # SPRITE cancels the path
            (0, 'SPRITE 5,0,150,0'), (0, 'PATH 5,0,150,30,150,16'), (5, 'MOVE 5,0,150,0'),       # MOVE cancels it too
            (0, 'SPRITE 6,0,0,0'), (0, 'PATH 6,0,0,3,4,6,8,9,12,160'),           # 10 px a tick: a corner inside a tick
            (10, '?0'), (80, '?0'), (110, '?0'),
            (16, '?1'), (24, '?1'), (32, '?1'), (40, '?1'),
            (16, '?2'), (24, '?2'), (40, '?2'), (64, '?2'), (72, '?2'),
            (20, '?3'), (20, '?4'), (20, '?5'), (1, '?6'), (2, '?6')]
    rows.sort(key=lambda r: r[0])
    folder, a = run(rows, 112)
    order = [r for r in rows if r[1].startswith('?')]          # WHERE seq numbers follow the sorted rows
    got = {(t, int(c[1:])): a.get(i + 1) for i, (t, c) in enumerate(order)}
    check('PATH once: 1 px a tick along the first leg', got[(10, 0)] == [20, 80, 0, 1 | 2 | 16 | 32], str(got[(10, 0)]))
    check('PATH once: second leg', got[(80, 0)] == [74, 96, 0, 1 | 2 | 16 | 32], str(got[(80, 0)]))
    check('PATH once: stops at the last point, path flags clear', got[(110, 0)] == [74, 120, 0, 1 | 16], str(got[(110, 0)]))
    check('PATH loop: at the far point after 16 ticks', got[(16, 1)][:2] == [32, 0], str(got[(16, 1)]))
    check('PATH loop: halfway back after 24', got[(24, 1)][:2] == [16, 0], str(got[(24, 1)]))
    check('PATH loop: back at the start after 32', got[(32, 1)][:2] == [0, 0], str(got[(32, 1)]))
    check('PATH loop: out again after 40, still on the path', got[(40, 1)][:2] == [16, 0] and got[(40, 1)][3] & 32, str(got[(40, 1)]))
    check('PATH ping-pong: end after 16 ticks', got[(16, 2)][:2] == [32, 40], str(got[(16, 2)]))
    check('PATH ping-pong: turned back after 24', got[(24, 2)][:2] == [16, 40], str(got[(24, 2)]))
    check('PATH ping-pong: far end again after 40', got[(40, 2)][:2] == [16, 40] or got[(40, 2)][:2] == [32, 40], str(got[(40, 2)]))
    check('PATH ping-pong: after 64 / 72', got[(64, 2)][:2] == [0, 40] and got[(72, 2)][:2] == [16, 40], f'{got[(64, 2)]} {got[(72, 2)]}')
    check('STOP PATH: stays where it stopped', got[(20, 3)][:2] == [110, 100] and not got[(20, 3)][3] & 34, str(got[(20, 3)]))
    check('SPRITE n,x,y cancels the path', got[(20, 4)][:2] == [60, 60] and not got[(20, 4)][3] & 32, str(got[(20, 4)]))
    check('MOVE cancels the path', got[(20, 5)][:2] == [0, 150] and not got[(20, 5)][3] & 32, str(got[(20, 5)]))
    check('fast path takes a corner inside one tick', got[(1, 6)][:2] == [6, 8] and got[(2, 6)][:2] == [9, 12] and not got[(2, 6)][3] & 32, f'{got[(1, 6)]} {got[(2, 6)]}')
    f10 = Image.open(folder / 'frame_0010.png').convert('RGB')
    check('PATH: the sprite is drawn where WHERE says (hat at 20+4,80)', f10.getpixel((24, 80)) == (200, 16, 16), str(f10.getpixel((24, 80))))
    # ---- FADE and TINT on a known background: palette 1 = 200,100,50
    C = (200, 100, 50)
    def mix(c, to, amt): return tuple(v + int((t - v) * amt / 255) for v, t in zip(c, to))   # C: truncates toward 0
    rows = [(0, 'MODE 2'), (0, 'PALETTE 1,200,100,50'), (0, 'CLS 1'),
            (1, 'FADE OUT 10'), (20, 'FADE IN 4'), (30, 'TINT 0,0,255,255'), (31, 'TINT 255,255,255,128'),
            (32, 'TINT OFF'), (33, 'FADE 3,0'), (34, 'FADE 2,0'), (40, 'FADE 1,0'), (41, 'MODE 2'),
            (42, 'PALETTE 1,200,100,50'), (42, 'CLS 1'), (50, 'FADE IN 10'),
            (70, 'TINT 0,0,255,64'), (70, 'FADE 1,0')]
    folder, _ = run(rows, 72)
    px = lambda t: Image.open(folder / f'frame_{t:04}.png').convert('RGB').getpixel((5, 5))
    check('screen before FADE', px(0) == C, str(px(0)))
    lvl6 = 0 + (255 - 0) * 5 // 10
    check('FADE OUT 10: halfway after 5 ticks', px(6) == mix(C, (0, 0, 0), lvl6), f'{px(6)} want {mix(C, (0, 0, 0), lvl6)}')
    check('FADE OUT: black at the end and it stays black', px(11) == (0, 0, 0) and px(19) == (0, 0, 0), f'{px(11)} {px(19)}')
    check('FADE IN 4 from black', px(22) == mix(C, (0, 0, 0), 255 + int(-255 * 2 / 4)) and px(24) == C, f'{px(22)} {px(24)}')
    check('TINT 0,0,255,255 = all blue', px(30) == (0, 0, 255), str(px(30)))
    check('TINT 255,255,255,128', px(31) == mix(C, (255, 255, 255), 128), f'{px(31)} want {mix(C, (255, 255, 255), 128)}')
    check('TINT OFF', px(32) == C, str(px(32)))
    check('FADE 3,0 = white at once, FADE 2,0 = back', px(33) == (255, 255, 255) and px(34) == C, f'{px(33)} {px(34)}')
    check('MODE clears a fade-out', px(40) == (0, 0, 0) and px(42) == C, f'{px(40)} {px(42)}')
    check('FADE IN on a clear screen starts black', px(50) == (0, 0, 0) and px(55) == mix(C, (0, 0, 0), 255 + int(-255 * 5 / 10)) and px(60) == C,
          f'{px(50)} {px(55)} {px(60)}')
    check('TINT then FADE: fade wins (black)', px(70) == (0, 0, 0), str(px(70)))
    print('ALL PASS' if not FAILS else f'FAILED: {FAILS}')
    return 1 if FAILS else 0

if __name__ == '__main__':
    sys.exit(main())

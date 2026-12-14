#!/usr/bin/env python3
"""Regenerate testassets/video/002: original CC0 16x16 tiles and a 40x24 map for BASIC MAP/SCROLL.
GPL-2.0-or-later (the generated art is CC0). Needs Pillow.

Tiles: 0 grass, 1 water, 2 brick wall, 3 sand path, 4 flowers.
Map:   brick border, sand paths crossing at column 20 / row 12, a lake at columns 28-35 rows 3-8
       (off-screen until the map scrolls right), flowers at columns 4-7 rows 15-18.
"""
from pathlib import Path
import shutil
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'testassets/video/002'
GRASS, WATER, BRICK, SAND, FLOWER = range(5)
COLORS = [(34, 139, 34), (30, 90, 200), (150, 60, 40), (220, 190, 120), (34, 139, 34)]

def tiles():
    im = Image.new('RGBA', (16 * 5, 16), (0, 0, 0, 255))
    px = im.load()
    for t, c in enumerate(COLORS):
        for y in range(16):
            for x in range(16):
                col = c
                if t == GRASS and (x * 7 + y * 3) % 11 == 0: col = (20, 110, 20)
                if t == WATER and y % 4 == 1 and (x + y) % 8 < 3: col = (120, 170, 240)
                if t == BRICK and (y % 8 == 7 or (x + (8 if y % 16 >= 8 else 0)) % 16 == 15): col = (200, 200, 190)
                if t == SAND and (x * 5 + y * 9) % 13 == 0: col = (190, 160, 100)
                if t == FLOWER and x % 8 in (3, 4) and y % 8 in (3, 4): col = (240, 220, 40)
                px[t * 16 + x, y] = col + (255,)
    return im

def world():
    cols, rows = 40, 24
    m = [[GRASS] * cols for _ in range(rows)]
    for y in range(rows):
        for x in range(cols):
            if x in (0, cols - 1) or y in (0, rows - 1): m[y][x] = BRICK
            elif x == 20 or y == 12: m[y][x] = SAND
            elif 28 <= x <= 35 and 3 <= y <= 8: m[y][x] = WATER
            elif 4 <= x <= 7 and 15 <= y <= 18: m[y][x] = FLOWER
    return m

def main():
    OUT.mkdir(parents=True, exist_ok=True)
    tiles().save(OUT / 'tiles.png')
    (OUT / 'map.csv').write_text(''.join(','.join(map(str, r)) + '\n' for r in world()))
    shutil.copy2(ROOT / 'testassets/video/001/hero.png', OUT / 'hero.png')
    (OUT / 'bank.txt').write_text(
        '# Sample tile-map bank for BASIC MAP/SCROLL/TILE/CAMERA (CC0, tools/make_scroll_bank.py).\n'
        '# 16x16 tiles, 40x24 map (640x384 pixels). No `view` line: the map fills the canvas.\n'
        'mode 2\n'
        'tiles 0 tiles.png 16x16\n'
        'map 0 map.csv\n'
        'sheet 0 hero.png 16x16\n'
        'font 0 builtin\n')
    print('wrote', OUT)

if __name__ == '__main__':
    main()

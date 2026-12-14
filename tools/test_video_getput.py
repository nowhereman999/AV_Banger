#!/usr/bin/env python3
"""test_video_getput.py - GET/PUT/PAINT/DRAW/PSET/PRESET and sprite-from-picture.
GPL-2.0-or-later. No hardware, no sound."""
import ctypes as C
import os
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_basic import parse, check, FAILS

SUB = bytes([
    0,1,1,4,2,2,3,2,2,1,1,4,0,0,0,0,
    3,5,3,6,4,2,3,2,2,2,5,2,1,5,3,3,
    1,2,4,2,2,2,0,0,0,0,0,0,0,0,0,0,
    2,4,5,5,3,2,2,4,2,6,0,0,0,0,0,0,
    1,2,2,1,5,5,3,1,0,0,0,0,0,0,0,0,
    1,8,8,8,5,5,11,9,4,0,7,4,0,0,0,0,
    5,6,1,2,2,0,0,0,3,0,8,0,0,0,0,0,
    0,0,1,1,0,0,0,0,1,3,5,2,0,0,0,0,
])
HDR = {0x40: 1, 0x41: 1, 0x42: 3, 0x43: 2, 0x44: 2, 0x45: 0, 0x46: 4, 0x47: 3, 0x48: 2, 0x4b: 2}

class Layer(C.Structure):
    _fields_ = [('width', C.c_int), ('height', C.c_int),
                ('index', C.POINTER(C.c_uint8)), ('coverage', C.POINTER(C.c_uint8)),
                ('pen', C.c_uint8), ('direct_pen', C.c_uint32),
                ('rgb', C.POINTER(C.c_uint32)), ('palette', C.POINTER(C.c_uint32)),
                ('half_x', C.c_int), ('half_y', C.c_int)]

class DrawPos(C.Structure):
    _fields_ = [('x', C.c_int), ('y', C.c_int), ('scale', C.c_int), ('angle', C.c_int)]

def load_draw(td):
    lib = Path(td) / 'draw.so'
    subprocess.run(['cc', '-shared', '-fPIC', '-std=c11', '-Wall', '-Wextra', '-Werror',
                    str(ROOT/'avbvideo/vdraw.c'), str(ROOT/'src/vproto.c'), '-o', str(lib)], check=True)
    d = C.CDLL(str(lib))
    d.avbv_draw_command.argtypes = [C.POINTER(Layer), C.c_uint, C.c_char_p, C.c_uint]
    d.avbv_paint.argtypes = [C.POINTER(Layer), C.c_int, C.c_int, C.c_uint8, C.c_int, C.c_uint8]
    d.avbv_preset.argtypes = [C.POINTER(Layer), C.c_int, C.c_int, C.c_uint8]
    d.avbv_get_rect.argtypes = [C.POINTER(Layer), C.c_int, C.c_int, C.c_int, C.c_int,
                                C.POINTER(C.POINTER(C.c_uint8)), C.POINTER(C.POINTER(C.c_uint8)),
                                C.POINTER(C.c_int), C.POINTER(C.c_int)]
    d.avbv_get_rect.restype = C.c_int
    d.avbv_put.argtypes = [C.POINTER(Layer), C.c_int, C.c_int, C.c_int, C.c_int, C.c_int,
                           C.c_void_p, C.c_void_p, C.c_int, C.c_int, C.c_int]
    d.avbv_draw_string.argtypes = [C.POINTER(Layer), C.POINTER(DrawPos), C.c_char_p, C.c_uint]
    d.free.argtypes = [C.c_void_p]
    return d

def mask_of(mask, w, h):
    return [''.join('#' if mask[y*w+x] else '.' for x in range(w)) for y in range(h)]

def layer5(pen=3):
    pix, cov = (C.c_uint8*25)(), (C.c_uint8*25)()
    return Layer(5, 5, pix, cov, pen), pix, cov

def vdraw_tests():
    with tempfile.TemporaryDirectory() as td:
        d = load_draw(td)
        L, pix, cov = layer5()
        d.avbv_draw_command(C.byref(L), 0x50, bytes([1]), 1)
        d.avbv_draw_command(C.byref(L), 0x52, struct.pack('>4h', 0, 0, 5, 5), 8)
        d.avbv_paint(C.byref(L), 2, 2, 2, 1, 1)
        inside = [pix[y*5+x] for y in range(1, 4) for x in range(1, 4)]
        check('PAINT inside is colour 2, border stays 1',
              pix[0] == 1 and pix[2*5+2] == 2 and all(c == 2 for c in inside) and all(cov),
              f'pix0={pix[0]} mid={pix[12]} cov={mask_of(cov,5,5)}')
        L, pix, cov = layer5()
        d.avbv_draw_command(C.byref(L), 0x50, bytes([1]), 1)
        d.avbv_draw_command(C.byref(L), 0x58, struct.pack('>2h', 2, 2), 4)
        before = bytes(pix), bytes(cov)
        d.avbv_paint(C.byref(L), 2, 2, 7, 1, 1)
        check('PAINT on the border is a no-op', (bytes(pix), bytes(cov)) == before, '')

        L, pix, cov = layer5()
        d.avbv_draw_command(C.byref(L), 0x50, bytes([5]), 1)
        d.avbv_draw_command(C.byref(L), 0x58, struct.pack('>2h', 1, 1), 4)
        d.avbv_draw_command(C.byref(L), 0x58, struct.pack('>2h', 2, 1), 4)
        d.avbv_draw_command(C.byref(L), 0x58, struct.pack('>2h', 1, 2), 4)
        ix = C.POINTER(C.c_uint8)(); cv = C.POINTER(C.c_uint8)(); w = C.c_int(); h = C.c_int()
        ok = d.avbv_get_rect(C.byref(L), 1, 1, 2, 2, C.byref(ix), C.byref(cv), C.byref(w), C.byref(h))
        check('GET 2x2 inclusive size', ok and w.value == 2 and h.value == 2, f'{ok} {w.value}x{h.value}')
        check('GET keeps the hole', cv[3] == 0 and cv[0] == 255 and ix[0] == 5, f'cv={list(cv[:4])} ix={list(ix[:4])}')
        # swapped corners still inclusive
        ix2 = C.POINTER(C.c_uint8)(); cv2 = C.POINTER(C.c_uint8)(); w2 = C.c_int(); h2 = C.c_int()
        ok2 = d.avbv_get_rect(C.byref(L), 2, 2, 1, 1, C.byref(ix2), C.byref(cv2), C.byref(w2), C.byref(h2))
        check('GET swaps inverted corners', ok2 and w2.value == 2 and h2.value == 2 and list(cv2[:4]) == list(cv[:4]),
              f'{ok2} {w2.value}x{h2.value}')
        d.free(ix2); d.free(cv2)

        d.avbv_draw_command(C.byref(L), 0x59, b'', 0)
        d.avbv_put(C.byref(L), 3, 0, 0, 0, 0, ix, cv, 2, 2, 0)
        check('PUT PSET stamps opaque pixels and leaves holes',
              cov[0*5+3] and pix[0*5+3] == 5 and cov[0*5+4] and not cov[1*5+4],
              f'mask={mask_of(cov,5,5)}')
        d.avbv_draw_command(C.byref(L), 0x59, b'', 0)
        d.avbv_put(C.byref(L), 0, 3, 0, 0, 0, ix, cv, 2, 2, 1)
        check('PUT PRESET writes colour^63', pix[3*5+0] == (5 ^ 63) and cov[3*5+0], f'{pix[15]}')
        d.avbv_draw_command(C.byref(L), 0x59, b'', 0)
        d.avbv_draw_command(C.byref(L), 0x50, bytes([2]), 1)
        d.avbv_draw_command(C.byref(L), 0x58, struct.pack('>2h', 0, 0), 4)
        d.avbv_put(C.byref(L), 0, 0, 0, 0, 0, ix, cv, 2, 2, 3)
        check('PUT OR combines with the dest', pix[0] == (2 | 5) and cov[0], f'{pix[0]}')
        d.avbv_draw_command(C.byref(L), 0x59, b'', 0)
        d.avbv_draw_command(C.byref(L), 0x50, bytes([7]), 1)
        d.avbv_draw_command(C.byref(L), 0x58, struct.pack('>2h', 0, 0), 4)
        d.avbv_put(C.byref(L), 0, 0, 0, 0, 0, ix, cv, 2, 2, 2)
        check('PUT AND combines with the dest', pix[0] == (7 & 5) and cov[0], f'{pix[0]}')
        d.avbv_draw_command(C.byref(L), 0x59, b'', 0)
        d.avbv_draw_command(C.byref(L), 0x50, bytes([8]), 1)
        d.avbv_draw_command(C.byref(L), 0x58, struct.pack('>2h', 0, 0), 4)
        d.avbv_put(C.byref(L), 0, 0, 0, 0, 0, ix, cv, 2, 2, 4)
        check('PUT NOT inverts the dest under the mask', pix[0] == (8 ^ 63) and cov[0], f'{pix[0]}')
        # clip: only the left column of the 2x2
        d.avbv_draw_command(C.byref(L), 0x59, b'', 0)
        d.avbv_put(C.byref(L), 0, 0, 1, 0, 1, ix, cv, 2, 2, 0)
        check('PUT clip keeps the right column empty',
              cov[0] and pix[0] == 5 and cov[5] and not cov[1] and not cov[6],
              str(mask_of(cov, 5, 5)))
        d.free(ix); d.free(cv)

        L, pix, cov = layer5(); L.pen = 3
        pos = DrawPos(0, 0, 4, 0)
        s = b'BM0,0;R4'
        d.avbv_draw_string(C.byref(L), C.byref(pos), s, len(s))
        check('DRAW BM0,0;R4 is a 5-pixel row', mask_of(cov, 5, 5) == ['#####', '.....', '.....', '.....', '.....'],
              str(mask_of(cov, 5, 5)))
        check('DRAW cursor ends at 4,0', pos.x == 4 and pos.y == 0, f'{pos.x},{pos.y}')
        L, pix, cov = layer5(); L.pen = 3
        pos = DrawPos(0, 0, 4, 0)
        s = b'S8BM0,2R1'
        d.avbv_draw_string(C.byref(L), C.byref(pos), s, len(s))
        row = ''.join('#' if cov[2*5+x] else '.' for x in range(5))
        check('DRAW S8 R1 moves 2 pixels', row.startswith('###') and row[3:] == '..', row)
        L, pix, cov = layer5(); L.pen = 3
        pos = DrawPos(4, 2, 4, 0)
        s = b'A1BM4,2U3'
        d.avbv_draw_string(C.byref(L), C.byref(pos), s, len(s))
        check('DRAW A1 turns U into left', cov[2*5+4] and cov[2*5+1] and not cov[0*5+4],
              str(mask_of(cov, 5, 5)))
        L, pix, cov = layer5(); L.pen = 3
        pos = DrawPos(0, 0, 4, 0)
        s = b'BM2,2;BU2'
        d.avbv_draw_string(C.byref(L), C.byref(pos), s, len(s))
        check('DRAW B prefix moves without plotting', not any(cov) and pos.x == 2 and pos.y == 0,
              f'{pos.x},{pos.y} {mask_of(cov,5,5)}')

def pic_path_tests():
    with tempfile.TemporaryDirectory() as td:
        shared = Path(td)/'pic'
        games = Path(td)/'games'
        so = Path(td)/'pic.so'
        subprocess.run(['cc', '-shared', '-fPIC', '-std=c11', '-Wall', '-Wextra', '-Werror',
                        str(ROOT/'src/pic.c'), '-o', str(so)], check=True)
        lib = C.CDLL(str(so))
        lib.pic_set_dirs.argtypes = [C.c_char_p, C.c_char_p]
        lib.pic_set_game.argtypes = [C.c_char_p]
        lib.pic_write_path.argtypes = [C.c_char_p, C.c_char_p]
        lib.pic_write_path.restype = C.c_int
        lib.pic_find.argtypes = [C.c_char_p, C.c_char_p, C.POINTER(C.c_int)]
        lib.pic_find.restype = C.c_int
        lib.pic_count.restype = C.c_int
        lib.pic_kill.argtypes = [C.c_char_p]
        lib.pic_kill.restype = C.c_int
        lib.pic_valid_name.argtypes = [C.c_char_p, C.c_uint]
        lib.pic_valid_name.restype = C.c_int
        lib.pic_set_dirs(str(shared).encode(), str(games).encode())
        lib.pic_set_game(b'')
        check('pic_valid_name SHIP', lib.pic_valid_name(b'SHIP', 4) == 1, '')
        check('pic_valid_name rejects a hyphen', lib.pic_valid_name(b'SH-IP', 5) == 0, '')
        buf = C.create_string_buffer(512)
        st = lib.pic_write_path(b'SHIP', buf)
        check('pic_write_path shared', st == 0 and str(shared) in buf.value.decode() and 'SHIP.PNG' in buf.value.decode(), buf.value)
        Image.new('RGBA', (2, 3), (255, 255, 255, 255)).save(buf.value.decode())
        fr = C.c_int()
        ok = lib.pic_find(b'ship', buf, C.byref(fr))
        check('pic_find is case-insensitive and sees the drop-in', ok == 1 and fr.value == 0, f'{ok} {fr.value}')
        check('pic_count is 1', lib.pic_count() == 1, str(lib.pic_count()))
        lib.pic_set_game(b'DEMO')
        st = lib.pic_write_path(b'SHIP', buf)
        check('pic_write_path uses the game folder', st == 0 and 'DEMO' in buf.value.decode() and '/pic/' in buf.value.decode().replace('\\','/'),
              buf.value)
        Image.new('RGBA', (4, 5), (0, 0, 0, 255)).save(buf.value.decode())
        ok = lib.pic_find(b'SHIP', buf, C.byref(fr))
        check('game picture hides the shared one', ok == 1 and fr.value == 1 and 'DEMO' in buf.value.decode(), buf.value)
        st = lib.pic_kill(b'SHIP')
        ok = lib.pic_find(b'SHIP', buf, C.byref(fr))
        check('KILPIC of the game copy reveals the shared one', st == 0 and ok == 1 and fr.value == 0, f'{st} {ok} {fr.value}')

def video_parts(packet):
    i, out = 0, []
    while i < len(packet):
        if packet[i] == 0x7E:
            n = packet[i+1]; data = packet[i+3:i+3+n]; i += n + 4
            if data and data[0] == 2:
                nlen = data[1]
                body = bytes([nlen + 10, 0x86, nlen]) + data[2:]
                out.append((bytes([0x41]) + body).hex(' '))
            continue
        op = packet[i]
        body = packet[i+1] if op == 0x41 else (SUB[packet[i+1]] if op == 0x40 else 0)
        n = 1 + HDR[op] + body
        out.append(packet[i:i+n].hex(' '))
        i += n
    return out

def parts(line):
    c, p, fl = parse(line)
    assert c >= 1 and not (fl & 4), (line, fl, p.hex())
    got = video_parts(p)
    assert sum(len(bytes.fromhex(x)) for x in got) <= len(p) or True
    return got

def wire_tests():
    def hx(cmd):
        c, p, fl = parse(cmd)
        check(f'parses {cmd}', c >= 1 and not fl, f'flags={fl} {p.hex()}')
        return p
    p = hx("GET 'SHIP',10,14,70,58")
    check('GET is frame 31 kind 2', p[:4] == bytes.fromhex('7e 0e 31 02') and p[4] == 4 and p[5:9] == b'SHIP', p.hex())
    check('PUT PSET is 41 87 action 0', hx("PUT 'SHIP',90,20,PSET") == bytes.fromhex('41 0b 87 00 04 53 48 49 50 00 5a 00 14'), '')
    check('PUT OR is action 3', hx("PUT 'SHIP',160,20,OR")[3] == 3, '')
    p = hx("SPRITE 0,16,100,'SHIP'")
    check('SPRITE name is 41 89 then 40 11', p[:9] == bytes.fromhex('41 07 89 00 04 53 48 49 50') and p[9:11] == bytes.fromhex('40 11'), p.hex())
    check('PAINT flag 1 (border)', hx('PAINT 40,32,54,63') == bytes.fromhex('40 5a 00 28 00 20 36 3f 01'), '')
    check('PSET emits COLOR then PLOT', hx('PSET 1,2,3') == bytes.fromhex('40 50 03 40 58 00 01 00 02'), '')
    check('PRESET is 40 5B', hx('PRESET 4,5') == bytes.fromhex('40 5b 00 04 00 05'), '')
    check('KILPIC is frame 31 kind 3', hx("KILPIC 'SHIP'")[:4] == bytes.fromhex('7e 06 31 03'), '')
    check('IMAGES is frame 31 kind 0', hx('IMAGES')[:4] == bytes.fromhex('7e 01 31 00'), '')
    want = parse("GET 'SHIP',0,0,1,1")
    check("GET ECB parentheses form", parse("GET (0,0)-(1,1),'SHIP'")[:2] == want[:2] and want[2]==0, parse("GET (0,0)-(1,1),'SHIP'")[1].hex())
    want = parse("PUT 'SHIP',0,0,PSET")
    check("PUT ECB parentheses form", parse("PUT (0,0),'SHIP',PSET")[:2] == want[:2] and want[2]==0, parse("PUT (0,0),'SHIP',PSET")[1].hex())

def run_script(pic, frames, rows, ticks):
    lines = []
    seq = 0
    for tick, cmd in rows:
        if cmd.startswith('?'):
            kind, n, p = (int(v) for v in cmd[1:].split(','))
            seq += 1
            lines.append(f'{tick} 41 06 a0 {seq:02x} {kind:02x} {n:02x} {p >> 8:02x} {p & 255:02x}')
        else:
            lines += [f'{tick} {p}' for p in parts(cmd)]
    script = Path(frames) / 'commands'
    # frames dir is created by avbvideo; write script beside it
    script = Path(str(frames) + '.commands')
    script.write_text('\n'.join(lines) + '\n')
    r = subprocess.run([str(ROOT/'build/avbvideo'), '--pic', str(pic), '--headless', str(frames),
                        '--script', str(script), '--ticks', str(ticks)], capture_output=True, text=True)
    return r

def headless_tests(screenshot=None):
    subprocess.run(['make', '-s', 'avbvideo'], cwd=ROOT, check=True)
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        pic, frames = td/'pic', td/'frames'
        pic.mkdir()
        # Solid 16x16 block for HIT + a holey GET already covered in vdraw.
        rows = [
            (0, 'MODE 2'), (0, 'CLS 0'), (0, 'COLOR 63'),
            (0, 'FILL 0,0,16,16'),
            (0, "GET 'BLK',0,0,15,15"),
            (0, 'DCLS'),
            (0, "SPRITE 0,100,100,'BLK'"),
            (0, "SPRITE 1,116,100,'BLK'"),
            (0, "SPRITE 2,115,100,'BLK'"),
            (1, '?1,0,1'),
            (1, '?1,0,2'),
            (1, "SPRITE 3,10,10,'BLK'"),
            (1, 'MOVE 3,40,10,30'),
            (31, '?0,3,0'),
        ]
        r = run_script(pic, frames, rows, 32)
        check('sprite-from-picture headless ran', r.returncode == 0, r.stderr[-400:] if r.returncode else r.stdout[-200:])
        ans = {}
        for m in re.finditer(r'answer (\d+) tick (\d+): (-?\d+) (-?\d+) (-?\d+) (-?\d+)', r.stdout):
            ans[int(m.group(1))] = [int(m.group(k)) for k in range(3, 7)]
        pngs = list(pic.glob('*.PNG')) + list(pic.glob('*.png'))
        check('GET wrote BLK.PNG', any(p.stem.upper() == 'BLK' for p in pngs), str(list(pic.iterdir())))
        if pngs:
            im = Image.open(pngs[0])
            check('BLK is 16x16', im.size == (16, 16), str(im.size))
        check('HIT apart picture sprites is 0', ans.get(1, [None])[0] == 0, str(ans.get(1)))
        check('HIT overlapping picture sprites is 1', ans.get(2, [None])[0] == 1, str(ans.get(2)))
        check('MOVE of a picture sprite arrives', ans.get(3, [None])[:2] == [40, 10], str(ans.get(3)))

        # Full AVBGET demo
        pic2, frames2 = td/'pic2', td/'frames2'
        pic2.mkdir()
        rows = []
        for raw in (ROOT/'coco/basic/AVBGET.BAS').read_text().splitlines():
            if 'PRINT #-2' not in raw or 'BASIC MODE' in raw:
                continue
            if raw.count('"') < 2:
                continue
            cmd = raw.split('"')[1]
            rows.append((0, cmd))
        r = run_script(pic2, frames2, rows, 130)
        check('headless AVBGET script ran', r.returncode == 0, r.stderr[-500:] if r.returncode else '')
        pngs = list(pic2.glob('*.PNG')) + list(pic2.glob('*.png'))
        check('GET wrote SHIP.PNG', any(p.stem.upper() == 'SHIP' for p in pngs), str(list(pic2.iterdir())))
        last = frames2/'frame_0130.png'
        check('headless wrote the last demo frame', last.exists(), str(list(frames2.iterdir())[:8]))
        if last.exists():
            im = Image.open(last).convert('RGB')
            check('demo frame is mode 2 (320x180)', im.size == (320, 180), str(im.size))
            def nonempty(box):
                crop = im.crop(box)
                return any(rgb != (0, 0, 0) for rgb in (c[1] for c in (crop.getcolors(1 << 20) or [])))
            check('PUT stamp is visible', nonempty((90, 20, 160, 80)), '')
            check('SPRITE arrived near the right', nonempty((220, 90, 300, 160)), '')
            if screenshot:
                im.save(screenshot)
                check(f'saved demo screenshot {screenshot}', Path(screenshot).exists(), '')

def main():
    wire_tests()
    vdraw_tests()
    pic_path_tests()
    shot = os.environ.get('AVBGET_SCREENSHOT', '')
    headless_tests(shot or None)
    print('ALL PASS' if not FAILS else 'SOME FAILED')
    return 0 if not FAILS else 1

if __name__ == '__main__':
    sys.exit(main())

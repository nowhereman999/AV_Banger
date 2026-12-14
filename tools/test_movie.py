#!/usr/bin/env python3
"""Unit tests for CoCo BASIC MOVIE commands, proto1 dispatch, and file lookup; GPL-2.0-or-later."""
import ctypes as C
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import test_fastprint3 as fp3

AVBT_BAD = 4
F1_MOVIE = 0x35
F1_FASTPRINT = 0x33


def f35(payload: bytes) -> bytes:
    d = bytes([len(payload), F1_MOVIE]) + payload
    return b'\x7e' + d + bytes([(-sum(d)) & 0xFF])


def test_parser(lib):
    lib.avbtext_parse.argtypes = [
        C.c_char_p, C.POINTER(C.c_uint8), C.c_uint,
        C.POINTER(C.c_uint), C.POINTER(C.c_uint),
    ]

    def parse(s: str):
        out = (C.c_uint8 * 256)()
        n = C.c_uint()
        fl = C.c_uint()
        c = lib.avbtext_parse(s.encode(), out, 256, C.byref(n), C.byref(fl))
        return c, bytes(out[:n.value]), fl.value

    cases = [
        ('MOVIE 201', f35(bytes([0, 0, 201, 0, 0, 0, 0, 0]))),
        ('movie 201,1', f35(bytes([0, 0, 201, 1, 0, 0, 0, 0]))),
        ('MOVIE 201,1:30', f35(bytes([0, 0, 201, 0, 0, 0x01, 0x5F, 0x90]))),      # 90000 ms
        ('MOVIE 201,1,1:30', f35(bytes([0, 0, 201, 1, 0, 0x01, 0x5F, 0x90]))),
        ('MOVIE 201,50%', f35(bytes([0, 0, 201, 0, 1, 0x00, 0x13, 0x88]))),       # 5000 = 50.00%
        ('MOVIE 0', f35(bytes([1]))),
        ('STOP MOVIE', f35(bytes([1]))),
        ('STOPMOVIE', f35(bytes([1]))),
        ('PAUSE MOVIE', f35(bytes([2]))),
        ('RESUME MOVIE', f35(bytes([3]))),
        ('SEEK MOVIE,90', f35(bytes([4, 0, 0x01, 0x5F, 0x90]))),
        ('SEEK MOVIE,1:30', f35(bytes([4, 0, 0x01, 0x5F, 0x90]))),
        ('SEEK MOVIE,50%', f35(bytes([4, 1, 0x00, 0x13, 0x88]))),
        ('SKIP MOVIE,15', f35(bytes([5, 0x00, 0x3A, 0x98]))),                     # +15000 ms
        ('SKIP MOVIE,+15', f35(bytes([5, 0x00, 0x3A, 0x98]))),
        ('SKIP MOVIE,-15', f35(bytes([5, 0xFF, 0xC5, 0x68]))),                    # -15000 ms (24-bit 2s comp)
        ('SKIP MOVIE,2:00', f35(bytes([5, 0x01, 0xD4, 0xC0]))),                   # +120000 ms
        ('SKIP MOVIE,-2:00', f35(bytes([5, 0xFE, 0x2B, 0x40]))),                  # -120000 ms
        ('MOVIE VOL,0', f35(bytes([6, 0]))),
        ('MOVIE VOL,12', f35(bytes([6, 204]))),
        ('MOVIE VOL,15', f35(bytes([6, 255]))),
        ('MOVIE SPEED,50', f35(bytes([7, 50]))),
        ('MOVIE SPEED,150', f35(bytes([7, 150]))),
        ('MOVIE SPEED,200', f35(bytes([7, 200]))),
        ('MOVIE STAT', f35(bytes([8]))),
        ('MOVIE VOL,12:MOVIE 201,1', f35(bytes([6, 204])) + f35(bytes([0, 0, 201, 1, 0, 0, 0, 0]))),
        ('MOVIES', f35(bytes([9, 0, 0, 0]))),
        ('MOVIES 1', f35(bytes([9, 0, 0, 1]))),
        ('MUSICS', f35(bytes([9, 1, 0, 0]))),
        ('MUSICS 3', f35(bytes([9, 1, 0, 3]))),
        ('SONGS', f35(bytes([9, 2, 0, 0]))),
        ('SONGS 2', f35(bytes([9, 2, 0, 2]))),
        ('MOVIE OVERLAY,1', f35(bytes([10, 1]))),
        ('MOVIE OVERLAY,0', f35(bytes([10, 0]))),
    ]
    for line, want in cases:
        c, out, fl = parse(line)
        assert out == want and not (fl & AVBT_BAD), (line, c, out.hex(), want.hex(), fl)

    for bad in [
        'MOVIE',
        'MOVIE 10000',
        'MOVIE VOL,16',
        'MOVIE SPEED,20',
        'MOVIE SPEED,250',
        'SKIP MOVIE,50%',
        'SEEK MOVIE',
        'STOP MOVIE 1',
        'MOVIE STAT 1',
    ]:
        c, out, fl = parse(bad)
        assert fl & AVBT_BAD, (bad, c, out.hex(), fl)


def test_fast_print_dispatch(lib):
    lib.test_init()
    for seq, cmd in enumerate([
        'MOVIE 201',
        'PAUSE MOVIE',
        'RESUME MOVIE',
        'SEEK MOVIE,1:30',
        'SKIP MOVIE,-15',
        'MOVIE VOL,12',
        'MOVIE SPEED,150',
        'STOP MOVIE',
    ], start=1):
        rep = fp3.feed(lib, fp3.frame(F1_FASTPRINT, bytes([1, seq]) + cmd.encode()))
        assert len(rep) >= 6 and rep[2] == F1_FASTPRINT and rep[3] == 0 and rep[4] == seq, (cmd, rep.hex())


def test_movie_file_lookup(tmp: Path):
    so = tmp / 'libmovie_find.so'
    sdl_cflags = subprocess.check_output(['pkg-config', '--cflags', 'sdl2'], text=True).split()
    sdl_libs = subprocess.check_output(['pkg-config', '--libs', 'sdl2'], text=True).split()
    subprocess.check_call([
        'cc', '-shared', '-fPIC', '-O1', '-Wall', '-Wextra', '-Werror', '-std=gnu11',
        '-I', str(ROOT / 'src'), *sdl_cflags,
        str(ROOT / 'avbvideo/movie.c'), *sdl_libs, '-o', str(so),
    ])
    mlib = C.CDLL(str(so))
    mlib.movie_find_file.argtypes = [C.c_char_p, C.c_uint, C.c_char_p, C.c_size_t]
    mlib.movie_find_file.restype = C.c_int

    mdir = tmp / 'movies'
    mdir.mkdir()
    (mdir / '._201-intro.mp4').write_bytes(b'appledouble')
    (mdir / '201-notes.txt').write_text('not a movie')
    (mdir / '2010-other.mp4').write_bytes(b'other')
    (mdir / '201-intro.mp4').write_bytes(b'movie201')
    (mdir / '002_lair.MOV').write_bytes(b'movie2')

    buf = C.create_string_buffer(512)
    assert mlib.movie_find_file(str(mdir).encode(), 201, buf, 512) == 1
    assert buf.value.decode().endswith('/201-intro.mp4'), buf.value
    assert mlib.movie_find_file(str(mdir).encode(), 2, buf, 512) == 1
    assert buf.value.decode().endswith('/002_lair.MOV'), buf.value
    assert mlib.movie_find_file(str(mdir).encode(), 99, buf, 512) == 0


def test_medialist_browser(lib, tmp: Path):
    mdir = tmp / 'ml_movies'
    mdir.mkdir()
    (mdir / '._201-hidden.mp4').write_bytes(b'x')
    (mdir / '201-space_ace.mp4').write_bytes(b'x')
    (mdir / '005-intro.mkv').write_bytes(b'x')
    os.environ['AVB_MOVIE_DIR'] = str(mdir)
    try:
        lib.test_init()
        # Summary: count=2, first=5, last=201
        rep = fp3.feed(lib, fp3.frame(F1_FASTPRINT, bytes([1, 1]) + b'MOVIES'))
        assert rep[3] == 0 and rep[4] == 1 and rep[5] == F1_MOVIE and rep[6] == 8, rep.hex()
        w = [int.from_bytes(rep[7 + 2 * i:9 + 2 * i], 'big') for i in range(4)]
        assert w == [0, 2, 5, 201], w

        # Entry 1: num=5, label="INTRO"
        rep = fp3.feed(lib, fp3.frame(F1_FASTPRINT, bytes([1, 2]) + b'MOVIES 1'))
        assert rep[3] == 0 and rep[6] == 32, rep.hex()
        w = [int.from_bytes(rep[7 + 2 * i:9 + 2 * i], 'big') for i in range(16)]
        assert w[0] == 0 and w[1] == 5 and w[2] == 5, w
        assert ''.join(chr(w[3 + i]) for i in range(w[2])) == 'INTRO'

        # Entry 2: num=201, label="SPACE_ACE"
        rep = fp3.feed(lib, fp3.frame(F1_FASTPRINT, bytes([1, 3]) + b'MOVIES 2'))
        w = [int.from_bytes(rep[7 + 2 * i:9 + 2 * i], 'big') for i in range(16)]
        assert w[0] == 0 and w[1] == 201 and ''.join(chr(w[3 + i]) for i in range(w[2])) == 'SPACE_ACE', w

        # Entry 3: out of range -> status=1
        rep = fp3.feed(lib, fp3.frame(F1_FASTPRINT, bytes([1, 4]) + b'MOVIES 3'))
        w = [int.from_bytes(rep[7 + 2 * i:9 + 2 * i], 'big') for i in range(4)]
        assert w[0] == 1, w
    finally:
        os.environ.pop('AVB_MOVIE_DIR', None)


def main():
    with tempfile.TemporaryDirectory(prefix='avb-movie-test-') as td:
        tmp = Path(td)
        lib = fp3.build_lib(tmp / 'fp3')
        test_parser(lib)
        test_fast_print_dispatch(lib)
        test_movie_file_lookup(tmp)
        test_medialist_browser(lib, tmp)
    print('PASS: all MOVIE BASIC parser, fast-print dispatch, file lookup, and media browser checks')


if __name__ == '__main__':
    main()

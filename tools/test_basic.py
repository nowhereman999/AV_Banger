#!/usr/bin/env python3
"""test_basic.py - AV_Banger 1.2 BASIC/ML link tests (GPL-2.0-or-later). No hardware, no sound.

Builds src/avbmode.c as a shared library and drives it with a bit-level co-simulation:
  * the CoCo side writes real waveforms (tools/uartsim.py): BASIC PRINT #-2 at 600/9600 with
    the ROM's wait-for-READY handshake (1.2 ROM: before each character; 1.0/1.1: after),
    or avbdrv1-style machine code at 38400 with its query receiver (avb_rxv) reading the Pi TX;
  * the Pi side models the PL011 receiver at whatever baud avbmode picks, FIFO batching
    (8 bytes or 32 idle bit times) and PARMRK delivery, BREAK on its TX, READY pulses,
    and a small protocol 1.x model that answers VERSION.
Also unit-tests the BASIC text parser.

  python3 tools/test_basic.py [-v]
"""
import ctypes as C, os, random, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from uartsim import Line, send_byte, pl011_decode, parmrk, low_runs

VERBOSE = '-v' in sys.argv
FAILS = []
def check(name, ok, info=''):
    print(f"{'PASS' if ok else 'FAIL'}  {name}  {info}")
    if not ok: FAILS.append(name)

def build():
    out = os.path.join(tempfile.mkdtemp(prefix='avbmode-'), 'libavbmode.so')
    stub=os.path.join(os.path.dirname(out),'pair_stub.c')
    with open(stub,'w') as f:f.write('void pair_on_reset(void) {}\n')
    subprocess.check_call(['gcc', '-shared', '-fPIC', '-O1', '-Wall', '-Wextra', '-Werror', '-std=gnu11',
                           '-I', os.path.join(ROOT, 'src'), os.path.join(ROOT, 'src', 'avbmode.c'), stub, '-o', out])
    return C.CDLL(out)
lib = build()
SETI = C.CFUNCTYPE(None, C.c_void_p, C.c_int)
VOID = C.CFUNCTYPE(None, C.c_void_p)
PROTO = C.CFUNCTYPE(C.c_int, C.c_void_p, C.POINTER(C.c_uint8), C.c_uint)
LOG = C.CFUNCTYPE(None, C.c_void_p, C.c_char_p)
MODEM_CB = C.CFUNCTYPE(None, C.c_void_p, C.c_int, C.POINTER(C.c_uint8), C.c_uint)
class Ops(C.Structure):
    _fields_ = [('set_baud', SETI), ('set_break', SETI), ('pulse', VOID), ('proto', PROTO), ('proto_reset', VOID), ('log', LOG), ('modem', MODEM_CB), ('printer', MODEM_CB)]
lib.avbmode_init.argtypes = [C.c_void_p, C.POINTER(Ops), C.c_void_p, C.c_uint32]
lib.avbmode_rx.argtypes = [C.c_void_p, C.c_char_p, C.c_uint, C.c_uint32]
lib.avbmode_tick.argtypes = [C.c_void_p, C.c_uint32]; lib.avbmode_tick.restype = C.c_uint
lib.avbmode_config.argtypes = [C.c_void_p, C.c_uint, C.c_uint, C.c_uint]
for f in ('avbmode_mode', 'avbmode_baud', 'avbmode_break'): getattr(lib, f).argtypes = [C.c_void_p]
lib.avbtext_parse.argtypes = [C.c_char_p, C.POINTER(C.c_uint8), C.c_uint, C.POINTER(C.c_uint), C.POINTER(C.c_uint)]
lib.avbtext_low_runs.argtypes = [C.c_uint8]
lib.avbmode_weak.argtypes = [C.c_void_p, C.c_int]
MODES = ['AUTO', 'DETECT', 'FAST', 'BASIC', 'COCOMP3', 'MODEM', 'PRINTER']

# ------------------------------------------------------------------ parser
def parse(s):
    out = (C.c_uint8 * 256)(); n = C.c_uint(); fl = C.c_uint()          # AVBM_OUT_MAX
    c = lib.avbtext_parse(s.encode(), out, 256, C.byref(n), C.byref(fl))
    return c, bytes(out[:n.value]), fl.value

def parser_tests():
    T = [
        ('SONG 98', b'\x18\x62\x00'), ('song98', b'\x18\x62\x00'), ('M98', b'\x18\x62\x00'), ('m 98', b'\x18\x62\x00'),
        ('LOOP 97', b'\x18\x61\x01'), ('L97', b'\x18\x61\x01'),
        ('SFX 5', b'\x01\x05'), ('S5', b'\x01\x05'), ('S5S7', b'\x01\x05\x01\x07'), ('S 5 S 7', b'\x01\x05\x01\x07'),
        ('S200', b'\x01\xc8'), ('SFX 255', b'\x01\xff'),
        ('STOP', b'\x0a'), ('STOP SONG', b'\x19\x00'), ('STOPSFX', b'\x03\xff'), ('PAUSE', b'\x0b'), ('RESUME', b'\x0c'),
        ('S 5 ', b'\x01\x05'), ('VOL 10:LOOP 97', b'\x08\x00\xaa\x18\x61\x01'), ('S5:S7', b'\x01\x05\x01\x07'),
        ('VOL 15', b'\x08\x00\xff'), ('V0', b'\x08\x00\x00'), ('V8', b'\x08\x00\x88'),
        ('SONG 98:SFX 5;S7', b'\x18\x62\x00\x01\x05\x01\x07'), ('S5,S6', b'\x01\x05\x01\x06'),
        ('S5STOP', b'\x01\x05\x0a'), ('M98S1', b'\x18\x62\x00\x01\x01'),
        (' SONG  98 ', b'\x18\x62\x00'), ('S 5 ', b'\x01\x05'),          # BASIC prints numbers with spaces
    ]
    for s, want in T:
        c, b, fl = parse(s)
        check(f'parse "{s}"', b == want and not (fl & 4), f'{b.hex()} flags {fl}')
    # 1.4: MUSIC n[,loop] = music-folder track n on the stream (20 t f; 256-9999 as frame 28), STOP MUSIC = 21
    def f28(t, lp):
        d = bytes([3, 0x28, t >> 8, t & 0xFF, lp]); return b'\x7e' + d + bytes([(-sum(d)) & 0xFF])
    TM = [('MUSIC 4', b'\x20\x04\x00'), ('music5', b'\x20\x05\x00'), ('MUSIC 4,1', b'\x20\x04\x01'),
          ('MUSIC 5,0', b'\x20\x05\x00'), ('MUSIC 255', b'\x20\xff\x00'), ('MUSIC 300', f28(300, 0)),
          ('MUSIC 9999,1', f28(9999, 1)), ('STOP MUSIC', b'\x21'), ('STOPMUSIC', b'\x21'), ('MUSIC 0', b'\x21'),
          ('VOL 12:MUSIC 4', b'\x08\x00\xcc\x20\x04\x00'), ('MUSIC 4:ROUTE 1,0,8', b'\x20\x04\x00\x24\x01\x01\x01'),
          ('MUSIC 4:BUSROOM 1,180', b'\x20\x04\x00\x25\x01\x01\x80'), ('M98', b'\x18\x62\x00'), ('STOP', b'\x0a'),
          ('MUSIC 4,S5', b'\x20\x04\x00\x01\x05')]
    for s, want in TM:
        c, b, fl = parse(s)
        check(f'parse "{s}"', b == want and not (fl & 4), f'{b.hex()} flags {fl}')
    for bad in ('MUSIC', 'MUSIC 10000', 'MUSIC 4,1,1,1', 'MUSIC 4,1:3'):
        c, b, fl = parse(bad); check(f'parse "{bad}" ignored', b == b'' and fl & 4, f'{b.hex()} {fl}')
    # 1.4: CHIP n[,loop] = chip-folder tune n on bus 4 (short 10 n f), STOP CHIP / CHIP 0 = chip stop (12 00)
    TC = [('CHIP 3', b'\x10\x03\x00'), ('chip3', b'\x10\x03\x00'), ('CHIP 3,1', b'\x10\x03\x01'), ('CHIP 3,0', b'\x10\x03\x00'),
          ('CHIP 255', b'\x10\xff\x00'), ('STOP CHIP', b'\x12\x00'), ('STOPCHIP', b'\x12\x00'), ('stop chip', b'\x12\x00'),
          ('CHIP 0', b'\x12\x00'), ('CHIP 3:ROUTE 4,8', b'\x10\x03\x00\x3b\x04\x08'), ('CHIP 3,1:MUSIC 4', b'\x10\x03\x01\x20\x04\x00'),
          ('CHIP 3,S5', b'\x10\x03\x00\x01\x05'), ('STOP', b'\x0a'), ('STOP CHIP:STOP MUSIC', b'\x12\x00\x21'), (' CHIP  13 , 1 ', b'\x10\x0d\x01')]
    for s, want in TC:
        c, b, fl = parse(s)
        check(f'parse "{s}"', b == want and not (fl & 4), f'{b.hex()} flags {fl}')
    for bad in ('CHIP', 'CHIP 256', 'CHIP 3,2', 'CHIP 3,1,1'):
        c, b, fl = parse(bad); check(f'parse "{bad}" ignored', b == b'' and fl & 4, f'{b.hex()} {fl}')
    # 1.4 sprites: SPRITE n,x,y,frame[,sheet] = SPRDEF+SPRPOS; FRAME/HIDE/SHOW short ops; MOVE/FLIP/PRIORITY/ANIM
    def spr(n, x, y, frame, sheet=0):
        xb, yb = x & 0xFFFF, y & 0xFFFF
        return bytes([0x40, 0x10, n, sheet, frame, 0x40, 0x11, n, xb >> 8, xb & 0xFF, yb >> 8, yb & 0xFF])
    def p40(sub, *a): return bytes((0x40, sub, *a))
    TS = [('SPRITE 0,40,80,0', spr(0, 40, 80, 0)), ('sprite 0,40,80,0', spr(0, 40, 80, 0)),
          ('SPRITE 1,200,80,1', spr(1, 200, 80, 1)), ('SPRITE 0,10,20,2,1', spr(0, 10, 20, 2, 1)),
          ('SPRITE 0,-4,10,0', spr(0, -4, 10, 0)), (' SPRITE  0 , 40 , 80 , 0 ', spr(0, 40, 80, 0)),
          ('FRAME 3,2', bytes([0x44, 3, 2])), ('HIDE 0', bytes([0x48, 0, 0])), ('SHOW 0', bytes([0x48, 0, 1])),
          ('SHOW 255', bytes([0x48, 255, 1])), ('HIDE 7', bytes([0x48, 7, 0])),
          ('MOVE 1,40,80,120', p40(0x13, 1, 0, 40, 0, 80, 120)), ('MOVE 0,100,50,0', p40(0x13, 0, 0, 100, 0, 50, 0)),
          ('MOVE 0,-8,10,30', p40(0x13, 0, 0xff, 0xf8, 0, 10, 30)),
          ('FLIP 0,1', p40(0x15, 0, 1)), ('FLIP 0,3', p40(0x15, 0, 3)),
          ('PRIORITY 0,10', p40(0x19, 0, 10)),
          ('ANIM 0,0,3,8', p40(0x1A, 0, 0, 3, 8, 1)), ('ANIM 0,0,3,8,0', p40(0x1A, 0, 0, 3, 8, 0)),
          ('ANIM 0,0,3,8,2', p40(0x1A, 0, 0, 3, 8, 2)),
          ('SPRITE 0,40,80,0:HIDE 0', spr(0, 40, 80, 0) + bytes([0x48, 0, 0])),
          ('SPRITE 0,40,80,0:S5', spr(0, 40, 80, 0) + bytes([0x01, 5])),
          ('MODE 2:SPRITE 0,4,8,0', bytes([0x40, 1, 2]) + spr(0, 4, 8, 0))]
    for s, want in TS:
        c, b, fl = parse(s)
        check(f'parse "{s}"', b == want and not (fl & 4), f'{b.hex()} flags {fl}')
    for bad in ('SPRITE', 'SPRITE 0', 'SPRITE 0,1', 'SPRITE 0,1,2', 'SPRITE 0,1,2,256',
                'SPRITE 0,1,2,3,256', 'SPRITE 0,1,2,3,4,5', 'HIDE', 'SHOW 256', 'HIDE 256',
                'MOVE 0,1,2', 'MOVE 0,1,2,256', 'MOVE', 'FRAME 0', 'FLIP 0', 'PRIORITY 0', 'ANIM 0,1,2', 'ANIM 0,0,3'):
        c, b, fl = parse(bad); check(f'parse "{bad}" ignored', b == b'' and fl & 4, f'{b.hex()} {fl}')
    c, b, fl = parse('SPRITE 0,1,2:S5'); check('parse "SPRITE 0,1,2:S5" keeps S5', b == b'\x01\x05' and fl & 4, b.hex())
    # 1.4 tile map (layer 1): MAP [n] = 40 30 01 n, TILE x,y,t = 40 31 01 x y t, SCROLL x,y = 40 33 01 x y,
    # SCROLL x,y,t = 40 39 01 x y t (glide), SCROLLV dx,dy = 40 34 01 dx dy (signed bytes), CAMERA n[,dz] = 40 38 n dz
    def w(v): v &= 0xFFFF; return (v >> 8, v & 0xFF)
    TM = [('MAP 0', p40(0x30, 1, 0)), ('MAP', p40(0x30, 1, 0)), ('map 255', p40(0x30, 1, 255)),
          ('TILE 30,4,2', p40(0x31, 1, 30, 4, 2)), ('TILE 0,0,255', p40(0x31, 1, 0, 0, 255)),
          ('SCROLL 320,0', p40(0x33, 1, *w(320), *w(0))), ('SCROLL -8,-16', p40(0x33, 1, *w(-8), *w(-16))),
          ('SCROLL 0,0,0', p40(0x33, 1, 0, 0, 0, 0)), ('SCROLL 100,20,60', p40(0x39, 1, *w(100), *w(20), 60)),
          ('scroll 1000 , 200 , 255', p40(0x39, 1, *w(1000), *w(200), 255)),
          ('SCROLLV 16,0', p40(0x34, 1, 16, 0)), ('SCROLLV -128,127', p40(0x34, 1, 0x80, 127)),
          ('SCROLLV 0,0', p40(0x34, 1, 0, 0)),
          ('CAMERA 0', p40(0x38, 0, 16)), ('CAMERA 5,40', p40(0x38, 5, 40)), ('CAMERA 255', p40(0x38, 255, 16)),
          ('BANK 2:MAP 0:SCROLL 8,0', bytes([0x40, 0x78, 2]) + p40(0x30, 1, 0) + p40(0x33, 1, 0, 8, 0, 0)),
          ('MAP:S5', p40(0x30, 1, 0) + bytes([0x01, 5])), ('M5', b'\x18\x05\x00'), ('S5', b'\x01\x05')]
    for s, want in TM:
        c, b, fl = parse(s)
        check(f'parse "{s}"', b == want and not (fl & 4), f'{b.hex()} flags {fl}')
    for bad in ('MAP 256', 'MAP -1', 'TILE 1,2', 'TILE 256,0,0', 'SCROLL', 'SCROLL 5',
                'SCROLL 1,2,256', 'SCROLL 1,2,3,4', 'SCROLL 40000,0', 'SCROLLV 1', 'SCROLLV 128,0', 'SCROLLV 0,-129',
                'CAMERA', 'CAMERA 256'):
        c, b, fl = parse(bad); check(f'parse "{bad}" ignored', b == b'' and fl & 4, f'{b.hex()} {fl}')
    for extra in ('MAP 0,1', 'TILE 1,2,3,4', 'CAMERA 1,2,3'):   # like the other table words: extra argument flagged
        c, b, fl = parse(extra); check(f'parse "{extra}" flags the extra argument', fl & 4, f'{b.hex()} {fl}')
    # collision questions (frame 13 SPRASK): WHERE n = kind 0, HIT a,b = 1, HIT a = 2, HITTILE n,t = 3, TILEAT n = 4
    def ask(kind, n, prm=0):
        d = bytes([4, 0x13, kind, n, prm >> 8, prm & 0xFF]); return b'\x7e' + d + bytes([(-sum(d)) & 0xFF])
    TQ = [('WHERE 0', ask(0, 0)), ('where 5', ask(0, 5)), ('WHERE 255', ask(0, 255)),
          ('HIT 0,1', ask(1, 0, 1)), ('hit 3 , 200', ask(1, 3, 200)), ('HIT 0', ask(2, 0)), ('HIT 7', ask(2, 7)),
          ('HITTILE 0,1', ask(3, 0, 1)), ('HITTILE 2,65535', ask(3, 2, 65535)), ('HITTILE 0,300', ask(3, 0, 300)),
          ('TILEAT 4', ask(4, 4)), (' TILEAT  0 ', ask(4, 0)),
          ('MOVE 0,100,50,0:HIT 0,1', p40(0x13, 0, 0, 100, 0, 50, 0) + ask(1, 0, 1)),
          ('HIDE 0:HIT 0', bytes([0x48, 0, 0]) + ask(2, 0)), ('HIT 0:S5', ask(2, 0) + b'\x01\x05'),
          ('SPRITE 0,40,80,0:WHERE 0', spr(0, 40, 80, 0) + ask(0, 0)), ('HIDE 3', bytes([0x48, 3, 0])),
          ('TILE 30,4,2', p40(0x31, 1, 30, 4, 2))]
    for s, want in TQ:
        c, b, fl = parse(s)
        check(f'parse "{s}"', b == want and not (fl & 4), f'{b.hex()} flags {fl}')
    for bad in ('WHERE', 'WHERE 256', 'WHERE -1', 'HIT', 'HIT 256', 'HIT 0,256', 'HIT 0,-1', 'HIT 0,1,2',
                'HITTILE 0', 'HITTILE', 'HITTILE 0,65536', 'HITTILE 0,-1', 'HITTILE 0,1,2', 'TILEAT', 'TILEAT 0,1',
                'WHERE 0,1', 'HIT X'):
        c, b, fl = parse(bad); check(f'parse "{bad}" ignored', b == b'' and fl & 4, f'{b.hex()} {fl}')
    c, b, fl = parse('HIT 0,1,2:S5'); check('parse "HIT 0,1,2:S5" keeps S5', b == b'\x01\x05' and fl & 4, b.hex())
    # paths and screen effects (CAPS2 0400): PATH n,x1,y1,...,speed[,mode] = 41 len 83 n pts + 40 14 n n speed mode,
    # STOP PATH n = 40 20 n, FADE kind,t = 40 05 kind t, FADE IN/OUT [t] (30), TINT r,g,b,a = 40 0B r g b a, TINT OFF
    def path(n, pts, speed, mode=0):
        d = b''.join(bytes(w(v)) for v in pts)
        return bytes([0x41, 2 + len(d), 0x83, n]) + d + p40(0x14, n, n, speed, mode)
    TF = [('PATH 0,40,80,200,80,16', path(0, [40, 80, 200, 80], 16)),
          ('PATH 0,40,80,200,80,200,150,32,1', path(0, [40, 80, 200, 80, 200, 150], 32, 1)),
          ('path 3,-8,10,16', path(3, [-8, 10], 16)), ('PATH 1,0,0,10,10,255,2', path(1, [0, 0, 10, 10], 255, 2)),
          ('STOP PATH 0', p40(0x20, 0)), ('STOPPATH 7', p40(0x20, 7)),
          ('FADE 1,60', p40(0x05, 1, 60)), ('FADE 0,0', p40(0x05, 0, 0)), ('FADE 3,255', p40(0x05, 3, 255)),
          ('FADE OUT', p40(0x05, 1, 30)), ('FADE IN 90', p40(0x05, 0, 90)), ('fadein', p40(0x05, 0, 30)),
          ('TINT 255,0,0,128', p40(0x0B, 255, 0, 0, 128)), ('TINT OFF', p40(0x0B, 0, 0, 0, 0)),
          ('FADE OUT 30:STOP', p40(0x05, 1, 30) + b'\x0a'), ('PATH 0,1,2,16:S5', path(0, [1, 2], 16) + b'\x01\x05'),
          ('STOP', b'\x0a'), ('STOP MUSIC', b'\x21'), ('PAUSE', b'\x0b'),
          ('PATH0,' + '1,' * 32 + '16', path(0, [1] * 32, 16))]   # 16 points: the most a BASIC line holds
    for s_, want in TF:
        c, b, fl = parse(s_)
        check(f'parse "{s_}"', b == want and not (fl & 4), f'{b.hex()} flags {fl}')
    for bad in ('PATH', 'PATH 0', 'PATH 0,16', 'PATH 0,1,2', 'PATH 0,1,2,0', 'PATH 0,1,2,256', 'PATH 0,1,2,16,3',
                'PATH 256,1,2,16', 'PATH0,' + '1,' * 34 + '16', 'PATH0,' + '1,' * 35 + '1',
                'STOP PATH', 'STOP PATH 256', 'FADE 1', 'FADE 1,256', 'FADE IN 256', 'TINT 1,2,3', 'TINT 256,0,0,0', 'TINT OFF 1'):
        c, b, fl = parse(bad); check(f'parse "{bad}" ignored', b == b'' and fl & 4, f'{b.hex()} {fl}')
    # short words and sound (CAPS2 0800): every short word means exactly its long form; VOL bus,v (0-15, bus 6 =
    # sfx) = 08 bus v*17, BUSPAN bus,p = frame 14, VOICEVOL v,vol = 04 v vol, WAIT SFX [s] = frame 15 [s]
    AL = [('SP 0,10,20,0', 'SPRITE 0,10,20,0'), ('FR 0,2', 'FRAME 0,2'), ('MV 0,90,20,30', 'MOVE 0,90,20,30'),
          ('HD 1', 'HIDE 1'), ('SH 1', 'SHOW 1'), ('FL 0,1', 'FLIP 0,1'), ('PR 0,5', 'PRIORITY 0,5'),
          ('AN 0,0,3,8,1', 'ANIM 0,0,3,8,1'), ('PH 0,1,2,3,4,16,1', 'PATH 0,1,2,3,4,16,1'), ('XP 0', 'STOP PATH 0'),
          ('WH 0', 'WHERE 0'), ('HT 0,1', 'HIT 0,1'), ('HT 0', 'HIT 0'), ('TH 0,5', 'HITTILE 0,5'), ('TA 0', 'TILEAT 0'),
          ('MP 0', 'MAP 0'), ('SC 320,0', 'SCROLL 320,0'), ('SC 320,0,30', 'SCROLL 320,0,30'), ('SV 16,0', 'SCROLLV 16,0'),
          ('TL 1,1,2', 'TILE 1,1,2'), ('CA 0,24', 'CAMERA 0,24'), ('MD 2', 'MODE 2'), ('BK 1', 'BANK 1'), ('IM 0', 'IMAGE 0'),
          ('VR', 'VRESET'), ('CO 63', 'COLOR 63'), ('IK 63', 'INK 63'), ("TX 1,1,'HI'", "TEXT 1,1,'HI'"),
          ("PT 'HI'", "PRINT 'HI'"), ('NM 0,125', 'NUM 0,125'), ('NA 0,-5', 'NUMADD 0,-5'), ('BR 0,128', 'BAR 0,128'),
          ('BG', 'BEGIN'), ('CM', 'COMMIT'), ('FI', 'FADE IN'), ('FO 10', 'FADE OUT 10'), ('TI 0,0,255,96', 'TINT 0,0,255,96'),
          ('TO', 'TINT OFF'), ('MU 4', 'MUSIC 4'), ('MU 4,1', 'MUSIC 4,1'), ('CH 3,1', 'CHIP 3,1'), ('PN 3,0', 'PAN 3,0'),
          ('BP 4,0', 'BUSPAN 4,0'), ('VC 3,200', 'VOICEVOL 3,200'), ('WS', 'WAIT SFX'), ('WS 3', 'WAIT SFX 3'),
          ('XS', 'STOP SFX'), ('XM', 'STOP MUSIC'), ('XC', 'STOP CHIP'), ('XG', 'STOP SONG'),
          ('sp0,10,20,0:fr0,1:xs', 'SPRITE 0,10,20,0:FRAME 0,1:STOP SFX'), ('S5:XS', 'SFX 5:STOP SFX'),
          ("SA 'HI',1,2", "SAVE 'HI',1,2"), ("LD 'HI',3", "LOAD 'HI',3"), ("SY 'Hello'", "SAY 'Hello'"),
          ("SZ 1,200", "SCALE 1,200"), ("RT 1,90", "ROTATE 1,90"), ("JY 1,2", "JOY 1,2"), ("GB", "GRAB"),
          ("GM 'X'", "GAME 'X'"), ("GM", "GAME"), ("HS 'AB',5", "HISCORE 'AB',5"), ("HS 3", "HISCORE 3"),
          ("DT", "DATE"), ("TM", "TIME"), ("CK", "CLOCK"),
          ("SN", "SOUNDS"), ("SN 1", "SOUNDS 1"), ("S 'BOOM'", "SFX 'BOOM'"), ("WS 'BOOM'", "WAIT SFX 'BOOM'"),
          ("KY", "KEY"), ("MS", "MOUSE"), ("MS 0", "MOUSE 0"), ("MS 1", "MOUSE 1"),
          ("RM", "REMOTE"),
          ("GT 'SHIP',1,2,10,20", "GET 'SHIP',1,2,10,20"),
          ("PU 'SHIP',5,6,PSET", "PUT 'SHIP',5,6,PSET"),
          ("DW 'U10'", "DRAW 'U10'"),
          ("PI 4,5,6,7", "PAINT 4,5,6,7"),
          ("KP 'SHIP'", "KILPIC 'SHIP'"),
          ("PS 1,2,63", "PSET 1,2,63"),
          ("RS 3,4", "PRESET 3,4"),
          ("SF", "SOUNDFONT"), ("SF 2", "SOUNDFONT 2"), ("SF 'FLUIDR3'", "SOUNDFONT 'FLUIDR3'")]
    for short, long_ in AL:
        c1, b1, f1 = parse(short); c2, b2, f2 = parse(long_)
        check(f'short "{short}" = "{long_}"', b1 == b2 and b1 and c1 == c2 and f1 == f2 == 0, f'{b1.hex()} / {b2.hex()} {f1} {f2}')
    import re as _re
    longs = set(_re.findall(r'\{ "([A-Z]+)", K_', open(os.path.join(ROOT, 'src', 'avbmode.c')).read())) | \
            set(_re.findall(r'\{"([A-Z]+)",', open(os.path.join(ROOT, 'src', 'basic_video.inc')).read())) | {'SAVE', 'LOAD', 'SAY', 'SCALE', 'ROTATE', 'JOY', 'GRAB', 'GAME', 'HISCORE', 'DATE', 'TIME', 'CLOCK', 'SOUNDS', 'KEY', 'MOUSE', 'REMOTE', 'GET', 'PUT', 'PAINT', 'DRAW', 'PSET', 'PRESET', 'KILPIC', 'IMAGES', 'SOUNDFONT', 'SOUNDFONTS', 'MIDI'}
    shorts = _re.findall(r'\{ "([A-Z]+)", "[A-Z]+" \}', open(os.path.join(ROOT, 'src', 'avbmode.c')).read())
    check('short words: one or two letters, none is a long word, none twice, none is X M S V L or BT',
          shorts and all(len(x) <= 2 for x in shorts) and not (set(shorts) & longs) and len(set(shorts)) == len(shorts)
          and not set(shorts) & {'X', 'M', 'S', 'V', 'L', 'BT'}, f'{len(shorts)} short words')
    # quoted text and arguments are never expanded
    c, b, fl = parse("TEXT 1,1,'SP X'"); check("quoted 'SP X' stays text", b == bytes([0x41, 7, 0x81, 1, 1]) + b'SP X', b.hex())
    c, b, fl = parse('ROUTE 2,BT'); check('ROUTE 2,BT unchanged', b == b'\x3b\x02\x05' and not fl, b.hex())
    def fr(cmd, *d):
        x = bytes([len(d), cmd, *d]); return b'\x7e' + x + bytes([(-sum(x)) & 0xFF])
    SN = [('VOL 15', b'\x08\x00\xff'), ('V 0', b'\x08\x00\x00'), ('VOL 1,15', b'\x08\x01\xff'), ('VOL 4,8', b'\x08\x04\x88'),
          ('VOL 6,0', b'\x08\x06\x00'), ('V 2,1', b'\x08\x02\x11'), ('VOL 0,10', b'\x08\x00\xaa'),
          ('BUSPAN 1,0', fr(0x14, 1, 0)), ('BUSPAN 6,255', fr(0x14, 6, 255)), ('BUSPAN 0,128', fr(0x14, 0, 128)),
          ('VOICEVOL 15,0', b'\x04\x0f\x00'), ('WAIT SFX', fr(0x15)), ('WAITSFX 255', fr(0x15, 255)),
          ('S1:WAIT SFX 1:S2', b'\x01\x01' + fr(0x15, 1) + b'\x01\x02'), ('WAIT SFX,S1', fr(0x15) + b'\x01\x01'),
          ('PAN 3,128', b'\x0d\x03\x80')]
    for s_, want in SN:
        c, b, fl = parse(s_); check(f'parse "{s_}"', b == want and not (fl & 4), f'{b.hex()} flags {fl}')
    for bad in ('VOL 7,1', 'VOL 1,16', 'VOL 16', 'VOL 1,2,3', 'BUSPAN 7,0', 'BUSPAN 1', 'BUSPAN 1,256', 'VOICEVOL 16,1',
                'VOICEVOL 1', 'WAIT SFX 256', 'WAIT SFX 1,2', 'X', 'XX', 'SPX 1', 'WAIT'):
        c, b, fl = parse(bad); check(f'parse "{bad}" ignored', b == b'' and fl & 4, f'{b.hex()} {fl}')
    # 1.4 SAVE 'NAME',n,... (frame 16 off nlen name words), LOAD 'NAME'[,i] (frame 18 i nlen name), SAY 'text' (frame 19)
    SV = [("SAVE 'HISCORE',1200", fr(0x16, 0, 7, *b'HISCORE', 0x04, 0xB0)),
          ("save 'hi',-1,0,65535,-32768,32767", fr(0x16, 0, 2, *b'HI', 0xFF, 0xFF, 0, 0, 0xFF, 0xFF, 0x80, 0, 0x7F, 0xFF)),
          ("SAVE 'X'", fr(0x16, 0, 1, *b'X')), ("SAVE 'A1B2C3D4',5", fr(0x16, 0, 8, *b'A1B2C3D4', 0, 5)),
          ("LOAD 'HI'", fr(0x18, 0, 2, *b'HI')), ("LOAD 'hi',119", fr(0x18, 119, 2, *b'HI')),
          ("SAY 'Hello, world: 2'", fr(0x19, *b'Hello, world: 2')), ("SAY 'no end quote: S1", fr(0x19, *b'no end quote: S1')),
          ("S1:SAY 'A':S2", b'\x01\x01' + fr(0x19, *b'A') + b'\x01\x02'), ("SAVE 'S',1:S5", fr(0x16, 0, 1, *b'S', 0, 1) + b'\x01\x05'),
          ("LOAD 'X',2,S1", fr(0x18, 2, 1, *b'X') + b'\x01\x01'), ("SAY 'X Y';WS", fr(0x19, *b'X Y') + fr(0x15))]
    for s_, want in SV:
        c, b, fl = parse(s_); check(f'parse "{s_}"', b == want and not (fl & 4), f'{b.hex()} flags {fl}')
    c, b, fl = parse("SAVE 'MANY'," + ','.join(['1'] * 30)); check('SAVE with 30 numbers', len(b) == 4 + 2 + 4 + 60 and not fl & 4, f'{len(b)}')
    for bad in ("SAVE", "SAVE HI,1", "SAVE 'HI'1", "SAVE '',1", "SAVE 'TOOLONGNM',1", "SAVE 'A.B',1", "SAVE '../X'", "SAVE 'A B'",
                "SAVE 'HI',65536", "SAVE 'HI',-32769", "SAVE 'HI',1X", "LOAD", "LOAD HI", "LOAD 'HI',120", "LOAD 'HI',-1",
                "LOAD 'HI',1,2", "SAY", "SAY HELLO", "SAY ''", "SAY '   '", "SAY 'A'B"):
        c, b, fl = parse(bad); check(f'parse "{bad[:40]}" ignored', b == b'' and fl & 4, f'{b.hex()} {fl}')
    # file cabinet (CAPS3 0004): DIR / KILL / LOADS / SAVE 'NAME','text' / SAVE @off
    FC = [("DIR", fr(0x29, 0)), ("DIR 0", fr(0x29, 0, 0)), ("DIR 1", fr(0x29, 0, 1)),
          ("DIR 64", fr(0x29, 0, 64)), ("DR 3", fr(0x29, 0, 3)),
          ("KILL 'NOTE'", fr(0x29, 2, 4, *b'NOTE')), ("KL 'X'", fr(0x29, 2, 1, *b'X')),
          ("LOADS 'NOTE'", fr(0x29, 1, 4, *b'NOTE', 0, 0)),
          ("LOADS 'NOTE',14", fr(0x29, 1, 4, *b'NOTE', 0, 14)),
          ("LS 'AB',4000", fr(0x29, 1, 2, *b'AB', 0x0F, 0xA0)),
          ("SAVE 'NOTE','HELLO PI'", fr(0x16, 0, 4, *b'NOTE', *b'HELLO PI')),
          ("SA 'N','Hi'", fr(0x16, 0, 1, *b'N', *b'Hi')),
          ("SAVE 'NOTE',@14,'MORE'", fr(0x29, 3, 0, 14, 4, *b'NOTE', *b'MORE')),
          ("SAVE 'N',@256,1", fr(0x29, 3, 1, 0, 1, *b'N', 0, 1)),
          ("LOAD 'HI'", fr(0x18, 0, 2, *b'HI')),          # LOAD still unchanged
          ("SAVE 'X',5", fr(0x16, 0, 1, *b'X', 0, 5))]
    for s_, want in FC:
        c, b, fl = parse(s_); check(f'parse "{s_}"', b == want and not (fl & 4), f'{b.hex()} flags {fl}')
    for bad in ("DIR 65", "DIR -1", "DIR 1,2", "KILL", "KILL NOTE", "KILL 'NOTE',1", "KILL ''",
                "LOADS", "LOADS NOTE", "LOADS 'N',4097", "LOADS 'N',-1", "LOADS 'N',1,2",
                "SAVE 'N',''", "SAVE 'N',@", "SAVE 'N',@4100,'A'", "SAVE 'N',@14"):
        c, b, fl = parse(bad); check(f'parse "{bad}" ignored', b == b'' and fl & 4, f'{b.hex()} {fl}')
    # 1.4 JOY n[,part] (CAPS2 8000): frame 1A n part, answered after the line like WHERE (AVBRX reads it)
    for s_, want in (('JOY 0', fr(0x1A, 0, 0)), ('joy 3,1', fr(0x1A, 3, 1)), ('JOY 1,2', fr(0x1A, 1, 2)), ('S1:JOY 2', b'\x01\x01' + fr(0x1A, 2, 0)),
                     ('JOY 0,3', fr(0x1A, 0, 3)), ('JOY 1,3,12', fr(0x1A, 1, 3, 12)), ('joy 0,3,127', fr(0x1A, 0, 3, 127))):
        c, b, fl = parse(s_); check(f'parse "{s_}"', b == want and not (fl & 4), f'{b.hex()} flags {fl}')
    for bad in ('JOY', 'JOY 4', 'JOY -1', 'JOY 0,4', 'JOY 0,1,2', 'JOY 0,3,0', 'JOY 0,3,128', 'JOY 0,3,1,2', 'JOY X'):
        c, b, fl = parse(bad); check(f'parse "{bad}" ignored', b == b'' and fl & 4, f'{b.hex()} {fl}')
    # REV-8 GAME 'NAME' / GAME (frame 1C), HISCORE 'NAME',score (1D 01 s3 s2 s1 s0 name), HISCORE i (1D 00 i), HISCORE CLEAR (1D 02)
    for s_, want in (("GAME 'CoCoWar'", fr(0x1C, *b'COCOWAR')), ("GAME", fr(0x1C)), ("GAME ''", fr(0x1C)), ("S1:GAME:S2", b'\x01\x01' + fr(0x1C) + b'\x01\x02'),
                     ("GAME 'A1B2C3D4'", fr(0x1C, *b'A1B2C3D4')),
                     ("HISCORE 'Test H',1234", fr(0x1D, 1, 0, 0, 4, 0xD2, *b'Test H')), ("HISCORE 'GH',99999999", fr(0x1D, 1, 5, 0xF5, 0xE0, 0xFF, *b'GH')),
                     ("HISCORE 'A',0", fr(0x1D, 1, 0, 0, 0, 0, *b'A')), ("hiscore 'a:b;c,d',7:S1", fr(0x1D, 1, 0, 0, 0, 7, *b'a:b;c,d') + b'\x01\x01'),
                     ("HISCORE 1", fr(0x1D, 0, 1)), ("HISCORE 10", fr(0x1D, 0, 10)), ("HISCORE CLEAR", fr(0x1D, 2)), ("hs clear:S1", fr(0x1D, 2) + b'\x01\x01'), ("HSCLEAR", fr(0x1D, 2)),
                     ("HS ' 44 ', 44 ", fr(0x1D, 1, 0, 0, 0, 44, *b' 44 ')), ("HISCORE '" + 'N' * 40 + "',1", fr(0x1D, 1, 0, 0, 0, 1, *(b'N' * 40)))):
        c, b, fl = parse(s_); check(f'parse "{s_[:40]}"', b == want and not (fl & 4), f'{b.hex()} flags {fl}')
    for bad in ("GAME X", "GAME 'A.B'", "GAME 'TOOLONGNM'", "GAME '../X'", "GAME 'A B'", "GAME 'X", "GAME 5", "GAME 'X'Y",
                "HISCORE", "HISCORE 0", "HISCORE 11", "HISCORE 1,2", "HISCORE 'X'", "HISCORE 'X',", "HISCORE 'X',-1", "HISCORE '',5",
                "HISCORE '   ',5", "HISCORE 'X',100000000", "HISCORE 'X',1234567890", "HISCORE '" + 'N' * 41 + "',1", "HISCORE 'X',1,2",
                "HISCORE X,1", "HISCORE CLEARX", "HISCOREX", "HS CLEARX"):
        c, b, fl = parse(bad); check(f'parse "{bad[:40]}" ignored', b == b'' and fl & 4, f'{b.hex()} {fl}')
    # DATE / TIME / CLOCK (frame 1F kind 01 / 02 / 00). TI is TINT, so TIME's short form is TM.
    for s_, want in (("DATE", fr(0x1F, 1)), ("TIME", fr(0x1F, 2)), ("CLOCK", fr(0x1F, 0)),
                     ("date", fr(0x1F, 1)), ("time", fr(0x1F, 2)), ("clock", fr(0x1F, 0)),
                     ("DT", fr(0x1F, 1)), ("TM", fr(0x1F, 2)), ("CK", fr(0x1F, 0)),
                     ("S1:CLOCK:S2", b'\x01\x01' + fr(0x1F, 0) + b'\x01\x02'),
                     ("DATE:TIME", fr(0x1F, 1) + fr(0x1F, 2))):
        c, b, fl = parse(s_); check(f'parse "{s_}"', b == want and not (fl & 4), f'{b.hex()} flags {fl}')
    c, b, fl = parse("TINT 0,0,255,96"); check('TINT is unchanged (TI is not TIME)', b and not (fl & 4) and b != fr(0x1F, 2), f'{b.hex()} {fl}')
    for bad in ("DATE 1", "TIME 0", "CLOCK 1", "DATE 'X'", "TIME,1", "CLOCKX", "DATEX", "TIMEX", "CK 1"):
        c, b, fl = parse(bad); check(f'parse "{bad}" ignored', b == b'' and fl & 4, f'{b.hex()} {fl}')
    # PAIR (CAPS3 0008, frame 2A): no two-letter short (PR is PRIORITY, BP is BUSPAN)
    for s_, want in (("PAIR", fr(0x2A, 0)), ("pair", fr(0x2A, 0)),
                     ("PAIR 0", fr(0x2A, 1, 0)), ("PAIR 1", fr(0x2A, 1, 1)), ("PAIR 64", fr(0x2A, 1, 64)),
                     ("PAIR FORGET 1", fr(0x2A, 2, 1)), ("PAIR FORGET 64", fr(0x2A, 2, 64)),
                     ("S1:PAIR:S2", b'\x01\x01' + fr(0x2A, 0) + b'\x01\x02')):
        c, b, fl = parse(s_); check(f'parse "{s_}"', b == want and not (fl & 4), f'{b.hex()} flags {fl}')
    c, b, fl = parse("PR"); check('PR is still PRIORITY, not PAIR', b != fr(0x2A, 0), f'{b.hex()}')
    for bad in ("PAIR 65", "PAIR -1", "PAIR 1,2", "PAIR FORGET", "PAIR FORGET 0", "PAIR FORGET 65",
                "PAIR FORGET 1,2", "PAIRX", "PAIRFORGET", "PAIR FORGETX",
                "PAIR PIN", "PAIR PIN 1000000", "PAIR PIN -1", "PAIR YES 1", "PAIR NO 1"):
        c, b, fl = parse(bad); check(f'parse "{bad}" ignored', b == b'' and fl & 4, f'{b.hex()} {fl}')
    for s_, want in (("PAIR YES", fr(0x2A, 3)), ("PAIR NO", fr(0x2A, 4)),
                     ("PAIR PIN 0", fr(0x2A, 5, 0, 0, 0, 0)),
                     ("PAIR PIN 0000", fr(0x2A, 5, 0, 0, 0, 0)),
                     ("PAIR PIN 1234", fr(0x2A, 5, 0, 0, 4, 0xD2)),
                     ("PAIR PIN 123456", fr(0x2A, 5, 0, 1, 0xE2, 0x40)),
                     ("PAIR KEYBOARD", fr(0x2A, 0, 1)), ("PAIR KB", fr(0x2A, 0, 1)),
                     ("PAIR MOUSE", fr(0x2A, 0, 2)), ("PAIR MS", fr(0x2A, 0, 2)),
                     ("PAIR PAD", fr(0x2A, 0, 4)), ("PAIR PD", fr(0x2A, 0, 4)),
                     ("PAIR KEYS", fr(0x2A, 0, 3)), ("PAIR KM", fr(0x2A, 0, 3))):
        c, b, fl = parse(s_); check(f'parse "{s_}"', b == want and not (fl & 4), f'{b.hex()} flags {fl}')
    for bad in ("PAIR KEY", "PAIR KEYBOARD 1", "PAIR MOUSE 1", "PAIR PAD 1",
                "PAIR KEYS 1", "PAIR KB 1", "PAIR PDX"):
        c, b, fl = parse(bad); check(f'parse "{bad}" ignored', b == b'' and fl & 4, f'{b.hex()} {fl}')

    # KEY / MOUSE (CAPS3 0020, frame 2E): KY / MS. 1 Dec 2026 layout: bare = 0-255 (kind 01), MOUSE 0 = 0-63 (02),
    # MOUSE 1 = recenter + read 0-255 (03), MOUSE 2 = raw deltas (04). KEY is kind 00.
    for s_, want in (("KEY", fr(0x2E, 0)), ("key", fr(0x2E, 0)), ("KY", fr(0x2E, 0)),
                     ("MOUSE", fr(0x2E, 1)), ("MS", fr(0x2E, 1)), ("mouse", fr(0x2E, 1)),
                     ("MOUSE 0", fr(0x2E, 2)), ("MS 0", fr(0x2E, 2)),
                     ("MOUSE 1", fr(0x2E, 3)), ("MS 1", fr(0x2E, 3)),
                     ("MOUSE 2", fr(0x2E, 4)), ("MS 2", fr(0x2E, 4)),
                     ("S1:KEY:S2", b'\x01\x01' + fr(0x2E, 0) + b'\x01\x02'),
                     ("S1:MOUSE 2:S2", b'\x01\x01' + fr(0x2E, 4) + b'\x01\x02')):
        c, b, fl = parse(s_); check(f'parse "{s_}"', b == want and not (fl & 4), f'{b.hex()} flags {fl}')
    c, b, fl = parse("IK 63"); check('IK is still INK, not KEY', b != fr(0x2E, 0), b.hex())
    for bad in ("KEY 1", "KEY 0", "MOUSE 3", "MOUSE 63", "MOUSE 255", "MOUSE 10", "MOUSE -1", "MOUSE 1,2", "KEYX", "MOUSEX"):
        c, b, fl = parse(bad); check(f'parse "{bad}" ignored', b == b'' and fl & 4, f'{b.hex()} {fl}')

    # REMOTE (CAPS3 0040, frame 2F): short RM; no arguments. ROOM is unchanged.
    for s_, want in (("REMOTE", fr(0x2F)), ("remote", fr(0x2F)), ("RM", fr(0x2F)),
                     ("S1:REMOTE:S2", bytes([1, 1]) + fr(0x2F) + bytes([1, 2]))):
        c, b, fl = parse(s_); check(f'parse "{s_}"', b == want and not (fl & 4), f'{b.hex()} flags {fl}')
    c, b, fl = parse("ROOM 5,255,90")
    check('ROOM is still ROOM, not REMOTE', b != fr(0x2F) and not (fl & 4), b.hex())
    for bad in ("REMOTE 1", "REMOTE 0", "REMOTEX", "RM 1"):
        c, b, fl = parse(bad); check(f'parse "{bad}" ignored', b == b'' and fl & 4, f'{b.hex()} {fl}')

    # named sound-effect library (CAPS3 0010, frame 2B): SFX 'NAME', WAIT SFX 'NAME', SOUNDS / SOUNDS i (short SN)
    for s_, want in (("SFX 'BOOM'", fr(0x2B, 2, 4, *b'BOOM')), ("sfx 'beep'", fr(0x2B, 2, 4, *b'BEEP')),
                     ("S 'BOOM'", fr(0x2B, 2, 4, *b'BOOM')), ("S 'BOOM',128", fr(0x2B, 2, 4, *b'BOOM', 128)),
                     ("SFX 'BOOM',255,0", fr(0x2B, 2, 4, *b'BOOM', 255, 0)),
                     ("SFX 'BOOM',255,128,8", fr(0x2B, 2, 4, *b'BOOM', 255, 128, 8)),
                     ("S 'ZAP',10,20,BT", fr(0x2B, 2, 3, *b'ZAP', 10, 20, 5)),
                     ("WAIT SFX 'BOOM'", fr(0x2B, 3, 4, *b'BOOM')), ("WS 'JUMP'", fr(0x2B, 3, 4, *b'JUMP')),
                     ("WAITSFX 'A1B2C3D4'", fr(0x2B, 3, 8, *b'A1B2C3D4')),
                     ("SOUNDS", fr(0x2B, 0)), ("SOUNDS 0", fr(0x2B, 0, 0)), ("SOUNDS 1", fr(0x2B, 1, 1)),
                     ("SOUNDS 64", fr(0x2B, 1, 64)), ("SN", fr(0x2B, 0)), ("SN 3", fr(0x2B, 1, 3)),
                     ("S1:SFX 'BOOM':S2", b'\x01\x01' + fr(0x2B, 2, 4, *b'BOOM') + b'\x01\x02'),
                     ("S 5", b'\x01\x05'), ("SFX 5", b'\x01\x05'), ("WAIT SFX 3", fr(0x15, 3)),
                     ("S1:SOUNDS:S2", b'\x01\x01' + fr(0x2B, 0) + b'\x01\x02')):
        c, b, fl = parse(s_); check(f'parse "{s_}"', b == want and not (fl & 4), f'{b.hex()} flags {fl}')
    c, b, fl = parse("SA 'X',1"); check('SA is still SAVE, not a sound word', b == fr(0x16, 0, 1, *b'X', 0, 1) and not (fl & 4), b.hex())
    c, b, fl = parse("SY 'HI'"); check('SY is still SAY', b == fr(0x19, *b'HI') and not (fl & 4), b.hex())
    c, b, fl = parse("DIR"); check('DIR is unchanged (not SOUNDS)', b == fr(0x29, 0) and not (fl & 4), b.hex())
    for bad in ("SOUNDS 65", "SOUNDS -1", "SOUNDS 1,2", "SOUNDSX", "SFX ''", "SFX 'TOOLONGNM'", "SFX 'A.B'",
                "SFX 'A B'", "SFX 'BOOM',256", "SFX 'BOOM',1,2,3,4", "SFX 'BOOM',1,2,9", "WAIT SFX 'BOOM',1",
                "WAIT SFX ''", "S 'boom!'", "SFX '", "SFX"):
        c, b, fl = parse(bad); check(f'parse "{bad}" ignored', b == b'' and fl & 4, f'{b.hex()} {fl}')

    # a full 96-character line of short words fits the 256-byte output (AVBM_OUT_MAX)
    full = ':'.join(['SP 0,100,100,0'] * 7)[:96]
    c, b, fl = parse(full); check(f'96-char line of SP: {c} commands, {len(b)} bytes, nothing dropped', c == 6 and len(b) == 72, f'{len(full)} chars, flags {fl}')
    # 1.4 positions: MUSIC n,loop,pos / MUSIC n,pos (27 01 nH nL f mode pos24), SONG/LOOP/M/L n,pos (27 02 00 n f mode pos24),
    # SEEK bus,pos (26 bus mode pos24); pos = seconds, m:ss, h:mm:ss (.fraction) or percent (hundredths, max 10000)
    def p27(bus, n, f, mode, v): return bytes([0x27, bus, n >> 8, n & 0xFF, f, mode, v >> 16, (v >> 8) & 0xFF, v & 0xFF])
    def p26(bus, mode, v): return bytes([0x26, bus, mode, v >> 16, (v >> 8) & 0xFF, v & 0xFF])
    TP = [('MUSIC 4,0,2:30', p27(1, 4, 0, 0, 150000)), ('MUSIC 4,1,2:30', p27(1, 4, 1, 0, 150000)),
          ('MUSIC 4,2:30', p27(1, 4, 0, 0, 150000)), ('MUSIC 4,45', p27(1, 4, 0, 0, 45000)), ('MUSIC 4,1', b'\x20\x04\x01'),
          ('MUSIC 4,0,1', p27(1, 4, 0, 0, 1000)), ('MUSIC 4,1,50%', p27(1, 4, 1, 1, 5000)), ('MUSIC 4,12.5%', p27(1, 4, 0, 1, 1250)),
          ('MUSIC 4,1.5', p27(1, 4, 0, 0, 1500)), ('MUSIC 4,0,0', b'\x20\x04\x00'), ('MUSIC 300,1,1:00', p27(1, 300, 1, 0, 60000)),
          ('MUSIC 4,0,150%', p27(1, 4, 0, 1, 10000)), ('MUSIC 4,0,1:02:03', p27(1, 4, 0, 0, 3723000)),
          ('MUSIC 4,0,2:30.25', p27(1, 4, 0, 0, 150250)), ('MUSIC 4,0,0:05:VOL 3', p27(1, 4, 0, 0, 5000) + b'\x08\x00\x33'),
          ('MUSIC 4,0,99999', p27(1, 4, 0, 0, 0xFFFFFF)), ('MUSIC 4,0,0%', p27(1, 4, 0, 1, 0)), ('MUSIC 4,0,100%', p27(1, 4, 0, 1, 10000)),
          ('SONG 2,1:00', p27(2, 2, 0, 0, 60000)), ('SONG 2,30', p27(2, 2, 0, 0, 30000)), ('SONG 2,25%', p27(2, 2, 0, 1, 2500)),
          ('LOOP 96,0:45', p27(2, 96, 1, 0, 45000)), ('M 3,10', p27(2, 3, 0, 0, 10000)), ('L 3,10', p27(2, 3, 1, 0, 10000)),
          ('SONG 2', b'\x18\x02\x00'), ('LOOP 2', b'\x18\x02\x01'), ('SONG 2:S5', b'\x18\x02\x00\x01\x05'),
          ('SEEK 1,2:30', p26(1, 0, 150000)), ('SEEK 2,50%', p26(2, 1, 5000)), ('SEEK 1,0', p26(1, 0, 0)),
          ('seek 2,1:00:STOP', p26(2, 0, 60000) + b'\x0a'), ('SEEK 4,10', p26(4, 0, 10000)), ('SEEK 1, 33.33%', p26(1, 1, 3333)),
          ('SEEK 1,1:5', None), ('SEEK 1,1:60', None), ('SEEK 1', None), ('SEEK 6,10', None), ('SEEK 1,1:30%', None),
          ('SONG 2,1,2', None), ('SEEK 1,x', None), ('SONG 2,0', b'\x18\x02\x00'),
          ('MUSIC 4,1:30', p27(1, 4, 0, 0, 90000)), ('SEEK 1,1:2:3:4', None)]
    for s, want in TP:
        c, b, fl = parse(s)
        if want is None: check(f'parse "{s}" ignored', b == b'' and fl & 4, f'{b.hex()} {fl}')
        else: check(f'parse "{s}"', b == want and not (fl & 4), f'{b.hex()} flags {fl}')
    c, b, fl = parse('BASIC MODE'); check('parse "BASIC MODE" -> hello', fl & 1 and b == b'' and c == 1, f'{c} {fl}')
    c, b, fl = parse('MODEM'); check('parse "MODEM" -> flag, no bytes', b == b'' and (fl & 32) and not (fl & 4), f'{b} {fl}')
    c, b, fl = parse('modem'); check('parse "modem" case-insensitive', b == b'' and (fl & 32) and not (fl & 4), f'{b} {fl}')
    c1, b1, f1 = parse('MODE 2'); c2, b2, f2 = parse('MODEM')
    check('MODE 2 is still a video word, not MODEM', b1 and not (f1 & 4) and not (f1 & 32) and (f2 & 32) and b2 == b'', f'{b1.hex()} {f1} / {f2}')
    RATES = (300, 600, 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200)
    for n in RATES:
        c, b, fl = parse(f'MODEM {n}')
        check(f'parse "MODEM {n}" -> MODEM flag', b == b'' and (fl & 32) and not (fl & 4), f'{b} {fl}')
    c, b, fl = parse('MODEM115200')
    check('parse "MODEM115200" no space', b == b'' and (fl & 32) and not (fl & 4), f'{b} {fl}')
    for bad in ('MODEM 4801', 'MODEM 0', 'MODEM 7200', 'MODEM 99999'):
        c, b, fl = parse(bad)
        check(f'parse "{bad}" -> MODEM+BAD', b == b'' and (fl & 32) and (fl & 4), f'{b} {fl}')

    # Line Printer VII (CAPS3 0080)
    c, b, fl = parse('PRINTER')
    check('parse "PRINTER" enters capture', b == b'' and (fl & 64) and not (fl & 4), f'{b} {fl}')
    c, b, fl = parse('LP')
    check('parse "LP" alias enters capture', b == b'' and (fl & 64) and not (fl & 4), f'{b} {fl}')
    c, b, fl = parse("PRINTER 'LETTER'")
    check("parse PRINTER named", b == b'' and (fl & 64) and not (fl & 4), f'{b} {fl}')
    c, b, fl = parse("LP 'AB12'")
    check("parse LP named", b == b'' and (fl & 64) and not (fl & 4), f'{b} {fl}')
    c, b, fl = parse('PRINTER DEBUG ON')
    check('parse "PRINTER DEBUG ON"', b == b'' and (fl & 128) and not (fl & 64) and not (fl & 4), f'{b} {fl}')
    c, b, fl = parse('LP DEBUG OFF')
    check('parse "LP DEBUG OFF"', b == b'' and (fl & 256) and not (fl & 64) and not (fl & 4), f'{b} {fl}')
    c, b, fl = parse('PRINTER JOB')
    check('parse "PRINTER JOB" -> frame 30', (len(b) >= 3 and b[0] == 0x7E and b[2] == 0x30) and not (fl & 64) and not (fl & 4), f'{b.hex()} {fl}')
    c, b, fl = parse("PRINTER 'TOOLONGNAME'")
    check("parse PRINTER name too long is bad", fl & 4 and not (fl & 64), f'{fl}')
    c, b, fl = parse('L97')
    check('parse "L97" is still LOOP, not LP', b == b'\x18\x61\x01' and not (fl & 64), f'{b.hex()} {fl}')


    # GET/PUT pictures (CAPS3 0100, frame 31 + video bytes)
    def frm(cmd, data=b''):
        s = (len(data) + cmd + sum(data)) & 255
        return bytes([0x7E, len(data), cmd]) + data + bytes([(-s) & 255])
    def sw(v):
        v &= 0xFFFF
        return bytes([v >> 8, v & 255])
    c, b, fl = parse("GET 'SHIP',10,16,70,58")
    want = frm(0x31, bytes([2, 4]) + b'SHIP' + sw(10)+sw(16)+sw(70)+sw(58))
    check("parse GET 'SHIP',x1,y1,x2,y2", b == want and not fl, b.hex())
    c, b2, fl = parse("GET (10,16)-(70,58),'SHIP'")
    check('parse GET ECB parentheses', b2 == want and not fl, b2.hex())
    c, b, fl = parse("PUT 'SHIP',80,20,PSET")
    check("parse PUT 'SHIP',x,y,PSET is 41 87", b[:3] == bytes([0x41, 3+4+4, 0x87]) and b[3] == 0 and b[4] == 4 and b[5:9] == b'SHIP' and not fl, b.hex())
    c, b2, fl = parse("PUT (80,20),'SHIP',PSET")
    check('parse PUT ECB one corner', b2 == b and not fl, b2.hex())
    c, b, fl = parse("PUT 'SHIP',8,9,OR")
    check('parse PUT OR action 3', b[3] == 3 and not fl, b.hex())
    c, b, fl = parse("PAINT 40,32,52,63")
    check('parse PAINT x,y,c,border', b == bytes([0x40, 0x5A]) + sw(40)+sw(32)+bytes([52, 63, 1]) and not fl, b.hex())
    c, b, fl = parse("PAINT (40,32),52")
    check('parse PAINT (x,y),c no border', b[-1] == 0 and b[6] == 52 and not fl, b.hex())
    c, b, fl = parse("PAINT 4,5")
    check('parse PAINT x,y uses pen (flag 2)', b[-1] == 2 and not fl, b.hex())
    c, b, fl = parse("DRAW 'C63BM10,10U20'")
    check("parse DRAW string", b[:3] == bytes([0x41, 1+len('C63BM10,10U20'), 0x88]) and b[3:] == b'C63BM10,10U20' and not fl, b.hex())
    c, b, fl = parse("PSET 2,3,63")
    check('parse PSET x,y,c is COLOR+PLOT', b == bytes([0x40, 0x50, 63, 0x40, 0x58]) + sw(2)+sw(3) and not fl, b.hex())
    c, b, fl = parse("PSET (2,3)")
    check('parse PSET (x,y)', b == bytes([0x40, 0x58]) + sw(2)+sw(3) and not fl, b.hex())
    c, b, fl = parse("PRESET 2,3")
    check('parse PRESET x,y', b == bytes([0x40, 0x5B]) + sw(2)+sw(3) and not fl, b.hex())
    c, b, fl = parse("SPRITE 0,10,80,'SHIP'")
    check("parse SPRITE n,x,y,'SHIP' is 41 89 + 40 11", b[0] == 0x41 and b[2] == 0x89 and b[3] == 0 and b[4] == 4 and b[5:9] == b'SHIP' and b[9:11] == bytes([0x40, 0x11]) and not fl, b.hex())
    c, b, fl = parse('SPRITE 0,10,80,1')
    check('parse SPRITE n,x,y,frame still sheet form', b[:5] == bytes([0x40, 0x10, 0, 0, 1]) and not fl, b.hex())
    c, b, fl = parse('IMAGES')
    check('parse IMAGES -> frame 31 kind 0', b == frm(0x31, bytes([0])) and not fl, b.hex())
    c, b, fl = parse('IMAGES 1')
    check('parse IMAGES 1 -> frame 31 kind 1', b == frm(0x31, bytes([1, 1])) and not fl, b.hex())
    c, b, fl = parse("KILPIC 'SHIP'")
    check("parse KILPIC 'SHIP'", b == frm(0x31, bytes([3, 4]) + b'SHIP') and not fl, b.hex())
    for bad in ("GET 'SHIP'", "GET 1,2,3,4", "GET 'TOOLONGNM',1,2,3,4", "PUT 'SHIP'", "PUT 'SHIP',1",
                "KILPIC", "IMAGES 0", "IMAGES 33", "PAINT", "PSET 1", "SPRITE 0,1,2", "SPRITE 0,1,2,'TOOLONGNM'"):
        c, b, fl = parse(bad)
        check(f'parse "{bad}" ignored', (fl & 4) and b == b'', f'{b.hex()} {fl}')

    # song / live-MIDI bank (CAPS3 0200, frame 32) and raw MIDI (short 28)
    for s_, want in (('SOUNDFONT', frm(0x32, bytes([0]))), ('SOUNDFONTS', frm(0x32, bytes([0]))),
                     ('SOUNDFONTS 0', frm(0x32, bytes([0]))), ('SOUNDFONTS 3', frm(0x32, bytes([1, 3]))),
                     ('SOUNDFONT 0', frm(0x32, bytes([2, 0]))), ('soundfont 16', frm(0x32, bytes([2, 16]))),
                     ("SOUNDFONT 'GenUser'", frm(0x32, bytes([3, 7]) + b'GENUSER')),
                     ('SOUNDFONT DEFAULT 2', frm(0x32, bytes([4, 2]))), ('soundfont default 0', frm(0x32, bytes([4, 0]))),
                     ("SF 2:SONG 1", frm(0x32, bytes([2, 2])) + b'\x18\x01\x00'),
                     ('MIDI 144,60,100', b'\x28\x03\x90\x3c\x64'), ('MIDI 192,0', b'\x28\x02\xc0\x00'),
                     ('MIDI 153,36,110:MIDI 137,36,0', b'\x28\x03\x99\x24\x6e\x28\x03\x89\x24\x00'),
                     ('MIDI ' + ','.join(['0'] * 16), b'\x28\x10' + bytes(16))):
        c, b, fl = parse(s_)
        check(f'parse "{s_}"', b == want and not fl, f'{b.hex()} {fl}')
    for bad in ('SOUNDFONT 17', 'SOUNDFONTS 17', "SOUNDFONT 'TOOLONGNM'", "SOUNDFONT ''", "SOUNDFONT 'A-B'",
                "SOUNDFONTS 'X'", 'SOUNDFONT 1,2', 'SOUNDFONT DEFAULT', 'SOUNDFONT DEFAULT 17', 'SOUNDFONTS DEFAULT 1', 'MIDI', 'MIDI 256', 'MIDI X', 'MIDI 1.5', 'MIDI ' + ','.join(['0'] * 17)):
        c, b, fl = parse(bad)
        check(f'parse "{bad}" ignored', (fl & 4) and b == b'', f'{b.hex()} {fl}')
    c, b, fl = parse('basic mode'); check('parse "basic mode" -> hello', fl & 1, f'{fl}')
    c, b, fl = parse('RESET'); check('parse "RESET"', fl & 2 and b == b'', f'{fl}')
    for bad in ('S', 'S256', 'V16', 'SONG', 'HELLO', 'X5', 'S5000', '5', 'S-1'):
        c, b, fl = parse(bad); check(f'parse "{bad}" ignored', b == b'' and fl & 4, f'{b.hex()} {fl}')
    c, b, fl = parse('XYZ:S5'); check('parse "XYZ:S5" keeps S5', b == b'\x01\x05' and fl & 4, b.hex())
    c, b, fl = parse('S5:FOO:M9'); check('parse "S5:FOO:M9"', b == b'\x01\x05\x18\x09\x00', b.hex())
    # 1.3 outputs: a comma followed by a digit separates arguments, otherwise it separates commands
    T13 = [
        ('S 5,200', b'\x07\x05\xc8'), ('SFX 5,255,0', b'\x0e\x05\xff\x00\xfe'), ('SFX 5,255,0,0', b'\x0e\x05\xff\x00\x00'), ('S5,255,128,2', b'\x0e\x05\xff\x80\x02'),
        ('S 5 , 255 , 0 , 255 ', b'\x0e\x05\xff\x00\xff'), ('S5,200,S6', b'\x07\x05\xc8\x01\x06'),
        ('PAN 3,0', b'\x0d\x03\x00'), ('PAN3,255', b'\x0d\x03\xff'),
        ('BAL 1,255,0', b'\x0f\x01\xff\x00'), ('OUTVOL 8,128,128', b'\x0f\x08\x80\x80'),
        ('OUT 3,1', b'\x3a\x03\x01'), ('OUT 3,255', b'\x3a\x03\xff'), ('ROUTE 4,2', b'\x3b\x04\x02'), ('ROUTE 0,8', b'\x3b\x00\x08'),
        ('SPK 5,255,2', b'\x3c\x05\xff\x02\x08'), ('SPK 5,255,4,8', b'\x3c\x05\xff\x04\x08'),
        ('SPK 5,255,2:SPK 6,255,4', b'\x3c\x05\xff\x02\x08\x3c\x06\xff\x04\x08'),        # sub only + rear-left only
        ('ROOM 5,255,90', b'\x3d\x05\xff\x40\x08'), ('ROOM 5,255,180,8', b'\x3d\x05\xff\x80\x08'), ('ROOM 5,255,270', b'\x3d\x05\xff\xc0\x08'),
        ('ROOM 5,255,360', b'\x3d\x05\xff\x00\x08'), ('ROOM5,255,45,2', b'\x3d\x05\xff\x20\x02'),
        ('SPKVOL 8,2,0', b'\x3e\x08\x02\x00'), ('ANGLE 2,180', b'\x3f\x02\x80'),
        ('S5:PAN 0,0:OUT 0,1', b'\x01\x05\x0d\x00\x00\x3a\x00\x01'), ('pan 1,64;s 2', b'\x0d\x01\x40\x01\x02'),
        ('PAUSE:PAN 1,2', b'\x0b\x0d\x01\x02'), ('STOP SFX:SPK 1,2,3', b'\x03\xff\x3c\x01\x02\x03\x08'),
        # 1.3 Bluetooth: BT in an output argument = output 5
        ('ROUTE 2,BT', b'\x3b\x02\x05'), ('route 4,bt', b'\x3b\x04\x05'), ('ROUTE 2,5', b'\x3b\x02\x05'),
        ('ROUTE 2,BT:ROUTE 1,BT', b'\x3b\x02\x05\x3b\x01\x05'), ('ROUTE 2,BT,S5', b'\x3b\x02\x05\x01\x05'),
        ('OUT 3,BT', b'\x3a\x03\x05'), ('S5,255,128,BT', b'\x0e\x05\xff\x80\x05'), ('ROUTE 2,0', b'\x3b\x02\x00'),
        # 1.4 multi-route: two or more outputs -> 24 bus maskH maskL; one output stays 3B; 255 = all wired
        ('ROUTE 2,0,8', b'\x24\x02\x01\x01'), ('ROUTE 2,0,8,1', b'\x24\x02\x01\x03'), ('ROUTE 2,255', b'\x3b\x02\xff'),
        ('ROUTE 0,0,8,BT', b'\x24\x00\x01\x21'), ('ROUTE 2,255,BT', b'\x24\x02\x80\x20'), ('route 4,8,0', b'\x24\x04\x01\x01'),
        ('ROUTE 2,0,8:S5', b'\x24\x02\x01\x01\x01\x05'), ('ROUTE 2,0,8,S5', b'\x24\x02\x01\x01\x01\x05'),
        ('ROUTE 2,0,1,2,3,4,5,6,7,8', b'\x24\x02\x01\xff'), ('ROUTE 1 , 0 , 8', b'\x24\x01\x01\x01'),
        # 1.4 bus placement: 25 bus mode pos (0 front, 1 room angle, 2 speaker, 3 speaker set)
        ('BUSROOM 2,180', b'\x25\x02\x01\x80'), ('BUSROOM 2,90', b'\x25\x02\x01\x40'), ('busroom 0,270', b'\x25\x00\x01\xc0'),
        ('BUSROOM 2,360', b'\x25\x02\x01\x00'), ('BUSSPK 2,2', b'\x25\x02\x02\x02'), ('BUSSPK 2,6,7', b'\x25\x02\x03\xc0'),
        ('BUSSPK 4,0,1,2,3,4,5,6,7', b'\x25\x04\x03\xff'), ('BUSFILL 2', b'\x25\x02\x03\xfb'), ('BUSFILL 2,1', b'\x25\x02\x03\xff'),
        ('BUSFILL 2,0', b'\x25\x02\x03\xfb'), ('BUSFRONT 2', b'\x25\x02\x00\x00'), ('BUSFRONT 0', b'\x25\x00\x00\x00'),
        ('ROUTE 2,0,8:BUSROOM 2,180', b'\x24\x02\x01\x01\x25\x02\x01\x80'), ('BUSFILL 2,S5', b'\x25\x02\x03\xfb\x01\x05'),
        ('BUS ROOM 2 , 45', b'\x25\x02\x01\x20'),
        ('BUSSPK 2,5,7', b'\x25\x02\x03\xa0'), ('BUSSPK 2,0,6', b'\x25\x02\x03\x41'),
    ]
    for s, want in T13:
        c, b, fl = parse(s)
        check(f'parse 1.3 "{s}"', b == want and not (fl & 4), f'{b.hex()} flags {fl}')
    for bad in ('PAN 1', 'PAN 1,256', 'OUT 1,9', 'OUT 1,7,1', 'ROUTE 6,1', 'SPK 1,2,8', 'SPK 1,2', 'ROOM 1,2,361', 'S1,2,3,4,5',
                'SPKVOL 9,1,1', 'BAL 1,2', 'ANGLE 1', 'S5,256', 'SPK1,2,3,9', 'ROUTE BT,2', 'PAN 1,BT', 'ROUTE 2,B',
                'ROUTE 2,0,9', 'ROUTE 2,0,256', 'ROUTE 2,0,1,2,3,4,5,6,7,8,0', 'ROUTE 6,0,8',
                'BUSROOM 2', 'BUSROOM 6,0', 'BUSROOM 2,361', 'BUSSPK 2', 'BUSSPK 2,8', 'BUSSPK 2,0,1,2,3,4,5,6,7,0', 'BUSFILL 2,2',
                'BUSFILL', 'BUSFRONT 6', 'BUSFRONT', 'BUSSPK 2,BT'):
        c, b, fl = parse(bad); check(f'parse 1.3 "{bad}" ignored', b == b'' and fl & 4, f'{b.hex()} {fl}')
    c, b, fl = parse('PAN 1:S5'); check('parse "PAN 1:S5" keeps S5', b == b'\x01\x05' and fl & 4, b.hex())
    for ch in b'SMVLBRPOAsmvlbrpoa':
        check(f'low runs {chr(ch)}', lib.avbtext_low_runs(ch) == low_runs(ch), f'{lib.avbtext_low_runs(ch)}')

# ------------------------------------------------------------------ co-simulation
NEED = {1: 1, 3: 1, 5: 1, 6: 1, 4: 2, 7: 2, 8: 2, 9: 2, 2: 4, 0x10: 2, 0x11: 3, 0x12: 1, 0x15: 4, 0x16: 1, 0x17: 1,
        0x18: 2, 0x19: 1, 0x1C: 3, 0x1D: 1, 0x20: 2, 0x28: 1, 0x30: 2, 0x31: 2, 0x32: 2, 0x33: 2, 0x34: 3, 0x35: 1,
        0x37: 2, 0x38: 1, 0x39: 1, 0x0D: 2, 0x0E: 4, 0x0F: 3, 0x3A: 2, 0x3B: 2, 0x24: 3, 0x25: 3, 0x26: 5, 0x27: 8, 0x3C: 4, 0x3D: 4, 0x3E: 3, 0x3F: 2}  # 1.3
ZERO = {0x0A, 0x0B, 0x0C, 0x13, 0x14, 0x1A, 0x1B, 0x21, 0x22, 0x23, 0x29, 0x36}
class Proto:
    """protocol 1.x model on the Pi: records commands, answers VERSION on the Pi TX"""
    def __init__(self, sim): self.sim = sim; self.cmds = []; self.raw = bytearray(); self.reset(); self.last = 0
    def reset(self): self.st = 'sync'
    def feed(self, b):
        self.raw.append(b)
        now = self.sim.now
        if self.st != 'sync' and now - self.last > 200000: self.st = 'sync'
        self.last = now
        st = self.st
        if st == 'sync':
            if b & 0x80: self.cmds.append(('sfx', b & 0x7F)); return 1
            if b == 0x7E: self.st = 'len'; return 0
            if b == 0: return 0
            if b in ZERO: self.cmds.append((b,)); return 3 if b == 0x0A else 1
            if b in NEED: self.op = b; self.args = []; self.st = 'args'; return 0
            return 0
        if st == 'args':
            self.args.append(b)
            if len(self.args) == NEED[self.op]: self.cmds.append((self.op, *self.args)); self.st = 'sync'; return 1
            return 0
        if st == 'len': self.len = b; self.sum = b; self.st = 'cmd'; return 0
        if st == 'cmd': self.cmd = b; self.sum += b; self.data = []; self.st = 'data' if self.len else 'sum'; return 0
        if st == 'data':
            self.data.append(b); self.sum += b
            if len(self.data) == self.len: self.st = 'sum'
            return 0
        if st == 'sum':
            self.st = 'sync'
            if (self.sum + b) & 0xFF: return 0
            self.cmds.append(('frame', self.cmd, bytes(self.data)))
            if self.cmd == 0x01: self.sim.pi_write(frame(0x01, bytes([1, 2, 0x7B, 0xFF])))
            return 1
        return 0

def frame(cmd, data=b''):
    s = (len(data) + cmd + sum(data)) & 0xFF
    return bytes([0x7E, len(data), cmd]) + data + bytes([(-s) & 0xFF])

class Sim:
    def __init__(self, guard=False, pulse_ms=250, fast_idle=5000, basic_idle=15000, latency_us=500, seed=1, usb=None, weak=None, misread=None, silent=None):
        """usb: model of a USB serial adapter (None = the Pi's PL011 on the GPIO pins):
             'exact' every break/framing error reported (FTDI-like), only USB latency and a 1.5 ms READY pulse
             'first' only the first error of a burst (a 600-baud character = one BREAK, the rest lost)
             'long'  only low runs of >= 4 bits at 600 baud become a BREAK (shorter ones vanish)
             'drop'  each error survives with probability 1/2
             'late'  PL2303 driver race: half the flags come one URB late: the zero byte arrives clean,
                     the next byte (whatever it is) is then delivered as a BREAK
           weak: avbmode_weak() (default: on for every usb model)
           misread: true baud of the CoCo's BASIC text (REV-11): while the Pi listens at a slower speed, the first character
                    of a burst is read as the printable letter it is and the rest as FF bytes (a real adapter did this)
           silent: true baud of the CoCo's BASIC text (REV-12): while the Pi listens at a slower speed the characters make no
                   event at all (the adapter's 600-baud receiver rejects the 9600 start bit: the test CoCo 3, 28 Nov 10:43)"""
        self.co = Line(1); self.pi = Line(1); self.now = 0.0; self.guard = guard
        self.usb = usb; self.latency = 2500 if usb else latency_us; self.stale = False; self.last_err = -1e9
        self.m = C.create_string_buffer(lib.avbmode_sizeof())
        self.ops = Ops(SETI(self._baud), SETI(self._brk), VOID(self._pulse), PROTO(self._proto), VOID(self._preset), LOG(self._log))
        lib.avbmode_init(self.m, C.byref(self.ops), None, 0)
        lib.avbmode_config(self.m, pulse_ms, fast_idle, basic_idle)
        lib.avbmode_weak(self.m, 1 if (usb if weak is None else weak) else 0)
        self.baud = 38400; self.brk = 0; self.dec = ('high', 0.0); self.pending = []; self.next_tick = 0
        self.logs = []; self.pulses = []; self.skipped = 0; self.tx_free = 0.0; self.proto = Proto(self)
        self.rng = random.Random(seed); self.modes = []
        self.misread = misread; self.silent = silent; self.dec_m = ('high', 0.0); self.last_m = -1e9; self.cmd_t = []
    # avbmode ops
    def _baud(self, ctx, b): self.baud = b; self.pending = []; self.dec = ('high', self.now); self.dec_m = ('high', self.now)
    def _brk(self, ctx, on):
        was = self.brk; self.brk = on
        if on: self.pi.set(self.now, 0)                 # BREAK overrides anything being sent
        elif was: self.pi.set(self.now, 1)              # TIOCCBRK with no break held changes nothing
    def _pulse(self, ctx):
        if self.guard and self.co.low_within(self.now - 3000, self.now) is not None: self.skipped += 1; return
        if self.usb: self.pi.set(self.now + 1000, 0); self.pi.set(self.now + 2500, 1)   # two USB control requests
        else: self.pi.set(self.now, 0); self.pi.set(self.now + 100, 1)
        self.pulses.append(self.now)
    def usb_filter(self, ev):
        out = []; bt = 1e6 / self.baud
        for (t, d, k) in ev:
            m = self.usb
            if m == 'late':
                if self.stale: out.append((t, 0, 2)); self.stale = bool(k); continue
                if k and self.rng.random() < 0.5: out.append((t, d if k == 1 else 0, 0)); self.stale = True; continue
                out.append((t, d, k)); continue
            if not k: out.append((t, d, k)); continue
            if m == 'first': keep = t - self.last_err > 20000; self.last_err = t
            elif m == 'long':
                e = t - 9.5 * bt; h = self.co.next_edge(e, 1); keep = h is None or h - e >= 6500
            elif m == 'drop': keep = self.rng.random() < 0.5
            else: keep = True
            if keep: out.append((t, d, k))
        return out
    def _proto(self, ctx, p, n):
        f = 0
        for i in range(n):
            k = len(self.proto.cmds); f |= self.proto.feed(p[i])
            self.cmd_t += [self.now / 1000] * (len(self.proto.cmds) - k)
        return f
    def _preset(self, ctx): self.proto.reset()
    def _log(self, ctx, s):
        self.logs.append((self.now / 1000, s.decode()))
        if VERBOSE: print(f'      {self.now / 1000:9.1f} ms  {s.decode()}')
    def pi_write(self, data):
        if self.brk: return                     # TX held in BREAK: nothing gets out
        t = max(self.now + 200, self.tx_free)
        for b in data: t = send_byte(self.pi, t, b, 38400, stop_bits=2)
        self.tx_free = t
    def mode(self): return MODES[lib.avbmode_mode(self.m)]
    def run(self, until_ms, actors=()):
        step = 100.0
        while self.now < until_ms * 1000:
            self.now += step
            for a in actors: a.step(self)
            if self.misread and self.baud < self.misread:
                ev, self.dec_m = pl011_decode(self.co, self.misread, 0, self.now, self.dec_m); mr = []
                for (te, d, k) in ev:
                    mr.append((te, d, 0) if te - self.last_m > 200000 and 0x20 <= d < 0x7F else (te, 0xFF, 0)); self.last_m = te
                ev = mr
            else: ev, self.dec = pl011_decode(self.co, self.baud, 0, self.now, self.dec)
            if self.silent and self.baud < self.silent: ev = []
            if self.usb and ev: ev = self.usb_filter(ev)
            self.pending += ev
            bt = 1e6 / self.baud; ms = int(self.now // 1000)
            idle = 0 if self.usb else 32 * bt                 # USB: no receive-timeout FIFO, bytes go out on the next poll
            if self.pending and (self.now >= self.pending[-1][0] + idle + self.latency or len(self.pending) >= 8):
                raw = parmrk(self.pending); self.pending = []
                lib.avbmode_rx(self.m, raw, len(raw), ms); self.next_tick = 0
            if self.now >= self.next_tick:
                d = lib.avbmode_tick(self.m, ms); self.next_tick = (ms + d) * 1000
            md = self.mode()
            if not self.modes or self.modes[-1][1] != md: self.modes.append((self.now / 1000, md))

class Basic:
    """CoCo BASIC PRINT #-2 lines. rom12: wait for READY before each character (CoCo 2 1.2 / CoCo 3);
    otherwise send, then wait for READY after each character (1.0/1.1)."""
    def __init__(self, lines, baud, start_ms=0, gap_ms=30, err=0.0, rom12=True):
        self.q = list(lines); self.baud = baud; self.t = start_ms * 1000; self.gap = gap_ms * 1000
        self.err = err; self.rom12 = rom12; self.st = 'idle'; self.sent_lines = []; self.waits = []
    def busy(self): return self.st != 'idle' or self.q
    def step(self, sim):
        while True:
            if self.st == 'idle':
                if not self.q or sim.now < self.t: return
                ln = self.q.pop(0); self.chars = list(ln.encode() + b'\r'); self.cur = ln
                self.st = 'ready' if self.rom12 else 'send'; self.poll = self.t; self.wait0 = self.t
            if self.st == 'ready':
                t = sim.pi.low_within(self.poll, sim.now)
                if t is None: self.poll = sim.now; return
                self.waits.append(t - self.wait0)
                self.start = t + 15
                self.st = 'send'
            if self.st == 'send':
                start = self.start if self.rom12 else max(self.poll, self.t)
                c = self.chars.pop(0)
                self.end = send_byte(sim.co, start, c, self.baud, err=self.err) + 60
                self.st = 'sending'
            if self.st == 'sending':
                if sim.now < self.end: return
                if not self.chars:
                    self.sent_lines.append(self.cur)
                    self.st = 'postcr'; self.poll = self.end + 500; self.wait0 = self.poll
                else:
                    if self.rom12: self.st = 'ready'; self.poll = self.end; self.wait0 = self.end
                    else: self.st = 'after'; self.poll = self.end; self.wait0 = self.end
            if self.st == 'after':                          # 1.0/1.1: handshake after the character
                t = sim.pi.low_within(self.poll, sim.now)
                if t is None: self.poll = sim.now; return
                self.waits.append(t - self.wait0)
                self.st = 'send'; self.poll = t + 15; self.t = t + 15
            if self.st == 'postcr':                         # wait for handshake after CR
                if sim.now < self.poll: return
                t = sim.pi.low_within(self.poll, sim.now)
                if t is None: self.poll = sim.now; return
                self.st = 'idle'; self.t = t + self.gap

def avb_rxv(pi, t0, first_us=500000):
    """avbdrv1 avb_rxv: start = first low after t0 (immediately if already low), 8 samples, re-arm"""
    out = []; t = t0; tmo = first_us; bt = 1e6 / 38400
    while len(out) < 40:
        s = pi.low_within(t, t + tmo)
        if s is None: break
        s += 5
        b = 0
        for i in range(8):
            if pi.level(s + (1.5 + i) * bt): b |= 1 << i
        out.append(b); t = s + 8.5 * bt + 47; tmo = 26000
    return bytes(out)
def reply_ok(r, cmd):
    if len(r) < 4 or r[0] != 0x7E or r[2] != cmd or len(r) < r[1] + 4: return False
    return sum(r[1:r[1] + 4]) & 0xFF == 0

class ML:
    """machine-code program: ('hello',) ('send', bytes) ('query', cmd) ('wait', ms)"""
    def __init__(self, script, start_ms=0, fast=False):
        self.s = list(script); self.t = start_ms * 1000; self.results = []; self.checks = []
        self.bt = 1e6 / 38400 * (1.0012)
    def busy(self): return bool(self.s) or bool(self.checks)
    def step(self, sim):
        for c in list(self.checks):
            if sim.now >= c[0] + 600000:
                r = avb_rxv(sim.pi, c[0]); self.results.append(reply_ok(r, c[1])); self.checks.remove(c)
        while self.s and sim.now >= self.t:
            a = self.s.pop(0)
            if a[0] == 'wait': self.t += a[1] * 1000
            elif a[0] == 'hello':
                sim.co.set(self.t, 0); sim.co.set(self.t + 60000, 1); self.t += 160000
            else:
                data = a[1] if a[0] == 'send' else frame(a[1])
                t = self.t
                for b in data: t = send_byte(sim.co, t, b, 38400) + 8   # ~ AVB_TXBYTE overhead
                if a[0] == 'query':
                    self.checks.append((t, a[1])); self.t = t + 600000
                else: self.t = t

def cmds_of(sim): return [c for c in sim.proto.cmds]

def scenario_basic(baud, err=0.0, rom12=True, lines=('BASIC MODE', 'SONG 98', 'S5S7', 'VOL 12', 'STOP'), name=None, seed=1, start_ms=37):
    sim = Sim(seed=seed)
    b = Basic(lines, baud, start_ms=start_ms, err=err, rom12=rom12)
    sim.run(300, [b])
    t = 300
    while b.busy() and t < 20000: t += 200; sim.run(t, [b])
    sim.run(t + 200, [b])
    return sim, b

def basic_tests():
    want = [(0x18, 98, 0), (1, 5), (1, 7), (8, 0, 204), (0x0A,)]
    for baud in (600, 9600):
        for err in (-0.03, 0.0, 0.03):
            for rom12 in (True, False):
                sim, b = scenario_basic(baud, err, rom12, start_ms=37 + int(err * 1000))
                tag = f'{baud} err {err:+.2f} {"1.2" if rom12 else "1.0"} ROM'
                check(f'BASIC {tag}: commands exact', cmds_of(sim) == want, f'{cmds_of(sim)}')
                check(f'BASIC {tag}: locked BASIC {baud} with READY held', sim.mode() == 'BASIC' and sim.baud == baud and sim.brk == 1,
                      f'{sim.mode()} {sim.baud} brk {sim.brk}')
                if baud == 9600 and err == 0 and rom12:
                    w = max(b.waits[2:]) / 1000 if len(b.waits) > 2 else 0
                    check('BASIC 9600: no READY stall after lock', w < 1.0, f'max wait {w:.2f} ms')
    # first line without the hello: long forms are restored, short ones may be lost
    for baud in (600, 9600):
        sim, b = scenario_basic(baud, lines=('SONG 98', 'S5'))
        check(f'BASIC {baud}: plain "SONG 98" first line restored', cmds_of(sim) == [(0x18, 98, 0), (1, 5)], f'{cmds_of(sim)}')
        sim, b = scenario_basic(baud, lines=('STOP', 'S5'))
        check(f'BASIC {baud}: plain "STOP" first line restored', cmds_of(sim) == [(0x0A,), (1, 5)], f'{cmds_of(sim)}')
        sim, b = scenario_basic(baud, lines=('S5', 'S6'))
        check(f'BASIC {baud}: ambiguous first line "S5" dropped, nothing wrong played', cmds_of(sim) in ([(1, 6)], [(1, 5), (1, 6)]), f'{cmds_of(sim)}')
    # lower case (CoCo 3), every phase of the READY pulse
    for baud in (600, 9600):
        bad = 0
        for k in range(20):
            sim, b = scenario_basic(baud, lines=('basic mode', 'song 98', 's5'), start_ms=11 * k + 3, seed=k)
            if cmds_of(sim) != [(0x18, 98, 0), (1, 5)]: bad += 1; last = cmds_of(sim)
        check(f'BASIC {baud}: lower case, 20 start phases', bad == 0, f'{bad} bad' + (f' e.g. {last}' if bad else ''))
    # RESET -> AUTO
    sim, b = scenario_basic(9600, lines=('BASIC MODE', 'S5', 'RESET'))
    check('BASIC RESET -> AUTO at 38400, TX idle', sim.mode() == 'AUTO' and sim.baud == 38400 and sim.brk == 0, f'{sim.mode()} {sim.baud} {sim.brk}')
    # long game: many short shots at 9600
    shots = ['S%d' % (i % 30) for i in range(40)]
    sim, b = scenario_basic(9600, lines=['BASIC MODE', 'LOOP 97'] + shots)
    got = cmds_of(sim)
    check('BASIC 9600: 40 shots all arrive', got == [(0x18, 97, 1)] + [(1, i % 30) for i in range(40)], f'{len(got)} cmds')
    per = [w for w in b.waits[3:]]
    check('BASIC 9600: shot lines never wait for READY', max(per) < 1000, f'max {max(per):.0f} us')

def ml_tests():
    # CoCoWar-style: VERSION query from AUTO, then one-way commands
    script = [('query', 0x01), ('send', bytes([0x05, 0x0F, 0x06, 0xFF, 0x19, 0x00, 0x85, 0x07, 0x10, 0x40]))]
    fails = {False: 0, True: 0}; N = 120
    for guard in (False, True):
        for k in range(N):
            sim = Sim(guard=guard, seed=k)
            ml = ML(script, start_ms=5 + k * 2.09)           # sweep the query across the 250 ms pulse period
            sim.run(5 + N * 2.09 + 1200, [ml])
            ok = ml.results == [True] and [c for c in cmds_of(sim) if c[0] != 'frame'] == [(5, 15), (6, 255), (0x19, 0), ('sfx', 5), (7, 0x10, 0x40)]
            if not ok: fails[guard] += 1
        check(f'ML VERSION from AUTO, {N} phases, GPIO guard {"on" if guard else "off"}', fails[guard] <= (0 if guard else 3),
              f'{fails[guard]} failed')
    # worst case: the query ends just before a READY pulse (pulses at 250, 500 ... ms from power-on)
    for guard in (False, True):
        bad = 0; n = 0
        for k in range(40):
            x = k * 0.1                                     # query ends x ms before the pulse
            sim = Sim(guard=guard); ml = ML([('query', 1)], start_ms=250 - 1.1 - x); sim.run(900, [ml]); n += 1
            if ml.results != [True]: bad += 1
        if guard: check('ML: query ending 0-4 ms before a pulse, GPIO guard on: never hit', bad == 0, f'{bad}/{n}')
        else: check('ML: query ending 0-4 ms before a pulse, no guard: blind window measured', True, f'{bad}/{n} hit = ~{bad * 0.1:.1f} ms per 250 ms = {bad * 0.1 / 250 * 100:.2f} %')
    sim = Sim(); ml = ML(script, start_ms=10); sim.run(1500, [ml])
    check('ML: VERSION locks FAST, TX idle', sim.mode() == 'FAST' and sim.brk == 0, sim.mode())
    sim.run(7000, [ml]); check('ML: FAST -> AUTO after 5 s idle', sim.mode() == 'AUTO', sim.mode())
    sim = Sim(); ml = ML([('query', 1), ('send', bytes([0x05, 0, 0x0A]))], start_ms=10); sim.run(1500, [ml])
    check('ML: quit (05 00 0A) -> AUTO', sim.mode() == 'AUTO' and sim.proto.cmds[-1] == (0x0A,), sim.mode())
    # ML hello from AUTO: no pulse risk afterwards
    sim = Sim(); ml = ML([('hello',), ('query', 1)], start_ms=10); sim.run(1200, [ml])
    check('ML hello from AUTO -> FAST, VERSION ok', ml.results == [True] and sim.mode() == 'FAST', f'{ml.results} {sim.mode()}')
    # streamed SFX at 38400 in AUTO without a hello are never mistaken for BASIC, and are not executed
    stream = bytes([0x80 | (i % 128) for i in range(200)])
    sim = Sim(); ml = ML([('send', stream)], start_ms=3); sim.run(500, [ml])
    check('ML: 200 one-byte SFX from AUTO without hello are ignored (no SFX, still AUTO, not BASIC)',
          sim.mode() == 'AUTO' and not any(c[0] == 'sfx' for c in sim.proto.cmds),
          f'{sim.mode()} {len(sim.proto.cmds)} {sim.proto.cmds[:4]}')
    # after the ML hello, the same stream plays in FAST
    sim = Sim(); ml = ML([('hello',), ('send', stream)], start_ms=10); sim.run(800, [ml])
    check('ML: 200 one-byte SFX after hello all played in FAST',
          sim.mode() == 'FAST' and [c for c in sim.proto.cmds] == [('sfx', i % 128) for i in range(200)],
          f'{sim.mode()} {len(sim.proto.cmds)}')

def switch_tests():
    # BASIC -> CoCo reset -> machine code with the hello: works at once
    for baud in (600, 9600):
        sim = Sim(); b = Basic(['BASIC MODE', 'S5'], baud, start_ms=20); sim.run(1500, [b])
        ml = ML([('hello',), ('query', 1), ('send', b'\x85')], start_ms=1600); sim.run(3000, [b, ml])
        check(f'BASIC {baud} -> ML hello -> VERSION ok, FAST', ml.results == [True] and sim.mode() == 'FAST' and sim.proto.cmds[-1] == ('sfx', 5),
              f'{ml.results} {sim.mode()}')
    # BASIC -> machine code WITHOUT hello: fails while BASIC holds READY, works after the idle timeout
    sim = Sim(); b = Basic(['BASIC MODE', 'S5'], 9600, start_ms=20); sim.run(1500, [b])
    ml = ML([('query', 1)], start_ms=1600); sim.run(2600, [b, ml])
    check('BASIC -> ML without hello within the idle time: VERSION fails (documented)', ml.results == [False], f'{ml.results}')
    sim = Sim(basic_idle=15000); b = Basic(['BASIC MODE', 'S5'], 9600, start_ms=20); sim.run(1500, [b])
    ml = ML([('query', 1)], start_ms=16600); sim.run(18000, [b, ml])
    check('BASIC -> 15 s idle -> AUTO -> ML without hello: VERSION ok', ml.results == [True], f'{ml.results} {sim.mode()}')
    # machine code -> BASIC: BASIC waits until FAST times out, then gets in
    sim = Sim(); ml = ML([('query', 1), ('send', b'\x85')], start_ms=10); sim.run(1000, [ml])
    b = Basic(['BASIC MODE', 'SONG 3'], 9600, start_ms=1100); sim.run(8000, [ml, b])
    check('ML (FAST) -> BASIC: BASIC gets in after the 5 s FAST idle', sim.proto.cmds[-1] == (0x18, 3, 0) and sim.mode() == 'BASIC',
          f'{sim.proto.cmds[-2:]} {sim.mode()}')
    # ML quit -> BASIC straight away
    sim = Sim(); ml = ML([('query', 1), ('send', bytes([5, 0, 0x0A]))], start_ms=10); sim.run(1000, [ml])
    b = Basic(['BASIC MODE', 'SONG 3'], 9600, start_ms=1100); sim.run(2000, [ml, b])
    check('ML quit -> BASIC within a second', sim.proto.cmds[-1] == (0x18, 3, 0), f'{sim.proto.cmds[-2:]}')
    # BASIC 9600 -> program changes to 600 (POKE 150,87): escape and re-lock
    sim = Sim(); b = Basic(['BASIC MODE', 'S5'], 9600, start_ms=20); sim.run(1500, [b])
    b2 = Basic(['BASIC MODE', 'S6', 'S7'], 600, start_ms=1600); sim.run(6000, [b2])
    check('BASIC 9600 -> 600: re-locks at 600, later commands arrive', sim.baud == 600 and sim.proto.cmds[-2:] == [(1, 6), (1, 7)] or
          sim.baud == 600 and sim.proto.cmds[-1] == (1, 7), f'{sim.baud} {sim.proto.cmds}')
    # BASIC idle then more commands (after the idle timeout the first letter is spent again)
    sim = Sim(basic_idle=15000); b = Basic(['BASIC MODE', 'S5'], 9600, start_ms=20); sim.run(1000, [b])
    b2 = Basic(['SONG 4', 'S6'], 9600, start_ms=17000); sim.run(19000, [b2])
    check('BASIC 16 s pause: "SONG 4" after the idle timeout restored', sim.proto.cmds == [(1, 5), (0x18, 4, 0), (1, 6)], f'{sim.proto.cmds}')
    # line noise in FAST: one framing error does not leave FAST
    sim = Sim(); ml = ML([('query', 1)], start_ms=10); sim.run(800, [ml])
    t = 900000; sim.co.set(t, 0); sim.co.set(t + 40, 1)            # 40 us glitch
    ml2 = ML([('send', bytes([0x81, 0x82]))], start_ms=950); sim.run(1200, [ml2])
    check('FAST: a short glitch is ignored', sim.mode() == 'FAST' and sim.proto.cmds[-2:] == [('sfx', 1), ('sfx', 2)], f'{sim.mode()} {sim.proto.cmds[-3:]}')

# ------------------------------------------------------------------ 1.4 USB serial adapters
ALEX_LINES = [['BASIC MODE', 'VOL 12', 'MUSIC 4'], ['SONG 2'], ['VOL 15', 'STOP MUSIC'], ['STOP']]
ALEX_WANT = [(8, 0, 204), (0x20, 4, 0), (0x18, 2, 0), (8, 0, 255), (0x21,), (0x0A,)]
def run_actor(sim, a, limit_ms):
    t = sim.now / 1000
    while a.busy() and t < limit_ms: t += 200; sim.run(t, [a])
    sim.run(t + 300, [a])

def alex_session(usb, weak=None, seed=1, gap_ms=17000, start_ms=37, baud=600):
    """the test Nov 19 test: BASIC MODE / VOL 12 / MUSIC 4, then lines after > 15 s pauses (BASIC idle -> AUTO)"""
    sim = Sim(usb=usb, weak=weak, seed=seed)
    t = start_ms
    for lines in ALEX_LINES:
        b = Basic(lines, baud, start_ms=t); sim.run(t, [b]); run_actor(sim, b, t + 12000)
        t = sim.now / 1000 + gap_ms
    return sim

def usb_tests():
    models = ('exact', 'first', 'long', 'late', 'drop')
    # the bug as seen on the Pi: one BREAK per BASIC character after the idle timeout = "ML hello" -> FAST
    sim = alex_session('first', weak=False)
    check('USB repro (fix off, "first" model): commands lost after the idle pause, "ML hello" logged',
          cmds_of(sim) != ALEX_WANT and any('ML hello' in s for _, s in sim.logs), f'{cmds_of(sim)}')
    # with the fix: every command after every pause, all adapter models, several READY phases
    for model in models:
        bad = []
        for k in range(4):
            sim = alex_session(model, seed=k, start_ms=37 + 61 * k)
            if cmds_of(sim) != ALEX_WANT: bad.append((k, cmds_of(sim)))
            if any('ML hello' in s or 'FAST' in s for _, s in sim.logs): bad.append((k, 'FAST'))
        check(f'USB {model}: BASIC lines after 17 s pauses all arrive, never FAST', not bad, f'{bad[:2]}')
    sim = alex_session('first', gap_ms=31000)
    check('USB first: 31 s pauses between lines', cmds_of(sim) == ALEX_WANT, f'{cmds_of(sim)}')
    sim = alex_session('late', gap_ms=31000, seed=7)
    check('USB late: 31 s pauses between lines', cmds_of(sim) == ALEX_WANT, f'{cmds_of(sim)}')
    # the test Nov 19 HDMI test: video lines as the first BASIC line seen by DETECT (no BASIC listening: fresh
    # start, or after FAST). "ODE 2:..." used to be dropped ("M" lost: MODE, or a whole STOP glued in
    # front: STOP + MODE); now only MODE fits.
    vid = ['MODE 2:CLS 8:BORDER 0', "INK 63:TEXT 2,2,'HELLO FROM COCO'", 'COLOR 63:BOX 10,30,150,90:DISC 80,60,15']
    want_v = [parse(l)[1] for l in vid]
    for model in models:
        bad = []
        for k in range(4):
            sim = Sim(usb=model, seed=k); t = 37 + 61 * k
            for lines in (vid, ['SONG 2']):
                b = Basic(lines, 600, start_ms=t); sim.run(t, [b]); run_actor(sim, b, t + 12000)
                t = sim.now / 1000 + 17000
            raw = bytes(sim.proto.raw)
            got = [w in raw for w in want_v]
            # 'long' swallows the whole word "MODE ": nothing to put back, dropped (never played wrong)
            ok = got[1:] == [True, True] and (0x18, 2, 0) in cmds_of(sim)
            ok = ok and (got[0] and not any('dropped' in s for _, s in sim.logs) if model != 'long' else not got[0])
            if not ok: bad.append((k, got, [s for _, s in sim.logs if 'first line' in s]))
        check(f'USB {model}: video first line ' + ('dropped whole ("MODE " lost)' if model == 'long' else 'restored (MODE, not STOP+MODE)'), not bad, f'{bad[:1]}')
    # restores that already worked stay: "USIC 5" -> MUSIC 5, "TOP" -> STOP, "ONG 3" -> SONG 3
    for first, want in (('MUSIC 5', (0x20, 5, 0)), ('STOP', (0x0A,)), ('SONG 3', (0x18, 3, 0))):
        bad = []
        for model in ('exact', 'first', 'drop'):
            sim = Sim(usb=model); b = Basic([first, 'S5'], 600, start_ms=37); sim.run(37, [b]); run_actor(sim, b, 12000)
            if cmds_of(sim) != [want, (1, 5)]: bad.append((model, cmds_of(sim)))
        check(f'USB: first line "{first}" still restored', not bad, f'{bad[:1]}')
    # 1.4 tile-map words as the first line: the lost letters are put back to the whole keyword
    # ("AP 0" -> MAP 0, "ROLL 320,0" -> SCROLL 320,0, "LE 30,4,2" -> TILE, "MERA 0" -> CAMERA)
    for first in ('MAP 0', 'SCROLL 320,0', 'SCROLL 0,0,30', 'SCROLLV 16,0', 'TILE 30,4,2', 'CAMERA 0,16'):
        want = parse(first)[1]; bad = []
        for model in ('exact', 'first', 'drop'):
            sim = Sim(usb=model); b = Basic([first, 'S5'], 600, start_ms=37); sim.run(37, [b]); run_actor(sim, b, 12000)
            raw = bytes(sim.proto.raw)
            if raw != want + b'\x01\x05' or any('dropped' in m for _, m in sim.logs):   # the audio model does not frame video
                bad.append((model, raw.hex(), [m for _, m in sim.logs if 'first line' in m]))
        check(f'USB: tile-map first line "{first}" restored', not bad, f'{bad[:1]}')
    # Words parsed outside kws[] (PAIR, KEY, REMOTE, CLOCK, ...) must still restore when the
    # USB detect spends the leading letter. "AIR FORGET 1" used to be dropped.
    for first in ('PAIR FORGET 1', 'PAIR 0', 'PAIR PAD', 'REMOTE', 'KEY', 'CLOCK'):
        want = parse(first)[1]; bad = []
        for model in ('exact', 'first', 'drop'):
            sim = Sim(usb=model); b = Basic([first, 'S5'], 600, start_ms=37); sim.run(37, [b]); run_actor(sim, b, 12000)
            raw = bytes(sim.proto.raw)
            if raw != want + b'\x01\x05' or any('dropped' in m for _, m in sim.logs):
                bad.append((model, raw.hex(), [m for _, m in sim.logs if 'first line' in m]))
        check(f'USB: first line "{first}" restored', not bad, f'{bad[:1]}')
    # questions are never rebuilt from a damaged first line (an answer nobody asked for would confuse USR)
    for first in ('WHERE 0', 'HIT 0,1', 'HITTILE 0,1', 'TILEAT 0'):
        want = parse(first)[1]; bad = []
        for model in ('exact', 'first', 'drop'):
            sim = Sim(usb=model); b = Basic([first, 'S5'], 600, start_ms=37); sim.run(37, [b]); run_actor(sim, b, 12000)
            raw = bytes(sim.proto.raw)
            if raw not in (want + b'\x01\x05', b'\x01\x05'): bad.append((model, raw.hex()))
        check(f'USB: question first line "{first}" never restored', not bad, f'{bad[:1]}')
    # GPIO (PL011, fix off) unchanged on the same session
    sim = alex_session(None)
    check('GPIO: the same session (pauses included) unchanged', cmds_of(sim) == ALEX_WANT, f'{cmds_of(sim)}')
    # 9600 BASIC on a USB adapter
    for model in ('exact', 'first'):
        sim = alex_session(model, baud=9600)
        check(f'USB {model}: BASIC 9600 with pauses', cmds_of(sim) == ALEX_WANT, f'{cmds_of(sim)}')
    # ML hello right after BASIC (BASIC still holding READY): straight to FAST
    for model in ('exact', 'first', 'long', 'late'):
        sim = Sim(usb=model); b = Basic(['BASIC MODE', 'S5'], 600, start_ms=20); sim.run(20, [b]); run_actor(sim, b, 3000)
        t = sim.now / 1000 + 500
        ml = ML([('hello',), ('query', 1), ('send', b'\x85')], start_ms=t); run_actor(sim, ml, t + 3000)
        check(f'USB {model}: BASIC -> ML hello -> VERSION ok, FAST', ml.results == [True] and sim.mode() == 'FAST' and sim.proto.cmds[-1] == ('sfx', 5),
              f'{ml.results} {sim.mode()} {sim.proto.cmds[-2:]}')
    # ML hello after the BASIC idle timeout (AUTO, pulses running), every phase of the pulse:
    # the hello is not tied to READY; inside the 50 ms after a pulse it is first taken for BASIC,
    # then the program's 38400 query (garbage at 600) moves the link to FAST; the program's retry works
    for model in ('exact', 'first', 'long'):
        first_ok = 0; last_ok = 0; N = 10
        for k in range(N):
            sim = Sim(usb=model, seed=k); b = Basic(['BASIC MODE', 'S5'], 600, start_ms=20); sim.run(20, [b]); run_actor(sim, b, 3000)
            t = sim.now / 1000 + 16000 + k * 25
            ml = ML([('hello',), ('query', 1), ('wait', 200), ('query', 1), ('send', b'\x86')], start_ms=t); run_actor(sim, ml, t + 5000)
            first_ok += ml.results[:1] == [True]; last_ok += ml.results[-1:] == [True] and sim.proto.cmds[-1] == ('sfx', 6)
        check(f'USB {model}: idle -> ML hello at {N} pulse phases: the retry always works', last_ok == N,
              f'first query ok {first_ok}/{N}, retry ok {last_ok}/{N}')
    # first session on a USB adapter (no listening yet): lower case, several READY phases
    for model in ('exact', 'first', 'late'):
        bad = 0
        for k in range(8):
            sim, b = None, None
            sim = Sim(usb=model, seed=k); b = Basic(['basic mode', 'song 98', 's5'], 600, start_ms=11 * k + 3); sim.run(10, [b]); run_actor(sim, b, 8000)
            if cmds_of(sim) != [(0x18, 98, 0), (1, 5)]: bad += 1; last = cmds_of(sim)
        check(f'USB {model}: first session, lower case, 8 READY phases', bad == 0, f'{bad} bad' + (f' e.g. {last}' if bad else ''))
    # machine code WITHOUT the hello (CoCoWar) from AUTO on a USB adapter: as on the GPIO UART
    script = [('query', 0x01), ('send', bytes([0x05, 0x0F, 0x06, 0xFF, 0x19, 0x00, 0x85]))]
    # (a USB READY pulse lasts ~1.5 ms and there is no RX-pin guard, so a reply that coincides with a pulse
    #  can be spoiled, as on the GPIO UART without its guard; the fix must not add failures)
    for model in ('exact', 'first'):
        fails = {False: 0, True: 0}; N = 40
        for weak in (False, True):
            for k in range(N):
                sim = Sim(usb=model, weak=weak, seed=k); ml = ML(script, start_ms=5 + k * 6.3); sim.run(5 + N * 6.3 + 1200, [ml])
                if not (ml.results == [True] and [c for c in cmds_of(sim) if c[0] != 'frame'] == [(5, 15), (6, 255), (0x19, 0), ('sfx', 5)]): fails[weak] += 1
        check(f'USB {model}: CoCoWar-style VERSION from AUTO, {N} pulse phases: no more failures than without the fix',
              fails[True] <= fails[False] <= 2, f'{fails[True]} failed (fix off: {fails[False]}; pulse collisions)')
    # CoCoWar-style (no hello) after a BASIC session timed out: the listening window may cost its first
    # query (it lands inside the 45 ms after a pulse ~1 time in 5); a retry works and listening is off then
    for model in ('exact', 'first'):
        first_ok = 0; ok = 0; N = 10
        for k in range(N):
            sim = Sim(usb=model, seed=k); b = Basic(['BASIC MODE', 'S5'], 600, start_ms=20); sim.run(20, [b]); run_actor(sim, b, 3000)
            t = sim.now / 1000 + 16000 + k * 25
            ml = ML([('query', 1), ('wait', 300), ('query', 1), ('send', b'\x87')], start_ms=t); run_actor(sim, ml, t + 4000)
            first_ok += ml.results[:1] == [True]; ok += ml.results[-1:] == [True] and sim.proto.cmds[-1] == ('sfx', 7)
        check(f'USB {model}: BASIC, idle, then ML without hello: the second query always works', ok == N, f'first {first_ok}/{N}, second {ok}/{N}')
    # RESET as the last BASIC line: no listening, ML without hello at once
    sim = Sim(usb='first'); b = Basic(['BASIC MODE', 'S5', 'RESET'], 600, start_ms=20); sim.run(20, [b]); run_actor(sim, b, 4000)
    t = sim.now / 1000 + 2000; ml = ML([('query', 1)], start_ms=t); run_actor(sim, ml, t + 2000)
    check('USB first: RESET line -> AUTO at 38400 (no listening) -> ML query ok', ml.results == [True] and not any('listening' in x for _, x in sim.logs),
          f'{ml.results}')
    # alternation: BASIC, pause, ML (hello) program, ML ends (FAST idle), BASIC, ML hello inside BASIC, BASIC again
    for model in (None, 'exact', 'first', 'late'):
        sim = Sim(usb=model, seed=3); ok = []
        for rnd in range(2):
            t = sim.now / 1000 + (50 if rnd == 0 else 200)  # round 2: right after the ML program (FAST), BASIC waits for the 5 s FAST idle
            b = Basic(['BASIC MODE', 'SONG %d' % (10 + rnd)], 600, start_ms=t); sim.run(t, [b]); run_actor(sim, b, t + 9000)
            t = sim.now / 1000 + 16000
            ml = ML([('hello',), ('query', 1), ('wait', 200), ('query', 1), ('send', bytes([0x80 + rnd]))], start_ms=t); run_actor(sim, ml, t + 4000)
            ok.append(ml.results[-1:] == [True])
            t = sim.now / 1000 + 6000                      # FAST idle -> AUTO
            b = Basic(['VOL %d' % (9 + rnd)], 600, start_ms=t); sim.run(t, [b]); run_actor(sim, b, t + 4000)
            t = sim.now / 1000 + 400
            # ("late" model: the hello's own flag can land on the query's 7E, so the program needs one retry there)
            q = [('query', 1), ('wait', 200), ('query', 1)] if model == 'late' else [('query', 1)]
            ml = ML([('hello',)] + q + [('send', bytes([0x90 + rnd]))], start_ms=t); run_actor(sim, ml, t + 3000)
            ok.append(ml.results[-1:] == [True])
        want = []
        for rnd in range(2): want += [(0x18, 10 + rnd, 0), ('sfx', rnd), (8, 0, (9 + rnd) * 17), ('sfx', 0x10 + rnd)]
        got = [c for c in cmds_of(sim) if c[0] != 'frame']
        if model == 'late':   # a BASIC line right after an ML program may lose two letters: dropped, never played wrong
            check('USB late: BASIC / ML hello alternation x2 (ML always ok; nothing wrong played)', all(ok) and all(c in want for c in got)
                  and [c for c in want if c[0] == 'sfx'] == [c for c in got if c[0] == 'sfx'] and got[0] == want[0], f'{ok} {got}')
        else:
            check(f'{"GPIO" if model is None else "USB " + model}: BASIC / ML hello alternation x2', all(ok) and got == want, f'{ok} {got}')

def modem_link_tests():
    """REV-17b/c/d: MODEM n switches the UART; a bad n stays in BASIC; only a long BREAK -> FAST."""
    rates = (300, 600, 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200)
    for n in rates:
        sim, b = scenario_basic(9600, lines=('BASIC MODE', f'MODEM {n}'), name=f'MODEM {n}')
        check(f'BASIC 9600 then MODEM {n} -> MODEM at {n}',
              sim.mode() == 'MODEM' and sim.baud == n, f'{sim.mode()} {sim.baud} {sim.modes}')
    sim, b = scenario_basic(9600, lines=('BASIC MODE', 'MODEM'), name='plain MODEM')
    check('plain MODEM keeps 9600', sim.mode() == 'MODEM' and sim.baud == 9600, f'{sim.mode()} {sim.baud}')
    sim, b = scenario_basic(600, lines=('BASIC MODE', 'MODEM 2400'), name='MODEM 2400 from 600')
    check('BASIC 600 then MODEM 2400', sim.mode() == 'MODEM' and sim.baud == 2400, f'{sim.mode()} {sim.baud}')
    sim, b = scenario_basic(9600, lines=('BASIC MODE', 'MODEM 4801'), name='bad MODEM n')
    check('MODEM 4801 stays BASIC at 9600', sim.mode() == 'BASIC' and sim.baud == 9600, f'{sim.mode()} {sim.baud} {sim.modes}')
    # BREAK after MODEM is the hello path: CoCoWar still gets FAST
    sim, b = scenario_basic(9600, lines=('BASIC MODE', 'MODEM 2400'))
    ml = ML([('hello',)], start_ms=int(sim.now / 1000) + 50)
    sim.run(int(sim.now / 1000) + 400, [ml])
    check('BREAK (hello) from MODEM -> FAST 38400', sim.mode() == 'FAST' and sim.baud == 38400,
          f'{sim.mode()} {sim.baud} {sim.modes}')
    # REV-17c: a first line whose leading letter was spent on speed detect must still honour MODEM n
    sim = Sim(usb='first')
    b = Basic(['MODEM 9600'], 600, start_ms=20)
    sim.run(20, [b]); run_actor(sim, b, 4000)
    restored = any('MODEM 9600' in s and 'restored' in s for _, s in sim.logs)
    check('USB first: restored first line MODEM 9600 enters modem at 9600',
          sim.mode() == 'MODEM' and sim.baud == 9600, f'{sim.mode()} {sim.baud} restored={restored} {sim.modes} {sim.logs[-8:]}')
    sim = Sim()  # GPIO / full characters: first letter may also be spent on detect
    b = Basic(['MODEM 2400'], 600, start_ms=20)
    sim.run(20, [b]); run_actor(sim, b, 3000)
    check('GPIO: first line MODEM 2400 from 600 detect enters at 2400',
          sim.mode() == 'MODEM' and sim.baud == 2400, f'{sim.mode()} {sim.baud} {sim.modes}')
    # After MODEM, framing errors at the current baud are logged once (wrong-speed diagnostic)
    sim, b = scenario_basic(9600, lines=('BASIC MODE', 'MODEM 9600'))
    check('setup MODEM 9600 for framing log', sim.mode() == 'MODEM' and sim.baud == 9600, f'{sim.mode()} {sim.baud}')
    ms = int(sim.now // 1000)
    lib.avbmode_rx(sim.m, bytes([0xFF, 0x00, 0x55]), 3, ms)
    nlog = sum(1 for _, s in sim.logs if 'wrong speed?' in s)
    lib.avbmode_rx(sim.m, bytes([0xFF, 0x00, 0x55]), 3, ms + 100)
    nlog2 = sum(1 for _, s in sim.logs if 'wrong speed?' in s)
    check('modem framing at wrong speed is logged once (rate-limited)',
          nlog == 1 and nlog2 == 1 and sim.mode() == 'MODEM', f'nlog={nlog} nlog2={nlog2} {sim.mode()}')
    # AVBMODEM.BAS: POKE / BASIC MODE before the speed prompt, then MODEM n
    bas = open(os.path.join(ROOT, 'coco', 'basic', 'AVBMODEM.BAS')).read().splitlines()
    def first_lineno(pred):
        for ln in bas:
            if pred(ln):
                try: return int(ln.split()[0])
                except ValueError: return 0
        return 0
    n_cpu = first_lineno(lambda s: 'POKE 65496,0' in s)
    n_poke = first_lineno(lambda s: 'POKE 150,1' in s)
    n_basic = first_lineno(lambda s: 'PRINT #-2,"BASIC MODE"' in s)
    n_input = first_lineno(lambda s: 'INPUT' in s)
    n_modem = first_lineno(lambda s: 'PRINT #-2,"MODEM' in s)
    check('AVBMODEM sends BASIC MODE (after 9600 poke, normal CPU) before INPUT and MODEM n',
          0 < n_cpu <= n_poke <= n_basic < n_input < n_modem,
          f'cpu={n_cpu} poke={n_poke} basic={n_basic} input={n_input} modem={n_modem}')
    n_basic2 = 0
    for ln in bas:
        if 'PRINT #-2,"BASIC MODE"' in ln:
            try:
                n = int(ln.split()[0])
            except ValueError:
                continue
            if n >= n_input:
                n_basic2 = n
                break
    n_poke2 = 0
    for ln in bas:
        if 'POKE 150,1' in ln:
            try:
                n = int(ln.split()[0])
            except ValueError:
                continue
            if n >= n_input:
                n_poke2 = n
                break
    check('AVBMODEM re-pokes 9600 and sends BASIC MODE again after INPUT, before MODEM n',
          n_input <= n_poke2 <= n_basic2 < n_modem,
          f'input={n_input} poke2={n_poke2} basic2={n_basic2} modem={n_modem}')

    # REV-17d: once in modem, a short break + garbage (Ultimaterm init at 600 while
    # the UART is at 9600) must stay; USB detect / protocol 1.x must not steal the link.
    sim, b = scenario_basic(9600, lines=('BASIC MODE', 'MODEM 9600'))
    lib.avbmode_weak(sim.m, 1)
    ms = int(sim.now // 1000) + 20
    lib.avbmode_rx(sim.m, bytes([0xFF, 0x00, 0x00]), 3, ms)
    lib.avbmode_rx(sim.m, b'ATZ012345678', 12, ms + 10)
    for t in range(ms + 12, ms + 120, 2):
        lib.avbmode_tick(sim.m, t)
    stayed = sim.mode() == 'MODEM' and sim.baud == 9600
    # only care about logs after we entered modem at 9600
    after = []
    seen_modem = False
    for ts, s in sim.logs:
        if 'MODEM at 9600' in s: seen_modem = True; continue
        if seen_modem: after.append(s)
    bad = [s for s in after if 'USB detect' in s or 'FAST 38400' in s or 'protocol 1.x' in s or s.startswith('link: AUTO') or s.startswith('link: FAST')]
    nwrong = sum(1 for s in after if 'wrong speed?' in s)
    check('USB: 600-baud init strings (1 break + 12 bytes) stay in MODEM at 9600',
          stayed and not bad and nwrong >= 1,
          f'{sim.mode()} {sim.baud} bad={bad} nwrong={nwrong} after={after[-8:]}')
    # a 7E protocol-1.x-looking frame in modem must not lock FAST
    ms = ms + 130
    proto_frame = bytes([0x7E, 0x02, 0x01, 0xFC, 0x7E])  # short VERSION-like
    lib.avbmode_rx(sim.m, proto_frame, len(proto_frame), ms)
    for t in range(ms + 2, ms + 40, 2):
        lib.avbmode_tick(sim.m, t)
    check('protocol 1.x-looking bytes in modem do not enter FAST',
          sim.mode() == 'MODEM' and sim.baud == 9600, f'{sim.mode()} {sim.baud} {sim.modes[-4:]}')
    # a 13 ms 4-break burst (one 600-baud letter) stays; hint is logged (fresh sim so the 2 s rate-limit is clear)
    sim, b = scenario_basic(9600, lines=('BASIC MODE', 'MODEM 9600'))
    ms = int(sim.now // 1000) + 20
    for i in range(4):
        lib.avbmode_rx(sim.m, bytes([0xFF, 0x00, 0x00]), 3, ms + i * 3)
    for t in range(ms + 13, ms + 80, 2):
        lib.avbmode_tick(sim.m, t)
    hint = any('looks like 600 baud' in s and 'wrong speed?' in s for _, s in sim.logs)
    check('600-looking break burst in modem at 9600 stays and logs a hint',
          sim.mode() == 'MODEM' and sim.baud == 9600 and hint,
          f'{sim.mode()} {sim.baud} hint={hint} {[s for _, s in sim.logs[-8:]]}')
    # a short lone BREAK has not yet been held long enough: still modem
    sim, b = scenario_basic(9600, lines=('BASIC MODE', 'MODEM 9600'))
    ms = int(sim.now // 1000) + 20
    lib.avbmode_rx(sim.m, bytes([0xFF, 0x00, 0x00]), 3, ms)
    for t in range(ms + 2, ms + 25, 2):  # < MODEM_HELLO_BREAK_MS (40)
        lib.avbmode_tick(sim.m, t)
    check('short lone BREAK (<40 ms) stays in MODEM',
          sim.mode() == 'MODEM' and sim.baud == 9600, f'{sim.mode()} {sim.baud}')
    # the same lone BREAK, after 40 ms of quiet, is the CoCoWar hello
    for t in range(ms + 26, ms + 80, 2):
        lib.avbmode_tick(sim.m, t)
    check('lone BREAK held 40 ms in MODEM -> FAST (ML hello)',
          sim.mode() == 'FAST' and sim.baud == 38400,
          f'{sim.mode()} {sim.baud} {[s for _, s in sim.logs[-6:]]}')
    # REV-17e: clean bytes in modem log "modem: rx at N" once per 2 s
    sim, b = scenario_basic(9600, lines=('BASIC MODE', 'MODEM 9600'))
    ms = int(sim.now // 1000) + 20
    lib.avbmode_rx(sim.m, b'AT\r', 3, ms)
    nrx = sum(1 for _, s in sim.logs if 'modem: rx at 9600' in s)
    lib.avbmode_rx(sim.m, b'AT\r', 3, ms + 100)
    nrx2 = sum(1 for _, s in sim.logs if 'modem: rx at 9600' in s)
    lib.avbmode_rx(sim.m, b'A', 1, ms + 2100)
    nrx3 = sum(1 for _, s in sim.logs if 'modem: rx at 9600' in s)
    check('clean bytes in modem log rx at 9600 once per 2 s',
          sim.mode() == 'MODEM' and sim.baud == 9600 and nrx == 1 and nrx2 == 1 and nrx3 == 2,
          f'{sim.mode()} {sim.baud} nrx={nrx} nrx2={nrx2} nrx3={nrx3}')
    # AVBMODEM / docs: Ultimaterm 4 bit-banger tops out at 2400; Twilight Term for 9600
    text = open(os.path.join(ROOT, 'docs', 'MODEM.md')).read()
    check('MODEM.md: Ultimaterm bit-banger limited to 2400, Twilight Term for 9600 (confirmed 2026-11-29)',
          'Ultimaterm' in text and '2400' in text and 'Twilight Term' in text and '29 Nov 2026' in text
          and 'confirmed' in text.lower(),
          'docs/MODEM.md missing Ultimaterm/Twilight confirmation')
    check('AVBMODEM on-screen: Ultimaterm 2400 / Twilight for 9600',
          any('ULTIMATERM' in s and '2400' in s for s in bas) and any('TWILIGHT' in s for s in bas),
          'AVBMODEM.BAS missing the terminal-speed notes')


def proto_cmd_log_tests():
    """AUTO: unframed shorts are ignored (rate-limited log); a 7E frame still enters FAST."""
    def burst(raw, t0=10000):
        sim = Sim()
        lib.avbmode_rx(sim.m, bytes(raw), len(raw), t0)
        lib.avbmode_tick(sim.m, t0 + 20)
        logs = [s for _, s in sim.logs]
        return sim, logs

    sim, logs = burst([0x81])
    check('AUTO compact SFX 1 is ignored: stays AUTO, no SFX, logs the opcode',
          sim.mode() == 'AUTO' and not sim.proto.cmds
          and any('AUTO ignored protocol 1.x short, opcode 81 (SFX 1)' in s for s in logs),
          f'{sim.mode()} {sim.proto.cmds} {logs}')
    sim, logs = burst([0x01, 0x05])
    check('AUTO short 01 n is ignored: stays AUTO, logs opcode 01 and SFX 5',
          sim.mode() == 'AUTO' and not sim.proto.cmds
          and any('AUTO ignored protocol 1.x short, opcode 01 (SFX 5)' in s for s in logs),
          f'{sim.mode()} {logs}')
    # rate-limit: a second short 100 ms later is not logged; 2.1 s later is
    sim = Sim()
    lib.avbmode_rx(sim.m, bytes([0x81]), 1, 10000); lib.avbmode_tick(sim.m, 10020)
    lib.avbmode_rx(sim.m, bytes([0x82]), 1, 10100); lib.avbmode_tick(sim.m, 10120)
    n1 = sum('AUTO ignored' in s for _, s in sim.logs)
    lib.avbmode_rx(sim.m, bytes([0x83]), 1, 12150); lib.avbmode_tick(sim.m, 12170)
    n2 = sum('AUTO ignored' in s for _, s in sim.logs)
    check('ignored AUTO short log is once per 2 s', n1 == 1 and n2 == 2, f'n1={n1} n2={n2}')
    fr = frame(0x1F, bytes([0]))
    sim, logs = burst(fr)
    check('AUTO 7E frame 1F still enters FAST and logs "frame 1F"',
          sim.mode() == 'FAST' and any('frame 1F' in s and 'protocol 1.x command' in s for s in logs),
          logs)
    sim, logs = burst([0x0A])
    check('AUTO bare stop-all short is ignored (only 7E frames from AUTO)',
          sim.mode() == 'AUTO' and not sim.proto.cmds
          and any('AUTO ignored protocol 1.x short, opcode 0A' in s for s in logs),
          f'{sim.mode()} {logs}')


def auto_9600_usb_batch_tests():
    """Field test 29 Nov 2026, 14:16:51 EST: 9600 'BASIC MODE' read at 38400 as a USB batch
    (PL2303 dropped the framing flags) must enter BASIC 9600 with no SFX played."""
    from uartsim import Line, send_byte, pl011_decode
    line = Line(1); t = 1000.0
    for ch in 'BASIC MODE\r':
        t = send_byte(line, t, ord(ch), 9600, stop_bits=2)
    ev = pl011_decode(line, 38400, 0, t + 3000)
    # flags dropped: only the clean 80/F8-family bytes are delivered, as one URB
    clean = bytes(d for _, d, k in ev if k == 0)
    check('the 38400 alias of 9600 BASIC MODE is a USB-sized 80/F8 burst (>4 bytes, all alias family)',
          len(clean) > 4 and all(d >= 0x78 and (d & 7) == 0 for d in clean),
          clean.hex())

    sim = Sim(usb='exact')            # weak / USB adapter rules, 50 ms was the old window
    sim.run(260)                      # first READY pulse is at 250 ms (last_pulse starts at 0)
    check('USB sim is in AUTO and has pulsed READY',
          sim.mode() == 'AUTO' and sim.baud == 38400 and len(sim.pulses) >= 1,
          f'{sim.mode()} {sim.baud} pulses={len(sim.pulses)}')
    pulse_ms = int(sim.pulses[-1] // 1000)
    rx_ms = int(sim.now // 1000)          # do not rewind; ~50 ms after the first pulse, inside the 100 ms USB window
    lib.avbmode_rx(sim.m, clean, len(clean), rx_ms)
    lib.avbmode_tick(sim.m, rx_ms + 20)
    sim.now = (rx_ms + 20) * 1000
    logs = [s for _, s in sim.logs]
    sfx = [c for c in sim.proto.cmds if c[0] == 'sfx']
    check('USB-batched 9600 BASIC MODE at 38400 enters BASIC 9600 (9600 character after READY pulse)',
          sim.mode() == 'BASIC' and sim.baud == 9600
          and any('BASIC 9600 (9600 character after READY pulse)' in s for s in logs),
          f'{sim.mode()} {sim.baud} {logs}')
    check('USB-batched 9600 BASIC MODE plays no SFX (the 14:16:51 YES path is closed)',
          not sfx and not any('FAST' in s and 'protocol 1.x' in s for s in logs),
          f'cmds={sim.proto.cmds} logs={logs}')
    # after the baud switch, the hello line itself is taken
    b = Basic(['BASIC MODE'], 9600, start_ms=rx_ms + 40)
    sim.run(rx_ms + 400, [b])
    check('after the batched detect, BASIC MODE at 9600 is accepted (hello / sticky 9600)',
          sim.mode() == 'BASIC' and sim.baud == 9600
          and any('BASIC MODE at 9600' in s for _, s in sim.logs),
          f'{sim.mode()} {sim.baud} {[s for _, s in sim.logs if "BASIC" in s][-6:]}')


def startup_same_line_tests():
    """9600 sample programs: poke and BASIC MODE on the same line, a CoCo title, a second BASIC MODE, AVBRX after that."""
    import glob, re
    d = os.path.join(ROOT, 'coco', 'basic')
    # AVBHELLO, PLAYDEMO and SOUND use 600. These MIRROR utilities use an already
    # active serial link, so a 9600 POKE would break their calling convention.
    skip = {'SOUND.BAS', 'PLAYDEMO.BAS', 'AVBHELLO.BAS', 'AVBMENU.BAS', 'HUD.BAS', 'AVBTYPE.BAS', 'PRISM.BAS', 'PAIR.BAS'}
    # Programs that needed the split fixed (and AVBMODEM, already correct)
    expect = sorted(p for p in os.listdir(d) if p.endswith('.BAS') and p not in skip)
    for name in expect:
        text = open(os.path.join(d, name)).read()
        numbered = []
        for raw in text.splitlines():
            m = re.match(r'^(\d+)\s*(.*)$', raw)
            if m:
                numbered.append((int(m.group(1)), m.group(2)))
        modes = [(n, s) for n, s in numbered if 'BASIC MODE' in s]
        pokes = [(n, s) for n, s in numbered if re.search(r'POKE\s+150,\s*[17]\b', s)]
        check(f'{name}: at least two BASIC MODE lines (hello, then a second after the title)',
              len(modes) >= 2, f'{len(modes)} in {name}')
        check(f'{name}: every 9600 poke line also sends BASIC MODE (same line, both IF branches if any)',
              pokes and all('BASIC MODE' in s for _, s in pokes),
              [s for _, s in pokes] or 'no 9600 poke')
        # title on the CoCo before the second BASIC MODE
        first_title = next((n for n, s in numbered if re.search(r'CLS:PRINT\s+"', s) or (s.startswith('PRINT "') and 'BASIC MODE' not in s and '#-2' not in s)), None)
        second_mode = modes[1][0] if len(modes) >= 2 else None
        check(f'{name}: a CLS/PRINT title appears at or before the second BASIC MODE',
              first_title is not None and second_mode is not None and first_title <= second_mode,
              f'title line {first_title}, second MODE {second_mode}')
        gosub = next((n for n, s in numbered if 'GOSUB 1000' in s), None)
        if gosub is not None:
            check(f'{name}: AVBRX poke loop (GOSUB 1000) is after the title and the second BASIC MODE',
                  first_title is not None and second_mode is not None and first_title <= second_mode < gosub,
                  f'title {first_title}, MODE {second_mode}, GOSUB {gosub}')
    tones = open(os.path.join(d, 'SOUND.BAS')).read()
    check('SOUND demo: printer speed, quit stops both', tones.startswith('10 PRINT #-2,"BASIC MODE"')
          and 'POKE' not in tones and 'THEN GOSUB 500:END' in tones
          and '500 PRINT #-2,"STOP SOUND"' in tones and '510 PRINT #-2,"STOP PLAY"' in tones)
    for cmd in re.findall(r'PRINT #-2,"([^"]+)"',tones):
        c, payload, flags = parse(cmd)
        check('SOUND demo: '+cmd, c==1 and not flags and payload and payload[2]==(0x36 if 'PLAY' in cmd else 0x37)
              if cmd!='BASIC MODE' else c==1)
    demo = open(os.path.join(d, 'PLAYDEMO.BAS')).read()
    check('PLAYDEMO: normal printer speed, no UART changes, explicit stop',
          demo.startswith('10 PRINT #-2,"BASIC MODE"') and 'POKE' not in demo
          and demo.strip().endswith('PRINT #-2,"STOP PLAY"'))
    for cmd in ('PLAY T4O2L4CDEFGABO3C', 'PLAY LOOP 2,32,O1L2CGEC', 'STOP PLAY 2'):
        c, payload, flags = parse(cmd)
        check(cmd, c == 1 and not flags and payload == frame(0x36, cmd.replace(' ', '').replace('STOPPLAY','PLAYSTOP')[4:].encode()))
    for cmd, args in [('SOUND 1,255',[1,255,255,128,1]),('sound 255, 1, 0,255,8',[255,1,0,255,8]),
                      ('SOUND 90,15,120',[90,15,120,128,1]),('STOP SOUND',[0]),('STOP SOUND 3',[3])]:
        c, payload, flags = parse(cmd)
        check(cmd, c == 1 and not flags and payload == frame(0x37,bytes(args)))
    for arg in ('','0,1','1,0','256,1','1,2,','1,-1','1,2,3,4,0','1,2,3,4,9','1,2,3,4,5,6','1,1:STOP'):
        c, payload, flags = parse('SOUND '+arg)
        check('reject SOUND '+arg, not payload and flags)
    # AVBHELLO is 600 baud: no 9600 poke, a single BASIC MODE is fine
    hello = open(os.path.join(d, 'AVBHELLO.BAS')).read()
    check('AVBHELLO stays 600 baud with a single BASIC MODE and no 9600 poke',
          hello.count('BASIC MODE') == 1 and 'POKE 150,1' not in hello and 'POKE 150,7' not in hello)




def demo_key_wait_tests():
    """AVBVIDEO, AVBSPRIT and AVBGET wait for a key before RESET so the HDMI scene stays visible.

    The prompt is on its own line so it is not reprinted each INKEY$ poll.
    """
    import re
    d = os.path.join(ROOT, 'coco', 'basic')
    # last visible work just before the wait: COMMIT (still), MOVE (sprites), or a CoCo PRINT (GET)
    after = {
        'AVBVIDEO': lambda n, s: 'COMMIT' in s and 'PRINT #-2' in s,
        'AVBSPRIT': lambda n, s: 'MOVE' in s and 'PRINT #-2' in s,
        'AVBGET':   lambda n, s: s.startswith('PRINT "') and '#-2' not in s and 'PRESS A KEY' not in s,
    }
    for name, is_work in after.items():
        numbered = []
        for raw in open(os.path.join(d, name + '.BAS')):
            m = re.match(r'^(\d+)\s*(.*)$', raw.rstrip('\n'))
            if m:
                numbered.append((int(m.group(1)), m.group(2)))
        work = max((n for n, s in numbered if is_work(n, s)), default=None)
        reset = next((n for n, s in numbered if 'PRINT #-2' in s and 'RESET' in s), None)
        prompt = next((n for n, s in numbered if 'PRINT "PRESS A KEY"' in s), None)
        wait = next((n for n, s in numbered if 'INKEY$' in s and 'THEN' in s), None)
        check(f'{name} has a key wait and RESET after its last visible work',
              work is not None and prompt is not None and wait is not None and reset is not None,
              f'work={work} prompt={prompt} wait={wait} RESET={reset}')
        check(f'{name} key wait is between the last visible work and RESET',
              work < prompt < wait < reset,
              f'work={work} prompt={prompt} wait={wait} RESET={reset}')
        prompt_src = next(s for n, s in numbered if n == prompt)
        wait_src = next(s for n, s in numbered if n == wait)
        check(f'{name} prompt is on its own line (not reprinted each poll)',
              prompt_src.strip() == 'PRINT "PRESS A KEY"' and 'INKEY$' not in prompt_src,
              prompt_src)
        check(f'{name} polls INKEY$ until a key, then falls through to RESET',
              wait_src.replace(' ', '') == 'A$=INKEY$:IFA$=""THEN%d' % wait,
              wait_src)
        reset_src = next(s for n, s in numbered if n == reset)
        check(f'{name} still sends RESET and restores 600 on the way out',
              'PRINT #-2,"RESET"' in reset_src and 'POKE 150,87' in reset_src,
              reset_src)


def avbrx_listen_tests():
    """After PRINT #-2 of a question, the first USR0 must be USR0(0): AVBRX only listens then."""
    import glob, re
    d = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'coco', 'basic')
    for path in sorted(glob.glob(os.path.join(d, '*.BAS'))):
        name = os.path.basename(path)
        lines = []
        for raw in open(path):
            m = re.match(r'^(\d+)\s*(.*)$', raw.rstrip('\n'))
            if m:
                lines.append((int(m.group(1)), m.group(2)))
        def is_serial_print(s):
            # Ignore a screen PRINT that only mentions the text PRINT #-2 (BREAK hints).
            stripped = re.sub(r'"[^"]*"', '""', s)
            return re.search(r'(?:^|:)\s*PRINT\s*#-2\s*,', stripped) is not None
        for i, (n, s) in enumerate(lines):
            if not is_serial_print(s) and 'GOSUB 8000' not in s:
                continue
            # This line starts a listen (a serial PRINT, or the shared retry GOSUB 8000
            # which itself does PRINT #-2,C$:V=USR0(0)). Later USR0(k) read that answer
            # until the next listen.
            chunk = s
            for _, s2 in lines[i + 1:]:
                if is_serial_print(s2) or 'GOSUB 8000' in s2:
                    break
                chunk += '\n' + s2
            usrs = re.findall(r'USR0\s*\(\s*(\d+)\s*\)', chunk)
            if not usrs:
                continue
            # GOSUB 8000 listens inside the subroutine (PRINT #-2,C$:V=USR0(0));
            # the caller's next USR0 is often USR0(1) for later words.
            if 'GOSUB 8000' in s and not is_serial_print(s):
                continue
            if name in ('AVBMENU.BAS','HUD.BAS'):
                # MIRROR already fetched the reply. Word zero is status.
                check(f'{name} line {n}: first data word', usrs[0] == '1', str(usrs))
                continue
            check(f'{name} line {n}: first USR0 after PRINT #-2 is USR0(0) (listens)',
                  usrs[0] == '0', f'USR0 sequence {usrs[:6]}')


def demo_tests():
    """every PRINT #-2 line in the coco/basic demos must parse cleanly (K$ is tried as 1 and 9)"""
    import glob, re
    d = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'coco', 'basic')
    for f in sorted(glob.glob(os.path.join(d, '*.BAS'))):
        in_printer = False
        for line in open(f):
            # Only real PRINT #-2 statements, not the words inside a CoCo PRINT "..."
            for m in re.finditer(r'(?:^\d+\s*|:)\s*PRINT #-2,(.*)', line.rstrip()):
                stmt = re.match(r'(?:"[^"]*"|[^":])*', m.group(1)).group(0)   # up to the first ':' outside quotes
                if os.path.basename(f)=='AVBMENU.BAS' and stmt in ('Q$', 'Q$;I', 'C$;V'):
                    for prefix in re.findall(stmt[0]+r'\$="([^"]+)"', open(f).read()):
                        actual=prefix+(' 4 ' if ';' in stmt else '')
                        n, _, flags=parse(actual)
                        check('AVBMENU.BAS '+actual, n and not flags & 4, str(flags))
                    continue
                if re.fullmatch(r'\s*[A-JL-Z]\$\s*', stmt):
                    continue   # a string read from DATA (AVBBANK's MIDI lines): tools/test_sfbank.py parses those
                for k in '19':   # K$ = a key; a number variable prints as " 44 " (or " 4 ": HS I is 1-10) like BASIC
                    for num in (' 44 ', ' 4 '):
                        text = ''.join(p.strip('"') if p.startswith('"') else k if p == 'K$' else 'COIN' if p.startswith('E$') else num
                                       for p in re.findall(r'"[^"]*"|E\$(?:\(VAL\(K\$\)\))?|K\$|\b[A-Z]\b', stmt))   # E$ = a named sfxlib effect (DATA)
                        if not text.strip():
                            break
                        if in_printer:
                            if text.upper().replace(' ', '') == 'AT+EXIT':
                                in_printer = False
                            break
                        c, b, fl = parse(text)
                        if fl & 64:
                            in_printer = True
                        if not (fl & 4) and (b or fl & (3 | 32 | 64 | 128 | 256)):
                            break
                    else:
                        # both num substitutions failed; 'text' and 'fl' from the last try
                        if text.strip() and not in_printer and text.upper().replace(' ', '') != 'AT+EXIT':
                            check(f'{os.path.basename(f)}: "{text}"', False, f'{b.hex()} flags {fl}')
                        if 'K$' not in m.group(1):
                            break
                        continue
                    if not text.strip() or in_printer or text.upper().replace(' ', '') == 'AT+EXIT':
                        if 'K$' not in m.group(1):
                            break
                        continue
                    check(f'{os.path.basename(f)}: "{text}"', not (fl & 4) and (b or fl & (3 | 32 | 64 | 128 | 256)), f'{b.hex()} flags {fl}')
                    if 'K$' not in m.group(1):
                        break

if __name__ == '__main__':
    parser_tests()
    demo_tests()
    avbrx_listen_tests()
    startup_same_line_tests()
    demo_key_wait_tests()
    proto_cmd_log_tests()
    auto_9600_usb_batch_tests()
    basic_tests()
    modem_link_tests()
    ml_tests()
    switch_tests()
    usb_tests()
    print('ALL PASS' if not FAILS else f'{len(FAILS)} FAILED: {FAILS}')
    sys.exit(1 if FAILS else 0)

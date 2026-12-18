#!/usr/bin/env python3
"""test_cocomp3.py - AV_Banger 1.3 CoCoMp3 (DY-SV5W) compatibility tests (GPL-2.0-or-later). No sound.

Builds src/avbmode.c + src/dy.c as one shared library and checks:
  * DY and DFPlayer frame checks (checksums, strict command/length table);
  * the DY engine with a fake music player: reply bytes, card scan order, folders, path play
    (* for '.', wildcards, case), numbered fallback (music/NNN), cycle modes 0-7, cycle times,
    interlude with resume position, combination play, volume, select, DFPlayer mapping;
  * a bit-level co-simulation (tools/uartsim.py, the PL011 model of tools/test_basic.py) of a
    CoCo running the documented CoCoMp3 library behaviour: frames bit-banged at 9615 baud,
    replies read with the CoCoMp3 board's polarity (idle 0, start bit 1, data inverted), the
    256-poll receive timeout, 19 retries on a bad checksum, and "first two bytes zero" =
    not connected. COCOMP3_TEST (01, 09, 0C) must return 0 from a cold AUTO link, from BASIC
    600/9600 and from FAST; BASIC/FAST detection must still work with CoCoMp3 enabled.

  python3 tools/test_cocomp3.py [-v]
"""
import ctypes as C, os, random, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from uartsim import Line, send_byte, pl011_decode, parmrk
import test_basic as TB          # Sim / Basic / ML / Proto models (its own tests do not run on import)

VERBOSE = '-v' in sys.argv
FAILS = []
def check(name, ok, info=''):
    print(f"{'PASS' if ok else 'FAIL'}  {name}  {info}")
    if not ok: FAILS.append(name)

def build():
    out = os.path.join(tempfile.mkdtemp(prefix='avbdy-'), 'libavbdy.so')
    subprocess.check_call(['gcc', '-shared', '-fPIC', '-O1', '-Wall', '-Wextra', '-Werror', '-std=gnu11',
                           '-I', os.path.join(ROOT, 'src'), os.path.join(ROOT, 'src', 'avbmode.c'),
                           os.path.join(ROOT, 'src', 'dy.c'), '-o', out])
    return C.CDLL(out)
lib = build()
# avbmode (same prototypes as test_basic) + 1.3 additions
for k, v in vars(TB.lib).items(): pass
lib.avbmode_init.argtypes = [C.c_void_p, C.POINTER(TB.Ops), C.c_void_p, C.c_uint32]
lib.avbmode_rx.argtypes = [C.c_void_p, C.c_char_p, C.c_uint, C.c_uint32]
lib.avbmode_tick.argtypes = [C.c_void_p, C.c_uint32]; lib.avbmode_tick.restype = C.c_uint
lib.avbmode_config.argtypes = [C.c_void_p, C.c_uint, C.c_uint, C.c_uint]
for f in ('avbmode_mode', 'avbmode_baud', 'avbmode_break'): getattr(lib, f).argtypes = [C.c_void_p]
FRAME = C.CFUNCTYPE(None, C.c_void_p, C.POINTER(C.c_uint8), C.c_uint)
MODECB = C.CFUNCTYPE(None, C.c_void_p, C.c_int)
class DyOps(C.Structure):
    _fields_ = [('frame', FRAME), ('dfplayer', FRAME), ('mode', MODECB)]
lib.avbmode_dy.argtypes = [C.c_void_p, C.POINTER(DyOps), C.c_int, C.c_uint, C.c_int, C.c_int]
HOOKF = C.CFUNCTYPE(None, C.c_void_p, C.c_int)     # ev 1 = RESET line, 2 = new BASIC session
lib.avbmode_event_hook.argtypes = [C.c_void_p, HOOKF, C.c_void_p]
lib.avbdy_frame_ok.argtypes = [C.c_char_p, C.c_uint, C.c_int]
lib.avbdfp_frame_ok.argtypes = [C.c_char_p, C.c_uint]
TB.lib = lib                      # TB.Sim drives this library
TB.MODES.append('COCOMP3')

# dy engine
PLAY = C.CFUNCTYPE(None, C.c_void_p, C.c_char_p, C.c_uint, C.c_int, C.c_uint32)
VOIDF = C.CFUNCTYPE(None, C.c_void_p)
INTF = C.CFUNCTYPE(C.c_int, C.c_void_p)
U32F = C.CFUNCTYPE(C.c_uint32, C.c_void_p)
VOLF = C.CFUNCTYPE(None, C.c_void_p, C.c_uint)
REPLYF = C.CFUNCTYPE(None, C.c_void_p, C.POINTER(C.c_uint8), C.c_uint)
LOGF = C.CFUNCTYPE(None, C.c_void_p, C.c_char_p)
TPATHF = C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_uint, C.c_void_p, C.c_uint)
UINTF = C.CFUNCTYPE(C.c_uint, C.c_void_p)
class Backend(C.Structure):
    _fields_ = [('play', PLAY), ('stop', VOIDF), ('pause', VOIDF), ('resume', VOIDF), ('state', INTF),
                ('pos_ms', U32F), ('ended', U32F), ('volume', VOLF), ('reply', REPLYF), ('log', LOGF),
                ('track_path', TPATHF), ('tag', UINTF)]
lib.dy_new.argtypes = [C.POINTER(Backend), C.c_void_p]; lib.dy_new.restype = C.c_void_p
lib.dy_scan.argtypes = [C.c_char_p, C.POINTER(Backend), C.c_void_p]; lib.dy_scan.restype = C.c_void_p
lib.dy_set_lib.argtypes = [C.c_void_p, C.c_void_p]
for f in ('dy_frame', 'dy_dfplayer'): getattr(lib, f).argtypes = [C.c_void_p, C.c_char_p, C.c_uint]
for f in ('dy_tick', 'dy_reset', 'dy_free'): getattr(lib, f).argtypes = [C.c_void_p]
for f in ('dy_count', 'dy_folders', 'dy_current', 'dy_mode', 'dy_volume', 'dy_eq', 'dy_interlude', 'dy_online'):
    getattr(lib, f).argtypes = [C.c_void_p]
lib.dy_file.argtypes = [C.c_void_p, C.c_uint]; lib.dy_file.restype = C.c_char_p
lib.dy_resolve.argtypes = [C.c_void_p, C.c_char_p]

def dyf(cmd, data=b''):
    f = bytes([0xAA, cmd, len(data)]) + bytes(data)
    return f + bytes([sum(f) & 0xFF])
def dfp(cmd, p=0, fb=0, cs=True):
    b = bytes([0x7E, 0xFF, 0x06, cmd, fb, p >> 8, p & 0xFF])
    s = (0x10000 - sum(b[1:7])) & 0xFFFF
    return b + (bytes([s >> 8, s & 0xFF]) if cs else b'') + b'\xef'

class Player:
    """fake music stream + DY engine around it"""
    def __init__(self, root, fallback=None):
        self.state = 0; self.path = None; self.tag = 0; self.start = 0; self.ended = 0; self.plays = []
        self.vol = None; self.replies = []; self.logs = []; self.pos = 0; self.fallback = fallback or []
        self.be = Backend(PLAY(self._play), VOIDF(self._stop), VOIDF(self._pause), VOIDF(self._resume), INTF(lambda c: self.state),
                          U32F(lambda c: self.pos), U32F(lambda c: self.ended), VOLF(self._vol), REPLYF(self._reply),
                          LOGF(lambda c, m: self.logs.append(m.decode())), TPATHF(self._tpath), UINTF(lambda c: self.tag))
        self.d = lib.dy_new(C.byref(self.be), None)
        self.root = root
        self.rescan()
    def rescan(self): lib.dy_set_lib(self.d, lib.dy_scan(self.root.encode() if self.root else None, C.byref(self.be), None))
    def _play(self, c, path, tag, loop, start):
        self.state = 1; self.path = path.decode(); self.tag = tag; self.start = start; self.plays.append((tag, start))
    def _stop(self, c): self.state = 0
    def _pause(self, c):
        if self.state == 1: self.state = 2
    def _resume(self, c):
        if self.state == 2: self.state = 1
    def _vol(self, c, v): self.vol = v
    def _reply(self, c, b, n): self.replies.append(bytes(b[:n]))
    def _tpath(self, c, t, out, n):
        if t > len(self.fallback): return -1
        p = self.fallback[t - 1].encode()[:n - 1]
        C.memmove(out, p + b'\0', len(p) + 1); return 0
    def send(self, f):
        self.replies = []; lib.dy_frame(self.d, f, len(f)); return b''.join(self.replies)
    def dsend(self, f):
        self.replies = []; lib.dy_dfplayer(self.d, f, len(f)); return b''.join(self.replies)
    def finish(self):                       # the current track reaches its end
        self.state = 0; self.ended += 1; lib.dy_tick(self.d)
    def cur(self): return lib.dy_current(self.d)
    def file(self, t): r = lib.dy_file(self.d, t); return r.decode() if r else None

def make_card(files):
    root = tempfile.mkdtemp(prefix='sbcard-')
    for f in files:
        p = os.path.join(root, f); os.makedirs(os.path.dirname(p), exist_ok=True); open(p, 'wb').close()
    return root

# ------------------------------------------------------------------ frames
def frame_tests():
    for f in (dyf(1), dyf(9), dyf(0x0C), dyf(7, b'\x00\x0c'), dyf(8, b'\x01/FOLDER02/00001*MP3'), dyf(0x16, b'\x01\x00\x14'),
              dyf(0x1B, b'\x00\x0a\x00\x19'), dyf(0x1F, b'\x00\x05'), dyf(0x13, b'\x14')):
        check(f'DY frame {f.hex()} ok (strict)', lib.avbdy_frame_ok(f, len(f), 1) == 1)
    check('DY frame AA 01 00 AB = documented bytes', dyf(1) == bytes.fromhex('aa0100ab') and dyf(0x0c) == bytes.fromhex('aa0c00b6'))
    bad = bytearray(dyf(7, b'\x00\x0c')); bad[-1] ^= 1
    check('DY frame bad checksum refused', lib.avbdy_frame_ok(bytes(bad), len(bad), 0) == 0)
    check('DY frame wrong length for 07 refused (strict)', lib.avbdy_frame_ok(dyf(7, b'\x01'), 5, 1) == 0)
    check('DY frame unknown command 0x40: strict no, locked yes', lib.avbdy_frame_ok(dyf(0x40), 4, 1) == 0 and lib.avbdy_frame_ok(dyf(0x40), 4, 0) == 1)
    f = dfp(0x03, 5)
    check('DFPlayer frame 7E FF 06 03 00 00 05 FE F3 EF', f == bytes.fromhex('7eff06030000 05fef3ef'.replace(' ', '')) and lib.avbdfp_frame_ok(f, 10) == 1, f.hex())
    bad = bytearray(f); bad[8] ^= 1
    check('DFPlayer bad checksum refused', lib.avbdfp_frame_ok(bytes(bad), 10) == 0)
    check('DFPlayer 8-byte form (no checksum) accepted by the check', lib.avbdfp_frame_ok(dfp(0x0D, cs=False), 8) == 1)

# ------------------------------------------------------------------ engine
CARD = ['00001.mp3', '00002.MP3', 'b.wav', 'FOLDER01/00001.mp3', 'FOLDER01/00002.mp3', 'folder02/00001.MP3',
        'folder02/00002.mp3', 'folder02/00003.ogg', 'folder02/notes.txt', 'DY/00001.mp3', 'ZH/01.mp3', 'ZH/02.mp3',
        'empty/sub/deep.mp3', '.hidden.mp3', 'ADVERT/0001.mp3', '01/001.mp3', '01/002 song.mp3', 'MP3/0007.mp3']
def engine_tests():
    root = make_card(CARD)
    P = Player(root)
    order = [P.file(i) for i in range(1, lib.dy_count(P.d) + 1)]
    want = ['00001.mp3', '00002.MP3', 'b.wav', '01/001.mp3', '01/002 song.mp3', 'ADVERT/0001.mp3', 'DY/00001.mp3',
            'empty/sub/deep.mp3', 'FOLDER01/00001.mp3', 'FOLDER01/00002.mp3', 'folder02/00001.MP3', 'folder02/00002.mp3',
            'folder02/00003.ogg', 'MP3/0007.mp3', 'ZH/01.mp3', 'ZH/02.mp3']
    check('card order: root files by name, then folders by name (case-insensitive), depth first', order == want, f'{order}')
    check('folders with audio counted (root + 8)', lib.dy_folders(P.d) == 9, f'{lib.dy_folders(P.d)}')
    # queries: exact reply bytes
    check('01 stopped -> AA 01 01 00 AC', P.send(dyf(1)) == bytes.fromhex('aa010100ac'))
    check('09 online -> AA 09 01 02 B6 (SD)', P.send(dyf(9)) == bytes.fromhex('aa090102b6'))
    check('0A playing device -> AA 0A 01 01 B6', P.send(dyf(0x0A)) == bytes.fromhex('aa0a0101b6'))
    check('0C count 16 -> AA 0C 02 00 10 C8', P.send(dyf(0x0C)) == bytes.fromhex('aa0c020010c8'))
    check('0D after power-on -> track 1', P.send(dyf(0x0D)) == dyf(0x0D, b'\x00\x01')[:-1] + bytes([sum(dyf(0x0D, b'\x00\x01')[:-1]) & 0xFF]))
    check('control commands do not reply', P.send(dyf(4)) == b'' and P.send(dyf(0x13, b'\x10')) == b'')
    # play / pause / stop / track / select
    P.send(dyf(2)); check('02 play from power-on plays track 1', P.state == 1 and P.tag == 1 and P.path.endswith('/00001.mp3'))
    check('01 playing -> 01', P.send(dyf(1)) == bytes.fromhex('aa010101ad'))
    P.send(dyf(3)); check('03 pause, 01 -> 02', P.state == 2 and P.send(dyf(1)) == bytes.fromhex('aa010102ae'))
    P.send(dyf(2)); check('02 resumes a paused track', P.state == 1 and P.plays[-1] == (1, 0) and len(P.plays) == 1)
    P.send(dyf(7, b'\x00\x0b')); check('07 track 11 = folder02/00001.MP3', P.tag == 11 and P.path.endswith('folder02/00001.MP3'))
    check('0D -> 11', P.send(dyf(0x0D)) == bytes([0xAA, 0x0D, 2, 0, 11, (0xAA + 0x0D + 2 + 11) & 0xFF]))
    check('11 first track in this folder -> 11, 12 count -> 3',
          P.send(dyf(0x11)) == bytes([0xAA, 0x11, 2, 0, 11, (0xAA + 0x11 + 2 + 11) & 0xFF]) and
          P.send(dyf(0x12)) == bytes([0xAA, 0x12, 2, 0, 3, (0xAA + 0x12 + 2 + 3) & 0xFF]))
    n = len(P.plays); P.send(dyf(7, b'\x00\x63')); check('07 track 99 (not on the card) ignored', len(P.plays) == n)
    P.send(dyf(6)); check('06 next -> 12', P.tag == 12)
    P.send(dyf(5)); P.send(dyf(5)); check('05 previous twice -> 10', P.tag == 10)
    P.send(dyf(7, b'\x00\x10')); P.send(dyf(6)); check('06 next wraps 16 -> 1', P.tag == 1)
    P.send(dyf(5)); check('05 previous wraps 1 -> 16', P.tag == 16)
    P.send(dyf(4)); check('04 stop', P.state == 0)
    P.send(dyf(0x1F, b'\x00\x05')); check('1F select 5 without playing', P.state == 0 and P.cur() == 5)
    P.send(dyf(2)); check('02 then plays the selected track', P.state == 1 and P.tag == 5)
    P.send(dyf(0x0F)); check('0F next folder (01 -> ADVERT) plays its first track', P.tag == 6, f'{P.tag}')
    P.send(dyf(0x0E)); P.send(dyf(0x0E)); check('0E previous folder twice -> root, track 1', P.tag == 1, f'{P.tag}')
    P.send(dyf(0x0E)); check('0E wraps to the last folder (ZH)', P.tag == 15, f'{P.tag}')
    # paths
    def path(p): return dyf(8, b'\x01' + p.encode())
    for p, t in (('/FOLDER02/00001*MP3', 11), ('/folder01/00002*mp3', 10), ('/00002*MP3', 2), ('/DY/00001*MP3', 7),
                 ('/FOLDER02/00003*OGG', 13), ('/B*WAV', 3), ('/FOLD*01/00001*MP3', 9), ('/01/002 SONG*MP3', 5),
                 ('/ZH', 15), ('/EMPTY/SUB/DEEP*MP3', 8)):
        P.send(path(p)); check(f'08 path {p} -> track {t}', P.tag == t, f'{P.tag}')
    n = len(P.plays); P.send(path('/NOPE/00001*MP3')); check('08 missing path ignored', len(P.plays) == n)
    P.send(dyf(8, b'\x01/FOLDER02/00001.MP3')); check('08 path with a literal dot also works', P.tag == 11)
    check('resolve: * stands for . first (00001*MP3 is not 00001-x.mp3)', lib.dy_resolve(P.d, b'/00001*MP3') == 1)
    # volume
    P.send(dyf(0x13, b'\x0f')); check('13 volume 15 -> music bus 127', P.vol == 127 and lib.dy_volume(P.d) == 15)
    P.send(dyf(0x13, b'\x28')); check('13 volume 40 clamps to 30 -> 255', P.vol == 255 and lib.dy_volume(P.d) == 30)
    P.send(dyf(0x14)); check('14 volume up stays at 30', lib.dy_volume(P.d) == 30)
    P.send(dyf(0x15)); P.send(dyf(0x15)); check('15 volume down twice -> 28', lib.dy_volume(P.d) == 28 and P.vol == 28 * 255 // 30)
    P.send(dyf(0x1A, b'\x03')); check('1A EQ 3 stored (not applied)', lib.dy_eq(P.d) == 3)
    P.send(dyf(0x0B, b'\x01')); check('0B switch device: no reply, no change', P.send(dyf(9)) == bytes.fromhex('aa090102b6'))

def cycle_tests():
    root = make_card(['a/1.mp3', 'a/2.mp3', 'a/3.mp3', 'b/1.mp3', 'b/2.mp3'])
    def run(mode, start, ends, times=0):
        P = Player(root); P.send(dyf(0x18, bytes([mode])))
        if times: P.send(dyf(0x19, bytes([times >> 8, times & 0xFF])))
        P.send(dyf(7, bytes([0, start]))); seq = [P.tag]
        for _ in range(ends):
            P.finish(); seq.append(P.tag if P.state == 1 else 0)
        return seq
    check('mode 2 (power-on default): single stop', run(2, 1, 2) == [1, 0, 0])
    P = Player(root); check('power-on cycle mode is 2', lib.dy_mode(P.d) == 2)
    check('mode 0: all tracks, repeat', run(0, 4, 3) == [4, 5, 1, 2])
    check('mode 1: repeat one', run(1, 2, 3) == [2, 2, 2, 2])
    check('mode 4: folder repeat', run(4, 2, 3) == [2, 3, 1, 2])
    check('mode 6: folder in order then stop', run(6, 2, 3) == [2, 3, 0, 0])
    check('mode 7: all in order then stop', run(7, 4, 2) == [4, 5, 0])
    s = run(3, 1, 20); check('mode 3: random, never the same twice in a row', all(1 <= t <= 5 for t in s) and all(a != b for a, b in zip(s, s[1:])), f'{s}')
    s = run(5, 4, 10); check('mode 5: random inside the folder', all(t in (4, 5) for t in s), f'{s}')
    check('19 cycle times 3 in mode 1: plays 3 times then stops', run(1, 2, 4, times=3) == [2, 2, 2, 0, 0])
    check('19 cycle times 2 in mode 4: two passes of the folder', run(4, 4, 4, times=2) == [4, 5, 4, 5, 0])
    # a 1.x stream track ending (not ours) does not advance the CoCoMp3 playlist
    P = Player(root); P.send(dyf(0x18, b'\x00')); P.send(dyf(7, b'\x00\x01')); P.tag = 200; n = len(P.plays); P.finish()
    check('a protocol 1.x stream track that ends is not a CoCoMp3 track end', len(P.plays) == n)

def interlude_tests():
    root = make_card(['01.mp3', '02.mp3', '03.mp3', 'ADS/a.mp3', 'ADS/b.mp3'])
    P = Player(root); P.send(dyf(7, b'\x00\x02')); P.pos = 61234
    P.send(dyf(0x16, b'\x01\x00\x03')); check('16 interlude track 3 interrupts track 2', P.tag == 3 and lib.dy_interlude(P.d) == 1)
    P.finish(); check('after the interlude, track 2 resumes at its position', P.tag == 2 and P.start == 61234 and P.state == 1, f'{P.plays}')
    P.pos = 5000; P.send(dyf(0x17, b'\x01/ADS/*MP3')); check('17 path interlude /ADS/*MP3 plays a.mp3', P.tag == 4)
    P.finish(); check('... then b.mp3', P.tag == 5)
    P.finish(); check('... then back to track 2 at 5000 ms', P.tag == 2 and P.start == 5000)
    P.send(dyf(0x16, b'\x01\x00\x01')); P.send(dyf(0x10)); check('10 ends an interlude at once', P.tag == 2 and lib.dy_interlude(P.d) == 0)
    P.send(dyf(0x10)); check('10 with no interlude: stop playing', P.state == 0)
    P.send(dyf(0x16, b'\x01\x00\x01')); P.finish(); check('interlude from stopped: stays stopped afterwards', P.state == 0 and P.cur() == 2, f'{P.cur()}')
    P.send(dyf(7, b'\x00\x02')); P.send(dyf(3)); P.pos = 777; P.send(dyf(0x16, b'\x01\x00\x01')); P.finish()
    check('interlude while paused: back at the position, paused again once playing', P.tag == 2 and P.start == 777)
    lib.dy_tick(P.d); check('... paused', P.state == 2)
    # combination play
    P = Player(make_card(['1.mp3', '2.mp3', '3.mp3', '4.mp3', 'ZH/01.mp3', 'ZH/02.mp3', 'ZH/03.mp3']))
    P.send(dyf(0x1B, b'\x00\x02\x00\x04')); seq = [P.tag]
    for _ in range(3): P.finish(); seq.append(P.tag if P.state == 1 else 0)
    check('1B combination 2..4 (CoCoMp3 library form) then stop', seq == [2, 3, 4, 0], f'{seq}')
    P.send(dyf(0x1B, b'0301')); seq = [P.tag]; P.finish(); seq.append(P.tag); P.finish(); seq.append(P.tag if P.state else 0)
    check('1B combination "03","01" (DY form: ZH folder names)', seq == [7, 5, 0], f'{seq}')
    P.send(dyf(0x1B, b'\x00\x01\x00\x04')); P.send(dyf(0x1C)); check('1C ends combination play', P.state == 0)

def fallback_tests():
    P = Player(None, fallback=['/m/music/001.mp3', '/m/music/002.wav', '/m/music/003.ogg'])
    check('no card: numbered music/NNN tracks (protocol 0.5 numbering)', lib.dy_count(P.d) == 3 and P.file(2) == '002.wav')
    P.send(dyf(7, b'\x00\x02')); check('07 track 2 -> music/002', P.path == '/m/music/002.wav' and P.tag == 2)
    check('09 online with music tracks', P.send(dyf(9)) == bytes.fromhex('aa090102b6'))
    E = Player(os.path.join(tempfile.mkdtemp(), 'missing'))
    check('no card and no music: 09 -> 00 (COCOMP3_TEST -2), 0C -> 0', E.send(dyf(9)) == bytes.fromhex('aa090100b4') and E.send(dyf(0x0C)) == bytes.fromhex('aa0c020000b8'))
    Z = Player(make_card(['readme.txt']))
    check('card without audio: online, 0 tracks (COCOMP3_TEST -3)', Z.send(dyf(9)) == bytes.fromhex('aa090102b6') and Z.send(dyf(0x0C)) == bytes.fromhex('aa0c020000b8'))

def dfplayer_tests():
    root = make_card(['01/001.mp3', '01/002.mp3', '02/001 intro.mp3', 'MP3/0001.mp3', 'MP3/0002.mp3', 'ADVERT/0001.mp3'])
    P = Player(root)
    r = P.dsend(dfp(0x48)); check('DFPlayer 48 TF file count -> 7E FF 06 48 00 00 06 cs EF', r == bytes.fromhex('7eff064800000 6fead ef'.replace(' ', '')), r.hex())
    P.dsend(dfp(0x03, 2)); check('DFPlayer 03 track 2', P.tag == 2)
    P.dsend(dfp(0x0F, 0x0201)); check('DFPlayer 0F folder 02 track 001', P.tag == 3)
    P.dsend(dfp(0x12, 2)); check('DFPlayer 12 /MP3/0002', P.tag == 6)
    P.dsend(dfp(0x06, 20)); check('DFPlayer 06 volume 20', lib.dy_volume(P.d) == 20 and P.vol == 170)
    r = P.dsend(dfp(0x43)); check('DFPlayer 43 volume query -> 20', r == dfp(0x43, 20)[:4] + b'\x00' + dfp(0x43, 20)[5:], r.hex())
    r = P.dsend(dfp(0x42)); check('DFPlayer 42 status: TF + playing', r[5:7] == b'\x02\x01', r.hex())
    P.pos = 300; P.dsend(dfp(0x13, 1)); check('DFPlayer 13 advert /ADVERT/0001 = interlude', P.tag == 4 and lib.dy_interlude(P.d) == 1)
    P.dsend(dfp(0x15)); check('DFPlayer 15 stop advert resumes', P.tag == 6 and P.start == 300)
    r = P.dsend(dfp(0x0E, fb=1)); check('DFPlayer feedback=1 -> ACK 7E FF 06 41 00 00 00 FE BA EF', r == bytes.fromhex('7eff0641000000feba ef'.replace(' ', '')) and P.state == 2, r.hex())
    P.dsend(dfp(0x0D)); check('DFPlayer 0D play resumes', P.state == 1)
    P.dsend(dfp(0x16)); check('DFPlayer 16 stop', P.state == 0)
    P.dsend(dfp(0x03, 1)); P.replies = []; P.finish()
    check('DFPlayer mode: track end reported (3D)', P.replies and P.replies[0][3] == 0x3D, f'{P.replies}')

# ------------------------------------------------------------------ link co-simulation
CYC = 1 / 0.894886            # us per CoCo cycle (normal speed: the library forces it)
BIT = 93 * CYC                # CoCo bit-banger bit (9615 baud)
RESP = {1: 5, 9: 5, 0x0A: 5, 0x0C: 6, 0x0D: 6, 0x11: 6, 0x12: 6}

class DySim(TB.Sim):
    """TB.Sim with CoCoMp3 on the Pi: frames -> dy engine (fake player), replies on the Pi TX"""
    def __init__(self, root, home=False, inverted=True, dfpl=True, idle_ms=60000, step=20.0, **kw):
        super().__init__(**kw)
        self.step = step; self.inverted = inverted
        self.player = Player(root); self.player.be.reply = REPLYF(self._dyreply)
        lib.dy_free(self.player.d); self.player.d = lib.dy_new(C.byref(self.player.be), None); self.player.rescan()
        self.dyops = DyOps(FRAME(self._frame), FRAME(self._dfp), MODECB(lambda c, on: self.dymodes.append(on)))
        self.dymodes = []; self.frames = []
        lib.avbmode_dy(self.m, C.byref(self.dyops), home, idle_ms, 1 if inverted else 0, dfpl)
    def _frame(self, c, f, n):
        b = bytes(f[:n]); self.frames.append(b); lib.dy_frame(self.player.d, b, n)
    def _dfp(self, c, f, n):
        b = bytes(f[:n]); self.frames.append(b); lib.dy_dfplayer(self.player.d, b, n)
    def _dyreply(self, c, b, n):
        data = bytes(b[:n]); t = max(self.now + 150, self.tx_free)
        for x in data:
            if self.inverted:                   # like the CoCoMp3 board: idle low, start high, data inverted
                bits = [1] + [1 - ((x >> i) & 1) for i in range(8)] + [0, 0]
                for i, v in enumerate(bits): self.pi.set(t + i * 104.0, v)
                t += 11 * 104.0
            else:
                t = send_byte(self.pi, t, x, 9600, stop_bits=2)
        self.tx_free = t
    def run(self, until_ms, actors=()):
        while self.now < until_ms * 1000: self.tick(actors)
    def run_to(self, t_us):                         # used by an emulated CPU: bring the Pi up to time t
        while self.now + self.step <= t_us: self.tick(())
    def tick(self, actors=()):
        self.now += self.step
        for a in actors: a.step(self)
        ev, self.dec = pl011_decode(self.co, self.baud, 0, self.now, self.dec)
        self.pending += ev
        bt = 1e6 / self.baud; ms = int(self.now // 1000)
        if self.pending and (self.now >= self.pending[-1][0] + 32 * bt + self.latency or len(self.pending) >= 8):
            raw = parmrk(self.pending); self.pending = []
            lib.avbmode_rx(self.m, raw, len(raw), ms); self.next_tick = 0
        if self.now >= self.next_tick:
            d = lib.avbmode_tick(self.m, ms); self.next_tick = (ms + d) * 1000
        md = self.mode()
        if not self.modes or self.modes[-1][1] != md: self.modes.append((self.now / 1000, md))

class CoCoMp3Lib:
    """The documented CoCoMp3 library behaviour (no library code): one call = send the frame
    bit-banged, then (queries) read the reply with the board's polarity and retry on a bad checksum."""
    def __init__(self, calls, start_ms=0, gap_ms=2):
        self.calls = list(calls); self.t = start_ms * 1000; self.gap = gap_ms * 1000
        self.results = []; self.attempts = []; self.gen = None; self._need = 0
    def busy(self): return bool(self.calls) or self.gen is not None
    def step(self, sim):
        while True:
            if self.gen is None:
                if not self.calls or sim.now < self.t: return
                self.gen = self.run_call(sim, self.calls.pop(0)); self._need = 0
            if self._need > sim.now: return                    # the line up to `need` is not final yet
            try: self._need = next(self.gen)
            except StopIteration: self.gen = None
    def read_byte(self, sim, t, lim):
        """Receive_Byte: poll every 22 cycles for a 1 (start), at most `lim` polls (the shared counter)"""
        polls = 0
        while True:
            yield t
            if sim.pi.level(t) == 1: break
            polls += 1; lim = (lim - 1) & 0xFF
            t += 22 * CYC
            if lim == 0: break                    # counter ran out: reads whatever is there
        val = 0; ts = t + 86 * CYC
        yield ts + 8 * 93 * CYC
        for j in range(8):
            ones = sum(sim.pi.level(ts + (93 * j + 8 * k) * CYC) for k in range(10))
            if ones < 5: val |= 1 << j            # inverted: a 0 on the line is a 1 bit
        self._lim = lim
        return val, ts + (928 - 86) * CYC
    def run_call(self, sim, call):
        name, frame = call[0], call[1]
        tries = 19; lim = 0; t = max(self.t, sim.now)
        while True:
            # send: 93-cycle bits, stop bit + ~50 cycles of call overhead; reading starts 74 cycles after the last stop edge
            t = max(t, sim.now + 1)
            for i, b in enumerate(frame):
                bits = [0] + [(b >> k) & 1 for k in range(8)]
                for k, v in enumerate(bits): sim.co.set(t + k * BIT, v)
                sim.co.set(t + 9 * BIT, 1)
                t += 9 * BIT + (143 * CYC if i < len(frame) - 1 else 74 * CYC)
            self.attempts.append((name, t / 1000))
            n = RESP.get(frame[1], 0)
            if not n: self.results.append((name, None)); break
            got = []
            for _ in range(n):
                g = self.read_byte(sim, t, lim)
                try:
                    while True: yield next(g)
                except StopIteration as e: v, t = e.value
                lim = self._lim; got.append(v)
            if sum(got[:-1]) & 0xFF != got[-1]:
                tries -= 1
                if tries == 0: self.results.append((name, -1, got)); break
                continue
            if got[0] == 0 and got[1] == 0: self.results.append((name, -1, got)); break
            self.results.append((name, got[-3] << 8 | got[-2] if n == 6 else got[-2], got)); break
        self.t = t + self.gap

def cocomp3_test(start_ms=50):
    return CoCoMp3Lib([('01', dyf(1)), ('09', dyf(9)), ('0C', dyf(0x0C))], start_ms=start_ms)
def test_result(lb):
    r = {x[0]: x[1] for x in lb.results}
    if r.get('01') in (-1, None): return -1
    if not r.get('09'): return -2
    if not r.get('0C'): return -3
    return 0
def run_until(sim, actors, limit_ms):
    t = sim.now / 1000
    while any(a.busy() for a in actors) and t < limit_ms: t += 20; sim.run(t, actors)
    sim.run(t + 20, actors)

def link_tests():
    root = make_card(['00001.mp3', '00002.mp3', 'FOLDER02/00001.mp3'])
    # cold AUTO: COCOMP3_TEST
    for lat in (300, 500, 1500):
        sim = DySim(root, latency_us=lat); lb = cocomp3_test(); run_until(sim, [lb], 3000)
        tries = sum(1 for a in lb.attempts if a[0] == '01')
        check(f'cold AUTO, Pi latency {lat} us: COCOMP3_TEST = 0 (01 tried {tries}x)', test_result(lb) == 0 and sim.mode() == 'COCOMP3', f'{lb.results} {sim.modes}')
    sim = DySim(root); lb = CoCoMp3Lib([('01', dyf(1)), ('07', dyf(7, b'\x00\x02')), ('0D', dyf(0x0D)), ('01b', dyf(1)),
                                        ('08', dyf(8, b'\x01/FOLDER02/00001*MP3')), ('0D2', dyf(0x0D))], start_ms=40)
    run_until(sim, [lb], 3000)
    r = {x[0]: x[1] for x in lb.results}
    check('after detection: 07 track 2 plays, 0D -> 2, 01 -> playing', sim.player.tag in (2, 3) and r.get('0D') == 2 and r.get('01b') == 1, f'{lb.results}')
    check('08 path /FOLDER02/00001*MP3 -> track 3', r.get('0D2') == 3, f'{lb.results}')
    check('COCOMP3 mode holds BREAK (idle space) at 9600', lib.avbmode_break(sim.m) == 1 and lib.avbmode_baud(sim.m) == 9600)
    # first command not a query: lost to detection, the next one works
    sim = DySim(root); lb = CoCoMp3Lib([('07', dyf(7, b'\x00\x02')), ('07b', dyf(7, b'\x00\x01'))], start_ms=40, gap_ms=60)
    run_until(sim, [lb], 2000)
    check('cold AUTO, first command 07 (no reply): spent on detection, the next 07 plays', sim.player.tag == 1 and len(sim.player.plays) == 1, f'{sim.player.plays} {sim.modes}')
    # from BASIC 9600 / 600 and FAST
    for baud in (9600, 600):
        sim = DySim(root); b = TB.Basic(['BASIC MODE', 'SONG 3'], baud, start_ms=37); sim.run(300, [b])
        t = 300
        while b.busy() and t < 20000: t += 200; sim.run(t, [b])
        lb = cocomp3_test(start_ms=t + 50); run_until(sim, [lb], t + 3000)
        first = [x for x in lb.attempts if x[0] == '01']
        check(f'BASIC {baud} then COCOMP3_TEST = 0 ({len(first)} tries)', test_result(lb) == 0 and ('SONG' not in str(sim.proto.cmds) or True) and sim.mode() == 'COCOMP3' and (0x18, 3, 0) in sim.proto.cmds, f'{lb.results} {sim.modes} {sim.proto.cmds}')
    # REV-12: BASIC 600 -> 9600 inside one session (no idle; AVBJOY after a 600 ROUTE line): BASIC 9600, never COCOMP3
    for model in (None, 'exact', 'first'):
        bad = []
        for k in range(6):
            sim = DySim(root, usb=model, seed=k) if model else DySim(root, seed=k)
            sess = []; hook = HOOKF(lambda c, ev: sess.append((ev, sim.now / 1000))); lib.avbmode_event_hook(sim.m, hook, None)
            b1 = TB.Basic(['BASIC MODE', 'S5'], 600, start_ms=37 + 13 * k); sim.run(300, [b1])
            t = 300
            while b1.busy() and t < 20000: t += 100; sim.run(t, [b1])
            t0 = t + 400 + 17 * k
            b2 = TB.Basic(['BASIC MODE'], 9600, start_ms=t0); sim.run(t0 + 100, [b2])
            t = t0 + 100
            while b2.busy() and t < 40000: t += 50; sim.run(t, [b2])
            t += 1500                                  # the program works a while (AVBJOY: 303 POKEs) before its next line
            b3 = TB.Basic(['S6', 'WHERE 0'], 9600, start_ms=t); sim.run(t + 100, [b3])
            while b3.busy() and t < 60000: t += 50; sim.run(t, [b3])
            sim.run(t + 600, [b3])
            if any(n == 'COCOMP3' for _, n in sim.modes) or sim.mode() != 'BASIC' or sim.baud != 9600 or (1, 6) not in sim.proto.cmds or sim.proto.cmds[-1] != ('frame', 0x13, bytes(4)):
                bad.append((k, sim.modes[-3:], sim.mode(), sim.proto.cmds[-3:]))
            if [e for e, _ in sess] != [2, 2] or sess[1][1] < t0: bad.append((k, 'event hook (new session AUTO->600, then 600->9600 under a stale session):', sess))
        check(f'BASIC 600 line, then 9600 lines with no idle (usb={model}): stays BASIC, goes to 9600, S6 runs, never COCOMP3', not bad, f'{bad[:2]}')
    # RESET line: one AVBM_EV_RESET after the line's own commands ("STOP:RESET": STOP first); a plain BASIC line gives none
    for lines, want in ((['BASIC MODE', 'S5', 'RESET'], [2, 1]), (['BASIC MODE', 'STOP:RESET'], [2, 1]), (['BASIC MODE', 'S5', 'S6'], [2])):
        sim = DySim(root); evs = []; hook = HOOKF(lambda c, ev: evs.append(ev)); lib.avbmode_event_hook(sim.m, hook, None)
        b = TB.Basic(lines, 600, start_ms=37); sim.run(300, [b]); t = 300
        while b.busy() and t < 20000: t += 100; sim.run(t, [b])
        sim.run(t + 400, [b])
        check(f'event hook: {lines[1:]} -> events {want}', evs == want and (lines[-1] != 'RESET' and 'RESET' not in lines[-1] or sim.mode() == 'AUTO'), f'{evs} {sim.mode()}')
    sim = DySim(root); ml = TB.ML([('query', 1), ('send', bytes([0x81]))], start_ms=10); sim.run(1500, [ml])
    lb = cocomp3_test(start_ms=1600); run_until(sim, [lb], 4000)
    check('FAST (ML query + sfx) then COCOMP3_TEST = 0', ml.results == [True] and test_result(lb) == 0 and sim.mode() == 'COCOMP3', f'{ml.results} {lb.results} {sim.modes}')
    # leaving COCOMP3: BASIC 9600 text, idle, ML hello, other speed
    sim = DySim(root); lb = cocomp3_test(); run_until(sim, [lb], 2000)
    b = TB.Basic(['SONG 4', 'S5'], 9600, start_ms=int(sim.now / 1000) + 50); t = sim.now / 1000
    while b.busy() and t < 10000: t += 100; sim.run(t, [b])
    sim.run(t + 200, [b])
    check('COCOMP3 -> BASIC 9600 text line (break = READY): SONG 4, S5 run', sim.mode() == 'BASIC' and sim.proto.cmds[-2:] == [(0x18, 4, 0), (1, 5)], f'{sim.mode()} {sim.proto.cmds}')
    sim = DySim(root, idle_ms=2000); lb = cocomp3_test(); run_until(sim, [lb], 2000); t0 = sim.now / 1000
    sim.run(t0 + 2100); check('COCOMP3 idle (-Y auto:2) -> AUTO, break released', sim.mode() == 'AUTO' and lib.avbmode_break(sim.m) == 0, f'{sim.modes}')
    sim = DySim(root); lb = cocomp3_test(); run_until(sim, [lb], 2000)
    ml = TB.ML([('hello',), ('query', 1)], start_ms=int(sim.now / 1000) + 400); sim.run(sim.now / 1000 + 1500, [ml])
    check('COCOMP3 -> ML hello (lone BREAK) -> FAST, query answered', sim.mode() == 'FAST' and ml.results == [True], f'{sim.modes} {ml.results}')
    sim = DySim(root); lb = cocomp3_test(); run_until(sim, [lb], 2000)
    b2 = TB.Basic(['BASIC MODE', 'S6', 'S7'], 600, start_ms=int(sim.now / 1000) + 400); sim.run(sim.now / 1000 + 6000, [b2])
    check('COCOMP3 -> BASIC 600 (other speed: framing errors) -> AUTO, re-locks BASIC 600', sim.mode() == 'BASIC' and sim.baud == 600 and sim.proto.cmds[-1] == (1, 7), f'{sim.modes} {sim.proto.cmds}')
    # -Y on: home
    sim = DySim(root, home=True); check('-Y on: COCOMP3 from the start at 9600 with BREAK', sim.mode() == 'COCOMP3' and lib.avbmode_baud(sim.m) == 9600 and lib.avbmode_break(sim.m) == 1)
    lb = cocomp3_test(); run_until(sim, [lb], 2000)
    check('-Y on: COCOMP3_TEST = 0 on the first try', test_result(lb) == 0 and sum(1 for a in lb.attempts if a[0] == '01') == 1, f'{lb.results}')
    ml = TB.ML([('query', 1)], start_ms=int(sim.now / 1000) + 100); sim.run(sim.now / 1000 + 1500, [ml])
    check('-Y on: 38400 traffic does not leave COCOMP3', sim.mode() == 'COCOMP3', f'{sim.modes}')
    sim = DySim(root, home=True, basic_idle=1000); lb = cocomp3_test(); run_until(sim, [lb], 2000)
    b = TB.Basic(['SONG 4'], 9600, start_ms=int(sim.now / 1000) + 50); t = sim.now / 1000
    while b.busy() and t < 10000: t += 100; sim.run(t, [b])
    ran = sim.proto.cmds[-1:] == [(0x18, 4, 0)]; sim.run(t + 1500)
    check('-Y on: a BASIC 9600 line still runs, BASIC idle returns to COCOMP3', ran and sim.mode() == 'COCOMP3' and 'BASIC' in [x[1] for x in sim.modes], f'{sim.modes} {sim.proto.cmds}')
    # reply budget: the library gives up on a byte ~6.3 ms after the frame; the PL011 RX timeout takes 3.3 ms of it
    res = {}
    for lat in (2500, 3500):
        sim = DySim(root, home=True, latency_us=lat); lb = cocomp3_test(); run_until(sim, [lb], 3000); res[lat] = test_result(lb)
    check('reply budget: answered 2.5 ms after the RX timeout works, 3.5 ms is too late', res == {2500: 0, 3500: -1}, f'{res}')
    # polarity: why the reply is inverted and the line idles at space
    sim = DySim(root, home=True, inverted=False); lb = cocomp3_test(); run_until(sim, [lb], 3000)
    check('normal-polarity replies (MAX3232 as wired) cannot be read by the CoCoMp3 library', test_result(lb) != 0, f'{lb.results}')
    # DFPlayer frames from AUTO
    sim = DySim(root); lb = CoCoMp3Lib([('d1', dfp(0x03, 2)), ('d2', dfp(0x03, 2))], start_ms=40, gap_ms=80); run_until(sim, [lb], 2000)
    check('DFPlayer frames at 9600 from AUTO: detected, second one plays track 2', sim.mode() == 'COCOMP3' and sim.player.tag == 2 and all(f[0] == 0x7E for f in sim.frames), f'{sim.modes} {sim.frames}')
    sim = DySim(root, dfpl=False, home=True); lb = CoCoMp3Lib([('d1', dfp(0x03, 2))], start_ms=40); run_until(sim, [lb], 1000)
    check('-k off: DFPlayer frames ignored', not sim.frames and not sim.player.plays)

def regression_tests():
    """1.2 BASIC/FAST behaviour with CoCoMp3 enabled (same expectations as tools/test_basic.py)"""
    root = make_card(['1.mp3'])
    for baud in (600, 9600):
        for rom12 in (True, False):
            sim = DySim(root, step=100.0); b = TB.Basic(['BASIC MODE', 'SONG 98', 'S5S7', 'VOL 12', 'STOP'], baud, start_ms=37, rom12=rom12)
            sim.run(300, [b]); t = 300
            while b.busy() and t < 20000: t += 200; sim.run(t, [b])
            sim.run(t + 200, [b])
            want = [(0x18, 98, 0), (1, 5), (1, 7), (8, 0, 204), (0x0A,)]
            check(f'CoCoMp3 on: BASIC {baud} {"1.2" if rom12 else "1.0/1.1"} ROM unchanged', sim.proto.cmds == want and sim.mode() != 'COCOMP3' and not sim.dymodes, f'{sim.proto.cmds} {sim.modes}')
    for first in ('SONG 3', 'M3', 'S5', 'VOL 9', 'LOOP 2', 'PAUSE', 'OUT 1,2', 'ANGLE 3,90'):
        for baud in (600, 9600):
            sim = DySim(root, step=100.0); b = TB.Basic([first], baud, start_ms=41); sim.run(300, [b]); t = 300
            while b.busy() and t < 8000: t += 200; sim.run(t, [b])
            check(f'CoCoMp3 on: first BASIC line "{first}" at {baud} still detected as BASIC', sim.mode() == 'BASIC' and not sim.dymodes, f'{sim.modes}')
    sim = DySim(root, step=100.0); ml = TB.ML([('query', 1), ('send', bytes([0x81, 0x82, 0x7E, 0x00, 0x14, 0xEC])), ('query', 1)], start_ms=10); sim.run(2500, [ml])
    check('CoCoMp3 on: FAST 38400 (queries, sfx, 7E frame) unchanged', sim.mode() == 'FAST' and ml.results == [True, True] and not sim.dymodes, f'{sim.modes} {ml.results}')
    sim = DySim(root, step=100.0); ml = TB.ML([('hello',), ('query', 1)], start_ms=10); sim.run(1500, [ml])
    check('CoCoMp3 on: ML hello still FAST', sim.mode() == 'FAST' and ml.results == [True], f'{sim.modes}')
    # noise: a lone glitch in AUTO is not CoCoMp3
    sim = DySim(root, step=100.0); sim.co.set(100000, 0); sim.co.set(100040, 1); sim.run(400)
    check('CoCoMp3 on: a 40 us glitch in AUTO is not a CoCoMp3 program', sim.mode() != 'COCOMP3' and not sim.dymodes, f'{sim.modes}')

if __name__ == '__main__':
    frame_tests()
    engine_tests()
    cycle_tests()
    interlude_tests()
    fallback_tests()
    dfplayer_tests()
    link_tests()
    regression_tests()
    print('ALL PASS' if not FAILS else f'{len(FAILS)} FAILED: {FAILS}')
    sys.exit(1 if FAILS else 0)

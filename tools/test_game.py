#!/usr/bin/env python3
"""v0.5 game-helper test over the control socket (same proto_feed() parser as the UART).
Feeds the exact byte streams coco/avbgame.inc emits, 4 bytes per 1/60 s like AVB_SERVICE.
Master volume is 0 during the test (silent) and restored afterwards; song volume 0.
Usage: python3 test_game.py [/tmp/cocomixer.sock] [--wait 30]"""
import socket, sys, time, argparse
ap = argparse.ArgumentParser(); ap.add_argument('sock', nargs='?', default='/tmp/cocomixer.sock')
ap.add_argument('--wait', type=float, default=30); a = ap.parse_args()
# --- encoder: mirrors coco/avbgame.inc exactly ---
def AVB_SFX(s):            return [0x40, s] if (s == 0x2A or s >= 0x80) else [0x80 | s]
def AVB_SFXV(v, s, vol):   return [0x44, v if v < 16 else 0xFF, s, vol, 0]
def AVB_SFXP(v, s, vol):   return [0x44, v if v < 16 else 0xFF, s, vol, 2]
def AVB_LOOPON(v, s, vol): return [0x44, v if v < 16 else 0xFF, s, vol, 3]
def AVB_LOOPSTOP(v):       return [0x30 | (v & 15)]
def AVB_RESERVE(n):        return [0x45, n]
def AVB_BGM(n, t):         return [0x66, n, 1, t]
def AVB_BGMONCE(n, t):     return [0x66, n, 0, t]
def AVB_BGMSTOP(t):        return [0x61, t]
def AVB_DUCK(lvl, t):      return [0x67, lvl, t]
def AVB_UNDUCK(t):         return [0x67, 0xFF, t]
AVB_ALLSTOP = [0x54, 0x67, 0xFF, 0x00]
AVB_PAUSEALL, AVB_RESUMEALL = [0x62, 0x52], [0x63, 0x53]
def frame(cmd, *d):
    b = bytes([0xAA, cmd, len(d), *d]); return b + bytes([sum(b) & 0xFF])
s = socket.socket(socket.AF_UNIX); s.connect(a.sock); s.settimeout(0.5)
def service(cmds, budget=4):
    q = [b for c in cmds for b in c]
    for i in range(0, len(q), budget):
        s.sendall(bytes(q[i:i+budget])); time.sleep(1/60)
def query(f, n):
    s.sendall(f); r = b''
    try:
        while len(r) < n:
            c = s.recv(n - len(r))
            if not c: break
            r += c
    except socket.timeout: pass
    return r
def status():
    r = query(frame(0x2A), 11); assert len(r) == 11, r.hex(' ')
    return dict(mask=r[3] << 8 | r[4], music=r[5], trk=r[6] << 8 | r[7], master=r[8], musvol=r[9])
def sstat():
    r = query(frame(0x36), 8); assert len(r) == 8 and r == frame(0x36, *r[3:7]), r.hex(' ')
    return dict(state=r[3] & 0x7F, loop=r[3] >> 7, song=r[4], vol=r[5])
ok = True
def check(name, c, info=''):
    global ok; ok &= bool(c); print(f"{'PASS' if c else 'FAIL'}  {name} {info}")
def insync(): return query(frame(0x2B), 6) == frame(0x2B, 0, 5)

check('version 0.5', insync())
st0 = status(); s.sendall(b'\x5B\x00')                     # master 0: silent
nsfx = query(frame(0x2C), 6); nsfx = nsfx[3] << 8 | nsfx[4] if len(nsfx) == 6 else 0
check('sfx loaded', nsfx >= 3, nsfx)
service([AVB_RESERVE(12), AVB_LOOPON(12, 1, 200)]); time.sleep(0.05)
check('AVB_LOOPON voice 12', status()['mask'] & (1 << 12), hex(status()['mask']))
service([AVB_SFX(1 + i % 3) for i in range(20)]); time.sleep(0.05); m = status()['mask']
check('AVB_RESERVE 12: auto sfx stay on voices 0-11, loop on 12 kept', (m & 0xE000) == 0 and m & (1 << 12) and m & 0x0FFF, hex(m))
service([AVB_SFXV(14, 2, 128), AVB_SFXP(0xFF, 3, 255)]); time.sleep(0.05); m = status()['mask']
check('AVB_SFXV voice 14 (outside pool)', m & (1 << 14), hex(m))
service([AVB_LOOPSTOP(12)]); time.sleep(0.05); m = status()['mask']
check('AVB_LOOPSTOP 12', not m & (1 << 12), hex(m))
check('parser in sync after 44/45', insync())
service([[0x50], AVB_RESERVE(0)])
service([AVB_DUCK(64, 5), AVB_UNDUCK(0), AVB_PAUSEALL, AVB_RESUMEALL]); check('duck/unduck/pause/resume bytes keep sync', insync())
if query(frame(0x37), 8)[3:4] not in (b'', b'\x00', b'\x01'):
    service([[0x64, 0], AVB_BGM(201, 10)])                    # nothing playing: starts at once
    t0 = time.time()
    while sstat()['state'] == 3 and time.time() - t0 < a.wait: time.sleep(0.1)
    x = sstat(); check('AVB_BGM 201 with nothing playing -> plays (looped)', x['state'] == 1 and x['song'] == 201 and x['loop'], x)
    service([AVB_BGM(202, 10)]); t0 = time.time(); time.sleep(0.5); x = sstat()
    check('AVB_BGM 202 (1.0 s fade): song 201 still playing at 0.5 s', x['state'] == 1 and x['song'] == 201, x)
    while time.time() - t0 < a.wait:
        x = sstat()
        if x['state'] == 1 and x['song'] == 202: break
        time.sleep(0.05)
    dt = time.time() - t0
    check('AVB_BGM: song 202 starts after the fade', x['state'] == 1 and x['song'] == 202 and x['loop'] and 0.9 < dt < a.wait, f"{x} after {dt:.2f} s")
    service([AVB_DUCK(40, 3)]); time.sleep(0.4); check('song still playing while ducked', sstat()['state'] == 1)
    service([AVB_LOOPON(3, 1, 255), AVB_ALLSTOP]); time.sleep(0.3); x = sstat()
    check('AVB_ALLSTOP stops song + sfx', x['state'] == 0 and status()['mask'] == 0, x)
    service([AVB_BGMONCE(1, 5), AVB_BGMSTOP(0)]); time.sleep(0.5)
    check('AVB_BGMSTOP cancels', sstat()['state'] == 0)
    s.sendall(b'\x64\xFF')
else:
    print('SKIP  song part (need >= 2 songs)')
s.sendall(bytes(AVB_ALLSTOP + [0x45, 0, 0x5B, st0['master']]))
check('restored master', status()['master'] == st0['master'])
print('GAME TEST', 'OK' if ok else 'FAILED'); sys.exit(0 if ok else 1)

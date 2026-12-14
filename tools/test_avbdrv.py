#!/usr/bin/env python3
"""Pi-side check that the byte streams avbdrv.asm emits are accepted by avbangerd.
Feeds them through the control socket (same proto_feed() parser as the UART), 4 bytes
per 1/60 s like AVB_SERVICE's default budget, then checks state with status/version frames.
Usage: python3 test_avbdrv.py [/tmp/cocomixer.sock]"""
import socket, sys, time
# --- encoder: mirrors avbdrv_body.inc exactly ---
def AVB_PLAY(s):      return [0x40, s] if (s == 0x2A or s >= 0x80) else [0x80 | s]
def AVB_PLAYV(v, s):  return [0x10 | (v & 15), s]
def AVB_VVOL(v, x):   return [0x20 | (v & 15), x]
def AVB_STOPV(v):     return [0x30 | (v & 15)]
def AVB_LOOP(s):      return [0x41, s]
def AVB_PLAYVOL(s,x): return [0x42, s, x]
def AVB_SFXVOL(x):    return [0x43, x]
AVB_STOPSFX, AVB_MSTOP, AVB_MPAUSE, AVB_MRESUME, AVB_STOPALL = [0x50], [0x51], [0x52], [0x53], [0x54]
def AVB_MUSIC(t):     return [0x58, t]
def AVB_MLOOP(t):     return [0x59, t]
def AVB_MVOL(x):      return [0x5A, x]
def AVB_MASTER(x):    return [0x5B, x]
# v0.3 General MIDI (verified byte-exact against the 6809 code in XRoar, coco/drvtest.asm)
def AVB_NOTEON(c, n, v): return [0x5C, 3, 0x90 | (c & 15), n & 127, v & 127]
def AVB_NOTEOFF(c, n):   return [0x5C, 3, 0x80 | (c & 15), n & 127, 0x40]
def AVB_PROG(c, p):      return [0x5C, 2, 0xC0 | (c & 15), p & 127]
def AVB_CC(c, k, v):     return [0x5C, 3, 0xB0 | (c & 15), k & 127, v & 127]
def AVB_BEND(c, x):      return [0x5C, 3, 0xE0 | (c & 15), x & 127, (x >> 7) & 127]
def AVB_MIDI(b):         return [0x5C, len(b), *b]
AVB_MPANIC = [0x5E]
def AVB_MIDIVOL(x):      return [0x5F, x]
AVB_DETECT = [0xAA, 0x2B, 0x00, 0xD5]          # avb_qver in avbdrv_body.inc
# v0.4 songs
def AVB_SONG(n, f):      return [0x60, n, f]
def AVB_SONGSTOP(t):     return [0x61, t]
AVB_SONGPAUSE, AVB_SONGRESUME = [0x62], [0x63]
def AVB_SONGVOL(x):      return [0x64, x]
def AVB_SONGTEMPO(x):    return [0x65, x]
AVB_SONGSTAT = [0xAA, 0x36, 0x00, 0xE0]        # avb_qsong in avbdrv_body.inc

def frame(cmd, *d):
    b = bytes([0xAA, cmd, len(d), *d]); return b + bytes([sum(b) & 0xFF])
s = socket.socket(socket.AF_UNIX); s.connect(sys.argv[1] if len(sys.argv) > 1 else '/tmp/cocomixer.sock')
s.settimeout(0.5)
def service(cmds, budget=4):
    q = [b for c in cmds for b in c]
    for i in range(0, len(q), budget):
        s.sendall(bytes(q[i:i+budget])); time.sleep(1/60)
def query(f, n):
    s.sendall(f); r = b''
    try:
        while len(r) < n:
            chunk = s.recv(n - len(r))
            if not chunk: break
            r += chunk
    except socket.timeout: pass
    return r
def status():
    r = query(frame(0x2A), 11)
    assert len(r) == 11 and r == frame(0x2A, *r[3:10]), r.hex(' ')
    return dict(mask=r[3] << 8 | r[4], music=r[5], trk=r[6] << 8 | r[7], master=r[8], musvol=r[9])
ok = True
def check(name, c, info=''):
    global ok; ok &= bool(c); print(f"{'PASS' if c else 'FAIL'}  {name} {info}")

r = query(bytes(AVB_DETECT), 6); check('AVB_DETECT reply AA 2B 02 00 05 DC', r == frame(0x2B, 0, 5), r.hex(' '))
st0 = status(); print('initial', st0)
service([AVB_MASTER(60)])                     # keep the test quiet
check('AVB_MASTER', status()['master'] == 60)
service([AVB_PLAY(n) for n in range(1, 10)]); time.sleep(0.05)
check('AVB_PLAY 1-9 (80|n) voices active', status()['mask'] != 0, hex(status()['mask']))
service([AVB_STOPSFX]); time.sleep(0.05); check('AVB_STOPSFX', status()['mask'] == 0)
service([AVB_PLAY(0x2A), AVB_PLAY(200), AVB_PLAY(0)])    # escape forms 40 2A, 40 C8 (non-existent ok)
check('escaped AVB_PLAY keeps parser in sync', query(frame(0x2B), 6) == frame(0x2B, 0, 5))
service([AVB_PLAYV(3, 5), AVB_VVOL(3, 128)]); time.sleep(0.05)
check('AVB_PLAYV voice 3', status()['mask'] & (1 << 3), hex(status()['mask']))
service([AVB_STOPV(3)]); time.sleep(0.05); check('AVB_STOPV 3', not status()['mask'] & (1 << 3))
service([AVB_SFXVOL(200), AVB_PLAYVOL(2, 100), AVB_LOOP(4)]); time.sleep(0.3)
check('AVB_LOOP voice still active after 0.3 s', status()['mask'] != 0)
service([AVB_MLOOP(1), AVB_MVOL(128)]); time.sleep(0.5); st = status()
check('AVB_MLOOP 1 playing', st['music'] == 1 and st['trk'] == 1, st)
check('AVB_MVOL 128', st['musvol'] == 128)
service([AVB_MPAUSE]); time.sleep(0.1); check('AVB_MPAUSE', status()['music'] == 2)
service([AVB_MRESUME]); time.sleep(0.1); check('AVB_MRESUME', status()['music'] == 1)
service([AVB_MSTOP]); time.sleep(0.1); check('AVB_MSTOP', status()['music'] == 0)
service([AVB_MUSIC(1), AVB_LOOP(4), AVB_STOPALL]); time.sleep(0.2); st = status()
check('AVB_STOPALL', st['mask'] == 0 and st['music'] == 0, st)
service([AVB_MVOL(st0['musvol']), AVB_MASTER(st0['master'])])
st = status(); check('restored master/music volume', st['master'] == st0['master'] and st['musvol'] == st0['musvol'], st)
# ---- v0.3 MIDI through the same 4-bytes-per-frame drip ----
def mq():
    r = query(frame(0x2E), 12); assert len(r) == 12, r.hex(' ')
    return dict(flags=r[3], voices=r[4], ev=r[5] << 16 | r[6] << 8 | r[7], peak=r[8] << 8 | r[9], vol=r[10])
if mq()['flags'] == 3:
    service([AVB_MASTER(60), AVB_MIDI([0xF0, 0x7E, 0x7F, 0x09, 0x01, 0xF7]), AVB_PROG(0, 48), AVB_CC(0, 7, 100)])
    e0 = mq()['ev']
    service([AVB_NOTEON(0, 60, 100), AVB_NOTEON(9, 36, 110), AVB_CC(0, 1, 127), AVB_BEND(0, 12000), AVB_LOOP(1)]); time.sleep(0.2)
    m = mq(); check('AVB_NOTEON/CC/BEND interleaved with AVB_PLAY: 4 MIDI events, voices, audio', m['ev'] - e0 == 4 and m['voices'] > 0 and m['peak'] > 100, m)
    check('sfx alongside MIDI', status()['mask'] != 0)
    service([AVB_MIDIVOL(128)]); check('AVB_MIDIVOL', mq()['vol'] == 128)
    service([AVB_NOTEOFF(0, 60), AVB_BEND(0, 8192), AVB_MPANIC, AVB_STOPSFX, AVB_MIDIVOL(255), AVB_MASTER(st0['master'])]); time.sleep(0.6); mq(); time.sleep(0.3)
    check('AVB_NOTEOFF + AVB_MPANIC -> silent', mq()['voices'] == 0)
else:
    print('SKIP  MIDI part (synth not loaded)')
# ---- v0.4 songs (silent: song volume 0) ----
def sstat():
    r = query(bytes(AVB_SONGSTAT), 8); assert len(r) == 8 and r == frame(0x36, *r[3:7]), r.hex(' ')
    return dict(state=r[3] & 0x7F, loop=r[3] >> 7, song=r[4], vol=r[5], tempo=r[6])
if query(frame(0x37), 8)[3:4] not in (b'', b'\x00'):
    service([AVB_SONGVOL(0), AVB_SONGTEMPO(120), AVB_SONG(2, 1)])
    t0 = time.time()
    while sstat()['state'] == 3 and time.time() - t0 < 20: time.sleep(0.2)
    st = sstat(); check('AVB_SONG 2 loop -> playing, AVB_SONGSTAT reply', st['state'] == 1 and st['loop'] == 1 and st['song'] == 2 and st['vol'] == 0 and st['tempo'] == 120, st)
    service([AVB_PLAY(1), AVB_LOOP(4)]); time.sleep(0.1); check('sfx alongside song', status()['mask'] != 0)
    service([AVB_SONGPAUSE]); time.sleep(0.1); check('AVB_SONGPAUSE', sstat()['state'] == 2)
    service([AVB_SONGRESUME]); time.sleep(0.1); check('AVB_SONGRESUME', sstat()['state'] == 1)
    service([AVB_SONGSTOP(5)]); time.sleep(0.1); check('AVB_SONGSTOP fade still playing', sstat()['state'] == 1)
    time.sleep(0.8); check('AVB_SONGSTOP 0.5 s fade -> stopped', sstat()['state'] == 0)
    service([AVB_SONG(1, 0), AVB_STOPALL]); time.sleep(0.3); st = sstat()
    check('AVB_STOPALL stops song + sfx', st['state'] == 0 and status()['mask'] == 0, st)
    service([AVB_SONGVOL(255), AVB_SONGTEMPO(0), AVB_MASTER(st0['master'])])
else:
    print('SKIP  song part (no songs)')
print('ALL PASS' if ok else 'SOME FAILED'); sys.exit(0 if ok else 1)

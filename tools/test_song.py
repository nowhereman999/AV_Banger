#!/usr/bin/env python3
"""v0.4 song player protocol test over the control socket (same parser as the UART).
Master volume is set to 0 for the test (synth peak is measured before the master bus),
so nothing is heard. Checks: version 0.4, song count, short cmds 60-65 and AA 30-37
frames, play/loop/pause/resume/volume/tempo/fade-stop/stop, live MIDI (5C) and looping
sample voices alongside a song, 54 stops the song, missing song -> stopped, parser sync.
Usage: python3 test_song.py [sock] [--wait 40]"""
import socket, sys, time, argparse
ap = argparse.ArgumentParser(); ap.add_argument('sock', nargs='?', default='/tmp/cocomixer.sock')
ap.add_argument('--wait', type=float, default=40); a = ap.parse_args()
def frame(cmd, *d):
    b = bytes([0xAA, cmd, len(d), *d]); return b + bytes([sum(b) & 0xFF])
s = socket.socket(socket.AF_UNIX); s.connect(a.sock); s.settimeout(0.5)
def query(f, n):
    s.sendall(f); r = b''
    try:
        while len(r) < n:
            chunk = s.recv(n - len(r))
            if not chunk: break
            r += chunk
    except socket.timeout: pass
    return r
def st():
    r = query(frame(0x36), 8); assert len(r) == 8 and r == frame(0x36, *r[3:7]), r.hex(' ')
    return dict(state=r[3] & 0x7F, loop=r[3] >> 7, song=r[4], vol=r[5], tempo=r[6])
def info():
    r = query(frame(0x37), 8); assert len(r) == 8 and r == frame(0x37, *r[3:7]), r.hex(' ')
    return dict(count=r[3], type=r[4], font=r[5], voices=r[6])
def midi():
    r = query(frame(0x2E), 12); return dict(voices=r[4], ev=r[5] << 16 | r[6] << 8 | r[7], peak=r[8] << 8 | r[9])
def wait_state(want, t):
    t0 = time.time()
    while time.time() - t0 < t:
        x = st()
        if x['state'] == want: return x, time.time() - t0
        time.sleep(0.1)
    return st(), time.time() - t0
ok = True
def check(name, c, info=''):
    global ok; ok &= bool(c); print(f"{'PASS' if c else 'FAIL'}  {name} {info}")

check('version 0.5', query(frame(0x2B), 6) == frame(0x2B, 0, 5))
r = query(frame(0x2A), 11); master = r[8] if len(r) == 11 else 255
s.sendall(b'\x5B\x00')                                    # master 0: silent test
i = info(); check('song count >= 3 (201-203 from songs/)', i['count'] >= 3, i)
check('idle state stopped', st()['state'] == 0)
s.sendall(b'\x60\xC9\x01')                                # play song 201 looped
x = st(); check('60 n f -> loading/playing', x['state'] in (1, 3) and x['song'] == 201, x)
x, dt = wait_state(1, a.wait); check('song 201 playing (looped)', x['state'] == 1 and x['loop'] == 1, f"{x} after {dt:.1f} s")
for _ in range(40):                                       # songs may open with a short rest
    time.sleep(0.25); m = midi()
    if m['voices'] > 0 and m['peak'] > 300: break
i = info()
check('song makes sound (synth voices, peak)', m['voices'] > 0 and m['peak'] > 300, m)
check('font ready, type reported', i['font'] == 1 and i['type'] in (0, 1, 2), i)
# sample voices alongside
s.sendall(b'\x41\x03\x41\x05' + b'\x10\x07'); time.sleep(0.3)
r = query(frame(0x2A), 11); mask = r[3] << 8 | r[4]
check('looping + one-shot sample voices start during song', bin(mask).count('1') >= 2, hex(mask))
# live MIDI on channel 0 alongside
e0 = midi()['ev']; s.sendall(bytes([0x5C, 3, 0x90, 72, 100, 0x5C, 3, 0x80, 72, 0])); time.sleep(0.2)
check('live MIDI (5C) still delivered during song', midi()['ev'] - e0 == 2)
s.sendall(b'\x5E'); time.sleep(0.3)
check('5E panic leaves the song playing', st()['state'] == 1)
s.sendall(b'\x64\x40\x65\x96'); time.sleep(0.2); x = st()
check('64 vol / 65 tempo', x['vol'] == 0x40 and x['tempo'] == 150, x)
s.sendall(frame(0x34, 200) + frame(0x35, 0)); time.sleep(0.2); x = st()
check('AA 34 vol / AA 35 tempo(0=100)', x['vol'] == 200 and x['tempo'] == 100, x)
s.sendall(b'\x62'); time.sleep(0.3); x = st(); check('62 pause', x['state'] == 2, x)
time.sleep(1.0); m = midi(); time.sleep(0.6); m = midi()
# This protocol meter merges song and live MIDI. The preceding live note/panic
# leaves a quiet reverb/filter tail in the independent live synth. Allow only
# 32 PCM units (about -60 dBFS) here; test_integration.py separately requires
# every song-only paused PCM sample to equal zero and exact resumed continuity.
check('paused: combined MIDI bus below -60 dBFS (held song voices preserved)', m['peak'] <= 32, m)
s.sendall(b'\x63'); time.sleep(0.3); x = st(); check('63 resume', x['state'] == 1, x)
time.sleep(1.0); check('resumed: sounding again', midi()['voices'] > 0)
s.sendall(b'\x61\x0A'); time.sleep(0.3); x = st()
check('61 fade 1.0 s: still playing while fading', x['state'] == 1, x)
x, dt = wait_state(0, 3); check('fade ends -> stopped', x['state'] == 0 and 0.4 < dt + 0.3 < 2.0, f"{dt + 0.3:.2f} s")
s.sendall(frame(0x30, 202, 0)); x, dt = wait_state(1, a.wait)
check('AA 30 play song 202 once', x['state'] == 1 and x['song'] == 202 and x['loop'] == 0, f"{x} after {dt:.1f} s")
s.sendall(frame(0x32)); time.sleep(0.3); check('AA 32 pause', st()['state'] == 2)
s.sendall(frame(0x33)); time.sleep(0.3); check('AA 33 resume', st()['state'] == 1)
s.sendall(frame(0x31)); time.sleep(0.3); check('AA 31 stop now', st()['state'] == 0)
s.sendall(b'\x60\xCB\x01'); x, dt = wait_state(1, a.wait); check('song 203 looped', x['state'] == 1 and x['song'] == 203, x)
s.sendall(b'\x60\xC9\x01'); x, dt = wait_state(1, a.wait)
time.sleep(0.2); x = st(); check('switch song while playing', x['state'] == 1 and x['song'] == 201, f"{x} {dt:.1f} s")
s.sendall(b'\x54'); time.sleep(0.3); x = st(); r = query(frame(0x2A), 11)
check('54 stop everything stops song + sfx', x['state'] == 0 and r[3] == 0 and r[4] == 0, x)
s.sendall(b'\x60\x63\x00'); time.sleep(1.0); check('missing song 99 -> stopped', st()['state'] == 0)
s.sendall(b'\x00\x6E\x7F'); check('parser in sync (reserved 6E/7F)', query(frame(0x2B), 6) == frame(0x2B, 0, 5))
s.sendall(b'\x64\xFF\x65\x64' + bytes([0x5B, master]))
print('SONG TEST', 'OK' if ok else 'FAILED'); sys.exit(0 if ok else 1)

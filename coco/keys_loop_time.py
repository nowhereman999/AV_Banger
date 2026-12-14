#!/usr/bin/env python3
"""keys_loop_time.py - time the AVBKEYB type loop in the patched cycle-exact XRoar
(real CoCo 3 BASIC ROM) with a Python 'Pi' that answers KEY / MOUSE after 20 ms,
like avbangerd in BASIC mode.

  keys_loop_time.py [SECONDS] [NKEYS]

Builds a short program that loads AVBRX from coco/basic/AVBKEYB.BAS and runs the
current type loop (lines 420-480). NKEYS (default 0) is how many letters to
return starting at MARK START, then empty KEY replies. Needs the patched XRoar
(-serial-fd, printer-ready) and Tandy ROMs (coco3.rom) in ROMS; env KEY, ROMS,
XROAR. Not part of the test suite (needs ROMs). Measured 30 Nov 2026: see
docs/CODEX_GUIDE.md feature/avbkeys-type-speed and docs/BASIC.md.
"""
import os, re, socket, subprocess, sys, tempfile, time

secs = float(sys.argv[1]) if len(sys.argv) > 1 else 20.0
give_keys = int(sys.argv[2]) if len(sys.argv) > 2 else 0
root = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
src = open(os.path.join(root, 'coco', 'basic', 'AVBKEYB.BAS')).read()
# Keep AVBRX loader + DATA (1000+) and the type loop (420-480).
avbrx, loop = [], []
for raw in src.splitlines():
    m = re.match(r'^(\d+)\s*(.*)$', raw)
    if not m:
        continue
    n = int(m.group(1))
    if n >= 1000:
        avbrx.append(raw)
    elif 420 <= n <= 480:
        loop.append(raw)
if not avbrx or not loop:
    sys.exit('could not extract AVBRX / type loop from AVBKEYB.BAS')
prog = '\n'.join([
    '10 REM AVBKEYB type-loop timing (no pair)',
    '20 CLEAR 500,&H7DFF',
    '30 POKE 149,0:POKE 150,1:PRINT #-2,"BASIC MODE"',
    '40 GOSUB 1000:DEFUSR0=&H7E00',
    '50 PRINT #-2,"MARK START"',
] + loop + avbrx) + '\n'

def frame(words, cmd=0x2E):
    d = b''.join((w & 0xFFFF).to_bytes(2, 'big') for w in words)
    body = bytes([len(d), cmd]) + d
    return b'\x7e' + body + bytes([(-sum(body)) & 0xFF])

text = prog.replace('\r\n', '\n').replace('\n', '\r') + '\rRUN\r'
tf = tempfile.NamedTemporaryFile('w', suffix='.txt', delete=False, newline=''); tf.write(text); tf.close()
s1, s2 = socket.socketpair()
env = dict(os.environ, SDL_VIDEODRIVER='offscreen', SDL_AUDIODRIVER='dummy', XROAR_SERIAL_PRINTER_READY='1')
x = subprocess.Popen(
    [os.environ.get('XROAR', '/workspace/xroar/src/xroar'), '-ui', 'sdl', '-ao', 'null',
     '-machine', 'coco3', '-rompath', os.environ.get('ROMS', '/workspace/tpltest/roms'),
     '-no-cart', '-load-text', tf.name, '-serial-fd', str(s2.fileno())],
    pass_fds=(s2.fileno(),),
    stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env)
s2.close(); s1.settimeout(0.01)
t0 = time.time(); buf = b''; log = []; pend = []; keys_left = give_keys
try:
    while time.time() - t0 < secs and x.poll() is None:
        try:
            c = s1.recv(256)
            if not c:
                break
            buf += c
        except socket.timeout:
            pass
        now = time.time()
        while b'\r' in buf:
            line, buf = buf.split(b'\r', 1)
            line = line.decode('latin1')
            log.append((now - t0, line))
            if line == 'KEY':
                if keys_left > 0:
                    keys_left -= 1
                    rem = keys_left
                    ch = ord('A') + (give_keys - 1 - rem) % 26
                    pend.append((now + 0.020, frame([ch, rem, 0, 0])))
                else:
                    pend.append((now + 0.020, frame([0, 0, 0, 0])))
            elif line == 'MOUSE' or line.startswith('MOUSE '):
                pend.append((now + 0.020, frame([32, 32, 0, 0])))
        for p in list(pend):
            if time.time() >= p[0]:
                s1.sendall(b'\xff' + p[1]); pend.remove(p)
finally:
    x.terminate(); x.wait(timeout=3); os.unlink(tf.name)

def ivs(times):
    return [b - a for a, b in zip(times, times[1:])]

mark = next((t for t, l in log if l == 'MARK START'), None)
keys = [t for t, l in log if l == 'KEY' and (mark is None or t > mark)]
mice = [t for t, l in log if (l == 'MOUSE' or l.startswith('MOUSE ')) and (mark is None or t > mark)]
print('lines', len(log), 'give_keys', give_keys, 'after MARK START: KEY', len(keys), 'MOUSE', len(mice))
if mark is not None:
    for t, l in log:
        if t >= mark and t <= mark + 1.5:
            print('%7.3f %s' % (t, l))
    print('...')
    for t, l in log[-6:]:
        print('%7.3f %s' % (t, l))
if len(keys) > 3:
    iv = ivs(keys)
    print('KEY interval ms: mean %.1f min %.1f max %.1f -> %.2f keys/s' % (
        1000 * sum(iv) / len(iv), 1000 * min(iv), 1000 * max(iv), len(iv) / (keys[-1] - keys[0])))
if give_keys and len(keys) > give_keys + 1:
    # first give_keys KEY intervals are the drain burst (KEY n to KEY n+1 while letters remain)
    burst = ivs(keys[:give_keys + 1])  # include last letter -> first empty, or just among letters
    # intervals among the first give_keys KEY polls (while letters are being returned)
    burst = ivs(keys[:give_keys])
    if burst:
        print('DRAIN (first %d keys) interval ms: mean %.1f min %.1f max %.1f -> %.2f keys/s' % (
            give_keys, 1000 * sum(burst) / len(burst), 1000 * min(burst), 1000 * max(burst),
            len(burst) / (keys[give_keys - 1] - keys[0])))
    idle = ivs([t for t in keys if t >= keys[give_keys]])
    if len(idle) > 2:
        print('IDLE after drain interval ms: mean %.1f min %.1f max %.1f' % (
            1000 * sum(idle) / len(idle), 1000 * min(idle), 1000 * max(idle)))
if len(mice) > 3:
    iv = ivs(mice)
    print('MOUSE interval ms: mean %.1f min %.1f max %.1f' % (
        1000 * sum(iv) / len(iv), 1000 * min(iv), 1000 * max(iv)))

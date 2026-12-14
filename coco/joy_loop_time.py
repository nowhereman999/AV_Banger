#!/usr/bin/env python3
"""joy_loop_time.py (REV-13) - run a BASIC program in the patched cycle-exact XRoar (real CoCo 3 BASIC ROM) with a Python 'Pi':
logs every PRINT #-2 line with its time, answers JOY queries like avbangerd in BASIC mode.
usage: joy_loop_time.py PROGRAM.BAS SECONDS [pi_extra_ms] [jx jy btn dpad]   (env KEY, ROMS, XROAR)
Needs the patched XRoar (-serial-fd, printer-ready) and Tandy ROMs (coco3.rom) in ROMS; the Pi is this script: it answers
JOY 0,2 / JOY 0 / JOY 0,3[,n] after 20 ms like avbangerd in BASIC mode (the answer's wire time is paced by XRoar; the real
Pi also waits the 20 ms gap, wire time + 5 ms and TEMT before READY, which a CoCo loop rarely waits for). Not part of the
test suite (needs ROMs). Prints the loop interval of the JOY lines and the first/last lines with their times.
Measured Nov 28 2026: see docs/CODEX_GUIDE.md REV-13."""
import os, socket, subprocess, sys, time, tempfile
prog, secs = sys.argv[1], float(sys.argv[2])
extra = float(sys.argv[3]) / 1000 if len(sys.argv) > 3 else 0.0
vals = [int(v) for v in sys.argv[4:8]] if len(sys.argv) > 7 else [127, 0, 0, 0]
def frame(words, cmd=0x1A):
    d = b''.join((w & 0xFFFF).to_bytes(2, 'big') for w in words)
    body = bytes([len(d), cmd]) + d
    return b'\x7e' + body + bytes([(-sum(body)) & 0xFF])
text = open(prog).read().replace('\r\n', '\n').replace('\n', '\r') + '\rRUN\r' + os.environ.get('KEY', 'N')
tf = tempfile.NamedTemporaryFile('w', suffix='.txt', delete=False, newline=''); tf.write(text); tf.close()
s1, s2 = socket.socketpair()
env = dict(os.environ, SDL_VIDEODRIVER='offscreen', SDL_AUDIODRIVER='dummy', XROAR_SERIAL_PRINTER_READY='1')
x = subprocess.Popen([os.environ.get('XROAR', '/workspace/xroar/src/xroar'), '-ui', 'sdl', '-ao', 'null', '-machine', 'coco3', '-rompath', os.environ.get('ROMS', '/workspace/tpltest/roms'),
                      '-no-cart', '-load-text', tf.name, '-serial-fd', str(s2.fileno())], pass_fds=(s2.fileno(),),
                     stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env)
s2.close(); s1.settimeout(0.01)
t0 = time.time(); buf = b''; log = []; pend = []
try:
    while time.time() - t0 < secs and x.poll() is None:
        try:
            c = s1.recv(256)
            if not c: break
            buf += c
        except socket.timeout: pass
        now = time.time()
        while b'\r' in buf:
            line, buf = buf.split(b'\r', 1); line = line.decode('latin1'); log.append((now - t0, line))
            if line == 'JOY 0,2': pend.append((now + 0.020 + extra, frame([1, 0, 0, 0])))
            elif line.startswith('JOY 0,3'): pend.append((now + 0.020 + extra, frame([vals[0]//16, vals[1]//16, 0, 0])))
            elif line == 'JOY 0': pend.append((now + 0.020 + extra, frame(vals)))
        for p in list(pend):
            if time.time() >= p[0]: s1.sendall(b'\xff' + p[1]); pend.remove(p)
finally:
    x.terminate(); x.wait(timeout=3); os.unlink(tf.name)
joy = [t for t, l in log if l.startswith('JOY 0') and l != 'JOY 0,2']
print('lines', len(log), 'JOY queries', len(joy))
if len(joy) > 3:
    iv = [b - a for a, b in zip(joy, joy[1:])]
    print('loop interval ms: mean %.1f min %.1f max %.1f -> %.1f loops/s' % (1000 * sum(iv) / len(iv), 1000 * min(iv), 1000 * max(iv), len(iv) / (joy[-1] - joy[0])))
for t, l in log[:14]: print('%7.3f %s' % (t, l))
print('...'); 
for t, l in log[-6:]: print('%7.3f %s' % (t, l))
print('--- last 30 lines with deltas')
prev = None
for t, l in log[-30:]:
    print('%7.3f %+6.0f ms %s' % (t, 0 if prev is None else 1000 * (t - prev), l)); prev = t
dbl = sum(1 for (a, la), (b, lb) in zip(log, log[1:]) if la.startswith('JOY 0') and lb.startswith('JOY 0') and la != 'JOY 0,2')
print('RETRIES (JOY followed by JOY, answer missed):', dbl)

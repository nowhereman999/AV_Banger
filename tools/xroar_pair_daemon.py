#!/usr/bin/env python3
"""xroar_pair_daemon.py - run a BASIC program in the patched XRoar (real CoCo 3 BASIC ROM, AVBRX timing)
against the REAL avbangerd (pty, BASIC 9600, fake pair backend, FIFO evdev mouse/keyboard via joyshim).
GPL-2.0-or-later. Not part of the quick suite (needs the patched XRoar and Tandy ROMs).

  xroar_pair_daemon.py PROGRAM [--delay MS] [--secs S] [--hid mouse|keyboard|none] [--expect ...]

AVB_PAIR_LOAD_DELAY_MS=--delay models the live bluetoothctl cost of one paired-list load (about 2.2 s with
3 devices on the Pi 3). The fake paired list is the Pi's: MX Master 3, Magic Keyboard with Numeric Keypad,
NVIDIA SHIELD Remote. At the end the 32x16 text screen is read over XRoar's GDB stub and printed.
--expect "TEXT" (repeatable) must be on the screen; --reject "TEXT" must not. Exit 0 = all expectations met.
env: XROAR (default /workspace/xroar/src/xroar), ROMS (default /workspace/tpltest/roms).
"""
import argparse, os, socket, subprocess, sys, tempfile, threading, time, select
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from test_basic_daemon import Run

ap = argparse.ArgumentParser()
ap.add_argument('prog'); ap.add_argument('--delay', type=int, default=2200); ap.add_argument('--secs', type=float, default=90)
ap.add_argument('--hid', default='mouse'); ap.add_argument('--expect', action='append', default=[])
ap.add_argument('--reject', action='append', default=[]); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd'))
ap.add_argument('--aligned', action='store_true', help='fail on any misaligned answer')
ap.add_argument('--window', type=int, default=60, help='AVB_PAIR_WINDOW seconds (short: the window times out and the program takes its exit path)')
a = ap.parse_args()

td = tempfile.mkdtemp(prefix='avbxpd-'); shim = os.path.join(td, 'joyshim.so')
subprocess.run(['gcc', '-shared', '-fPIC', '-O1', '-o', shim, os.path.join(HERE, 'joyshim.c'), '-ldl'], check=True)
jd = os.path.join(td, 'input'); os.makedirs(jd)
hidfd = None
if a.hid in ('mouse', 'keyboard'):
    nm = 'event6' if a.hid == 'mouse' else 'event8'
    os.mkfifo(os.path.join(jd, nm)); hidfd = os.open(os.path.join(jd, nm), os.O_RDWR)
pd = os.path.join(td, 'pair'); os.makedirs(pd)
open(os.path.join(pd, 'ready'), 'w').write('1\n')
with open(os.path.join(pd, 'devices'), 'w') as f:
    f.write('02:00:00:00:00:02\tMX Master 3\t1\n')
    f.write('02:00:00:00:00:03\tMagic Keyboard with Numeric Keypad\t0\n')
    f.write('02:00:00:00:00:01\tNVIDIA SHIELD Remote\t1\n')
env = {'AVB_PAIR_FAKE': pd, 'AVB_HID_DIR': jd, 'AVB_JOY_DIR': jd, 'LD_PRELOAD': shim, 'AVB_TTS': 'off',
       'AVB_LOG_BASIC': '1', 'AVB_LOG_BASIC_RX': '1'}
if a.delay: env['AVB_PAIR_LOAD_DELAY_MS'] = str(a.delay)
env['AVB_PAIR_WINDOW'] = str(a.window)
r = Run(a.bin, ['-W', '100'], env)
r.w(b'\x80\xff\x00\x00\xf8')                      # 9600 burst: BASIC 9600, as the Pi sees a 9600 first character
assert r.wait_log('link: BASIC 9600', 3), r.log()[-500:]
r.w(b'BASIC MODE\r'); time.sleep(0.3); r.read(0.2)

src = open(os.path.join(ROOT, 'coco', 'basic', a.prog + '.BAS')).read()
text = src.replace('\r\n', '\n').replace('\n', '\r') + '\rRUN\r'
tf = tempfile.NamedTemporaryFile('w', suffix='.txt', delete=False, newline=''); tf.write(text); tf.close()
s1, s2 = socket.socketpair()
port = 20000 + os.getpid() % 20000
xenv = dict(os.environ, SDL_VIDEODRIVER='offscreen', SDL_AUDIODRIVER='dummy', XROAR_SERIAL_PRINTER_READY='1')
x = subprocess.Popen([os.environ.get('XROAR', '/workspace/xroar/src/xroar'), '-ui', 'sdl', '-ao', 'null', '-machine', 'coco3',
                      '-rompath', os.environ.get('ROMS', '/workspace/tpltest/roms'), '-no-cart', '-load-text', tf.name,
                      '-serial-fd', str(s2.fileno()), '-gdb', '-gdb-port', str(port)], pass_fds=(s2.fileno(),),
                     stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=xenv)
s2.close(); s1.setblocking(False)
t0 = time.time(); log = []; buf = b''; stop = False
def T(): return time.time() - t0
def pump():
    global buf
    while not stop:
        rl, _, _ = select.select([s1, r.m], [], [], 0.01)
        if s1 in rl:
            try: c = s1.recv(512)
            except BlockingIOError: c = b''
            if c:
                os.write(r.m, c.replace(b'\xff', b'\xff\xff')); buf += c
                while b'\r' in buf:
                    line, buf = buf.split(b'\r', 1); log.append((T(), 'coco', line.decode('latin1')))
        if r.m in rl:
            try: d = os.read(r.m, 512)
            except OSError: d = b''
            if d:
                s1.sendall(d); log.append((T(), 'pi', d.hex()))
th = threading.Thread(target=pump, daemon=True); th.start()

def gdb_screen(poke=None, cont=False):
    """Halt, read the 32x16 text screen at $400 (and poke bytes {addr: value}), optionally continue."""
    g = socket.create_connection(('127.0.0.1', port), timeout=3)
    def pkt(p):
        g.sendall(b'$' + p + b'#' + b'%02x' % (sum(p) & 0xFF)); out = b''
        while True:
            out += g.recv(4096)
            i = out.find(b'$')
            if i >= 0 and b'#' in out[i:] and len(out) >= out.index(b'#', i) + 3:
                body = out[i + 1:out.index(b'#', i)]; g.sendall(b'+'); return body
    g.sendall(b'\x03'); time.sleep(0.2)
    try: g.recv(4096)
    except socket.timeout: pass
    body = pkt(b'm400,200')
    for ad, v in (poke or {}).items(): pkt(b'M%x,1:%02x' % (ad, v))
    if cont: g.sendall(b'$c#63'); time.sleep(0.05)
    g.close()
    mem = bytes.fromhex(body.decode())
    rows = []
    for rr in range(16):
        s = ''
        for c in mem[rr * 32:rr * 32 + 32]:
            c &= 0x7F if c < 0x80 else 0xFF
            if c >= 0x80: s += '#'
            else:
                c6 = c & 0x3F
                s += chr(c6 + 0x40) if c6 < 0x20 else chr(c6)
        rows.append(s.rstrip())
    return rows

try:
    resets = 0
    while T() < a.secs and x.poll() is None:
        time.sleep(0.1)
        if any(l[1] == 'coco' and l[2] == 'RESET' for l in log):
            time.sleep(1.5); break
    screen = gdb_screen()
finally:
    stop = True; time.sleep(0.05)
    x.terminate()
    try: x.wait(3)
    except Exception: x.kill()
    dlog = r.log(); r.stop(); os.unlink(tf.name)

print(f'program {a.prog}, AVB_PAIR_LOAD_DELAY_MS={a.delay}, hid={a.hid}, {T():.1f} s')
for t, who, s in log:
    print(f'  {t:6.2f} {"CoCo>" if who == "coco" else "  <Pi"} {s}')
print('daemon log (pair / BASIC answer lines):')
for l in dlog.splitlines():
    if any(k in l for k in ('pair:', 'answer', 'BASIC: slow', 'RESET', 'too late')): print('   ', l[:170])
# Which answer did each question get? The CoCo takes the first frame that starts within its AVBRX wait
# (about 1.2 s at 0.89 MHz) after the line. A PAIR i answer carries i in word 10; PAIR 0 is a 4-word answer.
def words_of(h):
    b = bytes.fromhex(h)
    if len(b) < 5 or b[0] != 0xFF or b[1] != 0x7E: return None
    n = b[2]; body = b[4:4 + n]
    return [int.from_bytes(body[k:k + 2], 'big', signed=True) for k in range(0, len(body), 2)]
pis = [(t, words_of(s)) for t, who, s in log if who == 'pi']
mis = 0
print('question -> answer the CoCo could take (first frame within 1.2 s):')
for t, who, s in log:
    if who != 'coco' or not s.startswith('PAIR'): continue
    got = next((w for tp, w in pis if t <= tp <= t + 1.2 and w), None)
    bad = ''
    if got is not None:
        if s == 'PAIR 0' and len(got) != 4: bad = 'MISALIGNED (a PAIR i entry, word1=%d, read as the count)' % got[1]
        elif s[4:].isdigit() and (len(got) != 16 or got[10] != int(s[4:])): bad = 'MISALIGNED (answer is for %s)' % ('PAIR 0' if len(got) == 4 else 'PAIR%d' % got[10])
        elif s in ('PAIR', 'PAIR MOUSE', 'PAIR KEYBOARD', 'PAIR PAD') and len(got) == 16 and got[0] == 0: bad = 'MISALIGNED (a PAIR %d entry)' % got[10]
    mis += bool(bad)
    print(f'  {t:6.2f} {s:14s} -> {got[:4] if got else "NO ANSWER (-32768)"} {bad}')
print(f'misaligned answers: {mis}')
print('screen:')
for s in screen: print('  |' + s.ljust(32) + '|')
whole = '\n'.join(screen); ok = True
if a.aligned:
    ok &= mis == 0; print(('  OK   ' if mis == 0 else '  FAIL ') + 'no misaligned answers')
for e in a.expect:
    good = e in whole; ok &= good; print(('  OK   ' if good else '  FAIL ') + 'screen has ' + repr(e))
for e in a.reject:
    good = e not in whole; ok &= good; print(('  OK   ' if good else '  FAIL ') + 'screen lacks ' + repr(e))
print('ALL PASS' if ok else 'SOME FAILED'); sys.exit(0 if ok else 1)

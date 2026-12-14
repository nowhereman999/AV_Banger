#!/usr/bin/env python3
"""xroar_keyb_mouse.py - run AVBKEYB / AVBMOUSE / AVBPAIR / AVBREMOT in the patched XRoar
(real CoCo 3 BASIC ROM) against a Python fake "Pi" that answers like avbangerd in BASIC mode.
GPL-2.0-or-later. Not part of the quick suite (needs the patched XRoar and Tandy ROMs).

  xroar_keyb_mouse.py SCENARIO [SECONDS]
  scenarios: keyb_paired keyb_pair mouse_paired mouse_wake mouse_pair mouse_drop remot_pair pair_pair

env: XROAR (default /workspace/xroar/src/xroar), ROMS (default /workspace/tpltest/roms).
Checks what the program SENT (lines on the printer port), in order: the window-start command
once, only bare PAIR retries, MOUSE 1 before MOUSE polls, RESET at the end, and so on.
REV-21 (1 Dec 2026): "already connected?" is word 3 of the MOUSE answer (bit 0 keyboard, bit 1 mouse),
not a PAIR 0 / PAIR i name search, and the exit sends one MOUSE (sync) and then RESET.
Exit 0 = all scenario checks passed.
"""
import os, socket, subprocess, sys, tempfile, time

root = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
scen = sys.argv[1] if len(sys.argv) > 1 else 'keyb_paired'
secs = float(sys.argv[2]) if len(sys.argv) > 2 else 60.0
prog_of = {'keyb': 'AVBKEYB', 'mouse': 'AVBMOUSE', 'remot': 'AVBREMOT', 'pair': 'AVBPAIR'}
prog = prog_of[scen.split('_')[0]]
src = open(os.path.join(root, 'coco', 'basic', prog + '.BAS')).read()

def frame(words, cmd):
    d = b''.join((w & 0xFFFF).to_bytes(2, 'big') for w in words)
    body = bytes([len(d), cmd]) + d
    return b'\xff\x7e' + body + bytes([(-sum(body)) & 0xFF])

def entry(name, idx, count, conn, st=0):
    w = [0] * 16
    w[0] = st; w[1] = len(name)
    for k, ch in enumerate(name.encode()[:16]):
        w[2 + k // 2] |= (ch << 8) if k % 2 == 0 else ch
    w[10] = idx; w[11] = count; w[12] = 0xC414; w[13] = 0x1106; w[14] = 0x3633; w[15] = conn
    return frame(w, 0x2A)

def pair4(st, sec=0): return frame([st, sec, 0, 0], 0x2A)
def found(name):
    w = [10, 55] + [0] * 14
    w[2] = len(name)
    for k, ch in enumerate(name.encode()[:16]):
        w[3 + k // 2] |= (ch << 8) if k % 2 == 0 else ch
    return frame(w, 0x2A)

class Pi:
    """scenario state machine: reply(line) -> bytes or None (drop the answer)"""
    def __init__(self, name):
        self.name = name; self.n = {}; self.drop_done = False
        self.keys = [ord(c) for c in 'HI'] ; self.sent_esc = False
    def cnt(self, k): self.n[k] = self.n.get(k, 0) + 1; return self.n[k]
    def flags(self):
        """REV-21 word 3 of KEY / MOUSE: bit 0 keyboard connected, bit 1 mouse connected."""
        s = self.name; m = self.n.get('MOUSE', 0)
        if s == 'keyb_paired': return 1
        if s == 'mouse_paired': return 2
        if s == 'mouse_wake': return 2 if m > 2 else 0      # the paired mouse wakes during the window
        if s == 'keyb_pair' or s == 'keyb_pair_drop': return 1 if self.n.get('KEY', 0) else 0
        if s in ('mouse_pair', 'mouse_drop'): return 2 if getattr(self, 'live', None) is not None else 0
        return 0
    def reply(self, line):
        s = self.name; c = self.cnt(line)
        if line.startswith('PAIR 0'): 
            if s in ('keyb_paired',): return frame([0, 1, 0, 0], 0x2A)
            if s == 'mouse_paired': return frame([0, 1, 0, 0], 0x2A)
            return frame([0, 0, 0, 0], 0x2A)
        if line == 'PAIR1':
            if s == 'keyb_paired': return entry('Magic Keyboard', 1, 1, 1)
            if s == 'mouse_paired': return entry('Magic Mouse', 1, 1, 1 if self.n['PAIR1'] > 2 else 0)
            return entry('x', 1, 1, 0, 5)
        if line in ('PAIR KEYBOARD', 'PAIR MOUSE', 'PAIR PAD'):
            if s.endswith('_drop') or s == 'keyb_pair' and False: pass
            if s == 'keyb_pair_drop' and not self.drop_done: self.drop_done = True; return None
            return pair4(1, 60)
        if line == 'PAIR':
            k = self.n['PAIR']
            if k < 3: return pair4(1, 55)
            if k == 3: return found('Magic Keyboard' if 'keyb' in s else 'Magic Mouse')
            return pair4(2)                        # sticky 2 (paired) after the CoCo never pressed Y
        if line == 'PAIR YES': return pair4(1, 50)
        if line == 'KEY':
            if self.keys: return frame([self.keys.pop(0), len(self.keys), 0, self.flags()], 0x2E)
            if c > 12 and not self.sent_esc: self.sent_esc = True; return frame([3, 0, 0, self.flags()], 0x2E)
            return frame([0, 0, 0, self.flags()], 0x2E)
        # 1 Dec 2026 layout: MOUSE 1 = recenter + read 0-255 (128,128); bare MOUSE = 0-255 position + buttons
        if line == 'MOUSE 1': self.live = 0; return frame([128, 128, 0, self.flags()], 0x2E)
        if line == 'MOUSE':
            k = self.n['MOUSE']
            if getattr(self, 'live', None) is not None:
                self.live += 1
                if s == 'mouse_drop' and self.live == 4: return None
            return frame([128 + 4 * (k % 20), 128 - 8 * (k % 10), 1 if k % 7 == 0 else 0, self.flags()], 0x2E)
        if line == 'REMOTE': return frame([0, 0, 0, 0], 0x2F)
        return None                                # BASIC MODE, RESET, STOP...

pi = Pi(scen)
text = src.replace('\r\n', '\n').replace('\n', '\r') + '\rRUN\r'
tf = tempfile.NamedTemporaryFile('w', suffix='.txt', delete=False, newline=''); tf.write(text); tf.close()
s1, s2 = socket.socketpair()
env = dict(os.environ, SDL_VIDEODRIVER='offscreen', SDL_AUDIODRIVER='dummy', XROAR_SERIAL_PRINTER_READY='1')
x = subprocess.Popen(
    [os.environ.get('XROAR', '/workspace/xroar/src/xroar'), '-ui', 'sdl', '-ao', 'null', '-machine', 'coco3',
     '-rompath', os.environ.get('ROMS', '/workspace/tpltest/roms'), '-no-cart', '-load-text', tf.name,
     '-serial-fd', str(s2.fileno())], pass_fds=(s2.fileno(),),
    stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env)
s2.close(); s1.settimeout(0.01)
t0 = time.time(); buf = b''; log = []; pend = []
try:
    while time.time() - t0 < secs and x.poll() is None:
        try:
            c = s1.recv(256)
            if not c: break
            buf += c
        except socket.timeout:
            pass
        now = time.time()
        while b'\r' in buf:
            line, buf = buf.split(b'\r', 1); line = line.decode('latin1')
            log.append((now - t0, line))
            r = pi.reply(line)
            if r: pend.append((now + 0.020, r))
        for p in list(pend):
            if time.time() >= p[0]: s1.sendall(p[1]); pend.remove(p)
        if log and log[-1][1] == 'RESET' and time.time() - t0 > 3 and scen != 'x':
            end = [l for _, l in log]
            if 'RESET' in end[-1:]: break
finally:
    x.terminate(); x.wait(timeout=3); os.unlink(tf.name)

lines = [l for _, l in log]
print('program', prog, 'scenario', scen, 'lines', len(lines), 'in %.1fs' % (time.time() - t0))
print(' '.join(lines[:60]) + (' ...' if len(lines) > 60 else ''))
ok = True
def check(name, cond):
    global ok; ok &= bool(cond); print('  OK  ' if cond else '  FAIL', name)

def idx(l, start=0):
    try: return lines.index(l, start)
    except ValueError: return -1

check('BASIC MODE first', lines[:1] == ['BASIC MODE'])
if scen == 'keyb_paired':
    check('REV-21 first question is MOUSE (word 3 bit 0 = keyboard connected); no PAIR 0 / PAIR1 at all',
          lines[2:3] == ['MOUSE'] and 'PAIR 0' not in lines and 'PAIR1' not in lines)
    check('no window start sent (PAIR KEYBOARD never sent)', 'PAIR KEYBOARD' not in lines)
    check('KEY polled (type loop)', lines.count('KEY') >= 3)
    check('REV-21 ended with one MOUSE (sync) then RESET, no PAIR 0', lines[-2:] == ['MOUSE', 'RESET'] and 'PAIR 0' not in lines)
elif scen in ('keyb_pair', 'keyb_pair_drop'):
    check('PAIR KEYBOARD sent exactly once', lines.count('PAIR KEYBOARD') == 1)
    check('only bare PAIR polls after the start', lines.count('PAIR') >= 3)
    check('no PAIR KEYS / PAIR PAD / PAIR MOUSE', not any(l in lines for l in ('PAIR KEYS', 'PAIR PAD', 'PAIR MOUSE')))
    check('ends in the type loop (KEY), then MOUSE (sync) and RESET', 'KEY' in lines and lines[-2:] == ['MOUSE', 'RESET'])
    check('REV-21 no PAIR 0 / PAIR i anywhere', not any(l == 'PAIR 0' or (l.startswith('PAIR') and l[4:].strip().isdigit()) for l in lines))
elif scen in ('mouse_paired', 'mouse_wake', 'mouse_pair', 'mouse_drop'):
    check('MOUSE 1 (recenter + read 128,128) before the MOUSE polls', idx('MOUSE 1') >= 0 and idx('MOUSE', idx('MOUSE 1') + 1) > idx('MOUSE 1'))
    check('no MOUSE 0 / MOUSE 2 (AVBMOUSE reads the 0-255 position)', 'MOUSE 0' not in lines and 'MOUSE 2' not in lines)
    check('MOUSE polled repeatedly', lines.count('MOUSE') >= 6)
    check('no KEY polls (mouse only)', 'KEY' not in lines)
    check('REV-21 no PAIR 0 / PAIR i anywhere (connected = word 3 bit 1)',
          not any(l == 'PAIR 0' or (l.startswith('PAIR') and l[4:].strip().isdigit()) for l in lines))
    if scen == 'mouse_paired':
        check('REV-21 connected mouse: first question MOUSE, PAIR MOUSE never sent', lines[2:3] == ['MOUSE'] and 'PAIR MOUSE' not in lines)
    elif scen == 'mouse_wake':
        check('PAIR MOUSE sent once, then the window loop sees bit 1 and goes to MOUSE 1',
              lines.count('PAIR MOUSE') == 1 and idx('MOUSE 1') > idx('PAIR MOUSE'))
    else:
        check('PAIR MOUSE sent exactly once', lines.count('PAIR MOUSE') == 1)
    if scen == 'mouse_drop':
        check('a dropped MOUSE answer is retried with MOUSE (no second MOUSE 1)', lines.count('MOUSE 1') == 1 and lines.count('MOUSE') >= 6)
elif scen in ('remot_pair', 'pair_pair'):
    start = 'PAIR PAD'
    check('PAIR PAD sent exactly once', lines.count(start) == 1)
    check('only bare PAIR polls after the start', lines.count('PAIR') >= 3)
print('ALL PASS' if ok else 'SOME FAILED')
sys.exit(0 if ok else 1)

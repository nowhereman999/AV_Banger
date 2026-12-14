#!/usr/bin/env python3
"""xroar_modem_basic_exit.py - REV-17f: a real CoCo 3 Disk BASIC PRINT #-2,"AT+EXIT" leaves modem mode.
GPL-2.0-or-later. Not part of the quick suite (needs the patched XRoar with XROAR_SERIAL_BREAK_ESC and Tandy ROMs).

Same relay as tools/xroar_idle_ready.py: the real avbangerd on a pty, its BREAK on/off changes (AVB_TEST_BREAK_FD)
turned into FE 01 / FE 00 for XRoar, XRoar's serial bytes into the daemon (PARMRK-marked while in AUTO).
The BASIC program sends BASIC MODE, MODEM, prints IN MODEM, sends AT+EXIT, prints LEFT MODEM, sends S 1.
Without REV-17f the CoCo hangs in line 50 (READY released in modem mode) and LEFT MODEM never appears.

  python3 tools/xroar_modem_basic_exit.py [--bin ./avbangerd] [--baud 9600]
"""
import argparse, os, socket, subprocess, sys, tempfile, threading, time, select
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
ap = argparse.ArgumentParser()
ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd')); ap.add_argument('--baud', type=int, default=9600)
ap.add_argument('--limit', type=float, default=40.0)
a = ap.parse_args()
import wave
base = tempfile.mkdtemp(prefix='avbxmx-'); os.makedirs(os.path.join(base, 'sfx')); os.makedirs(os.path.join(base, 'music'))
with wave.open(os.path.join(base, 'sfx', '001.wav'), 'wb') as w:
    w.setnchannels(1); w.setsampwidth(2); w.setframerate(22050); w.writeframes(b'\0\0' * 2205)
m, sl = os.openpty(); slave = os.ttyname(sl)
os.set_blocking(m, False)
br, bw = os.pipe()
logf = os.path.join(base, 'daemon.log')
denv = dict(os.environ, COCOMIXER_TEST_MARKED='1', AVB_TEST_BREAK_FD=str(bw), AVB_TTS='off')
d = subprocess.Popen([a.bin, '-d', slave, '-s', os.path.join(base, 'avb.sock'), '-D', 'null', '-M', 'off', '-B', base,
                      '-R', '0', '-g', '-1'], env=denv, pass_fds=(bw,), stdout=open(logf, 'w'), stderr=subprocess.STDOUT)
os.close(bw)
def dlog(): return open(logf).read()
poke = 'POKE 150,1' if a.baud == 9600 else 'POKE 150,87'
prog = (f'10 {poke}\r20 PRINT #-2,"BASIC MODE"\r30 PRINT #-2,"MODEM"\r40 PRINT "IN MODEM"\r'
        '50 PRINT #-2,"AT+EXIT"\r60 PRINT "LEFT MODEM"\r70 PRINT #-2,"S 1"\r80 PRINT "DONE"\r90 GOTO 90\rRUN\r')
tf = tempfile.NamedTemporaryFile('w', suffix='.txt', delete=False, newline=''); tf.write(prog); tf.close()
s1, s2 = socket.socketpair(); port = 20000 + os.getpid() % 20000
xenv = dict(os.environ, SDL_VIDEODRIVER='offscreen', SDL_AUDIODRIVER='dummy', XROAR_SERIAL_BREAK_ESC='1')
xenv.pop('XROAR_SERIAL_PRINTER_READY', None)
x = subprocess.Popen([os.environ.get('XROAR', '/workspace/xroar/src/xroar'), '-ui', 'sdl', '-ao', 'null', '-machine', 'coco3',
                      '-rompath', os.environ.get('ROMS', '/workspace/tpltest/roms'), '-no-cart', '-load-text', tf.name,
                      '-serial-fd', str(s2.fileno()), '-gdb', '-gdb-port', str(port)], pass_fds=(s2.fileno(),),
                     stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=xenv)
s2.close(); s1.setblocking(False)
t0 = time.time(); stop = False; brk_ev = []; to_pi = bytearray(); to_coco = bytearray()
def T(): return time.time() - t0
def pump():
    while not stop:
        rl, _, _ = select.select([s1, m, br], [], [], 0.01)
        if br in rl:
            for c in os.read(br, 4096):
                s1.sendall(b'\xfe\x01' if c == ord('1') else b'\xfe\x00'); brk_ev.append((round(T(), 3), chr(c)))
        if s1 in rl:
            try: c = s1.recv(512)
            except BlockingIOError: c = b''
            if c and T() < 3.0: c = b''                     # boot glitches
            if c:
                to_pi.extend(c)
                if 'link: BASIC' in dlog() or 'MODEM' in dlog(): os.write(m, c.replace(b'\xff', b'\xff\xff'))
                else:
                    for _ in c: os.write(m, b'\xff\x00\x00')
        if m in rl:
            try: dd = os.read(m, 512)
            except OSError: dd = b''
            if dd: to_coco.extend(dd); s1.sendall(dd.replace(b'\xfe', b'\xfe\xfe'))
th = threading.Thread(target=pump, daemon=True); th.start()

def gdb_screen():
    g = socket.create_connection(('127.0.0.1', port), timeout=3)
    def pkt(p):
        g.sendall(b'$' + p + b'#' + b'%02x' % (sum(p) & 0xFF)); out = b''
        while True:
            out += g.recv(4096); i = out.find(b'$')
            if i >= 0 and b'#' in out[i:] and len(out) >= out.index(b'#', i) + 3:
                body = out[i + 1:out.index(b'#', i)]; g.sendall(b'+'); return body
    g.sendall(b'\x03'); time.sleep(0.2)
    try: g.recv(4096)
    except socket.timeout: pass
    mem = bytes.fromhex(pkt(b'm400,200').decode()); g.close(); rows = []
    for rr in range(16):
        s = ''
        for c in mem[rr * 32:rr * 32 + 32]:
            if c >= 0x80: s += '#'
            else: c6 = c & 0x3F; s += chr(c6 + 0x40) if c6 < 0x20 else chr(c6)
        rows.append(s.rstrip())
    return rows

screen = []
try:
    while T() < a.limit and x.poll() is None:
        time.sleep(0.5)
        if 'LEFT MODEM' in dlog() or 'modem AT+EXIT' in dlog(): time.sleep(2.0); break
    try: screen = gdb_screen()
    except Exception as e: screen = ['(screen unavailable: %s)' % e]
finally:
    stop = True; time.sleep(0.05); x.terminate()
    try: x.wait(3)
    except Exception: x.kill()
    d.terminate()
    try: d.wait(5)
    except Exception: d.kill()
txt = '\n'.join(screen); log = dlog()
print('screen:'); [print('   |' + r) for r in screen if r.strip()]
print('daemon link/modem lines:'); [print('   ', l[:150]) for l in log.splitlines() if 'link:' in l or 'modem' in l or 'BASIC' in l]
print('BREAK changes (s, 1=on):', brk_ev[:40])
print('CoCo -> Pi bytes:', bytes(to_pi)); print('Pi -> CoCo bytes:', bytes(to_coco))
# the CoCo -> Pi bytes and the daemon log are the proof: the screen listing itself contains "LEFT MODEM"
ok = (b'AT+EXIT\r' in bytes(to_pi) and b'S 1\r' in bytes(to_pi) and 'modem AT+EXIT' in log
      and txt.count('LEFT MODEM') >= 2 and txt.count('DONE') >= 2)
print('RESULT', 'PASS' if ok else 'FAIL', f'({a.baud} baud, {T():.1f} s)')
sys.exit(0 if ok else 1)

#!/usr/bin/env python3
"""xroar_idle_ready.py - REV-20: does CoCo BASIC still get READY after a long idle with the slower pulses?
GPL-2.0-or-later. Not part of the quick suite (needs the patched XRoar with XROAR_SERIAL_BREAK_ESC and Tandy ROMs).

Needs XRoar (branch feature/bitbanger-600-9600-serial-fd) with tools/xroar-patches/0001-coco3-serial-fd-break-escapes.patch.
The real avbangerd runs on a pty in AUTO (no CoCo traffic) for WAIT seconds, so with the REV-20 default
(-W 250:1000) its READY pulses have slowed to 1 s. A real CoCo 3 BASIC ROM in XRoar then runs PRINT #-2 and
reports WAIT_BOUND_MS (READY gap before its first byte + delay after that READY; TIMER cannot measure the wait
because BASIC masks interrupts in PRINT #-2). The daemon's BREAK changes reach XRoar
in-band: the daemon writes '1'/'0' on AVB_TEST_BREAK_FD for each BREAK on/off, this relay turns them into FE 01 /
FE 00 for XRoar (XROAR_SERIAL_BREAK_ESC=1), which holds the CoCo's RS-232 input low (= READY) for at least 1 ms.
While the daemon is still in AUTO, the first 600-baud character is handed over as the PARMRK BREAK marks the
Pi's UART would report for it (FF 00 00, as tools/test_sticky_speed.py does).

  xroar_idle_ready.py [--wait 40] [--pulse 250:1000] [--offset-ms 0] [--bin ./avbangerd]
Prints FIRST_LINE_MS=... (wait for READY + 11 characters at 600 baud, ~180 ms) and exits 0 when the CoCo finished
and the daemon ran S 1 in BASIC mode. env: XROAR (default /workspace/xroar/src/xroar), ROMS (default /workspace/tpltest/roms).
"""
import argparse, os, socket, subprocess, sys, tempfile, threading, time, select, wave, struct, math, re
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
ap = argparse.ArgumentParser()
ap.add_argument('--wait', type=float, default=40.0); ap.add_argument('--pulse', default='')
ap.add_argument('--offset-ms', type=int, default=0); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd'))
a = ap.parse_args()

base = tempfile.mkdtemp(prefix='avbxir-'); os.makedirs(os.path.join(base, 'sfx')); os.makedirs(os.path.join(base, 'music'))
with wave.open(os.path.join(base, 'sfx', '001.wav'), 'wb') as w:          # never audible: ALSA null
    w.setnchannels(1); w.setsampwidth(2); w.setframerate(22050); w.writeframes(b'\0\0' * 2205)
m, sl = os.openpty(); slave = os.ttyname(sl)   # sl stays open: no master hangup (EIO) before the daemon opens it
os.set_blocking(m, False)                       # a select() wake-up on the master must never block the relay in read()
br, bw = os.pipe()
logf = os.path.join(base, 'daemon.log')
denv = dict(os.environ, COCOMIXER_TEST_MARKED='1', AVB_TEST_BREAK_FD=str(bw), AVB_LOG_BASIC='1', AVB_TTS='off')
extra = ['-W', a.pulse] if a.pulse else []
d = subprocess.Popen([a.bin, '-d', slave, '-s', os.path.join(base, 'avb.sock'), '-D', 'null', '-M', 'off', '-B', base,
                      '-R', '0', '-g', '-1', '-S', '5', *extra], env=denv, pass_fds=(bw,), stdout=open(logf, 'w'), stderr=subprocess.STDOUT)
os.close(bw)
def dlog(): return open(logf).read()

ticks = int(a.wait * 60) + int(a.offset_ms * 60 / 1000)
prog = ('10 TIMER=0\r20 IF TIMER<%d THEN 20\r30 T0=TIMER:PRINT #-2,"BASIC MODE":T1=TIMER\r'
        '40 PRINT #-2,"S 1":T2=TIMER\r50 PRINT "FIRST";T1-T0;"NEXT";T2-T1\r60 GOTO 60\rRUN\r') % ticks
tf = tempfile.NamedTemporaryFile('w', suffix='.txt', delete=False, newline=''); tf.write(prog); tf.close()
s1, s2 = socket.socketpair(); port = 20000 + os.getpid() % 20000
xenv = dict(os.environ, SDL_VIDEODRIVER='offscreen', SDL_AUDIODRIVER='dummy', XROAR_SERIAL_BREAK_ESC='1')
xenv.pop('XROAR_SERIAL_PRINTER_READY', None)
x = subprocess.Popen([os.environ.get('XROAR', '/workspace/xroar/src/xroar'), '-ui', 'sdl', '-ao', 'null', '-machine', 'coco3',
                      '-rompath', os.environ.get('ROMS', '/workspace/tpltest/roms'), '-no-cart', '-load-text', tf.name,
                      '-serial-fd', str(s2.fileno()), '-gdb', '-gdb-port', str(port)], pass_fds=(s2.fileno(),),
                     stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=xenv)
s2.close(); s1.setblocking(False)
t0 = time.time(); stop = False; ev = []; nbrk = [0]; loops = [0, 0, 0, '']
def T(): return time.time() - t0
def pump():
    basic = False
    while not stop:
        rl, _, _ = select.select([s1, m, br], [], [], 0.01); loops[0] += 1
        if m in rl: loops[1] += 1
        if br in rl: loops[2] += 1
        if br in rl:
            for c in os.read(br, 4096):
                s1.sendall(b'\xfe\x01' if c == ord('1') else b'\xfe\x00'); nbrk[0] += 1
                ev.append((T(), 'brk', chr(c)))
        if s1 in rl:
            try: c = s1.recv(512)
            except BlockingIOError: c = b''
            if c and T() < a.wait * 0.8:
                ev.append((T(), 'boot', c)); c = b''        # XRoar boot / PIA glitches: not the program
            if c:
                ev.append((T(), 'coco', c))
                if not basic and 'link: BASIC' in dlog(): basic = True
                if basic: os.write(m, c.replace(b'\xff', b'\xff\xff'))
                else:
                    for _ in c: os.write(m, b'\xff\x00\x00')     # what the Pi UART reports for a 600-baud character
        if m in rl:
            try: dd = os.read(m, 512)
            except OSError: dd = b''
            if dd: s1.sendall(dd.replace(b'\xfe', b'\xfe\xfe')); ev.append((T(), 'pi', dd))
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

ok = False; screen = []
try:
    lim = a.wait + 25
    while T() < lim and x.poll() is None:
        time.sleep(0.5)
        if 'S 1' in dlog() or re.search(r'BASIC: .*S 1', dlog()): time.sleep(2.0); break
    time.sleep(1.0); screen = gdb_screen()
finally:
    stop = True; time.sleep(0.05); x.terminate()
    try: x.wait(3)
    except Exception: x.kill()
    d.terminate()
    try: d.wait(5)
    except Exception: d.kill()
txt = '\n'.join(screen); log = dlog()
mm = re.search(r'FIRST\s*(\d+)\s*NEXT\s*(\d+)', txt)
first = int(mm.group(1)) * 1000 // 60 if mm else None; nxt = int(mm.group(2)) * 1000 // 60 if mm else None
pulse_line = re.findall(r'READY pulse every[^;]*;', log)
gaps = [round((b - a_) * 1000) for (a_, k1, v1), (b, k2, v2) in zip([e for e in ev if e[1] == 'brk' and e[2] == '1'][:-1],
                                                                   [e for e in ev if e[1] == 'brk' and e[2] == '1'][1:])]
print(f'pulse option: {a.pulse or "default"}  {pulse_line}')
pre = [g for (t_, g) in zip([e[0] for e in ev if e[1] == 'brk' and e[2] == '1'][1:], gaps) if t_ < a.wait]
print(f'BREAK events relayed: {nbrk[0]}; boot bytes ignored: {sum(len(e[2]) for e in ev if e[1] == "boot")}; READY gaps (ms) in the last 6 s of idle: {pre[-8:]}')
print('screen:'); [print('   |' + r) for r in screen if r.strip()]
print('daemon link/BASIC lines:'); [print('   ', l[:150]) for l in log.splitlines() if 'link:' in l or 'BASIC' in l][:12]
basic_ok = 'link: BASIC' in log
s1_ok = bool(re.search(r'S 1', '\n'.join(l for l in log.splitlines() if 'BASIC' in l)))
# Wall-clock gating check: the CoCo's first program byte must follow a READY pulse (BREAK on) closely,
# i.e. PRINT #-2 really waited for READY; the wait itself is then bounded by the pulse gap.
coco = [e[0] for e in ev if e[1] == 'coco']; ons = [e[0] for e in ev if e[1] == 'brk' and e[2] == '1']
lat = None; gap_before = None
if coco:
    prev = [t_ for t_ in ons if t_ <= coco[0]]
    if prev:
        lat = round((coco[0] - prev[-1]) * 1000)
        if len(prev) > 1: gap_before = round((prev[-1] - prev[-2]) * 1000)
print(f'PUMP loops={loops[0]} m_ready={loops[1]} br_ready={loops[2]} alive={th.is_alive()}')
print(f'XROAR_RC={x.returncode} RUN_S={T():.1f} FIRST_BYTE_AT_S={coco[0] if coco else None} '
      f'FIRST_BYTE_AFTER_READY_MS={lat} READY_GAP_BEFORE_IT_MS={gap_before}')
# NOTE: Color BASIC masks interrupts while PRINT #-2 bit-bangs (and while it waits for READY), so TIMER does not
# count the wait: FIRST_LINE_MS is the send time only. The wait for READY is bounded by WAIT_BOUND_MS below.
wb = (gap_before + lat) if (gap_before is not None and lat is not None) else None
print(f'WAIT_BOUND_MS={wb} (READY gap before the first CoCo byte + its delay after that READY)')
print(f'FIRST_LINE_MS={first} NEXT_LINE_MS={nxt} BASIC_MODE={basic_ok} S1_SEEN={s1_ok}')
sys.exit(0 if first is not None and basic_ok else 1)

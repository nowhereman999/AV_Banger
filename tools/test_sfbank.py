#!/usr/bin/env python3
"""test_sfbank.py - run-time sound banks (CAPS3 0200, frame 32), the start-up bank choice
(soundfonts/default.txt, fallback when the Apple bank is missing), AVBBANK.BAS and the DSK. Silent:
a private avbangerd on its own socket with ALSA "null" output and a capture file (as test_v1.py).
Never touches the serial port, ALSA hardware or another daemon.

  tools/test_sfbank.py [--bin ./avbangerd] [--keep DIR]

Needs soundfonts/AppleGS-vlc-compat.dls (see docs/APPLEGS_BANK.md); its second bank is a copy of the
same file at half the gain, so no big download is needed.
"""
import argparse, array, ctypes as C, math, os, re, shutil, socket, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'coco'))
from mkbasdsk import read_dsk, basic_file

ok_all = True
def check(name, cond, info=''):
    global ok_all
    ok_all &= bool(cond)
    print(f"{'PASS' if cond else 'FAIL'}  {name}  {info}", flush=True)

def frame(cmd, *d):
    b = bytes([len(d), cmd, *d])
    return b'\x7E' + b + bytes([(-sum(b)) & 0xFF])

class Daemon:
    runs = 0
    def __init__(self, bin_, base, extra=()):
        Daemon.runs += 1
        self.base = base
        self.sock = os.path.join(base, 'avb.sock'); self.cap = os.path.join(base, 'mix.raw')
        for f in (self.sock, self.cap):
            if os.path.exists(f): os.remove(f)
        env = dict(os.environ, COCOMIXER_TEST_PACE='1', COCOMIXER_TEST_CAPTURE=self.cap)
        self.logpath = os.path.join(base, f'daemon{Daemon.runs}.log'); self.log = open(self.logpath, 'w')
        self.p = subprocess.Popen([bin_, '-n', '-s', self.sock, '-D', 'null', '-B', base, '-X', '1', '-R', '0', *extra],
                                  env=env, stdout=self.log, stderr=subprocess.STDOUT)
        for _ in range(200):
            if os.path.exists(self.sock):
                try:
                    self.c = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); self.c.connect(self.sock); break
                except OSError: time.sleep(0.05)
            time.sleep(0.05)
        else: raise SystemExit('daemon did not start')
        self.c.settimeout(0.3)
    def send(self, b): self.c.sendall(b)
    def ask(self, cmd, *d):
        try:
            while self.c.recv(4096): pass
        except socket.timeout: pass
        self.send(frame(cmd, *d)); r = b''; t0 = time.time()
        while time.time() - t0 < 1.5:
            try: r += self.c.recv(4096)
            except socket.timeout: pass
            if len(r) >= 3 and len(r) >= r[1] + 4: break
        if len(r) >= 4 and r[0] == 0x7E and len(r) >= r[1] + 4 and sum(r[1:r[1] + 4]) & 0xFF == 0 and r[2] == cmd:
            return r[3:3 + r[1]]
        return None
    def words(self, *d):
        r = self.ask(0x32, *d)
        return None if r is None else [r[i] << 8 | r[i + 1] for i in range(0, len(r) - 1, 2)]
    def logtext(self):
        self.log.flush()
        return open(self.logpath, errors='replace').read()
    def wait_log(self, pat, secs=20):
        t0 = time.time()
        while time.time() - t0 < secs:
            if re.search(pat, self.logtext()): return True
            time.sleep(0.05)
        return False
    def frames(self): return os.path.getsize(self.cap) // 4 if os.path.exists(self.cap) else 0
    def alive(self): return self.p.poll() is None
    def stop(self):
        self.p.terminate()
        try: self.p.wait(10)
        except subprocess.TimeoutExpired: self.p.kill(); self.p.wait()
        self.log.close()

def rms(cap, a, b):
    with open(cap, 'rb') as f:
        f.seek(a * 4); d = array.array('h'); d.frombytes(f.read(max(0, b - a) * 4))
    return math.sqrt(sum(x * x for x in d) / len(d)) if d else 0.0

def name_of(w, at=3): return ''.join(chr(c) for c in w[at + 1:at + 1 + w[at]])

def live_level(d):
    """a C-major chord on piano for 0.5 s (short 28 = raw MIDI), RMS of the capture while it sounds"""
    # The selected bank name is available before asynchronous live-synth loading
    # completes. Use the protocol's MIDI-ready bit before sending note-ons.
    deadline = time.monotonic() + 10
    while time.monotonic() < deadline:
        status = d.ask(0x09)
        if status and status[0] & 2: break
        time.sleep(0.02)
    else:
        check('live MIDI becomes ready', False, d.logtext()[-600:])
        return 0
    d.send(bytes([0x28, 2, 0xC0, 0]) + bytes([0x28, 9, 0x90, 60, 100, 0x90, 64, 100, 0x90, 67, 100]))
    time.sleep(0.1); a = d.frames(); time.sleep(0.4); b = d.frames()
    d.send(bytes([0x28, 9, 0x80, 60, 0, 0x80, 64, 0, 0x80, 67, 0])); time.sleep(1.2)
    return rms(d.cap, a, b)

def setup(base, apple=True, listed_apple=True, default=None):
    sf = os.path.join(base, 'soundfonts'); os.makedirs(sf, exist_ok=True); os.makedirs(os.path.join(base, 'songs'), exist_ok=True)
    src = os.path.join(ROOT, 'soundfonts', 'AppleGS-vlc-compat.dls')
    for f in os.listdir(sf): os.remove(os.path.join(sf, f))
    if apple: shutil.copy(src, os.path.join(sf, 'AppleGS-vlc-compat.dls'))
    shutil.copy(src, os.path.join(sf, 'AppleB.dls'))
    shutil.copy(os.path.join(ROOT, 'songs', '201-avb-sunrise.mid'), os.path.join(base, 'songs', '201-avb-sunrise.mid'))
    lines = (['AppleGS-vlc-compat.dls 0.81 APPLEGS'] if listed_apple else []) + \
            ['AppleB.dls 0.405 APPLEB', 'Nope.sf2 0.81 NOPE', '# comment line', 'bad line here']
    open(os.path.join(sf, 'banks.txt'), 'w').write('\n'.join(lines) + '\n')
    if default: open(os.path.join(sf, 'default.txt'), 'w').write(default + '\n')
    return sf

def basic_tests():
    bas = open(os.path.join(ROOT, 'coco', 'basic', 'AVBBANK.BAS')).read()
    lines = {int(m.group(1)): m.group(2) for m in re.finditer(r'^(\d+) (.*)$', bas, re.M)}
    # AVBRX data count = values RESTORE skips before the live part
    rx = sum(len(v.split(',')) for n, v in ((n, l[5:]) for n, l in lines.items() if 1100 <= n < 2000 and l.startswith('DATA')))
    check('AVBBANK: RESTORE skips exactly the AVBRX bytes (303) before the live DATA', rx == 303 and 'FOR I=0 TO 302:READ V:NEXT' in bas, str(rx))
    # avbmode parser
    so = os.path.join(tempfile.mkdtemp(prefix='avbmode-'), 'libavbmode.so')
    # Link the parser in isolation on macOS too, as in test_basic.py.
    stub = os.path.join(os.path.dirname(so), 'pair_stub.c')
    with open(stub, 'w') as f:
        f.write('void pair_on_reset(void) {}\n')
    subprocess.check_call(['gcc', '-shared', '-fPIC', '-O1', '-std=gnu11', '-I', os.path.join(ROOT, 'src'),
                           os.path.join(ROOT, 'src', 'avbmode.c'), stub, '-o', so])
    lib = C.CDLL(so)
    lib.avbtext_parse.argtypes = [C.c_char_p, C.POINTER(C.c_uint8), C.c_uint, C.POINTER(C.c_uint), C.POINTER(C.c_uint)]
    def parse(s):
        out = (C.c_uint8 * 256)(); n = C.c_uint(); fl = C.c_uint()
        lib.avbtext_parse(s.encode(), out, 256, C.byref(n), C.byref(fl)); return bytes(out[:n.value]), fl.value
    data = []
    for n in sorted(lines):
        if n >= 2000 and lines[n].startswith('DATA'):
            data += re.findall(r'(-?\d+),"([^"]*)"', lines[n])
    ticks = [int(t) for t, _ in data]
    check('AVBBANK live DATA: ticks rise and end with -1', ticks[-1] == -1 and ticks[:-1] == sorted(ticks[:-1]) and len(ticks) > 10, str(ticks))
    allok = True; notes = set(); drums = 0
    for t, s in data[:-1]:
        b, fl = parse(s)
        good = fl == 0 and b[:1] == b'\x28' and len(b) == 2 + b[1] and b[1] <= 16
        msg = b[2:]; i = 0
        while good and i < len(msg):             # whole MIDI messages only, no running status
            st = msg[i]; ln = 2 if st & 0xF0 in (0xC0, 0xD0) else 3
            good = st >= 0x80 and i + ln <= len(msg) and all(x < 128 for x in msg[i + 1:i + ln])
            if good and st & 0xF0 == 0x90: notes.add((st & 15, msg[i + 1]))
            if good and st == 0x99: drums += 1
            i += ln
        if not good: allok = False; print('   bad', s, b.hex(), fl)
    check('AVBBANK live DATA: every MIDI line parses to short 28 with whole messages', allok)
    check('AVBBANK plays piano, strings, trumpet and drums', {c for c, _ in notes} >= {0, 1, 2, 9} and drums >= 8, f'{sorted(notes)} drums {drums}')
    offs = all(any(f'{0x80 + c},{n},0' in s for _, s in data) for c, n in notes if c != 9)
    check('AVBBANK: every melodic note is released', offs)
    for s, want in (('SOUNDFONT 3', '7e02320203'), ('SOUNDFONTS 2', '7e02320102'), ('SOUNDFONT', '7e013200'), ('SOUNDFONT 0', '7e02320200')):
        b, fl = parse(s); check(f'AVBBANK word "{s}"', fl == 0 and b.hex().startswith(want), b.hex())
    check('AVBBANK keys: R replay, N/space next, digits, Q quit (restores bank 0)',
          all(k in bas for k in ('A$="R"', 'A$="N"', 'A$=" "', 'A$>="0"', 'A$="Q"', '"SOUNDFONT 0"', 'POKE 150,87')))
    dsk = read_dsk(open(os.path.join(ROOT, 'coco', 'AVBBASIC.DSK'), 'rb').read())
    names = list(dsk)
    check('AVBBASIC.DSK has 23 programs, AVBBANK.BAS the 23rd', len(names) == 23 and names[22] == 'AVBBANK.BAS', str(names))
    check('DSK AVBBANK.BAS matches the tokenized source', 'AVBBANK.BAS' in dsk and dsk['AVBBANK.BAS'][2] == basic_file(bas))

def daemon_tests(bin_, base):
    # ---- 1. listed banks, switching, levels, DEFAULT
    sf = setup(base)
    d = Daemon(bin_, base)
    try:
        check('live bank ready', d.wait_log(r'soundfont: start-up bank 1 APPLEGS'), '')
        r = d.ask(0x1E); check('CAPS3 has 0200 (SOUNDFONT)', r and len(r) == 2 and (r[0] << 8 | r[1]) & 0x0200, r and r.hex())
        w = d.words(0)
        check('status: bank 1 APPLEGS ready, 3 listed, gain 81, no default', w and w[0] == 1 and w[1] == 0 and w[2] == 3
              and name_of(w) == 'APPLEGS' and w[12] == 2 and w[13] == 81 and w[14] == 0 and w[15] == 0, str(w))
        check('bad banks.txt line is logged and skipped', 'line 5 ignored' in d.logtext())
        w = d.words(1, 2)
        check('entry 2: APPLEB there, gain 41 (0.405), not current', w and w[0] == 2 and w[1] == 1 and name_of(w) == 'APPLEB'
              and w[12] == 3 and w[13] == 0 and w[14] == 41 and w[15] == 0, str(w))
        w = d.words(1, 3); check('entry 3: NOPE missing', w and w[1] == 0 and name_of(w) == 'NOPE' and w[15] == 0, str(w))
        w = d.words(1, 9); check('entry 9: status 5 (no entry)', w and w[15] == 5, str(w))
        lv1 = live_level(d); check('live MIDI audible on bank 1', lv1 > 100, f'{lv1:.0f}')
        n_load = d.logtext().count('loaded once')
        w = d.words(2, 2); check('SOUNDFONT 2 starts (status 0)', w and w[0] == 0 and w[1] == 2, str(w))
        check('switch logged and finished', d.wait_log(r'soundfont: bank 2 APPLEB ready in \d+ ms'))
        w = d.words(0)
        check('status: bank 2 APPLEB ready, 1 switch, gain 41', w and w[0] == 2 and w[1] == 0 and name_of(w) == 'APPLEB'
              and w[13] == 41 and w[14] == 1, str(w))
        w = d.words(1, 2); check('entry 2 is now current', w and w[13] == 1, str(w))
        lv2 = live_level(d); ratio = lv2 / lv1 if lv1 else 0
        check('live MIDI uses bank 2 and its gain (level ~0.5 of bank 1)', 0.4 < ratio < 0.62, f'{lv2:.0f} / {lv1:.0f} = {ratio:.3f}')
        check('the new bank was loaded once per execution domain', d.logtext().count('loaded once') == n_load + 2, d.logtext().count('loaded once'))
        d.send(bytes([0x18, 201, 0])); time.sleep(3.8); a = d.frames(); time.sleep(0.6); b = d.frames()   # song 201 (original CC0 tune) plays at once
        lvs = rms(d.cap, a, b)
        check('a song plays on the new bank', lvs > 50 and re.search(r'APPLEB|AppleB', d.logtext()) is not None, f'{lvs:.0f}')
        w = d.words(2, 1); d.wait_log(r'bank 1 APPLEGS ready')
        check('switch back during a song (status 0); the song stops', w and w[0] == 0 and d.wait_log(r'songs: bank .*AppleGS'), str(w))
        w = d.words(2, 3); check('SOUNDFONT 3 (file missing) -> 6', w and w[0] == 6, str(w))
        w = d.words(2, 9); check('SOUNDFONT 9 -> 5', w and w[0] == 5, str(w))
        w = d.words(3, 6, *b'APPLEB'); check("SOUNDFONT 'APPLEB' -> 0", w and w[0] == 0, str(w))
        check('... and it switches', d.wait_log(r'bank 2 APPLEB ready', 20))
        w = d.words(3, 3, *b'XYZ'); check("SOUNDFONT 'XYZ' -> 5", w and w[0] == 5, str(w))
        w = d.words(2, 0); check('SOUNDFONT 0 = start-up bank', w and w[0] == 0, str(w)); time.sleep(0.2)
        t0 = time.time()
        while time.time() - t0 < 15 and (d.words(0) or [0, 1])[1] == 1: time.sleep(0.1)
        w = d.words(0); check('back on APPLEGS', w and w[0] == 1 and w[1] == 0, str(w))
        # DEFAULT
        w = d.words(4, 2); dt = os.path.join(sf, 'default.txt')
        check('SOUNDFONT DEFAULT 2 writes default.txt = APPLEB', w and w[0] == 0 and w[3] == 2 and os.path.exists(dt)
              and 'APPLEB' in open(dt).read(), str(w))
        w = d.words(0); check('status shows default 2; the bank in use is unchanged', w and w[15] == 2 and w[0] == 1, str(w))
        w = d.words(4, 3); check('DEFAULT 3 (missing file) -> 6, default.txt kept', w and w[0] == 6 and 'APPLEB' in open(dt).read(), str(w))
        w = d.words(4, 9); check('DEFAULT 9 -> 5', w and w[0] == 5, str(w))
        check('daemon still alive', d.alive())
    finally:
        d.stop()
    # ---- 2. default.txt chooses the start-up bank
    d = Daemon(bin_, base)
    try:
        check('restart: default.txt picks APPLEB', d.wait_log(r'start-up bank APPLEB from .*default.txt') and d.wait_log(r'soundfont: start-up bank 2 APPLEB'))
        w = d.words(0); check('status: start-up bank is 2 APPLEB', w and w[0] == 2 and w[15] == 2, str(w))
        lv = live_level(d); check('live MIDI audible', lv > 50, f'{lv:.0f}')
        w = d.words(4, 0); check('DEFAULT 0 removes default.txt', w and w[0] == 0 and w[3] == 0 and not os.path.exists(os.path.join(sf, 'default.txt')), str(w))
    finally:
        d.stop()
    # ---- 3. default.txt naming a missing bank is ignored
    setup(base, default='NOPE')
    d = Daemon(bin_, base)
    try:
        check('default.txt NOPE (missing) ignored; AppleGS starts', d.wait_log(r'default.txt names NOPE, which is not there') and d.wait_log(r'start-up bank 1 APPLEGS'))
    finally:
        d.stop()
    # ---- 4. no Apple bank (a shipped image): first present bank in banks.txt
    setup(base, apple=False)
    d = Daemon(bin_, base)
    try:
        check('no AppleGS file: falls back to APPLEB from banks.txt', d.wait_log(r'is not there; start-up bank APPLEB') and d.wait_log(r'soundfont: start-up bank 2 APPLEB'))
        lv = live_level(d); check('... live MIDI works', lv > 50, f'{lv:.0f}')
        w = d.words(1, 1); check('... entry 1 APPLEGS shows missing', w and w[1] == 0 and name_of(w) == 'APPLEGS', str(w))
    finally:
        d.stop()
    # ---- 5. nothing there: the -F bank
    sf = setup(base, apple=False)
    os.remove(os.path.join(sf, 'AppleB.dls'))
    fb = os.path.join(base, 'fallback.dls'); shutil.copy(os.path.join(ROOT, 'soundfonts', 'AppleGS-vlc-compat.dls'), fb)
    d = Daemon(bin_, base, ('-F', fb))
    try:
        check('no listed bank there: uses the -F bank', d.wait_log(r'no bank in .*banks.txt is; using the -F bank'))
        lv = live_level(d); check('... live MIDI works on -F', lv > 50, f'{lv:.0f}')
        check('... daemon alive', d.alive())
    finally:
        d.stop()

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd')); ap.add_argument('--keep')
    a = ap.parse_args()
    basic_tests()
    if not os.path.exists(os.path.join(ROOT, 'soundfonts', 'AppleGS-vlc-compat.dls')):
        print('SKIP  daemon tests: soundfonts/AppleGS-vlc-compat.dls is not here (docs/APPLEGS_BANK.md)')
    else:
        base = a.keep or tempfile.mkdtemp(prefix='sfbank-')
        os.makedirs(base, exist_ok=True)
        daemon_tests(a.bin, base)
        if not a.keep: shutil.rmtree(base, ignore_errors=True)
    print('ALL PASS' if ok_all else 'SOME FAILED')
    sys.exit(0 if ok_all else 1)

if __name__ == '__main__': main()

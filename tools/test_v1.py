#!/usr/bin/env python3
"""AV_Banger 1.x (1.3) protocol + chip bus integration test (silent).

Starts a private avbangerd on its own socket with ALSA "null" output, paced in
real time, and with a raw copy of the mix written to a capture file, then drives
it over the socket with protocol 1.0 bytes and checks replies, events and the
captured audio. Never touches the serial port, ALSA hardware or another daemon.

  tools/test_v1.py [--bin ./avbangerd] [--long] [--keep DIR]
      --long   also play the test MOD (testassets/private, if present) to its loop point
"""
import argparse, array, math, os, re, shutil, socket, struct, subprocess, sys, tempfile, time, wave

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RATE = 44100
ok_all = True
def check(name, cond, info=''):
    global ok_all
    ok_all &= bool(cond)
    print(f"{'PASS' if cond else 'FAIL'}  {name}  {info}", flush=True)

def frame(cmd, *d):
    b = bytes([len(d), cmd, *d])
    return b'\x7E' + b + bytes([(-sum(b)) & 0xFF])

class Daemon:
    def __init__(self, bin_, base, proto='1', extra=()):
        self.sock = os.path.join(base, 'avb.sock'); self.cap = os.path.join(base, 'mix.raw')
        env = dict(os.environ, COCOMIXER_TEST_PACE='1', COCOMIXER_TEST_CAPTURE=self.cap)
        self.log = open(os.path.join(base, f'daemon-{proto}.log'), 'w')
        self.p = subprocess.Popen([bin_, '-n', '-s', self.sock, '-D', 'null', '-M', 'off', '-B', base, '-X', proto, '-R', '0', *extra],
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
    def ask(self, cmd, *d, n=None):
        try:
            while self.c.recv(4096): pass
        except socket.timeout: pass
        self.send(frame(cmd, *d)); r = b''; t0 = time.time()
        while time.time() - t0 < 1.0:
            try: r += self.c.recv(4096)
            except socket.timeout: pass
            if len(r) >= 3 and len(r) >= r[1] + 4: break
        if len(r) >= 4 and r[0] == 0x7E and len(r) >= r[1] + 4 and sum(r[1:r[1] + 4]) & 0xFF == 0 and r[2] == cmd:
            return r[3:3 + r[1]]
        return None
    def frames(self): return os.path.getsize(self.cap) // 4 if os.path.exists(self.cap) else 0
    def stop(self):
        self.p.terminate()
        try: self.p.wait(5)
        except subprocess.TimeoutExpired: self.p.kill(); self.p.wait()
        self.log.close()

def rms(cap, a, b):
    with open(cap, 'rb') as f:
        f.seek(a * 4); d = array.array('h'); d.frombytes(f.read(max(0, b - a) * 4))
    if not d: return 0.0
    return math.sqrt(sum(x * x for x in d) / len(d))

def chipstat(d):
    r = d.ask(0x03)
    if not r or len(r) != 11: return None
    return dict(state=r[0] & 3, loop=bool(r[0] & 0x80), tune=r[1] << 8 | r[2], sub=r[3], subs=r[4], fmt=r[5],
                pos=r[6] << 16 | r[7] << 8 | r[8], order=r[9], row=r[10])

def events(d):
    out = []
    while True:
        r = d.ask(0x04, 8)
        if not r or r[0] == 0: return out
        out += [tuple(r[1 + 4 * i:5 + 4 * i]) for i in range(r[0])]

def window(d, secs):
    a = d.frames(); time.sleep(secs); return a, d.frames()

# testassets/src/pmd_scale.m and mdx_scale.mdx are CC0 (made for AV_Banger by gen_pmd_scale.py
# and gen_mdx_scale.py in testassets/src)
PMD_TUNE = 'testassets/src/pmd_scale.m'
MDX_TUNE = 'testassets/src/mdx_scale.mdx'
# CoCo Musica II / Orchestra-90 scales (CC0, gen_musica_scale.py / gen_orch_scale.py)
MUS_TUNE = 'testassets/src/musica_scale.mus'
ORC_TUNE = 'testassets/src/orch_scale.orc'
ORC_COCO = 'testassets/src/orch_scale_coco'
SCALE_HZ = (261.63, 293.66, 329.63, 349.23, 392.00, 440.00, 493.88, 523.25)
MUS_NOTE_S = 8 * 192 / (894886.25 / 145)           # 8 x tempo 192 samples at 6171.6 Hz
# CoCo Bells & Whistles II (CC0, gen_bwii_scale.py): complete save, music-only save, backward jump
BW_SCALE = 'testassets/src/bwii_scale.bw2'
BW_MUSIC = 'testassets/src/bwii_music.bw2'
BW_LOOP = 'testassets/src/bwii_loop.bw2'
BW_CPU = 1789772.5                                  # Fast Play clock; 295 cycles per DAC sample
BW_RATE = BW_CPU / 295
def bw_table(of=0.0):                               # the program's pitch-table formula (BASIC line 75)
    qt = 31214.74003 * (1.0594631 ** of); t = [0] * 128
    for k in range(127, -1, -1): t[k] = int(min(qt, 32768)); qt /= 1.0594631
    return t
def bw_hz(word): return word * BW_RATE / 65536
ORC_NOTE_S = 0xC0 * 0.0029                          # NQ=C0 quarter with AV_Banger's time base

def cents_off(samples, rate, hz):
    """pitch of the strongest partial near hz, in cents (Goertzel scan +-60 cents)"""
    best = (-1, 0)
    for c in range(-60, 61, 4):
        f = hz * 2 ** (c / 1200); w = 2 * math.cos(2 * math.pi * f / rate); s1 = s2 = 0.0
        for x in samples: s1, s2 = x + w * s1 - s2, s1
        pw = s1 * s1 + s2 * s2 - w * s1 * s2
        if pw > best[0]: best = (pw, c)
    return best[1]

def wav_channel(path, ch):
    with wave.open(path) as w:
        d = array.array('h'); d.frombytes(w.readframes(w.getnframes())); return list(d[ch::2]), w.getframerate()

def check_render(root, base):
    """silent offline renders (tools/chiprender): pitch per note, length, one-shot fade"""
    cr = os.path.join(root, 'chiprender')
    if not os.path.exists(cr): check('chiprender built (CoCo scale renders)', False); return
    for name, src, note_s, end_s in (('Musica', MUS_TUNE, MUS_NOTE_S, 8 * MUS_NOTE_S + MUS_NOTE_S / 2),
                                     ('Orchestra-90', ORC_TUNE, ORC_NOTE_S, 8 * ORC_NOTE_S)):
        out = os.path.join(base, f'render-{name}.wav')
        r = subprocess.run([cr, os.path.join(root, src), '0', '30', out], capture_output=True, text=True)
        left, rate = wav_channel(out, 0)
        secs = len(left) / rate
        check(f'chiprender {name} scale: one-shot length', r.returncode == 0 and abs(secs - (end_s + 0.02)) < 0.01, f'{secs:.3f} s')
        offs = []
        for i, hz in enumerate(SCALE_HZ):
            a = int((i + 0.3) * note_s * rate); b = a + int(0.4 * note_s * rate)
            offs.append(cents_off(left[a:b], rate, hz))
        check(f'chiprender {name} scale: C4..C5 pitches within 8 cents', all(abs(c) <= 8 for c in offs), f'cents {offs}')
        tail = left[-int(0.004 * rate):]; pk = max(abs(x) for x in left)
        check(f'chiprender {name} scale: fades to silence at the end', max(abs(x) for x in tail) < 0.25 * pk and left[-1] == 0, f'last 4 ms peak {max(abs(x) for x in tail)} of {pk}')
    # Bells & Whistles II: own table (+12 semitones) in the complete save, cold-start table in the
    # music-only save; expected pitches come from the table words at the 295-cycle sample rate
    out = os.path.join(base, 'render-BWII.wav')
    r = subprocess.run([cr, os.path.join(root, BW_SCALE), '0', '30', out], capture_output=True, text=True)
    left, rate = wav_channel(out, 0); secs = len(left) / rate
    tick = 100 * 295 / BW_CPU; note_s = 16 * tick; end_s = 8 * note_s + 8 * tick
    check('chiprender BWII scale: one-shot length (cycle model)', r.returncode == 0 and abs(secs - (end_s + 0.02)) < 0.01, f'{secs:.3f} s, expected {end_s + 0.02:.3f}')
    t12 = bw_table(12); offs = []; nominal = []
    for i, m in enumerate(SCALE_HZ):
        code = (int(round(69 + 12 * math.log2(m / 440))) - 12 + 25) * 2
        hz = bw_hz(t12[code // 2])
        a = int((i + 0.3) * note_s * rate); b = a + int(0.4 * note_s * rate)
        offs.append(cents_off(left[a:b], rate, hz)); nominal.append(round(1200 * math.log2(hz / m), 1))
    check('chiprender BWII scale: pitches from the file\'s own table within 8 cents', all(abs(c) <= 8 for c in offs), f'cents {offs}')
    check('chiprender BWII scale: real hardware pitch is 37-46 cents flat of A=440 (288 vs 295 cycles)', all(-46 <= c <= -37 for c in nominal), f'{nominal}')
    tail = left[-int(0.004 * rate):]; pk = max(abs(x) for x in left)
    check('chiprender BWII scale: fades to silence at the end', max(abs(x) for x in tail) < 0.25 * pk and left[-1] == 0, f'last 4 ms peak {max(abs(x) for x in tail)} of {pk}')
    m_ = re.search(r'load ([0-9.]+)% of one core', r.stdout)
    check('chiprender BWII: CPU load under 0.5% of one core', m_ and float(m_.group(1)) < 0.5, m_ and m_.group(0))
    out = os.path.join(base, 'render-BWII-music.wav')
    r = subprocess.run([cr, os.path.join(root, BW_MUSIC), '0', '30', out], capture_output=True, text=True)
    left, rate = wav_channel(out, 0); secs = len(left) / rate
    t0 = bw_table(0); t80 = 80 * 295 / BW_CPU
    # repeat plays the two 8-tick blocks twice, the jump skips a 16-tick D4, then 16 + 4 + 4 ticks
    exp = (4 * 8 + 16) * t80 + 8 * 200 * 295 / BW_CPU
    check('chiprender BWII music-only save: length (repeat once, forward jump)', r.returncode == 0 and abs(secs - (exp + 0.02)) < 0.01, f'{secs:.3f} s, expected {exp + 0.02:.3f}')
    a = int(0.1 * 8 * t80 * rate); b = a + int(0.8 * 8 * t80 * rate)
    c1 = cents_off(left[a:b], rate, bw_hz(t0[(60 + 25)])); c2 = cents_off(left[a:b], rate, bw_hz(t0[(64 + 25)]))
    check('chiprender BWII music-only save: C4 + E4 from the cold-start pitch table', abs(c1) <= 8 and abs(c2) <= 8, f'cents {c1} {c2}')
    a = int((4 * 8 + 0.2 * 16) * t80 * rate); b = a + int(0.6 * 16 * t80 * rate)
    c3 = cents_off(left[a:b], rate, bw_hz(t0[(67 + 25)]))
    check('chiprender BWII music-only save: G4 after the jump (D4 skipped)', abs(c3) <= 8, f'cents {c3}')
    out = os.path.join(base, 'render-BWII-loop.wav')
    r = subprocess.run([cr, os.path.join(root, BW_LOOP), '0', '30', out], capture_output=True, text=True)
    left, rate = wav_channel(out, 0); secs = len(left) / rate; exp = 32 * 200 * 295 / BW_CPU
    check('chiprender BWII backward jump: one-shot ends at the jump', r.returncode == 0 and abs(secs - (exp + 0.02)) < 0.01, f'{secs:.3f} s')
    right, rate = wav_channel(os.path.join(base, 'render-Orchestra-90.wav'), 1)
    a = int(0.5 * ORC_NOTE_S * rate); c = cents_off(right[a:a + int(2 * ORC_NOTE_S * rate)], rate, 130.81)
    check('chiprender Orchestra-90: V2 bass C3 on channel B (Z1)', abs(c) <= 8, f'cents {c}')

def make_base(base, long_):
    os.makedirs(os.path.join(base, 'sfx')); os.makedirs(os.path.join(base, 'chip')); os.makedirs(os.path.join(base, 'music')); os.makedirs(os.path.join(base, 'songs'))
    for i, (f, secs) in enumerate(((880, 0.3), (440, 0.1), (660, 1.0))):
        with wave.open(os.path.join(base, 'sfx', f'{i:03d}.wav'), 'wb') as w:
            w.setnchannels(1); w.setsampwidth(2); w.setframerate(RATE)
            w.writeframes(array.array('h', (int(8000 * math.sin(2 * math.pi * f * t / RATE)) for t in range(int(secs * RATE)))).tobytes())
    for fn in os.listdir(os.path.join(ROOT, 'testassets/gen')):
        shutil.copy(os.path.join(ROOT, 'testassets/gen', fn), os.path.join(base, 'chip', fn))
    shutil.copy(os.path.join(ROOT, PMD_TUNE), os.path.join(base, 'chip', '052-pmd_scale.m'))
    with open(os.path.join(base, 'chip', '053-not_pmd.m'), 'wb') as f: f.write(bytes(range(64, 128)) * 4)  # stays AdPlug's .m
    shutil.copy(os.path.join(ROOT, MDX_TUNE), os.path.join(base, 'chip', '050-mdx_scale.mdx'))
    with open(os.path.join(base, 'chip', '054-bad.mdx'), 'wb') as f: f.write(bytes(range(64)) * 4)        # no MDX header
    shutil.copy(os.path.join(ROOT, MUS_TUNE), os.path.join(base, 'chip', '055-musica_scale.mus'))
    shutil.copy(os.path.join(ROOT, ORC_TUNE), os.path.join(base, 'chip', '056-orch_scale.orc'))
    shutil.copy(os.path.join(ROOT, ORC_COCO), os.path.join(base, 'chip', '057-orch_scale_coco'))   # CoCo packed, no extension
    with open(os.path.join(base, 'chip', '058-bad.orc'), 'wb') as f: f.write(bytes(range(256)) * 4)        # not Music Language
    with open(os.path.join(base, 'chip', '059-bad.mus'), 'wb') as f:                                   # Musica-shaped, truncated
        f.write(bytes([0, 0x08, 0x00, 0x40, 0x00]) + bytes([0x20]) * 1100)
    with open(os.path.join(base, 'chip', '060-sidplayer.mus'), 'wb') as f: f.write(bytes([0x50, 0x4e]) + bytes(64))  # not CoCo
    shutil.copy(os.path.join(ROOT, BW_SCALE), os.path.join(base, 'chip', '061-bwii_scale.bw2'))
    shutil.copy(os.path.join(ROOT, BW_MUSIC), os.path.join(base, 'chip', '062-bwii_music.bin'))     # sniffed .bin
    shutil.copy(os.path.join(ROOT, BW_LOOP), os.path.join(base, 'chip', '063-bwii_loop.bwii'))
    with open(os.path.join(ROOT, BW_SCALE), 'rb') as f: full = f.read()
    with open(os.path.join(base, 'chip', '064-bad.bw2'), 'wb') as f: f.write(full[:3000])          # truncated
    with open(os.path.join(base, 'chip', '065-config.bw2'), 'wb') as f:                            # tables only
        f.write(bytes([0, 0x12, 0x00, 0x2E, 0x00]) + full[5:5 + 0x1200] + bytes([0xFF, 0, 0, 0xA0, 0x27]))
    with open(os.path.join(base, 'chip', '066-program.bin'), 'wb') as f:                           # other DECB .bin
        f.write(bytes([0, 0, 64, 0x0E, 0x00]) + bytes(range(64)) + bytes([0xFF, 0, 0, 0x0E, 0x00]))
    alex = os.path.join(ROOT, 'testassets/private/alex_test.mod')
    if os.path.exists(alex): shutil.copy(alex, os.path.join(base, 'chip', '020-alex.mod'))
    return os.path.exists(alex)

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd'))
    ap.add_argument('--long', action='store_true'); ap.add_argument('--keep')
    a = ap.parse_args()
    base = a.keep or tempfile.mkdtemp(prefix='avbv1-')
    if a.keep: shutil.rmtree(base, ignore_errors=True)
    have_alex = make_base(base, a.long)
    d = Daemon(a.bin, base)
    try:
        r = d.ask(0x01); check('VERSION 1.4 + caps', r and r[0] == 1 and r[1] == 4, r and f'caps 0x{r[2] << 8 | r[3]:04X}')
        caps = r[2] << 8 | r[3] if r else 0
        check('caps: SID VGM tracker GME AdPlug YM live events', caps & 0x33F == 0x33F, f'0x{caps:04X}')
        check('caps: CoCo Musica + Orchestra-90 + Bells & Whistles II always present', caps & 0x3800 == 0x3800, f'0x{caps:04X}')
        if caps & 0x00C0 == 0x00C0: check('caps with MIDI off = 0xBBFF (full build, 1.3 CAP_OUTPUTS)', caps == 0xBBFF, f'0x{caps:04X}')
        r = d.ask(0x0B, 1, 2, 3); check('PING echo', r == bytes([1, 2, 3]))
        r = d.ask(0x08); check('COUNTS sfx=3 chip>=14', r and (r[0] << 8 | r[1]) == 3 and (r[3] << 8 | r[4]) >= 14, r and r.hex())
        bad = bytearray(frame(0x0B, 9)); bad[-1] ^= 0x5A; d.send(bytes(bad))
        r = d.ask(0x0B, 7); check('bad checksum dropped, next frame OK', r == bytes([7]))
        d.send(b'\x7E\x05'); time.sleep(0.35); r = d.ask(0x0B, 8); check('truncated frame times out (200 ms) and resyncs', r == bytes([8]))
        d.send(b'\x00\x7F'); r = d.ask(0x0B, 6); check('NOP / reserved bytes ignored', r == bytes([6]))
        r = d.ask(0x07, 0, 13); check('CHIPINFO 13 = tracker', r and r[0] == 3, r and r[3:].decode('latin1'))
        r = d.ask(0x07, 0, 10); check('CHIPINFO 10 = SID, 3 subtunes', r and r[0] == 1 and r[1] == 3, r and r[3:].decode('latin1'))
        r = d.ask(0x07, 0, 99); check('CHIPINFO missing tune -> fmt 0', r and r[0] == 0)

        # --- sfx: 1-byte trigger, notify-end event
        d.send(b'\x82'); time.sleep(0.05); r = d.ask(0x02); check('1-byte sfx trigger 82 -> voice active', r and (r[0] << 8 | r[1]) != 0, r and r.hex())
        d.send(bytes([0x02, 3, 1, 200, 4])); time.sleep(0.4); ev = events(d)
        check('sfx on voice 3 with notify -> VOICE_END', (7, 3, 1, 0) in ev, ev)

        # --- chip: tracker play / volume / pause / resume / stop
        d.send(bytes([0x10, 13, 1])); time.sleep(0.6); s = chipstat(d)
        check('chip 13 play loop', s and s['state'] == 1 and s['loop'] and s['tune'] == 13 and s['fmt'] == 3, s)
        w1 = window(d, 0.8); r1 = rms(d.cap, *w1); check('chip audio nonzero', r1 > 300, f'rms {r1:.0f}')
        s1 = chipstat(d); check('tracker order/row reported', s1 and s1['order'] != 0xFF and s1['row'] != 0xFF, s1 and f"order {s1['order']} row {s1['row']}")
        d.send(bytes([0x08, 4, 64])); time.sleep(0.1); w2 = window(d, 0.8); r2 = rms(d.cap, *w2)
        check('chip bus vol 64 -> ~-12 dB', 0.15 < r2 / max(r1, 1) < 0.4, f'ratio {r2 / max(r1, 1):.2f}')
        d.send(bytes([0x08, 4, 255]))
        d.send(b'\x13'); time.sleep(0.1); p0 = chipstat(d); w3 = window(d, 0.6); p1 = chipstat(d); r3 = rms(d.cap, *w3)
        check('chip pause: silent + position frozen', p0 and p1 and p0['state'] == 2 and p0['pos'] == p1['pos'] and r3 < 5, f"rms {r3:.0f} pos {p0 and p0['pos']}->{p1 and p1['pos']}")
        d.send(b'\x14'); time.sleep(0.2); w4 = window(d, 0.5); s = chipstat(d); r4 = rms(d.cap, *w4)
        check('chip resume: audio back, position advancing', s and s['state'] == 1 and s['pos'] > p1['pos'] and r4 > 300, f'rms {r4:.0f}')
        d.send(bytes([0x12, 5])); time.sleep(0.8); s = chipstat(d); w5 = window(d, 0.3)
        check('chip stop with 0.5 s fade -> stopped, silent', s and s['state'] == 0 and rms(d.cap, *w5) < 5, s)
        check('user stop posts no CHIP_END', not [e for e in events(d) if e[0] == 1])

        # --- loop / end events (IMF ~1.8 s, NSF uses its length)
        d.send(bytes([0x10, 12, 0])); time.sleep(3.0); s = chipstat(d); ev = events(d)
        check('AdPlug 12 once -> CHIP_END, stopped', s and s['state'] == 0 and (1, 12, 0, 0) in [e[:3] + (0,) for e in ev], ev)
        d.send(bytes([0x10, 12, 1])); time.sleep(4.2); s = chipstat(d); ev = events(d)
        check('AdPlug 12 loop -> CHIP_LOOP events, still playing', s and s['state'] == 1 and any(e[0] == 2 and e[1] == 12 for e in ev), ev)

        # --- cues: ms + order/row
        d.send(bytes([0x10, 13, 1])); d.ask(0x20, 1, 0, 0, 3, 0xE8)       # cue 1 at 1000 ms
        d.ask(0x20, 2, 1, 0, 16); time.sleep(2.2); ev = events(d)
        check('cue at 1000 ms fires', (6, 1, 4, 0) in ev or any(e[0] == 6 and e[1] == 1 for e in ev), ev)
        check('cue at order 0 row 16 fires', any(e[0] == 6 and e[1] == 2 for e in ev), ev)

        # --- switch with fade, subtunes
        d.send(bytes([0x15, 1, 0, 1, 5])); time.sleep(1.2); s = chipstat(d)
        check('chip switch (fade 0.5 s) 13 -> 1 (VGM)', s and s['tune'] == 1 and s['fmt'] == 2 and s['state'] == 1, s)
        d.send(bytes([0x11, 10, 2, 1])); time.sleep(0.6); s = chipstat(d)
        check('SID 10 subtune 2 of 3', s and s['fmt'] == 1 and s['sub'] == 2 and s['subs'] == 3, s)
        d.send(bytes([0x16, 3])); time.sleep(0.6); s = chipstat(d); check('select subtune 3', s and s['sub'] == 3, s)
        w = window(d, 0.5); check('SID audio nonzero', rms(d.cap, *w) > 300)
        for n, fmt, nm in ((11, 4, 'NSF'), (14, 2, 'VGZ'), (5, 2, 'OPL4-FM VGM'), (7, 2, 'YM2612 VGM')):
            d.send(bytes([0x10, n, 1])); time.sleep(0.9); s = chipstat(d); w = window(d, 0.4)
            check(f'{nm} ({n}) plays', s and s['tune'] == n and s['fmt'] == fmt and rms(d.cap, *w) > 200, s)
        d.send(bytes([0x10, 99, 1])); time.sleep(0.3); ev = events(d); check('missing tune -> LOAD_FAIL', any(e[0] == 8 for e in ev), ev)
        if caps & 0x0040:                                   # PC-98 PMD (no ROM: rhythm silent, SSG/FM play)
            r = d.ask(0x07, 0, 52); check('CHIPINFO 52 = PC-98 PMD .m', r and r[0] == 7 and r[1] >= 1, r and r[3:].decode('latin1'))
            d.send(bytes([0x10, 52, 1])); time.sleep(0.9); s = chipstat(d); w = window(d, 0.4)
            check('PC-98 PMD (52) plays', s and s['tune'] == 52 and s['fmt'] == 7 and s['state'] == 1 and rms(d.cap, *w) > 200, s)
            time.sleep(4.2); s = chipstat(d); w = window(d, 0.4)          # 4.1 s song: wrapped to its loop point
            check('PMD loops past its end', s and s['tune'] == 52 and s['state'] == 1 and rms(d.cap, *w) > 200, s)
            r = d.ask(0x07, 0, 53); check('non-PMD .m is not routed to PMD', r and r[0] != 7, r and r.hex())
            d.send(bytes([0x12, 0])); time.sleep(0.2)
        if caps & 0x0080:                                   # X68000 MDX (mdxmini + ymfm YM2151)
            r = d.ask(0x07, 0, 50); check('CHIPINFO 50 = X68000 MDX (title from header)', r and r[0] == 8 and r[1] == 1 and r[3:].startswith(b'SoundBanger MDX'), r and r[3:].decode('latin1'))
            d.send(bytes([0x10, 50, 1])); time.sleep(0.9); s = chipstat(d); w = window(d, 0.4)
            check('X68000 MDX (50) plays', s and s['tune'] == 50 and s['fmt'] == 8 and s['state'] == 1 and rms(d.cap, *w) > 200, s)
            d.send(bytes([0x12, 0])); time.sleep(0.2)
            r = d.ask(0x07, 0, 54); check('bad MDX -> CHIPINFO error', r is not None and r[0] in (0, 8), r and r.hex())
            events(d); d.send(bytes([0x10, 54, 1])); time.sleep(0.3); ev = events(d); check('bad MDX -> LOAD_FAIL', any(e[0] == 8 for e in ev), ev)

        # --- CoCo Musica II (.mus, fmt 9) and Orchestra-90 CC (.orc / packed, fmt 10): always built
        r = d.ask(0x07, 0, 55); check('CHIPINFO 55 = Musica II (title from the file)', r and r[0] == 9 and r[1] == 1 and r[3:].startswith(b'SOUNDBANGER MUSICA SCALE'), r and r[3:].decode('latin1'))
        r = d.ask(0x07, 0, 56); check('CHIPINFO 56 = Orchestra-90 .orc (title from the first comment)', r and r[0] == 10 and r[1] == 1 and r[3:].startswith(b'SOUNDBANGER ORCHESTRA'), r and r[3:].decode('latin1'))
        r = d.ask(0x07, 0, 57); check('CHIPINFO 57 = Orchestra-90 CoCo packed file, no extension', r and r[0] == 10 and r[3:].startswith(b'SOUNDBANGER ORCHESTRA'), r and r[3:].decode('latin1'))
        r = d.ask(0x07, 0, 60); check('non-CoCo .mus stays Sidplayer (SID)', r and r[0] == 1, r and r.hex())
        events(d); d.send(bytes([0x10, 55, 0])); time.sleep(0.6); s = chipstat(d); w = window(d, 0.4)
        check('Musica (55) plays', s and s['tune'] == 55 and s['fmt'] == 9 and s['state'] == 1 and rms(d.cap, *w) > 200, s)
        time.sleep(1.8); s = chipstat(d); ev = events(d)
        check('Musica once (2.1 s) -> CHIP_END, stopped', s and s['state'] == 0 and any(e[0] == 1 and e[1] == 55 for e in ev), ev)
        d.send(bytes([0x10, 55, 1])); time.sleep(3.0); s = chipstat(d); ev = events(d); w = window(d, 0.3)
        check('Musica loop -> CHIP_LOOP, still playing', s and s['state'] == 1 and any(e[0] == 2 and e[1] == 55 for e in ev) and rms(d.cap, *w) > 200, ev)
        d.send(bytes([0x10, 56, 1])); time.sleep(0.6); s = chipstat(d); w = window(d, 0.4)
        check('Orchestra-90 (56) plays', s and s['tune'] == 56 and s['fmt'] == 10 and s['state'] == 1 and rms(d.cap, *w) > 200, s)
        time.sleep(4.3); s = chipstat(d); ev = events(d)
        check('Orchestra-90 loop (4.5 s) -> CHIP_LOOP, still playing', s and s['state'] == 1 and any(e[0] == 2 and e[1] == 56 for e in ev), ev)
        d.send(bytes([0x10, 57, 1])); time.sleep(0.6); s = chipstat(d); w = window(d, 0.4)
        check('Orchestra-90 packed (57) plays', s and s['tune'] == 57 and s['fmt'] == 10 and rms(d.cap, *w) > 200, s)
        d.send(bytes([0x12, 0])); time.sleep(0.2)
        for n, nm, f_ in ((58, 'bad .orc', 10), (59, 'bad Musica .mus', 9)):
            r = d.ask(0x07, 0, n); check(f'{nm} -> CHIPINFO error', r is not None and r[0] in (0, f_) and (r[0] == 0 or r[1] == 0), r and r.hex())
            events(d); d.send(bytes([0x10, n, 1])); time.sleep(0.3); ev = events(d)
            check(f'{nm} -> LOAD_FAIL', any(e[0] == 8 and e[2] == n for e in ev), ev)

        # --- CoCo Bells & Whistles II (.bw2 / .bwii / sniffed .bin, fmt 11): always built
        r = d.ask(0x07, 0, 61); check('CHIPINFO 61 = BWII complete save (.bw2)', r and r[0] == 11 and r[1] == 1 and r[3:].startswith(b'061-bwii_scale'), r and r.hex())
        r = d.ask(0x07, 0, 62); check('CHIPINFO 62 = BWII music-only save sniffed as .bin', r and r[0] == 11 and r[1] == 1, r and r.hex())
        r = d.ask(0x07, 0, 66); check('other DECB .bin is not claimed', r is not None and r[0] == 0, r and r.hex())
        events(d); d.send(bytes([0x10, 61, 0])); time.sleep(0.6); s = chipstat(d); w = window(d, 0.4)
        check('BWII (61) plays', s and s['tune'] == 61 and s['fmt'] == 11 and s['state'] == 1 and rms(d.cap, *w) > 200, s)
        time.sleep(1.8); s = chipstat(d); ev = events(d)
        check('BWII once (2.3 s) -> CHIP_END, stopped', s and s['state'] == 0 and any(e[0] == 1 and e[1] == 61 for e in ev), ev)
        d.send(bytes([0x10, 62, 0])); time.sleep(0.5); s = chipstat(d); w = window(d, 0.2)
        check('BWII music-only .bin (62) plays', s and s['tune'] == 62 and s['fmt'] == 11 and rms(d.cap, *w) > 200, s)
        events(d); d.send(bytes([0x10, 63, 1])); time.sleep(2.4); s = chipstat(d); ev = events(d); w = window(d, 0.2)
        check('BWII backward jump, loop -> CHIP_LOOP, still playing', s and s['state'] == 1 and any(e[0] == 2 and e[1] == 63 for e in ev) and rms(d.cap, *w) > 200, ev)
        events(d); d.send(bytes([0x10, 63, 0])); time.sleep(1.6); s = chipstat(d); ev = events(d)
        check('BWII backward jump, once -> CHIP_END', s and s['state'] == 0 and any(e[0] == 1 and e[1] == 63 for e in ev), ev)
        d.send(bytes([0x12, 0])); time.sleep(0.2)
        for n, nm in ((64, 'truncated .bw2'), (65, 'BWII config-only .bw2')):
            r = d.ask(0x07, 0, n); check(f'{nm} -> CHIPINFO error', r is not None and r[0] in (0, 11) and (r[0] == 0 or r[1] == 0), r and r.hex())
            events(d); d.send(bytes([0x10, n, 1])); time.sleep(0.3); ev = events(d)
            check(f'{nm} -> LOAD_FAIL', any(e[0] == 8 and e[2] == n for e in ev), ev)

        # --- duck: chip music ducks, live chips don't
        d.send(bytes([0x10, 13, 1])); time.sleep(0.7); a0 = rms(d.cap, *window(d, 0.5))
        d.send(bytes([0x09, 64, 0])); time.sleep(0.2); a1 = rms(d.cap, *window(d, 0.5))
        check('duck lowers chip music', a1 < a0 * 0.5, f'{a0:.0f} -> {a1:.0f}')
        d.send(bytes([0x09, 255, 0])); d.send(bytes([0x12, 0])); time.sleep(0.3)

        # --- live chips
        d.send(bytes([0x30, 0, 1]))                                            # slot 0 SN76489
        d.send(bytes([0x32, 0, 3, 0x8E, 0x0D, 0x90]))                          # tone 0 ~ 262 Hz, vol 0
        time.sleep(0.2); wl = window(d, 0.5); rl = rms(d.cap, *wl); r = d.ask(0x0A)
        check('live SN76489 tone audible', rl > 300, f'rms {rl:.0f}')
        check('LIVESTAT slot 0 = SN76489, 3 writes', r and r[0] == 1 and (r[4] << 16 | r[5] << 8 | r[6]) >= 3, r and r.hex())
        d.send(bytes([0x09, 32, 0])); time.sleep(0.2); rd = rms(d.cap, *window(d, 0.4)); d.send(bytes([0x09, 255, 0]))
        check('live chips are not ducked', rd > rl * 0.8, f'{rl:.0f} -> {rd:.0f}')
        d.send(bytes([0x38, 0, 0x39, 0x9F])); time.sleep(0.2); rs = rms(d.cap, *window(d, 0.3))
        check('select-slot + 39 data byte (vol off) -> silent', rs < 5, f'rms {rs:.0f}')
        d.send(bytes([0x30, 1, 8]))                                            # slot 1 OPL2
        d.send(bytes([0x31, 1, 10, 0x20, 1, 0x23, 1, 0x40, 0x10, 0x43, 0, 0x60, 0xF2, 0x63, 0xF2, 0x80, 0x55, 0x83, 0x55, 0xC0, 0x31, 0xA0, 0x58]))
        d.send(bytes([0x31, 1, 1, 0xB0, 0x31])); time.sleep(0.2); ro = rms(d.cap, *window(d, 0.4))
        check('live OPL2 key-on audible', ro > 300, f'rms {ro:.0f}')
        d.send(frame(0x80 | 0x35, 1)); time.sleep(0.15); rz = rms(d.cap, *window(d, 0.3))
        check('framed short (0x80|35) chip reset -> silent', rz < 5, f'rms {rz:.0f}')
        d.ask(0x24, 0x17, 0x70); d.send(bytes([0x30, 2, 4]))                   # 60.00 Hz tick mode, slot 2 AY
        for i in range(30): d.send(bytes([0x31, 2, 3, 0, 0xD6, 7, 0x3E, 8, 15 if i % 2 == 0 else 0, 0x36])); time.sleep(1 / 60)
        r = d.ask(0x0A); check('tick mode: AY writes counted, no overflow', r and r[2] == 4 and r[7] == 0, r and r.hex())
        d.ask(0x24, 0, 0)

        # --- mono, stop all
        d.ask(0x26, 1); r = d.ask(0x02); check('MONO flag set', r and r[7] & 2)
        d.send(bytes([0x30, 0, 1, 0x32, 0, 3, 0x8E, 0x0D, 0x90, 0x34, 0, 255, 0])); time.sleep(0.3)  # hard-left pan
        a_, b_ = window(d, 0.3)
        with open(d.cap, 'rb') as f:
            f.seek(a_ * 4); s16 = array.array('h'); s16.frombytes(f.read((b_ - a_) * 4))
        check('mono: L == R', s16 and all(s16[i] == s16[i + 1] for i in range(0, len(s16) - 1, 2)))
        d.ask(0x26, 0)
        d.send(bytes([0x10, 13, 1])); time.sleep(0.5); d.send(b'\x0A'); time.sleep(0.3); r = d.ask(0x02); w = window(d, 0.3)
        check('0A stop all -> silent, chip stopped', r and r[4] == 0 and rms(d.cap, *w) < 5, r and r.hex())

        # --- the test MOD (private test asset; never redistributed)
        if have_alex:
            r = d.ask(0x07, 0, 20); check("the test MOD info", r and r[0] == 3, r and r[3:].decode('latin1'))
            d.send(bytes([0x10, 20, 1])); time.sleep(0.8); g = rms(d.cap, *window(d, 1.0)); check("the test MOD audible", g > 300, f'rms {g:.0f}')
            d.send(b'\x13'); time.sleep(0.1); gp = rms(d.cap, *window(d, 0.5)); d.send(b'\x14'); check("the test MOD pause silent", gp < 5)
            d.send(bytes([0x08, 4, 128])); time.sleep(0.2); gv = rms(d.cap, *window(d, 1.0)); d.send(bytes([0x08, 4, 255]))
            check("the test MOD vol 128 lower", gv < g * 0.8, f'{g:.0f} -> {gv:.0f}')
            if a.long:
                d.send(bytes([0x17, 250])); events(d); t0 = time.time(); got = None
                while time.time() - t0 < 100 and not got:
                    time.sleep(2); got = [e for e in events(d) if e[0] == 2 and e[1] == 20]
                check("the test MOD loops (tempo 250%) -> CHIP_LOOP, keeps playing", got and chipstat(d)['state'] == 1, f'{time.time() - t0:.0f} s')
                d.send(bytes([0x17, 100]))
            d.send(bytes([0x12, 0]))
        r = d.ask(0x02); check('daemon alive at end', r is not None)
    finally:
        d.stop()
    check_render(ROOT, base)
    # --- legacy protocol still selectable
    os.remove(d.cap)
    d0 = Daemon(a.bin, base, proto='0.5')
    try:
        d0.send(bytes([0xAA, 0x2B, 0, 0xD5])); time.sleep(0.2)
        try: r = d0.c.recv(64)
        except socket.timeout: r = b''
        check('-X 0.5 legacy version query (AA 2B)', r[:3] == b'\xAA\x2B\x02', r.hex())
    finally: d0.stop()
    print('ALL PASS' if ok_all else 'SOME FAILED', f'(logs in {base})')
    if not a.keep and ok_all: shutil.rmtree(base, ignore_errors=True)
    sys.exit(0 if ok_all else 1)

if __name__ == "__main__": main()

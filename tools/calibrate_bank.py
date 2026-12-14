#!/usr/bin/env python3
"""calibrate_bank.py - measure a sound bank (SF2 or DLS) and print a safe banks.txt line for it.
GPL-2.0-or-later.

  python3 tools/calibrate_bank.py BANK [--name NAME] [--write] [--jobs N] [--songs DIR]
  python3 tools/calibrate_bank.py --stress-mid OUT.mid          (only write the stress test MIDI)
  python3 tools/calibrate_bank.py --reference AppleGS-vlc-compat.dls   (measure the reference again)

Renders offline (tools/bankrender, the same song engine and peak guard avbangerd uses; nothing is
played) the reference set: three third-party MIDI files (about 20 minutes of music; sha256-checked), which are NO LONGER in
git (copyright): keep your own copies in testassets/private/refsongs/ or give --songs DIR / $AVB_REF_SONGS
(01-song.mid, 02-song2.mid, 03-song4.mid; the old songs/01-03), AVBBANK.BAS's live notes and drums, and a stress MIDI (all 16 channels at velocity, volume and expression 127, six-note chords in
every register, a drum kit in sixteenths with crashes, sustain pedal). Then picks the GAIN
(FluidSynth synth.gain):

  1. loudness: the bank's gated loudness (BS.1770 gating, 400 ms blocks), averaged in dB over songs
     1-3, equals the AppleGS reference at 0.81 (the numbers below, so AppleGS is not needed);
  2. headroom: on songs 02 and 03 the bank may need at most 1.5 dB more peak-guard reduction than
     AppleGS needs there (the guard holds every song at -2 dBTP; AppleGS itself is turned down
     3.3 dB at the loudest moment of song 03 and 0.9 dB on song 02), and the live notes must not
     reach the guard at all. Song 01 counts for loudness only: it is mixed so hot that every bank,
     AppleGS too, is turned down 8-10 dB there whatever its gain;

the lower of the two, rounded down to 0.01. Then it renders everything again at that gain with the
guard on and checks: sample peak <= -2.0 dBFS, true peak (4x oversampled) <= -1.0 dBTP, and the same
for the stress MIDI. It prints a table and the line, e.g. "MyBank.sf2 0.74 MYBANK"; --write adds or
replaces that line in banks.txt beside BANK (the old file is kept as banks.txt.bak). Exit 1 if a
check fails.

Needs bankrender (make bankrender; built here when missing) and Python 3.8+ (standard library).
"""
import argparse, concurrent.futures as cf, hashlib, math, os, re, shutil, struct, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CEIL = -2.0         # the peak guard's ceiling (src/vlc_song_engine.c GUARD_CEIL), dBTP
TP_MAX = -1.0       # pass mark for the true peak after the guard
EXTRA_GR = 1.5      # at most this much more guard reduction than AppleGS on songs 02 and 03
HEADROOM = ('song2', 'song3')   # song 01 is mixed so hot that AppleGS itself is turned down 8.5 dB
APPLE_GAIN = 0.81
REF_DIR = os.environ.get('AVB_REF_SONGS') or os.path.join(ROOT, 'testassets', 'private', 'refsongs')

def ref_paths(d=None):
    """{key: path} of the private reference songs when all three are present and match their sha256, else None"""
    d = d or REF_DIR; out = {}
    for k, f, s0, n0, h in REFS:
        p = os.path.join(d, f)
        if not os.path.isfile(p) or hashlib.sha256(open(p, 'rb').read()).hexdigest() != h: return None
        out[k] = p
    return out
# AppleGS-vlc-compat.dls at 0.81, guard bypassed (bankrender --raw): loud = gated loudness dB,
# tp = true peak dBTP. Measured with this tool (--reference) on the 1.5 engine.
REFS = [  # key, file in the reference dir (private, not in git), start, seconds (0 = to the end), sha256
    ('song1', '01-song.mid', 0, 0, 'ecfee7c2245efe6253eb4422e47d9ec6493bc8c9305b24265351a06ffeb3ab59'),
    ('song2', '02-song2.mid', 0, 0, 'c36611c53c0d2c13804e1f8ef4cd53059d8795ebd892ac45f6073345205171d3'),
    ('song3', '03-song4.mid', 0, 0, 'e9032f3cbd7604c57f0916a66fd27c4feb8bdc208e1a751dab5f9d87d23ba1eb'),
]
APPLE = {'song1': (-10.93, 6.48), 'song2': (-19.49, -1.03), 'song3': (-20.03, 1.34), 'live': (-24.25, -7.62)}

def vlq(n):
    o = [n & 127]
    while n >> 7: n >>= 7; o.insert(0, (n & 127) | 128)
    return bytes(o)

def smf(events, path, tpq=480, tempo=500000):
    """events: (tick, bytes) -> type-0 SMF"""
    trk = b'\x00\xff\x51\x03' + tempo.to_bytes(3, 'big'); last = 0
    for t, b in sorted(events, key=lambda e: e[0]):
        trk += vlq(t - last) + bytes(b); last = t
    trk += b'\x00\xff\x2f\x00'
    with open(path, 'wb') as f:
        f.write(b'MThd' + struct.pack('>IHHH', 6, 0, 1, tpq) + b'MTrk' + struct.pack('>I', len(trk)) + trk)

def stress_mid(path, seconds=20):
    """All 16 channels flat out: loud programs, CC7/CC11 127, chords in every register, drums."""
    progs = [0, 30, 61, 19, 48, 81, 62, 56, 29, 0, 38, 87, 50, 16, 34, 80]   # piano, dist gtr, brass, organ...
    pans = [64, 0, 127, 32, 96, 16, 112, 48, 80, 64, 24, 104, 40, 88, 8, 120]
    ev = []
    for c in range(16):
        ev += [(0, [0xB0 | c, 0, 0]), (0, [0xC0 | c, progs[c]]), (0, [0xB0 | c, 7, 127]),
               (0, [0xB0 | c, 11, 127]), (0, [0xB0 | c, 10, pans[c]]), (0, [0xB0 | c, 91, 127]),
               (0, [0xB0 | c, 93, 127])]
    q = 480; beats = seconds * 2                                     # 120 bpm
    chords = [[0, 4, 7, 11, 14, 19], [2, 5, 9, 12, 17, 21], [-1, 2, 7, 11, 14, 17], [0, 3, 7, 10, 15, 19]]
    for beat in range(0, beats, 2):                                  # a chord every 2 beats
        ch = chords[(beat // 2) % 4]
        for c in range(16):
            if c == 9: continue
            base = 24 + (c % 8) * 8                                  # C1 .. G5 roots: every register
            if c in (1, 3, 5) and beat % 4 == 0: ev.append((beat * q, [0xB0 | c, 64, 127]))
            for n in ch:
                k = max(0, min(127, base + n))
                ev.append((beat * q, [0x90 | c, k, 127])); ev.append(((beat + 2) * q - 10, [0x80 | c, k, 0]))
            if c in (1, 3, 5) and beat % 4 == 2: ev.append(((beat + 2) * q - 20, [0xB0 | c, 64, 0]))
    for s16 in range(beats * 4):                                     # drums in sixteenths
        t = s16 * q // 4; hits = [42]
        if s16 % 4 == 0: hits += [35, 36]
        if s16 % 8 == 4: hits += [38, 40]
        if s16 % 16 == 0: hits += [49, 57]
        if s16 % 16 == 14: hits += [41, 43, 45]
        for k in hits: ev += [(t, [0x99, k, 127]), (t + q // 8, [0x89, k, 0])]
    smf(ev, path)

def live_mid(path):
    """AVBBANK.BAS's live notes + drums (its DATA lines from 2000 on: ticks of 1/60 s, MIDI bytes)"""
    bas = open(os.path.join(ROOT, 'coco/basic/AVBBANK.BAS')).read(); ev = []
    for m in re.finditer(r'^(\d+) DATA (.*)$', bas, re.M):
        if int(m.group(1)) < 2000: continue
        for t, s in re.findall(r'(-?\d+),"([^"]*)"', m.group(2)):
            if int(t) < 0: continue
            b = [int(x) for x in s[5:].split(',')]; i = 0
            while i < len(b):
                ln = 2 if b[i] & 0xF0 in (0xC0, 0xD0) else 3
                ev.append((int(t) * 16, b[i:i + ln])); i += ln
    ev.append((ev[-1][0] + 60 * 16, [0xB0, 121, 0]))
    smf(ev, path, tpq=480, tempo=500000)    # 480 ticks = 0.5 s, so 16 ticks = 1/60 s

def bankrender():
    tool = os.path.join(ROOT, 'bankrender')
    if not os.path.exists(tool): subprocess.check_call(['make', '-C', ROOT, 'bankrender'])
    return tool

def render(tool, bank_link, mid, start, secs, raw):
    cmd = [tool] + (['--raw'] if raw else []) + [bank_link, mid, '-', str(start), str(secs)]
    out = subprocess.run(cmd, capture_output=True, text=True, check=True).stdout
    v = dict(re.findall(r'(\w+) (-?[\d.]+)', out))
    return {k: float(v[k]) for k in ('peak', 'loud', 'tp', 'raw', 'guard')}

def staged(bank, gain, tmp):
    """the bank in a folder of its own with a banks.txt that gives it GAIN"""
    d = tempfile.mkdtemp(dir=tmp); f = os.path.basename(bank)
    os.symlink(os.path.abspath(bank), os.path.join(d, f))
    open(os.path.join(d, 'banks.txt'), 'w').write(f'{f} {gain:.4f} CAL\n')
    return os.path.join(d, f)

def measure(tool, bank, gain, sets, raw, jobs, tmp):
    link = staged(bank, gain, tmp)
    with cf.ThreadPoolExecutor(jobs) as ex:
        fut = {k: ex.submit(render, tool, link, m, s, n, raw) for k, m, s, n in sets}
        return {k: f.result() for k, f in fut.items()}

def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('bank', nargs='?')
    ap.add_argument('--name', help='NAME for banks.txt (1-8 letters/digits; default from the file name)')
    ap.add_argument('--write', action='store_true', help='add/replace the line in banks.txt beside BANK')
    ap.add_argument('--jobs', type=int, default=min(4, os.cpu_count() or 1))
    ap.add_argument('--songs', default=REF_DIR, help='the private reference songs (default $AVB_REF_SONGS or testassets/private/refsongs)')
    ap.add_argument('--stress-mid', metavar='OUT', help='write the stress MIDI and stop')
    ap.add_argument('--reference', metavar='APPLEGS', help='measure the reference bank at 0.81 and print REFS')
    a = ap.parse_args()
    if a.stress_mid: stress_mid(a.stress_mid); print('wrote', a.stress_mid); return
    bank = a.reference or a.bank
    if not bank or not os.path.isfile(bank): ap.error('BANK (an .sf2 or .dls file) is needed')
    tool = bankrender(); tmp = tempfile.mkdtemp(prefix='avbcal-')
    try:
        live, stress = os.path.join(tmp, 'live.mid'), os.path.join(tmp, 'stress.mid')
        live_mid(live); stress_mid(stress)
        for k, f, s, n, h in REFS:
            p = os.path.join(a.songs, f)
            if not os.path.isfile(p) or hashlib.sha256(open(p, 'rb').read()).hexdigest() != h:
                raise SystemExit(f'{p}: missing or not the reference song (sha256). The three reference MIDI files are third-party and no longer in git: put them in testassets/private/refsongs/ or use --songs DIR')
        sets = [(k, os.path.join(a.songs, f), s, n) for k, f, s, n, h in REFS]
        sets += [('live', live, 0, 0)]
        if a.reference:
            r = measure(tool, bank, APPLE_GAIN, sets, True, a.jobs, tmp)
            print('APPLE = {' + ', '.join(f"'{k}': ({v['loud']:.2f}, {v['tp']:.2f})" for k, v in r.items()) + '}')
            return
        # 1. raw at 0.81: loudness and peaks scale with the gain (FluidSynth's synth.gain is linear)
        g0 = APPLE_GAIN
        r = measure(tool, bank, g0, sets, True, a.jobs, tmp)
        songs = [k for k, *_ in REFS]
        d_loud = sum(APPLE[k][0] - r[k]['loud'] for k in songs) / len(songs)
        g_loud = g0 * 10 ** (d_loud / 20)
        limits = {}
        for k in HEADROOM:   # bank GR <= Apple GR + EXTRA_GR  <=>  tp <= max(apple tp, CEIL) + EXTRA_GR
            limits[k] = g0 * 10 ** ((max(APPLE[k][1], CEIL) + EXTRA_GR - r[k]['tp']) / 20)
        limits['live'] = g0 * 10 ** ((CEIL - r['live']['tp']) / 20)
        g_peak = min(limits.values()); why = min(limits, key=limits.get)
        gain = math.floor(min(g_loud, g_peak) * 100 + 1e-9) / 100
        gain = max(0.05, min(4.0, gain))
        print(f'{os.path.basename(bank)}: loudness match -> {g_loud:.3f}; headroom limit -> {g_peak:.3f} ({why}); GAIN {gain:.2f}')
        # 2. check at that gain, guard on, stress MIDI included
        chk = measure(tool, bank, gain, sets + [('stress', stress, 0, 0)], False, a.jobs, tmp)
        st = measure(tool, bank, gain, [('stress', stress, 0, 0)], True, 1, tmp)['stress']
        ok = True
        print(f"{'':8} {'loud':>7} {'vsApple':>8} {'raw tp':>7} {'guard':>6} {'peak':>7} {'tp':>6}  check")
        for k, v in chk.items():
            good = v['peak'] <= CEIL + 0.01 and v['tp'] <= TP_MAX
            ok &= good
            rawtp = r[k]['tp'] + 20 * math.log10(gain / g0) if k in r else st['tp']
            va = f"{v['loud'] - APPLE[k][0]:+.2f}" if k in songs else ''
            # vsApple uses the raw loudness at this gain (the guard is shared by every bank)
            if k in songs: va = f"{r[k]['loud'] + 20 * math.log10(gain / g0) - APPLE[k][0]:+.2f}"
            print(f"{k:8} {v['loud']:7.2f} {va:>8} {rawtp:7.2f} {v['guard']:6.2f} {v['peak']:7.2f} {v['tp']:6.2f}  {'ok' if good else 'FAIL'}")
        name = (a.name or re.sub(r'[^A-Z0-9]', '', os.path.splitext(os.path.basename(bank))[0].upper())[:8] or 'BANK').upper()
        if not re.fullmatch(r'[A-Z0-9]{1,8}', name): ap.error('--name: 1-8 letters/digits')
        line = f'{os.path.basename(bank)} {gain:.2f} {name}'
        print(('all checks pass' if ok else 'CHECK FAILED: do not use this gain') + f'; banks.txt line:\n{line}')
        if a.write and ok:
            p = os.path.join(os.path.dirname(os.path.abspath(bank)), 'banks.txt')
            old = open(p).read().splitlines() if os.path.exists(p) else []
            f = os.path.basename(bank); new, done = [], False
            for ln in old:
                w = ln.split('#')[0].split()
                if w and w[0] == f:
                    c = ln[ln.index('#'):] if '#' in ln else ''
                    new.append(line + ('   ' + c if c else '')); done = True
                else: new.append(ln)
            if not done: new.append(line)
            if os.path.exists(p): shutil.copy(p, p + '.bak')
            open(p + '.tmp', 'w').write('\n'.join(new) + '\n'); os.replace(p + '.tmp', p)
            print('wrote', p)
        sys.exit(0 if ok else 1)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

if __name__ == '__main__': main()

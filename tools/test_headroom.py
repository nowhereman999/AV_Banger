#!/usr/bin/env python3
"""test_headroom.py - songs and live MIDI never clip, on every bank (1.5 clean peak guard).
Silent: offline renders (bankrender) and a private avbangerd with ALSA "null" output and a capture
file (as test_sfbank.py). Never touches the serial port, ALSA hardware or another daemon.

  tools/test_headroom.py [--banks DIR] [--bin ./avbangerd] [--quick]

DIR (default soundfonts/) holds the banks and banks.txt; every listed bank that is there is tested
at its banks.txt gain. Per bank, through the song engine: the stress MIDI (tools/calibrate_bank.py:
16 channels at velocity/volume/expression 127, chords in every register, drums, pedal), songs 01-03
and AVBBANK.BAS's live notes: sample peak <= -2.0 dBFS, true peak <= -1.0 dBTP, the guard gain
never steps (<= 1/82 per frame), the stress MIDI really overloads the synth (> +10 dBFS raw), and
where the guard does not act the PCM is bit for bit the old (VLC-guard) PCM. Daemon (first bank
there): the stress MIDI as a song and 16 channels of live chords at once: the final 16-bit mix never
reaches full scale, stays at or under -2 dBFS, and the stats line shows clips=0 lim_gr=0.0dB.
"""
import argparse, array, hashlib, os, re, shutil, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import calibrate_bank as cal
from test_sfbank import Daemon

ok_all = True
def check(name, cond, info=''):
    global ok_all
    ok_all &= bool(cond)
    print(f"{'PASS' if cond else 'FAIL'}  {name}  {info}", flush=True)

def banks(d):
    out = []
    p = os.path.join(d, 'banks.txt')
    if not os.path.exists(p): return out
    for ln in open(p):
        w = ln.split('#')[0].split()
        if len(w) == 3 and os.path.isfile(os.path.join(d, w[0])): out.append((w[2], os.path.join(d, w[0]), float(w[1])))
    return out

def br(*args):
    r = subprocess.run([os.path.join(ROOT, 'bankrender'), *args], capture_output=True, text=True)
    v = dict(re.findall(r'(\w+) (-?[\d.]+)', r.stdout))
    return {k: float(x) for k, x in v.items()}

def engine_tests(bl, tmp, quick):
    live, stress = os.path.join(tmp, 'live.mid'), os.path.join(tmp, 'stress.mid')
    cal.live_mid(live); cal.stress_mid(stress)
    secs = '60' if quick else '0'
    for name, path, gain in bl:
        raw = br('--raw', path, stress, '-')
        check(f'{name}: the stress MIDI overloads the synth', raw.get('raw', 0) > 10, f"raw {raw.get('raw')} dBFS at gain {gain}")
        refs = cal.ref_paths()     # the private third-party reference songs when present, else the shipped original songs 201-203
        songs = [(k, p, secs) for k, p in refs.items()] if refs else [(f'song{n}', os.path.join(ROOT, 'songs', f), secs) for n, f in
                 ((201, '201-avb-sunrise.mid'), (202, '202-avb-march.mid'), (203, '203-avb-fanfare.mid'))]
        for key, mid, s in [('stress', stress, '0')] + songs + [('live', live, '0')]:
            v = br(path, mid, '-', '0', s)
            check(f'{name} {key}: peak <= -2.0 dBFS, true peak <= -1.0 dBTP, no gain step',
                  v and v['peak'] <= -1.99 and v['tp'] <= -1.0 and v['step'] <= 1 / 82 + 1e-4,
                  f"peak {v.get('peak')} tp {v.get('tp')} guard {v.get('guard')} dB step {v.get('step')}")
        a, b = os.path.join(tmp, 'a.wav'), os.path.join(tmp, 'b.wav')
        va = br(path, live, a); vb = br('--vlc-guard', path, live, b)
        same = hashlib.md5(open(a, 'rb').read()).digest() == hashlib.md5(open(b, 'rb').read()).digest()
        check(f'{name}: live notes (guard idle) bit-identical to the old guard', va['guard'] == 0 and same, f"guard {va['guard']}")
        v = br('--vlc-guard', path, stress, '-')
        check(f'{name}: old guard on the stress MIDI stepped the gain (what 1.5 fixes)', v['step'] > 0.05, f"step {v['step']}")

def capture_peak(cap, a=0):
    d = array.array('h'); d.frombytes(open(cap, 'rb').read()[a * 4:])
    return (max(abs(x) for x in d) if d else 0), sum(1 for x in d if x >= 32767 or x <= -32768)

def daemon_tests(bin_, bank, tmp):
    name, path, gain = bank
    base = os.path.join(tmp, 'd'); sf = os.path.join(base, 'soundfonts'); so = os.path.join(base, 'songs')
    os.makedirs(sf); os.makedirs(so)
    os.symlink(path, os.path.join(sf, os.path.basename(path)))
    open(os.path.join(sf, 'banks.txt'), 'w').write(f'{os.path.basename(path)} {gain} {name}\n')
    open(os.path.join(sf, 'default.txt'), 'w').write(name + '\n')
    cal.stress_mid(os.path.join(so, '01-stress.mid'), seconds=6)
    d = Daemon(bin_, base, ('-S', '1'))
    try:
        check(f'daemon starts on {name}', d.wait_log(rf'soundfont: start-up bank 1 {name}', 60))
        a = d.frames(); d.send(bytes([0x18, 1, 0]))
        check('stress song plays', d.wait_log(r'song 1: VLC schedule', 10))
        time.sleep(7.5)
        pk, full = capture_peak(d.cap, a)
        check('stress song: no 16-bit full-scale sample, peak <= -2 dBFS', full == 0 and 0 < pk <= 26030, f'peak {pk} ({20 * __import__("math").log10(max(pk, 1) / 32767):.2f} dBFS) full-scale {full}')
        # live: 16 channels of 6-note chords at velocity 127 plus drums, at once
        a = d.frames(); msg = b''
        for c in range(16):
            msg += bytes([0x28, 3, 0xB0 | c, 7, 127]) + bytes([0x28, 3, 0xB0 | c, 11, 127])
            if c != 9: msg += bytes([0x28, 2, 0xC0 | c, [30, 61, 19, 81, 62, 56, 29, 48][c % 8]])
        for c in range(16):
            notes = [35, 36, 38, 49, 57, 42] if c == 9 else [24 + (c % 8) * 8 + n for n in (0, 4, 7, 11, 14, 19)]
            msg += bytes([0x28, 18] + sum(([0x90 | c, k, 127] for k in notes), []))
        d.send(msg); time.sleep(2.0)
        d.send(b''.join(bytes([0x28, 3, 0xB0 | c, 123, 0]) for c in range(16))); time.sleep(1.5)
        pk, full = capture_peak(d.cap, a)
        check('16 live channels flat out: no full-scale sample, peak <= -2 dBFS', full == 0 and 0 < pk <= 26030, f'peak {pk} full-scale {full}')
        st = re.findall(r'stats: .*?clips=(\d+) lim_gr=(-?[\d.]+)dB', d.logtext())
        check('stats: clips=0 and the mixer limiter never acted (lim_gr=0.0dB)', st and all(c == '0' and float(g) == 0 for c, g in st), str(st[-3:]))
        check('daemon alive', d.alive())
    finally:
        d.stop()

def default_tests(tmp):
    import fetch_free_banks as ff
    d = os.path.join(tmp, 'ff'); os.makedirs(d)
    open(os.path.join(d, 'GeneralUser-GS.sf2'), 'w').write('x')
    ff.write_default(d); p = os.path.join(d, 'default.txt')
    check('fetch_free_banks: default.txt = GENUSER when there is none', os.path.exists(p) and 'GENUSER' in open(p).read())
    open(p, 'w').write('APPLEGS\n'); ff.write_default(d)
    check("fetch_free_banks: an existing default.txt is the owner's choice and is kept", open(p).read() == 'APPLEGS\n')
    g = {b['name']: b['gain'] for b in ff.BANKS}
    check('fetch_free_banks: calibrated gains 0.82 / 0.55 / 0.80', g == {'GENUSER': 0.82, 'FLUIDR3': 0.55, 'MUSESCOR': 0.80}, str(g))

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--banks', default=os.path.join(ROOT, 'soundfonts'))
    ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd'))
    ap.add_argument('--quick', action='store_true', help='60 s of each song')
    a = ap.parse_args()
    if not os.path.exists(os.path.join(ROOT, 'bankrender')): subprocess.check_call(['make', '-C', ROOT, 'bankrender'])
    tmp = tempfile.mkdtemp(prefix='headroom-')
    try:
        default_tests(tmp)
        bl = banks(os.path.abspath(a.banks))
        if not bl: print(f'SKIP  no listed bank in {a.banks}/banks.txt is there')
        else:
            engine_tests(bl, tmp, a.quick)
            pick = next((b for b in bl if b[0] == 'GENUSER'), bl[0])
            daemon_tests(a.bin, pick, tmp)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print('ALL PASS' if ok_all else 'SOME FAILED')
    sys.exit(0 if ok_all else 1)

if __name__ == '__main__': main()

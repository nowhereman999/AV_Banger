#!/usr/bin/env python3
"""CPU measurement for AV_Banger 1.0 on the target board (silent: ALSA null + file renders).

  nice -n 19 python3 tools/pi_measure.py [--bin ./avbangerd] [--secs 20]

1. Offline renders with ./chiprender of every file in testassets/gen, testassets/private and
   testassets/thirdparty (each for --secs s or the tune length) plus each live chip type.
2. A private paced daemon (ALSA null, own socket, never the serial port) playing each chip
   format with 16 looping sfx on top; reports the daemon's CPU % of one core.
Nothing here opens a sound card or touches another avbangerd."""
import argparse, glob, os, re, subprocess, sys, time
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import test_v1 as T

def ticks(pid):
    f = open(f'/proc/{pid}/stat').read().rsplit(')', 1)[1].split()
    return int(f[11]) + int(f[12])

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd'))
    ap.add_argument('--secs', type=float, default=20); ap.add_argument('--skip-offline', action='store_true'); ap.add_argument('--live-only', action='store_true')
    a = ap.parse_args(); hz = os.sysconf('SC_CLK_TCK')
    files = sorted(glob.glob(os.path.join(ROOT, 'testassets/gen/*'))) + sorted(glob.glob(os.path.join(ROOT, 'testassets/private/*.mod'))) \
        + sorted(f for f in glob.glob(os.path.join(ROOT, 'testassets/thirdparty/*')) if not f.endswith('.md5'))
    cr = os.path.join(ROOT, 'chiprender')
    if not a.skip_offline:
        print(f'== offline renders ({a.secs:.0f} s each, % of one core) ==', flush=True)
        for f in files:
            for eng in (('residfp', 'resid') if f.endswith('.sid') else ('',)):
                env = dict(os.environ, AVB_SID_ENGINE=eng) if eng else os.environ
                out = subprocess.run([cr, f, '0', str(a.secs), '/tmp/avbsc_render.wav'], env=env, capture_output=True, text=True).stdout
                line = [l for l in out.splitlines() if 'load' in l or 'could not' in l]
                print((line[-1] if line else out.strip()) + (f'  [{eng}]' if eng else ''), flush=True)
        for t in ('sn76489', 'sn76494', 'segapsg', 'ay8910', 'ym2149', 'sid6581', 'sid8580', 'opl2', 'opl3', 'opll'):
            out = subprocess.run([cr, '--live', t, str(min(a.secs, 10)), '/tmp/avbsc_render.wav'], capture_output=True, text=True).stdout
            print(out.strip().splitlines()[-1] if out.strip() else f'live {t}: no output', flush=True)
        try: os.remove('/tmp/avbsc_render.wav')
        except OSError: pass

    print(f'\n== paced daemon, ALSA null, {a.secs:.0f} s per case (% of one core, whole process) ==', flush=True)
    base = '/tmp/avbsc_measure_base'; subprocess.run(['rm', '-rf', base]); T.make_base(base, False)
    chip = os.path.join(base, 'chip'); n = 30
    tunes = {}
    for f in files:
        if f.endswith('.md5'): continue
        dst = os.path.join(chip, f'{n:03d}-{os.path.basename(f)}'); os.symlink(f, dst); tunes[os.path.basename(f)] = n; n += 1
    def case(d, name, setup):
        d.send(bytes([0x0A])); time.sleep(0.3)
        setup(d); time.sleep(1.5)
        t0 = ticks(d.p.pid); w0 = time.time(); time.sleep(a.secs)
        cpu = (ticks(d.p.pid) - t0) / hz / (time.time() - w0) * 100
        s = T.chipstat(d); st = 'play' if s and s['state'] == 1 else f'state {s and s["state"]}'
        print(f'{name:44s} {cpu:5.1f}%   chip {st}', flush=True)
    sfx16 = lambda d: [d.send(bytes([0x02, v, v % 3, 120, 1])) for v in range(16)]
    for sid_engine in ('residfp', 'resid'):
        d = T.Daemon(a.bin, base, extra=('-E', sid_engine, '-S', '10'))
        try:
            if sid_engine == 'residfp' and not a.live_only:
                case(d, 'idle', lambda d: None)
                case(d, '16 looping sfx', sfx16)
            for f, num in tunes.items():
                if a.live_only: break
                if sid_engine == 'resid' and not f.endswith('.sid'): continue
                if f.startswith('0') and not f.startswith(('001', '007', '010', '011', '013')): continue  # skip near-identical gen tunes
                case(d, f'{f[:24]} [{sid_engine}]' if f.endswith('.sid') else f[:30], lambda d, num=num: d.send(bytes([0x10, num, 1])))
                case(d, f'  + 16 looping sfx', lambda d, num=num: (d.send(bytes([0x10, num, 1])), sfx16(d)))
            if True:
                def live(d):
                    for sl, ty in ((0, 1), (1, 4), (2, 9), (3, 6)): d.send(bytes([0x30, sl, ty]))
                    d.send(bytes([0x32, 0, 3, 0x8E, 0x0D, 0x90]))
                    d.send(bytes([0x31, 1, 3, 0, 0xD6, 7, 0x3E, 8, 15]))
                    d.send(bytes([0x31, 2, 11, 0x20, 1, 0x23, 1, 0x40, 0x10, 0x43, 0, 0x60, 0xF2, 0x63, 0xF2, 0x80, 0x55, 0x83, 0x55, 0xC0, 0x31, 0xA0, 0x58, 0xB0, 0x31]))
                    d.send(bytes([0x31, 3, 5, 24, 15, 1, 0x10, 5, 0x09, 6, 0xA0, 4, 0x21]))
                case(d, f'live SN + AY + OPL3 + SID6581 [{sid_engine}]', live)
                case(d, '  + MOD + 16 sfx', lambda d: (live(d), d.send(bytes([0x10, tunes.get('alex_test.mod', 13), 1])), sfx16(d)))
        finally:
            d.stop()
        log = open(os.path.join(base, 'daemon-1.log')).read()
        st = [l for l in log.splitlines() if 'stats:' in l]
        if st: print('last stats line:', st[-1][-200:], flush=True)

main()

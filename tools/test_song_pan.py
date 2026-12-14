#!/usr/bin/env python3
"""test_song_pan.py - REV-14: SONG balance (BUSPAN 2 / BP 2, and BP 0) through the real avbangerd, silent.
GPL-2.0-or-later.

A private daemon (ALSA null, paced, final stereo mix captured to a file, never played) with a real song bank
plays a song, and the BASIC lines of coco/basic/AVBPAN.BAS are replayed one by one (the same text the CoCo
sends): every BP step must do what the sample prints on the screen, measured per channel in the captured mix.
Then the SFX half (the sample's S 'COIN' is played as S 1 on the test tone: the fixture has no named effects). Also checks the journal line "BUSPAN: bus N balance P".
Without a bank (SEEK_BANK, or FluidSynth's VintageDreamsWaves-v2.sf2) the song half is skipped, not failed.

  python3 tools/test_song_pan.py [--bin ./avbangerd]
"""
import argparse, glob, os, re, shutil, sys, tempfile, time
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from test_basic_daemon import Run, check, FAILS
from test_save_say import cap_rms, cap_secs
from test_song_seek import smf, B

def sample_lines():
    """every PRINT #-2,"..." string of AVBPAN.BAS, in program order (loops are not unrolled)"""
    out = []
    for ln in open(os.path.join(ROOT, 'coco/basic/AVBPAN.BAS')):
        out += re.findall(r'PRINT #-2,"([^"]*)"', ln)
    return out

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd')); a = ap.parse_args()
    bank = os.environ.get('SEEK_BANK') or next(iter(sorted(glob.glob(os.path.join(ROOT, 'deps/src/fluidsynth-*/sf2/VintageDreamsWaves-v2.sf2'))
                                                          + glob.glob('/tmp/sbbase/deps/src/fluidsynth-*/sf2/VintageDreamsWaves-v2.sf2'))), None)
    lines = sample_lines()
    song_cmds = [c for c in lines if c.startswith('BP 2,') or c.startswith('BP 0,')]
    check('AVBPAN.BAS: one BASIC MODE line, a song start, the song steps in order',
          lines[0] == 'BASIC MODE' and 'L 201' in lines and song_cmds == ['BP 2,128', 'BP 2,0', 'BP 2,255', 'BP 2,64', 'BP 2,192', 'BP 2,128',
                                                                            'BP 0,0', 'BP 0,255', 'BP 0,128:XG', 'BP 0,128:XG'], song_cmds)
    sfx_cmds = [c for c in lines if c.startswith('BP 6,') or c.startswith("S 'COIN'")]
    check("AVBPAN.BAS: SFX steps BP 6,0 / 6,255 / 6,128 and S 'COIN',255,0 / S 'COIN',255,255", [c for c in sfx_cmds if c != "S 'COIN'"] ==
          ['BP 6,0', 'BP 6,255', 'BP 6,128', "S 'COIN',255,0", "S 'COIN',255,255"], sfx_cmds)
    td = tempfile.mkdtemp(prefix='avbpan-'); cap = os.path.join(td, 'cap.raw'); songs = os.path.join(td, 'songs'); os.makedirs(songs)
    E = [(0, b'\xFF\x51\x03\x07\xA1\x20'), (0, b'\xC0\x00')]
    for k in range(120): E += [(B(k * 0.5), b'\x90\x3C\x64'), (B(k * 0.5 + 0.45), b'\x80\x3C\x00')]      # the same note every half second: steady level
    open(os.path.join(songs, '201-pan.mid'), 'wb').write(smf(E))
    extra = ['-W', '100', '-I', '120', '-M', 'on', '-m', songs] + (['-G', bank, '-F', bank] if bank else [])
    r = Run(a.bin, extra, {'AVB_TTS': 'off', 'COCOMIXER_TEST_CAPTURE': cap})
    try:
        r.w(bytes([0x0A])); r.wait_log('AUTO (stop-all)')
        for _ in range(3): r.w(b'\xff\x00\x00'); time.sleep(0.004)
        r.wait_log('link: BASIC 600'); r.w(b'ASIC MODE\r'); r.wait_log('link: BASIC MODE at 600'); r.read(0.3)

        def line(cmd, settle=0.3): r.w(cmd.encode() + b'\r'); time.sleep(settle)
        def win(secs=1.0):
            t0 = cap_secs(cap); time.sleep(secs); return cap_rms(cap, t0, cap_secs(cap))
        nat = [None]
        def side(lr, name, want):
            """want = (left gain, right gain). 0 = silent (exact); a real song's level and stereo image drift from window to
            window (samples, reverb), so a non-zero side only has to be there, and 'x' means 'about this fraction of the
            centre level' only where the source is steady (the SFX half; the exact half gains are in test_mixer.py)"""
            l, rr = lr; L0, R0 = nat[0] or lr; gl, gr = want
            def near(x, ref, g): return x < max(ref, 1) * 0.01 if g == 0 else (x > 300 if g is None else abs(x / ref - g) < 0.2)
            check(name, near(l, L0, gl) and near(rr, R0, gr), f'L={l:.0f} R={rr:.0f} (centre L={L0:.0f} R={R0:.0f}, want {gl} {gr})')
        line('V 15:VOL 2,15:VOL 6,15:BP 0,128')
        if bank:
            line('L 201'); time.sleep(1.5)
            for cmd, want, what in (('BP 2,128', (None, None), 'centre: both speakers'), ('BP 2,0', (None, 0), 'BP 2,0: left speaker only'),
                                    ('BP 2,255', (0, None), 'BP 2,255: right speaker only'), ('BP 2,64', (None, None), 'BP 2,64: both speakers (right quieter)'),
                                    ('BP 2,192', (None, None), 'BP 2,192: both speakers (left quieter)'), ('BP 2,128', (None, None), 'BP 2,128: centre again'),
                                    ('BP 0,0', (None, 0), 'BP 0,0: every bus left, song too'), ('BP 0,255', (0, None), 'BP 0,255: every bus right, song too')):
                line(cmd); w = win()
                if nat[0] is None: nat[0] = w
                side(w, 'SONG ' + what, want)
            line('BP 0,128:XG'); time.sleep(0.5)
            lg = r.log()
            check('journal: one BUSPAN line per change (bus 2 left, bus 2 right, bus 0 ...)',
                  'BUSPAN: bus 2 balance 0 (left)' in lg and 'BUSPAN: bus 2 balance 255 (right)' in lg and 'BUSPAN: bus 2 balance 64 (left)' in lg
                  and 'BUSPAN: bus 0 = all buses 1-6 balance 0 (left)' in lg, [l for l in lg.split('\n') if 'BUSPAN' in l][:8])
            check('journal: a repeated value is not logged twice', lg.count('BUSPAN: bus 2 balance 0 (left)') == 1)
        else:
            print('SKIP song half: no song bank (set SEEK_BANK=/path/to/bank.sf2)')
        nat[0] = None       # the SFX half has its own reference (an sfx at the centre)
        for cmd, want, what in (('BP 6,128', (1, 1), 'BP 6,128: sfx both speakers'), ('BP 6,0', (1, 0), 'BP 6,0: sfx left only'),
                                ('BP 6,255', (0, 1), 'BP 6,255: sfx right only')):
            line(cmd); line('S 1', 0.3); w = win(0.8); nat[0] = w if cmd == 'BP 6,128' else nat[0]; side(w, 'SFX ' + what, want); line('XS', 0.3)
        line('BP 6,128')
        for cmd, want, what in (('S 1,255,0', (1.41, 0), "S 'COIN',255,0: own pan left (centre is -3 dB)"), ('S 1,255,255', (0, 1.41), "S 'COIN',255,255: own pan right (centre is -3 dB)")):
            line(cmd, 0.3); side(win(0.8), 'SFX ' + what, want); line('XS', 0.3)
    finally:
        r.stop(); shutil.rmtree(td, ignore_errors=True)
    print('ALL PASS' if not FAILS else f'{len(FAILS)} FAILED: {FAILS}')
    sys.exit(1 if FAILS else 0)

if __name__ == '__main__': main()

#!/usr/bin/env python3
"""test_song_seek.py - AV_Banger 1.4 song (MIDI) start positions and seeking: the chase
(src/vlc_song_engine.c vlc_song_chase_new / vlc_song_engine_seek) through tools/mixtest/chasetest.c.
Writes a small SMF with a tempo change, bank + program changes, controllers, an RPN (pitch-bend range),
pitch bend, sustain, CC121, held notes on a melodic channel and on the drum channel, then checks the
chase at several song positions: last program / bank / controller values win; RPN data is resent with
its select; tempo is honoured (event times move with the tempo change); notes held across the seek point
restart (velocity kept), released ones and drum notes do not; past the end nothing is held.
With a bank (env SEEK_BANK, or FluidSynth's test VintageDreamsWaves-v2.sf2 when found) it also renders
offline (silent): sound right after the seek, no stuck notes after the song (also after seeking back
over held notes), the song position after the seek. GPL-2.0-or-later."""
import glob, os, re, socket, struct, subprocess, sys, tempfile, time
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
fails = 0
def check(name, ok, info=''):
    global fails
    print(('PASS ' if ok else 'FAIL ') + name + ('' if ok else '  ' + str(info)), flush=True)
    if not ok: fails += 1

def vlq(n):
    b = [n & 0x7F]; n >>= 7
    while n: b.append(0x80 | (n & 0x7F)); n >>= 7
    return bytes(reversed(b))

PPQ = 480
def smf(events):
    """events: (tick, bytes) -> SMF 0"""
    tr = b''; last = 0
    for t, ev in sorted(events, key=lambda x: x[0]):
        tr += vlq(t - last) + ev; last = t
    tr += vlq(0) + b'\xFF\x2F\x00'
    return b'MThd' + struct.pack('>IHHH', 6, 0, 1, PPQ) + b'MTrk' + struct.pack('>I', len(tr)) + tr

B = lambda beats: int(beats * PPQ)
def song():
    E = [(0, b'\xFF\x51\x03\x07\xA1\x20'),                      # 120 bpm: a beat = 0.5 s
         (0, b'\xB0\x00\x01'), (0, b'\xB0\x20\x00'), (0, b'\xC0\x05'), (0, b'\xB0\x07\x64'),
         (0, b'\xB0\x65\x00'), (0, b'\xB0\x64\x00'), (0, b'\xB0\x06\x0C'), (0, b'\xB0\x26\x00'),   # bend range 12
         (0, b'\xC1\x14'), (0, b'\xB1\x0A\x1E'),
         (0, b'\x99\x24\x64'), (B(6), b'\x89\x24\x00'),          # kick held 0..6
         (B(1), b'\x90\x3C\x5A'), (B(8), b'\x80\x3C\x00'),        # ch0 C4 vel 90 held 1..8
         (B(2), b'\xB0\x07\x50'), (B(2), b'\x91\x40\x50'), (B(3), b'\x81\x40\x00'),
         (B(3), b'\xE0\x68\x47'), (B(3), b'\xB0\x40\x7F'),        # bend 0x2000+1000 (LSB 0x68 MSB 0x47), sustain on
         (B(4), b'\xFF\x51\x03\x03\xD0\x90'),                    # 240 bpm: a beat = 0.25 s
         (B(4), b'\xC0\x0A'), (B(4.5), b'\xB1\x01\x32'),
         (B(5), b'\xB1\x79\x00'),                                # ch1 reset all controllers (mod -> 0, pan kept)
         (B(5), b'\x99\x26\x50'), (B(9), b'\x89\x26\x00'),        # snare held 5..9 (drums are not restarted)
         (B(5), b'\x92\x30\x40'), (B(5), b'\x92\x34\x41'), (B(7), b'\x82\x30\x00'), (B(7.5), b'\x82\x34\x00'),
         (B(10), b'\xB0\x40\x00'),                               # sustain off
         (B(16), b'\xBF\x0B\x7F')]                               # song ends at beat 16 (5.0 s): 1.5 s of release tails
    return smf(E)
# song time of a beat: 0.5 s each up to beat 4, then 0.25 s
def t_of(beat): return beat * 0.5 if beat <= 4 else 2.0 + (beat - 4) * 0.25
SR = 44100

def chase(exe, f, sec=None, frame=None):
    fr = frame if frame is not None else int(sec * SR)
    out = subprocess.run([exe, f, str(fr)], capture_output=True, text=True, check=True).stdout.split('\n')
    hdr = dict(kv.split('=') for kv in out[0].split())
    ev = [tuple(int(x, 16) for x in l.split()) for l in out[1:] if l.strip()]
    return {k: int(v) for k, v in hdr.items()}, ev

def last_cc(ev, ch, cc):
    v = [b for (s, a, b) in ev if s == 0xB0 | ch and a == cc]
    return v[-1] if v else None

def daemon(binp, song_file, bank, tmp):
    """the daemon (ALSA null, silent): shorts 27 (play at), 26 (seek) on bus 2, frame 12 (position)"""
    base = os.path.join(tmp, 'base'); sd = os.path.join(base, 'songs'); os.makedirs(sd); os.makedirs(os.path.join(base, 'sfx'))
    open(os.path.join(sd, '01-seek.mid'), 'wb').write(open(song_file, 'rb').read())
    sock = os.path.join(tmp, 'avb.sock'); logf = os.path.join(tmp, 'd.log')
    p = subprocess.Popen([binp, '-n', '-s', sock, '-D', 'null', '-B', base, '-G', bank, '-m', sd, '-R', '0'],
                         stdout=open(logf, 'w'), stderr=subprocess.STDOUT, env=dict(os.environ, COCOMIXER_TEST_PACE='1'))
    try:
        for _ in range(100):
            if os.path.exists(sock): break
            time.sleep(0.05)
        c = socket.socket(socket.AF_UNIX); c.connect(sock); c.settimeout(0.5)
        def fr(cmd, *d): b = bytes([len(d), cmd, *d]); return b'\x7E' + b + bytes([(-sum(b)) & 0xFF])
        def log(): return open(logf).read()
        def wait(s, t=4.0, n=1):
            t0 = time.time()
            while time.time() - t0 < t:
                if log().count(s) >= n: return True
                time.sleep(0.05)
            return False
        def pos():
            c.sendall(fr(0x12, 2)); x = c.recv(64)
            return (x[4], int.from_bytes(x[5:9], 'big'), int.from_bytes(x[9:13], 'big')) if len(x) >= 14 and x[2] == 0x12 else None
        def ms3(v): return bytes([v >> 16, (v >> 8) & 255, v & 255])
        c.sendall(b'\x27\x02\x00\x01\x00\x00' + ms3(2600))
        check('daemon: 27 02 00 01 00 00 pos: song 1 starts at 0:02.600', wait('song 1: VLC schedule') and ' from 0:02.600' in log(), log()[-600:])
        time.sleep(0.2); q = pos()
        check(f'daemon: position query bus 2 ({q})', q and q[0] == 1 and 2600 <= q[1] <= 3300 and abs(q[2] - 5000) < 30, q)
        c.sendall(b'\x26\x02\x00' + ms3(1000))
        check('daemon: 26 02 00 pos: seek to 0:01.000 with a chase', wait('song 1: seek to 0:01.000'), log()[-400:])
        time.sleep(0.1); q = pos(); check(f'daemon: position after the seek ({q})', q and 1000 <= q[1] <= 1400, q)
        c.sendall(b'\x26\x02\x01' + ms3(5000)); check('daemon: seek 50% = 0:02.500', wait('song 1: seek to 0:02.500'), log()[-400:])
        c.sendall(b'\x26\x02\x00' + ms3(9000)); check('daemon: seek past the end (no loop): song stops', wait('seek to the end: song stops'), log()[-400:])
        time.sleep(1.0); q = pos(); check(f'daemon: stopped ({q})', q and q[0] == 0, q)
        c.sendall(b'\x27\x02\x00\x01\x01\x00' + ms3(4500))          # looped, from 4.5 s
        check('daemon: looped song from 0:04.500', wait('song 1: VLC schedule', n=2) and ' from 0:04.500' in log(), log()[-400:])
        time.sleep(1.0); q = pos(); check(f'daemon: the loop wrapped to the top ({q})', q and q[0] == 1 and q[1] < 1200, q)
        c.sendall(b'\x26\x02\x00' + ms3(7000)); check('daemon: looped seek past the end wraps (7 s of 5 s = 0:02.000)', wait('song 1: seek to 0:02.000'), log()[-400:])
        c.sendall(b'\x26\x03\x00' + ms3(1)); check('daemon: seek on bus 3 refused', wait('seek: bus 3 has no seek'))
        c.sendall(b'\x0A'); time.sleep(0.3)
        c.sendall(b'\x27\x02\x00\x01\x00\x00' + ms3(9000)); check('daemon: start past the end: not started', wait('start position is past the end: not started'), log()[-400:])
        err = [l for l in log().split('\n') if re.search(r'error|fail|underrun|xrun', l, re.I) and 'not started' not in l]
        check('daemon: no errors in the log', not err, err)
    finally:
        p.terminate(); p.wait(5)

def main():
    tmp = tempfile.mkdtemp(prefix='avbsongseek'); exe = os.path.join(tmp, 'chasetest')
    pc = os.environ.get('PKG_CONFIG_PATH', '')
    fl = os.path.join(ROOT, 'deps/fluidsynth')
    env = dict(os.environ, PKG_CONFIG_PATH=f'{fl}/lib/pkgconfig:{fl}/lib64/pkgconfig:{pc}')
    flags = subprocess.check_output(['pkg-config', '--cflags', '--libs', 'fluidsynth'], env=env, text=True).split()
    libdir = [x[2:] for x in flags if x.startswith('-L')]
    subprocess.check_call(['gcc', '-O2', '-Wall', '-Wextra', '-Werror', '-std=gnu11', '-pthread', '-I', os.path.join(ROOT, 'src'),
                           os.path.join(ROOT, 'tools/mixtest/chasetest.c'), os.path.join(ROOT, 'src/vlc_song_engine.c'),
                           os.path.join(ROOT, 'src/midi_schedule.c'),
                           # the engines share banks through src/sfbank.c (which also drives songs and live MIDI)
                           *[os.path.join(ROOT, 'src', f) for f in ('sfbank.c', 'midi.c', 'song.c', 'plat_linux.c')], *flags, *[f'-Wl,-rpath,{d}' for d in libdir], '-o', exe, '-lm'])
    f = os.path.join(tmp, 'seek.mid'); open(f, 'wb').write(song())
    h, ev = chase(exe, f, 0.0001)
    total_s = h['total'] / SR
    check(f'schedule length follows the tempo change (~{total_s:.2f} s, end at beat 16 = {t_of(16)} s)', abs(total_s - t_of(16)) < 0.05, h)
    # 2.6 s: after the tempo change, prog 10, CC121 on ch1; C4 held (sustain on), snare + ch2 notes held
    h, ev = chase(exe, f, 2.6)
    S = set(ev)
    check('ch0 bank MSB/LSB then program 10 (the last one)', [e for e in ev if e[0] in (0xB0, 0xC0) and e[1] in (0, 0x20, 10, 5) and (e[0] == 0xC0 or e[1] in (0, 0x20))][:3] == [(0xB0, 0, 1), (0xB0, 0x20, 0), (0xC0, 10, 0)], ev)
    check('ch0 volume 80 (last value), sustain on', last_cc(ev, 0, 7) == 80 and last_cc(ev, 0, 64) == 127, ev)
    i = ev.index((0xB0, 0x06, 0x0C)) if (0xB0, 0x06, 0x0C) in ev else -1
    check('ch0 RPN 0/0 (bend range) 12 resent with its select', i >= 2 and ev[i - 2:i] == [(0xB0, 0x65, 0), (0xB0, 0x64, 0)], ev)
    check('ch0 pitch bend 0x2000+1000', (0xE0, 0x68, 0x47) in S, ev)
    check('ch0 C4 restarted with velocity 90', (0x90, 0x3C, 0x5A) in S, ev)
    check('ch1 program 20, pan 30 kept by CC121', (0xC1, 0x14, 0) in S and last_cc(ev, 1, 10) == 30, ev)
    check('ch1 modulation reset by CC121 (not 50)', last_cc(ev, 1, 1) in (None, 0), ev)
    check('ch1 E4 released before the seek: not restarted', not any(e[0] == 0x91 for e in ev), ev)
    check('drum notes (channel 10) not restarted', not any(e[0] == 0x99 for e in ev), ev)
    check('ch2 two held notes restarted (vel 64/65)', (0x92, 0x30, 0x40) in S and (0x92, 0x34, 0x41) in S, ev)
    check('chase reports 3 restarted notes', h['notes'] == 3, h)
    i = ev.index((0x90, 0x3C, 0x5A))
    check('C4 restarted with the program it started with (5), then program 10 restored',
          ev[i - 3:i] == [(0xB0, 0, 1), (0xB0, 0x20, 0), (0xC0, 5, 0)] and ev[i + 1:i + 4] == [(0xB0, 0, 1), (0xB0, 0x20, 0), (0xC0, 10, 0)], ev[i - 4:i + 5])
    j = ev.index((0x92, 0x30, 0x40))
    check('ch2 notes: no program changes (same program throughout), after all controllers',
          not any(e[0] in (0xC2,) for e in ev[j - 1:]) and all(e[0] & 0xF0 != 0xB0 or e[0] & 15 != 2 for e in ev[j:]), ev[j - 2:])
    check('no note-off sent (system reset cleared the synth)', not any(e[0] & 0xF0 == 0x80 for e in ev), ev)
    # tempo honoured: CC1=50 at beat 4.5 (2.125 s) and CC121 at beat 5 (2.25 s); at 120 bpm throughout they would be 2.25 / 2.5 s
    h, ev = chase(exe, f, 2.2); check('2.2 s: ch1 mod 50 (after beat 4.5 at 240 bpm)', last_cc(ev, 1, 1) == 50, ev)
    h, ev = chase(exe, f, 2.1); check('2.1 s: ch1 mod not yet set', last_cc(ev, 1, 1) is None, ev)
    h, ev = chase(exe, f, 1.7); S = set(ev)
    check('1.7 s: ch0 still program 5, volume 80, bend set, sustain', (0xC0, 5, 0) in S and last_cc(ev, 0, 7) == 80 and (0xE0, 0x68, 0x47) in S, ev)
    check('1.7 s: only C4 restarted', h['notes'] == 1 and (0x90, 0x3C, 0x5A) in S, ev)
    h, ev = chase(exe, f, 0.4); check('0.4 s: C4 not yet on, volume 100, no bend', h['notes'] == 0 and last_cc(ev, 0, 7) == 100 and not any(e[0] == 0xE0 and e[1:] != (0, 0x40) for e in ev), ev)
    h, ev = chase(exe, f, total_s + 1); check('past the end: no notes held', h['notes'] == 0, h)
    h, ev = chase(exe, f, frame=0); check('frame 0: nothing held', h['notes'] == 0, h)
    # the real songs: the chase is bounded and never restarts drum notes
    for s in sorted(glob.glob(os.path.join(ROOT, 'songs', '*.mid')))[:3]:
        h, ev = chase(exe, s, 30)
        check(f'{os.path.basename(s)} @30 s: chase {h["events"]} events, {h["notes"]} notes, no drums', h['events'] < 3000 and not any(e[0] == 0x99 for e in ev), h)
    bank = os.environ.get('SEEK_BANK') or next(iter(sorted(glob.glob(os.path.join(ROOT, 'deps/src/fluidsynth-*/sf2/VintageDreamsWaves-v2.sf2'))
                                                           + glob.glob('/tmp/sbbase/deps/src/fluidsynth-*/sf2/VintageDreamsWaves-v2.sf2'))), None)
    if not bank or not os.path.exists(bank):
        print('(no bank: render checks skipped; set SEEK_BANK)')
    else:
        def render(frame, secs, pre=0):
            out = subprocess.run([exe, f, str(frame), bank, str(secs), str(pre)], capture_output=True, text=True, timeout=120).stdout
            return out, {k: float(v) for k, v in re.findall(r'(\w+)=([0-9.]+)', out.split('\n')[-2])}
        # baseline: the song played from the top; voices still in their release at the song's end
        # (the test bank has long releases) are the same with or without a seek - no extra (stuck) ones
        out0, r0 = render(0, 7); base = r0['end_voices']
        out, r = render(int(2.6 * SR), 3)
        check(f'render: sound right after a seek to 2.6 s (peak {r["peak300"]})', r['peak300'] > 0.005, out)
        check(f'render: no stuck notes after the song ends ({r["end_voices"]:.0f} release tails, as without a seek: {base:.0f})', r['end_voices'] <= base and r['ended'] == 1, out + out0)
        check('render: song position right after the seek', f'source_frame={int(2.6 * SR)}' in out, out)
        out, r = render(int(0.2 * SR), 6, pre=2.9)
        pv = int(re.search(r'pre_voices=(\d+)', out).group(1))
        check(f'render: seek back from 2.9 s with {pv} voices sounding, no stuck notes at the end', pv > 0 and r['end_voices'] <= base, out)
        out, r = render(int(2.6 * SR), 3, pre=1.2)
        check('render: seek forward over held notes, no stuck notes', r['end_voices'] <= base and r['failed'] == 0, out)
        v0 = [int(x) for x in re.findall(r't=0.00 voices=(\d+)', out)]
        check('render: the voices sounding before a seek stop at once (same voice count as a fresh start there)', v0 and v0[0] == int(re.findall(r't=0.00 voices=(\d+)', render(int(2.6 * SR), 0.3)[0])[0]), out)
        if '--bin' in sys.argv: daemon(sys.argv[sys.argv.index('--bin') + 1], f, bank, tmp)
    print('ALL PASS' if not fails else f'{fails} FAILED')
    return 1 if fails else 0

if __name__ == '__main__': sys.exit(main())

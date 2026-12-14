#!/usr/bin/env python3
"""test_seek.py - AV_Banger 1.4 music start positions and seeking (src/music.c, MUSIC n,loop,pos / SEEK 1,pos).
Makes a 20 s band-limited-noise test track as WAV, FLAC, Ogg Vorbis, MP3 (CBR and VBR with a Xing frame,
ID3v2 tag), AAC .m4a and raw ADTS .aac with ffmpeg, plays each through the real music core
(tools/mixtest/seektest.c, no ALSA, silent) and checks against the same decoder playing from the start:
  start at ms / percent; seek while playing (forward, backward, to 0); sample-accurate landing;
  music_now_ms / music_total_ms; looping track seeks wrap within the loop; past-the-end start / seek ends the
  track (non-loop); percent of an unknown length is ignored; a 9 min 13 s MP3 opens and seeks fast.
Needs gcc, ffmpeg (flac, libvorbis, libmp3lame, aac encoders) and numpy. GPL-2.0-or-later."""
import os, re, subprocess, sys, tempfile, time, wave
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import test_aac as ta
ROOT = ta.ROOT
fails = 0
def check(name, ok, info=''):
    global fails
    print(('PASS ' if ok else 'FAIL ') + name + ('' if ok else '  ' + str(info)), flush=True)
    if not ok: fails += 1

def build(out, faad):
    srcs = [os.path.join(ROOT, f) for f in ta.CORE + ['src/aac.c']]
    subprocess.check_call(['gcc', '-O2', '-Wall', '-Wextra', '-Werror', '-std=gnu11', '-pthread', '-DAVB_HAVE_AAC',
                           '-I', os.path.join(ROOT, ta.FAAD, 'include'), '-I', os.path.join(ROOT, 'src'),
                           os.path.join(ROOT, 'tools/mixtest/seektest.c'), *srcs, *faad, '-o', out, '-lm'])

def noise_wav(path, rate=44100, secs=20.0, seed=7):
    r = np.random.default_rng(seed); n = int(rate * secs)
    x = r.standard_normal((n + 64, 2))
    k = np.ones(6) / 6                                   # gentle low-pass: lossy codecs keep it well
    y = np.stack([np.convolve(x[:, c], k, 'same')[:n] for c in range(2)], 1)
    y *= 0.18 / y.std()
    q = np.clip(np.round(y * 32767), -32767, 32767).astype('<i2')
    w = wave.open(path, 'wb'); w.setnchannels(2); w.setsampwidth(2); w.setframerate(rate); w.writeframes(q.tobytes()); w.close()

def run(exe, f, rate, secs, tmp, start='-', seeks=(), loop=False, track=False):
    out = os.path.join(tmp, 'o.raw'); env = dict(os.environ); env.pop('LOOP', None); env.pop('TRACK', None)
    if loop: env['LOOP'] = '1'
    if track: env['TRACK'] = '1'
    args = [exe, f, str(rate), str(secs), out, start]
    for at, to in seeks: args += [str(at), str(to)]
    r = subprocess.run(args, capture_output=True, text=True, env=env, timeout=120)
    if r.returncode: raise RuntimeError(f'{f}: {r.stderr}')
    y = np.frombuffer(open(out, 'rb').read(), '<i2').reshape(-1, 2).astype(float)
    return y, r.stderr

def info(err, key, which=0):
    v = re.findall(key + r'=([0-9.]+)', err)
    return float(v[which]) if len(v) > which else None

def lag(ref, seg, expect, span=3000, n=6000):
    """where seg[0:n] sits in ref, relative to expect (samples); and the SNR there"""
    a = seg[200:200 + n, 0]
    lo = max(0, expect + 200 - span); hi = min(len(ref), expect + 200 + n + span)
    b = ref[lo:hi, 0]
    if len(b) < n: return None, 0
    c = np.correlate(b, a, 'valid'); k = int(np.argmax(c)); at = lo + k - 200
    e = seg[200:200 + n] - ref[at + 200:at + 200 + n]
    s = 10 * np.log10((seg[200:200 + n] ** 2).sum() / max((e ** 2).sum(), 1e-9))
    return at - expect, s

def main():
    tmp = tempfile.mkdtemp(prefix='avbseek'); exe = os.path.join(tmp, 'seektest')
    build(exe, ta.build_faad(tmp))
    src = os.path.join(tmp, 'src.wav'); noise_wav(src)
    ff = ta.ff
    # (AAC with -aac_pns 0: noise substitution draws from the decoder's random generator, so a seeked
    #  decode of PNS bands differs from a continuous one - correct, but not comparable sample by sample)
    files = {'wav': src}
    ff(src, os.path.join(tmp, 't.flac'), '-c:a', 'flac'); files['flac'] = os.path.join(tmp, 't.flac')
    ff(src, os.path.join(tmp, 't.ogg'), '-c:a', 'libvorbis', '-q:a', '6'); files['ogg'] = os.path.join(tmp, 't.ogg')
    ff(src, os.path.join(tmp, 't.mp3'), '-c:a', 'libmp3lame', '-b:a', '192k', '-id3v2_version', '3', '-metadata', 'title=seek'); files['mp3'] = os.path.join(tmp, 't.mp3')
    ff(src, os.path.join(tmp, 'v.mp3'), '-c:a', 'libmp3lame', '-q:a', '2'); files['mp3vbr'] = os.path.join(tmp, 'v.mp3')
    ff(src, os.path.join(tmp, 't.m4a'), '-c:a', 'aac', '-b:a', '192k', '-aac_pns', '0'); files['m4a'] = os.path.join(tmp, 't.m4a')
    ff(src, os.path.join(tmp, 't.aac'), '-c:a', 'aac', '-b:a', '192k', '-aac_pns', '0', '-f', 'adts'); files['adts'] = os.path.join(tmp, 't.aac')
    R = 44100
    for kind, f in files.items():
        lossy = kind not in ('wav', 'flac')
        tol = 1 if not lossy else 2
        minsnr = 60 if not lossy else 25
        ref, e0 = run(exe, f, R, 21, tmp)
        total = info(e0, 'total_ms'); 
        if kind == 'adts': total_known = bool(total)
        else:
            total_known = True
            check(f'{kind}: total length known ({total} ms)', total is not None and 19900 <= total <= 20200, e0)
        def land(name, y, at_out, pos_ms, tolx=tol):
            d, s = lag(ref, y[int(at_out * R):], int(round(pos_ms * R / 1000)))
            check(f'{kind}: {name} lands at {pos_ms} ms (off {d} samples, {s:.0f} dB)', d is not None and abs(d) <= tolx and s >= minsnr, (d, s))
        y, e = run(exe, f, R, 2, tmp, '7500'); land('start 7500 ms', y, 0, 7500)
        check(f'{kind}: now_ms after start ~7500', 7400 <= (info(e, 'now_ms') or 0) <= 7600, e)
        if total_known:
            y, e = run(exe, f, R, 2, tmp, '50%', track=True); land('start 50%', y, 0, int(total * 5000 // 10000), tol + 1)
            y, e = run(exe, f, R, 2, tmp, '25%', seeks=[(0.5, '75%')], track=True); land('seek to 75%', y, 0.5, int(total * 7500 // 10000), tol + 1)
        else:
            y, e = run(exe, f, R, 1, tmp, '50%', track=True)
            check(f'{kind}: start 50% of unknown length ignored (plays from 0)', 'length unknown' in e or 'unknown' in e, e)
            land('start 50% unknown -> from 0', y, 0, 0)
        y, e = run(exe, f, R, 3, tmp, '-', seeks=[(1.0, 12000)]); land('seek forward while playing', y, 1.0, 12000)
        land('before the seek (plays from 0)', y, 0, 0)
        check(f'{kind}: now_ms after seek ~12000', 11900 <= (info(e, 'after') or 0) <= 12100, e)
        y, e = run(exe, f, R, 3, tmp, '15000', seeks=[(0.5, 2000), (1.5, 0)])
        land('seek backward', y, 0.5, 2000); land('seek to 0', y, 1.5, 0)
        y, e = run(exe, f, R, 1.5, tmp, '19700', seeks=[(0.1, 5000)])          # file already read to its end
        land('seek after the file was read to its end (opened again)', y, 0.1, 5000)
        check(f'{kind}: ... still playing after it', 'state=1' in e.split('end ')[-1] and 'opened again' in e, e)
        if total_known:
            tm = int(total)
            y, e = run(exe, f, R, 2, tmp, '5000', seeks=[(0.5, tm + 3000)], loop=True)
            land('loop: seek past the end wraps', y, 0.5, 3000, tol + 1)
            y, e = run(exe, f, R, 2, tmp, str(tm - 500), loop=True)
            land('loop: start near the end', y, 0, tm - 500)
            # the loop wraps at the decoder's end: what follows is the track start (ADTS keeps its
            # < 1 frame of encoder padding in a loop, see src/aac.c, so its wrap point is not checked)
            if kind != 'adts':
                d, s = lag(ref, y[int(0.5 * R) + 2000:], 2000)
                check(f'{kind}: loop wrap after a start position continues from the top (off {d})', d is not None and abs(d) <= 50 and s > minsnr - 10, (d, s))
            y, e = run(exe, f, R, 1, tmp, '-', seeks=[(0.3, tm + 1000)])
            check(f'{kind}: non-loop seek past the end ends the track', 'track ends' in e and re.search(r'ended=1', e) and 'state=0' in e.split('end ')[-1], e)
            y, e = run(exe, f, R, 1, tmp, str(tm + 1000), track=True)
            check(f'{kind}: start past the end ends at once', 'past the end' in e and re.search(r'ended=1', e) and np.abs(y).max() == 0, e)
            # by path (the CoCoMp3 resume API) a saved position past the end plays from the start, as before 1.4
            y, e = run(exe, f, R, 1, tmp, str(tm + 1000))
            land('by path: saved position past the end plays from the start', y, 0, 0)
    # 48 kHz mixer: seek lands with the resampler reset (tolerance for the polyphase phase)
    ref48, _ = run(exe, files['flac'], 48000, 14, tmp)
    y, e = run(exe, files['flac'], 48000, 2, tmp, '-', seeks=[(0.5, 9000)])
    d, s = lag(ref48, y[24000:], 9000 * 48)
    # (the resampler restarts at the seek: its phase may differ from a continuous run by < 1 output sample)
    check(f'flac @48 kHz: seek lands within a sample (off {d} samples)', d is not None and abs(d) <= 1, (d, s))
    # long MP3 (the test 004 is 9:13): opening must not walk the file first; seeking far in is fast
    big = os.path.join(tmp, 'big.mp3')
    subprocess.check_call(['ffmpeg', '-v', 'error', '-y', '-f', 'lavfi', '-i', 'anoisesrc=d=553:c=pink:a=0.1:r=44100', '-ac', '2',
                           '-c:a', 'libmp3lame', '-b:a', '256k', big])
    y, e = run(exe, big, R, 1, tmp, '-', seeks=[(0.2, '90%')], track=True)
    om = info(e, 'open_ms'); sm = info(e, 'seek_ms'); tot = info(e, 'total', 1) if info(e, 'total', 1) else None
    print(f'  9:13 MP3 ({os.path.getsize(big) >> 20} MB): open {om} ms, seek to 90% {sm} ms, total {re.findall(r"seek rc=0 .* total=(\d+)", e)} ms')
    check('9:13 MP3: opens without walking the file (< 300 ms)', om is not None and om < 300, e)
    check('9:13 MP3: seek to 90% < 1500 ms (index walk in the decoder thread)', sm is not None and sm < 1500, e)
    tl = re.findall(r'seek rc=0 .* total=(\d+)', e)
    check('9:13 MP3: exact total after the index (553 s)', tl and abs(int(tl[0]) - 553000) < 100, e)
    check('9:13 MP3: now after 90% seek', abs((info(e, 'after') or 0) - 0.9 * 553000) < 200, e)
    print('ALL PASS' if not fails else f'{fails} FAILED')
    return 1 if fails else 0

if __name__ == '__main__': sys.exit(main())

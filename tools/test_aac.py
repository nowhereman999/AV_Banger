#!/usr/bin/env python3
"""test_aac.py - AV_Banger AAC music (src/aac.c + vendored FAAD2, src/music.c, src/chmap.c, src/mixer.c).
Makes AAC files with ffmpeg's native encoder (AAC-LC: .m4a, raw ADTS .aac, mono/stereo/5.1/7.1, 22.05-48 kHz)
and, when an fdkaac binary is found (env FDKAAC or PATH), HE-AAC (SBR) and HE-AACv2 (PS) files with the
iTunSMPB and ISO edit-list gapless styles. Plays them through the real music + mixer cores
(tools/mixtest/mctest.c, no ALSA, silent) and checks:
  decode vs the source (sample alignment, exact length from elst/iTunSMPB, SNR) and vs ffmpeg's decoder;
  channel mapping (7.1 1:1, 5.1 fold, stereo ITU downmix, mono) exactly as FLAC/WAV (test_multichannel.py);
  multichannel AAC ignores bus placement, stereo AAC follows it; gapless sample-exact loops (.m4a);
  start position / seek; numbered tracks NNN.m4a / NNN.aac, extension + sniffing; broken files;
  a make AAC=0 style build (decoder left out) and that WAV/MP3/OGG/FLAC output is bit-identical to f8c9555.
Needs gcc, ffmpeg (aac, flac, libvorbis, libmp3lame encoders), numpy and git. GPL-2.0-or-later."""
import glob, os, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import test_multichannel as mc
from test_multichannel import FL, FR, FC, LFE, BL, BR, SL, SR, check, check_matrix, downmix, write_wav, M3

ROOT = mc.ROOT
REF = os.environ.get('AAC_REF', 'f8c9555')
FAAD = 'src/vendor/faad2'
FAAD_DEFS = ['-DHAVE_INTTYPES_H=1', '-DHAVE_MEMCPY=1', '-DHAVE_STRING_H=1', '-DHAVE_STRINGS_H=1', '-DHAVE_SYS_STAT_H=1',
             '-DHAVE_SYS_TYPES_H=1', '-DHAVE_LRINTF=1', '-DAPPLY_DRC', '-DPACKAGE_VERSION="2.11.4"']
CORE = mc.CORE + ['src/chmap.c', 'src/flac_impl.c']

def build_faad(tmp):
    od = os.path.join(tmp, 'faad'); os.makedirs(od)
    srcs = sorted(glob.glob(os.path.join(ROOT, FAAD, 'libfaad', '*.c')))
    def cc(s):
        o = os.path.join(od, os.path.basename(s)[:-2] + '.o')
        subprocess.check_call(['gcc', '-O3', '-w', '-std=gnu11', *FAAD_DEFS, '-I', os.path.join(ROOT, FAAD, 'include'),
                               '-I', os.path.join(ROOT, FAAD, 'libfaad'), '-c', s, '-o', o])
        return o
    with ThreadPoolExecutor(8) as ex: return list(ex.map(cc, srcs))

def build(out, faad_objs, aac=True, root=ROOT, core=CORE):
    srcs = [os.path.join(root, f) for f in core + (['src/aac.c'] if os.path.exists(os.path.join(root, 'src/aac.c')) else [])]
    flags = ['-DAVB_HAVE_AAC', '-I', os.path.join(ROOT, FAAD, 'include')] if aac else []
    subprocess.check_call(['gcc', '-O2', '-Wall', '-Wextra', '-Werror', '-std=gnu11', '-pthread', *flags, '-I', os.path.join(root, 'src'),
                           os.path.join(root, 'tools/mixtest/mctest.c'), *srcs, *(faad_objs if aac else []), '-o', out, '-lm'])

def run(exe, f, rate, layout, secs, tmp, start=None, place=None, loop=False, trackdir=None, ok=True):
    pre = os.path.join(tmp, 'out'); env = dict(os.environ)
    for k in ('PLACE', 'LOOP', 'TRACKDIR'): env.pop(k, None)
    if place: env['PLACE'] = place
    if loop: env['LOOP'] = '1'
    if trackdir: env['TRACKDIR'] = trackdir
    r = subprocess.run([exe, str(f), str(rate), layout, str(secs), pre] + ([str(start)] if start is not None else []),
                       capture_output=True, text=True, env=env)
    if not ok: return r.returncode, r.stderr
    if r.returncode: raise RuntimeError(f'{f}: {r.stderr}')
    nch8 = {'71alsa': 8, '51alsa': 6}.get(layout) or int(layout)
    o0 = np.frombuffer(open(pre + '.o0', 'rb').read(), '<i2').reshape(-1, 2)
    return o0, open(pre + '.o8', 'rb').read(), nch8, r.stderr

def ff(src, dst, *opts): subprocess.check_call(['ffmpeg', '-v', 'error', '-y', '-i', src, *opts, dst])

def chirp_wav(path, rate, ch, secs=2.0, same=False):
    """aperiodic test signal (one rising chirp per channel, or the same on all): alignment is unambiguous"""
    n = int(rate * secs); t = np.arange(n) / rate; x = np.zeros((n, ch))
    for c in range(ch):
        k = 0 if same else c
        x[:, c] = 0.2 * np.sin(2 * np.pi * ((200 + 150 * k) * t + (400 + 50 * k) * t * t))
    q = np.round(x * 32767).astype('<i2')
    import wave
    w = wave.open(path, 'wb'); w.setnchannels(ch); w.setsampwidth(2); w.setframerate(rate); w.writeframes(q.tobytes()); w.close()
    return q.astype(float)

def lag_of(ref, y, a0=4000, n=4000):
    a = ref[a0:a0 + n]; b = y[:a0 + n + 8000]
    return int(np.argmax(np.correlate(b, a, 'valid'))) - a0

def snr(ref, y):
    m = min(len(ref), len(y)); e = y[:m] - ref[:m]
    return 10 * np.log10((ref[:m] ** 2).sum() / max((e ** 2).sum(), 1e-9))

def audible_len(y):
    nz = np.nonzero(np.abs(y).sum(1))[0]
    return int(nz[-1]) + 1 if len(nz) else 0

def main():
    for tool in ('gcc', 'ffmpeg', 'git'):
        if not shutil.which(tool): print(f'SKIP  {tool} not found'); return 0
    tmp = tempfile.mkdtemp(prefix='avbaac-'); f = lambda n: os.path.join(tmp, n)
    objs = build_faad(tmp)
    exe = f('mctest'); build(exe, objs)
    exe0 = f('mctest_noaac'); build(exe0, objs, aac=False)
    fdk = os.environ.get('FDKAAC') or shutil.which('fdkaac')
    P8 = [FL, FR, FC, LFE, BL, BR, SL, SR]; P6 = [FL, FR, FC, LFE, BL, BR]
    alsa71 = {FL: 0, FR: 1, BL: 2, BR: 3, FC: 4, LFE: 5, SL: 6, SR: 7}; exp71 = {c: {p: 1.0} for p, c in alsa71.items()}

    # ---- AAC-LC decode against the source
    ref = chirp_wav(f('c44.wav'), 44100, 2)
    ff(f('c44.wav'), f('c44.m4a'), '-c:a', 'aac', '-b:a', '256k'); ff(f('c44.wav'), f('c44.aac'), '-c:a', 'aac', '-b:a', '256k')
    o0, _, _, log = run(exe, f('c44.m4a'), 44100, '2', 2.3, tmp); y = o0.astype(float)
    check('stereo AAC-LC .m4a 44.1k: sample-aligned with the source (encoder priming removed via elst)', lag_of(ref[:, 0], y[:, 0]) == 0, lag_of(ref[:, 0], y[:, 0]))
    check('.m4a length exact (elst duration): 88200 frames, padding trimmed', audible_len(y) == len(ref), audible_len(y))
    s = snr(ref, y); check('.m4a 256k decode SNR vs source > 35 dB', s > 35, f'{s:.1f} dB')
    subprocess.check_call(['ffmpeg', '-v', 'error', '-y', '-i', f('c44.m4a'), '-f', 's16le', f('c44.raw')])
    fz = np.frombuffer(open(f('c44.raw'), 'rb').read(), '<i2').reshape(-1, 2).astype(float)
    s = snr(fz, y); check('FAAD2 output == ffmpeg\'s own AAC decoder (SNR > 60 dB, same alignment)', s > 60 and lag_of(fz[:, 0], y[:, 0]) == 0, f'{s:.1f} dB')
    a0, _, _, log = run(exe, f('c44.aac'), 44100, '2', 2.3, tmp); ya = a0.astype(float)
    check('raw ADTS .aac: aligned with the source too (FAAD2 drops the 1024-sample priming)', lag_of(ref[:, 0], ya[:, 0]) == 0)
    check('ADTS == .m4a sample for sample (same frames, two containers)', np.array_equal(a0[:len(ref)], o0[:len(ref)]))
    check('ADTS keeps the encoder padding (< 2048 frames; no length data in ADTS)', len(ref) <= audible_len(ya) < len(ref) + 2048, audible_len(ya))
    check('log names the format', '(aac)' in log, log.splitlines()[0])
    r48 = chirp_wav(f('c48.wav'), 48000, 2)
    ff(f('c48.wav'), f('c48.m4a'), '-c:a', 'aac', '-b:a', '256k', '-movie_timescale', '48000')
    o0, _, _, _ = run(exe, f('c48.m4a'), 48000, '2', 2.3, tmp); y = o0.astype(float)
    check('48k .m4a (movie timescale 48000): aligned, exact length', lag_of(r48[:, 0], y[:, 0]) == 0 and audible_len(y) == len(r48), audible_len(y))
    write_wav(f('mono22.wav'), 22050, [FC], 16, 1.6, ext=False, mono_tone=440); ff(f('mono22.wav'), f('mono22.m4a'), '-c:a', 'aac', '-b:a', '96k')
    o0, o8, n8, log = run(exe, f('mono22.m4a'), 48000, '71alsa', 1.4, tmp)
    lv = mc.levels(o0.tobytes(), 2, 48000, [440])
    check('mono AAC 22.05k (resampled to 48k): L = R, full level', np.array_equal(o0[:, 0], o0[:, 1]) and abs(lv[(0, 440)] - 1) < 0.03, f'{lv[(0, 440)]:.3f}')
    m8 = np.frombuffer(o8, '<i2').reshape(-1, 8)
    check('mono AAC on 7.1: only FL/FR carry it', np.abs(m8[:, 2:]).max() == 0 and np.abs(m8[:, :2]).max() > 1000)
    write_wav(f('st32.wav'), 32000, [FL, FR], 16, 1.6, ext=False); ff(f('st32.wav'), f('st32.m4a'), '-c:a', 'aac', '-b:a', '160k')
    o0, o8, n8, _ = run(exe, f('st32.m4a'), 48000, '71alsa', 1.4, tmp)
    check_matrix('stereo AAC 32k on 7.1 at 48k (resampled): L -> FL, R -> FR', o8, n8, 48000, [FL, FR], {0: {FL: 1}, 1: {FR: 1}}, 0.03)

    # ---- HE-AAC / HE-AACv2 (fdkaac, optional)
    if fdk:
        def fe(src, dst, *o): subprocess.check_call([fdk, *o, '-o', dst, src], stderr=subprocess.DEVNULL, stdout=subprocess.DEVNULL)
        fe(f('c44.wav'), f('he.m4a'), '-p', '5', '-b', '64'); fe(f('c44.wav'), f('he_iso.m4a'), '-p', '5', '-b', '64', '-G', '1')
        fe(f('c44.wav'), f('he.aac'), '-p', '5', '-b', '64', '-f', '2')
        refm = chirp_wav(f('m44.wav'), 44100, 2, same=True); fe(f('m44.wav'), f('hev2.m4a'), '-p', '29', '-b', '40')
        for name, rf, lim in (('he.m4a', ref, 20), ('he_iso.m4a', ref, 20), ('hev2.m4a', refm, 15)):
            o0, _, _, log = run(exe, f(name), 44100, '2', 2.3, tmp); y = o0.astype(float)
            kind = 'HE-AACv2 (SBR+PS)' if 'v2' in name else 'HE-AAC (SBR)'
            style = 'ISO elst' if 'iso' in name else 'iTunSMPB'
            lg = lag_of(rf.sum(1), y.sum(1), 8000, 12000)   # L+R over 0.27 s (PS stereo is parametric)
            check(f'{kind} {name} ({style}): aligned (priming + 961 SBR delay removed), exact length, SNR > {lim} dB',
                  lg == 0 and audible_len(y) == len(rf) and snr(rf, y) > lim, f'lag {lg} len {audible_len(y)} snr {snr(rf, y):.1f}')
        o0, _, _, log = run(exe, f('he.aac'), 44100, '2', 2.3, tmp)
        check('HE-AAC raw ADTS: plays at the SBR output rate (44.1k from a 22.05k core)', lag_of(ref[:, 0], o0[:, 0].astype(float)) == 3009 and snr(ref[:len(ref) - 3009], o0[3009:].astype(float)) > 20)
    else:
        print('SKIP  HE-AAC / HE-AACv2 (no fdkaac: set FDKAAC=/path/to/fdkaac)')

    # ---- multichannel: same speaker rules as FLAC / WAV
    write_wav(f('s8.wav'), 48000, P8, 16, 1.6); write_wav(f('s6.wav'), 44100, P6, 16, 1.6)
    ff(f('s8.wav'), f('s8.m4a'), '-c:a', 'aac', '-b:a', '512k'); ff(f('s8.wav'), f('s8.aac'), '-c:a', 'aac', '-b:a', '512k')
    ff(f('s6.wav'), f('s6.m4a'), '-c:a', 'aac', '-b:a', '384k'); ff(f('s6.wav'), f('s6.aac'), '-c:a', 'aac', '-b:a', '384k')
    o0, o8, n8, log = run(exe, f('s8.m4a'), 48000, '71alsa', 1.4, tmp)
    check_matrix('7.1 AAC .m4a 48k on 7.1: every channel on its own speaker', o8, n8, 48000, P8, exp71, 0.03)
    check_matrix('7.1 AAC on the stereo output 0: ITU downmix (as FLAC)', o0.tobytes(), 2, 48000, P8, downmix(P8), 0.03)
    check('log names the channel count (aac, 8 ch)', '(aac, 8 ch)' in log)
    _, p8, _, _ = run(exe, f('s8.m4a'), 48000, '71alsa', 1.4, tmp, place='1:80')
    check('multichannel AAC ignores bus placement (BUSROOM 1,180 changes nothing)', p8 == o8)
    _, o8, n8, _ = run(exe, f('s8.aac'), 48000, '71alsa', 1.4, tmp)
    check_matrix('7.1 AAC raw ADTS (PCE, AAC element order) on 7.1: 1:1', o8, n8, 48000, P8, exp71, 0.03)
    _, o8, n8, _ = run(exe, f('s8.m4a'), 48000, '51alsa', 1.4, tmp)
    exp51 = {0: {FL: 1}, 1: {FR: 1}, 4: {FC: 1}, 5: {LFE: 1}, 2: {SL: M3, BL: M3}, 3: {SR: M3, BR: M3}}
    check_matrix('7.1 AAC on 5.1: side + back folded at -3 dB each', o8, n8, 48000, P8, exp51, 0.03)
    _, o8, n8, _ = run(exe, f('s8.m4a'), 48000, '1', 1.4, tmp)
    dm = downmix(P8); mono = {0: {p: 0.5 * (dm[0].get(p, 0) + dm[1].get(p, 0)) for p in P8}}
    check_matrix('7.1 AAC on a mono output: (L+R)/2 of the stereo downmix', o8, n8, 48000, P8, mono, 0.03)
    o0, o8, n8, _ = run(exe, f('s6.m4a'), 48000, '71alsa', 1.4, tmp)
    check_matrix('5.1 AAC 44.1k (resampled) on 7.1: surrounds on the side pair, back silent', o8, n8, 48000, P6,
                 {0: {FL: 1}, 1: {FR: 1}, 4: {FC: 1}, 5: {LFE: 1}, 6: {BL: 1}, 7: {BR: 1}}, 0.03)
    check_matrix('5.1 AAC on stereo output 0: ITU downmix', o0.tobytes(), 2, 48000, P6, downmix(P6), 0.03)
    _, o8, n8, _ = run(exe, f('s6.aac'), 48000, '51alsa', 1.4, tmp)
    check_matrix('5.1 AAC raw ADTS on 5.1: 1:1', o8, n8, 48000, P6, {0: {FL: 1}, 1: {FR: 1}, 4: {FC: 1}, 5: {LFE: 1}, 2: {BL: 1}, 3: {BR: 1}}, 0.03)
    # stereo AAC keeps bus placement
    write_wav(f('st48.wav'), 48000, [FL, FR], 16, 1.6, ext=False); ff(f('st48.wav'), f('st48.m4a'), '-c:a', 'aac', '-b:a', '192k')
    _, u8, _, _ = run(exe, f('st48.m4a'), 48000, '71alsa', 1.4, tmp)
    _, b8, _, _ = run(exe, f('st48.m4a'), 48000, '71alsa', 1.4, tmp, place='1:80')
    u = np.frombuffer(u8, '<i2').reshape(-1, 8).astype(float); b = np.frombuffer(b8, '<i2').reshape(-1, 8).astype(float)
    en = lambda x, c: float((x[:, c] ** 2).sum())
    check('stereo AAC follows bus placement: BUSROOM 1,180 moves it from the front pair to the back',
          en(u, 0) > 100 * en(u, 2) and en(b, 2) + en(b, 3) > 100 * (en(b, 0) + en(b, 1)))

    # ---- loops and start positions
    chirp_wav(f('short.wav'), 44100, 2, secs=0.3); ff(f('short.wav'), f('short.m4a'), '-c:a', 'aac', '-b:a', '192k', '-movie_timescale', '44100')
    ff(f('short.wav'), f('short.aac'), '-c:a', 'aac', '-b:a', '192k')
    loops = [('short.m4a', 'AAC-LC .m4a', True), ('short.aac', 'raw ADTS', False)]
    if fdk: fe(f('short.wav'), f('short_he.m4a'), '-p', '5', '-b', '64'); loops.append(('short_he.m4a', 'HE-AAC .m4a', True))
    for name, what, exact in loops:
        one, _, _, _ = run(exe, f(name), 44100, '2', 0.6, tmp); N = audible_len(one.astype(float))
        lp, _, _, _ = run(exe, f(name), 44100, '2', 1.2, tmp, loop=True)
        same = all(np.array_equal(lp[k * N:(k + 1) * N], one[:N]) for k in range(3))
        check(f'{what} loop: every pass bit-identical, period {N} frames' + (' = the source length (gapless)' if exact else ' (includes the ADTS padding)'),
              same and (N == 13230 if exact else N > 13230), N)
    n = 48000; t = np.arange(2 * n) / 48000
    step = np.zeros((2 * n, 2)); step[:, 0] = step[:, 1] = 0.25 * np.where(t < 1.0, np.sin(2 * np.pi * 300 * t), np.sin(2 * np.pi * 600 * t))
    import wave
    w = wave.open(f('step.wav'), 'wb'); w.setnchannels(2); w.setsampwidth(2); w.setframerate(48000); w.writeframes(np.round(step * 32767).astype('<i2').tobytes()); w.close()
    for ext in ('m4a', 'aac'):
        ff(f('step.wav'), f('step.' + ext), '-c:a', 'aac', '-b:a', '192k')
        o0, _, _, _ = run(exe, f('step.' + ext), 48000, '2', 0.5, tmp, start=1200)
        seg = o0[2400:2400 + 9600, 0].astype(float); tt = np.arange(len(seg)) / 48000
        a3 = 2 / len(seg) * abs(np.dot(seg, np.exp(-2j * np.pi * 300 * tt))) / 32767 / 0.25
        a6 = 2 / len(seg) * abs(np.dot(seg, np.exp(-2j * np.pi * 600 * tt))) / 32767 / 0.25
        check(f'.{ext} start position (1200 ms): only the second part plays', a6 > 0.95 and a3 < 0.02, f'{a3:.3f} {a6:.3f}')
    full, _, _, _ = run(exe, f('c44.m4a'), 44100, '2', 2.0, tmp)
    sk, _, _, _ = run(exe, f('c44.m4a'), 44100, '2', 1.0, tmp, start=500)
    s = snr(full[22050:22050 + 40000].astype(float), sk[:40000].astype(float))
    check('.m4a seek is sample-accurate: start 500 ms == the full decode from frame 22050 (SNR > 60 dB)', s > 60, f'{s:.1f} dB')
    sk, _, _, _ = run(exe, f('c44.aac'), 44100, '2', 1.0, tmp, start=500)
    s = snr(full[22050:22050 + 40000].astype(float), sk[:40000].astype(float))
    check('ADTS seek is sample-accurate too (frame index from a header scan)', s > 60, f'{s:.1f} dB')
    o0, _, _, log = run(exe, f('c44.m4a'), 44100, '2', 0.3, tmp, start=60000)
    check('start position past the end: plays from the start (as FLAC)', np.array_equal(o0[:8000], full[:8000]))

    # ---- numbered tracks, extensions, sniffing
    td = f('tracks'); os.makedirs(td)
    shutil.copy(f('st48.m4a'), os.path.join(td, '001.m4a')); shutil.copy(f('c44.aac'), os.path.join(td, '002.aac'))
    shutil.copy(f('st48.m4a'), os.path.join(td, '00003.m4a'))
    ff(f('st48.wav'), os.path.join(td, '004.mp3'), '-c:a', 'libmp3lame'); shutil.copy(f('st48.m4a'), os.path.join(td, '004.m4a'))
    for tn, want in ((1, '(aac)'), (2, '(aac)'), (3, '(aac)'), (4, '(mp3)')):
        _, _, _, log = run(exe, tn, 48000, '2', 0.2, tmp, trackdir=td)
        check(f'numbered track {tn} ({"NNN.m4a" if tn == 1 else "NNN.aac" if tn == 2 else "NNNNN.m4a" if tn == 3 else "004.mp3 before 004.m4a"}) -> {want}',
              f'playing track {tn} {want}' in log, log.splitlines()[0])
    shutil.copy(f('c44.m4a'), f('noext')); shutil.copy(f('c44.aac'), f('adts.bin')); shutil.copy(f('c44.m4a'), f('clip.mp4'))
    ff(f('c44.wav'), f('id3.aac'), '-c:a', 'aac', '-f', 'adts', '-write_id3v2', '1', '-metadata', 'title=AV_Banger')
    ff(f('c44.wav'), f('qt.mov'), '-c:a', 'aac')
    for name, what in (('noext', 'MP4 without an extension (ftyp sniff)'), ('adts.bin', 'ADTS with an unknown extension (FFF sniff)'),
                       ('clip.mp4', '.mp4 extension'), ('id3.aac', 'ADTS with an ID3v2 tag in front'), ('qt.mov', 'QuickTime .mov (esds inside a wave box, sniffed)')):
        o0, _, _, log = run(exe, f(name), 44100, '2', 0.5, tmp)
        check(f'{what} plays as AAC', '(aac)' in log and np.abs(o0).max() > 1000)

    # ---- broken files, decoder left out
    open(f('junk.aac'), 'wb').write(np.random.default_rng(5).integers(0, 256, 50000, dtype=np.uint8).tobytes())
    rc, log = run(exe, f('junk.aac'), 44100, '2', 0.3, tmp, ok=False)
    check('random bytes as .aac: refused with a log line, no crash', rc == 1 and 'bad aac' in log, log.strip().splitlines()[0])
    ff(f('c44.wav'), f('fast.m4a'), '-c:a', 'aac', '-movflags', '+faststart')
    d = open(f('fast.m4a'), 'rb').read(); open(f('trunc.m4a'), 'wb').write(d[:len(d) * 6 // 10])
    rc, log = run(exe, f('trunc.m4a'), 44100, '2', 3.0, tmp, ok=False)
    check('truncated .m4a (moov first): plays what is there, then ends, no crash', rc == 0)
    d = open(f('c44.m4a'), 'rb').read(); open(f('nomoov.m4a'), 'wb').write(d[:len(d) // 2])
    rc, log = run(exe, f('nomoov.m4a'), 44100, '2', 0.3, tmp, ok=False)
    check('truncated .m4a without its moov (moov last): refused, no crash', rc == 1 and 'no moov box' in log, log.strip().splitlines()[0])
    rc, log = run(exe0, f('c44.m4a'), 44100, '2', 0.3, tmp, ok=False)
    check('built without AAC (make AAC=0): .m4a refused with "AAC support not built in", no crash', rc == 1 and 'not built in' in log, log.strip().splitlines()[0])
    a, _, _, _ = run(exe0, f('st48.wav'), 48000, '71alsa', 0.5, tmp); b, _, _, _ = run(exe, f('st48.wav'), 48000, '71alsa', 0.5, tmp)
    check('built without AAC: WAV still plays, identical', np.array_equal(a, b))

    # ---- everything that is not AAC: bit-identical to the FLAC branch head
    refd = f('ref'); os.makedirs(refd)
    subprocess.check_call(f'git -C {ROOT} archive {REF} src | tar -x -C {refd}', shell=True)
    os.makedirs(os.path.join(refd, 'tools/mixtest')); shutil.copy(os.path.join(ROOT, 'tools/mixtest/mctest.c'), os.path.join(refd, 'tools/mixtest'))
    rexe = f('mctest_ref'); build(rexe, objs, aac=False, root=refd)
    ff(f('st48.wav'), f('st.ogg'), '-c:a', 'libvorbis'); ff(f('st48.wav'), f('st.mp3'), '-c:a', 'libmp3lame'); ff(f('st48.wav'), f('st.flac'), '-c:a', 'flac')
    ff(f('s8.wav'), f('s8.flac'), '-c:a', 'flac')
    for name in ('st48.wav', 'st.ogg', 'st.mp3', 'st.flac', 's8.flac', 's6.wav', 'mono22.wav'):
        for rate, lay in ((44100, '71alsa'), (48000, '2')):
            a0, a8, _, _ = run(exe, f(name), rate, lay, 1.0, tmp); b0, b8, _, _ = run(rexe, f(name), rate, lay, 1.0, tmp)
            check(f'{name} at {rate} (outputs 0 + 8 {lay}): bit-identical to {REF}', np.array_equal(a0, b0) and a8 == b8 and len(a8) > 0)
    shutil.rmtree(tmp, ignore_errors=True)
    print(f'{"ALL PASS" if not mc.FAILS else str(len(mc.FAILS)) + " FAIL"}')
    return 1 if mc.FAILS else 0

if __name__ == '__main__':
    sys.exit(main())

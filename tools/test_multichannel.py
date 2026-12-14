#!/usr/bin/env python3
"""test_multichannel.py - AV_Banger 1.4 FLAC + multichannel music (src/music.c, src/chmap.c, src/mixer.c).
Generates 1/2/6/7/8-channel WAV (16/24-bit, WAVE_FORMAT_EXTENSIBLE), FLAC and Ogg Vorbis test files with a
distinct tone per speaker position, plays them through the real music + mixer cores (tools/mixtest/mctest.c,
no ALSA, silent) and checks which speaker each tone lands on and at what level:
  7.1 out: 1:1;  5.1 out: side+back folded (-3 dB each);  stereo: ITU-style downmix (C/surrounds -3 dB,
  LFE -10 dB, +3 dB max per row, limiter for the rest);  mono: (L+R)/2 of that.
Also: mono/stereo files are bit-identical to 92563c5 (WAV/OGG/MP3), stereo FLAC == the same WAV,
24-bit FLAC == 24-bit WAV, start position, bus placement ignored by multichannel music.
Needs gcc, ffmpeg (flac, libvorbis, libmp3lame encoders), numpy and git. GPL-2.0-or-later."""
import os, struct, subprocess, sys, tempfile, shutil
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REF = os.environ.get('MC_REF', '92563c5')
FAILS = []
def check(name, ok, info=''):
    print(('PASS' if ok else 'FAIL') + '  ' + name + ('  ' + str(info) if info else ''))
    if not ok: FAILS.append(name)

FL, FR, FC, LFE, BL, BR, FLC, FRC, BC, SL, SR = range(11)
NAME = {FL: 'FL', FR: 'FR', FC: 'FC', LFE: 'LFE', BL: 'BL', BR: 'BR', BC: 'BC', SL: 'SL', SR: 'SR'}
FREQ = {FL: 300, FR: 450, FC: 600, LFE: 120, BL: 750, BR: 900, BC: 1350, SL: 1050, SR: 1200}
AMP = 0.25
CORE = ['src/music.c', 'src/mixer.c', 'src/wav.c', 'src/resample.c', 'src/mp3_impl.c', 'src/ogg_impl.c']

def mask_of(pos): return sum(1 << p for p in pos)
def write_wav(path, rate, pos, bits, secs, ext=True, freqs=None, mono_tone=None):
    n = int(rate * secs); t = np.arange(n) / rate; ch = len(pos)
    data = np.zeros((n, ch))
    for i, p in enumerate(pos):
        f = (freqs or FREQ)[p] if mono_tone is None else mono_tone
        data[:, i] = AMP * np.sin(2 * np.pi * f * t)
    full = (1 << (bits - 1)) - 1
    q = np.round(data * full).astype(np.int64)
    if bits == 16: raw = q.astype('<i2').tobytes()
    elif bits == 24:
        b = (q & 0xFFFFFF).astype('<u4').tobytes(); raw = b''.join(b[i:i + 3] for i in range(0, len(b), 4))
    else: raw = (q + 128).astype('u1').tobytes()
    ba = ch * bits // 8
    if ext:
        fmt = struct.pack('<HHIIHHHHI', 0xFFFE, ch, rate, rate * ba, ba, bits, 22, bits, mask_of(pos)) + \
              struct.pack('<IHH8s', 1, 0, 0x10, bytes([0x80, 0, 0, 0xAA, 0, 0x38, 0x9B, 0x71]))
    else: fmt = struct.pack('<HHIIHH', 1, ch, rate, rate * ba, ba, bits)
    body = b'WAVE' + b'fmt ' + struct.pack('<I', len(fmt)) + fmt + b'data' + struct.pack('<I', len(raw)) + raw
    open(path, 'wb').write(b'RIFF' + struct.pack('<I', len(body)) + body)

def ff(src, dst, *opts):
    subprocess.check_call(['ffmpeg', '-v', 'error', '-y', '-i', src, *opts, dst])

def build(srcroot, out):
    subprocess.check_call(['gcc', '-O2', '-Wall', '-Wextra', '-Werror', '-std=gnu11', '-pthread', '-I', os.path.join(srcroot, 'src'),
                           os.path.join(srcroot, 'tools/mixtest/mctest.c')] +
                          [os.path.join(srcroot, f) for f in CORE + [f for f in ('src/chmap.c', 'src/flac_impl.c', 'src/aac.c') if os.path.exists(os.path.join(srcroot, f))]] +
                          ['-o', out, '-lm'])

def run(exe, f, rate, layout, secs, tmp, start=None, place=None):
    pre = os.path.join(tmp, 'out'); env = dict(os.environ)
    if place: env['PLACE'] = place
    else: env.pop('PLACE', None)
    r = subprocess.run([exe, f, str(rate), layout, str(secs), pre] + ([str(start)] if start is not None else []),
                       capture_output=True, text=True, env=env)
    if r.returncode: raise RuntimeError(r.stderr)
    st = [l for l in r.stderr.splitlines() if l.startswith('starves=')]
    nch8 = {'71alsa': 8, '51alsa': 6}.get(layout) or int(layout)
    return (open(pre + '.o0', 'rb').read(), open(pre + '.o8', 'rb').read(), nch8, int(st[-1].split('=')[1]) if st else -1, r.stderr)

def levels(raw, nch, rate, freqs):
    x = np.frombuffer(raw, '<i2').reshape(-1, nch).astype(float)
    a, n = int(0.3 * rate), rate                     # 1 s window from 0.3 s: whole cycles of every test tone
    seg = x[a:a + n]; t = np.arange(n) / rate
    return {(c, f): 2 / n * abs(np.dot(seg[:, c], np.exp(-2j * np.pi * f * t))) / 32767.0 / AMP for c in range(nch) for f in freqs}

def check_matrix(name, raw, nch, rate, pos, exp, tol, lossy_lfe=False):
    """exp: {out ch: {position: gain}}; every other (ch, tone) must be silent (< tol). lossy_lfe: the encoder
    changes the LFE level (libvorbis), so only where it goes is checked"""
    lv = levels(raw, nch, rate, sorted({FREQ[p] for p in pos}))
    bad = []
    for c in range(nch):
        for p in pos:
            want = exp.get(c, {}).get(p, 0.0); got = lv[(c, FREQ[p])]
            if lossy_lfe and p == LFE and want > 0 and got > 0.5 * want: continue
            if abs(got - want) > tol * max(1.0, want): bad.append(f'ch{c} {NAME[p]} want {want:.3f} got {got:.3f}')
    check(name, not bad, '; '.join(bad[:6]))

M3, LF = 0.70710678, 0.31622777
def downmix(pos):
    """stereo rows (spec restated): L = FL + .707 FC + .316 LFE + .707 (SL, BL), .5 BC; scaled to +3 dB max"""
    side = SL in pos or SR in pos
    L = {FL: 1, FC: M3, LFE: LF, SL: M3, BL: M3, BC: 0.5}; R = {FR: 1, FC: M3, LFE: LF, SR: M3, BR: M3, BC: 0.5}
    L = {p: g for p, g in L.items() if p in pos}; R = {p: g for p, g in R.items() if p in pos}
    k = min(1.0, 1.41421356 / max(sum(L.values()), sum(R.values())))
    return {0: {p: g * k for p, g in L.items()}, 1: {p: g * k for p, g in R.items()}}

def main():
    for tool in ('gcc', 'ffmpeg', 'git'):
        if not shutil.which(tool): print(f'SKIP  {tool} not found'); return 0
    tmp = tempfile.mkdtemp(prefix='avbmc-')
    exe = os.path.join(tmp, 'mctest'); build(ROOT, exe)
    P8 = [FL, FR, FC, LFE, BL, BR, SL, SR]; P6 = [FL, FR, FC, LFE, BL, BR]; P7 = [FL, FR, FC, LFE, BC, SL, SR]
    f = lambda n: os.path.join(tmp, n)
    write_wav(f('s8_24.wav'), 48000, P8, 24, 1.6); ff(f('s8_24.wav'), f('s8_24.flac'), '-c:a', 'flac')
    write_wav(f('s6_16.wav'), 44100, P6, 16, 1.6); ff(f('s6_16.wav'), f('s6_16.flac'), '-c:a', 'flac')
    write_wav(f('s7_16.wav'), 48000, P7, 16, 1.6)
    ff(f('s8_24.wav'), f('s8.ogg'), '-c:a', 'libvorbis', '-q:a', '8'); ff(f('s6_16.wav'), f('s6.ogg'), '-c:a', 'libvorbis', '-q:a', '8')
    # 1:1 on 7.1 (ALSA order FL FR RL RR FC LFE SL SR: back = ch 2/3, side = ch 6/7)
    alsa71 = {FL: 0, FR: 1, BL: 2, BR: 3, FC: 4, LFE: 5, SL: 6, SR: 7}
    exp71 = {c: {p: 1.0} for p, c in alsa71.items()}
    o0, o8, n8, sv, _ = run(exe, f('s8_24.flac'), 48000, '71alsa', 1.4, tmp)
    check_matrix('7.1 FLAC 24-bit 48k on 7.1: every channel on its own speaker (FL FR FC LFE BL BR SL SR)', o8, n8, 48000, P8, exp71, 0.01)
    check_matrix('7.1 FLAC on the stereo output 0: ITU downmix (C/surrounds -3 dB, LFE -10 dB, +3 dB row cap)', o0, 2, 48000, P8, downmix(P8), 0.01)
    check('no starves (7.1 FLAC)', sv == 0, sv)
    a0, a8, _, sa, _ = run(exe, f('s8_24.wav'), 48000, '71alsa', 1.4, tmp)
    check('7.1 WAV 24-bit extensible == the same 7.1 FLAC (both outputs, bit-exact)', a0 == o0 and a8 == o8, f'starves {sv} {sa}')
    _, p8, _, sp, _ = run(exe, f('s8_24.flac'), 48000, '71alsa', 1.4, tmp, place='1:80')
    check('multichannel music ignores bus placement (BUSROOM 1,180 changes nothing)', p8 == o8, f'starves {sp}')
    o0, o8, n8, _, _ = run(exe, f('s8_24.wav'), 48000, '51alsa', 1.4, tmp)
    exp51 = {0: {FL: 1}, 1: {FR: 1}, 4: {FC: 1}, 5: {LFE: 1}, 2: {SL: M3, BL: M3}, 3: {SR: M3, BR: M3}}
    check_matrix('7.1 WAV on 5.1: side + back folded onto the surrounds at -3 dB each', o8, n8, 48000, P8, exp51, 0.01)
    o0, o8, n8, _, _ = run(exe, f('s8_24.wav'), 48000, '1', 1.4, tmp)
    dm = downmix(P8); mono = {0: {p: 0.5 * (dm[0].get(p, 0) + dm[1].get(p, 0)) for p in P8}}
    check_matrix('7.1 on a mono output: (L+R)/2 of the stereo downmix', o8, n8, 48000, P8, mono, 0.01)
    o0, o8, n8, _, _ = run(exe, f('s6_16.flac'), 48000, '71alsa', 1.4, tmp)
    exp = {0: {FL: 1}, 1: {FR: 1}, 4: {FC: 1}, 5: {LFE: 1}, 6: {BL: 1}, 7: {BR: 1}}
    check_matrix('5.1 FLAC 16-bit 44.1k (resampled) on 7.1: surrounds on the side pair (110 deg -> 90), back silent', o8, n8, 48000, P6, exp, 0.03)
    o0, o8, n8, _, _ = run(exe, f('s6_16.flac'), 48000, '51alsa', 1.4, tmp)
    check_matrix('5.1 FLAC on 5.1: 1:1', o8, n8, 48000, P6, {0: {FL: 1}, 1: {FR: 1}, 4: {FC: 1}, 5: {LFE: 1}, 2: {BL: 1}, 3: {BR: 1}}, 0.03)
    check_matrix('5.1 FLAC on stereo output 0: ITU downmix', o0, 2, 48000, P6, downmix(P6), 0.03)
    o0, o8, n8, _, _ = run(exe, f('s7_16.wav'), 48000, '71alsa', 1.4, tmp)
    exp = {0: {FL: 1}, 1: {FR: 1}, 4: {FC: 1}, 5: {LFE: 1}, 6: {SL: 1}, 7: {SR: 1}, 2: {BC: M3}, 3: {BC: M3}}
    check_matrix('6.1 WAV (FL FR FC LFE BC SL SR) on 7.1: BC on both backs at -3 dB', o8, n8, 48000, P7, exp, 0.01)
    check_matrix('6.1 WAV on stereo: BC -6 dB each side', o0, 2, 48000, P7, downmix(P7), 0.01)
    o0, o8, n8, _, _ = run(exe, f('s8.ogg'), 48000, '71alsa', 1.4, tmp)
    check_matrix('7.1 Ogg Vorbis (Vorbis channel order) on 7.1: every channel on its speaker', o8, n8, 48000, P8, exp71, 0.04, True)
    o0, o8, n8, _, _ = run(exe, f('s6.ogg'), 48000, '2', 1.4, tmp)
    check_matrix('5.1 Ogg Vorbis (44.1k) on a stereo output: ITU downmix', o8, n8, 48000, P6, downmix(P6), 0.04, True)
    # start position: FL 300 Hz for 1 s, then 600 Hz; start at 1200 ms -> only 600 Hz
    n = 48000; t = np.arange(2 * n) / 48000
    write_wav(f('step.wav'), 48000, P6, 16, 2.0)
    raw = bytearray(open(f('step.wav'), 'rb').read()); off = raw.index(b'data') + 8
    pcm = np.frombuffer(bytes(raw[off:]), '<i2').reshape(-1, 6).copy()
    pcm[:, 0] = np.round(AMP * 32767 * np.where(t < 1.0, np.sin(2 * np.pi * 300 * t), np.sin(2 * np.pi * 600 * t)))
    raw[off:] = pcm.tobytes(); open(f('step.wav'), 'wb').write(raw); ff(f('step.wav'), f('step.flac'), '-c:a', 'flac')
    o0, o8, n8, _, _ = run(exe, f('step.flac'), 48000, '71alsa', 0.5, tmp, start=1200)
    x = np.frombuffer(o8, '<i2').reshape(-1, 8)[:, 0].astype(float); seg = x[2400:2400 + 9600]; tt = np.arange(len(seg)) / 48000
    a3 = 2 / len(seg) * abs(np.dot(seg, np.exp(-2j * np.pi * 300 * tt))) / 32767 / AMP
    a6 = 2 / len(seg) * abs(np.dot(seg, np.exp(-2j * np.pi * 600 * tt))) / 32767 / AMP
    check('FLAC start position (1200 ms): only the second part plays', a6 > 0.95 and a3 < 0.02, f'{a3:.3f} {a6:.3f}')
    # mono / stereo files: unchanged, bit for bit, against the reference revision
    ref = os.path.join(tmp, 'ref'); os.makedirs(ref)
    subprocess.check_call(f'git -C {ROOT} archive {REF} src | tar -x -C {ref}', shell=True)
    os.makedirs(os.path.join(ref, 'tools/mixtest')); shutil.copy(os.path.join(ROOT, 'tools/mixtest/mctest.c'), os.path.join(ref, 'tools/mixtest'))
    rexe = os.path.join(tmp, 'mctest_ref'); build(ref, rexe)
    write_wav(f('st16.wav'), 44100, [FL, FR], 16, 1.6, ext=False)
    write_wav(f('st16x.wav'), 48000, [FL, FR], 16, 1.6, ext=True)
    write_wav(f('mono8.wav'), 22050, [FC], 8, 1.6, ext=False, mono_tone=440)
    ff(f('st16.wav'), f('st.ogg'), '-c:a', 'libvorbis', '-q:a', '5'); ff(f('st16.wav'), f('st.mp3'), '-c:a', 'libmp3lame', '-b:a', '192k')
    ff(f('mono8.wav'), f('mono.ogg'), '-c:a', 'libvorbis', '-ac', '1'); ff(f('st16.wav'), f('st16.flac'), '-c:a', 'flac')
    write_wav(f('st24.wav'), 48000, [FL, FR], 24, 1.6, ext=False); ff(f('st24.wav'), f('st24.flac'), '-c:a', 'flac')
    write_wav(f('mono16.wav'), 44100, [FC], 16, 1.6, ext=False, mono_tone=440); ff(f('mono16.wav'), f('mono16.flac'), '-c:a', 'flac')
    for name in ('st16.wav', 'st16x.wav', 'mono8.wav', 'st.ogg', 'mono.ogg', 'st.mp3'):
        for rate, lay in ((44100, '71alsa'), (48000, '2')):
            new = run(exe, f(name), rate, lay, 1.0, tmp)[:2]; old = run(rexe, f(name), rate, lay, 1.0, tmp)[:2]
            check(f'{name} at {rate} (outputs 0 + 8 {lay}): bit-identical to {REF}', new == old and len(new[0]) > 0)
    new = run(exe, f('st16.wav'), 44100, '71alsa', 1.0, tmp, place='1:80')[:2]; old = run(rexe, f('st16.wav'), 44100, '71alsa', 1.0, tmp, place='1:80')[:2]
    check(f'stereo WAV with BUSROOM 1,180: bit-identical to {REF} (placement still applies to stereo music)', new == old)
    for a, b in (('st16.flac', 'st16.wav'), ('st24.flac', 'st24.wav'), ('mono16.flac', 'mono16.wav')):
        check(f'{a} plays bit-identical to {b}', run(exe, f(a), 44100, '71alsa', 1.0, tmp)[:2] == run(exe, f(b), 44100, '71alsa', 1.0, tmp)[:2])
    o0, o8, n8, _, log = run(exe, f('st24.wav'), 48000, '71alsa', 1.4, tmp)
    check_matrix('24-bit stereo WAV (new): L -> FL, R -> FR at full level', o8, n8, 48000, [FL, FR], {0: {FL: 1}, 1: {FR: 1}}, 0.01)
    check('log names the channel count for multichannel files', ', 8 ch)' in run(exe, f('s8_24.flac'), 48000, '2', 0.2, tmp)[4])
    shutil.rmtree(tmp, ignore_errors=True)
    print(f'{"ALL PASS" if not FAILS else str(len(FAILS)) + " FAIL"}')
    return 1 if FAILS else 0

if __name__ == '__main__':
    sys.exit(main())

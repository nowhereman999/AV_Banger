#!/usr/bin/env python3
"""make_sfxlib.py - generate the 16 built-in AV_Banger named sound effects as CC0 WAV files.

These are synthesized tones (no third-party recordings, no ROM). Each file is mono
16-bit PCM at 22050 Hz. Re-run:

  python3 tools/make_sfxlib.py [OUTDIR]

Default OUTDIR is <repo>/sfxlib/. Does not play any sound.
"""
import math, os, sys, wave, struct

RATE = 22050
NAMES = ('BEEP', 'BOOP', 'BLIP', 'ZAP', 'LASER', 'JUMP', 'COIN', 'BONUS',
         'POWER', 'HIT', 'THUD', 'BOOM', 'CRASH', 'RING', 'ALARM', 'SWEEP')

def clamp(x):
    return max(-32767, min(32767, int(x)))

def fade(i, n, atk=0.005, rel=0.02):
    a = int(atk * RATE); r = int(rel * RATE)
    if i < a: return i / max(1, a)
    if i > n - r: return max(0.0, (n - i) / max(1, r))
    return 1.0

def tone(freq, sec, kind='sine', vol=0.5, slide=None, atk=0.005, rel=0.02):
    n = max(1, int(sec * RATE)); out = []
    for i in range(n):
        t = i / RATE
        f = freq if slide is None else freq + (slide - freq) * (i / max(1, n - 1))
        ph = 2 * math.pi * (freq * t if slide is None else 0)
        if slide is not None:
            # integrate instantaneous frequency
            # use running phase
            pass
        out.append(0)  # placeholder, filled below
    # proper sliding phase
    phase = 0.0
    for i in range(n):
        f = freq if slide is None else freq + (slide - freq) * (i / max(1, n - 1))
        if kind == 'sine':
            v = math.sin(phase)
        elif kind == 'square':
            v = 1.0 if math.sin(phase) >= 0 else -1.0
        elif kind == 'saw':
            v = (phase / math.pi) % 2.0 - 1.0
        elif kind == 'tri':
            x = (phase / math.pi) % 2.0
            v = 2 * x - 1 if x < 1 else 3 - 2 * x
        else:
            v = math.sin(phase)
        phase += 2 * math.pi * f / RATE
        out[i] = clamp(vol * 32767 * fade(i, n, atk, rel) * v)
    return out

def noise(sec, vol=0.5, atk=0.002, rel=0.15, low=False):
    n = max(1, int(sec * RATE)); out = []; x = 1
    prev = 0.0
    for i in range(n):
        x = (1103515245 * x + 12345) & 0x7FFFFFFF
        v = (x / 0x40000000) - 1.0
        if low:
            prev = 0.85 * prev + 0.15 * v; v = prev
        out.append(clamp(vol * 32767 * fade(i, n, atk, rel) * v))
    return out

def add(*parts):
    out = []
    for p in parts: out.extend(p)
    return out

def mix(a, b):
    n = max(len(a), len(b)); out = []
    for i in range(n):
        va = a[i] if i < len(a) else 0
        vb = b[i] if i < len(b) else 0
        out.append(clamp(va + vb))
    return out

def make(name):
    if name == 'BEEP':   return tone(880, 0.12, 'sine', 0.55)
    if name == 'BOOP':   return tone(440, 0.15, 'sine', 0.55)
    if name == 'BLIP':   return tone(1320, 0.06, 'sine', 0.5, atk=0.001, rel=0.015)
    if name == 'ZAP':    return tone(2000, 0.20, 'square', 0.28, slide=200)
    if name == 'LASER':  return tone(1800, 0.25, 'saw', 0.28, slide=180)
    if name == 'JUMP':   return tone(300, 0.18, 'sine', 0.55, slide=900)
    if name == 'COIN':   return add(tone(988, 0.07, 'sine', 0.5, rel=0.02), tone(1319, 0.16, 'sine', 0.5, rel=0.06))
    if name == 'BONUS':  return add(tone(523, 0.07, 'sine', 0.45), tone(659, 0.07, 'sine', 0.45), tone(784, 0.14, 'sine', 0.5, rel=0.06))
    if name == 'POWER':  return add(tone(392, 0.08, 'tri', 0.4), tone(523, 0.08, 'tri', 0.4), tone(659, 0.08, 'tri', 0.4), tone(784, 0.16, 'tri', 0.45, rel=0.07))
    if name == 'HIT':    return noise(0.08, 0.55, atk=0.001, rel=0.06)
    if name == 'THUD':   return mix(tone(80, 0.15, 'sine', 0.6, rel=0.1), noise(0.12, 0.25, low=True, rel=0.1))
    if name == 'BOOM':   return mix(tone(60, 0.40, 'sine', 0.5, slide=40, rel=0.25), noise(0.40, 0.45, low=True, rel=0.3))
    if name == 'CRASH':  return noise(0.50, 0.5, atk=0.001, rel=0.35)
    if name == 'RING':
        a = tone(880, 0.35, 'sine', 0.35, rel=0.25)
        b = tone(1760, 0.35, 'sine', 0.2, rel=0.25)
        # gentle tremolo
        for i in range(len(a)):
            m = 0.6 + 0.4 * math.sin(2 * math.pi * 6 * i / RATE)
            a[i] = clamp((a[i] + b[i]) * m)
        return a
    if name == 'ALARM':
        beep = tone(880, 0.10, 'square', 0.25, rel=0.02)
        gap = [0] * int(0.06 * RATE)
        return add(beep, gap, tone(880, 0.10, 'square', 0.25, rel=0.02), gap, tone(880, 0.10, 'square', 0.25, rel=0.02))
    if name == 'SWEEP':
        up = tone(400, 0.20, 'sine', 0.45, slide=1200, rel=0.01, atk=0.01)
        dn = tone(1200, 0.20, 'sine', 0.45, slide=400, rel=0.08, atk=0.01)
        return add(up, dn)
    raise ValueError(name)

def write_wav(path, samples):
    with wave.open(path, 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(RATE)
        w.writeframes(b''.join(struct.pack('<h', s) for s in samples))

def main():
    here = os.path.dirname(os.path.abspath(__file__))
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(here), 'sfxlib')
    os.makedirs(out, exist_ok=True)
    readme = os.path.join(out, 'README')
    open(readme, 'w').write(
        'AV_Banger built-in named sound effects. Generated by tools/make_sfxlib.py.\n'
        'Licensed CC0-1.0 (public domain). Synthesized tones; no recordings and no ROM data.\n'
        'Names: ' + ', '.join(NAMES) + '.\n'
    )
    for n in NAMES:
        path = os.path.join(out, n + '.wav')
        write_wav(path, make(n))
        print(f'{path}: {os.path.getsize(path)} bytes')
    print('CC0 16 effects written to', out)

if __name__ == '__main__':
    main()

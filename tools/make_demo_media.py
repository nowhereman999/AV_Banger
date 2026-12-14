#!/usr/bin/env python3
"""make_demo_media.py OUTDIR - writes the original music used by the video demo programs (branch feature/video-demos).

Everything here is composed for AV_Banger by the generator below (Rev, Dec 2026) and is released under CC0-1.0
(public domain). No third-party melody, sample, MIDI file or recording is used or copied. Chords are plain I-V-vi-IV style
changes (not copyrightable); every melody is original note data in this file.

  OUTDIR/songs/201-avb-sunrise.mid     song 201  (SONG 201 / LOOP 201)    about 69 s, loops cleanly
  OUTDIR/songs/202-avb-march.mid       song 202                           about 32 s, loops cleanly
  OUTDIR/songs/203-avb-fanfare.mid     song 203                           about 3 s, one shot
  OUTDIR/music/201-avb-sunrise.wav     MUSIC 201  (44.1 kHz mono, a plain additive-synth rendering of the same tune)
  OUTDIR/chip/201-avb-sunrise.vgm      CHIP 201   (SN76489 / Sega PSG rendering of the same tune)
"""
import math, os, random, struct, sys, wave

OUT = sys.argv[1] if len(sys.argv) > 1 else 'demo_media'
for d in ('songs', 'music', 'chip'): os.makedirs(os.path.join(OUT, d), exist_ok=True)

# ---------------------------------------------------------------- the compositions (beats, quarter note = 1)
# a note = (start, length, midi pitch, velocity); a track = (channel 0-15, GM program or None for drums, [notes])
CH = {'C': ([60, 64, 67], 36 + 12), 'G': ([59, 62, 67], 43 + 12), 'Am': ([57, 60, 64], 45 + 12), 'F': ([57, 60, 65], 41 + 12)}

def sunrise():
    chords = ['C', 'G', 'Am', 'F', 'C', 'G', 'F', 'G'] + ['Am', 'F', 'C', 'G', 'Am', 'F', 'G', 'G'] + ['C', 'G', 'Am', 'F', 'C', 'G', 'F', 'C']
    A = [[(0, 1, 76), (1, 1, 79), (2, 2, 81)], [(0, 1, 79), (1, 1, 76), (2, 1, 74), (3, 1, 71)],
         [(0, 1.5, 72), (1.5, .5, 74), (2, 1, 76), (3, 1, 72)], [(0, 1, 69), (1, 1, 72), (2, 2, 77)],
         [(0, 1, 76), (1, .5, 77), (1.5, .5, 76), (2, 1, 74), (3, 1, 72)], [(0, 1, 74), (1, 1, 79), (2, 2, 83)],
         [(0, 1, 81), (1, 1, 79), (2, 1, 77), (3, 1, 76)], [(0, 2, 74), (2, 2, 71)]]
    B = [[(0, .5, 81), (.5, .5, 79), (1, 1, 76), (2, 1, 81), (3, 1, 84)], [(0, 1, 84), (1, 1, 81), (2, 2, 77)],
         [(0, .5, 79), (.5, .5, 76), (1, 1, 79), (2, 1, 84), (3, 1, 79)], [(0, 1, 83), (1, 1, 79), (2, 2, 74)],
         [(0, 1, 81), (1, .5, 83), (1.5, .5, 84), (2, 2, 88)], [(0, 1, 86), (1, 1, 84), (2, 1, 81), (3, 1, 77)],
         [(0, 1, 79), (1, 1, 81), (2, 1, 83), (3, 1, 86)], [(0, 2, 83), (2, 2, 79)]]
    A2 = A[:7] + [[(0, 4, 76)]]
    bars = A + B + A2
    mel, pad, arp, bass, drums = [], [], [], [], []
    for i, (c, m) in enumerate(zip(chords, bars)):
        t0 = i * 4; tri, root = CH[c]
        for s, l, p in m: mel.append((t0 + s, l * 0.95, p, 92))
        for p in tri: pad.append((t0, 4, p, 52))
        for k in range(8):
            arp.append((t0 + k * .5, .45, [tri[0], tri[1], tri[2], tri[1]][k % 4] + 12, 58))
        bass.append((t0, 1.9, root - 12, 80)); bass.append((t0 + 2, 1.9, root - 12 + (7 if c in ('C', 'F') else 0), 74))
        drums.append((t0, .25, 36, 80)); drums.append((t0 + 2, .25, 36, 74))
        for k in range(8): drums.append((t0 + k * .5, .2, 42, 36 if k % 2 == 0 else 28))
        if i >= 8: drums.append((t0 + 1, .25, 38, 64)); drums.append((t0 + 3, .25, 38, 64))
    return 84, 96, [(0, 73, mel), (1, 48, pad), (2, 0, arp), (3, 33, bass), (9, None, drums)]

def march():
    D = [(0, .75, 74), (.75, .25, 77), (1, 1, 81), (2, .75, 77), (2.75, .25, 74), (3, 1, 69)]
    C = [(0, .75, 72), (.75, .25, 76), (1, 1, 79), (2, .75, 76), (2.75, .25, 72), (3, 1, 67)]
    G = [(0, 1, 70), (1, 1, 74), (2, 1, 77), (3, 1, 74)]
    D2 = [(0, 2, 74), (2, 1, 72), (3, 1, 69)]
    bars8 = [('Dm', D), ('C', C), ('Dm', D), ('C', C), ('Gm', G), ('Dm', D2), ('C', C), ('Dm', [(0, 4, 74)])]
    roots = {'Dm': 38, 'C': 36, 'Gm': 43}; stab = {'Dm': [62, 65, 69], 'C': [60, 64, 67], 'Gm': [58, 62, 67]}
    mel, mel2, tuba, st, drums = [], [], [], [], []
    for i, (c, m) in enumerate(bars8 * 2):
        t0 = i * 4
        for s, l, p in m:
            mel.append((t0 + s, l * 0.9, p, 100))
            if i >= 8: mel2.append((t0 + s, l * 0.9, p - 12, 80))
        tuba.append((t0, .9, roots[c], 90)); tuba.append((t0 + 2, .9, roots[c] + (7 if c != 'Gm' else 7), 84))
        for p in stab[c]: st.append((t0 + 1, .45, p, 70)); st.append((t0 + 3, .45, p, 70))
        for b in (0, 2): drums.append((t0 + b, .25, 36, 90))
        for b in (1, 3): drums.append((t0 + b, .25, 38, 84))
        drums.append((t0 + 1.5, .2, 37, 50)); drums.append((t0 + 3.5, .2, 37, 50))
    return 120, 64, [(0, 56, mel), (4, 61, mel2), (1, 58, tuba), (2, 57, st), (9, None, drums)]

def fanfare():
    mel = [(0, .45, 72, 100), (.5, .45, 76, 100), (1, .45, 79, 100), (1.5, .45, 84, 105), (2, 3.5, 84, 110), (2, 3.5, 79, 90), (2, 3.5, 76, 90),
           (2, 3.5, 72, 90)]
    low = [(0, .9, 48, 90), (2, 3.5, 36, 100), (2, 3.5, 43, 90)]
    drums = [(0, .25, 36, 100), (1, .25, 38, 80), (1.5, .25, 38, 90), (2, .25, 49, 100), (2, .25, 36, 100)]
    return 140, 6, [(0, 56, mel), (1, 58, low), (9, None, drums)]

# ---------------------------------------------------------------- Standard MIDI File writer
def vlq(n):
    b = [n & 0x7F]; n >>= 7
    while n: b.append(0x80 | (n & 0x7F)); n >>= 7
    return bytes(reversed(b))

def write_midi(path, title, tempo, beats, tracks, ppq=480):
    def trk(ev):
        ev.sort(key=lambda e: (e[0], e[1])); out = bytearray(); last = 0
        for t, _, data in ev: out += vlq(t - last) + data; last = t
        out += vlq(0) + b'\xFF\x2F\x00'; return b'MTrk' + struct.pack('>I', len(out)) + bytes(out)
    conductor = [(0, 0, b'\xFF\x03' + bytes([len(title)]) + title.encode()),
                 (0, 0, b'\xFF\x02' + bytes([31]) + b'CC0 original, AV_Banger demo   '[:31]),
                 (0, 0, b'\xFF\x51\x03' + struct.pack('>I', int(60000000 / tempo))[1:]),
                 (0, 0, b'\xFF\x58\x04\x04\x02\x18\x08')]
    chunks = [trk(conductor)]
    for ch, prog, notes in tracks:
        ev = [(0, 0, b'\xFF\x03' + bytes([len(nm := ('Drums' if prog is None else 'Part %d' % ch))]) + nm.encode())]
        if prog is not None: ev.append((0, 1, bytes([0xC0 | ch, prog])))
        ev.append((0, 2, bytes([0xB0 | ch, 7, 100])))
        for s, l, p, v in notes:
            on = int(round(s * ppq)); off = max(on + 1, int(round((s + l) * ppq)))
            ev.append((on, 5, bytes([0x90 | ch, p, v]))); ev.append((off, 3, bytes([0x80 | ch, p, 0])))
        end = int(beats * ppq); ev.append((end, 9, bytes([0xB0 | ch, 123, 0])))
        chunks.append(trk(ev))
    open(path, 'wb').write(b'MThd' + struct.pack('>IHHH', 6, 1, len(chunks), ppq) + b''.join(chunks))

songs = {'201-avb-sunrise.mid': ('AVB Sunrise', sunrise()), '202-avb-march.mid': ('AVB March', march()), '203-avb-fanfare.mid': ('AVB Fanfare', fanfare())}
for name, (title, (tempo, beats, tracks)) in songs.items():
    write_midi(os.path.join(OUT, 'songs', name), title, tempo, beats, tracks)

# ---------------------------------------------------------------- WAV: additive synth of the Sunrise tune
def render_wav(path, rate=44100):
    tempo, beats, tracks = sunrise(); spb = 60.0 / tempo; n = int((beats * spb + 2.5) * rate)
    buf = [0.0] * n; rnd = random.Random(201)
    for ch, prog, notes in tracks:
        for s, l, p, v in notes:
            i0 = int(s * spb * rate); ln = int((l * spb + 0.25) * rate)
            if prog is None:
                if p in (42, 38):
                    for k in range(min(ln, int(0.09 * rate))): buf[i0 + k] += (rnd.random() * 2 - 1) * v / 127 * 0.22 * math.exp(-k / (0.02 * rate))
                else:
                    for k in range(min(ln, int(0.18 * rate))):
                        buf[i0 + k] += math.sin(2 * math.pi * (55 + 90 * math.exp(-k / (0.03 * rate))) * k / rate) * v / 127 * 0.45 * math.exp(-k / (0.06 * rate))
                continue
            f = 440.0 * 2 ** ((p - 69) / 12.0); amp = {0: .16, 1: .09, 2: .1, 3: .3}[ch] * v / 127
            a = int(0.015 * rate); r = int(0.2 * rate)
            for k in range(ln):
                if i0 + k >= n: break
                env = min(1.0, k / a) * (1.0 if k < ln - r else max(0.0, (ln - k) / r))
                if ch == 2: env *= math.exp(-k / (0.35 * rate))
                ph = 2 * math.pi * f * k / rate
                x = math.sin(ph) + (0.3 * math.sin(2 * ph) + 0.1 * math.sin(3 * ph) if ch in (0, 2) else 0)
                buf[i0 + k] += amp * env * x
    pk = max(abs(x) for x in buf) or 1.0; g = 0.85 / pk
    with wave.open(path, 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate)
        w.writeframes(b''.join(struct.pack('<h', int(max(-1, min(1, x * g)) * 32767)) for x in buf))

if '--no-wav' not in sys.argv: render_wav(os.path.join(OUT, 'music', '201-avb-sunrise.wav'))

# ---------------------------------------------------------------- VGM (SN76489): melody, arpeggio, bass and a noise hat
def write_vgm(path):
    tempo, beats, tracks = sunrise(); clock = 3579545; rate = 44100; step = 0.0625  # 1/16 beat
    lanes = {0: tracks[0][2], 1: tracks[2][2], 2: tracks[3][2]}   # tone 0 melody, tone 1 arpeggio, tone 2 bass
    hats = [n for n in tracks[4][2] if n[2] == 42]
    body = bytearray(); cur = {0: None, 1: None, 2: None, 3: None}
    def sn(b): body.extend((0x50, b))
    def tone(c, p, vol):
        div = max(1, min(1023, int(round(clock / (32 * 440.0 * 2 ** ((p - 69) / 12.0))))))
        sn(0x80 | (c << 5) | (div & 15)); sn((div >> 4) & 63); sn(0x90 | (c << 5) | vol)
    steps = int(beats / step); spb_samples = rate * 60.0 / tempo; done = 0.0; total = 0
    for k in range(steps):
        t = k * step
        for c, notes in lanes.items():
            act = next(((s, p) for s, l, p, v in notes if s <= t < s + l and (c != 2 or True)), None)
            if c == 2 and act: act = (act[0], max(act[1], 48) if act[1] < 48 else act[1])   # the SN76489 can't go below A2
            key = act and act[1]
            if key != cur[c]:
                if key is None: sn(0x90 | (c << 5) | 15)
                else: tone(c, key, {0: 2, 1: 6, 2: 4}[c])
                cur[c] = key
        hit = any(s <= t < s + 0.2 for s, l, p, v in hats)
        if hit != cur[3]:
            if hit: sn(0xE4); sn(0xF0 | 6)
            else: sn(0xF0 | 15)
            cur[3] = hit
        want = int(round((k + 1) * step * spb_samples)) - total
        while want > 0:
            w = min(want, 65535); body.extend(b'\x61' + struct.pack('<H', w)); want -= w; total += w
    for c in range(4): sn(0x90 | (c << 5) | 15)
    body.append(0x66)
    hdr = bytearray(0x100); hdr[0:4] = b'Vgm '; struct.pack_into('<I', hdr, 0x08, 0x171)
    struct.pack_into('<I', hdr, 0x0C, clock); struct.pack_into('<H', hdr, 0x28, 0x0003); hdr[0x2A] = 15
    struct.pack_into('<I', hdr, 0x18, total); struct.pack_into('<I', hdr, 0x1C, 0x100 - 0x1C); struct.pack_into('<I', hdr, 0x20, total)
    struct.pack_into('<I', hdr, 0x34, 0x100 - 0x34)
    data = bytearray(hdr) + body; struct.pack_into('<I', data, 4, len(data) - 4)
    open(path, 'wb').write(data)

write_vgm(os.path.join(OUT, 'chip', '201-avb-sunrise.vgm'))
print('wrote', OUT)

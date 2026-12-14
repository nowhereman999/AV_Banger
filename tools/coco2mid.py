#!/usr/bin/env python3
"""coco2mid.py - convert Tandy Color Computer MIDI sequencer files to Standard MIDI Files,
offline, so they can be played as AV_Banger songs (~/cocomixer/songs) or edited elsewhere.
Original code, GPL-2.0-or-later (part of AV_Banger). No player code or data from the
original programs is used.

  python3 tools/coco2mid.py IN [OUT.mid] [--bpm N] [--a440] [--quiet]   convert one file
  python3 tools/coco2mid.py --selftest                         generated (CC0) files, no audio

Formats (detected from the content, the extension is only a hint):
  Lyra (.LYR, Rulaford Research)      8 voices: notes, rests, dots, triplets, ties, explicit
                                       accidentals, instrument (I), tempo (R), volume (V),
                                       octave (O) / loco (L), raw MIDI bytes (M), MIDI channel,
                                       note fraction (gate) and master tempo from the header.
  UltiMusE 3 (.UME, OS-9)             parts/staves/objects: notes, rests, dots, triplets, ties,
                                       clefs, key signature and accidentals (measure-scoped),
                                       time signature, tempo objects, articulation gates,
                                       per-part MIDI channel, instrument assignment (patch
                                       numbers are the user's synth's, not General MIDI) and
                                       dynamics through the score's velocity table.
  CoCo MIDI Pro ("ALL" song file)     16 recorded tracks of raw MIDI events (48 ticks/quarter,
                                       192-tick measures), per-track channel/transpose/mute.
  Bells & Whistles II (.BW2/.BWII,    4 voices -> 4 tracks (channels 1-4): note lengths in tempo
   or an editor save named .BIN)      ticks (quarter = 32 ticks, as in the article), tempo blocks
                                       (samples per tick at the real 6067 Hz Fast Play rate),
                                       volume blocks and the equalizer as velocity, links (odd
                                       codes) as held notes, rests, start/end repeat, music jumps.
                                       Pitches come from the file's own table (complete saves) or
                                       the program's cold-start table (music-only saves).
Known gaps (reported on stderr, never guessed silently):
  * Lyra: absolute tempo is not documented. quarter = 0.5 s x (master/32) x (R/40), i.e.
    120 bpm at the normal settings (--bpm rescales). Event markers (E0-E3), MIDI clock
    and the header transpose are ignored.
  * UltiMusE: the object layout follows the DaBarnStudio format notes; control objects are
    partly inferred from the corpus: 10 time signature, 11 key signature, 25 tempo (read as
    quarter-note bpm scaled by secmin/60; without one, --bpm), 23 part -> instrument slot,
    24 / 26 dynamics (velocity table index, per part / all parts). All other control
    objects (bar lines, slurs, hairpins, text, ...) are skipped and counted. Percussion slots use the score's percussion map
    when present, else General MIDI drums from slot order.
  * CoCo MIDI Pro: the tempo is not stored in the file (--bpm, default 120).
  * Bells & Whistles II: waveforms and envelopes are not converted (no program changes);
    sync, label, NOP and breakpoint blocks are ignored; a backward music jump (the original
    loops there forever) ends the conversion after one pass. Each note is the nearest MIDI key
    to the frequency the real driver plays (295 cycles per sample at 1.789773 MHz, which is
    about 42 cents flat of the program's A = 440 design), plus one pitch bend per track for the
    tune's common offset (--a440 snaps to the nearest key instead). Slow Play would be one octave lower.
"""
import argparse, os, struct, sys

PPQ = 480
MAJ = (0, 2, 4, 5, 7, 9, 11)
warnings = []
def warn(msg):
    if msg not in warnings: warnings.append(msg)

# ------------------------------------------------------------------ MIDI file writer
def vlq(n):
    out = [n & 0x7F]; n >>= 7
    while n: out.append(0x80 | (n & 0x7F)); n >>= 7
    return bytes(reversed(out))

def write_smf(path, tracks, tempos, title='', timesig=(4, 4)):
    """tracks: list of (name, [(tick, bytes)]); tempos: [(tick, us_per_quarter)]"""
    def chunk(evs):
        evs = sorted(evs, key=lambda e: (e[0], 0 if e[1][0] & 0xF0 == 0x80 else 1)); t = 0; b = bytearray()
        for tick, data in evs: b += vlq(max(0, tick - t)) + data; t = max(t, tick)
        b += b'\x00\xff\x2f\x00'
        return b'MTrk' + struct.pack('>I', len(b)) + bytes(b)
    t0 = [(0, b'\xff\x03' + vlq(len(title.encode('latin1', 'replace'))) + title.encode('latin1', 'replace'))]
    dd = {1: 0, 2: 1, 4: 2, 8: 3, 16: 4, 32: 5}.get(timesig[1], 2)
    t0.append((0, bytes([0xFF, 0x58, 4, timesig[0] & 0xFF, dd, 24, 8])))
    for tick, us in tempos: t0.append((tick, b'\xff\x51\x03' + us.to_bytes(3, 'big')))
    body = chunk(t0)
    for name, evs in tracks:
        nm = name.encode('latin1', 'replace')
        body += chunk([(0, b'\xff\x03' + vlq(len(nm)) + nm)] + evs)
    with open(path, 'wb') as f:
        f.write(b'MThd' + struct.pack('>IHHH', 6, 1, 1 + len(tracks), PPQ) + body)

def note_events(ch, notes):
    """notes: [(start_tick, end_tick, key, vel)] -> events; overlapping same keys are split"""
    evs = []
    for s, e, k, v in notes:
        if not 0 <= k <= 127 or e <= s: continue
        evs.append((s, bytes([0x90 | ch, k, max(1, min(127, v))])))
        evs.append((e, bytes([0x80 | ch, k, 64])))
    return evs

# ------------------------------------------------------------------ Lyra
def is_lyra(d): return len(d) > 0x160 and d[1:2] == b'Z' and 0x150 <= (d[0x10] << 8 | d[0x11]) < len(d)

def lyra(d, bpm):
    w = lambda o: d[o] << 8 | d[o + 1]
    master = w(6) or 32
    off1 = w(0x22)
    if not (0x150 < off1 <= len(d)): off1 = len(d); warn('Lyra: no footer offset, voices run to the end of the file')
    ptr = [w(0x10 + 2 * i) for i in range(8)]
    chans = [d[0x121 + i] & 15 for i in range(8)]
    midivol = [min(127, d[0x129 + i]) for i in range(8)]
    frac = []
    txt = d[0x131:0x151].decode('latin1')
    for i in range(len(txt) - 2):
        if txt[i].isdigit() and txt[i + 1] == '/' and txt[i + 2] == '8': frac.append(int(txt[i]))
    frac = (frac + [8] * 8)[:8]
    patches = {}
    for part in d[0x24:0x104].decode('latin1').replace('\r', ' ').split(' '):
        if len(part) >= 5 and part[1] == ':' and part[2:5].isdigit():
            try: patches[int(part[0], 16)] = int(part[2:5])
            except ValueError: pass
    title = ''
    an = d.find(b'ANNO', off1)                        # footer chunk: 'ANNO' 00 len, then 4 CR-ended lines
    if an >= 0 and an + 6 < len(d):
        lines = d[an + 6:an + 6 + d[an + 5]].split(b'\r')
        title = ' - '.join(l.decode('latin1').strip() for l in lines[:2] if l.strip(b' \x00'))
    q = PPQ                                           # ticks per quarter; whole = 4 q
    tempo_ev = {}                                     # tick -> R (global, "affects all eight voices")
    tracks = []
    rawskip = 0
    for v in range(8):
        a = ptr[v]; b = ptr[v + 1] if v < 7 else off1
        if not (0 < a < b <= len(d)): continue
        t = 0; notes = []; octv = 0; vel = 100; prog = None; ev = []; raw = []
        last = None
        for i in range(a, b - 1, 2):
            x, y = d[i], d[i + 1]
            if x == 0 and y == 0: break
            if x >= 0x80:
                k = x & 0xF0
                if k == 0x90:
                    p = patches.get(x & 15)
                    if p is not None and 0 <= p - 1 <= 127: ev.append((t, bytes([0xC0 | chans[v], p - 1 if p > 0 else 0])))
                    elif p is not None and p == 0: ev.append((t, bytes([0xC0 | chans[v], 0])))
                elif k == 0xA0: tempo_ev[t] = y or 40
                elif k == 0xB0:
                    raw.append(y)
                    if raw[0] < 0x80 or raw[0] >= 0xF0: rawskip += 1; raw = []
                    else:
                        need = 2 if raw[0] & 0xF0 in (0xC0, 0xD0) else 3
                        if len(raw) == need: ev.append((t, bytes(raw))); raw = []
                elif k == 0xC0: octv = 12 if y < 0x16 else -12
                elif k == 0xD0: octv = 0
                elif k == 0xE0: vel = midivol[x & 7] or 1
                continue
            L = x & 7
            dur = (8 * q if L == 0 else 4 * q >> (L - 1))
            if x & 0x40: dur = dur * 3 // 2
            if x & 0x10: dur = dur * 2 // 3
            if x & 0x08: t += dur; last = None; continue                      # rest
            idx = y & 0x3F; D = 50 - idx
            key = 12 * (D // 7) + MAJ[D % 7] + 12 + octv + (1 if y & 0x40 else 0) - (1 if y & 0x80 else 0)
            gate = max(1, dur * frac[v] // 8)
            if x & 0x20 and last is not None:                                  # tie to the previous note
                pn = notes[last]
                if pn[2] == key: notes[last] = (pn[0], t + gate, key, pn[3]); t += dur; continue
                notes[last] = (pn[0], t + dur, pn[2], pn[3])
            notes.append((t, t + gate, key, vel)); last = len(notes) - 1
            t += dur
        if notes or ev: tracks.append((f'Lyra voice {v + 1}', ev + note_events(chans[v], notes), t))
    if rawskip: warn(f'Lyra: {rawskip} raw MIDI (M) bytes that were not a complete channel message were skipped')
    us0 = 500000 * master / 32 * 120.0 / bpm
    tempos = [(0, int(us0))] + [(tk, int(us0 * r / 40)) for tk, r in sorted(tempo_ev.items())]
    if tempos[1:] and tempos[1][0] == 0: tempos = tempos[1:]
    num = d[4] - 48 if 49 <= d[4] <= 57 else 4; den = d[5] - 48 if d[5] - 48 in (2, 4, 8) else 4
    return [(n, e) for n, e, _ in tracks], tempos, title, (num, den)

# ------------------------------------------------------------------ UltiMusE 3
CLEF_BOTTOM = {0: 30, 1: 18, 2: 23, 3: 11, 5: 24, 6: 22}   # diatonic index (C0 = 0) of the bottom line
def ume_header(d):
    if len(d) < 10: return None
    nparts = d[1]; nst, num, den, nev = struct.unpack('>4H', d[2:10])
    if not (1 <= nparts <= 16 and 1 <= nst <= 7 and 1 <= num <= 31 and den in (2, 4, 8, 16) and nev): return None
    p = 10 + 4 * (nparts + 1) + 10 * nst
    if p + 8 * nev + 2 > len(d): return None
    return nparts, nst, num, den, nev

def is_ume(d): return ume_header(d) is not None

def ume(d, bpm):
    nparts, nst, num, den, nev = ume_header(d); lvl = d[0]
    p = 10
    parts = [struct.unpack('>HH', d[p + 4 * i:p + 4 * i + 4]) for i in range(nparts + 1)]; p += 4 * (nparts + 1)
    staves = [struct.unpack('>5h', d[p + 10 * i:p + 10 * i + 10]) for i in range(nst)]; p += 10 * nst
    objs = [d[p + 8 * i:p + 8 * i + 8] for i in range(nev)]; p += 8 * nev
    secmin = struct.unpack('>H', d[p:p + 2])[0] or 60; p += 2
    # layout as found in the files (the published table gives element counts, not sizes):
    # instvals 16 x 2 bytes, instnames 16 x 10, chans 17 (index = part, 0 unused), levels 8
    instvals = [d[p + 2 * i] << 8 | d[p + 2 * i + 1] for i in range(16)] if p + 32 <= len(d) else [128] * 16; p += 32 + 160
    chans = list(d[p:p + 17]) if lvl >= 2 and p + 17 <= len(d) else list(range(-1, 16)); p += 17
    levels = list(d[p:p + 8]) if lvl >= 3 and p + 8 <= len(d) else [16, 32, 48, 64, 80, 96, 112, 127]; p += 8
    title = ''; percs = None; transp = 0
    if lvl >= 4 and p + 2 <= len(d):
        nl, ll = d[p], d[p + 1]; p += 2
        if 1 <= nl <= 9 and 2 <= ll <= 80 and p + nl * ll <= len(d):
            tl = [d[p + i * ll:p + (i + 1) * ll].split(b'\0')[0].decode('latin1').strip(' "') for i in range(nl)]
            title = ' - '.join([x for x in tl if x][:2])[:80]; p += nl * ll
            if lvl >= 6 and p + 8 + 17 + 24 + 1 <= len(d):
                p += 8; percs = list(d[p:p + 17]); p += 17 + 24 + 1
                if lvl >= 7 and p + 2 <= len(d):
                    transp = struct.unpack('>h', d[p:p + 2])[0]
                    if abs(transp) > 24: warn(f'UltiMusE: transposer value {transp} ignored'); transp = 0
    vel = {pt: 100 for pt in range(17)}
    progs = []                                        # (tick, part, program)
    T = 4 * PPQ // 192                                # UltiMusE: 192 ticks per whole note
    DUR = {0: 384, 1: 192, 2: 96, 3: 48, 4: 24, 5: 12, 6: 6, 7: 3}
    key = 0; tsig = (num, den); tempos = []; base = 0; last = 0
    bars = {}                                         # (part, staff slot) accidentals in this bar
    notes = {}; ties = {}; skipped = 0; measure_len = 192 * num // den
    for o in objs:
        st = o[1] << 8 | o[2]
        if st + base < last - 32768: base += 65536    # start times wrap at 65535
        st += base; last = st
        part = o[0]
        if part == 0:
            typ = o[5]
            if typ == 11: key = o[6] - 256 if o[6] > 127 else o[6]
            elif typ == 10 and o[6] and o[7] in (2, 4, 8, 16): tsig = (o[6], o[7]); measure_len = 192 * o[6] // o[7]
            elif typ == 25 and o[3]: tempos.append((st * T, int(60e6 / (o[3] * 60.0 / secmin))))
            elif typ == 23 and 1 <= o[6] <= 16 and o[7] < 16:                      # part <- instrument slot
                progs.append((st * T, o[6], instvals[o[7]] & 0x7F))
            elif typ == 24 and 1 <= o[6] <= 16 and o[7] < len(levels): vel[o[6]] = levels[o[7]] or 1   # part dynamic
            elif typ == 26 and o[7] < len(levels):
                for k in vel: vel[k] = levels[o[7]] or 1                                          # all parts
            else: skipped += 1
            continue
        if part > nparts: continue
        dur = DUR.get(o[3], 48)
        dur = {1: dur * 3 // 2, 2: dur * 7 // 4, 3: dur * 2 // 3}.get(o[4], dur)
        slot = o[5]
        if slot == 32: continue                       # rest
        slot = slot - 256 if slot > 127 else slot
        stf = parts[part][0] if parts[part][0] < nst else 0
        clef = staves[stf][1]; xsemi = staves[stf][4]
        ch = chans[part] & 15 if part < len(chans) and chans[part] >= 0 else (part - 1) & 15
        if clef == 4 or parts[part][1] & 16:          # percussion
            k = percs[slot + 4] if percs and 0 <= slot + 4 < 17 and percs[slot + 4] else 35 + max(0, slot + 4)
            ch = 9; pitch = k
        else:
            D = CLEF_BOTTOM.get(clef, 30) + slot; letter = D % 7
            pm = o[6]
            bar = st // measure_len if measure_len else 0
            acc = bars.setdefault((part, bar), {})
            alter = {2: 1, 3: 2, 4: 0, 5: 0, 6: -2, 7: -1}.get(pm)
            if alter is not None: acc[D] = alter
            elif D in acc: alter = acc[D]
            else:
                alter = 0
                order = (3, 0, 4, 1, 5, 2, 6) if key > 0 else (6, 2, 5, 1, 4, 0, 3)
                if letter in order[:abs(key)]: alter = 1 if key > 0 else -1
            pitch = 12 * (D // 7) + MAJ[letter] + alter + 12 - xsemi + transp
        art = o[7]
        gate = dur * {0: 8, 1: 8, 2: 7, 3: 6, 4: 4, 5: 3}.get(art, 7) // 8
        lst = notes.setdefault((part, ch), [])
        tk = ties.pop((part, pitch), None)
        if tk is not None and lst[tk][1] >= st * T - 1:
            s0, _, k0, v0 = lst[tk]; lst[tk] = (s0, (st + gate) * T, k0, v0)
            if art == 0: ties[(part, pitch)] = tk
            continue
        lst.append((st * T, (st + gate) * T, pitch, vel[part]))
        if art == 0: ties[(part, pitch)] = len(lst) - 1
    if skipped: warn(f'UltiMusE: {skipped} control objects other than key/time signature and tempo were skipped')
    if not tempos: tempos = [(0, int(60e6 / bpm))]; warn(f'UltiMusE: no tempo object, using {bpm} bpm')
    elif tempos[0][0] != 0: tempos.insert(0, (0, int(60e6 / bpm)))
    tracks = []
    for (part, ch), lst in sorted(notes.items()):
        ev = []
        if ch != 9: ev += [(tk, bytes([0xC0 | ch, pg])) for tk, pt, pg in progs if pt == part]
        tracks.append((f'UltiMusE part {part}', ev + note_events(ch, lst)))
    return tracks, tempos, title, tsig

# ------------------------------------------------------------------ CoCo MIDI Pro
def is_cmp(d): return len(d) >= 134 and d[:2] == b'AL' and d[2] in (0xCC, 0x4C) and d[3:5] == b'25'   # "ALL" (L|$80), "25"

def cocomidipro(d, bpm):
    w = lambda o: d[o] << 8 | d[o + 1]
    load = w(14) - 134 if w(14) >= 134 else 0         # the track table holds absolute addresses
    tracks = []
    for t in range(16):
        s, e = w(14 + 4 * t) - load, w(16 + 4 * t) - load
        if not (134 <= s < e <= len(d)): continue
        status = d[86 + t]; chan = d[102 + t] & 15; tr = d[118 + t]; tr = tr - 256 if tr > 127 else tr
        if status == 0: continue                      # muted track
        name = d[s:s + 12].decode('latin1').strip() or f'track {t + 1}'
        ev = []; meas = 0; run = None; i = s + 12
        while i + 3 <= e:
            a, b_, c = d[i], d[i + 1], d[i + 2]; i += 3
            if a == 0xFF or a == 0xFE: meas += 1; continue
            tick = (meas * 192 + a) * PPQ // 48
            if b_ >= 0x80:
                run = (b_ & 0xF0) | chan
                if b_ & 0xF0 in (0xC0, 0xD0):
                    ev.append((tick, bytes([run, c & 0x7F]))); continue
                if i + 3 <= e:
                    a2, d1, d2 = d[i], d[i + 1], d[i + 2]
                    if a2 == a and d1 < 0x80: i += 3; k = d1
                    else: continue
                    if run & 0xE0 == 0x80: k = max(0, min(127, k + tr))
                    ev.append((tick, bytes([run, k, d2 & 0x7F])))
            elif run is not None:
                k = b_
                if run & 0xE0 == 0x80: k = max(0, min(127, k + tr))
                ev.append((tick, bytes([run, k, c & 0x7F]) if run & 0xF0 not in (0xC0, 0xD0) else bytes([run, b_])))
        if ev: tracks.append((name, ev))
    warn(f'CoCo MIDI Pro: the file has no tempo, using {bpm} bpm')
    return tracks, [(0, int(60e6 / bpm))], 'CoCo MIDI Pro song', (4, 4)

# ------------------------------------------------------------------ Bells & Whistles II
BW_CPU, BW_LOOP, BW_TICK = 1789772.5, 295, 290      # Fast Play clock; cycles per sample / tick sample
def bw_default_table():                               # BASIC line 75 of the listing, no transposition
    qt = 31214.74003; t = [0] * 128
    for k in range(127, -1, -1): t[k] = int(min(qt, 32768)); qt /= 1.0594631
    return t

def bwii_parse(d, strict):
    """-> ('complete' | 'music', memory image dict-like bytearray at $0000) or raises ValueError"""
    if len(d) < 10 or d[0] != 0: raise ValueError('not a DECB binary')
    ln, load = d[1] << 8 | d[2], d[3] << 8 | d[4]
    if load not in (0x2E00, 0x4000): raise ValueError('load address is not $2E00 or $4000')
    if 5 + ln + 5 > len(d): raise ValueError('truncated')
    t = d[5 + ln:10 + ln]
    if t[:3] != b'\xff\x00\x00': raise ValueError('more than one DECB segment')
    if strict and (t[3:5] != b'\xa0\x27' or len(d) != 10 + ln): raise ValueError('not saved by Bells and Whistles 2')
    mem = bytearray(0x10000)
    if load == 0x2E00:
        if ln == 0x1200: raise ValueError('Bells and Whistles 2 configuration only (no music)')
        if ln < 0x1205: raise ValueError('too short')
        tab = [d[5 + 2 * i] << 8 | d[6 + 2 * i] for i in range(128)]
        if strict and (any(b < a for a, b in zip(tab, tab[1:])) or max(tab) > 0x8000 or not tab[-1]): raise ValueError('pitch table is not rising')
        mem[0x2E00:0x2E00 + ln] = d[5:5 + ln]; ml = ln - 0x1200; kind = 'complete'
    else:
        for i, w in enumerate(bw_default_table()): mem[0x2E00 + 2 * i:0x2E02 + 2 * i] = w.to_bytes(2, 'big')
        mem[0x2F00:0x3000] = b'\xff' * 256; mem[0x3080:0x3100] = b'\xff' * 128; mem[0x3800:0x3900] = b'\xff' * 256
        mem[0x4000:0x4000 + ln] = d[5:5 + ln]; ml = ln; kind = 'music'
    if 0x4000 + ml > 0x7900: raise ValueError('music runs into the driver at $7900')
    if strict and ml % 5: raise ValueError('music is not whole blocks')
    p = 0; notes = 0; jumps = []
    while True:
        if p >= ml: raise ValueError('no end block (truncated)')
        b = mem[0x4000 + p:0x4005 + p]
        if b[0] == 0: break
        if p + 5 > ml: raise ValueError('truncated block')
        if b[0] < 0xFD: notes += sum(1 for x in b[1:] if x >= 2)
        elif b[0] == 0xFF and max(b[1:]) > 63: raise ValueError('waveform/envelope byte out of range')
        elif b[0] == 0xFD and b[1] & 0x7F and not b[1] & 0x3F: jumps.append(b[2] << 8 | b[3])
        p += 5
    for a in jumps:
        if a < 0x4000 or (a - 0x4000) % 5 or a - 0x4000 > p: raise ValueError('music jump to a bad address')
    if not notes: raise ValueError('no notes')
    return kind, mem

def is_bwii(name, d):
    ext = os.path.splitext(name)[1].lower()
    try: bwii_parse(d, ext not in ('.bw2', '.bwii')); return True
    except ValueError: return ext in ('.bw2', '.bwii')          # claimed by name: convert() reports why

def bwii(d, a440, strict):
    import math
    kind, mem = bwii_parse(d, strict)
    if kind == 'music': warn('Bells & Whistles II music-only save: using the program\'s cold-start pitch table')
    word = lambda c: mem[0x2E00 + c] << 8 | mem[0x2E01 + c]
    rate = BW_CPU / BW_LOOP
    K = PPQ // 32                                     # MIDI ticks per tempo tick (quarter = 32)
    vv = [0x3F, 0x40, 0x40, 0x40]; tempo = 100; y = 0x4000; rflag = False; ry = 0
    tick = 0; tempos = [(0, 0)]; cur = [None] * 4; notes = [[] for _ in range(4)]; resid = [[] for _ in range(4)]
    def us(t): return int(round(32 * ((t or 65536) * BW_LOOP - (BW_LOOP - BW_TICK)) / BW_CPU * 1e6))
    tempos[0] = (0, us(tempo)); guard = 0
    def close(v):
        if cur[v]: s, k, vel = cur[v]; notes[v].append((s, tick, k, vel)); cur[v] = None
    while guard < 200000:
        guard += 1; at = y; b = mem[y:y + 5]; y += 5
        if b[0] == 0: break
        if b[0] < 0xFD:
            for v in range(4):
                n = b[1 + v]; link = n & 1; n &= 0xFE
                if not n: close(v); continue
                f = word(n) * rate / 65536
                if f <= 0: close(v); continue
                m = 69 + 12 * math.log2(f / 440); k = int(round(m)); resid[v].append(m - k)
                vel = max(1, min(127, round((mem[0x2F00 + (word(n) >> 8)] * vv[v] >> 8) * 127 / 63)))
                if (mem[0x2F00 + (word(n) >> 8)] * vv[v] >> 8) == 0: close(v); continue
                if link and cur[v] and cur[v][1] == k: continue        # linked, same key: held
                close(v); cur[v] = (tick, k, vel)
            tick += b[0] * K; continue
        if b[0] == 0xFE: vv = list(b[1:5]); continue
        if b[0] == 0xFF: continue
        fl = b[1]
        if fl & 1 or fl & 2: continue
        if fl & 4: ry = y; rflag = True; continue
        if fl & 8:
            if rflag: rflag = False; y = ry
            continue
        if fl & 16: continue
        if fl & 32:
            tempo = b[2] << 8 | b[3]
            if tempos[-1][0] == tick: tempos[-1] = (tick, us(tempo))
            else: tempos.append((tick, us(tempo)))
            continue
        if fl & 64:
            to = b[2] << 8 | b[3]
            if to <= at: warn(f'Bells & Whistles II: music jump back to block {(to - 0x4000) // 5} (the original loops forever): one pass converted'); break
            y = to
    for v in range(4): close(v)
    tracks = []
    for v in range(4):
        if not notes[v]: continue
        ev = note_events(v, notes[v])
        r = sorted(resid[v])[len(resid[v]) // 2]
        if not a440 and abs(r) >= 0.05:
            bend = max(0, min(16383, 8192 + int(round(r / 2 * 8192))))   # default bend range +-2 semitones
            ev.insert(0, (0, bytes([0xE0 | v, bend & 0x7F, bend >> 7])))
            warn(f'Bells & Whistles II: voice {v + 1} sounds {r * 100:+.0f} cents from the nearest keys (pitch bend added; --a440 to drop it)')
        tracks.append((f'voice {v + 1}', ev))
    warn('Bells & Whistles II: waveforms and envelopes are not converted')
    return tracks, tempos, '', (4, 4)

# ------------------------------------------------------------------ driver
def convert(path, out=None, bpm=120.0, a440=False):
    d = open(path, 'rb').read()
    ext = os.path.splitext(path)[1].lower()
    if is_bwii(path, d):
        try: kind, res = 'Bells & Whistles II', bwii(d, a440, ext not in ('.bw2', '.bwii'))
        except ValueError as e: raise SystemExit(f'{path}: not a playable Bells & Whistles II file: {e}')
        res = (res[0], res[1], os.path.splitext(os.path.basename(path))[0], res[3])
    elif is_lyra(d): kind, res = 'Lyra', lyra(d, bpm)
    elif is_cmp(d): kind, res = 'CoCo MIDI Pro', cocomidipro(d, bpm)
    elif is_ume(d) and ext not in ('.lyr',): kind, res = 'UltiMusE 3', ume(d, bpm)
    else: raise SystemExit(f'{path}: not a Lyra, UltiMusE 3, CoCo MIDI Pro or Bells & Whistles II file')
    tracks, tempos, title, ts = res
    n = sum(1 for _, ev in tracks for t, b in ev if b[0] & 0xF0 == 0x90)
    if not n: raise SystemExit(f'{path}: {kind} file with no notes')
    out = out or os.path.splitext(path)[0] + '.mid'
    write_smf(out, tracks, tempos, title, ts)
    return kind, out, n, len(tracks), title

# ------------------------------------------------------------------ self-test (generated files only)
def read_smf(path):
    d = open(path, 'rb').read(); ntr, ppq = struct.unpack('>HH', d[10:14]); p = 14; notes = []; tempos = []
    for _ in range(ntr):
        ln = struct.unpack('>I', d[p + 4:p + 8])[0]; q = p + 8; end = q + ln; t = 0; run = 0; on = {}
        while q < end:
            dt = 0
            while True:
                b = d[q]; q += 1; dt = dt << 7 | (b & 0x7F)
                if not b & 0x80: break
            t += dt; s = d[q]
            if s == 0xFF:
                ty = d[q + 1]; q += 2; ln2 = 0
                while True:
                    b = d[q]; q += 1; ln2 = ln2 << 7 | (b & 0x7F)
                    if not b & 0x80: break
                if ty == 0x51: tempos.append((t, int.from_bytes(d[q:q + 3], 'big')))
                q += ln2; continue
            if s & 0x80: run = s; q += 1
            n = 1 if run & 0xF0 in (0xC0, 0xD0) else 2; a = d[q:q + n]; q += n
            if run & 0xF0 == 0x90 and a[1]: on[(run & 15, a[0])] = (t, a[1])
            elif run & 0xF0 in (0x80, 0x90) and (run & 15, a[0]) in on:
                t0, v = on.pop((run & 15, a[0])); notes.append((t0, t, run & 15, a[0], v))
        p = end
    return ppq, sorted(notes), tempos

def gen_lyra():
    """a two-voice Lyra file: C major scale in quarters (voice 1), C3 half notes (voice 2)"""
    d = bytearray(0x151)
    d[0:6] = b'2Z1S44'; d[6:8] = (32).to_bytes(2, 'big')
    pt = b'0:001 PIANO  1:033 BASS   '
    d[0x24:0x24 + len(pt)] = pt
    d[0x121:0x129] = bytes([0, 1, 2, 3, 4, 5, 6, 7]); d[0x129:0x131] = bytes([16, 32, 48, 64, 80, 96, 112, 127])
    d[0x131:0x150] = b'8/8 8/8 8/8 8/8\r8/8 8/8 8/8 8/8'[:31]
    def pos(D): return 50 - D                         # diatonic index (C4 = 28) -> Lyra position
    v1 = bytearray([0x90, 0x16, 0xE7, 0x16])          # instrument 0, volume index 7 (127)
    for D in range(28, 36): v1 += bytes([3, pos(D)])  # quarters C4..C5
    v1 += bytes([0xA0, 20])                           # tempo R=20: twice as fast
    v1 += bytes([3, pos(28) | 0x40, 0x23, pos(28) | 0x40])   # C#4 quarter tied to a quarter = half
    v1 += bytes([0x0B, 0]) + b'\0\0'                  # quarter rest, end
    v2 = bytearray([0x91, 0x20])                      # instrument 1
    for _ in range(4): v2 += bytes([2, pos(21)])      # half notes C3
    v2 += b'\0\0'
    a = len(d); d += v1; b = len(d); d += v2; c = len(d)
    ptrs = [a, b] + [c] * 6
    for i, x in enumerate(ptrs): d[0x10 + 2 * i:0x12 + 2 * i] = x.to_bytes(2, 'big')
    d[0x22:0x24] = c.to_bytes(2, 'big')
    foot = bytearray(0x160); ttl = b'SOUNDBANGER LYRA TEST       \rCC0                         \r'
    foot[0:6] = b'EVNT\x00\xe0'; foot[0xE6:0xEC] = b'ANNO\x00' + bytes([len(ttl)]); foot[0xEC:0xEC + len(ttl)] = ttl
    return bytes(d + foot)

def gen_ume():
    """UltiMusE 3 file: 1 part on a treble staff in G major (1 sharp): G A B C D E F# G, quarters,
    an explicit F natural then F (natural carried in the bar), then a tied note"""
    nparts, nst = 1, 1
    objs = [bytes([0, 0, 0, 3, 0, 10, 4, 4]), bytes([0, 0, 0, 3, 0, 11, 1, 2]), bytes([0, 0, 0, 100, 0, 25, 0, 0]),
            bytes([0, 0, 0, 0, 0, 23, 1, 0]), bytes([0, 0, 0, 0, 0, 24, 1, 6])]   # part 1 <- instrument 0 (patch 40), dynamic level 6
    t = 0
    slots = (2, 3, 4, 5, 6, 7, 8, 9)                  # treble, slot 0 = E4 (bottom line): G4 A4 B4 C5 D5 E5 F#5 G5
    for s in slots: objs.append(bytes([1]) + t.to_bytes(2, 'big') + bytes([3, 0, s, 0, 2])); t += 48
    objs.append(bytes([1]) + t.to_bytes(2, 'big') + bytes([3, 0, 8, 4, 2])); t += 48   # F5 natural (bar 3)
    objs.append(bytes([1]) + t.to_bytes(2, 'big') + bytes([3, 0, 8, 0, 2])); t += 48   # F5 (natural carries)
    objs.append(bytes([1]) + t.to_bytes(2, 'big') + bytes([3, 0, 2, 0, 0])); t += 48   # G4 tied ...
    objs.append(bytes([1]) + t.to_bytes(2, 'big') + bytes([3, 0, 2, 0, 2])); t += 48   # ... to G4
    hdr = bytes([9, nparts]) + struct.pack('>4H', nst, 4, 4, len(objs))
    parts = bytes(4) + struct.pack('>HH', 0, 0)
    staves = struct.pack('>5h', 100, 0, 0, 0, 0)
    tail = struct.pack('>H', 60) + bytes([0, 40] + [0, 128] * 15) + bytes(160) + bytes([0] + list(range(16))) + bytes([16, 32, 48, 64, 80, 96, 112, 127])
    tail += bytes([4, 52]) + b'SOUNDBANGER ULTIMUSE TEST'.ljust(52, b'\0') + b'CC0'.ljust(52, b'\0') + bytes(104)
    return hdr + parts + staves + b''.join(objs) + tail

def gen_cmp():
    """CoCo MIDI Pro ALL file with one track: note on/off C4 E4 G4 at 48 ticks per quarter"""
    d = bytearray(134); d[0:3] = b'AL' + bytes([ord('L') | 0x80]); d[3:5] = b'25'
    load = 0x2000
    trk = bytearray(b'PIANO'.ljust(12))
    for i, k in enumerate((60, 64, 67)):
        tk = i * 48
        trk += bytes([tk, 0x90, 0, tk, k, 100]); trk += bytes([tk + 40, 0x80, 0, tk + 40, k, 64])
    trk += bytes([0xFF, 1, 0])
    s = load + 134; e = s + len(trk)
    d[14:18] = s.to_bytes(2, 'big') + e.to_bytes(2, 'big')
    d[86] = 1; d[102] = 2; d[118] = 0
    return bytes(d + trk + b'\0')

def gen_bwii(kind):
    """Bells & Whistles II saves (CC0): 'complete' = own pitch table transposed +12 semitones and
    a scale written C3..C5 (sounds C4..C5) then a linked C4; 'music' = music-only save with a
    start/end repeat, a link, a rest, a forward jump over a D4 and a tempo change; 'loop' = a
    note and a backward jump"""
    def blk(*b): return bytes((list(b) + [0] * 5)[:5])
    code = lambda m: (m + 25) * 2
    m = bytearray()
    if kind == 'complete':
        qt = 31214.74003 * 1.0594631 ** 12; tab = [0] * 128
        for k in range(127, -1, -1): tab[k] = int(min(qt, 32768)); qt /= 1.0594631
        cfg = b''.join(w.to_bytes(2, 'big') for w in tab) + b'\xff' * 256 + bytes(range(256)) + bytes(256 * 7) + b'\xff' * 256 + bytes(256 * 7)
        m += blk(0xFD, 32, 0, 100) + blk(0xFE, 64) + blk(0xFF)
        for k in (48, 50, 52, 53, 55, 57, 59, 60): m += blk(16, code(k))
        m += blk(8, code(48)) + blk(8, code(48) + 1) + blk(4)
        body, load = cfg + bytes(m) + bytes(10), 0x2E00
    elif kind == 'music':
        m += blk(0xFD, 32, 0, 80) + blk(0xFE, 64, 64) + blk(0xFF) + blk(0xFD, 4)
        m += blk(8, code(60), code(64)) + blk(8, code(60) + 1, 0) + blk(0xFD, 8)
        j = 0x4000 + len(m) + 10; m += blk(0xFD, 64, j >> 8, j & 255) + blk(16, code(62))
        m += blk(16, code(67), code(71)) + blk(0xFD, 32, 0, 200) + blk(4, code(72))
        body, load = bytes(m) + bytes(10), 0x4000
    else:
        m += blk(0xFF) + blk(0xFE, 64) + blk(16, code(69)) + blk(0xFD, 64, 0x40, 0)
        body, load = bytes(m) + bytes(10), 0x4000
    return bytes([0, len(body) >> 8, len(body) & 255, load >> 8, load & 255]) + body + bytes([0xFF, 0, 0, 0xA0, 0x27])

def selftest():
    import tempfile
    ok = True
    def check(name, cond, info=''):
        nonlocal ok; ok &= bool(cond); print(f"{'PASS' if cond else 'FAIL'}  {name}  {info}")
    td = tempfile.mkdtemp(prefix='coco2mid-')
    p = os.path.join(td, 'test.lyr'); open(p, 'wb').write(gen_lyra())
    kind, out, n, ntr, title = convert(p)
    ppq, notes, tempos = read_smf(out)
    v1 = [x for x in notes if x[2] == 0]; v2 = [x for x in notes if x[2] == 1]
    check('Lyra detected, title from the annotation', kind == 'Lyra' and title.startswith('SOUNDBANGER LYRA TEST'), title)
    check('Lyra voice 1: C4..C5 scale then C#4', [x[3] for x in v1] == [60, 62, 64, 65, 67, 69, 71, 72, 61], [x[3] for x in v1])
    check('Lyra quarters = 480 ticks, tie makes a half note', [x[1] - x[0] for x in v1] == [480] * 8 + [960], [x[1] - x[0] for x in v1])
    check('Lyra voice 2: C3 half notes on channel 2', [x[3] for x in v2] == [48] * 4 and all(x[1] - x[0] == 960 for x in v2), v2[:1])
    check('Lyra tempo: 120 bpm, R=20 at bar 3 doubles it', tempos == [(0, 500000), (3840, 250000)], tempos)
    check('Lyra volume index 7 -> velocity 127', all(x[4] == 127 for x in v1))
    p = os.path.join(td, 'test.ume'); open(p, 'wb').write(gen_ume())
    kind, out, n, ntr, title = convert(p)
    ppq, notes, tempos = read_smf(out)
    check('UltiMusE detected, title', kind == 'UltiMusE 3' and title.startswith('SOUNDBANGER ULTIMUSE'), title)
    check('UltiMusE G major scale with key signature, natural carried in the bar, tie',
          [x[3] for x in notes] == [67, 69, 71, 72, 74, 76, 78, 79, 77, 77, 67], [x[3] for x in notes])
    check('UltiMusE tied G4 lasts two quarters', notes[-1][1] - notes[-1][0] >= 900, notes[-1])
    check('UltiMusE tempo object 100 bpm', tempos[:1] == [(0, 600000)], tempos)
    check('UltiMusE dynamic -> velocity table entry 6 (112), part on channel 1', all(x[4] == 112 and x[2] == 0 for x in notes), notes[:1])
    p = os.path.join(td, 'SONG.ALL'); open(p, 'wb').write(gen_cmp())
    kind, out, n, ntr, title = convert(p)
    ppq, notes, tempos = read_smf(out)
    check('CoCo MIDI Pro: C4 E4 G4 on channel 3, 48 ticks = a quarter', kind == 'CoCo MIDI Pro' and [(x[0], x[2], x[3]) for x in notes] == [(0, 2, 60), (480, 2, 64), (960, 2, 67)], notes)
    us100 = round(32 * (100 * 295 - 5) / 1789772.5 * 1e6)
    p = os.path.join(td, 'SCALE.BW2'); open(p, 'wb').write(gen_bwii('complete'))
    warnings.clear(); kind, out, n, ntr, title = convert(p)
    ppq, notes, tempos = read_smf(out)
    check('BWII complete save: own (+12) table, scale C4..C5 then a linked C4 held as one note',
          kind == 'Bells & Whistles II' and [x[3] for x in notes] == [60, 62, 64, 65, 67, 69, 71, 72, 60] and all(x[2] == 0 for x in notes), notes)
    check('BWII: 16 ticks = a half note (quarter = 32 ticks), linked 8 + 8 = 16', [x[1] - x[0] for x in notes] == [240] * 9, [x[1] - x[0] for x in notes])
    check('BWII: tempo 100 samples/tick at 6067 Hz -> quarter = 32 ticks', tempos[:1] == [(0, us100)], (tempos, us100))
    d = open(out, 'rb').read(); i = d.find(b'\x00\xe0', d.find(b'voice 1'))     # delta 0, pitch bend ch 1
    bend = d[i + 2] | d[i + 3] << 7 if i > 0 else None
    check('BWII: one pitch bend for the real -42 cent detune (295 vs 288 cycles)', bend is not None and abs(bend - (8192 - 1704)) < 40, bend)
    check('BWII: velocity from volume 64 x flat equalizer = 127', all(x[4] == 127 for x in notes), notes[:1])
    kind, out, n, ntr, title = convert(p, a440=True)
    d = open(out, 'rb').read(); check('BWII --a440: no pitch bend', d.find(b'\x00\xe0', d.find(b'voice 1')) < 0)
    p = os.path.join(td, 'MUSIC.BIN'); open(p, 'wb').write(gen_bwii('music'))     # sniffed as an editor save
    warnings.clear(); kind, out, n, ntr, title = convert(p)
    ppq, notes, tempos = read_smf(out)
    v1 = [(x[0], x[1], x[3]) for x in notes if x[2] == 0]; v2 = [(x[0], x[1], x[3]) for x in notes if x[2] == 1]
    check('BWII music-only (.BIN): cold-start table, repeat once, link held, jump skips D4',
          kind == 'Bells & Whistles II' and v1 == [(0, 240, 60), (240, 480, 60), (480, 720, 67), (720, 780, 72)], v1)
    check('BWII music-only: voice 2 E4 / rest twice, then B4', v2 == [(0, 120, 64), (240, 360, 64), (480, 720, 71)], v2)
    check('BWII music-only: tempo 80 then 200', [t for _, t in tempos] == [round(32 * (80 * 295 - 5) / 1789772.5 * 1e6), round(32 * (200 * 295 - 5) / 1789772.5 * 1e6)] and tempos[1][0] == 720, tempos)
    check('BWII music-only: cold-start note is reported', any('cold-start' in w_ for w_ in warnings), warnings)
    p = os.path.join(td, 'LOOP.BWII'); open(p, 'wb').write(gen_bwii('loop'))
    warnings.clear(); kind, out, n, ntr, title = convert(p)
    ppq, notes, tempos = read_smf(out)
    check('BWII backward jump: one pass, reported', [x[3] for x in notes] == [69] and any('loops forever' in w_ for w_ in warnings), (notes, warnings))
    cfg = gen_bwii('complete'); cfg = bytes([0, 0x12, 0, 0x2E, 0]) + cfg[5:5 + 0x1200] + bytes([0xFF, 0, 0, 0xA0, 0x27])
    for nm, data, why in (('CONFIG.BW2', cfg, 'configuration only'), ('CUT.BW2', gen_bwii('complete')[:3000], 'truncated')):
        p = os.path.join(td, nm); open(p, 'wb').write(data)
        try: convert(p); check(f'BWII {why} save rejected', False)
        except SystemExit as e: check(f'BWII {why} save rejected', why in str(e), str(e))
    p = os.path.join(td, 'OTHER.BIN'); open(p, 'wb').write(bytes([0, 0, 64, 0x0E, 0]) + bytes(range(64)) + bytes([0xFF, 0, 0, 0x0E, 0]))
    try: convert(p); check('other DECB .BIN is not taken for BWII', False)
    except SystemExit as e: check('other DECB .BIN is not taken for BWII', 'not a Lyra' in str(e), str(e))
    bad = os.path.join(td, 'bad.lyr'); open(bad, 'wb').write(bytes(range(256)) * 3)
    try: convert(bad); check('garbage file rejected', False)
    except SystemExit as e: check('garbage file rejected', 'not a' in str(e), str(e))
    print('ALL PASS' if ok else 'SOME FAILED')
    return 0 if ok else 1

def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0], epilog='See the module docstring for format coverage and gaps.')
    ap.add_argument('input', nargs='?'); ap.add_argument('output', nargs='?')
    ap.add_argument('--bpm', type=float, default=120.0, help='tempo when the file has none (default 120)')
    ap.add_argument('--a440', action='store_true', help='Bells & Whistles II: nearest keys only, no pitch bend for the real detune')
    ap.add_argument('--quiet', action='store_true'); ap.add_argument('--selftest', action='store_true')
    a = ap.parse_args()
    if a.selftest: sys.exit(selftest())
    if not a.input: ap.error('input file required')
    kind, out, n, ntr, title = convert(a.input, a.output, a.bpm, a.a440)
    if not a.quiet:
        print(f'{a.input}: {kind}, {ntr} tracks, {n} notes{", " + repr(title) if title else ""} -> {out}')
        for w_ in warnings: print('  note: ' + w_, file=sys.stderr)

if __name__ == '__main__': main()

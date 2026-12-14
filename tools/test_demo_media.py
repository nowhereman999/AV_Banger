#!/usr/bin/env python3
"""test_demo_media.py - the shipped example music is the generator's output, and nothing else is in songs/.
Regenerates tools/make_demo_media.py into a temp dir (no WAV) and compares byte for byte with songs/*.mid and
demo_media/chip/*.vgm; checks the MIDI/VGM headers and that songs/ holds exactly songs 201-203 (no third-party
files: the old songs 1-3 were copyrighted and removed). GPL-2.0-or-later."""
import os, struct, subprocess, sys, tempfile
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ok = True
def check(name, c, info=''):
    global ok; ok &= bool(c); print(f"{'PASS' if c else 'FAIL'}  {name} {info}")
tmp = tempfile.mkdtemp(prefix='demomedia-')
subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'make_demo_media.py'), tmp, '--no-wav'], check=True, capture_output=True)
want = sorted(os.listdir(os.path.join(tmp, 'songs')))
have = sorted(f for f in os.listdir(os.path.join(ROOT, 'songs')) if f.lower().endswith(('.mid', '.midi', '.kar', '.rmi', '.mp3', '.wav', '.ogg', '.flac')))
check('songs/ holds exactly the generated songs 201-203 (nothing third-party)', have == want == ['201-avb-sunrise.mid', '202-avb-march.mid', '203-avb-fanfare.mid'], have)
for f in want:
    a = open(os.path.join(ROOT, 'songs', f), 'rb').read(); b = open(os.path.join(tmp, 'songs', f), 'rb').read()
    check(f'songs/{f} is the generator output', a == b, f'{len(a)} vs {len(b)} bytes')
    ntrk = struct.unpack('>H', a[10:12])[0]; pos = 14; n = 0
    while pos < len(a) and a[pos:pos + 4] == b'MTrk': pos += 8 + struct.unpack('>I', a[pos + 4:pos + 8])[0]; n += 1
    check(f'{f}: valid SMF (MThd, {ntrk} tracks, chunks end at EOF)', a[:4] == b'MThd' and n == ntrk and pos == len(a))
v = open(os.path.join(ROOT, 'demo_media', 'chip', '201-avb-sunrise.vgm'), 'rb').read()
check('chip/201-avb-sunrise.vgm is the generator output', v == open(os.path.join(tmp, 'chip', '201-avb-sunrise.vgm'), 'rb').read())
check('VGM header: "Vgm ", SN76489 clock 3579545, 69 s', v[:4] == b'Vgm ' and struct.unpack('<I', v[0x0C:0x10])[0] == 3579545 and 68 < struct.unpack('<I', v[0x18:0x1C])[0] / 44100 < 70)
print('ALL PASS' if ok else 'SOME FAILED'); sys.exit(0 if ok else 1)

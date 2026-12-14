#!/usr/bin/env python3
"""Offline tests for the register players and live chips. No Pi or sound card."""
import array
import cmath
import gzip
import math
from pathlib import Path
import struct
import subprocess
from tempfile import TemporaryDirectory
import wave

ROOT = Path(__file__).resolve().parents[1]
GEN = ROOT / 'testassets/gen'
PLAYER = ROOT / 'chiprender'


def render(work, *args, reject=False):
    wav = work / 'test.wav'
    result = subprocess.run([PLAYER, *args, wav], capture_output=True, text=True, timeout=8)
    if reject:
        assert result.returncode == 2, (args, result)
        return
    assert result.returncode == 0, (args, result)
    with wave.open(str(wav)) as f:
        assert (f.getframerate(), f.getnchannels(), f.getsampwidth()) == (44100, 2, 2)
        pcm = array.array('h', f.readframes(f.getnframes()))
    assert max(pcm) - min(pcm) > 256, args
    assert sum(abs(v) >= 32767 for v in pcm) < len(pcm) // 100, args
    return pcm


def test_files(work):
    for path in sorted(GEN.glob('*.vg*')):
        pcm = render(work, path, '1', '5')
        assert len(pcm) == 2 * 44100 * 2, path
        # Measure the first note's fundamental independently of its harmonics.
        note = pcm[2400:22050:2]
        def power(hz):
            return abs(sum(v * cmath.exp(-2j * math.pi * hz * i / 44100)
                           for i, v in enumerate(note))) / len(note)
        assert power(261.63) > max(50, power(240), power(280)), path
        print('PASS C4, duration and level', path.name)
    render(work, ROOT / 'demo_media/chip/201-avb-sunrise.vgm', '1', '5')
    if (ROOT / 'deps/mdxmini/lib/libmdxmini.a').exists():
        render(work, ROOT / 'testassets/src/mdx_scale.mdx', '1', '5')
        print('PASS MDX')
    for chip in 'sn76489 sn76494 segapsg ay8910 ym2149 sid6581 sid8580 opl2 opl3 opll'.split():
        render(work, '--live', chip, '1')
        print('PASS live', chip)


def test_streams(work):
    def play(name, data, frames=None):
        p = work / name
        p.write_bytes(data)
        pcm = render(work, p, '1', '3', reject=frames is None)
        if frames is not None:
            assert abs(len(pcm) // 2 - frames) <= 1, name
            print('PASS', name)
    # Synthetic S98v3 AY register sequence, 25 syncs of 10 ms each.
    s98 = b'S983' + struct.pack('<11I', 10, 1000, 0, 0, 48, 0, 1, 15, 1789773, 0, 0)
    s98 += bytes([0,7,62,0,0,172,0,1,1,0,8,15,254,23,253])
    play('tone.s98', s98, 11025)
    play('short.s98', s98[:-2])
    gym = bytes([3,0x8a,3,0x1a,3,0x90]) + bytes(15)
    play('tone.gym', gym, 11025)
    # Derive DRO fixtures from the project's original OPL2 note.
    body = (GEN / '003-opl2.vgm').read_bytes()[256:]
    regs, vals = bytearray(), bytearray()
    for i in range(0, len(body), 3):
        if body[i] != 0x5a:
            break
        regs.append(body[i+1])
        vals.append(body[i+2])
    codes = b''.join(bytes([i,v]) for i,v in enumerate(vals)) + bytes([254,249])
    dro = b'DBRAWOPL' + struct.pack('<HHII6B', 2,0,len(codes)//2,250,0,0,0,254,255,len(regs))
    play('tone.dro', dro + regs + codes, 11025)
    old = b''.join(bytes([4,r,v] if r <= 4 else [r,v]) for r,v in zip(regs,vals)) + bytes([0,249])
    play('old.dro', b'DBRAWOPL' + struct.pack('<HHIII',0,1,250,len(old),0) + old, 11025)
    play('bad.dro', dro + regs + codes[:-1])
    stream = (GEN / '001-sn76489.vgm').read_bytes()
    for i in (0, 12, 63, 256, len(stream)-1):
        play('short.vgm', stream[:i])
    for suffix in (b'\x66', b'\x67\x66\x00\xff\xff\xff\xff', b'\x61\x01', b'\x80', b'\xd0\x02\0\0'):
        play('invalid.vgm', stream[:256] + suffix)
    play('bad.vgz', gzip.compress(stream)[:-5])
    print('PASS malformed streams')


if __name__ == '__main__':
    subprocess.run(['make', '-j2', 'chiprender'], cwd=ROOT, check=True)
    with TemporaryDirectory() as tmp:
        test_files(Path(tmp))
        test_streams(Path(tmp))

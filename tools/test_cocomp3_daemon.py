#!/usr/bin/env python3
"""test_cocomp3_daemon.py - AV_Banger 1.3 CoCoMp3 mode through the real avbangerd (silent).
GPL-2.0-or-later.

Runs a private avbangerd (ALSA null, own socket) on a pseudo-terminal with -Y on -y uart (a pty
has no GPIO to bit-bang, so replies come back with normal polarity as plain bytes). The card is a
temporary BASE/mp3 tree with WAV files, plus MP3/OGG/M4A (AAC) files when ffmpeg can make them. Checks the
DY replies byte for byte, play/stop/path/folder/interlude on the music stream, track-end cycling,
that the decoders open WAV, MP3, OGG and AAC, and that -A off and -X 0.5 leave CoCoMp3 off.

  python3 tools/test_cocomp3_daemon.py [--bin ./avbangerd]
"""
import argparse, math, os, shutil, struct, subprocess, sys, time, wave
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from test_basic_daemon import Run, check, FAILS, frame
ROOT = os.path.dirname(HERE)

def dyf(cmd, data=b''):
    f = bytes([0xAA, cmd, len(data)]) + bytes(data); return f + bytes([sum(f) & 0xFF])
def dfp(cmd, p=0):
    b = bytes([0x7E, 0xFF, 0x06, cmd, 0, p >> 8, p & 0xFF]); s = (0x10000 - sum(b[1:])) & 0xFFFF
    return b + bytes([s >> 8, s & 0xFF, 0xEF])
def rep(cmd, data): return dyf(cmd, data)          # replies use the same layout
def wav(path, secs):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with wave.open(path, 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(22050)
        w.writeframes(b''.join(struct.pack('<h', int(3000 * math.sin(i * 0.05))) for i in range(int(22050 * secs))))

def make_card(base):
    card = os.path.join(base, 'mp3')
    wav(os.path.join(card, '00001.wav'), 0.4)
    wav(os.path.join(card, '00002.wav'), 6.0)
    wav(os.path.join(card, 'FOLDER02', '00001.wav'), 6.0)
    have = shutil.which('ffmpeg') is not None
    if have:
        src = os.path.join(card, '00002.wav')
        for i, (ext, codec) in enumerate((('mp3', 'libmp3lame'), ('ogg', 'libvorbis'), ('m4a', 'aac'))):
            out = os.path.join(card, 'Formats', f'0000{i + 1}.{ext}')
            os.makedirs(os.path.dirname(out), exist_ok=True)
            r = subprocess.run(['ffmpeg', '-v', 'quiet', '-y', '-i', src, '-c:a', codec, out])
            have = have and r.returncode == 0
    return have

class DyRun(Run):
    def q(self, f, n, secs=0.6):
        self.read(0.05); self.w(f); out = b''; t0 = time.time()
        while len(out) < n and time.time() - t0 < secs: out += self.read(0.1)
        return out

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd')); a = ap.parse_args()
    r = DyRun(a.bin, ['-Y', 'on', '-y', 'uart'])
    try:
        have = make_card(r.base)
        check('-Y on: link starts in COCOMP3 at 9600', r.wait_log('link: COCOMP3 9600'), '')
        check('card copied in while running: rescanned within ~2 s', r.wait_log('rescanned', 4.0), '')
        check('01 stopped -> AA 01 01 00 AC', r.q(dyf(1), 5) == bytes.fromhex('aa010100ac'))
        check('09 -> AA 09 01 02 B6 (card online)', r.q(dyf(9), 5) == bytes.fromhex('aa090102b6'))
        n = 6 if have else 3
        got = r.q(dyf(0x0C), 6); check(f'0C -> {n} tracks (scan after the card appeared)', got == rep(0x0C, bytes([0, n])), got.hex())
        r.w(dyf(7, b'\x00\x02')); time.sleep(0.3)
        check('07 track 2 -> 01 playing', r.q(dyf(1), 5) == bytes.fromhex('aa010101ad'))
        check('0D -> 2', r.q(dyf(0x0D), 6) == rep(0x0D, b'\x00\x02'))
        check('daemon log names the file', r.wait_log('00002.wav'), '')
        r.w(dyf(3)); time.sleep(0.2); check('03 pause -> 01 paused', r.q(dyf(1), 5) == bytes.fromhex('aa010102ae'))
        r.w(dyf(2)); time.sleep(0.2); check('02 resume -> playing', r.q(dyf(1), 5) == bytes.fromhex('aa010101ad'))
        r.w(dyf(8, b'\x01/FOLDER02/00001*WAV')); time.sleep(0.3)
        idx = 3                                            # 00001, 00002, FOLDER02/ before Formats/
        check('08 /FOLDER02/00001*WAV plays (case-insensitive path)', r.q(dyf(0x0D), 6) == rep(0x0D, bytes([0, idx])), r.q(dyf(0x0D), 6).hex())
        r.w(dyf(0x16, b'\x01\x00\x01')); time.sleep(0.2)
        check('16 interlude track 1 plays', r.q(dyf(0x0D), 6) == rep(0x0D, b'\x00\x01'))
        time.sleep(0.9)
        check('after the 0.4 s interlude the folder track resumes', r.q(dyf(0x0D), 6) == rep(0x0D, bytes([0, idx])) and r.q(dyf(1), 5) == bytes.fromhex('aa010101ad'))
        if have:
            for t, name in ((4, 'MP3'), (5, 'OGG'), (6, 'M4A (AAC)')):
                r.w(dyf(7, bytes([0, t]))); time.sleep(0.4)
                check(f'{name} file decodes and plays', r.q(dyf(1), 5) == bytes.fromhex('aa010101ad') and r.q(dyf(0x0D), 6) == rep(0x0D, bytes([0, t])))
        else: print('SKIP  MP3/OGG/M4A (no ffmpeg)')
        r.w(dyf(0x18, b'\x00')); r.w(dyf(7, b'\x00\x01')); time.sleep(1.0)
        check('cycle mode 0: track 1 ends, track 2 follows', r.q(dyf(0x0D), 6) == rep(0x0D, b'\x00\x02'))
        r.w(dyf(4)); time.sleep(0.2); check('04 stop -> 01 stopped', r.q(dyf(1), 5) == bytes.fromhex('aa010100ac'))
        r.w(dyf(0x13, b'\x0a')); time.sleep(0.1)
        check('volume 10 logged', r.wait_log('volume 10'), '')
        r.wp(dfp(0x03, 1))                                  # FF arrives as FF FF (PARMRK); time.sleep(0.3)
        check('DFPlayer 03 track 1 plays', r.q(dyf(0x0D), 6) == rep(0x0D, b'\x00\x01'))
        r.w(dyf(4)); time.sleep(0.1)
        r.w(b'\xff\x00\x00'); time.sleep(0.2)
        check('-Y on: a BREAK does not leave COCOMP3', 'link: FAST' not in r.log())
    finally:
        r.stop()
    for extra, name in ((['-A', 'off'], '-A off'), (['-X', '0.5'], '-X 0.5')):
        r = DyRun(a.bin, extra)
        try:
            time.sleep(0.3)
            got = r.q(dyf(0x0C), 6, 0.4)
            # -A off (1.1) ignores AA frames; 0.5 keeps its own small DY subset at 38400 on music/NNN
            want = b'' if name == '-A off' else rep(0x0C, b'\x00\x00')
            check(f'{name}: CoCoMp3 mode off, link behaviour unchanged', 'COCOMP3' not in r.log() and got == want, got.hex())
        finally:
            r.stop()
    r = DyRun(a.bin, [])
    try:
        check('default (-Y auto): starts in AUTO, CoCoMp3 armed', r.wait_log('link: AUTO at 38400') and r.wait_log('CoCoMp3 (DY-SV5W) auto-detected'), '')
        r.wp(frame(0x01)); v = r.read(1.0)
        check('default: VERSION 1.4 over the link still works', len(v) == 8 and v[3] == 1 and v[4] == 4, v.hex())
    finally:
        r.stop()
    print('ALL PASS' if not FAILS else f'{len(FAILS)} FAILED: {FAILS}')
    sys.exit(1 if FAILS else 0)

if __name__ == '__main__': main()

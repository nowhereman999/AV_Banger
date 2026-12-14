#!/usr/bin/env python3
"""test_save_say.py - 1.4 SAVE / LOAD (CAPS2 1000) and SAY (CAPS2 2000) through the real avbangerd (silent).
GPL-2.0-or-later.

Private daemons (ALSA null, paced, mix captured to a file, never played) on a pseudo-terminal, as
test_basic_daemon.py. The save folder is a temp folder (AVB_SAVE_DIR). SAY needs flite (and, for the
espeak-ng part, espeak-ng) on this machine; without them those checks are skipped, not failed.

  python3 tools/test_save_say.py [--bin ./avbangerd]
"""
import argparse, os, shutil, struct, subprocess, sys, tempfile, time
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import test_basic_daemon as tbd
from test_basic_daemon import Run, frame, check, FAILS

def ask(r, cmd, *d, n=64):
    r.c.sendall(frame(cmd, *d)); t0 = time.time(); x = b''
    while time.time() - t0 < 1.0:
        try: x += r.c.recv(512)
        except Exception: pass
        if len(x) >= 2 and len(x) >= x[1] + 4: break
    return x
def save(r, name, data=b'', off=0):
    x = ask(r, 0x16, off, len(name), *name.encode('latin1'), *data)
    if len(x) != 12 or x[2] != 0x16: return None
    st, size, free, _ = struct.unpack('>hhhh', x[3:11]); return st, size, free
def load(r, name, cnt, off=0):
    x = ask(r, 0x17, off, cnt, len(name), *name.encode('latin1'))
    if len(x) < 6 or x[2] != 0x17: return None
    return x[3], x[4], x[5:5 + cnt]
def loadw(r, name, word=0):
    x = ask(r, 0x18, word, len(name), *name.encode('latin1'))
    return struct.unpack('>hhhh', x[3:11]) if len(x) == 12 and x[2] == 0x18 else None
def caps2(r):
    x = ask(r, 0x0D); return x[3] << 8 | x[4] if len(x) >= 6 and x[2] == 0x0D else -1
def cap_rms(path, t0, t1, rate=44100):
    d = open(path, 'rb').read(); a = int(t0 * rate) * 4; b = min(len(d), int(t1 * rate) * 4)
    if b <= a: return 0.0, 0.0
    s = struct.unpack('<%dh' % ((b - a) // 2), d[a:b]); L = s[0::2]; R = s[1::2]
    rms = lambda v: (sum(x * x for x in v) / max(1, len(v))) ** 0.5
    return rms(L), rms(R)
def cap_secs(path, rate=44100): return os.path.getsize(path) / 4 / rate

def store_tests(bin_):
    sd = tempfile.mkdtemp(prefix='avbsave-')
    r = Run(bin_, ['-W', '100', '-I', '3'], {'AVB_SAVE_DIR': os.path.join(sd, 'save'), 'AVB_TTS': 'off'})
    try:
        c = caps2(r)
        check('CAPS2 has 1000 (SAVE / LOAD)', c >= 0 and c & 0x1000, f'0x{c:04X}')
        check('CAPS2 has no 2000 with AVB_TTS=off', c >= 0 and not c & 0x2000, f'0x{c:04X}')
        check('LOAD of a name never saved: status 5', load(r, 'HISCORE', 4) == (5, 0, b'\0' * 4))
        check('LOADW of a name never saved: 8000 x4', loadw(r, 'HISCORE') == (-32768,) * 4)
        s = save(r, 'HiScore', struct.pack('>hhh', 1200, -5, 7))
        check('SAVE HiScore (6 bytes): ok, size 6, 63 names free', s == (0, 6, 63), str(s))
        check('saved as save/HISCORE.SAV (folder made, exact bytes)',
              open(os.path.join(sd, 'save', 'HISCORE.SAV'), 'rb').read() == struct.pack('>hhh', 1200, -5, 7))
        check('LOADW HISCORE: 1200 -5 7 8000', loadw(r, 'hiscore') == (1200, -5, 7, -32768))
        check('LOADW HISCORE,1: -5 7 8000 8000', loadw(r, 'HISCORE', 1) == (-5, 7, -32768, -32768))
        st = load(r, 'HISCORE', 8)
        check('LOAD bytes: status 0 size 6, data, zeros past the end', st == (0, 6, struct.pack('>hhh', 1200, -5, 7) + b'\0\0'), str(st))
        check('LOAD bytes from an offset', load(r, 'HISCORE', 2, off=2) == (0, 6, struct.pack('>h', -5)))
        s = save(r, 'HISCORE', b'\x12\x34', off=10)
        check('SAVE at offset 10 keeps bytes, fills the gap with 0', s == (0, 12, 63) and
              open(os.path.join(sd, 'save', 'HISCORE.SAV'), 'rb').read() == struct.pack('>hhh', 1200, -5, 7) + b'\0' * 4 + b'\x12\x34', str(s))
        s = save(r, 'HISCORE', b'\x00\x01')
        check('SAVE at offset 0 replaces the whole blob', s == (0, 2, 63) and loadw(r, 'HISCORE') == (1, -32768, -32768, -32768), str(s))
        for bad in ('', 'TOOLONGNM', '../X', 'A.B', 'A B', 'X/Y', '\u00e9'):
            s = save(r, bad, b'\1\2'); check(f'bad name {bad!r}: status 1', s is not None and s[0] == 1, str(s))
        check('bad name for LOAD / LOADW: 1 / 8000', load(r, '../X', 2) == (1, 0, b'\0\0') and loadw(r, 'A.B') == (-32768,) * 4)
        check('nothing written outside the save folder', sorted(os.listdir(sd)) == ['save'] and sorted(os.listdir(os.path.join(sd, 'save'))) == ['HISCORE.SAV'])
        s = save(r, 'BIG', b'\1' * 241); check('241 bytes: ok (cap is now 4096)', s == (0, 241, 62), str(s))
        s = save(r, 'BIG', b'\1' * 2, off=239); check('offset 239 + 2: ok, size 241', s == (0, 241, 62), str(s))
        s = save(r, 'BIG', b'\7' * 240); check('240 bytes: ok (replaces)', s == (0, 240, 62), str(s))
        check('LOAD 240 bytes back', load(r, 'BIG', 240) == (0, 240, b'\7' * 240))
        for k in range(62): save(r, f'N{k}', b'\1')
        s = save(r, 'ONEMORE', b'\1'); check('65th name: status 3 (full)', s is not None and s[0] == 3, str(s))
        s = save(r, 'N5', b'\2\3'); check('a full store still updates an existing name', s == (0, 2, 0), str(s))
        s = save(r, 'N5'); check('SAVE with no data deletes (1 name free again)', s == (0, 0, 1) and load(r, 'N5', 1)[0] == 5, str(s))
        s = save(r, 'N5'); check('deleting a missing name: ok', s == (0, 0, 1), str(s))
        # a symlink in the folder is not followed
        os.symlink('/etc/hostname', os.path.join(sd, 'save', 'LINK.SAV'))
        check('a NAME.SAV symlink is not read', load(r, 'LINK', 4)[0] == 4)
        os.unlink(os.path.join(sd, 'save', 'LINK.SAV'))
        check('make room: delete BIG and N1', save(r, 'BIG') == (0, 0, 2) and save(r, 'N1') == (0, 0, 3))
        # BASIC: SAVE answers (status size free 0), LOAD answers four words, the AVBRX way (FF + frame)
        r.w(bytes([0x0A])); r.wait_log('AUTO (stop-all)')
        for _ in range(3): r.w(b'\xff\x00\x00'); time.sleep(0.004)
        r.wait_log('link: BASIC 600'); r.w(b'ASIC MODE\r'); r.wait_log('link: BASIC MODE at 600'); r.read(0.3)
        r.w(b"SAVE 'SCORES',1500,-200,32767,65535,0\r"); rep = r.read(1.0)
        check("BASIC SAVE 'SCORES',...: answer FF 7E 08 16: 0 10 2 0", rep == b'\xff' + frame(0x16, 0, 0, 0, 10, 0, 2, 0, 0), rep.hex())
        r.w(b"LD 'scores'\r"); rep = r.read(1.0)
        check("BASIC LD 'scores': FF + frame 18 1500 -200 32767 -1", rep == b'\xff' + frame(0x18, *struct.pack('>hhhh', 1500, -200, 32767, -1)), rep.hex())
        r.w(b"LOAD 'SCORES',4\r"); rep = r.read(1.0)
        check("BASIC LOAD 'SCORES',4: 0 8000 8000 8000", rep == b'\xff' + frame(0x18, *struct.pack('>hhhh', 0, -32768, -32768, -32768)), rep.hex())
        r.w(b"SA 'NEW',1:S1:LOAD 'NEW'\r"); rep = r.read(1.0)
        check("BASIC SA + S1 + LOAD on one line: the last answer (LOAD) only", rep == b'\xff' + frame(0x18, 0, 1, 0x80, 0, 0x80, 0, 0x80, 0), rep.hex())
        r.w(b"SAVE 'A.B',1\r"); rep = r.read(0.5)
        check("BASIC SAVE with a bad name: not sent (no answer)", rep == b'', rep.hex())
        r.w(b"SAVE 'X',70000\r"); rep = r.read(0.5)
        check("BASIC SAVE with 70000: not sent", rep == b'', rep.hex())
        # the same at 9600
        r.w(b'\xff\x00\x00'); r.wait_log('ML hello')                     # lone BREAK in BASIC = ML hello -> FAST
        n0 = r.log().count('AUTO (stop-all)'); r.w(bytes([0x0A])); r.wait_log('AUTO (stop-all)', n=n0 + 1); time.sleep(0.2)
        r.w(b'\x80\xff\x00\x00\xf8'); check('9600 burst -> BASIC 9600', r.wait_log('link: BASIC 9600'))
        r.w(b'FX 1\r'); time.sleep(0.3); r.read(0.3)
        r.w(b"LOAD 'SCORES',1\r"); rep = r.read(1.0)
        check("BASIC 9600 LOAD 'SCORES',1: -200 32767 -1 0", rep == b'\xff' + frame(0x18, *struct.pack('>hhhh', -200, 32767, -1, 0)), rep.hex())
        r.w(b"SAVE 'SCORES',7\r"); rep = r.read(1.0)
        check("BASIC 9600 SAVE 'SCORES',7: ok, size 2, 1 free", rep == b'\xff' + frame(0x16, 0, 0, 0, 2, 0, 1, 0, 0), rep.hex())
    finally:
        r.stop()
    # persistence: a new daemon reads the same folder
    r = Run(bin_, [], {'AVB_SAVE_DIR': os.path.join(sd, 'save'), 'AVB_TTS': 'off'})
    try:
        check('after a restart LOADW SCORES = 7', loadw(r, 'SCORES') == (7, -32768, -32768, -32768))
    finally:
        r.stop()
    # storage error: the save "folder" is a file
    open(os.path.join(sd, 'afile'), 'w').write('x')
    r = Run(bin_, [], {'AVB_SAVE_DIR': os.path.join(sd, 'afile'), 'AVB_TTS': 'off'})
    try:
        s = save(r, 'X', b'\1'); check('no usable folder: status 4', s is not None and s[0] == 4, str(s))
        check('... logged', r.wait_log('save: no folder'))
        r.c.sendall(frame(0x19, *b'HELLO')); time.sleep(0.2)
        check('SAY with no speech program: ignored, logged', r.wait_log('ignored: no speech program') and r.voices() == 0)
    finally:
        r.stop()
    shutil.rmtree(sd, ignore_errors=True)

def say_tests(bin_, engine):
    if not shutil.which(engine):
        print(f'SKIP  SAY with {engine}: not installed'); return
    sd = tempfile.mkdtemp(prefix='avbsay-'); cap = os.path.join(sd, 'mix.raw')
    td = os.path.join(sd, 'tmp'); os.makedirs(td)
    r = Run(bin_, ['-W', '100', '-I', '3'], {'AVB_SAVE_DIR': os.path.join(sd, 'save'), 'AVB_TTS': engine, 'COCOMIXER_TEST_CAPTURE': cap, 'TMPDIR': td})
    try:
        check(f'[{engine}] started', r.wait_log(f'SAY: {engine} ('))
        c = caps2(r); check(f'[{engine}] CAPS2 has 2000 (SAY) and 1000', c >= 0 and c & 0x3000 == 0x3000, f'0x{c:04X}')
        t0 = cap_secs(cap)
        r.c.sendall(frame(0x19, *b'Hello from the Color Computer.'))
        check(f'[{engine}] ML frame 19 speaks (logged)', r.wait_log('SAY: "Hello from the Color Computer."', 5.0))
        x = ask(r, 0x15, 255); check(f'[{engine}] frame 15 for sfx 255: one-shot playing', len(x) == 8 and x[3] >= 1, x.hex())
        t = time.time()
        while time.time() - t < 8:
            x = ask(r, 0x15, 255)
            if len(x) == 8 and x[3] == 0: break
            time.sleep(0.05)
        t1 = cap_secs(cap); L, R = cap_rms(cap, t0, t1)
        check(f'[{engine}] speech in the mix (both sides)', L > 100 and R > 100, f'rms {L:.0f}/{R:.0f} over {t1 - t0:.1f} s')
        # BUSPAN 6,0 (all left) and VOL 6 through BASIC, then WAIT SFX until the speech ends
        r.w(bytes([0x0A])); r.wait_log('AUTO (stop-all)')
        for _ in range(3): r.w(b'\xff\x00\x00'); time.sleep(0.004)
        r.wait_log('link: BASIC 600'); r.w(b'ASIC MODE\r'); r.wait_log('link: BASIC MODE at 600'); r.read(0.3)
        t0 = cap_secs(cap); n0 = r.log().count('SAY: "')
        r.w(b"BP 6,0:SY 'Your score is 1200'\r")
        r.wait_log('SAY: "Your score is 1200"', 5.0)
        t = time.time()
        while time.time() - t < 8 and r.voices() > 0: time.sleep(0.05)
        t1 = cap_secs(cap); L, R = cap_rms(cap, t0, t1)
        check(f'[{engine}] BUSPAN 6,0: speech on the left only', L > 100 and R < 1, f'rms {L:.0f}/{R:.0f}')
        r.w(b"BP 6,128:V 6,0:SAY 'Quiet please'\r"); r.wait_log('SAY: "Quiet please"', 5.0); t0 = cap_secs(cap)
        t = time.time()
        while time.time() - t < 8 and r.voices() > 0: time.sleep(0.05)
        L, R = cap_rms(cap, t0, cap_secs(cap))
        check(f'[{engine}] VOL 6,0: speech silent', L < 1 and R < 1, f'rms {L:.0f}/{R:.0f}')
        # WAIT SFX: the next line waits for the speech (which is still being made when the line ends)
        def playing():
            r.c.sendall(frame(0x06)); x = r.c.recv(64)
            return len(x) >= 10 and x[2] == 0x06 and x[3] == 1
        r.w(b"V 6,15:SAY 'One, two, three, four, five.':WS\rMU 4\r"); time.sleep(0.15)
        check(f'[{engine}] SAY:WS - next line waits while the words are made / spoken', not playing())
        t = time.time(); dt = None
        while time.time() - t < 10:
            if playing(): dt = time.time() - t; break
            time.sleep(0.02)
        L = r.log(); i = L.rfind('SAY: "One, two, three, four, five." ('); ms = int(L[i:].split('(')[1].split(' ms')[0]) if i >= 0 else 0
        check(f'[{engine}] ... and runs after it', dt is not None and ms > 500 and dt >= ms / 1000 * 0.7, f'{dt} s, speech {ms} ms')
        check(f'[{engine}] WAIT SFX logged', 'BASIC: WAIT SFX -1 done' in r.log())
        r.w(b'XM\r'); time.sleep(0.2)
        # several sentences play one after another; STOP SFX drops the rest
        r.w(b"SAY 'First sentence here.':SAY 'Second sentence here.':SAY 'Third sentence here.'\r")
        check(f'[{engine}] first of three sentences spoken', r.wait_log('SAY: "First sentence here."', 5.0))
        time.sleep(0.2)
        check(f'[{engine}] the second waits for the first', 'SAY: "Second sentence here."' not in r.log() or r.voices() <= 1)
        r.w(b'XS\r'); time.sleep(1.0)
        check(f'[{engine}] STOP SFX stops the speech and drops the queue', r.voices() == 0 and 'Third sentence here.' not in r.log().split('First sentence here.')[-1].replace('SAY \'Third', ''), '')
        r.w(b"WS\rMU 4\r"); t = time.time(); dt = None
        while time.time() - t < 3:
            if playing(): dt = time.time() - t; break
            time.sleep(0.02)
        check(f'[{engine}] after STOP SFX nothing is held (WS returns at once)', dt is not None and dt < 1.0, str(dt))
        r.w(b"XM:SAY ''\r"); time.sleep(0.2)
        r.w(b"SAY 'apostrophe-free text with: colons; and, commas'\r")
        check(f'[{engine}] SAY text keeps : ; , inside the quotes', r.wait_log('SAY: "apostrophe-free text with: colons; and, commas"', 5.0))
        r.w(b"SAY 'no closing quote, to the end of the line\r")
        check(f'[{engine}] SAY without the closing quote: to the end of the line', r.wait_log('SAY: "no closing quote, to the end of the line"', 5.0))
        check(f'[{engine}] daemon alive, no leftover speech program', r.p.poll() is None and
              subprocess.run(['pgrep', '-P', str(r.p.pid)], capture_output=True).stdout.strip() == b'')
        check(f'[{engine}] no temp files left', os.listdir(td) == [], str(os.listdir(td)))
    finally:
        r.stop()
        if FAILS and os.environ.get('AVB_TEST_SHOWLOG'): print(r.log()[-6000:])
    shutil.rmtree(sd, ignore_errors=True)

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd')); a = ap.parse_args()
    store_tests(a.bin)
    say_tests(a.bin, 'flite')
    say_tests(a.bin, 'espeak-ng')
    print('FAILED: ' + ', '.join(FAILS) if FAILS else 'all SAVE / LOAD / SAY tests passed')
    sys.exit(1 if FAILS else 0)

if __name__ == '__main__':
    main()

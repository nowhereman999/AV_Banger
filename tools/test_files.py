#!/usr/bin/env python3
"""test_files.py - file cabinet DIR / KILL / LOADS / 4 KB blobs (frame 29, CAPS3 0004).
GPL-2.0-or-later.

Private daemons (ALSA null, paced, never played) on a pseudo-terminal, as test_save_say.py.
The save / games folders are temp folders (AVB_SAVE_DIR, AVB_GAMES_DIR).

  python3 tools/test_files.py [--bin ./avbangerd]
"""
import argparse, os, shutil, struct, sys, tempfile, time
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from test_basic_daemon import Run, frame, check, FAILS
from test_save_say import ask, save, load, loadw
from test_hiscore import caps3

def unpack16(x):
    if not x or len(x) < 4: return None
    n = x[1]
    if len(x) < n + 4 or x[2] != 0x29: return None
    body = x[3:3 + n]
    if n == 8:
        return struct.unpack('>hhhh', body)
    if n == 32:
        return struct.unpack('>16h', body)
    return body

def fdir(r, i=None):
    if i is None:
        return unpack16(ask(r, 0x29, 0))
    return unpack16(ask(r, 0x29, 0, i))

def floads(r, name, off=0):
    b = name.encode('latin1')
    return unpack16(ask(r, 0x29, 1, len(b), *b, off >> 8, off & 0xFF))

def fkill(r, name):
    b = name.encode('latin1')
    return unpack16(ask(r, 0x29, 2, len(b), *b))

def fsave16(r, name, data, off=0):
    b = name.encode('latin1')
    return unpack16(ask(r, 0x29, 3, off >> 8, off & 0xFF, len(b), *b, *data))

def dir_name(words):
    if not words or words[15] != 0 or words[1] <= 0:
        return '', 0
    L = words[1]
    return ''.join(chr(words[2 + k]) for k in range(L)), words[0]

def tests(bin_):
    sd = tempfile.mkdtemp(prefix='avbfiles-')
    save_dir = os.path.join(sd, 'save')
    games_dir = os.path.join(sd, 'games')
    r = Run(bin_, ['-W', '100', '-I', '3'],
            {'AVB_SAVE_DIR': save_dir, 'AVB_GAMES_DIR': games_dir, 'AVB_TTS': 'off'})
    try:
        c3 = caps3(r)
        check('CAPS3 has 0004 (file cabinet) plus 0001 and 0002',
              c3 >= 0 and (c3 & 0x0007) == 0x0007, f'0x{c3:04X}')
        s = fdir(r)
        check('DIR of an empty folder: 0 names, 64 free', s == (0, 0, 64, 0), str(s))
        s = fdir(r, 1)
        check('DIR 1 when empty: status 5, length 0', s is not None and s[15] == 5 and s[1] == 0, str(s))

        # existing frame 16 still works; text via frame 16; numbers unchanged
        s = save(r, 'LEVEL', struct.pack('>hhh', 1, 2, 3))
        check('frame 16 SAVE numbers still ok', s == (0, 6, 63), str(s))
        s = save(r, 'NOTE', b'HELLO PI')
        check('frame 16 SAVE text: 8 bytes, 62 free', s == (0, 8, 62), str(s))
        check('NOTE.SAV is the raw text',
              open(os.path.join(save_dir, 'NOTE.SAV'), 'rb').read() == b'HELLO PI')

        s = fdir(r)
        check('DIR summary: 2 names, 62 free', s == (0, 2, 62, 0), str(s))
        # Exact AVBFILE.BAS reads. AVBRX only listens on USR0(0); USR0(1..) read the last
        # buffer. The 4727cb2 sample skipped USR0(0) after DIR and LOADS: leftover SAVE
        # 'NOTE' words (size 8, free 62) printed "8 NAMES, 62 FREE", then LOAD 'LEVEL'
        # left word 3 as -32768 and CHR$ of that raised FC ERROR IN 250.
        leftover_dir = (8, 62)  # USR0(1), USR0(2) from frame 16 SAVE of 'HELLO PI'
        check('DIR summary names is not the leftover SAVE size 8',
              (s[1], s[2]) != leftover_dir, str(s))
        lw = loadw(r, 'LEVEL')
        check("LOAD 'LEVEL' (AVBFILE line 220): 1 2 3 and past-end 8000",
              lw == (1, 2, 3, -32768), str(lw))
        # Simulate lines 230-250 if they skip USR0(0) and read the LOAD buffer:
        L = lw[1]
        chrs = [lw[j + 1] if (j + 1) < len(lw) else -32768 for j in range(1, L + 1)]
        check('a missed LOADS listen would CHR$ a word outside 0-255 (FC ERROR)',
              any(x < 0 or x > 255 for x in chrs), str(chrs))
        w1, w2 = fdir(r, 1), fdir(r, 2)
        n1, z1 = dir_name(w1); n2, z2 = dir_name(w2)
        check('DIR pages A-Z: LEVEL then NOTE', (n1, z1, n2, z2) == ('LEVEL', 6, 'NOTE', 8),
              f'{n1!r}/{z1} {n2!r}/{z2}')
        check('DIR 1 words include i, count, free, status 0',
              w1 is not None and w1[10] == 1 and w1[11] == 2 and w1[12] == 62 and w1[15] == 0, str(w1))
        w3 = fdir(r, 3)
        check('DIR 3 past the end: status 5', w3 is not None and w3[15] == 5 and w3[1] == 0, str(w3))

        # more names to exercise paging (sorted)
        for nm in ('C', 'A', 'B', 'Z9', 'M1'):
            save(r, nm, nm.encode())
        names = []
        summary = fdir(r)
        for i in range(1, summary[1] + 1):
            nm, sz = dir_name(fdir(r, i))
            names.append(nm)
        check('DIR 1..n is alphabetical', names == sorted(names) and names[0] == 'A' and names[-1] == 'Z9',
              str(names))
        check('DIR count matches the names we listed', summary[1] == 7, str(summary))

        # LOADS chunks of 14
        w = floads(r, 'NOTE')
        check('LOADS NOTE: status 0, length 8, HELLO PI',
              w is not None and w[0] == 0 and w[1] == 8 and
              bytes(w[2:10]) == b'HELLO PI', str(w))
        check('LOADS character words (USR0(2).. as AVBFILE line 250 CHR$) are 0-255',
              w is not None and w[1] == 8 and all(0 <= x <= 255 for x in w[2:2 + w[1]]), str(w))
        w = floads(r, 'NOTE', 6)
        check('LOADS NOTE,6: PI then zeros',
              w is not None and w[0] == 0 and w[1] == 8 and bytes(w[2:4]) == b'PI' and w[4] == 0, str(w))
        w = floads(r, 'NOTE', 8)
        check('LOADS at the end: length 8, no characters',
              w is not None and w[0] == 0 and w[1] == 8 and all(x == 0 for x in w[2:]), str(w))
        w = floads(r, 'MISSING')
        check('LOADS missing: status 5, length 0', w is not None and w[0] == 5 and w[1] == 0, str(w))

        # traversal / bad names
        for bad in ('', 'TOOLONGNM', '../X', 'A.B', 'A B', 'X/Y', 'NOTE.SAV'):
            d, k, ld = fdir(r, 1), fkill(r, bad), floads(r, bad)
            check(f'KILL bad name {bad!r}: status 1', k is not None and k[0] == 1, str(k))
            check(f'LOADS bad name {bad!r}: status 1', ld is not None and ld[0] == 1, str(ld))
            s = fsave16(r, bad, b'x')
            check(f'frame 29 SAVE bad name {bad!r}: status 1', s is not None and s[0] == 1, str(s))
        check('traversal did not leave the save folder',
              all(not name.startswith('.') and '/' not in name for name in os.listdir(save_dir)))

        # symlink is not listed and not followed
        os.symlink('/etc/hostname', os.path.join(save_dir, 'LINK.SAV'))
        listed = [dir_name(fdir(r, i))[0] for i in range(1, fdir(r)[1] + 1)]
        check('DIR skips a NAME.SAV symlink', 'LINK' not in listed, str(listed))
        w = floads(r, 'LINK')
        check('LOADS of a symlink: status 4, no host file bytes',
              w is not None and w[0] == 4 and all(x == 0 for x in w[2:]), str(w))
        os.unlink(os.path.join(save_dir, 'LINK.SAV'))

        # KILL
        before = fdir(r)[1]
        k = fkill(r, 'LEVEL')
        check('KILL LEVEL: status 0, one more name free', k is not None and k[0] == 0, str(k))
        check('LEVEL.SAV is gone', not os.path.exists(os.path.join(save_dir, 'LEVEL.SAV')))
        check('KILL drops the directory count by 1', fdir(r)[1] == before - 1, str(fdir(r)))
        k = fkill(r, 'LEVEL')
        check('KILL missing name: status 0', k is not None and k[0] == 0, str(k))

        # 4 KB via 16-bit offset SAVE (frame 16 cannot carry 4096 bytes)
        chunk = 200
        data = bytes((i * 17 + 3) & 0xFF for i in range(4096))
        s = fsave16(r, 'BIG', data[:chunk], 0)
        check('first 200 of 4096: ok', s is not None and s[0] == 0 and s[1] == 200, str(s))
        off = chunk
        while off < 4096:
            n = min(chunk, 4096 - off)
            s = fsave16(r, 'BIG', data[off:off + n], off)
            if s is None or s[0] != 0 or s[1] != off + n:
                check(f'chunk at {off}: ok', False, str(s)); break
            off += n
        else:
            check('4096-byte blob written in chunks: size 4096', s is not None and s[0] == 0 and s[1] == 4096, str(s))
        on_disk = open(os.path.join(save_dir, 'BIG.SAV'), 'rb').read()
        check('4096-byte file matches on disk', on_disk == data, f'len={len(on_disk)}')
        w = floads(r, 'BIG', 0)
        check('LOADS start of 4 KB: length 4096, first 14 bytes',
              w is not None and w[0] == 0 and w[1] == 4096 and bytes(w[2:]) == data[:14], str(w[:6]))
        w = floads(r, 'BIG', 4096 - 4)
        check('LOADS last 4 bytes of 4 KB, then zeros',
              w is not None and w[1] == 4096 and bytes(w[2:6]) == data[-4:] and w[6] == 0, str(w[1:8]))
        s = fsave16(r, 'BIG', b'\0', 4096)
        check('one byte at offset 4096: status 2 (too big)', s is not None and s[0] == 2, str(s))
        s = fsave16(r, 'TOOBIG', b'\1' * 200, 4090)
        check('offset 4090 + 200: status 2', s is not None and s[0] == 2, str(s))
        # frame 17 size byte saturates at 255 for a 4096-byte blob
        st = load(r, 'BIG', 8)
        check('frame 17 of a 4096-byte blob: size byte 255, first 8 data bytes',
              st == (0, 255, data[:8]), str(st))
        # frame 16 still cannot start a patch at off 256 (1-byte off); frame 29 can
        s = save(r, 'BIG', b'XY', off=200)
        check('frame 16 patch at off 200 still works', s is not None and s[0] == 0 and s[1] == 4096, str(s))

        # HISCORE.TXT is not a DIR entry
        open(os.path.join(save_dir, 'HISCORE.TXT'), 'w').write('# x\n')
        listed = [dir_name(fdir(r, i))[0] for i in range(1, fdir(r)[1] + 1)]
        check('DIR does not list HISCORE.TXT', 'HISCORE' not in listed, str(listed))

        # BASIC text: SAVE 'NAME','text', DIR, LOADS, KILL (after locking BASIC 600)
        r.w(bytes([0x0A])); r.wait_log('AUTO (stop-all)')
        for _ in range(3): r.w(b'\xff\x00\x00'); time.sleep(0.004)
        r.wait_log('link: BASIC 600'); r.w(b'ASIC MODE\r'); r.wait_log('link: BASIC MODE at 600'); r.read(0.3)
        r.w(b"SAVE 'MEMO','HELLO PI'\r"); rep = r.read(1.0)
        check("BASIC SAVE 'MEMO','HELLO PI': FF + frame 16 ok",
              rep.startswith(b'\xff') and len(rep) >= 12 and rep[3] == 0x16 and rep[4:6] == b'\x00\x00',
              rep.hex())
        r.w(b"LOADS 'MEMO'\r"); rep = r.read(1.0)
        want = [0, 8] + list(b'HELLO PI') + [0] * 6
        check("BASIC LOADS 'MEMO': FF + frame 29 status 0 length 8 HELLO PI",
              rep == b'\xff' + frame(0x29, *sum(([x >> 8, x & 0xFF] for x in want), [])),
              rep.hex())
        r.w(b"DIR 1\r"); rep = r.read(1.0)
        check('BASIC DIR 1: FF + 32-byte frame 29',
              rep.startswith(b'\xff\x7e\x20\x29') and len(rep) == 1 + 4 + 32, f'len={len(rep)} {rep[:8].hex()}')
        r.w(b"KILL 'MEMO'\r"); rep = r.read(1.0)
        check("BASIC KILL 'MEMO': FF + frame 29 status 0",
              rep.startswith(b'\xff') and len(rep) >= 12 and rep[3] == 0x29 and rep[4:6] == b'\x00\x00',
              rep.hex())
        check('MEMO.SAV deleted by BASIC KILL', not os.path.exists(os.path.join(save_dir, 'MEMO.SAV')))
    finally:
        r.stop()
        if FAILS and os.environ.get('AVB_TEST_SHOWLOG'):
            print(r.log()[-8000:])

    r = Run(bin_, ['-W', '100', '-I', '3'],
            {'AVB_SAVE_DIR': save_dir, 'AVB_GAMES_DIR': games_dir, 'AVB_TTS': 'off'})
    try:
        save(r, 'SHARED', b'shared')
        x = ask(r, 0x1C, *b'CAB')
        check('GAME CAB ok', x and x[2] == 0x1C and x[4] == 0, x.hex() if x else 'none')
        save(r, 'INGAME', b'ingame')
        names = [dir_name(fdir(r, i))[0] for i in range(1, (fdir(r) or (0, 0))[1] + 1)]
        check("DIR after GAME 'CAB' sees INGAME, not SHARED", names == ['INGAME'], str(names))
        check('game file is under games/CAB',
              os.path.exists(os.path.join(games_dir, 'CAB', 'INGAME.SAV')) and
              open(os.path.join(games_dir, 'CAB', 'INGAME.SAV'), 'rb').read() == b'ingame')
        x = ask(r, 0x1C)  # back to default
        names = [dir_name(fdir(r, i))[0] for i in range(1, fdir(r)[1] + 1)]
        check('DIR of the default folder still has SHARED and not the game NOTE',
              'SHARED' in names and 'INGAME' not in names, str(names))
    finally:
        r.stop()
    shutil.rmtree(sd, ignore_errors=True)

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd')); a = ap.parse_args()
    tests(a.bin)
    print('FAILED: ' + ', '.join(FAILS) if FAILS else 'all file-cabinet tests passed')
    sys.exit(1 if FAILS else 0)

if __name__ == '__main__':
    main()

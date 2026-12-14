#!/usr/bin/env python3
"""test_hiscore.py - REV-8 per-game folders (GAME, frame 1C) and high-score tables (HISCORE, frame 1D),
CAPS3 (frame 1E), through the real avbangerd (silent). GPL-2.0-or-later.

Private daemons (ALSA null, never played) on a pseudo-terminal, as test_save_say.py. The default save
folder and the games folder are temp folders (AVB_SAVE_DIR, AVB_GAMES_DIR).

  python3 tools/test_hiscore.py [--bin ./avbangerd]
"""
import argparse, os, shutil, struct, sys, tempfile, time
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from test_basic_daemon import Run, frame, check, FAILS
from test_save_say import ask, save, loadw, caps2

def caps3(r):
    x = ask(r, 0x1E); return x[3] << 8 | x[4] if len(x) == 6 and x[2] == 0x1E else -1
def game(r, name=''):
    x = ask(r, 0x1C, *name.encode('latin1'))
    return struct.unpack('>hhhh', x[3:11]) if len(x) == 12 and x[2] == 0x1C else None
def hs_add(r, name, score):
    x = ask(r, 0x1D, 1, *struct.pack('>I', score), *name.encode('latin1'))
    return struct.unpack('>hhhh', x[3:11]) if len(x) == 12 and x[2] == 0x1D else None
def hs_get(r, i):
    x = ask(r, 0x1D, 0, i)
    if len(x) != 36 or x[2] != 0x1D: return None
    w = struct.unpack('>16h', x[3:35])
    return w[0] * 10000 + w[1], ''.join(chr(c) for c in w[3:3 + w[2]]), w[13], w[14], w[15], w
def hs_clear(r):
    x = ask(r, 0x1D, 2)
    return struct.unpack('>hhhh', x[3:11]) if len(x) == 12 and x[2] == 0x1D else None
def table(path):
    return [l for l in open(path).read().splitlines() if not l.startswith('#')]

def tests(bin_):
    sd = tempfile.mkdtemp(prefix='avbhs-')
    SAVE, GAMES = os.path.join(sd, 'save'), os.path.join(sd, 'games')
    env = {'AVB_SAVE_DIR': SAVE, 'AVB_GAMES_DIR': GAMES, 'AVB_TTS': 'off'}
    r = Run(bin_, ['-W', '100', '-I', '3'], env)
    try:
        check('CAPS3 frame 1E has bit 0001 (GAME / HISCORE)', caps3(r) >= 0 and caps3(r) & 0x0001, f'0x{caps3(r):04X}')
        c = caps2(r); check('CAPS2 unchanged (has 1000)', c >= 0 and c & 0x1000, f'0x{c:04X}')
        check('log names the game folders', r.wait_log(f'game folders {GAMES}/NAME'))
        # no game: the default folder, as REV-6
        check('SAVE with no game -> save/OLD.SAV', save(r, 'OLD', b'\0\7') == (0, 2, 63) and os.path.exists(os.path.join(SAVE, 'OLD.SAV')))
        g = game(r, 'CoCoWar'); check("GAME 'CoCoWar': ok, 0 names, 64 free, 0 scores", g == (0, 0, 64, 0), str(g))
        check('GAME makes no folder by itself', not os.path.exists(GAMES))
        check('LOAD of the REV-6 name in the game: not there (8000)', loadw(r, 'OLD') == (-32768,) * 4)
        check('SAVE in the game -> games/COCOWAR/LEVEL.SAV', save(r, 'LEVEL', b'\0\5') == (0, 2, 63) and
              open(os.path.join(GAMES, 'COCOWAR', 'LEVEL.SAV'), 'rb').read() == b'\0\5')
        check('log: GAME COCOWAR', r.wait_log(f'GAME: COCOWAR (folder {GAMES}/COCOWAR)'))
        check('default folder untouched', sorted(os.listdir(SAVE)) == ['OLD.SAV'])
        # high scores
        check('empty table: entry 1 = status 5, 0 entries', (lambda e: e and e[0] == 0 and e[1] == '' and e[3] == 0 and e[4] == 5)(hs_get(r, 1)))
        a = hs_add(r, 'ALEX', 1500); check("add ALEX 1500: place 1 of 1", a == (1, 1, 0, 0), str(a))
        a = hs_add(r, 'AAA', 2500); check("add AAA 2500: place 1 of 2", a == (1, 2, 0, 0), str(a))
        a = hs_add(r, 'BOB', 1500); check("add BOB 1500 (tie): place 3, under the older ALEX", a == (3, 3, 0, 0), str(a))
        a = hs_add(r, '  Zed Two  ', 99999999); check("name trimmed, top score 99999999: place 1", a == (1, 4, 0, 0), str(a))
        e = hs_get(r, 1); check("entry 1: 99999999 'Zed Two' (9999,9999 words)", e and e[:5] == (99999999, 'Zed Two', 1, 4, 0) and e[5][0] == 9999 and e[5][1] == 9999, str(e))
        e = hs_get(r, 3); check("entry 3: 1500 ALEX", e and e[:5] == (1500, 'ALEX', 3, 4, 0) and e[5][7:13] == (0,) * 6, str(e))
        e = hs_get(r, 5); check("entry 5: none (status 5)", e and e[:5] == (0, '', 5, 4, 5), str(e))
        e = hs_get(r, 11); check("entry 11: none (status 5)", e and e[4] == 5, str(e))
        path = os.path.join(GAMES, 'COCOWAR', 'HISCORE.TXT')
        check('HISCORE.TXT in the game folder, readable', table(path) == ['99999999 Zed Two', '2500 AAA', '1500 ALEX', '1500 BOB'], str(table(path)))
        a = hs_add(r, 'ABCDEFGHIJKLMN', 7); check('long name: cut to 10, place 5', a == (5, 5, 0, 0) and hs_get(r, 5)[1] == 'ABCDEFGHIJ', str(a))
        check('bad score 100000000: status 2', hs_add(r, 'X', 100000000) == (0, 5, 2, 0), str(hs_add(r, 'X', 100000000)))
        check('empty name: status 1', hs_add(r, '', 5) == (0, 5, 1, 0))
        check('spaces-only name: status 1', hs_add(r, '   ', 5) == (0, 5, 1, 0))
        check('control character: status 1', hs_add(r, 'A\x01', 5) == (0, 5, 1, 0))
        for k in range(6): hs_add(r, f'P{k}', 100 + k)
        check('table keeps 10', len(table(path)) == 10)
        a = hs_add(r, 'LOW', 1); check('a score below all 10: place 0, nothing written', a == (0, 10, 0, 0) and 'LOW' not in open(path).read(), str(a))
        check('the 11th entry drops the lowest (ABCDEFGHIJ 7)', 'ABCDEFGHIJ' not in open(path).read())
        a = hs_add(r, 'MID', 2000); check('a score in the middle of a full table: place 3, still 10', a == (3, 10, 0, 0) and len(table(path)) == 10 and table(path)[-1] == '101 P1', str(table(path)))
        check("GAME 'COCOWAR' info: 1 name, 63 free, 10 scores", game(r, 'COCOWAR') == (0, 1, 63, 10))
        # another game has its own table and saves
        g = game(r, 'ZAXXON'); check("GAME 'ZAXXON': 0 names, 0 scores", g == (0, 0, 64, 0), str(g))
        check('ZAXXON table empty', hs_get(r, 1)[3] == 0)
        hs_add(r, 'GH', 42); check('ZAXXON score in its own folder', table(os.path.join(GAMES, 'ZAXXON', 'HISCORE.TXT')) == ['42 GH'])
        check('COCOWAR table untouched', len(table(path)) == 10)
        # bad game names: status 1, game unchanged; never outside the games folder
        for bad in ('../X', 'A.B', 'TOOLONGNM', 'A/B', '..', 'A B'):
            g = game(r, bad); check(f'bad game name {bad!r}: status 1', g is not None and g[0] == 1, str(g))
        check('still ZAXXON after bad names', hs_get(r, 1)[1] == 'GH')
        check('nothing made outside the two folders', sorted(os.listdir(sd)) == ['games', 'save'] and sorted(os.listdir(GAMES)) == ['COCOWAR', 'ZAXXON'])
        # a symlinked game folder is refused
        os.symlink(SAVE, os.path.join(GAMES, 'LINKED'))
        game(r, 'LINKED')
        s = save(r, 'X', b'\1'); check('a symlinked game folder: SAVE status 4', s is not None and s[0] == 4, str(s))
        a = hs_add(r, 'X', 5); check('a symlinked game folder: HISCORE status 4', a is not None and a[2] == 4, str(a))
        check('nothing written through the symlink', sorted(os.listdir(SAVE)) == ['OLD.SAV'])
        os.unlink(os.path.join(GAMES, 'LINKED'))
        # back to the default
        g = game(r); check('GAME with no name: back to the default folder (1 name there)', g == (0, 1, 63, 0), str(g))
        check('LOADW OLD works again', loadw(r, 'OLD') == (7, -32768, -32768, -32768))
        a = hs_add(r, 'NOGAME', 9); check('HISCORE with no game: save/HISCORE.TXT', a == (1, 1, 0, 0) and table(os.path.join(SAVE, 'HISCORE.TXT')) == ['9 NOGAME'])
        check('clear: status 0, table gone', hs_clear(r) == (0, 0, 0, 0) and not os.path.exists(os.path.join(SAVE, 'HISCORE.TXT')))
        check('clear again (no table): ok', hs_clear(r) == (0, 0, 0, 0))
        # a hand-edited table is read sensibly
        game(r, 'EDITED'); os.makedirs(os.path.join(GAMES, 'EDITED'))
        open(os.path.join(GAMES, 'EDITED', 'HISCORE.TXT'), 'w').write('# mine\n10 LOW\nrubbish\n500 HIGH\r\n123456789012 HUGE\n77 \n300 MID\n')
        check('hand-edited table: sorted, bad lines skipped', [hs_get(r, i)[:2] for i in (1, 2, 3)] == [(500, 'HIGH'), (300, 'MID'), (10, 'LOW')] and hs_get(r, 1)[3] == 3)
        a = hs_add(r, 'NEW', 400); check('adding rewrites it cleanly', a == (2, 4, 0, 0) and table(os.path.join(GAMES, 'EDITED', 'HISCORE.TXT')) == ['500 HIGH', '400 NEW', '300 MID', '10 LOW'])
        check('no temp files left', not [f for d in (SAVE, *[os.path.join(GAMES, g) for g in os.listdir(GAMES)]) for f in os.listdir(d) if 'TMP' in f])
        # BASIC: GAME / GM, HISCORE / HS answers the AVBRX way (FF + frame)
        r.w(bytes([0x0A])); r.wait_log('AUTO (stop-all)')
        for _ in range(3): r.w(b'\xff\x00\x00'); time.sleep(0.004)
        r.wait_log('link: BASIC 600'); r.w(b'ASIC MODE\r'); r.wait_log('link: BASIC MODE at 600'); r.read(0.3)
        r.w(b"GAME 'cocowar'\r"); rep = r.read(1.0)
        check("BASIC GAME 'cocowar': FF + frame 1C 0 1 63 10", rep == b'\xff' + frame(0x1C, *struct.pack('>hhhh', 0, 1, 63, 10)), rep.hex())
        r.w(b"HS 'Test H', 1234 \r"); rep = r.read(1.0)
        check("BASIC HS 'Test H', 1234: place 6 of 10", rep == b'\xff' + frame(0x1D, *struct.pack('>hhhh', 6, 10, 0, 0)), rep.hex())
        r.w(b"HISCORE 6\r"); rep = r.read(1.0)
        want = [0, 1234, 6] + [ord(c) for c in 'Test H'] + [0] * 4 + [6, 10, 0]
        check("BASIC HISCORE 6: 16 words 0 1234 6 'Test H' 6 10 0", rep == b'\xff' + frame(0x1D, *struct.pack('>16h', *want)), rep.hex())
        r.w(b"HS 1\r"); rep = r.read(1.0)
        check("BASIC HS 1: 99999999 = 9999,9999 'Zed Two'", len(rep) == 37 and struct.unpack('>3h', rep[4:10]) == (9999, 9999, 7), rep.hex())
        r.w(b"GM 'ZAXXON':HS 1\r"); rep = r.read(1.0)
        check("BASIC GM + HS on one line: the last answer (ZAXXON entry 1, GH 42)", len(rep) == 37 and struct.unpack('>5h', rep[4:14]) == (0, 42, 2, 71, 72), rep.hex())
        for bad in (b"HS 0", b"HS 11", b"HS 'X',-5", b"HS 'X',100000000", b"HS ''", b"HS '   ',5", b"HS 'X'", b"HS 1,2", b"GAME 'A.B'", b"GAME 'TOOLONGNM'", b"GAME X"):
            r.w(bad + b'\r'); rep = r.read(0.5)
            check(f"BASIC {bad.decode()}: not sent (no answer)", rep == b'', rep.hex())
        r.w(b"HISCORE CLEAR\r"); rep = r.read(1.0)
        check("BASIC HISCORE CLEAR: 0 0 0 0, ZAXXON table gone", rep == b'\xff' + frame(0x1D, *struct.pack('>hhhh', 0, 0, 0, 0), ) and not os.path.exists(os.path.join(GAMES, 'ZAXXON', 'HISCORE.TXT')), rep.hex())
        r.w(b"GAME\r"); rep = r.read(1.0)
        check("BASIC GAME (no name): back to the default folder", rep == b'\xff' + frame(0x1C, *struct.pack('>hhhh', 0, 1, 63, 0)), rep.hex())
        # 9600
        r.w(b'\xff\x00\x00'); r.wait_log('ML hello')
        n0 = r.log().count('AUTO (stop-all)'); r.w(bytes([0x0A])); r.wait_log('AUTO (stop-all)', n=n0 + 1); time.sleep(0.2)
        r.w(b'\x80\xff\x00\x00\xf8'); check('9600 burst -> BASIC 9600', r.wait_log('link: BASIC 9600'))
        r.w(b'FX 1\r'); time.sleep(0.3); r.read(0.3)
        r.w(b"GM 'COCOWAR':HS 'AB', 5000\r"); rep = r.read(1.0)
        check("BASIC 9600 GM + HS 'AB',5000: place 2 of 10", rep == b'\xff' + frame(0x1D, *struct.pack('>hhhh', 2, 10, 0, 0)), rep.hex())
        r.w(b"HS 2\r"); rep = r.read(1.0)
        check("BASIC 9600 HS 2: 5000 AB", len(rep) == 37 and struct.unpack('>5h', rep[4:14]) == (0, 5000, 2, 65, 66), rep.hex())
    finally:
        r.stop()
    # a restart forgets the game (default folder) but keeps the tables
    r = Run(bin_, [], env)
    try:
        check('after a restart: no game (default folder)', game(r) == (0, 1, 63, 0))
        game(r, 'COCOWAR'); e = hs_get(r, 2)
        check('after a restart the COCOWAR table is still there', e and e[:2] == (5000, 'AB') and e[3] == 10, str(e))
    finally:
        r.stop()
    # too many game folders: status 3
    for k in range(256 - len(os.listdir(GAMES))): os.makedirs(os.path.join(GAMES, f'G{k}'))
    r = Run(bin_, [], env)
    try:
        game(r, 'ONEMORE')
        s = save(r, 'X', b'\1'); check('257th game folder: SAVE status 3 (full)', s is not None and s[0] == 3, str(s))
        a = hs_add(r, 'X', 1); check('257th game folder: HISCORE status 3', a is not None and a[2] == 3, str(a))
        game(r, 'COCOWAR'); check('an existing game still saves', save(r, 'X', b'\1')[0] == 0)
    finally:
        r.stop()
    shutil.rmtree(sd, ignore_errors=True)

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--bin', default=os.path.join(ROOT, 'avbangerd')); a = ap.parse_args()
    tests(a.bin)
    print('FAILED: ' + ', '.join(FAILS) if FAILS else 'ALL PASS')
    sys.exit(1 if FAILS else 0)

if __name__ == '__main__':
    main()

#!/usr/bin/env python3
"""mkbasdsk.py - tokenize Color/Extended/Disk BASIC text and write a 35-track DECB .DSK.
GPL-2.0-or-later. No ROM code or data: the keyword tables are the published token numbers.

  python3 mkbasdsk.py OUT.DSK FILE.BAS [FILE2.BAS ...]      (names on disk: FILE.BAS)
  python3 mkbasdsk.py --selftest
"""
import os, sys

CMDS = ['FOR', 'GO', 'REM', "'", 'ELSE', 'IF', 'DATA', 'PRINT', 'ON', 'INPUT', 'END', 'NEXT', 'DIM', 'READ', 'RUN',
        'RESTORE', 'RETURN', 'STOP', 'POKE', 'CONT', 'LIST', 'CLEAR', 'NEW', 'CLOAD', 'CSAVE', 'OPEN', 'CLOSE', 'LLIST',
        'SET', 'RESET', 'CLS', 'MOTOR', 'SOUND', 'AUDIO', 'EXEC', 'SKIPF', 'TAB(', 'TO', 'SUB', 'THEN', 'NOT', 'STEP',
        'OFF', '+', '-', '*', '/', '^', 'AND', 'OR', '>', '=', '<',
        # Extended Color BASIC
        'DEL', 'EDIT', 'TRON', 'TROFF', 'DEF', 'LET', 'LINE', 'PCLS', 'PSET', 'PRESET', 'SCREEN', 'PCLEAR', 'COLOR',
        'CIRCLE', 'PAINT', 'GET', 'PUT', 'DRAW', 'PCOPY', 'PMODE', 'PLAY', 'DLOAD', 'RENUM', 'FN', 'USING',
        # Disk Extended Color BASIC
        'DIR', 'DRIVE', 'FIELD', 'FILES', 'KILL', 'LOAD', 'LSET', 'MERGE', 'RENAME', 'RSET', 'SAVE', 'WRITE', 'VERIFY',
        'UNLOAD', 'DSKINI', 'BACKUP', 'COPY', 'DSKI$', 'DSKO$', 'DOS']
FUNCS = ['SGN', 'INT', 'ABS', 'USR', 'RND', 'SIN', 'PEEK', 'LEN', 'STR$', 'VAL', 'ASC', 'CHR$', 'EOF', 'JOYSTK',
         'LEFT$', 'RIGHT$', 'MID$', 'POINT', 'INKEY$', 'MEM',
         'ATN', 'COS', 'TAN', 'EXP', 'FIX', 'LOG', 'POS', 'SQR', 'HEX$', 'VARPTR', 'INSTR', 'TIMER', 'PPOINT', 'STRING$',
         'CVN', 'FREE', 'LOC', 'LOF', 'MKN$', 'AS']
TABLE = sorted([(k, bytes([0x80 + i])) for i, k in enumerate(CMDS)] + [(k, bytes([0xFF, 0x80 + i])) for i, k in enumerate(FUNCS)],
               key=lambda kv: -len(kv[0]))

def tokenize_line(text):
    out = bytearray(); i = 0; quote = False; rem = False; data = False
    while i < len(text):
        c = text[i]
        if rem: out += c.encode('latin1'); i += 1; continue
        if quote:
            out += c.encode('latin1'); i += 1
            if c == '"': quote = False
            continue
        if data:
            if c == ':': data = False
            elif c == '"': quote = True
            out += c.encode('latin1'); i += 1; continue
        if c == '"': quote = True; out += b'"'; i += 1; continue
        for k, tok in TABLE:
            if text.startswith(k, i):
                if k == "'": out += b':\x83'; rem = True          # ' and ELSE are stored after a ':'
                elif k == 'ELSE': out += b':\x84'
                else: out += tok
                if k == 'REM': rem = True
                if k == 'DATA': data = True
                i += len(k); break
        else:
            out += c.encode('latin1'); i += 1
    return bytes(out)

def tokenize(src, base=0x2601):
    lines = []
    for raw in src.splitlines():
        raw = raw.rstrip()
        if not raw.strip(): continue
        n, _, rest = raw.lstrip().partition(' ')
        lines.append((int(n), tokenize_line(rest.lstrip() if rest.startswith(' ') else rest)))
    prog = bytearray(); addr = base
    for n, body in lines:
        nxt = addr + 4 + len(body) + 1
        prog += nxt.to_bytes(2, 'big') + n.to_bytes(2, 'big') + body + b'\x00'; addr = nxt
    prog += b'\x00\x00'
    return bytes(prog)

def basic_file(src):
    p = tokenize(src)
    return b'\xff' + len(p).to_bytes(2, 'big') + p

def dsk(files):
    """files: list of (name8, ext3, type, asciiflag, data) -> 161280-byte DECB disk"""
    img = bytearray(b'\xff' * (35 * 18 * 256))
    def sec(t, s): return (t * 18 + s - 1) * 256
    fat = bytearray(b'\xff' * 68); dirent = bytearray(b'\xff' * (9 * 256)); di = 0
    gran_order = [g for g in range(34, 68)] + [g for g in range(33, -1, -1)]
    free = list(gran_order)
    for name, ext, ftype, asc, data in files:
        nsec = max(1, (len(data) + 255) // 256); grans = []
        for k in range(0, nsec, 9): grans.append(free.pop(0))
        for j, g in enumerate(grans):
            t = g // 2; t += 1 if t >= 17 else 0; s0 = (g % 2) * 9 + 1
            chunk = data[j * 9 * 256:(j + 1) * 9 * 256]
            for k in range(0, len(chunk), 256):
                o = sec(t, s0 + k // 256); blk = chunk[k:k + 256]; img[o:o + len(blk)] = blk
            fat[g] = grans[j + 1] if j + 1 < len(grans) else 0xC0 + ((nsec - 1) % 9) + 1
        last = len(data) % 256 or 256
        e = name.ljust(8).encode() + ext.ljust(3).encode() + bytes([ftype, asc, grans[0]]) + last.to_bytes(2, 'big') + bytes(16)
        dirent[di * 32:di * 32 + 32] = e; di += 1
    img[sec(17, 2):sec(17, 2) + 256] = fat + bytes(256 - 68)
    img[sec(17, 3):sec(17, 3) + 9 * 256] = dirent
    return bytes(img)

def read_dsk(img):
    """-> {NAME.EXT: (type, asc, data)}"""
    def sec(t, s): o = (t * 18 + s - 1) * 256; return img[o:o + 256]
    fat = sec(17, 2)[:68]; out = {}
    for s in range(3, 12):
        b = sec(17, s)
        for i in range(0, 256, 32):
            e = b[i:i + 32]
            if e[0] == 0xFF: return out
            if e[0] == 0: continue
            g = e[13]; last = e[14] * 256 + e[15]; data = b''
            while True:
                t = g // 2; t += 1 if t >= 17 else 0; s0 = (g % 2) * 9 + 1; n = fat[g]
                if n >= 0xC0:
                    k = n & 0x3F; data += b''.join(sec(t, s0 + j) for j in range(k - 1)) + sec(t, s0 + k - 1)[:last]; break
                data += b''.join(sec(t, s0 + j) for j in range(9)); g = n
            out[e[:8].decode().strip() + '.' + e[8:11].decode().strip()] = (e[11], e[12], data)
    return out

def selftest():
    here = os.path.dirname(os.path.abspath(__file__)); ok = True
    t = tokenize_line('PRINT #-2,"S";K$:IF K$="" THEN 110')
    want = bytes([0x87]) + b' #' + bytes([0xAC]) + b'2,"S";K$:' + bytes([0x85]) + b' K$' + bytes([0xB3]) + b'"" ' + bytes([0xA7]) + b' 110'
    print('PASS' if t == want else 'FAIL', ' tokenize PRINT #-2 / IF THEN', t.hex()); ok &= t == want
    t = tokenize_line('X=INKEY$:GOTO 10:REM PRINT IS NOT A TOKEN HERE')
    want = b'X' + bytes([0xB3, 0xFF, 0x92]) + b':' + bytes([0x81, 0xA5]) + b' 10:' + bytes([0x82]) + b' PRINT IS NOT A TOKEN HERE'
    print('PASS' if t == want else 'FAIL', ' tokenize INKEY$ / GOTO / REM', t.hex()); ok &= t == want
    src = '10 PRINT "HI"\n20 GOTO 10\n'
    img = dsk([('HI', 'BAS', 0, 0, basic_file(src))]); f = read_dsk(img)
    good = len(img) == 161280 and f['HI.BAS'][2] == basic_file(src)
    print('PASS' if good else 'FAIL', ' DSK round trip'); ok &= good
    big = bytes(range(256)) * 20                                   # 5120 bytes: 2 granules + partial
    f = read_dsk(dsk([('BIG', 'BIN', 2, 0, big)]))
    good = f['BIG.BIN'][2] == big
    print('PASS' if good else 'FAIL', ' DSK multi-granule round trip'); ok &= good
    ref = os.environ.get('BAUDTEST_DSK')                           # optional: a disk tokenized by other tools
    if ref and os.path.exists(ref):
        r = read_dsk(open(ref, 'rb').read()); name = next(iter(r))
        mine = basic_file(open(os.path.join(os.path.dirname(ref), name.replace('.BAS', '.BAS'))).read())
        good = r[name][2] == mine
        print('PASS' if good else 'FAIL', f' tokenizer matches {os.path.basename(ref)}'); ok &= good
    print('ALL PASS' if ok else 'SOME FAILED')
    return 0 if ok else 1

if __name__ == '__main__':
    if sys.argv[1:] == ['--selftest']: sys.exit(selftest())
    out = sys.argv[1]; files = []
    for p in sys.argv[2:]:
        n, e = os.path.splitext(os.path.basename(p).upper())
        files.append((n[:8], (e[1:] or 'BAS')[:3], 0, 0, basic_file(open(p).read())))
    open(out, 'wb').write(dsk(files))
    for n, e, *_ , d in files: print(f'{out}: {n}.{e} {len(d)} bytes')

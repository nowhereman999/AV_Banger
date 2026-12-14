#!/usr/bin/env python3
"""avbrx_data.py - put the current AVBRX helper (coco/basic/AVBRX.ASM) into BASIC programs as DATA lines.
GPL-2.0-or-later.

  python3 coco/avbrx_data.py [--lwasm PATH] [--check] FILE.BAS ...

Replaces the block that starts at line 1000 ("REM AVBRX ANSWER READER") up to the end of the AVBRX DATA
lines (1100 and up) with: 1000 REM, 1010 POKE loop, 1020 checksum test, 1030 RETURN, 1100.. DATA
(14 bytes a line). --check only reports whether each file already has the current bytes (exit 1 if not).
"""
import argparse, os, re, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from avbrxrom import assemble_helper

def block(b):
    out = ['1000 REM AVBRX ANSWER READER (GPL-2.0-OR-LATER, COCO/BASIC/AVBRX.ASM)',
           f'1010 S=0:FOR A=&H7E00 TO &H7E00+{len(b) - 1}:READ V:POKE A,V:S=S+V:NEXT',
           f'1020 IF S<>{sum(b)} THEN PRINT "AVBRX DATA ERROR":STOP',
           '1030 RETURN']
    for k in range(0, len(b), 14):
        out.append(f'{1100 + k // 14 * 10} DATA ' + ','.join(str(x) for x in b[k:k + 14]))
    return out

def data_of(lines):
    """bytes in the file's AVBRX DATA lines (line numbers 1100 and up)"""
    d = []
    for l in lines:
        m = re.match(r'(\d+) DATA (.*)', l)
        if m and int(m.group(1)) >= 1100: d += [int(x) for x in m.group(2).split(',')]
    return bytes(d)

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--lwasm', default=os.environ.get('LWASM', '/workspace/tools/bin/lwasm'))
    ap.add_argument('--check', action='store_true'); ap.add_argument('files', nargs='+'); a = ap.parse_args()
    b = assemble_helper(os.path.join(HERE, 'basic', 'AVBRX.ASM'), a.lwasm); bad = 0
    for f in a.files:
        lines = open(f).read().splitlines()
        if a.check:
            ok = data_of(lines) == b and block(b)[1] in lines and block(b)[2] in lines
            print(f"{'PASS' if ok else 'FAIL'}  {os.path.basename(f)} has the current AVBRX ({len(b)} bytes)"); bad += not ok
            continue
        keep = [l for l in lines if not (re.match(r'(\d+) ', l) and (1000 <= int(l.split()[0]) <= 1030 or
                                                                    (int(l.split()[0]) >= 1100 and ' DATA ' in l)))]
        open(f, 'w').write('\n'.join(keep + block(b)) + '\n')
        print(f'{f}: AVBRX {len(b)} bytes, sum {sum(b)}')
    return 1 if bad else 0

if __name__ == '__main__':
    sys.exit(main())

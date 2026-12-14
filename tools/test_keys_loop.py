#!/usr/bin/env python3
"""AVBKEYB type-loop structure and DSK membership (no XRoar).

The 15:45 EST lag was one KEY + MOUSE + FOR W=1 TO 200 per character (~510 ms).
The approved loop drains KEY immediately, polls MOUSE only when idle, and delays
FOR W=1 TO 40 only on the idle path so CoCo BREAK still works.
"""
import os, re, sys
sys.path.insert(0, os.path.abspath(os.path.join(os.path.dirname(__file__), '..', 'coco')))
from mkbasdsk import read_dsk, basic_file

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
BAS = os.path.join(ROOT, 'coco', 'basic', 'AVBKEYB.BAS')
DSK = os.path.join(ROOT, 'coco', 'AVBBASIC.DSK')
ok_all = True

def check(name, cond, detail=''):
    global ok_all
    if cond:
        print('  OK  ', name)
    else:
        ok_all = False
        print('  FAIL', name, detail)

text = open(BAS).read()
# Numbered lines only, keep the type-loop range 420-480.
loop = []
for raw in text.splitlines():
    m = re.match(r'^(\d+)\s*(.*)$', raw)
    if m and 420 <= int(m.group(1)) <= 480:
        loop.append((int(m.group(1)), m.group(2)))
body = '\n'.join(s for _, s in loop)

check('type loop starts at 420 with PRINT #-2,"KEY" and USR0(0) first',
      body.startswith('PRINT #-2,"KEY":K=USR0(0):N=USR0(1)'))
check('drain: non-zero K is printed and KEY is re-polled immediately (GOTO 420)',
      'IF K<>0 THEN PRINT CHR$(K);:GOTO 420' in body)
check('keyboard-only loop: no MOUSE poll (AVBMOUSE has its own program)',
      'PRINT #-2,"MOUSE"' not in body)
check('idle delay is FOR W=1 TO 40:NEXT:GOTO 420 (CoCo BREAK still seen)',
      'FOR W=1 TO 40:NEXT:GOTO 420' in body)
check('type loop no longer uses FOR W=1 TO 200 after every KEY',
      'FOR W=1 TO 200' not in body)
check('PAIR listen delay polls INKEY$ for S (skip) inside FOR W=1 TO 40 (not the type loop)',
      re.search(r'^200 FOR W=1 TO 40:A\$=INKEY\$:IF A\$="S"', text, re.M) is not None)
check('Y/N INKEY$ wait is unchanged (FOR I=1 TO 30 and inner FOR W=1 TO 40)',
      'FOR I=1 TO 30' in text and 'A$=INKEY$' in text
      and 'FOR W=1 TO 40:NEXT:NEXT' in text)
check('still 9600 poke + BASIC MODE on the first program line',
      'POKE 149,0:POKE 150,1:PRINT #-2,"BASIC MODE"' in text)

# DSK: 23 programs (AVBBANK 23rd), AVBKEYB 18th, tokenized bytes match the source.
dsk = read_dsk(open(DSK, 'rb').read())
names = list(dsk)
check('AVBBASIC.DSK is 161280 bytes', os.path.getsize(DSK) == 161280)
check('AVBBASIC.DSK has 23 programs', len(names) == 23, str(names))
check('AVBKEYB.BAS is the 18th program on the DSK',
      len(names) >= 18 and names[17] == 'AVBKEYB.BAS', str(names))
check('DSK AVBKEYB.BAS matches tokenized coco/basic/AVBKEYB.BAS',
      names[17] == 'AVBKEYB.BAS' and dsk['AVBKEYB.BAS'][2] == basic_file(text)
      if 'AVBKEYB.BAS' in dsk else False)

print('ALL PASS' if ok_all else 'SOME FAILED')
sys.exit(0 if ok_all else 1)

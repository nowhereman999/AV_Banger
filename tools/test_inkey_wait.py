#!/usr/bin/env python3
"""Check CoCo BASIC samples do not starve INKEY$ / BREAK with tight USR0 polls.

AVBRX (USR0(0)) masks interrupts while it listens (up to ~1.1 s). A loop that
does INKEY$ once and then immediately PRINT #-2,"PAIR":USR0(0) will miss a
tapped Y. Status-10 waits must poll INKEY$ with IRQs on for ~1 s (FOR I=1 TO 30
with an inner FOR W=1 TO 40) between PAIR polls. Tight REMOTE / KEY / JOY
polls need a FOR-W delay so BREAK still works.
"""
import os, re, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
BASIC = os.path.join(ROOT, 'coco', 'basic')
ok_all = True

def check(name, cond, detail=''):
    global ok_all
    if cond:
        print('  OK  ', name)
    else:
        ok_all = False
        print('  FAIL', name, detail)

def lines_of(name):
    text = open(os.path.join(BASIC, name)).read()
    out = []
    for raw in text.splitlines():
        m = re.match(r'^(\d+)\s*(.*)$', raw)
        if m:
            out.append((int(m.group(1)), m.group(2)))
    return out

def body(name):
    return '\n'.join(s for _, s in lines_of(name))

# --- status-10 Y/N in the three pairing demos ---
for prog in ('AVBREMOT.BAS', 'AVBKEYB.BAS', 'AVBMOUSE.BAS', 'AVBPAIR.BAS'):
    b = body(prog)
    check(f'{prog}: prompt says Y OR N ON THE COCO KEYBOARD',
          'Y OR N ON THE COCO KEYBOARD' in b, b[b.find('FOUND'):b.find('FOUND')+400] if 'FOUND' in b else 'no FOUND')
    check(f'{prog}: does not use the short "Y = PAIR    N = SKIP" prompt',
          'Y = PAIR    N = SKIP' not in b)
    # A FOR I=1 TO 30 loop around INKEY$ before the PAIR poll, with an inner delay.
    check(f'{prog}: INKEY$ is polled in FOR I=1 TO 30 (IRQs on ~1 s)',
          re.search(r'FOR I=1 TO 30', b) and 'A$=INKEY$' in b)
    check(f'{prog}: inner FOR W=1 TO 40 delay inside the INKEY$ loop',
          'FOR W=1 TO 40' in b)
    # Must not have the old 50-tick delay immediately followed by PAIR in the Y/N wait.
    check(f'{prog}: no FOR W=1 TO 50 immediately before PRINT #-2,"PAIR" in a 1-INKEY loop',
          'FOR W=1 TO 50:NEXT' not in b or 'FOR I=1 TO 30' in b)

# --- REMOTE / KEY / JOY poll loops leave IRQ time for BREAK ---
b = body('AVBREMOT.BAS')
check('AVBREMOT: empty REMOTE poll delays before looping (BREAK works)',
      'IF C=0 THEN FOR W=1 TO 200:NEXT:GOTO 410' in b, 'missing delay on C=0')
check('AVBREMOT: no catch-all STATUS;S (clear failure text instead)',
      'PRINT "STATUS";S' not in b, 'STATUS;S catch-all still present')
check('AVBREMOT: no DONE. on the exit line (failures must not look successful)',
      'PRINT "DONE.' not in b and 'DONE. PAIR' not in b, 'DONE. still printed at exit')
check('AVBREMOT: AVBRX no-answer is shown as NO PAIR ANSWER',
      'PRINT "NO PAIR ANSWER"' in b)
check('AVBREMOT: PAIR poll retries a few times on -32768 before NO PAIR ANSWER',
      'IF S=-32768 THEN GOSUB 250' in b
      and 'FOR Z=1 TO 4' in b
      and 'PRINT #-2,"PAIR":S=USR0(0)' in b[b.find('FOR Z=1 TO 4'):b.find('FOR Z=1 TO 4')+400],
      'missing retry GOSUB 250 / FOR Z=1 TO 4')
check('AVBREMOT: after retry GOSUB 250, GOTO 180 dispatches S (S=2 prints PAIRED)',
      'IF S=-32768 THEN GOSUB 250' in b
      and 'GOTO 180' in b
      and 'IF S=-32768 THEN PRINT "NO PAIR ANSWER"' in b,
      'retry must GOTO 180, not fall through to PAIR FAILED, STATUS')
check('AVBREMOT: after YES, REMOTE RC>0 is treated as paired',
      'IF RC>0 THEN PRINT "PAIRED"' in b and 'PRINT #-2,"REMOTE"' in b)
check('AVBREMOT: GOSUB 250 retries also poll REMOTE, and RC>0 returns as paired (S=2)',
      'FOR Z=1 TO 4' in b
      and 'PRINT #-2,"REMOTE":C=USR0(0):RC=USR0(3)' in b[b.find('FOR Z=1 TO 4'):b.find('FOR Z=1 TO 4')+500]
      and 'IF C<>-32768 AND RC>0 THEN S=2:RETURN' in b)
check('AVBREMOT: unexpected status is shown as PAIR FAILED, STATUS;S',
      'PRINT "PAIR FAILED, STATUS";S' in b)
check('AVBREMOT: PAIR YES checks the result before printing PAIRING...',
      'GOSUB 960' in b and 'IF S=9 THEN PRINT "PAIR FAILED"' in b)

b = body('AVBKEYB.BAS')
check('AVBKEYB: a non-zero KEY is printed and KEY is polled again immediately (drain, no delay)',
      'IF K<>0 THEN PRINT CHR$(K);:GOTO 420' in b, 'missing drain re-poll')
check('AVBKEYB: keyboard only (no MOUSE poll)', 'PRINT #-2,"MOUSE"' not in b)
check('AVBKEYB: idle KEY path delays FOR W=1 TO 40 so CoCo BREAK works',
      'FOR W=1 TO 40:NEXT:GOTO 420' in b, 'missing idle delay on KEY loop')
check('AVBKEYB: type loop does not delay FOR W=1 TO 200 after every KEY',
      'FOR W=1 TO 200:NEXT:GOTO 420' not in b)

b = body('AVBPAIR.BAS')
check('AVBPAIR: JOY 1 loop delays on idle and after a step (BREAK works)',
      'FOR W=1 TO 200:NEXT:GOTO 270' in b, 'missing JOY delay')

b = body('AVBJOY.BAS')
check('AVBJOY: idle stick poll delays so BREAK works',
      'IF DX=0 AND DY=0 THEN FOR W=1 TO 200:NEXT:GOTO 150' in b)

# --- other DSK programs: no INKEY$ immediately followed by USR0(0) on the same starvation pattern ---
# A one-shot INKEY$ then PRINT #-2 + USR0 in a tight GOTO back is the bug. Allow INKEY-only
# loops (IRQs on) and keepalive programs that already space out PRINT #-2.
starved = []
for name in sorted(os.listdir(BASIC)):
    if not name.endswith('.BAS'):
        continue
    ls = lines_of(name)
    stmts = []
    for num, stmt in ls:
        for part in re.split(r'\s*:\s*', stmt):
            stmts.append((num, part.strip()))
    for i, (num, st) in enumerate(stmts):
        if not re.search(r'INKEY\$', st):
            continue
        # look ahead a few statements for USR0(0) without a FOR I=1 TO 30 in between
        window = stmts[i:i+8]
        chunk = ' | '.join(s for _, s in window)
        if 'USR0(0)' in chunk and 'FOR I=1 TO 30' not in chunk and name not in (
                'AVBREMOT.BAS', 'AVBKEYB.BAS', 'AVBMOUSE.BAS', 'AVBPAIR.BAS'):
            # pairing demos are checked above (they have FOR I=1 TO 30)
            # Flag only if the INKEY result is tested and the next action is a PAIR/REMOTE/KEY poll
            if re.search(r'PRINT #-2,\s*"PAIR', chunk) or re.search(r'PRINT #-2,\s*"REMOTE', chunk):
                starved.append(f'{name}:{num} {chunk}')

check('no other DSK program has INKEY$ then a tight PAIR/REMOTE USR0 poll without a 1 s INKEY loop',
      not starved, str(starved))


for prog, start in (('AVBKEYB.BAS', 'PAIR KEYBOARD'), ('AVBMOUSE.BAS', 'PAIR MOUSE')):
    b = body(prog)
    check(f'{prog}: {start} is sent once, then bare PAIR polls retry with GOSUB 8000, NO PAIR ANSWER not STATUS -32768',
          f'PRINT #-2,"{start}":S=USR0(0)' in b and 'C$="PAIR":GOSUB 8000' in b
          and f'C$="{start}"' not in b
          and 'PRINT "NO PAIR ANSWER"' in b and 'PRINT "STATUS";S' not in b)
    check(f'{prog}: DONE. only when OK=1; forget hint has no Mac line',
          'IF OK=1 THEN PRINT "DONE."' in b and 'THE MAC' not in b.upper().replace('ON THE MAC IT LAST USED', ''))

b = body('AVBPAIR.BAS')
check('AVBPAIR: PAIR PAD is sent once, bare PAIR polls retry with GOSUB 8000, NO PAIR ANSWER not STATUS -32768',
      'PRINT #-2,"PAIR PAD":S=USR0(0)' in b and 'C$="PAIR":GOSUB 8000' in b and 'C$="PAIR PAD"' not in b
      and 'PRINT "NO PAIR ANSWER"' in b and 'PRINT "STATUS";S' not in b)
check('AVBPAIR: DONE. only when OK=1',
      'IF OK=1 THEN PRINT "DONE."' in b)

print('ALL PASS' if ok_all else 'SOME FAILED')
sys.exit(0 if ok_all else 1)

#!/usr/bin/env python3
"""Source checker for the public-image BASIC robustness pass.

Shared AVBRX retry (GOSUB 8000), cleanup (GOSUB 8100 / RESET + POKE 150,87),
honest NO ANSWER messages, DONE only on success, no machine-specific text,
and the AVBRX DATA block left unchanged. GPL-2.0-or-later.
"""
import os, re, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
BASIC = os.path.join(ROOT, 'coco', 'basic')
DSK = os.path.join(ROOT, 'coco', 'AVBBASIC.DSK')
ok_all = True

ORDER = [
    'AVBHELLO', 'AVBBASIC', 'AVBFAST3', 'AVBVIDEO', 'AVBSPRIT', 'AVBSCROL',
    'AVBPATH', 'AVBSOUND', 'AVBPAN', 'AVBMODEM', 'AVBCLOCK', 'AVBSAVE',
    'AVBHIT', 'AVBJOY', 'AVBFILE', 'AVBPAIR', 'AVBSAY', 'AVBKEYB', 'AVBMOUSE',
    'AVBREMOT', 'AVBPRN', 'AVBGET', 'AVBBANK',
]

def check(name, cond, detail=''):
    global ok_all
    if cond:
        print('  OK  ', name)
    else:
        ok_all = False
        print('  FAIL', name, detail)

def text_of(name):
    return open(os.path.join(BASIC, name + ('' if name.endswith('.BAS') else '.BAS'))).read()

def lines_of(name):
    out = []
    for raw in text_of(name).splitlines():
        m = re.match(r'^(\d+)\s*(.*)$', raw)
        if m:
            out.append((int(m.group(1)), m.group(2)))
    return out

AVBRX = [n for n in ORDER if n not in (
    'AVBHELLO', 'AVBBASIC', 'AVBFAST3', 'AVBVIDEO', 'AVBSPRIT', 'AVBSCROL',
    'AVBPATH', 'AVBSOUND', 'AVBPAN', 'AVBMODEM', 'AVBGET')]

# --- shared retry / cleanup ---
for n in AVBRX:
    t = text_of(n)
    check(f'{n}: shared retry GOSUB 8000 / FOR Z=1 TO 4 / PRINT #-2,C$:V=USR0(0)',
          'GOSUB 8000' in t and 'FOR Z=1 TO 4' in t
          and 'PRINT #-2,C$:V=USR0(0)' in t
          and 'IF V<>-32768 THEN RETURN' in t)
    check(f'{n}: cleanup GOSUB 8100 sends RESET and POKE 150,87',
          'GOSUB 8100' in t and 'PRINT #-2,"RESET"' in t and 'POKE 150,87' in t)

# AVBREMOT keeps its specialised REMOTE-then-PAIR retry
t = text_of('AVBREMOT')
check('AVBREMOT: GOSUB 250 still retries REMOTE then PAIR, RC>0 returns S=2',
      'IF S=-32768 THEN GOSUB 250' in t
      and 'PRINT #-2,"REMOTE":C=USR0(0):RC=USR0(3)' in t
      and 'IF C<>-32768 AND RC>0 THEN S=2:RETURN' in t)

# --- messages ---
for n in ('AVBKEYB', 'AVBMOUSE', 'AVBPAIR', 'AVBREMOT'):
    t = text_of(n)
    check(f'{n}: no catch-all PRINT "STATUS";S (would show -32768)',
          'PRINT "STATUS";S' not in t)
    check(f'{n}: timeout after retries is NO PAIR ANSWER',
          'PRINT "NO PAIR ANSWER"' in t)
    check(f'{n}: unexpected status is PAIR FAILED, STATUS;S',
          'PRINT "PAIR FAILED, STATUS";S' in t)

for n in ('AVBKEYB', 'AVBMOUSE'):
    t = text_of(n)
    check(f'{n}: DONE. only when OK=1 (success / typed session)',
          'IF OK=1 THEN PRINT "DONE."' in t and 'PRINT "DONE. PAIR' not in t)
    check(f'{n}: no machine-specific Mac re-pair line',
          'TO THE MAC' not in t.upper())

t = text_of('AVBPAIR')
check('AVBPAIR: DONE. only when OK=1',
      'IF OK=1 THEN PRINT "DONE."' in t and 'PRINT "DONE. PAIR' not in t)

t = text_of('AVBSAY')
# DONE is on the success path (line 290) and errors GOTO 400 which does not print DONE
check('AVBSAY: DONE. is only on the success path, not on the error GOTO 400',
      'PRINT "DONE.' in t
      and re.search(r'^\d+ PRINT "DONE\.', t, re.M)
      and '400 GOSUB 8100' in t)
# confirm 400 has no DONE
body400 = ''
for num, s in lines_of('AVBSAY'):
    if num == 400:
        body400 = s
        break
check('AVBSAY line 400 (error exit) does not print DONE',
      'DONE' not in body400, body400)

t = text_of('AVBPRN')
check('AVBPRN: generic share path, no 192.0.2.110',
      '192.168' not in t and 'AVBANGER/PRINT' in t)
check('AVBPRN: only says SAVED when status is 0',
      'IF Y<>0 THEN PRINT "PRINTER JOB NOT SAVED"' in t
      and 'SAVED AVBPRN.PDF' in t)
check('AVBPRN: restores 600 after the job',
      'GOSUB 8100' in t)

t = text_of('AVBCLOCK')
check('AVBCLOCK: retries CLOCK and restores 600 on success and on NO CLOCK',
      'C$="CLOCK":GOSUB 8000' in t and t.count('GOSUB 8100') >= 2)

t = text_of('AVBMODEM')
check('AVBMODEM: unknown speed prints UNKNOWN SPEED and POKE 150,87 (does not enter MODEM)',
      'PRINT "UNKNOWN SPEED":POKE 150,87:END' in t)
check('AVBMODEM: known speeds still include 300-115200',
      all(f'S={s}' in t or f'S={s} ' in t or f'OR S={s}' in t
          for s in (300, 600, 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200)))

# fire-and-forget 9600 demos send RESET and restore 600
for n, needle in (
    ('AVBVIDEO', 'PRINT #-2,"RESET":POKE 150,87'),
    ('AVBSPRIT', 'PRINT #-2,"RESET":POKE 150,87'),
    ('AVBSCROL', 'PRINT #-2,"RESET":POKE 150,87'),
    ('AVBPATH', 'PRINT #-2,"STOP PATH 0:STOP PATH 1:RESET":POKE 150,87'),
    ('AVBSOUND', 'PRINT #-2,"RESET":POKE 150,87'),
    ('AVBPAN', 'PRINT #-2,"RESET":POKE 150,87'),
    ('AVBGET', 'PRINT #-2,"RESET":POKE 150,87'),
    ('AVBBASIC', 'PRINT #-2,"STOP:RESET"'),
    ('AVBFAST3', 'PRINT #-2,"STOP:RESET"'),
    ('AVBHELLO', 'PRINT #-2,"STOP:RESET"'),
):
    check(f'{n}: leaves with RESET (or STOP:RESET)', needle in text_of(n))

# AVBVIDEO / AVBSPRIT / AVBGET: key wait after the last visible work and before RESET
def _is_work(name, s):
    if name == 'AVBVIDEO':
        return 'COMMIT' in s and 'PRINT #-2' in s
    if name == 'AVBSPRIT':
        return 'MOVE' in s and 'PRINT #-2' in s
    return s.startswith('PRINT "') and '#-2' not in s and 'PRESS A KEY' not in s

for name in ('AVBVIDEO', 'AVBSPRIT', 'AVBGET'):
    ls = lines_of(name)
    work = max(n for n, s in ls if _is_work(name, s))
    prompt = next(n for n, s in ls if 'PRINT "PRESS A KEY"' in s)
    wait = next(n for n, s in ls if 'INKEY$' in s)
    reset = next(n for n, s in ls if 'PRINT #-2' in s and 'RESET' in s)
    check(f'{name} waits for a key between the last visible work and RESET',
          work < prompt < wait < reset, f'{work} {prompt} {wait} {reset}')
    check(f'{name} prompt is not on the INKEY$ poll line',
          'INKEY$' not in next(s for n, s in ls if n == prompt)
          and next(s for n, s in ls if n == prompt).strip() == 'PRINT "PRESS A KEY"')
    check(f'{name} INKEY$ loop stays on its own line',
          next(s for n, s in ls if n == wait).replace(' ', '') == 'A$=INKEY$:IFA$=""THEN%d' % wait)

# no hardcoded local IP / Mac anywhere in the 22 programs
for n in ORDER:
    t = text_of(n)
    # AVBMOUSE's generic Magic Mouse tip says "ON THE MAC IT LAST USED" (not machine-specific)
    u = t.upper().replace('ON THE MAC IT LAST USED', '')
    check(f'{n}: no 192.0.2.110 and no "to the Mac"',
          '192.168' not in t and 'THE MAC' not in u)

# --- AVBRX DATA block is identical and untouched ---
mids = []
for n in AVBRX:
    mid = '\n'.join(s for num, s in lines_of(n) if 1000 <= num <= 1310)
    mids.append((n, mid))
check('every AVBRX program has the same 1000-1310 DATA block',
      len({m for _, m in mids}) == 1)
check('AVBRX checksum line is still 25083',
      'IF S<>25083 THEN PRINT "AVBRX DATA ERROR":STOP' in mids[0][1])
# 307 pokes: FOR A=&H7E00 TO &H7E00+306
check('AVBRX poke loop is still 307 bytes at &H7E00',
      'FOR A=&H7E00 TO &H7E00+306' in mids[0][1])

# first USR0 after PRINT #-2,C$ is USR0(0)
check('shared retry listens with USR0(0)',
      'PRINT #-2,C$:V=USR0(0)' in text_of('AVBCLOCK'))

# AVBBANK still skips 307 DATA values
t = text_of('AVBBANK')
check('AVBBANK: RESTORE still skips 307 AVBRX bytes, then plays live DATA',
      'RESTORE:FOR I=0 TO 306:READ V:NEXT' in t and 'DATA -1,""' in t)
check('AVBBANK: wakes the link after INPUT, quits with SOUNDFONT 0',
      'PRINT #-2,"BASIC MODE":REM WAKE THE LINK AFTER TYPING' in t
      and 'C$="SOUNDFONT 0"' in t)

# DSK, once rebuilt
if os.path.isfile(DSK):
    sys.path.insert(0, os.path.join(ROOT, 'coco'))
    from mkbasdsk import read_dsk, basic_file
    dsk = read_dsk(open(DSK, 'rb').read())
    names = list(dsk)
    check('AVBBASIC.DSK is 161280 bytes', os.path.getsize(DSK) == 161280)
    check('AVBBASIC.DSK has 23 programs in the published order',
          names == [n + '.BAS' for n in ORDER], str(names))
    for i, n in enumerate(ORDER):
        src = text_of(n)
        check(f'DSK {n}.BAS matches tokenized coco/basic/{n}.BAS',
              names[i] == n + '.BAS' and dsk[n + '.BAS'][2] == basic_file(src))

print('ALL PASS' if ok_all else 'SOME FAILED')
sys.exit(0 if ok_all else 1)

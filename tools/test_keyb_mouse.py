#!/usr/bin/env python3
"""Source checker for AVBKEYB / AVBMOUSE (the split of AVBKEYS) and the "start once, poll bare PAIR"
retry in AVBPAIR / AVBREMOT / AVBKEYB / AVBMOUSE, the 1 Dec 2026 MOUSE layout in AVBMOUSE, and the REV-21
pairing-speed changes (connected flag in word 3 instead of name matching, GOSUB 8000 listens twice before
resending, no PAIR 0 right before RESET in AVBKEYB / AVBMOUSE, shape-checked PAIR 0 / PAIR i elsewhere).
GPL-2.0-or-later. The XRoar scenarios live in tools/xroar_keyb_mouse.py (needs XRoar + ROMs)."""
import os, re, subprocess, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
BASIC = os.path.join(ROOT, 'coco', 'basic')
DSK = os.path.join(ROOT, 'coco', 'AVBBASIC.DSK')
sys.path.insert(0, os.path.join(ROOT, 'coco'))
from mkbasdsk import read_dsk, basic_file
ok_all = True

def check(name, cond, detail=''):
    global ok_all
    if cond: print('  OK  ', name)
    else: ok_all = False; print('  FAIL', name, detail)

def text(n): return open(os.path.join(BASIC, n + '.BAS')).read()
def nums(n): return [int(m.group(1)) for m in (re.match(r'^(\d+) ', l) for l in text(n).splitlines()) if m]

check('AVBKEYS.BAS is gone', not os.path.exists(os.path.join(BASIC, 'AVBKEYS.BAS')))

# --- start once, retry only bare PAIR ---
for n, start in (('AVBPAIR', 'PAIR PAD'), ('AVBREMOT', 'PAIR PAD'), ('AVBKEYB', 'PAIR KEYBOARD'), ('AVBMOUSE', 'PAIR MOUSE')):
    t = text(n)
    check(f'{n}: "{start}" is sent by one PRINT #-2 (not through the retry)',
          (t.count(f'PRINT #-2,"{start}":S=USR0(0):T=USR0(1)') == 1
           or t.count(f'PRINT #-2,"{start}":S=USR0(0):IF S=-32768 THEN S=USR0(0)') == 1) and f'C$="{start}"' not in t)
    check(f'{n}: a missing first answer retries with bare PAIR only',
          re.search(r'IF S=-32768 THEN C\$="PAIR":GOSUB 8000:S=V:T=USR0\(1\)', t) is not None)
    check(f'{n}: no PAIR KEYS / KEYBOARD / MOUSE / PAD inside any C$= assignment',
          not re.search(r'C\$="PAIR (KEYS|KEYBOARD|MOUSE|PAD)"', t))
    check(f'{n}: ends with GOSUB 8100 cleanup (RESET + POKE 150,87)',
          'GOSUB 8100' in t and 'PRINT #-2,"RESET"' in t and 'POKE 150,87' in t)
    check(f'{n}: line numbers are unique and increasing', nums(n) == sorted(set(nums(n))))
    check(f'{n}: REV-21 GOSUB 8000 listens again (8025) before it resends, no fixed wait',
          '8025 IF V=-32768 THEN V=USR0(0)' in t and not re.search(r'^8040 ', t, re.M))
    check(f'{n}: REV-21 no single-shot PAIR 0 / PAIR i (every list question goes through 8000)',
          'PRINT #-2,"PAIR 0"' not in t and 'PRINT #-2,"PAIR";I' not in t)

# --- AVBKEYB ---
t = text('AVBKEYB')
check('AVBKEYB: asks PAIR KEYBOARD (keyboard only, never PAIR KEYS)', 'PAIR KEYS' not in t and 'PAIR KEYBOARD' in t)
check('AVBKEYB: REV-21 already connected? word 3 bit 0 of MOUSE (any brand, no name matching)',
      '108 C$="MOUSE":GOSUB 8000:IF V<>-32768 AND (USR0(3) AND 1)<>0 THEN PRINT "KEYBOARD CONNECTED.":OK=1:GOTO 400' in t)
check('AVBKEYB: REV-21 the pairing loop checks bit 0 too (a paired keyboard that wakes up)',
      '207 C$="MOUSE":GOSUB 8000:IF V<>-32768 AND (USR0(3) AND 1)<>0' in t and '201 NEXT:GOTO 207' in t)
check('AVBKEYB: S on the CoCo keyboard skips pairing (generic names)', 'IF A$="S" OR A$="s" THEN 206' in t)
check('AVBKEYB: type loop drains KEY, no MOUSE poll, ESC (3) ends',
      'IF K<>0 THEN PRINT CHR$(K);:GOTO 420' in t and 'PRINT #-2,"MOUSE"' not in t and 'IF K=3 THEN' in t)
check('AVBKEYB: KEY -32768 retries then NO KEY ANSWER', 'C$="KEY":GOSUB 8000' in t and 'NO KEY ANSWER' in t)

# --- AVBMOUSE ---
t = text('AVBMOUSE')
check('AVBMOUSE: asks PAIR MOUSE (mouse only)', 'PAIR KEYS' not in t and 'PAIR KEYBOARD' not in t and 'PAIR MOUSE' in t)
check('AVBMOUSE: REV-21 already connected? word 3 bit 1 of MOUSE (any brand: MX Master 3 too)',
      '108 C$="MOUSE":GOSUB 8000:IF V<>-32768 AND (USR0(3) AND 2)<>0 THEN PRINT "MOUSE CONNECTED.":OK=1:GOTO 400' in t)
check('AVBMOUSE: REV-21 the pairing loop checks bit 1 too (a paired mouse that wakes up)',
      '207 C$="MOUSE":GOSUB 8000:IF V<>-32768 AND (USR0(3) AND 2)<>0' in t and '201 NEXT:GOTO 207' in t)
check('AVBMOUSE: starts with MOUSE 1 (recenter, reads 128,128) before the live display', t.find('C$="MOUSE 1":GOSUB 8000') > 0
      and t.find('C$="MOUSE 1":GOSUB 8000') < t.find('PRINT #-2,"MOUSE":X=USR0(0)'))
check('AVBMOUSE: new layout only (no MOUSE 0 / MOUSE 2 command, no old X/2 Y/4 pointer math)',
      'MOUSE 0' not in t and 'MOUSE 2' not in t and 'INT(Y/4)' not in t and 'INT(X/2)' not in t)
check('AVBMOUSE: live 0-255 X/Y/buttons line and + pointer at INT(X/8), INT(Y/16) on the 32x16 screen',
      'PRINT @0,"X";X;"Y";Y;"B";B' in t and 'P=INT(Y/16)*32+INT(X/8)' in t and 'POKE 1024+P,107' in t)
check('AVBMOUSE: pointer cell stays on screen for every 0-255 value (col 0-31, row 0-15, cell 0-511)',
      all(0 <= (y // 16) * 32 + x // 8 <= 511 for x in (0, 127, 128, 255) for y in (0, 127, 128, 255)) and 255 // 8 == 31 and 255 // 16 == 15)
check('AVBMOUSE: pointer cell is restored (PEEK/POKE old cell)', 'OC=PEEK(1024+P)' in t and 'POKE 1024+OP,OC' in t)
check('AVBMOUSE: Q on the CoCo keyboard ends (then DONE and cleanup)', 'IF A$="Q" OR A$="q" THEN CLS:PRINT "BYE":GOTO 700' in t)
check('AVBMOUSE: no KEY poll (mouse only)', 'PRINT #-2,"KEY"' not in t)
check('AVBMOUSE: MOUSE -32768 retries then NO MOUSE ANSWER', 'C$="MOUSE":GOSUB 8000' in t and 'NO MOUSE ANSWER' in t)
u = t.upper()
check('AVBMOUSE: generic Magic Mouse tips (Bluetooth off on the other computer, power switch, gestures)',
      'TURN BLUETOOTH OFF' in u and 'POWER SWITCH' in u and 'GESTURES' in u)
check('AVBMOUSE: no machine-specific text', '192.168' not in t and 'ALEX' not in u)

# --- both new programs run on any CoCo (no INSTR) and no longer match names (REV-21) ---
for n in ('AVBKEYB', 'AVBMOUSE'):
    t = text(n)
    check(f'{n}: no INSTR (Extended/CoCo 3 only) and no name matching (M1$/M2$, 2000-2360 gone)',
          'INSTR(' not in t and 'M1$' not in t and not re.search(r'^2[0-3]\d\d ', t, re.M))
    ex = t[t.find('\n700 '):t.find('\n800 ')]
    check(f'{n}: REV-21 exit: one cheap sync question (MOUSE through 8000), then RESET; no PAIR 0 before RESET',
          'PAIR 0' not in ex and ex.find('C$="MOUSE":GOSUB 8000') >= 0 and ex.find('C$="MOUSE":GOSUB 8000') < ex.find('GOSUB 8100'), ex)
for n, line in (('AVBPAIR', 410), ('AVBREMOT', 710)):
    t = text(n)
    check(f'{n}: REV-21 exit PAIR 0 through 8000 and only a 4-word answer counts (word 10 = 0)',
          f'{line} C$="PAIR 0":GOSUB 8000:R=V:N=USR0(1)' in t and 'IF R=0 AND USR0(10)=0 THEN PRINT N;"PAIRED DEVICE(S)"' in t)
t = text('AVBREMOT')
check('AVBREMOT: REV-21 pre-check PAIR 0 / PAIR i through 8000, entry i must carry word 10 = i',
      '2030 C$="PAIR 0":GOSUB 8000:R=V:N=USR0(1):IF USR0(10)<>0 THEN R=-1' in t
      and '2060 C$="PAIR"+MID$(STR$(I),2):GOSUB 8000' in t and 'IF USR0(10)<>I THEN ST=-1' in t)
check('AVBREMOT: list loop goes to the next entry (2110 -> 2060; 2050 I=1 looped for ever when the SHIELD was not first)',
      '2110 I=I+1:IF I<=N THEN 2060' in t)

# --- DSK ---
ORDER = ['AVBHELLO', 'AVBBASIC', 'AVBFAST3', 'AVBVIDEO', 'AVBSPRIT', 'AVBSCROL', 'AVBPATH', 'AVBSOUND', 'AVBPAN',
         'AVBMODEM', 'AVBCLOCK', 'AVBSAVE', 'AVBHIT', 'AVBJOY', 'AVBFILE', 'AVBPAIR', 'AVBSAY', 'AVBKEYB', 'AVBMOUSE',
         'AVBREMOT', 'AVBPRN', 'AVBGET', 'AVBBANK']
dsk = read_dsk(open(DSK, 'rb').read()); names = list(dsk)
check('DSK is 161280 bytes', os.path.getsize(DSK) == 161280)
check('DSK has 23 programs in order (18 AVBKEYB, 19 AVBMOUSE, 20 AVBREMOT, 21 AVBPRN, 22 AVBGET, 23 AVBBANK)',
      names == [n + '.BAS' for n in ORDER], str(names))
check('DSK has no AVBKEYS.BAS', 'AVBKEYS.BAS' not in dsk)
for n in ('AVBKEYB', 'AVBMOUSE', 'AVBPAIR', 'AVBREMOT'):
    check(f'DSK {n}.BAS matches tokenized coco/basic/{n}.BAS', dsk[n + '.BAS'][2] == basic_file(text(n)))

# --- daemon: since the BASIC robustness commit only the MOUSE layout files under src/ may differ (1 Dec 2026) ---
try:
    r = subprocess.run(['git', '-C', ROOT, 'diff', '--name-only', 'cfaa8a5', '--', 'src'], capture_output=True, text=True, timeout=20)
    if r.returncode == 0:
        allowed = {'src/hidin.c', 'src/hidin.h', 'src/avbmode.c', 'src/proto1.c', 'src/proto1.h',
                   'src/main_linux.c', 'src/pair.c', 'src/pair.h',          # + REV-21 pairing speed
                   'src/avbmode.h', 'src/uart_linux.c', 'src/uart_linux.h'}  # + REV-20 idle READY / adapter notes
        extra = sorted(set(r.stdout.split()) - allowed)
        check('src/ changes since cfaa8a5 are only the MOUSE layout, REV-21 pairing and REV-20 files', not extra, str(extra))
    else:
        print('  SKIP daemon-change check (git:', r.stderr.strip()[:60], ')')
except Exception as e:
    print('  SKIP daemon-change check', e)

print('ALL PASS' if ok_all else 'SOME FAILED')
sys.exit(0 if ok_all else 1)

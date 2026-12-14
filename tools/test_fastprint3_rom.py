#!/usr/bin/env python3
"""GPL-2.0-or-later. CoCo 3 + SDC-DOS 1.75 ROM integration tests; no ROM redistribution.
Requires the travel-kit XRoar serial/SDC/trap extensions, with the 115200 decoder fix
in tools/fastprint3/xroar-115200-test.patch applied to a disposable emulator copy.
"""
from pathlib import Path
import argparse, os, sys
ROOT=Path(__file__).resolve().parents[1]
from build_fastprint3 import build
from test_fastprint3 import build_lib,feed,frame
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--xroar',type=Path,required=True)
p.add_argument('--rom-dir',type=Path,required=True)
p.add_argument('--out',type=Path,required=True)
a=p.parse_args();work=build(a.out)
os.environ.update(AVBFP_TEST_WORK=str(work),AVBFP_ROM_DIR=str(a.rom_dir.resolve()),AVBFP_XROAR=str(a.xroar.resolve()))
from fastprint3.xroar_harness import run
lib=build_lib(work/'backend')
def real(p):return feed(lib,frame(0x33,p))[3:-1]
program='''10 EXEC &HFA0C
20 IF PEEK(&HFA1B)<>0 THEN 900
30 DEFUSR0=&HFA18
40 FOR I=1 TO 100:PRINT #-2,"VOL 10":NEXT I
50 PRINT #-2,"CLOCK"
60 IF USR0(0)<2020 THEN 900
70 OPEN "O",#1,"RESULT":PRINT #1,"DISK OK":CLOSE #1
80 OPEN "I",#1,"RESULT":INPUT #1,A$:CLOSE #1
90 IF A$<>"DISK OK" THEN 900
100 FOR I=16384 TO 24575:POKE I,85:NEXT I
110 PRINT #-2,"VOL";TAB(10);12
120 FOR I=16384 TO 24575:IF PEEK(I)<>85 THEN 900
130 NEXT I:EXEC &HFA0F
140 POKE &H6FF0,165
150 POKE28672,32:POKE28673,254:EXEC28672
900 POKE &H6FF0,238:GOTO 150
'''
for ram in (128,512):
 lib.test_init();d,e=run('endtoend'+str(ram),['RUN"FPTST"'],ram,peer=real,program=program)
 assert d is not None
 m=len(d)-1
 assert d[0x76ff0&m]==165 and d[0x7fa1b&m]==0 and d[0x7fa1c&m]==0
 assert d[0x70167&m:0x7016a&m]==bytes.fromhex('7ecc1c')
 assert len(e)==105,len(e)
 assert d[0x7fa1f&m]==32
 print('PASS',ram,'KB real parser, 100 commands, CLOCK/USR, SDC disk I/O, 8KB main RAM canary, uninstall')
end='POKE28672,32:POKE28673,254:EXEC28672'
for ram in (128,512):
 text=(ROOT/'coco/fastprint3/AVBFP3.BAS').read_text()+'270 '+end+'\n'
 d,e=run('loadverified'+str(ram),[],ram,loader=True,loader_text=text)
 assert d and d[0x7fa1c&(len(d)-1)]==1
 print('PASS loader memory guards',ram)
def patterns(p):
 s=p[1];return bytes([0,s,0x1f,32])+bytes((s+i)%256 for i in range(32))
program='''10 EXEC &HFA0C
20 IF PEEK(&HFA1B)<>0 THEN 900
30 DEFUSR0=&HFA18
40 FOR I=1 TO 256:PRINT #-2,"VOL 10"
50 Y=I-256*INT(I/256):V=Y*256+Y+1-256*INT((Y+1)/256)
60 IF V>32767 THEN V=V-65536
70 IF USR0(0)<>V THEN 900
80 NEXT I
90 FOR I=32 TO 126:PRINT #-2,CHR$(I);:NEXT I:PRINT #-2
100 EXEC &HFA0F:POKE &H6FF0,165
110 '''+end+'''
900 POKE &H6FF0,238:GOTO 110
'''
d,e=run('bytepatterns',['RUN"FPTST"'],peer=patterns,program=program)
assert d and d[0x76ff0&(len(d)-1)]==165 and len(e)==260
assert bytes.fromhex(e[-1][1])[2:]==bytes(range(32,127))
print('PASS all response byte values, signed USR words, sequence wrap, printable ASCII')
d,e=run('missingpeer',['EXEC &HFA0C'],peer=False)
assert d and d[0x7fa1b&(len(d)-1)]==226 and d[0x7fa1c&(len(d)-1)]==0
print('PASS absent peer leaves original hook')
d,e=run('missingreply',['EXEC &HFA0C','PRINT #-2,"VOL 10"'],peer=lambda p:None)
assert d and d[0x7fa1b&(len(d)-1)]==226
assert len(e)==4
print('PASS lost acknowledgement returns error without replay')

# Hook ownership and overflow must fail explicitly without breaking normal recovery.
d,e=run('hookownership',['EXEC &HFA0C','EXEC &HFA0C','POKE &H167,57','EXEC &HFA0C','EXEC &HFA0F'])
assert d and d[0x7fa1b&(len(d)-1)]==0xE6 and d[0x70167&(len(d)-1)]==57
print('PASS changed output hook is not overwritten')
d,e=run('overflow',['EXEC &HFA0C','PRINT #-2,STRING$(97,65)','PRINT #-2,"VOL 10"','EXEC &HFA0F'])
assert d and d[0x7fa1c&(len(d)-1)]==0 and len(e)==4
print('PASS oversized line rejected; next complete command works')

d,e=run('corrupt-ack-diagnostic',['EXEC &HFA0C'],diagnostic_corrupt=True)
assert d and d[0x7fa1b&(len(d)-1)]==232 and d[0x7fa1c&(len(d)-1)]==0
assert d[0x7fa1f&(len(d)-1)]==0
assert all(cmd!=0x2c for cmd,payload in e)
print('PASS corrupt no-switch ACK stops before speed change; hook remains untouched')

d,e=run('exit-no-ack',['EXEC &HFA0C','EXEC &HFA0F'],exit_reply=False)
assert d and d[0x7fa1b&(len(d)-1)]==226 and d[0x7fa1c&(len(d)-1)]==1
assert d[0x70167&(len(d)-1):0x7016a&(len(d)-1)]!=bytes.fromhex('7ecc1c')
print('PASS missing exit ACK retains active hook and reports failure')

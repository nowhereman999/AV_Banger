#!/usr/bin/env python3
# GPL-2.0-or-later. Real-ROM prompt restoration; no live hardware.
from pathlib import Path
import argparse,os
from test_fastprint3 import build_lib,feed,frame
p=argparse.ArgumentParser()
for n in ('out','rom-dir','xroar'):p.add_argument('--'+n,type=Path,required=True)
a=p.parse_args();w=a.out.resolve()
os.environ.update(AVBFP_TEST_WORK=str(w),AVBFP_ROM_DIR=str(a.rom_dir.resolve()),AVBFP_XROAR=str(a.xroar.resolve()))
from fastprint3.xroar_harness import run
from mkbasdsk import basic_file
lib=build_lib(w/'graphics-backend')
extra=[(n,'BIN',2,0,(w/(n+'.BIN')).read_bytes()) for n in ('AVBMCORE','AVBMST')]
extra += [('AVBMIR3','BAS',0,0,basic_file((w/'AVBMIR3.BAS').read_text()))]
boot=['RUN"AVBMIR3"']
def peer(p):return feed(lib,frame(0x33,p))[3:-1]
def check(name,program,commands=None,ram=128,drop=False):
 lib.test_init();grid=bytearray(512);controls=[];hidden=False;failed=False
 def mirror(p):
  nonlocal hidden,failed
  if p[0]==0:
   controls.append(p[1]);hidden=not p[1]
   if drop and controls==[1,0,1]:failed=True;return None
  else:
   assert not hidden,'screen updates while graphics visible'
   assert not failed,'automatic retry after lost enable ACK'
   if p[0]==3:
    shift=32*p[1]
    if shift:grid[:]=grid[shift:]+bytes([96])*shift
    i=2
    while i<len(p):
     off=int.from_bytes(p[i:i+2],'big');n=p[i+2];grid[off:off+n]=p[i+3:i+3+n];i+=3+n
  return b'\0'
 d,e=run(name,commands or ['RUN"FPTST"','DEFUSR0=&HFA18','PRINT #-2,"CLOCK"'],program=program,ram=ram,boot_commands=boot,extra_files=extra,peer=peer,mirror_peer=mirror)
 assert d is not None;m=len(d)-1
 assert d[(0x70019&m):(0x7001b&m)]==bytes.fromhex('0e01')
 assert d[0x76ff0&m]!=238,'in-program graphics visibility check failed'
 assert controls==[1,0,1],controls
 assert d[0x7fa1c&m]==1 and d[0x7fa1b&m]==0
 if drop:assert d[0x7fc09&m]==1 and d[0x7fc0a&m]==0
 else:
  assert d[0x7fc09&m]==0 and d[0x7fc0a&m]==1
  assert grid==d[(0x70400&m):(0x70600&m)],'prompt screen not fully restored'
 print('PASS',name,flush=True)
base='10 EXEC &HFC0F\n20 IF PEEK(&HFC0A)<>0 THEN POKE &H6FF0,238\n30 PRINT #-2,"CLOCK"\n'
for ram in (128,512):
 for name,end in [('end','40 END\n'),('fallthrough','40 PRINT "DONE"\n'),('stop','40 STOP\n'),('error','40 A=1/0\n')]:
  check(name+str(ram),base+end,ram=ram)
 check('break'+str(ram),base+'40 GOTO40\n',commands=['RUN"FPTST"','\x1b\x1b','PRINT #-2,"CLOCK"'],ram=ram)
check('input-stays-hidden',base+'40 INPUT A$\n50 IF PEEK(&HFC0A)<>0 THEN POKE &H6FF0,238\n60 END\n',commands=['RUN"FPTST"','HELLO','PRINT #-2,"CLOCK"'])
check('explicit-show',base+'40 EXEC &HFC12\n50 IF PEEK(&HFC0A)<>1 THEN POKE &H6FF0,238\n60 END\n')
check('trapped-error', '5 ON ERR GOTO100\n'+base+'40 A=1/0\n100 IF PEEK(&HFC0A)<>0 THEN POKE &H6FF0,238\n110 END\n')
check('trapped-break','5 ON BRK GOTO100\n'+base+'40 GOTO40\n100 IF PEEK(&HFC0A)<>0 THEN POKE &H6FF0,238\n110 END\n',commands=['RUN"FPTST"','\x1b\x1b','PRINT #-2,"CLOCK"'])
check('lost-return-ack',base+'40 END\n',drop=True)
# Full removal must restore the prompt instruction and not turn text back on.
lib.test_init();calls=[]
d,e=run('remove-hidden',['EXEC &HFC0F:EXEC &HFC03','EXEC &HFA0F'],boot_commands=boot,extra_files=extra,peer=peer,mirror_peer=lambda p:(calls.append(p) or b'\0'))
assert d is not None;m=len(d)-1
assert d[(0x7ac7c&m):(0x7ac7f&m)]==bytes.fromhex('bda390')
assert d[0x7fc0a&m]==0 and d[0x7fa1c&m]==0
assert [p[1] for p in calls if p[0]==0]==[1,0,0]
print('PASS removal while hidden restores prompt and fast helper',flush=True)
# Exercise every graphics choice from the distributed numbered demo.
for choice in ('1','2','3'):
 commands=['RUN"FPTST"']
 if choice=='1':commands+=['\x1b\x1b']
 commands+=['PRINT #-2,"CLOCK"']
 # XRoar auto-type feeds BREAK polls too; use DATA only for menu selection.
 program=(w/'MIRTEST.BAS').read_text().replace('80 A$=INKEY$', '80 READ A$').replace('FOR I=1 TO 3000','FOR I=1 TO 1')+'1000 DATA "'+choice+'"\n'
 check('menu-'+choice,program,commands=commands)

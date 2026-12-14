#!/usr/bin/env python3
# GPL-2.0-or-later. Real-ROM BASIC editor + screen state and mixed PRINT traffic.
from pathlib import Path
import argparse,os,subprocess
from test_fastprint3 import build_lib,feed,frame
p=argparse.ArgumentParser();p.add_argument('--out',type=Path,required=True);p.add_argument('--rom-dir',type=Path,required=True);p.add_argument('--xroar',type=Path,required=True);a=p.parse_args()
ROOT=Path(__file__).resolve().parents[1]
subprocess.run(['python3',str(ROOT/'tools/build_mirror3.py'),'--out',str(a.out)],check=True)
w=a.out.resolve();os.environ.update(AVBFP_TEST_WORK=str(w),AVBFP_ROM_DIR=str(a.rom_dir.resolve()),AVBFP_XROAR=str(a.xroar.resolve()))
from fastprint3.xroar_harness import run
lib=build_lib(w/'backend')
extra=[(n,'BIN',2,0,(w/(n+'.BIN')).read_bytes()) for n in ['AVBMCORE','AVBMST']]
boot=['LOADM"AVBFPST"','EXEC &HFA12','LOADM"AVBMCORE"','EXEC &HFA15','EXEC &HFA0C','LOADM"AVBMST"','EXEC &HFC00']
def apply_batch(grid,p):
 if p[0]!=3:return
 assert 2<=len(p)<=240
 shift=32*p[1]
 if shift:grid[:]=grid[shift:]+bytes([96])*shift
 i=2
 while i<len(p):
  off=int.from_bytes(p[i:i+2],'big');n=p[i+2];assert 1<=n<=128 and off+n<=512 and i+3+n<=len(p);grid[off:off+n]=p[i+3:i+3+n];i+=3+n
for ram in (128,512):
 grid=bytearray([96]*512);snapshots=[];calls=[];lib.test_init()
 def mirror(p):
  calls.append(p)
  if p[0]==1:grid[p[1]*32:(p[1]+1)*32]=p[2:]
  if p[0]==2:
   off=int.from_bytes(p[1:3],'big');grid[off:off+len(p)-3]=p[3:]
  apply_batch(grid,p)
  snapshots.append(bytes(grid))
  return bytes([0])
 def peer(p):return feed(lib,frame(0x33,p))[3:-1]
 # Type stored lines, replace one, list, run INPUT and edit/backspace at command prompt.
 commands=['10 PRINT "HELLO HDMI"','20 INPUT "NAME";A$','30 PRINT A$','40 END','LIST','10 PRINT "EDITED HDMI"','EDIT 10\r7 CZ\r','LIST','RUN','ALEX','PRINT "ABX\bC"','CLS','PRINT @33,"POSITION"','POKE1024,65','DEFUSR0=&HFA18','PRINT #-2,"CLOCK"','Y=USR0(0)','PRINT "MIXED PRINT"','IF USR0(0)<>Y THEN POKE &H6FF0,238','EXEC &HFC06']
 d,e=run('editing'+str(ram),commands,ram=ram,boot_commands=boot,extra_files=extra,peer=peer,mirror_peer=mirror,emu_timeout=180)
 assert d is not None
 m=len(d)-1
 # Final harness trap typing itself also echoes; keyboard polling must keep up.
 screen=d[(0x70400&m):(0x70600&m)]
 (w/('editing'+str(ram))/'mirror.bin').write_bytes(grid)
 assert d[0x7fc09&m]==0 and d[0x7fc0a&m]==1
 assert d[0x76ff0&m]!=238,'mirror overwrote USR result'
 def readable(b):return ''.join(chr((v&63)+(64 if (v&63)<32 else 0)) for v in b)
 assert any('EDITED HDMI' in readable(b) for b in snapshots)
 assert any('ZDITED HDMI' in readable(b) for b in snapshots)
 assert grid==screen,'HDMI mirror differs from CoCo screen memory'
 assert any(p[0]==3 and p[1]==1 for p in calls),'scroll command never exercised'
 assert any(p[0]==3 and len(p)>40 for p in calls),'batched patches never exercised'
 assert any('ALEX' in readable(b) for b in snapshots)
 assert any('POSITION' in readable(b) for b in snapshots)
 assert any(c==0x33 and bytes.fromhex(v)[2:]==b'CLOCK' for c,v in e)
 # A direct ROM-free poll at trap boundary checks exact final screen separately below.
 print('PASS editing/input/list/PRINT@/POKE/mixed CLOCK',ram,'rows',len(snapshots),'final differing cells',sum(x!=y for x,y in zip(grid,screen)),flush=True)

# Failure after installation must disable updates without breaking BASIC or its result.
for case in ('drop','reject','remove'):
 grid=bytearray(512);calls=[];lib.test_init()
 def mirror(p):
  calls.append(p)
  if case=='reject':return bytes([3])
  if case=='drop' and len(calls)>18:return None
  return bytes([0])
 commands=['PRINT "STILL ALIVE"','EXEC &HFC06']
 if case=='remove':commands+=['EXEC &HFC03','EXEC &HFA0F']
 d,e=run('lifecycle-'+case,commands,boot_commands=boot,extra_files=extra,peer=peer,mirror_peer=mirror)
 assert d is not None
 m=len(d)-1
 if case=='remove':
  assert d[(0x7a1cb&m):(0x7a1cb&m)+5]==bytes.fromhex('3454ceff00')
  assert d[(0x70167&m):(0x70167&m)+3]==bytes.fromhex('7ecc1c')
  assert d[0x7fa1c&m]==0 and d[0x7fc0a&m]==0
 else:
  assert d[0x7fc09&m]!=0 and d[0x7fc0a&m]==0
  assert d[0x7fa1b&m]==0 and d[0x7fa1c&m]==1
  if case=='reject':assert len(calls)==1
  else:assert len(calls)==19,'mirror kept retrying after silence'
 print('PASS lifecycle',case,flush=True)

# Sustained mixed traffic and sequence wrap, checking USR values after screen updates.
lib.test_init();grid=bytearray(512);calls=[]
def mirror(p):
 calls.append(p)
 if p[0]==1:grid[p[1]*32:(p[1]+1)*32]=p[2:]
 if p[0]==2:
  off=int.from_bytes(p[1:3],'big');grid[off:off+len(p)-3]=p[3:]
 apply_batch(grid,p)
 return bytes([0])
program='10 DEFUSR0=&HFA18\n20 FOR I=1 TO 260\n30 PRINT #-2,"CLOCK"\n40 Y=USR0(0):M=USR0(1):D=USR0(2)\n50 PRINT @0,I;\n60 IF USR0(0)<>Y OR USR0(1)<>M OR USR0(2)<>D THEN POKE &H6FF0,238:END\n70 NEXT I\n80 EXEC &HFC06\n90 POKE28672,32:POKE28673,254:EXEC28672\n'
d,e=run('mixed-260',['RUN"FPTST"'],boot_commands=boot,extra_files=extra,peer=peer,mirror_peer=mirror,program=program,emu_timeout=300)
assert d is not None;m=len(d)-1
assert d[0x76ff0&m]!=238 and d[0x7fc09&m]==0
assert sum(c==0x33 and bytes.fromhex(v)[2:]==b'CLOCK' for c,v in e)==260
assert grid==d[(0x70400&m):(0x70600&m)]
print('PASS260 mixed screen/CLOCK exchanges including sequence wrap')

from mkbasdsk import basic_file
# Exercise the actual distributed loader on a cold machine and with an active fast helper.
loader=(w/'AVBMIR3.BAS').read_text()
loader_extra=extra+[('AVBMIR3','BAS',0,0,basic_file(loader))]
for warm in (False,True):
 lib.test_init();calls=[]
 d,e=run('loader-'+str(warm),['RUN"AVBMIR3"'],boot_commands=['LOADM"AVBFPST"','EXEC &HFA12','LOADM"AVBFPC3"','EXEC &HFA15','EXEC &HFA0C'] if warm else [],extra_files=loader_extra,peer=peer,mirror_peer=mirror)
 assert d is not None;m=len(d)-1
 assert d[0x7fc09&m]==0 and d[0x7fc0a&m]==1 and d[0x7fa1c&m]==1
 screen=d[(0x70400&m):(0x70600&m)]
 text=''.join(chr((v&63)+(64 if v&63<32 else 0)) for v in screen)
 assert 'HDMI MIRROR ACTIVE' in text and 'CANNOT LOAD MIRROR' not in text,text
 assert d[0x7fa1b&m]==0
 print('PASS distributed loader, existing fast helper',warm)

lib.test_init();calls=[]
d,e=run('loader-reinstall',['RUN"AVBMIR3"','EXEC &HFC03','EXEC &HFA0F','RUN"AVBMIR3"'],boot_commands=[],extra_files=loader_extra,peer=peer,mirror_peer=mirror)
assert d is not None;m=len(d)-1
assert d[0x7fc09&m]==0 and d[0x7fc0a&m]==1
assert sum(c==0x2c for c,p in e)==2
print('PASS reinstall after both helpers removed; no slow-CPU mirror transmit')

# Losing a scroll transaction ACK must disable further traffic, not replay the scroll.
lib.test_init();calls=[];failed=False;after_failure=[]
def lost_scroll(p):
 global failed
 if failed:after_failure.append(p)
 calls.append(p)
 if p[0]==3 and p[1]:failed=True;return None
 return bytes([0])
d,e=run('lost-scroll',['PRINT "STILL ALIVE"','EXEC &HFC06'],boot_commands=boot,extra_files=extra,peer=peer,mirror_peer=lost_scroll)
assert d is not None;m=len(d)-1
assert failed and not after_failure,'scroll was retried after ambiguous ACK'
assert d[0x7fc09&m]==1 and d[0x7fc0a&m]==0 and d[0x7fa1c&m]==1
print('PASS lost scroll ACK disables mirror without replay; fast helper remains active')

# A233-byte pending packet followed by32 changed cells must flush before 8-bit overflow.
source=w/'packet-boundary.asm'
source.write_text("""        org $7200
        ldx #$0400
        lda #$60
clear   sta ,x+
        cmpx #$0600
        blo clear
        jsr $FC06
        ldu #lengths
        ldy #$0400
row     tfr y,x
        ldb ,u+
        lda #$41
fill    sta ,x+
        decb
        bne fill
        leay 32,y
        cmpy #$0600
        blo row
        jsr $FC06
        rts
lengths fcb 32,32,32,32,32,32,18,32,2,4,6,8,10,12,14,16
        end $7200
""")
subprocess.run(['lwasm','--format=decb','--output='+str(w/'MIRPAT.BIN'),str(source)],check=True)
lib.test_init();calls=[];grid=bytearray(512)
d,e=run('packet-boundary',['LOADM"MIRPAT"','EXEC &H7200'],boot_commands=boot,extra_files=extra+[('MIRPAT','BIN',2,0,(w/'MIRPAT.BIN').read_bytes())],peer=peer,mirror_peer=mirror)
assert d is not None;m=len(d)-1
assert any(p[0]==3 and len(p)==233 for p in calls)
assert d[0x7fc09&m]==0 and grid==d[(0x70400&m):(0x70600&m)]
print('PASS233-byte packet followed by32-cell patch: bounded flush, exact screen')

# Inject the actual MosChip ACK corruption after accepting a scroll, and
# also simulate a receiver that did not apply it. Both must converge.
from fastprint3 import xroar_harness
from unittest.mock import patch
for scenario in ('accepted','unapplied','startup','persistent'):
 lib.test_init()
 grid=bytearray([96]*512)
 repairs=[]
 damaged=[]
 def damaged_ack(cmd,data):
  return bytes([126,1,52,0,138]) if cmd==52 and data==b'bad' else frame(cmd,data)
 def corrupt_peer(p):
  if p[0]!=3:return bytes([0])
  if damaged:repairs.append(p)
  corrupt=(not damaged and (scenario=='startup' or p[1])) or (damaged and scenario=='persistent')
  if not corrupt or scenario!='unapplied':apply_batch(grid,p)
  if corrupt:
   damaged.append(p)
   return b'bad'
  return bytes([0])
 with patch.object(xroar_harness,'frame',damaged_ack):
  d,e=run('checksum-'+scenario,['PRINT "SCROLL"','PRINT "NEXT LINE"','EXEC &HFC06'],
          boot_commands=boot,extra_files=extra,peer=peer,mirror_peer=corrupt_peer)
 assert d is not None and damaged and repairs
 m=len(d)-1
 assert d[0x7fa1c&m]==1 and d[0x7fa1b&m]==0
 if scenario=='persistent':
  assert len(repairs)==1 and not repairs[0][1]
  assert d[0x7fc09&m]==1 and d[0x7fc0a&m]==0
 else:
  offsets=[]
  for packet in repairs[:3]:
   assert packet[1]==0
   i=2
   while i<len(packet):
    assert packet[i+2]==32
    offsets.append(int.from_bytes(packet[i:i+2],'big'))
    i+=35
  assert offsets==list(range(0,512,32))
  assert d[0x7fc09&m]==0 and d[0x7fc0a&m]==1
  assert grid==d[0x70400&m:0x70600&m]
 print('PASS damaged mirror ACK',scenario,flush=True)

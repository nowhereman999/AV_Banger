#!/usr/bin/env python3
# GPL-2.0-or-later. Same38400 requests at normal/double CPU speed through real ROMs.
from pathlib import Path
import argparse,os
from build_fastprint3 import build
p=argparse.ArgumentParser();p.add_argument('--out',type=Path,required=True);p.add_argument('--rom-dir',type=Path,required=True);p.add_argument('--xroar',type=Path,required=True);a=p.parse_args()
w=build(a.out,diagnostic_menu=True)
os.environ.update(AVBFP_TEST_WORK=str(w),AVBFP_ROM_DIR=str(a.rom_dir.resolve()),AVBFP_XROAR=str(a.xroar.resolve()))
from fastprint3.xroar_harness import run
from mkbasdsk import tokenize
src=(Path(__file__).resolve().parents[1]/'coco/fastprint3/FPDIAG.BAS').read_text()
assert 0x2601+len(tokenize(src))+256<0x4000
trap='POKE28672,32:POKE28673,254:EXEC28672'
program=src.replace('THEN END','THEN '+trap).replace(':END',':'+trap).replace('170 K$=INKEY$','170 READ K$').replace('410 K$=INKEY$','410 READ K$')
extra=[(n,'BIN',2,0,(w/(n+'.BIN')).read_bytes()) for n in ('FP384N','FP384F','FP384P')]
for ram in (128,512):
 for key in ('5','6','7'):
  cases=[('pass',{}),('missing',{'diagnostic_drop_at':7})]
  if ram==128:cases += [('corrupt',{'diagnostic_corrupt':True}),('absent',{'peer':False})]
  for case,opts in cases:
   name=f'{ram}-{key}-{case}'
   text=program+'2000 DATA "'+key+'","9","0"\n'
   d,e=run(name,['RUN"FPTST"'],ram=ram,program=text,extra_files=extra,**opts)
   assert d is not None,name
   mask=len(d)-1;b=0x6f000&mask
   status,count,rxn,stage,speed=d[b+7:b+12]
   assert speed==int(key)-5
   assert d[0x7fa1e&mask]==0 and d[0x7fa1c&mask]==0
   assert d[(0x70167&mask):(0x70167&mask)+3]==bytes.fromhex('7ecc1c')
   assert not any(c in (0x2c,0x2d) for c,p in e)
   raw=bytes.fromhex((w/name/'serial.hex').read_text())
   n=raw.count(bytes.fromhex('7e013303c9'))
   if case=='pass': assert (status,count,stage,n)==(0,32,2,32)
   if case=='missing': assert (status,count,rxn,stage,n)==(232,6,0,2,7)
   if case=='corrupt': assert (status,count,rxn,stage,n)==(232,0,9,2,1)
   if case=='absent': assert (status,count,rxn,stage,n)==(226,0,0,1,0)
   # Existing resident helper code/data is not touched by these isolated tests.
   blob=(w/'AVBFPC3.BIN').read_bytes();i=0
   while blob[i]==0:
    size=int.from_bytes(blob[i+1:i+3],'big');addr=int.from_bytes(blob[i+3:i+5],'big');i+=5
    physical=(0x6e000+addr-0x4000)&mask
    assert d[physical:physical+size]==blob[i:i+size], 'resident helper overwritten'
    i+=size
   print('PASS',name,'status/count/rxn/stage',status,count,rxn,stage,flush=True)

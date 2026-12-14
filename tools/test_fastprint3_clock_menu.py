#!/usr/bin/env python3
# GPL-2.0-or-later. Exercise menu8 with real ROM and real CLOCK parser.
from pathlib import Path
import argparse,os
from build_fastprint3 import build
from test_fastprint3 import build_lib,feed,frame
p=argparse.ArgumentParser();p.add_argument('--out',type=Path,required=True);p.add_argument('--rom-dir',type=Path,required=True);p.add_argument('--xroar',type=Path,required=True);p.add_argument('--case',action='append');a=p.parse_args()
w=build(a.out,diagnostic_menu=True)
os.environ.update(AVBFP_TEST_WORK=str(w),AVBFP_ROM_DIR=str(a.rom_dir.resolve()),AVBFP_XROAR=str(a.xroar.resolve()))
from fastprint3.xroar_harness import run
from mkbasdsk import basic_file,tokenize
lib=build_lib(w/'backend');trap='POKE28672,32:POKE28673,254:EXEC28672'
menu=(w/'FPDIAG.BAS').read_text().replace('170 K$=INKEY$','170 READ K$')+'2000 DATA "8"\n'
clock=(w/'FPCLOCK.BAS').read_text().replace(':END',':'+trap).replace('230 PRINT "PRESS 9 FOR MENU"','230 '+trap)
assert 0x2601+max(len(tokenize(menu)),len(tokenize(clock)))+512<0x4000
extra=[('FPCLOCK','BAS',0,0,basic_file(clock))]
for ram,case in [(128,'pass'),(512,'pass'),(128,'bad-date'),(128,'bad-shape'),(128,'exit-fail'),(128,'startup-fail')]:
 if a.case and case not in a.case:continue
 lib.test_init();calls=[0]
 def peer(payload):
  assert payload[0]==1 and payload[2:]==b'CLOCK',payload
  calls[0]+=1
  ans=bytearray(feed(lib,frame(0x33,payload))[3:-1])
  if calls[0]==7:
   if case=='bad-date':ans[6:8]=bytes([0,13])
   if case=='bad-shape':ans[2]=0
  return bytes(ans)
 if case=='exit-fail':extra=[('FPCLOCK','BAS',0,0,basic_file(clock.replace('TO 1000','TO 10')))]
 else:extra=[('FPCLOCK','BAS',0,0,basic_file(clock))]
 name=f'clock-{ram}-{case}'
 d,e=run(name,['RUN"FPTST"'],ram=ram,program=menu,emu_timeout=300,extra_files=extra,peer=peer,exit_reply=case!='exit-fail',diagnostic_drop_at=7 if case=='startup-fail' else 0)
 assert d is not None
 m=len(d)-1;screen=(w/name/'screen.txt').read_text()
 assert d[0x7fa1e&m]==0
 if case=='pass':
  assert calls[0]==1000 and d[0x7fa1c&m]==0 and d[0x7fa1b&m]==0
  assert 'PASS 1000 CLOCK REPLIES' in screen and 'HELPER REMOVED - NORMAL CPU' in screen
  assert d[(0x70167&m):(0x70167&m)+3]==bytes.fromhex('7ecc1c')
 elif case in ('bad-date','bad-shape'):
  assert calls[0]==7 and 'STOP - DO NOT RETRY' in screen and d[0x7fa1c&m]==1
 elif case=='exit-fail':assert calls[0]==10 and 'FAIL REMOVAL' in screen and d[0x7fa1c&m]==1
 else:assert calls[0]==0 and d[0x7fa1c&m]==0 and 'STOP - DO NOT RETRY' in screen
 print('PASS',name,'CLOCK commands',calls[0],flush=True)

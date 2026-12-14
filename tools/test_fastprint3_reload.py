#!/usr/bin/env python3
# GPL-2.0-or-later. Replace an inactive resident core, then run the menu cycles.
from pathlib import Path
import argparse,os
from build_fastprint3 import build
p=argparse.ArgumentParser();p.add_argument('--out',type=Path,required=True);p.add_argument('--rom-dir',type=Path,required=True);p.add_argument('--xroar',type=Path,required=True);p.add_argument('--old-core',type=Path,required=True);a=p.parse_args()
w=build(a.out,diagnostic_menu=True)
os.environ.update(AVBFP_TEST_WORK=str(w),AVBFP_ROM_DIR=str(a.rom_dir.resolve()),AVBFP_XROAR=str(a.xroar.resolve()))
from fastprint3.xroar_harness import run
from mkbasdsk import basic_file
trap='POKE28672,32:POKE28673,254:EXEC28672'
menu=(w/'FPDIAG.BAS').read_text().replace('THEN END','THEN '+trap).replace(':END',':'+trap).replace('170 K$=INKEY$','170 READ K$').replace('410 K$=INKEY$','410 READ K$')+'2000 DATA "3","9","0"\n'
menu=menu.replace('1100 PRINT "PASS 20 - HELPER REMOVED":GOTO 400','1100 PRINT "PASS 20 - HELPER REMOVED":'+trap)
prep=(w/'FPPREP.BAS').read_text().replace(':END',':'+trap)
extra=[('FPPREP','BAS',0,0,basic_file(prep)),('FPDIAG','BAS',0,0,basic_file(menu)),('OLDCORE','BIN',2,0,a.old_core.read_bytes())]
for ram in (128,512):
 d,e=run('reload-cycles'+str(ram),['RUN"FPPREP"'],ram=ram,extra_files=extra,boot_commands=['LOADM"AVBFPST"','EXEC &HFA12','LOADM"OLDCORE"','EXEC &HFA15'])
 assert d is not None
 m=len(d)-1
 assert d[0x7fa1b&m]==0 and d[0x7fa1c&m]==0 and d[0x7fa1e&m]==0
 assert d[(0x70167&m):(0x70167&m)+3]==bytes.fromhex('7ecc1c')
 assert sum(c==0x2c for c,p in e)==20 and sum(c==0x2d for c,p in e)==20
 assert 'PASS 20 - HELPER REMOVED' in (w/('reload-cycles'+str(ram))/'screen.txt').read_text()
 print('PASS old-core replacement and20 cycles',ram,flush=True)
# An active helper must never be overwritten by LOADM.
d,e=run('reload-active',['EXEC &HFA0C','RUN"FPPREP"'],extra_files=extra)
m=len(d)-1
assert d[0x7fa1c&m]==1
assert 'REMOVE HELPER WITH 4 FIRST' in (w/'reload-active/screen.txt').read_text()
assert sum(c==0x2c for c,p in e)==1
print('PASS active replacement rejected')

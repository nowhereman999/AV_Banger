#!/usr/bin/env python3
# GPL-2.0-or-later. Exercise cold menu preparation with real CoCo/SDC ROMs.
from pathlib import Path
import argparse,os
from build_fastprint3 import build
p=argparse.ArgumentParser();p.add_argument('--out',type=Path,required=True);p.add_argument('--rom-dir',type=Path,required=True);p.add_argument('--xroar',type=Path,required=True);a=p.parse_args()
w=build(a.out,diagnostic_menu=True)
os.environ.update(AVBFP_TEST_WORK=str(w),AVBFP_ROM_DIR=str(a.rom_dir.resolve()),AVBFP_XROAR=str(a.xroar.resolve()))
from fastprint3.xroar_harness import run
from mkbasdsk import basic_file,tokenize
trap='POKE28672,32:POKE28673,254:EXEC28672'
src=(w/'FPDIAG.BAS').read_text()
menu=src.replace('THEN END','THEN '+trap).replace(':END',':'+trap).replace('170 K$=INKEY$','170 READ K$').replace('410 K$=INKEY$','410 READ K$')
prep=(w/'FPPREP.BAS').read_text().replace(':END',':'+trap)
assert 0x2601+len(tokenize(src))+256<0x4000
for ram in (128,512):
 for case,key in [('prepare','0'),('compare','7'),('guard','0'),('modified','0')]:
  extra=[('FPPREP','BAS',0,0,basic_file(prep)),('FPDIAG','BAS',0,0,basic_file(menu+'2000 DATA "'+key+'","9","0"\n')),('FP384P','BIN',2,0,(w/'FP384P.BIN').read_bytes())]
  commands=(['POKE &HFA0B,0'] if case=='guard' else (['POKE &HFA30,0'] if case=='modified' else []))+['RUN"FPDIAG"']
  name=f'cold-{ram}-{case}'
  d,e=run(name,commands,ram=ram,boot_commands=[],extra_files=extra)
  assert d is not None,name
  mask=len(d)-1
  assert d[(0x70167&mask):(0x70167&mask)+3]==bytes.fromhex('7ecc1c')
  raw=bytes.fromhex((w/name/'serial.hex').read_text())
  if case=='guard':
   assert 'UNVERIFIED MEMORY LAYOUT' in (w/name/'screen.txt').read_text()
   assert not raw.strip(b"\xff") and not e
  else:
   assert d[(0x7fa20&mask):(0x7fa20&mask)+4]==b'AFP3'
   assert d[0x7fa1c&mask]==0 and d[0x7fa1e&mask]==0
   if case in ('prepare','modified'):assert not raw.strip(b"\xff") and not e
   else:
    assert d[(0x6f007&mask):(0x6f00c&mask)]==bytes([0,32,9,2,2])
    assert raw.count(bytes.fromhex('7e013303c9'))==32
    assert not any(c in (0x2c,0x2d) for c,p in e)
  print('PASS',name,flush=True)

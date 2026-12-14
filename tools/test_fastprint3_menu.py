#!/usr/bin/env python3
# GPL-2.0-or-later. Numbered menu on real CoCo 3 / SDC-DOS ROMs.
from pathlib import Path
import argparse, os
from build_fastprint3 import build
p=argparse.ArgumentParser()
p.add_argument('--out',type=Path,required=True)
p.add_argument('--rom-dir',type=Path,required=True)
p.add_argument('--xroar',type=Path,required=True)
a=p.parse_args()
w=build(a.out,diagnostic_menu=True)
os.environ.update(AVBFP_TEST_WORK=str(w),AVBFP_ROM_DIR=str(a.rom_dir.resolve()),AVBFP_XROAR=str(a.xroar.resolve()))
from fastprint3.xroar_harness import run
source=(Path(__file__).resolve().parents[1]/'coco/fastprint3/FPDIAG.BAS').read_text()
trap='POKE28672,32:POKE28673,254:EXEC28672'
source=source.replace('THEN END','THEN '+trap).replace(':END',':'+trap)
# Feed deterministic choices through the same dispatch. XRoar's -type feeds
# BASIC's break checks too, so it can consume keys before INKEY$ sees them.
def choices(keys):
 return source.replace('170 K$=INKEY$','170 READ K$').replace('410 K$=INKEY$','410 READ K$')+'2000 DATA '+','.join('"'+k+'"' for k in keys)+'\n'
d,e=run('menu-memory',['RUN"FPTST"'],program=choices(['1','9','2','9','0']))
assert d is not None
mask=len(d)-1
assert not e, e
assert d[0x7fa1e&mask]==0, 'memory mapping left active'
assert d[0x7fa1c&mask]==0
print('PASS choices1/2/9/0, no protocol requests, mapping restored')
for name,drop in [('menu-twenty-cycles',0),('menu-missing-seventh',7)]:
 d,e=run(name,['RUN"FPTST"'],program=choices(['3','9','0']),diagnostic_drop_at=drop)
 assert d is not None
 m=len(d)-1
 assert d[0x7fa1e&m]==0 and d[0x7fa1c&m]==0
 if drop:
  assert d[0x7fa1b&m]==232 and d[0x7fa1f&m]==6
  assert d[(0x6e000+0x336)&m]==0
  assert not any(c==0x2c for c,p in e)
  assert 'STOP - DO NOT RETRY' in (w/name/'screen.txt').read_text()
 else:
  assert d[0x7fa1b&m]==0
  assert sum(c==0x2c for c,p in e)==20
 print('PASS',name)
d,e=run('menu-failed-removal',['EXEC &HFA0C','RUN"FPTST"'],program=choices(['4']),exit_reply=False)
assert d is not None
m=len(d)-1
assert d[0x7fa1b&m]==226 and d[0x7fa1c&m]==1 and d[0x7fa1e&m]==0
assert 'STOP - DO NOT RETRY' in (w/'menu-failed-removal/screen.txt').read_text()
print('PASS failed removal stops with hook retained')

#!/usr/bin/env python3
# GPL-2.0-or-later. Startup-cycle and missing-reply ROM regressions.
from pathlib import Path
import sys,os
import argparse
r=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser();p.add_argument('--out',type=Path,required=True);p.add_argument('--rom-dir',type=Path,required=True);p.add_argument('--xroar',type=Path,required=True);a=p.parse_args()
from build_fastprint3 import build
w=build(a.out,startup_test=True)
os.environ.update(AVBFP_TEST_WORK=str(w),AVBFP_ROM_DIR=str(a.rom_dir.resolve()),AVBFP_XROAR=str(a.xroar.resolve()));sys.path.insert(0,str(r/'tools'))
from fastprint3.xroar_harness import run
program=(r/'coco/fastprint3/FPSTART.BAS').read_text()
# Stop the emulator from the program itself; queued keyboard input can be lost
# during twenty IRQ-masked startup cycles. Hardware disk keeps ordinary END.
program=program.replace('130 PRINT "PASS 20 - HELPER REMOVED":END','130 PRINT "PASS 20 - HELPER REMOVED":POKE28672,32:POKE28673,254:EXEC28672').replace('290 PRINT "STOP - DO NOT RETRY":END','290 PRINT "STOP - DO NOT RETRY":POKE28672,32:POKE28673,254:EXEC28672')
for name,drop in [('twenty-cycles',0),('missing-seventh-reply',7)]:
 d,e=run(name,['RUN"FPTST"'],program=program,diagnostic_drop_at=drop)
 m=len(d)-1
 if drop:
  assert d[0x7fa1b&m]==232 and d[0x7fa1c&m]==0 and d[0x7fa1f&m]==6
  assert d[(0x6e000+0x336)&m]==0
  assert d[(0x6e000+0x347)&m:((0x6e000+0x347)&m)+9]==bytes.fromhex('7e052c0001c20051bb')
  assert not any(c==0x2c for c,p in e)
 else:
  assert d[0x7fa1b&m]==0 and d[0x7fa1c&m]==0
  assert sum(c==0x2c for c,p in e)==20
 print('PASS',name)

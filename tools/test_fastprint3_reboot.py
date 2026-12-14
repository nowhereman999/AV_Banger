#!/usr/bin/env python3
# GPL-2.0-or-later. Requires xroar-stale-fast-test.patch on the test emulator.
from pathlib import Path
import argparse,os,sys
p=argparse.ArgumentParser();p.add_argument('--out',type=Path,required=True);p.add_argument('--before',type=Path,required=True);p.add_argument('--rom-dir',type=Path,required=True);p.add_argument('--xroar',type=Path,required=True);a=p.parse_args()
w=a.out.resolve();os.environ.update(AVBFP_TEST_WORK=str(w),AVBFP_ROM_DIR=str(a.rom_dir.resolve()),AVBFP_XROAR=str(a.xroar.resolve()))
from fastprint3.xroar_harness import run
from test_fastprint3 import build_lib,feed,frame
lib=build_lib(w/'reboot-backend')
def peer(p):return feed(lib,frame(0x33,p))[3:-1]
new=(w/'AVBFPC3.BIN').read_bytes()
try:
 (w/'AVBFPC3.BIN').write_bytes((a.before/'AVBFPC3.BIN').read_bytes())
 d,e=run('reboot-before',['EXEC &HFA0C'],stale_fast=True)
 assert d is not None;m=len(d)-1
 assert d[0x7fa1b&m]==226 and d[0x7fa1f&m]==0 and d[0x7fa1c&m]==0
 print('PASS old helper reproduces226/0 with Pi115200 and missing BREAK',flush=True)
finally:(w/'AVBFPC3.BIN').write_bytes(new)
for ram in (128,512):
 lib.test_init()
 d,e=run('reboot-after-'+str(ram),['EXEC &HFA0C','DEFUSR0=&HFA18','PRINT #-2,"CLOCK"','IF USR0(0)<2020 THEN POKE &H6FF0,238'],ram=ram,stale_fast=True,peer=peer)
 assert d is not None;m=len(d)-1
 assert d[0x7fa1b&m]==0 and d[0x7fa1f&m]==32 and d[0x7fa1c&m]==1 and d[0x76ff0&m]!=238
 print('PASS stale115200 explicit exit,32 startup checks and CLOCK',ram,flush=True)
d,e=run('reboot-no-exit-ack',['EXEC &HFA0C'],stale_fast=True,exit_reply=False)
assert d is not None;m=len(d)-1
assert d[0x7fa1b&m]==226 and d[0x7fa1c&m]==0
print('PASS unacknowledged recovery stops with original hook intact',flush=True)
# Exercise the exact shipped mirror loader and disk binaries after reboot.
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'coco'))
from mkbasdsk import basic_file
extra=[(n,'BIN',2,0,(w/(n+'.BIN')).read_bytes()) for n in ('AVBMCORE','AVBMST')]
extra.append(('AVBMIR3','BAS',0,0,basic_file((w/'AVBMIR3.BAS').read_text())))
lib.test_init()
d,e=run('mirror-reboot',['RUN"AVBMIR3"','PRINT #-2,"CLOCK"','IF USR0(0)<2020 THEN POKE &H6FF0,238'],boot_commands=[],extra_files=extra,peer=peer,mirror_peer=lambda p:b'\0',stale_fast=True)
assert d is not None;m=len(d)-1
assert d[0x7fa1b&m]==0 and d[0x7fc09&m]==0 and d[0x7fc0a&m]==1 and d[0x76ff0&m]!=238
print('PASS distributed mirror loader recovers stale session and CLOCK',flush=True)

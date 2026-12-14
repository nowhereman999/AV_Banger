#!/usr/bin/env python3
# GPL-2.0-or-later. Real CoCo3 ROM loader relocation and disk-buffer tests.
from pathlib import Path
import argparse,os
from test_fastprint3 import build_lib,feed,frame
p=argparse.ArgumentParser()
for n in ('out','rom-dir','xroar'):p.add_argument('--'+n,type=Path,required=True)
a=p.parse_args();w=a.out.resolve()
os.environ.update(AVBFP_TEST_WORK=str(w),AVBFP_ROM_DIR=str(a.rom_dir.resolve()),AVBFP_XROAR=str(a.xroar.resolve()))
from fastprint3.xroar_harness import run
from mkbasdsk import basic_file
lib=build_lib(w/'zero-backend')
extra=[(n,'BIN',2,0,(w/(n+'.BIN')).read_bytes()) for n in ['AVBMCORE','AVBMST']]
extra += [('AVBMIR3','BAS',0,0,basic_file((w/'AVBMIR3.BAS').read_text()))]
def peer(p):return feed(lib,frame(0x33,p))[3:-1]
for ram,files in [(128,None),(512,None),(128,4)]:
 lib.test_init()
 commands=([f'FILES {files}'] if files else [])+['RUN"AVBMIR3"','RUN"AVBMIR3"','NEW','10 DIM A(1000):A(1000)=1234','20 PRINT #-2,"CLOCK"','30 IF A(1000)=1234 THEN POKE &H6FF0,239','40 END','SAVE"MEMTEST"','NEW','LOAD"MEMTEST"','LIST','RUN','EXEC &HFC06']
 d,e=run(f'zero-{ram}-{files}',commands,ram=ram,boot_commands=[],extra_files=extra,peer=peer,mirror_peer=lambda p:b'\0',emu_timeout=180)
 assert d is not None;m=len(d)-1
 base=d[0x700bc&m]*256+1
 assert int.from_bytes(d[(0x70019&m):(0x7001b&m)],'big')==base
 assert base==(0xe01 if files is None else 0x1201),(files,hex(base))
 assert d[0x76ff0&m]==239,'array/save/load/run failed'
 assert d[0x7fa1c&m]==1 and d[0x7fc0a&m]==1 and d[0x7fc09&m]==0
 print('PASS CoCo3',ram,'FILES',files,'BASIC start',hex(base),'repeat loader, array, SAVE/LOAD/LIST/CLOCK',flush=True)

#!/usr/bin/env python3
# GPL-2.0-or-later. Initial 38400 probe lost, no stale-fast exit ACK.
import argparse,os
from pathlib import Path
from build_fastprint3 import build
p=argparse.ArgumentParser();p.add_argument('--out',type=Path,required=True);p.add_argument('--rom-dir',required=True);p.add_argument('--xroar',required=True);a=p.parse_args()
w=build(a.out)
os.environ.update(AVBFP_TEST_WORK=str(w),AVBFP_ROM_DIR=a.rom_dir,AVBFP_XROAR=a.xroar)
from fastprint3.xroar_harness import run
for ram in (128,512):
 for lost in (0,1,99):
  d,e=run(f'retry-{ram}-{lost}',['EXEC &HFA0C'],ram=ram,probe_drop_count=lost,exit_reply=False)
  assert d is not None
  m=len(d)-1;status=d[0x7fa1b&m];active=d[0x7fa1c&m];acks=d[0x7fa1f&m]
  probes=sum(cmd==0x33 and data=='00' for cmd,data in e)
  if lost<2:assert (status,active,acks)==(0,1,32),(ram,lost,status,active,acks)
  else:assert (status,active,acks)==(226,0,0) and probes==2,(status,active,acks,probes)
  print('PASS startup',ram,'lost probes',lost,flush=True)

for ack in (True,False):
 d,e=run('stale-'+str(ack),['EXEC &HFA0C'],stale_fast=True,exit_reply=ack)
 assert d is not None
 m=len(d)-1
 assert d[0x7fa1b&m]==(0 if ack else 226)
 assert d[0x7fa1c&m]==(1 if ack else 0)
 print('PASS stale-fast recovery, exit ACK',ack,flush=True)

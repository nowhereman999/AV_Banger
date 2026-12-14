#!/usr/bin/env python3
# GPL-2.0-or-later. Compare wire cost using identical real-ROM workloads.
from pathlib import Path
import os,sys,shutil,time
import argparse
p=argparse.ArgumentParser();p.add_argument('--realtime',action='store_true');p.add_argument('--before',type=Path,required=True);p.add_argument('--after',type=Path,required=True);p.add_argument('--out',type=Path,required=True);p.add_argument('--rom-dir',required=True);p.add_argument('--xroar',required=True);a=p.parse_args()
r=Path(__file__).resolve().parents[1];w=a.out.resolve();w.mkdir(parents=True,exist_ok=True)
os.environ.update(AVBFP_TEST_WORK=str(w),AVBFP_ROM_DIR=a.rom_dir,AVBFP_XROAR=a.xroar)
sys.path.insert(0,str(r/'tools'))
from fastprint3.xroar_harness import run
from test_fastprint3 import build_lib,feed,frame
lib=build_lib(w/'backend')
program=''.join(f'{i*10} PRINT "ABCDEFGHIJKLMNOPQRSTUVWXYZ"\n' for i in range(1,21))
boot=['LOADM"AVBFPST"','EXEC &HFA12','LOADM"AVBMCORE"','EXEC &HFA15','EXEC &HFA0C','LOADM"AVBMST"','EXEC &HFC00','LOAD"FPTST"']
results=[]
for name,src in [('before',a.before.resolve()),('after',a.after.resolve())]:
 for n in ('AVBFPST','AVBFPC3'):shutil.copy2(src/(n+'.BIN'),w/(n+'.BIN'))
 extra=[(n,'BIN',2,0,(src/(n+'.BIN')).read_bytes()) for n in ('AVBMCORE','AVBMST')]
 lib.test_init();marks=[];calls=[];times=[]
 def mirror(p):calls.append(p);return b'\0'
 def peer(p):
  if p[2:]==b'CLOCK':marks.append(len(calls));times.append(time.perf_counter())
  return feed(lib,frame(0x33,p))[3:-1]
 d,e=run('benchmark-'+name,['PRINT #-2,"CLOCK"','LIST','PRINT #-2,"CLOCK"','REM TYPING ABCDEFGHIJKLMNOPQRSTUVWXYZ','PRINT #-2,"CLOCK"'],boot_commands=boot,extra_files=extra,program=program,peer=peer,mirror_peer=mirror,emu_timeout=300,realtime=a.realtime)
 assert d is not None and len(marks)==3
 print('ELAPSED',name,'LIST_s',round(times[1]-times[0],3),'typing_s',round(times[2]-times[1],3),'realtime',a.realtime,flush=True)
 sample=calls[marks[0]:marks[1]]
 results.append((name,len(sample),sum(len(p)+9 for p in sample)))
 typing=calls[marks[1]:marks[2]]
 print('TYPING',name,'ACK waits',len(typing),'wire bytes',sum(len(p)+9 for p in typing),flush=True)
print('LIST BENCHMARK (same ROM/program/input, includes following command echo):')
for name,acks,wire in results:print(name,'ACK waits',acks,'wire bytes (requests + replies)',wire)
assert results[1][1] < results[0][1]
assert results[1][2] < results[0][2]

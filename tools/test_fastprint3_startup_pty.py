#!/usr/bin/env python3
# GPL-2.0-or-later. Diagnostic only: private PTY timings do not model USB hardware.
import os,time,select,statistics,argparse,tempfile
from test_basic_daemon import Run,frame
ap=argparse.ArgumentParser();ap.add_argument('--bin',required=True);args=ap.parse_args()
base=tempfile.mkdtemp(prefix='avb-startup-stress-')
os.makedirs(base,exist_ok=True)
for name in ('PAIR_FAKE','SAVE_DIR','GAMES_DIR','PIC_DIR','MODEM_DIR','PRINT_DIR'):
 p=base+'/'+name;os.makedirs(p,exist_ok=True);os.environ['AVB_'+name]=p
os.environ.update(AVB_HID='off',AVB_JOY='off',AVB_TTS='off')
r=Run(os.path.abspath(args.bin),['-U','off','-H','off','-a','off','-v','off'],{'AVB_LINK115200':'1'})
try:
 times=[];want=bytes.fromhex('7e052c0001c20051bb')
 for i in range(1000):
  start=time.monotonic();r.wp(frame(0x33,3));got=b''
  while len(got)<9:
   left=.25-(time.monotonic()-start)
   assert left>0,('timeout',i,got.hex())
   ready,_,_=select.select([r.m],[],[],left)
   assert ready,('no reply',i)
   got+=os.read(r.m,256)
  assert got==want,(i,got.hex())
  times.append((time.monotonic()-start)*1000)
  time.sleep((i%13)/1000)
 print('PASS 1000 no-switch requests, 250ms per-request bound',flush=True)
 print('PTY milliseconds: median %.3f max %.3f p99 %.3f'%(statistics.median(times),max(times),sorted(times)[989]),flush=True)
 print('Private daemon log:',r.logf,flush=True)
finally:r.stop()

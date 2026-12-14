#!/usr/bin/env python3
# GPL-2.0-or-later. Private PTY daemon + private headless renderer, no physical IO.
import argparse,os,subprocess,tempfile,time,select,statistics,mmap,struct,random
from pathlib import Path
from test_basic_daemon import Run,frame
p=argparse.ArgumentParser();p.add_argument('--bin',required=True);p.add_argument('--renderer',required=True);a=p.parse_args()
with tempfile.TemporaryDirectory(prefix='mirror-private-') as td:
 w=Path(td);name='/mirror-test-'+str(os.getpid())
 env={'AVB_LINK115200':'1','AVB_PAIR_FAKE':str(w/'pair'),'AVB_HID':'off','AVB_JOY':'off','AVB_GRAB_DIR':str(w/'grab'),'AVB_PRINT_DIR':str(w/'print'),'AVB_MODEM_DIR':str(w/'modem')}
 for key,folder in [('AVB_SAVE_DIR','save'),('AVB_GAMES_DIR','games'),('AVB_PIC_DIR','pic'),('AVB_SFX_DIR','sfx')]:env[key]=str(w/folder)
 (w/'pair').mkdir()
 r=Run(str(Path(a.bin).resolve()),['-U','off','-H','off','-a','off','-v',name],env)
 renderer=None
 def ask(c,*data):
  r.wp(frame(c,*data));b=r.read(1)
  assert len(b)>=4 and b[2]==c and sum(b[1:])%256==0,b.hex()
  return b[3:-1]
 try:
  assert ask(0x34,0,1)==b'\3'
  renderer=subprocess.Popen([str(Path(a.renderer).resolve()),'--bank',str(Path('testassets/video').resolve()),'--shm',name,'--headless',str(w/'render'),'--ticks','1200'],stdout=open(w/'renderer.log','w'),stderr=subprocess.STDOUT)
  for _ in range(50):
   if ask(0x0d)[1]&2:break
   time.sleep(.05)
  else:raise AssertionError('renderer not ready')
  assert ask(0x34,0,1)==b'\0'
  def timed(payload):
   start=time.perf_counter_ns();r.wp(frame(0x34,*payload));b=b''
   while len(b)<5:
    assert select.select([r.m],[],[],1)[0], 'ACK timeout'
    b+=os.read(r.m,5-len(b))
   assert b==frame(0x34,0),b.hex()
   return (time.perf_counter_ns()-start)/1e6
  for n in (2,32,128):
   values=[timed([2,0,0]+[65]*n) for _ in range(100)]
   values.sort()
   print('PTY roundtrip span',n,'median_ms',round(statistics.median(values),3),'p95_ms',round(values[94],3),'max_ms',round(values[-1],3),flush=True)
  # Read only our private ring: complete ACK confirms enqueue, tail confirms consumption.
  with open('/dev/shm'+name,'rb') as f, mmap.mmap(f.fileno(),0,access=mmap.ACCESS_READ) as ring:
   values=[];rng=random.Random(34)
   for _ in range(40):
    time.sleep(rng.uniform(.001,.025));start=time.perf_counter_ns()
    timed([2,0,0,65,66]);target=struct.unpack_from('<I',ring,12)[0]
    while struct.unpack_from('<I',ring,16)[0]!=target:
     assert (time.perf_counter_ns()-start)<1e9,'renderer timeout'
     time.sleep(.0002)
    values.append((time.perf_counter_ns()-start)/1e6)
   values.sort()
   print('PTY request to private renderer dequeue median_ms',round(statistics.median(values),3),'p95_ms',round(values[37],3),'max_ms',round(values[-1],3),flush=True)
  print('PTY excludes physical USB transport, CoCo scanning and HDMI scanout',flush=True)
 finally:
  if renderer and renderer.poll() is None:renderer.terminate();renderer.wait(5)
  r.stop()

#!/usr/bin/env python3
# GPL-2.0-or-later. Private PTY daemon + private headless renderer, no physical IO.
import argparse,os,subprocess,tempfile,time
from pathlib import Path
from test_basic_daemon import Run,frame
p=argparse.ArgumentParser();p.add_argument('--software-display',action='store_true');p.add_argument('--bin',required=True);p.add_argument('--renderer',required=True);a=p.parse_args()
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
  renderer=subprocess.Popen([str(Path(a.renderer).resolve()),'--bank',str(Path('testassets/video').resolve()),'--shm',name]+([] if a.software_display else ['--headless',str(w/'render'),'--ticks','1200']),env=dict(os.environ,SDL_VIDEODRIVER='dummy',SDL_RENDER_DRIVER='software') if a.software_display else None,stdout=open(w/'renderer.log','w'),stderr=subprocess.STDOUT)
  for _ in range(50):
   if ask(0x0d)[1]&2:break
   time.sleep(.05)
  else:raise AssertionError('renderer not ready')
  assert ask(0x34,0,1)==b'\0'
  for row in range(16):assert ask(0x34,1,row,*([65+row]*32))==b'\0'
  assert ask(0x34,2,1,255,65)==b'\0'
  assert ask(0x34,2,0,128,*range(128))==b'\0'
  assert ask(0x34,2,1,255,65,66)==b'\2'
  assert ask(0x34,3,1,1,224,2,65,66,0,0,1,67)==b'\0'
  assert ask(0x34,3,1,1,255,2,65)==b'\2'
  clock=ask(0x33,1,1,*b'CLOCK');assert clock[:4]==bytes([0,1,31,16])
  assert ask(0x34,1,4,*range(32))==b'\0'
  assert ask(0x33,2,1)==clock
  assert ask(0x34,1,16,*range(32))==b'\2'
  assert ask(0x34,0,0)==b'\0'
  time.sleep(.1);assert renderer.poll() is None, (w/'renderer.log').read_text()
  assert ask(0x34,0,1)==b'\0'
  assert ask(0x34,2,0,0,65)==b'\0'
  time.sleep(.1);assert renderer.poll() is None, (w/'renderer.log').read_text()
  renderer.terminate();renderer.wait(5);time.sleep(.6)
  assert ask(0x34,1,0,*range(32))==b'\3'
  assert r.p.poll() is None
  print('PASS full daemon + renderer: capability, rows, invalid row, CLOCK cache, disable, renderer loss',flush=True)
 finally:
  if renderer and renderer.poll() is None:renderer.terminate();renderer.wait(5)
  r.stop()

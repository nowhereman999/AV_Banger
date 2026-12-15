"""Real SDL dummy display resets with a fake DRM tree; no HDMI/audio hardware."""
import ctypes as C
import os, subprocess, tempfile, time
from pathlib import Path
from PIL import Image
root=Path(__file__).resolve().parents[1]
subprocess.run(['make','avbvideo'],cwd=root,check=True)
with tempfile.TemporaryDirectory() as t:
 w=Path(t); connector=w/'drm/card7-HDMI-A-1'; connector.mkdir(parents=True)
 status=connector/'status'; status.write_text('connected\n')
 edid=bytearray(128);edid[:8]=bytes.fromhex('00ffffffffffff00');edid[57]=0xfc;edid[59:72]=b'TEST DISPLAY\n'
 edid[127]=(-sum(edid))&255;(connector/'edid').write_bytes(edid)
 subprocess.run(['cc','-std=gnu11','-shared','-fPIC','src/video_link.c','avbvideo/display_watch.c','-o',w/'link.so'],cwd=root,check=True)
 l=C.CDLL(str(w/'link.so'));name=f'/avb-hotplug-{os.getpid()}'.encode();assert l.avbv_start(name)==0
 os.environ['AVB_TEST_DRM_ROOT']=str(w/'drm')
 label=C.create_string_buffer(32);l.display_name(label);assert label.value==b'TEST DISPLAY'
 (connector/'modes').write_text('1920x1080\n1024x768\n')
 x=C.c_int();y=C.c_int();assert l.display_preferred_size(C.byref(x),C.byref(y)) and (x.value,y.value)==(1920,1080)
 broken=bytearray(edid);broken[60]^=1;(connector/'edid').write_bytes(broken)
 l.display_name(label);assert label.value==b'DISPLAY NAME UNAVAILABLE'
 (connector/'edid').write_bytes(edid)
 def now():return int(time.clock_gettime(time.CLOCK_MONOTONIC)*1000)&0xffffffff
 def wait(fn,seconds=4):
  end=time.monotonic()+seconds
  while time.monotonic()<end:
   l.avbv_heartbeat(now())
   if fn():return
   time.sleep(.01)
  raise AssertionError('timeout: '+(w/'log').read_text())
 def pause(seconds):
  until=time.monotonic()+seconds
  wait(lambda:time.monotonic()>=until,seconds+1)
 def send(*v):l.avbv_send(now(),v[0],bytes(v[1:]),len(v)-1)
 def grab():
  out=(C.c_ubyte*8)();assert l.avbv_ask(now(),5,0,0,out,1500)==1
  files=sorted((w/'grab').glob('*.PNG'));assert files
  return Image.open(files[-1]).convert('RGB')
 log=(w/'log').open('w')
 env=dict(os.environ,AVB_TEST_SETUP_PATH=str(w/'setup'),SDL_VIDEODRIVER='dummy',SDL_RENDER_DRIVER='software',AVB_TEST_DRM_ROOT=str(w/'drm'))
 p=subprocess.Popen([root/'build/avbvideo','--shm',name,'--bank',w,'--grab',w/'grab'],env=env,stderr=log)
 try:
  l.avbv_serial_ready(2)
  wait(lambda:l.avbv_display_epoch()==1)
  initial=grab();assert initial.size==(1024,768)
  # Change advertised identity in place, then disconnect with active graphics.
  send(0x40,2,63);pause(.1);before=grab()
  assert before.getpixel((10,10))==(255,255,255)
  status.write_text('disconnected\n');(connector/'edid').write_bytes(b'');pause(1)
  assert l.avbv_alive(now()) and p.poll() is None
  epoch=l.avbv_display_epoch();pause(1);assert l.avbv_display_epoch()==epoch
  send(0x40,2,0);pause(.1);assert grab().getpixel((10,10))==(0,0,0)
  status.write_text('connected\n');(connector/'edid').write_bytes(edid)
  wait(lambda:l.avbv_display_epoch()==epoch+1);assert grab().getpixel((10,10))==(0,0,0)
  # Stable connection must not reset repeatedly; identity change must reset once.
  pause(1);assert l.avbv_display_epoch()==epoch+1
  edid[60]=ord('Z');edid[127]=0;edid[127]=(-sum(edid))&255
  (connector/'edid').write_bytes(edid);wait(lambda:l.avbv_display_epoch()==epoch+2)
  pause(1);assert l.avbv_display_epoch()==epoch+2
  # Mirror plane survives the same path without a new RUN MIRROR.
  send(0x41,3,0x90,0,1);pause(.1);mirror=grab().tobytes()
  status.write_text('disconnected\n');pause(1)
  status.write_text('connected\n');wait(lambda:l.avbv_display_epoch()==epoch+3)
  assert grab().tobytes()==mirror
  (w/'setup').mkdir()
  wait(lambda:'yielding display for setup' in (w/'log').read_text())
  pause(.6)
  assert l.avbv_alive(now()) and l.avbv_display_epoch()==epoch+3
  (w/'setup').rmdir()
  wait(lambda:l.avbv_display_epoch()==epoch+4)
  assert grab().tobytes()==mirror
  print('PASS setup released HDMI and restored the same mirror')
  print('PASS disconnect/reconnect, identity change, no repeated resets, live commands while absent, graphics/mirror retained')
 finally:
  p.terminate();p.wait(timeout=5);log.close();C.CDLL(None).shm_unlink(name)
 assert p.returncode==0

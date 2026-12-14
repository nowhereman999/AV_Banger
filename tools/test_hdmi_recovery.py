"""Linux private daemon with fake HDMI sink: modeset -> reopen, no live devices."""
import ctypes as C
import os, subprocess, tempfile, time
from pathlib import Path
from test_v1 import Daemon, ROOT
root=Path(ROOT)
with tempfile.TemporaryDirectory() as t:
 w=Path(t);name=f'/avb-hdmi-{os.getpid()}'
 (w/'probe.c').write_text('''#include "video_link.h"
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
static avbv_shared *s;
int attach(const char *n){int fd=shm_open(n,O_RDWR,0);if(fd<0)return 0;s=mmap(0,sizeof *s,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);close(fd);return s!=MAP_FAILED;}
void modeset(void){atomic_fetch_add(&s->display_epoch,1);}
unsigned channels(void){return atomic_load(&s->hdmi_channels);}
''')
 subprocess.run(['cc','-shared','-fPIC','-std=gnu11','-Isrc',w/'probe.c','-o',w/'probe.so'],cwd=root,check=True)
 lib=C.CDLL(str(w/'probe.so'))
 os.environ['COCOMIXER_TEST_USBDEV']='null'
 d=Daemon(str(root/'avbangerd'),str(w),extra=('-v',name,'-U','off','-H','2:test'))
 def log():return (w/'daemon-1.log').read_text()
 def wait(fn):
  until=time.monotonic()+5
  while time.monotonic()<until:
   if fn():return
   time.sleep(.05)
  raise AssertionError(log())
 try:
  assert lib.attach(name.encode());wait(lambda:lib.channels()==2)
  assert d.ask(0x10)==bytes([1,0])*5, 'HDMI must become default for every automatic bus'
  d.send(bytes([0x3B,1,0]))
  initial=log().count('output 8: HDMI')
  for i in range(2):
   before=d.frames();lib.modeset()
   wait(lambda:log().count('output 8: HDMI')==initial+i+1 and lib.channels()==2)
   assert d.frames()>before
   assert d.ask(1)[:2]==bytes([1,4])
   assert d.ask(0x10)==bytes([0,1])+bytes([1,0])*4, 'explicit route must survive reopen'
   time.sleep(1);assert log().count('output 8: HDMI')==initial+i+1
  assert log().count('gone (HDMI mode changed)')==2
  print('PASS HDMI reopen after each modeset, no repeated reopen, mixer and protocol remain live')
 finally:d.stop()

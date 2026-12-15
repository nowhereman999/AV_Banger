"""Readiness states and first-command takeover through the real live renderer."""
import ctypes as C
import os,subprocess,tempfile,time
from pathlib import Path
from PIL import Image
r=Path(__file__).resolve().parents[1]
subprocess.run(['make','avbvideo'],cwd=r,check=True)
with tempfile.TemporaryDirectory() as t:
 w=Path(t);lib=w/'link.so'
 subprocess.run(['cc','-std=gnu11','-shared','-fPIC','src/video_link.c','-o',lib],cwd=r,check=True)
 l=C.CDLL(str(lib));name=f'/avb-welcome-{os.getpid()}'.encode();assert l.avbv_start(name)==0
 def now():return int(time.clock_gettime(time.CLOCK_MONOTONIC)*1000)&0xffffffff
 def send(*v):l.avbv_send(now(),v[0],bytes(v[1:]),len(v)-1)
 release=w/'RELEASE_VERSION.md'
 model=w/'model'
 revision=w/'revision'
 tty=w/'tty'
 tty.mkdir()
 bus=w/'bus'
 bus.mkdir()
 def attach(port,product):
  parent=tty/port
  (parent/'device').mkdir(parents=True,exist_ok=True)
  (parent/'uevent').write_text('DRIVER=usb\nPRODUCT='+product+'\n')
 pictures=[]
 for state,command in [(0,None),(1,None),(2,None),(2,'audio'),(3,None),(2,'graphics'),(2,'mirror'),
                       (2,'moschip'),(2,'both'),(2,'unknown'),(1,'unplug'),(1,'replug'),(3,'gpio-usb'),
                       (1,'unbound'),(3,'crowded'),(1,'unrelated')]:
  if command=='unbound':
   (tty/'ttyUSB0').rename(w/'gone')
   interface=bus/'1-2:1.0'
   interface.mkdir()
   (interface/'uevent').write_text('PRODUCT=9710/7715/100\n')
  if command=='unrelated':(interface/'uevent').write_text('PRODUCT=2109/3431/400\n')
  if command=='moschip':attach('ttyUSB0','9710/7715/100')
  elif command=='both':attach('ttyACM0','67b/2303/400')
  elif command=='unknown':
   (tty/'ttyACM0').rename(w/'removed')
   attach('ttyUSB0','abcd/1234/100')
  elif state==2 and command is None:attach('ttyUSB0','67b/2303/400')
  elif state==3 and command is None:(tty/'ttyUSB0').rename(w/'disconnected')
  ticks='100' if command in ('unplug','replug') else '40'
  l.avbv_serial_ready(state);l.avbv_heartbeat(now())
  out=w/f'{state}-{command}'
  raw,model_label={
   'moschip':('Raspberry Pi 3 Model B Plus Rev 1.3','PI 3B+'),
   'both':('Raspberry Pi 5 Model B Rev 1.0','PI 5B'),
   'unknown':('Other board',''),
   'unplug':(None,''),
  }.get(command,('Raspberry Pi 4 Model B Rev 1.1','PI 4B'))
  code,ram={
   'moschip':('00a020d3','1GB'), 'both':('00e04171','16GB'),
   'unbound':('009020e0','512MB'), 'audio':('00c03111','4GB'),
   'gpio-usb':('00d03114','8GB'), 'replug':('00f03111',''),
   'unrelated':('00b0',''), 'unknown':('00b03111',''),
  }.get(command,('00b03111','2GB'))
  if command=='unbound':raw,model_label='Raspberry Pi 3 Model A Plus Rev 1.0','PI 3A+'
  if command is None and state==3:
   revision.unlink(missing_ok=True)
   ram=''
  else:revision.write_bytes(bytes.fromhex(code))
  if command!='audio' and raw and model_label and ram:model_label+=' '+ram
  if raw is None:model.unlink(missing_ok=True)
  else:model.write_bytes(raw.encode()+b'\0')
  version='V'*27 if command=='crowded' else 'V'*24 if command=='audio' else 'V'+(r/'VERSION').read_text().strip()
  release.write_text(version+'\n')
  if command=='crowded':model_label=''
  p=subprocess.Popen([r/'build/avbvideo','--shm',name,'--headless',out,'--ticks',ticks,'--bank',w],env=dict(os.environ,AVB_TEST_RELEASE_FILE=str(release),AVB_TEST_MODEL_FILE=str(model),AVB_TEST_REVISION_FILE=str(revision),AVB_TEST_TTY_ROOT=str(tty),AVB_TEST_USB_BUS=str(bus)))
  try:
   end=time.monotonic()+3
   while time.monotonic()<end:
    l.avbv_heartbeat(now())
    if l.avbv_alive(now()):break
    time.sleep(.005)
   else:raise AssertionError('renderer never attached')
   if command=='unplug':(tty/'ttyUSB0').rename(w/'unplugged')
   if command=='replug':attach('ttyUSB0','67b/2303/400')
   # Fresh MUSIC 201/BASIC MODE emits neutral scene cleanup on the video bus.
   if command in ('audio','graphics','mirror'):
    send(0x40,5,0,0)
    send(0x40,11,0,0,0,0)
   if command=='audio':
    send(0x41,2,0xA8,1)  # STOP also stops any movie
    send(0x40,5,0,0)
    send(0x40,11,0,0,0,0)
   if command=='graphics':send(0x40,2,63)
   if command=='mirror':send(0x41,3,0x90,0,1)
   if command in ('graphics','mirror'):l.avbv_serial_ready(1) # must not cover user output again
   while p.poll() is None:l.avbv_heartbeat(now());time.sleep(.01)
   assert p.returncode==0
   im=Image.open(out/'last.png').convert('RGB');pictures.append(im.copy())
   if command not in ('graphics','mirror'):
    assert im.size==(1024,768)
    if state==2 and command is None and os.environ.get('AVB_WELCOME_PREVIEW'):im.save(os.environ['AVB_WELCOME_PREVIEW'])
    red,green,blue=im.split()
    assert not blue.getbbox()
    def row(n,channel=im):return channel.crop((0,n*48,1024,(n+1)*48))
    def columns(n):
     return [i for i in range(32) if row(n).crop((32*i,0,32*i+32,48)).getbbox()]
    def centered(n,text):
     start=(32-len(text))//2
     assert columns(n)==[start+i for i,ch in enumerate(text) if ch!=' ']
    centered(0,'AV_BANGER')
    for n in (6,9,10):assert columns(n)[0]==0
    for n,label in ((2,'DISPLAY NAME:'),(3,'  RESOLUTION:'),(4,'AUDIO DEVICE:')):
     assert [x for x in columns(n) if x<=14]==[i for i,c in enumerate(label) if c!=' ']+[14]
     assert row(n).crop((384,0,416,48)).tobytes()==row(2).crop((384,0,416,48)).tobytes()
    if columns(7):assert columns(7)[0]==0
    footer=model_label.ljust(32-len(version))+version
    if not Path('/run/avb-smb-active').exists():
     assert columns(6)==[i for i,c in enumerate('FILE SHARING: OFF') if c!=' ']
    assert columns(15)==[i for i,c in enumerate(footer) if c!=' ']
    if model_label:assert row(15,green).crop((0,0,len(model_label)*32,48)).getextrema()==(0,170)
    assert row(15,green).crop(((32-len(version))*32,0,1024,48)).getextrema()==(0,170)
    assert row(15,green).getextrema()==(0,170) and not row(15,red).getbbox()
    extra=int(command in ('both','unbound','crowded'))+int(state==3)
    for n in (1,5,8):assert not columns(n)
    if extra<2:assert not columns(11+extra)
    extra=min(1,extra)
    centered(12+extra,'RUN YOUR COCO MIRROR PROGRAM')
    centered(13+extra,'OR SEND PRINT #-2 COMMANDS')
    status='USB SERIAL PORT: READY' if state==2 else 'USB SERIAL PORT: NOT READY'
    assert columns(9)==[i for i,c in enumerate(status) if c!=' ']
    pending=command in ('replug','gpio-usb','unbound','crowded')
    for n in range(16):
     rr,gg=row(n,red),row(n,green)
     if n in (9,10) or (n==11 and command in ('unbound','crowded')):
      if pending:assert rr.getbbox() and rr.tobytes()==gg.tobytes()
      elif state!=2:assert rr.getbbox() and not gg.getbbox()
      else:assert gg.getbbox() and not rr.getbbox()
     else:assert not rr.getbbox()
    label=row(10,green).tobytes()
    if state==2 and command is None:prolific=label
    if command=='moschip':
     moschip=label
     assert moschip!=prolific
    if command=='both':assert {label,row(11,green).tobytes()}=={prolific,moschip}
    if command=='unknown':assert label not in (moschip,prolific)
    if pending:assert label==(moschip if command in ('unbound','crowded') else prolific)
    if os.environ.get('AVB_WELCOME_CAPTURES'):
     im.save(Path(os.environ['AVB_WELCOME_CAPTURES'])/f'{state}-{command}.png')
   elif command=='graphics':assert im.size!=(1024,768) and im.getpixel((10,10))==(255,255,255)
   else:assert im.size==(1024,768) and not im.getbbox()
  finally:
   if p.poll() is None:p.terminate();p.wait()
 assert pictures[0].tobytes()==pictures[1].tobytes()  # no USB before or after daemon startup
 C.CDLL(None).shm_unlink(name)
 print('PASS audio-only sessions, starting/waiting/ready/GPIO screens, red missing, yellow pending/unbound, green Prolific, MosChip, both, unknown, unplug/replug, graphics and mirror takeover')

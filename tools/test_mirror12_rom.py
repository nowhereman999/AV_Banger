#!/usr/bin/env python3
# GPL-2.0-or-later. Real CoCo1/2 ROM + independently clocked UART socket.
from pathlib import Path
import argparse,socket,threading,subprocess,sys,os,re
from test_fastprint3 import build_lib,feed,frame
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'coco'))
from mkbasdsk import dsk,basic_file
p=argparse.ArgumentParser();p.add_argument('--out',type=Path,required=True);p.add_argument('--rom-dir',type=Path,required=True);p.add_argument('--xroar',type=Path,required=True);a=p.parse_args()
lib=build_lib(a.out/'backend')
for model in (2,1):
 if os.environ.get("M12_MODEL") and model!=int(os.environ["M12_MODEL"]):continue
 for ram in (64,32,16):
  name=f'M{model}R{ram}';w=a.out/name;base=min(ram,32)*1024-(4672 if model==2 else 4352);lib.test_init()
  sd=w/'sd';sd.mkdir(exist_ok=True);(sd/'STARTUP.CFG').write_text('0=TEST.DSK\r\n');(sd/'TEST.DSK').write_bytes((a.out/(name+'.DSK')).read_bytes())
  (w/'end.ram').unlink(missing_ok=True)
  left,right=socket.socketpair();left.settimeout(.1);stop=False;raw=bytearray();calls=[];grid=bytearray(512);controls=[];cursor_frames=0
  scenario=os.environ.get('M12_CASE','edit')
  reboot={'down':False,'count':0,'probes':0,'startup_probes':0}
  if scenario.startswith('menu'):
   demo=(w/'MIRTEST.BAS').read_text().replace('70 K$=INKEY$', '70 READ K$').replace('FOR I=1 TO3000','FOR I=1 TO1')+'1000 DATA "'+scenario[-1]+'"\n'
   (sd/'TEST.DSK').write_bytes(dsk([('MIRROR','BIN',2,0,(w/'MIRROR.BIN').read_bytes()),('MIRROR','BAS',0,0,basic_file((w/'MIRROR.BAS').read_text())),('MIRTEST','BAS',0,0,basic_file(demo))]+[(mode,'BAS',0,0,basic_file((w/(mode+'.BAS')).read_text())) for mode in ('FAST','NORMAL')]))
  def serve():
   global cursor_frames
   buf=bytearray()
   while not stop:
    try:v=left.recv(4096)
    except socket.timeout:continue
    except OSError:break
    if not v:break
    raw.extend(v);buf.extend(v)
    while len(buf)>=4:
     if buf[0]!=126:del buf[0];continue
     n=buf[1]+4
     if len(buf)<n:break
     q=bytes(buf[:n]);del buf[:n]
     if sum(q[1:])&255:continue
     cmd=q[2];d=q[3:-1];calls.append((cmd,d.hex()));r=None
     if cmd==0x33 and d==bytes([0]):
      reboot['startup_probes']+=1
      if scenario=='startup-retry' and reboot['startup_probes']==1:continue
     if scenario=='startup-retry' and reboot['startup_probes']==1:continue
     if scenario=='absent':continue
     if scenario in ('peer-reboot','peer-offline') and reboot['down']:
      if scenario=='peer-reboot' and cmd==0x33 and d==bytes([0]):
       reboot['down']=False;reboot['probes']+=1
      else:continue
     if cmd==0x33:
      if d==bytes([5,2,0xe1,0x00,0x53]) or d==bytes([6,0x53]):r=frame(cmd,[0,0x53])
      elif d==bytes([7]):r=frame(cmd,[0])
      else:r=feed(lib,q)
     elif cmd==0x34:
      if d[0]==0:controls.append(d[1])
      elif d[0]==3:
       shift=d[1]*32
       if shift:grid[:]=grid[shift:]+bytes([96])*shift
       i=2
       while i<len(d):
        off=int.from_bytes(d[i:i+2],'big');n=d[i+2];grid[off:off+n]=d[i+3:i+3+n];i+=n+3
      if scenario=='cursor' and any(c & 0x8f == 0x8f for c in grid):cursor_frames+=1
      r=frame(cmd,[0])
     if r:left.sendall(r)
     if scenario in ('peer-reboot','peer-offline') and cmd==0x33 and d[2:]==b'CLOCK' and reboot['count']<3:
      reboot['count']+=1;reboot['down']=True;lib.test_init();grid[:]=bytes([96])*512
  t=threading.Thread(target=serve,daemon=True);t.start()
  commands=['RUN"MIRROR"','NEW','10 PRINT "HELLO HDMI"','20 PRINT #-2,"CLOCK"','30 END','LIST','RUN',f'EXEC {base+6}', f'POKE1536,32:POKE1537,254:EXEC {base+6}:EXEC1536']
  scenario=os.environ.get('M12_CASE','edit')
  if scenario=='cursor':
   commands=['RUN"MIRROR"','POKE148,1','PRINT "CURSOR CHECK"','PRINT #-2,"CLOCK"',f'POKE1536,32:POKE1537,254:EXEC {base+6}:EXEC1536']
  elif scenario=='graphics':
   commands=['RUN"MIRROR"','NEW',f'10 EXEC {base+9}','20 PRINT #-2,"CLOCK"',f'30 IF PEEK({base+21})<>0 THEN POKE1538,238','40 END','RUN',f'IF PEEK({base+21})<>1 THEN POKE1538,238','PRINT #-2,"CLOCK"',f'IF USR0(0)<2020 THEN POKE1538,238',f'POKE1536,32:POKE1537,254:EXEC {base+6}:EXEC1536']
  elif scenario=='break':
   commands=['RUN"MIRROR"','NEW',f'10 EXEC {base+9}','20 GOTO20','RUN','\x1b\x1b','PRINT #-2,"CLOCK"',f'POKE1536,32:POKE1537,254:EXEC {base+6}:EXEC1536']
  elif scenario=='input':
   commands=['RUN"MIRROR"','NEW','10 INPUT A$','20 IF A$<>"AC" THEN POKE1538,238','30 PRINT #-2,"CLOCK"','RUN','AB\x08C',f'POKE1536,32:POKE1537,254:EXEC {base+6}:EXEC1536']
  elif scenario=='memory':
   commands=['RUN"MIRROR"','NEW','10 DIM A(600):A(600)=1234','20 IF A(600)<>1234 THEN POKE1538,238:END','30 PRINT #-2,"CLOCK"','40 POKE1538,239:END','SAVE"MEMTEST"','NEW','LOAD"MEMTEST"','LIST','RUN',f'POKE1536,32:POKE1537,254:EXEC {base+6}:EXEC1536']
  elif scenario in ('peer-reboot','peer-offline'):
   commands=['RUN"MIRROR"','PRINT #-2,"CLOCK"','RUN"MIRROR"']
   if scenario=='peer-reboot':commands+=['PRINT #-2,"CLOCK"','RUN"MIRROR"','PRINT #-2,"CLOCK"','RUN"MIRROR"','PRINT #-2,"CLOCK"']
   commands += [f'POKE1536,32:POKE1537,254:EXEC {base+6}:EXEC1536']
  elif scenario=='ownership':
   commands=['RUN"MIRROR"',f'POKE359,57:EXEC {base+3}:IF PEEK({base+18})<>230 OR PEEK({base+19})<>1 THEN POKE1538,238','POKE359,126','PRINT #-2,"CLOCK"',f'POKE1536,32:POKE1537,254:EXEC {base+6}:EXEC1536']
  elif scenario=='reload':
   commands=['RUN"MIRROR"','RUN"MIRROR"','PRINT #-2,"CLOCK"',f'POKE1536,32:POKE1537,254:EXEC {base+6}:EXEC1536']
  elif scenario.startswith('menu'):
   commands=['RUN"MIRROR"','RUN"MIRTEST"']
   if scenario=='menu2':commands+=['\x1b\x1b']
   commands+=['PRINT #-2,"CLOCK"',f'POKE1536,32:POKE1537,254:EXEC {base+6}:EXEC1536']
  elif scenario=='absent':
   commands=['RUN"MIRROR"','POKE1536,32:POKE1537,254:EXEC1536']
  elif scenario=='remove':
   commands=['RUN"MIRROR"',f'EXEC {base+3}','PRINT "REMOVED"','POKE1536,32:POKE1537,254:EXEC1536']
  if os.environ.get('M12_SPEED')=='fast':
   expanded=[]
   for command in commands:
    expanded.append(command)
    if command=='RUN"MIRROR"':expanded.append('RUN"FAST"')
   commands=expanded
  if scenario=='speed-normal':
   commands=['RUN"MIRROR"','RUN"FAST"','RUN"NORMAL"','PRINT #-2,"CLOCK"',f'POKE1536,32:POKE1537,254:EXEC {base+6}:EXEC1536']
  if scenario=='speed-switch':
   commands=['RUN"MIRROR"','NEW',f'10 FOR I=1 TO 50:EXEC {base+26}:PRINT #-2,"CLOCK":EXEC {base+29}:PRINT #-2,"CLOCK":NEXT', 'RUN',f'EXEC {base+26}',f'POKE1536,32:POKE1537,254:EXEC {base+6}:EXEC1536']
  text='\r'*64+''.join(' '*64+x+'\r' for x in commands)
  args=[str(a.xroar),'-c','/dev/null','-ui','null','-ao','null','-machine','coco2b' if model==2 else 'coco','-tv-type','ntsc','-ram',str(ram),'-bas',str(a.rom_dir/('bas13.rom' if model==2 else os.environ.get('M12_BAS','bas12.rom'))),'-extbas',str(a.rom_dir/os.environ.get('M12_EXT','extbas11.rom')),'-cart','cocosdc','-cart-rom',str(a.rom_dir/'sdcdos.rom'),'-sdc-root',str(sd),'-no-ratelimit','-timeout','160','-trap',os.environ.get('M12_TRAP','pc=0x0600'),'-trap-range',os.environ.get('M12_RANGE','1'),'-trap-snap',str(w/'end.ram'),'-trap-timeout','0','-type',text,'-serial-fd',str(right.fileno())]
  if os.environ.get("M12_REALTIME"):args.remove("-no-ratelimit")
  if os.environ.get("M12_TRACE"):args += ["-trap",os.environ["M12_TRACE"],"-trap-trace-n","50"]
  try:r=subprocess.run(args,pass_fds=(right.fileno(),),capture_output=True,timeout=120)
  finally:stop=True;right.close();left.close();t.join(1)
  (w/'emulator.log').write_bytes(r.stdout+r.stderr);(w/'serial.hex').write_text(raw.hex());(w/'events.txt').write_text(repr(calls))
  assert (w/'end.ram').exists(),(name,r.stderr[-1000:])
  if os.environ.get('AVB_SPEED_AUDIT'):
   match=re.search(rb'AVB_SPEED_AUDIT io=(\d+) bad=(\d+) fast=(\d+) changes=(\d+) final=(\d+)',r.stderr)
   assert match,(name,'missing SAM audit')
   io,bad,fast,changes,rate=map(int,match.groups())
   assert io>0 and bad==0,(name,match.group(),r.stderr[-1200:])
   if os.environ.get('M12_SPEED')=='fast' and scenario not in ('absent','peer-offline'):
    assert fast>0 and changes>1,(name,match.group())
    assert rate==(0 if scenario in ('remove','ownership','speed-normal') else 1),(name,match.group())
   if scenario=='speed-switch':assert changes>190 and rate==1,(name,match.group())
  data=(w/'end.ram').read_bytes();assert data[25:27]==bytes([data[188],1]),'graphics pages not released'
  if os.environ.get('AVB_SPEED_AUDIT'):assert data[base+32]==rate,'mode flag differs from actual final clock'
  if scenario=='input':assert data[1538]!=238,'INPUT/backspace changed'
  if scenario=='memory':assert data[1538]==239,'large array/save/load failed'
  screen=data[1024:1536];(w/'screen.txt').write_text(''.join(chr((c&63)+(64 if c&63<32 else 0)) for c in screen))
  print(name,'RAM',len(data),'status',list(data[base+18:base+22]),'calls',len(calls),flush=True)
  if scenario=='absent':
   assert data[base+18]==226 and data[base+19]==0
   assert reboot['startup_probes']==2, reboot
   print('PASS',name,'absent peer fails without installation',flush=True);continue
  if scenario=='peer-offline':
   assert data[base+18]==226 and data[base+19]==0,(name,list(data[base+18:base+22]))
   sym=dict((l.split()[0],int(l.split()[-1][1:],16)) for l in (w/'MIRROR.sym').read_text().splitlines() if ' EQU $' in l)
   for hook,old in [(0x167,'oldout'),(0x16a,'oldin'),(0x182,'oldline')]:
    assert data[hook:hook+3]==data[sym[old]:sym[old]+3], 'offline recovery did not restore saved BASIC hooks'
   print('PASS',name,'offline retry leaves BASIC hooks detached',flush=True);continue
  if scenario=='startup-retry':assert reboot['startup_probes']==2,reboot
  if scenario=='peer-reboot':
   assert reboot['count']==3 and reboot['probes']==3,reboot
  if scenario=='remove':
   sym=dict((l.split()[0],int(l.split()[-1][1:],16)) for l in (w/'MIRROR.sym').read_text().splitlines() if ' EQU $' in l)
   for hook,old in [(0x167,'oldout'),(0x16a,'oldin'),(0x182,'oldline')]:assert data[hook:hook+3]==data[sym[old]:sym[old]+3]
   assert data[base+18]==0 and data[base+19]==0 and data[base+21]==0
   print('PASS',name,'owned hook removal',flush=True);continue
  if scenario=='ownership':assert data[1538]!=238,'foreign hook ownership not preserved'
  if scenario=='graphics':
   assert data[1538]!=238,'graphics visibility/USR check failed'
   assert controls==[1,0,1],controls
  assert data[base+18:base+22]==bytes([0,1,0,1]),(name,(w/'screen.txt').read_text())
  assert grid==screen,'screen mismatch'
  if scenario=='cursor':
   assert cursor_frames>0,'ROM cursor never reached HDMI mirror'
   assert not any(c & 0x8f == 0x8f for c in grid),'stale cursor remained after key return'
  assert any(c==0x33 and bytes.fromhex(d)[2:]==b'CLOCK' for c,d in calls)
  print('PASS',name,scenario+'/CLOCK/mirror',flush=True)

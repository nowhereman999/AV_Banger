# GPL-2.0-or-later. Disposable SDC disk + XRoar socket peer, never real hardware.
from pathlib import Path
import sys,subprocess,socket,threading,time,os
REPO=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(REPO/'coco'))
from mkbasdsk import dsk,basic_file
ROOT=Path(os.environ['AVBFP_TEST_WORK'])
ROM=Path(os.environ['AVBFP_ROM_DIR'])
XROAR=os.environ['AVBFP_XROAR']
def frame(cmd,data):
 b=bytes([len(data),cmd])+bytes(data);return b'\x7e'+b+bytes([-sum(b)&255])
def run(name,commands,ram=128,peer=True,realtime=False,program=None,loader=False,trap="0x7000",loader_text=None,diagnostic_corrupt=False,exit_reply=True,diagnostic_drop_at=0,extra_files=(),boot_commands=None,emu_timeout=90,mirror_peer=None,stale_fast=False,probe_drop_count=0):

 w=ROOT/name;w.mkdir(exist_ok=True);sd=w/'sd';sd.mkdir(exist_ok=True)
 (w/'end.ram').unlink(missing_ok=True)
 files=[('AVBFPST','BIN',2,0,(ROOT/'AVBFPST.BIN').read_bytes()),('AVBFPC3','BIN',2,0,(ROOT/'AVBFPC3.BIN').read_bytes())]
 files.append(('AVBFP3','BAS',0,0,basic_file(loader_text or (REPO/'coco/fastprint3/AVBFP3.BAS').read_text())))
 files.extend(extra_files)
 if program:files.append(('FPTST','BAS',0,0,basic_file(program)))
 (sd/'TEST.DSK').write_bytes(dsk(files));(sd/'STARTUP.CFG').write_text('0=TEST.DSK\r\n')
 a,b=socket.socketpair();a.settimeout(.1);stop=False;events=[];raw=bytearray()
 def server():
  buf=bytearray();diag_n=0;probe_n=0
  while not stop:
   try:d=a.recv(4096)
   except socket.timeout:continue
   except OSError:break
   if not d:break
   raw.extend(d);buf.extend(d)
   while len(buf)>=4:
    if buf[0]!=126:del buf[0];continue
    n=buf[1]+4
    if len(buf)<n:break
    q=bytes(buf[:n]);del buf[:n]
    if sum(q[1:])&255:continue
    cmd=q[2];payload=q[3:-1]
    if cmd==0x34 and mirror_peer is not None:
     events.append((cmd,payload.hex()))
     ans=mirror_peer(payload)
     if ans is not None:a.sendall(frame(cmd,ans))
     continue
    if cmd==0x33 and payload==b'\0':
     probe_n+=1
     if probe_n<=probe_drop_count:
      events.append((cmd,payload.hex()));continue
    if cmd==0x33 and payload==b'\3' and peer:
     diag_n+=1
     if diag_n==diagnostic_drop_at:continue
     ans=bytearray.fromhex('7e052c0001c20051bb')
     if diagnostic_corrupt:ans[-1]=238
     a.sendall(ans);continue
    if cmd==0x33 and payload==b"\4" and peer:
     if exit_reply and peer:a.sendall(frame(cmd,[0]))
     continue
    events.append((cmd,payload.hex()))
    if not peer:continue
    if cmd==0x2c:ans=bytes([0,1,0xc2,0,payload[-1]])
    elif cmd==0x2d:ans=bytes([0,1,0xc2,0])
    elif cmd==0x33 and payload==b'\0':ans=bytes([0,0,1,96])
    elif cmd==0x33 and len(payload)>=2:ans=peer(payload) if callable(peer) else bytes([0,payload[1],0,0])+bytes(32)
    else:continue
    if ans is not None:a.sendall(frame(cmd,ans))
 t=threading.Thread(target=server,daemon=True);t.start()
 boot=['LOADM"AVBFPST"','EXEC &HFA12','LOADM"AVBFPC3"','EXEC &HFA15']
 if boot_commands is not None:boot=list(boot_commands)
 lines=(['RUN"AVBFP3"'] if loader else boot)+[*commands,'POKE28672,32:POKE28673,254:EXEC28672']
 text='\r'*64+''.join(' '*64+x+'\r' for x in lines)
 args=[XROAR,'-c','/dev/null','-ui','null','-ao','null','-machine','coco3','-ram',str(ram),'-extbas',str(ROM/'coco3.rom'),'-cart','cocosdc','-cart-rom',str(ROM/'sdcdos.rom'),'-sdc-root',str(sd),'-no-ratelimit','-timeout',str(emu_timeout),'-trap','pc='+trap,'-trap-range','1','-trap-snap',str(w/'end.ram'),'-trap-timeout','0','-type',text,'-serial-fd',str(b.fileno())]
 try:
  if realtime:args.remove('-no-ratelimit')
  p=subprocess.run(args,pass_fds=(b.fileno(),),capture_output=True,timeout=120,env=dict(os.environ,AVB_TEST_SKIP_RATE_ACKS='32',AVB_TEST_STALE_FAST='1' if stale_fast else '0'))
 finally:stop=True;b.close();a.close();t.join(1)
 (w/'log.txt').write_bytes(p.stdout+p.stderr);(w/'serial.hex').write_text(raw.hex());(w/'events.txt').write_text(repr(events))
 print(name,'rc',p.returncode,'frames',len(events),'raw',raw[:50].hex())
 if not (w/'end.ram').exists():print((p.stdout+p.stderr)[-1000:].decode());return None,events
 data=(w/'end.ram').read_bytes();mask=len(data)-1
 print('status',data[0x7fa1b&mask],'active',data[0x7fa1c&mask],'hook',data[0x70167&mask:0x7016a&mask].hex())
 screen='\n'.join(''.join(chr((c&63)+(64 if c&63<32 else 0)) for c in data[i:i+32]) for i in range(0x70400&mask,0x70600&mask,32))
 (w/'screen.txt').write_text(screen);print(screen)
 return data,events

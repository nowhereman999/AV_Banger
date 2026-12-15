#!/usr/bin/env python3
# GPL-2.0-or-later. Exercise PAIR from the built disks with simulated Bluetooth.
from pathlib import Path
import argparse, os, socket, struct, subprocess, tempfile, threading
from test_fastprint3 import frame

def reply(d, history):
    line=d[2:]
    if line == b'REMOTE':
        connected=b'PAIR YES' in history
        payload=struct.pack('>4H',116 if connected and history[-1]==b'PAIR YES' else 0,0,0,connected)
    elif line in (b'PAIR PAD',b'PAIR'):
        payload=struct.pack('>3H',10,59,16)+b'NVIDIA SHIELD RE'+struct.pack('>H',4)+bytes(8)
    elif line==b'PAIR YES':
        payload=struct.pack('>4H',2,0,0,0)
    else:
        return bytes([0,d[1],0,0])+bytes(32)
    history.append(line)
    return bytes([0,d[1],0x2f if line==b'REMOTE' else 0x2a,len(payload)])+payload.ljust(32,b'\0')

def serve(sock,history):
    buf=bytearray()
    while data:=sock.recv(4096):
        buf.extend(data)
        while len(buf)>=4:
            if buf[0]!=126:
                del buf[0]
                continue
            size=buf[1]+4
            if len(buf)<size:break
            packet=bytes(buf[:size])
            del buf[:size]
            if sum(packet[1:])&255:continue
            cmd=packet[2]
            d=packet[3:-1]
            if cmd==0x34:
                r=[0]
            elif cmd==0x2c:r=[0,1,194,0,d[-1]]
            elif cmd==0x2d:r=[0,1,194,0]
            elif cmd!=0x33:continue
            elif d==bytes([0]):r=[0,0,1,96]
            elif d==bytes([3]):
                sock.sendall(bytes.fromhex('7e052c0001c20051bb'))
                continue
            elif d[0] in (5,6):r=[0,0x53]
            elif d[0]==1:r=reply(d,history)
            else:r=[0]
            sock.sendall(frame(cmd,r))

def test(a,name,sd):
    (sd/'TEST.DSK').write_bytes((a.out/(name+'.DSK')).read_bytes())
    (sd/'STARTUP.CFG').write_text('0=TEST.DSK\r\n')
    snap=sd/'end.ram'
    if name=='AVBMIR3':
        model=['coco3','-ram','128','-extbas',str(a.rom_dir/'coco3.rom')]
        loader='AVBMIR3'
    else:
        second=name[1]=='2'
        model=['coco2b' if second else 'coco','-tv-type','ntsc','-ram',name[3:],'-bas',str(a.rom_dir/('bas13.rom' if second else 'bas12.rom')),'-extbas',str(a.rom_dir/'extbas11.rom')]
        loader='MIRROR'
    # CoCo 3 ROM also consumes the emulator's queued keys during BREAK checks.
    # Pad the intervening ROM polls, issuing each command key only once.
    text='\r'*64+' '*64+f'RUN"{loader}"\r'+' '*64+'RUN"PAIR"\r'+(' '*50+'P'+' '*800+'Y'+' '*457+'Q'+'\r' if name=='AVBMIR3' else 'P Y   Q')+' '*40+'POKE1536,32:POKE1537,254:EXEC1536\r'
    history=[]
    left,right=socket.socketpair()
    with left,right:
        thread=threading.Thread(target=serve,args=(left,history),daemon=True)
        thread.start()
        args=[str(a.xroar),'-c','/dev/null','-ui','null','-ao','null','-machine',*model,'-cart','cocosdc','-cart-rom',str(a.rom_dir/'sdcdos.rom'),'-sdc-root',str(sd),'-no-ratelimit','-timeout','50','-trap','pc=0x0600','-trap-range','1','-trap-snap',str(snap),'-trap-timeout','0','-type',text,'-serial-fd',str(right.fileno())]
        p=subprocess.run(args,pass_fds=(right.fileno(),),capture_output=True,timeout=120,env=dict(os.environ,AVB_TEST_SKIP_RATE_ACKS='32'))
        right.close()
        thread.join(1)
    assert snap.exists(),(name,history[:12],p.stderr[-400:])
    ram=snap.read_bytes()
    start=(0x70400 & (len(ram)-1)) if name=='AVBMIR3' else 1024
    screen=''.join(chr(64+(v&63) if v&63<32 else v&63) for v in ram[start:start+512])
    assert [x for x in history if x!=b'PAIR'][:4]==[b'REMOTE',b'PAIR PAD',b'PAIR YES',b'REMOTE'] and 'POWER' in screen and '116' in screen,(name,history[:12],screen)
    print(name,'PASS',flush=True)

if __name__=='__main__':
    parser=argparse.ArgumentParser()
    for flag in ('out','rom-dir','xroar'):parser.add_argument('--'+flag,type=Path,required=True)
    args=parser.parse_args()
    for disk in ('AVBMIR3','M1R32','M1R16','M1R64','M2R16','M2R32','M2R64'):
        with tempfile.TemporaryDirectory() as tmp:test(args,disk,Path(tmp))

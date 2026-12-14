#!/usr/bin/env python3
"""GPL-2.0-or-later. Silent fast-PRINT integration against a private full Linux daemon and PTY."""
import argparse, pathlib, struct, tempfile, termios, time
from test_basic_daemon import Run, frame

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--bin', required=True)
    args=ap.parse_args()
    with tempfile.TemporaryDirectory(prefix='fp-pair-') as fake:
        r=Run(str(pathlib.Path(args.bin).resolve()), ['-U','off','-H','off','-a','off','-v','off'],
              {'AVB_LINK115200':'1','AVB_PAIR_FAKE':fake,'AVB_HID':'off','AVB_JOY':'off'})
        print('Private daemon log:',r.logf,flush=True)
        def ask(cmd,*data):
            r.wp(frame(cmd,*data)); b=r.read(1.0)
            assert len(b)>=4 and b[0]==126 and b[2]==cmd and len(b)==b[1]+4 and sum(b[1:])%256==0,b.hex()
            return b[3:-1]
        def line(seq,text):
            b=ask(0x33,1,seq,*text.encode('ascii'))
            assert len(b)==36 and b[1]==seq,b.hex()
            return b
        try:
            caps=ask(0x1e); assert len(caps)==2 and int.from_bytes(caps,'big')&0x0400
            assert ask(0x33,0)==bytes([0,0,1,96])
            for _ in range(32):
                r.wp(frame(0x33,3)); assert r.read(1.0)==bytes.fromhex('7e052c0001c20051bb')
                assert r.speed()==termios.B38400
            print('PASS 32 exact ACK diagnostic replies without baud change',flush=True)
            assert ask(0x2c,1,0xc2,0,2,0x17,0x51)==bytes([0,1,0xc2,0,0x51])
            assert r.wait_speed(termios.B115200)
            assert ask(0x2d,0x51,0xae)==bytes([0,1,0xc2,0])
            assert r.wait_log('115200 confirmed')
            print('PASS full daemon: capability/probe and existing 115200 handshake',flush=True)
            for i in range(1,257):
                b=line(i&255,'CLOCK')
                assert b[:4]==bytes([0,i&255,0x1f,16])
                year,month,day,weekday,hour,minute,second,tz=struct.unpack('>8h',b[4:20])
                assert 2020<=year<=2199 and 1<=month<=12 and 1<=day<=31
                assert 0<=weekday<=6 and 0<=hour<=23 and 0<=minute<=59 and 0<=second<=60
            cached=b
            time.sleep(1.1)
            assert line(0,'CLOCK')==cached
            assert line(0,'DATE')[0]==5
            assert line(1,'CLOCK:NOTAWORD')[0]==2
            assert line(2,'MODEM')[0]==3
            assert line(3,' '*91+'CLOCK')[0]==0
            assert line(4,' '*92+'CLOCK')[0]==2
            assert line(5,'WAIT SFX')[0]==0
            assert line(6,'WAIT SFX:CLOCK')[0]==3
            assert line(7,'BAUD 600')[0]==0 and r.speed()==termios.B115200
            print('PASS full daemon: 256 queries, wrap, cache, limits, rejection, WAIT and BAUD semantics',flush=True)
            time.sleep(6)
            assert line(8,'CLOCK')[0]==0 and r.speed()==termios.B115200
            r.c.sendall(frame(0x33,4))
            assert r.c.recv(64)==frame(0x33,3) and r.speed()==termios.B115200
            assert ask(0x33,4)==bytes([0])
            assert r.wait_log('fast PRINT exit acknowledged')
            assert r.wait_speed(termios.B38400,2.0)
            assert ask(0x0b,0x51)==b'Q'
            assert ask(0x33,4)==bytes([3])
            print('PASS explicit exit without BREAK returns startup rate; duplicate rejected',flush=True)
            for _ in range(3):
                r.w(b'\xff\x00\x00'); time.sleep(.004)
            assert r.wait_log('link: BASIC 600')
            r.w(b'ASIC MODE\r')
            assert r.wait_log('link: BASIC MODE at 600')
            r.w(b'CLOCK\r'); legacy=r.read(2.0)
            assert len(legacy)==21 and legacy[:4]==bytes.fromhex('ff7e101f'),legacy.hex()
            assert sum(legacy[2:])%256==0 and 2020<=int.from_bytes(legacy[4:6],'big')<=2199
            r.w(b'\xff\x00\x00')
            assert r.wait_log('ML hello') and r.wait_speed(termios.B38400)
            assert ask(0x0b,0x51)==b'Q'
            print('PASS legacy BASIC 600 CLOCK after explicit exit, then ML startup recovery',flush=True)
            assert ask(0x2c,1,0xc2,0,2,0x17,0x51)==bytes([0,1,0xc2,0,0x51])
            assert r.wait_speed(termios.B115200)
            assert ask(0x2d,0x51,0xae)==bytes([0,1,0xc2,0])
            r.w(b'\xff\x00\x00')
            assert r.wait_speed(termios.B38400,2.0)
            assert ask(0x0b,0x51)==b'Q'
            assert r.p.poll() is None
            print('PASS full daemon: idle retains 115200; BREAK recovers startup rate; process healthy',flush=True)
        finally:
            r.stop()
if __name__=='__main__':main()

#!/usr/bin/env python3
"""Private silent PTY; never opens the physical serial adapter."""
import argparse,pathlib,tempfile,time,termios
from test_basic_daemon import Run,frame
p=argparse.ArgumentParser();p.add_argument('--bin',required=True);a=p.parse_args()
with tempfile.TemporaryDirectory(prefix='reconnect-') as fake:
 r=Run(str(pathlib.Path(a.bin).resolve()),['-U','off','-H','off','-a','off','-v','off'],{'AVB_LINK115200':'1','AVB_SERIAL_BREAKS':'lossy','AVB_PAIR_FAKE':fake,'AVB_HID':'off','AVB_JOY':'off'})
 def ask(*d):
  r.wp(frame(0x33,*d));b=r.read(1)
  assert b and b[0]==126 and b[1]+4==len(b) and b[2]==0x33 and sum(b[1:])%256==0,b.hex()
  return b[3:-1]
 try:
  assert ask(0)==bytes([0,0,1,96])
  for cycle in range(20):
   assert ask(5,2,0xe1,0,0x53)==bytes([0,0x53])
   assert r.wait_speed(termios.B57600)
   assert ask(6,0x53)==bytes([0,0x53])
   assert ask(1,cycle+1,*b'CLOCK')[:4]==bytes([0,cycle+1,0x1f,16])
   assert ask(7)==b'\0'
   assert r.wait_speed(termios.B38400)
   time.sleep((0,.017,.049,.100)[cycle%4])
   r.w(b'\xff\x00\x00')
   time.sleep(.08)
   assert ask(0)==bytes([0,0,1,96]),cycle
  assert 'link: BASIC 600' not in r.log(),r.log()
  print('PASS20 real daemon57600 exit/reconnect cycles, four HELLO phases, CLOCK and no BASIC600 detours')
 finally:r.stop()

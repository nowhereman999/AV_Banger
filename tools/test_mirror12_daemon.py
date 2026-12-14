#!/usr/bin/env python3
# GPL-2.0-or-later. Silent private Linux PTY test, never the live serial port.
import argparse,pathlib,tempfile,time,termios,fcntl,struct
from test_basic_daemon import Run,frame
p=argparse.ArgumentParser();p.add_argument('--bin',required=True);a=p.parse_args()
with tempfile.TemporaryDirectory(prefix='mirror12-') as fake:
 r=Run(str(pathlib.Path(a.bin).resolve()),['-U','off','-H','off','-a','off','-v','off'],{'AVB_LINK115200':'1','AVB_PAIR_FAKE':fake,'AVB_HID':'off','AVB_JOY':'off'})
 def ask(*d):
  r.wp(frame(0x33,*d));b=r.read(1)
  assert b and b[0]==126 and b[1]+4==len(b) and b[2]==0x33 and sum(b[1:])%256==0,b.hex()
  return b[3:-1]
 try:
  assert ask(0)==bytes([0,0,1,96])
  assert ask(7)==b'\0' and r.speed()==termios.B38400
  assert ask(5,1,0xe1,0x00,0x53)==bytes([3,0x53])
  assert ask(5,2,0xcb,0x20,0x53)==bytes([3,0x53]), "obsolete 52000 request accepted"
  for cycle in range(4):
   assert ask(5,2,0xe1,0x00,0x53)==bytes([0,0x53])
   assert r.wait_speed(termios.B57600), 'B57600 not set'
   assert ask(6,0x53)==bytes([0,0x53])
   for seq in range(1,101):
    assert ask(1,seq,*b'CLOCK')[:4]==bytes([0,seq,0x1f,16])
   assert ask(7)==b'\0'
   assert r.wait_speed(termios.B38400,2)
   assert ask(0)==bytes([0,0,1,96])
  print('PASS four57600 sessions,400 CLOCK replies, legacy exit38400')
  assert ask(5,2,0xe1,0x00,0x53)==bytes([0,0x53])
  assert r.wait_speed(termios.B57600)
  assert r.wait_speed(termios.B38400,4), 'missing confirm did not reset'
  print('PASS missing57600 confirmation returns38400')
 finally:r.stop()

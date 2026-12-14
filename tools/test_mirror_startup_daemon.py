#!/usr/bin/env python3
"""Silent real-daemon UART regression on a private PTY; no hardware touched."""
import argparse, pathlib, tempfile, time, termios
from test_basic_daemon import Run, frame
p=argparse.ArgumentParser();p.add_argument('--bin',required=True);p.add_argument('--game-sfx');a=p.parse_args()
with tempfile.TemporaryDirectory(prefix='startup-') as fake:
 r=Run(str(pathlib.Path(a.bin).resolve()),['-U','off','-H','off','-a','off','-v','off'],{'AVB_LINK115200':'1','AVB_SERIAL_BREAKS':'lossy','AVB_PAIR_FAKE':fake,'AVB_HID':'off','AVB_JOY':'off'},sfx_files=[str(pathlib.Path(a.game_sfx)/f'{n}.wav') for n in (124,126)] if a.game_sfx else ())
 def ask(cmd,*d):
  r.wp(frame(cmd,*d)); b=r.read(1)
  assert b and b[0]==126 and b[1]+4==len(b) and b[2]==cmd and sum(b[1:])%256==0,b.hex()
  return b[3:-1]
 def quiet(data):
  r.wp(data);time.sleep(.1);assert r.voices()==0, 'unexpected sound voice'
 def stop():
  r.c.sendall(bytes([0x0a]));time.sleep(.1);assert r.voices()==0
 try:
  for cycle in range(4):
   assert ask(0x33,0)==bytes([0,0,1,96])
   assert ask(0x33,5,2,0xe1,0,0x53)==bytes([0,0x53]);assert r.wait_speed(termios.B57600)
   assert ask(0x33,6,0x53)==bytes([0,0x53])
   ask(0x34,0,1) # video off intentionally: even rejected enable protects the session
   quiet(bytes.fromhex('fe 00 fc ff 00 c7 fc 00 38'))
   quiet(bytes([0x81])) # installed synthetic sample 1 must not play either
   ask(0x34,0,0);quiet(bytes([0x81])) # hiding must not remove protection
   assert ask(0x33,1,cycle+1,*b'CLOCK')[:4]==bytes([0,cycle+1,0x1f,16])
   # BASIC framed FASTPRINT audio still works inside the protected session.
   ask(0x33,1,cycle+10,*b'SFX 1');time.sleep(.1);assert r.voices()>0;stop()
   r.wp(frame(0x81,1));time.sleep(.1);assert r.voices()>0;stop()
   r.wp(bytes.fromhex('7e 08 0b'));time.sleep(.25);quiet(bytes([0x81]))
   assert ask(0x33,7)==b'\0';assert r.wait_speed(termios.B38400)
   r.w(b'\xff\x00\x00');time.sleep(.08)
  # CoCoWAR's normal negotiated CoCo3 rate and its unframed sound forms.
  assert ask(0x2c,1,0xc2,0,2,0x17,0x51)[0]==0;assert r.wait_speed(termios.B115200)
  time.sleep(.05);assert ask(0x2d,0x51,0xae)[0]==0
  for command in (bytes([0x81]),bytes([1,1]),bytes([2,0xff,1,255,0])):
   r.wp(command);time.sleep(.1);assert r.voices()>0,command.hex();stop()
  if a.game_sfx:
   for sample in (124,126):
    r.wp(bytes([2,0xff,sample,255,1]));time.sleep(.1);assert r.voices()>0;stop()
   print('PASS installed Warcraft samples124/126 play on normal CoCoWAR115200 path (silent output)')
  r.w(b'\xff\x00\x00');assert r.wait_speed(termios.B38400)
  print('PASS native capture replay, 4 reconnects, mirror hide, CLOCK, FASTPRINT/framed audio, timeout and CoCoWAR compact/short/extended SFX at115200')
 finally:r.stop()

#!/usr/bin/env python3
"""GPL-2.0-or-later. Test real proto1/avbtext with recording engine doubles, no sound."""
from pathlib import Path
import ctypes as C, re, subprocess, sys, tempfile
ROOT=Path(__file__).resolve().parents[1]
def build_lib(out, extra=()):
 out=Path(out);out.mkdir(parents=True,exist_ok=True)
 objects=[]
 for src in [ROOT/'src/proto1.c',ROOT/'src/avbmode.c',ROOT/'src/medialist.c',ROOT/'tools/fastprint3/test_support.c', *extra]:
  obj=out/(src.stem+'.o');objects.append(obj)
  subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-fPIC','-I',str(ROOT/'src'),'-c',str(src),'-o',str(obj)],check=True)
 def symbols(obj,undefined):
  args=['nm']+(['-u'] if undefined else [])+[str(obj)]
  for l in subprocess.check_output(args,text=True).splitlines():
   words=l.split()
   if not words:continue
   if not undefined and (len(words)<3 or words[-2] not in ('T','D','B')):continue
   n=words[-1]
   if sys.platform=='darwin' and n.startswith('_'):n=n[1:]
   yield n
 names=set(symbols(objects[0],True))|set(symbols(objects[1],True))
 defined=set(symbols(objects[2],False))|set(symbols(objects[3],False))
 prefixes=('chipmus_','ev_','hidin_','hs_','joy_','lc_','midi_','mixer_','music_','pair_','pic_','plat_','printer_','remote_','say_','sfbank_','sfxlib_','song_','store_','avbv_')
 missing=sorted(n for n in names if n.startswith(prefixes) and n not in defined)
 unexpected=out/'unexpected.c'
 unexpected.write_text('#include <stdio.h>\n#include <stdlib.h>\n'+''.join('void '+n+'(void){fputs("Unexpected '+n+'\\n",stderr);abort();}\n' for n in missing))
 target=out/'test.so'
 subprocess.run(['cc','-shared','-fPIC',*[str(x) for x in objects],str(unexpected),str(ROOT/'src/vproto.c'),'-o',str(target)],check=True)
 lib=C.CDLL(str(target.resolve()));lib.test_feed.argtypes=[C.c_char_p,C.c_uint,C.c_uint,C.c_void_p]
 return lib

def frame(c,d):
 b=bytes([len(d),c])+bytes(d);return b'~'+b+bytes([-sum(b)&255])
def feed(lib,b,now=100):
 out=C.create_string_buffer(260);n=lib.test_feed(b,len(b),now,out);return out.raw[:n]
def check(lib):
 def ask(d,now=100):
  r=feed(lib,frame(0x33,d),now);assert len(r)==r[1]+4 and sum(r[1:])%256==0;return r[3:-1]
 def line(seq,s,now=100):return ask(bytes([1,seq])+s.encode(),now)
 lib.test_init()
 assert ask(b'\4')==bytes([3])  # no physical UART callback on control clients
 assert ask(b'\0')==bytes([0,0,1,96])
 assert feed(lib,frame(0x33,[3]))==bytes.fromhex('7e052c0001c20051bb')
 assert line(1,'VOL 10')[0]==0 and lib.test_master()==170
 assert line(2,'S5')[0]==0 and lib.test_plays()==1
 assert line(2,'S5')[0]==0 and lib.test_plays()==1
 assert line(2,'S6')[0]==5 and lib.test_plays()==1
 assert line(3,'S5:BADWORD')[0]==2 and lib.test_plays()==1
 assert line(4,'MODEM')[0]==3
 r=line(5,'CLOCK');assert r[0]==0 and r[2]==0x1f and r[3]==16
 assert line(6,'CLS')[0]==0
 before=lib.test_play_calls()
 assert line(9,'PLAY 1,0,T4O2L4C;D;E')[0]==0
 assert line(9,'PLAY 1,0,T4O2L4C;D;E')[0]==0 and lib.test_play_calls()==before+1
 assert line(10,'PLAY C;Z')[0]==2 and lib.test_play_calls()==before+1
 assert line(11,'PLAY XQ$;')[0]==2 and lib.test_play_calls()==before+2
 assert line(12,'STOP PLAY 1')[0]==0
 assert feed(lib,frame(0x36,b'CDE'))==b'' and lib.test_play_calls()==before+4
 assert line(13,'SOUND 89,15')[0]==0
 assert line(13,'SOUND 89,15')[0]==0 and lib.test_tone_calls()==1
 assert line(14,'SOUND 0,1')[0]==2 and lib.test_tone_calls()==1
 assert line(15,'SOUND 99,1')[0]==4
 assert line(16,'STOP SOUND')[0]==0
 assert feed(lib,frame(0x37,bytes([89,15,255,128,1])))==b'' and lib.test_tone_calls()==4
 print('PASS SOUND dispatch, validation, full queue, stop and duplicate suppression')
 print('PASS PLAY dispatch, failed phrase, rejection, STOP and duplicate suppression')
 before=lib.test_midi_bytes()
 for note in range(128):
  assert line(20+note,f'MIDI 144,{note},98:PALETTE 21,76,255,192')[0]==0,note
 assert lib.test_midi_bytes()==before+384
 assert line(150,'MIDI 128,65,0:WAIT SFX:CLOCK')[0]==3
 assert lib.test_midi_bytes()==before+384
 print('PASS live MIDI plus palette for all 128 notes and invalid WAIT rejection')
 assert line(60,'S5:WAIT SFX:S6')[0]==3 and lib.test_plays()==1
 assert line(7,' '*96)[0]==0
 assert line(8,' '*97)[0]==2
 assert ask(bytes([1,9,0]))[0]==2
 assert ask(b'\2\x01')[0]==5
 lib.test_busy(1)
 assert line(10,'WAIT SFX 5')[0]==1
 assert ask(b'\2\x0a',200)[0]==1
 assert line(11,'S5',200)[0]==4 and lib.test_plays()==1
 lib.test_busy(0)
 assert ask(b'\2\x0a',300)[0]==0
 assert line(11,'S5',300)[0]==0 and lib.test_plays()==2
 lib.test_busy(1)
 assert line(12,'WAIT SFX',400)[0]==1
 assert ask(b'\2\x0c',10400)[0]==6
 print('PASS real parser/dispatcher: limits, invalid atomicity, duplicate cache, sequence conflicts, query, volume, video, WAIT completion/timeout')

if __name__=='__main__':
 with tempfile.TemporaryDirectory(prefix='avb-fastprint-') as out:check(build_lib(out))

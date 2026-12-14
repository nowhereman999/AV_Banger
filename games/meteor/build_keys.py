#!/usr/bin/env python3
"""Build the game input routine; GPL-2.0-or-later. Requires lwasm."""
from pathlib import Path
import subprocess,tempfile
ROOT=Path(__file__).resolve().parent
BASE=0x6d00

def assemble():
 with tempfile.TemporaryDirectory() as tmp:
  b=Path(tmp)/'keys.bin';m=Path(tmp)/'keys.sym'
  subprocess.run(['lwasm','--format=raw','--output='+str(b),'--symbol-dump='+str(m),str(ROOT/'keys.asm')],check=True)
  code=b.read_bytes();symbols={l.split()[0]:int(l.split()[-1][1:],16) for l in m.read_text().splitlines()}
 assert len(code)<=384  # $6E80..$6EFF belongs to guarded mirror speed control
 return code,symbols

def disk_binary():
 code,_=assemble()
 return b'\0'+len(code).to_bytes(2,'big')+BASE.to_bytes(2,'big')+code+b'\xff\0\0'+BASE.to_bytes(2,'big')

if __name__=='__main__':
 code,symbols=assemble();p=ROOT/'METEOR.BAS'
 lines={int(l.split()[0]):l.split(' ',1)[1] for l in p.read_text().splitlines() if int(l.split()[0])<1100}
 lines[38]='LOADM"METKEY"'
 a=symbols['scan']+1;lines[39]=f'POKE {a},INT(KP/256):POKE {a+1},KP-INT(KP/256)*256'
 lines[100]=lines[100].split(':POKE')[0]+f':POKE {symbols["previous"]},255:POKE {symbols["queued"]},0'
 p.write_text(''.join(f'{n} {v}\n' for n,v in sorted(lines.items())))
 print('METKEY',len(code),'bytes; reserved $6D00..$6E7F')

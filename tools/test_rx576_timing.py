#!/usr/bin/env python3
# GPL-2.0-or-later. Assembled 6809 polling/sample phase regression.
from pathlib import Path
import re,argparse,subprocess
p=argparse.ArgumentParser();p.add_argument('--out',type=Path,required=True)
a=p.parse_args();w=a.out;w.mkdir(parents=True,exist_ok=True)
r=Path(__file__).resolve().parents[1]
(w/'rx.asm').write_text(' opt c\n opt cd\n org $2000\nAVB_RX equ $4000\nAVB_RXN equ $4100\nrx_count equ $4101\navb_rxv equ $4102\nAVB_TXBYTE equ $4105\n include "'+str(r/'coco/legacy/uart57600.inc')+'"\n')
subprocess.run(['lwasm','--6809','-fraw','--output='+str(w/'rx.bin'),'--list='+str(w/'rx.lst'),'--symbol-dump='+str(w/'rx.sym'),str(w/'rx.asm')],check=True)
lines=(w/'rx.lst').read_text().splitlines();ins=[]
for l in lines:
 m=re.match(r'^([0-9A-F]{4}) [0-9A-F]+ .*?\[(\d+)(?:\+(\d+))?\]\s+(.*)',l)
 if m:ins.append((int(m[1],16),int(m[2])+int(m[3] or 0),m[4].split(';')[0].strip()))
sym={l.split()[0]:int(l.split()[-1][1:],16) for l in (w/'rx.sym').read_text().splitlines() if ' EQU $' in l}
pos={a:i for i,(a,c,s) in enumerate(ins)}
def op(s):
 t=s.split()
 if t[0] in sym:t=t[1:]
 return t[0],''.join(t[1:])
# Exact polling instruction path, including the rare B-counter rollover.
i=pos[sym['first576']];t=0;b=0;x=256;z=False;poll=[]
while len(poll)<1600:
 a,c,s=ins[i];o,v=op(s);t+=c;i+=1
 if o=='bita':poll.append(t);z=False
 elif o=='decb':b=(b-1)&255;z=b==0
 elif o=='leax':x-=1;z=x==0
 elif o=='cmpx':z=x==0
 elif o=='bra' or o=='beq' and z or o=='bne' and not z:i=pos[sym[v]]
 elif o not in ['beq','bne']:raise AssertionError((o,v))
# From the successful poll read through the taken BEQ and unrolled samples.
t=3;samples=[]
for a,c,s in ins[pos[sym['got576']]:]:
 o,v=op(s);t+=c
 if o=='lda' and v=='<$22':samples.append(t)
 if len(samples)==8:break
bit=894886.25/57600
fail=[];worst=0
for prev,detect in zip(poll,poll[1:]):
 worst=max(worst,detect-prev)
 for fraction in range(100):
  start=prev+(detect-prev)*(fraction+.5)/100
  times=[detect+v-start for v in samples]
  positions=[int(v/bit) for v in times]
  if positions!=list(range(1,9)):
   value=sum(((0x7e>>(p-1))&1 if 1<=p<=8 else (1 if p>=9 else 0))<<n for n,p in enumerate(positions))
   fail.append((start,positions,value))
print('max poll gap',worst,'sample offsets',samples,'bad phases',len(fail),'header examples',fail[:3])
if fail:raise SystemExit(1)
# Continuous phase bounds, not merely the sampled phases above. Header and
# every possible data byte are safe when all eight reads stay in their cells.
for n,offset in enumerate(samples,1):
 assert n*bit < offset and offset+worst < (n+1)*bit,(n,offset,worst,bit)
print('PASS all 159900 arrival phases sample every data bit inside its own cell')

# Query handoff: follow the actual assembled path after the final stop write.
stop=max(i for i,(a,c,s) in enumerate(ins) if op(s)==('stb','>$FF20'))
i=stop+1;ready=0
while ins[i][0]!=sym['first576']:
 a,c,s=ins[i];o,v=op(s);ready+=c;i+=1
 if o=='bcs':i=pos[sym[v]]  # carry was set before emission
ready+=ins[i][1]
assert ready==12,ready
assert ready-bit/2<=worst,(ready,bit,worst)
print('PASS checksum stop-to-first-poll:',ready,'cycles; ready for reply at stop midpoint')

# Count the normal transmit path from assembled instructions, including encoding.
i=pos[sym['tx576']];ticks=0;stack=[];y=0;edges=[]
while True:
 a,c,s=ins[i];o,v=op(s);ticks+=c;i+=1
 if o=='ldy':y=int(v[1:])
 elif o=='leay':y-=1
 elif o=='lbsr':stack.append(i);i=pos[sym[v]]
 elif o=='rts':i=stack.pop()
 elif o=='bra' or o=='bne' and y!=0:i=pos[sym[v]]
 elif o=='stb' and v=='>$FF20':edges.append(ticks)
 elif o=='puls':break
assert len(edges)==10
assert [b-a for a,b in zip(edges,edges[1:])]==[16,15,16,15,16,15,16,15,16]
assert ticks==434,ticks
# The shared waveform emitter must preserve the carry handoff selector.
for a,c,s in ins[pos[sym['emit576']]:]:
 o,v=op(s)
 if o=='bcs':break
 assert o in ['ldx','ldb','stb'] or (o,v) in [('pshs','#0'),('leau',',u')],(o,v)
print('PASS normal byte TX:',ticks,'cycles; identical bit spacing and carry-safe emitter')

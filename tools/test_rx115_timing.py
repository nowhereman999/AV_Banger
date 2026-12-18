#!/usr/bin/env python3
# GPL-2.0-or-later. Assembled 6809 polling/sample phase regression.
from pathlib import Path
import re,argparse,subprocess
p=argparse.ArgumentParser();p.add_argument('--out',type=Path,required=True)
a=p.parse_args();w=a.out;w.mkdir(parents=True,exist_ok=True)
r=Path(__file__).resolve().parents[1]
(w/'rx.asm').write_text(' opt c\n opt cd\n include "'+str(r/'coco/fastprint3.asm')+'"\n')
subprocess.run(['lwasm','--6809','-I',str(r/'coco'),'--format=decb','--output='+str(w/'rx.bin'),'--list='+str(w/'rx.lst'),'--symbol-dump='+str(w/'rx.sym'),str(w/'rx.asm')],check=True)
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
# Count writes in the shared TX emitter. Only the final LBCS consumes carry.
edges = []
ticks = 0
for _, cost, instruction in ins[pos[sym['emit_fast']]:]:
    operation, operand = op(instruction)
    ticks += cost
    if (operation, operand) == ('stb', '>$FF20'):
        edges.append(ticks)
        if len(edges) == 10:
            break
    assert operation in ('ldx', 'ldb', 'stb') or (operation, operand) in (('pshs', '#0'), ('leau', ',u'))
assert [b - a for a, b in zip(edges, edges[1:])] == [16, 15] * 4 + [16], edges
print('PASS 115200 TX data and stop edges, carry-safe emitter')
# Exact polling instruction path, including the rare B-counter rollover.
i=pos[sym['first_fast']];t=0;b=0;x=256;z=False;poll=[]
while len(poll)<1600:
 a,c,s=ins[i];o,v=op(s);t+=c;i+=1
 if o=='bita':
  branch,label=op(ins[i][2])
  assert v=='<$22' and branch=='beq'
  if label=='got_rollover':assert b==0
  poll.append((t,label));z=False
 elif o=='clrb':b=0;z=True
 elif o=='decb':b=(b-1)&255;z=b==0
 elif o=='leax':x-=1;z=x==0
 elif o=='cmpx':z=x==0
 elif o=='bra' or o=='beq' and z or o=='bne' and not z:i=pos[sym[v]]
 elif o not in ['beq','bne']:raise AssertionError((o,v))
# The timeout check has a separate entry that skips CLRB (B is zero).
# Validate the whole interval between adjacent polls, for any start edge.
paths=set()
for (prev,_),(now,label) in zip(poll,poll[1:]):
 paths.add((now-prev,label))
assert len(paths)>=2
for gap,label in sorted(paths):
 assert label in ('got','got_rollover')
 t=3  # taken BEQ
 samples=[]
 for _,c,s in ins[pos[sym[label]]:]:
  o,v=op(s);t+=c
  if o=='lda' and v=='<$22':samples.append(t)
  if len(samples)==8:break
 print('gap',gap,label,samples)
 assert len(samples)==8
 for bit in (1789772.5/115200,124/8):
  for n,offset in enumerate(samples,1):
   # A start just after the preceding high read has lag strictly < gap.
   assert n*bit < offset and offset+gap <= (n+1)*bit,(n,offset,gap,bit)
assert (12,'got') in paths and (14,'got_rollover') in paths
print('PASS all bit cells for normal and rollover polls, NTSC and XRoar')

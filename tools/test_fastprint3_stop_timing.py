#!/usr/bin/env python3
# GPL-2.0-or-later. Measure assembled TX instruction timing, including caller gap.
import argparse,re,subprocess
from pathlib import Path
r=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser();p.add_argument('--out',type=Path,required=True);a=p.parse_args();a.out.mkdir(parents=True,exist_ok=True)
def listing(fast,stop):
 stem=a.out/f'cycles-{fast}-{stop}'
 stem.with_suffix('.asm').write_text(f' opt c\n opt cd\nFAST equ {fast}\nAVB_STOP2 equ {stop}\n include "{r}/coco/fastprint3_compare.asm"\n')
 subprocess.run(['lwasm','--6809','-I',str(r/'coco'),'-fraw','-o'+str(stem.with_suffix('.bin')),'--list='+str(stem.with_suffix('.lst')),str(stem.with_suffix('.asm'))],check=True)
 result=[]
 for line in stem.with_suffix('.lst').read_text().splitlines():
  if not re.match(r'^[0-9A-F]{4} [0-9A-F]+ ',line):continue
  m=re.search(r'\[(\d+)(?:\+(\d+))?\]\s+(.*)',line)
  if not m:continue
  result.append((int(m[1])+int(m[2] or 0),m[3].split(';')[0].strip()))
 return result
for fast in (0,1):
 intervals=[];gaps=[]
 for stop in (0,1):
  L=listing(fast,stop)
  i=next(i for i,(_,s) in enumerate(L) if s.startswith('AVB_TXBYTE pshs'))
  j=next(j for j in range(i,len(L)) if L[j][1].startswith('puls   cc,a,b,pc'))
  tx=L[i:j+1];edges=[k for k,(_,s) in enumerate(tx) if s.replace(' ','')=='stb>$FF20']
  assert len(edges)==10
  iv=[sum(c for c,s in tx[x+1:y+1]) for x,y in zip(edges,edges[1:])]
  intervals.append(iv)
  tail=sum(c for c,s in tx[edges[-1]+1:]);entry=sum(c for c,s in tx[:edges[0]+1])
  q=next(k for k,(_,s) in enumerate(L) if s.startswith('AVB_QUERY pshs'))
  calls=[k for k in range(q,len(L)) if L[k][1].startswith('lbsr   AVB_TXBYTE')][:2]
  caller=sum(c for c,s in L[calls[0]+1:calls[1]+1])
  gap=tail+caller+entry;gaps.append(gap)
  expected=47 if fast==0 else 94
  if stop:assert tail>=expected
  print(f'FAST={fast} STOP2={stop}: bit gaps={iv}; stop-to-next-start={gap} cycles ({gap/(894886*(fast+1)/38400):.3f} bits)',flush=True)
 assert intervals[0]==intervals[1], 'candidate changed data-bit timing'
 assert gaps[1]-gaps[0]==(47 if fast==0 else 94)
assert gaps[0]==67 and gaps[1]==161
print('PASS identical data timing, measured explicit stop duration, caller gap regression')

#!/usr/bin/env python3
"""GPL-2.0-or-later. Build the experimental standalone CoCo 3 helper, no ROM needed."""
from pathlib import Path
import argparse, hashlib, subprocess, sys
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'coco'))
from mkbasdsk import dsk,basic_file

def build(out, hardware_test=False, startup_test=False, diagnostic_menu=False):
 out=Path(out).resolve();out.mkdir(parents=True,exist_ok=True)
 files=[]
 for src,name in [('fastprint3_stub.asm','AVBFPST'),('fastprint3.asm','AVBFPC3')]:
  target=out/(name+'.BIN')
  subprocess.run(['lwasm','--format=decb','-I',str(ROOT/'coco'),'--output='+str(target),'--list='+str(out/(name+'.lst')),'--symbol-dump='+str(out/(name+'.sym')),str(ROOT/'coco'/src)],check=True)
  files.append((name,'BIN',2,0,target.read_bytes()))
 loader=(ROOT/'coco/fastprint3/AVBFP3.BAS').read_text()
 (out/'AVBFP3.BAS').write_text(loader)
 files.append(('AVBFP3','BAS',0,0,basic_file(loader)))
 (out/'AVBFP3.DSK').write_bytes(dsk(files))
 artifacts=['AVBFPST.BIN','AVBFPC3.BIN','AVBFP3.BAS','AVBFP3.DSK']
 if hardware_test:
  check=(ROOT/'coco/fastprint3/FPCHK3.BAS').read_text()
  (out/'FPCHK3.BAS').write_text(check)
  (out/'AVBFP3T.DSK').write_bytes(dsk(files+[('FPCHK3','BAS',0,0,basic_file(check))]))
  artifacts += ['FPCHK3.BAS','AVBFP3T.DSK']
 if startup_test:
  check=(ROOT/'coco/fastprint3/FPSTART.BAS').read_text()
  (out/'FPSTART.BAS').write_text(check)
  (out/'AVBFP3S.DSK').write_bytes(dsk(files+[('FPSTART','BAS',0,0,basic_file(check))]))
  artifacts += ['FPSTART.BAS','AVBFP3S.DSK']
 if diagnostic_menu:
  comparison=[]
  for fast,name in [(0,'FP384N'),(1,'FP384F'),(1,'FP384P')]:
   target=out/(name+'.BIN')
   subprocess.run(['lwasm','--6809','-DFAST='+str(fast),'-DAVB_STOP2='+str(int(name=='FP384P')),'--format=decb','-I',str(ROOT/'coco'),'--output='+str(target),'--list='+str(out/(name+'.lst')),'--symbol-dump='+str(out/(name+'.sym')),str(ROOT/'coco/fastprint3_compare.asm')],check=True)
   comparison.append((name,'BIN',2,0,target.read_bytes()))
   artifacts.append(name+'.BIN')
  prep=(ROOT/'coco/fastprint3/FPPREP.BAS').read_text()
  (out/'FPPREP.BAS').write_text(prep)
  comparison.append(('FPPREP','BAS',0,0,basic_file(prep)))
  clock=(ROOT/'coco/fastprint3/FPCLOCK.BAS').read_text()
  (out/'FPCLOCK.BAS').write_text(clock)
  comparison.append(('FPCLOCK','BAS',0,0,basic_file(clock)))
  menu=(ROOT/'coco/fastprint3/FPDIAG.BAS').read_text()
  (out/'FPDIAG.BAS').write_text(menu)
  (out/'AVBFP3M.DSK').write_bytes(dsk(files+comparison+[('FPDIAG','BAS',0,0,basic_file(menu))]))
  (out/'AVBFP3C.DSK').write_bytes(dsk(files+comparison+[('FPDIAG','BAS',0,0,basic_file(menu))]))
  (out/'AVBFP3P.DSK').write_bytes(dsk(files+comparison+[('FPDIAG','BAS',0,0,basic_file(menu))]))
  (out/'AVBFP3Q.DSK').write_bytes(dsk(files+comparison+[('FPDIAG','BAS',0,0,basic_file(menu))]))
  (out/'AVBFP3R.DSK').write_bytes(dsk(files+comparison+[('FPDIAG','BAS',0,0,basic_file(menu))]))
  (out/'AVBFP3U.DSK').write_bytes(dsk(files+comparison+[('FPDIAG','BAS',0,0,basic_file(menu))]))
  (out/'AVBFP3V.DSK').write_bytes(dsk(files+comparison+[('FPDIAG','BAS',0,0,basic_file(menu))]))
  artifacts += ['AVBFP3V.DSK','FPCLOCK.BAS','AVBFP3U.DSK','AVBFP3R.DSK','FPPREP.BAS','AVBFP3Q.DSK','FPDIAG.BAS','AVBFP3M.DSK','AVBFP3C.DSK','AVBFP3P.DSK']
 (out/'SHA256SUMS').write_text(''.join(hashlib.sha256((out/n).read_bytes()).hexdigest()+'  '+n+'\n' for n in artifacts))
 print('Built',out/'AVBFP3.DSK')
 return out
if __name__=='__main__':
 p=argparse.ArgumentParser(description=__doc__);p.add_argument('--out',type=Path,default=ROOT/'build/fastprint3');p.add_argument('--hardware-test',action='store_true',help='also build AVBFP3T.DSK with the silent CLOCK test');p.add_argument('--startup-test',action='store_true',help='also build AVBFP3S.DSK with stop-on-failure startup diagnostics');p.add_argument('--diagnostic-menu',action='store_true',help='also build AVBFP3M.DSK with the numbered diagnostic menu');a=p.parse_args();build(a.out,a.hardware_test,a.startup_test,a.diagnostic_menu)

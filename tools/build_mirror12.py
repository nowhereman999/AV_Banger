#!/usr/bin/env python3
# GPL-2.0-or-later. Six ROM-safe lower-RAM CoCo1/2 candidates; no ROMs shipped.
from pathlib import Path
from mirror_loader import zero_pages
import argparse,subprocess,sys,hashlib,json
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'coco'))
from mkbasdsk import dsk,basic_file
p=argparse.ArgumentParser();p.add_argument('--out',type=Path,required=True);a=p.parse_args();a.out.mkdir(parents=True,exist_ok=True)
manifest=[]
for model in (2,1):
 for ram in (64,32,16):
  name=f'M{model}R{ram}';w=a.out/name;w.mkdir(exist_ok=True);limit=min(ram,32)*1024;reserve=4672 if model==2 else 4352;base=limit-reserve
  subprocess.run(['lwasm','--format=decb','-I',str(ROOT/'coco'),f'-DBASE={base}',f'-DLIMIT={limit}',f'-DMODEL={model}','--output='+str(w/'MIRROR.BIN'),'--symbol-dump='+str(w/'MIRROR.sym'),str(ROOT/'coco/legacy/mirror12.asm')],check=True)
  loader=f'''10 REM COCO {model} {ram}K HDMI MIRROR - EXPERIMENTAL
{zero_pages(11, legacy_ecb10=model==1)}15 IF PEEK({base+22})=65 AND PEEK({base+23})=77 AND PEEK({base+24})=49 AND PEEK({base+25})=50 THEN 22
20 IF MEM<{base}-(PEEK(25)*256+PEEK(26))+512 THEN PRINT "NOT ENOUGH FREE RAM":END
21 GOTO 30
22 IF PEEK({base+19})<>0 THEN EXEC {base+3}
23 IF PEEK({base+19})<>0 THEN PRINT "REMOVE FAILED":END
30 CLEAR 200,{base-129}
40 LOADM"MIRROR"
50 EXEC {base}
60 IF PEEK({base+18})<>0 THEN PRINT "LINK FAILED";PEEK({base+18}):END
70 IF PEEK({base+20})<>0 THEN PRINT "MIRROR FAILED";PEEK({base+20}):END
80 DEFUSR0={base+15}
90 PRINT "COCO {model} {ram}K MIRROR - {57600 if model==2 else 38400}"
100 PRINT "GRAPHICS: EXEC {base+9}"
110 PRINT "TEXT: EXEC {base+12}"
120 PRINT "REMOVE: EXEC {base+3}"
130 PRINT "RUN ";CHR$(34);"FAST";CHR$(34);" OR ";CHR$(34);"NORMAL";CHR$(34)
'''
  (w/'MIRROR.BAS').write_text(loader)
  demo=f'''10 CLS:PRINT "COCO {model} {ram}K MIRROR TEST"
20 PRINT "1 CLOCK X100"
30 PRINT "2 GRAPHICS / BREAK"
40 PRINT "3 GRAPHICS / END"
50 PRINT "4 REMOVE HELPER"
52 PRINT "5 FAST BASIC"
54 PRINT "6 NORMAL BASIC"
60 PRINT "0 EXIT":EXEC {base+6}
70 K$=INKEY$:IF K$="" THEN70
80 IF K$="0" THEN END
85 IF K$="5" THEN EXEC {base+26}:GOTO 10
86 IF K$="6" THEN EXEC {base+29}:GOTO 10
90 IF K$="4" THEN EXEC {base+3}:END
100 IF K$="1" THEN 200
110 IF K$<>"2" AND K$<>"3" THEN70
120 EXEC {base+9}
130 PRINT #-2,"BEGIN:MODE 2:CLS 1:INK 63:TEXT 1,1,'HDMI GRAPHICS':COMMIT"
140 IF K$="2" THEN140
150 FOR I=1 TO3000:NEXT:END
200 DEFUSR0={base+15}
210 FOR I=1 TO100:PRINT #-2,"CLOCK"
220 IF PEEK({base+18})<>0 OR USR0(0)<2020 THEN PRINT "FAIL";I:END
230 NEXT:PRINT "PASS 100":END
'''
  (w/'MIRTEST.BAS').write_text(demo)
  speed_files=[]
  for filename,entry,label in [('FAST',base+26,'FAST BASIC'),('NORMAL',base+29,'NORMAL BASIC')]:
   prog=f'''10 IF PEEK({base+26})<>126 OR PEEK({base+29})<>126 OR PEEK({base+19})<>1 THEN PRINT "RUN NEW MIRROR FIRST":END
20 EXEC {entry}
30 PRINT "{label} SELECTED"
'''
   (w/(filename+'.BAS')).write_text(prog)
   speed_files.append((filename,'BAS',0,0,basic_file(prog)))
  avbmenu=(ROOT/'coco/basic/AVBMENU.BAS').read_text()
  hud=(ROOT/'coco/basic/HUD.BAS').read_text().replace('EXEC 28425',f'EXEC {base+9}',1)
  pair=(ROOT/'coco/basic/PAIR.BAS').read_text()
  (w/'PAIR.BAS').write_text(pair)
  (w/'AVBMENU.BAS').write_text(avbmenu)
  (w/'HUD.BAS').write_text(hud)
  image=dsk(speed_files+[('MIRROR','BIN',2,0,(w/'MIRROR.BIN').read_bytes()),('MIRROR','BAS',0,0,basic_file(loader)),('MIRTEST','BAS',0,0,basic_file(demo)),('AVBMENU','BAS',0,0,basic_file(avbmenu)),('HUD','BAS',0,0,basic_file(hud)),('PAIR','BAS',0,0,basic_file(pair))]);target=a.out/(name+'.DSK');target.write_bytes(image)
  manifest.append(dict(model=model,ram_kb=ram,baud=57600 if model==2 else 38400,base=base,reserved=reserve+128,disk=target.name,sha256=hashlib.sha256(image).hexdigest()))
(a.out/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n');print('Built six candidates at',a.out)

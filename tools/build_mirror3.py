#!/usr/bin/env python3
# GPL-2.0-or-later. Build optional mirror without altering default fast helper.
from pathlib import Path
from mirror_loader import zero_pages
import argparse,re,subprocess,sys
from build_fastprint3 import build
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'coco'))
from mkbasdsk import dsk,basic_file
p=argparse.ArgumentParser();p.add_argument('--out',type=Path,required=True);a=p.parse_args()
w=build(a.out)
for src,name,defs in [('fastprint3.asm','AVBMCORE',['-DMIRROR=1']),('mirror3_stub.asm','AVBMST',[])]:
 subprocess.run(['lwasm','--format=decb','-I',str(ROOT/'coco'),*defs,'--output='+str(w/(name+'.BIN')),'--symbol-dump='+str(w/(name+'.sym')),str(ROOT/'coco'/src)],check=True)
# Keep the recovery code in the loader. No separate rescue file is needed.
hook=re.search(r'^hook EQU (\$[0-9A-Fa-f]+)$',(w/'AVBFPST.sym').read_text(),re.M)[1]
raw=w/'mirror3_recover.bin'
subprocess.run(['lwasm','--format=raw','-DAFP_HOOK='+str(int(hook[1:],16)),'-o',str(raw),str(ROOT/'coco/mirror3_recover.asm')],check=True)
code=raw.read_bytes()
assert 0 < len(code) <= 160
s='''10 REM COCO 3 32X16 HDMI MIRROR - SCREEN 0 ONLY
20 IF PEEK(&HFC0B)=77 AND PEEK(&HFC0C)=73 AND PEEK(&HFC0D)=82 AND PEEK(&HFC0E)=49 THEN EXEC &HFC03
30 IF PEEK(&HFA20)=65 AND PEEK(&HFA21)=70 AND PEEK(&HFA22)=80 AND PEEK(&HFA23)=51 THEN 70
40 IF PEEK(&H167)<>126 OR PEEK(&H168)<>204 OR PEEK(&H169)<>28 THEN PRINT "UNVERIFIED HOOK":END
50 IF PEEK(&HFA0B)<>57 OR MEM<16000 THEN PRINT "UNVERIFIED LAYOUT":END
60 LOADM"AVBFPST"
70 IF PEEK(&HFA1C)<>0 THEN EXEC &HFA0F
71 IF PEEK(&HFA1C)=1 AND PEEK(&HFA1B)=226 THEN GOSUB 200
80 IF PEEK(&HFA1C)<>0 THEN PRINT "CHECK PRINTER HOOK";PEEK(&HFA1B):END
85 IF MEM<16000 THEN PRINT "NOT ENOUGH FREE RAM":END
90 EXEC &HFA12:LOADM"AVBMCORE":EXEC &HFA15
100 EXEC &HFA0C
110 IF PEEK(&HFA1B)<>0 THEN PRINT "FAST LINK FAILED";PEEK(&HFA1B):END
120 LOADM"AVBMST":EXEC &HFC00
130 IF PEEK(&HFC09)<>0 THEN PRINT "MIRROR FAILED";PEEK(&HFC09):END
140 DEFUSR0=&HFA18
150 PRINT "HDMI MIRROR ACTIVE - 32X16"
155 PRINT "EXEC &HFC0F FOR GRAPHICS"
156 PRINT "EXEC &HFC12 FOR TEXT"
160 PRINT "EXEC &HFC03 TO STOP MIRROR"
170 PRINT "THEN EXEC &HFA0F TO STOP LINK"
'''
# Skip the PCLEAR DATA before reading the local detach routine.
s+='180 END\n200 RESTORE:FOR Z=0 TO 8:READ B:NEXT\n'
s+=f'210 FOR Z=0 TO {len(code)-1}:READ B:POKE 1024+Z,B:NEXT:EXEC 1024:CLS:RETURN\n'
for i in range(0,len(code),20):
 s+=f'{220+i//2} DATA '+','.join(map(str,code[i:i+20]))+'\n'
s=s.replace('\n30 IF PEEK','\n'+zero_pages(21)+'30 IF PEEK',1)
numbers=[int(line.split()[0]) for line in s.splitlines()]
assert all(a<b for a,b in zip(numbers,numbers[1:])), 'Loader lines must be strictly increasing'
(w/'AVBMIR3.BAS').write_text(s)
files=[(n,'BIN',2,0,(w/(n+'.BIN')).read_bytes()) for n in ['AVBFPST','AVBMCORE','AVBMST']]
demo='''10 REM HDMI GRAPHICS / AUTOMATIC TEXT RETURN
15 IF PEEK(&HFC0F)<>126 OR PEEK(&HFC12)<>126 THEN PRINT "RUN NEW AVBMIR3 FIRST":END
20 CLS:PRINT "HDMI RETURN-TO-TEXT TEST"
30 PRINT "1 GRAPHICS - PRESS BREAK"
40 PRINT "2 GRAPHICS - NORMAL END"
50 PRINT "3 GRAPHICS - BASIC ERROR"
60 PRINT "4 CLOCK CHECK"
70 PRINT "0 EXIT":PRINT "PRESS NUMBER - NO ENTER"
80 A$=INKEY$:IF A$="" THEN 80
90 IF A$="0" THEN END
100 IF A$="4" THEN DEFUSR0=&HFA18:PRINT #-2,"CLOCK":PRINT USR0(0);USR0(1);USR0(2):END
110 IF A$<>"1" AND A$<>"2" AND A$<>"3" THEN 80
120 IF PEEK(&HFC0A)<>1 THEN PRINT "RUN AVBMIR3 FIRST":END
130 PRINT "GRAPHICS TEST ";A$
140 EXEC &HFC0F
150 PRINT #-2,"BEGIN:MODE 2:CLS 1:BORDER 0:DCLS:COMMIT"
160 PRINT #-2,"COLOR 63:LINE 20,20,200,120:CIRCLE 120,80,30"
170 PRINT #-2,"INK 63:TEXT 1,1,'HDMI GRAPHICS TEST':COMMIT"
180 IF A$="1" THEN 180
190 FOR I=1 TO 3000:NEXT
200 IF A$="3" THEN A=1/0
210 END
'''
(w/'MIRTEST.BAS').write_text(demo)
avbmenu=(ROOT/'coco/basic/AVBMENU.BAS').read_text()
hud=(ROOT/'coco/basic/HUD.BAS').read_text().replace('EXEC 28425','EXEC &HFC0F',1)
pair=(ROOT/'coco/basic/PAIR.BAS').read_text()
(w/'PAIR.BAS').write_text(pair)
(w/'AVBMENU.BAS').write_text(avbmenu)
(w/'HUD.BAS').write_text(hud)
(w/'AVBMIR3.DSK').write_bytes(dsk(files+[('AVBMIR3','BAS',0,0,basic_file(s)),('MIRTEST','BAS',0,0,basic_file(demo)),('AVBMENU','BAS',0,0,basic_file(avbmenu)),('HUD','BAS',0,0,basic_file(hud)),('PAIR','BAS',0,0,basic_file(pair))]))

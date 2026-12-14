#!/usr/bin/env python3
"""Original Meteor Defender artwork and audio; generated assets CC0, code GPL-2.0-or-later."""
from pathlib import Path
import math,random,wave,struct,sys
from PIL import Image,ImageDraw,ImageFont,ImageFilter
out=Path(sys.argv[1]);v=out/'video/042';sfx=out/'games/METEOR/sfx';music=out/'music'
for p in (v,sfx,music):p.mkdir(parents=True,exist_ok=True)
font='/System/Library/Fonts/Supplemental/Arial Bold.ttf'
def text(d,xy,t,size,fill):d.text(xy,t,font=ImageFont.truetype(font,size),fill=fill)
r=random.Random(42)
bg=Image.new('RGB',(1920,1080));d=ImageDraw.Draw(bg)
for y in range(1080):
 c=(5+int(6*y/1080),9+int(7*y/1080),25+int(24*y/1080));d.line((0,y,1920,y),fill=c)
neb=Image.new('RGBA',bg.size);nd=ImageDraw.Draw(neb)
for x,y,c in [(400,420,(34,42,180,55)),(1250,600,(95,30,120,65)),(1580,320,(0,100,130,55))]:nd.ellipse((x-400,y-260,x+400,y+260),fill=c)
bg=Image.alpha_composite(bg.convert('RGBA'),neb.filter(ImageFilter.GaussianBlur(100)));d=ImageDraw.Draw(bg)
for i in range(330):
 x=r.randrange(35,1885);y=r.randrange(145,985);z=r.choice([1,1,1,2,3]);c=r.choice(['#6585bd','#48cbdc','#c7dfff','#e6b8e9']);d.ellipse((x,y,x+z,y+z),fill=c)
d.rounded_rectangle((48,22,1872,127),24,fill='#0c2034',outline='#237a95',width=3)
text(d,(80,52),'SHIELDS',26,'#7fe6ef');text(d,(680,51),'WAVE',26,'#7fe6ef');text(d,(1260,51),'SCORE',26,'#7fe6ef')
for x in range(80,1840,80):d.line((960,715,x,1008),fill='#183447',width=2)
d.line((64,1008,1856,1008),fill='#24dcbd',width=4)
text(d,(90,1030),'A / D  MOVE      SPACE  FIRE',28,'#a9dae6');text(d,(1410,1030),'Q  RETURN TO BASIC',28,'#a9dae6')
bg.save(v/'arena.png')
sheet=Image.new('RGBA',(128*12,128))
def cell(n):return Image.new('RGBA',(128,128))
# Generated realistic artwork; retain exact 128px frame layout and alpha.
realistic=Image.open(Path(__file__).parent/'art/ship-meteors.png').convert('RGBA')
assert realistic.size==(512,128)
sheet.paste(realistic,(0,0))
effects=Image.open(Path(__file__).parent/'art/effects.png').convert('RGBA')
assert effects.size==(896,128)
sheet.paste(effects,(512,0))
im=cell(11);d=ImageDraw.Draw(im);d.polygon([(25,8),(60,8),(60,37),(43,58),(25,37)],fill='#22ddbb',outline='#b8ffee',width=3);sheet.paste(im,(1408,0));sheet.save(v/'sprites.png')
digits=Image.new('RGBA',(640,80));d=ImageDraw.Draw(digits)
for n in range(10):text(d,(n*64+8,3),str(n),58,'#e3fbff')
digits.save(v/'digits.png')
for name,title,sub in [('title','METEOR DEFENDER','PRESS SPACE TO LAUNCH'),('over','SECTOR LOST','R  TRY AGAIN       Q  RETURN TO BASIC')]:
 im=bg.copy();d=ImageDraw.Draw(im);d.rounded_rectangle((260,280,1660,770),40,fill='#0b192e',outline='#4dcfdf',width=4)
 f=ImageFont.truetype(font,84);box=d.textbbox((0,0),title,font=f);d.text(((1920-(box[2]-box[0]))/2,330),title,font=f,fill='#70f5ee')
 text(d,(475,474),'DEFEND THE OUTPOST. BREAK THE METEORS.',34,'#d4d6f4')
 text(d,(480 if name=='title' else 350,665),sub,38,'#ffc46a')
 ship=sheet.crop((0,0,128,128)).resize((128,128));im.alpha_composite(ship,(896,520));im.save(v/(name+'.png'))
(v/'bank.txt').write_text('mode 4\nimage 0 arena.png\nimage 1 title.png\nimage 2 over.png\nsheet 0 sprites.png 128x128\nsheet 1 digits.png 64x80\nfont 0 builtin\n')
def wav(path,samples):
 with wave.open(str(path),'wb') as f:f.setnchannels(2);f.setsampwidth(2);f.setframerate(22050);f.writeframes(b''.join(struct.pack('<hh',int(max(-1,min(1,a))*24000),int(max(-1,min(1,b))*24000)) for a,b in samples))
for name,dur in [('LASER',.15),('BLAST',.4),('DAMAGE',.5),('GAMEOVER',1.2)]:
 a=[];phase=0
 for k in range(int(22050*dur)):
  t=k/22050;u=t/dur;hz=(1400*(1-u)+180 if name=='LASER' else 150*(1-u)+40);phase+=2*math.pi*hz/22050
  val=(math.sin(phase)*.45+(r.uniform(-1,1)*.45 if name in ('BLAST','DAMAGE') else 0))*(1-u)**2;a.append((val,val))
 wav(sfx/(name+'.wav'),a)
notes=[45,52,57,60,45,52,55,59,41,48,53,57,43,50,55,59];a=[]
for k in range(22050*16):
 t=k/22050;step=int(t*4);u=(t*4)%1;note=notes[step%16]+12;f=440*2**((note-69)/12)
 melody=.13*(1-u)*math.sin(2*math.pi*f*t);bass=.13*math.sin(2*math.pi*(f/4)*t);kick=.15*math.sin(2*math.pi*65*t)*math.exp(-u*18);hat=r.uniform(-.025,.025)*math.exp(-u*22)
 a.append((melody+bass+kick+hat,melody*.8+bass+kick-hat))
wav(music/'202-meteor-defender.wav',a)
preview=bg.copy()
for n,x,y in [(0,896,884),(1,400,300),(2,1000,480),(3,1480,220),(10,896,690)]:preview.alpha_composite(sheet.crop((n*128,0,(n+1)*128,128)),(x,y))
preview.save(out/'preview.png')
print('Generated original 1080p art, sprites, four effects and 16-second music loop')

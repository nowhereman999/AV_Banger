#!/usr/bin/env python3
# GPL-2.0-or-later. Protocol validation + independent renderer plane.
from pathlib import Path
import ctypes as C,subprocess,sys
from test_fastprint3 import build_lib,feed,frame
w=Path(sys.argv[1]);w.mkdir(parents=True,exist_ok=True)
lib=build_lib(w/'backend');lib.test_init();out=C.create_string_buffer(260)
lib.test_mirror_ready(0,1)
assert feed(lib,frame(0x34,[0,1]))==frame(0x34,[3])
lib.test_mirror_ready(1,1)
clock=feed(lib,frame(0x33,bytes([1,7])+b'CLOCK'))
for payload in [bytes([0,1]),bytes([1,0])+bytes(range(32)),bytes([0,0]),bytes([2,1,255,65]),bytes([2,0,128])+bytes(range(128)),bytes([3,1]),bytes([3,0,0,0,2,65,66,1,255,1,67]),bytes([3,0,0,0,128])+bytes(128)+bytes([1,0,104])+bytes(104)]:
 assert feed(lib,frame(0x34,payload))==frame(0x34,[0])
 n=lib.test_video(out);assert out.raw[:n]==bytes([0x41,len(payload)+1,0x90])+payload
 assert feed(lib,frame(0x33,[2,7]))==clock,'mirror changed cached CLOCK result'
for payload in [b'',bytes([0]),bytes([0,2]),bytes([1,16])+bytes(32),bytes([1,0])+bytes(31),bytes([2,0,0]),bytes([2,2,0,65]),bytes([2,1,255,65,66]),bytes([2,0,0])+bytes(129),bytes([3]),bytes([3,0]),bytes([3,16]),bytes([3,1,0]),bytes([3,1,0,0,0]),bytes([3,1,1,255,2,65,66]),bytes([3,1,0,0,2,65]),bytes([3,1,0,0,129])+bytes(129),bytes([3,1])+bytes(239)]:
 assert feed(lib,frame(0x34,payload))==frame(0x34,[2])
lib.test_mirror_ready(1,0);assert feed(lib,frame(0x34,[0,1]))==frame(0x34,[4])
lib.test_mirror_ready(0,1);assert feed(lib,frame(0x34,bytes([1,0])+bytes(32)))==frame(0x34,[3])
print('PASS host capability, validation, queue-full, lost-renderer and cached-result isolation')
# Screen from the real-ROM mixed editing run; render separately through actual scene pipeline.
grid=(w/'build/editing128/mirror.bin').read_bytes()
cmds=['0 41 03 90 00 01']
for offset in range(0,512,128):cmds.append('0 '+bytes([0x41,132,0x90,2,offset>>8,offset&255]).hex(' ')+ ' '+grid[offset:offset+128].hex(' '))
# Graphics reset/ink must not clear the mirror. Disable returns to graphics.
cmds += ['1 40 00','2 41 03 90 00 00','3 40 01 00','3 41 03 90 00 01','4 '+bytes([0x41,35,0x90,1,0,1,65,0x8f,0x80]+[96]*28).hex(' ')]
script=w/'render.txt';script.write_text('\n'.join(cmds)+'\n')
subprocess.run(['build/avbvideo','--bank','testassets/video','--headless',str(w/'render'),'--script',str(script),'--ticks','4','--canvas','0'],check=True)
from PIL import Image
im0=Image.open(w/'render/frame_0000.png');im1=Image.open(w/'render/frame_0001.png');im2=Image.open(w/'render/frame_0002.png')
assert im0.size==(1024,768) and im2.size==(320,180), 'mirror/graphics dimensions leaked'
assert len(set(im0.convert('RGB').getchannel('G').tobytes()))>2, 'font lost antialias coverage'
assert im0.tobytes()==im1.tobytes(),'VRESET damaged terminal plane'
assert im0.tobytes()!=im2.tobytes(),'disable did not reveal graphics'
assert len(set(im0.convert("RGB").tobytes()))>=2
print('PASS actual renderer screen, VRESET isolation and disable')

im4=Image.open(w/'render/frame_0004.png').convert('RGB')
for y in range(48):
 for x in range(32):
  assert im4.getpixel((x,y))!=im4.getpixel((x+32,y)),'inverse cells not complementary'
  assert im4.getpixel((x+64,y))==(0,255,0),'solid SG4 cursor must fill cell'
  assert im4.getpixel((x+96,y))==(0,0,0),'empty SG4 cell must be black'
print('PASS inverse characters and semigraphics/cursor cell rendering')

# Atomic scroll+patch rendering, plus malformed transaction rejection before mutation.
base=bytes(65+(i//32)%26 for i in range(512))
commands=['0 41 03 90 00 01']
for off in range(0,512,128):commands.append('0 '+bytes([65,132,144,2,off>>8,off&255]).hex(' ')+' '+base[off:off+128].hex(' '))
batch=bytes([3,1,1,224,2,90,89,0,3,1,88])
commands.append('1 '+bytes([65,len(batch)+1,144]).hex(' ')+' '+batch.hex(' '))
# Malformed second record: even the scroll and valid first record must not apply.
bad=bytes([3,1,0,0,1,65,1,255,2,66])
commands.append('2 '+bytes([65,len(bad)+1,144]).hex(' ')+' '+bad.hex(' '))
expected=bytearray(base[32:]+bytes([96])*32);expected[480:482]=b'ZY';expected[3]=88
commands.append('3 41 03 90 00 01')
for off in range(0,512,128):commands.append('3 '+bytes([65,132,144,2,off>>8,off&255]).hex(' ')+' '+expected[off:off+128].hex(' '))
script=w/'batch-render.txt';script.write_text('\n'.join(commands)+'\n')
subprocess.run(['build/avbvideo','--bank','testassets/video','--headless',str(w/'batch-render'),'--script',str(script),'--ticks','3','--canvas','0'],check=True)
ims=[Image.open(w/f'batch-render/frame_{i:04d}.png').tobytes() for i in (1,2,3)]
assert ims[0]==ims[1]==ims[2], 'scroll/patch mismatch or malformed batch partially mutated screen'
print('PASS atomic scroll+multiple patches and malformed-batch no-mutation')

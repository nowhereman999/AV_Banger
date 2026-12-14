"""Compare the renderer's logical RGB canvas against the checked-in demo image."""
import argparse
from pathlib import Path
import subprocess
import tempfile
from PIL import Image
from test_basic import ROOT, parse

root = Path(ROOT)
bank = root/'testassets/video'
gold = bank/'golden/demo.png'
parser = argparse.ArgumentParser()
parser.add_argument('--update-golden',action='store_true')
opts = parser.parse_args()

_SUB = bytes([
    0,1,1,4,2,2,3,2,2,1,1,4,0,0,0,0,
    3,5,3,6,4,2,3,2,2,2,5,2,1,5,3,3,
    1,2,4,2,2,2,0,0,0,0,0,0,0,0,0,0,
    2,4,5,5,3,2,2,4,2,6,0,0,0,0,0,0,
    1,2,2,1,5,5,3,1,0,0,0,0,0,0,0,0,
    1,8,8,8,5,5,11,9,4,0,7,4,0,0,0,0,
    5,6,1,2,2,0,0,0,3,0,8,0,0,0,0,0,
    0,0,1,1,0,0,0,0,1,3,5,2,0,0,0,0,
])
_HDR = {0x40:1,0x41:1,0x42:3,0x43:2,0x44:2,0x45:0,0x46:4,0x47:3,0x48:2,0x4b:2}

def wire_parts(packet):
    i=0
    out=[]
    while i<len(packet):
        op=packet[i]
        h=_HDR[op]
        body=packet[i+1] if op==0x41 else (_SUB[packet[i+1]] if op==0x40 and h else 0)
        n=1+h+body
        out.append(packet[i:i+n]); i+=n
    return out

def encode(line):
    count, packet, flags = parse(line)
    assert count >= 1 and not flags, (line, flags)
    parts=wire_parts(packet)
    assert sum(len(p) for p in parts)==len(packet)
    if len(parts)==1:
        return packet.hex(' ')
    return [p.hex(' ') for p in parts]

assert encode("TEXT 1,2,'Hi: A,B'") == '41 0a 81 01 02 48 69 3a 20 41 2c 42'
assert encode('NUM 2,-1') == '47 02 ff ff'
assert encode('NUM 0,65535') == '47 00 ff ff'
assert parse('NUM 0,65536')[2]
assert parse('COLOR 300')[2]
lines=[]
for line in (root/'coco/basic/AVBVIDEO.BAS').read_text().splitlines():
    if 'PRINT #-2' in line and 'BASIC MODE' not in line:
        for cmd in line.split('"')[1].split(':'):
            # RESET is link-level (parse flags); VRESET must not run in the still script.
            # The program still sends RESET after the key wait.
            if parse(cmd)[2]:
                continue
            lines.append(f'0 {encode(cmd)}')
lines += [f'1 {encode("BEGIN")}',f'1 {encode("COLOR 12")}',f'1 {encode("FILL -4,0,6,2")}']
subprocess.run(['make','avbvideo'],cwd=root,check=True)
with tempfile.TemporaryDirectory() as td:
    folder=Path(td)
    script=folder/'commands'
    script.write_text('\n'.join(lines))
    subprocess.run([root/'build/avbvideo','--bank',bank,'--headless',folder,'--script',script,'--ticks','7'],check=True)
    def frame(n):
        return Image.open(folder/f'frame_{n:04}.png').convert('RGB')
    opening=frame(0)
    assert opening.size == (320,180) and opening.getpixel((0,0))==(0,0,170)
    assert opening.getpixel((160,85)) != opening.getpixel((0,0))
    assert (255,255,255) in {rgb for _,rgb in opening.crop((16,16,88,24)).getcolors()}
    assert (255,255,255) in {rgb for _,rgb in opening.crop((16,32,48,40)).getcolors()}
    if opts.update_golden: opening.save(gold)
    assert opening.tobytes()==Image.open(gold).convert('RGB').tobytes()
    assert frame(6).tobytes()==opening.tobytes()
    assert frame(7).getpixel((0,0))==(85,0,170)
    assert frame(7).getpixel((2,0))==opening.getpixel((2,0))
print('PASS demo image, text, score, explicit commit and six-tick fallback commit')

# Sprite golden: BANK 1 sheet, SPRITE appears, MOVE arrives after t ticks, ANIM changes frame.
HAT = (200, 16, 16)
sprite_gold = bank/'golden/sprite.png'
# sprite 0 stays put; sprite 1 glides 8 ticks from 10,80 to 90,80.
def script_row(tick, cmd):
    enc = encode(cmd)
    if isinstance(enc, str):
        return [f'{tick} {enc}']
    return [f'{tick} {part}' for part in enc]

sprite_lines = []
for cmd in ('BANK 1','MODE 2','CLS 0','SPRITE 0,40,80,0','SPRITE 1,10,80,0','MOVE 1,90,80,8','ANIM 0,0,3,8,0'):
    sprite_lines += script_row(0, cmd)
with tempfile.TemporaryDirectory() as td:
    folder=Path(td)
    script=folder/'commands'
    script.write_text('\n'.join(sprite_lines))
    subprocess.run([root/'build/avbvideo','--bank',bank,'--headless',folder,'--script',script,'--ticks','16'],check=True)
    def sframe(n):
        return Image.open(folder/f'frame_{n:04}.png').convert('RGB')
    opening=sframe(0)
    assert opening.size==(320,180)
    assert opening.getpixel((0,0))==(0,0,0)
    # hero hat is at local (4,0)..; transparent at (0,0)
    assert opening.getpixel((40+4,80))==HAT, opening.getpixel((40+4,80))
    assert opening.getpixel((40,80))==(0,0,0)  # transparent corner
    # sprite 1 still at start on tick 0
    assert opening.getpixel((10+4,80))==HAT
    assert opening.getpixel((90+4,80))==(0,0,0)
    if opts.update_golden: opening.save(sprite_gold)
    assert opening.tobytes()==Image.open(sprite_gold).convert('RGB').tobytes()
    arrived=sframe(8)
    assert arrived.getpixel((90+4,80))==HAT, arrived.getpixel((90+4,80))
    assert arrived.getpixel((10+4,80))==(0,0,0)
    # sprite 0 still in place
    assert arrived.getpixel((40+4,80))==HAT
    # ANIM speed 8, mode once: after 8 ticks the frame advances to 1 (hat still same colour)
    # After 8 more (tick 16) it would try frame 2, then 3, then stop at 3. At tick 8, one step -> frame 1.
    # Frame 1 has a hat brim pixel at local (3,2)
    assert sframe(8).getpixel((40+3,80+2))==HAT
print('PASS sprite bank, SPRITE appearance, MOVE arrival and ANIM step')

# Tile-map golden: BANK 2 (tiles + map), MAP shows it, SCROLL jumps, TILE edits a cell, SCROLL x,y,t
# glides, SCROLLV drifts, CAMERA follows a sprite and stops at the map edge, MAP 255 hides it.
GRASS, WATER, BRICK, MORTAR, SAND = (34,139,34), (30,90,200), (150,60,40), (200,200,190), (220,190,120)
scroll_gold = bank/'golden/scroll.png'
assert encode('MAP 0') == '40 30 01 00' and encode('MAP') == '40 30 01 00' and encode('MAP 255') == '40 30 01 ff'
assert encode('SCROLL 320,0') == '40 33 01 01 40 00 00'
assert encode('SCROLL -8,16,30') == '40 39 01 ff f8 00 10 1e'
assert encode('TILE 30,4,2') == '40 31 01 1e 04 02'
assert encode('SCROLLV -16,32') == '40 34 01 f0 20'
assert encode('CAMERA 0') == '40 38 00 10' and encode('CAMERA 3,40') == '40 38 03 28'
for prog in ('AVBSPRIT.BAS', 'AVBSCROL.BAS'):            # every sample line parses cleanly
    for line in (root/'coco/basic'/prog).read_text().splitlines():
        if 'PRINT #-2' in line and 'BASIC MODE' not in line:
            for cmd in line.split('"')[1].split(':'):
                if parse(cmd)[2]:                        # skip link-level RESET
                    continue
                encode(cmd)
scroll_cmds = [(0,'BANK 2'),(0,'MODE 2'),(0,'CLS 0'),(0,'MAP 0'),
               (1,'SCROLL 320,0'),(2,'TILE 30,4,2'),(3,'SCROLL 0,0,10'),
               (14,'SCROLLV 32,0'),(21,'SCROLLV 0,0'),
               (22,'SPRITE 0,300,200,0'),(22,'CAMERA 0,16'),(24,'MOVE 0,620,370,0'),(26,'MAP 255')]
scroll_lines = []
for tick, cmd in scroll_cmds:
    scroll_lines += script_row(tick, cmd)
with tempfile.TemporaryDirectory() as td:
    folder=Path(td)
    script=folder/'commands'
    script.write_text('\n'.join(scroll_lines))
    subprocess.run([root/'build/avbvideo','--bank',bank,'--headless',folder,'--script',script,'--ticks','26'],check=True)
    def mframe(n):
        return Image.open(folder/f'frame_{n:04}.png').convert('RGB')
    opening=mframe(0)
    assert opening.size==(320,180)
    assert opening.getpixel((0,0))==BRICK and opening.getpixel((5,20))==BRICK, opening.getpixel((0,0))
    assert opening.getpixel((24,24))==GRASS
    if opts.update_golden: opening.save(scroll_gold)
    assert opening.tobytes()==Image.open(scroll_gold).convert('RGB').tobytes()
    jumped=mframe(1)                                    # scroll 320,0: the lake (map x 448) is at screen x 128
    assert jumped.getpixel((130,50))==WATER, jumped.getpixel((130,50))
    assert jumped.getpixel((100,50))==GRASS, jumped.getpixel((100,50))
    assert mframe(2).getpixel((165,66))==BRICK          # TILE 30,4,2 inside the lake
    assert mframe(1).getpixel((165,66))==WATER
    mid=mframe(8)                                        # glide 320 -> 0 over 10 ticks: halfway, x 160
    assert mid.getpixel((161,100))==SAND and mid.getpixel((159,100))==GRASS, (mid.getpixel((161,100)), mid.getpixel((159,100)))
    assert mframe(13).tobytes()==opening.tobytes()       # arrived back at 0,0 (edited tile is off-screen)
    drift=mframe(20)                                     # SCROLLV 32 = 2 px/tick for 6 ticks: x 12
    assert drift.getpixel((2,8))==BRICK and drift.getpixel((5,20))==GRASS, (drift.getpixel((2,8)), drift.getpixel((5,20)))
    assert mframe(21).tobytes()==mframe(22).tobytes()        # SCROLLV 0,0 stopped the drift
    cam=mframe(23)                                       # camera: scroll 132,102, sprite at screen 168,98
    assert cam.getpixel((168+4,98))==HAT, cam.getpixel((168+4,98))
    edge=mframe(25)                                      # clamped at the map edge 320,204
    assert edge.getpixel((300+4,166))==HAT, edge.getpixel((300+4,166))
    assert edge.getpixel((319,179))==BRICK or edge.getpixel((319,179))==MORTAR
    assert mframe(26).getpixel((100,50))==(0,0,0)       # MAP 255 hides the map
print('PASS tile-map bank, MAP, SCROLL jump and glide, TILE, SCROLLV drift, CAMERA follow and edge clamp')

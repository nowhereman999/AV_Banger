"""Check BASIC mode selection, virtual drawing coordinates and HDMI geometry."""
import shlex
import subprocess
import tempfile
from pathlib import Path
from PIL import Image
from test_basic import ROOT, parse

root = Path(ROOT)
renderer = root/'build/avbvideo'
# Native size for the headless backend.
sizes = [(256,192), (320,200), (320,180), (640,360), (1280,720),
         (128,96), (128,192), (320,192), (640,192), (640,480),
         (800,600), (1280,720), (1920,1080)]
lines = []


def send(t, cmd):
    count, data, flags = parse(cmd)
    assert count == 1 and not flags, (cmd, count, data, flags)
    lines.append(f'{t} {data.hex(" ")}')
    return data


for bad in ['MODE 13', 'PMODE 5', 'HSCREEN 0', 'HSCREEN 5', 'ASPECT 3','PMODE -1']:
    assert parse(bad)[0] == 0, bad
cases = [(f'MODE {i}', i) for i in range(13)]
cases += [(f'HSCREEN {i}', m) for i,m in enumerate([7,7,8,8],1)]
cases += [(f'PMODE {i}', m) for i,m in enumerate([5,5,6,6,0])]
cases += [('MODE 5',5)]
for t,(cmd,m) in enumerate(cases):
    w,h = (256,192) if cmd.startswith('P') else sizes[m]
    send(t,cmd)
    send(t,'CLS 0')
    send(t,'RGB 5,17,250')
    send(t,f'BOX 0,0,{w},{h}')
    send(t,'RGB 9,23,77')
    send(t,f'PAINT {w-4},{h-4}')
    send(t,f'PIXEL {w-1},{h-1},254,80,2')
    send(t,'PIXEL -1,0,2,2,2')
    send(t,f'PLOT {w},0')
    assert send(t,f'ASPECT {t%3}') == bytes([0x41,2,0x92,t%3])
    if cmd == 'MODE 5':
        send(t,'PIXEL 128,0,55,55,55')
        send(t,'PIXEL 64,48,44,44,44')

with tempfile.TemporaryDirectory() as tmp:
    folder = Path(tmp)
    script = folder/'commands'
    script.write_text('\n'.join(lines)+'\n')
    subprocess.run([renderer,'--bank',root/'testassets/video','--headless',folder,
                    '--script',script,'--ticks',str(len(cases))],check=True)
    for t,(cmd,m) in enumerate(cases):
        im = Image.open(folder/f'frame_{t:04}.png').convert('RGB')
        assert im.size == sizes[m], (cmd, im.size)
        w,h = im.size
        for point in [(0,0),(0,h-1),(w-1,0)]:
            assert im.getpixel(point) == (5,17,250), (cmd, point,im.getpixel(point))
        assert im.getpixel((w-1,h-1)) == (254,80,2), cmd
        assert im.getpixel((w-2,h-2)) == (9,23,77), cmd
        if cmd == 'MODE 5':
            assert im.getpixel((64,48)) == (44,44,44)
    src = folder/'geometry.c'
    src.write_text('''
#include "viewport.h"
#include <assert.h>
int main(void) {
    SDL_Rect r=avb_viewport(1920,1080,640,192,1,0);
    assert(r.x==240 && r.y==0 && r.w==1440 && r.h==1080);
    r=avb_viewport(1920,1080,640,192,0,0);
    assert(r.w==1920 && r.h==576 && r.y==252);
    r=avb_viewport(1920,1080,640,192,2,0);
    assert(r.w==1920 && r.h==1080);
    r=avb_viewport(1920,1080,1024,768,2,1);
    assert(r.w==1440 && r.h==1080);
    r=avb_viewport(1024,768,1920,1080,0,0);
    assert(r.w==1024 && r.h==576 && r.y==96);
}
''')
    flags = shlex.split(subprocess.check_output(['pkg-config','--cflags','sdl2'],text=True))
    subprocess.run(['cc','-I',root/'avbvideo',*flags,src,'-o',folder/'geometry'],check=True)
    subprocess.run([folder/'geometry'],check=True)
print('PASS 13 modes, PMODE, HSCREEN, aspect, mirror, clipping and virtual drawing coordinates')

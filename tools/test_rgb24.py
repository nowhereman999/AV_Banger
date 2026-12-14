"""Exercise BASIC encoding and the headless renderer together."""
from pathlib import Path
import subprocess
import tempfile
from PIL import Image
from test_basic import ROOT, parse

root = Path(ROOT)
lines = []


def send(tick, command):
    count, data, flags = parse(command)
    assert count == 1 and not flags, (command, count, data, flags)
    lines.append(f'{tick} {data.hex(" ")}')
    return data


for bad in ('RGB 256,0,0', 'RGB 1,2', 'PIXEL 1,2,3,4,-1', 'PIXEL 1,2,3,4,5,6'):
    assert not parse(bad)[0], bad
assert parse('RG 1,2,3:PX 4,5,6,7,8') == parse('RGB 1,2,3:PIXEL 4,5,6,7,8')
assert parse('RG 1,2,3:PX 4,5,6,7,8')[0] == 2
send(0, 'MODE 4')
send(0, 'CLS 1')
send(0, 'COLOR 7')
assert send(0, 'PIXEL 960,540,255,128,0') == bytes.fromhex('41 08 8f 03 c0 02 1c ff 80 00')
send(0, 'PLOT 0,0')
assert send(0, 'RGB 12,34,56') == bytes.fromhex('41 04 8e 0c 22 38')
send(0, 'BOX 10,10,8,8')
send(0, 'RGB 1,2,3')
send(0, 'PAINT 11,11')
send(0, 'PIXEL 1,0,0,0,0')
send(0, 'PIXEL -1,0,1,2,3')
send(0, 'LINE 2,0,5,0')
send(0, 'FILL 6,0,3,2')
send(0, 'COLOR 7')
send(0, 'PLOT 3,0')
send(0, 'PALETTE 7,254,253,252')
for i in range(257):
    send(1+i//64, f'PIXEL {i},30,{i%256},{i//256},127')
send(6, 'DCLS')
with tempfile.TemporaryDirectory() as tmp:
    folder = Path(tmp)
    script = folder/'commands'
    script.write_text('\n'.join(lines)+'\n')
    subprocess.run([root/'build/avbvideo', '--bank', root/'testassets/video',
                    '--headless', folder, '--script', script, '--ticks', '7'], check=True)
    frame = Image.open(folder/'frame_0005.png').convert('RGB')
    for point, expected in [((960,540),(255,128,0)), ((0,0),(254,253,252)),
                            ((1,0),(0,0,0)), ((2,0),(1,2,3)), ((3,0),(254,253,252)),
                            ((8,1),(1,2,3)), ((10,10),(12,34,56)), ((16,16),(1,2,3))]:
        assert frame.getpixel(point) == expected, (point, frame.getpixel(point))
    assert len(frame.crop((0,30,257,31)).getcolors(257)) == 257
    cleared = Image.open(folder/'frame_0006.png').convert('RGB')
    assert len(cleared.getcolors()) == 1
print('PASS BASIC RGB, PIXEL, clipping, indexed coexistence, paint, 257 colours and clear')

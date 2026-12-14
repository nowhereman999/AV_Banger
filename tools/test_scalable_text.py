"""BASIC to headless PNG tests for the graphics text layer."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
from PIL import Image
from test_basic import ROOT, parse

root = Path(ROOT)
lines = []


def send(tick, *commands):
    for cmd in commands:
        count, data, flags = parse(cmd)
        assert count == 1 and not flags, (cmd, count, data, flags)
        lines.append(f'{tick} {data.hex(" ")}')


for cmd in ('TEXTSIZE 0', 'TEXTSIZE 9', 'INKRGB 256,0,0', "PRINT@ 65536,'A'",
            "TEXTXY 1,'HELLO'", "CENTER -1,'A'"):
    assert not parse(cmd)[0], cmd
assert parse("PRINT@ 321,'Hi'")[1] == bytes.fromhex('41 05 97 01 41 48 69')
assert parse("FONT 1:TEXTSIZE 3:INKRGB 12,34,56:CENTER 2,'Hello'")[0] == 4
send(0,'MODE 7','CLS 0','INKRGB 12,34,56',"TEXT 0,0,'A'")
send(1,'TCLS','TEXTSIZE 2',"CENTER 1,'A'", "PRINT@ 41,'A'", "TEXTXY 57,71,'A'")
send(2,'TCLS','FONT 1','TEXTSIZE 4',"CENTER 0,'Abc'", "TEXTXY -8,120,'g'")
send(3,'MODE 7','CLS 0','WINDOW 1,1,1,2,2','TWIN 1','INKRGB 12,34,56',
     "PRINT@ 2,'A'",'INKRGB 210,70,5',"PRINT@ 3,'AA'")
send(4,'TCLS 1','TWIN 0','PALETTE 6,60,50,40','INK 6,6',"TEXT 0,0,' '")
send(5,'TCLS','FONT 1','TEXTSIZE 8','INKRGB 12,34,56',"CENTER 0,'ABCD'")
send(6,'MODE 12','CLS 0','INKRGB 12,34,56',"PRINT@ 32399,'A'")
send(7,'MODE 5','CLS 0','TEXTSIZE 8','FONT 1','INKRGB 12,34,56',"CENTER 0,'Aa'")
send(8,'MODE 7','CLS 0','FONT 1','TEXTSIZE 1','INKRGB 12,34,56',"TEXT 0,0,'Mixed'")
send(9,'TCLS','FONT 0','TEXTSIZE 1','INKRGB 12,34,56',"TEXTXY -2,-2,'A'")

with TemporaryDirectory() as tmp:
    folder = Path(tmp)
    script = folder/'commands'
    script.write_text('\n'.join(lines)+'\n')
    subprocess.run([root/'build/avbvideo','--bank',root/'testassets/video',
                    '--headless',folder,'--script',script,'--ticks','10'],check=True)

    def frame(t):
        return Image.open(folder/f'frame_{t:04}.png').convert('RGB')

    glyph = frame(0).crop((0,0,8,8))
    assert glyph.getpixel((3,0)) == (12,34,56)
    scaled = glyph.resize((16,16),Image.Resampling.NEAREST)
    for x,y in [(152,16),(16,32),(57,71)]:
        assert frame(1).crop((x,y,x+16,y+16)) == scaled, (x,y)
    term = frame(2).crop((112,0,208,48))
    assert len(term.getcolors()) > 3 and term.getbbox()
    assert frame(2).crop((0,120,24,168)).getbbox()
    assert frame(3).crop((8,8,16,16)) == glyph
    assert frame(3).getpixel((11,16)) == (210,70,5)
    assert frame(4).getbbox() == (0,0,8,8) and frame(4).getpixel((1,1)) == (60,50,40)
    assert frame(5).getbbox()[2] > 220
    assert frame(6).crop((1912,1072,1920,1080)) == glyph
    assert frame(7).getbbox()[2] > 64
    assert frame(8).getbbox()[2] > 32
    assert frame(9).crop((0,0,6,6)) == glyph.crop((2,2,8,8))
print('PASS text size, centring, PRINT@, pixel placement, scrolling, RGB, palette, terminal and clipping')

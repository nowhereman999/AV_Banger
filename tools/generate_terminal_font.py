#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Build AVB Terminal Raster coverage from the bundled, unmodified OFL font."""
from pathlib import Path
from PIL import Image,ImageDraw,ImageFont
root=Path(__file__).resolve().parents[1]
f=ImageFont.truetype(str(root/'assets/fonts/mirror-terminal/IBMPlexMono-Medium.ttf'),40)
packed=[]
for code in range(32,127):
 im=Image.new('L',(32,48));ImageDraw.Draw(im).text((4,38),chr(code),font=f,fill=255,anchor='ls')
 q=[(v+8)//17 for v in im.tobytes()]
 packed.extend((q[i]<<4)|q[i+1] for i in range(0,len(q),2))
out='/* Generated AVB Terminal Raster. Font data: OFL-1.1; see assets/fonts/mirror-terminal/OFL.txt. */\n'
out+='static const unsigned char terminal_coverage[]={\n'
out+=''.join(','.join(str(b) for b in packed[i:i+32])+',\n' for i in range(0,len(packed),32))+'};\n'
(root/'avbvideo/terminal_font.h').write_text(out)
print('Generated',len(packed),'bytes of four-bit coverage')

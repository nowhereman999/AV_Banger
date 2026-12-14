"""Shared HDMI-only graphics-page release for Extended Color BASIC/CoCo3.
GPL-2.0-or-later. Uses the ROM PCLEAR relocation path, retaining disk buffers.
"""
def zero_pages(first, legacy_ecb10=False):
    text = f'''{first} IF PEEK(25)=PEEK(188) AND PEEK(26)=1 THEN {first+4}
{first+1} IF PEEK(&H96A5)<>147 OR PEEK(&H96A6)<>25 THEN PRINT "UNVERIFIED PCLEAR ROM":END
{first+2} RESTORE:FOR Z=0 TO 8:READ B:POKE 1024+Z,B:NEXT:EXEC 1024
{first+3} DATA 198,1,150,188,31,2,126,150,165
{first+4} CLS
'''
    if legacy_ecb10:
        text = text.replace(
            f'{first+1} IF PEEK(&H96A5)<>147 OR PEEK(&H96A6)<>25 THEN PRINT "UNVERIFIED PCLEAR ROM":END',
            f'{first+1} P=165:IF PEEK(&H96A7)=147 AND PEEK(&H96A8)=25 AND PEEK(&H96A9)=211 AND PEEK(&H96AA)=27 THEN P=167 ELSE IF PEEK(&H96A5)<>147 OR PEEK(&H96A6)<>25 THEN PRINT "UNVERIFIED PCLEAR ROM":END')
        text = text.replace('NEXT:EXEC 1024', 'NEXT:POKE 1032,P:EXEC 1024')
    return text

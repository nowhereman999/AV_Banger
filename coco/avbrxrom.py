"""Self-written CoCo 3 test ROM builder for the AVBRX helper (no Tandy code). GPL-2.0-or-later.

The ROM plays the part of a BASIC program: it prints text lines on the bit-banger like PRINT #-2
(wait for READY before each character, start bit, 8 data bits, stop bit, 80 + 16 x ($95-$96)
cycles a bit, as BASIC times it), calls the helper through stubbed INTCNV/GIVABF entry points after a
question, and prints the sixteen answer words back as a text line "=hhhh,...,hhhh" (REV-8: AVBRX keeps 16).
Script steps: ('speed', fast, N)  ('say', 'TEXT')  ('ask', 'TEXT')  ('wait', ticks of ~1 ms).
"""
import subprocess, tempfile, os

HELPER_ORG = 0x7E00
def build_rom(helper_bin, script, lwasm='/workspace/tools/bin/lwasm'):
    strings, steps = [], []
    for st in script:
        if st[0] == 'speed':
            steps.append(f" sta >${'FFD9' if st[1] else 'FFD8'}\n ldd #{st[2]}\n std >$0095")
        elif st[0] in ('say', 'ask'):
            lab = f"s{len(strings)}"; strings.append((lab, st[1]))
            steps.append(f" ldu #{lab}\n jsr sendstr" + ("\n jsr askit" if st[0] == 'ask' else ""))
        elif st[0] == 'wait':
            steps.append(f" ldy #{st[1]}\n jsr waitms")
    src = f"""
 org $8000
 orcc #$50
 lds #$7000
 clra
 tfr a,dp
 clr >$FF01
 clr >$FF00
 lda #$34
 sta >$FF01
 clr >$FF03
 lda #$FF
 sta >$FF02
 lda #$34
 sta >$FF03
 clr >$FF21
 lda #$FE
 sta >$FF20
 lda #$34
 sta >$FF21
 lda #$02
 sta >$FF20
 clr >$FF23
 lda #$F8
 sta >$FF22
 lda #$34
 sta >$FF23
 ldx #helper
 ldu #${HELPER_ORG:04X}
 ldy #{len(helper_bin)}
cp lda ,x+
 sta ,u+
 leay -1,y
 bne cp
 ldd #87
 std >$0095
""" + "\n".join(steps) + """
forever bra forever

; ---- PRINT #-2 model: A = character
sendch pshs a,b,x
sc1 ldb >$FF22
 lsrb
 bcs sc1
 bsr mark
 clrb
 bsr out
 ldb #8
sc2 pshs b
 clrb
 lsra
 rolb
 aslb
 bsr out
 puls b
 decb
 bne sc2
 bsr mark
 puls a,b,x,pc
mark ldb #2
out stb >$FF20
 bsr dly
dly ldx >$0095
 leau ,u++  ; 7, preserves string pointer
dl1 leax -1,x
 bne dl1
 rts
sendstr lda ,u+
 beq ss1
 bsr sendch
 bra sendstr
ss1 lda #13
 bra sendch

; ---- USR0(0) then USR0(1..15); print "=w0,w1,...,w15"
askit ldd #0
 std >$0200
 jsr $""" + f"{HELPER_ORG:04X}" + """
 ldd >$0202
 std >$0210
 ldx #$0212
 stx >$0232
 ldd #1
ak0 std >$0230
 std >$0200
 jsr $""" + f"{HELPER_ORG:04X}" + """
 ldd >$0202
 ldx >$0232
 std ,x++
 stx >$0232
 ldd >$0230
 addd #1
 cmpd #16
 bne ak0
 lda #'=
 jsr sendch
 ldx #$0210
 ldy #16
ak1 lda ,x
 lsra
 lsra
 lsra
 lsra
 bsr hexd
 lda ,x+
 bsr hexd
 lda ,x
 lsra
 lsra
 lsra
 lsra
 bsr hexd
 lda ,x+
 bsr hexd
 leay -1,y
 beq ak2
 lda #',
 jsr sendch
 bra ak1
ak2 lda #13
 jmp sendch
hexd anda #15
 adda #'0
 cmpa #'9
 bls hx1
 adda #7
hx1 jmp sendch

; ---- about Y ms at 0.89 MHz
waitms ldx #110
wm1 leax -1,x
 bne wm1
 leay -1,y
 bne waitms
 rts
""" + "".join(f"{lab} fcc \"{t}\"\n fcb 0\n" for lab, t in strings) + "helper\n" + \
        "".join(f" fcb {','.join(str(b) for b in helper_bin[i:i+16])}\n" for i in range(0, len(helper_bin), 16))
    d = tempfile.mkdtemp(prefix='avbrxrom-')
    asm, code = os.path.join(d, 'rom.asm'), os.path.join(d, 'rom.code')
    open(asm, 'w').write(src)
    subprocess.run([lwasm, '-9', '--raw', '-o', code, asm], check=True)
    code = open(code, 'rb').read()
    rom = bytearray(b'\x12' * 0x8000)
    rom[:len(code)] = code
    assert len(code) < 0x3300, 'test ROM too big'
    rom[0x33ED:0x33F1] = bytes([0xFC, 0x02, 0x00, 0x39])   # INTCNV stub: LDD >$0200 ; RTS
    rom[0x34F4:0x34F8] = bytes([0xFD, 0x02, 0x02, 0x39])   # GIVABF stub: STD >$0202 ; RTS
    for v in range(0x7FF2, 0x8000, 2): rom[v:v + 2] = b'\x80\x00'
    path = os.path.join(d, 'avbrx.rom'); open(path, 'wb').write(rom)
    return path

def assemble_helper(asm_path, lwasm='/workspace/tools/bin/lwasm'):
    out = os.path.join(tempfile.mkdtemp(prefix='avbrx-'), 'AVBRX.BIN')
    subprocess.run([lwasm, '-9', '-f', 'raw', '-o', out, asm_path], check=True)
    return open(out, 'rb').read()

; AVBRX.ASM - read an AV_Banger answer from BASIC (WHERE / HIT / LOAD / JOY / GAME / HISCORE ...).
; GPL-2.0-or-later. Assemble: lwasm -9 -f raw -o AVBRX.BIN AVBRX.ASM  (position independent).
;
; Colour BASIC cannot read the printer (bit-banger) port, so this tiny helper does it.
; Put it in protected memory and call it with USR right after the question:
;     CLEAR 200,&H7DFF : (POKE the bytes to &H7E00) : DEFUSR0=&H7E00
;     PRINT #-2,"HIT 0,1":H=USR0(0)          H = word 0 of the answer (-32768 = no answer)
;     X=USR0(0):Y=USR0(1):F=USR0(2)           USR0(1..15) return words 1-15 of the last answer
;                                             (0 past the end of a shorter answer)
; The Pi answers after the line: it lets the line go to mark (busy), waits 20 ms and sends
; FF 7E len cmd w0H w0L ... chk (len 2-32: 1-16 words) at the BASIC speed, then holds READY again.
; REV-8: up to 16 words (HISCORE i answers 16); the old 4-word reader (277 bytes) reads only 4.
; The bit time comes from the same POKE 149/150 value PRINT #-2 uses ($95-$96: 87 = 600 baud,
; 1 = 9600 baud at 0.89 MHz), so the helper always listens at the speed BASIC talks.
; Needs Extended Colour BASIC (USR with an argument); interrupts are masked while it listens.

INTCNV  equ     $B3ED           ; FPA0 -> D (BASIC USR argument)
GIVABF  equ     $B4F4           ; D -> FPA0 (USR result)
BAUD    equ     $0095           ; PRINT #-2 bit delay count
PIA1B   equ     $FF22           ; b0 = RS-232 in (1 = mark/busy, 0 = space/READY or start bit)
LONGTO  equ     65535           ; first byte: 16-40 cycles a turn, at least 1.1 s at 0.89 MHz, 0.58 s at 1.79
SHORTTO equ     5000            ; next byte: at least 90 ms at 0.89 MHz, 45 ms at 1.79
BUFMAX  equ     32              ; data bytes (up to sixteen words)

        org     $7E00
start   jsr     INTCNV
        tsta
        bne     nores           ; negative or > 255: no such word
        tstb
        beq     listen
        cmpb    #15
        bhi     nores
        leax    buf+3,pcr       ; USR0(k): word k of the last answer
        aslb
        abx
        ldd     ,x
        jmp     GIVABF
nores   ldd     #$8000
        jmp     GIVABF

listen  pshs    cc
        orcc    #$50
        lbsr    clrbuf          ; no words left over from a longer answer
        leau    buf,pcr
        clr     cnt,pcr
        lda     #255
        sta     want,pcr
        ldy     #LONGTO
; ---- one byte: wait for mark (busy, a stop bit, or FF data), then for a start bit
rxbyte  lda     #1
wm      bita    >PIA1B          ; 5
        bne     ws              ; 3
        leay    -1,y            ; 5
        bne     wm              ; 3
        lbra    fail
ws      bita    >PIA1B          ; 5  four polls, 8 cycles apart ...
        beq     start1          ; 3
        bita    >PIA1B
        beq     start1
        bita    >PIA1B
        beq     start1
        bita    >PIA1B
        beq     start1
        leay    -1,y            ; ... and 8 cycles here
        bne     ws
        lbra    fail
; start bit seen about 9 cycles ago: first sample 1.5 bits after the edge
start1  ldb     #$80            ; 2  sentinel: falls out after 8 bits
        bsr     hdly            ; 18+8N
        bsr     hdly
        bsr     hdly
        pshs    x               ; 7  pad 47
        puls    x               ; 7
        pshs    x               ; 7
        puls    x               ; 7
        pshs    x               ; 7
        puls    x               ; 7
        brn     *               ; 3
        nop                     ; 2
; per bit: 51 + 16N + 27 = 78 + 16N cycles (9600: 94, Pi 93.2; 600: 1470, Pi 1491.5)
bit     lda     >PIA1B          ; 5  sample
        lsra                    ; 2
        rorb                    ; 2
        bcs     got             ; 3
        bsr     hdly            ; 18+8N
        bsr     hdly            ; 18+8N
        pshs    x               ; 7  pad 27
        puls    x               ; 7
        exg     x,x             ; 8
        brn     *               ; 3
        nop                     ; 2
        bra     bit             ; 3
got     tst     cnt,pcr
        bne     keep
        cmpb    #$7E            ; skip FF (and noise) until the frame start
        bne     next
keep    stb     ,u+
        inc     cnt,pcr
        lda     cnt,pcr
        cmpa    #2
        bne     check
        cmpb    #BUFMAX         ; B = len
        lbhi    fail
        addb    #4
        stb     want,pcr
check   cmpa    want,pcr
        beq     done
next    ldy     #SHORTTO
        lbra    rxbyte

hdly    ldx     >BAUD           ; 6   half a bit, like BASIC's own delay (two per bit)
hd1     leax    -1,x            ; 5
        bne     hd1             ; 3
        rts                     ; 5

done    leax    buf+1,pcr       ; len cmd data chk add up to 0
        clra
        ldb     want,pcr
        decb
sum     adda    ,x+
        decb
        bne     sum
        tsta
        lbne    fail
        lda     buf+1,pcr
        cmpa    #2              ; at least one word
        lblo    fail
        leax    buf+3,pcr
        clr     a,x             ; the checksum byte is not part of a word
        puls    cc
        ldd     buf+3,pcr
        jmp     GIVABF
fail    bsr     clrbuf
        ldd     #$8000
        std     buf+3,pcr
        puls    cc
        jmp     GIVABF
clrbuf  leax    buf,pcr         ; zero the whole buffer
        ldb     #BUFMAX+4
cb1     clr     ,x+
        decb
        bne     cb1
        rts

cnt     fcb     0
want    fcb     0
buf     zmb     BUFMAX+4        ; 7E len cmd data[BUFMAX] chk
        end     start

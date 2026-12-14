
        org    $3000
        jmp    DEMO          ; EXEC &H3000      : demo, plays a few sfx
        jmp    BASSFX        ; EXEC &H3003      : play sfx PEEK(&H3010)
        jmp    BASCMD        ; EXEC &H3006      : send short cmd bytes at &H3011.. (count in &H3010)
        jmp    BASSTAT       ; EXEC &H3009      : status query -> &H3020.. (11 bytes, &H301F=0 ok)
        org    $3010
PARAM   rmb    16            ; $3010-$301F  parameters / result flag ($301F)
RXBUF   rmb    16            ; $3020-$302F  receive buffer
TMO     rmb    1             ; receive timeout high counter

;------------------------------------------------------------------
; TXBYTE: send A at 38400 8N1. Preserves all registers.
;------------------------------------------------------------------
TXBYTE  pshs   cc,a,b
        orcc   #$50          ; mask IRQ and FIRQ
        clrb                 ; 2
        stb    >$FF20        ; 5  start bit (space)  = edge 0
        TXBITS
        puls   cc,a,b,pc     ; stop bit lasts >= 23 cyc before any next start

;------------------------------------------------------------------
; MXSFX: play sfx A (0-255) on auto voice at the default short volume.
;   1 byte ($80|n) when n<$80 and n<>$2A, else 2 bytes ($40,n).
;------------------------------------------------------------------
MXSFX   pshs   a
        cmpa   #$2A
        beq    @esc
        cmpa   #$80
        bhs    @esc
        ora    #$80
        lbsr   TXBYTE
        puls   a,pc
@esc    lda    #$40
        lbsr   TXBYTE
        lda    ,s
        lbsr   TXBYTE
        puls   a,pc

;------------------------------------------------------------------
; MXFRAME: send full frame AA cmd len data.. sum
;   X -> cmd, len, data[len]   (checksum computed here)
;------------------------------------------------------------------
MXFRAME pshs   a,b,x
        lda    #$AA
        lbsr   TXBYTE
        ldb    #$AA          ; running sum
        lda    1,x           ; len
        adda   #2            ; + cmd + len bytes
        sta    ,-s
@lp     lda    ,x+
        lbsr   TXBYTE
        pshs   a
        addb   ,s+
        dec    ,s
        bne    @lp
        leas   1,s
        tfr    b,a
        lbsr   TXBYTE        ; checksum
        puls   a,b,x,pc

;------------------------------------------------------------------
; RXN: receive Y bytes into X. Returns C=0 ok, C=1 timeout.
;   Timeout per byte ~ TMO*256*45 cyc (TMO=40 -> ~0.5 s at 0.89 MHz).
;   Interrupts stay masked for the whole reply. The Pi sends 2 stop bits
;   so this loop has time to store each byte and re-arm.
;------------------------------------------------------------------
RXN     pshs   cc,a,b,x,y
        orcc   #$50
@byte   lda    #40
        sta    TMO
        lda    #1            ; mask for bit0
        clrb                 ; inner counter (256)
@w      bita   >$FF22        ; 5  poll gap 8 cyc ...
        beq    @got          ; 3
        bita   >$FF22
        beq    @got
        bita   >$FF22
        beq    @got
        bita   >$FF22
        beq    @got
        decb                 ; ... and 13 cyc here
        bne    @w
        dec    TMO
        bne    @w
        puls   cc,a,b,x,y
        orcc   #1            ; timeout
        rts
@got
        RXBITS
        stb    ,x+           ; 6
        leay   -1,y          ; 5
        lbne   @byte         ; 6   (~23 cyc to re-arm; next edge >= 58 cyc away)
        puls   cc,a,b,x,y
        andcc  #$FE
        rts

;------------------------------------------------------------------
; MXQUERY: send frame at X, receive Y reply bytes into RXBUF, check sum.
;   Returns C=1 on timeout or bad checksum/sync.
;------------------------------------------------------------------
MXQUERY pshs   a,b,x,y
        lbsr   MXFRAME
        ldx    #RXBUF
        lbsr   RXN
        bcs    @out
        lda    RXBUF
        cmpa   #$AA
        bne    @bad
        clrb
        ldx    #RXBUF
        tfr    y,d           ; count (<256) in B
        decb
        stb    ,-s
        clrb
@sum    addb   ,x+
        dec    ,s
        bne    @sum
        leas   1,s
        cmpb   ,x
        beq    @ok
@bad    orcc   #1
        bra    @out
@ok     andcc  #$FE
@out    puls   a,b,x,y,pc

;------------------------------------------------------------------
; BASIC entry points
;------------------------------------------------------------------
BASSFX  lda    PARAM
        lbra   MXSFX
BASCMD  ldx    #PARAM+1
        ldb    PARAM
        beq    @x
@l      lda    ,x+
        lbsr   TXBYTE
        decb
        bne    @l
@x      rts
BASSTAT ldx    #QSTAT
        ldy    #11
        lbsr   MXQUERY
        lda    #0
        bcc    @s
        deca
@s      sta    PARAM+15
        rts
QSTAT   fcb    $2A,0         ; status query, reply 11 bytes
QVER    fcb    $2B,0         ; version query, reply 6 bytes
SETVOL  fcb    $29,1,200     ; master volume 200 (full frame example)

;------------------------------------------------------------------
; DEMO: master vol frame, three one-byte sfx, an escaped sfx ($2A),
;       then version query printed as "V0.2" (or "NO REPLY").
;------------------------------------------------------------------
DEMO    ldx    #SETVOL
        lbsr   MXFRAME
        lda    #1
        lbsr   MXSFX         ; -> $81
        lbsr   DELAY
        lda    #2
        lbsr   MXSFX         ; -> $82
        lbsr   DELAY
        lda    #3
        lbsr   MXSFX         ; -> $83
        lbsr   DELAY
        lda    #$2A
        lbsr   MXSFX         ; -> $40 $2A (escape form)
        ldx    #QVER
        ldy    #6
        lbsr   MXQUERY
        bcs    @no
        lda    #'V
        jsr    [$A002]
        lda    RXBUF+3
        adda   #'0
        jsr    [$A002]
        lda    #'.
        jsr    [$A002]
        lda    RXBUF+4
        adda   #'0
        jsr    [$A002]
        rts
@no     ldx    #NOMSG
@p      lda    ,x+
        beq    @r
        jsr    [$A002]
        bra    @p
@r      rts
NOMSG   fcc    "NO REPLY"
        fcb    0
DELAY   ldx    #25000*(FAST+1) ; ~0.25 s
@d      leax   -1,x
        bne    @d
        rts
        end    DEMO

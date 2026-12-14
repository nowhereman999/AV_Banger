; avbdemo.asm - AV_Banger driver demo (IRQ-driven)
; Build: lwasm -9 -f decb -o AVBDEMO.BIN avbdemo.asm             (0.89 MHz)
;        lwasm -9 -f decb -D FAST=1 -o AVBDEMOF.BIN avbdemo.asm  (CoCo 3, POKE 65497,0 first)
; Run:   LOADM"AVBDEMO":EXEC   (EXEC &H3000)
; Keys:  1-9 play sfx 1-9, M toggle looped music track 1, S stop all, Q quit.
; AVB_SERVICE runs from the 60 Hz VSYNC IRQ (chained in front of BASIC's handler at $010C).
        org    $3000
        jmp    START

        include avbdrv.asm

SCR     equ    $0400
POLCAT  equ    $A000
OLDIRQ  rmb    3
FRAMES  rmb    2
MUSON   rmb    1
LASTK   rmb    1
FOUND   rmb    1
VMAJ    rmb    1
VMIN    rmb    1

START   lbsr   AVB_INIT
        lbsr   CLS
        ldx    #SCR
        ldu    #T_TITLE
        lbsr   PSTR
        ldx    #SCR+32*2
        ldu    #T_DET
        lbsr   PSTR
        clr    FOUND
        lbsr   AVB_DETECT
        bcs    @nf
        sta    VMAJ
        stb    VMIN
        inc    FOUND
        ldx    #SCR+32*2
        ldu    #T_FOUND
        lbsr   PSTR
        lda    VMAJ
        adda   #'0
        lbsr   PCH
        lda    #'.
        lbsr   PCH
        lda    VMIN
        adda   #'0
        lbsr   PCH
        bra    @cont
@nf     ldx    #SCR+32*2
        ldu    #T_NF
        lbsr   PSTR
@cont   ldx    #SCR+32*4
        ldu    #T_KEYS1
        lbsr   PSTR
        ldx    #SCR+32*5
        ldu    #T_KEYS2
        lbsr   PSTR
        clr    MUSON
        lda    #'-
        sta    LASTK
        clra
        clrb
        std    FRAMES
; hook IRQ: save the 3 bytes at $010C, install JMP MYIRQ
        orcc   #$50
        ldx    #$010C
        ldd    ,x
        std    OLDIRQ
        lda    2,x
        sta    OLDIRQ+2
        lda    #$7E         ; JMP extended
        sta    ,x
        ldd    #MYIRQ
        std    1,x
        andcc  #$AF
; main loop
MAIN    lbsr   STATUS
        jsr    [POLCAT]
        beq    MAIN
        cmpa   #'Q
        beq    QUIT
        cmpa   #'S
        beq    KSTOP
        cmpa   #'M
        beq    KMUS
        cmpa   #'1
        blo    MAIN
        cmpa   #'9
        bhi    MAIN
        sta    LASTK
        suba   #'0
        lbsr   AVB_PLAY
        bra    MAIN
KSTOP   lbsr   AVB_STOPALL
        clr    MUSON
        lda    #'S
        sta    LASTK
        bra    MAIN
KMUS    lda    #'M
        sta    LASTK
        tst    MUSON
        bne    @off
        lda    #1
        lbsr   AVB_MLOOP
        inc    MUSON
        bra    MAIN
@off    lbsr   AVB_MSTOP
        clr    MUSON
        bra    MAIN
QUIT    lbsr   AVB_STOPALL
        orcc   #$50         ; unhook first, then flush from here
        ldx    #$010C
        ldd    OLDIRQ
        std    ,x
        lda    OLDIRQ+2
        sta    2,x
        andcc  #$AF
        lbsr   AVB_FLUSH
        lbsr   STATUS
        ldx    #SCR+32*14
        ldu    #T_BYE
        lbsr   PSTR
        rts

MYIRQ   lda    $FF03        ; VSYNC flag? (bit7)
        bpl    @chain
        lbsr   AVB_SERVICE
        ldd    FRAMES
        addd   #1
        std    FRAMES
@chain  jmp    OLDIRQ       ; BASIC's handler acks $FF02 and RTIs

; ---- status lines ----
STATUS  ldx    #SCR+32*7
        ldu    #T_LAST
        lbsr   PSTR
        lda    LASTK
        lbsr   PCH
        ldx    #SCR+32*8
        ldu    #T_MUS
        lbsr   PSTR
        ldu    #T_OFF
        tst    MUSON
        beq    @m
        ldu    #T_ON
@m      lbsr   PSTR
        ldx    #SCR+32*9
        ldu    #T_Q
        lbsr   PSTR
        lbsr   AVB_PENDING
        lbsr   PHEX
        ldu    #T_DROP
        lbsr   PSTR
        lda    AVB_DROPS
        lbsr   PHEX
        ldx    #SCR+32*10
        ldu    #T_FR
        lbsr   PSTR
        ldd    FRAMES
        lbsr   PHEX
        tfr    b,a
        lbsr   PHEX
        rts

; ---- text helpers (X = screen ptr, advanced) ----
CLS     ldx    #SCR
        ldd    #$6060
@c      std    ,x++
        cmpx   #SCR+512
        blo    @c
        rts
PSTR    lda    ,u+
        beq    @x
        bsr    PCH
        bra    PSTR
@x      rts
PCH     cmpa   #$40
        bhs    @s
        adda   #$40         ; ' '..'?' -> normal video
        bra    @t
@s      cmpa   #$60
        blo    @t
        suba   #$20         ; lower case -> upper
@t      sta    ,x+
        rts
PHEX    pshs   a
        lsra
        lsra
        lsra
        lsra
        bsr    @n
        puls   a
@n      anda   #$0F
        adda   #'0
        cmpa   #'9
        bls    @p
        adda   #7
@p      bra    PCH

T_TITLE fcc    "AV-BANGER DRIVER DEMO"
        ifne   FAST
        fcc    " FAST"
        endc
        fcb    0
T_DET   fcn    "DETECTING...              "
T_FOUND fcn    "AV-BANGER FOUND V"
T_NF    fcn    "NO REPLY - SENDING ANYWAY"
T_KEYS1 fcn    "1-9 SFX  M MUSIC LOOP"
T_KEYS2 fcn    "S STOP ALL  Q QUIT"
T_LAST  fcn    "LAST KEY: "
T_MUS   fcn    "MUSIC:    "
T_ON    fcn    "ON "
T_OFF   fcn    "OFF"
T_Q     fcn    "QUEUED: "
T_DROP  fcn    "  DROPS: "
T_FR    fcn    "FRAMES: "
T_BYE   fcn    "BYE"
        end    START

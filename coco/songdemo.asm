; songdemo.asm - AV_Banger v0.4 song demo: MIDI songs stored on the Pi as background
; music, with one-shot and looping samples mixed on top.
; Build: lwasm -9 -f decb -o SONGDEMO.BIN songdemo.asm            (0.89 MHz)
;        lwasm -9 -f decb -D FAST=1 -o SONGDEMF.BIN songdemo.asm (CoCo 3, POKE 65497,0 first)
; Run:   LOADM"SONGDEMO":EXEC
; Keys:  1-3 start song 1-3 (looped)   0 stop with 2 s fade   X stop now
;        P pause/resume   UP/DOWN song volume   T tempo 100/125/80 %
;        A-H one-shot sfx 1-8   L start looping sfx 9   K stop all sfx
;        I ask the Pi for song status   Q quit
; AVB_SERVICE runs from the 60 Hz VSYNC IRQ (chained in front of BASIC's handler at $010C).
        org    $3000
        jmp    START

        include avbdrv.asm

SCR     equ    $0400
POLCAT  equ    $A000
OLDIRQ  rmb    3
SONGBASE equ   200          ; keys 1-3 play songs 201-203 (the repo's original CC0 tunes)
SONG    rmb    1            ; song we asked for (0 = none)
PAUSED  rmb    1
SVOL    rmb    1
TEMPO   rmb    1
LOOPS   rmb    1            ; looping sfx started
LASTK   rmb    1
VMAJ    rmb    1
VMIN    rmb    1
STST    rmb    1            ; last AVB_SONGSTAT reply
STSN    rmb    1
STOK    rmb    1

START   lbsr   AVB_INIT
        lbsr   CLS
        ldx    #SCR
        ldu    #T_TITLE
        lbsr   PSTR
        ldx    #SCR+32*1
        ldu    #T_DET
        lbsr   PSTR
        lbsr   AVB_DETECT
        bcs    @nf
        sta    VMAJ
        stb    VMIN
        ldx    #SCR+32*1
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
@nf     ldx    #SCR+32*1
        ldu    #T_NF
        lbsr   PSTR
@cont   ldu    #T_MENU      ; menu lines, 0-terminated, ends with an extra 0
        ldx    #SCR+32*3
@ml     tst    ,u
        beq    @md
        pshs   x
        lbsr   PSTR
        puls   x
        leax   32,x
        bra    @ml
@md     clr    SONG
        clr    PAUSED
        clr    LOOPS
        clr    STOK
        lda    #255
        sta    SVOL
        lda    #100
        sta    TEMPO
        lda    #'-
        sta    LASTK
; hook IRQ: save the 3 bytes at $010C, install JMP MYIRQ
        orcc   #$50
        ldx    #$010C
        ldd    ,x
        std    OLDIRQ
        lda    2,x
        sta    OLDIRQ+2
        lda    #$7E
        sta    ,x
        ldd    #MYIRQ
        std    1,x
        andcc  #$AF
        lda    #255
        lbsr   AVB_SONGVOL
        lda    #100
        lbsr   AVB_SONGTEMPO

MAIN    lbsr   STATUS
        jsr    [POLCAT]
        beq    MAIN
        sta    LASTK
        cmpa   #'Q
        lbeq   QUIT
        cmpa   #'0
        beq    KFADE
        cmpa   #'1
        blo    @n1
        cmpa   #'3
        bls    KSONG
@n1     cmpa   #'X
        beq    KSTOP
        cmpa   #'P
        beq    KPAUSE
        cmpa   #$5E         ; UP arrow
        beq    KVUP
        cmpa   #$0A         ; DOWN arrow
        lbeq   KVDN
        cmpa   #'T
        lbeq   KTEMPO
        cmpa   #'L
        lbeq   KLOOP
        cmpa   #'K
        lbeq   KSFXOFF
        cmpa   #'I
        lbeq   KINFO
        cmpa   #'A
        blo    MAIN
        cmpa   #'H
        bhi    MAIN
        suba   #'A-1        ; A-H -> sfx 1-8, one-shot on an auto voice
        lbsr   AVB_PLAY
        bra    MAIN
KSONG   suba   #'0
        sta    SONG
        adda   #SONGBASE
        clr    PAUSED
        ldb    #1           ; flags: loop
        lbsr   AVB_SONG
        bra    MAIN
KFADE   lda    #20          ; 2.0 s fade
        lbsr   AVB_SONGSTOP
        clr    SONG
        clr    PAUSED
        bra    MAIN
KSTOP   clra
        lbsr   AVB_SONGSTOP
        clr    SONG
        clr    PAUSED
        lbra    MAIN
KPAUSE  tst    SONG
        lbeq   MAIN
        tst    PAUSED
        bne    @r
        lbsr   AVB_SONGPAUSE
        inc    PAUSED
        lbra   MAIN
@r      lbsr   AVB_SONGRESUME
        clr    PAUSED
        lbra   MAIN
KVUP    lda    SVOL
        adda   #32
        bcc    @vu
        lda    #255
@vu     sta    SVOL
        lbsr   AVB_SONGVOL
        lbra   MAIN
KVDN    lda    SVOL
        cmpa   #255
        bne    @d
        lda    #224         ; 255 -> 224
        bra    @vd
@d      suba   #32
        bcc    @vd
        clra
@vd     sta    SVOL
        lbsr   AVB_SONGVOL
        lbra   MAIN
KTEMPO  lda    TEMPO
        cmpa   #100
        bne    @a
        lda    #125
        bra    @s
@a      cmpa   #125
        bne    @b
        lda    #80
        bra    @s
@b      lda    #100
@s      sta    TEMPO
        lbsr   AVB_SONGTEMPO
        lbra   MAIN
KLOOP   lda    #9
        lbsr   AVB_LOOP
        inc    LOOPS
        lbra   MAIN
KSFXOFF lbsr   AVB_STOPSFX
        clr    LOOPS
        lbra   MAIN
KINFO   lbsr   AVB_SONGSTAT
        sta    STST
        stb    STSN
        lda    #1
        bcc    @k
        lda    #2
@k      sta    STOK
        lbra   MAIN

QUIT    clra
        lbsr   AVB_SONGSTOP
        lbsr   AVB_STOPALL
        orcc   #$50         ; unhook first, then flush from here
        ldx    #$010C
        ldd    OLDIRQ
        std    ,x
        lda    OLDIRQ+2
        sta    2,x
        andcc  #$AF
        lbsr   AVB_FLUSH
        clr    SONG
        lbsr   STATUS
        ldx    #SCR+32*15
        ldu    #T_BYE
        lbsr   PSTR
        rts

MYIRQ   lda    $FF03        ; VSYNC flag? (bit7)
        bpl    @chain
        lbsr   AVB_SERVICE
@chain  jmp    OLDIRQ       ; BASIC's handler acks $FF02 and RTIs

; ---- status lines 11-14 ----
STATUS  ldx    #SCR+32*11
        ldu    #T_SONG
        lbsr   PSTR
        lda    SONG
        bne    @num
        ldu    #T_NONE
        lbsr   PSTR
        bra    @v
@num    adda   #'0
        lbsr   PCH
        ldu    #T_PLAY
        tst    PAUSED
        beq    @p
        ldu    #T_PAUS
@p      lbsr   PSTR
@v      ldx    #SCR+32*12
        ldu    #T_VOL
        lbsr   PSTR
        lda    SVOL
        lbsr   PHEX
        ldu    #T_TEMPO
        lbsr   PSTR
        lda    TEMPO
        lbsr   PDEC3
        ldu    #T_LOOP
        lbsr   PSTR
        lda    LOOPS
        lbsr   PHEX
        ldx    #SCR+32*13
        ldu    #T_KEY
        lbsr   PSTR
        lda    LASTK
        cmpa   #$5E
        bne    @k1
        lda    #'^
@k1     cmpa   #$0A
        bne    @k2
        lda    #'V
@k2     lbsr   PCH
        ldu    #T_Q
        lbsr   PSTR
        lbsr   AVB_PENDING
        lbsr   PHEX
        ldu    #T_DROP
        lbsr   PSTR
        lda    AVB_DROPS
        lbsr   PHEX
        ldx    #SCR+32*14
        ldu    #T_PI
        lbsr   PSTR
        lda    STOK
        bne    @i1
        ldu    #T_PRESSI
        lbra   PSTR
@i1     cmpa   #2
        bne    @i2
        ldu    #T_NOREP
        lbra   PSTR
@i2     ldu    #T_ST0
        lda    STST
        anda   #$7F
        cmpa   #3
        bls    @i3
        clra
@i3     ldb    #8           ; state names are 8 bytes each (7 chars + 0)
        mul
        leau   d,u
        lbsr   PSTR
        lda    #'#
        lbsr   PCH
        lda    STSN
        lbsr   PDEC3
        ldu    #T_LP
        tst    STST
        bmi    @i4
        ldu    #T_NLP
@i4     lbra   PSTR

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
PDEC3   pshs   b            ; A = 0-255 as 3 digits
        ldb    #'0-1
@h      incb
        suba   #100
        bcc    @h
        adda   #100
        pshs   a
        tfr    b,a
        bsr    PCH
        puls   a
        ldb    #'0-1
@tn     incb
        suba   #10
        bcc    @tn
        adda   #10
        pshs   a
        tfr    b,a
        bsr    PCH
        puls   a
        adda   #'0
        bsr    PCH
        puls   b,pc

T_TITLE fcc    "AV-BANGER SONG DEMO"
        ifne   FAST
        fcc    " FAST"
        endc
        fcb    0
T_DET   fcn    "DETECTING...              "
T_FOUND fcn    "AV-BANGER FOUND V"
T_NF    fcn    "NO REPLY - SENDING ANYWAY"
T_MENU  fcn    "1-3 PLAY SONG (LOOP)  P PAUSE"
        fcn    "0 FADE OUT  X STOP NOW"
        fcn    "UP/DOWN SONG VOL  T TEMPO"
        fcn    "A-H SOUND FX 1-8 (ONE SHOT)"
        fcn    "L LOOP SFX 9  K STOP ALL SFX"
        fcn    "I PI SONG STATUS  Q QUIT"
        fcb    0
T_SONG  fcn    "SONG: "
T_NONE  fcn    "NONE        "
T_PLAY  fcn    " PLAYING    "
T_PAUS  fcn    " PAUSED     "
T_VOL   fcn    "VOL $"
T_TEMPO fcn    " TEMPO "
T_LOOP  fcn    "% LOOPS "
T_KEY   fcn    "KEY: "
T_Q     fcn    "  QUEUED: "
T_DROP  fcn    " DROPS: "
T_PI    fcn    "PI: "
T_PRESSI fcn   "PRESS I FOR STATUS     "
T_NOREP fcn    "NO REPLY               "
T_ST0   fcn    "STOPPED"
        fcn    "PLAYING"
        fcn    "PAUSED "
        fcn    "LOADING"
T_LP    fcn    " LOOP  "
T_NLP   fcn    " ONCE  "
T_BYE   fcn    "BYE"
        end    START

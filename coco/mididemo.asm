; mididemo.asm - AV_Banger General MIDI demo (avbangerd v0.3 + FluidSynth)
; Build: lwasm -9 -f decb -o MIDIDEMO.BIN mididemo.asm              (0.89 MHz)
;        lwasm -9 -f decb -D FAST=1 -o MIDIDEMF.BIN mididemo.asm    (CoCo 3, POKE 65497,0 first)
; Run:   LOADM"MIDIDEMO":EXEC   (EXEC &H3000)
; Plays a 4-bar loop: piano (ch 1), strings (ch 2), bass (ch 3), drums (ch 10).
; Keys:  N/P or RIGHT/LEFT  piano program +1/-1     UP/DOWN  program +8/-8
;        V vibrato (mod wheel) on/off   1-9 channel volume (CC7)   F fade demo (CC11)
;        B pitch-bend dip   S song stop/start   Q quit
; The song sequencer runs in the main loop, timed by the 60 Hz IRQ frame counter;
; AVB_SERVICE runs from the IRQ (chained in front of BASIC's handler at $010C).
        org    $3000
        jmp    START

AVB_QSIZE equ   128          ; bar starts burst ~60 bytes
        include avbdrv.asm

SCR     equ    $0400
POLCAT  equ    $A000
STEPFR  equ    15           ; frames per 8th note = 120 bpm
OLDIRQ  rmb    3
FRAMES  rmb    2
NEXTF   rmb    2
STEPN   rmb    1            ; 0..31
PLAYING rmb    1
PROG    rmb    1
VIB     rmb    1
VOL     rmb    1
EXPR    rmb    1
FADE    rmb    1            ; 0 off, 1 down, 2 up
FADEF   rmb    2
PNOTE   rmb    1
BNOTE   rmb    1
CHORD   rmb    3
TMP     rmb    1
PKT     rmb    12

START   lbsr   AVB_INIT
        lda    #10
        sta    AVB_BUDGET    ; 600 bytes/s
        lbsr   CLS
        ldx    #SCR
        ldu    #T_TITLE
        lbsr   PSTR
        ldx    #SCR+32*1
        ldu    #T_DET
        lbsr   PSTR
        lbsr   AVB_DETECT
        bcs    @nf
        pshs   a,b
        ldx    #SCR+32*1
        ldu    #T_FOUND
        lbsr   PSTR
        lda    ,s
        adda   #'0
        lbsr   PCH
        lda    #'.
        lbsr   PCH
        lda    1,s
        adda   #'0
        lbsr   PCH
        leas   2,s
        lbsr   PCLR
        bra    @cont
@nf     ldx    #SCR+32*1
        ldu    #T_NF
        lbsr   PSTR
@cont   ldx    #SCR+32*9
        ldu    #T_K1
        lbsr   PSTR
        ldx    #SCR+32*10
        ldu    #T_K2
        lbsr   PSTR
        ldx    #SCR+32*11
        ldu    #T_K3
        lbsr   PSTR
        ldx    #SCR+32*12
        ldu    #T_K4
        lbsr   PSTR
; GM setup: reset, programs, volumes, reverb
        ldx    #GMSETUP
        ldb    #GMSETUPN
        lbsr   AVB_MIDI
        clr    PROG
        clr    VIB
        clr    FADE
        clr    PNOTE
        clr    BNOTE
        clr    CHORD
        clr    CHORD+1
        clr    CHORD+2
        clr    STEPN
        lda    #100
        sta    VOL
        lda    #127
        sta    EXPR
        lda    #1
        sta    PLAYING
        clra
        clrb
        std    FRAMES
        ldd    #30          ; start after 0.5 s (lets the setup go out)
        std    NEXTF
        lbsr   SHOWPROG
; hook IRQ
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

MAIN    tst    PLAYING
        beq    @fade
        ldd    FRAMES
        subd   NEXTF
        bmi    @fade
        ldd    NEXTF
        addd   #STEPFR
        std    NEXTF
        lbsr   STEP
@fade   tst    FADE
        beq    @keys
        ldd    FRAMES
        subd   FADEF
        bmi    @keys
        ldd    FADEF
        addd   #3
        std    FADEF
        lbsr   FADESTEP
@keys   lbsr   STATUS
        jsr    [POLCAT]
        beq    MAIN
        cmpa   #'Q
        lbeq   QUIT
        cmpa   #'N
        beq    @nx
        cmpa   #9           ; right arrow
        beq    @nx
        cmpa   #'P
        beq    @pv
        cmpa   #8           ; left arrow
        beq    @pv
        cmpa   #$5E         ; up arrow
        beq    @up
        cmpa   #10          ; down arrow
        beq    @dn
        cmpa   #'V
        beq    @vib
        cmpa   #'F
        beq    @fd
        cmpa   #'B
        beq    @bend
        cmpa   #'S
        lbeq   KSONG
        cmpa   #'1
        lblo   MAIN
        cmpa   #'9
        lbhi   MAIN
        suba   #'0          ; 1..9 -> CC7 = n*14+1 (15..127)
        ldb    #14
        mul
        incb
        stb    VOL
        lbsr   SETVOL
        lbra   MAIN
@nx     lda    #1
        bra    @chg
@pv     lda    #-1
        bra    @chg
@up     lda    #8
        bra    @chg
@dn     lda    #-8
@chg    adda   PROG
        anda   #$7F         ; wraps 0..127
        sta    PROG
        tfr    a,b
        clra                ; channel 0
        lbsr   AVB_PROG
        lbsr   SHOWPROG
        lbra   MAIN
@vib    com    VIB
        ldx    #0
        tst    VIB
        beq    @v0
        ldx    #127
@v0     clra
        ldb    #1           ; CC1 mod wheel on piano + strings
        lbsr   AVB_CC
        inca
        lbsr   AVB_CC
        lbra   MAIN
@fd     lda    #1
        sta    FADE
        ldd    FRAMES
        std    FADEF
        lbra   MAIN
@bend   clra                ; piano: bend down a whole tone, back after 1/4 s via STEP
        ldx    #0
        lbsr   AVB_BEND
        lda    #1
        sta    TMP          ; STEP re-centres
        lbra   MAIN

KSONG   tst    PLAYING
        beq    @on
        clr    PLAYING
        lbsr   AVB_MPANIC
        clr    PNOTE
        clr    BNOTE
        clr    CHORD
        clr    CHORD+1
        clr    CHORD+2
        lbra   MAIN
@on     clr    STEPN
        ldd    FRAMES
        addd   #2
        std    NEXTF
        inc    PLAYING
        lbra   MAIN

QUIT    lbsr   AVB_MPANIC
        orcc   #$50
        ldx    #$010C
        ldd    OLDIRQ
        std    ,x
        lda    OLDIRQ+2
        sta    2,x
        andcc  #$AF
        lbsr   AVB_FLUSH
        ldx    #SCR+32*15
        ldu    #T_BYE
        lbsr   PSTR
        rts

MYIRQ   lda    $FF03        ; VSYNC?
        bpl    @chain
        lbsr   AVB_SERVICE
        ldd    FRAMES
        addd   #1
        std    FRAMES
@chain  jmp    OLDIRQ

; ---- one 8th-note step of the song ----
STEP    tst    TMP          ; pending bend re-centre
        beq    @nb
        clr    TMP
        clra
        ldx    #8192
        lbsr   AVB_BEND
@nb     clra                ; piano: release previous, play melody note
        ldb    PNOTE
        beq    @p1
        lbsr   AVB_NOTEOFF
@p1     ldx    #MELODY
        ldb    STEPN
        ldb    b,x
        stb    PNOTE
        ldx    #96
        clra
        lbsr   AVB_NOTEON
        lda    STEPN
        anda   #7
        lbne   @not0
; bar start: strings chord + bass root
        ldu    #CHORD
        lda    #1
@so     ldb    ,u+
        beq    @so1
        lbsr   AVB_NOTEOFF
@so1    cmpu   #CHORD+3
        blo    @so
        ldb    STEPN        ; bar*3
        lsrb
        lsrb
        lsrb
        pshs   b
        lslb
        addb   ,s
        ldx    #CHORDS
        abx
        ldu    #CHORD
        lda    #3
        sta    TMP+0        ; (TMP is 0 here; reused as loop count, cleared below)
@sn     ldb    ,x+
        stb    ,u+
        pshs   x
        ldx    #64
        lda    #1
        lbsr   AVB_NOTEON
        puls   x
        dec    TMP
        bne    @sn
        puls   b            ; bar
        ldx    #BASS
        ldb    b,x
        bsr    BASSNOTE
        bra    @drum
@not0   cmpa   #4
        bne    @drum
        ldb    STEPN
        lsrb
        lsrb
        lsrb
        ldx    #BASS
        ldb    b,x
        addb   #12
        bsr    BASSNOTE
@drum   lda    STEPN
        anda   #7
        ldx    #110
        sta    TMP
        lda    #9
        ldb    TMP
        andb   #3
        bne    @dk
        ldb    #36          ; kick on 1 and 3
        lbsr   AVB_NOTEON
@dk     ldb    TMP
        andb   #3
        cmpb   #2
        bne    @dh
        ldb    #38          ; snare on 2 and 4
        lbsr   AVB_NOTEON
@dh     ldx    #70
        ldb    #42          ; closed hi-hat every 8th
        lbsr   AVB_NOTEON
        clr    TMP
        lda    STEPN
        inca
        anda   #31
        sta    STEPN
        rts

BASSNOTE pshs  b            ; B = new bass note
        lda    #2
        ldb    BNOTE
        beq    @b1
        lbsr   AVB_NOTEOFF
@b1     puls   b
        stb    BNOTE
        ldx    #110
        lbsr   AVB_NOTEON
        rts

; ---- CC7 volume on all four parts ----
SETVOL  ldb    VOL
        lda    #7
        bra    ALLCC
; ---- CC11 expression fade (volume demo) ----
FADESTEP lda   EXPR
        ldb    FADE
        cmpb   #1
        bne    @up
        suba   #6
        cmpa   #20
        bgt    @set
        lda    #20
        ldb    #2
        stb    FADE
        bra    @set
@up     adda   #6
        cmpa   #127
        blo    @set
        lda    #127
        clr    FADE
@set    sta    EXPR
        tfr    a,b
        lda    #11
; A = controller, B = value -> one 5C packet with B0/B1/B2/B9 ctl val
ALLCC   ldx    #PKT
        pshs   a,b
        ldu    #ALLCH
@lp     lda    ,u+
        sta    ,x+
        ldd    ,s
        std    ,x++
        cmpu   #ALLCH+4
        blo    @lp
        leas   2,s
        ldx    #PKT
        ldb    #12
        lbra   AVB_MIDI
ALLCH   fcb    $B0,$B1,$B2,$B9

; ---- display ----
SHOWPROG ldx   #SCR+32*3
        ldu    #T_PROG
        lbsr   PSTR
        lda    PROG
        inca                ; GM numbers are 1-128
        lbsr   PDEC
        ldx    #SCR+32*4
        ldb    PROG
        lslb
        lda    #0
        rola
        ldu    #GM_NAMES
        leau   d,u
        ldu    ,u
        lbsr   PSTR
        lbra   PCLR

STATUS  ldx    #SCR+32*6
        ldu    #T_VIB
        lbsr   PSTR
        ldu    #T_OFF
        tst    VIB
        beq    @v
        ldu    #T_ON
@v      lbsr   PSTR
        ldu    #T_VOL
        lbsr   PSTR
        lda    VOL
        lbsr   PDEC
        ldx    #SCR+32*7
        ldu    #T_EXP
        lbsr   PSTR
        lda    EXPR
        lbsr   PDEC
        ldu    #T_SONG
        lbsr   PSTR
        ldu    #T_OFF
        tst    PLAYING
        beq    @s
        ldu    #T_ON
@s      lbsr   PSTR
        ldx    #SCR+32*14
        ldu    #T_BAR
        lbsr   PSTR
        lda    STEPN
        lsra
        lsra
        lsra
        adda   #'1
        lbsr   PCH
        ldu    #T_Q
        lbsr   PSTR
        lbsr   AVB_PENDING
        lbsr   PHEX
        ldu    #T_DROP
        lbsr   PSTR
        lda    AVB_DROPS
        lbra   PHEX

; ---- text helpers (X = screen ptr, advanced). VDG: $20-$3F +$40, $40-$5F as is ----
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
PCLR    pshs   d            ; blank to end of the current row
        tfr    x,d
        andb   #31
        beq    @cx
        lda    #$60
@l      sta    ,x+
        tfr    x,d
        andb   #31
        lda    #$60
        tstb
        bne    @l
@cx     puls   d,pc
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
PDEC    ldb    #'0-1        ; A = 0..255 -> 3 digits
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
        bra    PCH

; ---- song data (C - Am - F - G) ----
MELODY  fcb    64,67,72,67,76,74,72,67
        fcb    69,72,76,72,81,79,76,72
        fcb    65,69,72,69,77,76,72,69
        fcb    67,71,74,71,79,77,74,71
CHORDS  fcb    55,60,64,57,60,64,53,57,60,55,59,62
BASS    fcb    36,33,29,31
GMSETUP fcb    $F0,$7E,$7F,$09,$01,$F7      ; GM System On
        fcb    $C0,0,$C1,48,$C2,33          ; piano, strings, fingered bass
        fcb    $B0,7,100,91,40              ; volume, reverb (running status)
        fcb    $B1,7,90,91,70,10,40         ; strings a bit left, wetter
        fcb    $B2,7,110,10,80
        fcb    $B9,7,100,91,30
GMSETUPN equ   *-GMSETUP

T_TITLE fcc    "AV-BANGER GENERAL MIDI DEMO"
        ifne   FAST
        fcc    " F"
        endc
        fcb    0
T_DET   fcn    "DETECTING..."
T_FOUND fcn    "AV-BANGER FOUND V"
T_NF    fcn    "NO REPLY - SENDING ANYWAY"
T_K1    fcn    "N/P OR ARROWS: PIANO PROGRAM"
T_K2    fcn    "V VIBRATO  1-9 VOLUME  F FADE"
T_K3    fcn    "B PITCH BEND  S SONG ON/OFF"
T_K4    fcn    "Q QUIT"
T_PROG  fcn    "PIANO CH1 PROGRAM "
T_VIB   fcn    "VIBRATO "
T_ON    fcn    "ON "
T_OFF   fcn    "OFF"
T_VOL   fcn    "  VOLUME "
T_EXP   fcn    "EXPRESSION "
T_SONG  fcn    " SONG "
T_BAR   fcn    "BAR "
T_Q     fcn    "  QUEUED "
T_DROP  fcn    " DROPS "
T_BYE   fcn    "BYE"
        include gmnames.inc
        end    START

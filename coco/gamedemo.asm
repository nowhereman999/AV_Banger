; gamedemo.asm - AV_Banger v0.5 game-driver demo (avbgame.inc on top of avbdrv.asm)
; Build: lwasm -9 -f decb -o GAMEDEMO.BIN gamedemo.asm            (0.89 MHz)
;        lwasm -9 -f decb -D FAST=1 -o GAMEDEMF.BIN gamedemo.asm (CoCo 3, POKE 65497,0 first)
; Run:   LOADM"GAMEDEMO":EXEC
; Background song 201 (original CC0 tune; entries 1-3 = songs 201-203, SONGBASE) loops from the start. The main loop never waits for the Pi:
; the spinner and frame counter keep moving while sounds are queued.
; Keys:  1-8 one-shot sfx 1-8 (auto voices 0-13)   V sfx 10 on voice 14, vol $A0
;        L loop sfx 9 on reserved voice 15 on/off (protected)
;        M next song with a 2 s fade (1>2>3>1)   B restart music after S
;        D duck music to 25% / unduck   P pause/resume music
;        S stop all   Q quit
        org    $3000
        jmp    START

        include avbdrv.asm
        include avbgame.inc

SCR     equ    $0400
POLCAT  equ    $A000
LOOPV   equ    15           ; reserved voice for the loop
JINGV   equ    14           ; reserved voice for V
OLDIRQ  rmb    3
FRAMES  rmb    2            ; VSYNC IRQs seen
SPIN    rmb    1
SONGBASE equ   200          ; list entry N = song 200+N (songs/201-203, the original CC0 tunes)
SONG    rmb    1            ; current entry (0 = stopped)
NEXTS   rmb    1            ; song M switches to
LOOPON  rmb    1
DUCKED  rmb    1
PAUSED  rmb    1
LASTK   rmb    1
VMAJ    rmb    1
VMIN    rmb    1

START   lbsr   CLS
        ldx    #SCR
        ldu    #T_TITLE
        lbsr   PSTR
        ldx    #SCR+32*1
        ldu    #T_DET
        lbsr   PSTR
        lbsr   AVB_GAMEINIT
        sta    VMAJ
        stb    VMIN
        bcc    @found
        tsta
        bne    @old
        tstb
        bne    @old
        ldx    #SCR+32*1
        ldu    #T_NF
        lbsr   PSTR
        bra    @cont
@old    ldx    #SCR+32*1
        ldu    #T_OLD
        lbsr   PSTR
        lbsr   PVER
        ldx    #SCR+32*2
        ldu    #T_UPD
        lbsr   PSTR
        rts                 ; old daemon: do not send 0.5 opcodes
@found  ldx    #SCR+32*1
        ldu    #T_FOUND
        lbsr   PSTR
        lbsr   PVER
@cont   ldu    #T_MENU
        ldx    #SCR+32*3
@ml     tst    ,u
        beq    @md
        pshs   x
        lbsr   PSTR
        puls   x
        leax   32,x
        bra    @ml
@md     clr    LOOPON
        clr    DUCKED
        clr    PAUSED
        clr    FRAMES
        clr    FRAMES+1
        clr    SPIN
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
; game sound setup: voices 14-15 reserved, song 201 (list entry 1) loops (no fade: nothing playing)
        lda    #JINGV
        lbsr   AVB_RESERVE
        lda    #255
        lbsr   AVB_SONGVOL
        lda    #1
        sta    SONG
        lda    #2
        sta    NEXTS
        lda    #1+SONGBASE
        clrb
        lbsr   AVB_BGM

MAIN    lbsr   STATUS
        jsr    [POLCAT]
        beq    MAIN
        sta    LASTK
        cmpa   #'Q
        lbeq   QUIT
        cmpa   #'1
        blo    @n1
        cmpa   #'8
        bhi    @n1
        suba   #'0          ; 1-8 -> sfx 1-8 on an auto voice
        lbsr   AVB_SFX
        bra    MAIN
@n1     cmpa   #'V
        beq    KJING
        cmpa   #'L
        beq    KLOOP
        cmpa   #'M
        beq    KMUSIC
        cmpa   #'B
        lbeq   KBGM
        cmpa   #'D
        lbeq   KDUCK
        cmpa   #'P
        lbeq   KPAUSE
        cmpa   #'S
        lbeq   KSTOP
        bra    MAIN
KJING   lda    #JINGV
        ldb    #10
        ldx    #$A0
        lbsr   AVB_SFXV
        bra    MAIN
KLOOP   lda    #LOOPV
        tst    LOOPON
        bne    @off
        ldb    #9
        ldx    #200
        lbsr   AVB_LOOPON
        inc    LOOPON
        bra    MAIN
@off    lbsr   AVB_LOOPSTOP
        clr    LOOPON
        bra    MAIN
KMUSIC  lda    NEXTS        ; switch with a 2.0 s fade of the old song
        sta    SONG
        ldb    #20
        adda   #SONGBASE
        lbsr   AVB_BGM
        suba   #SONGBASE
        clr    PAUSED
        inca
        cmpa   #3
        bls    @s
        lda    #1
@s      sta    NEXTS
        lbra   MAIN
KBGM    lda    SONG
        bne    @p
        lda    #1
        sta    SONG
        lda    #2
        sta    NEXTS
        lda    #1
@p      ldb    #10
        adda   #SONGBASE
        lbsr   AVB_BGM
        clr    PAUSED
        lbra   MAIN
KDUCK   tst    DUCKED
        bne    @u
        lda    #64          ; 25 % over 0.3 s
        ldb    #3
        lbsr   AVB_DUCK
        inc    DUCKED
        lbra   MAIN
@u      lda    #5           ; back over 0.5 s
        lbsr   AVB_UNDUCK
        clr    DUCKED
        lbra   MAIN
KPAUSE  tst    PAUSED
        bne    @r
        lbsr   AVB_PAUSEALL
        inc    PAUSED
        lbra   MAIN
@r      lbsr   AVB_RESUMEALL
        clr    PAUSED
        lbra   MAIN
KSTOP   lbsr   AVB_ALLSTOP
        clr    SONG
        clr    LOOPON
        clr    DUCKED
        clr    PAUSED
        lbra   MAIN

QUIT    lbsr   AVB_ALLSTOP
        clra
        lbsr   AVB_RESERVE   ; give all 16 voices back to auto
        orcc   #$50         ; unhook first, then flush from here
        ldx    #$010C
        ldd    OLDIRQ
        std    ,x
        lda    OLDIRQ+2
        sta    2,x
        andcc  #$AF
        lbsr   AVB_FLUSH
        clr    SONG
        clr    LOOPON
        clr    DUCKED
        lbsr   STATUS
        ldx    #SCR+32*15
        ldu    #T_BYE
        lbsr   PSTR
        rts

MYIRQ   lda    $FF03        ; VSYNC flag (bit7)
        bpl    @chain
        ldx    FRAMES
        leax   1,x
        stx    FRAMES
        lbsr   AVB_SERVICE
@chain  jmp    OLDIRQ       ; BASIC's handler acks $FF02 and RTIs

PVER    lda    VMAJ
        adda   #'0
        lbsr   PCH
        lda    #'.
        lbsr   PCH
        lda    VMIN
        adda   #'0
        lbra   PCH

; ---- status lines 11-14 ----
STATUS  ldx    #SCR+32*11
        ldu    #T_MUS
        lbsr   PSTR
        lda    SONG
        bne    @num
        ldu    #T_OFF
        lbsr   PSTR
        bra    @l
@num    adda   #'0
        lbsr   PCH
        ldu    #T_SP
        tst    PAUSED
        beq    @p
        ldu    #T_PAUS
@p      lbsr   PSTR
@l      ldu    #T_LOOP
        lbsr   PSTR
        ldu    #T_OFF
        tst    LOOPON
        beq    @l2
        ldu    #T_ON
@l2     lbsr   PSTR
        ldx    #SCR+32*12
        ldu    #T_DUCK
        lbsr   PSTR
        ldu    #T_OFF
        tst    DUCKED
        beq    @d2
        ldu    #T_ON
@d2     lbsr   PSTR
        ldu    #T_NEXT
        lbsr   PSTR
        lda    NEXTS
        adda   #'0
        lbsr   PCH
        ldx    #SCR+32*13
        ldu    #T_KEY
        lbsr   PSTR
        lda    LASTK
        lbsr   PCH
        ldu    #T_Q
        lbsr   PSTR
        lbsr   AVB_PENDING
        lbsr   PHEX
        ldu    #T_DROP
        lbsr   PSTR
        lda    AVB_DROPS
        lbsr   PHEX
        ldx    #SCR+32*14
        ldu    #T_FR
        lbsr   PSTR
        lda    FRAMES
        lbsr   PHEX
        lda    FRAMES+1
        lbsr   PHEX
        lda    #$20
        lbsr   PCH
        inc    SPIN         ; main-loop spinner: proves nothing blocks
        lda    SPIN
        lsra
        lsra
        anda   #3
        ldu    #T_SPIN
        lda    a,u
        lbra   PCH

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

T_TITLE fcc    "AV-BANGER GAME DEMO"
        ifne   FAST
        fcc    " FAST"
        endc
        fcb    0
T_DET   fcn    "DETECTING...              "
T_FOUND fcn    "AV-BANGER FOUND V"
T_NF    fcn    "NO REPLY - SENDING ANYWAY"
T_OLD   fcn    "PI DAEMON TOO OLD: V"
T_UPD   fcn    "NEEDS COCOMIXERD 0.5 - UPDATE PI"
T_MENU  fcn    "1-8 SFX  V SFX ON VOICE 14"
        fcn    "L LOOP SFX ON/OFF (VOICE 15)"
        fcn    "M NEXT SONG (2S FADE) B MUSIC"
        fcn    "D DUCK/UNDUCK  P PAUSE MUSIC"
        fcn    "S STOP ALL  Q QUIT"
        fcb    0
T_MUS   fcn    "MUSIC: "
T_SP    fcn    "       "
T_PAUS  fcn    " PAUSED"
T_OFF   fcn    "OFF    "
T_ON    fcn    "ON     "
T_LOOP  fcn    " LOOP: "
T_DUCK  fcn    "DUCK: "
T_NEXT  fcn    " NEXT SONG: "
T_KEY   fcn    "KEY: "
T_Q     fcn    "  QUEUED: "
T_DROP  fcn    " DROPS: "
T_FR    fcn    "FRAMES: "
T_SPIN  fcc    "-/!"
        fcb    $5C          ; backslash
T_BYE   fcn    "BYE"
        end    START

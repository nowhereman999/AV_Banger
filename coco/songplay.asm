; songplay.asm - AV_Banger song-mode test player: play each song stored on the Pi.
; Build: lwasm -9 -f decb -o SONGPLAY.BIN songplay.asm            (0.89 MHz)
;        lwasm -9 -f decb -D FAST=1 -o SONGPLYF.BIN songplay.asm (CoCo 3, POKE 65497,0 first)
; Run:   LOADM"SONGPLAY":EXEC
; Keys:  1-9 play list entry N = song SONGBASE+N (201-209; the repo ships 201-203), once or looped if L is on   N/SPACE next song
;        L loop on/off (for the next song started)   S stop with 2 s fade   X stop now
;        P pause/resume   UP/DOWN song volume   I ask the Pi for song status
;        A auto: play every song once in turn (polls AVB_SONGSTAT every 2 s)   Q quit
; Song count comes from the Pi (AA 37 song info); names are hard-coded below (NAMES).
; AVB_SERVICE runs from the 60 Hz VSYNC IRQ (chained in front of BASIC's handler at $010C).
        org    $3000
        jmp    START

        include avbdrv.asm

SCR     equ    $0400
SONGBASE equ   200          ; list entry N plays song 200+N (songs/201-203 are the repo's original CC0 tunes)
POLCAT  equ    $A000
OLDIRQ  rmb    3
CUR     rmb    1            ; current song (0 = none)
PLAYING rmb    1            ; 0 stopped, 1 playing, 2 paused (our view)
LOOPF   rmb    1            ; AVB_SONG flags for manual play (bit0 = loop)
SVOL    rmb    1
COUNT   rmb    1            ; songs listed (0-9)
VMAJ    rmb    1
VMIN    rmb    1
AUTO    rmb    1
ANR     rmb    1            ; auto mode: consecutive no-replies
AMSG    rmb    2
TICK    rmb    1            ; frames until the next auto poll
FRM     rmb    1
SEC     rmb    1
MIN     rmb    1
STST    rmb    1            ; last AVB_SONGSTAT reply
STSN    rmb    1
STOK    rmb    1            ; 0 not asked, 1 ok, 2 no reply

START   lbsr   AVB_INIT
        lbsr   CLS
        ldx    #SCR
        ldu    #T_TITLE
        lbsr   PSTR
        ldx    #SCR+32
        ldu    #T_DET
        lbsr   PSTR
        lda    #NNAMES
        sta    COUNT
        lbsr   AVB_DETECT
        bcs    @nf
        sta    VMAJ
        stb    VMIN
        ldx    #SCR+32
        lbsr   CLRLN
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
        lbsr   SONGINFO
        bcs    @ni
        pshs   a
        ldu    #T_SONGS
        lbsr   PSTR
        puls   a
        cmpa   #9
        bls    @c9
        lda    #9
@c9     sta    COUNT
        lbsr   PDEC3
        bra    @hd
@ni     ldu    #T_NOINF
        lbsr   PSTR
        bra    @hd
@nf     ldx    #SCR+32
        lbsr   CLRLN
        ldu    #T_NF
        lbsr   PSTR
@hd     lbsr   DRAWLIST
        ldu    #T_MENU
        ldx    #SCR+32*11
@ml     tst    ,u
        beq    @md
        pshs   x
        lbsr   PSTR
        puls   x
        leax   32,x
        bra    @ml
@md     clr    CUR
        clr    PLAYING
        clr    LOOPF
        clr    AUTO
        clr    STOK
        clr    TICK
        clr    FRM
        clr    SEC
        clr    MIN
        ldx    #T_A0
        stx    AMSG
        lda    #255
        sta    SVOL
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
        tst    AUTO
        beq    @k
        tst    TICK
        bne    @k
        lbsr   AUTOCHK
@k      jsr    [POLCAT]
        beq    MAIN
        cmpa   #'a
        blo    @uc
        cmpa   #'z
        bhi    @uc
        suba   #$20
@uc     cmpa   #'Q
        lbeq   QUIT
        cmpa   #'1
        blo    @n1
        cmpa   #'9
        bhi    @n1
        suba   #'0
        lbsr   AUTOOFF
        lbsr   PLAY
        bra    MAIN
@n1     cmpa   #'N
        lbeq   KNEXT
        cmpa   #$20
        lbeq   KNEXT
        cmpa   #'S
        lbeq   KFADE
        cmpa   #'X
        lbeq   KSTOP
        cmpa   #'P
        lbeq   KPAUSE
        cmpa   #$5E         ; UP arrow
        lbeq   KVUP
        cmpa   #$0A         ; DOWN arrow
        lbeq   KVDN
        cmpa   #'L
        lbeq   KLOOP
        cmpa   #'I
        lbeq   KINFO
        cmpa   #'A
        lbeq   KAUTO
        bra    MAIN

; PLAY: A = song. Once in auto mode, else flags from LOOPF.
PLAY    sta    CUR
        adda   #SONGBASE
        ldb    LOOPF
        tst    AUTO
        beq    @p
        clrb
@p      lbsr   AVB_SONG
        clr    PLAYING
        clr    FRM
        clr    SEC
        clr    MIN
        lda    #180         ; first auto poll after 3 s
        sta    TICK
        lda    #1
        sta    PLAYING
        rts

; NEXTNUM: A = song after CUR, wrapping after COUNT (9 if the count is unknown/0)
NEXTNUM lda    CUR
        inca
        ldb    COUNT
        bne    @c
        ldb    #9
@c      pshs   b
        cmpa   ,s+
        bls    @x
        lda    #1
@x      rts

KNEXT   tst    AUTO
        beq    @m
        lbsr   AUTOADV
        lbra   MAIN
@m      bsr    NEXTNUM
        bsr    PLAY
        lbra   MAIN

AUTOOFF clr    AUTO
        ldx    #T_A0
        stx    AMSG
        rts

KAUTO   tst    AUTO
        beq    @on
        bsr    AUTOOFF      ; A again: leave auto, song keeps playing
        lbra   MAIN
@on     lda    #1
        sta    AUTO
        clr    ANR
        ldx    #T_AUTO
        stx    AMSG
        lda    #1
        bsr    PLAY
        lbra   MAIN

; AUTOADV: play the next song, or finish after the last one
AUTOADV lda    CUR
        inca
        ldb    COUNT
        bne    @c
        ldb    #9
@c      pshs   b
        cmpa   ,s+
        bhi    @done
        lbra   PLAY
@done   clr    AUTO
        ldx    #T_ADONE
        stx    AMSG
        rts

; AUTOCHK: poll the Pi; advance when it reports stopped
AUTOCHK lda    #120
        sta    TICK
        bsr    GETSTAT
        lda    STOK
        cmpa   #2
        bne    @r
        inc    ANR
        lda    ANR
        cmpa   #3
        blo    @x
        clr    AUTO
        ldx    #T_ANR
        stx    AMSG
@x      rts
@r      clr    ANR
        lda    STST
        anda   #$7F
        bne    @x           ; playing, paused or loading
        bra    AUTOADV

; GETSTAT: AVB_SONGSTAT into STST/STSN/STOK; stopped -> PLAYING = 0
GETSTAT lbsr   AVB_SONGSTAT
        sta    STST
        stb    STSN
        lda    #2
        bcs    @x
        lda    STST
        anda   #$7F
        bne    @ok
        clr    PLAYING
@ok     lda    #1
@x      sta    STOK
        rts

KINFO   bsr    GETSTAT
        lbra   MAIN

KFADE   lda    #20          ; 2.0 s fade
        bra    KST
KSTOP   clra
KST     lbsr   AVB_SONGSTOP
        clr    PLAYING
        lbsr   AUTOOFF
        lbra   MAIN

KPAUSE  lda    PLAYING
        lbeq   MAIN
        cmpa   #1
        bne    @r
        lbsr   AVB_SONGPAUSE
        lda    #2
        sta    PLAYING
        lbra   MAIN
@r      lbsr   AVB_SONGRESUME
        lda    #1
        sta    PLAYING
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

KLOOP   lda    LOOPF
        eora   #1
        sta    LOOPF
        lbra   MAIN

QUIT    clra
        lbsr   AVB_SONGSTOP
        orcc   #$50         ; unhook first, then flush from here
        ldx    #$010C
        ldd    OLDIRQ
        std    ,x
        lda    OLDIRQ+2
        sta    2,x
        andcc  #$AF
        lbsr   AVB_FLUSH
        clr    PLAYING
        lbsr   AUTOOFF
        lbsr   STATUS
        ldx    #SCR+32*13
        lbsr   CLRLN
        ldu    #T_BYE
        lbsr   PSTR
        rts

MYIRQ   lda    $FF03        ; VSYNC flag? (bit7)
        bpl    @chain
        lbsr   AVB_SERVICE
        lda    TICK
        beq    @t
        deca
        sta    TICK
@t      lda    PLAYING      ; elapsed time while playing
        cmpa   #1
        bne    @chain
        inc    FRM
        lda    FRM
        cmpa   #60
        blo    @chain
        clr    FRM
        inc    SEC
        lda    SEC
        cmpa   #60
        blo    @chain
        clr    SEC
        lda    MIN
        cmpa   #99
        bhs    @chain
        inc    MIN
@chain  jmp    OLDIRQ       ; BASIC's handler acks $FF02 and RTIs

; SONGINFO: AA 37 00 E1 -> AA 37 04 count type fontready voices sum. C=0, A=count.
SONGINFO pshs  b,x,y
        lbsr   AVB_FLUSH
        ldx    #T_QINFO
        ldb    #4
@tx     lda    ,x+
        lbsr   AVB_TXBYTE
        decb
        bne    @tx
        ldx    #AVB_RX
        ldy    #8
        lbsr   avb_rxn
        bcs    @no
        ldx    #AVB_RX
        ldd    ,x
        cmpd   #$AA37
        bne    @no
        lda    2,x
        cmpa   #4
        bne    @no
        lda    ,x
        adda   1,x
        adda   2,x
        adda   3,x
        adda   4,x
        adda   5,x
        adda   6,x
        cmpa   7,x
        bne    @no
        lda    3,x
        andcc  #$FE
        puls   b,x,y,pc
@no     clra
        orcc   #1
        puls   b,x,y,pc
T_QINFO fcb    $AA,$37,$00,$E1

; ---- song list, lines 2-10 ----
DRAWLIST lda   COUNT
        bne    @go
        ldx    #SCR+32*2
        ldu    #T_NOSNG
        lbra   PSTR
@go     ldb    #1
        ldx    #SCR+32*2+1
@l      pshs   x
        tfr    b,a
        adda   #'0
        lbsr   PCH
        lda    #$20
        lbsr   PCH
        tfr    b,a
        deca
        lsla
        ldy    #NAMES
        ldu    a,y
        lbsr   PSTR
        puls   x
        leax   32,x
        incb
        cmpb   COUNT
        bls    @l
        rts

; ---- status: list marker, lines 14-15 ----
STATUS  ldx    #SCR+32*2
        ldb    #1
@m      cmpb   COUNT
        bhi    @md
        lda    #$20
        cmpb   CUR
        bne    @w
        lda    #'>
@w      lbsr   PCH
        leax   31,x
        incb
        bra    @m
@md     ldx    #SCR+32*14
        lda    #'#
        lbsr   PCH
        lda    CUR
        bne    @c1
        lda    #'-
        bra    @c2
@c1     adda   #'0
@c2     lbsr   PCH
        lda    #$20
        lbsr   PCH
        ldu    #T_PS
        lda    PLAYING
        ldb    #9
        mul
        leau   d,u
        lbsr   PSTR
        lda    MIN
        lbsr   PDEC2
        lda    #':
        lbsr   PCH
        lda    SEC
        lbsr   PDEC2
        ldu    #T_LOFF
        tst    LOOPF
        beq    @lp
        ldu    #T_LON
@lp     lbsr   PSTR
        lda    SVOL
        lbsr   PHEX
        ldx    #SCR+32*15
        ldu    #T_PI
        lbsr   PSTR
        lda    STOK
        bne    @i1
        ldu    #T_PRESSI
        bra    @ps
@i1     cmpa   #2
        bne    @i2
        ldu    #T_NOREP
@ps     lbsr   PSTR
        bra    @am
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
@i4     lbsr   PSTR
@am     ldx    #SCR+32*15+26
        ldu    AMSG
        lbra   PSTR

; ---- text helpers (X = screen ptr, advanced) ----
CLS     ldx    #SCR
        ldd    #$6060
@c      std    ,x++
        cmpx   #SCR+512
        blo    @c
        rts
CLRLN   pshs   d,x,y        ; blank the 32-char line at X (X kept)
        ldy    #16
        ldd    #$6060
@cl     std    ,x++
        leay   -1,y
        bne    @cl
        puls   d,x,y,pc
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
PDEC2   pshs   b            ; A = 0-99 as 2 digits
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
        bsr    PDEC2
        puls   b,pc

; Song names for songs 201-203 (the original tunes in songs/, CC0). Edit when songs change.
NNAMES  equ    3
NAMES   fdb    N1,N2,N3,NX,NX,NX,NX,NX,NX
N1      fcn    "201 AVB SUNRISE"
N2      fcn    "202 AVB MARCH"
N3      fcn    "203 AVB FANFARE"
NX      fcn    "(NO NAME SET)"

T_TITLE fcc    "AV-BANGER SONG PLAYER"
        ifne   FAST
        fcc    " FAST"
        endc
        fcb    0
T_DET   fcn    "DETECTING..."
T_FOUND fcn    "PI: V"
T_SONGS fcn    "  SONGS ON PI: "
T_NOINF fcn    "  NO SONG INFO"
T_NF    fcn    "PI: NO REPLY (SENDING ANYWAY)"
T_NOSNG fcn    "NO SONGS ON THE PI"
T_MENU  fcn    "1-9 PLAY  N/SPACE NEXT  L LOOP"
        fcn    "S FADE  X STOP  P PAUSE  I INFO"
        fcn    "UP/DN VOL  A AUTO-ALL  Q QUIT"
        fcb    0
T_PS    fcn    "STOPPED "
        fcn    "PLAYING "
        fcn    "PAUSED  "
T_LOFF  fcn    " LOOP:OFF VOL:"
T_LON   fcn    " LOOP:ON  VOL:"
T_PI    fcn    "PI: "
T_PRESSI fcn   "PRESS I FOR STATUS    "
T_NOREP fcn    "NO REPLY              "
T_ST0   fcn    "STOPPED"
        fcn    "PLAYING"
        fcn    "PAUSED "
        fcn    "LOADING"
T_LP    fcn    " LOOP      "
T_NLP   fcn    " ONCE      "
T_A0    fcn    "      "
T_AUTO  fcn    " AUTO "
T_ADONE fcn    " DONE "
T_ANR   fcn    " NOREP"
T_BYE   fcn    "BYE - SONG STOPPED"
        end    START

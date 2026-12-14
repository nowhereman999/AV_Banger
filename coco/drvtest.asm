; drvtest.asm - emulator check of the avbdrv enqueue encodings (no TX). Result: AVB_Q, DONE=$A5
        org    $3000
        jmp    START
AVB_QSIZE equ   128
        include avbdrv.asm
DONE    rmb    1
REGS    rmb    4
MSG     fcb    $F0,$7E,$7F,$09,$01,$F7
START   lbsr   AVB_INIT
        orcc   #$50
        lda    #3
        ldb    #60
        ldx    #100
        lbsr   AVB_NOTEON
        stx    REGS         ; X preserved?
        std    REGS+2       ; A,B preserved?
        lda    #19          ; ch masked to 3
        ldb    #60
        lbsr   AVB_NOTEOFF
        lda    #9
        ldb    #33
        lbsr   AVB_PROG
        lda    #0
        ldb    #1
        ldx    #127
        lbsr   AVB_CC
        lda    #1
        ldx    #8192
        lbsr   AVB_BEND
        ldx    #16383
        lbsr   AVB_BEND
        ldx    #0
        lbsr   AVB_BEND
        ldx    #MSG
        ldb    #6
        lbsr   AVB_MIDI
        lda    #$40
        lbsr   AVB_MIDIVOL
        lbsr   AVB_MPANIC
        lda    #5
        lbsr   AVB_PLAY
        lda    #2
        ldb    #1
        lbsr   AVB_SONG
        lda    #20
        lbsr   AVB_SONGSTOP
        lbsr   AVB_SONGPAUSE
        lbsr   AVB_SONGRESUME
        lda    #$80
        lbsr   AVB_SONGVOL
        lda    #125
        lbsr   AVB_SONGTEMPO
        lda    #$A5
        sta    DONE
@l      bra    @l
        end    START

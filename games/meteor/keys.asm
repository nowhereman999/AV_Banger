; GPL-2.0-or-later. USR1: 0=scan, 1=scan+steer, 2=scan+steer+fire.
; Result bits: A,D,SPACE,Q,R,shot sent. Uses unchanged PRINT helper via ROM output.
        org $6D00
        jsr >$B3ED
        pshs x,y,u
        stb mode
scan    jsr >$A1CB
        clrb
        lda >$0153
        bita #1
        bne no_a
        orb #1
no_a    bita #4
        bne no_q
        orb #8
no_q    lda >$0156
        bita #1
        bne no_d
        orb #2
no_d    lda >$0159
        bita #8
        bne no_sp
        orb #4
        lda #1
        sta queued
no_sp   lda >$0154
        bita #4
        bne no_r
        orb #16
no_r    stb keys
        tst mode
        lbeq finish
        bitb #8
        lbne finish
        lda mode
        cmpa #2
        bne steer
        tst queued
        beq steer
        ldx #where
        lbsr send
        clra
        clrb
        jsr >$B4F4          ; FAC=0, then existing mirror USR0 reads response word0
        jsr >28431
        jsr >$B3ED
        cmpd #1920
        bhi steer          ; reject unavailable/negative position, retain pending shot
        ldx #digits
        ldu #places
number  ldy #$2F
again   leay 1,y
        subd ,u
        bcc again
        addd ,u++
        pshs d
        tfr y,d
        stb ,x+
        puls d
        cmpu #places_end
        bne number
        ldd digits
        std digits2
        ldd digits+2
        std digits2+2
        ldx #fire
        lbsr send
        clr queued
        lda keys
        ora #32
        sta keys
steer   lda keys
        anda #3
        cmpa #3
        bne direction
        clra               ; A+D cancels
direction cmpa previous
        beq finish
        sta previous
        ldx #stop
        tsta
        beq emit
        ldx #left
        cmpa #1
        beq emit
        ldx #right
emit    bsr send
finish  clra
        ldb keys
        puls x,y,u
        jmp >$B4F4
send    lda >$006F
        pshs a
        lda #$FE
        sta >$006F
next    lda ,x+
        beq sent
        jsr [$A002]        ; normal ROM output hook -> unchanged mirror PRINT transport
        bra next
sent    puls a
        sta >$006F
        rts
mode    fcb 0
keys    fcb 0
queued  fcb 0
previous fcb 0
places  fdb 1000,100,10,1
places_end
where   fcc "WH0"
        fcb 13,0
left    fcc "PH 0,80,884,128"
        fcb 13,0
right   fcc "PH 0,1712,884,128"
        fcb 13,0
stop    fcc "STOP PATH 0"
        fcb 13,0
fire    fcc "SP4,"
digits  fcc "0000"
        fcc ",748,10:PH4,"
digits2 fcc "0000"
        fcc ",-128,64:SFX 'LASER',125"
        fcb 13,0

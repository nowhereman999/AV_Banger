; GPL-2.0-or-later. 57600 baud at normal NTSC CPU.
tx576 pshs cc,d,x,y
        orcc #$50
        lbsr encode576
        andcc #$FE              ; normal TX returns after explicit stops
        bra emit576
; A query checksum prepares RX before the final byte starts on the wire.
txrx576 pshs cc,dp,d,x,y,u
        orcc #$50
        lbsr encode576
        lbsr prepare576
        orcc #1                 ; prepared RX follows the checksum stop
        bra emit576
encode576 ldx #wave
        ldb >$FF20
        andb #$FC
        stb ,x+
        lsrb
        stb dac_half
; Four bits per loop reduce encoding overhead without changing wire timing.
        ldy #2
encode  ldb dac_half
        lsra
        adcb #0
        lslb
        stb ,x+
        ldb dac_half
        lsra
        adcb #0
        lslb
        stb ,x+
        ldb dac_half
        lsra
        adcb #0
        lslb
        stb ,x+
        ldb dac_half
        lsra
        adcb #0
        lslb
        stb ,x+
        leay -1,y
        bne encode
        ldb dac_half
        lslb
        orb #2
        stb ,x
        rts
emit576 ldx #wave
        ldb ,x+
        stb >$FF20
        ldb ,x+
        nop
        brn *
        stb >$FF20
        ldb ,x+
        nop
        nop
        stb >$FF20
        ldb ,x+
        nop
        brn *
        stb >$FF20
        ldb ,x+
        nop
        nop
        stb >$FF20
        ldb ,x+
        nop
        brn *
        stb >$FF20
        ldb ,x+
        nop
        nop
        stb >$FF20
        ldb ,x+
        nop
        brn *
        stb >$FF20
        ldb ,x+
        nop
        nop
        stb >$FF20
        ldb ,x+
        nop
        brn *
        stb >$FF20
; Stop begins here. Query RX polls 12 cycles later, before a fast reply
; can pass its start cell. Ordinary transmit still holds explicit stops.
        bcs receive576          ; LDB/STB/NOP/BRN preserve the carry flag
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        puls cc,d,x,y,pc
wave zmb 10
dac_half fcb 0
rx576    pshs cc,dp,d,x,y,u
        orcc #$50
        lbsr prepare576
receive576 ldx #256
        clrb
first576 bita <$22
        beq got576
        decb
        bne first576
        bita <$22
        beq got576
        leax -1,x
; Recheck the line before testing the outer timeout. Without this poll the
; rollover gap is 15 cycles and the first data sample can slip a whole bit.
        bita <$22
        beq got576
        cmpx #0
        beq end576
        bita <$22
        beq got576
        bra first576
next576  clrb
        lda #1
poll576  bita <$22
        beq got576
        decb
        bne poll576
        bra end576
got576  clrb
; 16 cycles from the successful poll read to data0; max poll gap 14 cycles.
; Every sample remains inside its bit cell at the nominal NTSC clock.
        nop
        nop
        brn *
        lda <$22
        lsra
        rorb
        nop
        nop
        nop
        nop
        lda <$22
        lsra
        rorb
        nop
        nop
        brn *
        lda <$22
        lsra
        rorb
        nop
        nop
        nop
        nop
        lda <$22
        lsra
        rorb
        nop
        nop
        brn *
        lda <$22
        lsra
        rorb
        nop
        nop
        nop
        nop
        lda <$22
        lsra
        rorb
        nop
        nop
        brn *
        lda <$22
        lsra
        rorb
        nop
        nop
        nop
        nop
        lda <$22
        lsra
        rorb
        stb ,u+
        leay -1,y
        beq end576
        bra next576
end576   tfr u,d
        subd #AVB_RX
        stb AVB_RXN
        puls cc,dp,d,x,y,u,pc

prepare576 lda #$FF
        tfr a,dp
        ldu #AVB_RX
        clr AVB_RXN
        ldb rx_count
        clra
        tfr d,y
        lda #1
        rts

; Startup still uses the original 38400 receiver until patch576 selects RX.
exchange576 pshs x
        ldx avb_rxv+1
        cmpx #rx576
        puls x
        lbeq txrx576
        lbsr AVB_TXBYTE
        jmp avb_rxv

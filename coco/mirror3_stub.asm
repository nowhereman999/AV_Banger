; GPL-2.0-or-later. Optional mirror bridge, no interrupt or keyboard replacement.
        org $FC00
        jmp install
        jmp remove
        jmp poll
status  fcb 0                   ; FC09: 0 OK,1 link failure,2 incompatible state
active  fcb 0                   ; FC0A
        fcc "MIR1"
        jmp hide               ; FC0F: graphics with automatic prompt return
        jmp show               ; FC12: show text explicitly
hidden  fcb 0
installed fcb 0
oldout  rmb 3
oldmap  rmb 1
oldsp   rmb 2
lock    fcb 0
saved_status rmb 1
pending fcb 0
install tst installed
        lbne done
        clr status
        lda >$FA1C
        cmpa #1
        bne reject
        ldd >$A1CB
        cmpd #$3454
        bne reject
        ldd >$A1CD
        cmpd #$CEFF
        bne reject
        lda >$A1CF
        bne reject
        lda >$AC7C
        cmpa #$BD
        bne reject
        ldd >$AC7D
        cmpd #$A390
        bne reject
        lda >$0167
        cmpa #$7E
        bne reject
        ldu #$5000
        lbsr bridge
        tst status
        lbne done
        pshs cc,d
        orcc #$50
        lda >$0167
        sta oldout
        ldd >$0168
        std oldout+1
        lda #$7E
        sta >$A1CB
        ldd #keyhook
        std >$A1CC
        lda #$12
        sta >$A1CE
        sta >$A1CF
        ldd #outhook
        std >$0168
        ldd #prompt
        std >$AC7D
        clr hidden
        inc installed
        puls cc,d
        rts
reject  lda #2
        sta status
done    rts
remove  tst installed
        beq offonly
        ldd >$0168
        cmpd #outhook
        bne reject
        ldd >$A1CC
        cmpd #keyhook
        bne reject
        lda >$AC7C
        cmpa #$BD
        bne reject
        ldd >$AC7D
        cmpd #prompt
        bne reject
        tst >$FA1C
        beq restore_hooks
        ldu #$5006
        lbsr bridge
restore_hooks
        pshs cc,d
        orcc #$50
        ldd oldout+1
        std >$0168
        ldd #$3454
        std >$A1CB
        ldd #$CEFF
        std >$A1CD
        clr >$A1CF
        ldd #$A390
        std >$AC7D
        clr hidden
        clr installed
        clr active
        puls cc,d,pc
offonly tst >$FA1C
        lbeq done
        ldu #$5006
        lbsr bridge
        rts
; The verified direct-mode input call is shared by END, STOP, errors and BREAK.
; INPUT/INKEY$ inside a program do not use it. Preserve the caller's registers.
prompt  jsr show
        jmp >$A390
hide    pshs cc,u
        tst >$FA1C
        beq viewdone
        tst installed
        beq viewdone
        tst hidden
        bne viewdone
        clr status
        ldu #$5006
        lbsr bridge
        tst status
        bne viewdone
        inc hidden
        bra viewdone
show    pshs cc,u
        tst hidden
        beq viewdone
        clr hidden             ; one attempt; never retry a failed enable
        tst >$FA1C
        beq viewdone
        clr status
        ldu #$5000
        lbsr bridge
viewdone puls cc,u,pc
keyhook lbsr poll
        pshs u,x,b             ; displaced original KEYIN instructions
        ldu #$FF00
        jmp >$A1D0
outhook pshs cc,a
        tst >$006F             ; screen only; disk/printer output is not a redraw
        bne outdone
        inc pending
        cmpa #13               ; line boundary, or bounded continuous output
        beq outflush
        lda pending
        cmpa #32
        blo outdone
outflush lbsr poll
outdone puls cc,a
        jmp oldout             ; original hook stack remains untouched
poll    pshs cc,u
        clr pending
        tst active
        beq polldone
        tst >$FA1C
        beq disable
        ldu #$5003
        lbsr bridge
        bra polldone
disable clr active
polldone puls cc,u,pc
bridge  pshs cc,dp,d,x,y,u
        orcc #$50
        tst lock
        bne back
        inc lock
        lda >$FA1B
        sta saved_status
        sts oldsp
        lda >$FFA2
        sta oldmap
        lda #$37
        sta >$FFA2
        lds #$6000
        jsr ,u
        lda oldmap
        sta >$FFA2
        lds oldsp
        lda saved_status
        sta >$FA1B
        clr lock
back    puls cc,dp,d,x,y,u,pc
        ifgt *-$FE00
        error "mirror bridge overlaps vectors"
        endc
        end install

; GPL-2.0-or-later. Diagnostic only, private bank37 scratch $5000-$5BFF.
; Assemble FAST=0/1. Same UART38400, probe and32 ACKs, no LINKRATE or hook.
        ifndef AVB_STOP2
AVB_STOP2 equ 0
        endc
        org $5000
        jmp start
        fcc "SPD1"
status  fcb 0                 ; $5007
count   fcb 0                 ; $5008
rxn     fcb 0                 ; $5009
stage   fcb 0                 ; $500A:1 probe,2 diagnostic
speed   fcb FAST+AVB_STOP2              ; $500B
last_rx zmb 9                ; $500C
oldsp   rmb 2
start   pshs cc,dp,d,x,y,u
        orcc #$50
        sts oldsp
        lds #$6000
        ifeq FAST
        sta >$FFD8
        else
        sta >$FFD9
        endc
        clr status
        clr count
        clr rxn
        ldx #last_rx
        ldb #9
zero    clr ,x+
        decb
        bne zero
        lda #1
        sta stage
        lbsr AVB_INIT
        lbsr AVB_HELLO
        lda #$33
        ldb #1
        ldx #probe
        lbsr AVB_QUERY
        pshs cc,a
        lbsr snapshot
        puls cc,a
        bcs bad_probe
        cmpa #4
        bne bad_probe
        ldd AVB_RX+3
        bne bad_probe
        ldd AVB_RX+5
        cmpd #$0160
        bne bad_probe
        lda #2
        sta stage
again   lda #$33
        ldb #1
        ldx #request
        lbsr AVB_QUERY
        lbsr snapshot
        lda AVB_RXN
        cmpa #9
        bne bad_ack
        ldx #AVB_RX
        ldy #expected
        ldb #9
compare lda ,x+
        cmpa ,y+
        bne bad_ack
        decb
        bne compare
        inc count
        lda count
        cmpa #32
        bne again
        bra done
bad_probe lda #226
        bra error
bad_ack lda #232
error   sta status
; No failure retry/hello: preserve the request evidence for capture.
done    sta >$FFD8
        lds oldsp
        puls cc,dp,d,x,y,u,pc
snapshot
        lda AVB_RXN
        sta rxn
        ldx #AVB_RX
        ldy #last_rx
        ldb #9
copy    lda ,x+
        sta ,y+
        decb
        bne copy
        rts
probe   fcb 0
request fcb 3
expected fcb $7E,5,$2C,0,1,$C2,0,$51,$BB
AVB_WAKE equ 1
AVB_RMW equ 1
        include "avbdrv1.asm"
endcode equ *
        ifgt endcode-$5C00
        error "comparison overlaps private stack"
        endc
        end start

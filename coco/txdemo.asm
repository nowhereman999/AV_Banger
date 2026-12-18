; LWASM: lwasm -Icoco --format=decb -o TXDEMO.BIN coco/txdemo.asm
; Normal clock, 32K+, no resident MIRROR. Play the same tone three ways.
        INCLUDE "avbmacros.inc"
AVB_WAKE EQU 1
        ORG $4000
start   LBSR AVB_INIT
        LBSR AVB_HELLO
        LDB #last-msg
        LBSR AVB_TXINLINE
msg     FCB $7E,$05,$37,$59,$0F,$B4,$80,$01,$27
last    EQU *
        LDA #89
        LBSR tone
        AVB_SEND_FRAME $37,89,15,180,128,1
        RTS

; A holds the pitch. Only the pitch and checksum vary.
tone    LEAX packet,PCR
        STA 3,X
        NEGA
        ADDA #$80
        STA 8,X
        LDB #endpkt-packet
        LBSR AVB_TXBUFF
        RTS
packet  FCB $7E,$05,$37,0,$0F,$B4,$80,$01,0
endpkt  EQU *
        INCLUDE "avbdrv1.asm"
        END start

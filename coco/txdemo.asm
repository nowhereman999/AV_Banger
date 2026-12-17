; LWASM: lwasm -Icoco --format=decb -o TXDEMO.BIN coco/txdemo.asm
; Normal clock, 32K+, no resident MIRROR. Play the same tone three ways.
        INCLUDE "avbmacros.inc"
AVB_WAKE EQU 1
        ORG $4000
start   LBSR AVB_INIT
        LBSR AVB_HELLO
        LEAX msg,PCR
        LDB #last-msg
        LBSR AVB_TXBUFF

        LDB #last-msg
        LBSR AVB_TXINLINE
msg     FCB $7E,$05,$37,$59,$0F,$B4,$80,$01,$27
last    EQU *
        AVB_SEND_FRAME $37,89,15,180,128,1
        RTS

        INCLUDE "avbdrv1.asm"
        END start

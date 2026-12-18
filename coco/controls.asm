; GPL-2.0-or-later. LWASM -Icoco --format=raw coco/controls.asm
; Library example. Call start once, require carry clear, then select one routine.
; Never run all routines in sequence. Power requests affect the real Pi.
AVB_WAKE EQU 1
        ORG $4000
start   LBSR AVB_INIT
        LBSR AVB_HELLO
        LDA #$1E
        CLRB
        LBSR AVB_QUERY
        BCS missing
        CMPA #2
        BNE missing
        LDA AVB_RX+3
        BITA #$40
        BEQ missing
        ANDCC #$FE
        RTS
missing ORCC #1
        RTS

resetLink
        LDB #resetLinkEnd-resetLinkMsg
        LBSR AVB_TXINLINE
resetLinkMsg FCB $7E,$01,$38,$01,$C6
resetLinkEnd RTS

powerOff
        LDB #powerOffEnd-powerOffMsg
        LBSR AVB_TXINLINE
powerOffMsg FCB $7E,$08,$38,$02,$4F,$46,$46,$20,$4E,$4F,$57,$CF
powerOffEnd RTS

reboot
        LDB #rebootEnd-rebootMsg
        LBSR AVB_TXINLINE
rebootMsg FCB $7E,$0B,$38,$03,$52,$45,$42,$4F,$4F,$54,$20,$4E,$4F,$57,$DB
rebootEnd RTS

modem9600
        LDB #modem9600End-modem9600Msg
        LBSR AVB_TXINLINE
modem9600Msg FCB $7E,$04,$38,$04,$00,$25,$80,$1B
modem9600End RTS

printerList
        LDB #printerListEnd-printerListMsg
        LBSR AVB_TXINLINE
printerListMsg FCB $7E,$05,$38,$05,$4C,$49,$53,$54,$82
printerListEnd RTS

debugOn
        LDB #debugOnEnd-debugOnMsg
        LBSR AVB_TXINLINE
debugOnMsg FCB $7E,$02,$38,$06,$01,$BF
debugOnEnd RTS

debugOff
        LDB #debugOffEnd-debugOffMsg
        LBSR AVB_TXINLINE
debugOffMsg FCB $7E,$02,$38,$06,$00,$C0
debugOffEnd RTS

        INCLUDE "avbdrv1.asm"
        END start

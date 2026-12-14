; Standalone 6809 example, normal CPU clock, 32K or more, no BASIC mirror.
; lwasm -Icoco --format=decb -o RGBPIX.BIN coco/rgbpixel.asm
AVB_VIDEO equ 1
AVB_WAKE equ 1
        org $4000
start   lbsr AVB_INIT
        lbsr AVB_HELLO
        leax native,pcr
        ldb #2
        lbsr AVB_VCMD
        bcs done
        leax orange,pcr
        ldb #8
        lbsr AVB_VDATA
        bcs done
        lbsr AVB_FLUSH
done    rts
native  fcb $01,4
orange  fcb $8f
        fdb 960,540
        fcb 255,128,0
        include "avbdrv1.asm"
        end start

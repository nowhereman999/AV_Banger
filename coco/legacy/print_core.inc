        ifdef LEGACY
FP_QUERY equ query12
        else
FP_QUERY equ AVB_QUERY
        endc
; GPL-2.0-or-later. CoCo1/2 normal-clock fast PRINT core; derived from fastprint3.
putchar tst failed
        lbne link_error
        cmpa #10
        lbeq done                ; optional LF after CR
        cmpa #13
        lbeq submit
        cmpa #32
        lblo bad_text
        cmpa #126
        lbhi bad_text
        ldb line_n
        cmpb #96
        lbhs too_long
        ldx #line
        sta b,x
        inc line_n
        clr STATUS
        rts
bad_text lda #2
        lbra bad
too_long lda #$E3
bad     sta STATUS
        clr response_n
        clr line_n
        rts
submit  clr response_n
        clr response_cmd
        ldx #response
        ldb #32
zero    clr ,x+
        decb
        lbne zero
        inc seq
        lda #1
        sta request
        lda seq
        sta request+1
        lda #$33
        ldb line_n
        addb #2
        ldx #request
        lbsr FP_QUERY
        lbcs link_error
        clr line_n
        ldy #500                ; bounded WAIT polling, ~10s plus transport time
check   cmpa #36
        lbne link_error
        lda AVB_RX+4
        cmpa seq
        lbne link_error
        lda AVB_RX+3
        cmpa #1
        lbne complete
        leay -1,y
        lbeq link_error
        ; ~40ms @0.895 MHz; do not replay the command, ask for cached status.
        pshs x
        ldx #4000
pause   leax -1,x
        lbne pause
        puls x
        lda #2
        sta request
        lda #$33
        ldb #2
        ldx #request
        lbsr FP_QUERY
        lbcs link_error
        lbra check
complete sta STATUS
        tsta
        lbne done
        lda AVB_RX+5
        sta response_cmd
        ldb AVB_RX+6
        cmpb #32
        lbhi link_error
        stb response_n
        ldx #AVB_RX+7
        ldu #response
copy    tstb
        lbeq done
        lda ,x+
        sta ,u+
        decb
        lbra copy
done    rts
link_error clr response_n
        lda #$E2
        sta STATUS
        inc failed              ; ambiguous timeout: never automatically replay a side effect
        rts
getword tsta
        lbne no_word
        cmpb #15
        lbhi no_word
        tst response_n
        lbeq no_word
        aslb
        ldx #response
        ldd b,x
        rts
no_word ldd #$8000
        rts
probe   fcb 0
line_n  fcb 0
seq     fcb 0
failed  fcb 0
response_n fcb 0
response_cmd fcb 0
response zmb 32
request fcb 1,0
line    zmb 96


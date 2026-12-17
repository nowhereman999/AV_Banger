; GPL-2.0-or-later. CoCo 3 fast PRINT #-2, core mapped at $4000 in bank $37.
; First negotiate at 38400 with explicit stop spacing in the private shared driver; then patch this
; private in-bank instance's byte TX and frame RX entries to 115200 routines.
STATUS  equ $FA1B
        org $4000
        jmp init
        jmp putchar
        jmp leave
        jmp getword
        fcc "AFP1"
init    clr recovered
        clr >$FA1F
        clr STATUS
        clr line_n
        clr seq
        clr response_n
        clr response_cmd
        clr failed
        sta >$FFD9              ; CoCo 3 fast CPU; active helper owns fast timing
startup
        ; Restore the local driver's entries on reactivation.
        lda #$34                ; PSHS
        sta AVB_TXBYTE
        lda #$07                ; CC,A,B
        sta AVB_TXBYTE+1
        lda #$F6                ; LDB extended (AVB_RMW=1)
        sta AVB_TXBYTE+2
        lda #$34
        sta avb_rxv
        lda #$37                ; CC,A,B,X,Y
        sta avb_rxv+1
        lda #$1A                ; ORCC
        sta avb_rxv+2
        lbsr AVB_INIT
        lbsr AVB_HELLO
        lda #$33
        ldb #1
        ldx #probe
        lbsr AVB_QUERY
        lbcs recover_startup
        cmpa #4
        lbne recover_startup
        ldd AVB_RX+3
        lbne recover_startup
        ldd AVB_RX+5
        cmpd #$0160
        lbne recover_startup
        ; Compare 32 byte-identical ACKs at 38400 with no baud change.
check_ack
        lda #$33
        ldb #1
        ldx #diag_request
        lbsr AVB_QUERY         ; expected opcode differs: inspect raw buffer
        ldb AVB_RXN
        cmpb #9
        lbne bad_diag
        ldx #AVB_RX
        ldy #diag_expected
        ldb #9
check_byte
        lda ,x+
        cmpa ,y+
        lbne bad_diag
        decb
        bne check_byte
        inc >$FA1F
        lda >$FA1F
        cmpa #32
        bne check_ack
        lda #$2C
        ldb #6
        ldx #rate_request
        lbsr AVB_QUERY
        lbcs no_link
        cmpa #5
        lbne no_link
        tst AVB_RX+3
        lbne no_link
        ; Framed RX returns at the checksum. Allow the Pi's 4579 us
        ; drain guard and USB baud change before sending LINKCONFIRM.
        ; 2700 x 8 cycles at 1.79 MHz = 12 ms, once per negotiation.
        LDX #2700
rate_settle LEAX -1,X
        BNE rate_settle
        lda #$7E
        sta AVB_TXBYTE
        ldx #tx_fast
        stx AVB_TXBYTE+1
        sta avb_rxv
        ldx #rx_fast
        stx avb_rxv+1
        lda #8
        sta rx_count
        lda #$2D
        ldb #2
        ldx #confirm
        lbsr AVB_QUERY
        lbcs no_link
        cmpa #4
        lbne no_link
        tst AVB_RX+3
        lbne no_link
        lda #40
        sta rx_count
        rts
 ; A reboot loses the CoCo session, but USB may lose the wake BREAK report.
; Only an initial probe failure may try one best-effort115200 exit, then
; repeat HELLO/probe at38400 once. No exit ACK is expected without a fast
; session (e.g. wake was classified as BASIC600). Never replay a command.
recover_startup
        tst recovered
        lbne no_link
        inc recovered
        ; Let the parser's200ms partial-frame timeout expire after misclocked data.
        ldx #60000
rs_quiet leax -1,x
        bne rs_quiet
        lda #$7E
        sta AVB_TXBYTE
        ldx #tx_fast
        stx AVB_TXBYTE+1
        sta avb_rxv
        ldx #rx_fast
        stx avb_rxv+1
        lda #5
        sta rx_count
        lda #$33
        ldb #1
        ldx #exit_request
        lbsr AVB_QUERY         ; best effort: peer may already be at600/38400
        lbra startup            ; restore38400, HELLO, and all32 ACK checks
bad_diag lda #$E8
        bra fail_status
no_link lda #$E2
fail_status
        sta STATUS
        inc failed
        lbsr AVB_HELLO           ; recover startup baud; no output hook installed
        rts
leave   sta >$FFD9
        lda #$33
        ldb #1
        ldx #exit_request
        lbsr AVB_QUERY
        bcs exit_failed
        cmpa #1
        bne exit_failed
        tst AVB_RX+3
        bne exit_failed
        lbsr AVB_HELLO
        clr STATUS
        clr line_n
        clr response_n
        clr failed
        rts

exit_failed lda #$E2
        sta STATUS
        rts

putchar tst failed
        lbne link_error
        sta >$FFD9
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
        lbsr AVB_QUERY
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
        ; ~20ms @1.79 MHz; do not replay the command, ask for cached status.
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
        lbsr AVB_QUERY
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
exit_request fcb 4
diag_request fcb 3
diag_expected fcb $7E,5,$2C,0,1,$C2,0,$51,$BB
probe   fcb 0
rate_request fcb 1,$C2,0,2,$17,$51
confirm fcb $51,$AE
line_n  fcb 0
seq     fcb 0
failed  fcb 0
recovered fcb 0
response_n fcb 0
response_cmd fcb 0
response zmb 32
request fcb 1,0
line    zmb 96

FAST equ 1
AVB_WAKE equ 1
AVB_RMW equ 1
AVB_PREPARED384 equ 1
AVB_EXCHANGE_FAST equ 1
AVB_STOP2 equ 1              ; qualified 38400 stop hold; tx_fast unaffected
        include "avbdrv1.asm"

; Preserve DAC/mux bits. Prepare the waveform before the timed start edge.
tx_fast pshs cc,d,x,y
        orcc #$50
        lbsr encode_fast
        andcc #$FE
        bra emit_fast
; Set up the full receiver before the checksum starts on the wire.
txrx_fast pshs cc,dp,d,x,y,u
        orcc #$50
        lbsr encode_fast
        lbsr prepare_fast
        orcc #1
        bra emit_fast
encode_fast ldx #wave
        ldb >$FF20
        andb #$FC
        stb ,x+
        lsrb
        stb dac_half
        ldy #8
encode  ldb dac_half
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
emit_fast ldx #wave
        ldb ,x+
        stb >$FF20
        ldb ,x+                ; 6 cycles
        nop
        brn *
        stb >$FF20             ; 5 cycles, next edge
        ldb ,x+                ; 6 cycles
        nop
        nop
        stb >$FF20             ; 5 cycles, next edge
        ldb ,x+                ; 6 cycles
        nop
        brn *
        stb >$FF20             ; 5 cycles, next edge
        ldb ,x+                ; 6 cycles
        nop
        nop
        stb >$FF20             ; 5 cycles, next edge
        ldb ,x+                ; 6 cycles
        nop
        brn *
        stb >$FF20             ; 5 cycles, next edge
        ldb ,x+                ; 6 cycles
        nop
        nop
        stb >$FF20             ; 5 cycles, next edge
        ldb ,x+                ; 6 cycles
        nop
        brn *
        stb >$FF20             ; 5 cycles, next edge
        ldb ,x+                ; 6 cycles
        nop
        nop
        stb >$FF20             ; 5 cycles, next edge
        ldb ,x+                ; 6 cycles
        nop
        brn *
        stb >$FF20             ; 5 cycles, next edge
        lbcs receive_fast
        puls cc,d,x,y,pc
wave    zmb 10
dac_half fcb 0

; Frame receive at 115200, 1.79MHz, 8N2. DP=$FF makes the bounded
; normal start poll 12 cycles. Split the old 15-cycle timeout rollover.
; Sample at +18 after normal reads, +16 after the 14-cycle gap. Hardware qualification
; of USB reply phase and inter-byte gaps is required before deployment.
rx_fast pshs cc,dp,d,x,y,u
        orcc #$50
        lbsr prepare_fast
receive_fast ldx #256
        bra first_fast
nextbyte lda #1
first_fast clrb
poll    bita <$22
        beq got
        decb
        bne poll
        bita <$22
        beq got
        leax -1,x
        bita <$22              ; 12 cycles. BITA replaces LEAX's Z.
        beq got
        cmpx #0
        beq rx_end
        bita <$22              ; 14 cycles. B is already zero after DECB.
        beq got_rollover
        bra poll
got     clrb
got_rollover
        nop                     ; +2 cycles before bit 0 only (RX10K)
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
        beq rx_end
        ldx #12
        bra nextbyte
rx_end  tfr u,d
        subd #AVB_RX
        stb AVB_RXN
        puls cc,dp,d,x,y,u,pc
prepare_fast lda #$FF
        tfr a,dp
        ldu #AVB_RX
        clr AVB_RXN
        ldb rx_count
        clra
        tfr d,y
        lda #1
        rts
exchange_fast pshs x
        ldx avb_rxv+1
        cmpx #rx_fast
        puls x
        lbeq txrx_fast
        jmp avb_txrx384
rx_count fcb 8
        ifdef MIRROR
        include "mirror3_core.inc"
        endc
core_end equ *
        ifgt core_end-$5C00
        error "core overlaps private stack reservation"
        endc
        end init

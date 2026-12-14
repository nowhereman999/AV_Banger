        ifdef LEGACY
MIR_QUERY equ query12
        else
MIR_QUERY equ AVB_QUERY
        endc
; GPL-2.0-or-later. Optional core extension; same bank/stack as fast PRINT.
        ifndef LEGACY
        org $5000
        endc
        ifndef LEGACY
MIR_ACTIVE equ $FC0A
MIR_STATUS equ $FC09
        endc
        jmp mir_init
        jmp mir_poll
        jmp mir_off
mir_init
        lda #1
        sta mir_ctl+1
        lbsr mir_control
        bcs mir_bad
        ldx #$0400
        ldy #mir_shadow
mi_copy lda ,x+
        coma
        sta ,y+
        cmpx #$0600
        bne mi_copy
        lda #1
        sta >MIR_ACTIVE
        bra mir_poll
mir_off clr mir_ctl+1
        lbsr mir_control
        clr >MIR_ACTIVE
        rts
mir_control
        lda #$34
        ldb #2
        ldx #mir_ctl
        lbsr mir_query
        bra mir_check
mir_bad lda #1
        sta >MIR_STATUS
        clr >MIR_ACTIVE
        orcc #1
        rts
mir_check
        bcs mir_bad
        cmpa #1
        bne mir_bad
        tst AVB_RX+3
        bne mir_bad
        andcc #$FE
        rts
 ; A mirror ACK is exactly five wire bytes. Preserve fast PRINT's RX setting.
mir_query
        pshs a
        lda rx_count
        pshs a
        lda #5
        sta rx_count
        lda 1,s
        lbsr MIR_QUERY
        pshs cc,a
        lda 2,s
        sta rx_count
        puls cc,a
        leas 2,s
        rts
mir_poll
        ifndef LEGACY
; A damaged complete ACK leaves the disposition of a scroll unknown.
; One absolute refresh per poll, never replay the relative operation.
        clr mir_full
        lbsr mir_scan
        tst mir_full
        lbeq mp_done
        ; Fall through once. A second failure takes the normal disable path.
        endc
mir_scan
        tst >MIR_ACTIVE
        lbeq mp_done
        lda #2
        sta mir_used
        clr mir_packet+1
        ifndef LEGACY
        tst mir_full
        bne ms_no
        endc
; A scroll candidate needs a changed first row and matching retained top14 rows.
; Any differences in the last two rows are repaired in the same transaction.
        ldx #$0400
        ldy #mir_shadow
ms_top ldd ,x++
        cmpd ,y++
        bne ms_try
        cmpx #$0420
        blo ms_top
        bra ms_no
ms_try ldx #$0400
        ldy #mir_shadow+32
ms_cmp ldd ,x++
        cmpd ,y++
        bne ms_no
        cmpx #$05C0
        blo ms_cmp
        inc mir_packet+1
; Working shadow is provisional until the ACK or a complete replacement.
; Reinstallation always invalidates all512 shadow cells before sending again.
        ldx #mir_shadow+32
        ldy #mir_shadow
ms_move ldd ,x++
        std ,y++
        cmpx #mir_shadow+512
        blo ms_move
        ldd #$6060
ms_blank std ,y++
        cmpy #mir_shadow+512
        blo ms_blank
ms_no   clra
        clrb
        std mir_offset
mp_row  ldd mir_offset
        ldx #$0400
        leax d,x
        ldy #mir_shadow
        leay d,y
        leau 32,x
        stu mir_limit
        ifndef LEGACY
        tst mir_full
        beq mp_diff
        stx mir_first
        lda #32
        sta mir_length
        bra mp_fullrow
mp_diff
        endc
        clr mir_length
mp_cmp  ldd ,x++
        cmpd ,y++
        beq mp_same
        tst mir_length
        bne mp_extend
        leau -2,x
        stu mir_first
mp_extend tfr x,d
        subd mir_first
        stb mir_length
mp_same cmpx mir_limit
        blo mp_cmp
        tst mir_length
        beq mp_next
mp_fullrow
        lda mir_used
        adda mir_length
        bcs mp_full              ; retain carry from either addition
        adda #3
        bcs mp_full
        cmpa #240
        bls mp_add
mp_full lbsr mir_flush
        lbcs mp_done
mp_add  ldy #mir_packet
        ldb mir_used
        clra
        leay d,y
        ldd mir_first
        subd #$0400
        std ,y++
        ldb mir_length
        stb ,y+
        ldx mir_first
mp_copy lda ,x+
        sta ,y+
        decb
        bne mp_copy
        lda mir_used
        adda mir_length
        adda #3
        sta mir_used
mp_next ldd mir_offset
        addd #32
        std mir_offset
        cmpd #512
        lblo mp_row
        lbsr mir_flush
mp_done rts
mir_flush
        ldb mir_used
        cmpb #2
        bne mf_send
        tst mir_packet+1
        beq mf_empty
mf_send lda #$34
        ldx #mir_packet
        lbsr mir_query
        ifndef LEGACY
        bcc mf_check
        ; No retry on timeout, truncation or an explicit peer rejection.
        tst mir_full
        bne mf_fail
        lda AVB_RXN
        cmpa #5
        bne mf_fail
        inc mir_full
        orcc #1
        rts
mf_fail lbra mir_bad
mf_check
        endc
        lbsr mir_check
        bcs mf_done
; Commit acknowledged spans. Packet syntax is offset16,count8,data[count].
        ldx #mir_packet
        clra
        ldb mir_used
        leay d,x
        sty mir_end
        leax 2,x
mf_record cmpx mir_end
        bhs mf_clear
        ldd ,x++
        ldu #mir_shadow
        leau d,u
        ldb ,x+
mf_copy lda ,x+
        sta ,u+
        decb
        bne mf_copy
        bra mf_record
mf_clear lda #2
        sta mir_used
        clr mir_packet+1
mf_empty andcc #$FE
mf_done rts
        ifndef LEGACY
mir_full fcb 0
        endc
mir_ctl fcb 0,1
mir_offset fdb 0
mir_limit fdb 0
mir_first fdb 0
mir_end fdb 0
mir_length fcb 0
mir_used fcb 2
mir_packet fcb 3,0
        zmb 238
mir_shadow zmb 512

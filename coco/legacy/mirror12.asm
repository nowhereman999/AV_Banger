; GPL-2.0-or-later. NTSC CoCo1/2, ROM-safe lower-RAM resident helper.
; BASE-128 is reserved by CLEAR before loading. Guarded SAM R0 mode; no MMU writes.
LEGACY equ 1
        include "legacy/speed12.inc"
        org BASE
        jmp install
        jmp remove
        jmp poll
        jmp hide
        jmp show
        jmp word
STATUS  fcb 0                  ; BASE+18
active  fcb 0
MIR_STATUS fcb 0
MIR_ACTIVE fcb 0
        fcc "AM12"
        jmp fast12             ; BASE+26
        jmp normal12           ; BASE+29
speed_mode fcb 0               ; BASE+32: selected Fast BASIC, not transient wire clock
hidden  fcb 0
recovering fcb 0
oldout  rmb 3
oldin   rmb 3
oldline rmb 3
saved_status rmb 1
result  rmb 2
pending fcb 0
install pshs cc
        orcc #$50
        sta >$FFD6
        sta >$FFD8
        lbsr do_install
        puls cc
        lbra clock_restore
do_install tst active
        lbne finish
        clr STATUS
        clr MIR_STATUS
        clr MIR_ACTIVE
        clr hidden
        clr recovering
        clr line_n
        clr seq
        clr failed
        clr response_n
startup12
        lda #$34
        sta AVB_TXBYTE
        lda #$07
        sta AVB_TXBYTE+1
        lda #$F6
        sta AVB_TXBYTE+2
        lda #$34
        sta avb_rxv
        lda #$37
        sta avb_rxv+1
        lda #$1A
        sta avb_rxv+2
        lbsr AVB_INIT
        lbsr hello12
        lda #$33
        ldb #1
        ldx #probe
        lbsr query12
        lbcs recover12
        cmpa #4
        lbne recover12
        ldd AVB_RX+3
        lbne recover12
        ldd AVB_RX+5
        cmpd #$0160
        lbne recover12
        ifeq MODEL-2
        lda #$33
        ldb #5
        ldx #legacy_rate
        lbsr query12
        lbcs recover12
        cmpa #2
        lbne recover12
        ldd AVB_RX+3
        cmpd #$0053
        lbne recover12
        lbsr patch576
        lda #6
        sta rx_count
        lda #$33
        ldb #2
        ldx #legacy_confirm
        lbsr query12
        lbcs recover12
        tst AVB_RX+3
        lbne recover12
        endc
        lda #40
        sta rx_count
        pshs cc,d,x
        orcc #$50
        ldd >$0167
        std oldout
        lda >$0169
        sta oldout+2
        ldd >$016A
        std oldin
        lda >$016C
        sta oldin+2
        ldd >$0182
        std oldline
        lda >$0184
        sta oldline+2
        lda #$7E
        sta >$0167
        sta >$016A
        sta >$0182
        ldx #outhook
        stx >$0168
        ldx #inhook
        stx >$016B
        ldx #linehook
        stx >$0183
        inc active
        puls cc,d,x
        lbsr mir_init
finish  rts
recover12
; One bounded startup retry. USB BREAK may look like BASIC600 after READY.
; The second HELLO escapes that mode; never replay a BASIC command.
        tst recovering
        lbne link_error
        inc recovering
        ldx #30000
quiet12 leax -1,x
        bne quiet12
        ifeq MODEL-2
; Best effort stale57600 exit. Missing ACK is expected at BASIC600/38400.
        lbsr patch576
        lda #5
        sta rx_count
        lda #$33
        ldb #1
        ldx #legacy_exit
        lbsr query12
        endc
        lbra startup12
        ifeq MODEL-2

patch576
        lda #$7E
        sta AVB_TXBYTE
        ldx #tx576
        stx AVB_TXBYTE+1
        sta avb_rxv
        ldx #rx576
        stx avb_rxv+1
        rts
        endc
remove  pshs cc
        orcc #$50
        lbsr normal12
        lbsr do_remove
        puls cc,pc
do_remove tst active
        beq finish
; Never detach a vector now owned by another extension.
        lda >$0167
        cmpa #$7E
        bne owned_error
        lda >$016A
        cmpa #$7E
        bne owned_error
        lda >$0182
        cmpa #$7E
        bne owned_error
        ldx >$0168
        cmpx #outhook
        bne owned_error
        ldx >$016B
        cmpx #inhook
        bne owned_error
        ldx >$0183
        cmpx #linehook
        bne owned_error
; Peer cleanup is best effort. A rebooted/offline Pi cannot acknowledge at
; the old rate; local hooks must still be restored so RUN can reload safely.
        lbsr mir_off
        lda #$33
        ldb #1
        ldx #legacy_exit
        lbsr query12
        bcs remove_no_peer
        tst AVB_RX+3
        bne remove_no_peer
        clr STATUS
        bra detach12
remove_no_peer
        lbsr link_error         ; report uncertainty, never replay a BASIC command
detach12
        pshs cc,d
        orcc #$50
        ldd oldout
        std >$0167
        lda oldout+2
        sta >$0169
        ldd oldin
        std >$016A
        lda oldin+2
        sta >$016C
        ldd oldline
        std >$0182
        lda oldline+2
        sta >$0184
        clr active
        clr hidden
        clr MIR_ACTIVE
        puls cc,d,pc
owned_error lda #$E6
        sta STATUS
        rts
; RAM output hook receives character in A. Preserve ROM's original return path.
outhook pshs cc,d,x,y,u
        orcc #$50
        lda >$006F
        cmpa #$FE
        beq printer
        tst >$006F
        bne out_chain
        inc pending
        lda 1,s
        cmpa #13
        beq update
        lda pending
        cmpa #32
        blo out_chain
update  lbsr poll
out_chain puls cc,d,x,y,u
        jmp oldout
printer lda 1,s
        lbsr putchar
        puls cc,d,x,y,u
        leas 2,s
        tst STATUS
        bne error
        pshs b
        cmpa #13
        beq colzero
        inc >$009C
        ldb >$009C
        cmpb >$009B
        blo coldone
colzero clr >$009C
coldone puls b,pc
error   jmp >$B44A
; Console input's RAM hook runs only once per character. The ROM then
; animates its cursor inside a private wait loop, so polling only this hook
; misses every cursor frame. For screen input, retain the ROM cursor/KEYIN
; routines but poll between them. Non-screen input keeps its original hook.
inhook  lbsr poll
        tst >$006F
        bne input_chain
        leas 2,s                ; skip JSR RVEC4 return into ROM's wait loop
        clr >$0070              ; ROM console-input buffer flag
        pshs b,x
cursor_wait
        jsr >$A199              ; ROM cursor colour/blink delay (BASIC1.1-1.3)
        lbsr poll
        jsr [$A000]             ; ROM POLCAT, version-specific entry point
        beq cursor_wait
        ldb #$60
        stb [$0088]             ; ROM blanks cursor before returning key
        lbsr poll               ; remove HDMI block too; preserve key in A
        puls b,x,pc
input_chain jmp oldin
; RAM line-input vector is called by prompt and INPUT; inspect its ROM caller.
linehook pshs cc,d,x,y,u
        ldx 11,s              ; original caller of LA390, after RVEC12 return
        cmpx #$AC7F
        bne linechain
        lbsr show
linechain puls cc,d,x,y,u
        jmp oldline
poll    pshs cc,d,x,y,u
        orcc #$50
        clr pending
        lda STATUS
        sta saved_status
        lbsr mir_poll
        lda saved_status
        sta STATUS
        puls cc,d,x,y,u,pc
hide    pshs cc,d,x,y,u
        orcc #$50
        tst active
        beq viewdone
        lbsr mir_off
        tst MIR_STATUS
        bne viewdone
        inc hidden
viewdone puls cc,d,x,y,u,pc
show    pshs cc,d,x,y,u
        orcc #$50
        tst hidden
        beq viewdone
        clr hidden
        lbsr mir_init
        bra viewdone
word    jsr >$B3ED
        pshs x,y,u
        lbsr getword
        puls x,y,u
        jmp >$B4F4
legacy_rate fcb 5,2,$E1,$00,$53
legacy_confirm fcb 6,$53
legacy_exit fcb 7
        include "legacy/print_core.inc"
FAST equ 0
        ifeq MODEL-1
AVB_COCO1_TIMING equ 1
        endc
AVB_WAKE equ 1
AVB_RMW equ 1
AVB_STOP2 equ 1
AVB_QSIZE equ 16
        ifeq MODEL-2
AVB_EXCHANGE576 equ 1
        else
AVB_PREPARED384 equ 1
        endc
        include "avbdrv1.asm"
rx_count fcb 40
        ifeq MODEL-2
        include "legacy/uart57600.inc"
        endc
        include "mirror3_core.inc"
end_resident equ *
        ifgt end_resident-LIMIT
        error "resident exceeds reserved RAM"
        endc
        end install

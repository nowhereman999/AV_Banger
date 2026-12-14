; GPL-2.0-or-later. CoCo 3 / SDC-DOS 1.75 resident bridge.
; No BASIC program/string reservation. Core lives in MMU page $37.
        org $FA0C
install jmp do_install
remove  jmp do_remove
mapload jmp do_map
unmap   jmp do_unmap
word    jmp do_word
status  fcb 0                  ; $FA1B: 0 success, otherwise see FASTPRINT.md
active  fcb 0
loadmap fcb 0
mapped  fcb 0
pad     fcb 0
magic   fcc "AFP3"              ; $FA20: loader identification
oldhook rmb 3
oldmap  rmb 1
oldsp   rmb 2
result  rmb 2
input   rmb 2
busy    fcb 0

; Map only for LOADM of AVBFPC3.BIN, then restore the exact old map.
do_map  pshs cc,a
        orcc #$50
        tst mapped
        bne map_done
        lda >$FFA2
        anda #$3F
        sta loadmap
        lda #$37
        sta >$FFA2
        inc mapped
map_done puls cc,a,pc
do_unmap pshs cc,a
        orcc #$50
        tst mapped
        beq unmap_done
        lda loadmap
        sta >$FFA2
        clr mapped
unmap_done puls cc,a,pc

do_install
        tst active
        beq install_new
        pshs d,x
        lda >$0167
        cmpa #$7E
        bne stale_hook
        ldx >$0168
        cmpx #hook
        beq active_done
stale_hook lda #$E6
        sta status
active_done puls d,x,pc
install_new pshs u
        ldu #$4000
        lbsr bridge
        puls u
        tst status
        beq install_hook
        sta >$FFD8
        rts
install_hook pshs cc,d,x
        orcc #$50
        lda >$0167
        sta oldhook
        ldx >$0168
        stx oldhook+1
        lda #$7E
        sta >$0167
        ldx #hook
        stx >$0168
        inc active
        clr >$009C
        puls cc,d,x
installed rts

do_remove
        tst active
        beq installed
        ; Do not overwrite a hook installed by another program after us.
        ldx >$0168
        cmpx #hook
        bne hook_changed
        lda >$0167
        cmpa #$7E
        bne hook_changed
        pshs u
        ldu #$4006
        lbsr bridge
        puls u
        tst status
        bne installed          ; keep the hook if exit was not acknowledged
        pshs cc,d,x
        orcc #$50
        lda oldhook
        sta >$0167
        ldx oldhook+1
        stx >$0168
        clr active
        sta >$FFD8
        clr >$009C
        puls cc,d,x,pc
hook_changed lda #$E6
        sta status
        rts

hook    pshs cc,a
        lda <$6F
        cmpa #$FE
        beq intercept
        puls cc,a
chain   jmp oldhook             ; execute saved JMP/RTS hook, with original stack
intercept
        puls cc,a
        pshs u
        ldu #$4003
        lbsr bridge
        puls u
        leas 2,s               ; consume PUTCHR's JSR RVEC3 return; bypass slow printer
        tst status
        bne io_error
        pshs b
        cmpa #13
        beq column_zero
        inc >$009C
        ldb >$009C
        cmpb >$009B
        blo column_done
column_zero clr >$009C
column_done puls b,pc
io_error clr >$009C
        jmp >$B44A             ; FC error; status supplies precise reason, no silent loss

do_word jsr >$B3ED             ; USR integer argument -> D
        pshs u
        ldu #$4009
        lbsr bridge
        puls u
        ldd result
        jmp >$B4F4              ; D -> BASIC signed integer

; U=core entry, A=input character (D=input word index). Call on a private stack.
; Never call ROM while $4000-$5FFF is remapped. IRQ/FIRQ bounded by request timeout.
bridge  pshs cc,dp,d,x,y,u
        orcc #$50
        tst busy
        bne nested
        inc busy
        sts oldsp
        ldd 1,s
        std input
        lda >$FFA2
        anda #$3F
        sta oldmap
        lda #$37
        sta >$FFA2
        ldx >$400C
        cmpx #$4146
        bne missing
        ldx >$400E
        cmpx #$5031
        bne missing
        ldd input              ; original stack may be in the remapped window
        lds #$6000
        jsr ,u
        std result
        bra back
missing lda #$E1
        sta status
back    lda oldmap
        sta >$FFA2
        lds oldsp
        clr busy
        puls cc,dp,d,x,y,u,pc
nested  lda #$E7
        sta status
        puls cc,dp,d,x,y,u,pc
stub_end equ *
        ifgt stub_end-$FE00
        error "stub overlaps BASIC system vectors"
        endc
        end install

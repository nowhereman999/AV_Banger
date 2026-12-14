; GPL-2.0-or-later. 128-byte prefix preserves existing helper BASE/entry ABI.
        org BASE-128
speed_start
; Complete transactions run with R0 clear; R1 stays clear throughout legacy mode.
query12 sta >$FFD6
        lbsr AVB_QUERY
        bra clock_restore
hello12 sta >$FFD6
        lbsr AVB_HELLO
        bra clock_restore
clock_restore pshs cc
        tst speed_mode
        beq clock_done
        sta >$FFD7
clock_done puls cc,pc
fast12  pshs cc
        clr speed_mode
        sta >$FFD8
        sta >$FFD6
        tst active
        beq clock_done
        inc speed_mode
        sta >$FFD7
        bra clock_done
normal12 pshs cc
        clr speed_mode
        sta >$FFD6
        sta >$FFD8
        bra clock_done
        ifgt *-BASE
        error "speed prefix exceeds 128 bytes"
        endc

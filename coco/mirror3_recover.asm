; GPL-2.0-or-later. Embedded in AVBMIR3.BAS so it also handles an older
; resident AFP3 without overwriting its live hook or loading over BASIC.
; The loader has already removed MIR1 and tried the normal AFP3 exit.
        ORG $0400
        PSHS CC,D
        ORCC #$50
        LDD >$FA1B
        CMPD #$E201             ; no exit ACK, exactly one active helper
        BNE done
        LDD >$FA20
        CMPD #$4146
        BNE done
        LDD >$FA22
        CMPD #$5033
        BNE done
        TST >$FA1E              ; bank mapped for LOADM
        BNE done
        TST >$FA2E              ; bridge busy
        BNE done
        LDA >$0167
        CMPA #$7E
        BNE done
        LDD >$0168
        CMPD #AFP_HOOK          ; only detach our own live jump
        BNE done
        LDA >$FA24
        CMPA #$7E
        BNE done
        LDD >$FA25
        CMPD #$CC1C             ; same SDC-DOS hook as cold loader
        BNE done
        STD >$0168              ; opcode already JMP
        CLR >$FA1C
        CLR >$009C
        STA >$FFD8              ; normal CPU clock for disk access
done    PULS CC,D,PC
        END
